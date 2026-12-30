// Gemma's Telescope Tracker. Phase 3: sidereal RA tracking, with a phone app.
//
// Stepping: hardware timer ISR at 40 kHz with a 32-bit phase accumulator. The TMC2209 steps on
// both STEP edges (dedge), so every accumulator overflow toggles STEP once = one microstep.
// The rate comes from the timer clock (40 MHz crystal), not from loop timing, so it doesn't
// drift with Wi-Fi, console or display activity. See docs/phase3-tracking.md.
//
// Buttons (by their labels): B (recycling arrows) tap = start/pause tracking.
//          << hold = nudge -, >> hold = nudge +, at N x sidereal.
//          << tap = nudge speed (2, 8, 32, 128). >> tap = pages: Stars/Moon, Phone, Direction,
//          then 5 tips. B hold on the Stars/Moon or Direction page = change it (saved).
// (Holding << (GPIO35) while pressing RST is the OTA recovery mode.)
// Phone: web app on port 80 (web_page.h). Console: "help".

#include <Arduino.h>
#include <ESPmDNS.h>
#include <OneButton.h>
#include <OtaSupport.h>
#include <Preferences.h>
#include <SPI.h>
#include <TMCStepper.h>
#include <U8g2lib.h>
#include <WebServer.h>
#include <Wire.h>

#include "gui.h"
#include "web_icon.h"
#include "web_page.h"
#include <esp_intr_alloc.h>
#include <soc/gpio_struct.h>

// ---------------------------------------------------------------------------------------
// Mount gearing: defaults from Benjam, NOT verified on the mount. They can be changed in the
// phone app's Settings (saved in flash). Check them before trusting the rate.
struct Gearing {
    double teeth = 144.0;       // EQ2 RA worm wheel (forum figure, not a spec sheet)
    double starts = 1.0;        // check the worm has a single thread
    double belt = 4.0;          // printed gears, 12T motor to 48T worm. Direct drive is 1.0
    double motorSteps = 200.0;  // confirmed by the Phase 2 encoder check
};
Gearing g_gear;
constexpr uint16_t MICROSTEPS = 256;
constexpr double SIDEREAL_DAY_S = 86164.09;
constexpr double SIDEREAL_ARCSEC_PER_S = 1296000.0 / SIDEREAL_DAY_S;  // 15.041"/s
// Moon: it moves east against the stars by one turn per sidereal month (27.321661 days), so
// its mean tracking rate is sidereal x (1 - sidereal day / sidereal month) = x0.963499,
// about 14.49"/s. Its real rate varies through the month, so expect a slow drift.
constexpr double SIDEREAL_MONTH_S = 27.321661 * 86400.0;
constexpr double LUNAR_FACTOR = 1.0 - SIDEREAL_DAY_S / SIDEREAL_MONTH_S;
// Planets: their rate changes from day to day and the board has no clock, so the phone app
// works it out from its own date and sends it. Real rates stay within 1 % of sidereal.
const char *const PLANETS[] = {"mercury", "venus", "mars", "jupiter", "saturn", "uranus", "neptune"};
constexpr double PLANET_FACTOR_MIN = 0.99, PLANET_FACTOR_MAX = 1.01;

// Driver run current, mA RMS. Set from the phone app (Settings, Motor current) and saved in
// flash; this is the default. Raised from 600 because the motor skipped steps on the mount.
// The limit is a judgement, not a rating: the motor's rating is unknown and nothing measures
// its temperature. At 1200 mA the coils make about 5 W (2 x I^2 x 1.8 ohm).
constexpr float R_SENSE = 0.11f;
constexpr uint16_t DEFAULT_CURRENT_MA = 700;
constexpr uint16_t MIN_CURRENT_MA = 300;
constexpr uint16_t MAX_CURRENT_MA = 1200;
constexpr float HOLD_FRACTION = 0.5f;
constexpr uint32_t RELEASE_AFTER_MS = 1000;  // after a nudge while paused, switch the motor off

// Stepping engine
constexpr uint32_t TICK_HZ = 40000;      // ISR rate; also the maximum step rate (dedge)
constexpr float MAX_MULTIPLIER = 128.0f;  // x128 sidereal = 7.6 kHz at the default gearing
constexpr float RAMP_X_PER_S = 256.0f;    // slew ramp, sidereal multiples per second
const float SLEW_STEPS[] = {2, 8, 32, 128};
constexpr uint8_t NUM_SPEEDS = sizeof SLEW_STEPS / sizeof SLEW_STEPS[0];
// A trim bigger than this points to a wrong gearing setting. It is allowed, to get tracking
// going, but the app warns about it and changing the gearing clears it.
constexpr double TRIM_WARN_PPM = 2000.0;
// Limits on the whole speed correction (1 = none): beyond these something else is wrong
constexpr double SPEED_FACTOR_MIN = 0.2, SPEED_FACTOR_MAX = 5.0;

// ---------------------------------------------------------------------------------------
// Pins (T-Motor)
constexpr uint8_t EN_PIN = 2, DIR_PIN = 18, STEP_PIN = 23, CLK_PIN = 19, SPREAD_PIN = 4;
constexpr uint8_t TMC_RX = 26, TMC_TX = 27, TMC_ADDRESS = 0b11;
constexpr uint8_t MT_CS = 15, MT_SCK = 14, MT_MISO = 12, MT_MOSI = 13;
constexpr uint8_t OLED_SCL = 21, OLED_SDA = 22;
// Named by the labels on the buttons: << = GPIO35, B (start/pause) = GPIO34, >> = GPIO36.
constexpr uint8_t BTN_LEFT = 35, BTN_ENTER = 34, BTN_RIGHT = 36;

HardwareSerial TmcSerial(1);
TMC2209Stepper driver(&TmcSerial, R_SENSE, TMC_ADDRESS);
U8G2_SSD1306_64X32_1F_F_HW_I2C oled(U8G2_R0, U8X8_PIN_NONE, OLED_SCL, OLED_SDA);
SPIClass encoderSpi(HSPI);
// Input-only pins with external 100k pull-ups: active low, no internal pull-up.
OneButton btnLeft(BTN_LEFT, true, false);
OneButton btnEnter(BTN_ENTER, true, false);
OneButton btnRight(BTN_RIGHT, true, false);
hw_timer_t *stepTimer = nullptr;
Preferences g_prefs;  // settings saved in flash

