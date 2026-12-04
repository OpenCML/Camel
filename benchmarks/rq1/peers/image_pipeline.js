// Copyright (c) the OpenCML Organization
// SPDX-License-Identifier: MIT

// D2 image pipeline, the Node peer: the topology of `benchmarks/lenet/model.cml` with the constants of
// `benchmarks/cc/paper-data/image-pipeline.cml`, plain loops over typed arrays, no library.
//
// The steps, in the program's order and at its extents: a 28x28 scaled identity image (1/2 on the
// diagonal, -1/64 elsewhere) as an 8-image batch; conv 5x5 stride 1 pad 2, ReLU, 2x2 max pool; conv
// 5x5 stride 1 pad 0, ReLU, 2x2 max pool; NCHW flatten to 400; three linear layers with a ReLU
// between the first two. Every weight is one power of two per tensor and the input is a multiple of
// 1/64, so the conv and pooling stages' sums are exact and hash identically to the Camel run's. The
// three linear layers' 400-, 120- and 84-term sums do round: this peer accumulates in double, so its
// last-layer sha256 is 422b9fe5..., where the Camel run and the handwritten C++ peer give eb234003...
// and the NumPy peer's BLAS gives 5b252715.... The three agree to 5.5e-07 relative; the last layer's
// sha256 is a property of the accumulation order, not of the pipeline.
//
// `imagePipeline(steps)` runs `steps` passes over the one input, which is the segment the Camel
// program's `timed` call covers, and answers the last pass's output. `steps` comes from the matrix
// table's `bench_args` (`steps=64`).

const BATCH = 8
const SIZE = 28
const CLASSES = 10

const CONV1_W = 0.03125
const CONV2_W = 0.015625
const FC1_W = 0.001953125
const FC2_W = 0.0078125
const FC3_W = 0.03125

// The one input: the scaled identity image, repeated over the batch.
function buildInput() {
    const x = new Float32Array(BATCH * SIZE * SIZE)
    for (let b = 0; b < BATCH; b += 1) {
        for (let r = 0; r < SIZE; r += 1) {
            for (let c = 0; c < SIZE; c += 1) {
                x[b * SIZE * SIZE + r * SIZE + c] = (r === c ? 0.5 : 0.0) - 0.015625
            }
        }
    }
    return x
}

// Cross-correlation, NCHW, stride 1, a constant weight per tensor, zero bias.
function conv2dConstant(x, n, c, h, w, outChannels, kh, kw, pad, weight) {
    const oh = h + 2 * pad - kh + 1
    const ow = w + 2 * pad - kw + 1
    const out = new Float32Array(n * outChannels * oh * ow)
    for (let b = 0; b < n; b += 1) {
        for (let oc = 0; oc < outChannels; oc += 1) {
            for (let y = 0; y < oh; y += 1) {
                for (let ox = 0; ox < ow; ox += 1) {
                    let sum = 0.0
                    for (let ic = 0; ic < c; ic += 1) {
                        for (let i = 0; i < kh; i += 1) {
                            const iy = y + i - pad
                            if (iy < 0 || iy >= h) continue
                            for (let j = 0; j < kw; j += 1) {
                                const ix = ox + j - pad
                                if (ix < 0 || ix >= w) continue
                                sum = sum + x[((b * c + ic) * h + iy) * w + ix] * weight
                            }
                        }
                    }
                    out[((b * outChannels + oc) * oh + y) * ow + ox] = sum
                }
            }
        }
    }
    return { data: out, n, c: outChannels, h: oh, w: ow }
}

function relu(t) {
    for (let i = 0; i < t.data.length; i += 1) {
        if (t.data[i] < 0.0) t.data[i] = 0.0
    }
    return t
}

// 2x2 max pool, stride 2, no padding: [n, c, h, w] -> [n, c, h/2, w/2].
function maxPool2(t) {
    const { n, c, h, w } = t
    const oh = h >> 1
    const ow = w >> 1
    const out = new Float32Array(n * c * oh * ow)
    for (let b = 0; b < n; b += 1) {
        for (let ch = 0; ch < c; ch += 1) {
            for (let y = 0; y < oh; y += 1) {
                for (let x = 0; x < ow; x += 1) {
                    const base = ((b * c + ch) * h + 2 * y) * w + 2 * x
                    let m = t.data[base]
                    if (t.data[base + 1] > m) m = t.data[base + 1]
                    if (t.data[base + w] > m) m = t.data[base + w]
                    if (t.data[base + w + 1] > m) m = t.data[base + w + 1]
                    out[((b * c + ch) * oh + y) * ow + x] = m
                }
            }
        }
    }
    return { data: out, n, c, h: oh, w: ow }
}

// A linear layer with a constant weight per tensor, zero bias, over a NCHW flatten per row.
function linear(t, inFeatures, outFeatures, weight, withRelu) {
    const rows = t.n
    const out = new Float32Array(rows * outFeatures)
    for (let r = 0; r < rows; r += 1) {
        for (let o = 0; o < outFeatures; o += 1) {
            let sum = 0.0
            for (let i = 0; i < inFeatures; i += 1) sum = sum + t.data[r * inFeatures + i] * weight
            if (withRelu && sum < 0.0) sum = 0.0
            out[r * outFeatures + o] = sum
        }
    }
    return { data: out, n: rows, c: outFeatures, h: 1, w: 1 }
}

function forward(x) {
    const c1 = maxPool2(relu(conv2dConstant(x, BATCH, 1, SIZE, SIZE, 6, 5, 5, 2, CONV1_W)))
    const c2 = maxPool2(relu(conv2dConstant(c1.data, BATCH, 6, 14, 14, 16, 5, 5, 0, CONV2_W)))
    const flat = { data: c2.data, n: BATCH, c: c2.c * c2.h * c2.w, h: 1, w: 1 }
    const f1 = linear(flat, flat.c, 120, FC1_W, true)
    const f2 = linear(f1, 120, 84, FC2_W, true)
    return linear(f2, 84, CLASSES, FC3_W, false)
}

// The conv path alone, flattened: the exact part of the pipeline, the one whose sha256 the identity
// check compares across implementations. The pipeline is stateless, so the last pass's conv output is
// the first pass's.
function imagePipelineConvPath(_steps) {
    const x = buildInput()
    const c1 = maxPool2(relu(conv2dConstant(x, BATCH, 1, SIZE, SIZE, 6, 5, 5, 2, CONV1_W)))
    const c2 = maxPool2(relu(conv2dConstant(c1.data, BATCH, 6, 14, 14, 16, 5, 5, 0, CONV2_W)))
    return c2.data
}

function imagePipeline(steps) {
    const x = buildInput()
    let y = new Float32Array(BATCH * CLASSES)
    for (let s = 0; s < steps; s += 1) y = forward(x).data
    return y
}
