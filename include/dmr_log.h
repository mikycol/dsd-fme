#ifndef DSD_FME_DMR_LOG_H
#define DSD_FME_DMR_LOG_H
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

enum dmr_log_mode { DMR_FULL, DMR_NORMAL, DMR_QUIET };
extern enum dmr_log_mode dmr_logging;

static inline enum dmr_log_mode dmr_log_parse(const char *s)
{
  if (!s || !*s || !strcmp(s,"full")) return DMR_FULL;
  if (!strcmp(s,"normal")) return DMR_NORMAL;
  if (!strcmp(s,"quiet")) return DMR_QUIET;
  fprintf(stderr,"WARNING: unknown DSD_LOG_MODE, using full\n");
  return DMR_FULL;
}

// Keep argument evaluation intact. Only suppress decoder trace formatting.
// Startup, operational errors and file writes continue to use normal stdio.
#if defined(__GNUC__)
__attribute__((format(printf,1,2)))
#endif
static inline int dmr_trace(const char *fmt, ...)
{
  if (dmr_logging != DMR_FULL) return 0;
  va_list args;
  va_start(args,fmt);
  int result = vfprintf(stderr,fmt,args);
  va_end(args);
  return result;
}

static inline void dmr_log_sync(int *active, int found)
{
  if (dmr_logging == DMR_NORMAL && *active != found)
    fprintf(stderr, "DMR sync %s\n", found ? "acquired" : "lost");
  *active = found;
}

static inline void dmr_log_event(const char *kind, unsigned slot)
{
  if (dmr_logging == DMR_NORMAL)
    fprintf(stderr, "LRRP %s slot=%u\n", kind, slot+1);
}
#endif