// The UI task (buttons, console, screen) and the web task both change the state below.
// Each holds this lock while it does; the ISR only reads g_phaseInc / g_reverse / g_running.
SemaphoreHandle_t g_lock = nullptr;
struct StateLock {
    bool ok;
    explicit StateLock(uint32_t ms) { ok = xSemaphoreTakeRecursive(g_lock, pdMS_TO_TICKS(ms)) == pdTRUE; }
    ~StateLock()
    {
        if (ok) xSemaphoreGiveRecursive(g_lock);
    }
};

// ---------------------------------------------------------------------------------------
// Stepping engine (ISR)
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
// Rate state
double g_stepsPerRaRev = 0.0;
double g_siderealHz = 0.0;
double g_trimPpm = 0.0;     // rate trim from calibration (saved)
int g_trackSign = 1;        // tracking direction: depends on hemisphere/mounting (saved)
bool g_moon = false;        // following the Moon instead of the stars (saved)
const char *g_planet = "";  // planet being followed, or "". Not saved: the rate goes out of date
double g_planetFactor = 1.0;
bool g_tracking = false;
float g_slewTarget = 0.0f;  // signed slew, sidereal multiples, added to tracking
float g_slewNow = 0.0f;     // ramped value
uint8_t g_slewIndex = 1;    // index into SLEW_STEPS
bool g_driverOk = false;
uint16_t g_runCurrentMa = DEFAULT_CURRENT_MA;  // requested run current (saved)
uint16_t g_actualCurrentMa = 0;                // what the driver's coarse steps give
bool g_highTorque = false;                     // spreadCycle instead of stealthChop (saved)
uint32_t g_skips = 0;                          // skips seen since tracking started or cleared
bool g_driverHot = false;                      // driver chip overtemperature warning
bool g_enabled = false;
bool g_holdOn = false;      // console "on": keep the motor holding while paused
uint32_t g_trackStartMs = 0;
uint32_t g_trackedMs = 0;   // accumulated tracking time
bool g_faultShown = false;  // set on a driver fault until the next button press
bool g_webNudging = false;  // phone nudge in progress: stops unless refreshed (dead-man)
uint32_t g_webNudgeUntil = 0;

double gearRatio() { return g_gear.teeth / g_gear.starts * g_gear.belt; }
double arcsecPerMicrostep() { return 1296000.0 / g_stepsPerRaRev; }
void recomputeGearing()
{
    g_stepsPerRaRev = g_gear.motorSteps * MICROSTEPS * gearRatio();
    g_siderealHz = g_stepsPerRaRev / SIDEREAL_DAY_S;
}
double targetFactor() { return g_moon ? LUNAR_FACTOR : (g_planet[0] ? g_planetFactor : 1.0); }
const char *targetName() { return g_moon ? "Moon" : (g_planet[0] ? g_planet : "stars"); }
double trimFactor() { return 1.0 + g_trimPpm * 1e-6; }
// Keep slews below 80 % of the ISR's maximum step rate, whatever the gearing and trim
float maxMultiplier() { return static_cast<float>(min(static_cast<double>(MAX_MULTIPLIER), 0.8 * TICK_HZ / (g_siderealHz * trimFactor()))); }
float nudgeRate(int sign) { return sign * min(SLEW_STEPS[g_slewIndex], maxMultiplier()); }
double totalMultiplier() { return (g_tracking ? targetFactor() : 0.0) + g_slewNow; }

void applyRate()
{
    const double hz = g_trackSign * totalMultiplier() * g_siderealHz * (1.0 + g_trimPpm * 1e-6);
    const double inc = fabs(hz) / TICK_HZ * 4294967296.0;
    g_reverse = hz < 0;
    g_phaseInc = inc >= 4294967295.0 ? 0xFFFFFFFFu : static_cast<uint32_t>(inc + 0.5);
}

uint32_t trackedSeconds()
{
    return (g_trackedMs + (g_tracking ? millis() - g_trackStartMs : 0)) / 1000;
}

// ---------------------------------------------------------------------------------------
// Calibration: centre a star, start, keep it centred with the nudge buttons, finish.
// Because the star is centred at both ends, the steps actually made (tracking + nudges)
// over the elapsed time are the rate this mount needs. Time is from millis(), the same
// crystal as the step timer, so any crystal error is calibrated out too.
struct Calibration {
    bool active = false;
    uint32_t startMs = 0;
    int32_t startSteps = 0;
    bool hasResult = false;
    double ppm = 0.0;        // measured rate error, relative to the nominal sidereal rate
    double elapsedS = 0.0;
    double plusMinus = 0.0;  // ppm per 10" of centring error
    String note;             // why it stopped, if it was cancelled
};
Calibration g_cal;

double calElapsedS() { return (millis() - g_cal.startMs) * 1e-3; }
double calMadeSteps() { return static_cast<double>(g_microstepCount - g_cal.startSteps) * g_trackSign; }
// How far the nudges have moved the view so far, relative to tracking at the current rate
double calNudgeArcsec()
{
    const double expected = g_siderealHz * (1.0 + g_trimPpm * 1e-6) * calElapsedS();
    return (calMadeSteps() - expected) * arcsecPerMicrostep();
}

void calCancel(const char *why)
{
    if (g_cal.active) {
        g_cal.active = false;
        g_cal.note = why;
        Console.printf("calibration cancelled: %s\r\n", why);
    }
}

// ---------------------------------------------------------------------------------------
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
        g_holdOn = false;
        calCancel("the motor was switched off");
        if (g_tracking) {
            g_trackedMs += millis() - g_trackStartMs;
        }
        g_tracking = false;
        g_slewTarget = g_slewNow = 0.0f;
        g_webNudging = false;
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
    if (!on) {
        calCancel("tracking was paused");
    }
    g_tracking = on;
    if (on) {
        g_skips = 0;
        g_trackStartMs = millis();
    } else {
        g_trackedMs += millis() - g_trackStartMs;
    }
    applyRate();
    g_holdOn = false;
    // Paused means the motor is off, so the telescope can be moved by hand. If it is still
    // nudging, releaseWhenIdle() switches it off afterwards.
    if (!on && g_slewNow == 0.0f && g_slewTarget == 0.0f) {
        setEnabled(false);
    }
    Console.println(on ? "tracking ON" : "tracking OFF");
}

// Switch the motor off once a nudge made while paused has finished. The short wait stops it
// letting go between one nudge and the next. Call regularly.
void releaseWhenIdle()
{
    static uint32_t idleSince = 0;
    static bool idle = false;
    if (!g_enabled || g_tracking || g_holdOn || g_slewNow != 0.0f || g_slewTarget != 0.0f) {
        idle = false;
    } else if (!idle) {
        idle = true;
        idleSince = millis();
    } else if (millis() - idleSince >= RELEASE_AFTER_MS) {
        idle = false;
        setEnabled(false);
    }
}

