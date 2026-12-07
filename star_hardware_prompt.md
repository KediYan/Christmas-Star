# Christmas Star firmware: hardware brief and first tasks

You are writing Arduino firmware for Kedi's Christmas Star: a star-shaped LED (light-emitting diode) board that plugs into a round base holding a Seeed XIAO ESP32-S3. Read this whole brief before writing any code.

- Facts here come from the JLCPCB order files (November 15–16, 2026), the EasyEDA design backup and the part datasheets. Section 10 lists the files.
- Status on December 7, 2026: both boards are assembled as designed and not tested yet. Treat every fact as unconfirmed until a Section 7 test checks it.
- If you need a number this brief doesn't give (a threshold, a speed, a brightness), propose one with your reasoning and ask Kedi before using it.

## 1. The system in one minute
- Star board: 150 addressable RGB (red, green, blue) LEDs on the front, in 5 nested star-shaped rings.
- Base board: holds the XIAO ESP32-S3, the MCU (microcontroller unit). It switches and current-limits the LED power, sends the LED data and measures the USB (Universal Serial Bus) voltage.
- Power: only the XIAO's USB-C port. No battery, no second power input.
- Mechanics: the star stands upright in two 3-pin sockets in the middle of the base, LEDs facing the front. The XIAO sits behind the star with its USB-C port at the back edge.

## 2. What the LED star looks like
- Six-point star PCB (printed circuit board), 150 mm tip to tip and 130.1 mm wide.
  - The bottom point ends in a stem 8.2 mm wide that plugs into the base. Height including the stem: 159.7 mm.
  - White board with gold, faceted star art printed in color on the front.
- Coordinates used here and in `led_map.csv`: millimeters, origin at the star center, +x right and +y up, seen from the front (LED side).
  - Angles run counter-clockwise from +x. Points: top 90°, upper right 30°, lower right 330°, bottom (stem) 270°, lower left 210°, upper left 150°.
- 5 rings, each a smaller copy of the star outline; the center ring is a hexagon of 6 LEDs:

| Ring | LEDs | Index range (0-based) | Tip radius | Chain direction (front view) |
|---|---|---|---|---|
| 1 (outer) | 54 = 6 × 9 | 0–53 | 67.0 mm | clockwise |
| 2 | 42 = 6 × 7 | 54–95 | 53.0 mm | counter-clockwise |
| 3 | 30 = 6 × 5 | 96–125 | 39.0 mm | clockwise |
| 4 | 18 = 6 × 3 | 126–143 | 25.0 mm | counter-clockwise |
| 5 (center) | 6 = 6 × 1 | 144–149 | 11.0 mm | clockwise |

- In each ring, every star point has one LED on its tip and the same number of LEDs down each side of the point. Ring 5 is just the 6 tip LEDs.
- Spacing: about 7.45 mm between LEDs along a side; about 14 mm between rings at the tips.
- Data chain: one chain, LED1 to LED150 in designator order (index 0 to 149).
  - Data enters at LED1 (index 0), the bottom tip of ring 1, nearest the stem.
  - Every ring starts at its bottom tip (x = 0). The direction alternates ring by ring, so the chain snakes inward; each ring's last LED is about 7.5 mm from the next ring's first LED.
  - LED150's data output is not connected.
- `led_map.csv` (in the same folder as this brief) has one row per LED:
  - `index` (0–149, the firmware array index), `ref` (LED1–LED150), `ring` (1–5)
  - `point` (top, upper_right, lower_right, bottom, lower_left, upper_left)
  - `from_tip` (0 = the tip LED, then 1, 2, … down the sides; the two mirror-image LEDs share a number)
  - `x_mm`, `y_mm`, `r_mm` (distance from center), `angle_deg`
- Generate any C/C++ table from `led_map.csv` with a script. Never retype coordinates by hand.

## 3. LED electrical facts (XINGLIGHT XL-3528RGBW-2812B, LCSC part C2890364, datasheet)
- RGB only. "RGBW" is in the part number, but there is no white chip.
- Protocol: WS2812B style, one data wire, 800 kHz, 24 bits per LED, GRB (green, red, blue) byte order, highest bit first. A low of at least 80 µs latches the frame.
- One frame of 150 LEDs takes about 4.5 ms (150 × 24 × 1.25 µs), plus the latch.
- Current: 12 mA per color channel at full on, so 36 mA per LED at full white. About 0.5 mA per LED when dark but powered (75 mA for all 150).
- Supply 3.5–5.5 V; the datasheet says it works fully at 4.5–5.5 V.
- Data-input high threshold is 0.5 × supply (2.5 V at 5 V), so the ESP32-S3's 3.3 V output is enough. Neither board has a level shifter.
- Each LED has its own 100 nF capacitor on the back of the star. The star has a 470 Ω resistor in series before LED1.

