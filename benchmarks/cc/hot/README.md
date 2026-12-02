Hot-function optimisation probe (RQ2 evidence). The A-class program is `a5_collatz_*.cml` (one hot
function `steps` with a small callee `next`). `run_hot.sh <lim> <reps>` runs plain / indirect (the same `total(hot, lim)` as hotstages with `hot = steps` and no chain) / whole (`std::opt`) /
hotstages on `std::fvm` and `std::nvm` and prints `backend variant lim rep opt_ms sched_ms compile_ms output`
(rows of `--time-phases`); `med.mjs` takes medians. The variants of one repetition run next to each other, because blocks of one variant at a time are not comparable on a shared machine. Container timings: magnitudes only.
