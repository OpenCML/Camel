"""Exercise the construction of the waits (sync and order edges), source rewrites, and bounded cleanup through the CLI."""
import json
import os
from pathlib import Path
import subprocess
import sys
import tempfile

ROOT = Path(__file__).resolve().parents[3]
sys.path.insert(0, str(ROOT / "test" / "tools"))
from camel_arg import camel_from_argv  # noqa: E402

# `--camel <path>` names the install this case measures; without it the install is this tree's
# `out/latest/bin/camel`. One rule, in one place: test/tools/camel_arg.py.
EXE, ARGV = camel_from_argv(ROOT)
# The install that binary lives in: the child is given it as CAMEL_HOME, so the compiler this case
# runs and the standard library it reads are the same install whichever one `--camel` named.
ENV = dict(os.environ, CAMEL_HOME=str(Path(EXE).resolve().parents[1]))
CASES = ROOT / "test/cases"

def run(source, *passes):
    proc = subprocess.run([EXE, str(source), *passes], cwd=ROOT, env=ENV,
                          capture_output=True, text=True, timeout=20)
    assert proc.returncode == 0, proc.stderr
    return proc.stdout

def export(source, *passes):
    # `std::jgir` is a translation pass: it prints the graph and hands it on, so without `std::nop`
    # after it the run falls back to executing the program and the graph's JSON is followed by the
    # program's own output.
    return json.loads(run(source, *passes, "std::jgir", "std::nop"))

chain = CASES / "opt/generic/control_chain.cml"
raw = export(chain)
assert all(e["kind"] != "control" for g in raw["graphs"] for e in g["edges"]), "a control edge is back"
assert any(n["kind"] == "GATE" for g in raw["graphs"] for n in g["nodes"])
for pipeline in ([], ["std::cxx::inline"], ["std::opt"], ["std::cxx::order"]):
    for backend in ("std::nvm", "std::fvm", "std::jit", "std::prl"):
        assert run(chain, *pipeline, backend).split() == ["1", "2"]

sample = CASES / "opt/inline/consecutive_sync_calls.cml"
# The optimizer inlines the entry into the root, so the rewritten body is the root graph; a dump
# reads the graphs the entry runs, and the inlined `main` is a declaration no node uses.
optimized = export(sample, "std::opt")["graphs"]
assert all(e["kind"] != "control" for g in optimized for e in g["edges"]), (
    "integrated optimizer wrote a control edge")

branch = CASES / "opt/progen/findings/inline_untaken_arm_fault.cml"
before = export(branch, "std::cxx::inline")
after = export(branch, "std::cxx::inline", "std::cxx::order")
assert after == export(branch, "std::cxx::inline", "std::cxx::order", "std::cxx::order"), "cleanup is not idempotent"
for old, new in zip(before["graphs"], after["graphs"]):
    assert old["nodes"] == new["nodes"], "cleanup changed nodes or branch metadata"
    assert [e for e in old["edges"] if e["kind"] not in ("order",)] == [
        e for e in new["edges"] if e["kind"] not in ("order",)], "cleanup changed value edges"
    boundaries = {n["id"] for n in old["nodes"] if n["kind"] in ("PICK", "JOIN")}
    # The graph has three kinds of edge -- data, sync and order (docs/design/effects/edges.cn.md
    # sections 1, 5.3 and 5.4) -- and `std::cxx::order` drops only the order edges a path of edges
    # that order already implies. So an edge of the other kinds that touches a branch boundary may
    # not move, and the failure names every edge that moved (kind and both ends) rather than saying
    # that some set differs.
    def boundary_edges(g):
        return sorted(
            (e["kind"], e["source"], e["target"])
            for e in g["edges"]
            if e["source"] in boundaries or e["target"] in boundaries
        )
    old_boundary, new_boundary = boundary_edges(old), boundary_edges(new)
    lost = [e for e in old_boundary if e not in new_boundary]
    gained = [e for e in new_boundary if e not in old_boundary]
    moved = [e for e in lost if e[0] != "order"] + gained
    if moved:
        raise AssertionError(
            "branch boundary edges changed: dropped %r, added %r"
            % ([e for e in lost if e[0] != "order"], gained))
for backend in ("std::nvm", "std::fvm", "std::jit", "std::prl"):
    assert run(branch, "std::cxx::inline", "std::cxx::order", backend).strip() == ""

with tempfile.TemporaryDirectory() as folder:
    source = Path(folder) / "long_chain.cml"
    source.write_text("func main() => int sync {\n" +
                      "".join(f"println({i})\n" for i in range(256)) + "return 0\n}\n")
    main = next(g for g in export(source)["graphs"] if g["name"] == "main")
    assert sum(e["kind"] == "sync" for e in main["edges"]) >= 256
print("Wait construction, rewrites, branch protection and linear chain: PASS")
