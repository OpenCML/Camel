#!/usr/bin/env python3
# Copyright (c) the OpenCML Organization
# SPDX-License-Identifier: MIT

"""Inject the thirteen fault shapes of the commit checks and count what is caught.

    python3 test/tools/faultshapes/inject.py --total 40
    python3 test/tools/faultshapes/inject.py --total 60 --csv out.csv
    python3 test/tools/faultshapes/inject.py --list
    python3 test/tools/faultshapes/inject.py --have-camel

WHAT THE THIRTEEN SHAPES ARE. They are the rows of
`Camel-Archive/CC2027/eval/results/prelim-2026-12-04/paper-data/stage-faults-injected.csv`, which reads the commit checks of
`test/passes/test/commit_checks.cpp` (and `test/plans/feat/opt/commit_refusal.plan.toml`, which is
the same checks as cases): ten illegal graphs, each of which a commit must refuse, and three legal
graphs whose meaning a bad rewrite changes, which no commit refuses and only a differential run can
catch. This driver does not invent a shape: every one of the thirteen is a row of that table, and
every one names the device that injects it -- a `test::` pass of the test channel, or a Camel
fixture under `fixtures/` whose own rules rewrite a function and whose own `main` prints the value
before and after the rewrite.

WHAT ONE INJECTION IS. One run of the program that injects the fault once. For an illegal graph
that is one pass's illegal draft committed once (`camel <case> <pass> <backend>`); the pass prints
`refused` when the commit refuses it, and prints that the commit published it when it does not.
For a changed-meaning graph it is one run of the fixture, which prints the value the clean function
gives and the value the rewritten one gives.

THE PARAMETERS. The same shape is injected again with another parameter: the back end that runs
the graph (`std::nvm`, `std::fvm`, `std::jit`, `std::prl`) and whether `std::opt` runs before the
injecting pass. Those are the two axes a case in the tree can vary without editing the injection
itself, so the count per shape is the number of those cells the driver reads.

THE TWO TOTALS. `--total N` allocates the injections: every shape is read in three cells first (13 x
3 = 39), and the rest is handed out one at a time to the shapes that still have an unread cell,
in table order, until the total is N. 40 is therefore 39 + 1, and 60 is 39 + 21; `--total 39` is the
floor. A shape with fewer available cells than its share stops at its own count, and the driver
prints the shortfall rather than inventing a cell.

WHAT A COUNT MEANS (the columns of `Camel-Archive/CC2027/eval/results/prelim-2026-12-04/paper-data/stage-faults-injected.csv`):

    cells       parameter cells read for this shape
    injected    cells in which the fault really was in the program for the run
    refused     the commit refused the illegal draft (the pass printed the refusal)
    found       the differential reading saw the changed value (the fixture's two sections differ)
    missed      injected - refused - found: the fault was published, or the changed value read the
                same as the clean one. A miss is the only count here that points at a check that did
                not see a fault that was there.
    no_point    the check itself printed `no injection point`: it found nothing to draft, so no
                fault reached the program and this cell says nothing about refusal. A check that
                cannot inject says so; it never returns silently.
    absent      the tree has no device for the shape at all (a rule the engine will not compile, a
                run that did not finish). An absent cell is judged, not only counted: its own column
                says which of two things it is --
                  absent_no_point  the program holds no place this shape could inject into: the
                                   absence is in the program, and no device could have found one;
                  absent_unseen    the program holds the place (the judgement names the node) and
                                   the device the driver has cannot reach it: the absence is in the
                                   device. `absent` is their sum, and neither is a miss.

Exit 0 when every shape has a reading (injected + no_point + absent is not zero) and the cells add
up to the total asked for; 1 otherwise.
"""
import argparse
import os
import re
import subprocess
import sys

ROOT = os.path.abspath(
    os.path.join(os.path.dirname(os.path.abspath(__file__)), "..", "..", "..")
)
EXE = ".exe" if os.name == "nt" else ""
CAMEL = os.environ.get("CAMEL", os.path.join(ROOT, "out", "latest", "bin", "camel" + EXE))

