# Copyright (c) the OpenCML Organization
# SPDX-License-Identifier: MIT

"""Cuts the film's fonts out of the variable originals (all SIL OFL, from github.com/google/fonts).

    python make_fonts.py <dir with flex.ttf news.ttf casc.ttf> ../fonts
"""
import io
import sys
from pathlib import Path

from fontTools import subset
from fontTools.ttLib import TTFont
from fontTools.varLib.instancer import instantiateVariableFont

src, out = map(Path, sys.argv[1:])
CUTS = [("flex", f"flex-{w}", dict(wdth=w, wght=1000, opsz=144, GRAD=0, slnt=0)) for w in (25, 40, 60, 80, 100, 125, 151)]
CUTS += [("flex", "label", dict(wdth=100, wght=500, opsz=14, GRAD=0, slnt=0)), ("news", "serif", dict(opsz=72, wght=400)),
         ("casc", "mono", dict(wght=400)), ("casc", "mono-bold", dict(wght=700))]
for file, name, at in CUTS:
    whole = io.BytesIO()
    instantiateVariableFont(TTFont(src / f"{file}.ttf"), at).save(whole)
    whole.seek(0)
    font = TTFont(whole)
    options = subset.Options(layout_features=["kern"], notdef_outline=True, name_IDs=[0, 13, 14])
    cut = subset.Subsetter(options)
    cut.populate(text="".join(map(chr, range(32, 127))) + "×√ᵀ→·’−∞")
    cut.subset(font)
    font.save(out / f"{name}.ttf")
    print(name, (out / f"{name}.ttf").stat().st_size)
