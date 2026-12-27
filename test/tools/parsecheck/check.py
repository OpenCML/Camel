#!/usr/bin/env python3
# Copyright (c) the OpenCML Organization
# SPDX-License-Identifier: MIT

"""The corpus checks of the front end, as the test plan runs them.

    python3 test/tools/parsecheck/check.py snapshot [--update] [--only GLOB ...]
    python3 test/tools/parsecheck/check.py format   [--only GLOB ...] [--allow-empty REASON]
    python3 test/tools/parsecheck/check.py fuzz     [ITERATIONS [SEED]] [--only GLOB ...]
                                                    [--allow-empty REASON]

snapshot  Every .cml case of the parse corpus (test/cases/parse), every probe (probes.py) and
          every other .cml file of the repository -- benchmarks, exemplars, examples, showcase,
          the standard library, the tutorial and the cases of the other plans -- is parsed; a
          hash of the normalized AST of each (or of its diagnostics' code and place, when it is
          rejected) is compared with test/plans/feat/parse/golden/ast_hashes.txt. The
          diagnostics are recorded by code and position and never by their wording, so rewording
          a message, a help text or a note leaves this file alone. The golden list was recorded
          when the hand-written parser was last compared, tree for tree, with the ANTLR parser it
          replaced; a line that changes means the front end reads that file differently.
          The record covers the repository and not only the parser's own tests, because a graph
          can change without a test noticing it: the standard library (the migration's own
          subject), the exemplars, the examples and the benchmarks are where a reading that moved
          hides, and a plan that owns the file only catches what it happens to assert. A .cml
          file under internal is not in the corpus (corpus.HANDOVER): that directory holds
          the language author's drafts, not the repository's surface.
          --update merges into the recorded list: the selected lines are re-hashed and replaced,
          a file the list does not hold yet is hashed and added, every other line whose file
          still exists is kept, and a line whose file is gone -- or that the corpus no longer
          holds -- is dropped. The merged list must cover every case corpus.parse_cases() selects,
          every other file of the repository and every probe, or the update refuses and names the
          gaps. It merges rather than refusing a partial update because recording one changed case
          should not depend on re-reading the other 3000; the filter can then never shrink the
          record.
          --only GLOB restricts what is re-hashed, not what the record must cover; without it
          the whole corpus is refreshed.
          A re-record is a whole-table rewrite of the lines it covers, so a line it does not
          produce leaves the record with the row. What it may take out is decided before anything
          is written (`drop_guard`): a dropped line whose .cml file this tree still has, or that
          the base branch still has, is refused, and so is every row a *bulk* re-record (one
          without `--only`) would drop -- because a bulk re-record taken on a tree that is missing
          some files deletes their rows and the loss lands on a tree nobody touched: a bulk re-record on a
          tree that is missing the .cml files a parallel change added takes their rows with it, the
          record shrinks by exactly those rows, and `frontend.ast_snapshot` is the thing that says
          so, a layer later (`agents/test.md`). `--drop PATH` names a line that really
          should go (a deleted case), and is the only way a bulk re-record loses a row:

              --drop PATH   drop this recorded line on purpose (repeatable; with --update only)
              --base REF    where a dropped line's file is looked for when the disk lacks it
                            (default origin/develop; `--base ''` reads the disk alone)
          A re-record is also a statement about the formatter, not only about the parser: before
          anything is written, the files whose rows this update adds or changes (the probes
          aside) are run through the format check, and the record is not written while any of
          changed, unstable, dropped, duplicated and unplaced is non-zero, a count is missing, a
          tool examined fewer files than asked, or the tool exited non-zero; the files each
          non-zero count names are printed (`format_roundtrip_verdict`). A row for a file the
          formatter loses part of would hide that loss behind a green snapshot until the
          whole-corpus `format` check, a layer later, finds it; the check reads it at the moment
          the row is taken. A file whose row the merge keeps as it stands is not asked about
          again (`touched_files`).
format    Formatting every accepted file of the repository gives a text with the same AST, keeps
          every comment of the input, and is a fixed point (the text formats to itself). A file
          that loses a comment, or whose second pass differs, is named and fails the check.
fuzz      Mutated programs of the repository: the parser returns a lossless tree for each
          (camel-parsecheck fuzz).

--self-test runs no parser: it is the record guard above on a miniature tree -- a record of three
          lines with two `.cml` files on disk -- and it checks that the guard refuses to write a
          record that loses a line whose file is still there, that the format check of a
          re-record refuses and names the file for each of changed, unstable, dropped, duplicated
          and unplaced, and that a clean check lets the record be written while a file whose row
          the merge keeps is not asked (`format_roundtrip_verdict`, `touched_files`). It needs no
          build, so it is the one reading of this tool a lane can take in its own worktree.

A check that examines nothing is not a pass (agents/test.md). `format` and `fuzz` count the files
corpus.parse_cases() selects -- the parser's own corpus, counted from the tree on every run, never
written down -- and refuse a corpus smaller than that count. `--only` marks a deliberate subset
(down to one file, for a targeted run); an empty subset still needs `--allow-empty REASON`, which
is printed, so no run passes without saying what it examined. The same rule sits in the C++ tool:
hashes, fmtcheck and fuzz refuse an empty list (and fuzz refuses a list with no seed files).

Run from the repository root; the tools are those of out/latest unless CAMEL_HOME is set.
"""
import argparse
import contextlib
import fnmatch
import io
import os
import re
import subprocess
import sys
import tempfile
from pathlib import Path

# What this tool prints is not all ASCII: the row count `drop_guard` writes is bilingual (`删掉 1 条，
# 对应文件已不存在`), and the self-test prints that report back. A console whose encoding has no such
# character -- cp1252 on a Windows runner -- made `print` raise UnicodeEncodeError and the run end
# with a traceback instead of a reading (`frontend.ast_snapshot_drop_guard`). The
# encoding is therefore named here rather than left to the console: UTF-8, which is what reads this
# tool's stdout (`test/tools/run-tests.mjs` decodes a child's output as utf8), and `replace` as the
# floor for a stream that still cannot take a character, so no report ends a run by failing to be
# written. A redirected stream (io.StringIO, a caller's own) has no encoding to set and is left
# alone.
for _stream in (sys.stdout, sys.stderr):
    if _stream is not None and hasattr(_stream, "reconfigure"):
        _stream.reconfigure(encoding="utf-8", errors="replace")

