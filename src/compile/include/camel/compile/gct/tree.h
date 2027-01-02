// Copyright (c) the OpenCML Organization
// SPDX-License-Identifier: MIT

/*
 * Tree: the graph construction tree of one module, and the memory its nodes live in.
 *
 * The GCT builder makes a Tree from the AST of a module; the module keeps it (the GIR
 * builder reads it, and generic functions are lowered again from it at every instantiation,
 * also from other modules). Nodes are made with the make* functions and read through the
 * accessors of Node (node.h, which describes a node's layout).
 *
 * Memory. A tree owns three things, all released together when it is destroyed:
 *
 *  - An arena of chunks. Nodes, their child arrays and the name lists of EXPT nodes are
 *    carved from it in order and never freed singly. A chunk is kChunkBytes long and aligned
 *    to its size, and starts with a header that names the tree: the tree of a node is found
 *    from the node's address alone (Tree::of), which is what lets `*parent << child` grow a
 *    child array without being handed the tree. Nodes are always in a chunk; an array too
 *    long for one gets a block of its own.
 *  - The names: every name a node carries is stored once per tree, and nodes point to it.
 *  - The constants: a DATA node refers to a `shared_ptr` kept here, since a node itself has
 *    no destructor to release one.
 *
 * A child array grows by doubling and the array it replaces stays in the arena, so the
 * arrays take at most twice what the final ones need.
 *
 * A node may have children made by another tree (a generic function of an imported module is
 * lowered again by the module that calls it, with nodes of its own around it). The tree that
 * made a node must then outlive the trees that point to it; modules are kept by the context
 * until all of them go, so it does.
 *
 * Not thread-safe: a tree is built and read by the thread that compiles its module.
 */

#pragma once

#include <cstddef>
#include <cstdint>
#include <deque>
#include <functional>
#include <iosfwd>
#include <map>
#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <unordered_map>
#include <unordered_set>
#include <vector>

#include "camel/compile/gct/node.h"
#include "camel/compile/literal.h"
#include "camel/core/operator_table.h"
#include "camel/core/ref.h"
#include "camel/core/resource_types.h"
#include "camel/core/tag_param_type.h"

namespace camel::core::module {
class Module;
} // namespace camel::core::module

namespace camel::source {
class SourceContext;
} // namespace camel::source

namespace camel::compile::gct {

/// The table's operator index (see the DREF the compiler makes for an operator by id).
using OperId = camel::core::OperId;

/// The head pattern of an `each`, as the typechecker reads it: a name, a tuple of patterns, or a
/// struct pattern whose fields name the element's fields. One source's whole element is matched by
/// this tree; a co-group tuple's fields are one tree per source, in the tuple's field order.
struct EachPattern {
    enum class Kind { Name, Tuple, Struct };
    Kind kind = Kind::Name;
    std::string name;
    std::vector<std::string> fieldNames;
    std::vector<EachPattern> children;
    /// The name written after `by`; does not name a leaf when `keyDefined` is true.
    std::string keyName;
    bool keyDefined = false;
};

/// One `#` tag use (design principles 9.2) as written, before it is resolved: the name as
/// written (qualified by the namespaces of its module), its arguments lowered to data nodes
/// (a tag takes compile-time values), and where it is written. A use is kept beside the node it
/// is written on, not in the node: a Node is 32 bytes and the compiler, not the program, reads
/// these.
struct TagUse {
    std::string name;
    std::vector<node_ptr_t> args;
    origin_id_t origin = camel::source::kInvalidOriginId;
    /// True when the use was inherited from a namespace block instead of written here.
    bool inherited = false;
    /// The namespace-tag scope the use came from; 0 for a use written on the declaration.
    uint32_t scope = 0;
};

/// The tags one namespace block writes before itself, and the declaration kinds that block
/// contains. The GIR builder resolves the tags against those kinds: a use is applied to the
/// functions and types of the block that can take it, and refused at the tag when none can.
struct NamespaceTagScope {
    std::vector<TagUse> uses;
    bool hasFunc = false;
    bool hasType = false;
};

/// A tag parameter as its declaration states and resolves it: the name it is written with and
/// the kind the module's resolver gives it. A Value parameter carries the type; the other kinds
/// carry none, and the written type text is never a fact a row keeps.
struct DeclaredAuxParam {
    std::string name;
    camel::core::tag::ParamType type;
};

/// A tag or resource declaration of the module. The declaration lowers to no node: the GCT build
/// registers the tag or resource in the module and nothing else of it survives in the tree. Its
/// name, where it is written and whether the module exports it are kept here for the declaration
/// rows the cache writes, and the declaration a cache read rebuilds the module's tags and
/// resources from the rows.
struct DeclaredAux {
    std::string name;
    origin_id_t origin = camel::source::kInvalidOriginId;
    /// The namespace blocks the declaration is written in, outermost first; empty for a
    /// declaration written at the module's top level. It is the path a reader writes the
    /// declaration back into: the name already says the path of the name, this says the block.
    std::vector<std::string> namespacePath;

    // The tag's facts as its declaration states them; empty for a resource. The rows keep these
    // parsed facts, not the written type text: a reader renders a Value parameter's type from
    // the unit's type table.
    /// The positions the tag applies to, the `camel::core::tag::Positions` bits.
    std::uint8_t tagOn = 0;
    /// The tag's parameters: names, and the kind each resolves to. `tagParams[i].type` is filled
    /// in the second pass (`resolveTagParamTypes`), once the module's types and imports exist.
    std::vector<DeclaredAuxParam> tagParams;
    /// The type parameters the tag declares (`::<F>`), as written.
    std::vector<std::string> tagTypeParams;
    /// The type parameters the condition requires to be functions.
    std::vector<std::string> tagFunctionTypeParams;
    /// The member tags of an alias group, qualified; empty for an ordinary tag.
    std::vector<std::string> tagAliases;
    /// The condition text, without the `when` word; empty when the declaration carries none.
    std::string tagWhen;

