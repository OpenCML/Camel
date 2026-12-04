// Copyright (c) the OpenCML Organization
// SPDX-License-Identifier: MIT

// D2 image pipeline, the handwritten-C++ peer: the topology of `benchmarks/lenet/model.cml` with the
// constants of `benchmarks/cc/paper-data/image-pipeline.cml`, plain loops, no library.
//
// The steps, in the program's order and at its extents: a 28x28 scaled identity image (1/2 on the
// diagonal, -1/64 elsewhere) as an 8-image batch; conv 5x5 stride 1 pad 2, ReLU, 2x2 max pool; conv
// 5x5 stride 1 pad 0, ReLU, 2x2 max pool; NCHW flatten to 400; three linear layers with a ReLU
// between the first two. Every weight is one power of two per tensor and the input is a multiple of
// 1/64, so every product and sum is exact in f32 and the output's bits do not depend on the order a
// kernel accumulates them in, so the conv and pooling stages hash identically to the Camel run's. The
// three linear layers' sums do round: this file and the Camel run agree bit for bit (eb234003..., one
// f32 summation order) while the Node peer, which accumulates in double, and the NumPy peer, whose
// BLAS rounds in its own order, give 422b9fe5... and 5b252715... -- so the last layer's sha256 is a
// property of the accumulation order, not of the pipeline.
//
// `image_pipeline(steps)` runs `steps` passes over the one input, the segment the Camel program's
// `timed` call covers, and answers a checksum of the last pass's output (the driver's entry must
// answer a number); the standalone main below writes the same output's bytes so the sha256 can be
// taken outside.

#include <cstdint>
#include <vector>

