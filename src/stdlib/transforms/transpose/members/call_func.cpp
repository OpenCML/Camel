// Copyright (c) the OpenCML Organization
// SPDX-License-Identifier: MIT

/*
 * A call: the callee's transposed member is built (once per participating set) and this
 * step hands it the call's values and the cotangent of its answer. The two labels are one
 * arm -- a `Func` value is the callee met as a value -- and the arm reads which it is.
 *
 * The arm of `buildTransposeMember`'s switch for this family, moved here whole: the same lines, the
 * same comments, the same order, indented one level less (the project formatter joins the few
 * continuations that then fit). Nothing was deleted and nothing was merged with a neighbour -- the
 * duplication this file makes visible beside its siblings is the next step's subject.
 */

#include "../closure_expand.h"
#include "../signature.h"
#include "../transpose_operator.h"
#include "camel/runtime/env_table.h"
#include "camel/runtime/graph_refs.h"
#include "camel/runtime/program.h"
#include "transpose/walk_member.h"

#include <algorithm>
#include <cstdint>
#include <functional>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace camel::transforms {

using camel::runtime::gateWaitsOf;
using camel::runtime::valueBehindGates;

namespace mm = camel::core::mm;
namespace rt = camel::runtime;
using camel::core::type::ArrayType;
using camel::core::type::FunctionType;
using camel::core::type::Type;
using camel::runtime::gc_node_ref_t;
using camel::runtime::GraphId;

namespace {

/// The participating flags of a closure's captured values, for a member built for a set of
/// participating places. A capture whose type has a tangent space is a linear place like any other;
/// a capture without one (a flag, an index, a string, a function value) is read as a value
/// (`skeleton.cn.md` 2.5: the linear part of the captures is transposed as usual, the rest are
/// values). Under a full transposition (`places` empty) the signature's own law answers the
/// discrete captures with their typed zeros, exactly as it does for a parameter (signature.cpp).
std::vector<bool>
expandedPlacesOf(const std::vector<Type *> &captures, const std::vector<bool> &places) {
    if (places.empty()) {
        return {};
    }
    std::vector<bool> flags;
    flags.reserve(captures.size() + places.size());
    for (Type *const type : captures) {
        flags.push_back(type != nullptr && camel::core::tangentSpaceOf(type).hasSpace());
    }
    flags.insert(flags.end(), places.begin(), places.end());
    return flags;
}

std::string_view graphNameOf(const rt::GCGraph *graph) {
    return graph != nullptr ? std::string_view(graph->name()) : std::string_view("<none>");
}

} // namespace

bool MemberWalk::nodeClosureCall(
    const ClosureCallSite &call, gc_node_ref_t ref, std::string_view calleeName) {
    // Skeleton 6.1: a call of a closure is a call of its **code with the captures as leading
    // ordinary parameters**. The call site (`call`) names, for every parameter of that expanded
    // graph, the source value it stands for -- the captures first (the values the closure
    // captured), then the code's own arguments -- and the declared `with` arguments it hands on.
    // This step transposes it exactly as any other callee: the member of the expanded graph, built
    // once per participating set, then the call with the value arguments, the cotangent, and the
    // answers back on the source values the signature is about.
    rt::GCGraph *const code      = call.code;
    FunctionType *const codeType = code != nullptr ? code->funcType() : nullptr;
    const size_t params          = codeType != nullptr ? codeType->normTypesCount() : 0;
    if (code == nullptr || params == 0 || call.sources.size() != params) {
        refuse(TransposeRefusalCause::CallNoTranspose);
        os << " node=" << ref << " callee=" << calleeName << " params=" << params
           << " sources=" << call.sources.size() << '\n';
        return false;
    }
    GraphId transposed = rt::kInvalidGraphId;
    {
        const auto known = state.callees.find({code, call.participates});
        if (known == state.callees.end()) {
            transposed = group.reserve(
                "transpose_of_" + std::string(code->name()),
                "transpose_of_" + std::string(code->name()),
                code->nameComesFromSource());
            state.callees.emplace(TransposeState::MemberKey{code, call.participates}, transposed);
            // The expanded graph lives in a program of its own (`closure_expand.cpp`): the walk
            // reads the code's names there while it builds the member, and the member itself is a
            // member of this group, so the program is put back before anything else is reserved.
            const rt::Program *const reading = state.program;
            state.program                    = call.program;
            const bool built =
                buildTransposeMember(state, code, transposed, os, call.participates, nullptr, true);
            state.program = reading;
            if (!built) {
                // The callee's own refusal is the answer: keep its cause, and name the call that
                // reached it. A refusal the callee recorded is not rewritten into a call refusal,
                // which would send a reader to the wrong function.
                if (state.refusal.cause == TransposeRefusalCause::Rule) {
                    const TransposeRefusal nested = state.refusal;
                    refuse(TransposeRefusalCause::Rule);
                    state.refusal = nested;
                    os << " node=" << ref << " callee=" << calleeName << " uri=" << nested.uri
                       << " why=the-callee-has-no-rule\n";
                    return false;
                }
                const TransposeRefusal nested = state.refusal;
                refuse(TransposeRefusalCause::CallNoTranspose);
                state.refusal = nested;
                os << " node=" << ref << " callee=" << calleeName << '\n';
                return false;
            }
        } else {
            transposed = known->second;
        }
    }
    std::vector<size_t> answersOf;
    FunctionType *const transposedType = transposeSignature(
        codeType,
        call.participates,
        &answersOf,
        &needsOf(state, call.program, code, call.participates),
        code->lineage() != rt::kInvalidGraphId);
    if (transposedType == nullptr || transposedType->normTypesCount() == 0) {
        refuse(TransposeRefusalCause::CallNoTranspose);
        os << " node=" << ref << " callee=" << calleeName << " signature\n";
        return false;
    }
    const size_t memberValues = transposedType->normTypesCount() - 1;
    const auto answered       = [&](size_t i) {
        return std::find(answersOf.begin(), answersOf.end(), i) != answersOf.end();
    };
    std::vector<gc_node_ref_t> arguments;
    // The arguments the member takes as values: one per parameter its signature answers nothing
    // for (`answersOf` is the signature's own list, not a second reading of the type).
    for (size_t i = 0; i < params; ++i) {
        if (answered(i)) {
            continue;
        }
        const gc_node_ref_t source   = call.sources[i];
        const gc_node_ref_t argument = forward(source);
        if (argument == rt::kInvalidNodeRef) {
            // In a probe the value is the caller's parameter: the member asks for it as a value
            // port (`askForParametersBehind`, the parameters the value is computed from) and the
            // next round fills it, so an ask that learned a new port abandons this attempt without
            // a refusal; a value that is nobody's parameter stays unforwarded and refuses the call
            // by name.
            if (askForParametersBehind(source)) {
                return false;
            }
            noteUnforwardedCause(walkCtx, stoppedAtARegion, forward, source, i);
            os << " param=" << i << " node=" << ref << " arg=" << source << " callee=" << calleeName
               << " callee-params=" << params << " sources=" << call.sources.size() << '\n';
            return false;
        }
        arguments.push_back(argument);
    }
    // The values the expanded member needs and its own parameters cannot give it: the capture
    // ports of the signature, in the set's order, forwarded from the same source values.
    for (const size_t idx : needsOf(state, call.program, code, call.participates)) {
        if (idx >= params) {
            refuse(TransposeRefusalCause::CallNoTranspose);
            os << " node=" << ref << " callee=" << calleeName << " need=" << idx << '\n';
            return false;
        }
        const gc_node_ref_t source   = call.sources[idx];
        const gc_node_ref_t captured = forward(source);
        if (captured == rt::kInvalidNodeRef) {
            if (askForParametersBehind(source)) {
                return false;
            }
            noteUnforwardedCause(walkCtx, stoppedAtARegion, forward, source, idx);
            os << " param=" << idx << " node=" << ref << " arg=" << source
               << " callee=" << calleeName << '\n';
            return false;
        }
        arguments.push_back(captured);
    }
    if (arguments.size() != memberValues) {
        refuse(TransposeRefusalCause::CallNoTranspose);
        os << " node=" << ref << " callee=" << calleeName << " values=" << arguments.size()
           << " member=" << memberValues << '\n';
        return false;
    }
    if (call.withSources.size() != transposedType->withTypesCount()) {
        refuse(TransposeRefusalCause::CallNoTranspose);
        os << " node=" << ref << " callee=" << calleeName << " withs=" << call.withSources.size()
           << " member-withs=" << transposedType->withTypesCount() << '\n';
        return false;
    }
    Type *const answerType    = transposedType->exitType();
    gc_node_ref_t calleeValue = rt::kInvalidNodeRef;
    if (call.calleeValue) {
        auto *const closureType = camel::core::type::TupleType::create(std::vector<Type *>{});
        calleeValue =
            group.materializeFunctionValue(walkCtx.member, transposed, transposedType, closureType);
    }
    std::vector<gc_node_ref_t> withArguments;
    if (calleeValue != rt::kInvalidNodeRef) {
        withArguments.push_back(calleeValue);
    }
    for (size_t i = 0; i < call.withSources.size(); ++i) {
        const gc_node_ref_t forwarded = forward(call.withSources[i]);
        if (forwarded == rt::kInvalidNodeRef) {
            if (askForParametersBehind(call.withSources[i])) {
                return false;
            }
            noteUnforwardedCause(walkCtx, stoppedAtARegion, forward, call.withSources[i], params);
            os << " node=" << ref << " callee=" << calleeName << " with=" << i
               << " with-value=" << call.withSources[i] << '\n';
            return false;
        }
        withArguments.push_back(forwarded);
    }
    std::vector<gc_node_ref_t> callArgs;
    callArgs.reserve(arguments.size() + 2);
    callArgs.insert(callArgs.end(), arguments.begin(), arguments.end());
    callArgs.push_back(cotangent[ref]);
    const gc_node_ref_t made = call.calleeValue ? draft.addCallNode(answerType, rt::GCCallBody{})
                                                : draft.addFuncNode(transposed, answerType);
    draft.setNormInputs(made, callArgs);
    if (!withArguments.empty()) {
        draft.setWithInputs(made, withArguments);
    }
    // The answers go back on the source values the expanded signature answers for -- the captured
    // values first, the arguments after -- the same routing every call site makes.
    const auto *answerTuple = answerType == nullptr
                                  ? nullptr
                                  : dynamic_cast<const camel::core::type::TupleType *>(answerType);
    for (size_t k = 0; k < answersOf.size(); ++k) {
        if (answersOf[k] >= params) {
            continue;
        }
        if (answerTuple == nullptr) {
            addCotangent(call.sources[answersOf[k]], made);
            continue;
        }
        const gc_node_ref_t part =
            draft.addMemberReadNode(answerTuple->typeAt(k), static_cast<uint32_t>(k));
        draft.setNormInputs(part, std::span<const gc_node_ref_t>(&made, 1));
        addCotangent(call.sources[answersOf[k]], part);
    }
    return true;
}

