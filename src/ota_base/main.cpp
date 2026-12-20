// OTA base: the "Wi-Fi bootloader" to leave on the board between experiments.
// Keeps the TMC2209 outputs off and does nothing but wait for a Wi-Fi upload.

#include <Arduino.h>
#include <OtaSupport.h>

constexpr uint8_t EN_PIN = 2;  // TMC2209 ENN, active low

void setup()
{
    pinMode(EN_PIN, OUTPUT);
    digitalWrite(EN_PIN, HIGH);  // driver outputs off

    Serial.begin(115200);
    delay(200);
    Serial.println("\nOTA base sketch: motor driver disabled, waiting for uploads");
    OtaSupport::begin();
}

void loop()
{
    static bool announced = false;
    if (OtaSupport::ready() && !announced) {
        Serial.println("Ready for Wi-Fi upload");
        announced = true;
    }
    delay(100);
}
