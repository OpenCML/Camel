// Copyright (c) the OpenCML Organization
// SPDX-License-Identifier: MIT

#include "camel/execute/pass.h"
#include "camel/common/scope.h"
#include "camel/core/context/context.h"
#include "camel/core/context/context_runtime_facts.h"
#include "camel/core/context/frame_activities.h"
#include "camel/core/debug_breakpoint.h"
#include "camel/core/error/diagnostics.h"
#include "camel/core/error/diagnostics/messages/semantic.h"
#include "camel/core/mm.h"
#include "camel/core/module/module.h"
#include "camel/core/node_attrs.h"
#include "camel/core/operator_table.h"
#include "camel/core/process_exit.h"
#include "camel/core/resource_semantics.h"
#include "camel/core/rtdata/func.h"
#include "camel/core/slot.h"
#include "camel/core/source/manager.h"
#include "camel/core/tags.h"
#include "camel/core/trace.h"
#include "camel/core/type/composite/tuple.h"
#include "camel/execute/entry_args.h"
#include "camel/execute/observer.h"
#include "camel/execute/pass/registration.h"
#include "camel/runtime/core_facts.h"
#include "camel/runtime/definitions.h"
#include "camel/runtime/draft_session.h"
#include "camel/runtime/effect_liveness.h"
#include "camel/runtime/effects.h"
#include "camel/runtime/frozen_resource_owner.h"
#include "camel/runtime/graph.h"
#include "camel/runtime/graph_limits.h"
#include "camel/runtime/program.h"
#include "camel/runtime/program_graph_hold.h"
#include "camel/runtime/program_hold.h"
#include "camel/runtime/reachable.h"
#include "camel/runtime/resources.h"
#include "camel/runtime/writings.h"
#include "camel_pass.h"
#include "pass_declarations.h"
#include "pass_spec.h"

#include "camel/utils/assert.h"
#include "camel/utils/log.h"
#include "camel/utils/phase_timer.h"

#include <algorithm>
#include <atomic>
#include <cstdlib>
#include <format>
#include <iostream>
#include <map>
#include <memory>
#include <mutex>
#include <optional>
#include <set>
#include <sstream>
#include <stdexcept>
#include <unordered_map>
#include <unordered_set>

using namespace camel::core::error;
using namespace camel::core::context;
#include "camel/execute/pass/detail/resolve.h"
#include "camel/graph/graph_view.h"
#include "camel/runtime/env_table.h"

using ::camel::execute::ResolvedPass;

using camel::runtime::GCGraph;

namespace {

std::string trimText(std::string_view value) {
    const auto first = value.find_first_not_of(" \t\r\n");
    if (first == std::string_view::npos)
        return {};
    const auto last = value.find_last_not_of(" \t\r\n");
    return std::string(value.substr(first, last - first + 1));
}

/// The name of a specification, parameters removed: the words after the first are the
/// `key=value` parameters.
std::string specName(const std::string &spec) {
    const auto end = spec.find_first_of(" \t\r\n");
    return trimText(end == std::string::npos ? spec : spec.substr(0, end));
}


/// The scheduling pass `std::run` stands for: "run this program", written by a pipeline that does
/// not care which back end runs it. The name is the declaration's, like every other pass name;
/// what this file holds is the target that declaration runs the program through. The run
/// configuration (`.opencmlrc`'s `passes.run`) may name another scheduling pass, and a front end
/// that reads one stores it here; `runPassTarget` answers it, and it is the only value the step
/// hands the program to.

std::string &runPassTargetOverride() {
    static std::string target;
    return target;
}

/// The lifetime of one pass execution, and the owner of the loop activities that execution leaves
/// unfinished. A pass can end by returning a program, by an error value, or by throwing one of the
/// exceptions a scheduling run raises; a scheduling run inside it can end in any of those ways too,
/// and its unfinished loops have already opened activities on frames that are about to be freed.
/// The scope puts that cleanup at the pass entry so no exit path can forget it.
///
/// A pass can run another pass (`applyRegisteredPass`), and a pass call in a running program runs
/// another pass as well. Those executions run on the table of the context whose pass they are; the
/// table counts them, so only the outermost execution of that context drops its activities, and an
/// execution in another context has its own table and count. A scope with no context owns no table
/// and leaves the cleanup to a scope that has one.
class PassExecutionScope {
  public:
    explicit PassExecutionScope(const context_ptr_t &ctx)
        : activities_(ctx ? &ctx->frameActivities() : nullptr) {
        if (activities_ != nullptr) {
            activities_->enterPass();
        }
    }
    ~PassExecutionScope() {
        if (activities_ != nullptr) {
            activities_->leavePass();
        }
    }
    PassExecutionScope(const PassExecutionScope &)            = delete;
    PassExecutionScope &operator=(const PassExecutionScope &) = delete;

  private:
    camel::core::context::FrameActivities *activities_ = nullptr;
};

} // namespace

// -----------------------------------------------------------------------------
// Pass snapshot hook — unconditional (release included). See snapshot.h for the
// contract; modeled on DebugBreakpoint's GIR node slot.
// -----------------------------------------------------------------------------
namespace {

std::atomic<PassSnapshotHandler> &passSnapshotHandlerSlot() {
    static std::atomic<PassSnapshotHandler> slot{nullptr};
    return slot;
}

std::atomic<void *> &passSnapshotUserDataSlot() {
    static std::atomic<void *> slot{nullptr};
    return slot;
}

} // namespace

void setPassSnapshotHandler(PassSnapshotHandler handler, void *userData) {
    if (handler) {
        // Publish userData before the handler so an acquire-load of the handler
        // guarantees the matching userData store is visible.
        passSnapshotUserDataSlot().store(userData, std::memory_order_release);
        passSnapshotHandlerSlot().store(handler, std::memory_order_release);
    } else {
        // Clearing: drop the handler first so no new call observes a half-cleared pair.
        passSnapshotHandlerSlot().store(nullptr, std::memory_order_release);
        passSnapshotUserDataSlot().store(nullptr, std::memory_order_release);
    }
}

// -----------------------------------------------------------------------------
// Warnings raised by passes (see pass/warnings.h).
// -----------------------------------------------------------------------------
namespace {

/// The warnings of one context: those raised so far, and how many were handed to the handler.
/// Held as a pass fact, so it lives and dies with the context.
struct PassWarningState {
    mutable std::vector<Diagnostic> raised;
    mutable size_t delivered = 0;
};

constexpr const char *kPassWarningsFactKey = "pass.warnings";

const PassWarningState &passWarningStateOf(Context &ctx) {
    auto state =
        std::static_pointer_cast<const PassWarningState>(ctx.passFact(kPassWarningsFactKey));
    if (!state) {
        state = std::make_shared<PassWarningState>();
        ctx.setPassFact(kPassWarningsFactKey, state);
    }
    return *state;
}

std::atomic<PassWarningHandler> &passWarningHandlerSlot() {
    static std::atomic<PassWarningHandler> slot{nullptr};
    return slot;
}

std::atomic<void *> &passWarningUserDataSlot() {
    static std::atomic<void *> slot{nullptr};
    return slot;
}

/// Hands the warnings raised since the last call to the handler, as raised by pass `name`.
void deliverPassWarnings(Context &ctx, const std::string &name) {
    const PassWarningState &state = passWarningStateOf(ctx);
    if (state.delivered >= state.raised.size()) {
        return;
    }
    std::vector<Diagnostic> fresh(
        state.raised.begin() + static_cast<std::ptrdiff_t>(state.delivered),
        state.raised.end());
    state.delivered = state.raised.size();
    std::vector<Diagnostic> promoted;
    for (auto it = fresh.begin(); it != fresh.end();) {
        it->stage = "pass:" + specName(name);
        if (it->severity == Severity::Error) {
            promoted.push_back(std::move(*it));
            it = fresh.erase(it);
        } else {
            ++it;
        }
    }
    if (!fresh.empty()) {
        if (PassWarningHandler handler = passWarningHandlerSlot().load(std::memory_order_acquire)) {
            handler(name.c_str(), fresh, passWarningUserDataSlot().load(std::memory_order_acquire));
        }
    }
    // A warning made an error on the command line (-Werror) is an error of the pipeline: it
    // goes to the run-time sink, where the driver finds it and stops before the next pass.
    for (Diagnostic &error : promoted) {
        error.persisted = false;
        ctx.rtmDiags()->add(std::move(error));
    }
}

} // namespace

void raisePassWarning(
    Context &ctx, RuntimeDiag diag, camel::source::origin_id_t origin, const std::string &detail) {
    // Built against a sink of its own: the position is resolved through the context's sources,
    // and the run-time error sink stays free of warnings.
    Diagnostics sink("", "", ctx.sourceContext());
    auto builder = sink.of(diag);
    if (origin != camel::source::kInvalidOriginId) {
        builder.atOrigin(origin);
    }
    Diagnostic warning = builder.commit(detail);
    if (warning.suppressed) {
        return; // switched off on the command line (-Wno-<name>)
    }
    const PassWarningState &state = passWarningStateOf(ctx);
    const std::string text        = warning.toText();
    for (const Diagnostic &known : state.raised) {
        if (known.toText() == text) {
            return;
        }
    }
    state.raised.push_back(std::move(warning));
}

void setPassWarningHandler(PassWarningHandler handler, void *userData) {
    if (handler) {
        passWarningUserDataSlot().store(userData, std::memory_order_release);
        passWarningHandlerSlot().store(handler, std::memory_order_release);
    } else {
        passWarningHandlerSlot().store(nullptr, std::memory_order_release);
        passWarningUserDataSlot().store(nullptr, std::memory_order_release);
    }
}

namespace {

/// The registrations that arrived before the executor layer installed its registry, and the
/// registry itself. The kernel resolves a pass's name to its operator here, at the boundary, and
/// files the kernel through this gate: what keeps a kernel is the executor layer, and the gate only
/// holds a registration until that layer is initialised (a module's load can run before it).
struct PassKernelGate {
    std::mutex mutex;
    const PassKernelRegistry *registry = nullptr;
    std::vector<PassKernelEntry> pending;
};

PassKernelGate &passKernelGate() {
    static PassKernelGate gate;
    return gate;
}

std::shared_ptr<const PassDescriptor> filedPassKernel(const std::string &uri) {
    PassKernelGate &gate               = passKernelGate();
    const PassKernelRegistry *registry = nullptr;
    {
        std::lock_guard lock(gate.mutex);
        registry = gate.registry;
        if (registry == nullptr) {
            for (const PassKernelEntry &entry : gate.pending) {
                if (entry.uri == uri) {
                    return entry.kernel;
                }
            }
        }
    }
    return registry == nullptr || registry->lookup == nullptr ? nullptr : registry->lookup(uri);
}

/// Files `kernel` under `uri`; false when one is already filed there.
bool filePassKernel(const std::string &uri, std::shared_ptr<const PassDescriptor> kernel) {
    PassKernelGate &gate               = passKernelGate();
    const PassKernelRegistry *registry = nullptr;
    {
        std::lock_guard lock(gate.mutex);
        registry = gate.registry;
        if (registry == nullptr) {
            for (const PassKernelEntry &entry : gate.pending) {
                if (entry.uri == uri) {
                    return false;
                }
            }
            gate.pending.push_back({uri, std::move(kernel)});
            return true;
        }
    }
    return registry->record == nullptr || registry->record(uri, std::move(kernel));
}

void enumeratePassKernels(std::vector<PassKernelEntry> &out) {
    PassKernelGate &gate               = passKernelGate();
    const PassKernelRegistry *registry = nullptr;
    {
        std::lock_guard lock(gate.mutex);
        registry = gate.registry;
        if (registry == nullptr) {
            out = gate.pending;
            return;
        }
    }
    if (registry->enumerate != nullptr) {
        registry->enumerate(out);
    }
}

} // namespace

void setPassKernelRegistry(const PassKernelRegistry *registry) {
    PassKernelGate &gate = passKernelGate();
    std::vector<PassKernelEntry> pending;
    {
        std::lock_guard lock(gate.mutex);
        gate.registry = registry;
        pending       = std::move(gate.pending);
        gate.pending.clear();
    }
    if (registry == nullptr || registry->record == nullptr) {
        return;
    }
    for (const PassKernelEntry &entry : pending) {
        registry->record(entry.uri, entry.kernel);
    }
}

void registerModulePass(const std::string &path, PassDescriptor descriptor) {
    // The name is resolved to the operator here, at the boundary, and nowhere else: the operator
    // table holds one entry per operator, not one per spelling, and the kernel is filed with the
    // executor layer under that operator's URI -- the store of implementations lives there.
    auto &table                  = camel::core::OperatorTable::instance();
    const camel::core::OperId id = table.intern(path);
    static_cast<void>(id);
    // One operator, one kernel: the first registration is the pass's fact, and a second one is not
    // a second fact. A pass may register from a module's load path (`registerExtractPass` in
    // `src/stdlib/rewrite/module.cpp`), which runs once per module instance, so a module that loads
    // twice re-states the kernel it already contributed; that is ignored rather than fatal, because
    // aborting here would put a mine in the loader for a case that is only the same fact said
    // twice.
    if (!filePassKernel(path, std::make_shared<const PassDescriptor>(std::move(descriptor)))) {
        // A debug reading of the ignored registration, so a kernel that really is contended is
        // visible while the question is being asked. Release says nothing: the kernel that stands
        // is the same one either way.
#ifndef NDEBUG
        std::fprintf(
            stderr,
            "camel: pass kernel registered twice: %s (the first registration stands)\n",
            path.c_str());
#endif
        return;
    }
}

void registerModulePass(const std::string &path, PassFactory factory) {
    registerModulePass(path, passWithoutParameters(std::move(factory)));
}

std::shared_ptr<const PassDescriptor> passKernelOf(camel::core::OperId pass) {
    // The list path, and nothing else: this is "which operators have a kernel", asked of the
    // registry the executor layer installed. Resolution does not come through here (see
    // findImplementation).
    if (pass == camel::core::kNoOper) {
        return nullptr;
    }
    return filedPassKernel(std::string(camel::core::OperatorTable::instance().uri(pass)));
}

namespace {

std::atomic<PassKernelLookup> &passKernelLookupSlot() {
    static std::atomic<PassKernelLookup> slot{nullptr};
    return slot;
}

} // namespace

bool passKernelLookupInstalled() {
    return passKernelLookupSlot().load(std::memory_order_acquire) != nullptr;
}

void setPassKernelLookup(PassKernelLookup lookup) {
    passKernelLookupSlot().store(lookup, std::memory_order_release);
}

namespace {

std::atomic<CamelPassDescriptorLookup> &camelPassDescriptorLookupSlot() {
    static std::atomic<CamelPassDescriptorLookup> slot{nullptr};
    return slot;
}

} // namespace

CamelPassDescriptorLookup camelPassDescriptorLookup() {
    return camelPassDescriptorLookupSlot().load(std::memory_order_acquire);
}

/// Installs the lookup `resolvePass` asks for a word no declaration names. Not installed leaves the
/// word a non-pass, which is the unresolved-pass answer.
void setCamelPassDescriptorLookup(CamelPassDescriptorLookup lookup) {
    camelPassDescriptorLookupSlot().store(lookup, std::memory_order_release);
}

std::shared_ptr<const PassDescriptor>
lookupPassKernel(const context_ptr_t &ctx, const std::string &operatorUri) {
    const PassKernelLookup lookup = passKernelLookupSlot().load(std::memory_order_acquire);
    if (lookup == nullptr) {
        // Reported, not defaulted: a resolution with no installed lookup is a wiring mistake, and a
        // silent nullptr would read as "this pass has no implementation".
        if (ctx) {
            ctx->rtmDiags()
                ->of(RuntimeDiag::PassInternalError)
                .commit(
                    operatorUri,
                    "the executor layer's pass kernel lookup is not installed: the kernel of a "
                    "pass "
                    "written in C++ is answered by the executor of its protocol, and no executor "
                    "layer has said which one");
        }
        return nullptr;
    }
    return lookup(ctx, operatorUri);
}

