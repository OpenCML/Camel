// Copyright (c) the OpenCML Organization
// SPDX-License-Identifier: MIT

#include "optimize.h"

namespace {

void shiftPcOrigins(
    std::unordered_map<size_t, camel::source::origin_id_t> *pcOrigins, size_t start, int step) {
    if (!pcOrigins || step == 0) {
        return;
    }
    std::unordered_map<size_t, camel::source::origin_id_t> updated;
    updated.reserve(pcOrigins->size());
    for (const auto &[pc, origin] : *pcOrigins) {
        size_t mapped = pc;
        if (pc > start) {
            mapped = static_cast<size_t>(static_cast<int64_t>(pc) + step);
        }
        updated[mapped] = origin;
    }
    *pcOrigins = std::move(updated);
}

void erasePcOrigins(
    std::unordered_map<size_t, camel::source::origin_id_t> *pcOrigins, size_t start, size_t len) {
    if (!pcOrigins || len == 0) {
        return;
    }
    std::unordered_map<size_t, camel::source::origin_id_t> kept;
    kept.reserve(pcOrigins->size());
    for (const auto &[pc, origin] : *pcOrigins) {
        if (pc < start || pc >= start + len) {
            kept[pc] = origin;
        }
    }
    *pcOrigins = std::move(kept);
}

void shiftPcNodes(
    std::unordered_map<size_t, camel::runtime::gc_node_ref_t> *pcNodes, size_t start, int step) {
    if (!pcNodes || step == 0) {
        return;
    }
    std::unordered_map<size_t, camel::runtime::gc_node_ref_t> updated;
    updated.reserve(pcNodes->size());
    for (const auto &[pc, node] : *pcNodes) {
        size_t mapped = pc;
        if (pc > start) {
            mapped = static_cast<size_t>(static_cast<int64_t>(pc) + step);
        }
        updated[mapped] = node;
    }
    *pcNodes = std::move(updated);
}

void erasePcNodes(
    std::unordered_map<size_t, camel::runtime::gc_node_ref_t> *pcNodes, size_t start, size_t len) {
    if (!pcNodes || len == 0) {
        return;
    }
    std::unordered_map<size_t, camel::runtime::gc_node_ref_t> kept;
    kept.reserve(pcNodes->size());
    for (const auto &[pc, node] : *pcNodes) {
        if (pc < start || pc >= start + len) {
            kept[pc] = node;
        }
    }
    *pcNodes = std::move(kept);
}

void shiftRowSites(RowSitesByPc *rowSites, size_t start, int step) {
    if (!rowSites || step == 0) {
        return;
    }
    RowSitesByPc updated;
    updated.reserve(rowSites->size());
    for (const auto &[pc, sites] : *rowSites) {
        size_t mapped = pc;
        if (pc > start) {
            mapped = static_cast<size_t>(static_cast<int64_t>(pc) + step);
        }
        updated[mapped] = sites;
    }
    *rowSites = std::move(updated);
}

void eraseRowSites(RowSitesByPc *rowSites, size_t start, size_t len) {
    if (!rowSites || len == 0) {
        return;
    }
    RowSitesByPc kept;
    for (const auto &[pc, sites] : *rowSites) {
        if (pc < start || pc >= start + len) {
            kept[pc] = sites;
        }
    }
    *rowSites = std::move(kept);
}

} // namespace

