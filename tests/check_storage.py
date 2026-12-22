"""Verify the existing typed PandaDesk NVS schema through both firmware paths."""
import argparse
from pathlib import Path
import subprocess
import tempfile


firmware = Path(__file__).resolve().parents[1]
core = firmware / "managed_components/derdeno__pandacore"
cjson = firmware / "managed_components/espressif__cjson/cJSON"
parser = argparse.ArgumentParser(description=__doc__)
parser.add_argument("--pandacore", action="store_true", help="Also run against the PandaCore Registry package")
parser.add_argument("--cxx", default="clang++")
args = parser.parse_args()
msvc = Path(args.cxx).stem.lower() == "cl"


def section(file, first, last):
    source = (firmware / "src" / file).read_text(encoding="utf-8")
    start = source.index(first)
    return source[start:source.index(last, start)]


with tempfile.TemporaryDirectory(prefix="pandadesk-storage-") as directory:
    temporary = Path(directory)
    # The test provides the NVS interface and executes the real settings handlers.
    for header in ("nvs.h", "sdkconfig.h"):
        (temporary / header).write_text("#pragma once\n", encoding="utf-8")
    handlers = [
        "namespace pandadesk {",
        "namespace wifi {",
        section("wifi.cpp", "struct Credentials {", "void initialize_hostnames"),
        section("wifi.cpp", "bool load_credentials(", "// Station connection policy"),
        "}  // namespace wifi",
        "namespace mqtt {",
        section("mqtt.cpp", "constexpr size_t kHostLength", "EventGroupHandle_t gEvents"),
        section("mqtt.cpp", "struct Settings {", "bool desk_ready"),
        section("mqtt.cpp", "bool load_height_limits", "int publish("),
        "}  // namespace mqtt",
        section("app_main.cpp", "uint8_t load_led_brightness(", "void apply_led_brightness"),
        "namespace api {",
        section("api.cpp", "constexpr size_t kMaxBodyLength", "#ifndef CONFIG_PANDACORE_WEB_ASSETS"),
        section("api.cpp", "esp_err_t wifi_settings_get_handler", "void reboot_task"),
        section("api.cpp", "esp_err_t wifi_settings_post_handler", "esp_err_t device_restart_handler"),
        section("api.cpp", "esp_err_t mqtt_settings_get_handler", "esp_err_t firmware_update_handler"),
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
    for pilot in (False, True) if args.pandacore else (False,):
        executable = temporary / ("pilot.exe" if pilot else "standalone.exe")
        flags = [f"-I{path}" for path in (temporary, firmware / "include", cjson)]
        if pilot:
            flags += [f"-I{core / 'include'}", f"-I{core / 'src'}", "-DCONFIG_PANDACORE_STORAGE=1"]
        sources = [str(firmware / "tests/storage_test.cpp"), str(cjson_object)]
        if msvc:
            command = [args.cxx, "/nologo", "/EHsc", "/std:c++17", *flags, *sources, f"/Fe:{executable}"]
        else:
            command = [args.cxx, "-std=c++17", *flags, *sources, "-o", str(executable)]
        subprocess.run(command, cwd=temporary, check=True)
        subprocess.run([str(executable)], cwd=temporary, check=True)