namespace {

/// The operator a pass's declaration names: the URI the declaration writes (`from 'module:name'`)
/// when it writes one, and its own `module:name` otherwise (pass_declarations.h). This is the one
/// derivation of the URI a kernel is filed under from the name a pipeline writes; the module is the
/// part before the first `::` and the function is what follows (`cxx::cse` keeps its `::`, which is
/// inside the name).
std::string operatorUriOf(
    const std::string &module, const std::string &function,
    const camel::execute::detail::PassDeclaration *declaration) {
    if (declaration != nullptr && declaration->operatorUri.has_value()) {
        return *declaration->operatorUri;
    }
    return module + ":" + function;
}

/// The operator an operator URI is, resolved here and nowhere else: the operator table answers what
/// the URI is. A URI the table does not know is not interned -- asking whether a name is a pass
/// must not make it one -- so a reader that needs the operator a name stands for, and a reader that
/// only asks whether the name is a pass at all, ask the same question here.
std::optional<camel::core::OperId> resolvePassOperator(const std::string &operatorUri) {
    const auto id = camel::core::OperatorTable::instance().lookup(operatorUri);
    if (!id.has_value() || *id == camel::core::kNoOper) {
        return std::nullopt;
    }
    return id;
}

/// The kernel bound to the operator the function `module::function` declares, whichever side of the
/// core it belongs to. The name, documentation and parameters are the declaration's; this answers
/// only which function implements it. The name is resolved to the operator at this boundary
/// (`operatorUriOf` then `resolvePassOperator`) and the table is asked by id (`passKernelOf`); an
/// operator the table does not know has no kernel, and this does not add one.
std::shared_ptr<const PassDescriptor> findImplementation(
    const context_ptr_t &ctx, const std::string &module, const std::string &function,
    const camel::execute::detail::PassDeclaration *declaration) {
    const std::string uri = operatorUriOf(module, function, declaration);
    const auto id         = resolvePassOperator(uri);
    if (!id.has_value()) {
        return nullptr;
    }
    // A pass written in C++ is a native operator, and its one implementation is the kernel the
    // executor of its protocol holds; the kernel asks the executor layer through the installed
    // lookup, with no fallback to the operator's entry.
    if (std::shared_ptr<const PassDescriptor> kernel = lookupPassKernel(ctx, uri)) {
        return kernel;
    }
    if (!passKernelLookupInstalled()) {
        return nullptr; // reported by lookupPassKernel: no default is taken
    }
    // Transitional: a pass written in Camel has no protocol executor, so the executor layer answers
    // nothing for it and its kernel is still the operator entry registration `camel_pass.cpp`
    // makes. That registration and this read are removed together with the bridge (step 4).
    return passKernelOf(*id);
}

/// The same question where the caller has no context: the lookup is still the one the executor
/// layer installed, and an empty context is passed through as it is (the executor layer answers
/// null for it, and no fallback to the operator's entry is taken).
std::shared_ptr<const PassDescriptor> findImplementation(
    const std::string &module, const std::string &function,
    const camel::execute::detail::PassDeclaration *declaration) {
    return findImplementation(context_ptr_t{}, module, function, declaration);
}

/// A pass a name resolves to: how to make it and the parameters its declaration gives. The
/// declaration is the standard library's; a pass written in Camel's is its signature's `with`
/// list.
struct FoundPass {
    PassDescriptor descriptor;
    std::vector<PassParam> params;
    /// A declaration that exists but whose applicability condition does not hold.
    std::string inapplicable;
    /// The module's declarations could not be read (its file does not parse): the sentence the
    /// report gives, and the location of the parser's first error. This is the same answer pass
    /// resolution gives a pass library that does not compile, and it is where the declaration
    /// reader's failure arrives: it is a diagnostic against the module, not an exception.
    std::string problem;
    std::optional<DiagLabel> problemLocation;
};

/// Resolves a pass name to its declaration and implementation. Every pass is resolved the same
/// way, by the module it belongs to and the name of the function its declaration gives: the
/// declaration supplies the name, documentation, parameters and applicability; the registry
/// supplies only the kernel. `ctx` locates the standard library and the pass modules; a name
/// without one is a name the pipeline cannot resolve.
std::optional<FoundPass> findDescriptor(const context_ptr_t &ctx, const std::string &name) {
    // The written name is the pass's name: it is resolved through the operator its declaration
    // names, and nothing else answers for it.
    const auto candidateFor = [&](const std::string &written) -> std::optional<FoundPass> {
        std::string module;
        std::string function;
        if (written.rfind("std::", 0) == 0) {
            module   = "std";
            function = written.substr(5);
        } else if (const size_t separator = written.find("::"); separator != std::string::npos) {
            module   = written.substr(0, separator);
            function = written.substr(separator + 2);
        } else {
            // A bare name is the core's: `camel m.cml opt` is `std::opt`.
            module   = "std";
            function = written;
        }
        if (function.empty()) {
            return std::nullopt;
        }
        const std::string path = module + "::" + function;
        // The module's declaration file is read before the pass is looked for in it. A file that
        // does not parse is a diagnostic against that module -- the same one the module loader
        // would give -- and this is where that answer is carried: the report below turns it into
        // the `InvalidPassParameter` a pass library that does not compile already gets.
        if (auto problem = camel::execute::detail::declarationProblem(module, ctx)) {
            FoundPass found;
            found.problem         = std::move(problem->text);
            found.problemLocation = std::move(problem->location);
            return found;
        }
        const auto *declaration =
            camel::execute::detail::findPassDeclaration(module, function, ctx);
        // The name is resolved to the operator in one place: the declaration names it
        // (`from 'module:name'`, design principles 9.4) and a declaration that writes none names
        // its operator by its own `module:name` (`operatorUriOf`); a pass no declaration covers --
        // a test-only pass, a pass written in Camel -- names its own. The kernel is filed on that
        // operator's entry, so the table is asked by id from here on, and a program that calls the
        // pass as a function holds the same id and asks without spelling the name again.
        auto implementation = findImplementation(ctx, module, function, declaration);
        FoundPass found;
        if (!declaration) {
            // A pass with no declaration in a `.cml` file: a test-only pass, or a pass written in
            // Camel, whose declaration is the `with` list of the function itself. Its parameters
            // are the registration's.
            if (!implementation) {
                return std::nullopt;
            }
            found.descriptor = *implementation;
            found.params     = implementation->params;
            return found;
        }
        found.params = declaration->params;

        if (!passDeclarationApplies(*declaration, found.inapplicable)) {
            found.inapplicable = path + ": " + found.inapplicable;
            return found;
        }
        // A declaration with no kernel is a pass the language declares and nothing implements;
        // the unknown-pass answer is the right one, and the guard keeps the two in step.
        if (!implementation) {
            return std::nullopt;
        }
        found.descriptor = *implementation;
        return found;
    };
    if (auto written = candidateFor(name)) {
        return written;
    }
    // The written name is the pass's name: a pipeline writes the one name every pass has.
    return std::nullopt;
}

/// Resolves the function-valued parameters of one call: the word names a function of a library
/// module (`<module>::<function>`, the module being the path the name lies on, as
/// camel/core/ref.h states it), and the value the pass reads is that function. The function is
/// compiled as the program the store keeps for it (its entry graph has the function's own
/// signature and computes the library's module-level values first), and the pass receives a
/// function value over that program, rooted by the PassArgs for as long as the arguments live.
/// A name that is no function is refused here, while the pipeline is still being read, so the
/// report carries the position of the word (camel/execute/pass/params.h).
std::optional<camel::execute::detail::ParamProblem> bindFunctionValues(
    const std::vector<PassParam> &declared, const camel::execute::detail::ParsedSpec &parsed,
    PassArgs &args, const context_ptr_t &ctx) {
    using camel::execute::detail::ParamProblem;
    using camel::execute::detail::ParamProblemKind;
    for (const PassParam &param : declared) {
        if (param.type != PassParamType::Function || args.isNull(param.name)) {
            continue;
        }
        const std::string written = args.getString(param.name);
        const auto refuse         = [&](std::string text) {
            ParamProblem problem;
            problem.kind = ParamProblemKind::Syntax;
            problem.name = param.name;
            problem.text = std::move(text);
            for (const auto &word : parsed.params) {
                if (word.key == param.name) {
                    // The value, not the whole word: the name is not what is wrong.
                    problem.column = word.column + word.key.size() + 1;
                    problem.length = word.raw.size();
                    break;
                }
            }
            return problem;
        };
        if (ctx == nullptr) {
            return refuse(std::format(
                "the parameter '{}' names the function '{}', and there is no context to resolve it "
                "in",
                param.name,
                written));
        }
        // The word is a qualified name, and what one is the runtime's own rule states
        // (camel/core/ref.h): the last segment is the name, the segments before it are the path
        // the name lies on. The path is the library module's name here, and the module loader
        // spells a module name with '.' (Context::importModule, ModuleResolver::splitLookup): the
        // module named `std.cost` is the file std/cost.cml, so the word that names its `default`
        // is `std::cost::default` -- not a function `cost::default` of a module `std`, which is
        // what splitting at the first `::` would have read, and would have failed to resolve.
        Reference named;
        try {
            named = Reference(written);
        } catch (const std::exception &) {
            return refuse(std::format(
                "the parameter '{}' takes a function value, written <module>::<function>; '{}' "
                "names no function",
                param.name,
                written));
        }
        bool wellFormed = !named.plain() && !named.ident().empty();
        for (const std::string &segment : named.paths()) {
            wellFormed = wellFormed && !segment.empty();
        }
        if (!wellFormed) {
            return refuse(std::format(
                "the parameter '{}' takes a function value, written <module>::<function>; '{}' "
                "names no function",
                param.name,
                written));
        }
        std::string module;
        for (const std::string &segment : named.paths()) {
            module += segment;
            module += '.';
        }
        module.pop_back();
        const std::string function = named.ident();
        std::string problem;
        std::optional<DiagLabel> where;
        camel::runtime::DefinitionStore::LibraryLookup lookup;
        const auto found = ctx->definitions().libraryFunction(
            module, function, problem, &where, &lookup);
        if (!found) {
            return refuse(std::format(
                "the parameter '{}' takes the function '{}', which cannot be used: {}",
                param.name,
                written,
                problem.empty() ? std::string("no function of that name") : problem));
        }
        // The library's entry graph has the function's signature and computes its module-level
        // values before it calls the function, so the value needs no closure of its own.
        static const camel::core::type::TupleType *noClosure =
            camel::core::type::TupleType::create();
        ::Function *value = ::Function::create(
            found->graph,
            noClosure,
            camel::core::mm::autoSpace(),
            camel::runtime::holderTableOf(*found->program, found->graph));
        PassFunction argument;
        argument.name = written;
        argument.value = camel::core::rtdata::toSlot(value);
        argument.type  = found->graph->funcType();
        argument.root  = std::make_shared<camel::core::mm::RootHandle>(
            camel::core::mm::autoSpace(),
            value,
            found->graph->funcType(),
            "pass." + param.name);
        args.setFunction(param.name, std::move(argument));
    }
    return std::nullopt;
}

ResolvedPass resolvePass(const std::string &spec, const context_ptr_t &ctx) {
    ResolvedPass result;
    camel::execute::detail::ParsedSpec parsed;
    if (auto problem = camel::execute::detail::parsePassSpec(spec, parsed)) {
        result.paramProblem = std::move(problem);
        return result;
    }
    // A core pass exists only as the declaration in stdlib/std.cml plus its kernel. When the
    // declaration cannot be read, the kernel must not run on defaults invented elsewhere: the
    // failure names the module and the files the pipeline looked at.
    if (ctx) {
        const std::string &resolvedName = parsed.name;
        if (resolvedName.rfind("std::", 0) == 0) {
            const std::string bare = resolvedName.substr(5);
            // A kernel with no declaration is a pass the core implements and the standard library
            // does not declare: the failure names the module and the files the pipeline looked at.
            // The kernel is asked for the operator the name would stand for with no declaration
            // (`operatorUriOf`: `std:<name>`), so a name the core never implemented stays the
            // unknown-pass answer of `findDescriptor` below.
            if (camel::execute::detail::findPassDeclaration("std", bare, ctx) == nullptr &&
                findImplementation("std", bare, nullptr) != nullptr) {
                result.known           = true;
                const std::string path = camel::execute::detail::moduleDeclarationPath("std", ctx);
                if (!path.empty()) {
                    result.problem =
                        std::format("module 'std' declares no pass '{}' in {}", bare, path);
                } else {
                    const auto candidates =
                        camel::execute::detail::moduleDeclarationCandidates("std", ctx);
                    std::string looked;
                    for (const auto &candidate : candidates) {
                        looked += (looked.empty() ? "" : ", ") + candidate;
                    }
                    result.problem = std::format(
                        "the pass declarations of module 'std' are not found: looked for std.cml "
                        "at {}",
                        looked.empty() ? "no module search path" : looked);
                }
                return result;
            }
        }
    }
    auto descriptor = findDescriptor(ctx, parsed.name);
    if (!descriptor) {
        // No declaration names this word. A pass written in Camel has none -- its `with` list is
        // its declaration -- and no kernel either: the standard library makes it. The library
        // answers here with the same pair a declaration would have given, and what it answers goes
        // the rest of this function's way: the same `bindArgs`, the same `bindFunctionValues`, the
        // same `checkParams`, the same factory. A Camel pass therefore differs from a pass of the
        // core in one thing only, who makes it. A library that is not installed, or that does not
        // know the word, answers nothing, and the word stays "not a pass": the caller then writes
        // the sentence an unknown name gets -- one diagnostic, not two.
        if (const CamelPassDescriptorLookup lookup = camelPassDescriptorLookup()) {
            if (auto camel = lookup(parsed.name, ctx)) {
                // The descriptor the library hands over: the pass's parameters, its factory and
                // the facts its function declares. A repeated resolution hands over the same one.
                FoundPass fromLibrary;
                fromLibrary.params     = std::move(camel->params);
                fromLibrary.descriptor = std::move(camel->descriptor);
                descriptor             = std::move(fromLibrary);
            }
        }
        if (!descriptor) {
            return result;
        }
    }
    result.known = true;
    if (!descriptor->problem.empty()) {
        // The module's declarations could not be read: the module did not load, and the answer is
        // the one a module that does not compile gets, with the parser's first error as the
        // secondary location.
        result.problem       = descriptor->problem;
        result.errorLocation = descriptor->problemLocation;
        return result;
    }
    if (!descriptor->inapplicable.empty()) {
        result.problem = descriptor->inapplicable;
        return result;
    }
    PassArgs args;
    if (auto problem =
            camel::execute::detail::bindArgs(parsed.name, descriptor->params, parsed, args)) {
        result.paramProblem = std::move(problem);
        return result;
    }
    // A function-valued parameter is resolved here, with the context the call runs in: the value
    // is a function of a library module, and a name that is no function is a problem of the call.
    if (auto problem = bindFunctionValues(descriptor->params, parsed, args, ctx)) {
        result.paramProblem = std::move(problem);
        return result;
    }
    // A rule-set parameter needs no step of its own: a rule set is a constant, and `bindArgs`
    // has already bound the list the declaration wrote (`[]`, the empty set). No function is
    // called while the pipeline is read (design principles 11.2).
    // A value the declaration's type accepted but the pass itself refuses: the rule is the pass's
    // (`checkParams`, beside its implementation), and the position is the pipeline's -- the word
    // that carried the value, the way a wrongly typed parameter is pointed at. Reported here, so
    // the pass is never built with a value it refuses.
    if (descriptor->descriptor.checkParams) {
        if (auto refusal = descriptor->descriptor.checkParams(args)) {
            using camel::execute::detail::ParamProblem;
            using camel::execute::detail::ParamProblemKind;
            ParamProblem problem;
            problem.kind     = ParamProblemKind::OutOfRange;
            problem.name     = refusal->name;
            problem.found    = refusal->text;
            problem.expected = refusal->expected;
            problem.text     = refusal->reason;
            for (const auto &written : parsed.params) {
                if (written.key == refusal->name) {
                    problem.column = written.column;
                    problem.length = written.length;
                    break;
                }
            }
            result.paramProblem = std::move(problem);
            return result;
        }
    }
    result.factory = [make = descriptor->descriptor.make,
                      args = std::move(args)](const context_ptr_t &ctx) { return make(ctx, args); };
    return result;
}


/// A parameter written wrongly at a pass call: the language's own diagnostics for a call, at the
/// place in the pipeline the pass is written (`<pipeline>:<line>:<column>`), in the semantic
/// stage. A specification that is not a call at all (a positional value, a missing `)`, an
/// argument that is not a constant) is still `InvalidPassParameter`, now with the same position.
Diagnostic parameterDiagnostic(
    const std::string &spec, const camel::execute::detail::ParamProblem &problem, size_t line) {
    using Kind = camel::execute::detail::ParamProblemKind;
    Diagnostic diag;
    switch (problem.kind) {
    case Kind::Syntax:
        diag = DiagnosticBuilder::of(RuntimeDiag::InvalidPassParameter).commit(spec, problem.text);
        diag.stage = "typecheck";
        break;
    case Kind::Unknown:
        diag = DiagnosticBuilder::of(SemanticDiag::ParamArgumentUnknown)
                   .commit(problem.name, specName(spec));
        break;
    case Kind::Duplicate:
        diag = DiagnosticBuilder::of(SemanticDiag::ParamArgumentDuplicate)
                   .commit(problem.name, specName(spec));
        break;
    case Kind::WrongType:
        diag = DiagnosticBuilder::of(SemanticDiag::ParamArgumentWrongType)
                   .commit(problem.name, specName(spec), problem.found, problem.expected);
        break;
    case Kind::OutOfRange:
        diag = DiagnosticBuilder::of(RuntimeDiag::InvalidPassParameter).commit(spec, problem.text);
        diag.stage = "typecheck";
        break;
    case Kind::Missing:
        diag = DiagnosticBuilder::of(SemanticDiag::ParamArgumentMissing)
                   .commit(problem.name, specName(spec));
        break;
    }
    // The whole specification for a problem that has no narrower place (a required parameter
    // left out, a specification that is not a call).
    const size_t length = problem.length > 0 ? problem.length : std::max<size_t>(spec.size(), 1);
    diag.range          = CharRange{{line, problem.column}, {line, problem.column + length}};
    diag.modulePath     = "<pipeline>";
    diag.moduleName     = "pipeline";
    return diag;
}

/// The `help` of a pass specification whose module did not load, in place of the paragraph about
/// how a pass specification is written (rule, "pass-unavailable-diagnostics" 1). The user did not
/// write the name wrongly: the module the name needs is not there to be loaded, and the
/// diagnostic's message already carries the loader's own first reason. What the help owes the
/// reader is that fact, said plainly, so that the paragraph about `key=value` words — the answer to
/// a different problem — is not what they act on.
///
/// `module` is the module the pass name resolved to; `reason` is the same text the message carries.
std::string moduleLoadFailureHelp(const std::string &module, const std::string &reason) {
    return std::format(
        "The module '{}' itself did not load, so none of its passes can be named: {}. Nothing on "
        "this command line is a parameter problem. Fix what the loader reported about the module "
        "first — its file, its build, or the runtime libraries it needs — and run the pipeline "
        "again.",
        module,
        reason);
}

/// Whether a pass specification's problem is that the module it names did not load, as opposed to
/// the pass name or its parameters being wrong. `problem` is the text `DefinitionStore` builds for
/// a name whose module cannot be used: the module is not there (an unknown pass, not this), it is
/// found and the loader refuses it, or it is found and does not compile.
bool isModuleLoadFailure(const std::string &problem) {
    return problem.find("cannot be loaded") != std::string::npos ||
           problem.find("does not compile") != std::string::npos;
}

/// The module a `<module>::<pass>` specification names, or empty when it names none.
std::string moduleOf(const std::string &spec) {
    const std::string name = specName(spec);
    const size_t separator = name.find("::");
    if (separator == std::string::npos) {
        return "";
    }
    return name.substr(0, separator);
}

Diagnostic invalidParameterDiagnostic(
    const std::string &spec, const std::string &problem,
    const std::optional<DiagLabel> &errorLocation = std::nullopt,
    std::shared_ptr<const Diagnostic> errorCause  = nullptr) {
    setPipelineStage("pass:" + specName(spec));
    auto diag = DiagnosticBuilder::of(RuntimeDiag::InvalidPassParameter).commit(spec, problem);
    if (errorLocation) {
        diag.related.push_back(*errorLocation);
    }
    if (errorCause) {
        diag.cause = std::move(errorCause);
    }
    // A module that did not load gets its own help: the paragraph about how to write parameters is
    // the answer to a problem this run does not have.
    if (isModuleLoadFailure(problem)) {
        const std::string module = moduleOf(spec);
        if (!module.empty()) {
            diag.suggestion = moduleLoadFailureHelp(module, problem);
        }
    }
    diag.stage = "pass:" + specName(spec);
    setPipelineStage("");
    return diag;
}

void printPass(
    std::ostream &help, const std::string &path, const std::string &doc,
    const std::vector<PassParam> &params) {
    help << std::format("  {}\n", path);
    if (!doc.empty()) {
        help << std::format("      {}\n", doc);
    }
    if (!params.empty()) {
        help << std::format("      {}\n", camel::execute::detail::describeParams(params));
    }
}

/// Lists the available passes on stderr. The listing is help text for the command line:
/// stdout stays reserved for program output and the diagnostics array.
void listAvailablePasses(const std::string &name, const context_ptr_t &ctx) {
    std::ostream &help = std::cerr;
    help << std::format("Pass <{}> not found, available passes are:\n", name);
    for (const auto &declaration : camel::execute::detail::passDeclarations("std", ctx)) {
        printPass(help, "std::" + declaration.name, declaration.doc, declaration.params);
    }
    {
        std::vector<PassKernelEntry> kernels;
        enumeratePassKernels(kernels);
        bool listed = false;
        for (const PassKernelEntry &entry : kernels) {
            const std::string path(passDisplayName(entry.uri));
            // The core's kernels are listed from their declarations above; this section is the
            // passes a module contributed. A test-only pass is not a module's: the section below
            // lists it.
            if (path.rfind("std::", 0) == 0 || path.rfind("test::", 0) == 0) {
                continue;
            }
            if (!listed) {
                help << std::format("Passes contributed by loaded modules:\n");
                listed = true;
            }
            const size_t separator     = path.find("::");
            const std::string module   = path.substr(0, separator);
            const std::string function = path.substr(separator + 2);
            const auto declaration =
                camel::execute::detail::findPassDeclaration(module, function, ctx);
            printPass(
                help,
                path,
                declaration ? declaration->doc : std::string(),
                declaration ? declaration->params : entry.kernel->params);
        }
    }
    {
        // The test-only passes are registered like every other pass and are in no declaration file
        // of the standard library: they are listed from the registry, with whatever `test.cml` the
        // search path publishes for them says about their parameters where it says anything.
        help << std::format("Passes that exist for the tests only:\n");
        std::vector<PassKernelEntry> kernels;
        enumeratePassKernels(kernels);
        for (const PassKernelEntry &entry : kernels) {
            const std::string path(passDisplayName(entry.uri));
            if (path.rfind("test::", 0) != 0) {
                continue;
            }
            const std::string function = path.substr(path.find("::") + 2);
            const auto declaration =
                camel::execute::detail::findPassDeclaration("test", function, ctx);
            printPass(
                help,
                path,
                declaration ? declaration->doc : std::string(),
                declaration ? declaration->params : entry.kernel->params);
        }
    }
            "the constant the parameter's declared type reads (a bool, int, float, string or "
            "`int[]` constant, or `null` where the declaration writes `T?`).\n";
}

/// The passes of a module, as the sentence of a diagnostic writes them: "no passes", "the pass
/// 'x'", "the passes 'x', 'y'".
std::string providedPassesText(const std::vector<std::string> &passes) {
    if (passes.empty()) {
        return "no passes";
    }
    std::string text = passes.size() == 1 ? "the pass " : "the passes ";
    std::string separator;
    for (const auto &pass : passes) {
        text += separator;
        text += std::format("'{}'", pass);
        separator = ", ";
    }
    return text;
}

/// The diagnostic for a pass name that does not resolve, told apart by what was found:
///   - a module that is there and cannot be used: its reason, chained to the module's own first
///     error as a secondary location when that error has a position, exactly as any other
///     refused pass specification;
///   - a module that is there and provides no such pass: the short answer, naming the module and
///     the passes it does provide, so that a name that is simply wrong does not read like a
///     compiler that lost the module;
///   - a name with no module behind it: unknown, followed by the list of passes that exist.
[[noreturn]] void throwUnresolvedPass(
    const std::string &spec, const ResolvedPass &resolved, size_t line, const context_ptr_t &ctx) {
    if (resolved.paramProblem) {
        throw parameterDiagnostic(spec, *resolved.paramProblem, line);
    }
    if (resolved.problem) {
        throw invalidParameterDiagnostic(
            spec,
            *resolved.problem,
            resolved.errorLocation,
            resolved.errorCause);
    }
    if (resolved.missingPass) {
        const auto &missing        = *resolved.missingPass;
        const std::string provided = providedPassesText(missing.provided);
        setPipelineStage("pass:" + specName(spec));
        const RuntimeDiag code = missing.declaresUnexported ? RuntimeDiag::PassNotExportedByModule
                                                            : RuntimeDiag::PassNotProvidedByModule;
        auto diag  = DiagnosticBuilder::of(code).commit(missing.module, missing.function, provided);
        diag.stage = "pass:" + specName(spec);
        setPipelineStage("");
        throw diag;
    }
    // A bare word is the core's (`std`), so a pass a program declares is written with the module
    // that declares it. When the name is one the entry program declares, the list of passes would
    // not tell the reader what to write and the name is not wrong -- the spelling is -- so the
    // report is the one sentence that names the module.
    if (resolved.missingPass == std::nullopt) {
        const std::string word = ::specName(spec);
        if (word.find("::") == std::string::npos && !word.empty()) {
            const std::string entry = camel::execute::detail::entryModuleNameOf(ctx);
            if (!entry.empty()) {
                const camel::execute::detail::PassDeclaration *declaration =
                    camel::execute::detail::findPassDeclaration(entry, word, ctx);
                std::string why;
                if (declaration != nullptr && passDeclarationApplies(*declaration, why)) {
                    setPipelineStage("pass:" + word);
                    auto diag  = DiagnosticBuilder::of(RuntimeDiag::PassNameNeedsItsModule)
                                     .commit(word, entry);
                    diag.stage = "pass:" + word;
                    setPipelineStage("");
                    throw diag;
                }
            }
        }
    }
    listAvailablePasses(spec, ctx);
    setPipelineStage("pass:" + specName(spec));
    auto unknown  = DiagnosticBuilder::of(RuntimeDiag::UnrecognizedGraphPass).commit(spec);
    unknown.stage = "pass:" + specName(spec);
    setPipelineStage("");
    throw unknown;
}

} // namespace

