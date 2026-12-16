// Copyright (c) the OpenCML Organization
// SPDX-License-Identifier: MIT

/*
 * The core's kinds of fact, as the facts framework declares them. The first to move is
 * `core.shape`, and it is the shape every later kind is written in: a computation reads the graph
 * through the view the store hands it (`GraphAccess::view`) and reports what it read into
 * `ReadLog`, so the fact is stale when that node's own content changed and not when anything else
 * in the graph did. `core.permissions` follows it, and is the kind the framework's own definition
 * of `Class::Content` names.
 *
 * `core.instance` and `core.reorder` follow, and they are the kinds that showed the read has to be
 * one: both ask what the node's operator declares *at that node*, which is instantiated from the
 * operand types and from the static arguments the constant operands hold. That question is now
 * answered off the view (`runtime::instanceOf(const GraphView &, NodeRef)`), and the frozen-graph
 * answers are thin shells over it, so the facts and the guard (an object constant counts only when
 * every user of it recomputes) have one body.
 *
 * The value, its text form and its readers stay where they are (`camel/runtime/core_facts.h`):
 * `TensorShape` is the kind's payload in both registries, and a second copy of it would be a second
 * truth about what a shape is. That header is a dependency of a moved kind, not of the framework --
 * a kind that returns this value is the reason for it, and the kinds still living in
 * `src/kernel/runtime/core_facts.cpp` are the reason it is still there.
 */

#include "camel/facts/core_kinds.h"
#include "camel/facts/registration.h"

#include "camel/core/rtdata/base.h"
#include "camel/graph/graph_view.h"
#include "camel/runtime/core_facts.h"
#include "camel/runtime/operator_instance.h"

#include <algorithm>
#include <charconv>
#include <optional>
#include <span>
#include <sstream>

