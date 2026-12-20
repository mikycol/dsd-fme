#ifndef DSD_RTL_TELEMETRY_H
#define DSD_RTL_TELEMETRY_H
#include <stddef.h>
#ifdef __cplusplus
extern "C" {
#endif
void rtl_telemetry_enable(int enabled);
void rtl_telemetry_report(char *out, size_t capacity);
#ifdef __cplusplus
}
#endif
#endif