bool MemberWalk::nodeCallFunc(
    gc_node_ref_t ref, NodeCase nodeCase, const camel::runtime::GCNode *node) {
    // A call reaches its callee one of two ways in this graph model: a CALL node whose
    // first input is the callee's value, or a FUNC node that is the call itself, with
    // the arguments as its norm inputs. Both are one fact -- a graph is called here --
    // and both are transposed the same way: the callee's transpose is a graph of its
    // own, built beside this one, once per callee (the rule `jvp` reads for a lifted
    // function, so two calls of one function call one graph). The call site passes
    // what the transposed callee takes, its own parameters as they stand -- they are
    // the values the call already has -- and then the cotangent.
    const bool isCall = nodeCase == NodeCase::Call;
    const auto inputs = function->normInputsOf(ref);
    // Where the callee arrives from. A value kept in a `let` is a DATA node naming its
    // graph and the call takes it as a `with` input, with only the arguments as norm
    // inputs; a FUNC node is the call itself. Both name a graph, so both transpose the
    // same way. The call's **operands** are not a place a callee arrives from: they are
    // what the call is applied to, and a call among them is that argument's business.
    GraphId calleeId  = function->calleeIdOf(ref);
    if (!rt::isValid(calleeId) && !isCall) {
        if (const rt::GCGraph *named = state.program != nullptr
                                           ? state.program->calleeOf(
                                                 state.program->enclosingTable(*function),
                                                 *function,
                                                 ref)
                                           : nullptr)
            calleeId = named->id();
    }
    size_t argumentAt = 0;
    // What the one entry that names a *value* answered, when it was asked. Empty means
    // `calleeIdOf` answered and no value had to be named.
    std::string_view namedReason;
    if (!rt::isValid(calleeId)) {
        // A value the call takes as a `with` input comes first: a function held in a
        // `let` (a DATA node naming its graph) and a value this graph closed over (the
        // linear half a cut hands out) both arrive that way, and a call that has one
        // has its arguments as its norm inputs.
        //
        // The **operands** are not asked for the callee at all, and one reading of that
        // question is why: a FUNC node's first *argument* is read as its callee as soon
        // as that argument is a call itself. For `split`'s backward
        // half, whose call of `lin` takes the tangent cell `mul_tangent(..)` as its one
        // argument, that reads as a call of `mul_tangent` with five parameters and four
        // arguments
        // (`skip=call-no-transpose ... params=4`); for `h(g(x), 1.0)`, where `h` is a
        // closure the body assembled, the walk would transpose `g` -- the callee of the
        // first *argument* -- and write the transposed CALL with no `with` input, which
        // `GCGraph` refuses to run (`Runtime graph 'transpose_of_f' has CALL node 2
        // without callee input`). A callee that names no graph is refused below, by
        // name, which is the reading a reader can act on.
        const auto captured = function->withInputsOf(ref);
        if (!captured.empty()) {
            // **Which graph does this *value* name** -- not "what does the node answer
            // as a callee" (`staticFunctionGraphOf`). A FUNC node is a call written by
            // name, and its value is that call's *answer*: for `mk(x)(2.0)` the `with`
            // input is the FUNC node `mk(x)`, and asking `calleeIdOf` answered `mk` --
            // this call's callee read as its argument's callee (as in
            // `TRANSPOSE function=mk skip=signature` and `callee=mk`). The value names
            // a graph when it *is* one: a DATA node holding a function, and nothing
            // else. Everything else is handled by its content below -- a Port is a
            // value this graph receives, and its transpose is `transpose(v)`; a call's
            // answer is a value too, and its transpose is the same `transpose(v)`.
            const auto named = function->staticFunctionGraphOf(captured.front());
            const GraphId fromValue =
                named.graph != nullptr ? named.graph->id() : camel::runtime::kInvalidGraphId;
            namedReason                                = named.reason;
            const camel::runtime::GCNode *capturedNode = function->node(captured.front());
            const bool received =
                capturedNode != nullptr && capturedNode->kind == rt::GCNodeKind::Port;
            if (rt::isValid(fromValue) || received) {
                calleeId   = fromValue;
                argumentAt = 0;
            }
        }
    }
    // The operands are not asked: a value written where a *function* is expected is
    // still an operand of this call, and reading one as the callee is the defect the
    // comment above records. With nothing left to ask, a call whose callee names no
    // graph falls to the `callee == nullptr` reading below, which names *why* it has no
    // graph -- the reading a reader can act on, instead of a diagram the runtime
    // refuses to run.
    if (!rt::isValid(calleeId) && !isCall) {
        calleeId   = function->calleeIdOf(ref);
        argumentAt = 0;
    }
    // A call through a value this graph **receives** (a Port) may pass no ordinary argument: the
    // callee is that value, the call is `transpose(v)` applied to its cotangent, and a function
    // whose parameters take no argument answers the empty tuple of cotangents (`portParametersOf`:
    // a `()` place is an answer, not an argument). A call with no operand to read and no callee to
    // transpose is still refused with the node's kind: a closure the body built --
    // `let h = func () { x }; h()` -- is not a value the graph receives.
    bool receivedCallee = false;
    if (isCall) {
        const auto carried = function->withInputsOf(ref);
        const camel::runtime::GCNode *const carriedNode =
            !carried.empty() && carried.front() < nodeCount ? function->node(carried.front())
                                                            : nullptr;
        receivedCallee = carriedNode != nullptr && carriedNode->kind == rt::GCNodeKind::Port;
    }
    if (inputs.size() <= argumentAt && !rt::isValid(calleeId) && !receivedCallee) {
        refuse(TransposeRefusalCause::Kind);
        os << " node=" << ref << " kind=" << static_cast<int>(node->kind) << '\n';
        return false;
    }
    auto *callee = state.program->graph(calleeId);
    if (callee == nullptr) {
        // The callee is the value the first input carries, and a value that is itself
        // computed -- a call's result, a returned closure -- names no graph here.
        //
        // **Unless it is a linear function known at run time**, which is exactly what a
        // cut hands out: `split`'s second half is a closure value, so a body that calls
        // it (every backward half that has a call in it does) calls a value and not a
        // graph. Transposing it is the same rule as transposing a graph, one level
        // down: the transposition of `v` is `transpose(v)` -- the operator, written
        // once in the transposed graph -- and the call is that result applied to the
        // cotangent. No node reads a closure cell, and nothing is recomputed.
        const auto capturedValues   = function->withInputsOf(ref);
        const gc_node_ref_t carrier = capturedValues.empty()
                                          ? (inputs.empty() ? rt::kInvalidNodeRef : inputs.front())
                                          : capturedValues.front();
        // The callee is a **closure value the body holds**: a `Bind` of a code over the values it
        // captured. The call is the expanded call `closure_expand.h` states: the member of the
        // expanded code, handed the captures the `Bind` carries and this call's arguments, in place
        // of the `transpose(v)` reading below -- which has no place for a capture's cotangent.
        // Refused by name when the code cannot be expanded; never read as one of the other values.
        {
            const camel::runtime::GCNode *const carrierNode =
                carrier < nodeCount ? function->node(carrier) : nullptr;
            if (carrierNode != nullptr && carrierNode->kind == rt::GCNodeKind::Bind &&
                !capturedValues.empty()) {
                const auto boundInputs = function->withInputsOf(carrier);
                const std::vector<gc_node_ref_t> bound(boundInputs.begin(), boundInputs.end());
                const rt::GCGraph *const code = state.program != nullptr
                                                    ? state.program->calleeOf(
                                                          state.program->enclosingTable(*function),
                                                          *function,
                                                          carrier)
                                                    : nullptr;
                std::string why;
                const ClosureExpansion *const expansion =
                    code != nullptr ? expandedClosureCode(state, code, bound.size(), why) : nullptr;
                if (expansion == nullptr) {
                    refuse(TransposeRefusalCause::CallNoTranspose);
                    os << " node=" << ref << " callee=closure value=" << carrier << " why="
                       << (code != nullptr ? why : std::string("the-closure-has-no-code")) << '\n';
                    return false;
                }
                const FunctionType *const codeType = expansion->graph->funcType();
                const size_t captures              = expansion->captures.size();
                const size_t codeParams            = codeType->normTypesCount();
                const size_t declaredWiths         = codeType->withTypesCount();
                const auto callWiths               = function->withInputsOf(ref);
                if (bound.size() != captures || bound.size() + inputs.size() != codeParams ||
                    callWiths.size() != 1 + declaredWiths) {
                    refuse(TransposeRefusalCause::CallNoTranspose);
                    os << " node=" << ref << " callee=closure value=" << carrier
                       << " captures=" << bound.size() << "/" << captures
                       << " args=" << inputs.size() << "/" << codeParams
                       << " withs=" << (callWiths.empty() ? 0 : callWiths.size() - 1) << "/"
                       << declaredWiths << '\n';
                    return false;
                }
                // The expanded code's parameters are the captures first, then the code's own; the
                // call's own arguments are only the tail, so the participation of the leading
                // places is read over the whole argument list (captures then arguments).
                std::vector<gc_node_ref_t> allArgs(bound.begin(), bound.end());
                allArgs.insert(allArgs.end(), inputs.begin(), inputs.end());
                const ParticipatingPlaces places = participatingPlacesOf(
                    walkCtx,
                    function,
                    allArgs,
                    0,
                    codeType,
                    codeParams,
                    portParameter,
                    paramCount);
                if (places.layoutMissing) {
                    refuse(TransposeRefusalCause::CallNoTranspose);
                    os << " node=" << ref << " callee=closure params=" << codeParams
                       << " kind=call-layout\n";
                    return false;
                }
                ClosureCallSite call;
                call.code        = expansion->graph;
                call.program     = expansion->program;
                call.captures    = captures;
                call.calleeValue = true;
                call.sources.insert(call.sources.end(), bound.begin(), bound.end());
                call.sources.insert(call.sources.end(), inputs.begin(), inputs.end());
                call.withSources.assign(callWiths.begin() + 1, callWiths.end());
                // `places.places` is already the expanded code's reading -- the captures are its
                // leading parameters, and the set was read over them and the arguments together.
                call.participates = places.places;
                return nodeClosureCall(call, ref, graphNameOf(expansion->graph));
            }
        }
        // The callee is a value the graph can *carry into the member*: the same forward a
        // coefficient of a law goes through. A value built only from captures, constants,
        // their member reads and operations is built again in the transposed graph, and
        // the call becomes `transpose(v)` applied to the cotangent -- the operator written
        // once there, on the value the forward copy answers.
        //
        // What the transposed function is handed is its cotangent and the values its
        // rules read; `transpose(f)` is typed from `f`'s type and no body (the
        // declaration in `lib/types/types.cml#Transpose`), so a value that needs a
        // parameter's own value is refused where it stands: that value would have to be
        // a port the operator never promised (`parameter-value-not-promised`). The
        // value's kind is no reading of this: a Port, a call's answer, a member read and
        // an operator's result are asked the same question of the forward, which is the
        // one place that knows what the new graph can build.
        //
        // A callee the body built **out of a parameter** is the language's linearity
        // rule -- `f(x) = mk(x)(2.0)` applies a function `x` produced, so `f` is not
        // linear in `x` -- and is refused as that, naming the parameter.
        const camel::runtime::GCNode *carrierNode =
            carrier < nodeCount ? function->node(carrier) : nullptr;
        const bool carried = !capturedValues.empty() && carrierNode != nullptr &&
                             carrierNode->kind == rt::GCNodeKind::Port;
        const auto *linearType =
            carrierNode != nullptr
                ? tt::as_ptr<FunctionType>(const_cast<Type *>(carrierNode->dataType()))
                : nullptr;
        FunctionType *transposedType =
            linearType != nullptr ? transposeOperatorType(const_cast<FunctionType *>(linearType))
                                  : nullptr;
        // The refusal names the node that carries that value and its kind rather than the node
        // that uses it: the reading is about the callee's value, which the callee's name does not
        // spell.
        const auto describe = [&](gc_node_ref_t value) {
            return describeNodeValue(walkCtx, value);
        };
        // The parameter a value is computed from, read off its normal operands up to a port of
        // this graph: the port's parameter through `portParameter`. Read only -- nothing is
        // recorded on the value's behalf, so a value the forward cannot build stays refused.
        const auto parameterBehind = [&](gc_node_ref_t value) -> std::optional<size_t> {
            const auto ports = function->normPorts();
            std::vector<bool> seen(nodeCount, false);
            std::vector<gc_node_ref_t> work{value};
            while (!work.empty()) {
                const gc_node_ref_t on = work.back();
                work.pop_back();
                if (on >= nodeCount || seen[on]) {
                    continue;
                }
                seen[on] = true;
                for (size_t i = 0; i < ports.size(); ++i) {
                    if (ports[i] == on) {
                        return i < portParameter.size() ? std::optional<size_t>(portParameter[i])
                                                        : std::optional<size_t>(i);
                    }
                }
                for (const gc_node_ref_t input : function->normInputsOf(on)) {
                    work.push_back(input);
                }
            }
            return std::nullopt;
        };
        // The answer of a call through a value read a member at a time has its
        // cotangent in the members' slots: the join writes it as one value, the shape
        // the transposed function takes, and adds any whole cotangent the answer also
        // carries.
        if (const auto slots = memberCotangents.find(ref);
            slots != memberCotangents.end() && !joinMemberRead(ref, slots->second)) {
            return false;
        }
        const gc_node_ref_t cotangentOfCall = cotangent[ref];
        if (transposedType != nullptr && transposedType->exitType() != nullptr &&
            cotangentOfCall != rt::kInvalidNodeRef) {
            // The arguments the caller passes, not the places the type declares: a `()` place is
            // an answer the half gives and never an argument it takes, so the count is the one the
            // port rule names. A linear half a cut hands out carries one `()` place for every
            // parameter with no direction to pass (`splitHalvesWith`'s backward signature) and its
            // call passes no argument for it.
            const size_t linearParams = portParametersOf(linearType).size();
            if (inputs.size() != linearParams) {
                refuse(TransposeRefusalCause::CallNoTranspose);
                os << " node=" << ref << " callee=none value=" << carrier
                   << " args=" << inputs.size() << " params=" << linearParams << '\n';
                return false;
            }
            const gc_node_ref_t forwarded = forward(carrier);
            if (forwarded == rt::kInvalidNodeRef) {
                // The forward is what knows the new graph cannot build this value. A parameter's
                // own value is the promise the transposed signature has no room for; a value the
                // body built out of a parameter is the linearity rule; anything else is a value
                // the body computed and the transposed graph does not build again.
                if (const std::optional<size_t> own = parameterOwnValue(carrier); own.has_value()) {
                    refuse(TransposeRefusalCause::ParameterValueNotPromised, own);
                    os << " node=" << ref << " callee=none value=" << describe(carrier);
                    if (!namedReason.empty()) {
                        os << " reason=" << namedReason;
                    }
                    os << '\n';
                    return false;
                }
                if (const std::optional<size_t> builtFrom = parameterBehind(carrier);
                    builtFrom.has_value() && *builtFrom < function->funcType()->normTypesCount()) {
                    refuse(TransposeRefusalCause::CalleeBuiltFromAParameter, builtFrom);
                    os << " node=" << ref << " callee=none value=" << describe(carrier)
                       << " built-from=" << *builtFrom;
                    if (!namedReason.empty()) {
                        os << " reason=" << namedReason;
                    }
                    os << '\n';
                    return false;
                }
                refuse(TransposeRefusalCause::CallValueComputedByTheBody);
                os << " node=" << ref << " callee=none value=" << describe(carrier);
                if (!namedReason.empty()) {
                    os << " reason=" << namedReason;
                }
                os << '\n';
                return false;
            }
            const gc_node_ref_t operand =
                draft.addOperNode(transposedType, nullptr, transposeOperator());
            draft.setNormInputs(operand, std::span<const gc_node_ref_t>(&forwarded, size_t(1)));
            // `transpose(v)` is the **transposed function**; the answer of the call is
            // what that function answers when it is applied to the cotangent, one level
            // deeper than the operator's own type: `(f) => (cotangent) =>
            // (..cotangents)`.
            const auto *transposedFunction = tt::as_ptr<FunctionType>(transposedType->exitType());
            if (transposedFunction == nullptr || transposedFunction->exitType() == nullptr) {
                refuse(TransposeRefusalCause::CallNoTranspose);
                os << " node=" << ref << " callee=none value=" << carrier
                   << " no-transposed-signature\n";
                return false;
            }
            Type *const answerType             = transposedFunction->exitType();
            const gc_node_ref_t transposedCall = draft.addCallNode(answerType);
            if (lastValueCall != rt::kInvalidNodeRef) {
                draft.setOrderInputs(
                    transposedCall,
                    std::span<const gc_node_ref_t>(&lastValueCall, 1));
            }
            lastValueCall = transposedCall;
            draft.setNormInputs(
                transposedCall,
                std::span<const gc_node_ref_t>(&cotangentOfCall, size_t(1)));
            draft.setWithInputs(
                transposedCall,
                std::span<const gc_node_ref_t>(&operand, size_t(1)));
            // A callee that answers one value answers it directly (`float`), not as the
            // first member of a tuple, so the count below is asked of a tuple and every
            // other answer is the one value it is -- the `: 1` branch, which `as_ptr`
            // could not reach.
            const auto *answerTuple =
                answerType != nullptr && answerType->code() == camel::core::type::TypeCode::Tuple
                    ? tt::as_ptr<camel::core::type::TupleType>(answerType)
                    : nullptr;
            const size_t answerCount = answerTuple != nullptr ? answerTuple->size() : 1;
            // The answer carries one slot per parameter a cotangent is answered for, in parameter
            // order (`transposeSignature`), while the call passes one argument per parameter that
            // takes a port (`portParametersOf`): a `()` place is an answer with an empty slot and
            // takes no argument, so its cotangent is nothing to add and the slots after it pair
            // with the arguments the same reading names. The count is read from that reading, not
            // from the argument count: a linear half a cut hands out carries one `()` place for
            // every parameter with no direction, and its call passes no argument for it.
            std::vector<size_t> answered;
            transposeSignature(
                const_cast<FunctionType *>(linearType),
                {},
                &answered,
                nullptr,
                false);
            const std::vector<size_t> argumentParams = portParametersOf(linearType);
            for (const size_t parameter : argumentParams) {
                if (std::find(answered.begin(), answered.end(), parameter) == answered.end()) {
                    // A parameter the transposed member takes as a value: the call would have to
                    // hand it that value as well as the cotangent, and this step hands it the
                    // cotangent only. Refused by name, never written as a call of the wrong arity.
                    refuse(TransposeRefusalCause::CallNoTranspose);
                    os << " node=" << ref << " callee=none value=" << carrier
                       << " value-parameter=" << parameter << " args=" << inputs.size() << '\n';
                    return false;
                }
            }
            if (answered.size() != answerCount || argumentParams.size() != inputs.size()) {
                refuse(TransposeRefusalCause::CallNoTranspose);
                os << " node=" << ref << " callee=none value=" << carrier
                   << " answers=" << answerCount << " slots=" << answered.size()
                   << " args=" << inputs.size() << " ports=" << argumentParams.size() << '\n';
                return false;
            }
            for (size_t slot = 0; slot < answered.size(); ++slot) {
                const auto argument =
                    std::find(argumentParams.begin(), argumentParams.end(), answered[slot]);
                if (argument == argumentParams.end()) {
                    // A `()` place: its answer slot is the empty tuple and no argument stands in
                    // it.
                    continue;
                }
                const size_t at = static_cast<size_t>(argument - argumentParams.begin());
                if (answerTuple == nullptr) {
                    // One parameter, one answer: the cotangent is the call's value.
                    addCotangent(inputs[at], transposedCall);
                    break;
                }
                const gc_node_ref_t part =
                    draft.addMemberReadNode(answerTuple->typeAt(slot), static_cast<uint32_t>(slot));
                draft.setNormInputs(part, std::span<const gc_node_ref_t>(&transposedCall, 1));
                addCotangent(inputs[at], part);
            }
            return true;
        }
        // **Not linear in the parameter this call was built from.** A bare
        // `transpose(f)` reads every parameter of `f` as a linear input, and a call
        // whose **callee the body made out of a parameter** is not one: `f(x) =
        // mk(x)(2.0)` applies a function `x` produced, so the call is a second-order
        // use of `x` and `f` is not linear in it. That is the language's rule, and the
        // sentence names the parameter -- the edit a reader can make -- instead of
        // saying the answer has no source, which is this walk's state and not the
        // language's.
        if (!carried && !capturedValues.empty()) {
            if (const std::optional<size_t> builtFrom = parameterBehind(capturedValues.front());
                builtFrom.has_value() && *builtFrom < function->funcType()->normTypesCount()) {
                refuse(TransposeRefusalCause::CalleeBuiltFromAParameter, builtFrom);
                os << " node=" << ref << " callee=none value=" << describe(capturedValues.front())
                   << " built-from=" << *builtFrom;
                if (!namedReason.empty()) {
                    os << " reason=" << namedReason;
                }
                os << '\n';
                return false;
            }
        }
        refuse(TransposeRefusalCause::CallNoTranspose);
        os << " node=" << ref << " callee=none value=" << describe(inputs.front());
        if (!capturedValues.empty()) {
            os << " with=" << describe(capturedValues.front());
        }
        if (!namedReason.empty()) {
            os << " reason=" << namedReason;
        }
        if (carried && transposedType == nullptr) {
            // The value is a function and the law says nothing about its transpose: the
            // reason is the law's own, read from the same predicate the operator's type
            // resolver reads.
            os << " no-transpose-for-this-value";
        }
        os << '\n';
        return false;
    }
    GraphId transposed = rt::kInvalidGraphId;
    // The member is built below, once the participating set is known: a callee whose
    // arguments the rule marked as tangents is transposed as the linear map it is, and
    // its member answers only for those. Building it here would build the
    // every-parameter form and then call it with the tangents' arguments missing. The
    // member takes the callee's *non-answering* parameters as values and then the
    // cotangent, and answers one cotangent for each parameter it answers for. Which
    // those are is `transposeSignature`'s answer, read here rather than counted a
    // second time: for `xs[i]` the member reads the `int` index and answers the array's
    // cotangent alone -- the array is a linear input, not a value -- so its answer is a
    // one-long tuple of arrays and not `(float, float)`, and the one value the call
    // hands it is the index.
    const size_t calleeParams = callee->funcType()->normTypesCount();
    if (calleeParams == 0 || inputs.size() != argumentAt + calleeParams) {
        refuse(TransposeRefusalCause::CallNoTranspose);
        os << " node=" << ref << " callee=" << callee->name() << " params=" << calleeParams
           << " kind=" << static_cast<int>(node->kind) << " inputs=" << inputs.size()
           << " argumentAt=" << argumentAt << '\n';
        return false;
    }
    std::vector<size_t> answersOf;
    // A **lifted call** is linear in its tangents, and which arguments those are
    // follows from the callee's type application (`Jvp<F>` or `JvpTangent<F, T>`):
    // the value segment is the one form the application's expansion names, and the
    // tangents are the rest. The arm path reads the same answer through the same
    // helper; the straight-line body reads it here for the same reason -- a closed
    // half's body is nothing but such calls, and a tangent has no value to forward.
    std::vector<bool> participates;
    const FunctionType *const calleeType = callee->funcType();
    bool hasTangents                     = false;
    {
        const ParticipatingPlaces places = participatingPlacesOf(
            walkCtx,
            function,
            inputs,
            argumentAt,
            calleeType,
            calleeParams,
            portParameter,
            paramCount);
        if (places.layoutMissing) {
            refuse(TransposeRefusalCause::CallNoTranspose);
            os << " node=" << ref << " callee=" << callee->name() << " params=" << calleeParams
               << " kind=call-layout\n";
            return false;
        }
        participates = places.places;
        hasTangents  = places.hasTangents;
    }
    // A callee that answers the pair (value, tangent). **The same rule the arm path
    // applies** -- cut the callee by its content, transpose the second half, turn this
    // call into a call of that transposition -- through the same function, so a
    // straight-line body and an arm cannot answer the same shape differently. A
    // hand-written graph of the same content is answered here exactly as a lifted one
    // is.
    if (!hasTangents && answersAPair(callee)) {
        // The cotangent this call's **tangent component** carries. The pair is read a
        // component at a time, so the cotangent is the tuple's slot 1 -- the slot the
        // component read put it in (`memberCotangents`), which is what the component
        // read above stands for. A call whose answer is the pair *as a whole* has no
        // such slot: this step has no rule for a cotangent arriving on a pair, and
        // saying so is the refusal rather than reading one component's cotangent as
        // another's.
        gc_node_ref_t pairCotangent = rt::kInvalidNodeRef;
        if (const auto slots = memberCotangents.find(ref);
            slots != memberCotangents.end() && slots->second.size() > 1) {
            pairCotangent = slots->second[1];
        }
        if (pairCotangent == rt::kInvalidNodeRef) {
            // Its own cause: nothing here read a value it could not reach. The walk
            // never reached a *cotangent*, because the pair was read as a whole, and a
            // sentence about a lost value would send a reader looking for one.
            refuse(TransposeRefusalCause::CotangentOnAPair);
            os << " node=" << ref << " callee=" << callee->name()
               << " pair=1 why=no-cotangent-on-the-tangent-component\n";
            return false;
        }
        // A closure with captured values handed to the pair's callee (`pair f(closure)`): the pair
        // rule cuts the callee by its content and has no answer for a capture's cotangent, and
        // forwarding the closure as a value drops it. Refused by name instead.
        {
            bool handsAClosure = false;
            for (const gc_node_ref_t with : function->withInputsOf(ref)) {
                const camel::runtime::GCNode *const at = function->node(with);
                if (at != nullptr && at->kind == rt::GCNodeKind::Bind &&
                    !function->withInputsOf(with).empty()) {
                    handsAClosure = true;
                    break;
                }
            }
            for (size_t q = 0; q < calleeParams && !handsAClosure && argumentAt + q < inputs.size();
                 ++q) {
                const camel::runtime::GCNode *const at = function->node(inputs[argumentAt + q]);
                if (at != nullptr && at->kind == rt::GCNodeKind::Bind &&
                    !function->withInputsOf(inputs[argumentAt + q]).empty()) {
                    handsAClosure = true;
                }
            }
            if (handsAClosure) {
                refuse(TransposeRefusalCause::CallNoTranspose);
                os << " node=" << ref << " callee=" << callee->name()
                   << " pair=1 why=the-pair-callee-takes-a-closure\n";
                return false;
            }
        }
        PairCall pairCall;
        pairCall.callee    = callee;
        pairCall.ref       = ref;
        pairCall.cotangent = pairCotangent;
        for (size_t i = 0; i < calleeParams; ++i) {
            pairCall.arguments.push_back(inputs[argumentAt + i]);
        }
        for (const gc_node_ref_t with : function->withInputsOf(ref)) {
            pairCall.withArguments.push_back(with);
        }
        const std::function<void(gc_node_ref_t, gc_node_ref_t)> handOver =
            [&](gc_node_ref_t target, gc_node_ref_t value) { addCotangent(target, value); };
        std::string whyPair;
        if (!transposePairCall(state, draft, pairCall, forward, handOver, os, whyPair)) {
            refuse(TransposeRefusalCause::CallNoTranspose);
            os << " node=" << ref << " callee=" << callee->name() << " pair=1 why=" << whyPair
               << '\n';
            return false;
        }
        return true;
    }
    // The cotangent this call's answer carries, before it is named below. A call whose
    // answer the body read **one member at a time** (`p.0`, `p.1`) has its cotangent in
    // the component reads' slots: the component reads filed their cotangents in
    // `memberCotangents` and marked the call answered, and the member this step builds
    // is handed the whole of what the call answered. So the parts are joined back into
    // that whole here -- the same join a parameter read by member gets
    // (`joinMemberRead`), with any whole cotangent the answer also carries added to it --
    // rather than left as the hole an unassembled aggregate would put in the member's
    // argument list.
    const auto answerSlots = memberCotangents.find(ref);
    if (answerSlots != memberCotangents.end()) {
        if (!joinMemberRead(ref, answerSlots->second)) {
            return false;
        }
    } else if (cotangent[ref] == rt::kInvalidNodeRef) {
        // Nothing read the answer: no cotangent reaches the member, and a call with
        // a missing argument is not a shape the encoder has. Named, not built.
        refuse(TransposeRefusalCause::Component);
        os << " node=" << ref << " callee=" << callee->name()
           << " why=no-cotangent-for-the-answer\n";
        return false;
    }
    // A **closure handed to a by-name callee**: the call hands the callee a function value a body
    // made -- a `Bind` of a code over its captures -- as a `with` or an ordinary argument
    // (`map(f')`). The call is the expanded call `closure_expand.h` states: the member of the
    // callee with the slot replaced by the closure and the captures leading its parameters, and
    // this call hands it the captures the `Bind` carries. The other shape, one step below, is a
    // direct call to a code that captures values: the call names its captures as trailing context
    // arguments after the declared `with` ones.
    {
        const auto callWiths       = function->withInputsOf(ref);
        const size_t firstWith     = isCall && argumentAt == 0 ? 1 : 0;
        const size_t declaredWiths = calleeType->withTypesCount();
        const bool calleeCaptures  = !callee->closureNodes().empty();
        bool bindAtWith       = false;
        size_t bindSlot       = 0;
        gc_node_ref_t bindRef = rt::kInvalidNodeRef;
        for (size_t i = 0; i < declaredWiths && firstWith + i < callWiths.size(); ++i) {
            const camel::runtime::GCNode *const at = function->node(callWiths[firstWith + i]);
            if (at != nullptr && at->kind == rt::GCNodeKind::Bind) {
                bindAtWith = true;
                bindSlot   = i;
                bindRef    = callWiths[firstWith + i];
                break;
            }
        }
        if (bindRef == rt::kInvalidNodeRef) {
            for (size_t q = 0; q < calleeParams && argumentAt + q < inputs.size(); ++q) {
                const camel::runtime::GCNode *const at = function->node(inputs[argumentAt + q]);
                if (at != nullptr && at->kind == rt::GCNodeKind::Bind) {
                    bindSlot = q;
                    bindRef  = inputs[argumentAt + q];
                    break;
                }
            }
        }
        const auto refuseWhy = [&](const char *what) {
            refuse(TransposeRefusalCause::CallNoTranspose);
            os << " node=" << ref << " callee=" << callee->name() << " why=" << what << '\n';
            return false;
        };
        if (bindRef != rt::kInvalidNodeRef) {
            if (calleeCaptures) {
                return refuseWhy("the-callee-is-a-closure-code");
            }
            if (!bindAtWith && bindSlot < participates.size() && participates[bindSlot]) {
                return refuseWhy("the-bound-value-is-a-tangent-place");
            }
            const auto boundInputs = function->withInputsOf(bindRef);
            const std::vector<gc_node_ref_t> bound(boundInputs.begin(), boundInputs.end());
            const rt::GCGraph *const code = state.program != nullptr
                                                ? state.program->calleeOf(
                                                      state.program->enclosingTable(*function),
                                                      *function,
                                                      bindRef)
                                                : nullptr;
            std::string why;
            const ClosureExpansion *const expansion = code != nullptr ? expandedCalleeOverBind(
                                                                            state,
                                                                            callee,
                                                                            bindAtWith,
                                                                            bindSlot,
                                                                            code,
                                                                            bound.size(),
                                                                            why)
                                                                      : nullptr;
            if (expansion == nullptr) {
                refuse(TransposeRefusalCause::CallNoTranspose);
                os << " node=" << ref << " callee=" << callee->name()
                   << (bindAtWith ? " with=" : " arg=") << bindSlot
                   << " why=" << (code != nullptr ? why : std::string("the-closure-has-no-code"))
                   << '\n';
                return false;
            }
            if (firstWith + declaredWiths > callWiths.size()) {
                refuse(TransposeRefusalCause::CallNoTranspose);
                os << " node=" << ref << " callee=" << callee->name()
                   << " withs=" << (callWiths.empty() ? 0 : callWiths.size() - 1) << "/"
                   << declaredWiths << " why=the-call-does-not-name-its-with-arguments\n";
                return false;
            }
            ClosureCallSite call;
            call.code    = expansion->graph;
            call.program = expansion->program;
            // The callee's member leads with the captures -- they are parameters of its expanded
            // signature (`skeleton.cn.md` 6.1), so the call hands the `Bind`'s captures first.
            call.captures    = expansion->captures.size();
            call.calleeValue = isCall && argumentAt == 0;
            call.sources.insert(call.sources.end(), bound.begin(), bound.end());
            for (size_t p = 0; p < calleeParams; ++p) {
                if (!bindAtWith && p == bindSlot) {
                    continue;
                }
                call.sources.push_back(inputs[argumentAt + p]);
            }
            for (size_t i = 0; i < declaredWiths; ++i) {
                if (bindAtWith && i == bindSlot) {
                    continue;
                }
                call.withSources.push_back(callWiths[firstWith + i]);
            }
            std::vector<bool> places;
            if (!participates.empty()) {
                for (size_t p = 0; p < calleeParams; ++p) {
                    if (!bindAtWith && p == bindSlot) {
                        continue;
                    }
                    places.push_back(participates[p]);
                }
            }
            call.participates = expandedPlacesOf(expansion->captures, places);
            return nodeClosureCall(call, ref, callee->name());
        }
        if (nodeCase == NodeCase::Func && calleeCaptures) {
            // A code called directly with its captures as trailing context arguments: the same
            // reading of a closure call, with the call site naming the captures itself.
            const size_t captures = callee->closureNodes().size();
            if (firstWith + declaredWiths + captures > callWiths.size()) {
                refuse(TransposeRefusalCause::CallNoTranspose);
                os << " node=" << ref << " callee=" << callee->name()
                   << " withs=" << (callWiths.empty() ? 0 : callWiths.size() - 1)
                   << " declared=" << declaredWiths << " captures=" << captures
                   << " why=the-call-does-not-name-its-captures\n";
                return false;
            }
            std::string why;
            const ClosureExpansion *const expansion =
                expandedClosureCode(state, callee, captures, why);
            if (expansion == nullptr) {
                refuse(TransposeRefusalCause::CallNoTranspose);
                os << " node=" << ref << " callee=" << callee->name() << " why=" << why << '\n';
                return false;
            }
            ClosureCallSite call;
            call.code        = expansion->graph;
            call.program     = expansion->program;
            call.captures    = expansion->captures.size();
            call.calleeValue = isCall && argumentAt == 0;
            for (size_t j = 0; j < captures; ++j) {
                call.sources.push_back(callWiths[firstWith + declaredWiths + j]);
            }
            for (size_t p = 0; p < calleeParams; ++p) {
                call.sources.push_back(inputs[argumentAt + p]);
            }
            for (size_t i = 0; i < declaredWiths; ++i) {
                call.withSources.push_back(callWiths[firstWith + i]);
            }
            call.participates = expandedPlacesOf(expansion->captures, participates);
            return nodeClosureCall(call, ref, callee->name());
        }
    }
    // The member, built as the shape the participating set names -- the same build the
    // arm path asks for, one graph per callee. It is built **before** the signature is
    // asked for, because the build is what discovers the values the member needs
    // (the shared requirements table, from the probe the build runs first) and those
    // values are capture ports of the signature: a type written before the discovery
    // would name a member that is one argument short.
    {
        const auto known = state.callees.find({callee, participates});
        if (known == state.callees.end()) {
            transposed = group.reserve(
                "transpose_of_" + std::string(callee->name()),
                "transpose_of_" + std::string(callee->name()),
                callee->nameComesFromSource());
            state.callees.emplace(TransposeState::MemberKey{callee, participates}, transposed);
            if (!buildTransposeMember(state, callee, transposed, os, participates, nullptr, true)) {
                // A callee that stopped because its family holds no rule for one of its operators
                // is refused at that operator, not at this call: the caller's reader has to be
                // told which operator has no transpose, and this call's only fault is that it
                // calls a body that contains it. The callee's record is the one whose sentence
                // names the step (`g`, node, `tensor:abs`); the call site keeps its node and
                // callee in the log line beside it. The operator may sit in a body the callee
                // reaches rather than in the callee's own, so the cause is read from the whole
                // refusal and not from its graph: the record that reaches the caller names the
                // operator, whichever body has it.
                if (state.refusal.cause == TransposeRefusalCause::Rule) {
                    const TransposeRefusal nested = state.refusal;
                    refuse(nested.cause);
                    state.refusal = nested;
                    os << " node=" << ref << " callee=" << callee->name() << " uri=" << nested.uri
                       << " why=the-callee-has-no-rule\n";
                    return false;
                }
                refuse(TransposeRefusalCause::CallNoTranspose);
                os << " node=" << ref << " callee=" << callee->name() << '\n';
                return false;
            }
        } else {
            transposed = known->second;
        }
    }
    FunctionType *transposedType = transposeSignature(
        callee->funcType(),
        participates,
        &answersOf,
        &needsOf(state, state.program, callee, participates),
        callee->lineage() != rt::kInvalidGraphId);
    if (transposedType == nullptr || transposedType->normTypesCount() == 0) {
        refuse(TransposeRefusalCause::CallNoTranspose);
        os << " node=" << ref << " callee=" << callee->name() << " signature\n";
        return false;
    }
    // The member's value parameters are the callee's parameters it answers nothing for,
    // in the order they stand, so the call hands one forwarded value per such
    // parameter. `xs[i]` is why this is read from the same predicate the member's
    // signature was built from: one value per *leading* parameter would hand it the
    // array where the index belongs, and `(xs, i)` is the shape where an answered
    // parameter stands before a value.
    const size_t memberValues = transposedType->normTypesCount() - 1;
    // Which of the two shapes a value this call cannot hand over is. The call site has
    // one diagnostic for both, but they must not share a word, or a refusal that meant
    // the second would read like the first and look fixed:
    //
    // - the value is the **parameter's own**, and this call does not carry it (the
    // shape
    //   the membership test above answers, and the one the array cases left behind);
    // - the value is one this **half's body computes** -- a loop's result, a branch's
    // --
    //   and it is not missing from the call at all: it stands in this graph, and
    //   handing it over means copying a node whose value comes out of a region, which
    //   `forward` cannot do (it copies Data, Port, Accs, Fill and Oper, and stops at
    //   `Loop`). `vjp_loop.rounds_are_undone_in_reverse` is that shape: the call is
    //   `index_into(dxs, 0)` and `dxs` is the backward half's own loop.
    //
    // The node's kind is the whole of the difference, so it is read and not guessed: a
    // value that comes out of a region is one the walk would have to transpose the
    // region for, and a value that does not is one the call or its closure owes.
    const auto unforwardedCause = [&](gc_node_ref_t ref, size_t param) {
        // Ask again with the flag cleared, so the answer is this attempt's: a failure
        // is not memoised, so the walk repeats the same path and stops at the same
        // node. The two causes it tells apart are on `noteUnforwardedCause` in
        // `transpose/walk.h`.
        noteUnforwardedCause(walkCtx, stoppedAtARegion, forward, ref, param);
    };
    // A member built for a call site -- whether the call site asked with a participating set or
    // with none (a type-based member of a call inside a body) -- is called by that call site, which
    // holds the source call's argument for every parameter; a value the member's callee needs for a
    // place the member answers can therefore still be a capture port, and the call site fills it
    // from the argument it has. Only the operator's own transposition has no such caller: it
    // promises no value ports for answered places by its type, so the value is refused where it
    // stands (`mt`'s shape in `transpose_many_parameters.cml`: the pullback of the whole rule with
    // respect to the tangents themselves).
    const bool explicitPlaces = walkCtx.builtForACallSite ||
                                (walkCtx.participates != nullptr && !walkCtx.participates->empty());
    std::vector<gc_node_ref_t> arguments;
    // Which of the callee's parameters this call hands a value for: exactly the parameters
    // the member's signature took no answer for. That set is `answersOf` -- the list
    // `transposeSignature` filled while it wrote the ports above -- and not a second reading
    // of the callee's type: the two readings agree on a lifted signature, but the
    // type-based one answers a discrete aggregate its typed zero (`Range` in
    // `prelude::map`'s signature) as an answer with no port, while `transposedPlacesOf`
    // calls every discrete place a value. Reading the places there demanded a value
    // argument for a port the member does not take, and the call was refused with
    // `call-value-missing` for a value a typed zero slot never reads.
    for (size_t i = 0; i < calleeParams; ++i) {
        const bool answered = std::find(answersOf.begin(), answersOf.end(), i) != answersOf.end();
        if (answered) {
            continue;
        }
        if (argumentAt + i >= inputs.size()) {
            refuse(TransposeRefusalCause::CallValueMissing, i);
            os << " param=" << i << " node=" << ref << " arg=" << i << " callee=" << callee->name()
               << " callee-params=" << calleeParams << " call-inputs=" << inputs.size()
               << " argument-at=" << argumentAt << '\n';
            return false;
        }
        const gc_node_ref_t argument = forward(inputs[argumentAt + i]);
        if (argument == rt::kInvalidNodeRef) {
            if (explicitPlaces) {
                (void)askForParametersBehind(inputs[argumentAt + i]);
            }
            unforwardedCause(inputs[argumentAt + i], i);
            os << " param=" << i << " node=" << ref << " arg=" << inputs[argumentAt + i]
               << " callee=" << callee->name() << " callee-params=" << calleeParams
               << " call-inputs=" << inputs.size() << " argument-at=" << argumentAt << '\n';
            return false;
        }
        arguments.push_back(argument);
    }
    // The values the member needs and its own parameters cannot give it: the call site
    // forwards them from the arguments it stands on, one per index of the set, in the
    // set's order -- which is the order the member's capture ports stand in. A value
    // that cannot be forwarded refuses the whole call: a capture port left unfilled is
    // a member called with a hole in its list, which is worse than a refusal.
    for (const size_t idx : needsOf(state, state.program, callee, participates)) {
        if (argumentAt + idx >= inputs.size()) {
            refuse(TransposeRefusalCause::CallValueMissing, idx);
            os << " param=" << idx << " node=" << ref << " arg=" << idx
               << " callee=" << callee->name() << '\n';
            return false;
        }
        const gc_node_ref_t captured = forward(inputs[argumentAt + idx]);
        if (captured == rt::kInvalidNodeRef) {
            if (explicitPlaces) {
                (void)askForParametersBehind(inputs[argumentAt + idx]);
            }
            unforwardedCause(inputs[argumentAt + idx], idx);
            os << " param=" << idx << " node=" << ref << " arg=" << inputs[argumentAt + idx]
               << '\n';
            return false;
        }
        arguments.push_back(captured);
    }
    if (arguments.size() != memberValues) {
        refuse(TransposeRefusalCause::CallNoTranspose);
        os << " node=" << ref << " values=" << arguments.size() << " member=" << memberValues
           << '\n';
        return false;
    }
    // The callee's transpose stands where the call stood: it takes the arguments as the
    // call has them and then the cotangent, and answers one cotangent for each argument
    // -- a number for one parameter, one tuple for several.
    // The answer is the signature's, not a second computation of it: `transposedType` is
    // what the transposed member answers, and building it again from the parameter
    // count is how a call site ends up saying `(float, float)` about a member that
    // answers `(float[])`.
    Type *const answerType = transposedType->exitType();
    std::vector<gc_node_ref_t> callArgs;
    callArgs.reserve(arguments.size() + 2);
    // Where the callee stood at the call site, it stands in the transposed call: as the
    // first normal input when the original wrote it in place, as a `with` input when
    // the original took it as a value (`let h = double; h(x)`). A call whose callee
    // value is put back in the wrong place is a CALL node without a callee.
    gc_node_ref_t calleeValue = rt::kInvalidNodeRef;
    if (isCall) {
        if (argumentAt == 1) {
            // Written in place: a FUNC node, whose type is the call's value -- which is
            // the member's own type `transposedType`, the same one the static function
            // value below is written at. A `float` written here is a call whose callee
            // value is typed `float` while the call's answer is not.
            //
            // GUARD for "written in place", so that this branch is not taken for dead
            // code: `argumentAt == 1` is exactly "`calleeIdOf` answered for the call's
            // **first ordinary input**" (the two lines that set it above), i.e. the
            // callee stands at the call site as an ordinary operand rather than as a
            // named graph (`calleeIdOf(ref)`, a FUNC node -- a call written by name) or
            // as a `with` input (a value kept in a `let`). A program reaches it by
            // writing a function value where the call's first argument goes; none of
            // the five `floatgate_f32_*` cases does, which is why it is unchanged in
            // reading and not because no such program can be written.
            calleeValue = draft.addFuncNode(transposed, transposedType);
            callArgs.push_back(calleeValue);
        } else {
            // Taken as a value: it has to be a function value, a static function of the
            // transposed graph with an empty closure (nothing captured). A call whose
            // callee *captures* cannot be transposed here -- the transposed callee
            // would have to take the captured values as parameters of its own -- and
            // refusing that is the next question this shape asks, not one this step
            // answers.
            auto *closureType = camel::core::type::TupleType::create(std::vector<Type *>{});
            // The transposed member's graph exists only once the group encodes: the value takes
            // a static slot here and the group fills in the graph it holds then.
            calleeValue = group.materializeFunctionValue(
                walkCtx.member,
                transposed,
                transposedType,
                closureType);
        }
    }
    callArgs.insert(callArgs.end(), arguments.begin(), arguments.end());
    callArgs.push_back(cotangent[ref]);
    // The callee's own `with` values travel with the transposed call exactly as they travelled
    // to the source one: the transposed member declares the same `with` parameters as the source
    // member (`transposeSignature` carries them over), so a call to it hands one value per
    // `with` parameter, in the same order. The value it is handed is the **forward** value of the
    // source call's `with` argument: the transposed body reads that port where the source body
    // read its `with` parameter (`withPortOf`), and a law that needs the value beside the
    // cotangent recomputes it from that same value (never from a transposed one).
    //
    // The `with` list of the source call is read in the one shape the runtime reads: a direct
    // call lists its callee's `with` arguments from slot 0; an indirect call reserves slot 0 for
    // the callee value itself (`call_handoff.h#IndirectCallWithArguments`), and a callee written
    // in place as the first operand has no slot for it at all. A `with` value the forward walk
    // cannot supply refuses the call the same way a value parameter it cannot supply does: the
    // transposed member is built with the parameter, and a call that dropped it would hand the
    // member a shorter list.
    std::vector<gc_node_ref_t> withArguments;
    {
        const auto callWiths   = function->withInputsOf(ref);
        const size_t firstWith = isCall && argumentAt == 0 ? 1 : 0;
        if (calleeValue != rt::kInvalidNodeRef && argumentAt == 0) {
            withArguments.push_back(calleeValue);
        }
        for (size_t i = firstWith; i < callWiths.size(); ++i) {
            const gc_node_ref_t forwarded = forward(callWiths[i]);
            if (forwarded == rt::kInvalidNodeRef) {
                unforwardedCause(callWiths[i], calleeParams);
                refuse(TransposeRefusalCause::CallValueMissing);
                os << " node=" << ref << " callee=" << callee->name() << " with=" << i
                   << " with-value=" << callWiths[i] << '\n';
                return false;
            }
            withArguments.push_back(forwarded);
        }
    }
    const gc_node_ref_t made = isCall ? draft.addCallNode(answerType, rt::GCCallBody{})
                                      : draft.addFuncNode(transposed, answerType);
    draft.setNormInputs(made, std::span<const gc_node_ref_t>(callArgs));
    if (!withArguments.empty()) {
        draft.setWithInputs(made, std::span<const gc_node_ref_t>(withArguments));
    }
    // The cotangent goes back where the member answers it: one slot per *answering*
    // parameter, in the member's order -- not one per parameter of the callee. The
    // `int` of `xs[i]` is a parameter the member reads and answers nothing for, so no
    // slot of the answer is its, and a cotangent handed to it would be a value invented
    // for a position that has none.
    const auto *answerTuple = answerType == nullptr
                                  ? nullptr
                                  : dynamic_cast<const camel::core::type::TupleType *>(answerType);
    for (size_t k = 0; k < answersOf.size(); ++k) {
        if (answersOf[k] >= calleeParams) {
            continue;
        }
        if (answerTuple == nullptr) {
            // One parameter, one answer: the cotangent is the call's value.
            addCotangent(inputs[argumentAt + answersOf[k]], made);
            continue;
        }
        const gc_node_ref_t part =
            draft.addMemberReadNode(answerTuple->typeAt(k), static_cast<uint32_t>(k));
        draft.setNormInputs(part, std::span<const gc_node_ref_t>(&made, 1));
        addCotangent(inputs[argumentAt + answersOf[k]], part);
    }
    return true;
}

} // namespace camel::transforms
