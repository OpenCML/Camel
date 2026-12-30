// Copyright (c) the OpenCML Organization
// SPDX-License-Identifier: MIT

#pragma once

#include "bytecode.h"
#include "camel/core/source/ids.h"
#include "camel/graph/node_kind.h"

#include <unordered_map>

enum class OptimizationStrategyCode : uint32_t {
    None                    = 0x00000000,
    All                     = 0xFFFFFFFF,
    JumpToJumpOptimization  = 1 << 0,
    JumpToNextOptimization  = 1 << 1,
    JumpToRetnOptimization  = 1 << 2,
    JoinCleanupOptimization = 1 << 3
};

struct OptimizationStrategyConfig {
    OptimizationStrategyCode flags = OptimizationStrategyCode::None;

    OptimizationStrategyConfig(OptimizationStrategyCode f) : flags(f) {}
    bool enabled(OptimizationStrategyCode code) const {
        return (static_cast<uint32_t>(flags) & static_cast<uint32_t>(code)) != 0;
    }
};

/// The row sites of the instructions being optimized, by pc: the optimizer moves them with the
/// instructions it moves and drops those of the instructions it removes. A JUMP that carries rows
/// is a place the program runs, not a branch to fold: folding it away -- into its target, into the
/// instruction behind it, or into a RETN -- would lose the rows, so the strategies leave it.
using RowSitesByPc = std::unordered_map<size_t, std::vector<RowSite>>;

inline bool carriesRowSites(const RowSitesByPc *rowSites, size_t pc) {
    if (rowSites == nullptr) {
        return false;
    }
    const auto found = rowSites->find(pc);
    return found != rowSites->end() && !found->second.empty();
}

struct IOptimizeStrategy {
    virtual ~IOptimizeStrategy() = default;
    // Returns the next scan position; std::nullopt if nothing changed.
    virtual std::optional<size_t> apply(
        bytecode_vec_t &codes, size_t curr,
        std::unordered_map<size_t, camel::source::origin_id_t> *pcOrigins,
        std::unordered_map<size_t, camel::runtime::gc_node_ref_t> *pcNodes,
        RowSitesByPc *rowSites)      = 0;
    virtual OpCode triggerOp() const = 0;
};

void moveup(
    bytecode_vec_t &codes, size_t from, size_t to,
    std::unordered_map<size_t, camel::source::origin_id_t> *pcOrigins  = nullptr,
    std::unordered_map<size_t, camel::runtime::gc_node_ref_t> *pcNodes = nullptr,
    RowSitesByPc *rowSites                                             = nullptr);
void redirect(
    bytecode_vec_t &codes, size_t start, int step = -1,
    std::unordered_map<size_t, camel::source::origin_id_t> *pcOrigins  = nullptr,
    std::unordered_map<size_t, camel::runtime::gc_node_ref_t> *pcNodes = nullptr,
    RowSitesByPc *rowSites                                             = nullptr);
void removeop(
    bytecode_vec_t &codes, size_t index,
    std::unordered_map<size_t, camel::source::origin_id_t> *pcOrigins  = nullptr,
    std::unordered_map<size_t, camel::runtime::gc_node_ref_t> *pcNodes = nullptr,
    RowSitesByPc *rowSites                                             = nullptr);
size_t findPrev(bytecode_vec_t &codes, size_t index);
size_t findNext(bytecode_vec_t &codes, size_t index);

inline size_t pickArmDispatchCount(const Bytecode &bc) {
    GUARD(bc.opcode == OpCode::PICK, "Dispatch-arm count query requires a PICK opcode.");
    return bc.withCnt() == 0 ? 2 : (bc.withCnt() + 1);
}

