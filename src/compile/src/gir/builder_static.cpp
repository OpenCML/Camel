// Copyright (c) the OpenCML Organization
// SPDX-License-Identifier: MIT

/*
 * `match type` (design principles 7.5 step 1): the subject is a type known
 * after instantiation, and only the case its shape selects is built. The selected body is
 * straight-line code in the current graph: no branch node, no region, nothing left of the
 * cases that are not selected.
 */

#include "builder.h"
#include "builder_helpers.h"
#include "builder_support.h"

#include "../typecheck/field_tags.h"
#include "../typecheck/loop_types.h"

#include "camel/core/data/base.h"
#include "camel/core/data/composite/array.h"
#include "camel/core/data/composite/struct.h"
#include "camel/core/data/primary.h"
#include "camel/core/data/ref.h"
#include "camel/core/error/diagnostics/messages/semantic.h"
#include "camel/core/node_attrs.h"
#include "camel/core/operator_names.h"
#include "camel/core/rtdata/struct.h"
#include "camel/core/rtdata/tuple.h"
#include "camel/core/type/composite/array.h"
#include "camel/core/type/composite/struct.h"
#include "camel/core/type/composite/tuple.h"
#include "camel/core/type/enum.h"
#include "camel/core/type/text.h"
#include "camel/core/type/tree.h"
#include "camel/core/type/typecall.h"
#include "camel/execute/limits.h"
#include "camel/parse/ast/type_case_words.h"
#include "camel/utils/scope.h"

#include <charconv>
#include <map>
#include <numeric>

#define DEBUG_LEVEL -1

