// Copyright (c) the OpenCML Organization
// SPDX-License-Identifier: MIT

/*
 * The free functions the GIR builder is written in terms of: the helper functions that were
 * local to builder.cpp, shared by the source files the builder is now split into. They are
 * inline because every one of those files may use them; nothing outside src/compile/gir
 * includes this header.
 *
 * Include it after builder.h: the signatures name the aliases that header declares
 * (graph_set_ptr_t and the rest).
 */

#pragma once

#include "builder_support.h"
#include "camel/runtime/node_operator.h"

#include "camel/compile/gct.h"
#include "camel/compile/gir/static_function.h"
#include "camel/core/loop_kind.h"
#include "camel/core/numeric_convert.h"
#include "camel/core/operator_names.h"
#include "camel/core/operator_table.h"
#include "camel/core/operator_traits.h"
#include "camel/core/rtdata/string.h"
#include "camel/core/type/collection.h"
#include "camel/core/type/composite/array.h"
#include "camel/core/type/composite/func.h"
#include "camel/core/type/composite/stream.h"
#include "camel/core/type/composite/struct.h"
#include "camel/core/type/composite/tuple.h"
#include "camel/core/type/other.h"
#include "camel/core/type/typevar.h"
#include "camel/execute/entry_args.h"
#include "camel/execute/fault_isolation.h"
#include "camel/facts/arrangeable.h"
#include "camel/graph/oper_shape.h"
#include "camel/runtime/control.h"
#include "camel/runtime/graph.h"
#include "camel/utils/log.h"
#include "camel/utils/scope.h"
#include "camel/utils/str.h"
#include "camel/utils/type.h"
#include "core/module/entity_internal.h"

#include <algorithm>
#include <atomic>
#include <cctype>
#include <cstddef>
#include <cstdint>
#include <format>
#include <functional>
#include <optional>
#include <stdexcept>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace camel::compile::gir {

// These helpers were written against the namespaces builder.cpp brought in at global scope;
// they are named here so that the header stands on its own inside the namespace.
using namespace camel::core::error;
using namespace camel::core::context;
using namespace camel::core::module;
using namespace camel::core::data;
using namespace camel::core::type;

constexpr std::size_t kSourceContextExtraIndex = 3;

inline bool isVoidGraphExitType(Type *type) {
    return type == nullptr || type == Type::Void() || type->code() == TypeCode::Void;
}

/// Whether pulling a stream of this type reaches a resource (`T.. uses fs`): a concrete `pure`
/// signature reaches nothing, and an open `T..` or a concrete `uses` signature is an effect.
inline bool streamTouchesResource(const StreamType *stream) {
    if (stream == nullptr) {
        return false;
    }
    const camel::core::sem::ResourceSignature &sig = stream->resources();
    return sig.mode != camel::core::sem::ResourceSignature::Mode::Concrete || !sig.pure();
}

/// The streams among the components of an iteration space: a stream, or the stream members of a
/// tuple the space is made of (`for x in (s, r)`). An array, a range or a scalar carries no stream
/// and therefore no resource of its own.
template <typename F> void forEachStreamInSpace(Type *type, F &&f) {
    if (type == nullptr) {
        return;
    }
    if (type->code() == TypeCode::Stream) {
        f(static_cast<StreamType *>(type));
        return;
    }
    if (type->code() == TypeCode::Tuple) {
        auto *tuple = static_cast<TupleType *>(type);
        for (size_t i = 0; i < tuple->size(); ++i) {
            forEachStreamInSpace(tuple->typeAt(i), f);
        }
    }
}

/// Whether any stream of an iteration space reaches a resource. This is the question a consumer
/// node's footprint and the effect ordering ask of the space it reads; the compile-side and
/// runtime walks both spell their answer through it.
inline bool spaceTouchesResource(Type *type) {
    bool touches = false;
    forEachStreamInSpace(type, [&](const StreamType *stream) {
        touches = touches || streamTouchesResource(stream);
    });
    return touches;
}

/// Whether a LOOP with an iterable form or an EACH consumes a stream that reaches a resource. The
/// stream is the space the loop reads (norm input 0); its resource is the pull's resource, so the
/// consumer node carries it as its own footprint.
inline bool iterableStreamTouchesResource(node_handle_t node) {
    const runtime::GCNodeKind kind = nodeKindOf(node);
    bool iterates                  = kind == runtime::GCNodeKind::Each;
    if (kind == runtime::GCNodeKind::Loop) {
        const std::span<const std::byte> payload = nodeDraftOf(node)->payloadOf(nodeIdOf(node));
        if (payload.size() < sizeof(runtime::GCLoopBody)) {
            return false;
        }
        const auto *body = reinterpret_cast<const runtime::GCLoopBody *>(payload.data());
        iterates         = camel::core::loopHasIterable(body->kind);
    }
    if (!iterates) {
        return false;
    }
    const auto inputs = normInputsOf(node);
    if (inputs.empty()) {
        return false;
    }
    return spaceTouchesResource(nodeTypeOf(nodeDraftOf(node)->ref(inputs.front())));
}

inline runtime::GCFillKind fillKindForType(Type *type) {
    GUARD(type != nullptr, "FILL type cannot be null.");
    switch (type->code()) {
    case TypeCode::Tuple:
        return runtime::GCFillKind::Tuple;
    case TypeCode::Array:
        return runtime::GCFillKind::Array;
    case TypeCode::Struct:
        return runtime::GCFillKind::Struct;
    default:
        throw std::runtime_error(std::format("Unsupported FILL type '{}'.", type->toString()));
        return runtime::GCFillKind::Tuple;
    }
}

/// The id of the operator an OPER node stands for, `kNoOper` for a node that names none (defined
/// below, beside `isCopyNode`).
inline camel::core::OperId operIdOf(node_handle_t node);

/// Which construction a node states, if it states one: `:op/fill` says it by being that operator,
/// and the type it makes then gives the kind (`fillKindForType`). Everything that reads a
/// construction back asks this rather than the operator.
inline std::optional<runtime::GCFillKind> constructionKindOf(node_handle_t node, const Type *type) {
    if (node == nullptr || type == nullptr) {
        return std::nullopt;
    }
    if (operIdOf(node) != camel::core::constructedOperators().fill) {
        return std::nullopt;
    }
    return fillKindForType(const_cast<Type *>(type));
}

/// The components a construction writes, as (component, value) in the order it writes them: the
/// i-th value fills the component its `with` argument names, or component i when the call states
/// none (`fillPayloadOf`). Components the template supplies are in neither: they are constants of
/// the construction, not values of it.
inline std::vector<std::pair<size_t, node_handle_t>> constructionValuesOf(node_handle_t node) {
    std::vector<std::pair<size_t, node_handle_t>> values;
    if (node == nullptr) {
        return values;
    }
    const auto fill = camel::runtime::fillPayloadOf(*nodeDraftOf(node), nodeIdOf(node));
    if (!fill.has_value()) {
        return values;
    }
    values.reserve(fill->values.size());
    for (size_t i = 0; i < fill->values.size(); ++i) {
        values.emplace_back(
            static_cast<size_t>(fill->slotOf(i)),
            nodeDraftOf(node)->ref(fill->values[i]));
    }
    return values;
}

/// True when `node` is the subscript's operator word: the DREF an element read (`x[i]`) writes.
/// The question is asked of the operator's own identity (`isSubscriptOperatorGroup`), which the
/// operator table answers, so no reader of a node states the reserved name itself.
inline bool isSubscriptOperatorNode(const GCT::Node *node) {
    return node != nullptr && node->type() == GCT::NodeKind::DREF &&
           camel::core::isSubscriptOperatorGroup(node->name());
}

/// True when the operator group `ops` holds an operator whose id is `id`: the question "is this
/// call the compiler-made operator?" asked by identity rather than by the reserved name of the
/// group. The group holds one operator per declaration, so a call is one of them when any of its
/// resolvers is; a group a program declared may hold the same name without being that operator.
inline bool groupHasOperator(const oper_group_ptr_t &ops, camel::core::OperId id) {
    if (ops == nullptr || id == camel::core::kNoOper) {
        return false;
    }
    for (size_t i = 0; i < ops->resolvers().size(); ++i) {
        if (ops->operAt(i) == id) {
            return true;
        }
    }
    return false;
}

/// True when the operator group `ops` holds an operator whose record states the subscript form
/// `form`: the question "is this call a slice?" asked of what the operator is, not of the name of
/// the group a program may also declare.
inline bool groupHasSubscriptForm(const oper_group_ptr_t &ops, camel::ops::SubscriptForm form) {
    if (ops == nullptr) {
        return false;
    }
    const camel::core::OperatorTable &table = camel::core::OperatorTable::instance();
    for (size_t i = 0; i < ops->resolvers().size(); ++i) {
        const camel::core::OperId id = ops->operAt(i);
        if (id != camel::core::kNoOper && table.subscriptFormOf(id) == form) {
            return true;
        }
    }
    return false;
}

