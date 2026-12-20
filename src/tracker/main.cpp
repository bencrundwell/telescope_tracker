// Gemma's Telescope Tracker. Phase 3: sidereal RA tracking.
//
// Stepping: hardware timer ISR at 40 kHz with a 32-bit phase accumulator. The TMC2209 steps on
// both STEP edges (dedge), so every accumulator overflow toggles STEP once = one microstep.
// The rate comes from the timer clock (40 MHz crystal), not from loop timing, so it doesn't
// drift with Wi-Fi, console or display activity. See docs/phase3-tracking.md.
//
// Buttons: ENTER click = start/stop tracking.
//          NEXT hold = slew + at xN sidereal, MENU hold = slew - at xN.
//          NEXT click = cycle N (2, 8, 32, 128). MENU click = switch OLED page.
// (Holding MENU while pressing RST is still the OTA recovery mode.)
// Console: "help".

#include <Arduino.h>
#include <OneButton.h>
#include <OtaSupport.h>
#include <SPI.h>
#include <TMCStepper.h>
#include <U8g2lib.h>
#include <Wire.h>

#include "gui.h"
#include <esp_intr_alloc.h>
#include <soc/gpio_struct.h>

// ---------------------------------------------------------------------------------------
// Mount gearing: from the user, NOT verified on the mount. Check before trusting the rate.
constexpr double WORM_TEETH = 100.0;  // EQ2 RA worm wheel (forum figure, not a spec sheet)
constexpr double WORM_STARTS = 1.0;   // check the worm has a single thread
constexpr double BELT_RATIO = 1.0;    // direct drive. 20T->60T GT2 belt would be 3.0
constexpr double MOTOR_FULL_STEPS = 200.0;  // confirmed by the Phase 2 encoder check
constexpr uint16_t MICROSTEPS = 256;
constexpr double SIDEREAL_DAY_S = 86164.09;

// Driver current: unchanged from Phase 2 (agreed 600 mA RMS requested, 581 mA read back).
constexpr float R_SENSE = 0.11f;
constexpr uint16_t RUN_CURRENT_MA = 600;
constexpr float HOLD_FRACTION = 0.5f;

// Stepping engine
constexpr uint32_t TICK_HZ = 40000;      // ISR rate; also the maximum step rate (dedge)
constexpr float MAX_MULTIPLIER = 128.0f;  // x128 sidereal = 7.6 kHz at 256 microsteps
constexpr float RAMP_X_PER_S = 256.0f;    // slew ramp, sidereal multiples per second
const float SLEW_STEPS[] = {2, 8, 32, 128};

// ---------------------------------------------------------------------------------------
// Pins (T-Motor)
constexpr uint8_t EN_PIN = 2, DIR_PIN = 18, STEP_PIN = 23, CLK_PIN = 19, SPREAD_PIN = 4;
constexpr uint8_t TMC_RX = 26, TMC_TX = 27, TMC_ADDRESS = 0b11;
constexpr uint8_t MT_CS = 15, MT_SCK = 14, MT_MISO = 12, MT_MOSI = 13;
constexpr uint8_t OLED_SCL = 21, OLED_SDA = 22;
constexpr uint8_t BTN_NEXT = 36, BTN_ENTER = 34, BTN_MENU = 35;

HardwareSerial TmcSerial(1);
TMC2209Stepper driver(&TmcSerial, R_SENSE, TMC_ADDRESS);
U8G2_SSD1306_64X32_1F_F_HW_I2C oled(U8G2_R0, U8X8_PIN_NONE, OLED_SCL, OLED_SDA);
SPIClass encoderSpi(HSPI);
// Input-only pins with external 100k pull-ups: active low, no internal pull-up.
OneButton btnNext(BTN_NEXT, true, false);
OneButton btnEnter(BTN_ENTER, true, false);
OneButton btnMenu(BTN_MENU, true, false);
hw_timer_t *stepTimer = nullptr;

