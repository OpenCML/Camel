// Copyright (c) the OpenCML Organization
// SPDX-License-Identifier: MIT

/*
 * `reinterp<H>(f)`: the one entry of the program transforms (design 4.1,
 * `docs/design/program-transforms/README.cn.md`).
 *
 * `H` is a rule set: the value a ruleset module exports as `rules`, whose type is that module's own
 * nominal `RuleSet` (`stdlib/rulesets/jvp.cml`, `vmap.cml`, `transpose.cml`). `reinterp<jvp>(f)` is
 * written with the value imported under the name `jvp`:
 *
 *     import { rules as jvp } from rulesets.jvp
 *     reinterp<jvp>(f)
 *
 * The rule set decides everything the transform leaves open: what `Lift<T>` is, the layout of the
 * lifted signature, and how a primitive is replaced by its rule. The transform therefore keeps a
 * table of *hosts* -- one per rule set -- and asks it twice, with the same key: the type resolver
 * asks which signature `reinterp<H>(f)` has, and the kernel asks to build the graph. The key is the
 * declaring module of `H`'s type, read off the type in both places, so a call cannot be typed by
 * one rule set and built by another, and there is no list of names in either place: a rule set that
 * registers a host is a rule set `reinterp` accepts.
 */

#pragma once

#include "camel/core/operator.h"
#include "camel/core/type/composite/func.h"

#include <optional>
#include <string>
#include <unordered_map>
#include <vector>

namespace camel::transforms {

/// What one rule set provides to `reinterp`.
struct ReinterpHost {
    /// The module that declares the rule set's type (`rulesets.jvp`).
    std::string family;
    /// The name of the type function that writes the lifted type in a program (`Jvp`, `Vmap` in
    /// `types.cml`). Filing the host files the type function with the kernel, answered by `lifted`
    /// below, so the type a program writes and the signature `reinterp` builds are one definition.
    std::string typeFunction;
    /// The lifted function type `reinterp<H>(f)` has for the function type `function` (the result
    /// of the call), or nullopt when the rule set has no lift for that function.
    std::optional<camel::core::type::FunctionType *> (*lifted)(
        camel::core::type::FunctionType *function);
    /// Why `lifted` answered nothing, for the diagnostic of an unresolvable call.
    std::optional<std::string> (*explain)(camel::core::type::FunctionType *function);
    /// The kernel: builds the lifted function of the function value in `norm`.
    slot_t (*build)(ArgsView &with, ArgsView &norm, camel::core::context::Context &ctx);
};

/// Files a host. A rule set's host is registered once, by the file that builds its transform.
void registerReinterpHost(ReinterpHost host);

const std::vector<oper_group_ptr_t> &reinterpOperatorGroups();
std::unordered_map<std::string, operator_t> reinterpOperatorKernels();
void registerReinterpOperatorMetadata();

} // namespace camel::transforms