    // The resource's facts as its declaration states them; empty for a tag.
    /// The modifiers the declaration writes, one bit per `AST::kResourceModifierWords` entry
    /// (the same order the kernel record is filled in).
    camel::core::sem::ResourceModifiers resourceModifiers;
    /// The members of a group, as written; empty for a single resource.
    std::vector<std::string> resourceMembers;
};

/// One entry of the list written after `atomic` (docs/design/evaluation/concurrency.cn.md 4): a
/// resource the block locks. A resource written by name (`atomic (conn)`, a name a `resource`
/// declaration gives, a group expanded into its members) is `resource`, the key the effect records
/// use; any other expression is a value (a handle, `account`), lowered to `value`. `text` is the
/// entry as written, for the `std::gir` annotation and for diagnostics, and `origin` is where it is
/// written. Kept beside the block, as the tag uses are.
struct AtomicLock {
    std::string resource;
    node_ptr_t value;
    std::string text;
    origin_id_t origin = camel::source::kInvalidOriginId;
};

class TypedTree;
class TypedBodySource;

class Tree {
  public:
    /// A node of this tree, by the order `makeNode` made it: the key the type-checking
    /// records are kept under (typed_tree.h). A tree numbers its own nodes; a node made by
    /// another tree is not numbered here.
    using NodeId                           = uint32_t;
    static constexpr NodeId kInvalidNodeId = 0xFFFFFFFFu;

    Tree();
    ~Tree();
    Tree(const Tree &)            = delete;
    Tree &operator=(const Tree &) = delete;

    /// The node of the module: an EXEC with its declarations and statements. Null until the
    /// builder has set it.
    node_ptr_t root() const { return root_; }
    void setRoot(node_ptr_t root) { root_ = root; }
    /// Lets the children of `parent` go: each is no longer attached, and `parent` holds none.
    /// A declaration a slice's module root holds can then be appended to another root.
    void releaseChildren(Node &parent);

    // ---- The list of an `atomic` block --------------------------------------------------------
    /// The entries written after `atomic` on the EXEC node `block`.
    void addAtomicLocks(const Node *block, std::vector<AtomicLock> locks);
    /// The entries of `block`; nullptr when it wrote no list (it locks its whole footprint).
    const std::vector<AtomicLock> *atomicLocksOf(const Node *block) const;

    // ---- Tags written with `#` (design principles 9.2) --------------------------------------
    /// The tag uses written before `node` (a function, a block, or a type declaration).
    void addTagUses(const Node *node, std::vector<TagUse> uses);
    /// The tag uses of `node`; nullptr when it has none.
    const std::vector<TagUse> *tagUsesOf(const Node *node) const;
    /// The tag uses written on field `field` of the struct type `decl` declares.
    void addFieldTagUses(const Node *decl, size_t field, std::vector<TagUse> uses);
    /// The fields of `decl` that have tag uses, by field index; nullptr when none has.
    const std::map<size_t, std::vector<TagUse>> *fieldTagUsesOf(const Node *decl) const;
    /// Registers one tag use of the namespace-tag scope `scope`.
    void addNamespaceTagUse(uint32_t scope, TagUse use);
    /// Records that the scope contains a function (or a type) declaration.
    void markNamespaceTagScope(uint32_t scope, bool func, bool type);
    /// The namespace-tag scopes of the module, in the order their blocks open; nullptr when
    /// none is tagged.
    const std::map<uint32_t, NamespaceTagScope> *namespaceTagScopes() const;

    // ---- Tag and resource declarations -------------------------------------------------------
    /// Records one `tag` declaration the GCT build registered in the module.
    void addTagDeclaration(DeclaredAux declaration);
    /// The tag declarations of the module, in declaration order.
    const std::vector<DeclaredAux> &tagDeclarations() const { return tagDeclarations_; }
    /// Records the resolved kind (and Value type) of each parameter of the tag declaration `name`:
    /// the second pass of the build resolves them after the module's types and imports exist. The
    /// declaration is the one the build added under that name; nothing happens for a name no tag
    /// declaration carries.
    void setTagParamTypes(
        const std::string &name, const std::vector<camel::core::tag::ParamType> &types);
    /// Records one `resource` declaration the GCT build registered in the module.
    void addResourceDeclaration(DeclaredAux declaration);
    /// The resource declarations of the module, in declaration order.
    const std::vector<DeclaredAux> &resourceDeclarations() const { return resourceDeclarations_; }

    // ---- The module a headed block's body reads (design 15.1) --------------------------------
    /// The module the body of function node `func` reads because its block's head named it, and
    /// that body's names are read there and nowhere else. Kept beside the node for the same reason
    /// the tag uses are: it is a fact of the compiler, and a Node is 32 bytes.
    void setBlockHeadModule(const Node *func, std::shared_ptr<camel::core::module::Module> module);
    /// The module the body of `func` reads, or null when `func` is not a headed block's body. The
    /// module is a name layer of that body only: it is not an import of the module it is written
    /// in, and no scope outside the body gains a name from it.
    std::shared_ptr<camel::core::module::Module> blockHeadModuleOf(const Node *func) const;
    /// The kind of block the body of function node `func` is: 1 for a `view`, 2 for an `edit`,
    /// 0 when `func` is no block's body. The front end keeps it for the checks of what a block's
    /// handles may do (a handle does not leave the block; an edit operator wants an edit block).
    void setBlockKind(const Node *func, int kind);
    int blockKindOf(const Node *func) const;
    /// Says that `value` is the value a headed block hands out (`LINK(0)[FUNC[TYPE, EXEC]]`, or the
    /// view's call): the block is where the type the position outside gives it is declared
    /// (`docs/design/graph-editing/edit.cn.md` sections 1), so a position that knows its
    /// type states it on this node instead of converting the value to it. A fact of the compiler,
    /// kept beside the node like the head module is.
    void setBlockValue(const Node *value);
    /// Whether `value` is a headed block's value (setBlockValue).
    bool isBlockValue(const Node *value) const;
    /// Says that the body of function node `func` is a `try` block's. The block is the boundary
    /// (design principles 3.6): its graph carries the exit behaviour `FaultsBecomeErrors`, so the
    /// faults that arise in it become error values at its exit, and the value of the expression is
    /// `T!` where the block's value is `T` (`U!` stays `U!`).
    void setTryBlock(const Node *func);
    /// Whether the body of `func` is a `try` block's (setTryBlock).
    bool isTryBlock(const Node *func) const;

