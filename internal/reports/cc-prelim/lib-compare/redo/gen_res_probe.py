# Copyright (c) the OpenCML Organization
# SPDX-License-Identifier: MIT

"""Residual bytes: the same data-dependent loop at four trip counts, so the live-block bytes the
allocator reports can be differenced per round.

Writes res_p3_r<R>.cml for R in (3, 6, 9, 12). The function is P3 of ad_three.cml: the trip count is
read from the data (`rounds = 2 + int(w[0])`), so the forward half of the split stores one residual
per round. Only `w[0]` changes between the four files; the shapes, the weights' sizes and the
gradient call are the same, so the difference in the allocator's live-byte high-water mark is the
residuals' own growth.
"""
import sys

N = 64


def lcg(seed, n):
    state = seed
    out = []
    for _ in range(n):
        state = (1103515245 * state + 12345) & 0x7FFFFFFF
        out.append(0.5 + 0.5 * (state / 0x7FFFFFFF))
    return out


def vec(vals):
    return '[' + ', '.join(f'{v:.9f}' for v in vals) + ']'


def main(outdir):
    base = lcg(999331, N)
    for rounds in (3, 6, 9, 12):
        w = list(base)
        w[0] = float(rounds - 2)  # rounds = 2 + int(w[0])
        L = []
        a = L.append
        a('// Residual probe: `rounds = 2 + int(w[0])` is read from the data, so the forward half of the')
        a('// split keeps one residual per round. This file: rounds = ' + str(rounds) + '.')
        a('import rulesets.jvp')
        a('import rulesets.transpose')
        a('import { with_grad } from vjp')
        a('import tensor')
        a('import { sum } from tensor')
        a('')
        a('with <w: f32[' + str(N) + ']>')
        a('func p3() => f32 {')
        a('    let rounds = 2 + int(w[0])')
        a('    return loop s = w[0] for i in 0..rounds do s * (w[1] + f32(1.0))')
        a('}')
        a('')
        a('func main() sync {')
        a('    let w: f32[' + str(N) + '] = ' + vec(w))
        a('    let (v, g) = with_grad(p3)<w>()')
        a('    `RES rounds={} fval={:.9e} gsum={:.9e}`->format<2 + int(w[0]), v, sum(g)>->println')
        a('}')
        with open(outdir + '\\res_p3_r' + str(rounds) + '.cml', 'w', encoding='utf-8') as f:
            f.write('\n'.join(L) + '\n')
        print('wrote res_p3_r' + str(rounds) + '.cml')
        # the control: the same function called without its gradient, so a growth that is the tape
        # shows up as a difference from this run and not from the loop
        C = []
        b = C.append
        b('// Control for the residual probe: the same data-dependent loop, forward only, no tape.')
        b('import tensor')
        b('import { sum } from tensor')
        b('')
        b('with <w: f32[' + str(N) + ']>')
        b('func p3() => f32 {')
        b('    let rounds = 2 + int(w[0])')
        b('    return loop s = w[0] for i in 0..rounds do s * (w[1] + f32(1.0))')
        b('}')
        b('')
        b('func main() sync {')
        b('    let w: f32[' + str(N) + '] = ' + vec(w))
        b('    let v = p3<w>()')
        b('    `RES rounds={} fval={:.9e}`->format<2 + int(w[0]), v>->println')
        b('}')
        with open(outdir + '\\resfwd_p3_r' + str(rounds) + '.cml', 'w', encoding='utf-8') as f:
            f.write('\n'.join(C) + '\n')
        print('wrote resfwd_p3_r' + str(rounds) + '.cml')


if __name__ == '__main__':
    main(sys.argv[1])
