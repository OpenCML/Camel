// Copyright (c) the OpenCML Organization
// SPDX-License-Identifier: MIT

#include "struct.h"
#include "camel/core/context/context.h"
#include "camel/core/derivative.h"
#include "camel/core/error/diagnostics/messages/semantic.h"
#include "camel/core/error/runtime.h"
#include "camel/core/operator.h"
#include "camel/core/rt/make.h"
#include "camel/core/rtdata/axis.h"
#include "camel/core/rtdata/bytes.h"
#include "camel/core/rtdata/fill.h"
#include "camel/core/rtdata/foreign.h"
#include "camel/core/rtdata/tagged.h"
#include "camel/core/slice.h"
#include "camel/core/type/composite/array.h"
#include "camel/core/type/composite/struct.h"
#include "camel/core/type/composite/tuple.h"
#include "camel/execute/executor.h"
#include "camel/runtime/graph.h"
#include "camel/utils/assert.h"
#include "camel/utils/type.h"
#include "camel/utils/utf8.h"
#include "ops.h"
#include <format>
#include <optional>
#include <source_location>
#include <vector>

namespace mm = camel::core::mm;
using namespace camel::core::error;
using namespace camel::core::context;
using namespace camel::core::rtdata;
using namespace camel::core::type;

slot_t __len_str__(ArgsView &with, ArgsView &norm, Context &ctx) {
    String *s = norm.get<String *>(0);
    // Code points, not bytes (design principles 14.5).
    return rtdata::toSlot(static_cast<Int64>(camel::utf8::count(s->view())));
}

slot_t __iter_str__(ArgsView &with, ArgsView &norm, Context &ctx) {
    // The elements of a string are its code points, each one a one-character string, exactly
    // as `s[i]` gives them (design principles 14.5). `for c in s` takes them in order.
    String *s                   = norm.get<String *>(0);
    const std::string_view text = s != nullptr ? s->view() : std::string_view();
    auto *arrayType             = ArrayType::create(Type::String());
    Array *result               = Array::createAt(
        std::source_location::current(),
        camel::rt::detail::valueAllocator(),
        arrayType,
        camel::utf8::count(text));
    size_t at     = 0;
    size_t index  = 0;
    while (at < text.size()) {
        const size_t start = at;
        (void)camel::utf8::decodeOne(text, at);
        result->set<String *>(
            index++,
            String::fromAt(
                std::source_location::current(),
                text.substr(start, at - start),
                camel::rt::detail::valueAllocator()),
            arrayType);
    }
    return rtdata::toSlot(result);
}

slot_t __len_arr__(ArgsView &with, ArgsView &norm, Context &ctx) {
    Array *arr = norm.arrayValue(0);
    return rtdata::toSlot(static_cast<Int64>(arr->size()));
}

// ---- `extent_of::<A>()`: the shape a type writes down ----
//
// A transposition is the adjoint of a linear map, and the adjoint is a function of the cotangent
// and of the **shape of the map's domain** -- the cotangent alone does not say how many positions
// the parameter has (`:op/idx_arr`'s law spreads one cotangent over the array it was read from).
// The shape is a fact the parameter's type may write down (`func pick(x: float[3])`), and until
// this builtin there was no way to read that fact as a value: a law can name the operand's value
// and nothing of its type, and the value of a parameter whose cotangent is what the transposed
// function takes is a value nobody has.
//
// So the language gets one function whose answer is a fact of its **type argument** and of nothing
// else: `extent_of::<float[2, 3]>()` is `[2, 3]`, an `int[]`. The extents are the type's own, one
// level: `float[2][3]` is an array of arrays (three `float[2]` values), so it answers `[3]` -- the
// list `shape` answers for a value of that type -- and `[2, 3]` is what the rank-2 `float[2, 3]`
// answers; the element type's extent is the question `extent_of::<float[2]>()` answers. A type
// that leaves an extent open
// answers nothing and is refused where the call is instantiated (`extentOfResolver`), which is the
// same rule `statedExtentsOf` (camel/core/type/composite/array.h) spells for every other reader.
//
// The value is settled where the call is built, not where it runs: an OPER node carries the
// instantiated type of the call, never the type argument it was written with, so nothing at run
// time still says which type the extents belong to. A reader that has the type -- the transposition
// walk -- asks `statedExtentsOf` directly
// (`modules/transforms/transpose/signature.cpp#statedExtentsNodeOf`).
//
// So this operator has no kernel, and deliberately not one that would only throw. The rule accepts
// a call only when the type argument states every extent (`resolveForCall`), and every accepted
// call is settled from that same `statedExtentsOf` before a node is made (`valueFromTypeArgs`, from
// `Builder::visitLinkNode` and `Builder::functionValueOf`), so no path builds an OPER node of this
// operator for a run to execute. A kernel here would answer every such run with
// `RuntimeDiag::PassInternalError` -- a compiler's defect reported as the program's fault -- and
// nothing could reach it.

namespace {

/// The `int[]` an extents value is: `extent_of` answers this type and nothing else.
ArrayType *extentsArrayType() { return ArrayType::create(Type::Int64()); }

/// The extents `type` states, as the `int[]` a program reads -- or nullptr when the type states
/// none. Both readers go through `statedExtentsOf`, so the builtin and the transposition walk
/// cannot disagree about which types have a shape.
Array *extentsValueOf(Type *type) {
    const std::optional<std::vector<int64_t>> extents = statedExtentsOf(type);
    if (!extents.has_value()) {
        return nullptr;
    }
    Array *stated = Array::createAt(
        std::source_location::current(),
        camel::rt::detail::valueAllocator(),
        extentsArrayType(),
        extents->size());
    if (stated == nullptr) {
        return nullptr;
    }
    for (size_t at = 0; at < extents->size(); ++at) {
        stated->set<rtdata::Int64>(at, static_cast<rtdata::Int64>((*extents)[at]));
    }
    return stated;
}

/// Which position of `type` is the one without a number, said in the words the refusal uses: the
/// answer names a **position**, because the repair it prescribes ("write the extents in the type")
/// is written at one. `float[..]` (`float[...]`) states no rank at all, and the position it leaves
/// open is the first one; `float[2, ?]` states two and leaves its second open; `float[]`
/// (`float[?]`) leaves its only one. A position whose extent is an expression over names nothing
/// binds is that position too: what it lacks is a number, not an index.
std::string openPositionText(Type *type) {
    const ArrayType *array = asArrayType(type);
    if (array == nullptr) {
        return "it is not an array type, so it has no position whose length could be read";
    }
    if (array->anyRank()) {
        return std::format(
            "position {} is open: `..` states no dimension there, so no position has a length to "
            "read",
            array->rank());
    }
    const std::span<const ExtentForm> written = array->extents();
    for (size_t at = 0; at < written.size(); ++at) {
        if (!written[at].evaluate({}).has_value()) {
            return std::format("position {} is open: it has no number written in it", at);
        }
    }
    return "it states no extents at all";
}

/// `extent_of::<A>()`: the call's type argument is the whole question, so the rule reads it and
/// nothing else. It takes no ordinary arguments and no `with` arguments (a call that writes any is
/// not this function), and it answers `int[]` whenever `A` is an array type whose extents are all
/// written down -- `statedExtentsOf` is the answer, so the builtin and the transposition walk
/// cannot disagree about which types have a shape.
///
/// The answer is this rule's `valueFromTypeArgs` as well as its result type: a call of it reads no
/// operand, and nothing in the graph or at run time could state the type argument it was written
/// with, so the value is made where the call is instantiated -- and where the name is used as a
/// value, as a function of no parameters that gives it (`Builder::settledAnswerOf`,
/// `Builder::answerValueGraphOf`).
///
/// This declaration is all that a builtin of its kind adds, and it is not a case the builder
/// knows: a rule whose value is a fact of its type arguments is one the builder asks every rule
/// (`FuncTypeResolver::valueFromTypeArgs`), and a second builtin of that kind needs its answer
/// computed and no branch anywhere else. `extent_of` is the language's one such builtin today.
class ExtentOfResolver final : public camel::core::type::FuncTypeResolver {
  public:
    /// A call with no type argument says nothing about a type, and this function answers about the
    /// type it is given: `nullopt` here is "this is not a call of `extent_of`", not a diagnostic.
    std::optional<FunctionType *>
    resolve(const type_vec_t &with, const type_vec_t &norm) const override {
        (void)with;
        (void)norm;
        return std::nullopt;
    }

    std::optional<FunctionType *> resolveForCall(
        const type_vec_t &types, Type *expectedResult, const type_vec_t &with,
        const type_vec_t &norm, static_args_t normStatics) const override {
        (void)expectedResult;
        (void)normStatics;
        if (!with.empty() || !norm.empty() || types.size() != 1 || types.front() == nullptr) {
            return std::nullopt;
        }
        if (!statedExtentsOf(types.front()).has_value()) {
            return std::nullopt;
        }
        return FunctionType::create(
            camel::core::type::param_init_list_t{},
            camel::core::type::param_init_list_t{},
            extentsArrayType());
    }

    /// The answer itself, for the two places a call of this rule can be settled: the call
    /// (`Builder::visitLinkNode`) and the name used as a value (`Builder::functionValueOf`). It is
    /// the same `int[]` `resolveForCall` promises, made from the same `statedExtentsOf`, so a
    /// settled call and a refusing one can never disagree about a type.
    std::optional<slot_t> valueFromTypeArgs(const type_vec_t &types) const override {
        if (types.size() != 1 || types.front() == nullptr) {
            return std::nullopt;
        }
        if (Array *extents = extentsValueOf(types.front()); extents != nullptr) {
            return rtdata::toSlot<Array *>(extents);
        }
        return std::nullopt;
    }

    std::optional<Rejection> explainCallRejection(
        const type_vec_t &types, Type *expectedResult, const type_vec_t &with,
        const type_vec_t &norm, static_args_t normStatics) const override {
        (void)expectedResult;
        (void)normStatics;
        if (!with.empty() || !norm.empty() || types.size() != 1 || types.front() == nullptr) {
            return std::nullopt;
        }
        return Rejection{
            std::string("the type it is instantiated at is '") + types.front()->toString() +
                "', and " + openPositionText(types.front()),
            std::nullopt,
            {}};
    }

    /// The sentence a reader is handed. It is the shape rule of the language stated where the call
    /// is written, the way `TransposeNeedsParameterShape` states it where the transposition is
    /// built: what to write instead is in the declaration, so the message names the type and says
    /// which declaration to edit.
    std::optional<camel::core::error::SemanticDiag> rejectionDiag() const override {
        return camel::core::error::SemanticDiag::ExtentOfNeedsStatedShape;
    }

