/*
 * Copyright (c) 2026 Alexander Fuchs / Bits Und Bolts
 * Licensed under the MIT License.
 */

// =============================================================================
// HAWK 370 — PC reset sense
//
// Signal path (see hawk_config.h): RESET# --10k-- GPIO3, internal pull-down.
// The pin is an analog input and nothing else: it is never configured as an
// output, so the ESP32 cannot drive RESET#.
//
// Sampling
//   A task reads ADC1 channel 3 every millisecond (the RTOS tick). The levels
//   are far apart (pin ~1.2 V running, ~0.16 V in reset), so two thresholds
//   with a gap between them and two samples in a row are plenty of filtering.
//   A reset button press is seen within ~2 ms, while the CPU is still held in
//   reset, and the throttle is back at full speed before the BIOS starts.
//   Pulses shorter than ~2 ms (some software-triggered resets) can be missed.
//
// Arming
//   Without the wire the pull-down reads 0 V, which looks like a reset held
//   forever. The sense therefore only arms after it has seen a running CPU
//   for ARM_SAMPLES in a row; until then nothing is counted or changed.
//
// ADC sharing
//   hawk_rails.cpp owns ADC1 and reads it from loop(). The task has the higher
//   priority, so it never finds the unit busy except when it interrupts a
//   rails read; that sample is simply skipped.
// =============================================================================

#include "hawk_reset.h"
#include "hawk_config.h"
#include "hawk_rails.h"
#include "hawk_throttle.h"

#include <Preferences.h>
#include <atomic>
#include "driver/gpio.h"
#include "esp_adc/adc_oneshot.h"
#include "esp_adc/adc_cali.h"
#include "esp_adc/adc_cali_scheme.h"

static const char*       NVS_NAMESPACE   = "resetsense";
static const adc_atten_t SENSE_ATTEN     = ADC_ATTEN_DB_12;   // 0 .. ~2.5 V on the C3
static const uint8_t     CONFIRM_SAMPLES = 2;                 // ~2 ms in a row
static const uint16_t    ARM_SAMPLES     = 100;               // CPU seen running ~100 ms -> armed
static const UBaseType_t TASK_PRIORITY   = 11;                // above AsyncTCP (10), below lwIP / Wi-Fi
static const uint32_t    TASK_STACK      = 3072;

static adc_oneshot_unit_handle_t adcUnit = nullptr;
static adc_cali_handle_t         cali    = nullptr;

// ── Written by the sampling task ─────────────────────────────────────────────
static std::atomic<bool>     armed{false};
static std::atomic<bool>     asserted{false};
static std::atomic<uint32_t> assertedAtMs{0};
static std::atomic<uint32_t> eventSeq{0};     // bumps on every armed assertion
static std::atomic<int>      senseMv{-1};

// ── Written by loop() / web handlers ─────────────────────────────────────────
static std::atomic<bool>     autoFull{true};
static std::atomic<bool>     savePending{false};
static std::atomic<uint32_t> count{0};
static std::atomic<uint32_t> lastAtMs{0};
static std::atomic<bool>     lastRestored{false};
static std::atomic<uint32_t> version{1};

static bool     begun      = false;
static uint32_t handledSeq = 0;
static bool     shownArmed = false;
static bool     shownAsserted = false;

static int readSenseMv() {
  int raw = 0;
  if (adc_oneshot_read(adcUnit, RESET_SENSE_ADC_CHANNEL, &raw) != ESP_OK) return -1;   // unit busy: skip
  int mv = 0;
  if (cali && adc_cali_raw_to_voltage(cali, raw, &mv) == ESP_OK) return mv;
  return raw * 2500 / 4095;   // uncalibrated estimate; the thresholds have plenty of margin
}

static void senseTask(void*) {
  uint8_t  lowRun = 0, highRun = 0;
  uint16_t armRun = 0;
  for (;;) {
    const int mv = readSenseMv();
    if (mv >= 0) {
      senseMv = mv;
      if (mv < RESET_ASSERT_MV)       { highRun = 0; if (lowRun  < 255) lowRun++; }
      else if (mv > RESET_RELEASE_MV) { lowRun  = 0; if (highRun < 255) highRun++; }
      else                            { lowRun = highRun = 0; }   // between the thresholds: an edge in progress

      if (!asserted && lowRun >= CONFIRM_SAMPLES) {
        assertedAtMs = millis();
        asserted     = true;
        if (armed) eventSeq++;
      } else if (asserted && highRun >= CONFIRM_SAMPLES) {
        asserted = false;
      }

      if (!armed) {
        armRun = (!asserted && mv > RESET_RELEASE_MV) ? (uint16_t) (armRun + 1) : 0;
        if (armRun >= ARM_SAMPLES) armed = true;
      }
    }
    vTaskDelay(1);
  }
}

