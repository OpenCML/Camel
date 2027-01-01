// Copyright (c) the OpenCML Organization
// SPDX-License-Identifier: MIT

/*
 * Type variables and type functions: see camel/core/type/typevar.h.
 */

#include "camel/core/type/typevar.h"

#include "camel/core/mm.h"
#include "camel/core/resource_semantics.h"
#include "camel/core/type/composite/array.h"
#include "camel/core/type/composite/func.h"
#include "camel/core/type/composite/stream.h"
#include "camel/core/type/composite/struct.h"
#include "camel/core/type/composite/tuple.h"
#include "camel/core/type/enum.h"
#include "camel/core/type/intern.h"
#include "camel/core/type/members.h"
#include "camel/core/type/other.h"
#include "camel/core/type/resource_conflict.h"
#include "camel/core/type/storage.h"
#include "camel/core/type/text.h"
#include "camel/core/type/typecall.h"
#include "camel/utils/assert.h"

#include <algorithm>
#include <cctype>
#include <string_view>
#include <unordered_set>

namespace camel::core::type {

TypeCaseGuardEvaluator &typeCaseGuardEvaluator() {
    // One for the process: the compiler installs the guard evaluator while it builds and the type
    // layer reads it. The storage is here rather than in the header so both sides share it in the
    // split build.
    static thread_local TypeCaseGuardEvaluator evaluator;
    return evaluator;
}

TypeCaseTagEvaluator &typeCaseTagEvaluator() {
    // The same one for the process, for the tag layout: the compiler installs it, the type layer
    // asks it.
    static thread_local TypeCaseTagEvaluator evaluator;
    return evaluator;
}

ResourceConflictSink &resourceConflictSink() {
    // One for the process: a build installs its own on the way in and restores the previous one on
    // the way out (Builder::ResourceConflictScope), the way the `match type` guard evaluator is
    // installed and restored.
    static ResourceConflictSink sink;
    return sink;
}

// ---- TypeVarType ----

TypeVarType::TypeVarType(const std::string &name, bool binder)
    : Type(TypeCode::TypeVar), name_(name), binder_(binder) {}

TypeVarType *TypeVarType::create(const std::string &name, bool binder) {
    // One object per variable name and binding mark, from the type table (see intern.h): every
    // occurrence of `T` is one type with one id, instead of a fresh object per occurrence. A type
    // variable's identity is its binding site, so the name and the mark are both in the key and
    // **neither is erased**: the mark says whether this occurrence is one an argument can bind,
    // which is not a spelling, and it is what keeps a declaration's own parameter object and a
    // binding occurrence in a signature apart. The variable is therefore its own canonical form --
    // `equals` ignores the mark, so an occurrence that binds and a plain use of the same name are
    // one type to every type check.
    const std::string *text  = TypeTable::instance().internText(name);
    const uintptr_t words[2] = {reinterpret_cast<uintptr_t>(text), binder ? 1u : 0u};
    return static_cast<TypeVarType *>(TypeTable::instance().intern(
        TypeTable::Shape::TypeVar,
        std::span<const uintptr_t>(words, 2),
        [&]() -> Type * {
            void *mem = allocTypeStorage<TypeVarType>(TypeStorageKind::TypeVar);
            return new (mem) TypeVarType(name, binder);
        }));
}

std::string TypeVarType::toString() const { return name_; }

std::string TypeVarType::mangle() const { return "V" + std::to_string(name_.size()) + name_; }

Type *TypeVarType::clone(bool) const { return create(name_, binder_); }

const Type *
TypeVarType::applyArguments(std::span<const TypeArgument> arguments, std::string &error) const {
    type_vec_t types;
    types.reserve(arguments.size());
    for (const TypeArgument &argument : arguments) {
        if (argument.type == nullptr) {
            error = "a type function applies to types, and a compile-time value was given";
            return nullptr;
        }
        types.push_back(argument.type);
    }
    return TypeCallType::makeVariableApplication(const_cast<TypeVarType *>(this), types);
}

bool TypeVarType::equals(Type *type) const {
    if (this == type) {
        return true;
    }
    if (!type || type->code() != TypeCode::TypeVar) {
        return false;
    }
    return static_cast<const TypeVarType *>(type)->name_ == name_;
}

// A variable stands for a type that is not known yet: nothing converts to it. Code that casts
// to a type written with a variable runs when the variable has been replaced.
CastSafety TypeVarType::castSafetyFrom(Type *sourceType) const {
    return equals(sourceType) ? CastSafety::Safe : CastSafety::Forbidden;
}

Type *findTypeBinding(const type_bindings_t &bindings, const std::string &name) {
    for (const auto &[bound, type] : bindings) {
        if (bound == name) {
            return type;
        }
    }
    return nullptr;
}

// ---- TypeFunctionType ----

namespace {

bool typeNameChar(char c) {
    const unsigned char byte = static_cast<unsigned char>(c);
    return std::isalnum(byte) != 0 || c == '_' || byte >= 0x80;
}

// The source text of a condition with each type parameter replaced by its position (`#0`, `#1`,
// ...) and the white space of the code removed. Two generic function types whose type parameters
// are named differently write one condition in two spellings; this is the comparison's canonical
// form (design principles 7.5).
std::string normalizedWhenText(const std::string &text, const std::vector<std::string> &params) {
    std::string out;
    out.reserve(text.size());
    enum class Mode { Code, Single, Double, LineComment, BlockComment };
    Mode mode = Mode::Code;
    size_t i  = 0;
    while (i < text.size()) {
        const char c = text[i];
        if (mode == Mode::Code) {
            if (c == '\'' || c == '"') {
                mode = c == '\'' ? Mode::Single : Mode::Double;
                out.push_back(c);
                ++i;
                continue;
            }
            if (c == '/' && i + 1 < text.size() && text[i + 1] == '/') {
                mode = Mode::LineComment;
                out += "//";
                i += 2;
                continue;
            }
            if (c == '/' && i + 1 < text.size() && text[i + 1] == '*') {
                mode = Mode::BlockComment;
                out += "/*";
                i += 2;
                continue;
            }
            if (std::isspace(static_cast<unsigned char>(c)) != 0) {
                ++i;
                continue;
            }
            if (typeNameChar(c)) {
                size_t end = i + 1;
                while (end < text.size() && typeNameChar(text[end])) {
                    ++end;
                }
                const std::string_view word(text.data() + i, end - i);
                size_t parameter = params.size();
                for (size_t p = 0; p < params.size(); ++p) {
                    if (word == params[p]) {
                        parameter = p;
                        break;
                    }
                }
                if (parameter != params.size()) {
                    out += '#';
                    out += std::to_string(parameter);
                } else {
                    out.append(word);
                }
                i = end;
                continue;
            }
            out.push_back(c);
            ++i;
            continue;
        }
        if (mode == Mode::Single || mode == Mode::Double) {
            out.push_back(c);
            ++i;
            if (c == '\\' && i < text.size()) {
                out.push_back(text[i]);
                ++i;
                continue;
            }
            if ((mode == Mode::Single && c == '\'') || (mode == Mode::Double && c == '"')) {
                mode = Mode::Code;
            }
            continue;
        }
        if (mode == Mode::LineComment) {
            out.push_back(c);
            ++i;
            if (c == '\n') {
                mode = Mode::Code;
            }
            continue;
        }
        out.push_back(c);
        ++i;
        if (c == '*' && i < text.size() && text[i] == '/') {
            out.push_back('/');
            ++i;
            mode = Mode::Code;
        }
    }
    return out;
}

Type *renamedBody(const TypeFunctionType &from, const std::vector<std::string> &to) {
    Type *body = from.body();
    if (body == nullptr || from.params().size() != to.size()) {
        return body;
    }
    type_bindings_t bindings;
    bindings.reserve(from.params().size());
    for (size_t i = 0; i < from.params().size(); ++i) {
        if (from.params()[i] != to[i]) {
            bindings.emplace_back(from.params()[i], TypeVarType::create(to[i], false));
        }
    }
    if (bindings.empty()) {
        return body;
    }
    return substituteTypeVars(body, bindings);
}

} // namespace

TypeFunctionType::TypeFunctionType(
    const std::string &name, std::vector<std::string> params, std::vector<bool> valueParams,
    Type *body, bool moduleProvided, bool functionValue, std::string whenText)
    : Type(TypeCode::TypeFunc), name_(name), params_(std::move(params)),
      valueParams_(std::move(valueParams)), body_(body), moduleProvided_(moduleProvided),
      functionValue_(functionValue), whenText_(std::move(whenText)) {}

TypeFunctionType *TypeFunctionType::create(
    const std::string &name, std::vector<std::string> params, Type *body,
    std::vector<bool> valueParams, bool moduleProvided, bool functionValue, std::string whenText) {
    // A parameterised type declaration is one object per declaration: its name, its parameter
    // names, which of them take a value, and its body; two of them are equal when they are the
    // same object. A generic function type is structural, so its condition and its kind join the
    // key as well, and `equals` below compares it by structure (design principles 7.5).
    valueParams.resize(params.size(), false);
    std::vector<uintptr_t> words;
    words.reserve(5 + params.size() * 2);
    words.push_back(reinterpret_cast<uintptr_t>(TypeTable::instance().internText(name)));
    words.push_back(typeKeyWord(body));
    words.push_back(moduleProvided ? 1 : 0);
    words.push_back(functionValue ? 1 : 0);
    words.push_back(reinterpret_cast<uintptr_t>(TypeTable::instance().internText(whenText)));
    for (size_t i = 0; i < params.size(); ++i) {
        words.push_back(reinterpret_cast<uintptr_t>(TypeTable::instance().internText(params[i])));
        words.push_back(valueParams[i] ? 1 : 0);
    }
    return static_cast<TypeFunctionType *>(
        TypeTable::instance().intern(TypeTable::Shape::TypeFunc, words, [&]() -> Type * {
            void *mem = allocTypeStorage<TypeFunctionType>(TypeStorageKind::TypeVar);
            return new (mem) TypeFunctionType(
                name,
                std::move(params),
                std::move(valueParams),
                body,
                moduleProvided,
                functionValue,
                std::move(whenText));
        }));
}

size_t TypeFunctionType::typeParamsCount() const {
    return static_cast<size_t>(std::count(valueParams_.begin(), valueParams_.end(), false));
}

bool TypeFunctionType::takesValueParameters() const {
    return std::any_of(valueParams_.begin(), valueParams_.end(), [](bool takes) { return takes; });
}

const TypeValueParam *TypeFunctionType::valueParam(const std::string &name) const {
    for (const TypeValueParam &param : valueParamDefs_) {
        if (param.name == name) {
            return &param;
        }
    }
    return nullptr;
}

Type *TypeFunctionType::apply(
    const type_vec_t &typeArguments, const ExtentFormValues &valueArguments,
    camel::core::context::Context *context) const {
    GUARD(
        typeArguments.size() == typeParamsCount(),
        "Type function applied to a wrong number of type arguments.");
    const bool takesValues = takesValueParameters();
    if (moduleProvided_ && takesValues) {
        // A declaration without a body that a module answers with value parameters (`Jvp<F, m>`):
        // the module's evaluators compute the type from the type and value arguments. Values are
        // the constant arguments in declaration order; an application whose values are all zero is
        // the one written with the default and keeps the type-only application's identity, so a
        // type that needs no constant argument is what it was before constant arguments existed.
        //
        // A declaration whose parameters are all types (`KeyOf<T>`, `WithOf<F>`, ...) still goes
        // through the body substitution below. Its body is the type call that names it, and the use
        // may be written with type variables (`KeyOf<T>` in a declaration's own body) which only a
        // later binding resolves: evaluating it here would refuse a use that is not concrete yet.
        std::vector<TypeValue> values;
        bool anyNonZero = false;
        for (size_t i = 0; i < params_.size(); ++i) {
            if (!isValueParam(i)) {
                continue;
            }
            const auto found = valueArguments.find(params_[i]);
            if (found == valueArguments.end() || !found->second.isConstant()) {
                return nullptr;
            }
            const int64_t number = found->second.constant();
            values.push_back(TypeValue::ofInt(number));
            anyNonZero = anyNonZero || number != 0;
        }
        if (std::any_of(typeArguments.begin(), typeArguments.end(), [](Type *argument) {
                return containsTypeVar(argument);
            })) {
            // The type arguments are not concrete yet (`Jvp<F>` in the type of a generic function).
            // Keep the module application and its values until the binding gives the type: the
            // substitution in `substituteTypeVars` then evaluates it with the same values. An
            // all-zero application keeps the type-only shape, as it does when concrete.
            return anyNonZero ? TypeCallType::create(name_, typeArguments, values)
                              : TypeCallType::create(name_, typeArguments);
        }
        if (!TypeCallType::hasValueTypeFunction(name_)) {
            // No loaded module answers this declaration's value parameters: the application fails
            // here, and its use reports that no module answers the type rather than that a value
            // cannot stand where a body writes it.
            return nullptr;
        }
        std::string error;
        if (!anyNonZero) {
            return TypeCallType::evaluate(name_, typeArguments, error);
        }
        return TypeCallType::evaluateWithValues(name_, typeArguments, values, error, context);
    }
    // A value parameter is what the body reads where an extent stands. A value the use resolves
    // to a number is substituted as that number; a value the use writes as the name an enclosing
    // declaration binds is renamed, so `Buf<T, const m>` inside a declaration that takes `m` is
    // `T[m]` and the instance resolves it (`T[4]`) (design principles 7.4, 7.6). Both happen
    // before the type variables are bound, so `T` binds to `f32` and leaves `f32[4]` or `f32[m]`.
    ExtentValues constants;
    ExtentFormValues forms;
    for (const auto &[name, form] : valueArguments) {
        if (form.isConstant()) {
            constants[name] = form.constant();
        } else {
            forms[name] = form;
        }
    }
    Type *applied = substituteExtentValues(body_, constants);
    if (!forms.empty()) {
        Type *renamed = substituteExtentForms(applied, forms);
        if (renamed == nullptr) {
            // The body writes the value where the extent layer cannot hold the form, so this use
            // says nothing the type can be made of.
            return nullptr;
        }
        applied = renamed;
    }
    if (typeArguments.empty()) {
        return applied;
    }
    type_bindings_t bindings;
    bindings.reserve(typeArguments.size());
    size_t argument = 0;
    for (size_t i = 0; i < params_.size(); ++i) {
        if (isValueParam(i)) {
            continue;
        }
        bindings.emplace_back(params_[i], typeArguments[argument++]);
    }
    return substituteTypeVars(applied, bindings);
}

Type *
TypeFunctionType::apply(const type_vec_t &arguments, camel::core::context::Context *context) const {
    return apply(arguments, ExtentFormValues{}, context);
}

std::string TypeFunctionType::toString() const {
    if (functionValue_) {
        // A generic function type is written the way the design writes it (design principles 7.5):
        // its type parameters, then the function type they shape, then its condition.
        std::string result = "<";
        for (size_t i = 0; i < params_.size(); ++i) {
            result += (i > 0 ? ", " : "");
            result += isValueParam(i) ? "constas " + params_[i] : params_[i];
        }
        result += ">";
        result += body_ != nullptr ? body_->toString() : std::string("void");
        if (!whenText_.empty()) {
            result += " when " + whenText_;
        }
        return result;
    }
    std::string result = name_ + "<";
    for (size_t i = 0; i < params_.size(); ++i) {
        result += (i > 0 ? ", " : "");
        // A parameter that takes a value is written the way the declaration writes it, so that a
        // report about the use of a type function says which parameters take what.
        result += isValueParam(i) ? "constas " + params_[i] : params_[i];
    }
    return result + ">";
}

std::string TypeFunctionType::mangle() const {
    if (functionValue_) {
        // The passed type parameters shape the body, so the body's own mangling names them; the
        // condition takes its canonical form with the parameters renamed by position.
        std::string result          = "G" + (body_ != nullptr ? body_->mangle() : std::string("V"));
        const std::string condition = normalizedWhenText(whenText_, params_);
        if (!condition.empty()) {
            result += "W" + std::to_string(condition.size()) + condition;
        }
        return result;
    }
    return "Y" + std::to_string(name_.size()) + name_ + std::to_string(params_.size());
}

Type *TypeFunctionType::clone(bool) const {
    return create(name_, params_, body_, valueParams_, moduleProvided_, functionValue_, whenText_);
}

bool TypeFunctionType::equals(Type *type) const {
    if (this == type) {
        return true;
    }
    if (!functionValue_ || type == nullptr || type->code() != TypeCode::TypeFunc) {
        return false;
    }
    const auto *other = static_cast<const TypeFunctionType *>(type);
    if (!other->functionValue_ || params_.size() != other->params_.size() ||
        valueParams_ != other->valueParams_) {
        return false;
    }
    if (normalizedWhenText(whenText_, params_) !=
        normalizedWhenText(other->whenText_, other->params_)) {
        return false;
    }
    Type *otherBody = renamedBody(*other, params_);
    if (body_ == nullptr || otherBody == nullptr) {
        return body_ == otherBody;
    }
    return body_->equals(otherBody);
}

bool TypeFunctionType::assignableAsFunctionValue(Type *sourceType) const {
    if (this == sourceType) {
        return true;
    }
    if (!functionValue_ || sourceType == nullptr || sourceType->code() != TypeCode::TypeFunc) {
        return false;
    }
    const auto *source = static_cast<const TypeFunctionType *>(sourceType);
    if (!source->functionValue_ || params_.size() != source->params_.size() ||
        valueParams_ != source->valueParams_) {
        return false;
    }
    // A condition the expected type writes must be the one the value's template states
    // (alpha-equivalent names): the value promises that condition. A condition only the value
    // states is not part of what the position asks; it is checked where the value is applied.
    // So an expected `<F>(f: F) => F!` accepts a template whose `when` adds a restriction, while
    // a condition written in the expected type has to match.
    const std::string expectedWhen = normalizedWhenText(whenText_, params_);
    const std::string sourceWhen   = normalizedWhenText(source->whenText_, source->params_);
    if (!expectedWhen.empty() && expectedWhen != sourceWhen) {
        return false;
    }
    Type *sourceBody = renamedBody(*source, params_);
    return body_ != nullptr && sourceBody != nullptr && body_->assignableFrom(sourceBody);
}

CastSafety TypeFunctionType::castSafetyFrom(Type *sourceType) const {
    if (!functionValue_) {
        // A type function declaration is not the type of any value.
        return CastSafety::Forbidden;
    }
    return equals(sourceType) || assignableAsFunctionValue(sourceType) ? CastSafety::Safe
                                                                       : CastSafety::Forbidden;
}

// ---- The algebra ----

namespace {

const TypeVarType *asVar(Type *type) {
    return type && type->code() == TypeCode::TypeVar ? static_cast<const TypeVarType *>(type)
                                                     : nullptr;
}

std::string paramNameOf(const FunctionType *func, size_t argIndex, const char *prefix, size_t i) {
    return argIndex < func->argNamesCount() ? std::string(func->argNameAt(argIndex))
                                            : prefix + std::to_string(i);
}

// ---- type packs ----
//
// `..E` in a type (a tuple's elements, a function's parameters) is one member for each element of
// the packs `E` uses. The packs are read in two passes over `E` with a scope open: the first only
// measures them (every pack variable bound to a pack, and every `ParamsOf<F>` that computes one,
// reports its length and stands for its first member), the second substitutes `E` once for each
// index (those same places stand for the member at the index).
namespace {

struct PackScope {
    bool measure = true;
    size_t index = 0;
    std::vector<std::pair<std::string, size_t>> seen;
};

thread_local PackScope *gPackScope = nullptr;

Type *packMemberFor(PackScope &scope, const std::string &name, Type *pack) {
    const auto members = TypeCallType::packMembers(pack);
    const bool known   = std::any_of(scope.seen.begin(), scope.seen.end(), [&](const auto &entry) {
        return entry.first == name;
    });
    if (!known) {
        scope.seen.emplace_back(name, members.size());
    }
    if (scope.measure) {
        return members.empty() ? Type::Void() : members.front();
    }
    return scope.index < members.size() ? members[scope.index] : Type::Void();
}

enum class Expansion { Done, Keep, Mismatch };

/// The members `..E` stands for, appended to `out`. `Keep`: no pack is known in `E` yet (a
/// variable still waits for its binding), and the expansion stays as it is. `Mismatch`: the packs
/// have different lengths, and `mismatch` is the type that says so.
Expansion expandPack(
    Type *expand, const type_bindings_t &bindings, std::vector<Type *> &out, Type *&mismatch) {
    Type *pattern = static_cast<TypeCallType *>(expand)->paramsSpan()[0];
    PackScope measure;
    PackScope *outer = gPackScope;
    gPackScope       = &measure;
    substituteTypeVars(pattern, bindings);
    gPackScope = outer;
    if (measure.seen.empty()) {
        return Expansion::Keep;
    }
    const size_t length = measure.seen.front().second;
    const bool same     = std::all_of(measure.seen.begin(), measure.seen.end(), [&](const auto &e) {
        return e.second == length;
    });
    if (!same) {
        std::string text = "...";
        text += pattern->toString() + "|";
        for (size_t i = 0; i < measure.seen.size(); ++i) {
            text += (i == 0 ? "" : ", ") + measure.seen[i].first + " has " +
                    std::to_string(measure.seen[i].second) + " member(s)";
        }
        mismatch = TypeCallType::makeLengthMismatch(text);
        return Expansion::Mismatch;
    }
    for (size_t i = 0; i < length; ++i) {
        PackScope each;
        each.measure = false;
        each.index   = i;
        gPackScope   = &each;
        out.push_back(substituteTypeVars(pattern, bindings));
        gPackScope = outer;
    }
    return Expansion::Done;
}

} // namespace

/// A pattern a `match type` case writes to take a type pack apart (`case (W, ...Rest)`), tried
/// against the pack `subject`: whether it fits, and what the names it writes stand for, appended to
/// `bindings`. The pattern is a tuple type whose members are matched against the pack's members and
/// whose last member, `...Rest`, stands for the ones after them -- which may be none, so
/// `(W, ...Rest)` fits every pack with a member and no pack with nothing in it (design principles
/// 7.6: a type pack takes apart the way a value pack does, and an empty pack has no first member).
bool takePackApart(Type *pattern, Type *subject, type_bindings_t &bindings) {
    if (!TypeCallType::isPack(subject)) {
        return false;
    }
    Type *shape = substituteTypeVars(pattern, bindings);
    if (shape == nullptr || shape->code() != TypeCode::Tuple) {
        return false;
    }
    const std::span<Type *const> written = static_cast<TupleType *>(shape)->types();
    const std::span<Type *const> members = TypeCallType::packMembers(subject);
    size_t fixed                         = written.size();
    const bool hasRest                   = fixed > 0 && TypeCallType::isExpand(written.back());
    if (hasRest) {
        --fixed;
    }
    if (fixed > members.size()) {
        return false;
    }
    type_bindings_t bound = bindings;
    for (size_t i = 0; i < fixed; ++i) {
        Type *entry  = substituteTypeVars(written[i], bound);
        Type *member = members[i];
        if (entry != nullptr && entry->code() == TypeCode::TypeVar) {
            // A name the pattern writes binds this member; written twice, it is the same member.
            bound.emplace_back(static_cast<TypeVarType *>(entry)->name(), member);
            continue;
        }
        if (entry == nullptr || containsTypeVar(entry) || !typeEquals(entry, member)) {
            return false;
        }
    }
    if (hasRest) {
        Type *rest = static_cast<TypeCallType *>(written.back())->paramsSpan()[0];
        if (rest == nullptr || rest->code() != TypeCode::TypeVar) {
            return false;
        }
        bound.emplace_back(
            static_cast<TypeVarType *>(rest)->name(),
            TypeCallType::makePack(members.subspan(fixed)));
    }
    bindings = std::move(bound);
    return true;
}

/// A pattern a `match type` case writes to take an array type apart (`case E[...Dims]`,
/// `case E[...]`), tried against `subject`: whether it fits, what the names it writes stand for,
/// and the dimensions it reached. The element type binds the name the pattern writes where the
/// type is a name (`E`); a concrete element type written in the pattern is the type the case
/// selects, by identity.
///
/// The dims pack says which of the two things a shape states the case takes. A *named* pack
/// (`E[...Dims]`) stands for the dimensions themselves, so the case selects an array whose rank
/// is stated (a shape of `?` per dimension is a stated rank, `T[]` included) and no array whose
/// rank is open: `Dims` then stands for `rank` dimensions, both as the dimension pack the type
/// layer can put back (`RowsOf`) and, where an extent is written, as the number of them
/// (`int[Dims]`, the rank `ShapeOf` answers). An *anonymous* pack (`E[...]`) is the open rank
/// itself: what the case selects is an array whose rank nobody stated, and there is nothing to
/// bind. Design principles 7.4: `T[...]` is every rank, `T[]` is one dimension of unknown length,
/// and a dimension pack is the dimensions a type does not name.
bool takeArrayApart(
    Type *pattern, Type *subject, type_bindings_t &bindings, ExtentValues &values,
    ExtentPacks &packs) {
    const ArrayType *shape = asArrayType(substituteTypeVars(pattern, bindings));
    const ArrayType *array = asArrayType(subject);
    if (shape == nullptr || array == nullptr) {
        return false;
    }
    const bool namesDims = !shape->packName().empty();
    if (namesDims == array->anyRank()) {
        // A named pack takes the dimensions of a stated rank apart; an anonymous one is the open
        // rank. Neither selects the other: a case that binds the dimensions cannot select a value
        // whose rank is not stated, and the open-rank case is not the closed one.
        return false;
    }
    if (!shape->extents().empty()) {
        // Only a pack with no extent before it is a pattern this matcher reads: `case E[3, ...R]`
        // states a shape, which is what an identity case selects.
        return false;
    }
    Type *element = shape->elemType();
    if (element != nullptr && element->code() == TypeCode::TypeVar) {
        bindings.emplace_back(static_cast<TypeVarType *>(element)->name(), array->elemType());
    } else if (
        element == nullptr || containsTypeVar(element) || !typeEquals(element, array->elemType())) {
        return false;
    }
    if (namesDims) {
        const std::string name(shape->packName());
        std::vector<ExtentForm> dims(array->extents().begin(), array->extents().end());
        // One name, two readings, in the two namespaces the type layer already has: the pack is
        // the dimensions (`E[?, ...Dims]` puts them back), and an extent written as `Dims` is how
        // many there are.
        values[name] = static_cast<int64_t>(dims.size());
        packs[name]  = std::move(dims);
    }
    return true;
}

namespace {

/// Whether the type names a `Match<rules>` whose rule set `bindings` leaves unknown. With
/// `followVariables` a type variable is read through its binding; without it the walk stops at the
/// variable and answers for what the declaration wrote at the position itself.
bool unboundMatchInType(
    Type *type, const type_bindings_t &bindings, bool followVariables, size_t depth = 0) {
    if (type == nullptr || depth > 64) {
        return false;
    }
    switch (type->code()) {
    case TypeCode::TypeVar: {
        if (!followVariables) {
            return false;
        }
        Type *bound = findTypeBinding(bindings, asVar(type)->name());
        return bound != nullptr && bound != type &&
               unboundMatchInType(bound, bindings, followVariables, depth + 1);
    }
    case TypeCode::Array:
        return unboundMatchInType(
            static_cast<ArrayType *>(type)->elemType(),
            bindings,
            followVariables,
            depth + 1);
    case TypeCode::Stream: {
        auto *stream = static_cast<StreamType *>(type);
        return unboundMatchInType(stream->elemType(), bindings, followVariables, depth + 1) ||
               (stream->terminalType() != nullptr &&
                unboundMatchInType(stream->terminalType(), bindings, followVariables, depth + 1));
    }
    case TypeCode::Tuple: {
        for (Type *member : static_cast<TupleType *>(type)->types()) {
            if (unboundMatchInType(member, bindings, followVariables, depth + 1)) {
                return true;
            }
        }
        return false;
    }
    case TypeCode::Struct: {
        auto *record       = static_cast<StructType *>(type);
        const auto members = record->named() ? record->typeArgs() : record->types();
        for (Type *member : members) {
            if (unboundMatchInType(member, bindings, followVariables, depth + 1)) {
                return true;
            }
        }
        return false;
    }
    case TypeCode::Function: {
        const auto *func = static_cast<FunctionType *>(type);
        for (Type *member : func->withTypesSpan()) {
            if (unboundMatchInType(member, bindings, followVariables, depth + 1)) {
                return true;
            }
        }
        for (Type *member : func->normTypesSpan()) {
            if (unboundMatchInType(member, bindings, followVariables, depth + 1)) {
                return true;
            }
        }
        return func->hasExitType() &&
               unboundMatchInType(func->exitType(), bindings, followVariables, depth + 1);
    }
    default:
        break;
    }
    if (type->code() == MatchTypeType::typeCode()) {
        auto *match = static_cast<MatchTypeType *>(type);
        if (unboundMatchInType(match->subject(), bindings, followVariables, depth + 1)) {
            return true;
        }
        for (Type *param : match->paramsSpan()) {
            if (unboundMatchInType(param, bindings, followVariables, depth + 1)) {
                return true;
            }
        }
        for (size_t arm = 0; arm < match->armCount(); ++arm) {
            if (unboundMatchInType(match->armResult(arm), bindings, followVariables, depth + 1)) {
                return true;
            }
        }
        return false;
    }
    if (type->code() == TypeCallType::typeCode()) {
        const auto *call      = static_cast<const TypeCallType *>(type);
        const auto heldValues = call->valuesSpan();
        if (call->name() == "Match" && call->paramCount() == 0 && heldValues.size() == 1 &&
            heldValues.front().isParam() &&
            findTypeBinding(bindings, "$value:" + heldValues.front().parameter) == nullptr) {
            return true;
        }
        for (Type *param : call->paramsSpan()) {
            if (unboundMatchInType(param, bindings, followVariables, depth + 1)) {
                return true;
            }
        }
        return false;
    }
    if (type->isOtherType()) {
        for (Type *param : static_cast<OtherType *>(type)->paramsSpan()) {
            if (unboundMatchInType(param, bindings, followVariables, depth + 1)) {
                return true;
            }
        }
    }
    return false;
}

/// Whether the type a declaration writes at a position itself names a rule set `bindings` leave
/// unknown. A position written as the record (`Match<rules>`, or a type holding it) has no record
/// to build from; a position written as a type variable a call bound to such a record is not a
/// record at all -- the variable is the form the instantiation keeps for it.
bool writtenUnboundMatch(Type *type, const type_bindings_t &bindings) {
    return unboundMatchInType(type, bindings, false);
}

/// Whether `type` is nullable once the type variables `bindings` settle are followed: the empty
/// type an unbound `Match` leaves keeps its position's nullability, so a parameter declared `T?`
/// stays nullable and still takes `null`.
bool nullableAfterBindings(Type *type, const type_bindings_t &bindings, size_t depth = 0) {
    while (type != nullptr && type->code() == TypeCode::TypeVar && depth < 64) {
        Type *bound = findTypeBinding(bindings, asVar(type)->name());
        if (bound == nullptr || bound == type) {
            break;
        }
        type = bound;
        ++depth;
    }
    return type != nullptr && asNullable(type) != nullptr;
}

/// The type a position whose `Match` cannot be built takes: a nullable position keeps only `null`
/// (`Never?`), and a position that was not nullable keeps no value (`Never`).
Type *emptyTypeForUnboundMatch(Type *type, const type_bindings_t &bindings) {
    return nullableAfterBindings(type, bindings) ? TupleType::nullable(Type::Never())
                                                 : Type::Never();
}

/// What one of a clause's type-parameter names (`uses F`) resolves to under `bindings`: the
/// resources of the function type the parameter is bound to (`Resolved`), the variable it is bound
/// to when that variable is not settled yet (`Unresolved`, under the new name: the entry waits for
/// the substitution that binds it), or a type it is bound to that can no longer become a function
/// type (`Failed`, under the name the clause wrote). `Resolved`'s resources may themselves carry
/// type parameters, which travel into the merged signature as entries of their own.
struct TypeUseResolution {
    enum class Kind : std::uint8_t { Unresolved, Resolved, Failed };

