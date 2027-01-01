// Copyright (c) the OpenCML Organization
// SPDX-License-Identifier: MIT

/*
 * Rebuilding a graph under a type substitution.
 *
 * A frozen graph's node types are written into the record when the graph is encoded
 * (GCNode::typeId, from the draft's node type or from the slot the node reads; graph.cpp
 * typeIdOf / effectiveDraftNodeType), together with the frame layout, the function type and the
 * static area's layout. Nothing of that is a column a pass can rewrite afterwards, and every
 * other graph that calls this one, every reader that already holds the version, and the back end
 * that laid out its frame were all built for the type it has. Replacing a type therefore means
 * **building the graph again** -- the same nodes, the same edges, the same regions, and the new
 * types -- and publishing the result as a new version (design principles 2.1, 11.1). The old
 * version keeps serving whoever holds it, which is exactly why this must not be an edit in place.
 *
 * What the rebuild is:
 *   - `retypeDraft` rewrites the graph one transaction owns: every live node's type, the layout of
 *     the runtime slots, the layout of the static area (but for a slot whose value is an object of
 *     the replaced type: see `leaveStaticObjects`) and the function type. Node kinds, node ids,
 *     the five input lists, the region table, the port lists and the reference table are left
 *     exactly as they are; a capture port's own node type moves with every other node's, and the
 *     closure a value carries is read from those ports (`GraphDraft::closureType`).
 *   - `retypeGraph` decodes one frozen graph, does that, and commits: the graph it returns is the
 *     version the program now holds, and the one it was given is untouched.
 *   - `retypeProgram` does it for every graph the program reaches, in one commit. This is the form
 *     a whole-program type change needs: a call is checked against its callee's signature and a
 *     merge against the types of its arms (graph_edges.cpp), so retyping one graph alone leaves
 *     the two sides disagreeing and the commit refuses the result.
 *
 * What it is not:
 *   - It says nothing about values. A substitution is a statement about types; a node that
 *     computes a value of the old type still computes exactly what it computed (an OPER keeps the
 *     operator it resolved for the old types, unless the caller retargets it), and a static value
 *     stays the object it is. A caller that replaces a type with one of another representation
 *     also rewrites the nodes that build and consume it; that is the rewrite, this is its type
 *     half.
 *   - A static slot whose value is an object of the old type keeps its type and its value
 *     (`GraphRetypeOptions::leaveStaticObjects`), or the rebuild refuses the graph
 *     (std::runtime_error): the value keeps the class it was built with, and the collector is
 *     handed the declared type of the slot when it relocates what the value holds. The node that
 *     reads the value is retyped like every other node, so reconciling the two is the job of the
 *     rewrite that replaces the constructor.
 *   - A component of a *named* type (a declared struct, an enum instance, a module type) is not
 *     reached: a named type's identity is its declaration, so the table has to name that type
 *     itself. Components of tuples, arrays, streams and function types are reached.
 *   - A rebuilt graph is not a graph to *run* before the other half of the rewrite. Its values are
 *     the ones the old type built -- a tuple object where the graph now says enum -- and the
 *     runtime reads a value as the type its record declares (the return of a function, a match, a
 *     print). Measured on the probe case: the rebuilt program commits and dumps, and dies at
 *     run time. Rebuilding the types and rewriting the nodes that build and consume the value are
 *     one change, made in one pass; this is the type half of it, and it is useful on its own for
 *     reading, checking and measuring the type change before the values follow.
 */

#pragma once

#include "camel/core/type/base.h"
#include "camel/graph/stored_kinds.h"
#include "camel/runtime/draft_fwd.h"

#include <functional>
#include <span>
#include <utility>
#include <vector>

