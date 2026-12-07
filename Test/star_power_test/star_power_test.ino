// star_power_test.ino: Christmas Star Task 1, the power-on test (star_hardware_prompt.md, Section 7).
// Runs test steps 1-6 one at a time from the Serial Monitor (115200 baud, line ending "New Line").
// All LED output goes through star_hw, which enforces the Section 6 rules.
//
// Board: XIAO_ESP32S3 (esp32 core 3.3.10), USB CDC On Boot: Enabled. Library: FastLED 3.10.3.
// led_map.h is generated from led_map.csv: python tools/gen_led_map.py Test/star_power_test/led_map.h

#include <FastLED.h>

#include "led_map.h"
#include "star_hw.h"

static_assert(led_map::kLedCount == star::kLedCount, "led_map.h and star_hw.h disagree on the LED count");

// ---- Numbers approved in the Task 1 plan ----
constexpr uint8_t kDim = 24;                  // "dim" for steps 3-5, per color channel
constexpr uint32_t kBlinkHalfPeriodMs = 500;  // step 1: user LED at 1 Hz
constexpr uint32_t kWalkStepMs = 250;         // step 4: one LED every 250 ms
constexpr uint8_t kLevels[] = {0, 8, 20, 32, 44, 51};  // step 6: R = G = B on all 150 LEDs
constexpr uint8_t kLevelCount = sizeof(kLevels);
constexpr uint32_t kVbusStopMv = 4600;  // step 6 stops if VBUS reads below this
static_assert(3UL * star::kLedCount * kLevels[kLevelCount - 1] <= star::kCapSum,
              "the top step 6 level is over the rule 1 cap");

// ---- Serial and printing timing ----
constexpr uint32_t kStatusMs = 1000;      // status lines in steps 1 and 6
constexpr uint32_t kVbusCheckMs = 100;    // step 6 VBUS check
constexpr uint32_t kStep2WatchMs = 2000;  // step 2 watches LED_FAULT this long after LED_EN HIGH
constexpr uint32_t kStep2PrintMs = 500;
constexpr uint32_t kLineIdleMs = 100;   // a command ends at CR or LF, or after this much silence
constexpr uint32_t kIdleHintMs = 15000; // reminder line until the first command arrives

enum class Step : uint8_t { Idle, S1, S2, S3, S4, S5, S6 };

struct LevelLog {
  bool reached;
  uint32_t minMv;
  uint32_t lastMv;
  uint32_t heldMs;
};

Step gStep = Step::Idle;
uint8_t gPart = 0;  // sub-step: step 3 color, step 5 ring, step 6 level
bool gCapOk = false;
bool gFaultHandled = false;
bool gGotCommand = false;
uint32_t gLastHintMs = 0;
uint32_t gLastStatusMs = 0;

// Step 1
uint32_t gLastBlinkMs = 0;
bool gBlinkOn = false;

// Step 2
uint32_t gStep2VbusBeforeMv = 0;
uint32_t gStep2NextPrintMs = 0;
bool gStep2Done = false;

// Step 4
uint16_t gWalkIdx = 0;
bool gWalkPaused = false;
uint32_t gLastWalkMs = 0;

// Step 6
LevelLog gLog[kLevelCount];
uint32_t gBaselineMv = 0;
uint32_t gLevelSum = 0;
uint32_t gLevelStartMs = 0;
uint32_t gLastVbusCheckMs = 0;

// Serial input
char gLine[32];
uint8_t gLineLen = 0;
uint32_t gLastCharMs = 0;

// ---------------------------------------------------------------- helpers

float volts(uint32_t mv) {
  return mv / 1000.0f;
}

const char* faultText() {
  return star::faultPinHigh() ? "HIGH" : "LOW";
}

void userLed(bool on) {
  digitalWrite(star::kPinUserLed, on ? LOW : HIGH);  // active low
}

