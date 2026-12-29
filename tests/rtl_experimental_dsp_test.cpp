#include "rtl_experimental_dsp.h"
#include "rtl_spectrum_diagnostics.h"
#include "lrrp_timestamp.h"
#include <cstring>
#include <cassert>
#include <cmath>
#include <cstdio>
#include <vector>

// Reproduce the callback's byte-minus-127 representation, including
// the half-count bias that used to pass the AFC gates on quiet channels.
static void test_rotated_iq() {
  using namespace rtl_dsp;
  const std::size_t n=SpectrumDiagnostics::bins;
  std::vector<int16_t> raw(2*n);
  std::vector<float> iq(2*n);
  AfcConfig cfg;
  cfg.min_snr_db=4;
  for(int hz : {0,2700,7200,7500}) {
    SpectrumDiagnostics spec;
    AfcControl control;
    Receiver rx;
    rx.configure(12500);
    control.reset(rx,hz ? hz : 7200);
    uint32_t seed=12345;
    for(int pass=0;pass<4;++pass) {
      for(int block=0;block<8;++block) {
        for(std::size_t j=0;j<2*n;++j) {
          seed=1664525u*seed+1013904223u;
          // Four equally likely values centered on 0.5 after conversion.
          raw[j]=int(seed>>30)-1;
          if(hz) {
            const double a=2*pi*hz*(j/2)/input_rate;
            raw[j]+=int(std::round(32*(j%2 ? std::sin(a) : std::cos(a))));
          }
        }
        center_rotated_iq(raw.data(),iq.data(),iq.size());
        assert(spec.observe(iq.data(),iq.size()));
      }
      const auto m=spec.take_center_estimate(input_rate,cfg);
      control.update(m);
      if(!hz) {
        assert(!m.accepted && control.correction()==7200);
      } else {
        assert(m.accepted && std::abs(m.hz-hz)<50);
        rx.set_frequency_correction(control.correction());
      }
    }
    if(hz) {
      double sum=0, sample=0;
      int count=0;
      for(std::size_t j=0;j<n;++j)
        if(rx.push(iq[2*j],iq[2*j+1],sample) && ++count>200) sum+=sample;
      assert(count>200 && std::abs(sum/(count-200)*output_rate/131072.0)<50);
    }
    std::printf("Rotated IQ: input %d Hz (0=noise), AFC %.1f Hz\n",hz,control.correction());
  }
}

