// Phase 2 bring-up: TMC2209 configured over UART, slow controlled motion, encoder check.
//
// Driver: stealthChop, 1/16 microsteps (changeable when stopped), current fixed in code.
// Motion: AccelStepper runSpeed() in loop() on core 1 with a software ramp.
// UI: console commands, encoder, OLED and driver status on a core-0 task.
//
// Type "help" on the console (pio device monitor -e bringup).
// The driver starts DISABLED. Type "on" to energise it.

#include <Arduino.h>
#include <AccelStepper.h>
#include <OtaSupport.h>
#include <SPI.h>
#include <TMCStepper.h>
#include <U8g2lib.h>

// ---------------------------------------------------------------------------------------
// Hardware (LilyGO T-Motor, verified against the schematic where noted in docs/)
constexpr uint8_t EN_PIN = 2;  // ENN, active low
constexpr uint8_t DIR_PIN = 18;
constexpr uint8_t STEP_PIN = 23;
constexpr uint8_t CLK_PIN = 19;     // low = internal clock
constexpr uint8_t SPREAD_PIN = 4;   // XORs GCONF.en_spreadCycle; held LOW so the register decides
constexpr uint8_t TMC_RX = 26;
constexpr uint8_t TMC_TX = 27;
constexpr uint8_t TMC_ADDRESS = 0b11;  // SW1 both off (confirmed by tmc2209_test)
constexpr uint8_t MT_CS = 15, MT_SCK = 14, MT_MISO = 12, MT_MOSI = 13;
constexpr uint8_t OLED_SCL = 21, OLED_SDA = 22;

// ---------------------------------------------------------------------------------------
// Settings. CHANGE ONLY AFTER CHECKING THE MOTOR CAN TAKE IT (see docs/phase2-bringup.md).
// Sense resistor: LilyGO code uses 0.11; schematic shows 0.12. Using 0.11 when the board has
// 0.12 gives ~7% LESS current than requested, so 0.11 is the conservative choice.
constexpr float R_SENSE = 0.11f;
constexpr uint16_t RUN_CURRENT_MA = 600;  // RMS. Agreed starting value, motor rating unknown.
constexpr float HOLD_FRACTION = 0.5f;     // standstill current = 50% of run current

constexpr float MOTOR_FULL_STEPS = 200.0f;  // ASSUMED 1.8 deg motor; check with "rev" test
constexpr float MAX_RPM = 60.0f;            // bring-up limit
constexpr float RAMP_RPM_PER_S = 20.0f;     // speed ramp
constexpr float MAX_STEP_RATE = 20000.0f;   // runSpeed() polling limit, steps/s

// ---------------------------------------------------------------------------------------
HardwareSerial TmcSerial(1);
TMC2209Stepper driver(&TmcSerial, R_SENSE, TMC_ADDRESS);
AccelStepper stepper(AccelStepper::DRIVER, STEP_PIN, DIR_PIN);
U8G2_SSD1306_64X32_1F_F_HW_I2C oled(U8G2_R0, U8X8_PIN_NONE, OLED_SCL, OLED_SDA);
SPIClass encoderSpi(HSPI);

// Shared between the UI task (core 0) and loop() (core 1)
volatile float g_targetRpm = 0.0f;
volatile float g_currentRpm = 0.0f;
volatile bool g_enabled = false;
volatile bool g_driverOk = false;
volatile long g_stepPosition = 0;  // copy of stepper.currentPosition() for the UI
volatile bool g_zeroRequest = false;
volatile uint16_t g_microsteps = 16;

// Encoder state (UI task only)
int32_t g_encTurns = 0;
uint16_t g_encLast = 0;
bool g_encNoMagnet = false;
double g_encZeroDeg = 0.0;
long g_stepZero = 0;
int g_encSign = 1;  // set with "invert" if encoder counts the opposite way to the steps

// ---------------------------------------------------------------------------------------
// MT6816: 14-bit angle in registers 0x03 (bits 13..6) and 0x04 (bits 5..0, then
// bit 1 = no-magnet warning, bit 0 = parity). Same transfer as LilyGO's example.
uint16_t readEncoderRaw(bool &noMagnet)
{
    uint16_t hi, lo;
    encoderSpi.beginTransaction(SPISettings(1000000, MSBFIRST, SPI_MODE3));
    digitalWrite(MT_CS, LOW);
    hi = encoderSpi.transfer16(0x8300) & 0xFF;
    digitalWrite(MT_CS, HIGH);
    digitalWrite(MT_CS, LOW);
    lo = encoderSpi.transfer16(0x8400) & 0xFF;
    digitalWrite(MT_CS, HIGH);
    encoderSpi.endTransaction();
    noMagnet = (lo >> 1) & 0x01;
    return static_cast<uint16_t>((hi << 6) | (lo >> 2));
}

