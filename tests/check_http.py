"""Exercise PandaDesk HTTP routing, request handling and OTA with ESP-IDF stubs."""
import argparse
from pathlib import Path
from core_path import core
import re
import subprocess
import tempfile

root = Path(__file__).resolve().parents[1]
version = (root / "version.txt").read_text(encoding="utf-8").strip()
parser = argparse.ArgumentParser(description=__doc__)
parser.add_argument("--env", choices=("pandadesk-c6", "pandadesk-c6-pandacore"),
                    default="pandadesk-c6")
parser.add_argument("--cxx", default="clang++")
args = parser.parse_args()
build = root / ".pio" / "build" / args.env
desk = (root / "src/api.cpp").read_text(encoding="utf-8")
source = (core / "src/device_http.cpp").read_text(encoding="utf-8")
header = (core / "include/pandacore/device_http.hpp").read_text(encoding="utf-8")
ota = source[source.index("esp_err_t firmware_update_handler"):source.index("esp_err_t wifi_scan_handler")]
github_check = source[source.index("esp_err_t github_update_check_handler"):source.index("esp_err_t github_update_install_handler")]
web = source[source.index("bool portal_host"):source.index("Route routes[]")]
json_response = source[source.index("esp_err_t send_json"):source.index("bool receive_body")]
request_body = source[source.index("bool receive_body"):source.index("bool add_status")]
route_start = source.index("Route routes[]")
routing = source[route_start:source.index("}  // namespace\n", route_start)]
start = source[source.index("void start()"):source.index("}  // namespace pandacore::device::api")]
route_type = header[header.index("struct Route {"):header.index("struct Config {")]
application = desk[desk.index("constexpr pandacore::device::api::Route"):desk.index("}  // namespace\n")].replace(
    "pandacore::device::api::Route routes", "Route application_routes")
profile = r"""
struct {
  const Route *routes = application_routes;
  size_t count = std::size(application_routes);
  const char *language_asset = "/desk-i18n.js";
  bool allow_boot_mismatch = true;
  const char *wrong_project_json = R"({"error":"not_pandadesk_firmware"})";
} profile;
namespace http = pandacore::http;
"""
stub_handlers = "\n".join(
    f"esp_err_t {handler}(httpd_req_t*) {{ return 200; }}"
    for handler in re.findall(r'HTTP_(?:GET|POST), (\w+)\}', routing + application)
    if handler not in {"firmware_update_handler", "github_update_check_handler", "webui_handler"}
)