namespace camel::compile::gir {

using StaticSequence = camel::compile::const_eval::StaticSequence;
using namespace camel::core::data;
using namespace camel::core::type;
using camel::compile::typecheck::loop_types::arrayOf;
using camel::compile::typecheck::loop_types::staticMemberCount;
using camel::compile::typecheck::loop_types::staticMemberName;
using camel::compile::typecheck::loop_types::staticMemberType;

namespace {

/// The decimal text of an integer constant of any width: the digits a static key or a sequence
/// element name reads (`PrimaryData::toString` is the fallback for the rest).
std::string integerTextOf(const data_ptr_t &data) {
    switch (data->type()->code()) {
    case TypeCode::Int8:
        return std::to_string(
            static_cast<int>(std::dynamic_pointer_cast<PrimaryData<int8_t>>(data)->data()));
    case TypeCode::Int16:
        return std::to_string(
            static_cast<int>(std::dynamic_pointer_cast<PrimaryData<int16_t>>(data)->data()));
    case TypeCode::Int32:
        return std::to_string(std::dynamic_pointer_cast<PrimaryData<int32_t>>(data)->data());
    case TypeCode::Int64:
        return std::to_string(std::dynamic_pointer_cast<PrimaryData<int64_t>>(data)->data());
    case TypeCode::UInt8:
        return std::to_string(
            static_cast<unsigned>(std::dynamic_pointer_cast<PrimaryData<uint8_t>>(data)->data()));
    case TypeCode::UInt16:
        return std::to_string(
            static_cast<unsigned>(std::dynamic_pointer_cast<PrimaryData<uint16_t>>(data)->data()));
    case TypeCode::UInt32:
        return std::to_string(std::dynamic_pointer_cast<PrimaryData<uint32_t>>(data)->data());
    case TypeCode::UInt64:
        return std::to_string(std::dynamic_pointer_cast<PrimaryData<uint64_t>>(data)->data());
    default:
        return {};
    }
}

/// The text a round's value is known by when the body uses it as the key of a `t.[…]`: the
/// digits of an integer or the characters of a string, the two renderings the static access
/// reads a key back with. Anything else (a float element, say) is named by its own text, which
/// is not a key any structure has: the round is still a value the body can compute with.
std::string sequenceElementName(const data_ptr_t &data) {
    if (data == nullptr) {
        return "?";
    }
    if (auto text = std::dynamic_pointer_cast<StringData>(data)) {
        return text->data();
    }
    if (data->type() != nullptr && camel::core::type::isIntegerScalar(data->type()->code())) {
        return integerTextOf(data);
    }
    return data->toString();
}

std::string typePatternText(const GCT::node_ptr_t &caseNode) {
    const uint16_t patterns = caseNode->typeCasePatterns();
    std::string text;
    // The shape words are the table the syntax tree builder reads (type_case_words.h).
    for (const camel::parse::ast::TypeCaseWord &entry : camel::parse::ast::kTypeCaseWords) {
        const auto kind = static_cast<GCT::TypeCaseKind>(entry.kind);
        if ((patterns & GCT::typeCaseBit(kind)) == 0) {
            continue;
        }
        if (!text.empty()) {
            text += " | ";
        }
        text += entry.word;
    }
    // A tag pattern is written the way the program writes it, `#leaf`: it is not one of the shape
    // words and has no place in that table.
    for (size_t i = 0; i < caseNode->typeCaseTagCount(); ++i) {
        if (!text.empty()) {
            text += " | ";
        }
        text += "#" + caseNode->typeCaseTagAt(i);
    }
    for (size_t i = 0; i < caseNode->typeCaseTypeCount(); ++i) {
        if (!text.empty()) {
            text += " | ";
        }
        text += caseNode->typeCaseTypeAt(i)->toString();
    }
    return text.empty() ? std::string("(none)") : text;
}

/// Whether two types have the same shape (design principles 7.5): the same kind, the same number
/// of members and, for a struct, the same field names in the same order. A same-shape
/// comprehension takes the field names and the kind from the type written as its head, and its
/// member types from the rounds' values, so a head whose member types are other than the walked
/// type's (`Tangent<T>` around the `T` the generator walks) is the same shape as long as those
/// agree.
bool sameShapeAs(const Type *head, const Type *walked) {
    if (head == walked) {
        return true;
    }
    if (head == nullptr || walked == nullptr || head->code() != walked->code() ||
        !tree::isInternal(head) || !tree::isInternal(walked)) {
        return false;
    }
    const auto members    = tree::arity(head);
    const auto otherShape = tree::arity(walked);
    // The empty answer is the answer to the question this function asks: two types that are not
    // both structs or ordinary tuples do not have the same shape. (`isInternal` above has already
    // refused those, so the branch is the function's own "no", not a case it skips.)
    if (!members || !otherShape || *members != *otherShape) {
        return false;
    }
    for (size_t i = 0; i < *members; ++i) {
        if (tree::childName(head, i) != tree::childName(walked, i)) {
            return false;
        }
    }
    return true;
}

} // namespace

void Builder::resolveStaticBodyNames(const GCT::node_ptr_t &body) {
    std::vector<std::unordered_set<std::string>> locals;
    walkStaticBodyNames(body, locals);
}

void Builder::insertParameterNames(
    const GCT::node_ptr_t &func, const FunctionType *signature,
    std::unordered_set<std::string> &into) {
    if (signature != nullptr) {
        for (size_t i = 0; i < signature->argNamesCount(); ++i) {
            const std::string_view arg = signature->argNameAt(i);
            if (!arg.empty() && arg != GCT::kDiscardName) {
                into.insert(std::string(arg));
            }
        }
    }
    if (func == nullptr) {
        return;
    }
    // A parameter written as a tuple pattern is one value whose elements the body reads by name.
    if (const auto *tuples = GCT::Tree::of(func)->tupleParamsOf(func)) {
        for (const GCT::Tree::TupleParamBinding &tupleParam : *tuples) {
            for (const std::string &name : tupleParam.names) {
                if (!name.empty() && name != GCT::kDiscardName) {
                    into.insert(name);
                }
            }
        }
    }
}

void Builder::resolveGenericTemplateNames(const generic_template_ptr_t &tmpl) {
    if (tmpl == nullptr || tmpl->func == nullptr || tmpl->func->size() < 2) {
        return;
    }
    std::vector<std::unordered_set<std::string>> locals;
    // Every parameter of the declaration is a name its body may read: the `with` parameters and
    // the `constas` values among them, and the rest parameter's name. What their types are is not
    // read here; only the names are.
    locals.emplace_back();
    insertParameterNames(tmpl->func, tmpl->funcType, locals.back());
    // The type parameters of the head are names of the body too: `T(x)` converts to the type `T`
    // is bound to at each instance (resolveDRefNode).
    for (const std::string &param : tmpl->headParams) {
        locals.back().insert(param);
    }
    std::vector<std::string> variables;
    GCT::collectTypeVarsWithoutPlaceholders(tmpl->funcType, variables);
    for (const std::string &variable : variables) {
        locals.back().insert(variable);
    }
    walkStaticBodyNames(tmpl->func->at(1), locals, true);
    // A `when` clause is not a body: it belongs to the condition evaluator, which already answers
    // the declaration-site half of it for a function that is not generic, where it is written
    // (visitFuncNode). The same half is answered here, so that it does not wait for an
    // instantiation either: a name the declaration does not make visible, a predicate of a module
    // that is not imported (and the module that declares it is named), two imports of one name, a
    // name that is not a compile-time predicate, a condition that is not a bool, a condition that
    // is not a compile-time expression.
    //
    // Whether the condition *holds* stays the instantiation's question, and so does a query on a
    // type parameter: at the declaration the parameter is open, and only the instance knows what
    // it stands for (`WhenTypeQueryNotConcrete`, cases/compile/when/open_type.cml).
    if (const auto *when = GCT::Tree::of(tmpl->func)->whenOf(tmpl->func)) {
        const WhenResult early =
            evaluateWhenCondition(when->condition, tmpl->funcType, {}, {}, tmpl);
        switch (early.outcome) {
        case WhenOutcome::UnknownName:
        case WhenOutcome::NotImported:
        case WhenOutcome::NotCompileTime:
        case WhenOutcome::PredicateAmbiguous:
        case WhenOutcome::NotBool:
        case WhenOutcome::NotEvaluable:
            reportWhenProblem(early, tmpl->func->name(), when->condition);
            break;
        default:
            break;
        }
    }
}

bool Builder::moduleSourceDeclares(const std::string &written) {
    ModuleUnit *unit = currentModuleUnit();
    if (unit == nullptr || unit->tree == nullptr) {
        return false;
    }
    if (!unit->sourceNamesRead) {
        // Read once: every name any node of the module's source carries.
        unit->sourceNamesRead      = true;
        const GCT::node_ptr_t root = unit->tree->root();
        std::vector<GCT::node_ptr_t> pending{root};
        while (!pending.empty()) {
            const GCT::node_ptr_t node = pending.back();
            pending.pop_back();
            if (node == nullptr) {
                continue;
            }
            switch (node->type()) {
            // Only the kinds whose `name()` is a name (gct/node.h): a VARI binds the NREFs that
            // are its children, and those are collected on their own.
            case GCT::NodeKind::FUNC:
            case GCT::NodeKind::DECL:
            case GCT::NodeKind::NREF:
                if (!node->name().empty()) {
                    unit->sourceNames.insert(node->name());
                }
                break;
            default:
                break;
            }
            for (size_t i = 0; i < node->size(); ++i) {
                pending.push_back(node->at(i));
            }
        }
    }
    return unit->sourceNames.contains(written) ||
           unit->sourceNames.contains(moduleLevelName(written));
}

void Builder::walkStaticBodyNames(
    const GCT::node_ptr_t &node, std::vector<std::unordered_set<std::string>> &locals,
    bool intoFunctions) {
    if (!node) {
        return;
    }
    switch (node->type()) {
    case GCT::NodeKind::FUNC: {
        if (!intoFunctions) {
            // A function written in a case that is not selected is read when it is built. Its
            // parameters and body are a scope of their own; names here would not resolve against
            // the scopes around it.
            return;
        }
        // The declaration-site check of a generic template reads into the functions written in
        // its body (a lambda, a function of the body): their own parameters bind and the names
        // around them stay visible, exactly as they are when the body is built.
        locals.emplace_back();
        if (node->size() > 0 && node->at(0)->type() == GCT::NodeKind::TYPE &&
            node->at(0)->dataType() != nullptr &&
            node->at(0)->dataType()->code() == TypeCode::Function) {
            insertParameterNames(
                node,
                tt::as_ptr<FunctionType>(node->at(0)->dataType()),
                locals.back());
        }
        // A headed block's body reads the module its head named, and this walk reads the body
        // before any build does: the same module is in force for the names written in it, so a
        // name of that module is not a name this body may not read (design 15.1).
        const camel::core::module::module_ptr_t headModule =
            GCT::Tree::of(node)->blockHeadModuleOf(node);
        if (headModule != nullptr) {
            staticBodyHeadModules_.push_back(headModule);
        }
        if (node->size() > 1) {
            walkStaticBodyNames(node->at(1), locals, true);
        }
        if (headModule != nullptr) {
            staticBodyHeadModules_.pop_back();
        }
        locals.pop_back();
        return;
    }
    case GCT::NodeKind::DECL:
        // A declaration read ahead of its use: the body is elsewhere, and the signature's types
        // are read where the declaration is.
        return;
    case GCT::NodeKind::EXEC: {
        locals.emplace_back();
        for (size_t i = 0; i < node->size(); ++i) {
            walkStaticBodyNames(node->at(i), locals, intoFunctions);
        }
        locals.pop_back();
        return;
    }
    case GCT::NodeKind::NREF:
        for (size_t i = 0; i < node->size(); ++i) {
            walkStaticBodyNames(node->at(i), locals, intoFunctions);
        }
        if (!locals.empty() && !node->name().empty() && node->name() != GCT::kDiscardName) {
            locals.back().insert(node->name());
        }
        return;
    case GCT::NodeKind::VARI:
        // A VARI node carries no name of its own: the names it binds are the NREFs that are its
        // children (`var x = 1`, name_table.cpp collectTopLevelBoundNames), and the NREF case
        // above binds each of them. `name()` is not a VARI's to read (gct/node.h).
        for (size_t i = 0; i < node->size(); ++i) {
            walkStaticBodyNames(node->at(i), locals, intoFunctions);
        }
        return;
    case GCT::NodeKind::DREF: {
        bool found = false;
        for (auto it = locals.rbegin(); it != locals.rend() && !found; ++it) {
            found = it->contains(node->name());
        }
        // The rest parameter and the `constas` values of the instance being expanded are
        // compile-time names, not nodes of a scope: a case that is not selected must still see
        // them, or the unselected case of a `match type` would resolve differently from the
        // selected one (step 13 writes `tree_map` this way).
        if (!found && restBindingNamed(node->name()) != nullptr) {
            found = true;
        }
        // The value an arrow hands to the call it names (`$passed`, design principles 3.6) is the
        // arrow's own name, bound where the arrow is built and not by the source: a body read
        // ahead of its instance has nothing to look it up in, and the call it stands in is what
        // receives it.
        if (!found && node->name() == GCT::kPassedValueName) {
            found = true;
        }
        if (!found && staticValueNamed(node->name()).has_value()) {
            found = true;
        }
        // A type variable the instance binds is read as the conversion of its type (`T(x)`,
        // resolveDRefNode): a case that is not selected must see it as the selected one does.
        if (!found && camel::core::type::findTypeBinding(typeBindings_, node->name()) != nullptr) {
            found = true;
        }
        // The declaration-site check of a generic template is the one caller that reads a body
        // no instance has built, so a name a declaration of the module gives later in the source
        // is not a misspelling there: the module is one scope and the top level is built by
        // dependency, not in written order. Every other caller (an unselected case of
        // `match type`) keeps the stricter reading it was written with.
        if (!found && intoFunctions && moduleSourceDeclares(node->name())) {
            found = true;
        }
        // An operator the compiler named by id (the root and the draft of a headed block) is no name
        // of any scope: it is found from the id, so it needs no declaration in one.
        if (!found && GCT::Tree::of(node)->operRefOf(node).has_value()) {
            found = true;
        }
        // The name may be one the module a headed block's head named exports: that module is a
        // layer of the body being read, and the innermost head answers first, as it does in the
        // value chain of the build (name_layers.h, row `BlockHead`).
        for (auto head = staticBodyHeadModules_.rbegin();
             !found && head != staticBodyHeadModules_.rend();
             ++head) {
            if (*head == nullptr || program_->exports_ == nullptr) {
                continue;
            }
            const auto entity = program_->exports_->exportedEntity(**head, Reference(node->name()));
            found             = entity.has_value() && !entity->isTag();
        }
        if (!found && !valueNameExists(node->name(), node)) {
            diags_->of(SemanticDiag::UnresolvedReference)
                .atOrigin(node->origin())
                .commit(node->name());
            throw BuildAbortException();
        }
        return;
    }
    case GCT::NodeKind::SFOR: {
        // The field name and its tags are values bound in the body only. The type name `F` is not
        // a value, so a use of it in a value position stays unresolved, as it should. `_` (the
        // wildcard of `match`) binds nothing, so a use of it stays unresolved too.
        locals.emplace_back();
        const std::string &valueName = node->staticForValueName();
        if (!valueName.empty() && valueName != GCT::kDiscardName) {
            locals.back().insert(valueName);
        }
        const std::string &tagsName = node->staticForTagsName();
        if (!tagsName.empty() && tagsName != GCT::kDiscardName) {
            locals.back().insert(tagsName);
        }
        walkStaticBodyNames(node->staticForBody(), locals, intoFunctions);
        locals.pop_back();
        return;
    }
    case GCT::NodeKind::SLOOP: {
        // The first values are outside the names of the head; the field name, its tags and the
        // state names are bound in the body only (as for a run-time loop).
        for (size_t j = 0; j < node->staticLoopStateCount(); ++j) {
            walkStaticBodyNames(node->staticLoopInitial(j), locals, intoFunctions);
        }
        locals.emplace_back();
        const std::string &valueName = node->staticLoopValueName();
        if (valueName != GCT::kDiscardName) {
            locals.back().insert(valueName);
        }
        const std::string &tagsName = node->staticLoopTagsName();
        if (!tagsName.empty() && tagsName != GCT::kDiscardName) {
            locals.back().insert(tagsName);
        }
        for (size_t j = 0; j < node->staticLoopStateCount(); ++j) {
            locals.back().insert(node->staticLoopStateName(j));
        }
        walkStaticBodyNames(node->staticLoopBody(), locals, intoFunctions);
        locals.pop_back();
        return;
    }
    case GCT::NodeKind::CASE: {
        // The pattern binds its names in the arm's body only: `case v`, `case error e`,
        // `case Shape::Rect { w, h }` (design principles 7.3). A `case` written as a value
        // (`case 1`) binds nothing, and the value it compares is read outside the bindings.
        const GCT::CaseType pattern = node->caseType();
        const size_t bodyAt =
            pattern == GCT::CaseType::Value && node->size() > 1 ? size_t(1) : size_t(0);
        for (size_t i = 0; i < bodyAt; ++i) {
            walkStaticBodyNames(node->at(i), locals, intoFunctions);
        }
        locals.emplace_back();
        if (pattern == GCT::CaseType::Bind || pattern == GCT::CaseType::Error) {
            const std::string &bound = node->binding();
            if (!bound.empty() && bound != GCT::kDiscardName) {
                locals.back().insert(bound);
            }
        } else if (pattern == GCT::CaseType::Enum) {
            const GCT::Node::EnumCase &variant = node->enumCase();
            for (size_t i = 0; i < variant.count; ++i) {
                const std::string *bound = variant.bindings[i];
                if (bound != nullptr && !bound->empty() && *bound != GCT::kDiscardName) {
                    locals.back().insert(*bound);
                }
            }
        }
        for (size_t i = bodyAt; i < node->size(); ++i) {
            walkStaticBodyNames(node->at(i), locals, intoFunctions);
        }
        locals.pop_back();
        return;
    }
    case GCT::NodeKind::LOOP: {
        // `loop s1 = a1, ... (for x in xs)? (while c)? do b`: the first values and the sequence
        // are read where the loop is, the condition sees the state's names, and the body sees
        // the state's names and the element (design principles 4.3).
        const size_t states = node->loopStateCount();
        for (size_t j = 0; j < states; ++j) {
            walkStaticBodyNames(node->loopInitial(j), locals, intoFunctions);
        }
        if (const GCT::node_ptr_t sequence = node->loopSequence()) {
            walkStaticBodyNames(sequence, locals, intoFunctions);
        }
        locals.emplace_back();
        for (size_t j = 0; j < states; ++j) {
            const std::string &state = node->loopStateName(j);
            if (!state.empty() && state != GCT::kDiscardName) {
                locals.back().insert(state);
            }
        }
        if (camel::core::loopHasIterable(node->loopKind())) {
            for (size_t i = 0; i < node->loopElementCount(); ++i) {
                const std::string &element = node->loopElementName(i);
                if (!element.empty() && element != GCT::kDiscardName) {
                    locals.back().insert(element);
                }
            }
        }
        if (const GCT::node_ptr_t condition = node->loopCondition()) {
            walkStaticBodyNames(condition, locals, intoFunctions);
        }
        walkStaticBodyNames(node->loopBody(), locals, intoFunctions);
        locals.pop_back();
        return;
    }
    case GCT::NodeKind::COMPREHENSION:
    case GCT::NodeKind::EACH: {
        // The space is read where the repetition is; the element is bound in the condition and in
        // the body, and nothing else is (an EACH has no state and no index name of its own).
        walkStaticBodyNames(node->eachSpace(), locals, intoFunctions);
        locals.emplace_back();
        for (size_t i = 0; i < node->eachNameCount(); ++i) {
            const std::string &element = node->eachElementName(i);
            if (!element.empty() && element != GCT::kDiscardName) {
                locals.back().insert(element);
            }
        }
        if (const GCT::node_ptr_t condition = node->eachCondition()) {
            walkStaticBodyNames(condition, locals, intoFunctions);
        }
        walkStaticBodyNames(node->eachBody(), locals, intoFunctions);
        locals.pop_back();
        return;
    }
    default:
        for (size_t i = 0; i < node->size(); ++i) {
            walkStaticBodyNames(node->at(i), locals, intoFunctions);
        }
        return;
    }
}

bool Builder::typeCaseMatches(Type *subject, const GCT::node_ptr_t &caseNode) {
    const uint16_t patterns = caseNode->typeCasePatterns();
    const bool isStruct     = subject->code() == TypeCode::Struct;
    const bool isTuple      = subject->code() == TypeCode::Tuple && tree::isInternal(subject);
    if ((patterns & typeCaseBit(GCT::TypeCaseKind::Wildcard)) != 0) {
        return true;
    }
    if ((patterns & extraTypeShapes(subject)) != 0) {
        return true;
    }
    if (isStruct && (patterns & typeCaseBit(GCT::TypeCaseKind::Struct)) != 0) {
        return true;
    }
    if (isTuple && (patterns & typeCaseBit(GCT::TypeCaseKind::Tuple)) != 0) {
        return true;
    }
    // A tag pattern selects the types whose declaration carries the tag (design principles 9.2),
    // and the fact is read where that declaration is written.
    for (size_t i = 0; i < caseNode->typeCaseTagCount(); ++i) {
        const std::optional<camel::core::tag::TagId> tagId = tagNamed(caseNode->typeCaseTagAt(i));
        if (tagId.has_value() && typeCarriesTag(subject, *tagId)) {
            return true;
        }
    }
    // An identity pattern is exact -- `case float` does not select `int`, `case f32` does
    // not select `f64` -- except for an open-rank array: `T[..]` selects an array of any
    // rank, the zero rank included, so long as the element types are the same.
    // The pattern's type variables have the bindings of the instance being built, so `case T`
    // selects exactly the type `T` was bound to. A pattern that is still open is reported by
    // visitTypeMatchNode before any case is selected.
    for (size_t i = 0; i < caseNode->typeCaseTypeCount(); ++i) {
        Type *pattern = boundType(caseNode->typeCaseTypeAt(i));
        if (pattern == nullptr || containsTypeVar(pattern)) {
            continue;
        }
        if (pattern->openRank()) {
            // Rank zero is the element itself (design principles: an array of rank zero is
            // that element, and there is no separate rank-zero array in the types).
            auto *want = static_cast<ArrayType *>(pattern);
            if (typeEquals(subject, want->elemType())) {
                return true;
            }
            if (subject->code() == TypeCode::Array) {
                auto *have = static_cast<ArrayType *>(subject);
                if (typeEquals(have->elemType(), want->elemType())) {
                    return true;
                }
            }
            continue;
        }
        // `T[?]` states one dimension and says nothing about its length: the pattern asks for a
        // rank-one array of the same element type, whatever that length turns out to be. The
        // extent is compared as a form, and only `Unknown` means "any length": a constant
        // (`T[3]`) stays exact through the `typeEquals` below, and a dimension name (`T[n]`) is
        // a `Linear` form over names, not `Unknown`, so it stays exact too.
        if (pattern->code() == TypeCode::Array) {
            auto *want = static_cast<ArrayType *>(pattern);
            if (!want->anyRank() && want->rank() == 1 && want->extents()[0].isUnknown() &&
                subject->code() == TypeCode::Array) {
                auto *have = static_cast<ArrayType *>(subject);
                if (!have->anyRank() && have->rank() == 1 &&
                    typeEquals(have->elemType(), want->elemType())) {
                    return true;
                }
            }
        }
        if (typeEquals(subject, pattern)) {
            return true;
        }
    }
    return false;
}

node_handle_t Builder::visitTypeMatchNode(const GCT::node_ptr_t &gct) {
    ENTER("TMTCH");
    GUARD(gct->size() >= 2, "A match type has a subject type and cases.");
    Type *subject = resolveTypeNode(gct->at(0)->dataType(), gct->at(0));
    if (subject == nullptr || subject->code() == TypeCode::TypeVar || containsTypeVar(subject)) {
        diags_->of(SemanticDiag::StaticTypeNotConcrete)
            .atOrigin(gct->origin())
            .commit(subject == nullptr ? std::string("unknown") : subject->toString());
        throw BuildAbortException();
    }
    if (staticDepth_ >= kMaxStaticMatchDepth) {
        diags_->of(SemanticDiag::StaticMatchTooDeep)
            .atOrigin(gct->origin())
            .commit(std::to_string(staticDepth_));
        throw BuildAbortException();
    }
    ++staticDepth_;

    const auto restoreDepth = [&] { --staticDepth_; };

    try {
        const size_t caseCount = gct->size() - 1;
        // A case node belongs to the module that wrote the `match type`: in the body of a generic
        // function of another module the tree being built (`tree_`) is the caller's, and its case
        // table does not hold the case. Every case query is on the case's own tree
        // (`GCT::Tree::of`), the one the case's guard was written in (design principles 6.4).
        const GCT::Tree *const caseTree = GCT::Tree::of(gct);
        // The arm the checker selected, where it could read the subject and the value of every
        // guard: the builder builds that arm and decides nothing about the guard itself (design
        // principles 7.5). A round with no entry was left open (an open subject, a guard the
        // checker cannot read) and the selection below is made here, as it is for a case no round
        // records.
        GCT::node_ptr_t recorded = nullptr;
        if (const GCT::TypedTree::TypedNode *record = typedRecordOf(gct); record != nullptr) {
            if (const auto found = record->typeMatchRoundCases.find(sharedRoundPath());
                found != record->typeMatchRoundCases.end()) {
                recorded = found->second;
            }
        }
        for (size_t i = 0; i < caseCount; ++i) {
            const auto &caseNode = gct->at(i + 1);
            GUARD(caseNode->type() == GCT::NodeKind::TCASE, "A case of match type is a TCASE.");
            const uint16_t patterns = caseNode->typeCasePatterns();
            // A guarded `_` selects the types its predicate holds for, not every type, so a case
            // written after it is reachable (design principles 7.5). A tag pattern selects nothing
            // of the sort: it selects the types a declaration marked, so a case after it may
            // still be needed.
            const bool guarded = caseTree->caseGuardOf(caseNode) != nullptr;
            const bool catchesAll =
                !guarded && (patterns & typeCaseBit(GCT::TypeCaseKind::Wildcard)) != 0;
            if (catchesAll && i + 1 < caseCount) {
                diags_->of(SemanticDiag::StaticMatchUnreachableCase)
                    .atOrigin(caseNode->origin())
                    .commit(typePatternText(caseNode));
                throw BuildAbortException();
            }
            // A tag pattern selects the types whose declaration carries the tag, so each name has
            // to name a tag this module declares or imports (design principles 9.2). The name is
            // kept as written until here: the module tree builds types without resolving imports.
            for (size_t k = 0; k < caseNode->typeCaseTagCount(); ++k) {
                const std::string &tag = caseNode->typeCaseTagAt(k);
                if (!tagNamed(tag).has_value()) {
                    diags_->of(SemanticDiag::TagUndeclared)
                        .atOrigin(caseNode->origin())
                        .commit(tag);
                    throw BuildAbortException();
                }
            }
            // An identity pattern must name a type by the time the case is selected: a type
            // variable of the pattern that the instance does not bind cannot match anything.
            std::vector<Type *> earlier;
            uint16_t earlierShapes = 0;
            for (size_t j = 0; j < i; ++j) {
                const auto &other = gct->at(j + 1);
                if (caseTree->caseGuardOf(other) != nullptr) {
                    // A guarded case selects nothing out of the pattern alone: it is not what keeps
                    // this one from being reached.
                    continue;
                }
                for (size_t k = 0; k < other->typeCaseTypeCount(); ++k) {
                    earlier.push_back(other->typeCaseTypeAt(k));
                }
                earlierShapes |= other->typeCasePatterns();
                if ((other->typeCasePatterns() & typeCaseBit(GCT::TypeCaseKind::Wildcard)) != 0) {
                    earlier.clear(); // every type is selected before this case
                }
            }
            for (size_t k = 0; k < caseNode->typeCaseTypeCount(); ++k) {
                Type *written = caseNode->typeCaseTypeAt(k);
                Type *pattern = boundType(written);
                if (pattern == nullptr) {
                    continue;
                }
                if (containsTypeVar(pattern)) {
                    diags_->of(SemanticDiag::StaticMatchPatternCannotMatch)
                        .atOrigin(caseNode->origin())
                        .commit(
                            pattern->toString(),
                            "a type variable of the pattern is not bound here");
                    throw BuildAbortException();
                }
                // A shape an earlier case selects covers whole families: `case struct` before
                // `case Point` makes the latter dead.
                const bool isStruct = pattern->code() == TypeCode::Struct;
                const bool isTuple =
                    pattern->code() == TypeCode::Tuple && tree::isInternal(pattern);
                const bool coveredByShape =
                    (earlierShapes & extraTypeShapes(pattern)) != 0 ||
                    (isStruct && (earlierShapes & typeCaseBit(GCT::TypeCaseKind::Struct)) != 0) ||
                    (isTuple && (earlierShapes & typeCaseBit(GCT::TypeCaseKind::Tuple)) != 0);
                if (coveredByShape) {
                    diags_->of(SemanticDiag::StaticMatchPatternCannotMatch)
                        .atOrigin(caseNode->origin())
                        .commit(
                            pattern->toString(),
                            "an earlier case selects every type of this shape");
                    throw BuildAbortException();
                }
                for (Type *before : earlier) {
                    Type *bound = boundType(before);
                    if (bound == nullptr || containsTypeVar(bound)) {
                        continue;
                    }
                    if (typeEquals(pattern, bound)) {
                        // The type is selected by an earlier case, which is written before
                        // this one: no subject can reach this pattern.
                        diags_->of(SemanticDiag::StaticMatchPatternCannotMatch)
                            .atOrigin(caseNode->origin())
                            .commit(
                                pattern->toString(),
                                "an earlier case already selects this type");
                        throw BuildAbortException();
                    }
                }
            }
        }

        GCT::node_ptr_t selected = nullptr;
        size_t selectedIndex     = 0;
        if (recorded != nullptr) {
            for (size_t i = 0; i < caseCount; ++i) {
                if (gct->at(i + 1) == recorded) {
                    selected      = recorded;
                    selectedIndex = i;
                    break;
                }
            }
            // A record that names no case of this match selects nothing here: the selection below
            // reads the cases themselves.
            if (selected == nullptr) {
                recorded = nullptr;
            }
        }
        for (size_t i = 0; selected == nullptr && i < caseCount; ++i) {
            const auto &caseNode = gct->at(i + 1);
            if (!typeCaseMatches(subject, caseNode)) {
                continue;
            }
            // The guard of the case is a Camel predicate, read here with the type arguments of the
            // instance bound, because the checker left the selection open. A case whose guard does
            // not hold sends the subject on to the case written after it, exactly as the guard of
            // a value `match` does (design principles 7.5); a predicate that cannot be read here
            // is reported as the defect it is, rather than as a type no case selects.
            const GCT::node_ptr_t guardNode = caseTree->caseGuardOf(caseNode);
            if (guardNode == nullptr) {
                selected      = caseNode;
                selectedIndex = i;
                break;
            }
            const WhenResult answer = evaluateGuardNode(guardNode, nullptr, typeBindings_);
            if (answer.holds()) {
                selected      = caseNode;
                selectedIndex = i;
                break;
            }
            if (!answer.fails()) {
                reportWhenProblem(answer, "match type " + subject->toString(), guardNode);
            }
        }
        if (selected == nullptr) {
            diags_->of(SemanticDiag::StaticMatchNotExhaustive)
                .atOrigin(gct->origin())
                .commit(subject->toString());
            throw BuildAbortException();
        }

        // A case that is not selected is not built and its types are not checked, but its
        // names are still resolved (Q10): a misspelling must not wait for the instantiation
        // that happens to select it.
        for (size_t i = 0; i < caseCount; ++i) {
            const auto &caseNode = gct->at(i + 1);
            if (caseNode != selected) {
                resolveStaticBodyNames(caseNode->at(0));
            }
        }

        // A `return` in the selected body gives the value of the match, not of the function
        // around it. The body is otherwise built as any block, in the current graph.
        StaticBodyScope scope;
        StaticBodyScope *outer = std::exchange(activeStaticBody_, &scope);
        node_handle_t result{};
        try {
            // The selected arm's body is its own round: the checker walked it in the same one,
            // so the private records it wrote for the arm are the ones this build reads.
            TypeOfRoundScope armRound(*this, gct, static_cast<uint32_t>(selectedIndex));
            result = visitBodyNode(selected->at(0));
        } catch (...) {
            activeStaticBody_ = outer;
            throw;
        }
        activeStaticBody_ = outer;
        if (scope.returned) {
            result = scope.value;
        }
        if (result == nullptr) {
            // An empty case body has no value: it stands for `void`.
            result = currGraph_->addStaticDataNode(Data::null());
        }
        restoreDepth();
        LEAVE("TMTCH");
        return result;
    } catch (...) {
        restoreDepth();
        throw;
    }
}

namespace {

/// Inside the rounds of a `static for` a `t.[n]` may reuse the access an earlier round made
/// (staticAccessCache_). Outside one the cache is not consulted.
struct StaticAccessDepthScope {
    size_t &depth;
    explicit StaticAccessDepthScope(size_t &d) : depth(d) { ++depth; }
    ~StaticAccessDepthScope() { --depth; }
};

/// The round key of a `static for` over a tuple or a constant sequence is an integer a type
/// written in the round may name as an extent (`int[i]`, `int[i + 1]`): the round's number is
/// substituted for it, and the binding the round found is put back after it (types.cn.md 5.2;
/// design principles 7.4). A round that binds no number -- `fields` over a struct or an enum --
/// passes an empty name and changes nothing.
struct StaticExtentScope {
    ExtentValues &values;
    std::string name;
    bool had    = false;
    int64_t old = 0;
    StaticExtentScope(ExtentValues &v, std::string n, int64_t value)
        : values(v), name(std::move(n)) {
        if (name.empty() || name == "_") {
            return;
        }
        const auto found = values.find(name);
        if (found != values.end()) {
            had = true;
            old = found->second;
        }
        values[name] = value;
    }
    ~StaticExtentScope() {
        if (name.empty() || name == "_") {
            return;
        }
        if (had) {
            values[name] = old;
        } else {
            values.erase(name);
        }
    }
};

/// The tag a fact on a field belongs to: the attribute key is the tag's own key, and the
/// declaration is where the name the program writes and the parameters its arguments were
/// written for are read.
const camel::core::tag::Decl *
tagOf(camel::core::attr::AttrKey key, camel::core::tag::TagId *tagId) {
    const auto id = camel::core::tag::findByAttrKey(key);
    if (tagId != nullptr) {
        *tagId = id.has_value() ? *id : camel::core::tag::kNoTag;
    }
    return id.has_value() ? camel::core::tag::get(*id) : nullptr;
}

/// The name a tag is written under in the program (`width`), not the qualified name of its
/// attribute key (`m::width`): this is the field name `tags.width` reads.
std::string tagFieldName(camel::core::attr::AttrKey key, const camel::core::tag::Decl *decl) {
    if (decl != nullptr) {
        return decl->ident;
    }
    return std::string(camel::core::attr::keyName(key));
}

} // namespace

camel::core::data::data_ptr_t Builder::tagArgumentsRecord(
    const camel::core::tag::Decl *decl, camel::core::tag::TagId tagId, const std::string &qualified,
    camel::core::attr::AttrValueId id, const GCT::node_ptr_t &head) {
    const camel::core::attr::Value value = camel::core::attr::value(id);
    std::vector<camel::core::attr::AttrValueId> items;
    // A single composite parameter (a `Place`, a tuple) is itself a tuple in the attribute, and
    // those tuples are the value's parts, not several arguments: only a tag with several
    // parameters, a variadic one, or a `names` tag has an argument list stored as an outer tuple.
    const bool oneCompositeParameter =
        decl != nullptr && !decl->variadic && !decl->names && decl->params.size() == 1;
    if (value.kind == camel::core::attr::ValueKind::Tuple && !oneCompositeParameter) {
        items = value.items;
    } else if (value.kind != camel::core::attr::ValueKind::Unit) {
        items.push_back(id);
    }
    StructDataFactory record;
    std::vector<field_tags::Argument> shape;
    for (size_t i = 0; i < items.size(); ++i) {
        const std::string name =
            decl != nullptr && i < decl->params.size() ? decl->params[i].name : std::to_string(i);
        const data_ptr_t argument = tagArgumentValue(decl, tagId, qualified, i, items[i], head);
        record.add(name, argument);
        shape.push_back(field_tags::Argument{name, argument->type()});
    }
    Type *recordType = field_tags::argumentsType(shape);
    if (const auto typed = record.buildAs(tt::as_ptr<StructType>(recordType)); typed != nullptr) {
        return typed;
    }
    return record.build();
}

node_handle_t Builder::staticFieldTagsNode(
    Type *subject, size_t index, const GCT::node_ptr_t &where, const GCT::node_ptr_t &head) {
    // The tags written on the field, as a compile-time struct: one field per tag, named by the
    // tag, whose value is the record of that tag's arguments. A field of
    // `type Box = { #width(8) low: int, high: int }` under `tag width(w: int)` gives
    // `{ width: { w: 8 } }` for `low` and `{}` for `high`, so `tags.width.w` reads the value where
    // the round's type has that field, `fields typeof(tags)` walks the names, and each round's
    // `tags` has the type its own field's tags make. The facts of a field are kept by the module
    // that declares the type (`tag::attachToField`), so this reads them there; a type declared
    // elsewhere and a type that is not a struct (a tuple, whose positions are not fields) give no
    // tags, and the record is empty.
    StructDataFactory tags;
    std::vector<field_tags::Tag> shape;
    if (subject != nullptr && subject->code() == TypeCode::Struct && module_ != nullptr) {
        const StructDecl *decl = tt::as_ptr<StructType>(subject)->decl();
        if (decl != nullptr && decl->module() == module_.get()) {
            camel::core::attr::AttrSetId facts = module_->fieldTags(Reference(decl->name()), index);
            if (facts == camel::core::attr::kNoAttrs && !decl->shortName().empty() &&
                decl->shortName() != decl->name()) {
                facts = module_->fieldTags(Reference(decl->shortName()), index);
            }
            // `tags` names a field by the tag alone, so two tags of one name would be one field
            // of the record: the second one is reported rather than dropped by the factory.
            std::map<std::string, std::string> written;
            for (const camel::core::attr::Attr &entry : camel::core::attr::entries(facts)) {
                camel::core::tag::TagId tagId         = camel::core::tag::kNoTag;
                const camel::core::tag::Decl *tagDecl = tagOf(entry.key, &tagId);
                const std::string qualified(std::string(camel::core::attr::keyName(entry.key)));
                const std::string name = tagFieldName(entry.key, tagDecl);
                const auto first       = written.find(name);
                if (first != written.end()) {
                    diags_->of(SemanticDiag::TagFieldNameAmbiguous)
                        .atOrigin(head->origin())
                        .commit(name, first->second, qualified);
                    throw BuildAbortException();
                }
                written.emplace(name, qualified);
                const data_ptr_t arguments =
                    tagArgumentsRecord(tagDecl, tagId, qualified, entry.value, head);
                tags.add(name, arguments);
                shape.push_back(field_tags::Tag{name, arguments->type()});
            }
        }
    }
    Type *tagsType   = field_tags::tagsType(shape);
    data_ptr_t value = tags.buildAs(tt::as_ptr<StructType>(tagsType));
    if (value == nullptr) {
        value = tags.build();
    }
    node_handle_t node     = currGraph_->addStaticDataNode(value);
    rememberConstant(node, value);
    registerNodeOrigin(context_, node, where, "gir.static.tags");
    return node;
}

node_handle_t Builder::visitStaticForNode(
    const GCT::node_ptr_t &gct, std::vector<node_handle_t> *values, Type **shape) {
    ENTER("SFOR");
    // A `static for` written as a statement drops every round's value; written as the generator
    // of a comprehension (`values`), each round's value is one field of the result. Two
    // generators share the node: `fields T` walks a type's fields, `indices ts`.
    // walks the positions of a tuple value.
    const bool byIndices = gct->staticForIndices();
    Type *subject        = nullptr;
    node_handle_t operandNode{};
    if (byIndices) {
        // `indices e` reads only the type of `e`. A build-time tuple gives it without a FILL
        // `ts`, or a tuple comprehension whose elements stay separate nodes. An array gives its
        // positions the same way: the type states them when its first extent is constant, and
        // otherwise the value's own elements state its length.
        struct ListOperandScope {
            bool &flag;
            bool outer;
            explicit ListOperandScope(bool &f) : flag(f), outer(f) { flag = true; }
            ~ListOperandScope() { flag = outer; }
        } listOperandScope(readingGenericFunctionContainer_);
        const std::any operandRes = visit(gct->staticForOperand());
        if (operandRes.type() == typeid(StaticTuple)) {
            subject = boundType(any_cast<const StaticTuple &>(operandRes).type);
        } else {
            operandNode = valueNodeOf(operandRes);
            subject =
                operandNode != nullptr && isGenericFunctionList(operandNode)
                    ? genericFunctionListTypeOf(operandNode)
                    : (operandNode != nullptr ? boundType(valueTypeOf(nodeTypeOf(operandNode)))
                                              : nullptr);
        }
        if (subject == nullptr || subject->code() == TypeCode::TypeVar ||
            containsTypeVar(subject)) {
            if (ruleRhsStaticRefusal_) {
                LEAVE("SFOR");
                return staticRefusalNode(
                    gct,
                    camel::core::error::DiagnosticBuilder::of(SemanticDiag::StaticTypeNotConcrete)
                        .commit(subject == nullptr ? std::string("unknown") : subject->toString())
                        .message);
            }
            diags_->of(SemanticDiag::StaticTypeNotConcrete)
                .atOrigin(gct->origin())
                .commit(subject == nullptr ? std::string("unknown") : subject->toString());
            throw BuildAbortException();
        }
        const bool isTuple = subject->code() == TypeCode::Tuple && tree::isInternal(subject);
        const bool isArray = subject->code() == TypeCode::Array;
        if (!isTuple && !isArray) {
            const std::string valueText = sourceTextOf(gct->staticForOperand());
            diags_->of(SemanticDiag::StaticIndicesNotTuple)
                .atOrigin(gct->origin())
                .commit(valueText.empty() ? std::string("ts") : valueText, subject->toString());
            throw BuildAbortException();
        }
    } else {
        subject = resolveTypeNode(gct->staticForOperand()->dataType(), gct->staticForOperand());
        if (subject == nullptr || subject->code() == TypeCode::TypeVar ||
            containsTypeVar(subject)) {
            if (ruleRhsStaticRefusal_) {
                LEAVE("SFOR");
                return staticRefusalNode(
                    gct,
                    camel::core::error::DiagnosticBuilder::of(SemanticDiag::StaticTypeNotConcrete)
                        .commit(subject == nullptr ? std::string("unknown") : subject->toString())
                        .message);
            }
            diags_->of(SemanticDiag::StaticTypeNotConcrete)
                .atOrigin(gct->origin())
                .commit(subject == nullptr ? std::string("unknown") : subject->toString());
            throw BuildAbortException();
        }
        if (!staticMemberCount(subject)) {
            diags_->of(SemanticDiag::StaticForNotComposite)
                .atOrigin(gct->origin())
                .commit(subject->toString());
            throw BuildAbortException();
        }
    }

    const std::string valueName = gct->staticForValueName();
    const std::string typeName  = gct->staticForTypeName();
    const std::string tagsName  = gct->staticForTagsName();
    const GCT::node_ptr_t body  = gct->staticForBody();
    // `isInternal(subject)` above has already refused a subject that is not a struct or a tuple
    // with `StaticForNotComposite`; the count is asked again here through the no-answer form, and
    // its empty value says the same thing in the same words instead of counting zero rounds.
    size_t roundCount = 0;
    if (byIndices && subject != nullptr && subject->code() == TypeCode::Array) {
        const auto *arrayType = asArrayType(subject);
        if (arrayType == nullptr || arrayType->anyRank() || arrayType->extents().empty()) {
            diags_->of(SemanticDiag::StaticIndicesNotTuple)
                .atOrigin(gct->origin())
                .commit(
                    sourceTextOf(gct->staticForOperand()).empty()
                        ? std::string("xs")
                        : sourceTextOf(gct->staticForOperand()),
                    subject->toString());
            throw BuildAbortException();
        }
        const ExtentForm &first = arrayType->extents()[0];
        if (first.isConstant()) {
            roundCount = static_cast<size_t>(first.constant());
        } else {
            const std::optional<StaticSequence> sequence =
                staticLoopSequenceOf(gct->staticForOperand());
            if (!sequence.has_value()) {
                diags_->of(SemanticDiag::StaticIndicesNotTuple)
                    .atOrigin(gct->origin())
                    .commit(
                        sourceTextOf(gct->staticForOperand()).empty()
                            ? std::string("xs")
                            : sourceTextOf(gct->staticForOperand()),
                        subject->toString());
                throw BuildAbortException();
            }
            roundCount = sequence->rounds();
        }
    } else {
        const auto count = staticMemberCount(subject);
        if (!count) {
            diags_->of(SemanticDiag::StaticForNotComposite)
                .atOrigin(gct->origin())
                .commit(subject->toString());
            throw BuildAbortException();
        }
        roundCount = *count;
    }
    const size_t roundLimit = camel::execute::staticRoundLimit(context_.get());
    if (roundCount > roundLimit) {
        // The same one limit as a static loop: a `static for` or a comprehension generator must
        // run its rounds here, so a count past the limit is a compile-time diagnostic naming the
        // rounds, the limit and the option; a rule's right side keeps its own refusal.
        if (ruleRhsStaticRefusal_) {
            const std::string message =
                camel::core::error::DiagnosticBuilder::of(SemanticDiag::TooManyStaticRounds)
                    .commit(roundCount, roundLimit, camel::execute::kMaxStaticRoundsOption)
                    .message;
            LEAVE("SFOR");
            return staticRefusalNode(gct, message);
        }
        diags_->of(SemanticDiag::TooManyStaticRounds)
            .atOrigin(gct->origin())
            .commit(roundCount, roundLimit, camel::execute::kMaxStaticRoundsOption);
        throw BuildAbortException();
    }
    node_handle_t lastEffect{};
    if (shape != nullptr) {
        *shape = subject;
    }
    // The round's bindings on the open instance, put back when the round ends (also when it
    // fails): a chain reports only the rounds that led to the expression.
    struct RoundBindingScope {
        Builder &builder;
        size_t mark;
        explicit RoundBindingScope(Builder &self) : builder(self), mark(self.staticBindingMark()) {}
        ~RoundBindingScope() { builder.restoreStaticBindings(mark); }
    };
    for (size_t i = 0; i < roundCount; ++i) {
        TypeOfRoundScope round(*this, gct, static_cast<uint32_t>(i));
        RoundBindingScope roundBindings(*this);
        const std::string entryName = byIndices && subject->code() == TypeCode::Array
                                          ? std::to_string(i)
                                          : staticMemberName(subject, i);
        // A type written in the round may name the round's number as an extent when the walk is
        // over a tuple or a constant sequence: `indices` (a tuple or an array), or `fields` over a
        // tuple, whose field name is the decimal index. The key is the round's integer value,
        // substituted for the name the type wrote and put back when the round is done. `fields`
        // over a struct or an enum binds a field or variant name, which is no extent.
        const bool extentKey =
            byIndices || (subject != nullptr && subject->code() == TypeCode::Tuple);
        StaticExtentScope roundExtent(
            extentBindings_,
            extentKey ? valueName : std::string(),
            static_cast<int64_t>(i));
        // `F` is looked up from the front of the bindings (findTypeBinding scans from there),
        // and the fields are walked in declaration order. `indices` binds no `F`: the round's
        // position is an ordinary `int` value instead.
        node_handle_t indexNode{};
        if (!byIndices) {
            typeBindings_.insert(typeBindings_.begin(), {typeName, staticMemberType(subject, i)});
        } else {
            const data_ptr_t indexValue = tt::as_shared<Data>(
                std::make_shared<PrimaryData<int64_t>>(static_cast<int64_t>(i)));
            indexNode = currGraph_->addStaticDataNode(indexValue);
            rememberConstant(indexNode, indexValue);
            registerNodeOrigin(context_, indexNode, body, "gir.static.index");
        }
        // The third name of `(n, F, tags)`: the field's tags, a compile-time value like `n`.
        node_handle_t tagsNode{};
        if (!byIndices && tagsName != "_") {
            tagsNode = staticFieldTagsNode(subject, i, body, gct);
        }
        staticValueScopes_.emplace_back();
        if (valueName != "_") {
            // `_` is a place that binds nothing (the wildcard of `match`): a use of it must not
            // find a value. Every other name of the head becomes a compile-time value here.
            staticValueScopes_.back().push_back({valueName, entryName, indexNode});
            // A field's name is text; the round of `indices` and the index a tuple's field is named
            // by are numbers of their own.
            const bool textRound =
                !byIndices && subject != nullptr && subject->code() != TypeCode::Tuple;
            recordStaticBinding(valueName, textRound ? ("'" + entryName + "'") : entryName);
        }
        if (!byIndices && tagsName != "_") {
            staticValueScopes_.back().push_back({tagsName, std::string{}, tagsNode});
        }
        enterBlockScope();
        const GCT::Node *outerUnused = std::exchange(unusedStatement_, body);
        const GCT::Node *outerSyncedBlock =
            std::exchange(syncedBlockOverride_, synced_ ? body : nullptr);
        if (values != nullptr) {
            // The value of each round is the field's value: the body's last statement is not a
            // dropped statement, so it keeps its value (and is not rejected as unused).
            unusedStatement_ = nullptr;
        }
        const node_handle_t before = lastSyncedNode_;
        node_handle_t value{};
        bool voidElement = false;
        {
            StaticAccessDepthScope expansion(staticExpansionDepth_);
            try {
                value = visitExecNode(body);
            } catch (...) {
                syncedBlockOverride_ = outerSyncedBlock;
                unusedStatement_     = outerUnused;
                leaveBlockScope();
                staticValueScopes_.pop_back();
                if (!byIndices) {
                    typeBindings_.erase(typeBindings_.begin());
                }
                throw;
            }
        }
        syncedBlockOverride_ = outerSyncedBlock;
        unusedStatement_     = outerUnused;
        if (values != nullptr) {
            if (value == nullptr || valueTypeOf(nodeTypeOf(value))->code() == TypeCode::Void) {
                // A field with no value is no element: the result would be one field short.
                voidElement = true;
            } else {
                values->push_back(value);
            }
        } else if (synced_ && lastSyncedNode_ != nullptr && lastSyncedNode_ != before) {
            // In a sync block the body's statements are part of the chain around the `static for`.
            // Hand the last effect back to the enclosing block, so that the chain is reachable from
            // the block's value even though the `static for` itself has none.
            lastEffect = lastSyncedNode_;
        }
        leaveBlockScope();
        staticValueScopes_.pop_back();
        if (!byIndices) {
            typeBindings_.erase(typeBindings_.begin());
        }
        if (voidElement) {
            diags_->of(SemanticDiag::StaticComprehensionVoidElement)
                .atOrigin(body->origin())
                .commit(entryName, subject->toString());
            throw BuildAbortException();
        }
    }
    LEAVE("SFOR");
    return lastEffect;
}

class Builder::SequenceReadScope final : public const_eval::StaticSequenceScope {
  public:
    explicit SequenceReadScope(Builder &builder) : builder_(builder) {}