// Accumulates whole turns so the angle is continuous. Needs < half a turn between calls.
void updateEncoder()
{
    bool noMag = false;
    const uint16_t raw = readEncoderRaw(noMag);
    g_encNoMagnet = noMag;
    const int32_t delta = static_cast<int32_t>(raw) - static_cast<int32_t>(g_encLast);
    if (delta > 8192) {
        g_encTurns--;
    } else if (delta < -8192) {
        g_encTurns++;
    }
    g_encLast = raw;
}

double encoderDegrees() { return (g_encTurns * 16384.0 + g_encLast) * 360.0 / 16384.0; }

double stepsPerDegree() { return MOTOR_FULL_STEPS * g_microsteps / 360.0; }

// Motion since "zero", in degrees at the motor shaft
double commandedDeg() { return (g_stepPosition - g_stepZero) / stepsPerDegree(); }
double measuredDeg() { return g_encSign * (encoderDegrees() - g_encZeroDeg); }

float maxRpmForMicrosteps()
{
    const float limitFromRate = MAX_STEP_RATE * 60.0f / (MOTOR_FULL_STEPS * g_microsteps);
    return min(MAX_RPM, limitFromRate);
}

// ---------------------------------------------------------------------------------------
bool configureDriver()
{
    driver.begin();
    const uint8_t version = driver.version();
    if (version != 0x21) {
        Console.printf("TMC2209 not responding (VERSION=0x%X). Driver left disabled.\r\n", version);
        return false;
    }
    driver.pdn_disable(true);        // PDN_UART is the UART, not power-down
    driver.I_scale_analog(false);    // internal reference: current independent of the VREF pot
    driver.mstep_reg_select(true);   // microsteps from register, not MS1/MS2 pins
    driver.microsteps(g_microsteps);
    driver.toff(4);
    driver.blank_time(24);
    driver.rms_current(RUN_CURRENT_MA, HOLD_FRACTION);
    driver.en_spreadCycle(false);    // stealthChop (SPREAD pin held low)
    driver.pwm_autoscale(true);
    driver.pwm_autograd(true);
    driver.TPOWERDOWN(20);           // ~0.3 s at standstill before dropping to hold current
    driver.GSTAT(0b111);             // clear reset/fault flags
    return true;
}

void printDriverStatus()
{
    const uint32_t ds = driver.DRV_STATUS();
    Console.printf("driver: %s, %s, %u microsteps, run %u mA RMS (requested %u), hold %u%%, "
                   "cs_actual %u, vsense %u\r\n",
                   g_enabled ? "ENABLED" : "disabled",
                   driver.en_spreadCycle() ? "spreadCycle" : "stealthChop", driver.microsteps(),
                   driver.rms_current(), RUN_CURRENT_MA, static_cast<unsigned>(HOLD_FRACTION * 100),
                   driver.cs_actual(), driver.vsense());
    Console.printf("flags: DRV_STATUS 0x%08lX%s%s%s%s%s%s%s\r\n", static_cast<unsigned long>(ds),
                   driver.ot() ? " OVERTEMP" : "", driver.otpw() ? " overtemp-warning" : "",
                   (driver.s2ga() || driver.s2gb()) ? " SHORT-TO-GND" : "",
                   (driver.s2vsa() || driver.s2vsb()) ? " SHORT-TO-SUPPLY" : "",
                   driver.ola() ? " open-load-A" : "", driver.olb() ? " open-load-B" : "",
                   driver.stst() ? " standstill" : "");
}

void printStatus()
{
    Console.printf("speed %.2f rpm (target %.2f), commanded %.2f deg, encoder %.2f deg, "
                   "difference %.2f deg%s\r\n",
                   g_currentRpm, g_targetRpm, commandedDeg(), measuredDeg(),
                   measuredDeg() - commandedDeg(), g_encNoMagnet ? ", ENCODER: NO MAGNET" : "");
}

