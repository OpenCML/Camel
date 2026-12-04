# Copyright (c) the OpenCML Organization
# SPDX-License-Identifier: MIT

"""Check carried CUDA storage and the faults immediately before and after the first retain."""

import json
import os
from pathlib import Path
import subprocess
import sys
import tempfile

ROOT = Path(__file__).resolve().parents[4]
sys.path.insert(0, str(ROOT / "test" / "tools"))
from camel_arg import camel_from_argv

CASE = Path(__file__).with_suffix(".cml")


def check_unforwarded(camel):
    program = CASE.with_name("recursive_residency_guards.cml")
    run = subprocess.run(
        [str(camel), "--devices", "0", "--arg", "n=3", str(program),
         "tiles::compile", "std::jgir", "std::fvm"],
        capture_output=True, text=True, env={**os.environ, "CAMEL_HOME": str(camel.parent.parent)},
        check=True,
    )
    document, _ = json.JSONDecoder().raw_decode(run.stdout[run.stdout.index("\n{") + 1:])
    graphs = {graph["name"]: graph for graph in document["graphs"]}
    for caller, callee in (
        ("forked", "forked"), ("changed", "changed"), ("shared", "shared"),
        ("written", "written"), ("left", "right"), ("right", "left"),
        ("observed", "observed"), ("dormant", "dormant"),
    ):
        graph = graphs[caller]
        nodes = {node["id"]: node for node in graph["nodes"]}
        call = next(node for node in nodes.values() if node["kind"] == "FUNC" and node["label"] == callee)
        edge = next(edge for edge in graph["edges"] if edge["target"] == call["id"]
                    and edge["kind"] == "normal" and edge["targetIndex"] == 0)
        retained = nodes[edge["source"]]["label"] == "tiles:retain_block"
        assert retained == (caller == "dormant"), caller
    assert run.stdout.splitlines()[-7:] == ["20.0", "40.0", "10.0", "20.0", "10.0", "10.0", "11.0"], run.stdout


def main():
    binary, remaining = camel_from_argv(ROOT)
    camel = Path(binary)
    if remaining:
        raise SystemExit("unexpected arguments: " + " ".join(remaining))
    with tempfile.TemporaryDirectory() as directory:
        for count, before, after, fault in (
            (0, 0, 0, None), (1, 3, 5, None), (3, 3, 5, None),
            (1, 0, 0, "12 / before"), (2, 3, 0, "30 / after"),
        ):
            profile = Path(directory) / f"{count}-{before}-{after}.json"
            run = subprocess.run([
                str(camel), "--devices", "0", "--arg", f"rounds_count={count}",
                "--arg", f"before={before}", "--arg", f"after={after}",
                str(CASE), "tiles::compile", "std::profile", f"json={profile}", "std::fvm",
            ], capture_output=True, text=True, env={**os.environ, "CAMEL_HOME": str(camel.parent.parent)})
            if fault:
                assert run.returncode != 0 and "DivisionByZero" in run.stderr and fault in run.stderr, run.stderr
                continue
            assert run.returncode == 0, run.stderr
            assert ("10.0" if count else "0.0") in run.stdout.splitlines(), run.stdout
            work = json.loads(profile.read_text())["device_work"]
            assert work["kernels"] == count, work
            assert work["to_device_bytes"] == (16 if count else 0), work

    check_unforwarded(camel)
    print("recursive resident input, zero trips and ordered faults passed")


if __name__ == "__main__":
    main()
