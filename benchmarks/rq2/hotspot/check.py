#!/usr/bin/env python3
# Copyright (c) the OpenCML Organization
# SPDX-License-Identifier: MIT

"""Run tiny HotSpot grids and compare every element to the scalar reference."""

import argparse
import json
import os
from pathlib import Path
import subprocess
import tempfile

import numpy as np

from reference import simulate


HERE = Path(__file__).resolve().parent


def check(camel, device, folder, rows, cols, steps):
    count = rows * cols
    initial = np.array([36 + ((11 * i * i + 19 * i) % 131) for i in range(count)], dtype="<f4")
    power = np.array([((i + 3) * 71) % 397 for i in range(count)], dtype="<f4")
    shape = (rows, cols)
    np.save(folder / "temperature.npy", initial.reshape(shape))
    np.save(folder / "power.npy", power.reshape(shape))
    output = folder / "result.npy"
    profile = folder / "profile.json"
    install = camel.parent.parent
    env = dict(os.environ, CAMEL_HOME=str(install))
    env["PATH"] = os.pathsep.join((str(camel.parent), str(install / "libs"), env["PATH"]))
    on_device = device != "cpu"
    command = [
        str(camel), "--devices", device,
        "--arg", f"temperature={folder / 'temperature.npy'}",
        "--arg", f"power={folder / 'power.npy'}",
        "--arg", f"output={output}", "--arg", f"steps={steps}",
        "--arg", f"stats={str(on_device).lower()}",
        str(HERE / "hotspot.cml"), "tiles::compile",
    ]
    if on_device:
        command.extend(("std::profile", f"json={profile}"))
    result = subprocess.run(command + ["std::fvm"], env=env, text=True,
                            capture_output=True, timeout=30)
    if result.returncode:
        raise RuntimeError(f"{shape} steps={steps}:\n{result.stdout}{result.stderr}")
    got = np.load(output)
    expected = np.array(simulate(initial, power, rows, cols, steps), dtype="<f4").reshape(shape)
    if got.dtype != np.dtype("<f4") or got.shape != shape:
        raise AssertionError(f"wrong result type or shape: {got.dtype} {got.shape}")
    if steps == 0:
        np.testing.assert_array_equal(got.view(np.uint32), expected.view(np.uint32))
    else:
        error = np.abs(got - expected)
        if not np.all(error <= np.maximum(2e-5, 4 * np.abs(np.spacing(expected)))):
            raise AssertionError(f"{shape} steps={steps}: largest error {error.max()}")
    metrics = ""
    kernels = 0
    transfers = None
    if on_device:
        if not profile.is_file():
            raise RuntimeError("a profiling build is required to verify real CUDA execution")
        report = json.loads(profile.read_text(encoding="utf-8-sig"))
        work = report["device_work"]
        kernels = work["kernels"]
        transfers = tuple(work[key] for key in ("transfers", "to_device_bytes", "to_host_bytes"))
        pool = next(json.loads(line) for line in result.stdout.splitlines()
                    if line.startswith('{"idle_bytes"'))
        metrics = (f" transfers={work['transfers']} h2d={work['to_device_bytes']}"
                   f" d2h={work['to_host_bytes']} syncs={work['syncs']}"
                   f" peak_live_bytes={pool['peak_live_bytes']}"
                   f" peak_reserved_bytes={pool['peak_reserved_bytes']}")
        if report["device"] != f"cuda:{device}" or (steps == 0 and kernels != 0) or kernels < steps:
            raise AssertionError(f"unexpected CUDA profile {report['device_work']}")
        if steps == 0 and any(transfers):
            raise AssertionError(f"zero steps moved device data: {work}")
        if steps > 0 and not all(transfers):
            raise AssertionError(f"missing initial upload or final download: {work}")
    print(f"HotSpot {rows}x{cols} steps={steps} devices={device} cuda_kernels={kernels}{metrics} PASS")
    return transfers


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--camel", type=Path, required=True)
    parser.add_argument("--device", default="0")
    args = parser.parse_args()
    cases = ((3, 7, (0, 1, 2, 3)), (1, 4, (1, 2)), (4, 1, (1, 2)), (1, 1, (1, 2)))
    with tempfile.TemporaryDirectory(prefix="camel-hotspot-") as tmp:
        first_transfers = {}
        for rows, cols, rounds in cases:
            for steps in rounds:
                case = Path(tmp) / f"{rows}x{cols}-{steps}"
                case.mkdir()
                transfers = check(args.camel.resolve(), args.device, case, rows, cols, steps)
                if steps == 0 or transfers is None:
                    continue
                expected = first_transfers.setdefault((rows, cols), transfers)
                if transfers != expected:
                    raise AssertionError(f"{rows}x{cols} steps={steps}: transfers {transfers} != {expected}")


if __name__ == "__main__":
    main()
