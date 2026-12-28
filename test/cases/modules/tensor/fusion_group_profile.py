"""Checks what `std::profile` reports for a fusion group, and that the off path is unchanged.

  group  a training step whose VJP chain is a private `vjp_div_neg` group, for three rounds on
         std::nvm. The profile must report exactly one group row: its attribute and value, its
         three members in execution order, three runs and nine operator executions, with a
         positive time of its own. The members' operators must have no operator row (`tensor:neg`
         in particular), the operator rows plus the group's executions must equal the reported
         operator executions, the step must account for the group once per round, and the same
         program on std::fvm (which has no group kernel) must call the three operators exactly
         three more times each: the executions are counted once, not twice and not zero times.

  none   a program with no division and so no group: the report must be the report of the base
         commit, byte for byte after every measured duration, percentage and byte count is
         replaced by a placeholder and the operator rows are put in a stable order (the table is
         sorted by measured time, so its row order is not a fact). The JSON must have no fusion
         key at all, and `report=false` must print exactly what no pass prints.

A guard that examines zero groups fails `group`: the first check is that the case has a group.

Usage: python fusion_group_profile.py group|none [--camel PATH]   (needs only the standard library)
"""

from __future__ import annotations

import json
import os
import re
import subprocess
import sys
import tempfile
from pathlib import Path

HERE = Path(__file__).resolve().parent
REPO_ROOT = HERE.parents[3]

sys.path.insert(0, str(REPO_ROOT / "test" / "tools"))
from camel_arg import camel_from_argv  # noqa: E402