// Backwards, the star shorts 5 V to ground and U1 faults at power-on (Section 4).
void printOrientationHint() {
  Serial.println("First check the star isn't backwards: its LEDs must face away from the XIAO.");
}

void clearLeds() {
  fill_solid(star::leds, star::kLedCount, CRGB::Black);
}

void printState() {
  Serial.printf("State: LED power %s | LED_FAULT %s | VBUS %.2f V%s\n",
                star::ledPowerIsOn() ? "ON" : "OFF (LED_EN LOW, LED_DATA LOW)", faultText(),
                volts(star::readVbusMv()), star::faultLatched() ? " | FAULT LATCHED, reboot to clear" : "");
}

void printHelp() {
  Serial.println();
  Serial.println("=== Christmas Star power-on test (Task 1) ===");
  Serial.printf("Built %s %s. FastLED %d.%d.%d, color order %s, LED data on GPIO%u.\n", __DATE__, __TIME__,
                FASTLED_VERSION / 1000000, (FASTLED_VERSION / 1000) % 1000, FASTLED_VERSION % 1000,
                star::colorOrderName(), star::kPinLedData);
  printState();
  Serial.println("Steps:");
  Serial.println("  1  Star OUT of the base: blink the user LED, print VBUS and LED_FAULT (LED_EN LOW)");
  Serial.println("  2  Star IN, LEDs facing away from the XIAO: power-on order, check LED_FAULT stays HIGH, print VBUS");
  Serial.println("  3  Color order: LED1 dim red, then green, then blue");
  Serial.println("  4  Chain walk: one dim LED steps from index 0 to 149");
  Serial.println("  5  Rings 1 to 5 one at a time, dim");
  Serial.println("  6  Current steps: all 150 LEDs white, in levels up to the 1.155 A cap");
  Serial.println("Commands: 1-6 start a step | n next | x all off | reboot | ? help");
  Serial.println("Step 4 also: p pause/resume | + / - move one LED | g <index> jump");
  Serial.println("Serial Monitor: 115200 baud, line ending \"New Line\".");
}

// Power on if needed, following rule 2. Prints what happened.
bool ensurePower() {
  if (star::ledPowerIsOn()) return true;
  Serial.println("Power-on order: LED_EN HIGH, wait 50 ms watching LED_FAULT, then an all-off frame.");
  if (!star::ledPowerOn()) {
    Serial.println("Power-on failed: LED_FAULT went LOW. Step not started.");
    return false;
  }
  Serial.printf("LED power on. LED_FAULT %s, VBUS %.2f V.\n", faultText(), volts(star::readVbusMv()));
  return true;
}

// ---------------------------------------------------------------- step 1: star out, LED_EN LOW

void enterStep1() {
  star::ledPowerOff();  // step 1 needs LED_EN LOW
  Serial.println();
  Serial.println("=== STEP 1: star OUT of the base ===");
  Serial.println("LED_EN is LOW. The XIAO's user LED blinks at 1 Hz.");
  Serial.println("VBUS and LED_FAULT print every second. Expect VBUS about 5 V and LED_FAULT HIGH.");
  Serial.println("Type n when you're done.");
  gStep = Step::S1;
  const uint32_t now = millis();
  gLastBlinkMs = now;
  gBlinkOn = true;
  userLed(true);
  gLastStatusMs = now - kStatusMs;  // first status line right away
}

void tickStep1(uint32_t now) {
  if (now - gLastBlinkMs >= kBlinkHalfPeriodMs) {
    gLastBlinkMs += kBlinkHalfPeriodMs;
    gBlinkOn = !gBlinkOn;
    userLed(gBlinkOn);
  }
  if (now - gLastStatusMs >= kStatusMs) {
    gLastStatusMs = now;
    Serial.printf("[1] VBUS %.2f V | LED_EN LOW | LED_FAULT %s\n", volts(star::readVbusMv()), faultText());
  }
}