/// The source spelling of an operator URI, for help text: a pipeline writes `std::opt` for the
/// operator `std:opt`, and the rest of the URI (`cxx::cse`) keeps its `::`. The module separator is
/// the first colon (pass_declarations.h: a declaration with no `from` names its operator by its own
/// `module:name`), so this is the same rule read backwards and not a second convention.
std::string passDisplayName(std::string_view operatorUri) {
    const size_t separator = operatorUri.find(':');
    if (separator == std::string_view::npos) {
        return std::string(operatorUri);
    }
    return std::string(operatorUri.substr(0, separator)) +
           "::" + std::string(operatorUri.substr(separator + 1));
}

/// The pass a word names, for the pipeline's loop: resolved the way `requireKnownPasses` resolves
/// it (`resolvePassWithModule`, the entry the header declares), so the check and the dispatch ask
/// one question and get one answer. Writing a module's pass name loads that module
/// (docs/cli.cn.md, "写出遍的名字就会加载模块"), which is the rule the check already follows; the
/// dispatch follows it too rather than keeping a second resolution path that would answer "unknown
/// pass" where the check said "known".
PassFactory findPassFactory(const std::string &name, const context_ptr_t &ctx) {
    auto resolved = camel::execute::resolvePassWithModule(name, ctx);
    if (resolved.paramProblem) {
        throw parameterDiagnostic(name, *resolved.paramProblem, 0);
    }
    if (resolved.problem) {
        throw invalidParameterDiagnostic(
            name,
            *resolved.problem,
            std::nullopt,
            resolved.errorCause);
    }
    if (!resolved.factory) {
        listAvailablePasses(name, ctx);
    }
    return resolved.factory;
}

const Function *passResultFunction(const camel::runtime::Program *program) {
    if (program == nullptr || program->root() == nullptr) {
        return nullptr;
    }
    static const camel::core::type::TupleType *noClosure = camel::core::type::TupleType::create();
    // The function value is made in the auto space while nothing may collect: the program it names
    // is read by the creation, and the caller roots the value before the next safepoint.
    const camel::core::mm::NoCollectionScope noCollection;
    return ::Function::create(
        program->root(),
        noClosure,
        camel::core::mm::autoSpace(),
        camel::runtime::holderTableOf(*program, program->root()));
}

namespace camel::execute {

/// Resolves `spec`, importing the module that contributes a `<module>::<pass>` name when the
/// program has not imported it yet: a pass list may name a pass of a module the program does
/// not import, and loading the module registers the pass. A name that stays unknown resolves
/// to no factory, and a bad parameter list keeps its problem. The header declares this entry
/// (`camel/execute/pass/detail/resolve.h`), and this is its one definition: a caller outside this
/// file reaches the same resolution the pipeline's own loop reads.
ResolvedPass resolvePassWithModule(const std::string &spec, const context_ptr_t &ctx) {
    ResolvedPass resolved = ::resolvePass(spec, ctx);
    if (resolved.paramProblem || resolved.problem || resolved.factory || !ctx) {
        return resolved;
    }
    const std::string name = ::specName(spec);
    const size_t sep       = name.find("::");
    if (sep == std::string::npos || sep == 0 || name.substr(0, sep) == "std") {
        return resolved;
    }
    try {
        (void)ctx->importModule(name.substr(0, sep));
    } catch (const Diagnostic &) {
        // No such module: the name stays unknown and is reported by the caller.
    } catch (const std::exception &) {
    }
    resolved = ::resolvePass(spec, ctx);
    if (resolved.paramProblem || resolved.problem || resolved.factory) {
        return resolved;
    }
    // A function written in Camel: the module is a library of its own, compiled now.
    std::string problem;
    std::optional<DiagLabel> errorLocation;
    std::shared_ptr<const Diagnostic> errorCause;
    MissingCamelPass missing;
    registerCamelPass(
        ctx,
        name.substr(0, sep),
        name.substr(sep + 2),
        problem,
        &errorLocation,
        &missing,
        &errorCause);
    resolved = ::resolvePass(spec, ctx);
    if (!resolved.factory) {
        if (!problem.empty()) {
            resolved.problem       = problem;
            resolved.errorLocation = errorLocation;
            if (errorLocation) {
                resolved.errorCause = std::move(errorCause);
            }
        } else if (missing.moduleHasNoSuchPass) {
            resolved.missingPass = ResolvedPass::MissingPass{
                name.substr(0, sep),
                name.substr(sep + 2),
                std::move(missing.provided),
                missing.declaresUnexported};
        }
    }
    return resolved;
}

} // namespace camel::execute

/// This file's pipeline helpers are file-scope functions, and they resolve a word through the same
/// entry the header declares; the directive keeps their calls reading as they did.
using camel::execute::resolvePassWithModule;