inline bool isPickDispatchJump(bytecode_vec_t &codes, size_t index) {
    if (index >= codes.size() || codes[index].opcode != OpCode::JUMP) {
        return false;
    }
    for (size_t pc = 0; pc < codes.size();) {
        const Bytecode &bc = codes[pc];
        if (bc.opcode == OpCode::PICK) {
            const size_t dispatchBegin = pc + bc.opsize;
            const size_t dispatchEnd   = dispatchBegin + pickArmDispatchCount(bc);
            if (index >= dispatchBegin && index < dispatchEnd) {
                return true;
            }
            if (pc >= index) {
                break;
            }
        }
        pc += bc.opsize;
    }
    return false;
}

/// Whether control at `curr` reaches `next` by falling through: every instruction in between is a
/// chain mark (FORK, JOINCHAIN, ENDCHAIN) or a lock mark (ATOMICLOCK, ATOMICUNLOCK). These are
/// boundaries and nothing else -- at P = 1 they all pass straight through -- and an image carries
/// one only when its compile asked for the fork points, so for every image without them this is the
/// "is the next instruction" test, and for the one image with them it is that test read through the
/// boundaries.
inline bool fallsThroughTo(const bytecode_vec_t &codes, size_t curr, size_t next) {
    if (next <= curr || curr >= codes.size()) {
        return false;
    }
    for (size_t pc = curr + codes[curr].opsize; pc < next; pc += codes[pc].opsize) {
        const OpCode opcode = codes[pc].opcode;
        if (opcode != OpCode::FORK && opcode != OpCode::JOINCHAIN && opcode != OpCode::ENDCHAIN &&
            !isAtomicLockOpcode(opcode)) {
            return false;
        }
    }
    return true;
}

/// The instruction control falls into `index` from, chain marks looked through, for the same
/// reason: "does anything fall into this instruction" has one answer whether a mark stands in
/// between or not, and the image without marks is the one the answer was written for.
/// Returns `index` when nothing precedes the instruction (`findPrev`'s own convention).
inline size_t findPrevThroughChainMarks(bytecode_vec_t &codes, size_t index) {
    size_t prev = findPrev(codes, index);
    while (prev != index &&
           (codes[prev].opcode == OpCode::FORK || codes[prev].opcode == OpCode::JOINCHAIN ||
            codes[prev].opcode == OpCode::ENDCHAIN || isAtomicLockOpcode(codes[prev].opcode))) {
        const size_t before = findPrev(codes, prev);
        if (before == prev) {
            break;
        }
        prev = before;
    }
    return prev;
}

/**
 * If this JUMP's target is another JUMP, fold the chain:
 * remove the skipped middle JUMP so the first JUMP targets the final destination.
 * Example:
 *   JUMP 1 -> JUMP 2 -> JUMP 3
 * Remove JUMP 2 so JUMP 1 jumps straight to JUMP 3's target.
 */
class JumpToJumpStrategy : public IOptimizeStrategy {
  public:
    OpCode triggerOp() const override { return OpCode::JUMP; }

    std::optional<size_t> apply(
        bytecode_vec_t &codes, size_t curr,
        std::unordered_map<size_t, camel::source::origin_id_t> *pcOrigins,
        std::unordered_map<size_t, camel::runtime::gc_node_ref_t> *pcNodes,
        RowSitesByPc *rowSites) override {
        if (isPickDispatchJump(codes, curr)) {
            return std::nullopt;
        }
        Bytecode &bc  = codes[curr];
        size_t next   = bc.fastop[0];
        Bytecode &tbc = codes[next];
        // The middle JUMP runs the rows of its instruction: pointing past it would lose them.
        if (carriesRowSites(rowSites, next)) {
            return std::nullopt;
        }

        // Fold when the target is also a JUMP (not itself: an empty loop stays)
        if (tbc.opcode == OpCode::JUMP && next != curr && tbc.fastop[0] != next) {
            // Point at the second jump's target
            bc.fastop[0] = tbc.fastop[0];

            // The middle JUMP goes only when nothing else reaches it: no other JUMP targets it,
            // it is no dispatch entry, and the instruction before it does not fall through.
            if (isPickDispatchJump(codes, next)) {
                return curr;
            }
            for (size_t j = 0; j < codes.size(); j += codes[j].opsize) {
                if (codes[j].opcode == OpCode::JUMP && static_cast<size_t>(codes[j].fastop[0]) == next) {
                    return curr;
                }
            }
            const size_t prev = findPrev(codes, next);
            if (prev != next && codes[prev].opcode != OpCode::JUMP &&
                codes[prev].opcode != OpCode::TAIL && codes[prev].opcode != OpCode::RETN) {
                return curr;
            }
            removeop(codes, next, pcOrigins, pcNodes, rowSites);
            redirect(codes, next, -1, pcOrigins, pcNodes, rowSites);

            return next < curr ? curr - 1 : curr;
        }

        return std::nullopt;
    }
};

