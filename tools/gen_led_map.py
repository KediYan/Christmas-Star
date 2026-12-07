#!/usr/bin/env python3
"""Generate led_map.h for the Christmas Star firmware from led_map.csv.

Usage, from the Firmware folder:
    python tools/gen_led_map.py Test/star_power_test/led_map.h

Before writing anything, the CSV is checked against Section 2 of
star_hardware_prompt.md. Uses only the Python standard library.
"""

import argparse
import csv
import hashlib
import math
import sys
from pathlib import Path

FIRMWARE_DIR = Path(__file__).resolve().parent.parent
DEFAULT_CSV = FIRMWARE_DIR / "led_map.csv"

COLUMNS = ["index", "ref", "ring", "point", "from_tip",
           "x_mm", "y_mm", "r_mm", "angle_deg"]

LED_COUNT = 150

# Section 2: (ring, LED count, first index, tip radius in mm, chain direction seen from the front)
RINGS = [
    (1, 54, 0, 67.0, "CW"),
    (2, 42, 54, 53.0, "CCW"),
    (3, 30, 96, 39.0, "CW"),
    (4, 18, 126, 25.0, "CCW"),
    (5, 6, 144, 11.0, "CW"),
]

# Point names in the order Section 2 lists them; this is also the C++ enum order.
POINTS = ["top", "upper_right", "lower_right", "bottom", "lower_left", "upper_left"]
POINT_ENUM = {
    "top": "kTop",
    "upper_right": "kUpperRight",
    "lower_right": "kLowerRight",
    "bottom": "kBottom",
    "lower_left": "kLowerLeft",
    "upper_left": "kUpperLeft",
}

TIP_RADIUS_TOL_MM = 0.05   # e.g. ring 2 tips are 52.975 mm in the CSV, 53.0 mm in the brief's table
R_TOL_MM = 0.01            # r_mm against hypot(x, y)
ANGLE_TOL_DEG = 0.06       # angle_deg (1 decimal) against atan2(y, x)
HOP_RANGE_MM = (7.0, 8.0)  # "about 7.5 mm" from a ring's last LED to the next ring's first


class CheckError(Exception):
    pass


def load(csv_path):
    with open(csv_path, newline="", encoding="utf-8") as f:
        reader = csv.DictReader(f)
        if reader.fieldnames != COLUMNS:
            raise CheckError(f"columns are {reader.fieldnames}, expected {COLUMNS}")
        rows = []
        for line_no, raw in enumerate(reader, start=2):
            try:
                rows.append({
                    "line": line_no,
                    "index": int(raw["index"]),
                    "ref": raw["ref"].strip(),
                    "ring": int(raw["ring"]),
                    "point": raw["point"].strip(),
                    "from_tip": int(raw["from_tip"]),
                    "x": float(raw["x_mm"]),
                    "y": float(raw["y_mm"]),
                    "r": float(raw["r_mm"]),
                    "angle": float(raw["angle_deg"]),
                })
            except (TypeError, ValueError) as e:
                raise CheckError(f"line {line_no}: cannot parse {dict(raw)} ({e})") from e
    return rows


def angle_step(frm, to):
    """Signed change in degrees from angle frm to angle to, wrapped to (-180, 180]."""
    d = (to - frm) % 360.0
    return d - 360.0 if d > 180.0 else d


def check(rows):
    """Raise CheckError on the first mismatch with Section 2. Return the ring-to-ring hops in mm."""
    if len(rows) != LED_COUNT:
        raise CheckError(f"{len(rows)} rows, expected {LED_COUNT}")

    for i, row in enumerate(rows):
        where = f"line {row['line']}"
        if row["index"] != i:
            raise CheckError(f"{where}: index {row['index']}, expected {i} (rows must be in index order)")
        if row["ref"] != f"LED{i + 1}":
            raise CheckError(f"{where}: ref {row['ref']}, expected LED{i + 1}")
        if row["point"] not in POINTS:
            raise CheckError(f"{where}: unknown point '{row['point']}'")
        if row["from_tip"] < 0:
            raise CheckError(f"{where}: negative from_tip")
        r_calc = math.hypot(row["x"], row["y"])
        if abs(r_calc - row["r"]) > R_TOL_MM:
            raise CheckError(f"{where}: r_mm is {row['r']} but hypot(x, y) is {r_calc:.3f}")
        a_calc = math.degrees(math.atan2(row["y"], row["x"])) % 360.0
        if abs(angle_step(a_calc, row["angle"])) > ANGLE_TOL_DEG:
            raise CheckError(f"{where}: angle_deg is {row['angle']} but atan2(y, x) is {a_calc:.2f}")

    for ring, count, first, tip_r, direction in RINGS:
        members = [row for row in rows if row["ring"] == ring]
        if len(members) != count:
            raise CheckError(f"ring {ring}: {len(members)} LEDs, expected {count}")
        indexes = [row["index"] for row in members]
        if indexes != list(range(first, first + count)):
            raise CheckError(f"ring {ring}: indexes are not one block {first}..{first + count - 1}")
        start = members[0]
        if start["point"] != "bottom" or start["from_tip"] != 0 or abs(start["x"]) > 0.001:
            raise CheckError(f"ring {ring}: first LED (index {first}) is not the bottom tip at x = 0")

        # Every point: one tip LED, and the same number of LEDs down each side.
        per_point, rem = divmod(count, 6)
        if rem or per_point % 2 != 1:
            raise CheckError(f"ring {ring}: {count} LEDs is not 6 x an odd number")
        side = (per_point - 1) // 2
        expected = [0] + sorted(list(range(1, side + 1)) * 2)
        for point in POINTS:
            got = sorted(row["from_tip"] for row in members if row["point"] == point)
            if got != expected:
                raise CheckError(f"ring {ring}, {point}: from_tip values {got}, expected {expected}")
            tip = next(row for row in members if row["point"] == point and row["from_tip"] == 0)
            if abs(tip["r"] - tip_r) > TIP_RADIUS_TOL_MM:
                raise CheckError(f"ring {ring}, {point} tip: r is {tip['r']} mm, expected {tip_r} mm")

        # Chain direction: the angle must fall at every step (clockwise) or rise (counter-clockwise).
        sign = -1 if direction == "CW" else 1
        for a, b in zip(members, members[1:]):
            if angle_step(a["angle"], b["angle"]) * sign <= 0:
                raise CheckError(
                    f"ring {ring}: index {a['index']} -> {b['index']} ({a['angle']} -> {b['angle']} deg) "
                    f"is not {direction}")

    hops = []
    for (ring, count, first, _, _), (_, _, next_first, _, _) in zip(RINGS, RINGS[1:]):
        last, nxt = rows[first + count - 1], rows[next_first]
        d = math.hypot(nxt["x"] - last["x"], nxt["y"] - last["y"])
        if not HOP_RANGE_MM[0] <= d <= HOP_RANGE_MM[1]:
            raise CheckError(f"ring {ring} -> {ring + 1}: index {last['index']} -> {nxt['index']} is {d:.2f} mm apart")
        hops.append(d)
    return hops


