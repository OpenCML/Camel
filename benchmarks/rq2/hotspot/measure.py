#!/usr/bin/env python3
# Copyright (c) the OpenCML Organization
# SPDX-License-Identifier: MIT

"""Record a paired reading for the two-step 512-square HotSpot stencil."""

import argparse
from contextlib import nullcontext
import csv
from datetime import datetime, timezone
import hashlib
import json
import os
from pathlib import Path
import platform
import random
import shutil
import statistics
import subprocess
import sys
import threading
import time

import numpy as np


HERE = Path(__file__).resolve().parent
sys.path.insert(0, str(HERE.parents[1]))
from common.envinfo import frozen_source_tree, gpu_driver_blockers, has_gpu_memory_sample

SHAPE = (512, 512)
STEPS = 2
BOOTSTRAP_DRAWS = 10_000
SEED = 20261203
RODINIA = "https://github.com/socal-ucr/Rodinia/tree/761c16c62c8dc20aac6814ae63f6f7095de754b4/cuda/hotspot"


def sha256(path):
    with path.open("rb") as stream:
        return hashlib.file_digest(stream, "sha256").hexdigest()


def file_fact(path):
    return {"path": str(path), "sha256": sha256(path)}


def stage_source(source, target):
    text = source.read_text(encoding="utf-8")
    prefix, boundary, _ = text.partition("\nfunc main(")
    if not boundary or "func thermal_step(" not in prefix or "func coefficients(" not in prefix:
        raise ValueError(f"cannot find shared stencil and coefficient declarations in {source}")
    window = (HERE / "window.cml").read_text(encoding="utf-8")
    target.write_text("import { reshape } from tensor\nimport { timed } from time\nimport { input } from io\n" +
                      prefix + "\n" + window, encoding="utf-8")


def stage_inputs(folder, source, provenance, shape):
    paths = [folder / "temperature.npy", folder / "power.npy"]
    fact = {"kind": "synthetic_deterministic", "origin": "measure.py integer index recipe"}
    if source:
        arrays = [np.loadtxt(path, dtype="<f4") for path in source]
        if any(value.shape != (shape[0] * shape[1],) for value in arrays):
            raise ValueError("expected one temperature/power float per row in a Rodinia text file")
        fact = {"kind": "provided_rodinia_text", "origin": provenance,
                "original_sha256": [file_fact(path) for path in source]}
    else:
        i = np.arange(shape[0] * shape[1], dtype=np.int64)
        arrays = [36 + (11 * i * i + 19 * i) % 131, ((i + 3) * 71) % 397]
    for path, array in zip(paths, arrays):
        field = np.asarray(array, dtype="<f4").reshape(shape)
        if not np.isfinite(field).all():
            raise ValueError(f"nonfinite field {path.name}")
        np.save(path, field, allow_pickle=False)
    fact["npy"] = [file_fact(path) for path in paths]
    return paths, fact


def run_command(args, **kwargs):
    return subprocess.run(args, text=True, encoding="utf-8", errors="replace",
                          capture_output=True, check=False, **kwargs)


def environment(camel):
    install = camel.parent.parent
    env = dict(os.environ, CAMEL_HOME=str(install))
    env.pop("CAMEL_STD_LIB", None)
    env.pop("CAMEL_PACKAGES", None)
    env["PATH"] = os.pathsep.join((str(camel.parent), str(install / "libs"), env["PATH"]))
    return env


def markers(stdout):
    output = {}
    for line in stdout.splitlines():
        key, _, value = line.partition(" ")
        if key.startswith("HOTSPOT_"):
            if key in output:
                raise ValueError(f"duplicate marker {key}")
            output[key] = value
    return output


