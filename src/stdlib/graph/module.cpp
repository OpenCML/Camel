// Copyright (c) the OpenCML Organization
// SPDX-License-Identifier: MIT

/*
 * The graph module: a program as a value. It reads the graphs of a Program (the Program the
 * running program was compiled to, or one a pass is given) and, in later commits, builds a new
 * one through a transaction. Every read is pure: a Program is an immutable snapshot.
 */

#include "camel/core/operator_table.h"
#include "camel/core/type/native.h"
#include "camel/graph/nodekind.h"
#include "facts.h"
#include "handle.h"
#include "read.h"
#include "regionkind.h"
#include "txn.h"

#include "camel/core/context/context.h"
#include "camel/core/module/builtin.h"
#include "camel/core/operator_traits.h"
#include "camel/core/resource_semantics.h"
#include "camel/core/rtdata/func.h"
#include "camel/core/rtdata/tagged.h"
#include "camel/core/rtdata/variant.h"
#include "camel/core/type/composite/tuple.h"
#include "camel/core/type/enum.h"
#include "camel/core/type/resolver.h"
#include "camel/execute/executor.h"
#include "camel/execute/pass/base.h"
#include "camel/runtime/graph.h"
#include "camel/runtime/program_fwd.h"

#include "registrations.gen.h"
#include <optional>

using namespace camel::core::context;
using namespace camel::core::module;
using namespace camel::core::type;
using camel::graphmod::effectsType;
using camel::graphmod::factKernels;
using camel::graphmod::footprintType;
using camel::graphmod::HandleKind;
using camel::graphmod::HandleType;
using camel::graphmod::nodeFactType;
using camel::graphmod::nodeKindType;
using camel::graphmod::readKernels;
using camel::graphmod::regionKindType;
using camel::graphmod::txnKernels;

namespace {

namespace mm     = camel::core::mm;
namespace rtdata = camel::core::rtdata;
using camel::core::rtdata::Variant;

constexpr HandleKind kHandleKinds[] = {
    HandleKind::Program,
    HandleKind::Graph,
    HandleKind::Node,
    HandleKind::Region,
    HandleKind::TypeRef,
    HandleKind::Op,
    HandleKind::Tag,
};

slot_t equalHandles(ArgsView &norm) {
    using camel::core::rtdata::Object;
    auto *a = norm.get<Object *>(0);
    auto *b = norm.get<Object *>(1);
    return rtdata::toSlot<rtdata::Bool>(a == b || a->equals(b, norm.type(0)));
}
slot_t eqKernel(ArgsView &, ArgsView &norm, Context &) { return equalHandles(norm); }
slot_t neKernel(ArgsView &, ArgsView &norm, Context &) {
    return rtdata::toSlot<rtdata::Bool>(!rtdata::fromSlot<rtdata::Bool>(equalHandles(norm)));
}

slot_t idKernel(ArgsView &, ArgsView &norm, Context &) {
    const auto *handle = norm.get<camel::graphmod::Handle *>(0);
    // A node's id is its *canonical* number (design principles 10.4): the position it has in the
    // order `nodes` gives, which the graph's structure decides. A node of a draft has none, and
    // `nodeCanonicalNumber` refuses the reading rather than answer the place the node holds in the
    // draft -- that place is the order the nodes were made in and the commit replaces it.
    if (handle->kind() == HandleKind::Node) {
        return rtdata::toSlot<rtdata::Int64>(
            static_cast<int64_t>(camel::graphmod::nodeCanonicalNumber(handle)));
    }
    return rtdata::toSlot<rtdata::Int64>(
        handle->kind() == HandleKind::Graph ? static_cast<int64_t>(toValue(handle->graph()))
                                            : static_cast<int64_t>(handle->index()));
}

/// The number a handle was *created* with: the GraphId, the NodeId or the OperId. That is spelling
/// -- it says the order the program was written in -- so the operator's spec declares `spelling`
/// and only a body whose type writes the capability reaches it (design principles 10.4).
slot_t creationIdKernel(ArgsView &, ArgsView &norm, Context &) {
    const auto *handle = norm.get<camel::graphmod::Handle *>(0);
    return rtdata::toSlot<rtdata::Int64>(
        handle->kind() == HandleKind::Graph ? static_cast<int64_t>(toValue(handle->graph()))
                                            : static_cast<int64_t>(handle->index()));
}

/// Explicitly selected pass preservation comparison. Generic invocation does not infer it
/// from a function-to-function type. Structural and effect-credential admission remain active.
slot_t checkPassBoundaryKernel(ArgsView &, ArgsView &norm, Context &ctx) {
    const auto *before = norm.get<::Function *>(0);
    const auto *after  = norm.get<::Function *>(1);
    if (checkPassBoundary(
            ctx.shared_from_this(),
            "graph::check_pass_boundary (selected)",
            *before,
            *after)) {
        return rtdata::makeErrorAt(
            std::source_location::current(),
            "PassBoundary",
            "selected pass boundary check failed",
            "<graph::check_pass_boundary>");
    }
    return rtdata::makeOkAt(
        std::source_location::current(),
        rtdata::toSlot(norm.get<::Function *>(1)),
        TupleType::fallible(norm.type(1)));
}

class GraphExecutor final : public Executor {
  public:
    explicit GraphExecutor(context_ptr_t ctx) : Executor(std::move(ctx), kernels()) {}