/// True when `node` is an element of a place (`v[i]` in `v[i] = e`): the LINK a subscript makes,
/// with three words, its first the subscript's operator word.
inline bool isElementPlace(const GCT::Node *node) {
    return node != nullptr && node->type() == GCT::NodeKind::LINK && node->size() == 3 &&
           isSubscriptOperatorNode(node->at(0));
}

/// The name a place starts at: the DREF reached from `place` through fields (`v.f`, ACCS) and
/// elements (`v[i]`, the subscript), or `place` itself when it is a name; nullptr when the place
/// starts at anything else (`f().x`, `{ x: 1 }.x`). A path that starts at a `var` is what a write
/// and a `var` argument may name (design principles 3.5 and 210).
inline const GCT::Node *placeRootOf(const GCT::Node *place) {
    while (place != nullptr && place->type() != GCT::NodeKind::DREF) {
        const bool element = isElementPlace(place);
        if (place->type() != GCT::NodeKind::ACCS && !element) {
            return nullptr;
        }
        place = element ? place->at(1) : place->at(0);
    }
    return place;
}

/// Whether `node` reads a member of a value: a call of `:op/access` / `:op/access_key`. A reader
/// that did not see it treated the read's own value as the member's -- measured in
/// `builder_refs.cpp`: the walk that looks for a reference inside a content stopped unwrapping
/// projections, so a struct field whose value is a member read was handed to the reader of a
/// closure and came back as "the graph is not one this program holds".
inline bool isMemberRead(node_handle_t node) {
    if (node == nullptr) {
        return false;
    }
    if (!nodeIsKind(node, runtime::GCNodeKind::Oper)) {
        return false;
    }
    // Which operation the node performs is the operator's record's answer, so a member read is
    // recognised by the shape its operator states and not by the letters of its URI
    // (`OperShape::Access`; camel/graph/oper_shape.h). Both spellings of the read -- by place
    // (`:op/access`) and by name (`:op/access_key`) -- state that one shape.
    return camel::runtime::shapeOfOperator(operIdOf(node)) == camel::ops::OperShape::Access;
}

/// The part of `type` a member read reads, when it reads one: `s.x` of a struct, `t.0` of a tuple.
/// The read is the operator (`:op/access_key` / `:op/access`, member first, value last). Defined in
/// `builder_control.cpp`, where the aggregate helpers it stands on live.
std::optional<size_t> accessedPartOf(node_handle_t node, const Type *type);

/// The exit type of a `try` block's body: the value such a block hands its caller is its body's
/// with the fault boundary of its exit applied -- `T` gives `T!`, and a body that already gives
/// `U!` keeps it, because there is no `U!!` (design principles 3.9). The boundary is a property of
/// the block's graph (GraphExitBehavior), so its type is written where the graph is built.
inline Type *tryBlockExitType(Type *bodyResult) {
    GUARD(bodyResult != nullptr, "A block's body says what it gives.");
    // A stream's boundary applies to its elements: the value the exit node makes is still the
    // recipe of its body's element type (`T..`), and what the boundary declares is the same
    // recipe with fallible elements (`T!..`), the form every caller of the block reads. The box
    // is the exit's work at run time (`wrapExitResult`), and it reads the node's type, not this
    // declaration, to decide whether a recipe is wrapped.
    if (asStreamType(bodyResult) != nullptr) {
        return camel::execute::faultIsolationResultType(bodyResult);
    }
    if (bodyResult->code() == TypeCode::Tuple && tt::as_ptr<TupleType>(bodyResult)->isFallible()) {
        return bodyResult;
    }
    return TupleType::fallible(bodyResult);
}

inline void setGraphReturnFromResult(
    const compile_graph_ptr_t &graph, draft_node_ref_t outputNode, draft_node_ref_t valueNode,
    Type *resultType) {
    GUARD(graph != nullptr, "Graph return setup requires a valid graph.");
    graph->edit().setOutputNode(outputNode);
    graph->edit().setExitNode(outputNode);
    if (isVoidGraphExitType(resultType)) {
        graph->edit().setReturnNode(runtime::kInvalidNodeRef, runtime::GCReturnKind::None);
        if (!graph->funcType()->hasExitType()) {
            graph->setExitType(Type::Void());
        }
        return;
    }

    graph->edit().setReturnNode(valueNode, runtime::GCReturnKind::Self);
    if (!graph->funcType()->hasExitType()) {
        graph->setExitType(resultType);
    }
}

/// A graph a module entity carries, seen as the compile side's own: the module layer keeps it as an
/// opaque handle (camel/core/module/module.h), so this is where the type comes back. The mirror of
/// `eraseCompileGraph` below.
inline compile_graph_ptr_t
asCompileGraph(const camel::core::module::detail::EntityAccess::graph_handle_t &graph) {
    return std::static_pointer_cast<DraftGraphBuilder>(graph);
}

inline graph_set_ptr_t
asCompileGraphSet(const camel::core::module::detail::EntityAccess::graph_set_ptr_t &graphs) {
    auto result = std::make_shared<graph_set_t>();
    if (!graphs) {
        return result;
    }
    result->reserve(graphs->size());
    for (const auto &graph : *graphs) {
        auto typed = asCompileGraph(graph);
        if (typed) {
            result->push_back(typed);
        }
    }
    return result;
}

inline graph_vec_ptr_t asCompileGraphVec(const DraftGraphBuilder::DrefTarget &target) {
    return std::get<graph_vec_ptr_t>(target);
}

/// A graph, handed to the module layer as the opaque handle it carries: the erase side of
/// `asCompileGraph`, and the set below is its list form.
inline camel::core::module::detail::EntityAccess::graph_handle_t
eraseCompileGraph(const compile_graph_ptr_t &graph) {
    return graph;
}

inline camel::core::module::detail::EntityAccess::graph_set_ptr_t
eraseCompileGraphSet(const graph_set_ptr_t &graphs) {
    auto erased = std::make_shared<camel::core::module::detail::EntityAccess::graph_set_t>();
    if (!graphs) {
        return erased;
    }
    erased->reserve(graphs->size());
    for (const auto &graph : *graphs) {
        erased->push_back(eraseCompileGraph(graph));
    }
    return erased;
}

inline camel::core::mm::IAllocator &staticFunctionAllocator(const compile_graph_ptr_t &ownerGraph) {
    return ownerGraph->arena()->allocator();
}

inline TupleType *currentClosureTupleType(const compile_graph_ptr_t &graph) {
    type_vec_t closureTypes;
    auto &draft = graph->transaction().edit();
    closureTypes.reserve(draft.closureNodes().size());
    for (draft_node_ref_t nodeId : draft.closureNodes()) {
        const auto *header = draft.header(nodeId);
        closureTypes.push_back(header ? header->dataType : nullptr);
    }
    return TupleType::create(std::move(closureTypes));
}

inline StaticFunction *createStaticFunction(
    const compile_graph_ptr_t &ownerGraph, const compile_graph_ptr_t &targetGraph) {
    GUARD(targetGraph != nullptr, "Target graph is null when materializing compile-time function.");
    return StaticFunction::create(
        targetGraph,
        currentClosureTupleType(targetGraph),
        staticFunctionAllocator(ownerGraph));
}

/// The order two nodes of a compile-time table are walked in, when that walk decides what the body
/// builds: the graph the node belongs to first, then the node's own id.
///
/// `operator<` on a handle is not this order. The handle's `std::hash` and its ordering both reach
/// the draft through a pointer (`include/camel/runtime/node_ref.h#DraftNodeRef`), so a table of
/// them walked as it stands walks the allocator's order, and the compiled graph then depends on
/// where the nodes happened to land. The node's id alone is not this order either: an id names a
/// node **inside one graph**, and these tables hold nodes of several, so an id-first key orders two
/// graphs' nodes by their numbering and interleaves them -- two entries whose ids are equal are
/// then separated only by whatever their hash happened to be, which is the same defect one level
/// down. The graph's identity is the draft's `epoch`, the number the draft was made with and that
/// no other draft is ever given (`node_ref.h`), so `(epoch, id)` is one name per node and a total
/// order over the whole table.
inline bool walksBefore(const node_handle_t &left, const node_handle_t &right) {
    if (left.epoch != right.epoch) {
        return left.epoch < right.epoch;
    }
    return left.id < right.id;
}

