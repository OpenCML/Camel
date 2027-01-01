// Copyright (c) the OpenCML Organization
// SPDX-License-Identifier: MIT

/* Test-only: a Program answers about a graph by the graph's identity.
 *
 * The two entries that used to be asked with a representation -- `Program::calleeOf` and
 * `ContextRuntimeFacts::programOfRuntimeGraph` -- are asked here with the graph as a value (`const
 * camel::graph::Graph *`, the handle `CalleeRef::graph` and a fact's anchor already name), and the
 * reading is that the answer depends on **which graph** was named and on nothing else:
 *
 *   - the graph a call reaches is answered for the graph the reader is standing on, so a FUNC node
 *     of graph A never answers graph B's callee, and a ref that is not a call in a graph answers
 *     none there;
 *   - a value the program does not hold answers "no graph" and "no program" rather than being read
 *     as one of the program's own graphs: this pass hands over a draft of a graph -- the other
 *     representation of the same seam (`GraphDraft : graph::Graph`) -- and the answer must be none;
 *   - the same graph reached two ways answers once: the program's identity lookup
 *     (`Program::calleeOf`) and the view's record lookup with the program as the resolver
 *     (`GraphView::calleeOf`) name the same graph value;
 *   - two places in the source that name one graph answer with one value: the call sites are
 *     grouped by the value they answered, and the largest group is printed (`shared`). An answer
 *     keyed on a node or on a text cannot group two positions this way -- it has one answer per
 *     position, or one per spelling;
 *   - and one spelling with two identities is not one graph: the draft read below has the same
 *     nodes and the same types as the graph it is a draft of (`test::view_types` reads both sides)
 *     and is still not a value the program holds.
 *
 * An implementation that answered by a node's pointer or number (resolve the ref in the program's
 * root, or in whichever graph it was first asked about) fails the first reading; one that answered
 * by address (cast the handle to the one representation it happens to hold, or key on the address of
 * an adapter) fails the last. Both were run against this pass and are recorded in the lane's
 * report; the lines below are what they turned red.
 *
 *   [PI] graph I holds=1 program=1 nodes=N
 *        graph I of the program: the program holds that value (by identity) and the context's
 *        answer for it is this program. Per graph, so a run that reached nothing cannot pass.
 *   [PI] call graph=I ref=R answer=1 routes=1
 *        one call site: the program answers a callee for it, and the two routes name one value.
 *   [PI] cross graph=I ref=R other=J answer=none
 *        a ref that is not a call in graph J answers no callee for J -- the reading that fails
 *        when the answer comes from another graph's node at that number.
 *   [PI] foreign draft=1 holds=0 program=0
 *        a draft of the program's root, handed over as the same kind of value: the program does not
 *        hold it and the context names no program for it.
 *   [PI] shared draft=1 program=1
 *        while a session is open over the program, the graph it holds is still asked for and the
 *        answer is the committed program, not the draft's working copy that also holds it.
 *   [PI] shared-thread draft=1 program=1
 *        the same question from another thread while the session is open: still the committed one.
 *   [PI] sameness callees=K sites=S shared=G
 *        K graph values answered S call sites, and the largest group of sites that named one value
 *        is G. The plan pins G where its case names one graph twice.
 *   [PI] agree=1 graphs=G calls=C crossed=0 routes=C retained=N foreign=1
 *        every reading above held, with the counts printed so a program that has no call cannot
 *        pass as agreement. `retained` is the node count of the draft read above, so the foreign
 *        reading is one about a real graph and not about an empty one.
 */

#include "camel/core/context/context.h"
#include "camel/core/context/context_runtime_facts.h"
#include "camel/passes/test/program_identity.h"

#include "camel/execute/pass/registration.h"
#include "camel/runtime/draft_session.h"
#include "camel/graph/callee_graph_of.h"
#include "camel/graph/gc_graph_view.h"
#include "camel/runtime/env_table.h"
#include "camel/runtime/program.h"

#include <algorithm>
#include <atomic>
#include <string>
#include <thread>
#include <vector>

namespace {

using camel::graph::NodeRef;
using camel::runtime::GCGraph;

/// The value a reader holds for `graph`: the graph itself, not the `GCGraph *` a dump happens to
/// have. A test that passed the representation would not be asking the question this pass is for.
const camel::graph::Graph &asValue(const GCGraph &graph) { return graph; }

/// True when node `ref` of `graph` is one a call is written on, the places `Program::calleeOf` and
/// `GraphView::calleeOf` both answer for.
bool isCallSite(const GCGraph &graph, camel::runtime::gc_node_ref_t ref) {
    const camel::runtime::GCNode *node = graph.node(ref);
    if (node == nullptr) {
        return false;
    }
    return node->kind == camel::runtime::GCNodeKind::Func ||
           node->kind == camel::runtime::GCNodeKind::Call;
}

} // namespace

