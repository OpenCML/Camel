// Copyright (c) the OpenCML Organization
// SPDX-License-Identifier: MIT

#pragma once

#include <cstdint>
#include <functional>
#include <map>
#include <memory>
#include <optional>
#include <string>
#include <unordered_map>
#include <unordered_set>
#include <vector>

#include "camel/common/scope.h"
#include "camel/compile/gct.h"
#include "camel/compile/gir/types.h"
#include "camel/core/source/ids.h"

namespace camel::compile::gir {

using node_scope_t     = Scope<std::string, node_handle_t>;
using node_scope_ptr_t = std::shared_ptr<node_scope_t>;

/// The SSA environment of one build: which `var`s are built as values, and which declaration each
/// name means where.
///
/// **The unit of SSA information is a declaration, not a name.** A region declares a name at most
/// once (`Builder::insertNode` refuses the second), so "the current value of `x`" is really "the
/// current value of the declaration this region's `x` denotes" -- and two declarations that happen
/// to share a name (`var x` in a block, another `var x` in a branch arm inside it) are two facts,
/// not one. The environment is therefore keyed by the declaration: `decl_key_t` is one number per
/// declaration, minted here, and a name only says *which* declaration a use site means
/// (`find` resolves it through the region chain, which is the language's own name binding).
///
/// Every fact SSA adds to a build is here, and nothing else owns it:
///
///   * which declaration each region's names mean, and what a write of one must enter (`Entry`);
///   * the loop head that carries a declaration as a value: the body's port (`Entry::port`);
///   * what each arm of a branch wrote, and the value each declaration had where the arm began
///     (`ArmWrites`, one record per arm, which is a region); a binding an arm moved goes back when
///     the arm ends.
///
/// No value is stored a second time. The current value of a declaration is the value its region
/// binds its name to -- `nodeScope_`'s map, the binding every read of the name already goes
/// through, SSA or not -- and `valueOf` is how a reader that has only the declaration asks for it.
/// `rebind` is the one place a write moves it, and that write is the whole of the change: there is
/// no second table to keep in step, and so no way for the two readings of one name to part.
class SsaEnv {
  public:
    using Type       = camel::core::type::Type;
    using decl_key_t = uint32_t;

    /// One declaration: who it is, and what a write of it must enter. It holds no value: what a
    /// declaration stands for now is the region's own binding of its name (`valueOf`), which is the
    /// binding every read and every write of that region already goes through.
    struct Entry {
        /// The type the cell would have held, so a later write enters it as a store into that cell
        /// did. A loop's port carries the state's type instead (the type it started from).
        Type *type = nullptr;
        /// The port of a loop body's region, when a loop head carries this declaration as a value:
        /// a write inside the body is the round's next state, recorded against it. Set
        /// on the body's own declaration of the name, so a write inside the body finds the
        /// innermost head and a write after the loop finds the enclosing one. This is which head
        /// carries the declaration, not what it holds: it stays put while the value moves.
        node_handle_t port = nullptr;
        /// The name the region declares for it, which is the name a JOIN hands on, and the key of
        /// the binding that holds its value.
        std::string name;
        /// The GCT node the declaration was written as. Null for a port, which is the region's own
        /// binding of a name and no declaration of the program.
        const GCT::Node *decl = nullptr;
        /// The region the declaration belongs to: one region's fact, and the one binding of the name
        /// whose value is this declaration's.
        node_scope_ptr_t region;
        decl_key_t key = 0;
    };

    /// The writes one arm of a branch made, as the arm ended: the declaration each wrote and the
    /// value it ended with, in the order they were first written. The arm owns this record -- an
    /// arm is a region, and this is what the region wrote -- and the JOIN is what reads it.
    class ArmWrites {
      public:
        void record(decl_key_t decl, node_handle_t value);
        /// The value this arm ended the declaration with, null when the arm did not write it.
        node_handle_t valueOf(decl_key_t decl) const;
        /// The declarations the arm wrote, in the order it first wrote each.
        const std::vector<decl_key_t> &order() const { return order_; }
        /// The value the declaration had where the arm began, taken at the arm's first write of it;
        /// null when the arm did not write it.
        node_handle_t before(decl_key_t decl) const;
        bool wrote(decl_key_t decl) const { return values_.contains(decl); }

