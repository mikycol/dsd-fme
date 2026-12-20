// g++ -std=c++11 -O2 -pthread -Iinclude tests/rtl_telemetry_test.cpp -o /tmp/rtl-test
#include "rtl_spectrum_diagnostics.h"
#include "rtl_telemetry.hpp"
#include <cassert>
#include <cstring>
#include <thread>
#include <vector>

int main() {
  using namespace rtl_dsp;
  Telemetry metrics;
  char out[512];
  metrics.report(out,sizeof out,true,0,0);
  assert(!out[0]);
  metrics.enable(true);
  SpectrumDiagnostics a,b;
  AfcControl ctrl,ref;
  const auto n=SpectrumDiagnostics::bins;
  std::vector<int16_t> iq(2*n);
  for(int bin : {20,20,20,20,132}) {
    for(std::size_t k=0;k<n;++k) {
      double phase=2*pi*bin*k/n;
      iq[2*k]=int16_t(std::round(80*std::cos(phase)));
      iq[2*k+1]=int16_t(std::round(80*std::sin(phase)));
    }
    for(int i=0;i<8;i++) {
      a.observe(iq.data(),iq.size());
      b.observe(iq.data(),iq.size());
    }
    double p=0;
    auto m=a.take_center_estimate(input_rate,8000,&p);
    auto r=b.take_center_estimate(input_rate,8000);
    assert(m.windows==8 && m.accepted==r.accepted && m.hz==r.hz);
    assert(m.snr_db==r.snr_db && m.concentration==r.concentration);
    assert(std::abs(p-6400)<5);
    double before=ctrl.correction();
    ctrl.update(m); ref.update(r);
    metrics.observe(m.hz,m.accepted,before,ctrl.correction(),p);
    assert(ctrl.correction()==ref.correction());
  }
  metrics.report(out,sizeof out,true,13,456);
  assert(strstr(out,"afc_samples=5 accepted=4 rejected=1 afc_changes=2"));
  assert(strstr(out,"last_accepted=0 correction_hz=2000.0 excess_dbfs=-7.1"));
  assert(strstr(out,"iq_drops_total=13 pcm_drops_total=456"));
  metrics.report(out,sizeof out,false,13,456);
  assert(strstr(out,"afc_enabled=0 afc_samples=0") && !strstr(out,"offset_hz"));
  metrics.observe(0,false,0,0,0);
  metrics.report(out,sizeof out,true,0,0);
  assert(strstr(out,"last_offset_hz=na") && strstr(out,"excess_dbfs=na"));
  std::thread producer([&]{
    for(int i=0;i<10000;i++) metrics.observe(i,i%2,0,0,1);
  });
  unsigned total=0;
  for(int i=0;i<=100;i++) {
    if(i==100) producer.join();
    metrics.report(out,sizeof out,true,0,0);
    unsigned samples,accepted,rejected;
    assert(sscanf(out," afc_enabled=1 afc_samples=%u accepted=%u rejected=%u",
                  &samples,&accepted,&rejected)==3);
    assert(samples==accepted+rejected);
    total+=samples;
  }
  assert(total==10000);
  metrics.enable(false);
  metrics.report(out,sizeof out,true,0,0);
  assert(!out[0]);
}
