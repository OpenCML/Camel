// Copyright (c) the OpenCML Organization
// SPDX-License-Identifier: MIT

#include "camel/parse/entry.h"

#include "camel/parse/ast.h"

#include <memory>

namespace camel::parse {

namespace {

/// The walk behind entryDeclaresReturnType: the declaration of `main` is at the top level of the
/// entry module, so a few levels down is enough to find it and to stop if the tree holds none.
std::optional<bool> declaredReturnTypeIn(const AST::Node *node, int depth = 0) {
    if (!node || depth > 3) {
        return std::nullopt;
    }
    if (auto decl = std::dynamic_pointer_cast<AST::FuncDeclLoad>(node->load());
        decl && decl->ref().plain() && decl->ref().ident() == "main") {
        for (const auto &child : *node) {
            if (!child || !std::dynamic_pointer_cast<AST::FuncDataLoad>(child->load())) {
                continue;
            }
            // FuncData(FuncType(with params, params, optional return type), body)
            if (child->size() == 0 || child->at(0)->size() < 3) {
                return std::nullopt;
            }
            return !child->at(0)->at(2)->empty();
        }
        return std::nullopt;
    }
    for (const auto &child : *node) {
        if (auto found = declaredReturnTypeIn(child.get(), depth + 1)) {
            return found;
        }
    }
    return std::nullopt;
}

} // namespace

std::optional<bool> entryDeclaresReturnType(const ast::Node *entryModule) {
    return declaredReturnTypeIn(entryModule);
}

} // namespace camel::parse