def collect_window(args, camel, folder, observer):
    """Timestamp the ready handshake without putting process launch in the stencil timer."""
    stderr = folder / "stderr.log"
    stdout = folder / "stdout.log"
    ready_ns = None
    with stderr.open("w", encoding="utf-8") as errors, stdout.open("w", encoding="utf-8") as log:
        start = time.perf_counter_ns()
        with subprocess.Popen(args, env=environment(camel), cwd=folder, stdin=subprocess.PIPE,
                              stdout=subprocess.PIPE, stderr=errors, text=True,
                              encoding="utf-8", errors="replace") as child:
            pid = child.pid

            def stop():
                if child.poll() is None:
                    child.kill()

            watchdog = threading.Timer(120, stop)
            watchdog.start()
            try:
                with (observer(child, args) if observer else nullcontext()):
                    for line in child.stdout:
                        if line.strip() == "HOTSPOT_READY":
                            if ready_ns is not None:
                                raise ValueError(f"duplicate ready marker in {stdout}")
                            ready_ns = time.perf_counter_ns() - start
                            child.stdin.write("\n")
                            child.stdin.flush()
                        log.write(line)
                    if child.wait() or ready_ns is None:
                        raise RuntimeError(f"Camel did not finish the ready handshake and trial. See {stderr}")
            finally:
                watchdog.cancel()
                stop()
    return pid, ready_ns, markers(stdout.read_text(encoding="utf-8"))


def run_window(camel, device, program, inputs, folder, shape, warm, *, profile=False, observer=None):
    folder.mkdir()
    result_file = folder / "result.npy"
    profile_file = folder / "profile.json"
    cuda = device != "cpu"
    args = [str(camel), "--devices", device]
    for key, value in dict(temperature=inputs[0], power=inputs[1], output=result_file,
                           steps=STEPS, warmup=str(warm).lower(), cuda=str(cuda).lower()).items():
        args += ["--arg", f"{key}={value}"]
    args.append(str(program))
    if cuda:
        args.append("tiles::compile")
    if profile:
        args.extend(("std::profile", f"json={profile_file}"))
    args.append("std::fvm")
    pid, startup_ns, readout = collect_window(args, camel, folder, observer)
    elapsed = int(readout["HOTSPOT_NS"])
    if elapsed <= 0 or ("HOTSPOT_WARM" in readout) != warm or ("HOTSPOT_POOL" in readout) != cuda:
        raise ValueError(f"incorrect measurement markers in {folder}")
    output = np.load(result_file, allow_pickle=False)
    if output.dtype != np.dtype("<f4") or output.shape != shape or not np.isfinite(output).all():
        raise ValueError(f"invalid output array in {folder}")
    row = {"pid": pid, "device": device, "command": args, "warmup_windows": int(warm),
           "startup_ns": startup_ns, "elapsed_ns": elapsed, "result": file_fact(result_file)}
    if cuda:
        row["pool"] = json.loads(readout["HOTSPOT_POOL"])
        if not 0 < row["pool"]["peak_live_bytes"] <= row["pool"]["peak_reserved_bytes"]:
            raise ValueError(f"bad CUDA pool high-water mark in {folder}")
    if profile:
        report = json.loads(profile_file.read_text(encoding="utf-8-sig"))
        row["device_work"] = report["device_work"]
        if report["device"] != f"cuda:{device}" or row["device_work"]["kernels"] < STEPS:
            raise ValueError(f"expected real CUDA work in {profile_file}")
    return row, output


def compare(cpu, cuda):
    distance = np.abs(cuda - cpu)
    allowed = np.maximum(2e-5, 4 * np.abs(np.spacing(cpu)))
    if np.any(distance > allowed):
        raise AssertionError(f"HotSpot CPU/CUDA mismatch, maximum absolute error {distance.max()}")
    return float(distance.max())


