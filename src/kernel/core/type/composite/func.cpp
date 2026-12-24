// Copyright (c) the OpenCML Organization
// SPDX-License-Identifier: MIT

#include "camel/core/type/composite/func.h"
#include "camel/core/mm.h"
#include "camel/core/type/composite/stream.h"
#include "camel/core/type/composite/tuple.h"
#include "camel/core/type/intern.h"
#include "camel/core/type/storage.h"
#include "camel/core/type/text.h"
#include "camel/utils/assert.h"
#include "camel/utils/log.h"

#include <algorithm>
#include <limits>
#include <new>
#include <type_traits>
#include <stdexcept>

using namespace std;
using namespace camel::core::type;
using camel::core::internSymbol;
using camel::core::symbolText;
namespace sem = camel::core::sem;

static_assert(
    sizeof(FunctionType) % alignof(Type *) == 0,
    "The parameter arrays follow the fixed part of a FunctionType and must start aligned.");
static_assert(
    sizeof(OpenFunctionType) == sizeof(FunctionType),
    "An open signature has the layout of every other signature.");

// ---- FunctionTypeFactory ----

namespace {

/// The parts a factory collected, its names interned as symbols.
template <typename Parts>
Parts partsOf(
    const std::vector<param_t> &withTypes, const std::vector<param_t> &normTypes, Type *exitType,
    bool hasNames, const std::vector<std::string> &argNames, bool hasRest,
    const std::vector<uint16_t> &constasIndices,
    const std::vector<uint16_t> &withCompileTimeIndices, const sem::ResourceSignature &resources) {
    Parts parts;
    parts.resources = resources;
    parts.params.reserve(withTypes.size() + normTypes.size());
    parts.params.insert(parts.params.end(), withTypes.begin(), withTypes.end());
    parts.params.insert(parts.params.end(), normTypes.begin(), normTypes.end());
    parts.withCount    = withTypes.size();
    parts.exitType     = exitType;
    parts.hasNames     = hasNames;
    parts.hasRest      = hasRest;
    parts.constasIndices = constasIndices;
    parts.withCompileTimeIndices = withCompileTimeIndices;
    if (hasNames) {
        GUARD(argNames.size() == parts.params.size(), "One name per parameter.");
        parts.names.reserve(argNames.size());
        for (const auto &name : argNames) {
            parts.names.push_back(internSymbol(name));
        }
    }
    return parts;
}

} // namespace

// The factory reaches FunctionType's protected Parts through friendship; the helper above is
// instantiated with it here.
FunctionType *FunctionTypeFactory::build() {
    auto parts        = (partsOf<FunctionType::Parts>(
        withTypes_,
        normTypes_,
        exitType_,
        hasNames_,
        argNames_,
        hasRest_,
        constasIndices_,
        withCompileTimeIndices_,
        resources_));
    parts.hasWithRest = hasWithRest_;
    return FunctionType::intern(parts);
}

OpenFunctionType *FunctionTypeFactory::buildOpen() {
    auto parts        = (partsOf<FunctionType::Parts>(
        withTypes_,
        normTypes_,
        exitType_,
        hasNames_,
        argNames_,
        hasRest_,
        constasIndices_,
        withCompileTimeIndices_,
        resources_));
    parts.hasWithRest = hasWithRest_;
    // An open signature stays out of the table (intern.h, "What is not"), but the types it names
    // are the ones a graph reads through it -- `->funcType()->exitType()`, the result of a rule
    // whose right side is a function value -- so they are interned here, on the same rule as the
    // closed signature: a component is never left at the 0 that stands for "no type".
    return FunctionType::allocate<OpenFunctionType>(FunctionType::frozenParts(parts));
}

// ---- Construction ----

size_t FunctionType::trailingBytes(size_t params, bool hasNames) {
    return params *
           (sizeof(Type *) + sizeof(TypeCode) + (hasNames ? sizeof(SymId) : 0) + sizeof(uint8_t));
}

