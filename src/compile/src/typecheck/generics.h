// Copyright (c) the OpenCML Organization
// SPDX-License-Identifier: MIT

/*
 * The declaration side's generic instances: the canonical instance key (the same fields and
 * length-prefixed text as the program's instance manifest), the record of one checked instance
 * body, and the table that holds one record per key for the whole program. Nothing here reads a
 * graph or holds a graph builder: a record names the declaration template, and the records of its
 * body copy are read through the accessor below, which the graph builder's read points ask for
 * the current instance's copy (Shape A: the copy's records live in the declaration tree's typed
 * table at the copy's node ids; moving the records changes only the accessor).
 */

#pragma once

#include "camel/compile/gct/tree.h"
#include "camel/compile/gct/typed_tree.h"
#include "camel/compile/template.h"
#include "camel/core/type/typevar.h"

#include "capture_coverage.h"

#include <cstddef>
#include <map>
#include <memory>
#include <string>
#include <string_view>
#include <unordered_map>
#include <utility>
#include <vector>

namespace camel::compile::name {
struct Declaration;
}

namespace camel::compile::typecheck {

/// The canonical text of one instance key: the declaration module's identity, the template's
/// qualified name, declared signature and overload ordinal, its type and `constas` arguments, and
/// its kind, each field length-prefixed -- the text the instance manifest row carries.
///
/// The texts are the spellings readers of this format use: the type arguments and the expanded
/// argument table are the types' identity texts (`typeIdentityText`; instanceArgumentsOf and its
/// callers), so two modules' same-named types are two keys, while the declared signature stays the
/// printed spelling (the key already names the template's module, and inside a module the overload
/// ordinal is the template's place among same-name same-signature declarations).
///
/// A template written inside a body is not told apart by its written name: two bodies may each
/// declare one of the same name and signature, and one body built as two instances declares one
/// whose body reads what the enclosing instance holds. Its key adds two fields before the kind:
/// `declarationIdentity`, the identity of the declaration node the template is, and
/// `enclosingInstance`, the key of the instance whose body the template is written in (empty when
/// that body is not an instance). A module's top-level template has neither, and its key is the
/// same bytes it always was.
///
/// One rest/with-rest call expansion is one instance too: the same body under one set of concrete
/// argument types. Its key adds the expanded argument type table -- the type of every argument the
/// pack takes, one text per argument, in declaration order -- after the `constas` arguments and
/// before the identity fields. An ordinary instance has no such field and its key is the same
/// bytes it always was.
std::string encodeInstanceKey(
    std::string_view moduleIdentity, std::string_view qualifiedName,
    std::string_view declaredSignature, std::string_view overload,
    const std::vector<std::string> &typeArgs, const std::vector<std::string> &constArgs,
    std::string_view declarationIdentity = {}, std::string_view enclosingInstance = {},
    const std::vector<std::string> &expandedArgs = {});

/// One instance's identity and its argument texts in their canonical order.
struct InstanceKey {
    std::string text;
    std::vector<std::string> typeArgs;
    std::vector<std::string> constArgs;
    /// The expanded argument type table of a rest/with-rest call: the concrete types its pack
    /// arguments take, one per argument, in declaration order. Empty for every other instance.
    std::vector<std::string> expandedArgs;
};

/// The private records of one unit (one instance copy's body, or one function body walked at its
/// declaration): the typed records the checker wrote while it walked the body privately -- a
/// `static` round, a `match type` arm, a rest/with-rest expansion, a rule side, a `when` condition
/// -- keyed by the round path of the construction nodes the walk was under (outermost first),
/// then by the node id in the body's own tree. A record here is an answer the tree's shared
/// typed table cannot hold: the same node has one record per round it was walked in.
using RecordTable = std::map<
    gct::TypedTree::TypeOfRoundPath, std::map<gct::Tree::NodeId, gct::TypedTree::TypedNode>>;

/// One unit's private records (see RecordTable), and for a plain function body -- one that is
/// not a generic instance -- its tree and root node, which the accessor reads by.
struct UnitRecordKey {
    const gct::Tree *tree  = nullptr;
    gct::Tree::NodeId body = 0;
    bool operator<(const UnitRecordKey &other) const {
        return tree != other.tree ? tree < other.tree : body < other.body;
    }
};

/// The record of one generic instance body: its declaration template, key, bindings, concrete
/// function type and the checked copy of its body. The copy is made in the declaration tree; its
/// records are the declaration tree's records at the copy's node ids (see `instanceTyped`).
struct InstanceRecord {
    /// The declaration template; null when the function had no declaration template to name.
    const camel::compile::Template *tmpl = nullptr;
    InstanceKey key;
    camel::core::type::type_bindings_t bindings;
    /// The concrete function type of the instance, its declared exit type included.
    camel::core::type::FunctionType *instanceType = nullptr;
    /// The result type this instance's call settled: a written concrete exit, a `typeof` exit
    /// resolved on the checked copy, a result type a call's compile-time values selected, or --
    /// for a signature that leaves its result open -- the type the checked body's direct return
    /// states, including the arm a value `match type` selected.
    camel::core::type::Type *resultType = nullptr;
    /// The checked copy's root and the declaration tree it was cloned in.
    gct::node_ptr_t body      = nullptr;
    const gct::Tree *bodyTree = nullptr;
    gct::Tree::NodeId bodyId  = 0;
    /// The copy's node ids are one range: the clone is made from its root down, so every node of
    /// the copy is a node whose id falls in [bodyBegin, bodyEnd).
    gct::Tree::NodeId bodyBegin = 0;
    gct::Tree::NodeId bodyEnd   = 0;
    enum class State { Pending, Checking, Checked, Failed };
    State state = State::Pending;
    /// Why checking failed, kept with the record.
    std::string failure;
    /// The private records of this unit's body (see RecordTable). Written by the checker while it
    /// checked or walked the body; read by the graph builder with the same round path and the
    /// same node id. They stay with the record: a unit's body can be built more than once for
    /// the same table (a library build after the program's own), and each build reads them.
    RecordTable records;

