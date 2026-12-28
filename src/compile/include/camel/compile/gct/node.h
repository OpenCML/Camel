// Copyright (c) the OpenCML Organization
// SPDX-License-Identifier: MIT

/*
 * Node: one node of the graph construction tree.
 *
 * Layout. A node is 32 bytes and has no virtual functions and no destructor:
 *
 *     kind (1) | flags (1) | tag (2) | child count (4)
 *     origin (8)                         the node's origin in the source mapping
 *     children (8)                       an array of child pointers in the tree's arena
 *     payload (8)                        what the kind carries, see below
 *
 * What a kind carries is spread over `payload`, `tag` and `flags`:
 *
 *     DATA              payload: the constant (a pointer to a shared_ptr the tree keeps)
 *     TYPE              payload: the type
 *     DECL              payload: the name; flag: a function is declared
 *     FUNC, NREF, DREF  payload: the name; FUNC flags: a decorated block, a body-less
 *                       declaration of a C++ operator; NREF flag: the declaration wrote the
 *                       name's type
 *     LINK, WITH        payload: the number of arguments written
 *     ASSIGN            children: the target, the value; tag: AssignmentForm; payload: the group
 *                       of the compound operator a `Compound` write follows (`__assn_add__`)
 *     ACCS              payload: the index, or the key when the flag is clear
 *     PICK              tag: BranchKind
 *     CASE              payload: the name bound; tag: CaseType
 *     CAST              payload: the target type; flag: written on a declaration
 *     EXIT              tag: ExitType
 *     EXEC              flags: sync block, scope of operands; tag: the numeric permissions
 *                       in force in it (design principles 8.5)
 *     EXPT              payload: the list of exported names
 *     LOOP              payload: the names of the state, then the name of the element with
 *                       `for`; tag: camel::core::LoopKind
 *     TMTCH             children: the subject type, then the TCASEs
 *     TCASE             tag: the shape mask; payload: the identity pattern types (if any) and the
 *                       tag patterns' names (if any);
 *                       child 0: the body; Tree::caseGuardOf: the guard, when it writes one
 *     SFOR              payload: the name of the walked entry, then the name of its type
 *                       (empty for `indices`); flag A: the generator is `indices`
 *     SLOOP             payload: the names of the state, then the name of the walked entry and
 *                       the name of its type (empty for `indices`); flag A: `indices`
 *     SCOMP             tag: 0 for `{ ... }`, 1 for `( ... )`, 2 for `T { ... }` (then child 1
 *                       is the type node naming `T`)
 *     EVAR              payload: the enum path text; child 0: the key expression
 *     VARI, ANNO, SACC  nothing
 *
 * Ownership and lifetime. Nodes are made by a Tree (tree.h) in its arena and are never freed
 * one by one: a node, its child array, the names it points to and the constants it refers to
 * live exactly as long as the Tree. A `node_ptr_t` is a plain pointer and owns nothing.
 * Names are interned by the tree, so two nodes of one tree with the same name point to the
 * same string.
 *
 * Invariants.
 *  - A node is the child of at most one node (operator<< asserts it); a subtree needed
 *    twice is copied with Tree::clone.
 *  - Children are only appended. The child array is reallocated when it is full, so a
 *    pointer into it (begin()) does not survive an append; the child nodes do not move.
 *  - An accessor is only called on a node of a kind it is for (asserted in debug builds).
 */

#pragma once

#include <cstddef>
#include <cstdint>
#include <stdexcept>
#include <string>

#include "camel/compile/gct/types.h"
#include "camel/core/data.h"
#include "camel/core/func.h"
#include "camel/core/loop_kind.h"
#include "camel/core/operator_semantics.h"
#include "camel/core/repetition_form.h"
#include "camel/core/source/ids.h"
#include "camel/utils/assert.h"

namespace camel::compile::gct {

using origin_id_t = camel::source::origin_id_t;
using data_ptr_t  = camel::core::data::data_ptr_t;
using Type        = camel::core::type::Type;

/// Which part of a rule declaration a function is. The syntax tree marks the functions the rule
/// declaration makes; the graph builder and the checker read that mark instead of the function's
/// name. A user-written function is `None` whatever its name ends with.
enum class RuleSide : uint8_t { None, Left, Right, Condition };

class Node {
  public:
    Node(const Node &)            = delete;
    Node &operator=(const Node &) = delete;

    NodeKind type() const { return kind_; }

    /// The origin of the node in the source mapping (camel/core/source/manager.h).
    origin_id_t origin() const { return origin_; }
    void setOrigin(origin_id_t origin) { origin_ = origin; }