FunctionType::FunctionType(const Parts &parts, bool open)
    : CompositeType(TypeCode::Function), exitType_(parts.exitType),
      withCount_(static_cast<uint16_t>(parts.withCount)),
      normCount_(static_cast<uint16_t>(parts.params.size() - parts.withCount)),
      hasNames_(parts.hasNames), hasRest_(parts.hasRest), hasWithRest_(parts.hasWithRest),
      constasIndices_(parts.constasIndices), withCompileTimeIndices_(parts.withCompileTimeIndices),
      open_(open), resources_(parts.resources), nominalTypeFunction_(parts.nominalName),
      nominalTypeArguments_(parts.nominalArgs), nominalValueArguments_(parts.nominalValues) {
    for (size_t i = 0; i < parts.params.size(); ++i) {
        const auto &[type, isVar] = parts.params[i];
        types()[i]                = type;
        codes()[i]                = type->code();
        varMarks()[i]             = isVar ? 1 : 0;
        if (hasNames_) {
            names()[i] = parts.names[i];
        }
    }
}

template <typename T> T *FunctionType::allocate(const Parts &parts) {
    GUARD(
        parts.withCount <= std::numeric_limits<uint16_t>::max() &&
            parts.params.size() - parts.withCount <= std::numeric_limits<uint16_t>::max(),
        "Too many parameters for one function type.");
    const size_t bytes = sizeof(FunctionType) + trailingBytes(parts.params.size(), parts.hasNames);
    EXEC_WHEN_DEBUG(CAMEL_LOG_DEBUG_S(
        "FunctionType",
        "Allocating {}FunctionType: params={}, totalSize: {} bytes",
        std::is_same_v<T, OpenFunctionType> ? "open " : "",
        parts.params.size(),
        bytes));
    void *mem = allocTypeStorage<FunctionType>(TypeStorageKind::Function, bytes);
    return new (mem) T(parts);
}

// FunctionType itself is constructed through this specialization only, by intern().
template <> FunctionType *FunctionType::allocate<FunctionType>(const Parts &parts) {
    const size_t bytes = sizeof(FunctionType) + trailingBytes(parts.params.size(), parts.hasNames);
    void *mem          = allocTypeStorage<FunctionType>(TypeStorageKind::Function, bytes);
    return new (mem) FunctionType(parts, false);
}

Type *FunctionType::internComponent(Type *type) {
    if (type == nullptr || type->isInterned()) {
        return type;
    }
    if (type->code() == TypeCode::Function) {
        auto *signature = static_cast<FunctionType *>(type);
        // An open signature whose body has not decided its result is the builder's working object,
        // not a type yet (intern.h, "What is not"): the table never holds one, and freezing it here
        // would put a snapshot of a signature still being built into the enclosing type. It is left
        // as it is, keeps id 0, and the assertion in `typeIdOf` is what reports a graph that
        // recorded it.
        if (signature->isOpen() && !signature->hasExitType()) {
            return type;
        }
        // The interned form of a signature is the closed one of its own parts (this is what
        // `Type::closed` answers for an open signature, done here for a signature that is already
        // closed and was simply built beside the table).
        return intern(signature->parts());
    }
    // Nothing else the table does not hold can be interned from here: a type is registered by its
    // own constructor, and an object built beside the table has a twin there only if some
    // constructor made one. It stays as it is, with id 0.
    return type;
}

FunctionType::Parts FunctionType::frozenParts(const Parts &parts) {
    Parts frozen    = parts;
    frozen.exitType = internComponent(parts.exitType);
    for (auto &[type, isVar] : frozen.params) {
        type = internComponent(type);
    }
    return frozen;
}