namespace {

constexpr int kBatch = 8;
constexpr int kSize = 28;
constexpr int kClasses = 10;

constexpr float kConv1W = 0.03125f;
constexpr float kConv2W = 0.015625f;
constexpr float kFc1W = 0.001953125f;
constexpr float kFc2W = 0.0078125f;
constexpr float kFc3W = 0.03125f;

struct Tensor {
    std::vector<float> data;
    int n = 0, c = 0, h = 0, w = 0;
};

Tensor build_input() {
    Tensor x;
    x.n = kBatch;
    x.c = 1;
    x.h = kSize;
    x.w = kSize;
    x.data.assign(static_cast<std::size_t>(kBatch) * kSize * kSize, 0.0f);
    for (int b = 0; b < kBatch; b += 1) {
        for (int r = 0; r < kSize; r += 1) {
            for (int c = 0; c < kSize; c += 1) {
                x.data[static_cast<std::size_t>(b) * kSize * kSize + r * kSize + c] =
                    (r == c ? 0.5f : 0.0f) - 0.015625f;
            }
        }
    }
    return x;
}

// Cross-correlation, NCHW, stride 1, a constant weight per tensor, zero bias.
Tensor conv2d_constant(const Tensor &x, int out_channels, int kh, int kw, int pad, float weight) {
    const int oh = x.h + 2 * pad - kh + 1;
    const int ow = x.w + 2 * pad - kw + 1;
    Tensor out;
    out.n = x.n;
    out.c = out_channels;
    out.h = oh;
    out.w = ow;
    out.data.assign(static_cast<std::size_t>(x.n) * out_channels * oh * ow, 0.0f);
    for (int b = 0; b < x.n; b += 1) {
        for (int oc = 0; oc < out_channels; oc += 1) {
            for (int y = 0; y < oh; y += 1) {
                for (int ox = 0; ox < ow; ox += 1) {
                    float sum = 0.0f;
                    for (int ic = 0; ic < x.c; ic += 1) {
                        for (int i = 0; i < kh; i += 1) {
                            const int iy = y + i - pad;
                            if (iy < 0 || iy >= x.h) continue;
                            for (int j = 0; j < kw; j += 1) {
                                const int ix = ox + j - pad;
                                if (ix < 0 || ix >= x.w) continue;
                                sum = sum + x.data[((static_cast<std::size_t>(b) * x.c + ic) * x.h + iy) * x.w + ix] * weight;
                            }
                        }
                    }
                    out.data[((static_cast<std::size_t>(b) * out_channels + oc) * oh + y) * ow + ox] = sum;
                }
            }
        }
    }
    return out;
}

void relu_in_place(Tensor &t) {
    for (float &value : t.data) {
        if (value < 0.0f) value = 0.0f;
    }
}

// 2x2 max pool, stride 2, no padding.
Tensor max_pool2(const Tensor &t) {
    Tensor out;
    out.n = t.n;
    out.c = t.c;
    out.h = t.h >> 1;
    out.w = t.w >> 1;
    out.data.assign(static_cast<std::size_t>(out.n) * out.c * out.h * out.w, 0.0f);
    for (int b = 0; b < t.n; b += 1) {
        for (int ch = 0; ch < t.c; ch += 1) {
            for (int y = 0; y < out.h; y += 1) {
                for (int x = 0; x < out.w; x += 1) {
                    const std::size_t base =
                        (static_cast<std::size_t>(b) * t.c + ch) * t.h * t.w + static_cast<std::size_t>(2 * y) * t.w + 2 * x;
                    float m = t.data[base];
                    if (t.data[base + 1] > m) m = t.data[base + 1];
                    if (t.data[base + t.w] > m) m = t.data[base + t.w];
                    if (t.data[base + t.w + 1] > m) m = t.data[base + t.w + 1];
                    out.data[((static_cast<std::size_t>(b) * t.c + ch) * out.h + y) * out.w + x] = m;
                }
            }
        }
    }
    return out;
}

// A linear layer with a constant weight per tensor and zero bias, over a per-row flatten.
Tensor linear_constant(const Tensor &t, int in_features, int out_features, float weight, bool with_relu) {
    Tensor out;
    out.n = t.n;
    out.c = out_features;
    out.h = 1;
    out.w = 1;
    out.data.assign(static_cast<std::size_t>(t.n) * out_features, 0.0f);
    for (int r = 0; r < t.n; r += 1) {
        for (int o = 0; o < out_features; o += 1) {
            float sum = 0.0f;
            for (int i = 0; i < in_features; i += 1) {
                sum = sum + t.data[static_cast<std::size_t>(r) * in_features + i] * weight;
            }
            if (with_relu && sum < 0.0f) sum = 0.0f;
            out.data[static_cast<std::size_t>(r) * out_features + o] = sum;
        }
    }
    return out;
}

Tensor forward(const Tensor &x) {
    Tensor c1 = conv2d_constant(x, 6, 5, 5, 2, kConv1W);
    relu_in_place(c1);
    Tensor c1p = max_pool2(c1);
    Tensor c2 = conv2d_constant(c1p, 16, 5, 5, 0, kConv2W);
    relu_in_place(c2);
    Tensor c2p = max_pool2(c2);
    Tensor flat;
    flat.n = c2p.n;
    flat.c = c2p.c * c2p.h * c2p.w;
    flat.h = 1;
    flat.w = 1;
    flat.data = c2p.data;
    Tensor f1 = linear_constant(flat, flat.c, 120, kFc1W, true);
    Tensor f2 = linear_constant(f1, 120, 84, kFc2W, true);
    return linear_constant(f2, 84, kClasses, kFc3W, false);
}

// The conv path alone, flattened: the exact part of the pipeline, the one whose sha256 the identity
// check compares across implementations. The pipeline is stateless, so the last pass's conv output is
// the first pass's and `steps` is not read.
Tensor image_pipeline_conv_path(int steps) {
    (void)steps;
    const Tensor x = build_input();
    Tensor c1 = conv2d_constant(x, 6, 5, 5, 2, kConv1W);
    relu_in_place(c1);
    Tensor c1p = max_pool2(c1);
    Tensor c2 = conv2d_constant(c1p, 16, 5, 5, 0, kConv2W);
    relu_in_place(c2);
    return max_pool2(c2);
}

Tensor image_pipeline_output(int steps) {
    const Tensor x = build_input();
    Tensor y;
    y.n = kBatch;
    y.c = kClasses;
    y.h = 1;
    y.w = 1;
    y.data.assign(static_cast<std::size_t>(kBatch) * kClasses, 0.0f);
    for (int s = 0; s < steps; s += 1) {
        y = forward(x);
    }
    return y;
}

long long image_pipeline(int steps) {
    const Tensor y = image_pipeline_output(steps);
    // The entry the driver sums must read every value of the last pass's output; folding them with a
    // multiplier keeps the answer from cancelling, which a plain sum of signed values would.
    long long checksum = 0;
    for (std::size_t i = 0; i < y.data.size(); i += 1) {
        checksum = checksum * 31 + static_cast<long long>(y.data[i] * 1000000.0f);
    }
    return checksum;
}

} // namespace

#ifdef PEER_STANDALONE_MAIN
#include <cstdio>
#include <cstdlib>
#include <fstream>

int main(int argc, char **argv) {
    const int steps = argc > 1 ? std::atoi(argv[1]) : 64;
    const Tensor y = image_pipeline_output(steps);
    if (argc > 2) {
        std::ofstream file(argv[2], std::ios::binary);
        file.write(reinterpret_cast<const char *>(y.data.data()), static_cast<std::streamsize>(y.data.size() * sizeof(float)));
    }
    std::printf("%lld\n", image_pipeline(steps));
    return 0;
}
#endif