    // ------------------ Children ------------------
    size_t size() const { return childCount_; }
    bool empty() const { return childCount_ == 0; }
    /// The child at `index`; std::out_of_range when there is none.
    node_ptr_t at(size_t index) const {
        if (index >= childCount_) {
            throw std::out_of_range("GCT node has no child at this index");
        }
        return children_[index];
    }
    node_ptr_t operator[](size_t index) const { return at(index); }
    node_ptr_t front() const { return at(0); }
    node_ptr_t back() const { return at(childCount_ == 0 ? 0 : childCount_ - 1); }
    Node *const *begin() const { return children_; }
    Node *const *end() const { return children_ + childCount_; }

    /// Appends `child` (a null pointer is ignored) and returns this node, so that appends
    /// chain: `*call << callee << argument`. The child must not have a parent.
    Node &operator<<(node_ptr_t child);

    // ------------------ What the node carries ------------------

    /// DATA: the constant.
    const data_ptr_t &data() const {
        check(NodeKind::DATA);
        return *payload_.data;
    }

    /// DATA: the string was written as a formatted string and lowered to `format` (the AST
    /// said so). Its format specifications are checked one by one, at their interpolations.
    bool fromFormattedString() const {
        check(NodeKind::DATA);
        return (flags_ & kFlagA) != 0;
    }
    void setFromFormattedString() {
        check(NodeKind::DATA);
        flags_ |= kFlagA;
    }

    /// DATA: the literal was built in the type its position states (`let xs: u64[] = [...]`,
    /// an argument for a parameter of a named type): its elements were converted to that type
    /// while it was made, so the written elements are not left at their default types.
    bool literalInPosition() const {
        check(NodeKind::DATA);
        return (flags_ & kFlagB) != 0;
    }
    void setLiteralInPosition() {
        check(NodeKind::DATA);
        flags_ |= kFlagB;
    }

    /// TYPE: the type.
    Type *dataType() const {
        check(NodeKind::TYPE);
        return payload_.type;
    }
    /// TYPE: replaces the type. A decorated block that writes names of the body around it takes
    /// them as parameters, which its construction tree could not know when it was made.
    void setDataType(Type *type) {
        check(NodeKind::TYPE);
        payload_.type = type;
    }
    /// TYPE: the state whose head wrote this type, numbered from one. Only a LOOP or SLOOP's state
    /// type children carry an index: those children stand in the order the states write them, so
    /// the index is what says which state a type belongs to when only some states write one. A
    /// TYPE outside a loop head and a type slot no state writes answer zero.
    uint16_t loopStateIndex() const {
        check(NodeKind::TYPE);
        return tag_;
    }
    void setLoopStateIndex(uint16_t index) {
        check(NodeKind::TYPE);
        tag_ = index;
    }

    /// DECL, FUNC, NREF, DREF: the name as written, qualified names with `::` between the
    /// parts. Empty for an anonymous FUNC.
    const std::string &name() const {
        ASSERT(
            kind_ == NodeKind::DECL || kind_ == NodeKind::FUNC || kind_ == NodeKind::NREF ||
                kind_ == NodeKind::DREF,
            "The node has no name");
        return *payload_.name;
    }

    /// FUNC: the function a decorated block is (`@d { ... }`, docs/reference/tags.cn.md 1): its
    /// body is the block, its ANNO children are the block's decorators, and the LINK that is its
    /// parent calls it where the block is written.
    bool decoratedBlock() const {
        check(NodeKind::FUNC);
        return (flags_ & kFlagA) != 0;
    }
    void setDecoratedBlock() {
        check(NodeKind::FUNC);
        flags_ |= kFlagA;
    }

    /// NREF: the declaration wrote the name's type (`var v: f32[3] = e`, `loop acc: f32[3] = e`). A
    /// declared type is the bound the name's later values fit (design principles 3.5), so the graph
    /// builder keeps an array's shape on the binding; a name written without a type holds the value
    /// it was given, widened.
    bool declaresType() const {
        check(NodeKind::NREF);
        return (flags_ & kFlagA) != 0;
    }
    void setDeclaresType() {
        check(NodeKind::NREF);
        flags_ |= kFlagA;
    }

    /// FUNC: a body-less declaration (design principles 9.4, step 1). The FUNC
    /// the parser built has its type as its only child and no graph is built from it; the DECL the
    /// module makes of it stands for an operator of a C++ module, and what it declares is its
    /// signature.
    bool nativeDeclaration() const {
        ASSERT(kind_ == NodeKind::FUNC || kind_ == NodeKind::DECL, "The node is no declaration");
        return (flags_ & kFlagB) != 0;
    }
    void setNativeDeclaration() {
        ASSERT(kind_ == NodeKind::FUNC || kind_ == NodeKind::DECL, "The node is no declaration");
        flags_ |= kFlagB;
    }

