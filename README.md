# Telescope Tracker

RA tracking drive firmware for a LilyGO T-Motor board (ESP32 + TMC2209 + MT6816) driving a
NEMA17. This is a PlatformIO project with one environment per sketch in `src/<name>/`. See
`docs/` for bring-up notes.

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