  private:
    static std::unordered_map<std::string, operator_t> kernels() {
        auto out = readKernels();
        out.insert(txnKernels().begin(), txnKernels().end());
        out.insert(factKernels().begin(), factKernels().end());
        out.emplace("eq", eqKernel);
        out.emplace("ne", neKernel);
        out.emplace("id", idKernel);
        out.emplace("creation_id", creationIdKernel);
        out.emplace("check_pass_boundary", checkPassBoundaryKernel);
        return out;
    }
};

class GraphModule final : public BuiltinModule {
  public:
    explicit GraphModule(context_ptr_t ctx) : BuiltinModule("graph", std::move(ctx)) {
        for (HandleKind kind : kHandleKinds) {
            camel::core::type::registerNativeType(
                "graph",
                camel::graphmod::handleKindName(kind),
                HandleType::get(kind));
        }
        camel::core::type::registerNativeType("graph", "NodeKind", nodeKindType());
        camel::core::type::registerNativeType("graph", "RegionKind", regionKindType());
        // The type of the value `effects` gives: a structural type has no name of its own, and
        // the declaration of `effects` names its result.
        camel::core::type::registerNativeType("graph", "Effects", effectsType());
        // The type of the value `footprint` gives: a structural type whose fields are `writes`,
        // `unknown` and `external`, named by the declaration of `footprint` in stdlib/graph.cml.
        camel::core::type::registerNativeType("graph", "Footprint", footprintType());
        // The type of one node record `describe` gives: a structural type the graph module builds,
        // exported under this name by the declaration of `NodeFact` in stdlib/graph.cml.
        camel::core::type::registerNativeType("graph", "NodeFact", nodeFactType());
        // `Draft<F>`: the draft an edit block opens on a function of type `F`. It is the graph
        // handle -- the kernels take it as they take a graph -- and carries `F`, which is the type
        // its commit hands back. Registered without one: a declaration that states one (`Draft<F>`)
        // asks this entry for the draft of that function type.
        //
        // It is registered after every other type of the module, and it must not need the order:
        // the module's registration is one sequence, and a type that read the table while the
        // sequence was still being written could take the operator declarations after it down with
        // it (a block that commits then finds `graph:commit` unregistered and aborts). The handle
        // this names is built from the type alone (`HandleType::ofDraft`), so where it sits in the
        // sequence decides nothing.
        camel::core::type::registerNativeType("graph", "Draft", HandleType::ofDraft(nullptr));
        // The signatures C++ computes (standard library conventions 2): the four operators of a
        // function value take the type of an argument, so a declaration cannot express them.
        // Everything else is declared in stdlib/graph.cml, including the per-sample-type
        // `constant` and `add_constant`.
        // `==` of the handle types is declared in stdlib/graph.cml (design principles 6.3): two
        // handles are equal when they name the same thing of the same Program, and `!=` is
        // `!(==)` on that declaration -- the graph holds the equality and the negation, as it
        // does for an array or a tuple. `operator !=` cannot be declared
        // (OperatorNotOverloadable), and `__neq__` needs no entry here: an entry in that group
        // is what answers `!=` when the `==` is a Camel function the compiler cannot negate,
        // which a declared handle operator is not. `==` is default imported so that an importer
        // of `graph` finds it among a type's operators without naming it.
        exportDefaultImportRef("__eq__");
    }