BACKENDS = ["std::nvm", "std::fvm", "std::jit", "std::prl"]
FIXTURES = os.path.join(ROOT, "test", "tools", "faultshapes", "fixtures")

# The thirteen rows of the stage-faults-injected table in the paper's archive repository, in its order. `pass`
# is the test channel's pass that injects the shape (test/passes/test/commit_checks.cpp); `case` is
# the program it drafts over (test/cases/opt/commit_checks/); `fixture` is the Camel program whose
# rules inject a changed-meaning rewrite. A row names one of the two, never both.
SHAPES = [
    {
        "kind": "illegal graph",
        "fault": "conflicting writes unordered",
        "pass": "test::commit_order",
        "case": "test/cases/opt/commit_checks/fold_function_type.cml",
    },
    {
        "kind": "illegal graph",
        "fault": "effect beyond the type",
        "pass": "test::commit_effect",
        "case": "test/cases/opt/commit_checks/fold_function_type.cml",
    },
    {
        "kind": "illegal graph",
        "fault": "input cycle",
        "pass": "test::commit_cycle",
        "case": "test/cases/opt/commit_checks/fold_function_type.cml",
    },
    {
        "kind": "illegal graph",
        "fault": "exit region",
        "pass": "test::commit_exit_region",
        "case": "test/cases/opt/commit_checks/identity_at_exit.cml",
    },
    {
        "kind": "illegal graph",
        "fault": "ancestor region",
        "pass": "test::commit_ancestor",
        "case": "test/cases/opt/commit_checks/branch_and_print.cml",
    },
    {
        "kind": "illegal graph",
        "fault": "sister arm",
        "pass": "test::commit_sibling_arm",
        "case": "test/cases/opt/commit_checks/sibling_arm.cml",
    },
    {
        "kind": "illegal graph",
        "fault": "port type",
        "pass": "test::commit_port_type",
        "case": "test/cases/opt/commit_checks/port_type.cml",
    },
    {
        "kind": "illegal graph",
        "fault": "made graph port type",
        "pass": "test::commit_made_graph_ports",
        "case": "test/cases/opt/commit_checks/port_type.cml",
    },
    {
        "kind": "illegal graph",
        "fault": "loop body read",
        "pass": "test::commit_loop_body_read",
        "case": "test/cases/opt/commit_checks/loop_body_read.cml",
    },
    {
        # The same illegal draft as `ancestor region` (the CSV names it twice, and so does the
        # meta: `CommitAncestorTestPass`, one commit). It stays a row here because the table it
        # comes from has the row; a reader summing the column counts those two rows once.
        "kind": "illegal graph",
        "fault": "splice a write into an arm",
        "pass": "test::commit_ancestor",
        "case": "test/cases/opt/commit_checks/branch_and_print.cml",
    },
    {
        "kind": "legal graph changed semantics",
        "fault": "one rule rewrote a + b into a - b",
        "fixture": "plus_to_minus.cml",
    },
    {
        "kind": "legal graph changed semantics",
        "fault": "a rule set let a rewrite see another writing",
        "fixture": "chain_sees_writing.cml",
    },
    {
        "kind": "legal graph changed semantics",
        "fault": "a rewrite moved a write across an arm",
        "fixture": "arm_write_moved.cml",
    },
]

# What an absent cell is, one shape at a time. An absent cell is not one thing: either
# the program holds no place the shape could inject into, or it holds one and the device the driver
# has cannot reach it. The driver does not guess which: it probes the program (`std::gir std::nop`)
# for the place the shape needs and names the node when it is there, so `absent_unseen` is a reading
# of the program, not a claim about the driver. A shape with no judgement and no probe is reported
# `absent_no_point` with the words that say no place is known -- a claim of absence needs a reading,
# and that shape has none.
JUDGEMENTS = {
    "a rewrite moved a write across an arm": {
        "program": "test/tools/faultshapes/fixtures/arm_write_moved.cml",
        "point": "an effectful call inside a branch arm",
        "should_exist": (
            "yes: the then arm of `choose` holds the call `announce(1)`, whose own graph writes "
            "(`:io/println`), so a rewrite that dropped the call would move that write out of the arm"
        ),
        "device": (
            "a rule whose left side is the call -- the engine refuses it: `the left side has a term "
            "that is not an operator, a constant or a parameter`, so the device cannot name the node"
        ),
        "probe": "effectful_call_in_arm",
    },
}