/// The id of the operator an OPER node stands for, `kNoOper` for a node that names none: a node of
/// another kind, or an OPER node whose payload carries no body. It answers on any node.
///
/// **This is the reader for "which operator does this name".** Both forms of an OPER node answer
/// it: the one built from a resolved declaration (whose id the declaration recorded when its rule
/// was registered -- `OperatorIndex::oper`, so the graph's operator-target table answers without
/// asking the table anything) and the one a pass wrote by URI alone, whose payload is the only
/// place the identity is kept. Neither asks a URI's letters, and neither looks an entry up per
/// node: the id is the identity the table gave the operator, copied into the payload when the node
/// was made.
///
/// The empty answer is a whole answer: a node that names no operator names none, and every caller
/// -- `isCopyNode`, `constructionKindOf`, `constructionValuesOf`, `isMemberRead`,
/// `nodeTakesAnOrder`, `isFailCall`, and `projectPart` in `builder_control.cpp` -- is asking that
/// question about a value it did not build and cannot have classified first.
///
/// So the kind and the target are asked in that order: the builder's operator-target table is keyed
/// by OPER node only, and asking it of, say, a value node is asking the wrong table. The kind is
/// asked first anyway, because the payload of a node of another kind is that node's own body: a
/// closure's is a `GCFuncRef`, and reading it as a `GCOperBody` would name an operator that
/// does not exist. Asking is not a precondition either: `operTarget` answers the *resolved*
/// declaration and answers `nullptr` for a node this builder recorded no target for -- a call a
/// pass wrote by naming its operator's URI is never resolved by the builder of the graph it hands
/// on (`DraftGraphBuilder`), and that shape is named by its payload.
/// The payload is the only place the operator is read, and that is not a preference: the
/// runtime's `retargetOperNode` (`runtime/draft_construct.cpp`, the low-level "change an
/// operator" edit) rewrites `GCOperBody::oper` and cannot reach this builder's operator-target
/// table, so the table may hold the operator the node no longer runs. Asking it first gave one
/// node two answers -- the builder read the operator it was built with, the plan that encodes the
/// graph read the one it runs now, and an order edge the builder wrote was dropped there
/// (measured: `feat/linear/closures_and_state`, `var_params`). The payload always names an
/// operator from the moment the node exists (`GraphDraft::addOperNode` writes the body,
/// `bytesForOperPayload` interns a URI there too), so nothing is left for the table to answer.
inline camel::core::OperId operIdOf(node_handle_t node) {
    if (node == nullptr || !nodeIsKind(node, runtime::GCNodeKind::Oper)) {
        return camel::core::kNoOper;
    }
    const auto payload = nodeDraftOf(node)->payloadOf(nodeIdOf(node));
    if (payload.size() < sizeof(runtime::GCOperBody)) {
        return camel::core::kNoOper;
    }
    return reinterpret_cast<const runtime::GCOperBody *>(payload.data())->oper;
}

/// Whether `node` is a construction: a call of `:op/fill`.
inline bool isConstruction(node_handle_t node) {
    if (node == nullptr) {
        return false;
    }
    return camel::runtime::shapeOfOperator(operIdOf(node)) == camel::ops::OperShape::Construction;
}

/// A node that copies its one operand: the `:op/copy` call (`lib/std/prelude.cml`), the operator
/// the COPY node kind was written as (plan 2.3, step 1).
///
/// A copy is not only a value with the value's type. A copy of a constant is still that constant,
/// and a `var` declaration's copy still stands between the variable and the value it starts from,
/// so the readers below look *through* a copy to answer two questions of their own -- whether the
/// value is a constant, and what value a cell was made with.
inline bool isCopyNode(node_handle_t node) {
    return node != nullptr && operIdOf(node) == camel::core::constructedOperators().copy;
}

/// Compile-time value of a node that is static data (possibly behind a COPY), else nullopt.
inline std::optional<slot_t> staticValueOf(node_handle_t node) {
    if (isCopyNode(node)) {
        const auto inputs = normInputsOf(node);
        if (inputs.size() != 1) {
            return std::nullopt;
        }
        node = nodeDraftOf(node)->ref(inputs.front());
    }
    if (!nodeIsKind(node, runtime::GCNodeKind::Data) || nodeHeaderOf(node)->dataIndex >= 0) {
        return std::nullopt;
    }
    const auto slots = nodeDraftOf(node)->staticSlots();
    const auto index = static_cast<size_t>(-nodeHeaderOf(node)->dataIndex);
    return index < slots.size() ? std::optional<slot_t>(slots[index]) : std::nullopt;
}

/// The node behind a COPY of it (the argument of a call is copied when it is a constant).
inline node_handle_t throughCopy(node_handle_t node) {
    if (isCopyNode(node)) {
        const auto inputs = normInputsOf(node);
        if (inputs.size() == 1) {
            return nodeDraftOf(node)->ref(inputs.front());
        }
    }
    return node;
}

/// A place where a value of type `have` goes where `want` is declared and only a checked
/// conversion (`as`) leads from one to the other: `have` leaves open what `want` fixes.
struct ConversionGap {
    std::string path; // "" for the value itself, ".0" / ".name" for an element of it
    Type *have;
    Type *want;
};

/// Collects the conversion gaps between `have` and `want`, through tuples and structs. False
/// when the types differ in any other way (then no conversion written with `as` helps). The
/// rule is the one of a CAST node: an Unsafe conversion into a module type is checked when it
/// runs (Type::castSlotFrom), every other conversion that is not Safe is refused.
inline bool collectConversionGaps(
    Type *want, Type *have, const std::string &path, std::vector<ConversionGap> &gaps) {
    if (want == nullptr || have == nullptr) {
        return false;
    }
    if (want == have || want->assignableFrom(have)) {
        return true;
    }
    if (want->isOtherType()) {
        if (want->castSafetyFrom(have) != CastSafety::Unsafe) {
            return false;
        }
        gaps.push_back({path, have, want});
        return true;
    }
    if (want->code() == TypeCode::Array && have->code() == TypeCode::Array) {
        // A tensor is an array (P4), so the conversion that refines one is an array's and not a
        // module type's: the relation lives in ArrayType::castSafetyFrom, which is Unsafe exactly
        // when the source leaves open what the target fixes (an unknown rank, extent or element
        // type) and the program writes `as` to have it checked when the conversion runs
        // (design principles 5.4: an array whose shape is unknown entering a position that
        // declares one is converted explicitly; camel/core/type/composite/array.cpp). The gap is
        // the whole value: one `as` reaches it, whatever is left open inside it. Without this
        // branch a call like `f(t)` with `t: Tensor` and `b: f32[3]` was refused as
        // "no matching function" with the overload list, which says less than the conversion to
        // write.
        if (want->castSafetyFrom(have) != CastSafety::Unsafe) {
            return false;
        }
        gaps.push_back({path, have, want});
        return true;
    }
    if (want->code() == TypeCode::Tuple && have->code() == TypeCode::Tuple) {
        auto *w = tt::as_ptr<TupleType>(want);
        auto *h = tt::as_ptr<TupleType>(have);
        if (w->isCell() || h->isCell() || w->size() != h->size()) {
            return false;
        }
        for (size_t i = 0; i < w->size(); ++i) {
            if (!collectConversionGaps(
                    w->typeAt(i),
                    h->typeAt(i),
                    path + "." + std::to_string(i),
                    gaps)) {
                return false;
            }
        }
        return true;
    }
    if (want->code() == TypeCode::Struct && have->code() == TypeCode::Struct) {
        auto *w = tt::as_ptr<StructType>(want);
        auto *h = tt::as_ptr<StructType>(have);
        if (w->size() != h->size()) {
            return false;
        }
        for (size_t i = 0; i < w->size(); ++i) {
            const auto field = h->findField(w->fieldName(i));
            if (!field || !collectConversionGaps(
                              w->typeAt(i),
                              h->typeAt(*field),
                              path + "." + std::string(w->fieldName(i)),
                              gaps)) {
                return false;
            }
        }
        return true;
    }
    return false;
}

/// How a program writes a type in a conversion.
inline std::string spellingOf(Type *type) {
    return type->isOtherType() ? static_cast<OtherType *>(type)->spelling() : type->toString();
}

/// The elements of `text` when it is a parenthesised list written on the spot, `(a, b)`.
inline std::vector<std::string> tupleElementTexts(const std::string &text) {
    std::vector<std::string> parts;
    if (text.size() < 2 || text.front() != '(' || text.back() != ')') {
        return parts;
    }
    int depth = 0;
    std::string current;
    for (size_t i = 1; i + 1 < text.size(); ++i) {
        const char c = text[i];
        if (c == '(' || c == '[' || c == '{' || c == '<') {
            ++depth;
        } else if (c == ')' || c == ']' || c == '}' || c == '>') {
            if (--depth < 0) {
                return {}; // "(a) + (b)": not one list
            }
        }
        if (c == ',' && depth == 0) {
            parts.push_back(current);
            current.clear();
        } else {
            current += c;
        }
    }
    parts.push_back(current);
    for (std::string &part : parts) {
        const auto first = part.find_first_not_of(' ');
        const auto last  = part.find_last_not_of(' ');
        part = first == std::string::npos ? std::string() : part.substr(first, last - first + 1);
        if (part.empty()) {
            return {};
        }
    }
    return parts;
}