void nextStep1() {
  userLed(false);
  gStep = Step::Idle;
  Serial.println("Step 1 done.");
  Serial.println("Next: unplug USB, then plug the star in with its LEDs facing away from the XIAO");
  Serial.println("(front header in J1). Backwards shorts 5 V to ground and step 2 faults.");
  Serial.println("Reconnect USB, reopen the Serial Monitor if it closed, then type 2.");
}

// ---------------------------------------------------------------- step 2: star in, power-on order

void enterStep2() {
  Serial.println();
  Serial.println("=== STEP 2: star IN, power-on order ===");
  if (star::ledPowerIsOn()) {
    Serial.println("LED power was on: turning it off first so the power-on order runs from the start.");
    star::ledPowerOff();
  }
  gStep2VbusBeforeMv = star::readVbusMv();
  Serial.printf("Before: LED_EN LOW, LED_FAULT %s, VBUS %.2f V\n", faultText(), volts(gStep2VbusBeforeMv));
  Serial.println("LED_EN HIGH, wait 50 ms watching LED_FAULT, then an all-off frame...");
  if (!star::ledPowerOn()) {
    Serial.println("Step 2 FAIL: LED_FAULT went LOW during power-on. See the fault report above.");
    printOrientationHint();
    return;
  }
  gStep = Step::S2;
  gStep2Done = false;
  gStep2NextPrintMs = star::ledEnHighAtMs() + kStep2PrintMs;
  Serial.printf("[2] t = %4lu ms | VBUS %.2f V | LED_FAULT %s (all-off frame sent)\n",
                (unsigned long)(millis() - star::ledEnHighAtMs()), volts(star::readVbusMv()), faultText());
}

void tickStep2(uint32_t now) {
  if (gStep2Done) return;
  const uint32_t t = now - star::ledEnHighAtMs();
  if ((int32_t)(now - gStep2NextPrintMs) >= 0) {
    gStep2NextPrintMs += kStep2PrintMs;
    Serial.printf("[2] t = %4lu ms | VBUS %.2f V | LED_FAULT %s\n", (unsigned long)t, volts(star::readVbusMv()),
                  faultText());
  }
  if (t >= kStep2WatchMs) {
    gStep2Done = true;
    const uint32_t after = star::readVbusMv();
    Serial.printf("Step 2 PASS: LED_FAULT stayed HIGH for %.1f s after LED_EN went HIGH.\n", kStep2WatchMs / 1000.0f);
    Serial.printf("VBUS %.2f V before, %.2f V now with the LEDs powered but dark (%+ld mV).\n",
                  volts(gStep2VbusBeforeMv), volts(after), (long)after - (long)gStep2VbusBeforeMv);
    Serial.println("Check: no LED on the star should be lit. LED power stays on. Type n for step 3.");
  }
}

// ---------------------------------------------------------------- step 3: color order on LED1

const char* const kColorNames[3] = {"RED", "GREEN", "BLUE"};

void showStep3Part() {
  clearLeds();
  CRGB c(0, 0, 0);
  c.raw[gPart] = kDim;  // raw[0] is red, raw[1] green, raw[2] blue
  star::leds[0] = c;
  if (!star::sendFrame()) return;
  Serial.printf("[3.%u] LED1 (index 0) should be dim %s. Sent R=%u G=%u B=%u, on the wire (%s): %02X %02X %02X\n",
                gPart + 1, kColorNames[gPart], c.r, c.g, c.b, star::colorOrderName(), star::wireByte(c, 0),
                star::wireByte(c, 1), star::wireByte(c, 2));
  Serial.println("      Write down the color you see, then type n. (Only commands go in the Serial Monitor.)");
}

void enterStep3() {
  Serial.println();
  Serial.println("=== STEP 3: color order (LED1 only) ===");
  if (!ensurePower()) return;
  gStep = Step::S3;
  gPart = 0;
  showStep3Part();
}