    std::string signature() const override { return "<A> () => int[]"; }
};

} // namespace

std::shared_ptr<camel::core::type::FuncTypeResolver> extentOfResolver() {
    return std::make_shared<ExtentOfResolver>();
}

slot_t __zip__(ArgsView &with, ArgsView &norm, Context &ctx) {
    // Two or more arrays (the resolver refuses fewer); the result type is an array of tuples
    // with one element per array. With three arrays the tuples are built with three
    // elements, matching the type: dropping the third array would make `.2` read
    // past the tuple. The arrays are paired by position and the pairing ends with the shortest
    // of them: what a longer array has past the shortest has no partner, so it is not in the
    // result, and a difference in length is not a fault.
    const size_t arity = norm.size();
    std::vector<Array *> arrays;
    std::vector<Type *> elemTypes;
    arrays.reserve(arity);
    elemTypes.reserve(arity);
    for (size_t k = 0; k < arity; ++k) {
        arrays.push_back(norm.get<Array *>(k));
        elemTypes.push_back(tt::as_ptr<ArrayType>(norm.type(k))->elemType());
    }
    auto *tupleType  = TupleType::create(std::move(elemTypes));
    auto *resultType = ArrayType::create(tupleType);

    const size_t n = [&] {
        size_t shortest = arrays[0]->size();
        for (size_t k = 1; k < arity; ++k) {
            shortest = std::min(shortest, arrays[k]->size());
        }
        return shortest;
    }();

    Array *result =
        Array::createAt(std::source_location::current(), camel::rt::detail::valueAllocator(), n);
    for (size_t i = 0; i < n; ++i) {
        Tuple *t = Tuple::createAt(
            std::source_location::current(),
            arity,
            camel::rt::detail::valueAllocator());
        for (size_t k = 0; k < arity; ++k) {
            t->set<slot_t>(k, arrays[k]->get<slot_t>(i), tupleType);
        }
        result->set<rtdata::Object *>(i, t, resultType);
    }
    return rtdata::toSlot(result);
}

namespace {

/// The step a walk needs: a step of 0 names no sequence at all, whatever its two ends are, so the
/// value form, the array the compiler builds from a step and the walk that reads an interval's
/// numbers all refuse it with one judgement and one sentence. `spelled` is the name the program
/// wrote, which the fault names. An end the program left out has no number, and the sentence
/// names it `?`: the value it is the end of has one field empty and says so.
void requireMovingStep(
    std::optional<int64_t> start, std::optional<int64_t> stop, Int64 step,
    std::string_view spelled) {
    if (step != 0) {
        return;
    }
    const auto bound = [](std::optional<int64_t> end) {
        return end ? std::to_string(*end) : std::string("?");
    };
    throwRuntimeFault(
        RuntimeDiag::InvalidArgument,
        spelled,
        std::format(
            "the step is 0 (from {} to {}); a range needs a step that moves",
            bound(start),
            bound(stop)));
}

/// One end of a range or one bound of a slice, as the program wrote it: the payload of the `int?`
/// it stood in, or nothing when the end is left out. One reader serves both constructs, because a
/// left-out end is one fact of the language and not one per construct. `isAbsent` is where the
/// absence is answered -- the null `T?` a bound nobody wrote arrives as, and the word with no type
/// at all (an end nothing has typed), which holds no value either way. What this reader adds to
/// that answer is the extraction: the payload of the optional, or the word itself when the program
/// wrote a plain `int`.
std::optional<int64_t> sliceBound(ArgsView &norm, size_t at) {
    if (at >= norm.size()) {
        return std::nullopt;
    }
    const slot_t slot = norm.slot(at);
    Type *type        = norm.type(at);
    if (isAbsent(type, slot)) {
        return std::nullopt;
    }
    if (asNullable(type) != nullptr) {
        return static_cast<int64_t>(fromSlot<Int64>(nullablePayload(slot)));
    }
    return static_cast<int64_t>(fromSlot<Int64>(slot));
}

/// The record `Range`, built from the three numbers it names: the value form that `range(a, b, s)`
/// (`:struct/range`) and `to_range(a, b, s)` (`:range/to_range`) both are (design principles 6.2,
/// 7.4). The record is the declaration's own type, which the resolver hands the kernel as the
/// result type (`:op/mem_blocks` reads its four fields the same way), so the fields are written
/// through it and nothing here copies the shape of `Range`. `spelled` is the name the fault names:
/// one value, two spellings, and the sentence says which was written. An end the program left out
/// is the empty field of the value (`a..`, `..b`, `..`), which is what makes the value open: a
/// reader that needs both ends says so where it reads one, and this form does not.
slot_t makeRangeValue(ArgsView &norm, std::string_view spelled) {
    const std::optional<int64_t> start = sliceBound(norm, 0);
    const std::optional<int64_t> stop  = sliceBound(norm, 1);
    const Int64 step                   = (norm.size() == 3) ? norm.get<Int64>(2) : 1;
    requireMovingStep(start, stop, step, spelled);
    const auto *structType = dynamic_cast<const StructType *>(norm.resultType());
    ASSERT(
        structType != nullptr && structType->size() == 3,
        "a range must have the record of `Range` -- three fields -- as its result type");
    // The two ends are `int?`: a value in a nullable field is the box the tag lives in
    // (rtdata/tagged.h), so a written end is boxed here and a left-out one is the null slot. The
    // step is a plain `int`.
    const auto *startType = tt::as_ptr<TupleType>(structType->typeAt(0));
    const auto *stopType  = tt::as_ptr<TupleType>(structType->typeAt(1));
    const auto endField   = [](std::optional<int64_t> end, const TupleType *type) -> slot_t {
        return end ? makeSomeAt(std::source_location::current(), rtdata::toSlot(*end), type)
                   : NullSlot;
    };
    Struct *result =
        Struct::createAt(std::source_location::current(), 3, camel::rt::detail::valueAllocator());
    result->set<slot_t>(0, endField(start, startType), structType);
    result->set<slot_t>(1, endField(stop, stopType), structType);
    result->set<Int64>(2, step, structType);
    return rtdata::toSlot(result);
}

} // namespace

slot_t __range__(ArgsView &with, ArgsView &norm, Context &ctx) {
    (void)with;
    (void)ctx;
    return makeRangeValue(norm, "range");
}

slot_t __to_range__(ArgsView &with, ArgsView &norm, Context &ctx) {
    (void)with;
    (void)ctx;
    return makeRangeValue(norm, "to_range");
}

slot_t __range_ints__(ArgsView &with, ArgsView &norm, Context &ctx) {
    // The integers a step names, as an array: the form the compiler itself builds where it needs
    // the integers of a step as an array -- the reverse walk of a transposed loop builds
    // `range(n - 1, -1, -1)` and iterates the array (`transforms/transpose/members/loop.cpp`) --
    // and no name a program writes, which is why nothing declares it (`:struct/copy_arr` is the
    // same kind of kernel). A program's conversion from a range to an array is `to_array`, one
    // value at a time. The step is refused the way the value form refuses it, named `range`: the
    // numbers are the ones a range names, and the walk is what a program wrote.
    Int64 start = norm.get<Int64>(0);
    Int64 stop  = norm.get<Int64>(1);
    Int64 step  = (norm.size() == 3) ? norm.get<Int64>(2) : 1;

    requireMovingStep(start, stop, step, "range");

    // How many integers the range names: the one slice rule's count, on the integer sequence the
    // two ends bound (`camel/core/slice.h`).
    const auto positions = camel::core::slicePositions(std::nullopt, start, stop, step);
    const size_t count   = positions ? static_cast<size_t>(positions->count) : 0;

    auto *intArrayType = ArrayType::create(Type::Int64());
    Array *result      = Array::createAt(
        std::source_location::current(),
        camel::rt::detail::valueAllocator(),
        intArrayType,
        count);

    Int64 value = start;
    for (size_t i = 0; i < count; ++i, value += step)
        result->set(i, value);

    return rtdata::toSlot(result);
}