/// The conversion a program would write for `gap` on the expression whose text is `text`.
inline std::string conversionTextOf(const std::string &text, const ConversionGap &gap) {
    std::string operand = text;
    if (!gap.path.empty()) {
        // An element of a tuple written on the spot is converted where it stands.
        const auto parts = tupleElementTexts(text);
        const bool index = gap.path.find_first_not_of("0123456789", 1) == std::string::npos;
        if (index && !parts.empty() && std::stoul(gap.path.substr(1)) < parts.size()) {
            operand = parts[std::stoul(gap.path.substr(1))];
        } else {
            operand = text + gap.path;
        }
    }
    // Only a name, an access or a call binds tighter than `as` for certain (a placeholder
    // such as <argument> stands for whatever the program wrote).
    bool simple = !operand.empty();
    if (!operand.empty() && operand.front() == '<' && operand.find('>') != std::string::npos) {
        return "'" + operand + " as " + spellingOf(gap.want) + "'";
    }
    int depth = 0;
    for (const char c : operand) {
        if (c == '(' || c == '[') {
            ++depth;
        } else if (c == ')' || c == ']') {
            --depth;
        } else if (
            depth == 0 && !(std::isalnum(static_cast<unsigned char>(c)) || c == '_' || c == '.')) {
            simple = false;
        }
    }
    return "'" + (simple ? operand : "(" + operand + ")") + " as " + spellingOf(gap.want) + "'";
}

/// "it has type 'A', less exact than 'B'" for each gap, the subject naming the element.
inline std::string
describeGaps(const std::string &subject, const std::vector<ConversionGap> &gaps) {
    std::string out;
    for (const ConversionGap &gap : gaps) {
        out += out.empty() ? "" : "; ";
        out += (gap.path.empty() ? subject : "element " + gap.path + " of " + subject) +
               " has type '" + gap.have->toString() + "', which is less exact than '" +
               gap.want->toString() + "'";
    }
    return out;
}

inline void setNodeType(node_handle_t node, Type *type) {
    GUARD(node != nullptr, "Cannot update type of null draft node.");
    nodeDraftOf(node)->setNodeDataType(nodeIdOf(node), type);
}

inline void setNodeMacro(node_handle_t node, bool enabled) {
    GUARD(node != nullptr, "Cannot update runtime flags of null draft node.");
    uint8_t flags = nodeHeaderOf(node)->runtimeFlags;
    if (enabled) {
        flags = static_cast<uint8_t>(flags | runtime::kGCNodeFlagMacro);
    } else {
        flags = static_cast<uint8_t>(flags & ~runtime::kGCNodeFlagMacro);
    }
    nodeDraftOf(node)->setNodeRuntimeFlags(nodeIdOf(node), flags);
}

/// Says that the value `node` makes is a module's top-level value, the one the program's static
/// area holds until the program ends (runtime::kGCNodeFlagStaticHold). One place says it: where a
/// name of the root graph's top level is bound (`builder_expr.cpp`).
inline void setNodeStaticHold(node_handle_t node, bool enabled) {
    GUARD(node != nullptr, "Cannot update runtime flags of null draft node.");
    uint8_t flags = nodeHeaderOf(node)->runtimeFlags;
    if (enabled) {
        flags = static_cast<uint8_t>(flags | runtime::kGCNodeFlagStaticHold);
    } else {
        flags = static_cast<uint8_t>(flags & ~runtime::kGCNodeFlagStaticHold);
    }
    nodeDraftOf(node)->setNodeRuntimeFlags(nodeIdOf(node), flags);
}

/// Marks a call written `static f(...)`; a rule side reads the mark to expand the call instead of
/// building a fresh invocation.
inline void setNodeStaticCall(node_handle_t node, bool enabled) {
    GUARD(node != nullptr, "Cannot update runtime flags of null draft node.");
    uint8_t flags = nodeHeaderOf(node)->runtimeFlags;
    if (enabled) {
        flags = static_cast<uint8_t>(flags | runtime::kGCNodeFlagStaticCall);
    } else {
        flags = static_cast<uint8_t>(flags & ~runtime::kGCNodeFlagStaticCall);
    }
    nodeDraftOf(node)->setNodeRuntimeFlags(nodeIdOf(node), flags);
}

inline compile_graph_ptr_t createCompileGraph(
    DraftOwners &owners, camel::source::SourceContext &sources, runtime::GraphId id,
    FunctionType *funcType, const compile_graph_ptr_t &outer, std::string name = "",
    const std::vector<camel::source::origin_id_t> &parameterOrigins = {},
    bool nameComesFromSource                                        = true) {
    // The graph is handed the record of where its nodes come from: the draft it is built in tells
    // that record it is gone when it dies, and the record then holds nothing of it.
    // The graph's identity is taken by the transaction it is built in: this is the one place a
    // compile graph comes into being, and it comes into being inside a transaction.
    auto graph = std::make_shared<DraftGraphBuilder>(
        runtime::GraphTransaction::open(id, funcType ? funcType : FunctionType::create()),
        sources,
        owners);
    if (name.empty()) {
        name = runtime::generatedGraphName(id);
        // A name the compiler made up is the one case the caller cannot have supplied: no source
        // wrote it, so the graph answers that its name comes from no source.
        nameComesFromSource = false;
    }
    graph->setName(std::move(name));
    graph->setNameComesFromSource(nameComesFromSource);
    if (outer) {
        graph->setOuterGraph(outer);
        outer->addSubGraph(graph);
    }
    // A port stands for the parameter it is made for, and carries that parameter's own position:
    // what is said about the parameter -- the refusal of a function value that came in through it
    // -- then has somewhere to point. The slot is the parameter's in the signature, `with`
    // parameters first and the ordinary ones after them, which is the order the ports are made in.
    const auto stampPortOrigin = [&](node_handle_t port, size_t slot) {
        if (slot < parameterOrigins.size() &&
            parameterOrigins[slot] != camel::source::kInvalidOriginId) {
            nodeDraftOf(port)->setNodeOrigin(nodeIdOf(port), parameterOrigins[slot]);
        }
    };
    if (funcType) {
        // A pack among the `with` parameters (`with <..ws>`) is not a port: a port is a value a
        // call passes, and a pack is the arguments a call writes beyond the fixed parameters,
        // decided at the call (design principles 4.4, 5.6). Its slot stays in the signature,
        // which is what the name table below indexes with, and no port stands for it.
        const size_t withPorts = funcType->withTypesCount() - (funcType->hasWithRest() ? 1 : 0);
        for (size_t i = 0; i < withPorts; ++i) {
            const std::string portName = i < funcType->argNamesCount()
                                             ? std::string(funcType->argNameAt(i))
                                             : std::format("__w{}", i);
            Type *type                 = funcType->withTypeAt(i);
            const node_handle_t port   = graph->addPortNode(type, portName, true);
            stampPortOrigin(port, i);
        }
        for (size_t i = 0; i < funcType->normTypesCount(); ++i) {
            const size_t argIndex      = funcType->withTypesCount() + i;
            const std::string portName = argIndex < funcType->argNamesCount()
                                             ? std::string(funcType->argNameAt(argIndex))
                                             : std::format("__n{}", i);
            Type *type                 = funcType->normTypeAt(i);
            const node_handle_t port   = graph->addPortNode(type, portName, false);
            stampPortOrigin(port, argIndex);
        }
    }
    return graph;
}

// How a program writes the operator behind an operator group (`__assn_add__` is `+=`), the
// table of the operators that are calls of a function.
using camel::core::displayNameOf;
using camel::core::operatorSymbolOf;

/// The prefix of a name the compiler writes for a built-in operator it means itself. Stated once,
/// in `core/operator_names.h`: the GCT layer writes such names too (the `filter` and `map` of a
/// list comprehension) and cannot include this header.
using camel::core::kBuiltinPrefix;

