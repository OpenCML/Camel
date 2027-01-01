// Copyright (c) the OpenCML Organization
// SPDX-License-Identifier: MIT

/*
 * `first_with_as_param(f)` as an operator of the `transforms` module (see
 * first_with_as_param_operator.h).
 *
 * The wiring is `jvp`'s: a type resolver, a kernel and the three registrations. What the kernel
 * does is what a graph-copying transform does -- clone `f`'s graph into a member of a
 * `GraphDraftGroup` and answer a function value over the copy -- with one difference that is the
 * whole of the transform:
 * the clone's first declared `with` port is registered as an ordinary port, in front of the ones
 * the source graph had, and the copied signature says the same thing.
 *
 * Nothing of the body is read, rewritten or re-derived: the nodes come across exactly as they were,
 * and a read of the weight is a port read before the reinterpretation and after it. That is why the
 * transform is a port reclassification and not a body rewrite, and why the two halves -- the
 * signature the call is typed as and the ports the graph binds -- have to be written from one law
 * (`firstWithAsParamSignature`).
 */

#include "first_with_as_param_operator.h"

#include "readings.h"

#include "camel/core/context/context.h"
#include "camel/core/context/context_runtime_facts.h"
#include "camel/core/error/runtime.h"
#include "camel/core/mm.h"
#include "camel/core/operator_table.h"
#include "camel/core/rtdata/func.h"
#include "camel/core/type/composite/tuple.h"
#include "camel/core/type/resolver.h"
#include "camel/runtime/draft_clone.h"
#include "camel/runtime/draft_session.h"
#include "camel/runtime/graph.h"
#include "camel/runtime/graph_refs.h"
#include "camel/utils/type.h"

#include <format>
#include <iostream>
#include <optional>
#include <string>

namespace camel::transforms {

namespace {

namespace mm = camel::core::mm;
namespace rt = camel::runtime;
using camel::core::context::Context;
using camel::core::error::RuntimeDiag;
using camel::core::error::throwRuntimeFault;
using camel::core::rtdata::toSlot;
using camel::core::type::FuncTypeResolver;
using camel::core::type::FunctionType;
using camel::core::type::FunctionTypeFactory;
using camel::core::type::Type;
using camel::core::type::TypeCode;
using camel::core::type::type_vec_t;

/// The sent name of a parameter, empty when the signature records none: the names travel with the
/// parameters, so a diagnostic, a graph dump or a translation keeps naming the weight `x` after the
/// move instead of numbering it.
std::string withNameOf(const FunctionType *function, size_t index) {
    return function->hasArgNames() ? std::string(function->argNameAt(index)) : std::string();
}

std::string normNameOf(const FunctionType *function, size_t index) {
    return function->hasArgNames()
               ? std::string(function->argNameAt(function->withTypesCount() + index))
               : std::string();
}

/// Why the first `with` parameter of this function cannot be moved, or an empty string when it can.
/// The three shapes below are not this transform's limits but facts about what a `with` slot can
/// hold: a `var` cell is a variable and not a value a call hands over, a `constas` parameter is
/// part of the signature's identity rather than a value, and a `with` pack stands for however many
/// arguments a call gives past the fixed ones, so it has no first member to take out.
std::string unmovableWith(const FunctionType *function) {
    if (function->hasWithRest()) {
        return "`first_with_as_param` moves one `with` parameter, and this function's `with` list "
               "ends in a pack, which stands for the arguments a call gives past the fixed ones";
    }
    if (function->withIsVarAt(0)) {
        return "`first_with_as_param` moves a value parameter, and this function's first `with` "
               "parameter is a `var` cell: a variable is read and written by name, not handed in "
               "by a call";
    }
    if (function->withIsConstasAt(0)) {
        return "`first_with_as_param` moves a parameter a call passes a value for, and this "
               "function's first `with` parameter is a compile-time one (`constas`), which is part "
               "of the signature's identity";
    }
    return {};
}

} // namespace

FunctionType *firstWithAsParamSignature(FunctionType *function) {
    if (function == nullptr || function->withTypesCount() == 0) {
        return nullptr;
    }
    if (!unmovableWith(function).empty()) {
        return nullptr;
    }
    Type *moved = function->withTypeAt(0);
    if (moved == nullptr || function->exitType() == nullptr) {
        return nullptr;
    }
    FunctionTypeFactory factory;
    // The parameters keep their names: they are how diagnostics, graph dumps and translations refer
    // to them, and the weight keeps the one it was declared with.
    factory.setHasCompileInfo(function->hasArgNames());
    factory.setExitType(function->exitType());
    factory.setResources(function->resources());
    // The `with` list is the source's own, one place earlier.
    for (size_t i = 1; i < function->withTypesCount(); ++i) {
        if (function->withTypeAt(i) == nullptr) {
            return nullptr;
        }
        factory.addWithArg(
            withNameOf(function, i),
            function->withTypeAt(i),
            function->withIsVarAt(i),
            function->withNeedsCompileTimeAt(i));
    }
    // ... and the first ordinary parameter is the value the first `with` port carried.
    factory.addNormArg(withNameOf(function, 0), moved, false);
    for (size_t i = 0; i < function->normTypesCount(); ++i) {
        if (function->normTypeAt(i) == nullptr) {
            return nullptr;
        }
        // A rest parameter is the last ordinary one and stays the last one: it stands for the
        // arguments a call gives past the named parameters, and the moved weight is a named one.
        if (function->hasRest() && i + 1 == function->normTypesCount()) {
            factory.addRestArg(normNameOf(function, i), function->restPack());
            continue;
        }
        factory.addNormArg(
            normNameOf(function, i), function->normTypeAt(i), function->normIsVarAt(i));
    }
    return factory.build();
}

namespace {

/// The type of the call: `(f: F) => firstWithAsParamSignature(F)`. The reinterpreted function is
/// the *exit* type, not the whole type, so a call of the operator is typed as the function it
/// answers (the shape `jvpOperatorSignature` has).
FunctionType *firstWithAsParamOperatorSignature(FunctionType *function) {
    FunctionType *reinterpreted = firstWithAsParamSignature(function);
    if (reinterpreted == nullptr) {
        return nullptr;
    }
    FunctionTypeFactory factory;
    factory.addNormArg("f", function, false);
    factory.setExitType(reinterpreted);
    // The operator value is the callee of the call of the function it answers, and a call is judged
    // by the clause its callee states: the operator states the function's own, the same clause the
    // reinterpreted signature carries.
    return factory.build()->withResources(function->resources());
}

/// `first_with_as_param`: one function in, the same function with its first `with` parameter moved
/// onto the front of the ordinary list, out. No `with` parameter is read by the operator itself.
class FirstWithAsParamResolver final : public FuncTypeResolver {
  public:
    std::optional<FunctionType *>
    resolve(const type_vec_t &with, const type_vec_t &norm) const override {
        if (!with.empty() || norm.size() != 1 || norm[0] == nullptr ||
            norm[0]->code() != TypeCode::Function) {
            return std::nullopt;
        }
        FunctionType *answer = firstWithAsParamOperatorSignature(tt::as_ptr<FunctionType>(norm[0]));
        if (answer == nullptr) {
            return std::nullopt;
        }
        return answer;
    }

