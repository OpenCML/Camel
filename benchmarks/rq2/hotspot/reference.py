#!/usr/bin/env python3
# Copyright (c) the OpenCML Organization
# SPDX-License-Identifier: MIT

"""Scalar Rodinia HotSpot recurrence and conversion of flat text grids to NPY."""

import argparse
from pathlib import Path
import struct


def f32(value):
    return struct.unpack("=f", struct.pack("=f", value))[0]


def coefficients(rows, cols):
    thickness = f32(0.0005)
    dy, dx = f32(f32(0.016) / rows), f32(f32(0.016) / cols)
    cap = f32(0.5 * 1.75e6 * thickness * dx * dy)
    rx = f32(dx / (2.0 * 100 * thickness * dy))
    ry = f32(dy / (2.0 * 100 * thickness * dx))
    rz = f32(thickness / f32(f32(100 * dy) * dx))
    max_slope = f32(3.0e6 / (0.5 * thickness * 1.75e6))
    dt = f32(0.001 / max_slope)
    return f32(dt / cap), f32(1 / rx), f32(1 / ry), f32(1 / rz)


def simulate(temperature, power, rows, cols, steps):
    """Return row-major temperatures, using a separate destination each round."""
    if rows <= 0 or cols <= 0 or steps < 0:
        raise ValueError("positive grid dimensions and a nonnegative step count required")
    if rows * cols != len(temperature) or len(temperature) != len(power):
        raise ValueError("grid extents do not match the input counts")
    current = [f32(x) for x in temperature]
    power = [f32(x) for x in power]
    scale, inv_rx, inv_ry, inv_rz = coefficients(rows, cols)
    for _ in range(steps):
        result = []
        for row in range(rows):
            n, s = max(row - 1, 0) * cols, min(row + 1, rows - 1) * cols
            base = row * cols
            for col in range(cols):
                center = current[base + col]
                vertical = f32(current[s + col] + current[n + col]) - 2.0 * center
                west, east = max(col - 1, 0), min(col + 1, cols - 1)
                horizontal = f32(current[base + east] + current[base + west]) - 2.0 * center
                ambient = f32(f32(80.0 - center) * inv_rz)
                gain = power[base + col] + vertical * inv_ry + horizontal * inv_rx + ambient
                result.append(f32(center + scale * gain))
        current = result
    return current


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("rows", type=int)
    parser.add_argument("cols", type=int)
    parser.add_argument("steps", type=int)
    parser.add_argument("temperature", type=Path)
    parser.add_argument("power", type=Path)
    parser.add_argument("output", type=Path)
    args = parser.parse_args()
    import numpy as np

    temperature = [float(value) for value in args.temperature.read_text().split()]
    power = [float(value) for value in args.power.read_text().split()]
    result = simulate(temperature, power, args.rows, args.cols, args.steps)
    args.output.mkdir(parents=True, exist_ok=True)
    for name, values in (("temperature", temperature), ("power", power), ("reference", result)):
        grid = np.array(values, dtype="<f4").reshape((args.rows, args.cols))
        np.save(args.output / f"{name}.npy", grid)


if __name__ == "__main__":
    main()
