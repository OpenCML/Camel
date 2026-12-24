// Copyright (c) the OpenCML Organization
// SPDX-License-Identifier: MIT

#include "bcdump.h"

#include "camel/execute/pass/registration.h"
#include "camel/runtime/reachable.h"
#include "compile.h"
#include "hosted.h"
#include "version_state.h"

#include <algorithm>
#include <format>
#include <optional>
#include <string>
#include <unordered_map>
#include <vector>

const camel::runtime::Program *
BytecodeDumpPass::apply(const camel::runtime::Program *program, std::ostream &os) {
    auto *graph = program->root();
    std::vector<camel::runtime::GCGraph *> allGraphs =
        camel::runtime::collectReachableGraphs(*program, graph);

    os << "[index] opcode (opsize) [self] | [fastops] | <with> (norm) | extra\n";

    for (auto *g : allGraphs) {
        auto bytecodes = compile(context_, *program, g, kCompileStrategy);

        os << g->mangledName() << ":\n";

        int maxwidth = computeWidth(bytecodes.size());

        for (size_t i = 0; i < bytecodes.size();) {
            os << "  [" << formatIndex(i, maxwidth) << "] ";
            os << opCodeToString(bytecodes[i], context_) << "\n";
            i += bytecodes[i].opsize;
        }

        os << std::format("  [used: {}, allocated: {}]\n", bytecodes.size(), bytecodes.capacity());
    }

    return program;
}

const camel::runtime::Program *
LinkedBytecodeDumpPass::apply(const camel::runtime::Program *program, std::ostream &os) {
    auto *graph = program->root();
    auto linked = compileAndLink(context_, *program, graph, kCompileStrategy);

    os << "[index] opcode (opsize) [self] | [fastops] | <with> (norm) | extra\n";

    int maxwidth = computeWidth(linked.codes.size());

    for (const auto &[offset, length, runtimeGraph] : linked.graphs) {
        GUARD(runtimeGraph != nullptr, "Linked bytecode entry is missing runtime graph metadata.");
        os << runtimeGraph->mangledName() << ":\n";
        for (size_t i = offset; i < offset + length;) {
            os << "  [" << formatIndex(i, maxwidth) << "] ";
            os << opCodeToString(linked.codes[i], context_) << "\n";
            i += linked.codes[i].opsize;
        }
    }

    return program;
}

