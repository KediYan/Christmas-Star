# CLAUDE.md

Behavioral guidelines to reduce common LLM coding mistakes. Merge with project-specific instructions as needed.

**Tradeoff:** These guidelines bias toward caution over speed. For trivial tasks, use judgment.

## 1. Think Before Coding

**Don't assume. Don't hide confusion. Surface tradeoffs.**

Before implementing:
- State your assumptions explicitly. If uncertain, ask.
- If multiple interpretations exist, present them - don't pick silently.
- If a simpler approach exists, say so. Push back when warranted.
- If something is unclear, stop. Name what's confusing. Ask.

## 2. Simplicity First

**Minimum code that solves the problem. Nothing speculative.**

- No features beyond what was asked.
- No abstractions for single-use code.
- No "flexibility" or "configurability" that wasn't requested.
- No error handling for impossible scenarios.
- If you write 200 lines and it could be 50, rewrite it.

Ask yourself: "Would a senior engineer say this is overcomplicated?" If yes, simplify.

## 3. Surgical Changes

**Touch only what you must. Clean up only your own mess.**

When editing existing code:
- Don't "improve" adjacent code, comments, or formatting.
- Don't refactor things that aren't broken.
- Match existing style, even if you'd do it differently.
- If you notice unrelated dead code, mention it - don't delete it.

When your changes create orphans:
- Remove imports/variables/functions that YOUR changes made unused.
- Don't remove pre-existing dead code unless asked.

The test: Every changed line should trace directly to the user's request.

## 4. Goal-Driven Execution

**Define success criteria. Loop until verified.**

Transform tasks into verifiable goals:
- "Add validation" → "Write tests for invalid inputs, then make them pass"
- "Fix the bug" → "Write a test that reproduces it, then make it pass"
- "Refactor X" → "Ensure tests pass before and after"

For multi-step tasks, state a brief plan:
```
1. [Step] → verify: [check]
2. [Step] → verify: [check]
3. [Step] → verify: [check]
```

Strong success criteria let you loop independently. Weak criteria ("make it work") require constant clarification.

---

**These guidelines are working if:** fewer unnecessary changes in diffs, fewer rewrites due to overcomplication, and clarifying questions come before implementation rather than after mistakes.

## What this is

Arduino firmware for Kedi's Christmas Star: a 150-LED star board that plugs into a round base holding a Seeed XIAO ESP32-S3. The LEDs are WS2812B-style (XL-3528RGBW-2812B: RGB only, GRB byte order). The base switches and current-limits the LED supply (U1, TI TPS2553), sends the LED data and measures VBUS. Power comes only from the XIAO's USB-C, which is also the serial port.

`star_hardware_prompt.md` is the authoritative hardware brief. Read it before writing code. Code comments cite its sections: 5 (pins), 6 (firmware rules), 7 (test steps), 8 (tasks). On December 7, 2026, Task 1 steps 1–2 and Task 2's first run confirmed these on the real boards:
- power-on and the LED_FAULT cut-off
- the VBUS reading
- the GRB color order
- all 150 LEDs in chain order, and the ring map

Still unmeasured: current and heat near the cap, and U1's actual current limit.

## Working rules

These come from the brief and from Kedi.
- Before coding a task, give Kedi a short plan (files, library choice with pros and cons, numbers needed) and wait for an OK.
- Propose any number the brief doesn't give (threshold, speed, brightness, timing) with reasoning, and get Kedi's approval before using it. Approved numbers are named constants at the top of each sketch and in `star_hw.h`.
- Never raise the LED supply cap of 1.155 A, which is Σ(R+G+B) ≤ 22,950 over all 150 LEDs, without Kedi's approval and a measurement.
- When LED_FAULT goes LOW: blank the LEDs, set LED_EN LOW, report over serial. Never retry automatically.
- Generate C/C++ tables from `led_map.csv` with `tools/gen_led_map.py`. Never type coordinates or ring ranges by hand.
- Test sketches go in `Test/<sketch_name>/`. The Task 2 sketch goes in `star_rings/`, as Kedi decided on December 7, 2026.
- `README.md` is written for people new to this folder. Update it when sketches, commands or the test status change.
- The LED library is FastLED; Kedi chose it over Adafruit NeoPixel. Don't update the esp32 core (3.3.10) or FastLED (3.10.3) without asking.
- Task 2 is rings moving inward in gold #B8860B, with fades of about 2 s.
  - Kedi started it after Task 1 steps 1–2 passed and chose to skip steps 3–6. Task 2's first run therefore doubled as the color, chain and ring check, and it passed.
  - Kedi's answers to the brief's Section 8 open questions: crossfade between rings, a short dark pause after ring 5, and tuning by editing constants and re-uploading, with no live serial tuning.
- Uploading flashes real hardware. Upload only when Kedi says the board is connected. The first upload also needs Kedi's Section 7 pre-checks done and the star out of the base.
- When telling Kedi to plug in the star, say its LEDs face away from the XIAO; "LEDs facing the front" is ambiguous on a round base. Backwards, the star shorts 5 V to ground and U1 faults at power-on.

## Commands

Run these from this folder. `arduino-cli` isn't on PATH; below it means the Arduino IDE's bundled copy, `C:\Program Files\Arduino IDE\resources\app\lib\backend\resources\arduino-cli.exe`.

- **Generate the LED table:** `python tools/gen_led_map.py Test/star_power_test/led_map.h`, and the same with `star_rings/led_map.h`.
  - It checks `led_map.csv` against Section 2 and stops on the first mismatch. Python standard library only.
  - Rerun it after any change to the CSV. Each sketch needs its own copy, because Arduino only compiles files inside the sketch folder.
