"""Verify the existing typed PandaDesk NVS schema through PandaCore."""
import argparse
from pathlib import Path
from core_path import core
import subprocess
import tempfile


firmware = Path(__file__).resolve().parents[1]
cjson = firmware / "managed_components/espressif__cjson/cJSON"
parser = argparse.ArgumentParser(description=__doc__)
parser.add_argument("--cxx", default="clang++")
args = parser.parse_args()
msvc = Path(args.cxx).stem.lower() == "cl"


def section(file, first, last):
    source = ((core if file.startswith("device_") else firmware) / "src" / file).read_text(encoding="utf-8")
    start = source.index(first)
    return source[start:source.index(last, start)]


with tempfile.TemporaryDirectory(prefix="pandadesk-storage-") as directory:
    temporary = Path(directory)
    # The test provides the NVS interface and executes the real settings handlers.
    for header in ("nvs.h", "sdkconfig.h"):
        (temporary / header).write_text("#pragma once\n", encoding="utf-8")
    handlers = [
        "namespace pandacore::device { namespace mqtt { using pandadesk::mqtt::reload; } }",
        "namespace pandadesk {",
        "namespace storage = pandacore::storage;",
        "namespace wifi {",
        section("device_wifi.cpp", "struct Credentials {", "void initialize_hostnames"),
        section("device_wifi.cpp", "bool load_credentials(", "// Station connection policy"),
        "}  // namespace wifi",
        "namespace mqtt {",
        section("device_mqtt.cpp", "constexpr size_t kHostLength", "EventGroupHandle_t gEvents"),
        section("device_mqtt.cpp", "struct Settings {", "int publish("),
        section("mqtt.cpp", "constexpr uint16_t kDefaultMinHeight", "std::atomic"),
        section("mqtt.cpp", "bool load_height_limits", "cJSON *make_state"),
        "}  // namespace mqtt",
        section("app_main.cpp", "uint8_t load_led_brightness(", "void apply_led_brightness"),
        "namespace api {",
        section("api.cpp", "constexpr uint16_t kDefaultMinHeight", "bool desk_ready"),
        section("device_http.cpp", "constexpr size_t kMaxBodyLength", "httpd_handle_t server"),
        section("device_http.cpp", "esp_err_t wifi_settings_get_handler", "void reboot_task"),
        section("device_http.cpp", "esp_err_t wifi_settings_post_handler", "esp_err_t device_restart_handler"),
        section("api.cpp", "bool valid_desk_profile", "constexpr pandacore::device::api::Route"),
        "struct { esp_err_t (*read_settings)(cJSON *); esp_err_t (*write_settings)(const cJSON *, bool, bool); }",
        "profile{read_settings, write_settings};",
        section("device_http.cpp", "esp_err_t mqtt_settings_get_handler", "esp_err_t github_update_status_handler"),
        "}  // namespace api",
        "}  // namespace pandadesk",
    ]
    (temporary / "settings_handlers.hpp").write_text("\n".join(handlers), encoding="utf-8")
    cjson_object = temporary / ("cJSON.obj" if msvc else "cJSON.o")
    if msvc:
        command = [args.cxx, "/nologo", "/TC", "/c", str(cjson / "cJSON.c"), f"/Fo:{cjson_object}"]
    else:
        command = [args.cxx, "-x", "c", "-c", str(cjson / "cJSON.c"), "-o", str(cjson_object)]
    subprocess.run(command, cwd=temporary, check=True)
    executable = temporary / "storage.exe"
    flags = [f"-I{path}" for path in (temporary, firmware / "include", cjson)]
    flags += [f"-I{core / 'include'}", f"-I{core / 'src'}", "-DCONFIG_PANDACORE_STORAGE=1"]
    sources = [str(firmware / "tests/storage_test.cpp"), str(cjson_object)]
    if msvc:
        command = [args.cxx, "/nologo", "/EHsc", "/std:c++17", *flags, *sources, f"/Fe:{executable}"]
    else:
        command = [args.cxx, "-std=c++17", *flags, *sources, "-o", str(executable)]
    subprocess.run(command, cwd=temporary, check=True)
    subprocess.run([str(executable)], cwd=temporary, check=True)
