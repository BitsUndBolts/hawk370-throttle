/*
 * Copyright (c) 2026 Alexander Fuchs / Bits Und Bolts
 * Licensed under the MIT License.
 */

// =============================================================================
// HAWK 370 — PC reset sense (RESET# on GPIO3 / ADC1 channel 3, optional wire)
//
// Watches the CPU's RESET# so a press of the PC's reset button puts the
// throttle back to full speed. Without that, a very low speed survives the
// reset and the BIOS may not get through POST.
//
// The sense arms itself: it only reacts after it has seen a running CPU, so a
// board without the wire simply reports "not fitted" and nothing changes.
//
// Threading: a small task samples the pin every millisecond and only records
// what it sees. The throttle request and NVS work happen in resetSenseTick()
// from loop().
// =============================================================================

#pragma once

#include <Arduino.h>

struct ResetSenseState {
  bool     fitted;        // a running CPU has been seen on the pin since boot
  bool     asserted;      // RESET# is asserted right now
  uint32_t heldMs;        // how long it has been asserted (0 while running)
  uint32_t count;         // PC resets seen since the ESP32 started
  uint32_t agoMs;         // time since the last one (UINT32_MAX = none yet)
  bool     lastRestored;  // the last one put the throttle back to full speed
  bool     autoFull;      // setting: full speed on PC reset (default on)
  int      senseMv;       // voltage on GPIO3 (-1 = not sampled)
};

// After railsBegin(): shares its ADC unit. Starts the sampling task.
bool resetSenseBegin();

// From loop(), before throttleTick(), so a reset is applied in the same pass.
void resetSenseTick();

ResetSenseState resetSenseGet();
uint32_t        resetSenseVersion();              // bumps on every visible change
void            resetSenseSetAutoFull(bool on);   // thread-safe, persisted from loop()
