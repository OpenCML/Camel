// Copyright (c) the OpenCML Organization
// SPDX-License-Identifier: MIT

/*
 * The EACH node's first step (internal/plans/2026-11-28-each-node.cn.md, step 1: the node and its
 * body region).
 *
 * Nothing builds an EACH today: the comprehensions and the standard library that will are step 5,
 * and the execution that runs one is step 2. So the model's one producer here is a test, and it
 * works in the two steps a publisher would: it drafts the node -- an iteration space as its normal
 * input, a body region of kind `EachBody` it owns, and inside that body a round -- commits it, and
 * then reads the three documents a reader compares off the graph the commit published, each with
 * the EACH node in it:
 *
 *   EACH_JGIR <the node's line of std::jgir's document>
 *   EACH_CANONICAL <the node's line of std::jgir canonical=true's document>
 *   EACH_DOT <the node's line of the DOT document>
 *
 * A second draft then writes to the shared console inside the body and commits. That commit must be
 * refused, and the refusal is the order reading's own rule rather than a second one: within one
 * region any two accesses to one resource with a write among them must have a path between them,
 * and an EACH body is one region whose rounds have no order against each other -- there is no edge
 * from round i to round j to have, because which round is first is not written down. The refusal
 * names that reason and carries the position of the write, and this pass prints it as it is:
 *
 *   EACH_REFUSED <the commit's message> position=<1|0> code=<diagnostic code>
 *
 * `EACH_REFUSED` with position=0, or an accepted commit, is the test failing: the message must be
 * the order check's, and the draft's record must have given the write a place to point at.
 */

#include "camel/passes/test/each.h"

#include "camel/core/rtdata/base.h"
#include "camel/execute/pass/registration.h"
#include "camel/passes/trans/dot/graphviz.h"
#include "camel/passes/trans/json/gir.h"
#include "camel/runtime/draft_session.h"
#include "camel/runtime/graph.h"
#include "camel/runtime/oper_shape.h"

#include <exception>
#include <ostream>
#include <span>
#include <string>
#include <string_view>

namespace {

using namespace camel::runtime;

/// The lines of `document` that name the EACH node. The JSON forms write one line per node and DOT
/// one line per node, so the line carrying the kind is the node, and `EACH` is what `nodeKindName`
/// answers for the kind -- the one table all three writers ask.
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

    // Phase one: the node, its body region, and a round that writes nothing. Committed, so that the
    // documents read below are the ones a published graph has.
    const camel::runtime::Program *published = program;
    {
        RuntimeGraphDraftSession session(context_, program);
        auto &draft = session.edit(program->root()).edit();

        // The iteration space is the node's normal input: step 1 fixes the shape -- a payload of
        // the join mode and the body as a region the node owns -- and leaves the length rule of
        // several collections to the step that builds one, so a value of the graph's own stands in
        // for it.
        const gc_node_ref_t space = draft.materializeStaticValue(
            camel::core::rtdata::toSlot<int32_t>(0),
            camel::core::type::Type::Int32());
        const gc_node_ref_t each = draft.addEachNode(
            GCEachBody{.join = EachJoin::Position},
            camel::core::type::Type::Int32());
        draft.setNormInputs(each, std::span<const gc_node_ref_t>(&space, 1));

        // One round: the element the round stands for, and what the round does with it. A round
        // that writes nothing is what this step's shape is about; the write comes in phase two.
        const uint32_t eachBody = draft.addRegion(GCRegionKind::EachBody, 0, each);
        const uint32_t around   = draft.insertRegion();
        draft.setInsertRegion(eachBody);
        const gc_node_ref_t round =
            draft.addOperNode(camel::core::type::Type::Int32(), nullptr, ":op/copy");
        draft.setNormInputs(round, std::span<const gc_node_ref_t>(&space, 1));
        draft.setInsertRegion(around);
        draft.setRegionResult(eachBody, round);
        // A statement reads the node's value: a node nothing reads and that writes nothing is a
        // node a commit drops, and the documents below are about the node the commit keeps.
        const gc_node_ref_t printed =
            draft.addOperNode(camel::core::type::Type::Void(), nullptr, ":io/println");
        draft.setNormInputs(printed, std::span<const gc_node_ref_t>(&each, 1));
        // The case's own console writer is a statement of the region this one is a statement of,
        // and two writes in one region need a path between them -- the order rule this step reuses
        // rather than replaces. The new statement waits for it, which is what a reader of the
        // program would say too: the line this test prints comes after the case's.
        for (gc_node_ref_t ref = 0; ref < draft.nodeCount(); ++ref) {
            const DraftNode *candidate = draft.node(ref);
            if (candidate == nullptr || candidate->header.kind != GCNodeKind::Call ||
                draft.nodeRegion(ref) != 0) {
                continue;
            }
            draft.setSyncInputs(printed, std::span<const gc_node_ref_t>(&ref, 1));
            break;
        }
        os << "EACH_SELFTEST each=" << each << " body=" << eachBody << " round=" << round
           << " printed=" << printed << "\n";

        try {
            published = session.commitChecked();
            os << "EACH_COMMIT accepted\n";
        } catch (const std::exception &error) {
            os << "EACH_COMMIT refused: " << error.what() << "\n";
            return program;
        }
    }

    // The three documents of the graph the commit published, each cut down to what names the node.
    const GCGraph *root         = published->root();
    const std::string jgir      = dumpJsonRuntimeGraph(const_cast<GCGraph *>(root), context_);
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
    const bool documents = !inJgir.empty() && !inCanonical.empty() && !inDot.empty();

    // Phase two: the same body, with a round that writes the shared console. The commit is refused,
    // in the order reading's words, with the write's position.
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
            draft.addOperNode(camel::core::type::Type::Void(), nullptr, ":io/println");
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
            return published;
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
            return published;
        }
    }
}

namespace {

using camel::execute::makePass;
using camel::execute::PassKernel;

const PassKernel eachNodeKernel(kEachNodeTestPass, makePass<EachNodeTestPass>());

} // namespace