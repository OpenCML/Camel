# What could not be measured, and why (D-1202-659 (3))

1. **`std::opt` on the CSE probe aborts.** `camel grad_cse.cml std::macro std::opt std::fvm` ends with
   exit `-1073740791` (`0xC0000409`, abort) and
   `[variant] the reference trace cannot use the type of a Variant: the type it was traced with has
   code 1610612746, which is not an enum's [variant]`. The same program under `opt::cse` (Camel) and
   `std::cxx::cse` (C++) runs and gives bit-identical gradients. This is reported, not patched -- the
   binary is the promotion build of the main checkout, not a lane tree.

2. **`onnx::run` disagrees with the direct call in the chain probe.** `model()` exports the forward
   with the weight captured; `x->run<model: m>` gives `-7.9866346e-36` where the direct call gives
   `0.1875` (`differ`, six orders of magnitude and a sign away from a last-bit difference). The
   gradient half of the chain is fine. Reported as measured; whether the capture pattern is the
   trigger was not settled in the time available (`internal/collab/task-368-acceptance/model_mlp_run.cml`
   cannot serve as the control: in this build it stops earlier, at a `PassEffectContainment` refusal
   about `onnx:run` not declaring its resources).

3. **Item 4 has no counter to read.** `git grep` over `src/stdlib/std/profile*`, `src/stdlib/std/stats*`
   and `scripts/test.js` finds no commit count, and the ablation's `std::profile json=...` file was not
   written by this run; only the segment times (read/scalar/step/eval) and the C3 handoff exist.

4. **C2 is a GPU configuration.** It ran (`status: ran`) on the RTX 4060 Ti and its outputs differ from
   C0 by `1.01e-06` (last-bit class); the CUDA path is therefore not bit-identical to the CPU path,
   which is what the ablation's own note expects.
