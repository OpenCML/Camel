"""Compare one SGD update of the benchmark Transformer on CPU and CUDA."""
import argparse
from dataclasses import replace
import os
from pathlib import Path
import re
import subprocess
import sys
import tempfile

import numpy as np

ROOT = Path(__file__).resolve().parents[4]
BENCH = ROOT / "benchmarks"
MODEL = BENCH / "transformer" / "model.cml"
sys.path.insert(0, str(BENCH))
from common.models import D_FF, D_MODEL, TRANSFORMER
from common.weights import _draw


def inputs(work):
    # Preserve the benchmark's named parameter tree, ordering, initialization and seed.
    # Four heads of two features and three tokens keep all matmul axes distinguishable.
    dims = {D_MODEL: 8, D_FF: 12}
    rng = np.random.default_rng(TRANSFORMER.seed)
    weights = work / "weights"
    weights.mkdir()
    for spec in TRANSFORMER.weights:
        small = replace(spec, shape=tuple(dims[n] for n in spec.shape),
                        fan_in=dims[spec.fan_in] if spec.fan_in else 0)
        np.save(weights / spec.name, _draw(rng, small))
    np.save(work / "input.npy", rng.standard_normal((1, 3, 8)).astype(np.float32))


def annotated_model(work):
    source = "import tiles\n\n" + MODEL.read_text(encoding="utf8")
    for declaration in (
        "with <m: Block>\nfunc attention(x: f32[...]) => f32[...] {",
        "with <m: Block>\nfunc forward(x: f32[...]) => f32[...] {",
        "with <m: Block>\nfunc loss(x: f32[...]) => float {",
        "func step(m: Block, x: f32[...]) => (float, Block) {",
    ):
        if source.count("\n" + declaration + "\n") != 1:
            raise ValueError(f"expected one benchmark declaration: {declaration}")
        source = source.replace("\n" + declaration + "\n", "\n#on(tiles::gpu(0))\n" + declaration + "\n")
    path = work / "transformer_gpu.cml"
    path.write_text(source, encoding="utf8")
    return path


def train(camel, work, model, device):
    saved = work / ("host" if device == "cpu" else "cuda")
    saved.mkdir()
    home = camel.parent.parent
    env = dict(os.environ, CAMEL_HOME=str(home), CAMEL_PACKAGES=str(BENCH / "common"),
               CAMEL_BENCH_WORKLOAD="train", CAMEL_BENCH_TRAIN_PROTOCOL="stateful",
               CAMEL_BENCH_GRADS="", CAMEL_BENCH_EXPORT="", CAMEL_BENCH_THREADS="1",
               CAMEL_BENCH_INPUT=str(work / "input.npy"), CAMEL_BENCH_WEIGHTS=str(work / "weights"),
               CAMEL_BENCH_PARAMS=str(saved), CAMEL_BENCH_WARMUP="1", CAMEL_BENCH_REPS="0")
    env["PATH"] = os.pathsep.join([str(home / "bin"), str(home / "libs"), env.get("PATH", "")])
    passes = ["std::macro"]
    if device != "cpu":
        passes.extend(["tiles::census", "tiles::compile"])
        env.update(CUBLAS_LOGINFO_DBG="1", CUBLAS_LOGDEST_DBG=str(work / "vendor.log"))
    # The model imports the benchmark driver from benchmarks/common, so a run with no cache root
    # writes its module cache beside that source in the checkout. The plan runner names the case's
    # scratch directory in CAMEL_TEST_TMPDIR; it is the cache root here when it is set.
    cache_root = os.environ.get("CAMEL_TEST_TMPDIR")
    cache = ["--cache-dir", cache_root] if cache_root else []
    cmd = [camel, "--devices", device, *cache, model, *passes, "std::fvm"]
    # The child runs in the case's scratch directory: every input above is an absolute path, and at
    # exit, when the tiles registry destroys its cuBLAS handles, cuBLAS's debug logger opens the log
    # once more under a garbled six-byte name (the low bytes of a pointer) instead of the log path
    # set above. That name has no directory, so the file lands in the child's working directory; in
    # the checkout root it is a stray file, beside the case's own outputs it is just one more thing
    # the temporary directory takes back.
    run = subprocess.run(cmd, env=env, cwd=work, capture_output=True, encoding="utf8", timeout=90)
    (work / (saved.name + ".log")).write_text(run.stdout + run.stderr, encoding="utf8")
    if run.returncode:
        raise RuntimeError(run.stderr + run.stdout)
    if device != "cpu":
        report = run.stdout + "\n" + run.stderr
        summary = re.findall(r"^TILES_CENSUS ops=\d+ device=\d+ gap=(\d+) static=\d+$", report, re.M)
        device_ops = set(re.findall(r"^TILES_CENSUS_DEVICE (\S+)$", report, re.M))
        expected = {"nn:sgd", "tensor:permute_inverse", "tensor:matmul_grad_lhs",
                    "tensor:matmul_grad_rhs", "tensor:gelu_grad", "tensor:softmax_grad",
                    "tensor:layer_norm_grad"}
        if summary != ["0"] or not expected <= device_ops:
            raise ValueError(f"incomplete Transformer census: gaps={summary}, missing={sorted(expected - device_ops)}")
    before = re.findall(r"^CAMEL_BENCH warm_ms=\S+ loss=(\S+) step=0 ", run.stdout, re.M)
    after = re.findall(r"^CAMEL_BENCH final_params_loss=(\S+)$", run.stdout, re.M)
    if len(before) != 1 or len(after) != 1:
        raise ValueError("expected one SGD update and its final loss:\n" + run.stdout)
    return np.asarray([float(before[0]), float(after[0])]), saved