    std::optional<std::string> explainRejection(
        const type_vec_t &with, const type_vec_t &norm,
        type::static_args_t normStatics) const override {
        (void)normStatics;
        if (!with.empty()) {
            return "`first_with_as_param` takes no `with` parameter: the function it reinterprets "
                   "is its argument";
        }
        if (norm.size() != 1 || norm[0] == nullptr) {
            return "`first_with_as_param` takes one argument, the function whose signature it "
                   "reinterprets";
        }
        if (norm[0]->code() != TypeCode::Function) {
            return "`first_with_as_param` reinterprets a function's signature: " +
                   norm[0]->toString() + " is not a function";
        }
        const auto *function = tt::as_ptr<FunctionType>(norm[0]);
        if (function->withTypesCount() == 0) {
            return "`first_with_as_param` moves the first `with` parameter onto the ordinary list, "
                   "and this function has no `with` parameter: there is no first one to move";
        }
        const std::string why = unmovableWith(function);
        if (!why.empty()) {
            return why;
        }
        return std::nullopt;
    }

    /// The law, not one instance of it: what the reinterpreted function is for a given `f` is
    /// `firstWithAsParamSignature`'s answer, and the declaration the module publishes says the same
    /// thing in prose (`stdlib/signatures/transforms.cml`). The answer is a function type, so it is
    /// written as one, parenthesised: a reader of this line can see that the result is callable.
    std::string signature() const override {
        return "(f: (...) => any) => ((the first `with` parameter, then the parameters) => any)";
    }

