// star_hw.cpp: see star_hw.h. Section numbers refer to star_hardware_prompt.md.
#include "star_hw.h"

namespace star {

CRGB leds[kLedCount];

namespace {

volatile bool gFaultEdge = false;  // set by the LED_FAULT interrupt
bool gFaultLatched = false;        // stays true until reboot (rule 4: no automatic retry)
bool gEnHigh = false;              // LED_EN pin level
bool gPowerOn = false;             // power-on order finished, frames allowed
uint32_t gEnHighAtMs = 0;
uint32_t gLastShowUs = 0;          // micros() at the last FastLED.show()
bool gShownOnce = false;
uint32_t gLastCapWarnMs = 0;

void ARDUINO_ISR_ATTR onFaultIsr() {
  gFaultEdge = true;
}

// FastLED.show() returns while the frame is still going out (about 4.8 ms), and the
// next show() overwrites the driver's buffer before waiting for it. So never call
// show() or cut LED power until kFrameWaitUs have passed since the last show().
void waitFrameDone() {
  if (!gShownOnce) return;
  while ((uint32_t)(micros() - gLastShowUs) < kFrameWaitUs) {
    delay(1);
  }
}

// The only place that calls FastLED.show(). Callers make sure LED_EN is HIGH.
void showRaw() {
  waitFrameDone();
  FastLED.show();
  gLastShowUs = micros();
  gShownOnce = true;
}

uint32_t sumOf(const CRGB* buf, uint16_t n) {
  uint32_t s = 0;
  for (uint16_t i = 0; i < n; i++) {
    s += (uint32_t)buf[i].r + buf[i].g + buf[i].b;
  }
  return s;
}

// Rule 1: scale buf so its sum is at most kCapSum. Rounds down, so the result
// can't exceed the cap. Returns the new sum.
uint32_t applyCap(CRGB* buf, uint16_t n) {
  const uint32_t sum = sumOf(buf, n);
  if (sum <= kCapSum) return sum;
  for (uint16_t i = 0; i < n; i++) {
    buf[i].r = (uint8_t)((uint32_t)buf[i].r * kCapSum / sum);
    buf[i].g = (uint8_t)((uint32_t)buf[i].g * kCapSum / sum);
    buf[i].b = (uint8_t)((uint32_t)buf[i].b * kCapSum / sum);
  }
  return sumOf(buf, n);
}

// Rules 3 and 4: blank the LEDs, wait for that frame to finish, then LED_EN LOW.
// LED_DATA then rests LOW (FastLED's RMT idles LOW), so it never feeds unpowered LEDs.
void blankAndCutPower() {
  if (gEnHigh) {
    fill_solid(leds, kLedCount, CRGB::Black);
    showRaw();
    waitFrameDone();
    digitalWrite(kPinLedEn, LOW);
    gEnHigh = false;
  }
  gPowerOn = false;
}

void latchFault(bool seenByInterrupt) {
  gFaultLatched = true;
  const bool wasOn = gEnHigh;
  const uint32_t onForMs = millis() - gEnHighAtMs;
  blankAndCutPower();
  const uint32_t vbus = readVbusMv();
  Serial.println();
  Serial.println("*** LED FAULT: LED_FAULT went LOW (U1 overcurrent, overtemperature or reverse voltage) ***");
  if (wasOn) {
    Serial.printf("    LED_EN had been HIGH for %lu ms. LEDs blanked, then LED_EN set LOW.\n",
                  (unsigned long)onForMs);
  } else {
    Serial.println("    LED power was already off (LED_EN LOW).");
  }
  Serial.printf("    VBUS now %.2f V. LED_FAULT now %s. Caught by %s.\n", vbus / 1000.0f,
                faultPinHigh() ? "HIGH" : "LOW", seenByInterrupt ? "the interrupt" : "polling");
  Serial.println("    Not retrying. LED power stays off until a reboot (RESET, replug USB, or type reboot).");
}

}  // namespace

void begin() {
  // LED_EN first. The 100 kOhm pull-down has held it LOW since reset; now drive it LOW.
  pinMode(kPinLedEn, OUTPUT);
  digitalWrite(kPinLedEn, LOW);
  gEnHigh = false;
  gPowerOn = false;

  // LED_DATA LOW. FastLED takes this pin over at its first show(), which only happens
  // with LED power on. After that, never call pinMode() on it: on core 3.x that would
  // disconnect FastLED's RMT channel and frames would silently stop.
  pinMode(kPinLedData, OUTPUT);
  digitalWrite(kPinLedData, LOW);

  pinMode(kPinLedFault, INPUT);  // the 10 kOhm pull-up is on the base
  pinMode(kPinUserLed, OUTPUT);
  digitalWrite(kPinUserLed, HIGH);  // user LED off
  analogSetPinAttenuation(kPinVbusSense, ADC_11db);  // full scale about 3.1 V at the pin

  fill_solid(leds, kLedCount, CRGB::Black);
  FastLED.addLeds<WS2812B, kPinLedData, kColorOrder>(leds, kLedCount);
  // Send exactly what is in leds[]: no global brightness, dithering or color correction,
  // so the rule 1 sum is computed on the values actually sent.
  FastLED.setBrightness(255);
  FastLED.setDither(DISABLE_DITHER);
  FastLED.setCorrection(UncorrectedColor);
  FastLED.setTemperature(UncorrectedTemperature);
  // FastLED's own power limiter is not used: its LED model is fixed at 16/11/15 mA per
  // color and 1 mA dark, not this LED's 12 mA, so rule 1 is enforced in sendFrame().

  attachInterrupt(digitalPinToInterrupt(kPinLedFault), onFaultIsr, FALLING);
}

bool capSelfTest() {
  CRGB buf[kLedCount];
  bool ok = true;

  // All white at 255: sum 114,750 must scale to exactly the cap (255 * 22950 / 114750 = 51).
  fill_solid(buf, kLedCount, CRGB(255, 255, 255));
  const uint32_t fullWhite = applyCap(buf, kLedCount);
  ok = ok && fullWhite == kCapSum && buf[0] == CRGB(51, 51, 51) && buf[kLedCount - 1] == CRGB(51, 51, 51);

  // Uneven colors: at or under the cap, losing less than 1 per channel to rounding.
  for (uint16_t i = 0; i < kLedCount; i++) {
    buf[i] = CRGB(255, (uint8_t)(i * 7), (uint8_t)(255 - i));
  }
  const uint32_t uneven = applyCap(buf, kLedCount);
  ok = ok && uneven <= kCapSum && uneven > kCapSum - 3 * kLedCount;

  // Exactly at the cap, and under it: unchanged.
  fill_solid(buf, kLedCount, CRGB(51, 51, 51));
  ok = ok && applyCap(buf, kLedCount) == kCapSum && buf[0] == CRGB(51, 51, 51);
  fill_solid(buf, kLedCount, CRGB(24, 0, 0));
  ok = ok && applyCap(buf, kLedCount) == 24UL * kLedCount && buf[0] == CRGB(24, 0, 0);

  ok = ok && estimateMa(kCapSum) == 1155;

  Serial.printf("Cap self-test %s: an all-255 white frame scales to sum %lu = %lu mA est.\n",
                ok ? "OK" : "FAILED", (unsigned long)fullWhite, (unsigned long)estimateMa(fullWhite));
  return ok;
}

bool ledPowerOn() {
  if (gPowerOn) return true;
  serviceFault();
  if (gFaultLatched) return false;  // includes LED_FAULT already LOW: latched and reported

  // Rule 2: LED_EN and LED_DATA are LOW here (begin() and ledPowerOff() leave them LOW).
  digitalWrite(kPinLedEn, HIGH);
  gEnHigh = true;
  gEnHighAtMs = millis();
  while (millis() - gEnHighAtMs < kPowerOnWaitMs) {
    if (serviceFault()) return false;  // already blanked, LED_EN LOW and reported
    delay(1);
  }
  gPowerOn = true;
  fill_solid(leds, kLedCount, CRGB::Black);
  showRaw();  // the all-off frame
  serviceFault();
  return !gFaultLatched;
}

void ledPowerOff() {
  blankAndCutPower();
}

bool ledPowerIsOn() {
  return gPowerOn;
}

uint32_t ledEnHighAtMs() {
  return gEnHighAtMs;
}

bool sendFrame() {
  waitFrameDone();
  serviceFault();
  if (gFaultLatched || !gPowerOn) return false;

  const uint32_t before = sumOf(leds, kLedCount);
  if (before > kCapSum) {
    const uint32_t after = applyCap(leds, kLedCount);
    const uint32_t now = millis();
    if (gLastCapWarnMs == 0 || now - gLastCapWarnMs >= 1000) {
      gLastCapWarnMs = now;
      Serial.printf("[cap] frame sum %lu is over %lu: scaled to %lu (%lu mA est.)\n", (unsigned long)before,
                    (unsigned long)kCapSum, (unsigned long)after, (unsigned long)estimateMa(after));
    }
  }
  showRaw();
  return true;
}

uint32_t frameSum() {
  return sumOf(leds, kLedCount);
}

uint32_t estimateMa(uint32_t sum) {
  return kDarkMa + (kChannelMa * sum + 127) / 255;
}

bool serviceFault() {
  if (gFaultLatched) return false;
  const bool edge = gFaultEdge;
  if (!edge && digitalRead(kPinLedFault) == HIGH) return false;
  latchFault(edge);
  return true;
}

bool faultLatched() {
  return gFaultLatched;
}

bool faultPinHigh() {
  return digitalRead(kPinLedFault) == HIGH;
}

uint32_t readVbusMv() {
  uint32_t acc = 0;
  for (uint8_t i = 0; i < 16; i++) {
    acc += analogReadMilliVolts(kPinVbusSense);
  }
  return (acc * 2 + 8) / 16;  // average of 16, times 2 for the 100k/100k divider
}

uint8_t wireByte(const CRGB& c, uint8_t i) {
  return c.raw[((uint16_t)kColorOrder >> (3 * (2 - i))) & 0x7];
}

const char* colorOrderName() {
  static char name[4] = {0};
  if (name[0] == 0) {
    for (uint8_t i = 0; i < 3; i++) {
      name[i] = "RGB"[((uint16_t)kColorOrder >> (3 * (2 - i))) & 0x7];
    }
  }
  return name;
}

}  // namespace star
