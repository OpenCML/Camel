// Copyright (c) the OpenCML Organization
// SPDX-License-Identifier: MIT

/*
 * The working set of one declaration check: the tree the checker read, the overload candidate
 * source, the composite candidates over it, and the checker that made the records. A check on the
 * module's own tree leaves `tree` empty (the module front end holds the tree); the check an
 * evaluation read runs over the body it read owns that body's tree here. The members are ordered
 * so that a set goes down the way it was built: the checker, which names the tree and both
 * candidate sources, first; the candidates and the tree after.
 */

#pragma once

#include <memory>

#include "camel/compile/gct/tree.h"

namespace camel::compile::gir {
class OverloadCandidates;
}
namespace camel::compile::typecheck {
class DeclarationCandidates;
class TypeChecker;
} // namespace camel::compile::typecheck

namespace camel::compile::detail {

/// A declaration check's whole working set. Whoever holds the set holds it whole; the module's
/// front end and an evaluation body's own store each keep the sets they made.
struct DeclarationCheck {
    /// The tree the check ran on, when the set owns it (an evaluation read's body tree). Empty
    /// for a check on the module's own tree, which the module front end keeps.
    std::unique_ptr<camel::compile::gct::Tree> tree;
    std::shared_ptr<camel::compile::gir::OverloadCandidates> overloadCandidates;
    std::shared_ptr<camel::compile::typecheck::DeclarationCandidates> declarationCandidates;
    std::shared_ptr<camel::compile::typecheck::TypeChecker> typeChecker;
};

} // namespace camel::compile::detail