    bool load() override {
        if (loaded_)
            return true;
        ::camel::registrations::graph::installExecutorFactories(context_);
        // The purity of every operator (design principles 3.3): a Program is immutable. The
        // names are the ones stdlib/graph.cml declares; `eq`/`ne` belong to the operator groups
        // (`==` is declared, `!=` stays in C++) and `current`/`id` to the read side.
        auto &table = camel::core::OperatorTable::instance();
        table.declare(
            "graph",
            {
                // the reads: a Program is not changed by them
                {"graphs", true},
                {"check_pass_boundary", true},
                {"name", true},
                {"size", true},
                {"recursive", true},
                {"sequence_use", true},
                {"subscript_form", true},
                {"nodes", true},
                {"nodes_before_edits", true},
                {"params", true},
                {"exit", true},
                // A draft's own fields are read the way the graph they are fields of is: reading
                // one changes nothing.
                {"draft_exit", true},
                {"draft_ports", true},
                {"inputs", true},
                {"with_inputs", true},
                {"sync_inputs", true},
                {"order_inputs", true},
                {"users", true},
                {"alive", true},
                {"value_users", true},
                {"is_constant", true},
                {"constant_bytes", true},
                {"bit_pattern", true},
                {"kind", true},
                {"op", true},
                {"op_name", true},
                {"is_pure", true},
                {"relative_cost", true},
                {"may_be_recomputed", true},
                {"fresh_result", true},
                {"may_fault", true},
                {"runs_for_its_effect", true},
                {"may_be_rearranged", true},
                {"type_of", true},
                {"type_name", true},
                {"callee", true},
                {"tags", true},
                {"declaration_tags", true},
                {"declaration_tag_names", true},
                {"tag_name", true},
                {"tag_graphs", true},
                {"rule_of", true},
                {"is_anchor", true},
                {"is_written_slot", true},
                {"reads_written_slot", true},
                {"attributes_merge", true},
                {"ungated", true},
                {"reaches", true},
                {"recursive_graph", true},
                {"control_regions", true},
                {"origin", true},
                {"show", true},
                {"region_of", true},
                {"region_kind", true},
                {"region_parent", true},
                // the value's type: the program itself, the number a handle is known by, the
                // constant a node holds, and the facts
                {"id", true},
                {"creation_id", true},
                {"constant", true},
                {"effects", true},
                {"effects_function", true},
                {"describe", true},
                {"same", true},
                {"shape_text", true},
                {"shape_dims", true},
                {"permissions", true},
                {"range", true},
                {"footprint", true},
                {"commute", true},
                {"terminates", true},
                // equality of two handles
                {"eq", true},
                {"ne", true},
                // A query of a draft reads the draft the handle it is handed names (declared
                // below): that access is what orders it before the `commit` which writes the
                // draft, so a pass may not recompute, merge or drop it in its place. Purity
                // answers the other question -- whether it writes -- and a read writes nothing,
                // so reading a draft does not make an operator impure (design principles 3.3).
                {"open", false},
                {"replace", false},
                {"replace_input", false},
                {"equate", false},
                {"writings", true},
                {"same_value", true},
                {"erase", false},
                {"merge_attributes", false},
                {"commit", false},
                {"eval", false},
                {"order", false},
                {"inline", false},
                {"inline_call", false},
                {"outline", false},
                {"fuse", false},
                {"add_param", false},
                {"graph_of", true},
                // The read beside the edits: whether a call is of the graph being edited, the
                // question `inline_call` refuses a recursive call over. It changes no draft.
                {"callee_is_self", true},
                {"add_constant", false},
                // A draft's own fields are written the way its nodes are: `d.exit = n` and
                // `d.ports = ps` change the draft and nothing outside the program.
                {"set_draft_exit", false},
                {"set_draft_ports", false},
                {"set_draft_port", false},
            });
        // What an edit touches (docs/design/graph-editing/edit.cn.md 3): the draft, whose
        // value the node it names belongs to. The draft is not an argument of an edit -- a handle
        // read through it is enough to say which one -- so the resource is the handle each operand
        // is, and the access says the edit changes the draft that handle names. Two edits of one
        // node therefore keep the order they are written in, and an edit that names a node of a
        // published graph declares a write of a resource no read conflicts with -- the fault each
        // edit states is what refuses it, not an order edge.
        {
            using camel::core::sem::AccessMode;
            using camel::core::sem::operandAccess;
            using camel::core::sem::Resource;
            using camel::core::sem::ResourceClass;
            using camel::core::sem::ResourceSpec;
            // The edit's own answer to "where does the draft live": the handle it is given. A
            // handle's identity is the value node, so the name is the one the class needs to be
            // one class of thing, not a type the language can write.
            const auto drafts = [](std::initializer_list<uint8_t> operands) {
                ResourceSpec spec;
                for (const uint8_t operand : operands) {
                    spec.accesses.push_back(operandAccess(
                        ResourceClass::Handle,
                        operand,
                        AccessMode::ReadModifyWrite,
                        camel::core::sem::kGraphDraftResourceName));
                }
                return spec;
            };
            table.declareResources(
                "graph",
                {
                    {"replace", drafts({0, 1})},
                    {"replace_input", drafts({0, 1, 2})},
                    {"equate", drafts({0, 1})},
                    {"erase", drafts({0})},
                    {"merge_attributes", drafts({0, 1})},
                    {"eval", drafts({0})},
                    {"order", drafts({0, 1})},
                    {"inline", drafts({0})},
                    {"inline_call", drafts({0})},
                    {"outline", drafts({0})},
                    {"fuse", drafts({0})},
                    {"add_param", drafts({0})},
                    {"add_constant", drafts({0})},
                    // A draft's own fields: `d.exit = n` writes the draft through the node it names
                    // and the draft it is a node of; `d.ports = ps` and `d.ports[i] = n` write the
                    // draft through the draft's handle and the node they name (the list's nodes
                    // are values the caller already read from the draft).
                    {"set_draft_exit", drafts({0, 1})},
                    {"set_draft_ports", drafts({0})},
                    {"set_draft_port", drafts({0, 2})},
                    {"commit", drafts({0})},
                });
            // What `open` touches: the draft it makes, which is the graph handle the edits above
            // then name. It reads the function value it is handed (a value, not a resource) and
            // writes nothing outside the program, so its whole statement is what it allocates.
            ResourceSpec opensDraft;
            opensDraft.allocates = Resource{
                .cls  = ResourceClass::Handle,
                .name = camel::core::sem::kGraphDraftResourceName};
            table.declareResources("graph", {{"open", opensDraft}});
            // What a query of a draft reads: the draft the handle it is handed names, when that
            // handle names one (`docs/design/graph-editing/edit.cn.md` 1: queries and edits are
            // ordered by the resources they read and write). The access is a `Read` of the class an
            // edit writes, so a query of the draft `d` keeps its place before the `commit` that
            // writes `d` -- the order the block's own statements were written in -- and nothing
            // else decides it. The declaration does not make the operator impure: a read writes
            // nothing (`operator_table.cpp`, check 2). A handle of a published graph names no draft
            // any edit writes, so its read conflicts with nothing and a pass may still recompute,
            // merge or move it.
            ResourceSpec readsDraft;
            readsDraft.accesses.push_back(operandAccess(
                ResourceClass::Handle,
                0,
                AccessMode::Read,
                camel::core::sem::kGraphDraftResourceName));
            // Every query reads the graph it is handed, whether a draft or a published graph: the
            // access is to the readonly `graph` resource, inferred rather than written at the
            // call, so the type says the answer depends on how the function was written. A caller
            // imports this module's resource as `graph::graph`, so that is the ambient name its
            // promise names; the bare `graph` names the resource only inside this module.
            readsDraft.accesses.push_back(ambientAccess(
                "graph::graph",
                AccessMode::Read,
                camel::core::sem::ResourceModifiers{.readonly = true}));
            // `commute` is asked of two nodes: it reads the draft each handle names, the access
            // `readsDraft` states for the one handle a query of a node is handed, and the graph.
            // A declaration that names both operands (`uses [a, b, graph]`) names the accesses
            // this record states; a record that named only the first would promise less than the
            // declaration does, and the operator's record is the one a call is measured by.
            ResourceSpec readsDraftOfBoth = readsDraft;
            readsDraftOfBoth.accesses.push_back(operandAccess(
                ResourceClass::Handle,
                1,
                AccessMode::Read,
                camel::core::sem::kGraphDraftResourceName));
            table.declareResources(
                "graph",
                {
                    {"graphs", readsDraft},
                    {"nodes", readsDraft},
                    {"nodes_before_edits", readsDraft},
                    {"params", readsDraft},
                    {"exit", readsDraft},
                    // A draft's own fields are reads of the draft its handle names, the same read
                    // `exit` and `params` make: they keep their place before the commit.
                    {"draft_exit", readsDraft},
                    {"draft_ports", readsDraft},
                    {"inputs", readsDraft},
                    {"with_inputs", readsDraft},
                    {"sync_inputs", readsDraft},
                    {"order_inputs", readsDraft},
                    {"users", readsDraft},
                    {"alive", readsDraft},
                    {"value_users", readsDraft},
                    {"is_constant", readsDraft},
                    {"constant_bytes", readsDraft},
                    {"bit_pattern", readsDraft},
                    {"kind", readsDraft},
                    {"op", readsDraft},
                    {"op_name", readsDraft},
                    {"is_pure", readsDraft},
                    {"relative_cost", readsDraft},
                    {"may_be_recomputed", readsDraft},
                    {"fresh_result", readsDraft},
                    {"may_fault", readsDraft},
                    {"runs_for_its_effect", readsDraft},
                    {"may_be_rearranged", readsDraft},
                    {"type_of", readsDraft},
                    {"type_name", readsDraft},
                    {"callee", readsDraft},
                    {"callee_is_self", readsDraft},
                    {"tags", readsDraft},
                    {"declaration_tags", readsDraft},
                    {"declaration_tag_names", readsDraft},
                    {"tag_name", readsDraft},
                    {"tag_graphs", readsDraft},
                    {"rule_of", readsDraft},
                    {"is_anchor", readsDraft},
                    {"is_written_slot", readsDraft},
                    {"region_of", readsDraft},
                    {"region_kind", readsDraft},
                    {"region_parent", readsDraft},
                    {"id", readsDraft},
                    {"constant", readsDraft},
                    {"effects", readsDraft},
                    {"shape_text", readsDraft},
                    {"shape_dims", readsDraft},
                    {"permissions", readsDraft},
                    {"range", readsDraft},
                    {"footprint", readsDraft},
                    {"writings", readsDraft},
                    {"commute", readsDraftOfBoth},
                    {"same_value", readsDraftOfBoth},
                    {"terminates", readsDraft},
                });
            // The remaining queries and the graph a function value is: they read the readonly
            // `graph` resource and no draft operand. `size` and `recursive` take either a handle or
            // a function value under one operator; `effects_function` is the function-value form of
            // `effects`, whose handle form also reads the draft it is handed.
            ResourceSpec readsGraph;
            readsGraph.accesses.push_back(ambientAccess(
                "graph::graph",
                AccessMode::Read,
                camel::core::sem::ResourceModifiers{.readonly = true}));
            table.declareResources(
                "graph",
                {
                    {"graph_of", readsGraph},
                    {"recursive_graph", readsGraph},
                    {"size", readsGraph},
                    {"recursive", readsGraph},
                    {"sequence_use", readsGraph},
                    {"subscript_form", readsGraph},
                    {"effects_function", readsGraph},
                    {"describe", readsGraph},
                    {"same", readsGraph},
                    {"reads_written_slot", readsGraph},
                    {"attributes_merge", readsGraph},
                    {"ungated", readsGraph},
                    {"reaches", readsGraph},
                    {"control_regions", readsGraph},
                });
        }
        // What the operators that read the *spelling* of the program say about themselves (design
        // principles 10.4): a graph's or a function's name, a node's source position, the text it
        // shows, and the number it was created with. Declared here, once, the way an operator's
        // accesses are, so a body that calls one is measured as reading the spelling and a
        // declaration that does not write `spelling` is refused. `nodes`, `id`, `op_name`,
        // `type_name` and `tag_name` are not here: they answer the canonical order and the
        // operator's or type's declared name, which the program does not spell.
        {
            camel::core::sem::ResourceSpec readsTheSpelling;
            readsTheSpelling.spelling = true;
            // The same imported ambient name as the other two graph reads: `graph::graph`.
            readsTheSpelling.accesses.push_back(
                camel::core::sem::ambientAccess(
                    "graph::graph",
                    camel::core::sem::AccessMode::Read,
                    camel::core::sem::ResourceModifiers{.readonly = true}));
            table.declareResources(
                "graph",
                {
                    {"name", readsTheSpelling},
                    {"origin", readsTheSpelling},
                    {"show", readsTheSpelling},
                    {"creation_id", readsTheSpelling},
                });
        }
        loaded_ = true;
        return true;
    }
};

} // namespace

extern "C" Module *camel_module_create_graph(Context *ctx) {
    return new GraphModule(ctx->shared_from_this());
}

// The executor factory of this module: the protocol it answers and how its executor is built. The
// table generated from this macro registers it when the module loads.
CAMEL_EXECUTOR_FACTORY(graph, "graph", [](::camel::core::context::context_ptr_t ctx) {
    return std::make_shared<GraphExecutor>(ctx);
});