namespace {

/// The graph id -> revision of every graph a program holds: what `programContentChanged`
/// compares. Read out before a pass runs rather than looked at afterwards, because a pass of the
/// core is another registered pass's caller (`std::cxx::algebra` runs the rules library's
/// `rules::simplify`, `std::cxx::saturate` its `opt::saturate`), and that inner pass
/// commits its result and releases the program the outer one was given
/// (`Context::settleRuntimeGraphs`). The old program is not read after `pass->apply` returns.
std::unordered_map<uint32_t, uint64_t> graphRevisionsOf(const camel::runtime::Program *program) {
    std::unordered_map<uint32_t, uint64_t> revisions;
    for (camel::runtime::GCGraph *graph : program->graphs()) {
        if (graph != nullptr) {
            revisions.emplace(camel::runtime::toValue(graph->id()), graph->revision());
        }
    }
    return revisions;
}

/// Whether `after` holds graphs of content different from `before`, whose graph revisions are
/// `beforeRevisions`: a graph's revision changes only when a commit encoded different content for
/// it (graph.h), and a graph one of the two holds and the other does not counts. The program
/// objects themselves differ after every commit, so pointer inequality would call every pass a
/// change.
bool programContentChanged(
    const camel::runtime::Program *before,
    const std::unordered_map<uint32_t, uint64_t> &beforeRevisions,
    const camel::runtime::Program *after) {
    if (after == nullptr) {
        return true;
    }
    if (after == before) {
        return false;
    }
    for (camel::runtime::GCGraph *graph : after->graphs()) {
        if (graph == nullptr) {
            continue;
        }
        const auto known = beforeRevisions.find(camel::runtime::toValue(graph->id()));
        if (known == beforeRevisions.end() || known->second != graph->revision()) {
            return true;
        }
    }
    for (const auto &entry : beforeRevisions) {
        if (after->graph(static_cast<camel::runtime::GraphId>(entry.first)) == nullptr) {
            return true;
        }
    }
    return false;
}

/// Whether the node runs an effect. The answer is the node's effect fact
/// (`core.nodeEffects`): an effect is a write -- of a resource outside the program or of state the
/// program owns -- and a read is a dependency rather than an effect (design principles 3.3). This is
/// the tree's one judgement of it; a second reading of the operator table here would be a second
/// model to keep in step with that one.
bool nodeHasEffect(
    camel::facts::Store &facts, const GCGraph &graph, camel::runtime::gc_node_ref_t ref) {
    const camel::runtime::GCNode *node = graph.node(ref);
    if (node == nullptr || node->kind != camel::runtime::GCNodeKind::Oper) {
        return false;
    }
    return !camel::runtime::fact::nodeEffects(facts, graph, ref).pure();
}

/// The call whose body a node was copied into, when a pass inlined one around it: the source origin
/// of the innermost inline region it sits in, 0 when it sits where the program wrote it. The region
/// table is part of the frozen graph, so this reads the same before and after a pass, which is what
/// the effect comparison needs; the origin of the copy alone does not tell it from the node it was
/// copied from.
uint64_t inlinedCopySite(const GCGraph &graph, camel::runtime::gc_node_ref_t ref) {
    using camel::runtime::GCRegionKind;
    uint32_t region = graph.nodeRegion(ref);
    for (uint32_t depth = 0; depth < 64 && region != 0; ++depth) {
        const camel::runtime::GCRegion *current = graph.region(region);
        if (current == nullptr) {
            break;
        }
        if (current->kind == GCRegionKind::Inline) {
            if (current->callSite != camel::runtime::kInvalidNodeRef) {
                return graph.nodeOrigin(current->callSite);
            }
            // The call the body was copied into is erased with the splice, so the region keeps its
            // source origin instead (draft_inline.cpp writes it as the region's origin). That is the
            // same reading the call site would have given -- both name the node the program wrote
            // the call at -- and without it copies made at two call sites are one reading, which is
            // what the order comparison below cannot work with.
            if (current->origin != 0) {
                return current->origin;
            }
        }
        region = current->parent;
    }
    return 0;
}

/// One effect of a program, at the place the program puts it: the source origin and the operator it
/// runs (what names it across a pass), the graph it is in, its position in that graph's order, and
/// the ambient resources it touches.
struct EffectSite {
    uint64_t origin      = 0;
    std::string_view uri = {};
    size_t graph         = 0; // the GraphId value of the graph it runs in
    size_t position      = 0; // its index in that graph's order
    /// Which copy of that origin it is: 0 for the node as the program wrote it, and the source
    /// origin of the call whose body it was copied into when a pass inlined one. A pass that copies
    /// a body gives the copy the origin of the node it copied, so the origin alone names both the
    /// copy and the node it came from; this is what tells them apart across the boundary, and it is
    /// read from the region the node sits in, which every frozen graph carries.
    uint64_t copySite = 0;
    /// The node itself, and its place in its own graph's order: what the consistency check below
    /// reads to be sure a place it names is a place that holds the node.
    camel::runtime::gc_node_ref_t node = camel::runtime::kInvalidNodeRef;
    std::vector<std::string> resources; // the ambient resources it names, sorted and deduplicated
    /// The ambient resources and the way each is used: writing one is not reading it, and the
    /// boundary is what the program does to state it does not own. Kept beside `resources` because
    /// the two questions are asked separately -- which resources, and how.
    std::vector<std::pair<std::string, camel::core::sem::AccessMode>> uses; // name, way
};

/// One graph of a program in one topological order, with the users of each node: the order says
/// where a node sits, and the users say whether the graph makes one node wait for another at all.
struct GraphOrder {
    size_t id = 0; // the GraphId value
    std::vector<camel::runtime::gc_node_ref_t> nodes;
    std::vector<std::vector<camel::runtime::gc_node_ref_t>> users;
    /// Where each node stands in `nodes`, by node reference, kNotOrdered when it is not in it: what
    /// asks for the place of the node that owns a graph.
    std::vector<uint32_t> places;
};
inline constexpr uint32_t kNotOrdered = UINT32_MAX;

/// The effects of one program, and the order of each of its graphs.
struct ProgramEffects {
    std::vector<EffectSite> sites;
    std::vector<GraphOrder> graphs;
    std::unordered_map<size_t, size_t> graphAt; // GraphId value -> index in `graphs`
    /// For each graph a body was inlined into: the graph that holds it and the node there that runs
    /// it (the call the inline region replaced). A nested graph runs at the place of that node.
    std::unordered_map<size_t, std::pair<size_t, camel::runtime::gc_node_ref_t>> ownerOf;
};

/// `graph` in one topological order: every node after every node its edges make it wait for (its
/// data inputs, its sync and its order predecessors), each node exactly once
/// however many edges name it. One ordering pass per graph, not a reachability test per pair of
/// effects: the program that made a pairwise test expensive (264 effects, 20 s) costs a graph order
/// here. Nodes a rewrite removed are not in it, and neither is anything the order cannot place (the
/// seal check reports a cycle, and this check must not fail on it a second time).
GraphOrder orderOfGraph(const GCGraph &graph) {
    using camel::runtime::gc_node_ref_t;
    GraphOrder result;
    result.id          = static_cast<size_t>(camel::runtime::toValue(graph.id()));
    const size_t count = graph.nodeCount();
    result.users.assign(count, {});
    std::vector<uint32_t> indegree(count, 0);
    std::vector<uint32_t> seen(count, 0);
    uint32_t stamp = 0;
    size_t live    = 0;
    for (auto it = graph.nodes().begin(); it != graph.nodes().end(); ++it) {
        const gc_node_ref_t user = it.ref();
        ++live;
        ++stamp;
        const auto visit = [&](gc_node_ref_t pred) {
            if (pred == user || !graph.containsNodeRef(pred)) {
                return;
            }
            const camel::runtime::GCNode *record = graph.node(pred);
            if (record == nullptr || record->kind == camel::runtime::GCNodeKind::Dead) {
                return;
            }
            if (seen[pred] == stamp) {
                return; // one pair counted once, whatever runs of edges name it
            }
            seen[pred] = stamp;
            result.users[pred].push_back(user);
            ++indegree[user];
        };
        for (gc_node_ref_t pred : graph.normInputsOf(user)) {
            visit(pred);
        }
        for (gc_node_ref_t pred : graph.withInputsOf(user)) {
            visit(pred);
        }
        for (const gc_node_ref_t pred :
             graph.view().predecessors(user, camel::graph::EdgeKind::Sync)) {
            visit(pred);
        }
        for (const gc_node_ref_t pred :
             graph.view().predecessors(user, camel::graph::EdgeKind::Order)) {
            visit(pred);
        }
    }
    result.nodes.reserve(count);
    std::vector<gc_node_ref_t> ready;
    ready.reserve(count);
    for (auto it = graph.nodes().begin(); it != graph.nodes().end(); ++it) {
        if (indegree[it.ref()] == 0) {
            ready.push_back(it.ref());
        }
    }
    for (size_t next = 0; next < ready.size(); ++next) {
        const gc_node_ref_t node = ready[next];
        result.nodes.push_back(node);
        for (gc_node_ref_t user : result.users[node]) {
            if (--indegree[user] == 0) {
                ready.push_back(user);
            }
        }
    }
    if (result.nodes.size() != live) {
        std::vector<uint8_t> placed(count, 0);
        for (gc_node_ref_t node : result.nodes) {
            placed[node] = 1;
        }
        for (auto it = graph.nodes().begin(); it != graph.nodes().end(); ++it) {
            if (placed[it.ref()] == 0) {
                result.nodes.push_back(it.ref());
            }
        }
    }
    result.places.assign(count, kNotOrdered);
    for (size_t position = 0; position < result.nodes.size(); ++position) {
        result.places[result.nodes[position]] = static_cast<uint32_t>(position);
    }
    return result;
}

/// Whether the effect `ref` stands on something in `graph` (design principles 3.1): a read of its
/// value -- a normal or `with` input of another node, or the graph's own result, which whoever runs
/// the graph reads -- or a place in its block's chain. The chain is carried as two edge kinds while
/// the migration runs (docs/design/graph-model/model.cn.md 5.3: the sync edge replaces the control
/// one), so a place in it is a sync or control edge either way, read from the edges themselves.
///
/// An order edge is not one of them: it orders two nodes that both run and makes neither of them
/// run (docs/design/evaluation/evaluation.cn.md 2), so an effect whose only company is an order
/// edge stands on nothing. Read this way, this predicate is what refuses such a graph --
/// `test::order_only_effect` builds one on purpose by stripping every other edge of an effect, and
/// the refusal names what is missing.
///
/// An effect with none of these is in the graph and in no chain: nothing makes it run, which is
/// what a rewrite that removes its last reader and forgets to hand its place on leaves behind.
///
/// A write to a resource outside the program stands on the GATE of the region it is written in
/// (design principles 3.1): every region's exit is
/// a `GATE` whose inputs are the region's value and its writes, so such a write is read by the
/// GATE and stands on it as it stands on any other read of its value. What is left here is the two
/// edge readings, and the answer for a write is the graph's own: `Builder::layRegionWriteEdges` is
/// the one place that knows a region owes it.
bool effectStandsOnSomething(const GCGraph &graph, camel::runtime::gc_node_ref_t ref) {
    if (!graph.view().users(ref, camel::graph::PortGroup::Normal).empty() ||
        !graph.view().users(ref, camel::graph::PortGroup::Context).empty()) {
        return true;
    }
    if (graph.exitNodeRef() == ref || graph.outputNodeRef() == ref ||
        graph.returnNodeRef() == ref) {
        return true;
    }
    if (!graph.view().predecessors(ref, camel::graph::EdgeKind::Sync).empty() ||
        !graph.view().successors(ref, camel::graph::EdgeKind::Sync).empty()) {
        return true;
    }
    return false;
}

/// The effects of `program`: every effect node of every graph of it, each at its position in one
/// topological order of its graph and each with the ambient resources it names.
ProgramEffects collectEffects(camel::facts::Store &facts, const camel::runtime::Program &program) {
    using camel::runtime::gc_node_ref_t;
    ProgramEffects effects;
    const camel::runtime::ResourceOwner owner = camel::runtime::frozenResourceOwner(program);
    // What the program would do if it ran: the graphs the entry reaches, every reference followed
    // -- the body of an `#impl` function included when something actually names it. A program also
    // holds graphs no reference leads to (a body nobody lifted in, an entry table nothing looks
    // up); those are read on demand and are not effects this program produces, so a pass that hands
    // on a program without them has not removed an effect. Judging a pass by the whole table
    // answered the other question, and a body carried by a commit made `std::opt` answer "before
    // env (read), fs (rmw), after nothing" for resources no pass had touched.
    //
    // The walk is `Program::reachableFrom`, the one a commit asks what the program keeps with
    // (`ProgramGraphHold::keptGraphs`); the root set is the difference and nothing else. A
    // declaration the module declares is a root there and not here, so a function nothing calls is
    // kept by the program and has no effect in it -- which is the point of two root sets over one
    // walk.
    GCGraph *entry = program.root();
    const std::span<GCGraph *> roots(&entry, entry == nullptr ? 0 : 1);
    for (GCGraph *graph : program.reachableFrom(roots)) {
        effects.graphAt[static_cast<size_t>(camel::runtime::toValue(graph->id()))] =
            effects.graphs.size();
        effects.graphs.push_back(orderOfGraph(*graph));
        const GraphOrder &order = effects.graphs.back();
        for (uint32_t regionId = 1; regionId < graph->regionCount(); ++regionId) {
            const camel::runtime::GCRegion *region = graph->region(regionId);
            if (region == nullptr || region->kind != camel::runtime::GCRegionKind::Inline ||
                region->inlineOf == camel::runtime::kInvalidGraphId ||
                region->callSite == camel::runtime::kInvalidNodeRef) {
                continue;
            }
            effects.ownerOf[static_cast<size_t>(camel::runtime::toValue(region->inlineOf))] = {
                order.id,
                region->callSite};
        }
        for (size_t position = 0; position < order.nodes.size(); ++position) {
            const gc_node_ref_t ref = order.nodes[position];
            if (!nodeHasEffect(facts, *graph, ref)) {
                continue;
            }
            EffectSite site;
            site.origin   = graph->nodeOrigin(ref);
            site.uri      = graph->nodeBodyAs<camel::runtime::GCOperBody>(ref)->uri();
            site.graph    = order.id;
            site.position = position;
            site.copySite = inlinedCopySite(*graph, ref);
            site.node     = ref;
            const camel::runtime::NodeResources resources =
                camel::runtime::resourcesOf(owner, *graph, ref);
            for (const camel::runtime::NodeAccess &access : resources.accesses) {
                if (access.resource.cls != camel::core::sem::ResourceClass::Ambient) {
                    continue; // a cell, an object or a handle: its identity is written nowhere, so
                              // two of them are one resource only inside one graph, which is not
                              // what two graphs are compared by
                }
                site.resources.push_back(access.resource.name);
                site.uses.emplace_back(access.resource.name, access.mode);
            }
            std::sort(site.resources.begin(), site.resources.end());
            site.resources.erase(
                std::unique(site.resources.begin(), site.resources.end()),
                site.resources.end());
            std::sort(site.uses.begin(), site.uses.end());
            site.uses.erase(std::unique(site.uses.begin(), site.uses.end()), site.uses.end());
            effects.sites.push_back(std::move(site));
        }
    }
    return effects;
}

/// The name two effects are matched by across a pass: the node they came from, which a pass keeps
/// (a copy it makes carries the origin of the node it copied too), and the operator, which a pass
/// may specialize but does not replace. The inline copy site is not part of it: a body inlined for
/// the first time was written once and is copied, so the program has one site before the pass and
/// one per call site after it, and the pair has to be read over that many copies. What tells the
/// copies apart is kept on the site (`copySite`) and read where the order is compared.
std::string effectKey(const EffectSite &site) {
    std::string key = std::to_string(site.origin);
    key += '\x1f';
    key.append(site.uri.data(), site.uri.size());
    return key;
}

/// The effects of the two programs, matched: one pair per copy the pass left. The key is origin and
/// operator (`effectKey`). A key the program has more than once before the pass is left out -- two
/// nodes of one origin and one operator are what a pass that clones a node in place leaves behind,
/// and the order between the clones would be a guess -- and so is a second copy at the same call
/// site, for the same reason. A copy at another call site is a pair of its own: it is the same
/// statement the program wrote, run at another place, and it owes that statement's order to the
/// statements copied beside it, not to the copies made elsewhere.
std::vector<std::pair<size_t, size_t>>
matchedEffects(const ProgramEffects &before, const ProgramEffects &after) {
    std::unordered_map<std::string, size_t> beforeOccurrences;
    std::unordered_map<std::string, size_t> beforeAt;
    beforeOccurrences.reserve(before.sites.size());
    for (size_t i = 0; i < before.sites.size(); ++i) {
        const std::string key = effectKey(before.sites[i]);
        ++beforeOccurrences[key];
        beforeAt[key] = i;
    }
    std::vector<uint8_t> afterSeen(before.sites.size(), 0);
    std::vector<std::pair<size_t, size_t>> pairs;
    std::unordered_set<std::string> copySeen;
    copySeen.reserve(after.sites.size());
    for (size_t i = 0; i < after.sites.size(); ++i) {
        const EffectSite &site = after.sites[i];
        const std::string key  = effectKey(site);
        const auto found       = beforeOccurrences.find(key);
        if (found == beforeOccurrences.end() || found->second != 1) {
            continue;
        }
        const size_t at = beforeAt[key];
        if (site.copySite == 0) {
            if (afterSeen[at] != 0) {
                continue; // the program has it more than once after the pass too
            }
            afterSeen[at] = 1;
        } else {
            // One copy per call site: two nodes of one origin in one inline region are a clone in
            // place again, and the order between them would be a guess.
            std::string copyKey = key;
            copyKey += '\x1f';
            copyKey.append(std::to_string(site.copySite));
            if (!copySeen.insert(copyKey).second) {
                continue;
            }
        }
        pairs.emplace_back(at, i);
    }
    return pairs;
}

/// The resource two effects meet on, empty when they meet on none: the one ambient resource both of
/// them name (design principles 3.3: two effects on different resources are not a pair, and two
/// ambient resources are the same exactly when their names are). An effect that names no resource
/// at all is not paired with one that names another: what it touches is written nowhere, so the
/// model cannot say that the two are one resource, and a check that guessed would report pairs the
/// program never ordered.
std::string sharedResourceOf(const EffectSite &a, const EffectSite &b) {
    for (const std::string &resource : a.resources) {
        if (std::find(b.resources.begin(), b.resources.end(), resource) != b.resources.end()) {
            return resource;
        }
    }
    return {};
}

/// Whether the graph itself makes `later` wait for `earlier`: a chain of edges from the one to the
/// other, its data inputs, its sync and its order predecessors. Two effects are in
/// the order the program wrote them in only when such a chain exists: two effects with no chain
/// between them are placed by whichever order the graph was written out in, and a pass that writes
/// the graph out again may place them the other way without having reordered anything.
bool waitsFor(const ProgramEffects &effects, const EffectSite &earlier, const EffectSite &later) {
    const auto at = effects.graphAt.find(earlier.graph);
    if (at == effects.graphAt.end() || earlier.graph != later.graph) {
        return false;
    }
    const GraphOrder &order = effects.graphs[at->second];
    if (earlier.position >= order.nodes.size() || later.position >= order.nodes.size()) {
        return false;
    }
    const camel::runtime::gc_node_ref_t from = order.nodes[earlier.position];
    const camel::runtime::gc_node_ref_t to   = order.nodes[later.position];
    // A node reference is a position in the graph's node table, which is at least as wide as the
    // nodes its order holds: the marks are as wide as that table, not as the order.
    if (static_cast<size_t>(from) >= order.users.size() ||
        static_cast<size_t>(to) >= order.users.size()) {
        return false;
    }
    std::vector<uint8_t> seen(order.users.size(), 0);
    std::vector<camel::runtime::gc_node_ref_t> stack{from};
    seen[from] = 1;
    while (!stack.empty()) {
        const camel::runtime::gc_node_ref_t node = stack.back();
        stack.pop_back();
        for (camel::runtime::gc_node_ref_t user : order.users[node]) {
            if (user == to) {
                return true;
            }
            if (seen[user] != 0) {
                continue;
            }
            seen[user] = 1;
            stack.push_back(user);
        }
    }
    return false;
}

std::string describeEffect(const EffectSite &site) {
    if (site.copySite != 0) {
        return std::format(
            "'{}' at origin {} copied into the call at origin {} (graph {}, position {})",
            std::string(site.uri),
            site.origin,
            site.copySite,
            site.graph,
            site.position);
    }
    return std::format(
        "'{}' at origin {} (graph {}, position {})",
        std::string(site.uri),
        site.origin,
        site.graph,
        site.position);
}

std::string describeMoves(
    const EffectSite &a, const EffectSite &runsA, const EffectSite &b, const EffectSite &runsB) {
    std::string moves;
    const auto appendMove = [&](const EffectSite &was, const EffectSite &is) {
        if (was.graph == is.graph) {
            return;
        }
        if (!moves.empty()) {
            moves += "; ";
        }
        moves += std::format(
            "'{}' at origin {} moved from graph {} to graph {}",
            std::string(is.uri),
            is.origin,
            was.graph,
            is.graph);
    };
    appendMove(a, runsA);
    appendMove(b, runsB);
    return moves.empty() ? "both stayed in their graphs" : moves;
}

/// Where the place of a graph is, when it is not the graph itself: the graph that carries it and
/// the place in that graph of the node that runs it. A graph a pass inlined into another one has
/// its place at the call it replaced, so an effect in it runs at that call, not wherever its own
/// graph would have been laid out.
struct GraphPlace {
    bool found      = false;
    size_t graph    = 0;
    size_t position = 0;
};

GraphPlace placeOfGraph(const ProgramEffects &effects, size_t graph) {
    const auto owner = effects.ownerOf.find(graph);
    if (owner == effects.ownerOf.end()) {
        return {};
    }
    const auto holder = effects.graphAt.find(owner->second.first);
    if (holder == effects.graphAt.end()) {
        return {};
    }
    const GraphOrder &order = effects.graphs[holder->second];
    const size_t ref        = owner->second.second;
    if (ref >= order.places.size() || order.places[ref] == kNotOrdered) {
        return {};
    }
    return {true, owner->second.first, order.places[ref]};
}

/// Whether the order the program wrote between two effects still holds: the one waits for the other
/// in the graph they share, or, when a pass left them in two graphs, through the calls that hold
/// those graphs. An effect of a nested graph runs at the place of the call that runs it, so the
/// question is asked of the outermost graph both of them reach, lifting the one whose graph is
/// nested one level at a time. Only pairs the comparison above flagged are asked: an effect whose
/// graph nothing holds (a program graph) stays where it is.
/// What one question of the order found: whether the one waits for the other, and, when it took a
/// lift to ask, the graph the answer was read in and the call that lifted them there.
struct OrderVerdict {
    bool ordered  = false;
    bool lifted   = false;
    size_t graph  = 0;
    uint64_t call = 0; // source origin of the call the lift went through, 0 for none
};

/// Whether the place an effect is asked about is a place that holds a node: the effect's own graph
/// must have its node at the position named, and a lift must land on the node that owns the graph.
/// A place that does not is a bug in this check, not in the program, so it is caught here and not
/// reported against a pass; debug builds stop on it.
bool placeHoldsEffect(const ProgramEffects &effects, const EffectSite &site) {
    const auto graph = effects.graphAt.find(site.graph);
    if (graph == effects.graphAt.end()) {
        return false;
    }
    const GraphOrder &order = effects.graphs[graph->second];
    return site.position < order.nodes.size() && order.nodes[site.position] == site.node;
}

OrderVerdict orderedInProgram(const ProgramEffects &effects, EffectSite earlier, EffectSite later) {
    OrderVerdict verdict;
    for (int step = 0; step < 64; ++step) {
        if (earlier.graph == later.graph) {
            if (!placeHoldsEffect(effects, earlier) || !placeHoldsEffect(effects, later)) {
                return verdict; // the place does not hold the node: do not answer from it
            }
            verdict.ordered = waitsFor(effects, earlier, later);
            verdict.graph   = earlier.graph;
            return verdict;
        }
        const GraphPlace place = placeOfGraph(effects, later.graph);
        if (place.found) {
            const auto holder       = effects.graphAt.find(place.graph);
            const GraphOrder &order = effects.graphs[holder->second];
            if (place.position >= order.nodes.size()) {
                return verdict;
            }
            verdict.lifted = true;
            later.node     = order.nodes[place.position];
            later.graph    = place.graph;
            later.position = place.position;
            continue;
        }
        const GraphPlace earlierPlace = placeOfGraph(effects, earlier.graph);
        if (!earlierPlace.found) {
            return verdict;
        }
        const auto holder       = effects.graphAt.find(earlierPlace.graph);
        const GraphOrder &order = effects.graphs[holder->second];
        if (earlierPlace.position >= order.nodes.size()) {
            return verdict;
        }
        verdict.lifted   = true;
        earlier.node     = order.nodes[earlierPlace.position];
        earlier.graph    = earlierPlace.graph;
        earlier.position = earlierPlace.position;
    }
    return verdict;
}

/// The one effect-order violation of a pass, as the text its diagnostic carries; empty when every
/// pair of effects on one resource is still in the order the program wrote it in (design principles
/// 3.3). Two things are compared, and both are needed:
///
/// 1. The order the program wrote, read from the one topological order of the graph the two effects
///    shared before the pass, and the chain of edges that made the one wait for the other. A pair
///    the program did not put in an order is not a pair to break: two effects with no chain between
///    them are placed by whichever order the graph was written out in, and a pass that writes it
///    out again may place them the other way without having reordered anything.
/// 2. The graph each of them is in after the pass. A pass that pulls an effect's node into another
///    graph takes its order with it, and a check that only read the order of a graph sees nothing:
///    the node is still in the program, it is the graph it runs in that moved.
/// The ambient resources the program touches must be the same before and after a pass. A pass moves
/// code, copies it, inlines a body, or deletes what nothing needs; none of that may add or remove
/// an effect on state the program does not own.
///
/// The boundary is the set of standard ambient resources *and the way each is used*: a pass that
/// turns a write of `console` into a read of it has changed what the program does to state it does
/// not own, and the names alone would not say so. The whole program is compared, not one graph at a
/// time: inlining moves an effect from a callee graph into its caller and deletes the callee, which
/// changes each graph's own resources and the program's none. The order of those effects is
/// `effectOrderViolation`; this is the other half of the boundary.
///
/// The name a resource use is reported by: `console (write)`, not `console` alone.
std::string useText(const std::string &name, camel::core::sem::AccessMode mode) {
    std::string out = name;
    out += " (";
    out.append(camel::core::sem::accessModeName(mode));
    out += ")";
    return out;
}

/// The standard ambient resources of a program and the way each is used, sorted and deduplicated:
/// what the boundary compares. A non-standard resource is the module's business, not this one's.
std::vector<std::string> ambientUsesOf(const ProgramEffects &effects) {
    std::vector<std::string> uses;
    for (const EffectSite &site : effects.sites) {
        for (const std::pair<std::string, camel::core::sem::AccessMode> &use : site.uses) {
            if (camel::core::sem::isStandardResource(use.first)) {
                uses.push_back(useText(use.first, use.second));
            }
        }
    }
    std::sort(uses.begin(), uses.end());
    uses.erase(std::unique(uses.begin(), uses.end()), uses.end());
    return uses;
}

/// The same list as one line: `nothing` for none.
std::string useListText(const std::vector<std::string> &uses) {
    if (uses.empty()) {
        return std::string("nothing");
    }
    std::string out;
    for (const std::string &use : uses) {
        if (!out.empty()) {
            out += ", ";
        }
        out += use;
    }
    return out;
}
/// The boundary itself: the standard ambient resources the program touches, and the way it uses
/// each, must be the same before and after a pass. A pass moves code, copies it, inlines a body, or
/// deletes what nothing needs; none of that may add, remove or re-aim an effect on state the
/// program does not own.
///
/// Returns nothing for a pass that kept them, or the two lists the diagnostic names.
std::vector<std::string>
effectResourcesViolation(const ProgramEffects &before, const ProgramEffects &after) {
    const std::vector<std::string> was = ambientUsesOf(before);
    const std::vector<std::string> is  = ambientUsesOf(after);
    if (was == is) {
        return {};
    }
    return {useListText(was), useListText(is)};
}

/// Every graph a pass returns keeps an entry and an exit: the node it starts at and the node whose
/// value it returns. A rewrite may replace either one, but the one it puts there must be a node of
/// the graph that is alive -- a graph whose entry or exit is gone is a graph nothing can run.
///
/// Returns nothing, or the graph and which of the two it lost.
std::string entryExitViolation(const camel::runtime::Program &program) {
    // The program's own boundary: the graph the pipeline starts from. A graph a module keeps for
    // itself (a rule library, an extracted body) need not be runnable on its own.
    const std::vector<camel::runtime::GCGraph *> graphs = {program.root()};
    for (camel::runtime::GCGraph *graph : graphs) {
        if (graph == nullptr) {
            continue; // a program without a root is what the next pass is given to fix
        }
        const auto alive = [&](camel::runtime::gc_node_ref_t ref) {
            if (ref == camel::runtime::kInvalidNodeRef || !graph->containsNodeRef(ref)) {
                return false;
            }
            const camel::runtime::GCNode *record = graph->node(ref);
            return record != nullptr && record->kind != camel::runtime::GCNodeKind::Dead;
        };
        const bool entry = alive(graph->entryNodeRef());
        const bool exit  = alive(graph->exitNodeRef());
        if (entry && exit) {
            continue;
        }
        return !entry ? "entry node it can start at" : "exit node whose value it returns";
    }
    return {};
}

/// Every operator node still matches the declaration it names: an operator the table knows,
/// ordinary ports that are live nodes with a type, and no more of them than the declaration's
/// operands. A port the declaration does not have, a port pointing at a dead node or at one without
/// a type, or a port whose node is gone is a call nothing can run.
///
/// One half of the last case is not seen here. A port naming a node that does not exist at all is
/// refused earlier, by the commit that would have to write it down
/// (`RuntimeGraphDraftSession::validateDraftPorts`): the graph version cannot be encoded around a
/// reference to nothing, and the encoder would read through it and crash before this function
/// ever ran. What reaches this function is a graph that exists, so it covers the node that is dead
/// (erased, still referenced) and the node that has no type.
///
/// Returns nothing, or the graph, the node and what is wrong with it.
std::vector<std::string> portDeclarationViolation(const camel::runtime::Program &program) {
    using camel::runtime::gc_node_ref_t;
    using camel::runtime::GCNodeKind;
    for (camel::runtime::GCGraph *graph : program.graphs()) {
        for (auto it = graph->nodes().begin(); it != graph->nodes().end(); ++it) {
            const gc_node_ref_t ref              = it.ref();
            const camel::runtime::GCNode *record = graph->node(ref);
            if (record == nullptr || record->kind != GCNodeKind::Oper) {
                continue;
            }
            const auto *body = graph->nodeBodyAs<camel::runtime::GCOperBody>(ref);
            if (body == nullptr) {
                return {
                    std::format("graph {}", camel::runtime::toValue(graph->id())),
                    std::format("{}", static_cast<unsigned>(ref)),
                    "it carries no operator",
                    std::string()};
            }
            if (!camel::core::OperatorTable::instance().lookup(body->uri()).has_value()) {
                return {
                    std::format("graph {}", camel::runtime::toValue(graph->id())),
                    std::format("{}", static_cast<unsigned>(ref)),
                    std::format("'{}' is not an operator the table knows", body->uri()),
                    std::string()};
            }
            size_t port = 0;
            for (gc_node_ref_t input : graph->normInputsOf(ref)) {
                if (!graph->containsNodeRef(input)) {
                    return {
                        std::format("graph {}", camel::runtime::toValue(graph->id())),
                        std::format("{}", static_cast<unsigned>(ref)),
                        "an ordinary port points at a node the graph does not have",
                        std::format("{}", port)};
                }
                const camel::runtime::GCNode *source = graph->node(input);
                if (source == nullptr || source->kind == GCNodeKind::Dead ||
                    source->dataType() == nullptr) {
                    // The port's index is what says which of the node's arguments is the broken
                    // one: a node with four ports and one of no type names the argument to look at.
                    return {
                        std::format("graph {}", camel::runtime::toValue(graph->id())),
                        std::format("{}", static_cast<unsigned>(ref)),
                        "an ordinary port points at a node that is gone or has no type",
                        std::format("{}", port)};
                }
                ++port;
            }
        }
    }
    return {};
}
/// Whether running the node is something the program observes: it touches state the program does
/// not own (an ambient resource: console, the filesystem, the clock, the environment, the
/// generator), or it writes state the program does own and that state is still there. Reading a
/// variable is not one of them, and neither is a computation whose value nobody reads: dropping one
/// changes nothing the program can see, which is exactly what a pass is allowed to do with it.
///
/// A write is not judged by the set of writes the program was given but by the graph the pass
/// returns: a write that is no root of its graph and that no port reads is a dead write
/// (`camel::runtime::deadWrite`, which is where the judgement lives so that a pass and a test can
/// ask it on its own), and a dead write is not an effect. Without that reading, a rewrite that
/// drops the last closure capturing a variable cannot leave that variable's last write behind
/// (design principles 11.1). This is the line the check below draws, and it is what makes it a
/// check about *effects* rather than about every node: without it the invariant would ask a pure
/// operation for a credential it never needs, and the first graph a program builds would fail it.
bool nodeRunsForItsEffect(
    camel::facts::Store &facts, const camel::runtime::Program &program,
    const camel::runtime::GCGraph &graph, camel::runtime::gc_node_ref_t ref) {
    if (!nodeHasEffect(facts, graph, ref)) {
        return false;
    }
    const camel::runtime::ResourceOwner owner     = camel::runtime::frozenResourceOwner(program);
    const camel::runtime::NodeResources resources = camel::runtime::resourcesOf(owner, graph, ref);
    if (resources.external) {
        return true;
    }
    bool writes = false;
    for (const camel::runtime::NodeAccess &access : resources.accesses) {
        if (access.resource.cls == camel::core::sem::ResourceClass::Ambient) {
            return true;
        }
        if (camel::core::sem::writes(access.mode)) {
            writes = true;
        }
    }
    if (!writes) {
        return false;
    }
    return !camel::runtime::deadWrite(graph, ref);
}

/// Every effect a pass hands back stands on one of the credentials design principles 3.1 gives an
/// effect: a read of its value (a normal or `with` input of another node, or the graph's own
/// result, which whoever runs the graph reads), a place in its block's chain, in the spellings the
/// graphs carry the chain in while the migration runs, or the region it is written in
/// (`effectStandsOnSomething`).
///
/// An effect that stands on neither is in the graph and in no chain: nothing makes it run, so the
/// program the pass returned is not the program it was given (3.1, 3.3). That is the whole check --
/// it asks the question of every effect of the program a pass returns, and not only of the ones the
/// pass touched, because a node left behind by an earlier round is just as lost as one dropped now.
/// The question is asked only of effects, by `nodeRunsForItsEffect`: a pure operation that nothing
/// reads is a computation the program does not observe, and a pass may drop it.
///
/// Returns the first violation as the node it belongs to -- its graph, its id, the operator it runs
/// and where the program wrote it, which is the smallest program that shows the defect -- and the
/// origin to point the diagnostic at; empty when every effect of every graph stands on something.
struct EffectCredentialViolation {
    std::string text;
    uint64_t origin = 0;
};

EffectCredentialViolation
effectCredentialViolation(const camel::runtime::Program &program, const context_ptr_t &context) {
    if (context == nullptr) {
        // The credential is read through the facts of the run's store, and without a context there
        // is none to ask. The caller that has no context reports no diagnostic either, so there is
        // nothing this reading would be the evidence of.
        return {};
    }
    for (const camel::runtime::GCGraph *graph : program.graphs()) {
        if (graph == nullptr) {
            continue;
        }
        for (uint32_t index = 0; index < graph->nodeCount(); ++index) {
            const camel::runtime::gc_node_ref_t ref =
                static_cast<camel::runtime::gc_node_ref_t>(index);
            const camel::runtime::GCNode *node = graph->node(ref);
            // A removed node leaves a record of kind `Dead` and no inputs (graph.h, GCNodeKind); it
            // is not part of the graph a pass returned.
            if (node == nullptr || node->kind == camel::runtime::GCNodeKind::Dead ||
                !nodeRunsForItsEffect(context->factsStore(), program, *graph, ref) ||
                effectStandsOnSomething(*graph, ref)) {
                continue;
            }
            EffectCredentialViolation violation;
            violation.origin      = graph->nodeOrigin(ref);
            std::string writtenAt = std::format("origin {}", violation.origin);
            if (violation.origin != 0 && context != nullptr &&
                context->sourceContext() != nullptr) {
                const auto range = context->sourceContext()->resolveOrigin(violation.origin);
                writtenAt        = std::format(
                    "{}:{}:{}",
                    context->sourceContext()->pathForOrigin(violation.origin),
                    range.start.line,
                    range.start.character);
            }
            violation.text = std::format(
                "graph '{}' has effect node {} ('{}') with neither a read of its value nor a place "
                "in its chain, written at {}",
                graph->name(),
                static_cast<unsigned>(ref),
                std::string(graph->nodeBodyAs<camel::runtime::GCOperBody>(ref)->uri()),
                writtenAt);
            return violation;
        }
    }
    return {};
}
std::string effectOrderViolation(
    const ProgramEffects &before, const ProgramEffects &after,
    const std::vector<std::pair<size_t, size_t>> &pairs) {
    for (size_t i = 0; i < pairs.size(); ++i) {
        const EffectSite &first     = before.sites[pairs[i].first];
        const EffectSite &runsFirst = after.sites[pairs[i].second];
        for (size_t j = i + 1; j < pairs.size(); ++j) {
            const EffectSite &second     = before.sites[pairs[j].first];
            const EffectSite &runsSecond = after.sites[pairs[j].second];
            const std::string resource   = sharedResourceOf(first, second);
            if (resource.empty()) {
                continue;
            }
            const bool writtenFirst       = first.position < second.position;
            const EffectSite &earlier     = writtenFirst ? first : second;
            const EffectSite &later       = writtenFirst ? second : first;
            const EffectSite &runsEarlier = writtenFirst ? runsFirst : runsSecond;
            const EffectSite &runsLater   = writtenFirst ? runsSecond : runsFirst;
            const OrderVerdict written    = orderedInProgram(before, earlier, later);
            if (!written.ordered) {
                continue; // no chain before the pass: the program did not put them in this order
            }
            // Two copies of one body, made at two call sites, were never put in one order by the
            // program: it wrote the body once, and what it ordered is the statement in the copy that
            // stands beside it (the copy site each carries). Asking one copy to wait for the other
            // -- or a copy to wait for the copy that stayed where the body was written -- would
            // report a reordering the pass did not make: they run at two places of the caller and
            // neither is written after the other. What the pair does order is one copy against the
            // statements copied beside it, and that reading is still taken below: it is the one
            // whose two sites were copied into the same place.
            if (runsEarlier.copySite != runsLater.copySite) {
                const bool sameGraph = runsEarlier.graph == runsLater.graph;
                const bool bothCopies =
                    runsEarlier.copySite != 0 && runsLater.copySite != 0;
                if (!sameGraph || bothCopies) {
                    continue;
                }
            }
            const OrderVerdict kept = orderedInProgram(after, runsEarlier, runsLater);
            if (kept.ordered) {
                continue; // the program's order still holds, in one graph or through the calls
            }
            const std::string moves = describeMoves(earlier, runsEarlier, later, runsLater);
            const char *writtenIn   = written.lifted ? " (read through the call that runs it)" : "";
            if (runsEarlier.graph != runsLater.graph) {
                // The pass left them in two graphs, and the calls that hold these graphs do not
                // make the one wait for the other either: the written order is gone.
                return std::format(
                    "the effects on '{}' are not in the order the program wrote them: the program "
                    "wrote {} before {}{}, and this pass leaves them in two graphs where no call "
                    "makes the one wait for the other any more: {} and {} ({})",
                    resource,
                    describeEffect(earlier),
                    describeEffect(later),
                    writtenIn,
                    describeEffect(runsEarlier),
                    describeEffect(runsLater),
                    moves);
            }
            return std::format(
                "the effects on '{}' are not in the order the program wrote them: the program "
                "wrote {} before {}, and this pass leaves {} before {} with nothing in the graph "
                "that makes them wait for one another any more ({})",
                resource,
                describeEffect(earlier),
                describeEffect(later),
                describeEffect(runsLater),
                describeEffect(runsEarlier),
                moves);
        }
    }
    return {};
}

/// A node as a diagnostic names it: the graph it is in, the node, how the graph spells it and,
/// when the graph's source names it, that name. The reader is looking at a program, so a bare
/// number would not be enough and the graph's name is what one searches for.
std::string describeNodeOf(
    const camel::runtime::Program &program, const camel::runtime::GCGraph &graph,
    camel::runtime::gc_node_ref_t ref) {
    const camel::runtime::GCNode *node = graph.node(ref);
    const std::string_view named       = graph.nodeName(ref);
    std::string what                   = node == nullptr ? std::string("a node") : std::string();
    if (node != nullptr) {
        if (node->kind == camel::runtime::GCNodeKind::Func ||
            node->kind == camel::runtime::GCNodeKind::Call) {
            const camel::runtime::GCGraph *callee =
                program.calleeOf(program.enclosingTable(graph), graph, ref);
            what = callee == nullptr ? std::string("a call") : "a call of '" + callee->name() + "'";
        } else if (node->kind == camel::runtime::GCNodeKind::Oper) {
            if (const auto *body = graph.nodeBodyAs<camel::runtime::GCOperBody>(ref)) {
                what = std::string(body->uri());
            } else {
                what = "an operator";
            }
        }
    }
    if (!named.empty()) {
        return std::format(
            "node {} of graph '{}' ({}, which is '{}')",
            ref,
            graph.name(),
            what,
            named);
    }
    return std::format("node {} of graph '{}' ({})", ref, graph.name(), what);
}

/// The one-line text the effect-containment diagnostic carries: the call site, the type it
/// declares as the declaration spells it, every access the type does not cover and -- when the
/// footprint reaches a resource no clause can name -- the node inside the body that makes that
/// reading and why it cannot be named: an access the check cannot name is refused, so the
/// diagnostic has to say which node and why.
std::string effectContainmentText(
    const camel::runtime::Program &program, const camel::runtime::GCGraph &graph,
    const camel::runtime::EffectContainment &violation) {
    std::string beyond;
    for (const std::string &access : violation.beyond) {
        beyond += (beyond.empty() ? "" : ", ") + access;
    }
    std::string text = std::format(
        "{} declares {}{}",
        describeNodeOf(program, graph, violation.call),
        violation.declared.empty() ? std::string("nothing") : violation.declared,
        beyond.empty() ? std::string() : std::format("; the graph it runs touches {}", beyond));
    if (violation.body != nullptr && violation.unnamed != camel::runtime::kInvalidNodeRef) {
        text += std::format(
            "; no clause can name what {} reaches: {}",
            describeNodeOf(program, *violation.body, violation.unnamed),
            violation.unnamedWhy);
    }
    return text;
}

/// The graphs a pass brought with it.
///
/// A pass rewrites the program it is given. What it hands back may hold the graphs that program
/// held and the graphs its own edits made -- and nothing else: `graphs(produced) ⊆ graphs(given) ∪
/// made`. So a graph in the produced table that is neither one the given program held nor one the
/// commit recorded as made (`GCGraph::madeByPass`) is one the pass *introduced*, and a program can
/// only gain a graph it did not make by adopting the closure of a function value (the draft
/// session's adoption, `RuntimeGraphDraftSession::adoptFunction` and its `adoptClosure` for a
/// caller that holds the graph and the table, when a reference names a graph only the program the
/// pass runs in holds).
///
/// `made` is the graph's own record (`GCGraph::madeByPass`, set by `ProgramGraphHold::bindOwn`,
/// `ProgramGraphHold::bindTaken(..., made)` and a session's note for a graph it encoded itself),
/// and the produced program's `hasMadeRecord` says a commit produced it and was in a position to
/// know: it is never the difference of the two tables -- `produced - given` as the definition of
/// `made` would make this check true by construction. When the produced program carries no record
/// at all
/// -- no commit of that kind made it -- the check must not fall back to the difference: it says the
/// commit recorded nothing it made and refuses on that reading.
///
/// Naming them, not counting them, is the reading: a count says how much came in, and the names say
/// whose it is. Measured with `opt::cse`: a couple of hundred graphs are reached
/// from the produced root (the pass's own module graphs, `opt::evaluated` among them), but the
/// produced *table* holds only the ones the given program held: what counts here is the table, and
/// the graphs a pass reached through a function value are not graphs it adopted.
///
/// What the given program held is read out before the pass runs (`GraphIdsHeld`), not read from its
/// `Program` afterwards: the pass hands back a program of its own, and `settle` then drops the
/// pipeline's reservations, so nothing roots the program a pass was given once it has returned
/// (src/kernel/runtime/program.cpp, `GCGraphManager::settle`). The check compares ids, and
/// names the introduced graphs from the produced table, which is the one that is alive here.
using GraphIdsHeld = std::unordered_set<uint32_t>;

GraphIdsHeld graphIdsHeld(const camel::runtime::Program &program) {
    GraphIdsHeld ids;
    for (const GCGraph *graph : program.graphs()) {
        if (graph != nullptr) {
            ids.insert(camel::runtime::toValue(graph->id()));
        }
    }
    return ids;
}

std::string introducedGraphsViolation(
    const GraphIdsHeld &given, const camel::runtime::Program &produced) {
    std::vector<const GCGraph *> introduced;
    for (const GCGraph *graph : produced.graphs()) {
        if (graph == nullptr) {
            continue;
        }
        const uint32_t id = camel::runtime::toValue(graph->id());
        if (given.contains(id)) {
            continue;
        }
        // `made` is consulted only when the program says a commit recorded it; a program with no
        // record is not read as one that made nothing -- that is the blindness reported below.
        if (camel::runtime::ProgramGraphHold(produced).hasMadeRecord() && graph->madeByPass()) {
            continue;
        }
        introduced.push_back(graph);
    }
    if (introduced.empty()) {
        return "";
    }
    constexpr size_t kNamesShown = 4;
    std::string text =
        camel::runtime::ProgramGraphHold(produced).hasMadeRecord()
            ? std::format(
                  "the program the pass hands back holds {} graph(s) it was not given, and a pass "
                  "may only hand back the graphs it was given and the ones its own edits made",
                  introduced.size())
            : std::format(
                  "the program the pass hands back holds {} graph(s) it was not given, and no "
                  "commit "
                  "recorded the graphs it made, so the check cannot say which of them are the "
                  "pass's "
                  "own edits",
                  introduced.size());
    text += "; the first are named";
    for (size_t i = 0; i < introduced.size() && i < kNamesShown; ++i) {
        text += std::format(" '{}'", introduced[i]->name());
    }
    if (introduced.size() > kNamesShown) {
        text += std::format(" (and {} more)", introduced.size() - kNamesShown);
    }
    return text;
}

/// Where the effect-containment answers of pass boundaries are kept.
///
/// An answer for a graph is a function of what the graph and the graphs it reaches hold, and so
/// is the footprint it reads at a call site. A boundary is handed the program after a pass
/// committed it, so it can tell what changed since the last boundary it answered: each graph's
/// own revision and the versions its references and calls named. A graph whose version differs,
/// a graph whose references or calls now name another graph or another version, and every graph
/// that reaches one of those is asked again; every other graph keeps the answer and the
/// footprints it had. When no held graph differs and the environment tables did not move, the
/// boundary asks nothing, reads nothing and walks nothing. Nothing is kept for a graph the
/// program does not hold (a draft, a graph of another program): it is asked and walked every
/// time. The cache is dropped whole when it has grown past what a run needs or when another
/// context asks; the next boundary then asks again, and nothing it says is different.
struct ContainmentAnswers {
    /// The context the answers were taken in: graph ids are comparable only within one.
    const void *context = nullptr;
    /// The environment-table epoch the answers were taken at: a table attached late can move a
    /// name's resolution without changing any graph.
    uint64_t tables = 0;
    /// The graphs the last answered boundary held, by id and revision.
    std::unordered_map<uint32_t, uint64_t> answered;
    /// What each graph version reached from them held then: its own revision and the versions
    /// its reference table and calls named, sorted. A reference that resolves elsewhere now
    /// makes the list differ, and marks the graph.
    struct Reached {
        uint64_t revision = 0;
        std::vector<std::pair<uint32_t, uint64_t>> targets;
    };
    std::map<std::pair<uint32_t, uint64_t>, Reached> reached;
    std::unordered_map<uint32_t, camel::runtime::GraphFootprint> footprints;
};

/// The answers of the calling thread: an answer is a function of content, so the answer a thread
/// already computed for a closure is the answer any later boundary in that thread would compute.
/// The cache is dropped whole when it has grown past what a run needs; the next boundary asks
/// again, and nothing it says is different.
ContainmentAnswers &containmentAnswers() {
    thread_local ContainmentAnswers answers;
    return answers;
}

constexpr size_t kContainmentAnswersCap = size_t(1) << 15;

/// Every generic pass, including a registered nested pass, checks operator ports, entry/exit
/// and effect credentials. The comparative resource-support and matched-order predicates run
/// only when selected: by the optimizer's internal checks or graph::check_pass_boundary.
/// A function-to-function type does not select preservation by itself.
///
/// Analysis 4.1's effect containment (docs/design/evaluation/effect-facts.cn.md 4) is asked of
/// every pass in every build -- docs/reference/graph.cn.md 5.4 and edit 4: no mode skips a check.
/// A pass written in Camel is asked it like any other: the graph module's edits can splice a node
/// that carries an access (`inline`), and the program a pass returns may hold graphs no commit
/// read. Order completeness is the other item of 4.1 and is not at the boundary yet.
///
/// The ask is of the graphs whose content is new since an earlier boundary answered it: an
/// unchanged graph's answer is carried by `ContainmentAnswers`, whose key is the graph and the
/// content it reaches, so a changed callee re-asks its callers. A pass that changed no graph asks
/// nothing, and a graph answered once is measured once however many call sites reach it.
///
/// Returns true when it refused: the diagnostic is recorded, and the caller fails the run.
bool passBoundaryViolation(
    const context_ptr_t &ctx, const std::string &spec, const camel::runtime::Program &program,
    const ProgramEffects &effectsBefore, bool preserveEffects = false,
    const GraphIdsHeld *given = nullptr) {
    // The graphs the pass brought with it, before anything about their content: a pass that hands
    // back a program holding graphs it was not given has already answered the wrong question, and
    // the node-level readings below would be read against a program that is not the user's.
    if (given != nullptr) {
        const std::string introduced = introducedGraphsViolation(*given, program);
        if (!introduced.empty()) {
            ctx->rtmDiags()->of(RuntimeDiag::PassInternalError).commit(spec, introduced);
            CAMEL_LOG_INFO_S("Pass", "run | passes | FAIL {} (introduced graphs)", spec);
            return true;
        }
    }
    const ProgramEffects effectsAfter = collectEffects(ctx->factsStore(), program);
    const std::vector<std::pair<size_t, size_t>> pairs =
        matchedEffects(effectsBefore, effectsAfter);
    const std::string violation = effectOrderViolation(effectsBefore, effectsAfter, pairs);
    if (preserveEffects && !violation.empty()) {
        ctx->rtmDiags()->of(RuntimeDiag::PassInternalError).commit(spec, violation);
        CAMEL_LOG_INFO_S("Pass", "run | passes | FAIL {} (effect order)", spec);
        return true;
    }
    const std::vector<std::string> resources =
        effectResourcesViolation(effectsBefore, effectsAfter);
    if (preserveEffects && !resources.empty()) {
        ctx->rtmDiags()
            ->of(RuntimeDiag::PassBoundaryResources)
            .commit(spec, resources[0], resources[1]);
        CAMEL_LOG_INFO_S("Pass", "run | passes | FAIL {} (effect resources)", spec);
        return true;
    }
    const std::vector<std::string> ports = portDeclarationViolation(program);
    if (!ports.empty()) {
        // The sentence the report has always carried says what is wrong; the graph, the node and
        // the port say where to look. The port is named when the violation is about one (the
        // clause is left out for a node no operator answers for, where there is no port to name).
        std::string detail = ports[2];
        if (!ports[3].empty()) {
            detail = std::format("{}. {} node {}, port {}", detail, ports[0], ports[1], ports[3]);
        }
        ctx->rtmDiags()->of(RuntimeDiag::PassBoundaryPorts).commit(spec, ports[1], detail);
        CAMEL_LOG_INFO_S("Pass", "run | passes | FAIL {} (ports)", spec);
        return true;
    }
    const std::string boundary = entryExitViolation(program);
    if (!boundary.empty()) {
        ctx->rtmDiags()->of(RuntimeDiag::PassBoundaryNodes).commit(spec, "graph", boundary);
        CAMEL_LOG_INFO_S("Pass", "run | passes | FAIL {} (entry/exit)", spec);
        return true;
    }
    // Every effect in the program the pass returns stands on a read of its value or on a place
    // in its chain (design principles 3.1, 3.3 as amended). This is asked of the whole
    // program, not only what the pass touched. An effect retained after removing its last
    // reader still needs a credential; a preserving transformation may route it through
    // a `GATE` that reads it. A selected intentional deletion may instead erase the
    // genuinely undemanded node. Neither route may leave an orphan effect behind.
    const EffectCredentialViolation credential = effectCredentialViolation(program, ctx);
    if (!credential.text.empty()) {
        auto diag = ctx->rtmDiags()->of(RuntimeDiag::PassInternalError);
        if (credential.origin != 0) {
            diag.atOrigin(credential.origin);
        }
        diag.commit(spec, credential.text);
        CAMEL_LOG_INFO_S("Pass", "run | passes | FAIL {} (effect credential)", spec);
        return true;
    }
    // Analysis 4.1, effect containment: at each call site the footprint of the function value
    // called must not exceed what the type at the call site declares. The message names the
    // call node and the accesses beyond its type, because those two are what a reader has to
    // look at: the type is the promise a caller relies on. When the footprint reaches a
    // resource no clause can name, the message names the node inside the body that makes that
    // reading too, and says why it cannot be named: that reading is refused rather than
    // counted, so the node is what the reader has to go and fix.
    //
    // The check also says what it declined to judge. That reading is a diagnostic line on the
    // `Pass` scope and not an environment switch, because a count decides only how much is
    // printed: the log threshold is a command-line flag (`-vv`, or `--log-include Pass` for the
    // one scope), and the environment is not where a run's settings come from -- the same rule
    // as pass settings being pass parameters (AGENTS.md). A count is how "I looked and it is
    // fine" is told apart from "I refused to look": a decline is the analysis saying it cannot
    // name the resource, and a number that only ever grows is how that shows up. The `any
    // unknown` component is a refusal, not a decline -- the run stops on it -- and it is still
    // printed so that a refused run's summary says how many such readings the refusal was
    // about.
    //
    // The ask is made of the graphs whose closure changed since the last boundary answered the
    // program: a graph whose content changed, a graph whose references or calls resolve to
    // another graph or another version now, and every graph that reaches one of those
    // (`ContainmentAnswers`). A graph answered once is measured once however many call sites
    // reach it, and a boundary whose program is unchanged asks nothing at all.
    std::vector<camel::runtime::GCGraph *> graphs;
    for (camel::runtime::GCGraph *graph : program.graphs()) {
        if (graph != nullptr) {
            graphs.push_back(graph);
        }
    }
    ContainmentAnswers &answers = containmentAnswers();
    const uint64_t tables       = camel::runtime::environmentTableEpoch();
    if (answers.context != ctx.get()) {
        answers         = ContainmentAnswers{};
        answers.context = ctx.get();
        answers.tables  = tables;
    } else if (
        answers.answered.size() + answers.reached.size() + answers.footprints.size() >
        kContainmentAnswersCap) {
        answers.answered.clear();
        answers.reached.clear();
        answers.footprints.clear();
    }
    // The same held graph versions under the same tables are the same program: nothing about
    // containment changed, and nothing is read.
    bool unchanged = answers.tables == tables && graphs.size() == answers.answered.size();
    if (unchanged) {
        for (const camel::runtime::GCGraph *graph : graphs) {
            const auto kept = answers.answered.find(static_cast<uint32_t>(graph->id()));
            if (kept == answers.answered.end() || kept->second != graph->revision()) {
                unchanged = false;
                break;
            }
        }
    }
    if (!unchanged) {
        // What every graph version the program reaches holds now, read once each: the boundary
        // compares it with what the last boundary recorded. A graph not recorded before, or whose
        // own revision or resolved references and calls differ, is where the answers have to be
        // taken again; everything that reaches it is asked again with it.
        struct Read {
            camel::runtime::GCGraph *graph = nullptr;
            uint64_t revision              = 0;
            std::vector<std::pair<uint32_t, uint64_t>> targets;
            std::vector<const camel::runtime::GCGraph *> targetGraphs;
            bool differs = false;
        };
        std::unordered_map<const camel::runtime::GCGraph *, Read> read;
        read.reserve(graphs.size());
        std::vector<camel::runtime::GCGraph *> pending;
        for (camel::runtime::GCGraph *graph : graphs) {
            read.emplace(graph, Read{.graph = graph, .revision = graph->revision()});
            pending.push_back(graph);
        }
        while (!pending.empty()) {
            camel::runtime::GCGraph *graph = pending.back();
            pending.pop_back();
            Read &here = read.at(graph);
            program.traceGraphs(*graph, [&](camel::runtime::GCGraph *next) {
                if (next == nullptr) {
                    return;
                }
                here.targetGraphs.push_back(next);
                here.targets.emplace_back(static_cast<uint32_t>(next->id()), next->revision());
                if (read.find(next) == read.end()) {
                    read.emplace(next, Read{.graph = next, .revision = next->revision()});
                    pending.push_back(next);
                }
            });
            std::sort(here.targets.begin(), here.targets.end());
        }
        for (auto &item : read) {
            Read &entry     = item.second;
            const auto kept = answers.reached.find(
                std::pair{static_cast<uint32_t>(entry.graph->id()), entry.revision});
            entry.differs = kept == answers.reached.end() ||
                            kept->second.revision != entry.revision ||
                            kept->second.targets != entry.targets;
        }
        // A graph that reaches a graph that differs is asked again too: walk the references
        // backwards from the graphs that differ.
        std::unordered_map<
            const camel::runtime::GCGraph *,
            std::vector<const camel::runtime::GCGraph *>>
            callers;
        for (auto &item : read) {
            for (const camel::runtime::GCGraph *target : item.second.targetGraphs) {
                callers[target].push_back(item.second.graph);
            }
        }
        std::unordered_set<const camel::runtime::GCGraph *> again;
        std::vector<const camel::runtime::GCGraph *> work;
        for (auto &item : read) {
            if (item.second.differs && again.insert(item.second.graph).second) {
                work.push_back(item.second.graph);
            }
        }
        while (!work.empty()) {
            const camel::runtime::GCGraph *graph = work.back();
            work.pop_back();
            const auto found = callers.find(graph);
            if (found == callers.end()) {
                continue;
            }
            for (const camel::runtime::GCGraph *caller : found->second) {
                if (again.insert(caller).second) {
                    work.push_back(caller);
                }
            }
        }
        // Only a graph this program holds has a content version an answer can be kept under; a
        // draft or a graph of another program is asked every time.
        std::unordered_map<const camel::graph::Graph *, uint32_t> held;
        held.reserve(graphs.size());
        for (camel::runtime::GCGraph *graph : graphs) {
            held.emplace(graph, static_cast<uint32_t>(graph->id()));
        }
        for (camel::runtime::GCGraph *graph : graphs) {
            if (again.contains(graph)) {
                answers.footprints.erase(static_cast<uint32_t>(graph->id()));
            }
        }
        camel::runtime::ResourceOwner owner = camel::runtime::frozenResourceOwner(program);
        owner.cachedFootprint =
            [&](const camel::graph::Graph &graph) -> std::optional<camel::runtime::GraphFootprint> {
            const auto which = held.find(&graph);
            if (which == held.end()) {
                return std::nullopt;
            }
            const auto kept = answers.footprints.find(which->second);
            if (kept == answers.footprints.end()) {
                return std::nullopt;
            }
            return kept->second;
        };
        owner.cacheFootprint = [&](const camel::graph::Graph &graph,
                                   camel::runtime::GraphFootprint footprint) {
            const auto which = held.find(&graph);
            if (which != held.end()) {
                answers.footprints.emplace(which->second, std::move(footprint));
            }
        };
        camel::runtime::EffectContainmentReport report;
        const camel::runtime::GCGraph *refused = nullptr;
        std::optional<camel::runtime::EffectContainment> containment;
        bool asked = false;
        for (camel::runtime::GCGraph *graph : graphs) {
            const auto kept  = answers.answered.find(static_cast<uint32_t>(graph->id()));
            const bool needs = again.contains(graph) || kept == answers.answered.end() ||
                               kept->second != graph->revision();
            if (!needs) {
                continue;
            }
            asked      = true;
            auto found = camel::runtime::effectContainmentViolation(owner, *graph, &report);
            if (!found.has_value()) {
                continue;
            }
            if (!containment.has_value()) {
                refused     = graph;
                containment = std::move(found);
            }
        }
        // A reading of the effect-containment summary, on the run's tracing channel
        // (`--trace effects`) and not on a log scope: one kind of reading, one way to ask for it.
        // The counts are of the graphs this boundary asked; a boundary that found every graph
        // answered asked nothing and says nothing. The text is that of a log line, down to the
        // trailing newline.
        if (asked) {
            camel::core::trace(camel::core::TraceArea::Effects) << std::format(
                "run | passes | effect containment: checked {} call site(s), declined {} "
                "reading(s) (any unknown {} / any object {} / any handle {} / variable cell {} / "
                "unresolved {} / other {})\n",
                report.checked,
                report.declined(),
                report.anyUnknown,
                report.anyObject,
                report.anyHandle,
                report.variableCell,
                report.unresolved,
                report.other);
        }
        if (containment.has_value()) {
            ctx->rtmDiags()
                ->of(RuntimeDiag::PassEffectContainment)
                .commit(spec, effectContainmentText(program, *refused, *containment));
            CAMEL_LOG_INFO_S("Pass", "run | passes | FAIL {} (effect containment)", spec);
            return true;
        }
        // The next boundary reads this one's answers: record what they were answered from.
        answers.tables = tables;
        answers.answered.clear();
        for (camel::runtime::GCGraph *graph : graphs) {
            answers.answered.emplace(static_cast<uint32_t>(graph->id()), graph->revision());
        }
        for (auto &item : read) {
            ContainmentAnswers::Reached kept;
            kept.revision              = item.second.revision;
            kept.targets               = std::move(item.second.targets);
            answers.reached[std::pair{
                static_cast<uint32_t>(item.second.graph->id()),
                item.second.revision}] = std::move(kept);
        }
        for (auto it = answers.footprints.begin(); it != answers.footprints.end();) {
            if (!answers.answered.contains(it->first)) {
                it = answers.footprints.erase(it);
            } else {
                ++it;
            }
        }
    }
    return false;
}
} // namespace

