// Copyright (c) the OpenCML Organization
// SPDX-License-Identifier: MIT

#include "block_body.h"

#include "camel/core/context/context.h"
#include "camel/core/context/context_runtime_facts.h"
#include "camel/core/error/diagnostics.h"
#include "camel/core/module/compiler_service.h"
#include "camel/core/module/source_loader.h"
#include "camel/core/module/userdef.h"
#include "camel/core/operator_table.h"
#include "camel/execute/executor.h"
#include "camel/execute/pass/registration.h"
#include "camel/facts/arrangeable.h"
#include "camel/parse/parse.h"
#include "camel/runtime/block_form.h"
#include "camel/runtime/block_programs.h"
#include "camel/runtime/core_facts.h"
#include "camel/runtime/draft_session.h"
#include "camel/runtime/effects.h"
#include "camel/runtime/graph.h"
#include "camel/runtime/graph_hash.h"
#include "graph_caller.h"

#include <algorithm>
#include <cctype>
#include <format>
#include <fstream>
#include <iterator>
#include <memory>
#include <optional>
#include <sstream>
#include <string>
#include <string_view>
#include <unordered_map>
#include <vector>

#include "camel/core/operator_names.h"
#include "camel/runtime/program.h"

namespace {

using camel::core::error::Diagnostics;

/// A body: one ordinary parameter in, one result out. A block's body is written this way -- the
/// values it captures are the parameters its canonical form names.
constexpr const char *kBodyText = R"cml(// The body a block hands over.
export func body(x: int) => int {
    let stepped = x + 1
    return stepped
}
)cml";

/// A second body, so the reading can say what one kernel does with two blocks: the value differs
/// because the program differs, not because the code does.
/// A body with an effect outside the program's variables: what it routes through the record's
/// effect row, and what a block over it must not be called pure for.
constexpr const char *kLoudText = R"cml(export func loud(x: int) => int {
    println(x)
    return x * 2
}
)cml";

/// `spin` with the call taken out: the same body otherwise. The family reading must follow this, or
/// the termination term is not being read from the body's graph at all.
constexpr const char *kStopsText = R"cml(export func stops(x: int) => int {
    return x
}
)cml";
/// The same body as `body`, spelled differently: another function name, another parameter name. Its
/// canonical form is the same, so the two are one block -- a name nobody sees cannot name a block.
constexpr const char *kRenamedText = R"cml(export func renamed(value: int) => int {
    return value + 1
}
)cml";

/// Two bodies that differ only in which parameter is subtracted from which: same node kinds, same
/// types, different structure, so two names.
constexpr const char *kDiffText = R"cml(export func diff(a: int, b: int) => int {
    return a - b
}
)cml";

constexpr const char *kMirrorText = R"cml(export func mirror(right: int, left: int) => int {
    return left - right
}
)cml";
/// A body that does not end: it calls itself with the same argument, so running it never returns
/// (the effect walk reads a call that may recurse as `mayNotTerminate`).
constexpr const char *kSpinText = R"cml(export func spin(x: int) => int {
    return spin(x)
}
)cml";

/// Two bodies whose only difference is *inside a region*: one branch, the same arms, the same
/// condition, the same function name, and one string constant in the else arm. What neither the
/// arm's value nor the branch's value is read for -- `return x` -- so the arm's write reaches
/// nothing outside its region: the only node that carries it is the arm's own exit.
constexpr const char *kBranchHotText = R"cml(export func regionbody(x: int) => int {
    if x > 0 then {
        println("hot")
        x + 1
    } else {
        println("cold")
        x + 1
    }
    return x
}
)cml";

constexpr const char *kBranchChillText = R"cml(export func regionbody(x: int) => int {
    if x > 0 then {
        println("hot")
        x + 1
    } else {
        println("chill")
        x + 1
    }
    return x
}
)cml";

/// Two bodies that call the same function and differ only in which parameter they read after the
/// call. The call's form is hashed inside the walk, so what the walk holds for the caller's
/// signature has to come back when the walk returns: a node of the caller read after the call is
/// read against the caller's signature, and two bodies that differ there are two bodies. The
/// callee takes nothing, so what the walk has to put back is the caller's map and not a coincidence
/// of where two graphs' NodeIds happen to fall.
constexpr const char *kAfterCallLeftText = R"cml(export func helper() => int {
    return 1
}

export func after_call_left(a: int, b: int) => int {
    let c = helper()
    return c + a
}
)cml";

constexpr const char *kAfterCallRightText = R"cml(export func helper() => int {
    return 1
}

export func after_call_right(a: int, b: int) => int {
    let c = helper()
    return c + b
}
)cml";

