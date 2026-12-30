#include "pandadesk/api.hpp"

#include <cstdio>
#include <string_view>
#include <cstring>
#include <cmath>
#include <atomic>
#include <iterator>
#include <cinttypes>
#include "cJSON.h"
#include "esp_http_server.h"
#include "esp_log.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "pandadesk/settings.hpp"
#include "pandadesk/jiecang_rj12.hpp"
#include "pandadesk/jiecang_transport.hpp"
#include "pandadesk/loctek_transport.hpp"
#include "pandadesk/pins.hpp"
#include "pandadesk/status_led.hpp"
#include "pandacore/device_http.hpp"
#include "pandacore/device_mqtt.hpp"

namespace pandadesk::api {
namespace {
using pandacore::device::api::send_json;
using pandacore::device::api::receive_body;
constexpr size_t kMaxBodyLength = 512;
constexpr size_t kMaxRequestIdLength = 64;
constexpr uint16_t kDefaultMinHeightTenths = 600;
constexpr uint16_t kDefaultMaxHeightTenths = 1250;

bool desk_ready() {
  return jiecang_transport::is_ready() || loctek_transport::is_ready();
}

jiecang_transport::MotionState desk_motion_state() {
  return loctek_transport::is_ready() ? loctek_transport::motion_state() : jiecang_transport::motion_state();
}

const char *desk_profile_name() {
  return loctek_transport::is_configured() ? "loctek_flexispot_rj45" : jiecang_transport::profile_name();
}

bool desk_height_tenths_cm(uint16_t *height) {
  return loctek_transport::is_ready() ? loctek_transport::height_tenths_cm(height)
                                      : jiecang_transport::height_tenths_cm(height);
}

uint32_t desk_state_sequence() {
  return loctek_transport::is_ready() ? loctek_transport::state_sequence()
                                      : jiecang_transport::state_sequence();
}

esp_err_t queue_desk_move(jiecang_transport::Direction direction, uint16_t duration_ms) {
  return loctek_transport::is_configured() ? loctek_transport::queue_move(direction, duration_ms)
                                           : jiecang_transport::queue_move(direction, duration_ms);
}

esp_err_t state_handler(httpd_req_t *request) {
  const bool ready = desk_ready();
  const auto motion = desk_motion_state();
  const char *state = ready ? "READY" : "SAFE_UNCONFIGURED";
  const char *profile_name = desk_profile_name();
  uint16_t height_tenths_cm = 0;
  const bool has_height = ready && desk_height_tenths_cm(&height_tenths_cm);
  bool locked = false;
  const bool has_lock = !loctek_transport::is_configured() && jiecang_transport::child_locked(&locked);
  cJSON *response = cJSON_CreateObject();
  cJSON *height = response == nullptr ? nullptr : cJSON_AddObjectToObject(response, "height");
  if (response == nullptr || height == nullptr || !pandacore::device::api::add_status(response) ||
      !cJSON_AddStringToObject(response, "state", state) ||
      !(profile_name ? cJSON_AddStringToObject(response, "profile", profile_name)
                     : cJSON_AddNullToObject(response, "profile")) ||
      !cJSON_AddBoolToObject(response, "ready", ready) ||
      !(has_height ? cJSON_AddNumberToObject(height, "value", height_tenths_cm / 10.0)
                   : cJSON_AddNullToObject(height, "value")) ||
      !cJSON_AddStringToObject(height, "unit", "cm") ||
      !cJSON_AddStringToObject(height, "quality", has_height ? "measured" : "unknown") ||
      !(motion == jiecang_transport::MotionState::unknown ? cJSON_AddNullToObject(response, "moving")
          : cJSON_AddBoolToObject(response, "moving", motion == jiecang_transport::MotionState::moving)) ||
      !(has_lock ? cJSON_AddBoolToObject(response, "locked", locked)
                 : cJSON_AddNullToObject(response, "locked")) ||
      !cJSON_AddNumberToObject(response, "sequence", desk_state_sequence())) {
    cJSON_Delete(response);
    return send_json(request, "500 Internal Server Error", "{\"error\":\"response_failed\"}");
  }
  cJSON *presets = cJSON_AddArrayToObject(response, "presets");
  if (presets == nullptr) {
    cJSON_Delete(response);
    return send_json(request, "500 Internal Server Error", "{\"error\":\"response_failed\"}");
  }
  for (uint8_t preset = 1; preset <= 4; ++preset) {
    uint16_t preset_height = 0;
    const bool available = !loctek_transport::is_configured() && jiecang_transport::preset_height_tenths_cm(preset, &preset_height);
    if (!cJSON_AddItemToArray(presets, available ? cJSON_CreateNumber(preset_height / 10.0) : cJSON_CreateNull())) {
      cJSON_Delete(response);
      return send_json(request, "500 Internal Server Error", "{\"error\":\"response_failed\"}");
    }
  }
  char *json = cJSON_PrintUnformatted(response);
  cJSON_Delete(response);
  if (json == nullptr) return send_json(request, "500 Internal Server Error", "{\"error\":\"response_failed\"}");
  const esp_err_t send_result = send_json(request, "200 OK", json);
  cJSON_free(json);
  return send_result;
}

esp_err_t capabilities_handler(httpd_req_t *request) {
  const bool ready = desk_ready();
  const bool target_height = jiecang_transport::supports_target_height();
  char response[160];
  std::snprintf(response, sizeof(response),
                "{\"profile_configured\":%s,\"move\":%s,\"stop\":%s,"
                "\"target_height\":%s,\"presets\":%s,\"child_lock\":%s}",
                ready ? "true" : "false", ready ? "true" : "false",
                ready ? "true" : "false", target_height ? "true" : "false",
                !loctek_transport::is_configured() && jiecang_transport::supports_presets() ? "true" : "false",
                !loctek_transport::is_configured() && jiecang_transport::supports_child_lock() ? "true" : "false");
  return send_json(request, "200 OK", response);
}

bool parse_move_request(httpd_req_t *request, jiecang_transport::Direction *out_direction,
                        uint16_t *duration_ms) {
  if (out_direction == nullptr || duration_ms == nullptr) return false;
  char body[kMaxBodyLength + 1]{};
  if (!receive_body(request, body, sizeof(body))) return false;

  cJSON *root = cJSON_Parse(body);
  if (root == nullptr || !cJSON_IsObject(root)) {
    cJSON_Delete(root);
    return false;
  }
  const cJSON *request_id = cJSON_GetObjectItemCaseSensitive(root, "request_id");
  const cJSON *direction = cJSON_GetObjectItemCaseSensitive(root, "direction");
  const cJSON *expires_ms = cJSON_GetObjectItemCaseSensitive(root, "expires_ms");
  const bool id_valid = cJSON_IsString(request_id) && request_id->valuestring != nullptr &&
                        request_id->valuestring[0] != '\0' &&
                        std::strlen(request_id->valuestring) <= kMaxRequestIdLength;
  const bool direction_valid = cJSON_IsString(direction) && direction->valuestring != nullptr &&
                               (std::strcmp(direction->valuestring, "up") == 0 ||
                                std::strcmp(direction->valuestring, "down") == 0 ||
                                std::strcmp(direction->valuestring, "stop") == 0);
  bool expiry_valid = false;
  if (direction_valid && std::strcmp(direction->valuestring, "stop") == 0) {
    expiry_valid = expires_ms == nullptr;
  } else if (cJSON_IsNumber(expires_ms) && expires_ms->valuedouble >= 1 &&
             expires_ms->valuedouble <= 5000 && expires_ms->valuedouble == expires_ms->valueint) {
    expiry_valid = true;
    *duration_ms = static_cast<uint16_t>(expires_ms->valueint);
  }
  if (direction_valid && std::strcmp(direction->valuestring, "stop") == 0) {
    *out_direction = jiecang_transport::Direction::stop;
    *duration_ms = 0;
  } else if (direction_valid && std::strcmp(direction->valuestring, "up") == 0) {
    *out_direction = jiecang_transport::Direction::up;
  } else if (direction_valid && std::strcmp(direction->valuestring, "down") == 0) {
    *out_direction = jiecang_transport::Direction::down;
  }
  cJSON_Delete(root);
  return id_valid && direction_valid && expiry_valid;
}

esp_err_t move_handler(httpd_req_t *request) {
  jiecang_transport::Direction direction{};
  uint16_t duration_ms = 0;
  if (!parse_move_request(request, &direction, &duration_ms)) {
    return send_json(request, "400 Bad Request", "{\"error\":\"invalid_request\"}");
  }
  const esp_err_t result = queue_desk_move(direction, duration_ms);
  if (result == ESP_ERR_NOT_ALLOWED) return send_json(request, "409 Conflict", "{\"error\":\"child_locked\"}");
  if (result == ESP_ERR_INVALID_STATE) {
    return send_json(request, "409 Conflict", "{\"error\":\"profile_not_ready\"}");
  }
  if (result != ESP_OK) return send_json(request, "503 Service Unavailable", "{\"error\":\"command_queue_full\"}");
  return send_json(request, "202 Accepted", "{\"accepted\":true}");
}

bool read_height_bounds(uint16_t *minimum, uint16_t *maximum) {
  *minimum = kDefaultMinHeightTenths;
  *maximum = kDefaultMaxHeightTenths;
  SettingsNamespace settings("device", NVS_READONLY);
  const esp_err_t result = settings.status();
  if (result == ESP_ERR_NVS_NOT_FOUND) return true;
  if (result != ESP_OK) return false;
  const esp_err_t min_result = nvs_get_u16(settings.handle(), "min_h_tenths", minimum);
  const esp_err_t max_result = nvs_get_u16(settings.handle(), "max_h_tenths", maximum);
  settings.close();
  return (min_result == ESP_OK || min_result == ESP_ERR_NVS_NOT_FOUND) &&
         (max_result == ESP_OK || max_result == ESP_ERR_NVS_NOT_FOUND) &&
         *minimum < *maximum && *maximum <= 2000;
}

esp_err_t target_height_handler(httpd_req_t *request) {
  char body[kMaxBodyLength + 1]{};
  if (!receive_body(request, body, sizeof(body))) return send_json(request, "400 Bad Request", "{\"error\":\"invalid_request\"}");
  cJSON *root = cJSON_Parse(body);
  if (root == nullptr || !cJSON_IsObject(root)) {
    cJSON_Delete(root);
    return send_json(request, "400 Bad Request", "{\"error\":\"invalid_request\"}");
  }
  const cJSON *request_id = cJSON_GetObjectItemCaseSensitive(root, "request_id");
  const cJSON *height = cJSON_GetObjectItemCaseSensitive(root, "height_cm");
  const bool valid = cJSON_IsString(request_id) && request_id->valuestring != nullptr &&
                     request_id->valuestring[0] != '\0' && std::strlen(request_id->valuestring) <= kMaxRequestIdLength &&
                     cJSON_IsNumber(height) && std::isfinite(height->valuedouble) &&
                     height->valuedouble >= 0 && height->valuedouble <= 200 &&
                     std::fabs(height->valuedouble * 10 - std::round(height->valuedouble * 10)) < 1e-7;
  if (!valid) {
    cJSON_Delete(root);
    return send_json(request, "400 Bad Request", "{\"error\":\"invalid_request\"}");
  }
  uint16_t minimum = 0, maximum = 0;
  if (!read_height_bounds(&minimum, &maximum)) {
    cJSON_Delete(root);
    return send_json(request, "500 Internal Server Error", "{\"error\":\"settings_read_failed\"}");
  }
  const double target_tenths = height->valuedouble * 10;
  cJSON_Delete(root);
  if (target_tenths < minimum || target_tenths > maximum) {
    return send_json(request, "400 Bad Request", "{\"error\":\"height_out_of_range\"}");
  }
  if (!desk_ready()) {
    return send_json(request, "409 Conflict", "{\"error\":\"profile_not_ready\"}");
  }
  if (!jiecang_transport::supports_target_height()) {
    return send_json(request, "409 Conflict", "{\"error\":\"target_height_unavailable\"}");
  }
  const esp_err_t result = jiecang_transport::queue_target_height(
      static_cast<uint16_t>(std::lround(target_tenths)));
  if (result == ESP_ERR_NOT_ALLOWED) return send_json(request, "409 Conflict", "{\"error\":\"child_locked\"}");
  if (result == ESP_ERR_INVALID_STATE) {
    return send_json(request, "409 Conflict", "{\"error\":\"profile_not_ready\"}");
  }
  if (result != ESP_OK) return send_json(request, "503 Service Unavailable", "{\"error\":\"command_queue_full\"}");
  return send_json(request, "202 Accepted", "{\"accepted\":true}");
}

esp_err_t preset_handler(httpd_req_t *request) {
  char body[kMaxBodyLength + 1]{};
  if (!receive_body(request, body, sizeof(body))) return send_json(request, "400 Bad Request", "{\"error\":\"invalid_request\"}");
  cJSON *root = cJSON_Parse(body);
  const cJSON *id = cJSON_GetObjectItemCaseSensitive(root, "request_id");
  const cJSON *slot = cJSON_GetObjectItemCaseSensitive(root, "preset");
  const cJSON *operation = cJSON_GetObjectItemCaseSensitive(root, "operation");
  const bool save = cJSON_IsString(operation) && std::strcmp(operation->valuestring, "save") == 0;
  const bool valid = cJSON_IsObject(root) && cJSON_IsString(id) && id->valuestring[0] != '\0' &&
      std::strlen(id->valuestring) <= kMaxRequestIdLength && cJSON_IsNumber(slot) &&
      slot->valuedouble >= 1 && slot->valuedouble <= 4 && slot->valuedouble == slot->valueint &&
      cJSON_IsString(operation) && (save || std::strcmp(operation->valuestring, "recall") == 0);
  const uint8_t preset = valid ? static_cast<uint8_t>(slot->valueint) : 0;
  cJSON_Delete(root);
  if (!valid) return send_json(request, "400 Bad Request", "{\"error\":\"invalid_request\"}");
  if (!desk_ready()) return send_json(request, "409 Conflict", "{\"error\":\"profile_not_ready\"}");
  if (loctek_transport::is_configured() || !jiecang_transport::supports_presets()) {
    return send_json(request, "409 Conflict", "{\"error\":\"presets_unavailable\"}");
  }
  uint16_t minimum = 0, maximum = 0;
  if (!save && !read_height_bounds(&minimum, &maximum)) {
    return send_json(request, "500 Internal Server Error", "{\"error\":\"settings_read_failed\"}");
  }
  const esp_err_t result = save ? jiecang_transport::queue_save_preset(preset)
                              : jiecang_transport::queue_preset(preset, minimum, maximum);
  if (result == ESP_ERR_NOT_ALLOWED) return send_json(request, "409 Conflict", "{\"error\":\"child_locked\"}");
  if (result == ESP_ERR_NOT_SUPPORTED) return send_json(request, "409 Conflict", "{\"error\":\"presets_unavailable\"}");
  if (result == ESP_ERR_NOT_FOUND) return send_json(request, "409 Conflict", "{\"error\":\"preset_unavailable\"}");
  if (result == ESP_ERR_INVALID_ARG) return send_json(request, "400 Bad Request", "{\"error\":\"height_out_of_range\"}");
  if (result != ESP_OK) return send_json(request, "503 Service Unavailable", "{\"error\":\"command_queue_full\"}");
  return send_json(request, "202 Accepted", "{\"accepted\":true}");
}

struct ChildLockJob {
  httpd_req_t *request = nullptr;
  bool wanted = false;
};
ChildLockJob gChildLockJob;
std::atomic<bool> gChildLockJobActive{false};

esp_err_t send_child_lock_result(httpd_req_t *request, bool wanted, esp_err_t result) {
  if (result == ESP_ERR_TIMEOUT) return send_json(request, "504 Gateway Timeout", "{\"error\":\"child_lock_not_confirmed\"}");
  if (result == ESP_ERR_NOT_SUPPORTED) return send_json(request, "409 Conflict", "{\"error\":\"child_lock_unavailable\"}");
  if (result == ESP_ERR_INVALID_STATE) return send_json(request, "409 Conflict", "{\"error\":\"child_lock_busy\"}");
  if (result != ESP_OK) return send_json(request, "503 Service Unavailable", "{\"error\":\"command_queue_full\"}");
  return send_json(request, "200 OK", wanted ? "{\"locked\":true}" : "{\"locked\":false}");
}

void child_lock_worker(void *context) {
  const ChildLockJob job = *static_cast<ChildLockJob *>(context);
  const esp_err_t result = jiecang_transport::set_child_lock(job.wanted);
  send_child_lock_result(job.request, job.wanted, result);
  httpd_req_async_handler_complete(job.request);
  gChildLockJobActive.store(false);
  vTaskDelete(nullptr);
}

esp_err_t child_lock_handler(httpd_req_t *request) {
  char body[kMaxBodyLength + 1]{};
  if (!receive_body(request, body, sizeof(body))) return send_json(request, "400 Bad Request", "{\"error\":\"invalid_request\"}");
  cJSON *root = cJSON_Parse(body);
  const cJSON *id = cJSON_GetObjectItemCaseSensitive(root, "request_id");
  const cJSON *locked = cJSON_GetObjectItemCaseSensitive(root, "locked");
  const bool valid = cJSON_IsObject(root) && cJSON_IsString(id) && id->valuestring != nullptr &&
                     id->valuestring[0] != '\0' && std::strlen(id->valuestring) <= kMaxRequestIdLength &&
                     cJSON_IsBool(locked);
  const bool wanted = cJSON_IsTrue(locked);
  cJSON_Delete(root);
  if (!valid) return send_json(request, "400 Bad Request", "{\"error\":\"invalid_request\"}");
  if (loctek_transport::is_configured() || !jiecang_transport::supports_child_lock()) {
    return send_json(request, "409 Conflict", "{\"error\":\"child_lock_unavailable\"}");
  }
  bool idle = false;
  if (!gChildLockJobActive.compare_exchange_strong(idle, true)) {
    return send_json(request, "409 Conflict", "{\"error\":\"child_lock_busy\"}");
  }
  if (httpd_req_async_handler_begin(request, &gChildLockJob.request) != ESP_OK) {
    gChildLockJobActive.store(false);
    return send_json(request, "503 Service Unavailable", "{\"error\":\"child_lock_busy\"}");
  }
  gChildLockJob.wanted = wanted;
  // Confirmation must not occupy the HTTP server's status/STOP handler task.
  if (xTaskCreate(child_lock_worker, "desk_lock", 4096, &gChildLockJob, 5, nullptr) != pdPASS) {
    send_json(gChildLockJob.request, "503 Service Unavailable", "{\"error\":\"child_lock_busy\"}");
    httpd_req_async_handler_complete(gChildLockJob.request);
    gChildLockJobActive.store(false);
  }
  return ESP_OK;
}

bool valid_desk_profile(const char *profile) {
  return std::strcmp(profile, "") == 0 || std::strcmp(profile, "jiecang_rj12") == 0 ||
         std::strcmp(profile, "jiecang_jarvis_rj45") == 0 || std::strcmp(profile, "loctek_flexispot_rj45") == 0;
}

bool valid_jiecang_rj45_model(const char *model) {
  return std::strcmp(model, "FullyCB2C-A") == 0;
}

bool valid_loctek_model(const char *model) {
  return std::strcmp(model, "FLEXISPOT_E7_PRO_PLUS") == 0;
}

esp_err_t read_settings(cJSON *response) {
  char profile[33]{};
  char model[33]{};
  uint8_t brightness = status_led::kDefaultBrightness;
  uint16_t minimum = kDefaultMinHeightTenths, maximum = kDefaultMaxHeightTenths;
  SettingsNamespace settings("device", NVS_READONLY);
  esp_err_t result = settings.status();
  if (result == ESP_OK) {
    size_t profile_size = sizeof(profile);
    size_t model_size = sizeof(model);
    const esp_err_t profile_result = nvs_get_str(settings.handle(), "desk_profile", profile, &profile_size);
    const esp_err_t model_result = nvs_get_str(settings.handle(), "desk_model", model, &model_size);
    const esp_err_t brightness_result = nvs_get_u8(settings.handle(), "led_brightness", &brightness);
    const esp_err_t min_result = nvs_get_u16(settings.handle(), "min_h_tenths", &minimum);
    const esp_err_t max_result = nvs_get_u16(settings.handle(), "max_h_tenths", &maximum);
    settings.close();
    if ((profile_result != ESP_OK && profile_result != ESP_ERR_NVS_NOT_FOUND) ||
        (model_result != ESP_OK && model_result != ESP_ERR_NVS_NOT_FOUND) ||
        (brightness_result != ESP_OK && brightness_result != ESP_ERR_NVS_NOT_FOUND) || brightness > 100 ||
        (min_result != ESP_OK && min_result != ESP_ERR_NVS_NOT_FOUND) ||
        (max_result != ESP_OK && max_result != ESP_ERR_NVS_NOT_FOUND)) {
      return ESP_ERR_INVALID_RESPONSE;
    }
  } else if (result != ESP_ERR_NVS_NOT_FOUND) {
    return ESP_ERR_INVALID_STATE;
  }

  const char *normalized_model = std::strcmp(profile, "jiecang_rj12") == 0
      ? jiecang_rj12::normalize_model(model) : nullptr;
  if (minimum >= maximum || maximum > 2000 || response == nullptr ||
      !cJSON_AddStringToObject(response, "profile", profile) ||
      !cJSON_AddStringToObject(response, "model", normalized_model != nullptr ? normalized_model : model) ||
      !cJSON_AddNumberToObject(response, "led_brightness", brightness) ||
      !cJSON_AddNumberToObject(response, "min_height_cm", minimum / 10.0) ||
      !cJSON_AddNumberToObject(response, "max_height_cm", maximum / 10.0)) {
    return ESP_FAIL;
  }
  return ESP_OK;
}

esp_err_t write_settings(const cJSON *root, bool complete, bool validate_only) {
  const cJSON *profile_item = cJSON_GetObjectItemCaseSensitive(root, "profile");
  const cJSON *model_item = cJSON_GetObjectItemCaseSensitive(root, "model");
  const cJSON *brightness_item = cJSON_GetObjectItemCaseSensitive(root, "led_brightness");
  const cJSON *min_item = cJSON_GetObjectItemCaseSensitive(root, "min_height_cm");
  const cJSON *max_item = cJSON_GetObjectItemCaseSensitive(root, "max_height_cm");
  const bool has_desk_settings = profile_item != nullptr || model_item != nullptr || min_item != nullptr || max_item != nullptr;
  const bool has_brightness = brightness_item != nullptr;
  const bool brightness_valid = brightness_item == nullptr ||
      (cJSON_IsNumber(brightness_item) && brightness_item->valuedouble >= 0 && brightness_item->valuedouble <= 100 &&
       brightness_item->valuedouble == brightness_item->valueint);
  const char *profile = cJSON_IsString(profile_item) && profile_item->valuestring != nullptr ? profile_item->valuestring : nullptr;
  const char *model = cJSON_IsString(model_item) && model_item->valuestring != nullptr ? model_item->valuestring : "";
  if (profile != nullptr && std::strcmp(profile, "jiecang_rj12") == 0) {
    model = jiecang_rj12::normalize_model(model);
  }
  const bool heights_valid = cJSON_IsNumber(min_item) && cJSON_IsNumber(max_item) &&
      std::isfinite(min_item->valuedouble) && std::isfinite(max_item->valuedouble) &&
      min_item->valuedouble >= 0 && max_item->valuedouble <= 200 &&
      min_item->valuedouble < max_item->valuedouble &&
      std::fabs(min_item->valuedouble * 10 - std::round(min_item->valuedouble * 10)) < 1e-7 &&
      std::fabs(max_item->valuedouble * 10 - std::round(max_item->valuedouble * 10)) < 1e-7;
  const bool model_valid = profile != nullptr &&
      (std::strcmp(profile, "jiecang_rj12") == 0 ? model != nullptr :
       std::strcmp(profile, "jiecang_jarvis_rj45") == 0 ? valid_jiecang_rj45_model(model) :
       std::strcmp(profile, "loctek_flexispot_rj45") == 0 ? valid_loctek_model(model) : model[0] == '\0');
  const bool desk_settings_valid = !has_desk_settings ||
      (profile_item != nullptr && model_item != nullptr && min_item != nullptr && max_item != nullptr &&
       profile != nullptr && cJSON_IsString(model_item) && valid_desk_profile(profile) && model_valid && heights_valid);
  const bool valid = (has_brightness || has_desk_settings) && brightness_valid && desk_settings_valid;
  if (!valid || (complete && (!has_desk_settings || !has_brightness || cJSON_GetArraySize(root) != 5)))
    return ESP_ERR_INVALID_ARG;
  if (validate_only) return ESP_OK;
  const uint8_t brightness = brightness_item == nullptr ? status_led::kDefaultBrightness : static_cast<uint8_t>(brightness_item->valueint);
  const uint16_t minimum = heights_valid ? static_cast<uint16_t>(std::lround(min_item->valuedouble * 10)) : 0;
  const uint16_t maximum = heights_valid ? static_cast<uint16_t>(std::lround(max_item->valuedouble * 10)) : 0;
  SettingsNamespace settings("device", NVS_READWRITE);
  esp_err_t result = settings.status();
  if (result != ESP_OK) return ESP_ERR_INVALID_STATE;
  if (result == ESP_OK && profile_item != nullptr) result = nvs_set_str(settings.handle(), "desk_profile", profile);
  if (result == ESP_OK && model_item != nullptr) result = nvs_set_str(settings.handle(), "desk_model", model);
  if (result == ESP_OK && brightness_item != nullptr) result = nvs_set_u8(settings.handle(), "led_brightness", brightness);
  if (result == ESP_OK && has_desk_settings) result = nvs_set_u16(settings.handle(), "min_h_tenths", minimum);
  if (result == ESP_OK && has_desk_settings) result = nvs_set_u16(settings.handle(), "max_h_tenths", maximum);
  if (result == ESP_OK) result = settings.commit();
  settings.close();
  if (result != ESP_OK) return ESP_FAIL;

  if (has_brightness) status_led::set_brightness(brightness);
  if (has_desk_settings) pandacore::device::mqtt::reload();
  return ESP_OK;
}

constexpr pandacore::device::api::Route routes[] = {
    {"/api/v1/state", HTTP_GET, state_handler},
    {"/api/v1/capabilities", HTTP_GET, capabilities_handler},
    {"/api/v1/commands/move", HTTP_POST, move_handler},
    {"/api/v1/commands/height", HTTP_POST, target_height_handler},
    {"/api/v1/commands/child-lock", HTTP_POST, child_lock_handler},
    {"/api/v1/commands/preset", HTTP_POST, preset_handler},
};
}  // namespace

void configure() {
  pandacore::device::api::configure({{"derDeno/PandaDesk", "pandadesk"}, "/desk-i18n.js",
      R"({"error":"not_pandadesk_firmware"})", routes, std::size(routes), read_settings, write_settings, true});
}
}  // namespace pandadesk::api
