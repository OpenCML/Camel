// Copyright (c) the OpenCML Organization
// SPDX-License-Identifier: MIT

/*
 * Modules and imports: the conflicts an import introduces and the declarations a module
 * exports.
 */

#include <algorithm>

#include "builder.h"
#include "builder_helpers.h"
#include "builder_support.h"
#include "camel/core/context/context.h"
#include "camel/core/source/manager.h"
#include "camel/core/type/text.h"
#include "camel/core/type/typecall.h"

#include "camel/compile/gct/function_condition.h"
#include "camel/compile/gir/static_function.h"
#include "camel/core/data/primary.h"
#include "camel/core/numeric_convert.h"
#include "camel/core/operator_names.h"
#include "camel/core/rtdata/string.h"
#include "camel/execute/entry_args.h"
#include "camel/runtime/control.h"
#include "camel/runtime/graph.h"
#include "camel/runtime/graph_flags.h"
#include "camel/utils/log.h"
#include "camel/utils/phase_timer.h"
#include "camel/utils/scope.h"
#include "camel/utils/str.h"
#include "camel/utils/type.h"
#include "core/module/entity_internal.h"

#include "camel/core/error/diagnostics/messages/semantic.h"
#include "camel/core/operator_table.h"
#include "camel/core/operator_traits.h"
#include "camel/core/resource_semantics.h"
#include "camel/core/type/collection.h"
#include "camel/core/type/other.h"
#include "camel/core/type/stable.h"
#include "camel/execute/executor.h"

#include <algorithm>
#include <atomic>
#include <cctype>
#include <format>
#include <set>
#include <unordered_set>
#define DEBUG_LEVEL -1

using namespace std;
using namespace camel::core::error;
using namespace camel::core::context;
using namespace camel::core::module;
using namespace camel::core::data;
using namespace camel::core::type;

namespace camel::compile::gir {

namespace {

/// The name of a kernel in the module that declares it: a program may write it qualified with
/// the module it is declared in (`impl_demo::add_kernel`), which means the same name there.
std::string localKernelName(const std::string &written, const camel::core::module::Module &module) {
    const std::string prefix = module.name();
    if (!prefix.empty()) {
        const std::string scope = prefix + "::";
        if (written.starts_with(scope)) {
            return written.substr(scope.size());
        }
    }
    return written;
}

/// The signature comparison `#impl` makes at a declaration whose resources are still open: the
/// parameters and the result are already concrete, so the tag is refused there; which resources
/// an instance carries is read when that instance chooses its rule. Two signatures that differ
/// only in a resource clause therefore agree for this reading.
bool sameImplSignatureIgnoringResources(const FunctionType *function, const FunctionType *kernel) {
    if (function == nullptr || kernel == nullptr ||
        function->withTypesCount() != kernel->withTypesCount() ||
        function->normTypesCount() != kernel->normTypesCount() ||
        function->hasConstas() != kernel->hasConstas() ||
        function->hasExitType() != kernel->hasExitType()) {
        return false;
    }
    for (size_t i = 0; i < function->withTypesCount(); ++i) {
        if (function->withIsVarAt(i) != kernel->withIsVarAt(i) ||
            !camel::core::type::typeEqualsIgnoringResources(
                function->withTypeAt(i),
                kernel->withTypeAt(i))) {
            return false;
        }
    }
    for (size_t i = 0; i < function->normTypesCount(); ++i) {
        if (function->normIsVarAt(i) != kernel->normIsVarAt(i) ||
            !camel::core::type::typeEqualsIgnoringResources(
                function->normTypeAt(i),
                kernel->normTypeAt(i))) {
            return false;
        }
    }
    return !function->hasExitType() ||
           camel::core::type::typeEqualsIgnoringResources(function->exitType(), kernel->exitType());
}

/// Whether one and the same argument can have both types, for some instantiation of the type
/// variables of two declarations: `T[]` and `int[]` can (`T` is `int`), `T[]` and `string`
/// cannot, and `T` can be whatever the other side is. A value written at a `T?` or `T!`
/// position enters it, so `T?` and `int` can be the type of one argument, and so can `T?` and
/// `U!` (a plain value enters either). `left` and `right` remember what each side's variables
/// stand for, so that `(T, T)` and `(int, string)` are told apart. Two types with no variable
/// are compared exactly.
///
/// The answer is used to refuse two generic declarations of one name that one call could enter
/// (design principles 6.3, 7.1). Where this does not look into a type
/// (an application of a type function, for one) it says they can agree: refusing a pair that
/// cannot overlap is a diagnostic to remove, while letting one through is a call whose meaning
/// the declaration order decides.
/// The bindings one pair of written parameter types has made while they are being asked to
/// agree: what a type variable of each side stands for. A binding of one side names a type of
/// the other side, so what it holds belongs to the other side's variables.
struct Agreement {
    std::unordered_map<std::string, Type *> leftBindings;
    std::unordered_map<std::string, Type *> rightBindings;

    std::unordered_map<std::string, Type *> &bindingsOf(bool left) {
        return left ? leftBindings : rightBindings;
    }

    /// `type` with the variable at its head replaced by what it is bound to until it is no
    /// variable or an unbound one; `left` follows the side whose type it then is.
    Type *resolve(Type *type, bool &left) {
        for (int steps = 0; type != nullptr && type->code() == TypeCode::TypeVar && steps < 64;
             ++steps) {
            const auto *var      = static_cast<const TypeVarType *>(type);
            const auto &bindings = bindingsOf(left);
            const auto found     = bindings.find(var->name());
            if (found == bindings.end() || found->second == type) {
                return type;
            }
            type = found->second;
            left = !left;
        }
        return type;
    }