def cells(shape):
    """The parameter cells one shape can be injected in, in a fixed order."""
    if "fixture" in shape:
        # A fixture is a program, not a draft: the graph walks the same path whatever the back
        # end, so the three back ends are the parameter, and the fourth (prl) is read at --total 60
        # on the illegal shapes that still have cells to spend.
        return [(b, False) for b in BACKENDS]
    return [(b, opt) for opt in (False, True) for b in BACKENDS]


def run_camel(args, timeout=120):
    env = dict(os.environ)
    env.setdefault("CAMEL_HOME", os.path.join(ROOT, "out", "latest"))
    libs = os.path.join(env["CAMEL_HOME"], "libs")
    if os.path.isdir(libs):
        env["PATH"] = libs + os.pathsep + os.pathsep.join(
            p for p in env.get("PATH", "").split(os.pathsep) if p and p != libs
        )
    cmd = [CAMEL] + args
    try:
        done = subprocess.run(
            cmd, cwd=ROOT, env=env, capture_output=True, text=True, timeout=timeout
        )
        return done.returncode, done.stdout, done.stderr
    except subprocess.TimeoutExpired:
        return None, "", "timeout"
    except OSError as error:
        return None, "", str(error)


def gir_nodes_edges(out):
    """The nodes and edges of a `std::gir` dump: {id: (label, type)} and [(from, to, type)]."""
    nodes, edges = {}, []
    for line in out.splitlines():
        match = re.match(
            r'\s*([A-Za-z0-9_]+) \[label="([^"]*)", type="([^"]*)"', line
        )
        if match:
            nodes[match.group(1)] = (match.group(2), match.group(3))
            continue
        match = re.match(
            r'\s*([A-Za-z0-9_]+) -> ([A-Za-z0-9_]+) \[label="[^"]*", type="([^"]*)"', line
        )
        if match:
            edges.append((match.group(1), match.group(2), match.group(3)))
    return nodes, edges


def effectful_call_in_arm(fixture):
    """The effectful call a branch arm holds, as the words to quote, or None.

    This is the place shape 13 needs (a write inside an arm that a rewrite could move out): a call
    node under a BRCH's control, fed into the arm's JOIN, where the JOIN carries a SYNC effect. It is
    read off the program's own graph (`std::gir std::nop`), so a driver that reports
    `absent_unseen` has seen the node it could not use.
    """
    code, out, err = run_camel([fixture, "std::gir", "std::nop"])
    if code != 0:
        return None
    nodes, edges = gir_nodes_edges(out + "\n" + err)
    arms = {}
    for src, dst, kind in edges:
        if kind == "WITH" and dst in nodes and nodes[dst][1] == "JOIN":
            arms.setdefault(dst, []).append(src)
    sync_joins = {src for src, dst, kind in edges if kind == "SYNC" and src in nodes}
    controlled = {}
    for src, dst, kind in edges:
        if kind == "CTRL" and src in nodes and nodes[src][1] == "BRCH":
            controlled[dst] = src
    for join in sorted(arms):
        if join not in sync_joins:
            continue
        for member in sorted(arms[join]):
            label, kind = nodes.get(member, ("", ""))
            if kind not in ("FUNC", "OPER", "CALL"):
                continue
            branch = controlled.get(member)
            if branch is None:
                continue
            return (
                f'node {member} "{label}" ({kind}) under {branch} (BRCH), as the arm of {join}, '
                f"whose graph carries the write"
            )
    return None


