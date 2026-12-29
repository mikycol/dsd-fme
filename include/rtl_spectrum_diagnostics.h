// Windowed spectrum estimator for optional experimental digital AFC.
#ifndef RTL_SPECTRUM_DIAGNOSTICS_H
#define RTL_SPECTRUM_DIAGNOSTICS_H
#include "rtl_experimental_dsp.h"
#include <complex>
#include "rtl_afc_config.h"

namespace rtl_dsp {

struct CenterEstimate {
  uint64_t windows=0;
  enum class Gate { NoPower, Offset, Snr, Concentration, Pass };
  Gate gate=Gate::NoPower;
  bool accepted=false;
  Gate evaluate(const AfcConfig &cfg, double snr_limit) const {
    if(!(std::abs(hz)<=cfg.max_offset_hz)) return Gate::Offset;
    if(!(snr_db>=snr_limit)) return Gate::Snr;
    if(!(concentration>=cfg.min_concentration)) return Gate::Concentration;
    return Gate::Pass;
  }
  void classify(const AfcConfig &cfg) {
    gate=evaluate(cfg,cfg.min_snr_db);
    accepted=gate==Gate::Pass;
  }
  double hz=0, concentration=0, snr_db=0, noise_bin_power=0;
};

// Require repeated consistent estimates before moving. Reject ambiguous
// estimates and hold the last correction rather than searching other channels.
class AfcControl {
  double correction_hz=0, candidate_hz=0;
  unsigned consistent=0;
public:
  void reset() { correction_hz=candidate_hz=0; consistent=0; }
  // Seed the mixer and controller together, without contributing a measurement.
  void reset(Receiver &rx, double initial_hz) {
    reset();
    correction_hz=initial_hz;
    rx.set_frequency_correction(initial_hz);
  }
  double correction() const { return correction_hz; }
  bool update(const CenterEstimate &m) {
    if(!m.accepted) { consistent=0; return false; }
    if(!consistent || std::abs(m.hz-candidate_hz)>750.0) consistent=1;
    else if(consistent<3) ++consistent;
    candidate_hz=m.hz;
    if(consistent<3) return false;
    const double delta=std::max(-1000.0,std::min(1000.0,candidate_hz-correction_hz));
    correction_hz+=delta;
    return true;
  }
};

struct SpectrumSummary {
  uint64_t windows=0;
  double bin_hz=0, peak_hz=0, peak_dbfs=0;
  double analysis_power_dbfs=0;
};

// Average periodograms of independent, contiguous blocks. Input is complex
// IQ after the existing quarter-rate translation, before channel filtering.
// No samples are saved; this object cannot change the receiver's tuning.
class SpectrumDiagnostics {
public:
  static constexpr std::size_t bins=8192;
private:
  std::array<double,bins> hann{}, power{};
  std::array<std::complex<double>,bins> fft{};
  double window_energy=0;
  uint64_t windows=0;
  static double dbfs(double p) {
    return 10.0*std::log10(std::max(p/(2.0*128.0*128.0),1e-20));
  }
public:
  SpectrumDiagnostics() {
    for(std::size_t i=0;i<bins;++i) {
      hann[i]=0.5-0.5*std::cos(2*pi*i/(bins-1));
      window_energy+=hann[i]*hann[i];
    }
  }
  void reset() { power.fill(0); windows=0; }
  template<typename Sample>
  bool observe(const Sample *iq,std::size_t components) {
    if(components<2*bins) return false;
    for(std::size_t i=0;i<bins;++i)
      fft[i]=std::complex<double>(iq[2*i],iq[2*i+1])*hann[i];
    for(std::size_t i=1,j=0;i<bins;++i) {
      std::size_t bit=bins>>1;
      for(;j&bit;bit>>=1) j^=bit;
      j^=bit;
      if(i<j) std::swap(fft[i],fft[j]);
    }
    for(std::size_t len=2;len<=bins;len<<=1) {
      const auto root=std::polar(1.0,-2*pi/len);
      for(std::size_t start=0;start<bins;start+=len) {
        std::complex<double> w(1,0);
        for(std::size_t j=0;j<len/2;++j) {
          const auto u=fft[start+j];
          const auto v=w*fft[start+j+len/2];
          fft[start+j]=u+v;
          fft[start+j+len/2]=u-v;
          w*=root;
        }
      }
    }
    const double normalization=double(bins)*window_energy;
    for(std::size_t i=0;i<bins;++i) {
      const double p=std::norm(fft[i])/normalization;
      power[i]+=p;
    }
    ++windows;
    return true;
  }
  // Noise-subtracted spectral centroid, not the strongest FFT bin.
  // Search only near the already selected laboratory channel. A single
  // unrelated signal inside this interval cannot be identified by power alone.
  CenterEstimate take_center_estimate(double sample_rate,double max_offset_hz, double *excess_power=nullptr) {
    AfcConfig cfg;
    cfg.max_offset_hz=max_offset_hz;
    return take_center_estimate(sample_rate,cfg,excess_power);
  }
  CenterEstimate take_center_estimate(double sample_rate,const AfcConfig &cfg,double *excess_power=nullptr) {
    CenterEstimate m;
    if(windows<8) return m;
    m.windows=windows;
    const double bin_hz=sample_rate/bins;
    const double span=24000.0;
    std::array<double,bins> noise_bins{};
    std::size_t n=0;
    for(std::size_t i=0;i<bins;++i) {
      const int k=i<bins/2?int(i):int(i)-int(bins);
      if(std::abs(k*bin_hz)<=span)
        noise_bins[n++]=power[i]/windows;
    }
    if(n==0) { reset(); return m; }
    std::nth_element(noise_bins.begin(),noise_bins.begin()+n/2,noise_bins.begin()+n);
    const double floor=std::max(noise_bins[n/2],1e-12);
    m.noise_bin_power=floor;
    double sum=0, weighted=0;
    for(std::size_t i=0;i<bins;++i) {
      const int k=i<bins/2?int(i):int(i)-int(bins);
      const double hz=k*bin_hz;
      if(std::abs(hz)>span) continue;
      const double excess=std::max(0.0,power[i]/windows-3*floor);
      sum+=excess; weighted+=hz*excess;
    }
    if(excess_power) *excess_power=sum;
    if(sum>0) {
      m.hz=weighted/sum;
      m.snr_db=10*std::log10(sum/(floor*n));
      double near=0;
      for(std::size_t i=0;i<bins;++i) {
        const int k=i<bins/2?int(i):int(i)-int(bins);
        const double hz=k*bin_hz;
        if(std::abs(hz)>span || std::abs(hz-m.hz)>4500) continue;
        near+=std::max(0.0,power[i]/windows-3*floor);
      }
      m.concentration=near/sum;
      m.classify(cfg);
    }
    reset();
    return m;
  }
  SpectrumSummary take_summary(double sample_rate,double half_span_hz) {
    SpectrumSummary result;
    result.windows=windows;
    result.bin_hz=sample_rate/bins;
    if(!windows) return result;
    double sum=0, peak=-1;
    for(std::size_t i=0;i<bins;++i) {
      const int signed_bin=i<bins/2?int(i):int(i)-int(bins);
      const double hz=signed_bin*result.bin_hz;
      if(std::abs(hz)>half_span_hz) continue;
      const double p=power[i]/windows;
      sum+=p;
      if(p>peak) { peak=p; result.peak_hz=hz; }
    }
    result.peak_dbfs=dbfs(std::max(peak,0.0));
    result.analysis_power_dbfs=dbfs(sum);
    reset();
    return result;
  }
};

}
#endif
