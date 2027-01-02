// Copyright (c) the OpenCML Organization
// SPDX-License-Identifier: MIT

#include "camel/core/type/resolver.h"

#include "camel/core/error/diagnostics/messages/semantic.h"
#include "camel/core/type/composite/array.h"
#include "camel/core/type/composite/func.h"
#include "camel/core/type/composite/tuple.h"
#include "camel/core/type/typecall.h"
#include "camel/core/type/typevar.h"
#include "camel/utils/assert.h"

#include <algorithm>
#include <cctype>
#include <type_traits>

using namespace camel::core::type;

namespace {

/// Whether a parameter takes an argument of the given value type. A nullable parameter takes an
/// untyped value (`null`, or a declaration's omitted default that arrives as `void`), including
/// one whose payload waits for a call-time value, as the runtime and the GIR read it.
bool acceptsArgument(Type *parameter, Type *argument) {
    if (parameter == nullptr || argument == nullptr) {
        return false;
    }
    if (parameter->assignableFrom(argument)) {
        return true;
    }
    return argument->code() == TypeCode::Void && asNullable(parameter) != nullptr;
}

/// The text without the blanks at either end.
std::string trimmed(const std::string &text) {
    const size_t first = text.find_first_not_of(" \t\r\n");
    if (first == std::string::npos) {
        return {};
    }
    return text.substr(first, text.find_last_not_of(" \t\r\n") - first + 1);
}

/// The index of the bracket that closes the one at `open`, or npos. The three bracket kinds nest
/// inside one another and each list is balanced, so counting the opening bracket's own character
/// finds its partner (`<m: Map<K, V>>` closes at the last `>`).
size_t closingBracketOf(const std::string &text, size_t open) {
    const char close = text[open] == '(' ? ')' : text[open] == '[' ? ']' : text[open] == '{' ? '}' : '>';
    int depth        = 0;
    for (size_t i = open; i < text.size(); ++i) {
        if (text[i] == '=' && i + 1 < text.size() && text[i + 1] == '>') {
            ++i; // the `>` of `=>` closes nothing
            continue;
        }
        if (text[i] == text[open]) {
            ++depth;
        } else if (text[i] == close && --depth == 0) {
            return i;
        }
    }
    return std::string::npos;
}

/// The index of the `=>` that separates a signature's parameters from its result: the last one
/// outside every bracket group. The `=>` of a function type written as a parameter
/// (`<f: (acc: U, item: T) => U>`) is inside a group and is not the one.
size_t resultArrowOf(const std::string &text) {
    int depth       = 0;
    size_t arrow    = std::string::npos;
    for (size_t i = 0; i < text.size(); ++i) {
        const char c = text[i];
        if (c == '=' && i + 1 < text.size() && text[i + 1] == '>') {
            if (depth == 0) {
                arrow = i;
            }
            ++i;
            continue;
        }
        if (c == '(' || c == '[' || c == '{' || c == '<') {
            ++depth;
        } else if (c == ')' || c == ']' || c == '}' || c == '>') {
            --depth;
        }
    }
    return arrow;
}

/// The name the parameter `text` writes at its head: `key: K`, `...rest: U...`, `args?: (...)`,
/// `var n: int`. Empty when it writes none, or writes a parameter that is never given by name
/// (a rest parameter collects the arguments left over at the call).
std::string parameterNameOf(const std::string &text) {
    const std::string part = trimmed(text);
    if (part.empty() || part.starts_with("...")) {
        return {};
    }
    size_t at = part.starts_with("var ") ? 4 : 0;
    while (at < part.size() && std::isspace(static_cast<unsigned char>(part[at]))) {
        ++at;
    }
    const size_t start = at;
    if (at >= part.size() || !(std::isalpha(static_cast<unsigned char>(part[at])) || part[at] == '_')) {
        return {};
    }
    while (at < part.size() &&
           (std::isalnum(static_cast<unsigned char>(part[at])) || part[at] == '_')) {
        ++at;
    }
    const std::string name = part.substr(start, at - start);
    while (at < part.size() && std::isspace(static_cast<unsigned char>(part[at]))) {
        ++at;
    }
    if (at < part.size() && part[at] == '?') {
        ++at;
        while (at < part.size() && std::isspace(static_cast<unsigned char>(part[at]))) {
            ++at;
        }
    }
    return at < part.size() && part[at] == ':' ? name : std::string();
}

/// The names of the parameters written between brackets, split at the commas that are not nested:
/// false when one of them writes no name.
bool namesOfList(const std::string &text, std::vector<std::string> &names) {
    size_t at = 0;
    for (;;) {
        int depth         = 0;
        size_t comma      = std::string::npos;
        for (size_t i = at; i < text.size(); ++i) {
            const char c = text[i];
            if (c == '=' && i + 1 < text.size() && text[i + 1] == '>') {
                ++i;
                continue;
            }
            if (c == '(' || c == '[' || c == '{' || c == '<') {
                ++depth;
            } else if (c == ')' || c == ']' || c == '}' || c == '>') {
                --depth;
            } else if (c == ',' && depth == 0) {
                comma = i;
                break;
            }
        }
        const std::string part = trimmed(text.substr(at, comma == std::string::npos ? comma : comma - at));
        if (part.empty()) {
            if (comma == std::string::npos) {
                return true; // an empty list
            }
            return false; // a parameter left out
        }
        const std::string name = parameterNameOf(part);
        if (name.empty()) {
            return false;
        }
        names.push_back(name);
        if (comma == std::string::npos) {
            return true;
        }
        at = comma + 1;
    }
}

/// The declared signature as an operator's type: closed, with its parameter names, var marks
/// kept.
FunctionType *closedSignature(FunctionType *declared) {
    GUARD(declared->hasExitType(), "A declared operator has a result type");
    FunctionTypeFactory factory;
    for (size_t i = 0; i < declared->withTypesCount(); ++i) {
        if (declared->hasWithRest() && i + 1 == declared->withTypesCount()) {
            // The pack's element type (`with <...slots: int>`) is part of the signature too; the
            // slot states it, and a rule that dropped it took any `with` argument the pack holds.
            factory.addWithRest(std::string(declared->argNameAt(i)), declared->withTypeAt(i));
            continue;
        }
        // A parameter the declaration marks `constas` (or one a rule's query marks as a value the
        // compiler must compute) keeps that mark: closing a signature rebuilds it, and the rebuild
        // is the same signature, so every property of a parameter has to be written again here.
        if (declared->withIsConstasAt(i)) {
            factory.addWithConstasArg(std::string(declared->argNameAt(i)), declared->withTypeAt(i));
        } else {
            factory.addWithArg(
                std::string(declared->argNameAt(i)),
                declared->withTypeAt(i),
                declared->withIsVarAt(i),
                declared->withNeedsCompileTimeAt(i));
        }
    }
    for (size_t i = 0; i < declared->normTypesCount(); ++i) {
        const std::string name(declared->argNameAt(declared->withTypesCount() + i));
        if (declared->hasRest() && i + 1 == declared->normTypesCount()) {
            factory.addRestArg(name, declared->restPack());
            continue;
        }
        if (declared->normIsConstasAt(i)) {
            factory.addConstasArg(name, declared->normTypeAt(i));
        } else {
            factory.addNormArg(name, declared->normTypeAt(i), declared->normIsVarAt(i));
        }
    }
    factory.setExitType(declared->exitType());
    factory.setResources(declared->resources());
    return factory.build();
}

/// The signature without its packs: the parameters a call writes by name, which are what the
/// arguments are matched against.
FunctionType *withoutPacks(FunctionType *declared) {
    FunctionTypeFactory factory;
    const size_t withCount = declared->withTypesCount() - (declared->hasWithRest() ? 1 : 0);
    const size_t normCount = declared->normTypesCount() - (declared->hasRest() ? 1 : 0);
    for (size_t i = 0; i < withCount; ++i) {
        // A parameter the declaration marks `constas` (or one a rule's query marks as a value the
        // compiler must compute) keeps that mark: closing a signature rebuilds it, and the rebuild
        // is the same signature, so every property of a parameter has to be written again here.
        if (declared->withIsConstasAt(i)) {
            factory.addWithConstasArg(std::string(declared->argNameAt(i)), declared->withTypeAt(i));
        } else {
            factory.addWithArg(
                std::string(declared->argNameAt(i)),
                declared->withTypeAt(i),
                declared->withIsVarAt(i),
                declared->withNeedsCompileTimeAt(i));
        }
    }
    for (size_t i = 0; i < normCount; ++i) {
        const std::string normName(declared->argNameAt(declared->withTypesCount() + i));
        if (declared->normIsConstasAt(i)) {
            factory.addConstasArg(normName, declared->normTypeAt(i));
        } else {
            factory.addNormArg(normName, declared->normTypeAt(i), declared->normIsVarAt(i));
        }
    }
    factory.setExitType(declared->exitType());
    factory.setResources(declared->resources());
    return factory.build();
}

} // namespace