namespace {

// The positions a slice takes along the one axis it names, as the run reads them: the rule is
// `camel::core::slicePositions` (design principles 3.6 and 7.4), and what this function adds is
// the fault the run gives -- a step of 0 names no walk at all, and a position the axis does not
// have is `SliceOutOfRange`. A bound past the axis is still a fault, so an empty range names a
// place the axis has.
//
// A bound the program did not write arrives as null (`t[a..]` leaves the end null, `t[..b]` the
// start), and null is what the core's rule reads as "the axis' own end on that side, by the
// step's direction". The two spellings of a slice -- the subscript `t[a..b]` and the call
// `slice(t, axis, a, b, s)` -- are one node with one parameter table, and the function form
// writes both of its bounds.
//
// The forward slice and the range scatter of its gradient both read the range here, so the
// adjoint puts each element's gradient back where the forward took the element.
using SliceRange = camel::core::SlicePositions;

SliceRange sliceRange(
    Int64 extent, std::optional<int64_t> start, std::optional<int64_t> end, Int64 step,
    std::string_view what = "an array") {
    if (step == 0) {
        throwRuntimeFault(RuntimeDiag::InvalidArgument, "[]", "a slice step must not be 0");
    }
    // The extent is the axis the call reads, so both ends stand for something here and the answer
    // is the positions this axis has.
    const SliceRange range = *camel::core::slicePositions(extent, start, end, step);
    if (range.outside) {
        throwRuntimeFault(RuntimeDiag::SliceOutOfRange, range.start, range.stop, what, extent);
    }
    return range;
}

/// The axis a slice names, read by `rtdata/axis.h`: a position counted from 0, and a fault when the
/// value is not one. `-1` is not a position, so a call that means the last dimension writes its
/// index rather than counting back from the end.
Int64 sliceAxis(const Array *arr, Int64 axisArg) {
    return static_cast<Int64>(requireAxis(
        axisArg,
        arr->rank(),
        [&](const std::string &why) { throwRuntimeFault(RuntimeDiag::InvalidArgument, "[]", why); },
        camel::core::rtdata::axisInputShape(arr->shapeSpan())));
}

/// The flat index in the parent of the element at flat index `flat` of a slice of `axis`: every
/// coordinate but the sliced one is the coordinate the element has in the slice, and the sliced one
/// is the position the range takes there. The parent's row-major strides are computed from its own
/// extents, so a parent whose element type is not pure data (a slot array) maps by the same
/// arithmetic as a compact one.
Int64 parentIndexOfSlice(
    Int64 flat, const std::vector<int64_t> &sliceExtents, const std::vector<int64_t> &parentStrides,
    size_t axis, const SliceRange &range) {
    Int64 rest   = flat;
    Int64 parent = 0;
    for (size_t k = sliceExtents.size(); k-- > 0;) {
        const Int64 extent = sliceExtents[k];
        const Int64 coord  = extent != 0 ? rest % extent : 0;
        if (extent != 0) {
            rest /= extent;
        }
        parent += (k == axis ? range.start + coord * range.step : coord) * parentStrides[k];
    }
    return parent;
}

/// The axis an index node names, read the way a slice's is (`sliceAxis`, `rtdata/axis.h`): a
/// position counted from 0 and a fault when the value is not one. A subscript names the axis of
/// every written dimension, and the one it leaves out is 0 -- the first dimension, which is what
/// `t[i]` is (design principles 7.4).
Int64 indexAxis(const Array *arr, Int64 axisArg) {
    return static_cast<Int64>(requireAxis(
        axisArg,
        arr->rank(),
        [&](const std::string &why) { throwRuntimeFault(RuntimeDiag::InvalidArgument, "[]", why); },
        camel::core::rtdata::axisInputShape(arr->shapeSpan())));
}

/// How a fault names the dimension an index was read on: the first one is what a position on it
/// has always been called, and a deeper one is named by its position. A rank-1 array is read
/// whole, so its dimension is the array (the name its element read has).
std::string indexDimensionName(size_t axis, size_t rank) {
    if (rank <= 1) {
        return "an array";
    }
    if (axis == 0) {
        return "the first dimension of the input array";
    }
    return std::format("dimension {} of the input array", axis);
}

/// The flat index in the parent of the element at flat index `flat` of a subscript's result: the
/// result's extents are the parent's with `axis` at the number of positions the subscript takes
/// there, and `positions` are those positions. Every coordinate but the one on the axis is the
/// coordinate the element has in the result, and the one on the axis is `positions[coord]`. The
/// parent's row-major strides are computed from its own extents, so a parent whose element type is
/// not pure data (a slot array) maps by the same arithmetic as a compact one. A position on an
/// axis is the same arithmetic with one position, which is why the forward read and the two
/// scatters of its gradient all read the axes here.
Int64 parentIndexOfTake(
    Int64 flat, const std::vector<int64_t> &resultExtents,
    const std::vector<int64_t> &parentStrides, size_t axis, std::span<const Int64> positions) {
    Int64 rest   = flat;
    Int64 parent = 0;
    for (size_t k = resultExtents.size(); k-- > 0;) {
        const Int64 extent = resultExtents[k];
        const Int64 coord  = extent != 0 ? rest % extent : 0;
        if (extent != 0) {
            rest /= extent;
        }
        const Int64 at = k == axis ? positions[static_cast<size_t>(coord)] : coord;
        // The extents the caller passes have the parent's own rank -- the axis' length is the
        // number of positions the subscript takes there, one for a position -- so a coordinate
        // names a dimension of the parent itself and maps with that dimension's stride. The
        // dimensions after the axis need no shift: the coordinate is a position in the dimension,
        // not an offset in a flat run.
        parent += at * parentStrides[k];
    }
    return parent;
}

/// The row-major strides, in elements, of a value with these extents.
std::vector<int64_t> rowMajorStrides(const std::vector<int64_t> &extents) {
    std::vector<int64_t> strides(extents.size(), 1);
    for (size_t k = extents.size(); k-- > 1;) {
        strides[k - 1] = strides[k] * extents[k];
    }
    return strides;
}

/// The extents of the value a slice of `arr` along `axis` has: the extent of the sliced axis is
/// how many positions the range takes, and every other extent is the one it had.
std::vector<int64_t> slicedExtents(const Array *arr, size_t axis, const SliceRange &range) {
    std::vector<int64_t> extents = arr->shapeVector();
    extents[axis]                = range.count;
    return extents;
}

/// How many elements a value with these extents has.
uint64_t numelOf(const std::vector<int64_t> &extents) {
    uint64_t total = 1;
    for (int64_t extent : extents) {
        total *= static_cast<uint64_t>(extent);
    }
    return total;
}

/// Put `dx`'s elements at the positions `result` holds for the slice: the element at flat index
/// `i` of the slice goes to the flat index the parent's own coordinates give it. `result` is
/// already filled with the zeros of the positions the slice does not take.
void scatterSliceGradient(
    Array *result, const Array *dx, const std::vector<int64_t> &sliceExtents,
    const std::vector<int64_t> &parentExtents, size_t axis, const SliceRange &range,
    const ArrayType *tangentType) {
    const std::vector<int64_t> strides = rowMajorStrides(parentExtents);
    const uint64_t count               = numelOf(sliceExtents);
    for (uint64_t i = 0; i < count; ++i) {
        const Int64 at =
            parentIndexOfSlice(static_cast<Int64>(i), sliceExtents, strides, axis, range);
        result->set<slot_t>(static_cast<uint64_t>(at), dx->get<slot_t>(i), tangentType);
    }
}

} // namespace

// `t[a..b]`, `t[range(a, b, s)]`, `t[..b]`, `t[a..]`, `t[..]` and `slice(t, axis, a, b, s)`: one
// slice node, whichever of the two spellings wrote it (design principles 7.4). The five words are
// the value, the axis, the two bounds and the step; a bound the program did not write is null, so
// the argument count does not tell the two spellings apart and the bounds do.
//
// The slice holds for any rank and along any axis: the elements are the positions the range takes
// along the axis named, with every other coordinate left as it is. A step-1 slice of the first
// axis of a compact array is a run of the block, so it is a view sharing it (5.4). A slice of
// another axis, or a stepped one, has no such run: it is a copy whose elements are the same, which
// is the deviation the flip line records for a stepped slice and records here for another axis
// (that a slice shares the block is what the multidimensional array representation will
// make true of every slice).
slot_t __slice_sub__(ArgsView &with, ArgsView &norm, Context &ctx) {
    (void)with;
    (void)ctx;
    Array *arr    = norm.arrayValue(0);
    auto *arrType = tt::as_ptr<ArrayType>(norm.type(0));
    // The step is the last word; a call that left it out stands for step 1, which is the value the
    // declaration defaults it to. The two bounds are `int?` ports, so the ones the program left
    // out arrive as null.
    const size_t words = norm.size();
    const Int64 step   = words >= 5 ? norm.get<Int64>(4) : 1;
    const Int64 axis   = sliceAxis(arr, norm.get<Int64>(1));
    const auto at      = static_cast<size_t>(axis);
    const SliceRange range =
        sliceRange(arr->dim(at), sliceBound(norm, 2), sliceBound(norm, 3), step);
    std::vector<int64_t> extents = slicedExtents(arr, at, range);
    if (axis == 0 && range.step == 1 && arr->isCompact()) {
        // A slice is a view sharing the data block (design principles 7.4).
        return rtdata::toSlot(
            Array::view(arr, extents, static_cast<uint64_t>(range.start * arr->step(0))));
    }
    arr->requireHostElements(norm.oper());
    // A slot array has no block to share and is copied (the deviation recorded for slot arrays);
    // so is a stepped slice, and a slice of an axis other than the first.
    Array *res = Array::createAt(
        std::source_location::current(),
        camel::rt::detail::valueAllocator(),
        arrType,
        extents);
    const std::vector<int64_t> strides = rowMajorStrides(arr->shapeVector());
    const uint64_t count               = res->numel();
    for (uint64_t i = 0; i < count; ++i) {
        const Int64 src = parentIndexOfSlice(static_cast<Int64>(i), extents, strides, at, range);
        res->set<slot_t>(i, arr->get<slot_t>(static_cast<uint64_t>(src)), arrType);
    }
    return rtdata::toSlot(res);
}

// `s[a..b]`, `s[range(a, b, s)]` and `slice(s, 0, a, b, s)` on a string: the same slice as an
// array's, over the string's code points (design principles 7.4, 14.5), so `'中文字'[1..3]` is
// `'文字'`. A string has one axis; naming another is the same fault an array of rank 1 gives.
slot_t __slice_str__(ArgsView &with, ArgsView &norm, Context &ctx) {
    (void)with;
    (void)ctx;
    const std::string_view text = norm.get<String *>(0)->view();
    const size_t words          = norm.size();
    const Int64 axisArg         = norm.get<Int64>(1);
    if (axisArg != 0) {
        throwRuntimeFault(
            RuntimeDiag::InvalidArgument,
            "[]",
            std::format("a slice axis must be between 0 and 0, not {}", axisArg));
    }
    const Int64 step = words >= 5 ? norm.get<Int64>(4) : 1;
    // The byte offset of every code point, and of the end: a slice takes code points by position.
    std::vector<size_t> offsets;
    offsets.reserve(text.size() + 1);
    for (size_t at = 0; at < text.size();
         at += camel::utf8::sequenceLength(static_cast<unsigned char>(text[at]))) {
        offsets.push_back(at);
    }
    const auto count = static_cast<Int64>(offsets.size());
    offsets.push_back(text.size());
    const SliceRange range =
        sliceRange(count, sliceBound(norm, 2), sliceBound(norm, 3), step, "a string");
    std::string out;
    if (range.step == 1) {
        out.assign(text.substr(
            offsets[static_cast<size_t>(range.start)],
            offsets[static_cast<size_t>(range.start + range.count)] -
                offsets[static_cast<size_t>(range.start)]));
    } else {
        for (Int64 k = 0; k < range.count; ++k) {
            const auto at = static_cast<size_t>(range.start + k * range.step);
            out.append(text.substr(offsets[at], offsets[at + 1] - offsets[at]));
        }
    }
    return rtdata::toSlot(
        String::fromAt(std::source_location::current(), out, camel::rt::detail::valueAllocator()));
}

// `len(b)` of a `Bytes`: the number of bytes.
slot_t __len_bytes__(ArgsView &with, ArgsView &norm, Context &ctx) {
    (void)with;
    (void)ctx;
    return rtdata::toSlot(static_cast<Int64>(norm.get<BytesObject *>(0)->view().size()));
}

// `a == b` of two `Bytes`: the same bytes in the same order. `!=` is the negation of this one
// (builder_operators.cpp), so it has no kernel of its own.
slot_t __eq_bytes__(ArgsView &with, ArgsView &norm, Context &ctx) {
    (void)with;
    (void)ctx;
    return rtdata::toSlot(norm.get<BytesObject *>(0)->view() == norm.get<BytesObject *>(1)->view());
}