void setTrackSign(int sign)
{
    calCancel("the direction was changed");
    g_trackSign = sign >= 0 ? 1 : -1;
    applyRate();
    g_prefs.putChar("dir", static_cast<int8_t>(g_trackSign));
    Console.printf("tracking direction %+d (%s), saved\r\n", g_trackSign,
                   g_trackSign > 0 ? "normal" : "reversed");
}

void setMoon(bool moon)
{
    if (moon) calCancel("switched to the Moon");
    g_moon = moon;
    g_planet = "";
    applyRate();
    g_prefs.putBool("moon", g_moon);
    Console.printf("following the %s (x%.6f sidereal), saved\r\n", g_moon ? "Moon" : "stars", targetFactor());
}

void setPlanet(const char *planet, double factor)
{
    calCancel("switched to a planet");
    g_moon = false;
    g_planet = planet;
    g_planetFactor = factor;
    applyRate();
    Console.printf("following %s (x%.6f sidereal) until switched off\r\n", g_planet, factor);
}

void setTrim(double ppm)
{
    g_trimPpm = ppm;
    applyRate();
    g_prefs.putDouble("trim", g_trimPpm);
}

// Is this speed correction usable? It must be in range and leave room for a x2 nudge.
bool speedFactorOk(double factor)
{
    return factor >= SPEED_FACTOR_MIN && factor <= SPEED_FACTOR_MAX && g_siderealHz * factor * 2.0 <= 0.8 * TICK_HZ;
}

// A big trim was making up for the old gearing, so it would be wrong with the new one
bool clearBigTrim()
{
    if (fabs(g_trimPpm) <= TRIM_WARN_PPM) {
        return false;
    }
    setTrim(0.0);
    return true;
}

void saveGearing()
{
    g_prefs.putDouble("teeth", g_gear.teeth);
    g_prefs.putDouble("starts", g_gear.starts);
    g_prefs.putDouble("belt", g_gear.belt);
    g_prefs.putDouble("motor", g_gear.motorSteps);
}

void loadSettings()
{
    g_trackSign = g_prefs.getChar("dir", 1) >= 0 ? 1 : -1;
    g_moon = g_prefs.getBool("moon", false);
    g_trimPpm = g_prefs.getDouble("trim", 0.0);
    const Gearing def;
    g_gear.teeth = g_prefs.getDouble("teeth", def.teeth);
    g_gear.starts = g_prefs.getDouble("starts", def.starts);
    g_gear.belt = g_prefs.getDouble("belt", def.belt);
    g_gear.motorSteps = g_prefs.getDouble("motor", def.motorSteps);
    const uint16_t ma = g_prefs.getUShort("run_ma", DEFAULT_CURRENT_MA);
    g_runCurrentMa = ma >= MIN_CURRENT_MA && ma <= MAX_CURRENT_MA ? ma : DEFAULT_CURRENT_MA;
    g_highTorque = g_prefs.getBool("torque", false);
    recomputeGearing();
    applyRate();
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
double commandedMotorDeg() { return (g_microstepCount - g_stepZero) * 360.0 / (g_gear.motorSteps * MICROSTEPS); }
double measuredMotorDeg() { return g_encSign * (encoderDeg() - g_encZeroDeg); }
// Motor-shaft error expressed at the RA axis, arcseconds
double raErrorArcsec() { return (measuredMotorDeg() - commandedMotorDeg()) * 3600.0 / gearRatio(); }
bool g_skipArmed = false;  // false = take a new reference before checking for skips
void zeroEncoder()
{
    g_stepZero = g_microstepCount;
    g_encZeroDeg = encoderDeg();
    g_skipArmed = false;
}

// Skipped-step check. A rotor that loses its place lands a whole electrical cycle (4 full
// steps, 7.2 deg at 200 steps/rev) away, so skips are counted in those units. It counts one
// at 3/4 of a cycle (5.4 deg) held for 300 ms: above the normal load lag and the 3.5 deg
// encoder glitch seen in Phase 2. The reference is taken 300 ms after the motor switches on,
// because the rotor can be anywhere before that. Call straight after updateEncoder().
void checkSkips()
{
    static uint32_t since = 0;      // when the motor came on, or the error went over the limit
    static double ref = 0.0;        // error counted as "no skip"
    static double motorSteps = 0.0;
    static bool waiting = false, over = false;
    const uint32_t now = millis();
    if (!g_enabled || g_encNoMagnet || motorSteps != g_gear.motorSteps) {
        motorSteps = g_gear.motorSteps;
        g_skipArmed = waiting = over = false;
        return;
    }
    const double err = measuredMotorDeg() - commandedMotorDeg();
    if (!g_skipArmed) {
        if (!waiting) {
            waiting = true;
            since = now;
        } else if (now - since >= 300) {
            // The telescope may have been moved by hand while the motor was off: start from here
            g_stepZero = g_microstepCount;
            g_encZeroDeg = encoderDeg();
            ref = 0.0;
            g_skipArmed = true;
            waiting = over = false;
        }
        return;
    }
    const double cycle = 4.0 * 360.0 / motorSteps;
    if (fabs(err - ref) < max(0.75 * cycle, 5.4)) {
        over = false;
        return;
    }
    if (!over) {
        over = true;
        since = now;
    } else if (now - since >= 300) {
        const double n = round((err - ref) / cycle);
        ref += n * cycle;
        over = false;
        if (g_skips == 0) {
            Console.printf("MOTOR SKIPPING: shaft is %.1f deg from where it should be\r\n", err);
        }
        g_skips += static_cast<uint32_t>(fabs(n));
        calCancel("the motor skipped steps");
    }
}

// ---------------------------------------------------------------------------------------
// Write the run and hold current. IFCNT counts the writes the driver accepted, and
// rms_current() makes three (vsense, irun, ihold), so a lost write is caught.
bool writeCurrent(uint16_t ma)
{
    const uint8_t before = driver.IFCNT();
    driver.rms_current(ma, HOLD_FRACTION);
    if (static_cast<uint8_t>(driver.IFCNT() - before) != 3) {
        return false;
    }
    g_actualCurrentMa = driver.rms_current();
    return true;
}

// High torque = spreadCycle, which regulates the coil current cycle by cycle. The quiet mode,
// stealthChop, relies on automatic tuning meant to be done at faster speeds than this ever
// runs. Only switch with the motor still. The write is counted and read back.
bool writeTorqueMode(bool high)
{
    const uint8_t before = driver.IFCNT();
    driver.en_spreadCycle(high);
    return static_cast<uint8_t>(driver.IFCNT() - before) == 1 && driver.en_spreadCycle() == high;
}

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
    if (!writeCurrent(g_runCurrentMa)) {
        Console.println("TMC2209 did not accept the motor current. Driver left disabled.");
        return false;
    }
    if (!writeTorqueMode(g_highTorque)) {
        Console.println("TMC2209 did not accept the torque mode. Driver left disabled.");
        return false;
    }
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
                   g_gear.teeth, g_gear.starts, g_gear.belt, g_gear.motorSteps, MICROSTEPS);
    Console.printf("steps per RA rev %.0f / sidereal day %.2f s = %.6f Hz (period %.3f us)\r\n",
                   g_stepsPerRaRev, SIDEREAL_DAY_S, g_siderealHz, 1e6 / g_siderealHz);
    Console.printf("following the %s (x%.6f), trim %+.2f ppm, direction %+d, phase increment %lu (tick %lu Hz)\r\n",
                   targetName(), targetFactor(), g_trimPpm, g_trackSign,
                   static_cast<unsigned long>(g_phaseInc), static_cast<unsigned long>(TICK_HZ));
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
        "  track | stop | toggle   start / pause tracking (track enables the driver)\r\n"
        "  on | off                hold the motor on while paused / switch it off\r\n"
        "  slew <N>                slew at N x sidereal (negative = other way), 0 to end\r\n"
        "  mode stars | moon       what to follow (saved)\r\n"
        "  planet <name> <rate>    follow a planet at this x sidereal (the app works it out)\r\n"
        "  speed <0-3>             nudge speed: gentle, slow, fast, zoom\r\n"
        "  dir [normal|reversed]   tracking direction; no argument flips it (saved)\r\n"
        "  trim <ppm>              rate trim (saved)\r\n"
        "  cal start|finish|apply|cancel   drift calibration (see docs)\r\n"
        "  set teeth|starts|belt|motor <value>   gearing (saved); defaults = restore\r\n"
        "  current [mA]            motor run current, 300-1200 mA RMS (saved)\r\n"
        "  torque [normal|high]    quiet or high-torque motor mode; pause first (saved)\r\n"
        "  skips [clear]           motor skips seen by the encoder\r\n"
        "  rate | status           working for the step rate / current state\r\n"
        "  zero                    zero the missed-step check\r\n"
        "  watch                   status every 5 s\r\n"
        "  oled                    check the display and re-initialise it\r\n"
        "buttons: B tap track on/off, << / >> hold nudge, << tap nudge speed, >> tap pages");
}