HERE = Path(__file__).resolve().parent
ROOT = HERE.parent.parent.parent
GOLDEN = ROOT / "test" / "plans" / "feat" / "parse" / "golden" / "ast_hashes.txt"

sys.path.insert(0, str(HERE))
import corpus  # noqa: E402
import probes  # noqa: E402


def tool():
    home = Path(os.environ.get("CAMEL_HOME", ROOT / "out" / "latest"))
    name = "camel-parsecheck.exe" if os.name == "nt" else "camel-parsecheck"
    return str(home / "bin" / name)


def run(args):
    proc = subprocess.run([tool(), *args], cwd=ROOT, capture_output=True, text=True, encoding="utf-8")
    code, err = proc.returncode, proc.stderr
    if not 0 <= code <= 2:
        # Ended by a signal (negative on POSIX) or by an exception (an NTSTATUS such as
        # 0xC00000FD on Windows): neither is an exit code this script can pass on.
        err += f"\ncamel-parsecheck {args[0]} ended abnormally: exit code {code} ({code & 0xFFFFFFFF:#010x})\n"
        code = 3
    return code, proc.stdout, err


def repository_files():
    """Every .cml file of the repository, the handover directory aside: the input of the format
    and fuzz checks, which are not snapshots and gain from the breadth. The handover directory
    holds the drafts the language author works from, and a module joins this corpus where it is
    integrated into the standard library (corpus.HANDOVER)."""
    os.chdir(ROOT)
    return [str(p).replace("\\", "/") for p in corpus.repository_sources()]


def parse_cases():
    """The parser's own cases: the .cml files under test/cases/parse. They lead the snapshot."""
    os.chdir(ROOT)
    return [str(p).replace("\\", "/") for p in corpus.parse_cases()]


def snapshot_corpus():
    """What the snapshot records, in the order the record holds it: the parser's own cases first,
    then every other .cml file of the repository.

    The order is part of the record. The cases and the probes keep the lines they were recorded
    on, and a file new to the record is appended, so a diff of the golden shows what moved and
    what was added instead of a reordering of three thousand lines. The rest of the repository is
    corpus.repository_sources(), which leaves the handover directory out: those are the drafts a
    module is integrated from, and the module enters the corpus as stdlib/<module>.cml.
    """
    cases = parse_cases()
    seen = set(cases)
    return cases, [path for path in repository_files() if path not in seen]


def filter_files(files, patterns):
    if not patterns:
        return list(files)
    return [path for path in files if any(fnmatch.fnmatchcase(path, pattern) for pattern in patterns)]


def corpus_gate(mode, files, patterns, allow_empty):
    """Refuse a corpus smaller than the tree's own parse corpus.

    The floor is `len(corpus.parse_cases())`, counted from the tree on every run: adding or
    removing a case under test/cases/parse moves it, and no literal here can go stale. `--only`
    is a deliberate subset -- a single-file run for debugging -- so it is allowed, but its size is
    printed next to the floor. An empty selection still needs `--allow-empty REASON`, and the
    reason is printed, so nothing passes silently.

    What makes this red: cut repository_files() below the tree's parse corpus (or pass
    `--only` a pattern that matches nothing) and run `format`/`fuzz` without `--allow-empty`;
    the run exits 1 with the expected and the got counts instead of printing changed=0 /
    failures=0.
    """
    expected = len(parse_cases())
    got = len(files)
    if got == 0 and allow_empty:
        print(f"{mode}: 0 file(s) selected; the tree's parse corpus has {expected}; "
              f"--allow-empty: {allow_empty}")
        return 0
    if got == 0:
        print(f"{mode}: expected at least {expected} file(s) (the tree's parse corpus, "
              f"test/cases/parse/**), got 0; refusing to check nothing")
        return 1
    if patterns:
        print(f"{mode}: targeted run over {got} file(s) selected by --only; "
              f"the tree's parse corpus has {expected}")
        return 0
    if got < expected:
        if allow_empty:
            print(f"{mode}: expected at least {expected} file(s) (the tree's parse corpus, "
                  f"test/cases/parse/**), got {got}; --allow-empty: {allow_empty}")
            return 0
        print(f"{mode}: expected at least {expected} file(s) (the tree's parse corpus, "
              f"test/cases/parse/**), got {got}; refusing a corpus smaller than the parser's own")
        return 1
    return 0


def write_list(folder, files):
    path = Path(folder) / "list.txt"
    path.write_text("\n".join(files) + "\n", encoding="utf-8", newline="\n")
    return str(path)


def write_probes(folder):
    """Generate the probes and return (actual paths, the names they are recorded under)."""
    saved = sys.argv
    sys.argv = ["probes.py", folder]
    try:
        probes.main()
    finally:
        sys.argv = saved
    actual = sorted(str(p).replace("\\", "/") for p in Path(folder).glob("probe_*.cml"))
    return actual, [f"probes/{Path(path).name}" for path in actual]




def parse_snapshot(text, where):
    """The recorded lines of a snapshot text, keyed by the path after the hash and the verdict."""
    was = {}
    for number, line in enumerate(text.splitlines(), 1):
        parts = line.split(" ", 2)
        if len(parts) != 3:
            raise SystemExit(f"{where}:{number}: not a snapshot line: {line!r}")
        was[parts[2]] = line
    return was


def read_golden():
    """The recorded lines, keyed by the path after the hash and the verdict."""
    if not GOLDEN.exists():
        return {}
    return parse_snapshot(GOLDEN.read_text(encoding="utf-8"), GOLDEN.relative_to(ROOT))