    Kind kind = Kind::Unresolved;
    std::string name;
    sem::ResourceSignature resources;
};

TypeUseResolution
resolveTypeUseBinding(const type_bindings_t &bindings, const sem::ResourceSignature::TypeUse &use) {
    TypeUseResolution resolution;
    resolution.name = use.name;
    Type *bound     = findTypeBinding(bindings, use.name);
    // A binding may stand for another variable (`F := T`): follow the chain until a variable this
    // substitution does not bind (the entry takes that name and waits) or a type.
    size_t depth = 0;
    while (bound != nullptr && bound->code() == TypeCode::TypeVar && depth < 64) {
        const std::string next = asVar(bound)->name();
        if (next == resolution.name) {
            // A variable bound to itself says nothing: it is still the variable the entry names.
            return resolution;
        }
        Type *const further = findTypeBinding(bindings, next);
        resolution.name     = next;
        if (further == nullptr || further == bound) {
            return resolution; // waits for the substitution that binds `next`
        }
        bound = further;
        ++depth;
    }
    if (bound == nullptr) {
        return resolution; // not bound here: the variable the entry names is still in scope
    }
    if (bound->code() == TypeCode::Function) {
        resolution.kind      = TypeUseResolution::Kind::Resolved;
        resolution.resources = static_cast<const FunctionType *>(bound)->resources();
        return resolution;
    }
    if (bound->code() == TypeCode::TypeVar) {
        return resolution; // a chain this reader stopped following still waits
    }
    if (bound->code() == TypeCallType::typeCode()) {
        // An application the type layer has not evaluated yet (its arguments still hold
        // variables): it may yet be a function type, so the entry stays open.
        return resolution;
    }
    resolution.kind = TypeUseResolution::Kind::Failed;
    return resolution;
}

/// The name of the first type-parameter entry a clause could not resolve because its parameter is
/// not a function type; empty when there is none.
std::string failedTypeUseOf(const sem::ResourceSignature &resources) {
    for (const sem::ResourceSignature::TypeUse &use : resources.typeUses) {
        if (use.failed) {
            return use.name;
        }
    }
    return {};
}

} // namespace

/// A factory holding `func` with the variables (and, when `extents` is not null, the named
/// extents) replaced; `changed` tells whether anything was. A `constas` parameter is part of the
/// declaration's identity, not a runtime argument: it is dropped when `dropConstas` says the
/// function itself is being instantiated (the call binds its value), and kept otherwise, so a
/// function type written inside a substituted type keeps its own value parameter.
FunctionTypeFactory rebuildFunctionType(
    FunctionType *func, const type_bindings_t &bindings, const ExtentValues *extents,
    bool dropConstas, bool &changed) {
    FunctionTypeFactory factory;
    factory.setHasCompileInfo(func->hasArgNames());
    // `expandTypePacks` substitutes with the `$unbound` placeholder alone: it lays out a written
    // type and binds nothing, so a `Match<rules>` there is still a parameter a call may bind and
    // must stay a `Match`, not become the empty type a call's unknown rule set leaves.
    const bool packExpansion =
        !bindings.empty() && std::all_of(bindings.begin(), bindings.end(), [](const auto &binding) {
            return binding.first == "$unbound" && binding.second == nullptr;
        });
    const auto replaced = [&](Type *type) {
        // A `Match<rules>` whose rule set is not bound at this call has no record to be built from
        // when the declaration writes the record at the position: the position it stands in can
        // hold only what its nullability allows, so the whole member becomes `Never?` (or `Never`
        // where no `null` was allowed). The empty type is decided before substituting inside the
        // member: replacing the application alone would leave a function type that still names
        // the unbound record.
        // A position a type parameter stands in is another matter: the call bound the parameter
        // to a type that reads such a record, so the position has no settled type at all. It keeps
        // that variable unbound -- the form the check already reads as a type not yet settled --
        // rather than taking the empty type the record itself would leave.
        Type *result = nullptr;
        if (!packExpansion && containsUnboundMatch(type, bindings)) {
            if (writtenUnboundMatch(type, bindings)) {
                result  = emptyTypeForUnboundMatch(type, bindings);
                changed = true;
            } else {
                type_bindings_t settled;
                settled.reserve(bindings.size());
                for (const auto &binding : bindings) {
                    if (binding.second == nullptr ||
                        !containsUnboundMatch(binding.second, bindings)) {
                        settled.push_back(binding);
                    }
                }
                result = substituteTypeVars(type, settled);
            }
        } else {
            result = substituteTypeVars(type, bindings);
        }
        if (extents != nullptr) {
            result = substituteExtentValues(result, *extents);
        }
        changed |= result != type;
        return result;
    };
    for (size_t i = 0; i < func->withTypesCount(); ++i) {
        // A pack in the `with` list (`<...WithOf<F>>`) whose members the substitution settles is
        // those members as **fixed** parameters, and it is asked before the rest slot is put back:
        // the pack's own position in the signature is what the `...` writes, and a call passes the
        // members and not the pack. Written the other way round, `<...WithOf<F>>` with one member
        // kept the rest slot as well as the member, the signature said one `with` parameter while
        // `StaticFuncTypeResolver::resolve` counted the rest slot away, and every call of
        // `Gradient<F>` was refused one argument short:
        // `'<__pack_0_0: float> () => float' cannot be called with argument types: <> (float)`
        // (an empty rest pack is a value in
        // the body, an empty tuple, and it enters neither the parameter list nor the function
        // type).
        if (TypeCallType::isExpand(func->withTypeAt(i))) {
            std::vector<Type *> members;
            Type *mismatch         = nullptr;
            const Expansion result = expandPack(func->withTypeAt(i), bindings, members, mismatch);
            if (result != Expansion::Keep) {
                changed = true;
                if (result == Expansion::Mismatch) {
                    members.push_back(mismatch);
                }
                for (size_t k = 0; k < members.size(); ++k) {
                    factory.addWithArg(
                        paramNameOf(func, i, "__w", i) + "_" + std::to_string(k),
                        members[k],
                        false);
                }
                continue;
            }
        }
        if (func->hasWithRest() && i + 1 == func->withTypesCount()) {
            factory.addWithRest(paramNameOf(func, i, "__w", i), replaced(func->withTypeAt(i)));
            continue;
        }
        if (func->withIsConstasAt(i)) {
            if (dropConstas) {
                changed = true;
                continue;
            }
            factory.addWithConstasArg(
                paramNameOf(func, i, "__w", i),
                replaced(func->withTypeAt(i)));
            continue;
        }
        factory.addWithArg(
            paramNameOf(func, i, "__w", i),
            replaced(func->withTypeAt(i)),
            func->withIsVarAt(i),
            func->withNeedsCompileTimeAt(i));
    }
    for (size_t i = 0; i < func->normTypesCount(); ++i) {
        const std::string name = paramNameOf(func, func->withTypesCount() + i, "__n", i);
        // The same reading as the `with` list above, on the ordinary parameters: `(...ParamsOf<F>)`
        // is the members the substitution settles, and a function of none of them declares none --
        // written the other way round, `Gradient<F>` of a function with no ordinary parameter kept
        // a rest slot the call never fills, and `<> (float)` was refused for it.
        if (TypeCallType::isExpand(func->normTypeAt(i))) {
            std::vector<Type *> members;
            Type *mismatch         = nullptr;
            const Expansion result = expandPack(func->normTypeAt(i), bindings, members, mismatch);
            if (result != Expansion::Keep) {
                changed = true;
                if (result == Expansion::Mismatch) {
                    members.push_back(mismatch);
                }
                for (size_t k = 0; k < members.size(); ++k) {
                    factory.addNormArg(name + "_" + std::to_string(k), members[k], false);
                }
                continue;
            }
        }
        if (func->hasRest() && i + 1 == func->normTypesCount()) {
            factory.addRestArg(name, replaced(func->normTypeAt(i)));
            continue;
        }
        if (func->normIsConstasAt(i)) {
            if (dropConstas) {
                // The value is known at the call: the instance has no such parameter.
                changed = true;
                continue;
            }
            factory.addConstasArg(name, replaced(func->normTypeAt(i)));
            continue;
        }
        factory.addNormArg(name, replaced(func->normTypeAt(i)), func->normIsVarAt(i));
    }
    factory.setExitType(func->hasExitType() ? replaced(func->exitType()) : nullptr);
    // The clause: what it says about parameters and ambient resources is the same after the
    // substitution, except the type parameters it names (`uses F`). A type declaration has no
    // parameter names to name its resources by, so it names the function type whose resources the
    // clause is (docs/reference/evaluation.cn.md 6.6), and the binding is read here where it is
    // known: the parameter's own clause joins the written one. A parameter bound to a variable
    // still in scope is renamed to it and waits for the substitution that binds it; a binding that
    // can no longer be a function type is recorded as a failed entry, which the caller reports by
    // name instead of returning the type.
    sem::ResourceSignature resources = func->resources();
    if (!resources.typeUses.empty()) {
        sem::ResourceSignature base = resources;
        base.typeUses.clear();
        const std::vector<sem::ResourceSignature::TypeUse> written = resources.typeUses;
        std::string failed;
        for (const sem::ResourceSignature::TypeUse &use : written) {
            const TypeUseResolution resolution = resolveTypeUseBinding(bindings, use);
            switch (resolution.kind) {
            case TypeUseResolution::Kind::Failed:
                if (failed.empty()) {
                    failed = use.name;
                }
                break;
            case TypeUseResolution::Kind::Resolved:
                if (base.mode == sem::ResourceSignature::Mode::Generic) {
                    break; // an open half joined the clause: the union is open and stays so
                }
                base = sem::both(base, resolution.resources);
                break;
            case TypeUseResolution::Kind::Unresolved:
                if (base.mode == sem::ResourceSignature::Mode::Generic) {
                    break;
                }
                if (std::none_of(base.typeUses.begin(), base.typeUses.end(), [&](const auto &own) {
                        return own.name == resolution.name;
                    })) {
                    sem::ResourceSignature::TypeUse entry;
                    entry.name = resolution.name;
                    base.typeUses.push_back(std::move(entry));
                }
                break;
            }
        }
        std::sort(base.typeUses.begin(), base.typeUses.end(), [](const auto &a, const auto &b) {
            return a.name < b.name;
        });
        if (!failed.empty()) {
            sem::ResourceSignature::TypeUse entry;
            entry.name   = failed;
            entry.failed = true;
            base.typeUses.push_back(std::move(entry));
        }
        resources = base;
        if (!(resources == func->resources())) {
            changed = true;
        }
    }
    factory.setResources(resources);
    return factory;
}

/// A module type whose arguments are plain types (OtherType::typeArguments): the algebra
/// descends through them. Any other module type is opaque.
OtherType *asTypeApplication(Type *type) {
    if (type == nullptr || !type->isOtherType()) {
        return nullptr;
    }
    auto *other = static_cast<OtherType *>(type);
    return other->typeArguments() && other->paramCount() > 0 ? other : nullptr;
}

/// Whether any function type in `type` writes a resource clause. Only such a clause can be left
/// open by another occurrence of a variable a type is already solved to, so only it makes the
/// walk of unifyTypeVars worth continuing into a pattern whose variables are all solved.
bool writesResourceClause(Type *type) {
    if (type == nullptr) {
        return false;
    }
    switch (type->code()) {
    case TypeCode::Function: {
        const auto *func = static_cast<const FunctionType *>(type);
        if (func->resources().mode != sem::ResourceSignature::Mode::Generic) {
            return true;
        }
        if (func->hasExitType() && writesResourceClause(func->exitType())) {
            return true;
        }
        for (size_t i = 0; i < func->withTypesCount(); ++i) {
            if (writesResourceClause(func->withTypeAt(i))) {
                return true;
            }
        }
        for (size_t i = 0; i < func->normTypesCount(); ++i) {
            if (writesResourceClause(func->normTypeAt(i))) {
                return true;
            }
        }
        return false;
    }
    case TypeCode::Array:
        return writesResourceClause(static_cast<const ArrayType *>(type)->elemType());
    case TypeCode::Tuple: {
        const auto *tuple = static_cast<const TupleType *>(type);
        for (size_t i = 0; i < tuple->size(); ++i) {
            if (writesResourceClause(tuple->typeAt(i))) {
                return true;
            }
        }
        return false;
    }
    case TypeCode::Struct: {
        const auto *record = static_cast<const StructType *>(type);
        if (record->named()) {
            for (size_t i = 0; i < record->typeArgCount(); ++i) {
                if (writesResourceClause(record->typeArgAt(i))) {
                    return true;
                }
            }
            return false;
        }
        for (size_t i = 0; i < record->size(); ++i) {
            if (writesResourceClause(record->typeAt(i))) {
                return true;
            }
        }
        return false;
    }
    default:
        break;
    }
    if (const OtherType *application = asTypeApplication(type); application != nullptr) {
        for (size_t i = 0; i < application->paramCount(); ++i) {
            if (writesResourceClause(application->params()[i])) {
                return true;
            }
        }
    }
    return false;
}

/// Whether one of the solved variables in `names` is solved to a type that writes a resource
/// clause (see writesResourceClause).
bool anySolutionWritesResourceClause(
    const std::vector<std::string> &names, const type_bindings_t &bindings) {
    for (const std::string &name : names) {
        if (writesResourceClause(findTypeBinding(bindings, name))) {
            return true;
        }
    }
    return false;
}

} // namespace

TupleType *findRepeatedMark(Type *type) {
    if (type == nullptr) {
        return nullptr;
    }
    const auto among = [](std::span<Type *const> types) -> TupleType * {
        for (Type *member : types) {
            if (TupleType *found = findRepeatedMark(member)) {
                return found;
            }
        }
        return nullptr;
    };
    switch (type->code()) {
    case TypeCode::Array:
        return findRepeatedMark(static_cast<ArrayType *>(type)->elemType());
    case TypeCode::Tuple: {
        auto *tuple = static_cast<TupleType *>(type);
        if (tuple->isTagged()) {
            TupleType *inner = asTagged(tuple->payloadType());
            if (inner != nullptr && inner->tag() == tuple->tag()) {
                return tuple;
            }
            return findRepeatedMark(tuple->payloadType());
        }
        return among(tuple->types());
    }
    case TypeCode::Struct: {
        auto *record = static_cast<StructType *>(type);
        // A named type is its declaration and type arguments; its fields are derived from
        // them, so looking at the arguments is enough (and cannot walk a declared type's
        // fields, which a named type prints but does not expose).
        if (record->named()) {
            return among(record->typeArgs());
        }
        return among(record->types());
    }
    case TypeCode::Function: {
        auto *func = static_cast<FunctionType *>(type);
        if (TupleType *found = among(func->withTypesSpan())) {
            return found;
        }
        if (TupleType *found = among(func->normTypesSpan())) {
            return found;
        }
        return func->hasExitType() ? findRepeatedMark(func->exitType()) : nullptr;
    }
    default:
        break;
    }
    if (OtherType *applied = asTypeApplication(type)) {
        return among(applied->paramsSpan());
    }
    return nullptr;
}

namespace {

bool containsTypeVarVisiting(Type *type, std::unordered_set<const Type *> &visited) {
    if (type == nullptr) {
        return false;
    }
    if (type->code() == TypeCode::TypeVar) {
        return true;
    }
    if (type->code() == TypeCode::TypeFunc) {
        return false;
    }
    if (type->code() == MatchTypeType::typeCode()) {
        std::vector<std::string> names;
        collectTypeVars(type, names);
        return !names.empty();
    }
    if (!visited.insert(type).second) {
        return false;
    }
    bool found = false;
    forEachTypeMember(type, [&](const Type *member) {
        if (!found) {
            found = containsTypeVarVisiting(const_cast<Type *>(member), visited);
        }
    });
    return found;
}

} // namespace

bool containsTypeVar(Type *type) {
    std::unordered_set<const Type *> visited;
    return containsTypeVarVisiting(type, visited);
}

bool containsUnboundMatch(Type *type, const type_bindings_t &bindings) {
    return unboundMatchInType(type, bindings, true);
}

Type *expandTypePacks(Type *type) {
    // Nothing is bound; the placeholder only keeps the substitution from returning at once.
    static const type_bindings_t kNothingBound{{"$unbound", nullptr}};
    return substituteTypeVars(type, kNothingBound);
}

Type *substituteTypeVars(Type *type, const type_bindings_t &bindings) {
    if (type == nullptr || bindings.empty()) {
        return type;
    }
    if (gPackScope != nullptr && TypeCallType::isPack(type)) {
        // A pack written out (what `ParamsOf<F>` computed): it stands for the member at the index
        // of the expansion that reads it.
        return packMemberFor(*gPackScope, type->toString(), type);
    }
    if (TypeCallType::isExpand(type)) {
        // `..E` where a whole type stands, and not as an element of a tuple: the one type per
        // member that `E` makes, as the tuple they make it (design principles 7.6). A pack of one
        // member is a one-member tuple, and an empty pack the empty tuple. A pack nothing bound
        // yet leaves the node waiting, with its body substituted as far as `bindings` reach.
        Type *body = static_cast<TypeCallType *>(type)->paramsSpan()[0];
        std::vector<Type *> members;
        Type *mismatch         = nullptr;
        const Expansion result = expandPack(type, bindings, members, mismatch);
        if (result == Expansion::Keep) {
            Type *moved = substituteTypeVars(body, bindings);
            return moved == body ? type : TypeCallType::makeExpand(moved);
        }
        if (result == Expansion::Mismatch) {
            members.push_back(mismatch);
        }
        return TupleType::create(std::move(members));
    }
    switch (type->code()) {
    case TypeCode::TypeVar: {
        Type *bound = findTypeBinding(bindings, asVar(type)->name());
        if (bound != nullptr && gPackScope != nullptr && TypeCallType::isPack(bound)) {
            return packMemberFor(*gPackScope, asVar(type)->name(), bound);
        }
        return bound != nullptr ? bound : type;
    }
    case TypeCode::Array: {
        auto *array = static_cast<ArrayType *>(type);
        Type *elem  = substituteTypeVars(array->elemType(), bindings);
        // The shape belongs to the type: substituting the element type keeps the dimensions,
        // the pack and the open rank.
        return elem == array->elemType() ? type : array->withElementType(elem);
    }
    case TypeCode::Stream: {
        // `T..` with `T` bound is the stream of what `T` became; the terminal type a stream
        // states is substituted the same way.
        auto *stream   = static_cast<StreamType *>(type);
        Type *elem     = substituteTypeVars(stream->elemType(), bindings);
        Type *terminal = stream->terminalType() != nullptr
                             ? substituteTypeVars(stream->terminalType(), bindings)
                             : nullptr;
        return elem == stream->elemType() && terminal == stream->terminalType()
                   ? type
                   : StreamType::create(elem, stream->resources(), terminal);
    }
    case TypeCode::Tuple: {
        auto *tuple  = static_cast<TupleType *>(type);
        bool changed = false;
        std::vector<Type *> types;
        types.reserve(tuple->size());
        for (Type *elem : tuple->types()) {
            if (TypeCallType::isExpand(elem)) {
                Type *mismatch         = nullptr;
                const Expansion result = expandPack(elem, bindings, types, mismatch);
                if (result == Expansion::Mismatch) {
                    types.push_back(mismatch);
                }
                if (result != Expansion::Keep) {
                    changed = true;
                    continue;
                }
            }
            types.push_back(substituteTypeVars(elem, bindings));
            changed |= types.back() != elem;
        }
        if (!changed) {
            return type;
        }
        if (tuple->isNullable()) {
            return TupleType::nullable(types.front());
        }
        if (tuple->isFallible()) {
            return TupleType::fallible(types.front());
        }
        return tuple->isCell() ? TupleType::cell(types.front()) : TupleType::create(types);
    }
    case TypeCode::Struct: {
        auto *record = static_cast<StructType *>(type);
        bool changed = false;
        if (record->named()) {
            // A named instance is its declaration with its arguments: substitute in the
            // arguments, and the type is the same declaration instantiated anew
            // (`Entry<K, V>` with K, V bound is `Entry<int, string>`), never an anonymous
            // struct with the fields written out.
            std::vector<Type *> args;
            args.reserve(record->typeArgCount());
            for (Type *arg : record->typeArgs()) {
                args.push_back(substituteTypeVars(arg, bindings));
                changed |= args.back() != arg;
            }
            StructType *instance = changed ? StructType::get(record->decl(), args) : record;
            // A local named type has no type arguments of its own and captures the type
            // variables of the function that declares it in its fields (`outer::<T>` with
            // `type Holder = { f: (y: T) => T }`). Its declaration and arguments do not name
            // those variables, so the fields are the only place they are replaced. The member
            // walk is the shared one; a field's replacement is collected only when the type
            // still carries a variable, so concrete named types cost no extra walk.
            if (!containsTypeVar(instance)) {
                return instance;
            }
            std::vector<Type *> fields;
            fields.reserve(instance->size());
            bool fieldChanged = false;
            for (size_t i = 0; i < instance->size(); ++i) {
                Type *field = substituteTypeVars(instance->typeAt(i), bindings);
                fields.push_back(field);
                fieldChanged |= field != instance->typeAt(i);
            }
            return fieldChanged ? instance->withFieldTypes(fields) : instance;
        }
        StructTypeFactory factory;
        for (size_t i = 0; i < record->size(); ++i) {
            Type *field = substituteTypeVars(record->typeAt(i), bindings);
            changed |= field != record->typeAt(i);
            factory.add(std::string(record->fieldName(i)), field);
        }
        return changed ? factory.build() : type;
    }
    case TypeCode::Function: {
        bool changed                = false;
        FunctionTypeFactory factory = rebuildFunctionType(
            static_cast<FunctionType *>(type),
            bindings,
            nullptr,
            false,
            changed);
        if (!changed) {
            return type;
        }
        FunctionType *rebound = factory.build();
        // A clause's type parameter has to stand for a function type: there is no function type to
        // take the resources of, and the type is the failure, named by the parameter the clause
        // wrote (`static error` at the use that reached it, like any other type-position failure).
        if (const std::string failed = failedTypeUseOf(rebound->resources()); !failed.empty()) {
            return StaticErrorType::create(
                "`uses " + failed + "`: " + failed + " is not a function type");
        }
        return rebound;
    }
    default:
        break;
    }
    if (type->code() == MatchTypeType::typeCode()) {
        // A `match type` in a type position: with a concrete subject it is the result of the
        // first case that selects the subject, by shape or by identity, and nothing else of it is
        // looked at; with a type variable still in the subject it waits.
        auto *match   = static_cast<MatchTypeType *>(type);
        Type *subject = substituteTypeVars(match->subject(), bindings);
        if (const StaticErrorType *failure = findStaticErrorType(subject)) {
            // A subject that evaluated to a failure is no type any case can select: the failure is
            // what the match is, with the chain it already carries.
            return const_cast<StaticErrorType *>(failure);
        }
        if (TypeCallType::isPack(subject)) {
            // A type function applied to a pack of known members is applied to each member, and
            // the pack of the answers is its answer: `Tangent<ParamsOf<F>>` is one tangent per
            // parameter of `F`, and `...ElementOf<A>` is one element type per array (design
            // principles 7.6). A case that writes a pack pattern takes the pack apart instead --
            // that is what `FirstOf<P>` is -- so the pack is one subject and not a list exactly
            // where a case says how to take it apart.
            bool takesPackApart = false;
            for (size_t arm = 0; arm < match->armCount(); ++arm) {
                takesPackApart |= !match->armPackPatterns(arm).empty();
            }
            if (!takesPackApart) {
                std::vector<Type *> params(match->paramsSpan().begin(), match->paramsSpan().end());
                std::vector<Type *> mapped;
                for (Type *member : TypeCallType::packMembers(subject)) {
                    params[0] = member;
                    mapped.push_back(substituteTypeVars(match->cloneWithParams(params), bindings));
                }
                return TypeCallType::makePack(mapped);
            }
        }
        if (!containsTypeVar(subject)) {
            const uint16_t shapes = typeShapeBits(subject);
            // A case may carry a guard (`case p when pred => ...`, design principles 7.5).
            // A case is taken when its pattern selects the subject *and* the
            // predicate holds; a predicate that does not hold sends the subject on to the case
            // written after it. A predicate nobody has answered yet is neither of those: it takes
            // no case at all and the match waits, because an answer this build does not have is
            // not an answer of false -- the unguarded case after a guarded one would otherwise
            // take a subject the guard was written to decide (`FamilyOf<int>` answered `int[5]`,
            // the default, while `is_numeric::<int>` was never asked).
            bool undecided        = false;
            // The bindings a guard or a tag is answered with: the ones this substitution has,
            // then the ones an earlier substitution recorded while it could not ask.
            const auto effectiveBindings = [&](const type_bindings_t &binds) {
                type_bindings_t effective = binds;
                for (const auto &entry : match->pendingGuardBindings()) {
                    if (findTypeBinding(effective, entry.first) == nullptr) {
                        effective.push_back(entry);
                    }
                }
                return effective;
            };
            const auto guardHolds = [&](size_t arm, const type_bindings_t &binds) {
                const std::shared_ptr<const TypeCaseGuard> &guard = match->armGuard(arm);
                if (guard == nullptr) {
                    return true;
                }
                const TypeCaseGuardEvaluator &evaluate = typeCaseGuardEvaluator();
                if (!evaluate) {
                    undecided = true;
                    return false;
                }
                // The guard is written in the type function's body, so the types it reads are that
                // function's parameters, and this substitution is the one that binds them -- the
                // bindings the match carries are the ones an earlier substitution recorded while
                // it could not run the predicate (a match with nothing left to bind is not
                // substituted again).
                const std::optional<bool> answer =
                    evaluate(guard, subject, effectiveBindings(binds));
                if (!answer.has_value()) {
                    undecided = true;
                    return false;
                }
                return *answer;
            };
            for (size_t arm = 0; arm < match->armCount() && !undecided; ++arm) {
                // A case that takes the pack apart selects it by the pattern it writes, and its
                // names stand for the members the pattern reached (design principles 7.6).
                for (Type *pattern : match->armPackPatterns(arm)) {
                    type_bindings_t taken = bindings;
                    if (takePackApart(pattern, subject, taken) && guardHolds(arm, taken)) {
                        return substituteTypeVars(match->armResult(arm), taken);
                    }
                }
                // A case that takes an array type apart (`case E[...Dims]`) selects it the same
                // way, and the dimensions it reached are the pack the result writes back
                // (`E[?, ...Dims]`) and, as an extent, the number of them (`int[Dims]`).
                for (Type *pattern : match->armArrayPatterns(arm)) {
                    type_bindings_t taken = bindings;
                    ExtentValues values;
                    ExtentPacks packs;
                    if (takeArrayApart(pattern, subject, taken, values, packs) &&
                        guardHolds(arm, taken)) {
                        return substituteExtentValues(
                            substituteTypeVars(match->armResult(arm), taken),
                            values,
                            packs);
                    }
                }
                bool selected = (match->armShapes(arm) & shapes) != 0;
                if (!selected) {
                    // A tag pattern selects the types whose declaration carries the tag, and that
                    // is a fact this layer does not read: the build answers it
                    // (`typeCaseTagEvaluator`). An answer nobody has given yet leaves the arm
                    // unchosen and the match waiting, as an unsettled guard does.
                    for (const std::string &tag : match->armTags(arm)) {
                        const TypeCaseTagEvaluator &ask = typeCaseTagEvaluator();
                        if (!ask) {
                            undecided = true;
                            break;
                        }
                        const std::optional<bool> answer = ask(tag, subject);
                        if (!answer.has_value()) {
                            // A tag the build cannot name is no answer, so the arm is not taken and
                            // the match waits. The name is read where the module's imports are
                            // known -- the build's `visitTypeMatchNode`, which reports a name that
                            // is no tag -- and a tag written in a type position reaches no such
                            // reader: this layer is the only place it is seen, and here it is only
                            // undecided.
                            undecided = true;
                            break;
                        }
                        if (*answer) {
                            selected = true;
                            break;
                        }
                    }
                }
                for (Type *identity : match->armIdentities(arm)) {
                    Type *pattern = substituteTypeVars(identity, bindings);
                    selected |= !containsTypeVar(pattern) && typeEquals(subject, pattern);
                }
                if (selected && guardHolds(arm, bindings)) {
                    return substituteTypeVars(match->armResult(arm), bindings);
                }
            }
            // No case selected. Substitute the unchosen arms too: their result types may still
            // mention the function's parameters, but they must not make this concrete refusal look
            // like a match still waiting for a type binding.
            std::vector<Type *> params;
            params.reserve(match->paramCount());
            for (Type *param : match->paramsSpan()) {
                params.push_back(substituteTypeVars(param, bindings));
            }
            // A case a guard decided, or one whose tag only a build can answer, may be the one this
            // substitution could not take, because neither is a type: they need a build that runs
            // Camel. The bindings are kept with the match -- they are the last thing that knows
            // what `T` is once the type function is applied -- and the build that answers reads
            // them (typevar.h, `typeCaseGuardEvaluator`, `typeCaseTagEvaluator`).
            bool waitsForBuild = false;
            for (size_t arm = 0; arm < match->armCount(); ++arm) {
                waitsForBuild |= match->armGuard(arm) != nullptr || !match->armTags(arm).empty();
            }
            if (waitsForBuild) {
                return match->withPendingGuardBindings(
                    std::span<Type *const>(params.data(), params.size()),
                    bindings);
            }
            return match->cloneWithParams(params);
        }
    }
    // An application whose single value parameter a call has resolved (`Match<rules>`) is that
    // resolved type: the instance key carries the value and the build has computed the record or
    // enum the application stands for. This is the same answer the value layer gives with
    // `substituteTypeValues`, read from the bindings the instance is built at. It is asked before
    // `asTypeApplication`: a value-only application has no type parameters, and that test admits
    // only applications that have them. The substitution runs over the whole function type
    // (`instantiateFunctionType`), so parameters and the result are resolved together.
    if (type->code() == TypeCallType::typeCode()) {
        const auto *call = static_cast<const TypeCallType *>(type);
        const auto held  = call->valuesSpan();
        if (call->paramCount() == 0 && held.size() == 1 && held.front().isParam()) {
            if (Type *bound = findTypeBinding(bindings, "$value:" + held.front().parameter);
                bound != nullptr) {
                return bound;
            }
        }
    }
    if (type->code() == EnumType::typeCode()) {
        auto *enumeration = static_cast<EnumType *>(type);
        if (!enumeration->complete()) {
            return type;
        }
        std::vector<Type *> args;
        args.reserve(enumeration->paramCount());
        bool changed = false;
        for (Type *arg : enumeration->paramsSpan()) {
            args.push_back(substituteTypeVars(arg, bindings));
            changed |= args.back() != arg;
        }
        EnumType *instance = changed ? EnumType::get(enumeration->decl(), args) : enumeration;
        // A local enum captures the type variables of the function that declares it in the
        // payloads of its variants, just as a local named struct does in its fields. The
        // declaration's own parameters are put into the payloads when an instance reads its
        // variants, so a binding of one of those is already carried by the new arguments; only a
        // binding of a variable the declaration does not bind itself (an enclosing function's
        // variable) has to be put into the payloads here. Whether such a variable occurs is read
        // from the declaration's written payloads, not from an instance: reading an instance's
        // variants computes them, and a recursive enum would be read while its own computation
        // is still running.
        if (instance->pending()) {
            return instance;
        }
        const std::vector<std::string> &ownParams = enumeration->decl()->params();
        std::vector<std::string> outerNames;
        for (const auto &[name, bound] : bindings) {
            if (bound != nullptr &&
                std::find(ownParams.begin(), ownParams.end(), name) == ownParams.end()) {
                outerNames.push_back(name);
            }
        }
        bool payloadBinding = false;
        for (const EnumVariant &variant : enumeration->decl()->variants()) {
            for (Type *field : variant.fieldTypes) {
                std::vector<std::string> names;
                collectTypeVars(field, names);
                payloadBinding = std::any_of(
                    outerNames.begin(),
                    outerNames.end(),
                    [&](const std::string &outer) {
                        return std::find(names.begin(), names.end(), outer) != names.end();
                    });
                if (payloadBinding) {
                    break;
                }
            }
            if (payloadBinding) {
                break;
            }
        }
        if (!payloadBinding) {
            return instance;
        }
        std::vector<std::vector<Type *>> fields;
        fields.reserve(instance->variantCount());
        bool fieldChanged = false;
        for (const EnumVariant &variant : instance->variants()) {
            std::vector<Type *> variantFields;
            variantFields.reserve(variant.fieldTypes.size());
            for (Type *field : variant.fieldTypes) {
                Type *substituted = substituteTypeVars(field, bindings);
                variantFields.push_back(substituted);
                fieldChanged |= substituted != field;
            }
            fields.push_back(std::move(variantFields));
        }
        return fieldChanged ? instance->withVariantFieldTypes(fields) : instance;
    }
    if (OtherType *applied = asTypeApplication(type)) {
        bool changed = false;
        std::vector<Type *> params;
        params.reserve(applied->paramCount());
        for (Type *param : applied->paramsSpan()) {
            params.push_back(substituteTypeVars(param, bindings));
            changed |= params.back() != param;
        }
        if (!changed) {
            return type;
        }
        const std::span<Type *const> arguments(params.data(), params.size());
        // An application whose value arguments still name the parameters of the declaration it
        // stands in (`ShapeOf<F, const has_aux>`) is not evaluated here: `evaluate` reads types
        // only, so it would compute the body with no value at all and drop the values the call has
        // yet to give. It stays the application it is, values and all, and the build that binds
        // them computes it (typevar.h, `substituteTypeValues`).
        bool waitsForValues = false;
        std::span<const TypeValue> heldValues;
        if (type->code() == TypeCallType::typeCode()) {
            heldValues = static_cast<const TypeCallType *>(type)->valuesSpan();
            waitsForValues =
                std::any_of(heldValues.begin(), heldValues.end(), [](const TypeValue &value) {
                    return value.isParam();
                });
        }
        if (!waitsForValues && type->code() == TypeCallType::typeCode() &&
            std::none_of(params.begin(), params.end(), containsTypeVar)) {
            // A type function whose arguments are all concrete is the type it computes (one it
            // does not accept stays a call, and is reported where the type is used). The
            // placeholder of a `typeof e` is a type variable to this layer, so an unresolved one
            // counts as not concrete: the front end resolves it before this call.
            //
            // A module application kept while its type arguments held type variables (`Jvp<F, m>`)
            // carries concrete values by now: a nonzero constant is what the module's value
            // evaluator reads, and `evaluate` alone would compute the zero default. The type-only
            // evaluation remains the first answer for an application whose values are all zero or
            // none (`Jvp<F>`), which keeps its old identity.
            const auto *call = static_cast<const TypeCallType *>(type);
            std::string error;
            const bool anyNonZero =
                std::any_of(heldValues.begin(), heldValues.end(), [](const TypeValue &value) {
                    return value.isInt() && value.number != 0;
                });
            if (anyNonZero) {
                if (Type *computed = TypeCallType::evaluateWithValues(
                        call->name(),
                        arguments,
                        heldValues,
                        error)) {
                    if (gPackScope != nullptr && TypeCallType::isPack(computed)) {
                        return packMemberFor(*gPackScope, type->toString(), computed);
                    }
                    return computed;
                }
            }
            if (Type *computed = TypeCallType::evaluate(call->name(), arguments, error)) {
                if (gPackScope != nullptr && TypeCallType::isPack(computed)) {
                    return packMemberFor(*gPackScope, type->toString(), computed);
                }
                return computed;
            }
        }
        return applied->cloneWithParams(arguments);
    }
    // Primitive types, and module types whose arguments are not plain types: what those
    // arguments mean is the type's own business, so variables are not accepted among them in
    // the first place.
    return type;
}

FunctionType *substituteFunctionType(FunctionType *func, const type_bindings_t &bindings) {
    if (func == nullptr) {
        return nullptr;
    }
    bool changed         = false;
    FunctionType *result = rebuildFunctionType(func, bindings, nullptr, false, changed).build();
    return changed ? result : func;
}

OpenFunctionType *instantiateFunctionType(
    FunctionType *type, const type_bindings_t &bindings, const ExtentValues *extents) {
    bool changed = false;
    return rebuildFunctionType(type, bindings, extents, extents != nullptr, changed).buildOpen();
}

Type *substituteExtentValues(Type *type, const ExtentValues &values, const ExtentPacks &packs) {
    if (type == nullptr || (values.empty() && packs.empty())) {
        return type;
    }
    // A dimension pack written where an extent stands is how many dimensions it stands for: the
    // one name answers the dimensions themselves (`E[?, ...Dims]` puts them back) and their
    // number (`int[Dims]`, which is the rank). One reading, and it is the length of the pack, the
    // count `indices` walks in the value layer -- so a type states the rank of a shape it is given
    // without a second spelling for it.
    ExtentValues named = values;
    for (const auto &[name, dims] : packs) {
        named[name] = static_cast<int64_t>(dims.size());
    }
    switch (type->code()) {
    case TypeCode::Array: {
        auto *array = static_cast<ArrayType *>(type);
        Type *elem  = substituteExtentValues(array->elemType(), named, packs);
        // An array's own extents name values too (`f32[n]` with a `constas n: int`), and they are
        // where such a name lives now that `[]` is the core array type: replace them as the type
        // arguments of a module type are replaced, so the parameter of a call becomes the concrete
        // one (`f32[3]`) and an argument of another extent is refused (design principles 7.4 gives
        // the shape check to the core). While the name stayed in the type, an array with a named
        // extent accepts every extent, so `total(3, ones([4]))` with `x: f32[n]` was taken as it
        // was.
        if (const Type *replaced = array->withExtentValues(named, packs); replaced != nullptr) {
            array = const_cast<ArrayType *>(static_cast<const ArrayType *>(replaced));
        }
        return elem == array->elemType() ? array : array->withElementType(elem);
    }
    case TypeCode::Stream: {
        // A stream's type holds no extent of its own: its element and terminal types may.
        auto *stream   = static_cast<StreamType *>(type);
        Type *elem     = substituteExtentValues(stream->elemType(), named, packs);
        Type *terminal = stream->terminalType() != nullptr
                             ? substituteExtentValues(stream->terminalType(), named, packs)
                             : nullptr;
        return elem == stream->elemType() && terminal == stream->terminalType()
                   ? type
                   : StreamType::create(elem, stream->resources(), terminal);
    }
    case TypeCode::Tuple: {
        auto *tuple  = static_cast<TupleType *>(type);
        bool changed = false;
        std::vector<Type *> types;
        types.reserve(tuple->size());
        for (Type *elem : tuple->types()) {
            types.push_back(substituteExtentValues(elem, named, packs));
            changed |= types.back() != elem;
        }
        if (!changed) {
            return type;
        }
        if (tuple->isNullable()) {
            return TupleType::nullable(types.front());
        }
        if (tuple->isFallible()) {
            return TupleType::fallible(types.front());
        }
        return tuple->isCell() ? TupleType::cell(types.front()) : TupleType::create(types);
    }
    case TypeCode::Struct: {
        auto *record = static_cast<StructType *>(type);
        bool changed = false;
        if (record->named()) {
            std::vector<Type *> args;
            args.reserve(record->typeArgCount());
            for (Type *arg : record->typeArgs()) {
                args.push_back(substituteExtentValues(arg, named, packs));
                changed |= args.back() != arg;
            }
            return changed ? StructType::get(record->decl(), args) : type;
        }
        StructTypeFactory factory;
        for (size_t i = 0; i < record->size(); ++i) {
            Type *field = substituteExtentValues(record->typeAt(i), named, packs);
            changed |= field != record->typeAt(i);
            factory.add(std::string(record->fieldName(i)), field);
        }
        return changed ? factory.build() : type;
    }
    case TypeCode::Function: {
        bool changed = false;
        FunctionTypeFactory factory =
            rebuildFunctionType(static_cast<FunctionType *>(type), {}, &named, false, changed);
        return changed ? factory.build() : type;
    }
    default:
        break;
    }
    if (type->isOtherType()) {
        // A module type decides what its named extents mean (`Tensor` keeps them as a shape).
        // A type that knows nothing of them leaves the type alone.
        if (const Type *replaced = type->withExtentValues(named, packs);
            replaced != nullptr && replaced != type) {
            return const_cast<Type *>(replaced);
        }
    }
    return type;
}

Type *substituteExtentForms(Type *type, const ExtentFormValues &forms) {
    if (type == nullptr || forms.empty()) {
        return type;
    }
    // An array's extents are where a shape lives, and the containers recurse so that a type
    // written inside another one is renamed too (design principles 7.4).
    switch (type->code()) {
    case TypeCode::Array: {
        auto *array = static_cast<ArrayType *>(type);
        Type *elem  = substituteExtentForms(array->elemType(), forms);
        if (elem == nullptr) {
            return nullptr;
        }
        // An array's own extents are where the name a body writes lives (`T[n]`), and the element
        // type is renamed by the recursion above.
        const Type *renamed = array->withExtentForms(forms);
        if (renamed == nullptr) {
            return nullptr;
        }
        if (elem == array->elemType()) {
            return const_cast<Type *>(renamed);
        }
        // An array whose shape came out empty is its element type.
        const ArrayType *renamedArray = asArrayType(renamed);
        return renamedArray != nullptr ? renamedArray->withElementType(elem) : elem;
    }
    case TypeCode::Stream: {
        auto *stream = static_cast<StreamType *>(type);
        Type *elem   = substituteExtentForms(stream->elemType(), forms);
        if (elem == nullptr) {
            return nullptr;
        }
        Type *terminal = stream->terminalType() != nullptr
                             ? substituteExtentForms(stream->terminalType(), forms)
                             : nullptr;
        if (stream->terminalType() != nullptr && terminal == nullptr) {
            return nullptr;
        }
        return elem == stream->elemType() && terminal == stream->terminalType()
                   ? type
                   : StreamType::create(elem, stream->resources(), terminal);
    }
    case TypeCode::Tuple: {
        auto *tuple  = static_cast<TupleType *>(type);
        bool changed = false;
        std::vector<Type *> types;
        types.reserve(tuple->size());
        for (Type *elem : tuple->types()) {
            Type *replaced = substituteExtentForms(elem, forms);
            if (replaced == nullptr) {
                return nullptr;
            }
            types.push_back(replaced);
            changed |= replaced != elem;
        }
        if (!changed) {
            return type;
        }
        if (tuple->isNullable()) {
            return TupleType::nullable(types.front());
        }
        if (tuple->isFallible()) {
            return TupleType::fallible(types.front());
        }
        return tuple->isCell() ? TupleType::cell(types.front()) : TupleType::create(types);
    }
    case TypeCode::Struct: {
        auto *record = static_cast<StructType *>(type);
        bool changed = false;
        if (record->named()) {
            std::vector<Type *> args;
            args.reserve(record->typeArgCount());
            for (Type *arg : record->typeArgs()) {
                Type *replaced = substituteExtentForms(arg, forms);
                if (replaced == nullptr) {
                    return nullptr;
                }
                args.push_back(replaced);
                changed |= replaced != arg;
            }
            return changed ? StructType::get(record->decl(), args) : type;
        }
        StructTypeFactory factory;
        for (size_t i = 0; i < record->size(); ++i) {
            Type *field = substituteExtentForms(record->typeAt(i), forms);
            if (field == nullptr) {
                return nullptr;
            }
            changed |= field != record->typeAt(i);
            factory.add(std::string(record->fieldName(i)), field);
        }
        return changed ? factory.build() : type;
    }
    default:
        break;
    }
    // A function type, a module type and any other kind that keeps its extents its own way: it is
    // left as it is, and the name stays for the instance to resolve.
    return type;
}

namespace {

/// A parameter list of a function type that holds a pack of parameters (`..P`, the member
/// `$expand<P>` of the list with `P` a type variable) against the parameters of an actual function
/// type: the positions before and after the pack are matched in pairs by `pair`, and the ones
/// between are the members `P` is bound to. A list without a pack is matched position by position.
/// False when the counts cannot agree or `pair` refuses a pair.
template <typename Pair>
bool matchParameterList(
    std::span<Type *const> want, std::span<Type *const> have, type_bindings_t &bindings,
    Pair &&pair) {
    size_t at = want.size();
    for (size_t i = 0; i < want.size(); ++i) {
        if (TypeCallType::isExpand(want[i]) &&
            static_cast<TypeCallType *>(want[i])->paramsSpan()[0]->code() == TypeCode::TypeVar) {
            at = i;
            break;
        }
    }
    if (at == want.size()) {
        if (want.size() != have.size()) {
            return false;
        }
        bool ok = true;
        for (size_t i = 0; i < want.size(); ++i) {
            ok = pair(want[i], have[i]) && ok;
        }
        return ok;
    }
    const size_t fixed = want.size() - 1;
    if (have.size() < fixed) {
        return false;
    }
    bool ok = true;
    for (size_t i = 0; i < at; ++i) {
        ok = pair(want[i], have[i]) && ok;
    }
    const size_t after = want.size() - at - 1;
    for (size_t i = 0; i < after; ++i) {
        ok = pair(want[at + 1 + i], have[have.size() - after + i]) && ok;
    }
    const std::string &name =
        static_cast<TypeVarType *>(static_cast<TypeCallType *>(want[at])->paramsSpan()[0])->name();
    if (findTypeBinding(bindings, name) == nullptr) {
        const std::vector<Type *> members(have.begin() + at, have.end() - after);
        bindings.emplace_back(name, TypeCallType::makePack(members));
    }
    return ok;
}

/// The type an open-rank pattern binds from a value that is not an array: `T[..]` includes rank 0,
/// and a rank-zero array is that element (design principles 7.4), so the element type is what the
/// value constrains. nullptr when the pattern is not an open rank with no prefix -- `T[]` and
/// `T[3, ..]` state dimensions a non-array value does not have, so nothing binds and the value does
/// not enter either -- and when the actual is already an array, whose own element the array arm
/// below pairs with.
///
/// One judgement for both walkers: `bindTypeVars` and `unifyTypeVars` do not each answer "the codes
/// differ, so nothing binds" -- exactly the answer design principles 7.4
/// overrules for `T[..]`. `rankZeroType()` is where the shape is decided, so the binding and
/// `ArrayType::assignableFrom` (array.cpp, the membership check that follows) ask one place.
Type *rankZeroBindTarget(Type *pattern, Type *actual) {
    if (pattern == nullptr || actual == nullptr || pattern->code() != TypeCode::Array ||
        actual->code() == TypeCode::Array) {
        return nullptr;
    }
    return static_cast<ArrayType *>(pattern)->rankZeroType();
}

} // namespace

bool bindTypeVars(Type *pattern, Type *actual, type_bindings_t &bindings) {
    if (pattern == nullptr || actual == nullptr) {
        return true;
    }
    if (const TypeVarType *var = asVar(pattern)) {
        // A handle into a program or a draft determines no type parameter: it stands for a value
        // and is not one (design principles 7.9, `Type::determinesTypeParameters`). The variable
        // stays unbound, and the call reports the type arguments it needs written out.
        if (var->binder() && actual->determinesTypeParameters() &&
            findTypeBinding(bindings, var->name()) == nullptr) {
            bindings.emplace_back(var->name(), actual);
        }
        return true;
    }
    // Nothing to bind below: whether the argument fits is the ordinary check's question.
    std::vector<std::string> bindable;
    collectBindableTypeVars(pattern, bindable);
    if (std::all_of(bindable.begin(), bindable.end(), [&](const std::string &name) {
            return findTypeBinding(bindings, name) != nullptr;
        })) {
        return true;
    }
    if (pattern->code() != actual->code()) {
        // `T[..]` includes rank 0, and a rank-zero array is that element (design principles 7.4),
        // so a value of some other type at an open-rank position binds the element type there and
        // the position then holds that type at rank zero -- the same edge
        // `ArrayType::assignableFrom` answers for the argument check, which asks `rankZeroType()`
        // for it (array.cpp). `T[]` and `T[3, ..]` state dimensions and hold no rank-zero value, so
        // `rankZeroType()` is the one place that decides which shapes are an open rank with no
        // prefix, and the two answering it here and there cannot drift apart.
        if (Type *zero = rankZeroBindTarget(pattern, actual); zero != nullptr) {
            return bindTypeVars(zero, actual, bindings);
        }
        return false;
    }
    switch (pattern->code()) {
    case TypeCode::Array:
        // An array whose element type nobody wrote (`[]` or a state that starts empty) gives no
        // element to bind: a type parameter met at its element stays for the arguments that do
        // carry one, instead of being fixed to the unknown element.
        if (isUntypedArrayType(actual)) {
            return true;
        }
        return bindTypeVars(
            static_cast<ArrayType *>(pattern)->elemType(),
            static_cast<ArrayType *>(actual)->elemType(),
            bindings);
    case TypeCode::Stream: {
        auto *want = static_cast<StreamType *>(pattern);
        auto *have = static_cast<StreamType *>(actual);
        if (!bindTypeVars(want->elemType(), have->elemType(), bindings)) {
            return false;
        }
        if (want->terminalType() == nullptr) {
            return true;
        }
        if (have->terminalType() == nullptr) {
            return false;
        }
        return bindTypeVars(want->terminalType(), have->terminalType(), bindings);
    }
    case TypeCode::Tuple: {
        auto *want = static_cast<TupleType *>(pattern);
        auto *have = static_cast<TupleType *>(actual);
        if (want->size() != have->size() || want->isCell() != have->isCell() ||
            want->tag() != have->tag()) {
            return false;
        }
        for (size_t i = 0; i < want->size(); ++i) {
            if (!bindTypeVars(want->typeAt(i), have->typeAt(i), bindings)) {
                return false;
            }
        }
        return true;
    }
    case TypeCode::Struct: {
        auto *want = static_cast<StructType *>(pattern);
        auto *have = static_cast<StructType *>(actual);
        if (want->named() && have->named()) {
            // Two instances of the same declaration: the arguments are the whole story. An
            // instance of another declaration is another type, and binds nothing.
            if (want->decl() != have->decl() || want->typeArgCount() != have->typeArgCount()) {
                return false;
            }
            for (size_t i = 0; i < want->typeArgCount(); ++i) {
                if (!bindTypeVars(want->typeArgAt(i), have->typeArgAt(i), bindings)) {
                    return false;
                }
            }
            return true;
        }
        // A generic named type met by an unnamed value: the fields are matched by name, as
        // they are when such a value enters the type (design principles 7.2).
        for (size_t i = 0; i < want->size(); ++i) {
            const auto field = have->findField(want->fieldName(i));
            if (!field.has_value()) {
                return false;
            }
            if (!bindTypeVars(want->typeAt(i), have->typeAt(*field), bindings)) {
                return false;
            }
        }
        return true;
    }
    case TypeCode::Function: {
        auto *want      = static_cast<FunctionType *>(pattern);
        auto *have      = static_cast<FunctionType *>(actual);
        const auto pair = [&](Type *w, Type *h) { return bindTypeVars(w, h, bindings); };
        if (!matchParameterList(want->withTypesSpan(), have->withTypesSpan(), bindings, pair) ||
            !matchParameterList(want->normTypesSpan(), have->normTypesSpan(), bindings, pair)) {
            return false;
        }
        if (want->hasExitType() && have->hasExitType()) {
            return bindTypeVars(want->exitType(), have->exitType(), bindings);
        }
        return true;
    }
    default:
        break;
    }
    if (OtherType *want = asTypeApplication(pattern)) {
        auto *have = static_cast<OtherType *>(actual);
        if (have->paramCount() == 0 && want->paramCount() > 0) {
            // The bare name states no argument, so it fixes no type variable, and it is not of the
            // wrong form either: whether it is accepted where the arguments are wanted is the
            // assignment rule's business (`Node` is a node whose value type the program did not
            // state, so it is taken where a node of a stated value type is and leaves that type
            // open -- docs/reference/graph.cn.md 3, design principles 7.9). A parameter whose
            // variables no argument fixes is then refused by name, with the type arguments to
            // write.
            return true;
        }
        if (have->paramCount() != want->paramCount()) {
            // The same type code was checked above; an argument list of another length is the
            // prototype of the name (`Map` written without arguments).
            return false;
        }
        for (size_t i = 0; i < want->paramCount(); ++i) {
            if (!bindTypeVars(want->params()[i], have->params()[i], bindings)) {
                return false;
            }
        }
    }
    return true;
}

void collectTypeVars(Type *type, std::vector<std::string> &names) {
    if (type == nullptr) {
        return;
    }
    const auto among = [&](std::span<Type *const> types) {
        for (Type *member : types) {
            collectTypeVars(member, names);
        }
    };
    switch (type->code()) {
    case TypeCode::TypeVar: {
        const std::string &name = asVar(type)->name();
        if (std::find(names.begin(), names.end(), name) == names.end()) {
            names.push_back(name);
        }
        return;
    }
    case TypeCode::Array:
        collectTypeVars(static_cast<ArrayType *>(type)->elemType(), names);
        return;
    case TypeCode::Stream: {
        auto *stream = static_cast<StreamType *>(type);
        collectTypeVars(stream->elemType(), names);
        if (stream->terminalType() != nullptr) {
            collectTypeVars(stream->terminalType(), names);
        }
        return;
    }
    case TypeCode::Tuple:
        among(static_cast<TupleType *>(type)->types());
        return;
    case TypeCode::Struct: {
        auto *record = static_cast<StructType *>(type);
        if (record->named()) {
            among(record->typeArgs());
        } else {
            among(record->types());
        }
        return;
    }
    case TypeCode::Function: {
        auto *func = static_cast<FunctionType *>(type);
        among(func->withTypesSpan());
        among(func->normTypesSpan());
        if (func->hasExitType()) {
            collectTypeVars(func->exitType(), names);
        }
        return;
    }
    default:
        break;
    }
    if (type->code() == MatchTypeType::typeCode()) {
        // A `match type` is a type function written out: what it varies with is its subject, and a
        // case's patterns bind the names they write (the element and the dimensions of an array
        // pattern, the members and the rest of a pack pattern). Those names stand for what the
        // case reached, so they are not variables of the type the `match type` is part of, and
        // only a case's result names what the case does not bind.
        const auto *match = static_cast<MatchTypeType *>(type);
        collectTypeVars(match->subject(), names);
        for (size_t arm = 0; arm < match->armCount(); ++arm) {
            std::vector<std::string> bound;
            match->armBoundNames(arm, bound);
            std::vector<std::string> fromResult;
            collectTypeVars(match->armResult(arm), fromResult);
            for (const std::string &name : fromResult) {
                if (std::find(bound.begin(), bound.end(), name) != bound.end()) {
                    continue;
                }
                if (std::find(names.begin(), names.end(), name) == names.end()) {
                    names.push_back(name);
                }
            }
        }
        return;
    }
    if (OtherType *applied = asTypeApplication(type)) {
        among(applied->paramsSpan());
    }
}

namespace {
bool unifyTypeVarsImpl(
    Type *pattern, Type *actual, type_bindings_t &bindings, bool actualIsPosition) {
    if (pattern == nullptr || actual == nullptr) {
        return true;
    }
    if (const TypeVarType *var = asVar(pattern)) {
        Type *bound = findTypeBinding(bindings, var->name());
        if (actualIsPosition) {
            // The type a call stands in is a requirement, not a value: it fills a variable no
            // argument solved and leaves a solution the arguments gave as it stands. An open
            // position takes the value the arguments gave (and so keeps the clause the instance
            // may promise); a position that writes a clause is held to the result by the check at
            // that position. Weakening the solution here would make an expected open function type
            // erase the clause a pass instance inferred from its argument.
            if (bound == nullptr && !containsTypeVar(actual)) {
                bindings.emplace_back(var->name(), actual);
            }
            return true;
        }
        if (bound == nullptr && !containsTypeVar(actual)) {
            bindings.emplace_back(var->name(), actual);
            return true;
        }
        // The variable is solved already, and this occurrence constrains it too. What satisfies
        // every occurrence is the weakest type they gave: a type that writes no resource clause is
        // a value of the one that writes them (sameTypeWithUnwrittenResources), never the other
        // way round, so this occurrence becomes the solution where the other wrote a clause and
        // this one writes none. A clause written in one argument is then not a requirement the
        // others have to keep, and the call's result promises no more than the arguments stated.
        // Two occurrences that are one type in every part but their resources: the variable would
        // have to be two types at once, and which of the two it is taken for is not a question the
        // place they meet may answer -- that would let a use decide what the callee reaches. The
        // compiler in hand records the pair and judges it once the bodies are measured
        // (resource_conflict.h); a build without one keeps the reading below.
        if (bound != nullptr && !bound->equals(actual) &&
            typeEqualsIgnoringResources(bound, actual)) {
            if (ResourceConflictSink &sink = resourceConflictSink(); sink) {
                sink(*bound, *actual);
            }
        }
        // A variable several arguments give takes the join of what they give (the relation of the
        // mixed join): the element `void` of an empty literal constrains nothing, and of two types
        // one enters the other, the one it enters is the solution (a named struct over the unnamed
        // one with its fields; the wider element type of two arrays).
        if (bound != nullptr && actual->code() != TypeCode::Void && !containsTypeVar(actual)) {
            Type *joined = nullptr;
            if (bound->code() == TypeCode::Void) {
                joined = actual;
            } else if (
                !bound->equals(actual) && !bound->assignableFrom(actual) &&
                actual->assignableFrom(bound)) {
                joined = actual;
            }
            if (joined != nullptr) {
                for (auto &[name, type] : bindings) {
                    if (name == var->name()) {
                        type = joined;
                        break;
                    }
                }
                return true;
            }
        }
        if (bound != nullptr && !sameTypeWithUnwrittenResources(bound, actual) &&
            sameTypeWithUnwrittenResources(actual, bound)) {
            for (auto &[name, type] : bindings) {
                if (name == var->name()) {
                    type = actual;
                    break;
                }
            }
        }
        return true;
    }
    // Nothing left to learn below, or nothing known on the other side. A solved variable is still
    // something to learn below when its solution writes a resource clause: this occurrence may
    // leave that clause open (the case above), so the walk continues into a pattern whose
    // variables are all solved.
    if (actual->code() == TypeCode::TypeVar) {
        return true;
    }
    std::vector<std::string> names;
    collectTypeVars(pattern, names);
    if (std::all_of(
            names.begin(),
            names.end(),
            [&](const std::string &name) { return findTypeBinding(bindings, name) != nullptr; }) &&
        !anySolutionWritesResourceClause(names, bindings)) {
        return true;
    }
    // A value that is not of the form of a `T?` / `T!` parameter enters it: its type is the
    // payload's. `null` says nothing about the payload.
    if (TupleType *tagged = asTagged(pattern)) {
        TupleType *have = asTagged(actual);
        if (have == nullptr || have->tag() != tagged->tag()) {
            if (tagged->isNullable() && actual->code() == TypeCode::Void) {
                return true;
            }
            return unifyTypeVarsImpl(tagged->payloadType(), actual, bindings, actualIsPosition);
        }
    }
    if (pattern->code() != actual->code()) {
        // The same edge `bindTypeVars` takes above: `T[..]` includes rank 0 and a rank-zero array
        // is that element (design principles 7.4).
        if (Type *zero = rankZeroBindTarget(pattern, actual); zero != nullptr) {
            return unifyTypeVarsImpl(zero, actual, bindings, actualIsPosition);
        }
        return false;
    }
    switch (pattern->code()) {
    case TypeCode::Array:
        // The same rule as bindTypeVars: an array with no element written contributes no element
        // to unify, so the type parameter is left to the other arguments.
        if (isUntypedArrayType(actual)) {
            return true;
        }
        return unifyTypeVarsImpl(
            static_cast<ArrayType *>(pattern)->elemType(),
            static_cast<ArrayType *>(actual)->elemType(),
            bindings,
            actualIsPosition);
    case TypeCode::Stream: {
        auto *want = static_cast<StreamType *>(pattern);
        auto *have = static_cast<StreamType *>(actual);
        if (!unifyTypeVarsImpl(want->elemType(), have->elemType(), bindings, actualIsPosition)) {
            return false;
        }
        if (want->terminalType() == nullptr) {
            return true;
        }
        if (have->terminalType() == nullptr) {
            return false;
        }
        return unifyTypeVarsImpl(
            want->terminalType(),
            have->terminalType(),
            bindings,
            actualIsPosition);
    }
    case TypeCode::Tuple: {
        auto *want = static_cast<TupleType *>(pattern);
        auto *have = static_cast<TupleType *>(actual);
        if (want->size() != have->size() || want->isCell() != have->isCell() ||
            want->tag() != have->tag()) {
            return false;
        }
        bool ok = true;
        for (size_t i = 0; i < want->size(); ++i) {
            ok = unifyTypeVarsImpl(want->typeAt(i), have->typeAt(i), bindings, actualIsPosition) &&
                 ok;
        }
        return ok;
    }
    case TypeCode::Struct: {
        auto *want = static_cast<StructType *>(pattern);
        auto *have = static_cast<StructType *>(actual);
        bool ok    = true;
        if (want->named() && have->named()) {
            if (want->decl() != have->decl() || want->typeArgCount() != have->typeArgCount()) {
                return false;
            }
            for (size_t i = 0; i < want->typeArgCount(); ++i) {
                ok = unifyTypeVarsImpl(
                         want->typeArgAt(i),
                         have->typeArgAt(i),
                         bindings,
                         actualIsPosition) &&
                     ok;
            }
            return ok;
        }
        for (size_t i = 0; i < want->size(); ++i) {
            const auto field = have->findField(want->fieldName(i));
            if (!field.has_value()) {
                return false;
            }
            ok = unifyTypeVarsImpl(
                     want->typeAt(i),
                     have->typeAt(*field),
                     bindings,
                     actualIsPosition) &&
                 ok;
        }
        return ok;
    }
    case TypeCode::Function: {
        auto *want      = static_cast<FunctionType *>(pattern);
        auto *have      = static_cast<FunctionType *>(actual);
        const auto pair = [&](Type *w, Type *h) {
            return unifyTypeVarsImpl(w, h, bindings, actualIsPosition);
        };
        if (!matchParameterList(want->withTypesSpan(), have->withTypesSpan(), bindings, pair)) {
            return false;
        }
        bool ok = matchParameterList(want->normTypesSpan(), have->normTypesSpan(), bindings, pair);
        if (want->hasExitType() && have->hasExitType()) {
            ok =
                unifyTypeVarsImpl(want->exitType(), have->exitType(), bindings, actualIsPosition) &&
                ok;
        }
        return ok;
    }
    default:
        break;
    }
    if (OtherType *want = asTypeApplication(pattern)) {
        auto *have = static_cast<OtherType *>(actual);
        if (have->paramCount() != want->paramCount()) {
            return false;
        }
        bool ok = true;
        for (size_t i = 0; i < want->paramCount(); ++i) {
            ok = unifyTypeVarsImpl(
                     want->params()[i],
                     have->params()[i],
                     bindings,
                     actualIsPosition) &&
                 ok;
        }
        return ok;
    }
    return true;
}
} // namespace

bool unifyTypeVars(Type *pattern, Type *actual, type_bindings_t &bindings) {
    return unifyTypeVarsImpl(pattern, actual, bindings, false);
}

bool unifyTypeVarsWithPosition(Type *pattern, Type *actual, type_bindings_t &bindings) {
    return unifyTypeVarsImpl(pattern, actual, bindings, true);
}

void collectBindableTypeVars(Type *pattern, std::vector<std::string> &names) {
    if (pattern == nullptr) {
        return;
    }
    switch (pattern->code()) {
    case TypeCode::TypeVar: {
        const TypeVarType *var = asVar(pattern);
        if (var->binder() && std::find(names.begin(), names.end(), var->name()) == names.end()) {
            names.push_back(var->name());
        }
        return;
    }
    case TypeCode::Array:
        collectBindableTypeVars(static_cast<ArrayType *>(pattern)->elemType(), names);
        return;
    case TypeCode::Stream: {
        auto *stream = static_cast<StreamType *>(pattern);
        collectBindableTypeVars(stream->elemType(), names);
        if (stream->terminalType() != nullptr) {
            collectBindableTypeVars(stream->terminalType(), names);
        }
        return;
    }
    case TypeCode::Tuple:
        for (Type *elem : static_cast<TupleType *>(pattern)->types()) {
            collectBindableTypeVars(elem, names);
        }
        return;
    case TypeCode::Struct: {
        auto *record = static_cast<StructType *>(pattern);
        if (record->named()) {
            for (Type *arg : record->typeArgs()) {
                collectBindableTypeVars(arg, names);
            }
        } else {
            for (Type *field : record->types()) {
                collectBindableTypeVars(field, names);
            }
        }
        return;
    }
    case TypeCode::Function: {
        auto *func = static_cast<FunctionType *>(pattern);
        for (Type *param : func->withTypesSpan()) {
            collectBindableTypeVars(param, names);
        }
        for (Type *param : func->normTypesSpan()) {
            collectBindableTypeVars(param, names);
        }
        if (func->hasExitType()) {
            collectBindableTypeVars(func->exitType(), names);
        }
        return;
    }
    default:
        break;
    }
    if (OtherType *applied = asTypeApplication(pattern)) {
        for (Type *param : applied->paramsSpan()) {
            collectBindableTypeVars(param, names);
        }
    }
}

std::string typeBindingsToString(const type_bindings_t &bindings) {
    std::string result;
    for (const auto &[name, type] : bindings) {
        result += (result.empty() ? "" : ", ") + name + " = " + (type ? type->toString() : "?");
    }
    return result;
}

Type *substituteTypeValues(
    Type *type, const std::map<std::string, TypeValue> &values, bool compute,
    std::vector<std::pair<std::string, TypeValue>> *used, camel::core::context::Context *context) {
    if (type == nullptr || values.empty()) {
        return type;
    }
    // A deferred application (`$type_function`) is where a declaration's result type waits for the
    // value a call binds: the name becomes the value, and the application is computed as soon as
    // every value it waits for is known. A name `values` does not bind stays -- another call binds
    // it -- and the application stays as the type it is (`TypeCallType::evaluateWithValues`). A
    // caller that only names the type (`compute` false) keeps the application and its values.
    if (type->code() == TypeCallType::typeCode()) {
        auto *call                            = static_cast<TypeCallType *>(type);
        const std::span<const TypeValue> held = call->valuesSpan();
        if (held.empty()) {
            return type;
        }
        std::vector<TypeValue> resolved;
        resolved.reserve(held.size());
        bool changed  = false;
        bool complete = true;
        for (const TypeValue &value : held) {
            if (value.isParam()) {
                const auto found = values.find(value.parameter);
                if (found == values.end()) {
                    resolved.push_back(value);
                    complete = false;
                } else {
                    resolved.push_back(found->second);
                    changed = true;
                    if (used != nullptr) {
                        used->emplace_back(value.parameter, found->second);
                    }
                }
                continue;
            }
            resolved.push_back(value);
        }
        if (!changed) {
            return type;
        }
        if (complete && compute) {
            if (Type *computed = call->evaluateWithValues(resolved, context)) {
                return computed;
            }
        }
        return TypeCallType::create(call->name(), call->paramsSpan(), resolved);
    }
    switch (type->code()) {
    case TypeCode::Array: {
        auto *array = static_cast<ArrayType *>(type);
        Type *elem  = substituteTypeValues(array->elemType(), values, compute, used, context);
        return elem == array->elemType() ? type : array->withElementType(elem);
    }
    case TypeCode::Stream: {
        auto *stream   = static_cast<StreamType *>(type);
        Type *elem     = substituteTypeValues(stream->elemType(), values, compute, used, context);
        Type *terminal =
            stream->terminalType() != nullptr
                ? substituteTypeValues(stream->terminalType(), values, compute, used, context)
                : nullptr;
        return elem == stream->elemType() && terminal == stream->terminalType()
                   ? type
                   : StreamType::create(elem, stream->resources(), terminal);
    }
    case TypeCode::Function: {
        // A value the signature waits for can stand in a parameter or the result of another
        // function type (`((m: Match<rules>) => int)?`): a call that binds it gives the whole
        // signature its concrete type, and every interior function type follows.
        auto *function       = static_cast<FunctionType *>(type);
        FunctionType *result = function;
        for (size_t i = 0; i < function->withTypesCount(); ++i) {
            Type *held = function->withTypeAt(i);
            Type *next = substituteTypeValues(held, values, compute, used, context);
            if (next != held) {
                result = result->withWithTypeAt(i, next);
            }
        }
        for (size_t i = 0; i < function->normTypesCount(); ++i) {
            Type *held = function->normTypeAt(i);
            Type *next = substituteTypeValues(held, values, compute, used, context);
            if (next != held) {
                result = result->withNormTypeAt(i, next);
            }
        }
        if (function->hasExitType()) {
            Type *held = function->exitType();
            Type *next = substituteTypeValues(held, values, compute, used, context);
            if (next != held) {
                result = result->withExitType(next);
            }
        }
        return result;
    }
    case TypeCode::Tuple: {
        auto *tuple  = static_cast<TupleType *>(type);
        bool changed = false;
        std::vector<Type *> types;
        types.reserve(tuple->size());
        for (Type *elem : tuple->types()) {
            types.push_back(substituteTypeValues(elem, values, compute, used, context));
            changed |= types.back() != elem;
        }
        if (!changed) {
            return type;
        }
        if (tuple->isNullable()) {
            return TupleType::nullable(types.front());
        }
        if (tuple->isFallible()) {
            return TupleType::fallible(types.front());
        }
        return tuple->isCell() ? TupleType::cell(types.front()) : TupleType::create(types);
    }
    default:
        break;
    }
    if (OtherType *applied = asTypeApplication(type)) {
        bool changed = false;
        std::vector<Type *> params;
        params.reserve(applied->paramsSpan().size());
        for (Type *param : applied->paramsSpan()) {
            params.push_back(substituteTypeValues(param, values, compute, used, context));
            changed |= params.back() != param;
        }
        return changed ? applied->cloneWithParams(params) : type;
    }
    return type;
}

} // namespace camel::core::type