void setEnabled(bool on)
{
    if (on && !g_driverOk) {
        Console.println("driver not configured (UART failed); not enabling");
        return;
    }
    if (!on) {
        g_targetRpm = 0.0f;
        g_currentRpm = 0.0f;
    }
    g_enabled = on;
    digitalWrite(EN_PIN, on ? LOW : HIGH);
    Console.println(on ? "driver ENABLED (holding)" : "driver disabled");
}

// ---------------------------------------------------------------------------------------
void printHelp()
{
    Console.println(
        "commands:\r\n"
        "  on | off          enable / disable the driver (off also stops)\r\n"
        "  s <rpm>           target speed at the motor shaft, negative = reverse "
        "(ramped)\r\n"
        "  r                 reverse the current direction\r\n"
        "  stop              ramp to 0\r\n"
        "  zero              zero commanded and encoder angles\r\n"
        "  invert            flip encoder sign if it counts the opposite way\r\n"
        "  m <n>             microsteps 8/16/32/64/128/256 (only when stopped)\r\n"
        "  mode stealth|spread   chopper mode (only when stopped)\r\n"
        "  status | driver   motion / driver status\r\n"
        "  watch             toggle status line every second");
}

bool stopped() { return g_currentRpm == 0.0f && g_targetRpm == 0.0f; }

bool g_watch = false;

void handleCommand(String line)
{
    line.trim();
    line.toLowerCase();
    if (line.isEmpty()) {
        return;
    }
    const int space = line.indexOf(' ');
    const String cmd = space < 0 ? line : line.substring(0, space);
    const String arg = space < 0 ? String() : line.substring(space + 1);

    if (cmd == "help" || cmd == "?") {
        printHelp();
    } else if (cmd == "on") {
        setEnabled(true);
    } else if (cmd == "off") {
        setEnabled(false);
    } else if (cmd == "s") {
        if (!g_enabled) {
            Console.println("driver is off: type \"on\" first");
            return;
        }
        float rpm = arg.toFloat();
        const float lim = maxRpmForMicrosteps();
        if (fabsf(rpm) > lim) {
            rpm = copysignf(lim, rpm);
            Console.printf("limited to %.1f rpm\r\n", lim);
        }
        g_targetRpm = rpm;
        Console.printf("target %.2f rpm\r\n", rpm);
    } else if (cmd == "r") {
        g_targetRpm = -g_targetRpm;
        Console.printf("target %.2f rpm\r\n", g_targetRpm);
    } else if (cmd == "stop") {
        g_targetRpm = 0.0f;
        Console.println("stopping");
    } else if (cmd == "zero") {
        g_zeroRequest = true;
        Console.println("zeroed");
    } else if (cmd == "invert") {
        g_encSign = -g_encSign;
        g_zeroRequest = true;
        Console.printf("encoder sign %+d, zeroed\r\n", g_encSign);
    } else if (cmd == "m") {
        const int ms = arg.toInt();
        if (!stopped()) {
            Console.println("stop first");
        } else if (ms != 8 && ms != 16 && ms != 32 && ms != 64 && ms != 128 && ms != 256) {
            Console.println("microsteps must be 8, 16, 32, 64, 128 or 256");
        } else {
            g_microsteps = ms;
            driver.microsteps(ms);
            g_zeroRequest = true;
            Console.printf("microsteps %u (max %.1f rpm), zeroed\r\n", driver.microsteps(),
                           maxRpmForMicrosteps());
        }
    } else if (cmd == "mode") {
        if (!stopped()) {
            Console.println("stop first");
        } else if (arg == "stealth" || arg == "spread") {
            driver.en_spreadCycle(arg == "spread");
            Console.printf("chopper %s\r\n", driver.en_spreadCycle() ? "spreadCycle" : "stealthChop");
        } else {
            Console.println("mode stealth | mode spread");
        }
    } else if (cmd == "status") {
        printStatus();
    } else if (cmd == "driver") {
        printDriverStatus();
    } else if (cmd == "watch") {
        g_watch = !g_watch;
    } else {
        Console.println("unknown command; type help");
    }
}