    /// `f` is the only parameter, in every form: `first_with_as_param(f: g)` has to bind to it.
    bool parameterNames(std::vector<std::string> &with, std::vector<std::string> &norm)
        const override {
        with.clear();
        norm = {"f"};
        return true;
    }
};

/// `first_with_as_param(f)` at run time: a function value over a copy of `f`'s graph whose first
/// declared `with` port is an ordinary one and whose signature says so.
slot_t firstWithAsParamKernel(ArgsView &with, ArgsView &norm, Context &ctx) {
    (void)with;
    auto *function = norm.get<::Function *>(0);
    if (function == nullptr || function->graph() == nullptr) {
        throwRuntimeFault(
            RuntimeDiag::RuntimeError, "transforms: first_with_as_param needs a function value");
    }
    const auto *source        = function->graph();
    FunctionType *reinterpreted = firstWithAsParamSignature(source->funcType());
    if (reinterpreted == nullptr) {
        if (source->funcType() != nullptr && source->funcType()->withTypesCount() > 0) {
            const std::string sentence = unmovableWith(source->funcType());
            if (!sentence.empty()) {
                throwRuntimeFault(RuntimeDiag::RuntimeError, "transforms: " + sentence);
            }
        }
        throwRuntimeFault(
            RuntimeDiag::RuntimeError,
            "transforms: first_with_as_param needs a function with a first `with` parameter that "
            "is a value");
    }
    rt::GraphDraftGroup group(
        ctx.shared_from_this(),
        function,
        function->graph() != nullptr
            ? camel::core::context::ContextRuntimeFacts(ctx).programOfRuntimeGraphForFacts(
                  *function->graph(),
                  function->envTable())
            : nullptr);
    const std::string name = std::format("{}__first_with_as_param", source->name());
    // Named after the graph it is built from, so it answers about its name the way that graph does.
    const rt::GraphId made = group.reserve(name, name, source->nameComesFromSource());
    {
        auto &transaction = group.transaction(made);
        auto &draft       = transaction.edit();
        draft.setFuncType(reinterpreted);
        const rt::DraftGraphCloneResult cloned = rt::cloneRuntimeGraphIntoDraft(transaction, source);
        // A copy of a function keeps the names of the variables it captures: a later lift of this
        // copy names a capture it refuses by that name (`guard_capture_closure`: `g`), and the
        // clone itself carries only the nodes (port numbers). The closure ports are the source's,
        // in the source's order, so the names are the source's capture table.
        draft.setCaptureNames(source->captureNames());
        // The reinterpretation: the first declared `with` port is registered as the first ordinary
        // port, and the `with` ports after it keep the order they had. A draft node is reclassified
        // by registering it in one list only -- `appendNormPort` refuses a node that is already a
        // `with` port -- and the clone has registered neither yet, so the two lists are written
        // here once, in the order the new signature names them.
        if (cloned.withPorts.empty()) {
            throwRuntimeFault(
                RuntimeDiag::RuntimeError,
                "transforms: first_with_as_param found a signature with a `with` parameter but a "
                "graph with no `with` port to move");
        }
        // A call of the function by itself hands its `with` values on, and in the copy the first of
        // them is the first ordinary argument: the call names the copy, so a recursion stays a
        // recursion of the function the transform answers (and a tail recursion is still one).
        for (const rt::gc_node_ref_t node : cloned.clonedNodes) {
            const rt::DraftNodeHeader *header = draft.header(node);
            if (header == nullptr || header->kind != rt::GCNodeKind::Func) {
                continue;
            }
            const rt::GCGraph *callee = draft.calleeGraphOf(node);
            if (callee == nullptr || callee->id() != source->id()) {
                continue;
            }
            const std::vector<rt::gc_node_ref_t> withArgs(
                draft.withInputsOf(node).begin(),
                draft.withInputsOf(node).end());
            const std::vector<rt::gc_node_ref_t> normArgs(
                draft.normInputsOf(node).begin(),
                draft.normInputsOf(node).end());
            if (withArgs.size() != cloned.withPorts.size() || withArgs.empty()) {
                continue;
            }
            std::vector<rt::gc_node_ref_t> norm{withArgs.front()};
            norm.insert(norm.end(), normArgs.begin(), normArgs.end());
            const std::vector<rt::gc_node_ref_t> with(withArgs.begin() + 1, withArgs.end());
            draft.setNormInputs(node, norm);
            draft.setWithInputs(node, with);
            draft.setCalleeGraph(node, made);
        }
        draft.appendNormPort(cloned.withPorts.front());
        for (size_t i = 1; i < cloned.withPorts.size(); ++i) {
            draft.appendWithPort(cloned.withPorts[i]);
        }
        for (rt::gc_node_ref_t port : cloned.normPorts) {
            draft.appendNormPort(port);
        }
        // The captures of the source graph are ports too, and the copy has to declare them or a
        // call through the reinterpreted value binds nothing: a copy that declared none binds
        // nothing for a call through the value and answers the zero of every capture's slot.
        for (rt::gc_node_ref_t port : cloned.closureNodes) {
            draft.appendClosureNode(port);
        }
        if (cloned.entryNode != rt::kInvalidNodeRef) {
            draft.setEntryNode(cloned.entryNode);
        }
        if (cloned.exitNode != rt::kInvalidNodeRef) {
            draft.setExitNode(cloned.exitNode);
        }
        if (cloned.outputNode != rt::kInvalidNodeRef) {
            draft.setOutputNode(cloned.outputNode);
        }
        if (cloned.returnNode != rt::kInvalidNodeRef) {
            draft.setReturnNode(cloned.returnNode, cloned.returnKind);
        }
        draft.setFlags(source->flags());
        // The copy is the same function with one port reclassified, so it declares what the source
        // declares: a rule written for the function (`#vjp(rule)`) is still its rule.
        draft.setDeclarationFacts(source->declarationFacts());
        for (const rt::GCGraph *rule : source->ruleGraphs()) {
            if (rule != nullptr) {
                draft.addRuleGraphRef(rule->id());
            }
        }
        // A rule argument the environment tables name is a by-name rule entry of the source: the
        // copy declares the same rule and keeps the key, so the table answers it where the copy
        // runs, the same answer a by-name direct call gets.
        for (size_t i = 0; i < source->refs().size(); ++i) {
            if (source->isNamedRef(i) && (source->refRoles(i) & rt::kGraphRefRule) != 0) {
                draft.addRuleGraphNameRef(source->refName(i));
            }
        }
    }
    group.encode();
    auto *reinterpretedGraph = group.encoded(made);
    if (reinterpretedGraph == nullptr) {
        throwRuntimeFault(
            RuntimeDiag::RuntimeError,
            "transforms: first_with_as_param could not publish the graph it built");
    }
    // The copy is the source function with one port reclassified, so its by-name calls resolve in
    // the table the source names them in: a value carries its table, and a copy that dropped it
    // would have no names to lift from when a later transform reads the value (jvp on the
    // `first_with_as_param` copy of a function whose calls are by name is the case that found
    // this). The source's table is the closure table of the value the transform was handed, so
    // this is the table counterpart of the copied graph.
    auto *copy = ::Function::create(
        reinterpretedGraph,
        function->tupleType(),
        mm::autoSpace(),
        function->envTable());
    if (::Tuple *closure = function->tuple()) {
        for (size_t i = 0; i < closure->size(); ++i) {
            copy->tuple()->set<slot_t>(i, closure->get<slot_t>(i), function->tupleType());
        }
    }
    // The reading: the two port lists before and after, so a run says what moved rather than that
    // something did. `with_in` / `params_in` are the source graph's declared `with` ports and its
    // ordinary ones; `with_out` / `params_out` are the copy's. The copy having no `with` port is the
    // fact a caller of this transform can check: a `with` value is what the forward and reverse
    // transforms have no place to take a direction in from, so a function whose answer has to move
    // with the weight is built without one.
    readings() << "REINTERP first_with_as_param function=" << source->name()
               << " with_in="
               << (source->funcType() != nullptr ? source->funcType()->withTypesCount() : 0)
               << " params_in="
               << (source->funcType() != nullptr ? source->funcType()->normTypesCount() : 0)
               << " with_out="
               << (reinterpretedGraph->funcType() != nullptr
                       ? reinterpretedGraph->funcType()->withTypesCount()
                       : 0)
               << " params_out="
               << (reinterpretedGraph->funcType() != nullptr
                       ? reinterpretedGraph->funcType()->normTypesCount()
                       : 0)
               << " graph=" << rt::toValue(made) << std::endl;
    return toSlot<::Function *>(copy);
}

} // namespace

const std::vector<oper_group_ptr_t> &firstWithAsParamOperatorGroups() {
    static const std::vector<oper_group_ptr_t> groups = {
        OperatorGroup::create(
            "first_with_as_param",
            {{"transforms:first_with_as_param", std::make_shared<FirstWithAsParamResolver>()}}),
    };
    return groups;
}

std::unordered_map<std::string, operator_t> firstWithAsParamOperatorKernels() {
    return {
        {"first_with_as_param", &firstWithAsParamKernel},
    };
}

void registerFirstWithAsParamOperatorMetadata() {
    // It clones a graph: the call does something the compiler cannot see from the arguments alone,
    // so it is declared as not pure, like the module's other transforms.
    camel::core::OperatorTable::instance().declare(
        "transforms", {{"first_with_as_param", false}});
    // The kernel clones `f`'s graph into a draft and registers the moved port: it reads a graph and
    // builds one, and touches no resource while it does. Its declaration in
    // stdlib/signatures/transforms.cml writes no `uses` clause, which is the same claim; the
    // reading it prints goes to the diagnostic side. So the resource claim is the pure one, and not
    // a foldable one -- the compiler cannot compute a call of it ahead of time (`foldable` false;
    // operator_table.h).
    camel::core::OperatorTable::instance().set(
        "transforms:first_with_as_param",
        {.pure = true, .readsGraphs = true, .macro = true, .foldable = false});
    // How a call is written: one function and no `with` parameters of its own.
    camel::core::OperatorTable::instance().declareCallForm(
        "transforms:first_with_as_param",
        {.name = "first_with_as_param", .minArgs = 1, .withCount = 0, .declaredByModule = true});
}

} // namespace camel::transforms