/// Two bodies whose only difference is inside a region, and behind the node the outer edges stop
/// at: the loop's condition reads one of the two state values in the first body and the other in
/// the second. The state values are ports of the condition region, so what the walk has to know is
/// which position of that region a port is -- a region port hashed as an anonymous node reads the
/// same wherever it sits, and the two bodies would then be one block.
constexpr const char *kLoopStateLeftText = R"cml(export func loop_state_left(n: int) => int {
    let r = loop a = 0, b = n while a < n do (a + 1, b)
    return r.0
}
)cml";

constexpr const char *kLoopStateRightText = R"cml(export func loop_state_right(n: int) => int {
    let r = loop a = 0, b = n while b < n do (a + 1, b)
    return r.0
}
)cml";

/// Two bodies whose graphs hold function values, which is the one kind of constant the canonical
/// walk meets and cannot read as text: a stream over an array puts a function into the body's
/// static area, so the walk has to name the constant by what it holds and by where it stands in the
/// walk.
/// The first holds one such constant, the second two, at two places of one body -- enough to tell
/// "a second constant is a second place" from "a constant is whatever the allocator put it in":
/// a block's identity is its content and its place in the canonical form, and the slot an
/// allocator chose is neither. The `_again` body in the list is this one under another function
/// name: spelling is not an input of the name.
constexpr const char *kFnOneText = R"cml(
export func fnone(n: int) => int {
    let s = stream([1, 2, 3])
    let acc = loop a = 0 for v in s do a + v
    return acc + n
}
)cml";
/// The same body as `kFnOneText` with a different captured value: same callee, same place,
/// different content. Two closures over one graph are two blocks when what they captured differs:
/// the captures are part of a function value's content, and this is the body that says so.
constexpr const char *kFnCapturedText = R"cml(
export func fncap(n: int) => int {
    let s = stream([7, 8, 9])
    let acc = loop a = 0 for v in s do a + v
    return acc + n
}
)cml";
constexpr const char *kFnTwoText      = R"cml(
export func fntwo(n: int) => int {
    let s = stream([1, 2, 3])
    let acc = loop a = 0 for v in s do a + v
    let t = stream([4, 5])
    let rest = loop b = 0 for w in t do b + w
    return acc + rest + n
}
)cml";

/// A body that may fault: dividing by a parameter can divide by zero (design principles 3.6).
constexpr const char *kRiskyText  = R"cml(export func risky(x: int) => int {
    return 10 / x
}
)cml";
constexpr const char *kScaledText = R"cml(// A second body, for the second block.
export func scaled(x: int) => int {
    let tripled = x * 3
    return tripled
}
)cml";

/// The graphs of a program, by name, so two builds can be compared line by line.
std::vector<std::string> graphNames(const camel::runtime::Program &program) {
    std::vector<std::string> names;
    for (const camel::runtime::GCGraph *graph : program.graphs()) {
        names.push_back(graph->name());
    }
    std::sort(names.begin(), names.end());
    return names;
}

uint64_t nodeCount(const camel::runtime::Program &program) {
    uint64_t count = 0;
    for (const camel::runtime::GCGraph *graph : program.graphs()) {
        count += graph->storedNodeCount();
    }
    return count;
}

void reportFailure(const std::string &what, const Diagnostics &diagnostics, std::ostream &os) {
    std::ostringstream text;
    diagnostics.dump(text);
    std::string first = text.str();
    if (const size_t newline = first.find('\n'); newline != std::string::npos) {
        first.erase(newline);
    }
    os << std::format("BLOCK_BODY failed {}: {}\n", what, first);
}

/// A call's slots, for a caller that holds them and no frame: the argument view a kernel reads.
class SlotsView final : public ArgsView {
  public:
    SlotsView(std::vector<slot_t> slots, std::vector<camel::core::type::Type *> types)
        : slots_(std::move(slots)), types_(std::move(types)) {}
    size_t size() const override { return slots_.size(); }
    slot_t slot(size_t index) const override { return slots_[index]; }
    void setSlot(size_t index, slot_t value) override { slots_[index] = value; }
    camel::core::type::TypeCode code(size_t index) const override { return types_[index]->code(); }
    camel::core::type::Type *type(size_t index) const override { return types_[index]; }

  private:
    std::vector<slot_t> slots_;
    std::vector<camel::core::type::Type *> types_;
};