bool camel::core::type::namesOfSignature(
    const FunctionType *funcType, std::vector<std::string> &with, std::vector<std::string> &norm) {
    if (funcType == nullptr || !funcType->hasArgNames()) {
        return false;
    }
    std::vector<std::string> withNames, normNames;
    for (size_t i = 0; i < funcType->withTypesCount(); ++i) {
        const std::string name(funcType->argNameAt(i));
        if (name.empty()) {
            return false;
        }
        withNames.push_back(name);
    }
    for (size_t i = 0; i < funcType->normTypesCount(); ++i) {
        const std::string name(funcType->argNameAt(funcType->withTypesCount() + i));
        if (name.empty()) {
            return false;
        }
        normNames.push_back(name);
    }
    with = std::move(withNames);
    norm = std::move(normNames);
    return true;
}

bool camel::core::type::namesOfSignatureText(
    const std::string &text, std::vector<std::string> &with, std::vector<std::string> &norm) {
    const size_t arrow = resultArrowOf(text);
    if (arrow == std::string::npos) {
        return false; // not a signature: nothing says which parameters it has
    }
    const std::string head = text.substr(0, arrow);
    size_t at              = 0;
    std::vector<std::string> withNames, normNames;
    if (at < head.size() && head[at] == '<') {
        const size_t close = closingBracketOf(head, at);
        if (close == std::string::npos || !namesOfList(head.substr(at + 1, close - at - 1), withNames)) {
            return false;
        }
        at = close + 1;
    }
    while (at < head.size() && std::isspace(static_cast<unsigned char>(head[at]))) {
        ++at;
    }
    if (at >= head.size() || head[at] != '(') {
        return false;
    }
    const size_t close = closingBracketOf(head, at);
    if (close == std::string::npos || !namesOfList(head.substr(at + 1, close - at - 1), normNames)) {
        return false;
    }
    with = std::move(withNames);
    norm = std::move(normNames);
    return true;
}