/**
 * If this JUMP targets the next instruction, remove the redundant JUMP.
 */
class JumpToNextStrategy : public IOptimizeStrategy {
  public:
    OpCode triggerOp() const override { return OpCode::JUMP; }

    std::optional<size_t> apply(
        bytecode_vec_t &codes, size_t curr,
        std::unordered_map<size_t, camel::source::origin_id_t> *pcOrigins,
        std::unordered_map<size_t, camel::runtime::gc_node_ref_t> *pcNodes,
        RowSitesByPc *rowSites) override {
        if (isPickDispatchJump(codes, curr)) {
            return std::nullopt;
        }
        Bytecode &bc = codes[curr];
        size_t next  = bc.fastop[0];
        // A JUMP that runs rows is not redundant: falling through would skip them.
        if (carriesRowSites(rowSites, curr)) {
            return std::nullopt;
        }

        // Target is fall-through; the JUMP is redundant. A chain mark before the target is fallen
        // through the same way the jump falls on it: the jump is removed all the same, and an
        // image without chain marks is unaffected.
        if (fallsThroughTo(codes, curr, next)) {
            removeop(codes, curr, pcOrigins, pcNodes, rowSites);
            redirect(codes, curr, -1, pcOrigins, pcNodes, rowSites);

            return curr;
        }

        return std::nullopt;
    }
};

/**
 * If this JUMP targets a RETN, copy RETN to the JUMP site to avoid an extra branch.
 */
class JumpToRetnStrategy : public IOptimizeStrategy {
  public:
    OpCode triggerOp() const override { return OpCode::JUMP; }

    std::optional<size_t> apply(
        bytecode_vec_t &codes, size_t curr,
        std::unordered_map<size_t, camel::source::origin_id_t> *pcOrigins,
        std::unordered_map<size_t, camel::runtime::gc_node_ref_t> *pcNodes,
        RowSitesByPc *rowSites) override {
        if (isPickDispatchJump(codes, curr)) {
            return std::nullopt;
        }
        Bytecode &bc = codes[curr];
        size_t next  = bc.fastop[0];
        if (next >= codes.size())
            return std::nullopt;
        Bytecode &tbc = codes[next];
        // A JUMP that runs rows answers before it branches: returning from its place would skip
        // them, so it stays a jump.
        if (carriesRowSites(rowSites, curr)) {
            return std::nullopt;
        }

        // JUMP to RETN: replace with RETN in place
        if (tbc.opcode == OpCode::RETN) {
            bc = tbc; // Overwrite current insn with RETN
            // Resume scan at the following instruction
            return curr + 1;
        }

        return std::nullopt;
    }
};

/**
 * Clean up JUMPs that target a JOIN so useless branches before JOIN are removed.
 * If no JUMPs target the JOIN anymore, drop the JOIN itself.
 */
class JoinCleanupStrategy : public IOptimizeStrategy {
  public:
    OpCode triggerOp() const override { return OpCode::JOIN; }

