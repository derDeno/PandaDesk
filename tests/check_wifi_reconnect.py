"""Exercise the standalone and pilot station paths with scripted Wi-Fi events."""

import argparse
from pathlib import Path
import subprocess
import tempfile

parser = argparse.ArgumentParser(description=__doc__)
parser.add_argument("--pandacore", action="store_true", help="Compile the actual PandaCore station implementation")
parser.add_argument("--cxx", default="clang++")
args = parser.parse_args()
root = Path(__file__).resolve().parents[1]
core = root / "managed_components/derdeno__pandacore"
source = (root / "src" / "wifi.cpp").read_text(encoding="utf-8")
constants = source[source.index("constexpr EventBits_t kGotIp"):source.index("EventGroupHandle_t wifi_events")]
connect = source[source.index("// Station connection policy"):source.index("void start_mdns(")]
station = source[source.index("void recover_from_access_point("):source.index("void wifi_task(")]

trial = source[source.index("bool test_credentials("):source.index("const char *hostname()")]

harness = r"""
#define _ALLOW_COMPILER_AND_STL_VERSION_MISMATCH
#include <atomic>
#include <cassert>
#include <cstdio>
#include <cstring>
#include <iterator>
bool setup_radio = false;
struct SetupLock {
  explicit SetupLock(bool &held) { assert(!held); held = true; }
  ~SetupLock() { setup_radio = false; }
};
using EventBits_t = unsigned;
using TickType_t = unsigned;
using EventGroupHandle_t = EventBits_t*;
using esp_err_t = int;
constexpr unsigned BIT0 = 1, BIT1 = 2, BIT2 = 4, BIT3 = 8;
constexpr int ESP_OK = 0, ESP_ERR_WIFI_CONN = 1;
constexpr bool pdTRUE = true, pdFALSE = false;
constexpr TickType_t portMAX_DELAY = -1u;
constexpr unsigned CONFIG_PANDA_WIFI_CONNECT_TIMEOUT_MS = 20000;
constexpr TickType_t pdMS_TO_TICKS(unsigned ms) { return ms; }
#define ESP_ERROR_CHECK(expression) assert((expression) == ESP_OK)
#define ESP_LOGW(...) ((void)0)
#define ESP_LOGI(...) ((void)0)
"""