      private:
        friend class SsaEnv;
        std::unordered_map<decl_key_t, node_handle_t> values_;
        std::unordered_map<decl_key_t, node_handle_t> before_;
        std::vector<decl_key_t> order_;
    };

    /// What a branch's JOIN carries: the declarations its arms wrote, the type every arm hands each
    /// of them in, and the value each arm hands it -- the value the declaration had before the
    /// branch for an arm that wrote nothing -- in the join's order. One declaration is the common
    /// case and reaches the join as one value; two or more reach it as a tuple of one value slot,
    /// which is how a loop with several states already hands its round to the next head.
    struct BranchCarry {
        /// False when a declaration has no one slot type for the join: it had no value where the
        /// branch was entered, or an arm hands it a value of another type than the one it entered
        /// with.
        bool complete = true;
        std::vector<std::string> names;
        std::vector<Type *> types;
        /// `values[arm][i]`: the value arm `arm` hands the join for `names[i]`.
        std::vector<std::vector<node_handle_t>> values;
    };

    /// How the graph builder asks what a value's type is. The environment holds values, not types
    /// of nodes, so the one question it cannot answer alone is asked of its owner.
    using type_of_t = std::function<Type *(node_handle_t)>;

    /// `var x = e` built as a value: `region` declares `x`, and the value it was built with is the
    /// value `region` already binds the name to. `decl` is the GCT node the declaration was written
    /// as (null when the region binds a name to a port of its own). Answers the declaration's key.
    decl_key_t declare(
        const node_scope_ptr_t &region, const std::string &name, const GCT::Node *decl, Type *type);
    /// A loop body's declaration of the name of a `var` the head carries as a value: the region
    /// binds the name to the port, and a write of it is the round's next state of that port.
    void declarePort(
        const node_scope_ptr_t &region, const std::string &name, node_handle_t port, Type *type);

    /// The declaration `name` denotes from `region` outwards; null when the name is no SSA value
    /// here.
    const Entry *find(const node_scope_ptr_t &from, const std::string &name) const;
    /// The same, writable: the entry a write replaces.
    Entry *mutableFind(const node_scope_ptr_t &from, const std::string &name);
    /// The value a declaration stands for now: the binding of its name in the region that declared
    /// it. One place, and the one every read of the name already takes.
    node_handle_t valueOf(const Entry *entry) const;
    /// How many declarations stand for `node` now: a value that has one holder is one no other
    /// name can observe.
    size_t holdersOf(node_handle_t node) const;
    /// Whether `node` is the port of a loop head that carries a declaration as a value.
    bool isPort(node_handle_t node) const { return ports_.contains(node); }
    /// The port a loop head carries `name` with, from `region` outwards; null when no head does.
    node_handle_t portOf(const node_scope_ptr_t &from, const std::string &name) const;
    /// The ports of the loop heads around `region`: what a loop written inside another loop's body
    /// has to hand its record back to when it is done.
    std::vector<node_handle_t> portsInScope(const node_scope_ptr_t &from) const;

    /// A write of `name`: the declaration's value becomes `value`. The value is moved in one place,
    /// the region's own binding of the name, which is what every read of it takes. A write inside
    /// an arm of a branch, to a declaration made outside that arm, is the arm's: the arm remembers
    /// the value the declaration had where it began and the value it ends with, and `endArm` gives
    /// the binding back, so a sibling arm enters with the value the branch was entered with. The
    /// declaration is the arm's only when the arm's scope lies in its region: a declaration another
    /// body makes while the arm is open (a top-level function the arm's call builds) is that
    /// body's.
    void rebind(const node_scope_ptr_t &from, const std::string &name, node_handle_t value);