    /// FUNC: the function a rule with `with` parameters is written as (design principles 7.5).
    /// Its `with` parameters are the rule's, its body makes the `Rule`, and a use of its name as
    /// a value -- `name<value>`, or `name` alone with every parameter defaulted -- is a call of
    /// it, not a function value, so the graph builder reads this mark where the name is used.
    bool ruleBinding() const {
        check(NodeKind::FUNC);
        return (flags_ & kFlagC) != 0;
    }
    void setRuleBinding() {
        check(NodeKind::FUNC);
        flags_ |= kFlagC;
    }

    /// FUNC: the part of a rule declaration this function is. The declaration the rule was
    /// written as marks its left side, right side and condition; the graph builder reads the mark
    /// to know a rule side, and the checker reads it for the captures a side's body holds.
    RuleSide ruleSide() const {
        check(NodeKind::FUNC);
        return static_cast<RuleSide>((flags_ & kFlagRuleSideMask) >> kFlagRuleSideShift);
    }
    void setRuleSide(RuleSide side) {
        check(NodeKind::FUNC);
        flags_ = static_cast<uint8_t>(
            (flags_ & static_cast<uint8_t>(~kFlagRuleSideMask)) |
            ((static_cast<uint8_t>(side) << kFlagRuleSideShift) & kFlagRuleSideMask));
    }

    /// DECL: whether a function is declared (else a type).
    bool isFunc() const {
        check(NodeKind::DECL);
        return (flags_ & kFlagA) != 0;
    }

    /// LINK, WITH: the number of arguments written.
    size_t argCount() const {
        ASSERT(kind_ == NodeKind::LINK || kind_ == NodeKind::WITH, "The node takes no arguments");
        return static_cast<size_t>(payload_.number);
    }

    /// ASSIGN: which write it is (see AssignmentForm).
    AssignmentForm assignmentForm() const {
        check(NodeKind::ASSIGN);
        return static_cast<AssignmentForm>(tag_);
    }
    void setAssignmentForm(AssignmentForm form) {
        check(NodeKind::ASSIGN);
        tag_ = static_cast<uint16_t>(form);
    }
    /// ASSIGN: the place written (child 0) and the value written into it (child 1).
    node_ptr_t assignmentTarget() const {
        check(NodeKind::ASSIGN);
        return at(0);
    }
    node_ptr_t assignmentValue() const {
        check(NodeKind::ASSIGN);
        return at(1);
    }
    /// ASSIGN: the group of the operator a Compound write follows (`__assn_add__` for `+=`);
    /// empty for every other form.
    const std::string &assignmentOperator() const {
        check(NodeKind::ASSIGN);
        return *payload_.name;
    }

    /// EXIT: how the function is left.
    ExitType exitType() const {
        check(NodeKind::EXIT);
        return static_cast<ExitType>(tag_);
    }
    /// EXEC: a sync block.
    bool synced() const {
        check(NodeKind::EXEC);
        return (flags_ & kFlagA) != 0;
    }
    /// EXEC: a block the lowering writes as a sync block -- one whose statements the program wrote
    /// in an order the source does not spell as a `sync` block: the body of a block-headed
    /// expression is the program's own statement list, handed over without the word.
    void setSynced() {
        check(NodeKind::EXEC);
        flags_ |= kFlagA;
    }
    /// EXEC: an `atomic` block (docs/design/evaluation/concurrency.cn.md 4): its statements are one
    /// indivisible step between the rounds of an `each`-family body, and the resources it locks are
    /// on the tree
    /// (`Tree::atomicLocksOf`).
    bool atomic() const {
        check(NodeKind::EXEC);
        return (flags_ & kFlagC) != 0;
    }
    void setAtomic() {
        check(NodeKind::EXEC);
        flags_ |= kFlagC;
    }
    /// EXEC: a scope the lowering introduced (the operands of a composite literal
    /// `{ a: f(), b: g() }`, the names of a declaration `let (p, q) = f()`): not a block of
    /// the program, so its expressions take the ordering of the block they appear in.
    bool operands() const {
        check(NodeKind::EXEC);
        return (flags_ & kFlagB) != 0;
    }

    /// EXPT: the exported names.
    size_t exportCount() const {
        check(NodeKind::EXPT);
        return payload_.names->count;
    }
    const std::string &exportName(size_t index) const {
        check(NodeKind::EXPT);
        ASSERT(index < payload_.names->count, "No exported name at this index");
        return *payload_.names->items[index];
    }