harness = r"""
#define _CRT_SECURE_NO_WARNINGS
#define _ALLOW_COMPILER_AND_STL_VERSION_MISMATCH
#include <cassert>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <cstdint>
#include <iterator>
#include <string_view>
#include <vector>

using esp_err_t = int;
using esp_ota_handle_t = int;
constexpr int ESP_OK = 0, ESP_FAIL = -1, ESP_IMAGE_HEADER_MAGIC = 0xe9, HTTPD_404_NOT_FOUND = 404;
constexpr int ESP_ERR_INVALID_STATE = 1, ESP_ERR_INVALID_ARG = 2, ESP_ERR_INVALID_SIZE = 3;
constexpr int ESP_ERR_OTA_VALIDATE_FAILED = 4;
constexpr uint32_t ESP_APP_DESC_MAGIC_WORD = 0xabcd5432;
struct esp_image_header_t { char data[24]; };
struct esp_image_segment_header_t { char data[8]; };
struct esp_app_desc_t { uint32_t magic_word; char reserved[12], version[32], project_name[32], rest[176]; };
struct esp_partition_t { size_t size; } active{0x3D0000}, slot{0x3D0000};
struct httpd_req_t { size_t content_len; const char *uri; void *user_ctx = nullptr; };
enum httpd_method_t { HTTP_GET, HTTP_POST };
using httpd_handle_t = void *;
constexpr uint16_t ESP_HTTPD_DEF_CTRL_PORT = 32768;
struct httpd_config_t {
  uint16_t server_port = 80, ctrl_port = ESP_HTTPD_DEF_CTRL_PORT;
  size_t max_uri_handlers = 8, stack_size = 4096;
  bool lru_purge_enable = false;
  unsigned recv_wait_timeout = 5;
  bool (*uri_match_fn)(const char *, const char *, size_t) = nullptr;
};
struct httpd_uri_t {
  const char *uri;
  httpd_method_t method;
  esp_err_t (*handler)(httpd_req_t *);
  void *user_ctx;
};
#define HTTPD_DEFAULT_CONFIG() {}
#define ESP_LOGE(...)
#define ESP_LOGI(...)
httpd_handle_t server;
std::vector<httpd_uri_t> registered;
#if defined(CONFIG_PANDACORE_GITHUB_OTA) && defined(CONFIG_PANDACORE_HTTP)
constexpr size_t route_count = 25;
#else
constexpr size_t route_count = 19;
#endif
bool fail_registration;
bool httpd_uri_match_wildcard(const char *, const char *, size_t) { return false; }
int httpd_start(httpd_handle_t *handle, const httpd_config_t *config) {
  assert(registered.empty() && config->max_uri_handlers == route_count);
  assert(config->server_port == 80 && config->ctrl_port == ESP_HTTPD_DEF_CTRL_PORT);
  assert(config->stack_size == 6144 && config->lru_purge_enable && config->recv_wait_timeout == 5);
  assert(config->uri_match_fn == httpd_uri_match_wildcard);
  *handle = &registered;
  return ESP_OK;
}
int httpd_stop(httpd_handle_t handle) {
  assert(handle == &registered);
  registered.clear();
  return ESP_OK;
}
int httpd_register_uri_handler(httpd_handle_t handle, const httpd_uri_t *uri) {
  assert(handle == &registered);
  if (fail_registration && registered.size() == 1) return ESP_FAIL;
  registered.push_back(*uri);
  return ESP_OK;
}
esp_app_desc_t running{ESP_APP_DESC_MAGIC_WORD, {}, {}, "pandadesk_v2", {}};
const auto *esp_app_get_description() { return &running; }
const esp_partition_t *selected = &active;
bool missing_slot;
const esp_partition_t *esp_ota_get_running_partition() { return &active; }
const esp_partition_t *esp_ota_get_boot_partition() { return selected; }
const esp_partition_t *esp_ota_get_next_update_partition(void *) { return missing_slot ? nullptr : &slot; }
enum esp_ota_img_states_t { ESP_OTA_IMG_PENDING_VERIFY };
bool confirmed = false;
int esp_ota_get_state_partition(const esp_partition_t *, esp_ota_img_states_t *state) {
  *state = ESP_OTA_IMG_PENDING_VERIFY;
  return confirmed ? ESP_FAIL : ESP_OK;
}
int esp_ota_mark_app_valid_cancel_rollback() { confirmed = true; return ESP_OK; }
int esp_ota_mark_app_invalid_rollback_and_reboot() { return -1; }
char image[0x400000];
size_t length, cursor, written;
bool began, aborted, validated, boot, restart, invalid;
bool fail_begin, fail_write, fail_select, fail_restart;
std::string_view response;
int httpd_req_recv(httpd_req_t *, char *dest, size_t count) {
  if (cursor >= length) return -1;
  if (count > 37) count = 37; // Force short reads, including inside the descriptor.
  if (count > length - cursor) count = length - cursor;
  memcpy(dest, image + cursor, count);
  cursor += count;
  return static_cast<int>(count);
}
int esp_ota_begin(const esp_partition_t *p, size_t size, int *handle) {
  assert(p == &slot && size <= slot.size);
  if (fail_begin) return -1;
  *handle = 1;
  began = true;
  return 0;
}
int esp_ota_write(int, const void *data, size_t count) {
  assert(began && !memcmp(image + written, data, count));
  if (fail_write) return -1;
  written += count;
  return 0;
}
int esp_ota_abort(int) { aborted = true; return ESP_OK; }
int esp_ota_end(int) {
  assert(began && !aborted && written == length);
  validated = !invalid;
  return validated ? ESP_OK : -1;
}
int esp_ota_set_boot_partition(const esp_partition_t *p) {
  assert(p == &slot && validated && !aborted);
  if (fail_select) return -1;
  boot = true;
  selected = p;
  return ESP_OK;
}
bool schedule_restart() {
  assert(boot && selected == &slot);
  restart = !fail_restart;
  return restart;
}
const char *host = "example.org", *portal = "http://192.168.4.1/";
namespace wifi { const char *captive_portal_url() { return portal; } }
const uint8_t kPortal[]{1}, kIndex[]{2}, kFavicon[]{3}, kI18n[]{4}, kDeskI18n[]{5}, kReleaseNotes[]{6}, kSetup[]{7}, kDevice[]{8}, kOtaJs[]{9}, kOtaCss[]{10};
#include "pandacore/web_assets.hpp"
namespace pandacore::web {
const Asset *find(const char *path) {
  const static Asset assets[] = {
    {"/portal.html", "text/html; charset=utf-8", kPortal, sizeof(kPortal)},
    {"/index.html", "text/html; charset=utf-8", kIndex, sizeof(kIndex)},
    {"/favicon.svg", "image/svg+xml", kFavicon, sizeof(kFavicon)},
    {"/shared/i18n.js", "text/javascript; charset=utf-8", kI18n, sizeof(kI18n)},
    {"/desk-i18n.js", "text/javascript; charset=utf-8", kDeskI18n, sizeof(kDeskI18n)},
    {"/shared/setup.js", "text/javascript; charset=utf-8", kSetup, sizeof(kSetup)},
    {"/shared/device.js", "text/javascript; charset=utf-8", kDevice, sizeof(kDevice)},
    {"/shared/ota.js", "text/javascript; charset=utf-8", kOtaJs, sizeof(kOtaJs)},
    {"/shared/ota.css", "text/css; charset=utf-8", kOtaCss, sizeof(kOtaCss)},
    {"/shared/release-notes.js", "text/javascript; charset=utf-8", kReleaseNotes, sizeof(kReleaseNotes)},
  };
  for (const auto& asset : assets) {
    if (!strcmp(path, asset.path)) return &asset;
  }
  return nullptr;
}
}
bool redirect, location, gzip, no_store;
int status_code;
std::string_view mime;
int httpd_resp_send_err(httpd_req_t *, int code, const char *) { return code; }
int httpd_resp_send_custom_err(httpd_req_t *, const char *, const char *) {
  assert(false && "PandaDesk sends its own error responses");
  return ESP_FAIL;
}
void httpd_resp_set_type(httpd_req_t *, const char *type) { mime = type; }
const char *content_type = "text/plain";
const char *authorization = "";
struct Sessions {
  using Token = char[33];
  bool valid(const char *token) { return !strcmp(token, "approved"); }
} sessions;
int httpd_req_get_hdr_value_str(httpd_req_t *, const char *name, char *out, size_t size) {
  snprintf(out, size, "%s", !strcmp(name, "Authorization") ? authorization :
           !strcmp(name, "Content-Type") ? content_type : host);
  return ESP_OK;
}
void httpd_resp_set_status(httpd_req_t *, const char *status) {
  no_store = false;
  status_code = std::atoi(status);
  redirect = status_code == 302;
}
void httpd_resp_set_hdr(httpd_req_t *, const char *key, const char *value) {
  if (!strcmp(key, "Location")) location = !strcmp(value, portal);
  if (!strcmp(key, "Content-Encoding")) gzip = !strcmp(value, "gzip");
  if (!strcmp(key, "Cache-Control")) no_store = !strcmp(value, "no-store");
}
int httpd_resp_sendstr(httpd_req_t *, const char *body) {
  if (mime == "application/json") {
    assert(no_store);
    response = body;
    return status_code;
  }
  assert(strstr(body, portal) && strstr(body, "refresh") && !gzip && redirect == location);
  return redirect ? 302 : 200;
}
int httpd_resp_send(httpd_req_t *, const char *data, size_t size) {
  assert(gzip && !redirect && size == 1);
  return data[0];
}
"""

