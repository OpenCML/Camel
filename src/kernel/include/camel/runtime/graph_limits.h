// Copyright (c) the OpenCML Organization
// SPDX-License-Identifier: MIT

/*
 * The one format limit of a graph node, and what a graph past it raises.
 *
 * A node record addresses its four input groups with 16-bit offsets from the first input
 * (camel/runtime/graph.h, GCNode), so one node holds at most 65535 inputs. That is a format
 * limit, not a budget a setting can raise (docs/design/release/principles.cn.md 2.4): the
 * encoding cannot write a node past it. It is a resource limit and not a program fault, so it
 * derives from std::exception and not from RuntimeFault, does not pass through the runtime's
 * try conversion, and is not caught by the runtime's std::runtime_error wrappers that turn an
 * encoder failure into a pass defect. The pass and compile drivers report it as
 * RuntimeDiag::NodeInputLimitExceeded at the node's origin.
 */

#pragma once

#include <cstddef>
#include <cstdint>
#include <exception>
#include <format>
#include <limits>
#include <string>

namespace camel::runtime {

/// The most inputs one node record addresses: the three group offsets are 16-bit.
inline constexpr uint32_t kMaxNodeInputs = std::numeric_limits<uint16_t>::max();

/// A node of the graph being encoded holds more inputs than its record can address.
///
/// `origin` is the source origin of that node, 0 when it has none; `node` is its reference in the
/// graph being encoded. The graph is not named here: the encoder that throws does not always hold
/// it, and the driver's report has the pass or the node's source position to name the place.
class NodeInputLimitExceeded : public std::exception {
  public:
    NodeInputLimitExceeded(uint32_t node, size_t inputs, uint64_t origin)
        : node_(node), inputs_(inputs), origin_(origin),
          message_(
              std::format(
                  "Node {} of this graph has {} inputs, past the {} a node record can address.",
                  node, inputs, kMaxNodeInputs)) {}

    const char *what() const noexcept override { return message_.c_str(); }

    /// The runtime node reference in the graph being encoded.
    uint32_t node() const noexcept { return node_; }
    /// How many inputs the node has, counting its norm, with, sync and order groups.
    size_t inputs() const noexcept { return inputs_; }
    /// The source origin of the node, 0 when it has none.
    uint64_t origin() const noexcept { return origin_; }

  private:
    uint32_t node_;
    size_t inputs_;
    uint64_t origin_;
    std::string message_;
};

} // namespace camel::runtime