// Copyright (c) the OpenCML Organization
// SPDX-License-Identifier: MIT

/*
 * The enum: the construction of a variant and the match that takes one apart.
 */

#include "builder.h"
#include "builder_support.h"
#include "builder_helpers.h"

#include "camel/compile/gir/static_function.h"
#include "camel/core/numeric_convert.h"
#include "camel/core/operator_names.h"
#include "camel/core/rtdata/string.h"
#include "camel/execute/entry_args.h"
#include "camel/runtime/control.h"
#include "camel/runtime/graph.h"
#include "camel/utils/log.h"
#include "camel/utils/scope.h"
#include "camel/utils/str.h"
#include "camel/utils/type.h"
#include "core/module/entity_internal.h"

#include "camel/core/error/diagnostics/messages/semantic.h"
#include "camel/core/operator_traits.h"
#include "camel/core/type/collection.h"
#include "camel/core/type/other.h"

#include <atomic>
#include <cctype>
#define DEBUG_LEVEL -1

using namespace std;
using namespace camel::core::error;
using namespace camel::core::context;
using namespace camel::core::module;
using namespace camel::core::data;
using namespace camel::core::type;

namespace camel::compile::gir {

// ---- The enum (design principles 7.3) ----

namespace {

/// `Shape::Rect` gives ("Shape", "Rect"). A name that is not qualified gives an empty prefix.
std::pair<std::string, std::string> splitQualifiedName(const std::string &written) {
    const size_t last = written.rfind("::");
    if (last == std::string::npos) {
        return {{}, written};
    }
    return {written.substr(0, last), written.substr(last + 2)};
}

std::string lastSegmentOf(const std::string &path) {
    const size_t last = path.rfind("::");
    return last == std::string::npos ? path : path.substr(last + 2);
}

/// The variants a declaration writes, in order, as a message lists them ("A, B, C").
std::string variantListOf(const EnumDecl *decl) {
    std::string list;
    for (const EnumVariant &each : decl->variants()) {
        if (!list.empty()) {
            list += ", ";
        }
        list += each.name;
    }
    return list;
}

} // namespace

EnumType *Builder::enumTypeOfName(const Reference &name) {
    Type *resolved = nullptr;
    if (const auto declared = currentUnit()->typeDecls.find(name);
        declared != currentUnit()->typeDecls.end()) {
        resolved = declared->second;
    } else if (const auto imported = importedType(name); imported.has_value()) {
        resolved = imported.value();
    }
    if (resolved == nullptr) {
        return nullptr;
    }
    if (EnumType *instance = asEnumType(resolved)) {
        // A complete enum named here can still carry type variables of the function that
        // declares it: a local named type captures the outer function's variables in its
        // payloads without naming them in its own arguments. Such an instance is the one the
        // current build sees; a generic declaration's prototype stays a prototype so the
        // construction infers its arguments.
        if (instance->complete()) {
            if (EnumType *bound = asEnumType(substituteTypeVars(instance, typeBindings_))) {
                return bound;
            }
        }
        return instance;
    }
    if (resolved->code() == TypeCode::TypeFunc) {
        // A generic enum written without its arguments (`Option`): the declaration's own
        // instance, whose arguments are its parameters; a value of it is made by inference.
        return asEnumType(static_cast<TypeFunctionType *>(resolved)->body());
    }
    return nullptr;
}

EnumType *Builder::enumTypeOfPrefix(const std::string &written) {
    if (EnumType *named = enumTypeOfName(Reference(written))) {
        return named;
    }
    // A type parameter of the instance's template: its binding is the type this build sees in
    // place of the written name.
    if (Type *bound = camel::core::type::findTypeBinding(typeBindings_, written)) {
        return asEnumType(bound);
    }
    return nullptr;
}

bool Builder::enumVariantOfName(
    const std::string &written, const GCT::node_ptr_t &origin, EnumType *&type, size_t &tag) {
    const auto [prefix, name] = splitQualifiedName(written);
    if (prefix.empty()) {
        return false;
    }
    EnumType *found = enumTypeOfName(Reference(prefix));
    if (found == nullptr) {
        return false; // a qualified name of something else (`io::println`)
    }
    const auto variant = found->decl()->findVariant(name);
    if (!variant.has_value()) {
        diags_->of(SemanticDiag::EnumPatternMismatch)
            .atOrigin(origin->origin())
            .commit(
                written,
                found->toString(),
                "'" + name + "' is not one of its variants (" + found->decl()->name() +
                    " declares " +
                    [&] {
                        std::string list;
                        for (const EnumVariant &each : found->decl()->variants()) {
                            if (!list.empty()) {
                                list += ", ";
                            }
                            list += each.name;
                        }
                        return list;
                    }() +
                    ")");
        throw BuildAbortException();
    }
    type = found;
    tag  = *variant;
    return true;
}

node_handle_t Builder::applyInternalOperator(
    const char *op, Type *typeArgument, const std::vector<GCT::node_ptr_t> &operands,
    const GCT::node_ptr_t &origin, const type_vec_t *operandTypes) {
    oper_group_ptr_t group = builtinOperatorGroupNamed(op);
    if (group == nullptr) {
        group = importedOperatorGroupNamed(op);
    }
    return applyInternalOperatorCall(
        tree_->makeDRef(op),
        group,
        typeArgument,
        operands,
        origin,
        operandTypes);
}

node_handle_t Builder::applyInternalOperator(
    camel::core::OperId op, Type *typeArgument, const std::vector<GCT::node_ptr_t> &operands,
    const GCT::node_ptr_t &origin) {
    return applyInternalOperatorCall(
        internalOperatorDref(op),
        internalOperatorGroup(op),
        typeArgument,
        operands,
        origin);
}

node_handle_t Builder::applyInternalOperatorCall(
    const GCT::node_ptr_t &calleeNode, const oper_group_ptr_t &group, Type *typeArgument,
    const std::vector<GCT::node_ptr_t> &operands, const GCT::node_ptr_t &origin,
    const type_vec_t *operandTypes) {
    GCT::node_ptr_t callee = calleeNode;
    if (typeArgument != nullptr) {
        // The instance the call makes, as `f::<T>` gives one: the operator's result type is
        // that instance, and its slot is of it (a value of an enum type holds references).
        GCT::node_ptr_t application = tree_->makeTypeApplication();
        *application << callee << tree_->makeType(typeArgument);
        callee = application;
    }
    GCT::node_ptr_t call = tree_->makeLink(static_cast<uint32_t>(operands.size()));
    *call << callee;
    for (const auto &operand : operands) {
        *call << operand;
    }
    call->setOrigin(origin->origin());
    recordMadeCallOperator(call, group);
    const oper_group_ptr_t equality = [&]() -> oper_group_ptr_t {
        if (const char *name = camel::core::equalityOperatorGroup(); name != nullptr) {
            if (oper_group_ptr_t known = builtinOperatorGroupNamed(name); known != nullptr) {
                return known;
            }
            return importedOperatorGroupNamed(name);
        }
        return nullptr;
    }();
    if (group != nullptr && equality != nullptr && group == equality &&
        group->resolvers().size() > 1 && typeArgument == nullptr) {
        // A comparison the compiler makes of two written values (`case 3` against the subject of
        // a guarded match, the tag of an enum case against its index) names `==`, a group of many
        // rules (one kernel per type): the rule it uses is the one the operands' types select.
        // Ask the group the way a call without a record is asked (the caller's reading of the
        // operand types, or the types the checker recorded for the operands) and write that rule
        // into the call, so the call carries the rule it uses instead of naming the group a
        // second time when it is built. A group that states no single rule here keeps the call it
        // was: the call's build asks the group then.
        type_vec_t arguments;
        if (operandTypes != nullptr && operandTypes->size() == operands.size()) {
            arguments = *operandTypes;
        } else {
            arguments.reserve(operands.size());
            for (const auto &operand : operands) {
                arguments.push_back(typedTypeOf(operand));
            }
        }
        for (Type *&type : arguments) {
            type = valueTypeOf(type);
        }
        if (std::all_of(arguments.begin(), arguments.end(), [](Type *type) {
                return type != nullptr;
            })) {
            std::vector<camel::core::type::StaticArg> operandStatics(operands.size());
            std::vector<std::pair<std::string, std::string>> unmet;
            std::vector<std::string> ambiguous;
            const std::optional<oper_idx_ptr_t> chosen = resolveUnrecordedGroupedCall(
                group,
                {},
                nullptr,
                {},
                arguments,
                operandStatics,
                unmet,
                &ambiguous,
                nullptr,
                origin);
            if (chosen.has_value() && ambiguous.empty()) {
                std::optional<size_t> ruleIndex;
                const auto &rules = group->resolvers();
                for (size_t i = 0; i < rules.size(); ++i) {
                    if (rules[i].first == (*chosen)->uri() &&
                        group->operAt(i) == (*chosen)->oper()) {
                        ruleIndex = i;
                        break;
                    }
                }
                const GCT::Tree::NodeId id = tree_->idOf(call);
                if (ruleIndex.has_value() && id != GCT::Tree::kInvalidNodeId) {
                    GCT::TypedTree::TypedNode &record = tree_->typed().entry(id);
                    if (record.resolution == nullptr) {
                        auto resolution    = std::make_shared<GCT::TypedTree::ResolutionRecord>();
                        resolution->status = GCT::TypedTree::ResolutionRecord::Status::Selected;
                        resolution->candidateCount = static_cast<std::uint32_t>(rules.size());
                        record.resolution          = std::move(resolution);
                        record.selected.kind       = GCT::TypedTree::SelectedDecl::Kind::Rule;
                        record.selected.graphSignature = (*chosen)->funcType();
                        GCT::TypedTree::ResolvedOperator &selected =
                            record.selected.resolvedOperator;
                        selected.group     = group.get();
                        selected.ruleIndex = *ruleIndex;
                        selected.uri       = (*chosen)->uri();
                        selected.oper      = (*chosen)->oper();
                    }
                    // The call states its selection now: it is no longer a compiler-made call
                    // without a record (`recordMadeCallOperator` noted it as one before the
                    // operand types were known).
                    madeCallsWithoutRecord_.erase(call);
                }
            }
        }
    }
    return visitLinkNode(call);
}

node_handle_t
Builder::visitEnumConstruction(const GCT::node_ptr_t &gct, EnumType *type, size_t tag) {
    const EnumDecl *decl       = type->decl();
    const EnumVariant &variant = decl->variants()[tag];
    const bool called          = gct->type() == GCT::NodeKind::LINK;
    const size_t argumentCount = called ? gct->size() - 1 : 0;

    std::vector<node_handle_t> fields;
    std::vector<Type *> fieldTypes; // what the arguments are, before the field types are known
    if (variant.shape == VariantShape::Struct) {
        if (argumentCount != 1) {
            diags_->of(SemanticDiag::EnumConstructionMismatch)
                .atOrigin(gct->origin())
                .commit(
                    decl->shortName() + "::" + variant.name,
                    decl->name(),
                    "its fields are given by name: '" + decl->shortName() + "::" + variant.name +
                        " { " +
                        [&] {
                            std::string list;
                            for (const std::string &field : variant.fieldNames) {
                                if (!list.empty()) {
                                    list += ", ";
                                }
                                list += field + ": ...";
                            }
                            return list;
                        }() +
                        " }'");
            throw BuildAbortException();
        }
        node_handle_t literal = visitOperand(gct->at(1), gct);
        Type *literalType     = valueTypeOf(nodeTypeOf(literal));
        if (literalType->code() != TypeCode::Struct) {
            diags_->of(SemanticDiag::EnumConstructionMismatch)
                .atOrigin(gct->at(1)->origin())
                .commit(
                    decl->shortName() + "::" + variant.name,
                    decl->name(),
                    "the value has type '" + literalType->toString() +
                        "', and the fields of a struct variant are given by name");
            throw BuildAbortException();
        }
        StructType *literalStruct = tt::as_ptr<StructType>(literalType);
        for (size_t i = 0; i < variant.fieldCount(); ++i) {
            const std::string &fieldName = variant.fieldNames[i];
            const auto position          = literalStruct->findField(fieldName);
            if (!position.has_value()) {
                diags_->of(SemanticDiag::EnumConstructionMismatch)
                    .atOrigin(gct->at(1)->origin())
                    .commit(
                        decl->shortName() + "::" + variant.name,
                        decl->name(),
                        "the value has no field '" + fieldName + "'");
                throw BuildAbortException();
            }
            Type *fieldType         = literalStruct->typeAt(*position);
            node_handle_t fieldNode =
                memberReadNodeOf(literal, fieldType, fieldName, gct->at(1));
            registerNodeOrigin(context_, fieldNode, gct->at(1), "gir.accs");
            fields.push_back(fieldNode);
            fieldTypes.push_back(fieldType);
        }
        if (literalStruct->size() != variant.fieldCount()) {
            diags_->of(SemanticDiag::EnumConstructionMismatch)
                .atOrigin(gct->at(1)->origin())
                .commit(
                    decl->shortName() + "::" + variant.name,
                    decl->name(),
                    "the value has fields the variant does not: a struct variant takes exactly "
                    "the fields its declaration writes");
            throw BuildAbortException();
        }
    } else {
        if (argumentCount != variant.fieldCount()) {
            diags_->of(SemanticDiag::EnumVariantFieldCount)
                .atOrigin(gct->origin())
                .commit(
                    variant.name,
                    decl->name(),
                    std::to_string(variant.fieldCount()),
                    std::to_string(argumentCount));
            throw BuildAbortException();
        }
        for (size_t i = 0; i < argumentCount; ++i) {
            node_handle_t argument = visitOperand(gct->at(i + 1), gct);
            fields.push_back(argument);
            fieldTypes.push_back(valueTypeOf(nodeTypeOf(argument)));
        }
    }

    return finishEnumConstruction(
        gct,
        type,
        tag,
        decl->shortName() + "::" + variant.name,
        std::move(fields),
        std::move(fieldTypes));
}

node_handle_t Builder::finishEnumConstruction(
    const GCT::node_ptr_t &gct, EnumType *type, size_t tag, const std::string &display,
    std::vector<node_handle_t> fields, std::vector<Type *> fieldTypes) {
    const EnumDecl *decl       = type->decl();
    const EnumVariant &variant = decl->variants()[tag];

    // The instance: the declaration's own when it is not generic, otherwise the arguments the
    // fields give (a field left open takes what the position expects, as `let x: Option<int>
    // = Option::None` does).
    EnumType *instance = type;
    if (decl->generic()) {
        type_bindings_t bindings;
        for (size_t i = 0; i < fields.size(); ++i) {
            unifyTypeVars(variant.fieldTypes[i], fieldTypes[i], bindings);
        }
        std::vector<Type *> arguments;
        arguments.reserve(decl->params().size());
        EnumType *expected = asEnumType(expectedValueType_);
        for (size_t i = 0; i < decl->params().size(); ++i) {
            Type *bound = findTypeBinding(bindings, decl->params()[i]);
            if (bound == nullptr && expected != nullptr && expected->decl() == decl &&
                expected->complete()) {
                bound = expected->params()[i];
            }
            if (bound == nullptr) {
                diags_->of(SemanticDiag::EnumTypeArgumentNotInferred)
                    .atOrigin(gct->origin())
                    .commit(decl->params()[i], decl->name(), variant.name);
                throw BuildAbortException();
            }
            arguments.push_back(bound);
        }
        instance = EnumType::get(const_cast<EnumDecl *>(decl), arguments);
    }

    // A payload field whose declared type leaves a resource open takes it from the value the
    // construction carries, by the one member recursion: the instance the value has then names
    // the resources of what is inside it at every read of the payload.
    std::vector<std::vector<Type *>> variantFieldTypes;
    variantFieldTypes.reserve(instance->variantCount());
    for (const EnumVariant &variantOfInstance : instance->variants()) {
        variantFieldTypes.push_back(variantOfInstance.fieldTypes);
    }
    bool variantRefined = false;
    for (size_t i = 0; i < fields.size(); ++i) {
        Type *wanted = instance->fieldType(tag, i);
        if (wanted == nullptr || fieldTypes[i] == nullptr || !isOpenResource(wanted)) {
            continue;
        }
        Type *filled = fillOpenResources(wanted, fieldTypes[i]);
        if (filled != wanted) {
            variantFieldTypes[tag][i] = filled;
            variantRefined            = true;
        }
    }
    if (variantRefined) {
        instance = instance->withVariantFieldTypes(variantFieldTypes);
    }

    // Each field as the variant of this instance has it.
    std::vector<GCT::node_ptr_t> operands;
    operands.push_back(tree_->makeData(
        tt::as_shared<Data>(std::make_shared<PrimaryData<int64_t>>(static_cast<int64_t>(tag)))));
    for (size_t i = 0; i < fields.size(); ++i) {
        Type *wanted          = instance->fieldType(tag, i);
        node_handle_t coerced = checkValue(fields[i], wanted, gct);
        if (coerced == nullptr) {
            diags_->of(SemanticDiag::EnumFieldTypeMismatch)
                .atOrigin(gct->origin())
                .commit(
                    variant.shape == VariantShape::Struct ? "'" + variant.fieldNames[i] + "'"
                                                          : std::to_string(i),
                    display,
                    wanted->toString(),
                    fieldTypes[i]->toString());
            throw BuildAbortException();
        }
        operands.push_back(tree_->makeDRef(bindTemporary(coerced)));
    }
    return applyInternalOperator(camel::core::oper::EnumMake, instance, operands, gct);
}

node_handle_t Builder::visitEnumVariantValue(const GCT::node_ptr_t &gct) {
    ENTER("EVAR");
    const bool called               = gct->type() == GCT::NodeKind::LINK;
    const GCT::node_ptr_t labelNode = called ? gct->at(0) : gct;
    const std::string &enumPath     = labelNode->enumVariantValueTypeName();
    const GCT::node_ptr_t keyNode   = labelNode->enumVariantValueKey();
    const size_t argumentCount      = called ? gct->size() - 1 : 0;
    const GCT::node_ptr_t argument  = called && argumentCount == 1 ? gct->at(1) : gct;

    // The key names the variant: the `v` of an enclosing `static for` over the enum's fields is
    // the variant's name, a string. Another constant is keyed by its own text, so that it is
    // reported as a variant the enum does not have rather than as a key that is not known.
    std::optional<std::string> keyText;
    if (const std::optional<data_ptr_t> keyData = compileTimeKeyData(keyNode);
        keyData.has_value()) {
        if (std::optional<std::string> text = keyTextOfData(*keyData); text.has_value()) {
            keyText = std::move(*text);
        } else {
            keyText = (*keyData)->toString();
        }
    }
    if (!keyText.has_value()) {
        diags_->of(SemanticDiag::EnumVariantNameNotConstant)
            .atOrigin(keyNode->origin())
            .commit(
                keyNode->type() == GCT::NodeKind::LINK   ? writtenCallName(keyNode)
                : keyNode->type() == GCT::NodeKind::DREF ? keyNode->name()
                                                         : std::string("expression"));
        throw BuildAbortException();
    }

    const std::string display = enumPath + "::[" + *keyText + "]";
    EnumType *found           = enumTypeOfPrefix(enumPath);
    if (found == nullptr) {
        diags_->of(SemanticDiag::UnresolvedReference).atOrigin(labelNode->origin()).commit(display);
        throw BuildAbortException();
    }
    const EnumDecl *decl = found->decl();
    const auto variantAt = decl->findVariant(*keyText);
    if (!variantAt.has_value()) {
        diags_->of(SemanticDiag::EnumPatternMismatch)
            .atOrigin(labelNode->origin())
            .commit(
                display,
                found->toString(),
                "'" + *keyText + "' is not one of its variants (" + decl->name() + " declares " +
                    variantListOf(decl) + ")");
        throw BuildAbortException();
    }
    const size_t tag           = *variantAt;
    const EnumVariant &variant = decl->variants()[tag];

    // The payload's type, for the messages: the variant's fields as this enum instance has
    // them, as a tuple in order or as a struct by name.
    const auto payloadTypeOf = [&]() -> Type * {
        if (variant.shape == VariantShape::Unit) {
            return TupleType::create();
        }
        if (variant.shape == VariantShape::Struct) {
            StructTypeFactory factory;
            for (size_t i = 0; i < variant.fieldCount(); ++i) {
                factory.add(variant.fieldNames[i], found->fieldType(tag, i));
            }
            return factory.build();
        }
        std::vector<Type *> fieldTypes;
        for (size_t i = 0; i < variant.fieldCount(); ++i) {
            fieldTypes.push_back(found->fieldType(tag, i));
        }
        return TupleType::create(std::move(fieldTypes));
    };

    std::vector<node_handle_t> fields;
    std::vector<Type *> fieldTypes;
    if (variant.shape == VariantShape::Unit) {
        if (argumentCount > 1) {
            diags_->of(SemanticDiag::EnumConstructionMismatch)
                .atOrigin(gct->origin())
                .commit(
                    display,
                    decl->name(),
                    "the variant has no fields: write '" + display + "' or '" + display + "()'");
            throw BuildAbortException();
        }
        if (argumentCount == 1) {
            // The whole payload of a variant without fields is the empty tuple: `E::[v]()` and
            // `E::[v](p)` with `p: ()` are the same construction.
            node_handle_t literal = visitOperand(argument, gct);
            Type *literalType     = valueTypeOf(nodeTypeOf(literal));
            if (checkValue(literal, TupleType::create(), gct) == nullptr) {
                diags_->of(SemanticDiag::EnumConstructionMismatch)
                    .atOrigin(argument->origin())
                    .commit(
                        display,
                        decl->name(),
                        "the value has type '" + literalType->toString() +
                            "', and the payload of a variant without fields is the empty tuple "
                            "'()'");
                throw BuildAbortException();
            }
        }
    } else if (argumentCount != 1) {
        diags_->of(SemanticDiag::EnumConstructionMismatch)
            .atOrigin(labelNode->origin())
            .commit(
                display,
                decl->name(),
                "the variant has fields: pass its whole payload as one value, '" + display +
                    "(p)'");
        throw BuildAbortException();
    } else {
        // The payload is one value: a tuple for a tuple variant, a struct for a struct variant.
        node_handle_t literal = visitOperand(argument, gct);
        Type *literalType     = valueTypeOf(nodeTypeOf(literal));
        Type *wanted          = payloadTypeOf();
        if (variant.shape == VariantShape::Struct) {
            if (literalType->code() != TypeCode::Struct) {
                diags_->of(SemanticDiag::EnumConstructionMismatch)
                    .atOrigin(argument->origin())
                    .commit(
                        display,
                        decl->name(),
                        "the value has type '" + literalType->toString() +
                            "', and the payload of this variant has type '" + wanted->toString() +
                            "'");
                throw BuildAbortException();
            }
            StructType *literalStruct = tt::as_ptr<StructType>(literalType);
            for (size_t i = 0; i < variant.fieldCount(); ++i) {
                const std::string &fieldName = variant.fieldNames[i];
                const auto position          = literalStruct->findField(fieldName);
                if (!position.has_value()) {
                    diags_->of(SemanticDiag::EnumConstructionMismatch)
                        .atOrigin(argument->origin())
                        .commit(
                            display,
                            decl->name(),
                            "the value has no field '" + fieldName + "'");
                    throw BuildAbortException();
                }
                Type *fieldType         = literalStruct->typeAt(*position);
                node_handle_t fieldNode = memberReadNodeOf(literal, fieldType, fieldName, argument);
                registerNodeOrigin(context_, fieldNode, argument, "gir.accs");
                fields.push_back(fieldNode);
                fieldTypes.push_back(fieldType);
            }
            if (literalStruct->size() != variant.fieldCount()) {
                diags_->of(SemanticDiag::EnumConstructionMismatch)
                    .atOrigin(argument->origin())
                    .commit(
                        display,
                        decl->name(),
                        "the value has fields the variant does not: a struct variant takes "
                        "exactly the fields its declaration writes");
                throw BuildAbortException();
            }
        } else {
            if (literalType->code() != TypeCode::Tuple) {
                diags_->of(SemanticDiag::EnumConstructionMismatch)
                    .atOrigin(argument->origin())
                    .commit(
                        display,
                        decl->name(),
                        "the value has type '" + literalType->toString() +
                            "', and the payload of this variant has type '" + wanted->toString() +
                            "'");
                throw BuildAbortException();
            }
            TupleType *literalTuple = tt::as_ptr<TupleType>(literalType);
            if (literalTuple->size() != variant.fieldCount()) {
                diags_->of(SemanticDiag::EnumConstructionMismatch)
                    .atOrigin(argument->origin())
                    .commit(
                        display,
                        decl->name(),
                        "the value has type '" + literalType->toString() +
                            "', and the payload of this variant has type '" + wanted->toString() +
                            "'");
                throw BuildAbortException();
            }
            for (size_t i = 0; i < literalTuple->size(); ++i) {
                Type *fieldType         = literalTuple->typeAt(i);
                node_handle_t fieldNode = memberReadNodeOf(literal, fieldType, i, argument);
                registerNodeOrigin(context_, fieldNode, argument, "gir.accs");
                fields.push_back(fieldNode);
                fieldTypes.push_back(fieldType);
            }
        }
    }
    node_handle_t result =
        finishEnumConstruction(gct, found, tag, display, std::move(fields), std::move(fieldTypes));
    LEAVE("EVAR");
    return result;
}

node_handle_t
Builder::visitEnumMatch(const GCT::node_ptr_t &gct, node_handle_t scrutinee, EnumType *type) {
    using CaseType = GCT::CaseType;
    struct Arm {
        const GCT::node_ptr_t caseNode;
        size_t tag = 0;
        // The position of the field in the variant, and the name the arm binds it to.
        std::vector<std::pair<size_t, std::string>> bindings;
        // A variant named by a compile-time key (`case E::[v](p)`, `case E::[v]`): the label as
        // written (`E::[v]`), and the one name the whole payload is bound to, when the pattern
        // gives one.
        bool valueKey = false;
        std::string display;
        std::string wholeBinding;
    };

    const std::string name      = bindTemporary(scrutinee);
    const node_handle_t tagNode = applyTagOperator(camel::core::oper::EnumTag, name, gct);
    const std::string tagName   = bindTemporary(tagNode);
    // The tag and the index of a case are both `int` (the operator's result type and the data
    // the case's index is): the `==` that tests them is the `int` kernel, given here so the
    // comparison the compiler makes carries the rule it uses.
    Type *tagType = valueTypeOf(nodeTypeOf(tagNode));
    const type_vec_t tagCompareTypes{tagType, tagType};

    std::vector<Arm> arms;
    const GCT::node_ptr_t wildcard = [&] {
        for (size_t i = 1; i < gct->size(); ++i) {
            if (gct->at(i)->caseType() == CaseType::Else) {
                return gct->at(i);
            }
        }
        return GCT::node_ptr_t(nullptr);
    }();
    std::vector<bool> covered(type->variantCount(), false);
    for (size_t i = 1; i < gct->size(); ++i) {
        const GCT::node_ptr_t &caseNode = gct->at(i);
        if (caseNode->caseType() == CaseType::Else) {
            break; // the last case
        }
        if (caseNode->caseType() != CaseType::Enum) {
            // A bare name is a binding pattern everywhere else (`case v` over `T?` / `T!`), so
            // `case Empty` over an enum is read as a binding, not as the unit variant: say what
            // the name refers to and how the variant is written, instead of only that a case
            // must name a variant.
            std::string written = "case";
            std::string reason =
                "every case of a match over an enum names a variant, and the value a case "
                "does not name falls to 'case _'";
            if (caseNode->caseType() == CaseType::Bind) {
                written        = caseNode->binding();
                const auto tag = type->decl()->findVariant(written);
                if (tag.has_value()) {
                    const EnumVariant &variant = type->decl()->variants()[*tag];
                    const std::string how = variant.shape == VariantShape::Unit    ? "'"
                                            : variant.shape == VariantShape::Tuple ? "(...)'"
                                                                                   : " { ... }'";
                    reason = "'" + written +
                             "' is a variant of this enum, and a bare name in a pattern is a "
                             "binding; write the variant qualified: 'case " +
                             type->decl()->shortName() + "::" + written + how +
                             ", or 'case _' for every other value";
                } else {
                    reason = "'" + written +
                             "' is a bare name, and a bare name in a pattern is a binding; a "
                             "match over an enum names a variant: write 'case " +
                             type->decl()->shortName() + "::<variant>', or 'case _'";
                }
            }
            diags_->of(SemanticDiag::EnumPatternMismatch)
                .atOrigin(caseNode->origin())
                .commit(written, type->toString(), reason);
            throw BuildAbortException();
        }
        const GCT::Node::EnumCase &pattern = caseNode->enumCase();
        const GCT::node_ptr_t keyNode      = tree_->caseKeyOf(caseNode);
        const bool valueKey                = keyNode != nullptr;
        std::string variantName;
        std::string display = *pattern.label;
        if (valueKey) {
            // A variant named by a compile-time key (`case E::[v](p)`, `case E::[v]`): the key
            // names the variant, the path before it the enum.
            std::optional<std::string> keyText;
            if (const std::optional<data_ptr_t> keyData = compileTimeKeyData(keyNode);
                keyData.has_value()) {
                if (std::optional<std::string> text = keyTextOfData(*keyData); text.has_value()) {
                    keyText = std::move(*text);
                } else {
                    keyText = (*keyData)->toString();
                }
            }
            if (!keyText.has_value()) {
                diags_->of(SemanticDiag::EnumVariantNameNotConstant)
                    .atOrigin(keyNode->origin())
                    .commit(
                        keyNode->type() == GCT::NodeKind::LINK   ? writtenCallName(keyNode)
                        : keyNode->type() == GCT::NodeKind::DREF ? keyNode->name()
                                                                 : std::string("expression"));
                throw BuildAbortException();
            }
            variantName = *keyText;
            display     = *pattern.label + "::[" + variantName + "]";
            // The label's path names the enum itself: a name written as the matched enum's, or
            // a type parameter the instance bound to it (`case E::[v]` in `func f::<E>`).
            const std::string &labelPath = *pattern.label;
            if (lastSegmentOf(labelPath) != lastSegmentOf(type->decl()->name())) {
                EnumType *named = enumTypeOfPrefix(labelPath);
                if (named == nullptr || named->decl() != type->decl()) {
                    diags_->of(SemanticDiag::EnumPatternMismatch)
                        .atOrigin(caseNode->origin())
                        .commit(display, type->toString(), "it is a variant of another enum");
                    throw BuildAbortException();
                }
            }
        } else {
            const auto [prefix, name] = splitQualifiedName(*pattern.label);
            if (!prefix.empty() && lastSegmentOf(prefix) != lastSegmentOf(type->decl()->name())) {
                diags_->of(SemanticDiag::EnumPatternMismatch)
                    .atOrigin(caseNode->origin())
                    .commit(*pattern.label, type->toString(), "it is a variant of another enum");
                throw BuildAbortException();
            }
            variantName = name;
        }
        const auto tag = type->decl()->findVariant(variantName);
        if (!tag.has_value()) {
            diags_->of(SemanticDiag::EnumPatternMismatch)
                .atOrigin(caseNode->origin())
                .commit(
                    display,
                    type->toString(),
                    "'" + variantName + "' is not one of its variants" +
                        (valueKey ? " (" + type->decl()->name() + " declares " +
                                        variantListOf(type->decl()) + ")"
                                  : std::string()));
            throw BuildAbortException();
        }
        const EnumVariant &variant = type->decl()->variants()[*tag];
        const bool structPattern   = caseNode->enumStructPattern();
        Arm arm{caseNode, *tag, {}};
        if (valueKey) {
            // A keyed pattern takes the whole payload as one value: it names no field, so the
            // struct shape and the per-field counts do not apply. A variant without fields
            // takes no payload or the empty tuple; a variant with fields takes one name for the
            // whole payload.
            arm.valueKey = true;
            arm.display  = display;
            if (variant.shape == VariantShape::Unit) {
                if (pattern.count > 1) {
                    diags_->of(SemanticDiag::EnumPatternMismatch)
                        .atOrigin(caseNode->origin())
                        .commit(
                            display,
                            type->toString(),
                            "the variant has no fields: write 'case " + display + "' or 'case " +
                                display + "()'");
                    throw BuildAbortException();
                }
                if (pattern.count == 1 && !pattern.bindings[0]->empty()) {
                    arm.wholeBinding = *pattern.bindings[0];
                }
            } else {
                if (pattern.count == 0) {
                    diags_->of(SemanticDiag::EnumPatternMismatch)
                        .atOrigin(caseNode->origin())
                        .commit(
                            display,
                            type->toString(),
                            "the variant has " + std::to_string(variant.fieldCount()) +
                                " field(s): write 'case " + display +
                                "(p)' to bind its whole payload");
                    throw BuildAbortException();
                }
                if (pattern.count != 1) {
                    diags_->of(SemanticDiag::EnumPatternMismatch)
                        .atOrigin(caseNode->origin())
                        .commit(
                            display,
                            type->toString(),
                            "bind the whole payload with one name: write 'case " + display +
                                "(p)'");
                    throw BuildAbortException();
                }
                if (!pattern.bindings[0]->empty()) {
                    arm.wholeBinding = *pattern.bindings[0];
                }
            }
        } else {
            if (structPattern != (variant.shape == VariantShape::Struct)) {
                diags_->of(SemanticDiag::EnumPatternMismatch)
                    .atOrigin(caseNode->origin())
                    .commit(
                        *pattern.label,
                        type->toString(),
                        variant.shape == VariantShape::Struct
                            ? "this variant's fields are named: write 'case " + variantName +
                                  " { " +
                                  [&] {
                                      std::string list;
                                      for (const std::string &field : variant.fieldNames) {
                                          if (!list.empty()) {
                                              list += ", ";
                                          }
                                          list += field;
                                      }
                                      return list;
                                  }() +
                                  " }'"
                            : "this variant's fields are in order: write 'case " + variantName +
                                  "(" +
                                  [&] {
                                      std::string list;
                                      for (size_t f = 0; f < variant.fieldCount(); ++f) {
                                          if (!list.empty()) {
                                              list += ", ";
                                          }
                                          list += "_";
                                      }
                                      return list;
                                  }() +
                                  ")'");
                throw BuildAbortException();
            }
            if (structPattern) {
                for (size_t f = 0; f < pattern.count; ++f) {
                    const std::string &fieldName = *pattern.fields[f];
                    const auto position          = variant.findField(fieldName);
                    if (!position.has_value()) {
                        diags_->of(SemanticDiag::EnumPatternMismatch)
                            .atOrigin(caseNode->origin())
                            .commit(
                                *pattern.label,
                                type->toString(),
                                "the variant has no field '" + fieldName + "'");
                        throw BuildAbortException();
                    }
                    arm.bindings.emplace_back(*position, *pattern.bindings[f]);
                }
                // A field written twice binds one position twice: the later binding was read
                // first, silently.
                for (size_t a = 0; a < arm.bindings.size(); ++a) {
                    for (size_t b = a + 1; b < arm.bindings.size(); ++b) {
                        if (arm.bindings[a].first == arm.bindings[b].first) {
                            diags_->of(SemanticDiag::EnumPatternMismatch)
                                .atOrigin(caseNode->origin())
                                .commit(
                                    *pattern.label,
                                    type->toString(),
                                    "the field '" + variant.fieldNames[arm.bindings[a].first] +
                                        "' is written twice");
                            throw BuildAbortException();
                        }
                    }
                }
            } else {
                if (pattern.count != variant.fieldCount()) {
                    diags_->of(SemanticDiag::EnumPatternMismatch)
                        .atOrigin(caseNode->origin())
                        .commit(
                            *pattern.label,
                            type->toString(),
                            "the variant has " + std::to_string(variant.fieldCount()) +
                                " field(s) and the pattern gives " + std::to_string(pattern.count) +
                                "; write each position, '_' for the one not bound");
                    throw BuildAbortException();
                }
                for (size_t f = 0; f < pattern.count; ++f) {
                    arm.bindings.emplace_back(f, *pattern.bindings[f]);
                }
            }
        }
        // A case with a guard covers nothing on its own: the value its guard refuses falls to
        // the cases written after it, so it makes the match exhaustive for no variant and is
        // no repetition of one named before it.
        const bool guardedCase = tree_->caseGuardOf(caseNode) != nullptr;
        if (!guardedCase) {
            if (covered[*tag]) {
                diags_->of(SemanticDiag::EnumVariantCaseRepeated)
                    .atOrigin(caseNode->origin())
                    .commit(variantName);
            }
            covered[*tag] = true;
        }
        arms.push_back(std::move(arm));
    }
    const bool wildcardGuarded =
        wildcard != nullptr && tree_->caseGuardOf(wildcard) != nullptr;
    if (wildcard == nullptr || wildcardGuarded) {
        std::string missing;
        for (size_t tag = 0; tag < type->variantCount(); ++tag) {
            if (!covered[tag]) {
                if (!missing.empty()) {
                    missing += ", ";
                }
                missing += "'" + type->decl()->variants()[tag].name + "'";
            }
        }
        if (!missing.empty()) {
            diags_->of(SemanticDiag::EnumMatchNotExhaustive)
                .atOrigin(gct->origin())
                .commit(type->toString(), missing);
            throw BuildAbortException();
        }
    }
    if (wildcard != nullptr) {
        // Naming every variant already covers every value: the wildcard is a case that can
        // never be taken. It stays in the graph (the request asked for it), but say so.
        bool everyVariantCovered = true;
        for (bool each : covered) {
            if (!each) {
                everyVariantCovered = false;
                break;
            }
        }
        if (everyVariantCovered) {
            diags_->of(SemanticDiag::MatchWildcardRedundant)
                .atOrigin(wildcard->origin())
                .commit(type->toString());
        }
    }

    const auto indexData = [&](size_t index) {
        return tree_->makeData(
            tt::as_shared<Data>(
                std::make_shared<PrimaryData<int64_t>>(static_cast<int64_t>(index))));
    };
    // The fields the case binds, each taken out of the value by the position of the variant the
    // case names: the variant is known here, so the type of each field is known too.
    const auto bindFields = [&](const Arm &arm) {
        if (arm.valueKey) {
            if (arm.wholeBinding.empty()) {
                return;
            }
            // The whole payload as one value: its fields are taken out by position, and packed
            // back into the payload type the variant's shape gives.
            const EnumVariant &variant = type->decl()->variants()[arm.tag];
            std::vector<node_handle_t> parts;
            Type *payload = nullptr;
            if (variant.shape == VariantShape::Unit) {
                payload = TupleType::create();
            } else if (variant.shape == VariantShape::Struct) {
                StructTypeFactory factory;
                for (size_t i = 0; i < variant.fieldCount(); ++i) {
                    Type *fieldType = type->fieldType(arm.tag, i);
                    parts.push_back(applyInternalOperator(
                        camel::core::oper::EnumField,
                        nullptr,
                        {indexData(arm.tag), indexData(i), tree_->makeDRef(name)},
                        arm.caseNode));
                    factory.add(variant.fieldNames[i], fieldType);
                }
                payload = factory.build();
            } else {
                std::vector<Type *> fieldTypes;
                for (size_t i = 0; i < variant.fieldCount(); ++i) {
                    Type *fieldType = type->fieldType(arm.tag, i);
                    parts.push_back(applyInternalOperator(
                        camel::core::oper::EnumField,
                        nullptr,
                        {indexData(arm.tag), indexData(i), tree_->makeDRef(name)},
                        arm.caseNode));
                    fieldTypes.push_back(fieldType);
                }
                payload = TupleType::create(std::move(fieldTypes));
            }
            node_handle_t whole =
                fillStaticValues(payload, parts, arm.caseNode, "gir.enum.payload");
            insertNode(arm.wholeBinding, whole);
            return;
        }
        for (const auto &[index, binding] : arm.bindings) {
            if (binding.empty()) {
                continue;
            }
            node_handle_t fieldNode = applyInternalOperator(
                camel::core::oper::EnumField,
                nullptr,
                {indexData(arm.tag), indexData(index), tree_->makeDRef(name)},
                arm.caseNode);
            insertNode(binding, fieldNode);
        }
    };
    // What a case runs is the CASE's **only child**: the arm's body EXEC
    // (`*gCaseNode << caseExprNode`, gct/builder_expr.cpp), not the CASE. Every reader below
    // hands that body to `visitBodyNode`, which asks it for `operands` and `synced` -- accessors
    // of an EXEC -- so a CASE reaches them and, in a Debug build, is refused there
    // (gct/node.h, `kind_ == expected`). A `case p when c` guard is kept beside the CASE
    // (`Tree::caseGuardOf`) and is not one of the children, so the body is child 0 in every
    // shape this match takes.
    const auto bodyOf = [](const GCT::node_ptr_t &caseNode) { return caseNode->at(0); };
    // The arm that runs when no case names the value: the wildcard the program wrote, or,
    // when it wrote every variant, an arm that cannot be reached. The second is needed all
    // the same: the branch it ends offers the join one value of the arms' type.
    std::function<arm_ptr_t()> defaultArm = [&]() -> arm_ptr_t {
        if (wildcard != nullptr) {
            const GCT::node_ptr_t body = bodyOf(wildcard);
            return buildArm(body, [&] { return visitBodyNode(body); });
        }
        const Arm &last = arms.back();
        return buildArm(last.caseNode, [&] {
            bindFields(last);
            return visitBodyNode(bodyOf(last.caseNode));
        });
    };

    // A case with a guard is taken only where its guard holds, and a value the guard refuses
    // falls to the cases written after it. The chain
    // of tag tests cannot say that: its false arm is the tag test of the next case, and a guard
    // fails inside the arm the tag test entered. So the cases become one decision list, whose
    // steps test the tag and, where it holds, the guard of the case, and the names the pattern
    // binds are taken out where the tag test holds (the variant is known there).
    if (hasGuardedCase(gct, 1) || wildcardGuarded) {
        std::vector<CaseStep> steps;
        for (const Arm &arm : arms) {
            CaseStep caseStep;
            caseStep.condition = applyInternalOperator(
                "__eq__",
                nullptr,
                {tree_->makeDRef(tagName), indexData(arm.tag)},
                arm.caseNode,
                &tagCompareTypes);
            caseStep.exec  = bodyOf(arm.caseNode);
            caseStep.guard = tree_->caseGuardOf(arm.caseNode);
            caseStep.bind  = [&bindFields, arm] { bindFields(arm); };
            steps.push_back(std::move(caseStep));
        }
        if (wildcard != nullptr) {
            // `case _`, guarded or not: it tests no tag. A guarded one leaves the value to the
            // cases written after it when its guard does not hold, and it ends the list only
            // when it has no guard.
            CaseStep caseStep;
            caseStep.exec  = bodyOf(wildcard);
            caseStep.guard = tree_->caseGuardOf(wildcard);
            caseStep.bind  = [] {};
            steps.push_back(std::move(caseStep));
        }
        return buildCaseChain(steps, gct);
    }

    // Every case of the value is one test of the tag: `tag == k`, an ordinary comparison,
    // whose true arm is the body of that case and whose false arm is the test of the next.
    // A branch on a boolean has no With inputs, so the case values of the GCT (variant
    // names) never reach a node.
    std::function<node_handle_t(size_t)> branchAt = [&](size_t k) -> node_handle_t {
        const Arm &arm          = arms[k];
        node_handle_t condition = applyInternalOperator(
            "__eq__",
            nullptr,
            {tree_->makeDRef(tagName), indexData(arm.tag)},
            arm.caseNode,
            &tagCompareTypes);
        std::vector<arm_ptr_t> two(2);
        two[0] = buildArm(arm.caseNode, [&] {
            bindFields(arm);
            return visitBodyNode(bodyOf(arm.caseNode));
        });
        if (k + 1 < arms.size()) {
            const GCT::node_ptr_t next = arms[k + 1].caseNode;
            two[1]                     = buildArm(next, [&] { return branchAt(k + 1); });
        } else {
            two[1] = defaultArm();
        }
        return buildBranch(gct, condition, &two);
    };
    if (arms.empty()) {
        // `match e { case _ => ... }`: nothing is tested; the only arm is the value. The
        // branch has one arm and no case value, so the arm the runtime chooses is that one.
        node_handle_t always = staticBool(true, gct);
        std::vector<arm_ptr_t> one(1);
        const GCT::node_ptr_t body = bodyOf(wildcard);
        one[0] = buildArm(body, [&] { return visitBodyNode(body); });
        return buildBranch(gct, always, &one);
    }
    return branchAt(0);
}

} // namespace camel::compile::gir
