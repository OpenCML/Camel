// Copyright (c) the OpenCML Organization
// SPDX-License-Identifier: MIT

/*
 * A write: `a op= b` (compoundAssignmentByRebinding), a write through a path -- `v.f = e`,
 * `v[i] = e` (pathAssignmentOf) -- and the ASSIGN node itself, the rebinding of a `var`
 * (ssaAssignmentOf, visitAssignNode, makeStoreOperator, storeOperatorOrigin).
 */

#include "builder.h"
#include "builder_helpers.h"
#include "builder_support.h"
#include "typecheck/report.h"

#include "camel/compile/draft_fields.h"
#include "camel/compile/gir/static_function.h"
#include "camel/core/context/context_fwd.h"
#include "camel/core/data/primary.h"
#include "camel/core/numeric_convert.h"
#include "camel/core/operator.h"
#include "camel/core/operator_names.h"
#include "camel/core/rtdata/string.h"
#include "camel/core/type/composite/stream.h"
#include "camel/core/type/composite/tuple.h"
#include "camel/execute/entry_args.h"
#include "camel/execute/fault_isolation.h"
#include "camel/runtime/control.h"
#include "camel/runtime/graph.h"
#include "camel/utils/log.h"
#include "camel/utils/scope.h"
#include "camel/utils/str.h"
#include "camel/utils/type.h"
#include "core/module/entity_internal.h"

#include "camel/core/operator_traits.h"
#include "camel/core/type/collection.h"
#include "camel/core/type/composite/array.h"
#include "camel/core/type/other.h"

#include <algorithm>
#include <atomic>
#include <cctype>
#include <set>
#include <stdexcept>
#define DEBUG_LEVEL -1

using namespace std;
using namespace camel::core::error;
using namespace camel::core::context;
using namespace camel::core::module;
using namespace camel::core::data;
using namespace camel::core::type;