mocks = r"""
enum wifi_mode_t { WIFI_MODE_STA, WIFI_MODE_APSTA };
struct esp_netif_t {};
struct Done {};
std::atomic<bool> g_connected{false};
bool mdns_started = false;
EventBits_t event_bits = 0;
EventGroupHandle_t wifi_events = &event_bits;
TickType_t ticks = 0;
wifi_mode_t mode = WIFI_MODE_STA;
unsigned starts = 0, attempts = 0, fallback_count = 0, dns_stops = 0;

struct Wait {
  wifi_mode_t mode;
  EventBits_t mask;
  TickType_t timeout;
  EventBits_t event;
};
constexpr auto kConnectEvents = kGotIp | kDisconnected;
constexpr Wait waits[] = {
  // Portal tests run before the normal station/recovery script.
  {WIFI_MODE_APSTA, kConnectEvents, kConnectTimeout, 0},
  {WIFI_MODE_APSTA, kConnectEvents, kConnectTimeout, kGotIp},
  {WIFI_MODE_APSTA, kConnectEvents, kConnectTimeout, kDisconnected},
  {WIFI_MODE_APSTA, kConnectEvents, kConnectTimeout - 1, kGotIp},
  {WIFI_MODE_APSTA, kConnectEvents, kConnectTimeout, kGotIp},
  {WIFI_MODE_APSTA, kConnectEvents, kConnectTimeout, kGotIp},
  {WIFI_MODE_APSTA, kConnectEvents, kConnectTimeout, kGotIp},
  {WIFI_MODE_STA, kConnectEvents, kConnectTimeout, kGotIp},
  {WIFI_MODE_STA, kDisconnected, 1000, kDisconnected},
  {WIFI_MODE_STA, kConnectEvents, kConnectTimeout, kGotIp},
  {WIFI_MODE_STA, kDisconnected, 1000, kDisconnected},
  {WIFI_MODE_STA, kConnectEvents, kConnectTimeout, 0},
  {WIFI_MODE_APSTA, kConnectEvents, kConnectTimeout, kDisconnected},
  {WIFI_MODE_APSTA, kGotIp, kSetupRetryDelay, 0},
  {WIFI_MODE_APSTA, kConnectEvents, kConnectTimeout, 0},
  {WIFI_MODE_APSTA, kGotIp, kSetupRetryDelay, kGotIp}, // DHCP completed during the pause.
  {WIFI_MODE_APSTA, kDnsStopped, portMAX_DELAY, kDnsStopped},
  {WIFI_MODE_STA, kDisconnected, 1000, kDisconnected},
  {WIFI_MODE_STA, kConnectEvents, kConnectTimeout, 0},
  {WIFI_MODE_APSTA, kConnectEvents, kConnectTimeout, kGotIp},
  {WIFI_MODE_APSTA, kDnsStopped, portMAX_DELAY, kDnsStopped},
};

void xEventGroupClearBits(EventGroupHandle_t bits, EventBits_t mask) { *bits &= ~mask; }
void xEventGroupSetBits(EventGroupHandle_t bits, EventBits_t mask) { *bits |= mask; }
EventBits_t xEventGroupWaitBits(EventGroupHandle_t group, EventBits_t mask, bool clear,
                               bool, TickType_t timeout) {
  auto &bits = *group;
  static unsigned next = 0;
  if (next == std::size(waits)) throw Done{};
  const auto &wait = waits[next++];
  assert(mode == wait.mode && mask == wait.mask && timeout == wait.timeout);
  assert(!(bits & mask));
  assert(setup_radio == (mode == WIFI_MODE_APSTA && mask != kGotIp));
  if (wait.event == kDisconnected) g_connected = false;
  if (wait.event == kGotIp) g_connected = true;
  if (wait.event == kDnsStopped) {
    assert(bits & kStopDns);
    ++dns_stops;
  }
  ticks += wait.event ? 1 : timeout;
  bits |= wait.event;
  const auto result = bits;
  if (clear) bits &= ~mask;
  return result;
}

TickType_t xTaskGetTickCount() { return ticks; }
int esp_wifi_start() { ++starts; return ESP_OK; }
int esp_wifi_connect() { assert(!g_connected); ++attempts; return ESP_OK; }
int esp_wifi_set_mode(wifi_mode_t next) {
  assert(mode == WIFI_MODE_APSTA && next == WIFI_MODE_STA && g_connected);
  assert(fallback_count == dns_stops);
  mode = next;
  return ESP_OK;
}
void start_access_point(esp_netif_t *, wifi_mode_t next, bool wifi_started) {
  assert(wifi_started && mode == WIFI_MODE_STA && next == WIFI_MODE_APSTA);
  ++fallback_count;
  xEventGroupClearBits(wifi_events, kStopDns | kDnsStopped);
  mode = next;
}
void start_mdns() { assert(mode == WIFI_MODE_STA); mdns_started = true; }
void mdns_free() { assert(mdns_started); }
void check_mdns_conflict() {}
namespace pandadesk::api { void start() {} }

constexpr int WIFI_IF_STA = 0;
struct wifi_config_t { struct { char ssid[32], password[64]; unsigned channel; } sta; };
struct wifi_ap_record_t { unsigned char ssid[33]; };
const wifi_config_t saved_config{{"previous", "previous-password", 6}};
wifi_config_t config = saved_config;
const char *associated = "other";
const char *expected_ssid = "trial";
const char *expected_password = "new-password";
bool fail_load = false, fail_trial = false, fail_restore = false;
const char *captive_portal_url() { return mode == WIFI_MODE_APSTA ? "http://192.168.4.1/" : nullptr; }
int esp_wifi_get_config(int, wifi_config_t *out) {
  if (fail_load) return -1;
  *out = config;
  return ESP_OK;
}
int esp_wifi_set_config(int, const wifi_config_t *value) {
  assert(setup_radio);
  if (value->sta.channel == 6 ? fail_restore : fail_trial) return -1;
  config = *value;
  return ESP_OK;
}
void esp_wifi_disconnect() { assert(setup_radio); }
int esp_wifi_sta_get_ap_info(wifi_ap_record_t *record) {
  assert(!memcmp(config.sta.ssid, expected_ssid, strlen(expected_ssid)));
  assert(!strcmp(config.sta.password, expected_password));
  memcpy(record->ssid, associated, strlen(associated) + 1);
  return ESP_OK;
}
"""