namespace {

/// One instruction as text, with every pc it names replaced by the instruction it lands on: two
/// images of the same program put their instructions at different addresses, and the comparison is
/// about the instructions, not about the addresses.
std::string renderForMirror(
    const Bytecode &bc, const std::unordered_map<size_t, size_t> &ordinalOfPc,
    const std::unordered_map<size_t, std::string> &graphOfPc) {
    std::string named;
    if (hasJumpTarget(bc.opcode)) {
        const size_t target = getJumpTargetPc(&bc);
        if (const auto it = ordinalOfPc.find(target); it != ordinalOfPc.end()) {
            named = std::format("-> #{}", it->second);
        } else {
            named = std::format("-> #unreached({})", target);
        }
    } else if (bc.opcode == OpCode::FUNC || bc.opcode == OpCode::TAIL) {
        // By the graph it calls, not by the address of its bytecode in this image: the two images
        // put the same graphs at different addresses and that is not a difference.
        const auto *callee = getFuncExtraRuntimeGraph(&bc);
        named = callee != nullptr ? std::format("-> {}", callee->mangledName()) : "-> no graph";
    } else {
        named = std::format("[{}, {}]", bc.fastop[0], bc.fastop[1]);
    }
    return std::format("{} {} r{} {}", to_string(bc.opcode), bc.opsize, bc.result, named);
}

/// The instructions a mirror comparison takes out of the parallel scheduler's image: the chain
/// instructions and the lock pair are what it is supposed to have and std::fvm's image is not. An
/// LBEG's cut flag is not rendered either, so the two LBEGs compare as the same instruction.
bool isMirrorOnlyInstruction(OpCode opcode) {
    return opcode == OpCode::FORK || opcode == OpCode::JOINCHAIN || opcode == OpCode::ENDCHAIN ||
           isAtomicLockOpcode(opcode);
}

/// The instructions of one image, per graph, and the tables the rendering above reads. `leaveOut`
/// says the image is the one that carries chain instructions and they are to be left out of both
/// the comparison and the numbering: a pc that names one stands for the instruction after it, which
/// is the instruction the same place holds in the image without them.
struct ImageText {
    std::unordered_map<size_t, size_t> ordinalOfPc;
    std::unordered_map<size_t, std::string> graphOfPc;
    std::vector<std::string> names;
    std::vector<std::vector<std::string>> graphs;
    std::vector<size_t> forks, joins, endchains, locks, unlocks;
};

ImageText
renderImage(const bytecode_vec_t &codes, std::span<const BytecodeIndex> spans, bool leaveOut) {
    ImageText text;
    for (const auto &span : spans) {
        if (span.runtimeGraph == nullptr) {
            continue;
        }
        const std::string name = span.runtimeGraph->mangledName();
        std::vector<size_t> kept;
        size_t forks = 0, joins = 0, endchains = 0, locks = 0, unlocks = 0;
        for (size_t pc = span.offset; pc < span.offset + span.length; pc += codes[pc].opsize) {
            text.graphOfPc.emplace(pc, name);
            if (leaveOut && isMirrorOnlyInstruction(codes[pc].opcode)) {
                forks += codes[pc].opcode == OpCode::FORK ? 1 : 0;
                joins += codes[pc].opcode == OpCode::JOINCHAIN ? 1 : 0;
                endchains += codes[pc].opcode == OpCode::ENDCHAIN ? 1 : 0;
                locks += codes[pc].opcode == OpCode::ATOMICLOCK ? 1 : 0;
                unlocks += codes[pc].opcode == OpCode::ATOMICUNLOCK ? 1 : 0;
                continue;
            }
            text.ordinalOfPc.emplace(pc, kept.size());
            kept.push_back(pc);
        }
        // A pc that names a left-out chain instruction resolves to the instruction after it.
        for (size_t pc = span.offset; pc < span.offset + span.length; pc += codes[pc].opsize) {
            if (text.ordinalOfPc.find(pc) != text.ordinalOfPc.end()) {
                continue;
            }
            const auto next = std::lower_bound(kept.begin(), kept.end(), pc);
            if (next != kept.end()) {
                text.ordinalOfPc.emplace(pc, static_cast<size_t>(next - kept.begin()));
            }
        }
        std::vector<std::string> lines;
        lines.reserve(kept.size());
        for (const size_t pc : kept) {
            lines.push_back(renderForMirror(codes[pc], text.ordinalOfPc, text.graphOfPc));
        }
        text.names.push_back(name);
        text.graphs.push_back(std::move(lines));
        text.forks.push_back(forks);
        text.joins.push_back(joins);
        text.endchains.push_back(endchains);
        text.locks.push_back(locks);
        text.unlocks.push_back(unlocks);
    }
    return text;
}

/// The graph of the program the two images were compiled from, by the name both dumps print.
const camel::runtime::GCGraph *
findGraphByName(std::span<camel::runtime::GCGraph *const> graphs, std::string_view name) {
    for (const auto *graph : graphs) {
        if (graph != nullptr && graph->mangledName() == name) {
            return graph;
        }
    }
    return nullptr;
}

/// The call, loop and each facts of every chain of a graph, and the chain whose head each FORK
/// stands at. A test reads this to say where a chain is emitted from, not how many FORKs there are.
std::string refList(const std::vector<camel::runtime::gc_node_ref_t> &refs) {
    std::string out;
    for (const auto ref : refs) {
        if (!out.empty())
            out += ',';
        out += std::to_string(ref);
    }
    return out;
}

std::unordered_map<camel::runtime::gc_node_ref_t, uint32_t>
chainOfItemNode(const camel::runtime::ExecPlan &plan) {
    std::unordered_map<camel::runtime::gc_node_ref_t, uint32_t> chainOf;
    for (const auto &region : plan.regions) {
        for (uint32_t c = 0; c < region.chainCount; ++c) {
            const uint32_t column = region.chainBegin + c;
            for (uint32_t k = plan.regionChainStarts[column];
                 k < plan.regionChainStarts[column + 1];
                 ++k) {
                const auto ref = plan.items[plan.regionChains[k]].node;
                if (ref != camel::runtime::kInvalidNodeRef)
                    chainOf[ref] = column;
            }
        }
    }
    return chainOf;
}

void printChainFacts(
    const camel::runtime::Program &program, const camel::runtime::GCGraph &graph,
    const camel::runtime::ExecPlan &plan, std::ostream &os) {
    if (!plan.regionsBuilt)
        return;
    std::unordered_map<camel::runtime::gc_node_ref_t, camel::runtime::ExecPlan::ExecItemKind>
        itemKindOf;
    for (const auto &item : plan.items) {
        if (item.node != camel::runtime::kInvalidNodeRef)
            itemKindOf[item.node] = item.kind;
    }
    for (const auto &region : plan.regions) {
        for (uint32_t c = 0; c < region.chainCount; ++c) {
            const uint32_t column = region.chainBegin + c;
            std::vector<camel::runtime::gc_node_ref_t> nodes, calls, marks, natives, loops, eaches;
            std::string callees;
            for (uint32_t p = plan.regionChainHeadPlaces[column];
                 p < plan.regionChainAfterPlaces[column];
                 ++p) {
                const auto ref = plan.topo[p];
                nodes.push_back(ref);
                if (const auto it = itemKindOf.find(ref); it != itemKindOf.end()) {
                    using Kind = camel::runtime::ExecPlan::ExecItemKind;
                    if (it->second == Kind::Call) {
                        calls.push_back(ref);
                        const auto *callee =
                            program.calleeOf(program.tableForGraph(graph), graph, ref);
                        if (!callees.empty())
                            callees += ';';
                        callees += callee != nullptr ? callee->mangledName() : "?";
                    } else if (it->second == Kind::Mark) {
                        marks.push_back(ref);
                    } else if (it->second == Kind::NativeCall) {
                        natives.push_back(ref);
                    }
                }
                const auto *node = graph.node(ref);
                if (node != nullptr) {
                    if (static_cast<int>(node->kind) == 15)
                        loops.push_back(ref);
                    if (static_cast<int>(node->kind) == 16)
                        eaches.push_back(ref);
                }
            }
            os << std::format(
                "MIRROR chain graph={} column={} nodes={} calls={} callees={} marks={} natives={} "
                "loops={} eaches={}\n",
                graph.mangledName(),
                column,
                refList(nodes),
                refList(calls),
                callees,
                refList(marks),
                refList(natives),
                refList(loops),
                refList(eaches));
        }
    }
}

void printForkFacts(
    const camel::runtime::Program &program, FastVMHostImage &hostImage,
    const camel::runtime::GCGraph &graph, const camel::runtime::ExecPlan &plan,
    const BytecodeIndex &span, std::ostream &os) {
    if (!plan.regionsBuilt)
        return;
    std::unordered_map<camel::runtime::gc_node_ref_t, uint32_t> chainOf;
    for (const auto &region : plan.regions) {
        for (uint32_t c = 0; c < region.chainCount; ++c) {
            const uint32_t column = region.chainBegin + c;
            for (uint32_t p = plan.regionChainHeadPlaces[column];
                 p < plan.regionChainAfterPlaces[column];
                 ++p) {
                if (plan.topo[p] != camel::runtime::kInvalidNodeRef)
                    chainOf[plan.topo[p]] = column;
            }
        }
    }
    const auto &codes = hostImage.codes();
    for (size_t pc = span.offset; pc < span.offset + span.length; pc += codes[pc].opsize) {
        if (codes[pc].opcode != OpCode::FORK)
            continue;
        uint32_t head                          = camel::runtime::ExecPlan::kNoChain;
        uint32_t targetHead                    = 0;
        camel::runtime::gc_node_ref_t nextNode = camel::runtime::kInvalidNodeRef;
        size_t local                           = 0;
        bool entryFound                        = false;
        if (const auto *entry = hostImage.compileEntryAtPc(&graph, pc); entry != nullptr) {
            entryFound = true;
            local      = pc - entry->countedEntryPc;
            auto next  = entry->faultNodeAtPc.end();
            for (auto it = entry->faultNodeAtPc.begin(); it != entry->faultNodeAtPc.end(); ++it) {
                if (it->first >= local &&
                    (next == entry->faultNodeAtPc.end() || it->first < next->first)) {
                    next = it;
                }
            }
            if (next != entry->faultNodeAtPc.end()) {
                nextNode = next->second;
                if (const auto it = chainOf.find(nextNode); it != chainOf.end()) {
                    head = it->second;
                }
            }
        }
        targetHead = static_cast<uint32_t>(codes[pc].fastop[0]);
        os << std::format(
            "MIRROR fork graph={} head={} target={}\n",
            graph.mangledName(),
            head == camel::runtime::ExecPlan::kNoChain ? std::string("?") : std::to_string(head),
            static_cast<long long>(codes[pc].result) - 1);
        os << std::format(
            "MIRROR forkdebug graph={} pc={} local={} entry={} next={} targethead={}\n",
            graph.mangledName(),
            pc,
            local,
            entryFound,
            nextNode,
            targetHead);
    }
}

} // namespace