# The prefix a probe is recorded under (`run_hashes`). probes.py writes the probes into a temporary
# directory, so no file of the tree answers to that name: a probe line that goes is a probe
# probes.py no longer makes, and it says nothing about a file the repository lost.
PROBE_PREFIX = "probes/"


def git_ok(args):
    """Did this git command succeed? A missing `git`, a missing revision and a missing path are all
    the same answer here, and none of them is fatal: the guard is a refusal on top of a record, and
    a question it cannot ask is answered by the other question it does ask."""
    try:
        proc = subprocess.run(["git", *args], cwd=ROOT, capture_output=True, text=True)
    except OSError:
        return False
    return proc.returncode == 0


def drop_guard(was, merged, drops, root, base, bulk, where):
    """Refuse a record that loses a row while the file it records is still part of the repository.

    The record is a snapshot of the repository, not of the tree the recording ran in, so a line
    leaving it says the repository lost that file. Three things together are the failure -- the
    merged list is shorter than the file on disk, the lines it drops still name a `.cml` the
    repository has, and none of them was named by `--drop` -- and then nothing is written: every
    lost row is printed with the hash it recorded, where its file still is, and the two ways out.
    A row whose file is in neither place is a case that was deleted, and it leaves the record with a
    line that counts it.

    Why the second and third kind are not enough on their own (`agents/test.md`): a bulk re-record on a
    tree that is missing some of the cases a parallel change just added rewrites the
    whole table, the rows of those cases go with the files the tree does not have, the record
    shrinks by exactly those rows, and `frontend.ast_snapshot` goes red on a tree nobody touched.
    Those files are in neither that tree nor its base branch at that
    moment, so no check of where a file is can see the loss -- but a bulk re-record knows it
    is rewriting the whole table. So the widest form (no `--only`) may not lose a row at all unless
    `--drop` names it. The narrow form re-hashes the cases it names and rewrites only their lines, so
    the only rows it can lose are those of files that are gone -- which is the deletion it is allowed
    to carry out, counted and printed.

    Returns 0 when the merged list may be written, 1 when it may not.
    """
    named = list(drops)
    kept = set(merged)
    rows = [path for path in was if path not in kept]
    probes = [path for path in rows if path.startswith(PROBE_PREFIX)]
    rows = [path for path in rows if not path.startswith(PROBE_PREFIX)]
    unused = [path for path in named if path not in rows]
    rows = [path for path in rows if path not in named]

    here, behind, gone = [], [], []
    if rows:
        on_disk = {path: (root / path).is_file() for path in rows}
        here = [path for path in rows if on_disk[path]]
        rest = [path for path in rows if not on_disk[path]]
        lookup = bool(rest and base)
        if lookup and not git_ok(["rev-parse", "--verify", "--quiet", f"{base}^{{commit}}"]):
            # The host that takes the record holds the lane's commits and not the base branch
            # (`camel-remote.ps1`), so this question has no answer there. It is said out loud
            # rather than answered with "no": a check that could not run and one that passed are
            # the two readings this tool must never print the same way.
            print(f"snapshot: {base} is not readable in this tree; a dropped line's file is looked "
                  f"for on the disk only")
            lookup = False
        behind = [path for path in rest if lookup and git_ok(["cat-file", "-e", f"{base}:{path}"])]
        gone = [path for path in rest if path not in behind]

    def show(paths):
        for path in paths[:20]:
            called = ("on disk" if path in here else f"in {base}" if path in behind
                      else "not on disk, not in the base branch")
            print(f"snapshot:   {was[path]}   ({called})")
        if len(paths) > 20:
            print(f"snapshot:   ... and {len(paths) - 20} more")

    if here or behind:
        went = (f"from {len(was)} line(s) to {len(merged)}" if len(merged) < len(was)
                else f"keeping {len(merged)} line(s) of the {len(was)}")
        print(f"snapshot: refusing to write: {where} would go {went}, and "
              f"{len(here) + len(behind)} dropped line(s) still name a .cml file the repository has:")
        show(here + behind)
        print("snapshot: the file of each of those lines is here, so this is not a case that was "
              "deleted -- the tree the record was taken in does not hold it. Either re-record on a "
              "tree that has it (`git merge origin/develop` first), or say the lines should go:")
        print("snapshot:   python3 test/tools/parsecheck/check.py snapshot --update --drop <path> "
              "[--drop <path> ...]")
        print(f"snapshot: nothing was written; {where} still holds {len(was)} line(s)")
        return 1
    if bulk and gone:
        print(f"snapshot: refusing to write: this is a bulk re-record (no --only) and it would go "
              f"from {len(was)} line(s) to {len(merged)}, dropping {len(gone)} recorded row(s):")
        show(gone)
        print("snapshot: a bulk re-record rewrites the whole table, so the rows of files this tree "
              "does not hold leave with it -- a parallel lane's cases disappear and "
              "frontend.ast_snapshot goes red on a tree nobody touched (2026-11-17, 4400 lines to "
              "4393). Merge origin/develop first and re-record there, or name the rows that really "
              "should go:")
        print("snapshot:   python3 test/tools/parsecheck/check.py snapshot --update --drop <path> "
              "[--drop <path> ...]")
        print("snapshot: one case at a time needs no list: --only '<pattern>' re-hashes the cases it "
              "names and rewrites only their lines")
        print(f"snapshot: nothing was written; {where} still holds {len(was)} line(s)")
        return 1
    if gone:
        # The rows may go, and the run says how many and which: "the record got shorter" is the
        # reading that has to be in the output, not something a reader works out of a line count.
        print(f"snapshot: dropped {len(gone)} line(s) whose .cml file no longer exists "
              f"(\u5220\u6389 {len(gone)} \u6761\uff0c\u5bf9\u5e94\u6587\u4ef6\u5df2\u4e0d\u5b58\u5728): "
              + ", ".join(gone[:10]) + (f" ... and {len(gone) - 10} more" if len(gone) > 10 else ""))
    if probes:
        print(f"snapshot: dropped {len(probes)} probe line(s) probes.py no longer makes: "
              + ", ".join(probes[:10]) + (f" ... and {len(probes) - 10} more" if len(probes) > 10 else ""))
    if unused:
        print(f"snapshot: --drop named {len(unused)} path(s) that no line was dropped for: "
              + ", ".join(unused))
    return 0