DeclaredFuncTypeResolver::DeclaredFuncTypeResolver(FunctionType *declared, std::string pack)
    : funcType_(closedSignature(declared)), pack_(std::move(pack)) {
    prepare();
}

DeclaredFuncTypeResolver::DeclaredFuncTypeResolver(DeclaredSignatureSource source, std::string pack)
    : source_(std::move(source)), pack_(std::move(pack)) {}

void DeclaredFuncTypeResolver::materialize() const {
    std::call_once(once_, [this] {
        if (funcType_ == nullptr) {
            funcType_ = closedSignature(source_());
            source_   = {};
        }
        prepare();
    });
}

void DeclaredFuncTypeResolver::prepare() const {
    if (pack_.empty() && funcType_->restPack() != nullptr) {
        pack_ = static_cast<TypeVarType *>(funcType_->restPack())->name();
    }
    for (Type *param : funcType_->withTypesSpan()) {
        collectBindableTypeVars(param, bindable_);
    }
    for (Type *param : funcType_->normTypesSpan()) {
        collectBindableTypeVars(param, bindable_);
    }
    collectBindableTypeVars(funcType_->exitType(), bindable_);
    // The pack variable is bound by the arguments of the rest parameter, not written by a call
    // and not read from a fixed parameter.
    bindable_.erase(std::remove(bindable_.begin(), bindable_.end(), pack_), bindable_.end());
    generic_ = !bindable_.empty();
    if (funcType_->hasRest() || funcType_->hasWithRest()) {
        core_ = std::make_shared<DeclaredFuncTypeResolver>(withoutPacks(funcType_), pack_);
    }
}

