# Copyright (c) the OpenCML Organization
# SPDX-License-Identifier: MIT

"""Second attempt at the batching reading: the library's vmap (reinterp<rulesets.vmap>) applied to
one per-example function, against a loop that calls that same function once per example, on the
same input.

Writes batch_vmap.cml. Deterministic literals (LCG), so a reader can rerun and get the same numbers.
The per-example function is elementwise row work: the vmap rule set carries the row multiply but
carries no rule for a reduction or for relu inside vmap (probed: READING_REFUSAL tensor:relu), so
the work is kept to the operations the rule set actually carries. Both writings return the open
array type (f32[...]), which is the shape a transform's result has before it is run.
"""
import sys

N = 1024
D = 8
K = 10  # timed calls after the warm-up


def lcg(seed, n):
    state = seed
    out = []
    for _ in range(n):
        state = (1103515245 * state + 12345) & 0x7FFFFFFF
        out.append(2.0 * (state / 0x7FFFFFFF) - 1.0)
    return out


def f32_lit(v):
    return f'{v:.8f}'


def main(out):
    w = lcg(20261203, D)
    vals = lcg(77712345, N * D)
    rows = ['[' + ', '.join(f32_lit(vals[i * D + j]) for j in range(D)) + ']' for i in range(N)]
    x_lit = '[' + ',\n    '.join(rows) + ']'

    L = []
    a = L.append
    a('// The batching reading, second attempt: the library\'s vmap (reinterp<rulesets.vmap>) on one')
    a('// per-example function, against a loop that calls that same function once per example, on the')
    a('// same input. Deterministic literals (LCG), so a reader reruns this and gets the same numbers.')
    a('import { vmap } from transforms')
    a('import rulesets.vmap')
    a('import { timed } from time')
    a('import { abs, max, sum } from tensor')
    a('')
    a('let c: f32[' + str(D) + '] = [' + ', '.join(f32_lit(v) for v in w) + ']')
    a('')
    a('// The per-example function both writings call: three elementwise row stages.')
    a('func one(x: f32[' + str(D) + ']) => f32[' + str(D) + '] {')
    a('    let a = x * x')
    a('    let b = a * a')
    a('    return b * c')
    a('}')
    a('')
    a('// The batched writing: the transform built once, then applied to the whole batch.')
    a('func batch_leg(rows: f32[' + str(N) + ', ' + str(D) + ']) => f32[' + str(N) + ', ' + str(D) + '] {')
    a('    let batched = vmap(one)')
    a('    return batched(rows) as f32[' + str(N) + ', ' + str(D) + ']')
    a('}')
    a('')
    a('// The per-example writing: the same function, once per row.')
    a('func loop_leg(rows: f32[' + str(N) + ', ' + str(D) + ']) => f32[' + str(D) + '][] {')
    a('    return loop acc = [one(rows[0])] for i in 1..' + str(N) + ' do acc->append<one(rows[i])>')
    a('}')
    a('')
    a('func main() sync {')
    a('    let X: f32[' + str(N) + ', ' + str(D) + '] = ' + x_lit)
    a('    // One untimed call of each writing: graph build, machine code, first-touch pages.')
    a('    let b0 = batch_leg(X)')
    a('    let l0 = loop_leg(X)')
    a('    // Elementwise: the two writings index to the same row type, so the difference is taken row')
    a('    // by row and the largest element of it is reported.')
    a('    let d = loop accd = f32(0.0) for i in 0..' + str(N) + ' do {')
    a('        let m = max(abs(b0[i] - l0[i]))')
    a('        if m > accd then m else accd')
    a('    }')
    a('    `CONSISTENCY max_abs_diff={:.9e}`->format<d>->println')
    a('    let sb = sum(b0)')
    a('    let sl = loop accs = f32(0.0) for i in 0..' + str(N) + ' do accs + sum(l0[i])')
    a('    `CONSISTENCY batch_sum={:.9e} loop_sum={:.9e}`->format<sb, sl>->println')
    a('    let (rb, tb) = timed(batch_leg, X)')
    a('    let (rl, tl) = timed(loop_leg, X)')
    a('    `WARM batch_ns {} loop_ns {}`->format<tb, tl>->println')
    a('    loop k2 = 0 for k in 0..' + str(K) + ' do {')
    a('        let (rbk, tbk) = timed(batch_leg, X)')
    a('        let (rlk, tlk) = timed(loop_leg, X)')
    a('        `BATCH_NS {} {}`->format<k + 1, tbk>->println')
    a('        `LOOP_NS {} {}`->format<k + 1, tlk>->println')
    a('        k2')
    a('    }')
    a('}')
    with open(out, 'w', encoding='utf-8') as f:
        f.write('\n'.join(L) + '\n')
    print('wrote', out, len('\n'.join(L)))


if __name__ == '__main__':
    main(sys.argv[1])


