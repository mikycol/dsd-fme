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
  char out[1024];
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
    assert(m.noise_bin_power>0 && m.noise_bin_power==r.noise_bin_power);
    assert(m.windows==8 && m.accepted==r.accepted && m.hz==r.hz);
    assert(m.snr_db==r.snr_db && m.concentration==r.concentration);
    assert(std::abs(p-6400)<5);
    double before=ctrl.correction();
    bool stable=ctrl.update(m); ref.update(r);
    metrics.observe(m,stable,before,ctrl.correction(),p);
    assert(ctrl.correction()==ref.correction());
  }
  metrics.report(out,sizeof out,true,13,456);
  assert(strstr(out,"afc_samples=5 accepted=4 rejected=1 afc_changes=2"));
  assert(strstr(out,"last_accepted=0 correction_hz=2000.0 excess_dbfs=-7.1"));
  assert(strstr(out,"iq_drops_total=13 pcm_drops_total=456"));
  assert(strstr(out,"afc_reject_offset=1") && strstr(out,"afc_unstable=2"));
  metrics.report(out,sizeof out,true,0,0);
  assert(strstr(out,"afc_age_sec=") && !strstr(out,"afc_age_sec=na"));
  metrics.report(out,sizeof out,false,13,456);
  assert(strstr(out,"afc_enabled=0 afc_samples=0") && !strstr(out,"offset_hz"));
  metrics.reset_age();
  metrics.observe(CenterEstimate{},false,0,0,0);
  metrics.report(out,sizeof out,true,0,0);
  assert(strstr(out,"last_offset_hz=na") && strstr(out,"excess_dbfs=na"));
  assert(strstr(out,"afc_reject_no_power=1") && strstr(out,"snr_avg_db=na") && strstr(out,"afc_age_sec=na"));
  CenterEstimate e;
  e.hz=-8000; e.snr_db=6; e.concentration=.90; e.classify(AfcConfig{});
  assert(e.accepted);
  metrics.observe(e,true,1,1,1);
  e.concentration=.80; e.classify(AfcConfig{});
  metrics.observe(e,false,1,1,1);
  e.snr_db=4; e.classify(AfcConfig{});
  metrics.observe(e,false,1,1,1);
  e.hz=8001; e.classify(AfcConfig{});
  metrics.observe(e,false,1,1,1);
  metrics.report(out,sizeof out,true,0,0);
  assert(strstr(out,"accepted=1 rejected=3 afc_changes=0"));
  assert(strstr(out,"afc_reject_offset=1 afc_reject_snr=1 afc_reject_concentration=1"));
  assert(strstr(out,"afc_reject_no_power=0 afc_unstable=0"));
  assert(strstr(out,"snr_avg_db=5.00 snr_min_db=4.00 snr_max_db=6.00 concentration_avg=0.8250"));
  assert(strstr(out,"afc_would_accept_6db=1"));
  AfcConfig cfg;
  setenv("DSD_RTL_AFC_MIN_SNR_DB","4.0",1);
  setenv("DSD_RTL_AFC_MIN_CONCENTRATION","0.95",1);
  setenv("DSD_RTL_AFC_MAX_OFFSET_HZ","7500",1);
  unsetenv("DSD_RTL_AFC_INITIAL_HZ");
  assert(cfg.load() && cfg.initial_hz==0);
  for(const char *bad : {"7500.1","-7501","inf","nan","7500hz",""}) {
    setenv("DSD_RTL_AFC_INITIAL_HZ",bad,1);
    assert(!cfg.load());
  }
  for(const char *value : {"-7500","7500","0"}) {
    setenv("DSD_RTL_AFC_INITIAL_HZ",value,1);
    assert(cfg.load() && cfg.initial_hz==std::atof(value));
  }
  assert(cfg.load() && cfg.min_snr_db==4 && cfg.min_concentration==.95 && cfg.max_offset_hz==7500);
  e.hz=-7500; e.concentration=.95;
  for(double snr : {2.99,3.,4.,5.,6.}) {
    e.snr_db=snr;
    e.classify(cfg);
    assert(e.accepted==(snr>=4));
    metrics.observe(e,false,0,0,1,cfg);
  }
  e.hz=7501; e.classify(cfg);
  metrics.observe(e,false,0,0,1,cfg);
  e.hz=0; e.concentration=.94; e.classify(cfg);
  metrics.observe(e,false,0,0,1,cfg);
  metrics.observe(CenterEstimate{},false,0,0,0,cfg);
  metrics.report(out,sizeof out,true,0,0);
  assert(strstr(out,"afc_samples=8 accepted=3 rejected=5"));
  assert(strstr(out,"afc_would_accept_3db=4 afc_would_accept_4db=3 afc_would_accept_5db=2 afc_would_accept_6db=1"));
  metrics.report(out,sizeof out,true,0,0);
  assert(strstr(out,"afc_would_accept_3db=0 afc_would_accept_4db=0 afc_would_accept_5db=0 afc_would_accept_6db=0"));
  for(const char *bad : {"","nan","inf","4x","1e999","101"}) {
    setenv("DSD_RTL_AFC_MIN_SNR_DB",bad,1);
    assert(!cfg.load());
  }
  std::thread producer([&]{
    for(int i=0;i<10000;i++) metrics.observe(e,false,0,0,1);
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
  metrics.enable(true,false);
  e.noise_bin_power=32768.0/10000;
  metrics.observe(e,false,0,0,1);
  metrics.report(out,sizeof out,true,0,0);
  assert(strstr(out,"noise_floor_dbfs_bin=-40.00"));
  assert(!strstr(out,"afc_would_accept_"));
  metrics.report(out,sizeof out,true,0,0);
  assert(strstr(out,"noise_floor_dbfs_bin=na"));
  metrics.enable(false);
  metrics.report(out,sizeof out,true,0,0);
  assert(!out[0]);
}