Type *DeclaredFuncTypeResolver::streamWhereAValueIsRead(
    const type_vec_t &with, const type_vec_t &norm) const {
    // Each argument stands in the position its parameter writes, and whether a stream may stand
    // there is the type layer's question (`streamInValuePosition`): this walks the declaration and
    // asks it, so the answer a call's parameters and a call's arguments get is the same answer.
    const auto first = [&](const type_vec_t &types, bool isWith) -> Type * {
        const size_t count = isWith ? type()->withTypesCount() : type()->normTypesCount();
        for (size_t i = 0; i < types.size() && i < count; ++i) {
            Type *position = isWith ? type()->withTypeAt(i) : type()->normTypeAt(i);
            if (Type *stream = streamInValuePosition(valueTypeOf(types[i]), position)) {
                return stream;
            }
        }
        return nullptr;
    };
    if (Type *stream = first(with, true)) {
        return stream;
    }
    return first(norm, false);
}

std::optional<FuncTypeResolver::Rejection> DeclaredFuncTypeResolver::explainCallRejection(
    const type_vec_t &types, Type *expectedResult, const type_vec_t &with, const type_vec_t &norm,
    static_args_t normStatics) const {
    (void)expectedResult;
    (void)normStatics;
    // A call that wrote its variables named the instance it wants: that instance is the question
    // `resolveForCall` answers, and the declaration is the question here only when the call did
    // not write them.
    if (!types.empty()) {
        return std::nullopt;
    }
    if (Type *stream = streamWhereAValueIsRead(with, norm)) {
        return Rejection{
            "'" + stream->toString() + "' stands where this declaration reads a value",
            camel::core::error::SemanticDiag::StreamInValuePosition,
            {stream->toString()}};
    }
    return std::nullopt;
}

