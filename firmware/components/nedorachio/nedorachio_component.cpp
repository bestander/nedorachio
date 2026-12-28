#include "nedorachio_component.h"

#include "esphome/core/helpers.h"
#include "esphome/core/log.h"

#include <Arduino.h>

#include <cmath>

namespace esphome {
namespace nedorachio {

static const char *const TAG = "nedorachio";
static constexpr uint32_t kSettingsMagic = 0x4E445331u;

static float &setting_ref(ZoneConfig &z, ZoneSetting setting) {
  switch (setting) {
    case ZoneSetting::START_MIN_PSI:
      return z.start_minimum_psi;
    case ZoneSetting::START_MAX_PSI:
      return z.start_maximum_psi;
    case ZoneSetting::RUNNING_MIN_PSI:
      return z.minimum_running_psi;
    case ZoneSetting::MIN_FLOW:
      return z.min_flow_gpm;
    case ZoneSetting::MAX_FLOW:
      return z.max_flow_gpm;
    default:
      return z.weekly_goal_gallons;
  }
}

void NedorachioComponent::setup() {
  this->last_tick_ms_ = millis();
  this->zone_gallons_pref_ = global_preferences->make_preference<ZoneGallonsPersistV1>(fnv1_hash("nedorachio_zone_gallons_v1"), true);
  this->load_persisted_gallons_();
  this->apply_config_profile_();
  if (this->engine_ != nullptr) {
    this->file_settings_ = this->current_settings_();
    this->settings_pref_ =
        global_preferences->make_preference<SettingsPersistV1>(fnv1_hash("nedorachio_settings_v1"), true);
    SettingsPersistV1 stored{};
    if (this->settings_pref_.load(&stored) && stored.magic == kSettingsMagic) {
      this->apply_settings_(stored);
      ESP_LOGI(TAG, "restored settings saved from Home Assistant");
    }
  }
  ESP_LOGI(TAG, "Nedorachio component ready");
}

void NedorachioComponent::load_persisted_gallons_() {
  if (this->engine_ == nullptr)
    return;
  ZoneGallonsPersistV1 stored{};
  if (this->zone_gallons_pref_.load(&stored) && stored.magic == 0x4E5A4731u) {
    this->persisted_ = stored;
    for (int i = 0; i < kNumZones; i++) {
      this->engine_->set_zone_gallons_total(i + 1, stored.gallons[i]);
      ESP_LOGI(TAG, "restored zone %d gallons_total=%.2f", i + 1, stored.gallons[i]);
    }
    return;
  }
  this->persisted_ = {};
}

void NedorachioComponent::sync_persisted_gallons_() {
  if (this->engine_ == nullptr)
    return;
  bool changed = false;
  for (int i = 0; i < kNumZones; i++) {
    const float current = this->engine_->zone_gallons_total(i + 1);
    if (current == this->persisted_.gallons[i])
      continue;
    this->persisted_.gallons[i] = current;
    changed = true;
  }
  if (!changed)
    return;
  this->persisted_.magic = 0x4E5A4731u;
  if (this->zone_gallons_pref_.save(&this->persisted_)) {
    ESP_LOGI(TAG, "persisted zone gallons totals");
  } else {
    ESP_LOGW(TAG, "failed to persist zone gallons totals (NVS full?)");
  }
}

uint32_t NedorachioComponent::now_epoch_() const {
  if (this->time_ == nullptr)
    return 0;
  auto now = this->time_->now();
  if (!now.is_valid())
    return 0;
  return static_cast<uint32_t>(now.timestamp);
}

bool NedorachioComponent::ha_time_valid_() const {
  if (this->time_ == nullptr)
    return false;
  return this->time_->now().is_valid();
}

void NedorachioComponent::apply_config_profile_() {
  if (this->engine_ == nullptr)
    return;
  if (this->config_profile_.empty()) {
    ESP_LOGW(TAG, "config_profile empty — engine not configured");
    return;
  }
  OperationalConfig cfg;
  if (parse_config_json(this->config_profile_, cfg)) {
    this->engine_->apply_config(cfg);
    this->engine_->refresh_schedule_plan(this->now_epoch_(), this->ha_time_valid_());
    ESP_LOGI(TAG,
             "Config profile loaded (%u bytes) zones=0x%02x z1_goal=%.0fg z1_next=%u window=%02d:%02d-%02d:%02d "
             "max_attempt=%.0fm",
             (unsigned) this->config_profile_.size(), cfg.zones_enabled_bitmask, cfg.zones[0].weekly_goal_gallons,
             this->engine_->zone_scheduled_next(1), cfg.global.schedule_start_hour, cfg.global.schedule_start_minute,
             cfg.global.schedule_end_hour, cfg.global.schedule_end_minute, cfg.global.max_attempt_minutes);
  } else {
    ESP_LOGW(TAG, "Failed to parse config_profile JSON (%u bytes)", (unsigned) this->config_profile_.size());
  }
}

SettingsPersistV1 NedorachioComponent::current_settings_() const {
  SettingsPersistV1 out{};
  out.week_start_dow = this->engine_->week_start_day();
  for (int i = 0; i < kSettingsZones; i++) {
    const ZoneConfig &z = this->engine_->zone_config(i + 1);
    out.zones[i] = {z.weekly_goal_gallons, z.start_minimum_psi, z.start_maximum_psi,
                    z.minimum_running_psi, z.min_flow_gpm,      z.max_flow_gpm};
  }
  return out;
}

void NedorachioComponent::apply_settings_(const SettingsPersistV1 &settings) {
  this->engine_->set_week_start_day(settings.week_start_dow);
  for (int i = 0; i < kSettingsZones; i++) {
    ZoneConfig z = this->engine_->zone_config(i + 1);
    const ZoneSettingsV1 &s = settings.zones[i];
    z.weekly_goal_gallons = s.weekly_goal_gallons;
    z.start_minimum_psi = s.start_minimum_psi;
    z.start_maximum_psi = s.start_maximum_psi;
    z.minimum_running_psi = s.minimum_running_psi;
    z.min_flow_gpm = s.min_flow_gpm;
    z.max_flow_gpm = s.max_flow_gpm;
    this->engine_->set_zone_config(i + 1, z);
  }
  this->engine_->refresh_schedule_plan(this->now_epoch_(), this->ha_time_valid_());
}

void NedorachioComponent::save_settings_(uint32_t magic) {
  SettingsPersistV1 settings = this->current_settings_();
  settings.magic = magic;
  if (!this->settings_pref_.save(&settings) || !global_preferences->sync())
    ESP_LOGW(TAG, "failed to save settings");
}

float NedorachioComponent::get_zone_setting(int zone_id, ZoneSetting setting) const {
  if (this->engine_ == nullptr || zone_id < 1 || zone_id > kNumZones)
    return NAN;
  ZoneConfig z = this->engine_->zone_config(zone_id);
  return setting_ref(z, setting);
}

void NedorachioComponent::set_zone_setting(int zone_id, ZoneSetting setting, float value) {
  if (this->engine_ == nullptr || zone_id < 1 || zone_id > kSettingsZones || !std::isfinite(value) || value < 0.0f)
    return;
  ZoneConfig z = this->engine_->zone_config(zone_id);
  setting_ref(z, setting) = value;
  if (z.start_minimum_psi >= z.start_maximum_psi || z.min_flow_gpm >= z.max_flow_gpm) {
    ESP_LOGW(TAG, "zone %d: rejected setting, minimum must stay below maximum", zone_id);
    return;
  }
  this->engine_->set_zone_config(zone_id, z);
  this->engine_->refresh_schedule_plan(this->now_epoch_(), this->ha_time_valid_());
  this->save_settings_(kSettingsMagic);
}

void NedorachioComponent::set_week_start_day(int dow_mon0) {
  if (this->engine_ == nullptr || dow_mon0 < 0 || dow_mon0 > 6)
    return;
  this->engine_->set_week_start_day(dow_mon0);
  this->engine_->refresh_schedule_plan(this->now_epoch_(), this->ha_time_valid_());
  this->save_settings_(kSettingsMagic);
}

void NedorachioComponent::reset_settings() {
  if (this->engine_ == nullptr)
    return;
  this->apply_settings_(this->file_settings_);
  this->save_settings_(0);
}

void NedorachioComponent::on_zone_weekly_delivered(int zone_id, float gallons) {
  if (this->engine_ == nullptr || zone_id < 1 || zone_id > kNumZones)
    return;
  if (std::isnan(gallons))
    return;
  const uint32_t now = this->now_epoch_();
  this->engine_->on_zone_weekly_delivered(zone_id, gallons, now);
  ESP_LOGI(TAG, "HA zone %d weekly_delivered=%.2f epoch_now=%u", zone_id, gallons, now);
}

void NedorachioComponent::on_zone_last_watering(int zone_id, uint32_t epoch) {
  if (this->engine_ == nullptr || zone_id < 1 || zone_id > kNumZones)
    return;
  // ESPHome homeassistant sensor passes unavailable as NaN -> (uint32_t)-1.
  if (epoch == UINT32_MAX)
    return;
  const uint32_t now = this->now_epoch_();
  const bool ha_ok = this->ha_time_valid_();
  this->engine_->set_zone_last_finished(zone_id, epoch, now, ha_ok);
  this->published_last_finished_[zone_id - 1] = epoch;
  ESP_LOGI(TAG, "HA zone %d last_watering=%u ha_time=%d epoch_now=%u scheduled_next=%u", zone_id, epoch, ha_ok, now,
           this->engine_->zone_scheduled_next(zone_id));
}

HaPublishRequest NedorachioComponent::consume_ha_publish_request() {
  HaPublishRequest req = this->pending_ha_publish_;
  this->pending_ha_publish_ = {};
  return req;
}

void NedorachioComponent::sync_ha_publish_from_engine_() {
  if (this->engine_ == nullptr)
    return;
  for (int zid = 1; zid <= kNumZones; zid++) {
    const uint32_t lf = this->engine_->zone_last_finished_epoch(zid);
    if (lf == this->published_last_finished_[zid - 1])
      continue;
    this->published_last_finished_[zid - 1] = lf;
    if (this->pending_ha_publish_.zone == 0) {
      this->pending_ha_publish_.zone = zid;
      this->pending_ha_publish_.epoch = lf;
      ESP_LOGI(TAG, "queue HA publish zone %d last_watering=%u", zid, lf);
    }
  }
}

void NedorachioComponent::loop() {
  const uint32_t now_ms = millis();
  if (now_ms - this->last_tick_ms_ < 1000)
    return;
  this->last_tick_ms_ = now_ms;

  if (this->engine_ != nullptr) {
    this->engine_->tick(this->now_epoch_(), now_ms, this->ha_time_valid_());
    this->sync_persisted_gallons_();
    this->sync_ha_publish_from_engine_();
  }
}

float NedorachioComponent::get_zone_scheduled_next(int zone_id) const {
  if (this->engine_ == nullptr || zone_id < 1 || zone_id > kNumZones)
    return 0;
  return static_cast<float>(this->engine_->zone_scheduled_next(zone_id));
}

float NedorachioComponent::get_zone_gallons_total(int zone_id) const {
  if (this->engine_ == nullptr)
    return 0.0f;
  return this->engine_->zone_gallons_total(zone_id);
}

float NedorachioComponent::get_zone_weekly_goal_gallons(int zone_id) const {
  if (this->engine_ == nullptr)
    return 0.0f;
  return this->engine_->zone_weekly_goal_gallons(zone_id);
}

float NedorachioComponent::get_rain_credit_mm_per_step() const {
  if (this->engine_ == nullptr)
    return 0.0f;
  return this->engine_->rain_credit_mm_per_step();
}

float NedorachioComponent::get_rain_credit_gallons_per_zone_per_step() const {
  if (this->engine_ == nullptr)
    return 0.0f;
  return this->engine_->rain_credit_gallons_per_zone_per_step();
}

int NedorachioComponent::get_last_completed_zone() const {
  if (this->engine_ == nullptr)
    return 0;
  return this->engine_->last_completed_zone();
}

float NedorachioComponent::get_last_run_gallons() const {
  if (this->engine_ == nullptr)
    return 0.0f;
  return this->engine_->last_run_gallons();
}

uint32_t NedorachioComponent::get_gallons_completion_sequence() const {
  if (this->engine_ == nullptr)
    return 0;
  return this->engine_->gallons_completion_sequence();
}

int NedorachioComponent::get_currently_running_zone() const {
  if (this->engine_ == nullptr)
    return 0;
  return this->engine_->currently_on_zone();
}

const char *NedorachioComponent::get_current_phase() const {
  if (this->engine_ == nullptr)
    return "idle";
  return this->engine_->current_phase();
}

const char *NedorachioComponent::get_last_run_outcome() const {
  if (this->engine_ == nullptr)
    return "";
  return this->engine_->last_run_outcome();
}

bool NedorachioComponent::request_zone_on(int zone_id) {
  if (this->engine_ == nullptr) {
    ESP_LOGW(TAG, "zone_on(%d): engine not ready", zone_id);
    return false;
  }
  const uint32_t epoch = this->now_epoch_();
  const bool ok = this->engine_->request_zone_on(zone_id, epoch);
  ESP_LOGI(TAG, "HA zone_on(%d) epoch=%u ha_time=%d -> %s phase=%s actual=%d", zone_id, epoch,
           this->ha_time_valid_(), ok ? "accepted" : "rejected", this->engine_->current_phase(),
           this->engine_->zone_actual_state(zone_id));
  return ok;
}

bool NedorachioComponent::request_zone_off(int zone_id) {
  if (this->engine_ == nullptr) {
    ESP_LOGW(TAG, "zone_off(%d): engine not ready", zone_id);
    return false;
  }
  const uint32_t epoch = this->now_epoch_();
  const bool ok = this->engine_->request_zone_off(zone_id, epoch);
  ESP_LOGI(TAG, "HA zone_off(%d) epoch=%u -> %s phase=%s actual=%d on_zone=%d", zone_id, epoch,
           ok ? "accepted" : "rejected", this->engine_->current_phase(), this->engine_->zone_actual_state(zone_id),
           this->engine_->currently_on_zone());
  return ok;
}

bool NedorachioComponent::get_zone_actual_state(int zone_id) const {
  if (this->engine_ == nullptr)
    return false;
  return this->engine_->zone_actual_state(zone_id);
}

}  // namespace nedorachio
}  // namespace esphome
