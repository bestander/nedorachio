#include "schedule.h"

#include "esphome/core/time.h"

#include <algorithm>
#include <cstdlib>
#include <ctime>

namespace esphome {
namespace nedorachio {

void local_tm_from_epoch(uint32_t epoch, struct tm &lt) {
  const ESPTime t = ESPTime::from_epoch_local(static_cast<time_t>(epoch));
  lt = {};
  lt.tm_sec = t.second;
  lt.tm_min = t.minute;
  lt.tm_hour = t.hour;
  lt.tm_mday = t.day_of_month;
  lt.tm_mon = t.month - 1;
  lt.tm_year = t.year - 1900;
  lt.tm_wday = t.day_of_week - 1;
}

namespace {

// Like mktime() for local wall-clock fields. ESPHome keeps libc on UTC, so mktime() is only
// used to roll over out-of-range days; ESPTime then applies the configured time zone.
time_t local_mktime(struct tm fields) {
  fields.tm_isdst = 0;
  if (mktime(&fields) == -1)
    return -1;
  ESPTime t{};
  t.second = fields.tm_sec;
  t.minute = fields.tm_min;
  t.hour = fields.tm_hour;
  t.day_of_week = fields.tm_wday + 1;
  t.day_of_month = fields.tm_mday;
  t.day_of_year = fields.tm_yday + 1;
  t.month = fields.tm_mon + 1;
  t.year = fields.tm_year + 1900;
  t.recalc_timestamp_local();
  return t.timestamp;
}

// Local midnight of the day the current week began (offset_days = 0) or the next one begins (7).
time_t week_boundary(uint32_t epoch, int week_start_dow, int offset_days, struct tm &day) {
  local_tm_from_epoch(epoch, day);
  const int dow = (day.tm_wday + 6) % 7;
  day.tm_mday += offset_days - ((dow - week_start_dow + 7) % 7);
  day.tm_hour = 0;
  day.tm_min = 0;
  day.tm_sec = 0;
  mktime(&day);  // normalise the date for the caller
  return local_mktime(day);
}

uint32_t next_schedule_opportunity_epoch(uint32_t earliest_epoch, bool ha_time_valid, const GlobalConfig &g) {
  if (earliest_epoch == 0)
    return 0;
  uint32_t t = earliest_epoch;
  for (int step = 0; step < 14; step++) {
    struct tm lt {};
    local_tm_from_epoch(t, lt);
    const int dow = (lt.tm_wday + 6) % 7;
    if (is_blackout_day(dow, g.blackout_weekday_bitmask)) {
      struct tm next_day = lt;
      next_day.tm_hour = 0;
      next_day.tm_min = 0;
      next_day.tm_sec = 0;
      next_day.tm_mday += 1;
      time_t next_ts = local_mktime(next_day);
      if (next_ts == -1)
        return t;
      t = static_cast<uint32_t>(next_ts);
      continue;
    }
    if (in_watering_window(lt.tm_hour, lt.tm_min, g))
      return t;

    const int now_min = lt.tm_hour * 60 + lt.tm_min;
    const int start_min = g.schedule_start_hour * 60 + g.schedule_start_minute;
    const int end_min = g.schedule_end_hour * 60 + g.schedule_end_minute;
    struct tm candidate = lt;
    candidate.tm_hour = g.schedule_start_hour;
    candidate.tm_min = g.schedule_start_minute;
    candidate.tm_sec = 0;
    if (start_min < end_min) {
      if (now_min >= start_min)
        candidate.tm_mday += 1;
    }
    time_t candidate_ts = local_mktime(candidate);
    if (candidate_ts == -1)
      return t;
    if (static_cast<uint32_t>(candidate_ts) < t) {
      candidate.tm_mday += 1;
      candidate_ts = local_mktime(candidate);
      if (candidate_ts == -1)
        return t;
    }
    t = std::max(t, static_cast<uint32_t>(candidate_ts));
  }
  return t;
}

}  // namespace

bool in_watering_window(int hour, int minute, const GlobalConfig &g) {
  const int now_min = hour * 60 + minute;
  const int start_min = g.schedule_start_hour * 60 + g.schedule_start_minute;
  const int end_min = g.schedule_end_hour * 60 + g.schedule_end_minute;
  if (start_min == end_min)
    return false;
  if (start_min < end_min)
    return start_min <= now_min && now_min < end_min;
  return now_min >= start_min || now_min < end_min;
}

bool is_blackout_day(int dow_mon0, int blackout_weekday_bitmask) {
  return ((blackout_weekday_bitmask >> dow_mon0) & 1) != 0;
}

int calendar_week_id(uint32_t epoch, bool ha_time_valid, int week_start_dow) {
  if (epoch == 0)
    return 0;
  struct tm day {};
  week_boundary(epoch, week_start_dow, 0, day);
  return (day.tm_year + 1900) * 10000 + (day.tm_mon + 1) * 100 + day.tm_mday;
}

int maybe_apply_week_reset(ZoneRuntime *zones, int week_id_shadow, int current_week_id) {
  if (current_week_id == 0)
    return week_id_shadow;
  if (week_id_shadow == 0)
    return current_week_id;
  if (week_id_shadow == current_week_id)
    return week_id_shadow;
  for (int i = 0; i < kNumZones; i++) {
    zones[i].weekly_delivered = 0.0f;
  }
  return current_week_id;
}



float effective_rain_mm_this_week(const OperationalConfig &cfg, uint32_t now_epoch) {
  const uint32_t ttl_s = static_cast<uint32_t>(cfg.global.rain_mm_max_age_hours * 3600.0f);
  if (cfg.rain_mm_last_pushed_epoch == 0 || now_epoch - cfg.rain_mm_last_pushed_epoch > ttl_s)
    return 0.0f;
  return std::max(0.0f, cfg.rain_mm_this_week);
}

float rain_credit_gallons_per_zone(float rain_mm, const GlobalConfig &g) {
  if (g.rain_credit_mm_per_step <= 0.0f)
    return 0.0f;
  return std::max(0.0f, rain_mm * (g.rain_credit_gallons_per_zone_per_step / g.rain_credit_mm_per_step));
}

float effective_weekly_goal(float goal, float rain_mm, const GlobalConfig &g) {
  const float credit = rain_credit_gallons_per_zone(rain_mm, g);
  return std::max(0.0f, goal - credit);
}

bool zone_has_weekly_deficit(const OperationalConfig &cfg, const ZoneRuntime &zone, int zone_id, uint32_t now_epoch) {
  const float goal = cfg.zones[zone_id - 1].weekly_goal_gallons;
  if (goal <= 0.0f)
    return false;
  const float rain_mm = effective_rain_mm_this_week(cfg, now_epoch);
  const float target = effective_weekly_goal(goal, rain_mm, cfg.global);
  const float delivered = zone.weekly_delivered;
  return delivered < target;
}

bool zone_cooldown_elapsed(const ZoneRuntime &zone, uint32_t now_epoch, uint32_t cooldown_seconds) {
  if (cooldown_seconds == 0 || zone.last_attempt_epoch == 0)
    return true;
  return now_epoch >= zone.last_attempt_epoch + cooldown_seconds;
}

int pick_next_zone_round_robin(const OperationalConfig &cfg, const ZoneRuntime *zones, uint32_t now_epoch,
                               bool respect_cooldown) {
  const uint32_t cooldown_s = static_cast<uint32_t>(cfg.global.attempt_cooldown_minutes * 60.0f);
  const int start = cfg.last_served_zone_id;
  for (int offset = 1; offset <= kNumZones; offset++) {
    const int zid = ((start + offset - 1) % kNumZones) + 1;
    if (((cfg.zones_enabled_bitmask >> (zid - 1)) & 1) == 0)
      continue;
    if (!zone_has_weekly_deficit(cfg, zones[zid - 1], zid, now_epoch))
      continue;
    if (respect_cooldown && !zone_cooldown_elapsed(zones[zid - 1], now_epoch, cooldown_s))
      continue;
    return zid;
  }
  return 0;
}

void update_scheduled_next_epochs(const OperationalConfig &cfg, ZoneRuntime *zones, uint32_t now_epoch,
                                  bool ha_time_valid) {
  for (int i = 0; i < kNumZones; i++)
    zones[i].scheduled_next_epoch = 0;

  if (!cfg.fallback_schedule_enabled || now_epoch == 0 || !ha_time_valid)
    return;

  const uint32_t cooldown_s = static_cast<uint32_t>(cfg.global.attempt_cooldown_minutes * 60.0f);
  const float rain_mm = effective_rain_mm_this_week(cfg, now_epoch);

  for (int zid = 1; zid <= kNumZones; zid++) {
    if (((cfg.zones_enabled_bitmask >> (zid - 1)) & 1) == 0)
      continue;
    const auto &zcfg = cfg.zones[zid - 1];
    auto &zs = zones[zid - 1];
    const float goal = zcfg.weekly_goal_gallons;
    if (goal <= 0.0f)
      continue;
    const float target = effective_weekly_goal(goal, rain_mm, cfg.global);
    const float delivered = zs.weekly_delivered;
    const bool goal_met = delivered >= target;

    uint32_t next_eligible = 0;
    if (goal_met) {
      struct tm day {};
      next_eligible = static_cast<uint32_t>(week_boundary(now_epoch, cfg.global.week_start_dow, 7, day));
    } else if (zs.last_attempt_epoch > 0 && cooldown_s > 0) {
      next_eligible = next_schedule_opportunity_epoch(zs.last_attempt_epoch + cooldown_s, ha_time_valid, cfg.global);
    } else {
      next_eligible = next_schedule_opportunity_epoch(now_epoch, ha_time_valid, cfg.global);
    }
    zones[zid - 1].scheduled_next_epoch = next_eligible;
  }
}

}  // namespace nedorachio
}  // namespace esphome
