// Copyright (c) the OpenCML Organization
// SPDX-License-Identifier: MIT

#include "operators.h"
#include "camel/core/context/context_fwd.h"
#include "camel/core/error/runtime.h"
#include "camel/core/operator.h"
#include "camel/core/rtdata/struct.h"
#include "camel/core/type/composite/array.h"
#include "camel/utils/philox.h"
#include "camel/utils/type.h"

#include "../tensor/dtype.h"
#include "../tensor/interop.h"
#include "../tensor/ops/support.h"
#include "../tensor/tensor.h"

#include <algorithm>
#include <cmath>
#include <vector>
#include <mutex>
#include <numbers>

namespace mm = camel::core::mm;
using namespace camel::core::error;
using namespace camel::core::context;
using namespace camel::core::rtdata;
namespace philox = camel::utils::philox;

// The random module: the one keyed primitive, the two operators of the global stream, and the
// kernels of the whole-array draws. Everything else of the module is Camel (stdlib/random.cml).
std::unordered_map<std::string, operator_t> getRandomOpsMap() {
    return {
        {"seed", __rand_seed__},
        {"next_key", __rand_next_key__},
        {"philox", __rand_philox__},
        {"uniform_array", __rand_uniform_array__},
        {"normal_array", __rand_normal_array__},
        {"shuffle_i", __rand_shuffle_i__},
        {"shuffle_l", __rand_shuffle_l__},
        {"shuffle_f", __rand_shuffle_f__},
        {"shuffle_d", __rand_shuffle_d__},
    };
}