// Commands shared by the console and the phone app. Returns false (with msg) if refused.
bool doCommand(String line, String &msg)
{
    line.trim();
    line.toLowerCase();
    const int sp = line.indexOf(' ');
    const String cmd = sp < 0 ? line : line.substring(0, sp);
    String arg = sp < 0 ? String() : line.substring(sp + 1);
    arg.trim();

    if (cmd == "track" || cmd == "stop" || cmd == "toggle") {
        const bool on = cmd == "track" || (cmd == "toggle" && !g_tracking);
        setTracking(on);
        if (on && !g_tracking) {
            msg = "The motor can't start: ask Benjam";
            return false;
        }
        msg = g_tracking ? "Tracking" : "Paused";
    } else if (cmd == "off") {
        setEnabled(false);
        msg = "Motor off";
    } else if (cmd == "mode") {
        if (arg != "stars" && arg != "moon") {
            msg = "mode stars or mode moon";
            return false;
        }
        setMoon(arg == "moon");
        msg = g_moon ? "Following the Moon" : "Following the stars";
    } else if (cmd == "planet") {
        const int sp2 = arg.indexOf(' ');
        const String name = sp2 < 0 ? arg : arg.substring(0, sp2);
        const double factor = sp2 < 0 ? 0.0 : arg.substring(sp2 + 1).toDouble();
        const char *planet = nullptr;
        for (const char *p : PLANETS) {
            if (name == p) planet = p;
        }
        if (!planet || !(factor >= PLANET_FACTOR_MIN && factor <= PLANET_FACTOR_MAX)) {
            msg = "planet <name> <rate, 0.99 to 1.01 x sidereal>";
            return false;
        }
        setPlanet(planet, factor);
        String nice = planet;
        nice.setCharAt(0, toupper(nice[0]));
        msg = "Following " + nice;
    } else if (cmd == "speed") {
        const int i = arg.toInt();
        if (arg.isEmpty() || i < 0 || i >= NUM_SPEEDS) {
            msg = "speed 0 to 3";
            return false;
        }
        g_slewIndex = i;
        msg = "Nudge speed set";
    } else if (cmd == "nudge") {
        // Phone nudge: must be repeated every few hundred ms or it stops by itself
        const int d = arg.toInt();
        if (d == 0) {
            if (g_webNudging) g_slewTarget = 0.0f;
            g_webNudging = false;
            msg = "Stopped";
            return true;
        }
        if (!g_enabled) setEnabled(true);
        if (!g_enabled) {
            msg = "The motor can't start: ask Benjam";
            return false;
        }
        g_slewTarget = nudgeRate(d > 0 ? 1 : -1);
        g_webNudging = true;
        g_webNudgeUntil = millis() + 700;
        msg = "Nudging";
    } else if (cmd == "dir") {
        if (arg == "normal") {
            setTrackSign(1);
        } else if (arg == "reversed") {
            setTrackSign(-1);
        } else if (arg.isEmpty()) {
            setTrackSign(-g_trackSign);
        } else {
            msg = "dir, dir normal or dir reversed";
            return false;
        }
        msg = g_trackSign > 0 ? "Direction: normal" : "Direction: reversed";
    } else if (cmd == "trim") {
        const double ppm = arg.toDouble();
        if (arg.isEmpty() || !speedFactorOk(1.0 + ppm * 1e-6)) {
            msg = "Trim out of range: -800000 to +4000000 ppm, less with high gearing";
            return false;
        }
        setTrim(ppm);
        msg = "Trim " + String(g_trimPpm, 1) + " ppm saved";
    } else if (cmd == "skips") {
        if (arg == "clear") {
            g_skips = 0;
        } else if (!arg.isEmpty()) {
            msg = "skips or skips clear";
            return false;
        }
        msg = g_encNoMagnet ? String("Can't check for skips: the encoder can't see its magnet")
                            : "Motor skips: " + String(g_skips);
    } else if (cmd == "current") {
        if (!arg.isEmpty()) {
            const long ma = arg.toInt();
            if (ma < MIN_CURRENT_MA || ma > MAX_CURRENT_MA) {
                msg = "Motor current must be " + String(MIN_CURRENT_MA) + " to " + String(MAX_CURRENT_MA) + " mA";
                return false;
            }
            if (!g_driverOk) {
                msg = "The motor driver isn't answering";
                return false;
            }
            if (!writeCurrent(ma)) {
                // Don't run on a half-written setting: put the old one back, or switch off
                if (!writeCurrent(g_runCurrentMa)) setEnabled(false);
                msg = "The motor driver didn't accept that: try again";
                return false;
            }
            g_runCurrentMa = ma;
            g_prefs.putUShort("run_ma", g_runCurrentMa);
            g_skips = 0;  // so the count shows whether the new setting helped
        }
        msg = "Motor current " + String(g_runCurrentMa) + " mA (actual " + String(g_actualCurrentMa) + ")";
    } else if (cmd == "torque") {
        if (!arg.isEmpty()) {
            if (arg != "normal" && arg != "high") {
                msg = "torque normal or torque high";
                return false;
            }
            if (!g_driverOk) {
                msg = "The motor driver isn't answering";
                return false;
            }
            if (g_tracking || g_slewNow != 0.0f || g_slewTarget != 0.0f) {
                msg = "Pause first, then change the motor mode";
                return false;
            }
            const bool high = arg == "high";
            if (!writeTorqueMode(high)) {
                // Don't run in an unknown mode: put the old one back, or switch off
                if (!writeTorqueMode(g_highTorque)) setEnabled(false);
                msg = "The motor driver didn't accept that: try again";
                return false;
            }
            g_highTorque = high;
            g_prefs.putBool("torque", g_highTorque);
            g_skips = 0;  // so the count shows whether the new mode helped
        }
        msg = g_highTorque ? "High torque on" : "High torque off: quiet mode";
    } else if (cmd == "cal") {
        if (arg == "start") {
            if (g_moon || g_planet[0]) {
                msg = "Calibrate on a star, not the Moon or a planet: switch to Stars first";
                return false;
            }
            if (!g_tracking) {
                msg = "Start tracking first, with a star in the middle of the view";
                return false;
            }
            g_cal = Calibration();
            g_cal.active = true;
            g_cal.startMs = millis();
            g_cal.startSteps = g_microstepCount;
            msg = "Calibrating: keep the star in the middle";
        } else if (arg == "finish") {
            if (!g_cal.active) {
                msg = "Calibration isn't running";
                return false;
            }
            const double t = calElapsedS();
            if (t < 120.0) {
                msg = "Keep going: at least 2 minutes (30 minutes is best)";
                return false;
            }
            g_cal.active = false;
            g_cal.elapsedS = t;
            g_cal.ppm = (calMadeSteps() / t / g_siderealHz - 1.0) * 1e6;
            g_cal.plusMinus = 10.0 / (SIDEREAL_ARCSEC_PER_S * t) * 1e6;
            g_cal.hasResult = true;
            Console.printf("calibration: %.0f s, %.0f steps made, rate %+.1f ppm (+/-%.0f ppm per 10\")\r\n",
                           t, calMadeSteps(), g_cal.ppm, g_cal.plusMinus);
            msg = "Measured " + String(g_cal.ppm, 1) + " ppm";
        } else if (arg == "apply") {
            if (!g_cal.hasResult) {
                msg = "No calibration result to apply";
                return false;
            }
            // Below -100 % the mount had to go the other way: flip the direction, and use the size
            // of the rate as the speed. For example -200 % is the right speed, wrong way.
            const double factor = 1.0 + g_cal.ppm * 1e-6;
            if (!speedFactorOk(fabs(factor))) {
                msg = "That can't be right: check the RA clutch and gears for slipping, then calibrate again";
                return false;
            }
            if (factor < 0) {
                setTrackSign(-g_trackSign);
            }
            setTrim((fabs(factor) - 1.0) * 1e6);
            g_cal.hasResult = false;
            msg = "Trim " + String(g_trimPpm, 1) + " ppm saved" + (factor < 0 ? ", direction flipped" : "");
        } else if (arg == "cancel") {
            g_cal.active = false;
            g_cal.hasResult = false;
            g_cal.note = "";
            msg = "Calibration cancelled";
        } else {
            msg = "cal start, finish, apply or cancel";
            return false;
        }
    } else if (cmd == "set") {
        const int sp2 = arg.indexOf(' ');
        const String key = sp2 < 0 ? arg : arg.substring(0, sp2);
        const String valStr = sp2 < 0 ? String() : arg.substring(sp2 + 1);
        const double v = valStr.toDouble();
        Gearing g = g_gear;
        const bool whole = fabs(v - round(v)) < 1e-9;
        if (key == "teeth" && whole && v >= 10 && v <= 1000) {
            g.teeth = v;
        } else if (key == "starts" && whole && v >= 1 && v <= 4) {
            g.starts = v;
        } else if (key == "belt" && v >= 0.1 && v <= 20) {
            g.belt = v;
        } else if (key == "motor" && (v == 200 || v == 400)) {
            g.motorSteps = v;
        } else {
            msg = "Allowed: teeth 10-1000, starts 1-4, belt 0.1-20, motor 200 or 400";
            return false;
        }
        const double hz = g.motorSteps * MICROSTEPS * g.teeth / g.starts * g.belt / SIDEREAL_DAY_S;
        if (hz * 2.0 > 0.8 * TICK_HZ) {
            msg = "That gearing needs too many steps per second";
            return false;
        }
        calCancel("the gearing was changed");
        g_cal.hasResult = false;
        g_gear = g;
        recomputeGearing();
        applyRate();
        saveGearing();
        const bool cleared = clearBigTrim();
        msg = "Saved: " + String(g_siderealHz, 4) + " steps/s at sidereal" + (cleared ? ". Trim reset to 0" : "");
    } else if (cmd == "defaults") {
        calCancel("settings were reset");
        g_cal.hasResult = false;
        g_gear = Gearing();
        recomputeGearing();
        saveGearing();
        setTrim(0.0);
        msg = "Gearing and trim restored to defaults";
    } else {
        msg = "unknown command; type help";
        return false;
    }
    return true;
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
    } else if (cmd == "on") {
        setEnabled(true);
        g_holdOn = g_enabled;
        Console.println(g_enabled ? "driver enabled" : "not enabled");
    } else if (cmd == "slew") {
        if (!g_enabled) {
            Console.println("driver off: type \"on\" or \"track\" first");
            return;
        }
        float n = arg.toFloat();
        n = constrain(n, -maxMultiplier(), maxMultiplier());
        g_slewTarget = n;
        Console.printf("slew x%.1f\r\n", n);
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
        String msg;
        const bool ok = doCommand(line, msg);
        Console.println(ok ? msg : "refused: " + msg);
        if (ok && (cmd == "trim" || cmd == "set" || cmd == "defaults" || cmd == "mode")) {
            printRate();
        }
    }
}

