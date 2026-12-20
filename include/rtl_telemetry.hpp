#ifndef DSD_RTL_TELEMETRY_HPP
#define DSD_RTL_TELEMETRY_HPP
#include <atomic>
#include <mutex>
#include <cmath>
#include <cstdio>
#include <cstdint>

namespace rtl_dsp {
// One producer (demodulator), one consumer (decoder). No I/O under the lock.
class Telemetry {
  struct Window {
    unsigned samples=0, accepted=0, changed=0;
    double offset=0, correction=0, power_sum=0;
    bool last_valid=false, last_accepted=false;
  };
  Window current;
  std::mutex guard;
  std::atomic<bool> active{false};
public:
  void enable(bool on) {
    std::lock_guard<std::mutex> lock(guard);
    current=Window{};
    active.store(on);
  }
  bool enabled() const { return active.load(std::memory_order_relaxed); }
  void observe(double offset, bool accepted, double before, double after, double power) {
    std::lock_guard<std::mutex> lock(guard);
    if(!enabled()) return;
    ++current.samples;
    current.accepted+=accepted;
    current.changed+=(before!=after);
    current.offset=offset;
    current.last_valid=power>0;
    current.last_accepted=accepted;
    current.correction=after;
    current.power_sum+=power;
  }
  void report(char *out, std::size_t capacity, bool afc, uint64_t iq, uint64_t pcm) {
    if(!capacity) return;
    out[0]=0;
    Window w;
    {
      std::lock_guard<std::mutex> lock(guard);
      if(!enabled()) return;
      w=current;
      current=Window{};
    }
    char values[160]="";
    if(w.samples) {
      char hz[32]="na", db[32]="na";
      if(w.last_valid) std::snprintf(hz,sizeof hz,"%.1f",w.offset);
      if(w.power_sum>0) std::snprintf(db,sizeof db,"%.1f",
        10.0*std::log10(w.power_sum/(w.samples*2.0*128.0*128.0)));
      std::snprintf(values,sizeof values,
        " last_offset_hz=%s last_accepted=%d correction_hz=%.1f excess_dbfs=%s",
        hz,int(w.last_accepted),w.correction,db);
    }
    std::snprintf(out,capacity,
      " afc_enabled=%d afc_samples=%u accepted=%u rejected=%u afc_changes=%u%s"
      " iq_drops_total=%llu pcm_drops_total=%llu",
      int(afc),w.samples,w.accepted,w.samples-w.accepted,w.changed,values,
      (unsigned long long)iq,(unsigned long long)pcm);
  }
};
}
#endif
