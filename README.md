# PandaDesk

PandaDesk is a hardware prototype that adds local Wi-Fi control to compatible
height-adjustable desks. The built-in web interface shows desk height and status
and lets you move the desk. Target heights, presets, and child lock depend on
the controller. The original handset can still be used with compatible inline setups.

The board is designed for Jiecang RJ12, Jiecang/Jarvis RJ45, and Loctek/FlexiSpot
RJ45 controllers. Check the exact controller and handset, wiring, and voltage
limits before connecting the board.
[Hardware and compatibility](https://github.com/derDeno/PandaDesk/wiki/Hardware-and-compatibility)

## Set up PandaDesk

1. Install the firmware over USB.
2. Join the **PandaDesk-XXXX** Wi-Fi network and open the sign-in page or visit
   `http://192.168.4.1/`. Select your 2.4 GHz network, enter its password, and
   choose **Connect and save**.
3. Rejoin your local network and open `http://pandadesk.local/`. Select your
   controller profile and height limits under **Settings → Desk settings**,
   save, and restart.

See the [setup guide](https://github.com/derDeno/PandaDesk/wiki/Setup) for detailed
instructions and troubleshooting.

## Install and update

| Task | File | How to use it |
| --- | --- | --- |
| Install over USB | `pandadesk-v<version>-full.bin` | Flash at address `0x0`. Flashing the full image clears saved settings. |
| Update from the web interface | `pandadesk-v<version>-ota.bin` | Open **Settings → Firmware update**, select the file, and choose **Upload and install**. Keep the device powered through the restart. |

The browser update installs the application and web interface together and
keeps your settings.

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

The firmware pins `derdeno/pandacore` to `0.12.0` from the ESP Component Registry in `src/idf_component.yml`.

Home Assistant MQTT discovery includes the running firmware version, the PCB serial number
and revision when provisioned, and a link to the device's web interface. The firmware update
entity shows the installed version, compatible GitHub releases and whether an installation
is in progress. Start firmware updates from the web interface.
The package provides GitHub OTA and shared web assets. The **Info** tab shows the PCB hardware version and serial number read from eFuse.
The `GET /api/v1/info` endpoint serves both values as `pcb_revision` and `pcb_serial`.
Unavailable values are empty strings in the API and appear as a dash in the WebUI.

## Integrations

- [Stream Deck](https://github.com/derDeno/PandaDesk/wiki/Stream-Deck-plugin)
- [Home Assistant and MQTT](https://github.com/derDeno/PandaDesk/wiki/Home-Assistant-and-MQTT)
- [Local HTTP API](https://github.com/derDeno/PandaDesk/wiki/HTTP-API)

## Contributing

Compatibility reports and desk profiles are welcome. Include the exact
controller and handset models in your report.
[Contribution guide](https://github.com/derDeno/PandaDesk/wiki/Firmware-architecture#contributing)

## License

See the [project license](LICENSE.md) for software, firmware, and hardware terms.
