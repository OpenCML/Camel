# CLI device matrix

Run from the repository root with Python 3.11 or later, NumPy, psutil, and a Camel profile installation with CUDA support. Set `$profileHome`, `$buildRevision`, and `$reading` to the installation root, its full build revision, and a new evidence directory name respectively.

```powershell
python benchmarks/rq2/measure_cli_matrix.py `
  --camel "$profileHome/bin/camel.exe" --expect-revision $buildRevision `
  --out "internal/reports/cc-prelim/cli-device-matrix/$reading"
```

The driver generates the synthetic MNIST-scale data from `make_data.py` and runs the CPU scalar stage once to standardize the inputs. To reuse precomputed inputs, pass `--mnist-data <directory>` and `--mnist-standardized <x_std_train.npy>` together. The manifest records hashes for the standardized training array, labels and initial parameters.

Each workload runs as a new process in the same installation. The instrumented order is MNIST CPU, MNIST Native CUDA, MNIST Lang CUDA, and 512 × 512 HotSpot CUDA. The uninstrumented runs follow in reverse order. MNIST uses 200 batches of 128 at a learning rate of 0.05. The CPU leg uses the tracked `train.cml`. Both CUDA legs apply `#gpu` to the SGD update as well as the forward pass. Native CUDA uses `autodiff::with_grad` and Lang CUDA uses `vjp::with_grad`. HotSpot runs two stencil steps in its first timed window and synchronizes the GPU before ending that window.

- `results.csv` records each run's in-program elapsed time, process wall time, CPU load snapshots, MNIST loss, and the profiled device counters. The MNIST timer covers the training loop and the HotSpot timer covers the stencil through its final host read and synchronization. The profiler counts cover the entire execution, including work outside those intervals.
- `raw/` contains verbatim stdout and stderr, elapsed times, command arguments, device and machine snapshots, observed module images, profile JSON, and output checks. Per-run snapshots use the local machine's CPU and NVIDIA readings around the child process. The two timings are individual observations.
- `manifest.json`, `build-info.json`, and `source/` identify the checkout, installed executable and libraries, exact staged workload sources and generated inputs. The driver checks the installation again at the end. The physical paths in the evidence describe the acquisition environment. Reruns use the arguments in the command above.
- For each MNIST parameter, the recorded maximum absolute distance from the corresponding CPU run must be below `1e-6`, and the profiled and unprofiled outputs within each mode must agree bit for bit. The loss comparisons also use `1e-6` against CPU and exact equality across the two runs of a mode. Every HotSpot element is compared with the independent scalar recurrence using the existing benchmark tolerance of `max(2e-5, 4 ULP)`. HotSpot profiles and wall runs must agree bit for bit.

Input and output arrays are generated in temporary storage. The evidence directory retains their SHA-256 digests, dtypes, dimensions and comparison results.
