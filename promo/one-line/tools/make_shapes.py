# Copyright (c) the OpenCML Organization
# SPDX-License-Identifier: MIT

"""Writes shapes.js: the outlines of the code font and the strokes of the camel, for the film to extrude.

python make_shapes.py CascadiaMono.ttf ../../logo/vector/camel-mark.svg ../../logo/trace/camel-logo-wordmark.svg ../shapes.js
Cascadia Mono is Copyright (c) Microsoft Corporation, under the SIL Open Font License 1.1.
"""
import json
import re
import string
import sys

from fontTools.pens.svgPathPen import SVGPathPen
from fontTools.ttLib import TTFont
from fontTools.varLib.instancer import instantiateVariableFont

font_file, mark_file, word_file, out_file = sys.argv[1:]
fonts = {}
for name, weight in (("regular", 400), ("bold", 700)):
    font = instantiateVariableFont(TTFont(font_file), {"wght": weight})
    glyphs, cmap = font.getGlyphSet(), font.getBestCmap()
    outlines = {}
    for ch in string.printable[:95]:
        pen = SVGPathPen(glyphs, ntos=lambda v: str(round(v)))
        glyphs[cmap[ord(ch)]].draw(pen)
        outlines[ch] = pen.getCommands()
    fonts[name] = {"advance": glyphs["a"].width, "em": font["head"].unitsPerEm, "outlines": outlines}

svg = open(mark_file, encoding="utf8").read()
mark = {
    "lines": re.findall(r'<path [^>]*?\bd="([^"]+)"', svg),
    "dots": [[float(v) for v in m] for m in re.findall(r'<circle [^>]*?cx="([\d.]+)" cy="([\d.]+)" r="([\d.]+)"', svg)],
}
# the wordmark's letters are the filled paths to the right of the mark
word = [d for d in re.findall(r'<path fill="currentColor" d="([^"]+)"', open(word_file, encoding="utf8").read()) if float(d[1:].split(" ")[0]) > 1100]
with open(out_file, "w", encoding="utf8", newline="\n") as f:
    f.write("// Written by tools/make_shapes.py. Letterforms: Cascadia Mono, (c) Microsoft Corporation, SIL OFL 1.1.\n")
    f.write("const FONTS = " + json.dumps(fonts, separators=(",", ":")) + ";\n")
    f.write("const MARK = " + json.dumps(mark, separators=(",", ":")) + ";\n")
    f.write("const WORD = " + json.dumps(word, separators=(",", ":")) + ";\n")
