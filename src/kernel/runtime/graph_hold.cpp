// Copyright (c) the OpenCML Organization
// SPDX-License-Identifier: MIT

/*
 * The graph-hold registry (camel/runtime/graph_hold.h).
 *
 * The registry is the whole implementation: a target count per (Program, graph) and the category
 * counts the reading reports. The root hookup is one external root tracer registered with the
 * value heap: while a graph-space collection marks, it marks every held Program. It marks only in
 * count mode -- in tracing mode the collector reaches the Program through the value that holds it
 * (a Handle's `updateRefs`, a transaction's trace, a function value's target), and a hold whose
 * value is dead but not yet swept must not root the target; in count mode the value is never
 * traced, so the hold is its only root.
 */

#include "camel/runtime/graph_hold.h"

#include "camel/core/mm.h"
#include "camel/core/mm/gen.h"
#include "camel/core/rtdata/base.h"
#include "camel/profile/build_mode.h"
#include "camel/runtime/program.h"
#include "camel/utils/assert.h"

#include <format>
#include <map>
#include <mutex>
#include <ostream>
#include <stdexcept>
#include <string_view>
#include <utility>

namespace camel::runtime {

namespace {

using camel::core::mm::CollectorMode;
using camel::core::mm::GenerationalAllocatorWithGC;
using camel::core::rtdata::Object;
using camel::core::rtdata::RefTraceInfo;

/// The reading counters are maintained in a profile build only (`camel/profile/build_mode.h`);
/// Release keeps the target counts alone, and `graphHoldReading()` answers zero for the rest.
constexpr bool kReadings = camel::profile::kProfile;

struct HoldRegistry {
    std::mutex mutex;
    std::map<std::pair<const Program *, GraphId>, uint64_t> targets;
    uint64_t tokens                = 0;
    uint64_t publishedHandleTokens = 0;
    uint64_t sessionTokens         = 0;
    uint64_t acquired              = 0;
    uint64_t released              = 0;
    uint64_t unknownReleases       = 0;
};

HoldRegistry &holdRegistry() {
    // A process-lifetime record: the tracer reads it during a collection, which can outlive a
    // static destructor's order. Nothing in it owns a value.
    static auto *registry = new HoldRegistry();
    return *registry;
}

const char kRootTracerOwner = 0;

void traceHeldGraphs(const GenerationalAllocatorWithGC::RefRelocator &relocate) {
    if (camel::core::mm::collectorMode() != CollectorMode::Count) {
        return;
    }
    HoldRegistry &registry = holdRegistry();
    std::lock_guard<std::mutex> lock(registry.mutex);
    for (const auto &[key, tokens] : registry.targets) {
        (void)tokens;
        relocate(
            static_cast<Object *>(const_cast<Program *>(key.first)),
            nullptr,
            RefTraceInfo{
                .owner     = nullptr,
                .ownerType = nullptr,
                .slotType  = nullptr,
                .ownerKind = "GraphHold",
                .slotName  = "program",
            });
    }
}

/// Registers the root tracer before the registry lock is taken: registering takes the allocator's
/// lock, and a collection calls the tracers while it holds that lock, so the only ordering under
/// which the two meet is allocator first, then registry.
void ensureRootTracer() {
    static const bool registered = [] {
        camel::core::mm::autoSpace().registerExternalRootTracer(
            &kRootTracerOwner,
            "graph holds",
            &traceHeldGraphs);
        return true;
    }();
    (void)registered;
}

[[maybe_unused]] void requireHold(bool condition, std::string_view what) {
    if (!condition) {
        throw std::runtime_error(std::format("graph hold self-test: {}", what));
    }
}

void releaseHeld(const Program *program, GraphId graph, GraphHoldOwner owner) noexcept {
    HoldRegistry &registry = holdRegistry();
    std::lock_guard<std::mutex> lock(registry.mutex);
    const auto found = registry.targets.find({program, graph});
    if (found == registry.targets.end() || found->second == 0) {
        if constexpr (kReadings) {
            ++registry.unknownReleases;
        }
        return;
    }
    if (--found->second == 0) {
        registry.targets.erase(found);
    }
    if constexpr (kReadings) {
        if (registry.tokens > 0) {
            --registry.tokens;
        }
        if (owner == GraphHoldOwner::PublishedHandle) {
            if (registry.publishedHandleTokens > 0) {
                --registry.publishedHandleTokens;
            }
        } else if (registry.sessionTokens > 0) {
            --registry.sessionTokens;
        }
        ++registry.released;
    }
}

} // namespace

const char *graphHoldOwnerName(GraphHoldOwner owner) noexcept {
    switch (owner) {
    case GraphHoldOwner::PublishedHandle:
        return "published-handle";
    case GraphHoldOwner::Session:
        return "session";
    }
    return "unknown";
}

GraphHoldToken::GraphHoldToken(GraphHoldToken &&other) noexcept
    : program_(other.program_), graph_(other.graph_), owner_(other.owner_) {
    other.program_ = nullptr;
    other.graph_   = kInvalidGraphId;
}

GraphHoldToken &GraphHoldToken::operator=(GraphHoldToken &&other) noexcept {
    if (this != &other) {
        reset();
        program_       = other.program_;
        graph_         = other.graph_;
        owner_         = other.owner_;
        other.program_ = nullptr;
        other.graph_   = kInvalidGraphId;
    }
    return *this;
}

GraphHoldToken::~GraphHoldToken() { reset(); }

void GraphHoldToken::reset() noexcept {
    if (program_ == nullptr) {
        return;
    }
    const Program *program     = program_;
    const GraphId graph        = graph_;
    const GraphHoldOwner owner = owner_;
    program_                   = nullptr;
    graph_                     = kInvalidGraphId;
    releaseHeld(program, graph, owner);
}

GraphHoldToken holdGraph(const Program &program, GraphId graph, GraphHoldOwner owner) {
    ASSERT(
        camel::core::mm::graphSpace().isAllocated(const_cast<Program *>(&program)),
        "A graph hold names a Program of the graph space.");
    ensureRootTracer();
    {
        HoldRegistry &registry = holdRegistry();
        std::lock_guard<std::mutex> lock(registry.mutex);
        ++registry.targets[{&program, graph}];
        if constexpr (kReadings) {
            ++registry.tokens;
            if (owner == GraphHoldOwner::PublishedHandle) {
                ++registry.publishedHandleTokens;
            } else {
                ++registry.sessionTokens;
            }
            ++registry.acquired;
        }
    }
    GraphHoldToken token;
    token.program_ = &program;
    token.graph_   = graph;
    token.owner_   = owner;
    return token;
}

void releaseGraph(GraphHoldToken &token) noexcept { token.reset(); }

std::vector<GraphHoldTarget> heldGraphsForRoots() {
    HoldRegistry &registry = holdRegistry();
    std::lock_guard<std::mutex> lock(registry.mutex);
    std::vector<GraphHoldTarget> held;
    held.reserve(registry.targets.size());
    for (const auto &[key, tokens] : registry.targets) {
        held.push_back(
            GraphHoldTarget{
                .program = key.first,
                .graph   = key.second,
                .tokens  = static_cast<uint32_t>(tokens),
            });
    }
    return held;
}

GraphHoldReading graphHoldReading() noexcept {
    GraphHoldReading reading;
    if constexpr (kReadings) {
        HoldRegistry &registry = holdRegistry();
        std::lock_guard<std::mutex> lock(registry.mutex);
        reading.tokens                = registry.tokens;
        reading.targets               = registry.targets.size();
        reading.publishedHandleTokens = registry.publishedHandleTokens;
        reading.sessionTokens         = registry.sessionTokens;
        reading.acquired              = registry.acquired;
        reading.released              = registry.released;
        reading.unknownReleases       = registry.unknownReleases;
    }
    return reading;
}

void printGraphHoldReadings(std::FILE *out) noexcept {
    if constexpr (kReadings) {
        if (out == nullptr) {
            return;
        }
        const GraphHoldReading reading = graphHoldReading();
        std::fprintf(
            out,
            "camel-hold: tokens=%llu targets=%llu published=%llu sessions=%llu acquired=%llu "
            "released=%llu unmatched=%llu\n",
            static_cast<unsigned long long>(reading.tokens),
            static_cast<unsigned long long>(reading.targets),
            static_cast<unsigned long long>(reading.publishedHandleTokens),
            static_cast<unsigned long long>(reading.sessionTokens),
            static_cast<unsigned long long>(reading.acquired),
            static_cast<unsigned long long>(reading.released),
            static_cast<unsigned long long>(reading.unknownReleases));
        std::fflush(out);
    } else {
        (void)out;
    }
}

void debugRunGraphHoldSelfTest(const Program &program, std::ostream &out) {
    (void)program;
    (void)out;
    if constexpr (!kReadings) {
        return;
    }
    ASSERT(
        program.root() != nullptr,
        "The graph hold self-test needs a program with a root graph.");
    const GraphId graph       = program.root()->id();
    const auto tokensOnTarget = [&program, graph]() {
        uint32_t tokens = 0;
        for (const GraphHoldTarget &target : heldGraphsForRoots()) {
            if (target.program == &program && target.graph == graph) {
                tokens = target.tokens;
            }
        }
        return tokens;
    };
    const GraphHoldReading before     = graphHoldReading();
    const size_t targetsBefore        = heldGraphsForRoots().size();
    const uint32_t targetTokensBefore = tokensOnTarget();

    std::vector<GraphHoldToken> published;
    published.reserve(7);
    for (int i = 0; i < 7; ++i) {
        published.push_back(holdGraph(program, graph, GraphHoldOwner::PublishedHandle));
    }
    GraphHoldToken session = holdGraph(program, graph, GraphHoldOwner::Session);

    const GraphHoldReading held = graphHoldReading();
    requireHold(
        held.publishedHandleTokens == before.publishedHandleTokens + 7,
        "seven published-handle tokens were not read as seven");
    requireHold(
        held.sessionTokens == before.sessionTokens + 1,
        "one session token was not read as one");
    requireHold(
        held.tokens == before.tokens + 8,
        "seven published tokens and one session token are not eight");
    requireHold(held.acquired == before.acquired + 8, "a take was not counted");
    requireHold(
        held.released == before.released,
        "a give-back was counted before any token went back");
    requireHold(held.targets == targetsBefore + 1, "the tokens did not make one held target");
    requireHold(
        targetTokensBefore + 8 == tokensOnTarget(),
        "the root enumeration does not carry the eight tokens of one target");

    // A token handed to another holder stays one hold: the move is not a take or a give-back.
    GraphHoldToken extra = holdGraph(program, graph, GraphHoldOwner::PublishedHandle);
    GraphHoldToken moved(std::move(extra));
    requireHold(!extra.held() && moved.held(), "a moved-from token still holds its target");
    releaseGraph(moved);

    for (GraphHoldToken &token : published) {
        releaseGraph(token);
        requireHold(!token.held(), "a token still holds its target after releaseGraph");
    }
    releaseGraph(session);
    requireHold(!session.held(), "the session token still holds its target after releaseGraph");

    const GraphHoldReading after = graphHoldReading();
    requireHold(after.tokens == before.tokens, "the token count did not return to where it was");
    requireHold(
        after.publishedHandleTokens == before.publishedHandleTokens,
        "the published-handle count did not return to where it was");
    requireHold(
        after.sessionTokens == before.sessionTokens,
        "the session count did not return to where it was");
    requireHold(
        after.acquired == before.acquired + 9,
        "the eighth published token was not counted as taken");
    requireHold(
        after.released == before.released + 9,
        "the nine given-back tokens were not counted");
    requireHold(after.targets == targetsBefore, "the target stayed after the last token went back");
    requireHold(
        after.unknownReleases == before.unknownReleases,
        "a give-back matched no target it took");

    out << std::format(
        "GRAPH_HOLD_SELFTEST ok published={} sessions={} tokens={} acquired={} released={} "
        "targets={} unmatched={}\n",
        held.publishedHandleTokens - before.publishedHandleTokens,
        held.sessionTokens - before.sessionTokens,
        held.tokens - before.tokens,
        after.acquired - before.acquired,
        after.released - before.released,
        held.targets - targetsBefore,
        after.unknownReleases - before.unknownReleases);
}

} // namespace camel::runtime