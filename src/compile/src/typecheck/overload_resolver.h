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

#include <functional>
#include <unordered_map>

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

/// The operator candidates one check has read (`overload_resolver.cpp#collectCandidates`): an
/// operator site's set is read from the program's declarations, name tables and exports, which
/// stand for the whole check (design principles 14.1), so every site of the same shape reads the
/// set the check already read. A shape is the module the site is in, the module its row owner
/// names, the group and operator identity it asks for, the row's declarations, and the with and
/// ordinary argument types it asks with. A site inside a generic instance's body also reads the
/// argument types' declaring modules' overloads and is not kept here.
struct OperatorCandidateSets {
    struct Key {
        const camel::core::module::Module *user  = nullptr;
        const camel::core::module::Module *owner = nullptr;
        std::string group;
        std::optional<camel::core::OperId> operatorRef;
        std::vector<const camel::compile::name::Declaration *> declarations;
        std::vector<camel::core::type::Type *> withTypes;
        std::vector<camel::core::type::Type *> normTypes;
        bool operator==(const Key &other) const {
            return user == other.user && owner == other.owner && operatorRef == other.operatorRef &&
                   group == other.group && declarations == other.declarations &&
                   withTypes == other.withTypes && normTypes == other.normTypes;
        }
    };
    struct KeyHash {
        std::size_t operator()(const Key &key) const {
            std::size_t hash = std::hash<const void *>{}(key.user);
            const auto mix   = [&hash](std::size_t value) {
                hash ^= value + 0x9e3779b97f4a7c15ULL + (hash << 6) + (hash >> 2);
            };
            mix(std::hash<const void *>{}(key.owner));
            mix(std::hash<std::string>{}(key.group));
            mix(key.operatorRef.has_value() ? static_cast<std::size_t>(*key.operatorRef) + 1 : 0);
            for (const camel::compile::name::Declaration *declaration : key.declarations) {
                mix(std::hash<const void *>{}(declaration));
            }
            mix(key.declarations.size());
            for (camel::core::type::Type *type : key.withTypes) {
                mix(std::hash<const void *>{}(type));
            }
            mix(key.withTypes.size());
            for (camel::core::type::Type *type : key.normTypes) {
                mix(std::hash<const void *>{}(type));
            }
            mix(key.normTypes.size());
            return hash;
        }
    };
    std::unordered_map<Key, std::vector<Candidate>, KeyHash> sets;
};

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
    /// Whether a written composite literal takes the type its position states: the entrance rule
    /// the build fills the literal by (`Builder::compositeWithHolesInType`) -- the literal's length
    /// or its fields are the position's and every element enters the slot the position gives it,
    /// an element that already has a type by ordinary assignment whether it was written or
    /// computed -- supplied by the checker. Null when the caller keeps no walk; then a literal
    /// takes no position it has not been given.
    bool (*computedLiteralAtPosition)(
        void *context, const gct::Node *literal, camel::core::type::Type *expected) = nullptr;
    void *computedLiteralContext                                                    = nullptr;
    /// The declaration template of a generic function node, supplied by the checker. Null for a
    /// node that has no template yet (a generic written inside a body).
    const camel::compile::Template *(*templateOf)(void *context, const gct::Node *function) =
        nullptr;
    void *templateContext = nullptr;
    /// The record of a node the check has written, including a record still in the checker's
    /// private overlay for a body checked on demand. Null in a caller that keeps no overlay; the
    /// body reader then reads the owning tree's records.
    const gct::TypedTree::TypedNode *(*recordOf)(void *context, const gct::Node *node) = nullptr;
    void *recordContext                                                                = nullptr;
    /// The data a name the checker knows as a constant holds (a `constas` parameter or a value
    /// binding), supplied by the checker; an array literal whose elements are such names reads it.
    camel::core::data::data_ptr_t (*constantOfName)(void *context, const std::string &name) =
        nullptr;
    void *constantContext = nullptr;
    /// The use site is inside the body of a generic instance: the modules that declare the
    /// argument types contribute their operator overloads to an operator site's candidate set.
    bool declaringModules = false;
    /// The operator sets this check has read; null where the caller keeps none, and then every
    /// operator site reads its set from the candidate source.
    OperatorCandidateSets *operatorSets = nullptr;
};

/// A type the type stage can state: fully written, or open only inside a handle's own value type.
/// A handle's value type is part of the handle, not an open inference, so `Node[][]` is stated even
/// when the node's value type is not written at the use; `isConcrete` keeps only fully written
/// types. The resolver and the checker's value recording use this one rule.
bool typeStageStated(camel::core::type::Type *type);

/// An array parameter whose element the declaration leaves to a type variable takes a range
/// written in its position. The range's array stands in for the argument while the type variables
/// are bound and while the parameter is checked (an array of unknown size, the array the range
/// answers with, design principles 7.4); a fixed length, a fixed rank or another element type is
/// a different entrance and not this one. The resolver's entering check and the graph builder's
/// operator call read this one implementation.
bool rangeEntersArray(
    camel::core::type::Type *param, camel::core::type::Type *value,
    camel::core::type::Type *rangeValue, camel::core::type::Type *rangeArray);

/// Resolve one use site against its first name row and candidate source.
Resolution resolveOverload(const UseSite &site, const ResolveEnv &env);

/// Carry the constant facts the checker reads at a use site into its resolution: each argument's
/// folded value and rule set, and the value the selected call folds to. The type checker writes
/// them into the records the graph builder reads; nothing here writes the tree.
void fillCallFacts(const UseSite &site, const ResolveEnv &env, Resolution &resolution);

} // namespace camel::compile::typecheck