namespace camel::runtime {

class RuntimeGraphDraftSession;
class GraphTransaction;
class GCGraph;
class Program;

/// A set of replacements of one type by another, by `TypeId` (the id a frozen node's record
/// stores). Applying it to a type gives the type the table names for it, or -- when a component is
/// named -- the same composite built with the components replaced.
///
/// A type the table does not hold has no id to be named by: `Type::typeId()` is `kNoTypeId` for it,
/// and that value is a sentinel, not an id -- every such type answers it. Naming one of those by
/// `kNoTypeId` therefore names all of them, and one entry would then rewrite every un-interned type
/// in the program, including types in graphs this substitution was never asked about. So an entry
/// whose `from` is not in the table is kept as the *object* it was given (`sameObject_`) and
/// matched by address: a substitution reaches exactly the objects it was handed, and nothing else.
///
/// Such a case is not hypothetical. A rule's right side that is a closure leaves the rule's
/// `name__rhs` graph with a signature result the table does not hold (`stdlib/rulesets/jvp.cml`,
/// `stdlib/rulesets/transpose.cml`: `pow_d(x, y) => (dx, dy) => ...`), and `std::defunctionalize`
/// collects every object equal to a value's type in order to retype all of them
/// (`defunctionalize.cpp`, the `equivalents` table). Before this was kept by address, a program
/// importing those rulesets was refused by `std::defunctionalize` on
/// `rulesets.jvp::jvp_pow_d__rhs`: the signature result had been rewritten to an unrelated
/// family's enum, which is `apply` answering a pair whose key was `kNoTypeId`.
class GraphTypeSubstitution {
  public:
    using Pair = std::pair<camel::core::type::TypeId, camel::core::type::TypeId>;
    /// An entry naming the object itself, for a type the table does not hold.
    using SameObjectPair = std::pair<const camel::core::type::Type *, camel::core::type::Type *>;

    GraphTypeSubstitution() = default;
    GraphTypeSubstitution(std::initializer_list<Pair> pairs);
    explicit GraphTypeSubstitution(std::span<const Pair> pairs);

    /// Records that every occurrence of `from` becomes `to`. One step only: an entry whose target is
    /// another entry's source is not followed (a chain is a mistake, not a shortcut).
    void replace(camel::core::type::TypeId from, camel::core::type::TypeId to);
    void replace(camel::core::type::Type *from, camel::core::type::Type *to);
    /// Records that every function type of `from`'s family -- the same parameters and result in
    /// structure, with the resource clause left out -- becomes `to`. The table's answer to "what
    /// does this type mention" is then the replacement's own answer: an occurrence inside a
    /// signature, an aggregate or a struct/enum field changes wherever its function type is of
    /// the family, whether or not that occurrence has an id of its own in the table.
    void replaceFamily(camel::core::type::Type *from, camel::core::type::Type *to);

    bool empty() const { return pairs_.empty() && sameObject_.empty() && family_.empty(); }
    size_t size() const { return pairs_.size() + sameObject_.size() + family_.size(); }
    const std::vector<Pair> &pairs() const { return pairs_; }

    /// The type this table gives for `type`: the entry naming it -- the object's own entry first,
    /// then the one naming its id -- else the same composite with `apply` run over its components,
    /// else `type` itself. Never null for a non-null argument.
    ///
    /// A named struct or enum instance whose fields would change is rebuilt as a declaration of
    /// the same name, parameters and module, with the fields the table gives; an anonymous struct
    /// is rebuilt field by field. The rebuild is remembered for this table, so two occurrences of
    /// one original type are given the same rebuilt type.
    camel::core::type::Type *apply(camel::core::type::Type *type) const;

  private:
    camel::core::type::Type *applyComponents(camel::core::type::Type *type) const;

    std::vector<Pair> pairs_;
    /// Types the table does not hold, which have no id: kept by address (see the class comment).
    std::vector<SameObjectPair> sameObject_;
    /// Function types of one family, answered by structure rather than by id (replaceFamily).
    std::vector<SameObjectPair> family_;
    /// Original type -> rebuilt named declaration instance, for one table.
    mutable std::vector<SameObjectPair> rebuilt_;
    /// Named declarations whose fields are being mapped right now: a recursive field answers the
    /// original type it names, which the declaration's own rebuild keeps naming itself, instead
    /// of trying to rebuild the declaration inside its own fields forever.
    mutable std::vector<const camel::core::type::Type *> rebuilding_;
};

/// What a rebuild may change beyond the table.
struct GraphRetypeOptions {
    /// Called for every live node with the type the table gave for its old one, and may return the
    /// type that node is to have (nullptr: keep the table's answer). It exists for the rewrites
    /// that know one node's type better than the table does -- a constructor whose payload is one
    /// variant -- and it must not change what the node does: kinds, inputs and payloads are not its
    /// business.
    std::function<camel::core::type::Type *(
        const GraphTransaction &transaction, gc_node_ref_t node, GCNodeKind kind,
        camel::core::type::Type *oldType, camel::core::type::Type *mapped)>
        nodeType;