namespace {

/// A Key struct value: `{ hi, lo }` in the canonical field order (key.h).
Struct *makeKey(const philox::Key &key) {
    Struct *value =
        Struct::createAt(std::source_location::current(), 2, camel::rt::detail::valueAllocator());
    value->set<Int64>(0, static_cast<Int64>(key.hi));
    value->set<Int64>(1, static_cast<Int64>(key.lo));
    return value;
}

philox::Key readKey(const Struct *value) {
    return philox::Key{
        static_cast<philox::u64>(value->get<Int64>(0)),
        static_cast<philox::u64>(value->get<Int64>(1))};
}

/// The four words of the block for a key and a 64-bit counter: the key's low half is the Philox
/// key, its high half and the counter are the 128-bit counter (the counter is the high word).
philox::Block blockOf(const philox::Key &key, philox::u64 counter) {
    return philox::detail::block(key.lo, key.hi, counter);
}

/// The key derived from `key` at `counter`: the words packed two by two, high word first. The
/// Camel `derive` of stdlib/random.cml writes the same packing with `pack`.
philox::Key deriveKey(const philox::Key &key, philox::u64 counter) {
    const philox::Block w = blockOf(key, counter);
    return philox::Key{
        (static_cast<philox::u64>(w.word[0]) << 32) | w.word[1],
        (static_cast<philox::u64>(w.word[2]) << 32) | w.word[3]};
}

/// The i-th key derived from `key` (the Camel `fold_in`): the derived keys use the counters from -3
/// downwards, so they never share a word with a key's own draws, which count up from 0.
philox::Key foldKey(const philox::Key &key, philox::u64 index) {
    return deriveKey(key, static_cast<philox::u64>(-3) - index);
}

/// The global stream: the key `seed` set (the default is the key of seed 0) and the number of
/// keys taken from it. `next_key` is `fold_in(key, taken)`, so the stream is the sequence of the
/// keys the keyed `fold_in` gives.
struct Stream {
    std::mutex lock;
    philox::Key key{0, 0};
    philox::u64 taken = 0;
};

Stream &stream() {
    static Stream instance;
    return instance;
}

/// The uniform draw of `T` from the words of counter 0 of a key: 53 bits for f64, 24 for f32, 11
/// for f16 and 8 for bf16, the same bits as the scalar `uniform` of the Camel module.
template <typename T> double uniformBits(const philox::Block &w) {
    if constexpr (std::is_same_v<T, double>) {
        const philox::u64 high = w.word[0] >> 5, low = w.word[1] >> 6;
        return static_cast<double>(high * 67108864ull + low) * 1.1102230246251565e-16;
    } else if constexpr (std::is_same_v<T, float>) {
        return static_cast<double>(w.word[0] >> 8) * 5.9604644775390625e-8;
    } else if constexpr (std::is_same_v<T, Float16>) {
        return static_cast<double>(w.word[0] >> 21) * 0.00048828125;
    } else {
        return static_cast<double>(w.word[0] >> 24) * 0.00390625;
    }
}

/// A float of 53 bits from counter `counter` of `key`.
double uniform53(const philox::Key &key, philox::u64 counter) {
    return uniformBits<double>(blockOf(key, counter));
}

/// The standard normal value of a key: Box-Muller on two 53-bit uniforms, rounded once into T.
double normalOf(const philox::Key &key) {
    const double u = 1.0 - uniform53(key, 0);
    const double v = uniform53(key, 1);
    return std::sqrt(-2.0 * std::log(u)) * std::cos(2.0 * std::numbers::pi * v);
}

camel::core::type::TypeCode elementCodeOf(ArgsView &norm) {
    const auto *result =
        tt::as_ptr<camel::core::type::ArrayType>(norm.resultType());
    return result->elemType()->code();
}

[[noreturn]] void refuseElement(const char *op) {
    throwRuntimeFault(
        RuntimeDiag::OperandTypeUnsupported,
        op,
        "the element type of a whole-array draw is f64, f32, f16 or bf16");
}

/// Fills a tensor of `dtype` and `shape` with `value(i)` for element i, rounded into the element
/// type once.
template <typename Value>
::Array *drawArray(
    camel::core::type::TypeCode dtype, std::span<const int64_t> shape, const char *op,
    Value &&value) {
    namespace tn = camel::tensor;
    ::Array *out         = tn::createTensor(dtype, shape, tn::ops::resultAllocator());
    const uint64_t count = out->numel();
    const auto fill      = [&]<typename T>() {
        T *values = out->dataAs<T>();
        for (uint64_t i = 0; i < count; ++i) {
            values[i] = T(value.template operator()<T>(i));
        }
    };
    switch (dtype) {
    case camel::core::type::TypeCode::Float64:
        fill.template operator()<double>();
        break;
    case camel::core::type::TypeCode::Float32:
        fill.template operator()<float>();
        break;
    case camel::core::type::TypeCode::Float16:
        fill.template operator()<Float16>();
        break;
    case camel::core::type::TypeCode::BFloat16:
        fill.template operator()<BFloat16>();
        break;
    default:
        refuseElement(op);
    }
    return out;
}

namespace {

/// Orders `positions` by their draws: `(draw, position)` ascending, the total order the shuffle
/// body states as `(value < value) || (value == value && position < position)`. One pass per 8 bits
/// of the draw, the buckets distributed in place (`draws` and `positions` moved together); a bucket
/// of at most `kRadixLeaf` entries is finished by an insertion sort on the same total order, which
/// is cheaper than another 256-way pass.
void radixDrawsByPosition(uint64_t *draws, uint32_t *positions, size_t lo, size_t hi, int shift) {
    const size_t count = hi - lo;
    if (count < 2) {
        return;
    }
    constexpr size_t kRadixLeaf = 24;
    if (shift < 0 || count <= kRadixLeaf) {
        for (size_t i = lo + 1; i < hi; ++i) {
            const uint64_t draw     = draws[i];
            const uint32_t position = positions[i];
            size_t j                = i;
            while (j > lo &&
                   (draws[j - 1] > draw || (draws[j - 1] == draw && positions[j - 1] > position))) {
                draws[j]     = draws[j - 1];
                positions[j] = positions[j - 1];
                --j;
            }
            draws[j]     = draw;
            positions[j] = position;
        }
        return;
    }
    uint32_t bucket[256] = {};
    for (size_t i = lo; i < hi; ++i) {
        ++bucket[(draws[i] >> shift) & 0xFF];
    }
    size_t begin[257];
    begin[0] = lo;
    for (size_t d = 0; d < 256; ++d) {
        begin[d + 1] = begin[d] + bucket[d];
    }
    size_t next[256];
    for (size_t d = 0; d < 256; ++d) {
        next[d] = begin[d];
    }
    // The distribution of the counting sort, in place: each entry is carried to the bucket its
    // digit names and the entry that stood there is carried on, until one belongs to the bucket
    // being filled.
    for (size_t d = 0; d < 256; ++d) {
        while (next[d] < begin[d + 1]) {
            uint64_t draw     = draws[next[d]];
            uint32_t position = positions[next[d]];
            size_t home       = (draw >> shift) & 0xFF;
            while (home != d) {
                std::swap(draws[next[home]], draw);
                std::swap(positions[next[home]], position);
                ++next[home];
                home = (draw >> shift) & 0xFF;
            }
            draws[next[d]]     = draw;
            positions[next[d]] = position;
            ++next[d];
        }
    }
    for (size_t d = 0; d < 256; ++d) {
        if (bucket[d] > 1) {
            radixDrawsByPosition(draws, positions, begin[d], begin[d + 1], shift - 8);
        }
    }
}

} // namespace

/// `xs->shuffle<k>` for an array of numbers: `xs[permutation(k, len(xs))]`, with the permutation
/// the positions ordered by one uniform draw each, the f64 `uniform` of the key folded with the
/// position, ties in position order (stdlib/random.cml). The draws are made as the whole-array
/// draw makes them and ordered together with their positions by `radixDrawsByPosition`, and the
/// elements are written straight to the result, so the permutation and the array of draws are never
/// built as the body builds them: the result is the body's bit for bit, with 12 bytes of working
/// memory for each element in place of 40, and the order made in radix passes over the bits of a
/// draw rather than in comparisons.
template <typename T> slot_t shuffleOf(ArgsView &with, ArgsView &norm) {
    const philox::Key key = readKey(with.get<Struct *>(0));
    ::Array *xs           = norm.get<::Array *>(0);
    const auto *arrType   = tt::as_ptr<camel::core::type::ArrayType>(norm.type(0));
    const size_t n        = xs->size();
    ::Array *out          = ::Array::createAt(
        std::source_location::current(),
        camel::rt::detail::valueAllocator(),
        arrType,
        n);
    if (n == 0) {
        return toSlot(out);
    }
    const T *from = xs->dataAs<T>();
    T *to         = out->dataAs<T>();
    if (n > static_cast<size_t>(0xFFFFFFFFull)) {
        // A position is 32 bits in the radix path; an array that large keeps the comparison sort.
        struct Draw {
            double value;
            philox::u64 position;
        };
        std::vector<Draw> draws(n);
        for (size_t i = 0; i < n; ++i) {
            draws[i] = {uniformBits<double>(blockOf(foldKey(key, i), 0)), i};
        }
        std::sort(draws.begin(), draws.end(), [](const Draw &a, const Draw &b) {
            return a.value < b.value || (a.value == b.value && a.position < b.position);
        });
        for (size_t i = 0; i < n; ++i) {
            to[i] = from[draws[i].position];
        }
        return toSlot(out);
    }
    // A draw is the 53-bit integer `uniformBits<double>` makes (`high * 2^26 + low` times 2^-53),
    // so ordering draws by that integer is ordering them by the values the body orders, and two
    // draws are equal exactly when their integers are.
    std::vector<uint64_t> draws(n);
    std::vector<uint32_t> positions(n);
    for (size_t i = 0; i < n; ++i) {
        const philox::Block w = blockOf(foldKey(key, i), 0);
        draws[i]              = (w.word[0] >> 5) * 67108864ull + (w.word[1] >> 6);
        positions[i]          = static_cast<uint32_t>(i);
    }
    // 53 bits: the most significant digit is bits 48..55.
    radixDrawsByPosition(draws.data(), positions.data(), 0, n, 48);
    for (size_t i = 0; i < n; ++i) {
        to[i] = from[positions[i]];
    }
    return toSlot(out);
}

} // namespace