namespace {

/// What a pass gave up with, as the diagnostic that says so. One function, because two places
/// receive it: where a pass runs (`apply` threw) and where a pass is built (`factory(ctx)` threw).
/// A pass's parameters are checked while it is constructed, and that check reports through the same
/// runtime diagnostics the pass uses when it runs -- so the two places have the same job, and a
/// second copy of this would be a second answer to what a pass's failure is called.
void reportPassFailure(const context_ptr_t &ctx, const std::string &name, const std::exception &e) {
    // The pass execution scope drops the unfinished loops' activities when this failure leaves the
    // pass; this function only turns the exception into the diagnostic that reports it.
    // A pass that gives up with a plain exception (graph validation at commit, the execution-order
    // builder meeting a cycle, an arena limit) hit a defect of the compiler, not of the program. It
    // is still reported as a diagnostic, so that --output-format json stays a valid diagnostics
    // array. There is no source position for it. The stage names the pass even for a scheduling
    // pass: the failure belongs to the pass, whatever part of the program had run.
    setPipelineStage("pass:" + specName(name));
    std::string what = e.what();
    while (!what.empty() && (what.back() == '.' || what.back() == '\n')) {
        what.pop_back(); // the diagnostic's message ends the sentence itself
    }
    try {
        ctx->rtmDiags()->of(RuntimeDiag::PassInternalError).commit(name, what);
    } catch (const camel::core::error::DiagnosticsLimitExceededBaseException &) {
        // The diagnostic is recorded; the limit is what throws. Letting it out of a catch handler
        // is how this became `terminate` in the first place.
    }
}

/// Build a pass, and receive what its construction reports.
///
/// Construction is where a pass's parameters are checked: `std::opt settle_runs=0` is refused in
/// the maker, with `RuntimeDiag::InvalidArgument` naming the pass and the value. That diagnostic is
/// committed to the context like any other, and at the context's diagnostics limit the commit
/// throws
/// -- which, escaping from a construction site, reached the driver and became `std::terminate` with
/// exit code 134, for a program the compiler had refused correctly.
///
/// So a construction site receives too, and it receives the same way the running site does: a throw
/// from the diagnostics limit means the diagnostic is already recorded, and the caller's
/// `hasErrors()` is what turns it into a refusal with a non-zero exit; anything else is a pass that
/// broke while being built, which `reportPassFailure` reports exactly as a break while running.
std::unique_ptr<GraphIRPass> constructPass(const context_ptr_t &ctx, const std::string &name) {
    // A pass is built more than once on the way in -- twice by the pre-checks that ask what kind it
    // is, and once when the pipeline builds it. A refused parameter is recorded the first time, so
    // every later construction would record the same diagnostic again: the run reported
    // 'settle_runs must be at least 1, got 0' twice before this. Once a diagnostic is recorded,
    // nothing else is built.
    if (ctx && ctx->rtmDiags()->hasErrors()) {
        return nullptr;
    }
    auto resolved = resolvePassWithModule(name, ctx);
    if (!resolved.factory) {
        return nullptr;
    }
    try {
        return resolved.factory(ctx);
    } catch (const camel::core::error::DiagnosticsLimitExceededBaseException &) {
        return nullptr;
    } catch (const std::exception &e) {
        reportPassFailure(ctx, name, e);
        return nullptr;
    }
}

} // namespace

