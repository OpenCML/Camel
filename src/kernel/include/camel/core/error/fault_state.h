// Copyright (c) the OpenCML Organization
// SPDX-License-Identifier: MIT

/*
 * The faults an activation has met, kept on its frame
 * (design principles 3.6, "a fault travels along dependencies").
 *
 * A computation that faults hands on a fault instead of a value. The frame keeps every fault its
 * own nodes produced, and the bits of the nodes that have no value: the node that faulted and the
 * nodes whose inputs made them skip. Which fault the activation hands on is decided at its exit,
 * in the canonical order of its graph; until then the run goes on, so the effects that do not
 * depend on a fault still happen.
 *
 * The state is made only after a frame's first fault: a run that never faults reads the one null
 * pointer this class hangs from.
 */

#pragma once

#include "camel/core/error/runtime.h"

#include <cstdint>
#include <utility>
#include <vector>

namespace camel::core::error {

/// One fault of an activation: what was raised, where it was raised, and the node of the
/// activation's own graph whose value it takes the place of. A fault passed on by a callee keeps
/// the callee's own fault and site, and names the caller's call node that handed it on.
/// The node is kept as a plain 32-bit number, not the runtime's node reference type: this file is
/// in the error layer, below the graph layer it would otherwise have to include. The execute layer
/// turns it back into a node reference at the one place it is read.
struct ActivatedFault {
    RuntimeFault fault;
    ExecutionSite site;
    uint32_t node     = ~uint32_t{0};
    uint64_t sequence = 0;
};

class FaultState {
  public:
    bool empty() const noexcept { return faults_.empty(); }
    const std::vector<ActivatedFault> &faults() const noexcept { return faults_; }
    std::vector<ActivatedFault> &faults() noexcept { return faults_; }

    void mark(uint32_t node) noexcept {
        if (node == ~uint32_t{0}) {
            return;
        }
        const size_t word = static_cast<size_t>(node) >> 6;
        if (word >= marked_.size()) {
            marked_.resize(word + 1, 0);
        }
        marked_[word] |= 1ull << (static_cast<size_t>(node) & 63u);
    }

    bool marked(uint32_t node) const noexcept {
        if (node == ~uint32_t{0}) {
            return false;
        }
        const size_t word = static_cast<size_t>(node) >> 6;
        return word < marked_.size() &&
               (marked_[word] & (1ull << (static_cast<size_t>(node) & 63u))) != 0;
    }

    void record(RuntimeFault fault, ExecutionSite site, uint32_t node) {
        const uint64_t sequence = faults_.size();
        mark(node);
        faults_.push_back(ActivatedFault{std::move(fault), std::move(site), node, sequence});
    }

    /// Takes the marks of another state of the same activation: a host may run a repetition's
    /// rounds in frames of its own (`std::prl` runs a cuttable loop by ranges), and when such a
    /// run hands a fault back to the frame that owns the activation, the nodes it found without a
    /// value still have none for the rest of that activation. Only the marks are taken; the faults
    /// the owner keeps, and which of them the activation hands on, are the owner's own.
    void absorbMarksFrom(const FaultState &source) {
        if (source.marked_.size() > marked_.size()) {
            marked_.resize(source.marked_.size(), 0);
        }
        for (size_t word = 0; word < source.marked_.size(); ++word) {
            marked_[word] |= source.marked_[word];
        }
    }

  private:
    std::vector<ActivatedFault> faults_;
    std::vector<uint64_t> marked_;
};

} // namespace camel::core::error