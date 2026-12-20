#include "OtaSupport.h"

#include <ArduinoOTA.h>
#include <ESPmDNS.h>
#include <WiFi.h>

#if !defined(WIFI_SSID) || !defined(WIFI_PASSWORD) || !defined(OTA_PASSWORD) || !defined(OTA_HOSTNAME) || \
    !defined(HOTSPOT_SSID) || !defined(HOTSPOT_PASSWORD)
#error "Wi-Fi/OTA settings missing: copy secrets.ini.example to secrets.ini and fill it in"
#endif

namespace {

constexpr uint8_t kDriverEnPin = 2;    // TMC2209 ENN, active low: HIGH = outputs off
constexpr uint8_t kMenuButtonPin = 35;  // the "<<" button: input-only, external pull-up, low when pressed

// If home Wi-Fi isn't found this long after boot, make our own hotspot instead (dark sites).
constexpr uint32_t kHotspotAfterMs = 20000;

volatile bool g_ready = false;
volatile bool g_hotspot = false;
void (*g_userStart)() = nullptr;

void disableDriver()
{
    pinMode(kDriverEnPin, OUTPUT);
    digitalWrite(kDriverEnPin, HIGH);
}

void configureOta()
{
    ArduinoOTA.setHostname(OTA_HOSTNAME);
    ArduinoOTA.setPassword(OTA_PASSWORD);
    ArduinoOTA.setMdnsEnabled(true);

    ArduinoOTA.onStart([]() {
        // Step generation stalls while flashing, so take the motor offline first.
        disableDriver();
        if (g_userStart) {
            g_userStart();
        }
        Console.println("[OTA] update starting, driver disabled");
    });
    ArduinoOTA.onEnd([]() { Console.println("\n[OTA] update complete, rebooting"); });
    ArduinoOTA.onProgress([](unsigned int done, unsigned int total) {
        static unsigned int lastPct = 101;
        const unsigned int pct = total ? (done * 100U) / total : 0;
        if (pct != lastPct && pct % 10 == 0) {
            Console.printf("[OTA] %u%%\n", pct);
            lastPct = pct;
        }
    });
    ArduinoOTA.onError([](ota_error_t error) { Console.printf("[OTA] error %u\n", error); });
}

// Switches from home Wi-Fi to our own access point. Stays there until the next reboot:
// retrying home Wi-Fi in the background would make the hotspot hop channels and drop phones.
void startHotspot()
{
    WiFi.setAutoReconnect(false);
    WiFi.disconnect(true);
    WiFi.mode(WIFI_AP);
    WiFi.softAP(HOTSPOT_SSID, HOTSPOT_PASSWORD);
    g_hotspot = true;
    Console.printf("[OTA] home Wi-Fi not found: hotspot \"%s\" started at %s\n", HOTSPOT_SSID,
                   WiFi.softAPIP().toString().c_str());
}

// Connects (and reconnects) to Wi-Fi and services OTA requests.
void otaTask(void *)
{
    bool otaStarted = false;
    bool everConnected = false;
    const uint32_t startMs = millis();
    for (;;) {
        if (WiFi.status() == WL_CONNECTED) {
            everConnected = true;
        } else if (!everConnected && !g_hotspot && millis() - startMs > kHotspotAfterMs) {
            startHotspot();
        }
        if (g_hotspot || WiFi.status() == WL_CONNECTED) {
            if (!otaStarted) {
                ArduinoOTA.begin();
                Console.beginServer();
                otaStarted = true;
                Console.printf("[OTA] ready: %s.local / %s (console on port %u)\n", OTA_HOSTNAME,
                              OtaSupport::ipAddress().c_str(), NetConsole::kPort);
            }
            g_ready = true;
            ArduinoOTA.handle();
            Console.service();
            vTaskDelay(pdMS_TO_TICKS(10));
        } else {
            g_ready = false;
            vTaskDelay(pdMS_TO_TICKS(500));  // auto-reconnect is on; just wait
        }
    }
}

void startWifi()
{
    WiFi.mode(WIFI_STA);
    WiFi.setSleep(false);  // modem sleep caused multi-second console/OTA stalls; board is mains powered
    WiFi.setHostname(OTA_HOSTNAME);
    WiFi.setAutoReconnect(true);
    WiFi.begin(WIFI_SSID, WIFI_PASSWORD);
    Console.printf("[OTA] connecting to Wi-Fi \"%s\"\n", WIFI_SSID);
}

}  // namespace

namespace OtaSupport {

void onUpdateStart(void (*callback)()) { g_userStart = callback; }

bool ready() { return g_ready; }

bool hotspotActive() { return g_hotspot; }

String ipAddress()
{
    if (g_hotspot) {
        return WiFi.softAPIP().toString();
    }
    return WiFi.status() == WL_CONNECTED ? WiFi.localIP().toString() : String();
}

void begin()
{
    configureOta();
    startWifi();

    pinMode(kMenuButtonPin, INPUT);
    if (digitalRead(kMenuButtonPin) == LOW) {
        disableDriver();
        Console.println("[OTA] RECOVERY MODE (MENU held at boot): driver off, waiting for upload");
        otaTask(nullptr);  // never returns
    }

    xTaskCreatePinnedToCore(otaTask, "ota", 4096, nullptr, 1, nullptr, 0);
}

}  // namespace OtaSupport
