#include "rtl_experimental_dsp.h"
#include <cassert>
#include <cmath>
#include <cstdio>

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
  std::puts("RTL DSP synthetic tests passed");
}