namespace {

/// A function value a pass handed on, and the hold of it the pipeline carries from one pass to the
/// next. The root follows the value across the safepoints of the passes that run (a RootHandle
/// traces and does not count), and the one reference the value is held by lives here too, given
/// back when the hold gives the value up -- the root goes first, so a value whose last reference
/// this is is not freed under a handle that still names it. A pass hands its answer on with one
/// reference of its own and the hold is where that reference goes; every hold that names a value
/// owns one reference for it.
class CarriedFunction final {
  public:
    CarriedFunction() = default;
    ~CarriedFunction() { giveBack(); }
    CarriedFunction(const CarriedFunction &)            = delete;
    CarriedFunction &operator=(const CarriedFunction &) = delete;
    CarriedFunction(CarriedFunction &&other) noexcept : root_(std::move(other.root_)) {}
    CarriedFunction &operator=(CarriedFunction &&other) noexcept {
        if (this != &other) {
            giveBack();
            root_ = std::move(other.root_);
        }
        return *this;
    }

    /// A hold of the value `root` names, with the reference the caller hands over for it.
    static CarriedFunction holding(std::shared_ptr<camel::core::mm::RootHandle> root) {
        CarriedFunction carried;
        carried.root_ = std::move(root);
        return carried;
    }

    /// A hold of the value `root` names, with one reference taken for it: a value the caller only
    /// borrows, such as the subject a pass call is applied to.
    static CarriedFunction taking(const std::shared_ptr<camel::core::mm::RootHandle> &root) {
        if (root != nullptr && root->getAs<Function>() != nullptr) {
            const_cast<Function *>(root->getAs<Function>())->retainCount();
        }
        return holding(root);
    }

    /// The value named, or null. The pointer is good until the next safepoint; read the value
    /// through the hold again after one.
    const Function *function() const {
        return root_ != nullptr ? root_->getAs<Function>() : nullptr;
    }

    /// Takes the value and the reference the hold has for it over for a caller that keeps them
    /// itself: the root comes back and this hold gives nothing back.
    std::shared_ptr<camel::core::mm::RootHandle> release() { return std::move(root_); }

    /// Gives the reference back and drops the root, in that order: the trace goes before the count,
    /// so a value whose count this reaches zero is not freed under a handle that still names it.
    void giveBack() {
        if (root_ == nullptr) {
            return;
        }
        const Function *held = root_->getAs<Function>();
        root_.reset();
        if (held != nullptr) {
            const_cast<Function *>(held)->releaseCount();
        }
    }

  private:
    std::shared_ptr<camel::core::mm::RootHandle> root_;
};

} // namespace

void PassRunResult::releaseFunction() {
    functionRoot.reset();
    if (function != nullptr) {
        const_cast<Function *>(function)->releaseCount();
        function = nullptr;
    }
}

PassRunResult applyRegisteredPass(
    const camel::runtime::Program *program, const std::string &spec, const context_ptr_t &ctx,
    std::ostream &os, GraphIRPass *caller, const camel::runtime::GCGraph *entry) {
    // The program this pass is given stays held while it runs: resolving the pass and settling the
    // programs it makes can collect, and nothing else reaches a program a caller handed in
    // privately.
    std::optional<camel::runtime::ProgramHold> givenHold;
    if (ctx != nullptr && program != nullptr) {
        givenHold.emplace(*ctx, program);
    }
    ResolvedPass resolved = resolvePassWithModule(spec, ctx);
    if (!resolved.factory) {
        // No pipeline source here (a pass run by name from a tool): the first line is the call.
        throwUnresolvedPass(spec, resolved, 0, ctx);
    }
    // The old program's content is read here, before the pass runs (graphRevisionsOf), and so are
    // the graph ids it held (`graphIdsHeld`): the program a pass returns is not read once it has
    // returned.
    const std::unordered_map<uint32_t, uint64_t> beforeRevisions = graphRevisionsOf(program);
    GraphIdsHeld givenGraphs = program != nullptr ? graphIdsHeld(*program) : GraphIdsHeld{};
    auto pass                = constructPass(ctx, spec);
    if (!pass) {
        // Construction reported: the diagnostic is recorded, and the caller prints it.
        return {nullptr, {}, nullptr, true, false};
    }
    // This pass execution owns the activities its run leaves when it ends, on any exit path. It is
    // declared after the pass so it runs before the pass it belongs to is destroyed.
    PassExecutionScope passExecution(ctx);
    // The program this pass is given, read before it runs: the boundary check below compares the
    // effects of the two, and the program a pass returns is not read once it has returned. With no
    // context there is no store to ask and no diagnostic to report a violation with (the check
    // below is skipped in that case), so the effects are not read either.
    const ProgramEffects effectsBefore = program != nullptr && ctx != nullptr
                                             ? collectEffects(ctx->factsStore(), *program)
                                             : ProgramEffects{};
    // A scheduling pass is the one kind that executes, so it is the one kind for which "which graph
    // the run starts from" is a question: `applyFrom` answers it and its default is `apply`.
    auto *scheduling                 = dynamic_cast<GraphSchedulePass *>(pass.get());
    const Function *producedFunction = scheduling != nullptr
                                           ? scheduling->applyFrom(program, entry, os)
                                           : pass->apply(program, os);
    // Root the function value the pass handed on before anything else can collect: it lives on
    // the heap, and the program it names stays alive only through it. Every read after this is
    // through the hold, which also carries the reference the pass answered with: a path that does
    // not hand the value on with the result gives the reference back with the hold's end.
    CarriedFunction answer;
    if (producedFunction != nullptr) {
        answer = CarriedFunction::holding(
            std::make_shared<camel::core::mm::RootHandle>(
                camel::core::mm::autoSpace(),
                const_cast<Function *>(producedFunction),
                nullptr,
                "camel.pass.function"));
    }
    if (pass->hasErrorValue()) {
        if (caller != nullptr) {
            caller->failWithErrorValue(pass->errorValue(), pass->errorCause());
        } else {
            // A pass is `(f: F) => F!` (design principles 10.1): the value it ends with instead of
            // a program IS its answer, and handing it to the caller is how that answer travels.
            // With no caller there is nobody to hand it to, and dropping it would let the run go on
            // as if the pass had succeeded. Nothing reaches this branch today (both call sites pass
            // `this`), and the branch is here so that a future one cannot be silent.
            if (ctx) {
                ctx->rtmDiags()
                    ->of(RuntimeDiag::PassInternalError)
                    .commit(
                        spec,
                        "the pass ended with an error value and the caller that ran it has none to "
                        "give it to");
            }
            return {nullptr, {}, nullptr, true, false};
        }
    }
    if (answer.function() == nullptr) {
        // The one place an empty answer is an answer: an execution pass ran and there is nothing to
        // hand on. Every other empty answer is a failure, and stays one (the field is false).
        return {
            nullptr,
            {},
            nullptr,
            true,
            scheduling != nullptr && scheduling->executesTheProgram()};
    }
    const Function *function = answer.function();
    // The program the pass answered is the one that holds the value's graph: the pair (graph,
    // table) names it among the programs the facts store reads (a transform's encoded group, a
    // closure program, a committed program). A value whose graph no finished program holds has no
    // program to hand on.
    const camel::runtime::Program *produced =
        ctx != nullptr && function != nullptr && function->graph() != nullptr
            ? camel::core::context::ContextRuntimeFacts(*ctx).programOfRuntimeGraphForFacts(
                  *function->graph(),
                  function->envTable())
            : nullptr;
    if (function == nullptr || produced == nullptr) {
        if (ctx) {
            ctx->rtmDiags()
                ->of(RuntimeDiag::PassInternalError)
                .commit(spec, "the pass handed on a function value without a program");
        }
        return {nullptr, {}, nullptr, true, false};
    }
    // A pass is given more than the target program: its parameters carry function values and
    // rule sets, and the rule set's function graphs are part of what the pass runs with. The
    // boundary reads them as given, not as edits the pass made; they are read here, after the
    // pass built them while it ran, and the target's own ids were read before it ran.
    for (const uint32_t id : pass->parameterGraphIds()) {
        givenGraphs.insert(id);
    }
    // The check every pass ends with, for a pass a pass runs by name.
    if (ctx != nullptr && passBoundaryViolation(
                              ctx,
                              spec,
                              *produced,
                              effectsBefore,
                              false,
                              program != nullptr ? &givenGraphs : nullptr)) {
        return {nullptr, {}, nullptr, true, false};
    }
    const bool changed = programContentChanged(program, beforeRevisions, produced);
    if (ctx) {
        deliverPassWarnings(*ctx, spec);
        // A pass that made a new program hands it on, and the program it was given is no longer
        // needed here: whoever still holds it (a function value, a ProgramHold) keeps it.
        if (produced != nullptr && produced != program) {
            ctx->settleRuntimeGraphs(produced);
        }
        if (ctx->rtmDiags()->hasErrors()) {
            return {nullptr, {}, nullptr, true, false};
        }
    }
    PassRunResult result;
    // The boundary checks and the settling can collect and move the value: read it through
    // the root again before handing the result on.
    result.function     = answer.function();
    result.functionRoot = answer.release();
    result.program      = produced;
    result.changed      = changed;
    return result;
}

