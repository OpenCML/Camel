// Copyright (c) the OpenCML Organization
// SPDX-License-Identifier: MIT

/*
 * The module environment table: the name-to-graph binding a function value will carry
 * (`docs/design/graph-model/model.cn.md` §2.2;
 * `docs/design/graph-model/model.cn.md` §2.1-2.2). A table belongs to one module in one
 * program load; its entries are the top-level functions the module declares and the generic
 * instances whose template it declares. The table is immutable within the load. The load attaches
 * one table set to its `Program` in the transitional index, and every function value the load makes
 * names its module's table.
 *
 * This file is the kernel's shape and the stable key encoding only. The rows the table is built
 * from come from the compile side's in-memory manifest after all units, including cached ones, are
 * loaded
 * (`src/compile/include/camel/compile/...`); topology and the engine's lookup rules are next.
 */

#pragma once

#include "camel/runtime/graph.h"

#include <cstddef>
#include <cstdint>
#include <functional>
#include <memory>
#include <span>
#include <string>
#include <string_view>
#include <unordered_map>
#include <utility>
#include <vector>

namespace camel::runtime {

/// What an entry names: a function the module declares, or one generic instance of its template.
enum class EnvEntryKind : std::uint8_t {
    Plain,
    Instance,
};

/// The identity of one table entry: module identity + qualified name + overload signature (the
/// template's declaration for an instance) + the declaration's ordinal among same-signature
/// overloads, plus the type and constant arguments for an instance. For a plain function the two
/// argument lists are empty. The module is the declaring module's identity: the template's module
/// for an instance, even when another unit requested it (its owner only owns the graph). The
/// ordinal tells apart same-signature overloads whose only difference is a `when` condition; a
/// unique declaration has ordinal `"0"`.
struct EnvEntryKey {
    std::string module;
    std::string qualifiedName;
    std::string signature;
    std::string overload;
    std::vector<std::string> typeArguments;
    std::vector<std::string> constArguments;
    /// For a rest/with-rest call expansion: the type of every argument the pack takes, in
    /// declaration order (empty for every other instance). It is part of the key before the
    /// declaration and enclosing-instance fields, as `encodeInstanceKey` writes it.
    std::vector<std::string> expandedArguments;
    EnvEntryKind kind = EnvEntryKind::Plain;
    /// For an instance of a template written inside a body: the identity of its declaration node
    /// and the key of the instance whose body it is written in (empty when that body is not an
    /// instance). A module's top-level template has neither, and its entry is the same bytes it
    /// always was.
    std::string declarationIdentity;
    std::string enclosingInstance;

    bool operator==(const EnvEntryKey &other) const = default;
};

/// The stable string a by-name reference names an entry by. It is the fields module, qualified
/// name, signature, overload ordinal, the type argument list, the constant argument list, the
/// expanded argument list of a rest/with-rest call expansion (present only then), the declaration
/// and enclosing-instance fields of an instance of a template written in a body (both present only
/// then) and the kind (`plain` or `instance`), in that order. A field is its decimal byte length,
/// `:`, and its bytes; a list is its decimal count written as such a field, then that many
/// argument fields. A plain function has two empty lists and ends `1:01:05:plain`; an instance of a
/// top-level template ends `8:instance`. Lengths make the string unambiguous without separators.
/// These are the manifest instance key's bytes: the type and constant argument strings are the
/// compiler's stable identities for those arguments, in declaration order, and this function does
/// not re-encode a type.
std::string envEntryKey(const EnvEntryKey &key);
/// The module a by-name reference's encoded key declares its entry in: the first field of the key
/// (`envEntryKey`). Empty when the key carries no module field.
std::string_view envEntryKeyModule(std::string_view encodedKey);

/// One entry: its key and the graph it names. The graph is not owned by the table; a program
/// that holds the table roots its declaration entries (a declaration is kept whether or not a call
/// reaches it, and a by-name reference names an entry rather than a graph id), while an instance
/// entry's graph is kept only while a holder reaches it -- an instance was made for a use, and the
/// rewrite that removes the last use takes it away. A table entry is looked up by its encoded key,
/// which is also what a by-name reference stores.
struct EnvEntry {
    EnvEntryKey key;
    GCGraph *graph = nullptr;
};

class EnvTableSetBuilder;
class EnvTableSet;
class Program;

/// One module's table. Entries are sorted by encoded key and import links name the target module's
/// table without copying its entries: a lookup that misses an own entry follows the import link to
/// the target and asks that table for its own entry. The table is immutable once the builder hands
/// out its set.
///
/// A table is an object of the graph space (docs/design/graph-model/storage.cn.md §7): the
/// load builds it there, a function value holds it by reference and marks it through `updateRefs`
/// (function -> table -> the graphs its entries name and the tables its imports name), and the
/// graph-space sweep frees it when nothing reaches it. It owns no graph and no other table: an
/// entry names a graph the program holds, an import names a table of the same set.
class EnvTable final : public camel::core::rtdata::Object {
  public:
    EnvTable(const EnvTable &)            = delete;
    EnvTable &operator=(const EnvTable &) = delete;
    ~EnvTable() override                  = default;

