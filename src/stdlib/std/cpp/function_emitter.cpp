// Copyright (c) the OpenCML Organization
// SPDX-License-Identifier: MIT

#include "function_emitter.h"

#include "camel/core/operator_names.h"
#include "camel/core/rtdata/array.h"
#include "camel/core/rtdata/func.h"
#include "camel/core/rtdata/struct.h"
#include "camel/core/rtdata/tuple.h"
#include "camel/core/symbol.h"
#include "camel/core/type/composite/array.h"
#include "camel/core/type/composite/func.h"
#include "camel/core/type/composite/stream.h"
#include "camel/core/type/composite/struct.h"
#include "camel/core/type/composite/tuple.h"
#include "camel/execute/graph_runtime_support.h"
#include "camel/execute/node_step.h"
#include "camel/execute/shaped_operators.h"
#include "camel/graph/graph_view.h"
#include "camel/runtime/block_programs.h"
#include "camel/runtime/exec_plan.h"
#include "camel/runtime/node_operator.h"
#include "camel/runtime/storage_reuse.h"

#include <algorithm>
#include <cctype>
#include <format>

namespace camel::passes::cpp {

using camel::core::error::RuntimeDiag;
using camel::runtime::GCOperBody;
using camel::runtime::kInvalidNodeRef;

namespace {

using camel::graph::PortGroup;

bool isAnonymousGraphName(const camel::runtime::GCGraph *graph) {
    return graph == nullptr || !graph->nameComesFromSource();
}

std::string typeName(const Type *type) { return type ? type->toString() : "an unknown type"; }

/// Whether `type` is the empty tuple `()`: the terminal type a stream over a sequence states, and
/// the terminal an EACH over a counted space and a JOIN over arrays and values state. A stream
/// whose type states one ends with `()` whether or not its producer left a terminal (`stream.h`,
/// `rt::ending`).
bool isEmptyTupleType(const Type *type) {
    return type != nullptr && type->code() == camel::core::type::TypeCode::Tuple &&
           static_cast<const camel::core::type::TupleType *>(type)->size() == 0;
}

/// The text of a string constant of the program (a DATA node), or nothing when the node is not one:
/// the writer reads it where a rule cannot, as `fail`'s kind and a field name read here.
std::optional<std::string> stringConstantOf(const GCGraph *graph, gc_node_ref_t ref) {
    const auto *node = graph->node(ref);
    if (node == nullptr ||
        !(graph->view().contains(ref) &&
          graph->view().kindOf(ref) == camel::graph::NodeKind::Data) ||
        node->dataType() == nullptr ||
        node->dataType()->code() != camel::core::type::TypeCode::String) {
        return std::nullopt;
    }
    if (const auto *text = camel::core::rtdata::fromSlot<::String *>(
            graph->staticArea()->get<slot_t>(-node->dataIndex));
        text != nullptr) {
        return text->toString();
    }
    return std::nullopt;
}

/// The value a graph gives: its output node, seen through the GATEs that only order it.
gc_node_ref_t resultOf(const GCGraph *graph) {
    gc_node_ref_t ref = graph->outputNodeRef();
    while (ref != kInvalidNodeRef) {
        const auto *node = graph->node(ref);
        if (node == nullptr || graph->view().kindOf(ref) != camel::graph::NodeKind::Gate ||
            graph->view().inputs(ref, PortGroup::Normal).empty()) {
            break;
        }
        ref = graph->view().inputs(ref, PortGroup::Normal).front();
    }
    return ref;
}

/// `text` without parentheses that enclose all of it: "(a + b)" gives "a + b", "(a) + (b)"
/// stays as it is.
std::string withoutParentheses(const std::string &text) {
    if (text.size() < 2 || text.front() != '(' || text.back() != ')') {
        return text;
    }
    int depth = 0;
    for (size_t i = 0; i < text.size(); ++i) {
        depth += text[i] == '(' ? 1 : text[i] == ')' ? -1 : 0;
        if (depth == 0 && i + 1 < text.size()) {
            return text;
        }
    }
    return text.substr(1, text.size() - 2);
}

/// Whether every user of `ref` takes it as the template of a construction (FILL, Norm 0).
bool onlyTemplate(const GCGraph *graph, gc_node_ref_t ref) {
    if (!graph->view().users(ref, PortGroup::Context).empty() ||
        graph->view().users(ref, PortGroup::Normal).empty()) {
        return false;
    }
    for (gc_node_ref_t user : graph->view().users(ref, PortGroup::Normal)) {
        const auto *node = graph->node(user);
        if (node == nullptr ||
            camel::runtime::nodeOperatorOf(*graph, user) != camel::runtime::NodeOperator::Fill ||
            graph->view().inputs(user, PortGroup::Normal).front() != ref) {
            return false;
        }
    }
    return true;
}

/// `text` with its one occurrence of the identifier `name` as `std::move(name)`; unchanged
/// when it occurs other than once.
std::string movedOnce(const std::string &text, const std::string &name) {
    auto isIdent = [](char c) { return std::isalnum(static_cast<unsigned char>(c)) || c == '_'; };
    size_t found = std::string::npos, count = 0;
    for (size_t at = text.find(name); at != std::string::npos; at = text.find(name, at + 1)) {
        const bool before =
            at > 0 && (isIdent(text[at - 1]) || text[at - 1] == ':' || text[at - 1] == '.');
        const bool after = at + name.size() < text.size() && isIdent(text[at + name.size()]);
        if (!before && !after) {
            found = at;
            ++count;
        }
    }
    if (count != 1 || text == name) {
        return text == name ? "std::move(" + name + ")" : text;
    }
    return text.substr(0, found) + "std::move(" + name + ")" + text.substr(found + name.size());
}

/// `ref` seen through the GATEs that only order it.
gc_node_ref_t resultThrough(const GCGraph *graph, gc_node_ref_t ref) {
    while (ref != kInvalidNodeRef) {
        const auto *node = graph->node(ref);
        if (node == nullptr || graph->view().kindOf(ref) != camel::graph::NodeKind::Gate ||
            graph->view().inputs(ref, PortGroup::Normal).empty()) {
            break;
        }
        ref = graph->view().inputs(ref, PortGroup::Normal).front();
    }
    return ref;
}

/// The last part of a URI as a name hint: "std:op/sub_l" gives "sub".
std::string operatorHint(std::string_view uri) {
    std::string_view tail = uri.substr(uri.find_last_of(":/") + 1);
    if (const size_t cut = tail.rfind('_');
        cut != std::string_view::npos && cut + 2 >= tail.size()) {
        tail = tail.substr(0, cut); // add_l -> add
    }
    return std::string(tail);
}

} // namespace

std::string describeFunction(const GCGraph *graph) {
    if (graph == nullptr || graph->name().empty() || isAnonymousGraphName(graph)) {
        return "an anonymous function";
    }
    return std::format("function '{}'", graph->name().substr(0, graph->name().find('$')));
}

std::string operatorUri(const GCGraph *graph, gc_node_ref_t ref) {
    return std::string(graph->nodeBodyAs<GCOperBody>(ref)->uri());
}

camel::core::OperId operatorId(const GCGraph *graph, gc_node_ref_t ref) {
    return graph->nodeBodyAs<GCOperBody>(ref)->oper;
}

namespace {

/// The rule a node's operator runs under and whether the node names an operator in the table, as
/// `lowerOperator` resolves them: the plan's form when the node names one, else the URI it was
/// written with. The DATA arm asks the rule whether a constant is consumed at translation.
struct OperatorRuleLookup {
    bool namesAnOperator     = false;
    const OperatorRule *rule = nullptr;
};

OperatorRuleLookup operatorRuleOf(const GCGraph *graph, gc_node_ref_t ref) {
    const auto *body           = graph->nodeBodyAs<GCOperBody>(ref);
    const bool namesAnOperator = body != nullptr && body->oper != camel::core::kNoOper &&
                                 body->oper < camel::core::OperatorTable::instance().size() &&
                                 body->uri().data() != nullptr;
    const auto plan = graph->execPlan();
    const std::string running =
        namesAnOperator ? plan->operatorUriFor(ref) : operatorUri(graph, ref);
    return {namesAnOperator, findOperatorRule(running)};
}

/// Whether every use of `ref` is consumed while the program is translated and the generated code
/// never names the value: an access key or a struct subscript's name, a fail's kind, or a constant
/// `with` argument a rule declares as consumed at translation (a reshape's target shape). Such a
/// DATA node is not hoisted. A node that is the function's result or has any other use keeps its
/// constant.
bool onlyTranslationTime(const GCGraph *graph, gc_node_ref_t ref) {
    using camel::graph::PortGroup;
    const auto &view = graph->view();
    if (resultOf(graph) == ref) {
        return false;
    }
    bool sawUser = false;
    for (const PortGroup group : {PortGroup::Normal, PortGroup::Context}) {
        for (const gc_node_ref_t user : view.users(ref, group)) {
            if (view.kindOf(user) != camel::graph::NodeKind::Oper) {
                return false;
            }
            sawUser                = true;
            const auto occurrences = [&](PortGroup inputGroup) {
                std::vector<size_t> at;
                const auto inputs = view.inputs(user, inputGroup);
                for (size_t i = 0; i < inputs.size(); ++i) {
                    if (inputs[i] == ref) {
                        at.push_back(i);
                    }
                }
                return at;
            };
            const auto normAt = occurrences(PortGroup::Normal);
            const auto withAt = occurrences(PortGroup::Context);
            if (camel::runtime::shapeOfOperator(operatorId(graph, user)) ==
                camel::execute::OperShape::Access) {
                const auto withInputs = view.inputs(user, PortGroup::Context);
                if (withInputs.size() != 1 || withInputs.front() != ref || !normAt.empty()) {
                    return false;
                }
                continue;
            }
            if (operatorId(graph, user) == camel::core::constructedOperators().fail) {
                if (normAt.size() != 1 || normAt.front() != 0 || !withAt.empty()) {
                    return false;
                }
                continue;
            }
            const auto normInputs = view.inputs(user, PortGroup::Normal);
            if (normAt.size() == 1 && normAt.front() == 1 && normInputs.size() == 2 &&
                camel::core::OperatorTable::instance().subscriptFormOf(operatorId(graph, user)) ==
                    camel::ops::SubscriptForm::Index) {
                const auto *first     = graph->node(normInputs[0]);
                const Type *firstType = first == nullptr ? nullptr : first->dataType();
                if (firstType != nullptr &&
                    firstType->code() == camel::core::type::TypeCode::Struct &&
                    firstType != camel::core::type::errorType()) {
                    if (!withAt.empty()) {
                        return false;
                    }
                    continue;
                }
            }
            if (withAt.empty() || !normAt.empty()) {
                return false;
            }
            const OperatorRule *rule = operatorRuleOf(graph, user).rule;
            if (rule != nullptr && !rule->translationOnlyWith.empty()) {
                bool all = true;
                for (const size_t index : withAt) {
                    if (std::find(
                            rule->translationOnlyWith.begin(),
                            rule->translationOnlyWith.end(),
                            index) == rule->translationOnlyWith.end()) {
                        all = false;
                        break;
                    }
                }
                if (all) {
                    continue;
                }
            }
            return false;
        }
    }
    return sawUser;
}

} // namespace

// ---- Construction and the signature ----

FunctionEmitter::FunctionEmitter(
    ProgramParts &program, std::vector<GCGraph *> members, std::string groupName)
    : program_(program), group_(std::move(groupName)) {
    for (const char *reserved : {"depth", "rt", "std", "which"}) {
        locals_.reserve(reserved);
    }
    for (const auto &[g, fname] : program_.functionNames) {
        locals_.reserve(fname);
    }
    if (!group_.empty()) {
        locals_.reserve(group_);
    }
    for (size_t i = 0; i < members.size(); ++i) {
        Member m;
        m.graph = members[i];
        m.name  = program_.functionNames.at(members[i]);
        m.index = i;
        members_.push_back(std::move(m));
    }
    for (Member &m : members_) {
        collectParameters(m);
    }
}

void FunctionEmitter::collectParameters(Member &member) {
    auto *graph        = member.graph;
    const Type *result = graph->view().funcType()->loweredExitType();
    if (!program_.values.type(result)) {
        throw Refusal{
            graph,
            graph->returnNodeRef(),
            std::format(
                "{} returns a value of type '{}'; {}",
                describeFunction(graph),
                typeName(result),
                kTranslatedTypes),
            true};
    }
    member.result      = *program_.values.type(result);
    member.resultType  = result;
    member.normalCount = graph->view().ports(PortGroup::Normal).size();
    member.withCount   = graph->view().ports(PortGroup::Context).size();
    auto add           = [&](gc_node_ref_t port, const char *what) {
        const Type *type = graph->node(port)->dataType();
        if (!program_.values.type(type) || isVoid(type)) {
            refuse(
                graph,
                port,
                std::format(
                    "{} of {} has type '{}'; {}",
                    what,
                    describeFunction(graph),
                    typeName(type),
                    kTranslatedTypes));
        }
        // In a group the parameters of every member are locals of one function: each is
        // named after its function.
        const std::string base = parameterName(graph, port);
        member.params.push_back(
            Parameter{
                port,
                *program_.values.type(type),
                base,
                group_.empty() ? locals_.unique(base) : locals_.unique(member.name + "_" + base),
                type});
    };
    // The order of the arguments of a direct call: the normal ones, then the `with` ones
    // (declared, then captures), as a FUNC node lists its inputs.
    for (gc_node_ref_t port : graph->view().ports(PortGroup::Normal)) {
        add(port, "a parameter");
    }
    for (gc_node_ref_t port : graph->view().ports(PortGroup::Context)) {
        add(port, "a 'with' parameter");
    }
    for (gc_node_ref_t port : graph->closureNodes()) {
        add(port, "a captured value");
    }
}

std::string FunctionEmitter::parameterName(const GCGraph *graph, gc_node_ref_t port) {
    // The names are those of the declared parameters: the `with` ones, then the others; ports
    // after the declared `with` ones are captures, named by what they capture (as
    // src/stdlib/std/gir/dot/graphviz.cpp names them).
    const auto *type = graph->view().funcType();
    if (type == nullptr) {
        return "arg";
    }
    const auto captured    = graph->captureNames();
    const size_t withPorts = graph->view().ports(PortGroup::Context).size();
    const size_t withCount = graph->closureNodes().empty() && captured.size() <= withPorts
                                 ? withPorts - captured.size()
                                 : withPorts;
    std::optional<size_t> argIndex;
    for (size_t i = 0; i < withPorts; ++i) {
        if (graph->view().ports(PortGroup::Context)[i] == port) {
            if (i >= withCount) {
                return cppIdentifier(camel::core::symbolText(captured[i - withCount]));
            }
            argIndex = i;
        }
    }
    for (size_t i = 0; !argIndex && i < graph->view().ports(PortGroup::Normal).size(); ++i) {
        if (graph->view().ports(PortGroup::Normal)[i] == port) {
            argIndex = withCount + i;
        }
    }
    if (argIndex && *argIndex < type->argNamesCount() && !type->argNameAt(*argIndex).empty()) {
        return cppIdentifier(type->argNameAt(*argIndex));
    }
    // A captured value of a function value: named by what it captures.
    for (size_t i = 0; i < graph->closureNodes().size(); ++i) {
        if (graph->closureNodes()[i] == port && i < captured.size()) {
            return cppIdentifier(camel::core::symbolText(captured[i]));
        }
    }
    return "arg";
}

std::string FunctionEmitter::cppType(const GCGraph *graph, gc_node_ref_t ref, const Type *type) {
    if (auto t = program_.values.type(type)) {
        return *t;
    }
    refuse(
        graph,
        ref,
        std::format(
            "{} uses a value of type '{}'; {}",
            describeFunction(graph),
            typeName(type),
            kTranslatedTypes));
}

std::string
FunctionEmitter::bridgeOperator(const GCGraph *graph, gc_node_ref_t ref, const std::string &uri) {
    auto [it, added] = program_.bridgedOperators.try_emplace(uri, std::string());
    if (added) {
        it->second = std::format("op_{}", cppIdentifier(uri));
    }
    if (program_.firstBridgedGraph == nullptr) {
        program_.firstBridgedGraph = graph;
        program_.firstBridgedNode  = ref;
    }
    return it->second;
}

std::string FunctionEmitter::signatureOf(const Member &m) const {
    std::string out =
        std::format("rt::TailBox<{}> {}([[maybe_unused]] rt::Depth depth", m.result, m.name);
    for (const Parameter &p : m.params) {
        out += std::format(", {} {}", p.type, group_.empty() ? p.local : p.name);
    }
    return out + ")";
}

std::vector<std::string> FunctionEmitter::declarations() const {
    std::vector<std::string> out;
    for (const Member &m : members_) {
        out.push_back(signatureOf(m) + ";");
    }
    if (!group_.empty()) {
        out.push_back(groupSignature() + ";");
    }
    return out;
}

std::string FunctionEmitter::groupSignature() const {
    std::string out = std::format(
        "rt::TailBox<{}> {}([[maybe_unused]] rt::Depth depth, int which",
        members_.front().result,
        group_);
    for (const Member &m : members_) {
        for (const Parameter &p : m.params) {
            out += std::format(", {} {}", p.type, p.local);
        }
    }
    return out + ")";
}

[[noreturn]] void
FunctionEmitter::refuse(const GCGraph *graph, gc_node_ref_t ref, std::string reason) const {
    throw Refusal{graph, ref, std::move(reason), false};
}

// ---- The body ----

Block FunctionEmitter::lowerMember(const Member &member) {
    current_ = &member;
    Frame top{member.graph, {}, {}, {}};
    for (const Parameter &p : member.params) {
        // A `var` parameter or a captured variable is the variable's cell.
        const bool cell = p.type.starts_with("rt::Cell<");
        top.values[p.port] =
            CppValue{p.local, false, cell ? CppValue::Cell::Shared : CppValue::Cell::None};
    }
    const auto plan = member.graph->execPlan();
    Block body =
        lowerSequence(top, plan->topo, resultOf(member.graph), Tail{Tail::Kind::Return, {}});
    current_ = nullptr;
    return body;
}

std::string FunctionEmitter::definition() {
    std::string out;
    if (group_.empty()) {
        const Member &m = members_.front();
        Block body      = lowerMember(m);
        out             = signatureOf(m) + " {\n";
        if (loops_) {
            // A call of the function itself in tail position jumps here (design principles
            // 3.6: a tail call does not make the stack grow).
            out += "    for (;;) {\n";
            printBlock(out, body, 2);
            out += "    }\n";
        } else {
            printBlock(out, body, 1);
        }
        out += "}\n";
        if (hasSlotEntry(m)) {
            out += "\n" + slotEntryDefinition(m);
        }
        return out;
    }

    // The functions of the group call each other in tail position: one loop runs them, `which`
    // saying whose body is running, and a tail call sets the callee's parameters and `which`.
    std::string names;
    for (const Member &m : members_) {
        names += (names.empty() ? "" : ", ") + m.name;
    }
    out += std::format(
        "// {} call each other in tail position: they run in one loop, so that those calls do\n"
        "// not make the stack grow (design principles 3.6).\n",
        names);
    out += groupSignature() + " {\n    for (;;) {\n        switch (which) {\n";
    for (const Member &m : members_) {
        Block body = lowerMember(m);
        out += std::format("        case {}: {{ // {}\n", m.index, m.name);
        printBlock(out, body, 3);
        out += "        }\n";
    }
    out += "        }\n    }\n}\n";
    for (const Member &m : members_) {
        std::string args = "depth, " + std::to_string(m.index);
        for (const Member &other : members_) {
            for (const Parameter &p : other.params) {
                args += ", " + (&other == &m ? p.name : std::string("{}"));
            }
        }
        out += std::format("\n{} {{\n    return {}({});\n}}\n", signatureOf(m), group_, args);
    }
    for (const Member &m : members_) {
        if (hasSlotEntry(m)) {
            out += "\n" + slotEntryDefinition(m);
        }
    }
    return out;
}

bool FunctionEmitter::hasSlotEntry(const Member &member) const {
    if (isEntryGraph(member.graph) || member.resultType == nullptr) {
        return false;
    }
    if (!isVoid(member.resultType) && !program_.values.slotConvertible(member.resultType)) {
        return false;
    }
    for (const Parameter &param : member.params) {
        if (param.valueType == nullptr || !program_.values.slotConvertible(param.valueType)) {
            return false;
        }
    }
    return true;
}

std::string FunctionEmitter::slotEntryDefinition(const Member &member) const {
    const std::string base = member.name + "_slot_entry";
    const auto taken       = [&](const std::string &candidate) {
        if (candidate == group_) {
            return true;
        }
        for (const auto &[graph, name] : program_.functionNames) {
            (void)graph;
            if (name == candidate) {
                return true;
            }
        }
        return false;
    };
    std::string entry;
    for (size_t suffix = 1;; ++suffix) {
        entry = suffix == 1 ? base : std::format("{}_{}", base, suffix);
        if (!taken(entry)) {
            break;
        }
    }

    std::string out = std::format(
        "// Slot-interface entry for the function value of {}: borrowed slots, owned result.\n"
        "inline slot_t {}(\n"
        "    [[maybe_unused]] const ::Function *self,\n"
        "    [[maybe_unused]] std::span<const slot_t> normal,\n"
        "    [[maybe_unused]] std::span<const slot_t> with, uint32_t depth,\n"
        "    [[maybe_unused]] ::camel::core::context::Context &ctx) {{\n",
        member.name,
        entry);
    size_t normalIndex   = 0;
    size_t withIndex     = 0;
    size_t captureIndex  = 0;
    std::string callArgs = "depth";
    for (size_t i = 0; i < member.params.size(); ++i) {
        const Parameter &param = member.params[i];
        std::string slot;
        if (i < member.normalCount) {
            slot = std::format("normal[{}]", normalIndex++);
        } else if (i < member.normalCount + member.withCount) {
            slot = std::format("with[{}]", withIndex++);
        } else {
            slot = std::format("self->tuple()->slotAt({})", captureIndex++);
        }
        const std::string local = std::format("arg_{}", i);
        if (program_.values.slotScalar(param.valueType)) {
            out += std::format(
                "    const auto {} = ::camel::core::rtdata::fromSlot<{}>({});\n",
                local,
                param.type,
                slot);
        } else {
            // A box passed in is borrowed: retain it for the unbox's own release, so the caller
            // keeps its holder.
            out += std::format(
                "    auto *{0}_box = ::camel::core::rtdata::fromSlot<::camel::core::rtdata::Object "
                "*>({1});\n"
                "    if ({0}_box != nullptr) {{\n"
                "        {0}_box->retainCount();\n"
                "    }}\n"
                "    const auto {0} = rt::heap::unbox<{2}>({0}_box);\n",
                local,
                slot,
                param.type);
        }
        callArgs += ", " + local;
    }
    if (isVoid(member.resultType)) {
        out += std::format(
            "    rt::tailRun({}({}));\n    return ::NullSlot;\n",
            member.name,
            callArgs);
    } else if (program_.values.slotScalar(member.resultType)) {
        out += std::format(
            "    const auto result = rt::tailRun({}({}));\n"
            "    return ::camel::core::rtdata::toSlot(result);\n",
            member.name,
            callArgs);
    } else {
        out += std::format(
            "    const auto result = rt::tailRun({}({}));\n"
            "    return ::camel::core::rtdata::toSlot(rt::heap::box<{}>(result, "
            "::camel::core::mm::autoSpace()));\n",
            member.name,
            callArgs,
            member.result);
    }
    out += "}\n";
    out += std::format(
        "static_assert(std::is_same_v<decltype(&{}), ::NativeFunctionEntry>, "
        "\"a generated slot entry must have the native target ABI\");\n\n",
        entry);
    return out;
}

size_t FunctionEmitter::liveUses(const GCGraph *graph, gc_node_ref_t ref) {
    auto &table = uses_[graph];
    if (table.empty()) {
        auto &order = orders_[graph];
        if (order.empty()) {
            const auto plan = graph->execPlan();
            order           = plan->topo;
        }
        std::unordered_set<gc_node_ref_t> live(order.begin(), order.end());
        for (gc_node_ref_t n : order) {
            size_t count                        = 0;
            const camel::graph::GraphView &view = graph->view();
            for (const auto users :
                 {view.users(n, PortGroup::Normal), view.users(n, PortGroup::Context)}) {
                for (gc_node_ref_t user : users) {
                    count += live.contains(user) ? 1 : 0;
                }
            }
            table[n] = count;
        }
        table.emplace(kInvalidNodeRef, 0); // so that an empty graph is not computed twice
    }
    auto it = table.find(ref);
    return it == table.end() ? 0 : it->second;
}

bool FunctionEmitter::nothingAfter(
    const Frame &frame, const std::vector<gc_node_ref_t> &order, size_t at) const {
    for (size_t i = at + 1; i < order.size(); ++i) {
        if (frame.consumed.contains(order[i])) {
            continue;
        }
        // A value, a port and a gate do no work of their own, so none of them is the last thing
        // this sequence has to lower (`camel/execute/node_step.h`); any other kind is.
        if (!camel::execute::nodeStepFactsOf(frame.graph->node(order[i])->kind).isStep) {
            continue;
        }
        return false;
    }
    return true;
}

Block FunctionEmitter::lowerSequence(
    Frame &frame, const std::vector<gc_node_ref_t> &order, gc_node_ref_t result, Tail tail) {
    frame.results.insert(result);
    Block out = lowerSequenceBody(frame, order, result, tail);
    frame.results.erase(frame.results.find(result));
    return out;
}

Block FunctionEmitter::lowerSequenceBody(
    Frame &frame, const std::vector<gc_node_ref_t> &order, gc_node_ref_t result, Tail tail) {
    Block out;
    bool done = false;
    // What a loop of this sequence owns is lowered with the loop: the nodes of its regions, the
    // ports of the regions and the port that counts its rounds.
    std::unordered_set<gc_node_ref_t> ownedByLoops;
    for (gc_node_ref_t loop : order) {
        if (frame.graph->view().kindOf(loop) != camel::graph::NodeKind::Loop) {
            continue;
        }
        const camel::runtime::ControlRegions regions(*frame.graph);
        const auto parts = regions.loopPartsOf(loop);
        for (gc_node_ref_t n : order) {
            for (uint32_t part : parts) {
                if (part != 0 && regions.within(regions.controlOf(n), part)) {
                    ownedByLoops.insert(n);
                }
            }
        }
        for (uint32_t part : parts) {
            if (part != 0) {
                for (gc_node_ref_t port : frame.graph->view().regionParameters(part)) {
                    ownedByLoops.insert(port);
                }
            }
        }
        ownedByLoops.insert(frame.graph->view().inputs(loop, PortGroup::Context).back());
        if (frame.graph->view().loopFormOf(loop).iterableForm ==
            camel::core::LoopIterableForm::Interval) {
            // The pair of the interval's two bounds is the loop's sequence (design principles
            // 6.2, LoopIterableForm::Interval): it is written out with the loop, as the array of
            // the interval, not where it stands.
            ownedByLoops.insert(frame.graph->view().inputs(loop, PortGroup::Normal).front());
        }
    }
    // The same for an EACH: its body, its condition and the ports of both.
    for (gc_node_ref_t each : order) {
        if (frame.graph->view().kindOf(each) != camel::graph::NodeKind::Each) {
            continue;
        }
        const camel::runtime::ControlRegions regions(*frame.graph);
        for (uint32_t part : {regions.eachCondOf(each), regions.eachBodyOf(each)}) {
            if (part == 0) {
                continue;
            }
            for (gc_node_ref_t n : order) {
                if (regions.within(regions.controlOf(n), part)) {
                    ownedByLoops.insert(n);
                }
            }
            for (gc_node_ref_t port : frame.graph->view().regionParameters(part)) {
                ownedByLoops.insert(port);
            }
        }
        ownedByLoops.insert(frame.graph->view().inputs(each, PortGroup::Context).back());
    }
    // The same for a JOIN: the nodes of its segments and the port gates a segment hands its
    // terminal through are lowered with it, in the order the segments run (`lowerJoin`).
    for (gc_node_ref_t join : order) {
        if (frame.graph->view().kindOf(join) != camel::graph::NodeKind::Join) {
            continue;
        }
        const camel::runtime::ControlRegions regions(*frame.graph);
        for (uint32_t segment : frame.graph->view().regionsOwnedBy(join)) {
            for (gc_node_ref_t n : order) {
                if (regions.within(regions.controlOf(n), segment)) {
                    ownedByLoops.insert(n);
                }
            }
        }
    }
    const auto graphPlan = frame.graph->execPlan();
    for (size_t i = 0; i < order.size(); ++i) {
        const gc_node_ref_t ref = order[i];
        if (frame.consumed.contains(ref) || ownedByLoops.contains(ref)) {
            continue;
        }
        if (done) {
            // The sequence has ended (a tail call, a branch that returns), and only nodes that
            // write nothing can follow (nothingAfter). They still give values: an arm laid out
            // after another one reads the gates the order put at the end of the other. A gate
            // of the value that ended the sequence (a tail call has none) gives nothing.
            const camel::graph::NodeKind kind = frame.graph->view().kindOf(ref);
            const bool forwards               = kind == camel::graph::NodeKind::Gate;
            // A removed place is not a Data record, and the view answers Data for it; the
            // conjunction keeps it out of `valueOnly`, which is what the kind column said.
            const bool valueOnly =
                forwards ||
                (frame.graph->view().contains(ref) && kind == camel::graph::NodeKind::Data) ||
                kind == camel::graph::NodeKind::Port;
            const auto inputs = frame.graph->view().inputs(ref, PortGroup::Normal);
            if (valueOnly &&
                (!forwards || (!inputs.empty() && frame.values.contains(inputs.front())))) {
                lowerNode(frame, ref, out, false, Tail{});
            }
            continue;
        }
        if (frame.graph->view().kindOf(ref) == camel::graph::NodeKind::Pick) {
            // The branch is the sequence's last word when its merge gives the result and only
            // order follows it: its arms then end with what the sequence would end with.
            // The branch is in the order twice, where its arm is chosen and where the arms meet;
            // the merge is the last of the two.
            const gc_node_ref_t join = frame.graph->view().branchValueOf(ref);
            const auto lastAt        = std::find(order.rbegin(), order.rend(), join);
            const auto at = lastAt == order.rend() ? order.end() : std::prev(lastAt.base());
            const bool joinIsTail =
                join == result && tail.kind != Tail::Kind::Discard && at != order.end() &&
                nothingAfter(frame, order, static_cast<size_t>(at - order.begin()));
            done = lowerBranch(frame, ref, order, out, joinIsTail, tail);
            continue;
        }
        if (frame.graph->view().kindOf(ref) == camel::graph::NodeKind::Loop) {
            lowerLoop(frame, ref, order, out);
            continue;
        }
        if (frame.graph->view().kindOf(ref) == camel::graph::NodeKind::Each) {
            lowerEach(frame, ref, order, out);
            continue;
        }
        if (frame.graph->view().kindOf(ref) == camel::graph::NodeKind::Join) {
            lowerJoin(frame, ref, order, out);
            continue;
        }
        const bool isTailResult = ref == result && tail.kind != Tail::Kind::Discard &&
                                  nothingAfter(frame, order, i) && !isEntryGraph(frame.graph) &&
                                  graphPlan->isTailCall(ref);
        done = lowerNode(frame, ref, out, isTailResult, tail);
    }
    if (done) {
        return out;
    }

    const bool hasValue =
        result != kInvalidNodeRef && isValueType(frame.graph->node(result)->dataType());
    switch (tail.kind) {
    case Tail::Kind::Return:
        // A function declared to return nothing ends with `return;` whatever its last value
        // (`return println(...)` in a `void` function gives the string println gives). Every
        // generated function gives its activation's value back as a trampoline step.
        if (isVoid(current_->graph->view().funcType()->loweredExitType())) {
            out.push_back(Stmt::line("return rt::tailValue();"));
            break;
        }
        if (endsFlow(frame.graph->node(result)->dataType())) {
            // The value's type is `never`: its call was emitted as a statement (bind), it throws
            // and does not come back, and there is nothing to return. The compiler is told the
            // line after it is unreachable rather than reading a `return` of no value.
            out.push_back(Stmt::line("__builtin_unreachable();"));
            break;
        }
        out.push_back(
            Stmt::line(
                hasValue ? std::format(
                               "return rt::tailValue<{}>({});",
                               current_->result,
                               withoutParentheses(valueOf(frame, result).text))
                         : std::string("return rt::tailValue();")));
        break;
    case Tail::Kind::Assign:
        if (hasValue) {
            out.push_back(
                Stmt::line(
                    std::format(
                        "{} = {};",
                        tail.variable,
                        withoutParentheses(valueOf(frame, result).text))));
        }
        break;
    case Tail::Kind::Discard:
        break;
    }
    return out;
}

const CppValue &FunctionEmitter::valueOf(Frame &frame, gc_node_ref_t ref) {
    auto it = frame.values.find(ref);
    if (it == frame.values.end()) {
        refuse(
            frame.graph,
            ref,
            std::format(
                "{} uses a value std::cpp has not computed at that point (node {} of graph "
                "'{}', of kind {}); this is an error of the translation",
                describeFunction(frame.graph),
                ref,
                frame.graph->name(),
                static_cast<int>(frame.graph->node(ref)->kind)));
    }
    return it->second;
}

void FunctionEmitter::bind(
    Frame &frame, gc_node_ref_t ref, std::string expr, bool inlinable, Block &out,
    const std::string &hint) {
    const Type *type  = frame.graph->node(ref)->dataType();
    const size_t uses = liveUses(frame.graph, ref) + frame.results.count(ref);
    if (!isValueType(type) || uses == 0) {
        // Only its effect matters. A pure expression nothing uses has none: it is left out. A
        // `never` value is only its effect: it has no C++ value to bind, and the call ends the
        // flow instead of producing one.
        if (!inlinable) {
            out.push_back(Stmt::line(expr + ";"));
        }
        frame.values[ref] = CppValue{"", false};
        return;
    }
    if (inlinable && uses == 1) {
        frame.values[ref] = CppValue{std::move(expr), false};
        return;
    }
    const std::string name =
        locals_.unique(std::format("v{}_{}", nextValue_++, cppIdentifier(hint)));
    out.push_back(
        Stmt::line(
            std::format(
                "const {} {} = {};",
                cppType(frame.graph, ref, type),
                name,
                withoutParentheses(expr))));
    frame.values[ref] = CppValue{name, false};
}

bool FunctionEmitter::lowerNode(
    Frame &frame, gc_node_ref_t ref, Block &out, bool isTailResult, const Tail &tail) {
    const auto *g    = frame.graph;
    const auto *node = g->node(ref);
    // The four shaped operators lower from the operation their node names, not from a node kind
    // this emitter reads (plan 2.3, camel/execute/shaped_operators.h): a graph may carry the kinds
    // still, and the `:op/cast`, `:op/copy`, `:op/fill` and `:op/access[_key]` calls the front end
    // now builds name an operator whose record states which of the four it is. Each lowering reads
    // the parameters from the writing it has.
    if (g->view().kindOf(ref) == camel::graph::NodeKind::Bind) {
        lowerBind(frame, ref, out);
        return false;
    }
    const auto shape = g->view().kindOf(ref) == camel::graph::NodeKind::Oper
                           ? camel::runtime::shapeOfOperator(operatorId(g, ref))
                           : camel::execute::OperShape::None;
    if (shape == camel::execute::OperShape::LengthOnly) {
        const auto inputs = g->view().inputs(ref, PortGroup::Normal);
        if (inputs.size() == 1) {
            if (const auto at = frame.collectionLengths.find(inputs.front());
                at != frame.collectionLengths.end()) {
                bind(frame, ref, at->second, true, out, "length");
                return false;
            }
        }
    }
    switch (shape) {
    case camel::execute::OperShape::Conversion:
    case camel::execute::OperShape::Entering:
        // Two shapes, one lowering -- and two labels, not a family: a cast is interpreted against
        // the safety table of its pair and an entering cannot fail, so the record states two
        // shapes; the emitted code takes one operand as the node's type either way. A refinement
        // (`Refining`) is deliberately not here: it keeps the generic operator path it has today,
        // and the one thing it adds to a cast -- the extent check -- is the type layer's, not this
        // emitter's.
        lowerCast(frame, ref, out);
        return false;
    case camel::execute::OperShape::Clone:
        lowerCopyValue(frame, ref);
        return false;
    case camel::execute::OperShape::Construction:
        lowerFill(frame, ref, out);
        return false;
    case camel::execute::OperShape::Access:
        lowerAccess(frame, ref);
        return false;
    case camel::execute::OperShape::Refining:
    case camel::execute::OperShape::LastElement:
    case camel::execute::OperShape::LengthOnly:
    case camel::execute::OperShape::Emptiness:
    case camel::execute::OperShape::None:
        break;
    }

    // The refusal below is asked about the record, not the view: a removed place and a number no
    // live build writes are both folded to `Data` by the view, which this lowering would read as a
    // constant, while the `default:` arm refused them. So the record is asked whether it holds one
    // of the ten live kinds; the dispatch itself is the view's.
    const auto refuseUncarried = [&](const char *construct) {
        refuse(
            g,
            ref,
            std::format(
                "{} contains {}{}, which std::cpp does not translate yet",
                describeFunction(g),
                construct,
                node->dataType() ? std::format(" (of type '{}')", typeName(node->dataType()))
                                 : std::string()));
    };
    if (camel::graph::liveKindName(node->kind).empty()) {
        refuseUncarried("a read through a reference");
    }
    switch (g->view().kindOf(ref)) {
    case camel::graph::NodeKind::Data: {
        const Type *type = node->dataType();
        std::optional<std::string> text;
        if (auto *function = functionConstantOf(g, ref)) {
            text = functionValue(function, {});
            // A named function used as a value is kept too: a call spells the function type of
            // the position, and a `void` one drops the result the function gives.
            frame.closures[ref] = {function, {}};
        } else if (onlyTemplate(g, ref)) {
            // The template of constructions (FILL): they read its constant elements themselves, so
            // the template's own constant is never named by the generated code and is not hoisted.
            frame.values[ref] = CppValue{"", false};
            return false;
        } else if (onlyTranslationTime(g, ref)) {
            // Its users read it while translating (a field name, a fail's kind, a constant target
            // shape), so the generated code never names it and it is not hoisted.
            frame.values[ref] = CppValue{"", false};
            return false;
        } else {
            text = program_.values.constant(g->staticArea()->get<slot_t>(-node->dataIndex), type);
        }
        if (!text) {
            // A function used as a value is reported where it is used (its constant carries
            // the position of the function's definition).
            gc_node_ref_t at = ref;
            if (type->code() == camel::core::type::TypeCode::Function) {
                const camel::graph::GraphView &view = g->view();
                for (const auto users :
                     {view.users(ref, PortGroup::Context), view.users(ref, PortGroup::Normal)}) {
                    if (!users.empty()) {
                        at = users.front();
                        break;
                    }
                }
            }
            refuse(
                g,
                at,
                std::format(
                    "{} uses a constant of type '{}', which has no C++ literal; {}",
                    describeFunction(g),
                    typeName(type),
                    kTranslatedTypes));
        }
        const bool numeric = type->code() == camel::core::type::TypeCode::Int64 ||
                             type->code() == camel::core::type::TypeCode::Int32;
        frame.values[ref] =
            CppValue{*text, numeric && text->find_first_not_of("-0123456789") == std::string::npos};
        return false;
    }
    case camel::graph::NodeKind::Port:
        if (!frame.values.contains(ref)) {
            refuse(g, ref, std::format("a port of {} has no value", describeFunction(g)));
        }
        return false;
    case camel::graph::NodeKind::Gate: {
        // A GATE passes its value on once what it waits for has run.
        const auto inputs = g->view().inputs(ref, PortGroup::Normal);
        if (!inputs.empty()) {
            frame.values[ref] = valueOf(frame, inputs.front());
        }
        return false;
    }
    case camel::graph::NodeKind::Call:
        return lowerCallValue(frame, ref, out, isTailResult, tail);
    case camel::graph::NodeKind::Oper:
        lowerOperator(frame, ref, out);
        return false;
    case camel::graph::NodeKind::Func: {
        bool handled = false;
        lowerCall(frame, ref, out, isTailResult, tail, handled);
        return handled;
    }
    case camel::graph::NodeKind::Pick:
        return lowerBranch(frame, ref, {}, out, false, tail);
    case camel::graph::NodeKind::Bind:
        refuseUncarried("a function bound to its 'with' arguments");
    case camel::graph::NodeKind::Loop:
    case camel::graph::NodeKind::Each:
        refuseUncarried("a read through a reference");
    case camel::graph::NodeKind::Join:
        refuseUncarried(
            "a join of sequences (a JOIN: several sequences joined into one, as `...` "
            "over them makes)");
    }
    // Every arm above returns or refuses, and the refusal throws; this line is here so the
    // compiler sees the function cannot fall out of the switch (the lambda's `throw` is not
    // enough for `-Wreturn-type` to know it).
    return false;
}

void FunctionEmitter::lowerCall(
    Frame &frame, gc_node_ref_t ref, Block &out, bool isTailResult, const Tail &tail,
    bool &handled) {
    const auto *g = frame.graph;
    auto *callee  = program_.program->calleeOf(program_.program->enclosingTable(*g), *g, ref);
    if (callee == nullptr) {
        refuse(g, ref, std::format("a call in {} has no callee", describeFunction(g)));
    }
    auto name = program_.functionNames.find(callee);
    if (name == program_.functionNames.end()) {
        refuse(
            g,
            ref,
            std::format(
                "{} calls {}, which std::cpp did not translate",
                describeFunction(g),
                describeFunction(callee)));
    }
    std::vector<std::string> args;
    // The type each argument fills, in the order a direct call lists them: the normal ports' types,
    // then the `with` ports' -- the ports, and not the callee's declared parameter list
    // (`funcType()`), because those two disagree exactly where a writer using the declared list
    // would be wrong.
    //
    // A specialization that binds a value erases the formal from the copy and drops the argument
    // from the call, and the copy's declared parameter list keeps the erased position: it is
    // renumbered in its resource clause only, and its parameter list is copied as it stands
    // (`renumberClauseAfterBindings` + `setRenumberedClause`, src/kernel/runtime/draft_inline.cpp:
    // the shape a caller matches arguments against is the ports). Read positionally against that
    // list, every argument after the bound one was spelled with its predecessor's type: in the E9
    // program of seed 70 the second closure of `f1(false, g, h)` came out as
    // `rt::Fn<int64_t(double)>` where the definition takes `rt::Fn<bool(rt::Str, int64_t)>`, and
    // clang refused the program with "no matching function for call to 'f1'" (cell
    // `p03_+specialize|std::cpp`). The parameter list of the definition itself is built from these
    // same ports' types (`collectParameters`), so a call that matches the ports matches the
    // definition by construction; a callee whose type and ports agree is unaffected.
    std::vector<const Type *> parameters;
    for (const auto ports :
         {callee->view().ports(PortGroup::Normal), callee->view().ports(PortGroup::Context)}) {
        for (gc_node_ref_t port : ports) {
            const auto *node = callee->node(port);
            parameters.push_back(node != nullptr ? node->dataType() : nullptr);
        }
    }
    size_t argument = 0;
    for (const auto inputs :
         {g->view().inputs(ref, PortGroup::Normal), g->view().inputs(ref, PortGroup::Context)}) {
        for (gc_node_ref_t input : inputs) {
            const Type *parameter = argument < parameters.size() ? parameters[argument] : nullptr;
            std::string text;
            // A function value spells the function type of the position it fills: the lambda's
            // own result is dropped where that type is `void`.
            if (parameter != nullptr &&
                parameter->code() == camel::core::type::TypeCode::Function) {
                const auto closure = frame.closures.find(input);
                if (closure != frame.closures.end()) {
                    if (auto spelled = functionValue(
                            closure->second.first,
                            closure->second.second,
                            parameter)) {
                        text = std::move(*spelled);
                    }
                }
            }
            args.push_back(text.empty() ? valueOf(frame, input).text : std::move(text));
            ++argument;
        }
    }

    const Member *target = nullptr;
    for (const Member &m : members_) {
        target = m.graph == callee ? &m : target;
    }
    const bool boundary =
        callee->exitBehavior() == camel::runtime::GraphExitBehavior::FaultsBecomeErrors;
    if (isTailResult && tail.kind == Tail::Kind::Return && target != nullptr && !boundary) {
        // A tail call within this function (or its group): the arguments become the callee's
        // parameters and its body starts again. Each new value is computed before any
        // parameter changes.
        std::vector<std::pair<std::string, std::string>> changes; // parameter, new value
        std::vector<std::string> types;
        for (size_t i = 0; i < target->params.size() && i < args.size(); ++i) {
            const Parameter &p = target->params[i];
            if (args[i] != p.local) {
                changes.emplace_back(p.local, args[i]);
                types.push_back(p.type);
            }
        }
        // A parameter that gets a new value is dead once the new values are computed: the
        // one place they read it moves it, so an operator that gives a new array or string
        // (`acc->append<x>`, `acc + s`) finds it unshared and works in place (design note 5.2).
        // A parameter read in more than one of them, or one that keeps its value, is not moved.
        for (auto &[param, value] : changes) {
            std::string all;
            for (const auto &[other, expr] : changes) {
                all += expr + " ";
            }
            if (movedOnce(all, param) != all) {
                for (auto &[other, expr] : changes) {
                    expr = movedOnce(expr, param);
                }
            }
        }
        if (changes.size() == 1) {
            out.push_back(Stmt::line(std::format("{} = {};", changes[0].first, changes[0].second)));
        } else if (!changes.empty()) {
            Block assign;
            for (size_t i = 0; i < changes.size(); ++i) {
                assign.push_back(
                    Stmt::line(
                        std::format(
                            "{} next_{} = {};",
                            types[i],
                            changes[i].first,
                            changes[i].second)));
            }
            for (const auto &[param, value] : changes) {
                assign.push_back(Stmt::line(std::format("{} = std::move(next_{});", param, param)));
            }
            out.push_back(Stmt::scope(std::move(assign)));
        }
        if (!group_.empty() && target != current_) {
            out.push_back(Stmt::line(std::format("which = {};", target->index)));
        }
        out.push_back(Stmt::line("continue;"));
        loops_  = true;
        handled = true;
        return;
    }
    if (isTailResult && tail.kind == Tail::Kind::Return && !boundary) {
        // A function of another group (or a single function) can be the next activation too:
        // hand the call to the trampoline instead of making it. Its result has to be this
        // function's result, since the activation it replaces gives that result.
        const auto targetResult =
            callee->view().funcType() != nullptr
                ? program_.values.type(callee->view().funcType()->loweredExitType())
                : std::nullopt;
        if (targetResult && *targetResult == current_->result) {
            tailCallees_.insert(callee);
            std::string lambdaArgs;
            for (const std::string &a : args) {
                lambdaArgs += ", " + a;
            }
            out.push_back(
                Stmt::line(
                    std::format(
                        "return rt::tailCall<{}>([=]() -> rt::TailBox<{}> {{ return {}(depth{}); "
                        "}});",
                        current_->result,
                        current_->result,
                        name->second,
                        lambdaArgs)));
            handled = true;
            return;
        }
    }

    const auto payload = boundary ? attemptPayloadType(g, ref) : std::nullopt;
    std::string expr;
    if (payload) {
        // The callee's graph is a fault boundary (a `try` block's body): the call is made through
        // the runtime's marked call, which counts it, catches the faults the body raises and
        // gives the error value of the call's type (docs/design/targets/cpp.cn.md 6; hof.h).
        expr = std::format(
            "rt::attempt<{}>(depth, {}, [](rt::Depth inner, auto &&...a) -> rt::Fallible<{}> "
            "{{ return rt::tailRun({}(inner, std::forward<decltype(a)>(a)...)); }}",
            *payload,
            callSite(g, ref),
            *payload,
            name->second);
        for (const std::string &a : args) {
            expr += ", " + a;
        }
        expr += ")";
    } else {
        expr = std::format("rt::tailRun({}({}", name->second, callDepth(g, ref));
        for (const std::string &a : args) {
            expr += ", " + a;
        }
        expr += "))";
    }
    bind(
        frame,
        ref,
        std::move(expr),
        false,
        out,
        callee->name().substr(0, callee->name().find('$')));
}

namespace {

/// An OPER node of a frame, as the operator rules see it.
class NodeCall final : public OperatorCall {
  public:
    NodeCall(
        std::string uri, std::optional<camel::runtime::UpdateVerdict> reuse,
        std::vector<CppValue> norm, std::vector<CppValue> with, std::vector<const Type *> normTypes,
        std::vector<const Type *> withTypes, std::vector<bool> withConstant, const Type *result,
        std::function<std::string(RuntimeDiag, const std::vector<std::string> &)> site,
        std::function<std::string()> place, std::function<std::string()> bridgeOperator,
        std::function<std::string(const Type *)> cppType,
        std::function<std::string(size_t)> fieldName)
        : uri_(std::move(uri)), reuse_(std::move(reuse)), norm_(std::move(norm)),
          with_(std::move(with)), normTypes_(std::move(normTypes)),
          withTypes_(std::move(withTypes)), withConstant_(std::move(withConstant)), result_(result),
          site_(std::move(site)), place_(std::move(place)),
          bridgeOperator_(std::move(bridgeOperator)), cppType_(std::move(cppType)),
          fieldName_(std::move(fieldName)) {}

