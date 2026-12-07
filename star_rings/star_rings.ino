// star_rings.ino: Christmas Star Task 2, rings moving inward (star_hardware_prompt.md, Section 8).
// The rings light one at a time in gold (or white, see Color below), from the outer ring to the center, each one
// crossfading into the next. After the center ring fades out, the star stays dark for a
// moment and the sweep starts again. All LED output goes through star_hw, which enforces
// the Section 6 rules. After an LED fault, LED power stays off and the XIAO's user LED
// stays on until a reboot.
//
// Board: XIAO_ESP32S3 (esp32 core 3.3.10), default options. Library: FastLED 3.10.3.
// led_map.h is generated from led_map.csv: python tools/gen_led_map.py star_rings/led_map.h
// To tune the look, change the constants below, compile and upload again.

#include <FastLED.h>
#include <math.h>

#include "led_map.h"
#include "star_hw.h"

static_assert(led_map::kLedCount == star::kLedCount, "led_map.h and star_hw.h disagree on the LED count");

// ---- Look (approved December 7, 2026) ----
// Color: keep one of these two lines active and comment out the other.
constexpr uint8_t kColorR = 184, kColorG = 134, kColorB = 11;  // gold, the printed #B8860B
// constexpr uint8_t kColorR = 110, kColorG = 110, kColorB = 110;  // white, about the same current as the gold
constexpr uint8_t kBrightnessPct = 100;  // scales the color, and so the current, in proportion
constexpr uint32_t kFadeMs = 2000;       // one crossfade from a ring to the next
constexpr uint32_t kHoldMs = 0;          // each ring rests at full this long before handing over
constexpr uint32_t kPauseMs = 1000;      // dark pause after the center ring fades out
constexpr float kGamma = 2.2f;           // makes the fades look even to the eye
constexpr uint32_t kFrameMs = 20;        // 50 frames per second

constexpr uint32_t kVbusCheckMs = 100;  // the lowest VBUS is tracked over each sweep

// One sweep is dark -> ring 1 -> ... -> ring 5 -> dark: one fade more than there are rings,
// a hold at each ring, then the pause.
constexpr uint8_t kRings = led_map::kRingCount;
constexpr uint32_t kSweepMs = (kRings + 1) * kFadeMs + kRings * kHoldMs + kPauseMs;

// The brightest frame is ring 1, the largest ring, alone at full: with gamma >= 1 a crossfade
// never draws more than the brighter of its two rings. star::sendFrame() enforces the cap anyway.
constexpr uint32_t kPeakSum = (uint32_t)led_map::kRingLen[0] * (kColorR + kColorG + kColorB) * kBrightnessPct / 100;
static_assert(kBrightnessPct <= 100, "for more light, raise the color values instead");
static_assert(kGamma >= 1.0f, "a gamma below 1 could make a crossfade brighter than one ring alone");
static_assert(kPeakSum <= star::kCapSum, "ring 1 at full would be over the rule 1 cap");

bool gRunning = false;
bool gFaultHandled = false;
bool gSerialWasOpen = false;
uint32_t gSweepStartMs = 0;
uint32_t gLastFrameMs = 0;
uint32_t gLastVbusMs = 0;
uint32_t gSweepCount = 0;
uint32_t gSweepMinMv = UINT32_MAX;  // lowest VBUS in the current sweep

// Serial input
char gLine[16];
uint8_t gLineLen = 0;
uint32_t gLastCharMs = 0;
constexpr uint32_t kLineIdleMs = 100;  // a command ends at CR or LF, or after this much silence

// ---------------------------------------------------------------- helpers

float volts(uint32_t mv) {
  return mv / 1000.0f;
}

const char* faultText() {
  return star::faultPinHigh() ? "HIGH" : "LOW";
}