FunctionType *FunctionType::intern(const Parts &unfrozen) {
    // The components first. The key below holds each of them by TypeId (intern.h: typeKeyWord), so
    // a component the table does not hold is a word the table cannot compare: `kNoTypeId` is 0, and
    // every `TypeId` key that reads it reads one and the same type. The result type of a rule whose
    // right side is a function value is exactly such a component -- the closure's signature, which
    // the builder made open and never registered -- so a signature whose parts are not frozen first
    // records a result of 0.
    Parts parts = frozenParts(unfrozen);
    // A type function application's arguments are its canonical structure: parameter names and
    // nested applications do not change which application this is.
    for (Type *&argument : parts.nominalArgs) {
        argument = TypeTable::instance().canonical(internComponent(argument));
    }
    // The key is everything a signature consists of (see intern.h; the component types by id):
    // the counts, the result type, each parameter with its `var` mark, the
    // names, and the type function application. Parameter names and the application are in the
    // key because a type prints the names and the application keeps its identity, but `equals`
    // ignores both (text.cpp: sameType), so the signature with both erased is this type's canonical
    // form: `(a: int) => int` and `(int) => int` are one type, and so are an application and the
    // plain structure it expands to.
    std::vector<uintptr_t> key;
    key.reserve(8 + parts.nominalArgs.size() + parts.params.size() * (parts.hasNames ? 3 : 2));
    key.push_back(parts.withCount);
    key.push_back(parts.params.size());
    key.push_back(typeKeyWord(parts.exitType));
    key.push_back(parts.hasNames ? 1 : 0);
    key.push_back(parts.hasRest ? 1 : 0);
    key.push_back(parts.hasWithRest ? 1 : 0);
    key.push_back(parts.constasIndices.size());
    key.insert(key.end(), parts.constasIndices.begin(), parts.constasIndices.end());
    // A `with` parameter whose argument is part of what the declaration means is part of what the
    // signature is: two signatures that differ there are not the same signature.
    key.push_back(parts.withCompileTimeIndices.size());
    key.insert(key.end(), parts.withCompileTimeIndices.begin(), parts.withCompileTimeIndices.end());
    // The promised resources are part of what a signature says: two types that differ only there
    // are not the same type (design effects plan 2.2). Where the result comes from and whether it
    // allocates are facts of the graph, not of the type, so they have no place in this key.
    key.push_back(static_cast<uintptr_t>(parts.resources.mode));
    key.push_back(parts.resources.params.size());
    for (const auto &use : parts.resources.params) {
        key.push_back(use.index);
        key.push_back(static_cast<uintptr_t>(use.kind));
        key.push_back(static_cast<uintptr_t>(use.cls));
        key.push_back(static_cast<uintptr_t>(use.mode));
        key.push_back(internSymbol(use.name));
    }
    key.push_back(parts.resources.captures.size());
    for (uint8_t capture : parts.resources.captures) {
        key.push_back(capture);
    }
    key.push_back(parts.resources.ambient.size());
    for (const auto &use : parts.resources.ambient) {
        key.push_back(internSymbol(use.name));
        key.push_back(static_cast<uintptr_t>(use.mode));
        // The words a declaration gave the resource decide how its accesses commute; two uses
        // that differ there are not one signature.
        key.push_back(internSymbol(sem::toString(use.modifiers)));
    }
    key.push_back(parts.resources.anyOf.size());
    for (sem::ResourceClass cls : parts.resources.anyOf) {
        key.push_back(static_cast<uintptr_t>(cls));
    }
    key.push_back(parts.resources.external ? 1 : 0);
    key.push_back(parts.resources.spelling ? 1 : 0);
    // `uses only [...]` is part of the signature's identity: its selectors decide what an
    // instantiation may touch, and two types that differ only in the list are two types. The
    // canonical selector text carries every field of a selector, `var` included.
    key.push_back(parts.resources.onlySet ? 1 : 0);
    key.push_back(parts.resources.onlySelectors.size());
    for (const auto &selector : parts.resources.onlySelectors) {
        key.push_back(internSymbol(selector.toString()));
    }
    // The type function application is part of what the signature is, in the key only. A plain
    // signature records the zero name and the empty argument list, so the canonical key below can
    // share the same head.
    const size_t baseHead = key.size();
    key.push_back(parts.nominalName.empty() ? 0 : internSymbol(parts.nominalName));
    key.push_back(parts.nominalArgs.size());
    for (Type *argument : parts.nominalArgs) {
        key.push_back(typeKeyWord(argument));
    }
    // A constant argument is part of what the application is: `Jvp<F, 0>` and `Jvp<F, 1>`
    // apply the same type function to different compile-time values and are two types. An
    // application with no values writes nothing here, so a type-only application's key is the
    // one it had before constant arguments existed.
    if (!parts.nominalValues.empty()) {
        key.push_back(parts.nominalValues.size());
        for (const TypeValue &value : parts.nominalValues) {
            key.push_back(static_cast<uintptr_t>(value.kind));
            switch (value.kind) {
            case TypeValue::Kind::Int:
                key.push_back(static_cast<uintptr_t>(value.number));
                break;
            case TypeValue::Kind::Bool:
                key.push_back(value.truth ? 1 : 0);
                break;
            case TypeValue::Kind::Param:
                key.push_back(
                    reinterpret_cast<uintptr_t>(TypeTable::instance().internText(value.parameter)));
                break;
            case TypeValue::Kind::Static:
                key.push_back(
                    reinterpret_cast<uintptr_t>(
                        TypeTable::instance().internText(value.staticKind)));
                key.push_back(
                    reinterpret_cast<uintptr_t>(TypeTable::instance().internText(value.staticKey)));
                key.push_back(
                    reinterpret_cast<uintptr_t>(
                        TypeTable::instance().internText(value.staticText)));
                break;
            }
        }
    }
    // The head ends here; the parameters and the names follow.
    const size_t head = key.size();
    for (const auto &[type, isVar] : parts.params) {
        key.push_back(typeKeyWord(type));
        key.push_back(isVar ? 1 : 0);
    }
    if (parts.hasNames) {
        key.insert(key.end(), parts.names.begin(), parts.names.end());
    }
    TypeTable::Canonical canonical;
    std::vector<uintptr_t> plainKey;
    Parts plainParts;
    if (parts.hasNames || !parts.nominalName.empty()) {
        plainParts          = parts;
        plainParts.hasNames = false;
        plainParts.names.clear();
        plainParts.nominalName.clear();
        plainParts.nominalArgs.clear();
        plainParts.nominalValues.clear();
        plainParts.exitType = TypeTable::instance().canonical(parts.exitType);
        for (auto &[type, isVar] : plainParts.params) {
            type = TypeTable::instance().canonical(type);
        }
        plainKey.assign(key.begin(), key.begin() + baseHead);
        plainKey.push_back(0); // nominal name
        plainKey.push_back(0); // nominal arguments
        plainKey[3] = 0;       // hasNames
        plainKey[2] = typeKeyWord(plainParts.exitType);
        for (const auto &[type, isVar] : plainParts.params) {
            plainKey.push_back(typeKeyWord(type));
            plainKey.push_back(isVar ? 1 : 0);
        }
        canonical = TypeTable::Canonical{
            plainKey, [&]() -> Type * { return allocate<FunctionType>(plainParts); }};
    }
    Type *type = TypeTable::instance().intern(
        TypeTable::Shape::Function, key,
        [&]() -> Type * { return allocate<FunctionType>(parts); }, canonical);
    return static_cast<FunctionType *>(type);
}