STEP = HERE / "fusion_group_step.cml"
NONE = HERE / "fusion_group_none.cml"
GOLDEN_TEXT = HERE / "fusion_group_none.profile.golden.txt"
GOLDEN_JSON = HERE / "fusion_group_none.profile.golden.json"
# The goldens are recorded from this tree. `origin` in the JSON is the
# internal node-origin id, not a source position: it moved when stdlib/tensor.cml gained its
# pass declaration (design principles 10.1), which adds nodes to the module's declaration, and
# the golden records the id this tree produces. The source positions the text report prints are
# unchanged and are checked there.
#
# Re-recorded on 2026-10-25: the type table holds one object per type, so an operator execution no
# longer allocates the type objects it asks the table for and its allocator calls fall from three
# per execution to one (`tensor:multiply`: 54 calls for 18 executions before, 18 now). The
# operator call counts, the block payloads, the byte counts and the values the program prints did
# not move: every line the two goldens changed is an allocator-call count.
#
# The text golden moved for the same reason on 2026-10-24: `stdlib/tensor.cml` spells the element
# type of its tensor signatures as an explicit type variable (`func to_bytes::<T>(t: T[...]) when
# is_numeric::<T>()`, design principles 6.1), the `when` reads `is_numeric` from the module
# `types`, so `types` is compiled whenever `tensor` is imported and the report's
# "compilation - self time by phase" table gains that module's five rows (`resolve types` through
# `declare types`). Nothing about this program's graph, its operator rows or their counts moved:
# the five added lines are that table and the diff is only those lines.
#
# Re-recorded on 2026-10-26: a whole-tensor reduction answers its element type (design principles
# 8.3), so the `sum` in this program's step is f32 while the arithmetic around it is f64, and the
# report gains the two conversions that carry it there: `std:op/dtof` and `std:op/ftod`, three calls
# each. That is the whole diff: the operator calls per step rise from 15 to 17 (55 to 61 in all),
# the two new rows take their place in the time-sorted table, and the `w` the program prints is an
# f32 reading. No other row, count, hint, loop or phase line moved.
#
# Re-recorded on 2026-10-26: the entry module is named by its file (design principles 14.2), so the
# phase rows of the program itself name `fusion_group_none` where they named `main` -- `parse`,
# `compile`, `gct`, `declare` and `gir`, five labels, the same durations and the same order. The
# graph name a report prints is the entry function's (`main`), not the module's, so the hint line
# reads `(main)` as it did. That is the whole diff.
#
# Re-recorded on 2026-10-29: `stdlib/autodiff.cml` now declares the local rules of the scalar
# arithmetic and the transform's tags (`#jvp(rule)`, `#transpose(rule)`, `#vjp(rule)`), so
# declaring `autodiff` compiles the two standard-library modules the rule machinery declares in
# -- `graph` and `rewrite` -- and the report's "compilation - self time by phase" table gains
# theirs: sixteen rows, in this order, `resolve types` `resolve graph` `cmo_load graph`
# `resolve rewrite` `cmo_load rewrite` `parse graph` `gct graph` `resolve types` `(counting)`
# `declare graph` `parse rewrite` `gct rewrite` `resolve graph` `resolve types` `(counting)`
# `declare rewrite`. That is the whole diff: the
# operator rows, their counts, the block payloads, the byte counts, the hint, the loop's step
# numbers and the values the program prints did not move, and the JSON golden is untouched.
#
# Re-recorded on 2026-10-31: the ten scalar rules left `stdlib/autodiff.cml` for the ruleset modules
# that own them, so declaring `autodiff` no longer declares the modules the rule machinery lives in
# (`graph` and `rewrite`) and the phase table loses their fourteen rows -- `resolve graph` through
# `declare rewrite`. That is the whole diff: the operator rows, their counts, the block payloads,
# the byte counts, the hint, the loop's step numbers and the values the program prints are the same,
# and the JSON golden is untouched (it carries no phase table). A program that wants a ruleset's
# rules imports the ruleset; `with_grad` is a macro of `autodiff` and does not.
#
# The fourteen rows are the whole of it, and that is what makes the re-record safe: not one number
# the program computes moved -- the first line is still `none steps=3 w=92.44482 value=16.0`, and the
# operator rows, their calls, the block payloads and the byte counts are byte-identical to the
# previous golden. The rows went because `autodiff` stopped declaring rules, so it no longer
# declares the two modules the rule machinery lives in.
#
# Re-recorded on 2026-11-05: `sum_to` takes the target's length instead of the tensor it belongs to
# (ruling 甲), so a pullback asks the primal for its runtime shape -- one `tensor:shape` call per
# `sum_to` -- and the report gains that call, its allocator call, and its row. That is the whole
# diff: operator calls rise 61 -> 70, allocations 54 -> 63 (inside calls 40 -> 49), operators per
# step 17 -> 20, allocations per step 9.0 -> 12.0, and `cpu tensor:shape 9` joins the time-sorted
# table. Nine `sum_to`, nine `shape`: one per call, none shared, because this program runs no
# pass that would hoist it. The values the program prints, the block payloads, the hint, the loop's
# step numbers and every other row are the same, which is what makes the re-record safe. The nine
# calls are the ruling's price on this path and are named as such, not as an improvement.
#
# Re-recorded on 2026-11-29: the record had stopped describing the program it names, and the reading
# that showed it is the one this plan reported (run 20261129_094542_74940_v2kc, `FAIL: the report is
# the recorded report, byte for byte apart from the measured numbers`). Three things moved, and none
# of them is the program's output: the first line is still `none steps=3 w=92.44482 value=16.0`.
# (1) The loop moved from line 29 to line 24, because the entry lost its declared result and the
# `return` that carried it (ee550f53dc, 2026-11-28, "main: the entry declares no value"), so every
# line below it in `fusion_group_none.cml` rose by five -- the hint names the same loop at its new
# position. (2) A member read is an access operator with its form stated at build time
# (`:op/access_key` for a field name, `:op/access` for a position; the operator identity and
# subscript-form work of 2026-11-26, b275999268 and c6e29b3347), so the report gains the rows
# `cpu :op/access 5`, `cpu :op/access_key 10` and `cpu :op/fill 3` (with its three allocator calls),
# and the hint's operator list gains the two access operators: operator calls rise 70 -> 88,
# allocations 63 -> 68 (inside calls 49 -> 54), operators per step 20 -> 25, allocations per step
# 12.0 -> 13.0, and `autodiff:with_grad`'s allocator calls 7 -> 9 -- 18 new calls, all of them the
# three names above. (3) The compilation table is printed in the order the phases ran, and that
# order moved with module resolution (autodiff now resolves before tensor, the order its import is
# written in); the table's rows are the same, in a different order. Every other row, every block
# payload, every byte count and the loop's three rounds are as they were.
#
# Re-recorded on 2026-11-30: the edit block's commit layer writes the record of an operator call at
# the freeze of the draft that built or rewrote it (`GraphDraft::refreshOperRecord`, and the two
# freeze sites in draft_session.cpp and graph_encode.cpp), which is work the commit path did not do
# there before. Three counts moved and nothing else did: allocations 68 -> 75 calls in the run,
# 54 -> 61 inside operator calls, and `cpu autodiff:with_grad`'s own allocator calls 9 -> 16. Every
# other operator row, every call count, every block payload, every byte count, the phase table and
# both printed values are as they were; the two goldens' diff is those three numbers in text and in
# JSON, and the case reads them back: they are the expectation, not a sample.
#
# What the seven are, measured rather than assumed. They are per call, not per step: `with_grad` runs
# once and its allocator calls are 16 at `steps=2`, `steps=3` and `steps=6`, while the run's total
# rises 58 / 75 / 126 with the steps. They are not the record refresh: turning off the whole-graph
# refresh in draft_session.cpp and the encode-path refresh in graph_encode.cpp leaves the row at 16,
# and reserving the stale-node vector the per-node refresh builds leaves it at 16 as well. A
# bisection says where they came from rather than what they are: the row is 9 on 87f408e49c (the
# seventh commit of the edit-block line) and 16 on 05c5d7e0b6 (its tip), and the two commits between
# them that touch the freeze do not build on their own, so the seven are inside that line's eighth
# to fourteenth commits. Naming them one by one needs a call-site sample on the host
# (`CAMEL_ALLOCSHIM_SITES` with `CAMEL_ALLOCSHIM_EVERY=1`, benchmarks/compile/hotspots.py), which
# this tree cannot take on Windows; until that is run the row is recorded, not explained.