// ── Public API ───────────────────────────────────────────────────────────────

bool resetSenseBegin() {
  Preferences prefs;
  prefs.begin(NVS_NAMESPACE, false);
  autoFull = prefs.getBool("autoFull", true);
  prefs.end();

  adcUnit = railsAdcUnit();
  if (!adcUnit) {
    Serial.println("[RESET] ADC1 unavailable, RESET# sense off");
    return false;
  }
  adc_oneshot_chan_cfg_t chCfg = {};
  chCfg.atten    = SENSE_ATTEN;
  chCfg.bitwidth = ADC_BITWIDTH_12;
  esp_err_t e = adc_oneshot_config_channel(adcUnit, RESET_SENSE_ADC_CHANNEL, &chCfg);
  if (e != ESP_OK) {
    Serial.printf("[RESET] adc_oneshot_config_channel: %s\n", esp_err_to_name(e));
    return false;
  }
  // Analog input only. The pull-down can only pull RESET# lower (by a few mV
  // through the 10k); it makes an unconnected pin read 0 V.
  gpio_pullup_dis(RESET_SENSE_GPIO);
  gpio_pulldown_en(RESET_SENSE_GPIO);

  adc_cali_curve_fitting_config_t c = {};
  c.unit_id  = ADC_UNIT_1;
  c.chan     = RESET_SENSE_ADC_CHANNEL;
  c.atten    = SENSE_ATTEN;
  c.bitwidth = ADC_BITWIDTH_12;
  if (adc_cali_create_scheme_curve_fitting(&c, &cali) != ESP_OK) cali = nullptr;

  if (xTaskCreate(senseTask, "resetsense", TASK_STACK, nullptr, TASK_PRIORITY, nullptr) != pdPASS) {
    Serial.println("[RESET] could not start the sampling task, RESET# sense off");
    return false;
  }
  begun = true;
  Serial.printf("[RESET] Listening to RESET# on GPIO%d, full speed on PC reset: %s\n",
                (int) RESET_SENSE_GPIO, autoFull.load() ? "on" : "off");
  return true;
}

void resetSenseTick() {
  if (savePending.exchange(false)) {
    Preferences prefs;
    prefs.begin(NVS_NAMESPACE, false);
    prefs.putBool("autoFull", autoFull.load());
    prefs.end();
  }
  if (!begun) return;

  bool changed = false;

  const uint32_t seq = eventSeq.load();
  if (seq != handledSeq) {
    handledSeq = seq;
    bool restored = false;
    if (autoFull.load()) {
      const ThrottleState s = throttleGetState();
      if (s.requestedPercent < 100.0f) {
        throttleRequestSpeed(100.0f);   // applied by throttleTick() in this same loop pass
        restored = true;
      }
    }
    lastRestored = restored;
    lastAtMs     = millis();
    count++;
    changed = true;
    Serial.printf("[RESET] PC reset #%u%s\n", (unsigned) count.load(), restored ? " -> full speed" : "");
  }

  const bool a = armed.load();
  const bool r = a && asserted.load();
  if (a != shownArmed) {
    shownArmed = a;
    changed = true;
    if (a) Serial.println("[RESET] RESET# sense armed (CPU running)");
  }
  if (r != shownAsserted) {
    shownAsserted = r;
    changed = true;
  }

  if (changed) version++;
}

ResetSenseState resetSenseGet() {
  ResetSenseState s;
  s.fitted       = armed.load();
  s.asserted     = s.fitted && asserted.load();
  s.heldMs       = s.asserted ? (uint32_t) (millis() - assertedAtMs.load()) : 0;
  s.count        = count.load();
  s.agoMs        = s.count ? (uint32_t) (millis() - lastAtMs.load()) : UINT32_MAX;
  s.lastRestored = lastRestored.load();
  s.autoFull     = autoFull.load();
  s.senseMv      = senseMv.load();
  return s;
}

uint32_t resetSenseVersion() {
  return version.load();
}

void resetSenseSetAutoFull(bool on) {
  if (autoFull.exchange(on) != on) {
    savePending = true;
    version++;
  }
}
