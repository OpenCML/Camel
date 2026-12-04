// Copyright (c) the OpenCML Organization
// SPDX-License-Identifier: MIT

// C1 monte carlo, the handwritten-C++ peer: the estimate of pi from points in the unit square, the
// same algorithm as `benchmarks/rq1/matrix/c1_monte_carlo.cml`.
//
// The random numbers are the Camel library's own: Philox4x32-10 as `random.cml` uses it, with the key
// of seed 42, `fold` deriving the s-th stream and the i-th draw's two keys, and the 53-bit double
// `uniform`. The generator is integer-only and wraps at 32 and 64 bits, so every draw is the bit the
// library draws and the printed count agrees exactly. `streams` and `m` come from the matrix table's
// `bench_args`.

#include <cstdint>
#include <vector>

namespace {

using u32 = std::uint32_t;
using u64 = std::uint64_t;

constexpr u32 kM0 = 0xD2511F53u;
constexpr u32 kM1 = 0xCD9E8D57u;
constexpr u32 kW0 = 0x9E3779B9u;
constexpr u32 kW1 = 0xBB67AE85u;

// A 128-bit key as two int64 halves, read as unsigned bits.
struct Key {
    u64 hi;
    u64 lo;
};

struct Block {
    u32 word[4];
};

Block block(u64 key, u64 counter_lo, u64 counter_hi) {
    u32 c0 = static_cast<u32>(counter_lo);
    u32 c1 = static_cast<u32>(counter_lo >> 32);
    u32 c2 = static_cast<u32>(counter_hi);
    u32 c3 = static_cast<u32>(counter_hi >> 32);
    u32 k0 = static_cast<u32>(key);
    u32 k1 = static_cast<u32>(key >> 32);
    for (int round = 0; round < 10; round += 1) {
        const u64 p0 = static_cast<u64>(kM0) * c0;
        const u64 p1 = static_cast<u64>(kM1) * c2;
        const u32 hi0 = static_cast<u32>(p0 >> 32), lo0 = static_cast<u32>(p0);
        const u32 hi1 = static_cast<u32>(p1 >> 32), lo1 = static_cast<u32>(p1);
        c0 = hi1 ^ c1 ^ k0;
        c1 = lo1;
        c2 = hi0 ^ c3 ^ k1;
        c3 = lo0;
        k0 += kW0;
        k1 += kW1;
    }
    return Block{{c0, c1, c2, c3}};
}

Key derive(Key key, u64 counter) {
    const Block w = block(key.lo, key.hi, counter);
    return Key{
        (static_cast<u64>(w.word[0]) << 32) | w.word[1],
        (static_cast<u64>(w.word[2]) << 32) | w.word[3]};
}

Key key_of(u64 seed) { return Key{0, seed}; }

// The i-th key derived from k: the derived keys use the counters from -3 downwards, so they never
// share a word with a key's own draws.
Key fold(Key k, u64 index) { return derive(k, static_cast<u64>(-3) - index); }

// A double in [0, 1): the high 27 bits of word 0 and the high 26 bits of word 1, times 2^-53.
double uniform_of(Key k) {
    const Block w = block(k.lo, k.hi, 0);
    const u64 high = w.word[0] >> 5;
    const u64 low = w.word[1] >> 6;
    return static_cast<double>(high * 67108864ull + low) * 1.1102230246251565e-16;
}

int hit(Key k, int i) {
    const double x = uniform_of(fold(k, static_cast<u64>(2 * i)));
    const double y = uniform_of(fold(k, static_cast<u64>(2 * i + 1)));
    return x * x + y * y < 1.0 ? 1 : 0;
}

long long stream_hits(Key k, int m) {
    long long acc = 0;
    for (int i = 0; i < m; i += 1) {
        acc += hit(k, i);
    }
    return acc;
}

long long monte_carlo(int streams, int m) {
    const Key root = key_of(42);
    long long total = 0;
    for (int s = 0; s < streams; s += 1) {
        total += stream_hits(fold(root, static_cast<u64>(s)), m);
    }
    return total;
}

} // namespace

#ifdef PEER_STANDALONE_MAIN
#include <cstdio>
#include <cstdlib>

int main(int argc, char **argv) {
    const int streams = argc > 1 ? std::atoi(argv[1]) : 8;
    const int m = argc > 2 ? std::atoi(argv[2]) : 4000;
    std::printf("%lld\n", monte_carlo(streams, m));
    return 0;
}
#endif