def render_header(rows, csv_bytes):
    digest = hashlib.sha256(csv_bytes).hexdigest()[:12]
    out = []
    w = out.append
    w("// led_map.h: GENERATED by tools/gen_led_map.py from led_map.csv. Do not edit.")
    w(f"// led_map.csv sha256 {digest}...  Regenerate from the Firmware folder:")
    w("//   python tools/gen_led_map.py <path to this file>")
    w("// Coordinates in mm, origin at the star center, +x right, +y up, seen from the front.")
    w("#pragma once")
    w("")
    w("#include <stdint.h>")
    w("")
    w("namespace led_map {")
    w("")
    w(f"constexpr uint16_t kLedCount = {LED_COUNT};")
    w(f"constexpr uint8_t kRingCount = {len(RINGS)};")
    w("")
    w("// Ring n (1..5) is indexes kRingStart[n - 1] .. kRingStart[n - 1] + kRingLen[n - 1] - 1.")
    w("constexpr uint16_t kRingStart[kRingCount] = {" + ", ".join(str(r[2]) for r in RINGS) + "};")
    w("constexpr uint16_t kRingLen[kRingCount] = {" + ", ".join(str(r[1]) for r in RINGS) + "};")
    w("// Chain direction seen from the front: true = clockwise.")
    w("constexpr bool kRingClockwise[kRingCount] = {"
      + ", ".join("true" if r[4] == "CW" else "false" for r in RINGS) + "};")
    w("")
    w("enum Point : uint8_t { " + ", ".join(POINT_ENUM[p] for p in POINTS) + " };")
    w("constexpr const char* kPointName[6] = {" + ", ".join(f'"{p}"' for p in POINTS) + "};")
    w("")
    w("struct Led {")
    w("  uint8_t ring;      // 1..5")
    w("  uint8_t point;     // Point")
    w("  uint8_t from_tip;  // 0 = the tip LED, then 1, 2, ... down the sides")
    w("  float x_mm;")
    w("  float y_mm;")
    w("};")
    w("")
    w("constexpr Led kLeds[kLedCount] = {")
    for row in rows:
        w(f"  {{{row['ring']}, {POINT_ENUM[row['point']]}, {row['from_tip']}, "
          f"{row['x']:.3f}f, {row['y']:.3f}f}},  // {row['index']} {row['ref']}")
    w("};")
    w("")
    w("}  // namespace led_map")
    return "\n".join(out) + "\n"


def main():
    ap = argparse.ArgumentParser(description="Generate led_map.h from led_map.csv.")
    ap.add_argument("out", type=Path, help="header to write, e.g. Test/star_power_test/led_map.h")
    ap.add_argument("--csv", type=Path, default=DEFAULT_CSV, help="led_map.csv to read (default: %(default)s)")
    args = ap.parse_args()

    try:
        rows = load(args.csv)
        hops = check(rows)
    except (CheckError, OSError) as e:
        print(f"led_map.csv check FAILED: {e}", file=sys.stderr)
        return 1

    print(f"{args.csv}: {len(rows)} LEDs, all Section 2 checks passed")
    for ring, count, first, tip_r, direction in RINGS:
        print(f"  ring {ring}: indexes {first:3d}-{first + count - 1:3d}, {count:2d} LEDs, "
              f"tips at {tip_r:4.1f} mm, {'clockwise' if direction == 'CW' else 'counter-clockwise'}")
    print("  hops to the next ring: " + ", ".join(f"{d:.2f}" for d in hops) + " mm")

    args.out.parent.mkdir(parents=True, exist_ok=True)
    args.out.write_text(render_header(rows, args.csv.read_bytes()), encoding="utf-8", newline="\n")
    print(f"wrote {args.out}")
    return 0


if __name__ == "__main__":
    sys.exit(main())