checks = r"""
int main() {
  assert(!test_credentials("trial", "new-password")); // Station mode.
  mode = WIFI_MODE_APSTA;
  assert(!test_credentials("123456789012345678901234567890123", "new-password"));
  fail_load = true;
  assert(!test_credentials("trial", "new-password"));
  fail_load = false;
  fail_trial = true;
  assert(!test_credentials("trial", "new-password"));
  fail_trial = false;
  assert(!attempts && config.sta.channel == 6 && !strcmp(config.sta.ssid, "previous"));
  assert(!test_credentials("trial", "new-password")); // Timeout.
  assert(!strcmp(config.sta.ssid, "previous") && !g_connected);
  assert(!test_credentials("trial", "new-password")); // Wrong network reported.
  associated = "trial";
  assert(test_credentials("trial", "new-password"));
  assert(!strcmp(config.sta.ssid, "previous") && !strcmp(config.sta.password, "previous-password"));
  assert(!setup_radio && !g_connected && !(*wifi_events & kGotIp));
  assert(config.sta.channel == 6 && mode == WIFI_MODE_APSTA);
  fail_restore = true;
  assert(!test_credentials("trial", "new-password")); // A successful association is insufficient.
  fail_restore = false;
  config = saved_config;
  const char* full_ssid = "12345678901234567890123456789012";
  associated = expected_ssid = full_ssid;
  assert(test_credentials(full_ssid, "new-password"));
  assert(config.sta.channel == 6 && !strcmp(config.sta.ssid, "previous"));
  assert(mode == WIFI_MODE_APSTA && !g_connected);
  expected_password = "";
  associated = expected_ssid = "open-network";
  assert(test_credentials("open-network", ""));
  assert(config.sta.channel == 6 && !strcmp(config.sta.password, "previous-password"));
  mode = WIFI_MODE_STA;
  attempts = 0;
  try {
    run_station(nullptr);
  } catch (const Done &) {
    assert(mode == WIFI_MODE_STA && g_connected && mdns_started);
    assert(starts == 1 && attempts == 7 && fallback_count == 2 && dns_stops == 2);
    puts("Wi-Fi checks passed: setup trials, short reconnect, repeated AP fallback, and late DHCP recovery.");
    return 0;
  }
  return 1;
}
"""

with tempfile.TemporaryDirectory(prefix="pandadesk-wifi-") as directory:
    temporary = Path(directory)
    test = temporary / "test.cpp"
    flags = []
    shared = ""
    if args.pandacore:
        for header in ("freertos/FreeRTOS.h", "freertos/event_groups.h", "freertos/task.h", "esp_wifi.h"):
            stub = temporary / header
            stub.parent.mkdir(parents=True, exist_ok=True)
            stub.write_text("", encoding="utf-8")
        flags = [f"-I{temporary}", f"-I{core / 'include'}"]
        shared = '\n#define CONFIG_PANDACORE_WIFI_STATION 1\n'
        shared += f'#include "{(core / "src" / "wifi_station.cpp").as_posix()}"\n'
    test.write_text(harness + constants + mocks + shared + connect + station + trial + checks, encoding="utf-8")
    executable = test.with_suffix(".exe")
    if Path(args.cxx).stem.lower() == "cl":
        command = [args.cxx, "/nologo", "/EHsc", "/std:c++17", *flags, str(test), f"/Fe:{executable}"]
    else:
        command = [args.cxx, "-std=c++17", "-Wall", "-Wextra", "-Werror", *flags, str(test), "-o", str(executable)]
    subprocess.run(command, cwd=temporary, check=True)
    subprocess.run([str(executable)], check=True)
