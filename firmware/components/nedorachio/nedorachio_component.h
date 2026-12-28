#pragma once

#include "engine.h"
#include "json_io.h"

#include "esphome/components/time/real_time_clock.h"
#include "esphome/core/component.h"
#include "esphome/core/preferences.h"

namespace esphome {
namespace nedorachio {

struct HaPublishRequest {
  int zone{0};
  uint32_t epoch{0};
};

struct ZoneSettingsV1 {
  float weekly_goal_gallons;
  float start_minimum_psi;
  float start_maximum_psi;
  float minimum_running_psi;
  float min_flow_gpm;
  float max_flow_gpm;
};

// Zones with Home Assistant controls. Kept small: flash storage on the device is tight.
static constexpr int kSettingsZones = 4;

struct SettingsPersistV1 {
  uint32_t magic;
  int32_t week_start_dow;
  ZoneSettingsV1 zones[kSettingsZones];
};

enum class ZoneSetting { GOAL, START_MIN_PSI, START_MAX_PSI, RUNNING_MIN_PSI, MIN_FLOW, MAX_FLOW };

struct ZoneGallonsPersistV1 {
  uint32_t magic{0x4E5A4731u};
  float gallons[kNumZones]{};
};

class NedorachioComponent : public esphome::Component {
 public:
  void set_time(esphome::time::RealTimeClock *time) { this->time_ = time; }
  void set_engine(IrrigationEngine *engine) { this->engine_ = engine; }
  void set_config_profile(const std::string &profile) { this->config_profile_ = profile; }

  void setup() override;
  void loop() override;

  void on_zone_last_watering(int zone_id, uint32_t epoch);
  void on_zone_weekly_delivered(int zone_id, float gallons);

  HaPublishRequest consume_ha_publish_request();

  float get_zone_setting(int zone_id, ZoneSetting setting) const;
  void set_zone_setting(int zone_id, ZoneSetting setting, float value);
  int get_week_start_day() const { return this->engine_ == nullptr ? 0 : this->engine_->week_start_day(); }
  void set_week_start_day(int dow_mon0);
  void reset_settings();
  const char *get_alarm_reason() const { return this->engine_ == nullptr ? "none" : this->engine_->alarm_reason(); }
  void clear_alarm() {
    if (this->engine_ != nullptr)
      this->engine_->clear_alarm();
  }

  bool request_zone_on(int zone_id);
  bool request_zone_off(int zone_id);
  bool get_zone_actual_state(int zone_id) const;

  float get_zone_scheduled_next(int zone_id) const;
  float get_zone_gallons_total(int zone_id) const;
  float get_zone_weekly_goal_gallons(int zone_id) const;
  float get_rain_credit_mm_per_step() const;
  float get_rain_credit_gallons_per_zone_per_step() const;
  int get_last_completed_zone() const;
  float get_last_run_gallons() const;
  uint32_t get_gallons_completion_sequence() const;
  int get_currently_running_zone() const;
  const char *get_current_phase() const;
  const char *get_last_run_outcome() const;
  uint32_t now_epoch_for_rain() const { return this->now_epoch_(); }

  void set_fallback_schedule_enabled(bool enabled) {
    if (this->engine_ != nullptr)
      this->engine_->set_fallback_schedule_enabled(enabled);
  }
  bool fallback_schedule_enabled() const {
    if (this->engine_ == nullptr)
      return true;
    return this->engine_->fallback_schedule_enabled();
  }
  void set_rain_mm_this_week(float mm, uint32_t epoch) {
    if (this->engine_ != nullptr)
      this->engine_->set_rain_mm_this_week(mm, epoch);
  }

 protected:
  uint32_t now_epoch_() const;
  bool ha_time_valid_() const;
  void apply_config_profile_();
  void sync_ha_publish_from_engine_();

  esphome::time::RealTimeClock *time_{nullptr};
  IrrigationEngine *engine_{nullptr};
  std::string config_profile_;
  uint32_t last_tick_ms_{0};
  uint32_t published_last_finished_[kNumZones]{};
  HaPublishRequest pending_ha_publish_{};
  ESPPreferenceObject zone_gallons_pref_{};
  ZoneGallonsPersistV1 persisted_{};

  ESPPreferenceObject settings_pref_{};
  SettingsPersistV1 file_settings_{};

  SettingsPersistV1 current_settings_() const;
  void apply_settings_(const SettingsPersistV1 &settings);
  void save_settings_(uint32_t magic);
  void load_persisted_gallons_();
  void sync_persisted_gallons_();
};

}  // namespace nedorachio
}  // namespace esphome