std::optional<FunctionType *> DeclaredFuncTypeResolver::resolve(
    const type_vec_t &with, const type_vec_t &norm) const {
    // Whether the declaration has a pack, and the variables it holds, are read off its signature:
    // a rule read back from a record materializes the signature on its first question, which may
    // be this one.
    (void)type();
    // A stream does not stand where a value is read (design reference repetition 5,
    // docs/reference/repetition.cn.md:107): the declaration's parameter is the
    // position, and only a stream parameter asks for a stream. The rejection is the rule's own
    // (`explainCallRejection`), so the call is told the repair the page writes and not only that
    // no overload fitted.
    if (streamWhereAValueIsRead(with, norm) != nullptr) {
        return std::nullopt;
    }
    if (core_ != nullptr) {
        // A pack takes the arguments written beyond the fixed ones, of any types, and the
        // instance is the signature with one parameter for each of them, as a call with that
        // many arguments would write it.
        const size_t fixedWith = core_->type()->withTypesCount();
        const size_t fixedNorm = core_->type()->normTypesCount();
        if ((type()->hasWithRest() ? with.size() < fixedWith : with.size() != fixedWith) ||
            (type()->hasRest() ? norm.size() < fixedNorm : norm.size() != fixedNorm)) {
            return std::nullopt;
        }
        const auto fixed = core_->resolve(
            type_vec_t(with.begin(), with.begin() + fixedWith),
            type_vec_t(norm.begin(), norm.begin() + fixedNorm));
        if (!fixed.has_value()) {
            return std::nullopt;
        }
        FunctionTypeFactory factory;
        for (size_t i = 0; i < with.size(); ++i) {
            factory.addWithArg(
                i < fixedWith ? std::string((*fixed)->argNameAt(i)) : "__w" + std::to_string(i),
                i < fixedWith ? (*fixed)->withTypeAt(i) : valueTypeOf(with[i]), false);
        }
        for (size_t i = 0; i < norm.size(); ++i) {
            factory.addNormArg(
                i < fixedNorm ? std::string((*fixed)->argNameAt(fixedWith + i))
                              : "__n" + std::to_string(i),
                i < fixedNorm ? (*fixed)->normTypeAt(i) : valueTypeOf(norm[i]), false);
        }
        Type *exit = (*fixed)->exitType();
        if (!pack_.empty()) {
            // The pack is the types of the arguments the rest parameter took.
            std::vector<Type *> members;
            for (size_t i = fixedNorm; i < norm.size(); ++i) {
                members.push_back(valueTypeOf(norm[i]));
            }
            const type_bindings_t bound{{pack_, TypeCallType::makePack(members)}};
            exit = substituteTypeVars(exit, bound);
        }
        factory.setExitType(exit);
        factory.setResources((*fixed)->resources());
        return factory.build();
    }
    if (with.size() != type()->withTypesCount() || norm.size() != type()->normTypesCount()) {
        return std::nullopt; // reject
    }
    if (!generic_) {
        for (size_t i = 0; i < with.size(); ++i) {
            if (!acceptsArgument(type()->withTypeAt(i), valueTypeOf(with[i]))) {
                return std::nullopt;
            }
        }
        for (size_t i = 0; i < norm.size(); ++i) {
            if (!acceptsArgument(type()->normTypeAt(i), valueTypeOf(norm[i]))) {
                return std::nullopt;
            }
        }
        return type();
    }
    // The variables are what the arguments say they are; a call that leaves one open is not a
    // use of the operator (nothing decides the code it runs on), so it is rejected here and
    // reported at the call as the mismatch it is. An argument that states no element type is one
    // of those: the empty literal `[]` describes the variable standing at its element type as
    // `void`, and `void` is the "no value" marker rather than an element type, so the position the
    // literal stands in is not one that can fix the variable (design principles 7.1, 7.2). A
    // variable that no parameter stands a type at is another question, answered where it is
    // bound: a callback that gives nothing is a value of `void`, not an element type nobody
    // stated.
    // A variable another argument states is fixed by that one (the join of the arguments that give
    // it: the `void` of an empty literal constrains nothing); it is refused only when nothing
    // else gives it a type.
    std::vector<std::string> unstated;
    for (size_t i = 0; i < with.size(); ++i) {
        if (const auto name = unstatedBindingOf(type()->withTypeAt(i), valueTypeOf(with[i]));
            !name.empty()) {
            unstated.push_back(name);
        }
    }
    for (size_t i = 0; i < norm.size(); ++i) {
        if (const auto name = unstatedBindingOf(type()->normTypeAt(i), valueTypeOf(norm[i]));
            !name.empty()) {
            unstated.push_back(name);
        }
    }
    // A fixed-extent array argument states the extent it was written at, not the open array type
    // a variable stands for: `put<key, [1, 2]>` on `Map<string, int[]>` has a value whose written
    // type is `int[2]`, while the map's value type is `int[]`. The literal's extent enters the
    // open array position; it must not fix the variable before the argument that states the open
    // type is read. A variable another argument binds is therefore settled first, and the fixed
    // array is unified once its variable already holds the open type (or, if no other argument
    // gives the variable a type, at the end from its own type).
    const auto defersArrayBinding = [](Type *pattern, Type *actual) {
        if (pattern == nullptr || actual == nullptr || pattern->code() != TypeCode::TypeVar ||
            actual->code() != TypeCode::Array) {
            return false;
        }
        const auto *array = static_cast<const ArrayType *>(actual);
        return std::any_of(
            array->extents().begin(),
            array->extents().end(),
            [](const ExtentForm &extent) { return extent.isConstant(); });
    };
    type_bindings_t bindings;
    std::vector<std::pair<Type *, Type *>> deferred;
    const auto bind = [&](Type *pattern, Type *actual) {
        if (defersArrayBinding(pattern, actual)) {
            deferred.emplace_back(pattern, actual);
            return true;
        }
        return unifyTypeVars(pattern, actual, bindings);
    };
    for (size_t i = 0; i < with.size(); ++i) {
        if (!bind(type()->withTypeAt(i), valueTypeOf(with[i]))) {
            return std::nullopt;
        }
    }
    for (size_t i = 0; i < norm.size(); ++i) {
        if (!bind(type()->normTypeAt(i), valueTypeOf(norm[i]))) {
            return std::nullopt;
        }
    }
    for (const auto &[pattern, actual] : deferred) {
        if (!unifyTypeVars(pattern, actual, bindings)) {
            return std::nullopt;
        }
    }
    for (const std::string &name : bindable_) {
        if (findTypeBinding(bindings, name) == nullptr) {
            return std::nullopt;
        }
    }
    for (const std::string &name : unstated) {
        const Type *bound = findTypeBinding(bindings, name);
        if (bound == nullptr || bound->code() == TypeCode::Void) {
            return std::nullopt;
        }
    }
    auto *concrete = static_cast<FunctionType *>(substituteTypeVars(type(), bindings));
    // An empty array literal (the element `void`) takes its element type from the position it
    // stands in: it fits an array parameter of any element type.
    const auto fits = [](Type *parameter, Type *argument) {
        if (acceptsArgument(parameter, argument)) {
            return true;
        }
        return parameter->code() == TypeCode::Array && argument->code() == TypeCode::Array &&
               static_cast<ArrayType *>(argument)->elemType()->code() == TypeCode::Void;
    };
    for (size_t i = 0; i < with.size(); ++i) {
        if (!fits(concrete->withTypeAt(i), valueTypeOf(with[i]))) {
            return std::nullopt;
        }
    }
    for (size_t i = 0; i < norm.size(); ++i) {
        if (!fits(concrete->normTypeAt(i), valueTypeOf(norm[i]))) {
            return std::nullopt;
        }
    }
    return concrete;
}