FunctionType::Parts FunctionType::parts() const {
    Parts parts;
    parts.withCount = withCount_;
    parts.exitType  = exitType_;
    parts.hasNames  = hasNames_;
    parts.hasRest   = hasRest_;
    parts.hasWithRest = hasWithRest_;
    parts.constasIndices = constasIndices_;
    parts.withCompileTimeIndices = withCompileTimeIndices_;
    parts.resources = resources_;
    parts.nominalName            = nominalTypeFunction_;
    parts.nominalArgs            = nominalTypeArguments_;
    parts.nominalValues          = nominalValueArguments_;
    parts.params.reserve(paramCount());
    for (size_t i = 0; i < paramCount(); ++i) {
        parts.params.emplace_back(types()[i], varMarks()[i] != 0);
        if (hasNames_) {
            parts.names.push_back(names()[i]);
        }
    }
    return parts;
}

FunctionType *FunctionType::create() {
    // What an empty factory builds: no parameters, names recorded (there are none to print).
    FunctionTypeFactory factory;
    return factory.build();
}

FunctionType *FunctionType::create(
    const param_init_list_t &withTypes, const param_init_list_t &normTypes, Type *returnType) {
    return create(param_vec_t(withTypes), param_vec_t(normTypes), returnType);
}

FunctionType *FunctionType::create(
    const param_vec_t &withTypes, const param_vec_t &normTypes, Type *returnType) {
    Parts parts;
    parts.params.reserve(withTypes.size() + normTypes.size());
    parts.params.insert(parts.params.end(), withTypes.begin(), withTypes.end());
    parts.params.insert(parts.params.end(), normTypes.begin(), normTypes.end());
    parts.withCount = withTypes.size();
    parts.exitType  = returnType;
    return intern(parts);
}

FunctionType *FunctionType::withWithTypeAt(size_t index, Type *type) const {
    Parts changed = parts();
    if (index >= changed.withCount) {
        return const_cast<FunctionType *>(this);
    }
    changed.params[index].first = type;
    return intern(changed);
}

FunctionType *FunctionType::withNormTypeAt(size_t index, Type *type) const {
    Parts changed          = parts();
    const size_t normCount = changed.params.size() - changed.withCount;
    if (index >= normCount) {
        return const_cast<FunctionType *>(this);
    }
    changed.params[changed.withCount + index].first = type;
    return intern(changed);
}