    /// Whether `(tree, id)` is a node of this instance's copy.
    bool covers(const gct::Tree *tree, gct::Tree::NodeId id) const {
        return bodyTree != nullptr && bodyTree == tree && id >= bodyBegin && id < bodyEnd;
    }
};

/// The program's generic instances, one record per canonical key. A record's copy is made once:
/// a later request for a checked key returns the copy already made. The table counts requests,
/// copies, hits and checked or failed bodies.
class InstanceTable {
  public:
    InstanceRecord *find(std::string_view key);
    const InstanceRecord *find(std::string_view key) const;
    /// The record of `key`: the existing one, or one created pending. Counted as a request.
    InstanceRecord &request(const InstanceKey &key, const camel::compile::Template *tmpl);
    /// The record whose copy covers `(tree, id)`, when a copy does.
    const InstanceRecord *findByBody(const gct::Tree *tree, gct::Tree::NodeId id) const;
    /// The unit record of the plain function body rooted at `body` in `tree`: the existing one,
    /// or one created. A unit record covers its whole tree, so a read inside the body finds it;
    /// its records are keyed by the round path and the node id like an instance's.
    InstanceRecord &unit(const gct::Tree *tree, gct::Tree::NodeId body);
    /// The unit record of the body rooted at `body`, when the checker walked it (no creation).
    InstanceRecord *findUnit(const gct::Tree *tree, gct::Tree::NodeId body);
    std::size_t size() const { return records_.size(); }

    void noteClone();
    void noteCacheHit();
    void noteChecked();
    void noteFailed();