    /// Every table is its own identity; a table is not equal to another one and is not cloned.
    bool equals(
        const camel::core::rtdata::Object *other, const camel::core::type::Type *type,
        bool deep = false) const override;
    camel::core::rtdata::Object *clone(
        camel::core::mm::IAllocator &allocator, const camel::core::type::Type *type,
        bool deep = false) const override;
    void print(std::ostream &os, const camel::core::type::Type *type) const override;
    /// Marks the graphs the entries name and the tables the imports name (graph-space objects; a
    /// target the collector already freed is left where it is).
    void updateRefs(
        const camel::core::rtdata::Object::RefRelocator &relocate,
        const camel::core::type::Type *type) override;

    const std::string &moduleKey() const { return moduleKey_; }

    /// The environment's number: a table built for a load or a range of its own gets a number no
    /// other environment has, and a copy (`copyEnvTableSet`, `copyEnvTableClosure`) keeps the
    /// number of the table it copies. Two tables of one graph version with the same number are the
    /// same environment in two programs (each still carries its own table for its names and its
    /// lifetime); a table set rebuilt over other graph versions (`remapEnvTableGraphs`) is a new
    /// environment with new numbers. The number is process-wide and never reused, so it names the
    /// environment for as long as any table or cache entry refers to it, without a pointer to a
    /// table another program owns.
    std::uint64_t envId() const { return envId_; }

    std::span<const EnvEntry> entries() const { return entries_; }

    /// The entry this table itself owns for `encodedKey`; nullptr when it has none.
    const EnvEntry *findOwn(std::string_view encodedKey) const;

    /// Own entry, or the target table's own entry through an import link. Target tables are the
    /// modules this table was linked to; looking up a name does not copy it into this table. When
    /// `owner` is given, it receives the table that holds the entry found: this table for an own
    /// entry, the imported table for one found through a link, nullptr when there is none. That
    /// table is the table the name's graph reads its names in.
    const EnvEntry *lookup(std::string_view encodedKey, const EnvTable **owner = nullptr) const;
    const EnvEntry *lookup(const EnvEntryKey &key, const EnvTable **owner = nullptr) const {
        return lookup(envEntryKey(key), owner);
    }

    /// The import links, sorted by target module key. Each target is another table in the same set.
    std::span<const std::pair<std::string, const EnvTable *>> imports() const { return imports_; }

  private:
    friend class EnvTableSetBuilder;
    friend class Program;
    EnvTable(
        std::string moduleKey, std::uint64_t envId, std::vector<EnvEntry> entries,
        std::vector<std::string> encodedKeys);
    void setImports(std::vector<std::pair<std::string, const EnvTable *>> imports) {
        imports_ = std::move(imports);
    }