/// Whether a value of this type can hold a function value: a function itself, or a composite that
/// can carry one (a tuple or struct field, an array element). A body whose result is of such a type
/// can hand a closure it made to its caller, which is what makes a cell the closure captured
/// outlive the call (design principles 3.3, effect masking; the state rule, 3.5 rule two). A type
/// this does not read is answered as able to hold one: refusing a program costs a program,
/// accepting one whose cell escapes costs correctness.
inline bool typeCarriesFunction(const Type *type, int depth = 0) {
    if (type == nullptr || depth > 8) {
        return true;
    }
    switch (type->code()) {
    case TypeCode::Function:
        return true;
    case TypeCode::Tuple: {
        const auto *tuple = static_cast<const TupleType *>(type);
        for (size_t i = 0; i < tuple->size(); ++i) {
            if (typeCarriesFunction(tuple->typeAt(i), depth + 1)) {
                return true;
            }
        }
        return false;
    }
    case TypeCode::Struct: {
        const auto *record = static_cast<const StructType *>(type);
        for (size_t i = 0; i < record->size(); ++i) {
            if (typeCarriesFunction(record->typeAt(i), depth + 1)) {
                return true;
            }
        }
        return false;
    }
    case TypeCode::Array:
        return typeCarriesFunction(static_cast<const ArrayType *>(type)->elemType(), depth + 1);
    case TypeCode::Other:
        return true; // an enum or a type a module names: its variants may hold one
    default:
        return false;
    }
}

inline bool hasDirectDataDependency(node_handle_t lhs, node_handle_t rhs) {
    if (!lhs || !rhs || nodeGraphOf(lhs) != nodeGraphOf(rhs)) {
        return false;
    }
    const draft_node_ref_t lhsId = nodeIdOf(lhs);
    const draft_node_ref_t rhsId = nodeIdOf(rhs);
    return std::ranges::find(normInputsOf(rhs), lhsId) != normInputsOf(rhs).end() ||
           std::ranges::find(withInputsOf(rhs), lhsId) != withInputsOf(rhs).end() ||
           std::ranges::find(normInputsOf(lhs), rhsId) != normInputsOf(lhs).end() ||
           std::ranges::find(withInputsOf(lhs), rhsId) != withInputsOf(lhs).end();
}

/// Whether `from` already reaches `to` over data edges, directly or through the nodes between them:
/// `to` reads what `from` produced, so it is computed after it, and an edge that only says "after"
/// says nothing new. This is the transitive form of `hasDirectDataDependency`, and the question a
/// read before a write asks: `x = x + 1` and `x += 1` both hand the read's value to the operator
/// the write stores, so both are ordered already and neither is given a second edge (design
/// principles 2.1). The transitive reduction over the edges that remain is `std::cxx::order`'s.
inline bool dataPathReaches(node_handle_t from, node_handle_t to) {
    if (!from || !to || from == to || nodeGraphOf(from) != nodeGraphOf(to)) {
        return false;
    }
    const draft_node_ref_t target = nodeIdOf(from);
    std::vector<draft_node_ref_t> pending{nodeIdOf(to)};
    std::set<draft_node_ref_t> seen;
    while (!pending.empty()) {
        const draft_node_ref_t id = pending.back();
        pending.pop_back();
        if (id == target) {
            return true;
        }
        if (!seen.insert(id).second) {
            continue;
        }
        const node_handle_t node = nodeDraftOf(to)->ref(id);
        for (const auto inputs : {normInputsOf(node), withInputsOf(node)}) {
            for (draft_node_ref_t input : inputs) {
                pending.push_back(input);
            }
        }
    }
    return false;
}

/// Whether `node` owns a control region -- a `PICK`, a `LOOP` or an `EACH` whose arm or part is a
/// region of this graph -- and so stands on the outside for what runs inside it
/// (docs/design/effects/edges.cn.md 4.6): the region runs as a whole with its owner, so an order
/// that would reach a node of the region is written on the owner instead. Such a node computes
/// nothing itself, but an order edge on it says something, which is why it is not "a pure node
/// nothing orders".
inline bool nodeStandsForItsRegion(node_handle_t node) {
    if (node == nullptr) {
        return false;
    }
    const runtime::GCNodeKind kind = nodeKindOf(node);
    // The kinds that own regions answer the same question: an each's rounds have no order among
    // them, and the region it stands for is still a statement of the graph, so the order that would
    // reach a node of its body is written on the each (design principles 9.7: a pass never changes
    // which effects run). The kind table says which kinds those are (`ownsControlRegions`).
    if (!runtime::ownsControlRegions(kind)) {
        return false;
    }
    const auto *draft = nodeDraftOf(node);
    for (uint32_t region = 1; region < draft->regionCount(); ++region) {
        if (draft->region(region).owner == nodeIdOf(node)) {
            return true;
        }
    }
    return false;
}

/// Whether the model lets an order edge sit on this node (docs/design/effects/edges.cn.md 4.6):
/// an order edge only orders, and its two ends are effects or nodes that may fault, so a node the
/// model lets a pass arrange freely -- pure and unable to fault (design principles 3.4) -- carries
/// none. This is a question about order edges and not the question "is this a statement of a
/// chain": that one is `runtime::isChainStatement`, and the sync-chain link asks it
/// (`chainLinkSaysSomething`). A caller that is writing a chain must ask the chain's question, and
/// a caller that is writing an order edge this one.
///
/// The two answers are not one answer, and the difference is a term this predicate has no reader
/// for: a call a pass may not **recompute** must run where the program wrote it even when it is
/// pure and cannot fault, so it is a chain statement while this predicate still lets an order edge
/// sit on it -- the chain question gained that arm in `runtime/graph.cpp` (`is_chain_statement`,
/// `carriesOrdering`, both reading `OperatorTable::mayBeRecomputed` beside `core.arrangeable`).
/// How far the two sets are apart **today** is measured, not assumed: of the 787 operators the
/// table can reach, none is un-recomputable without also being un-arrangeable -- the eleven
/// `foldable == false` ones and the four `macro == true` ones all declare that they may fault, so
/// `core.arrangeable` refuses them first and the second arm of the chain question changes no
/// answer for any node in the tree. The signal that this stops being true is the operator that is
/// pure, cannot fault, ends, touches no written resource **and** is declared unfoldable: it is
/// arranged freely here and it is not a value, and only the chain question would say so.
///
/// A node whose operator is not known is left out rather than ordered: a missing order only leaves
/// the two writes in the order they were written.
inline bool nodeTakesAnOrder(node_handle_t node) {
    if (node == nullptr) {
        return false;
    }
    // A region's owner carries the order of what its region holds, and the order the region as a
    // whole has with the code around it is written on it (Builder::rehomeOrderEdges).
    if (nodeStandsForItsRegion(node)) {
        return true;
    }
    const runtime::GCNodeKind kind = nodeKindOf(node);
    if (kind == runtime::GCNodeKind::Oper) {
        // The operator is the target this builder recorded, or, for a call a pass wrote by URI
        // alone, the one its payload names (`operIdOf`): the id is the identity the table gave
        // the operator, and a node that names none (`kNoOper`) is left out rather than ordered --
        // a missing order only leaves the two writes in the order they were written. The kind and
        // the operator are both known here and nothing else is, which is what `operatorArrangeable`
        // answers for (`camel/facts/arrangeable.h`); asking the fact of the draft is not possible
        // -- this node's payload is not written yet, which is why the runtime seal asks the frozen
        // graph's answer instead (`runtime/graph.cpp`, the payload plan). A branch's regions, a
        // loop's termination and an operation's shape all need the graph, and this arithmetic node
        // has none of them to ask about.
        const auto id = operIdOf(node);
        if (id == camel::core::kNoOper) {
            return false;
        }
        // A node that declares an access takes an order edge whatever `pure` says: a read is a
        // dependency on the last write of that resource and may not be moved across it, and an
        // access of any kind keeps the place the program wrote it in among the accesses of the same
        // resource (design principles 3.3, "读是依赖，不是效应": a read of a resource takes the
        // output of its last write as an input, and the accesses of one resource keep the order the
        // program wrote them in). This is the "accesses a resource" condition; purity is about
        // writes and cannot answer it.
        if (camel::facts::operatorHasResourceAccesses(id)) {
            return true;
        }
        return !camel::facts::operatorArrangeable(id).all();
    }
    // A consumer of a resource-bearing stream is not freely arrangeable: pulling the stream is an
    // access, and the pull has a place among the accesses of that resource (design/release
    // streams 4). The body being pure does not change that, so the fact is not what decides here.
    if ((kind == runtime::GCNodeKind::Loop || kind == runtime::GCNodeKind::Each) &&
        iterableStreamTouchesResource(node)) {
        return true;
    }
    // Any other kind, and the node is in the draft the fact reads: `nodeIsFreelyArrangeable` walks
    // what a branch or a loop stands for and reads an operation's shape, so it answers with the
    // four terms of design principles 3.4 and not with the kind's name. A node whose payload is
    // still being written declines there (no answer), which keeps its order edge -- the same
    // reading `nodeMayFault` gave this line before, and the safe one: a missing order leaves the
    // two writes in the order they were written.
    return !camel::facts::nodeIsFreelyArrangeable(*nodeDraftOf(node), nodeIdOf(node));
}

