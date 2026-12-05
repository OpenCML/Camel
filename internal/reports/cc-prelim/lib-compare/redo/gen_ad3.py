# Copyright (c) the OpenCML Organization
# SPDX-License-Identifier: MIT

"""First redo item: the library's gradient (vjp's with_grad), on three programs.

Writes ad_three.cml. Each program is differentiated by the library (`import { with_grad } from vjp`),
not by the C++ engine module `autodiff`. For each program the program itself times the forward leg
and the gradient leg with `time::timed` (1 warm-up + 10 timed calls, both legs), and prints the
values so the run can be checked.

The three programs:
  P1  f(w) = sum(w*w), w: f32[1024]                          -- the plain one, kept for continuity
  P2  f(w) = sum(relu(X @ w)), X: f32[8,8] fixed, w: f32[8,8] -- a tensor program with matmul/relu
  P3  f(w) = a loop whose trip count is read from the data   -- data-dependent loop, one residual
      per round, which is the claim's "data-dependent loop" case
"""
import sys

N1 = 1024
D2 = 8
N3 = 64
K = 10


def lcg(seed, n):
    state = seed
    out = []
    for _ in range(n):
        state = (1103515245 * state + 12345) & 0x7FFFFFFF
        out.append(2.0 * (state / 0x7FFFFFFF) - 1.0)
    return out


def lit(v):
    return f'{v:.8f}'


def vec(vals):
    return '[' + ', '.join(lit(v) for v in vals) + ']'


def mat(vals, rows, cols):
    return '[' + ',\n    '.join(vec(vals[i * cols:(i + 1) * cols]) for i in range(rows)) + ']'


def main(out):
    w1 = lcg(20261203, N1)
    x2 = lcg(1234567, D2 * D2)
    w2 = lcg(7654321, D2 * D2)
    w3 = [0.5 + 0.5 * v for v in lcg(999331, N3)]
    w3[0] = 3.0   # the data-dependent trip count: 2 + int(w[0]) == 5 rounds

    L = []
    a = L.append
    a('// The gradient, from the library (`with_grad` of vjp), on three programs. The program times both')
    a('// legs itself with `time::timed`: the forward call and the gradient call, 1 warm-up + 10 timed.')
    a('import rulesets.jvp')
    a('import rulesets.transpose')
    a('import { with_grad } from vjp')
    a('import tensor')
    a('import { matmul, relu, sum } from tensor')
    a('import { timed } from time')
    a('')
    a('let X2: f32[' + str(D2) + ', ' + str(D2) + '] = ' + mat(x2, D2, D2))
    a('')
    a('// P1: a sum of squares over a 1024-wide weight.')
    a('with <w: f32[' + str(N1) + ']>')
    a('func p1() => f32 {')
    a('    return sum(w * w)')
    a('}')
    a('')
    a('// P2: a tensor program: the fixed input times the weight, relu, then a sum.')
    a('with <w: f32[' + str(D2) + ', ' + str(D2) + ']>')
    a('func p2() => f32 {')
    a('    return sum(relu(matmul(X2, w)))')
    a('}')
    a('')
    a('// P3: the trip count is read from the data, so the forward half keeps one residual per round.')
    a('with <w: f32[' + str(N3) + ']>')
    a('func p3() => f32 {')
    a('    let rounds = 2 + int(w[0])')
    a('    return loop s = w[0] for i in 0..rounds do s * (w[1] + f32(1.0))')
    a('}')
    a('')
    a('func fwd1(w: f32[' + str(N1) + ']) => f32 { return p1<w>() }')
    a('func grd1(w: f32[' + str(N1) + ']) => f32[' + str(N1) + '] {')
    a('    let (v, g) = with_grad(p1)<w>()')
    a('    return g')
    a('}')
    a('func fwd2(w: f32[' + str(D2) + ', ' + str(D2) + ']) => f32 { return p2<w>() }')
    a('func grd2(w: f32[' + str(D2) + ', ' + str(D2) + ']) => f32[' + str(D2) + ', ' + str(D2) + '] {')
    a('    let (v, g) = with_grad(p2)<w>()')
    a('    return g')
    a('}')
    a('func fwd3(w: f32[' + str(N3) + ']) => f32 { return p3<w>() }')
    a('func grd3(w: f32[' + str(N3) + ']) => f32[' + str(N3) + '] {')
    a('    let (v, g) = with_grad(p3)<w>()')
    a('    return g')
    a('}')
    a('')
    a('func main() sync {')
    a('    let w1: f32[' + str(N1) + '] = ' + vec(w1))
    a('    let w2: f32[' + str(D2) + ', ' + str(D2) + '] = ' + mat(w2, D2, D2))
    a('    let w3: f32[' + str(N3) + '] = ' + vec(w3))
    a('    // Values first: one call each, so the run can be checked without the timings.')
    a('    let fv1 = fwd1(w1)')
    a('    let gg1 = grd1(w1)')
    a('    let gs1 = sum(gg1)')
    a('    `P1 fval={:.9e} gsum={:.9e}`->format<fv1, gs1>->println')
    a('    let fv2 = fwd2(w2)')
    a('    let gg2 = grd2(w2)')
    a('    let gs2 = sum(gg2)')
    a('    `P2 fval={:.9e} gsum={:.9e}`->format<fv2, gs2>->println')
    a('    let fv3 = fwd3(w3)')
    a('    let gg3 = grd3(w3)')
    a('    let gs3 = sum(gg3)')
    a('    `P3 fval={:.9e} gsum={:.9e} rounds={}`->format<fv3, gs3, 2 + int(w3[0])>->println')
    a('    // Timed legs: one warm-up (already done by the value calls above), then 10 timed calls each.')
    a('    loop k2 = 0 for k in 0..' + str(K) + ' do {')
    a('        let (_, t_f1) = timed(fwd1, w1)')
    a('        let (_, t_g1) = timed(grd1, w1)')
    a('        let (_, t_f2) = timed(fwd2, w2)')
    a('        let (_, t_g2) = timed(grd2, w2)')
    a('        let (_, t_f3) = timed(fwd3, w3)')
    a('        let (_, t_g3) = timed(grd3, w3)')
    a('        `P1_FWD_NS {} {}`->format<k + 1, t_f1>->println')
    a('        `P1_GRD_NS {} {}`->format<k + 1, t_g1>->println')
    a('        `P2_FWD_NS {} {}`->format<k + 1, t_f2>->println')
    a('        `P2_GRD_NS {} {}`->format<k + 1, t_g2>->println')
    a('        `P3_FWD_NS {} {}`->format<k + 1, t_f3>->println')
    a('        `P3_GRD_NS {} {}`->format<k + 1, t_g3>->println')
    a('        k2')
    a('    }')
    a('}')
    with open(out, 'w', encoding='utf-8') as f:
        f.write('\n'.join(L) + '\n')
    print('wrote', out, len('\n'.join(L)))


if __name__ == '__main__':
    main(sys.argv[1])