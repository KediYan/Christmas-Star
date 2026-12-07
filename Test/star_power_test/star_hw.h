// star_hw.h: Christmas Star base board pins and the Section 6 firmware rules
// from star_hardware_prompt.md. Every LED frame must go through star::sendFrame().
//
// Library: FastLED 3.10.3 on esp32 core 3.3.10. On the ESP32-S3, FastLED's RMT
// driver sends frames in the background, so this layer waits for each frame to
// finish (kFrameWaitUs) before sending the next one or cutting LED power.
#pragma once

#include <Arduino.h>
#include <FastLED.h>

namespace star {

// ---- Pins (Section 5) ----
constexpr uint8_t kPinLedData = 9;            // D10: LED data. FastLED owns it after its first frame.
constexpr uint8_t kPinLedEn = 8;              // D9: HIGH = LED power on (100 kOhm pull-down on the base)
constexpr uint8_t kPinVbusSense = 7;          // D8: ADC1 channel 6, reads VBUS / 2
constexpr uint8_t kPinLedFault = 1;           // D0: LOW = U1 fault (10 kOhm pull-up on the base)
constexpr uint8_t kPinUserLed = LED_BUILTIN;  // GPIO21 on the XIAO, LOW = on

// ---- LEDs (Sections 2 and 3) ----
constexpr uint16_t kLedCount = 150;
constexpr EOrder kColorOrder = GRB;  // Section 3. Test step 3 confirms it on the real board.

// ---- Rule 1: current cap ----
constexpr uint32_t kCapSum = 22950;  // max sum of R + G + B over all LEDs, about 1.155 A
constexpr uint32_t kDarkMa = 75;     // 150 LEDs x 0.5 mA, powered but dark
constexpr uint32_t kChannelMa = 12;  // one color channel at 255

// ---- Timing (approved in the Task 1 plan) ----
constexpr uint32_t kPowerOnWaitMs = 50;   // after LED_EN HIGH, before the first frame
constexpr uint32_t kFrameWaitUs = 10000;  // after each show(); one frame takes about 4.8 ms

// The frame buffer. Write colors here, then call sendFrame().
extern CRGB leds[kLedCount];

// Call first in setup(): LED_EN LOW, LED_DATA LOW, FastLED setup, fault interrupt.
void begin();

// Rule 1 self-test on a scratch buffer. Sends nothing; prints the result.
bool capSelfTest();

// Rule 2: LED_EN HIGH, wait kPowerOnWaitMs while watching LED_FAULT, then an all-off frame.
// Returns false, with LED power off, if LED_FAULT is or goes LOW.
bool ledPowerOn();

// Rule 3: all-off frame, wait until it has finished, then LED_EN LOW. Safe to call any time.
void ledPowerOff();

// True after ledPowerOn() succeeded, until ledPowerOff() or a fault.
bool ledPowerIsOn();

// millis() when LED_EN last went HIGH.
uint32_t ledEnHighAtMs();

// Rule 1: if leds[] is over the cap, scales it down in place, then sends it.
// Returns false and sends nothing if LED power is off or a fault is latched.
bool sendFrame();

// Sum of R + G + B over leds[], and the rule 1 current estimate for a sum.
uint32_t frameSum();
uint32_t estimateMa(uint32_t sum);

// Rule 4. Call on every loop. Returns true once, when it latches a new fault; by then
// it has blanked the LEDs, set LED_EN LOW and printed a report. Never retries.
bool serviceFault();
bool faultLatched();
bool faultPinHigh();  // raw LED_FAULT level

// Rule 5: VBUS in millivolts (16 calibrated readings averaged, times 2).
uint32_t readVbusMv();

// Byte i (0..2) of color c as it goes out on the data wire, in kColorOrder.
uint8_t wireByte(const CRGB& c, uint8_t i);

// kColorOrder as text, e.g. "GRB".
const char* colorOrderName();

}  // namespace star
