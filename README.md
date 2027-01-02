# PandaDesk

[Documentation](https://derdeno.github.io/PandaDesk/) · [Firmware releases](https://github.com/derDeno/PandaDesk/releases)

PandaDesk is a hardware prototype that adds local Wi-Fi control to compatible
height-adjustable desks. The built-in web interface shows desk height and status
and lets you move the desk. Target heights, presets, and child lock depend on
the controller. The original handset can still be used with compatible inline setups.

The board is designed for Jiecang RJ12, Jiecang/Jarvis RJ45, and Loctek/FlexiSpot
RJ45 controllers. Check the exact controller and handset, wiring, and voltage
limits before connecting the board.
[Hardware and compatibility](https://derdeno.github.io/PandaDesk/hardware/)

## Set up PandaDesk

1. Install the firmware over USB.
2. Join the **PandaDesk-XXXX** Wi-Fi network and open the sign-in page or visit
   `http://192.168.4.1/`. Select your 2.4 GHz network, enter its password, and
   choose **Connect and save**.
3. Rejoin your local network and open `http://pandadesk.local/`. Select your
   controller profile and height limits under **Settings → Desk settings**,
   save, and restart.

See the [setup guide](https://derdeno.github.io/PandaDesk/setup/) for detailed
instructions and troubleshooting.

## Install and update

| Task | File | How to use it |
| --- | --- | --- |
| Install over USB | `pandadesk-v<version>-full.bin` | Flash at address `0x0`. Flashing the full image clears saved settings. |
| Update from the web interface | `pandadesk-v<version>-ota.bin` | Open **Settings → Firmware update**, select the file, and choose **Upload and install**. Keep the device powered through the restart. |

**Settings → Firmware update** shows the installed version and the latest
published GitHub version. Choose **Check for updates** to refresh the listing.
When a compatible OTA image is available, choose **Update** or **Reinstall**
to review the release notes before confirming. You can also upload an OTA
file manually. Both methods update the application and web interface together
and keep your settings.

The web interface and Wi-Fi setup offer German and English. The browser
language sets the initial choice, with English as fallback.

## Build from source

Install PlatformIO and run the following from the directory containing
`platformio.ini`.

```sh
pio run -e pandadesk-c6
```

Both firmware files are written to `.pio/build/pandadesk-c6/`. To build and
install directly over USB, run `pio run -e pandadesk-c6 -t upload`.

PandaDesk pins [PandaCore 0.15.0](https://components.espressif.com/components/derdeno/pandacore/versions/0.15.0)
from the ESP Component Registry in `src/idf_component.yml`. Build once before
running the host tests so the managed components are installed.

PandaCore owns setup, Wi-Fi recovery, logs, diagnostics, HTTP, OTA, MQTT and
Home Assistant discovery. PandaDesk supplies the desk protocols, board pins,
LED behavior, settings validation, commands, state and entity descriptions.

## Back up and restore settings

Open **Settings → Device settings** on a trusted network. After the first
Wi-Fi connection at boot the USB console prints a one-hour token at 115200 baud.
Enter it to download a JSON file or restore a saved file. Download also saves
a snapshot on the device. Restart after restoring a profile. Backups include
the desk profile and model, height limits and LED brightness. Wi-Fi and MQTT
credentials stay on the device. The token protects backup and restore only.
The existing local API and MQTT access behavior is unchanged.

## Firmware and hardware information

Home Assistant MQTT discovery includes the running firmware version, the PCB serial number
and revision when provisioned, and a link to the device's web interface. The firmware update
entity shows the installed version, compatible GitHub releases and whether an installation
is in progress. Start firmware updates from the web interface.
The package provides GitHub OTA and shared web assets. The **Info** tab shows the PCB hardware version and serial number read from eFuse.
The `GET /api/v1/info` endpoint serves both values as `pcb_revision` and `pcb_serial`.
Unavailable values are empty strings in the API and appear as a dash in the WebUI.

## Integrations

- [Stream Deck](https://derdeno.github.io/PandaDesk/stream-deck/)
- [Home Assistant and MQTT](https://derdeno.github.io/PandaDesk/home-assistant/)
- [Local HTTP API](https://derdeno.github.io/PandaDesk/http-api/)

## Contributing

Compatibility reports and desk profiles are welcome. Include the exact
controller and handset models in your report.
[Contribution guide](https://derdeno.github.io/PandaDesk/firmware/#contributing)

## License

See the [project license](LICENSE.md) for software, firmware, and hardware terms.