// ---------------------------------------------------------------------------------------
// Stepping engine (ISR). Written by the UI task, read by the ISR.
volatile uint32_t g_phaseInc = 0;  // added every tick; overflow = one microstep
volatile bool g_reverse = false;   // electrical direction for the current rate
volatile int32_t g_microstepCount = 0;  // signed position, in microsteps
volatile bool g_running = false;
uint32_t g_phase = 0;
bool g_stepLevel = false;
bool g_dirLevel = false;

void IRAM_ATTR onTick()
{
    if (!g_running) {
        return;
    }
    const uint32_t before = g_phase;
    g_phase += g_phaseInc;
    if (g_phase < before) {  // overflow: one microstep due
        // Forward (counting up) = DIR HIGH, the same convention as AccelStepper in Phase 2,
        // where the encoder was confirmed to count the same way as the steps.
        const bool rev = g_reverse;
        const bool level = !rev;
        if (level != g_dirLevel) {
            g_dirLevel = level;
            if (level) {
                GPIO.out_w1ts = 1UL << DIR_PIN;
            } else {
                GPIO.out_w1tc = 1UL << DIR_PIN;
            }
            return;  // change DIR this tick, step on the next (25 us later)
        }
        g_stepLevel = !g_stepLevel;  // dedge: either edge is a step
        if (g_stepLevel) {
            GPIO.out_w1ts = 1UL << STEP_PIN;
        } else {
            GPIO.out_w1tc = 1UL << STEP_PIN;
        }
        g_microstepCount += rev ? -1 : 1;
    }
}

// ---------------------------------------------------------------------------------------
// Rate state (UI task only)
const double kStepsPerRaRev = MOTOR_FULL_STEPS * MICROSTEPS * WORM_TEETH / WORM_STARTS * BELT_RATIO;
const double kSiderealHz = kStepsPerRaRev / SIDEREAL_DAY_S;
double g_trimPpm = 0.0;     // rate trim for calibration ("trim" command)
int g_trackSign = 1;        // tracking direction ("dir" command): depends on hemisphere/mounting
bool g_tracking = false;
float g_slewTarget = 0.0f;  // signed slew, sidereal multiples, added to tracking
float g_slewNow = 0.0f;     // ramped value
uint8_t g_slewIndex = 1;    // index into SLEW_STEPS
bool g_driverOk = false;
bool g_enabled = false;
uint32_t g_trackStartMs = 0;
uint32_t g_trackedMs = 0;   // accumulated tracking time

double totalMultiplier() { return (g_tracking ? 1.0 : 0.0) + g_slewNow; }

void applyRate()
{
    const double hz = g_trackSign * totalMultiplier() * kSiderealHz * (1.0 + g_trimPpm * 1e-6);
    const double inc = fabs(hz) / TICK_HZ * 4294967296.0;
    g_reverse = hz < 0;
    g_phaseInc = inc >= 4294967295.0 ? 0xFFFFFFFFu : static_cast<uint32_t>(inc + 0.5);
}

void setEnabled(bool on)
{
    if (on && !g_driverOk) {
        Console.println("driver not configured (UART failed); not enabling");
        return;
    }
    g_enabled = on;
    digitalWrite(EN_PIN, on ? LOW : HIGH);
    g_running = on;
    if (!on) {
        if (g_tracking) {
            g_trackedMs += millis() - g_trackStartMs;
        }
        g_tracking = false;
        g_slewTarget = g_slewNow = 0.0f;
        applyRate();
    }
}

void setTracking(bool on)
{
    if (on == g_tracking) {
        return;
    }
    if (on && !g_enabled) {
        setEnabled(true);
        if (!g_enabled) {
            return;
        }
    }
    g_tracking = on;
    if (on) {
        g_trackStartMs = millis();
    } else {
        g_trackedMs += millis() - g_trackStartMs;
    }
    applyRate();
    Console.println(on ? "tracking ON" : "tracking OFF");
}

uint32_t trackedSeconds()
{
    return (g_trackedMs + (g_tracking ? millis() - g_trackStartMs : 0)) / 1000;
}