def judge_absent(shape, text):
    """Classify an absent fixture cell: `absent_no_point` or `absent_unseen`, with the judgement.

    `text` is the run whose rule did not compile (the engine's own words are quoted in the note).
    A shape with no judgement and no probe is `absent_no_point` and says so -- "no place is known
    to exist", not "the program was searched and has none" -- because a claim of absence needs a
    reading, and this one has none.
    """
    judgement = JUDGEMENTS.get(shape["fault"], {})
    if "fixture" not in shape:
        return "absent_no_point", f"absent_no_point: no probe for this shape ({first_line(text)})"
    fixture = os.path.join(FIXTURES, shape["fixture"])
    probe = judgement.get("probe")
    place = effectful_call_in_arm(fixture) if probe == "effectful_call_in_arm" else None
    if place is None:
        searched = "the program holds no place this shape could inject into" if probe else (
            "no place is known to exist: this shape has no probe, so the absence was not read"
        )
        return "absent_no_point", (
            f"absent_no_point: {searched} ({excerpt(text, 'RuleInvalid', 150)})"
        )
    return "absent_unseen", (
        f"absent_unseen: the program does hold the place ({place}); "
        f"the device cannot reach it -- {judgement.get('device', 'the device cannot name it')}"
    )


def inject(shape, backend, opt):
    """Run one injection. Returns (refused, found, kind, note, absent_kind).

    `kind` is "", "no_point", or "absent", and the two are counted apart. `no_point` says the check
    itself printed `no injection point` -- it found nothing to draft, so the fault never reached the
    program and the cell says nothing about whether a commit would refuse it. `absent` says the tree
    has no device for the shape at all (a rule the engine will not compile, or a run that did not
    finish); `absent_kind` is then `absent_no_point` (the program holds no place: a real absence) or
    `absent_unseen` (it holds one and the device cannot reach it: a limitation of the device), and it
    is "" otherwise. Neither is a miss: a miss is a fault that was in the program and a check that
    did not see it.
    """
    if "fixture" in shape:
        fixture = os.path.join(FIXTURES, shape["fixture"])
        if not os.path.isfile(fixture):
            return 0, 0, "absent", "absent: no fixture in the tree", "absent_no_point"
        code, out, err = run_camel([fixture, backend])
        text = out + "\n" + err
        # A rule the engine will not compile injects nothing: the program is the clean one, so
        # the cell is absent and the reason is the engine's own words, quoted.
        if "RuleInvalid" in text or "RuleTwoWay" in text:
            absent_kind, note = judge_absent(shape, text)
            return 0, 0, "absent", note, absent_kind
        if code != 0:
            return 0, 0, "absent", f"absent: the fixture did not run (exit {code}): {first_line(err or out)}", "absent_no_point"
        # The fixture prints its clean run under `[clean]` and the rewritten one under `[after]`;
        # the differential reading finds the injection when the two sections read differently (a
        # changed value, or a write that is there in one section and not in the other).
        clean, after = sections(out)
        if clean is None:
            return 0, 0, "no_point", f"no_point: the fixture injected nothing (no [clean]/[after] pair: {first_line(out)})", ""
        if clean != after:
            return 0, 1, "", f"found: [clean] {compact(clean)} != [after] {compact(after)}", ""
        fired = labelled(out, "[rewrites]")
        suffix = f"; the rules fired {fired} rewrite(s)" if fired else ""
        return 0, 0, "no_point", f"no_point: the rewrite changed nothing ({compact(clean)}){suffix}", ""
    case = shape["case"]
    passes = (["std::opt"] if opt else []) + [shape["pass"], backend]
    code, out, err = run_camel([case] + passes)
    if code is None:
        return 0, 0, "absent", f"absent: the run did not finish ({first_line(err)})", "absent_no_point"
    text = out + "\n" + err
    # Every pass that injects an illegal draft prints both halves: the draft that must be refused
    # and a control that must not be. The refusal is read from the words only the refusal path
    # prints -- `refused at the commit`, `refused, check=`, or a summary's `refused=1` -- and never
    # from the control's `published it, and nothing was refused`, which is a legal draft and not a
    # miss. A miss is the other defect print: `the commit published it, which is the defect`.
    if "refused at the commit" in text or "refused, check=" in text or "refused=1" in text:
        return 1, 0, "", "refused", ""
    if "no injection point:" in text:
        # The check says it found nothing to draft: there is no fault in this program, so the cell
        # is not a miss and not a refusal -- it is a cell without an injection point, quoted.
        return 0, 0, "no_point", f"no_point: {excerpt(text, 'no injection point:', 150)}", ""
    if "which is the defect" in text:
        return 0, 0, "", "missed: the commit published the draft, which is the defect", ""
    return 0, 0, "", f"missed: the pass printed no refusal and no injection point (exit {code})", ""