    /// The functions (and lambdas) whose declarations are written directly in the body of
    /// `bodyFunction`: the FUNC nodes the tree made since node id `begin`, before `bodyFunction`'s
    /// own node (a body is built before its function node, so that node comes last). Each gets
    /// `bodyFunction` as its enclosing function (`enclosingFunctionOf`); one a body nearer to it
    /// already claimed keeps that nearer body. The GCT builder calls this when it has made the
    /// function node of the body it built (`visitFuncData`).
    void setEnclosingFunctionOfBody(NodeId begin, const Node *bodyFunction);
    /// The function whose body the declaration of `func` is written in (a lambda or a function
    /// declared in a body), or nullptr for a declaration written at the top level of a module.
    /// This is the judgment the type checker and the graph builder both make about the
    /// compile-time names a body reads by where it is written (statements.cn.md:42): a body
    /// written in a body that is open sees the values of the bodies around it, one reached from
    /// elsewhere does not. The identity is the node, not its origin: a declaration's origin is
    /// the statement it stands at, which the builder gives it after its body is built; an equal
    /// origin is not the same function. A copied body (`clone`) keeps the judgment.
    const Node *enclosingFunctionOf(const Node *func) const;

    // One function per kind of node. A new node has no children, no origin and no parent.
    // A name is the written reference (`a::b`); one that is empty or ends in `::` is not a
    // reference and is refused with std::runtime_error (makeFunc takes the empty name of an
    // anonymous function).
    node_ptr_t makeData(const data_ptr_t &data);
    node_ptr_t makeType(Type *type);
    node_ptr_t makeDecl(const std::string &name, bool isFunc);
    node_ptr_t makeFunc(const std::string &name);
    node_ptr_t makeNRef(const std::string &name);
    node_ptr_t makeDRef(const std::string &name);
    /// A DREF the compiler makes for an operator it already knows by id (`oper::EnumMake`):
    /// the graph builder finds the group from the id, in the built-in module, instead of
    /// resolving `name` through the scopes and imports of the program. `name` is the group's
    /// entity name, kept as the node's label (the GCT dump, a diagnostic about the node).
    node_ptr_t makeDRef(OperId oper, const std::string &name);
    /// The id of the operator a DREF made by makeDRef(OperId, name) stands for; nullopt for
    /// every other node.
    std::optional<OperId> operRefOf(const Node *node) const;
    /// The same, with the type arguments the compiler states for the call it is the callee of
    /// (`commit::<F, G>`): a DREF's payload is its name, so the arguments are kept beside the node
    /// and the graph builder hands them to the resolver the way a written `f::<T>` is handed
    /// (`explicitOperatorTypes_`). The compiler states them where the type a declaration has to be
    /// read with is the program's, not the callee's: a block's commit, whose declaration is the
    /// type the position wrote.
    node_ptr_t makeDRef(OperId oper, const std::string &name, std::vector<Type *> typeArgs);
    /// The type arguments such a DREF states; nullptr when it states none.
    const std::vector<Type *> *typeArgsOf(const Node *node) const;
    /// Marks a DREF as the call an `edit` block's lowering makes to commit its draft. The mark is
    /// the construction's, not the callee's name: the graph builder reads it to give the call the
    /// two type arguments the block states (or, without an expectation, the function the draft was
    /// opened on), and no name of the program takes part in the decision.
    void setBlockCommit(const Node *call);
    bool isBlockCommit(const Node *call) const;
    /// Marks a DREF as the call an `edit` block's lowering makes to thaw its draft. The graph
    /// builder reads the mark to guard the group from a written call, and for a `:=` write to check
    /// that the source is a reference.
    void setBlockEdit(const Node *call);
    bool isBlockEdit(const Node *call) const;
    /// Marks the edit call a `:=` statement lowered to; the graph builder refuses a source that is
    /// not a reference.
    void setReferenceWrite(const Node *call);
    bool isReferenceWrite(const Node *call) const;
    node_ptr_t makeVari();
    node_ptr_t makeLink(size_t argCount);
    node_ptr_t makeWith(size_t argCount);
    node_ptr_t makeTypeApplication();
    /// A write of a place (children: the target, the value). `compoundGroup` is the group of the
    /// operator a Compound write follows (`__assn_add__` for `+=`) and is empty for every other
    /// form.
    node_ptr_t makeAssign(AssignmentForm form, std::string_view compoundGroup = {});
    node_ptr_t makeAccs(size_t index);
    node_ptr_t makeAccs(const std::string &key);
    node_ptr_t makePick(BranchKind kind = BranchKind::Cond);
    node_ptr_t makeCase(CaseType type, const std::string &binding = {});
    /// `match type` (children: TYPE, TCASE...) and one of its cases (child: the body).
    node_ptr_t makeTypeMatch();
    /// `patterns` are the shapes the case selects; `types` its identity patterns (`case int`,
    /// `case T`), and `tags` its tag patterns (`case #leaf`), each in the order written.
    node_ptr_t makeTypeCase(
        uint16_t patterns, const std::vector<Type *> &types,
        const std::vector<std::string> &tags = {});
    /// `static for n, F in fields T` (children: TYPE, body) or `static for j in indices ts`
    /// (children: the operand value, body). `valueName` is `n` (or `j`), `typeName` is `F`
    /// (empty for `indices`); both are bound only while the body is built.
    node_ptr_t makeStaticFor(
        const std::string &valueName, const std::string &typeName, const std::string &tagsName,
        bool byIndices = false);
    /// `static loop s1 = a1, ..., sk = ak for i in <序列> do body`: `in fields T` (children:
    /// TYPE, the k first values, body), `in indices ts` (children: the operand value, the k first
    /// values, body), or a written sequence (the same children as `indices`; `bySequence`).
    /// `state` are the names of the state; `valueName` is `n`, `j` or the element's name,
    /// `typeName` is `F` and `tagsName` is the third name of `(n, F, tags)`, all bound only while
    /// the body is built. `byIndices` and `bySequence` are never both true.
    node_ptr_t makeStaticLoop(
        const std::vector<std::string> &state, const std::string &valueName,
        const std::string &typeName, const std::string &tagsName, bool byIndices = false,
        bool bySequence = false);
    /// `t.[key]` (children: the target, the key expression).
    node_ptr_t makeStaticAccess();
    /// `static error "…"` (child: the message literal, a DATA holding a string).
    node_ptr_t makeStaticError();
    /// `E::[key]` (child: the key expression; payload: the enum path).
    node_ptr_t makeEnumVariantValue(const std::string &typeName);
    /// `..e` (child: the operand): the elements of the compile-time tuple are the arguments.
    node_ptr_t makeSpreadArg();
    /// A comprehension (child: the `static for` that generates it): `isStruct` for
    /// `{ static for... }`, false for `(static for...)`.
    node_ptr_t makeComprehension(bool isStruct);
    /// `T { static for ... }` (children: the generator, then the type node naming `T`): the
    /// rounds give the fields' values, `T` gives their names and the kind.
    node_ptr_t makeShapeComprehension();
    /// A CASE of an enum variant: `label` the variant as written (`Shape::Rect`), `fields` and
    /// `bindings` the entries of the pattern in the order written (see Node::EnumCase).
    node_ptr_t makeEnumCase(
        const std::string &label, const std::vector<std::string> &fields,
        const std::vector<std::string> &bindings, bool structShape);
    node_ptr_t makeCast(Type *targetType, bool annotation = false);
    node_ptr_t makeAnno();
    node_ptr_t makeExit(ExitType type = ExitType::Return);
    node_ptr_t makeExec(bool synced = false, bool operands = false);
    node_ptr_t makeExpt(const std::vector<Reference> &exports);
    /// A LOOP node: `state` the names of the state, `elements` the names the element of a round is
    /// given (one name without a pair, one per component when the space pairs several sequences by
    /// position, empty for a While loop). The children are appended by the caller (Node::loopKind).
    node_ptr_t makeLoop(
        camel::core::LoopKind kind, const std::vector<std::string> &state,
        const std::vector<std::string> &elements);
    /// An EACH node: `element` the name of the element the rounds are given, `keep` how the rounds
    /// join (`Node::eachKeeps`). The children are appended by the caller: the iteration space, then
    /// an EXEC holding the condition when the rounds are told apart, then the EXEC of the body.
    node_ptr_t makeEach(const std::string &element, bool keep);
    /// A COMPREHENSION node: a list comprehension as the front end has it -- the iteration space,
    /// the condition's EXEC when it has one, and the element's -- `names` being the names the
    /// rounds are given. It carries no execution meaning of its own: whether it is lowered to one
    /// EACH or to the two built-in calls `filter` and `map` is the graph builder's decision, the
    /// one place that knows the type of the source. The children are appended by the caller, in
    /// the order Node::eachSpace reads them.
    /// `names` are the loop variables of a repetition that pairs several spaces; `form` is the one
    /// the program wrote (a bracket comprehension is `RepetitionForm::Comprehension`); `arrived`
    /// says the `each` head wrote `arrived` and numbers the rounds by the order they finish;
    /// `keyed` says the head wrote `by`.
    node_ptr_t makeComprehension(
        const std::vector<std::string> &names, bool keep, camel::core::RepetitionForm form,
        bool arrived = false, bool keyed = false);