// ---------------------------------------------------------------------------------------
// Encoder (motor shaft): only a check for missed steps; tracking is open loop.
int32_t g_encTurns = 0;
uint16_t g_encLast = 0;
bool g_encNoMagnet = false;
double g_encZeroDeg = 0.0;
int32_t g_stepZero = 0;
int g_encSign = 1;  // Phase 2 found encoder and steps agree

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

double encoderDeg() { return (g_encTurns * 16384.0 + g_encLast) * 360.0 / 16384.0; }
double commandedMotorDeg() { return (g_microstepCount - g_stepZero) * 360.0 / (MOTOR_FULL_STEPS * MICROSTEPS); }
double measuredMotorDeg() { return g_encSign * (encoderDeg() - g_encZeroDeg); }
// Motor-shaft error expressed at the RA axis, arcseconds
double raErrorArcsec()
{
    return (measuredMotorDeg() - commandedMotorDeg()) * 3600.0 / (WORM_TEETH / WORM_STARTS * BELT_RATIO);
}
void zeroEncoder()
{
    g_stepZero = g_microstepCount;
    g_encZeroDeg = encoderDeg();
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
    driver.pdn_disable(true);
    driver.I_scale_analog(false);
    driver.mstep_reg_select(true);
    driver.microsteps(MICROSTEPS);
    driver.intpol(true);
    driver.dedge(true);  // step on both STEP edges
    driver.toff(4);
    driver.blank_time(24);
    driver.rms_current(RUN_CURRENT_MA, HOLD_FRACTION);
    driver.en_spreadCycle(false);  // stealthChop
    driver.pwm_autoscale(true);
    driver.pwm_autograd(true);
    driver.TPOWERDOWN(20);
    driver.GSTAT(0b111);
    return true;
}

bool driverFault()
{
    return driver.ot() || driver.s2ga() || driver.s2gb() || driver.s2vsa() || driver.s2vsb();
}

// ---------------------------------------------------------------------------------------
void printRate()
{
    Console.printf("gearing: %.0f teeth / %.0f start(s) x belt %.2f, motor %.0f steps x %u microsteps\r\n",
                   WORM_TEETH, WORM_STARTS, BELT_RATIO, MOTOR_FULL_STEPS, MICROSTEPS);
    Console.printf("steps per RA rev %.0f / sidereal day %.2f s = %.6f Hz (period %.3f us)\r\n",
                   kStepsPerRaRev, SIDEREAL_DAY_S, kSiderealHz, 1e6 / kSiderealHz);
    Console.printf("trim %+.2f ppm, direction %+d, phase increment %lu (tick %lu Hz)\r\n",
                   g_trimPpm, g_trackSign, static_cast<unsigned long>(g_phaseInc),
                   static_cast<unsigned long>(TICK_HZ));
}

void printDisplayStatus();
void checkDisplay(bool verbose);

void printStatus()
{
    const uint32_t t = trackedSeconds();
    Console.printf("%s, %s, rate x%.2f, tracked %02lu:%02lu:%02lu, steps %ld, RA error %+.1f\"%s\r\n",
                   g_enabled ? "enabled" : "disabled", g_tracking ? "TRACKING" : "not tracking",
                   g_trackSign * totalMultiplier(), static_cast<unsigned long>(t / 3600),
                   static_cast<unsigned long>((t / 60) % 60), static_cast<unsigned long>(t % 60),
                   static_cast<long>(g_microstepCount), raErrorArcsec(),
                   g_encNoMagnet ? " (ENCODER: NO MAGNET)" : "");
    printDisplayStatus();
}

void printHelp()
{
    Console.println(
        "commands:\r\n"
        "  track | stop        start / stop sidereal tracking (track enables the driver)\r\n"
        "  on | off            enable / disable the driver (off stops everything)\r\n"
        "  slew <N>            slew at N x sidereal (negative = other way), 0 to end\r\n"
        "  dir                 reverse the tracking direction (hemisphere / mounting)\r\n"
        "  trim <ppm>          rate trim, e.g. after timing a worm turn\r\n"
        "  rate | status       working for the step rate / current state\r\n"
        "  zero                zero the missed-step check\r\n"
        "  watch               status every 5 s\r\n"
        "  oled                check the display and re-initialise it\r\n"
        "buttons: B tap track on/off, A/C hold nudge +/-, A tap nudge speed, C tap tips");
}