    /// LOOP: `loop s1 = a1, ..., sk = ak (for x in xs)? (while c)? (if f)? do b` (design
    /// principles 4.3). The children, in order: the k first values a1 ... ak; with `for`, the
    /// sequence xs; with `while`, an EXEC holding the condition c; with `if`, an EXEC holding the
    /// filter f; last, the EXEC of the body b. A head that writes the type of its states
    /// (`loop s: int[] = []`) adds one TYPE child for each state after the body, in the order the
    /// states are written. The first values and the sequence are evaluated once, where the loop
    /// is; the condition sees the state names, the filter sees the state names and the element,
    /// and the body sees both. The filter is not a stop guard: a round it refuses runs no body,
    /// leaves the state unchanged and hands out no value.
    camel::core::LoopKind loopKind() const {
        check(NodeKind::LOOP);
        return static_cast<camel::core::LoopKind>(tag_);
    }
    /// LOOP: whether the head wrote an `if` filter.
    bool loopHasFilter() const {
        check(NodeKind::LOOP);
        return (flags_ & kFlagA) != 0;
    }
    void setLoopFilter() {
        check(NodeKind::LOOP);
        flags_ |= kFlagA;
    }
    /// LOOP: the number of names of the state (k).
    size_t loopStateCount() const {
        check(NodeKind::LOOP);
        return payload_.loopNames->stateCount;
    }
    /// LOOP: the j-th name of the state.
    const std::string &loopStateName(size_t j) const {
        ASSERT(j < loopStateCount(), "No state name at this index");
        return *payload_.loopNames->items[j];
    }
    /// LOOP with `for`: how many names the element of a round is given. More than one means the
    /// space pairs several sequences by position: a round's element is the tuple of the elements
    /// those sequences have at that position, and each name is one field of it.
    size_t loopElementCount() const {
        ASSERT(camel::core::loopHasIterable(loopKind()), "The loop has no element");
        return payload_.loopNames->elementCount;
    }
    /// LOOP with `for`: the i-th name the element of a round is given.
    const std::string &loopElementName(size_t i = 0) const {
        ASSERT(i < loopElementCount(), "No element name at this index");
        return *payload_.loopNames->items[loopStateCount() + i];
    }
    /// LOOP: the children, by role (see loopKind).
    node_ptr_t loopInitial(size_t j) const { return at(j); }
    node_ptr_t loopSequence() const {
        return camel::core::loopHasIterable(loopKind()) ? at(loopStateCount()) : nullptr;
    }
    /// LOOP: how many types the head writes for its states. They stand after the body, in the order
    /// the states write them, and a head that writes none has none.
    size_t loopStateTypeCount() const {
        check(NodeKind::LOOP);
        const size_t base = loopStateCount() + (camel::core::loopHasIterable(loopKind()) ? 1 : 0) +
                            (camel::core::loopHasCondition(loopKind()) ? 1 : 0) +
                            (loopHasFilter() ? 1 : 0) + 1;
        return size() > base ? size() - base : 0;
    }
    /// LOOP: the TYPE child written for the j-th state of the head: `loop s: int[] = []`. A head
    /// may write a type for any of its states; the type children stand in the order the states
    /// write them, each tagged with its state (Node::loopStateIndex), and a state that writes none
    /// answers empty.
    node_ptr_t loopStateType(size_t j) const {
        const size_t written = loopStateTypeCount();
        for (size_t i = 0; i < written; ++i) {
            node_ptr_t type = at(size() - written + i);
            if (type != nullptr && type->loopStateIndex() == j + 1) {
                return type;
            }
        }
        return nullptr;
    }
    node_ptr_t loopCondition() const {
        return camel::core::loopHasCondition(loopKind())
                   ? at(size() - 2 - loopStateTypeCount() - (loopHasFilter() ? 1 : 0))
                   : nullptr;
    }
    node_ptr_t loopFilter() const {
        check(NodeKind::LOOP);
        return loopHasFilter() ? at(size() - 2 - loopStateTypeCount()) : nullptr;
    }
    node_ptr_t loopBody() const {
        check(NodeKind::LOOP);
        return at(size() - 1 - loopStateTypeCount());
    }