# Re-recorded when member reads and constructions stopped being node kinds of their own: a member
# read of a constant place and a construction are operator calls that the node VM runs inline, so
# they are not operator calls of the report. What moved, and nothing else: the rows
# `cpu :op/access 5` and `cpu :op/access_key 10` are gone (operator calls 85 -> 70, the 15 reads),
# operators per step 24 -> 20, the hint names `:op/fill` among the loop body operators, and the run
# makes 4 more allocator calls (68 -> 72, inside operator calls 54 -> 58), all of them
# `autodiff:with_grad`'s own (12 -> 16): they are per call and not per step -- the report's
# allocations per step stay 12.0, and the run's total is 56 / 72 / 120 at steps 2 / 3 / 6. Every
# other row, count, block payload, byte count, phase and both printed values are as they were.
#
# Re-recorded after the training loop was written as a counted `for` loop: it takes its three rounds
# from `for step in 0 .. steps` and reads its final state with `->last`, instead of writing the
# condition in a `while step < steps` loop and destructuring the loop's value directly. The final
# state is the same one, the number of rounds is the same three, and the program prints the same
# `none steps=3 w=92.44482 value=16.0`. The loop hint moves one column right, 24:26 -> 24:27,
# because the loop expression is parenthesized before `->last`; the while comparison's four
# `std:op/lt_l` calls leave the report, the range adds one `std:range/to_range` call (3 allocator
# calls), and the final-state read adds one `std:struct/last_arr` call (0 allocator calls).
# Operator calls fall 70 -> 68 and operators per step 20 -> 19. Allocator calls rise 72 -> 79, and
# 58 -> 60 inside operator calls: `std:range/to_range` adds 3, `autodiff:with_grad` falls 16 -> 15,
# and the remaining 5 are outside operator calls. Every other operator row, the phase table, the
# block payloads, the byte counts and both printed values are as they were.