void enterStep4();

void nextStep3() {
  if (++gPart < 3) {
    showStep3Part();
    return;
  }
  Serial.println("Step 3 done. If a color was wrong, the order isn't GRB: report what you saw for each.");
  enterStep4();
}

// ---------------------------------------------------------------- step 4: chain walk

void showWalk() {
  clearLeds();
  star::leds[gWalkIdx] = CRGB(kDim, kDim, kDim);
  if (!star::sendFrame()) return;
  const led_map::Led& led = led_map::kLeds[gWalkIdx];
  const uint8_t r = led.ring - 1;
  if (gWalkIdx == led_map::kRingStart[r]) {
    const uint16_t start = led_map::kRingStart[r];
    const uint16_t len = led_map::kRingLen[r];
    Serial.printf("-- ring %u: indexes %u-%u, %u LEDs, %s from the bottom tip --\n", led.ring, start,
                  start + len - 1, len, led_map::kRingClockwise[r] ? "clockwise" : "counter-clockwise");
  }
  if (led.from_tip == 0) {
    Serial.printf("[4] index %3u = LED%u, ring %u, %s tip\n", gWalkIdx, gWalkIdx + 1, led.ring,
                  led_map::kPointName[led.point]);
  } else {
    Serial.printf("[4] index %3u = LED%u, ring %u, %s, %u from tip\n", gWalkIdx, gWalkIdx + 1, led.ring,
                  led_map::kPointName[led.point], led.from_tip);
  }
}

void enterStep4() {
  Serial.println();
  Serial.println("=== STEP 4: chain walk ===");
  if (!ensurePower()) return;
  Serial.println("One dim white LED steps from index 0 to 149 every 250 ms, then starts again.");
  Serial.println("Check it follows the rings as in Section 2, and note the first LED that stays dark.");
  Serial.println("p pause/resume | + / - move one LED | g <index> jump | n next step");
  gStep = Step::S4;
  gWalkIdx = 0;
  gWalkPaused = false;
  gLastWalkMs = millis();
  showWalk();
}

void tickStep4(uint32_t now) {
  if (gWalkPaused || now - gLastWalkMs < kWalkStepMs) return;
  gLastWalkMs = now;
  gWalkIdx = (gWalkIdx + 1) % star::kLedCount;
  if (gWalkIdx == 0) Serial.println("-- lap done, starting again at index 0 --");
  showWalk();
}

bool walkCommand(const char* cmd) {
  if (strcmp(cmd, "p") == 0) {
    gWalkPaused = !gWalkPaused;
    gLastWalkMs = millis();
    if (gWalkPaused) {
      Serial.printf("Paused at index %u.\n", gWalkIdx);
    } else {
      Serial.printf("Resumed from index %u.\n", gWalkIdx);
    }
    return true;
  }
  if (strcmp(cmd, "+") == 0 || strcmp(cmd, "-") == 0) {
    gWalkPaused = true;
    gWalkIdx = (cmd[0] == '+') ? (gWalkIdx + 1) % star::kLedCount
                               : (gWalkIdx + star::kLedCount - 1) % star::kLedCount;
    showWalk();
    return true;
  }
  if (cmd[0] == 'g') {
    const char* p = cmd + 1;
    while (*p == ' ') p++;
    char* end = nullptr;
    const long v = strtol(p, &end, 10);
    if (end == p || *end != '\0' || v < 0 || v >= (long)star::kLedCount) {
      Serial.println("Usage: g <index>, with index 0 to 149.");
      return true;
    }
    gWalkPaused = true;
    gWalkIdx = (uint16_t)v;
    Serial.printf("Paused. Jumped to index %u.\n", gWalkIdx);
    showWalk();
    return true;
  }
  return false;
}

void enterStep5();

void nextStep4() {
  Serial.println("Step 4 done.");
  enterStep5();
}