bool g_watch = false;

void handleCommand(String line)
{
    line.trim();
    line.toLowerCase();
    if (line.isEmpty()) {
        return;
    }
    const int sp = line.indexOf(' ');
    const String cmd = sp < 0 ? line : line.substring(0, sp);
    const String arg = sp < 0 ? String() : line.substring(sp + 1);

    if (cmd == "help" || cmd == "?") {
        printHelp();
    } else if (cmd == "track") {
        setTracking(true);
    } else if (cmd == "stop") {
        setTracking(false);
    } else if (cmd == "on") {
        setEnabled(true);
        Console.println(g_enabled ? "driver enabled" : "not enabled");
    } else if (cmd == "off") {
        setEnabled(false);
        Console.println("driver disabled");
    } else if (cmd == "slew") {
        if (!g_enabled) {
            Console.println("driver off: type \"on\" or \"track\" first");
            return;
        }
        float n = arg.toFloat();
        n = constrain(n, -MAX_MULTIPLIER, MAX_MULTIPLIER);
        g_slewTarget = n;
        Console.printf("slew x%.1f\r\n", n);
    } else if (cmd == "dir") {
        g_trackSign = -g_trackSign;
        applyRate();
        Console.printf("tracking direction %+d\r\n", g_trackSign);
    } else if (cmd == "trim") {
        const double ppm = arg.toDouble();
        if (fabs(ppm) > 2000.0) {
            Console.println("trim limited to +/-2000 ppm");
            return;
        }
        g_trimPpm = ppm;
        applyRate();
        printRate();
    } else if (cmd == "rate") {
        printRate();
    } else if (cmd == "status") {
        printStatus();
    } else if (cmd == "zero") {
        zeroEncoder();
        Console.println("zeroed");
    } else if (cmd == "oled") {
        checkDisplay(true);
    } else if (cmd == "watch") {
        g_watch = !g_watch;
    } else {
        Console.println("unknown command; type help");
    }
}

// ---------------------------------------------------------------------------------------
// Friendly OLED screens for a new astronomer. Buttons are labelled A (top, NEXT),
// B (middle, ENTER) and C (bottom, MENU). Engineering detail stays on the console.
const char *const SPEED_NAMES[] = {"gentle", "slow", "fast", "zoom"};  // matches SLEW_STEPS

constexpr uint32_t DIM_AFTER_MS = 60000;  // dim the screen to protect night vision
constexpr uint8_t BRIGHT = 0x20, DIM = 0x08;  // 0x01 looked switched off

uint32_t g_lastTouchMs = 0;
bool g_dimmed = false;
bool g_faultShown = false;   // set on a driver fault until the next button press
uint32_t g_toastUntil = 0;   // "nudge speed" message
int8_t g_tip = -1;           // -1 = no tip showing
uint32_t g_tipUntil = 0;
uint32_t g_frame = 0;

// Every button handler calls this first. Returns true if the press only woke the screen.
bool touch()
{
    g_lastTouchMs = millis();
    g_faultShown = false;
    if (g_dimmed) {
        g_dimmed = false;
        oled.setContrast(BRIGHT);
        return true;
    }
    return false;
}

void textRow(int row, const char *s) { oled.drawStr(0, 7 + 8 * row, s); }

void formatDuration(char *buf, size_t n, uint32_t s)
{
    if (s >= 3600) {
        snprintf(buf, n, "for %luh %02lum", static_cast<unsigned long>(s / 3600),
                 static_cast<unsigned long>((s / 60) % 60));
    } else {
        snprintf(buf, n, "for %lum %02lus", static_cast<unsigned long>(s / 60),
                 static_cast<unsigned long>(s % 60));
    }
}