# The measured numbers a report prints: durations, shares and byte counts. Everything else in the
# report is a count or a name, and must not change.
#
# What the two goldens hold is the report this tree prints, name for name: every operator row and
# the loop hint's operator list spell the core's operators on `std` (`std:io/println`,
# `std:op/add_l`, `std:str/format`, and `std:op/access`, `std:op/access_key`,
# `std:op/fill` in the hint, whose JSON `hints[0].operators` string is the same list), which is the
# protocol `kCoreOperatorProtocol` names; and the compilation table holds the rows the module cache
# writes -- `cache.miss <module>` for each module a run compiles (prelude, types, autodiff, tensor)
# and `commit`. The operator calls, the rows' counts, operators per step (19), allocations per
# step (12.0) and both printed values are the program's own; the row order is this file's sort by name.
TIME = re.compile(r"\b\d+(?:\.\d+)?\s?(?:ns|µs|ms|s)\b")
PERCENT = re.compile(r"\b\d+(?:\.\d+)?%")
BYTES = re.compile(r"\b\d+(?:\.\d+)?\s?(?:KiB|MiB|GiB|B)\b")


# The install this case measures: `--camel <path>` names it; without it this tree's `out/latest/bin/camel`. One rule, in one place: test/tools/camel_arg.py.
CAMEL, ARGV = camel_from_argv(REPO_ROOT)

LAST_STDERR = ""


def not_recorded(stderr: str) -> str:
    """The line a build that keeps no counts prints instead of the report, or ''.

    Release and the profile build each give a case one reading, and exactly one: this is the other.
    The two fragments are quoted from the prints that write it (src/kernel/profile/profile.cpp and the
    modules' refusal sites), so nothing here restates the sentence in other words.
    """
    if "not recorded: " not in stderr or "kept only by a profile build" not in stderr:
        return ""
    for line in stderr.splitlines():
        if "not recorded: " in line:
            return line.strip()
    return ""



def camel_exe() -> str:
    return CAMEL


def run(program: Path, passes: list[str], report: Path | None = None, args: list[str] | None = None):
    env = dict(os.environ)
    env.setdefault("CAMEL_HOME", str(Path(camel_exe()).resolve().parents[1]))
    if report is not None and report.exists():
        report.unlink()
    # Relative to the repository: the profile prints the program's path (source position, hints),
    # and the golden was captured with the same relative path.
    shown = os.path.relpath(program, REPO_ROOT).replace(os.sep, "/")
    argv = [camel_exe(), shown]
    argv.extend(args or [])
    if report is not None:
        argv.extend(["std::profile", "report=true", f'json="{report.as_posix()}"', "top=0"])
    argv.extend(passes)
    proc = subprocess.run(argv, env=env, capture_output=True, text=True, cwd=REPO_ROOT, encoding="utf-8")
    global LAST_STDERR
    LAST_STDERR = proc.stderr
    return proc.returncode, proc.stdout


def profile_json(program: Path, passes: list[str], args: list[str] | None = None):
    with tempfile.TemporaryDirectory() as t:
        report = Path(t) / "profile.json"
        code, out = run(program, passes, report, args)
        said = not_recorded(LAST_STDERR)
        counted = False
        if report.exists():
            doc = json.loads(report.read_text(encoding="utf-8"))
            counted = bool(doc.get("operator_rows"))
        # Release and the profile build each give this case one reading, and exactly one: the report's
        # operator rows, or that line. Both at once, or neither, fails in either build -- the same
        # "exactly one" the plan entries state, read here because the plan only greps this script's
        # stdout and the PASS line is this script's to print.
        if counted == bool(said):
            raise SystemExit(
                f"the run gave both readings or neither: refused={bool(said)} counted={counted}: "
                f"{said or out}"
            )
        if not counted:
            print(f"fusion group profile: PASS -- this build keeps no counts, and the run says so: {said}")
            raise SystemExit(0)
        return code, out, doc


