# Copyright (c) the OpenCML Organization
# SPDX-License-Identifier: MIT

"""The canonical export after `std::opt` reads static slots by their type.

The export writes each static slot by its type: a function constant by the graph it names, an
ordinary value by its value. Once `std::opt` has inlined the entry call into the root, the export
crosses the body's calls; a literal argument in the same static area as function values is not a
callee.

The case is the one-line program this covers. It asserts the observable contract only: the
pipeline exits 0 and what it writes is the version 2 document, parsed as JSON. A slot whose type
is not a function is not a callee, and an export that wrote a broken document would still fail
here.
"""

from __future__ import annotations

import json
import subprocess
import sys
from pathlib import Path

ROOT = Path(__file__).resolve().parents[3]
sys.path.insert(0, str(ROOT / "test" / "tools"))
from camel_arg import camel_from_argv  # noqa: E402

EXE, ARGV = camel_from_argv(ROOT)
CASE = ROOT / "test" / "cases" / "trans" / "canonical_opt_static_slot.cml"


def main() -> int:
    # Why the pipeline ends in `std::nop`: the case's subject is the canonical document the export
    # writes after `std::opt` -- `std::jgir canonical=true` parses as JSON here -- and `std::jgir`
    # hands the graph on, so the fallback would run `canonical_opt_static_slot.cml` behind the
    # document and its exit code and bytes would land inside the JSON this case parses. The
    # document is what is asserted; the program's own run is not.
    done = subprocess.run(
        [str(EXE), str(CASE), *ARGV, "std::opt", "std::jgir", "canonical=true", "std::nop"],
        cwd=str(ROOT),
        capture_output=True,
        text=True,
    )
    assert done.returncode == 0, (
        "the canonical export of the optimized program must succeed; it exited "
        f"{done.returncode}\nstdout:\n{done.stdout}\nstderr:\n{done.stderr}"
    )
    body = "\n".join(
        line for line in done.stdout.splitlines() if not line.startswith("GRAPH_STATS")
    )
    document = json.loads(body)
    assert document["format"] == "camel.gir", document.get("format")
    assert document["version"] == 2 and document["canonical"] is True, (
        "canonical=true is the version 2 document (docs/design/testing/checking.cn.md 9)"
    )
    assert document["graphs"], "the document names no graph, so nothing was exported"
    print("canonical export after std::opt: PASS")
    return 0


if __name__ == "__main__":
    sys.exit(main())