/// Whether a `sync` block's chain has to name this pair. A statement follows the one written before
/// it even when it also reads that statement's value: the data edge orders, but only the sync edge
/// says the statement occupies its own chain place. Pure, infallible computations stay off the
/// chain. `runtime::isChainStatement` is the same classification the seal check reads.
inline bool chainLinkSaysSomething(node_handle_t from, node_handle_t to) {
    return linkCheek(from, to) && camel::runtime::isChainStatement(*nodeDraftOf(to), nodeIdOf(to));
}

/// Whether `value` already reads what `producer` produced: the producer is a direct data input of
/// the value, so the value is computed after it and a sync edge from the producer to the value
/// would say nothing new. This is the one question the two ways of writing a body's value ask --
/// the tail `return v` and a body whose last statement is `v` -- so that the two build one graph
/// (docs/design/effects/edges.cn.md 5.3). Only the forward direction is asked: a value the producer
/// *consumed* was computed before it, and an edge there would be a cycle.
inline bool valueReadsThrough(node_handle_t value, node_handle_t producer) {
    if (value == nullptr || producer == nullptr || nodeGraphOf(value) != nodeGraphOf(producer)) {
        return false;
    }
    const draft_node_ref_t id = nodeIdOf(producer);
    return std::ranges::find(normInputsOf(value), id) != normInputsOf(value).end() ||
           std::ranges::find(withInputsOf(value), id) != withInputsOf(value).end();
}

/// Whether the statement a sync chain ends with has to reach the value the graph hands on by a sync
/// edge: only when the value does not already read it. A value that came out of that statement (the
/// `v` of `v = 2; v`) is ordered after it by its own data edge, so it takes no edge and no GATE
/// (docs/design/effects/edges.cn.md 5.3); every other value is
/// reached from that statement by a sync edge, carried by a GATE whose data port reads the value --
/// when the value *is* that statement the GATE is what keeps the edge, and the chain it ends, able
/// to reach the graph's exit at all. The tail `return v`, a body whose last statement is `v` and a
/// block whose value is taken all ask this, so one value is reached by the same edges however it is
/// written.
inline bool valueNeedsSyncEdge(node_handle_t value, node_handle_t chainEnd) {
    return chainEnd != nullptr && !valueReadsThrough(value, chainEnd);
}

/// Whether `node` is the call `fail('Kind', message)` (design principles 3.9), the operator whose
/// result is the bottom type `never`: the fault is raised where its value is wanted, and the call
/// is no effect of its own. The builder reads the calls back by this to say what a `fail` written
/// as a statement of its own means and which statements it leaves unreachable.
inline bool isFailCall(node_handle_t node) {
    if (node == nullptr || !nodeIsKind(node, runtime::GCNodeKind::Oper)) {
        return false;
    }
    return operIdOf(node) == camel::core::constructedOperators().fail;
}

/// The chain link itself.
inline void writeSyncLink(node_handle_t from, node_handle_t to) {
    linkNodes(LinkType::Sync, from, to);
}

/// A wait that only orders (docs/design/effects/edges.cn.md 1): `to` runs after `from` when both
/// run, and neither runs because of it. A read of a `var` is ordered after the write that
/// preceded it, and a node of a branch is ordered after the branch's own code, with this.
inline void writeOrderLink(node_handle_t from, node_handle_t to) {
    linkNodes(LinkType::Order, from, to);
}

/// One link of a `sync` block's chain: a statement follows the one written before it by a sync
/// edge, which carries "used" as well as the order (docs/design/effects/edges.cn.md 1). The
/// caller has already decided the edge says something: this is the raw pair, and a chain that
/// reaches a node the graph hands on asks it even when that node reads the tail (there the wait
/// *is* the only thing that reaches the node).
inline void writeSyncStatement(node_handle_t from, node_handle_t to) {
    writeSyncLink(from, to);
}

/// A link of the chain between two statements of a `sync` block, written only if it says something
/// (`chainLinkSaysSomething`). What is not here: the edge that orders a `var` write and the read of
/// it. The read has no data edge from the write yet, and an edge that only orders would leave it
/// with the value from before the write (Builder::orderAfterLastWriter, builder_expr.cpp) -- that
/// pair waits until the read is a data edge from the nearest write.
inline void linkSyncStatement(node_handle_t from, node_handle_t to) {
    if (!chainLinkSaysSomething(from, to)) {
        return;
    }
    writeSyncStatement(from, to);
}

inline camel::source::SemanticPart semanticPart(
    camel::source::SemanticRole role, camel::source::origin_id_t origin, int32_t slot = -1,
    const std::string &label = "") {
    return camel::source::SemanticPart{
        .role   = role,
        .origin = origin,
        .slot   = slot,
        .label  = label};
}

inline const camel::source::SemanticBundle *
gctSemantic(const context_ptr_t &context, const GCT::node_ptr_t &gct) {
    if (!context || !gct) {
        return nullptr;
    }
    auto sourceContext = context->sourceContext();
    return sourceContext ? sourceContext->gctSemantic(gct->origin()) : nullptr;
}

inline camel::source::origin_id_t deriveGirOrigin(
    const context_ptr_t &context, const GCT::node_ptr_t &gct, camel::source::OriginKind kind,
    const std::string &label, std::vector<camel::source::origin_id_t> inputs = {},
    camel::source::span_id_t primarySpan = camel::source::kInvalidSpanId) {
    // GIR is a more execution-oriented lowering than GCT.
    // We do not rebuild fresh source spans for every GIR node; instead, we keep
    // deriving from the GCT primary origin, so multiple GIR nodes expanded from
    // one GCT node usually share the same primarySpan.
    if (!context || !gct) {
        return camel::source::kInvalidOriginId;
    }
    auto sourceContext = context->sourceContext();
    if (!sourceContext) {
        return camel::source::kInvalidOriginId;
    }
    auto origin = gct->origin();
    if (origin == camel::source::kInvalidOriginId) {
        return camel::source::kInvalidOriginId;
    }
    return sourceContext->deriveOrigin(
        origin,
        camel::source::OriginStage::GIR,
        kind,
        label,
        primarySpan,
        false,
        std::move(inputs));
}

/// The span of the whole call expression a GCT call node stands for.
///
/// A node's own span covers what the node was made from -- a call's is its argument list
/// (`(x * 0.5)`), an operator's is the operator token -- and the expression is the union with
/// its operands (see `sourceTextOf`). A node that stands for the whole call, rather than for
/// the operation inside it, therefore covers `f(x * 0.5)`: the callee and the argument list.
/// Spans of another file are ignored: such a span has no union, and the node's own span is a
/// correct (if shorter) answer.
inline camel::source::span_id_t
callExpressionSpan(const context_ptr_t &context, const GCT::node_ptr_t &gct) {
    auto *sourceContext = context ? context->sourceContext().get() : nullptr;
    if (sourceContext == nullptr || gct == nullptr) {
        return camel::source::kInvalidSpanId;
    }
    camel::source::source_file_id_t fileId = camel::source::kInvalidSourceFileId;
    size_t start = 0, end = 0;
    const auto cover = [&](const GCT::node_ptr_t &node) {
        if (node == nullptr) {
            return;
        }
        const auto *record = sourceContext->origin(node->origin());
        const auto *span   = record ? sourceContext->span(record->primarySpan) : nullptr;
        if (span == nullptr || !span->valid() || span->endOffset <= span->startOffset) {
            return;
        }
        if (fileId == camel::source::kInvalidSourceFileId) {
            fileId = span->fileId;
            start  = span->startOffset;
            end    = span->endOffset;
        } else if (fileId == span->fileId) {
            start = std::min(start, span->startOffset);
            end   = std::max(end, span->endOffset);
        }
    };
    cover(gct);
    for (size_t i = 0; i < gct->size(); ++i) {
        cover(gct->at(i));
    }
    if (fileId == camel::source::kInvalidSourceFileId) {
        return camel::source::kInvalidSpanId;
    }
    return sourceContext->createSpan(fileId, start, end);
}

/// The span of the whole expression a GCT node stands for: the union of the node's span and
/// those of everything below it. A node's own span covers only part of what it stands for (an
/// operator's is the operator token, a binary expression's is its right side), and a folded
/// expression is nested (`(1 + 2) * 3`), so the whole tree is covered. Spans of another file
/// are ignored. Invalid when no node has a span.
inline camel::source::span_id_t
expressionSpan(const context_ptr_t &context, const GCT::node_ptr_t &gct) {
    auto *sourceContext = context ? context->sourceContext().get() : nullptr;
    if (sourceContext == nullptr || gct == nullptr) {
        return camel::source::kInvalidSpanId;
    }
    camel::source::source_file_id_t fileId = camel::source::kInvalidSourceFileId;
    size_t start = 0, end = 0;
    std::function<void(const GCT::node_ptr_t &, int)> cover = [&](const GCT::node_ptr_t &node,
                                                                  int depth) {
        if (node == nullptr || depth > 32) {
            return;
        }
        const auto *record = sourceContext->origin(node->origin());
        const auto *span   = record ? sourceContext->span(record->primarySpan) : nullptr;
        if (span != nullptr && span->valid() && span->endOffset > span->startOffset) {
            if (fileId == camel::source::kInvalidSourceFileId) {
                fileId = span->fileId;
                start  = span->startOffset;
                end    = span->endOffset;
            } else if (fileId == span->fileId) {
                start = std::min(start, span->startOffset);
                end   = std::max(end, span->endOffset);
            }
        }
        for (size_t i = 0; i < node->size(); ++i) {
            cover(node->at(i), depth + 1);
        }
    };
    cover(gct, 0);
    if (fileId == camel::source::kInvalidSourceFileId) {
        return camel::source::kInvalidSpanId;
    }
    return sourceContext->createSpan(fileId, start, end);
}