/// What a block's operator answers: the program of its body, run with the call's arguments.
///
/// One kernel for every block, because what differs between two blocks is the program and not the
/// code: the node's own operator identity names the program (`ArgsView::oper`, the id the node's
/// URI resolves to), the context's store answers it, and the reference executor's caller runs it.
/// The URI reached this kernel through the executor manager, so a block's implementation is
/// resolved per context and nothing about the body is in the operator's record; and the identity
/// reached it the same way, on the call, so nothing about the body is in the node's attributes
/// either.
slot_t
runBlockOfItsProgram(ArgsView & /*with*/, ArgsView &norm, camel::core::context::Context &ctx) {
    if (norm.oper() == camel::core::kNoOper) {
        // The call carried no operator identity: a back end that did not hand one over.
        return camel::core::rtdata::toSlot<int32_t>(-1);
    }
    const camel::runtime::BlockProgram *block = ctx.blockPrograms().byOper(norm.oper());
    if (block == nullptr || block->program == nullptr || block->root == nullptr) {
        return camel::core::rtdata::toSlot<int32_t>(-2);
    }
    const camel::execute::detail::GraphCaller call = camel::execute::detail::graphCaller();
    if (call == nullptr) {
        return camel::core::rtdata::toSlot<int32_t>(-3);
    }
    // Every ordinary parameter is an argument, in the order the node takes them: a call's view
    // holds the node's inputs and nothing else -- slot 0 is the first parameter, as every kernel
    // reads it
    // (`:op/add_i` reads slots 0 and 1), so there is no result slot to step over.
    std::vector<slot_t> arguments;
    arguments.reserve(norm.size());
    for (size_t index = 0; index < norm.size(); ++index) {
        arguments.push_back(norm.slot(index));
    }
    return call(ctx.handle(), block->program, block->root, arguments, {}, {});
}

/// The executor of the `block` protocol: the kernel under every URI the context's store knows.
/// `Executor::find` is not virtual, so the map is filled when the executor is made -- after the
/// blocks were compiled, before anything runs one.
class BlockExecutor final : public Executor {
  public:
    explicit BlockExecutor(const camel::core::context::context_ptr_t &ctx)
        : Executor(ctx, opsOf(*ctx)) {}

  private:
    static std::unordered_map<std::string, operator_t> opsOf(camel::core::context::Context &ctx) {
        std::unordered_map<std::string, operator_t> ops;
        for (const camel::runtime::BlockProgram &block : ctx.blockPrograms().entries()) {
            // The manager asks the executor for the URI without the protocol, which is the
            // spelling every module's map uses (`ExecutorManager::find`).
            ops.emplace(block.uri.substr(block.uri.find(':') + 1), &runBlockOfItsProgram);
        }
        return ops;
    }
};

/// A body can also be written where a program is written: the file the entry program came from. The
/// convention is the name -- an `export func` whose name begins with `block_` is a body a block
/// hands over -- and nothing else: this pass carries no string for it and parses the same file
/// again as the body's own module. **This prefix is this test-only pass's own convention for its
/// cases, not a rule of the language**: a program that names an ordinary function `block_…` is a
/// program like any other, and nothing outside `test::block_body` reads the prefix. Do not move it
/// into the compiler, the parser or a plan: a body becomes a body here only because a case asked
/// this pass to read one. A source file that names no such function contributes no body, which is
/// why the reading this pass started with (`test/cases/linear/loops/captures.cml`) still measures
/// the bodies it always measured.
constexpr std::string_view kSourceBodyPrefix = "block_";

/// The text of `path`, or the empty string when it cannot be read: a source file this pass cannot
/// read is a reading without source bodies, not a failure of the run.
std::string readFileText(const std::string &path) {
    std::ifstream in(path, std::ios::binary);
    if (!in) {
        return std::string();
    }
    return std::string(std::istreambuf_iterator<char>(in), std::istreambuf_iterator<char>());
}

/// The names of the bodies `text` offers, in the order the file writes them, each once. A name is
/// an identifier and nothing else: `export func block_x::<T>` is not the body this pass reads, so a
/// name that carries a template parameter is skipped rather than truncated into one.
std::vector<std::string> sourceBodyNames(std::string_view text) {
    static constexpr std::string_view kHead = "export func ";
    std::vector<std::string> names;
    for (size_t at = text.find(kHead); at != std::string_view::npos;
         at        = text.find(kHead, at + kHead.size())) {
        const size_t begin = at + kHead.size();
        const size_t open  = text.find('(', begin);
        if (open == std::string_view::npos) {
            break;
        }
        std::string_view name = text.substr(begin, open - begin);
        while (!name.empty() && (name.back() == ' ' || name.back() == '\t')) {
            name.remove_suffix(1);
        }
        if (name.size() <= kSourceBodyPrefix.size() || !name.starts_with(kSourceBodyPrefix)) {
            continue;
        }
        const bool identifier = std::all_of(name.begin(), name.end(), [](char c) {
            return std::isalnum(static_cast<unsigned char>(c)) != 0 || c == '_';
        });
        if (!identifier) {
            continue;
        }
        const std::string spelled(name);
        if (std::find(names.begin(), names.end(), spelled) == names.end()) {
            names.push_back(spelled);
        }
    }
    return names;
}

} // namespace