def run_hashes(folder, files):
    code, out, err = run(["hashes", write_list(folder, files)])
    if code != 0:
        print(err or out)
        return None, code
    prefix = str(Path(folder)).replace("\\", "/") + "/"
    now = {}
    for line in (line.replace(prefix, "probes/") for line in out.splitlines()):
        parts = line.split(" ", 2)
        if len(parts) != 3:
            print(f"hashes: unexpected output line: {line!r}")
            return None, 1
        now[parts[2]] = line
    return now, 0


def snapshot(update, patterns, drops=(), base="origin/develop"):
    was = read_golden()
    cases, others = snapshot_corpus()
    recorded = cases + others
    chosen = filter_files(recorded, patterns)
    if patterns and not chosen:
        print(f"snapshot: --only selected none of the tree's {len(recorded)} .cml file(s); "
              f"refusing to update/compare nothing")
        return 1
    with tempfile.TemporaryDirectory() as tmp:
        probe_files, probe_names = write_probes(tmp)
        if update:
            # A file the record does not hold yet is hashed even when --only does not select it:
            # the record must cover the tree, and a targeted update may not leave a gap.
            unrecorded = [path for path in recorded if path not in was and path not in chosen]
            to_hash = list(dict.fromkeys(chosen + unrecorded)) + probe_files
        else:
            to_hash = chosen + probe_files
        if not to_hash:
            print(f"snapshot: the selection is empty; the tree has {len(recorded)} .cml file(s) "
                  f"besides the probes; refusing to compare nothing")
            return 1
        now, code = run_hashes(tmp, to_hash)
        if now is None:
            return code

        canonical = cases + probe_names + others
        if update:
            merged = {}
            for path in cases + others:
                line = now.get(path, was.get(path))
                if line is not None:
                    merged[path] = line
            for name in probe_names:
                line = now.get(name, was.get(name))
                if line is not None:
                    merged[name] = line
            # A recorded line outside the corpus is dropped rather than kept: the corpus is the
            # repository, so a line it does not hold is either a probe probes.py no longer makes
            # or a file of the handover directory, and neither is a reading of the tree.
            missing = [path for path in canonical if path not in merged]
            if missing:
                print(f"snapshot: the tree records {len(canonical)} entries but the merged list "
                      f"would cover {len(merged)}; refusing a record that covers less: "
                      f"{', '.join(missing[:5])}{' ...' if len(missing) > 5 else ''}")
                return 1
            # Nothing is written until the record is allowed to lose what it would lose: the guard
            # reads the file on disk, the base branch and whether this run is the bulk form, and
            # the order matters -- a record that is written and then found wrong has already cost
            # the next reader a night of red on a tree nobody touched.
            gate = drop_guard(was, merged, drops, ROOT, base, not patterns,
                              str(GOLDEN.relative_to(ROOT)))
            if gate != 0:
                return gate
            # The record is also a statement about the formatter: the files whose rows this update
            # adds or changes (the probes aside) are run through the format check on the spot, so
            # a formatter that breaks a file cannot put that file's row into the record without a
            # word. A row the merge keeps as it stands is not read again.
            touched = touched_files(was, merged, canonical, probe_names)
            if touched:
                roundtrip = format_roundtrip_guard(touched, tmp, str(GOLDEN.relative_to(ROOT)))
                if roundtrip != 0:
                    return roundtrip
            else:
                print("snapshot: no recorded line is added or changed; no format check is asked")
            order = canonical
            text = "\n".join(merged[path] for path in order) + "\n"
            GOLDEN.write_text(text, encoding="utf-8", newline="\n")
            kept = len(merged) - len(now)
            print(f"wrote {GOLDEN.relative_to(ROOT)} ({len(merged)} files: {len(cases)} parse cases "
                  f"+ {len(probe_names)} probes + {len(others)} other .cml files of the "
                  f"repository; re-hashed {len(now)} line(s), kept {kept} recorded line(s) of the "
                  f"{len(was)})")
            return 0

        compared = 0
        bad = 0
        added = 0
        for path, line in now.items():
            if path not in was:
                added += 1  # a new test case: recorded at the next --update
            elif was[path] != line:
                print(f"read differently: {path}\n    was {was[path][:19]}\n    now {line[:19]}")
                bad += 1
            else:
                compared += 1
        # A recorded line whose file the tree no longer has is a record that claims more than the
        # tree holds; a recorded line the corpus does not hold is a reading nothing checks. Both
        # used to be read as a pass because only the current list was walked.
        recorded_probes = set(probe_names)
        corpus_set = set(canonical)
        for path in was:
            if path in now or path in corpus_set:
                continue
            if path.startswith("probes/"):
                if path not in recorded_probes:
                    print(f"no such probe in probes.py: {path}")
                    bad += 1
            elif not (ROOT / path).is_file():
                print(f"recorded file no longer exists: {path}")
                bad += 1
            else:
                print(f"recorded file outside the snapshot's corpus: {path}")
                bad += 1
        unrecorded = [path for path in canonical if path not in was and path not in now]
        if unrecorded:
            print(f"{len(unrecorded)} file(s) not in the snapshot yet: "
                  f"{', '.join(unrecorded[:5])}{' ...' if len(unrecorded) > 5 else ''}")
        if bad:
            print(f"{bad} difference(s). If the change is intended: "
                  f"python3 test/tools/parsecheck/check.py snapshot --update")
            return 1
        print(f"ast snapshot: {compared} files read as recorded, {added} not in the snapshot yet, "
              f"of {len(canonical)} in the corpus")
        if patterns:
            print(f"  (--only re-hashed {len(chosen)} of the {len(recorded)} .cml file(s); "
                  f"{len(was)} recorded line(s) left untouched)")
        return 0