inline camel::source::SemanticBundle makeGirSemanticBundle(
    camel::source::origin_id_t mainOrigin, const context_ptr_t &context, const GCT::node_ptr_t &gct,
    std::vector<camel::source::SemanticPart> extraParts  = {},
    std::vector<camel::source::origin_id_t> mergedInputs = {}, bool synthetic = false,
    const std::string &syntheticReason = "") {
    camel::source::SemanticBundle bundle;
    bundle.mainOrigin      = mainOrigin;
    bundle.synthetic       = synthetic;
    bundle.syntheticReason = syntheticReason;
    if (const auto *parentBundle = gctSemantic(context, gct)) {
        bundle.parts = parentBundle->parts;
        if (mergedInputs.empty()) {
            mergedInputs = parentBundle->mergedInputs;
        }
    }
    bundle.parts.insert(bundle.parts.end(), extraParts.begin(), extraParts.end());
    bundle.mergedInputs = std::move(mergedInputs);
    return bundle;
}

inline void registerGraphOrigin(
    const context_ptr_t &context, const compile_graph_ptr_t &graph, const GCT::node_ptr_t &gct,
    std::uint32_t unitIndex, const std::string &label = "gir.graph",
    std::vector<camel::source::SemanticPart> extraParts  = {},
    std::vector<camel::source::origin_id_t> mergedInputs = {}, bool synthetic = false,
    const std::string &syntheticReason   = "",
    camel::source::span_id_t primarySpan = camel::source::kInvalidSpanId) {
    if (!context || !graph) {
        return;
    }
    auto sourceContext = context->sourceContext();
    if (!sourceContext) {
        return;
    }
    auto origin = deriveGirOrigin(
        context,
        gct,
        camel::source::OriginKind::Graph,
        label,
        mergedInputs,
        primarySpan);
    if (origin != camel::source::kInvalidOriginId) {
        sourceContext->debugMap().registerGraphOrigin(graph->graphId(), origin);
        // Also under the name a compile per unit can use: the unit's index and the graph's id
        // in that unit. Both tables are filled until the loader republishes one from the other.
        sourceContext->debugMap().registerUnitGraphOrigin(
            unitIndex,
            static_cast<std::uint32_t>(camel::runtime::toValue(graph->graphId())),
            origin);
        auto bundle = makeGirSemanticBundle(
            origin,
            context,
            gct,
            std::move(extraParts),
            std::move(mergedInputs),
            synthetic,
            syntheticReason);
        // The same bundle under the unit's name, beside the program-id one, until the loader
        // republishes: see registerUnitGraphOrigin above for the same two-table step.
        sourceContext->registerUnitGirGraphSemantic(
            unitIndex,
            static_cast<std::uint32_t>(camel::runtime::toValue(graph->graphId())),
            bundle);
        sourceContext->registerGirGraphSemantic(graph->graphId(), std::move(bundle));
    }
}

inline void registerNodeOrigin(
    const context_ptr_t &context, node_handle_t node, const GCT::node_ptr_t &gct,
    const std::string &label = "gir.node", std::vector<camel::source::SemanticPart> extraParts = {},
    std::vector<camel::source::origin_id_t> mergedInputs = {}, bool synthetic = false,
    const std::string &syntheticReason   = "",
    camel::source::span_id_t primarySpan = camel::source::kInvalidSpanId) {
    if (!context || node == nullptr) {
        return;
    }
    auto sourceContext = context->sourceContext();
    if (!sourceContext) {
        return;
    }
    auto origin = deriveGirOrigin(
        context,
        gct,
        camel::source::OriginKind::GirNode,
        label,
        mergedInputs,
        primarySpan);
    if (origin != camel::source::kInvalidOriginId) {
        // The node carries its origin through encoding and runtime rewrites, and the draft holds
        // the binding a later pass reads it back from.
        nodeDraftOf(node)->setNodeOrigin(nodeIdOf(node), origin);
        nodeDraftOf(node)->setBoundNodeOrigin(nodeIdOf(node), origin);
        sourceContext->registerGirNodeOriginBundle(
            origin,
            makeGirSemanticBundle(
                origin,
                context,
                gct,
                std::move(extraParts),
                std::move(mergedInputs),
                synthetic,
                syntheticReason));
    }
}

/// The origin of the node that stands for a call expression: `f(x)`, `x->f`, `g(x)` where
/// `g` is a function value. Its primary span is the whole call, while its semantic bundle is
/// the one of the GCT call node, as for any other GIR node.
inline void registerCallExpressionOrigin(
    const context_ptr_t &context, node_handle_t node, const GCT::node_ptr_t &gct,
    const std::string &label, std::vector<camel::source::SemanticPart> extraParts = {},
    std::vector<camel::source::origin_id_t> mergedInputs = {}) {
    registerNodeOrigin(
        context,
        node,
        gct,
        label,
        std::move(extraParts),
        std::move(mergedInputs),
        false,
        "",
        callExpressionSpan(context, gct));
}

inline void bindGraphScopedFuncNodeDebug(
    const camel::source::source_context_ptr_t &sourceContext,
    camel::source::origin_id_t graphOrigin, std::uint32_t unitIndex,
    const compile_graph_ptr_t &graph, node_handle_t node) {
    camel::source::SourceContext *sc = sourceContext.get();
    if (!sc || graphOrigin == camel::source::kInvalidOriginId || node == nullptr) {
        return;
    }
    if (nodeDraftOf(node)->nodeOrigin(nodeIdOf(node)) == 0) {
        nodeDraftOf(node)->setNodeOrigin(nodeIdOf(node), graphOrigin);
    }
    nodeDraftOf(node)->setBoundNodeOrigin(nodeIdOf(node), graphOrigin);
    const auto local = static_cast<std::uint32_t>(camel::runtime::toValue(graph->graphId()));
    const auto *graphSemantic = sc->unitGirGraphSemantic(unitIndex, local);
    if (graphSemantic == nullptr) {
        // No bundle under the unit's name (a graph built outside the walk): ask the program-id
        // table, which every registration also fills until the loader republishes one from the
        // other.
        graphSemantic = sc->girGraphSemantic(graph->graphId());
    }
    if (graphSemantic != nullptr) {
        sc->registerGirNodeOriginBundle(graphOrigin, *graphSemantic);
    } else {
        camel::source::SemanticBundle bundle;
        bundle.mainOrigin = graphOrigin;
        sc->registerGirNodeOriginBundle(graphOrigin, std::move(bundle));
    }
}

/// The placeholders of a format string in the order written (`{`, `{:spec}`), each as the
/// text `format` is asked about. A doubled brace is a literal brace, so it is skipped. This is
/// only used on the pattern of a formatted string, which is built with placeholders in the
/// order of the interpolations and no explicit argument index.
inline std::vector<std::string> formatPlaceholders(std::string_view pattern) {
    std::vector<std::string> out;
    for (size_t i = 0; i < pattern.size(); ++i) {
        const char c = pattern[i];
        if (c == '{' && i + 1 < pattern.size() && pattern[i + 1] == '{') {
            ++i;
            continue;
        }
        if (c == '}' && i + 1 < pattern.size() && pattern[i + 1] == '}') {
            ++i;
            continue;
        }
        if (c != '{') {
            continue;
        }
        const size_t close = pattern.find('}', i + 1);
        if (close == std::string_view::npos) {
            break;
        }
        out.emplace_back(pattern.substr(i, close - i + 1));
        i = close;
    }
    return out;
}

// ---- Whether two same-named declarations of one signature are told apart by their conditions ----