    std::optional<literal::Value> literalOf(const GCT::node_ptr_t &expr) override {
        return builder_.literalValueOfExpr(expr);
    }

    std::optional<data_ptr_t> constantNamed(const std::string &name) override {
        const auto bound = builder_.nodeAt(name);
        if (bound.has_value()) {
            if (builder_.nameIsSsa(name)) {
                return std::nullopt;
            }
            const data_ptr_t data = builder_.constantOfNode(*bound);
            return data != nullptr ? std::optional<data_ptr_t>(data) : std::nullopt;
        }
        const node_handle_t value = builder_.staticValueNodeNamed(name);
        if (value == nullptr) {
            return std::nullopt;
        }
        const data_ptr_t data = builder_.constantOfNode(value);
        return data != nullptr ? std::optional<data_ptr_t>(data) : std::nullopt;
    }

    std::optional<data_ptr_t> constantValueOf(const GCT::node_ptr_t &expr) override {
        const data_ptr_t value = builder_.constantValueOrNull(expr);
        return value != nullptr ? std::optional<data_ptr_t>(value) : std::nullopt;
    }

    Type *boundType(Type *type) override { return builder_.boundType(type); }

    Type *typeOfNode(const GCT::node_ptr_t &node) override { return builder_.typedTypeOf(node); }

