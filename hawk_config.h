/*
 * Copyright (c) 2026 Alexander Fuchs / Bits Und Bolts
 * Licensed under the MIT License.
 */

// =============================================================================
// HAWK 370 — board configuration shared by every module
// =============================================================================

#pragma once

#include <Arduino.h>
#include "driver/gpio.h"
#include "hal/adc_types.h"

#define HAWK_FIRMWARE_VERSION "1.1"

// ── STPCLK# drive ────────────────────────────────────────────────────────────
// GPIO7 drives the gate of the onboard 2N7002; its drain pulls STPCLK# to VSS.
// Gate high -> FET on -> STPCLK# asserted -> CPU in Stop Grant.
// A 10k gate-to-VSS resistor on the PCB keeps the FET off while the ESP32 is
// in reset, in the bootloader, in USB download mode or not fitted at all.
static const gpio_num_t STPCLK_GPIO = GPIO_NUM_7;

// Set to true only for a board whose driver stage inverts (gate low = assert).
// All firmware logic works in logical levels (see hawk_pattern.h) and this one
// flag flips the pad for the RMT pattern AND for every static level.
static const bool STPCLK_INVERTED = false;

// ── Rail sense (verified on the PCB) ─────────────────────────────────────────
// GPIO0 = ADC1 channel 0 = VCORE (VCC), GPIO1 = ADC1 channel 1 = VTT.
// Both through 10k/10k dividers with 100nF, so the pin sees half the rail.
static const adc_channel_t VCORE_ADC_CHANNEL = ADC_CHANNEL_0;   // GPIO0
static const adc_channel_t VTT_ADC_CHANNEL   = ADC_CHANNEL_1;   // GPIO1
static const float         RAIL_DIVIDER_RATIO = 2.0f;

// ── RESET# sense (optional bodge wire, verified levels: 1.5 V run, 0.2 V reset)
// GPIO3 = ADC1 channel 3 listens to the CPU's RESET# through a 10k series
// resistor, so a PC reset puts the throttle back to full speed (a very low
// speed would otherwise survive the reset and the BIOS may not POST).
//   RESET# --10k-- GPIO3   (resistor at the RESET# end of the wire)
// The pin is only ever an analog input with the internal pull-down on: it can
// pull RESET# down by a few mV, never up. Even a firmware fault driving the pin
// at 3.3 V could raise RESET# by only ~13 mV through the 10k and the board's
// 75R termination. The pull-down also makes an unconnected pin read 0 V, so
// the feature arms only after it has seen a running CPU ("not fitted" until then).
// With the pull-down (~45k) the pin sees ~80% of RESET#: ~1.2 V running at
// VTT 1.5 V (~1.0 V at 1.25 V), ~0.16 V in reset.
static const gpio_num_t    RESET_SENSE_GPIO        = GPIO_NUM_3;
static const adc_channel_t RESET_SENSE_ADC_CHANNEL = ADC_CHANNEL_3;   // GPIO3
static const int           RESET_ASSERT_MV         = 500;   // pin below this -> RESET# asserted
static const int           RESET_RELEASE_MV        = 700;   // pin above this -> CPU running

// ── Network identity ─────────────────────────────────────────────────────────
static const char* const HAWK_HOSTNAME    = "hawk370";
static const char* const HAWK_AP_SSID     = "HAWK370-Setup";
static const char* const HAWK_AP_PASSWORD = "hawk370setup";
static const char* const HAWK_OBFUSCATION_KEY = "bitsundbolts";   // matches setup.html