FunctionType *FunctionType::withExitType(Type *exitType) const {
    Parts changed    = parts();
    changed.exitType = exitType;
    return intern(changed);
}
FunctionType *FunctionType::withResources(const sem::ResourceSignature &resources) const {
    if (resources_ == resources) {
        return const_cast<FunctionType *>(this);
    }
    if (asOpen() != nullptr) {
        OpenFunctionType *copy = OpenFunctionType::copyOf(this);
        copy->setResources(resources);
        return copy;
    }
    Parts changed     = parts();
    changed.resources = resources;
    return intern(changed);
}

FunctionType *FunctionType::withNominalApplication(
    std::string_view typeFunction, std::span<Type *const> arguments) const {
    return withNominalApplication(typeFunction, arguments, std::span<const TypeValue>());
}

FunctionType *FunctionType::withNominalApplication(
    std::string_view typeFunction, std::span<Type *const> arguments,
    std::span<const TypeValue> values) const {
    GUARD(!open_, "An open signature cannot carry a type function application.");
    Parts changed       = parts();
    changed.nominalName = std::string(typeFunction);
    changed.nominalArgs.assign(arguments.begin(), arguments.end());
    changed.nominalValues.assign(values.begin(), values.end());
    return intern(changed);
}

OpenFunctionType *FunctionType::asOpen() const {
    return open_ ? static_cast<OpenFunctionType *>(const_cast<FunctionType *>(this)) : nullptr;
}

OpenFunctionType *OpenFunctionType::copyOf(const FunctionType *type) {
    return FunctionType::allocate<OpenFunctionType>(type->parts());
}

void OpenFunctionType::setExitType(Type *type) { exitType_ = internComponent(type); }

// ---- Queries ----

Type *FunctionType::exitType() const {
    // Without a result type yet (an open signature), void; hasExitType() tells the two apart.
    return exitType_ ? exitType_ : Type::Void();
}

Type *FunctionType::loweredExitType() const {
    Type *declared = exitType();
    std::vector<Type *> parts;
    if (declared->code() != TypeCode::Void) {
        parts.push_back(declared);
    }
    const size_t declaredParts = parts.size();
    for (size_t i = 0; i < withCount_; ++i) {
        if (varMarks()[i] != 0) {
            parts.push_back(types()[i]);
        }
    }
    for (size_t i = 0; i < normCount_; ++i) {
        if (varMarks()[withCount_ + i] != 0) {
            parts.push_back(types()[withCount_ + i]);
        }
    }
    if (parts.size() == declaredParts) {
        return declared;
    }
    return TupleType::create(parts);
}

size_t FunctionType::varParamCount() const {
    size_t count = 0;
    for (size_t i = 0; i < withCount_ + normCount_; ++i) {
        if (varMarks()[i] != 0) {
            ++count;
        }
    }
    return count;
}

Type *FunctionType::declaredResultOf(Type *lowered) const {
    const size_t vars = varParamCount();
    if (vars == 0 || lowered == nullptr) {
        return lowered;
    }
    Type *declared = exitType();
    if (declared->code() == TypeCode::Void) {
        return declared;
    }
    if (lowered->code() != TypeCode::Tuple) {
        return nullptr;
    }
    const auto *pack = static_cast<const TupleType *>(lowered);
    if (pack->size() != vars + 1) {
        return nullptr;
    }
    return pack->typeAt(0);
}

std::string_view FunctionType::argNameAt(size_t idx) const {
    GUARD(hasNames_, "The function type records no parameter names.");
    GUARD(idx < paramCount(), "Index out of range");
    return symbolText(names()[idx]);
}

std::vector<std::string_view> FunctionType::argNames() const {
    std::vector<std::string_view> result;
    if (hasNames_) {
        result.reserve(paramCount());
        for (size_t i = 0; i < paramCount(); ++i) {
            result.push_back(symbolText(names()[i]));
        }
    }
    return result;
}

Type *FunctionType::resolve(const type_vec_t &typeList) const {
    throw std::runtime_error("Not implemented");
    return nullptr;
}

bool FunctionType::resolved() const { return true; }

string FunctionType::toString() const { return typeToString(this); }

string FunctionType::mangle() const { return typeMangle(this); }

