// Copyright (c) the OpenCML Organization
// SPDX-License-Identifier: MIT

#pragma once

#include "bytecode.h"
#include "camel/core/context/context_fwd.h"
#include "camel/core/source/ids.h"
#include "camel/runtime/graph.h"
#include "optimize.h"
#include <functional>
#include <optional>
#include <span>
#include <string_view>

namespace ctx = camel::core::context;

struct CompileStrategy {
    bool enableTailCallDetection = true;
    bool enableInlineOperators   = false;
    bool enableInlineArrayOperators = true;

    /// Whether the image is to carry the chain instructions (bytecode.h: FORK, JOINCHAIN,
    /// ENDCHAIN), the LBEG cut flag, and the lock pair of a `do atomic` round. A fork point is a
    /// question only a scheduler with idle threads has an answer for: `std::fvm` and `std::jit`
    /// leave it off and run the graph as it is written, and the parallel scheduler's image
    /// (hosted.cpp) is the one request that sets it. The flags and locks are read only by the
    /// parallel scheduler's interpreter; without this request an image is the one the sequential
    /// back ends run.
    bool emitForkPoints = false;

    /// Mark each `arrivesLater` OPER with the wait flag its interpreter may stop on. Only the
    /// single-threaded parallel image asks for it (P = 1): a threaded host and a sequential back
    /// end keep the blocking kernel, and the old walkers never dispatch the bytecode loop at all.
    /// The flag is a per-opcode byte in the header, not a new opcode or a mirror-image difference.
    bool emitWaits = false;

    // optimization strategies to apply
    OptimizationStrategyCode optimizationStrategies = OptimizationStrategyCode::None;
    /// The pass this compile is done for, so a refusal it raises says who refused: a refusal that
    /// names another pass is a reading that sends the next person to the wrong file.
    std::string_view passName;
};

/// The one compile strategy. Every caller of the compiler asks the same questions, so that a graph
/// runs the same bytecode whichever scheduler reaches it: `std::fvm` and `std::jit` (fastvm.cpp),
/// the parallel scheduler's host image (hosted.cpp), and the dump pass in this directory
/// (bcdump.cpp). The three JIT dump passes (jit/dump/) still write these three fields themselves;
/// folding them in belongs to that file group's change, not this one. A field that differs per
/// caller is a claim about the image, not a preference: the page that wants one
/// (`prl-single-path-spec`, P3) says so before it is added here, and a caller that only needs to
/// say who is asking uses compileStrategyNamed below.
inline constexpr CompileStrategy kCompileStrategy{
    .enableTailCallDetection = true,
    .enableInlineOperators   = true,
    .optimizationStrategies  = OptimizationStrategyCode::All,
};

/// The one strategy, carrying the name of the pass that asks for the compile: `passName` is what a
/// refusal raised inside the compiler names (see the field's comment above), and it is the only
/// thing a caller is allowed to change.
inline CompileStrategy compileStrategyNamed(std::string_view passName) {
    CompileStrategy strategy = kCompileStrategy;
    strategy.passName        = passName;
    return strategy;
}

struct BytecodeIndex {
    size_t offset;
    size_t length;
    camel::runtime::GCGraph *runtimeGraph;
};

/// Where one loop's three events sit in the image (bytecode.h: LBEG, LTST, LEND), by the loop's
/// position in the plan. Graph-relative when `compile()` fills it; the linker adds the base.
struct LoopPc {
    uint32_t loopPosition = 0; // the loop's index in ExecPlan::loops
    size_t beginPc        = 0; // the LBEG itself: where a producer's run starts
    size_t roundStartPc   = 0; // first instruction of a round (the pc after LBEG)
    size_t lendPc         = 0; // the LEND itself
    size_t afterLendPc    = 0; // the instruction after LEND: where a finished round returns
};

struct LinkedBytecodeResult {
    bytecode_vec_t codes;
    std::vector<BytecodeIndex> graphs;
    std::unordered_map<camel::runtime::GCGraph *, size_t> offsetMap;
    std::unordered_map<camel::runtime::GCGraph *, std::vector<LoopPc>> loopPcs;
    /// The image's row sites by absolute pc, and the flat sites they name. `pcRowSites` is sized
    /// to the extent this compile linked (`baseOffset` onward filled, earlier pcs left empty).
    std::vector<PcRowSites> pcRowSites;
    std::vector<RowSite> rowSites;
};

bytecode_vec_t compile(
    const ctx::context_ptr_t &ctx, const camel::runtime::Program &program,
    camel::runtime::GCGraph *graph, const CompileStrategy &opt = {},
    std::unordered_map<size_t, camel::source::origin_id_t> *localPcOrigins  = nullptr,
    std::unordered_map<size_t, camel::runtime::gc_node_ref_t> *localPcNodes = nullptr,
    std::vector<LoopPc> *localLoopPcs = nullptr, std::vector<PcRowSites> *localPcRowSites = nullptr,
    std::vector<RowSite> *localRowSites = nullptr);

/// `image`: the code image whose instruction origins the compile publishes into the context's
/// debug map (DebugMap::setPcOrigins), one range per graph with the rows of the graph's bytecode
/// in it. kInvalidCodeImageId publishes nothing, which is what a dump pass wants: it compiles
/// bytecode it never runs and holds no image of its own.
LinkedBytecodeResult compileAndLink(
    ctx::context_ptr_t ctx, const camel::runtime::Program &program, camel::runtime::GCGraph *entry,
    const CompileStrategy &opt,
    camel::source::code_image_id_t image = camel::source::kInvalidCodeImageId);

/// The entry pc of a graph that already has bytecode, if it does.
using KnownEntryPc = std::function<std::optional<size_t>(camel::runtime::GCGraph *)>;

/**
 * Compiles the graphs reachable from `entry` that `known` (graph -> entry pc) has no pc for,
 * as bytecode placed at `baseOffset` onward, and links it: direct calls and tail calls reach both
 * the new graphs and the known ones. The result's offsets are absolute; its offsetMap holds the
 * new graphs only. This is how graphs created while the program runs (a gradient built at run
 * time) join the bytecode compiled at startup. `image` is as above: with kInvalidCodeImageId the
 * compile publishes no rows (a probe compile that only measures, or a compile into an image that
 * publishes none).
 */
LinkedBytecodeResult compileAndLinkFrom(
    ctx::context_ptr_t ctx, const camel::runtime::Program &program, camel::runtime::GCGraph *entry,
    const CompileStrategy &opt, const KnownEntryPc &known, size_t baseOffset,
    camel::source::code_image_id_t image = camel::source::kInvalidCodeImageId);

/**
 * The same for exactly the graphs listed (in that order), whatever else they reach: for a host
 * that runs only some of the graphs of a program as bytecode (the parallel scheduler). Every
 * graph a listed graph calls directly must be listed too or have a pc in `known`.
 */
LinkedBytecodeResult compileAndLinkGraphs(
    ctx::context_ptr_t ctx, const camel::runtime::Program &program,
    std::span<camel::runtime::GCGraph *const> graphs, const CompileStrategy &opt,
    const KnownEntryPc &known, size_t baseOffset,
    camel::source::code_image_id_t image = camel::source::kInvalidCodeImageId);

std::string opCodeToString(const Bytecode &bc, const ctx::context_ptr_t &context);
