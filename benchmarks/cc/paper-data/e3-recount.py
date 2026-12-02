#!/usr/bin/env python3
# Copyright (c) the OpenCML Organization
# SPDX-License-Identifier: MIT

# Produces the per-stage line counts the paper's E3 table reads, with the same counter the archive's
# eval script used (a line counts when, after removing comments and string-literal contents, a
# non-blank character remains), for both the Camel library and the native side at one tip.
# The paper quotes the fold stage's skeleton: the 407-line column and the 456-line one.
# Needs: the three source files as arguments (the Camel stage file, the native generic file, the
# native opt file) and nothing else -- it reads them and prints the table; it never runs the compiler.
# Usage: python e3-recount.py <cml> <generic.cpp> <opt.cpp>
"""E3 per-stage line count at a given tip, by the SAME counter the archive used.

Counter, ranges and stage order are taken from Camel-Archive/CC2027/eval/scripts/e3_loc.py
(29ea0a011): `code_lines` (a line counts when, after removing `//`, `/* */` and string-literal
contents, a non-blank character remains) and the Camel stage ranges (a stage runs from its
`// ---- <stage> ----` header to the line before the next header).

The native side at this tip is one file with the same function names the archive script's ranges
name, so a stage is counted as the union of its named functions' [first, last] lines. That is not
byte-comparable with the archive's hardcoded ranges; it is the same counter over the same
functions.

usage: e3_recount.py <cml> <generic.cpp> <opt/opt.cpp>
"""
import json
import re
import sys
from pathlib import Path


def code_lines(text):
    out, i, n, line, has = set(), 0, len(text), 1, False
    state, quote = "code", None
    while i < n:
        c = text[i]
        nx = text[i + 1] if i + 1 < n else ""
        if c == "\n":
            if has:
                out.add(line)
            line += 1
            has = False
            if state == "line":
                state = "code"
            i += 1
            continue
        if state == "code":
            if c == "/" and nx == "/":
                state = "line"
                i += 2
                continue
            if c == "/" and nx == "*":
                state = "block"
                i += 2
                continue
            if c in "\"'":
                state, quote, has = "str", c, True
                i += 1
                continue
            if not c.isspace():
                has = True
            i += 1
        elif state == "line":
            i += 1
        elif state == "block":
            if c == "*" and nx == "/":
                state, i = "code", i + 2
            else:
                i += 1
        elif state == "str":
            if c == "\\":
                i += 2
                continue
            if c == quote or c == "\n":
                state = "code"
            i += 1
    if has:
        out.add(line)
    return out


def count(code, a, b):
    return sum(1 for l in code if a <= l <= b)


def strip_comments_strings(text):
    out, i, n = [], 0, len(text)
    state, quote = "code", None
    while i < n:
        c = text[i]
        nx = text[i + 1] if i + 1 < n else ""
        if c == "\n":
            out.append("\n")
            if state == "line":
                state = "code"
            i += 1
            continue
        if state == "code":
            if c == "/" and nx == "/":
                state = "line"
                i += 2
                continue
            if c == "/" and nx == "*":
                state = "block"
                i += 2
                continue
            if c in "\"'":
                state, quote = "str", c
                out.append(c)
                i += 1
                continue
            out.append(c)
            i += 1
        elif state == "line":
            i += 1
        elif state == "block":
            if c == "*" and nx == "/":
                state, i = "code", i + 2
            else:
                i += 1
        elif state == "str":
            if c == "\\":
                i += 2
                continue
            if c == quote:
                state = "code"
                out.append(c)
            i += 1
    return "".join(out)


def camel_stages(path):
    text = path.read_text(encoding="utf-8")
    lines = text.split("\n")
    code = code_lines(text)
    marks = {}
    for stage, word in [
        ("cse", "common subexpressions"),
        ("dce", "dead values"),
        ("fold", "constant folding"),
        ("algebra", "algebraic simplification"),
        ("saturate", "saturation"),
        ("inline", "inlining"),
    ]:
        tag = "// ---- " + word + " ----"
        idx = [i + 1 for i, l in enumerate(lines) if l.strip() == tag]
        assert len(idx) == 1, (stage, tag, idx)
        marks[stage] = idx[0]
    order = ["cse", "dce", "fold", "algebra", "saturate", "inline"]
    res, shared_end = {}, marks["cse"] - 1
    for k, s in enumerate(order):
        a = marks[s]
        b = marks[order[k + 1]] - 1 if k + 1 < len(order) else len(lines)
        res[s] = dict(first=a, last=b, lines=count(code, a, b))
    return res, dict(first=1, last=shared_end, lines=count(code, 1, shared_end), total=len(lines))