// ---------------------------------------------------------------- step 5: rings one at a time

void showRing() {
  const uint16_t start = led_map::kRingStart[gPart];
  const uint16_t len = led_map::kRingLen[gPart];
  clearLeds();
  fill_solid(star::leds + start, len, CRGB(kDim, kDim, kDim));
  if (!star::sendFrame()) return;
  Serial.printf("[5] Ring %u alone: indexes %u-%u. Expect %u LEDs lit, dim white (%lu mA est.).\n", gPart + 1,
                start, start + len - 1, len, (unsigned long)star::estimateMa(star::frameSum()));
  Serial.println("    Count them, then type n.");
}

void enterStep5() {
  Serial.println();
  Serial.println("=== STEP 5: rings one at a time ===");
  if (!ensurePower()) return;
  gStep = Step::S5;
  gPart = 0;
  showRing();
}

void enterStep6();

void nextStep5() {
  if (++gPart < led_map::kRingCount) {
    showRing();
    return;
  }
  Serial.println("Step 5 done.");
  enterStep6();
}

// ---------------------------------------------------------------- step 6: current steps

void printStep6Summary() {
  Serial.printf("Step 6 summary (baseline VBUS %.2f V at level 0, LEDs powered but dark):\n", volts(gBaselineMv));
  Serial.println("  level  R=G=B    sum  mA est.  VBUS min  VBUS last   held");
  for (uint8_t i = 0; i < kLevelCount; i++) {
    const LevelLog& log = gLog[i];
    if (!log.reached) continue;
    const uint32_t sum = 3UL * star::kLedCount * kLevels[i];
    if (log.minMv == UINT32_MAX) {
      Serial.printf("  %5u  %5u  %5lu  %7lu  (no VBUS reading yet)\n", i, kLevels[i], (unsigned long)sum,
                    (unsigned long)star::estimateMa(sum));
      continue;
    }
    Serial.printf("  %5u  %5u  %5lu  %7lu  %6.2f V  %7.2f V  %4lu s\n", i, kLevels[i], (unsigned long)sum,
                  (unsigned long)star::estimateMa(sum), volts(log.minMv), volts(log.lastMv),
                  (unsigned long)(log.heldMs / 1000));
  }
}

void applyLevel() {
  const uint8_t v = kLevels[gPart];
  fill_solid(star::leds, star::kLedCount, CRGB(v, v, v));
  if (!star::sendFrame()) return;
  const uint32_t now = millis();
  gLevelSum = star::frameSum();
  gLevelStartMs = now;
  gLastVbusCheckMs = now;
  gLastStatusMs = now - kStatusMs;  // status line at the first VBUS check
  gLog[gPart] = LevelLog{true, UINT32_MAX, 0, 0};
  Serial.printf("\n--- Level %u of %u: R=G=B=%u, sum %lu, %lu mA est. ---\n", gPart, kLevelCount - 1, v,
                (unsigned long)gLevelSum, (unsigned long)star::estimateMa(gLevelSum));
  if (gPart + 1 < kLevelCount) {
    Serial.println("    Type n for the next level, x to stop.");
  } else {
    Serial.println("    This is the cap. Type n to finish, x to stop.");
  }
}

void enterStep6() {
  Serial.println();
  Serial.println("=== STEP 6: current steps, all 150 LEDs white ===");
  if (!ensurePower()) return;
  Serial.print("Levels (R = G = B):");
  for (uint8_t i = 0; i < kLevelCount; i++) {
    const uint32_t sum = 3UL * star::kLedCount * kLevels[i];
    Serial.printf(" %u (%lu mA)%s", kLevels[i], (unsigned long)star::estimateMa(sum), i + 1 < kLevelCount ? "," : "");
  }
  Serial.println(". The last one is the cap.");
  Serial.println("Each level holds until you type n. The step stops by itself if LED_FAULT goes LOW");
  Serial.printf("or VBUS reads below %.2f V. Type x to stop at any time.\n", volts(kVbusStopMv));
  Serial.println("Feel U1 and the XIAO for heat at each level, and read your USB meter if you have one.");
  for (LevelLog& log : gLog) log = LevelLog{false, UINT32_MAX, 0, 0};
  gBaselineMv = 0;
  gStep = Step::S6;
  gPart = 0;
  applyLevel();
}

