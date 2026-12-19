// Copyright (c) the OpenCML Organization
// SPDX-License-Identifier: MIT

/*
 * The compiler's overload resolver's data shapes: what a use site asks and what a resolution
 * answers.
 *
 * A use site is one written call, operator, value or explicit type application. Its resolution is
 * a record of the candidates the stage read and of the one it could select -- never a graph, never
 * a bound argument value. The type checker writes the resolution's selected/pending answer into
 * the typed side table and keeps the rest for the graph builder's later stages.
 *
 * The shapes are declaration-level: a candidate names a source declaration (or, for a native
 * function, an operator group or one rule of it), not a graph. A candidate the stage cannot judge
 * from the types written here is left undecided, and an undecided candidate is never selected.
 */

#pragma once

#include "camel/compile/gct/tree.h"
#include "camel/core/type/typevar.h"

#include <cstddef>
#include <cstdint>
#include <optional>
#include <string>
#include <utility>
#include <vector>

namespace camel::core::module {
class Module;
}

namespace camel::core::type {
class FunctionType;
class Type;
} // namespace camel::core::type

class OperatorGroup;

namespace camel::compile::name {
struct Declaration;
}

namespace camel::compile::typecheck {

/// What a use site is.
enum class UseSiteKind : std::uint8_t {
    Call,     // an ordinary call (`f(a)`), including an operator-named `#op` function
    Operator, // an operator use, including a subscript read and a compound write
    Value,    // a name read as a value (a function value, an operator group, a predicate)
    ExplicitTypeApplication, // `f::<T>(a)`
    Predicate,               // a predicate call inside a `when` condition or a `match type` guard
};

/// One argument as written at the use site. S2 reads only its type and whether the argument is a
/// literal constant; names and left-hand partial-application holes are carried for the later
/// stages, which are the ones that bind them.
struct ArgView {
    const gct::Node *node         = nullptr;
    camel::core::type::Type *type = nullptr; // S1's recorded type; null when the stage has none
    std::optional<std::string> name;         // a named argument (`with x = ...`), later stages
    bool left        = false;                // a partial-application hole, later stages
    bool literalData = false;                // the argument is a DATA literal
    bool missing     = false; // omitted (a default or a `with` argument), later stages
};

/// A constant the stage knows: in S2 only a DATA literal node. Later stages extend this with
/// folded values; the shape stays a node so no value is copied into the checker.
struct ConstValue {
    bool known            = false;
    const gct::Node *data = nullptr;
};

/// The values an oracle may assume known for one candidate: a `constas` parameter's literal or a
/// generic candidate's known type arguments. Empty in S2's literal-only reading; the shape is here
/// so the oracle interfaces do not change when the binding stages fill it.
struct ConstantBindings {
    std::vector<std::pair<std::string, ConstValue>> values;
    camel::core::type::type_bindings_t types;

