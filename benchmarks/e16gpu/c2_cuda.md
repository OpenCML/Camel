# C2 on Camel Tiles and PyTorch CUDA

Use `c2_cuda.py` on the workstation with a Release Camel executable and a CUDA build of PyTorch. Each invocation measures one phase and one Camel form. The driver reads the model and numerical training step from the C2 showcase, imports the showcase PyTorch model, and verifies the input and initial-weight hashes against the data manifest. Both use f32 parameters and images, i64 class labels, Adam, identical minibatches and learning rate. TF32 is disabled. The dataset remains on the host on both sides. PyTorch keeps its model and optimizer on CUDA between steps.

Prepare the data once, using the same directory for every comparison. For example, these commands create deterministic synthetic smoke inputs with shell-independent paths.

```powershell
python showcase/c2-mlp-mnist/make_data.py --out tmp/test/c2-smoke --source synthetic --train 16 --val 8 --epochs 1
python benchmarks/e16gpu/c2_cuda.py --data tmp/test/c2-smoke --batch 2 --smoke --out tmp/test/c2-smoke-pipeline.json
```

Pass `--torch-python PATH` if PyTorch lives in another environment. For a performance run, use the chosen C2 MNIST manifest with enough epoch permutations, drop `--smoke`, and specify a fresh output path. The driver reads the selected `--workload-profile` from the showcase comparator. The standard profile uses 10,000 training images, 2,000 validation images, and minibatches of 100. A formal run checks these dimensions. The default retains 10 process pairs and executes 129 steps per process. All reports default to `preliminary_not_quiet` unless the operator confirms a reserved quiet interval with `--quiet-window-confirmed`. Smoke reports carry `smoke` and check correctness only. Use `--stop-before YYYY-MM-DDTHH:MM:SS` to bound the run by local wall time. The adjacent `.partial.json` preserves observations from completed children if a deadline, discrepancy or failure interrupts the run.

## Timed work

* `--form pipeline` runs `std::macro tiles::compile std::fvm`. `--form composed` runs `std::macro std::fvm` and invokes `loss ->with_grad ->tiles::compile` in the program. Pass errors propagate. For primal-only timing the composed form also compiles `loss` explicitly.
* `--phase step` starts before gathering the minibatch. Host-to-device copies, forward, backward, the optimizer and host observation are inside. Camel reads the first element of each of the four updated parameter blocks inside `time::timed`. The host's state pack also depends on the moment trees. PyTorch reads the four updated leaves and loss and synchronizes the selected CUDA device before stopping the clock.
* `--phase forward` starts with the gathered minibatch on the host and ends with the scalar loss on the host. An untimed training pass advances both models for the next sample. `--phase value_and_grad` includes the forward and the parameter derivatives, checks all four gradient blocks at the boundary, and leaves the update outside.
* `--phase backward` prepares the forward tape outside the interval and times the pullback alone. The current Camel library VJP rejects integer-label `nn:softmax_cross_entropy_labels` during macro expansion. The report preserves that diagnostic, includes standalone PyTorch samples, and omits a ratio. A different error terminates the benchmark.
* `startup_ms` runs from process launch through a flushed readiness handshake after setup. `setup_ms` is its child-measured subset. Startup includes loading weights, initializing optimizer state as the framework normally does, and creating the measured callable. PyTorch materializes its moments lazily on the first step. Disk caches persist across fresh processes.

The driver discards the first pair, alternates which backend goes first, separates the first step, and excludes the requested additional warmup steps. It checks every loss and the scalar observed across updated parameters with default absolute and relative tolerances of `1e-4`. Blocks of consecutive steady steps close once **both** backends accumulate at least 10 ms. Each block reports its total and its per-step mean. The final incomplete block remains available in the raw durations. Increase `--steps` when a process cannot furnish one complete block. Each retained process contributes its median block mean to the summary. The report includes the median, minimum, fastest retained block and a percentile-bootstrap 95% interval resampling process pairs, plus individual-step quantiles and the raw observations.

## Transfers and device evidence

The driver compares the measured installation before and after the run. The report records SHA256 digests for the executable, Tiles module, runtime library and build metadata, together with the source fingerprint, revision, dirty flag and build time. A separate profiling installation gets its own record.

The logical input payload is `batch × (features × 4 + 8)` bytes per completed step. This counts image and label bytes and excludes incidental model or activation traffic. The timings include transfers that actually occur within each stated boundary. A separate one-step CUDA audit records emitted cuBLAS calls and placement reports. It runs after the measurements. A cuBLAS count covers the whole audit invocation, including untimed training work in the forward-only case.

With `--profile-camel PATH`, the driver also reruns both legs outside the timing samples. The Camel profiling executable supplies full-process kernel, transfer, byte and synchronization counters. PyTorch Kineto supplies individual GPU copy sizes by direction during training only. The report records the scopes separately and explicitly flags when Kineto saw no H2D events. These counters do not enter the timing ratios.

For `--phase step`, the profiler runs one additional Camel process with the same data and one fewer update. The `camel_last_step` field reports the difference in whole-process counters alongside the shorter run's counts. Both runs observe the loss and four updated parameter leaves at every step. The difference includes those observations and any extra compilation or synchronization. Individual transfers have no tensor names in these counters.

To measure the original showcase's transfer behavior, run the small residency probe with a profiling build. It uses the showcase's own loop and observations, runs one update and then two in separate processes, and checks that their loss prefix matches. Input files are copied into separate scratch directories so the trainer can save and reload each checkpoint independently.

```powershell
python benchmarks/e16gpu/c2_residency.py --camel out/latest/bin/camel.exe --data tmp/test/c2-smoke --batch 4 --out tmp/test/c2-residency.json
```

`extra_step_delta` gives the change in transfer count, bytes in each direction, kernel submissions, synchronizations and compilations. `payload_reconciliation` compares the upload with the batch's f32 images and i64 labels, and the download with one f64 loss. For a batch of four MNIST images these payloads are 12,576 bytes and 8 bytes. The counters cover each whole process, including setup and final evaluation. CUDA command traffic, kernel pointer tables and fault records are outside the payload counters. Identifying an individual transfer requires a trace.

During a device Adam update, Tiles can advance the optimizer's step on the device and compute both bias corrections there. The host checks the candidate calculation against the two reference bit patterns for that update. A mismatch uses the reference values. Supplying different rates or continuing from an older optimizer state can therefore change the measured transfers. Use `--before-steps 2` to measure the third update separately from the first reuse of resident state.