def rows_by_uri(doc: dict) -> dict[str, dict]:
    return {row["uri"]: row for row in doc.get("operator_rows", [])}


def text_value(text: str, label: str) -> str:
    match = re.search(rf"^\s+{re.escape(label)}\s+(.+)$", text, re.MULTILINE)
    return match.group(1).strip() if match else ""


def row_lines(text: str) -> list[str]:
    """The lines of the operator table, without its two header lines."""
    lines = text.splitlines()
    rows: list[str] = []
    inside = False
    for line in lines:
        if line.startswith("operators ("):
            inside = True
            continue
        if inside:
            if not line.strip():
                break
            if line.startswith("  ") and not line.startswith("   "):
                rows.append(line)
    return rows


def normalize_text(text: str) -> str:
    """The report with its measured numbers replaced and its time-sorted table put in order."""
    masked = [
        BYTES.sub("<bytes>", PERCENT.sub("<pct>", TIME.sub("<time>", line))).replace("\\", "/")
        for line in text.splitlines()
    ]
    result: list[str] = []
    i = 0
    while i < len(masked):
        line = masked[i]
        if line.startswith("operators ("):
            result.append(line)
            i += 1
            result.append(masked[i])  # the second header line
            i += 1
            rows: list[str] = []
            trailing: list[str] = []
            while i < len(masked) and masked[i].strip():
                row = masked[i]
                (trailing if row.startswith("  ...") else rows).append(row)
                i += 1
            # The table is sorted by measured time: its row order is not a fact of the report.
            result.extend(sorted(rows))
            result.extend(trailing)
            continue
        result.append(line)
        i += 1
    # The columns are right-aligned to the width of the measured number, so the padding around a
    # masked value is not a fact of the report either: runs of spaces are collapsed on both sides.
    return re.sub(r"[ \t]{2,}", " ", "\n".join(result)).strip() + "\n"


def normalize_json(node):
    if isinstance(node, dict):
        out = {}
        for key, value in node.items():
            if key in ("ns", "first_ns", "overhead_ns", "run_ns", "wall_per_round_ns") or key.endswith("_ns"):
                out[key] = 0
            else:
                out[key] = normalize_json(value)
        return out
    if isinstance(node, list):
        return [normalize_json(v) for v in node]
    return node


def normalize_doc(doc: dict) -> dict:
    out = normalize_json(doc)
    if isinstance(out.get("operator_rows"), list):
        out["operator_rows"].sort(key=lambda row: row["uri"])
    # `origin` is the internal node-origin id, not a source position. Its absolute value is not a
    # property of this program: it moved 615 -> 626 -> 637 -> 659 across three unrelated merges in
    # one day, each time because a stdlib declaration added nodes, while the report said the same
    # thing about the same graph, and each time this golden was the only red. What is a property is
    # the *identity*: the hint and the loop must carry the same id, i.e. the hint is about that
    # loop. Renumber every distinct id by first appearance (`L0`, `L1`, ...), so the relationship is
    # still compared and an unrelated declaration no longer turns this case red. The absolute id
    # stays in the golden file as a record of what the tree emitted when it was regenerated.
    ids: dict[object, str] = {}

    def renumber(node) -> None:
        if isinstance(node, dict):
            for key, value in node.items():
                if key == "origin":
                    node[key] = ids.setdefault(value, f"L{len(ids)}")
                else:
                    renumber(value)
        elif isinstance(node, list):
            for value in node:
                renumber(value)

    renumber(out)
    return out


