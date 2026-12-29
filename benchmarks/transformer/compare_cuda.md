# Stateful Transformer SGD on CUDA

From the repository root, run the following with a Python environment containing NumPy
and CUDA-enabled PyTorch. The output directory must be new. Camel defaults to
`out/latest/bin/camel.exe`; use `--camel PATH` to select a specific installation.

```powershell
python benchmarks/transformer/compare_cuda.py --quiet-window-confirmed --out tmp/test/transformer-cuda
```

For a functional check, add `--smoke`. Add `--device cpu` to smoke-test the model,
parameter mapping and worker protocol on CPU. Smoke uses shape [1,3,8], four heads,
FFN width 12, one cold update, and two measured steady updates. Its raw readings are
for diagnostics.

The default uses the benchmark's [8,64,128] input, four heads and FFN width 512.
Both workers read identical float32 input and 16 parameter files drawn with the
benchmark's seed and initializer. The driver instruments a copy of `model.cml`
and marks attention, forward, loss and step for CUDA. PyTorch uses the benchmark
Block, tanh GELU, full float32 matmul, mean-square output loss and eager SGD at 0.01.
Every step consumes the preceding update. Each paired run checks every observed loss
and the final deltas of all 16 parameter arrays against the shared initialization.

The cold startup clock spans fresh process creation through the ready handshake after
host setup. The timer wraps the complete training loop once. It includes forward,
backward, SGD, observing each scalar loss, and materializing all 16 final parameter
arrays on the host. It excludes writing those arrays to disk. Both CUDA workers
synchronize immediately before the timing boundary and after materializing the final
parameters. They have no explicit per-step device fence. CPU smoke uses no CUDA fence.
Vendor logging and profiling run in separate processes from the formal trials.

Before formal timing, the driver audits one cold update and a separate steady window.
The cold worker starts with host parameters. The steady worker first executes three
untimed SGD updates on the same input. Each audit also runs a zero-step control with
the same warmup and explicit fences. The control emits its warmup losses and skips
the final parameter snapshot. Camel subtracts the control's `std::profile` counts
from the measured process. This cancels warmup work and both fixed fences, so the
driver adds one wait back to count the closing fence within the measured interval.
It checks for two explicit fence calls in each Camel process and uses the cold
control to verify that those calls account for exactly two waits and no transfers.
PyTorch reads the measured Kineto marker directly and checks its closing fence
in a nested marker. Its opening fence and profiler teardown are outside the window.
The report retains raw counters and compares complete-window H2D, D2H and CUDA host
waits. It requires observable parameter and loss readback, CUDA work in both legs,
and no additional Camel NVRTC compile in the steady window.

Each framework uses the selected CUDA ordinal. The driver checks real cuBLAS float32
attention and FFN weight-gradient calls. It identifies the timed `step` instance
through the post-compile GIR, starting at `main` and following the training timer's
closure and its loop function. For each reachable direct or indirect call it follows
the compiler's singleton target, checks its device block count against the same GIR,
and audits the callee in turn. The report distinguishes reachable pullbacks by graph
ID from other instances and checks the rest of the timed step's call tree. Earlier
placement and residency messages are retained as context; the final GIR and measured
traffic establish eligibility.

Unresolved or recursive calls, residual host computation in the reachable step,
missing CUDA evidence, or unequal measured traffic or waits produce an ineligible
report before formal trials. A profiling-enabled Camel
installation and a functioning PyTorch CUDA profiler are needed for the audit.
The quiet-window flag records the operator's explicit confirmation of exclusive
use of an otherwise idle device. Without confirmation the formal run stops after the audit.

Eligible formal runs alternate the order of the two workers for 11 pairs and discard
the first pair. Each pair uses fresh processes for the cold and steady windows.
The cold timer covers the first update. The warmed window executes 32 measured
updates by default and must reach 10 ms on both legs. The report retains the raw
whole-window durations and summarizes cold startup, first execution and average
cost per steady update, with median/min/p95 and paired bootstrap 95% intervals
across the ten retained trials. Increase `--steps` if the steady window is too short.
`time::timed` answers seconds as a float, and the worker handshake speaks the same unit:
`TX_READY` (setup) and `TX_TRAIN_S` (whole window) carry seconds. The driver's `setup_s`
and `train_s` fields hold those seconds, and the report converts them to the milliseconds
its fields are named for (`startup_ms`, `window_ms`, `ms_per_step`).
Run formal trials on an otherwise idle GPU.