void tickStep6(uint32_t now) {
  if (now - gLastVbusCheckMs < kVbusCheckMs) return;
  gLastVbusCheckMs = now;
  const uint32_t mv = star::readVbusMv();
  LevelLog& log = gLog[gPart];
  log.lastMv = mv;
  if (mv < log.minMv) log.minMv = mv;
  log.heldMs = now - gLevelStartMs;
  if (gBaselineMv == 0) gBaselineMv = mv;  // first reading at level 0: powered, dark

  if (mv < kVbusStopMv) {
    star::ledPowerOff();
    Serial.printf("\nStep 6 STOPPED at level %u: VBUS %.2f V is below %.2f V. LEDs blanked, LED power off.\n", gPart,
                  volts(mv), volts(kVbusStopMv));
    printStep6Summary();
    gStep = Step::Idle;
    return;
  }
  if (now - gLastStatusMs >= kStatusMs) {
    gLastStatusMs = now;
    Serial.printf("[6] L%u | R=G=B %2u | sum %5lu | %4lu mA est. | VBUS %.2f V (%+ld mV) | LED_FAULT %s | %lu s\n",
                  gPart, kLevels[gPart], (unsigned long)gLevelSum, (unsigned long)star::estimateMa(gLevelSum),
                  volts(mv), (long)mv - (long)gBaselineMv, faultText(), (unsigned long)(log.heldMs / 1000));
  }
}

void nextStep6() {
  if (gPart + 1 < kLevelCount) {
    gPart++;
    applyLevel();
    return;
  }
  star::ledPowerOff();
  Serial.println("\nStep 6 done: top level reached. LEDs blanked, LED power off.");
  printStep6Summary();
  Serial.println("That was the last step of Task 1.");
  gStep = Step::Idle;
}

// ---------------------------------------------------------------- commands

// Leave the running step without touching LED power.
void leaveStep() {
  if (gStep == Step::S1) userLed(false);
  if (gStep == Step::S6) {
    Serial.println("Leaving step 6.");
    printStep6Summary();
  }
  gStep = Step::Idle;
}

void startStep(uint8_t n) {
  leaveStep();
  if (n >= 2 && star::faultLatched()) {
    Serial.println("A fault is latched, so LED power stays off. Reboot to clear it (RESET, replug USB, or type reboot).");
    return;
  }
  if (n >= 2 && !gCapOk) {
    Serial.println("The cap self-test failed at boot, so LED steps are disabled. Report this before going on.");
    return;
  }
  switch (n) {
    case 1: enterStep1(); break;
    case 2: enterStep2(); break;
    case 3: enterStep3(); break;
    case 4: enterStep4(); break;
    case 5: enterStep5(); break;
    case 6: enterStep6(); break;
    default: break;
  }
}

void nextCommand() {
  switch (gStep) {
    case Step::Idle: Serial.println("Nothing is running. Type 1-6 to start a step, or ? for help."); break;
    case Step::S1: nextStep1(); break;
    case Step::S2:
      if (gStep2Done) {
        enterStep3();
      } else {
        Serial.println("Still watching LED_FAULT. Wait for the PASS line, then type n.");
      }
      break;
    case Step::S3: nextStep3(); break;
    case Step::S4: nextStep4(); break;
    case Step::S5: nextStep5(); break;
    case Step::S6: nextStep6(); break;
  }
}

