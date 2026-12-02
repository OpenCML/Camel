#!/usr/bin/env python3
# Copyright (c) the OpenCML Organization
# SPDX-License-Identifier: MIT

# Source: Camel-Archive CC2027/eval/scripts/e3_loc.py, copied unchanged below this line.
"""E3, lines and complexity of the Camel and the native implementation of each stage.

    e3_loc.py

Lines: ONE counter for both languages (`code_lines`): a line counts when, after removing comments
(`//` to end of line, `/* ... */`) and the contents of string literals, it still holds a non-blank
character. Blank lines and comment-only lines do not count.

Complexity: decision points per function. For C++ the tool is lizard (CCN: 1 + if, for, while, case,
catch, &&, ||, ?). For Camel the same definition is implemented here (`camel_ccn`): 1 + the number of the
tokens `if`, `for`, `while`, `case`, `&&`, `||`, `??` in the function body outside comments and strings
(`if` covers both the statement and the `if c then a else b` expression; `case` is one arm of a `match`;
`when` clauses of a signature, and calls of higher-order functions such as `filter`/`any`, are not counted,
as lizard does not count a call of std::any_of or a lambda body's callee). A `func` is a top-level
`func name ... { ... }` with its braces matched; its body is everything between them.

Stage ranges are anchored: the first line of each range is checked against an anchor text, so a later pin
whose file moved fails loudly instead of counting the wrong lines.
"""
import csv, io, json, re, sys
from pathlib import Path
sys.path.insert(0, str(Path(__file__).parent))
from common import *

LIZARD = EVAL / "venv-lizard/bin/lizard"
CPP = SRC / "src/passes/opt/generic/generic.cpp"
CPP_OPT = SRC / "src/passes/opt/opt/opt.cpp"
CML = SRC / "stdlib/opt.cml"

# (stage, part, first line, last line, anchor that the first line must contain). Lines are 1-based.
CPP_RANGES = [
    ("fold", "value folding (isFoldable, replaceFoldResult, static access/fill/cast, foldDraft)", 81, 253, "fold"),
    ("fold", "value folding (isFoldable, replaceFoldResult, static access/fill/cast, foldDraft)", 949, 1251, "foldStaticAccess"),
    ("fold", "foldFromTypes (type folder shared with foldTypedOperators; new after adb67e081)", 1474, 1519, "foldFromTypes"),
    ("fold-branch-pruning", "branch pruning done by std::opt::fold (the Camel fold has no counterpart)", 254, 948, "branch pruning"),
    ("cse", "cseDraft", 1252, 1370, "cse"),
    ("dce", "gateInputsSurvive, dceDraft", 1371, 1468, "dce"),
]
CPP_WRAPPERS = {  # pass classes: the registration of the stage; counted with the stage
    "fold": ("ConstantFoldPass::apply", 1520, 1534),
    "cse": ("CommonSubexpressionPass::apply", 1579, 1589),
    "dce": ("DeadCodePass::apply", 1591, 1604),
}
CPP_SHARED = [("armRegions (used by cse)", 61, 80, "armRegions")]


def code_lines(text):
    """Set of 1-based line numbers that hold code."""
    out, i, n, line, has = set(), 0, len(text), 1, False
    state = "code"; quote = None
    while i < n:
        c = text[i]; nx = text[i + 1] if i + 1 < n else ""
        if c == "\n":
            if has: out.add(line)
            line += 1; has = False
            if state == "line": state = "code"
            i += 1; continue
        if state == "code":
            if c == "/" and nx == "/": state = "line"; i += 2; continue
            if c == "/" and nx == "*": state = "block"; i += 2; continue
            if c in "\"'":
                state = "str"; quote = c; has = True; i += 1; continue
            if not c.isspace(): has = True
            i += 1
        elif state == "line":
            i += 1
        elif state == "block":
            if c == "*" and nx == "/": state = "code"; i += 2
            else: i += 1
        elif state == "str":
            if c == "\\": i += 2; continue
            if c == quote or c == "\n": state = "code"
            i += 1
    if has: out.add(line)
    return out


def count_range(lines_with_code, a, b):
    return sum(1 for l in lines_with_code if a <= l <= b)


