// Copyright (c) the OpenCML Organization
// SPDX-License-Identifier: MIT

/*
 * Operators over the tagged forms `T?` and `T!`; see tagged.h.
 *
 * None of the lowerings faults, `__unwrap__` excepted: it is the checked unwrap, silent on a value
 * and an internal error on the null slot, and only a machine the compiler builds writes it (see its
 * definition below). `fail` is the one library operator here that does fault, and it is how a
 * program raises a fault of its own. The three that take a part out of a value are only ever placed
 * in the branch arm their tag selects; applied to the other case they return the zero slot, so a
 * pass that evaluates one early changes nothing as long as its result is used in that arm.
 */

#include "camel/utils/number_text.h"
#include "tagged.h"
#include "camel/core/context/context.h"
#include "camel/core/rtdata/tagged.h"
#include "camel/core/type/composite/struct.h"
#include "camel/core/type/composite/tuple.h"
#include "camel/core/type/resolver.h"

#include "camel/core/error/runtime.h"
#include "camel/execute/fault_isolation.h"

#include <charconv>
#include <optional>
#include <sstream>
#include <string>

namespace mm = camel::core::mm;
using namespace camel::core::context;
using namespace camel::core::rtdata;
using namespace camel::core::type;

slot_t __is_null__(ArgsView &with, ArgsView &norm, Context &ctx) {
    return toSlot<Bool>(isNullValue(norm.slot(0)));
}

slot_t __null_value__(ArgsView &with, ArgsView &norm, Context &ctx) {
    return nullablePayload(norm.slot(0));
}

slot_t __unwrap__(ArgsView &with, ArgsView &norm, Context &ctx) {
    const slot_t value = norm.slot(0);
    // The checked sibling of `:op/tag_null_value`, and the only operator of this file that refuses:
    // it is placed where the tag has already been read and the value selected, so the null slot
    // here is a state the compiler promised not to produce. It is reported rather than handed on as
    // the zero slot, because a zero slot is a value of the right shape: the reader could not tell
    // "the slot was never written" from "the slot holds zero", and a defect that reads as a value is
    // refused here.
    if (value == NullSlot) {
        Type *type = norm.type(0);
        throw camel::core::error::RuntimeFault(
            camel::core::error::RuntimeDiag::NullSlotUnwrapped,
            {type != nullptr ? type->toString() : std::string("T?")});
    }
    return nullablePayload(value);
}

slot_t __is_error__(ArgsView &with, ArgsView &norm, Context &ctx) {
    return toSlot<Bool>(isErrorValue(norm.slot(0)));
}

slot_t __error_value__(ArgsView &with, ArgsView &norm, Context &ctx) {
    return falliblePayload(norm.slot(0));
}

slot_t __error_info__(ArgsView &with, ArgsView &norm, Context &ctx) {
    return fallibleError(norm.slot(0));
}

slot_t __throw__(ArgsView &with, ArgsView &norm, Context &ctx) {
    return makeFailed(norm.slot(0));
}

slot_t __error_new__(ArgsView &with, ArgsView &norm, Context &ctx) {
    const auto text = [&](size_t index) {
        String *str = index < norm.size() ? norm.get<String *>(index) : nullptr;
        return str ? str->toString() : std::string();
    };
    // `error('Kind')`: the message was left out, so the second string is the position of the call,
    // which the compiler appends after the arguments the program wrote.
    if (norm.size() == 2) {
        return makeErrorInfo(text(0), std::string(), text(1));
    }
    return makeErrorInfo(text(0), text(1), text(2));
}

slot_t __fail__(ArgsView &with, ArgsView &norm, Context &ctx) {
    const auto text = [](ArgsView &args, size_t index) {
        if (index >= args.size()) {
            return std::string();
        }
        String *str = args.get<String *>(index);
        return str ? str->toString() : std::string();
    };
    // A fault the program raises itself: it is reported where the call stands, as the fault of
    // any operator is, and the kind and the message are the two ordinary arguments the call gives
    // (design principles 3.9). The call has no value, so there is nothing to return.
    //
    // A third argument is the position the error it takes the place of records -- `x!` takes a
    // failed value out and raises the error as a fault, and the error structure holds where it was
    // made as text (design principles 3.9). It travels as a note: the report stands at the `!`, and
    // the place the error was made is said beside it. Nothing is resolved, so an empty argument
    // adds nothing.
    const std::string madeAt = text(norm, 2);
    std::vector<std::string> notes;
    if (!madeAt.empty()) {
        notes.push_back("the error was made here: " + madeAt);
    }
    throw camel::core::error::RuntimeFault(
        camel::core::error::RuntimeDiag::ProgramFault,
        {text(norm, 1)},
        "",
        nullptr,
        {},
        camel::core::error::RuntimeFaultPolicy::AbortCurrentExecution,
        {},
        text(norm, 0),
        std::move(notes));
}