/// The module name a block's body is compiled under: the block's own, the same for every block.
/// What a body is belongs to the body, and the name of the module that happened to hand it over is
/// not part of it. That name reaches the hash the block is named by through the graph's name
/// (`<module>::<function>`), so a caller's name here would make the block's identity depend on who
/// named it -- which is what a name must not do.
constexpr const char *kBlockModule = "block";

/// Compiles `text` as the block's own module and answers the program of its `function`, pinned to
/// the context; nullptr when it does not parse or does not compile.
camel::runtime::Program *BlockBodyTestPass::compileBody(
    const char *text, const char *function, const std::string &what, std::ostream &os) {
    const std::string name(kBlockModule);
    auto diagnostics =
        std::make_shared<Diagnostics>(name, std::string("<in-memory>"), context_->sourceContext());
    diagnostics->setConfig(context_->diagConfig());
    auto parser = std::make_shared<camel::parse::CamelParser>(diagnostics);
    parser->setSourceContext(context_->sourceContext());
    // Parsed before the module exists: a module whose reader already holds an AST needs no file,
    // which is what `readSource` keys on (a module with no path never opens one).
    std::istringstream source(text);
    if (!parser->parse(source)) {
        reportFailure("the " + what + " does not parse", *diagnostics, os);
        return nullptr;
    }

    auto module = std::make_shared<camel::core::module::UserDefinedModule>(
        name,
        std::string(),
        context_,
        parser);
    std::string problem;
    std::shared_ptr<void> root;
    std::shared_ptr<void> programAssembly;
    const auto status =
        module->compileAsProgram(function, problem, root, programAssembly, nullptr);
    if (status != camel::core::module::UserDefinedModule::ProgramStatus::Built || !root) {
        os << std::format(
            "BLOCK_BODY failed to build the {}: status={} problem={}\n",
            what,
            static_cast<int>(status),
            problem);
        if (module->diagnostics()->hasErrors()) {
            reportFailure("the " + what + " does not compile", *module->diagnostics(), os);
        }
        return nullptr;
    }

    const camel::core::module::CompilerService *service =
        camel::core::module::compilerService();
    camel::core::module::SourceModuleLoader *loader = service == nullptr ? nullptr : service->loader;
    if (loader == nullptr) {
        os << "BLOCK_BODY failed to encode the " << what << ": "
           << camel::core::module::noCompilerSentence() << "\n";
        return nullptr;
    }
    // The body as a program of its own, encoded by the same compiler and pinned to the context:
    // the module that built it ends with this call, and the graphs would go with it.
    camel::runtime::Program *body = context_->reserveProgram();
    loader->encodeProgram(root, *module, *body, true, programAssembly);
    camel::core::context::ContextRuntimeFacts(*context_).pinRuntimeProgram(body);
    return body;
}