Type *FunctionType::clone(bool deep /* = false */) const {
    Parts copy = parts();
    if (deep) {
        for (auto &[type, isVar] : copy.params) {
            type = type->clone(true);
        }
        if (copy.exitType) {
            copy.exitType = copy.exitType->clone(true);
        }
    }
    return intern(copy);
}

Type *FunctionType::closed() const {
    // An open signature is the function's identity while it is built, not a type yet: what a
    // graph records for it is the signature as it stands, interned like any other. A graph is
    // frozen after the builder is done, so the result type is the one the body decided.
    if (!open_) {
        return const_cast<FunctionType *>(this);
    }
    return intern(parts());
}

bool FunctionType::equals(Type *other) const { return typeEquals(this, other); }

// Least common type at a branch join: two signatures of the same shape (parameters of equal
// types, as a parameter is contravariant and so joins nowhere; the same marks and resources)
// whose results have a common type are the signature with that result.
Type *FunctionType::unify(Type *other) const {
    if (other == nullptr || other->code() != TypeCode::Function) {
        return nullptr;
    }
    if (equals(other)) {
        return const_cast<FunctionType *>(this);
    }
    const auto *rhs = static_cast<const FunctionType *>(other);
    if (withCount_ != rhs->withCount_ || normCount_ != rhs->normCount_ ||
        hasRest_ != rhs->hasRest_ || hasWithRest_ != rhs->hasWithRest_ ||
        constasIndices_ != rhs->constasIndices_ ||
        withCompileTimeIndices_ != rhs->withCompileTimeIndices_ || !exitType_ || !rhs->exitType_ ||
        !(resources_ == rhs->resources_)) {
        return nullptr;
    }
    for (size_t i = 0; i < paramCount(); ++i) {
        if (varMarks()[i] != rhs->varMarks()[i] || !types()[i]->equals(rhs->types()[i])) {
            return nullptr;
        }
    }
    Type *exit = exitType_->unify(rhs->exitType_);
    return exit == nullptr ? nullptr : withExitType(exit);
}

// A function value handed to a position of a signature enters it when that signature holds the
// value's own (`assignableFrom`): the parameters line up, a `void` exit is satisfied by any exit,
// and a stream's step function is the stream's value. What is handed on is the same function, so
// nothing moves and nothing can fail -- a structural relation of the two signatures, and the
// conversion table is not consulted.
bool FunctionType::castEntersFrom(Type *sourceType) const {
    if (sourceType == nullptr)
        return false;
    if (equals(sourceType) || sourceType->code() == TypeCode::Never)
        return true;
    return assignableFrom(sourceType);
}

CastSafety FunctionType::castSafetyFrom(Type *sourceType) const {
    if (sourceType == nullptr)
        return CastSafety::Forbidden;
    return assignableFrom(sourceType) ? CastSafety::Safe : CastSafety::Forbidden;
}

