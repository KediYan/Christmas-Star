# Christmas Star firmware

Arduino firmware for Kedi's Christmas Star. The star is a board with 150 RGB LEDs in five nested star-shaped rings. It stands upright in a round base that holds a Seeed XIAO ESP32-S3. The base switches and current-limits the LED power, sends the LED data and measures the USB voltage. Power and the serial port both come through the XIAO's USB-C port; there is no other power input.

The full hardware description is in [star_hardware_prompt.md](star_hardware_prompt.md), the hardware brief. This README covers what you need to build, flash and run the firmware safely.

## Status (December 7, 2026)

- **Power test** ([Test/star_power_test](Test/star_power_test/)): steps 1 and 2 passed on the real boards. VBUS and LED_FAULT read correctly, and LED power switches on without a fault. Steps 3–6 were skipped.
- **Ring animation** ([star_rings](star_rings/)): runs on the star.
  - Its first run confirmed what steps 3–5 would have checked: the gold shows correctly (GRB color order), every LED in each ring lights, and the rings go from the outside in.
  - On a PC's USB port, VBUS dipped from 5.00 V to 4.66 V at the brightest moment (about 0.91 A estimated), and the XIAO stayed only warm.
  - Current draw and heat near the cap (step 6) remain unmeasured.

## Before you plug anything in

- The star goes into the two 3-pin sockets in the middle of the base with its **LEDs facing away from the XIAO**. Its front header (5V, 5V, DATA) then sits in J1, the row farther from the XIAO.
- Backwards, the star shorts 5 V to ground. U1 limits the current and the firmware switches LED power off within about 20 ms, but don't run it that way.
- Unplug USB before you plug in or remove the star.

## Hardware at a glance

| Part | Details |
|---|---|
| LEDs | 150 × XINGLIGHT XL-3528RGBW-2812B: WS2812B-style, RGB only (no white chip despite the name), GRB byte order. 12 mA per color at full; about 0.5 mA each when dark. |
| Rings | Ring 1 (outer): 54 LEDs, indexes 0–53. Ring 2: 42, 54–95. Ring 3: 30, 96–125. Ring 4: 18, 126–143. Ring 5 (center): 6, 144–149. |
| Data chain | Index 0 (LED1) is the bottom tip of ring 1, next to the stem. The chain goes around each ring from its bottom tip, alternating clockwise and counter-clockwise, and moves inward ring by ring. |
| LED power switch | U1, TI TPS2553. Current limit about 1.35–1.52 A. LED_FAULT goes LOW on overcurrent (after 3–11 ms), overtemperature or reverse voltage. |

| Signal | XIAO pin | GPIO | Use |
|---|---|---|---|
| LED_DATA | D10 | 9 | LED data out |
| LED_EN | D9 | 8 | HIGH turns LED power on (100 kΩ pull-down on the base) |
| VBUS_SENSE | D8 | 7 | VBUS / 2, read as calibrated millivolts |
| LED_FAULT | D0 | 1 | LOW means a U1 fault (10 kΩ pull-up on the base) |
| User LED | on the XIAO | 21 | Active low |

## Safety rules for every sketch

These come from Section 6 of the brief.

1. **Current cap.** The sum of R + G + B over all 150 LEDs must stay at or under 22,950. That's about 1.155 A, using the estimate 75 + 12 × sum / 255 mA. Don't raise it without Kedi's approval and a measurement.
2. **Power-on order.** LED_EN and LED_DATA LOW, then LED_EN HIGH, wait 50 ms, send an all-off frame, then start effects.
3. **Power-off order.** Send an all-off frame, then set LED_EN LOW. Keep LED_DATA LOW whenever LED_EN is LOW.
4. **Fault.** When LED_FAULT goes LOW, blank the LEDs, set LED_EN LOW, report it over serial and don't retry. LED power stays off until a reboot.

`star_hw.h` / `star_hw.cpp` (namespace `star`) implement all four. Use them instead of calling FastLED directly:

- Call `star::begin()` first in `setup()`.
- Turn LED power on and off with `star::ledPowerOn()` and `star::ledPowerOff()`.
- Write colors into `star::leds[]`, then call `star::sendFrame()`. It does three things:
  - waits for the previous frame to finish
  - refuses to send while LED power is off or after a fault
  - scales down any frame that's over the cap
- Call `star::serviceFault()` on every pass through `loop()`.
- `star::readVbusMv()` returns VBUS in millivolts.

These break the rules without any warning:

- `FastLED.show()`, `FastLED.showColor()`, `FastLED.clear(true)` and `FastLED.delay()` send frames directly, skipping the cap and the power check.
- FastLED's global brightness and dithering change the values sent, so the cap check, which sums `leds[]`, would be wrong. Leave brightness at 255 and dithering off.
- Calling `pinMode()` on GPIO9 after the first frame silently disconnects FastLED from the pin on esp32 core 3.x.
- FastLED's built-in power limiter assumes different LED currents (16/11/15 mA per color), so it isn't used.

## Folder layout

| Path | Contents |
|---|---|
| `star_hardware_prompt.md` | The hardware brief: LED geometry, electrical facts, pin map, firmware rules, test steps and tasks. |
| `led_map.csv` | Ring, star point, position and chain index of every LED. |
| `tools/gen_led_map.py` | Checks `led_map.csv` against the brief and generates `led_map.h` for a sketch. |
| `Test/star_power_test/` | The power-on test sketch (Task 1). |
| `star_rings/` | The ring animation (Task 2): the firmware the star normally runs. |
| `MCU Xiao ESP32/` | XIAO ESP32-S3 datasheet. |
| `CLAUDE.md` | Working notes for Claude Code, the AI assistant used on this project. |
| `..\Hardware\` | Board design files: the JLCPCB order files (Gerbers, BOMs, pick-and-place), the EasyEDA project backup, a schematic picture and enclosure STEP models. |

## Setup

- Arduino IDE 2.x, or arduino-cli.
- Board package "esp32 by Espressif Systems" **3.3.10** and board **XIAO_ESP32S3** (FQBN `esp32:esp32:XIAO_ESP32S3`).
  - Leave the board options at their defaults: "USB CDC On Boot" Enabled and "USB Mode" USB-OTG (TinyUSB).
  - In that mode, serial output is dropped while no Serial Monitor has the port open, so a closed monitor never slows a sketch down.
- Library **FastLED 3.10.3**.
- Python 3 for the LED map generator, standard library only.

`star_hw.cpp` relies on details of FastLED 3.10.3's ESP32-S3 driver on core 3.3.10. Before updating either one, check those details again.

## Build, upload and serial

In the Arduino IDE: open the `.ino` file, choose board XIAO_ESP32S3 and the XIAO's port, then Upload.

With arduino-cli, run these from this folder. On Windows, the IDE ships a copy at `C:\Program Files\Arduino IDE\resources\app\lib\backend\resources\arduino-cli.exe`.

```sh
arduino-cli compile --fqbn esp32:esp32:XIAO_ESP32S3 --warnings all Test/star_power_test
arduino-cli board list                      # find the XIAO's port, for example COM5
arduino-cli upload -p COM5 --fqbn esp32:esp32:XIAO_ESP32S3 Test/star_power_test
arduino-cli monitor -p COM5 --config baudrate=115200
```

- For the ring animation, use `star_rings` in place of `Test/star_power_test`.
- The first compile takes a few minutes because FastLED is large.
- Warnings from FastLED and the ESP-IDF headers are expected. Warnings from this project's files are not.
- If an upload fails or the port disappears: hold BOOT, tap RESET, release BOOT, then upload again.
- Serial Monitor settings: 115200 baud, line ending "New Line".

## LED map

`led_map.h` is generated from `led_map.csv`. Never edit it, and never type LED coordinates or ring ranges by hand.

```sh
python tools/gen_led_map.py Test/star_power_test/led_map.h
python tools/gen_led_map.py star_rings/led_map.h
```

The script checks the CSV against Section 2 of the brief and stops at the first mismatch. It checks ring sizes and start indexes, ring directions, tip radii and LED spacing.

Arduino only compiles files inside the sketch's own folder, so every sketch keeps its own copy of `led_map.h` and of `star_hw.h` / `star_hw.cpp`.
- After changing the CSV, regenerate each sketch's copy.
- After changing `star_hw`, update every copy.

## Power test (Test/star_power_test)

Runs the brief's Section 7 test steps one at a time from the Serial Monitor. Nothing lights until you start a step.

| Command | What it does |
|---|---|
| `1` | Star out of the base: blinks the XIAO's user LED and prints VBUS and LED_FAULT every second, with LED power off. |
| `2` | Star in: runs the power-on order and checks that LED_FAULT stays HIGH for 2 s. |
| `3` | LED1 shows dim red, then green, then blue. A wrong color means the color order isn't GRB. |
| `4` | One dim LED walks the chain from index 0 to 149. Also: `p` pauses, `+` / `-` moves one LED, `g <index>` jumps. |
| `5` | Each ring alone, dim. Expect 54, 42, 30, 18 and 6 LEDs. |
| `6` | All LEDs white, one level per `n`, up to the cap: about 75, 244, 499, 753, 1007 and 1155 mA. Stops by itself on a fault or if VBUS reads below 4.60 V. |
| `n` | Next part, or the next step. |
| `x` | Blanks the LEDs and turns LED power off. |
| `reboot` | Restarts the XIAO, which also clears a latched fault. |
| `?` | Help and the current state. |

- Run `1` with the star out. Then unplug USB, plug in the star, reconnect and type `2`. From there, `n` runs the remaining steps in order.
- The Serial Monitor only takes commands. Write down what you see (colors, dark LEDs, ring counts) somewhere else.
- Typing a step number jumps straight to that step and skips the rest of the current one.
- On a PC's USB port, step 6 will probably stop on low VBUS before the top level. That's the safety stop working: most PC ports can't supply the 1.2–1.3 A the top level needs.

## Ring animation (star_rings)

The firmware the star normally runs. It starts by itself at power-up, with or without a PC.

- The rings light one at a time in gold, from the outer ring to the center.
  - Each ring crossfades into the next over 2 s.
  - After the center ring fades out, the star stays dark for 1 s, then the sweep starts again.
  - One sweep takes 13 s.
- Fades follow a gamma curve (2.2), so they look even to the eye.
- The brightest moment is the outer ring at full gold, about 0.91 A estimated. Over a whole sweep it averages about 0.3 A.
- After an LED fault, LED power stays off and the XIAO's user LED stays on until a reboot.

**Changing the look.** Edit the constants at the top of `star_rings.ino`, then compile and upload again. The constants are color, brightness, fade, hold, pause, gamma and frame rate. The color has two ready-made lines, gold and white: keep one active and comment out the other. A compile-time check rejects any setting that would put the brightest frame over the current cap.

**Serial**, which is optional:
- Opening the Serial Monitor prints the settings and the current state.
- After that, one line per sweep shows VBUS while the star is dark, the lowest VBUS during the sweep, and LED_FAULT.

| Command | What it does |
|---|---|
| `x` | Blanks the LEDs and turns LED power off. |
| `go` | Runs the power-on order and starts again from the outer ring. |
| `?` | Prints the settings and state. |

## Power and heat

- At the cap, the LEDs draw 1.155 A and the whole board about 1.2–1.3 A from USB.
- A 5 V / 3 A USB-C charger is the intended supply. A laptop port (about 0.5–0.9 A) needs much lower brightness.
- The firmware can't tell what the supply can deliver. A sagging VBUS is the only warning, so the sketches print it.
- All LED current runs through a thin trace on the XIAO itself.
  - At 1.155 A it warms by about 8 °C with 1 oz copper, or 27 °C with 0.5 oz. Seeed doesn't publish which.
  - This hasn't been measured yet.