const Function *BlockBodyTestPass::apply(const camel::runtime::Program *program, std::ostream &os) {
    // The entry program as this pass found it: the same numbers must hold when the bodies have been
    // compiled, because their graphs are theirs and not this program's.
    const std::vector<std::string> entryBefore = graphNames(*program);
    const uint64_t entryNodesBefore            = nodeCount(*program);

    struct Compiled {
        std::string what;
        // The function's name and the text that holds it: a body this pass carries as a string, or
        // the file the entry program came from (`sourceBodyNames` above), which is read once and
        // shared by the bodies it offers.
        std::string function;
        std::string text;
        // program-holder-exempt: kept-by-another-root -- compileBody pins each body's program to
        // the context (ContextRuntimeFacts::pinRuntimeProgram).
        camel::runtime::Program *program = nullptr;
        camel::runtime::GCGraph *graph   = nullptr;
        std::string uri;
        camel::runtime::EffectSummary effects{};
        bool insert = false;
    };
    std::vector<Compiled> blocks{
        {.what = "body", .function = "body", .text = kBodyText, .insert = true},
        {.what = "second", .function = "scaled", .text = kScaledText},
        {.what = "effectful", .function = "loud", .text = kLoudText},
        {.what = "fallible", .function = "risky", .text = kRiskyText},
        // The same body again: one body, one name, one program in the store.
        {.what = "twin", .function = "body", .text = kBodyText},
        {.what = "spin", .function = "spin", .text = kSpinText},
        {.what = "stops", .function = "stops", .text = kStopsText},
        {.what = "renamed", .function = "renamed", .text = kRenamedText},
        {.what = "diff", .function = "diff", .text = kDiffText},
        {.what = "mirror", .function = "mirror", .text = kMirrorText},
        // Two bodies that differ only inside a region, and one of them again: the difference is
        // one constant in one arm, and being parsed twice must not change a name.
        {.what = "hot", .function = "regionbody", .text = kBranchHotText},
        {.what = "chill", .function = "regionbody", .text = kBranchChillText},
        {.what = "hot_again", .function = "regionbody", .text = kBranchHotText},
        // Two bodies that differ only in which parameter is read after the same call: the body's
        // signature is still what the walk holds when it comes back from the callee.
        {.what = "after_call_left", .function = "after_call_left", .text = kAfterCallLeftText},
        {.what = "after_call_right", .function = "after_call_right", .text = kAfterCallRightText},
        // Two bodies that differ only in which state value a loop's condition reads: a region's
        // ports are named by their positions in that region, not by what the nodes happen to hold.
        {.what = "loop_state_left", .function = "loop_state_left", .text = kLoopStateLeftText},
        {.what = "loop_state_right", .function = "loop_state_right", .text = kLoopStateRightText},
        // Three bodies whose graphs hold function values: constants a canonical walk meets and
        // cannot read as text. `fnone` holds one, `fntwo` two at two places of the same body, and
        // `fnone_again` is `fnone` handed over under another function name. The names say what the
        // identity is made of -- the callee's form and the constant's place in the walk, and no
        // spelling: `fntwo` is not `fnone` (a second constant is a second place in the walk), and
        // `fnone_again` is `fnone` (the name of the function that carries the body is not an
        // input).
        {.what = "fnone", .function = "fnone", .text = kFnOneText},
        {.what = "fntwo", .function = "fntwo", .text = kFnTwoText},
        {.what = "fnone_again", .function = "fnone", .text = kFnOneText},
        {.what = "fncap", .function = "fncap", .text = kFnCapturedText},
        // The negative control for `fncap`: the same body with the same captured value, handed over
        // under another function name. `fncap` is not `fnone` because the capture differs; `fncap`
        // is `fncap_again` because nothing but spelling does -- without this pair, "different"
        // would also be explained by two bodies standing in different places.
        {.what = "fncap_again", .function = "fncap", .text = kFnCapturedText},
    };
    // The bodies the entry program's own file offers, compiled from that file: a body's text can be
    // written where a program is written, and a body read that way is the same body -- the name is
    // read off the form, and where the text came from is not part of the form.
    //
    // **Appended after the bodies above, never inserted among them**: the readings below and the
    // case that pins them name a body by its position in this vector -- `blocks[0]` is the one
    // whose node is put into `<main>`'s exit, `blocks[0]`/`blocks[1]` are the two the kernel is
    // called with, and `blocks.front()` is the block whose stated cost is read -- so a source body
    // that took a place in front of them would move another body's number and redden a reading this
    // change did not touch. `test/cases/compile/block_identity/from_source.cml` is the case that
    // reads these.
    const std::string sourcePath =
        context_->mainModule() != nullptr ? context_->mainModule()->path() : std::string();
    if (!sourcePath.empty()) {
        const std::string sourceText = readFileText(sourcePath);
        for (const std::string &name : sourceBodyNames(sourceText)) {
            blocks.push_back({.what = "from_source." + name, .function = name, .text = sourceText});
        }
    }
    for (Compiled &compiled : blocks) {
        compiled.program =
            compileBody(compiled.text.c_str(), compiled.function.c_str(), compiled.what, os);
        if (compiled.program == nullptr) {
            return passResultFunction(program);
        }
        os << std::format(
            "BLOCK_BODY built {} graphs={} nodes={}\n",
            compiled.what,
            graphNames(*compiled.program).size(),
            nodeCount(*compiled.program));
        for (const camel::runtime::GCGraph *graph : compiled.program->graphs()) {
            os << std::format(
                "BLOCK_BODY graph {} {} nodes={}\n",
                compiled.what,
                graph->name(),
                graph->storedNodeCount());
            if (graph->name() == std::string(kBlockModule) + "::" + compiled.function) {
                compiled.graph = const_cast<camel::runtime::GCGraph *>(graph);
            }
        }
        if (compiled.graph == nullptr) {
            os << std::format(
                "BLOCK_BODY failed to name the {}: no graph for its function\n",
                compiled.what);
            return passResultFunction(program);
        }
    }

    uint64_t cacheChecks     = 0;
    uint64_t cacheMismatches = 0;
    for (Compiled &compiled : blocks) {
        // The block's operator is named by its body's canonical form: the structure alone, no
        // names, no creation order, ports read in order from the exit (camel/runtime/block_form.h).
        // Two bodies that compute the same thing under different spellings are one block, and two
        // that differ structurally never share a name.
        const uint64_t cached = camel::runtime::blockFormHash(*compiled.program, compiled.graph);
        compiled.uri          = std::format("block:{:016x}", cached);
        // And the same name again, computed without the form cache: a cached form is only sound if
        // it is the form that graph has on its own, so the two answers are compared here rather
        // than argued about. A disagreement would be a cache that carried one caller's cycle into
        // another caller's name.
        const uint64_t uncached =
            camel::runtime::blockFormHashUncached(*compiled.program, compiled.graph);
        ++cacheChecks;
        if (cached != uncached) {
            ++cacheMismatches;
            os << std::format(
                "BLOCK_HASH mismatch {} cached={:016x} uncached={:016x}\n",
                compiled.what,
                cached,
                uncached);
        }
        // And its record is what that body does, read from the body's own graphs: an effect outside
        // the program's variables, a write to one, a fault, a run that may not end.
        camel::facts::Store &facts = context_->factsStore();
        compiled.effects = camel::runtime::fact::graphEffects(facts, compiled.graph);
        camel::core::OperatorTraits traits;
        traits.pure      = compiled.effects.pure();
        traits.stateOnly = !compiled.effects.external && compiled.effects.writesVariables;
        traits.mayFault  = compiled.effects.mayFault;
        // Termination is a fact of its own and keeps a field of its own: a call that may not end is
        // one a pass may neither move, copy nor evaluate early, and the fact layer reads that from
        // `mayNotTerminate` rather than from `foldable`, which says only what its name says.
        traits.mayNotTerminate = compiled.effects.mayNotTerminate;
        camel::core::OperatorTable::instance().set(compiled.uri, traits);
        os << std::format(
            "BLOCK_TRAITS {} uri={} pure={} mayFault={} mayNotTerminate={} foldable={} "
            "portable={:016x}\n",
            compiled.what,
            compiled.uri,
            traits.pure,
            traits.mayFault,
            compiled.effects.mayNotTerminate,
            traits.foldable,
            // The other hash, printed beside this one: it is the cache key -- names and node refs
            // in creation order -- and not the name of a block. Where spelling differs the two
            // disagree, which is what the case reads them for.
            camel::runtime::portableGraphHash(*compiled.program, compiled.graph));
    }

    // The trait bits are packed in one place (`camel::core::operatorTraitBits`), and both hashes
    // that name an operator by its traits -- the block's form above and the portable hash below --
    // read that one packing. Printed with every trait set at once and with no traits at all, so the
    // layout is a reading and not a claim: the seven bits a hash can set are all set, and an
    // operator the table does not know is the marker no packing of the fields can produce.
    camel::core::OperatorTraits everyTrait;
    everyTrait.pure = everyTrait.elementwise = everyTrait.stateOnly = everyTrait.mayFault =
        everyTrait.callsGraphs = everyTrait.readsGraphs = everyTrait.mayNotTerminate = true;
    os << std::format(
        "BLOCK_BITS stated={:02x} unknown={:02x}\n",
        camel::core::operatorTraitBits(everyTrait),
        camel::core::operatorTraitBits(std::nullopt));

    // The blocks in the context's store, where an operator's node reads them from, and the one
    // executor of their protocol: a URI reaches the kernel through the manager, and the operator
    // the node names -- the store's key -- says which program.
    for (Compiled &compiled : blocks) {
        const camel::runtime::BlockProgram *registered =
            context_->blockPrograms().add(compiled.uri, compiled.program, compiled.program->root());
        os << std::format(
            "BLOCK_BODY registered {} uri={} oper={}\n",
            compiled.what,
            compiled.uri,
            registered != nullptr ? registered->oper : camel::core::kNoOper);
    }
    // The cost fact, read where the difference is visible: an operator that states a cost, one that
    // states nothing, and a block whose stated cost is exactly the number the silence would have
    // produced. The number alone does not tell them apart; the stated bit does, and it is the
    // record that answers it now (`Record::relativeCost`, `std::optional`).
    {
        camel::ops::Registry &registry = camel::ops::Registry::instance();
        for (const Compiled &block : blocks) {
            if (block.what == "body") {
                camel::ops::CppRegistration registration(block.uri);
                registration.relativeCost(1.0);
                registry.registerOperator(registration);
            }
        }
        const auto printCost = [&os](const char *what, std::string_view uri) {
            const std::optional<camel::core::OperId> oper =
                camel::core::OperatorTable::instance().lookup(uri);
            const camel::ops::Record *record =
                oper ? camel::core::OperatorTable::instance().recordOf(*oper) : nullptr;
            const std::optional<double> stated =
                record ? record->relativeCostStated() : std::nullopt;
            os << std::format(
                "BLOCK_COST {} stated={} value={:.6f}\n",
                what,
                stated ? 1 : 0,
                stated.value_or(1.0));
        };
        printCost("declared_eight", camel::core::uri::DivideInt32);
        printCost("declared_one", blocks.front().uri);
        printCost("silent", camel::core::uri::AddInt32);
    }
    os << std::format("BLOCK_BODY store blocks={}\n", context_->blockPrograms().size());
    // How much of the naming work was done and how much came from the cache: a body with function
    // constants reaches the same callee again and again, and this is the reading that says the walk
    // is linear in the graphs a body names rather than quadratic in its constants.
    {
        const camel::runtime::BlockFormHashWork work = camel::runtime::blockFormHashWork();
        os << std::format(
            "BLOCK_HASH computed={} cached={} verified={} mismatched={}\n",
            work.computed,
            work.cached,
            cacheChecks,
            cacheMismatches);
    }
    // The family layer's own answer for two blocks that differ only in whether running them ends:
    // `core.arrangeable` read through the fact layer (`operatorArrangeable`, rendered by its own
    // `toString`), not the record this pass wrote. A block whose body ends is freely arrangeable;
    // one whose body calls itself is not, and the term that fails is the termination one -- which
    // holds only if the fact layer reads `mayNotTerminate` and not a constant.
    for (const Compiled &block : blocks) {
        if (block.what != "body" && block.what != "spin" && block.what != "stops") {
            continue;
        }
        const std::optional<camel::core::OperId> found =
            camel::core::OperatorTable::instance().lookup(block.uri);
        if (!found) {
            continue;
        }
        const camel::facts::Arrangeable terms = camel::facts::operatorArrangeable(*found);
        os << std::format(
            "BLOCK_ARRANGE {} family={} all={} terminates={} foldable_field={}\n",
            block.what,
            camel::facts::toString(terms),
            terms.all() ? 1 : 0,
            terms.terminates ? 1 : 0,
            camel::core::OperatorTable::instance().find(*found)->foldable ? 1 : 0);
    }
    // The blocks' executor is this module's table's (`CAMEL_EXECUTOR_FACTORY` at the end of this
    // file), installed when the module loads: the manager finds the protocol through it.

    // One call per block, through the operator the manager finds, with the node's own operator
    // identity on the call: the value is the body's, computed by the program the block names.
    const auto callBlock = [this, &os](
                               const std::string &what,
                               const std::string &uri,
                               int32_t argument) -> std::optional<int32_t> {
        const std::optional<operator_t> op = context_->execMgr().find(uri);
        if (!op) {
            os << std::format("BLOCK_CALL {} not found\n", uri);
            return std::nullopt;
        }
        const camel::runtime::BlockProgram *block = context_->blockPrograms().byUri(uri);
        if (block == nullptr) {
            os << std::format("BLOCK_CALL {} not in the store\n", uri);
            return std::nullopt;
        }
        std::vector<slot_t> slots{camel::core::rtdata::toSlot<int32_t>(argument)};
        std::vector<camel::core::type::Type *> types{camel::core::type::Type::Int32()};
        SlotsView norm(std::move(slots), std::move(types));
        SlotsView with({}, {});
        setCallOperator(with, norm, block->oper);
        const slot_t value     = (*op)(with, norm, *context_);
        const int32_t answered = camel::core::rtdata::fromSlot<int32_t>(value);
        os << std::format("BLOCK_CALL {} {} argument={} value={}\n", what, uri, argument, answered);
        return answered;
    };

    callBlock(blocks[0].what, blocks[0].uri, 41);
    callBlock(blocks[1].what, blocks[1].uri, 5);
    // The same block again, after its first run is over: the program the context pinned is still
    // the one its operator runs, on this context, with nothing of the module left.
    callBlock(blocks[0].what, blocks[0].uri, 1);

    // One OPER node in the entry program: the block stands where the function's exit took its
    // value, and takes that value as its own argument. One node and one operator -- the same thing
    // counted twice -- and nothing else in the program moves: the argument is a value the graph
    // already had, so no value node joins it either.
    camel::runtime::GCGraph *mainGraph = nullptr;
    for (camel::runtime::GCGraph *graph : program->graphs()) {
        if (graph->name() == "main") {
            mainGraph = graph;
        }
    }
    if (mainGraph == nullptr) {
        os << "BLOCK_BODY failed to insert the block: no <main> graph\n";
        return passResultFunction(program);
    }
    {
        camel::runtime::RuntimeGraphDraftSession session(context_, program);
        camel::runtime::GraphTransaction &transaction                 = session.edit(mainGraph);
        camel::runtime::GraphDraft &draft                             = transaction.edit();
        const camel::runtime::gc_node_ref_t exit                      = draft.exitNode();
        const std::span<const camel::runtime::gc_node_ref_t> returned = draft.normInputsOf(exit);
        if (returned.empty()) {
            os << "BLOCK_BODY failed to insert the block: the exit reads no value\n";
            return passResultFunction(program);
        }
        // What the block is handed: the exit's own inputs, as many as the body has parameters. An
        // exit may read more than the value -- the statements before it in a `sync` body put their
        // ordering on it -- and the rest stay the exit's: the body is a function of its parameters
        // and of nothing else. `callGraph` refuses a count that disagrees with the body graph's
        // ports, so an insertion that cannot supply them is refused here, by name, rather than at
        // run time.
        const size_t ports = blocks[0].program->root()->normPorts().size();
        if (returned.size() < ports) {
            os << std::format(
                "BLOCK_BODY failed to insert the block: the body takes {} parameter(s), the exit "
                "reads {}\n",
                ports,
                returned.size());
            return passResultFunction(program);
        }
        const std::vector<camel::runtime::gc_node_ref_t> arguments(
            returned.begin(),
            returned.begin() + ports);
        if (context_->blockPrograms().byUri(blocks[0].uri) == nullptr) {
            os << "BLOCK_BODY failed to insert the block: it is not in the store\n";
            return passResultFunction(program);
        }
        // The operator's implementation is left out on purpose: the node names its URI and the
        // executor manager resolves it per context (a draft that carried a function pointer could
        // not be written out and read back). The node's type is the value's: a body answers the
        // type its parameter has, and that is what the exit now reads.
        // An operator nobody declared is treated as having side effects (operator_table.h: an
        // undeclared operator is conservative), and a node with an effect the graph's type does
        // not declare is refused at the commit. The body here is arithmetic and nothing else, so
        // the block's record says so; a real block derives these traits from the program of its
        // body (the effects its graphs declare), which is the step after this one.
        camel::core::OperatorTraits traits;
        traits.pure = true;
        camel::core::OperatorTable::instance().set(blocks[0].uri, traits);
        camel::core::type::Type *answered = draft.header(arguments[0])->dataType;
        const camel::runtime::gc_node_ref_t call =
            draft.addOperNode(answered, nullptr, blocks[0].uri);
        // Nothing about the program is written on the node: the node names its operator, and the
        // scheduler hands that identity to the kernel (`ArgsView::oper`), which is where the store
        // is read. A draft that carried it as an attribute would be a second way to say which
        // program runs, and a dump would have to agree with it.
        draft.setNormInputs(call, arguments);
        // The exit answers with the block, and keeps the inputs it had after the ones the block
        // took: the block took the value's place, not the whole port list.
        std::vector<camel::runtime::gc_node_ref_t> exitInputs{call};
        exitInputs.insert(exitInputs.end(), returned.begin() + ports, returned.end());
        draft.setNormInputs(
            exit,
            std::span<const camel::runtime::gc_node_ref_t>(exitInputs.data(), exitInputs.size()));
        const std::string uri = blocks[0].uri;
        program               = session.commit();
        os << std::format("BLOCK_BODY inserted {} into the exit of <main>\n", uri);
    }

    const std::vector<std::string> entryAfter = graphNames(*program);
    os << std::format(
        "BLOCK_BODY entry graphs {} -> {} nodes {} -> {}\n",
        entryBefore.size(),
        entryAfter.size(),
        entryNodesBefore,
        nodeCount(*program));
    if (entryBefore != entryAfter) {
        os << "BLOCK_BODY entry took a graph of the body\n";
    }
    return passResultFunction(program);
}

namespace {

using camel::execute::makePass;
using camel::execute::PassKernel;


} // namespace

// The kernels this file implements, registered by the table the module's load entry walks.
CAMEL_PASS_KERNEL(blockBodyKernel, kBlockBodyTestPass, camel::execute::makePass<BlockBodyTestPass>());

// The executor factory of the `block` protocol: the context an executor is built for, and the
// executor the blocks' operators are found through. The table generated from this macro registers
// it when the module loads.
CAMEL_EXECUTOR_FACTORY(block_body, "block", [](::camel::core::context::context_ptr_t ctx) -> executor_ptr_t {
    return std::make_shared<BlockExecutor>(std::move(ctx));
});