    /// A copy, made by this tree, of `node` and of everything below it, with the origins of
    /// the original and without a parent: for a subtree that is needed in two places. The
    /// original may belong to another tree.
    node_ptr_t clone(const Node *node);

    /// The tree as indented text, one node per line (`camel inspect --gct`).
    void print(std::ostream &os) const;

    /// The `using namespace` in force in `node` (design principles 14.2): for the root, those
    /// of the module; for an EXEC that is a block, those written in the block; for a top-level
    /// declaration, those of the namespace blocks it is written in. What they name is found
    /// where a name is used. Null when there are none.
    void addUsings(const Node *node, const std::vector<Reference> &usings);
    const std::vector<Reference> *usingsOf(const Node *node) const;
    /// The head pattern of an EACH, kept beside the node (the leaves are in its name list).
    void setEachPattern(const Node *node, EachPattern pattern);
    const EachPattern *eachPatternOf(const Node *node) const;

    /// The namespaces of the block a top-level declaration is written in, when its name does
    /// not say them: an operator overload, whose name is the operator's (design principles
    /// 14.2). Null for any other node; the namespaces of a name are then its path.
    void setNamespaceOf(const Node *node, const std::vector<std::string> &path);
    const std::vector<std::string> *namespaceOf(const Node *node) const;

    /// The namespace block a top-level declaration is written in, whatever its name says: the
    /// path of the enclosing `namespace` blocks, outermost first. A declaration record rebuilt
    /// from the record's rows is written in the same block, so the block it stands in is kept
    /// beside the node. Null for a declaration written at the module's top level.
    void setBlockNamespaceOf(const Node *node, const std::vector<std::string> &path);
    const std::vector<std::string> *blockNamespaceOf(const Node *node) const;