void stopAll() {
  const bool wasStep6 = (gStep == Step::S6);
  star::ledPowerOff();
  userLed(false);
  Serial.println("All off: LEDs blanked, then LED_EN LOW.");
  if (wasStep6) printStep6Summary();
  gStep = Step::Idle;
  Serial.println("Type 1-6 to start a step.");
}

void onFault() {
  userLed(false);
  switch (gStep) {
    case Step::Idle: break;
    case Step::S2:
      Serial.println("Step 2 FAIL: LED_FAULT went LOW. See the fault report above.");
      printOrientationHint();
      break;
    case Step::S6:
      Serial.printf("Step 6 stopped by LED_FAULT at level %u (R=G=B=%u).\n", gPart, kLevels[gPart]);
      printStep6Summary();
      break;
    default: Serial.printf("Step %u stopped by LED_FAULT.\n", (unsigned)gStep); break;
  }
  gStep = Step::Idle;
}

// What can be typed in the current step, for the unknown-command reply.
const char* stepHint() {
  switch (gStep) {
    case Step::S1: return "Type n when you're done with step 1.";
    case Step::S2: return "Wait for the PASS line, then type n.";
    case Step::S3: return "Only commands go here: write down the color, then type n.";
    case Step::S4: return "Step 4 takes p, +, -, g <index>, or n for step 5.";
    case Step::S5: return "Only commands go here: count the LEDs, then type n.";
    case Step::S6: return "Type n for the next level, or x to stop.";
    default: return "Type ? for help, or 1-6 to start a step.";
  }
}

void handleCommand(const char* cmd) {
  gGotCommand = true;
  Serial.printf("> %s\n", cmd);
  if (strcmp(cmd, "?") == 0 || strcmp(cmd, "h") == 0 || strcmp(cmd, "help") == 0) {
    printHelp();
  } else if (strcmp(cmd, "x") == 0) {
    stopAll();
  } else if (strcmp(cmd, "reboot") == 0) {
    star::ledPowerOff();
    Serial.println("Rebooting...");
    Serial.flush();
    delay(100);
    ESP.restart();
  } else if (cmd[1] == '\0' && cmd[0] >= '1' && cmd[0] <= '6') {
    startStep(cmd[0] - '0');
  } else if (strcmp(cmd, "n") == 0) {
    nextCommand();
  } else if (gStep == Step::S4 && walkCommand(cmd)) {
    // handled
  } else {
    Serial.printf("Unknown command '%s'. %s\n", cmd, stepHint());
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

// A command ends at CR or LF, or after kLineIdleMs of silence (Serial Monitor set to
// "No line ending"). Blank lines are ignored, so a stray Enter never advances a step.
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

#if ARDUINO_USB_MODE
  // Hardware CDC mode only. The default USB mode (TinyUSB) drops output while no Serial
  // Monitor has the port open, which is why setup() waits for one below.
  Serial.setTxBufferSize(4096);
#endif
  Serial.begin(115200);
  const uint32_t t0 = millis();
  while (!Serial && millis() - t0 < 2000) delay(10);  // LEDs stay off meanwhile

  printHelp();
  gCapOk = star::capSelfTest();
  gLastHintMs = millis();
}

void loop() {
  star::serviceFault();
  if (star::faultLatched() && !gFaultHandled) {
    gFaultHandled = true;
    onFault();
  }

  char cmd[32];
  if (readCommand(cmd, sizeof(cmd))) handleCommand(cmd);

  const uint32_t now = millis();
  switch (gStep) {
    case Step::Idle: break;
    case Step::S1: tickStep1(now); break;
    case Step::S2: tickStep2(now); break;
    case Step::S3: break;
    case Step::S4: tickStep4(now); break;
    case Step::S5: break;
    case Step::S6: tickStep6(now); break;
  }

  if (!gGotCommand && now - gLastHintMs >= kIdleHintMs) {
    gLastHintMs = now;
    Serial.println("Type ? for help, or 1-6 to start a step.");
  }
}
