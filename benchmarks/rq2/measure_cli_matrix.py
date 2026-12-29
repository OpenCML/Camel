#!/usr/bin/env python3
# Copyright (c) the OpenCML Organization
# SPDX-License-Identifier: MIT

"""Capture the CPU, Native CUDA and Lang CUDA MNIST legs and a CUDA HotSpot control."""

import argparse
import csv
import json
import math
import os
from pathlib import Path
import re
import shutil
import subprocess
import tempfile
import time

import numpy as np
import psutil

from hotspot import measure as hotspot
from hotspot.reference import simulate
from mnist import make_data


HERE = Path(__file__).resolve().parent
REPO = HERE.parents[1]
MNIST = HERE / "mnist"
PARAMETERS = ("w1", "b1", "w2", "b2")
WORKLOADS = ("mnist-cpu", "mnist-native", "mnist-lang", "hotspot-gpu")
GPU_PASSES = ("jit::compile", "tiles::compile")
COUNT_FIELDS = ("kernels", "kernel_ns", "syncs", "transfers", "to_device_bytes",
                "to_host_bytes", "compiles", "compile_ns")
MNIST_TOLERANCE = 1e-6


def read_json(path):
    return json.loads(path.read_text(encoding="utf-8-sig"))


def git(*args):
    return subprocess.check_output(["git", *args], cwd=REPO, text=True).strip()


def installation(camel):
    install = hotspot.installation(camel)
    root = camel.parent.parent
    stdlib = root / "stdlib"
    modules = {file.name: hotspot.file_fact(file) for file in sorted(stdlib.glob("*.cmo"))}
    for name in ("tensor.cmo", "tiles.cmo", "autodiff.cmo", "jit.cmo"):
        if name not in modules:
            raise ValueError(f"missing module {name} in {stdlib}")
    binaries = [Path(item["path"]) for item in install["runtime_libraries"]]
    runtime = next((file for file in binaries if file.name.startswith("libcamel.")), None)
    if runtime is None:
        raise ValueError(f"missing libcamel in {root}")
    install["runtime_libraries"] = [hotspot.file_fact(runtime)]
    install["modules"] = modules
    install["library_sources"] = [hotspot.file_fact(path) for path in sorted(stdlib.rglob("*.cml"))]
    return install


def replace_once(text, old, new):
    if text.count(old) != 1:
        raise ValueError(f"expected one GPU training source anchor {old!r}")
    return text.replace(old, new, 1)


def stage_sources(scratch, out):
    native = (MNIST / "train_gpu.cml").read_text(encoding="utf-8")
    native = replace_once(native, "func step(m: Net,", "#on(tiles::gpu(0))\n"
                          "func placed_update(m: Net, g: Net, lr: float) => Net { return sgd(m, g, lr) }\n\n"
                          "func step(m: Net,")
    native = replace_once(native, "return (vg.0, sgd(m, vg.1, lr))",
                          "return (vg.0, placed_update(m, vg.1, lr))")
    lang = replace_once(native, "import { with_grad } from autodiff", "import { with_grad } from vjp")
    for workload, source in {"mnist-cpu": (MNIST / "train.cml").read_bytes(),
                             "mnist-native": native.encode("utf-8"),
                             "mnist-lang": lang.encode("utf-8")}.items():
        (scratch / f"{workload}.cml").write_bytes(source)
    stencil = scratch / "hotspot-gpu.cml"
    hotspot.stage_source(HERE / "hotspot/hotspot.cml", stencil)
    stencil.write_bytes(stencil.read_text(encoding="utf-8").encode("utf-8"))
    archive = out / "source"
    archive.mkdir()
    source_facts = {}
    for workload in WORKLOADS:
        source = archive / f"{workload}.cml.txt"
        shutil.copyfile(scratch / f"{workload}.cml", source)
        source_facts[workload] = {**hotspot.file_fact(source), "path": source.relative_to(out).as_posix()}
    return source_facts


def read_array(path, expected):
    values = np.load(path, allow_pickle=False)
    if values.dtype != np.dtype("<f4") or values.shape != expected or not np.isfinite(values).all():
        raise ValueError(f"expected finite float32 {expected} in {path}")
    return values


def array_fact(path, values):
    return {**hotspot.file_fact(path), "shape": list(values.shape), "dtype": values.dtype.str}


