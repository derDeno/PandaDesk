"""Embed the UI and package the USB full image and OTA app image."""
import gzip
import json
from pathlib import Path
import shutil
import subprocess

Import("env")

root = Path(env["PROJECT_DIR"])
build = Path(env.subst("$BUILD_DIR"))
version_file = root / "version.txt"
use_pandacore = env.GetProjectOption("custom_pandacore_assets", "") == "yes"
for name in ("i18n.js", "release-notes.js"):
    shared_source = root.parents[1] / "PandaCore/library/web/shared" / name
    shared_asset = root / "web/shared" / name
    if shared_source.is_file():
        source = shared_source.read_text(encoding="utf-8")
        if not shared_asset.is_file() or shared_asset.read_text(encoding="utf-8") != source:
            shared_asset.parent.mkdir(parents=True, exist_ok=True)
            shared_asset.write_text(source, encoding="utf-8", newline="\n")
core_script = root / "managed_components/derdeno__pandacore/tools/platformio_web.py"
cache = build / "CMakeCache.txt"
# CMake embeds the app version. A standalone configure can also prune PandaCore.
configure_inputs = [version_file, root / "web/assets.txt"]
if use_pandacore:
    configure_inputs.append(root / "pandadesk_core/idf_component.yml")
if cache.exists() and (
    (use_pandacore and not core_script.is_file())
    or any(path.stat().st_mtime_ns > cache.stat().st_mtime_ns for path in configure_inputs)
):
    cache.unlink()

if not use_pandacore:
    generated = root / ".pio"
    generated.mkdir(exist_ok=True)
    for name in (root / "web" / "assets.txt").read_text(encoding="utf-8").splitlines():
        asset = root / "web" / name
        data = gzip.compress(asset.read_bytes(), compresslevel=9, mtime=0)
        header = generated / f"{asset.stem}.inc"
        contents = "\n".join(",".join(map(str, data[i:i+32])) + "," for i in range(0, len(data), 32))
        if not header.exists() or header.read_text(encoding="utf-8") != contents:
            header.write_text(contents, encoding="utf-8")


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
