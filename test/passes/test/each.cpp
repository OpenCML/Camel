// Copyright (c) the OpenCML Organization
// SPDX-License-Identifier: MIT

/*
 * The EACH node: the node and its body region, the execution of both of its joins, and the
 * condition region a comprehension's `if` becomes.
 *
 * A front end produces one when a list comprehension is lowered; this pass is the other producer
 * and it drafts the node directly,
 * so the three documents can be read back without a program that lowers to it. It works in the two
 * steps a publisher would. It drafts two nodes over one array of four integers -- one that collects
 * the rounds' results by position (`map`'s rule: `[x * 2 for x in xs]`) and one that keeps the
 * results whose condition holds (`[e for x in xs if c]`, of which `filter` is the case `e = x`),
 * each with a body region of kind `EachBody` whose ports are the round's element and index; the
 * second has a condition region of kind `EachCond` as well, whose ports are the same two and whose
 * result is the `if`. Both are committed, and then this pass reads two things off what the commit
 * published:
 *
 *   EACH_JGIR / EACH_CANONICAL / EACH_DOT <the node's lines of the three documents>
 *
 * the three documents a reader compares, each with the EACH node in it; and, when a back end
 * follows this pass, the values the two repetitions produce, which the statements this pass adds
 * print. The `Position` join's reading is the program's own stdout: the collected array must be
 * `[2, 4, 6, 8]`, what `map(xs, x -> x * 2)` gives for `xs = [1, 2, 3, 4]`; the `Keep` join's is
 * that the kept array is
 * `[6, 8]` -- the results `2 * x` of the rounds whose `x > 2`, which is `[e for x in xs if x > 2]`
 * and *not* `[3, 4]`: what is kept is the round's result, not the element it stood for. The plan's
 * record of the two is printed with it, because a join with no path through the plan and a body
 * range with no node in it both look like "no value" in that stdout:
 *
 *   EACH_PLAN <index> join=<1|2> cond=<0|1> iterates=<0|1> round=<slot> body=[<begin>,<position>)
 *
 * A third draft then writes to the shared console inside a body and commits. An EACH says its rounds
 * have no order against each other, so there is no order the commit could ask for between rounds:
 * the same access in every round is the program's own statement, and the commit takes it. The pass
 * prints whichever answer the commit gave, with the position of the write, so the reading says what
 * the graph did rather than assuming it:
 *
 *   EACH_ACCEPTED the commit took a graph whose EACH body writes a shared resource
 *   EACH_REFUSED <the commit's message> position=<1|0> code=<diagnostic code>
 *
 * `EACH_REFUSED` here is the test failing: the draft's record gives the write a place, and the
 * judgment no longer refuses a write inside an EACH body.
 */

#include "camel/passes/test/anchor.h"
#include "camel/passes/test/each.h"

#include "camel/core/mm.h"
#include "camel/core/rtdata/array.h"
#include "camel/core/rtdata/base.h"
#include "camel/core/type/composite/array.h"
#include "camel/execute/pass/registration.h"
#include "camel/passes/trans/dot/graphviz.h"
#include "camel/passes/trans/json/gir.h"
#include "camel/runtime/draft_session.h"
#include "camel/runtime/exec_plan.h"
#include "camel/runtime/graph.h"
#include "camel/graph/oper_shape.h"

#include "camel/core/operator_table.h"
#include <exception>
#include <ostream>
#include <span>
#include <string>
#include <string_view>
#include <vector>
#include "camel/core/operator_names.h"