def touched_files(was, merged, canonical, probes):
    """The files whose recorded line this update adds or changes, in record order.

    A row the merge keeps as it stands is not read again: asking the formatter about it would
    make a bulk re-record a statement about every file of the repository rather than about the
    rows the record takes. A probe's line names no file of the tree and is left out.
    """
    probe_set = set(probes)
    return [path for path in canonical
            if path not in probe_set and merged.get(path) != was.get(path)]


FORMAT_GATES = (
    ("changed", "CHANGED", "formatting the file(s) this record takes does not keep their AST"),
    ("unstable", "UNSTABLE", "formatting the file(s) this record takes is not a fixed point"),
    ("dropped", "DROPPED", "formatting the file(s) this record takes drops comments"),
    ("duplicated", "DUPLICATED",
     "formatting the file(s) this record takes writes comments the file does not hold"),
    ("unplaced", "UNPLACED", "formatting the file(s) this record takes leaves comments unplaced"),
)


def _files_named(lines, marker):
    """The files the tool's `marker` lines name, each once, in the order it printed them."""
    named = []
    for line in lines:
        words = line.split()
        if len(words) > 1 and words[0] == marker:
            path = words[1].rstrip(":")
            if path not in named:
                named.append(path)
    return named


def format_roundtrip_verdict(transcript, where, files):
    """Read the format check of the files a re-record adds or changes, and refuse when it does
    not stand.

    `transcript` is what `camel-parsecheck fmtcheck` answered for those files: (exit code, stdout,
    stderr). `where` names the record in the refusal, `files` is the list the tool was asked
    about.

    A re-record records a reading of the source, and the text the formatter writes for that same
    file is the program's other reading: the one the formatter's users and the tests that compare
    formatted output will read. A file whose formatting parses to another AST, is not a fixed
    point, or loses, duplicates or leaves a comment unplaced is a formatter gap, and a record
    that takes its row without a word hides the gap behind a green snapshot until the whole-corpus
    `format` check, a layer later, finds it. So the tool's own verdict is read here: its summary
    must state every count (a run that examined fewer files than the record takes read less than
    the record), each of changed, unstable, dropped, duplicated and unplaced must be zero, and
    the tool must have exited zero; otherwise nothing is written and the files each non-zero
    count names are printed.

    What makes it red: a guard that reads one count and not the others, one that reads no count
    without the summary, one that lets a non-zero exit through, or one that writes the record
    and only prints the tool's output -- the record then holds a row for a file the formatter
    breaks, and the next reader is told nothing.
    """
    code, out, err = transcript
    text = (out + err).strip()
    lines = text.splitlines()
    summary = next((line for line in lines if line.startswith("FMTCHECK ")), None)
    counts = {}
    if summary is not None:
        counts = {name: int(number) for name, number in re.findall(r"(\w+)=(\d+)", summary)}
    wanted = ("files",) + tuple(key for key, _, _ in FORMAT_GATES)
    absent = [name for name in wanted if name not in counts]
    if absent:
        print(f"refusing to write {where}: the format check of the {len(files)} file(s) this "
              f"record adds or changes printed no FMTCHECK summary stating "
              f"{', '.join(absent)}; refusing to read a verdict the tool did not state")
        if text:
            print(text)
        return 1
    if counts["files"] != len(files):
        print(f"refusing to write {where}: the format check was asked about {len(files)} file(s) "
              f"and the tool examined {counts['files']}; refusing a check that read less than "
              f"the record adds or changes")
        if text:
            print(text)
        return 1
    refusals = []
    for key, marker, why in FORMAT_GATES:
        if counts[key] == 0:
            continue
        named = _files_named(lines, marker)
        who = ", ".join(named) if named else f"no {marker} line named the file"
        refusals.append(f"{why}: {who} ({key}={counts[key]})")
    if refusals:
        print(f"refusing to write {where}: {'; '.join(refusals)}; the record is not written "
              f"until the formatter keeps what it writes")
        print(text)
        return 1
    if code != 0:
        broken = _files_named(lines, "BROKEN")
        who = f" ({', '.join(broken)})" if broken else ""
        print(f"refusing to write {where}: the format check of the file(s) this record adds or "
              f"changes did not stand (the tool exited {code}){who}; the record is not written "
              f"until the formatter keeps what it writes")
        print(text)
        return 1
    return 0


def format_roundtrip_guard(files, folder, where):
    """Run the format check of `files` and read it with `format_roundtrip_verdict`.

    A clean check says so and how many files it read, so a reader of a re-record's output sees
    the check happened and what it covered.
    """
    code, out, err = run(["fmtcheck", write_list(folder, files)])
    verdict = format_roundtrip_verdict((code, out, err), where, files)
    if verdict == 0:
        print(f"snapshot: the format check of the {len(files)} file(s) the record adds or changes "
              f"keeps their AST and every comment and is a fixed point")
    return verdict


def format_check(patterns, allow_empty):
    files = filter_files(repository_files(), patterns)
    gate = corpus_gate("format", files, patterns, allow_empty)
    if gate != 0:
        return gate
    if not files:
        return 0  # --allow-empty printed its reason; there is nothing to run the tool on
    with tempfile.TemporaryDirectory() as tmp:
        code, out, err = run(["fmtcheck", write_list(tmp, files)])
    text = (out + err).strip()
    print(text)
    summary = re.search(r"FMTCHECK files=(\d+)", text)
    if summary is None:
        print("format: the tool printed no FMTCHECK summary; refusing to read a missing verdict")
        return 1
    examined = int(summary.group(1))
    if examined != len(files):
        print(f"format: the list names {len(files)} file(s) but the tool examined {examined}; "
              f"refusing a run that checked less than the corpus")
        return 1
    # The comment verdict is a property of the formatter, and a run that read no comment cannot
    # state it: the same rule as the corpus floor above, for the other thing this check counts.
    # `dropped=0` is asserted by the plan (test/plans/feat/parse/frontend.plan.toml); this refuses
    # the run in which the count would be a statement about nothing.
    found = re.search(r"comments=(\d+)", text)
    if found is None or int(found.group(1)) == 0:
        print("format: the tool reported no comment examined; a check on zero comments is not a "
              "pass (comments=0 or no comments= in the FMTCHECK summary)")
        return 1
    # `dropped=0`, `duplicated=0` and `unplaced=0` are asserted by the plan; this refuses a summary
    # that carries no verdict on them, so a tool too old to report one cannot pass by saying nothing.
    if (re.search(r"dropped=(\d+)", text) is None or re.search(r"duplicated=(\d+)", text) is None
            or re.search(r"unplaced=(\d+)", text) is None):
        print("format: the FMTCHECK summary reports no dropped=, no duplicated= or no unplaced= "
              "count; refusing to read a verdict the tool did not state")
        return 1
    return code