void drawTip(int tip)
{
    static const char *const kTips[][4] = {
        {"Tip 1 of 5", "Point the", "mount's axis", "at Polaris"},
        {"Tip 2 of 5", "Press B to", "start or", "pause"},
        {"Tip 3 of 5", "Hold A or C", "to nudge the", "view"},
        {"Tip 4 of 5", "Tap A to", "change the", "nudge speed"},
        {nullptr, nullptr, nullptr, nullptr},  // last "tip" is a picture
    };
    if (kTips[tip][0]) {
        for (int r = 0; r < 4; r++) {
            textRow(r, kTips[tip][r]);
        }
        return;
    }
    gui::drawTwinklingSky(oled, g_frame, 18);
    oled.setDrawColor(0);
    oled.drawBox(4, 6, 56, 20);
    oled.setDrawColor(1);
    oled.drawStr(5, 15, "Clear skies");
    oled.drawStr(14, 24, "Gemma!");
    gui::drawHeart(oled, 51, 19, 2);
}

void drawOled()
{
    char buf[20];
    const uint32_t now = millis();
    g_frame++;
    oled.clearBuffer();
    oled.setFont(u8g2_font_5x8_tf);

    if (g_faultShown || (!g_driverOk && now > 15000)) {
        textRow(0, "Oops!");
        textRow(1, "The motor");
        textRow(2, "stopped. Ask");
        textRow(3, "Ben for help");
        gui::drawHeart(oled, 55, 3, 2);
    } else if (g_tip >= 0) {
        drawTip(g_tip);
    } else if (now < g_toastUntil) {
        textRow(0, "Nudge speed:");
        oled.setFont(u8g2_font_helvB08_tr);
        oled.drawStr(0, 21, SPEED_NAMES[g_slewIndex]);
        // little level bar, 1 to 4 blocks
        for (uint8_t i = 0; i <= g_slewIndex; i++) {
            oled.drawBox(40 + i * 6, 26 - i * 3, 4, 4 + i * 3);
        }
        oled.setFont(u8g2_font_5x8_tf);
        textRow(3, "");
    } else if (g_slewNow != 0.0f || g_slewTarget != 0.0f) {
        const bool fwd = (g_slewTarget != 0.0f ? g_slewTarget : g_slewNow) > 0;
        textRow(0, fwd ? "Nudging  >>" : "<<  Nudging");
        snprintf(buf, sizeof buf, "%s speed", SPEED_NAMES[g_slewIndex]);
        textRow(1, buf);
        // moving dots
        for (int i = 0; i < 6; i++) {
            const int x = fwd ? ((g_frame * 2 + i * 11) % 64) : 63 - ((g_frame * 2 + i * 11) % 64);
            oled.drawBox(x, 19, 2, 2);
        }
        textRow(3, "let go: stop");
    } else if (g_tracking) {
        textRow(0, "Following");
        textRow(1, "the stars");
        // twinkling star icon, top right
        gui::drawStar(oled, 57, 4, (g_frame / 3) % 4 != 0);
        gui::drawStar(oled, 61, 10, (g_frame / 3) % 4 == 2);
        formatDuration(buf, sizeof buf, trackedSeconds());
        textRow(2, buf);
        const uint32_t hint = (now / 4000) % 3;
        textRow(3, hint == 0 ? "B: pause" : (hint == 1 ? "hold A or C" : "to nudge"));
    } else {
        textRow(0, "Paused");
        gui::drawStar(oled, 58, 4, (g_frame / 5) % 6 == 0);
        textRow(1, "Ready when");
        textRow(2, "you are!");
        textRow(3, (now / 4000) % 2 ? "C: tips" : "B: start");
    }
    oled.sendBuffer();
}

// ---------------------------------------------------------------------------------------
// Display health. U8g2 ignores I2C errors, so a glitch can leave the screen blank for good.
// Probe the SSD1306 every few seconds and re-initialise it if it stops answering or has
// just come back.
constexpr uint8_t OLED_ADDR = 0x3C;
uint32_t g_oledFailures = 0;   // probes that got no answer
uint32_t g_oledReinits = 0;
uint8_t g_oledLastError = 0;   // Wire.endTransmission() result: 0 = OK, 2 = NACK, 5 = timeout
bool g_oledWasDown = false;

