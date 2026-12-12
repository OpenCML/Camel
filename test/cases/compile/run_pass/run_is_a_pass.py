"""`std::run` is a pass: it runs the function it was handed, and the setting that names another
scheduling pass for it is checked before anything runs.

Three readings, all from the command line, because the point is what the pipeline does:

  A. One program, three pipelines: nothing written (the fallback scheduling pass), `std::run`
     written out, and `std::macro std::opt std::run`. The three standard outputs are compared byte
     for byte: the passes in front of `std::run` hand it a partially evaluated residual graph, and
     `std::run` executes what it was handed.
  B. `.opencmlrc`'s `passes.run` names the interpreter: running with nothing written gives the same
     bytes as writing `std::run` on the command line.
  C. `.opencmlrc`'s `passes.run` names `std::opt`, which is not a scheduling pass: the run is
     refused before anything executes -- the standard output is empty (the program's only effect
     never happens), the exit code is non-zero, and the diagnostic names both `passes.run` and
     `std::opt`.
  D. `.opencmlrc`'s `passes.run` names something that is not a pass at all: refused, and told
     apart from C's answer.
  E. The file is found from the entry file's directory upward: the program sits in a
     subdirectory, the command is typed in a third directory whose own `.opencmlrc` carries a key
     that would be refused if it were read, and the parent's `passes.default` runs anyway.
  F. A key the file does not read is refused before anything runs, naming the file, the key and
     where it is written.
  G. A file that is not valid JSON is refused the same way.
  H. A file too large to be a configuration is refused with both sizes.
  I. `passes.default` written as one string is a type error that asks for a list.

Usage: python run_is_a_pass.py   (needs the built camel; no third-party modules)
"""

from __future__ import annotations

import json
import os
import subprocess
import sys
import tempfile
from pathlib import Path

HERE = Path(__file__).resolve().parent
REPO_ROOT = HERE.parents[3]
sys.path.insert(0, str(REPO_ROOT / "test" / "tools"))
from camel_arg import camel_from_argv  # noqa: E402

# `--camel <path>` names the install this case measures; without it the install is this tree's
# `out/latest/bin/camel`. One rule, in one place: test/tools/camel_arg.py.
EXE, ARGV = camel_from_argv(REPO_ROOT)
# The install that binary lives in: the child is given it as CAMEL_HOME, so the compiler this case
# runs and the standard library it reads are the same install whichever one `--camel` named.
INSTALL = str(Path(EXE).resolve().parents[1])

PROGRAM = """func work(n: int) => int {
    return n * n
}

func main() sync {
    let a = work(5)
    let b = work(6)
    let c = a + b
    'run a={} b={} sum={}'->format<a, b, c>->println
}
"""


def camel(cwd: Path, passes: list[str], entry: str = "program.cml") -> subprocess.CompletedProcess:
    exe = EXE
    env = {**os.environ}
    env["CAMEL_HOME"] = INSTALL
    return subprocess.run(
        [str(exe), entry, *passes], cwd=cwd, env=env, capture_output=True, text=True
    )