    /// The `using namespace` in force for a declaration, when it is the declaration record the
    /// construction tree puts ahead of a function: that record carries the declaration's name,
    /// type and condition, while the `using` of the blocks is on the function's own node.
    void setScopeUsingsOf(const Node *node, const std::vector<Reference> &usings);
    const std::vector<Reference> *scopeUsingsOf(const Node *node) const;

    /// The exact value of a numeric literal node, as written (design principles 7.1). It is
    /// kept beside the node, not in it: the type and the value the literal takes are decided
    /// later, from its context, and until then `0.1` must not become the nearest double.
    void setLiteralValue(const Node *node, literal::Value value);
    const literal::Value *literalValueOf(const Node *node) const;

    /// An element of a composite literal as it was written: its exact value (std::nullopt for
    /// an element that is not a numeric literal, and for a nested composite, whose own entry
    /// holds its elements) and the position it was written at. The position is where a
    /// diagnostic about the element points and what it quotes, as it does in a declared
    /// position; the value lets the element be rounded once, from what was written, when the
    /// type of its position is known (design principles 7.1).
    struct LiteralElement {
        std::optional<literal::Value> value;
        camel::source::origin_id_t origin = camel::source::kInvalidOriginId;
    };

    /// The elements of a composite literal, one for each element in the order its data holds
    /// them (design principles 7.1).
    void setLiteralElements(const data_ptr_t &data, std::vector<LiteralElement> elements);
    const std::vector<LiteralElement> *literalElementsOf(const data_ptr_t &data) const;

    /// A name written at a slot of a composite literal: `slot` is the index its element has in
    /// the literal's data (the hole the literal's reference stands in), `name` is the one the
    /// program wrote. The tree keeps the written name and its slot when the element is built and
    /// when the name is hoisted into the literal's operand scope, so the type checker reads both
    /// from the tree instead of numbering a reference back to a name.
    struct LiteralName {
        size_t slot = 0;
        std::string name;
    };

    /// The names written at a composite literal's slots, in the order the elements were built.
    void setLiteralNames(const data_ptr_t &data, std::vector<LiteralName> names);
    const std::vector<LiteralName> *literalNamesOf(const data_ptr_t &data) const;

    /// The operand scope of a composite literal: the EXEC node that holds the elements hoisted
    /// before the literal and the literal itself. The tree records the literal beside the scope
    /// when the literal is wrapped around it, so the type checker reads a scope's literal from
    /// the tree instead of looking for it among the children. Null for any other node (a
    /// declaration's names, a statement block).
    void setLiteralScope(const Node *scope, node_ptr_t literal);
    node_ptr_t literalScopeOf(const Node *scope) const;

    /// A name hoisted into a composite literal's operand scope: the written name and the slot it
    /// was written at, kept beside the operand node the literal's reference names (the NREF that
    /// hoists the name), so the type checker reads the slot of a hoisted name from the tree.
    void setHoistedLiteralName(const Node *operand, LiteralName name);
    const LiteralName *hoistedLiteralNameOf(const Node *operand) const;

    /// An item of an array literal that is written `...e`: it stands for the elements of `e`, not
    /// for one element, so the literal's data holds a place for it and no value. The index is the
    /// item's position among the items the literal was written with, which is the slot of that
    /// place, and the node is the operand `e` -- what the graph builder reads the elements from.
    struct SpreadItem {
        size_t index       = 0;
        node_ptr_t operand = nullptr;
    };

    /// The items of an array literal that are spreads, in the order they were written. A literal
    /// with no `...e` item has no entry here.
    void setSpreadItems(const data_ptr_t &data, std::vector<SpreadItem> items);
    const std::vector<SpreadItem> *spreadItemsOf(const data_ptr_t &data) const;

    /// An item of an array literal that has a spread: its expression is a piece of the literal's
    /// value and is evaluated when the graph builder builds that piece, not where the literal is
    /// written. The index is the item's position among the items, and the node is the expression
    /// the item was written as.
    struct DeferredItem {
        size_t index    = 0;
        node_ptr_t expr = nullptr;
    };

    /// The items of an array literal with a spread whose expressions the graph builder builds, in
    /// the order they were written. A literal with no spread has no entry here.
    void setDeferredItems(const data_ptr_t &data, std::vector<DeferredItem> items);
    const std::vector<DeferredItem> *deferredItemsOf(const data_ptr_t &data) const;

    /// A parameter of a lambda whose type is left out (design principles 7.9): its index among
    /// the parameters (`with` parameters first) and the origin of the pair, where the
    /// diagnostic goes when the expected function type does not determine it. The signature
    /// built from the lambda stands `void` in its place until GIR, the only stage that knows
    /// the expected type, fills it.
    struct UnwrittenParam {
        size_t index                      = 0;
        camel::source::origin_id_t origin = camel::source::kInvalidOriginId;
        /// This parameter stands for the parameters the lambda's list leaves over: a rest
        /// parameter (`(..xs) => body`). The one slot it keeps in the signature absorbs the
        /// expected function type's members from `index` on, so it changes the arity GIR compares
        /// -- which is why the flag comes from the written parameter (`isRest()`), not from the
        /// arity, and why the arity check lets it through only when the expected type has at
        /// least as many parameters as the lambda wrote.
        bool rest = false;
    };

    /// The parameters of the lambda `func` whose type was left out, in the order written. Null
    /// when there are none.
    void setUnwrittenParams(const Node *func, std::vector<UnwrittenParam> params);
    const std::vector<UnwrittenParam> *unwrittenParamsOf(const Node *func) const;

    /// A parameter of a function that is destructured as a tuple (`((a, b)) => ...`): the names
    /// the elements are bound to, in order, and the parameter's index over all parameters.
    struct TupleParamBinding {
        size_t index = 0;
        std::vector<std::string> names;
    };

