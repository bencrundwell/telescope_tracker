#pragma once
// Wi-Fi firmware updates (ArduinoOTA) for every sketch in this project.
//
// Call OtaSupport::begin() in setup(), straight after Serial.begin() and before any
// motor code. It runs in its own FreeRTOS task,
// so sketches do not need to call anything from loop().
//
// Recovery mode: hold MENU (GPIO35) while pressing RST. The board then disables the
// motor driver and does nothing but wait for an OTA upload. Use it if a sketch crashes
// or hangs before its OTA task can start.
//
// Credentials come from secrets.ini (see secrets.ini.example) as build flags.

#include <Arduino.h>

#include "Console.h"  // Console: use instead of Serial (mirrors to Wi-Fi)

namespace OtaSupport {

// Starts Wi-Fi and the OTA listener. Never returns if recovery mode is requested.
void begin();

// True once Wi-Fi is connected and the OTA listener is running.
bool ready();

// Optional: called just before an OTA upload starts (the driver is disabled anyway).
void onUpdateStart(void (*callback)());

}  // namespace OtaSupport
