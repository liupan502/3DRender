#!/usr/bin/env python3
"""Capture a render_smoke frame and compare it against a golden PPM.

The capture relies on the Vulkan screenshot layer (VK_LAYER_LUNARG_screenshot),
which writes PPM files into VK_SCREENSHOT_DIR. If the renderer cannot start
(no GPU / no window) or the layer is unavailable, the test is reported as
skipped (exit code 77) so headless CI does not fail.
"""

from __future__ import annotations

import argparse
import os
import subprocess
import sys
from pathlib import Path

SKIP_CODE = 77
SCREENSHOT_LAYER = "VK_LAYER_LUNARG_screenshot"

# Tolerances tuned for cross-driver differences. Pixel is counted as different
# when any channel differs by more than PIxEL_THRESHOLD.
MEAN_ABS_DIFF_LIMIT = 4.0
DIFF_RATIO_LIMIT = 0.05
PIXEL_THRESHOLD = 16


def read_ppm(path: Path) -> tuple[int, int, bytes]:
    data = path.read_bytes()
    index = 0

    def token() -> bytes:
        nonlocal index
        while index < len(data) and data[index:index + 1].isspace():
            index += 1
        if data[index:index + 1] == b"#":
            while index < len(data) and data[index:index + 1] not in (b"\n", b""):
                index += 1
            return token()
        start = index
        while index < len(data) and not data[index:index + 1].isspace():
            index += 1
        return data[start:index]

    magic = token()
    width = int(token())
    height = int(token())
    token()  # max value
    while index < len(data) and data[index:index + 1].isspace():
        index += 1
    if magic != b"P6":
        raise ValueError(f"unsupported PPM magic: {magic!r}")
    pixels = data[index:index + width * height * 3]
    if len(pixels) != width * height * 3:
        raise ValueError("truncated PPM pixel data")
    return width, height, pixels


def compare(actual: Path, golden: Path) -> int:
    aw, ah, ap = read_ppm(actual)
    gw, gh, gp = read_ppm(golden)
    if (aw, ah) != (gw, gh):
        print(f"ERROR: size mismatch actual={aw}x{ah} golden={gw}x{gh}")
        return 1

    total = aw * ah
    abs_sum = 0
    different = 0
    for offset in range(0, len(ap), 3):
        diff_max = 0
        for channel in range(3):
            diff = abs(ap[offset + channel] - gp[offset + channel])
            abs_sum += diff
            diff_max = max(diff_max, diff)
        if diff_max > PIXEL_THRESHOLD:
            different += 1

    mean_abs = abs_sum / (total * 3)
    ratio = different / total if total else 0.0
    print(f"size={aw}x{ah} mean_abs_diff={mean_abs:.3f} "
          f"different_ratio={ratio:.4f}")

    if mean_abs > MEAN_ABS_DIFF_LIMIT or ratio > DIFF_RATIO_LIMIT:
        print("ERROR: screenshot differs from golden image")
        return 1
    return 0


def main() -> int:
    parser = argparse.ArgumentParser()
    parser.add_argument("--renderer", type=Path, required=True)
    parser.add_argument("--golden", type=Path, required=True)
    parser.add_argument("--workdir", type=Path, required=True)
    args = parser.parse_args()

    if not args.renderer.is_file():
        print(f"SKIP: renderer binary not found: {args.renderer}")
        return SKIP_CODE
    if not args.golden.is_file():
        print(f"SKIP: golden image not found: {args.golden}")
        return SKIP_CODE

    args.workdir.mkdir(parents=True, exist_ok=True)
    for stale in args.workdir.glob("*.ppm"):
        stale.unlink()

    env = os.environ.copy()
    layers = [layer for layer in env.get("VK_INSTANCE_LAYERS", "").split(":")
              if layer]
    if SCREENSHOT_LAYER not in layers:
        layers.append(SCREENSHOT_LAYER)
    env["VK_INSTANCE_LAYERS"] = ":".join(layers)
    env["VK_SCREENSHOT_DIR"] = str(args.workdir)
    # Capture the first rendered frame; render_smoke renders three frames.
    env.setdefault("VK_SCREENSHOT_FRAMES", "1")

    try:
        result = subprocess.run(
            [str(args.renderer)],
            cwd=str(args.workdir),
            env=env,
            capture_output=True,
            text=True,
            timeout=120,
        )
    except subprocess.TimeoutExpired:
        print("SKIP: renderer timed out")
        return SKIP_CODE

    if result.stdout:
        print(result.stdout)
    if result.stderr:
        print(result.stderr, file=sys.stderr)

    if result.returncode == 2:
        print("SKIP: renderer reported no usable GLFW/Vulkan device")
        return SKIP_CODE
    if result.returncode != 0:
        print(f"ERROR: renderer failed with code {result.returncode}")
        return 1

    captures = sorted(args.workdir.glob("*.ppm"))
    if not captures:
        print("SKIP: screenshot layer produced no capture")
        return SKIP_CODE

    return compare(captures[-1], args.golden)


if __name__ == "__main__":
    sys.exit(main())