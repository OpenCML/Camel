# HotSpot preliminary timing

## Standard quiet-window acquisition

From the repository root in PowerShell, use an existing clean profiling build once the operator has confirmed the reserved quiet window. The earlier 512×512 acquisition on the RTX 4060 Ti took about 18 seconds including separate audits. This command uses the same deterministic inputs and two stencil steps.

```powershell
$camel = (Resolve-Path out/latest/bin/camel.exe).Path
$python = 'G:\DevEnvs\ml-cu130\Scripts\python.exe'
$build = Get-Content (Join-Path (Split-Path (Split-Path $camel)) 'build-info.json') -Raw | ConvertFrom-Json
$stamp = Get-Date -Format yyyyMMdd-HHmmss
& $python benchmarks/rq2/hotspot/measure.py --camel $camel --profile-camel $camel --source-commit (git rev-parse HEAD) --expect-fingerprint $build.fingerprint.hash --pairs 11 --device 0 --quiet-window-confirmed --out "tmp/test/hotspot-quiet-$stamp"
```

The destination contains `report.csv`, `report.meta.json`, and the complete `report.json` with the measured pairs and separate audits. Metadata records the Git commit and its tree object SHA, executable, runtime and Tiles hashes, source and inputs, and the CUDA audit. Run from the frozen checkout used by the build, with the benchmark source unchanged. The CPU path has no GPU traffic. An incomplete logical CUDA payload, incomplete or changed GPU driver provenance, or missing GPU memory samples in either CUDA memory audit leaves the acquisition `ineligible` and preserves the readings.

## Preliminary acquisition

Run from Windows PowerShell after the C2 sampling process on the same host releases the GPU. The destination must be a new folder. Python needs NumPy and psutil. Use the same Release `camel.exe` for both measured paths.

```powershell
python benchmarks/rq2/hotspot/measure.py `
    --camel out/latest/bin/camel.exe `
    --device 0 --out tmp/hotspot-perf-first
```

`--source` may point to a benchmark entry that provides `stencil_inputs` and `thermal_run`. The tool combines its shared definitions with `window.cml`, then archives the generated source and checksums. It uses the same 512×512 f32 input arrays, clamped boundaries and two stencil steps on both paths. CPU uses `std::fvm`. CUDA uses `tiles::compile std::fvm` with a concrete device ordinal.

Startup uses the launcher wall clock, from process spawn to the ready handshake after NPY reads, index creation, coefficient setup and the pass pipeline. Both fresh first and warm stencil times use Camel's `time::timed`. The callback starts with the prepared host arrays and finishes on a full host result. The `#on(host)` callback observes the result before the CUDA completion fence. Saving the observed result and retrieving pool counters occur after the timer. Fresh first execution can include lazy runtime and NVRTC work at the first device operation. The tool retains the workstation's existing driver disk cache and records its environment settings.

The tool runs 11 CPU/CUDA pairs for each of two windows, fresh-first and warm. It alternates the window order and the backend order across pair cycles. Each trial uses a new process and records its PID. A fresh-first trial immediately times the stencil after startup. A warm trial runs one untimed two-step window, then repeats the original input. The first pair in each window stays in the raw data with `discarded=true`. The other 10 pairs give a minimum, median and 95% paired bootstrap percentile interval for startup and stencil timings in both windows. For speedup it resamples the within-pair CPU/CUDA ratios. Every grid is checked elementwise against the first CPU result. The pool peaks are process-level CUDA high-water marks and include warmup where used.

The report is labelled `preliminary_not_quiet`. It records wall-clock timestamps and CPU/GPU load snapshots outside the measurement windows, CUDA processes, hardware, build metadata, commands, result hashes and the environment variables that select the device and influence CUDA module loading. Separate fresh-first and warm processes sample the Windows kernel peak working set (`psutil.peak_wset`) and per-process dedicated GPU usage (WDDM GPU Process Memory counters) every 50 ms. The report includes the number of samples. Dedicated usage covers allocations outside the Tiles pool, and a missing counter yields a null peak. `--profile-camel` optionally audits execution and transfer counts in another CUDA run on a profiling build. The separate audit runs stay outside the timing and confidence intervals.

The default deterministic data is synthetic. To use existing Rodinia text data, provide `--rodinia-inputs <temp_512> <power_512>` and `--input-provenance <archive or release identifier>`. The tool checks format and dimensions and saves the original and converted hashes. `--rodinia-cuda <path>` records an independently built original executable for provenance. The reported comparison covers Camel's CPU and CUDA paths. The original command uses `512 2 2` for the grid side, pyramid height and iterations. [Rodinia CUDA source and run script](https://github.com/socal-ucr/Rodinia/tree/761c16c62c8dc20aac6814ae63f6f7095de754b4/cuda/hotspot), [Rodinia downloads](https://www.cs.virginia.edu/~skadron/lava/rodinia/downloads.html).