    /// The parameters of `func` destructured as tuples. Null when there are none.
    void setTupleParams(const Node *func, std::vector<TupleParamBinding> params);
    const std::vector<TupleParamBinding> *tupleParamsOf(const Node *func) const;

    /// The applicability condition a declaration was written with: the expression after its
    /// `when`, and the source text as written, for the report at a call site. Null when the
    /// declaration has no condition. The condition is not a child of the FUNC: it is evaluated
    /// when the declaration is instantiated (design principles 6.4), not when its body is
    /// built.
    struct WhenClause {
        node_ptr_t condition = nullptr;
        std::string text;
        camel::source::origin_id_t origin = camel::source::kInvalidOriginId;
        /// Whether the condition is the pass applicability the pipeline can show to hold for the
        /// program's root function. Recorded by the syntax shape check and read by the graph
        /// builder's pass check; the declaration's condition is not read again to decide it.
        bool appliesToRootFunction = true;
    };
    void setWhen(const Node *func, WhenClause clause);
    const WhenClause *whenOf(const Node *func) const;

    /// The guard of a `match` case (`case p when c => ...`), for the case that has one. The
    /// guard is not a child of the CASE: the graph builder evaluates it in the arm the case
    /// becomes, after the names the pattern binds are taken out, and it decides whether that arm
    /// is taken at all. Null when the case has none.
    void setCaseGuard(const Node *caseNode, node_ptr_t guard);
    node_ptr_t caseGuardOf(const Node *caseNode) const;

    /// The compile-time key of an enum case written by key (`case E::[v](p)`): not a child of
    /// the CASE, for the same reason the guard is not. Null when the case names its variant by
    /// its constant name instead.
    void setCaseKey(const Node *caseNode, node_ptr_t key);
    node_ptr_t caseKeyOf(const Node *caseNode) const;

    /// A body formal (`body e(s: S, k: K) => S`) as its declaration writes it: the name a
    /// placement of it calls, and the entries it declares in order. Whether a placement of the
    /// name stands where the formal is a body variable, and whether its entries are bound there,
    /// is the type checker's rule; the declaration is carried here for it to read at the
    /// definition.
    struct BodyFormal {
        std::string name;
        std::vector<std::string> entries;
    };

    /// One `entry = value` a `where` writes, with the origin of the whole binding (`s = first`),
    /// where a diagnostic about that binding points.
    struct WhereBinding {
        std::string entry;
        camel::source::origin_id_t at = camel::source::kInvalidOriginId;
    };

    /// A `case func` arm as the front end wrote it: the body variables its pattern block
    /// declares, and the origin of its `case` keyword, where its refusal is reported. The arm's
    /// body is the case's own child, as for any other arm.
    struct FuncArm {
        std::vector<BodyFormal> bodyVars;
        camel::source::origin_id_t caseOrigin = camel::source::kInvalidOriginId;
    };

    /// The body formals a rule side's signature declares, on that side's FUNC node. Null when
    /// it declares none.
    void setBodyFormals(const Node *func, std::vector<BodyFormal> formals);
    const std::vector<BodyFormal> *bodyFormalsOf(const Node *func) const;

    /// The `where` bindings a name is written with, in written order; the name node's children
    /// are the values in the same order. Null when the name writes no `where`.
    void setWhereBindings(const Node *name, std::vector<WhereBinding> bindings);
    const std::vector<WhereBinding> *whereBindingsOf(const Node *name) const;

    /// The call a placement name stands for, which the type checker builds once it has read the
    /// placement's names (`e(s, k)`). Null before, and on every name that is no placement.
    void setPlacementCall(const Node *name, node_ptr_t call);
    node_ptr_t placementCallOf(const Node *name) const;

    /// The `case func` arm's declaration, on the arm's CASE node. Null on every other case.
    void setFuncArm(const Node *caseNode, FuncArm arm);
    const FuncArm *funcArmOf(const Node *caseNode) const;

    /// The type parameters a declaration put at its head (`func f::<T, U>`), in order. They
    /// make the declaration generic even when its signature writes none of them: a predicate
    /// such as `is_plain::<T>(): bool { match type T { ... } }` is instantiated by its
    /// explicit type arguments, and its body is where the names occur (design principles 7.5).
    void setHeadTypeParams(const Node *func, std::vector<std::string> names);
    const std::vector<std::string> *headTypeParamsOf(const Node *func) const;

    /// The default of a parameter (design principles 6.4), as written: the
    /// lowered default expression and where it is written. A default is not a child of the FUNC
    /// and is not part of the function's type: it is evaluated once, where the declaration is,
    /// and the value is filled into each call that leaves the parameter out. Null `expr` stands
    /// for a parameter without a default; the vector is aligned with the parameters it belongs
    /// to, `with` parameters or ordinary ones.
    struct ParameterDefault {
        node_ptr_t expr                   = nullptr;
        camel::source::origin_id_t origin = camel::source::kInvalidOriginId;
    };

    /// The defaults written on a declaration's `with` parameters and on its ordinary ones. Both
    /// vectors are aligned with their parameter lists; either may be empty.
    struct ParameterDefaults {
        std::vector<ParameterDefault> with;
        std::vector<ParameterDefault> norm;
        bool empty() const { return with.empty() && norm.empty(); }
    };

    void setParameterDefaults(const Node *func, ParameterDefaults defaults);
    const ParameterDefaults *parameterDefaultsOf(const Node *func) const;

    /// The name each argument of a call was given, in the order written; an empty optional is
    /// an argument given by position. Null when every argument is positional. A name is not part
    /// of the call's node: the binding checks it against the callee when the call is resolved
    /// (design principles 6.4). Used by `with` bindings and by ordinary calls alike.
    void setArgumentNames(const Node *call, std::vector<std::optional<std::string>> names);
    const std::vector<std::optional<std::string>> *argumentNamesOf(const Node *call) const;