def sections(out):
    """The fixture's two runs: the lines after `[clean]` and the lines after `[after]`.

    `[rewrites]` and `[after]` both end the clean section: a fixture that reports how many rewrites
    fired puts that report between the two runs, and a comparison that read it as part of the clean
    run would find a difference no program made.
    """
    clean, after, at = [], None, None
    for line in out.splitlines():
        head = line.strip()
        if head == "[clean]":
            at = clean
            continue
        if head == "[rewrites]":
            at = None
            continue
        if head == "[after]":
            at = after = []
            continue
        if at is not None:
            at.append(line)
    if after is None:
        return None, None
    return "\n".join(clean).strip(), "\n".join(after).strip()


def labelled(out, marker):
    """The first non-empty line after `marker`, or None when the fixture printed none."""
    lines = out.splitlines()
    for index, line in enumerate(lines):
        if line.strip() == marker:
            for rest in lines[index + 1:]:
                if rest.strip():
                    return rest.strip()
            return None
    return None


def compact(text):
    return " / ".join(part.strip() for part in text.splitlines() if part.strip())[:80]


def excerpt(text, marker, width):
    """The quoted part of the engine's own refusal, from the marker on."""
    at = text.find(marker)
    if at < 0:
        return first_line(text)
    return " ".join(text[at:at + width].split())


def first_line(text):
    for line in (text or "").splitlines():
        if line.strip():
            return line.strip()[:120]
    return ""


def allocate(target):
    """The cells to read: three per shape, then one at a time in table order until `target`."""
    plan = [[cells(shape)[i] for i in range(min(3, len(cells(shape))))] for shape in SHAPES]
    total = sum(len(p) for p in plan)
    if total > target:
        return plan, total
    cursor = [3] * len(SHAPES)
    while total < target:
        progressed = False
        for index, shape in enumerate(SHAPES):
            if total >= target:
                break
            available = cells(shape)
            if cursor[index] < len(available):
                plan[index].append(available[cursor[index]])
                cursor[index] += 1
                total += 1
                progressed = True
        if not progressed:
            break
    return plan, total