  private:
    std::unordered_map<std::string, InstanceRecord> records_;
    /// The units that are not instances: one record per plain function body, by tree and root.
    std::map<UnitRecordKey, std::unique_ptr<InstanceRecord>> units_;
};

/// What the type checker holds of the program's generic instances: the table and the program's
/// declaration templates by function node (a module's top-level templates, and a template written
/// inside a body once the graph builder registers it).
struct GenericsState {
    InstanceTable table;
    const camel::compile::TemplateStore *templates = nullptr;
    CaptureCoverage captureCoverage;
    /// The overload groups a compile-time callable `with` argument named, by the identity text the
    /// receiver's hidden `$template:` binding carries. A rest/with-rest expansion is walked by the
    /// declaring module's checker, so the groups live in the program's shared state rather than in
    /// the caller's walk; a call through a `with` parameter whose type is the group's empty
    /// placeholder `()` chooses among these declarations.
    std::unordered_map<std::string, std::vector<const camel::compile::name::Declaration *>>
        callableGroups;
    /// The overload groups a compile-time callable `with` argument named that a body declares,
    /// by the identity text the receiver's hidden `$template:` binding carries: the declarations
    /// are local function nodes rather than module declarations, so they are kept apart from
    /// `callableGroups` under the same key shape. A call through the parameter chooses among
    /// these nodes the way a call written at the group's own place does.
    std::unordered_map<std::string, std::vector<const gct::Node *>> callableLocalGroups;
    /// The round path the current walk is in: one entry per static loop/`static for` round,
    /// `match type` arm, rest/with-rest expansion, rule side or `when` condition, outermost
    /// first. The checker pushes it while it walks a body and the graph builder while it builds
    /// one, so a private record and its read name the same round; an instance body is walked
    /// from its own root, so its entry puts the outer path aside and restores it. The program's
    /// generics state holds the one stack both stages push, and a read is passed the stack (a
    /// `ConstEvalScope::round` names it), not a thread-local copy of it.
    gct::TypedTree::TypeOfRoundPath roundPath;
};

/// The instance whose checked body the graph builder is consuming: one entry per instance entry
/// point (the graph instance's body build, a predicate's constant run, a fold's constant run).
struct InstanceEntry {
    const InstanceTable *table   = nullptr;
    const InstanceRecord *record = nullptr;
};

/// The entry on top of the current stack, or null outside every instance entry.
const InstanceEntry *currentInstance();

/// Puts an instance entry in force for the scope of one entry point; the entries nest, because
/// one instance's body can ask for another instance while it is built.
class InstanceScope {
  public:
    InstanceScope() = default;
    InstanceScope(const InstanceTable *table, const InstanceRecord *record) {
        enter(table, record);
    }
    ~InstanceScope();
    InstanceScope(const InstanceScope &)            = delete;
    InstanceScope &operator=(const InstanceScope &) = delete;

    /// Puts the entry in force until this scope ends (once).
    void enter(const InstanceTable *table, const InstanceRecord *record);

  private:
    bool entered_ = false;
};

/// The record of the copy node `(tree, id)` being read inside an instance entry: the current
/// entry's record when the node is one of its copy's nodes, otherwise the table's record whose
/// copy covers the node. Null when no entry is in force or no copy covers the node (the build is
/// reading a node of the declaration tree itself).
const InstanceRecord *currentInstanceRecordOf(const gct::Tree *tree, gct::Tree::NodeId id);

/// The accessor of an instance copy's records, Shape A: the typed record of a copy node, read
/// through the instance table's record (the copy's records are the declaration tree's records at
/// the copy's node id), at the round path the reading walk is in -- the caller's own round stack,
/// passed in, since a walk's rounds belong to the walk and not to the thread. A read that finds
/// no record at the round or in the tree returns null; two totals count the reads that found a
/// record and the ones that found none.
const gct::TypedTree::TypedNode *instanceTyped(
    const InstanceRecord &record, const gct::Tree *tree, gct::Tree::NodeId id,
    const gct::TypedTree::TypeOfRoundPath &round);

} // namespace camel::compile::typecheck