const camel::runtime::Program *
ForkMirrorPass::apply(const camel::runtime::Program *program, std::ostream &os) {
    auto *root = program->root();
    std::vector<camel::runtime::GCGraph *> reachable =
        camel::runtime::collectReachableGraphs(*program, root);

    // The image std::fvm compiles: the one strategy, no fork points asked for.
    auto fvmImage       = compileAndLink(context_, *program, root, kCompileStrategy);
    const ImageText fvm = renderImage(fvmImage.codes, fvmImage.graphs, false);

    // The image the parallel scheduler compiles: the host image is built from exactly this request.
    FastVMHostImage hostImage;
    hostImage.build(context_, *program, reachable);
    const ImageText prl = renderImage(hostImage.codes(), hostImage.graphs(), true);

    // What the three instructions are numbered, read from this build: the dispatch table is indexed
    // by that number, so a number that moved is a handler that moved.
    os << std::format(
        "MIRROR numbering LEN={} FORK={} JOINCHAIN={} ENDCHAIN={} ATOMICLOCK={} "
        "ATOMICUNLOCK={}\n",
        static_cast<int>(OpCode::LEN),
        static_cast<int>(OpCode::FORK),
        static_cast<int>(OpCode::JOINCHAIN),
        static_cast<int>(OpCode::ENDCHAIN),
        static_cast<int>(OpCode::ATOMICLOCK),
        static_cast<int>(OpCode::ATOMICUNLOCK));

    std::unordered_map<std::string, size_t> prlIndexOf;
    for (size_t i = 0; i < prl.names.size(); ++i) {
        prlIndexOf[prl.names[i]] = i;
    }

    size_t graphsCompared = 0, chainsTwo = 0, chainsMore = 0, forkPoints = 0;
    size_t lockTotal = 0, unlockTotal = 0;
    bool allOk = true;
    for (size_t g = 0; g < fvm.names.size(); ++g) {
        const std::string &name = fvm.names[g];
        const auto &fvmLines    = fvm.graphs[g];
        const auto it           = prlIndexOf.find(name);
        if (it == prlIndexOf.end()) {
            os << std::format(
                "MIRROR graph={} missing from the parallel scheduler's image\n",
                name);
            allOk = false;
            continue;
        }
        const auto &prlLines       = prl.graphs[it->second];
        const size_t forkCount     = prl.forks[it->second];
        const size_t joinCount     = prl.joins[it->second];
        const size_t endchainCount = prl.endchains[it->second];
        const size_t lockCount     = prl.locks[it->second];
        const size_t unlockCount   = prl.unlocks[it->second];
        lockTotal += lockCount;
        unlockTotal += unlockCount;

        // How the plan cut this graph into chains: a region with two chains is one fork point, and
        // the instructions above stand at its boundaries.
        size_t two = 0, more = 0;
        if (const auto *graph = findGraphByName(reachable, name); graph != nullptr) {
            const auto heldPlan = graph->execPlan();
            const auto &plan    = *heldPlan;
            if (plan.regionsBuilt) {
                for (const auto &region : plan.regions) {
                    if (region.chainCount == 2) {
                        ++two;
                    } else if (region.chainCount > 2) {
                        ++more;
                    }
                }
                printChainFacts(*program, *graph, plan, os);
            }
        }
        chainsTwo += two;
        chainsMore += more;
        forkPoints += two + more;

        bool ok = prlLines == fvmLines;
        allOk   = allOk && ok;
        ++graphsCompared;
        os << std::format(
            "MIRROR graph={} fvm={} prl={} dropped=fork:{} joinchain:{} endchain:{} "
            "atomiclock:{} atomicunlock:{} chains2={} chains3plus={} ok={}\n",
            name,
            fvmLines.size(),
            prlLines.size(),
            forkCount,
            joinCount,
            endchainCount,
            lockCount,
            unlockCount,
            two,
            more,
            ok ? "yes" : "no");
        if (!ok) {
            const size_t limit = std::min(fvmLines.size(), prlLines.size());
            size_t shown       = 0;
            for (size_t i = 0; i < limit && shown < 8; ++i) {
                if (fvmLines[i] != prlLines[i]) {
                    os << std::format(
                        "MIRROR diff graph={} at={}\n  fvm {}\n  prl {}\n",
                        name,
                        i,
                        fvmLines[i],
                        prlLines[i]);
                    ++shown;
                }
            }
            if (fvmLines.size() != prlLines.size()) {
                os << std::format(
                    "MIRROR diff graph={} length fvm={} prl={}\n",
                    name,
                    fvmLines.size(),
                    prlLines.size());
            }
            // The whole of both sequences, so the two images can be read side by side.
            for (size_t i = 0; i < fvmLines.size(); ++i) {
                os << std::format("MIRROR fvmline {} {}\n", i, fvmLines[i]);
            }
            for (size_t i = 0; i < prlLines.size(); ++i) {
                os << std::format("MIRROR prlline {} {}\n", i, prlLines[i]);
            }
        }
    }

    for (const auto &span : hostImage.graphs()) {
        if (span.runtimeGraph == nullptr)
            continue;
        const auto heldPlan = span.runtimeGraph->execPlan();
        if (heldPlan != nullptr && heldPlan->regionsBuilt) {
            printForkFacts(*program, hostImage, *span.runtimeGraph, *heldPlan, span, os);
        }
    }

    os << std::format(
        "MIRROR summary graphs={} chains2={} chains3plus={} forkpoints={} locks={} "
        "unlocks={} ok={}\n",
        graphsCompared,
        chainsTwo,
        chainsMore,
        forkPoints,
        lockTotal,
        unlockTotal,
        allOk ? "yes" : "no");
    return program;
}

using camel::execute::makePass;

CAMEL_PASS_KERNEL(bytecodeDumpKernel, "std:fvm::bytecode", makePass<BytecodeDumpPass>());
CAMEL_PASS_KERNEL(
    linkedBytecodeDumpKernel, "std:fvm::linked_bytecode", makePass<LinkedBytecodeDumpPass>());
// The mirror is a test-only pass: it reads one program's two images and says whether they agree, so
// it is named on the command line of a test and is not one of the passes a module offers.
CAMEL_PASS_KERNEL(forkMirrorKernel, "test:fork_mirror", makePass<ForkMirrorPass>());
