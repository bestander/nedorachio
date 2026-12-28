// Like ESPHome 2026: only ESPTime knows the time zone; libc stays on UTC.
#pragma once
#include <cstdlib>
#include <ctime>
namespace esphome {
struct ESPTime {
  int second, minute, hour, day_of_week, day_of_month, day_of_year, month, year;
  bool is_dst;
  time_t timestamp;
  static void zone(const char *tz) { setenv("TZ", tz, 1); tzset(); }
  static ESPTime from_epoch_local(time_t epoch) {
    zone("EST5EDT,M3.2.0,M11.1.0");
    struct tm t {};
    localtime_r(&epoch, &t);
    zone("UTC0");
    return {t.tm_sec, t.tm_min, t.tm_hour, t.tm_wday + 1, t.tm_mday, t.tm_yday + 1,
            t.tm_mon + 1, t.tm_year + 1900, t.tm_isdst > 0, epoch};
  }
  void recalc_timestamp_local() {
    struct tm t {};
    t.tm_sec = second; t.tm_min = minute; t.tm_hour = hour;
    t.tm_mday = day_of_month; t.tm_mon = month - 1; t.tm_year = year - 1900; t.tm_isdst = -1;
    zone("EST5EDT,M3.2.0,M11.1.0");
    timestamp = mktime(&t);
    zone("UTC0");
  }
};
}
