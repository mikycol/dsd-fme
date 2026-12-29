// Experimental channel filter and FM discriminator, independent of legacy BW.
#ifndef RTL_EXPERIMENTAL_DSP_H
#define RTL_EXPERIMENTAL_DSP_H
#include <array>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <algorithm>
#include <limits>

namespace rtl_dsp {
// The shared USB callback stores rotated bytes minus 127 for legacy DSP.
// Finish centering at 127.5 in float, preserving gain and real DC carriers.
inline void center_rotated_iq(const int16_t *raw, float *out, std::size_t count) {
  for(std::size_t i=0;i<count;++i) out[i]=raw[i]-0.5f;
}

constexpr double pi = 3.14159265358979323846;
constexpr int input_rate = 1008000;
constexpr int output_rate = 48000;
constexpr int decimation = input_rate / output_rate;

// Mirrored history avoids modulo operations in the convolution.
template<std::size_t N> class ComplexFir {
  std::array<float, N> taps{};
  std::array<float, 2*N> ih{}, qh{};
  std::size_t pos = 0;
public:
  void configure(double rate, double cutoff) {
    double sum = 0;
    for (std::size_t k=0; k<N; ++k) {
      double x = double(k) - double(N-1)/2;
      double s = x == 0 ? 2*cutoff/rate : std::sin(2*pi*cutoff*x/rate)/(pi*x);
      taps[k] = float(s * (0.54 - 0.46*std::cos(2*pi*k/(N-1))));
      sum += taps[k];
    }
    for (auto &t : taps) t = float(t/sum);
    reset();
  }
  void reset() { ih.fill(0); qh.fill(0); pos=0; }
  void push(float i, float q) {
    ih[pos]=ih[pos+N]=i; qh[pos]=qh[pos+N]=q;
    if (++pos==N) pos=0;
  }
  void value(float &i, float &q) const {
    i=q=0;
    for (std::size_t k=0;k<N;++k) {
      i+=taps[k]*ih[pos+k]; q+=taps[k]*qh[pos+k];
    }
  }
};

// Windowed aggregate measurements, in ADC/sample units (not calibrated dBm).
struct Moments {
  uint64_t count=0;
  double sum=0, sumsq=0;
  double minimum=std::numeric_limits<double>::infinity();
  double maximum=-std::numeric_limits<double>::infinity();
  void add(double x) {
    ++count; sum+=x; sumsq+=x*x;
    minimum=std::min(minimum,x); maximum=std::max(maximum,x);
  }
  double mean() const { return count ? sum/count : 0; }
  double rms() const { return count ? std::sqrt(sumsq/count) : 0; }
  double ac_rms() const { return std::sqrt(std::max(0.0,rms()*rms()-mean()*mean())); }
};

struct SignalMetrics {
  Moments input_power, filtered_power, discriminator;
  uint64_t over_int16=0;
};

// Remove the block DC estimate before quantizing. This preserves the
// discriminator's entire signed range until the final PCM conversion.
class PcmOutput {
  double dc=0;
public:
  void reset() { dc=0; }
  double dc_estimate() const { return dc; }
  void process(const double *samples, std::size_t count, bool remove_dc,
               int16_t *out, Moments *post_dc=nullptr, uint64_t *clipped=nullptr) {
    if(!count) return;
    double sum=0;
    for(std::size_t i=0;i<count;++i) sum+=samples[i];
    dc=remove_dc ? (sum/count+9.0*dc)/10.0 : 0.0;
    for(std::size_t i=0;i<count;++i) {
      const double value=samples[i]-dc;
      if(clipped && (value < -32768.0 || value > 32767.0)) ++*clipped;
      const double bounded=std::max(-32768.0,std::min(32767.0,value));
      out[i]=static_cast<int16_t>(bounded);
      if(post_dc) post_dc->add(out[i]);
    }
  }
};

// Phase-continuous digital frequency translation at the decimated rate.
// Positive correction removes a positive input offset. No tuner writes.
class FrequencyMixer {
  double oi=1, oq=0, step_i=1, step_q=0, hz=0;
public:
  void reset() { oi=1; oq=0; set_correction(0); }
  double correction() const { return hz; }
  void set_correction(double value) {
    hz=value;
    const double angle=-2*pi*hz/output_rate;
    step_i=std::cos(angle); step_q=std::sin(angle);
  }
  void apply(float &i,float &q) {
    const double x=i*oi-q*oq, y=i*oq+q*oi;
    const double next_i=oi*step_i-oq*step_q;
    oq=oi*step_q+oq*step_i; oi=next_i;
    i=float(x); q=float(y);
  }
};

class Receiver {
  ComplexFir<513> anti_alias;
  ComplexFir<129> channel;
  FrequencyMixer mixer;
  // Allow both FIR histories to fill before measuring phase differences.
  // 512 input intervals plus 128 decimated intervals, rounded up.
  static constexpr int settling_outputs=(512+decimation*128+decimation-1)/decimation+1;
  int warmup_remaining=settling_outputs;
  int phase=0;
  float previous_i=0, previous_q=0;
  bool have_previous=false;
  SignalMetrics metrics;
  bool measure=false;
public:
  void set_frequency_correction(double hz) { mixer.set_correction(hz); }
  SignalMetrics take_metrics() { auto snapshot=metrics; metrics=SignalMetrics{}; return snapshot; }
  void configure(int width_hz, bool measure_signal=false) {
    measure=measure_signal;
    anti_alias.configure(input_rate, 20000);
    channel.configure(output_rate, width_hz/2.0);
    metrics=SignalMetrics{};
    reset();
  }
  void reset() {
    anti_alias.reset(); channel.reset(); mixer.reset(); phase=0;
    warmup_remaining=settling_outputs;
    have_previous=false; previous_i=previous_q=0;
  }
  bool push(float i,float q,double &out) {
    anti_alias.push(i,q);
    if (++phase != decimation) return false;
    phase=0;
    if(measure) metrics.input_power.add(double(i)*i+double(q)*q);
    anti_alias.value(i,q);
    mixer.apply(i,q);
    channel.push(i,q); channel.value(i,q);
    if(measure) metrics.filtered_power.add(double(i)*i+double(q)*q);
    // Zero-filled FIR startup can have negligible amplitude and undefined
    // phase. Emit silence during settling, preserving the exact output rate.
    if(warmup_remaining>0) {
      --warmup_remaining;
      if(measure) metrics.discriminator.add(0);
      out=0;
      return true;
    }
    double angle=0;
    if (have_previous)
      angle=std::atan2(double(q)*previous_i-double(i)*previous_q,
                       double(i)*previous_i+double(q)*previous_q);
    previous_i=i; previous_q=q; have_previous=true;
    // Match legacy 12 kS/s discriminator amplitude at 48 kS/s.
    double sample=angle*(65536.0/pi);
    if(measure) {
      metrics.discriminator.add(sample);
      if(sample < -32768.0 || sample > 32767.0) ++metrics.over_int16;
    }
    out=sample;
    return true;
  }
};
}
#endif