    /// EACH: a repetition whose rounds have no order against each other. The children, in order:
    /// the iteration space; an EXEC holding the condition, when the rounds are told apart; the
    /// EXEC of the body; and, for an `each … by`, the key expression, then one projection LOOP per
    /// pattern name other than the key (each over the source's whole-element substream).
    /// `keep` is how the rounds join: by position (`filter` with no condition, `map`), or by
    /// keeping the results of the rounds whose condition holds (`filter` with one, the
    /// comprehension with an `if`).
    ///
    /// A COMPREHENSION has the same children in the same order and answers the same five
    /// questions: it is the comprehension as the front end has it, and
    /// the questions it answers are the ones the shape the graph builder picks from it will ask.
    ///
    /// The tag holds four things: bit 0 is `keep` (the repetition wrote an `if`); bits 1 and 2 are
    /// the written form (`core::RepetitionForm`: `each` or the bracket comprehension); bit 3 is
    /// `arrived` (the rounds are numbered by the order they finish); bit 4 is `keyed` (the head
    /// wrote `by`). Only the graph builder reads the form and `arrived`, and it is the one place
    /// that decides what a form lowers to.
    bool eachKeeps() const {
        checkRepetition();
        return (tag_ & kEachKeepBit) != 0;
    }
    /// EACH/COMPREHENSION: whether the head wrote `arrived`, numbering the rounds by the order they
    /// finish. Only `each` has the modifier; a comprehension and the other forms never carry it.
    bool eachArrived() const {
        checkRepetition();
        return (tag_ & kEachArrivedBit) != 0;
    }
    /// EACH: whether the head wrote `by`.
    bool eachHasKey() const {
        checkRepetition();
        return (tag_ & kEachKeyedBit) != 0;
    }
    /// EACH/COMPREHENSION: which form the program wrote.
    camel::core::RepetitionForm eachForm() const {
        checkRepetition();
        return static_cast<camel::core::RepetitionForm>((tag_ >> kEachFormShift) & 3);
    }
    /// EACH/COMPREHENSION: how many loop variables the rounds are given. More than one means the
    /// space is the tuples of the written spaces, taken by position, and each name is a field of
    /// the tuple.
    size_t eachNameCount() const {
        checkRepetition();
        return payload_.names->count;
    }
    /// EACH/COMPREHENSION: the name of the `i`th element the rounds are given.
    const std::string &eachElementName(size_t i = 0) const {
        checkRepetition();
        return *payload_.names->items[i];
    }
    /// EACH/COMPREHENSION: the children, by role.
    node_ptr_t eachSpace() const {
        checkRepetition();
        return front();
    }
    node_ptr_t eachCondition() const {
        checkRepetition();
        return eachKeeps() ? at(1) : nullptr;
    }
    node_ptr_t eachBody() const {
        checkRepetition();
        return at(1 + (eachKeeps() ? 1 : 0));
    }
    /// EACH: the key expression of `by`, after the body.
    node_ptr_t eachKeyExpr() const {
        checkRepetition();
        return eachHasKey() ? at(2 + (eachKeeps() ? 1 : 0)) : nullptr;
    }
    /// EACH: how many projection LOOPs follow the key expression, one per pattern name other than
    /// the key. They are not children of the body; the typechecker made them.
    size_t eachProjectionCount() const {
        checkRepetition();
        const size_t base = 2 + (eachKeeps() ? 1 : 0) + (eachHasKey() ? 1 : 0);
        return size() > base ? size() - base : 0;
    }
    /// EACH: the `i`th projection LOOP.
    node_ptr_t eachProjection(size_t i) const {
        checkRepetition();
        return at(2 + (eachKeeps() ? 1 : 0) + (eachHasKey() ? 1 : 0) + i);
    }
    /// Whether this node is a repetition, whose two shapes are one EACH and the two built-in calls.
    bool isRepetition() const {
        return kind_ == NodeKind::EACH || kind_ == NodeKind::COMPREHENSION;
    }
    /// Whether this repetition is the comprehension the graph builder has still to pick a shape
    /// for (a COMPREHENSION).
    bool isComprehension() const { return kind_ == NodeKind::COMPREHENSION; }

    /// ACCS: an element by position (`t.0`) or a field by name (`s.x`).
    bool accessByIndex() const {
        check(NodeKind::ACCS);
        return (flags_ & kFlagA) != 0;
    }
    size_t accessIndex() const {
        ASSERT(accessByIndex(), "The access is by name");
        return static_cast<size_t>(payload_.number);
    }
    const std::string &accessKey() const {
        ASSERT(!accessByIndex(), "The access is by position");
        return *payload_.name;
    }

    /// PICK: what selects the arm.
    BranchKind branchKind() const {
        check(NodeKind::PICK);
        return static_cast<BranchKind>(tag_);
    }
    /// CASE: the pattern, and the name it binds (Bind and Error; empty otherwise).
    CaseType caseType() const {
        check(NodeKind::CASE);
        return static_cast<CaseType>(tag_);
    }
    /// CASE: the case carries a guard (`case p when c => ...`). A guarded case is taken only
    /// when its pattern matches *and* the guard holds, so it covers nothing on its own: the
    /// exhaustiveness checks (design principles 4.1, docs/reference/statements.cn.md 4.2) pass it
    /// by.
    bool guardedCase() const {
        check(NodeKind::CASE);
        return (flags_ & kFlagB) != 0;
    }
    void setGuardedCase() {
        check(NodeKind::CASE);
        flags_ |= kFlagB;
    }
    const std::string &binding() const {
        check(NodeKind::CASE);
        return *payload_.name;
    }
    /// CASE of an enum variant (CaseType::Enum): the variant as written, and the fields the
    /// pattern binds (design principles 7.3). For a tuple pattern the bindings are one per
    /// position, in order, with an empty name for `_`; for a struct pattern `fields` and
    /// `bindings` are the fields written, in the order written.
    struct EnumCase {
        const std::string *label;     // `Shape::Rect`
        const std::string **fields;   // the field names of a struct pattern
        const std::string **bindings; // the names bound, one per entry of the pattern
        size_t count;