checks = r"""
int main(int argc, char **argv) {
  assert(argc == 3);
  auto load_image = [](const char *path) {
    FILE *file = fopen(path, "rb");
    assert(file);
    length = fread(image, 1, sizeof(image), file);
    fclose(file);
    assert(length > 0 && length < sizeof(image));
    return length;
  };
  httpd_req_t upload{load_image(argv[2]), nullptr};
  auto attempt = [&](bool reset_slot = true) {
    cursor = written = 0;
    began = aborted = validated = boot = restart = false;
    if (reset_slot) selected = &active;
    return firmware_update_handler(&upload);
  };
  assert(attempt() == 400 && !began && !boot && selected == &active);
  assert(response == R"({"error":"not_pandadesk_firmware"})"); // The USB full image has a bootloader header.

  const auto app_size = load_image(argv[1]);
  upload.content_len = app_size;
  // The bootloader can have fallen back to the running app since the last update.
  selected = &slot;
  assert(attempt(false) == 202 && restart);
  assert(response == R"({"installed":true,"rebooting":true})");
#ifdef CONFIG_PANDACORE_OTA
  assert(attempt(false) == 500 && !began && selected == &slot);
  assert(response == R"({"error":"update_begin_failed"})");
#endif
  missing_slot = true;
  assert(attempt() == 400 && !began && response == R"({"error":"invalid_firmware_size"})");
  missing_slot = false;
  upload.content_len = sizeof(image);
  assert(attempt() == 400 && !began && response == R"({"error":"invalid_firmware_size"})");
  upload.content_len = 0;
  assert(attempt() == 400 && !began && response == R"({"error":"invalid_firmware_size"})");
  upload.content_len = length;
  image[80] ^= 1;
  assert(attempt() == 400 && !began && response == R"({"error":"not_pandadesk_firmware"})");
  image[80] ^= 1;
  length = 32;
  assert(attempt() == 400 && !began && response == R"({"error":"update_upload_incomplete"})");
  length = app_size - 1;
  assert(attempt() == 400 && aborted && !boot);
  assert(response == R"({"error":"update_upload_incomplete"})" && selected == &active);
  length = app_size;
  fail_begin = true;
  assert(attempt() == 500 && !began && response == R"({"error":"update_begin_failed"})");
  fail_begin = false;
  fail_write = true;
  assert(attempt() == 500 && aborted && !boot && response == R"({"error":"update_write_failed"})");
  fail_write = false;
  invalid = true;
  assert(attempt() == 400 && !boot && !restart);
  assert(response == R"({"error":"invalid_firmware_image"})" && selected == &active);
  invalid = false;
  fail_select = true;
  assert(attempt() == 500 && validated && !boot && !restart);
  assert(response == R"({"error":"update_select_failed"})" && selected == &active);
  fail_select = false;
  fail_restart = true;
  assert(attempt() == 500 && boot && !restart && selected == &slot);
  assert(response == R"({"error":"reboot_schedule_failed","installed":true})");
  fail_restart = false;
  assert(attempt() == 202 && boot && restart);

  char text[65];
  httpd_req_t body{64, "/api/v1/settings/device"};
  cursor = 0;
  assert(receive_body(&body, text, sizeof(text)) && cursor == 64 && text[64] == '\0');
  assert(!memcmp(text, image, 64));
  body.content_len = 65;
  assert(!receive_body(&body, text, sizeof(text)) && cursor == 64);
  body.content_len = 0;
  assert(!receive_body(&body, text, sizeof(text)) && cursor == 64);
  body.content_len = 64;
  length = cursor + 2;
  assert(!receive_body(&body, text, sizeof(text)) && cursor == length);

  fail_registration = true;
  start();
  assert(server == nullptr && registered.empty() && !confirmed);
  fail_registration = false;
  start();
  assert(server && registered.size() == route_count && confirmed);
  start();
  assert(registered.size() == route_count && !strcmp(registered.back().uri, "/*"));
  auto call = [](const char *path, httpd_method_t method) {
    for (const auto& route : registered) {
      if (route.method != method || strcmp(route.uri, path)) continue;
      httpd_req_t request{0, path, route.user_ctx};
      return route.handler(&request);
    }
    return ESP_FAIL;
  };
  assert(call("/api/v1/state", HTTP_GET) == 403 && response == R"({"error":"setup_in_progress"})");
  assert(call("/api/v1/settings/wifi", HTTP_POST) == 403);
#if defined(CONFIG_PANDACORE_GITHUB_OTA) && defined(CONFIG_PANDACORE_HTTP)
  assert(call("/api/v1/update/github", HTTP_GET) == 403);
  assert(call("/api/v1/update/github", HTTP_POST) == 403);
  assert(call("/api/v1/update/github/check", HTTP_POST) == 403);
#endif
  assert(call("/api/v1/settings/wifi/scan", HTTP_GET) == 403);
  host = "192.168.4.1:80";
  assert(call("/api/v1/settings/wifi", HTTP_POST) == 200);
  assert(call("/api/v1/settings/wifi/scan", HTTP_GET) == 200);
  assert(call("/api/v1/settings/wifi", HTTP_GET) == 403);
  host = "example.org";
  auto get = [](const char *path) {
    redirect = location = gzip = false;
    mime = {};
    httpd_req_t request{0, path};
    return webui_handler(&request);
  };
  assert(get("/") == 302 && get("/generate_204") == 302 && get("/connecttest.txt") == 302);
  assert(get("/hotspot-detect.html") == 200 && get("/library/test/success.html?q") == 200);
  host = "192.168.4.1:80";
  assert(get("/?setup") == 1 && mime == "text/html; charset=utf-8");
  assert(get("/favicon.svg") == 3 && mime == "image/svg+xml");
  assert(get("/shared/i18n.js") == 4 && mime == "text/javascript; charset=utf-8");
  assert(get("/desk-i18n.js") == 5 && mime == "text/javascript; charset=utf-8");
  assert(get("/api/missing") == 404);
  assert(get("/shared/setup.js") == 7 && get("/shared/device.js") == 302);
  authorization = "Bearer approved";
  assert(call("/api/v1/backup", HTTP_GET) == 403);
  portal = nullptr;
  assert(call("/api/v1/backup", HTTP_GET) == 200 && call("/api/v1/restore", HTTP_POST) == 200);
  authorization = "Bearer invalid";
  assert(call("/api/v1/backup", HTTP_POST) == 401);
  authorization = "";
  assert(call("/api/v1/backup", HTTP_GET) == 401 && call("/api/v1/restore", HTTP_POST) == 401);
#if defined(CONFIG_PANDACORE_GITHUB_OTA) && defined(CONFIG_PANDACORE_HTTP)
  assert(call("/api/v1/update/github/check", HTTP_POST) == 415 && !force_check);
  content_type = "application/json";
  assert(call("/api/v1/update/github/check", HTTP_POST) == 200 && force_check);
#endif
  assert(call("/api/v1/state", HTTP_GET) == 200);
  assert(get("/") == 2 && get("/favicon.svg") == 3 && get("/api/missing") == 404);
  assert(get("/shared/i18n.js") == 4 && get("/desk-i18n.js") == 5);
  assert(get("/shared/device.js") == 8);
  assert(get("/shared/ota.js") == 9 && mime == "text/javascript; charset=utf-8" && gzip);
  assert(get("/shared/ota.css") == 10 && mime == "text/css; charset=utf-8" && gzip);
  assert(get("/shared/release-notes.js") == 6 && mime == "text/javascript; charset=utf-8" && gzip);
  puts("HTTP checks passed: routes, setup restrictions, request bodies, JSON, WebUI and OTA.");
}
"""
with tempfile.TemporaryDirectory(prefix="pandadesk-http-") as directory:
    temporary = Path(directory)
    path = temporary / "http.cpp"
    flags = [f"-I{temporary}", f"-I{core / 'include'}"]
    config = "".join(f"#define CONFIG_PANDACORE_{module} 1\n" for module in ("OTA", "HTTP", "GITHUB_OTA", "WEB_ASSETS"))
    shared = """bool force_check;
struct {
  bool installing() const { return false; }
  esp_err_t status(httpd_req_t *, bool force) {
    force_check = force;
    return 200;
  }
} github_updates;
auto &updates() { return github_updates; }
"""
    for header in ("esp_app_desc.h", "esp_err.h", "esp_image_format.h", "esp_ota_ops.h", "esp_partition.h",
                   "esp_http_server.h", "sdkconfig.h"):
        (temporary / header).write_text("", encoding="utf-8")
    for module in ("http", "ota"):
        shared += f'\n#include "{(core / "src" / (module + ".cpp")).as_posix()}"\n'
    shared += 'pandacore::SystemInfo pandacore::system_info() { return {}; }\n'
    path.write_text("\n".join((config, harness, shared, json_response, request_body,
                               route_type, stub_handlers, application, profile, github_check, ota, web, routing, start, checks)), encoding="utf-8")
    exe = path.with_suffix(".exe")
    if Path(args.cxx).stem.lower() == "cl":
        command = [args.cxx, "/nologo", "/EHsc", "/std:c++20", *flags, str(path), f"/Fe:{exe}"]
    else:
        command = [args.cxx, "-std=c++20", *flags, str(path), "-o", str(exe)]
    subprocess.run(command, cwd=directory, check=True)
    subprocess.run([str(exe), str(build / f"pandadesk-v{version}-ota.bin"),
                    str(build / f"pandadesk-v{version}-full.bin")], check=True)