// ---------------------------------------------------------------------------------------
// Friendly OLED screens for a new astronomer. Buttons, by their labels: << (GPIO35),
// B with the recycling-arrows symbol (GPIO34, start/pause) and >> (GPIO36).
// Engineering detail stays on the console.
const char *const SPEED_NAMES[] = {"gentle", "slow", "fast", "zoom"};  // matches SLEW_STEPS

constexpr uint32_t DIM_AFTER_MS = 60000;  // dim the screen to protect night vision
constexpr uint8_t BRIGHT = 0x20, DIM = 0x08;  // 0x01 looked switched off

// Pages reached by tapping >>: settings first (most used), then the tips.
enum : int8_t {
    PAGE_NONE = -1,
    PAGE_TARGET = 0,  // Stars / Moon
    PAGE_PHONE,       // how to open the phone app
    PAGE_DIRECTION,
    PAGE_TIP1,
    NUM_PAGES = PAGE_TIP1 + 5,
};

uint32_t g_lastTouchMs = 0;
bool g_dimmed = false;
uint32_t g_toastUntil = 0;  // "nudge speed" message
int8_t g_page = PAGE_NONE;
uint32_t g_savedUntil = 0;  // "Saved!" on a settings page
uint32_t g_pageUntil = 0;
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

// Recycling-arrows symbol matching the label on button B (start/pause), 9x8 px.
// Downscaled from Benjam's reference image (9x9 at threshold 110, empty last row dropped):
//   ....##...
//   ..#####..
//   ..##.##..
//   .#....##.
//   ###...###
//   ##.....#.
//   .###.###.
//   ..##.###.
constexpr uint8_t ICON_B_W = 9, ICON_B_H = 8;
const uint8_t ICON_B_XBM[] = {0x30, 0x00, 0x7C, 0x00, 0x6C, 0x00, 0xC2, 0x00,
                              0xC7, 0x01, 0x83, 0x00, 0xEE, 0x00, 0xEC, 0x00};