std::optional<type_vec_t> DeclaredFuncTypeResolver::typesFromExpected(Type *expectedResult) const {
    // The variables and the result are the declaration's: a rule read back from a record has not
    // materialized its signature until a call asks it, and the caller may be this question.
    (void)type();
    if (!generic_ || expectedResult == nullptr || !type()->hasExitType()) {
        return std::nullopt;
    }
    // Only a variable no parameter mentions is read from the result: the parameters fix the
    // others, and a call whose arguments do not fit is refused by them, not rescued by the
    // type it is expected to give.
    std::vector<std::string> inParameters;
    for (Type *param : type()->withTypesSpan()) {
        collectTypeVars(param, inParameters);
    }
    for (Type *param : type()->normTypesSpan()) {
        collectTypeVars(param, inParameters);
    }
    bool onlyInResult = false;
    for (const std::string &name : bindable_) {
        onlyInResult = onlyInResult ||
                       std::find(inParameters.begin(), inParameters.end(), name) == inParameters.end();
    }
    if (!onlyInResult) {
        return std::nullopt;
    }
    type_bindings_t found;
    if (!bindTypeVars(type()->exitType(), expectedResult, found)) {
        return std::nullopt;
    }
    type_vec_t written;
    for (const std::string &name : bindable_) {
        Type *bound = findTypeBinding(found, name);
        if (bound == nullptr) {
            return std::nullopt;
        }
        written.push_back(bound);
    }
    return written;
}