def checked_modules(pid, maps, known):
    try:
        paths = {Path(region.path) for region in psutil.Process(pid).memory_maps()}
    except (psutil.Error, NotImplementedError) as error:
        return str(error)
    for path in paths:
        name = path.name.lower()
        if name not in known and path.suffix.lower() != ".cmo":
            continue
        if path.is_file():
            maps[str(path)] = known[name] if name in known and path.samefile(known[name]["path"]) else (
                hotspot.file_fact(path))
    return None


def run(command, env, work, raw, timeout, known, required, stdin=None):
    raw.mkdir()
    stdout = raw / "stdout.txt"
    stderr = raw / "stderr.txt"
    record = {"command": command, "cwd": str(work),
              "environment": {key: value for key, value in env.items() if key.startswith("CAMEL_")},
              "host_before": hotspot.snapshot(), "required_loaded_files": sorted(required)}
    loaded = {}
    observed_error = None
    start = time.perf_counter()
    with stdout.open("wb") as out, stderr.open("wb") as err:
        with subprocess.Popen(command, cwd=work, env=env, stdin=stdin or subprocess.DEVNULL,
                              stdout=out, stderr=err) as child:
            record["pid"] = child.pid
            deadline = start + timeout
            try:
                while child.poll() is None and time.perf_counter() < deadline:
                    observed_error = checked_modules(child.pid, loaded, known) or observed_error
                    if required <= {Path(path).name.lower() for path in loaded}:
                        break
                    try:
                        child.wait(timeout=0.025)
                    except subprocess.TimeoutExpired:
                        continue
                child.wait(timeout=max(0, deadline - time.perf_counter()))
            except subprocess.TimeoutExpired:
                record["timed_out"] = True
                child.kill()
                child.wait()
            record["exit_code"] = child.returncode
    record["wall_ms"] = (time.perf_counter() - start) * 1000
    record["host_after"] = hotspot.snapshot()
    record["loaded_files"] = loaded
    record["module_sampling_error"] = observed_error
    names = {Path(path).name.lower() for path in loaded}
    record["missing_module_observations"] = sorted(required - names)
    record["foreign_module_observations"] = [path for path, fact in loaded.items()
                                             if known.get(Path(path).name.lower()) != fact]
    hotspot.write_json(raw / "run.json", record)
    if record["exit_code"] != 0 or record.get("timed_out") or record["foreign_module_observations"]:
        raise RuntimeError(f"failed CLI or installation audit in {raw}")
    return record


def load_profile(path, device):
    profile = read_json(path)
    counts = profile["device_work"]
    if (profile["backend"] != "std::fvm" or profile["device"] != device or
            any(counts[name] < 0 for name in COUNT_FIELDS) or
            (counts["kernels"] > 0) != device.startswith("cuda:")):
        raise ValueError(f"unexpected device or backend in {path}")
    return counts


def one_match(pattern, stdout):
    matches = re.findall(pattern, stdout, re.MULTILINE)
    if len(matches) != 1:
        raise ValueError(f"expected one line matching {pattern!r}, found {len(matches)}")
    return matches[0]


def parameters(folder):
    shapes = ((make_data.D, make_data.H), (make_data.H,), (make_data.H, make_data.K), (make_data.K,))
    return {name: read_array(folder / f"{name}.npy", shape) for name, shape in zip(PARAMETERS, shapes)}


def mnist_metrics(stdout, args):
    steps, batch, lr, first, last = one_match(
        r"^CAMEL_RQ2 train steps=(\d+) batch=(\d+) lr=(\S+) loss_first=(\S+) loss_last=(\S+)$", stdout)
    timing = float(one_match(r"^CAMEL_RQ2 train ms=(\S+)$", stdout))
    lr, first, last = map(float, (lr, first, last))
    if ((int(steps), int(batch), lr) != (args.steps, args.batch, 0.05) or
            not all(math.isfinite(value) for value in (first, last, timing)) or timing <= 0):
        raise ValueError("invalid MNIST configuration, loss, or timing")
    return {"workload_ms": timing, "loss_first": first, "loss_last": last}


def compare(left, right):
    return {"max_abs": float(np.abs(left - right).max()),
            "bitwise_equal": bool(np.array_equal(left.view(np.uint32), right.view(np.uint32)))}