    /// A call written with the pipe `x -> f` (design principles 3.6): its receiver, when it is a
    /// `T?` or a `T!` no overload takes as it is, is taken apart by the call.
    void markPipe(const Node *call) { pipeCalls_.insert(call); }
    /// A value declared without a right side (`export let inf: float`): the value the C++ module of
    /// the declaration registers under the name, of the type the declaration writes (design
    /// principles 9.4). The NREF has no child; this is its type.
    void markNativeValue(const Node *declaration, Type *type) { nativeValues_[declaration] = type; }
    Type *nativeValueTypeOf(const Node *declaration) const {
        const auto found = nativeValues_.find(declaration);
        return found == nativeValues_.end() ? nullptr : found->second;
    }
    bool isPipe(const Node *call) const { return pipeCalls_.contains(call); }
    /// A call written `static f(...)`: it is expanded where the code around it is built.
    void markStaticCall(const Node *call) { staticCalls_.insert(call); }
    bool isStaticCall(const Node *call) const { return staticCalls_.contains(call); }

    /// Records that `node` (an ACCS of a destructuring declaration) is one of `count` names, so
    /// the graph builder can refuse a count the tuple cannot meet. The declaration writes this once
    /// per name it binds, and the order it binds them in is the tuple's.
    void markUnpack(const Node *node, size_t count) { unpackCounts_[node] = count; }
    /// The count a destructuring declaration recorded for this ACCS, or 0 for a written `t.0`.
    size_t unpackCount(const Node *node) const {
        const auto found = unpackCounts_.find(node);
        return found == unpackCounts_.end() ? 0 : found->second;
    }

    /// `typeof e` (design principles 7.6): what the type layer holds for it is a type variable
    /// named by `kTypeOfPlaceholderPrefix` and a number, and this table is what the number names.
    /// The expression is the front end's -- the type layer never sees it -- and it is not a child
    /// of anything, since a type is not a node: it is reachable from here, and the graph builder
    /// visits it where the type is used, once per instance. One expression node is one
    /// placeholder, so a caller that asks twice gets the same name.
    std::string makeTypeOfPlaceholder(node_ptr_t expression);
    /// The expression the placeholder `name` stands for, or nullptr when `name` is not one.
    node_ptr_t typeOfOperandOf(const std::string &name) const;

    /// The number of nodes made so far, attached to the root or not.
    size_t nodeCount() const { return nodeCount_; }

    /// The number of `node` in the order the tree made its nodes. `kInvalidNodeId` for a node
    /// another tree made.
    NodeId idOf(const Node *node) const;
    /// The node numbered `id`, or nullptr when no node of this tree has that number.
    const Node *nodeOf(NodeId id) const;

    /// The type-checking records of this tree's expressions. One table per tree, written by
    /// `typecheck::TypeChecker` and read by the graph builder; a copy of a subtree made by
    /// `clone` has numbers of its own and no records.
    TypedTree &typed();
    const TypedTree &typed() const;

    /// The type-checking side's supply of checked copies for contexts the builder makes of its
    /// own (one generic instance). Set for the lifetime of the stage's checker; null otherwise.
    void setTypedBodySource(TypedBodySource *source) { typedBodySource_ = source; }
    TypedBodySource *typedBodySource() const { return typedBodySource_; }

    /// The tree that made `node`.
    static Tree *of(const Node *node);

  private:
    friend class Node;

    /// The copy `clone` makes: `copiedNodes` maps each node of the copied subtree to its copy, so a
    /// copied function's `enclosingFunctionOf` names the copy of the function whose body it is
    /// written in (or the same function of this tree, when that function is not being copied).
    node_ptr_t
    cloneInto(const Node *node, std::unordered_map<const Node *, const Node *> &copiedNodes);

    /// Chunks are aligned to their size, so that masking the address of anything inside one
    /// gives its header. 16 KiB holds about 500 nodes: a small module takes one chunk.
    static constexpr size_t kChunkBytes = 16 * 1024;
    /// An array longer than this gets a block of its own instead of a place in a chunk.
    static constexpr size_t kLargeBytes = kChunkBytes / 4;

    struct Chunk {
        Tree *owner;
        Chunk *next; // the chunk filled before this one
        size_t used; // bytes taken, the header included
    };

    /// `bytes` of memory aligned for a pointer, released with the tree: from the chunk being
    /// filled, or a block of its own when it is longer than kLargeBytes.
    void *allocate(size_t bytes);
    Node *makeNode(NodeKind kind);
    const std::string *intern(std::string_view name);
    const std::string *internReference(std::string_view name);
    /// Appends `child` to `parent`, a node of this tree, growing its child array when full.
    void append(Node &parent, Node *child);

    struct NameHash {
        using is_transparent = void;
        size_t operator()(std::string_view text) const {
            return std::hash<std::string_view>{}(text);
        }
    };