    /// Whether the variable `name` of `variableSide` occurs in `type`, which holds the types of
    /// `typeSide`, following the bindings: a binding must not make a variable stand for a type
    /// that contains itself, which no finite type satisfies (`k::<T>(a: T, b: T[])` and
    /// `k::<T>(a: T[], b: T)` have no argument list that both take). The types nested inside a
    /// type belong to the side the outer type belongs to -- `T` of the left declaration is not
    /// the `T` of the right one inside the right one's `T[]` -- so a child is searched with the
    /// side its parent was resolved on.
    bool occurs(const std::string &name, bool variableSide, bool typeSide, Type *type) {
        type = resolve(type, typeSide);
        if (type == nullptr) {
            return false;
        }
        if (type->code() == TypeCode::TypeVar) {
            const auto *var = static_cast<const TypeVarType *>(type);
            return typeSide == variableSide && var->name() == name;
        }
        if (TupleType *tagged = asTagged(type)) {
            return occurs(name, variableSide, typeSide, tagged->payloadType());
        }
        switch (type->code()) {
        case TypeCode::Array:
            return occurs(name, variableSide, typeSide, static_cast<ArrayType *>(type)->elemType());
        case TypeCode::Tuple: {
            auto *tuple = static_cast<TupleType *>(type);
            for (size_t i = 0; i < tuple->size(); ++i) {
                if (occurs(name, variableSide, typeSide, tuple->typeAt(i))) {
                    return true;
                }
            }
            return false;
        }
        case TypeCode::Struct: {
            auto *structure = static_cast<StructType *>(type);
            for (size_t i = 0; i < structure->typeArgCount(); ++i) {
                if (occurs(name, variableSide, typeSide, structure->typeArgAt(i))) {
                    return true;
                }
            }
            for (size_t i = 0; i < structure->size(); ++i) {
                if (occurs(name, variableSide, typeSide, structure->typeAt(i))) {
                    return true;
                }
            }
            return false;
        }
        case TypeCode::Function: {
            auto *signature = static_cast<FunctionType *>(type);
            for (size_t i = 0; i < signature->withTypesCount(); ++i) {
                if (occurs(name, variableSide, typeSide, signature->withTypeAt(i))) {
                    return true;
                }
            }
            for (size_t i = 0; i < signature->normTypesCount(); ++i) {
                if (occurs(name, variableSide, typeSide, signature->normTypeAt(i))) {
                    return true;
                }
            }
            return signature->hasExitType() &&
                   occurs(name, variableSide, typeSide, signature->exitType());
        }
        default:
            return false;
        }
    }
};

/// Whether one value can have both array shapes: the ranks and extents the two state must
/// leave a shape in common. Two fixed ranks must be the same rank; an open rank (`T[..]`,
/// `T[3, ..rest]`) accepts every rank at least its prefix; a constant extent agrees with
/// anything but a different constant; a non-constant extent is a dimension name or expression
/// that is bound at the call and asks nothing here.
bool arrayShapesCanAgree(const ArrayType &left, const ArrayType &right) {
    const bool leftOpen    = left.anyRank();
    const bool rightOpen   = right.anyRank();
    const size_t leftRank  = left.rank();
    const size_t rightRank = right.rank();
    if (!leftOpen && !rightOpen && leftRank != rightRank) {
        return false;
    }
    if (leftOpen && !rightOpen && rightRank < leftRank) {
        return false;
    }
    if (rightOpen && !leftOpen && leftRank < rightRank) {
        return false;
    }
    const size_t common = std::min(leftRank, rightRank);
    for (size_t i = 0; i < common; ++i) {
        const ExtentForm &a = left.extents()[i];
        const ExtentForm &b = right.extents()[i];
        if (a.isConstant() && b.isConstant() && a.constant() != b.constant()) {
            return false;
        }
    }
    return true;
}

/// Whether `leftType` and `rightType` can be the same type after substituting for the type
/// variables of both sides: a call could be an instance of both parameter types. `leftSide` /
/// `rightSide` say whose variables each type currently holds (a resolved binding moves to the
/// other side).
bool typesCanAgreeOn(
    Type *leftType, bool leftSide, Type *rightType, bool rightSide, Agreement &agreement) {
    leftType  = agreement.resolve(leftType, leftSide);
    rightType = agreement.resolve(rightType, rightSide);
    if (leftType == nullptr || rightType == nullptr) {
        return true;
    }
    if (leftType->code() == TypeCode::TypeVar) {
        const auto *var = static_cast<const TypeVarType *>(leftType);
        // One variable met with itself (after a binding replaced a variable by the other side's
        // type that names the same variable): it agrees with itself, and a binding is not needed.
        if (rightType->code() == TypeCode::TypeVar && rightSide == leftSide &&
            static_cast<const TypeVarType *>(rightType)->name() == var->name()) {
            return true;
        }
        if (agreement.occurs(var->name(), leftSide, rightSide, rightType)) {
            return false;
        }
        agreement.bindingsOf(leftSide).emplace(var->name(), rightType);
        return true;
    }
    if (rightType->code() == TypeCode::TypeVar) {
        const auto *var = static_cast<const TypeVarType *>(rightType);
        if (leftType->code() == TypeCode::TypeVar && leftSide == rightSide &&
            static_cast<const TypeVarType *>(leftType)->name() == var->name()) {
            return true;
        }
        if (agreement.occurs(var->name(), rightSide, leftSide, leftType)) {
            return false;
        }
        agreement.bindingsOf(rightSide).emplace(var->name(), leftType);
        return true;
    }
    if (TupleType *tagged = asTagged(leftType)) {
        TupleType *other = asTagged(rightType);
        return typesCanAgreeOn(
            tagged->payloadType(),
            leftSide,
            other != nullptr ? other->payloadType() : rightType,
            rightSide,
            agreement);
    }
    if (TupleType *tagged = asTagged(rightType)) {
        return typesCanAgreeOn(leftType, leftSide, tagged->payloadType(), rightSide, agreement);
    }
    // What rank a type allows: an open-rank array with no prefix also allows rank 0, a value of
    // its element type, so the two sides can meet on that value (or on any array rank).
    const bool leftIsArray  = leftType->code() == TypeCode::Array;
    const bool rightIsArray = rightType->code() == TypeCode::Array;
    if (leftIsArray != rightIsArray) {
        auto *array = static_cast<ArrayType *>(leftIsArray ? leftType : rightType);
        if (!array->anyRank() || array->rank() != 0 || array->rankZeroType() == nullptr) {
            return false;
        }
        return typesCanAgreeOn(
            array->rankZeroType(),
            leftIsArray ? leftSide : rightSide,
            leftIsArray ? rightType : leftType,
            leftIsArray ? rightSide : leftSide,
            agreement);
    }
    if (!containsTypeVar(leftType) && !containsTypeVar(rightType)) {
        return leftType->equals(rightType);
    }
    if (leftType->code() != rightType->code()) {
        return false;
    }
    switch (leftType->code()) {
    case TypeCode::Array: {
        auto *want = static_cast<ArrayType *>(leftType);
        auto *have = static_cast<ArrayType *>(rightType);
        if (!arrayShapesCanAgree(*want, *have)) {
            return false;
        }
        return typesCanAgreeOn(want->elemType(), leftSide, have->elemType(), rightSide, agreement);
    }
    case TypeCode::Tuple: {
        auto *want = static_cast<TupleType *>(leftType);
        auto *have = static_cast<TupleType *>(rightType);
        if (want->size() != have->size() || want->isCell() != have->isCell() ||
            want->tag() != have->tag()) {
            return false;
        }
        for (size_t i = 0; i < want->size(); ++i) {
            if (!typesCanAgreeOn(
                    want->typeAt(i),
                    leftSide,
                    have->typeAt(i),
                    rightSide,
                    agreement)) {
                return false;
            }
        }
        return true;
    }
    case TypeCode::Struct: {
        auto *want = static_cast<StructType *>(leftType);
        auto *have = static_cast<StructType *>(rightType);
        if (want->named() || have->named()) {
            if (!want->named() || !have->named() || want->decl() != have->decl() ||
                want->typeArgCount() != have->typeArgCount()) {
                return false;
            }
            for (size_t i = 0; i < want->typeArgCount(); ++i) {
                if (!typesCanAgreeOn(
                        want->typeArgAt(i),
                        leftSide,
                        have->typeArgAt(i),
                        rightSide,
                        agreement)) {
                    return false;
                }
            }
            return true;
        }
        if (want->size() != have->size()) {
            return false;
        }
        for (size_t i = 0; i < want->size(); ++i) {
            const auto field = have->findField(want->fieldName(i));
            if (!field.has_value() || !typesCanAgreeOn(
                                          want->typeAt(i),
                                          leftSide,
                                          have->typeAt(*field),
                                          rightSide,
                                          agreement)) {
                return false;
            }
        }
        return true;
    }
    case TypeCode::Function: {
        auto *want = static_cast<FunctionType *>(leftType);
        auto *have = static_cast<FunctionType *>(rightType);
        if (want->withTypesCount() != have->withTypesCount() ||
            want->normTypesCount() != have->normTypesCount()) {
            return false;
        }
        for (size_t i = 0; i < want->withTypesCount(); ++i) {
            if (!typesCanAgreeOn(
                    want->withTypeAt(i),
                    leftSide,
                    have->withTypeAt(i),
                    rightSide,
                    agreement)) {
                return false;
            }
        }
        for (size_t i = 0; i < want->normTypesCount(); ++i) {
            if (!typesCanAgreeOn(
                    want->normTypeAt(i),
                    leftSide,
                    have->normTypeAt(i),
                    rightSide,
                    agreement)) {
                return false;
            }
        }
        if (want->hasExitType() && have->hasExitType()) {
            return typesCanAgreeOn(
                want->exitType(),
                leftSide,
                have->exitType(),
                rightSide,
                agreement);
        }
        return true;
    }
    default:
        break;
    }
    return true;
}

bool typesCanAgree(Type *left, Type *right, Agreement &agreement) {
    return typesCanAgreeOn(left, true, right, false, agreement);
}

/// Whether one call could be an instance of both signatures: the same number of parameters of
/// both kinds, and one argument list that both can take (`typesCanAgree` above).
bool signaturesCanAgree(FunctionType *left, FunctionType *right) {
    if (left == nullptr || right == nullptr || left->withTypesCount() != right->withTypesCount() ||
        left->normTypesCount() != right->normTypesCount()) {
        return false;
    }
    Agreement agreement;
    for (size_t i = 0; i < left->withTypesCount(); ++i) {
        if (!typesCanAgree(left->withTypeAt(i), right->withTypeAt(i), agreement)) {
            return false;
        }
    }
    for (size_t i = 0; i < left->normTypesCount(); ++i) {
        if (!typesCanAgree(left->normTypeAt(i), right->normTypeAt(i), agreement)) {
            return false;
        }
    }
    return true;
}

} // namespace

void Builder::reportImportNameConflicts() {
    // Two imports by name that bring functions of the same name and the same parameter types
    // (design principles 14.2): the call must not silently take the function of the import
    // written first. Functions of different parameter types form a set of overloads; whether
    // that stays is undecided.
    if (!module_) {
        return;
    }
    const auto sameSignature = [](FunctionType *a, FunctionType *b) {
        if (!a || !b || a->withTypesCount() != b->withTypesCount() ||
            a->normTypesCount() != b->normTypesCount()) {
            return false;
        }
        for (size_t i = 0; i < a->withTypesCount(); ++i) {
            if (!a->withTypeAt(i)->equals(b->withTypeAt(i))) {
                return false;
            }
        }
        for (size_t i = 0; i < a->normTypesCount(); ++i) {
            if (!a->normTypeAt(i)->equals(b->normTypeAt(i))) {
                return false;
            }
        }
        return true;
    };
    const auto signatureOf = [](FunctionType *type) {
        std::string text;
        if (type->withTypesCount() > 0) {
            text += "<";
            for (size_t i = 0; i < type->withTypesCount(); ++i) {
                text += (i ? ", " : "") + type->withTypeAt(i)->toString();
            }
            text += "> ";
        }
        text += "(";
        for (size_t i = 0; i < type->normTypesCount(); ++i) {
            text += (i ? ", " : "") + type->normTypeAt(i)->toString();
        }
        return text + ")";
    };
    using camel::core::module::detail::EntityAccess;
    // What two imports bring under one name that cannot stand side by side: two functions of
    // the same parameter types, or a value and anything else of that name (a value is not
    // overloaded).
    const auto clashOf =
        [&](const camel::core::module::entity &first,
            const camel::core::module::entity &second) -> std::optional<std::string> {
        // A value: exported by a module written in Camel (a node of the root graph) or a
        // constant of a C++ module (design principles 14.1).
        const auto isValue = [](const camel::core::module::entity &e) {
            return EntityAccess::isNode(e) || e.isValue();
        };
        if (isValue(first) || isValue(second)) {
            const bool same =
                (EntityAccess::isNode(first) && EntityAccess::isNode(second) &&
                 EntityAccess::node(first) == EntityAccess::node(second)) ||
                (first.isValue() && second.isValue() && first.value() == second.value());
            if (same) {
                return std::nullopt;
            }
            return isValue(first) && isValue(second) ? std::string("a value in both")
                                                     : std::string("a value in one of them");
        }
        if (EntityAccess::isGraphSet(first) && EntityAccess::isGraphSet(second)) {
            const auto firstSet  = asCompileGraphSet(EntityAccess::graphSet(first));
            const auto secondSet = asCompileGraphSet(EntityAccess::graphSet(second));
            for (const auto &f : *firstSet) {
                for (const auto &g : *secondSet) {
                    if (f != g && sameSignature(f->funcType(), g->funcType())) {
                        return "the same signature " + signatureOf(f->funcType());
                    }
                }
            }
        }
        return std::nullopt;
    };
    bool found = false;
    // Two modules of one program may share a name (modules 1.1): a diagnostic that names one of
    // them says which file it is.
    const auto moduleLabel = [](const Module &mod, const Module &other) {
        return mod.name() == other.name() && !mod.path().empty()
                   ? mod.name() + " (" + mod.path() + ")"
                   : mod.name();
    };
    // One conflict: at the later import, pointing at the earlier, naming the name both bring and
    // the two modules.
    const auto report = [&](const std::string &name,
                            const Module::NamedImport &earlier,
                            const Module::NamedImport &later,
                            const std::string &clash) {
        auto diag = diags_->of(SemanticDiag::ImportNameConflict);
        if (later.origin != camel::source::kInvalidOriginId) {
            diag.atOrigin(later.origin);
        } else {
            diag.at(TokenRange{later.tokenStart, later.tokenEnd});
        }
        if (earlier.origin != camel::source::kInvalidOriginId) {
            diag.relatedOrigin(earlier.origin, "also imported here");
        } else {
            diag.related(TokenRange{earlier.tokenStart, earlier.tokenEnd}, "also imported here");
        }
        diag.commit(
            name,
            moduleLabel(*earlier.mod, *later.mod),
            moduleLabel(*later.mod, *earlier.mod),
            clash);
        found = true;
    };
    for (const auto &[ref, imports] : module_->namesImportedMoreThanOnce()) {
        for (size_t later = 1; later < imports.size(); ++later) {
            for (size_t earlier = 0; earlier < later; ++earlier) {
                const auto first = program_->exports_->exportedEntity(
                    *imports[earlier].mod,
                    imports[earlier].remote);
                const auto second =
                    program_->exports_->exportedEntity(*imports[later].mod, imports[later].remote);
                if (!first || !second) {
                    continue;
                }
                if (const auto clash = clashOf(*first, *second); clash.has_value()) {
                    report(ref.toString(), imports[earlier], imports[later], *clash);
                    break;
                }
            }
        }
    }
    // `import a.lib` and `import b.lib` both bind `lib`, and `import a as x` with `import b as x`
    // both bind `x`: a name both modules export is reached under one local name through the same
    // import layer, so the same rule holds at the import. A module's prefix reaches every name
    // it exports.
    for (const auto &[prefix, imports] : module_->prefixesImportedMoreThanOnce()) {
        for (size_t later = 1; later < imports.size(); ++later) {
            bool reported    = false;
            Module &imported = *imports[later].mod;
            imported.declareEntities();
            program_->exports_->forEachExportedEntity(
                imported,
                [&](const Reference &remote, const camel::core::module::entity &entity) {
                    for (size_t earlier = 0; earlier < later && !reported; ++earlier) {
                        Module &other = *imports[earlier].mod;
                        other.declareEntities();
                        const auto first = program_->exports_->exportedEntity(other, remote);
                        if (!first) {
                            continue;
                        }
                        if (const auto clash = clashOf(*first, entity); clash.has_value()) {
                            report(
                                prefix.toString() + "::" + remote.toString(),
                                imports[earlier],
                                imports[later],
                                *clash);
                            reported = true;
                        }
                    }
                });
        }
    }
    if (found) {
        throw BuildAbortException();
    }
}

std::optional<std::string> Builder::nativeOperatorUri(const GCT::node_ptr_t &gct) {
    // `from 'module:function'` names the operator when the name of the declaration is not the
    // name of the function: an operator of another module under a name of this one, or a
    // function whose name is not a Camel identifier (design principles 9.4). It is one
    // clause of the declaration, so it is read from the declaration's own tag use: the type
    // checker asks for it while it gathers candidates, before this builder has a module to
    // resolve tag names in.
    if (gct == nullptr) {
        return std::nullopt;
    }
    const GCT::Tree *tree = GCT::Tree::of(gct);
    if (tree == nullptr) {
        return std::nullopt;
    }
    const auto *uses = tree->tagUsesOf(gct);
    if (uses == nullptr) {
        return std::nullopt;
    }
    for (const GCT::TagUse &use : *uses) {
        if (use.inherited || use.name != "from" || use.args.size() != 1 || use.args[0] == nullptr ||
            use.args[0]->type() != gct::NodeKind::DATA) {
            continue;
        }
        const camel::core::data::data_ptr_t data = use.args[0]->data();
        if (data == nullptr || data->type() == nullptr ||
            data->type()->code() != TypeCode::String) {
            continue;
        }
        const auto *uri = static_cast<const camel::core::data::StringData *>(data.get());
        if (!uri->data().empty()) {
            return uri->data();
        }
    }
    return std::nullopt;
}

namespace {

/// The resource spec a C++ record publishes for its operator. The record's own list when it states
/// one; the read-modify-write of every resource (`[*, var *]`) when the record says its effect
/// exists but names no resources, or states none at all (`docs/reference/evaluation.cn.md` 6.6:
/// an operator whose declaration and record both leave the resources unwritten is read as reading
/// and writing every resource). A record that states `pure` publishes nothing: its empty list is
/// the absence of resources, and the type keeps the clause the declaration wrote.
std::optional<camel::core::sem::ResourceSpec>
publishedNativeResources(const camel::core::sem::OperatorSemantics *facts) {
    if (facts != nullptr && facts->resources) {
        if (!facts->resources->none()) {
            return *facts->resources;
        }
        return std::nullopt;
    }
    if (facts == nullptr || facts->effect() != camel::core::sem::Effect::Pure) {
        return camel::core::sem::externalGlobal(camel::core::sem::AccessMode::ReadModifyWrite);
    }
    return std::nullopt;
}

} // namespace

camel::core::type::FunctionType *Builder::publishedNativeSignature(
    camel::core::type::FunctionType *described, const camel::core::sem::ResourceSpec *resources) {
    if (described == nullptr || resources == nullptr || resources->none()) {
        return described;
    }
    return described->withResources(
        camel::core::sem::signatureOf(*resources, described->withTypesCount()));
}

namespace {
/// The identity of a resource, as `module:name`: the module that declares it together with its
/// name (design principles 14.2). A clause names a resource of its own module bare (`r`), one of
/// another module through that module (`m::r`), and the C++ module declares it with the module
/// separator written as one colon (`m:r`); the three spellings name one resource, so the identity
/// is read from whichever of them is written, and a name that leaves the module out is taken to
/// be one of `declaring`, the module whose declaration it is compared with.
std::string resourceIdentity(std::string_view name, std::string_view declaring) {
    const size_t separator = name.find("::");
    if (separator != std::string_view::npos) {
        return std::string(name.substr(0, separator)) + ":" +
               std::string(name.substr(separator + 2));
    }
    if (const size_t colon = name.find(':'); colon != std::string_view::npos) {
        return std::string(name.substr(0, colon)) + ":" + std::string(name.substr(colon + 1));
    }
    return std::string(declaring) + ":" + std::string(name);
}

/// The accesses a declaration or a record states, as the identity of the resource: the operand an
/// access is bound to (`#i`), the name of an ambient resource, or `*` (every resource). The clause
/// says which resources a call touches *and how*: `uses fs` reads, `uses var fs` writes and
/// `uses [fs, var fs]` does both, so the access is part of the identity and a declaration and a
/// record that disagree on it are two promises about one call and a mismatch. The class of a
/// parameter is not compared: a handle a declaration names and the `Foreign` resource the
/// operator's module wraps are the same operand. The modifiers of an ambient resource are words
/// about the resource itself, not about how a call uses it, so the whole record is part of the
/// identity (`sem::toString`): a declaration that writes `resource r unordered idempotent` and an
/// operator whose C++ entry states neither are two statements about one name, and a difference is a
/// mismatch rather than a spelling difference. This is what makes the two entries one record.
std::map<std::string, std::pair<bool, bool>> resourceIdentities(
    const camel::core::sem::ResourceSignature &signature, std::string_view declaring) {
    // A clause writes a read and a write as two entries (`uses [r, var r]`), and a record states
    // an access the same way: `AtomicUpdate` reads the state it updates, so it is the same promise
    // as `ReadModifyWrite` in a clause. What the two sides promise is compared as the two bits --
    // does it read, does it write -- so the record's word for a read-modify-write and the
    // clause's two entries are one statement.
    using Access = std::pair<bool, bool>;
    std::map<std::string, Access> identities;
    const auto add = [&](const std::string &identity, camel::core::sem::AccessMode mode) {
        // One resource stated twice (`uses [fs, var fs]`, or a parameter that carries more than
        // one resource) is one entry with the wider of the two accesses.
        const Access access{
            mode != camel::core::sem::AccessMode::Write,
            camel::core::sem::writes(mode)};
        const auto found = identities.find(identity);
        if (found == identities.end()) {
            identities.emplace(identity, access);
        } else {
            found->second.first  = found->second.first || access.first;
            found->second.second = found->second.second || access.second;
        }
    };
    for (const auto &use : signature.params) {
        add(std::format("#{}", use.index), use.mode);
    }
    for (const auto &use : signature.ambient) {
        add(resourceIdentity(use.name, declaring) + camel::core::sem::toString(use.modifiers),
            use.mode);
    }
    if (signature.anyResource.has_value()) {
        add("*", *signature.anyResource);
    }
    return identities;
}

/// The text of a signature for a diagnostic: the shared printer with the parameter names the
/// type carries and the `external` entry a report states.
std::string
describeResources(const camel::core::sem::ResourceSignature &signature, const FunctionType *type) {
    std::vector<std::string_view> names;
    if (type != nullptr) {
        names.reserve(type->argNamesCount());
        for (size_t i = 0; i < type->argNamesCount(); ++i) {
            names.push_back(type->argNameAt(i));
        }
    }
    camel::core::sem::SignatureText text;
    text.argNames         = names;
    text.external         = true;
    text.genericAsNothing = true;
    return camel::core::sem::toString(signature, text);
}

/// The spec a published signature's accesses were made from: read back from the `uses` clause the
/// signature carries. Result origin and allocation stay with the operator's record; the signature
/// publishes only the accesses and the capability flags. `signatureOf` is the direction a spec
/// takes to a type; this is the one reader that has the type and needs the record -- the general
/// pass call entry, which has no clause of its own and takes the pass's (design principles 10.1,
/// 10.1: a pass is a value through its operator, and the declaration is what that value carries).
camel::core::sem::ResourceSpec resourcesOfSignature(
    const camel::core::sem::ResourceSignature &signature, const std::string &module,
    size_t withCount) {
    camel::core::sem::ResourceSpec spec;
    spec.externalEffect = signature.external;
    spec.spelling       = signature.spelling;
    // A clause writes a resource of its own module bare (`uses driver`), and the record names it
    // the way the module that declares it writes it (`tiles:driver`): one resource, one name, or
    // the registry would hold the same driver twice. The standard ambient resources (`console`,
    // `clock`, `env`, `fs`, `heap`) keep the bare name the records of the built-in operators use.
    const auto qualified = [&module](const std::string &resource) {
        if (camel::core::sem::isStandardResource(resource)) {
            return resource;
        }
        return resource.find(':') == std::string::npos ? module + ":" + resource : resource;
    };
    if (signature.anyResource.has_value()) {
        // `*` is every resource: the record states it as the one "global" access, the same
        // reading `externalGlobal` gives (`process::exit`).
        spec.accesses.push_back(camel::core::sem::globalAccess(*signature.anyResource));
    }
    for (const auto &use : signature.ambient) {
        camel::core::sem::ResourceAccess access;
        access.resource = {
            .cls  = camel::core::sem::ResourceClass::Ambient,
            .name = qualified(use.name)};
        access.binding   = {.kind = camel::core::sem::ResourceBinding::Kind::Ambient, .index = 0};
        access.mode      = use.mode;
        access.modifiers = use.modifiers;
        spec.accesses.push_back(std::move(access));
    }
    // A parameter use names the operand the call hands the resource in. With parameters stand
    // first in the signature's numbering, so each use is read as the operand of that kind.
    for (const auto &use : signature.params) {
        const bool isWith   = use.index < withCount;
        const auto kind     = isWith ? camel::core::sem::ResourceBinding::Kind::With
                                     : camel::core::sem::ResourceBinding::Kind::Norm;
        const uint8_t index = isWith ? use.index : static_cast<uint8_t>(use.index - withCount);
        if (use.kind == camel::core::sem::ResourceSignature::ParamKind::Function) {
            // A function slot names the operand the call hands the function value in: its
            // resources are the value's, not an access of its own. The record keeps the bindings
            // in the same signature's order, so the two readings cannot drift apart.
            spec.functionSlots.push_back({.kind = kind, .index = index});
            continue;
        }
        camel::core::sem::ResourceAccess access;
        access.resource = {.cls = use.cls, .name = use.name};
        access.binding  = {.kind = kind, .index = index};
        access.mode     = use.mode;
        spec.accesses.push_back(std::move(access));
    }
    return spec;
}

/// Whether a declaration's clause and the operator's C++ record say the same resources. Both
/// state their function slots as the same kind of parameter use, so the identifiers and the
/// purity answer compare one reading with the other; a difference in which operands carry a
/// function is a difference in the record.
bool sameNativeResources(
    const camel::core::sem::ResourceSignature &written,
    const camel::core::sem::ResourceSpec &declaredSpec, const FunctionType *funcType,
    std::string_view module) {
    const auto declared = camel::core::sem::signatureOf(declaredSpec, funcType->withTypesCount());
    const auto functionSlots = [](const camel::core::sem::ResourceSignature &signature) {
        size_t count = 0;
        for (const auto &use : signature.params) {
            count += use.kind == camel::core::sem::ResourceSignature::ParamKind::Function ? 1 : 0;
        }
        return count;
    };
    return resourceIdentities(written, module) == resourceIdentities(declared, module) &&
           functionSlots(written) == functionSlots(declared) && written.pure() == declared.pure();
}
} // namespace

void Builder::checkFunctionParameterUses(const FunctionType *funcType, const GCT::node_ptr_t &gct) {
    if (funcType == nullptr || gct == nullptr) {
        return;
    }
    const auto &signature = funcType->resources();
    if (signature.mode != camel::core::sem::ResourceSignature::Mode::Concrete) {
        return;
    }
    for (const auto &use : signature.params) {
        if (use.kind != camel::core::sem::ResourceSignature::ParamKind::Function) {
            continue;
        }
        if (camel::core::sem::writes(use.mode)) {
            std::string paramName = use.index < funcType->argNamesCount()
                                        ? std::string(funcType->argNameAt(use.index))
                                        : std::format("#{}", use.index);
            diags_->of(SemanticDiag::FunctionInUsesWritable)
                .atOrigin(gct->origin())
                .commit(paramName);
            throw BuildAbortException();
        }
    }
}

namespace {

/// The offset the declaration a node's origin names begins at, or zero when the origin states no
/// span of a source file. A rule's place in its group is the place of the declaration it stands
/// for in the source.
std::size_t declarationSourceStart(
    const camel::source::SourceContext &source, camel::source::origin_id_t originId) {
    for (std::size_t hop = 0; originId != camel::source::kInvalidOriginId && hop < 16; ++hop) {
        const camel::source::OriginRecord *origin = source.origin(originId);
        if (origin == nullptr) {
            break;
        }
        if (origin->primarySpan != camel::source::kInvalidSpanId) {
            const camel::source::SourceSpan *span = source.span(origin->primarySpan);
            if (span != nullptr && span->fileId != camel::source::kInvalidSourceFileId &&
                span->endOffset > span->startOffset) {
                return span->startOffset;
            }
        }
        originId = origin->parent;
    }
    return 0;
}

} // namespace

void Builder::declareNativeOperator(const GCT::node_ptr_t &gct) {
    const std::string name = gct->name();
    FunctionType *funcType = asFunctionType(gct->at(0)->dataType());
    // The URI's prefix names the module the declaration stands for (design principles 14.1): the
    // declaration in it is an operator of the module it is written in (rule 4), and the key it
    // is filed under is the module's identity and the name (`name_table.cpp#moduleQualifiedKey`),
    // so two modules of one name keep their own operators. A written `from` is the URI as
    // written: it names the operator's protocol.
    std::string uri   = camel::compile::name::moduleQualifiedKey(*currentUnit()->module, name);
    const auto tagged = nativeOperatorUri(gct);
    if (tagged.has_value()) {
        uri = *tagged;
    }
    if (uri.find(':') == std::string::npos) {
        diags_->of(SemanticDiag::InvalidOperatorURI).atOrigin(gct->origin()).commit(uri);
        throw BuildAbortException();
    }
    // A declaration that writes `#macro` (design principles 9.8) says the operator may be evaluated
    // ahead of time by `std::macro`. The table is where a reader of the operator asks that, and the
    // declaration is the one place the fact is written, so it is copied from there rather than
    // stated a second time beside the operator's implementation: the four transforms say `#macro`
    // in `transforms/signatures/transforms.cml` and said nothing to the table, so a graph that
    // called `transpose` could not be built ahead of time (`operators declared .macro = true`
    // stayed the only carriers of the fact, and each of them was a copy).
    //
    // The traits are re-stated whole because the table's entrance states them whole; every other
    // trait is the one the operator already answers.
    if (camel::core::tag::declaresMacro(tagFactsOf(gct, camel::core::tag::Func).declaration)) {
        auto &table = camel::core::OperatorTable::instance();
        if (auto traits = table.find(uri); traits.has_value() && !traits->macro) {
            traits->macro = true;
            table.set(uri, *traits);
        }
    }
    // The permission tags a declaration carries are a fact of the declaration, like `#macro`: the
    // declaration is where a module says which permissions its implementation uses (design
    // principles 8.8, contract 6: `nondeterministic` says the result may change with the
    // schedule, and the definite implementation stays the spec). A declaration that has a body
    // hands them to the module where the body ends (builder.cpp, visitDeclNode); this one is
    // body-less and is built here, so without this the tags would be resolved and then dropped
    // where the declaration is read, and a reader of the declaration would see none of them.
    if (funcType != nullptr) {
        const std::string signature =
            camel::core::isOverloadableOperatorGroup(name) ? funcType->toString() : std::string{};
        camel::core::tag::attachPermissionsToDeclaration(
            *module_,
            Reference(name),
            signature,
            tagFactsOf(gct, camel::core::tag::Func).permissions);
    }
    // How a call of this operator is written is a fact of this declaration, so it is recorded
    // here rather than worked out again from the URI's spelling by whoever prints the call: the
    // name is the function's (a tag may name the operator differently, and the function's name is
    // what a call writes), the count is its ordinary parameters, and the `with` parameters are the
    // ones a call may state in `<...>`. A `*` in the URI is a family of operators this one
    // declaration covers, and the family's call shape is its own: the entry is kept under the
    // pattern and answered for every operator the pattern names (`:op/*tos` is `string(x)`).
    if (funcType != nullptr) {
        camel::core::OperatorTable::instance().declareCallForm(
            uri,
            {.name              = name,
             .minArgs           = funcType->normTypesCount(),
             .withCount         = funcType->withTypesCount(),
             .kernelDeclaration = gct->nativeDeclaration()});
        // The operator's name, as the declaration writes it and as a call of it is written: a
        // declaration inside a block carries the block in its name (`kernels::index_into_axis` is
        // `index_into_axis` in the module that declares it and in a module that imports it by
        // name). Both spellings name this one operator, so both are recorded, each with the count
        // of the declaration's ordinary parameters: a reader holding a law's head asks
        // `uriOfCallForm`, and an operator declared at one URI under two names (`std:op/idx_arr` is
        // `operator []` at two operands and `index_into_axis` at three) answers by the count as
        // well as the name.
        auto &table = camel::core::OperatorTable::instance();
        table.declareNameForm(uri, name, funcType->normTypesCount());
        if (const size_t block = name.rfind("::"); block != std::string::npos) {
            table.declareNameForm(uri, name.substr(block + 2), funcType->normTypesCount());
        }
    }
    // The signature the declaration is written with, recorded before the declaration is judged:
    // a `#impl` tag compares the kernel's written signature with the tagged function's, and that
    // comparison needs no operator. A declaration whose URI names nothing loaded is refused below
    // and makes no group, but it is still written down here.
    if (funcType != nullptr) {
        currentUnit()->nativeOperatorSignatures.emplace(name, funcType);
        currentUnit()->nativeOperatorDeclarations.emplace(name, gct);
    }
    const bool preludeDeclaration =
        context_->preludeModule() != nullptr && currentUnit()->module == context_->preludeModule();
    // The prelude's declaration file declares the built-in operators, whose rules the core
    // computes: the declaration gives each rule it names the parameter types every call is held
    // to, and declares nothing of its own. The URI is exact on both sides: a rule of the group is
    // claimed by the declaration that names it, and nothing else.
    if (preludeDeclaration) {
        bool claimed = false;
        auto rules   = program_->builtinRulesByName_.find(name);
        if (rules == program_->builtinRulesByName_.end()) {
            rules = program_->builtinRulesByName_.emplace(name, decltype(rules->second){}).first;
            if (const auto builtins = context_->importModule("")) {
                if (const auto entity = builtins->getNativeEntity(Reference(name));
                    entity.has_value() && entity->isOperGroup()) {
                    for (const auto &[ruleUri, rule] : entity->operGroup()->resolvers()) {
                        if (rule != nullptr) {
                            rules->second[ruleUri].push_back(rule);
                        }
                    }
                }
            }
        }
        if (const auto named = rules->second.find(uri); named != rules->second.end()) {
            for (const auto &rule : named->second) {
                context_->claimBuiltinSignature(rule, funcType);
                claimed = true;
            }
        }
        // A declaration of an operator no rule of the group has yet is the rule itself: its
        // resolver is the declaration (design principles 9.4), and it joins the built-in group at
        // export. The prelude's declarations name the kernel's built-in operators, whose facts the
        // kernel's entry registers in the operator table: that table is the registration the
        // prelude is checked against. The `std` protocol's executor, which answers the same
        // operators at run time, belongs to the standard library, and a host that installs only
        // the compiler compiles the prelude without it.
        const bool ownRule = !claimed && uri.find('*') == std::string::npos &&
                             camel::core::OperatorTable::instance().find(uri).has_value();
        if (!claimed && !ownRule) {
            diags_->of(SemanticDiag::NativeDeclarationNotLoaded)
                .atOrigin(gct->origin())
                .commit(name, uri);
            throw BuildAbortException();
        }
        if (claimed) {
            // The declaration's own parameter defaults are the declaration's, as they are for a
            // declaration that names an operator of a loaded module: the rule it names is what a
            // call resolves to, and the order a call's `with` arguments take is the declaration's
            // order. Evaluated here, once, under the written signature the claim carries, so a
            // reader of that signature (the subscript fold of a slice) finds the values the call
            // leaves out (`start`/`end` null, `step` 1). Nothing is exported: the name is the
            // built-in operator's own.
            if (GCT::Tree::of(gct)->parameterDefaultsOf(gct) != nullptr) {
                evaluateDefaults(gct, funcType, funcType, false);
            }
            currentUnit()->operatorOnlyNames.insert(name);
            return;
        }
    }
    // A pass is a value through the general pass call entry, and that entry is one kernel for every
    // pass a program can name (design principles 10.1): it declares no resources of its own,
    // because the clause a pass writes is a fact of the pass's declaration and not of the entry
    // that runs it. So the declaration supplies what the entry cannot, and there is nothing for the
    // two to disagree about.
    const bool passEntry = context_ != nullptr && context_->execMgr().passKernelOf(uri) != nullptr;
    // The declaration is the signature of an operator of a loaded module: an operator no executor
    // answers cannot be called, and a mistake of the declaration (a wrong module, a typo) must be
    // reported where it is written rather than when the call runs (step 1). The prelude's own
    // declarations are the kernel's built-in operators, whose facts the operator table carries;
    // their executor is the standard library's and is not needed to compile them.
    if (!preludeDeclaration && !context_->execMgr().findWithoutImport(uri).has_value()) {
        diags_->of(SemanticDiag::NativeDeclarationNotLoaded)
            .atOrigin(gct->origin())
            .commit(name, uri);
        throw BuildAbortException();
    }
    // The operator's purity is the C++ module's, not the declaration's; a declaration of an
    // operator that declares nothing would run with effects a pass cannot see. A pass entry is the
    // one exception: its kernel is filed without a record of its own, and its declaration supplies
    // the record and the type below. Everything else must have a record, so a native function
    // whose C++ side forgot to state its resources is refused rather than silently left open.
    if (!passEntry && !camel::core::OperatorTable::instance().find(uri).has_value()) {
        diags_->of(SemanticDiag::NativeDeclarationNotLoaded)
            .atOrigin(gct->origin())
            .commit(name, uri);
        throw BuildAbortException();
    }
    // The declared type publishes what the operator's own module says it touches (design
    // effects plan 2.2): until a body is inferred, the C++ declaration is the only source of a
    // Concrete signature. The parameter classes and modes stay those of the declaration, so a
    // call derived from the type touches what the operator itself would.
    const camel::core::sem::ResourceSignature written = funcType->resources();
    const auto *declaredFacts = [&]() -> const camel::core::sem::OperatorSemantics * {
        if (const auto id = camel::core::OperatorTable::instance().lookup(uri); id.has_value()) {
            // The whole record, traits included: a built-in registered with `pure` states the
            // empty access list there, and that is the record a declaration's clause is checked
            // against.
            return camel::core::OperatorTable::instance().facts(*id);
        }
        return nullptr;
    }();
    checkFunctionParameterUses(funcType, gct);
    if (written.mode == camel::core::sem::ResourceSignature::Mode::Concrete && !passEntry) {
        // A clause on a body-less declaration is not a promise to be checked later: it is the
        // signature the module publishes, and it must be the one the operator declares (design
        // effects plan 3.2). The clause says which resources a call touches; the result, the
        // allocation and the external effect stay the operator's, so only the accesses are
        // compared. A C++ record that names a function slot and a clause that writes `uses f`
        // are two readings of the same slot (`sameNativeResources`).
        std::optional<camel::core::sem::ResourceSignature> declared;
        if (declaredFacts != nullptr && declaredFacts->resources) {
            declared = camel::core::sem::signatureOf(
                *declaredFacts->resources,
                funcType->withTypesCount());
        }
        const bool same =
            declared.has_value() &&
            (declaredFacts != nullptr && declaredFacts->resources ? sameNativeResources(
                                                                        written,
                                                                        *declaredFacts->resources,
                                                                        funcType,
                                                                        module_->name())
                                                                  : false);
        if (!same) {
            diags_->of(SemanticDiag::NativeResourceMismatch)
                .atOrigin(gct->origin())
                .commit(
                    name,
                    describeResources(written, funcType),
                    uri,
                    declared ? describeResources(*declared, funcType)
                             : std::string("nothing about its resources"));
            throw BuildAbortException();
        }
    }
    const std::optional<camel::core::sem::ResourceSpec> publishedResources =
        publishedNativeResources(declaredFacts);
    if (passEntry && written.mode == camel::core::sem::ResourceSignature::Mode::Concrete) {
        // What the pass declares it touches is what a value of it carries: the entry it answers on
        // has no clause of its own, so the declaration's is the one the operator's record states
        // and the one its type publishes (`(f: F) => F!` with `uses var driver` for
        // `tiles::compile`). One operator, one record (design principles 8.8): the type and the
        // record are two readings of that one clause, not two statements to compare.
        //
        // The record takes its purity from the clause: a rewrite pass that writes nothing is pure,
        // and one that names a resource or a function operand is not. The pass kernel's entry has
        // no record to state either, so there is nothing to override here.
        auto &table = camel::core::OperatorTable::instance();
        table.set(uri, {.pure = written.pure()});
        table.declareResources(
            uri,
            resourcesOfSignature(written, module_->name(), funcType->withTypesCount()));
        funcType = funcType->withResources(written);
    } else {
        // The operator's own resources, when its record states any: publishedNativeSignature is
        // the one place a declaration's signature is published with them, so a rule built from a
        // record's row publishes the same signature as the declaration read from its source. A
        // pure operator's record is the empty list (its effect is that list,
        // docs/design/evaluation/resources.cn.md 2), which states nothing about the type: the
        // declaration would then publish a signature saying "pure" where it wrote no clause at
        // all, and every place that prints the type would say so. Only a spec with something in
        // it is attached.
        //
        // The record's own list is what the type publishes, whether or not the declaration wrote a
        // clause: the record is the operator's one statement of what it touches (design principles
        // 8.8), the clause is compared with it (`sameNativeResources`), and a caller reads the
        // record's answer. The two spell one resource differently -- the clause writes a resource
        // of its own module bare (`uses [n, graph]`), the record names it through the module
        // (`graph::graph`, `tiles:driver`) -- and the published signature is the one every caller
        // outside the module can name.
        //
        // An operator whose declaration wrote no clause and whose record names no resources either
        // is read as `uses [*, var *]`: every resource, read and written, so a call through the
        // type keeps its order with every access and depends on every write before it
        // (docs/reference/evaluation.cn.md 6.6). A record that states `pure` has stated its
        // resources -- the empty list -- so the declaration keeps the type it wrote.
        funcType = publishedNativeSignature(
            funcType,
            publishedResources.has_value() ? &*publishedResources : nullptr);
    }
    // A declaration may give its parameters defaults, exactly as a function with a body does
    // (design principles 6.4): the declaration is where they are written, and the
    // rule the call resolves to is what names them. Evaluated here, once, so that a call that
    // leaves a parameter out takes the one value. The owner is the declared signature: a call to
    // a native operator reads the declaration's rules from the operator group, and each rule's
    // signature is the declaration's own -- the one key its defaults are kept under.
    if (GCT::Tree::of(gct)->parameterDefaultsOf(gct) != nullptr) {
        evaluateDefaults(gct, funcType, funcType, false);
    }
    auto resolver = camel::core::type::DeclaredFuncTypeResolver::create(funcType);
    // The resolver keeps its own closed copy of the declaration's signature, and that copy is the
    // signature a rule's calls read (declaredSignature; fixedSignature for a declaration without
    // type variables): the same defaults answer under it too, so a rule finds its declaration's
    // defaults by the signature it names, never by a URI or a name.
    if (const auto written = defaults_.find(funcType); written != defaults_.end()) {
        if (FunctionType *closed = resolver->declaredSignature();
            closed != nullptr && closed != funcType) {
            const DeclarationDefaults carried = written->second;
            defaults_.emplace(closed, carried);
        }
    }
    // A declaration stands for an operator of this module (design principles 14.1): the prefix
    // of its URI is the module's own name, or one of the protocols the module answers on (a module
    // whose operators are not named after it, like `random`, answers on `rand:`). The protocols are
    // the module's own statement, not the groups it exported: a module that declares every operator
    // has no group left to read them from.
    //
    // The protocol the core names its operators with is the core's own statement, and the core is
    // one module: the file read with every program declares the operators the core implements
    // (`std:op/...` -- `isCoreOperatorUri` is the one place that shape is decided), and no other
    // module may write it. A module of its own that wrote it would be publishing the core's
    // signature from its own file, which is the refusal below. A declaration that gives a module
    // its own name to an operator is not thereby given an operator to name: the name resolves to
    // what a loaded module implements, and a file has no core beside it, so the name it picks for
    // itself is refused before its '#impl' has a kernel to hang on (`NativeDeclarationNotLoaded`).
    //
    // Naming another module's operator is refused here: that operator's own module is where its
    // signature belongs, and replacing its resolver from here would be one module writing
    // another's signature. The refusal is about a written `from` that names a protocol; a
    // declaration with none is filed under the module's own key
    // (`name_table.cpp#moduleQualifiedKey`), which names this module and no other.
    {
        const std::string protocol = uri.substr(0, uri.find(':'));
        const bool declaresForCore = camel::core::isCoreOperatorUri(uri) &&
                                     context_->preludeModule() != nullptr &&
                                     currentUnit()->module == context_->preludeModule();
        if (tagged.has_value() && !protocol.empty() && !declaresForCore &&
            protocol != currentUnit()->module->name()) {
            const auto protocols = currentUnit()->module->operatorProtocols();
            if (std::find(protocols.begin(), protocols.end(), protocol) == protocols.end()) {
                diags_->of(SemanticDiag::NativeDeclarationForeignOperator)
                    .atOrigin(gct->origin())
                    .commit(name, uri);
                throw BuildAbortException();
            }
        }
    }
    const auto sameParameters = [](FunctionType *a, FunctionType *b) {
        if (a == nullptr || b == nullptr || a->withTypesCount() != b->withTypesCount() ||
            a->normTypesCount() != b->normTypesCount()) {
            return false;
        }
        for (size_t i = 0; i < a->withTypesCount(); ++i) {
            if (!a->withTypeAt(i)->equals(b->withTypeAt(i))) {
                return false;
            }
        }
        for (size_t i = 0; i < a->normTypesCount(); ++i) {
            if (!a->normTypeAt(i)->equals(b->normTypeAt(i))) {
                return false;
            }
        }
        return true;
    };
    // Two rules of a name that accept the same parameters cannot both be meant (the operator
    // group refuses them the same way); nor may a declaration repeat a function of the module.
    // Two *generic* declarations are checked alike, by what a call of the name could enter: a
    // call both accept would be decided by the order the declarations are written in, which no
    // rule of the language allows (design principles 6.3, 7.1). A fixed
    // declaration beside a generic one is no such pair: the fixed one is the more specific, and
    // a call it accepts is its own.
    //
    // Two generic declarations whose `when` conditions exclude each other are the exception
    // (design principles 6.4): "同名声明按 `when` 互斥分臂就是重载，
    // `signaturesCanAgree` 忽略 `when` 是缺陷" -- `when` is the applicability condition of an
    // overload (design principles 6.4), so each declaration covers one family of types and the
    // two may stand side by side. The conditions are asked about the types the compiler
    // registers (`separateWhenConditions`): a type that satisfies both is reported with the two
    // declarations, and a condition the compiler cannot answer leaves the pair refused as before.
    const bool generic  = resolver->fixedSignature() == nullptr;
    const auto *ownWhen = GCT::Tree::of(gct)->whenOf(gct);
    const auto ask      = [this](
                              const GCT::node_ptr_t &condition,
                              FunctionType *signature,
                              const ModuleUnit *unit,
                              const camel::core::type::type_bindings_t &bindings) {
        // The condition belongs to the declaration that wrote it and is answered in that
        // declaration's module, wherever the pair is being checked (evaluateWhenCondition).
        const auto key = std::make_tuple(static_cast<const void *>(condition), unit, bindings);
        if (const auto cached = program_->declaredWhenAnswers_.find(key);
            cached != program_->declaredWhenAnswers_.end()) {
            return cached->second;
        }
        WhenResult answer =
            evaluateWhenCondition(condition, signature, bindings, {}, nullptr, unit);
        program_->declaredWhenAnswers_.emplace(key, answer);
        return answer;
    };
    const auto sameName = currentUnit()->nativeOperatorIndex.find(name);
    if (sameName != currentUnit()->nativeOperatorIndex.end()) {
        auto &group = currentUnit()->nativeOperators[sameName->second];
        for (const auto &[otherUri, other] : group.rules) {
            if (sameParameters(other->fixedSignature(), resolver->fixedSignature())) {
                diags_->of(SemanticDiag::Redeclaration).atOrigin(gct->origin()).commit(name);
                throw BuildAbortException();
            }
            const auto *otherDeclared = dynamic_cast<const DeclaredFuncTypeResolver *>(other.get());
            if (!generic || otherDeclared == nullptr ||
                otherDeclared->fixedSignature() != nullptr) {
                continue;
            }
            if (!signaturesCanAgree(otherDeclared->funcType(), funcType)) {
                continue;
            }
            const auto *otherWhen = [&]() -> const GCT::Tree::WhenClause * {
                const auto found = program_->nativeRuleConditions_.find(other.get());
                return found == program_->nativeRuleConditions_.end() ? nullptr
                                                                      : &found->second.clause;
            }();
            const ModuleUnit *otherUnit = [&]() -> const ModuleUnit * {
                const auto found = program_->nativeRuleConditions_.find(other.get());
                return found == program_->nativeRuleConditions_.end() ? currentUnit()
                                                                      : found->second.unit;
            }();
            if (ownWhen != nullptr && otherWhen != nullptr) {
                SpeculativeInstantiation quiet(*this);
                std::string overlappingType;
                const ConditionSeparation separation = separateWhenConditions(
                    ownWhen->condition,
                    otherWhen->condition,
                    [&](const camel::core::type::type_bindings_t &bindings) {
                        return ask(ownWhen->condition, funcType, currentUnit(), bindings);
                    },
                    [&](const camel::core::type::type_bindings_t &bindings) {
                        return ask(
                            otherWhen->condition,
                            otherDeclared->funcType(),
                            otherUnit,
                            bindings);
                    },
                    overlappingType);
                if (separation == ConditionSeparation::Disjoint) {
                    // One family of element types each: this rule is the executor of the
                    // instances its own condition admits, and of no others (declaredRuleApplies).
                    continue;
                }
                if (separation == ConditionSeparation::Overlapping) {
                    // A rule of one name and one signature is told from its sibling by its
                    // condition alone, so the report names each declaration by both.
                    diags_->of(SemanticDiag::WhenDeclarationOverlap)
                        .atOrigin(gct->origin())
                        .commit(
                            name,
                            overlappingType,
                            otherDeclared->funcType()->toString() + " — when " + otherWhen->text,
                            funcType->toString() + " — when " + ownWhen->text);
                    throw BuildAbortException();
                }
            }
            diags_->of(SemanticDiag::NativeDeclarationOverlap)
                .atOrigin(gct->origin())
                .commit(name, otherDeclared->funcType()->toString(), funcType->toString());
            throw BuildAbortException();
        }
    }
    if (auto graphs = graphScope_->get(name, false); graphs.has_value()) {
        for (const auto &graph : **graphs) {
            if (sameParameters(graph->funcType(), resolver->fixedSignature())) {
                diags_->of(SemanticDiag::Redeclaration).atOrigin(gct->origin()).commit(name);
                throw BuildAbortException();
            }
        }
    }
    if (const auto *when = GCT::Tree::of(gct)->whenOf(gct)) {
        // The condition this rule was written with (design principles 6.4): `when` says where a
        // rule applies, and the `#impl` machinery reads it as the arms of a kernel -- the
        // instances of the function this rule is the executor of (declaredRuleApplies). A pass
        // declaration is not an operator and is read before this point, so it never reaches here.
        program_->nativeRuleConditions_[resolver.get()] = NativeRuleCondition{*when, currentUnit()};
    }
    if (sameName == currentUnit()->nativeOperatorIndex.end()) {
        currentUnit()->nativeOperatorIndex.emplace(name, currentUnit()->nativeOperators.size());
        currentUnit()->nativeOperators.push_back({name, gct->origin(), {}, {}});
    }
    auto &group = currentUnit()->nativeOperators[currentUnit()->nativeOperatorIndex.at(name)];
    group.rules.emplace_back(uri, std::move(resolver));
    if (group.ruleStarts.size() + 1 == group.rules.size() && context_->sourceContext() != nullptr) {
        group.ruleStarts.push_back(
            declarationSourceStart(*context_->sourceContext(), gct->origin()));
    }
}

void Builder::exportNativeOperators() {
    // Whether the module's export list names a group is the name table's reading of it; this
    // builds the groups of the names it marks exported.
    const camel::compile::name::ModuleNames *names = currentNames();
    // A unit's facts were declared before the rows its text keeps, and the rows its text keeps
    // were read after its declarations: the rules of a name the unit states as facts are put
    // back in the order of the declarations they stand for before the group is exported, the
    // order a unit read whole from its source declares them in. A group whose rules and places
    // do not line up (one re-exported with the rules an earlier export moved out) keeps the
    // order it has.
    const auto orderBySource = [this](auto &group) {
        if (group.ruleStarts.size() != group.rules.size()) {
            return;
        }
        const auto facts = program_->catalogueNativeOperators_.find(currentUnit()->module.get());
        if (facts == program_->catalogueNativeOperators_.end() || facts->second.empty()) {
            return;
        }
        bool namedByFact = false;
        for (const auto &fact : facts->second) {
            if (fact.name == group.name) {
                namedByFact = true;
                break;
            }
        }
        if (!namedByFact) {
            return;
        }
        std::vector<std::size_t> order(group.rules.size());
        for (std::size_t i = 0; i < order.size(); ++i) {
            order[i] = i;
        }
        std::stable_sort(order.begin(), order.end(), [&](const std::size_t a, const std::size_t b) {
            return group.ruleStarts[a] < group.ruleStarts[b];
        });
        std::vector<std::pair<std::string, camel::core::type::resolver_ptr_t>> sorted;
        sorted.reserve(order.size());
        for (const std::size_t i : order) {
            sorted.emplace_back(std::move(group.rules[i]));
        }
        group.rules = std::move(sorted);
    };
    for (auto &group : currentUnit()->nativeOperators) {
        if (group.rules.empty()) {
            continue;
        }
        const Reference ref(group.name);
        // A declaration the module does not export is a private operator of the module: its own
        // bodies call it, an importer cannot. Either way it is the
        // module's own group, kept here and not in the program's export table. It is still an
        // operator of the module, so it is registered as a private entity: `inspect --ops` lists
        // it marked private and the reference checker verifies its signature and its purity
        // against this registration, so a kernel nobody exported does not escape them.
        const bool isExported = names != nullptr && names->isExported(group.name);
        orderBySource(group);
        if (context_->preludeModule() != nullptr &&
            currentUnit()->module == context_->preludeModule()) {
            // The rules of the prelude join the built-in group of their name, which every module
            // already holds.
            const auto builtins = context_->importModule("");
            const auto entity   = builtins ? builtins->getNativeEntity(ref) : std::nullopt;
            if (!entity.has_value() || !entity->isOperGroup()) {
                diags_->of(SemanticDiag::NativeDeclarationNotLoaded)
                    .atOrigin(group.origin)
                    .commit(group.name, group.rules.front().first);
                throw BuildAbortException();
            }
            for (auto &[ruleUri, rule] : group.rules) {
                if (program_->cachedOperatorRules_.contains(rule.get())) {
                    entity->operGroup()->addCachedRule(ruleUri, std::move(rule));
                } else {
                    entity->operGroup()->addRule(ruleUri, std::move(rule));
                }
            }
            // The name is the built-in group's own: the module exports nothing under it.
            currentUnit()->operatorOnlyNames.insert(group.name);
            group.rules.clear();
            group.ruleStarts.clear();
            continue;
        }
        std::optional<camel::core::module::entity> existing;
        if (isExported) {
            existing = currentUnit()->module->getNativeEntity(ref);
            if (existing.has_value() && !existing->isOperGroup()) {
                // The C++ module exports something else under this name (a constant, a tag):
                // the declaration cannot also be that name.
                diags_->of(SemanticDiag::Redeclaration).atOrigin(group.origin).commit(group.name);
                throw BuildAbortException();
            }
        }
        // A declaration read after this module's group of the name was first exported adds its
        // rule to the module's group, whose rules the export moved out: the rules the exported
        // group already holds are joined before the new ones, so re-exporting keeps them.
        if (existing.has_value() && existing->isOperGroup()) {
            const auto previous = currentUnit()->nativeOperatorGroups.find(group.name);
            if (previous != currentUnit()->nativeOperatorGroups.end() &&
                previous->second != nullptr &&
                previous->second.get() == existing->operGroup().get()) {
                std::vector<std::pair<std::string, camel::core::type::resolver_ptr_t>> joined;
                for (const auto &[ruleUri, rule] : existing->operGroup()->resolvers()) {
                    joined.emplace_back(ruleUri, rule);
                }
                for (auto &rule : group.rules) {
                    joined.emplace_back(std::move(rule));
                }
                group.rules = std::move(joined);
            }
        }
        // A fixed declaration is the more specific rule: a call that both it and a generic
        // declaration accept is its own (design principles 6.3). The
        // group answers in the order of its rules, so the fixed ones come first.
        std::stable_sort(group.rules.begin(), group.rules.end(), [](const auto &a, const auto &b) {
            return a.second->fixedSignature() != nullptr && b.second->fixedSignature() == nullptr;
        });
        // A declaration replaces an operator the module exports under the same URI, or stands for
        // a declared operator whose C++ rule the module hands its context instead of exporting
        // (`full`, `OpRegistry::registerResolvers`): the declaration states the call's parameters
        // and type variables, and the operator it stands for still answers what the call's result
        // is for the same arguments (`full::<T>(shape, value: T) => T[...]` keeps the static shape
        // its shape argument gives it, and a call the operator refuses is refused). Each rule
        // reads the resolver of the rule it stands for; a rule that already reads one keeps it.
        for (auto &[ruleUri, rule] : group.rules) {
            auto *declared =
                dynamic_cast<camel::core::type::DeclaredFuncTypeResolver *>(rule.get());
            if (declared == nullptr || declared->resultInference() != nullptr) {
                continue;
            }
            camel::core::type::resolver_ptr_t replaced;
            if (existing.has_value() && existing->isOperGroup()) {
                for (const auto &[replacedUri, candidate] : existing->operGroup()->resolvers()) {
                    if (replacedUri == ruleUri && candidate != nullptr &&
                        dynamic_cast<const camel::core::type::DeclaredFuncTypeResolver *>(
                            candidate.get()) == nullptr) {
                        replaced = candidate;
                        break;
                    }
                }
            }
            if (replaced == nullptr && context_ != nullptr) {
                if (const auto shared = context_->resolverOf(ruleUri);
                    shared != nullptr &&
                    dynamic_cast<const camel::core::type::DeclaredFuncTypeResolver *>(
                        shared.get()) == nullptr) {
                    replaced = shared;
                }
            }
            if (replaced != nullptr) {
                declared->setResultInference(std::move(replaced));
            }
        }
        const oper_group_ptr_t ops = OperatorGroup::create(group.name, std::move(group.rules));
        currentUnit()->nativeOperatorGroups[group.name] = ops;
        if (!isExported) {
            currentUnit()->module->declarePrivateEntity(ref, ops);
            group.rules.clear();
            group.ruleStarts.clear();
            continue;
        }
        if (existing.has_value()) {
            // The C++ module exports an operator group of this name too: the declaration is the
            // module's signature for it, so it replaces the group instead of being a second
            // entity beside it (design principles 9.4).
            currentUnit()->module->replaceEntity(ref, ops);
        } else {
            currentUnit()->module->exportEntity(ref, ops);
        }
        group.rules.clear();
        group.ruleStarts.clear();
    }
}

std::optional<Builder::ImplKernel> Builder::implKernelOf(const graph_set_ptr_t &graphs) const {
    if (graphs == nullptr || graphs->size() != 1) {
        return std::nullopt;
    }
    const auto found = program_->implKernels_.find(graphs->front().get());
    if (found == program_->implKernels_.end()) {
        return std::nullopt;
    }
    return found->second;
}

std::optional<Builder::ImplKernel>
Builder::implKernelOfGraph(const compile_graph_ptr_t &graph) const {
    if (graph == nullptr) {
        return std::nullopt;
    }
    const auto found = program_->implKernels_.find(graph.get());
    if (found == program_->implKernels_.end()) {
        return std::nullopt;
    }
    return found->second;
}

std::optional<Builder::ImplKernel> Builder::implKernelOfGroup(const oper_group_ptr_t &ops) const {
    if (ops == nullptr) {
        return std::nullopt;
    }
    // The group of a kernel is made for the one function that adopts it, so the record is found
    // by the group a call resolved in: the call reaches the implementation, and this is the
    // record that says what the implementation's declaration grants.
    for (const auto &[graph, kernel] : program_->implKernels_) {
        if (kernel.group != nullptr && kernel.group.get() == ops.get()) {
            return kernel;
        }
    }
    return std::nullopt;
}

void Builder::checkNondeterministicImplementation(
    const ImplKernel &kernel, const GCT::node_ptr_t &gct) {
    if (insideImplBody()) {
        // A call written in the `#impl` body itself stays a call of the semantic graph: the body
        // is the semantics, not a use of the kernel's permission.
        return;
    }
    // Whether the implementation this call reaches grants `nondeterministic`: the declaration of
    // the kernel wrote it, in the module that declares the kernel -- which is not the module
    // holding the call site, so the answer is asked there and not carried here.
    const camel::core::sem::PermissionMask declared =
        kernel.declaringModule != nullptr && !kernel.name.empty()
            ? kernel.declaringModule->declarationPermissions(Reference(kernel.name))
            : camel::core::sem::kNoPermissions;
    if ((declared & camel::core::sem::kNonDeterministic) == 0 ||
        (numericPermissions_ & camel::core::sem::kNonDeterministic) != 0) {
        return;
    }
    diags_->of(SemanticDiag::NondeterministicImplementationNotGranted)
        .atOrigin(gct->origin())
        .commit(
            calleeNameForMessage(kernel.uri),
            kernel.uri,
            std::string(camel::core::sem::permissionName(camel::core::sem::kNonDeterministic)));
    throw BuildAbortException();
}

// The kernel group of an `#impl` function holds exactly the one rule a direct call of the
// function resolves in, and its key is the kernel operator's URI: the declared name is what the
// group says about the call, and the kernel's own name stays where it is written.
std::string Builder::calleeNameForMessage(const std::string &uri) const {
    const auto found = program_->implDeclaredNames_.find(uri);
    return found != program_->implDeclaredNames_.end() ? found->second : "<" + uri + ">";
}

std::string Builder::declaredNameOfKernelGroup(const oper_group_ptr_t &ops) const {
    if (ops == nullptr) {
        return {};
    }
    for (const auto &[uri, resolver] : ops->resolvers()) {
        if (program_->implDeclaredNames_.contains(uri)) {
            return calleeNameForMessage(uri);
        }
    }
    return {};
}

bool Builder::sameImplSignature(FunctionType *function, FunctionType *kernel) {
    if (function == nullptr || kernel == nullptr ||
        function->withTypesCount() != kernel->withTypesCount() ||
        function->normTypesCount() != kernel->normTypesCount() ||
        function->hasConstas() != kernel->hasConstas() ||
        function->hasExitType() != kernel->hasExitType()) {
        return false;
    }
    for (size_t i = 0; i < function->withTypesCount(); ++i) {
        if (function->withIsVarAt(i) != kernel->withIsVarAt(i) ||
            !function->withTypeAt(i)->equals(kernel->withTypeAt(i))) {
            return false;
        }
    }
    for (size_t i = 0; i < function->normTypesCount(); ++i) {
        if (function->normIsVarAt(i) != kernel->normIsVarAt(i) ||
            !function->normTypeAt(i)->equals(kernel->normTypeAt(i))) {
            return false;
        }
    }
    return !function->hasExitType() || function->exitType()->equals(kernel->exitType());
}

Builder::RuleVerdict Builder::ruleVerdictForCall(
    const camel::core::type::resolver_ptr_t &rule, const std::string &name,
    const type_vec_t &withTypes, const type_vec_t &normTypes, std::string *conditionText,
    const type_vec_t &explicitTypes) {
    const auto found = program_->nativeRuleConditions_.find(rule.get());
    if (found == program_->nativeRuleConditions_.end()) {
        // No condition: the rule applies wherever its signature does.
        return RuleVerdict::Applies;
    }
    if (conditionText != nullptr) {
        *conditionText = found->second.clause.text;
    }
    // The call's argument types are what the declaration's type parameters are here, and they
    // are what its condition asks about (`is_arm_i32::<T>()`): the same bindings the rule's own
    // resolution makes, from the declaration's closed signature. A declaration whose parameters
    // do not take these arguments was never a candidate for the call, and its condition is not
    // asked about it.
    FunctionType *declared = nullptr;
    camel::core::type::type_bindings_t bindings;
    if (const auto *generic = dynamic_cast<const DeclaredFuncTypeResolver *>(rule.get());
        generic != nullptr) {
        declared = generic->funcType();
        // The variables the call writes (`constant::<int>(n)`) are bound before the arguments are
        // read: a variable only the result mentions has no other binding.
        for (size_t i = 0; i < explicitTypes.size() && i < generic->bindableNames().size(); ++i) {
            bindings.emplace_back(generic->bindableNames()[i], explicitTypes[i]);
        }
        // A rest parameter takes the arguments after the fixed ones; typed `..xs: ..A` it binds
        // `A` to the pack of their types, which the condition can ask about with `..pred::<A>()`.
        const size_t fixedNorm = declared->normTypesCount() - (declared->hasRest() ? 1 : 0);
        if (declared->withTypesCount() != withTypes.size() ||
            (declared->hasRest() ? normTypes.size() < fixedNorm : normTypes.size() != fixedNorm)) {
            return RuleVerdict::NotThisRule;
        }
        for (size_t i = 0; i < declared->withTypesCount(); ++i) {
            if (!unifyTypeVars(declared->withTypeAt(i), valueTypeOf(withTypes[i]), bindings)) {
                return RuleVerdict::NotThisRule;
            }
        }
        for (size_t i = 0; i < fixedNorm; ++i) {
            if (!unifyTypeVars(declared->normTypeAt(i), valueTypeOf(normTypes[i]), bindings)) {
                return RuleVerdict::NotThisRule;
            }
        }
        if (Type *pack = declared->restPack()) {
            std::vector<Type *> members;
            for (size_t i = fixedNorm; i < normTypes.size(); ++i) {
                members.push_back(valueTypeOf(normTypes[i]));
            }
            bindings.emplace_back(
                static_cast<camel::core::type::TypeVarType *>(pack)->name(),
                camel::core::type::TypeCallType::makePack(members));
        }
    }
    // A rule has no `with` arguments of its own where a call selects it, so a condition that
    // reads one of the declaration's cannot be answered here; whatever the outcome, a condition
    // that is neither true nor false is the declaration's defect and is reported where it is
    // written, never taken for a candidate that applies.
    const WhenResult verdict = evaluateWhenCondition(
        found->second.clause.condition,
        declared,
        bindings,
        {},
        nullptr,
        found->second.unit);
    if (verdict.holds()) {
        return RuleVerdict::Applies;
    }
    if (verdict.fails()) {
        return RuleVerdict::ConditionUnmet;
    }
    reportWhenProblem(verdict, name, found->second.clause.condition);
}

bool Builder::declaredRuleApplies(
    const camel::core::type::resolver_ptr_t &rule, const std::string &name,
    const type_vec_t &withTypes, const type_vec_t &normTypes, const type_vec_t &explicitTypes) {
    // The same question a call asks, with one answer instead of three. An `#impl` instance asks
    // it after checking that the rule's signature names the instance (sameImplSignature, or the
    // rule's own resolve), so the rule's parameters always take the instance's types and
    // NotThisRule cannot arise here.
    return ruleVerdictForCall(rule, name, withTypes, normTypes, nullptr, explicitTypes) ==
           RuleVerdict::Applies;
}

void Builder::registerImplKernel(
    const compile_graph_ptr_t &body, const std::string &declaredName, const std::string &kernelName,
    const std::string &uri, const camel::core::type::type_vec_t &types,
    const camel::core::type::resolver_ptr_t &executor, const std::string &groupName,
    camel::core::module::module_ptr_t declaringModule) {
    if (program_ == nullptr || body == nullptr || executor == nullptr) {
        return;
    }
    // A direct call resolves in the kernel's own one-rule group: the operator path then picks the
    // type, the conversions and the execution the kernel declares.
    ImplKernel record;
    record.name  = kernelName;
    record.uri   = uri;
    record.types = types;
    record.group = OperatorGroup::create(
        groupName,
        std::vector<std::pair<std::string, camel::core::type::resolver_ptr_t>>{{uri, executor}});
    // What the kernel's declaration grants (design principles 8.8, contract 6): the declaration is
    // the one place a module says its implementation's result may change with the schedule, and a
    // call of this function is a call of that implementation. The check reads the permission
    // there, not a copy of the answer here.
    record.declaringModule = std::move(declaringModule);
    // A call of the function is a call of this kernel, so a message about the call says the name
    // the function is declared under, never the kernel's own (design principles 8.8: the kernel is
    // private to the module that writes it).
    program_->implDeclaredNames_[uri]  = declaredName;
    program_->implKernels_[body.get()] = std::move(record);
    // The graph stays the semantic body: expanding the function means reading this graph, and a
    // consumer that asks for it (autodiff, fusion, export, a rule) gets exactly the graph the
    // compiler built for the Camel body.
    body->edit().setFlags(
        static_cast<uint8_t>(body->view().flags() | camel::runtime::kGraphFlagImplBody));
    // The body names the kernel it implements. A direct call of the function is one OPER of that
    // kernel, so this is the only link back from such a call site to the semantics (design
    // principles 8.8): a consumer that must see inside the function follows it, rather than
    // reading the kernel's own derivative or lowering rule.
    body->edit().setImplKernelUri(std::string(uri));
}

void Builder::declareRecordedImplKernel(const GCT::node_ptr_t &child) {
    const ModuleUnit *unit = currentUnit();
    if (program_ == nullptr || unit == nullptr || unit->module == nullptr || child == nullptr) {
        return;
    }
    const auto facts = program_->implKernelRecordFacts_.find(unit->module.get());
    if (facts == program_->implKernelRecordFacts_.end()) {
        return;
    }
    // The record states a non-generic function's kernel: the declaration is matched by its name
    // and the closed signature its row states, since overloads share a name.
    FunctionType *funcType = child->size() > 0 && child->at(0) != nullptr
                                 ? asFunctionType(child->at(0)->dataType())
                                 : nullptr;
    if (funcType == nullptr || !funcType->hasExitType()) {
        return;
    }
    FunctionType *closed = asFunctionType(funcType->closed());
    if (closed == nullptr || camel::core::type::containsTypeVar(closed)) {
        return;
    }
    const std::string signature      = closed->toString();
    const ImplKernelRecordFact *fact = nullptr;
    for (const ImplKernelRecordFact &candidate : facts->second) {
        if (candidate.function == child->name() && candidate.signature == signature) {
            fact = &candidate;
            break;
        }
    }
    if (fact == nullptr) {
        return;
    }
    // The kernel's own operator group, declared from the record's operator rows like every other
    // body-less declaration of the unit: the rule the record names is its executor.
    const std::string kernelName = localKernelName(fact->kernel.kernel, *unit->module);
    const auto declared          = unit->nativeOperatorGroups.find(kernelName);
    if (declared == unit->nativeOperatorGroups.end()) {
        return;
    }
    compile_graph_ptr_t body;
    if (const auto graphs = graphScope_->get(child->name(), false); graphs.has_value()) {
        for (const auto &graph : **graphs) {
            if (graph != nullptr && graph->funcType() == funcType) {
                body = graph;
                break;
            }
        }
    }
    if (body == nullptr) {
        return;
    }
    const ImplKernelDeclaration &kernel = fact->kernel;
    // The row of the function states the kernel's facts: the declaration resolved them here, so
    // the interface the unit states is the one the record names.
    program_->implKernelDeclarations_[body.get()] = kernel;
    if (!kernel.executor) {
        // The record states that the kernel's rule is not the executor (a rule's condition
        // narrowed it): the function runs its body, which is the semantics, and a direct call of it
        // is a call of the graph rather than of a kernel.
        body->edit().setFlags(
            static_cast<uint8_t>(body->view().flags() | camel::runtime::kGraphFlagImplBody));
        body->edit().setImplKernelUri(std::string(kernel.uri));
        return;
    }
    // The executor is the rule of the kernel's declaration the record names: the URI and the
    // signature the record states. Which rule runs is the record's answer, so no condition is
    // asked here.
    camel::core::type::resolver_ptr_t executor;
    for (const auto &[ruleUri, resolver] : declared->second->resolvers()) {
        if (resolver == nullptr || ruleUri != kernel.uri) {
            continue;
        }
        FunctionType *fixed = resolver->fixedSignature();
        if (fixed != nullptr && kernel.signature != nullptr &&
            sameImplSignature(kernel.signature, fixed)) {
            executor = resolver;
            break;
        }
    }
    if (executor == nullptr) {
        return;
    }
    registerImplKernel(
        body,
        child->name(),
        kernel.kernel,
        kernel.uri,
        {},
        executor,
        declared->second->name(),
        unit->module);
}

void Builder::adoptImplKernel(
    const generic_template_ptr_t &tmpl, const compile_graph_ptr_t &graph, FunctionType *funcType,
    const camel::core::type::type_bindings_t &bindings) {
    if (tmpl == nullptr || graph == nullptr || funcType == nullptr) {
        return;
    }
    const auto declared = program_->implTemplateKernels_.find(tmpl.get());
    if (declared == program_->implTemplateKernels_.end()) {
        return;
    }
    const ImplTemplateKernel &kernel = declared->second;
    // Which rule of the declaration is this instance's executor (: one operator, per-type
    // executors). A rule with a fixed signature answers for the signature it names; a rule
    // declared with the function's own type parameters is asked with the instance's parameter
    // types, and its own result type is what a call of the instance gets. A rule only applies
    // where its own condition says it does (design principles 6.4): a rule whose condition is
    // false for these types does not apply, and the next candidate is tried -- which is what
    // makes the arms of a generic kernel sayable at all, since its single rule otherwise accepts
    // every element type the function admits.
    const type_vec_t withTypes(funcType->withTypesSpan().begin(), funcType->withTypesSpan().end());
    const type_vec_t normTypes(funcType->normTypesSpan().begin(), funcType->normTypesSpan().end());
    std::string uri;
    camel::core::type::resolver_ptr_t executor;
    type_vec_t statedTypes;
    for (const auto &[ruleUri, resolver] : kernel.group->resolvers()) {
        if (FunctionType *fixed = resolver->fixedSignature(); fixed != nullptr) {
            if (sameImplSignature(funcType, fixed) &&
                declaredRuleApplies(resolver, kernel.name, withTypes, normTypes)) {
                uri      = ruleUri;
                executor = resolver;
                break;
            }
            continue;
        }
        if (executor != nullptr) {
            continue;
        }
        bool takes = resolver->resolve(withTypes, normTypes).has_value();
        type_vec_t stated;
        if (!takes) {
            // A variable only the result mentions is not read from the arguments: the instance's
            // own type arguments state it.
            if (const auto *declaredRule =
                    dynamic_cast<const DeclaredFuncTypeResolver *>(resolver.get());
                declaredRule != nullptr && !declaredRule->bindableNames().empty()) {
                for (const std::string &variable : declaredRule->bindableNames()) {
                    if (Type *type = findTypeBinding(bindings, variable); type != nullptr) {
                        stated.push_back(type);
                    }
                }
                takes =
                    stated.size() == declaredRule->bindableNames().size() &&
                    resolver->resolveForCall(stated, funcType->exitType(), withTypes, normTypes, {})
                        .has_value();
            }
        }
        if (takes && declaredRuleApplies(resolver, kernel.name, withTypes, normTypes, stated)) {
            uri         = ruleUri;
            executor    = resolver;
            statedTypes = stated;
        }
    }
    // The instance is a semantic body of its `#impl` function whether or not an executor was
    // found for it: the body it holds is the semantics, and a consumer that asks to look inside
    // (autodiff, fusion, export, a rule) reads it rather than the kernel's own rule.
    graph->edit().setFlags(
        static_cast<uint8_t>(graph->view().flags() | camel::runtime::kGraphFlagImplBody));
    graph->edit().setImplKernelUri(std::string(uri.empty() ? kernel.uri : uri));
    if (executor == nullptr) {
        // No executor for these types: this instance runs the body, which is the semantics and
        // gives the same result, and no direct call of it is a call of a kernel. `std::profile`
        // then shows the body's own operators and none of the kernel's.
        return;
    }
    // The instance calls the same implementation the template's declaration describes, so it
    // reads the answer where that declaration wrote it (design principles 8.8, contract 6).
    registerImplKernel(
        graph,
        tmpl->name,
        kernel.name,
        uri,
        statedTypes,
        executor,
        kernel.group->name(),
        kernel.declaringModule);
}

bool Builder::insideImplBody() const {
    for (compile_graph_ptr_t graph = currGraph_; graph != nullptr; graph = graph->outerGraph()) {
        if (program_->implKernels_.find(graph.get()) != program_->implKernels_.end()) {
            return true;
        }
    }
    return false;
}

void Builder::resolveImplDeclarations(const GCT::node_ptr_t &root, std::size_t from) {
    if (root == nullptr) {
        return;
    }
    // The kernel must be another implementation of the very same function (design principles
    // 8.8): same with and normal parameters, types and `var` marks alike, and the same result
    // type. A `constas` parameter has no counterpart in a body-less declaration (design
    // principles 7.4), so a function that takes one cannot have a kernel.
    const auto sameSignature = [](FunctionType *function, FunctionType *kernel) {
        return sameImplSignature(function, kernel);
    };
    // The name of the kernel as a name of this module: a program may write it qualified with
    // the module it is declared in (`impl_demo::add_kernel`), which means the same name here.
    const auto localName = [&](const std::string &written) {
        return localKernelName(written, *currentUnit()->module);
    };
    for (size_t i = from; i < root->size(); ++i) {
        const GCT::node_ptr_t &child = root->at(i);
        if (child->type() != GCT::NodeKind::FUNC) {
            continue;
        }
        // A wrong argument count or kind is reported at the tag; the rest of the module is
        // still declared and built.
        std::optional<ImplTag> tag;
        try {
            tag = implTagOf(child);
        } catch (const BuildAbortException &) {
            continue;
        }
        if (!tag.has_value()) {
            // A unit declared from its record's facts has no declaration text to write the tag
            // in: the kernel a non-generic `#impl` function runs is one of the facts the record
            // states (units.cn.md 4.1), and is registered from them.
            declareRecordedImplKernel(child);
            continue;
        }
        try {
            const std::string functionName = child->name();
            if (child->nativeDeclaration()) {
                // A body-less declaration is the kernel itself: there is no body to keep.
                diags_->of(SemanticDiag::ImplOnBodylessDeclaration)
                    .atOrigin(tag->origin)
                    .commit(functionName, tag->kernel);
                throw BuildAbortException();
            }
            FunctionType *funcType = asFunctionType(child->at(0)->dataType());
            // A generic function may carry `#impl` (rule impl-kernel-site): its kernel is a
            // body-less declaration of this module whose type parameters are its own, and which
            // rule of it runs an instance is decided at instantiation, when that instance's
            // types are known (adoptImplKernel; one operator, per-type executors). An
            // instance no rule accepts has no executor and runs the body, which is the
            // semantics, so the result is the same.
            const bool generic = isGenericHere(funcType, child);
            generic_ref_t genericTemplate;
            if (generic) {
                if (templateScope_ == nullptr) {
                    continue;
                }
                std::optional<generic_ref_t> declaredTemplate = templateScope_->get(functionName);
                if (!declaredTemplate.has_value()) {
                    // The function of a namespace: its template is registered under the name
                    // the reference ends with (registerGenericTemplates).
                    const std::string tail = Reference(functionName).ident();
                    if (tail != functionName) {
                        declaredTemplate = templateScope_->get(tail);
                    }
                }
                if (!declaredTemplate.has_value()) {
                    continue; // its declaration was refused, and that error is reported
                }
                genericTemplate = declaredTemplate.value();
            }
            const std::string kernelName = localName(tag->kernel);
            const auto declared          = currentUnit()->nativeOperatorGroups.find(kernelName);
            if (declared == currentUnit()->nativeOperatorGroups.end()) {
                // The kernel's own declaration is still written down when its `from` names an
                // operator no loaded module implements (`NativeDeclarationNotLoaded`): the group
                // is never made, but the rule the declaration wrote, and so its signature, is
                // here. The signature comparison reads the two written signatures and needs
                // nothing of the operator, so a mismatch is reported before the cascade, which
                // goes on to say why the name is no kernel.
                const auto written = currentUnit()->nativeOperatorSignatures.find(kernelName);
                if (written != currentUnit()->nativeOperatorSignatures.end()) {
                    FunctionType *fixed = written->second;
                    if (fixed != nullptr && !sameSignature(funcType, fixed)) {
                        diags_->of(SemanticDiag::ImplSignatureMismatch)
                            .atOrigin(tag->origin)
                            .commit(
                                tag->kernel,
                                functionName,
                                fixed->toString(),
                                funcType->toString());
                    }
                }
                // A name of this module that has a body is not a kernel; a name an import
                // brings is another module's kernel, which this module cannot use.
                bool hasBody = false;
                if (const auto graphs = graphScope_->get(kernelName, false); graphs.has_value()) {
                    hasBody = !graphs.value()->empty();
                }
                if (hasBody) {
                    diags_->of(SemanticDiag::ImplKernelNotBodyless)
                        .atOrigin(tag->origin)
                        .commit(functionName, tag->kernel);
                    throw BuildAbortException();
                }
                if (importedEntity(Reference(tag->kernel)).has_value()) {
                    diags_->of(SemanticDiag::ImplKernelForeign)
                        .atOrigin(tag->origin)
                        .commit(functionName, tag->kernel);
                    throw BuildAbortException();
                }
                diags_->of(SemanticDiag::ImplKernelUnknown)
                    .atOrigin(tag->origin)
                    .commit(functionName, tag->kernel);
                throw BuildAbortException();
            }
            const oper_group_ptr_t &group = declared->second;
            // The one rule of the group that implements this signature. A generic rule (one
            // with no fixed signature) is the kernel when no fixed rule matches; its call is
            // checked where the operator is resolved, by the argument types.
            std::string uri;
            camel::core::type::resolver_ptr_t kernel;
            FunctionType *shown = nullptr;
            for (const auto &[ruleUri, resolver] : group->resolvers()) {
                FunctionType *fixed = resolver->fixedSignature();
                if (fixed != nullptr && shown == nullptr) {
                    shown = fixed;
                }
                if (fixed != nullptr && sameSignature(funcType, fixed)) {
                    uri    = ruleUri;
                    kernel = resolver;
                    break;
                }
                if (fixed == nullptr && kernel == nullptr) {
                    uri    = ruleUri;
                    kernel = resolver;
                }
            }
            if (generic) {
                // Which rule runs an instance is decided at instantiation, not here: the
                // declaration is remembered whole, and every rule it has may be the executor of
                // some instance. A fixed rule is an executor for the types it names; a rule
                // with no fixed signature (the kernel declared with the function's own type
                // parameters) is asked with the instance's types there.
                if (group->resolvers().empty()) {
                    continue; // an operator with no rule can implement nothing
                }
                ImplTemplateKernel adopted;
                adopted.name  = tag->kernel;
                adopted.uri   = group->resolvers().front().first;
                adopted.group = group;
                // What the kernel's declaration grants is asked where the declaration wrote it:
                // every instance that adopts a rule of this kernel calls an implementation that
                // says the same of itself (design principles 8.8, contract 6).
                adopted.declaringModule = currentUnit()->module;
                // The template this very declaration made: a name with several generic
                // declarations (`abs` for the reals and for each complex width) has a group, and
                // the kernel belongs to the one that wrote the tag.
                generic_template_ptr_t own = genericTemplate.one();
                if (GenericGroup *templates = genericGroupOf(genericTemplate);
                    templates != nullptr) {
                    for (const generic_template_ptr_t &candidate : *templates) {
                        if (candidate != nullptr && candidate->func == child) {
                            own = candidate;
                            break;
                        }
                    }
                }
                // A resource-only function is not a user-visible generic function: its types
                // are concrete at the declaration and the tag is checked there, as an ordinary
                // function's is; its instances still choose their rule when they are built.
                if (own != nullptr && own->decl != nullptr &&
                    camel::compile::isResourceGenericTemplate(*own->decl)) {
                    const FunctionType *checked = shown;
                    if (checked == nullptr) {
                        const auto written =
                            currentUnit()->nativeOperatorSignatures.find(kernelName);
                        if (written != currentUnit()->nativeOperatorSignatures.end()) {
                            checked = written->second;
                        }
                    }
                    if (checked != nullptr &&
                        !sameImplSignatureIgnoringResources(funcType, checked)) {
                        diags_->of(SemanticDiag::ImplSignatureMismatch)
                            .atOrigin(tag->origin)
                            .commit(
                                tag->kernel,
                                functionName,
                                checked->toString(),
                                funcType->toString());
                        throw BuildAbortException();
                    }
                }
                program_->implTemplateKernels_[own.get()] = std::move(adopted);
                continue;
            }
            if (funcType->hasConstas()) {
                // A `constas` parameter is bound at the call, and a body-less declaration
                // cannot carry one (design principles 7.4): no kernel can implement it.
                diags_->of(SemanticDiag::ImplSignatureMismatch)
                    .atOrigin(tag->origin)
                    .commit(
                        tag->kernel,
                        functionName,
                        shown != nullptr ? shown->toString() : funcType->toString(),
                        funcType->toString());
                throw BuildAbortException();
            }
            if (kernel == nullptr) {
                diags_->of(SemanticDiag::ImplSignatureMismatch)
                    .atOrigin(tag->origin)
                    .commit(
                        tag->kernel,
                        functionName,
                        shown != nullptr ? shown->toString() : funcType->toString(),
                        funcType->toString());
                throw BuildAbortException();
            }
            // The rule the declaration names is this instance's executor only where the
            // declaration's own condition says it is (design principles 6.4): a non-generic
            // function's types are known here, and a rule narrowed to other types leaves this
            // instance without an executor. A signature the declaration does not name at all is
            // the misuse reported above, not a narrowing.
            camel::core::type::resolver_ptr_t executor;
            const type_vec_t withTypes(
                funcType->withTypesSpan().begin(),
                funcType->withTypesSpan().end());
            const type_vec_t normTypes(
                funcType->normTypesSpan().begin(),
                funcType->normTypesSpan().end());
            if (declaredRuleApplies(kernel, tag->kernel, withTypes, normTypes)) {
                executor = kernel;
            }
            // The graph the declaration made, by the declared type object (overloads share a
            // name and differ by it; builder.cpp, enterScope).
            compile_graph_ptr_t body;
            if (const auto graphs = graphScope_->get(functionName, false); graphs.has_value()) {
                for (const auto &graph : **graphs) {
                    if (graph != nullptr && graph->funcType() == funcType) {
                        body = graph;
                        break;
                    }
                }
            }
            if (body == nullptr) {
                continue; // its declaration was refused, and that error is reported
            }
            // What the row of the function states as its kernel (units.cn.md 4.1): the kernel's
            // name, the URI and the fixed signature of the rule its signature selected, the
            // module that declares it, and whether that rule is its executor. A kernel rule with
            // no fixed signature (a generic rule implementing this function) has no signature a
            // row states, so the row stays plain. The declaration that read the text and the
            // facts a record states both resolve the kernel here and go through one registration
            // (`registerImplKernel`).
            ImplKernelDeclaration declaration;
            declaration.kernel    = tag->kernel;
            declaration.uri       = uri;
            declaration.signature = kernel != nullptr ? kernel->fixedSignature() : nullptr;
            declaration.declaringModule =
                camel::core::type::moduleIdentityText(currentUnit()->module.get());
            declaration.executor                          = executor != nullptr;
            program_->implKernelDeclarations_[body.get()] = declaration;
            if (executor == nullptr) {
                // No executor for these types: this instance runs the body, which is the
                // semantics and gives the same result, and a direct call of the function is a
                // call of that graph rather than of a kernel (adoptImplKernel's no-executor
                // path, for the instance of a generic function).
                body->edit().setFlags(
                    static_cast<uint8_t>(
                        body->view().flags() | camel::runtime::kGraphFlagImplBody));
                body->edit().setImplKernelUri(std::string(uri));
                continue;
            }
            registerImplKernel(
                body,
                functionName,
                tag->kernel,
                uri,
                {},
                executor,
                group->name(),
                currentUnit()->module);
        } catch (const BuildAbortException &) {
            // Reported at the tag; the other declarations are still read.
        } catch (Diagnostic &d) {
            diags_->add(std::move(d));
        }
    }
}

std::optional<camel::core::module::entity> Builder::ownNativeEntity(const Reference &ref) {
    // The module whose code is being built, which is not always the unit a caller is in: an
    // instance of a generic function is built in the module that declares it, and reaches that
    // module's private operators from there (instantiateGeneric, rule 3).
    if (module_ == nullptr) {
        return std::nullopt;
    }
    if (const auto unit = program_->units_.find(module_.get()); unit != program_->units_.end()) {
        if (const auto group = unit->second->nativeOperatorGroups.find(ref.toString());
            group != unit->second->nativeOperatorGroups.end()) {
            return camel::core::module::entity(group->second);
        }
    }
    return module_->getNativeEntity(ref);
}

void Builder::exportDeclarations(bool decorated) {
    // The name table read the export list once, at the name phase: each name's form and whether
    // a pass becomes a value of the module were decided there. This builds the entity each entry
    // names; it does not classify a name again. The second call (`decorated`) exports the names
    // whose form is the decorated function, which exists once its body is built.
    const camel::compile::name::ModuleNames *names = currentNames();
    if (names == nullptr) {
        return;
    }
    bool failed = false;
    for (const camel::compile::name::ExportEntry &entry : names->exports) {
        const Reference ref(entry.name);
        const std::string &name = entry.name;
        if (entry.form == camel::compile::name::ExportForm::Pass) {
            // A pass is a value of the module through the operator its module registered for a
            // call of it (`passExportable`, decided by the name table): the declaration it was
            // written as is published as that operator, and its rules are exported here, where
            // they were made.
            if (entry.passExportable && entry.passDeclaration != nullptr &&
                !currentUnit()->passOperatorDeclarations.contains(name)) {
                declareNativeOperator(entry.passDeclaration);
                currentUnit()->passOperatorDeclarations.insert(name);
                // A unit whose operator groups wait for the pending rows its fact rows share a
                // name with exports them once those rows are read (`declareModule`).
                const bool pendingNamesWait =
                    program_ != nullptr && currentUnit() != nullptr &&
                    program_->eagerPendingNames_.find(currentUnit()->module.get()) !=
                        program_->eagerPendingNames_.end();
                if (!pendingNamesWait) {
                    exportNativeOperators();
                }
            }
            // The entity, when the declaration made one, was exported where the declaration was
            // read; this list has nothing further to say under the name.
            continue;
        }
        if (entry.form == camel::compile::name::ExportForm::Skip) {
            // A name whose rules are the built-in operator's own (the prelude's `from`
            // declarations): the module exports no entity under it.
            continue;
        }
        if (entry.decorated != decorated) {
            // The second pass runs once the module's bodies are built. A resource-generic export
            // has no decorated graph to wait for, but it needs a body too: the host cannot inspect
            // a callback value, so a function exported by the module a program is entered at
            // keeps one real instance whose open callbacks reach every resource. A host call to
            // the export then enters the graph the program already holds.
            if (decorated && currentUnit()->entry &&
                entry.form == camel::compile::name::ExportForm::Generic) {
                if (auto optTemplate = templateScope_->get(name); optTemplate.has_value()) {
                    if (GenericGroup *group = genericGroupOf(optTemplate.value());
                        group != nullptr) {
                        compile_graph_ptr_t instance = nullptr;
                        size_t instances             = 0;
                        for (const generic_template_ptr_t &tmpl : *group) {
                            if (tmpl != nullptr && tmpl->decl != nullptr &&
                                camel::compile::isResourceGenericTemplate(*tmpl->decl)) {
                                if (compile_graph_ptr_t built =
                                        ensureGlobalResourceTemplateInstance(tmpl)) {
                                    instance = std::move(built);
                                    ++instances;
                                }
                            }
                        }
                        if (instances == 1) {
                            // The export's graph is that instance: the export table names it
                            // under the export's name, so a reader holding the table reads it
                            // there rather than among the program's graphs by name. The
                            // environment table's entry for the instance names the template and
                            // its resource set, not the export.
                            program_->exports_->exportGraph(
                                *module_,
                                ref,
                                eraseCompileGraph(instance),
                                instance->graphId());
                        }
                    }
                }
            }
            continue;
        }
        if (entry.form == camel::compile::name::ExportForm::OperatorOverloads) {
            // `export func operator +`: every module that imports this one receives its
            // overloads (Module::importedOperatorOverloads).
            exportOperatorOverloads(ref.ident(), entry.origin);
            continue;
        }
        if (entry.form == camel::compile::name::ExportForm::Decorated) {
            auto optDecorated = decoratedGraphAt(name);
            if (!optDecorated.has_value()) {
                continue; // its body is in error, which was reported
            }
            if (const graph_set_ptr_t overloads = overloadsOfDecorated(name, *optDecorated);
                overloads != nullptr) {
                // The name stands for the decorated function and for the other functions of it
                // at once -- a call chooses among them by the parameters of what the decorators
                // returned (design principles 6.4) -- so both are exported as one entity.
                program_->exports_->exportEntity(
                    *module_,
                    ref,
                    camel::core::module::detail::EntityAccess::makeDecoratedOverloads(
                        eraseCompileGraph(optDecorated.value()),
                        eraseCompileGraphSet(overloads)));
                continue;
            }
            const compile_graph_ptr_t decorated = optDecorated.value();
            const auto answer                   = eraseCompileGraph(decorated);
            program_->exports_->exportEntity(
                *module_,
                ref,
                camel::core::module::detail::EntityAccess::makeDecoratedGraph(answer));
            // The graph the export stands for is what its decorators answered with: the made
            // zero-arg factory, which calling gives the function value the name is. The export
            // table records that graph under the export's name, and that it is such an answer,
            // so that a wrapper of the export calls the value with the caller's arguments and
            // not the factory with them. The environment table's plain row for the name stays
            // the declaration's graph: it is the table a name's calls resolve through.
            program_->exports_->exportGraph(*module_, ref, answer, decorated->graphId(), true);
            continue;
        }
        if (entry.form == camel::compile::name::ExportForm::Tag) {
            // A tag is a name the module exports like any other (design principles 9.2): a module
            // that imports it gets the tag itself, so a `#` use of it resolves there.
            if (auto declared = module_->declaredTag(name); declared.has_value()) {
                program_->exports_->exportEntity(
                    *module_,
                    ref,
                    camel::core::module::detail::EntityAccess::makeTag(*declared));
            }
            continue;
        }
        if (entry.form == camel::compile::name::ExportForm::Type ||
            entry.form == camel::compile::name::ExportForm::NativeOnly ||
            entry.form == camel::compile::name::ExportForm::Resource) {
            // A type declaration is the module's own and was exported when its construction tree
            // was built (GCT, Module::exportType); a body-less declaration's operator group is
            // the module's own entity, exported when the declarations were read (step 1); a
            // resource's export flag was set by the declaration of the module. None is written
            // into the program's table again.
            continue;
        }
        if (entry.form == camel::compile::name::ExportForm::Unresolved) {
            if (isPoisonedName(name)) {
                failed = true;
                continue;
            }
            diags_->of(SemanticDiag::UnresolvedReference).atOrigin(entry.origin).commit(name);
            failed = true;
            continue;
        }
        // Value, Functions or Generic: the form the name table read; the handles are the
        // declaration's and the scopes'. The order is the declaration's: a value, then the
        // functions' graphs, then the templates.
        if (const auto value = currentUnit()->values.find(name);
            value != currentUnit()->values.end()) {
            TopLevelDeclaration &declaration = *value->second;
            // A body-less value declaration (`export let nan: float`) names the value the
            // module's C++ side supplies: the declaration is the record of the type it writes,
            // and the value under the name is that native entity itself -- a constant of the
            // graph where it is used, as the native module's own export is, so a consumer folds
            // it as it folds a literal. A value the module's own statements compute is a node of
            // the root graph below.
            if (entry.form == camel::compile::name::ExportForm::Value) {
                if (const auto native = module_->getNativeEntity(ref);
                    native.has_value() && native->isValue()) {
                    program_->exports_->exportEntity(*module_, ref, *native);
                    continue;
                }
            }
            // A value of the top level is a node of the root graph, which every module of the
            // program builds into: the importing module captures that very node, made when
            // a module first uses it (exportedValueNode).
            auto exported         = std::make_unique<ExportedValue>();
            exported->name        = name;
            exported->declaration = &declaration;
            program_->exports_->exportEntity(
                *module_,
                ref,
                camel::core::module::detail::EntityAccess::makeNode(exported.get()));
            currentUnit()->exportedValues.push_back(std::move(exported));
            continue;
        }
        if (auto optGraph = graphsAt(name); optGraph.has_value()) {
            program_->exports_->exportEntity(
                *module_,
                ref,
                camel::core::module::detail::EntityAccess::makeGraphSet(
                    eraseCompileGraphSet(optGraph.value())));
            continue;
        }
        if (auto optTemplate = templateScope_->get(name); optTemplate.has_value()) {
            // A generic function has no graph to export: the templates are exported, and there
            // is one instance per set of types in the program (instantiateGeneric). A name
            // whose generic functions are several exports them all, so a call in the importing
            // module takes the overload its arguments fit (design principles 6.4, 7.5).
            std::vector<camel::compile::TemplatePtr> templates;
            if (GenericGroup *group = genericGroupOf(optTemplate.value()); group != nullptr) {
                templates.reserve(group->size());
                for (const generic_template_ptr_t &tmpl : *group) {
                    if (tmpl != nullptr && tmpl->decl != nullptr) {
                        templates.push_back(tmpl->decl);
                    }
                }
            }
            program_->exports_->exportEntity(
                *module_,
                ref,
                camel::core::module::detail::EntityAccess::makeGenericTemplates(
                    camel::compile::makeTemplatePayload(templates)));
            continue;
        }
        // Nothing of the module answers under the name: the declaration that should have is in
        // error (poisoned) or the name is unresolved.
        if (isPoisonedName(name)) {
            failed = true;
            continue;
        }
        diags_->of(SemanticDiag::UnresolvedReference).atOrigin(entry.origin).commit(name);
        failed = true;
    }
    if (failed) {
        throw BuildAbortException();
    }
}

camel::core::type::FunctionType *Builder::ProgramState::decodeCatalogueOperatorSignature(
    const std::shared_ptr<CatalogueOperatorSignature> &cell) {
    GUARD(cell != nullptr, "a cached operator fact's signature has no cell");
    // A row whose signature names a type of this program was read with the unit's table when the
    // row's facts were declared: the first question answers it then, and no decode is made here.
    if (cell->eager && cell->value != nullptr) {
        return cell->value;
    }
    std::call_once(cell->once, [cell] {
        camel::core::type::Type *decoded = nullptr;
        std::string why;
        GUARD(
            camel::core::type::decodeStableType(cell->encoded, decoded, why, nullptr) &&
                decoded != nullptr,
            "a cached operator fact's signature cannot be decoded");
        cell->value = camel::core::type::asFunctionType(decoded);
        GUARD(cell->value != nullptr, "a cached operator fact's signature is not a function type");
        camel::utils::phase::count("cache.claims.decoded", 1);
    });
    return cell->value;
}

void Builder::declareCatalogueNativeOperators(const ModuleUnit &unit) {
    if (program_ == nullptr || context_ == nullptr || unit.module == nullptr ||
        currentUnit() == nullptr || currentUnit()->module != unit.module) {
        return;
    }
    const auto stored = program_->catalogueNativeOperators_.find(unit.module.get());
    if (stored == program_->catalogueNativeOperators_.end() ||
        !program_->catalogueNativeOperatorsDeclared_.insert(unit.module.get()).second) {
        return;
    }
    // A row states what its declaration gives the rule: the built-in operator it names, the
    // signature with its resources, and the operands a call of it states. The declaration itself
    // is not in this tree, so the rule, the call form and the names are made here the way
    // declareNativeOperator makes them. Which of the two the declaration is depends on the rules
    // the built-in group of its name holds at this moment, as it does for a declaration that is
    // read: the declaration claims a rule the group states when it is there, and is a rule of the
    // module's own group when it is not. The groups join at export (exportNativeOperators). The
    // signature is not decoded here: it is asked of the source below the first time a rule made
    // from the row is asked its signature, once for every rule the row makes, so a program that
    // never asks for it decodes nothing.
    auto &table = camel::core::OperatorTable::instance();
    // The facts are declared in the order their declarations stand in the source, so the rule of
    // each goes in after the parsed rules its declaration follows and after the facts that
    // precede it: the group tries the rules in the source's order.
    const std::vector<ProgramState::CatalogueOperatorFact> &facts = stored->second;
    std::vector<std::size_t> factOrder(facts.size());
    for (std::size_t i = 0; i < factOrder.size(); ++i) {
        factOrder[i] = i;
    }
    std::stable_sort(
        factOrder.begin(),
        factOrder.end(),
        [&](const std::size_t left, const std::size_t right) {
            return facts[left].sourceStart < facts[right].sourceStart;
        });
    std::unordered_map<std::string, std::size_t> placedFacts;
    for (const std::size_t factIndex : factOrder) {
        const ProgramState::CatalogueOperatorFact &fact = facts[factIndex];
        // The rules of the built-in group of the name, read from the built-in module once per
        // group name (declareNativeOperator).
        auto rules = program_->builtinRulesByName_.find(fact.name);
        if (rules == program_->builtinRulesByName_.end()) {
            rules =
                program_->builtinRulesByName_.emplace(fact.name, decltype(rules->second){}).first;
            if (const auto builtins = context_->importModule(""); builtins != nullptr) {
                if (const auto entity = builtins->getNativeEntity(Reference(fact.name));
                    entity.has_value() && entity->isOperGroup()) {
                    for (const auto &[ruleUri, rule] : entity->operGroup()->resolvers()) {
                        if (rule != nullptr) {
                            rules->second[ruleUri].push_back(rule);
                        }
                    }
                }
            }
        }
        // The signature the row holds, and the one question that reads it: the rule that asks
        // first decodes it, every later rule and reader sees the same signature, and the decode
        // is counted. The cell is the fact's own, made when the row was read, so the checker's
        // candidate for the row and the rule made from it ask the one cell. The row states the
        // signature the declaration writes; the rule publishes it with the resources its
        // operator's record states, the signature the source path's declaration publishes
        // (declareNativeOperator), so a reader's rule touches what the operator's call touches.
        //
        // The record's resources are read here, when the declaration stands, and not in the
        // source: the rule is asked its signature while the operator table checks the rule's
        // resolver (OperatorTable::checkResolver), which holds the table's lock, so the question
        // cannot look the operator up again. A pass publishes its clause as written and reads
        // nothing.
        std::shared_ptr<const camel::core::sem::ResourceSpec> publishedResources;
        if (!fact.pass) {
            if (const auto id = table.lookup(fact.uri); id.has_value()) {
                if (const auto record = publishedNativeResources(table.facts(*id));
                    record.has_value()) {
                    publishedResources = std::make_shared<camel::core::sem::ResourceSpec>(*record);
                }
            }
        }
        const std::shared_ptr<ProgramState::CatalogueOperatorSignature> cell = fact.signatureCell;
        // A declaration that writes defaults asks its signature here, where the declaration
        // stands: its defaults are read once with the parameter types, and the published
        // signature they are kept under is the one the rule answers. A row that writes none keeps
        // its signature unasked until something needs it.
        camel::core::type::FunctionType *publishedForDefaults = nullptr;
        camel::core::type::DeclaredSignatureSource source;
        if (fact.hasDefaults) {
            publishedForDefaults = publishedNativeSignature(
                ProgramState::decodeCatalogueOperatorSignature(cell),
                publishedResources.get());
            GUARD(
                publishedForDefaults != nullptr,
                "a cached operator fact's defaulted row has no signature");
            source = [publishedForDefaults]() { return publishedForDefaults; };
        } else {
            source = [this, cell, publishedResources]() {
                return publishedNativeSignature(
                    ProgramState::decodeCatalogueOperatorSignature(cell),
                    publishedResources.get());
            };
        }
        DeclarationDefaults defaults;
        if (fact.hasDefaults) {
            GUARD(
                ProgramState::catalogueOperatorDefaults(
                    fact,
                    publishedForDefaults,
                    currentUnit()->tree,
                    defaults),
                "a cached operator fact's defaults do not read back");
        }
        table.declareCallForm(
            fact.uri,
            {.name              = fact.name,
             .minArgs           = fact.arity,
             .withCount         = fact.with,
             .kernelDeclaration = true});
        table.declareNameForm(fact.uri, fact.name, fact.arity);
        if (const std::size_t block = fact.name.rfind("::"); block != std::string::npos) {
            table.declareNameForm(fact.uri, fact.name.substr(block + 2), fact.arity);
        }
        if (const auto named = rules->second.find(fact.uri); named != rules->second.end()) {
            // The declaration claims the rules of the built-in group of its name and URI: each is
            // given the declared signature for its calls, asked for the first time the rule is.
            for (const auto &rule : named->second) {
                context_->claimBuiltinSignature(rule, source);
            }
            if (fact.hasDefaults) {
                // The claimed rule answers its calls with the declaration's published signature,
                // the one the defaults are kept under (declareNativeOperator, source path).
                defaults_[publishedForDefaults] = defaults;
            }
            currentUnit()->operatorOnlyNames.insert(fact.name);
            continue;
        }
        // The declaration is the rule: it joins the module's own group of the name and is exported
        // with it, and exportNativeOperators adds it to the built-in group. The rule asks `source`
        // for its signature the first time a question needs it.
        auto resolver = camel::core::type::DeclaredFuncTypeResolver::create(source);
        program_->cachedOperatorRules_.insert(resolver.get());
        if (fact.hasDefaults) {
            defaults_[publishedForDefaults] = defaults;
            if (FunctionType *closed = resolver->declaredSignature();
                closed != nullptr && closed != publishedForDefaults) {
                defaults_.emplace(closed, defaults);
            }
        }
        if (currentUnit()->nativeOperatorIndex.find(fact.name) ==
            currentUnit()->nativeOperatorIndex.end()) {
            currentUnit()->nativeOperatorIndex.emplace(
                fact.name,
                currentUnit()->nativeOperators.size());
            currentUnit()->nativeOperators.push_back(
                {fact.name, camel::source::kInvalidOriginId, {}, {}});
        }
        // The rule takes its declaration's place among the rules of the name the tree has: the
        // group tries its rules in source order, so a parsed rule the source wrote after this
        // declaration answers only after it.
        auto &group =
            currentUnit()->nativeOperators[currentUnit()->nativeOperatorIndex.at(fact.name)];
        auto &groupRules         = group.rules;
        const std::size_t placed = placedFacts[fact.name]++;
        const std::size_t at     = std::min(groupRules.size(), fact.parsedBefore + placed);
        // The place of every rule the group holds is kept beside the rules: a parsed rule is
        // placed where it is declared, a fact where its row's source states. The two lists stay
        // the same length or the places are not tracked at all (a rule without a place, or a
        // joined group, leaves both as they are and the group keeps the order it has).
        const bool trackStart = group.ruleStarts.size() == groupRules.size();
        groupRules.insert(
            groupRules.begin() + static_cast<std::ptrdiff_t>(at),
            std::make_pair(fact.uri, std::move(resolver)));
        if (trackStart) {
            group.ruleStarts.insert(
                group.ruleStarts.begin() + static_cast<std::ptrdiff_t>(at),
                fact.sourceStart);
        }
    }
}

} // namespace camel::compile::gir