void reinitDisplay()
{
    oled.begin();
    oled.setFont(u8g2_font_5x8_tf);
    oled.setContrast(g_dimmed ? DIM : BRIGHT);
    g_oledReinits++;
}

void checkDisplay(bool verbose)
{
    Wire.beginTransmission(OLED_ADDR);
    g_oledLastError = Wire.endTransmission();
    const bool ok = g_oledLastError == 0;
    if (!ok) {
        g_oledFailures++;
        if (!g_oledWasDown) {
            Console.printf("[oled] display not answering (I2C error %u)\r\n", g_oledLastError);
        }
        g_oledWasDown = true;
    } else if (g_oledWasDown || verbose) {
        reinitDisplay();
        if (g_oledWasDown) {
            Console.println("[oled] display answering again, re-initialised");
        }
        g_oledWasDown = false;
    }
    if (verbose) {
        printDisplayStatus();
        // Scan the whole bus: shows whether the display moved address or nothing answers
        Console.print("I2C devices found:");
        int found = 0;
        for (uint8_t a = 0x08; a < 0x78; a++) {
            Wire.beginTransmission(a);
            if (Wire.endTransmission() == 0) {
                Console.printf(" 0x%02X", a);
                found++;
            }
        }
        Console.println(found ? "" : " none");
    }
}

void printDisplayStatus()
{
    Console.printf("screen: %s, %s, I2C last result %u, failed probes %lu, re-inits %lu\r\n",
                   g_oledWasDown ? "NOT ANSWERING" : "answering", g_dimmed ? "dimmed" : "bright",
                   g_oledLastError, static_cast<unsigned long>(g_oledFailures),
                   static_cast<unsigned long>(g_oledReinits));
}