// `a + b` of two `Bytes`: the bytes of a followed by those of b, as for two strings.
slot_t __add_bytes__(ArgsView &with, ArgsView &norm, Context &ctx) {
    (void)with;
    (void)ctx;
    std::string out(norm.get<BytesObject *>(0)->view());
    out.append(norm.get<BytesObject *>(1)->view());
    return rtdata::toSlot(
        BytesObject::fromAt(
            std::source_location::current(),
            out,
            camel::rt::detail::valueAllocator()));
}

// `b[a..b]`, `b[range(a, b, s)]` and `slice(b, 0, a, b, s)` on a `Bytes`: the same slice as an
// array's of rank 1, by byte, and a `Bytes` again.
slot_t __slice_bytes__(ArgsView &with, ArgsView &norm, Context &ctx) {
    (void)with;
    (void)ctx;
    const std::string_view data = norm.get<BytesObject *>(0)->view();
    const size_t words          = norm.size();
    const Int64 axisArg         = norm.get<Int64>(1);
    if (axisArg != 0) {
        throwRuntimeFault(
            RuntimeDiag::InvalidArgument,
            "[]",
            std::format("a slice axis must be between 0 and 0, not {}", axisArg));
    }
    const Int64 step       = words >= 5 ? norm.get<Int64>(4) : 1;
    const SliceRange range = sliceRange(
        static_cast<Int64>(data.size()),
        sliceBound(norm, 2),
        sliceBound(norm, 3),
        step,
        "a Bytes");
    std::string out;
    out.reserve(static_cast<size_t>(range.count));
    for (Int64 k = 0; k < range.count; ++k) {
        out.push_back(data[static_cast<size_t>(range.start + k * range.step)]);
    }
    return rtdata::toSlot(
        BytesObject::fromAt(
            std::source_location::current(),
            out,
            camel::rt::detail::valueAllocator()));
}

namespace {

/// The type a shape-changing result is built with: the declared result type when it states an
/// element type, and otherwise the element type the argument's value holds (an array literal
/// whose element type nobody fixed yet). Only the element type is read from it; the extents of
/// the value are the ones computed where the result is made.
ArrayType *resultArrayType(Type *declared, const Array *values, std::span<const int64_t> extents) {
    auto *declaredArray = declared != nullptr ? tt::as_ptr<ArrayType>(declared) : nullptr;
    const bool stated   = declaredArray != nullptr && declaredArray->elemType() != nullptr &&
                          declaredArray->elemType()->code() != TypeCode::Void;
    if (stated) {
        return declaredArray;
    }
    return ArrayType::create(const_cast<Type *>(values->elemType()), extents);
}

} // namespace

// `t[i]` on an array, along the axis the call names (design principles 7.4): the i-th position on
// that dimension, with every other coordinate left as it is. The result is the value's type one
// dimension fewer -- the element itself for a rank-1 array, and the whole row, or a deeper slab,
// for a higher rank. `t[i]` is the first dimension's, which is the case a two-word call is;
// `m[.., 0]` is the second dimension's. The elements along the first dimension are what the core
// already hands a loop's round (`Array::firstDimensionElement`), a view of the row when the array
// is compact; a deeper axis has no run of the block to share and is copied, which is the deviation
// a slice of another axis records. The string, tuple and struct positions of the same operator are
// read by its own dispatch (`__builtin__idx__`, src/kernel/builtin/operators/ops.cpp).
slot_t __index_arr__(ArgsView &with, ArgsView &norm, Context &ctx) {
    (void)with;
    (void)ctx;
    auto *const arr     = norm.arrayValue(0);
    const Int64 raw     = norm.get<Int64>(1);
    const Int64 axisArg = norm.size() >= 3 ? norm.get<Int64>(2) : 0;
    if (arr->rank() == 0) {
        // A value of rank zero has no positions: it is the element itself (design principles 7.4),
        // so there is nothing to index and nothing to hand back. Refused here rather than read as
        // an extent the value has not.
        throwRuntimeFault(
            RuntimeDiag::RuntimeError,
            "a value of rank zero has no positions to index: it is the element itself");
    }
    const Int64 axis = indexAxis(arr, axisArg);
    const auto at    = static_cast<size_t>(axis);
    // The read the type states decides which positions are in range, and the two reads below count
    // different things: the first dimension's position hands back that row, while a read whose
    // result type is not an array is the value's own element (design principles 7.4) -- the flat
    // element an open-rank value holds, and the slot a fill's computed element occupies
    // (`Backward::visitFill`, modules/autodiff/pullback.cpp). That read counts every element the
    // value has, so its bound is the element count: counting the first dimension refused `x[3]` on
    // a `float[2, 2]` (length 2) although the value holds four elements, and it refused the third
    // computed element of a `[[a, b], [c, 1.0]]` literal its pullback position the same way.
    const Type *const readType = norm.resultType();
    const bool elementRead =
        at == 0 && arr->rank() > 1 && readType != nullptr && readType->code() != TypeCode::Array;
    const Int64 extent = elementRead ? static_cast<Int64>(arr->numel()) : arr->dim(at);
    if (raw < 0 || raw >= extent) {
        throwRuntimeFault(
            RuntimeDiag::IndexOutOfRange,
            raw,
            elementRead ? std::string{"the elements"} : indexDimensionName(at, arr->rank()),
            static_cast<size_t>(extent));
    }
    if (arr->rank() <= 1 || (at == 0 && elementRead)) {
        // A rank-1 array's position is the element itself, which is the slot the array holds.
        arr->requireHostElements(norm.oper());
        const slot_t element = arr->getSlot(static_cast<uint64_t>(raw));
        rtdata::retainReturnedValue(element);
        return element;
    }
    if (at == 0) {
        // The first dimension's position is the row the core hands a loop's round
        // (`Array::firstDimensionElement`), a view of the row when the array is compact -- unless
        // the type says the read is the element itself, which is how an open-rank value (`f32[..]`)
        // is read as the numbers it holds: that one takes the slot, the element read the value's
        // own type states (design principles 7.4).
        return arr->firstDimensionElement(static_cast<uint64_t>(raw));
    }
    // The result is the value's type with that dimension dropped: every other coordinate is the
    // one it had, so the elements are gathered by the parent's own strides.
    arr->requireHostElements(norm.oper());
    std::vector<int64_t> extents = arr->shapeVector();
    extents.erase(extents.begin() + static_cast<std::ptrdiff_t>(at));
    std::vector<int64_t> taken         = arr->shapeVector();
    taken[at]                          = 1; // the position is one position on that dimension
    auto *const resType                = resultArrayType(norm.resultType(), arr, extents);
    Array *res                         = Array::createAt(
        std::source_location::current(),
        camel::rt::detail::valueAllocator(),
        resType,
        extents);
    const std::vector<int64_t> strides = rowMajorStrides(arr->shapeVector());
    const std::vector<Int64> positions{raw};
    const uint64_t count = res->numel();
    for (uint64_t i = 0; i < count; ++i) {
        const Int64 src = parentIndexOfTake(static_cast<Int64>(i), taken, strides, at, positions);
        res->setSlot(i, arr->getSlot(static_cast<uint64_t>(src)), resType);
    }
    return rtdata::toSlot(res);
}

// `t[idx]` with `idx` an int array: the positions the indices name, in that order, along the
// dimension the third word names -- 0, the first dimension, when the call writes no third word
// (the `take` of design principles 7.4). The result keeps the value's rank: its length on that
// dimension is the number of indices and every other dimension keeps its own. It is a copy: an
// arbitrary order of positions shares no block with the array they were taken from. An index
// outside that dimension, negative included, is a fault with the index as written; a repeated
// index repeats its position, and its gradient accumulates there (design principles 12.1).
slot_t __idx_take_arr__(ArgsView &with, ArgsView &norm, Context &ctx) {
    (void)with;
    (void)ctx;
    auto *const arr   = norm.get<Array *>(0);
    auto *const idx   = norm.get<Array *>(1);
    const size_t rank = arr->rank();
    if (rank < 1) {
        // A rank-0 array has no dimension to take a position from. The type system states a rank
        // of at least one for this operator, so this is a defect rather than something a program
        // writes.
        throwRuntimeFault(RuntimeDiag::InvalidArgument, "[]", "a subscript of an array of rank 0");
    }
    const Int64 axisArg = norm.size() >= 3 ? norm.get<Int64>(2) : 0;
    const Int64 axis    = indexAxis(arr, axisArg);
    const auto at       = static_cast<size_t>(axis);
    const Int64 extent  = arr->dim(at);
    const size_t take   = static_cast<size_t>(idx->numel());
    std::vector<Int64> positions(take);
    for (size_t k = 0; k < take; ++k) {
        const Int64 raw = idx->get<Int64>(k);
        if (raw < 0 || raw >= extent) {
            // A rank-1 array is read whole, so the length is the array's; a deeper one is read
            // one position at a time, and the length the index must stay under is that
            // dimension's.
            throwRuntimeFault(
                RuntimeDiag::IndexOutOfRange,
                raw,
                indexDimensionName(at, rank),
                static_cast<size_t>(extent));
        }
        positions[k] = raw;
    }
    std::vector<int64_t> extents       = arr->shapeVector();
    extents[at]                        = static_cast<int64_t>(take);
    auto *const resType                = resultArrayType(norm.resultType(), arr, extents);
    Array *res                         = Array::createAt(
        std::source_location::current(),
        camel::rt::detail::valueAllocator(),
        resType,
        extents);
    const std::vector<int64_t> strides = rowMajorStrides(arr->shapeVector());
    const uint64_t count               = res->numel();
    for (uint64_t i = 0; i < count; ++i) {
        const Int64 src = parentIndexOfTake(static_cast<Int64>(i), extents, strides, at, positions);
        res->setSlot(i, arr->getSlot(static_cast<uint64_t>(src)), resType);
    }
    return rtdata::toSlot(res);
}

slot_t __last_arr__(ArgsView &with, ArgsView &norm, Context &ctx) {
    Array *arr     = norm.get<Array *>(0);
    const size_t n = arr->size();
    if (n == 0) {
        // No last element: the same fault as the index of an empty array would be, named with
        // the position that does not exist (design principles 7.4).
        throwRuntimeFault(RuntimeDiag::IndexOutOfRange, Int64{-1}, "an array", size_t{0});
    }
    const slot_t element = arr->get<slot_t>(n - 1);
    rtdata::retainReturnedValue(element);
    return element;
}