void moveup(
    bytecode_vec_t &codes, size_t from, size_t to,
    std::unordered_map<size_t, camel::source::origin_id_t> *pcOrigins,
    std::unordered_map<size_t, camel::runtime::gc_node_ref_t> *pcNodes, RowSitesByPc *rowSites) {
    GUARD(from > to, "from should be larger than to");
    Bytecode &bc  = codes[from];
    size_t opsize = bc.opsize;
    std::rotate(codes.begin() + to, codes.begin() + from, codes.begin() + from + opsize);
    if (rowSites) {
        RowSitesByPc updated;
        updated.reserve(rowSites->size());
        for (const auto &[pc, sites] : *rowSites) {
            size_t mapped = pc;
            if (pc >= to && pc < from) {
                mapped = pc + opsize;
            } else if (pc >= from && pc < from + opsize) {
                mapped = pc - (from - to);
            }
            updated[mapped] = sites;
        }
        *rowSites = std::move(updated);
    }
    if (pcOrigins) {
        std::unordered_map<size_t, camel::source::origin_id_t> updated;
        updated.reserve(pcOrigins->size());
        for (const auto &[pc, origin] : *pcOrigins) {
            size_t mapped = pc;
            if (pc >= to && pc < from) {
                mapped = pc + opsize;
            } else if (pc >= from && pc < from + opsize) {
                mapped = pc - (from - to);
            }
            updated[mapped] = origin;
        }
        *pcOrigins = std::move(updated);
    }
    if (pcNodes) {
        std::unordered_map<size_t, camel::runtime::gc_node_ref_t> updated;
        updated.reserve(pcNodes->size());
        for (const auto &[pc, node] : *pcNodes) {
            size_t mapped = pc;
            if (pc >= to && pc < from) {
                mapped = pc + opsize;
            } else if (pc >= from && pc < from + opsize) {
                mapped = pc - (from - to);
            }
            updated[mapped] = node;
        }
        *pcNodes = std::move(updated);
    }
    for (size_t i = 0; i < codes.size(); i += codes[i].opsize) {
        Bytecode &bc = codes[i];
        if (hasJumpTarget(bc.opcode)) {
            size_t target = static_cast<size_t>(bc.fastop[0]);
            if (target >= to && target < from) {
                bc.fastop[0] += opsize;
            } else if (target >= from && target < from + opsize) {
                bc.fastop[0] -= from - to;
            }
        }
    }
}

void redirect(
    bytecode_vec_t &codes, size_t start, int step,
    std::unordered_map<size_t, camel::source::origin_id_t> *pcOrigins,
    std::unordered_map<size_t, camel::runtime::gc_node_ref_t> *pcNodes, RowSitesByPc *rowSites) {
    for (size_t i = 0; i < codes.size(); i += codes[i].opsize) {
        Bytecode &bc = codes[i];
        if (hasJumpTarget(bc.opcode)) {
            if (static_cast<size_t>(bc.fastop[0]) > start) {
                bc.fastop[0] += step;
            }
        }
    }
    shiftPcOrigins(pcOrigins, start, step);
    shiftPcNodes(pcNodes, start, step);
    shiftRowSites(rowSites, start, step);
}

void removeop(
    bytecode_vec_t &codes, size_t index,
    std::unordered_map<size_t, camel::source::origin_id_t> *pcOrigins,
    std::unordered_map<size_t, camel::runtime::gc_node_ref_t> *pcNodes, RowSitesByPc *rowSites) {
    Bytecode &bc = codes[index];
    erasePcOrigins(pcOrigins, index, bc.opsize);
    erasePcNodes(pcNodes, index, bc.opsize);
    eraseRowSites(rowSites, index, bc.opsize);
    codes.erase(codes.begin() + index, codes.begin() + index + bc.opsize);
}

size_t findPrev(bytecode_vec_t &codes, size_t index) {
    // Must search from the beginning because bytecode is variable length.
    for (size_t i = 0; i < index;) {
        Bytecode &bc = codes[i];
        size_t next  = i + bc.opsize;
        if (next == index) {
            return i; // Found: return the instruction index, meaning it is the previous
                      // instruction.
        } else {
            i = next;
        }
    }
    return index; // Not found: return index, meaning the current instruction is the first one.
}

size_t findNext(bytecode_vec_t &codes, size_t index) { return index + codes[index].opsize; }

const std::unordered_map<OptimizationStrategyCode, std::unique_ptr<IOptimizeStrategy>> &
getGlobalOptimizationStrategyRegistry() {
    static const auto reg = [] {
        std::unordered_map<OptimizationStrategyCode, std::unique_ptr<IOptimizeStrategy>> m;
        m.emplace(
            OptimizationStrategyCode::JumpToJumpOptimization,
            std::make_unique<JumpToJumpStrategy>());
        m.emplace(
            OptimizationStrategyCode::JumpToNextOptimization,
            std::make_unique<JumpToNextStrategy>());
        m.emplace(
            OptimizationStrategyCode::JumpToRetnOptimization,
            std::make_unique<JumpToRetnStrategy>());
        m.emplace(
            OptimizationStrategyCode::JoinCleanupOptimization,
            std::make_unique<JoinCleanupStrategy>());
        return m;
    }();
    return reg;
}
