#ifndef RTL_AFC_CONFIG_H
#define RTL_AFC_CONFIG_H
#include <cerrno>
#include <cmath>
#include <cstdio>
#include <cstdlib>

namespace rtl_dsp {
struct AfcConfig {
  double min_snr_db=6.0, min_concentration=0.90, max_offset_hz=8000.0, initial_hz=0.0;

  static bool read(const char *name, double &value, double low, double high) {
    const char *raw=std::getenv(name);
    if(!raw) return true;
    char *end=nullptr;
    errno=0;
    const double x=std::strtod(raw,&end);
    if(errno || end==raw || *end || !std::isfinite(x) || x<low || x>high) {
      std::fprintf(stderr,"%s must be a finite number in [%g, %g]\n",name,low,high);
      return false;
    }
    value=x;
    return true;
  }
  bool load() {
    return read("DSD_RTL_AFC_MIN_SNR_DB",min_snr_db,-100,100) &&
           read("DSD_RTL_AFC_MIN_CONCENTRATION",min_concentration,0,1) &&
           read("DSD_RTL_AFC_MAX_OFFSET_HZ",max_offset_hz,0,24000) &&
           read("DSD_RTL_AFC_INITIAL_HZ",initial_hz,-max_offset_hz,max_offset_hz);
  }
};
}
#endif