namespace camel::facts {

using camel::runtime::fact::NodeInstance;
using camel::runtime::fact::Reorder;
using camel::runtime::fact::TensorShape;

namespace {

bool shapeIsTop(const TensorShape &shape) { return !shape.dtype && !shape.dims; }

/// The join of two shapes: the precision a caller with two alternatives may assume. A known
/// extent joins by the larger one, an unknown extent knocks the dimension out, and a different
/// dtype or rank -- or either side at the top -- makes the whole value the top. `top` is a shape
/// with neither dtype nor dims (the text `? [rank ?]`).
std::optional<TensorShape> joinShape(const TensorShape &left, const TensorShape &right) {
    if (shapeIsTop(left) || shapeIsTop(right) || !left.dtype || !right.dtype ||
        left.dtype != right.dtype || !left.dims || !right.dims ||
        left.dims->size() != right.dims->size()) {
        return TensorShape{};
    }
    TensorShape out;
    out.dtype = left.dtype;
    out.dims.emplace(left.dims->size());
    for (size_t i = 0; i < left.dims->size(); ++i) {
        const auto &a = (*left.dims)[i];
        const auto &b = (*right.dims)[i];
        if (a && b) {
            (*out.dims)[i] = std::max(*a, *b);
        }
    }
    return out;
}

/// The meet of two equivalent writings: the most precise shape both agree on. A different dtype
/// or rank, or two known extents of one dimension that disagree, has no common shape (bottom).
std::optional<TensorShape> meetShape(const TensorShape &left, const TensorShape &right) {
    if (shapeIsTop(left)) {
        return right;
    }
    if (shapeIsTop(right)) {
        return left;
    }
    if (left.dtype && right.dtype && left.dtype != right.dtype) {
        return std::nullopt;
    }
    TensorShape out;
    out.dtype = left.dtype ? left.dtype : right.dtype;
    if (left.dims && right.dims) {
        if (left.dims->size() != right.dims->size()) {
            return std::nullopt;
        }
        out.dims.emplace(left.dims->size());
        for (size_t i = 0; i < left.dims->size(); ++i) {
            const auto &a = (*left.dims)[i];
            const auto &b = (*right.dims)[i];
            if (a && b && a != b) {
                return std::nullopt;
            }
            (*out.dims)[i] = a ? a : b;
        }
    } else if (left.dims) {
        out.dims = left.dims;
    } else if (right.dims) {
        out.dims = right.dims;
    }
    return out;
}

/// Whether a constant of this type has a stable text form. Function and reference values name
/// code or a place and are not constants of the value path (targets answers functions); the
/// compile-time-only codes never stand on a node. The rest print deterministically.
bool constantTypeIsPortable(const camel::core::type::Type *type) {
    if (type == nullptr) {
        return false;
    }
    switch (type->code()) {
    case camel::core::type::TypeCode::Void:
    case camel::core::type::TypeCode::Function:
    case camel::core::type::TypeCode::Ref:
    case camel::core::type::TypeCode::TypeVar:
    case camel::core::type::TypeCode::TypeFunc:
    case camel::core::type::TypeCode::EnumHole:
    case camel::core::type::TypeCode::Never:
    case camel::core::type::TypeCode::Stream:
    case camel::core::type::TypeCode::Other:
        return false;
    default:
        return true;
    }
}

} // namespace

CAMEL_FACT_KIND(
    camel::facts, shapeKind,
    ::camel::facts::registerKind<TensorShape>(::camel::facts::Kind<TensorShape>{
        .key     = "core.shape",
        .owner   = "core",
        .version = 1,
        // Derived: the shape is what the node's type says, and the type is part of the graph, so a
        // stored answer is correct until the node it is anchored on changes.
        .cls = Class::Derived,
        // One node: a shape is asked of the value one node produces.
        .scope = Scope::Node,
        // The value a parameter or a call result has is the join of the facts at the call sites or
        // the callee exits, which the call structure and the functions it reaches decide; every
        // other node still answers from its own type. The computation reports the node it read,
        // and the program scope stamps the call structure and summaries beside it.
        .dependence = Dependence::CallStructure,
        // Adding nodes or edges cannot change the shape a node's type states.
        .monotone = false,
        .compute  = [](std::span<const Anchor> anchors, const GraphAccess &graphs,
                       ReadLog &log) -> std::optional<TensorShape> {
            if (anchors.size() != 1 || anchors[0].graph == nullptr ||
                anchors[0].node == kWholeGraph || !graphs.view) {
                return std::nullopt;
            }
            const graph::GraphView *view = graphs.view(*anchors[0].graph);
            if (view == nullptr) {
                return std::nullopt;
            }
            const auto ref = static_cast<graph::NodeRef>(anchors[0].node);
            if (!view->contains(ref)) {
                return std::nullopt;
            }
            // What it read: the node's own record -- its type, which is what the shape comes from.
            // A reader that reports nothing is stale as soon as anything the fact is anchored on
            // changes, which would be right but would recompute a shape whenever a neighbour moved.
            log.node(anchors[0].node);
            return camel::runtime::fact::shapeOfType(view->typeOf(ref));
        },
        // A shape states the value laws instead of a merge: two alternatives join to the most a
        // caller may assume (a larger extent, an unknown dimension, or the top), and two equivalent
        // writings agree on the meet. The top is the shape whose dtype and rank are both unknown.
        .join = [](const TensorShape &left,
                   const TensorShape &right) { return joinShape(left, right); },
        .meet = [](const TensorShape &left,
                   const TensorShape &right) { return meetShape(left, right); },
        .top  = [] { return std::optional<TensorShape>(TensorShape{}); },
        // The text the kind prints; `camel inspect --facts` shows this line.
        .print = [](const TensorShape &shape) { return camel::runtime::fact::toString(shape); },
        // No anchorsIn override: the default for a Node kind is every node of the view, and every
        // node of a graph has a type, so every node is a place to ask.
        .anchorsIn = {},
        // The portable text form (`test::facts_persist` exports it): the one the runtime kind
        // stated, now stated here too, because a fact's text must not depend on the registry that
        // wrote it. The functions are the value's (`camel/runtime/core_facts.h`), not the
        // registration's -- one spelling, two registrations, until the older one is retired.
        .encode =
            [](const TensorShape &shape) {
                return std::optional<std::string>(camel::runtime::fact::encodeShape(shape));
            },
        .decode = camel::runtime::fact::decodeShape,
    }));

CAMEL_FACT_KIND(
    camel::facts, constantKind,
    ::camel::facts::registerKind<ConstantValue>(::camel::facts::Kind<ConstantValue>{
        .key     = "core.constant",
        .owner   = "core",
        .version = 1,
        // Derived: the text of a constant the graph's DATA node holds. A parameter and a call
        // result take the join of the actuals and the exits the call structure names, so the
        // stored answer has to hold the call structure and the summaries it was solved with.
        .cls        = Class::Derived,
        .scope      = Scope::Node,
        .dependence = Dependence::CallStructure,
        // Adding nodes or edges does not change the constant a node holds; a new call site that
        // passes another value moves the join, which is the call structure's stamp.
        .monotone = false,
        .compute  = [](std::span<const Anchor> anchors, const GraphAccess &graphs,
                       ReadLog &log) -> std::optional<ConstantValue> {
            if (anchors.size() != 1 || anchors[0].graph == nullptr ||
                anchors[0].node == kWholeGraph || !graphs.view) {
                return std::nullopt;
            }
            const graph::GraphView *view = graphs.view(*anchors[0].graph);
            if (view == nullptr) {
                return std::nullopt;
            }
            const auto ref = static_cast<graph::NodeRef>(anchors[0].node);
            if (!view->contains(ref) || view->kindOf(ref) != graph::NodeKind::Data) {
                return std::nullopt;
            }
            const std::optional<::slot_t> constant = view->constantOf(ref);
            if (!constant) {
                return std::nullopt;
            }
            const camel::core::type::Type *type = view->typeOf(ref);
            if (!constantTypeIsPortable(type)) {
                return std::nullopt;
            }
            // The node's own record and its static value are what the text is read from; a change
            // to either is the anchored graph's revision, and the value a parameter or a call
            // result holds is stamped by the call structure the program scope keeps.
            log.node(anchors[0].node);
            std::ostringstream out;
            camel::core::rtdata::printSlot(
                out,
                *constant,
                const_cast<camel::core::type::Type *>(type));
            return ConstantValue{out.str()};
        },
        // Two constants are the same constant when their texts are equal; different texts are
        // alternatives we cannot compare, and the top is the absence of a constant (no value, or
        // a value that is not a constant).
        .join = [](const ConstantValue &left,
                   const ConstantValue &right) -> std::optional<ConstantValue> {
            return left == right ? std::optional<ConstantValue>(left) : std::nullopt;
        },
        .meet = [](const ConstantValue &left,
                   const ConstantValue &right) -> std::optional<ConstantValue> {
            return left == right ? std::optional<ConstantValue>(left) : std::nullopt;
        },
        .top   = [] { return std::optional<ConstantValue>(); },
        .print = [](const ConstantValue &constant) { return constant.text; },
        // No encode/decode: a constant fact is a solved value of this program's call structure,
        // not a portable answer another process can read back from the graph alone.
        .anchorsIn = {},
    }));

CAMEL_FACT_KIND(
    camel::facts, permissionsKind,
    ::camel::facts::registerKind<int>(::camel::facts::Kind<int>{
        .key     = "core.permissions",
        .owner   = "core",
        .version = 1,
        // Content, and the framework's own definition of the class says so in as many words: "what
        // cannot be recovered from the graph -- the numeric permissions a program granted: the
        // graph's content. A kind of this class reads it from the view each time; it is never
        // stored, so it is never stale." The runtime kind it replaces said
        // `FactClass::GraphContent`, which is the same class under the registry that came before
        // this one.
        .cls = Class::Content,
        // One node: the permissions are granted at a place, and `#strict` revokes them there.
        .scope = Scope::Node,
        // The field is inert for a Content kind -- nothing is stored, so nothing is ever found
        // stale -- and `Reported` is what the computation would claim if it were stored: it reads
        // the node's own tags and says so.
        .dependence = Dependence::Reported,
        // Adding nodes or edges cannot change what a node was granted.
        .monotone = false,
        .compute  = [](std::span<const Anchor> anchors, const GraphAccess &graphs,
                       ReadLog &log) -> std::optional<int> {
            if (anchors.size() != 1 || anchors[0].graph == nullptr ||
                anchors[0].node == kWholeGraph || !graphs.view) {
                return std::nullopt;
            }
            const graph::GraphView *view = graphs.view(*anchors[0].graph);
            if (view == nullptr) {
                return std::nullopt;
            }
            const auto ref = static_cast<graph::NodeRef>(anchors[0].node);
            if (!view->contains(ref)) {
                return std::nullopt;
            }
            // The node's own tags are what it read; the mask itself is the view's answer and this
            // kind does not derive it a second time (`core::tag::permissionsOfTags` stays the one
            // place that reads a tag set, and every adapter's `permissionsOf` goes through it).
            log.node(anchors[0].node);
            const camel::core::sem::PermissionMask mask = view->permissionsOf(ref);
            // No mask is not the value 0: a node nobody granted anything at has no fact of this
            // kind, which is the difference between "nothing granted" and "granted nothing".
            return mask != 0 ? std::optional<int>(static_cast<int>(mask)) : std::nullopt;
        },
        // No merge, and the reason: permissions are granted per place, and there is no permission
        // of a union of two places -- a union is not a place a program can be in. The framework
        // requires the reason where a kind has no merge, and for a Content kind it is also why the
        // class cannot be an analysis: nothing to combine because nothing is stored.
        .merge = {},
        // The text the kind prints, from the one function that names a mask in text; a second
        // spelling here would be a second answer to "what is this mask".
        .print =
            [](const int &mask) {
                return camel::core::sem::permissionsText(
                    static_cast<camel::core::sem::PermissionMask>(mask));
            },
        // No anchorsIn override: a Node kind is asked at every node of the view, which is where a
        // program can grant a permission.
        .anchorsIn = {},
        // The portable text form: the mask as a decimal number, which is what the runtime kind
        // wrote. A Content kind is never stored, so its export enumerates the nodes that have a
        // mask (`FACTS exported core.permissions`); 0 is the absence of a fact, never a value.
        .encode = [](const int &mask) { return std::optional<std::string>(std::to_string(mask)); },
        .decode = [](std::string_view text) -> std::optional<int> {
            int value = 0;
            const auto [end, error] =
                std::from_chars(text.data(), text.data() + text.size(), value);
            if (error != std::errc{} || end != text.data() + text.size() || value <= 0 ||
                value > 255) {
                return std::nullopt;
            }
            return value;
        },
    }));

CAMEL_FACT_KIND(
    camel::facts, instanceKind,
    ::camel::facts::registerKind<NodeInstance>(::camel::facts::Kind<NodeInstance>{
        .key     = "core.instance",
        .owner   = "core",
        .version = 1,
        // Derived: the instance is what the operator declares, instantiated with the facts at the
        // node (the operand types and the constants among them), and both are the graph's content.
        .cls   = Class::Derived,
        .scope = Scope::Node,
        // Reported: it reads the node and the operator's record, and says so below.
        .dependence = Dependence::Reported,
        .monotone   = false,
        .compute    = [](std::span<const Anchor> anchors, const GraphAccess &graphs,
                         ReadLog &log) -> std::optional<NodeInstance> {
            if (anchors.size() != 1 || anchors[0].graph == nullptr ||
                anchors[0].node == kWholeGraph || !graphs.view) {
                return std::nullopt;
            }
            const camel::graph::GraphView *view = graphs.view(*anchors[0].graph);
            if (view == nullptr) {
                return std::nullopt;
            }
            const auto ref = static_cast<camel::graph::NodeRef>(anchors[0].node);
            if (!view->contains(ref)) {
                return std::nullopt;
            }
            log.node(anchors[0].node);
            // The registration this kind replaces asked first whether the operator declares index
            // semantics at all, and answered a value either way: a node whose operator declares
            // them but whose instance cannot be worked out still has the fact, printed as `none`.
            // That is the difference between "no instance here" and "this node is not about
            // instances", and the move keeps it.
            if (view->kindOf(ref) != camel::graph::NodeKind::Oper) {
                return std::nullopt;
            }
            const core::OperId oper = view->operatorOf(ref);
            const camel::core::sem::OperatorSemantics *semantics =
                camel::core::OperatorTable::instance().semantics(oper);
            if (semantics == nullptr || semantics->indexing == nullptr) {
                return std::nullopt;
            }
            // The record is half the answer: it is what the operator declares, and what the
            // instance's text is written against.
            log.record(oper);
            NodeInstance value;
            const std::optional<camel::core::sem::IndexedInstance> instance =
                camel::runtime::instanceOf(
                    *view,
                    ref,
                    camel::runtime::InstanceReads{
                        .node  = [&log](camel::graph::NodeRef at) { log.node(at); },
                        .users = [&log]() { log.uncovered(); }});
            if (instance) {
                value.instance = instance;
                value.text     = camel::core::sem::toString(*instance, semantics);
            }
            return value;
        },
        // No merge, and the reason: an instance is what one node's operator declares with the facts
        // at that node. Two nodes' instances are two answers, and an index instance has no union --
        // a place computed by two different indices is not a place with one index.
        .merge = {},
        // One line: the instance's canonical text (`sem::toString`, which is what two instances are
        // compared by) with its lines joined by ';', and `none` for a node whose operator declares
        // index semantics but whose instance cannot be worked out.
        .print =
            [](const NodeInstance &value) {
                if (!value.instance) {
                    return std::string("none");
                }
                std::string out = value.text;
                for (char &c : out) {
                    c = c == '\n' ? ';' : c;
                }
                while (!out.empty() && out.back() == ';') {
                    out.pop_back();
                }
                return out;
            },
        .anchorsIn = {},
        // No portable form, and not because the move is unfinished: the runtime kind stated none
        // either (`core_facts.cpp`: `core.instance` has no encode and decode), so its facts were
        // never exported. A form now would add a line to the export ledger with no counterpart to
        // compare it against; what an instance's text is across processes is that step's question.
        .encode = {},
        .decode = {},
    }));

CAMEL_FACT_KIND(
    camel::facts, reorderKind,
    ::camel::facts::registerKind<Reorder>(::camel::facts::Kind<Reorder>{
        .key     = "core.reorder",
        .owner   = "core",
        .version = 1,
        // Derived: the freedom is what the operator's law and the program's permissions make of the
        // node, and both are the graph's content.
        .cls   = Class::Derived,
        .scope = Scope::Node,
        // Reported: it reads the node, its operator's record and its permissions, and says so.
        .dependence = Dependence::Reported,
        .monotone   = false,
        .compute    = [](std::span<const Anchor> anchors, const GraphAccess &graphs,
                         ReadLog &log) -> std::optional<Reorder> {
            if (anchors.size() != 1 || anchors[0].graph == nullptr ||
                anchors[0].node == kWholeGraph || !graphs.view) {
                return std::nullopt;
            }
            const camel::graph::GraphView *view = graphs.view(*anchors[0].graph);
            if (view == nullptr) {
                return std::nullopt;
            }
            const auto ref = static_cast<camel::graph::NodeRef>(anchors[0].node);
            if (!view->contains(ref)) {
                return std::nullopt;
            }
            log.node(anchors[0].node);
            // The permissions a node has are granted by the tags of the place it is in as well as
            // its own, and no node's version states those: the fact is stale with its graph.
            log.uncovered();
            if (view->kindOf(ref) == camel::graph::NodeKind::Oper) {
                log.record(view->operatorOf(ref));
            }
            // The default policy asks for nothing the program did not write, which is what the
            // runtime kind asked for: its signature defaulted to `explicitOnly()`.
            const std::optional<camel::core::sem::ReorderFreedom> freedom =
                camel::runtime::reorderFreedomOf(
                    *view,
                    ref,
                    camel::core::sem::NumericPolicy::explicitOnly());
            if (!freedom) {
                return std::nullopt;
            }
            return Reorder{
                .regroup         = freedom->regroup,
                .permute         = freedom->permute,
                .blockIdentity   = freedom->blockIdentity,
                .contract        = freedom->contract,
                .changePrecision = freedom->changePrecision,
            };
        },
        // No merge, and the reason: what may be done with one reduction is about that reduction.
        // Two nodes that both reduce do not give a freedom of their union -- a union of two loops
        // is not a loop whose reduction anyone can relax.
        .merge = {},
        // The text the runtime kind prints, from the one function that names this value.
        .print     = [](const Reorder &reorder) { return camel::runtime::fact::toString(reorder); },
        .anchorsIn = {},
        // The portable text form, from the value's own functions: unchanged by which registration
        // states the kind, so a fact exported from this store matches the text the older one wrote.
        .encode =
            [](const Reorder &reorder) {
                return std::optional<std::string>(camel::runtime::fact::encodeReorder(reorder));
            },
        .decode = camel::runtime::fact::decodeReorder,
    }));
} // namespace camel::facts
