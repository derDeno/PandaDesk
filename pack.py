"""Package the USB full image and OTA app image."""
import json
from pathlib import Path
import shutil
import subprocess

Import("env")

root = Path(env["PROJECT_DIR"])
build = Path(env.subst("$BUILD_DIR"))
version_file = root / "version.txt"
core_script = root / "managed_components/derdeno__pandacore/tools/platformio_web.py"
cache = build / "CMakeCache.txt"
# Refresh the embedded version, feature defaults and Registry dependency on incremental builds.
configure_inputs = [
    version_file, root / "web/assets.txt", root / "src/idf_component.yml",
    root / "sdkconfig.defaults",
]
if cache.exists() and (
    not core_script.is_file()
    or any(path.stat().st_mtime_ns > cache.stat().st_mtime_ns for path in configure_inputs)
):
    cache.unlink()


app = build / "firmware.bin"
flash_args = build / "flasher_args.json"
version = version_file.read_text(encoding="utf-8").strip()
full = build / f"pandadesk-v{version}-full.bin"
ota = build / f"pandadesk-v{version}-ota.bin"


def package(target, source, env):
    args = json.loads(flash_args.read_text(encoding="utf-8"))
    tool = Path(env.PioPlatform().get_package_dir("tool-esptoolpy")) / "esptool.py"
    subprocess.run([
        env.subst("$PYTHONEXE"), str(tool), "--chip", "esp32c6", "merge_bin",
        "-o", target[0].get_abspath(), "--flash_size", "8MB",
        args["bootloader"]["offset"], str(build / "bootloader.bin"),
        args["partition-table"]["offset"], str(build / "partitions.bin"),
        args["otadata"]["offset"], str(build / "ota_data_initial.bin"),
        args["app"]["offset"], str(app),
    ], check=True)
    shutil.copyfile(app, target[1].get_abspath())


images = env.Command(
    [str(full), str(ota)],
    [str(path) for path in (app, flash_args, version_file, root / "pack.py", build / "bootloader.bin",
                            build / "partitions.bin", build / "ota_data_initial.bin")],
    package,
)
env.Alias("buildprog", images)