    std::string moduleKey_;
    std::uint64_t envId_ = 0;
    std::vector<EnvEntry> entries_;
    std::vector<std::string> encodedKeys_; // aligned with entries_, sorted
    std::vector<std::pair<std::string, const EnvTable *>> imports_;
};

/// Every module's table in one program load, by module key. A load has one table per module,
/// including a module with no functions or instances (an empty table is still a table); the tables
/// are shared within the load and imports point into the same set.
///
/// The set is an object of the graph space like its tables: a Program's table set is the set its
/// load attached (`ProgramEnvTables::setEnvTables`); the manager records which program attached it
/// (`GCGraphManager::envTableSetOwner`, `programOfEnvTable`) and marks the set while that program
/// is rooted, and the set marks its tables. A set is attached to one program only.
class EnvTableSet final : public camel::core::rtdata::Object {
  public:
    EnvTableSet(const EnvTableSet &)            = delete;
    EnvTableSet &operator=(const EnvTableSet &) = delete;
    ~EnvTableSet() override                     = default;

    /// Every set is its own identity; a set is not equal to another one and is not cloned.
    bool equals(
        const camel::core::rtdata::Object *other, const camel::core::type::Type *type,
        bool deep = false) const override;
    camel::core::rtdata::Object *clone(
        camel::core::mm::IAllocator &allocator, const camel::core::type::Type *type,
        bool deep = false) const override;
    void print(std::ostream &os, const camel::core::type::Type *type) const override;
    /// Marks every table of the set.
    void updateRefs(
        const camel::core::rtdata::Object::RefRelocator &relocate,
        const camel::core::type::Type *type) override;

    const EnvTable *table(std::string_view moduleKey) const;
    bool contains(std::string_view moduleKey) const { return table(moduleKey) != nullptr; }
    std::span<const EnvTable *const> all() const { return tables_; }
    std::size_t size() const { return tables_.size(); }
    /// The table that holds `graph` as one of its own entries. A graph an entry names reads its
    /// names in that entry's table; when more than one table of the set names the graph, the first
    /// one in module-key order owns it (the order `all()` returns). The set records every entry
    /// graph's table once, from the entries it is built with, and the tables' entries do not
    /// change after the set is built: the answer is a lookup, not a scan of the entries. nullptr
    /// when no entry names the graph (a generated graph, or the root of a program whose root table
    /// stands for it).
    const EnvTable *tableOwning(const GCGraph *graph) const;

  private:
    friend class EnvTableSetBuilder;
    friend class Program;
    explicit EnvTableSet(std::vector<const EnvTable *> tables);

    std::vector<const EnvTable *> tables_; // sorted by module key
    /// Each entry graph → the index in `tables_` of the table that names it. The graph object is
    /// the key: an entry names the graph object it holds (`EnvEntry::graph`), and a table set
    /// belongs to one program, which holds one object per graph for as long as it lives.
    std::unordered_map<const GCGraph *, std::size_t> graphTables_;
};

/// Builds one table set for a load from the rows the compile side has already merged. It adds only
/// modules, entries and import links; it does not make graphs, bind them or encode anything. A
/// duplicate encoded key, an entry for an unknown module, a missing graph, or an import to an
/// unknown module is an error and is reported by `error()`; `build()` then returns nullptr instead
/// of dropping a row, and the builder is single-use.
class EnvTableSetBuilder {
  public:
    EnvTableSetBuilder();
    ~EnvTableSetBuilder();
    EnvTableSetBuilder(const EnvTableSetBuilder &)            = delete;
    EnvTableSetBuilder &operator=(const EnvTableSetBuilder &) = delete;

    /// Declares a module, so that an empty table exists for it. A duplicate declaration is an
    /// error. `sameEnvironment` names the table whose environment the new table is (a copy): the
    /// new table keeps that table's environment number. With none the new table is a new
    /// environment and gets a number of its own.
    void addModule(std::string moduleKey, const EnvTable *sameEnvironment = nullptr);

    /// Adds one function or instance entry. `key.module` is the table the entry belongs to and
    /// must already be declared; the graph must be one the load installed (the builder checks the
    /// pointer is present, not which program it came from).
    void addEntry(EnvEntryKey key, GCGraph *graph);

    /// Asks `fromModule`'s table to reach `targetModule`'s table. Both modules must be declared;
    /// a self-import has no effect. A repeated link is one link.
    void addImport(std::string fromModule, std::string targetModule);