void uiTask(void *)
{
    String line;
    uint32_t lastOled = 0, lastWatch = 0, lastFault = 0, lastRamp = millis(), lastOledCheck = 0;
    bool faultReported = false;

    // Start-up animation; any button skips it
    gui::playSplash(oled, []() {
        return digitalRead(BTN_NEXT) == LOW || digitalRead(BTN_ENTER) == LOW ||
               digitalRead(BTN_MENU) == LOW;
    });
    oled.setFont(u8g2_font_5x8_tf);
    // Don't let the press that skipped the splash also act as a click
    while (digitalRead(BTN_NEXT) == LOW || digitalRead(BTN_ENTER) == LOW ||
           digitalRead(BTN_MENU) == LOW) {
        vTaskDelay(pdMS_TO_TICKS(10));
    }
    g_lastTouchMs = millis();
    lastRamp = millis();

    for (;;) {
        updateEncoder();
        btnNext.tick();
        btnEnter.tick();
        btnMenu.tick();

        while (Console.available()) {
            const int c = Console.read();
            if (c == '\r' || c == '\n') {
                handleCommand(line);
                line = "";
            } else if (c >= 0 && line.length() < 60) {
                line += static_cast<char>(c);
            }
        }

        // Ramp the slew component toward its target
        const uint32_t now = millis();
        const float dt = (now - lastRamp) * 1e-3f;
        lastRamp = now;
        if (g_slewNow != g_slewTarget) {
            const float step = RAMP_X_PER_S * dt;
            g_slewNow = g_slewNow < g_slewTarget ? min(g_slewNow + step, g_slewTarget)
                                                 : max(g_slewNow - step, g_slewTarget);
            applyRate();
        }

        if (now - lastOled >= 100) {
            if (g_tip >= 0 && now > g_tipUntil) {
                g_tip = -1;
            }
            if (!g_dimmed && now - g_lastTouchMs > DIM_AFTER_MS) {
                g_dimmed = true;
                oled.setContrast(DIM);
            }
            drawOled();
            lastOled = now;
        }
        if (now - lastOledCheck >= 5000) {
            checkDisplay(false);
            lastOledCheck = now;
        }
        if (g_watch && now - lastWatch >= 5000) {
            printStatus();
            lastWatch = now;
        }
        if (g_driverOk && now - lastFault >= 1000) {
            lastFault = now;
            const bool fault = driverFault();
            if (fault && !faultReported) {
                setEnabled(false);
                g_faultShown = true;
                g_dimmed = false;
                oled.setContrast(BRIGHT);
                Console.println("DRIVER FAULT (overtemperature or short): driver disabled");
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
    digitalWrite(EN_PIN, HIGH);
    pinMode(STEP_PIN, OUTPUT);
    digitalWrite(STEP_PIN, LOW);
    pinMode(DIR_PIN, OUTPUT);
    digitalWrite(DIR_PIN, LOW);
    pinMode(CLK_PIN, OUTPUT);
    digitalWrite(CLK_PIN, LOW);
    pinMode(SPREAD_PIN, OUTPUT);
    digitalWrite(SPREAD_PIN, LOW);

    Serial.begin(115200);
    delay(200);
    Console.println("\nGemma's Telescope Tracker (Phase 3 sidereal tracking firmware)");
    OtaSupport::begin();
    OtaSupport::onUpdateStart([]() { g_running = false; });

    TmcSerial.begin(115200, SERIAL_8N1, TMC_RX, TMC_TX);
    delay(50);
    g_driverOk = configureDriver();

    pinMode(MT_CS, OUTPUT);
    digitalWrite(MT_CS, HIGH);
    encoderSpi.begin(MT_SCK, MT_MISO, MT_MOSI, -1);
    updateEncoder();
    g_encTurns = 0;
    zeroEncoder();

    oled.begin();
    oled.setFont(u8g2_font_5x8_tf);
    oled.setContrast(0x20);

    // Middle: start / pause tracking
    btnEnter.attachClick([]() {
        if (touch()) return;
        g_tip = -1;
        setTracking(!g_tracking);
    });
    // Top tap: change nudge speed
    btnNext.attachClick([]() {
        if (touch()) return;
        g_tip = -1;
        g_slewIndex = (g_slewIndex + 1) % (sizeof SLEW_STEPS / sizeof SLEW_STEPS[0]);
        g_toastUntil = millis() + 2000;
        Console.printf("slew N = x%.0f (%s)\r\n", SLEW_STEPS[g_slewIndex], SPEED_NAMES[g_slewIndex]);
    });
    // Bottom tap: next tip
    btnMenu.attachClick([]() {
        if (touch()) return;
        g_tip = (g_tip + 1) % 5;
        g_tipUntil = millis() + 10000;
    });
    // Hold top / bottom: nudge (switches the motor on if needed)
    btnNext.attachLongPressStart([]() {
        if (touch()) return;
        g_tip = -1;
        if (!g_enabled) setEnabled(true);
        if (g_enabled) g_slewTarget = SLEW_STEPS[g_slewIndex];
    });
    btnMenu.attachLongPressStart([]() {
        if (touch()) return;
        g_tip = -1;
        if (!g_enabled) setEnabled(true);
        if (g_enabled) g_slewTarget = -SLEW_STEPS[g_slewIndex];
    });
    btnNext.attachLongPressStop([]() { g_slewTarget = 0.0f; });
    btnMenu.attachLongPressStop([]() { g_slewTarget = 0.0f; });
    btnNext.setPressMs(400);
    btnMenu.setPressMs(400);

    // 80 MHz APB / 80 = 1 MHz timer clock; alarm every 25 counts = 40 kHz.
    // IRAM interrupt so stepping continues while flash is busy.
    stepTimer = timerBegin(0, 80, true);
    timerAttachInterruptFlag(stepTimer, &onTick, false, ESP_INTR_FLAG_IRAM);
    timerAlarmWrite(stepTimer, 1000000 / TICK_HZ, true);
    timerAlarmEnable(stepTimer);

    if (g_driverOk) {
        printRate();
    }
    Console.println("driver OFF. \"track\" (or ENTER) starts tracking. \"help\" for commands.");

    xTaskCreatePinnedToCore(uiTask, "ui", 8192, nullptr, 1, nullptr, 1);
}

void loop() { vTaskDelay(pdMS_TO_TICKS(1000)); }
