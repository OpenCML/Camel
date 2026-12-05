#!/usr/bin/env python3
# Copyright (c) the OpenCML Organization
# SPDX-License-Identifier: MIT

"""Stage 2, second route: the trained weights arrive as `--arg` parameters, not as literals.

The point of this file is the binding path, not the numbers: `main` takes the four trained tensors as
ordinary parameters, so binding them (partial application) turns them into constants of the entry graph
before the first pass runs. The pipeline is `std::opt` (specialise and fold with those constants) and
then the program runs and asks `rewrite`'s `run<[matmul_int8]>` to quantise the matmuls.

The held-out input X2 stays a literal, so the same input reaches both legs.
"""
import re

SRC = r'D:\Temp\cc-eval\lib-compare\redo\quant_predict.cml'
DST = r'D:\Temp\cc-eval\lib-compare\redo\quant_arg.cml'

src = open(SRC, encoding='utf-8').read()

# The held-out input, verbatim from the first route, so both routes see the same input.
m = re.search(r'let X2: float\[16, 8\] = \[\[.*?\]\]\n', src, re.S)
assert m, 'no X2 literal in quant_predict.cml'
x2 = m.group(0)

text = '''// Stage 2 (second route): trained weights come in through --arg, so the rule sees a constant weight
// after binding and folding, not a port. Same held-out input as the first route.
import rulesets.jvp
import rulesets.transpose
import { run } from rewrite
import { abs, matmul, max, relu } from tensor
import { matmul_int8 } from rulesets.int8

type Mlp = {
    w1: float[8, 16],
    b1: float[16],
    w2: float[16, 4],
    b2: float[4]
}

''' + x2 + '''
#[change_precision]
with <m: Mlp>
func predict(x: float[16, 8]) => float[...] {
    let h = relu(x @ m.w1 + m.b1)
    return h @ m.w2 + m.b2
}

func main(w1: float[8, 16], b1: float[16], w2: float[16, 4], b2: float[4]) sync {
    let m: Mlp = { w1: w1, b1: b1, w2: w2, b2: b2 }
    let reference = predict<m>(X2)
    let res = match predict<m>->run<[matmul_int8]> {
        case error e => (reference, -1)
        case r => (r.result(X2), r.rewrites)
    }
    `REF ${reference}`->println
    `QUANT ${res.0}`->println
    `REWRITES ${res.1}`->println
}
'''

open(DST, 'w', encoding='utf-8').write(text)
print('wrote', DST)
