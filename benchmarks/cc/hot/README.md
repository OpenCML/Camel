Hot-function optimisation probe (RQ2 evidence). The A-class program is `a5_collatz_*.cml` (one hot
function `steps` with a small callee `next`). `run_hot.sh <lim> <reps>` runs plain / whole (`std::opt`) /
hotstages on `std::fvm` and `std::nvm` and prints `backend variant lim rep opt_ms sched_ms compile_ms output`
(rows of `--time-phases`); `med.mjs` takes medians. Container timings: magnitudes only.
