#include "profile_auto_move.h"
#include "core/safety.h"
#include "project_config.h"
#include "pico/mutex.h"
#include <Arduino.h>

// ============================================================================
// TUNING — these are the only values you should ever need to change
// ============================================================================
static constexpr float    STEPS_PER_METRE    = 6683.0f;  // 3" wheel, 8 microstep, 200 step/rev
static constexpr float    STRAFE_CORRECTION  = 1.3f;     // tune with tape measure
static constexpr float    AUTO_SPEED_PCT     = 60.0f;    // % of STEPPER_MAX_SPEED
static constexpr float    STRAFE_METRES      = 4.0f;
static constexpr float    FORWARD_METRES     = 4.0f;
static constexpr uint32_t INTER_LEG_PAUSE_MS = 500;

// ============================================================================
// INTER-CORE SHARED STATE (defined in main.cpp)
// ============================================================================
extern mutex_t        g_speedMutex;
extern volatile float g_targetSpeeds[4];
extern volatile bool  g_speedsUpdated;
extern volatile bool  g_emergencyStop;

static volatile bool s_abort = false;

// ============================================================================
// INTERNAL HELPERS
// ============================================================================

static void push_speeds(float fl, float fr, float bl, float br) {
    mutex_enter_blocking(&g_speedMutex);
    g_targetSpeeds[0] = fl;
    g_targetSpeeds[1] = fr;
    g_targetSpeeds[2] = bl;
    g_targetSpeeds[3] = br;
    g_speedsUpdated   = true;
    mutex_exit(&g_speedMutex);
}

static void push_stop() {
    push_speeds(0, 0, 0, 0);
}

// Blocks for `ms` ms, feeding the watchdog, watching for abort/e-stop.
// Returns true if the full duration elapsed, false if cut short.
static bool safe_delay(uint32_t ms) {
    uint32_t start = millis();
    while (millis() - start < ms) {
        safety_feed();
        if (s_abort || g_emergencyStop) return false;
        delay(5);
    }
    return true;
}

static bool run_leg(float fl, float fr, float bl, float br, uint32_t duration_ms) {
    push_speeds(fl, fr, bl, br);
    bool ok = safe_delay(duration_ms);
    push_stop();
    return ok;
}

// ============================================================================
// PUBLIC API
// ============================================================================

void auto_move_abort() {
    s_abort = true;
}

void auto_move_run() {
    s_abort = false;

    // -- Duration calculation -------------------------------------------------
    float    steps_per_sec = STEPPER_MAX_SPEED * (AUTO_SPEED_PCT / 100.0f);
    uint32_t strafe_ms     = (uint32_t)((STRAFE_METRES  * STEPS_PER_METRE * STRAFE_CORRECTION / steps_per_sec) * 1000.0f);
    uint32_t forward_ms    = (uint32_t)((FORWARD_METRES * STEPS_PER_METRE                     / steps_per_sec) * 1000.0f);

    Serial.println("[Auto] Script start: 4m right then 4m forward");
    Serial.printf ("[Auto] Strafe leg : %u ms\n", strafe_ms);
    Serial.printf ("[Auto] Forward leg: %u ms\n", forward_ms);

    // -- Leg 1: strafe right --------------------------------------------------
    // Mecanum pure-strafe pattern (vx=+speed, vy=0, omega=0):
    //   FL=+  FR=-  BL=-  BR=+
    Serial.println("[Auto] Leg 1: strafing right...");
    if (!run_leg(+AUTO_SPEED_PCT, -AUTO_SPEED_PCT,
                 -AUTO_SPEED_PCT, +AUTO_SPEED_PCT, strafe_ms)) {
        Serial.println("[Auto] Aborted during leg 1");
        return;
    }

    // -- Pause ----------------------------------------------------------------
    Serial.println("[Auto] Pause between legs...");
    if (!safe_delay(INTER_LEG_PAUSE_MS)) {
        Serial.println("[Auto] Aborted during pause");
        return;
    }

    // -- Leg 2: forward -------------------------------------------------------
    // Mecanum pure-forward pattern (vx=0, vy=+speed, omega=0):
    //   FL=+  FR=+  BL=+  BR=+
    Serial.println("[Auto] Leg 2: driving forward...");
    if (!run_leg(+AUTO_SPEED_PCT, +AUTO_SPEED_PCT,
                 +AUTO_SPEED_PCT, +AUTO_SPEED_PCT, forward_ms)) {
        Serial.println("[Auto] Aborted during leg 2");
        return;
    }

    Serial.println("[Auto] Complete — robot at target position");
}