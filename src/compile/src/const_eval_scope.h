// Copyright (c) the OpenCML Organization
// SPDX-License-Identifier: MIT

/*
 * The read-only view an evaluation gets of the stage that asks it for a value.
 *
 * The evaluator walks the construction tree and the checker's records; it does not hold a
 * builder, a graph, a diagnostic sink or a callback. The stage the evaluation belongs to makes
 * this view of the state it already owns.
 */

#pragma once

#include "camel/compile/gct.h"
#include "camel/compile/gct/typed_tree.h"
#include "camel/core/data/base.h"

#include <cstddef>
#include <memory>
#include <string>
#include <vector>

namespace camel::core::context {
class Context;
}

namespace camel::core::module {
class Module;
}

namespace camel::compile {
struct Template;
}

namespace camel::compile::name {
class NameTable;
}

namespace camel::compile::const_eval {

/// What an evaluation may need outside the construction tree and its records: the runtime
/// context whose executor holds the kernel of an operator, when the evaluation is one that reads
/// a resolved operator over constants. The evaluator itself holds no runtime state.
struct ConstEvalRuntime {
    camel::core::context::Context *context = nullptr;
};

/// The constants and the records a stage already holds for the names and nodes an expression
/// reads. It is the read-only half of that stage's own environment: the checker answers from its
/// bindings and its private record overlay, the graph builder from its known graph values. The
/// view holds no graph, no diagnostics and no builder; the stage owns it for the evaluation.
class ConstEvalView {
  public:
    virtual ~ConstEvalView() = default;
    /// The compile-time value a name has here, when the stage already knows one.
    virtual camel::core::data::data_ptr_t valueNamed(const std::string &name) const = 0;
    /// The compile-time value a particular name node has here: a `constas` parameter of an
    /// enclosing body, whose value belongs to that body's frame, is not a plain name constant.
    virtual camel::core::data::data_ptr_t valueOf(const GCT::node_ptr_t &node) const {
        (void)node;
        return nullptr;
    }
    /// The record of a node: the checker's tree records and its private overlay, or the graph
    /// builder's tree records.
    virtual const GCT::TypedTree::TypedNode *recordOf(const GCT::node_ptr_t &node) const = 0;
    /// A call whose selection the checker did not record (a call inside a builder-selected static
    /// call body, or a call in a condition the checker reads as a predicate use). The stage that
    /// already owns a selection path answers it; the shared evaluator itself still selects nothing.
    /// Null when the stage has no answer, and then the evaluation refuses the call as before.
    virtual camel::core::data::data_ptr_t callFallback(
        const GCT::node_ptr_t &call, const GCT::node_ptr_t &callee,
        const std::vector<camel::core::data::data_ptr_t> &arguments,
        const std::vector<camel::core::data::data_ptr_t> &withArguments,
        const camel::core::type::type_bindings_t &vars, std::size_t depth, bool allowComposite,
        const ConstEvalRuntime &runtime, std::string &callName) const {
        (void)call;
        (void)callee;
        (void)arguments;
        (void)withArguments;
        (void)vars;
        (void)depth;
        (void)allowComposite;
        (void)runtime;
        (void)callName;
        return nullptr;
    }
};

/// The scope one evaluation reads: the stage's records and constants, the lexical module and
/// declaring template, and the compile-time bindings in force at the expression.
struct ConstEvalScope {
    const camel::core::module::Module *module    = nullptr;
    const camel::compile::Template *declaring    = nullptr;
    const GCT::Tree *tree                        = nullptr;
    const GCT::TypedTree *records                = nullptr;
    const camel::compile::name::NameTable *names = nullptr;
    /// The round path of the walk that made this scope: the checker's or the graph builder's own
    /// round stack, so a record read during the evaluation names the round the stage stands in.
    /// Null when the stage made the scope outside any round.
    const GCT::TypedTree::TypeOfRoundPath *round = nullptr;
    std::shared_ptr<const ConstEvalView> view;
    /// Whether a call result may be a composite compile-time value (a struct or a tuple of
    /// constants), as a tag argument's position accepts.
    bool allowComposite = false;
    /// Whether a call the checker recorded no complete selection for may be answered by the
    /// stage's own selection path through its view. A key evaluation the checker walks keeps this
    /// off: its answer must be the checker's record alone; the builder's key path, for an access
    /// the checker did not record, turns it on because that stage then selects the call.
    bool allowCallFallback = false;
};

} // namespace camel::compile::const_eval
