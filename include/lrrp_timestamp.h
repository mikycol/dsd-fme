// Calendar validation and reception-time formatting for location reports.
#ifndef LRRP_TIMESTAMP_H
#define LRRP_TIMESTAMP_H

#include <stddef.h>
#include <time.h>

static inline int lrrp_valid_calendar(int year, int month, int day,
                                     int hour, int minute, int second)
{
  const int days[] = {31,28,31,30,31,30,31,31,30,31,30,31};
  if (year < 2000 || year > 9999 || month < 1 || month > 12 ||
      hour < 0 || hour > 23 || minute < 0 || minute > 59 ||
      second < 0 || second > 59) return 0;
  const int leap = year % 4 == 0 && (year % 100 != 0 || year % 400 == 0);
  return day >= 1 && day <= days[month-1] + (month == 2 && leap);
}

// Use one local-time snapshot, following the existing event log convention.
// Device-reported time is not a substitute for reception time.
static inline int lrrp_format_received_time(const struct tm *received,
                                           char *buffer, size_t size)
{
  return received && strftime(buffer,size,"%Y/%m/%d\t%H:%M:%S\t",received) != 0;
}
#endif