void drawOled()
{
    char buf[16];
    oled.clearBuffer();
    snprintf(buf, sizeof buf, "%s %+.1f", g_enabled ? "ON" : "off", g_currentRpm);
    oled.drawStr(0, 7, buf);
    snprintf(buf, sizeof buf, "E%8.1f", measuredDeg());
    oled.drawStr(0, 15, buf);
    snprintf(buf, sizeof buf, "C%8.1f", commandedDeg());
    oled.drawStr(0, 23, buf);
    snprintf(buf, sizeof buf, g_encNoMagnet ? "NO MAGNET" : "d%+7.2f", measuredDeg() - commandedDeg());
    oled.drawStr(0, 31, buf);
    oled.sendBuffer();
}

void uiTask(void *)
{
    String line;
    uint32_t lastOled = 0, lastWatch = 0, lastFaultCheck = 0;
    bool faultReported = false;

    for (;;) {
        updateEncoder();

        if (g_zeroRequest) {
            g_stepZero = g_stepPosition;
            g_encZeroDeg = encoderDegrees();
            g_zeroRequest = false;
        }

        while (Console.available()) {
            const int c = Console.read();
            if (c == '\r' || c == '\n') {
                handleCommand(line);
                line = "";
            } else if (c >= 0 && line.length() < 60) {
                line += static_cast<char>(c);
            }
        }

        const uint32_t now = millis();
        if (now - lastOled >= 200) {
            drawOled();
            lastOled = now;
        }
        if (g_watch && now - lastWatch >= 1000) {
            printStatus();
            lastWatch = now;
        }
        // Stop and disable on driver faults
        if (g_driverOk && now - lastFaultCheck >= 500) {
            lastFaultCheck = now;
            const bool fault = driver.ot() || driver.s2ga() || driver.s2gb() || driver.s2vsa() ||
                               driver.s2vsb();
            if (fault && !faultReported) {
                setEnabled(false);
                Console.println("DRIVER FAULT: disabled. Details:");
                printDriverStatus();
            }
            faultReported = fault;
        }
        vTaskDelay(pdMS_TO_TICKS(5));
    }
}

// ---------------------------------------------------------------------------------------
void setup()
{
    pinMode(EN_PIN, OUTPUT);
    digitalWrite(EN_PIN, HIGH);  // off until "on"
    pinMode(CLK_PIN, OUTPUT);
    digitalWrite(CLK_PIN, LOW);
    pinMode(SPREAD_PIN, OUTPUT);
    digitalWrite(SPREAD_PIN, LOW);

    Serial.begin(115200);
    delay(200);
    Console.println("\nPhase 2 bring-up");
    OtaSupport::begin();
    OtaSupport::onUpdateStart([]() { g_enabled = false; });

    TmcSerial.begin(115200, SERIAL_8N1, TMC_RX, TMC_TX);
    delay(50);
    g_driverOk = configureDriver();

    pinMode(MT_CS, OUTPUT);
    digitalWrite(MT_CS, HIGH);
    encoderSpi.begin(MT_SCK, MT_MISO, MT_MOSI, -1);
    updateEncoder();
    g_encTurns = 0;
    g_encZeroDeg = encoderDegrees();

    oled.begin();
    oled.setFont(u8g2_font_5x8_tf);
    oled.setContrast(0x20);

    stepper.setMaxSpeed(MAX_STEP_RATE);
    stepper.setSpeed(0);

    if (g_driverOk) {
        printDriverStatus();
    }
    Console.println("driver is OFF. Type \"help\", then \"on\" and e.g. \"s 5\".");

    xTaskCreatePinnedToCore(uiTask, "ui", 8192, nullptr, 1, nullptr, 0);
}

// Core 1: step generation only. Ramps the speed every millisecond.
void loop()
{
    static uint32_t lastRamp = micros();
    const uint32_t now = micros();
    if (now - lastRamp >= 1000) {
        const float dt = (now - lastRamp) * 1e-6f;
        lastRamp = now;
        float cur = g_currentRpm;
        const float target = g_enabled ? g_targetRpm : 0.0f;
        const float step = RAMP_RPM_PER_S * dt;
        if (cur < target) {
            cur = min(cur + step, target);
        } else if (cur > target) {
            cur = max(cur - step, target);
        }
        g_currentRpm = cur;
        stepper.setSpeed(cur * MOTOR_FULL_STEPS * g_microsteps / 60.0f);
        g_stepPosition = stepper.currentPosition();
    }
    if (g_enabled) {
        stepper.runSpeed();
    }
}