namespace {

/// The function value a pass hands on, with the captures the value it was applied to carried
/// over. A product that rewrites the same function graph and carries no closure of its own is a
/// rewrite of that value: the result is made over the product's graph and table, carrying a copy
/// of the previous value's captures. A product naming another graph, or carrying captures of its
/// own, is used as it is. `keepPreviousOnSameGraph` lets a caller holding the previous value itself
/// receive that value when the product names the same graph version instead of a copy over it.
///
/// `previous` is the value the pipeline carried into this pass, with the reference the pipeline has
/// for it (a pass call's subject, held by its caller, is taken into the hold first). `productRoot`
/// names the value the pass answered with, with the reference the pass handed on. The hold that
/// comes back owns one reference for the value it names; the reference of a value not carried on
/// comes back here: the product's when the previous value is carried on instead or a value is made
/// over the product's pair, and the previous value's when the product is carried on or the pass
/// consumed the program.
CarriedFunction carryFunctionCaptures(
    CarriedFunction previous, std::shared_ptr<camel::core::mm::RootHandle> productRoot,
    bool keepPreviousOnSameGraph) {
    const Function *prior    = previous.function();
    const Function *produced = productRoot != nullptr ? productRoot->getAs<Function>() : nullptr;
    // The root goes before the count: a value whose last reference this is must not be freed under
    // a handle that still names it.
    const auto giveBackProduct = [&productRoot, produced]() {
        productRoot.reset();
        if (produced != nullptr) {
            const_cast<Function *>(produced)->releaseCount();
        }
    };
    if (prior == nullptr || produced == nullptr) {
        // Nothing to carry over from. The product is the next value with the reference it came
        // with; a previous value the hold still has gives its reference back with the hold's end.
        return CarriedFunction::holding(std::move(productRoot));
    }
    camel::runtime::GCGraph *productGraph = produced->graph();
    if (productGraph == nullptr) {
        return CarriedFunction::holding(std::move(productRoot));
    }
    const camel::runtime::EnvTable *productTable = produced->envTable();
    const bool hasOwnCaptures =
        produced->closureType() != nullptr && produced->closureType()->size() != 0;
    const bool rewritesTheSameGraph =
        prior->graph() != nullptr && productGraph->id() == prior->graph()->id();
    if (!rewritesTheSameGraph || hasOwnCaptures) {
        // The product is used as it is; the previous value gives its reference back with the
        // hold's end.
        return CarriedFunction::holding(std::move(productRoot));
    }
    if ((keepPreviousOnSameGraph && productGraph == prior->graph()) ||
        (prior->graph() == productGraph && prior->envTable() == productTable)) {
        // The previous value is carried on with the reference the hold has for it; the product's
        // reference comes back.
        giveBackProduct();
        return std::move(previous);
    }
    const camel::core::mm::NoCollectionScope noCollection;
    // The product names the same function identity in its own graph version and table: the value
    // is made over the product's pair, carrying a copy of the previous value's captures.
    auto *result =
        Function::createOver(*prior, productGraph, camel::core::mm::autoSpace(), productTable);
    // The value made over the product's pair is rooted before the product's reference comes back:
    // the root goes first, and the freshly made value is never held only by its count.
    CarriedFunction carried = CarriedFunction::holding(
        std::make_shared<camel::core::mm::RootHandle>(
            camel::core::mm::autoSpace(),
            result,
            nullptr,
            "camel.pass.result"));
    giveBackProduct();
    return carried;
}

/// Marks the closure program a pass runs on readable to the facts store for as long as the pass
/// runs, and takes the mark back when the pass is over: the registry of facts-visible programs has
/// the same length before and after a pass.
class FactsVisibleProgram {
  public:
    FactsVisibleProgram(const context_ptr_t &context, const camel::runtime::Program *program)
        : context_(context) {
        if (context_ != nullptr && program != nullptr) {
            // The mark names the program to the facts store for the whole pass, so the scope roots
            // it until the mark is taken back.
            program_ = camel::runtime::ProgramHold(*context_, program);
            camel::core::context::ContextRuntimeFacts(*context_).noteFactsRuntimeProgram(program_);
        }
    }
    ~FactsVisibleProgram() {
        if (context_ != nullptr && program_) {
            camel::core::context::ContextRuntimeFacts(*context_).forgetFactsRuntimeProgram(
                program_);
        }
    }
    FactsVisibleProgram(const FactsVisibleProgram &)            = delete;
    FactsVisibleProgram &operator=(const FactsVisibleProgram &) = delete;

  private:
    context_ptr_t context_;
    camel::runtime::ProgramHold program_;
};

} // namespace

PassRunResult applyRegisteredPass(
    const Function *function, const std::string &spec, const context_ptr_t &ctx, std::ostream &os,
    GraphIRPass *caller) {
    if (function == nullptr) {
        return applyRegisteredPass(nullptr, spec, ctx, os, caller, nullptr);
    }
    if (ctx == nullptr) {
        // The base of a pass call is the closure of the function value it names, and a closure is
        // opened in a context. Without a context there is nothing to build it in.
        return {nullptr, {}, nullptr, true, false};
    }
    // The function value the call names is read again after the pass runs: `apply` is a safepoint
    // window, and a pointer read before it names memory the collector may have moved. The handle
    // roots it and follows it, and the base program is its closure (graphs and environment tables),
    // not the program the value happened to be made in.
    auto baseRoot = std::make_shared<camel::core::mm::RootHandle>(
        camel::core::mm::autoSpace(),
        const_cast<Function *>(function),
        nullptr,
        "camel.pass.base");
    const Function *base = baseRoot->getAs<Function>();
    std::optional<camel::runtime::ProgramHold> closureHold;
    closureHold.emplace(*ctx, ctx->reserveProgram());
    // Reserving the closure program is a safepoint: read the value through its root again
    // before it is the subject of the closure, and again after the closure has been built.
    base = baseRoot->getAs<Function>();
    camel::runtime::ProgramGraphHold(*closureHold->get()).holdClosureOf(*base);
    // The pass runs on this closure, and the values its passes make over it are this program's
    // subjects: the closure carries a table set of its own (holdClosureOf) and is readable to the
    // facts lookup while the pass runs, so a pass that asks which program a value belongs to is
    // answered with the program it was given, not the program the value was read from. The mark
    // is taken back when the pass is over.
    FactsVisibleProgram closureFacts(ctx, closureHold->get());
    closureHold->get()->setContext(ctx->handle());
    base                                 = baseRoot->getAs<Function>();
    const camel::runtime::GCGraph *entry = base->graph();
    PassRunResult run = applyRegisteredPass(closureHold->get(), spec, ctx, os, caller, entry);
    if (run.functionRoot == nullptr) {
        return run;
    }
    // The pass handed on a function value. A result that names the same function graph (the same
    // graph id, whether it is the same version or a newer version the pass made) is a rewrite of
    // the function the call named, and the caller's closure is that function's closure; a result
    // that names another graph is another function value, whose own captures are its own. A result
    // that carries a closure of its own is used as it is in either case: replacing its captures
    // with the caller's would run the wrong values. The value is held only by its root: read it
    // from that root again after the carry has decided. The caller owns the reference the result
    // comes with, so the hold it carries goes to the result with the value, and the subject the
    // call names is taken into the hold: it is held by the caller of the call, not by this one.
    CarriedFunction carried =
        carryFunctionCaptures(CarriedFunction::taking(baseRoot), std::move(run.functionRoot), true);
    run.function     = carried.function();
    run.functionRoot = carried.release();
    run.program =
        run.function != nullptr && run.function->graph() != nullptr
            ? camel::core::context::ContextRuntimeFacts(*ctx).programOfRuntimeGraphForFacts(
                  *run.function->graph(),
                  run.function->envTable())
            : nullptr;
    return run;
}

bool checkPassBoundary(
    const context_ptr_t &ctx, const std::string &spec, const camel::runtime::Program &before,
    const camel::runtime::Program &after) {
    return passBoundaryViolation(ctx, spec, after, collectEffects(ctx->factsStore(), before), true);
}

bool checkPassBoundary(
    const context_ptr_t &ctx, const std::string &spec, const Function &before,
    const Function &after) {
    // The selected boundary check reads the closure of each function value, so a value that lives
    // in another program than the running one is checked on its own graph and tables.
    camel::runtime::ProgramHold beforeClosure(*ctx, ctx->reserveProgram());
    camel::runtime::ProgramGraphHold(*beforeClosure).holdClosureOf(before);
    beforeClosure->setContext(ctx->handle());
    camel::runtime::ProgramHold afterClosure(*ctx, ctx->reserveProgram());
    camel::runtime::ProgramGraphHold(*afterClosure).holdClosureOf(after);
    afterClosure->setContext(ctx->handle());
    return checkPassBoundary(ctx, spec, *beforeClosure, *afterClosure);
}

void setRunPassTarget(const std::string &name) { runPassTargetOverride() = name; }

std::string runPassTarget() {
    if (!runPassTargetOverride().empty()) {
        return runPassTargetOverride();
    }
    return kRunPassDefaultTarget;
}


namespace {

/// The kernel of `std::run`: the step that runs the program, handed to the pass the run's
/// configuration names (`passes.run`, `setRunPassTarget` above).
///
/// The step is a pass like any other -- a declaration in `std.cml`, a kernel here -- and what it
/// does is hand the program to that pass: the choice is the run's configuration, not a second
/// table of names and not a branch in the resolution of a written name. A pipeline that writes
/// `std::run` and one that writes nothing take the same step here: the name is the declaration's,
/// and this is the kernel the declaration names.
///
/// It reads no parameters of its own: the parameters belong to the pass it hands the program to,
/// and are read from that pass's own declaration (`constructPass` below asks them the way every
/// other written name does). Nothing writes `std::run` with a parameter beside it today, and a
/// parameter written there would be the one thing this step cannot carry.
std::unique_ptr<GraphIRPass> makeRunPass(const context_ptr_t &ctx, const PassArgs &) {
    const std::string target          = runPassTarget();
    std::unique_ptr<GraphIRPass> pass = constructPass(ctx, target);
    if (!pass) {
        // Construction reported its own problem (a refused parameter, a pass that broke while
        // being built); with nothing to run, the refusal is the run's.
        throw DiagnosticBuilder::of(RuntimeDiag::InvalidPassParameter)
            .commit(
                kRunPassName,
                std::format("`passes.run` names '{}', which is not a pass", target));
    }
    return pass;
}

} // namespace

/// One kernel, written where the pass is: a `PassKernel` names `std::run` and builds the step, the
/// same shape every other pass's kernel has, so the declaration and the kernel are one pair the
/// declaration check reads (`test/tools/check-pass-declarations.mjs`) rather than a registry entry
/// beside it. The name is the literal the declaration writes; `kRunPassName` is the same string and
/// names the setting's subject in diagnostics.
CAMEL_PASS_KERNEL(runPassKernel, "std:run", [](const context_ptr_t &ctx, const PassArgs &args) {
    return makeRunPass(ctx, args);
});

namespace {

/// `std::run` runs the program, so the pass it names has to be a scheduling pass. The value is
/// the run configuration's (`passes.run`), not the pipeline's, so a wrong one is refused before
/// anything runs and the diagnostic names the setting: the name is spelled in the pipeline, and
/// the setting is what has to be changed. The check runs where every other pass name is checked
/// (`requireKnownPasses`), on the lists a run is about to execute.
void requireRunPassTarget(const context_ptr_t &ctx) {
    const std::string target = runPassTarget();
    const auto resolved      = resolvePassWithModule(target, ctx);
    if (!resolved.factory) {
        throw DiagnosticBuilder::of(RuntimeDiag::InvalidPassParameter)
            .commit(
                kRunPassName,
                std::format("`passes.run` names '{}', which is not a pass", target));
    }
    const auto pass = constructPass(ctx, target);
    if (!pass) {
        return; // construction reported its own problem
    }
    if (dynamic_cast<GraphSchedulePass *>(pass.get()) == nullptr) {
        throw DiagnosticBuilder::of(RuntimeDiag::InvalidPassParameter)
            .commit(
                kRunPassName,
                std::format(
                    "`passes.run` names '{}', which is not a scheduling pass; `{}` runs the "
                    "program, so it can only hand it to a pass that runs it",
                    target,
                    kRunPassName));
    }
}

} // namespace

void requireKnownPasses(const std::vector<std::string> &passes, const context_ptr_t &ctx) {
    for (size_t i = 0; i < passes.size(); ++i) {
        const auto &name = passes[i];
        if (specName(name) == kRunPassName) {
            requireRunPassTarget(ctx);
        }
        auto resolved = resolvePassWithModule(name, ctx);
        if (!resolved.factory) {
            // One pass per line of the pipeline (`--passes a,b` or the passes after the file),
            // so a parameter diagnostic points at the line the call is written on.
            throwUnresolvedPass(name, resolved, i, ctx);
        }
    }
}

std::optional<size_t>
firstConsumingPass(const std::vector<std::string> &passes, const context_ptr_t &ctx) {
    for (size_t i = 0; i < passes.size(); ++i) {
        auto factory = resolvePassWithModule(passes[i], ctx).factory;
        if (!factory) {
            continue;
        }
        const auto pass = constructPass(ctx, passes[i]);
        if (!pass) {
            continue; // construction reported; the pipeline build below is where it stops
        }
        if (dynamic_cast<GraphSchedulePass *>(pass.get()) != nullptr) {
            return i;
        }
    }
    return std::nullopt;
}

bool passListEndsWithoutExecuting(const std::vector<std::string> &passes, const context_ptr_t &) {
    if (passes.empty()) {
        return false; // the fallback scheduling pass runs the program
    }
    // A scheduling pass that produces no effect executes nothing, so a list that ends in it
    // executes nothing. Every other scheduling pass runs the program, and a translation pass hands
    // the graph on to whatever follows -- the fallback when nothing does.
    //
    // Which pass that is comes from the pass itself (`NopPass::kName`, `executesTheProgram`), not
    // from a spelling written here: this question is asked before the program is compiled and so
    // before any pass can be built, and it must not be the one place that answers "does this pass
    // execute" a second time.
    return specName(passes.back()) == NopPass::kName;
}

namespace {

/// The readers `registerKernelTimingProbe` has taken. An install entry writes them before the
/// first program compiles; a run only reads them.
constexpr ::std::size_t kKernelTimingProbeLimit = 4;

struct KernelTimingProbes {
    KernelTimingProbe readers[kKernelTimingProbeLimit] = {};
    ::std::size_t count                                = 0;
};

KernelTimingProbes &kernelTimingProbes() {
    static KernelTimingProbes probes;
    return probes;
}

} // namespace

void registerKernelTimingProbe(KernelTimingProbe probe) {
    GUARD(probe != nullptr, "a kernel-timing reader handed to the kernel");
    KernelTimingProbes &probes = kernelTimingProbes();
    GUARD(
        probes.count < kKernelTimingProbeLimit,
        "the kernel-timing readers registered must stay under the table's size");
    probes.readers[probes.count++] = probe;
}

/// True when the pipeline asks for the kernel-timing table.
///
/// The answer is a word of the pipeline, and it has to be known earlier than the pass that reads
/// it: a module's kernel map is built while the program compiles (a native declaration is checked
/// against the kernel that serves it), so the map holds timing trampolines only if the flag is set
/// before the first module is parsed.
///
/// Which pass asks, and through which of its parameters, is that pass's own statement: the reader
/// answers it and `registerKernelTimingProbe` brings the reader here, so this asks a table and
/// names no pass and no parameter of its own. A specification the dispatch will refuse is not the
/// readers' question to answer: a reader leaves it to the dispatch, which reports it with a
/// position.
bool pipelineAsksKernelTiming(
    const std::vector<std::string> &passes, const camel::core::context::context_ptr_t &ctx) {
    const KernelTimingProbes &probes = kernelTimingProbes();
    for (::std::size_t i = 0; i < probes.count; ++i) {
        if (probes.readers[i](passes, ctx)) {
            return true;
        }
    }
    return false;
}

std::optional<Diagnostic>
passesNeverRunWarning(const std::vector<std::string> &passes, const context_ptr_t &ctx) {
    const auto consumer = firstConsumingPass(passes, ctx);
    if (!consumer.has_value() || *consumer + 1 >= passes.size()) {
        return std::nullopt;
    }
    std::string rest;
    for (size_t i = *consumer + 1; i < passes.size(); ++i) {
        rest += (rest.empty() ? "'" : ", '") + passes[i] + "'";
    }
    auto warning =
        DiagnosticBuilder::of(RuntimeDiag::PassesNeverRun).commit(passes[*consumer], rest);
    warning.stage = "pass:" + specName(passes[*consumer]);
    return warning;
}