    node_ptr_t root_   = nullptr;
    Chunk *chunks_     = nullptr; // the chunk being filled; older ones follow by `next`
    size_t nodeCount_  = 0;
    size_t arenaBytes_ = 0;
    // Every node in the order it was made, and the same nodes by address. A node's address is
    // stable in the arena, so the index stays true for the tree's whole life.
    std::vector<const Node *> nodesById_;
    std::unordered_map<const Node *, NodeId> nodeIds_;
    // The type-checking records, made with the tree so a reader never has to create it.
    std::unique_ptr<TypedTree> typed_;
    // The checker that can make a checked copy for this tree; it outlives its pointer's use.
    TypedBodySource *typedBodySource_ = nullptr;
    // Arrays too long for a chunk. One that was outgrown is kept until the tree goes.
    std::vector<std::unique_ptr<uint64_t[]>> largeBlocks_;
    // Node-based, so a name keeps its address while others are added.
    std::unordered_set<std::string, NameHash, std::equal_to<>> names_;
    // A deque: an element keeps its address while others are added.
    std::deque<data_ptr_t> constants_;
    std::unordered_map<const Node *, std::vector<Reference>> usings_;
    std::unordered_map<const Node *, EachPattern> eachPatterns_;
    std::unordered_map<const Node *, std::vector<std::string>> namespaces_;
    std::unordered_map<const Node *, std::vector<std::string>> blockNamespaces_;
    std::unordered_map<const Node *, std::vector<Reference>> scopeUsings_;
    std::unordered_map<const Node *, std::vector<TagUse>> tagUses_;
    std::vector<DeclaredAux> tagDeclarations_;
    std::vector<DeclaredAux> resourceDeclarations_;
    std::map<uint32_t, NamespaceTagScope> namespaceTagScopes_;
    std::unordered_map<const Node *, std::vector<AtomicLock>> atomicLocks_;
    // The DREFs the compiler made for an operator it knows by id (makeDRef(OperId, name)),
    // and that id: a DREF's payload is its name, so the id is kept beside the node.
    std::unordered_map<const Node *, OperId> operRefs_;
    // The type arguments a compiler-made DREF states (makeDRef(OperId, name, typeArgs)).
    std::unordered_map<const Node *, std::vector<Type *>> drefTypeArgs_;
    // The DREFs that are an edit block's commit (setBlockCommit), its edit (setBlockEdit), and the
    // edit a `:=` statement lowered to (setReferenceWrite).
    std::unordered_set<const Node *> blockCommits_;
    std::unordered_set<const Node *> blockEdits_;
    std::unordered_set<const Node *> referenceWrites_;
    std::unordered_map<const Node *, std::map<size_t, std::vector<TagUse>>> fieldTagUses_;
    std::unordered_map<const Node *, literal::Value> literalValues_;
    std::unordered_map<const Node *, std::vector<UnwrittenParam>> unwrittenParams_;
    std::unordered_map<const Node *, std::vector<TupleParamBinding>> tupleParams_;
    std::unordered_map<const Node *, WhenClause> whenClauses_;
    // The module each headed block's body reads (setBlockHeadModule): a name layer of that body.
    std::unordered_map<const Node *, std::shared_ptr<camel::core::module::Module>>
        blockHeadModules_;
    // The kind of each block body (setBlockKind).
    std::unordered_map<const Node *, int> blockKinds_;
    // The values that are a headed block's own value (setBlockValue): the node a position states
    // its type on, instead of converting the value to it.
    std::unordered_set<const Node *> blockValues_;
    // The bodies that are a `try` block's (setTryBlock): their graphs carry the exit behaviour
    // that turns the faults arising in them into error values.
    std::unordered_set<const Node *> tryBlocks_;
    std::unordered_map<const Node *, node_ptr_t> caseGuards_;
    std::unordered_map<const Node *, node_ptr_t> caseKeys_;
    // The body formals a rule side's signature declares, the `where` bindings a name writes, the
    // call a placement name stands for once the checker has read it, and the declaration a `case
    // func` arm makes. The placement call is a node the tree owns (it is not a child of the name
    // it stands for): `cloneInto` copies it with the name.
    std::unordered_map<const Node *, std::vector<BodyFormal>> bodyFormals_;
    std::unordered_map<const Node *, std::vector<WhereBinding>> whereBindings_;
    std::unordered_map<const Node *, node_ptr_t> placementCalls_;
    std::unordered_map<const Node *, FuncArm> funcArm_;
    // The function (by node id) whose body each function's declaration is written in
    // (setEnclosingFunctionOfBody). A node id, not an origin: see `enclosingFunctionOf`.
    std::unordered_map<const Node *, NodeId> enclosingFunctions_;
    std::unordered_map<const Node *, std::vector<std::string>> headTypeParams_;
    std::unordered_map<const Node *, ParameterDefaults> parameterDefaults_;
    std::unordered_map<const Node *, std::vector<std::optional<std::string>>> argumentNames_;
    std::unordered_set<const Node *> pipeCalls_;
    std::unordered_set<const Node *> staticCalls_;
    std::unordered_map<const Node *, Type *> nativeValues_;
    // The ACCS nodes a destructuring declaration built, and how many names that declaration
    // wrote: `let (x, y) = t` makes one per name, and the graph builder compares the count with the
    // tuple it destructures (a written `t.0` has no entry).
    std::unordered_map<const Node *, size_t> unpackCounts_;
    // A `typeof` placeholder's number, in the order the type expressions were built, and the
    // expression each one stands for.
    std::vector<node_ptr_t> typeOfOperands_;

    // Keyed by the data object: a composite literal's elements are converted from it, and a
    // nested literal keeps its own entry.
    std::unordered_map<const camel::core::data::Data *, std::vector<LiteralElement>>
        literalElements_;
    // Keyed the same way: the items of an array literal that are spreads, which have a place in the
    // data and no value of their own.
    std::unordered_map<const camel::core::data::Data *, std::vector<SpreadItem>> spreadItems_;
    // Keyed the same way: the items of an array literal with a spread whose expressions the graph
    // builder evaluates with their segments.
    std::unordered_map<const camel::core::data::Data *, std::vector<DeferredItem>> deferredItems_;
    // Keyed the same way: the names written at a composite literal's slots, each with the slot it
    // is written at (the hole its reference carries).
    std::unordered_map<const camel::core::data::Data *, std::vector<LiteralName>> literalNames_;
    // The operand scope of a composite literal and the literal it wraps, and the name each
    // hoisted operand stands for: keyed by the node the tree built.
    std::unordered_map<const Node *, node_ptr_t> literalScopes_;
    std::unordered_map<const Node *, LiteralName> hoistedLiteralNames_;
};

/// The source text an expression covers, quoted for a diagnostic when it is short, on one line
/// and balanced; empty otherwise. Shared by the stage that reports about an expression and the
/// graph builder that reports about the same expression. `sourceContext` may be null.
std::string sourceTextOf(const camel::source::SourceContext *sourceContext, const node_ptr_t &expr);

} // namespace camel::compile::gct