bool FunctionType::assignableFrom(Type *other) const {
    if (this == other)
        return true;
    if (!other)
        return false;
    if (other->code() != TypeCode::Function)
        return false;

    const FunctionType &otherFunc = static_cast<const FunctionType &>(*other);

    // A pack (`(..A) => R`, `<..A> (...) => R`) written for one list of parameters takes a function
    // with any parameters there: it says nothing about them.
    const bool anyWith = hasWithRest_ && !otherFunc.hasWithRest_;
    const bool anyNorm = hasRest_ && !otherFunc.hasRest_;
    if ((!anyWith && (withCount_ != otherFunc.withCount_ ||
                      withCompileTimeIndices_ != otherFunc.withCompileTimeIndices_)) ||
        (!anyNorm && (normCount_ != otherFunc.normCount_ || hasRest_ != otherFunc.hasRest_ ||
                      constasIndices_ != otherFunc.constasIndices_)) ||
        (!anyWith && hasWithRest_ != otherFunc.hasWithRest_))
        return false;

    // Parameters are contravariant: this type's parameter must be acceptable where the other
    // one's is expected.
    for (size_t i = 0; i < paramCount(); i++) {
        const bool inWith = i < withCount_;
        if ((inWith && anyWith) || (!inWith && anyNorm)) {
            continue;
        }
        const size_t j = inWith ? i : otherFunc.withCount_ + (i - withCount_);
        if (varMarks()[i] != otherFunc.varMarks()[j] ||
            !otherFunc.types()[j]->assignableFrom(types()[i]))
            return false;
    }

    if (exitType_ && otherFunc.exitType_) {
        // The result is the one position that discards: a function that gives `void` takes any
        // function with the same parameters, whatever it gives (a result nobody reads).
        if (exitType_->code() != TypeCode::Void && !exitType_->assignableFrom(otherFunc.exitType_))
            return false;
    } else if (exitType_ || otherFunc.exitType_) {
        return false;
    }

    // Resources (design effects plan 2.2, design principles 3.3): a function type's clause is read
    // in the position it stands in, and the two directions are not the same question.
    //
    // A position that writes no clause is open: the type is generic over resources in any position
    // and the instantiation fixes it (design principles 3.3), so an open source enters it as the
    // variable it is. That open source is the form every value still being measured has at the call
    // that hands it on -- a named function's resources are inferred after the call site is checked
    // -- and the form a parameter of function type keeps.
    //
    // A position that writes `uses S` asks for *at least* S (release principles 3.3: `uses S` is
    // the clause form that means at least; the other forms, `uses only [...]` and `pure`, are the
    // ones that bound the value from above). So it does not compare the source's set with S: the
    // call through the value is a call the position made, and the position's own clause is written
    // into it, while the value keeps the resources its own type names. `time.cml`'s `timed` says
    // the same of its parameter -- "a value with fewer resources fits a position that writes
    // `clock`, and the call still takes its resources from the position it goes through" -- and the
    // direction that sentence forbids is the other one: a value is not what the position must fit.
    // `sem::covers` answers the upper-bound question, and is kept for `pure`.
    if (otherFunc.resources_.mode == sem::ResourceSignature::Mode::Generic) {
        return true;
    }
    // The bound is the *target's*: `pure` is a position that asks for no write at all and it
    // refuses an impure value; a position that writes `uses S` is the clause read as "at least S"
    // above and asks nothing of the value's own set. Reading the source where this reads the target
    // inverts the relation and lets a `pure` position take a writer.
    if (resources_.mode != sem::ResourceSignature::Mode::Generic && resources_.onlySet) {
        return sem::covers(resources_, otherFunc.resources_);
    }
    if (resources_.mode != sem::ResourceSignature::Mode::Generic && !resources_.pure()) {
        return true;
    }
    return sem::covers(resources_, otherFunc.resources_);
}