def fuzz(iterations, seed, patterns, allow_empty):
    files = filter_files(repository_files(), patterns)
    gate = corpus_gate("fuzz", files, patterns, allow_empty)
    if gate != 0:
        return gate
    if not files:
        return 0  # --allow-empty printed its reason; there is nothing to run the tool on
    with tempfile.TemporaryDirectory() as tmp:
        code, out, err = run(["fuzz", write_list(tmp, files), str(iterations), str(seed), tmp])
        print((out + err).strip())
        if code != 0:
            for path in sorted(Path(tmp).glob("fail_*.cml"))[:3]:
                print(f"---- {path.name}\n{path.read_text(encoding='utf-8', errors='replace')[:1500]}")
    return code


def _self_test():
    """The record guard on a miniature tree: three recorded lines, two `.cml` files on disk.

    The shape is the one the rule is for, in miniature: the tree
    holds two of the record's three `.cml` files, and the merged list drops the line of the second
    one -- the probe line stays, because a probe is recorded under a name no file answers to. The
    guard must refuse, print that one path with the hash it recorded, and write nothing.

    What makes it red: a `drop_guard` that returns 0 for a merged list losing a line whose file is on
    disk, or that prints no path -- the record then loses the row quietly, which is the loss
    `agents/test.md` describes (a record that shrank by the rows of cases a tree was missing, found a
    layer later by `frontend.ast_snapshot`).
    The reader runs over the other three answers as well, so a guard that refuses everything fails
    here too: a deleted case (its file gone, narrow form) may leave the record and is counted; a bulk
    re-record may not drop that same row; and `--drop` naming it is the way through.

    The format check of a re-record is read here too: `b.cml` holds a generic function type
    with an applicability condition, and a formatter that drops the condition -- the gap the
    whole-corpus `format` check names `CHANGED ... (another AST)` -- has its transcript handed to
    `format_roundtrip_verdict`. The record must be refused and the file named; the same holds for
    each of unstable, dropped, duplicated and unplaced, for a count the summary leaves out, for a
    non-zero exit with no count to blame, and for a count whose tool printed no line naming the
    file. A clean transcript must let it be written, while one with no summary or with fewer
    files examined than the record takes must not read as a pass. `touched_files` is read over a
    record whose merge keeps one row, changes one, adds one and keeps a probe: only the files of
    the added and changed rows are asked, so a row the merge keeps is not asked again.

    No parser and no build: this is the one reading of this tool a lane can take on its own tree.
    """
    failures = []

    def want(condition, complaint):
        if not condition:
            failures.append(complaint)

    with tempfile.TemporaryDirectory() as tmp:
        root = Path(tmp)
        (root / "test" / "cases" / "parse").mkdir(parents=True)
        (root / "test" / "cases" / "parse" / "a.cml").write_text(
            "func main() { return }\n", encoding="utf-8")
        # The file the round-trip cases below re-record: a generic function type with an
        # applicability condition, the shape a formatter that writes a function type as its
        # parameters and result alone drops.
        (root / "test" / "cases" / "parse" / "b.cml").write_text(
            "type Guarded = <T>(x: T) => T when is_integer::<T>()\n", encoding="utf-8")

        line_a = "1111111111111111 ok test/cases/parse/a.cml"
        line_b = "3333333333333333 ok test/cases/parse/b.cml"
        line_c = "4444444444444444 ok test/cases/parse/c.cml"
        line_probe = "2222222222222222 ok probes/probe_d001.cml"

        def run(drops, bulk, was, merged):
            out = io.StringIO()
            with contextlib.redirect_stdout(out):
                verdict = drop_guard(was, merged, drops, root, "", bulk, "the record")
            return verdict, out.getvalue()

        # 1. Three recorded lines, two `.cml` files on disk, and the line whose file is on disk is
        #    the one the merge drops -- the incident's shape on the tree side of it.
        was = {"test/cases/parse/a.cml": line_a, "test/cases/parse/b.cml": line_b,
               "probes/probe_d001.cml": line_probe}
        merged = {"test/cases/parse/a.cml": line_a, "probes/probe_d001.cml": line_probe}
        verdict, text = run((), False, was, merged)
        print("--- a record of 3 lines and 2 .cml files on disk; the line for b.cml is dropped")
        print(text.rstrip("\n"))
        want(verdict == 1, f"the guard wrote the record anyway (verdict {verdict})")
        want("refusing to write" in text, "the run did not say it refused")
        want("test/cases/parse/b.cml" in text, "the refusal did not name test/cases/parse/b.cml")
        want(line_b in text, "the refusal did not print the hash recorded for b.cml")
        want("git merge origin/develop" in text, "the refusal did not name the way out")

        # 2. The file is gone and the run is the narrow form: the row leaves, and the run counts it.
        was_gone = {"test/cases/parse/a.cml": line_a, "test/cases/parse/c.cml": line_c}
        merged_gone = {"test/cases/parse/a.cml": line_a}
        verdict, text = run((), False, was_gone, merged_gone)
        print("--- the dropped line's .cml file is gone, narrow form: the row may go, counted")
        print(text.rstrip("\n"))
        want(verdict == 0, f"a deleted case could not leave the record (verdict {verdict})")
        want("删掉 1 条，对应文件已不存在" in text,
             "the run did not print how many rows went and that their file is gone")

        # 3. The same row, dropped by a bulk re-record: refused, because a bulk re-record cannot
        #    tell a deleted case from a tree that is missing somebody else's files.
        verdict, text = run((), True, was_gone, merged_gone)
        print("--- the same row, dropped by a bulk re-record: refused")
        print(text.rstrip("\n"))
        want(verdict == 1, f"a bulk re-record dropped a row unasked (verdict {verdict})")
        want("test/cases/parse/c.cml" in text, "the bulk refusal did not name the row it would drop")

        # 4. Named, the same row goes in either form.
        verdict, text = run(("test/cases/parse/b.cml",), True, was, merged)
        print("--- the same row with --drop naming it: written")
        print(text.rstrip("\n") or "snapshot: (no refusal)")
        want(verdict == 0, f"--drop naming the row did not let it go (verdict {verdict})")
        want("refusing" not in text, "--drop named the row and the guard still refused")

        # 5. A re-record about to take a file whose formatting parses to another AST: the format
        #    round trip names the file and the record is not written. The formatter drops the
        #    condition of the generic function type b.cml holds, which `fmtcheck` reports as
        #    CHANGED (another AST) with changed=1.
        def roundtrip(transcript):
            out = io.StringIO()
            with contextlib.redirect_stdout(out):
                verdict = format_roundtrip_verdict(transcript, "the record", ["test/cases/parse/b.cml"])
            return verdict, out.getvalue()

        losing = (1,
                  "CHANGED test/cases/parse/b.cml (another AST)\n"
                  "FMTCHECK files=1 checked=1 skipped(not accepted)=0 changed=1 unstable=0 "
                  "broken=0 comments=0 dropped=0 duplicated=0 unplaced=0\n",
                  "")
        verdict, text = roundtrip(losing)
        print("--- b.cml's condition is dropped by the formatter: the round trip refuses the record")
        print(text.rstrip("\n"))
        want(verdict == 1,
             f"the round trip let a record take a file whose formatting changed its AST (verdict {verdict})")
        want("refusing to write" in text, "the round trip did not say it refused")
        want("test/cases/parse/b.cml" in text, "the round trip did not name test/cases/parse/b.cml")
        want("changed=1" in text, "the round trip did not print what the tool reported")

        # 6. The same record with a formatter that keeps the AST: the record may be written.
        clean = (0,
                 "FMTCHECK files=1 checked=1 skipped(not accepted)=0 changed=0 unstable=0 broken=0 "
                 "comments=0 dropped=0 duplicated=0 unplaced=0\n",
                 "")
        verdict, text = roundtrip(clean)
        print("--- the same file formats to the same AST: the round trip lets the record be written")
        print(text.rstrip("\n") or "snapshot: (no refusal)")
        want(verdict == 0, f"a formatter that keeps the AST still blocked the record (verdict {verdict})")
        want("refusing" not in text, "the round trip refused a clean run")

        # 7. A round trip that read no verdict cannot pass by saying nothing: a transcript with no
        #    summary, and one whose summary says the tool examined fewer files than the record
        #    takes. Both must refuse.
        for label, transcript in (
            ("no summary", (0, "CHANGED test/cases/parse/b.cml (another AST)\n", "")),
            ("fewer files read",
             (0, "FMTCHECK files=0 checked=0 skipped(not accepted)=0 changed=0 unstable=0 "
                 "broken=0 comments=0 dropped=0 duplicated=0 unplaced=0\n", "")),
        ):
            verdict, text = roundtrip(transcript)
            print(f"--- a round trip that read no verdict ({label}): refused")
            print(text.rstrip("\n") or "snapshot: (no refusal)")
            want(verdict == 1,
                 f"a round trip that read no verdict ({label}) was read as a pass (verdict {verdict})")
            want("refusing to write" in text, f"the refusal for ({label}) did not say it refused")

        # 8. Each other way the formatter can fail the check refuses the record and names the
        #    file: a second pass that differs, a dropped comment, a comment written twice and a
        #    comment left unplaced. The tool exits zero for an unstable file, so the count itself
        #    has to be read.
        for label, transcript, count, marker in (
            ("unstable",
             (0, "UNSTABLE test/cases/parse/b.cml\n"
                 "FMTCHECK files=1 checked=1 skipped(not accepted)=0 changed=0 unstable=1 "
                 "broken=0 comments=1 dropped=0 duplicated=0 unplaced=0\n", ""),
             "unstable=1", "UNSTABLE"),
            ("dropped",
             (1, "DROPPED test/cases/parse/b.cml // the condition (0 of 1 written)\n"
                 "FMTCHECK files=1 checked=1 skipped(not accepted)=0 changed=0 unstable=0 "
                 "broken=0 comments=1 dropped=1 duplicated=0 unplaced=0\n", ""),
             "dropped=1", "DROPPED"),
            ("duplicated",
             (1, "DUPLICATED test/cases/parse/b.cml // the condition (2 written, 1 in the file)\n"
                 "FMTCHECK files=1 checked=1 skipped(not accepted)=0 changed=0 unstable=0 "
                 "broken=0 comments=2 dropped=0 duplicated=1 unplaced=0\n", ""),
             "duplicated=1", "DUPLICATED"),
            ("unplaced",
             (1, "UNPLACED test/cases/parse/b.cml 1\n"
                 "FMTCHECK files=1 checked=1 skipped(not accepted)=0 changed=0 unstable=0 "
                 "broken=0 comments=1 dropped=0 duplicated=0 unplaced=1\n", ""),
             "unplaced=1", "UNPLACED"),
        ):
            verdict, text = roundtrip(transcript)
            print(f"--- the formatter reports {label} on b.cml: the check refuses the record")
            print(text.rstrip("\n"))
            want(verdict == 1,
                 f"the format check let a file whose check reported {label} through (verdict {verdict})")
            want("refusing to write" in text, f"the refusal for {label} did not say it refused")
            want("test/cases/parse/b.cml" in text, f"the refusal for {label} did not name b.cml")
            want(count in text, f"the refusal for {label} did not print {count}")
            want(marker in text, f"the refusal for {label} did not carry the tool's {marker} line")

        # 9. The files asked about are the files of the rows the merge adds or changes: a kept
        #    row and a probe's line (which names no file of the tree) are not asked, so a bulk
        #    re-record does not read every file of the repository again.
        line_b_changed = "5555555555555555 ok test/cases/parse/b.cml"
        line_probe_new = "6666666666666666 ok probes/probe_d001.cml"
        was2 = {"test/cases/parse/a.cml": line_a, "test/cases/parse/b.cml": line_b,
                "probes/probe_d001.cml": line_probe}
        merged2 = {"test/cases/parse/a.cml": line_a, "test/cases/parse/b.cml": line_b_changed,
                   "test/cases/parse/c.cml": line_c, "probes/probe_d001.cml": line_probe_new}
        canonical2 = ["test/cases/parse/a.cml", "test/cases/parse/b.cml",
                      "test/cases/parse/c.cml", "probes/probe_d001.cml"]
        asked = touched_files(was2, merged2, canonical2, ["probes/probe_d001.cml"])
        print(f"--- the rows the merge adds or changes ask about {asked}")
        want(asked == ["test/cases/parse/b.cml", "test/cases/parse/c.cml"],
             f"the format check asked about the wrong files: {asked}")
        want(touched_files(was2, was2, canonical2, ["probes/probe_d001.cml"]) == [],
             "a merge that adds or changes no row still asked about files")

        # 10. A summary that leaves a count out, a non-zero exit with no count to blame, and a
        #     count whose tool printed no line naming the file are no pass either.
        for label, transcript in (
            ("a count left out",
             (0, "FMTCHECK files=1 checked=1 skipped(not accepted)=0 changed=0 unstable=0 "
                 "broken=0 comments=0 dropped=0 duplicated=0\n", "")),
            ("non-zero exit without a count",
             (1, "BROKEN test/cases/parse/b.cml: the parser failed\n"
                 "FMTCHECK files=1 checked=0 skipped(not accepted)=1 changed=0 unstable=0 "
                 "broken=1 comments=0 dropped=0 duplicated=0 unplaced=0\n", "")),
            ("a count with no line naming the file",
             (1, "FMTCHECK files=1 checked=1 skipped(not accepted)=0 changed=1 unstable=0 "
                 "broken=0 comments=0 dropped=0 duplicated=0 unplaced=0\n", "")),
        ):
            verdict, text = roundtrip(transcript)
            print(f"--- a format check that does not state a sound verdict ({label}): refused")
            print(text.rstrip("\n") or "snapshot: (no refusal)")
            want(verdict == 1,
                 f"a format check without a sound verdict ({label}) was read as a pass (verdict {verdict})")
            want("refusing to write" in text, f"the refusal for ({label}) did not say it refused")
            if label == "a count left out":
                want("unplaced" in text, "the refusal for the missing count did not name the count")
            elif label == "non-zero exit without a count":
                want("test/cases/parse/b.cml" in text,
                     "the non-zero exit refusal did not name the broken file")
            else:
                want("no CHANGED line named the file" in text,
                     "a count with no line naming the file did not say so")

    for failure in failures:
        print(f"ast snapshot guard self-test: FAILED: {failure}")
    if failures:
        return 1
    print("ast snapshot guard self-test: OK")
    return 0


