// Copyright (c) the OpenCML Organization
// SPDX-License-Identifier: MIT

// C1 monte carlo, the Node peer: the estimate of pi from points in the unit square, the same
// algorithm as `benchmarks/rq1/matrix/c1_monte_carlo.cml`.
//
// The random numbers are the Camel library's own: Philox4x32-10 as `random.cml` uses it, with the key
// of seed 42, `fold` deriving the s-th stream and the i-th draw's two keys, and the 53-bit double
// `uniform`. The keys and counters are 64-bit values held in BigInt, and the rounds multiply 32-bit
// words by 32-bit words with 16-bit limbs so the products are exact in a double: every draw is the bit
// the library draws, and the count agrees exactly. `streams` and `m` come from the matrix table's
// `bench_args`.

const M0 = 0xD2511F53
const M1 = 0xCD9E8D57
const W0 = 0x9E3779B9
const W1 = 0xBB67AE85
const MASK64 = 0xFFFFFFFFFFFFFFFFn

// a * b as two 32-bit words, exact: a and b are unsigned 32-bit, and every 16-bit product and sum
// below stays under 2^53, so no rounding can reach a limb.
function mul32(a, b) {
    const aLo = a & 0xFFFF
    const aHi = a >>> 16
    const bLo = b & 0xFFFF
    const bHi = b >>> 16
    const p0 = aLo * bLo
    const p1 = aHi * bLo
    const p2 = aLo * bHi
    const p3 = aHi * bHi
    const middle = (p1 & 0xFFFF) + (p2 & 0xFFFF) + (p0 >>> 16)
    const lo = ((p0 & 0xFFFF) + ((middle & 0xFFFF) << 16)) >>> 0
    const hi = (p3 + (p1 >>> 16) + (p2 >>> 16) + (middle >>> 16)) >>> 0
    return [hi, lo]
}

// The four words of Philox4x32-10 for one 64-bit key and a 128-bit counter (two BigInt halves).
function block(key, counterLo, counterHi) {
    let c0 = Number(counterLo & 0xFFFFFFFFn)
    let c1 = Number((counterLo >> 32n) & 0xFFFFFFFFn)
    let c2 = Number(counterHi & 0xFFFFFFFFn)
    let c3 = Number((counterHi >> 32n) & 0xFFFFFFFFn)
    let k0 = Number(key & 0xFFFFFFFFn)
    let k1 = Number((key >> 32n) & 0xFFFFFFFFn)
    for (let round = 0; round < 10; round += 1) {
        const p0 = mul32(M0, c0)
        const p1 = mul32(M1, c2)
        const n0 = (p1[0] ^ c1 ^ k0) >>> 0
        const n1 = p1[1]
        const n2 = (p0[0] ^ c3 ^ k1) >>> 0
        const n3 = p0[1]
        c0 = n0
        c1 = n1
        c2 = n2
        c3 = n3
        k0 = (k0 + W0) >>> 0
        k1 = (k1 + W1) >>> 0
    }
    return [c0, c1, c2, c3]
}

// A key is a pair of BigInt halves, `{ hi, lo }` as in the library.
function derive(k, counter) {
    const w = block(k.lo, k.hi, counter & MASK64)
    return {
        hi: (BigInt(w[0]) << 32n) | BigInt(w[1]),
        lo: (BigInt(w[2]) << 32n) | BigInt(w[3])
    }
}

function keyOf(seed) {
    return { hi: 0n, lo: BigInt(seed) }
}

// The i-th key derived from k: the derived keys use the counters from -3 downwards.
function fold(k, index) {
    return derive(k, MASK64 - 2n - BigInt(index))
}

// A double in [0, 1): the high 27 bits of word 0 and the high 26 bits of word 1, times 2^-53.
function uniform(k) {
    const w = block(k.lo, k.hi, 0n)
    return ((w[0] >>> 5) * 67108864 + (w[1] >>> 6)) * 1.1102230246251565e-16
}

function hit(k, i) {
    const x = uniform(fold(k, 2 * i))
    const y = uniform(fold(k, 2 * i + 1))
    return x * x + y * y < 1.0 ? 1 : 0
}

function streamHits(k, m) {
    let acc = 0
    for (let i = 0; i < m; i += 1) acc = acc + hit(k, i)
    return acc
}

function monteCarlo(streams, m) {
    const root = keyOf(42)
    let total = 0
    for (let s = 0; s < streams; s += 1) total = total + streamHits(fold(root, s), m)
    return total
}