def strip_comments_strings(text):
    """Same lexer as code_lines but returns text with comments and string contents blanked (newlines kept)."""
    out, i, n = [], 0, len(text)
    state = "code"; quote = None
    while i < n:
        c = text[i]; nx = text[i + 1] if i + 1 < n else ""
        if c == "\n":
            out.append("\n")
            if state == "line": state = "code"
            i += 1; continue
        if state == "code":
            if c == "/" and nx == "/": state = "line"; i += 2; continue
            if c == "/" and nx == "*": state = "block"; i += 2; continue
            if c in "\"'": state = "str"; quote = c; out.append(c); i += 1; continue
            out.append(c); i += 1
        elif state == "line": i += 1
        elif state == "block":
            if c == "*" and nx == "/": state = "code"; i += 2
            else: i += 1
        elif state == "str":
            if c == "\\": i += 2; continue
            if c == quote: state = "code"; out.append(c)
            i += 1
    return "".join(out)


DECISION = re.compile(r"\b(?:if|for|while|case)\b|&&|\|\||\?\?")


def camel_functions(text):
    """[(name, first line, last line, ccn)] for top-level `func` definitions."""
    clean = strip_comments_strings(text)
    res = []
    for m in re.finditer(r"(?m)^(?:export\s+)?(?:with\s*<[^>]*>\s*)?(?:export\s+)?func\s+([A-Za-z_][A-Za-z0-9_]*)", clean):
        start = m.start()
        # also the `with <...>` line above a func belongs to it
        brace = clean.find("{", m.end())
        if brace < 0: continue
        depth, j = 0, brace
        while j < len(clean):
            if clean[j] == "{": depth += 1
            elif clean[j] == "}":
                depth -= 1
                if depth == 0: break
            j += 1
        body = clean[brace:j + 1]
        res.append((m.group(1), clean.count("\n", 0, start) + 1, clean.count("\n", 0, j) + 1,
                    1 + len(DECISION.findall(body))))
    return res


