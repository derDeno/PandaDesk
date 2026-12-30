#include "pandadesk/mqtt.hpp"

#include <atomic>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <utility>

#include "cJSON.h"
#include "esp_log.h"
#include "esp_timer.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "pandadesk/settings.hpp"
#include "pandadesk/jiecang_transport.hpp"
#include "pandadesk/loctek_transport.hpp"
#include "pandacore/device_mqtt.hpp"

namespace pandadesk::mqtt {
namespace {
constexpr char kTag[] = "PandaDeskMQTT";
constexpr uint16_t kDefaultMinHeight = 600;
constexpr uint16_t kDefaultMaxHeight = 1250;
std::atomic<uint16_t> gMoveDurationMs{1000};
std::atomic<bool> gChildLockBusy{false};
bool gChildLockWanted = false;

bool desk_ready() { return jiecang_transport::is_ready() || loctek_transport::is_ready(); }

bool target_height_supported() { return jiecang_transport::supports_target_height(); }

bool presets_supported() {
  return !loctek_transport::is_configured() && jiecang_transport::supports_presets();
}

bool child_lock_supported() {
  return !loctek_transport::is_configured() && jiecang_transport::supports_child_lock();
}

uint32_t desk_sequence() {
  return loctek_transport::is_ready() ? loctek_transport::state_sequence()
                                      : jiecang_transport::state_sequence();
}

bool read_height(uint16_t *height) {
  return loctek_transport::is_ready() ? loctek_transport::height_tenths_cm(height)
                                      : jiecang_transport::height_tenths_cm(height);
}

jiecang_transport::MotionState desk_motion() {
  return loctek_transport::is_ready() ? loctek_transport::motion_state()
                                      : jiecang_transport::motion_state();
}

esp_err_t queue_desk_move(jiecang_transport::Direction direction, uint16_t duration_ms) {
  return loctek_transport::is_configured() ? loctek_transport::queue_move(direction, duration_ms)
                                           : jiecang_transport::queue_move(direction, duration_ms);
}

const char *desk_profile() {
  if (loctek_transport::is_ready()) return "loctek_flexispot_rj45";
  return jiecang_transport::profile_name();
}

bool load_height_limits(uint16_t *minimum, uint16_t *maximum) {
  *minimum = kDefaultMinHeight;
  *maximum = kDefaultMaxHeight;
  SettingsNamespace settings_nvs("device", NVS_READONLY);
  const esp_err_t result = settings_nvs.status();
  if (result == ESP_ERR_NVS_NOT_FOUND) return true;
  if (result != ESP_OK) return false;
  const esp_err_t min_result = nvs_get_u16(settings_nvs.handle(), "min_h_tenths", minimum);
  const esp_err_t max_result = nvs_get_u16(settings_nvs.handle(), "max_h_tenths", maximum);
  return (min_result == ESP_OK || min_result == ESP_ERR_NVS_NOT_FOUND) &&
         (max_result == ESP_OK || max_result == ESP_ERR_NVS_NOT_FOUND) &&
         *minimum < *maximum && *maximum <= 2000;
}

cJSON *make_state() {
  uint16_t minimum = 0, maximum = 0, height = 0;
  const bool has_limits = load_height_limits(&minimum, &maximum);
  const bool has_height = desk_ready() && read_height(&height);
  const auto motion = desk_motion();
  const char *profile = desk_profile();
  cJSON *state = cJSON_CreateObject();
  cJSON_AddBoolToObject(state, "ready", desk_ready());
  if (has_height) cJSON_AddNumberToObject(state, "height_cm", height / 10.0);
  else cJSON_AddNullToObject(state, "height_cm");
  if (motion == jiecang_transport::MotionState::unknown) cJSON_AddNullToObject(state, "moving");
  else cJSON_AddBoolToObject(state, "moving", motion == jiecang_transport::MotionState::moving);
  if (profile == nullptr) cJSON_AddNullToObject(state, "profile");
  else cJSON_AddStringToObject(state, "profile", profile);
  if (has_limits) {
    cJSON_AddNumberToObject(state, "min_height_cm", minimum / 10.0);
    cJSON_AddNumberToObject(state, "max_height_cm", maximum / 10.0);
  } else {
    cJSON_AddNullToObject(state, "min_height_cm");
    cJSON_AddNullToObject(state, "max_height_cm");
  }
  cJSON_AddNumberToObject(state, "move_duration_ms", gMoveDurationMs.load());
  bool locked = false;
  if (!loctek_transport::is_configured() && jiecang_transport::child_locked(&locked)) {
    cJSON_AddBoolToObject(state, "locked", locked);
  } else {
    cJSON_AddNullToObject(state, "locked");
  }
  cJSON *presets = cJSON_AddArrayToObject(state, "presets");
  for (uint8_t slot = 1; slot <= 4; ++slot) {
    uint16_t preset_height = 0;
    const bool known = presets_supported() && jiecang_transport::preset_height_tenths_cm(slot, &preset_height);
    cJSON_AddItemToArray(presets, known ? cJSON_CreateNumber(preset_height / 10.0) : cJSON_CreateNull());
  }
  cJSON *capabilities = cJSON_AddObjectToObject(state, "capabilities");
  cJSON_AddBoolToObject(capabilities, "profile_configured", desk_ready());
  cJSON_AddBoolToObject(capabilities, "move", desk_ready());
  cJSON_AddBoolToObject(capabilities, "stop", desk_ready());
  cJSON_AddBoolToObject(capabilities, "target_height", target_height_supported());
  cJSON_AddBoolToObject(capabilities, "presets", presets_supported());
  cJSON_AddBoolToObject(capabilities, "child_lock", child_lock_supported());
  return state;
}

unsigned capabilities() {
  return (desk_ready() ? 1 : 0) | (target_height_supported() ? 2 : 0) |
         (presets_supported() ? 4 : 0) | (child_lock_supported() ? 8 : 0);
}

void describe(const pandacore::device::mqtt::Discovery &discovery) {
  discovery.sensor("height", "Desk height", "{{ value_json.height_cm }}", "cm", "distance", "measurement");
  discovery.sensor("profile", "Desk profile", "{{ value_json.profile | default('unconfigured', true) }}");
  discovery.binary("ready", "Desk controller ready", "{{ 'ON' if value_json.ready else 'OFF' }}");
  discovery.binary("moving", "Desk moving",
                        "{{ 'ON' if value_json.moving == true else ('OFF' if value_json.moving == false else '') }}");
  const bool ready = desk_ready();
  discovery.button("up", "Move desk up", ready);
  discovery.button("down", "Move desk down", ready);
  discovery.button("stop", "Stop desk", ready);
  uint16_t minimum = 0, maximum = 0;
  if (target_height_supported() && load_height_limits(&minimum, &maximum)) {
    discovery.number("target_height", "Target height", "{{ value_json.height_cm }}",
                     minimum / 10.0, maximum / 10.0, 0.1, "cm", true);
  } else {
    discovery.remove("number", "target_height");
  }
  discovery.number("move_duration_ms", "Movement duration", "{{ value_json.move_duration_ms }}",
                         1, 5000, 1, "ms");
  discovery.number("min_height_cm", "Minimum height", "{{ value_json.min_height_cm }}",
                         0, 199.9, 0.1, "cm");
  discovery.number("max_height_cm", "Maximum height", "{{ value_json.max_height_cm }}",
                         0.1, 200, 0.1, "cm");
  discovery.lock("child_lock", "Child lock",
      "{{ 'LOCKED' if value_json.locked == true else ('UNLOCKED' if value_json.locked == false else 'None') }}",
      child_lock_supported());
  for (uint8_t slot = 1; slot <= 4; ++slot) {
    char id[32], name[32], value_template[64];
    std::snprintf(id, sizeof(id), "preset_%u", slot);
    std::snprintf(name, sizeof(name), "Recall preset %u", slot);
    discovery.button(id, name, presets_supported());
    std::snprintf(id, sizeof(id), "save_preset_%u", slot);
    std::snprintf(name, sizeof(name), "Save preset %u", slot);
    discovery.button(id, name, presets_supported());
    std::snprintf(id, sizeof(id), "preset_%u_height", slot);
    if (presets_supported()) {
      std::snprintf(name, sizeof(name), "Preset %u height", slot);
      std::snprintf(value_template, sizeof(value_template), "{{ value_json.presets[%u] }}", slot - 1);
      discovery.sensor(id, name, value_template, "cm", "distance");
    } else {
      discovery.remove("sensor", id);
    }
  }
}

bool parse_number(std::string_view payload, double *number) {
  if (payload.empty() || payload.size() >= 24) return false;
  char value[24]{};
  std::memcpy(value, payload.data(), payload.size());
  char *end = nullptr;
  *number = std::strtod(value, &end);
  return end != value && end == value + payload.size() && std::isfinite(*number);
}

void handle_target_command(std::string_view payload) {
  double centimeters = 0;
  if (!target_height_supported() || !parse_number(payload, &centimeters) || centimeters < 0 || centimeters > 200) return;
  const double tenths = centimeters * 10;
  if (std::fabs(tenths - std::round(tenths)) > 1e-7) return;
  uint16_t minimum = 0, maximum = 0;
  if (!load_height_limits(&minimum, &maximum)) return;
  const auto target = static_cast<uint16_t>(std::lround(tenths));
  if (target < minimum || target > maximum) return;
  const esp_err_t result = jiecang_transport::queue_target_height(target);
  if (result != ESP_OK) ESP_LOGW(kTag, "Rejected Home Assistant target height: %s", esp_err_to_name(result));
}

void child_lock_worker(void *) {
  const esp_err_t result = jiecang_transport::set_child_lock(gChildLockWanted);
  if (result != ESP_OK) ESP_LOGW(kTag, "Rejected Home Assistant child lock: %s", esp_err_to_name(result));
  // The management task owns the client; workers must not retain it across reloads.
  pandacore::device::mqtt::refresh();
  gChildLockBusy.store(false);
  vTaskDelete(nullptr);
}

void handle_setting_command(const char *command, std::string_view payload) {
  double value = 0;
  if (!parse_number(payload, &value)) return;
  if (std::strcmp(command, "move_duration_ms") == 0) {
    if (value < 1 || value > 5000 || value != std::round(value)) return;
    gMoveDurationMs.store(static_cast<uint16_t>(value));
  } else {
    if (value < 0 || value > 200 || std::fabs(value * 10 - std::round(value * 10)) > 1e-7) return;
    uint16_t minimum = 0, maximum = 0;
    if (!load_height_limits(&minimum, &maximum)) return;
    const auto height = static_cast<uint16_t>(std::lround(value * 10));
    const bool is_minimum = std::strcmp(command, "min_height_cm") == 0;
    if (is_minimum ? height >= maximum : height <= minimum) return;
    if (height == (is_minimum ? minimum : maximum)) return;
    SettingsNamespace settings("device", NVS_READWRITE);
    esp_err_t result = settings.status();
    if (result == ESP_OK) {
      result = nvs_set_u16(settings.handle(), is_minimum ? "min_h_tenths" : "max_h_tenths", height);
      if (result == ESP_OK) result = settings.commit();
    }
    if (result != ESP_OK) {
      ESP_LOGW(kTag, "Could not save Home Assistant height limit: %s", esp_err_to_name(result));
      return;
    }
  }
  pandacore::device::mqtt::refresh();
}

void handle_command(std::string_view id, std::string_view payload) {
  const char *commands[] = {"up", "down", "stop"};
  for (const char *command : commands) {
    if (id != command || payload != "PRESS") continue;
    const auto direction = std::strcmp(command, "up") == 0 ? jiecang_transport::Direction::up :
                           std::strcmp(command, "down") == 0 ? jiecang_transport::Direction::down :
                           jiecang_transport::Direction::stop;
    const esp_err_t result = queue_desk_move(direction, direction == jiecang_transport::Direction::stop ? 0 : gMoveDurationMs.load());
    if (result != ESP_OK) ESP_LOGW(kTag, "Rejected Home Assistant desk command: %s", esp_err_to_name(result));
    return;
  }
  if (id == "target_height") {
    handle_target_command(payload);
    return;
  }
  for (uint8_t slot = 1; slot <= 4; ++slot) {
    for (bool save : {false, true}) {
      char name[32];
      std::snprintf(name, sizeof(name), "%s%u", save ? "save_preset_" : "preset_", slot);
      if (id != name || payload != "PRESS") continue;
      if (!presets_supported()) return;
      uint16_t minimum = 0, maximum = 0;
      if (!save && !load_height_limits(&minimum, &maximum)) return;
      const esp_err_t result = save ? jiecang_transport::queue_save_preset(slot)
                                    : jiecang_transport::queue_preset(slot, minimum, maximum);
      if (result != ESP_OK) ESP_LOGW(kTag, "Rejected Home Assistant preset: %s", esp_err_to_name(result));
      return;
    }
  }
  const bool lock = payload == "LOCK";
  if (id == "child_lock" && (lock || payload == "UNLOCK")) {
    if (!child_lock_supported() || gChildLockBusy.exchange(true)) return;
    gChildLockWanted = lock;
    if (xTaskCreate(child_lock_worker, "mqtt_lock", 4096, nullptr, 5, nullptr) != pdPASS) {
      gChildLockBusy.store(false);
      ESP_LOGW(kTag, "Could not start Home Assistant child-lock worker");
    }
    return;
  }
  for (const char *command : {"move_duration_ms", "min_height_cm", "max_height_cm"}) {
    if (id == command) {
      handle_setting_command(command, payload);
      return;
    }
  }
}
}  // namespace

void start() {
  pandacore::device::mqtt::start({"pandadesk", "DNO Labs", "PandaDesk Controller",
                                  capabilities, desk_sequence, make_state, describe, handle_command});
}
}  // namespace pandadesk::mqtt