def main() -> int:
    mode = ARGV[0]
    failures: list[str] = []

    def check(cond: bool, what: str) -> None:
        print(f"{'ok' if cond else 'FAIL'}: {what}")
        if not cond:
            failures.append(what)

    if mode == "group":
        steps = ["--arg", "steps=3"]
        nvm_code, nvm_text, nvm = profile_json(STEP, ["std::nvm"], steps)
        fvm_code, _, fvm = profile_json(STEP, ["std::fvm"], steps)
        check(nvm_code == 0, f"nvm exit code 0 (got {nvm_code})")
        check(fvm_code == 0, f"fvm exit code 0 (got {fvm_code})")

        groups = nvm.get("fusion_groups", [])
        check(len(groups) == 1, f"exactly one fusion group ran (got {len(groups)})")
        group = groups[0] if groups else {}
        check(group.get("key") == "tensor.fusion", f"the row names the attribute (got {group.get('key')})")
        check(group.get("value") == "vjp_div_neg", f"and its value (got {group.get('value')})")
        check(
            group.get("members") == ["tensor:divide", "tensor:multiply", "tensor:neg"],
            f"its members in execution order (got {group.get('members')})",
        )
        check(group.get("runs") == 3, f"one run per round (got {group.get('runs')})")
        check(
            group.get("operator_executions") == 9,
            f"three members on three runs is nine executions (got {group.get('operator_executions')})",
        )
        check(group.get("ns", 0) > 0, f"the group has a time of its own (got {group.get('ns')})")
        check(
            0 < group.get("first_ns", 0) <= group.get("ns", 0),
            f"the first run's time is part of the total (got {group.get('first_ns')} of {group.get('ns')})",
        )

        executions = nvm.get("operator_executions", {})
        calls = nvm["operators"]["calls"]
        check(executions.get("calls") == calls, f"the executions' call part is the operator calls ({executions.get('calls')} vs {calls})")
        check(executions.get("fusion_runs") == 3, f"three group runs (got {executions.get('fusion_runs')})")
        check(executions.get("fusion_operators") == 9, f"nine group executions (got {executions.get('fusion_operators')})")
        check(
            executions.get("executions") == calls + 9,
            f"the total is the calls plus the group's nine (got {executions.get('executions')} vs {calls} + 9)",
        )

        rows = rows_by_uri(nvm)
        check("tensor:neg" not in rows, "the chain's neg has no operator row: it did not run")
        counted = sum(row["calls"] for row in nvm.get("operator_rows", []))
        check(
            counted + executions.get("fusion_operators", 0) == executions.get("executions"),
            f"the rows plus the group equal the executions ({counted} + {executions.get('fusion_operators')} vs {executions.get('executions')})",
        )

        step = nvm["step"]
        step_fusion = nvm.get("step_fusion", {})
        check(step_fusion.get("runs_per_round") == 1.0, f"one group run per step (got {step_fusion.get('runs_per_round')})")
        check(step_fusion.get("operators_per_round") == 3.0, f"three group executions per step (got {step_fusion.get('operators_per_round')})")
        check(
            step_fusion.get("executions_per_round") == step["operators_per_round"] + 3.0,
            f"the step's executions add the group once ({step_fusion.get('executions_per_round')} vs {step['operators_per_round']} + 3)",
        )

        # The reference backend has no group kernel: it ran the members as calls. The difference,
        # over the operators the program itself calls, is exactly the group's executions.
        reference = rows_by_uri(fvm)
        delta = 0
        for uri, row in reference.items():
            if uri.startswith("std:op/"):
                continue  # the loop's condition: std::fvm makes it an instruction, not a call
            delta += row["calls"] - rows.get(uri, {}).get("calls", 0)
        check(
            delta == executions.get("fusion_operators"),
            f"the unfused backend calls the members exactly as often as the group claims ({delta} vs {executions.get('fusion_operators')})",
        )
        check("fusion_groups" not in fvm, "a backend with no kernel reports no group")

        check(
            "fusion groups" in nvm_text and "tensor.fusion=\"vjp_div_neg\"" in nvm_text,
            "the text report has a row naming the group's attribute and value",
        )
        check(
            "tensor:divide, tensor:multiply, tensor:neg" in nvm_text,
            "the row lists the members' operators",
        )
        check(
            "3 runs (9 operator executions)" in nvm_text,
            "the row says how many times the group ran and what it stood for",
        )
        check("of the run, first" in nvm_text, "the row has a time of its own")
        check(
            text_value(nvm_text, "fusion groups").startswith("3 runs in 1 group (9 operator executions)"),
            f"the header agrees ({text_value(nvm_text, 'fusion groups')!r})",
        )
        step_line = text_value(nvm_text, "operator executions per step")
        per_round = step["operators_per_round"]
        expected = f"{per_round + 3:.0f} ({per_round:.0f} calls, 3 in fusion groups"
        check(
            step_line.startswith(expected),
            f"the step line counts the group once per round (got {step_line!r}, wanted {expected!r})",
        )
        check(
            not any(re.match(r"^  (cpu|cuda)\s+tensor:neg\s", line) for line in row_lines(nvm_text)),
            "the operator table has no neg row",
        )
    elif mode == "none":
        # The same command line the golden was captured with, and the back end named: the golden is a
        # record of the **node VM's** report -- the reference every other back end is read against
        # (design principles 10.2) -- so the case writes `std::nvm` instead of leaving the choice to
        # the fallback the run configuration decides. The report's last phase line is the pass written
        # here, which is why the golden says `std::nvm`.
        steps = ["--arg", "steps=3"]
        code, text = run(NONE, [], None, steps + ["std::profile", "top=0", "std::nvm"])
        # Release and the profile build each give this case one reading, and exactly one: the recorded
        # report below, or the line that names what a non-profile build does not keep. What the run just
        # made is the reading, so what is printed here is that line, not a paraphrase of it; a build that
        # printed the report and the line both fails here, as it does in the plan entries.
        said = not_recorded(LAST_STDERR)
        counted = "PROFILE camel" in text
        if counted == bool(said):
            raise SystemExit(
                f"the run gave both readings or neither: refused={bool(said)} counted={counted}: "
                f"{said or text}"
            )
        if said:
            print(f"fusion group profile: PASS -- this build keeps no counts, and the run says so: {said}")
            return 0
        check(code == 0, f"exit code 0 (got {code})")
        check(
            normalize_text(text) == GOLDEN_TEXT.read_text(encoding="utf-8"),
            "the report is the recorded report, byte for byte apart from the measured numbers",
        )

        _, _, doc = profile_json(NONE, ["std::nvm"], steps)
        check("fusion_groups" not in doc, "the JSON has no fusion group")
        check("operator_executions" not in doc, "the JSON has no operator-executions key")
        check(
            normalize_doc(doc) == json.loads(GOLDEN_JSON.read_text(encoding="utf-8")),
            "the JSON is the recorded one, apart from the measured durations",
        )

        plain = run(NONE, [], None, steps)
        quiet = run(NONE, ["std::profile", "report=false", "hints=false"], None, steps)
        check(plain[0] == 0 and quiet[0] == 0, "both runs exit 0")
        check(plain[1] == quiet[1], "report=false prints exactly what no pass prints")
        check("PROFILE camel" not in quiet[1], "the off session prints no report")
        check("fusion" not in quiet[1], "the off session mentions no fusion")
    else:
        raise SystemExit(f"unknown mode {mode!r}")

    if failures:
        print(f"{len(failures)} check(s) failed")
        return 1
    print("fusion group profile: PASS")
    return 0


if __name__ == "__main__":
    sys.exit(main())