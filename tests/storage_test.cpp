#include <cassert>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <map>
#include <string>
#include <variant>

#include "cJSON.h"

using esp_err_t = int;
using nvs_handle_t = unsigned;
enum nvs_open_mode_t { NVS_READONLY, NVS_READWRITE };
enum {
  ESP_OK, ESP_FAIL, ESP_ERR_INVALID_STATE, ESP_ERR_INVALID_ARG, ESP_ERR_INVALID_SIZE,
  ESP_ERR_INVALID_RESPONSE, ESP_ERR_NVS_NOT_FOUND, ESP_ERR_NVS_TYPE_MISMATCH
};

using Value = std::variant<std::string, uint8_t, uint16_t>;
using Entries = std::map<std::string, Value>;
std::map<std::string, Entries> stored;
std::string opened;
nvs_open_mode_t open_mode;
Entries pending;
bool fail_commit;
unsigned commits, restarts, reloads;

esp_err_t nvs_open(const char *name, nvs_open_mode_t mode, nvs_handle_t *handle) {
  assert(opened.empty());
  if (mode == NVS_READONLY && stored.count(name) == 0) return ESP_ERR_NVS_NOT_FOUND;
  opened = name;
  open_mode = mode;
  *handle = 1;
  return ESP_OK;
}

void nvs_close(nvs_handle_t handle) {
  assert(handle == 1 && !opened.empty());
  opened.clear();
  pending.clear();
}

esp_err_t nvs_commit(nvs_handle_t handle) {
  assert(handle == 1 && !opened.empty() && open_mode == NVS_READWRITE);
  if (fail_commit) return ESP_FAIL;
  for (const auto &entry : pending) stored[opened].insert_or_assign(entry.first, entry.second);
  ++commits;
  return ESP_OK;
}

template <typename T>
esp_err_t get(nvs_handle_t handle, const char *key, T *out) {
  assert(handle == 1 && !opened.empty());
  const auto &entries = stored.at(opened);
  const auto found = entries.find(key);
  if (found == entries.end()) return ESP_ERR_NVS_NOT_FOUND;
  const auto *typed = std::get_if<T>(&found->second);
  if (!typed) return ESP_ERR_NVS_TYPE_MISMATCH;
  *out = *typed;
  return ESP_OK;
}

esp_err_t nvs_get_str(nvs_handle_t handle, const char *key, char *out, size_t *size) {
  std::string value;
  const auto result = get(handle, key, &value);
  if (result != ESP_OK) return result;
  const size_t required = value.size() + 1;
  const bool fits = required <= *size;
  *size = required;
  if (!fits) return ESP_ERR_INVALID_SIZE;
  std::memcpy(out, value.c_str(), required);
  return ESP_OK;
}

esp_err_t nvs_get_u8(nvs_handle_t handle, const char *key, uint8_t *out) { return get(handle, key, out); }
esp_err_t nvs_get_u16(nvs_handle_t handle, const char *key, uint16_t *out) { return get(handle, key, out); }

esp_err_t set(nvs_handle_t handle, const char *key, Value value) {
  assert(handle == 1 && !opened.empty() && open_mode == NVS_READWRITE);
  pending.insert_or_assign(key, value);
  return ESP_OK;
}

esp_err_t nvs_set_str(nvs_handle_t handle, const char *key, const char *value) {
  return set(handle, key, std::string(value));
}
esp_err_t nvs_set_u8(nvs_handle_t handle, const char *key, uint8_t value) { return set(handle, key, value); }
esp_err_t nvs_set_u16(nvs_handle_t handle, const char *key, uint16_t value) { return set(handle, key, value); }

#ifdef CONFIG_PANDACORE_STORAGE
esp_err_t nvs_get_blob(nvs_handle_t h, const char *key, void *data, size_t *size) {
  assert(opened == "pc_backup");
  return nvs_get_str(h, key, static_cast<char *>(data), size);
}
esp_err_t nvs_set_blob(nvs_handle_t h, const char *key, const void *data, size_t size) {
  assert(opened == "pc_backup" && size == std::strlen(static_cast<const char *>(data)) + 1);
  return nvs_set_str(h, key, static_cast<const char *>(data));
}
#include "storage.cpp"
#endif

#include "pandadesk/settings.hpp"
#include "pandadesk/status_led.hpp"

namespace pandadesk {
namespace status_led {
void set_brightness(uint8_t) { assert(opened.empty()); }
}
namespace jiecang_rj12 {
const char *normalize_model(const char *model) { return model; }
}
namespace mqtt {
void reload() {
  assert(opened.empty());
  ++reloads;
}
}
namespace wifi {
const char *hostname() { return "pandadesk.local"; }
const char *dhcp_hostname() { return "PandaDesk-test"; }
const char *captive_portal_url() { return nullptr; }
bool test_credentials(const char *, const char *) { return true; }
}
namespace api {
struct httpd_req_t { const char *body; size_t content_len; };
struct { const char *project_name = "pandadesk_v2"; } description;
auto esp_app_get_description() { return &description; }
std::string response;

bool receive_body(httpd_req_t *request, char *out, size_t capacity) {
  if (std::strlen(request->body) >= capacity) return false;
  std::memcpy(out, request->body, std::strlen(request->body) + 1);
  return true;
}

esp_err_t send_json(httpd_req_t *, const char *status, const char *body) {
  assert(opened.empty());
  response = body;
  return std::atoi(status);
}

bool schedule_restart() {
  assert(opened.empty());
  ++restarts;
  return true;
}
}  // namespace api
}  // namespace pandadesk

#include "settings_handlers.hpp"