const Function *ProgramIdentityTestPass::apply(const camel::runtime::Program *program, std::ostream &os) {
    if (program == nullptr || program->graphs().empty() || context_ == nullptr) {
        return passResultFunction(program);
    }
    const auto graphs = program->graphs();
    size_t held       = 0;
    size_t calls      = 0;
    size_t routes     = 0;
    size_t crossed    = 0;
    size_t failures   = 0;
    /// The graph each call site names, one entry per site: two entries that are equal are two
    /// places in the source that named one graph, which is the reading "different text, one value".
    std::vector<const camel::graph::Graph *> siteCallees;
    for (size_t i = 0; i < graphs.size(); ++i) {
        const GCGraph *graph = graphs[i];
        if (graph == nullptr) {
            continue;
        }
        const camel::graph::Graph &value = asValue(*graph);
        // The program holds this value, and the context names this program for it: the two
        // answers the entries give when they are asked by identity.
        const bool holdsIt   = program->holds(value);
        const bool inProgram = camel::core::context::ContextRuntimeFacts(*context_).programOfRuntimeGraph(value) == program;
        if (holdsIt && inProgram) {
            ++held;
        } else {
            ++failures;
        }
        os << "[PI] graph " << i << " holds=" << (holdsIt ? 1 : 0)
           << " program=" << (inProgram ? 1 : 0) << " nodes=" << graph->nodeCount() << "\n";
        // The view over the same graph, with the program as the resolver: the two routes to a
        // callee -- the program by identity, the view by the record it stores -- must name one
        // value. Built per graph because `FrozenGraphAdapter` holds the resolver it was made with.
        const camel::graph::CalleeGraphOf resolver =
            [program](camel::runtime::GraphId id) -> const camel::graph::Graph * {
            return static_cast<const camel::graph::Graph *>(program->graph(id));
        };
        const camel::graph::FrozenGraphAdapter view(*graph, resolver);
        for (camel::runtime::gc_node_ref_t ref = 0; ref < graph->nodeCount(); ++ref) {
            if (!isCallSite(*graph, ref)) {
                continue;
            }
            const NodeRef node       = static_cast<NodeRef>(ref);
            const GCGraph *answered  = program->calleeOf(program->enclosingTable(value), value, ref);
            const auto viewCallee    = view.calleeOf(node);
            const bool programNamed  = answered != nullptr;
            // The view answers a direct call as it is stored: by value with the graph its resolver
            // named, or by name with the entry key. A name is resolved by the program, which owns
            // the environment table -- the same table `Program::calleeOf` reads -- so the two
            // routes are still compared, as the graph the value route names or the name resolves
            // to.
            const GCGraph *viewAnswered = nullptr;
            if (viewCallee.kind == camel::graph::CalleeRef::Kind::Value) {
                viewAnswered = static_cast<const GCGraph *>(viewCallee.graph);
            } else if (viewCallee.kind == camel::graph::CalleeRef::Kind::Name) {
                viewAnswered = program->calleeOfName(program->enclosingTable(value), viewCallee.name);
            }
            const bool viewNamed = viewAnswered != nullptr;
            const bool sameValue =
                programNamed == viewNamed &&
                (!programNamed ||
                 static_cast<const camel::graph::Graph *>(answered) ==
                     static_cast<const camel::graph::Graph *>(viewAnswered));
            if (sameValue && programNamed) {
                ++calls;
                ++routes;
            } else if (programNamed) {
                ++calls;
                ++failures;
            }
            if (programNamed) {
                siteCallees.push_back(static_cast<const camel::graph::Graph *>(answered));
            }
            os << "[PI] call graph=" << i << " ref=" << ref
               << " answer=" << (programNamed ? 1 : 0)
               << " routes=" << (sameValue && programNamed ? 1 : 0) << "\n";
            // The same ref asked of every other graph: where that ref is not a call there, the
            // answer must be none. An answer taken from the node's number or pointer shows up here
            // as another graph's callee.
            for (size_t j = 0; j < graphs.size(); ++j) {
                if (j == i || graphs[j] == nullptr || isCallSite(*graphs[j], ref)) {
                    continue;
                }
                const GCGraph *elsewhere = program->calleeOf(program->enclosingTable(asValue(*graphs[j])), asValue(*graphs[j]), ref);
                if (elsewhere != nullptr) {
                    ++crossed;
                    ++failures;
                }
                os << "[PI] cross graph=" << i << " ref=" << ref << " other=" << j
                   << " answer=" << (elsewhere == nullptr ? "none" : "graph") << "\n";
            }
        }
    }
    // The foreign value: a draft of the program's root. It is a `graph::Graph` of this seam and it
    // is not a graph the program holds -- no program does, a draft is what a session is editing.
    size_t retained = 0;
    bool foreign    = false;
    {
        camel::runtime::RuntimeGraphDraftSession session(context_, program);
        camel::runtime::GraphTransaction &transaction = session.edit(program->root());
        camel::runtime::GraphDraft &draft             = transaction.edit();
        retained                                     = draft.nodeSlotCount();
        const bool holdsIt = program->holds(draft);
        // Not "some other program": *no* program. The answer a context gives for a value it does
        // not hold is none, and a manager that answered with any program of the context -- the
        // newest one, say -- would still look right if this asked only `!= program`.
        const bool named = camel::core::context::ContextRuntimeFacts(*context_).programOfRuntimeGraph(draft) != nullptr;
        foreign          = !holdsIt && !named;
        if (!foreign) {
            ++failures;
        }
        os << "[PI] foreign draft=1 holds=" << (holdsIt ? 1 : 0)
           << " program=" << (named ? 1 : 0) << "\n";
    }
    // The other half of the draft rule: a graph the committed program holds is still in the
    // working copy a session opens over it. A reader asking for that graph while the draft is
    // open must answer the committed program -- not the newest program that happens to hold the
    // same graph, which is the draft -- because the draft is still being written.
    bool sharedCommitted = false;
    {
        camel::runtime::RuntimeGraphDraftSession session(context_, program);
        const GCGraph *root = program->root();
        sharedCommitted =
            root != nullptr && camel::core::context::ContextRuntimeFacts(*context_).programOfRuntimeGraph(asValue(*root)) == program;
        if (!sharedCommitted) {
            ++failures;
        }
        os << "[PI] shared draft=1 program=" << (sharedCommitted ? 1 : 0) << "\n";
        // And from another thread while the session is open: a reader of the graph as a value must
        // still be answered the committed program, never the draft's working program.
        std::atomic<bool> otherThread{false};
        std::thread reader([&] {
            otherThread.store(
                root != nullptr && camel::core::context::ContextRuntimeFacts(*context_).programOfRuntimeGraph(asValue(*root)) == program);
        });
        reader.join();
        const bool sharedCrossThread = otherThread.load();
        if (!sharedCrossThread) {
            ++failures;
        }
        os << "[PI] shared-thread draft=1 program=" << (sharedCrossThread ? 1 : 0) << "\n";
    }
    // Two places in the source, one graph: the sites are grouped by the value they named, so
    // "different text, one value" is a count and not an opinion. `shared` is the largest group --
    // the number of call sites that answered with one graph -- and the plan pins it, so a run whose
    // case happened to name a different graph at every site cannot pass as this reading.
    std::vector<const camel::graph::Graph *> grouped = siteCallees;
    std::sort(grouped.begin(), grouped.end());
    size_t distinctCallees = 0;
    size_t sharedSites     = 0;
    for (size_t at = 0; at < grouped.size();) {
        size_t end = at;
        while (end < grouped.size() && grouped[end] == grouped[at]) {
            ++end;
        }
        ++distinctCallees;
        sharedSites = std::max(sharedSites, end - at);
        at          = end;
    }
    os << "[PI] sameness callees=" << distinctCallees << " sites=" << siteCallees.size()
       << " shared=" << sharedSites << "\n";
    os << "[PI] agree=" << (failures == 0 ? 1 : 0) << " graphs=" << graphs.size()
       << " calls=" << calls << " crossed=" << crossed << " routes=" << routes
       << " retained=" << retained << " foreign=" << (foreign ? 1 : 0) << "\n";
    if (held != graphs.size()) {
        os << "[PI] held " << held << " of " << graphs.size() << "\n";
    }
    return passResultFunction(program);
}

namespace {

using camel::execute::makePass;
using camel::execute::PassKernel;

/// The test-only pass this file implements, under the name its header declares.

} // namespace
CAMEL_PASS_KERNEL(programIdentityKernel, kProgramIdentityTestPass, camel::execute::makePass<ProgramIdentityTestPass>());

