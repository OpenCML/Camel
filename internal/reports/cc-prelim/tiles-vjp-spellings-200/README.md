# Binding the MNIST derivative at the call site or at the top level

The native derivative produced the same device counts in both positions. The Lang derivative executed the same number of kernels in both positions, but binding it at the top level added 5,600 synchronizations, 347,135,992 upload bytes and 509,747,200 download bytes. All five successful runs produced the same final loss (1.548463566817333), with a maximum absolute parameter difference of 1.05e-7 or less against the CPU.

| Derivative | Binding | Kernels | Syncs | Upload B | Download B |
|---|---|---:|---:|---:|---:|
| Native | At call site | 3,808 | 819 | 496,791,440 | 167,048,000 |
| Native | Top level, direct | 3,808 | 819 | 496,791,440 | 167,048,000 |
| Lang | At call site | 4,008 | 2,004 | 822,073,056 | 167,048,000 |
| Lang | Top level, direct | 4,008 | 7,604 | 1,169,209,048 | 676,795,200 |
| Lang | Top level, composed with CSE | 4,008 | 7,604 | 1,169,209,048 | 676,795,200 |

Use the tracked `benchmarks/rq2/mnist/train_gpu_lib.cml`, CUDA device 0, batch size 128 and 200 training steps. Each run used the same integrated profile build, data, parameter seeds and pipeline (`std::macro jit::compile tiles::compile std::profile std::fvm`). Counters cover the whole process including full-dataset loss observations. Timing samples were taken on a shared workstation during a local build. They are unsuitable for a performance ranking.

For the direct top-level case replace the definition of `step_cost` with `let step_cost = with_grad(cross_entropy)`. For the call-site case remove that binding and replace its use in `step` with `with_grad(cross_entropy)<m>(xb, yb)`. Change only the import to select the native derivative. Applying the composed top-level spelling to the native import failed at macro evaluation; its diagnostic is preserved in `summary.json`. The direct native top-level run supplies the matched control for the binding position.