        static size_t bytesFor(size_t count) {
            return sizeof(EnumCase) + 2 * count * sizeof(const std::string *);
        }
    };
    const EnumCase &enumCase() const {
        check(NodeKind::CASE);
        ASSERT(caseType() == CaseType::Enum, "The case names no enum variant");
        return *payload_.enumCase;
    }
    /// CASE of an enum variant: whether the case binds the variant's fields by name (`{ ... }`),
    /// rather than taking its payload by position (`( ... )`).
    bool enumStructPattern() const {
        check(NodeKind::CASE);
        ASSERT(caseType() == CaseType::Enum, "The case names no enum variant");
        return (flags_ & kFlagA) != 0;
    }

    /// TCASE: the shapes it selects, as a mask of typeCaseBit (design principles 7.5).
    uint16_t typeCasePatterns() const {
        check(NodeKind::TCASE);
        return tag_;
    }
    /// TCASE: the tag patterns of the case (`case #leaf`), in the order written after the shapes.
    /// A tag is not a shape -- the mask above cannot hold a name -- so the names are kept beside
    /// it: the case selects a type when the type's declaration carries one of them (design
    /// principles 9.2).
    size_t typeCaseTagCount() const {
        check(NodeKind::TCASE);
        return payload_.caseLists != nullptr ? payload_.caseLists->tagCount : 0;
    }
    const std::string &typeCaseTagAt(size_t index) const {
        check(NodeKind::TCASE);
        ASSERT(
            payload_.caseLists != nullptr && index < payload_.caseLists->tagCount,
            "No pattern tag here");
        return *payload_.caseLists->tags()[index];
    }
    /// TCASE: the identity patterns of the case (`case int`, `case T`), in the order written
    /// after the shapes. Each is compared with the subject type exactly when the case is
    /// selected; a type variable is replaced by its binding first.
    size_t typeCaseTypeCount() const {
        check(NodeKind::TCASE);
        return payload_.caseLists != nullptr ? payload_.caseLists->typeCount : 0;
    }
    Type *typeCaseTypeAt(size_t index) const {
        check(NodeKind::TCASE);
        ASSERT(
            payload_.caseLists != nullptr && index < payload_.caseLists->typeCount,
            "No pattern type here");
        return payload_.caseLists->types()[index];
    }

    /// SFOR: the name bound to the walked entry in the body (`n`, or `j` for `indices`).
    const std::string &staticForValueName() const {
        check(NodeKind::SFOR);
        return *payload_.names->items[0];
    }
    /// SFOR: the name bound to the entry's type in the body (`F`; empty for `indices`).
    const std::string &staticForTypeName() const {
        check(NodeKind::SFOR);
        return *payload_.names->items[1];
    }
    /// SFOR: the name bound to the entry's tags in the body (`tags`, the third name of
    /// `(n, F, tags)`); empty when the head names two things or one. The element of `fields T` is
    /// the triple (name, type, tags); every other element gives one thing (`indices ts` the
    /// position, a written sequence the element), which is the rule the head follows.
    const std::string &staticForTagsName() const {
        check(NodeKind::SFOR);
        return *payload_.names->items[2];
    }
    /// SFOR: the generator walks the positions of a tuple value (`indices ts`) rather than the
    /// fields of a type (`fields T`).
    bool staticForIndices() const {
        check(NodeKind::SFOR);
        return (flags_ & kFlagA) != 0;
    }
    /// SFOR: the walked shape (child 0): a TYPE for `fields`, the operand value for `indices`.
    node_ptr_t staticForOperand() const {
        check(NodeKind::SFOR);
        return at(0);
    }
    /// SFOR: the body, entered once per round (child 1).
    node_ptr_t staticForBody() const {
        check(NodeKind::SFOR);
        return at(1);
    }

    /// SACC: the value whose field or element is taken (child 0).
    node_ptr_t staticAccessTarget() const {
        check(NodeKind::SACC);
        return at(0);
    }
    /// SACC: the compile-time key (child 1).
    node_ptr_t staticAccessKey() const {
        check(NodeKind::SACC);
        return at(1);
    }

    /// EVAR: the enum path written before the key (`E` in `E::[key]`).
    const std::string &enumVariantValueTypeName() const {
        check(NodeKind::EVAR);
        return *payload_.name;
    }
    /// EVAR: the compile-time key (child 0).
    node_ptr_t enumVariantValueKey() const {
        check(NodeKind::EVAR);
        return at(0);
    }