int main() {
  test_rotated_iq();
  using namespace rtl_dsp;
  for (int width : {12000,12500,16000,24000}) {
    for (int freq : {-1944,-648,648,1944}) {
      Receiver rx; rx.configure(width);
      int count=0, stable=0; double sum=0;
      for (int n=0;n<input_rate/10;++n) {
        double a=2*pi*freq*n/input_rate; double out=0;
        if (rx.push(float(100*std::cos(a)),float(100*std::sin(a)),out)) {
          ++count;
          if(count>400) { sum+=out; ++stable; }
        }
      }
      assert(count==output_rate/10);
      assert(std::abs(sum/stable - double(freq)*131072/output_rate)<5);
      rx.reset();
      double sample=0;
      for(int n=0;n<decimation-1;++n) assert(!rx.push(1,0,sample));
      assert(rx.push(1,0,sample));
    }
  }
  // Direct channel-filter response, passband and stopband.
  for(int freq : {1944,18000}) {
    ComplexFir<129> filter; filter.configure(output_rate,6250);
    float i=0,q=0;
    for(int n=0;n<2000;++n) {
      double a=2*pi*freq*n/output_rate;
      filter.push(float(std::cos(a)),float(std::sin(a)));
      filter.value(i,q);
    }
    double magnitude=std::hypot(i,q);
    assert(freq==1944 ? magnitude>0.95 : magnitude<0.01);
  }
  // A continuous-phase synthetic 4FSK sequence, not captured radio traffic.
  // 4800 symbols/s gives 210 IQ pairs/symbol and 10 output samples/symbol.
  // Check all four levels, polarity and symbol timing after the known FIR delay.
  const int levels[]={-3,-1,1,3,1,-3,3,-1};
  const int symbols=256;
  Receiver rx; rx.configure(12500,true);
  std::vector<double> pcm;
  double phase=0;
  for(int symbol=0;symbol<symbols;++symbol) {
    double frequency=648.0*levels[symbol%8];
    for(int k=0;k<input_rate/4800;++k) {
      phase+=2*pi*frequency/input_rate;
      double out=0;
      if(rx.push(float(std::round(100*std::cos(phase))),
                 float(std::round(100*std::sin(phase))),out))
        pcm.push_back(out);
    }
  }
  assert(pcm.size()==std::size_t(symbols*10));
  // FIR delay = 256/21 + 64 output samples; discriminator adds half
  // a sample, while the first decimation output is at input index 20.
  // The nearest symbol-center PCM index is 10*symbol+81.
  double maximum_error_hz=0;
  for(int symbol=10;symbol<symbols-10;++symbol) {
    double measured=double(pcm[10*symbol+81])*output_rate/131072.0;
    double expected=648.0*levels[symbol%8];
    maximum_error_hz=std::max(maximum_error_hz,std::abs(measured-expected));
  }
  assert(maximum_error_hz<256.0);
  auto metrics=rx.take_metrics();
  assert(metrics.input_power.count==pcm.size());
  assert(metrics.filtered_power.count==pcm.size());
  assert(metrics.discriminator.count==pcm.size());
  assert(metrics.input_power.mean()>9800 && metrics.input_power.mean()<10200);
  assert(metrics.filtered_power.mean()>5000);
  assert(metrics.discriminator.ac_rms()>1000);
  assert(metrics.over_int16==0);
  assert(rx.take_metrics().discriminator.count==0);
  std::printf("4FSK synthetic symbol-center maximum error: %.2f Hz\n",maximum_error_hz);
  // Regression: a biased wide-range discriminator can exceed INT16,
  // while all useful variations fit once its DC component is removed.
  {
    PcmOutput output;
    Moments post;
    uint64_t clipped=0;
    const double input[]={38000,40000,42000,44000};
    int16_t corrected[4]={};
    for(int block=0;block<120;++block)
      output.process(input,4,true,corrected,&post,&clipped);
    assert(std::abs(output.dc_estimate()-41000)<1);
    assert(std::abs(corrected[0]+3000)<2);
    assert(std::abs(corrected[1]+1000)<2);
    assert(std::abs(corrected[2]-1000)<2);
    assert(std::abs(corrected[3]-3000)<2);
    post=Moments{}; clipped=0;
    output.process(input,4,true,corrected,&post,&clipped);
    assert(clipped==0 && post.count==4);
    output.reset();
    output.process(input,4,false,corrected,&post,&clipped);
    assert(clipped==4 && corrected[0]==32767);
  }

  // Deterministic noisy, frequency-biased, continuous-phase synthetic 4FSK.
  // Validate the same floating-point FM/DC/PCM path used by the runtime.
  for(int offset : {-1000,1000}) {
    Receiver biased;
    biased.configure(12500);
    PcmOutput output;
    Moments post;
    uint64_t clipped=0;
    uint32_t rng=12345;
    auto noise=[&rng]() {
      rng=rng*1664525u+1013904223u;
      return 6.0*double(rng>>8)/16777216.0-3.0;
    };
    double a=0;
    std::vector<double> raw;
    const int n_symbols=512;
    for(int symbol=0;symbol<n_symbols;++symbol) {
      const double f=offset+648.0*levels[symbol%8];
      for(int k=0;k<input_rate/4800;++k) {
        a+=2*pi*f/input_rate;
        double out=0;
        const float i=float(std::round(100*std::cos(a)+noise()));
        const float q=float(std::round(100*std::sin(a)+noise()));
        if(biased.push(i,q,out)) raw.push_back(out);
      }
    }
    assert(raw.size()==std::size_t(n_symbols*10));
    std::vector<int16_t> corrected(raw.size());
    for(std::size_t pos=0;pos<raw.size();pos+=80) {
      const auto count=std::min<std::size_t>(80,raw.size()-pos);
      output.process(raw.data()+pos,count,true,corrected.data()+pos,&post,&clipped);
    }
    double max_error=0;
    for(int symbol=200;symbol<n_symbols-10;++symbol) {
      const double measured=double(corrected[10*symbol+81])*output_rate/131072.0;
      max_error=std::max(max_error,std::abs(measured-648.0*levels[symbol%8]));
    }
    std::printf("Noisy 4FSK offset %+d Hz: maximum error %.2f Hz, PCM clips %llu\n",
                offset,max_error,(unsigned long long)clipped);
    assert(max_error<350);
    assert(clipped==0);
  }
  // FFT regression with exactly bin-centred complex laboratory tones.
  // Check positive, negative and zero frequency, power and window reset.
  {
    SpectrumDiagnostics spectrum;
    const std::size_t n=SpectrumDiagnostics::bins;
    const double bin_hz=double(input_rate)/n;
    std::vector<int16_t> iq(2*n);
    assert(!spectrum.observe(iq.data(),2*n-2));
    for(int bin : {-31,0,31}) {
      for(std::size_t k=0;k<n;++k) {
        const double a=2*pi*bin*k/n;
        iq[2*k]=int16_t(std::round(80*std::cos(a)));
        iq[2*k+1]=int16_t(std::round(80*std::sin(a)));
      }
      assert(spectrum.observe(iq.data(),iq.size()));
      assert(spectrum.observe(iq.data(),iq.size()));
      const auto m=spectrum.take_summary(input_rate,24000);
      assert(m.windows==2);
      assert(std::abs(m.peak_hz-bin*bin_hz)<0.01);
      assert(std::abs(m.analysis_power_dbfs-10*std::log10(6400.0/32768.0))<0.1);
      assert(spectrum.take_summary(input_rate,24000).windows==0);
    }
    std::puts("FFT frequency and power tests passed");
  }

  // Reference model of legacy 12 kS/s rectangular averaging, phase
  // discriminator and x4 sample repetition. Feed identical synthetic IQ
  // into both implementations, without USB, network or live radio traffic.
  // This checks the DSP stages, not the complete legacy DSD-FME decoder.
  for(int tone : {-4000,-1000,0,1000,4000}) {
    Receiver experimental;
    experimental.configure(12500);
    constexpr int legacy_rate=12000;
    constexpr int factor=input_rate/legacy_rate;
    int count=0, legacy_count=0, used=0, legacy_used=0;
    int si=0,sq=0,prev_i=0,prev_q=0;
    double exp_sum=0,legacy_sum=0;
    for(int k=0;k<input_rate/10;++k) {
      const double a=2*pi*tone*k/input_rate;
      const int i=int(std::round(80*std::cos(a)));
      const int q=int(std::round(80*std::sin(a)));
      double sample=0;
      if(experimental.push(float(i),float(q),sample)) {
        ++count;
        if(count>400) { exp_sum+=sample; ++used; }
      }
      si+=i; sq+=q;
      if((k+1)%factor==0) {
        const double angle=std::atan2(double(sq)*prev_i-double(si)*prev_q,
                                      double(si)*prev_i+double(sq)*prev_q);
        const int legacy_sample=int(angle*16384.0/pi);
        prev_i=si; prev_q=sq; si=sq=0;
        legacy_count+=4;
        if(legacy_count>400) { legacy_sum+=4*legacy_sample; legacy_used+=4; }
      }
    }
    const double expected=double(tone)*131072/output_rate;
    const double exp_mean=exp_sum/used, legacy_mean=legacy_sum/legacy_used;
    assert(count==output_rate/10 && legacy_count==count);
    assert(std::abs(exp_mean-expected)<10);
    assert(std::abs(legacy_mean-expected)<10);
    std::printf("Synthetic tone %+d Hz: reference %.2f, experimental %.2f (PCM units)\n",
                tone,legacy_mean,exp_mean);
  }
  // AFC: independent synthetic signals only. Estimate the center before
  // the channel FIR, then verify the phase-continuous correction.
  {
    SpectrumDiagnostics spec;
    AfcControl control;
    const std::size_t n=SpectrumDiagnostics::bins;
    std::vector<int16_t> iq(2*n);
    uint32_t rng=54321;
    auto noise=[&rng](double amplitude) {
      rng=rng*1664525u+1013904223u;
      return amplitude*(2.0*double(rng>>8)/16777216.0-1.0);
    };
    auto estimate=[&](double f1,double f2,double amplitude,double second,double noise_amp) {
      for(int w=0;w<8;++w) {
        for(std::size_t k=0;k<n;++k) {
          const double t=double(w*n+k)/input_rate;
          const double a=2*pi*f1*t,b=2*pi*f2*t;
          iq[2*k]=int16_t(std::round(amplitude*std::cos(a)+second*std::cos(b)+noise(noise_amp)));
          iq[2*k+1]=int16_t(std::round(amplitude*std::sin(a)+second*std::sin(b)+noise(noise_amp)));
        }
        assert(spec.observe(iq.data(),iq.size()));
      }
      return spec.take_center_estimate(input_rate,8000);
    };
    for(int seed : {-7500,0,7500}) {
      Receiver rx;
      rx.configure(12500);
      for(int pass=0;pass<2;++pass) {
        rx.reset();
        control.reset(rx,seed);
        assert(!control.update(CenterEstimate{}) && control.correction()==seed);
        // Verify the first settled block before any valid AFC estimate.
        int used=0;
        for(int k=0;k<input_rate/50;++k) {
          const double a=2*pi*(seed+648)*k/input_rate;
          double out;
          if(rx.push(80*std::cos(a),80*std::sin(a),out) && k>input_rate/100) {
            assert(std::abs(out*output_rate/131072.0-648)<2);
            ++used;
          }
        }
        assert(used>400);
        CenterEstimate next;
        next.hz=seed+200;
        next.accepted=true;
        assert(!control.update(next) && !control.update(next));
        assert(control.correction()==seed);
        assert(control.update(next) && control.correction()==next.hz);
      }
    }
    for(int offset : {0,-4000,4000}) {
      control.reset();
      for(int window=0;window<8;++window) {
        const auto m=estimate(offset,0,70,0,5);
        assert(m.accepted && std::abs(m.hz-offset)<50);
        control.update(m);
        if(window<2) assert(control.correction()==0);
      }
      assert(std::abs(control.correction()-offset)<50);
      Receiver rx;
      rx.configure(12500);
      rx.set_frequency_correction(control.correction());
      double sum=0; int count=0,used=0;
      for(int k=0;k<input_rate/10;++k) {
        const double a=2*pi*offset*k/input_rate;
        double out=0;
        if(rx.push(float(80*std::cos(a)),float(80*std::sin(a)),out)) {
          if(++count>400) { sum+=out; ++used; }
        }
      }
      assert(count==output_rate/10);
      assert(std::abs(sum/used*output_rate/131072.0)<50);
      std::printf("AFC synthetic offset %+d Hz: correction %.1f Hz\n",offset,control.correction());
    }
    // Slow drift. The same candidate moves by less than the consistency gate.
    for(int offset : {4200,4400,4600,4800}) {
      const auto m=estimate(offset,0,70,0,5);
      assert(m.accepted);
      control.update(m);
      assert(std::abs(control.correction()-offset)<50);
    }
    const double held=control.correction();
    for(const auto m : {estimate(0,0,0,0,25),estimate(-8000,8000,45,45,3),
                         estimate(12000,0,70,0,3)}) {
      assert(!m.accepted);
      assert(!control.update(m));
      assert(control.correction()==held);
    }
    control.reset();
    assert(control.correction()==0);
    std::puts("AFC drift, noise, ambiguous and out-of-range spectrum tests passed");
  }
  // Removing live diagnostics must not change the emitted samples.
  {
    Receiver quiet, measured;
    quiet.configure(12500);
    measured.configure(12500,true);
    for(int k=0;k<input_rate/100;++k) {
      const double phase=2*pi*1944*k/input_rate;
      const float i=float(80*std::cos(phase)), q=float(80*std::sin(phase));
      double a=0,b=0;
      const bool ready=quiet.push(i,q,a);
      assert(ready==measured.push(i,q,b));
      if(ready) assert(a==b);
    }
    assert(quiet.take_metrics().discriminator.count==0);
    assert(measured.take_metrics().discriminator.count==output_rate/100);
    PcmOutput quiet_pcm, measured_pcm;
    Moments post;
    uint64_t clipped=0;
    const double input[]={38000,40000,42000,44000};
    int16_t a[4],b[4];
    for(int k=0;k<120;++k) {
      quiet_pcm.process(input,4,true,a);
      measured_pcm.process(input,4,true,b,&post,&clipped);
      assert(std::memcmp(a,b,sizeof(a))==0);
    }
  }

  // Calendar bounds and the stable seven-column TSV timestamp prefix.
  {
    assert(lrrp_valid_calendar(2026,12,16,16,0,1));
    assert(lrrp_valid_calendar(2030,1,1,0,0,0));
    assert(lrrp_valid_calendar(2028,2,29,23,59,59));
    assert(!lrrp_valid_calendar(2026,2,29,0,0,0));
    assert(!lrrp_valid_calendar(2100,2,29,0,0,0));
    assert(!lrrp_valid_calendar(2026,4,31,0,0,0));
    assert(!lrrp_valid_calendar(2026,13,1,0,0,0));
    assert(!lrrp_valid_calendar(2026,12,16,24,0,0));
    assert(!lrrp_valid_calendar(2026,12,16,16,60,0));
    assert(!lrrp_valid_calendar(2026,12,16,16,0,60));
    struct tm received{};
    received.tm_year=126; received.tm_mon=11; received.tm_mday=16;
    received.tm_hour=16; received.tm_min=0; received.tm_sec=1;
    char prefix[32];
    assert(lrrp_format_received_time(&received,prefix,sizeof(prefix)));
    assert(std::strcmp(prefix,"2026/12/16\t16:00:01\t")==0);
    assert(!lrrp_format_received_time(nullptr,prefix,sizeof(prefix)));
    std::puts("Reception timestamp and calendar regression tests passed");
  }
  std::puts("RTL DSP synthetic tests passed");
}