// Whether the array has no element at all. It is `len`'s neighbour and its answer reads no element
// of the array, which is why the shape it declares says so (`OperShape::Emptiness`): a walk that
// only needs to know whether anything is there asks the operator's record instead of its name.
slot_t __is_empty_arr__(ArgsView &with, ArgsView &norm, Context &ctx) {
    (void)with;
    (void)ctx;
    Array *arr = norm.get<Array *>(0);
    return rtdata::toSlot<Bool>(arr->size() == 0);
}

slot_t __concat_arr__(ArgsView &with, ArgsView &norm, Context &ctx) {
    Array *lhs    = norm.get<Array *>(0);
    Array *rhs    = norm.get<Array *>(1);
    auto *arrType = tt::as_ptr<ArrayType>(norm.type(0));

    size_t n1 = lhs->size(), n2 = rhs->size();
    Array *res = Array::createAt(
        std::source_location::current(),
        camel::rt::detail::valueAllocator(),
        arrType,
        n1 + n2);

    for (size_t i = 0; i < n1; ++i)
        res->set<slot_t>(i, lhs->get<slot_t>(i), arrType);
    for (size_t i = 0; i < n2; ++i)
        res->set<slot_t>(n1 + i, rhs->get<slot_t>(i), arrType);

    return rtdata::toSlot(res);
}

namespace {
// A new array holding the elements of `arr` and room for `extra` more. The operators below
// return new arrays and leave their argument as it was (design principles 14.5): an array
// that a program still refers to never changes. The room makes the appends that follow
// cheap; it is not visible, only `size()` elements exist.
Array *copyWithRoom(const Array *arr, size_t extra, const ArrayType *arrType) {
    const size_t n = arr->size();
    Array *res     = Array::createAt(
        std::source_location::current(),
        camel::rt::detail::valueAllocator(),
        arrType,
        0);
    res->reserve(n + extra, arrType);
    for (size_t i = 0; i < n; ++i) {
        res->append(arr->get<slot_t>(i), arrType);
    }
    return res;
}
} // namespace

// `xs->append<v>`: a new array, the elements of xs and then v. xs is unchanged.
slot_t __append_arr__(ArgsView &with, ArgsView &norm, Context &ctx) {
    const Array *arr  = norm.get<Array *>(0);
    const slot_t elem = with.get<slot_t>(0);
    auto *arrType     = tt::as_ptr<ArrayType>(norm.type(0));
    Array *res        = copyWithRoom(arr, 1, arrType);
    res->append(elem, arrType);
    return rtdata::toSlot(res);
}

// A private copy of an array, made for one state of a loop whose body only appends to it
// (the plan answers it per state: `runtime::planLoopStateReuse`): the rounds then append to the
// copy in place, and the literal the program wrote stays the constant it is. Not a name a program
// can reach for.
slot_t __copy_arr__(ArgsView &with, ArgsView &norm, Context &ctx) {
    (void)with;
    (void)ctx;
    const Array *arr = norm.get<Array *>(0);
    auto *arrType    = tt::as_ptr<ArrayType>(norm.type(0));
    // The elements that are objects of their own (the rows of an array of arrays) are not counted
    // by the arrays that hold them, so a shallow copy would hand its rows to the original too, and
    // a write in place to a row would show in both. The copy a loop takes over is private all the
    // way down.
    switch (arrType->elemType()->code()) {
    case TypeCode::Array:
    case TypeCode::Struct:
    case TypeCode::Tuple:
        return rtdata::toSlot(
            static_cast<Array *>(arr->cloneAt(
                std::source_location::current(),
                camel::rt::detail::valueAllocator(),
                arrType,
                true)));
    default:
        return rtdata::toSlot(copyWithRoom(arr, 0, arrType));
    }
}

// `xs->append<v>` on a value no one else can see (the plan answers a loop state's append in
// place: `runtime::planLoopStateReuse`): the same call, but the array may take the element in
// place when it owns its storage (design principles 3.5). When it cannot - an array of
// references, a view, a block another value may write - it copies exactly like `append`, so the
// result is the same either way. A block shared only with views of this array is still this
// array's own for an append: the write lands past the end every view was made over
// (`Array::appendableInPlace`). The argument is transferred: the in-place answer is the array's
// own reference, and the copy answers a value of its own.
slot_t __append_owned_arr__(ArgsView &with, ArgsView &norm, Context &ctx) {
    Array *arr        = norm.get<Array *>(0);
    const slot_t elem = with.get<slot_t>(0);
    auto *arrType     = tt::as_ptr<ArrayType>(norm.type(0));
    if (!arr->appendableInPlace()) {
        return __append_arr__(with, norm, ctx);
    }
    arr->append(elem, arrType);
    return rtdata::toSlot(arr);
}

slot_t __contains_arr__(ArgsView &with, ArgsView &norm, Context &ctx) {
    // "Equals" is the `==` of the element type: by content for arrays, tuples and structs,
    // as numbers for floats (design principles 6.2).
    Array *arr           = norm.get<Array *>(0);
    const slot_t item    = with.get<slot_t>(0);
    const Type *elemType = tt::as_ptr<ArrayType>(norm.type(0))->elemType();
    const size_t n       = arr->size();
    for (size_t i = 0; i < n; ++i) {
        if (valuesEqualByContent(arr->get<slot_t>(i), item, elemType)) {
            return rtdata::toSlot<Bool>(true);
        }
    }
    return rtdata::toSlot<Bool>(false);
}

// `'hello'->contains<'ell'>`: whether the bytes of `sub` occur in the string. The empty
// string occurs in every string.
slot_t __contains_str__(ArgsView &with, ArgsView &norm, Context &ctx) {
    const String *text = norm.get<String *>(0);
    const String *sub  = with.get<String *>(0);
    return rtdata::toSlot<Bool>(text->view().find(sub->view()) != std::string_view::npos);
}

// ------------------------------------------------------------------- tangent arrays
//
// The tangent of an array is the array of the tangents of its elements (design principles
// 12.1): `T[]` has the tangent `tangent(T)[]`, and an array of a type without a tangent has
// none at all. These three operators are how a gradient graph adds two such arrays, makes a
// zero one shaped like a primal array, and adds one element's gradient at an index (the
// reverse of `xs[i]`, a scatter-add). They recurse on the tangent type, so an array of
// structs, tuples or arrays works as well as an array of floats. A tangent type owned by a
// module (a tensor) is not defined here: the registry says how to make its zero and how to
// add two, and those are operators the module published, reached by URI.

namespace {

using type::ArrayType;
using type::StructType;
using type::TupleType;

[[noreturn]] void noStructuralTangent(std::string_view what, Type *type) {
    throwRuntimeFault(
        RuntimeDiag::RuntimeError,
        std::format("autodiff: {} is not defined for tangent type '{}'", what, type->toString()));
}

/// Arguments of a call to another operator, made of slots and their types. A tangent type owned
/// by a module is handled by that module's own operator (`zeros_like`, `add`), so the builtin
/// module never has to know which module owns a type.
class SlotArgs final : public ArgsView {
  public:
    SlotArgs(std::vector<slot_t> slots, std::vector<Type *> types)
        : slots_(std::move(slots)), types_(std::move(types)) {}
    size_t size() const override { return slots_.size(); }
    slot_t slot(size_t index) const override { return slots_[index]; }
    void setSlot(size_t index, slot_t value) override { slots_[index] = value; }
    TypeCode code(size_t index) const override { return types_[index]->code(); }
    Type *type(size_t index) const override { return types_[index]; }

