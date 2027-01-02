// Copyright (c) the OpenCML Organization
// SPDX-License-Identifier: MIT

/*
 * The resources a built body touches, once the program's effect analysis has measured them: the
 * check that holds a declaration to the clause it wrote, and the order of the effects that reach
 * one resource. The walk that finds what a body touches, and the settle that publishes it, are
 * the program's effect analysis's (effect_analysis.cpp). Nothing here is read from the running
 * program: a node publishes its own signature -- an operator's from the operator table, a callee's
 * from its own measurement, a call's from the value it goes through -- and what those signatures
 * mean is camel/core/resource_semantics.h. What a violation sounds like is
 * builder_diagnostics.cpp's.
 */

#include "builder.h"
#include "builder_helpers.h"
#include "camel/core/resource_semantics.h"

#include "camel/core/error/diagnostics/messages/semantic.h"
#include "camel/core/operator_names.h"
#include "camel/core/operator_table.h"
#include "camel/core/type/composite/array.h"
#include "camel/core/type/composite/stream.h"
#include "camel/core/type/composite/struct.h"
#include "camel/core/type/composite/tuple.h"
#include "camel/core/type/text.h"
#include "camel/runtime/resources.h"
#include "camel/utils/type.h"

#include <algorithm>
#include <format>
#include <map>
#include <optional>
#include <string>
#include <unordered_map>
#include <unordered_set>
#include <vector>

using namespace std;
using namespace camel::core::type;

namespace sem = camel::core::sem;

