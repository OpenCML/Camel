#!/usr/bin/env python3
# Copyright (c) the OpenCML Organization
# SPDX-License-Identifier: MIT

"""Generates the two large MLP programs (n=64, n=256) that the gradient reading needs.

Same network as benchmarks/cc/paper-data/mlp-e-size.cml (rows=32, features=64, classes=10, three
matmuls per step, hidden-to-hidden weight n x n), but a *single* step is timed here: the reading is
the cost of one gradient, not of an 8000-step training run. The weights start from the same constants
the PyTorch counterpart uses.

Prints, per program:
  BIG n=<n> fval=<loss> gsum=<sum of the gradient of w1>
  BIG n=<n> FWD_NS <i> <ns>      (10 samples, after one warm-up call)
  BIG n=<n> GRD_NS <i> <ns>      (10 samples)
"""
import os

OUT = r'D:\Temp\cc-eval\lib-compare\redo'

TEMPLATE = '''// Large-program gradient reading (one step; forward and gradient timed separately).
// Shape: rows=@ROWS@, features=@FEATURES@, hidden=@N@, classes=@CLASSES@: three matmuls per step and
// the hidden-to-hidden weight is @N@x@N@. The shapes are constants of the file (no --arg), as in the
// reference program; the transform is built once (`let g`), so a call does not rebuild it.
import rulesets.jvp
import rulesets.transpose
import { with_grad } from vjp
import { mean, ones, relu, sum, zeros } from tensor
import { timed } from time

type Mlp = {
    w1: f32[@FEATURES@, @N@],
    b1: f32[@N@],
    w2: f32[@N@, @N@],
    b2: f32[@N@],
    w3: f32[@N@, @CLASSES@],
    b3: f32[@CLASSES@]
}

let x: f32[@ROWS@, @FEATURES@] = ones::<f32>([@ROWS@, @FEATURES@]) * f32(0.5)
let t: f32[@ROWS@, @CLASSES@] = zeros::<f32>([@ROWS@, @CLASSES@])

with <m: Mlp>
func forward(x: f32[@ROWS@, @FEATURES@]) => f32[...] {
    let h1 = relu(x @ m.w1 + m.b1)
    let h2 = relu(h1 @ m.w2 + m.b2)
    return h2 @ m.w3 + m.b3
}

with <m: Mlp>
func loss(x: f32[@ROWS@, @FEATURES@]) => f32 {
    let d = forward<m>(x) - t
    return mean(d * d)
}

let g = with_grad(loss)

func main() sync {
    let m: Mlp = {
        w1: ones::<f32>([@FEATURES@, @N@]) * f32(1.0 / float(@FEATURES@)),
        b1: zeros::<f32>([@N@]),
        w2: ones::<f32>([@N@, @N@]) * f32(1.0 / float(@N@)),
        b2: zeros::<f32>([@N@]),
        w3: ones::<f32>([@N@, @CLASSES@]) * f32(1.0 / float(@N@)),
        b3: zeros::<f32>([@CLASSES@])
    }

    // One call of each leg before the timed ones (the warm-up: first call through the VM).
    let warm = forward<m>(x)
    let vg = g<m>(x)
    let gsum = sum(vg.1.w1)
    `BIG n=@N@ fval=${vg.0} gsum=${gsum}`->println
    let _ = warm

    loop i = 1 while i <= 10 do {
        let one = timed(func (v: int) => f32[...] { forward<m>(x) }, i)
        `BIG n=@N@ FWD_NS ${i} ${one.1}`->println
        let two = timed(func (v: int) => (f32, Mlp) { g<m>(x) }, i)
        `BIG n=@N@ GRD_NS ${i} ${two.1}`->println
        i + 1
    }
}
'''


def main():
    for n in (64, 256):
        text = (TEMPLATE
                .replace('@ROWS@', '32')
                .replace('@FEATURES@', '64')
                .replace('@N@', str(n))
                .replace('@CLASSES@', '10'))
        path = os.path.join(OUT, 'big_grad_n%d.cml' % n)
        open(path, 'w', encoding='utf-8').write(text)
        print('wrote', path)


if __name__ == '__main__':
    main()