namespace camel::compile::gir {
const GCT::TypedTree::TypedNode *
Builder::recordedCompoundOperator(const GCT::node_ptr_t &source, const std::string &group) const {
    const GCT::TypedTree::TypedNode *record = source != nullptr ? typedRecordOf(source) : nullptr;
    if (record == nullptr || record->resolution == nullptr ||
        record->resolution->status != GCT::TypedTree::ResolutionRecord::Status::Selected ||
        record->selected.kind == GCT::TypedTree::SelectedDecl::Kind::None) {
        return nullptr;
    }
    // The written `op=` group has no rules to select (a compound write the checker keeps on it is
    // a NoMatch), so a selected rule of another group is not this write's plain operator. A
    // program's own operator body and a native declaration carry no group identity: a selected
    // one on a compound write is the plain operator.
    const OperatorGroup *owner = record->selected.resolvedOperator.group;
    if (owner != nullptr && owner->name() != group) {
        return nullptr;
    }
    return record;
}

Type *Builder::recordedPlainOperatorParameter(
    const GCT::node_ptr_t &source, const std::string &group, size_t index) const {
    const GCT::TypedTree::TypedNode *record = recordedCompoundOperator(source, group);
    if (record == nullptr || record->selected.signature == nullptr ||
        index >= record->selected.signature->normTypesCount()) {
        return nullptr;
    }
    Type *parameter = record->selected.signature->normTypeAt(index);
    // A parameter that still names a type variable gives its operand no type here: the answer
    // the instance gives it is the instance's, not the declaration record's.
    return parameter != nullptr && !camel::core::type::containsTypeVar(parameter) ? parameter
                                                                                  : nullptr;
}

void Builder::attachRecordedOperator(
    const GCT::node_ptr_t &call, const GCT::TypedTree::TypedNode *record) {
    if (call == nullptr || record == nullptr || record->resolution == nullptr || tree_ == nullptr) {
        return;
    }
    const GCT::Tree::NodeId id = tree_->idOf(call);
    if (id == GCT::Tree::kInvalidNodeId) {
        return;
    }
    // The record is copied before the entry is taken: the entry may add to the record table and
    // move the source record.
    const std::shared_ptr<GCT::TypedTree::ResolutionRecord> resolution = record->resolution;
    const GCT::TypedTree::SelectedDecl selected                        = record->selected;
    GCT::TypedTree::TypedNode &node                                    = tree_->typed().entry(id);
    node.resolution                                                    = resolution;
    node.selected                                                      = selected;
}

node_handle_t Builder::compoundAssignmentByRebinding(
    const std::string &group, const GCT::node_ptr_t &gct, const std::vector<Argument> &operands,
    const type_vec_t &normTypes) {
    // `a op= b` is `a = a op b` (design principles 6.2): one rule for every type, whoever
    // declared it — a number's built-in `+`, a `+` the tensor module declares for a numeric
    // array, an `operator +` of the program. What the compound assignment follows is that
    // operator, so what is asked of it is what design principles 6.2 says: that `a op b` be
    // defined for these operands, and that `a = a op b` be a legal assignment — the value the
    // operator gives fits `a`'s type where the assignment would put it (an addition broadcasts
    // `f32[]` and `f32[2]` to `f32[2]`, which a `var` holding `f32[]` takes). `int[]` has no
    // `+`, and a `+` whose value no assignment to `a` would accept is not a `+=` either; both
    // are refused here, and the call reports the compound assignment the program wrote.
    const auto plainGroup = camel::core::plainGroupOfCompoundAssignment(group);
    if (!plainGroup || operands.size() != 2 || normTypes.size() != operands.size()) {
        return nullptr;
    }
    const std::string plainName(*plainGroup);
    // The checker resolved the plain operator at the assignment node and recorded its answer
    // there: a selected plain group is the whole availability question -- what the builder used
    // to ask the group again (`plainOperatorAvailableFor`) -- and the rebuilt call reads that
    // record as its own (below). Without such a record (a target the checker keeps on the
    // written `op=` group) the group is asked as before.
    const GCT::TypedTree::TypedNode *recorded =
        recordedCompoundOperator(compoundAssignmentSource_, plainName);
    if (recorded == nullptr && !plainOperatorAvailableFor(plainName, operands, normTypes)) {
        return nullptr;
    }
    // A literal the checker read in the plain operator's type (the other operand's, or its element
    // type) is built in that type here too: the store built the written value in its own type
    // before the operator was the question, and the plain operator's call is the reading the
    // record names.
    std::vector<Argument> inputs = operands;
    type_vec_t inputTypes        = normTypes;
    if (recorded != nullptr) {
        adaptLiteralOperands(plainName, inputs, inputTypes, gct);
    }
    // `a`'s type as the operator of `a op b` sees it: the two are compared where the operator
    // is resolved, so the comparison asks about one and the same reading of the type.
    Type *target = valueTypeOf(normTypes[0]);
    const auto make = [&](GCT::node_ptr_t node) {
        node->setOrigin(gct->origin());
        return node;
    };
    // The value keeps the compound operator's own origin: what a fault of the operator is
    // reported at is the `%=` as written (a `%=` by zero is a DivisionByZero at the `%=`,
    // test/plans/feat/linear/operators.plan.toml). The write keeps the statement's, so the
    // statement is still the whole assignment where something asks for it (the LSP's
    // navigation, test/plans/feat/tools/lsp.plan.toml).
    const auto makeOperator = [&](GCT::node_ptr_t node) {
        node->setOrigin(
            gct->size() > 0 && gct->at(0) != nullptr ? gct->at(0)->origin() : gct->origin());
        return node;
    };
    // The right operand is evaluated once: it was built already, and is named here.
    const std::string right = bindTemporary(inputs[1].node);
    // The place is read as it is written, by the link below: `a op= b` reads `a` with the read
    // `a = a op b` reads it with, built where that reading is built and settled by the same rule
    // (design principles 2.1, 3.5: whether the read keeps the place's array for the store to
    // write in place is the memory plan's question, Builder::markNonRetainingReads). The place is
    // written again rather than named from the operand the compound operator built, so that the
    // two spellings make their nodes in one order and write one graph; a place that is not a
    // variable of the program is built as written too, and its own report is the one given.
    GCT::node_ptr_t value = makeOperator(tree_->makeLink(2));
    *value << makeOperator(tree_->makeDRef(plainName));
    *value << cloneWithRecords(operands[0].expr);
    *value << make(tree_->makeDRef(right));
    // The rebuilt call is the plain operator the checker resolved at the assignment: it reads
    // that answer as its record and resolves nothing again.
    attachRecordedOperator(value, recorded);
    // The plain operator is resolved as one written by itself would be: this is where its
    // availability is settled for the arguments, and where its result type is known. A result
    // the assignment to `a` would not take is not this assignment's meaning, so the rebinding
    // does not apply and the compound assignment is reported as undefined, exactly as for a
    // type that has no plain operator at all.
    // A write of this shape reads the name it writes: what it stores is not a value nobody could
    // read, and the report of a dropped value stays off every link it rebuilds (ssaAssignmentOf).
    struct CompoundGuard {
        bool &flag;
        bool outer;
        explicit CompoundGuard(bool &f) : flag(f), outer(f) { flag = true; }
        ~CompoundGuard() { flag = outer; }
    } compoundGuard(inCompoundAssignment_);
    const node_handle_t plain = visitLinkNode(value);
    Type *result              = valueTypeOf(nodeTypeOf(plain));
    // A compound write is the `a = a op b` assignment: the operator's value has to fit the place
    // the write rebinds. The checker asked that of the type it read the target with -- the type a
    // `var` holds -- and recorded the answer at the assignment; the builder reads it there and
    // does not compare a second reading of the types (a `var`'s held type is open while its
    // present value's shape is fixed, so the two readings can differ). Without such a record the
    // group was asked here, and the answer is made here too.
    const bool fits = recorded != nullptr ? recorded->resolution->compoundResultFitsTarget
                                          : target != nullptr && result != nullptr &&
                                                target->assignableFrom(result);
    if (!fits) {
        return nullptr;
    }
    // The value the plain operator gave is named for the assignment, so that it is computed
    // once: the assignment stores what the operator answered.
    const std::string held = bindTemporary(plain);
    GCT::node_ptr_t assign = make(tree_->makeAssign(GCT::AssignmentForm::Plain));
    *assign << cloneWithRecords(operands[0].expr) << make(tree_->makeDRef(held));
    return visitAssignNode(assign);
}

oper_group_ptr_t Builder::importedOperatorGroupNamed(const std::string &name) {
    if (nodeAt(name).has_value() || genericAt(name).has_value() ||
        decoratedGraphAt(name).has_value()) {
        return nullptr;
    }
    if (auto graphs = graphsAt(name); graphs.has_value() && !graphs.value()->empty()) {
        return nullptr;
    }
    const auto entity = importedEntity(name);
    return entity.has_value() && entity->isOperGroup() ? entity->operGroup() : nullptr;
}

oper_group_ptr_t Builder::builtinOperatorGroupNamed(const std::string &name) {
    // The builtins module is the one place the prelude's `from` rules joined
    // (builder_modules.cpp: the rules of a prelude `from` are added to the built-in group of
    // their name), and it is reachable without any scope of the program: the same door
    // `kBuiltinPrefix` opens for the operators the compiler writes by name (visitDRefNode).
    const auto builtins = context_->importModule("");
    if (builtins == nullptr) {
        return nullptr;
    }
    const auto entity = builtins->getNativeEntity(Reference(name));
    return entity.has_value() && entity->isOperGroup() ? entity->operGroup() : nullptr;
}

namespace {

/// One place a path assignment writes: a field (`v.f`, `v.0`) or an element (`v[i]`).
struct PathStep {
    GCT::node_ptr_t node = {}; // the ACCS or __idx__ node, as written
    bool isIndex = false; // a field of a struct or tuple, or an element of an array
    size_t field = 0;     // the position of the field
    std::string selector; // the name of the index value of an element
    std::string base;     // the name of the value the step is applied to
    std::string value;    // the name of the value the step reads
};

} // namespace

/// Whether a name can be written back into through a path that starts at it: a `var`
/// (`ssaAssignmentOf`). The path assignment and the `var` argument side ask this one
/// question, so a writable path and a writable argument cannot drift apart (design principles 3.5).
bool Builder::isWritableNameRoot(const std::string &name) {
    // A name without a node is a function or an operator.
    if (!nodeAt(name).has_value()) {
        return false;
    }
    const node_handle_t variable = resolveNodeByRef(name);
    // A name the closure being built captured holds the value it had when the closure was made
    // (3.5): whatever its declaration is, nothing is written through it here. Asked first,
    // because the declaration's own answers -- the `var` built as a value is found through the
    // scopes around the closure -- are about the body that declares it, not about this one.
    if (closureCapturedName(variable)) {
        return false;
    }
    return ssa_.find(nodeScope_, name) != nullptr;
}
node_handle_t Builder::pathAssignmentOf(const GCT::node_ptr_t &gct) {
    // `v.f = e`, `v[i] = e`, `v[i].f += e` (design principles 3.5): the whole value of the
    // variable is rebound to a `set` chain, so everything downstream sees an ordinary
    // assignment of `v`:
    //   ASSIGN(<path>, e)  ->
    //   ASSIGN(Rebuilt, v, LINK(__set_index__, v, i, LINK(__set_field__, v[i], f, e)))
    // Each step of the path is read once, and each prefix of it is named, so that the chain
    // refers to the values the reads gave and to the places they came from.
    if (gct->type() != GCT::NodeKind::ASSIGN) {
        return nullptr;
    }
    // `=` or a compound assignment (`+=`), which is the plain operator over the place's value.
    const GCT::AssignmentForm form = gct->assignmentForm();
    std::optional<std::string_view> plainGroup;
    if (form == GCT::AssignmentForm::Compound) {
        plainGroup = camel::core::plainGroupOfCompoundAssignment(gct->assignmentOperator());
        if (!plainGroup.has_value()) {
            return nullptr;
        }
    } else if (form != GCT::AssignmentForm::Plain) {
        return nullptr; // the builder's own writes: this is not the program's path
    }
    // A compound write under a path is written as the plain operator over the place's value, and
    // the path steps are the operand's own (`y.f += e` writes `y.f`).
    const GCT::node_ptr_t &pathTarget = gct->assignmentTarget();
    const GCT::node_ptr_t &written    = gct->assignmentValue();
    const auto isDref                 = [](const GCT::node_ptr_t &node) {
        return node != nullptr && node->type() == GCT::NodeKind::DREF;
    };
    // The path, read from its leaf back to the variable it starts at, then in the order it is
    // written. A place is a field of a struct or tuple or an element of an array; anything else
    // (`s.0` on a string, `f().x`) is left to the call as written.
    std::vector<GCT::node_ptr_t> chain;
    GCT::node_ptr_t root = pathTarget;
    while (!isDref(root)) {
        const bool element = isElementPlace(root);

        if (root->type() != GCT::NodeKind::ACCS && !element) {
            return nullptr;
        }
        chain.push_back(root);
        root = element ? root->at(1) : root->at(0);
    }
    if (chain.empty()) {
        return nullptr; // `v = e`: the whole variable, which is the assignment as written
    }
    std::reverse(chain.begin(), chain.end());
    // The path starts at a variable: its whole value can be stored back into it.
    const std::string name = moduleLevelName(root->name());
    if (!isWritableNameRoot(name)) {
        return nullptr;
    }
    // `x.f = e` rebuilds the whole value and rebinds the name (`ssaAssignmentOf`).
    const SsaEnv::Entry *ssaTarget = ssa_.find(nodeScope_, name);
    if (ssaTarget == nullptr) {
        return nullptr;
    }
    Type *rootType = ssaTarget->type;
    if (rootType == nullptr) {
        return nullptr;
    }
    // The types along the path and what each step does.
    std::vector<PathStep> steps(chain.size());
    Type *type = rootType;
    for (size_t i = 0; i < chain.size(); ++i) {
        PathStep &built = steps[i];
        built.node      = chain[i];
        if (chain[i]->type() == GCT::NodeKind::ACCS) {
            if (type->code() == TypeCode::Struct) {
                const auto *structType = tt::as_ptr<StructType>(type);
                const auto index       = structType->findField(chain[i]->accessKey());
                if (!index.has_value()) {
                    return nullptr; // the read reports the field that does not exist
                }
                built.field = *index;
                type        = structType->typeAt(*index);
            } else if (type->code() == TypeCode::Tuple) {
                const auto *tupleType = tt::as_ptr<TupleType>(type);
                if (chain[i]->accessIndex() >= tupleType->size()) {
                    return nullptr; // the read reports the element past the end
                }
                built.field = chain[i]->accessIndex();
                type        = tupleType->typeAt(built.field);
            } else {
                return nullptr;
            }
        } else {
            if (type->code() != TypeCode::Array) {
                return nullptr; // an element of a tuple or struct by a runtime index
            }
            built.isIndex = true;
            type          = tt::as_ptr<ArrayType>(type)->elemType();
        }
    }
    // The name's value where the write stands: the value the round wrote before this write, or the
    // port, for a state a loop head carries.
    node_handle_t rootRead = ssa_.valueOf(ssaTarget);
    const auto make        = [&](GCT::node_ptr_t node, const GCT::node_ptr_t &at) {
        node->setOrigin(at->origin());
        return node;
    };
    steps.front().base = bindTemporary(rootRead);
    for (size_t i = 0; i < steps.size(); ++i) {
        PathStep &step     = steps[i];
        node_handle_t read = nullptr;
        if (step.isIndex) {
            // The index is a value of the program: evaluated once, and named for the set below.
            node_handle_t indexValue = visitOperand(step.node->at(2), step.node);
            if (isDrefNode(indexValue) || boundWithArgs_.contains(indexValue)) {
                rejectNameWithoutValue(indexValue, "the index", step.node->at(2));
            }
            step.selector = bindTemporary(indexValue);
            if (i + 1 == steps.size() && !plainGroup.has_value()) {
                // The last place is written, not read: its current value is nobody's, and a read
                // of it would be a second reader of the array the write is about to replace.
                continue;
            }
            GCT::node_ptr_t call = make(tree_->makeLink(2), step.node);
            *call << make(
                         tree_->makeDRef(std::string(camel::core::subscriptOperatorGroup())),
                         step.node->at(0))
                  << make(tree_->makeDRef(step.base), step.node->at(1))
                  << make(tree_->makeDRef(step.selector), step.node->at(2));
            read = visitLinkNode(call);
        } else {
            if (i + 1 == steps.size() && !plainGroup.has_value()) {
                continue; // the last place is written, not read
            }
            GCT::node_ptr_t accs = step.node->accessByIndex()
                                       ? make(tree_->makeAccs(step.node->accessIndex()), step.node)
                                       : make(tree_->makeAccs(step.node->accessKey()), step.node);
            *accs << make(tree_->makeDRef(step.base), step.node->at(0));
            read = visitAccsNode(accs);
        }
        step.value = bindTemporary(read);
        if (i + 1 < steps.size()) {
            steps[i + 1].base = step.value;
        }
    }
    // The value written: the right-hand side for `=`, and for a compound assignment the plain
    // operator over the place's value and the right-hand side (which is therefore read once,
    // design principles 3.5). The right-hand side takes the type of the place, as it takes the
    // type of the variable in `v = e`.
    std::string assigned;
    {
        ExpectedValueScope valueScope(expectedValueType_, type);
        node_handle_t right = visitOperand(written, gct);
        if (isDrefNode(right) || boundWithArgs_.contains(right)) {
            rejectNameWithoutValue(right, "the value", written);
        }
        if (plainGroup.has_value()) {
            // `a op= b` is `a = a op b`: the written value is read in the type the plain operator
            // reads it in beside the place's value -- a literal beside a tensor in the tensor's
            // element type, as the checker read it before its first selection. The place's own
            // type is the reading `v = e` would give it, not this operator's.
            std::vector<Argument> operands{
                {nullptr, nullptr, std::nullopt},
                {right, written, std::nullopt}};
            type_vec_t operandTypes{type, valueTypeOf(nodeTypeOf(right))};
            adaptLiteralOperands(std::string(*plainGroup), operands, operandTypes, gct);
            right                       = operands[1].node;
            const std::string rightName = bindTemporary(right);
            GCT::node_ptr_t plain       = make(tree_->makeLink(2), gct);
            *plain << make(tree_->makeDRef(std::string(*plainGroup)), gct)
                   << make(tree_->makeDRef(steps.back().value), chain.back())
                   << make(tree_->makeDRef(rightName), written);
            // The checker recorded the plain operator's answer at the assignment this rebuilds.
            attachRecordedOperator(plain, recordedCompoundOperator(gct, std::string(*plainGroup)));
            right = visitLinkNode(plain);
        }
        // The value enters the place's type as it enters a declaration's and a parameter's
        // (`acc.best = hi` with `best: float?`): one relation, entersImplicitly.
        Type *valueType = valueTypeOf(nodeTypeOf(right));
        if (type != nullptr && valueType != nullptr && !type->equals(valueType) &&
            entersImplicitly(type, valueType)) {
            if (node_handle_t entered = checkValue(right, type, written)) {
                right = entered;
            }
        }
        assigned = bindTemporary(right);
    }
    // The set chain, from the deepest place to the variable.
    GCT::node_ptr_t value = make(tree_->makeDRef(assigned), written);
    for (size_t i = steps.size(); i-- > 0;) {
        const PathStep &step = steps[i];
        GCT::node_ptr_t call = make(tree_->makeLink(3), step.node);
        if (step.isIndex) {
            GCT::node_ptr_t applied = make(tree_->makeDRef(step.base), step.node->at(1));
            *call << make(internalOperatorDref(camel::core::oper::SetIndex), step.node->at(0))
                  << applied << make(tree_->makeDRef(step.selector), step.node->at(2)) << value;
            recordMadeCallOperator(call, internalOperatorGroup(camel::core::oper::SetIndex));
        } else {
            GCT::node_ptr_t field = make(
                tree_->makeData(std::make_shared<LongData>(static_cast<int64_t>(step.field))),
                step.node);
            *call << make(internalOperatorDref(camel::core::oper::SetField), step.node->at(0))
                  << make(tree_->makeDRef(step.base), step.node->at(0)) << field << value;
            recordMadeCallOperator(call, internalOperatorGroup(camel::core::oper::SetField));
        }
        value = call;
    }
    // The write of the whole variable: the builder's own rebuild (`Rebuilt`).
    GCT::node_ptr_t rebinding = make(tree_->makeAssign(GCT::AssignmentForm::Rebuilt), gct);
    *rebinding << cloneWithRecords(root) << value;
    return visitAssignNode(rebinding);
}

node_handle_t Builder::draftFieldAssignmentOf(const GCT::node_ptr_t &gct) {
    // `d.exit = c`, `d.ports = ps`, `d.ports[i] = p` (docs/design/graph-editing/edit.cn.md 3): the
    // exit node and the parameter ports are a draft's own fields, so the write is an edit of the
    // draft -- the graph module's field operator -- and not a value's field being rebuilt. The
    // draft is the `var` the block binds, the field is the member name the program wrote, and the
    // value enters the field's type (`Node` for the exit and one place of the port list, `Node[]`
    // for the list). A compound assignment is not this: `d` has no `+`/`+=` of its own, and the
    // operator it names is the one that refuses it. Anything else is a write this does not answer.
    if (gct == nullptr || gct->type() != GCT::NodeKind::ASSIGN ||
        gct->assignmentForm() != GCT::AssignmentForm::Plain) {
        return nullptr;
    }
    const GCT::node_ptr_t &target  = gct->assignmentTarget();
    const GCT::node_ptr_t &written = gct->assignmentValue();
    if (target == nullptr || written == nullptr) {
        return nullptr;
    }
    std::vector<GCT::node_ptr_t> path;
    GCT::node_ptr_t root = target;
    while (root != nullptr && root->type() != GCT::NodeKind::DREF) {
        const bool element = isElementPlace(root);
        if (root->type() != GCT::NodeKind::ACCS && !element) {
            return nullptr;
        }
        path.push_back(root);
        root = element ? root->at(1) : root->at(0);
    }
    if (root == nullptr || root->type() != GCT::NodeKind::DREF || path.empty()) {
        return nullptr;
    }
    const std::string name = moduleLevelName(root->name());
    if (!isWritableNameRoot(name)) {
        return nullptr;
    }
    const SsaEnv::Entry *ssaTarget = ssa_.find(nodeScope_, name);
    if (ssaTarget == nullptr || !isDraftHandleType(ssaTarget->type)) {
        return nullptr;
    }
    std::reverse(path.begin(), path.end());
    const GCT::node_ptr_t &field = path.front();
    if (field->type() != GCT::NodeKind::ACCS || field->accessByIndex()) {
        return nullptr;
    }
    const std::optional<DraftField> named = draftFieldOf(field->accessKey());
    if (!named.has_value()) {
        return nullptr;
    }
    DraftField place = *named;
    if (place == DraftField::Ports && path.size() == 2 && isElementPlace(path[1])) {
        place = DraftField::Port;
    } else if (path.size() != 1) {
        return nullptr;
    }
    Type *placeType = draftFieldType(place);
    if (placeType == nullptr) {
        return nullptr;
    }
    const camel::core::ConstructedOperators &constructed = camel::core::constructedOperators();
    const camel::core::OperId oper = place == DraftField::Exit    ? constructed.graphDraftSetExit
                                     : place == DraftField::Ports ? constructed.graphDraftSetPorts
                                                                  : constructed.graphDraftSetPort;
    // The draft the write names: the value the name holds where the write stands.
    const node_handle_t draft = ssa_.valueOf(ssaTarget);
    if (draft == nullptr) {
        return nullptr;
    }
    // The value written stands in the field's type, as a `var`'s value stands in the variable's
    // (`ssaAssignmentOf`): a value of another type is refused where the write is written.
    node_handle_t value{};
    {
        ExpectedValueScope valueScope(expectedValueType_, placeType);
        value = argumentNodeOf(visit(written), written);
    }
    GUARD(value != nullptr, "The value a draft field write writes is built.");
    Type *have = valueTypeOf(nodeTypeOf(value));
    if (have == nullptr || !placeType->equals(have)) {
        node_handle_t entered = have != nullptr ? checkValue(value, placeType, written) : nullptr;
        if (entered == nullptr) {
            camel::compile::typecheck::reportNoMatchingFunction(
                *diags_,
                gct->origin(),
                have != nullptr ? have->toString() : std::string("void"),
                "'=' takes a value of the draft field's own type: " + placeType->toString());
            throw BuildAbortException();
        }
        value = entered;
    }
    // The place of a port list is an int: `d.ports[i]` names a place the list holds now.
    node_handle_t index{};
    if (place == DraftField::Port) {
        const GCT::node_ptr_t &indexAt = path[1]->at(2);
        index                          = visitOperand(indexAt, path[1]);
        if (isDrefNode(index) || boundWithArgs_.contains(index)) {
            rejectNameWithoutValue(index, "the index", indexAt);
        }
        Type *indexType = index != nullptr ? valueTypeOf(nodeTypeOf(index)) : nullptr;
        if (indexType == nullptr || indexType->code() != TypeCode::Int64) {
            node_handle_t entered =
                indexType != nullptr ? checkValue(index, Type::Int64(), indexAt) : nullptr;
            if (entered == nullptr) {
                camel::compile::typecheck::reportNoMatchingFunction(
                    *diags_,
                    indexAt->origin(),
                    indexType != nullptr ? indexType->toString() : std::string("void"),
                    "'[]' takes an int index: " + Type::Int64()->toString());
                throw BuildAbortException();
            }
            index = entered;
        }
    }
    // The field operator takes the values the write gives it: the draft, the place of a port list,
    // and the value. Each is already a value of this graph, so it enters as the name a temporary
    // binds; the call is built the way a written call is, so its statement order and its operands
    // are the builder's own (`Builder::visitLinkNode`).
    const std::string draftName = bindTemporary(draft);
    const std::string valueName = bindTemporary(value);
    std::string indexName;
    if (place == DraftField::Port) {
        indexName = bindTemporary(index);
    }
    GCT::node_ptr_t call = tree_->makeLink(place == DraftField::Port ? 3 : 2);
    call->setOrigin(gct->origin());
    *call << internalOperatorDref(oper) << tree_->makeDRef(draftName);
    if (place == DraftField::Port) {
        *call << tree_->makeDRef(indexName);
    }
    *call << tree_->makeDRef(valueName);
    return visitLinkNode(call);
}

node_handle_t Builder::ssaAssignmentOf(const GCT::node_ptr_t &gct) {
    // `x = e` where `x` is a `var` built as a value. The name
    // stands for a value, so the write is the value: `e` is built where the store would have put
    // it -- in the type the cell would have held, so a value of another type is refused as it was
    // -- and the name is rebound to it. Nothing is stored, and no cell is read or written, which
    // is the whole of the difference: what the cell did by being overwritten, the binding does by
    // being replaced.
    // The assignment as written, and the one a path rebuilds: that one says so in its form
    // (AssignmentForm::Rebuilt) and is the same write (pathAssignmentOf).
    if (gct->type() != GCT::NodeKind::ASSIGN) {
        return nullptr;
    }
    const GCT::AssignmentForm form = gct->assignmentForm();
    if (form != GCT::AssignmentForm::Plain && form != GCT::AssignmentForm::Rebuilt) {
        return nullptr;
    }
    const GCT::node_ptr_t &target = gct->assignmentTarget();
    if (target == nullptr || target->type() != GCT::NodeKind::DREF) {
        // `x.f = e` and `x[i] = e`: pathAssignmentOf rebuilds the whole value and writes the
        // variable, which comes back here as a plain assignment of the name.
        return nullptr;
    }
    const std::string name       = moduleLevelName(target->name());
    const SsaEnv::Entry *binding = ssa_.find(nodeScope_, name);
    if (binding == nullptr) {
        return nullptr;
    }
    // A write inside a closure of a name the body around it declared: the closure holds the value
    // the name had where it was made, and a value has nowhere to write (design principles 3.5). The
    // name the closure reads is its capture port, and the capture's rule answers the write.
    if (ssa_.valueOf(binding) != nullptr &&
        nodeGraphOf(ssa_.valueOf(binding)) != currGraph_.get()) {
        requireCapturedNameWritable(resolveNodeByRef(name));
    }
    const GCT::node_ptr_t &written = gct->assignmentValue();
    Type *held                     = binding->type;
    node_handle_t value{};
    {
        ExpectedValueScope writeScope(expectedValueType_, held);
        value = argumentNodeOf(visit(written), written);
    }
    GUARD(value != nullptr, "The value a write writes is built.");
    Type *have = valueTypeOf(nodeTypeOf(value));
    if (held != nullptr && have != nullptr && !held->equals(have)) {
        node_handle_t entered = checkValue(value, held, written);
        if (entered == nullptr) {
            // What the store refused: a value the variable cannot hold is not a value of the
            // variable, and the assignment is refused where it is written.
            camel::compile::typecheck::reportNoMatchingFunction(
                *diags_,
                gct->origin(),
                have != nullptr ? have->toString() : std::string("void"),
                "'=' takes a value of the variable's own type: " + held->toString());
            throw BuildAbortException();
        }
        value = entered;
    }
    // A write that came from `a op= b` is not reported: the compound assignment reads the name it
    // writes, so the report of a dropped value never stood on it (storedValueIsRead answered for
    // the cell), and it does not stand on it here. A write a path rebuilds (`x.f = e`) is skipped
    // for the same reason: that rebuild reads `x`.
    const bool reportable = !inCompoundAssignment_ && form == GCT::AssignmentForm::Plain;
    if (value != nullptr && reportable) {
        // The write is reported where the operator stands -- the `=` the program wrote -- which is
        // the place the store's own reference carries (storeOperatorOrigin); the value's own origin
        // is where the value begins.
        const camel::source::origin_id_t at = storeOperatorOrigin(gct);
        ssa_.noteWrite(value, at != camel::source::kInvalidOriginId ? at : gct->origin());
    }
    ssa_.rebind(nodeScope_, name, value);
    // The write is the round's next state where a loop head carries the name as a value:
    // the head's phi takes it (noteLoopStateWrite).
    noteLoopStateWrite(name, value);
    return value;
}

void Builder::noteLoopStateWrite(const std::string &name, node_handle_t value) {
    // For a `var` the loop head carries as a value, the round's next state is the value just
    // written. The write itself can stand anywhere in the body -- a statement of the body's block,
    // an arm of a branch inside it (where the merge is the value), or a loop body inside it (where
    // that head's value is) -- and each of those hands the value to this head when it is done, so
    // every path that finishes a write calls this one. A name no head of this build carries is not
    // loop state: the environment holds no port for it and nothing is recorded.
    if (value == nullptr) {
        return;
    }
    if (const node_handle_t port = ssa_.portOf(nodeScope_, name); port != nullptr) {
        loopStateWrites_[port] = value;
    }
}

node_handle_t Builder::visitAssignNode(const GCT::node_ptr_t &gct) {
    // A write (NodeKind::ASSIGN) is not a call. A write of a name is a rebinding (ssaAssignmentOf)
    // and a write through a path rebuilds the whole value and rebinds the name (pathAssignmentOf);
    // nothing is stored. What reaches the call below is a write whose target is no `var` -- the
    // call is what reports it.
    ENTER("ASSIGN");
    ExpectedValueScope assignScope(expectedValueType_, nullptr);
    const UnusedStatementScope unusedScope(unusedStatement_, nullptr);
    // A draft's own fields are written as the draft's edit, not as a value's field being rebuilt:
    // `d.exit = c`, `d.ports = ps`, `d.ports[i] = p` are the graph module's field operators.
    if (node_handle_t assigned = draftFieldAssignmentOf(gct)) {
        LEAVE("ASSIGN");
        return assigned;
    }
    if (node_handle_t rebound = pathAssignmentOf(gct)) {
        LEAVE("ASSIGN");
        return rebound;
    }
    // A write to a `var` stores nothing: the name is rebound to the value the write builds, which
    // is what a read of the name after it takes. The write is a statement and gives no value of
    // its own -- the block whose tail it is gives none (the checking stage records that), and the
    // node built here stays the tail the block keeps for its effects. A dropped assignment is
    // reported as a dropped value (UnusedAssignedValue) rather than as a pure call whose result
    // nobody takes.
    if (node_handle_t written = ssaAssignmentOf(gct)) {
        discardedValues_.insert(written);
        LEAVE("ASSIGN");
        return written;
    }
    // What is left is a write of a target that is no `var`: the call is the one the write is
    // spelled as, and its form says which write this is.
    const GCT::AssignmentForm form  = gct->assignmentForm();
    GCT::node_ptr_t store           = tree_->makeLink(2);
    GCT::node_ptr_t storeOperator   = makeStoreOperator(gct);
    GCT::node_ptr_t storeValue      = cloneWithRecords(gct->assignmentValue());
    *store << storeOperator << cloneWithRecords(gct->assignmentTarget()) << storeValue;
    store->setOrigin(gct->origin());
    // The compound rewrite (`compoundAssignmentByRebinding`) reads the checker's record of the
    // plain operator from the assignment node the store is built for.
    struct CompoundSource {
        GCT::node_ptr_t &slot;
        GCT::node_ptr_t outer;
        CompoundSource(GCT::node_ptr_t &slot, const GCT::node_ptr_t &source)
            : slot(slot), outer(std::move(slot)) {
            slot = source;
        }
        ~CompoundSource() { slot = std::move(outer); }
    } compoundSource(compoundAssignmentSource_, gct);
    node_handle_t stored = visitLinkNode(store, form);
    LEAVE("ASSIGN");
    return stored;
}

GCT::node_ptr_t Builder::makeStoreOperator(const GCT::node_ptr_t &gct) {
    // The reference to the operator that writes the cell:
    //  - `=`, and the whole variable's rebuild of a path: the group of one overload per type,
    //    chosen by the arguments' types. It has no single id (an assignment the program may also
    //    write as `=`), so it stays by name -- the one place a name is the reference, and here it
    //    is the store's own name, not the write's. The name itself is `core::kAssignmentGroup`:
    //    the table in `operator_names.cpp` states it once, and this switch asks for it. The rebuild
    //    writes through that same name; a `$builtin::` prefix would only mark a name the compiler
    //    made and cost readers a prefix judgement of their own.
    //  - `op=`: the compound group, whose overload set is what says whether the write is defined
    //    for these types (the node carries it, see AssignmentForm::Compound).
    GCT::node_ptr_t dref = nullptr;
    switch (gct->assignmentForm()) {
    case GCT::AssignmentForm::Compound:
        dref = tree_->makeDRef(gct->assignmentOperator());
        break;
    case GCT::AssignmentForm::Rebuilt:
    case GCT::AssignmentForm::Plain:
        // One group for both: the whole variable's rebuild writes through the same assignment
        // group `=` names, and `core::kAssignmentGroup` is where the name is stated. The bare name
        // resolves to that same group; a `$builtin::` prefix would only mark a name the compiler made.
        dref = tree_->makeDRef(std::string(camel::core::kAssignmentGroup));
        break;
    }
    dref->setOrigin(storeOperatorOrigin(gct));
    return dref;
}

camel::source::origin_id_t Builder::storeOperatorOrigin(const GCT::node_ptr_t &gct) {
    // The place of the operator, not of the statement: the token the program wrote (`+=`), which
    // is where a fault of the operator is reported and where the compound rewrite reads it from
    // (compoundAssignmentByRebinding sets the plain operator's own origin from the callee's, so
    // that a `%=` by zero is reported at the `%=`). The node's own origin is the statement's.
    if (const auto *bundle = gctSemantic(context_, gct)) {
        for (const auto &part : bundle->parts) {
            if (part.role == camel::source::SemanticRole::Operator &&
                part.origin != camel::source::kInvalidOriginId) {
                return part.origin;
            }
        }
    }
    return gct->origin();
}

} // namespace camel::compile::gir