namespace camel::core::type {

void FunctionTypeFactory::addWithArg(
    const std::string &ident, Type *type, bool isVar, bool recordsValue) {
    if (recordsValue) {
        withCompileTimeIndices_.push_back(static_cast<uint16_t>(withTypes_.size()));
    }
    withTypes_.emplace_back(type, isVar);
    argNames_.push_back(ident);
}

Type *FunctionType::withRestType() const {
    if (!hasWithRest_ || withCount_ == 0) {
        return nullptr;
    }
    Type *slot = withTypeAt(withCount_ - 1);
    return slot == nullptr || slot->code() == TypeCode::Void ? nullptr : slot;
}

bool sameNominalApplication(const FunctionType *left, const FunctionType *right) {
    if (left == nullptr || right == nullptr) {
        return left == right;
    }
    if (left->nominalTypeFunction() != right->nominalTypeFunction()) {
        return false;
    }
    const auto &leftArgs  = left->nominalTypeArguments();
    const auto &rightArgs = right->nominalTypeArguments();
    if (leftArgs.size() != rightArgs.size()) {
        return false;
    }
    const auto &leftValues  = left->nominalValueArguments();
    const auto &rightValues = right->nominalValueArguments();
    if (leftValues.size() != rightValues.size()) {
        return false;
    }
    for (size_t i = 0; i < leftValues.size(); ++i) {
        if (!(leftValues[i] == rightValues[i])) {
            return false;
        }
    }
    if (leftArgs.empty()) {
        return true;
    }
    const TypeTable &table = TypeTable::instance();
    for (size_t i = 0; i < leftArgs.size(); ++i) {
        const TypeId leftId  = table.canonicalId(leftArgs[i]);
        const TypeId rightId = table.canonicalId(rightArgs[i]);
        if (leftId != rightId) {
            return false;
        }
        if (leftId == kNoTypeId && leftArgs[i] != rightArgs[i]) {
            return false;
        }
    }
    return true;
}

std::string functionTypeNominalKey(const FunctionType *function) {
    if (function == nullptr || !function->hasNominalApplication()) {
        return {};
    }
    std::string key = "@" + std::to_string(function->nominalTypeFunction().size()) + ":" +
                      function->nominalTypeFunction() + "(";
    for (Type *argument : function->nominalTypeArguments()) {
        const std::string mangled = argument != nullptr ? argument->mangle() : std::string();
        key += std::to_string(mangled.size()) + ":" + mangled;
    }
    // An application with compile-time arguments carries them in its identity. The encoding is
    // written only when there is at least one, so an application of types alone keeps the key it
    // had before constant arguments existed.
    const auto &values = function->nominalValueArguments();
    if (!values.empty()) {
        key += "v" + std::to_string(values.size()) + ":";
        for (const TypeValue &value : values) {
            switch (value.kind) {
            case TypeValue::Kind::Int:
                key += "i" + std::to_string(value.number) + ";";
                break;
            case TypeValue::Kind::Bool:
                key += value.truth ? "b1;" : "b0;";
                break;
            case TypeValue::Kind::Param:
                key += "p" + std::to_string(value.parameter.size()) + ":" + value.parameter + ";";
                break;
            case TypeValue::Kind::Static:
                key += "s" + std::to_string(value.staticKind.size()) + ":" + value.staticKind +
                       ":" + std::to_string(value.staticKey.size()) + ":" + value.staticKey + ":" +
                       std::to_string(value.staticText.size()) + ":" + value.staticText + ";";
                break;
            }
        }
    }
    return key + ")";
}

const FunctionType *asFunctionType(const Type *type) {
    if (type == nullptr || type->code() != TypeCode::Function) {
        return nullptr;
    }
    return static_cast<const FunctionType *>(type);
}

FunctionType *asFunctionType(Type *type) {
    return const_cast<FunctionType *>(asFunctionType(static_cast<const Type *>(type)));
}

bool isOpenFunctionValueType(const Type *type) {
    const FunctionType *function = asFunctionType(type);
    return function != nullptr &&
           function->resources().mode == sem::ResourceSignature::Mode::Generic;
}

bool functionTypeHasOpenFunctionSlot(const FunctionType *function) {
    if (function == nullptr) {
        return false;
    }
    for (size_t i = 0; i < function->withTypesCount(); ++i) {
        if (isOpenFunctionValueType(function->withTypeAt(i))) {
            return true;
        }
    }
    for (size_t i = 0; i < function->normTypesCount(); ++i) {
        if (isOpenFunctionValueType(function->normTypeAt(i))) {
            return true;
        }
    }
    return false;
}

FunctionType *fillOpenFunctionParameters(FunctionType *pattern, const FunctionType *expected) {
    if (pattern == nullptr || expected == nullptr ||
        pattern->withTypesCount() != expected->withTypesCount() ||
        pattern->normTypesCount() != expected->normTypesCount()) {
        return pattern;
    }
    FunctionType *filled = pattern;
    for (size_t i = 0; i < pattern->withTypesCount(); ++i) {
        if (i >= filled->argNamesCount() || filled->argNameAt(i).empty() ||
            !isOpenFunctionValueType(filled->withTypeAt(i))) {
            continue;
        }
        const FunctionType *expectedFn = asFunctionType(expected->withTypeAt(i));
        if (expectedFn == nullptr ||
            expectedFn->resources().mode != sem::ResourceSignature::Mode::Concrete) {
            continue;
        }
        FunctionType *slot = asFunctionType(filled->withTypeAt(i));
        filled = filled->withWithTypeAt(i, slot->withResources(expectedFn->resources()));
    }
    for (size_t i = 0; i < pattern->normTypesCount(); ++i) {
        const size_t nameIndex = filled->withTypesCount() + i;
        if (nameIndex >= filled->argNamesCount() || filled->argNameAt(nameIndex).empty() ||
            !isOpenFunctionValueType(filled->normTypeAt(i))) {
            continue;
        }
        const FunctionType *expectedFn = asFunctionType(expected->normTypeAt(i));
        if (expectedFn == nullptr ||
            expectedFn->resources().mode != sem::ResourceSignature::Mode::Concrete) {
            continue;
        }
        FunctionType *slot = asFunctionType(filled->normTypeAt(i));
        filled = filled->withNormTypeAt(i, slot->withResources(expectedFn->resources()));
    }
    return filled;
}

} // namespace camel::core::type