    /// Builds the set in the graph space and returns it; the set is registered with the graph
    /// manager when a Program attaches it (`ProgramEnvTables::setEnvTables`). The caller attaches
    /// it before a collection can run (the load does so immediately), and the set is unowned until
    /// then.
    EnvTableSet *build();

    /// Empty until a check fails; the first failure is kept.
    const std::string &error() const;

  private:
    struct Impl;
    std::unique_ptr<Impl> impl_;
};

/// What the walk behind `remapEnvTableGraphs` reads of one graph: the names it resolves through
/// its environment table. A commit rebuilds the tables before it encodes the graph versions it
/// made, so the content of a graph it replaces is the draft, not the copy no encoder has built
/// yet: the session answers for those graphs, and a graph the program holds answers from itself.
/// `content` is the graph the walk knows the content by.
class EnvTableGraphContent {
  public:
    virtual ~EnvTableGraphContent() = default;

    /// Visits every name the content of `content` resolves through its environment table, as the
    /// symbol text the reference table stores: a by-name callee and a by-name function value its
    /// static area holds are both names the table has to answer (`GCGraph::forEachNamedReference`,
    /// `GraphDraft::forEachNamedReference`). A table's import links cover every name its graphs
    /// resolve, not only the ones a node calls.
    virtual void eachNamedReference(
        const GCGraph *content, const std::function<void(std::string_view)> &visit) const = 0;
};

/// A graph of the program version a commit delivers, with the module of the table the graph reads
/// its names in: the table that names it as an entry, else the table of the nearest graph its
/// outer chain names, else the root table's module -- the rule `enclosingTableBy` states and
/// `Program::enclosingTable` answers. The caller states it, because the tables the rebuild starts
/// from are the old ones while the graphs it reads are the versions the commit delivers.
struct EnvTableNamedGraph {
    const GCGraph *graph = nullptr;
    std::string homeModule;
};

/// A new table set with the same modules, entries and import links as `tables`, every entry whose
/// graph is a key of `fresh` naming the mapped graph instead. A commit passes the graphs it
/// encoded under their old versions; an entry of a graph the commit did not change keeps the
/// graph `tables` already named. Every graph of `namedGraphs` brings the modules of its by-name
/// references into the import links of the table it reads its names in (the graph is read through
/// `content` when one is given -- a commit's new versions are not encoded yet -- and from the
/// graph itself otherwise); an unchanged graph's names are already covered by the links `tables`
/// carries. The returned set is independent of `tables`; the old set and the old program stay as
/// they were. The set states other graph versions, so it is a new environment: its tables get
/// environment numbers of their own. Nullptr when the set cannot be rebuilt.
EnvTableSet *remapEnvTableGraphs(
    const EnvTableSet &tables, const std::unordered_map<const GCGraph *, GCGraph *> &fresh,
    std::span<const EnvTableNamedGraph> namedGraphs, const EnvTableGraphContent *content = nullptr);

/// A new table set with the same modules, entries and import links as `tables`, every entry naming
/// the same graph: one program's set under another program's name (a closure program, a working
/// copy, a satellite). Every table keeps the environment number of the table it copies: the
/// program names the same environments in a set of its own. The returned set is independent of
/// `tables`; the old set and its tables stay as they were. Nullptr when the set cannot be rebuilt.
EnvTableSet *copyEnvTableSet(const EnvTableSet &tables);

/// A new table set holding `root` and the tables it imports, transitively: the same modules, the
/// same entries (naming the same graphs) and the same import links, built from the tables a
/// function value carries without the set the load they came from built. Null when `root` is null.
/// An entry whose graph is a key of `fresh` names the mapped graph instead, so a value's tables
/// can be rebuilt over the graph versions a commit made. Every table keeps the environment number
/// of the table it copies (a remap, which states other graph versions, is the new environment).
/// The returned set is independent of the
/// set `root` belongs to; the old set and its tables stay as they were. Throws when the replay
/// fails a check of the builder (the tables come from a valid set, so the failure is an
/// allocation or an inconsistency in already-built tables).
EnvTableSet *copyEnvTableClosure(
    const EnvTable *root, const std::unordered_map<const GCGraph *, GCGraph *> &fresh = {});

} // namespace camel::runtime