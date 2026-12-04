# Copyright (c) the OpenCML Organization
# SPDX-License-Identifier: MIT

"""Check that uncached loop entries stay private and only the first step transfers inputs."""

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
COUNTERS = ("to_device_bytes", "to_host_bytes", "transfers", "syncs")


def read_run(camel, directory, rounds):
    profile = directory / f"profile-{rounds}.json"
    env = dict(os.environ, CAMEL_HOME=str(camel.parent.parent))
    run = subprocess.run([
        str(camel), "--devices", "0", "--arg", f"rounds={rounds}", "--arg", "factor=2.5",
        str(CASE), "tiles::compile", "std::profile", f"json={profile}", "std::fvm",
    ], cwd=directory, env=env, text=True, capture_output=True, timeout=20)
    if run.returncode:
        raise AssertionError(f"rounds {rounds} exited {run.returncode}:\n{run.stdout}{run.stderr}")
    report = json.loads(profile.read_text(encoding="utf-8-sig"))
    expected = [
        f"[{5.0 * rounds:.1f}, {7.0 + 7.5 * rounds:.1f}]",
        f"[{7.5 * rounds:.1f}, {7.0 + 9.0 * rounds:.1f}]",
    ]
    observed = [line for line in run.stdout.splitlines() if line.startswith("[")]
    assert observed == expected, (rounds, observed, expected)
    return report


def main():
    binary, remaining = camel_from_argv(ROOT)
    if remaining:
        raise SystemExit("unexpected arguments: " + " ".join(remaining))
    camel = Path(binary).resolve()
    with tempfile.TemporaryDirectory(prefix="camel-while-resident-") as tmp:
        zero, once, twice = (read_run(camel, Path(tmp), rounds) for rounds in range(3))
    idle = zero["device_work"]
    assert idle["kernels"] == 0 and all(idle[key] == 0 for key in COUNTERS), idle
    assert once["device"] == twice["device"] == "cuda:0"
    first, second = once["device_work"], twice["device_work"]
    assert second["kernels"] > first["kernels"] > 0, (first, second)
    assert all(first[key] > 0 and second[key] == first[key] for key in COUNTERS), (first, second)
    print("while resident arrays and scalars passed")


if __name__ == "__main__":
    main()
