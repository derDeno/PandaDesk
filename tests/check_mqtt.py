"""Run the real MQTT implementation against a host-side broker/desk test double.

Use --pandacore to compare protocol traces and verify firmware update discovery.
Requires a host C++ compiler and cJSON from the PlatformIO dependencies.
"""

import argparse
import difflib
import itertools
import os
from pathlib import Path
import shlex
import subprocess
import tempfile


firmware = Path(__file__).resolve().parents[1]
core = firmware / "managed_components/derdeno__pandacore"
cjson = firmware / "managed_components/espressif__cjson/cJSON"
parser = argparse.ArgumentParser(description=__doc__)
parser.add_argument("--pandacore", action="store_true", help="Compare with the PandaCore Registry build")
parser.add_argument("--cxx", default=os.environ.get("CXX", "clang++"))
args = parser.parse_args()
compiler = args.cxx
msvc = Path(compiler).stem.lower() == "cl"
extra = shlex.split(os.environ.get("CXXFLAGS", ""), posix=os.name != "nt")
with tempfile.TemporaryDirectory(prefix="pandadesk-mqtt-") as directory:
    temporary = Path(directory)
    # SDK calls are implemented by mqtt_test.cpp; these headers stand in for the SDK.
    for header in (
        "esp_app_desc.h", "esp_err.h", "esp_log.h", "esp_mac.h", "esp_timer.h", "mqtt_client.h", "nvs.h", "sdkconfig.h",
        "freertos/FreeRTOS.h", "freertos/event_groups.h", "freertos/task.h",
    ):
        path = temporary / header
        path.parent.mkdir(parents=True, exist_ok=True)
        path.write_text("#pragma once\n", encoding="utf-8")
    cjson_object = temporary / ("cJSON.obj" if msvc else "cJSON.o")
    if msvc:
        command = [compiler, "/nologo", "/TC", "/c", str(cjson / "cJSON.c"), f"/Fo:{cjson_object}"]
    else:
        command = [compiler, "-x", "c", "-c", str(cjson / "cJSON.c"), "-o", str(cjson_object)]
    subprocess.run(command, cwd=temporary, check=True)

    def run(pilot, firmware_updates=False):
        executable = temporary / ("mqtt_test.exe" if os.name == "nt" else "mqtt_test")
        flags = [f"-I{path}" for path in (temporary, firmware / "include", cjson, core / "include")]
        flags += ["-DCONFIG_PANDACORE_PCB_IDENTITY=1"]
        if pilot:
            flags += ["-DCONFIG_PANDACORE_MQTT=1", "-DCONFIG_PANDACORE_DISCOVERY=1",
                      "-DCONFIG_PANDACORE_STORAGE=1"]
        if firmware_updates:
            flags += ["-DCONFIG_PANDACORE_GITHUB_OTA=1", "-DCONFIG_PANDACORE_HTTP=1"]
        sources = [str(firmware / "tests/mqtt_test.cpp"), str(cjson_object)]
        if msvc:
            command = [compiler, "/nologo", "/EHsc", "/std:c++17", *extra, *flags, *sources, f"/Fe:{executable}"]
        else:
            command = [compiler, "-std=c++17", "-Wall", "-Wextra", "-Wno-unused-parameter",
                       *extra, *flags, *sources, "-o", str(executable)]
        subprocess.run(command, cwd=temporary, check=True)
        result = subprocess.run([str(executable)], cwd=temporary, stdout=subprocess.PIPE,
                                text=True, encoding="utf-8")
        if result.returncode:
            print("\n".join(result.stdout.splitlines()[-8:]))
            result.check_returncode()
        return result.stdout.splitlines()

    baseline = run(False)
    if args.pandacore:
        pilot = run(True)
        if pilot != baseline:
            differences = difflib.unified_diff(baseline, pilot, fromfile="PandaDesk", tofile="PandaCore", lineterm="")
            raise SystemExit("\n".join(itertools.islice(differences, 30)))
        publishes = sum(line.startswith("publish\t") for line in baseline)
        subscriptions = sum(line.startswith("subscribe\t") for line in baseline)
        print(f"Identical MQTT traces across both profiles: {publishes} publishes, {subscriptions} subscriptions")
        print(run(True, firmware_updates=True)[-1])
    print(baseline[-1])
