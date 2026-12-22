// Copyright (c) the OpenCML Organization
// SPDX-License-Identifier: MIT

/*
 * The constant oracle: the compile-time value an expression stands for when a declaration asks
 * for one (`constas`, a condition that reads a value). The walk reads a DATA literal as written
 * and the value a `constas` parameter of the body being checked holds when the body passes the
 * name on (`outer<3>` handing its `n` to `inner`, a rest body handing its `n` on); a `static`
 * value and a folded call are still the later stages' work and answer nothing here. The caller
 * decides whether an unknown value leaves a candidate undecided.
 */

#pragma once

#include "overload.h"

#include <functional>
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

/// The reading of the checker's walk: a DATA literal, or a `constas` parameter's value the walk
/// already holds, looked up by the caller (it knows which binding a written name resolves to).
class WalkConstOracle final : public ConstOracle {
  public:
    using KnownValue = std::function<std::optional<ConstValue>(const gct::Node *)>;

    explicit WalkConstOracle(KnownValue known) : known_(std::move(known)) {}

    std::optional<ConstValue>
    valueOf(const gct::Node *expression, camel::core::type::Type *declared = nullptr) override;

  private:
    KnownValue known_;
};

} // namespace camel::compile::typecheck