PassApplyResult applyPassesDetailed(
    const camel::runtime::Program *program, const std::vector<std::string> &written,
    const context_ptr_t &ctx, std::ostream &os) {
    // What runs is what was written: a pass that needs another step runs it as part of itself
    // (design principles 10.1, 10.2 -- the driver runs the pipeline the program wrote and does not
    // choose a step on the program's behalf). The log and every check below read this list, so a
    // step that runs is a step the log names.
    const std::vector<std::string> &passes = written;
    if (!passes.empty() && Logger::ShouldEmit(LogLevel::Info, "Pass")) {
        std::ostringstream seq;
        for (size_t i = 0; i < passes.size(); ++i) {
            if (i > 0)
                seq << " -> ";
            seq << passes[i];
        }
        Logger::EmitLine(
            LogLevel::Info,
            "Pass",
            std::format("run | passes | plan ({}): {}", passes.size(), seq.str()));
    }
    // Every name is checked before the first pass runs: an unknown pass written after a
    // scheduling pass must not let the program execute first.
    requireKnownPasses(passes, ctx);
    // The bodies a program holds are judged against the declarations they implement before
    // the first pass runs: a pass may rewrite across a call of such an operator, and what it
    // reads is the declaration, not the body.
    if (program != nullptr && !camel::runtime::judgeImplBodyEffects(*program, ctx)) {
        return {nullptr, PassApplyStatus::Failed, NullSlot, nullptr};
    }
    size_t passOutputIndex = 0;
    // The graph revisions the previous pass left: a graph whose revision moved (or that a pass
    // added) is stamped with the pass that made this version, so a reader of the provenance record
    // can name the pass along the version chain. A graph a pass did not change keeps its earlier
    // pass.
    std::unordered_map<uint32_t, uint64_t> lastRevisions;
    if (program != nullptr) {
        lastRevisions = graphRevisionsOf(program);
    }
    // The function value the pipeline hands the next pass, with the captures it carries. The
    // program alone is its graph and tables; the captures live only in the value, so the pipeline
    // carries the value itself from the pass that made it to the pass that runs it, with the
    // reference the pass handed it on with: the hold gives that reference back when the value is
    // replaced or the pipeline ends.
    CarriedFunction carried;
    // The closure program a previous step built for this pipeline's value; it is readable to the
    // owner lookup for the length of the step that runs on it.
    const camel::runtime::Program *factsClosure = nullptr;
    for (const auto &p : passes) {
        if (program == nullptr) {
            return {nullptr, PassApplyStatus::Consumed, NullSlot, nullptr};
        }
        // The program the pass is given is the pipeline's value, held here until the pass is done.
        std::optional<camel::runtime::ProgramHold> programHold;
        programHold.emplace(*ctx, program);
        // The program the step is given is readable to the facts lookup for the length of the step:
        // a closure the step before built (the registry has the same length before and after the
        // pipeline), and a program the pipeline was handed that no published program answers for
        // yet (`programOfRuntimeGraphForFacts`: a published program first, then a facts-visible
        // one). A fact that walks calls names its callee through the program the graph is in, so
        // the step's own program answers for its graphs while the step runs. A published program is
        // already an answer and stays in the manager's holder rows; the mark is not put on it,
        // because taking the mark back takes the program out of those rows.
        std::optional<FactsVisibleProgram> factsGuard;
        const bool publishedAsAnswer =
            program->root() != nullptr &&
            camel::core::context::ContextRuntimeFacts(*ctx).programOfRuntimeGraph(
                *program->root()) == program;
        if (program == factsClosure || !publishedAsAnswer) {
            factsGuard.emplace(ctx, program);
        }

        auto factory = findPassFactory(p, ctx);
        if (factory) {
            camel::core::mm::autoSpace().safepoint(std::format("before pass {}", p));
            EXEC_WHEN_DEBUG({ camel::DebugBreakpoint::Hit(p.c_str(), program->root()); });
            camel::utils::phase::Scope phaseScope("pass", p);
            auto pass = constructPass(ctx, p);
            if (!pass) {
                return {nullptr, PassApplyStatus::Failed, NullSlot, nullptr};
            }
            // This pass execution owns the activities its run leaves when it ends, on any exit
            // path. It is declared after the pass so it runs before the pass it belongs to is
            // destroyed.
            PassExecutionScope passExecution(ctx);
            // The debugger's observer is told which pass runs: a scheduling pass that executes the
            // program it debugs does, and a rewrite or translation pass may evaluate graphs of its
            // own. `std::nop` is a scheduling pass that does not execute, and the observer is told
            // what happens rather than what kind of pass it is.
            const auto *scheduling = dynamic_cast<GraphSchedulePass *>(pass.get());
            // The one criterion: does *this* pass execute the program. It is asked here once and
            // read below for both consequences -- the observer above and the entry's arguments.
            const bool executes = scheduling != nullptr && scheduling->executesTheProgram();
            if (auto *observer = camel::execute::executionObserver()) {
                observer->passStarting(executes, &program->root()->view());
            }
            // Diagnostics raised while this pass runs carry its stage: "run" for a scheduling pass
            // (the program executes there), "pass:<name>" for rewrite and translation passes. The
            // stage keeps naming the kind, not the run: a scheduling pass's diagnostics belong to
            // the run it is about even when it ends the pipeline without one.
            struct StageScope {
                explicit StageScope(std::string stage) { setPipelineStage(std::move(stage)); }
                ~StageScope() { setPipelineStage(""); }
            } stageScope(scheduling != nullptr ? std::string("run") : "pass:" + specName(p));
            // A program runs only when every parameter of `main` has a value. Parameters
            // left open are fine for rewriting and translation (they are the inputs of what
            // is translated); nothing may execute with a slot nobody filled. The question is
            // whether *this* pass executes the program, and a scheduling pass that ends the
            // pipeline without a run (`std::nop`) does not: it is not an entry, so its arguments
            // are not asked of it.
            if (executes) {
                const auto open = camel::execute::unboundEntryParameters(program->root());
                if (!open.empty()) {
                    std::string names;
                    for (size_t i = 0; i < open.size(); ++i) {
                        names += (i == 0                 ? "'"
                                  : i + 1 == open.size() ? " and '"
                                                         : ", '") +
                                 open[i] + "'";
                    }
                    auto diag = ctx->rtmDiags()->of(RuntimeDiag::EntryArgumentMissing);
                    if (const uint64_t origin = camel::execute::entryFunctionOrigin(*ctx);
                        origin != camel::source::kInvalidOriginId) {
                        diag.atOrigin(origin);
                    }
                    diag.commit(open.size() == 1 ? "parameter" : "parameters", names);
                    return {nullptr, PassApplyStatus::Failed, NullSlot, nullptr};
                }
            }
            // A program with graphs that have several writings per value: a pass that consumes it (a back
            // end, an exporter) is not given the program and nothing extracts it on the way. What a
            // writing costs is the target library's judgement, so the pipeline must say it
            // (`rewrite::extract cost=...`) before the pass that needs one writing per value: there
            // is no implicit extraction, because the kernel has no cost of its own to extract by.
            if (camel::runtime::hasWritings(*program) && !pass->acceptsWritings()) {
                setPipelineStage("pass:" + specName(p));
                // The name in the message above the note is the pass the pipeline wrote, and what
                // needs one writing per value is the step that pass runs first: said here so that a
                // program which never named that step does not read the refusal as the pass's own
                // round asking for it, or guess which of its steps does.
                ctx->rtmDiags()
                    ->of(RuntimeDiag::PassNeedsExtraction)
                    .note(
                        "What is refused is the pass the pipeline wrote, and what needs the single "
                        "writing is the step it runs first: a pass, and every step it runs as part "
                        "of "
                        "itself, reads the program with one writing per value -- for the "
                        "optimizer, that "
                        "step is the lowering of function values -- so the pass is refused before "
                        "it "
                        "starts.")
                    .commit(p);
                return {nullptr, PassApplyStatus::Failed, NullSlot, nullptr};
            }
            // The effects the program writes, and the order it writes them in, before the pass
            // runs: the effects on one resource keep that order through every pass (design
            // principles 3.3), and the end of this iteration compares. Read here rather than after
            // the pass because the program the pass is given is not read once it has returned.
            const ProgramEffects effectsBefore = collectEffects(ctx->factsStore(), *program);
            // The graphs the program holds, kept to the boundary check below, which names the
            // graphs the pass hands back and the program did not hold
            // (`introducedGraphsViolation`). The ids are read here because the program a pass is
            // given is not read once it has returned: the pass hands back a program of its own and
            // `settle` then drops what the pipeline reserved, so no pointer to it is alive at the
            // check.
            GraphIdsHeld given = graphIdsHeld(*program);
            try {
                // The other side of the pass can collect: read the carried value from its root
                // at the call, not from a pointer kept from the previous pass.
                const Function *carriedFunction = carried.function();
                const Function *producedFunction =
                    pass->applyWithFunction(program, carriedFunction, os);
                // The function value names the program the pass made; the value is rooted here,
                // before anything can collect, and its program and graph are read through the
                // root. The value is the pipeline's value from here, and the program it names is
                // held before the next safepoint.
                std::shared_ptr<camel::core::mm::RootHandle> producedRoot;
                if (producedFunction != nullptr) {
                    producedRoot = std::make_shared<camel::core::mm::RootHandle>(
                        camel::core::mm::autoSpace(),
                        const_cast<Function *>(producedFunction),
                        nullptr,
                        "camel.pass.function");
                    producedFunction = producedRoot->getAs<Function>();
                }
                // The captures of a value are its own: a pass that rewrote the same graph and
                // answered with a value carrying none of them gets the previous value's captures.
                // The previous value and the pass's answer come into the carry with the references
                // the pipeline and the pass have for them; the hold that leaves carries the one the
                // next pass goes on with.
                CarriedFunction next =
                    carryFunctionCaptures(std::move(carried), std::move(producedRoot), false);
                // The next pass reads the value's closure as its program: a function that is not
                // the root of the program it names gets a program made over its closure. The
                // value is held by its root, and read from that root again after the reserve
                // (a safepoint) and before the closure is built.
                const camel::runtime::Program *nextProgram = nullptr;
                std::optional<camel::runtime::ProgramHold> nextHold;
                {
                    const Function *nextFunction = next.function();
                    if (nextFunction != nullptr) {
                        camel::runtime::GCGraph *graph = nextFunction->graph();
                        const camel::runtime::Program *owner =
                            graph != nullptr ? camel::core::context::ContextRuntimeFacts(*ctx)
                                                   .programOfRuntimeGraphForFacts(
                                                       *graph,
                                                       nextFunction->envTable())
                                             : nullptr;
                        std::optional<camel::runtime::ProgramHold> ownerHold;
                        if (owner != nullptr) {
                            ownerHold.emplace(*ctx, owner);
                        }
                        if (owner != nullptr && graph != nullptr && graph != owner->root()) {
                            nextHold.emplace(*ctx, ctx->reserveProgram());
                            nextFunction = next.function();
                            camel::runtime::ProgramGraphHold(*nextHold->get())
                                .holdClosureOf(*nextFunction);
                            // The next pass runs on this closure: its subjects are values of this
                            // program, so the closure owns its tables and is registered for the
                            // facts lookup for the length of that step.
                            factsClosure = nextHold->get();
                            nextHold->get()->setContext(ctx->handle());
                            nextProgram = nextHold->get();
                        } else {
                            nextProgram = owner;
                        }
                    }
                }
                programHold = std::move(nextHold);
                if (nextProgram != nullptr && !programHold) {
                    programHold.emplace(*ctx, nextProgram);
                }
                program     = nextProgram;
                carried     = std::move(next);
            } catch (const camel::core::error::Diagnostic &) {
                // A runtime fault is reported as a Diagnostic, which does not pass through the
                // std::exception handler below. The pass execution scope drops the activities the
                // failed run left; let the diagnostic reach the caller unchanged.
                throw;
            } catch (const DiagnosticsLimitExceededBaseException &) {
                // Diagnostics are already recorded; the pass execution scope drops the unfinished
                // loops' activities and the caller dumps the diagnostics.
                throw;
            } catch (const camel::core::ProcessExit &exit) {
                // The program called exit(code): the run is over, with that exit code and no
                // diagnostic. The pipeline ends as after a scheduling pass that completed.
                ctx->setProcessExitCode(exit.code);
                CAMEL_LOG_INFO_S("Pass", "run | passes | OK {} -> exit({})", p, exit.code);
                return {nullptr, PassApplyStatus::Consumed, NullSlot, nullptr};
            } catch (const camel::runtime::NodeInputLimitExceeded &e) {
                // The pass built a node past the 65535 inputs a node record addresses. This is a
                // resource limit, not a fault of the compiled program and not a defect of the
                // compiler: report it at the node's own source origin. It is not a RuntimeFault, so
                // a `try` in the program would not turn it into an error value
                // (docs/reference/program.cn.md 3).
                setPipelineStage("pass:" + specName(p));
                auto diag = ctx->rtmDiags()->of(RuntimeDiag::NodeInputLimitExceeded);
                if (e.origin() != camel::source::kInvalidOriginId) {
                    diag.atOrigin(e.origin());
                }
                diag.commit(e.node(), e.inputs());
                CAMEL_LOG_INFO_S("Pass", "run | passes | FAIL {} (node input limit)", p);
                return {nullptr, PassApplyStatus::Failed, NullSlot, nullptr};
            } catch (const camel::core::mm::MemoryExhausted &e) {
                // A memory space is at its limit, or the host has no memory left. This is a
                // limit the program (or what the pass made of it) ran into: it is reported with the
                // space, the usage, the limit and the setting that raises it, at the graph that was
                // being built when one is known.
                setPipelineStage("pass:" + specName(p));
                auto diag = ctx->rtmDiags()->of(RuntimeDiag::MemoryExhausted);
                // The allocator names a source only when the caller told it one (the loop
                // driver does for its tapes); otherwise the bytecode the VM was running is the
                // innermost place the program asked for memory.
                uint64_t origin = e.origin();
                if (origin == camel::source::kInvalidOriginId && ctx->sourceContext() != nullptr) {
                    origin = ctx->sourceContext()->currentRuntimeOrigin();
                }
                if (origin != camel::source::kInvalidOriginId) {
                    diag.atOrigin(origin);
                }
                diag.commit(std::format(" in pass '{}'", p), std::string(e.what()));
                CAMEL_LOG_INFO_S("Pass", "run | passes | FAIL {} (memory exhausted)", p);
                return {nullptr, PassApplyStatus::Failed, NullSlot, nullptr};
            } catch (const std::bad_alloc &) {
                // A library container's `operator new` failed: that throws a bare `std::bad_alloc`,
                // which the runtime's own `mm::MemoryExhausted` (a class derived from it) does not
                // cover, so the clause above never sees it, and the clause below would read it as a
                // defect of the compiler. From the program's side it is the same limit as any other
                // allocation failure -- the memory ran out while a pass was running -- so it is
                // reported with the same diagnostic. Only the room is missing: no space of the
                // runtime can be named and there is no usage or limit of its own to print, because
                // the limit is the host's.
                setPipelineStage("pass:" + specName(p));
                auto diag = ctx->rtmDiags()->of(RuntimeDiag::MemoryExhausted);
                if (ctx->sourceContext() != nullptr) {
                    const uint64_t origin = ctx->sourceContext()->currentRuntimeOrigin();
                    if (origin != camel::source::kInvalidOriginId) {
                        diag.atOrigin(origin);
                    }
                }
                diag.commit(
                    std::format(" in pass '{}'", p),
                    "the host has no memory left: an allocation outside the runtime's own spaces "
                    "failed");
                CAMEL_LOG_INFO_S("Pass", "run | passes | FAIL {} (memory exhausted)", p);
                return {nullptr, PassApplyStatus::Failed, NullSlot, nullptr};
            } catch (const std::exception &e) {
                // A commit that refused one of the checks a commit answers is not a defect of the
                // compiler: it is the reading's own diagnostic, the same one either commit path
                // asks (camel/runtime/resources.h, `commitViolation`), carrying the graph, the
                // nodes and the source position it named.
                if (const auto *refused =
                        dynamic_cast<const camel::runtime::GraphCommitRefused *>(&e)) {
                    setPipelineStage("pass:" + specName(p));
                    camel::runtime::reportCommitViolation(ctx, p, refused->violation());
                    CAMEL_LOG_INFO_S("Pass", "run | passes | FAIL {} (commit refused)", p);
                    return {nullptr, PassApplyStatus::Failed, NullSlot, nullptr};
                }
                // The same receiver a construction site uses: one answer to "what is a pass's
                // failure called", whether the pass broke while being built or while running.
                reportPassFailure(ctx, p, e);
                CAMEL_LOG_INFO_S("Pass", "run | passes | FAIL {} (internal error)", p);
                return {nullptr, PassApplyStatus::Failed, NullSlot, nullptr};
            }
            // A pass is `(f: F) => F!` (design principles 10.1): a pass that cannot produce the
            // program ends with an error value instead of a diagnostic. The pipeline stops at that
            // pass -- nothing after it runs, the fallback list included -- and the value is handed
            // to the driver that ran the list, which reports it the way an error value nobody
            // handled is (3.9): on standard error, with the exit code the run ends with
            // (reportPassErrorValue). The value is read here, inside the same safepoint window as
            // `apply`, and the driver reports it before the next one, so nothing collects it in
            // between.
            if (pass->hasErrorValue()) {
                const slot_t error = pass->errorValue();
                CAMEL_LOG_INFO_S("Pass", "run | passes | FAIL {} (error value)", p);
                return {nullptr, PassApplyStatus::Errored, error, pass->errorCause()};
            }
            camel::core::mm::autoSpace().safepoint(std::format("after pass {}", p));
            // What the pass had to say about the program, before the next pass runs it.
            deliverPassWarnings(*ctx, p);
            // The programs the pass made and nothing holds are no longer needed.
            ctx->settleRuntimeGraphs(program);
            if (ctx->rtmDiags()->hasErrors()) {
                CAMEL_LOG_INFO_S("Pass", "run | passes | FAIL {} (see diagnostics)", p);
                return {nullptr, PassApplyStatus::Failed, NullSlot, nullptr};
            }
            if (!program) {
                CAMEL_LOG_INFO_S("Pass", "run | passes | OK {} -> consumed", p);
                return {nullptr, PassApplyStatus::Consumed, NullSlot, nullptr};
            }
            // The pass's own parameters are given with it: the graphs of its rule sets and
            // function-valued parameters are not edits it makes. A rule-held function value a
            // pass hands back into the program it rewrites names one of these; the pass built
            // them while it ran, so they are read after the run and the target's ids before it.
            for (const uint32_t id : pass->parameterGraphIds()) {
                given.insert(id);
            }
            // Generic admission checks ports, root entry/exit and effect credentials, as does
            // applyRegisteredPass. Resource support and matched ordering are compared only by
            // an explicitly selected checker; this function-to-function result implies neither.
            if (passBoundaryViolation(
                    ctx,
                    p,
                    *program,
                    effectsBefore,
                    false,
                    &given)) {
                return {nullptr, PassApplyStatus::Failed, NullSlot, nullptr};
            }
            // A graph this pass changed or added carries the pass that made this version in its
            // cold record; the snapshot reader, the debugger and an offline reader of the record
            // then name the pass that produced each version in the chain.
            {
                std::unordered_map<uint32_t, uint64_t> currentRevisions = graphRevisionsOf(program);
                for (camel::runtime::GCGraph *graph : program->graphs()) {
                    if (graph == nullptr) {
                        continue;
                    }
                    const uint32_t id = camel::runtime::toValue(graph->id());
                    const auto known  = lastRevisions.find(id);
                    if (known == lastRevisions.end() || known->second != graph->revision()) {
                        graph->setProvenancePass(p);
                    }
                }
                lastRevisions = std::move(currentRevisions);
            }
            if (PassSnapshotHandler snapshotHandler =
                    passSnapshotHandlerSlot().load(std::memory_order_acquire)) {
                snapshotHandler(
                    p.c_str(),
                    ++passOutputIndex,
                    program->root(),
                    passSnapshotUserDataSlot().load(std::memory_order_acquire));
            }
            CAMEL_LOG_INFO_S(
                "Pass",
                "run | passes | OK {} -> next graph '{}'",
                p,
                program->root()->name());
        } else {
            setPipelineStage("pass:" + specName(p));
            auto unknown = DiagnosticBuilder::of(RuntimeDiag::UnrecognizedGraphPass).commit(p);
            setPipelineStage("");
            throw unknown;
        }
    }

    EXEC_WHEN_DEBUG({ camel::DebugBreakpoint::Hit("GIR-Z", program ? program->root() : nullptr); });
    return {program, PassApplyStatus::Transformed, NullSlot, nullptr};
}