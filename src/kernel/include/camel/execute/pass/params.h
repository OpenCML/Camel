// Copyright (c) the OpenCML Organization
// SPDX-License-Identifier: MIT

/*
 * Pass parameters (design principles 9.3).
 *
 * A pass is a function of the standard library: its declaration is an ordinary body-less Camel
 * function, and its parameters are the declaration's `with` parameters. The pipeline names a pass
 * as a word of its own and writes each parameter after it as `key=value`:
 *
 *     camel m.cml std::opt safe_fp=true growth_budget=8192 std::fvm
 *
 * The values are Camel constant expressions (the literals of the declaration's type, `null`, and
 * the unary and binary operators over them), read by the language's own parser. Which constants a
 * word may be is the *declared* type's business and not the word's (design principles 9.3): a
 * `bool`, `int` or `float` parameter takes a constant of its type, a `string` one the word as
 * written, an `int[]` one an array constant, and a nullable `T?` one also takes `null`. The
 * pipeline checks the written ones against the declaration (unknown name, wrong type, missing
 * value are diagnostics) and hands the factory a PassArgs with every parameter set: the written
 * value or the default the declaration evaluates once, where it is.
 *
 * One type is not a constant: a function parameter (`cost: (n: Node, inputs: float[]) => float`)
 * takes the *function value* its word names, written `<module>::<function>` -- the same value
 * `rewrite::extract<cost>` takes. The pipeline resolves the name while it reads the call, so a
 * name that is no function is a diagnostic of the call at the position of the word, and the pass
 * reads the value back with `getFunction`, which answers the value itself and never the text.
 * A function parameter has no default: every call writes it.
 */

#pragma once

#include "base.h"

#include "camel/core/oper_id.h"

#include <cstdint>
#include <functional>
#include <map>
#include <memory>
#include <string>
#include <string_view>
#include <variant>
#include <vector>

enum class PassParamType { Bool, Int, Float, String, IntArray, RuleArray, Function };

/// The type as a declaration writes it, with the `?` a nullable parameter carries: `bool`, `int`,
/// `float`, `string`, `int[]`, `int[]?`, `Rule[]`, `function`.
std::string passParamTypeName(PassParamType type, bool nullable = false);

/// `std::monostate` is `null`: the value of a parameter declared `T?` that no word gave and that
/// the declaration's default does not fill either.
using PassParamValue =
    std::variant<bool, int64_t, double, std::string, std::vector<int64_t>, std::monostate>;

/// A value as the declaration's type writes it: `true`, `5`, `1.5`, `"x"`, `[0, 1]`, and `null`
/// for the value a nullable parameter has when it is not there.
std::string passParamValueText(const PassParamValue &value);

struct PassParam {
    std::string name;
    PassParamType type = PassParamType::Bool;
    PassParamValue defaultValue;
    std::string doc;
    /// A parameter without a default: the pipeline must write it.
    bool required = false;
    /// The declaration wrote `T?`: `null` is a value of this parameter, so leaving it out is not
    /// the same as a parameter that has no value at all.
    bool nullable = false;
    /// The type as the declaration wrote it, when that says more than `type` does: a function
    /// parameter's `(n: Node, inputs: float[]) => float`. Empty for the scalar types, whose name
    /// `passParamTypeName` gives.
    std::string written = {};
};

/// A function-valued parameter, resolved: the qualified name as the call wrote it and the
/// function value it names.
struct PassFunction {
    std::string name; // `<module>::<function>`, as written
    slot_t value = 0; // the function value (`::Function *`)
    /// The function's type, as the library declares it (`(n: Node, inputs: float[]) => float` for
    /// `rules::nodes`): what a pass hands on when it gives the value to something that calls it,
    /// rather than calling it itself (`rewrite::extract` builds a cost model over the value).
    camel::core::type::Type *type = nullptr;
    /// Keeps the value alive, and where it is after every safepoint, while this argument lives.
    /// The pipeline makes it; a pass only reads `value`.
    std::shared_ptr<void> root;
};

/// A rule-set parameter, resolved: the qualified call the default wrote and the `Rule[]` value its
/// function answered. A rule set is a value and not a constant, so the pipeline calls the function
/// the default names once, while it reads the pipeline, and hands the pass the value: no word on
/// the command line writes one, and a pass reads `value` (a rooted `Rule[]`).
/// A default that names no callable function is refused while the pipeline is read (a
/// `ParamProblem` with a diagnostic), never turned into an empty set: a pass that ran no laws
/// because the pipeline could not resolve them would say nothing and pass as a green run.
struct PassRuleSet {
    std::string name; // `<module>::<function>()`, as the default wrote it
    slot_t value = 0; // the `Rule[]` value
    /// Keeps the value alive, and where it is after every safepoint, while this argument lives.
    std::shared_ptr<void> root;
};