void printBanner() {
  Serial.println();
  Serial.println("=== Christmas Star: rings moving inward (Task 2) ===");
  Serial.printf("Built %s %s. FastLED %d.%d.%d, color order %s.\n", __DATE__, __TIME__, FASTLED_VERSION / 1000000,
                (FASTLED_VERSION / 1000) % 1000, FASTLED_VERSION % 1000, star::colorOrderName());
  Serial.printf("Color R %u G %u B %u at %u %%. Fade %.1f s, hold %.1f s, pause %.1f s, gamma %.1f, %lu frames/s.\n",
                kColorR, kColorG, kColorB, kBrightnessPct, kFadeMs / 1000.0f, kHoldMs / 1000.0f, kPauseMs / 1000.0f,
                kGamma, (unsigned long)(1000 / kFrameMs));
  Serial.printf("One sweep takes %.1f s. Brightest frame: ring 1 at full, about %lu mA est. (cap %lu mA).\n",
                kSweepMs / 1000.0f, (unsigned long)star::estimateMa(kPeakSum),
                (unsigned long)star::estimateMa(star::kCapSum));
  const char* state = star::faultLatched() ? "FAULT LATCHED, LED power off until a reboot"
                      : gRunning           ? "running"
                                           : "stopped (type go to start again)";
  Serial.printf("State: %s | LED_FAULT %s | VBUS %.2f V\n", state, faultText(), volts(star::readVbusMv()));
  Serial.println("One line per sweep. Commands: x off | go start again | ? this text");
}

// ---------------------------------------------------------------- the animation

uint8_t scaled(uint8_t full, float duty) {
  return (uint8_t)(full * duty + 0.5f);  // duty <= 1, so this stays <= 255
}

// Light one ring (1 to kRings) in the color at a level from 0 (dark) to 1 (full). Ring 0 and
// ring kRings + 1 stand for the dark at either end of the sweep and light nothing.
void lightRing(uint8_t ring, float level) {
  if (ring < 1 || ring > kRings || level <= 0.0f) return;
  const float duty = powf(level, kGamma) * kBrightnessPct / 100.0f;
  const CRGB c(scaled(kColorR, duty), scaled(kColorG, duty), scaled(kColorB, duty));
  fill_solid(star::leds + led_map::kRingStart[ring - 1], led_map::kRingLen[ring - 1], c);
}

// Fill leds[] for time t (ms) into the sweep.
void drawSweep(uint32_t t) {
  fill_solid(star::leds, star::kLedCount, CRGB::Black);
  for (uint8_t i = 0; i <= kRings; i++) {
    // Fade i hands over from ring i to ring i + 1.
    if (t < kFadeMs) {
      const float x = (float)t / kFadeMs;
      lightRing(i, 1.0f - x);
      lightRing(i + 1, x);
      return;
    }
    t -= kFadeMs;
    if (i < kRings) {
      if (t < kHoldMs) {
        lightRing(i + 1, 1.0f);
        return;
      }
      t -= kHoldMs;
    }
  }
  // The rest of the sweep is the dark pause.
}

void endSweep() {
  gSweepCount++;
  Serial.printf("[sweep %lu] VBUS dark %.2f V, lowest %.2f V | LED_FAULT %s\n", (unsigned long)gSweepCount,
                volts(star::readVbusMv()), volts(gSweepMinMv), faultText());
  gSweepMinMv = UINT32_MAX;
}

void renderFrame(uint32_t now) {
  uint32_t t = now - gSweepStartMs;
  if (t >= kSweepMs) {
    endSweep();
    t %= kSweepMs;  // keeps the sweep period exact even after a late frame
    gSweepStartMs = now - t;
  }
  drawSweep(t);
  star::sendFrame();  // sends nothing if LED power is off or a fault is latched
}

