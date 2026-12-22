#ifndef DSD_RTL_TELEMETRY_HPP
#define DSD_RTL_TELEMETRY_HPP
#include "rtl_spectrum_diagnostics.h"
#include <chrono>
#include <atomic>
#include <mutex>
#include <cmath>
#include <cstdio>
#include <cstdint>

namespace rtl_dsp {
// One producer (demodulator), one consumer (decoder). No I/O under the lock.
class Telemetry {
  using Clock=std::chrono::steady_clock;
  Clock::time_point last_change{};
  bool have_change=false;
  struct Window {
    unsigned offset_fail=0, snr_fail=0, concentration_fail=0, no_power=0, unstable=0;
    double snr_sum=0, snr_min=0, snr_max=0, concentration_sum=0;
    unsigned noise_count=0;
    double noise_sum=0;
    unsigned would_accept[4]={};
    unsigned samples=0, accepted=0, changed=0;
    double offset=0, correction=0, power_sum=0;
    bool last_valid=false, last_accepted=false;
  };
  Window current;
  bool compare=true;
  std::mutex guard;
  std::atomic<bool> active{false};
public:
  void enable(bool on, bool compare_thresholds=true) {
    std::lock_guard<std::mutex> lock(guard);
    current=Window{};
    have_change=false;
    compare=compare_thresholds;
    active.store(on);
  }
  bool enabled() const { return active.load(std::memory_order_relaxed); }
  void reset_age() {
    std::lock_guard<std::mutex> lock(guard);
    have_change=false;
  }
  void observe(const CenterEstimate &m, bool stable, double before, double after, double power,
               const AfcConfig &cfg=AfcConfig{}) {
    std::lock_guard<std::mutex> lock(guard);
    if(!enabled()) return;
    ++current.samples;
    if(m.noise_bin_power>0) {
      current.noise_sum+=m.noise_bin_power;
      ++current.noise_count;
    }
    current.accepted+=m.accepted;
    current.unstable+=m.accepted && !stable;
    if(before!=after) {
      ++current.changed;
      last_change=Clock::now();
      have_change=true;
    }
    using Gate=CenterEstimate::Gate;
    switch(m.gate) {
      case Gate::Offset: ++current.offset_fail; break;
      case Gate::Snr: ++current.snr_fail; break;
      case Gate::Concentration: ++current.concentration_fail; break;
      case Gate::NoPower: ++current.no_power; break;
      case Gate::Pass: break;
    }
    if(m.gate!=Gate::NoPower) {
      if(compare) for(unsigned i=0;i<4;++i)
        current.would_accept[i]+=m.evaluate(cfg,3.0+i)==Gate::Pass;
      if(current.samples-current.no_power==1) current.snr_min=current.snr_max=m.snr_db;
      current.snr_min=std::min(current.snr_min,m.snr_db);
      current.snr_max=std::max(current.snr_max,m.snr_db);
      current.snr_sum+=m.snr_db;
      current.concentration_sum+=m.concentration;
    }
    current.offset=m.hz;
    current.last_valid=power>0;
    current.last_accepted=m.accepted;
    current.correction=after;
    current.power_sum+=power;
  }
  void report(char *out, std::size_t capacity, bool afc, uint64_t iq, uint64_t pcm) {
    if(!capacity) return;
    out[0]=0;
    Window w;
    bool include_comparison;
    long long age=-1;
    {
      std::lock_guard<std::mutex> lock(guard);
      if(!enabled()) return;
      if(have_change && afc)
        age=std::chrono::duration_cast<std::chrono::seconds>(Clock::now()-last_change).count();
      include_comparison=compare;
      w=current;
      current=Window{};
    }
    char values[160]="", age_text[32]="na";
    char quality[192]="snr_avg_db=na snr_min_db=na snr_max_db=na concentration_avg=na";
    if(age>=0) std::snprintf(age_text,sizeof age_text,"%lld",age);
    const unsigned valid=w.samples-w.no_power;
    if(valid) std::snprintf(quality,sizeof quality,
      "snr_avg_db=%.2f snr_min_db=%.2f snr_max_db=%.2f concentration_avg=%.4f",
      w.snr_sum/valid,w.snr_min,w.snr_max,w.concentration_sum/valid);
    if(w.samples) {
      char hz[32]="na", db[32]="na";
      if(w.last_valid) std::snprintf(hz,sizeof hz,"%.1f",w.offset);
      if(w.power_sum>0) std::snprintf(db,sizeof db,"%.1f",
        10.0*std::log10(w.power_sum/(w.samples*2.0*128.0*128.0)));
      std::snprintf(values,sizeof values,
        " last_offset_hz=%s last_accepted=%d correction_hz=%.1f excess_dbfs=%s",
        hz,int(w.last_accepted),w.correction,db);
    }
    char noise[32]="na", comparison[192]="";
    if(w.noise_count) std::snprintf(noise,sizeof noise,"%.2f",
      10.0*std::log10(w.noise_sum/(w.noise_count*2.0*128.0*128.0)));
    if(include_comparison) std::snprintf(comparison,sizeof comparison,
      " afc_would_accept_3db=%u afc_would_accept_4db=%u"
      " afc_would_accept_5db=%u afc_would_accept_6db=%u",
      w.would_accept[0],w.would_accept[1],w.would_accept[2],w.would_accept[3]);
    std::snprintf(out,capacity,
      " afc_enabled=%d afc_samples=%u accepted=%u rejected=%u afc_changes=%u%s"
      " iq_drops_total=%llu pcm_drops_total=%llu"
      " afc_reject_offset=%u afc_reject_snr=%u afc_reject_concentration=%u"
      " afc_reject_no_power=%u afc_unstable=%u %s afc_age_sec=%s noise_floor_dbfs_bin=%s%s",
      int(afc),w.samples,w.accepted,w.samples-w.accepted,w.changed,values,
      (unsigned long long)iq,(unsigned long long)pcm,
      w.offset_fail,w.snr_fail,w.concentration_fail,w.no_power,w.unstable,quality,age_text,noise,comparison);
  }
};
}
#endif
