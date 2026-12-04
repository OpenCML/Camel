// Copyright (c) the OpenCML Organization
// SPDX-License-Identifier: MIT

// C2 mandelbrot rows, the Node peer: the computation of B1 with the rows as a loop, the same
// algorithm as `benchmarks/rq1/matrix/c2_mandelbrot_rows.cml`.
//
// The work segment is one sweep, `sweepSums(size)`, which answers the xor the Camel program prints.
// The escape count, the per-row byte packing and the xor of the row sums are the Camel program's,
// operation for operation, in doubles, so the number agrees exactly. `size` comes from the matrix
// table's `bench_args`.

function escapes(cr, ci) {
    let z = 0
    let zrzr = 0.0
    let zi = 0.0
    let zizi = 0.0
    let esc = 0
    while (esc === 0 && z < 50) {
        const zr = zrzr - zizi + cr
        const nzi = 2.0 * zr * zi + ci
        const nzrzr = zr * zr
        const nzizi = nzi * nzi
        zrzr = nzrzr
        zi = nzi
        zizi = nzizi
        z += 1
        esc = nzrzr + nzizi > 4.0 ? 1 : 0
    }
    return esc
}

function rowSum(y, size) {
    const ci = (2.0 * y) / size - 1.0
    let x = 0
    let acc = 0
    let bits = 0
    let sum = 0
    while (x < size) {
        const cr = (2.0 * x) / size - 1.5
        const a = acc * 2 + escapes(cr, ci)
        const b = bits + 1
        if (b === 8) {
            sum = sum ^ a
            acc = 0
            bits = 0
        } else if (x === size - 1) {
            sum = sum ^ (a * 2 ** (8 - b))
            acc = 0
            bits = 0
        } else {
            acc = a
            bits = b
        }
        x += 1
    }
    return sum
}

function sweepSums(size) {
    let total = 0
    for (let y = 0; y < size; y += 1) total = total ^ rowSum(y, size)
    return total
}