  private:
    std::vector<slot_t> slots_;
    std::vector<Type *> types_;
};

/// Calls the operator `uri` on `slots`: the tangent-space operator of a module-owned type.
slot_t callTangentOperator(
    Context &ctx, std::string_view uri, Type *resultType, std::vector<slot_t> slots,
    std::vector<Type *> types) {
    const auto op = ctx.execMgr().find(std::string(uri));
    if (!op) {
        throwRuntimeFault(
            RuntimeDiag::RuntimeError,
            std::format(
                "autodiff: the operator '{}' a tangent space names has no implementation",
                uri));
    }
    SlotArgs norm(std::move(slots), std::move(types));
    SlotArgs with({}, {});
    norm.setResultType(resultType);
    with.setResultType(resultType);
    return (*op)(with, norm, ctx);
}

/// True when a module owns the tangent space of `type`. Two kinds share the array code: a
/// tensor is a numeric array and the module that owns it published its own `add` and
/// `zeros_like`, while an array of values is answered here. A space a module registered for a
/// subset of a code is the one that owns those values.
bool isModuleOwned(Type *type) {
    const auto *space = camel::core::DerivativeRegistry::instance().findTangentSpace(type);
    return space != nullptr && space->owns != nullptr;
}

/// The zero tangent of a value whose tangent type a module owns: the module says how to make it
/// (`zeros_like`, `add`), and the registry passes that operator's URI on. An array whose element
/// type states no tangent of its own (an array of `Void`, the empty array literal's type) has
/// nothing to descend into, and `tensor:zeros_like` reads the element type the value actually has
/// (the element type follows the value).
slot_t moduleZeroTangent(Context &ctx, Type *primalType, Type *tangentType, slot_t primal);
// The zero tangent of a value of primal type `primalType`, whose tangent type is
// `tangentType`. `primal` is the primal value: an array's zero has the array's length, and a
// struct or tuple's fields line up with the primal's, so the shape is taken from it.
//
// A type a module owns (a tensor, a numeric array) is not built here at all: its zero is the
// module's own operator (`tensor:zeros_like`), which answers at the value's dtype and shape.
// Recursing into a tensor's element type would take the numbers out of the tensor's arithmetic
// -- and an array of `Void` has no element type to recurse into, which is the "zero tangent is
// not defined for tangent type 'void'" fault.
slot_t zeroTangent(Context &ctx, Type *primalType, Type *tangentType, slot_t primal) {
    if (isModuleOwned(primalType)) {
        return moduleZeroTangent(ctx, primalType, tangentType, primal);
    }
    switch (tangentType->code()) {
    case TypeCode::Float64:
        return toSlot<Float64>(0.0);
    case TypeCode::Float32:
        return toSlot<Float32>(0.0f);
    case TypeCode::Struct: {
        auto *tangentStruct = tt::as_ptr<StructType>(tangentType);
        auto *primalStruct  = tt::as_ptr<StructType>(primalType);
        auto *value         = fromSlot<Struct *>(primal);
        Struct *zero        = Struct::createAt(
            std::source_location::current(),
            tangentStruct->size(),
            camel::rt::detail::valueAllocator());
        size_t position     = 0;
        for (size_t i = 0; i < primalStruct->size(); ++i) {
            Type *fieldTangent = camel::core::machineryTangentTypeOf(primalStruct->typeAt(i));
            if (fieldTangent == nullptr) {
                continue;
            }
            zero->set<slot_t>(
                position,
                zeroTangent(ctx, primalStruct->typeAt(i), fieldTangent, value->get<slot_t>(i)),
                tangentStruct);
            ++position;
        }
        return rtdata::toSlot(zero);
    }
    case TypeCode::Tuple: {
        auto *tangentTuple = tt::as_ptr<TupleType>(tangentType);
        auto *primalTuple  = tt::as_ptr<TupleType>(primalType);
        auto *value        = fromSlot<Tuple *>(primal);
        Tuple *zero        = Tuple::createAt(
            std::source_location::current(),
            tangentTuple->size(),
            camel::rt::detail::valueAllocator());
        size_t position    = 0;
        for (size_t i = 0; i < primalTuple->size(); ++i) {
            Type *elementTangent = camel::core::machineryTangentTypeOf(primalTuple->typeAt(i));
            if (elementTangent == nullptr) {
                continue;
            }
            zero->set<slot_t>(
                position,
                zeroTangent(ctx, primalTuple->typeAt(i), elementTangent, value->get<slot_t>(i)),
                tangentTuple);
            ++position;
        }
        return rtdata::toSlot(zero);
    }
    case TypeCode::Array: {
        auto *tangentArray = tt::as_ptr<ArrayType>(tangentType);
        auto *primalArray  = tt::as_ptr<ArrayType>(primalType);
        // An array whose element type is `Void` is an array whose element type nobody stated (the
        // empty array literal's type): `Void` is the "a numeric scalar, which one is not fixed"
        // marker, not a type whose tangent exists, so there is no element to take the zero of. The
        // zero of such a value is its kind's own zero, made from the value
        // (`tensor:zeros_like`), and the element type follows the value
        // elements element by element is not the
        // answer, and doing it refused with "a zero tangent is not defined for tangent type
        // 'void'" although the value it is the zero of is a tensor.
        const bool elementsUnstated = tangentArray->elemType() != nullptr &&
                                      tangentArray->elemType()->code() == TypeCode::Void;
        if (elementsUnstated) {
            return moduleZeroTangent(ctx, primalType, tangentType, primal);
        }
        auto *value = fromSlot<Array *>(primal);
        Array *zero = Array::createAt(
            std::source_location::current(),
            camel::rt::detail::valueAllocator(),
            value->size());
        for (size_t i = 0; i < value->size(); ++i) {
            zero->set<slot_t>(
                i,
                zeroTangent(
                    ctx,
                    primalArray->elemType(),
                    tangentArray->elemType(),
                    value->get<slot_t>(i)),
                tangentArray);
        }
        return rtdata::toSlot(zero);
    }
    default:
        break;
    }
    // A leaf whose tangent type a module owns (a tensor): the module says how to make the zero
    // of a value of its type, and the registry passes that operator's URI on.
    return moduleZeroTangent(ctx, primalType, tangentType, primal);
}

// The zero tangent of a value whose tangent space a module owns: the module published the
// operator, the registry passes its URI on.
slot_t moduleZeroTangent(Context &ctx, Type *primalType, Type *tangentType, slot_t primal) {
    const auto *space = camel::core::DerivativeRegistry::instance().findTangentSpace(primalType);
    if (space == nullptr) {
        noStructuralTangent("a zero tangent", tangentType);
    }
    if (space->zero) {
        return *space->zero;
    }
    if (space->zerosLikeUri.empty()) {
        noStructuralTangent("a zero tangent", tangentType);
    }
    return callTangentOperator(ctx, space->zerosLikeUri, tangentType, {primal}, {primalType});
}

// The sum of two tangents of a type whose tangent space a module owns: the module published the
// operator, the registry passes its URI on.
slot_t moduleAddTangent(Context &ctx, Type *tangentType, slot_t lhsSlot, slot_t rhsSlot);

// The sum of two tangents of `tangentType`. Both have the same shape.
//
// As for the zero, a tangent type a module owns (a tensor) is summed by the module's own
// `add`, not element by element here: a tensor's tangent is the tensor, and adding two of them
// is `tensor:add`, which answers at the tensor's dtype and shape.
slot_t addTangent(Context &ctx, Type *tangentType, slot_t lhsSlot, slot_t rhsSlot) {
    if (isModuleOwned(tangentType)) {
        return moduleAddTangent(ctx, tangentType, lhsSlot, rhsSlot);
    }
    switch (tangentType->code()) {
    case TypeCode::Float64:
        return toSlot<Float64>(fromSlot<Float64>(lhsSlot) + fromSlot<Float64>(rhsSlot));
    case TypeCode::Float32:
        return toSlot<Float32>(fromSlot<Float32>(lhsSlot) + fromSlot<Float32>(rhsSlot));
    case TypeCode::Struct: {
        auto *structType = tt::as_ptr<StructType>(tangentType);
        auto *lhs        = fromSlot<Struct *>(lhsSlot);
        auto *rhs        = fromSlot<Struct *>(rhsSlot);
        ASSERT(
            lhs->size() == structType->size() && rhs->size() == structType->size(),
            "autodiff: tangent structs of different shapes.");
        Struct *sum = Struct::createAt(
            std::source_location::current(),
            structType->size(),
            camel::rt::detail::valueAllocator());
        for (size_t i = 0; i < structType->size(); ++i) {
            sum->set<slot_t>(
                i,
                addTangent(ctx, structType->typeAt(i), lhs->get<slot_t>(i), rhs->get<slot_t>(i)),
                structType);
        }
        return rtdata::toSlot(sum);
    }
    case TypeCode::Tuple: {
        auto *tupleType = tt::as_ptr<TupleType>(tangentType);
        auto *lhs       = fromSlot<Tuple *>(lhsSlot);
        auto *rhs       = fromSlot<Tuple *>(rhsSlot);
        ASSERT(
            lhs->size() == tupleType->size() && rhs->size() == tupleType->size(),
            "autodiff: tangent tuples of different shapes.");
        Tuple *sum = Tuple::createAt(
            std::source_location::current(),
            tupleType->size(),
            camel::rt::detail::valueAllocator());
        for (size_t i = 0; i < tupleType->size(); ++i) {
            sum->set<slot_t>(
                i,
                addTangent(ctx, tupleType->typeAt(i), lhs->get<slot_t>(i), rhs->get<slot_t>(i)),
                tupleType);
        }
        return rtdata::toSlot(sum);
    }
    case TypeCode::Array: {
        auto *arrayType = tt::as_ptr<ArrayType>(tangentType);
        // As in zeroTangent: an array whose element type is the `Void` marker has no element type
        // to add along, so its two tangents are added by the kind's own operator (`tensor:add`),
        // which reads the element type the values actually have.
        if (arrayType->elemType() != nullptr && arrayType->elemType()->code() == TypeCode::Void) {
            const auto *space =
                camel::core::DerivativeRegistry::instance().findTangentSpace(tangentType);
            if (space == nullptr || space->addUri.empty()) {
                noStructuralTangent("a sum of tangents", tangentType);
            }
            return callTangentOperator(
                ctx,
                space->addUri,
                tangentType,
                {lhsSlot, rhsSlot},
                {tangentType, tangentType});
        }
        auto *lhs = fromSlot<Array *>(lhsSlot);
        auto *rhs = fromSlot<Array *>(rhsSlot);
        ASSERT(lhs->size() == rhs->size(), "autodiff: tangent arrays of different lengths.");
        Array *sum = Array::createAt(
            std::source_location::current(),
            camel::rt::detail::valueAllocator(),
            lhs->size());
        for (size_t i = 0; i < lhs->size(); ++i) {
            sum->set<slot_t>(
                i,
                addTangent(ctx, arrayType->elemType(), lhs->get<slot_t>(i), rhs->get<slot_t>(i)),
                arrayType);
        }
        return rtdata::toSlot(sum);
    }
    default:
        break;
    }
    // A leaf whose tangent type a module owns (a tensor): the module published the operator that
    // adds two of them, and the registry passes its URI on.
    return moduleAddTangent(ctx, tangentType, lhsSlot, rhsSlot);
}

// The sum of two tangents of a type whose tangent space a module owns: the module published the
// operator, the registry passes its URI on.
slot_t moduleAddTangent(Context &ctx, Type *tangentType, slot_t lhsSlot, slot_t rhsSlot) {
    const auto *space = camel::core::DerivativeRegistry::instance().findTangentSpace(tangentType);
    if (space == nullptr || space->addUri.empty()) {
        noStructuralTangent("a sum of tangents", tangentType);
    }
    return callTangentOperator(
        ctx,
        space->addUri,
        tangentType,
        {lhsSlot, rhsSlot},
        {tangentType, tangentType});
}

} // namespace

// `tangent/add_arr(lhs, rhs)`: the elementwise sum of two tangent arrays. The tangent of an
// array is the array of its elements' tangents, so a tangent of any rank is summed element by
// element and the sum has the shape of the left one (design principles 12.1).
slot_t __tangent_add_arr__(ArgsView &with, ArgsView &norm, Context &ctx) {
    (void)with;
    auto *arrayType = tt::as_ptr<ArrayType>(norm.type(0));
    auto *lhs       = norm.get<Array *>(0);
    auto *rhs       = norm.get<Array *>(1);
    if (lhs->numel() != rhs->numel()) {
        throwRuntimeFault(
            RuntimeDiag::RuntimeError,
            "autodiff: tangent arrays added that have different lengths");
    }
    Array *sum = Array::createAt(
        std::source_location::current(),
        camel::rt::detail::valueAllocator(),
        arrayType,
        lhs->shapeSpan());
    for (uint64_t i = 0; i < lhs->numel(); ++i) {
        sum->setSlot(
            i,
            addTangent(ctx, arrayType->elemType(), lhs->getSlot(i), rhs->getSlot(i)),
            arrayType);
    }
    return rtdata::toSlot(sum);
}

// `tangent/zeros_arr(xs)`: the zero tangent of `xs`, an array of its shape whose elements are
// the zero tangents of the elements of `xs`.
slot_t __tangent_zeros_arr__(ArgsView &with, ArgsView &norm, Context &ctx) {
    (void)with;
    Type *primalType  = norm.type(0);
    Type *tangentType = norm.resultType();
    if (tangentType == nullptr) {
        tangentType = camel::core::machineryTangentTypeOf(primalType);
    }
    if (tangentType == nullptr || primalType->code() != TypeCode::Array) {
        throwRuntimeFault(
            RuntimeDiag::RuntimeError,
            "autodiff: a zero tangent array needs an array with a tangent");
    }
    auto *primalArray  = tt::as_ptr<ArrayType>(primalType);
    auto *tangentArray = tt::as_ptr<ArrayType>(tangentType);
    auto *value        = norm.get<Array *>(0);
    Array *zero        = Array::createAt(
        std::source_location::current(),
        camel::rt::detail::valueAllocator(),
        tangentArray,
        value->shapeSpan());
    for (uint64_t i = 0; i < value->numel(); ++i) {
        zero->setSlot(
            i,
            zeroTangent(ctx, primalArray->elemType(), tangentArray->elemType(), value->getSlot(i)),
            tangentArray);
    }
    return rtdata::toSlot(zero);
}