/// How the applicability conditions of two same-named declarations relate (design principles
///  4.4): "同名声明按 `when` 互斥分臂就是重载"
/// -- declarations split by mutually exclusive conditions ARE overloads, so a same-named set of
/// them may stand side by side, one family of types each.
enum class ConditionSeparation {
    /// No type the compiler registers satisfies both: the two declarations cover families that
    /// exclude each other, and a call of either is decided by its argument types.
    Disjoint,
    /// A registered type satisfies both (`overlappingType` names it): a call with arguments of
    /// that type would be decided by the order the declarations are written in, which no rule of
    /// the language allows (design principles 4.3, 5.1).
    Overlapping,
    /// A condition could not be answered for a registered type, or one of the two declarations
    /// writes no condition at all: nothing is known about the pair, and it is refused exactly as
    /// it was before this check ("求不出... 按今天的规则拒绝").
    NotComputable,
};

/// The types a condition is asked about: the types the compiler registers as identities -- the
/// primitive types `stdlib/types.cml` names (`int`, `i32`, `float`, `f32`, `bf16`, `f16`, `c64`,
/// `c128`, `bool`, `string`, `void`) -- and one sample of each shape a composite value has, so
/// that a condition that tells shapes apart (`is_function::<T>()`) is asked about those too. A
/// type a program declares (a struct, an enum, a module's own type) is not among them: the
/// rule's check is per registered type, and a pair whose conditions overlap only on such a type
/// is not caught here.
///
/// `int` comes first: a pair whose conditions do not depend on the type at all (two ordinary
/// functions of one signature) satisfies every type, and the diagnostic then names the type the
/// signatures themselves are about.
inline const std::vector<Type *> &registeredWhenTypes() {
    static const std::vector<Type *> types = [] {
        std::vector<Type *> list{
            Type::Int(),
            Type::Int32(),
            Type::Float(),
            Type::Float32(),
            Type::BFloat16(),
            Type::Float16(),
            Type::Complex64(),
            Type::Complex128(),
            Type::Bool(),
            Type::String(),
            Type::Void()};
        // One of each composite shape: an array, a tuple, a function, and an empty struct.
        list.push_back(ArrayType::create(Type::Int()));
        list.push_back(TupleType::create({Type::Int(), Type::Int()}));
        camel::core::type::FunctionTypeFactory factory;
        factory.addNormArg("x", Type::Int(), false);
        factory.setExitType(Type::Int());
        list.push_back(factory.build());
        list.push_back(StructType::create());
        return list;
    }();
    return types;
}

/// The names of the type variables a condition writes, in the order it writes them: a condition
/// is asked about one type by binding each of them to it (`is_integer::<T>()` asks about `T`,
/// which the declaration's own signature is written over).
inline void
collectConditionTypeVars(const GCT::node_ptr_t &condition, std::vector<std::string> &names) {
    if (condition == nullptr) {
        return;
    }
    if (condition->type() == GCT::NodeKind::TYPE) {
        std::vector<std::string> written;
        GCT::collectTypeVarsWithoutPlaceholders(condition->dataType(), written);
        for (const std::string &name : written) {
            if (std::find(names.begin(), names.end(), name) == names.end()) {
                names.push_back(name);
            }
        }
    }
    for (size_t i = 0; i < condition->size(); ++i) {
        collectConditionTypeVars(condition->at(i), names);
    }
}

/// Answers one declaration's condition with one type bound to every type variable it writes. It
/// is built where the declaration is written, so that the condition's predicate is looked up
/// there (Builder::evaluateWhenCondition); a condition the asker cannot answer throws, and the
/// pair is then refused as it was before this check.
using WhenConditionAsker =
    std::function<WhenResult(const camel::core::type::type_bindings_t &bindings)>;

/// Whether the conditions `left` and `right` exclude each other over `registeredWhenTypes()`
/// (design principles 4.4, 5.1). `overlappingType` is set
/// to the type that satisfies both when the answer is `Overlapping`.
///
/// The conditions are asked about every registered type, with the type bound to the type
/// variables each one writes: a type both conditions hold for is the overlap the check is about.
/// An answer that is neither true nor false (`a predicate with a part that has no compile-time
/// value`, a name the declaration does not make visible, ...) is not an answer, so the pair is
/// refused by the caller as it was before.
inline ConditionSeparation separateWhenConditions(
    const GCT::node_ptr_t &left, const GCT::node_ptr_t &right, const WhenConditionAsker &askLeft,
    const WhenConditionAsker &askRight, std::string &overlappingType) {
    if (left == nullptr || right == nullptr) {
        return ConditionSeparation::NotComputable; // one of them writes no condition
    }
    std::vector<std::string> leftVars;
    std::vector<std::string> rightVars;
    collectConditionTypeVars(left, leftVars);
    collectConditionTypeVars(right, rightVars);
    bool unanswerable = false;
    for (Type *type : registeredWhenTypes()) {
        if (type == nullptr) {
            continue;
        }
        camel::core::type::type_bindings_t leftBindings;
        camel::core::type::type_bindings_t rightBindings;
        for (const std::string &name : leftVars) {
            leftBindings.emplace_back(name, type);
        }
        for (const std::string &name : rightVars) {
            rightBindings.emplace_back(name, type);
        }
        WhenResult leftVerdict;
        WhenResult rightVerdict;
        try {
            leftVerdict  = askLeft(leftBindings);
            rightVerdict = askRight(rightBindings);
        } catch (...) {
            // The condition has no answer for this type: it is not an overlap, and not evidence
            // that the pair is separable either.
            unanswerable = true;
            continue;
        }
        if (leftVerdict.holds() && rightVerdict.holds()) {
            overlappingType = type->toString();
            return ConditionSeparation::Overlapping;
        }
        if (!leftVerdict.holds() && !leftVerdict.fails()) {
            unanswerable = true;
        }
        if (!rightVerdict.holds() && !rightVerdict.fails()) {
            unanswerable = true;
        }
    }
    return unanswerable ? ConditionSeparation::NotComputable : ConditionSeparation::Disjoint;
}

/// Whether a value's type goes from `T` to `T[..]`, or back from `T[..]` to `T`: the two edges the
/// run represents with a rank-zero array (design principles 5.4 -- a rank-zero array *is* the
/// element, so the conversion is invisible to the program: the same value, the same printing, the
/// same comparison). `Builder::coerceTo` is where the conversion is inserted, and a call argument
/// -- the one entrance that is not some position's `coerceTo` -- asks this same question before it
/// enters (builder_operators.cpp), so both entrances answer with one rule.
///
/// The rule itself is stated once, in the type layer
/// (`camel/core/type/composite/array.h#isRankZeroEdge`), because the transposition walk asks it too
/// where it hands a law the cotangent of that law's port, and that entrance is not a builder's
/// (`modules/transforms/transpose/walk.cpp#ruleCotangent`). One rule, and the entrances that ask it
/// rather than a second reading each.
using camel::core::type::isRankZeroEdge;

/// The element type a position of `T[..]` holds, or null when the position is not an open rank with
/// no prefix. A rank-zero value is that element (design principles 5.4), which is what a literal in
/// such a position is too: `show(1.0)` with `v: f32[..]` is the element `1.0`.
inline Type *rankZeroElementOf(Type *type) {
    if (type == nullptr || type->code() != TypeCode::Array) {
        return nullptr;
    }
    const auto *array = tt::as_ptr<const ArrayType>(type);
    return array != nullptr ? array->rankZeroType() : nullptr;
}

// The group whose result `a != b` negates (design principles 4.2, 4.3): `==`. `!=` is not
// overloaded itself -- an overload of `==` gives it -- so this is also the group the call
// resolves in before the negation is built over its one result. Null for every other operator,
// and for a call written by name. `!==` is not here: it is not an overloadable form, so no DREF
// of it reaches these files -- the construction tree builds it as `!(===)` (gct/builder.cpp).
inline const char *negatedWholeOf(const std::string &group) {
    if (camel::core::isInequalityOperatorGroup(group)) {
        return camel::core::equalityOperatorGroup();
    }
    return nullptr;
}

/// The resources a type publishes, when the type is one function's signature: the two sides of a
/// conflict are function types, recorded where two values had to have the same resources
/// (resource_conflict.h).
inline const camel::core::sem::ResourceSignature *signatureOf(const camel::core::type::Type *type) {
    if (type == nullptr || type->code() != camel::core::type::TypeCode::Function) {
        return nullptr;
    }
    return &static_cast<const camel::core::type::FunctionType *>(type)->resources();
}

/// Clears the "the statement being built has a value nobody takes" mark for the length of a
/// scope and puts it back afterwards. The mark names the statement, and a call, an operator or
/// an argument written inside one is not a statement of its own.
struct UnusedStatementScope {
    const GCT::Node *&slot;
    const GCT::Node *saved;
    UnusedStatementScope(const GCT::Node *&slot, const GCT::Node *value) : slot(slot), saved(slot) {
        slot = value;
    }
    ~UnusedStatementScope() { slot = saved; }
    UnusedStatementScope(const UnusedStatementScope &)            = delete;
    UnusedStatementScope &operator=(const UnusedStatementScope &) = delete;
};

} // namespace camel::compile::gir