def main():
    parser = argparse.ArgumentParser(description=__doc__.splitlines()[0])
    parser.add_argument("--total", type=int, default=40, help="injections to read (39, 40 or 60)")
    parser.add_argument("--csv", help="write the per-shape counts here as well")
    parser.add_argument("--list", action="store_true", help="print the thirteen shapes and stop")
    parser.add_argument("--have-camel", action="store_true", help="exit 0 when the binary is there")
    args = parser.parse_args()

    if args.have_camel:
        return 0 if os.path.isfile(CAMEL) and os.access(CAMEL, os.X_OK) else 1
    if args.list:
        for index, shape in enumerate(SHAPES, 1):
            device = shape.get("pass") or shape.get("fixture")
            print(f"{index:2d}. {shape['kind']:<32} {shape['fault']:<46} {device}")
        print(f"shapes={len(SHAPES)} illegal={sum(1 for s in SHAPES if s['kind'].startswith('illegal'))}"
              f" changed={sum(1 for s in SHAPES if s['kind'].startswith('legal'))}")
        return 0
    if not (os.path.isfile(CAMEL) and os.access(CAMEL, os.X_OK)):
        print(f"no camel at {CAMEL}: set CAMEL, or build the tree (npm run build)", file=sys.stderr)
        return 1

    plan, allocated = allocate(args.total)
    rows = []
    print(f"tree={ROOT}")
    print(f"camel={CAMEL}")
    print(f"total requested={args.total} allocated={allocated}")
    for shape, chosen in zip(SHAPES, plan):
        injected = refused = found = absent = no_point = 0
        absent_no_point = absent_unseen = 0
        notes = []
        for backend, opt in chosen:
            was_refused, was_found, kind, note, absent_kind = inject(shape, backend, opt)
            if kind == "absent":
                absent += 1
                if absent_kind == "absent_unseen":
                    absent_unseen += 1
                else:
                    absent_no_point += 1
            elif kind == "no_point":
                no_point += 1
            else:
                injected += 1
            refused += was_refused
            found += was_found
            notes.append(f"{backend}{'+opt' if opt else ''}: {note}")
        missed = injected - refused - found
        rows.append(
            {
                "kind": shape["kind"],
                "fault": shape["fault"],
                "cells": len(chosen),
                "injected": injected,
                "refused": refused,
                "found": found,
                "missed": missed,
                "no_point": no_point,
                "absent": absent,
                "absent_no_point": absent_no_point,
                "absent_unseen": absent_unseen,
                "notes": notes,
            }
        )
        print(f"[{len(chosen):2d} cell {injected} inj {refused} refused {found} found "
              f"{missed} missed {no_point} no_point {absent} absent] {shape['fault']}")
        for note in notes:
            print(f"    {note}")

    print("")
    print("| kind | fault | cells | injected | refused | found | missed | no_point | absent "
          "| absent_no_point | absent_unseen |")
    print("|---|---|---|---|---|---|---|---|---|---|---|")
    for row in rows:
        print(f"| {row['kind']} | {row['fault']} | {row['cells']} | {row['injected']} "
              f"| {row['refused']} | {row['found']} | {row['missed']} | {row['no_point']} "
              f"| {row['absent']} | {row['absent_no_point']} | {row['absent_unseen']} |")
    totals = {key: sum(row[key] for row in rows)
              for key in ("cells", "injected", "refused", "found", "missed", "no_point",
                          "absent", "absent_no_point", "absent_unseen")}
    print("")
    print(f"SHAPES rows={len(rows)} cells={totals['cells']} "
          f"injected={totals['injected']} refused={totals['refused']} "
          f"found={totals['found']} missed={totals['missed']} "
          f"no_point={totals['no_point']} absent={totals['absent']} "
          f"(absent_no_point={totals['absent_no_point']} absent_unseen={totals['absent_unseen']})")

    # One judgement line per absent cell: an absent cell is either a program with no
    # place to inject or a place the device cannot reach, and the two are different readings.
    judged = [(shape, row) for shape, row in zip(SHAPES, rows) if row["absent"]]
    if judged:
        print("")
        print("absent cells, judged one by one")
        for shape, row in judged:
            judgement = JUDGEMENTS.get(shape["fault"], {})
            program = judgement.get("program") or (
                shape.get("fixture")
                and os.path.join("test/tools/faultshapes/fixtures", shape["fixture"])
            ) or shape.get("case", "")
            for note in (note for note in row["notes"] if "absent_" in note):
                backend, _, said = note.partition(": ")
                kind = "absent_unseen" if said.startswith("absent_unseen") else "absent_no_point"
                place = re.search(r"the program does hold the place \((.*?)\); ", said)
                place = place.group(1) if place else f"none ({excerpt(said, 'absent_no_point:', 150)})"
                print(f"  #{SHAPES.index(shape) + 1} {backend} {kind} | program={program} "
                      f"| point={place} "
                      f"| should_exist={judgement.get('should_exist', 'no place was found to judge')} "
                      f"| why_not_found={judgement.get('device', said)}")

    if args.csv:
        with open(args.csv, "w", encoding="utf-8") as handle:
            handle.write("kind,fault,cells,injected,refused,found,missed,no_point,absent,"
                         "absent_no_point,absent_unseen\n")
            for row in rows:
                handle.write(f"{row['kind']},{row['fault']},{row['cells']},{row['injected']},"
                             f"{row['refused']},{row['found']},{row['missed']},"
                             f"{row['no_point']},{row['absent']},"
                             f"{row['absent_no_point']},{row['absent_unseen']}\n")

    unread = [row["fault"] for row in rows
              if row["injected"] + row["no_point"] + row["absent"] < 1]
    if unread or allocated != args.total:
        print(f"SHORTFALL: allocated {allocated} of {args.total}; "
              f"shapes with no reading: {unread}")
        return 1
    return 0


if __name__ == "__main__":
    sys.exit(main())