## 4. What the base does
- Board: 70 mm round, 2 layers, 3 × M3 mounting holes.
- Star sockets:
  - J1, front row, left to right seen from the front: 5V, 5V, DATA.
  - J2, back row: GND, GND, GND (ground).
  - The star's front header goes in J1 and its back header in J2. Plugging the star in backwards shorts 5 V to ground; U1 (the power switch, Job 2) limits the current, but avoid it.
- Job 1, power in: VBUS (the 5 V on the USB cable) → XIAO 5V pin → U1.
  - Per Seeed's layout files, the XIAO's path from USB-C to its 5V pin has no fuse or diode, and part of it is a 0.406 mm trace.
- Job 2, LED power switch and current limit: U1 = TI (Texas Instruments) TPS2553.
  - EN (enable) is active high, driven by LED_EN. A 100 kΩ pull-down keeps the LEDs unpowered during boot and reset.
  - Current limit, set by an 18 kΩ resistor: about 1.35 A minimum, 1.44 A typical, 1.52 A maximum. Scaled from TI's 20 kΩ table values (1.215 / 1.295 / 1.375 A); not measured.
  - On overload it holds the current at the limit and lets the LED supply voltage sag (it does not shut off). If the overload lasts, it overheats and cycles off and on. Colors brown out meanwhile.
  - FAULT is open-drain and active low. It goes low on overcurrent (after about 7.5 ms, range 3–11 ms), overtemperature (at once) and reverse voltage (after about 4 ms).
  - Turn-on (soft start) takes up to 3 ms in TI's test with a 1 µF load; the base has 220 µF on the output.
- Job 3, LED data: GPIO9 (GPIO = general-purpose input/output) → 330 Ω → J1 DATA → star 470 Ω → LED1.
- Job 4, USB voltage sense: VBUS → 100 kΩ / 100 kΩ divider with 100 nF → GPIO7, an ADC (analog-to-digital converter) pin. Pin voltage = VBUS / 2, so 5.0 V reads 2.50 V.
- Job 5, energy storage: 220 µF on the switched LED supply; 10 µF + 100 nF on U1's input.
- The firmware cannot see what the USB charger can supply; a sagging VBUS is the only warning. Kedi's plan recommends a 5 V / 3 A USB-C charger. A laptop port (about 0.5–0.9 A) needs much lower brightness.

## 5. Pin map (XIAO ESP32-S3)

| Net | XIAO pin | GPIO | Use |
|---|---|---|---|
| LED_DATA | D10 | GPIO9 | Output: LED data |
| LED_EN | D9 | GPIO8 | Output: HIGH = LED power on (100 kΩ pull-down on the base) |
| VBUS_SENSE | D8 | GPIO7 (ADC1 channel 6) | Analog input: VBUS / 2 |
| LED_FAULT | D0 | GPIO1 | Input: LOW = U1 fault (10 kΩ pull-up to 3.3 V on the base, so no internal pull-up needed) |
| not connected | D1–D7 | GPIO2–6, 43, 44 | Free. D2 = GPIO3 is a strapping pin; D6/D7 = GPIO43/44 are the default UART (serial port) pins |

- On the XIAO itself: user LED on GPIO21 (active low, LOW = on); BOOT button on GPIO0.
- The XIAO's Wi-Fi/Bluetooth antenna plugs into its small coaxial connector. No task below needs radio.

## 6. Firmware rules (every sketch)
1. Current cap: keep the LED supply at or under 1.155 A, which is about 20% of full white on all 150 LEDs.
   - Per-frame estimate: I (mA) ≈ 75 + 12 × Σ(R + G + B) / 255, using the values actually sent (after brightness and gamma).
   - Same rule as a sum: Σ(R + G + B) over all 150 LEDs ≤ 22,950 (= 150 × 3 × 51). If a frame is over, scale the whole frame down before sending it.
   - Use these LED numbers. If you use a library's power limiter, set it up with these numbers or don't use it.
   - Why: U1's limit can be as low as 1.35 A. Going over it browns out the LEDs and heats U1 and the XIAO's thin trace.
   - Examples: ring 1 alone at full white = 2.02 A (not allowed). Ring 1 alone in the art gold from Task 2 = about 0.91 A (allowed). Rings 1 and 2 both in full art gold = about 1.56 A (not allowed).
