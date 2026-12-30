// Host tests for the real firmware engine (hardware stubbed).
#include "engine.h"
#include "schedule.h"
#include <Arduino.h>
#include <cstdio>
#include <cstdlib>
#include <cstring>

using namespace esphome;
using namespace esphome::nedorachio;

static int failures = 0;
#define CHECK(c) do { if (!(c)) { std::printf("FAIL %s:%d %s\n", __func__, __LINE__, #c); failures++; } } while (0)

// Mon 2026-12-28 23:30 America/New_York
static const uint32_t MON_NIGHT = 1798518600u;

struct Rig {
  IrrigationEngine e;
  output::BinaryOutput out[kNumZones];
  sensor::Sensor psi, gpm, total;
  binary_sensor::BinarySensor rain;
  uint32_t now{MON_NIGHT};
  OperationalConfig cfg;
  Rig() {
    for (int i = 0; i < kNumZones; i++) e.set_zone_output(i, &out[i]);
    e.set_sensors(&psi, &gpm, &total, &rain);
    cfg.zones_enabled_bitmask = 0x3;
    for (int i = 0; i < 2; i++) {
      cfg.zones[i].enabled = true;
      cfg.zones[i].weekly_goal_gallons = 400;
      cfg.zones[i].max_flow_gpm = 15;
    }
    e.apply_config(cfg);
    psi.state = 60;
    g_millis = 1000;
  }
  void run(int seconds) {
    for (int i = 0; i < seconds; i++) { g_millis += 1000; now++; e.tick(now, g_millis, true); }
  }
  bool start_manual(int zone) { bool ok = e.request_zone_on(zone, now); run(3); return ok; }
};

static void low_running_pressure_stops_and_latches() {
  Rig r; r.gpm.state = 10;
  CHECK(r.start_manual(1)); CHECK(r.out[0].on);
  r.run(100); CHECK(r.out[0].on);
  r.psi.state = 5; r.run(40);
  CHECK(!r.out[0].on);
  CHECK(!std::strcmp(r.e.last_run_outcome(), "cancelled_low_pressure"));
  CHECK(!std::strcmp(r.e.alarm_reason(), "low_pressure"));
}
static void high_flow_stops_and_latches() {
  Rig r; r.gpm.state = 10;
  CHECK(r.start_manual(1));
  r.run(100); r.gpm.state = 25; r.run(40);
  CHECK(!r.out[0].on);
  CHECK(!std::strcmp(r.e.alarm_reason(), "high_flow"));
}
static void brief_spike_is_ignored() {
  Rig r; r.gpm.state = 10;
  r.start_manual(1); r.run(100);
  r.gpm.state = 25; r.run(20); r.gpm.state = 10; r.run(20);
  CHECK(r.out[0].on);
}
static void leak_alarm_stays_latched_until_cleared() {
  Rig r; r.e.set_fallback_schedule_enabled(false); r.gpm.state = 2; r.run(400);
  CHECK(!std::strcmp(r.e.alarm_reason(), "leak_while_idle"));
  r.gpm.state = 0;
  r.e.set_fallback_schedule_enabled(true);
  CHECK(!r.e.request_zone_on(1, r.now));
  r.run(200);
  CHECK(!r.out[0].on && !r.out[1].on);
  r.e.clear_alarm();
  CHECK(r.start_manual(1)); CHECK(r.out[0].on);
}
static void flow_tail_between_runs_is_not_a_leak() {
  Rig r; r.e.set_fallback_schedule_enabled(false); r.gpm.state = 10;
  CHECK(r.start_manual(1));
  r.run(100);
  r.e.request_zone_off(1, r.now); r.run(15);  // meter still falling after the valve closes
  CHECK(r.start_manual(2)); r.run(360);
  r.e.request_zone_off(2, r.now); r.run(3);
  CHECK(!std::strcmp(r.e.alarm_reason(), "none"));
}
static void ha_can_lower_weekly_total() {
  Rig r;
  r.e.on_zone_weekly_delivered(1, 500, r.now);
  r.e.on_zone_weekly_delivered(1, 100, r.now);
  CHECK(r.e.zone_weekly_delivered(1) == 100);
}
static void ha_total_is_kept_when_ha_goes_quiet() {
  Rig r;
  r.e.on_zone_weekly_delivered(1, 400, r.now);
  r.e.on_zone_weekly_delivered(2, 400, r.now);
  r.gpm.state = 0; r.run(3600);
  CHECK(!r.out[0].on && !r.out[1].on);
}
static void week_resets_on_chosen_day() {
  Rig r;
  r.e.set_fallback_schedule_enabled(false);
  r.e.set_week_start_day(2);  // Wednesday
  r.run(60);
  r.e.on_zone_weekly_delivered(1, 400, r.now);
  r.now = MON_NIGHT + 86400; r.run(60);
  CHECK(r.e.zone_weekly_delivered(1) == 400);
  r.now = MON_NIGHT + 2 * 86400; r.run(60);
  CHECK(r.e.zone_weekly_delivered(1) < 400);
}
static void changing_week_day_keeps_the_count() {
  Rig r; r.e.set_fallback_schedule_enabled(false); r.run(60);
  r.e.on_zone_weekly_delivered(1, 250, r.now);
  r.e.set_week_start_day(6); r.run(60);
  CHECK(r.e.zone_weekly_delivered(1) == 250);
}
static void zone_limits_gate_scheduled_runs() {
  Rig r; r.psi.state = 83; r.gpm.state = 10; r.run(125);
  CHECK(r.out[0].on || r.out[1].on);
  Rig s; s.psi.state = 88; s.run(200);
  CHECK(!s.out[0].on && !s.out[1].on);
}
static void zero_goal_is_not_planned() {
  Rig r;
  ZoneConfig z = r.e.zone_config(1); z.weekly_goal_gallons = 0;
  r.e.set_zone_config(1, z); r.run(60);
  CHECK(r.e.zone_scheduled_next(1) == 0);
  CHECK(r.e.zone_scheduled_next(2) != 0);
}
static void next_week_start_survives_dst() {
  // Goal met on Mon 2027-03-08; clocks change on the 14th. Next Monday 00:00 EDT.
  Rig r; r.now = 1804525200u;
  r.e.on_zone_weekly_delivered(1, 500, r.now); r.run(60);
  CHECK(r.e.zone_scheduled_next(1) == 1805083200u);
}

static void watering_window_uses_local_time() {
  Rig r; r.now = MON_NIGHT - 5 * 3600 - 1800 + 60; r.gpm.state = 10; r.run(300);  // 18:01 local, 23:01 UTC
  CHECK(!r.out[0].on && !r.out[1].on);
  CHECK(r.e.zone_scheduled_next(1) == MON_NIGHT - 1800);  // 23:00 local
}

int main() {
  setenv("TZ", "UTC0", 1); tzset();  // as on the device
  low_running_pressure_stops_and_latches();
  high_flow_stops_and_latches();
  brief_spike_is_ignored();
  leak_alarm_stays_latched_until_cleared();
  flow_tail_between_runs_is_not_a_leak();
  ha_can_lower_weekly_total();
  ha_total_is_kept_when_ha_goes_quiet();
  week_resets_on_chosen_day();
  changing_week_day_keeps_the_count();
  zone_limits_gate_scheduled_runs();
  zero_goal_is_not_planned();
  next_week_start_survives_dst();
  watering_window_uses_local_time();
  std::printf("%d failures\n", failures);
  return failures ? 1 : 0;
}
