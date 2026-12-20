// Copyright (c) the OpenCML Organization
// SPDX-License-Identifier: MIT

/*
 * The constant oracle: the compile-time value an expression stands for when a declaration asks
 * for one (`constas`, a condition that reads a value). S2 reads a DATA literal only; a `static`
 * value, a forwarded constant and a folded call are the later stages' work and answer nothing
 * here. The caller decides whether an unknown value leaves a candidate undecided.
 */

#pragma once

#include "overload.h"

#include <optional>

namespace camel::compile::typecheck {

class ConstOracle {
  public:
    virtual ~ConstOracle() = default;

    /// The value `expression` stands for, or nothing when this stage cannot state it. `declared`
    /// is the parameter type the value would enter, when the caller has one.
    virtual std::optional<ConstValue>
    valueOf(const gct::Node *expression, camel::core::type::Type *declared = nullptr) = 0;
};

/// The S2 reading: a DATA literal, and nothing else.
class LiteralConstOracle final : public ConstOracle {
  public:
    std::optional<ConstValue>
    valueOf(const gct::Node *expression, camel::core::type::Type *declared = nullptr) override;
};

} // namespace camel::compile::typecheck