// `tangent/zeros_n(ct, n)`: an array of `n` zeros of the cotangent `ct`'s own shape -- the base a
// transposed read of an element scatters into when the element is not a number (a record, whose
// members are zeroed one by one, and whose array members take the shape of `ct`'s). The length is
// the one the forward half stated.
slot_t __tangent_zeros_n__(ArgsView &with, ArgsView &norm, Context &ctx) {
    (void)with;
    Type *elementType = norm.type(0);
    const Int64 count = norm.get<Int64>(1);
    Type *resultType  = norm.resultType();
    if (count < 0 || resultType == nullptr || resultType->code() != TypeCode::Array) {
        throwRuntimeFault(
            RuntimeDiag::RuntimeError,
            "autodiff: a zero array needs a non-negative length and an array type to answer");
    }
    auto *arrayType = tt::as_ptr<ArrayType>(resultType);
    Array *zero     = Array::createAt(
        std::source_location::current(),
        camel::rt::detail::valueAllocator(),
        arrayType,
        static_cast<size_t>(count));
    for (Int64 i = 0; i < count; ++i) {
        zero->setSlot(
            static_cast<size_t>(i),
            zeroTangent(ctx, elementType, arrayType->elemType(), norm.slot(0)),
            arrayType);
    }
    return rtdata::toSlot(zero);
}

// `tangent/scatter_add_arr(dx, i, dy[, axis])`: `dx` with `dy` added at the position `i` along
// `axis`, which is the call's fourth word and 0 -- the first dimension -- when the call writes no
// fourth word. The reverse of `t[i]` (design principles 7.4, 12.1): the gradient of what a position
// took goes back to that position in the array's gradient. What a position takes is the element it
// names for a rank-1 array -- one slot, the case a three-word call is -- and the whole slab along
// the axis for a higher rank, which is the row of a rank-2 array. `dx` is the zero tangent of the
// array the subscript read: its shape is the array's, its elements give the zeros, so every
// position the subscript did not take keeps the zero it holds.
//
// A read of an open-rank value takes the element itself at a flat position (`__index_arr__`, design
// principles 7.4), so its gradient goes back to that flat position and the bound is the element
// count, not the first dimension's length -- the same two counts `__index_arr__` decides between.
// `dy` is what the read took's tangent: the element's (one slot, not an array) when the read was
// the element, and the slab's (an array) when it was the slab.
slot_t __tangent_scatter_add_arr__(ArgsView &with, ArgsView &norm, Context &ctx) {
    (void)with;
    auto *arrayType        = tt::as_ptr<ArrayType>(norm.type(0));
    auto *base             = norm.get<Array *>(0);
    const Int64 index      = norm.get<Int64>(1);
    const Int64 axisArg    = norm.size() >= 4 ? norm.get<Int64>(3) : 0;
    const Int64 axis       = indexAxis(base, axisArg);
    const auto at          = static_cast<size_t>(axis);
    const bool elementRead = at == 0 && base->rank() > 1 && norm.code(2) != TypeCode::Array;
    const Int64 extent     = elementRead ? static_cast<Int64>(base->numel()) : base->dim(at);
    if (index < 0 || index >= extent) {
        throwRuntimeFault(
            RuntimeDiag::IndexOutOfRange,
            index,
            elementRead ? std::string{"the elements"} : indexDimensionName(at, base->rank()),
            static_cast<size_t>(extent));
    }
    // The gradient carries the element type of the array it is the gradient of: an array created
    // without its type holds bare slots, and the next operator to read it finds no element type
    // at all (the `sum: Unsupported Tensor dtype` of the flip line).
    Array *result = Array::createAt(
        std::source_location::current(),
        camel::rt::detail::valueAllocator(),
        arrayType,
        base->shapeSpan());
    for (uint64_t i = 0; i < base->numel(); ++i) {
        result->setSlot(i, base->getSlot(i), arrayType);
    }
    if (elementRead || base->rank() <= 1) {
        // The position is the element itself, so the gradient of the position is one slot (which
        // is the element's own tangent, an array for an array of arrays).
        const auto slot = static_cast<uint64_t>(index);
        result->setSlot(
            slot,
            addTangent(ctx, arrayType->elemType(), base->getSlot(slot), norm.slot(2)),
            arrayType);
        return rtdata::toSlot(result);
    }
    // A position on a deeper dimension takes the slab along it (a row, for a rank-2 array), so the
    // gradient of that slab goes back to the positions the slab holds, one element at a time.
    auto *const delta          = norm.get<Array *>(2);
    std::vector<int64_t> taken = base->shapeVector();
    taken[at]                  = 1; // the position is one position on that dimension
    if (delta->numel() != numelOf(taken)) {
        throwRuntimeFault(
            RuntimeDiag::RuntimeError,
            std::format(
                "autodiff: the gradient of a position on one dimension has {} elements, the "
                "position takes {}",
                delta->numel(),
                numelOf(taken)));
    }
    const std::vector<int64_t> strides = rowMajorStrides(base->shapeVector());
    const std::vector<Int64> positions{index};
    for (uint64_t i = 0; i < delta->numel(); ++i) {
        const auto dst = static_cast<uint64_t>(
            parentIndexOfTake(static_cast<Int64>(i), taken, strides, at, positions));
        result->setSlot(
            dst,
            addTangent(ctx, arrayType->elemType(), result->getSlot(dst), delta->getSlot(i)),
            arrayType);
    }
    return rtdata::toSlot(result);
}

// `tangent/scatter_take_arr(base, indices, delta[, axis])`: `base` with `delta`'s elements added
// back at the positions the indices name along `axis`, a repeated index accumulating, and 0 -- the
// first dimension -- when the call writes no fourth word. The reverse of `t[idx]`, which takes
// whole slabs along that dimension (design principles 7.4, 12.1): the gradient of the slabs a take
// gathered goes back to where it gathered them, and every other position of `base` keeps the zero
// tangent it holds. `base` is the zero tangent of the array the subscript was taken from: its
// shape is the array's, its elements give the zeros. The indices are discrete, so nothing reaches
// them.
slot_t __tangent_scatter_take_arr__(ArgsView &with, ArgsView &norm, Context &ctx) {
    (void)with;
    auto *arrayType     = tt::as_ptr<ArrayType>(norm.type(0));
    auto *base          = norm.get<Array *>(0);
    auto *indices       = norm.get<Array *>(1);
    auto *delta         = norm.get<Array *>(2);
    const Int64 axisArg = norm.size() >= 4 ? norm.get<Int64>(3) : 0;
    if (base->rank() < 1) {
        throwRuntimeFault(
            RuntimeDiag::RuntimeError,
            "autodiff: the gradient of a take needs an array of rank at least one");
    }
    const Int64 axis           = indexAxis(base, axisArg);
    const auto at              = static_cast<size_t>(axis);
    const Int64 extent         = base->dim(at);
    const size_t take          = static_cast<size_t>(indices->numel());
    std::vector<int64_t> taken = base->shapeVector();
    taken[at]                  = static_cast<int64_t>(take);
    if (delta->numel() != numelOf(taken)) {
        throwRuntimeFault(
            RuntimeDiag::RuntimeError,
            std::format(
                "autodiff: the gradient of a take has {} elements, the take result has {}",
                delta->numel(),
                numelOf(taken)));
    }
    Array *result = Array::createAt(
        std::source_location::current(),
        camel::rt::detail::valueAllocator(),
        arrayType,
        base->shapeSpan());
    for (uint64_t i = 0; i < base->numel(); ++i) {
        result->setSlot(i, base->getSlot(i), arrayType);
    }
    const std::vector<int64_t> strides = rowMajorStrides(base->shapeVector());
    std::vector<Int64> positions(take);
    for (size_t k = 0; k < take; ++k) {
        const Int64 raw = indices->get<Int64>(k);
        if (raw < 0 || raw >= extent) {
            throwRuntimeFault(
                RuntimeDiag::IndexOutOfRange,
                raw,
                indexDimensionName(at, base->rank()),
                static_cast<size_t>(extent));
        }
        positions[k] = raw;
    }
    for (uint64_t i = 0; i < delta->numel(); ++i) {
        const auto dst = static_cast<uint64_t>(
            parentIndexOfTake(static_cast<Int64>(i), taken, strides, at, positions));
        result->setSlot(
            dst,
            addTangent(ctx, arrayType->elemType(), result->getSlot(dst), delta->getSlot(i)),
            arrayType);
    }
    return rtdata::toSlot(result);
}