std::optional<FunctionType *> DeclaredFuncTypeResolver::resolveForCall(
    const type_vec_t &types, Type *expectedResult, const type_vec_t &with, const type_vec_t &norm,
    static_args_t normStatics) const {
    (void)normStatics;
    // A declaration that replaces an exported operator of its URI states the call's parameters
    // and type variables, and the operator states the call's result for the same arguments: the
    // instance is the operator's (`full::<T>(shape, value: T) => T[...]` keeps the static shape
    // its shape argument gives it). A call the operator refuses is refused here.
    const auto settle =
        [&](std::optional<FunctionType *> instance) -> std::optional<FunctionType *> {
        if (!instance.has_value() || resultInference_ == nullptr) {
            return instance;
        }
        return resultInference_->resolveForCall(types, expectedResult, with, norm, normStatics);
    };
    if (types.empty()) {
        if (auto instance = resolve(with, norm)) {
            return settle(instance);
        }
        // A variable only the result mentions (`load_tree::<T>(dir): T!`) is read from no
        // argument: the type the call is expected to give fixes it, as it does for a generic
        // function written in Camel.
        if (const auto written = typesFromExpected(expectedResult)) {
            if (auto instance = resolveForCall(*written, nullptr, with, norm, normStatics)) {
                return settle(instance);
            }
            return std::nullopt;
        }
        return std::nullopt;
    }
    // The call writes the declaration's own variables (`show::<f32>([])`): they are fixed by
    // position, the way a generic function's `::<...>` fixes its head parameters, and the
    // arguments are then read against the declaration with them already written in. A rule
    // without variables takes no type argument. A rule read back from a record keeps its
    // signature as the record's description until it is first asked (readDeclarationRecord), and
    // nothing before this call asks it: a written call reads the declaration's variables here, so
    // the signature is materialized first, as the empty-argument path reads it through resolve().
    if (!types.empty()) {
        (void)type();
    }
    if (!generic_ || types.size() != bindable_.size()) {
        return std::nullopt;
    }
    type_bindings_t bindings;
    for (size_t i = 0; i < types.size(); ++i) {
        bindings.emplace_back(bindable_[i], types[i]);
    }
    auto *concrete = static_cast<FunctionType *>(substituteTypeVars(type(), bindings));
    // A variable the call did not write -- the element a rest pack takes (`fill::<(int, int)>...`
    // writes the template's type and leaves the fields') -- is read from the arguments, against
    // the declaration with the written variables in place: the ordinary resolution binds what is
    // left, and its instance is the same statement a call without written types gets. An
    // argument that states none of what is left is refused here.
    if (containsTypeVar(concrete)) {
        if (auto instance = resolve(
                type_vec_t(concrete->withTypesSpan().begin(), concrete->withTypesSpan().end()),
                type_vec_t(concrete->normTypesSpan().begin(), concrete->normTypesSpan().end()))) {
            return settle(instance);
        }
        return std::nullopt;
    }
    // The variables the call writes are fixed by position, and the arguments are read against
    // the declaration with those variables written in: a value of another type is refused here,
    // the same statement the written fit makes. The empty literal `[]` takes the element of the
    // array parameter it stands in. A variable the declaration leaves unwritten -- one only the
    // result mentions (`constant::<int>(n): int?`) -- must have been written, or nothing states
    // it.
    if (with.size() != concrete->withTypesCount() || norm.size() != concrete->normTypesCount()) {
        return std::nullopt;
    }
    const auto fits = [](Type *parameter, Type *argument) {
        if (acceptsArgument(parameter, argument)) {
            return true;
        }
        return parameter->code() == TypeCode::Array && argument->code() == TypeCode::Array &&
               static_cast<ArrayType *>(argument)->elemType()->code() == TypeCode::Void;
    };
    for (size_t i = 0; i < with.size(); ++i) {
        if (!fits(concrete->withTypeAt(i), valueTypeOf(with[i]))) {
            return std::nullopt;
        }
    }
    for (size_t i = 0; i < norm.size(); ++i) {
        if (!fits(concrete->normTypeAt(i), valueTypeOf(norm[i]))) {
            return std::nullopt;
        }
    }
    return settle(concrete);
}