def check_calls(path):
    # Column-major vendor (m,n,k). In the forward FFN, n is always S=3. The two
    # weight gradients contract over S, making k=3 and (m,n) the two feature axes.
    records = re.split(r"(?im)^I! cuBLAS", path.read_text(encoding="utf8", errors="replace"))
    calls = []
    for record in records:
        match = re.match(r"[^\n]*\bfunction\b[^\n]*\b(cublasGemm(?:StridedBatched)?Ex)\b[^\n]*called", record, re.I)
        if not match:
            continue
        axes = ("m", "n", "k", "batchCount") if "StridedBatched" in match[1] else ("m", "n", "k")
        dims = tuple(int(re.search(rf"(?im)^i!\s+{axis}:[^\n]*?val=(\d+)", record)[1])
                     for axis in axes)
        for operand in ("Atype", "Btype", "Ctype"):
            assert re.search(rf"(?im)^i!\s+{operand}:[^\n]*?val=CUDA_R_32F", record), record
        calls.append((match[1], dims))
    assert ("cublasGemmEx", (8, 12, 3)) in calls, calls
    assert ("cublasGemmEx", (12, 8, 3)) in calls, calls
    assert ("cublasGemmStridedBatchedEx", (3, 3, 2, 4)) in calls, calls
    assert ("cublasGemmStridedBatchedEx", (2, 3, 3, 4)) in calls, calls
    print(f"cuBLAS executed attention batches and both FFN weight gradients ({len(calls)} calls)")


def verify(camel, work):
    inputs(work)
    cpu_loss, host = train(camel, work, MODEL, "cpu")
    gpu_loss, cuda = train(camel, work, annotated_model(work), "0")
    assert np.isfinite(cpu_loss).all() and np.isfinite(gpu_loss).all()
    np.testing.assert_allclose(gpu_loss, cpu_loss, rtol=1e-5, atol=1e-6)
    names = {s.name + ".npy" for s in TRANSFORMER.weights}
    assert len(names) == 16
    assert {p.name for p in host.iterdir()} == {p.name for p in cuda.iterdir()} == names
    largest_delta = 0.
    for name in sorted(names):
        start, cpu, gpu = (np.load(p / name, allow_pickle=False) for p in (work / "weights", host, cuda))
        assert start.shape == cpu.shape == gpu.shape and start.dtype == cpu.dtype == gpu.dtype == np.float32, name
        assert np.isfinite(cpu).all() and np.isfinite(gpu).all(), name
        reference = cpu.astype(np.float64) - start
        np.testing.assert_allclose(gpu.astype(np.float64) - start, reference,
                                   rtol=2e-4, atol=2e-7, err_msg=name)
        largest_delta = max(largest_delta, np.abs(reference).max())
    assert largest_delta > 1e-4, "the update must change the parameters"
    check_calls(work / "vendor.log")
    print("benchmark model + four #on(tiles::gpu(0)) annotations: both losses and all 16 parameter updates agree")


if __name__ == "__main__":
    cli = argparse.ArgumentParser(description=__doc__)
    cli.add_argument("--camel", type=Path, required=True)
    cli.add_argument("--out", type=Path, help="keep generated inputs, outputs and vendor evidence in a new directory")
    args = cli.parse_args()
    if args.out:
        args.out.mkdir()
        verify(args.camel.resolve(), args.out.resolve())
    else:
        with tempfile.TemporaryDirectory(dir=os.getenv("CAMEL_TEST_TMPDIR")) as work:
            verify(args.camel.resolve(), Path(work))
