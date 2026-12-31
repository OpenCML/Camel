// Copyright (c) the OpenCML Organization
// SPDX-License-Identifier: MIT

/*
 * The operator semantics of an OPER node of a frozen graph (see operator_instance.h).
 */

#include "camel/runtime/operator_instance.h"
#include "camel/core/resource_semantics.h"

#include "camel/runtime/draft.h"
#include "camel/runtime/reachable.h"

#include "camel/core/node_attrs.h"
#include "camel/core/operator_table.h"
#include "camel/core/rtdata/tuple.h"
#include "camel/core/tags.h"
#include "camel/core/type/base.h"

#include <ostream>
#include <string>
#include <vector>

namespace camel::runtime {

namespace core = camel::core;
namespace type = camel::core::type;

namespace {

/// True for a value that is not an object: nothing can change it in place.
bool isPlainScalar(const type::Type *t) {
    switch (t->code()) {
    case type::TypeCode::Int32:
    case type::TypeCode::Int64:
    case type::TypeCode::Float32:
    case type::TypeCode::Float64:
    case type::TypeCode::Bool:
    // A bf16 or f16 value is a scalar of the language like an f32 (design principles 8.3), and
    // its slot holds its two-byte pattern: a constant of one of them inlines the same way.
    case type::TypeCode::BFloat16:
    case type::TypeCode::Float16:
        return true;
    default:
        return false;
    }
}

/// The value of `ref` when it is a constant: a static DATA node, also behind GATEs. An object
/// (an int array) counts only when every user of the DATA node is a pure operator.
///
/// Read off the view, where the two facts this used to read separately are one question: a GATE's
/// value is its only data input (graph_view.h, section 1), so the gate walk is the existing
/// `kindOf` + `inputs` pair rather than a second walk; and `constantOf` is nullopt for every node
/// that is not a DATA node holding a constant in the static area -- not a node, not DATA, a DATA
/// node on a runtime slot -- which is the three-part condition this function wrote out by hand.
std::optional<slot_t> staticValueOf(
    const camel::graph::GraphView &view, camel::graph::NodeRef ref, const InstanceReads &reads) {
    const auto read = [&](camel::graph::NodeRef at) {
        if (reads.node) {
            reads.node(at);
        }
    };
    read(ref);
    while (view.kindOf(ref) == camel::graph::NodeKind::Gate) {
        const std::span<const camel::graph::NodeRef> in =
            view.inputs(ref, camel::graph::PortGroup::Normal);
        if (in.size() != 1) {
            return std::nullopt;
        }
        ref = in.front();
        read(ref);
    }
    std::optional<slot_t> constant = view.constantOf(ref);
    if (!constant) {
        return std::nullopt;
    }
    const type::Type *t = view.typeOf(ref);
    if (t == nullptr) {
        return std::nullopt;
    }
    if (!isPlainScalar(t)) {
        const auto &table = core::OperatorTable::instance();
        if (reads.users) {
            reads.users();
        }
        // Every reader recomputes the value from the constant, so the constant is not shared with a
        // reader that must see it as it is. A with-argument of an operator that takes it after
        // the ordinary ones is such a reader's operand like any other.
        for (const auto group :
             {camel::graph::PortGroup::Normal, camel::graph::PortGroup::Context}) {
            for (camel::graph::NodeRef user : view.users(ref, group)) {
                if (view.kindOf(user) != camel::graph::NodeKind::Oper ||
                    !table.mayBeRecomputed(view.operatorOf(user))) {
                    return std::nullopt;
                }
            }
        }
    }
    return constant;
}

} // namespace

KernelArguments kernelArgumentsOf(const GCGraph &graph, gc_node_ref_t node) {
    const auto norm = graph.normInputsOf(node);
    const auto with = graph.withInputsOf(node);
    KernelArguments out{{norm.begin(), norm.end()}, {with.begin(), with.end()}};
    if (graph.node(node)->kind == GCNodeKind::Oper) {
        core::joinKernelArguments(graph.nodeBodyAs<GCOperBody>(node)->uri(), out.norm, out.with);
    }
    return out;
}

KernelArguments kernelArgumentsOf(const GraphDraft &draft, gc_node_ref_t node) {
    const auto norm = draft.normInputsOf(node);
    const auto with = draft.withInputsOf(node);
    KernelArguments out{{norm.begin(), norm.end()}, {with.begin(), with.end()}};
    const DraftNodeHeader *header = draft.header(node);
    if (header != nullptr && header->kind == GCNodeKind::Oper) {
        core::joinKernelArguments(
            reinterpret_cast<const GCOperBody *>(draft.payloadOf(node).data())->uri(),
            out.norm,
            out.with);
    }
    return out;
}

std::optional<core::sem::IndexedInstance>
instanceOf(
    const camel::graph::GraphView &view, camel::graph::NodeRef node, const InstanceReads &reads) {
    if (!view.contains(node) || view.kindOf(node) != camel::graph::NodeKind::Oper) {
        return std::nullopt;
    }
    std::vector<type::Type *> norm, with;
    std::vector<type::StaticArg> statics;
    // The instance is asked about the arguments in kernel order: the ordinary ones and then the
    // context ones, with the statics in the same order.
    for (const auto group : {camel::graph::PortGroup::Normal, camel::graph::PortGroup::Context}) {
        for (camel::graph::NodeRef in : view.inputs(node, group)) {
            type::Type *t = const_cast<type::Type *>(view.typeOf(in));
            if (t == nullptr) {
                return std::nullopt;
            }
            (group == camel::graph::PortGroup::Normal ? norm : with).push_back(t);
            if (reads.node) {
                reads.node(in);
            }
            statics.emplace_back(staticValueOf(view, in, reads));
        }
    }
    const camel::core::OperatorTable &table = core::OperatorTable::instance();
    const core::OperId oper                 = view.operatorOf(node);
    core::joinKernelArguments(table.uri(oper), norm, with);
    return core::sem::instantiate(
        oper,
        core::sem::InstanceContext{.norm = norm, .with = with, .statics = statics});
}

std::optional<core::sem::IndexedInstance> instanceOf(const GCGraph &graph, gc_node_ref_t node) {
    // Thin: a frozen graph is read through the view every other reader of this file uses, so the
    // facts and the guard above have one body and this signature only names the adapter.
    return instanceOf(graph.view(), static_cast<camel::graph::NodeRef>(node));
}

std::optional<core::sem::ReorderFreedom> reorderFreedomOf(
    const camel::graph::GraphView &view, camel::graph::NodeRef node,
    const core::sem::NumericPolicy &policy) {
    const auto instance = instanceOf(view, node);
    if (!instance || instance->law == core::sem::kNoLaw) {
        return std::nullopt;
    }
    const core::sem::OperatorSemantics *s =
        core::OperatorTable::instance().semantics(view.operatorOf(node));
    // instantiate validated the law's index against these semantics.
    return core::sem::reorderFreedom(
        s->laws[instance->law],
        view.effectivePermissionsOf(node, policy),
        policy);
}

std::optional<core::sem::ReorderFreedom>
reorderFreedomOf(const GCGraph &graph, gc_node_ref_t node, const core::sem::NumericPolicy &policy) {
    // Thin, for the same reason as the overload above.
    return reorderFreedomOf(graph.view(), static_cast<camel::graph::NodeRef>(node), policy);
}

namespace {

std::string jsonString(std::string_view text) {
    std::string out = "\"";
    for (char c : text) {
        switch (c) {
        case '"':
            out += "\\\"";
            break;
        case '\\':
            out += "\\\\";
            break;
        case '\n':
            out += "\\n";
            break;
        default:
            out += c;
        }
    }
    return out + "\"";
}

/// The lines of `text` as a JSON list of strings.
std::string jsonLines(std::string_view text) {
    std::string out = "[";
    size_t start    = 0;
    while (start < text.size()) {
        size_t end = text.find('\n', start);
        end        = end == std::string_view::npos ? text.size() : end;
        out += (out.size() > 1 ? "," : "") + jsonString(text.substr(start, end - start));
        start = end + 1;
    }
    return out + "]";
}

std::string freedomJson(const core::sem::ReorderFreedom &f) {
    std::string out = "[";
    for (const auto &[on, name] :
         {std::pair{f.regroup, "regroup"},
          std::pair{f.permute, "permute"},
          std::pair{f.blockIdentity, "block_identity"},
          std::pair{f.contract, "contract"},
          std::pair{f.changePrecision, "change_precision"}}) {
        if (on) {
            out += (out.size() > 1 ? "," : "") + jsonString(name);
        }
    }
    return out + "]";
}

} // namespace

void dumpOperatorInstances(const Program &program, std::ostream &os) {
    const auto &table = core::OperatorTable::instance();
    for (auto *graph : collectReachableGraphs(program)) {
        for (gc_node_ref_t ref = 0; ref < graph->nodeCount(); ++ref) {
            if (graph->node(ref)->kind != GCNodeKind::Oper) {
                continue;
            }
            const core::OperId id                 = graph->nodeBodyAs<GCOperBody>(ref)->oper;
            const core::sem::OperatorSemantics *s = table.semantics(id);
            if (s == nullptr || !s->indexing) {
                continue;
            }
            std::string line    = "{\"graph\":" + jsonString(graph->name()) +
                                  ",\"node\":" + std::to_string(ref) +
                                  ",\"uri\":" + jsonString(table.uri(id)) +
                                  ",\"key\":" + jsonString(s->key.toString());
            const auto instance = instanceOf(*graph, ref);
            line += ",\"instance\":" +
                    (instance ? jsonLines(core::sem::toString(*instance, s)) : std::string("null"));
            const camel::core::tag::Facts facts = camel::core::tag::factsOf(*graph, ref);
            if (facts.permissions != 0) {
                line +=
                    ",\"permissions\":" + jsonString(core::sem::permissionsText(facts.permissions));
            }
            if (facts.tags != 0) {
                line += ",\"attrs\":" + jsonString(core::attr::text(facts.tags));
            }
            if (const auto freedom = reorderFreedomOf(*graph, ref)) {
                line += ",\"freedom\":" + freedomJson(*freedom);
            }
            os << "INSTANCE " << line << "}\n";
        }
    }
}

} // namespace camel::runtime
