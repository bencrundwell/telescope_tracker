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

// Button diagnostics: sample the three button inputs (active low, external pull-ups)
// every 1 ms for 2 s; report how often and how long each read LOW.
static void samplePins()
{
    const uint8_t pins[] = {36, 34, 35};
    const char *names[] = {"NEXT/top (36)", "ENTER/middle (34)", "MENU/bottom (35)"};
    uint32_t lows[3] = {0}, runs[3] = {0}, longest[3] = {0}, cur[3] = {0};
    for (int i = 0; i < 3; i++) pinMode(pins[i], INPUT);
    for (int n = 0; n < 2000; n++) {
        for (int i = 0; i < 3; i++) {
            if (digitalRead(pins[i]) == LOW) {
                lows[i]++;
                if (cur[i]++ == 0) runs[i]++;
                if (cur[i] > longest[i]) longest[i] = cur[i];
            } else {
                cur[i] = 0;
            }
        }
        delay(1);
    }
    for (int i = 0; i < 3; i++) {
        Console.printf("%-18s LOW %4lu/2000 samples, %3lu low runs, longest %4lu ms\r\n", names[i],
                       static_cast<unsigned long>(lows[i]), static_cast<unsigned long>(runs[i]),
                       static_cast<unsigned long>(longest[i]));
    }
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
    } else if (line == "pins") {
        samplePins();
    } else {
        Console.println("commands: status, pins, help");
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