void startAnimation() {
  if (!star::ledPowerOn()) {  // also false at once if a fault is already latched
    Serial.println("LED power stays off because of an LED fault. Check the star isn't backwards (its LEDs");
    Serial.println("must face away from the XIAO), then reboot to clear the fault: RESET or replug USB.");
    return;
  }
  const uint32_t now = millis();
  gRunning = true;
  gSweepStartMs = now;
  gLastFrameMs = now - kFrameMs;  // first frame right away
  gLastVbusMs = now - kVbusCheckMs;
  gSweepMinMv = UINT32_MAX;
  Serial.println("Running: the outer ring fades in first.");
}

void stopAnimation() {
  star::ledPowerOff();
  gRunning = false;
  Serial.println("Stopped: LEDs blanked, then LED power off. Type go to start again.");
}

// ---------------------------------------------------------------- commands

void handleCommand(const char* cmd) {
  Serial.printf("> %s\n", cmd);
  if (strcmp(cmd, "x") == 0) {
    stopAnimation();
  } else if (strcmp(cmd, "go") == 0) {
    if (gRunning) {
      Serial.println("Already running.");
    } else {
      startAnimation();
    }
  } else if (strcmp(cmd, "?") == 0) {
    printBanner();
  } else {
    Serial.printf("Unknown command '%s'. Commands: x off | go start again | ? settings and state\n", cmd);
  }
}

// Copy the finished line, trimmed and lowercased. Returns false for a blank line.
bool takeLine(char* out, size_t outSize) {
  gLine[gLineLen] = '\0';
  gLineLen = 0;
  const char* s = gLine;
  while (*s == ' ' || *s == '\t') s++;
  size_t n = strlen(s);
  while (n > 0 && (s[n - 1] == ' ' || s[n - 1] == '\t')) n--;
  if (n >= outSize) n = outSize - 1;
  for (size_t i = 0; i < n; i++) out[i] = (char)tolower((unsigned char)s[i]);
  out[n] = '\0';
  return n > 0;
}

// A command ends at CR or LF, or after kLineIdleMs of silence. Blank lines are ignored.
bool readCommand(char* out, size_t outSize) {
  while (Serial.available() > 0) {
    const int c = Serial.read();
    if (c == '\r' || c == '\n') {
      if (gLineLen > 0 && takeLine(out, outSize)) return true;
      continue;
    }
    if (gLineLen < sizeof(gLine) - 1) gLine[gLineLen++] = (char)c;
    gLastCharMs = millis();
  }
  if (gLineLen > 0 && millis() - gLastCharMs >= kLineIdleMs) return takeLine(out, outSize);
  return false;
}

// ---------------------------------------------------------------- setup and loop

void setup() {
  star::begin();  // LED_EN LOW and LED_DATA LOW before anything else
  // With the default USB mode (TinyUSB), serial output is dropped at once while no Serial
  // Monitor has the port open, so printing never holds up the animation. The settings
  // print when a Serial Monitor opens, so nothing here waits for a PC.
  Serial.begin(115200);
  startAnimation();
}

void loop() {
  star::serviceFault();
  if (star::faultLatched() && !gFaultHandled) {
    gFaultHandled = true;
    gRunning = false;
    digitalWrite(star::kPinUserLed, LOW);  // user LED on (active low): shows the fault without a PC
    Serial.println("Animation stopped by the fault. The XIAO's user LED stays on until a reboot (RESET or replug USB).");
  }

  const bool serialOpen = (bool)Serial;
  if (serialOpen && !gSerialWasOpen) printBanner();
  gSerialWasOpen = serialOpen;

  char cmd[16];
  if (readCommand(cmd, sizeof(cmd))) handleCommand(cmd);

  const uint32_t now = millis();
  if (gRunning && now - gLastVbusMs >= kVbusCheckMs) {
    gLastVbusMs = now;
    const uint32_t mv = star::readVbusMv();
    if (mv < gSweepMinMv) gSweepMinMv = mv;
  }
  if (gRunning && now - gLastFrameMs >= kFrameMs) {
    gLastFrameMs = now;
    renderFrame(now);
  }
}