    std::optional<size_t> apply(
        bytecode_vec_t &codes, size_t curr,
        std::unordered_map<size_t, camel::source::origin_id_t> *pcOrigins,
        std::unordered_map<size_t, camel::runtime::gc_node_ref_t> *pcNodes,
        RowSitesByPc *rowSites) override {
        Bytecode &bc = codes[curr];
        if (bc.opcode != OpCode::JOIN)
            return std::nullopt;

        bool hasJumpToSelf = false;

        // Scan all JUMPs that target this JOIN
        for (size_t j = 0; j < codes.size(); j += codes[j].opsize) {
            Bytecode &nbc = codes[j];
            if (nbc.opcode != OpCode::JUMP)
                continue;

            size_t next = nbc.fastop[0];
            if (next == curr) {
                // JUMP targets this JOIN: check whether the previous insn is TAIL or RETN
                size_t prev   = findPrevThroughChainMarks(codes, j);
                Bytecode &pbc = codes[prev];

                // After TAIL/RETN this JUMP is unreachable; remove it
                if (pbc.opcode == OpCode::TAIL || pbc.opcode == OpCode::RETN) {
                    removeop(codes, j, pcOrigins, pcNodes, rowSites);
                    redirect(codes, j, -1, pcOrigins, pcNodes, rowSites);

                    // Rescan from just before the JOIN after the edit
                    return curr - 1;
                } else {
                    // At least one live edge into JOIN; cannot delete JOIN yet
                    hasJumpToSelf = true;
                }
            }
        }

        // No JUMP targets this JOIN and nothing falls through into it (every arm returned):
        // it is unreachable. A JOIN reached by fall-through still writes the branch's value.
        const size_t prev = findPrevThroughChainMarks(codes, curr);
        const bool fallsThrough =
            prev == curr || !(codes[prev].opcode == OpCode::TAIL ||
                              codes[prev].opcode == OpCode::RETN ||
                              codes[prev].opcode == OpCode::JUMP);
        if (!hasJumpToSelf && !fallsThrough) {
            // A JOIN spans several slots: targets after it move back by all of them.
            const int size = static_cast<int>(bc.opsize);
            removeop(codes, curr, pcOrigins, pcNodes, rowSites);
            redirect(codes, curr, -size, pcOrigins, pcNodes, rowSites);

            // Keep the trailing RETN intact. Optimization runs on one
            // graph-local bytecode chunk before cross-graph linking, so RETN is
            // still the boundary that prevents fallthrough into the next graph.
            return curr;
        }

        return std::nullopt;
    }
};

// Global strategy registry (lazily initialized)
const std::unordered_map<OptimizationStrategyCode, std::unique_ptr<IOptimizeStrategy>> &
getGlobalOptimizationStrategyRegistry();

class BytecodeOptimizer {
  public:
    explicit BytecodeOptimizer(const OptimizationStrategyCode flags) {
        OptimizationStrategyConfig cfg(flags);
        for (auto &[code, strategy] : getGlobalOptimizationStrategyRegistry()) {
            if (cfg.enabled(code)) {
                strategies.push_back(strategy.get());
            }
        }
    }

    void optimize(
        bytecode_vec_t &codes, size_t start = 0,
        std::unordered_map<size_t, camel::source::origin_id_t> *pcOrigins  = nullptr,
        std::unordered_map<size_t, camel::runtime::gc_node_ref_t> *pcNodes = nullptr,
        RowSitesByPc *rowSites                                             = nullptr) {
        for (size_t curr = start; curr < codes.size();) {
            std::optional<size_t> restartPos;

            for (auto *s : strategies) {
                auto trigOp = s->triggerOp();
                if (codes[curr].opcode != trigOp)
                    continue;
                if (auto res = s->apply(codes, curr, pcOrigins, pcNodes, rowSites)) {
                    restartPos = res;
                    break;
                }
            }

            if (restartPos)
                curr = *restartPos;
            else if (curr < codes.size())
                curr += codes[curr].opsize;
            else
                break;
        }
    }

  private:
    std::vector<IOptimizeStrategy *> strategies;
};
