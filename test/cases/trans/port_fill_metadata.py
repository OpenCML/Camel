"""Verify port metadata and real node output types in all DOT exporters."""
import os
import re
import subprocess
import sys
from pathlib import Path

ROOT = Path(__file__).resolve().parents[3]
sys.path.insert(0, str(ROOT / "test" / "tools"))
from camel_arg import camel_from_argv  # noqa: E402

# The install this case measures: `--camel <path>` names it; without it this tree's `out/latest/bin/camel`. One rule, in one place: test/tools/camel_arg.py.
EXE, ARGV = camel_from_argv(ROOT)
env = dict(os.environ)
env.setdefault("CAMEL_HOME", str(Path(EXE).resolve().parents[1]))
for export in ("rgir", "gir", "argir", "agir"):
    result = subprocess.run([EXE, "--color", "never", str(Path(__file__).with_suffix(".cml")), "std::" + export], capture_output=True, text=True, env=env, cwd=ROOT)
    assert result.returncode == 0, result.stderr
    rows = [dict(re.findall(r'(\w+)="([^"]*)"', line)) for line in result.stdout.splitlines()]
    for name, kind, index in (("offset", "with", "0"), ("items", "normal", "0"), ("offset", "capture", "0"), ("count", "capture", "1"), ("pair", "capture", "0"), ("record", "capture", "1")):
        assert any(row.get("param_name") == name and row.get("param_kind") == kind and row.get("param_index") == index for row in rows), (export, name, kind)
    # An aggregate is the operator that builds it (`:op/fill`), and a closure is a BIND node.
    for value_type in ("int[]", "(int, int)", "{ value: int, size: int }"):
        assert any(row.get("type") == "OPER" and row.get("label", "").replace("\\n", "") == "std:op/fill" and row.get("value_type") == value_type for row in rows), (export, value_type)
    assert any(row.get("type") == "BIND" and row.get("value_type") == "() => int[] pure" for row in rows), (export, "closure")
    for kind, value_type in (("DATA", "int[]"), ("OPER", "bool"), ("CALL", "int[]"), ("FUNC", "int[]"), ("PICK", "int[]")):
        assert any(row.get("type") == kind and row.get("value_type") == value_type for row in rows), (export, kind, value_type)
    # A member read is the operator that reads the member, and its row carries that operator's URI
    # as the label: `:op/access` reads an element by position, `:op/access_key` a field by name. A
    # rich dump wraps a long label over two lines inside the DOT string.
    assert any(row.get("label", "").replace("\\n", "") in ("std:op/access", "std:op/access_key") and row.get("value_type") == "int" for row in rows), (export, "member read", "int")
    assert not any(row.get("type") in ("ARGS", "EXIT") and row.get("value_type") for row in rows), "synthetic boundaries must not claim a node value type"
    # The pipeline ends in `std::nop`: the export's metadata is what is read here, and the example
    # program is an input whose rounds are not this check's question.
    loops = subprocess.run([EXE, str(ROOT / "test/cases/linear/loops/captures.cml"), "std::" + export, "std::nop"], capture_output=True, text=True, env=env, cwd=ROOT)
    assert loops.returncode == 0, loops.stderr
    loop_rows = [dict(re.findall(r'(\w+)="([^"]*)"', line)) for line in loops.stdout.splitlines()]
    loop_types = {row["value_type"] for row in loop_rows if row.get("type") == "LOOP"}
    assert {"int", "int..", "(int, int).."}.issubset(loop_types) and all(loop_types), (export, loop_types)
print("port/fill metadata: PASS")