def summary(pairs):
    measurements = [(p["cpu"]["elapsed_ns"], p["cuda"]["elapsed_ns"],
                     p["cpu"]["startup_ns"], p["cuda"]["startup_ns"]) for p in pairs]

    def medians(sample):
        cpu, cuda, cpu_start, cuda_start = zip(*sample)
        return (statistics.median(cpu), statistics.median(cuda),
                statistics.median(x / y for x, y in zip(cpu, cuda)),
                statistics.median(cpu_start), statistics.median(cuda_start))

    center = medians(measurements)
    generator = random.Random(SEED)
    draws = [medians(generator.choices(measurements, k=len(measurements)))
             for _ in range(BOOTSTRAP_DRAWS)]
    result = {}
    metrics = ("cpu_ns", "cuda_ns", "paired_speedup", "cpu_startup_ns", "cuda_startup_ns")
    cpu, cuda, cpu_start, cuda_start = zip(*measurements)
    observed = (cpu, cuda, [x / y for x, y in zip(cpu, cuda)], cpu_start, cuda_start)
    for label, median, sample, distribution in zip(metrics, center, observed, zip(*draws)):
        values = sorted(distribution)
        result[label] = {"samples": list(sample), "median": median, "min": min(sample), "bootstrap_percentile_95":
                         [values[int((len(values) - 1) * p)] for p in (0.025, 0.975)]}
    result["paired_samples"] = len(measurements)
    return result


def snapshot():
    data = {"utc": datetime.now(timezone.utc).isoformat(), "platform": platform.platform(),
            "processor": platform.processor(), "logical_cpus": os.cpu_count()}
    if hasattr(os, "getloadavg"):
        data["load_average"] = os.getloadavg()
    if os.name == "nt" and (powershell := shutil.which("powershell.exe")):
        try:
            load = run_command([powershell, "-NoProfile", "-NonInteractive", "-Command",
                                "(Get-CimInstance Win32_Processor | Measure-Object LoadPercentage -Average).Average"],
                               timeout=10)
            data["cpu_load_percent"] = float(load.stdout.strip()) if not load.returncode else None
        except (OSError, subprocess.TimeoutExpired, ValueError):
            data["cpu_load_percent"] = None
    smi = shutil.which("nvidia-smi")
    if not smi:
        data["nvidia_smi"] = "unavailable"
        return data
    for name, query, keys in (
        ("gpus", "query-gpu", "index,uuid,name,driver_version,utilization.gpu,utilization.memory,"
                              "memory.total,memory.used,temperature.gpu,power.draw,pstate"),
        ("compute_apps", "query-compute-apps", "gpu_uuid,pid,process_name,used_memory"),
    ):
        try:
            result = run_command([smi, f"--{query}={keys}", "--format=csv,noheader,nounits"], timeout=10)
        except (OSError, subprocess.TimeoutExpired) as error:
            data[name] = {"unavailable": str(error)}
            continue
        rows = list(csv.reader(result.stdout.splitlines(), skipinitialspace=True))
        data[name] = ([dict(zip(keys.split(","), row)) for row in rows if row]
                      if result.returncode == 0 else {"unavailable": result.stdout + result.stderr})
    return data


def memory_audit(args, program, inputs, baseline):
    # Share the existing workstation sampler used by the C2 preliminary reader.
    tool_dir = next(folder / "benchmarks" / "e16gpu" for folder in HERE.parents
                    if (folder / "benchmarks" / "e16gpu" / "c2_prelim.py").is_file())
    sys.path.insert(0, str(tool_dir))
    try:
        from c2_prelim import DedicatedMemory, ProcessSample
    finally:
        sys.path.remove(str(tool_dir))

    dedicated, dedicated_error = None, None
    try:
        if os.name == "nt":
            dedicated = DedicatedMemory()
        else:
            dedicated_error = "WDDM dedicated memory counters require Windows"
    except OSError as error:
        dedicated_error = str(error)

    sampled = []
    rows = {}
    interval = 0.05

    def observe(child, command):
        return ProcessSample(child, command, dedicated, interval, sampled)

    try:
        for phase, warm in (("fresh_first", False), ("warm", True)):
            for backend, device in (("cpu", "cpu"), ("cuda", args.device)):
                tag = f"{phase}-{backend}"
                row, output = run_window(args.camel, device, program, inputs,
                                         args.out / f"memory-{tag}", SHAPE, warm, observer=observe)
                row.pop("elapsed_ns")
                row.pop("startup_ns")
                row["max_error_vs_cold_cpu"] = compare(baseline, output)
                row["process_samples"] = sampled.pop()
                rows[tag] = row
    finally:
        if dedicated:
            dedicated.close()

    return {"interval_seconds": interval, "working_set": "Windows kernel peak_wset, sampled via psutil",
            "gpu": "WDDM GPU Process Memory dedicated usage, sampled per process tree",
            "gpu_error": dedicated_error, "trials": rows}