    bool empty() const { return values.empty() && types.empty(); }
};

/// The explicit type arguments a use site writes (`f::<T, U>`), and the `with` types beside them.
struct TypeArgView {
    std::vector<camel::core::type::Type *> types;
    std::vector<std::pair<std::string, camel::core::type::Type *>> withTypes;
    bool named = false;
};

/// The first row of the name lookup that holds the name, as the type checker read it. A used
/// site's candidates start from this row; imported entities and the built-in layer the row does
/// not spell as declarations are asked of the candidate source.
struct RowView {
    bool held    = false;
    bool builtin = false;
    bool opened  = false;
    std::string openedName;
    std::vector<const name::Declaration *> declarations;
};

/// One use of an overloaded construct.
struct UseSite {
    UseSiteKind kind        = UseSiteKind::Call;
    const gct::Node *node   = nullptr; // the node the choice is recorded on
    const gct::Node *callee = nullptr; // the DREF/TAPP of a call or application
    std::string name;                  // the written name, operator group name, or predicate name
    const gct::Tree *tree = nullptr;   // the tree the site belongs to
    RowView row; // ordinary name: the first row holding it; unset for operators
    TypeArgView explicitTypes;
    std::vector<ArgView> withArgs; // `with` arguments first
    std::vector<ArgView> normArgs; // ordinary arguments after them
    camel::core::type::Type *expected = nullptr;
    const gct::Node *expectedAt       = nullptr;
    // Operator / compound-write / subscript sites.
    bool operatorSite             = false;
    bool compoundWrite            = false;
    const gct::Node *assignTarget = nullptr;
    bool subscriptRead            = false;
    // Enum construction/matching are not overload selection; `enumDeclNode` is carried for the
    // type paths that also read a name's declaration.
    const gct::Node *enumDeclNode = nullptr;
    // The declaration whose `when` condition is being read at a predicate site (or null for a
    // use outside any declaration).
    const gct::Node *whenOwner = nullptr;
};

/// One candidate of a use site. `layer` orders candidates the way the name lookup does; the
/// resolver's own applicable set decides, and a candidate from a later layer only answers when no
/// earlier layer's candidate can.
struct Candidate {
    enum class Form : std::uint8_t {
        CamelFunction,  // an ordinary function with a body
        CamelGeneric,   // a generic function (one template of its name)
        NativeFunction, // a native entity / operator rule standing as a function
        NativeGeneric,  // a native generic function (template head parameters)
        OperatorRule,   // one rule of an operator group
        OperatorGroup,  // a whole operator group (no individual rule named)
    };
    Form form = Form::CamelFunction;
    /// The source declaration: the identity S4 consumes. For a top-level or imported function it
    /// is its name-table declaration; for a local function it is null and `node` is the FUNC.
    const name::Declaration *declaration = nullptr;
    const gct::Node *node                = nullptr;
    /// The written signature (template head parameters, parameter types, exit type).
    const camel::core::type::FunctionType *signature = nullptr;
    /// Native entity / operator group / rule the candidate names (opaque to the checker).
    const void *nativeEntity                     = nullptr;
    const void *nativeRule                       = nullptr;
    const OperatorGroup *operGroup               = nullptr;
    const gct::Tree::WhenClause *when            = nullptr;
    const gct::Tree::ParameterDefaults *defaults = nullptr;
    const camel::core::module::Module *module    = nullptr;
    std::string moduleName;
    /// The operator layer (own/local, module, imported, prelude) or the ordinary name layer.
    int layer             = 0;
    std::size_t ruleIndex = 0;
    std::string ruleUri;
    bool genericTemplate = false;
    bool decorated       = false;
    bool native          = false;
    bool restParams      = false;
    bool constasParams   = false;
    bool withRest        = false;
    std::vector<std::string> headParams;

    bool isGeneric() const {
        return genericTemplate || form == Form::CamelGeneric || form == Form::NativeGeneric;
    }
    /// The identity a `SelectedDecl` record holds: the declaration when there is one, else the
    /// declaration's FUNC node.
    const void *identity() const {
        return declaration != nullptr ? static_cast<const void *>(declaration)
                                      : static_cast<const void *>(node);
    }
};

/// What a use site resolved to. S2 records `selected`/`pending`; a later stage reads the rest.
struct Resolution {
    enum class Status : std::uint8_t {
        NoMatch,        // no candidate applies
        Selected,       // exactly one candidate applies
        Ambiguous,      // more than one candidate applies
        UnmetCondition, // candidates apply on types but every `when` condition fails
        Undecided,      // candidates need a stage this one does not have (S3, generics, guards)
    };
    Status status = Status::NoMatch;
    std::vector<Candidate> candidates;        // collection order
    std::vector<std::string> unmetConditions; // conditions that held and failed (S4 wording)
    std::vector<std::string> ambiguity;       // applicable candidates (S4 wording)
    std::vector<std::size_t> undecided;       // candidate indices waiting on a later stage
    int selected = -1;                        // index into candidates; -1 when nothing is selected
    std::vector<camel::core::type::Type *> typeBindings;
    bool pending = false;

    const Candidate *selectedCandidate() const {
        return selected >= 0 && static_cast<std::size_t>(selected) < candidates.size()
                   ? &candidates[static_cast<std::size_t>(selected)]
                   : nullptr;
    }
};

} // namespace camel::compile::typecheck