def capture(args, scratch):
    raw = args.out / "raw"
    raw.mkdir()
    install = installation(args.camel)
    build = install.pop("build_info")
    if args.expect_revision and build["revision"] != args.expect_revision:
        raise ValueError(f"expected {args.expect_revision}, found build {build['revision']}")
    shutil.copyfile(install["build_stamp"]["path"], args.out / "build-info.json")
    binary = install["camel"]
    runtime, = install["runtime_libraries"]
    known = {Path(fact["path"]).name.lower(): fact for fact in (binary, runtime, *install["modules"].values())}
    base_modules = {Path(binary["path"]).name.lower(), Path(runtime["path"]).name.lower(), "tensor.cmo"}
    env = {key: value for key, value in hotspot.environment(args.camel).items() if not key.startswith("CAMEL_")}
    env["CAMEL_HOME"] = str(args.camel.parent.parent)
    env["CAMEL_STD_LIB"] = str(args.camel.parent.parent / "stdlib")
    # Keep the CLI's directory search local to this acquisition.
    (scratch / ".opencmlrc").write_bytes(b"{}\n")
    sources = stage_sources(scratch, args.out)
    tracked_sources = [Path(__file__), MNIST / "train.cml", MNIST / "train_gpu.cml", MNIST / "make_data.py",
                       HERE / "hotspot/hotspot.cml", HERE / "hotspot/window.cml", HERE / "hotspot/measure.py",
                       HERE / "hotspot/reference.py"]
    source_paths = [path.relative_to(REPO).as_posix() for path in tracked_sources]
    has_checkout = (REPO / ".git").exists()
    manifest = {"schema": 1, "checkout_revision": git("rev-parse", "HEAD") if has_checkout else None,
                "checkout_tree": git("rev-parse", "HEAD^{tree}") if has_checkout else None,
                "benchmark_source_status": git("status", "--porcelain", "--", *source_paths) if has_checkout else None,
                "benchmark_sources": [hotspot.file_fact(path) for path in tracked_sources],
                "build_revision": build["revision"], "build_config": build["config"],
                "build_dirty": build["dirty"], "build_fingerprint": build.get("fingerprint", {}).get("hash"),
                "installation": install, "executed_sources": sources, "numpy": np.__version__,
                "runtime_environment": {key: env.get(key) for key in (
                    "CUDA_VISIBLE_DEVICES", "CUDA_DEVICE_ORDER", "CUDA_CACHE_DISABLE", "CUDA_CACHE_PATH",
                    "CUDA_MODULE_LOADING", "OMP_NUM_THREADS", "OPENBLAS_NUM_THREADS", "MKL_NUM_THREADS")},
                "mnist": {"steps": args.steps, "batch": args.batch, "lr": 0.05},
                "hotspot": {"shape": hotspot.SHAPE, "steps": hotspot.STEPS, "warmup": False},
                "device": f"cuda:{args.device}", "host_before": hotspot.snapshot()}
    manifest_file = args.out / "manifest.json"
    hotspot.write_json(manifest_file, manifest)
    if has_checkout:
        print(f"checkout {manifest['checkout_revision']} tree {manifest['checkout_tree']}", flush=True)
    else:
        print("source archive: file hashes recorded in manifest.json", flush=True)
    print(f"build {build['revision']} {build['config']} dirty={build['dirty']}", flush=True)
    for fact in (binary, runtime, *(install["modules"][name] for name in ("tensor.cmo", "tiles.cmo"))):
        print(f"{fact['sha256']} {fact['path']}", flush=True)

    data = args.mnist_data or make_data.generate(out=scratch / "mnist-data")
    shape = make_data.TRAIN, make_data.D
    prep = scratch / "prep"
    prep.mkdir()
    standardized = prep / "x_std_train.npy"
    mnist_env = dict(env, CAMEL_RQ2_DATA=str(data), CAMEL_RQ2_STEPS=str(args.steps),
                     CAMEL_RQ2_BATCH=str(args.batch), CAMEL_RQ2_LR="0.05")
    if args.mnist_standardized:
        shutil.copyfile(args.mnist_standardized, standardized)
    else:
        command = [str(args.camel), "--devices", "cpu", str(scratch / "mnist-cpu.cml"), "std::macro", "std::fvm"]
        run(command, dict(mnist_env, CAMEL_RQ2_STAGE="scalar", CAMEL_RQ2_OUT=str(prep)),
            scratch, raw / "mnist-prep", args.timeout, known, base_modules)
    inputs = parameters(data)
    inputs["y_train"] = read_array(data / "y_train.npy", (shape[0],))
    mnist_input_facts = {name: array_fact(data / f"{name}.npy", array) for name, array in inputs.items()}
    mnist_input_facts["x_std_train"] = array_fact(standardized, read_array(standardized, shape))
    manifest["mnist"]["inputs"] = mnist_input_facts
    manifest["mnist"]["data_manifest"] = read_json(data / "manifest.json") if (data / "manifest.json").is_file() else None
    manifest["mnist"]["standardized_source"] = str(args.mnist_standardized) if args.mnist_standardized else "mnist-prep"
    hs_inputs, manifest["hotspot"]["inputs"] = hotspot.stage_inputs(scratch, None, None, hotspot.SHAPE)
    hotspot.write_json(manifest_file, manifest)
    hs_arrays = [np.load(path, allow_pickle=False).ravel() for path in hs_inputs]
    hs_reference = np.asarray(simulate(*hs_arrays, *hotspot.SHAPE, hotspot.STEPS), dtype="<f4").reshape(hotspot.SHAPE)
    handshake = scratch / "hotspot-stdin.txt"
    handshake.write_bytes(b"\n")
    rows, outputs, losses = [], {}, {}
    for kind, modes in (("profile", WORKLOADS), ("wall", reversed(WORKLOADS))):
        for workload in modes:
            work = scratch / f"{workload}-{kind}"
            work.mkdir()
            folder = raw / work.name
            profile_path = folder / "profile.json"
            cpu, stencil = workload == "mnist-cpu", workload == "hotspot-gpu"
            device = "cpu" if cpu else args.device
            command = [str(args.camel), "--devices", device]
            child_env = env.copy()
            if stencil:
                for key, value in {"temperature": hs_inputs[0], "power": hs_inputs[1], "output": work / "result.npy",
                                   "steps": hotspot.STEPS, "warmup": "false", "cuda": "true"}.items():
                    command.extend(("--arg", f"{key}={value}"))
            else:
                (work / "params").mkdir()
                os.link(standardized, work / standardized.name)
                child_env.update(mnist_env, CAMEL_RQ2_STAGE="train", CAMEL_RQ2_OUT=str(work))
            command.append(str(scratch / f"{workload}.cml"))
            if not stencil:
                command.append("std::macro")
            if not cpu:
                command.extend(GPU_PASSES)
            if kind == "profile":
                child_env["CAMEL_PROFILE"] = "1"
                command.extend(("std::profile", f"json={profile_path}"))
            command.append("std::fvm")
            required = base_modules if cpu else base_modules | {"tiles.cmo", "jit.cmo"}
            with handshake.open("rb") as stream:
                record = run(command, child_env, work, folder, args.timeout, known, required,
                             stdin=stream if stencil else None)
            stdout = (folder / "stdout.txt").read_text(encoding="utf-8", errors="replace")
            row = {"workload": workload, "kind": kind, "wall_ms": record["wall_ms"], "raw": str(folder.relative_to(args.out)),
                   "device": "cpu" if cpu else f"cuda:{device}",
                   "cpu_load_before": record["host_before"].get("cpu_load_percent"),
                   "cpu_load_after": record["host_after"].get("cpu_load_percent"),
                   "missing_module_observations": record["missing_module_observations"]}
            if kind == "profile":
                row.update(load_profile(profile_path, row["device"]))
            if stencil:
                markers = hotspot.markers(stdout)
                if "HOTSPOT_READY" not in markers or "HOTSPOT_WARM" in markers or int(markers["HOTSPOT_NS"]) <= 0:
                    raise ValueError(f"unexpected cold HotSpot markers in {folder}")
                grid_file = work / "result.npy"
                output = read_array(grid_file, hotspot.SHAPE)
                row.update(workload_ms=int(markers["HOTSPOT_NS"]) / 1e6, pool=json.loads(markers["HOTSPOT_POOL"]),
                           result=array_fact(grid_file, output), reference=compare(output, hs_reference))
                row["reference"]["within_tolerance"] = bool(np.all(
                    np.abs(output - hs_reference) <= np.maximum(2e-5, 4 * np.abs(np.spacing(hs_reference)))))
            else:
                params = work / "params"
                output = parameters(params)
                row.update(mnist_metrics(stdout, args))
                losses[workload, kind] = (row["loss_first"], row["loss_last"])
                row["result"] = {name: array_fact(params / f"{name}.npy", array) for name, array in output.items()}
            rows.append(row)
            outputs[workload, kind] = output
            hotspot.write_json(folder / "result.json", row)
            print(f"{workload} {kind}: {row['workload_ms']:.4f} ms "
                  f"{row.get('kernels', '-')} kernels, {row.get('transfers', '-')} transfers", flush=True)

    passed = True
    for row in rows:
        workload, kind = row["workload"], row["kind"]
        output = outputs[workload, kind]
        profile = outputs[workload, "profile"]
        if workload == "hotspot-gpu":
            row["same_mode_vs_profile"] = compare(output, profile)
            consistent = row["reference"]["within_tolerance"] and row["same_mode_vs_profile"]["bitwise_equal"]
        else:
            cpu = outputs["mnist-cpu", kind]
            row["vs_cpu"] = {name: compare(output[name], cpu[name]) for name in PARAMETERS}
            row["same_mode_vs_profile"] = {name: compare(output[name], profile[name]) for name in PARAMETERS}
            row["loss_max_abs_vs_cpu"] = max(abs(value - baseline) for value, baseline in
                                             zip(losses[workload, kind], losses["mnist-cpu", kind]))
            consistent = (all(item["max_abs"] < MNIST_TOLERANCE for item in row["vs_cpu"].values()) and
                          all(item["bitwise_equal"] for item in row["same_mode_vs_profile"].values()) and
                          row["loss_max_abs_vs_cpu"] < MNIST_TOLERANCE and
                          losses[workload, kind] == losses[workload, "profile"])
        row["consistent"] = consistent
        passed &= consistent and not row["missing_module_observations"]
        hotspot.write_json(args.out / row["raw"] / "result.json", row)
    fields = ("workload", "kind", "device", "workload_ms", "wall_ms", "loss_first", "loss_last",
              *COUNT_FIELDS, "cpu_load_before", "cpu_load_after", "raw")
    with (args.out / "results.csv").open("w", encoding="utf-8", newline="") as stream:
        writer = csv.DictWriter(stream, fieldnames=fields, extrasaction="ignore")
        writer.writeheader()
        writer.writerows(rows)
    final = installation(args.camel)
    unchanged = final.pop("build_info") == build and final == install
    manifest.update(host_after=hotspot.snapshot(), installation_unchanged=unchanged, validated=passed and unchanged)
    hotspot.write_json(manifest_file, manifest)
    if not manifest["validated"]:
        raise RuntimeError(f"installation, loaded module, or output comparison failed. See {args.out}")


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--camel", required=True, type=Path, help="Camel executable from the profile installation")
    parser.add_argument("--out", required=True, type=Path, help="new directory for raw evidence and timing results")
    parser.add_argument("--device", default="0", help="Camel CUDA ordinal (default 0)")
    parser.add_argument("--steps", default=200, type=int, help="MNIST training steps")
    parser.add_argument("--batch", default=128, type=int, help="MNIST batch size")
    parser.add_argument("--timeout", default=180.0, type=float, help="maximum seconds per Camel process")
    parser.add_argument("--expect-revision", help="full Git revision expected in the installation stamp")
    parser.add_argument("--mnist-data", type=Path, help="reuse the RQ2 dataset and starting parameters")
    parser.add_argument("--mnist-standardized", type=Path, help="reuse x_std_train.npy from the dataset's scalar stage")
    args = parser.parse_args()
    if not re.fullmatch(r"\d{1,5}", args.device) or int(args.device) > 65535:
        parser.error("--device requires a CUDA ordinal from 0 through 65535")
    args.device = str(int(args.device))
    if min(args.steps, args.batch, args.timeout) <= 0 or not math.isfinite(args.timeout):
        parser.error("--steps, --batch and --timeout must be positive and finite")
    if bool(args.mnist_data) != bool(args.mnist_standardized):
        parser.error("--mnist-data and --mnist-standardized must be provided together")
    for name in ("camel", "out", "mnist_data", "mnist_standardized"):
        if value := getattr(args, name):
            setattr(args, name, value.resolve())
    args.out.mkdir(parents=True)
    with tempfile.TemporaryDirectory(prefix="camel-cli-matrix-") as scratch:
        capture(args, Path(scratch).resolve())


if __name__ == "__main__":
    main()
