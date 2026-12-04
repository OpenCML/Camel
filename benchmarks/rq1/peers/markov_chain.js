// Copyright (c) the OpenCML Organization
// SPDX-License-Identifier: MIT

// C0 markov chain, the Node peer: one chain of `steps` rounds over a real-valued distribution of
// `states` states, the same algorithm as `benchmarks/parallel/cases/markov_chain.cml`.
//
// The row's work segment is one run of `markovChain(states, steps)`, which answers the checksum the
// Camel program prints. The transition matrix is built inside the segment, as it is inside the Camel
// program's body: the build is `states` squared once, the rounds are `steps` times that. The numbers
// are the program's integer arithmetic and IEEE doubles in the same order, so the checksum agrees
// exactly. `states` and `steps` come from the matrix table's `bench_args`.

function buildMatrix(states) {
    const t = new Float64Array(states * states)
    for (let k = 0; k < states * states; k += 1) {
        const i = (k / states) | 0
        const j = k % states
        const base = 16.0 + (i * 7 + j * 13) % 5 - 2.0
        t[k] = base + (i % 2 === 0 ? 0.5 : -0.5)
    }
    return t
}

function nextState(p, t, states) {
    const q = new Float64Array(states)
    for (let j = 0; j < states; j += 1) {
        let sum = 0.0
        for (let i = 0; i < states; i += 1) {
            sum = sum + p[i] * t[i * states + j]
        }
        q[j] = sum
    }
    let total = 0.0
    for (let j = 0; j < states; j += 1) total = total + q[j]
    const scale = states / total
    const r = new Float64Array(states)
    for (let k = 0; k < states; k += 1) r[k] = q[k] * scale
    return r
}

function markovChain(states, steps) {
    const t = buildMatrix(states)
    let p = new Float64Array(states).fill(1.0)
    for (let s = 0; s < steps; s += 1) p = nextState(p, t, states)
    let checksum = 0
    for (let k = 0; k < states; k += 1) checksum = checksum + Math.trunc(p[k] * 1000000.0) * (k + 1)
    return checksum
}