    /// SCOMP: a struct comprehension (`{ ... }`) rather than a tuple one (`( ... )`).
    bool comprehensionIsStruct() const {
        check(NodeKind::SCOMP);
        return tag_ == 0;
    }
    /// SCOMP: the declared shape of `T { ... }`: a struct or tuple comprehension written with
    /// the shape it fills. The rounds then take both the field names and the kind from `T`.
    bool comprehensionSameShape() const {
        check(NodeKind::SCOMP);
        return tag_ == 2;
    }
    /// SCOMP: the `static for` whose rounds fill the result (child 0).
    node_ptr_t comprehensionGenerator() const {
        check(NodeKind::SCOMP);
        return at(0);
    }
    /// SCOMP: the type node naming the shape of `T { ... }` (child 1, same-shape only).
    node_ptr_t comprehensionShapeType() const {
        check(NodeKind::SCOMP);
        ASSERT(comprehensionSameShape(), "Only a same-shape comprehension has a shape type.");
        return at(1);
    }

    /// SLOOP: the number of names of the state (k). The children are the walked shape, the k first
    /// values, then the body; a head that writes the type of a state adds one TYPE child for it
    /// after the body, in the order the states write them.
    size_t staticLoopStateCount() const {
        check(NodeKind::SLOOP);
        return payload_.names->count - 3;
    }
    /// SLOOP: the j-th name of the state.
    const std::string &staticLoopStateName(size_t j) const {
        check(NodeKind::SLOOP);
        ASSERT(j < staticLoopStateCount(), "No state name at this index");
        return *payload_.names->items[j];
    }
    /// SLOOP: the name bound to the walked entry in the body (`n`, or `j` for `indices`).
    const std::string &staticLoopValueName() const {
        check(NodeKind::SLOOP);
        return *payload_.names->items[payload_.names->count - 3];
    }
    /// SLOOP: the name bound to the entry's type in the body (`F`; empty for `indices` and for a
    /// sequence).
    const std::string &staticLoopTypeName() const {
        check(NodeKind::SLOOP);
        return *payload_.names->items[payload_.names->count - 2];
    }
    /// SLOOP: the name bound to the entry's tags in the body (`tags`, the third name of
    /// `(n, F, tags)`); empty when the head names two things or one. See `staticForTagsName`.
    const std::string &staticLoopTagsName() const {
        check(NodeKind::SLOOP);
        return *payload_.names->items[payload_.names->count - 1];
    }
    /// SLOOP: the fold walks the positions of a tuple value (`indices ts`) rather than the
    /// fields of a type (`fields T`).
    bool staticLoopIndices() const {
        check(NodeKind::SLOOP);
        return (flags_ & kFlagA) != 0;
    }
    /// SLOOP: the fold walks a sequence written after `in` (`for i in 0..5`), rather than the
    /// fields of a type or the positions of a tuple value. The sequence must be one the compiler
    /// works out: an expression built only from compile-time constants through operations that
    /// are pure and cannot fail (and 
    /// which draws the line by that one rule). Then it is evaluated and unrolled -- a
    /// constant interval `a..b`, `range(a, b, step)` with constant arguments, an array literal
    /// or a constant array give one value per round, and a compile-time tuple gives the type at
    /// each position. The graph builder refuses anything else with
    /// `SemanticDiag::StaticLoopSequenceNotKnown`. Never set together with `staticLoopIndices`.
    bool staticLoopSequence() const {
        check(NodeKind::SLOOP);
        return (flags_ & kFlagB) != 0;
    }
    /// SLOOP: the j-th first value of the state (children 1 ... k).
    node_ptr_t staticLoopInitial(size_t j) const {
        check(NodeKind::SLOOP);
        return at(j + 1);
    }
    /// SLOOP: the walked shape (child 0): a TYPE for `fields`, the operand value for `indices`
    /// and for a written sequence.
    node_ptr_t staticLoopOperand() const {
        check(NodeKind::SLOOP);
        return at(0);
    }
    /// SLOOP: how many types the head writes for its states. They stand after the body, in the
    /// order the states are written, and a head that writes none has none.
    size_t staticLoopStateTypeCount() const {
        check(NodeKind::SLOOP);
        const size_t base = 1 + staticLoopStateCount() + 1;
        return size() > base ? size() - base : 0;
    }
    /// SLOOP: the TYPE child written for the j-th state of the head. A head may write a type for
    /// any of its states; the type children stand in the order the states write them, each tagged
    /// with its state (Node::loopStateIndex), and a state that writes none answers empty.
    node_ptr_t staticLoopStateType(size_t j) const {
        const size_t written = staticLoopStateTypeCount();
        for (size_t i = 0; i < written; ++i) {
            node_ptr_t type = at(size() - written + i);
            if (type != nullptr && type->loopStateIndex() == j + 1) {
                return type;
            }
        }
        return nullptr;
    }
    /// SLOOP: the body, entered once per field (the last child).
    node_ptr_t staticLoopBody() const {
        check(NodeKind::SLOOP);
        return at(size() - 1 - staticLoopStateTypeCount());
    }

