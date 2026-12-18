// Copyright (c) the OpenCML Organization
// SPDX-License-Identifier: MIT

/*
 * onnx::export_model: the ONNX exporter as a pass of a pipeline.
 *
 *   camel m.cml std::macro std::opt onnx::export_model out="model.onnx"
 *
 * The pass translates the program's entry function (`main`) as the preceding
 * passes left its graph. It finds nothing else to export; a function other than
 * `main` is exported from the program with `model(fn, example)->save<out: ...>`.
 * The output file is the pass's parameter `out`.
 *
 * The pass translates the entry graph (exporter.h, translateEntryGraph). It
 * does not expand macros: a graph that still contains an unexpanded macro
 * operator is refused with the diagnostic RuntimeDiag::TranslationRefused at the
 * node, naming std::macro. It finishes the export simplification of the entry
 * program itself: it binds the entry function's declared parameter types
 * (element type and shape) to the model inputs, re-infers node types, inlines
 * the calls the export simplification can inline (including the call of `main`)
 * and folds what those types make constant (the export rewrite config on the
 * prepared program; the program's own graphs are not modified). A call that
 * remains after that is refused, located at the node.
 *
 * What it prints, it prints because a parameter asked for it: `trace=true` every
 * lowered call with the facts of its arguments, `dump=true` the graph that is
 * translated, `prep_stats=true` the size of the graph when the export receives
 * it and after its preparation. A run that asks for nothing prints nothing but
 * the file it wrote.
 *
 * Nothing is written when the translation is refused. The pass hands the graph
 * on, like any translation pass: write `std::nop` after it when the program is
 * not to run.
 */

#pragma once

#include "camel/execute/pass/trans.h"

namespace camel::onnx::passes {

class OnnxExportPass : public GraphTranslatePass {
  public:
    OnnxExportPass(
        const camel::core::context::context_ptr_t &ctx, std::string out = {}, bool trace = false,
        bool dump = false, bool prepStats = false, std::string target = {})
        : GraphTranslatePass(ctx), out_(std::move(out)), trace_(trace), dump_(dump),
          prepStats_(prepStats), target_(std::move(target)) {}

    const camel::runtime::Program *
    apply(const camel::runtime::Program *program, std::ostream &os) override;

  private:
    std::string out_; // the parameter `out`; empty: not given
    /// The parameters `trace`, `dump` and `prep_stats`: what the pass prints beyond the file.
    bool trace_     = false;
    bool dump_      = false;
    bool prepStats_ = false;
    /// The parameter `target`: the runtime whose capability data decides whether a lowered node
    /// is one that runtime has, and which lowerings the target asks for. Empty means "not given":
    /// the export's own default (`ExportOptions::target`) stays. `none` switches the check off.
    std::string target_;
};

/// Registers the onnx module's passes (onnx::export_model) with the pass registry.
void registerOnnxPasses();

} // namespace camel::onnx::passes