    /// Leave the declared type of a static slot whose *value* is an object of the replaced type.
    /// Off by default, and the rebuild refuses the case instead (`std::runtime_error`).
    ///
    /// A static slot is not a column a rebuild may rewrite over an object: the value keeps the
    /// class it was built with, and a reader -- the collector above all -- is handed the declared
    /// type when it relocates what the value holds. So the layout keeps the type of the value it
    /// describes, and the node that *reads* that value is retyped like every other node: the graph
    /// then says the value is the new type while the static area says what the value really is,
    /// which is the same stale-value situation as everywhere else in a rebuild and is reconciled
    /// by the rewrite that replaces the constructor.
    ///
    /// It exists because the case is not rare but *typical*: the aggregates a program builds are
    /// kept as static templates (a tuple literal of type `T` puts a `T` in the static area), so a
    /// whole-type substitution on a program that builds a value of the type meets this slot.
    bool leaveStaticObjects = false;

    /// Retype what a graph's signature mentions rather than the signature itself. Off by default,
    /// which is what a whole-type substitution means for a value.
    ///
    /// A graph is a function, so its signature is a function type: a substitution that names that
    /// very type -- the value of a function whose signature it also is, which is one type object --
    /// would leave the graph a value of the new type instead of a function, and every pass that
    /// hands the graph somewhere as a function (`std::opt` hands it to `rules::simplify`) then has
    /// no instance for it. A rewrite that turns the *values* of a function type into something else
    /// sets this: the signature keeps its shape and its parameters follow the substitution.
    bool leaveSignatures = false;
};

/// What one draft's rebuild did. Every count is of the items whose type actually changed, so an
/// all-zero report is a graph the table did not touch at all.
struct GraphRetypeReport {
    size_t nodes               = 0; // live nodes looked at
    size_t edges               = 0; // inputs of every kind, summed over the live nodes
    size_t retypedNodes        = 0;
    size_t retypedSlots        = 0; // runtime slots (the frame layout)
    size_t retypedStaticSlots  = 0; // static slots (the static area's layout)
    size_t leftStaticSlots     = 0; // static slots whose value is an object of the old type
    size_t retypedRegions      = 0; // region form ports
    bool signature             = false;

    bool changed() const {
        return retypedNodes != 0 || retypedSlots != 0 || retypedStaticSlots != 0 ||
               retypedRegions != 0 || signature;
    }
};

/// Rewrites the graph `transaction` owns so that every type it names is the one the table gives
/// for it. Kinds, ids, edges, regions and references are untouched. Throws std::runtime_error when
/// a static value would have to be given a type its object does not have, unless
/// `leaveStaticObjects` says to leave it.
GraphRetypeReport retypeDraft(
    GraphTransaction &transaction, const GraphTypeSubstitution &types,
    const GraphRetypeOptions &options = {});

/// The rebuild of one frozen graph: decode `source` into the session, retype it, commit. Returns
/// the version of that graph in the program the commit made -- `source` itself when nothing
/// changed and the commit recognized the content (a rebuild of nothing is the same graph). The
/// commit is the session's, so it also publishes what else the caller edited in it.
///
/// `report` is filled with what the draft's rebuild changed (when it is not null).
GCGraph *retypeGraph(
    RuntimeGraphDraftSession &session, GCGraph *source, const GraphTypeSubstitution &types,
    const GraphRetypeOptions &options = {}, GraphRetypeReport *report = nullptr);

/// What a whole-program rebuild did.
struct ProgramRetypeReport {
    size_t graphs        = 0; // graphs the program reaches
    size_t rebuilt       = 0; // of them, the ones the table changed
    size_t retypedNodes  = 0;
    size_t retypedStatic = 0;
    size_t leftStatic    = 0; // static values that kept their type: see leaveStaticObjects
    // program-holder-exempt: kept-by-another-root -- the session's commit made it and the
    // session's ProgramHold keeps it; the report only names it.
    const Program *program = nullptr; // the program the commit made
};

/// The whole-program form: retype every graph the program reaches and commit once. The graphs keep
/// their GraphIds (a rebuild is a new version of the same graph, not another graph), so functions,
/// references and specializations keep naming them.
const Program *retypeProgram(
    RuntimeGraphDraftSession &session, const GraphTypeSubstitution &types,
    const GraphRetypeOptions &options = {}, ProgramRetypeReport *report = nullptr);

} // namespace camel::runtime
