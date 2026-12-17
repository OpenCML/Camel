// Copyright (c) the OpenCML Organization
// SPDX-License-Identifier: MIT

#include "program_emitter.h"

#include "camel/core/error/runtime.h"
#include "camel/core/module/module.h"
#include "camel/core/numeric_convert.h"
#include "camel/core/rtdata/func.h"
#include "camel/execute/entry_args.h"
#include "camel/execute/graph_runtime_support.h"
#include "camel/execute/limits.h"
#include "camel/execute/pass/warnings.h"
#include "camel/execute/shaped_operators.h"
#include "camel/graph/graph_view.h"
#include "camel/graph/oper_shape.h"
#include "camel/utils/path.h"

#include <algorithm>
#include <filesystem>
#include <format>
#include <functional>
#include <memory>
#include <string_view>
#include <unordered_map>
#include <unordered_set>

namespace camel::passes::cpp {

using camel::core::type::TypeCode;
using camel::runtime::GCFillKind;
using camel::runtime::GCNodeKind;
using camel::runtime::kInvalidNodeRef;

namespace {

using camel::graph::PortGroup;

/// Whether the graph is a function the source did not name, and so one the writer names itself:
/// `lambda` where a source name would be used, and left out of the program's roots.
bool isAnonymous(const camel::runtime::GCGraph *graph) {
    return graph != nullptr && !graph->nameComesFromSource();
}

/// The EntryNumberText of a parameter of `main` (camel/standalone/entry.h) as a C++
/// initializer: the sentences InvalidNumberText and ConversionOutOfRange give a number text
/// that cannot be read, rendered from the diagnostics catalogue with the text left as mark 0
/// (the running program fills it in, entry.h). A complex parameter gets the second
/// ConversionOutOfRange sentence for its imaginary part; the other kinds have none.
std::string entryNumberText(camel::core::type::TypeCode code) {
    using camel::core::error::RuntimeDiag;
    const std::string mark = SiteTable::valueMark(0);
    const auto message     = [](RuntimeDiag diag, std::vector<std::string> args) {
        return cppStringLiteral(camel::core::error::runtimeDiagMessage(diag, std::move(args)));
    };
    // ConversionOutOfRange is one diagnostic for both ways a number misses: the reason says
    // which, so an underflow is rendered with its own sentence and the translated
    // program refuses the same text the interpreter refuses, in the same words.
    const auto outOfRange = [&](const std::string &target, const std::string &reason) {
        return message(RuntimeDiag::ConversionOutOfRange, {"'" + mark + "'", target, reason});
    };
    const auto underflow = [&](const std::string &target, std::string_view part) {
        return message(
            RuntimeDiag::ConversionOutOfRange,
            {"'" + mark + "'", target, camel::core::floatUnderflowReason(target.c_str(), part)});
    };
    const std::string integerToken = "the value is outside the range of an integer (" +
                                     camel::utils::integerRangeText<int64_t>() + ")";
    const std::string none = "nullptr";
    switch (code) {
    case camel::core::type::TypeCode::Int64:
        return std::format(
            "{{{}, {}, {}, {}, {}}}",
            message(RuntimeDiag::InvalidNumberText, {mark, "int", "an integer"}),
            outOfRange("int", camel::core::integerRangeReason<int64_t>("int")),
            none,
            none,
            none,
            none);
    case camel::core::type::TypeCode::Int32:
        return std::format(
            "{{{}, {}, {}, {}, {}}}",
            message(RuntimeDiag::InvalidNumberText, {mark, "i32", "an integer"}),
            outOfRange("i32", camel::core::integerRangeReason<int32_t>("i32")),
            none,
            none,
            none,
            none);
    case camel::core::type::TypeCode::Float64:
        return std::format(
            "{{{}, {}, {}, {}, {}, {}}}",
            message(RuntimeDiag::InvalidNumberText, {mark, "float", "a number"}),
            outOfRange("float", camel::core::floatRangeReason<double>("float")),
            none,
            outOfRange("float", integerToken),
            underflow("float", {}),
            none);
    case camel::core::type::TypeCode::Float32:
        return std::format(
            "{{{}, {}, {}, {}, {}, {}}}",
            message(RuntimeDiag::InvalidNumberText, {mark, "f32", "a number"}),
            outOfRange("f32", camel::core::floatRangeReason<float>("f32")),
            none,
            outOfRange("f32", integerToken),
            underflow("f32", {}),
            none);
    case camel::core::type::TypeCode::Complex64:
    case camel::core::type::TypeCode::Complex128: {
        const bool single       = code == camel::core::type::TypeCode::Complex64;
        const char *target      = single ? "c64" : "c128";
        const std::string range = single ? camel::utils::complexRangeText<float>()
                                         : camel::utils::complexRangeText<double>();
        const auto part         = [&](const char *name) {
            return std::format(
                "the {} part is outside the range of {} ({})", name, target, range);
        };
        return std::format(
            "{{{}, {}, {}, {}, {}, {}}}",
            message(
                RuntimeDiag::InvalidNumberText,
                {mark, std::string(camel::utils::complexNumberTextHelp), "a complex number"}),
            outOfRange(target, part("real")),
            outOfRange(target, part("imaginary")),
            outOfRange(target, integerToken),
            underflow(target, "real"),
            underflow(target, "imaginary"));
    }
    default:
        return "{nullptr, nullptr, nullptr, nullptr, nullptr, nullptr}";
    }
}

/// The graph of a function constant in a DATA node of `graph`: a function value's text is its
/// signature (it names no node), so the graph is read from the value, never from the text.
GCGraph *functionConstant(const GCGraph *graph, gc_node_ref_t ref) {
    const auto *node = graph->node(ref);
    if (node == nullptr || node->kind != GCNodeKind::Data || node->dataType() == nullptr ||
        node->dataType()->code() != TypeCode::Function) {
        return nullptr;
    }
    auto *function = camel::core::rtdata::fromSlot<::Function *>(
        graph->staticArea()->get<slot_t>(-node->dataIndex));
    return function != nullptr ? function->graph() : nullptr;
}

const char *kindName(GCNodeKind kind) {
    // The kinds are named once (`camel/graph/oper_shape.h#storedKindName`), which is also where a
    // kind that stands for one of the four operators is named by the operator -- the table a back
    // end's dump reads. "?" is this emitter's own word for a value that table does not name.
    const std::string_view name = camel::runtime::storedKindName(kind);
    return name.empty() ? "?" : name.data();
}

} // namespace

ProgramEmitter::Entry ProgramEmitter::findEntry(GCGraph *root) const {
    // The root graph ends with the call of `main`: through a closure (FILL) when main captures
    // values of the top level, else through the function constant itself -- and through a FUNC
    // node once a pass has settled the callee (`std::cxx::devirtualize` does). A FUNC node is the
    // same call with its graph named in the node instead of held in a value; the writer reads it
    // too, or every optimized program is refused as one that does not call main.
    Entry entry;
    // The call is the root's result; when main gives nothing, only its completion point.
    gc_node_ref_t call = root->returnNodeRef();
    for (gc_node_ref_t candidate :
         {root->returnNodeRef(), root->view().exit(), root->outputNodeRef()}) {
        const auto *node = candidate != kInvalidNodeRef ? root->node(candidate) : nullptr;
        if (node == nullptr) {
            continue;
        }
        // A rewrite pass settles the exit to a GATE, and the last call of the program to an OPER
        // (measured on `a1_fib` and `b1_mandelbrot` after `std::opt`). The entry is below those,
        // and neither is a call the writer can name. The walk goes down -- the Normal input when
        // there is one, then the Context, then the Capture -- to the first Call or Func, at most
        // eight steps: a deeper chain is not a call the writer can read, and it keeps the refusal
        // below.
        gc_node_ref_t beneath = candidate;
        for (int depth = 0; depth < 8; ++depth) {
            const auto *inner = beneath != kInvalidNodeRef ? root->node(beneath) : nullptr;
            if (inner == nullptr || inner->kind == GCNodeKind::Call ||
                inner->kind == GCNodeKind::Func) {
                break;
            }
            if (inner->kind != GCNodeKind::Gate && inner->kind != GCNodeKind::Oper) {
                beneath = kInvalidNodeRef;
                break;
            }
            const auto normal  = root->view().inputs(beneath, PortGroup::Normal);
            const auto context = root->view().inputs(beneath, PortGroup::Context);
            const auto capture = root->view().inputs(beneath, PortGroup::Capture);
            beneath            = !normal.empty()    ? normal.front()
                                 : !context.empty() ? context.front()
                                 : !capture.empty() ? capture.front()
                                                    : kInvalidNodeRef;
        }
        const auto *reached = beneath != kInvalidNodeRef ? root->node(beneath) : nullptr;
        if (reached != nullptr &&
            (reached->kind == GCNodeKind::Call || reached->kind == GCNodeKind::Func)) {
            call = beneath;
            break;
        }
    }

    const auto *callNode = call != kInvalidNodeRef ? root->node(call) : nullptr;
    if (callNode != nullptr && callNode->kind == GCNodeKind::Func) {
        // The graph it names is the entry: a FUNC node is the call, and its graph is the entry the
        // pipeline settled (a specialized spelling keeps the `$` suffix).
        // The entry is the pipeline's, not the callee's name: std::opt specializes (or renames)
        // the entry graph, so a name test refuses every optimized program. Program::root is the
        // graph the pipeline starts from, and after std::opt the root graph *is* the entry (its
        // DOT label is main), so that is what the writer emits.
        entry.main = parts_.program->root();
        if (entry.main == nullptr) {
            throw Refusal{root, call, "the program has no call of 'main' std::cpp can find", false};
        }
        // Its arguments are the node's own: the wrapper reads them from `withInputsOf(entry.call)`
        // and here every `with` input is an argument (a FUNC node holds no callee among them).
        entry.call = call;
        return entry;
    }
    if (callNode == nullptr || callNode->kind != GCNodeKind::Call ||
        root->view().inputs(call, PortGroup::Context).empty()) {
        // The call of main was inlined into the root: the root is the program now, and its body
        // is the body of main. The entry is the root itself, with no call site to read arguments
        // from (they come from the command line); refusing it would be refusing the program.
        entry.main = root;
        entry.call = kInvalidNodeRef;
        return entry;
    }
    const gc_node_ref_t callee = root->view().inputs(call, PortGroup::Context).front();
    const auto *calleeNode     = root->node(callee);
    if (calleeNode->kind == GCNodeKind::Bind) {
        entry.main = parts_.program->calleeOf(*root, callee);
        for (gc_node_ref_t arg : root->view().inputs(callee, PortGroup::Context)) {
            entry.args.push_back(arg);
        }
    } else {
        entry.main = functionConstant(root, callee);
    }
    if (entry.main == nullptr) {
        // The root's last call may reach the entry through a value the writer cannot read back as a
        // function constant (std::opt rewrites the call). The entry itself is the pipeline's, so
        // the program answers it: the name test above is only a spelling, and a spelling is not
        // what decides whether this is the entry.
        entry.main = parts_.program->root();
    }
    if (entry.main == nullptr) {
        throw Refusal{root, call, "the program has no call of 'main' std::cpp can find", false};
    }
    entry.call = call;
    return entry;
}

std::vector<GCGraph *> ProgramEmitter::collectFunctions(const std::vector<GCGraph *> &roots) {
    std::vector<GCGraph *> functions;
    std::unordered_set<const GCGraph *> seen;
    std::vector<GCGraph *> work(roots.rbegin(), roots.rend());

    // The graphs a graph calls directly or uses as values.
    std::function<void(GCGraph *)> scan = [&](GCGraph *graph) {
        const auto plan = graph->execPlan();
        for (gc_node_ref_t ref : plan->topo) {
            const auto *node = graph->node(ref);
            if (node->kind == GCNodeKind::Data) {
                if (auto *function = functionConstant(graph, ref);
                    function != nullptr && !seen.contains(function)) {
                    work.push_back(function);
                }
                continue;
            }
            if (node->kind != GCNodeKind::Func && node->kind != GCNodeKind::Bind) {
                continue;
            }
            auto *callee = parts_.program->calleeOf(*graph, ref);
            if (callee == nullptr) {
                continue;
            }
            if (!seen.contains(callee)) {
                work.push_back(callee);
            }
        }
    };

    while (!work.empty()) {
        auto *graph = work.back();
        work.pop_back();
        if (!seen.insert(graph).second) {
            continue;
        }
        functions.push_back(graph);
        if (!parts_.functionNames.contains(graph)) {
            const std::string &name = graph->name();
            std::string base = isAnonymous(graph) ? "lambda" : name.substr(0, name.find('$'));
            parts_.functionNames[graph] = globals_.unique(cppIdentifier(base));
        }
        scan(graph);
    }
    return functions;
}

std::vector<std::vector<GCGraph *>>
ProgramEmitter::tailCallGroups(const std::vector<GCGraph *> &functions) {
    // Which functions each one calls in tail position: written once to find out (what it
    // writes goes to the shared tables, which the real writing then finds already there).
    std::unordered_map<const GCGraph *, std::vector<GCGraph *>> calls;
    std::unordered_map<const GCGraph *, std::string> result;
    // The signatures first: a function whose parameters or result have no translation is
    // refused at its definition before anything in a body is looked at.
    std::vector<std::unique_ptr<FunctionEmitter>> probes;
    for (auto *graph : functions) {
        probes.push_back(std::make_unique<FunctionEmitter>(parts_, std::vector<GCGraph *>{graph}));
    }
    for (size_t i = 0; i < functions.size(); ++i) {
        auto *graph = functions[i];
        probes[i]->definition();
        for (const auto *callee : probes[i]->tailCallees()) {
            calls[graph].push_back(const_cast<GCGraph *>(callee));
        }
        result[graph] =
            parts_.values.type(graph->view().funcType()->loweredExitType()).value_or("");
    }

    // The strongly connected components of "calls in tail position" (Tarjan).
    std::unordered_map<const GCGraph *, size_t> index, low;
    std::unordered_set<const GCGraph *> onStack;
    std::vector<GCGraph *> stack;
    std::vector<std::vector<GCGraph *>> components;
    size_t next                          = 0;
    std::function<void(GCGraph *)> visit = [&](GCGraph *g) {
        index[g] = low[g] = next++;
        stack.push_back(g);
        onStack.insert(g);
        for (auto *callee : calls[g]) {
            if (!index.contains(callee)) {
                visit(callee);
                low[g] = std::min(low[g], low[callee]);
            } else if (onStack.contains(callee)) {
                low[g] = std::min(low[g], index[callee]);
            }
        }
        if (low[g] == index[g]) {
            std::vector<GCGraph *> component;
            GCGraph *member = nullptr;
            do {
                member = stack.back();
                stack.pop_back();
                onStack.erase(member);
                component.push_back(member);
            } while (member != g);
            components.push_back(std::move(component));
        }
    };
    for (auto *graph : functions) {
        if (!index.contains(graph)) {
            visit(graph);
        }
    }

    // A group is written where its first function was found; its functions keep that order.
    std::unordered_map<const GCGraph *, size_t> position;
    for (size_t i = 0; i < functions.size(); ++i) {
        position[functions[i]] = i;
    }
    std::vector<std::vector<GCGraph *>> groups;
    for (auto &component : components) {
        std::sort(component.begin(), component.end(), [&](GCGraph *a, GCGraph *b) {
            return position[a] < position[b];
        });
        // Functions with different result types cannot share one loop: they stay apart (and
        // their tail calls of each other are ordinary calls).
        const bool sameResult = std::all_of(component.begin(), component.end(), [&](GCGraph *g) {
            return result[g] == result[component.front()];
        });
        if (component.size() > 1 && sameResult) {
            groups.push_back(component);
        } else {
            for (auto *g : component) {
                groups.push_back({g});
            }
        }
    }
    std::sort(groups.begin(), groups.end(), [&](const auto &a, const auto &b) {
        return position[a.front()] < position[b.front()];
    });
    return groups;
}

std::string ProgramEmitter::entryFunction(GCGraph *root, const Entry &entry) {
    // The parameters of `main` still open (no --arg bound them when the program was
    // translated) are the ports of the root graph: the program reads them from its command
    // line (design principles 10.6; camel/standalone/entry.h), in the order `camel` names them
    // (unboundEntryParameters: the `with` ones, then the others).
    const std::vector<std::string> names = camel::execute::unboundEntryParameters(root);
    const size_t withCount               = root->view().ports(PortGroup::Context).size();
    const auto *rootType                 = root->view().funcType();
    std::unordered_map<gc_node_ref_t, std::string> parameterValue;
    std::string parameters;
    std::string numberText;
    for (size_t i = 0; i < names.size(); ++i) {
        const bool isWith        = i < withCount;
        const size_t k           = isWith ? i : i - withCount;
        const gc_node_ref_t port = isWith ? root->view().ports(PortGroup::Context)[k] : root->view().ports(PortGroup::Normal)[k];
        const bool declared =
            rootType != nullptr &&
            (isWith ? k < rootType->withTypesCount() : k < rootType->normTypesCount());
        const Type *type = declared ? (isWith ? rootType->withTypeAt(k) : rootType->normTypeAt(k))
                                    : root->node(port)->dataType();
        if (declared && (isWith ? rootType->withIsVarAt(k) : rootType->normIsVarAt(k))) {
            throw Refusal{
                root,
                port,
                std::format(
                    "the parameter '{}' of 'main' is a 'var' parameter, which the command line "
                    "cannot give",
                    names[i]),
                false};
        }
        const char *kind = nullptr;
        std::string value;
        switch (type != nullptr ? type->code() : TypeCode::Void) {
        case TypeCode::Int64:
            kind  = "Int";
            value = std::format("args.integer({})", i);
            break;
        case TypeCode::Int32:
            kind  = "Int32";
            value = std::format("args.integer32({})", i);
            break;
        case TypeCode::Float64:
            kind  = "Float";
            value = std::format("args.number({})", i);
            break;
        case TypeCode::Float32:
            kind  = "Float32";
            value = std::format("args.number32({})", i);
            break;
        case TypeCode::Complex64:
            kind  = "C64";
            value = std::format("args.c64({})", i);
            break;
        case TypeCode::Complex128:
            kind  = "C128";
            value = std::format("args.c128({})", i);
            break;
        case TypeCode::Bool:
            kind  = "Bool";
            value = std::format("args.boolean({})", i);
            break;
        case TypeCode::String:
            kind  = "Text";
            value = std::format("args.text({})", i);
            break;
        default:
            throw Refusal{
                root,
                port,
                std::format(
                    "the parameter '{}' of 'main' has type '{}', and std::cpp reads from the "
                    "command line only the parameters of type int, i32, float, f32, c64, c128, "
                    "bool and string (a tensor or a struct is read from files by camel only)",
                    names[i],
                    type != nullptr ? type->toString() : std::string("void")),
                false};
        }
        parameters += std::format(
            "{}{{{}, rt::EntryKind::{}}}",
            parameters.empty() ? "" : ", ",
            cppStringLiteral(names[i]),
            kind);
        numberText += (numberText.empty() ? "" : ", ") +
                      entryNumberText(type != nullptr ? type->code() : TypeCode::Void);
        parameterValue[port] = std::move(value);
    }
    // The reports of a wrong or missing argument, at the entry function, as camel gives them.
    const uint64_t at  = camel::execute::entryFunctionOrigin(*context_);
    const std::string invalid = parts_.sites.siteAt(
        at,
        camel::core::error::RuntimeDiag::EntryArgumentInvalid,
        {SiteTable::valueMark(0), SiteTable::valueMark(1)});
    const std::string missing = parts_.sites.siteAt(
        at,
        camel::core::error::RuntimeDiag::EntryArgumentMissing,
        {SiteTable::valueMark(0), SiteTable::valueMark(1)});

    // What an argument of the call is: a parameter of `main`, or a literal value.
    const auto argumentText = [&](gc_node_ref_t arg) {
        if (auto it = parameterValue.find(arg); it != parameterValue.end()) {
            return it->second;
        }
        const auto *node = root->node(arg);
        std::optional<std::string> value;
        if (node->kind == GCNodeKind::Data) {
            value = parts_.values.constant(
                root->staticArea()->get<slot_t>(-node->dataIndex),
                node->dataType());
        }
        if (!value) {
            throw Refusal{
                root,
                arg,
                "the entry function uses a value of the top level of the module that is "
                "computed, and std::cpp translates only literal top-level values yet (compute "
                "the value inside a function instead)",
                false};
        }
        return *value;
    };
    std::string call;
    if (parts_.root != nullptr) {
        // The root computes values of the top level and calls main with them; it takes the
        // parameters of `main` as its own, in the order of a direct call (the normal ones,
        // then the `with` ones).
        call = std::format("{}(0", parts_.functionNames.at(root));
        for (gc_node_ref_t port : root->view().ports(PortGroup::Normal)) {
            call += ", " + parameterValue.at(port);
        }
        for (gc_node_ref_t port : root->view().ports(PortGroup::Context)) {
            call += ", " + parameterValue.at(port);
        }
    } else {
        // The arguments of main in the order of a direct call: the normal ones, the `with`
        // ones, then what it captures.
        const auto nameOfEntry = parts_.functionNames.find(entry.main);
        call                   = std::format(
            "{}(0",
            nameOfEntry != parts_.functionNames.end() ? nameOfEntry->second : "main");
        if (entry.call == kInvalidNodeRef) {
            // The call of main was inlined into the root: the body of the root is the body of
            // main, so the entry is the root graph itself and its parameters are read from the
            // command line. The name the emitted program defines is the root's own when the
            // program has one, and `main` otherwise.
            for (auto group : {PortGroup::Normal, PortGroup::Context}) {
                for (gc_node_ref_t port : entry.main->view().ports(group)) {
                    const auto at = parameterValue.find(port);
                    if (at == parameterValue.end()) {
                        throw Refusal{
                            root,
                            port,
                            "the entry has no call site to read its arguments from",
                            false};
                    }
                    call += ", " + at->second;
                }
            }
        } else {
            const auto withInputs = root->view().inputs(entry.call, PortGroup::Context);
            // A CALL node keeps its callee in `with` 0, so its arguments start after it; a FUNC
            // node names its callee in the node itself and every `with` input is an argument of
            // main.
            const auto *calleeNode = root->node(entry.call);
            const size_t first =
                calleeNode != nullptr && calleeNode->kind == GCNodeKind::Func ? 0 : 1;
            for (gc_node_ref_t arg : root->view().inputs(entry.call, PortGroup::Normal)) {
                call += ", " + argumentText(arg);
            }
            for (size_t i = first; i < withInputs.size(); ++i) {
                call += ", " + argumentText(withInputs[i]);
            }
            for (gc_node_ref_t arg : entry.args) {
                call += ", " + argumentText(arg);
            }
        }
    }
    call += ")";
    // Every generated function gives its activation's result as a trampoline step; the entry
    // drains the chain of the call it made. This call is the entry's own (it keeps its activation
    // and is the call the recursion limit excuses), so it is not a tail call inside the program.
    call = std::format("rt::tailRun({})", call);

    // The value of `main` is the value of an ordinary function, not a result of the program
    // (design principles 9.8): the generated entry returns 0, and the exit code is only what
    // `exit(n)` gives (`run()` takes that from ExitRequest). A declared `T!` that failed is an
    // error nobody handled: reported on standard error, exit code 1
    // (src/kernel/execute/entry_args.cpp, writeEntryResultTo, which is what the interpreter does
    // with the same value). A declared value joins the program's output, as the command line
    // prints it -- an `int` included, which is no exit code.
    const Type *type    = camel::execute::entryResultType(*context_, entry.main);
    const bool declared = context_->entryResultDeclared();
    std::string body;
    std::string value = call;
    if (declared && type != nullptr && type->code() == TypeCode::Tuple &&
        static_cast<const camel::core::type::TupleType *>(type)->isFallible()) {
        const std::string unhandled = parts_.sites.unlocated(
            camel::core::error::RuntimeDiag::UnhandledError,
            {SiteTable::valueMark(0), SiteTable::valueMark(1)});
        body += std::format(
            "    const auto result = {};\n    if (result.failed()) {{\n"
            "        return rt::unhandled({}, result.error());\n    }}\n",
            call,
            unhandled);
        value = "result.value()";
        type  = static_cast<const camel::core::type::TupleType *>(type)->payloadType();
    }
    if (!declared || type == nullptr || isVoid(type)) {
        body += value == call ? std::format("    {};\n    return 0;\n", call) : "    return 0;\n";
    } else {
        // Every declared type is written the same way, a number and a bool included: the value is
        // the function's value and joins the program's output as `println` writes it (design
        // principles 9.8 -- an `int` is no exit code, and `process::exit(n)` is the only thing
        // that ends the program with another one). `rt::println` is the same rule table the
        // interpreter's `printSlot` reads: a number as its digits, a bool as `true`/`false`.
        body += std::format("    rt::println({});\n    return 0;\n", value);
    }
    return std::format(
        "/// Runs `main` with the arguments of the command line and gives the exit code of the\n"
        "/// program.\n"
        "int entry(int argc, char **argv) {{\n"
        "    const rt::EntryArguments args(argc, argv, {{{}}}, {{{}}}, {}, {});\n"
        "{}}}\n",
        parameters,
        numberText,
        invalid,
        missing,
        body);
}

std::string ProgramEmitter::inspectComment(GCGraph *graph) const {
    std::string out = std::format("// graph '{}':\n", graph->name());
    const auto plan = graph->execPlan();
    for (gc_node_ref_t ref : plan->topo) {
        const auto *node = graph->node(ref);
        out += std::format(
            "//   [{}] {} : {}\n",
            ref,
            kindName(node->kind),
            node->dataType() ? node->dataType()->toString() : "-");
    }
    return out;
}

std::string ProgramEmitter::emit(const camel::runtime::Program &runtimeProgram, GCGraph *root) {
    parts_.program        = &runtimeProgram;
    parts_.recursionLimit = camel::execute::recursionLimit(*context_).frames;
    const bool program    = mode_ == CppEmitMode::Plain;
    for (const char *reserved : {"entry", "rt", "std", "main", "depth", "lit", "program"}) {
        globals_.reserve(reserved);
    }

    std::vector<GCGraph *> roots;
    Entry entry;
    if (program) {
        entry = findEntry(root);
        parts_.entryMain = entry.main;
        parts_.entryCall = entry.call;
        // Values of the top level that are computed (`let k = f()`, design principles 10.1:
        // before main starts): the root graph is a function of the program that computes
        // them and calls main. A CALL keeps them in the closure it calls, which findEntry has
        // put in `entry.args`; a FUNC node lists them as its own normal inputs, after the value
        // it gives each declared parameter. Both shapes are read: a top level value that a pass
        // has made a direct call is still that value, and the alternative -- refusing it as a
        // value only a literal could be -- is a hole, not a limit of the language.
        std::vector<gc_node_ref_t> topLevel = entry.args;
        const auto *entryCallNode =
            entry.call != kInvalidNodeRef ? root->node(entry.call) : nullptr;
        if (entryCallNode != nullptr && entryCallNode->kind == GCNodeKind::Func) {
            const auto given = root->view().inputs(entry.call, PortGroup::Normal);
            topLevel.insert(topLevel.end(), given.begin(), given.end());
        }
        const bool computed =
            std::any_of(topLevel.begin(), topLevel.end(), [&](gc_node_ref_t arg) {
                const auto *node = root->node(arg);
                return node == nullptr || node->kind != GCNodeKind::Data;
            });
        if (computed) {
            parts_.root                = root;
            parts_.entryCall           = entry.call;
            parts_.entryMain           = entry.main;
            parts_.functionNames[root] = globals_.unique("top_level");
            roots.push_back(root);
        }
        roots.push_back(entry.main);
    } else {
        for (auto *graph : runtimeProgram.subGraphs(*root)) {
            if (!isAnonymous(graph)) {
                roots.push_back(graph);
            }
        }
        std::sort(roots.begin(), roots.end(), [](const GCGraph *a, const GCGraph *b) {
            return a->name() < b->name();
        });
    }
    const std::vector<GCGraph *> functions = collectFunctions(roots);
    for (const auto &[graph, name] : parts_.functionNames) {
        parts_.values.reserve(name);
    }

    std::vector<std::string> declarations, definitions;
    for (const std::vector<GCGraph *> &group : tailCallGroups(functions)) {
        std::string name;
        if (group.size() > 1) {
            for (auto *graph : group) {
                name += parts_.functionNames.at(graph) + "_";
            }
            name = globals_.unique(name + "loop");
        }
        FunctionEmitter emitter(parts_, group, name);
        std::string text = emitter.definition();
        if (mode_ == CppEmitMode::Inspect) {
            for (auto it = group.rbegin(); it != group.rend(); ++it) {
                text = inspectComment(*it) + text;
            }
        }
        for (std::string &d : emitter.declarations()) {
            declarations.push_back(std::move(d));
        }
        definitions.push_back(std::move(text));
    }
    const std::string entryText = program ? entryFunction(root, entry) : std::string();

    // The file.
    std::string source;
    std::string stem = "program";
    std::string ns   = "program";
    if (auto module = context_->mainModule()) {
        source = module->path();
        stem   = camel::utils::pathToUtf8(camel::utils::pathFromUtf8(source).stem());
    }
    const size_t limit = parts_.recursionLimit;

    const bool bridged = !parts_.bridgedOperators.empty();
    std::string out;
    out +=
        std::format("// Generated by `camel {} std::cpp`.\n", source.empty() ? "<file>" : source);
    if (!bridged) {
        out += "// A standalone program: it needs a C++20 compiler and the headers of Camel, not\n";
        out += "// the runtime. Build it with (-ffp-contract=off: the arithmetic rounds as the\n";
        out += "// interpreter's, without fused multiply-adds)\n";
        out += std::format(
            "//   c++ -std=c++20 -O2 -ffp-contract=off -I\"$CAMEL_HOME/include\" {}.cpp -o {}\n\n",
            stem,
            stem);
    } else {
        // Sorted, so that the text does not depend on the order of a hash table.
        std::vector<std::string> uris;
        for (const auto &[uri, name] : parts_.bridgedOperators) {
            uris.push_back(uri);
        }
        std::sort(uris.begin(), uris.end());
        std::string list;
        for (const auto &uri : uris) {
            list += (list.empty() ? "" : ", ") + uri;
        }
        // Said where the first of them is used: the program is not standalone.
        std::string named;
        for (const auto &uri : uris) {
            named += (named.empty() ? "'" : ", '") + uri + "'";
        }
        ::raisePassWarning(
            *context_,
            camel::core::error::RuntimeDiag::TranslationLinksRuntime,
            nodeOriginNear(parts_.firstBridgedGraph, parts_.firstBridgedNode),
            (uris.size() == 1 ? "the operator " : "the operators ") + named);
        out += "// The program uses operators of runtime modules that std::cpp has no standalone\n";
        out += std::format(
            "// translation for ({}), so it links the Camel runtime (one command):\n",
            list);
        // No `\` at the end of a line: it would join the next comment line to this one.
        out += std::format(
            "//   c++ -std=c++20 -O2 -ffp-contract=off -I\"$CAMEL_HOME/include\" {}.cpp -o {}\n"
            "//       -L\"$CAMEL_HOME/libs\" -lcamel -Wl,-rpath,\"$CAMEL_HOME/libs\"\n"
            "// Windows: link $CAMEL_HOME/libs/libcamel.lib and add $CAMEL_HOME/libs to PATH.\n"
            "// and it finds the modules through CAMEL_HOME when it runs.\n\n",
            stem,
            stem);
    }
    out += "#include \"camel/standalone/runtime.h\"\n";
    out += bridged ? "#include \"camel/standalone/bridge.h\"\n\n" : "\n";
    out += std::format("namespace {} {{\n\nnamespace rt = camel::standalone;\n", ns);
    // The text of a value of a struct declared here calls appendText on its members: the
    // runtime's overloads are found next to the file's own.
    out += "using camel::standalone::appendText;\n\n";
    if (const std::string types = parts_.values.typeDeclarations(); !types.empty()) {
        out += "// ---- Tuples and structs ----\n\n" + types;
    }
    if (const std::string constants = parts_.values.constantDefinitions(); !constants.empty()) {
        out += "// ---- Constants ----\n\nnamespace lit {\n" + constants + "} // namespace lit\n\n";
    }
    if (bridged) {
        std::vector<std::pair<std::string, std::string>> operators(
            parts_.bridgedOperators.begin(),
            parts_.bridgedOperators.end());
        std::sort(operators.begin(), operators.end());
        out += "// ---- Operators of runtime modules ----\n\n";
        for (const auto &[uri, name] : operators) {
            out +=
                std::format("const rt::bridge::Operator {}{{{}}};\n", name, cppStringLiteral(uri));
        }
        out += "\n";
    }
    if (!parts_.sites.empty()) {
        out += "// ---- Places where a fault can happen, and what a fault there reports ----\n\n";
        out += parts_.sites.definitions() + "\n";
    }
    out += "// ---- Functions ----\n\n";
    for (const std::string &d : declarations) {
        out += d + "\n";
    }
    for (const std::string &d : definitions) {
        out += "\n" + d;
    }
    if (program) {
        out += "\n" + entryText;
    }
    out += std::format("\n}} // namespace {}\n", ns);
    if (program) {
        // The command line goes to the entry, which reads the parameters of `main` from it.
        out += std::format(
            "\nint main(int argc, char **argv) {{\n"
            "    return camel::standalone::run({}, [&] {{ return {}::entry(argc, argv); }});\n"
            "}}\n",
            limit,
            ns);
    }
    return out;
}

} // namespace camel::passes::cpp