def main() -> int:
    ok = True
    with tempfile.TemporaryDirectory() as t:
        tmp = Path(t)
        (tmp / "program.cml").write_text(PROGRAM, encoding="utf-8")

        # A: three pipelines over one program.
        paths = {
            "fallback": [],
            "std::run": ["std::run"],
            "std::macro std::opt std::run": ["std::macro", "std::opt", "std::run"],
        }
        out = {}
        for name, passes in paths.items():
            proc = camel(tmp, passes)
            if proc.returncode != 0:
                raise SystemExit(f"{name} failed:\n{proc.stdout}\n{proc.stderr}")
            out[name] = proc.stdout
            print(f"A {name}: {proc.stdout.strip()!r}")
        same = len(set(out.values())) == 1
        print(f"A three pipelines byte-identical: {same}")
        ok = ok and same

        # B: passes.run names the interpreter, written in .opencmlrc.
        (tmp / ".opencmlrc").write_text(
            json.dumps({"passes": {"run": "std::nvm"}}), encoding="utf-8"
        )
        with_rc = camel(tmp, [])
        with_cli = camel(tmp, ["std::run"])
        b_same = with_rc.stdout == with_cli.stdout and with_rc.returncode == 0 and with_cli.returncode == 0
        print(f"B .opencmlrc run=std::nvm: {with_rc.stdout.strip()!r}")
        print(f"B std::run on the command line: {with_cli.stdout.strip()!r}")
        print(f"B same bytes: {b_same}")
        ok = ok and b_same

        # C: passes.run names a pass that is not a scheduling pass.
        (tmp / ".opencmlrc").write_text(
            json.dumps({"passes": {"run": "std::opt"}}), encoding="utf-8"
        )
        refused = camel(tmp, ["std::run"])
        c_empty = refused.stdout == ""
        c_named = "passes.run" in refused.stderr and "std::opt" in refused.stderr
        c_exit = refused.returncode != 0
        print(f"C exit {refused.returncode}, stdout empty {c_empty}, names passes.run {c_named and 'and std::opt'}")
        print(f"C stderr: {refused.stderr.strip()}")
        ok = ok and c_empty and c_named and c_exit

        # D: passes.run names a name that is not a pass at all -- a different refusal from C's:
        # the configuration names something the pipeline cannot even read as a pass, so the answer
        # is "which is not a pass", not "which is not a scheduling pass". Three things at once again:
        # the run is refused, nothing of the program happens (stdout empty), and the diagnostic names
        # both `passes.run` and the name it was given.
        for not_a_pass in ("std::nope", "work"):
            (tmp / ".opencmlrc").write_text(
                json.dumps({"passes": {"run": not_a_pass}}), encoding="utf-8"
            )
            refused_name = camel(tmp, ["std::run"])
            d_empty = refused_name.stdout == ""
            d_named = "passes.run" in refused_name.stderr and not_a_pass in refused_name.stderr
            d_branch = "not a pass" in refused_name.stderr and "not a scheduling pass" not in refused_name.stderr
            d_exit = refused_name.returncode != 0
            print(
                f"D run={not_a_pass} exit {refused_name.returncode}, stdout empty {d_empty}, "
                f"names passes.run and {not_a_pass} {d_named}, branch is 'not a pass' {d_branch}"
            )
            print(f"D stderr: {refused_name.stderr.strip()}")
            ok = ok and d_empty and d_named and d_branch and d_exit

        # E: the file is found from the entry file's directory upward. The command is typed in a
        # third directory whose own `.opencmlrc` is a decoy carrying a key that would be refused if
        # it were read, and the entry file sits in a subdirectory of the directory that has the
        # real file. One reading then proves three things: `passes.default` runs when the command
        # line writes no pass, the entry file's parents are where the file was found, and the
        # directory the command was typed in was not read at all.
        sub = tmp / "sub"
        elsewhere = tmp / "elsewhere"
        sub.mkdir()
        elsewhere.mkdir()
        (sub / "program.cml").write_text(PROGRAM, encoding="utf-8")
        (elsewhere / ".opencmlrc").write_text(
            json.dumps({"passes": {"suffix": ["std::nop"]}}), encoding="utf-8"
        )
        (tmp / ".opencmlrc").write_text(
            json.dumps({"passes": {"default": ["std::stats"], "run": "std::nvm"}}), encoding="utf-8"
        )
        found = camel(elsewhere, [], entry="../sub/program.cml")
        e_stats = "GRAPH_STATS" in found.stdout
        e_ran = "run a=25 b=36 sum=61" in found.stdout
        e_exit = found.returncode == 0
        e_cwd_not_read = found.stderr.strip() == ""
        print(f"E exit {found.returncode}, passes.default ran {e_stats}, program ran {e_ran}, "
              f"typed-in directory not read {e_cwd_not_read}")
        if not e_cwd_not_read:
            print(f"E stderr: {found.stderr.strip()}")
        ok = ok and e_stats and e_ran and e_exit and e_cwd_not_read

        # F: a key the file does not read is refused before anything runs -- the message names the
        # file, the key and where it is, the program's effect never happens, and the exit code is
        # the command line's own (1), not the program's.
        (tmp / ".opencmlrc").write_text(
            '{\n  "passes": {\n    "run": "std::nvm",\n    "suffix": ["std::nop"]\n  }\n}\n',
            encoding="utf-8",
        )
        refused_key = camel(sub, [])
        f_empty = refused_key.stdout == ""
        f_exit = refused_key.returncode == 1
        f_file = ".opencmlrc:4:5:" in refused_key.stderr
        f_key = "passes.suffix" in refused_key.stderr
        f_reads = "'passes.default'" in refused_key.stderr and "'passes.run'" in refused_key.stderr
        print(f"F exit {refused_key.returncode}, stdout empty {f_empty}, names file:line:col "
              f"{f_file}, names the key {f_key}, names the two it reads {f_reads}")
        print(f"F stderr: {refused_key.stderr.strip()}")
        ok = ok and f_empty and f_exit and f_file and f_key and f_reads

        # G: a file that is not valid JSON is refused the same way, naming the file.
        (tmp / ".opencmlrc").write_text('{"passes": }\n', encoding="utf-8")
        refused_json = camel(sub, [])
        g_empty = refused_json.stdout == ""
        g_exit = refused_json.returncode == 1
        g_file = ".opencmlrc:" in refused_json.stderr
        g_json = "not valid JSON" in refused_json.stderr
        print(f"G exit {refused_json.returncode}, stdout empty {g_empty}, names the file {g_file}, "
              f"says not valid JSON {g_json}")
        print(f"G stderr: {refused_json.stderr.strip()}")
        ok = ok and g_empty and g_exit and g_file and g_json

        # H: a file too large to be a configuration is refused with both numbers, so "too large"
        # reads as its own answer -- not "cannot be read", not "not JSON" (the bytes here are
        # spaces, which would otherwise be a JSON error).
        (tmp / ".opencmlrc").write_text(" " * (512 * 1024 + 1), encoding="utf-8")
        too_big = camel(sub, [])
        h_empty = too_big.stdout == ""
        h_exit = too_big.returncode == 1
        h_file = ".opencmlrc:" in too_big.stderr
        h_both = "524289" in too_big.stderr and "524288" in too_big.stderr
        print(f"H exit {too_big.returncode}, stdout empty {h_empty}, names the file {h_file}, "
              f"gives both sizes {h_both}")
        print(f"H stderr: {too_big.stderr.strip()}")
        ok = ok and h_empty and h_exit and h_file and h_both

        # I: `passes.default` written as one string is a type error that asks for a list, rather
        # than being read leniently as a one-pass list.
        (tmp / ".opencmlrc").write_text('{"passes": {"default": "std::nvm"}}\n', encoding="utf-8")
        not_a_list = camel(sub, [])
        i_empty = not_a_list.stdout == ""
        i_exit = not_a_list.returncode == 1
        i_key = "passes.default" in not_a_list.stderr
        i_list = "expects a list of pass names" in not_a_list.stderr
        print(f"I exit {not_a_list.returncode}, stdout empty {i_empty}, names the key {i_key}, "
              f"asks for a list {i_list}")
        print(f"I stderr: {not_a_list.stderr.strip()}")
        ok = ok and i_empty and i_exit and i_key and i_list
    print("run is a pass: " + ("PASS" if ok else "FAIL"))
    return 0 if ok else 1


if __name__ == "__main__":
    sys.exit(main())