def write_json(path, report):
    path.write_bytes((json.dumps(report, indent=2) + "\n").encode("utf-8"))


def installation(camel):
    install = camel.parent.parent
    info = install / "build-info.json"
    build = json.loads(info.read_text(encoding="utf-8-sig"))
    tiles = install / "stdlib/tiles.cmo"
    runtime = [install / directory / name for directory in ("libs", "lib", "bin")
               for name in ("libcamel.dll", "libcamel.so", "libcamel.dylib")]
    artifacts = [file_fact(path) for path in (next((p for p in runtime if p.is_file()), None), tiles)
                 if path is not None and path.is_file()]
    return {"camel": file_fact(camel), "build_info": build, "build_stamp": file_fact(info),
            "runtime_libraries": artifacts}


def check_quiet_installation(install, args):
    build = install["build_info"]
    fingerprint = build.get("fingerprint", {}).get("hash", "")
    if (build.get("dirty") is not False or not build.get("config") or not fingerprint or
            build.get("revision") != args.source_commit or len(install["runtime_libraries"]) != 2):
        raise ValueError("quiet-window acquisition requires a clean, complete installation at source-commit")
    if args.expect_fingerprint and not fingerprint.startswith(args.expect_fingerprint):
        raise ValueError("installation source fingerprint differs from expect-fingerprint")


def write_quiet_reading(out, report, profiling, blockers):
    work = report["separate_profile_audit"]["device_work"]
    payload = SHAPE[0] * SHAPE[1] * np.dtype("<f4").itemsize
    blockers.extend(gpu_driver_blockers(report["machine_before"].get("gpus"), report["machine_after"].get("gpus")))
    for tag in ("fresh_first-cuda", "warm-cuda"):
        metrics = report["separate_memory_audit"]["trials"].get(tag, {}).get("process_samples", {})
        if not has_gpu_memory_sample(metrics):
            blockers.append(f"GPU memory samples missing for {tag} audit")
    for direction, expected in (("to_device_bytes", 2 * payload), ("to_host_bytes", payload)):
        if work.get(direction, 0) < expected:
            blockers.append(f"fresh CUDA audit has incomplete {direction}: need at least {expected} bytes")
    report["formal_blockers"] = blockers
    report["status"] = "ineligible" if blockers else "quiet_window_confirmed"
    rows = []
    for phase in ("cold", "warm"):
        for pair in report[f"{phase}_pairs"]:
            for backend in pair["order"]:
                row = pair[backend]
                pool = row.get("pool", {})
                rows.append({"window": phase, "pair": pair["index"], "backend": backend,
                             "discarded": pair["discarded"], "device": row["device"], "pid": row["pid"],
                             "steps": STEPS, "untimed_warmup_windows": row["warmup_windows"],
                             "startup_ns": row["startup_ns"], "elapsed_ns": row["elapsed_ns"],
                             "peak_cuda_pool_live_bytes": pool.get("peak_live_bytes"),
                             "peak_cuda_pool_reserved_bytes": pool.get("peak_reserved_bytes"),
                             "max_abs_error_vs_first_cpu": row["max_error_vs_first_cpu"],
                             "result_sha256": row["result"]["sha256"]})
    csv_path = out / "report.csv"
    with csv_path.open("x", newline="", encoding="utf-8") as stream:
        writer = csv.DictWriter(stream, fieldnames=list(rows[0]))
        writer.writeheader()
        writer.writerows(rows)
    result_path = out / "report.json"
    write_json(result_path, report)
    meta = {key: report[key] for key in ("status", "quiet_window_confirmed", "formal_blockers", "shape",
                                        "source_commit", "source_tree_sha",
                                        "steps", "clock", "startup_clock", "cold_definition", "warm_definition",
                                        "machine_before", "machine_after", "data", "source", "instrumented_source",
                                        "runtime_environment")}
    meta.update(rows=len(rows), command=sys.argv,
                sampler=file_fact(Path(__file__).resolve()),
                measured_installation={key: report[key] for key in ("camel", "build_info", "build_stamp",
                                                                   "runtime_libraries")},
                profile_installation=profiling, audited_cuda_work=work,
                minimum_logical_cuda_payload_bytes={"to_device": 2 * payload, "to_host": payload},
                result=file_fact(result_path), csv=file_fact(csv_path))
    write_json(out / "report.meta.json", meta)


