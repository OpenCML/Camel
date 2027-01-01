// Copyright (c) the OpenCML Organization
// SPDX-License-Identifier: MIT

/*
 * The second parent of a tree node.
 *
 * A node of the front end's tree belongs to the parent that lists it: `operator<<` refuses a second
 * attach in every build, and the report names the node, the parent it already has and the one it
 * was offered to. This pass asks that question once, without a rule module or a source file: it
 * makes three nodes, hangs the child on the first parent, prints the parent read back through the
 * child, and gives the child to a second parent. With the refusal in place the process stops at
 * that second attach and prints the report; without it the child is moved silently and the pass
 * prints the second parent it now reads, while the first parent still lists it.
 */

#include "camel/passes/test/tree_reparent_guard.h"

#include "camel/execute/pass/registration.h"
#include "camel/parse/ast/base.h"
#include "camel/runtime/program.h"

#include <memory>
#include <ostream>
#include <string>
#include <utility>

namespace {

/// A node whose name the report can show: the tree reads the `toString` of the node's load.
class NamedLoad final : public camel::parse::ast::Load {
  public:
    explicit NamedLoad(std::string name) : Load(camel::parse::ast::LoadType::NamedData), name_(std::move(name)) {}
    const std::string toString() const override { return name_; }

  private:
    std::string name_;
};

} // namespace

const Function *TreeReparentGuardTestPass::apply(const camel::runtime::Program *program, std::ostream &os) {
    using namespace camel::parse::ast;
    auto child  = std::make_shared<Node>(std::make_shared<NamedLoad>("the child"));
    auto first  = std::make_shared<Node>(std::make_shared<NamedLoad>("the first parent"));
    auto second = std::make_shared<Node>(std::make_shared<NamedLoad>("the second parent"));
    *first << child;
    os << "TREE_REPARENT first=" << child->parent()->toString() << "\n";
    *second << child;
    os << "TREE_REPARENT second=" << child->parent()->toString() << "\n";
    return passResultFunction(program);
}

namespace {

using camel::execute::makePass;
using camel::execute::PassKernel;

} // namespace
CAMEL_PASS_KERNEL(
    treeReparentGuardKernel,
    kTreeReparentGuardTestPass,
    camel::execute::makePass<TreeReparentGuardTestPass>())