void drawCycleIcon(int x, int baseline)
{
    oled.drawXBM(x, baseline - ICON_B_H + 1, ICON_B_W, ICON_B_H, ICON_B_XBM);
}

// Crescent Moon: a disc with an offset disc cut out of it
void drawMoonIcon(int cx, int cy, int r)
{
    oled.drawDisc(cx, cy, r);
    oled.setDrawColor(0);
    oled.drawDisc(cx + r / 2 + 1, cy - r / 2, r);
    oled.setDrawColor(1);
}

// Draws a text row; an '@' in the text is replaced by the B symbol.
void textRow(int row, const char *s)
{
    const int y = 7 + 8 * row;
    const char *at = strchr(s, '@');
    if (!at) {
        oled.drawStr(0, y, s);
        return;
    }
    char left[24];
    const size_t n = min(static_cast<size_t>(at - s), sizeof left - 1);
    memcpy(left, s, n);
    left[n] = '\0';
    oled.drawStr(0, y, left);
    const int x = oled.getStrWidth(left);
    drawCycleIcon(x, y);
    oled.drawStr(x + ICON_B_W + 1, y, at + 1);
}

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

void drawTargetPage()
{
    textRow(0, "Following:");
    oled.setFont(u8g2_font_helvB08_tr);
    oled.drawStr(0, 19, g_moon ? "Moon" : "Stars");
    oled.setFont(u8g2_font_5x8_tf);
    if (g_moon) {
        drawMoonIcon(55, 13, 6);
    } else {
        gui::drawStar(oled, 52, 10, true);
        gui::drawStar(oled, 59, 16, (g_frame / 3) % 4 != 0);
    }
    textRow(3, millis() < g_savedUntil ? "Saved!" : "hold @ change");
}

void drawPhonePage()
{
    oled.setFont(u8g2_font_4x6_tf);
    const String ip = OtaSupport::ipAddress();
    if (ip.isEmpty()) {
        oled.drawStr(0, 6, "Phone app:");
        oled.drawStr(0, 18, "Wi-Fi starting,");
        oled.drawStr(0, 24, "try again soon");
    } else if (OtaSupport::hotspotActive()) {
        oled.drawStr(0, 6, "Phone: join Wi-Fi");
        oled.drawStr(0, 12, HOTSPOT_SSID);
        oled.drawStr(0, 18, "pw " HOTSPOT_PASSWORD);
        oled.drawStr(0, 24, "then in Safari:");
        oled.drawStr(0, 30, ip.c_str());
    } else {
        oled.drawStr(0, 6, "Phone app: on the");
        oled.drawStr(0, 12, "same Wi-Fi, open");
        oled.drawStr(0, 18, "in Safari:");
        oled.drawStr(0, 24, ip.c_str());
        oled.drawStr(0, 30, OTA_HOSTNAME ".local");
    }
    oled.setFont(u8g2_font_5x8_tf);
}

void drawDirectionPage()
{
    textRow(0, "Direction:");
    oled.setFont(u8g2_font_helvB08_tr);
    oled.drawStr(0, 18, g_trackSign > 0 ? "Normal" : "Reversed");
    oled.setFont(u8g2_font_5x8_tf);
    // little arrow showing which way
    const int y = 14;
    if (g_trackSign > 0) {
        oled.drawTriangle(56, y - 4, 56, y + 4, 62, y);
        oled.drawBox(49, y - 1, 7, 3);
    } else {
        oled.drawTriangle(57, y - 4, 57, y + 4, 51, y);
        oled.drawBox(57, y - 1, 7, 3);
    }
    textRow(3, millis() < g_savedUntil ? "Saved!" : "hold @ flip");
}

