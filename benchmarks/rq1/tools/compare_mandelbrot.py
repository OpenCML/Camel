# Copyright (c) the OpenCML Organization
# SPDX-License-Identifier: MIT

"""Compare the Camel program's P1 output against the reference program's P4 output, pixel by pixel.

The two files are different formats for the same picture: P1 is ASCII ('0'/'1' per pixel), P4 packs
each row into bits, MSB first. Only the decoded bitmaps are comparable -- the report page says so.

    python compare_mandelbrot.py <camel P1 file> <reference P4 file>

Prints the headers, the pixel count and the number of pixels that differ, plus the first few
positions, and exits 0 only when nothing differs.
"""

import sys


def read_p1(path):
    with open(path, "rb") as handle:
        tokens = handle.read().split()
    assert tokens[0] == b"P1", tokens[0]
    width, height = int(tokens[1]), int(tokens[2])
    pixels = tokens[3:]
    assert len(pixels) == width * height, (len(pixels), width * height)
    return width, height, [1 if p == b"1" else 0 for p in pixels]


def read_p4(path):
    with open(path, "rb") as handle:
        data = handle.read()
    # Header: magic, width, height, one whitespace, then the packed rows.
    pos = 0
    fields = []
    while len(fields) < 3:
        while data[pos:pos + 1].isspace():
            pos += 1
        start = pos
        while not data[pos:pos + 1].isspace():
            pos += 1
        fields.append(data[start:pos])
    while data[pos:pos + 1].isspace():  # one or more: a CRLF writer adds two
        pos += 1
    width, height = int(fields[1]), int(fields[2])
    row_bytes = (width + 7) // 8
    body = data[pos:pos + row_bytes * height]
    assert len(body) == row_bytes * height, (len(body), row_bytes * height)
    pixels = []
    for row in range(height):
        chunk = body[row * row_bytes:(row + 1) * row_bytes]
        for column in range(width):
            byte = chunk[column // 8]
            pixels.append((byte >> (7 - (column % 8))) & 1)
    return width, height, pixels


def main():
    camel_path, ref_path = sys.argv[1], sys.argv[2]
    cw, ch, camel = read_p1(camel_path)
    rw, rh, ref = read_p4(ref_path)
    print(f"camel P1: {cw}x{ch}  reference P4: {rw}x{rh}")
    if (cw, ch) != (rw, rh):
        print("sizes differ; nothing to compare")
        return 2
    diff = [i for i in range(cw * ch) if camel[i] != ref[i]]
    print(f"pixels: {cw * ch}  differing: {len(diff)}")
    for i in diff[:10]:
        print(f"  ({i // cw},{i % cw}) camel={camel[i]} ref={ref[i]}")
    inside = sum(camel)
    print(f"pixels inside the set (camel): {inside}  (reference): {sum(ref)}")
    return 0 if not diff else 1


if __name__ == "__main__":
    sys.exit(main())