2. Power-on order: LED_EN LOW and LED_DATA LOW first. Then LED_EN HIGH, wait well past U1's turn-on time, send an all-off frame, then start effects.
3. Power-off order: send an all-off frame, then LED_EN LOW. Keep LED_DATA LOW whenever LED_EN is LOW, so the data pin doesn't feed the unpowered LEDs.
4. Fault: watch LED_FAULT (polling or an interrupt). When it goes LOW: blank the LEDs, set LED_EN LOW, report it over serial and don't retry on your own. Kedi decides the retry rule.
5. USB voltage: read VBUS_SENSE as calibrated millivolts (Arduino: `analogReadMilliVolts`), multiply by 2 and report it. Propose dimming thresholds to Kedi before using any.
6. Never raise the 1.155 A cap without Kedi's approval and a measurement.

## 7. First power-on test steps
Kedi checks these before the first USB connection:
1. Look for solder bridges on U1 (the small 6-pin chip under the XIAO; lift the XIAO out of its sockets to see it) and on the socket pins.
2. With no USB cable and the star out of the base, measure 5V to GND at three places: J1/J2 on the base, the XIAO's 5V pin, and the star's header pins. Expect no short. A reading that creeps up at first is the capacitors charging (220 µF on the base, 150 × 100 nF on the star).
3. Check orientation: XIAO USB-C at the back edge; star LEDs facing the front (front header in J1).

The test sketch (Task 1) then does:
1. Star unplugged: blink the XIAO user LED; print VBUS; print LED_FAULT with LED_EN LOW (expect HIGH).
2. Star plugged in: run the power-on order; confirm LED_FAULT stays HIGH; print VBUS.
3. Color order: LED1 (index 0) shows dim red, then green, then blue. Kedi says what he sees; a wrong color means the order isn't GRB.
4. Chain walk: one dim LED steps from index 0 to 149. Kedi checks that it follows Section 2 and notes the first LED that stays dark (a break darkens every LED after it).
5. Rings: light each ring alone, dim. Kedi checks the counts 54, 42, 30, 18, 6.
6. Current steps: all LEDs white in steps up to the cap; at each step print VBUS and LED_FAULT. Stop at the first fault or VBUS sag. Kedi feels U1 and the XIAO for heat and reads a USB power meter if he has one. Agree the step levels with Kedi first.

## 8. Tasks
Toolchain for both tasks:
- Arduino IDE or arduino-cli, with the board package "esp32 by Espressif Systems" (Seeed says version 2.0.8 or later) and board XIAO_ESP32S3.
- For arduino-cli, confirm the FQBN (fully qualified board name) with `arduino-cli board listall XIAO`.
- Make sure the "USB CDC On Boot" option is enabled (CDC = the USB serial-port mode), so serial output reaches the USB port.
- If an upload fails or the port disappears: hold BOOT, tap RESET, release BOOT, then upload again.

Before writing code for each task, give Kedi a short plan (files, library choice with pros and cons, any numbers you need) and wait for his OK.

### Task 1: power-on test sketch
- Runs Section 7 steps 1–6 one at a time; Kedi moves to the next step from the serial monitor.
- Follows every rule in Section 6.

### Task 2: rings moving inward (only after Task 1 passes)
Decided by Kedi (December 7, 2026):
- One ring on at a time, moving inward: ring 1 → 2 → 3 → 4 → 5, then repeat from ring 1.
- Color: gold, like the star art. The printed gold is #B8860B (R 184, G 134, B 11). Set the library's color order to GRB instead of swapping values by hand.
- Slow fade: about 2 s per ring.

Still open; ask Kedi before coding:
- Does each ring fade out while the next fades in, or switch off when the next one starts?
- What happens between ring 5 and the next ring 1: a pause, a fade, or nothing?
- Brightness and color tuning: LED gold won't match the print exactly. Agree how to tune it by eye.

## 9. Known risks
- Untested: chain continuity, color order and all current numbers come from design files and datasheets, not measurements.
- U1's current limit is an estimate, and the LED current is a typical value.
- All LED current runs through the XIAO's own thin trace: about +8 °C at 1.155 A with 1 oz copper, about +27 °C with 0.5 oz (Seeed doesn't publish the copper weight).
- A star plugged in backwards shorts 5 V to ground (U1 limits it).

## 10. Source files (in the parent folder, `..\`)
- `JLC ORDER 20261115\Star\` and `JLC ORDER 20261115\Base\`: Gerbers, BOMs (bills of materials) and pick-and-place files, as ordered.
- `EasyEDA Project Backup\ProPrj_Christmas Star_2026-11-16-1058.epro2`: the EasyEDA project (PCB_STAR, PCB_BASE and both schematics).
- `Inventory\base_v1_schematic.png`: picture of the base schematic.
