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
#include <functional>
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

/// The engine's scope of one instance's records, in force while the evaluation runs the checked
/// body of a call whose selection is an instance copy: the copy's nodes read their records through
/// the instance table, and the stage that owns the tables puts that instance in force and takes it
/// off again. Nothing is entered for a body that is not an instance copy.
class ConstEvalInstanceScope {
  public:
    virtual ~ConstEvalInstanceScope() = default;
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
    /// Puts the scope of the instance with `key` in force for the evaluation of a call whose
    /// checked body is that instance's copy. Null when the stage holds no instance table (the
    /// checker reads its own entry; a stage with no tables reads the declaration tree).
    virtual std::unique_ptr<ConstEvalInstanceScope> enterInstance(const std::string &key) const {
        (void)key;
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
    /// The body an evaluation runs for a selected declaration whose record carries none: a body
    /// the module cache declared from facts (the declaration is written in Camel, its checked body
    /// is not in the record's tree) is read from the unit's own source here, once per declaration.
    /// The stage that owns the source and the declaration check supplies it; the evaluator reaches
    /// it through `checkedBodyOf`, the one place a call's body is read for evaluation. Null when
    /// the stage has no source entry: a selection without a body is then read as the record says.
    std::function<const GCT::Node *(const GCT::TypedTree::ResolutionRecord &)> checkedBodyFor;
};

} // namespace camel::compile::const_eval
