"""Run the Jiecang UART command task against a simulated controller and clock."""

import os
from pathlib import Path
from core_path import core
import shlex
import subprocess
import tempfile


firmware = Path(__file__).resolve().parents[1]
with tempfile.TemporaryDirectory(prefix="pandadesk-jiecang-") as directory:
    temporary = Path(directory)
    for header in (
        "esp_err.h", "esp_log.h", "driver/gpio.h", "driver/uart.h", "nvs.h", "sdkconfig.h",
        "freertos/FreeRTOS.h", "freertos/queue.h", "freertos/semphr.h", "freertos/task.h",
    ):
        path = temporary / header
        path.parent.mkdir(parents=True, exist_ok=True)
        path.write_text("#pragma once\n", encoding="utf-8")
    executable = temporary / ("transport.exe" if os.name == "nt" else "transport")
    compiler = os.environ.get("CXX", "clang++")
    flags = (["/nologo", "/std:c++17", "/EHsc", f"/Fe:{executable}"]
             if compiler in ("cl", "cl.exe") else ["-std=c++17", "-Wall", "-Wextra", "-o", str(executable)])
    subprocess.run([
        compiler, *flags, *shlex.split(os.environ.get("CXXFLAGS", "")),
        f"-I{temporary}", f"-I{core / 'include'}", f"-I{core / 'src'}", f"-I{firmware / 'include'}",
        str(firmware / "tests/jiecang_transport_test.cpp"),
        str(firmware / "src/jiecang_rj12.cpp"),
    ], cwd=temporary, check=True)
    subprocess.run([str(executable)], check=True)