def measure(args):
    measured = installation(args.camel)
    profiling, provenance = None, {}
    if args.quiet_window_confirmed:
        profiling = installation(args.profile_camel)
        for artifacts in (measured, profiling):
            check_quiet_installation(artifacts, args)
        source_paths = (HERE.parents[1] / "common", HERE.parents[1] / "e16gpu", HERE, args.source)
        provenance = {"source_commit": args.source_commit,
                      "source_tree_sha": frozen_source_tree(args.source_commit, *source_paths)}
    # Refuse pre-existing folders so a stale output or profile cannot pass a trial.
    args.out.mkdir(parents=True)
    program = args.out / "hotspot_window.cml"
    stage_source(args.source, program)
    inputs, data = stage_inputs(args.out, args.rodinia_inputs, args.input_provenance, SHAPE)
    report = {
        "status": "incomplete" if args.quiet_window_confirmed else "preliminary_not_quiet",
        "quiet_window_confirmed": args.quiet_window_confirmed, "shape": SHAPE, "steps": STEPS,
        "clock": "Camel time::timed, prepared host input through host observation of output",
        "startup_clock": "launcher wall clock through ready handshake after pass pipeline and host setup",
        "cold_definition": "first stencil execution in a fresh Camel process, after pass pipeline",
        "warm_definition": "one identical untimed window per process, then measured on original input",
        "pool_scope": "process lifetime, including any untimed warmup",
        "statistics": {"method": "paired percentile bootstrap", "draws": BOOTSTRAP_DRAWS, "seed": SEED},
        **provenance,
        **measured,
        "source": file_fact(args.source), "instrumented_source": file_fact(program),
        "runtime_environment": {name: os.environ.get(name) for name in
                                ("CUDA_VISIBLE_DEVICES", "CUDA_DEVICE_ORDER", "CUDA_CACHE_DISABLE",
                                 "CUDA_CACHE_PATH", "CUDA_MODULE_LOADING", "OMP_NUM_THREADS")},
        "data": data, "rodinia_source_url": RODINIA,
        "rodinia_original_cuda_executable": (file_fact(args.rodinia_cuda)
                                            if args.rodinia_cuda else "not supplied"),
        "machine_before": snapshot(), "pair_window_order": [], "cold_pairs": [], "warm_pairs": [],
    }
    first_cpu = None
    for index in range(1, args.pairs + 1):
        phases = [("cold", False), ("warm", True)]
        if index % 2 == 0:
            phases.reverse()
        report["pair_window_order"].append([phase for phase, _ in phases])
        for phase, warm in phases:
            arrangement = [("cpu", "cpu"), ("cuda", args.device)]
            if (index % 2 == 0) != warm:
                arrangement.reverse()
            pair = {"index": index, "discarded": index == 1, "order": [name for name, _ in arrangement]}
            for backend, device in arrangement:
                pair[backend], output = run_window(
                    args.camel, device, program, inputs, args.out / f"{phase}-{index:02d}-{backend}", SHAPE, warm)
                if first_cpu is None:
                    assert backend == "cpu"
                    first_cpu = output
                pair[backend]["max_error_vs_first_cpu"] = compare(first_cpu, output)
            report[f"{phase}_pairs"].append(pair)

    if not args.quiet_window_confirmed:
        report["machine_after"] = snapshot()
    for phase in ("cold", "warm"):
        retained = [pair for pair in report[f"{phase}_pairs"] if not pair["discarded"]]
        report[f"{phase}_summary"] = summary(retained)
        report[f"{phase}_summary"]["process_pool_high_water_max_bytes"] = {
            name: max(pair["cuda"]["pool"][name] for pair in retained)
            for name in ("peak_live_bytes", "peak_reserved_bytes")
        }
    write_json(args.out / "report.json", report)
    report["separate_memory_audit"] = memory_audit(args, program, inputs, first_cpu)
    if args.profile_camel:
        audit, output = run_window(args.profile_camel, args.device, program, inputs,
                                   args.out / "cuda-profile-audit", SHAPE, False, profile=True)
        audit.pop("elapsed_ns")
        audit.pop("startup_ns")
        audit["camel"] = file_fact(args.profile_camel)
        audit["max_error_vs_first_cpu"] = compare(first_cpu, output)
        report["separate_profile_audit"] = audit
    if args.quiet_window_confirmed:
        if installation(args.camel) != measured or installation(args.profile_camel) != profiling:
            raise ValueError("measured or profile installation changed during acquisition")
        report["machine_after"] = snapshot()
        blockers = []
        try:
            frozen_source_tree(args.source_commit, *source_paths)
        except ValueError as error:
            blockers.append(str(error))
        write_quiet_reading(args.out, report, profiling, blockers)
    else:
        write_json(args.out / "report.json", report)


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--camel", type=Path, required=True)
    parser.add_argument("--source", type=Path, default=HERE / "hotspot.cml")
    parser.add_argument("--out", type=Path, required=True)
    parser.add_argument("--device", default="0")
    parser.add_argument("--pairs", type=int, default=11, help="pairs per window before discarding its first pair")
    parser.add_argument("--profile-camel", type=Path, help="separate optional CUDA kernel/transfer audit")
    parser.add_argument("--quiet-window-confirmed", action="store_true",
                        help="record operator-confirmed quiet conditions and export CSV plus metadata")
    parser.add_argument("--source-commit", help="full revision of the clean measured and audit installations")
    parser.add_argument("--expect-fingerprint", help="expected build fingerprint or prefix")
    parser.add_argument("--rodinia-inputs", type=Path, nargs=2, metavar=("TEMP", "POWER"))
    parser.add_argument("--input-provenance", help="source and version of the provided Rodinia inputs")
    parser.add_argument("--rodinia-cuda", type=Path, help="record SHA-256 of a prebuilt Rodinia CUDA executable")
    args = parser.parse_args()
    if args.pairs < 3 or not args.device.isdecimal():
        parser.error("use at least three pairs and an explicit single CUDA ordinal")
    if args.quiet_window_confirmed and (not args.source_commit or not args.profile_camel or args.pairs < 11):
        parser.error("quiet-window acquisition requires --source-commit, --profile-camel and at least 11 pairs")
    if bool(args.rodinia_inputs) != bool(args.input_provenance):
        parser.error("--rodinia-inputs and --input-provenance are required together")
    for attr in ("camel", "source", "out", "profile_camel", "rodinia_cuda"):
        path = getattr(args, attr)
        if path is not None:
            setattr(args, attr, path.resolve())
    if args.rodinia_inputs:
        args.rodinia_inputs = [path.resolve() for path in args.rodinia_inputs]
    measure(args)


if __name__ == "__main__":
    main()