    std::string_view uri() const override { return uri_; }
    size_t normCount() const override { return norm_.size(); }
    size_t withCount() const override { return with_.size(); }
    const CppValue &norm(size_t i) const override { return norm_[i]; }
    const CppValue &with(size_t i) const override { return with_[i]; }
    const Type *normType(size_t i) const override { return normTypes_[i]; }
    const Type *withType(size_t i) const override { return withTypes_[i]; }
    bool withIsConstant(size_t i) const override { return withConstant_[i]; }
    const Type *resultType() const override { return result_; }
    std::string site(RuntimeDiag kind, const std::vector<std::string> &args) override {
        return site_(kind, args);
    }
    std::string place() override { return place_(); }
    std::string bridgeOperator() override { return bridgeOperator_(); }
    std::string cppType(const Type *type) const override { return cppType_(type); }
    std::string fieldName(size_t argIndex) override { return fieldName_(argIndex); }
    std::optional<camel::runtime::UpdateVerdict> reuseVerdict() const override { return reuse_; }

  private:
    std::string uri_;
    std::optional<camel::runtime::UpdateVerdict> reuse_;
    std::vector<CppValue> norm_, with_;
    std::vector<const Type *> normTypes_, withTypes_;
    std::vector<bool> withConstant_;
    const Type *result_;
    std::function<std::string(RuntimeDiag, const std::vector<std::string> &)> site_;
    std::function<std::string()> place_;
    std::function<std::string()> bridgeOperator_;
    std::function<std::string(const Type *)> cppType_;
    std::function<std::string(size_t)> fieldName_;
};

} // namespace

void FunctionEmitter::lowerOperator(Frame &frame, gc_node_ref_t ref, Block &out) {
    const auto *g         = frame.graph;
    const auto *node      = g->node(ref);
    const std::string uri = operatorUri(g, ref);
    if (!program_.values.type(node->dataType())) {
        refuse(
            g,
            ref,
            std::format(
                // What is missing here is a piece of this table, not a thing the target cannot
                // do: the sentence says so, and it says it with `yet` (design principles: a core
                // value type or a core operation is written by every back end, so its absence is
                // work not done -- only introspection of the runtime itself may be absent by
                // target, `std::mem::blocks()`).
                "the result of operator '{}' in {} has type '{}'; {} -- but not this one yet",
                uri,
                describeFunction(g),
                typeName(node->dataType()),
                kTranslatedTypes));
    }
    std::vector<CppValue> norm, with;
    std::vector<const Type *> normTypes, withTypes;
    auto collect = [&](std::span<const gc_node_ref_t> inputs,
                       std::vector<CppValue> &values,
                       std::vector<const Type *> &types) {
        for (gc_node_ref_t input : inputs) {
            const Type *type = g->node(input)->dataType();
            if (!program_.values.type(type)) {
                refuse(
                    g,
                    ref,
                    std::format(
                        "an argument of operator '{}' in {} has type '{}'; {}",
                        uri,
                        describeFunction(g),
                        typeName(type),
                        kTranslatedTypes));
            }
            values.push_back(valueOf(frame, input));
            types.push_back(type);
        }
    };
    collect(g->view().inputs(ref, PortGroup::Normal), norm, normTypes);
    collect(g->view().inputs(ref, PortGroup::Context), with, withTypes);
    // Which of the `with` arguments are constants of the program: a rule that would have to know
    // one at translation time (the shape a `tensor:reshape` rearranges to) can tell a written
    // shape from a computed one.
    std::vector<bool> withConstant;
    for (gc_node_ref_t input : g->view().inputs(ref, PortGroup::Context)) {
        // Only a record that really holds Data is a constant: the view folds a removed place to
        // Data, and calling that a constant would be a reading the kind column did not make.
        withConstant.push_back(
            g->view().contains(input) && g->view().kindOf(input) == camel::graph::NodeKind::Data);
    }
    // The arguments' nodes and the first argument's type, kept before they are moved into the
    // call a rule sees: a rule asks for a field name after that, and the field index is a node of
    // the graph (a constant), not a value of the arguments.
    const std::vector<gc_node_ref_t> normInputs(
        g->view().inputs(ref, PortGroup::Normal).begin(),
        g->view().inputs(ref, PortGroup::Normal).end());
    const Type *firstNormType = normTypes.empty() ? nullptr : normTypes.front();

    if (lowerHigherOrder(frame, ref, uri, out) || lowerFail(frame, ref, uri, out)) {
        return;
    }
    // The operator this node runs, as the plan names it, and the plan's answer for the node (the
    // reading's `UpdateVerdict`). The decision was made once, in the plan
    // (`planStorageReuse`, docs/design/values/semantics.cn.md 2); a back end that decided
    // again would be a second place, so this emitter asks for both answers instead: the form to
    // call (`ExecPlan::operatorUriFor`) and the verdict to hand the runtime entry. They read the
    // same `storageReuseAt`, so the call and the reading cannot name different answers for one
    // node.
    const OperatorRuleLookup lookup = operatorRuleOf(g, ref);
    const auto plan                 = g->execPlan();
    const std::optional<camel::runtime::UpdateVerdict> reuse =
        lookup.namesAnOperator ? updateVerdictOf(*plan, ref) : std::nullopt;
    const OperatorRule *rule = lookup.rule;
    // `std::mem::blocks()` reads the runtime's own block space, which is an introspection of this
    // runtime: a program std::cpp writes has no block space of the runtime at all, so on this
    // target the counters are not available. That is a boundary of the target, not a translation
    // still to be written, and the two are said differently.
    // `rand:uniform_array` and `rand:normal_array` draw from a key into a *shaped* array: the key
    // is a C++-side value (rt::randomStream has the same philox), so naming it is wrong -- the
    // value they build is a shaped array, and std::cpp writes none.
    if (uri == "rand:uniform_array" || uri == "rand:normal_array") {
        refuse(
            g,
            ref,
            std::format(
                "{} uses '{}' to fill a shaped array, and std::cpp writes no shaped array value: "
                "the "
                "pass has no tensor type, so the draw cannot be handed out",
                describeFunction(g),
                uri));
    }
    if (uri == "std:op/mem_blocks") {
        refuse(
            g,
            ref,
            std::format(
                "{} reads the block counters of the Camel runtime, and a program std::cpp writes "
                "has "
                "no runtime block space of its own: the counters are not available on this target",
                describeFunction(g)));
    }
    if (uri == camel::core::kMemCollectOperatorUri) {
        refuse(
            g,
            ref,
            std::format(
                "{} runs a collection of the Camel runtime's heap, and a program std::cpp writes "
                "has "
                "no runtime heap of its own: the collection is not available on this target",
                describeFunction(g)));
    }
    // `s[k]` with a struct on the left: the field the name denotes
    // (src/kernel/builtin/operators/ops.cpp, reachable through a declaration of the built-in
    // `:op/idx_str`, which is what the interpreter reads a field through). A record is a C++
    // aggregate -- there is no field table at run time -- so the name has to be one the writer
    // reads here: a field the struct has is that member, and a name it does not have is the
    // interpreter's own report, FieldNotFound, with the name in it. Which form the operator is
    // (`Record::subscript`) and what it is applied to say this: an index of a struct is the by-name
    // read, since the array form takes an array and the plain form resolves to it. No URI is
    // spelled here.
    if (camel::core::OperatorTable::instance().subscriptFormOf(operatorId(g, ref)) ==
            camel::ops::SubscriptForm::Index &&
        norm.size() == 2 && firstNormType != nullptr &&
        firstNormType->code() == camel::core::type::TypeCode::Struct &&
        firstNormType != camel::core::type::errorType()) {
        const auto *record = static_cast<const camel::core::type::StructType *>(firstNormType);
        const auto key     = stringConstantOf(g, normInputs[1]);
        if (!key) {
            refuse(
                g,
                ref,
                std::format(
                    "{} indexes a struct by a name the program computes, and a record is a C++ "
                    "aggregate with no field table to look that name up in",
                    describeFunction(g)));
        }
        for (size_t i = 0; i < record->size(); ++i) {
            if (record->fieldName(i) != *key) {
                continue;
            }
            bind(
                frame,
                ref,
                std::format("{}.{}", norm[0].text, program_.values.fieldName(firstNormType, i)),
                true,
                out,
                "field");
            return;
        }
        bind(
            frame,
            ref,
            std::format(
                "rt::fail({}, {})",
                program_.sites.siteFor(
                    g,
                    ref,
                    RuntimeDiag::FieldNotFound,
                    std::vector<std::string>{SiteTable::valueMark(0)}),
                cppStringLiteral(*key)),
            false,
            out,
            "field");
        return;
    }
    // `tensor:ones` and `tensor:zeros` are rules of the table now (operator_rules.cpp); a tensor
    // builder the table has no rule for is refused below like any other operator, on the type of
    // the value it takes or builds.
    // An operator whose implementation is a program of this context's block store is a block
    // (camel/runtime/block_programs.h). Its program was compiled for the run that made it and
    // lives in this context's store; the program std::cpp writes builds its own context from the
    // install and has no block of it, so the call would reach no kernel. Handing the call the
    // operator identity instead would not help -- the generated program has no entry to find it
    // in -- so the export is refused here, at the node, and the reason says what would have to
    // change for such a body to cross.
    if (program_.sites.context() != nullptr &&
        program_.sites.context()->blockPrograms().byUri(uri) != nullptr) {
        refuse(
            g,
            ref,
            std::format(
                "{} calls the block operator '{}', whose implementation is a program the run that "
                "compiled it holds: a program std::cpp writes builds its own context from the "
                "install and has no block in it, so the call would reach no kernel. Export the "
                "body as a function of the program instead",
                describeFunction(g),
                uri));
    }
    if (rule == nullptr) {
        for (const auto types : {&normTypes, &withTypes}) {
            for (const Type *t : *types) {
                if (!bridgeCarries(t)) {
                    refuse(
                        g,
                        ref,
                        std::format(
                            "{} uses the operator '{}' on a value of type '{}', which has no "
                            "translation in std::cpp yet",
                            describeFunction(g),
                            uri,
                            typeName(t)));
                }
            }
        }
        if (!bridgeCarries(node->dataType())) {
            refuse(
                g,
                ref,
                std::format(
                    "{} uses the operator '{}', whose result of type '{}' has no translation in "
                    "std::cpp yet",
                    describeFunction(g),
                    uri,
                    typeName(node->dataType())));
        }
        // No standalone translation: the operator of the runtime module runs through the
        // bridge (camel/standalone/bridge.h), and the program links the module and std archives
        // statically.
        const std::string accessor = bridgeOperator(g, ref, uri);
        auto values                = [&](const std::vector<CppValue> &args,
                                         const std::vector<const Type *> &types) {
            std::string out;
            for (size_t i = 0; i < args.size(); ++i) {
                const bool wide =
                    args[i].literal && types[i]->code() == camel::core::type::TypeCode::Int64;
                out += std::format(
                    "{}camel::standalone::bridge::arg({})",
                    i ? ", " : "",
                    wide ? std::format("int64_t{{{}}}", args[i].text) : args[i].text);
            }
            return "{" + out + "}";
        };
        std::string expr = std::format(
            "{}.call<{}>({}, {}, {})",
            accessor,
            *program_.values.type(node->dataType()),
            program_.sites.placeFor(g, ref),
            values(norm, normTypes),
            values(with, withTypes));
        bind(frame, ref, std::move(expr), false, out, operatorHint(uri));
        return;
    }
    NodeCall call(
        uri,
        reuse,
        std::move(norm),
        std::move(with),
        std::move(normTypes),
        std::move(withTypes),
        std::move(withConstant),
        node->dataType(),
        [&](RuntimeDiag kind, const std::vector<std::string> &args) {
            return program_.sites.siteFor(g, ref, kind, args);
        },
        [&]() { return program_.sites.placeFor(g, ref); },
        [&]() { return bridgeOperator(g, ref, uri); },
        [&](const Type *t) { return program_.values.type(t).value_or("void"); },
        [&](size_t argIndex) {
            // The field a store writes is an index the compiler put in a constant
            // (`:op/set_field`): the name is the struct type's, not the argument's text.
            if (argIndex >= normInputs.size() || firstNormType == nullptr) {
                return std::string();
            }
            const auto *index = g->node(normInputs[argIndex]);
            // A removed place is not a Data record, and the view answers Data for it; the
            // conjunction keeps that record out, as the kind column did.
            if (!(g->view().contains(normInputs[argIndex]) &&
                  g->view().kindOf(normInputs[argIndex]) == camel::graph::NodeKind::Data) ||
                index->dataType() == nullptr ||
                index->dataType()->code() != camel::core::type::TypeCode::Int64) {
                return std::string();
            }
            const int64_t field = camel::core::rtdata::fromSlot<int64_t>(
                g->staticArea()->get<slot_t>(-index->dataIndex));
            if (field < 0) {
                return std::string();
            }
            return program_.values.fieldName(firstNormType, static_cast<size_t>(field));
        });
    auto expr = rule->emit(call);
    if (!expr) {
        // The rule said no: name the operator *and* the values it was given, because what the
        // rule turns on is their types. A refusal that only says "on values" leaves the reader to
        // guess which shape the writer wanted -- the one thing the census sorts by.
        std::string types;
        std::string last;
        for (size_t i = 0; i < call.normCount(); ++i) {
            const Type *type = call.normType(i);
            if (type == nullptr) {
                continue;
            }
            std::string name = typeName(type);
            if (name == last) {
                continue; // the same type twice running: the shape is what the reader wants once
            }
            types += types.empty() ? "'" : " and '";
            types += name;
            types += "'";
            last = std::move(name);
        }
        refuse(
            g,
            ref,
            std::format(
                "{} uses the operator '{}' on values{}, and std::cpp does not translate "
                "this operator",
                describeFunction(g),
                uri,
                types.empty() ? std::string() : " of type " + types));
    }
    bind(frame, ref, std::move(*expr), rule->inlinable, out, operatorHint(uri));
}

// A space written as a tuple holding a stream (`take` and `first` walk one; a `zip` over streams,
// or a repetition over several sequences with a stream among them, makes one) is walked by members:
// its counted components are read by the round's own region at the round's number, each stream
// component is pulled through a consumption of its own, and the rounds end at the shortest counted
// component's count -- the space's upper bound -- or when a stream has nothing left
// (docs/reference/repetition.cn.md 2.2). The two questions below read the space's type, which is
// what says how each component is walked.
size_t FunctionEmitter::tupleSpacePulls(const Type *space) {
    using camel::core::type::TypeCode;
    if (space == nullptr || space->code() != TypeCode::Tuple) {
        return 0;
    }
    const auto *tuple = static_cast<const camel::core::type::TupleType *>(space);
    size_t streams    = 0;
    for (size_t i = 0; i < tuple->size(); ++i) {
        const Type *component = tuple->typeAt(i);
        if (component != nullptr && component->code() == TypeCode::Stream) {
            ++streams;
        }
    }
    return streams;
}

bool FunctionEmitter::tupleSpaceCounts(const Type *space) {
    using camel::core::type::TypeCode;
    if (space == nullptr || space->code() != TypeCode::Tuple) {
        return false;
    }
    const auto *tuple = static_cast<const camel::core::type::TupleType *>(space);
    for (size_t i = 0; i < tuple->size(); ++i) {
        const Type *component = tuple->typeAt(i);
        if (component != nullptr && component->code() != TypeCode::Stream) {
            return true;
        }
    }
    return false;
}

// What walking a space opens: the array the rounds read (an interval is written out as the array
// of its integers) or the stream value they open, and the index of the next round.
FunctionEmitter::Iteration FunctionEmitter::openIteration(
    Frame &frame, gc_node_ref_t owner, gc_node_ref_t iterable, bool interval,
    const std::vector<gc_node_ref_t> &bounds, gc_node_ref_t element, Block &out, bool lazy,
    gc_node_ref_t cap) {
    auto *g = frame.graph;
    Iteration iteration;
    iteration.array = locals_.unique(std::format("v{}_items", nextValue_++));
    iteration.index = locals_.unique(std::format("v{}_round", nextValue_++));
    const Type *space = g->node(iterable)->dataType();
    // A stream space (`T..`): the rounds pull an activity of the stream instead of reading an
    // array. The stream value is copied where the repetition stands -- the recipe, not a run of
    // it -- and one activity is opened on it: at the definition for a consumer, on the first pull
    // for a recipe that carries the space as its own loop state (`lazy`). A pull answers the next
    // element or nothing: the round that gets nothing stops there, and the repetition ends.
    if (asStreamType(space) != nullptr) {
        const std::string streamCpp = cppType(g, iterable, space);
        out.push_back(
            Stmt::line(
                std::format(
                    "const {} {} = {};",
                    streamCpp,
                    iteration.array,
                    withoutParentheses(valueOf(frame, iterable).text))));
        iteration.activity = locals_.unique(std::format("v{}_activity", nextValue_++));
        out.push_back(
            Stmt::line(
                std::format(
                    "{}::Activity {}{};",
                    streamCpp,
                    iteration.activity,
                    lazy ? std::string() : std::format(" = {}.open()", iteration.array))));
        out.push_back(Stmt::line(std::format("std::size_t {} = 0;", iteration.index)));
        return iteration;
    }
    // A space written as a tuple holding a stream: the space is the tuple itself, copied where the
    // repetition stands, and every stream component gets a consumption of its own -- opened at the
    // definition for a consumer, on its first pull for a recipe (`lazy`), as a stream space's is.
    // The counted components are the round's own region's reads at the round's number; the tuple
    // value holds each stream component, which the round pulls by its field.
    if (!interval && tupleSpacePulls(space) != 0) {
        const auto *spaceTuple     = static_cast<const camel::core::type::TupleType *>(space);
        const std::string spaceCpp = cppType(g, iterable, space);
        out.push_back(
            Stmt::line(
                std::format(
                    "const {} {} = {};",
                    spaceCpp,
                    iteration.array,
                    withoutParentheses(valueOf(frame, iterable).text))));
        iteration.tuple = true;
        for (size_t i = 0; i < spaceTuple->size(); ++i) {
            const Type *component = spaceTuple->typeAt(i);
            if (component == nullptr || component->code() != camel::core::type::TypeCode::Stream) {
                continue;
            }
            const std::string streamCpp = cppType(g, iterable, component);
            Iteration::Component part;
            part.elemCpp = cppType(
                g,
                iterable,
                static_cast<const camel::core::type::StreamType *>(component)->elemType());
            part.stream = locals_.unique(std::format("v{}_stream", nextValue_++));
            out.push_back(
                Stmt::line(
                    std::format(
                        "const {} {} = {}.{};",
                        streamCpp,
                        part.stream,
                        iteration.array,
                        program_.values.fieldName(space, i))));
            part.activity = locals_.unique(std::format("v{}_activity", nextValue_++));
            out.push_back(
                Stmt::line(
                    std::format(
                        "{}::Activity {}{};",
                        streamCpp,
                        part.activity,
                        lazy ? std::string() : std::format(" = {}.open()", part.stream))));
            iteration.components.push_back(std::move(part));
        }
        // The rounds' upper bound is the shortest counted component's count; a space of streams
        // only has none, and its rounds end when one of them does.
        if (cap != kInvalidNodeRef) {
            iteration.cap = locals_.unique(std::format("v{}_cap", nextValue_++));
            out.push_back(
                Stmt::line(
                    std::format(
                        "const int64_t {} = {};",
                        iteration.cap,
                        withoutParentheses(valueOf(frame, cap).text))));
        }
        out.push_back(Stmt::line(std::format("std::size_t {} = 0;", iteration.index)));
        return iteration;
    }
    // A tuple or struct space no stream is pulled from has no rounds to walk here: a counted tuple
    // is interval form (`builder_control.cpp`), and anything else is refused by name.
    if (!interval && space != nullptr &&
        (space->code() == camel::core::type::TypeCode::Tuple ||
         space->code() == camel::core::type::TypeCode::Struct)) {
        refuse(
            g,
            owner,
            std::format(
                "{} walks a space written as a tuple (the space of `take` or `first` over a "
                "stream, a `zip` over streams, or a repetition over several sequences at once "
                "with a stream among them) without a stream component, and std::cpp does not "
                "translate such a tuple space",
                describeFunction(g)));
    }
    // A `for` walks the first dimension (design principles 6.2): on a value of several the item
    // is a row, one dimension less (`rt::atRow`), and on a value of one it is the element. An
    // item is not that on an open rank -- a value that is an element at rank 1 and a row above
    // it has no one C++ type -- which is the reason the index rule of the table refuses the
    // same type (`:op/idx_arr`): the value the program holds is one type, and which it is is
    // not a decision a single call can hold.
    const auto *iterated = asArrayType(g->node(iterable)->dataType());
    if (iterated != nullptr && iterated->anyRank()) {
        refuse(
            g,
            owner,
            std::format(
                "{} walks a value whose rank is open: an item is an element on a value of one "
                "dimension and a row on a value of several, and no one C++ type holds both",
                describeFunction(g)));
    }
    if (interval) {
        // `for i in a..b`: the graph's sequence is the pair of the interval's two bounds
        // (design principles 6.2, LoopIterableForm::Interval). The C++ this exporter writes
        // has no loop driver of its own — it writes the loop out — so the interval becomes
        // the array of its integers here, with the array form the compiler builds
        // (`:range/ints`, rt::range). What the program computes is the same.
        //
        // The array's type is the element's in rt::Array, and not the type of the node that
        // holds the two bounds: that node's type is the pair, and a pair is written as a
        // struct when the program has one of the same shape (a value of two ints, say), so
        // asking for its C++ type asks for a `Tuple` there and writes an array into it.
        const std::string items =
            std::format("rt::Array<{}>", cppType(g, element, g->node(element)->dataType()));
        if (bounds.size() != 2) {
            refuse(
                g,
                owner,
                std::format("{} has an interval without its two bounds", describeFunction(g)));
        }
        const std::vector<std::string> marks{SiteTable::valueMark(0), SiteTable::valueMark(1)};
        out.push_back(
            Stmt::line(
                std::format(
                    "const {} {} = rt::range({}, {}, 1, {});",
                    items,
                    iteration.array,
                    withoutParentheses(valueOf(frame, bounds[0]).text),
                    withoutParentheses(valueOf(frame, bounds[1]).text),
                    program_.sites.siteFor(g, iterable, RuntimeDiag::InvalidArgument, marks))));
    } else {
        out.push_back(
            Stmt::line(
                std::format(
                    "const {} {} = {};",
                    cppType(g, iterable, g->node(iterable)->dataType()),
                    iteration.array,
                    withoutParentheses(valueOf(frame, iterable).text))));
    }
    out.push_back(Stmt::line(std::format("std::size_t {} = 0;", iteration.index)));
    return iteration;
}

// The start of a round: the round ends the repetition when the array is spent, else its element
// is bound and the index moves on.
void FunctionEmitter::bindRoundElement(
    Frame &frame, gc_node_ref_t iterable, const std::string &array, const std::string &index,
    gc_node_ref_t element, Block &round) {
    auto *g = frame.graph;
    // The item of a value of several dimensions is its row, one dimension less, which is what
    // the interpreter hands the body (design principles 6.2): `rt::atRow`, whose elements are
    // copied -- accepted, as the conversion at the bridge is -- so the body holds a value of
    // its own. The count of rounds is the first dimension then, not the element count: a value
    // of 3 rows of 2 elements has 3 items, not 6.
    const auto *iterated = asArrayType(g->node(iterable)->dataType());
    const bool rows      = iterated != nullptr && !iterated->anyRank() && iterated->rank() >= 2;
    round.push_back(
        Stmt::line(
            std::format(
                "if ({} >= {}{}) {{ break; }}",
                index,
                array,
                rows ? ".extent(0)" : ".size()")));
    const std::string name = locals_.unique(std::format("v{}_item", nextValue_++));
    round.push_back(
        Stmt::line(
            std::format(
                "const {} {} = {};",
                cppType(g, element, g->node(element)->dataType()),
                name,
                rows ? std::format(
                           "rt::atRow({}, {}, {})",
                           array,
                           index,
                           program_.sites.siteFor(g, iterable, RuntimeDiag::IndexOutOfRange, {}))
                     : std::format("{}[{}]", array, index))));
    round.push_back(Stmt::line(std::format("++{};", index)));
    frame.values[element] = CppValue{name, false};
}

// The start of a round of a stream space: the next element of the activity, or `stop` when the
// stream is spent, and the index moves on. A lazy activity is opened at this pull: it is the loop
// state a recipe keeps, opened when the consumer first asks and not before.
void FunctionEmitter::bindStreamElement(
    Frame &frame, const std::string &stream, const std::string &activity, const std::string &index,
    bool lazy, gc_node_ref_t element, const std::string &stop, Block &round) {
    auto *g = frame.graph;
    if (lazy) {
        round.push_back(
            Stmt::line(
                std::format("if ({}.isNull()) {{ {} = {}.open(); }}", activity, activity, stream)));
    }
    const std::string option = locals_.unique(std::format("v{}_option", nextValue_++));
    round.push_back(Stmt::line(std::format("auto {} = {}.next();", option, activity)));
    round.push_back(Stmt::line(std::format("if ({}.isNull()) {{ {} }}", option, stop)));
    const std::string name = locals_.unique(std::format("v{}_item", nextValue_++));
    round.push_back(
        Stmt::line(
            std::format(
                "const {} {} = {}.value();",
                cppType(g, element, g->node(element)->dataType()),
                name,
                option)));
    round.push_back(Stmt::line(std::format("++{};", index)));
    frame.values[element] = CppValue{name, false};
}

// The start of a round of a space written as a tuple holding a stream
// (docs/reference/repetition.cn.md 2.2): the rounds' upper bound -- the shortest counted
// component's count, when there is one -- is checked before any stream is pulled, then every
// stream component is pulled in
// the space's order, and a component with nothing left ends the repetition. The streams pulled
// before it were taken: that is the round the interpreter does not run, and the pulls it made
// before finding out are the same ones (loop_frame.h, pullTupleRound). A lazy activity is opened at
// this pull, which is the state a stream recipe carries.
std::vector<std::string> FunctionEmitter::bindTupleRound(
    Frame &frame, const Iteration &iteration, bool lazy, const std::string &stop, Block &round) {
    if (!iteration.cap.empty()) {
        round.push_back(
            Stmt::line(
                std::format(
                    "if ({} <= 0 || static_cast<int64_t>({}) >= {}) {{ {} }}",
                    iteration.cap,
                    iteration.index,
                    iteration.cap,
                    stop)));
    }
    std::vector<std::string> items;
    for (const Iteration::Component &component : iteration.components) {
        if (lazy) {
            round.push_back(
                Stmt::line(
                    std::format(
                        "if ({}.isNull()) {{ {} = {}.open(); }}",
                        component.activity,
                        component.activity,
                        component.stream)));
        }
        const std::string option = locals_.unique(std::format("v{}_option", nextValue_++));
        round.push_back(
            Stmt::line(std::format("auto {} = {}.next();", option, component.activity)));
        round.push_back(Stmt::line(std::format("if ({}.isNull()) {{ {} }}", option, stop)));
        const std::string name = locals_.unique(std::format("v{}_item", nextValue_++));
        round.push_back(
            Stmt::line(std::format("const {} {} = {}.value();", component.elemCpp, name, option)));
        items.push_back(name);
    }
    round.push_back(Stmt::line(std::format("++{};", iteration.index)));
    return items;
}

// An EACH, run in order: its rounds are the rounds of a loop that carries no state, and the value
// is the array of their results (`Position`, `Keep`, which leaves out the rounds whose condition
// did not hold, and `Arrived`, for which a sequential run's order is a legal arrival order). The
// order is one of the orders the node allows, so what the program computes is the same.
//
// A stream-valued EACH is a producer (docs/design/targets/cpp.cn.md 5: a repetition that delivers
// a stream is a resumable producer): the recipe is a lambda whose one pull runs one round and
// answers its element, so each activity opened on the stream runs the rounds from their start. An
// EACH whose space is a stream is a consumer: its rounds pull the activity instead of indexing an
// array; the condition, the body and the value are written as for an array.
void FunctionEmitter::lowerEach(
    Frame &frame, gc_node_ref_t each, const std::vector<gc_node_ref_t> &order, Block &out) {
    auto *g = frame.graph;
    const camel::runtime::ControlRegions regions(*g);
    const uint32_t condRegion = regions.eachCondOf(each);
    const uint32_t bodyRegion = regions.eachBodyOf(each);
    const auto norm           = g->view().inputs(each, PortGroup::Normal);
    const auto results        = g->view().inputs(each, PortGroup::Context);
    const bool hasCond        = condRegion != 0;
    if (bodyRegion == 0 || norm.empty() || results.size() != (hasCond ? 3u : 2u)) {
        refuse(g, each, std::format("an EACH of {} is malformed", describeFunction(g)));
    }
    const gc_node_ref_t bodyResult = results[0];
    const gc_node_ref_t condResult = hasCond ? results[1] : kInvalidNodeRef;
    const auto form                = g->eachBodyOf(each);
    const bool interval            = form.spaceForm == 1;
    const gc_node_ref_t element    = g->view().regionParameters(bodyRegion).front();

    const Type *valueType      = g->node(each)->dataType();
    const auto *streamValue    = asStreamType(valueType);
    const bool producesAStream = streamValue != nullptr;
    std::vector<gc_node_ref_t> bounds;
    if (interval && norm.size() >= 3) {
        bounds = {norm[1], norm[2]};
    }
    // A space written as a tuple holding a stream links the shortest counted component's count as
    // its second normal input (`builder_control.cpp`); a space of streams only has none.
    const Type *spaceType  = norm.empty() ? nullptr : g->node(norm.front())->dataType();
    const bool pulledTuple = !interval && tupleSpacePulls(spaceType) != 0;
    const bool cappedTuple = pulledTuple && tupleSpaceCounts(spaceType);
    if (cappedTuple && norm.size() < 2) {
        refuse(g, each, std::format("an EACH of {} is malformed", describeFunction(g)));
    }
    const Iteration iteration = openIteration(
        frame,
        each,
        norm.front(),
        interval,
        bounds,
        element,
        out,
        producesAStream,
        cappedTuple ? norm[1] : kInvalidNodeRef);
    const bool streamSpace = !iteration.activity.empty();
    const std::string elementCpp =
        producesAStream ? cppType(g, each, streamValue->elemType()) : std::string();
    // The terminal the recipe leaves where its run ends (`stream.h`; docs/reference/streams.cn.md
    // 3.7): the space's own, as the builder states it (builder_control.cpp, terminalOfSpace) -- a
    // stream space's terminal, the tuple of a tuple space's components' terminals with `()` for a
    // counted component, and `()` for a counted space. A type that states `()` ends with `()`
    // whether or not the producer left one; a type that states no terminal writes none, and a
    // reader whose type states one where the run left none faults at the read (`rt::ending`).
    const Type *endingType = producesAStream ? streamValue->terminalType() : nullptr;
    const std::string endingName =
        producesAStream ? locals_.unique(std::format("v{}_ending", nextValue_++)) : std::string();
    std::string endingWrite;
    if (producesAStream && endingType != nullptr) {
        const std::string endingCpp = cppType(g, each, endingType);
        if (iteration.tuple) {
            const auto *spaceTuple = static_cast<const camel::core::type::TupleType *>(spaceType);
            const std::string terminal = locals_.unique(std::format("v{}_terminal", nextValue_++));
            const std::string complete = locals_.unique(std::format("v{}_ended", nextValue_++));
            endingWrite = std::format("{} {}{{}}; bool {} = true;", endingCpp, terminal, complete);
            size_t c    = 0;
            for (size_t i = 0; i < spaceTuple->size(); ++i) {
                const Type *field       = spaceTuple->typeAt(i);
                const std::string &name = program_.values.fieldName(endingType, i);
                const auto *fieldStream = field != nullptr ? asStreamType(field) : nullptr;
                // A counted component hands the empty tuple (`terminalOfSpace`).
                const Type *fieldTerminal  = fieldStream != nullptr
                                                 ? fieldStream->terminalType()
                                                 : camel::core::type::TupleType::create();
                const std::string fieldCpp = cppType(g, each, fieldTerminal);
                if (fieldStream == nullptr) {
                    endingWrite += std::format(" {}.{} = {}{{}};", terminal, name, fieldCpp);
                    continue;
                }
                const std::string &act = iteration.components[c++].activity;
                if (isEmptyTupleType(fieldTerminal)) {
                    endingWrite += std::format(" {}.{} = {}{{}};", terminal, name, fieldCpp);
                } else {
                    endingWrite += std::format(
                        " if ({}.terminal().has()) {{ {}.{} = {}.terminal().take<{}>(); }} else {{ "
                        "{} = false; }}",
                        act,
                        terminal,
                        name,
                        act,
                        fieldCpp,
                        complete);
                }
            }
            endingWrite += std::format(
                " if ({}) {{ {} = rt::Ending::of({}); }}",
                complete,
                endingName,
                terminal);
        } else if (streamSpace) {
            if (isEmptyTupleType(endingType)) {
                endingWrite = std::format("{} = rt::Ending::of({}{{}});", endingName, endingCpp);
            } else {
                endingWrite = std::format(
                    "if ({}.terminal().has()) {{ {} = rt::Ending::of({}.terminal().take<{}>()); }}",
                    iteration.activity,
                    endingName,
                    iteration.activity,
                    endingCpp);
            }
        } else if (isEmptyTupleType(endingType)) {
            // A counted space ends with the empty tuple.
            endingWrite = std::format("{} = rt::Ending::of({}{{}});", endingName, endingCpp);
        }
    }
    // A round of a recipe that has nothing more to hand out leaves the space's terminal and
    // answers an empty element; a round of a consumer leaves the loop.
    const std::string emptyAnswer =
        producesAStream ? endingWrite + std::format(" return rt::Opt<{}>{{}};", elementCpp)
                        : std::string("break;");

    // What the rounds build up: the array of their results (a recipe answers one element per pull
    // and keeps no array).
    const std::string value =
        producesAStream ? std::string() : locals_.unique(std::format("v{}_each", nextValue_++));
    if (!producesAStream) {
        out.push_back(Stmt::line(std::format("{} {};", cppType(g, each, valueType), value)));
    }

    const auto nodesIn = [&](uint32_t part) {
        std::vector<gc_node_ref_t> nodes;
        for (gc_node_ref_t n : order) {
            if (part != 0 && !frame.consumed.contains(n) &&
                regions.within(regions.controlOf(n), part)) {
                nodes.push_back(n);
            }
        }
        return nodes;
    };
    const std::vector<gc_node_ref_t> condNodes = nodesIn(condRegion);
    const std::vector<gc_node_ref_t> bodyNodes = nodesIn(bodyRegion);

    Block round;
    std::vector<std::string> tupleItems;
    if (iteration.tuple) {
        tupleItems = bindTupleRound(frame, iteration, producesAStream, emptyAnswer, round);
    } else if (streamSpace) {
        bindStreamElement(
            frame,
            iteration.array,
            iteration.activity,
            iteration.index,
            producesAStream,
            element,
            emptyAnswer,
            round);
    } else {
        bindRoundElement(frame, norm.front(), iteration.array, iteration.index, element, round);
    }
    // The ports of the condition and of the body hold the round's element and, when one is written,
    // its number (the index moved on already, so the round's own number is one less). A space
    // written as a tuple holding a stream hands the round's number twice -- the round's position
    // and the index the plan names beside it -- then one element per stream component, in the
    // space's order.
    const std::string number      = std::format("static_cast<int64_t>({} - 1)", iteration.index);
    const std::string elementName = iteration.tuple ? number : frame.values.at(element).text;
    const auto give               = [&](uint32_t region) {
        const auto parameters = g->view().regionParameters(region);
        if (iteration.tuple) {
            if (parameters.size() != 2 + tupleItems.size()) {
                refuse(g, each, std::format("an EACH of {} is malformed", describeFunction(g)));
            }
            frame.values[parameters[0]] = CppValue{number, false};
            frame.values[parameters[1]] = CppValue{number, false};
            for (size_t i = 0; i < tupleItems.size(); ++i) {
                frame.values[parameters[2 + i]] = CppValue{tupleItems[i], false};
            }
            return;
        }
        for (size_t at = 0; at < parameters.size(); ++at) {
            frame.values[parameters[at]] =
                at == 0 ? CppValue{elementName, false} : CppValue{number, false};
        }
    };
    if (hasCond) {
        give(condRegion);
        Block cond = lowerSequence(frame, condNodes, condResult, Tail{});
        round.insert(round.end(), cond.begin(), cond.end());
        round.push_back(
            Stmt::line(std::format("if (!({})) {{ continue; }}", valueOf(frame, condResult).text)));
        for (gc_node_ref_t n : condNodes) {
            frame.consumed.insert(n);
        }
    }
    give(bodyRegion);
    Block body = lowerSequence(frame, bodyNodes, bodyResult, Tail{});
    round.insert(round.end(), body.begin(), body.end());
    for (gc_node_ref_t n : bodyNodes) {
        frame.consumed.insert(n);
    }
    const std::string result = withoutParentheses(valueOf(frame, bodyResult).text);
    if (producesAStream) {
        // The recipe: one pull runs one round and answers its element; once the space is spent
        // the pull after it answers nothing. A consumer opens an activity of the stream, so two
        // consumptions run the rounds twice from the captured values.
        round.push_back(Stmt::line(std::format("return rt::Opt<{}>({});", elementCpp, result)));
        Block recipe;
        recipe.push_back(Stmt::loop(std::move(round)));
        recipe.push_back(
            Stmt::line(endingWrite + std::format(" return rt::Opt<{}>{{}};", elementCpp)));
        const std::string producer = locals_.unique(std::format("v{}_recipe", nextValue_++));
        out.push_back(
            Stmt::lambda(
                std::format(
                    "auto {} = [=](rt::Ending &{}) mutable -> rt::Opt<{}>",
                    producer,
                    endingName,
                    elementCpp),
                std::move(recipe)));
        const std::string stream    = locals_.unique(std::format("v{}_stream", nextValue_++));
        const std::string streamCpp = cppType(g, each, valueType);
        out.push_back(
            Stmt::line(std::format("{} {}(std::move({}));", streamCpp, stream, producer)));
        frame.values[each] = CppValue{stream, false};
    } else {
        round.push_back(Stmt::line(std::format("{}.push({});", value, result)));
        out.push_back(Stmt::loop(std::move(round)));
        frame.values[each] = CppValue{value, false};
    }
    frame.consumed.insert(each);
}

// A JOIN (docs/reference/streams.cn.md 3.7; docs/design/targets/cpp.cn.md 5): several segments run
// one after the other, making one stream. A segment whose result is a stream hands its elements out
// one per pull from an activity the join opens when it reaches the segment; one whose result is an
// array hands out its first dimension's items; one whose result is a single value hands that value
// out once. The terminal a segment ended with is what the next segment reads through the port gate
// the builder put in that segment (`followed_by`: builder_call.cpp), filled before the next
// segment's nodes run: the previous segment's terminal, the empty tuple where the mark's type
// states one, and a fault where the previous segment ended with none and the mark's type states a
// value, as the interpreter's JOIN faults (nodevm.cpp, JoinWalkActivity). The stream the join is
// ends with the terminal its type states: the last segment's own when the type names one, and `()`
// when it names the empty tuple -- a literal JOIN's type names `()` even where its last piece is a
// stream, and the translation follows the type.
void FunctionEmitter::lowerJoin(
    Frame &frame, gc_node_ref_t join, const std::vector<gc_node_ref_t> &order, Block &out) {
    auto *g              = frame.graph;
    const auto owned     = g->view().regionsOwnedBy(join);
    const auto *joinType = asStreamType(g->node(join)->dataType());
    if (owned.empty() || joinType == nullptr || joinType->elemType() == nullptr) {
        refuse(g, join, std::format("a JOIN of {} is malformed", describeFunction(g)));
    }
    const camel::runtime::ControlRegions regions(*g);
    const std::string elementCpp = cppType(g, join, joinType->elemType());
    const std::string streamCpp  = cppType(g, join, joinType);
    const Type *joinTerminal     = joinType->terminalType();
    const std::string endingName = locals_.unique(std::format("v{}_ending", nextValue_++));

    struct Segment {
        uint32_t region      = 0;
        gc_node_ref_t result = kInvalidNodeRef;
        std::vector<gc_node_ref_t> nodes;
        std::vector<gc_node_ref_t> ports; // terminal gates the next segment reads
        bool stream = false;
        bool array  = false;
        std::string elemCpp; // the element type of a stream segment, or the row/item of an array
        std::string activity;
        std::string items;
        std::string position;
    };
    std::vector<Segment> segments(owned.size());
    for (size_t k = 0; k < owned.size(); ++k) {
        Segment &segment                        = segments[k];
        segment.region                          = owned[k];
        const camel::graph::RegionRecord record = g->view().region(segment.region);
        segment.result                          = record.result;
        if (segment.result == kInvalidNodeRef) {
            refuse(g, join, std::format("a JOIN segment of {} has no result", describeFunction(g)));
        }
        // The terminal port gate of a segment is the gate with no input of its own that stands in
        // that segment's region (exec_plan.cpp, joinTerminals); a gate with no input of a nested
        // JOIN stands in that join's region and is read by it, not by this one.
        for (gc_node_ref_t n : order) {
            if (frame.consumed.contains(n) ||
                !regions.within(regions.controlOf(n), segment.region)) {
                continue;
            }
            if (g->view().kindOf(n) == camel::graph::NodeKind::Gate &&
                g->view().inputs(n, PortGroup::Normal).empty() &&
                g->view().inputs(n, PortGroup::Context).empty() &&
                regions.controlOf(n) == segment.region) {
                segment.ports.push_back(n);
                frame.consumed.insert(n);
                continue;
            }
            segment.nodes.push_back(n);
        }
        const Type *resultType = g->node(segment.result)->dataType();
        const bool spread      = record.exit == camel::graph::RegionExit::Spread;
        const auto *streamType = asStreamType(resultType);
        segment.stream         = spread && streamType != nullptr;
        segment.array          = spread && asArrayType(resultType) != nullptr;
        if (spread && !segment.stream && !segment.array) {
            refuse(
                g,
                join,
                std::format(
                    "a JOIN segment of {} hands out a value that is neither a stream nor an array",
                    describeFunction(g)));
        }
        if (segment.stream) {
            segment.elemCpp  = cppType(g, join, streamType->elemType());
            segment.activity = locals_.unique(std::format("v{}_source", nextValue_++));
            out.push_back(Stmt::line(std::format("{}::Activity {};", streamCpp, segment.activity)));
        }
        if (segment.array) {
            // A segment that hands out an array's items or rows delivers the join's own element:
            // the item or row of what it hands out is the element the joined stream states.
            segment.elemCpp  = elementCpp;
            segment.items    = locals_.unique(std::format("v{}_items", nextValue_++));
            segment.position = locals_.unique(std::format("v{}_at", nextValue_++));
            out.push_back(
                Stmt::line(std::format("{} {};", cppType(g, join, resultType), segment.items)));
            out.push_back(Stmt::line(std::format("std::size_t {} = 0;", segment.position)));
        }
    }
    // What a pull keeps between pulls: the segment it reached, whether that segment was started
    // (its nodes run, its source is open), the terminal the segment that just ended left, and the
    // terminal ports of the gates the next segment reads.
    const std::string segmentVar = locals_.unique(std::format("v{}_segment", nextValue_++));
    const std::string startedVar = locals_.unique(std::format("v{}_started", nextValue_++));
    const std::string leadVar    = locals_.unique(std::format("v{}_ended", nextValue_++));
    out.push_back(Stmt::line(std::format("std::size_t {} = 0;", segmentVar)));
    out.push_back(Stmt::line(std::format("bool {} = false;", startedVar)));
    out.push_back(Stmt::line(std::format("rt::Ending {};", leadVar)));
    for (const Segment &segment : segments) {
        for (gc_node_ref_t gate : segment.ports) {
            const std::string portVar = locals_.unique(std::format("v{}_port", nextValue_++));
            out.push_back(
                Stmt::line(
                    std::format("{} {};", cppType(g, gate, g->node(gate)->dataType()), portVar)));
            frame.values[gate] = CppValue{portVar, false};
        }
    }

    Block loopBody;
    // The end: the last segment has ended; the join leaves the terminal its type states and
    // answers nothing.
    {
        Block end;
        if (joinTerminal != nullptr) {
            const std::string joinTermCpp = cppType(g, join, joinTerminal);
            if (isEmptyTupleType(joinTerminal)) {
                end.push_back(
                    Stmt::line(
                        std::format("{} = rt::Ending::of({}{{}});", endingName, joinTermCpp)));
            } else {
                end.push_back(
                    Stmt::line(
                        std::format(
                            "if ({}.has()) {{ {} = rt::Ending::of({}.take<{}>()); }}",
                            leadVar,
                            endingName,
                            leadVar,
                            joinTermCpp)));
            }
        }
        end.push_back(Stmt::line(std::format("return rt::Opt<{}>{{}};", elementCpp)));
        Stmt atEnd;
        atEnd.kind = Stmt::Kind::Branch;
        atEnd.arms.push_back(
            {std::format("{} >= {}", segmentVar, segments.size()), std::move(end)});
        loopBody.push_back(std::move(atEnd));
    }
    for (size_t k = 0; k < segments.size(); ++k) {
        const Segment &segment = segments[k];
        Block begin;
        // The port gates of this segment's predecessor are filled before the segment's nodes
        // run: the terminal the previous segment ended with, or the empty tuple where the port's
        // type states one. The port's type stating a value the previous segment did not end
        // with is a fault at the join (nodevm.cpp, writeJoinTerminals).
        if (k > 0) {
            for (gc_node_ref_t gate : segments[k - 1].ports) {
                const Type *portType      = g->node(gate)->dataType();
                const std::string portVar = valueOf(frame, gate).text;
                const std::string portCpp = cppType(g, gate, portType);
                Block got;
                got.push_back(
                    Stmt::line(std::format("{} = {}.take<{}>();", portVar, leadVar, portCpp)));
                Block none;
                if (isEmptyTupleType(portType)) {
                    none.push_back(Stmt::line(std::format("{} = {}{{}};", portVar, portCpp)));
                } else {
                    none.push_back(
                        Stmt::line(
                            std::format(
                                "rt::fault({});",
                                program_.sites.siteFor(
                                    g,
                                    join,
                                    RuntimeDiag::RuntimeError,
                                    {"a JOIN terminal gate expects a value the previous segment "
                                     "did not end with"}))));
                }
                Stmt link;
                link.kind = Stmt::Kind::Branch;
                link.arms.push_back({std::format("{}.has()", leadVar), std::move(got)});
                link.arms.push_back({std::string(), std::move(none)});
                begin.push_back(std::move(link));
            }
        }
        // What this segment ends with starts out none: only a stream segment that ends sets it.
        begin.push_back(Stmt::line(std::format("{} = rt::Ending();", leadVar)));
        Block nodes = lowerSequence(frame, segment.nodes, segment.result, Tail{});
        begin.insert(begin.end(), nodes.begin(), nodes.end());
        const std::string result = withoutParentheses(valueOf(frame, segment.result).text);

        Block run;
        if (segment.stream) {
            begin.push_back(Stmt::line(std::format("{} = {}.open();", segment.activity, result)));
            begin.push_back(Stmt::line(std::format("{} = true;", startedVar)));
            Stmt started;
            started.kind = Stmt::Kind::Branch;
            started.arms.push_back({std::format("!{}", startedVar), std::move(begin)});
            run.push_back(std::move(started));
            const std::string option = locals_.unique(std::format("v{}_option", nextValue_++));
            run.push_back(
                Stmt::line(
                    std::format(
                        "rt::Opt<{}> {} = {}.next();",
                        segment.elemCpp,
                        option,
                        segment.activity)));
            Block spent;
            spent.push_back(
                Stmt::line(std::format("{} = {}.terminal();", leadVar, segment.activity)));
            spent.push_back(Stmt::line(std::format("{} = {};", segmentVar, k + 1)));
            spent.push_back(Stmt::line(std::format("{} = false;", startedVar)));
            spent.push_back(Stmt::line("continue;"));
            Stmt delivery;
            delivery.kind = Stmt::Kind::Branch;
            delivery.arms.push_back({std::format("{}.isNull()", option), std::move(spent)});
            run.push_back(std::move(delivery));
            run.push_back(
                Stmt::line(std::format("return rt::Opt<{}>({}.value());", elementCpp, option)));
        } else if (segment.array) {
            const auto *iterated = asArrayType(g->node(segment.result)->dataType());
            const bool rows = iterated != nullptr && !iterated->anyRank() && iterated->rank() >= 2;
            begin.push_back(Stmt::line(std::format("{} = {};", segment.items, result)));
            begin.push_back(Stmt::line(std::format("{} = 0;", segment.position)));
            begin.push_back(Stmt::line(std::format("{} = true;", startedVar)));
            Stmt started;
            started.kind = Stmt::Kind::Branch;
            started.arms.push_back({std::format("!{}", startedVar), std::move(begin)});
            run.push_back(std::move(started));
            Block spent;
            spent.push_back(Stmt::line(std::format("{} = {};", segmentVar, k + 1)));
            spent.push_back(Stmt::line(std::format("{} = false;", startedVar)));
            spent.push_back(Stmt::line("continue;"));
            Stmt delivery;
            delivery.kind = Stmt::Kind::Branch;
            delivery.arms.push_back(
                {std::format(
                     "{} >= {}{}",
                     segment.position,
                     segment.items,
                     rows ? ".extent(0)" : ".size()"),
                 std::move(spent)});
            run.push_back(std::move(delivery));
            const std::string item = locals_.unique(std::format("v{}_item", nextValue_++));
            run.push_back(
                Stmt::line(
                    std::format(
                        "const {} {} = {};",
                        segment.elemCpp,
                        item,
                        rows
                            ? std::format(
                                  "rt::atRow({}, {}, {})",
                                  segment.items,
                                  segment.position,
                                  program_.sites.siteFor(g, join, RuntimeDiag::IndexOutOfRange, {}))
                            : std::format("{}[{}]", segment.items, segment.position))));
            run.push_back(Stmt::line(std::format("++{};", segment.position)));
            run.push_back(Stmt::line(std::format("return rt::Opt<{}>({});", elementCpp, item)));
        } else {
            // One value, handed out once: the next pull goes on to the segment after it.
            begin.push_back(Stmt::line(std::format("{} = {};", segmentVar, k + 1)));
            begin.push_back(Stmt::line(std::format("{} = false;", startedVar)));
            begin.push_back(Stmt::line(std::format("return rt::Opt<{}>({});", elementCpp, result)));
            Stmt once;
            once.kind = Stmt::Kind::Branch;
            once.arms.push_back({std::format("!{}", startedVar), std::move(begin)});
            run.push_back(std::move(once));
        }
        Stmt reached;
        reached.kind = Stmt::Kind::Branch;
        reached.arms.push_back({std::format("{} == {}", segmentVar, k), std::move(run)});
        loopBody.push_back(std::move(reached));
    }
    for (const Segment &segment : segments) {
        for (gc_node_ref_t n : segment.nodes) {
            frame.consumed.insert(n);
        }
    }
    const std::string recipe = locals_.unique(std::format("v{}_recipe", nextValue_++));
    const std::string stream = locals_.unique(std::format("v{}_stream", nextValue_++));
    out.push_back(
        Stmt::lambda(
            std::format(
                "auto {} = [=](rt::Ending &{}) mutable -> rt::Opt<{}>",
                recipe,
                endingName,
                elementCpp),
            Block{Stmt::loop(std::move(loopBody))}));
    out.push_back(Stmt::line(std::format("{} {}(std::move({}));", streamCpp, stream, recipe)));
    frame.values[join] = CppValue{stream, false};
    frame.consumed.insert(join);
}

// The iterables this lowering walks are the array, the interval and the stream (`T..`): a `for`
// over a stream pulls the activity of one consumption, the round's element being what it hands
// out (`loop_frame.h`, `loopBegin`). A stream-valued LOOP is a producer: its recipe is a lambda
// that runs rounds until it hands out an element (docs/design/targets/cpp.cn.md 5: a repetition
// that delivers a stream is a resumable producer), so each activity opened on the stream runs the
// rounds from the start, with the state the recipe captured and the activity it opened itself.
void FunctionEmitter::lowerLoop(
    Frame &frame, gc_node_ref_t loop, const std::vector<gc_node_ref_t> &order, Block &out) {
    auto *g = frame.graph;
    if (g->node(loop)->isTerminalRecord()) {
        refuse(g, loop, std::format("{} has a loop with a terminal record", describeFunction(g)));
    }
    if (g->loopRegionOf(loop, camel::runtime::GCRegionKind::LoopFilter) != 0) {
        refuse(g, loop, std::format("{} has a loop with an if filter", describeFunction(g)));
    }
    const bool iterates = camel::core::loopHasIterable(g->view().loopFormOf(loop).kind);
    const auto norm     = g->view().inputs(loop, PortGroup::Normal);
    // A space written as a tuple holding a stream: the stream components are pulled into ports of
    // the round's region, and the shortest counted component's count -- when there is one -- is the
    // rounds' upper bound, linked after the space (`loop.h`: the state follows that bound).
    const Type *spaceType    = norm.empty() ? nullptr : g->node(norm.front())->dataType();
    const bool pulledTuple   = iterates && tupleSpacePulls(spaceType) != 0;
    const bool cappedTuple   = pulledTuple && tupleSpaceCounts(spaceType);
    const size_t streamPorts = pulledTuple ? tupleSpacePulls(spaceType) : 0;
    const size_t normPrefix  = (iterates ? 1 : 0) + (cappedTuple ? 1 : 0);
    if (norm.size() < normPrefix) {
        refuse(g, loop, std::format("a LOOP of {} is malformed", describeFunction(g)));
    }
    const size_t k = norm.size() - normPrefix;
    const size_t s = g->view().loopFormOf(loop).collectionCount;
    const camel::runtime::ControlRegions regions(*g);
    const auto parts               = regions.loopPartsOf(loop);
    const auto results             = g->view().inputs(loop, PortGroup::Context);
    const bool hasCond             = parts[0] != 0;
    const gc_node_ref_t bodyResult = results[0];
    const gc_node_ref_t condResult = hasCond ? results[1] : kInvalidNodeRef;
    const bool handsOutARun = g->view().region(parts[1]).exit == camel::graph::RegionExit::Spread;

    // A stream-valued loop hands out one element per round, its new state: nothing of the rounds
    // is collected, and a round hands out no run. Those two shapes are refused by name.
    const Type *loopValueType  = g->node(loop)->dataType();
    const auto *streamValue    = asStreamType(loopValueType);
    const bool producesAStream = streamValue != nullptr;
    if (producesAStream) {
        if (s != 0 || handsOutARun) {
            refuse(
                g,
                loop,
                std::format(
                    "{} has a repetition that delivers a stream and {}: a stream hands out one "
                    "element at a time and keeps nothing of its rounds",
                    describeFunction(g),
                    s != 0 ? "collects its rounds" : "hands out a run"));
        }
        if (k == 0) {
            refuse(
                g,
                loop,
                std::format(
                    "{} has a repetition that delivers a stream without a state",
                    describeFunction(g)));
        }
    }
    const std::string elementCpp =
        producesAStream ? cppType(g, loop, streamValue->elemType()) : std::string();

    // The state is k variables the rounds assign; the ports of both regions are those variables.
    // A pulled tuple space's body takes the round's number and one port per stream component before
    // them; its condition takes the state alone.
    const size_t elementPorts = iterates ? (pulledTuple ? 1 + streamPorts : 1) : 0;
    std::vector<std::string> state;
    std::vector<const Type *> stateTypes;
    for (size_t j = 0; j < k; ++j) {
        const gc_node_ref_t port = g->view().regionParameters(parts[1])[elementPorts + j];
        const Type *portType     = g->node(port)->dataType();
        const std::string name   = locals_.unique(std::format("v{}_state", nextValue_++));
        out.push_back(
            Stmt::line(
                std::format(
                    "{} {} = {};",
                    cppType(g, port, portType),
                    name,
                    withoutParentheses(valueOf(frame, norm[normPrefix + j]).text))));
        state.push_back(name);
        stateTypes.push_back(portType);
        frame.values[port] = CppValue{name, false};
        if (hasCond) {
            frame.values[g->view().regionParameters(parts[0])[j]] = CppValue{name, false};
        }
    }
    // The terminal the recipe leaves where its run ends (`stream.h`; docs/reference/streams.cn.md
    // 3.7): the states the loop ends with, which is the terminal its stream's type states. It is
    // written where a pull answers nothing -- the condition that fails and the space that is spent
    // both leave it -- so a reader of the ending reads the last state the rounds left. A type that
    // states no terminal writes none.
    const Type *endingType = producesAStream ? streamValue->terminalType() : nullptr;
    const std::string endingName =
        producesAStream ? locals_.unique(std::format("v{}_ending", nextValue_++)) : std::string();
    std::string endingWrite;
    if (producesAStream && endingType != nullptr) {
        // The terminal is the whole state: the one state itself, or the tuple of all of them.
        if (k == 1 && stateTypes.front()->mangle() == endingType->mangle()) {
            endingWrite = std::format("{} = rt::Ending::of({});", endingName, state[0]);
        } else {
            const std::string endingCpp = cppType(g, loop, endingType);
            std::string list;
            for (size_t j = 0; j < k; ++j) {
                list += (j ? ", " : "") + state[j];
            }
            endingWrite =
                std::format("{} = rt::Ending::of({}{{{}}});", endingName, endingCpp, list);
        }
    }
    // What each collection slot has to keep, as the plan states it: a slot nobody reads keeps no
    // round; one whose readers only ask its end keeps one cell; one whose readers only ask its
    // length keeps a count. The plan reads the frozen graph, so a loop whose value is read as a
    // whole, or whose round hands out a run, is not marked. A slot the plan marks only for its
    // length still has a member read for each of its readers; those reads become the count.
    std::vector<bool> unreadSlot(s, false);
    std::vector<bool> lastOnlySlot(s, false);
    std::vector<bool> lengthSlot(s, false);
    std::vector<std::string> lengthCount(s);
    if (s != 0) {
        if (const auto plan = g->execPlan(); plan != nullptr) {
            const uint32_t topo = loop < plan->topoIndexByRef.size()
                                      ? plan->topoIndexByRef[loop]
                                      : camel::runtime::ExecPlan::kNotInPlan;
            if (topo != camel::runtime::ExecPlan::kNotInPlan) {
                for (const auto &candidate : plan->loops) {
                    if (candidate.position != topo) {
                        continue;
                    }
                    if (candidate.layout.stateCount != k || candidate.layout.collectionCount != s) {
                        break;
                    }
                    for (size_t c = 0; c < s && c < 64; ++c) {
                        unreadSlot[c]   = ((candidate.layout.unreadCollections >> c) & 1u) != 0;
                        lastOnlySlot[c] = ((candidate.layout.lastOnlyCollections >> c) & 1u) != 0;
                        lengthSlot[c]   = ((candidate.layout.lengthOnlyCollections >> c) & 1u) != 0;
                    }
                    break;
                }
            }
        }
        const auto &view = g->view();
        for (size_t c = 0; c < s; ++c) {
            if (!lengthSlot[c]) {
                continue;
            }
            const std::string count = locals_.unique(std::format("v{}_count", nextValue_++));
            lengthCount[c]          = count;
            out.push_back(Stmt::line(std::format("int64_t {} = 0;", count)));
            for (const PortGroup group : {PortGroup::Normal, PortGroup::Context}) {
                for (const gc_node_ref_t user : view.users(loop, group)) {
                    if (view.shapeOf(user) != camel::execute::OperShape::Access) {
                        continue;
                    }
                    const auto keys = view.inputs(user, PortGroup::Context);
                    if (keys.empty()) {
                        continue;
                    }
                    const auto key = view.constantOf(keys.front());
                    if (!key.has_value()) {
                        continue;
                    }
                    const int64_t member = camel::core::rtdata::fromSlot<int64_t>(*key);
                    if (member == static_cast<int64_t>(k + c)) {
                        frame.collectionLengths.emplace(user, count);
                    }
                }
            }
        }
    }
    // A loop whose body collects keeps one array per collection slot, in the order the body's
    // result names them. The arrays are part of the loop's value after the states, as the graph's
    // loop value is the tuple (state..., array...), and a loop with no rounds hands out empty ones.
    std::vector<std::string> collected;
    if (s != 0) {
        const auto *value =
            dynamic_cast<const camel::core::type::TupleType *>(g->node(loop)->dataType());
        if (value == nullptr || value->size() != k + s) {
            refuse(g, loop, std::format("{} has a malformed collecting loop", describeFunction(g)));
        }
        for (size_t c = 0; c < s; ++c) {
            const Type *arrayType  = value->typeAt(k + c);
            const std::string name = locals_.unique(std::format("v{}_collected", nextValue_++));
            out.push_back(Stmt::line(std::format("{} {};", cppType(g, loop, arrayType), name)));
            collected.push_back(name);
        }
    }
    std::string array, index, activity;
    Iteration iteration;
    const gc_node_ref_t element = iterates ? g->view().regionParameters(parts[1]).front()
                                           : static_cast<gc_node_ref_t>(kInvalidNodeRef);
    if (iterates) {
        const gc_node_ref_t iterable = norm.front();
        std::vector<gc_node_ref_t> bounds;
        if (g->view().loopFormOf(loop).iterableForm == camel::core::LoopIterableForm::Interval) {
            // The space of a loop that walks an interval is the pair of the two bounds itself,
            // and the front end builds that pair as the fill `GCGraph::intervalBoundsOf` reads --
            // the pair is the value, so a reader takes it from there and not from a second place
            // that happens to hold the same two integers. The pair is read behind the gates that
            // order the sequence after the statements before it, which is where the interpreter
            // reads it too (exec_plan.cpp): one reading, one answer.
            if (const auto pair =
                    g->intervalBoundsOf(camel::runtime::valueBehindGates(*g, iterable))) {
                bounds = {pair->first, pair->second};
            }
        }
        iteration = openIteration(
            frame,
            loop,
            iterable,
            g->view().loopFormOf(loop).iterableForm == camel::core::LoopIterableForm::Interval,
            bounds,
            element,
            out,
            producesAStream,
            cappedTuple ? norm[1] : kInvalidNodeRef);
        array    = iteration.array;
        index    = iteration.index;
        activity = iteration.activity;
    }

    const auto nodesIn = [&](uint32_t part) {
        std::vector<gc_node_ref_t> nodes;
        for (gc_node_ref_t n : order) {
            if (part != 0 && !frame.consumed.contains(n) &&
                regions.within(regions.controlOf(n), part)) {
                nodes.push_back(n);
            }
        }
        return nodes;
    };
    const std::vector<gc_node_ref_t> condNodes = nodesIn(parts[0]);
    const std::vector<gc_node_ref_t> bodyNodes = nodesIn(parts[1]);

    Block round;
    // What a round does when it has nothing to hand out or its condition does not hold: a
    // consumer's round leaves the loop; a recipe's round leaves the terminal the rounds ended with
    // and answers an empty element, so the activity is spent.
    const std::string stop = producesAStream
                                 ? endingWrite + std::format(" return rt::Opt<{}>{{}};", elementCpp)
                                 : std::string("break;");
    if (hasCond) {
        Block cond = lowerSequence(frame, condNodes, condResult, Tail{});
        round.insert(round.end(), cond.begin(), cond.end());
        round.push_back(
            Stmt::line(std::format("if (!({})) {{ {} }}", valueOf(frame, condResult).text, stop)));
        for (gc_node_ref_t n : condNodes) {
            frame.consumed.insert(n);
        }
    }
    if (iterates) {
        if (iteration.tuple) {
            const std::vector<std::string> items =
                bindTupleRound(frame, iteration, producesAStream, stop, round);
            // The round's number and the elements of the stream components are the first ports of
            // the body; the state's ports hold the state variables, bound where the loop starts.
            const auto parameters         = g->view().regionParameters(parts[1]);
            const std::string roundNumber = std::format("static_cast<int64_t>({} - 1)", index);
            frame.values[parameters[0]]   = CppValue{roundNumber, false};
            for (size_t i = 0; i < items.size(); ++i) {
                frame.values[parameters[1 + i]] = CppValue{items[i], false};
            }
        } else if (!activity.empty()) {
            bindStreamElement(frame, array, activity, index, producesAStream, element, stop, round);
        } else {
            bindRoundElement(frame, norm.front(), array, index, element, round);
        }
    }
    Block body = lowerSequence(frame, bodyNodes, bodyResult, Tail{});
    round.insert(round.end(), body.begin(), body.end());
    for (gc_node_ref_t n : bodyNodes) {
        frame.consumed.insert(n);
    }
    // The next state. The components are all computed before any variable is assigned.
    const std::string next = valueOf(frame, bodyResult).text;
    if (k == 1 && s == 0) {
        round.push_back(Stmt::line(std::format("{} = {};", state[0], withoutParentheses(next))));
    } else {
        const Type *type = g->node(bodyResult)->dataType();
        cppType(g, bodyResult, type);
        const std::string tuple = locals_.unique(std::format("v{}_next", nextValue_++));
        round.push_back(
            Stmt::line(std::format("const auto {} = {};", tuple, withoutParentheses(next))));
        for (size_t j = 0; j < k; ++j) {
            round.push_back(
                Stmt::line(
                    std::format(
                        "{} = {}.{};",
                        state[j],
                        tuple,
                        program_.values.fieldName(type, j))));
        }
        for (size_t c = 0; c < s; ++c) {
            const std::string value =
                std::format("{}.{}", tuple, program_.values.fieldName(type, k + c));
            if (unreadSlot[c]) {
                continue;
            }
            if (lengthSlot[c]) {
                round.push_back(Stmt::line(std::format("{} += 1;", lengthCount[c])));
                continue;
            }
            if (lastOnlySlot[c]) {
                round.push_back(
                    Stmt::line(
                        std::format(
                            "if ({}.size() == 0) {{ {}.push({}); }} else {{ {}.set(0, {}); }}",
                            collected[c],
                            collected[c],
                            value,
                            collected[c],
                            value)));
                continue;
            }
            if (handsOutARun) {
                const std::string run = locals_.unique(std::format("v{}_run", nextValue_++));
                const std::string at  = locals_.unique(std::format("v{}_at", nextValue_++));
                round.push_back(Stmt::line(std::format("const auto &{} = {};", run, value)));
                round.push_back(
                    Stmt::line(
                        std::format(
                            "for (std::size_t {} = 0; {} < {}.size(); ++{}) {{ "
                            "{}.push({}[{}]); }}",
                            at,
                            at,
                            run,
                            at,
                            collected[c],
                            run,
                            at)));
            } else {
                round.push_back(Stmt::line(std::format("{}.push({});", collected[c], value)));
            }
        }
    }
    if (producesAStream) {
        // The recipe: each pull runs the condition and the space once and one round of the body,
        // and answers the element the stream's type states: the states the head declares, which
        // are the first of its states (`builder_control.cpp`, the stream's position type). A name
        // the body writes is carried state and no part of the element; the whole state is the
        // element only where the type states it, as a tuple of every state. Nothing is kept from
        // one pull to the next but the values captured here and the activity the recipe opened.
        const Type *elementType = streamValue->elemType();
        std::string element;
        if (elementType != nullptr && !stateTypes.empty() &&
            elementType->mangle() == stateTypes.front()->mangle()) {
            element = state[0];
        } else {
            const auto *partsOfElement =
                dynamic_cast<const camel::core::type::TupleType *>(elementType);
            size_t count = 0;
            if (partsOfElement != nullptr && !partsOfElement->isNullable() &&
                !partsOfElement->isFallible() && !partsOfElement->isCell() &&
                partsOfElement->size() >= 1 && partsOfElement->size() <= k) {
                bool fits = true;
                for (size_t j = 0; j < partsOfElement->size(); ++j) {
                    fits = fits && stateTypes[j] != nullptr &&
                           stateTypes[j]->mangle() == partsOfElement->typeAt(j)->mangle();
                }
                count = fits ? partsOfElement->size() : 0;
            }
            if (count == 0) {
                refuse(
                    g,
                    loop,
                    std::format(
                        "{} has a repetition that delivers a stream of a value its states do not "
                        "spell",
                        describeFunction(g)));
            }
            std::string list;
            for (size_t j = 0; j < count; ++j) {
                list += (j ? ", " : "") + state[j];
            }
            element = std::format("{}{{{}}}", elementCpp, list);
        }
        round.push_back(Stmt::line(std::format("return rt::Opt<{}>({});", elementCpp, element)));
        const std::string producer = locals_.unique(std::format("v{}_recipe", nextValue_++));
        out.push_back(
            Stmt::lambda(
                std::format(
                    "auto {} = [=](rt::Ending &{}) mutable -> rt::Opt<{}>",
                    producer,
                    endingName,
                    elementCpp),
                std::move(round)));
        const std::string stream    = locals_.unique(std::format("v{}_stream", nextValue_++));
        const std::string streamCpp = cppType(g, loop, loopValueType);
        out.push_back(
            Stmt::line(std::format("{} {}(std::move({}));", streamCpp, stream, producer)));
        frame.values[loop] = CppValue{stream, false};
        frame.consumed.insert(loop);
        return;
    }
    out.push_back(Stmt::loop(std::move(round)));

    // The value of the loop is its state, followed by what its collection slots collected.
    if (k == 1 && s == 0) {
        frame.values[loop] = CppValue{state[0], false};
    } else {
        const Type *type = g->node(loop)->dataType();
        std::string list;
        for (size_t j = 0; j < k; ++j) {
            list += (j ? ", " : "") + state[j];
        }
        for (size_t c = 0; c < s; ++c) {
            list += (list.empty() ? "" : ", ") + collected[c];
        }
        const std::string name = locals_.unique(std::format("v{}_loop", nextValue_++));
        out.push_back(
            Stmt::line(
                std::format(
                    "const {} {} = {}{{{}}};",
                    cppType(g, loop, type),
                    name,
                    cppType(g, loop, type),
                    list)));
        frame.values[loop] = CppValue{name, false};
    }
    frame.consumed.insert(loop);
}

bool FunctionEmitter::lowerBranch(
    Frame &frame, gc_node_ref_t pick, const std::vector<gc_node_ref_t> &order, Block &out,
    bool joinIsTail, const Tail &tail) {
    auto *g                   = frame.graph;
    const gc_node_ref_t join  = g->view().branchValueOf(pick);
    const auto *joinNode      = join != kInvalidNodeRef ? g->node(join) : nullptr;
    const size_t armCount     = g->view().regionsOwnedBy(pick).size();
    const auto cases          = g->view().inputs(pick, PortGroup::Context);
    const auto selectorInputs = g->view().inputs(pick, PortGroup::Normal);
    if (joinNode == nullptr || !g->view().isBranchValue(join) || selectorInputs.empty() ||
        armCount < 2 || g->view().armResultsOf(pick).size() != armCount) {
        refuse(g, pick, std::format("a branch of {} is malformed", describeFunction(g)));
    }
    const std::string selector = valueOf(frame, selectorInputs.front()).text;

    // Where the arms put the value of the branch. A join that is the sequence's result is used
    // by the end of that sequence even when no node of the graph reads it (the same count as
    // `bind`): the arms then have to leave it somewhere. Without that, a sequence whose last
    // word is a branch but which still has a statement after it ends in `return ;` -- a body
    // whose value nothing spelled -- because the join is neither the tail nor anybody's input.
    Tail armTail{Tail::Kind::Discard, {}};
    const bool resultWanted = tail.kind != Tail::Kind::Discard && frame.results.count(join) > 0;
    if (joinIsTail) {
        armTail            = tail;
        frame.values[join] = CppValue{"", false}; // the arms end the sequence themselves
    } else if (!isVoid(joinNode->dataType()) && (liveUses(g, join) > 0 || resultWanted)) {
        const std::string type = cppType(g, join, joinNode->dataType());
        const std::string name = locals_.unique(std::format("v{}_branch", nextValue_++));
        out.push_back(Stmt::line(std::format("{} {};", type, name)));
        armTail            = Tail{Tail::Kind::Assign, name};
        frame.values[join] = CppValue{name, false};
    } else {
        frame.values[join] = CppValue{"", false};
    }

    // The form std::cxx::inline leaves: an arm's nodes lie between the PICK and its merge in the
    // execution order, each arm as one piece starting at its entry (the node std::fvm jumps
    // to, resolveRuntimeBranchArmEntry) and running to the next arm's entry or the merge.
    const auto pickAt = std::find(order.begin(), order.end(), pick);
    // The merge is the last position of the node in the order; the first is where it chooses.
    const auto joinAt = [&] {
        const auto last = std::find(order.rbegin(), order.rend(), join);
        return last == order.rend() ? order.end() : std::prev(last.base());
    }();
    std::vector<size_t> entries(armCount, 0);
    if (pickAt != order.end() && joinAt != order.end()) {
        const auto execPlanHolder                = camel::runtime::execPlanOf(*g);
        const camel::runtime::ExecPlan &execPlan = *execPlanHolder;
        const size_t joinPos = static_cast<size_t>(joinAt - order.begin());
        for (size_t k = 0; k < armCount; ++k) {
            const camel::runtime::ExecBranch *branch =
                camel::execute::runtimeBranchOf(execPlan, pick);
            const gc_node_ref_t entry = execPlan.topo[execPlan.armEntriesOf(*branch)[k]];
            // An arm with no node of its own enters at the merge, which is the branch's own node:
            // the search starts after the head so that it is not mistaken for the head.
            const auto at = std::find(std::next(pickAt), joinAt, entry);
            entries[k] = at == joinAt ? joinPos : static_cast<size_t>(at - order.begin());
        }
        // What lies before the first entry holds no statement (constants, ports, gates): it
        // gives values to the arms and is lowered here, before the branch.
        const size_t first = *std::min_element(entries.begin(), entries.end());
        for (size_t i = static_cast<size_t>(pickAt - order.begin()) + 1; i < first; ++i) {
            if (!frame.consumed.contains(order[i])) {
                lowerNode(frame, order[i], out, false, Tail{});
                frame.consumed.insert(order[i]);
            }
        }
    }
    auto regionOf = [&](size_t k) {
        std::vector<gc_node_ref_t> nodes;
        if (pickAt == order.end() || joinAt == order.end()) {
            return nodes;
        }
        size_t end = static_cast<size_t>(joinAt - order.begin());
        for (size_t e : entries) {
            if (e > entries[k] && e < end) {
                end = e;
            }
        }
        for (size_t i = entries[k]; i < end; ++i) {
            nodes.push_back(order[i]);
        }
        return nodes;
    };

    Stmt branch;
    branch.kind = Stmt::Kind::Branch;
    for (size_t k = 0; k < armCount; ++k) {
        Block body;
        const gc_node_ref_t result              = g->view().armResultsOf(pick)[k];
        const std::vector<gc_node_ref_t> region = regionOf(k);
        body = lowerSequence(frame, region, resultThrough(g, result), armTail);
        for (gc_node_ref_t n : region) {
            frame.consumed.insert(n);
        }
        std::string condition;
        if (k + 1 < armCount) {
            if (cases.empty()) {
                // `if`: the first arm when the condition holds; a branch on a number picks the
                // arm of that index.
                condition = armCount == 2 ? withoutParentheses(selector)
                                          : std::format("{} == {}", selector, k);
            } else {
                condition = std::format("{} == {}", selector, valueOf(frame, cases[k]).text);
            }
        }
        branch.arms.emplace_back(std::move(condition), std::move(body));
    }
    frame.consumed.insert(join);
    out.push_back(std::move(branch));
    return joinIsTail;
}

bool FunctionEmitter::isEntryGraph(const GCGraph *graph) const {
    if (graph == program_.root) {
        return true;
    }
    // When the call of `main` was inlined into the root, the root is the entry's body itself:
    // the graph the program starts in, not a function called from it. Its calls keep their own
    // activation, as they do in the bytecode back ends' entry activation.
    return program_.entryCall == camel::runtime::kInvalidNodeRef && graph == program_.entryMain;
}

std::string FunctionEmitter::callDepth(const GCGraph *graph, gc_node_ref_t ref) {
    if (graph == program_.root) {
        return "depth"; // a call the entry makes is not counted (kEntryCalls)
    }
    // The count of open calls goes one up, checked against the limit at this call; the
    // report names the graph the call is written in (camel/execute/limits.h).
    return std::format("rt::call(depth, {})", callSite(graph, ref));
}

std::string FunctionEmitter::callSite(const GCGraph *graph, gc_node_ref_t ref) {
    return program_.sites.siteFor(
        graph,
        ref,
        RuntimeDiag::MaxRecursionDepthExceeded,
        {graph->name(), std::to_string(program_.recursionLimit)},
        std::to_string(program_.recursionLimit));
}

std::optional<std::string>
FunctionEmitter::attemptPayloadType(const GCGraph *graph, gc_node_ref_t ref) {
    const Type *callType = graph->node(ref)->dataType();
    if (callType == nullptr || callType->code() != camel::core::type::TypeCode::Tuple) {
        return std::nullopt;
    }
    const auto *tagged = static_cast<const camel::core::type::TupleType *>(callType);
    if (!tagged->isFallible()) {
        return std::nullopt;
    }
    // `T` of the `T!` the boundary hands its caller: the R of the `rt::Fallible<R>` it gives.
    const Type *payload = tagged->payloadType();
    return isVoid(payload) ? std::string("rt::Unit") : cppType(graph, ref, payload);
}

// ---- Composite values (design note, section 4) ----

/// The bridge carries numbers, booleans and strings (bridge.h).
bool FunctionEmitter::bridgeCarries(const Type *type) {
    using camel::core::type::TypeCode;
    switch (type != nullptr ? type->code() : TypeCode::Void) {
    case TypeCode::Int32:
    case TypeCode::Int64:
    case TypeCode::Float32:
    case TypeCode::Float64:
    case TypeCode::Bool:
    case TypeCode::String:
    case TypeCode::Void:
    // `never` is not a value the bridge passes: it is the edge of a control flow that does not
    // come back (design principles 3.6). An operator whose result is `never` -- `fail`, and what
    // it joins with -- is emitted as a call that returns `void` and is never the right side of an
    // assignment (cppTypes maps the type to void for the same reason). Refusing it left 12
    // programs in the tree untranslatable for a result nobody can read.
    case TypeCode::Never:
        return true;
    default:
        return false;
    }
}

GCGraph *FunctionEmitter::functionConstantOf(const GCGraph *graph, gc_node_ref_t ref) {
    const auto *node = graph->node(ref);
    if (node == nullptr ||
        !(graph->view().contains(ref) &&
          graph->view().kindOf(ref) == camel::graph::NodeKind::Data) ||
        node->dataType() == nullptr ||
        node->dataType()->code() != camel::core::type::TypeCode::Function) {
        return nullptr;
    }
    auto *function = camel::core::rtdata::fromSlot<::Function *>(
        graph->staticArea()->get<slot_t>(-node->dataIndex));
    return function != nullptr ? function->graph() : nullptr;
}

std::optional<std::string> FunctionEmitter::functionValue(
    GCGraph *function, const std::vector<std::string> &captures, const Type *expected) {
    // A function value is the graph and the values it captured (design principles, section
    // 1): a lambda that calls the graph's function with the arguments, then the captures.
    auto name = program_.functionNames.find(function);
    // The value spells the function type of the position it fills when that is known: a `void`
    // function type takes a function whose result nobody wants (design principles 3.6), and a
    // lambda that returns a value is not that type -- the result is dropped where the value is
    // made, rather than the call being handed a type the parameter does not have.
    const Type *spelled = expected != nullptr ? expected : function->view().funcType();
    auto type           = program_.values.type(spelled);
    if (name == program_.functionNames.end() || !type) {
        return std::nullopt;
    }
    const auto *wanted = static_cast<const camel::core::type::FunctionType *>(spelled);
    // A function with `var` parameters hands its caller the pack of their new values beside its
    // result (`FunctionType::loweredExitType`), and that pack is what the C++ function type and
    // the wrapper both spell as the result.
    const auto wantedResult      = program_.values.type(wanted->loweredExitType());
    const Type *targetResultType = function->view().funcType() != nullptr
                                       ? function->view().funcType()->loweredExitType()
                                       : nullptr;
    const auto targetResult =
        targetResultType != nullptr ? program_.values.type(targetResultType) : std::nullopt;
    if (!wantedResult || !targetResult) {
        return std::nullopt;
    }
    const bool dropResult = isVoid(wanted->loweredExitType()) && !isVoid(targetResultType);
    const bool sameResult = !dropResult && *wantedResult == *targetResult;
    std::string params, args;
    size_t i = 0;
    for (const auto ports :
         {function->view().ports(PortGroup::Normal), function->view().ports(PortGroup::Context)}) {
        for (gc_node_ref_t port : ports) {
            auto t = program_.values.type(function->node(port)->dataType());
            if (!t) {
                return std::nullopt;
            }
            params += std::format(", {} a{}", *t, i);
            args += std::format(", a{}", i);
            ++i;
        }
    }
    std::string capture, captured;
    for (size_t k = 0; k < captures.size(); ++k) {
        capture += std::format("{}c{} = {}", k ? ", " : "", k, captures[k]);
        captured += std::format(", c{}", k);
    }
    std::string body;
    if (dropResult) {
        body = std::format(
            "rt::tailRun({}(depth{}{})); return rt::tailValue();",
            name->second,
            args,
            captured);
    } else if (sameResult) {
        body = std::format("return {}(depth{}{});", name->second, args, captured);
    } else {
        body = std::format(
            "return rt::tailValue<{}>(static_cast<{}>(rt::tailRun({}(depth{}{}))));",
            *wantedResult,
            *wantedResult,
            name->second,
            args,
            captured);
    }
    // The text of a function value is its signature, the one the interpreter writes: `printScalar`
    // in `rtdata/print.cpp` writes the type's own formatter, because which graph a constant stands
    // for is not observable from the program (design principles 7.2) and the same function compiled
    // twice would otherwise read as two values. The identity text (`Function(graph=..., tupleSlots=
    // ...)`) names the node in the graph view, and a generated program prints no node.
    const std::string text = spelled != nullptr ? spelled->toString() : *type;
    const bool boundary =
        function->exitBehavior() == camel::runtime::GraphExitBehavior::FaultsBecomeErrors;
    return std::format(
        "{}({}, [{}](rt::Depth depth{}) -> rt::TailBox<{}> {{ {} }}, {})",
        *type,
        cppStringLiteral(text),
        capture,
        params,
        *wantedResult,
        body,
        boundary ? "true" : "false");
}

void FunctionEmitter::lowerBind(Frame &frame, gc_node_ref_t ref, Block &out) {
    const auto *g    = frame.graph;
    const auto *node = g->node(ref);
    // A closure: the graph the node names and the values it captures, slot i of the closure being
    // the i-th captured port of the function's graph.
    GCGraph *function =
        program_.program != nullptr
            ? program_.program->calleeOf(program_.program->enclosingTable(*g), *g, ref)
            : nullptr;
    const auto bound  = camel::runtime::bindOf(*g, ref);
    std::vector<std::string> captures(function != nullptr ? function->closureNodes().size() : 0);
    if (bound.has_value()) {
        for (size_t i = 0; i < bound->captures.size() && i < captures.size(); ++i) {
            captures[i] = valueOf(frame, bound->captures[i]).text;
        }
    }
    auto value = function != nullptr ? functionValue(function, captures) : std::nullopt;
    if (!value) {
        refuse(
            g,
            ref,
            std::format(
                "{} makes a function value of type '{}' std::cpp does not translate yet",
                describeFunction(g),
                typeName(node->dataType())));
    }
    // Kept for a call that takes this value: the position's function type is what the value has to
    // spell, and the type of the closure is its own (`(x: int) => int` where a `void` function
    // type takes it).
    frame.closures[ref] = {function, captures};
    bind(frame, ref, std::move(*value), true, out, "closure");
}

void FunctionEmitter::lowerFill(Frame &frame, gc_node_ref_t ref, Block &out) {
    const auto *g    = frame.graph;
    const auto *node = g->node(ref);
    // The template, the values a construction writes and the place each one fills, in whichever
    // form the node states them (`fillPayloadOf`).
    const auto made = camel::runtime::fillPayloadOf(*g, ref);
    if (!made.has_value()) {
        refuse(g, ref, std::format("a construction in {} has no template", describeFunction(g)));
    }
    const gc_node_ref_t templ = made->tmpl;
    const Type *type          = node->dataType();
    std::vector<size_t> slots(made->slots.begin(), made->slots.end());
    const std::vector<gc_node_ref_t> &values = made->values;
    // A tuple, struct or array: the template's constant elements, with the computed ones in
    // their places.
    const std::string cppName = cppType(g, ref, type);
    const slot_t constant     = g->staticArea()->get<slot_t>(-g->node(templ)->dataIndex);
    std::vector<std::string> items;
    std::vector<const Type *> itemTypes;
    using camel::core::type::TypeCode;
    if (type->code() == TypeCode::Array) {
        const auto *array = camel::core::rtdata::fromSlot<::Array *>(constant);
        const Type *elem  = static_cast<const camel::core::type::ArrayType *>(type)->elemType();
        // Every element of the run, not `size()`: a template of several dimensions answers its
        // first extent there and its element count in `numel()` (rtdata/array.h), so reading
        // `size()` made the filled value the first row's worth of elements and dropped the shape
        // with them -- a `float[2, 2]` filled this way printed `[1.0, 2.0]` where the interpreter
        // prints `[[1.0, 2.0], [2.0, 2.0]]`.
        const size_t count = array != nullptr ? static_cast<size_t>(array->numel()) : 0;
        for (size_t i = 0; i < count; ++i) {
            itemTypes.push_back(elem);
            items.push_back("");
        }
    } else if (type->code() == TypeCode::Tuple) {
        const auto *tuple = static_cast<const camel::core::type::TupleType *>(type);
        for (size_t i = 0; i < tuple->size(); ++i) {
            itemTypes.push_back(tuple->typeAt(i));
            items.push_back("");
        }
    } else if (type->code() == TypeCode::Struct) {
        const auto *record = static_cast<const camel::core::type::StructType *>(type);
        for (size_t i = 0; i < record->size(); ++i) {
            itemTypes.push_back(record->typeAt(i));
            items.push_back("");
        }
    }
    for (size_t i = 0; i < values.size() && i < slots.size(); ++i) {
        const auto at = static_cast<size_t>(slots[i]);
        if (at < items.size()) {
            items[at] = valueOf(frame, values[i]).text;
        }
    }
    for (size_t i = 0; i < items.size(); ++i) {
        if (!items[i].empty()) {
            continue;
        }
        // An element the template holds: the constant's own.
        slot_t element = 0;
        if (type->code() == TypeCode::Array) {
            element = camel::core::rtdata::fromSlot<::Array *>(constant)->get<slot_t>(i);
        } else if (type->code() == TypeCode::Tuple) {
            element = camel::core::rtdata::fromSlot<::Tuple *>(constant)->get<slot_t>(i);
        } else {
            element = camel::core::rtdata::fromSlot<::Struct *>(constant)->get<slot_t>(i);
        }
        auto text = program_.values.constant(element, itemTypes[i]);
        if (!text) {
            refuse(
                g,
                ref,
                std::format(
                    "{} builds a value of type '{}', and std::cpp cannot write one of its "
                    "elements",
                    describeFunction(g),
                    typeName(type)));
        }
        items[i] = *text;
    }
    std::string list;
    for (size_t i = 0; i < items.size(); ++i) {
        list += (i ? ", " : "") + items[i];
    }
    // A value of one dimension carries the dimension it has, as a constant does (the literal's
    // rule): the elements alone are a value of no rank, and `shape`, `len` and `appendText` all
    // read the rank
    // -- a value of one element would print as the element, which is the one reading it is not.
    // Written as a call, because with an element type an `{n}` can itself stand for
    // (`rt::Array<T>`, a struct of one field) the braced pair is read as one more element.
    //
    // A value of several dimensions is the elements and the shape in one block, and the block is
    // written as both: `rt::Array<double>{{1.0, 2.0, 2.0, 2.0}, {2, 2}}`. The constructor takes
    // the element count from the shape's product (standalone/array.h), so the fold has to write
    // every element; a value that carried the old shape over a shorter run would be read as the
    // first dimension's worth of elements, which is the harder defect to find of the two.
    std::string value = std::format("{}{{{}}}", cppName, list);
    if (type->code() == TypeCode::Array) {
        const auto *array = camel::core::rtdata::fromSlot<::Array *>(constant);
        const size_t rank = array != nullptr ? array->rank() : 0;
        if (rank == 1) {
            value = std::format("{}::shaped({{{}}}, {{{}}})", cppName, list, array->dim(0));
        } else if (rank >= 2) {
            std::string shape;
            for (size_t i = 0; i < rank; ++i) {
                shape += (i > 0 ? ", " : "") + std::to_string(array->dim(i));
            }
            value = cppName + "{{" + list + "}, {" + shape + "}}";
        }
    }
    bind(frame, ref, std::move(value), true, out, "value");
}

void FunctionEmitter::lowerAccess(Frame &frame, gc_node_ref_t ref) {
    const auto *g    = frame.graph;
    const auto norm  = g->view().inputs(ref, PortGroup::Normal);
    const auto with  = g->view().inputs(ref, PortGroup::Context);
    // A member read is written two ways (plan 2.3): a node of the ACCS kind carries the place or
    // the name in its own body, and the operator form (`access::<T, U><at>(x)` by place,
    // `access_key::<T, U><key>(x)` by name, of the prelude) carries it as the call's `with`
    // argument -- a constant the program wrote -- and the value it reads as the one ordinary
    // operand. A record is a C++ aggregate and a tuple a C++ tuple, so neither has a field table at
    // run time: the writer reads the constant here, on the ground the struct form of `:op/idx_str`
    // stands on. A name the struct does not have is the interpreter's own report, FieldNotFound,
    // at this position (`__access_value__`, lib/std/builtin/operators/struct.cpp), not a refusal.
    if (g->view().kindOf(ref) == camel::graph::NodeKind::Oper) {
        const std::string uri = operatorUri(g, ref);
        if (norm.size() != 1 || with.size() != 1) {
            refuse(
                g,
                ref,
                std::format(
                    "'{}' in {} reads no value: a member read takes its place or its name as a "
                    "with argument and the value it reads",
                    uri,
                    describeFunction(g)));
        }
        const gc_node_ref_t input = norm[0];
        const Type *type          = g->node(input)->dataType();
        size_t index              = 0;
        // Which of the two member reads this is says itself: the member argument is a string when
        // the field is named and a number when the place is, so the writer asks that argument's
        // type instead of the operator's URI (design principles 3.7). What the two operators
        // differ in is that parameter, and the refusals below keep their own reasons.
        const camel::runtime::GCNode *memberNode = g->node(with[0]);
        const bool byName = memberNode != nullptr && memberNode->dataType() != nullptr &&
                            memberNode->dataType()->code() == camel::core::type::TypeCode::String;
        if (byName) {
            if (type == nullptr || type->code() != camel::core::type::TypeCode::Struct) {
                refuse(
                    g,
                    ref,
                    std::format(
                        "{} reads a member by name of a value of type '{}', and only a struct has "
                        "fields to read by name",
                        describeFunction(g),
                        typeName(type)));
            }
            const auto key = stringConstantOf(g, with[0]);
            if (!key) {
                refuse(
                    g,
                    ref,
                    std::format(
                        "{} reads a field of {} by a name the program computes, and a record is a "
                        "C++ aggregate with no field table to look that name up in",
                        describeFunction(g),
                        typeName(type)));
            }
            const auto *record = static_cast<const camel::core::type::StructType *>(type);
            const auto found   = record->findField(*key);
            if (!found) {
                cppType(g, input, type);
                frame.values[ref] = CppValue{
                    std::format(
                        "rt::fail({}, {})",
                        program_.sites.siteFor(
                            g,
                            ref,
                            RuntimeDiag::FieldNotFound,
                            std::vector<std::string>{SiteTable::valueMark(0)}),
                        cppStringLiteral(*key)),
                    false};
                return;
            }
            index = *found;
        } else {
            if (type == nullptr || type->code() != camel::core::type::TypeCode::Tuple) {
                refuse(
                    g,
                    ref,
                    std::format(
                        "{} reads an element by place of a value of type '{}', and only a tuple "
                        "has "
                        "elements to read by place",
                        describeFunction(g),
                        typeName(type)));
            }
            const auto *position = g->node(with[0]);
            if (position == nullptr ||
                !(g->view().contains(with[0]) &&
                  g->view().kindOf(with[0]) == camel::graph::NodeKind::Data) ||
                position->dataType() == nullptr ||
                position->dataType()->code() != camel::core::type::TypeCode::Int64) {
                refuse(
                    g,
                    ref,
                    std::format(
                        "{} reads an element of {} by a place the program computes, and a tuple's "
                        "elements are the writer's own member names",
                        describeFunction(g),
                        typeName(type)));
            }
            const int64_t at = camel::core::rtdata::fromSlot<int64_t>(
                g->staticArea()->get<slot_t>(-position->dataIndex));
            const auto *tuple = static_cast<const camel::core::type::TupleType *>(type);
            if (at < 0 || static_cast<size_t>(at) >= tuple->size()) {
                refuse(
                    g,
                    ref,
                    std::format(
                        "{} reads element {} of a value of type '{}', which has no such element",
                        describeFunction(g),
                        at,
                        typeName(type)));
            }
            index = static_cast<size_t>(at);
        }
        cppType(g, input, type);
        frame.values[ref] = CppValue{
            std::format(
                "{}.{}",
                valueOf(frame, input).text,
                program_.values.fieldName(type, index)),
            false};
        return;
    }
}

void FunctionEmitter::lowerCopyValue(Frame &frame, gc_node_ref_t ref) {
    // A copy of a value is that value: values have no identity (design principles 3.5), and every
    // holder of a shared array sees it unchanged (array.h).
    const auto *g     = frame.graph;
    const auto *node  = g->node(ref);
    const auto inputs = g->view().inputs(ref, PortGroup::Normal);
    if (!inputs.empty()) {
        cppType(g, ref, node->dataType());
        frame.values[ref] = valueOf(frame, inputs.front());
    }
}

bool FunctionEmitter::lowerCallValue(
    Frame &frame, gc_node_ref_t ref, Block &out, bool isTailResult, const Tail &tail) {
    // A call of a function value (design principles 2.1): with input 0 is the value,
    // the other `with` inputs and the normal ones its arguments.
    const auto *g   = frame.graph;
    const auto with = g->view().inputs(ref, PortGroup::Context);
    if (with.empty()) {
        refuse(g, ref, std::format("a call in {} has no function", describeFunction(g)));
    }
    if (g == program_.root && ref == program_.entryCall) {
        // The root's call of `main`: a direct call, with the values main captures from the
        // top level (the closure the root builds of them, a BIND). It is the entry call, so it
        // keeps its own activation and is not a tail call, but the function gives its value as a
        // trampoline step all the same.
        const gc_node_ref_t closure = with.front();
        std::string expr =
            std::format("rt::tailRun({}(depth", program_.functionNames.at(program_.entryMain));
        for (gc_node_ref_t arg : g->view().inputs(ref, PortGroup::Normal)) {
            expr += ", " + valueOf(frame, arg).text;
        }
        if (g->view().kindOf(closure) == camel::graph::NodeKind::Bind) {
            for (gc_node_ref_t captured : g->view().inputs(closure, PortGroup::Context)) {
                expr += ", " + valueOf(frame, captured).text;
            }
        }
        bind(frame, ref, expr + "))", false, out, "main");
        return false;
    }
    cppType(g, with.front(), g->node(with.front())->dataType());
    std::string functionText = valueOf(frame, with.front()).text;
    std::vector<std::string> argumentTexts;
    for (gc_node_ref_t arg : g->view().inputs(ref, PortGroup::Normal)) {
        argumentTexts.push_back(valueOf(frame, arg).text);
    }
    for (size_t i = 1; i < with.size(); ++i) {
        argumentTexts.push_back(valueOf(frame, with[i]).text);
    }
    const Type *callType  = g->node(ref)->dataType();
    const auto callResult = program_.values.type(callType);
    if (isTailResult && tail.kind == Tail::Kind::Return && callResult &&
        *callResult == current_->result) {
        // The plan put this call through a value in tail position and the target gives this
        // activation's result: hand the call to the trampoline. A target whose exit turns faults
        // into errors cannot be replaced (its activation opens the boundary), and a function
        // value does not name its target until run time, so that case is asked here.
        const std::string fnName = locals_.unique("tail_fn");
        out.push_back(Stmt::line(std::format("const auto {} = {};", fnName, functionText)));
        std::vector<std::string> names;
        for (const std::string &argument : argumentTexts) {
            const std::string argName = locals_.unique("tail_arg");
            out.push_back(Stmt::line(std::format("const auto {} = {};", argName, argument)));
            names.push_back(argName);
        }
        std::string namesList;
        for (const std::string &name : names) {
            namesList += ", " + name;
        }
        // The target's exit turns faults into errors: its call is the runtime's marked call,
        // which counts it and gives the error value of the call's type (hof.h); an activation
        // that opens the boundary cannot be tail-replaced (design principles 3.6).
        const auto payload = attemptPayloadType(g, ref);
        const std::string boundaryCall =
            payload ? std::format(
                          "rt::attempt<{}>(depth, {}, {}{})",
                          *payload,
                          callSite(g, ref),
                          fnName,
                          namesList)
                    : std::format("{}({}{})", fnName, callDepth(g, ref), namesList);
        Stmt boundaryGuard;
        boundaryGuard.kind = Stmt::Kind::Branch;
        Block boundaryBody;
        if (isVoid(callType)) {
            boundaryBody.push_back(Stmt::line(boundaryCall + ";"));
            boundaryBody.push_back(Stmt::line("return rt::tailValue();"));
        } else {
            boundaryBody.push_back(
                Stmt::line(
                    std::format("return rt::tailValue<{}>({});", current_->result, boundaryCall)));
        }
        boundaryGuard.arms.emplace_back(fnName + ".opensBoundary()", std::move(boundaryBody));
        out.push_back(std::move(boundaryGuard));
        out.push_back(
            Stmt::line(
                std::format(
                    "return rt::tailCall<{}>([=]() -> rt::TailBox<{}> {{ return {}.tail(depth{}); "
                    "}});",
                    current_->result,
                    current_->result,
                    fnName,
                    namesList)));
        return true;
    }
    const auto closure = frame.closures.find(with.front());
    const auto payload = attemptPayloadType(g, ref);
    if (payload && closure != frame.closures.end() && closure->second.first != nullptr &&
        closure->second.first->exitBehavior() ==
            camel::runtime::GraphExitBehavior::FaultsBecomeErrors) {
        // The function value runs a fault boundary (a `try` block's body graph): the call is made
        // through the runtime's marked call, which counts it, catches the faults the body raises
        // and gives the error value of the call's type (docs/design/targets/cpp.cn.md 6; hof.h).
        std::string expr =
            std::format("rt::attempt<{}>(depth, {}, {}", *payload, callSite(g, ref), functionText);
        for (const std::string &a : argumentTexts) {
            expr += ", " + a;
        }
        bind(frame, ref, expr + ")", false, out, "attempt");
        return false;
    }
    std::string expr = std::format("{}({}", functionText, callDepth(g, ref));
    for (const std::string &a : argumentTexts) {
        expr += ", " + a;
    }
    bind(frame, ref, expr + ")", false, out, "call");
    return false;
}

void FunctionEmitter::lowerCast(Frame &frame, gc_node_ref_t ref, Block &out) {
    // A value entering `T?` or `T!` (design principles 3.7), `null` entering `T?`, a failed
    // value passed on with another payload (`->`), a conversion between numbers.
    const auto *g             = frame.graph;
    const gc_node_ref_t input = g->view().inputs(ref, PortGroup::Normal).front();
    const Type *toType        = g->node(ref)->dataType();
    const Type *fromType      = g->node(input)->dataType();
    const std::string to      = cppType(g, ref, toType);
    const CppValue &value     = valueOf(frame, input);
    const std::string from    = isVoid(fromType) ? "void" : cppType(g, input, fromType);
    using camel::core::type::TupleType;
    using camel::core::type::TypeCode;
    const auto *target =
        toType->code() == TypeCode::Tuple ? static_cast<const TupleType *>(toType) : nullptr;
    const auto *source = fromType != nullptr && fromType->code() == TypeCode::Tuple
                             ? static_cast<const TupleType *>(fromType)
                             : nullptr;
    std::string text;
    // A CAST between two struct types of one layout moves nothing (design principles 7.1 and
    // 7.2): an anonymous value enters a named type, and an `as` between named types with the
    // fields in the same order changes the type only. Both are one C++ struct, so there is
    // nothing to write; a conversion that reorders the fields is a FILL, not a CAST.
    const bool sameStruct =
        fromType != nullptr && toType != nullptr && fromType->code() == TypeCode::Struct &&
        toType->code() == TypeCode::Struct && program_.values.sameRepresentation(fromType, toType);
    // A conversion between two arrays is a check of the shape, and nothing else: both types are the
    // same `rt::Array<T>` on this side, so the writer has no bytes to move -- but the interpreter
    // checks the extents when the program runs (design principles 7.4), and a program that says
    // `as f32[2, 3]` of a value that does not hold them faults there. So the check is written, with
    // the type's own text and the position of the conversion, which is the report the interpreter
    // gives (`rt::asShape`, camel/standalone/array.h). A type that leaves an extent open (`f32[?]`)
    // states -1 for it, and that extent is not checked.
    const auto *targetArray = camel::core::type::asArrayType(toType);
    const auto *sourceArray =
        fromType != nullptr ? camel::core::type::asArrayType(fromType) : nullptr;
    const bool checksShape = targetArray != nullptr && sourceArray != nullptr &&
                             !targetArray->anyRank() && !targetArray->extents().empty() &&
                             to == from;
    if (checksShape) {
        std::string extents;
        for (const auto &form : targetArray->extents()) {
            extents += (extents.empty() ? "" : ", ") +
                       std::to_string(form.isConstant() ? form.constant() : -1);
        }
        std::string typeText = toType->toString();
        std::string escaped;
        for (const char c : typeText) {
            escaped += c == '"' || c == '\\' ? std::string("\\") + c : std::string(1, c);
        }
        // The report's own sentence: the diagnostic's words with one slot, which the fault fills
        // with the sentence the interpreter writes (`the array has shape [2]`), so the two reports
        // are one (the site carries the mark the runtime replaces, as `rt::atRow`'s site does).
        const std::vector<std::string> marks{SiteTable::valueMark(0)};
        text = std::format(
            "rt::asShape({}, {{{}}}, \"{}\", {})",
            value.text,
            extents,
            escaped,
            program_.sites.siteFor(g, ref, RuntimeDiag::RuntimeError, marks));
    } else if (to == from || sameStruct) {
        frame.values[ref] = value;
        return;
    } else if (
        targetArray != nullptr && sourceArray == nullptr && targetArray->anyRank() &&
        targetArray->extents().empty()) {
        // A value of the element type entering a slot of `T[..]` becomes the rank-zero array that
        // holds it. It is the one conversion where a value's type goes from `T` to `T[..]`, and the
        // compiler inserts it where a call hands a scalar to a port of an open rank
        // (`Builder::coerceTo` -> `ArrayType::castSlotFrom`, which calls `Array::createRankZero`);
        // only an open rank with no prefix takes such a value (`ArrayType::assignableFrom`), so no
        // other target reaches this branch. Nothing about the value changes (design principles 7.4:
        // a rank-zero array *is* the element -- the same printing, the same comparison), so the
        // generated program writes the one constructor that makes such a value
        // (`rt::Array<T>::element`, camel/standalone/array.h) and `shape` of it is the empty run,
        // as the interpreter's `shape` of a rank-zero value is.
        text = std::format("{}::element({})", to, value.text);
    } else if (
        target != nullptr && target->isNullable() &&
        (isVoid(fromType) || value.text == "rt::Unit{}")) {
        text = std::format("{}{{}}", to); // null
    } else if (
        target != nullptr && target->isFallible() && source != nullptr && source->isFallible()) {
        text = std::format("rt::retag<{}>({})", to, value.text);
    } else if (target != nullptr && (target->isNullable() || target->isFallible())) {
        text = std::format("{}({})", to, value.text);
    } else if (
        fromType != nullptr &&
        (camel::core::type::isNumericScalar(fromType->code()) ||
         fromType->code() == TypeCode::Bool) &&
        (camel::core::type::isNumericScalar(toType->code()) || toType->code() == TypeCode::Bool)) {
        // A conversion between numbers is the C++ conversion of their values. The two
        // reduced-precision types are among them: a static_cast into one of them is the store
        // rounding, and one out of one is exact (include/camel/rt/half.h).
        text = std::format("static_cast<{}>({})", to, value.text);
    } else {
        refuse(
            g,
            ref,
            std::format(
                "{} converts a value of type '{}' to '{}', which std::cpp does not translate yet",
                describeFunction(g),
                typeName(fromType),
                typeName(toType)));
    }
    if (checksShape && liveUses(g, ref) + frame.results.count(ref) == 0) {
        // A conversion that checks a shape is a statement that can stop the program: the check is
        // what reports, and a value nobody reads is not a check nobody may skip. So it is written
        // where it stands and its value is dropped -- losing a value wastes it, losing a check
        // loses the fault it reports (design principles 3.4: a fault is observable).
        out.push_back(Stmt::line(text + ";"));
        frame.values[ref] = CppValue{"", false};
        return;
    }
    frame.values[ref] = CppValue{text, false};
}

// ---- The bottom type ----

bool FunctionEmitter::lowerFail(
    Frame &frame, gc_node_ref_t ref, const std::string &uri, Block &out) {
    if (operatorId(frame.graph, ref) != camel::core::constructedOperators().fail) {
        return false;
    }
    const auto *g = frame.graph;
    // `fail('Kind', message)`: the kind is a constant of the graph -- the tag the program wrote,
    // which is what the fault's report is named after (design principles 3.6) -- and the message
    // is the call's second argument, left out when the kind alone says what went wrong. Both are
    // ordinary arguments now, so both are read from the normal inputs.
    const auto norm = g->view().inputs(ref, PortGroup::Normal);
    std::string kind;
    if (!norm.empty()) {
        const auto *node = g->node(norm[0]);
        if ((g->view().contains(norm[0]) &&
             g->view().kindOf(norm[0]) == camel::graph::NodeKind::Data) &&
            node->dataType() != nullptr &&
            node->dataType()->code() == camel::core::type::TypeCode::String) {
            if (const auto *text = camel::core::rtdata::fromSlot<::String *>(
                    g->staticArea()->get<slot_t>(-node->dataIndex));
                text != nullptr) {
                kind = text->toString();
            }
        }
    }
    if (kind.empty()) {
        refuse(
            g,
            ref,
            std::format(
                "{} fails with a kind that is not a constant, and std::cpp names the report of "
                "the fault after the kind it was written with",
                describeFunction(g)));
    }
    if (norm.empty() || norm.size() > 2) {
        refuse(
            g,
            ref,
            std::format(
                "{} fails with {} arguments, and std::cpp translates the message of a fail",
                describeFunction(g),
                norm.size()));
    }
    const std::string message =
        norm.size() == 2 ? valueOf(frame, norm[1]).text : std::string("\"\"");
    const std::string site = program_.sites.siteForProgramFault(g, ref, kind);
    bind(frame, ref, std::format("rt::fail({}, {})", site, message), false, out, "fail");
    return true;
}

// ---- The operator that calls a function value (hof.h) ----

bool FunctionEmitter::lowerHigherOrder(
    Frame &frame, gc_node_ref_t ref, const std::string &uri, Block &out) {
    // The generated program's own runtime (hof.h) has one entry, the marked call of `attempt`; an
    // operator is it when its declaration says it isolates faults
    // (OperatorSemantics::elementCalls).
    (void)uri;
    const auto *g     = frame.graph;
    const auto *calls = camel::core::OperatorTable::instance().elementCalls(operatorId(g, ref));
    if (calls == nullptr) {
        return false;
    }
    // The marked call of the function value and its arguments (f, args...): the result's
    // payload type is the C++ type of the `T!`'s T. Each call of the function counts as an open
    // call made here.
    const std::string site = program_.sites.siteFor(
        g,
        ref,
        RuntimeDiag::MaxRecursionDepthExceeded,
        {g->name(), std::to_string(program_.recursionLimit)},
        std::to_string(program_.recursionLimit));
    const auto norm               = g->view().inputs(ref, PortGroup::Normal);
    const Type *result            = g->node(ref)->dataType();
    const auto *tagged            = static_cast<const camel::core::type::TupleType *>(result);
    const Type *payload           = tagged->payloadType();
    const std::string payloadType = isVoid(payload) ? "rt::Unit" : cppType(g, ref, payload);
    std::string expr              = std::format("rt::attempt<{}>(depth, {}", payloadType, site);
    for (gc_node_ref_t input : norm) {
        expr += ", " + valueOf(frame, input).text;
    }
    expr += ")";
    bind(frame, ref, std::move(expr), false, out, "attempt");
    return true;
}

} // namespace camel::passes::cpp
