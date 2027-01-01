// Copyright (c) the OpenCML Organization
// SPDX-License-Identifier: MIT

#pragma once

#include <atomic>
#include <cstddef>
#include <cstdint>
#include <limits>
#include <memory>
#include <mutex>
#include <string>
#include <vector>

namespace camel::core::type {
class TupleType;
} // namespace camel::core::type

namespace camel::core::context {
class FrameActivities;
} // namespace camel::core::context

namespace camel::runtime {
class GCGraph;
} // namespace camel::runtime

class Tuple;

namespace camel::runtime {

/// A publication of a version's execution plan: the fact store's share of the plan and the
/// environment-table generation the plan was read under, held together in one immutable record.
/// `owner` keeps the share -- and through it the plan -- alive; `epoch` is the generation the plan
/// answered for. The record is made under `FrameLayout::execPlanFillMutex` and published by the
/// release store to `FrameLayout::execPlan`, so a reader that loads the record sees a plan and a
/// generation that belong together. `const void` is the header layering (`FrameLayout` cannot name
/// `ExecPlan`): the only code that fills or casts it back is `execPlanAtVersion`
/// (src/kernel/runtime/exec_plan_store.cpp).
struct FrameExecPlanRecord {
    std::shared_ptr<const void> owner;
    std::uint64_t epoch = 0;
};

/// What a frame needs to know about the graph it runs: the tuple types of its two areas, whether
/// the frame layout is final, the frame's byte size, the static area, and the graph's name.
///
/// This record is a plain heap object, not a value of the collector's heap: it is made with the
/// graph and freed with it (`GCGraph`), and **a collection never moves it**. That is its reason to
/// exist. A frame keeps a pointer to it for its whole life, a life that spans collections, while
/// the graph object itself can be evacuated from one generation to the next; a pointer into the
/// graph would be stale after the first of those moves, a pointer to this record is not. The graph
/// writes the `graph` field, the pool or active-frame store that acquires a frame writes the
/// borrowed activity table, and a fill of the version's execution plan makes and publishes a
/// `FrameExecPlanRecord`; nothing else in it changes.
///
/// `camel/core/context/frame.h` is written against this record instead of against the graph, which
/// is what lets a frame's header not include `camel/runtime/graph.h`. The record is a core value
/// and lives beside that header; its namespace stays `camel::runtime` until a later rename
/// (docs/reference/modules.cn.md 4).
struct FrameLayout {
    /// A record is made in place and freed in place (`graph.cpp`: `new FrameLayout{}`, and `delete`
    /// in `~GCGraph`); no reader copies it, they all hold a pointer to the one record. Copying is
    /// deleted as well, and deliberately: a copy would give two records one version's bytecode
    /// range and JIT entry, and the second one would return the range a second time.
    FrameLayout()                               = default;
    FrameLayout(const FrameLayout &)            = delete;
    FrameLayout &operator=(const FrameLayout &) = delete;
    FrameLayout(FrameLayout &&)                 = delete;
    FrameLayout &operator=(FrameLayout &&)      = delete;
    /// The graph this record describes, as the graph names itself when it is made.
    GCGraph *graph = nullptr;
    /// The loop-activity table of the context whose frame pool acquired a frame of this graph: a
    /// borrowed pointer to the context-owned table, null until a frame is acquired for a context.
    /// The pool or active-frame store that owns the frame fills it from the context of the pass it
    /// runs; a graph belongs to one context, so every pool of that context writes the same table.
    /// It is atomic because workers of a parallel pass acquire frames of one graph at once. The
    /// table outlives every frame that reads it; a context tears its frames down before its table.
    mutable std::atomic<camel::core::context::FrameActivities *> activityTable{nullptr};
    /// The tuple of the dynamic area (the frame's data layout), null until it is final.
    const camel::core::type::TupleType *runtimeDataType = nullptr;
    /// The tuple of the static area (the closure the frame was entered with), when it has one.
    const camel::core::type::TupleType *staticDataType = nullptr;
    /// The graph's own static area, the one a call uses when it brings none of its own.
    ::Tuple *staticArea = nullptr;
    /// Bytes from the frame's start to the frame after it (`GCGraph::frameSize()`).
    size_t frameSize = 0;
    /// The plan-shaped ownership tail of the frame: how many non-collecting state loops of the
    /// graph can hold a state base at once, and whether a delivering loop or a join borrows a
    /// capture in the frame's slots. Both stay zero/false for a graph whose plan needs neither, so
    /// ordinary frames keep the base size (`ActiveFrameStore::frameBytesOf`).
    uint32_t loopOwnedSlots = 0;
    bool loopBorrowedFlags  = false;
    /// Whether the graph hands an array in at a port (`hasArrayHandoff`, call_handoff.h): a fact of
    /// the graph alone, settled when the graph is made so a direct call reads one flag instead of
    /// asking the signature, the captures and the closure nodes every time. Declared in the padding
    /// after `loopBorrowedFlags`, so the record's size and the offsets of the fields after it stay
    /// as they were.
    bool arrayHandoff = false;
    /// Whether any slot of the frame's runtime or static type is one the plan counts. When neither
    /// type has one, the graph can never hand a count to a frame: acquiring a frame needs no
    /// ownership account and releasing it has nothing to give back. A fact of the types, settled
    /// with the graph, so a frame can ask it when it is first made, before any plan is built.
    bool hasCountedSlots = true;
    /// The graph's name, copied here when the graph was made: log lines and fault messages read it
    /// from this record, so they do not need the graph's definition.
    std::string name;
    /// True once the frame layout is final (`GCGraph::hasFrameLayout()`).
    bool finalized = false;
    /// The lock under which the engine state below is made. It is the version's own: a first ask
    /// for one version's state serializes only with another first ask on the same version, never
    /// with a version another context is filling (`version_state.cpp#fastVmStateOf`), and once the
    /// state is there readers find it in `engineState` without taking this lock. Declared above
    /// both owner pairs, so it outlives the state whose making it guards.
    mutable std::mutex engineStateFillMutex;
    /// The lock under which the plan record below is made. It is the version's own too: a first
    /// ask for one version's plan serializes only with another first ask on the same version,
    /// never with a version another context is filling; once the record is there readers find it
    /// in `execPlan` without taking this lock. Declared above the records it makes.
    mutable std::mutex execPlanFillMutex;
    /// **RULE, one rule for both records below: a borrow is declared below its own owner, and both
    /// borrows are declared below both owners**, because members die in reverse order of
    /// declaration. The engine state and the execution plan are independent of each other --
    /// neither is read while the other is being freed -- so this is the one shape that satisfies
    /// both records and keeps a later field from being added between a borrow and its owner.
    ///
    /// The execution plan of this version. A plan is read under an environment-table generation:
    /// a by-name call resolves through a table a commit may replace, and when the generation moves
    /// the version's plan is asked for again. `execPlanRecords` owns every record made for the
    /// version; a record (`FrameExecPlanRecord`) holds the fact store's share of the plan and the
    /// generation the plan was read under, is immutable once published, and is published by the
    /// one release store to `execPlan`. A reader loads that pointer once and reads the plan and
    /// the generation from the record, so it never pairs the plan of one generation with another;
    /// a reader that loaded a record before a later generation replaced it keeps reading a plan
    /// the version still owns.
    ///
    /// The layout is made with the graph (`graph.cpp`), freed in `~GCGraph`, never moved by a
    /// collection -- so a call site which borrows the plan needs no count of its own (the layout
    /// is "freed with the graph"; docs/internals/graph-store.cn.md: "released with the graph",
    /// and "only the graph's frames refer to it").
    ///
    /// The plan is `const void` because this header must not include `camel/runtime/exec_plan.h`
    /// (that header includes `camel/runtime/graph.h`, which includes this one): the only code that
    /// casts it back is `execPlanAtVersion` in `src/kernel/runtime/exec_plan_store.cpp`, and what
    /// it casts to is `const ExecPlan`, never anything else.
    mutable std::vector<std::unique_ptr<FrameExecPlanRecord>> execPlanRecords;
    /// The bytecode engine's own state about this version -- where its bytecode starts, how long it
    /// is, the JIT entry it made, and the lease that keeps its bytecode range: made on the
    /// version's first compile and freed with this record, so a version that dies takes its state,
    /// its range and its JIT entry with it. `void` is the header layering, not an arbitrary type:
    /// the only code that fills this is the bytecode engine's own, and it is the only code that
    /// casts it back.
    mutable std::shared_ptr<void> engineStateOwner;
    /// The record a call site reads: the version's current plan and the generation it was read
    /// under, null until the first ask filled one. Published once per generation with a release
    /// store; the record it points to does not change after that store.
    mutable std::atomic<const FrameExecPlanRecord *> execPlan{nullptr};
    /// The borrow the engine reads: null until the first compile filled the owner beside it.
    ///
    /// **RULE, and it is checked by reading this file rather than by the compiler: `engineState` is
    /// declared after `engineStateOwner` and must stay after it.** Members die in reverse order of
    /// declaration, so this order is what makes the record's teardown safe -- the borrowed pointer
    /// goes first, so nothing can reach the state through the record once the freeing has begun,
    /// and the owner then destroys the state, which hands the version's bytecode range back and
    /// clears its JIT entry. Anyone adding a field that must outlive the engine state puts it
    /// *above* these two; anyone adding one that dies with or before it puts it *below*
    /// `engineState`.
    mutable std::atomic<void *> engineState{nullptr};
};

} // namespace camel::runtime
