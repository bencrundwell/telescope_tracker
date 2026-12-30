# Telescope Tracker

RA tracking drive firmware for a LilyGO T-Motor board (ESP32 + TMC2209 + MT6816) driving a
NEMA17. This is a PlatformIO project with one environment per sketch in `src/<name>/`.

**Status (2026-12-30):** built, and the motor turns the EQ2 mount through printed 4:1 gears. **The tracking rate was far off,
probably because Belt ratio was changed to 5: start with [docs/tracking-rate-problem.md](docs/tracking-rate-problem.md).**

| Where | What |
|---|---|
| [docs/phase3-tracking.md](docs/phase3-tracking.md) | The tracker: controls, phone app, console commands, rate working |
| [docs/tracking-rate-problem.md](docs/tracking-rate-problem.md) | **Open problem:** settings, readings, likely fix and a two-minute test |
| [docs/phase1-diagnosis.md](docs/phase1-diagnosis.md), [docs/phase2-bringup.md](docs/phase2-bringup.md) | Earlier bring-up notes |
| [hardware/gears](hardware/gears/README.md) | The gears and motor bracket now on the mount: files, printing and fitting |
| `hardware/case` | Case for the board, including the version with softer buttons |

## Settings on the tracker

These are saved on the board, not in this repo, so uploading from another PC keeps them. **Restore defaults** in the app
sets this gearing in firmware built after 2026-12-30; the 24 December build puts Belt ratio back to 1. On a new board, set the rest
in the app's Settings tab:

| Setting | Should be |
|---|---|
| Worm wheel teeth / worm starts / motor steps | 144 / 1 / 200 |
| Belt ratio | **4** (48-tooth gear ÷ 12-tooth gear). Set on 2026-12-30, after being 5 |
| Direction | Reversed (fits the readings so far, not yet confirmed on the sky) |
| Motor current | 1200 mA when last checked; 700 mA is worth trying |
| High torque | Off (Quiet) |

## Moving to another PC

1. Install Git and [PlatformIO](https://platformio.org/install) (the VS Code extension or the command line).
2. `git clone https://github.com/bencrundwell/telescope_tracker.git`
3. **Copy `secrets.ini` across yourself,** by USB stick or your own network. It isn't in Git. The OTA password must match the
   one already on the board, or Wi-Fi uploads will be refused.
4. Run `pio run -e tracker` to check it builds. The first run downloads the ESP32 tools.
5. With the PC on the same Wi-Fi as the tracker, and tracking paused, run `pio run -e tracker -t upload`. Allow Python
   through Windows Firewall on private networks when asked.

You don't need the serial adapter: the board already takes Wi-Fi uploads. To change the gears you also need Python; the
packages are listed at the top of `hardware/gears/make_gears.py`.

## Setup

1. Copy `secrets.ini.example` to `secrets.ini` (git ignores it) and fill in your Wi-Fi network
   and an OTA password of your choosing.
2. **First flash only:** the board has no USB port, and changing to the OTA partition table
   needs a serial upload through a 3.3 V USB-serial adapter on header P3 (TX↔RX, GND; leave
   VDD unconnected). Hold IO0, tap RST, release IO0, then run:
   `pio run -e ota_base -t upload --upload-port COM3`
   Afterwards, press RST.

## Wi-Fi updates

Every sketch includes `lib/OtaSupport`, so after that first flash:

    pio run -e <sketch> -t upload

This uploads to `ota_host` from `secrets.ini`. The first time, Windows Firewall asks whether
to allow Python: allow it on private networks, because the board connects back to your PC
during the upload.

- **Recovery:** if a sketch hangs or crashes before Wi-Fi starts, hold **`<<`** (GPIO35) while pressing
  **RST**. The board switches the motor driver off and only waits for an upload.
- **No home Wi-Fi:** if the board can't join `wifi_ssid` within 20 s of power-on, it makes its
  own hotspot (`hotspot_ssid` / `hotspot_password`) at 192.168.4.1 and takes uploads there.
- **Phone app:** the `tracker` sketch serves Gemma's phone app on port 80. See
  [docs/phase3-tracking.md](docs/phase3-tracking.md#phone-app).
- **`ota_base`** is the idle "bootloader" sketch: driver off, waiting for uploads.
