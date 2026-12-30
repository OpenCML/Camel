// Copyright (c) the OpenCML Organization
// SPDX-License-Identifier: MIT

/*
 * Commits a graph that declares a value and has no value return node: the graph a body that gives
 * nothing would leave behind, which the front end now rejects where it is written
 * (SemanticDiag::BodyGivesNoValue). A pass is the one writer that can still make it, which is why
 * these passes exist: they read the runtime's own answer to such a graph instead of a program's.
 *
 * `test::no_value_return` commits the edit and hands the program back as it was, so that the
 * commit's answer is the whole reading.
 * `test::no_value_return_run` commits it and hands it on, so that the pass after it -- `std::nvm` --
 * reads the value the graph does not have. That read is an invariant of the compiler (a graph that
 * declares a value and has no node to take it from is a defect of whatever wrote it), so the run
 * ends on the invariant rather than on a value of 0.
 */

#include "camel/passes/test/no_value_return.h"

#include "camel/core/type/composite/func.h"
#include "camel/execute/pass/registration.h"
#include "camel/runtime/draft_session.h"
#include "camel/runtime/graph.h"
#include "camel/runtime/program.h"

using namespace camel::runtime;

namespace {

// What the root graph declares, printed before the edit: the reading has to say that the graph the
// commit is handed declares a value, or "no return node" says nothing.
void printDeclaration(const GCGraph *root, std::ostream &os) {
    const auto *funcType = root->funcType();
    const bool declaresValue =
        funcType != nullptr && funcType->hasExitType() &&
        funcType->loweredExitType() != camel::core::type::Type::Void();
    os << "NO_VALUE declares_value=" << (declaresValue ? 1 : 0) << " return=" << root->returnNodeRef()
       << "\n";
}

// Clears the root's return node and commits. Returns the program the commit made, or nullptr when
// the commit refused it (which the commit's reader prints).
const Program *commitWithoutReturn(
    const camel::core::context::context_ptr_t &context, const Program *program, std::ostream &os) {
    const GraphId rootId = program->root()->id();
    RuntimeGraphDraftSession session(context, program);
    auto &transaction = session.edit(program->root());
    auto &draft       = transaction.edit();
    draft.setReturnNode(kInvalidNodeRef, GCReturnKind::None);
    try {
        const Program *next = session.commit();
        os << "NO_VALUE accepted return=" << next->graph(rootId)->returnNodeRef() << "\n";
        return next;
    } catch (const std::exception &error) {
        os << "NO_VALUE refused: " << error.what() << "\n";
        return nullptr;
    }
}

} // namespace

const Function *NoValueReturnTestPass::apply(const camel::runtime::Program *program, std::ostream &os) {
    if (program == nullptr || program->root() == nullptr) {
        return passResultFunction(program);
    }
    printDeclaration(program->root(), os);
    (void)commitWithoutReturn(context_, program, os);
    // The program is handed back as it was: the reading this pass is for is the commit's answer,
    // and a scheduler after it would end the run on the invariant before the rest was read.
    return passResultFunction(program);
}

const Function *NoValueReturnRunTestPass::apply(const camel::runtime::Program *program, std::ostream &os) {
    if (program == nullptr || program->root() == nullptr) {
        return passResultFunction(program);
    }
    printDeclaration(program->root(), os);
    const Program *next = commitWithoutReturn(context_, program, os);
    // Flushed before the pass hands the graph on: what follows reads a value the graph does not
    // have, which ends the run, and a reading that the ending swallowed is no reading.
    os << std::flush;
    return passResultFunction(next != nullptr ? next : program);
}

namespace {

using camel::execute::makePass;
using camel::execute::PassKernel;


} // namespace

// The kernels this file implements, registered by the table the module's load entry walks.
CAMEL_PASS_KERNEL(noValueReturnKernel, kNoValueReturnTestPass, camel::execute::makePass<NoValueReturnTestPass>());
CAMEL_PASS_KERNEL(noValueReturnRunKernel, kNoValueReturnRunTestPass, camel::execute::makePass<NoValueReturnRunTestPass>());