namespace {

/// `parse_int` and `parse_float` read a number under the rule of the conversion functions
/// (design principles 5.1): the whole string must be one number, without blanks around it.
/// What is a fault there is an error value here.
template <typename T>
slot_t parseNumber(ArgsView &norm, const TupleType *resultType, const char *what, const char *op) {
    String *str           = norm.get<String *>(0);
    const std::string raw = str ? str->toString() : std::string();
    T value{};
    camel::utils::NumberTextStatus status;
    if constexpr (std::is_floating_point_v<T>) {
        status = camel::utils::parseWholeFloat<T>(raw, value);
    } else {
        status = camel::utils::parseWholeInteger<T>(raw, value);
    }
    switch (status) {
    case camel::utils::NumberTextStatus::Ok:
        return makeOk(toSlot<T>(value), resultType);
    case camel::utils::NumberTextStatus::OutOfRange:
        return makeError("ParseError", "'" + raw + "' is out of the range of " + what, op);
    default:
        return makeError("ParseError", "'" + raw + "' is not " + what, op);
    }
}

} // namespace

slot_t __parse_int__(ArgsView &with, ArgsView &norm, Context &ctx) {
    static const TupleType *resultType = TupleType::fallible(Type::Int64());
    return parseNumber<Int64>(norm, resultType, "an integer", "<parse_int>");
}

slot_t __parse_float__(ArgsView &with, ArgsView &norm, Context &ctx) {
    static const TupleType *resultType = TupleType::fallible(Type::Float64());
    return parseNumber<Float64>(norm, resultType, "a number", "<parse_float>");
}