namespace {

using namespace camel::runtime;

/// The lines of `document` that name the EACH node. The JSON forms write one line per node and DOT
/// one line per node, so the line carrying the kind is the node, and `EACH` is what
/// `storedKindName` answers for the kind -- the one table all three writers ask.
std::string linesNaming(const std::string &document, std::string_view needle) {
    std::string out;
    const std::string_view text(document);
    size_t start = 0;
    while (start <= text.size()) {
        const size_t end            = text.find('\n', start);
        const std::string_view line = text.substr(
            start,
            end == std::string_view::npos ? std::string_view::npos : end - start);
        // Every writer spells the kind its own way (`EACH` in the DOT form, `each` in the JSON
        // ones), so the match is on the word and not on one spelling of it.
        const auto mentions = [&] {
            if (line.size() < needle.size()) {
                return false;
            }
            for (size_t i = 0; i + needle.size() <= line.size(); ++i) {
                bool same = true;
                for (size_t j = 0; j < needle.size(); ++j) {
                    const char a     = line[i + j];
                    const char b     = needle[j];
                    const char lower = a >= 'A' && a <= 'Z' ? static_cast<char>(a - 'A' + 'a') : a;
                    if (lower != b) {
                        same = false;
                        break;
                    }
                }
                if (same) {
                    return true;
                }
            }
            return false;
        };
        if (mentions()) {
            if (!out.empty()) {
                out += " | ";
            }
            out += line;
        }
        if (end == std::string_view::npos) {
            break;
        }
        start = end + 1;
    }
    return out;
}

/// The body region of the EACH node of `draft`, or `kNoRegion` when it holds none.
///
/// `kNoRegion` is the value `GCRegion::kInvalid` would be; a count is wanted here and not a lookup,
/// because a draft is allowed to hold no such region while it is being written.
constexpr uint32_t kNoRegion = static_cast<uint32_t>(-1);

uint32_t eachBodyRegionOf(const GraphDraft &draft) {
    for (uint32_t id = 0; id < draft.regionCount(); ++id) {
        if (draft.region(id).kind == GCRegionKind::EachBody) {
            return id;
        }
    }
    return kNoRegion;
}

/// A position a graph of the program already carries: the write this test drafts is written where
/// the case wrote something, so that the refusal it earns has a place to point at -- a node drafted
/// with no origin would earn a refusal that is right and silent about where.
uint64_t positionOf(const GCGraph &graph) {
    for (gc_node_ref_t ref = 0; ref < graph.nodeCount(); ++ref) {
        const uint64_t origin = graph.nodeOrigin(ref);
        if (origin != 0) {
            return origin;
        }
    }
    return 0;
}

} // namespace

