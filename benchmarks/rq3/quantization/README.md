# Quantization through argument binding

Three programs that ask one question of the `int8` ruleset: when the weights of a trained network
arrive at the program as values bound from outside (argument binding) instead of sitting in the
body as constants, does `matmul_int8` fire on them?

The network is the one the four-section training program trains: features 16, hidden 32, classes 4,
so `w1` is `float[16, 32]` and `w2` is `float[32, 4]`. Its data and its starting parameters come
from `benchmarks/rq2/make_data.py` (seed 7), and its trained weights come from the training section
of `benchmarks/rq2/four_stage.cml`.

Run the sequence, from the repository root, with the data written beside the program:

    python benchmarks/rq2/make_data.py --seed 7
    CAMEL_RQ2_DATA=<data dir> CAMEL_RQ2_OUT=<out dir> CAMEL_RQ2_STAGE=scalar camel benchmarks/rq2/four_stage.cml std::fvm
    CAMEL_RQ2_DATA=<data dir> CAMEL_RQ2_OUT=<out dir> CAMEL_RQ2_STAGE=train  camel benchmarks/rq2/four_stage.cml std::fvm

`<out dir>/params/` then holds `w1.npy`, `b1.npy`, `w2.npy`, `b2.npy`, written by `nn::save_params`
as float32.

The rule is declared on `float` (float64) operands, so the third program reads float64 copies of the
same trained values. The copies are made once, from the files above, and change no number:

    python -c "import numpy as np; [np.save(p.replace('.npy','_f64.npy'), np.load(p).astype(np.float64)) for p in ['<out>/params/w1.npy','<out>/params/w2.npy','<out>/x_std.npy']]"

`measure_loaded_float.cml` then reads `<out>/params/w1_f64.npy`, `<out>/params/w2_f64.npy` and
`<out>/x_std_f64.npy`, with `CAMEL_RQ_OUT` naming `<out>`.

## The programs

| program | what it asks |
|---|---|
| `probe_arg_binding_f32_to_float.cml` | may a float32 weight file be bound to a `float` (float64) parameter by argument binding? |
| `probe_arg_binding_f32_rewrite.cml` | with the weights bound as float32 (the dtype the saver writes), does `matmul_int8` fire? |
| `measure_loaded_float.cml` | with the weights read as float64 at run time, does the rule fire, and what is the quantization error per layer and at the output? |

Each program prints the numbers it used and the count of rewrites the rewrite pass reports, so a
reader can tell "the rule fired and the error is small" from "the rule never fired and the two
answers are equal because nothing happened".

All three are read-only with respect to the network: the weights are read, never retrained, and no
program writes a file.

Nothing here is timed.