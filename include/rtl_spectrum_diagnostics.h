// Read-only, windowed diagnostics for laboratory SDR validation.
#ifndef RTL_SPECTRUM_DIAGNOSTICS_H
#define RTL_SPECTRUM_DIAGNOSTICS_H
#include "rtl_experimental_dsp.h"
#include <complex>

namespace rtl_dsp {

struct AdcMetrics {
  uint64_t components=0, low_rail=0, high_rail=0;
  void add(uint8_t value) {
    ++components;
    if(value==0) ++low_rail;
    if(value==255) ++high_rail;
  }
  void merge(const AdcMetrics &other) {
    components+=other.components;
    low_rail+=other.low_rail;
    high_rail+=other.high_rail;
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
  bool observe(const int16_t *iq,std::size_t components) {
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
    for(std::size_t i=0;i<bins;++i)
      power[i]+=std::norm(fft[i])/normalization;
    ++windows;
    return true;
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
