"""Verify the USB full image and OTA app image after building PandaDesk."""
from pathlib import Path
import argparse
import struct
import zlib

root = Path(__file__).resolve().parents[1]
parser = argparse.ArgumentParser(description=__doc__)
parser.add_argument("--env", choices=("pandadesk-c6", "pandadesk-c6-pandacore"),
                    default="pandadesk-c6")
build = root / ".pio" / "build" / parser.parse_args().env
version = (root / "version.txt").read_text(encoding="utf-8").strip()
image = (build / f"pandadesk-v{version}-full.bin").read_bytes()
app = (build / f"pandadesk-v{version}-ota.bin").read_bytes()
assert app == (build / "firmware.bin").read_bytes()
table = (build / "partitions.bin").read_bytes()
assert image[0] == 0xE9 and image[3] >> 4 == 3, "Expected an 8 MiB bootloader"
assert image[0x8000:0x8000 + len(table)] == table
assert image[0x9000:0x11000] == b"\xff" * 0x8000
assert image[0x20000:] == app
assert app[0] == 0xE9 and app[48:80].rstrip(b"\0").decode() == version
assert app[80:112].rstrip(b"\0") == b"pandadesk_v2"

partitions = []
for offset in range(0, len(table), 32):
    magic, kind, subtype, address, size, label, flags = struct.unpack_from("<HBBII16sI", table, offset)
    if magic != 0x50AA:
        break
    partitions.append((kind, subtype, address, size))
assert partitions == [
    (1, 2, 0x9000, 0x6000), (1, 0, 0xf000, 0x2000), (1, 1, 0x11000, 0x1000),
    (0, 0x10, 0x20000, 0x3D0000), (0, 0x11, 0x3F0000, 0x3D0000),
    (1, 3, 0x7C0000, 0x40000),
], partitions
assert len(app) <= 0x3D0000

# Inflate directly from the app to catch stale incremental builds and missing assets.
assets = []
cursor = 0
while (cursor := app.find(b"\x1f\x8b\x08", cursor)) != -1:
    try:
        stream = zlib.decompressobj(wbits=31)
        data = stream.decompress(app[cursor:], 512 * 1024)
        if stream.eof:
            assets.append(data)
    except zlib.error:
        pass
    cursor += 3
project_web = root / "web"
package_web = root / "managed_components/derdeno__pandacore/web"
for name in (project_web / "assets.txt").read_text(encoding="utf-8").splitlines():
    asset = package_web / name[1:] if name.startswith("@") else project_web / name
    assert asset.read_bytes() in assets, name
print(f"PandaDesk {version}: USB {len(image)} bytes, OTA {len(app)} bytes. Layout and embedded web assets verified.")