def main():
    result = {"pin": PIN, "counter": "code_lines (comments and blank lines removed)", "stages": {}, "shared": {}}
    # ---------------- Camel
    cml = CML.read_text(encoding="utf-8")
    cml_lines = cml.split("\n")
    code = code_lines(cml)
    marks = {}
    for stage, text in [("cse", "// ---- common subexpressions ----"), ("dce", "// ---- dead values ----"),
                        ("fold", "// ---- constant folding ----"), ("saturate", "// ---- saturation ----")]:
        idx = [i + 1 for i, l in enumerate(cml_lines) if l.strip() == text]
        assert len(idx) == 1, (stage, text)
        marks[stage] = idx[0]
    first = marks["cse"]
    shared_hdr = [i + 1 for i, l in enumerate(cml_lines) if l.strip().startswith("// ---- reading a node as the key")]
    assert shared_hdr, "shared section header not found"
    order = ["cse", "dce", "fold", "saturate"]
    bounds = {}
    for k, s in enumerate(order):
        e = marks[order[k + 1]] - 1 if k + 1 < len(order) else len(cml_lines)
        bounds[s] = (marks[s], e)
    funcs = camel_functions(cml)
    result["shared"]["camel"] = dict(lines=count_range(code, 1, first - 1),
                                     range=[1, first - 1], note="imports, op_text, type_text, all_nodes (used by cse, dce, fold)")
    for s in order:
        a, b = bounds[s]
        fs = [dict(name=n, first=f, last=l, ccn=c) for n, f, l, c in funcs if a <= f <= b]
        # the `with <...>` header line of a func is code of the stage; count whole range
        result["stages"].setdefault(s, {})["camel"] = dict(
            file="stdlib/opt.cml", range=[a, b], lines=count_range(code, a, b), functions=fs,
            max_ccn=max([f["ccn"] for f in fs], default=0), mean_ccn=round(sum(f["ccn"] for f in fs) / len(fs), 2) if fs else 0,
            total_ccn=sum(f["ccn"] for f in fs))
    # ---------------- C++
    cpp = CPP.read_text(encoding="utf-8")
    cpp_lines = cpp.split("\n")
    ccode = code_lines(cpp)
    def check(a, anchor):
        # the anchor must appear within the 3 lines starting at a
        assert any(anchor in cpp_lines[a - 1 + k] for k in range(3)), (a, anchor, cpp_lines[a - 1:a + 2])
    for stage, part, a, b, anchor in CPP_RANGES:
        check(a, anchor)
    for name, a, b in [(v[0], v[1], v[2]) for v in CPP_WRAPPERS.values()]:
        check(a, name.split("::")[0])
    lz = run([LIZARD, "-l", "cpp", "--csv", str(CPP)], timeout=120)
    assert lz["rc"] == 0, lz["err"]
    rows = list(csv.reader(io.StringIO(lz["out"])))
    # lizard csv: NLOC,CCN,token,PARAM,length,location,file,function,long_name,start,end
    lfuncs = [dict(nloc=int(r[0]), ccn=int(r[1]), name=r[7], first=int(r[9]), last=int(r[10])) for r in rows if len(r) >= 11]
    def lz_in(a, b):
        return [f for f in lfuncs if a <= f["first"] and f["last"] <= b]
    for stage in ("fold", "fold-branch-pruning", "cse", "dce"):
        parts = [(p, a, b) for s, p, a, b, _ in CPP_RANGES if s == stage]
        ranges = [[a, b] for _, a, b in parts]
        if stage in CPP_WRAPPERS:
            ranges.append([CPP_WRAPPERS[stage][1], CPP_WRAPPERS[stage][2]])
        lines = sum(count_range(ccode, a, b) for a, b in ranges)
        fs = [f for a, b in ranges for f in lz_in(a, b)]
        entry = dict(file="src/passes/opt/generic/generic.cpp", ranges=ranges, parts=[p for p, _, _ in parts], lines=lines,
                     functions=fs, max_ccn=max([f["ccn"] for f in fs], default=0),
                     mean_ccn=round(sum(f["ccn"] for f in fs) / len(fs), 2) if fs else 0, total_ccn=sum(f["ccn"] for f in fs))
        result["stages"].setdefault(stage, {})["native"] = entry
    result["shared"]["native"] = [dict(what=w, range=[a, b], lines=count_range(ccode, a, b)) for w, a, b, _ in CPP_SHARED]
    # saturate: the native pass is a wrapper that runs the Camel library pass
    ocpp = CPP_OPT.read_text(encoding="utf-8")
    start = next(i + 1 for i, l in enumerate(ocpp.split("\n")) if l.startswith("OptimizeSaturatePass::apply"))
    end = start
    while not ocpp.split("\n")[end - 1].startswith("}"): end += 1
    ocode = code_lines(ocpp)
    lo = run([LIZARD, "-l", "cpp", "--csv", str(CPP_OPT)], timeout=60)
    orows = [r for r in csv.reader(io.StringIO(lo["out"])) if len(r) >= 11 and "OptimizeSaturatePass::apply" in r[7]]
    result["stages"]["saturate"]["native"] = dict(
        file="src/passes/opt/opt/opt.cpp", ranges=[[start - 1, end]], lines=count_range(ocode, start - 1, end),
        functions=[dict(nloc=int(r[0]), ccn=int(r[1]), name=r[7]) for r in orows],
        max_ccn=max([int(r[1]) for r in orows], default=0),
        note="std::opt::saturate is a wrapper that runs the Camel pass opt::saturate (applyRegisteredPass); there is no separate native implementation of the rules")
    write_json(OUT / "e3_loc.json", result)
    print(f"{'stage':22} {'camel lines':>11} {'native lines':>12} {'camel max/mean ccn':>20} {'native max/mean ccn':>20}")
    for s, v in result["stages"].items():
        c, n = v.get("camel"), v.get("native")
        print(f"{s:22} {c['lines'] if c else '-':>11} {n['lines'] if n else '-':>12} "
              f"{(str(c['max_ccn'])+'/'+str(c['mean_ccn'])) if c else '-':>20} {(str(n['max_ccn'])+'/'+str(n.get('mean_ccn','-'))) if n else '-':>20}")


main()