std::vector<oper_group_ptr_t> getTaggedOperatorGroups() {
    using std::nullopt;
    using std::optional;
    // One argument of a tagged form; `result` gives the type taken out of it.
    const auto opening = [](const char *signature, TupleType::Tag tag, auto result) {
        return DynamicFuncTypeResolver::create(
            {{0, {}}, {1, {false}}},
            signature,
            [tag, result](const type_vec_t &, const type_vec_t &norm)
                -> optional<Type *> {
                TupleType *tagged = asTagged(norm[0]);
                if (tagged == nullptr || tagged->tag() != tag) {
                    return nullopt;
                }
                return result(tagged);
            });
    };
    const std::vector<oper_group_ptr_t> groups = {
        // ======= Lowering targets of ??, !!, -> and the match patterns =======
        OperatorGroup::create(
            "__is_null__",
            {{"std:op/tag_is_null",
              opening(
                  "(value: T?) => bool",
                  TupleType::Tag::Nullable,
                  [](TupleType *) { return Type::Bool(); })}}),
        OperatorGroup::create(
            "__null_value__",
            {{"std:op/tag_null_value",
              opening(
                  "(value: T?) => T",
                  TupleType::Tag::Nullable,
                  [](TupleType *type) { return type->payloadType(); })}}),
        // The same type rule as `__null_value__`, and the one of the two that reads the tag itself:
        // a null is the compiler's defect, reported as one (see __unwrap__ above). A program cannot
        // declare this name; the machine the compiler builds writes the call.
        OperatorGroup::create(
            "__unwrap__",
            {{"std:op/tag_unwrap",
              opening(
                  "(value: T?) => T",
                  TupleType::Tag::Nullable,
                  [](TupleType *type) { return type->payloadType(); })}}),
        OperatorGroup::create(
            "__is_error__",
            {{"std:op/tag_is_error",
              opening(
                  "(value: T!) => bool",
                  TupleType::Tag::Fallible,
                  [](TupleType *) { return Type::Bool(); })}}),
        OperatorGroup::create(
            "__error_value__",
            {{"std:op/tag_error_value",
              opening(
                  "(value: T!) => T",
                  TupleType::Tag::Fallible,
                  [](TupleType *type) { return type->payloadType(); })}}),
        OperatorGroup::create(
            "__error_info__",
            {{"std:op/tag_error_info",
              opening(
                  "(value: T!) => Error",
                  TupleType::Tag::Fallible,
                  [](TupleType *) -> Type * { return errorType(); })}}),
        OperatorGroup::create(
            "__throw__",
            {{"std:op/tag_throw",
              StaticFuncTypeResolver::create(
                  {},
                  {{errorType(), false}},
                  TupleType::fallible(Type::Void()))}}),
        // ======= Library =======
        // error(kind, message): the compiler appends the position of the call as a third
        // argument (GIR builder, visitLinkNode).
        OperatorGroup::create(
            "error",
            {{"std:op/error_new",
              DynamicFuncTypeResolver::create(
                  {{0, {}}, {-1, {}}},
                  "(kind: string, message: string) => Error",
                  [](const type_vec_t &, const type_vec_t &norm) -> optional<Type *> {
                      if (norm.size() != 2 && norm.size() != 3) {
                          return nullopt;
                      }
                      for (Type *type : norm) {
                          if (type->code() != TypeCode::String) {
                              return nullopt;
                          }
                      }
                      return errorType();
                  })}}),
        // fail('Kind', message): the program's own premise check (design principles 3.9). The
        // kind is the with-argument it writes, the message its argument, and the result is the
        // bottom type `never`: the call gives no value, so it may stand where any type is
        // expected and a branch arm that raises the fault leaves the branch's type to the other
        // arm. It is the fault of an operator, raised where the call is written and isolatable
        // by `attempt`; like every other computation it happens only where its value is wanted,
        // and it is no effect of its own.
        // The rule of `fail` is the declaration of stdlib/prelude.cml: the kind and the message
        // are ordinary arguments and the result is the bottom type `never`. The entry states the
        // signature so that a call may leave the message out, which is read from the declaration's
        // default; the group's entries are one signature, so every call means that declaration.
        // A third string is the position of the error a take raised as this fault, which the
        // builder of a take adds; a program writes two arguments, and programs that predate that
        // position keep meaning the same call.
        OperatorGroup::create(
            "fail",
            {{"std:op/fail",
              DynamicFuncTypeResolver::create(
                  {{0, {}}, {-1, {}}},
                  "(kind: string, message: string) => never",
                  [](const type_vec_t &, const type_vec_t &norm) -> optional<Type *> {
                      if (norm.empty() || norm.size() > 3) {
                          return nullopt;
                      }
                      for (Type *type : norm) {
                          if (type->code() != TypeCode::String) {
                              return nullopt;
                          }
                      }
                      return Type::Never();
                  })}}),
        // Fault isolation (design principles 3.9): `attempt(f)` is a function transform. It
        // gives the function whose parameters are `f`'s and whose result is `f`'s result plus
        // `!`; the builder makes that value and the marked call it holds is the node the
        // schedulers run themselves, which no program writes.
        OperatorGroup::create(
            camel::execute::kFaultIsolationName,
            {{std::string(camel::execute::kAttemptTransformUri),
              DynamicFuncTypeResolver::create(
                  {{0, {}}, {1, {false}}},
                  "(f: (...args: A) => T) => ((...args: A) => T!)",
                  [](const type_vec_t &with, const type_vec_t &norm) -> optional<Type *> {
                      return camel::execute::resolveAttemptTransformType(with, norm);
                  })}}),
        // The marked call itself, the body of the value `attempt(f)` gives. No program writes
        // this name: the builder synthesises the call (Builder::attemptFunctionValue), and the
        // schedulers run the node it resolves to themselves ("std:mark/...").
        OperatorGroup::create(
            camel::execute::kFaultIsolationOperatorName,
            {{std::string(camel::execute::kFaultIsolationUri),
              DynamicFuncTypeResolver::create(
                  {{0, {}}, {-1, {}}},
                  "(f: (...args: A) => T, ...args: A) => T!",
                  [](const type_vec_t &with, const type_vec_t &norm) -> optional<Type *> {
                      return camel::execute::resolveFaultIsolationType(with, norm);
                  })}}),
        // The rule of `parse_int` is the declaration of stdlib/prelude.cml.
        OperatorGroup::create("parse_int", {}),
        // The rule of `parse_float` is the declaration of stdlib/prelude.cml.
        OperatorGroup::create("parse_float", {}),
    };
    return groups;
}
