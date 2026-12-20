// OTA base: the "Wi-Fi bootloader" to leave on the board between experiments.
// Keeps the TMC2209 outputs off and waits for a Wi-Fi upload.
// Console commands (USB-serial or Wi-Fi console): "status", "help".

#include <Arduino.h>
#include <OtaSupport.h>
#include <WiFi.h>

constexpr uint8_t EN_PIN = 2;  // TMC2209 ENN, active low

static void printStatus()
{
    Console.printf("uptime %lu s, Wi-Fi %s, IP %s, RSSI %d dBm, free heap %u bytes\r\n",
                   millis() / 1000UL, OtaSupport::ready() ? "up" : "down",
                   WiFi.localIP().toString().c_str(), WiFi.RSSI(), ESP.getFreeHeap());
}

static void handleLine(String line)
{
    line.trim();
    line.toLowerCase();
    if (line.isEmpty()) {
        return;
    }
    if (line == "status") {
        printStatus();
    } else {
        Console.println("commands: status, help");
    }
}

void setup()
{
    pinMode(EN_PIN, OUTPUT);
    digitalWrite(EN_PIN, HIGH);  // driver outputs off

    Serial.begin(115200);
    delay(200);
    Console.println("\nOTA base sketch: motor driver disabled, waiting for uploads");
    OtaSupport::begin();
}

void loop()
{
    static bool announced = false;
    static String line;

    if (OtaSupport::ready() && !announced) {
        Console.println("Ready for Wi-Fi upload");
        announced = true;
    }

    while (Console.available()) {
        const int c = Console.read();
        if (c == '\r' || c == '\n') {
            handleLine(line);
            line = "";
        } else if (c >= 0 && line.length() < 80) {
            line += static_cast<char>(c);
        }
    }
    delay(10);
}