// `tangent/scatter_slice_arr(dx, like, axis, start, end, step)`: the tangent of `like`
// whose positions the slice takes along `axis` hold dx's elements, and whose other positions are
// the zero tangent of `like`'s elements. The reverse of a slice: the gradient of the elements a
// slice took goes back to their places in the parent's gradient. A slice takes each position at
// most once, so a place is written rather than added. `like` is the primal array the slice was
// taken from: its shape gives the result's, its elements give the zeros, and the result type is
// the tangent of its type. The axis is the slice's own second word, so the adjoint scatters along
// the axis the forward took the elements from, for any rank. A bound the forward left null is
// read here as the same "to this axis' own end" it stood for forward.
slot_t __tangent_scatter_slice_arr__(ArgsView &with, ArgsView &norm, Context &ctx) {
    (void)with;
    (void)ctx;
    Type *const primalType  = norm.type(1);
    Type *const tangentType = norm.resultType() != nullptr
                                  ? norm.resultType()
                                  : camel::core::machineryTangentTypeOf(primalType);
    if (tangentType == nullptr || primalType->code() != TypeCode::Array ||
        tangentType->code() != TypeCode::Array) {
        throwRuntimeFault(
            RuntimeDiag::RuntimeError,
            "autodiff: a sliced gradient needs an array with a tangent");
    }
    auto *const primalArray  = tt::as_ptr<ArrayType>(primalType);
    auto *const tangentArray = tt::as_ptr<ArrayType>(tangentType);
    auto *const like         = norm.get<Array *>(1);
    auto *const dx           = norm.get<Array *>(0);
    const Int64 axis         = sliceAxis(like, norm.get<Int64>(2));
    const auto at            = static_cast<size_t>(axis);
    const SliceRange range =
        sliceRange(like->dim(at), sliceBound(norm, 3), sliceBound(norm, 4), norm.get<Int64>(5));
    const std::vector<int64_t> sliceExtents = slicedExtents(like, at, range);
    if (static_cast<uint64_t>(dx->numel()) != numelOf(sliceExtents) || dx->rank() != like->rank()) {
        throwRuntimeFault(
            RuntimeDiag::RuntimeError,
            std::format(
                "autodiff: the gradient of a slice has {} elements of rank {}, the slice takes "
                "{} elements of rank {}",
                dx->numel(),
                dx->rank(),
                numelOf(sliceExtents),
                like->rank()));
    }
    // The result is the tangent of the parent, so it is created with that type: the value the
    // adjoint hands back states the element type the forward value has (design principles 12.1),
    // and a downstream operator reading a slice's gradient reads that type off the value. An
    // array created without a type holds bare slots and names no element type at all.
    Array *result = Array::createAt(
        std::source_location::current(),
        camel::rt::detail::valueAllocator(),
        tangentArray,
        like->shapeVector());
    // An array whose tangent's element type is `Void` has no element type to take a zero from;
    // its kind's own zero reads the element type the value actually has, and every position the
    // slice does not take holds that zero.
    if (tangentArray->elemType() != nullptr && tangentArray->elemType()->code() == TypeCode::Void) {
        slot_t zero = moduleZeroTangent(ctx, primalType, tangentType, rtdata::toSlot(like));
        for (size_t i = 0; i < like->numel(); ++i) {
            result->set<slot_t>(i, zero, tangentArray);
        }
        scatterSliceGradient(
            result,
            dx,
            sliceExtents,
            like->shapeVector(),
            at,
            range,
            tangentArray);
        return rtdata::toSlot(result);
    }
    for (size_t i = 0; i < like->numel(); ++i) {
        result->set<slot_t>(
            i,
            zeroTangent(
                ctx,
                primalArray->elemType(),
                tangentArray->elemType(),
                like->get<slot_t>(i)),
            tangentArray);
    }
    scatterSliceGradient(result, dx, sliceExtents, like->shapeVector(), at, range, tangentArray);
    return rtdata::toSlot(result);
}

// `tangent/init_arr(dy)` and `tangent/last_arr(dy)`: the two halves the reverse of `append`
// needs. Appending `v` to `xs` makes `y`; the gradient of `y` splits into the gradients of `xs`
// (all but the last element) and of `v` (the last element).
slot_t __tangent_init_arr__(ArgsView &with, ArgsView &norm, Context &ctx) {
    (void)with;
    (void)ctx;
    auto *arrayType = tt::as_ptr<ArrayType>(norm.type(0));
    auto *dy        = norm.get<Array *>(0);
    if (dy->size() == 0) {
        throwRuntimeFault(
            RuntimeDiag::RuntimeError,
            "autodiff: the gradient of an appended array has no element to drop");
    }
    Array *init = Array::createAt(
        std::source_location::current(),
        camel::rt::detail::valueAllocator(),
        dy->size() - 1);
    for (size_t i = 0; i + 1 < dy->size(); ++i) {
        init->set<slot_t>(i, dy->get<slot_t>(i), arrayType);
    }
    return rtdata::toSlot(init);
}

slot_t __tangent_last_arr__(ArgsView &with, ArgsView &norm, Context &ctx) {
    (void)with;
    (void)ctx;
    auto *dy = norm.get<Array *>(0);
    if (dy->size() == 0) {
        throwRuntimeFault(
            RuntimeDiag::RuntimeError,
            "autodiff: the gradient of an appended array has no last element");
    }
    const slot_t element = dy->get<slot_t>(dy->size() - 1);
    rtdata::retainReturnedValue(element);
    return element;
}

// A construction is told what it makes by the type it makes: a tuple, an array or a struct. A fill
// of any other type is a graph a tool built by hand, and is refused as a fault instead of guessed.
static void requireFillTarget(camel::core::type::Type *type) {
    switch (type->code()) {
    case TypeCode::Tuple:
    case TypeCode::Array:
    case TypeCode::Struct:
        return;
    default:
        break;
    }
    throwRuntimeFault(
        RuntimeDiag::RuntimeError,
        std::format("a construction's target type '{}' is not one a fill makes", type->toString()));
}

// A construction as an ordinary operator (`fill::<T, ...F>` of `lib/std/prelude.cml`; plan
// 2.3, step 2). The first ordinary operand is the template -- one constant of the target type per
// construction site, made by the compiler -- and the rest are the field values, in the order the
// call gives them; the `with` arguments, when there are any, state the component each field fills
// (one `int` per field, in that same order), which is the shape the declaration writes and the one
// a field order the aggregate cannot spell needs (plan 2.3, step 3). `with` is what configures the
// function (which function this is, and the order), and what a construction is made of is the data
// of this call, so it is an ordinary parameter. The node's two payload facts are that order and the
// fill kind, and neither is left to the payload now: the kind is the target type's own, and the
// order is the call's own `with` list (no `with` argument: component order). The template is cloned
// rather than written to, which is what a FILL did with its constant too.
slot_t __fill_value__(ArgsView &with, ArgsView &norm, Context &ctx) {
    (void)ctx;
    Type *type = norm.resultType();
    GUARD(type != nullptr, "a construction must state the type it makes.");
    GUARD(isGCTraced(type->code()), "a construction's target type is not GC-traced.");
    GUARD(norm.size() >= 1, "a construction must read its template.");
    Object *templateValue = norm.get<Object *>(0);
    GUARD(templateValue != nullptr, "a construction's template value is null.");
    const size_t fieldCount = norm.size() - 1;
    if (with.size() > 0) {
        // The components the fields fill, as the declaration states them: one `int` per field, in
        // the order the fields are given. A count that does not match, or a component the target
        // does not have, is a graph a tool built by hand -- the compiler writes the same list it
        // wrote into a FILL's payload, so a call it builds states a permutation of the components.
        GUARD(
            with.size() == fieldCount,
            "a construction's field order states one component per field.");
        // The components the target has: a construction may fill some of them and leave the
        // rest as the template has them, so the order is bounded by the target, not by the
        // number of values.
        size_t componentCount = 0;
        switch (type->code()) {
        case TypeCode::Tuple:
            componentCount = static_cast<TupleType *>(type)->size();
            break;
        case TypeCode::Struct:
            componentCount = static_cast<StructType *>(type)->size();
            break;
        case TypeCode::Array:
            componentCount = static_cast<Array *>(templateValue)->size();
            break;
        default:
            break;
        }
        for (size_t i = 0; i < fieldCount; ++i) {
            const Int64 at = with.get<Int64>(i);
            GUARD(
                at >= 0 && static_cast<size_t>(at) < componentCount,
                "a construction's field order names a component the target does not have.");
        }
    }
    requireFillTarget(type);
    // The generic clone has no site-aware entry; the template copy stays on the value heap.
    Object *made = templateValue->clone(camel::rt::detail::valueAllocator(), type, false);
    GUARD(made != nullptr, "a construction's target value is null.");
    // Neither the components nor the values are gathered into an array first: the component at
    // step k is the order's k-th entry (k itself when the call states no order), and the value is
    // the call's (k + 1)-th ordinary operand.
    camel::core::rtdata::writeRuntimeFillSlots(
        made,
        type,
        fieldCount,
        [&with](size_t k) { return k < with.size() ? with.get<Int64>(k) : static_cast<Int64>(k); },
        [&norm](size_t k) { return norm.slot(k + 1); });
    return rtdata::toSlot(made);
}

// A member read as an ordinary operator (`access::<T, U>` of `lib/std/prelude.cml`; plan 2.3,
// step 2). The position or the name is the operator's compile-time parameter and a `with`
// argument of the call -- an `int` for the element of a tuple, a `string` for the field of a
// struct -- and the call's one ordinary operand is the value it reads. Which of the two it is
// stays the member's own type: the
// with argument's type says whether a member is read by place or by name. The builder refuses a
// member read whose operand count is not this shape (`Builder::memberReadNodeOf`), so a call that
// reaches here has one value, and the two count guards below are the kernel's own invariant. The
// place and the name are the builder's, out of the value's own type: a source call of the operator
// is refused before a node is built (its declaration is generic over the value's type, and the
// printer says why), and `Builder::memberReadNodeOf` writes the member the type has as a constant
// `with` argument. So the two reports below are the kernel's guard for a graph a tool builds by
// hand, not a fault the language raises: the record states that a read cannot fault, which is what
// the `ACCS` kind answered and what the declaration now states (design principles 3.6). The
// index report is where `[]` reports the same one of the same value (`:op/idx_str`); the field
// report is this read's own, because a field name is static and only a graph built by hand can
// carry one the type does not have. Either way the call is left without a value instead of
// aborting the process.
slot_t __access_value__(ArgsView &with, ArgsView &norm, Context &ctx) {
    (void)ctx;
    GUARD(
        norm.size() == 1,
        std::format(
            "a member read reads one value: this one has {} ordinary and {} context operands.",
            norm.size(),
            with.size()));
    GUARD(with.size() == 1, "a member read takes its member as a with argument.");
    if (with.code(0) == TypeCode::String) {
        String *key = with.get<String *>(0);
        GUARD(key != nullptr, "a member read by name must read a name.");
        auto *object = norm.get<Struct *>(0);
        GUARD(object != nullptr, "a member read by name must read a struct.");
        auto *structType = norm.type(0);
        GUARD(structType != nullptr, "a member read must state the type it reads.");
        if (!object->has(key->view(), structType)) {
            throwRuntimeFault(RuntimeDiag::FieldNotFound, std::string(key->view()));
        }
        const slot_t member = object->get<slot_t>(std::string(key->view()), structType);
        rtdata::retainReturnedValue(member);
        return member;
    }
    const Int64 at = with.get<Int64>(0);
    auto *tuple    = norm.get<Tuple *>(0);
    GUARD(tuple != nullptr, "a member read by place must read a tuple.");
    if (at < 0 || static_cast<uint64_t>(at) >= tuple->size()) {
        throwRuntimeFault(RuntimeDiag::IndexOutOfRange, at, "a tuple", tuple->size());
    }
    const slot_t member = tuple->get<slot_t>(static_cast<size_t>(at));
    rtdata::retainReturnedValue(member);
    return member;
}