def main(argv):
    ap = argparse.ArgumentParser(prog="check.py", description="the front end's corpus checks")
    ap.add_argument("--self-test", action="store_true",
                    help="check the record guard on a miniature tree and exit (needs no build)")
    # Not `required=True`: `--self-test` is a mode of its own and runs before any subcommand, and a
    # missing mode is refused below with the same exit code argparse would have used.
    sub = ap.add_subparsers(dest="mode")

    snap = sub.add_parser("snapshot", help="compare (or record) the ASTs of the parse corpus")
    snap.add_argument("--update", action="store_true", help="merge the selected readings into the golden")
    snap.add_argument("--only", action="append", default=[], metavar="GLOB",
                      help="re-hash only the parse cases matching GLOB (repeatable)")
    snap.add_argument("--drop", action="append", default=[], metavar="PATH",
                      help="with --update: this recorded line really should go, so the guard lets it "
                           "(repeatable; a bulk re-record takes a row out only this way)")
    snap.add_argument("--base", default="origin/develop", metavar="REF",
                      help="with --update: where a dropped line's file is looked for when the disk "
                           "lacks it (default origin/develop; an empty REF reads the disk alone)")

    fmt = sub.add_parser("format", help="formatting every accepted file keeps its AST")
    fmt.add_argument("--only", action="append", default=[], metavar="GLOB",
                     help="check only the files matching GLOB (repeatable)")
    fmt.add_argument("--allow-empty", metavar="REASON", default=None,
                     help="allow an empty selection, and print REASON")

    fz = sub.add_parser("fuzz", help="mutated programs give a lossless tree")
    fz.add_argument("iterations", nargs="?", type=int, default=3000)
    fz.add_argument("seed", nargs="?", type=int, default=1)
    fz.add_argument("--only", action="append", default=[], metavar="GLOB",
                    help="mutate only the files matching GLOB (repeatable)")
    fz.add_argument("--allow-empty", metavar="REASON", default=None,
                    help="allow an empty selection, and print REASON")

    args = ap.parse_args(argv[1:])
    if args.self_test:
        return _self_test()
    if args.mode is None:
        ap.print_usage(sys.stderr)
        print("check.py: a mode is required (snapshot | format | fuzz), or --self-test",
              file=sys.stderr)
        return 2
    if args.mode == "snapshot":
        if args.drop and not args.update:
            print("check.py: --drop names a line a re-record may lose; give --update, or drop --drop",
                  file=sys.stderr)
            return 2
        return snapshot(args.update, args.only, args.drop, args.base)
    if args.mode == "format":
        return format_check(args.only, args.allow_empty)
    return fuzz(args.iterations, args.seed, args.only, args.allow_empty)


if __name__ == "__main__":
    sys.exit(main(sys.argv))