int main() {
  using namespace pandadesk;
  using namespace pandadesk::api;
  // Snapshot of the schema written by the firmware before PandaCore.
  const std::map<std::string, Entries> legacy{
      {"wifi", {{"ssid", std::string("old-network")}, {"password", std::string("old-wifi-pass")}}},
      {"device", {{"desk_profile", std::string("jiecang_jarvis_rj45")},
                  {"desk_model", std::string("FullyCB2C-A")}, {"led_brightness", uint8_t{37}},
                  {"min_h_tenths", uint16_t{643}}, {"max_h_tenths", uint16_t{1217}}}},
      {"mqtt", {{"enabled", uint8_t{1}}, {"port", uint16_t{2883}}, {"host", std::string("old-broker")},
                {"username", std::string("old-user")}, {"password", std::string("old-mqtt-pass")}}},
  };
  stored = legacy;

  wifi::Credentials credentials{};
  assert(wifi::load_credentials(true, credentials));
  assert(std::strcmp(credentials.ssid, "old-network") == 0);
  assert(std::strcmp(credentials.password, "old-wifi-pass") == 0);
  assert(load_led_brightness(true) == 37);
  mqtt::Settings broker;
  assert(mqtt::load_settings(&broker) && broker.enabled && broker.port == 2883);
  assert(std::strcmp(broker.host, "old-broker") == 0 && std::strcmp(broker.username, "old-user") == 0);
  assert(std::strcmp(broker.password, "old-mqtt-pass") == 0);
  uint16_t minimum, maximum;
  assert(mqtt::load_height_limits(&minimum, &maximum) && minimum == 643 && maximum == 1217);

  httpd_req_t request{};
  assert(wifi_settings_get_handler(&request) == 200);
  assert(response == R"({"ssid":"old-network","password_configured":true})");
  assert(device_settings_get_handler(&request) == 200);
  assert(response.find(R"("profile":"jiecang_jarvis_rj45","model":"FullyCB2C-A")") != std::string::npos);
  assert(response.find(R"("led_brightness":37,"min_height_cm":64.3,"max_height_cm":121.7)") != std::string::npos);
  assert(mqtt_settings_get_handler(&request) == 200);
  assert(response == R"({"enabled":true,"port":2883,"host":"old-broker","username":"old-user","password_configured":true})");
  assert(stored == legacy && commits == 0);

  request.body = R"({"ssid":"new-network","password":"new-wifi-pass"})";
  assert(wifi_settings_post_handler(&request) == 202 && restarts == 1);
  const Entries updated_wifi{{"ssid", std::string("new-network")}, {"password", std::string("new-wifi-pass")}};
  assert(stored.at("wifi") == updated_wifi);
  request.body = R"({"led_brightness":61})";
  assert(device_settings_post_handler(&request) == 200 && load_led_brightness(true) == 61);
  auto updated_device = legacy.at("device");
  updated_device["led_brightness"] = uint8_t{61};
  assert(stored.at("device") == updated_device);
  request.body = R"({"profile":"loctek_flexispot_rj45","model":"FLEXISPOT_E7_PRO_PLUS","min_height_cm":66.5,"max_height_cm":126.1})";
  assert(device_settings_post_handler(&request) == 200 && reloads == 1);
  updated_device["desk_profile"] = std::string("loctek_flexispot_rj45");
  updated_device["desk_model"] = std::string("FLEXISPOT_E7_PRO_PLUS");
  updated_device["min_h_tenths"] = uint16_t{665};
  updated_device["max_h_tenths"] = uint16_t{1261};
  assert(stored.at("device") == updated_device);
  request.body = R"({"enabled":false,"host":"new-broker","port":3883,"username":"new-user","password":""})";
  assert(mqtt_settings_post_handler(&request) == 200 && reloads == 2);
  const Entries updated_mqtt{{"enabled", uint8_t{0}}, {"port", uint16_t{3883}}, {"host", std::string("new-broker")},
                            {"username", std::string("new-user")}, {"password", std::string("old-mqtt-pass")}};
  assert(stored.at("mqtt") == updated_mqtt && stored.size() == legacy.size() && commits == 4);

  fail_commit = true;
  assert(mqtt_settings_post_handler(&request) == 500 && response == R"({"error":"save_failed"})");
  assert(commits == 4 && reloads == 2 && opened.empty());
  stored.at("mqtt")["port"] = std::string("wrong-type");
  assert(mqtt_settings_get_handler(&request) == 500 && response == R"({"error":"settings_read_failed"})");
  stored.erase("wifi");
  assert(!wifi::load_credentials(true, credentials));
  assert(wifi_settings_get_handler(&request) == 200);
  assert(response == R"({"ssid":"","password_configured":false})");
  fail_commit = false;
  assert(download_handler(&request) == 404);
  assert(backup_handler(&request) == 200);
  assert(download_handler(&request) == 200);
  const auto saved = response;
  assert(saved.find("password") == std::string::npos && saved.find("hostname") == std::string::npos);
  stored["device"]["led_brightness"] = uint8_t{17};
  auto bad = saved;
  bad.replace(bad.find("pandadesk_v2"), 12, "wrong_device");
  request = {bad.c_str(), bad.size()};
  assert(restore_handler(&request) == 400 && load_led_brightness(true) == 17);
  bad = saved;
  bad.replace(bad.find("66.5"), 4, "199");
  request = {bad.c_str(), bad.size()};
  assert(restore_handler(&request) == 400 && load_led_brightness(true) == 17);
  request = {saved.c_str(), saved.size()};
  assert(restore_handler(&request) == 200 && stored.at("device") == updated_device);
  stored["pc_backup"]["settings"] = std::string("{}");
  assert(download_handler(&request) == 500);
  puts("Storage checks passed: legacy keys and types, typed writes, and existing HTTP responses.");
}