std::optional<FunctionType *> StaticFuncTypeResolver::resolve(
    const type_vec_t &with, const type_vec_t &norm) const {
    GUARD(funcType_, "FunctionType is null");
    // A pack among the `with` parameters (`with <..ws>`) writes a `void` slot at the end that no
    // call passes a value for: the arguments it takes are the ones a call writes beyond the fixed
    // parameters (design principles 6.4, 7.6). The fixed parameters are therefore all of them but
    // that slot. A call that gives the pack itself arguments is not this shape: its instance has
    // one parameter per argument the pack took, which is built where the call is expanded.
    const size_t withCount = funcType_->withTypesCount() - (funcType_->hasWithRest() ? 1 : 0);
    const size_t normCount = funcType_->normTypesCount();
    if (withCount != with.size() || normCount != norm.size()) {
        return std::nullopt; // reject
    }
    // A parameter type is the type of the value; the argument of a `var` parameter is the
    // variable holding it. A literal `null` the declaration could not type because its parameter
    // waits for a call-time value (`Match<rules>`) is still the untyped null every nullable
    // parameter takes; a call that passes the parameter gives it its concrete type and never
    // takes this entrance.
    for (size_t i = 0; i < withCount; i++) {
        if (!acceptsArgument(funcType_->withTypeAt(i), valueTypeOf(with[i]))) {
            return std::nullopt; // reject
        }
    }
    for (size_t i = 0; i < normCount; i++) {
        if (!acceptsArgument(funcType_->normTypeAt(i), valueTypeOf(norm[i]))) {
            return std::nullopt; // reject
        }
    }
    return funcType_; // accept
}

std::optional<FunctionType *> DynamicFuncTypeResolver::resolve(
    const type_vec_t &withArgs, const type_vec_t &normArgs) const {
    // A caller that holds no constants asks the rule the same question without them; a rule whose
    // result follows their values answers what it can without them.
    return resolveWith(withArgs, normArgs, {});
}

std::optional<FunctionType *> DynamicFuncTypeResolver::resolveWith(
    const type_vec_t &withArgs, const type_vec_t &normArgs, static_args_t normStatics) const {
    if (withVars_.first != -1 && static_cast<int>(withArgs.size()) != withVars_.first) {
        return std::nullopt; // reject
    }
    if (normVars_.first != -1 && static_cast<int>(normArgs.size()) != normVars_.first) {
        return std::nullopt; // reject
    }
    // A `var` parameter is typed by the value; its argument may be the variable holding it.
    const auto isVar = [](const var_declare_t &vars, size_t i) {
        return static_cast<int>(i) < vars.first ? bool(vars.second[i]) : false;
    };
    type_vec_t with = withArgs, norm = normArgs;
    for (size_t i = 0; i < with.size(); i++) {
        with[i] = isVar(withVars_, i) ? valueTypeOf(with[i]) : with[i];
    }
    for (size_t i = 0; i < norm.size(); i++) {
        norm[i] = isVar(normVars_, i) ? valueTypeOf(norm[i]) : norm[i];
    }
    // The rule's own callback, and the one that also reads the call's constants when the rule
    // declared it: a rule whose result type follows the values the program wrote answers from the
    // statics path, and a rule that declared none answers exactly as it did.
    auto optResType = staticsResolver_ ? staticsResolver_(with, norm, normStatics)
                                       : resolver_(with, norm);
    if (!optResType) {
        return std::nullopt; // reject
    }
    param_vec_t withParams, normParams;
    for (size_t i = 0; i < with.size(); i++) {
        withParams.emplace_back(with[i], isVar(withVars_, i));
    }
    for (size_t i = 0; i < norm.size(); i++) {
        normParams.emplace_back(norm[i], isVar(normVars_, i));
    }
    // The same call shape resolves to the same signature object: a program resolves the same
    // few operator signatures at every call, and the permanent space never frees.
    return FunctionType::create(withParams, normParams, *optResType);
}