    /// An arm of a branch begins: `writes` is its record and `scope` the block scope its body is
    /// built in. A declaration made in `scope` or inside it dies with the arm and is not the
    /// branch's to carry.
    void beginArm(ArmWrites *writes, const node_scope_ptr_t &scope);
    /// The arm ends: every binding it moved goes back to the value it had where the arm began.
    void endArm();
    /// What the branch whose arms these are carries: every declaration they wrote, at the type
    /// they all hand it in. Null when no arm wrote one; `complete` is false when a declaration has
    /// no one slot type (see `BranchCarry`).
    std::optional<BranchCarry> branchCarry(
        const std::vector<const ArmWrites *> &arms, const node_scope_ptr_t &from,
        const type_of_t &typeOf) const;

    /// A write to a `var` built as a value stores nothing, so the value nobody reads is a value
    /// node with no user: the dropped-value report reads this, and it is the store's own report
    /// (the assignment as written) said of the value instead of the store.
    void noteWrite(node_handle_t value, camel::source::origin_id_t origin);
    const std::unordered_map<node_handle_t, camel::source::origin_id_t> &writes() const {
        return writes_;
    }
    /// Moves the values a write or a loop port stands for through `mapping`; a value the table
    /// does not name is unchanged. A top-level value built in a unit top graph is copied into the
    /// root before the reads that report the build, so the rows have to name the copy.
    void remapNodes(const std::unordered_map<node_handle_t, node_handle_t> &mapping) {
        std::unordered_map<node_handle_t, camel::source::origin_id_t> writes;
        writes.reserve(writes_.size());
        for (const auto &[value, origin] : writes_) {
            const auto found = mapping.find(value);
            writes.emplace(found != mapping.end() ? found->second : value, origin);
        }
        writes_.swap(writes);
        std::unordered_set<node_handle_t> ports;
        for (const node_handle_t port : ports_) {
            const auto found = mapping.find(port);
            ports.insert(found != mapping.end() ? found->second : port);
        }
        ports_.swap(ports);
    }

  private:
    /// One region's part of the environment: the declarations it made, by the name it made each
    /// with. A name is one declaration here, so the name only selects one.
    struct Region {
        std::unordered_map<std::string, decl_key_t> bindings;
        std::unordered_map<decl_key_t, Entry> entries;
    };

    /// The entry of `key`, or null when no declaration carries it.
    const Entry *entryOf(decl_key_t key) const;
    Entry *entryOf(decl_key_t key);
    /// The entry of `key`, when the live names still denote it (`find(from, entry->name)` is it).
    const Entry *liveEntryOf(const node_scope_ptr_t &from, decl_key_t key) const;
    /// Whether `region` is `scope` or lies inside it.
    static bool within(const node_scope_ptr_t &region, const node_scope_ptr_t &scope);

    /// The regions, by their scope object. A region's table outlives the build of its body: a
    /// template's or a decorated graph's scope object is entered again for every instance of it, so
    /// the declarations it made are what the next build of the same body starts from -- the same
    /// scope the reads are resolved in, and the same lifetime.
    std::map<node_scope_ptr_t, Region> regions_;
    /// Every declaration ever made in this build, by its key. The entries live in `regions_`; this
    /// is how a declaration is found without knowing which name or region it came from (the JOIN
    /// asks that of the declaration it carries).
    std::unordered_map<decl_key_t, Entry *> decls_;
    /// The arms being built, innermost last.
    struct OpenArm {
        ArmWrites *writes = nullptr;
        node_scope_ptr_t scope;
    };
    std::vector<OpenArm> arms_;
    /// The ports loop heads carry declarations with.
    std::unordered_set<node_handle_t> ports_;
    decl_key_t nextKey_ = 1;
    std::unordered_map<node_handle_t, camel::source::origin_id_t> writes_;
};

} // namespace camel::compile::gir