namespace camel::compile::gir {

using sem::ResourceSignature;

namespace {

// One resource a node reaches, named the way the body it is written in names it: a parameter of
// the body, or an ambient resource (`console`, `fs`) by the name the declaration gave it. Two
// effects reach the same resource exactly when their keys are equal (design principles 3.3);
// a node whose reach the walk cannot place is `unnamed` and stands for every resource at once.
// Whether two accesses to one resource need an order edge is the resource declaration's answer,
// asked through `sem::commute` (design principles 3.3, the resource effect system): this walk says
// what a node touches, and the four equalities are computed in one place.
struct ResourceKey {
    std::string key;
    sem::AccessMode mode = sem::AccessMode::ReadModifyWrite;
    sem::ResourceModifiers modifiers;
    // The reference value the access goes through (resources.cn.md 7: "对同一个引用值"): the
    // parameter or capture port, or the node that made the handle; unset for an ambient resource
    // and for a parameter the key already pins. Two accesses cover one another only through one
    // value: two same-typed references are one key here (they may be one box) but two values.
    std::optional<draft_node_ref_t> root;
    /// The class of the resource the key names, so that a class-any access ("any one of this
    /// class") can find every access of its class without turning into an access to every resource
    /// (effect-facts.cn.md 1).
    sem::ResourceClass cls = sem::ResourceClass::Unknown;
};

struct ResourceKeys {
    std::vector<ResourceKey> keys;
    /// `any <class>`: any one resource of the class, with the access the declaration gave it
    /// (effect-facts.cn.md 1). These are ordered against the accesses of their class only.
    std::vector<sem::AnyUse> anyOf;
    bool unnamed = false;
    /// `*`: the effect reaches every resource with this access (`uses *`, `uses var *`, `uses [*,
    /// var *]`; `process::exit` writes every resource). The accesses it names are every resource's,
    /// so it is ordered against every other effect in the block: a write after everything written
    /// or read before it, and a read after every write before it (a sync edge) and before every
    /// write after it.
    std::optional<sem::AccessMode> anyResource;
    /// The type wrote `*` itself, as opposed to a class the reading could not name (`any unknown`).
    /// Both order against every resource alike, but only the written `*` is a write of everything
    /// the runtime reading certifies as a sync predecessor of a later read.
    bool star = false;
    /// An access of class Unknown that names no value (`any unknown`): it reaches every resource,
    /// as `*` does, but it is a class-any access and the runtime reading cannot certify it as a
    /// write of everything when it stands for a body's reach; it waits with an order edge.
    bool classAnyUnknown = false;
};

// One write on one resource in one block, with what the write said about itself and where it was
// written. `covered` is not a fact about the write alone: a later write through the same reference
// value, itself directly written in this block, overwrites it with `overwriting`
// (`overwrites` below), and from then on no read reads it.
struct WriteAccess {
    draft_node_ref_t node = 0;
    sem::AccessMode mode  = sem::AccessMode::Read;
    sem::ResourceModifiers modifiers;
    std::optional<draft_node_ref_t> root;
    // An operator node's own write in this block, not a call, a branch, a loop, a binding or an
    // owner node standing for a region: only an operator's own write can cover or be covered
    // (resources.cn.md 7).
    bool direct = false;
    // The runtime reading recognizes this write as one reaching every resource, so a later read
    // of any resource can wait on it with a sync edge. A call, branch, loop, binding or owner node
    // that stands for every resource only because its access is not pinned to one may touch
    // anything, but the runtime does not see that from its footprint: it is ordered with later
    // reads, not a sync predecessor of them.
    bool sync = true;
    // A later write covers this one: it is not read by a read after that write.
    bool covered = false;
};

// Whether `later` covers `earlier` (resources.cn.md 7, reference: evaluation 6.9): the later
// write's declared law is `overwriting`, both writes are written directly in the block, and both
// go through one reference value -- two same-typed references are not one. The one answer: the
// ordering asks it for each write a read would wait on, and the dead-store elimination the
// document names as the reason for the rule asks the same question of the write it would remove.
bool overwrites(const WriteAccess &earlier, const WriteAccess &later) {
    return later.direct && later.modifiers.overwriting && earlier.direct &&
           earlier.root == later.root;
}

// What the positions of a `sync` block's chain would ask -- one statement follows the other -- is
// not repeated here: this only says which effects touch one resource, and the chain keeps its own
// statement order. An effect whose reach cannot be placed is ordered against everything, the way
// an undeclared operator is read as touching "全局" (design principles 3.3).
ResourceKeys resourceKeysOf(
    const camel::core::sem::ResourceSignature &reach,
    const std::vector<sem::ResourceModifiers> &paramModifiers) {
    ResourceKeys out;
    for (size_t at = 0; at < reach.params.size(); ++at) {
        const auto &use = reach.params[at];
        // One key names one resource, the same `(index, class, name)` this file's `uniteReach` and
        // `addParamUse` keep the identity of: a `var` parameter carries the cell it names and the
        // handle that cell holds as two entries (`sem::ResourceSignature::ParamUse`), and they are
        // two resources. A key on the number alone made them one, and ordered an effect on the cell
        // against an effect on the box as if they were one thing.
        //
        // The mode is not part of the key (read and write of one resource are one key), but the
        // walk needs it to tell a read after a write from a write after a read or a write after a
        // write: the first is a sync edge, the other two order edges (evaluation 6.9). The
        // modifiers stay off the key for the same reason; they are carried beside it: the key
        // already pins the parameter, so it is one reference value and needs no root.
        out.keys.push_back(
            ResourceKey{
                .key = std::format(
                    "p{}:{}:{}",
                    static_cast<int>(use.index),
                    static_cast<int>(use.cls),
                    use.name),
                .mode = use.mode,
                .modifiers =
                    at < paramModifiers.size() ? paramModifiers[at] : sem::ResourceModifiers{},
                .cls = use.cls});
    }
    for (const auto &use : reach.ambient) {
        // An ambient resource is one state with one name; the accesses name the resource itself,
        // so they are one reference value (unset).
        out.keys.push_back(
            ResourceKey{
                .key       = std::format("a{}", use.name),
                .mode      = use.mode,
                .modifiers = use.modifiers,
                .cls       = sem::ResourceClass::Ambient});
    }
    for (const sem::AnyUse &use : reach.anyOf) {
        // An unnamed class is not a class a declaration wrote: the walk could not name what the
        // effect reaches, so it is the unpinned write of every resource, not a read of one class.
        // Any other class is "any one of this class", ordered only against accesses of that class.
        if (use.cls == sem::ResourceClass::Unknown) {
            out.unnamed = true;
            continue;
        }
        auto found = std::find_if(out.anyOf.begin(), out.anyOf.end(), [&](const sem::AnyUse &own) {
            return own.cls == use.cls;
        });
        if (found == out.anyOf.end()) {
            out.anyOf.push_back(use);
        } else {
            found->mode = sem::uniteAccess(found->mode, use.mode);
        }
    }
    if (reach.anyResource.has_value()) {
        out.star        = true;
        out.anyResource = out.anyResource.has_value()
                              ? sem::uniteAccess(*out.anyResource, *reach.anyResource)
                              : reach.anyResource;
    }
    return out;
}

/// Adds a class-any access to a node's keys: one entry per class, the modes united.
void addAnyUse(ResourceKeys &keys, sem::ResourceClass cls, sem::AccessMode mode) {
    if (cls == sem::ResourceClass::Unknown) {
        keys.unnamed = true;
        return;
    }
    auto found = std::find_if(keys.anyOf.begin(), keys.anyOf.end(), [&](const sem::AnyUse &own) {
        return own.cls == cls;
    });
    if (found == keys.anyOf.end()) {
        keys.anyOf.push_back({cls, mode});
    } else {
        found->mode = sem::uniteAccess(found->mode, mode);
    }
}

// An access an effect left on a resource, kept until something that must follow it is written. The
// accesses kept for one key are the ones the declaration lets be ordered either way, so they carry
// no edge between them; an access that commutes with them joins the group, and one that does not is
// ordered after every member (a read must see every write before it, and `unordered` lets a write
// swap with a write only -- `sem::commute`).
struct OpenAccess {
    draft_node_ref_t node = 0;
    sem::AccessMode mode  = sem::AccessMode::Read;
    sem::ResourceModifiers modifiers;
};

// The accesses still free to run in either order on each resource of one block, every write on each
// resource in writing order, and the accesses that read every resource. The open list drops an
// access once a later access is ordered after it; a read waits on every write before it that it
// conflicts with and that no later write covered, so the writes are kept in their own list, the
// covered ones included (a region's write, stood for by its owner in the block around it, still
// reaches a read written in that block). A write of every resource (an unnamed effect or `*`) is
// kept in the same list under `kAnyResourceKey`: a later read of any resource finds every earlier
// write to every resource in one place, and a later write of every resource finds every earlier
// one there, not only the last.
inline constexpr char kAnyResourceKey[] = "*";

struct BlockEffectOrder {
    std::map<std::string, std::vector<OpenAccess>> open;
    std::map<std::string, std::vector<WriteAccess>> writes;
    /// The class of each named resource key, so that a class-any access finds the accesses of its
    /// class without ordering against every resource (effect-facts.cn.md 1). `*` is of class
    /// Unknown, the top of all classes.
    std::map<std::string, sem::ResourceClass> keyClasses;
    /// The writes and reads of "any one resource of this class" (`any <class>`), kept the way the
    /// named ones are: a class-any write is a write of every resource of its class for ordering,
    /// and a class-any read stands for a read of that class (and waits on writes of it).
    std::map<sem::ResourceClass, std::vector<WriteAccess>> classWrites;
    std::map<sem::ResourceClass, std::vector<OpenAccess>> classOpen;
    /// The accesses that read every resource (`uses *`): a later write of any resource keeps its
    /// place after them, whichever resource it names (design principles 3.3: a read before a write
    /// keeps the order).
    std::vector<draft_node_ref_t> anyReads;
};

} // namespace

void Builder::orderEffectsOnOneResource(const std::vector<ModuleUnit *> &units) {
    // Design principles 3.3: "同一资源自动有序" -- within one function body, effects that really
    // run and reach one resource run in the order they are written, and the compiler writes the
    // edge between them. A write and a later write, and a write after an earlier read, keep their
    // place by an order edge; a read after the write it consumes is joined by a sync edge
    // (evaluation 6.9), because only a sync edge makes the read wait for the write's fault.
    // Without these, `let x = println(9); let y = println(0)` is left to the schedule, and the
    // node VM prints `0` before `9`.
    //
    // The edges are not a version of the resource: the console is ambient state (design
    // principles 3.3), so there is no value that one write hands to the next one, and a data edge
    // would carry "used" with it -- it would make the earlier effect run merely because a later
    // one does, which is exactly what 3.1 refuses ("顺序不决定是否执行"). A `var` cell does have
    // a version: its writes and reads are data edges already (recordWrite,
    // collapseNonEscapingVariableReads), so a cell write or read reaching this walk is a pair that
    // is ordered by its value, and no edge is added beside it.
    //
    // It runs after the effect analysis settles the inferred resources: a call's resources are the
    // ones its callee settled at, so the pairs can only be read once every body is built and the
    // measurements agree.
    for (const ModuleUnit *unit : units) {
        for (const compile_graph_ptr_t &graph : unit->builtBodies) {
            orderEffectsOnOneResourceIn(graph.get());
            // The tails are kept by graph, and the graph is ordered once: its entry is no longer
            // read after this pass.
            effects().blockTailEffectsFor(graph.get()).clear();
        }
    }
}

void Builder::orderEffectsOnOneResourceIn(DraftGraphBuilder *graph) {
    if (graph == nullptr || graph->funcType() == nullptr) {
        return;
    }
    const auto &draft = graph->transaction().graph();
    const auto &blockTails = effects().blockTailEffectsFor(graph);
    // The block ends at the result of its last statement; a statement of a nested block that
    // shares the region is followed by the outer block's later statements, so the last one wins.
    // A node the last statement only hands back was made earlier and does not move that end.
    std::unordered_map<uint32_t, draft_node_ref_t> blockTail;
    for (const auto &[tailRegion, candidates] : blockTails) {
        if (!candidates.empty()) {
            blockTail.emplace(tailRegion, candidates.back());
        }
    }
    // The block an effect is written in decides which effects it is ordered with: an arm and a
    // part of a loop separate blocks, and the regions that only annotate where a node came from
    // are looked through (the notion the seal check and the layout use).
    std::map<uint32_t, BlockEffectOrder> blocks;
    // An effect is written in one block, and it also stands in every block further out, on the node
    // that owns the region between them: an owner runs as a whole with what is under it
    // (docs/design/graph-model/model.cn.md 5.2, `nodeStandsForItsRegion`), and the owner is the
    // node the commit's order check pairs a neighbour with (`runtime::orderIncomplete`: "an owner
    // node answers for what is under it, and it is the owner that stands in the region around it").
    // Recording an arm's effect in the arm's block alone therefore left a statement written before
    // (or after) the branch and an effect inside it reaching one resource with no edge between
    // them -- the shape the front end published, and the shape an inline splice copies verbatim
    // (docs/design/evaluation/evaluation.cn.md 7, 4), so the first commit that saw the copy refused
    // it (design principles 3.3: effects on one resource run in the order they are written).
    // `orderedAlready` is asked only where the node standing for a region meets its own block: the
    // block may already order the two -- a statement of a `sync` block is chained, and the chain
    // says every statement runs after the one before it -- and a second edge beside that path would
    // say the same thing twice. The effect's own level keeps the edges it always wrote.
    //
    // The walk follows every kind of edge the check itself follows (`runtime::orderIncomplete`:
    // data, sync and order); a data path is the same question the caller asked above, and asking it
    // here as well is what keeps an effect inside a loop body from hanging an edge on the `LOOP`
    // when the loop's carried state already ties it to what was written before.
    const auto orderedAlready = [&](draft_node_ref_t from, draft_node_ref_t to) {
        std::vector<draft_node_ref_t> pending{to};
        std::unordered_set<draft_node_ref_t> seen{to};
        const auto push = [&](std::span<const runtime::gc_node_ref_t> inputs) {
            for (const runtime::gc_node_ref_t input : inputs) {
                if (seen.insert(input).second) {
                    pending.push_back(input);
                }
            }
        };
        while (!pending.empty()) {
            const draft_node_ref_t here = pending.back();
            pending.pop_back();
            if (here == from) {
                return true;
            }
            push(draft.normInputsOf(here));
            push(draft.withInputsOf(here));
            push(draft.syncInputsOf(here));
            push(draft.orderInputsOf(here));
        }
        return false;
    };
    // A call that reaches a handle through what it is given is an access to it even when its type
    // writes no clause, so it takes an order edge though the node is freely arrangeable by its
    // kind.
    std::unordered_set<node_handle_t> handleCalls;
    const auto takesAnOrder = [&](node_handle_t node) {
        return handleCalls.contains(node) || nodeTakesAnOrder(node);
    };
    const auto record = [&](uint32_t blockRegion,
                            draft_node_ref_t stands,
                            const ResourceKeys &named,
                            bool orderedAtItsRegion,
                            bool direct) {
        BlockEffectOrder &block = blocks[blockRegion];
        const auto classMatches = [](sem::ResourceClass left, sem::ResourceClass right) {
            return left == sem::ResourceClass::Unknown || right == sem::ResourceClass::Unknown ||
                   left == right;
        };
        const auto keyClass = [&](const std::string &key) {
            if (key == kAnyResourceKey) {
                return sem::ResourceClass::Unknown;
            }
            const auto found = block.keyClasses.find(key);
            return found == block.keyClasses.end() ? sem::ResourceClass::Unknown : found->second;
        };
        // Each predecessor also says whether the pair wants a sync edge: a read after the write
        // it consumes is ordered by a sync edge, not by an order edge (evaluation 6.9). An order
        // edge would leave the read running when the write faults.
        struct Predecessor {
            draft_node_ref_t node = 0;
            bool sync             = false;
        };
        std::vector<Predecessor> before;
        const auto addBefore = [&](draft_node_ref_t from, bool sync = false) {
            if (from == 0 || from == stands) {
                return;
            }
            for (Predecessor &previous : before) {
                if (previous.node == from) {
                    previous.sync = previous.sync || sync;
                    return;
                }
            }
            before.push_back(Predecessor{.node = from, .sync = sync});
        };
        const bool starWrites = named.anyResource.has_value() && sem::writes(*named.anyResource);
        const bool starReads =
            named.anyResource.has_value() && *named.anyResource != sem::AccessMode::Write;
        // A write whose access is class-any (`any <class>`, including `any unknown`) or an effect
        // the walk could place on no resource names no pinned box: it is ordered after earlier
        // effects and before later reads, but the runtime reading cannot certify it as a write of
        // everything when it stands for a call, branch, loop, binding or owner node, so it is not
        // their sync predecessor. A `*` the type wrote itself (`named.star`) and an operator's own
        // write of everything are certified and stay sync predecessors; `named.unnamed` keeps its
        // older meaning -- an effect placed on no resource at all.
        const bool pinnedEvery =
            named.star && named.anyResource.has_value() && sem::writes(*named.anyResource);
        const bool unpinnedUnnamed =
            (named.unnamed || !named.anyOf.empty() || named.classAnyUnknown) && !pinnedEvery &&
            nodeKindOf(draft.ref(stands)) != runtime::GCNodeKind::Oper;
        if (starReads) {
            // A `*` read reads every resource: it waits (sync) on every write before it that the
            // runtime reading certifies as reaching every resource, and is ordered after an
            // unpinned write; whichever resource the write named (a read depends on every earlier
            // write it reads; resources.cn.md 7, evaluation 6.9). A write a later write covered
            // through the same reference value is one the read does not see, as for a named read
            // (`covered && direct`). An earlier read needs no edge: a read commutes with a read.
            for (const auto &entry : block.writes) {
                for (const WriteAccess &write : entry.second) {
                    if (!sem::accessesConflict(
                            write.modifiers,
                            write.mode,
                            sem::ResourceModifiers{},
                            sem::AccessMode::Read)) {
                        continue;
                    }
                    if (write.covered && direct) {
                        continue;
                    }
                    addBefore(write.node, write.sync);
                }
            }
            for (const auto &entry : block.classWrites) {
                for (const WriteAccess &write : entry.second) {
                    if (!sem::accessesConflict(
                            write.modifiers,
                            write.mode,
                            sem::ResourceModifiers{},
                            sem::AccessMode::Read)) {
                        continue;
                    }
                    if (write.covered && direct) {
                        continue;
                    }
                    addBefore(write.node, write.sync);
                }
            }
        }
        if (named.unnamed || starWrites) {
            // Everything written before it in the block is before it, whatever it touched.
            for (const auto &entry : block.open) {
                for (const OpenAccess &access : entry.second) {
                    addBefore(access.node);
                }
            }
            const auto anyWrites = block.writes.find(kAnyResourceKey);
            if (anyWrites != block.writes.end()) {
                for (const WriteAccess &write : anyWrites->second) {
                    addBefore(write.node);
                }
            }
            // A `*` read before it read every resource this write writes: the write keeps its
            // place after it.
            for (const draft_node_ref_t read : block.anyReads) {
                addBefore(read);
            }
            // A class-any read or write before it stands for a resource this write reaches too.
            for (const auto &entry : block.classOpen) {
                for (const OpenAccess &access : entry.second) {
                    addBefore(access.node);
                }
            }
            for (const auto &entry : block.classWrites) {
                for (const WriteAccess &write : entry.second) {
                    addBefore(write.node);
                }
            }
        } else {
            for (const ResourceKey &key : named.keys) {
                // Every read waits on the writes before it on the resource: every one it conflicts
                // with and that no later write covered (resources.cn.md 7). The read happens only
                // when each write it reads has completed, so its state is the whole of them and
                // no record is missing; each write is a sync predecessor of its own (evaluation
                // 6.9). A write only keeps its place after the writes and the reads before it, by
                // an order edge. The pair rule is asked once (`sem::accessesConflict`): two calls
                // on one `unordered` resource keep no written order, and an access that merely
                // reads and writes its own state does not consume the version another call left.
                const bool readsResource  = key.mode != sem::AccessMode::Write;
                const bool writesResource = key.mode != sem::AccessMode::Read;
                if (writesResource) {
                    // A `*` read before it read every resource this write writes: the write keeps
                    // its place after it.
                    for (const draft_node_ref_t read : block.anyReads) {
                        addBefore(read);
                    }
                }
                const auto writes = block.writes.find(key.key);
                auto found        = block.open.find(key.key);
                if (readsResource) {
                    if (writes != block.writes.end()) {
                        for (const WriteAccess &write : writes->second) {
                            if (!sem::accessesConflict(
                                    write.modifiers,
                                    write.mode,
                                    key.modifiers,
                                    key.mode)) {
                                continue;
                            }
                            // A write the read does not see -- written directly in the block and
                            // covered by a later write through the same reference value, itself
                            // written directly in the block -- is not a predecessor: the writes
                            // that cover it carry its place to the read. A read that only stands
                            // for a region's effect (the owner node of an arm or a loop part in
                            // this block) has no such exception (resources.cn.md 7: the two
                            // writes and the read must be written directly in one region), so it
                            // still waits on the covered write.
                            if (write.covered && direct) {
                                continue;
                            }
                            addBefore(write.node, true);
                        }
                    }
                    // A write of every resource is a write of this one: the read waits on every
                    // such write before it the runtime reading certifies, and is ordered after an
                    // unpinned one.
                    const auto anyWrites = block.writes.find(kAnyResourceKey);
                    if (anyWrites != block.writes.end()) {
                        for (const WriteAccess &write : anyWrites->second) {
                            addBefore(write.node, write.sync);
                        }
                    }
                    // A write of "any one resource of this class" may be this one: the read waits
                    // on it too, and only on writes of its class, when the runtime reading
                    // certifies the wait; an unpinned one is ordered after instead.
                    for (const auto &entry : block.classWrites) {
                        if (!classMatches(key.cls, entry.first)) {
                            continue;
                        }
                        for (const WriteAccess &write : entry.second) {
                            if (!sem::accessesConflict(
                                    write.modifiers,
                                    write.mode,
                                    key.modifiers,
                                    key.mode)) {
                                continue;
                            }
                            if (write.covered && direct) {
                                continue;
                            }
                            addBefore(write.node, write.sync);
                        }
                    }
                }
                if (writesResource) {
                    // A write after a write, and a write after a read: an order edge from every
                    // earlier access it conflicts with that still stands in the open list (the
                    // newest of each unordered group). A read-modify-write or an atomic update
                    // also reads the resource: the sync edge to the writes before it was added
                    // above, and the order edge here is the same pair, not a second one.
                    if (found != block.open.end()) {
                        for (const OpenAccess &previous : found->second) {
                            if (sem::accessesConflict(
                                    previous.modifiers,
                                    previous.mode,
                                    key.modifiers,
                                    key.mode)) {
                                addBefore(previous.node);
                            }
                        }
                    }
                    // A write of every resource is a write of this one: this write keeps its place
                    // after every such write before it.
                    const auto anyWrites = block.writes.find(kAnyResourceKey);
                    if (anyWrites != block.writes.end()) {
                        for (const WriteAccess &write : anyWrites->second) {
                            addBefore(write.node);
                        }
                    }
                    // A write of a class-any read stays after it, and a write of a class-any write
                    // stays after that write; both only for its class.
                    for (const auto &entry : block.classOpen) {
                        if (!classMatches(key.cls, entry.first)) {
                            continue;
                        }
                        for (const OpenAccess &previous : entry.second) {
                            if (sem::accessesConflict(
                                    previous.modifiers,
                                    previous.mode,
                                    key.modifiers,
                                    key.mode)) {
                                addBefore(previous.node);
                            }
                        }
                    }
                    for (const auto &entry : block.classWrites) {
                        if (!classMatches(key.cls, entry.first)) {
                            continue;
                        }
                        for (const WriteAccess &write : entry.second) {
                            if (sem::accessesConflict(
                                    write.modifiers,
                                    write.mode,
                                    key.modifiers,
                                    key.mode)) {
                                addBefore(write.node);
                            }
                        }
                    }
                    WriteAccess made{
                        .node      = stands,
                        .mode      = key.mode,
                        .modifiers = key.modifiers,
                        .root      = key.root,
                        .direct    = direct};
                    block.keyClasses.try_emplace(key.key, key.cls);
                    auto &kept = block.writes[key.key];
                    for (WriteAccess &write : kept) {
                        if (overwrites(write, made)) {
                            write.covered = true;
                        }
                    }
                    kept.push_back(made);
                }
                // The accesses that stay unordered stand for the resource now, together with this
                // one: an edge to the newest alone would let the older ones run after something
                // that must follow all of them. A write follows the reads it conflicts with, so
                // those leave the open list; a read keeps its place there for the writes after it
                // and waits on the writes before it above.
                if (found == block.open.end()) {
                    // The first effect on this resource in the block: it has nothing to be ordered
                    // after, and it is the access that stands for the resource until something
                    // that must follow it is written. Leaving it out would let the next effect on
                    // the resource find no predecessor and take no edge to it.
                    block.keyClasses.try_emplace(key.key, key.cls);
                    block.open.emplace(
                        key.key,
                        std::vector<OpenAccess>{OpenAccess{
                            .node      = stands,
                            .mode      = key.mode,
                            .modifiers = key.modifiers}});
                } else {
                    std::vector<OpenAccess> keep;
                    for (const OpenAccess &previous : found->second) {
                        if (!sem::accessesConflict(
                                previous.modifiers,
                                previous.mode,
                                key.modifiers,
                                key.mode)) {
                            keep.push_back(previous);
                        }
                    }
                    keep.push_back(
                        OpenAccess{.node = stands, .mode = key.mode, .modifiers = key.modifiers});
                    found->second = std::move(keep);
                }
            }
            // A class-any access is a read, a write or both of every resource of its class: it
            // waits on the writes the class has before it, and keeps its place after the reads and
            // writes of the class before it. It does not meet another class, and only `*` / an
            // unknown class reaches every resource.
            for (const sem::AnyUse &use : named.anyOf) {
                const bool readsResource  = use.mode != sem::AccessMode::Write;
                const bool writesResource = use.mode != sem::AccessMode::Read;
                if (readsResource) {
                    for (const auto &entry : block.writes) {
                        if (!classMatches(use.cls, keyClass(entry.first))) {
                            continue;
                        }
                        for (const WriteAccess &write : entry.second) {
                            if (!sem::accessesConflict(
                                    write.modifiers,
                                    write.mode,
                                    sem::ResourceModifiers{},
                                    use.mode)) {
                                continue;
                            }
                            if (write.covered && direct) {
                                continue;
                            }
                            addBefore(write.node, write.sync);
                        }
                    }
                    for (const auto &entry : block.classWrites) {
                        if (!classMatches(use.cls, entry.first)) {
                            continue;
                        }
                        for (const WriteAccess &write : entry.second) {
                            if (!sem::accessesConflict(
                                    write.modifiers,
                                    write.mode,
                                    sem::ResourceModifiers{},
                                    use.mode)) {
                                continue;
                            }
                            addBefore(write.node, write.sync);
                        }
                    }
                }
                if (writesResource) {
                    for (const auto &entry : block.open) {
                        if (!classMatches(use.cls, keyClass(entry.first))) {
                            continue;
                        }
                        for (const OpenAccess &previous : entry.second) {
                            if (sem::accessesConflict(
                                    previous.modifiers,
                                    previous.mode,
                                    sem::ResourceModifiers{},
                                    use.mode)) {
                                addBefore(previous.node);
                            }
                        }
                    }
                    for (const auto &entry : block.classOpen) {
                        if (!classMatches(use.cls, entry.first)) {
                            continue;
                        }
                        for (const OpenAccess &previous : entry.second) {
                            if (sem::accessesConflict(
                                    previous.modifiers,
                                    previous.mode,
                                    sem::ResourceModifiers{},
                                    use.mode)) {
                                addBefore(previous.node);
                            }
                        }
                    }
                    for (const auto &entry : block.classWrites) {
                        if (!classMatches(use.cls, entry.first)) {
                            continue;
                        }
                        for (const WriteAccess &write : entry.second) {
                            if (sem::accessesConflict(
                                    write.modifiers,
                                    write.mode,
                                    sem::ResourceModifiers{},
                                    use.mode)) {
                                addBefore(write.node);
                            }
                        }
                    }
                    // A `*` write is cleared from the open list when it is made, so it is not
                    // in the class list: a write of every resource still precedes this class-any
                    // write, as it precedes a named one.
                    const auto anyWrites = block.writes.find(kAnyResourceKey);
                    if (anyWrites != block.writes.end()) {
                        for (const WriteAccess &write : anyWrites->second) {
                            addBefore(write.node);
                        }
                    }
                    for (const draft_node_ref_t read : block.anyReads) {
                        addBefore(read);
                    }
                }
                if (writesResource) {
                    block.classWrites[use.cls].push_back(
                        WriteAccess{
                            .node      = stands,
                            .mode      = use.mode,
                            .modifiers = {},
                            .root      = std::nullopt,
                            .direct    = direct,
                            .sync      = !unpinnedUnnamed});
                }
                if (readsResource) {
                    block.classOpen[use.cls].push_back(
                        OpenAccess{.node = stands, .mode = use.mode, .modifiers = {}});
                }
            }
        }
        const node_handle_t target = draft.ref(stands);
        for (const Predecessor &predecessor : before) {
            const draft_node_ref_t from = predecessor.node;
            const node_handle_t source = draft.ref(from);
            // The block's last effect runs after everything else the block wrote, whatever order
            // the two nodes were recorded in: the direction here is the block boundary's, and the
            // node ids are not a second answer to it. Only the node that ends the block is asked,
            // so an arm's last statement is not reordered against the block around it and an
            // expansion's earlier statement is not a second tail.
            const auto tailOfBlock = blockTail.find(blockRegion);
            if (tailOfBlock != blockTail.end() && tailOfBlock->second == from) {
                // A data path between the two says the order already, and one in either
                // direction means an edge added here would be a cycle.
                if (hasDirectDataDependency(target, source) || dataPathReaches(target, source) ||
                    dataPathReaches(source, target)) {
                    continue;
                }
                // One edge per pair: an edge between them in either direction is the order this
                // would write, and two of them would make both ends look first.
                const auto targetPreds = draft.orderInputsOf(nodeIdOf(target));
                const auto sourcePreds = draft.orderInputsOf(nodeIdOf(source));
                if (std::ranges::find(targetPreds, nodeIdOf(source)) != targetPreds.end() ||
                    std::ranges::find(sourcePreds, nodeIdOf(target)) != sourcePreds.end()) {
                    continue;
                }
                if (takesAnOrder(target) && takesAnOrder(source) &&
                    linkCheek(target, source)) {
                    linkNodes(LinkType::Order, target, source);
                }
                continue;
            }
            if (!takesAnOrder(source) || !linkCheek(source, target)) {
                continue;
            }
            // An edge the data path already carries says nothing, and one against it would be
            // a cycle (design principles 2.1: the read and the write of `x = x + 1` are
            // ordered by the value, not by a second edge).
            if (hasDirectDataDependency(source, target) || dataPathReaches(source, target) ||
                dataPathReaches(target, source)) {
                continue;
            }
            if (predecessor.sync) {
                // A read waits on each write it reads, each by its own sync edge (resources.cn.md
                // 7, evaluation 6.9): the chain's edge to the previous statement stays beside them
                // -- the statement order is not a second reading of the waits, and the read runs
                // only when every write before it completed.
                linkNodes(LinkType::Sync, source, target);
                continue;
            }
            // A path from that node to this one already exists: the graph says the order
            // twice over, and the commit's check asks for a path, not for an edge.
            if (orderedAtItsRegion && orderedAlready(from, stands)) {
                continue;
            }
            linkNodes(LinkType::Order, source, target);
        }
        if (named.unnamed || starWrites) {
            // What it was ordered after is ordered after this one now: keeping both would say
            // the same thing twice, and this node stands for every resource. It is a write in every
            // resource's list; a later read of any resource finds it, and a later write of every
            // resource is ordered after it, as every earlier one is.
            block.open.clear();
            block.classOpen.clear();
            block.keyClasses[kAnyResourceKey] = sem::ResourceClass::Unknown;
            block.writes[kAnyResourceKey].push_back(
                WriteAccess{
                    .node = stands,
                    .mode = named.unnamed ? sem::AccessMode::ReadModifyWrite : *named.anyResource,
                    .modifiers = {},
                    .root      = std::nullopt,
                    .direct    = direct,
                    .sync      = !unpinnedUnnamed});
        } else if (starReads) {
            // `*` reads every resource: a write written after it keeps its place after it.
            block.anyReads.push_back(stands);
        }
        // Otherwise the group of accesses on each resource already carries this one (the loop
        // above put it where the ones that stay unordered are kept).
    };
    for (draft_node_ref_t id = 0; id < draft.nodeSlotCount(); ++id) {
        if (!draft.alive(id)) {
            continue;
        }
        const node_handle_t node = draft.ref(id);
        // An effect carries the ordering ("两端都是效应节点或可能出故障的节点", 4.6), and so does a
        // node that declares an access to a resource: a pure query of a draft writes nothing, so
        // `isEffectNode` answered no and the read was free to run after the `commit` that ends the
        // draft. an edge sits on effects, on nodes that may fault, or on nodes that
        // access a resource a write reaches; `nodeTakesAnOrder` is the one answer to the last two.
        // A call whose callee's type names a handle among the resources it reaches is the same:
        // the call is an access to that handle, with the read or write the callee declares. What
        // it does through a handle is in that declared footprint, so a handle argument by itself
        // does not make the call an unnamed access to every resource.
        const bool callReachesAHandle = [&] {
            if (nodeKindOf(node) != runtime::GCNodeKind::Func) {
                return false;
            }
            NodeOrdering callOrdering;
            const auto reach = nodeReachOf(graph, id, &callOrdering);
            if (!reach.has_value()) {
                return false;
            }
            return std::ranges::any_of(
                       callOrdering.keys,
                       [](const std::string &key) { return key.starts_with("H"); }) ||
                   std::any_of(
                       reach->anyOf.begin(),
                       reach->anyOf.end(),
                       [](const sem::AnyUse &use) {
                           return use.cls == sem::ResourceClass::Handle;
                       });
        }();
        const bool declaresAccesses =
            callReachesAHandle ||
            (nodeKindOf(node) == runtime::GCNodeKind::Oper &&
             operIdOf(node) != camel::core::kNoOper &&
             camel::core::OperatorTable::instance().declaresAccesses(operIdOf(node)));
        if (callReachesAHandle) {
            handleCalls.insert(node);
        }
        if ((!isEffectNode(graph, node) && !declaresAccesses) || !takesAnOrder(node)) {
            continue;
        }
        NodeOrdering ordering;
        const auto reach = nodeReachOf(graph, id, &ordering);
        ResourceKeys named;
        if (reach.has_value()) {
            named = resourceKeysOf(*reach, ordering.paramModifiers);
            for (size_t at = 0; at < ordering.keys.size(); ++at) {
                std::string &key = ordering.keys[at];
                const auto mode  = at < ordering.modes.size() ? ordering.modes[at]
                                                              : sem::AccessMode::ReadModifyWrite;
                const auto cls   = at < ordering.classes.size() ? ordering.classes[at]
                                                                : sem::ResourceClass::Handle;
                if (key.empty()) {
                    // A handle access the walk cannot pin to one box reaches any resource of its
                    // class, not every resource (effect-facts.cn.md 1: "any one of this class").
                    addAnyUse(named, cls, mode);
                    continue;
                }
                // A handle names a box, not a declaration: the record is empty and `sem::commute`
                // orders the pair. The access itself is still a read or a write (design
                // principles 3.3), so the key carries the mode the walk recorded: a read has to
                // follow the write before it by a sync edge, and a write has to follow the read
                // before it by an order edge (reference: evaluation 6.9). The law the access was
                // written with and the reference value it went through travel beside the key:
                // only a write of one reference value covers an earlier write of it.
                named.keys.push_back(
                    ResourceKey{
                        .key       = std::move(key),
                        .mode      = mode,
                        .modifiers = at < ordering.modifiers.size() ? ordering.modifiers[at]
                                                                    : sem::ResourceModifiers{},
                        .root      = at < ordering.roots.size() ? ordering.roots[at] : std::nullopt,
                        .cls       = cls});
            }
            // One key per resource and reference value, however many of a node's accesses name
            // it: a declaration's record stays the one that answers for the order; two accesses
            // of one node on the same key and the same value with different modes take the wider
            // mode and the union of the laws, the same rule the effect checker uses when it
            // merges two uses of one resource. Two same-typed references are two values (the key
            // is one because they may be one box) and stay two entries: only an access through
            // one value covers an earlier write through it.
            std::stable_sort(
                named.keys.begin(),
                named.keys.end(),
                [](const ResourceKey &left, const ResourceKey &right) {
                    if (left.key != right.key) {
                        return left.key < right.key;
                    }
                    return left.root < right.root;
                });
            std::vector<ResourceKey> merged;
            merged.reserve(named.keys.size());
            for (ResourceKey &key : named.keys) {
                if (!merged.empty() && merged.back().key == key.key &&
                    merged.back().root == key.root) {
                    merged.back().mode = sem::uniteAccess(merged.back().mode, key.mode);
                    merged.back().modifiers =
                        sem::uniteModifiers(merged.back().modifiers, key.modifiers);
                    if (merged.back().cls != key.cls) {
                        merged.back().cls = sem::ResourceClass::Unknown;
                    }
                    continue;
                }
                merged.push_back(std::move(key));
            }
            named.keys = std::move(merged);
        } else {
            named.unnamed = true;
        }
        if (!named.unnamed && !named.anyResource.has_value() && named.anyOf.empty() &&
            named.keys.empty()) {
            // An effect the walk places on no resource orders with nothing.
            continue;
        }
        // The effect is written in one block, and it stands in every block around that one too:
        // here, and then on the node owning each region it lies in, in the block that region sits
        // in (the same two depths `runtime::orderIncomplete` pairs).
        uint32_t block = runtime::controlRegionOf(draft, id);
        // Only an operator node's own access is written directly in its block: a call, a branch, a
        // loop, a binding or any other owner node stands for what it reaches elsewhere, and cannot
        // cover or be covered (resources.cn.md 7).
        const bool direct = nodeKindOf(node) == runtime::GCNodeKind::Oper;
        record(block, id, named, false, direct);
        for (size_t steps = 0; block != 0 && steps <= draft.regionCount(); ++steps) {
            const auto &region = draft.region(block);
            if (region.owner == 0) {
                break; // a region that only annotates: `controlRegionOf` already looked through it
            }
            const uint32_t outer = runtime::controlRegionOf(draft, region.owner);
            if (outer == block) {
                break;
            }
            record(outer, region.owner, named, true, false);
            block = outer;
        }
    }
}

std::vector<camel::source::origin_id_t> Builder::unpromisedEffectOrigins(
    const compile_graph_ptr_t &graph, const camel::core::sem::ResourceSignature &promised,
    const runtime::ResourceOwner &owner) const {
    // The first use the clause does not name is what the writer has to look at: the declaration
    // says what a caller may assume, and this is where the body stopped matching it. A use the
    // clause does name is not that place, so it is skipped rather than reported.
    std::vector<camel::source::origin_id_t> origins;
    for (draft_node_ref_t id = 0; id < graph->view().nodeSlotCount(); ++id) {
        if (!graph->view().alive(id)) {
            continue;
        }
        const node_handle_t node = graph->view().ref(id);
        if (!isEffectNode(graph.get(), node)) {
            continue;
        }
        // The origin search reads the node's own reach, the same source-separated reading the
        // declaration comparison uses: an open callback's placeholder classes and external flag
        // belong to the caller, and a direct access of the body is still found.
        const auto reach = nodeReachOf(
            graph.get(),
            id,
            nullptr,
            std::nullopt,
            /*withoutOpenCallback=*/true,
            &owner);
        if (!reach.has_value()) {
            continue;
        }
        if (sem::covers(promised, *reach)) {
            continue; // promised, or not placeable: not what the clause left out
        }
        origins.push_back(nodeDraftOf(node)->nodeOrigin(nodeIdOf(node)));
    }
    return origins;
}

void Builder::checkPendingAnnotationResources() {
    for (const PendingAnnotationResource &pending : pendingAnnotationResources_) {
        if (pending.value == nullptr || pending.declared == nullptr ||
            !nodeIsCurrent(pending.value)) {
            continue;
        }
        Type *have = valueTypeOf(nodeTypeOf(pending.value));
        if (have == nullptr || pending.declared->assignableFrom(have)) {
            continue;
        }
        if (pending.function) {
            diags_->of(SemanticDiag::DynamicCastForbidden)
                .atOrigin(pending.origin)
                .commit(have->toString(), pending.declared->toString());
        } else {
            diags_->of(SemanticDiag::DeclaredTypeMismatch)
                .atOrigin(pending.origin)
                .commit(have->toString(), pending.declared->toString());
        }
    }
    pendingAnnotationResources_.clear();
}

void Builder::checkFunctionArgumentPromises() {
    using sem::ResourceSignature;
    if (currentUnit() == nullptr) {
        return;
    }
    // `uses only [...]` and `pure` hold a function value handed to a call to the promise, at the
    // argument that supplies it: the declaration's open parameter is narrowed by the actual
    // argument's resources, so a write the promise leaves out is refused where the call is made.
    // A value with no clause is the resource generic, filled with "global" where nothing better
    // is known, and is refused the same way.
    for (const compile_graph_ptr_t &graph : currentUnit()->builtBodies) {
        if (graph == nullptr || isDeclarationCheckGraph(graph)) {
            continue;
        }
        const auto &draft = graph->transaction().graph();
        for (draft_node_ref_t id = 0; id < draft.nodeSlotCount(); ++id) {
            if (!draft.alive(id)) {
                continue;
            }
            const node_handle_t node = draft.ref(id);
            if (nodeKindOf(node) != runtime::GCNodeKind::Func) {
                continue;
            }
            const compile_graph_ptr_t callee = graph->funcTarget(node);
            if (callee == nullptr || callee->funcType() == nullptr) {
                continue;
            }
            const FunctionType *calleeType = callee->funcType();
            const auto &constraint         = calleeType->resources();
            // A `pure` signature is the empty one, and an inferred empty set has the same shape:
            // only a body that wrote no clause is in `inferredSignatures_`, so only a declared
            // `pure` (whose empty signature is its promise) joins `uses only` in constraining the
            // actual arguments.
            const bool declaredPromise =
                constraint.onlySet ||
                (constraint.pure() && !effects().inferredSignatures().contains(callee.get()));
            if (!declaredPromise) {
                continue;
            }
            bool reported           = false;
            const auto checkOperand = [&](draft_node_ref_t operand) {
                if (reported || operand == 0) {
                    return;
                }
                Type *type = nodeTypeOf(draft.ref(operand));
                if (type == nullptr || type->code() != TypeCode::Function) {
                    return;
                }
                const auto *source = tt::as_ptr<FunctionType>(type);
                if (source == nullptr) {
                    return;
                }
                const auto &actual = source->resources();
                if (actual.mode == ResourceSignature::Mode::Concrete &&
                    sem::covers(constraint, actual)) {
                    return;
                }
                std::string resource;
                bool write             = false;
                const bool purePromise = constraint.pure();
                if (actual.mode != ResourceSignature::Mode::Concrete) {
                    // Nothing is known about this function value's resources: the conservative
                    // reading is the global resource, not a pass.
                    resource = "global";
                    write    = true;
                }
                for (const auto &use : actual.ambient) {
                    if (write || use.modifiers.observed) {
                        break;
                    }
                    if (purePromise && !sem::writes(use.mode)) {
                        continue;
                    }
                    if (!sem::onlyAllowsAccess(
                            constraint,
                            sem::writes(use.mode),
                            sem::ResourceClass::Ambient,
                            use.name)) {
                        resource = sem::resourceDisplayName(use.name);
                        write    = sem::writes(use.mode);
                        break;
                    }
                }
                if (resource.empty()) {
                    for (const auto &use : actual.params) {
                        if (purePromise && !sem::writes(use.mode)) {
                            continue;
                        }
                        if (use.cls == sem::ResourceClass::Handle && !sem::onlyAllowsAccess(
                                                                         constraint,
                                                                         sem::writes(use.mode),
                                                                         sem::ResourceClass::Handle,
                                                                         use.name)) {
                            resource = use.name;
                            write    = sem::writes(use.mode);
                            break;
                        }
                    }
                }
                if (resource.empty()) {
                    for (const sem::AnyUse &use : actual.anyOf) {
                        if (!sem::onlyAllowsAccess(
                                constraint,
                                sem::writes(use.mode),
                                use.cls,
                                {})) {
                            resource = std::format("any {}", sem::resourceClassName(use.cls));
                            break;
                        }
                    }
                }
                if (resource.empty() && actual.anyResource.has_value() &&
                    !sem::onlyAllowsAccess(
                        constraint,
                        sem::writes(*actual.anyResource),
                        sem::ResourceClass::Unknown,
                        {})) {
                    // `*` is every resource: the value reaches every resource, which a `uses only`
                    // list that does not leave every resource in refuses -- a `uses var *` value
                    // (a function that calls `process::exit`, say) can not be handed to a
                    // parameter that only allows `fs`.
                    resource = "*";
                    write    = sem::writes(*actual.anyResource);
                }
                if (purePromise && resource.empty()) {
                    // A `pure` refusal is always a write; when no named resource explains it, the
                    // write is the unknown external one.
                    resource = "global";
                    write    = true;
                }
                reported = true;
                std::vector<std::string_view> names;
                names.reserve(calleeType->argNamesCount());
                for (size_t i = 0; i < calleeType->argNamesCount(); ++i) {
                    names.push_back(calleeType->argNameAt(i));
                }
                sem::SignatureText text;
                text.argNames = names;
                diags_->of(SemanticDiag::UsesOnlyViolated)
                    .atOrigin(draft.nodeOrigin(id))
                    .commit(
                        write ? "a write to" : "a read of",
                        resource.empty() ? std::string("a resource") : resource,
                        sem::toString(constraint, text));
            };
            const auto with = draft.withInputsOf(id);
            const auto norm = draft.normInputsOf(id);
            for (size_t i = 0; i < calleeType->withTypesCount() && i < with.size(); ++i) {
                checkOperand(with[i]);
            }
            for (size_t i = 0; i < calleeType->normTypesCount() && i < norm.size(); ++i) {
                checkOperand(norm[i]);
            }
        }
    }
}

// A graph whose construction node is a lambda -- its body's name is empty -- is written in
// place: its signature is the one the position it stands in expects (design principles 7.9),
// which it shares with the value constructed there and with any other graph built from the same
// node, so an inferred set can not be written onto it as one function's signature. The
// construction map is the one source, and it keeps every graph built from the node, including
// a lambda that an instance or a second build made again from the same node.
bool Builder::bodyWrittenInPlace(const DraftGraphBuilder *graph) const {
    const auto found = graph == nullptr ? graphGctOf_.end()
                                        : graphGctOf_.find(const_cast<DraftGraphBuilder *>(graph));
    return found != graphGctOf_.end() && found->second != nullptr && found->second->name().empty();
}

void Builder::checkInferredResources() {
    using sem::ResourceSignature;
    checkFunctionArgumentPromises();
    // A lambda written in place has no clause of its own to write: its signature is the one the
    // position it stands in expects (design principles 7.9), so the capability it reads is the
    // enclosing body's, and that body is the one this check asks -- a lambda's reach joins it
    // through the argument it is handed as. `bodyWrittenInPlace` reads the construction map, the
    // one source, which keeps every graph built from the node, including a lambda that an instance
    // or a second build made again from the same node.
    const auto checkGraph = [&](const compile_graph_ptr_t &graph,
                                bool fromDeclarationCheck,
                                const GenericTemplate *tmpl) {
        if (graph == nullptr) {
            return;
        }
        FunctionType *type = graph->funcType();
        if (type == nullptr) {
            return;
        }
        if (summaryClosedGraphs_.contains(graph.get())) {
            // This value's promise is the checker's effect summary of its body: the one walk of the
            // calls the value's type is read with. The measurement is a second, coarser reading
            // that is open wherever a callee's body is still open or a callback value carries
            // captures, so a promise it cannot see to the end of is not one it can judge. The
            // summary is published only for a body the checker's walk read to the end, so the
            // promise has one reader and the check has nothing to add about its classes.
            return;
        }
        // The measurement states an ambient resource in the spelling of this module's clause: an
        // operator record's `tiles:driver` is read as the `tiles::driver` a clause writes, and a
        // resource of the module declaring itself bare. A promise is written in that spelling, but
        // an instance also carries the names it adopted from an argument's inferred signature,
        // which read the module with one colon. Both sides are read into the clause's spelling
        // before the promise is compared, so the two spellings of one resource are one name.
        const runtime::ResourceOwner owner     = resolvingResourceOwner();
        const runtime::GraphFootprint measured = runtime::footprintOf(owner, graph->view());
        ResourceSignature promised             = type->resources();
        {
            std::vector<ResourceSignature::AmbientUse> resolved;
            for (const auto &use : promised.ambient) {
                const std::string name = resolvedAmbientName(use.name);
                const auto known =
                    std::find_if(resolved.begin(), resolved.end(), [&](const auto &other) {
                        return other.name == name;
                    });
                if (known != resolved.end()) {
                    known->mode      = sem::uniteAccess(known->mode, use.mode);
                    known->modifiers = sem::uniteModifiers(known->modifiers, use.modifiers);
                    continue;
                }
                resolved.push_back(
                    ResourceSignature::AmbientUse{
                        .name      = name,
                        .mode      = use.mode,
                        .modifiers = use.modifiers});
            }
            std::sort(resolved.begin(), resolved.end(), [](const auto &a, const auto &b) {
                return a.name < b.name;
            });
            promised.ambient = std::move(resolved);
        }
        // The spelling is checked whatever the clause says, and before the clause's mode is
        // read: a declaration that writes no clause promises nothing about resources, but it
        // does promise its body reads no spelling -- that is the guarantee design principles
        // 10.4 makes. A body that reaches the spelling is refused here whether or not it also
        // overruns its resource promise.
        //
        // What is read is the clause, and only the clause: the published signature of a body
        // that wrote none deliberately carries no `spelling` (see
        // effect_analysis.cpp#publishInferredResources), so this asks the declaration the writer
        // made and not the body's own reach.
        //
        // A concrete instance of a generic template is asked for its own reading: the callbacks
        // its instantiation bound -- a type or `with` argument, the host's resolved value -- are
        // the caller's values, and the spelling their types state is the caller's reach, not the
        // instance body's promise. The declaration check of a template and every other graph are
        // asked for the whole measurement: a callback the declaration itself wrote is the
        // declaration's own, and what it states the body declares.
        const bool writtenHere = bodyWrittenInPlace(graph.get());
        const bool spellingHere =
            (tmpl != nullptr && !fromDeclarationCheck) ? measured.ownSpelling : measured.spelling;
        if (spellingHere && !writtenHere && !promised.spelling) {
            reportSpellingNotDeclared(graph);
            return;
        }
        if (promised.mode != ResourceSignature::Mode::Concrete) {
            return; // the declaration wrote no clause: it promised nothing to break
        }
        // A call through an open function parameter reaches whatever its instantiation writes,
        // and the declaration does not count that: the caller counts the actual argument. The
        // footprint keeps those placeholder classes and external flag apart from the body's own
        // accesses (`GraphFootprint::ownAnyOf`, `ownExternal`); for the declaration's own check
        // `bodyOwnSignature` drops the callback's part, so a `pure` or `uses only [...]`
        // declaration with a callback parameter is not refused for the callback's own resources,
        // while a direct use the clause leaves out is still measured and still refused.
        //
        // An instance of a template whose declaration has an open function parameter is not the
        // declaration: the callback is bound to the concrete argument and the body is measured
        // with it, so the instance's type has no open slot left to tell the callback's resources
        // apart. They belong to the argument and are checked at the call; this instance reads the
        // body's own part, like a declaration with an open slot.
        //
        // The host's instance of a resource-generic template is not the declaration: the host
        // resolves its callback to the widest signature it can pass, and the body is measured
        // with that concrete callback. Those classes are not the declaration's own, and the
        // declaration-check graph reports the direct uses; this instance keeps the measure
        // without them rather than counting the host's callback as a direct write.
        ResourceSignature accessed = runtime::bodySignature(owner, graph->view());
        const bool templateOpenCallback =
            tmpl != nullptr && tmpl->funcType != nullptr &&
            camel::core::type::hasOpenResourceParameter(tmpl->funcType);
        const bool hasOpenCallback =
            camel::core::type::hasOpenResourceParameter(type) || templateOpenCallback;
        if (hasOpenCallback) {
            accessed = runtime::bodyOwnSignature(owner, graph->view());
        } else if (hostGlobalInstanceGraphs_.contains(graph.get())) {
            accessed.anyOf.clear();
            accessed.external = false;
        }
        if (sem::covers(promised, accessed)) {
            return;
        }
        // The report is about the place the body stopped matching, which is measured from the
        // body itself; an open callback's unknown classes are not a place, so the origin search
        // uses the same reading as the comparison.
        const std::vector<camel::source::origin_id_t> origins =
            unpromisedEffectOrigins(graph, promised, owner);
        if (tmpl == nullptr) {
            reportResourceViolation(
                graph,
                promised,
                accessed,
                origins.empty() ? 0 : origins.front(),
                type);
            return;
        }
        auto &reported = program_->resourceViolationOrigins_[tmpl];
        if (fromDeclarationCheck) {
            // The declaration check reports one origin for the declaration; every direct origin
            // it found is remembered so a concrete instance does not repeat the same one.
            if (origins.empty()) {
                return;
            }
            const bool alreadyReported = reported.contains(origins.front());
            for (const camel::source::origin_id_t origin : origins) {
                reported.insert(origin);
            }
            if (!alreadyReported) {
                reportResourceViolation(graph, promised, accessed, origins.front(), type);
            }
            return;
        }
        for (const camel::source::origin_id_t origin : origins) {
            if (reported.contains(origin)) {
                continue;
            }
            reportResourceViolation(graph, promised, accessed, origin, type);
            reported.insert(origin);
            return;
        }
    };
    // The declaration check graphs first: their direct accesses set the origins a concrete
    // instance of the same template does not repeat, and a callback-caused origin a concrete
    // instance reaches all the same is reported there.
    for (const compile_graph_ptr_t &graph : declarationCheckGraphs_) {
        const auto root = declarationCheckRootGraphTemplates_.find(graph.get());
        if (root == declarationCheckRootGraphTemplates_.end()) {
            continue;
        }
        checkGraph(graph, true, root->second);
    }
    for (const compile_graph_ptr_t &graph : currentUnit()->builtBodies) {
        if (isDeclarationCheckGraph(graph)) {
            continue;
        }
        const auto instance = program_->genericInstanceTemplates_.find(graph.get());
        checkGraph(
            graph,
            false,
            instance == program_->genericInstanceTemplates_.end() ? nullptr : instance->second);
    }
    // A place where one type variable was asked for two function types that write different
    // resources (recordResourceConflict). Every body has settled by now, so the question has one
    // answer, whichever order the two bodies were built in -- and it is not the place that decides:
    // the two sets are what the two bodies were measured to reach, and a position that asks for one
    // type does not take one of them for the other's.
    const auto ownerOf = [&](const camel::core::type::Type *type) -> DraftGraphBuilder * {
        const auto found = declaredFuncTypes_.find(type);
        return found == declaredFuncTypes_.end() ? nullptr : found->second;
    };
    const auto isHere = [&](DraftGraphBuilder *graph) {
        return graph != nullptr &&
               std::any_of(
                   currentUnit()->builtBodies.begin(),
                   currentUnit()->builtBodies.end(),
                   [&](const compile_graph_ptr_t &body) { return body.get() == graph; });
    };
    for (size_t index = 0; index < effects().resourceConflicts().size(); ++index) {
        if (reportedResourceConflicts_.contains(index)) {
            continue;
        }
        const ResourceConflict &conflict = effects().resourceConflicts()[index];
        DraftGraphBuilder *leftOwner     = ownerOf(conflict.left);
        DraftGraphBuilder *rightOwner    = ownerOf(conflict.right);
        if (!isHere(leftOwner) && !isHere(rightOwner)) {
            continue; // reported with the module of the declaration it is about
        }
        reportedResourceConflicts_.insert(index);
        const auto *leftSignature  = signatureOf(conflict.left);
        const auto *rightSignature = signatureOf(conflict.right);
        if (leftSignature == nullptr || rightSignature == nullptr) {
            continue;
        }
        // A set that could not be written as a clause (`anyOf`), and a declaration whose body was
        // never built, are not this build's to judge: a call through them is read conservatively.
        if (leftSignature->mode != ResourceSignature::Mode::Concrete ||
            rightSignature->mode != ResourceSignature::Mode::Concrete) {
            continue;
        }
        if (*leftSignature == *rightSignature) {
            continue; // the two agree: the variable is one type after all
        }
        reportResourceConflict(conflict, leftOwner, rightOwner);
    }
    checkPendingAnnotationResources();
}

} // namespace camel::compile::gir