/// The parameters of one pass invocation, defaults filled in. Asking for a name the pass did
/// not declare, or with the wrong type, is a defect of the pass and throws std::logic_error.
class PassArgs {
  public:
    bool getBool(const std::string &name) const;
    int64_t getInt(const std::string &name) const;
    double getFloat(const std::string &name) const;
    const std::string &getString(const std::string &name) const;
    const std::vector<int64_t> &getIntArray(const std::string &name) const;
    /// Whether the value is `null`: the parameter is declared `T?` and no word gave it, or the
    /// word `null` did. Every getter above refuses a `null` value, so a parameter that may be
    /// null is asked this first.
    bool isNull(const std::string &name) const;
    /// The names this invocation carries, in name order: every parameter of the declaration, the
    /// written ones and the ones that fell back to their default.
    std::vector<std::string> names() const;
    /// The value as the declaration's type writes it (`[0, 1]`, `null`, `"x"`, `5`).
    std::string text(const std::string &name) const;
    /// Whether the pipeline wrote the parameter (as against the default being used).
    bool given(const std::string &name) const;

    /// The function a function-valued parameter was resolved to: its value, and the qualified name
    /// the call wrote. Throws std::logic_error when the parameter was never resolved, which is a
    /// defect of the pass (it does not fall back to the text: the text is not the value).
    const PassFunction &getFunction(const std::string &name) const;
    /// Whether this parameter was resolved to a function value, for a pass that reads the
    /// parameters a declaration gave without knowing their types one by one.
    bool isFunction(const std::string &name) const;

    /// The rule set a `Rule[]` parameter was resolved to: its value, and the qualified call the
    /// default wrote. Throws std::logic_error when the parameter was never resolved.
    const PassRuleSet &getRuleSet(const std::string &name) const;
    /// Whether this parameter was resolved to a rule set.
    bool isRuleSet(const std::string &name) const;

    /// Used by the pipeline parser and by tests.
    void set(const std::string &name, PassParamValue value, bool written);
    /// Used by the pipeline, when it resolves a function-valued parameter.
    void setFunction(const std::string &name, PassFunction function);
    /// Used by the pipeline, when it resolves a rule-set parameter.
    void setRuleSet(const std::string &name, PassRuleSet rules);

  private:
    const PassParamValue &at(const std::string &name) const;
    std::map<std::string, PassParamValue> values_;
    std::map<std::string, bool> written_;
    std::map<std::string, PassFunction> functions_;
    std::map<std::string, PassRuleSet> ruleSets_;
};

using PassMaker = std::function<std::unique_ptr<GraphIRPass>(
    const camel::core::context::context_ptr_t &, const PassArgs &)>;

/// A parameter value the declaration's type accepted and the pass itself refuses: which parameter,
/// the value as written, what it should have been, and the sentence. The pipeline turns it into a
/// diagnostic at the word that carried the value (`parameterDiagnostic`), so the rule is the
/// pass's and the position is the pipeline's.
struct ParamRefusal {
    std::string name;
    std::string text;
    std::string expected;
    std::string reason;
};

/// What a pass contributes to the pipeline: how to make it. Its name, documentation and
/// parameters are the standard library's declaration, not a second declaration in C++.
struct PassDescriptor {
    PassMaker make;
    /// The parameters of a pass with no `.cml` declaration to read them from: a test-only pass, or a
    /// pass written in Camel, whose declaration is the `with` list of the function itself. A
    /// built-in pass's parameters are its declaration's `with` list, and the pipeline never reads
    /// this field for one.
    std::vector<PassParam> params;
    /// The pass reads tag facts (node attributes, numeric permissions, `read_by`); a tag's
    /// `read_by` names it. `registerModulePass` registers such a pass in the tag reader
    /// registry, which the `TagHasNoReader` warning consults (camel/core/tags.h).
    bool readsTags = false;
    /// The values the declaration's type let through and the pass cannot use, checked while the
    /// pipeline is read: the pass says what its own parameters mean, and the refusal carries the
    /// word that wrote the value. Null when the pass has no such rule.
    std::function<std::optional<ParamRefusal>(const PassArgs &)> checkParams;
};

/// Wraps a factory of a pass without parameters.
PassDescriptor passWithoutParameters(PassFactory factory);

/// Registers the implementation of a pass under the **operator's URI** (`std:opt`, `std:cxx::cse`,
/// `tensor:fuse`), not the source name a pipeline writes: the name, documentation and parameters
/// are the module's declaration, and the declaration is the one place a name and a URI meet
/// (`#op('module:name')`). A pass no declaration covers -- a test-only pass, a pass written in
/// Camel -- names its operator by its own `module:name`.
///
/// The kernel is filed with the executor layer (`installPassKernelRegistry` in `executor.cpp`),
/// which is where the executors live and where a pass written in C++ has its one implementation.
/// The store that keeps it belongs to exec, so the dependency runs exec -> kernel and not back; a
/// registration that arrives before the executor layer is initialised is held here and handed over
/// when the registry is installed.
void registerModulePass(const std::string &operatorUri, PassDescriptor descriptor);

/// The kernel filed for the operator `pass`, or null when nothing registered one: the pass the
/// operator names is a declaration the core has no implementation for.
///
/// The URI is asked of the operator table and the kernel of the registry the executor layer
/// installed: the operator is the identity a call carries (`OperId`), so a reader that already
/// holds an id asks by id and does not spell the name again.
std::shared_ptr<const PassDescriptor> passKernelOf(camel::core::OperId pass);

