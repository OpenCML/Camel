// Copyright (c) the OpenCML Organization
// SPDX-License-Identifier: MIT

#pragma once

// Instantiate the same ordered binary64 operations on either side of the guard.
// The compensated product is a candidate, never a replacement for host pow on
// a pair of arguments whose final correction has different bits.
#define CAMEL_ADAM_CORRECTION(Qualifier, Add, Sub, Mul, Fma)                                       \
    struct TilesAdamPair {                                                                         \
        double hi, lo;                                                                             \
    };                                                                                             \
    Qualifier TilesAdamPair tiles_adam_product(TilesAdamPair a, TilesAdamPair b) {                 \
        const double product = Mul(a.hi, b.hi);                                                    \
        const double error =                                                                       \
            Add(Add(Fma(a.hi, b.hi, -product), Mul(a.hi, b.lo)), Mul(a.lo, b.hi));                 \
        const double hi   = Add(product, error);                                                   \
        const double tail = Sub(hi, product);                                                      \
        return {hi, Add(Sub(product, Sub(hi, tail)), Sub(error, tail))};                           \
    }                                                                                              \
    Qualifier double tiles_adam_correction(double beta, unsigned long long step) {                 \
        TilesAdamPair power{beta, 0.0};                                                            \
        TilesAdamPair result{1.0, 0.0};                                                            \
        while (step) {                                                                             \
            if (step & 1)                                                                          \
                result = tiles_adam_product(result, power);                                        \
            step >>= 1;                                                                            \
            if (step)                                                                              \
                power = tiles_adam_product(power, power);                                          \
        }                                                                                          \
        return Sub(1.0, Add(result.hi, result.lo));                                                \
    }