FN = re.compile(r"^(?:[A-Za-z_][A-Za-z0-9_:<>, *&]*\s+)?([A-Za-z_][A-Za-z0-9_]*(?:::[A-Za-z_][A-Za-z0-9_]*)?)\s*\(")


def depth_at(clean):
    """Brace depth at each character position (0 outside any function)."""
    out = [0] * (len(clean) + 1)
    d = 0
    for i, ch in enumerate(clean):
        out[i] = d
        if ch == "{":
            d += 1
        elif ch == "}":
            d -= 1
    out[len(clean)] = d
    return out


def definition(clean, depths, name):
    """[first, last] lines of the definitions of `name` at brace depth 0, or None."""
    hits = []
    for m in re.finditer(r"\b" + re.escape(name) + r"\s*\(", clean):
        head = clean.rfind("\n", 0, m.start()) + 1
        # a definition: at depth 0, no `;` between the line start and the name, and the `{` comes
        # before any `;`
        if depths[m.start()] > 1 or ";" in clean[head:m.start()]:
            continue
        brace = clean.find("{", m.end())
        semi = clean.find(";", m.end())
        if brace < 0 or (semi >= 0 and semi < brace):
            continue
        depth, j = 0, brace
        while j < len(clean):
            if clean[j] == "{":
                depth += 1
            elif clean[j] == "}":
                depth -= 1
                if depth == 0:
                    break
            j += 1
        hits.append([clean.count("\n", 0, m.start()) + 1, clean.count("\n", 0, j) + 1])
    return hits


def functions(path):
    text = path.read_text(encoding="utf-8")
    clean = strip_comments_strings(text)
    return clean, depth_at(clean), code_lines(text), len(text.split("\n"))


STAGES = {
    "fold": ["isFoldable", "replaceFoldResult", "foldStaticAccess", "foldDraft", "foldFromTypes",
             "foldTypedOperators", "ConstantFoldPass::apply"],
    "cse": ["cseDraft", "CommonSubexpressionPass::apply"],
    "dce": ["gateInputsSurvive", "dceDraft", "DeadCodePass::apply"],
    "fold-branch-pruning": ["keepBranchForEffects", "holdsNoValue", "fitsConstantBudget",
                            "staticValueOf", "isSyncWaitingGate", "staticArmOf",
                            "joinBlockFragments", "pruneBranch", "placeLostStatements"],
    "shared (used by cse)": ["armRegions"],
}


def native(cpp):
    clean, depths, code, total = functions(cpp)
    res = {}
    for stage, names in STAGES.items():
        rows, missing = [], []
        for n in names:
            got = definition(clean, depths, n)
            if not got:
                missing.append(n)
                continue
            for a, b in got:
                rows.append(dict(name=n, first=a, last=b, lines=count(code, a, b)))
        res[stage] = dict(functions=rows, missing=missing, lines=sum(r["lines"] for r in rows))
    return res, total, len(code)


def main():
    cml = Path(sys.argv[1])
    cpp = Path(sys.argv[2])
    opt = Path(sys.argv[3])
    stages, shared = camel_stages(cml)
    nat, cpp_total, cpp_code = native(cpp)
    sat_clean, sat_depths, sat_code, sat_total = functions(opt)
    sat_rows = [dict(name="OptimizeSaturatePass::apply", first=a, last=b, lines=count(sat_code, a, b))
                for a, b in (definition(sat_clean, sat_depths, "OptimizeSaturatePass::apply") or [])]
    nat["saturate"] = dict(functions=sat_rows, missing=[], lines=sum(r["lines"] for r in sat_rows),
                           file=str(opt.name), file_lines=sat_total)
    out = dict(camel_file=str(cml), camel_total_lines=shared["total"],
               camel_shared=shared, camel_stages=stages,
               cpp_file=str(cpp), cpp_total_lines=cpp_total, cpp_code_lines=cpp_code,
               cpp_stages=nat)
    print(json.dumps(out, ensure_ascii=False, indent=1))


main()