/// One filed kernel: the operator URI it was registered under, and what implements it.
struct PassKernelEntry {
    std::string uri;
    std::shared_ptr<const PassDescriptor> kernel;
};

/// The three questions the kernel module asks about a native pass's kernel, answered by the exec
/// layer where the executors live (`installPassKernelRegistry` in `executor.cpp`): the kernel keeps
/// no store of its own.
struct PassKernelRegistry {
    /// The kernel filed under `uri`, or null.
    std::shared_ptr<const PassDescriptor> (*lookup)(const std::string &uri);
    /// Files `kernel` under `uri`; false when one is already filed there (the first registration is
    /// the pass's fact, a second one is not a second fact).
    bool (*record)(const std::string &uri, std::shared_ptr<const PassDescriptor> kernel);
    /// Every filed kernel, in the order the registrations arrived.
    void (*enumerate)(std::vector<PassKernelEntry> &out);
};

/// Installs the registry, and hands it the registrations that arrived before it existed.
void setPassKernelRegistry(const PassKernelRegistry *registry);

/// The lookup a pass's kernel is resolved through, installed by the executor layer where the
/// executors live: a pass written in C++ is a native operator, and its one implementation is the
/// table of the protocol's executor. The kernel declares the question and never answers it, so the
/// dependency runs exec -> kernel and not back.
using PassKernelLookup = std::shared_ptr<const PassDescriptor> (*)(
    const camel::core::context::context_ptr_t &ctx, const std::string &operatorUri);

/// Installs the lookup (`ExecutorManager` does this when the executor layer is initialised).
void setPassKernelLookup(PassKernelLookup lookup);

/// Whether the executor layer has installed the lookup: a resolution that asks before it is
/// installed is a wiring mistake, and the answer is reported rather than defaulted.
bool passKernelLookupInstalled();

/// What the standard library answers for a pass written in Camel: the `with` list of the function,
/// which is that pass's declaration (a `.cml` declaration file is not where it lives), and the
/// maker of the pass itself. It is the same pair every pass of the core is resolved to, so the
/// pipeline binds and checks a Camel pass's parameters the way it binds and checks anyone's: the
/// only thing the library answers differently is who makes the pass -- a Camel function applied
/// lexically, not a kernel.
struct CamelPassDescriptor {
    PassDescriptor descriptor;
    std::vector<PassParam> params;
    /// Records the tags the pass's function declares it reads (`#reads(...)`). The library fills
    /// this in because it is the layer that knows the module and the function; the registry and
    /// the rule that writes the reader are the kernel's, and the kernel calls this once a word has
    /// resolved. It is a callback and not a name so that the tag registry stays where it is: the
    /// library says which pass, not where readers are kept.
    ///
    /// Calling it again is harmless: it writes a reader set, so a second call records the same
    /// reader. No caller guards against that by counting calls.
    std::function<void()> declareTagReads;
};

/// The lookup a pass written in Camel is resolved through, installed by the standard library,
/// which is where the applier and the library compiler live: the kernel can read a module's pass
/// as a declaration and cannot build one. The lookup answers with that pair for `word`, or with
/// nothing when the word is no Camel pass of a module that is there.
///
/// Not installed is not an error and not a fallback: a word no declaration names and no library
/// answers for is **not a pass**, so the resolution returns empty and the caller answers with its
/// unresolved-pass diagnostic. That is the answer an unknown name gets -- `throwUnresolvedPass`
/// writes one sentence whether the word names nothing at all or names a Camel pass nothing can
/// build -- and it must stay one sentence: a reader of a refused pipeline is not asked to tell
/// "no such pass" from "no maker for it".
using CamelPassDescriptorLookup = std::optional<CamelPassDescriptor> (*)(
    const std::string &word, const camel::core::context::context_ptr_t &ctx);

/// Installs the lookup (`std::exec`'s executor layer does this where the standard library is
/// linked). The getter answers null when nothing is installed, which `resolvePass` reads as "this
/// word is not a pass".
void setCamelPassDescriptorLookup(CamelPassDescriptorLookup lookup);
CamelPassDescriptorLookup camelPassDescriptorLookup();

/// The kernel of `operatorUri`, answered by the executor layer. There is no fallback: a tree that
/// asked before the lookup was installed gets a `PassInternalError` (a run that resolved a pass
/// without its executor is a wiring mistake, not a pass nobody implemented).
std::shared_ptr<const PassDescriptor>
lookupPassKernel(const camel::core::context::context_ptr_t &ctx, const std::string &operatorUri);

/// Splits a comma-separated pass list (`--passes std::opt safe_fp=true,std::fvm`) at the commas
/// outside string literals. Entries are trimmed; empty ones are dropped.
std::vector<std::string> splitPassList(std::string_view text);

/// Groups the words of a pipeline into specifications: a word with `=` is a parameter of the
/// pass before it, and every other word starts a new pass. `first` is the first word that is a
/// pass (the positional input file is not).
std::vector<std::string> groupPassWords(const std::vector<std::string> &words, size_t first = 0);
