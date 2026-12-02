# Stateful Transformer SGD on CUDA

From the repository root, run the following with a Python environment containing NumPy
and CUDA-enabled PyTorch. The output directory must be new. Camel defaults to
`out/latest/bin/camel.exe`; use `--camel PATH` to select a specific installation.

```powershell
python benchmarks/transformer/compare_cuda.py --quiet-window-confirmed --out tmp/test/transformer-cuda
```

For a functional check, add `--smoke`. Add `--device cpu` to smoke-test the model,
parameter mapping and worker protocol on CPU. Smoke uses shape [1,3,8], four heads,
FFN width 12, and two consecutive updates. Its raw readings are for diagnostics.

The default uses the benchmark's [8,64,128] input, four heads and FFN width 512.
Both workers read identical float32 input and 16 parameter files drawn with the
benchmark's seed and initializer. The driver instruments a copy of `model.cml`
and marks attention, forward, loss and step for CUDA. PyTorch uses the benchmark
Block, tanh GELU, full float32 matmul, mean-square output loss and eager SGD at 0.01.
Every step consumes the preceding update. Each paired run checks every step loss,
a scalar witness of the 16 updated leaves, and all final parameter deltas against
the shared initialization.

The startup clock spans fresh process creation through the ready handshake after
setup. A step includes forward, backward, SGD, a host-observable loss and a witness
depending on the first element of every updated leaf, inside Camel's `time::timed`
closure. PyTorch also synchronizes its CUDA device before stopping the step timer.
Parameter saves and vendor/profiler audits are outside the reported timings.

Before any formal timing, the driver audits zero, one and two Camel steps with
`std::profile`, and one and two PyTorch steps with the CUDA profiler. Each framework
uses the selected CUDA ordinal. The driver records Camel residency/placement and
checks real cuBLAS float32 attention and FFN weight-gradient calls. The first and
second steps' H2D and D2H bytes are compared separately using process differences
on Camel and training-only Kineto events on PyTorch. Each step's Camel stream sync
count is compared with CUDA runtime/driver host waits within the marked PyTorch step.
This includes waits for scalar reads and the explicit device sync, and excludes
profiler teardown. The post-compile GIR lists every pullback instance by graph ID.
For each direct or indirect call the audit follows the compiler's singleton target,
checks its device block count against the same GIR, and audits the callee in turn.
The report distinguishes instances reachable from the timed model's `step` entry
from instances built for other drivers. It checks the rest of that entry's call tree
separately so a device-backed pullback cannot hide host work elsewhere in the step.
Recursive or unresolved calls, ambiguous evidence, and residual host computations
prevent pullback certification. Unverified pullbacks,
unequal sync counts, a scope fallback, a required
device-to-host call, missing CUDA evidence, or unequal device traffic write an
ineligible report and exits before the formal trials. A profiling-enabled Camel
installation and a functioning PyTorch CUDA profiler are needed for the audit.
The quiet-window flag records the operator's explicit confirmation of exclusive
use of an otherwise idle device. Without confirmation the formal run stops after the audit.

Eligible formal runs alternate the two fresh workers for 11 pairs and discard the
first pair. Each worker executes 32 steps by default. The first step is recorded
separately, followed by three warmups. Consecutive remaining steps are grouped in
common windows of at least 10 ms on both sides. The report retains the raw data,
per-trial median window cost, median/min/p95 across retained pairs, and bootstrap
95% intervals for the medians and their paired ratio. The report also records
each pair's fastest complete window and bootstraps the minimum across the ten
retained trials for each metric, with 2,000 resamples. Increase `--steps` if a
paired trial has no complete window. Run formal trials on an otherwise idle GPU.
