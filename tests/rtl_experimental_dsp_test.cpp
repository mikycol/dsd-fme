#include "rtl_experimental_dsp.h"
#include <cassert>
#include <cmath>
#include <cstdio>
#include <vector>

int main() {
  using namespace rtl_dsp;
  for (int width : {12000,12500,16000,24000}) {
    for (int freq : {-1944,-648,648,1944}) {
      Receiver rx; rx.configure(width);
      int count=0, stable=0; double sum=0;
      for (int n=0;n<input_rate/10;++n) {
        double a=2*pi*freq*n/input_rate; int16_t out=0;
        if (rx.push(float(100*std::cos(a)),float(100*std::sin(a)),out)) {
          ++count;
          if(count>400) { sum+=out; ++stable; }
        }
      }
      assert(count==output_rate/10);
      assert(std::abs(sum/stable - double(freq)*131072/output_rate)<5);
      rx.reset();
      int16_t sample=0;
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
  Receiver rx; rx.configure(12500);
  std::vector<int16_t> pcm;
  double phase=0;
  for(int symbol=0;symbol<symbols;++symbol) {
    double frequency=648.0*levels[symbol%8];
    for(int k=0;k<input_rate/4800;++k) {
      phase+=2*pi*frequency/input_rate;
      int16_t out=0;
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
  assert(metrics.clipped==0);
  assert(rx.take_metrics().discriminator.count==0);
  std::printf("4FSK synthetic symbol-center maximum error: %.2f Hz\n",maximum_error_hz);
  std::puts("RTL DSP synthetic tests passed");
}