    bool restTupleNamed(
        const std::string &name, Type *&tupleType,
        std::vector<gir::node_handle_t> &elements) override {
        const auto *rest = builder_.restBindingNamed(name);
        if (rest == nullptr) {
            return false;
        }
        tupleType = rest->tuple.type;
        elements  = rest->tuple.elements;
        return true;
    }

    void onRangeStepZero(std::uint64_t where, const GCT::node_ptr_t &subject) override {
        builder_.diags_->of(SemanticDiag::RangeStepZero)
            .atOrigin(where)
            .commit(builder_.sourceTextOf(subject->at(1)), builder_.sourceTextOf(subject->at(2)));
        throw BuildAbortException();
    }

    void onUnknownCall(const GCT::node_ptr_t &subject) override {
        (void)builder_.visitLinkNode(subject);
    }

  private:
    Builder &builder_;
};

std::optional<StaticSequence> Builder::staticLoopSequenceOf(const GCT::node_ptr_t &subject) {
    SequenceReadScope scope(*this);
    return const_eval::staticLoopSequenceOf(subject, scope);
}

node_handle_t Builder::visitStaticLoopNode(const GCT::node_ptr_t &gct) {
    ENTER("SLOOP");
    // `static loop s1 = a1, ..., sk = ak for i in <序列> do body`: the fold the fields of `T`
    // unroll into (`in fields T`), the positions of a tuple value (`in indices ts`), or a
    // sequence the compiler works out (`in 0..5`, `in range(0, 9, 3)`, `in [1, 2, 3]`, `in
    // xs`; the line is drawn by the one rule of `staticLoopSequenceOf`). The body is
    // built once per round in the current graph; its value is the next state. No LOOP node, no
    // region, and nothing of the state or the generator left in the graph: the first values are
    // ordinary values and each round reads the previous round's node directly (a DREF to a
    // state name resolves to it).
    const bool byIndices  = gct->staticLoopIndices();
    const bool bySequence = gct->staticLoopSequence();
    const bool byFields   = !byIndices && !bySequence;
    // `(static loop …)->last_or<init>`: the sequence is taken for its last state alone. The
    // rounds still expand for the states they hand on, but no sequence is built and only the
    // last round's state is the fold's value; a fold with no round hands out the call's `init`.
    const bool lastOnly   = staticLoopLastOnly_.loop == gct;
    Type *subject         = nullptr;
    // The rounds when the head writes a sequence out: a value per round (a constant interval, a
    // `range`, an array literal or a constant array) or a type per round (a compile-time tuple,
    // where each round binds the type at its position). Each round is a compile-time constant
    // either way, exactly as the `j` of `indices` is the round's position.
    std::optional<StaticSequence> written;
    if (bySequence) {
        // The sequence must be known when the function is compiled (
        // "`static loop` 的序列必须在编译期已知"): a sequence the compiler cannot work out is
        // refused here, before anything of the body is built.
        written = staticLoopSequenceOf(gct->staticLoopOperand());
        if (!written.has_value()) {
            const std::string shown = sourceTextOf(gct->staticLoopOperand());
            const std::string sequence = shown.empty() ? std::string("?") : shown;
            if (ruleRhsStaticRefusal_) {
                // An ordinary rule's right side: the sequence it cannot know is why this
                // application is void, worded by the diagnostic the refusal would be reported with.
                LEAVE("SLOOP");
                return staticRefusalNode(
                    gct,
                    camel::core::error::DiagnosticBuilder::of(
                        SemanticDiag::StaticLoopSequenceNotKnown)
                        .commit(sequence)
                        .message);
            }
            diags_->of(SemanticDiag::StaticLoopSequenceNotKnown)
                .atOrigin(gct->origin())
                .commit(sequence);
            throw BuildAbortException();
        }
    } else if (byIndices) {
        // As in visitStaticForNode: the operand only gives the tuple's or array's type; a
        // container of generic function values gives its positions the same way, and is read as
        // the list it is, not as a value.
        struct ListOperandScope {
            bool &flag;
            bool outer;
            explicit ListOperandScope(bool &f) : flag(f), outer(f) { flag = true; }
            ~ListOperandScope() { flag = outer; }
        } listOperandScope(readingGenericFunctionContainer_);
        const std::any operandRes = visit(gct->staticLoopOperand());
        if (operandRes.type() == typeid(StaticTuple)) {
            subject = boundType(any_cast<const StaticTuple &>(operandRes).type);
        } else {
            node_handle_t operand = valueNodeOf(operandRes);
            subject =
                operand != nullptr && isGenericFunctionList(operand)
                    ? genericFunctionListTypeOf(operand)
                    : (operand != nullptr ? boundType(valueTypeOf(nodeTypeOf(operand))) : nullptr);
        }
        if (subject == nullptr || subject->code() == TypeCode::TypeVar ||
            containsTypeVar(subject)) {
            if (ruleRhsStaticRefusal_) {
                LEAVE("SLOOP");
                return staticRefusalNode(
                    gct,
                    camel::core::error::DiagnosticBuilder::of(SemanticDiag::StaticTypeNotConcrete)
                        .commit(subject == nullptr ? std::string("unknown") : subject->toString())
                        .message);
            }
            diags_->of(SemanticDiag::StaticTypeNotConcrete)
                .atOrigin(gct->origin())
                .commit(subject == nullptr ? std::string("unknown") : subject->toString());
            throw BuildAbortException();
        }
        const bool isTuple = subject->code() == TypeCode::Tuple && tree::isInternal(subject);
        const bool isArray = subject->code() == TypeCode::Array;
        if (!isTuple && !isArray) {
            const std::string valueText = sourceTextOf(gct->staticLoopOperand());
            diags_->of(SemanticDiag::StaticIndicesNotTuple)
                .atOrigin(gct->origin())
                .commit(valueText.empty() ? std::string("ts") : valueText, subject->toString());
            throw BuildAbortException();
        }
    } else {
        subject = resolveTypeNode(gct->staticLoopOperand()->dataType(), gct->staticLoopOperand());
        if (subject == nullptr || subject->code() == TypeCode::TypeVar ||
            containsTypeVar(subject)) {
            if (ruleRhsStaticRefusal_) {
                LEAVE("SLOOP");
                return staticRefusalNode(
                    gct,
                    camel::core::error::DiagnosticBuilder::of(SemanticDiag::StaticTypeNotConcrete)
                        .commit(subject == nullptr ? std::string("unknown") : subject->toString())
                        .message);
            }
            diags_->of(SemanticDiag::StaticTypeNotConcrete)
                .atOrigin(gct->origin())
                .commit(subject == nullptr ? std::string("unknown") : subject->toString());
            throw BuildAbortException();
        }
        if (!staticMemberCount(subject)) {
            diags_->of(SemanticDiag::StaticForNotComposite)
                .atOrigin(gct->origin())
                .commit(subject->toString());
            throw BuildAbortException();
        }
    }

    const size_t k              = gct->staticLoopStateCount();
    const std::string valueName = gct->staticLoopValueName();
    const std::string typeName  = gct->staticLoopTypeName();
    const std::string tagsName  = gct->staticLoopTagsName();
    const GCT::node_ptr_t body  = gct->staticLoopBody();
    // Whether the round's name is bound to a type rather than to a value: `F` for `fields T`,
    // which binds the field's name as a value too. Every round name of a sequence is a value --
    // for `for x in ts` the element at that position, whose type differs from round to round.
    const bool bindsRoundType  = byFields;
    const bool bindsRoundValue = true;

    // The names of the head are declared once, together (as for a run-time loop). The walked
    // entry's name `n` (`j`) is one of them for this purpose: `static loop n = ..., ... for
    // n, F` would read the state where it meant the field.
    {
        std::unordered_set<std::string> names;
        if (valueName != "_") {
            names.insert(valueName);
        }
        for (size_t j = 0; j < k; ++j) {
            if (!names.insert(gct->staticLoopStateName(j)).second) {
                diags_->of(SemanticDiag::LoopNameRepeated)
                    .atOrigin(gct->origin())
                    .commit(gct->staticLoopStateName(j));
                throw BuildAbortException();
            }
        }
    }

    // The first values are evaluated once, where the loop is, before the state names exist.
    // The head may state the type of any of its states: a stated state has that type, and its
    // first value has to be held by it; a state that writes no type takes the type of its first
    // value.
    std::vector<Type *> statedTypes(k, nullptr);
    for (size_t j = 0; j < k; ++j) {
        const GCT::node_ptr_t stated = gct->staticLoopStateType(j);
        statedTypes[j]               = stated == nullptr ? nullptr : stated->dataType();
    }
    std::vector<node_handle_t> current;
    std::vector<Type *> stateTypes;
    current.reserve(k);
    stateTypes.reserve(k);
    for (size_t j = 0; j < k; ++j) {
        const auto &initial = gct->staticLoopInitial(j);
        node_handle_t built = statedTypes[j] != nullptr ? visitInPosition(initial, statedTypes[j])
                                                        : valueNodeOf(visit(initial));
        node_handle_t node  = functionValueOf(built, initial);
        Type *type          = valueTypeOf(nodeTypeOf(node));
        if (statedTypes[j] != nullptr) {
            if (type == nullptr || type->code() == TypeCode::Void ||
                !statedTypes[j]->assignableFrom(type)) {
                diags_->of(SemanticDiag::LoopStateTypeMismatch)
                    .atOrigin(initial->origin())
                    .commit(
                        gct->staticLoopStateName(j),
                        type ? type->toString() : std::string("void"),
                        statedTypes[j]->toString());
                throw BuildAbortException();
            }
            type = statedTypes[j];
        } else if (
            type == nullptr || type->code() == TypeCode::Void ||
            (type->code() == TypeCode::Array && camel::core::type::isUntypedArrayType(type))) {
            diags_->of(SemanticDiag::LoopStateWithoutType)
                .atOrigin(initial->origin())
                .commit(gct->staticLoopStateName(j), type ? type->toString() : std::string("void"));
            throw BuildAbortException();
        }
        current.push_back(node);
        stateTypes.push_back(type);
    }
    Type *stateType = k == 1 ? stateTypes.front() : TupleType::create(stateTypes);
    // The state nodes a round hands out, each of the state's declared type: a state that took a
    // value implicitly (an `int` into an `int?`) keeps the state's type in the sequence, as it
    // does in the rounds that read it.
    const auto stateNode = [&](size_t j) -> node_handle_t {
        node_handle_t node = current[j];
        Type *nodeType     = node != nullptr && nodeTypeOf(node) != nullptr
                                 ? valueTypeOf(nodeTypeOf(node))
                                 : nullptr;
        Type *wantType     = stateTypes[j];
        if (nodeType != nullptr && wantType != nullptr && !nodeType->equals(wantType) &&
            wantType->assignableFrom(nodeType)) {
            if (node_handle_t coerced = coerceTo(node, wantType, gct); coerced != nullptr) {
                return coerced;
            }
        }
        return node;
    };
    // The states after each round, in round order: the sequence a fold hands out where no
    // `last_or` takes its last state alone.
    std::vector<node_handle_t> roundStates;

    // A subject that is not walked by a sequence is walked by its members, and both entrances above
    // (the `ts` form at `StaticIndicesNotTuple`, the value form at `StaticForNotComposite`) have
    // already refused a subject with none with the diagnostic its own branch owns. So the empty
    // answer cannot arrive here -- and it throws rather than running no rounds if that ever stops
    // being true.
    size_t count = 0;
    if (bySequence) {
        count = written->rounds();
    } else if (byIndices && subject->code() == TypeCode::Array) {
        const auto *arrayType = asArrayType(subject);
        if (arrayType == nullptr || arrayType->anyRank() || arrayType->extents().empty()) {
            diags_->of(SemanticDiag::StaticIndicesNotTuple)
                .atOrigin(gct->origin())
                .commit(
                    sourceTextOf(gct->staticLoopOperand()).empty()
                        ? std::string("xs")
                        : sourceTextOf(gct->staticLoopOperand()),
                    subject->toString());
            throw BuildAbortException();
        }
        const ExtentForm &first = arrayType->extents()[0];
        if (first.isConstant()) {
            count = static_cast<size_t>(first.constant());
        } else {
            const std::optional<StaticSequence> sequence =
                staticLoopSequenceOf(gct->staticLoopOperand());
            if (!sequence.has_value()) {
                diags_->of(SemanticDiag::StaticIndicesNotTuple)
                    .atOrigin(gct->origin())
                    .commit(
                        sourceTextOf(gct->staticLoopOperand()).empty()
                            ? std::string("xs")
                            : sourceTextOf(gct->staticLoopOperand()),
                        subject->toString());
                throw BuildAbortException();
            }
            count = sequence->rounds();
        }
    } else {
        const auto members = staticMemberCount(subject);
        if (!members) {
            throw std::logic_error("static loop: the guarded subject has no members");
        }
        count = *members;
    }
    const size_t roundLimit = camel::execute::staticRoundLimit(context_.get());
    if (count > roundLimit) {
        // A loop the build must run past the one limit both std::macro and build-time evaluation
        // share. The rounds are not walked and no per-round value is made; the message names the
        // rounds, the limit and the option. A rule's right side is left as its own refusal, since
        // it is built once per application (design principles 9.8).
        if (ruleRhsStaticRefusal_) {
            const std::string message =
                camel::core::error::DiagnosticBuilder::of(SemanticDiag::TooManyStaticRounds)
                    .commit(count, roundLimit, camel::execute::kMaxStaticRoundsOption)
                    .message;
            LEAVE("SLOOP");
            return staticRefusalNode(gct, message);
        }
        diags_->of(SemanticDiag::TooManyStaticRounds)
            .atOrigin(gct->origin())
            .commit(count, roundLimit, camel::execute::kMaxStaticRoundsOption);
        throw BuildAbortException();
    }
    // As in visitStaticForNode: the round's bindings on the open instance last while the round
    // does.
    struct RoundBindingScope {
        Builder &builder;
        size_t mark;
        explicit RoundBindingScope(Builder &self) : builder(self), mark(self.staticBindingMark()) {}
        ~RoundBindingScope() { builder.restoreStaticBindings(mark); }
    };
    for (size_t i = 0; i < count; ++i) {
        TypeOfRoundScope round(*this, gct, static_cast<uint32_t>(i));
        RoundBindingScope roundBindings(*this);
        // The name of the walked entry: for `fields` the field's name and for `indices` the
        // position, both as the text the compile-time value bindings carry; for a sequence of
        // values the element itself, which is what `t.[i]` reads back as the key. A compile-time
        // tuple's round binds the element `ts.[i]` as a value instead (the `else` below, in the
        // block scope), so it needs no compile-time binding here.
        std::string entryName;
        node_handle_t indexNode{};
        data_ptr_t sequenceElement;
        if (bySequence && !written->byElements()) {
            sequenceElement = written->valueAt(i);
            entryName       = sequenceElementName(sequenceElement);
            indexNode       = currGraph_->addStaticDataNode(sequenceElement);
            rememberConstant(indexNode, sequenceElement);
            registerNodeOrigin(context_, indexNode, body, "gir.static.index");
        } else if (byIndices) {
            entryName = subject->code() == TypeCode::Array ? std::to_string(i)
                                                           : tree::childName(subject, i);
            const data_ptr_t indexValue = tt::as_shared<Data>(
                std::make_shared<PrimaryData<int64_t>>(static_cast<int64_t>(i)));
            indexNode = currGraph_->addStaticDataNode(indexValue);
            rememberConstant(indexNode, indexValue);
            registerNodeOrigin(context_, indexNode, body, "gir.static.index");
        } else if (!bySequence) {
            entryName = staticMemberName(subject, i);
            typeBindings_.insert(typeBindings_.begin(), {typeName, staticMemberType(subject, i)});
        }
        // The third name of `(n, F, tags)`: the field's tags, a compile-time value like `n`.
        node_handle_t tagsNode{};
        if (bindsRoundType && tagsName != "_") {
            tagsNode = staticFieldTagsNode(subject, i, body, gct);
        }
        staticValueScopes_.emplace_back();
        if (valueName != "_" && bindsRoundValue && (indexNode != nullptr || byFields)) {
            staticValueScopes_.back().push_back({valueName, entryName, indexNode});
            // A field's name or a string element is text; a position, a tuple index or an integer
            // element is a number of its own.
            const bool stringRound =
                (byFields && subject != nullptr && subject->code() != TypeCode::Tuple) ||
                (bySequence && !written->byElements() &&
                 std::dynamic_pointer_cast<StringData>(sequenceElement) != nullptr);
            recordStaticBinding(valueName, stringRound ? ("'" + entryName + "'") : entryName);
        }
        if (bindsRoundType && tagsName != "_") {
            staticValueScopes_.back().push_back({tagsName, std::string{}, tagsNode});
        }
        enterBlockScope();
        if (bySequence && written->byElements() && valueName != "_") {
            // `for x in ts`: `x` is the element's value at this position, an ordinary node of
            // this graph with the type that position has. `typeof x` reads it back as a type.
            (void)insertNode(valueName, written->elements[i]);
        }
        for (size_t j = 0; j < k; ++j) {
            // The state names read the previous round's value; each round has its own block
            // scope, so the same name is bound afresh (not a redeclaration).
            (void)insertNode(gct->staticLoopStateName(j), current[j]);
        }
        const GCT::Node *outerUnused = std::exchange(unusedStatement_, nullptr);
        const GCT::Node *outerSyncedBlock =
            std::exchange(syncedBlockOverride_, synced_ ? body : nullptr);
        node_handle_t value{};
        {
            StaticAccessDepthScope expansion(staticExpansionDepth_);
            try {
                value = visitExecNode(body);
            } catch (...) {
                syncedBlockOverride_ = outerSyncedBlock;
                unusedStatement_     = outerUnused;
                leaveBlockScope();
                staticValueScopes_.pop_back();
                if (bindsRoundType) {
                    typeBindings_.erase(typeBindings_.begin());
                }
                throw;
            }
        }
        syncedBlockOverride_ = outerSyncedBlock;
        unusedStatement_     = outerUnused;

        if (k == 1) {
            if (value != nullptr) {
                Type *bodyType = valueTypeOf(nodeTypeOf(value));
                if (stateTypes.front()->assignableFrom(bodyType)) {
                    current.front() = value;
                } else if (bodyType != nullptr && entersImplicitly(stateTypes.front(), bodyType)) {
                    node_handle_t coerced = coerceTo(value, stateTypes.front(), body);
                    current.front()       = coerced != nullptr ? coerced : value;
                } else {
                    diags_->of(SemanticDiag::LoopBodyTypeMismatch)
                        .atOrigin(body->origin())
                        .commit(
                            bodyType ? bodyType->toString() : std::string("void"),
                            stateType->toString());
                    leaveBlockScope();
                    staticValueScopes_.pop_back();
                    if (bindsRoundType) {
                        typeBindings_.erase(typeBindings_.begin());
                    }
                    throw BuildAbortException();
                }
            }
            // A body that ends with `return` leaves the function; the rounds after
            // it are unreachable and keep the state as it was.
        } else if (value != nullptr) {
            Type *bodyType   = valueTypeOf(nodeTypeOf(value));
            TupleType *tuple = bodyType != nullptr && tree::isInternal(bodyType) &&
                                       bodyType->code() == TypeCode::Tuple
                                   ? tt::as_ptr<TupleType>(bodyType)
                                   : nullptr;
            bool fits        = tuple != nullptr && tuple->size() == k;
            for (size_t j = 0; fits && j < k; ++j) {
                Type *componentType = tuple->typeAt(j);
                fits                = stateTypes[j]->assignableFrom(componentType) ||
                                      entersImplicitly(stateTypes[j], componentType);
            }
            if (!fits) {
                diags_->of(SemanticDiag::LoopBodyTypeMismatch)
                    .atOrigin(body->origin())
                    .commit(
                        bodyType ? bodyType->toString() : std::string("void"),
                        stateType->toString());
                leaveBlockScope();
                staticValueScopes_.pop_back();
                if (bindsRoundType) {
                    typeBindings_.erase(typeBindings_.begin());
                }
                throw BuildAbortException();
            }
            // One state per component of the body's tuple, in the order written. A state
            // that takes a value implicitly (an `int` into an `int?`) keeps the state's
            // type, so the next round reads the state's type and the same rule applies.
            for (size_t j = 0; j < k; ++j) {
                Type *componentType = tuple->typeAt(j);
                node_handle_t component =
                    memberReadNodeOf(value, componentType, static_cast<uint32_t>(j), body);
                registerNodeOrigin(context_, component, body, "gir.static.loop.state");
                node_handle_t stateValue = stateTypes[j]->assignableFrom(componentType)
                                               ? component
                                               : coerceTo(component, stateTypes[j], body);
                current[j]               = stateValue != nullptr ? stateValue : component;
            }
        }
        if (!lastOnly) {
            if (k == 1) {
                roundStates.push_back(stateNode(0));
            } else {
                std::vector<node_handle_t> parts;
                parts.reserve(k);
                for (size_t j = 0; j < k; ++j) {
                    parts.push_back(stateNode(j));
                }
                roundStates.push_back(
                    fillStaticValues(stateType, parts, gct, "gir.static.loop.states"));
            }
        }
        leaveBlockScope();
        staticValueScopes_.pop_back();
        if (bindsRoundType) {
            typeBindings_.erase(typeBindings_.begin());
        }
    }
    LEAVE("SLOOP");
    if (lastOnly) {
        // The sequence is not built: the last round's state is the value of `last_or`, or the
        // call's `init` when the fold ran no round. A fold that ran rounds hands out the state
        // node the last round left, the same value a run-time fold's last round would.
        if (count == 0) {
            const node_handle_t initValue =
                staticLoopLastOnly_.init != nullptr && *staticLoopLastOnly_.init != nullptr
                    ? visitInPosition(*staticLoopLastOnly_.init, staticLoopLastOnly_.type)
                    : nullptr;
            if (initValue == nullptr) {
                throw std::logic_error("static loop: the last_or call has no initial value");
            }
            return initValue;
        }
        if (k == 1) {
            return current.front();
        }
        std::vector<node_handle_t> parts;
        parts.reserve(k);
        for (size_t j = 0; j < k; ++j) {
            parts.push_back(stateNode(j));
        }
        return fillStaticValues(stateType, parts, gct, "gir.static.loop.states");
    }
    // The value is the sequence of the states after the rounds, as a run-time fold's value is:
    // one item per round (the state itself, or the states as a tuple), the initial value not
    // among them, and no round an empty sequence (design principles 4.3; the reference, types
    // 8.2). The sequence is one FILL over a static array template of the rounds' length; a fold
    // with no round is the empty array of the element type. Nothing of the fold is a node.
    Type *elementType = stateType;
    Type *arrayType   = arrayOf(elementType);
    if (roundStates.empty()) {
        node_handle_t empty =
            currGraph_->addStaticDataNode(tt::as_shared<Data>(ArrayData::create(elementType)));
        registerNodeOrigin(context_, empty, gct, "gir.static.loop.states");
        return empty;
    }
    ArrayDataFactory factory;
    factory.setElemType(elementType);
    for (size_t i = 0; i < roundStates.size(); ++i) {
        factory.add(std::make_shared<RefData>("gir.static.loop.state." + std::to_string(i)));
    }
    node_handle_t tmpl = currGraph_->addStaticDataNode(factory.build(), arrayType);
    std::vector<runtime::gc_slot_idx_t> slots;
    slots.reserve(roundStates.size());
    for (size_t i = 0; i < roundStates.size(); ++i) {
        slots.push_back(static_cast<runtime::gc_slot_idx_t>(i));
    }
    node_handle_t out = fillNodeOf(tmpl, arrayType, roundStates, slots);
    registerNodeOrigin(context_, out, gct, "gir.static.loop.states");
    return out;
}

std::any Builder::visitStaticComprehensionNode(const GCT::node_ptr_t &gct) {
    ENTER("SCOMP");
    // The comprehension is its generator plus the pack: the rounds' values are the fields of a
    // struct (or the elements of a tuple) of the same shape. Nothing of it is left in the graph
    // but the straight-line code of the rounds and one FILL.
    //
    // `T { ... }` names the shape: the field names and the kind come from the head, so that one
    // `case struct | tuple` branch covers both kinds. The head is a type expression
    // (`Tangent<(float, int)>`), not a name, and its member types need not be the walked type's:
    // the member types are the rounds' values (design principles 7.5, which is what lets an
    // expansion such as `tree_map` change the leaves and keep the shape). What the head and the
    // walked type must share is the shape itself.
    const bool sameShape = gct->comprehensionSameShape();
    Type *declaredShape  = nullptr;
    if (sameShape) {
        const GCT::node_ptr_t shapeNode = gct->comprehensionShapeType();
        declaredShape                   = resolveTypeNode(shapeNode->dataType(), shapeNode);
        if (declaredShape == nullptr || declaredShape->code() == TypeCode::TypeVar ||
            containsTypeVar(declaredShape)) {
            diags_->of(SemanticDiag::StaticTypeNotConcrete)
                .atOrigin(shapeNode->origin())
                .commit(
                    declaredShape == nullptr ? std::string("unknown") : declaredShape->toString());
            throw BuildAbortException();
        }
        if (!tree::isInternal(declaredShape)) {
            diags_->of(SemanticDiag::SameShapeComprehensionNotComposite)
                .atOrigin(shapeNode->origin())
                .commit(declaredShape->toString());
            throw BuildAbortException();
        }
    }
    std::vector<node_handle_t> values;
    Type *shape                     = nullptr;
    const GCT::node_ptr_t generator = gct->comprehensionGenerator();
    if (!sameShape && gct->comprehensionIsStruct() && generator->staticForIndices()) {
        // A struct comprehension names its fields from the walked type; positions have no
        // names, so there is nothing to name the fields.
        diags_->of(SemanticDiag::StructComprehensionWithoutFields)
            .atOrigin(generator->origin())
            .commit();
        throw BuildAbortException();
    }
    (void)visitStaticForNode(generator, &values, &shape);
    if (sameShape) {
        if (!sameShapeAs(shape, declaredShape)) {
            diags_->of(SemanticDiag::SameShapeComprehensionMismatch)
                .atOrigin(generator->origin())
                .commit(
                    declaredShape->toString(),
                    shape == nullptr ? std::string("an unknown type") : shape->toString());
            throw BuildAbortException();
        }
    }
    if (!sameShape && !gct->comprehensionIsStruct()) {
        // A tuple comprehension is a build-time tuple: its rounds are separate element nodes,
        // and the FILL is built only if the value is used at runtime (valueNodeOf). Its type is
        // the tuple of the round values, which the type-checking stage records for the
        // comprehension (`TypeChecker::Impl::recordStaticComprehensionPack`); the builder reads
        // that type instead of making the tuple from the values' types again. A declaration body
        // the stage walks only for its captures (a rest/with-rest declaration expanded at a call)
        // leaves no type records there, and the pack the rounds give stands in.
        Type *pack = typedTypeOf(gct);
        if (pack == nullptr) {
            type_vec_t types;
            types.reserve(values.size());
            for (const node_handle_t &value : values) {
                types.push_back(valueTypeOf(nodeTypeOf(value)));
            }
            pack = TupleType::create(std::move(types));
        }
        StaticTuple tuple;
        tuple.type           = pack;
        tuple.elements       = std::move(values);
        tuple.materializable = true;
        tuple.origin         = gct;
        LEAVE("SCOMP");
        return tuple;
    }
    if (sameShape && declaredShape->code() != TypeCode::Struct) {
        // A tuple shape fills the elements by position; the field names it does not have are
        // the positions the rounds already give.
        type_vec_t types;
        types.reserve(values.size());
        for (const node_handle_t &value : values) {
            types.push_back(valueTypeOf(nodeTypeOf(value)));
        }
        StaticTuple tuple;
        tuple.type           = TupleType::create(std::move(types));
        tuple.elements       = std::move(values);
        tuple.materializable = true;
        tuple.origin         = gct;
        LEAVE("SCOMP");
        return tuple;
    }
    if (sameShape) {
        node_handle_t packed =
            packStaticValues(true, declaredShape, values, gct, "gir.static.shape.fill");
        LEAVE("SCOMP");
        return packed;
    }
    // A struct comprehension's type is the struct the stage recorded: the walked type's field
    // names under the round values' types. The builder fills the pack from the round values and
    // reads that type. Where the stage walked the body only for its captures, no type is
    // recorded and the pack is made from the values here as before.
    Type *pack = typedTypeOf(gct);
    if (pack == nullptr) {
        node_handle_t packed =
            packStaticValues(true, shape, values, gct, "gir.static.comprehension.fill");
        LEAVE("SCOMP");
        return packed;
    }
    node_handle_t packed = fillStaticValues(pack, values, gct, "gir.static.comprehension.fill");
    LEAVE("SCOMP");
    return packed;
}

node_handle_t Builder::packStaticValues(
    bool isStruct, Type *shape, const std::vector<node_handle_t> &values,
    const GCT::node_ptr_t &origin, const char *originKind) {
    type_vec_t types;
    types.reserve(values.size());
    for (const node_handle_t &value : values) {
        types.push_back(valueTypeOf(nodeTypeOf(value)));
    }
    Type *type = nullptr;
    if (isStruct && shape != nullptr) {
        StructTypeFactory fields;
        for (size_t i = 0; i < values.size(); ++i) {
            fields.add(std::string(tree::childName(shape, i)), types[i]);
        }
        type = fields.build();
    } else {
        type = TupleType::create(std::move(types));
    }
    return fillStaticValues(type, values, origin, originKind);
}

node_handle_t Builder::materializeStaticTuple(const StaticTuple &tuple, const GCT::node_ptr_t &at) {
    return fillStaticValues(
        tuple.type,
        tuple.elements,
        at != nullptr ? at : tuple.origin,
        "gir.static.tuple.fill");
}

node_handle_t Builder::fillStaticValues(
    Type *type, const std::vector<node_handle_t> &values, const GCT::node_ptr_t &origin,
    const char *originKind) {
    // `originKind` is a debug label written onto the origin record, not a judgement: no code
    // branches on it. The operator-records probe prints it as `<label|none>`, the only reader; the
    // plan's prose names the two static-expansion labels it will report. A static value of the
    // shape's size, and a FILL that reads one slot per value: the same construction `tree_map` now
    // reaches through a comprehension over the fields.
    core::mm::NoCollectionScope guard;
    const bool tuple = type->code() == TypeCode::Tuple;
    const slot_t empty =
        tuple
            ? core::rtdata::toSlot(::Tuple::create(values.size(), staticValueAllocator(currGraph_)))
            : core::rtdata::toSlot(
                  ::Struct::create(values.size(), staticValueAllocator(currGraph_)));
    auto &draft = currGraph_->transaction().edit();
    auto base   = draft.ref(draft.materializeStaticValue(empty, type));
    std::vector<node_handle_t> parts;
    parts.reserve(values.size());
    for (const node_handle_t &value : values) {
        parts.push_back(value);
    }
    node_handle_t out = fillNodeOf(base, type, parts);
    registerNodeOrigin(context_, out, origin, originKind);
    return out;
}

std::optional<std::string> Builder::keyTextOfData(const data_ptr_t &data) {
    return camel::compile::const_eval::keyTextOfData(data);
}

std::optional<data_ptr_t> Builder::compileTimeKeyData(const GCT::node_ptr_t &keyNode) {
    // The key is settled by the one compile-time evaluator the checker's key walk calls:
    // a literal, the `n` of an enclosing `static for`, a name bound once to a constant
    // (`let first = ( static for ... ).[0]`), or an expression whose value is known at build
    // time (`( static for n, F in fields S => n ).[0]` in the library is such an expression: a
    // comprehension over the field names, indexed at 0). The builder is here only for an access
    // the checker's walk did not record; its view answers the names its own body holds.
    if (keyNode == nullptr) {
        return std::nullopt;
    }
    const camel::compile::const_eval::ConstEvalRuntime runtime{context_.get()};
    const camel::compile::const_eval::ConstEvalScope scope = scopeFor(EvalNameSource::Key);
    try {
        if (const data_ptr_t data = camel::compile::const_eval::ConstantEvaluator::runExpression(
                keyNode,
                typeBindings_,
                scope,
                0,
                &runtime);
            data != nullptr) {
            return data;
        }
        return std::nullopt;
    } catch (const camel::compile::const_eval::EvalFailure &failure) {
        // A call key's own refusal names the call (FoldCall*), as the builder's fold reported
        // before the key went through the shared evaluator. A name or expression that does not
        // reduce keeps the access's own StaticAccessNotConstant.
        if (keyNode->type() == GCT::NodeKind::LINK) {
            FoldedCall folded;
            folded.call   = failure.call.empty() ? writtenCallName(keyNode) : failure.call;
            folded.reason = failure.why;
            switch (failure.kind) {
            case camel::compile::const_eval::EvalProblem::ArgumentNotConstant:
                folded.refusal = FoldRefusal::ArgumentNotConstant;
                break;
            case camel::compile::const_eval::EvalProblem::Effects:
            case camel::compile::const_eval::EvalProblem::NameNotConstant:
                folded.refusal = FoldRefusal::HasEffects;
                break;
            case camel::compile::const_eval::EvalProblem::TooDeep:
                folded.refusal = FoldRefusal::TooDeep;
                break;
            case camel::compile::const_eval::EvalProblem::TooManyRounds:
                folded.refusal = FoldRefusal::TooManyRounds;
                folded.rounds  = failure.rounds;
                folded.limit   = failure.limit;
                break;
            case camel::compile::const_eval::EvalProblem::ResultNotConstantKind:
                folded.refusal = FoldRefusal::ResultNotConstantKind;
                break;
            case camel::compile::const_eval::EvalProblem::TypeNotConcrete:
            case camel::compile::const_eval::EvalProblem::Construct:
                folded.refusal = FoldRefusal::NotEvaluable;
                break;
            }
            reportFoldRefusal(folded, keyNode);
        }
        return std::nullopt;
    }
}

node_handle_t Builder::visitStaticAccessNode(const GCT::node_ptr_t &gct) {
    ENTER("SACC");
    const GCT::node_ptr_t keyNode = gct->staticAccessKey();

    const GCT::TypedTree::TypedNode *record = typedRecordOf(gct);
    bool refused                            = false;
    if (record != nullptr &&
        record->staticAccessFoldRefusal != GCT::TypedTree::TypedNode::StaticKeyFoldRefusal::None) {
        // The key is a call the checker evaluated and refused; the call's own diagnostic is
        // reported here from the recorded refusal, without evaluating the key again.
        using RecordRefusal = GCT::TypedTree::TypedNode::StaticKeyFoldRefusal;
        FoldedCall folded;
        folded.call   = record->staticAccessFoldCall;
        folded.reason = record->staticAccessFoldReason;
        switch (record->staticAccessFoldRefusal) {
        case RecordRefusal::ArgumentNotConstant:
            folded.refusal = FoldRefusal::ArgumentNotConstant;
            break;
        case RecordRefusal::HasEffects:
            folded.refusal = FoldRefusal::HasEffects;
            break;
        case RecordRefusal::TooDeep:
            folded.refusal = FoldRefusal::TooDeep;
            break;
        case RecordRefusal::ResultNotConstantKind:
            folded.refusal = FoldRefusal::ResultNotConstantKind;
            break;
        case RecordRefusal::NotEvaluable:
            folded.refusal = FoldRefusal::NotEvaluable;
            break;
        case RecordRefusal::None:
            break;
        }
        reportFoldRefusal(folded, gct);
    }
    std::optional<std::string> key;
    if (record != nullptr) {
        // A static expansion round's key is recorded under the round path the checker walked; an
        // exact path wins over a loop's `kAnyRound` record, which stands for every round of a loop
        // the checker could not count. Outside every round the ordinary record holds the key.
        if (!record->staticAccessRoundKeys.empty()) {
            const auto *byPath = &record->staticAccessRoundKeys;
            std::optional<std::string> found;
            bool hit = false;
            if (const auto exact = byPath->find(typeOfRounds_); exact != byPath->end()) {
                found = exact->second;
                hit   = true;
            } else {
                for (const auto &[path, value] : *byPath) {
                    if (path.size() != typeOfRounds_.size()) {
                        continue;
                    }
                    bool matches = true;
                    for (size_t i = 0; i < path.size(); ++i) {
                        if (!path[i].matches(typeOfRounds_[i])) {
                            matches = false;
                            break;
                        }
                    }
                    if (matches) {
                        found = value;
                        hit   = true;
                        break;
                    }
                }
            }
            if (hit) {
                if (found.has_value()) {
                    key = found;
                } else {
                    refused = true;
                }
            }
        }
        if (!refused && !key.has_value()) {
            if (record->staticAccessKeyRefused) {
                refused = true;
            } else {
                key = record->staticAccessKey;
            }
        }
    }
    if (refused) {
        // The checker settled the key with the shared evaluator and already reported the refusal.
        throw BuildAbortException();
    }
    if (!key.has_value()) {
        // The access the checker left unsettled: it recorded no key and no refusal for it. Those
        // are the bodies and shapes its walk does not type yet -- a lambda whose pack the position
        // completes, a call through a function value, an array whose extent the checker's type
        // does not state. The key is read through the same shared evaluator function the
        // checker's key walk calls, with the names this body's build holds; the builder writes no
        // record, and a key the checker settled is never recomputed here.
        if (const auto data = compileTimeKeyData(keyNode); data.has_value() && *data != nullptr) {
            key = keyTextOfData(*data);
        }
    }
    if (!key.has_value()) {
        const std::string subject = keyNode != nullptr && keyNode->type() == GCT::NodeKind::LINK
                                        ? writtenCallName(keyNode)
                                    : keyNode != nullptr && keyNode->type() == GCT::NodeKind::DREF
                                        ? keyNode->name()
                                        : std::string("expression");
        if (ruleRhsStaticRefusal_) {
            // An ordinary rule's right side: the key the graph builder cannot settle is why this
            // application is void, worded by the refusal the checker would report.
            LEAVE("SACC");
            return staticRefusalNode(
                gct,
                camel::core::error::DiagnosticBuilder::of(SemanticDiag::StaticAccessNotConstant)
                    .commit(subject)
                    .message);
        }
        diags_->of(SemanticDiag::StaticAccessNotConstant)
            .atOrigin(keyNode != nullptr ? keyNode->origin() : gct->origin())
            .commit(subject);
        throw BuildAbortException();
    }

    const bool dropped = gct == unusedStatement_;
    // A build-time tuple has no container node to project from: `ts.[j]` is the element node
    // itself, chosen here. No FILL and no ACCS are built.
    const std::any targetRes = visit(gct->staticAccessTarget());
    if (targetRes.type() == typeid(StaticTuple)) {
        const StaticTuple &tuple = any_cast<const StaticTuple &>(targetRes);
        uint32_t index           = 0;
        const char *begin        = key->data();
        const char *end          = begin + key->size();
        const auto parsed        = std::from_chars(begin, end, index);
        if (parsed.ec != std::errc() || parsed.ptr != end || index >= tuple.elements.size()) {
            diags_->of(SemanticDiag::StaticAccessIndexOutOfRange)
                .atOrigin(gct->origin())
                .commit(*key, tuple.type->toString(), std::to_string(tuple.elements.size()));
            throw BuildAbortException();
        }
        if (dropped) {
            LEAVE("SACC");
            return nullptr;
        }
        LEAVE("SACC");
        return tuple.elements[index];
    }
    // The target is still built when the access is dropped, so that a call in it keeps its
    // effects; only the member read is left out.
    node_handle_t target = valueNodeOf(targetRes);
    if (target == nullptr) {
        diags_->of(SemanticDiag::StaticAccessNotInternal)
            .atOrigin(gct->origin())
            .commit(std::string("void"));
        throw BuildAbortException();
    }
    Type *subject = nodeTypeOf(target);

    Type *fieldType     = nullptr;
    bool byIndex        = false;
    uint32_t index      = 0;
    std::string fieldId = *key;
    if (subject->code() == TypeCode::Struct) {
        auto *structType = tt::as_ptr<StructType>(subject);
        const auto found = structType->findField(*key);
        if (!found.has_value()) {
            diags_->of(SemanticDiag::StaticAccessUnknownField)
                .atOrigin(gct->origin())
                .commit(*key, subject->toString());
            throw BuildAbortException();
        }
        fieldType = structType->typeAt(found.value());
        fieldId   = std::string(structType->fieldName(found.value()));
    } else if (subject->code() == TypeCode::Tuple && tree::isInternal(subject)) {
        auto *tupleType   = tt::as_ptr<TupleType>(subject);
        const char *begin = key->data();
        const char *end   = begin + key->size();
        const auto parsed = std::from_chars(begin, end, index);
        if (parsed.ec != std::errc() || parsed.ptr != end || index >= tupleType->size()) {
            diags_->of(SemanticDiag::StaticAccessIndexOutOfRange)
                .atOrigin(gct->origin())
                .commit(*key, subject->toString(), std::to_string(tupleType->size()));
            throw BuildAbortException();
        }
        fieldType = tupleType->typeAt(index);
        byIndex   = true;
    } else {
        diags_->of(SemanticDiag::StaticAccessNotInternal)
            .atOrigin(gct->origin())
            .commit(subject->toString());
        throw BuildAbortException();
    }

    if (dropped) {
        LEAVE("SACC");
        return nullptr;
    }

    // `t.[n].[m]` inside a `static for`: every inner round reads the same parent, which is the
    // same node, so the access is made once and reused. The field was validated above; a target
    // that makes a fresh node per visit (a `var` read, a call) never matches an earlier round.
    const std::string cacheKey = byIndex ? ("#" + std::to_string(index)) : ("." + fieldId);
    if (staticExpansionDepth_ > 0) {
        const auto found = staticAccessCache_.find({target, cacheKey});
        if (found != staticAccessCache_.end()) {
            LEAVE("SACC");
            return found->second;
        }
    }

    // The tuple key is the `uint32_t` index and the struct key its field name: the nodes a
    // comprehension over `fields T` builds for the same tree.
    node_handle_t accsNode = byIndex ? memberReadNodeOf(target, fieldType, index, gct)
                                     : memberReadNodeOf(target, fieldType, fieldId, gct);
    registerNodeOrigin(context_, accsNode, gct, "gir.accs.static");
    if (staticExpansionDepth_ > 0) {
        staticAccessCache_[{target, cacheKey}] = accsNode;
    }
    LEAVE("SACC");
    return accsNode;
}

void Builder::noteInstantiationChain(camel::core::error::DiagnosticBuilder &builder) const {
    for (size_t i = instanceFrames_.size(); i-- > 0;) {
        const InstanceFrame &frame = instanceFrames_[i];
        std::string line           = "in " + frame.display;
        for (size_t b = 0; b < frame.bindings.size(); ++b) {
            line +=
                (b == 0 ? "  " : ", ") + frame.bindings[b].first + " = " + frame.bindings[b].second;
        }
        if (i == 0) {
            // The outermost instance is the one the program asked for: its call is in the
            // program, and names where the chain starts.
            const std::string location = sourceLocationOf(frame.callOrigin);
            if (!location.empty()) {
                line += "  " + location;
            }
        }
        builder.note(line);
    }
}

void Builder::reportStaticError(
    const camel::core::type::StaticErrorType *failure, camel::source::origin_id_t origin) {
    camel::core::error::DiagnosticBuilder builder = diags_->of(SemanticDiag::StaticError);
    builder.atOrigin(origin);
    for (const std::string &function : failure->functions()) {
        builder.note("in " + function);
    }
    noteInstantiationChain(builder);
    builder.commit(failure->message());
    throw BuildAbortException();
}

node_handle_t Builder::staticRefusalNode(const GCT::node_ptr_t &at, const std::string &message) {
    // The value is the fault the step would raise: `fail('RuleRightSide', message)`, a call of the
    // operator that has no value (`never`) and that faults when it is applied. A rule's right side
    // is built once per application, and this node is what that build reads where it would have
    // read the step's result: the engine builds the right side's value and the fault abandons the
    // application, with the message as the reason (reference rules 3.5, expressions 10).
    node_handle_t kind = currGraph_->addStaticDataNode(
        tt::as_shared<Data>(std::make_shared<StringData>("RuleRightSide")));
    node_handle_t text =
        currGraph_->addStaticDataNode(tt::as_shared<Data>(std::make_shared<StringData>(message)));
    node_handle_t failure = currGraph_->addOperNode(
        camel::core::type::Type::Never(),
        std::string_view(camel::core::kFailOperatorUri));
    linkNodes(LinkType::Norm, kind, failure);
    linkNodes(LinkType::Norm, text, failure);
    stampPermissions(failure);
    registerNodeOrigin(context_, failure, at, "gir.static.refusal");
    return failure;
}

node_handle_t Builder::visitStaticErrorNode(const GCT::node_ptr_t &gct) {
    ENTER("SERR");
    // The message is the literal the library wrote, printed as it is: it is the library's own
    // failure, and nothing of the compiler's wording stands in front of it
    // (types/structure.cn.md 2.6).
    std::string message;
    if (gct->size() > 0 && gct->at(0) != nullptr && gct->at(0)->type() == GCT::NodeKind::DATA) {
        const data_ptr_t &data = gct->at(0)->data();
        if (const auto text = std::dynamic_pointer_cast<StringData>(data)) {
            message = text->data();
        }
    }
    camel::core::error::DiagnosticBuilder builder = diags_->of(SemanticDiag::StaticError);
    builder.atOrigin(gct->origin());
    noteInstantiationChain(builder);
    if (ruleRhsStaticRefusal_) {
        // An ordinary rule's right side: the library's own refusal is this application's reason,
        // not a failure of the program.
        LEAVE("SERR");
        return staticRefusalNode(gct, message);
    }
    builder.commit(message);
    LEAVE("SERR");
    throw BuildAbortException();
}

void Builder::recordStaticBinding(const std::string &name, const std::string &value) {
    if (!instanceFrames_.empty()) {
        instanceFrames_.back().bindings.emplace_back(name, value);
    }
}

size_t Builder::staticBindingMark() const {
    return instanceFrames_.empty() ? 0 : instanceFrames_.back().bindings.size();
}

void Builder::restoreStaticBindings(size_t mark) {
    if (!instanceFrames_.empty() && instanceFrames_.back().bindings.size() > mark) {
        instanceFrames_.back().bindings.resize(mark);
    }
}

} // namespace camel::compile::gir