    /// CAST: the target type.
    Type *targetType() const {
        check(NodeKind::CAST);
        return payload_.type;
    }
    /// CAST: the conversion is the type written on a declaration (`let x: T = 0`), not an
    /// `as` expression. It only matters for a literal converted to a type written with a
    /// type variable, which is converted when the generic function is instantiated by the
    /// rule the GCT applies to the same literal and a concrete type.
    bool annotation() const {
        check(NodeKind::CAST);
        return (flags_ & kFlagA) != 0;
    }

    /// The node as one line of the tree dump (`camel inspect --gct`).
    std::string toString() const;

  private:
    friend class Tree;

    /// The names of an EXPT node: a counted array in the tree's arena.
    struct NameList {
        size_t count;
        const std::string *items[1]; // `count` entries

        /// The size of a list of `count` names.
        static size_t bytesFor(size_t count) {
            return sizeof(NameList) + (count > 1 ? count - 1 : 0) * sizeof(const std::string *);
        }
    };

    /// The names of a LOOP node: a counted array in the tree's arena, the state's names first and
    /// the element's after them. A loop with `for` gives the element of a round one name, or one
    /// name per component when the space pairs several sequences by position, so the two counts
    /// are kept: the names alone no longer tell the state's from the element's.
    struct LoopNameLists {
        uint32_t stateCount;
        uint32_t elementCount;
        const std::string *items[1]; // `stateCount + elementCount` entries

        /// The size of a list of `count` names.
        static size_t bytesFor(size_t count) {
            return sizeof(LoopNameLists) +
                   (count > 1 ? count - 1 : 0) * sizeof(const std::string *);
        }
    };

    /// The patterns of a TCASE that are not shapes: the identity types (`case int`) and the tag
    /// names (`case #leaf`). Both are kept in one block, because a case may write both
    /// (`case int | #leaf`) and a node's payload is one pointer shared by every kind -- two fields
    /// would overwrite each other.
    struct TypeCaseLists {
        uint32_t typeCount;
        uint32_t tagCount;

        static size_t bytesFor(size_t types, size_t tags) {
            return sizeof(TypeCaseLists) + (types + tags) * sizeof(void *);
        }
        /// The identity pattern types, `typeCount` of them.
        Type **types() const {
            return reinterpret_cast<Type **>(const_cast<TypeCaseLists *>(this) + 1);
        }
        /// The tag names, `tagCount` of them, after the types.
        const std::string **tags() const {
            return static_cast<const std::string **>(static_cast<void *>(types() + typeCount));
        }
    };

    union Payload {
        const data_ptr_t *data;
        Type *type;
        const std::string *name;
        uint64_t number;
        const NameList *names;
        const LoopNameLists *loopNames;
        const TypeCaseLists *caseLists;
        const EnumCase *enumCase;
    };

    // The meaning of the kind-specific flags is given with each accessor above.
    /// The tag of an EACH/COMPREHENSION: bit 0 is `keep`, bits 1 and 2 the written form, bit 3
    /// `arrived`.
    static constexpr uint16_t kEachKeepBit    = 1;
    static constexpr uint16_t kEachFormShift = 1;
    static constexpr uint16_t kEachArrivedBit = 1 << 3;
    static constexpr uint16_t kEachKeyedBit   = 1 << 4;

    static constexpr uint8_t kFlagA    = 1 << 0;
    static constexpr uint8_t kFlagB    = 1 << 1;
    static constexpr uint8_t kFlagC    = 1 << 2;
    static constexpr uint8_t kFlagRuleSideShift = 3;
    static constexpr uint8_t kFlagRuleSideMask  = 3 << kFlagRuleSideShift;
    static constexpr uint8_t kAttached = 1 << 7; // the node is the child of a node

    explicit Node(NodeKind kind) : kind_(kind) { payload_.number = 0; }

    void check([[maybe_unused]] NodeKind expected) const {
        ASSERT(kind_ == expected, "The node is not of the kind this accessor is for");
    }
    /// The check of an accessor both shapes of a repetition answer (an EACH and the COMPREHENSION
    /// the graph builder lowers).
    void checkRepetition() const {
        ASSERT(
            kind_ == NodeKind::EACH || kind_ == NodeKind::COMPREHENSION,
            "The node is not a repetition");
    }

    NodeKind kind_;
    uint8_t flags_       = 0;
    uint16_t tag_        = 0;
    uint32_t childCount_ = 0;
    origin_id_t origin_  = camel::source::kInvalidOriginId;
    Node **children_     = nullptr;
    Payload payload_ = {};
};

static_assert(sizeof(Node) == 32, "A GCT node is four words");

} // namespace camel::compile::gct
