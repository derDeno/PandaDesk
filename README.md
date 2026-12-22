# PandaDesk

Add local wireless control to your height-adjustable desk. PandaDesk lets you use
a browser, Elgato Stream Deck, Home Assistant, or your own integration while keeping
the original handset on supported desk/controller combinations.

**PandaDesk's standout feature: one board for all three common desk controller types.**
It is the only board on the market that supports Jiecang RJ12, Jiecang/Jarvis RJ45,
and Loctek/FlexiSpot RJ45, while most alternatives support just one.

> [!IMPORTANT]
> PandaDesk V1 is a prototype. Check the [hardware and compatibility guide](https://github.com/derDeno/PandaDesk/wiki/Hardware-and-compatibility)
> for your exact controller and handset before connecting it. Connect only one
> desk/interface pair at a time; connected signals and supplies must stay within 0–5 V.

## What you can do

- Move your desk from the built-in web UI and view its height and status.
- Set sitting/standing target heights on supported profiles.
- Recall and save desk presets, and use controller child lock where supported.
- Add Stream Deck keys for everyday desk control.
- Connect Home Assistant through MQTT or build a local integration with the HTTP API.
- Update the firmware and its built-in web UI together from your browser.

Available controls depend on the selected desk profile and data reported by the controller.

## Get started

1. Check [compatibility and wiring](https://github.com/derDeno/PandaDesk/wiki/Hardware-and-compatibility).
   For a new board or an upgrade from 1.x, [install firmware 2 over USB](#firmware-2).
2. Join the open **PandaDesk-XXXX** network. Open the Wi-Fi sign-in window or
   visit `http://192.168.4.1/`. Use **Scan for networks** or enter a 2.4 GHz SSID.
3. Enter the password and choose **Connect and save**. PandaDesk tests the connection
   before saving and rebooting. Join the same network and open `http://pandadesk.local/`.
4. Choose your desk profile/model and height limits in **Settings → Desk settings**,
   save, and restart the device.

Follow the [setup guide](https://github.com/derDeno/PandaDesk/wiki/Setup) for detailed steps and connection troubleshooting.

## Firmware 2

The [release downloads](https://github.com/derDeno/PandaDesk/releases) for the
ESP32-C6-WROOM-1-N8 board (8 MiB) include the USB full image and the OTA app
image. The full image contains the bootloader, partition table, initial OTA
data and application. **Use it for the first installation, when upgrading
from 1.x or when switching from firmware that used the combined USB/OTA
file.** Record your settings first. Writing the full image at `0x0` clears
saved Wi-Fi, desk and MQTT settings.

With esptool installed, use the downloaded filename in this command.

```sh
python -m esptool --chip esp32c6 write_flash 0x0 pandadesk-v2.0.0-full.bin
```

To build from source, run `pio run -e pandadesk-c6` in the directory containing
`platformio.ini`. PlatformIO writes both release files to
`.pio/build/pandadesk-c6/`. For a direct USB installation from source, use
`pio run -e pandadesk-c6 -t upload`.

Once the app-only updater is installed, open **Settings → Firmware update**,
select `pandadesk-v<version>-ota.bin` and choose **Upload and install**.
Keep the device powered through the restart. This file contains the same
application bytes as `firmware.bin`, with the WebUI, portal and icon embedded.
PandaDesk validates the application and writes it to the inactive OTA slot.
Your settings are retained. The **Info** tab shows the installed version.

### PandaCore dependency

From the firmware directory of a PandaDesk checkout, build and verify the
standard firmware.

```sh
pio run -e pandadesk-c6
python tests/check_firmware.py
```

The standard build pins `derdeno/pandacore` to `0.9.0` from the ESP Component
Registry in `dependencies.lock`. Build it before running the host tests so
the Component Manager installs the package in `managed_components`. PandaDesk
uses PandaCore for captive DNS, the 8 KiB diagnostic log buffer, the three existing
web assets and station connection attempts. The setup page and Wi-Fi scan use
the existing HTTP routes. During setup, the station tests the candidate until
it gets an IP address on the requested SSID. It then disconnects and restores
the previous station configuration. PandaDesk saves the submitted settings
to its existing NVS keys and schedules the usual restart after a successful
test. The AP name, portal behavior and reconnect intervals remain compatible.

Run the same scripted radio events through both station paths from the
firmware directory. The test accepts `--cxx cl` from a Visual Studio
developer shell.

```sh
python tests/check_wifi_reconnect.py
python tests/check_wifi_reconnect.py --pandacore
```

PandaCore also validates and installs the application for
`POST /api/v1/update/firmware`. The HTTP test checks the bytes written to the
inactive slot, boot selection and PandaDesk's existing status and error responses.

```sh
python tests/check_http.py
```

PandaDesk uses PandaCore to start the ESP-MQTT transport, check complete
incoming messages, publish with the existing QoS and build Discovery topics.
PandaDesk defines its existing broker settings, state payloads, entity IDs
and commands. The Home Assistant test runs both paths and compares published
messages, including retained clears for unsupported entities and discovery
after a reconnect.

```sh
python tests/check_mqtt.py --pandacore
```

PandaDesk uses PandaCore to start the HTTP server, register the existing routes
in order, read bounded request bodies, and send JSON. PandaDesk still controls
its setup access checks, response schemas and NVS settings. Run
`tests/check_http.py` for both environments to check route registration,
setup and LAN requests, body limits, and app-only firmware uploads.

PandaDesk uses PandaCore to manage NVS namespace handles. It reads and writes
the existing typed entries directly, so an OTA upgrade can keep using the
settings already on the device.

| Namespace | String keys | `u8` keys | `u16` keys |
|---|---|---|---|
| `wifi` | `ssid`, `password` | | |
| `device` | `desk_profile`, `desk_model` | `led_brightness` | `min_h_tenths`, `max_h_tenths` |
| `mqtt` | `host`, `username`, `password` | `enabled` | `port` |

Run the host compatibility check against a pre-populated NVS test double.

```sh
python tests/check_storage.py --pandacore
```

The `pandadesk-c6-legacy` environment builds the previous implementation for
comparison. It keeps its previous dependencies in `dependencies.legacy.lock`.

```sh
pio run -e pandadesk-c6-legacy
python tests/check_firmware.py --env pandadesk-c6-legacy
python tests/check_http.py --env pandadesk-c6-legacy
```

## Documentation

| I want to… | Guide |
| --- | --- |
| Set up PandaDesk | [Setup and network access](https://github.com/derDeno/PandaDesk/wiki/Setup) |
| Use desk controls, presets, logs, or updates | [Using the web UI](https://github.com/derDeno/PandaDesk/wiki/Web-UI) |
| Control my desk with Stream Deck | [Stream Deck plugin](https://github.com/derDeno/PandaDesk/wiki/Stream-Deck-plugin) — available on the Elgato Marketplace; direct link coming soon. |
| Use the API | [HTTP API reference and examples](https://github.com/derDeno/PandaDesk/wiki/HTTP-API) |
| Connect Home Assistant | [Home Assistant / MQTT](https://github.com/derDeno/PandaDesk/wiki/Home-Assistant-and-MQTT) |
| Check connectors, power, or hardware details | [Hardware and compatibility](https://github.com/derDeno/PandaDesk/wiki/Hardware-and-compatibility) |
| Build or flash the firmware | [Building, flashing, and updating](https://github.com/derDeno/PandaDesk/wiki/Building-and-flashing) |
| Explore protocols, GPIOs, or firmware internals | [Firmware architecture](https://github.com/derDeno/PandaDesk/wiki/Firmware-architecture) |

All guides are maintained directly in the [public PandaDesk wiki](https://github.com/derDeno/PandaDesk/wiki).

## Contributing

Protocol captures, desk profiles, compatibility reports, and hardware testing are
welcome. Include exact controller/handset identifiers and measurements; see the
[technical contribution notes](https://github.com/derDeno/PandaDesk/wiki/Firmware-architecture#contributing).

## License

See the [project license](LICENSE.md) for software/firmware and hardware terms.