slot_t __rand_seed__(ArgsView &with, ArgsView &norm, Context &ctx) {
    Stream &s = stream();
    std::lock_guard guard(s.lock);
    s.key   = philox::Key{0, static_cast<philox::u64>(norm.get<Int64>(0))};
    s.taken = 0;
    return NullSlot;
}

slot_t __rand_next_key__(ArgsView &with, ArgsView &norm, Context &ctx) {
    Stream &s = stream();
    philox::Key next;
    {
        std::lock_guard guard(s.lock);
        next = foldKey(s.key, s.taken++);
    }
    return toSlot(makeKey(next));
}

slot_t __rand_philox__(ArgsView &with, ArgsView &norm, Context &ctx) {
    const philox::Key key = readKey(norm.get<Struct *>(0));
    const philox::Block w = blockOf(key, static_cast<philox::u64>(norm.get<Int64>(1)));
    Array *result         = Array::createAt(
        std::source_location::current(),
        camel::rt::detail::valueAllocator(),
        camel::core::type::ArrayType::create(camel::core::type::Type::Int64()),
        4);
    for (size_t i = 0; i < 4; ++i) {
        result->set<Int64>(i, static_cast<Int64>(w.word[i]));
    }
    return toSlot(result);
}

slot_t __rand_uniform_array__(ArgsView &with, ArgsView &norm, Context &ctx) {
    namespace tn = camel::tensor;
    return tn::ops::runKernel("rand.uniform_array", [&] {
        const philox::Key key = readKey(norm.get<Struct *>(0));
        const tn::Shape shape = tn::parseShapeArray(with.get<::Array *>(0), with.type(0));
        ::Array *out          = drawArray(
            elementCodeOf(norm),
            shape,
            "rand.uniform_array",
            [&]<typename T>(uint64_t i) {
                return uniformBits<T>(blockOf(foldKey(key, i), 0));
            });
        return tn::ops::wrap(norm.resultType(), tn::Tensor(out));
    });
}

slot_t __rand_normal_array__(ArgsView &with, ArgsView &norm, Context &ctx) {
    namespace tn = camel::tensor;
    return tn::ops::runKernel("rand.normal_array", [&] {
        const philox::Key key = readKey(norm.get<Struct *>(0));
        const tn::Shape shape = tn::parseShapeArray(with.get<::Array *>(0), with.type(0));
        ::Array *out          = drawArray(
            elementCodeOf(norm),
            shape,
            "rand.normal_array",
            [&]<typename T>(uint64_t i) { return normalOf(foldKey(key, i)); });
        return tn::ops::wrap(norm.resultType(), tn::Tensor(out));
    });
}

slot_t __rand_shuffle_i__(ArgsView &with, ArgsView &norm, Context &) {
    return shuffleOf<Int32>(with, norm);
}
slot_t __rand_shuffle_l__(ArgsView &with, ArgsView &norm, Context &) {
    return shuffleOf<Int64>(with, norm);
}
slot_t __rand_shuffle_f__(ArgsView &with, ArgsView &norm, Context &) {
    return shuffleOf<Float32>(with, norm);
}
slot_t __rand_shuffle_d__(ArgsView &with, ArgsView &norm, Context &) {
    return shuffleOf<Float64>(with, norm);
}
