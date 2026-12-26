// Copyright (c) the OpenCML Organization
// SPDX-License-Identifier: MIT

/*
 * One entry for the overload resolver: collect the candidates a use site's first name row and
 * candidate source give, decide which of them the type checker can accept at this stage, and
 * report the one selection (or why none was made).
 *
 * The resolver is pure with respect to the graph: it reads declarations, signatures, literal
 * conditions and already recorded types. It never builds a graph, binds an argument value or
 * instantiates a template. Anything that would need the entering/binding stages or a later
 * evaluator is left undecided; a use site with any undecided candidate selects nothing.
 */

#pragma once

#include "overload.h"

namespace camel::core::module {
class Module;
}

namespace camel::compile {
namespace name {
class NameTable;
}
} // namespace camel::compile

namespace camel::compile::typecheck {
/// The FUNC statement that is the binding function of the rule a declaration names, and the
/// type the value has once the rule's `with` parameters are given or defaulted. Both are read
/// by the checker's name type and the resolver's use type from the one implementation.
const gct::Node *ruleBindingFunctionOf(const gct::Node *node);
camel::core::type::Type *
ruleBindingValueType(const gct::Node *func, const camel::core::type::FunctionType *signature);

class OverloadCandidateSource;
class ConditionOracle;
class ConstOracle;
class TypeOracle;

/// What the resolver reads besides the use site itself.
struct ResolveEnv {
    const camel::core::module::Module *user      = nullptr;
    const gct::Tree *tree                        = nullptr;
    const camel::compile::name::NameTable *names = nullptr;
    OverloadCandidateSource *candidates          = nullptr;
    ConditionOracle *conditions                  = nullptr;
    ConstOracle *constants                       = nullptr;
    TypeOracle *types                            = nullptr;
    /// The exit type of a candidate's declaration, supplied on demand by the checker. Null when
    /// the declaration has no body this stage can read or the exit type cannot be stated.
    camel::core::type::Type *(*exitTypeOf)(void *context, const Candidate &candidate) = nullptr;
    void *exitContext                                                                 = nullptr;
    /// The declaration template of a generic function node, supplied by the checker. Null for a
    /// node that has no template yet (a generic written inside a body).
    const camel::compile::Template *(*templateOf)(void *context, const gct::Node *function) =
        nullptr;
    void *templateContext = nullptr;
    /// The use site is inside the body of a generic instance: the modules that declare the
    /// argument types contribute their operator overloads to an operator site's candidate set.
    bool declaringModules = false;
};

/// A type the type stage can state: fully written, or open only inside a handle's own value type.
/// A handle's value type is part of the handle, not an open inference, so `Node[][]` is stated even
/// when the node's value type is not written at the use; `isConcrete` keeps only fully written
/// types. The resolver and the checker's value recording use this one rule.
bool typeStageStated(camel::core::type::Type *type);

/// Resolve one use site against its first name row and candidate source.
Resolution resolveOverload(const UseSite &site, const ResolveEnv &env);

} // namespace camel::compile::typecheck