void drawTip(int tip)
{
    static const char *const kTips[][4] = {
        {"Tip 1 of 5", "Point the", "mount's axis", "at Polaris"},
        {"Tip 2 of 5", "Press @ to", "start or", "pause"},
        {"Tip 3 of 5", "Hold << / >>", "to nudge the", "view"},
        {"Tip 4 of 5", "Tap << to", "change the", "nudge speed"},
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

void drawPage(int8_t page)
{
    switch (page) {
    case PAGE_TARGET: drawTargetPage(); break;
    case PAGE_PHONE: drawPhonePage(); break;
    case PAGE_DIRECTION: drawDirectionPage(); break;
    default: drawTip(page - PAGE_TIP1); break;
    }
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
        textRow(2, "stopped.");
        textRow(3, "Ask Benjam");
        gui::drawHeart(oled, 55, 3, 2);
    } else if (g_page >= 0) {
        drawPage(g_page);
    } else if (now < g_toastUntil) {
        textRow(0, "Nudge speed:");
        oled.setFont(u8g2_font_helvB08_tr);
        oled.drawStr(0, 21, SPEED_NAMES[g_slewIndex]);
        // little level bar, 1 to 4 blocks
        for (uint8_t i = 0; i <= g_slewIndex; i++) {
            oled.drawBox(40 + i * 6, 26 - i * 3, 4, 4 + i * 3);
        }
        oled.setFont(u8g2_font_5x8_tf);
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
        textRow(3, g_webNudging ? "from phone" : "let go: stop");
    } else if (g_tracking) {
        textRow(0, "Following");
        if (g_moon) {
            textRow(1, "the Moon");
            drawMoonIcon(57, 6, 5);
        } else {
            textRow(1, "the stars");
            // twinkling star icon, top right
            gui::drawStar(oled, 57, 4, (g_frame / 3) % 4 != 0);
            gui::drawStar(oled, 61, 10, (g_frame / 3) % 4 == 2);
        }
        if (g_cal.active && (now / 3000) % 2) {
            textRow(2, "calibrating");
        } else {
            formatDuration(buf, sizeof buf, trackedSeconds());
            textRow(2, buf);
        }
        const uint32_t hint = (now / 4000) % 3;
        textRow(3, hint == 0 ? "@ pause" : (hint == 1 ? "hold << >>" : "to nudge"));
    } else {
        textRow(0, "Paused");
        if (g_moon) {
            drawMoonIcon(58, 5, 4);
        } else {
            gui::drawStar(oled, 58, 4, (g_frame / 5) % 6 == 0);
        }
        textRow(1, "Ready when");
        textRow(2, "you are!");
        textRow(3, (now / 4000) % 2 ? "tap >>: more" : "@ start");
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

// ---------------------------------------------------------------------------------------
// Phone app: a small web server. The page (web_page.h) polls /api/status once a second and
// sends button presses to /api/cmd, which runs the same commands as the console.
WebServer web(80);

String jsonEscape(const String &s)
{
    String out;
    for (size_t i = 0; i < s.length(); i++) {
        const char c = s[i];
        if (c == '"' || c == '\\') out += '\\';
        if (c >= 0x20) out += c;
    }
    return out;
}

String statusJson()
{
    char buf[1600];
    const bool fault = g_faultShown || !g_driverOk;
    const double calT = g_cal.active ? calElapsedS() : g_cal.elapsedS;
    snprintf(buf, sizeof buf,
             "{\"tracking\":%s,\"enabled\":%s,\"moon\":%s,\"planet\":\"%s\",\"planet_factor\":%.7f,\"dir\":%d,\"speed\":%u,\"nudge\":%.2f,"
             "\"tracked_s\":%lu,\"fault\":%s,\"driver_ok\":%s,\"skips\":%lu,\"enc_ok\":%s,"
             "\"cal\":{\"active\":%s,\"elapsed_s\":%.0f,\"nudge_arcsec\":%.1f,\"has_result\":%s,"
             "\"ppm\":%.2f,\"pm10\":%.1f,\"note\":\"%s\"},"
             "\"cfg\":{\"teeth\":%.0f,\"starts\":%.0f,\"belt\":%.4g,\"motor\":%.0f,\"microsteps\":%u,"
             "\"trim\":%.2f,\"current_ma\":%u,\"actual_ma\":%u,\"min_ma\":%u,\"max_ma\":%u,\"high_torque\":%s,\"hot\":%s,\"trim_warn\":%.0f},"
             "\"rate\":{\"steps_per_rev\":%.0f,\"sidereal_hz\":%.6f,\"lunar_factor\":%.6f,"
             "\"arcsec_per_step\":%.5f,\"max_x\":%.1f},"
             "\"net\":{\"hotspot\":%s,\"ip\":\"%s\",\"host\":\"%s\"},\"ra_err\":%.1f,\"uptime_s\":%lu,"
             "\"build\":\"%s %s\"}",
             g_tracking ? "true" : "false", g_enabled ? "true" : "false", g_moon ? "true" : "false",
             g_planet, g_planetFactor, g_trackSign, g_slewIndex, g_slewNow, static_cast<unsigned long>(trackedSeconds()),
             fault ? "true" : "false", g_driverOk ? "true" : "false",
             static_cast<unsigned long>(g_skips), g_encNoMagnet ? "false" : "true",
             g_cal.active ? "true" : "false", calT, g_cal.active ? calNudgeArcsec() : 0.0,
             g_cal.hasResult ? "true" : "false", g_cal.ppm, g_cal.plusMinus, jsonEscape(g_cal.note).c_str(),
             g_gear.teeth, g_gear.starts, g_gear.belt, g_gear.motorSteps, MICROSTEPS, g_trimPpm,
             g_runCurrentMa, g_actualCurrentMa, MIN_CURRENT_MA, MAX_CURRENT_MA,
             g_highTorque ? "true" : "false", g_driverHot ? "true" : "false",
             TRIM_WARN_PPM, g_stepsPerRaRev, g_siderealHz, LUNAR_FACTOR,
             arcsecPerMicrostep(), maxMultiplier(), OtaSupport::hotspotActive() ? "true" : "false",
             OtaSupport::ipAddress().c_str(), OTA_HOSTNAME, raErrorArcsec(),
             static_cast<unsigned long>(millis() / 1000),
             __DATE__, __TIME__);
    return String(buf);
}

void sendJson(int code, const String &body)
{
    web.sendHeader("Cache-Control", "no-store");
    web.send(code, "application/json", body);
}

void webTask(void *)
{
    while (!OtaSupport::ready()) {
        vTaskDelay(pdMS_TO_TICKS(500));
    }
    web.on("/", HTTP_GET, []() {
        web.sendHeader("Cache-Control", "no-cache");
        web.send_P(200, "text/html; charset=utf-8", WEB_PAGE);
    });
    web.on("/icon.png", HTTP_GET, []() {
        web.sendHeader("Cache-Control", "max-age=604800");
        web.send_P(200, "image/png", reinterpret_cast<const char *>(WEB_ICON_PNG), sizeof WEB_ICON_PNG);
    });
    web.on("/api/status", HTTP_GET, []() {
        String body;
        {
            StateLock lock(2000);
            if (!lock.ok) {
                sendJson(503, "{\"ok\":false,\"msg\":\"busy\"}");
                return;
            }
            body = statusJson();
        }
        sendJson(200, body);
    });
    web.on("/api/cmd", HTTP_POST, []() {
        String msg;
        bool ok;
        {
            StateLock lock(2000);
            if (!lock.ok) {
                sendJson(503, "{\"ok\":false,\"msg\":\"The tracker is busy, try again\"}");
                return;
            }
            ok = doCommand(web.arg("c"), msg);
        }
        sendJson(ok ? 200 : 400, String("{\"ok\":") + (ok ? "true" : "false") + ",\"msg\":\"" + jsonEscape(msg) + "\"}");
    });
    web.onNotFound([]() {
        web.sendHeader("Location", "/");
        web.send(302, "text/plain", "");
    });
    web.begin();
    MDNS.addService("http", "tcp", 80);
    Console.printf("[web] phone app at http://%s/ (or http://%s.local/)\r\n", OtaSupport::ipAddress().c_str(),
                   OTA_HOSTNAME);
    for (;;) {
        web.handleClient();
        vTaskDelay(pdMS_TO_TICKS(2));
    }
}

// ---------------------------------------------------------------------------------------
void uiTask(void *)
{
    String line;
    uint32_t lastOled = 0, lastWatch = 0, lastFault = 0, lastRamp = millis(), lastOledCheck = 0;
    bool faultReported = false;

    // Start-up animation; any button skips it
    gui::playSplash(oled, []() {
        return digitalRead(BTN_LEFT) == LOW || digitalRead(BTN_ENTER) == LOW ||
               digitalRead(BTN_RIGHT) == LOW;
    });
    oled.setFont(u8g2_font_5x8_tf);
    // Don't let the press that skipped the splash also act as a click
    while (digitalRead(BTN_LEFT) == LOW || digitalRead(BTN_ENTER) == LOW ||
           digitalRead(BTN_RIGHT) == LOW) {
        vTaskDelay(pdMS_TO_TICKS(10));
    }
    g_lastTouchMs = millis();
    lastRamp = millis();

    for (;;) {
        {
            StateLock lock(1000);
            updateEncoder();
            checkSkips();
            btnLeft.tick();
            btnEnter.tick();
            btnRight.tick();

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
            // Phone nudge dead-man: stop if the phone stops asking (lost Wi-Fi, page closed)
            if (g_webNudging && static_cast<int32_t>(now - g_webNudgeUntil) > 0) {
                g_webNudging = false;
                g_slewTarget = 0.0f;
            }
            // Ramp the slew component toward its target
            const float dt = (now - lastRamp) * 1e-3f;
            lastRamp = now;
            if (g_slewNow != g_slewTarget) {
                const float step = RAMP_X_PER_S * dt;
                g_slewNow = g_slewNow < g_slewTarget ? min(g_slewNow + step, g_slewTarget)
                                                     : max(g_slewNow - step, g_slewTarget);
                applyRate();
            }
            releaseWhenIdle();

            if (now - lastOled >= 100) {
                if (g_page >= 0 && now > g_pageUntil) {
                    g_page = PAGE_NONE;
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
                g_driverHot = driver.otpw();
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

    g_lock = xSemaphoreCreateRecursiveMutex();

    Serial.begin(115200);
    delay(200);
    Console.println("\nGemma's Telescope Tracker (Phase 3 sidereal tracking firmware)");
    OtaSupport::begin();
    OtaSupport::onUpdateStart([]() { g_running = false; });

    TmcSerial.begin(115200, SERIAL_8N1, TMC_RX, TMC_TX);
    delay(50);
    g_prefs.begin("tracker", false);
    loadSettings();  // before the driver, which needs the saved motor current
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
        g_page = PAGE_NONE;
        setTracking(!g_tracking);
    });
    // << tap: change nudge speed
    btnLeft.attachClick([]() {
        if (touch()) return;
        g_page = PAGE_NONE;
        g_slewIndex = (g_slewIndex + 1) % NUM_SPEEDS;
        g_toastUntil = millis() + 2000;
        Console.printf("slew N = x%.0f (%s)\r\n", SLEW_STEPS[g_slewIndex], SPEED_NAMES[g_slewIndex]);
    });
    // >> tap: next page (Stars/Moon, Phone, Direction, tips)
    btnRight.attachClick([]() {
        if (touch()) return;
        g_page = (g_page + 1) % NUM_PAGES;
        g_pageUntil = millis() + (g_page >= PAGE_TIP1 ? 10000 : (g_page == PAGE_PHONE ? 30000 : 20000));
    });
    // Hold << / >>: nudge that way (switches the motor on if needed)
    btnLeft.attachLongPressStart([]() {
        if (touch()) return;
        g_page = PAGE_NONE;
        if (!g_enabled) setEnabled(true);
        if (g_enabled) g_slewTarget = nudgeRate(-1);  // << button
    });
    btnRight.attachLongPressStart([]() {
        if (touch()) return;
        g_page = PAGE_NONE;
        if (!g_enabled) setEnabled(true);
        if (g_enabled) g_slewTarget = nudgeRate(1);  // >> button
    });
    btnLeft.attachLongPressStop([]() { g_slewTarget = 0.0f; });
    btnRight.attachLongPressStop([]() { g_slewTarget = 0.0f; });
    // Hold B on a settings page: change it (ignored elsewhere)
    btnEnter.attachLongPressStart([]() {
        if (touch()) return;
        if (g_page == PAGE_TARGET) {
            setMoon(!g_moon);
        } else if (g_page == PAGE_DIRECTION) {
            setTrackSign(-g_trackSign);
        } else {
            return;
        }
        g_savedUntil = millis() + 2500;
        g_pageUntil = millis() + 20000;
    });
    btnEnter.setPressMs(800);
    btnLeft.setPressMs(400);
    btnRight.setPressMs(400);

    // 80 MHz APB / 80 = 1 MHz timer clock; alarm every 25 counts = 40 kHz.
    // IRAM interrupt so stepping continues while flash is busy.
    stepTimer = timerBegin(0, 80, true);
    timerAttachInterruptFlag(stepTimer, &onTick, false, ESP_INTR_FLAG_IRAM);
    timerAlarmWrite(stepTimer, 1000000 / TICK_HZ, true);
    timerAlarmEnable(stepTimer);

    if (g_driverOk) {
        printRate();
    }
    Console.println("driver OFF. \"track\" (or B) starts tracking. \"help\" for commands.");

    xTaskCreatePinnedToCore(uiTask, "ui", 8192, nullptr, 1, nullptr, 1);
    xTaskCreatePinnedToCore(webTask, "web", 8192, nullptr, 1, nullptr, 0);
}

void loop() { vTaskDelay(pdMS_TO_TICKS(1000)); }