- **Compile** (no board needed): `arduino-cli compile --fqbn esp32:esp32:XIAO_ESP32S3 --warnings all Test/star_power_test`, or `star_rings` in place of the last argument.
  - The first build takes a few minutes.
  - Warnings from FastLED and the ESP-IDF headers are expected. Warnings from our own files are not.
  - Unchanged sketch files aren't recompiled, so their warnings don't show again; add `--clean` to see them.
  - The default board options already have "USB CDC On Boot" enabled.
  - The default "USB Mode" is USB-OTG (TinyUSB), so `ARDUINO_USB_MODE` is 0 and `Serial` is TinyUSB's `USBCDC`, not `HWCDC`. Checked in core 3.3.10:
    - Writes are dropped at once while no terminal holds the port open with DTR set.
    - With a terminal open, writes wait up to 250 ms for the 64-byte TX FIFO. Don't call `setTxTimeoutMs(0)`: it truncates any print longer than the FIFO.
    - Code under `#if ARDUINO_USB_MODE` only applies to hardware CDC and is compiled out by default.
  - PowerShell redirection wraps long compiler lines. Capture build logs through Bash instead.
- **Upload:** find the port with `arduino-cli board list`, then `arduino-cli upload -p COMx --fqbn esp32:esp32:XIAO_ESP32S3 Test/star_power_test`. If the upload fails: hold BOOT, tap RESET, release BOOT and try again.
- **Serial:** 115200 baud with line ending "New Line". Use the Arduino IDE Serial Monitor or `arduino-cli monitor -p COMx --config baudrate=115200`.

There's no host-side test suite.
- The generator's checks are the test for `led_map.csv`.
- The hardware test is the `star_power_test` sketch itself. In the serial monitor, type `1`–`6` to run one Section 7 step. Other commands: `n` next part or step, `x` LEDs and LED power off, `reboot`, `?` help.

## Architecture

- **LED map:** `led_map.csv` → `tools/gen_led_map.py` → `<sketch>/led_map.h`. The header defines namespace `led_map`: `kRingStart`, `kRingLen`, `kRingClockwise`, and `kLeds[]` with ring, point, from_tip, x and y for each LED. The data chain is a single string, index 0 to 149. It starts at the bottom tip of the outer ring and snakes inward ring by ring, alternating clockwise and counter-clockwise.
- **`star_hw.h/.cpp` (namespace `star`)** is the Section 6 safety layer. `Test/star_power_test/` and `star_rings/` each hold a copy; keep the two identical.
  - `begin()` must run first in `setup()`. It drives LED_EN and LED_DATA LOW, sets up FastLED and attaches the LED_FAULT falling-edge interrupt.
  - Sketches write `star::leds[]`, then call `sendFrame()`. It waits for the previous frame, refuses to send if LED power is off or a fault is latched, and scales the frame down in place if it's over the cap. `showRaw()` in `star_hw.cpp` is the only `FastLED.show()` call.
  - `ledPowerOn()` and `ledPowerOff()` implement the power-on and power-off orders.
  - Call `serviceFault()` every loop. A fault stays latched until reboot.
  - `readVbusMv()` averages 16 `analogReadMilliVolts` readings and doubles the result.
- **FastLED 3.10.3 on core 3.3.10 with the ESP32-S3** (checked in the library source):
  - `show()` sends in the background (RMT5 driver), and the next `show()` writes the driver buffer before waiting, so two frames could mix. That's why `star_hw` waits `kFrameWaitUs` (10 ms) after each show, before the next show or before LED_EN LOW.
  - Brightness 255, dithering off and no color correction keep `leds[]` equal to the bytes sent, and the cap check sums `leds[]`. If a sketch turns on FastLED brightness or dithering, the cap check must account for them.
  - FastLED's power limiter isn't used: its LED model is fixed at 16/11/15 mA per color, and this LED draws 12 mA.
  - Never call `pinMode()` on GPIO9 after the first frame. On core 3.x it silently disconnects FastLED's RMT channel.
  - Sketch code must never call `FastLED.show()`, `showColor()`, `clear(true)` or `delay()`. They bypass the cap and the power-state check.
- **`star_power_test.ino`** (Task 1) is a non-blocking state machine (`enterStepN`/`tickStepN`/`nextStepN`) driven by line-based serial commands.
  - A command ends at CR or LF, or after 100 ms of silence.
  - Blank lines are ignored, so a stray Enter can't raise the step 6 current.
- **`star_rings.ino`** (Task 2) runs the power-on order in `setup()` and animates from then on, with no waiting for a PC.
  - The look is set by the constants at the top, each approved by Kedi. Kedi tunes it by having those constants edited and re-uploading.
  - `drawSweep(t)` renders a frame from the time into the sweep. A sweep is: dark → ring 1 → … → ring 5 → dark, as gamma-corrected crossfades, then the pause.
  - Static asserts keep ring 1 at full under the cap and gamma at 1 or above. Gamma ≥ 1 means a crossfade never draws more than the brighter of its two rings.
  - The banner prints when a Serial Monitor opens. After that, one line per sweep shows VBUS while dark, the lowest VBUS during the sweep, and LED_FAULT.
  - Commands: `x`, `go`, `?`. After a fault, the user LED stays on.

## Reference material

- `..\Hardware\` holds the files listed in brief Section 10; the brief still says `..\`, from before they moved.
  - `JLC ORDER 20261115\Base\` and `\Star\` hold each board's BOM and pick-and-place as `.xlsx`. Python's standard library can read them (`zipfile` plus `xml.etree`).
  - Also there: the EasyEDA project backup, `Inventory\base_v1_schematic.png` and the enclosure STEP models in `Enclosure\`.
  - The schematic picture is titled "proposal for review, not built yet", but its nets match the brief.
- The XIAO datasheet is `MCU Xiao ESP32\XIAO ESP32S3 Datasheet.pdf`.
