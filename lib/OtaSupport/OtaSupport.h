#pragma once
// Wi-Fi firmware updates (ArduinoOTA) for every sketch in this project.
//
// Call OtaSupport::begin() in setup(), straight after Serial.begin() and before any
// motor code. It runs in its own FreeRTOS task,
// so sketches do not need to call anything from loop().
//
// Recovery mode: hold the "<<" button (GPIO35) while pressing RST. The board then disables the
// motor driver and does nothing but wait for an OTA upload. Use it if a sketch crashes
// or hangs before its OTA task can start.
//
// If home Wi-Fi isn't found within 20 s of boot, the board starts its own hotspot instead,
// so phones and uploads still work away from home. It stays a hotspot until the next reboot.
//
// Credentials come from secrets.ini (see secrets.ini.example) as build flags.

#include <Arduino.h>

#include "Console.h"  // Console: use instead of Serial (mirrors to Wi-Fi)

namespace OtaSupport {

// Starts Wi-Fi and the OTA listener. Never returns if recovery mode is requested.
void begin();

// True once Wi-Fi is connected (or the hotspot is up) and the OTA listener is running.
bool ready();

// True if home Wi-Fi wasn't found within 20 s of boot and the board made its own hotspot
// (HOTSPOT_SSID / HOTSPOT_PASSWORD from secrets.ini, address 192.168.4.1).
bool hotspotActive();

// The board's address on whichever network it is using, or "" if none yet.
String ipAddress();

// Optional: called just before an OTA upload starts (the driver is disabled anyway).
void onUpdateStart(void (*callback)());

}  // namespace OtaSupport