const camel::runtime::Program *
EachNodeTestPass::apply(const camel::runtime::Program *program, std::ostream &os) {
    if (program == nullptr || program->root() == nullptr) {
        os << "EACH_SELFTEST skip=no-program\n";
        return program;
    }

    // The iteration space both repetitions run over: four integers the graph holds as a value of
    // its static area. It is the node's normal input -- the space the rounds are taken from.
    auto *const elementType = camel::core::type::Type::Int32();
    auto *const indexType   = camel::core::type::Type::Int64();
    auto *const arrayType   = camel::core::type::ArrayType::create(elementType);
    ::Array *spaceValue     = ::Array::create(camel::core::mm::autoSpace(), arrayType, 4);
    for (int32_t i = 0; i < 4; ++i) {
        spaceValue->set<int32_t>(static_cast<size_t>(i), i + 1, arrayType);
    }

    // One repetition of each join, so that both are built, committed and -- when a back end follows
    // this pass -- run: the first fills its value by position (`map`'s rule), the second keeps the
    // elements its verdict holds (`filter`'s rule). Each body declares the round's element and its
    // index, and the value of the round is the body region's result.
    struct Built {
        gc_node_ref_t each  = kInvalidNodeRef;
        gc_node_ref_t shown = kInvalidNodeRef;
    };
    Built collect;
    Built keep;
    Built stop;
    Built none;

    // Phase one: the two nodes, their body regions, and a round that writes nothing. Committed, so
    // that the documents read below are the ones a published graph has, and so that a back end
    // after this pass has a program to run.
    const camel::runtime::Program *published = program;
    {
        RuntimeGraphDraftSession session(context_, program);
        auto &draft = session.edit(program->root()).edit();

        const gc_node_ref_t space =
            draft.materializeStaticValue(camel::core::rtdata::toSlot(spaceValue), arrayType);
        const gc_node_ref_t two =
            draft.materializeStaticValue(camel::core::rtdata::toSlot<int32_t>(2), elementType);
        // The statements and nodes this pass adds are the graph's own: they stand in its body. The
        // region the decoded draft names is read but not trusted as the body -- a draft decoded
        // from a program can name a region of that program, and a node added there would be a node
        // of somebody else's control region.
        const uint32_t around = 0;
        draft.setInsertRegion(around);

        // A draft here stands in for a program written with the keyword forms
        // (`each`/`find`/`race`): an EACH says its rounds have no order among them, so the draft
        // says nothing about order -- the payload is the join alone.
        const auto build = [&](EachJoin join, bool withCond, int32_t keepAbove, Built &out) {
            // The constant the condition compares the element with: `element > keepAbove`.
            const gc_node_ref_t limit =
                keepAbove == 2 ? two
                               : draft.materializeStaticValue(camel::core::rtdata::toSlot<int32_t>(keepAbove), elementType);
            const bool keeps = withCond;
            const bool oneRound = join == EachJoin::First || join == EachJoin::Fastest;
            camel::core::type::Type *valueType = oneRound
                                       ? static_cast<camel::core::type::Type *>(camel::core::type::TupleType::nullable(elementType))
                                       : static_cast<camel::core::type::Type *>(arrayType);
            const gc_node_ref_t each =
                draft.addEachNode(GCEachBody{.join = join}, valueType);
            draft.setNormInputs(each, std::span<const gc_node_ref_t>(&space, 1));
            const uint32_t body = draft.addRegion(GCRegionKind::EachBody, 0, each);
            // The condition region, for the join whose rounds are decided by an `if`: the case a
            // comprehension with a condition compiles to.
            const uint32_t cond =
                keeps ? draft.addRegion(GCRegionKind::EachCond, 0, each) : kNoRegion;
            draft.setInsertRegion(body);
            // A round's ports: the element the round stands for, then its index. They are nodes of
            // the region they are read in, as a loop's ports are (builder_control.cpp,
            // `declarePorts`).
            const gc_node_ref_t elementPort =
                draft.addPortNode(elementType, draft.allocateRuntimeSlot(elementType));
            const gc_node_ref_t indexPort =
                draft.addPortNode(indexType, draft.allocateRuntimeSlot(indexType));
            // A port belongs to the region it is read in, as the nodes that read it do -- a port
            // node is otherwise placed in the body whatever region is being written
            // (draft.cpp, addNode). The round port is the exception: it is the node's with input,
            // not a port of the body.
            draft.setNodeRegion(elementPort, body);
            draft.setNodeRegion(indexPort, body);
            const gc_node_ref_t ports[] = {elementPort, indexPort};
            draft.setRegionPorts(body, std::span<const gc_node_ref_t>(ports, 2));
            // What the round computes: `element * 2` where the results are collected, and again
            // `element * 2` where the results are kept -- the kept value is the round's result, so
            // the two joins differ in the region that decides, not in the value the round makes.
            const gc_node_ref_t round      = draft.addOperNode(elementType, nullptr, camel::core::uri::MultiplyInt32);
            const gc_node_ref_t operands[] = {elementPort, two};
            draft.setNormInputs(round, std::span<const gc_node_ref_t>(operands, 2));
            draft.setRegionResult(body, round);
            // The condition's own ports, read in the condition region the way the body's are read
            // in the body: the same element and index, and the verdict the join keeps or drops.
            gc_node_ref_t verdict = kInvalidNodeRef;
            if (keeps) {
                draft.setInsertRegion(cond);
                const gc_node_ref_t condElementPort =
                    draft.addPortNode(elementType, draft.allocateRuntimeSlot(elementType));
                const gc_node_ref_t condIndexPort =
                    draft.addPortNode(indexType, draft.allocateRuntimeSlot(indexType));
                draft.setNodeRegion(condElementPort, cond);
                draft.setNodeRegion(condIndexPort, cond);
                const gc_node_ref_t condPorts[] = {condElementPort, condIndexPort};
                draft.setRegionPorts(cond, std::span<const gc_node_ref_t>(condPorts, 2));
                verdict = draft.addOperNode(camel::core::type::Type::Bool(), nullptr, camel::core::uri::GreaterThanInt32);
                const gc_node_ref_t condOperands[] = {condElementPort, limit};
                draft.setNormInputs(verdict, std::span<const gc_node_ref_t>(condOperands, 2));
                draft.setRegionResult(cond, verdict);
            }
            draft.setInsertRegion(around);
            // The node's with inputs: the round's value, then -- when there is one -- the
            // condition's verdict, then the Port node the plan counts the rounds in (the shape a
            // LOOP's last with input has).
            const gc_node_ref_t roundPort =
                draft.addPortNode(indexType, draft.allocateRuntimeSlot(indexType));
            if (keeps) {
                const gc_node_ref_t with[] = {round, verdict, roundPort};
                draft.setWithInputs(each, std::span<const gc_node_ref_t>(with, 3));
            } else {
                const gc_node_ref_t with[] = {round, roundPort};
                draft.setWithInputs(each, std::span<const gc_node_ref_t>(with, 2));
            }
            // A statement reads the node's value: a node nothing reads and that writes nothing is
            // a node a commit drops, and the documents below are about the node the commit keeps.
            const gc_node_ref_t shown =
                draft.addOperNode(camel::core::type::Type::Void(), nullptr, camel::core::uri::Println);
            // The statement is one of the graph's body statements, where the case's own statement
            // is: not inside the repetition whose value it prints.
            draft.setNodeRegion(shown, 0);
            draft.setNormInputs(shown, std::span<const gc_node_ref_t>(&each, 1));
            out = Built{each, shown};
        };
        build(EachJoin::Collect, false, 2, collect);
        build(EachJoin::Keep, true, 2, keep);
        build(EachJoin::First, true, 2, stop);
        // The same join with a condition no round meets: the value is the null slot all the way to
        // the statement that prints it, so `null` reaching the program is what this one pins.
        build(EachJoin::First, true, 100, none);

        // The two statements are one chain -- the second waits for the first -- and the graph's
        // exit waits for both, or the layout does not hold them at all: a statement nothing waits
        // for is a statement that does not run (test/edges.cpp says the same about a node no
        // anchor reaches). The exit of this program is its own last statement (a Call), so the
        // chain runs before it rather than after: waiting for the exit would be the cycle
        // "1 <- 9 <- 1" the edge check refuses.
        draft.setSyncInputs(keep.shown, std::span<const gc_node_ref_t>(&collect.shown, 1));
        draft.setSyncInputs(stop.shown, std::span<const gc_node_ref_t>(&keep.shown, 1));
        draft.setSyncInputs(none.shown, std::span<const gc_node_ref_t>(&stop.shown, 1));
        // Where the two statements stand, asked last: the region a node is in is what the check of
        // the sync edges reads, and these two are statements of the graph's body, like the case's
        // own statement they are ordered against.
        draft.setNodeRegion(collect.shown, 0);
        draft.setNodeRegion(keep.shown, 0);
        draft.setNodeRegion(stop.shown, 0);
        draft.setNodeRegion(none.shown, 0);
        // The exit of the program is its own last statement, which writes the console as the printed
        // statements do: it runs after them, an order edge, and the exit gate waits for them too.
        const gc_node_ref_t last = draft.exitNode();
        const gc_node_ref_t exit = camel::passes::test::exitGateOf(session.edit(program->root()));
        if (exit != kInvalidNodeRef) {
            for (const gc_node_ref_t shown : {collect.shown, keep.shown, stop.shown, none.shown}) {
                (void)draft.appendWait(exit, shown);
                if (last != exit) {
                    (void)draft.appendOrderDependency(last, shown);
                }
            }
        }
        os << "EACH_SELFTEST collect=" << collect.each << " keep=" << keep.each
           << " space=" << space << " printed=" << collect.shown << "," << keep.shown << "\n";

        try {
            published = session.commitChecked();
            os << "EACH_COMMIT accepted\n";
        } catch (const std::exception &error) {
            os << "EACH_COMMIT refused: " << error.what() << "\n";
            return program;
        }
    }

    // The three documents of the graph the commit published, each cut down to what names the node.
    const GCGraph *root    = published->root();
    const std::string jgir = dumpJsonRuntimeGraph(const_cast<GCGraph *>(root), context_);
    // What the plan made of the two: a repetition that iterates (a LOOP does not), the join each
    // round makes, and the range the body's nodes occupy -- [begin, position), which ends at the
    // node because the node ends a round. A body whose ports did not survive the commit would have
    // that range empty and its rounds would run no node at all.
    const auto heldPlan                  = root->execPlan();
    const camel::runtime::ExecPlan &plan = *heldPlan;
    for (size_t i = 0; i < plan.loops.size(); ++i) {
        const camel::runtime::ExecLoop &loop = plan.loops[i];
        if (loop.guard) {
            continue; // the test before a condition, not a repetition
        }
        os << "EACH_PLAN " << i << " join=" << static_cast<int>(loop.join)
           << " cond=" << (loop.hasCond ? 1 : 0) << " iterates=" << loop.iterates
           << " round=" << loop.roundSlot << " body=[" << loop.condEnd << "," << loop.position
           << ")\n";
    }
    const std::string canonical = dumpJsonRuntimeGraph(
        const_cast<GCGraph *>(root),
        context_,
        JsonGirOptions{.canonical = true});
    const std::string dot         = dumpCompactRuntimeGraph(const_cast<GCGraph *>(root), context_);
    const std::string inJgir      = linesNaming(jgir, "each");
    const std::string inCanonical = linesNaming(canonical, "each");
    const std::string inDot       = linesNaming(dot, "each");
    os << "EACH_JGIR " << inJgir << "\n";
    os << "EACH_CANONICAL " << inCanonical << "\n";
    os << "EACH_DOT " << inDot << "\n";
    // The payload's own fields, which name no "each": the join word. Printed apart so the reading
    // of the canonical form is about the payload, not about the lines that happen to contain the
    // kind's name.
    os << "EACH_FIELDS " << linesNaming(canonical, "join") << "\n";
    const bool documents = !inJgir.empty() && !inCanonical.empty() && !inDot.empty();

    // Phase one and a half: the payload is one word, and the join it says -- including one only a
    // later step runs (`first`) -- is written into that word and read back out of a graph a commit
    // published. The splice path decodes and re-encodes every payload, so a field the record keeps
    // but `GraphDraft::addEachNode` does not write would be one a splice drops without a word.
    {
        RuntimeGraphDraftSession session(context_, published);
        auto &draft = session.edit(published->root()).edit();
        const gc_node_ref_t space =
            draft.materializeStaticValue(camel::core::rtdata::toSlot(spaceValue), arrayType);
        draft.setInsertRegion(0);
        const gc_node_ref_t each =
            draft.addEachNode(GCEachBody{.join = EachJoin::First}, arrayType);
        draft.setNormInputs(each, std::span<const gc_node_ref_t>(&space, 1));
        const uint32_t body = draft.addRegion(GCRegionKind::EachBody, 0, each);
        draft.setInsertRegion(body);
        const gc_node_ref_t elementPort =
            draft.addPortNode(elementType, draft.allocateRuntimeSlot(elementType));
        const gc_node_ref_t indexPort =
            draft.addPortNode(indexType, draft.allocateRuntimeSlot(indexType));
        draft.setNodeRegion(elementPort, body);
        draft.setNodeRegion(indexPort, body);
        const gc_node_ref_t ports[] = {elementPort, indexPort};
        draft.setRegionPorts(body, std::span<const gc_node_ref_t>(ports, 2));
        // The round's value, and nothing else: this phase is about the payload, so the body makes
        // one node from the element's own port (no effect, no constant to materialize).
        const gc_node_ref_t round      = draft.addOperNode(elementType, nullptr, camel::core::uri::MultiplyInt32);
        const gc_node_ref_t operands[] = {elementPort, elementPort};
        draft.setNormInputs(round, std::span<const gc_node_ref_t>(operands, 2));
        draft.setRegionResult(body, round);
        draft.setInsertRegion(0);
        const gc_node_ref_t roundPort =
            draft.addPortNode(indexType, draft.allocateRuntimeSlot(indexType));
        const gc_node_ref_t with[] = {round, roundPort};
        draft.setWithInputs(each, std::span<const gc_node_ref_t>(with, 2));
        // A statement reads the node's value: a node nothing reads and that writes nothing is a
        // node a commit drops, and this phase is about the node the commit keeps.
        const gc_node_ref_t shown =
            draft.addOperNode(camel::core::type::Type::Void(), nullptr, camel::core::uri::Println);
        draft.setNodeRegion(shown, 0);
        draft.setNormInputs(shown, std::span<const gc_node_ref_t>(&each, 1));
        // The statement writes the console, as the two the phase above added do: it is ordered
        // after the last of the console writes the graph already has, which is the one no other
        // console write follows (a sync edge joins one statement to the next one, so the chain is
        // entered at its end), or the order reading refuses the pair: two writes with no edge
        // between them.
        std::vector<gc_node_ref_t> earlierWrites;
        for (auto it = root->nodes().begin(); it != root->nodes().end(); ++it) {
            const gc_node_ref_t ref = it.ref();
            if (root->node(ref)->kind != camel::runtime::GCNodeKind::Oper) {
                continue;
            }
            if (root->nodeBodyAs<camel::runtime::GCOperBody>(ref)->uri() == camel::core::uri::Println) {
                earlierWrites.push_back(ref);
            }
        }
        gc_node_ref_t lastWrite = kInvalidNodeRef;
        for (const gc_node_ref_t candidate : earlierWrites) {
            bool followed = false;
            for (const gc_node_ref_t other : earlierWrites) {
                if (draft.waitsDirectlyFor(other, candidate)) {
                    followed = true;
                    break;
                }
            }
            if (!followed) {
                lastWrite = candidate;
                break;
            }
        }
        if (lastWrite != kInvalidNodeRef) {
            draft.setSyncInputs(shown, std::span<const gc_node_ref_t>(&lastWrite, 1));
        }
        // The statement the exit forwards, behind the gates a phase before this one put on it: the
        // graph's own last statement, which writes the console as `shown` does and runs after it.
        gc_node_ref_t last = draft.exitNode();
        while (last != kInvalidNodeRef && draft.header(last)->kind == camel::runtime::GCNodeKind::Gate &&
               !draft.normInputsOf(last).empty()) {
            last = draft.normInputsOf(last).front();
        }
        const gc_node_ref_t exit = camel::passes::test::exitGateOf(session.edit(published->root()));
        if (exit != kInvalidNodeRef) {
            (void)draft.appendWait(exit, shown);
            if (last != kInvalidNodeRef && last != exit) {
                (void)draft.appendOrderDependency(last, shown);
            }
        }
        try {
            const auto committed      = session.commitChecked();
            const GCEachBody readBack = committed->root()->eachBodyOf(each);
            os << "EACH_ROUNDTRIP join=" << static_cast<int>(readBack.join)
               << " space=" << static_cast<int>(readBack.spaceForm) << " ok="
               << (readBack.join == EachJoin::First ? "yes" : "no")
               << "\n";
        } catch (const std::exception &error) {
            os << "EACH_ROUNDTRIP refused: " << error.what() << "\n";
        }
    }

    // Phase two: the same body, with a round that writes the shared console. An EACH says its rounds
    // have no order among them, so the commit takes the write: every round makes it, and there is
    // no order between rounds to ask for. The lines below print whichever answer the commit gives,
    // so a reading that assumed a refusal can see what the graph answered instead.
    {
        RuntimeGraphDraftSession session(context_, published);
        auto &draft             = session.edit(published->root()).edit();
        const uint32_t eachBody = eachBodyRegionOf(draft);
        if (eachBody == kNoRegion) {
            os << "EACH_REFUSED no-body-region-in-the-published-graph\n";
            return published;
        }
        const uint32_t around      = draft.insertRegion();
        const uint64_t writeOrigin = positionOf(*published->root());
        draft.setInsertRegion(eachBody);
        const gc_node_ref_t write =
            draft.addOperNode(camel::core::type::Type::Void(), nullptr, camel::core::uri::Println);
        draft.setNodeOrigin(write, writeOrigin);
        draft.setInsertRegion(around);
        os << "EACH_WRITE body=" << eachBody << " write=" << write << " position=" << writeOrigin
           << "\n";

        const size_t before = context_->rtmDiags()->count();
        try {
            (void)session.commitChecked();
            os << "EACH_ACCEPTED the commit took a graph whose EACH body writes a shared "
                  "resource\n";
            os << "EACH_RESULT documents=" << (documents ? "ok" : "missing")
               << " refused=no position=no diag=no\n";
        } catch (const std::exception &error) {
            std::string message = error.what();
            std::string code;
            if (const auto errors = context_->rtmDiags()->errors(); !errors.empty()) {
                const camel::core::error::Diagnostic &last = *errors.back();
                if (!last.message.empty()) {
                    message = last.message;
                }
                code = camel::core::error::Diagnostic::hex8(last.diagCode());
            }
            // The position: the write's origin, resolved the way a reader resolves it. A refusal
            // whose origin is 0 has no place to point at, and this test says so rather than calling
            // that a pass.
            std::string where = "none";
            if (writeOrigin != 0) {
                if (const auto source = context_->rtmDiags()->sourceContext(); source != nullptr) {
                    const camel::core::error::CharRange range = source->resolveOrigin(writeOrigin);
                    where                                     = std::format(
                        "{}:{}:{}",
                        source->pathForOrigin(writeOrigin),
                        range.start.line,
                        range.start.character);
                }
            }
            const bool recorded = context_->rtmDiags()->count() > before;
            os << "EACH_REFUSED " << message << " position=" << (writeOrigin != 0 ? 1 : 0)
               << " at=" << where << " code=" << code << "\n";
            os << "EACH_RESULT documents=" << (documents ? "ok" : "missing")
               << " refused=yes position=" << (writeOrigin != 0 ? "yes" : "no")
               << " diag=" << (recorded ? "yes" : "no") << "\n";
        }
    }

    // Phase three: a round that calls a function whose body writes. The call's own access list is
    // empty -- a callee publishes its accesses on its own graph -- so a table read node by node
    // cannot see the write; the commit takes the call for the same reason it takes a write in the
    // body: the rounds have no order, so every round runs it.
    {
        const GCGraph *callee = nullptr;
        for (const GCGraph *candidate : program->graphs()) {
            if (candidate == nullptr || candidate == program->root() ||
                candidate == published->root() || candidate->funcType() == nullptr) {
                continue;
            }
            const camel::runtime::GraphFootprint footprint =
                camel::runtime::footprintOf(*program, candidate);
            bool writes = footprint.external || !footprint.anyOf.empty();
            for (const sem::ResourceAccess &access : footprint.accesses) {
                writes = writes || access.mode != camel::core::sem::AccessMode::Read;
            }
            if (writes) {
                callee = candidate;
                break;
            }
        }
        if (callee == nullptr) {
            os << "EACH_CALLEE skip=no-function-that-writes\n";
            return published;
        }
        os << "EACH_CALLEE found=" << callee->name() << " id=" << static_cast<int>(callee->id())
           << "\n";
        RuntimeGraphDraftSession session(context_, published);
        auto &draft             = session.edit(published->root()).edit();
        const uint32_t eachBody = eachBodyRegionOf(draft);
        if (eachBody == kNoRegion) {
            os << "EACH_CALLEE no-body-region-in-the-published-graph regions="
               << draft.regionCount() << "\n";
            return published;
        }
        os << "EACH_CALLEE body=" << eachBody << "\n";
        draft.setInsertRegion(eachBody);
        gc_node_ref_t call = kInvalidNodeRef;
        try {
            // A call's node is the value the call hands on, not the function it calls: the node's
            // data type is the callee's exit type (`checkCall`, src/kernel/runtime/graph_edges.cpp:
            // "What the call is: the value it hands on, the callee's exit type"). A FUNC node made
            // with the whole function type is refused by that invariant, and the refusal names the
            // call rather than the write this case is about.
            call = draft.addFuncNode(callee->id(), callee->funcType()->loweredExitType());
            // And the arguments it passes: a FUNC node passes one value per ordinary port of the
            // callee, typed as the port is -- the check compares the arguments to exactly those
            // ports (`checkCall` reads `callee->normPorts()`), so a call with no argument is a
            // refusal about the call and not about the write this case is about. The callee here is
            // a writer the case found, and a writer that takes no parameter is called with none.
            std::vector<gc_node_ref_t> arguments;
            for (const gc_node_ref_t port : callee->normPorts()) {
                const GCNode *portNode = callee->node(port);
                arguments.push_back(draft.materializeStaticValue(
                    camel::core::rtdata::toSlot<int32_t>(1),
                    portNode != nullptr && portNode->dataType() != nullptr
                        ? portNode->dataType()
                        : camel::core::type::Type::Int()));
            }
            if (!arguments.empty()) {
                draft.setNormInputs(call, arguments);
            }
        } catch (const std::exception &error) {
            os << "EACH_CALLEE add-threw " << error.what() << "\n";
            return published;
        }
        os << "EACH_CALLEE call=" << call << " callee=" << callee->name() << "\n";
        try {
            (void)session.commitChecked();
            os << "EACH_CALLEE_ACCEPTED a commit took an EACH whose round calls a function that "
                  "writes a shared resource\n";
        } catch (const std::exception &error) {
            os << "EACH_CALLEE_REFUSED " << error.what() << "\n";
        }
        return published;
    }
}

namespace {

using camel::execute::makePass;
using camel::execute::PassKernel;

} // namespace
CAMEL_PASS_KERNEL(eachNodeKernel, kEachNodeTestPass, camel::execute::makePass<EachNodeTestPass>());
