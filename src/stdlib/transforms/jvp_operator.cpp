// Copyright (c) the OpenCML Organization
// SPDX-License-Identifier: MIT

/*
 * `jvp(f)` as an operator of the `transforms` module (see jvp_operator.h).
 *
 * This is the wiring `camel::autodiff`'s `grad` has, copied rather than shared: a type resolver,
 * a kernel and the two registrations. What is *not* copied is the work: the kernel calls
 * `buildJvpGraph` (jvp.cpp), which is the one place that knows what `reinterp<jvp>(f)` is, and
 * answers with the function value naming the graph it built -- the transform produces a new
 * function and leaves `f` untouched.
 */

#include "jvp_operator.h"
#include "camel/graph/graph_view.h"

#include "closure_table.h"
#include "first_with_as_param_operator.h"
#include "jvp.h"
#include "lift.h"
#include "readings.h"
#include "refusal_text.h"
#include "reinterp_operator.h"
#include "split_operator.h"
#include "transpose_operator.h"

#include "camel/core/context/context.h"
#include "camel/core/derivative.h"
#include "camel/core/error/runtime.h"
#include "camel/core/mm.h"
#include "camel/core/operator_table.h"
#include "camel/core/operator_traits.h"
#include "camel/core/rtdata/func.h"
#include "camel/core/rtdata/tuple.h"
#include "camel/core/tangent_space.h"
#include "camel/core/type/resolver.h"
#include "camel/core/type/typecall.h"
#include "camel/runtime/draft_session.h"
#include "camel/runtime/program.h"
#include "camel/runtime/reachable.h"
#include "camel/runtime/writings.h"
#include "camel/utils/type.h"

#include <format>
#include <iostream>
#include <optional>
#include <string>

namespace camel::transforms {

namespace {

namespace mm = camel::core::mm;
using camel::core::context::Context;
using camel::core::error::RuntimeDiag;
using camel::core::error::throwRuntimeFault;
using camel::core::rtdata::toSlot;
using camel::core::type::FunctionType;
using camel::core::type::FunctionTypeFactory;
using camel::core::type::FuncTypeResolver;
using camel::core::type::Type;
using camel::core::type::type_vec_t;
using camel::core::type::TypeCode;
using camel::core::type::TypeValue;

/// The type of `jvp(f)` for a function of this type: `(f: F) => jvpSignature(F)`, or nullptr when
/// the function has no forward transform. The parameter is named, so the type prints the way the
/// declaration writes it (`(f: (float) => float) => (float, float) => (float, float)`); the
/// declaration's names and the rule's names are compared position by position, so they have to be
/// one spelling.
FunctionType *jvpOperatorSignature(FunctionType *function) {
    if (function == nullptr) {
        return nullptr;
    }
    // What `buildJvpGraph` can build, and nothing else: it copies one body and gives every
    // parameter of that body a pair of ports, so it takes any number of ordinary parameters (at
    // least one). A `with` parameter is not a reason to refuse: the lift writes that parameter a
    // port of its own and lists it among the lifted graph's `with` ports, so the captured value
    // enters by a port and the body reads it as it did (design principles 9.9: what `grad`
    // differentiates is the first `with` parameter -- the weights -- and `vjp` is
    // `transpose(split(jvp(f)))`, so a `jvp` that refuses every function carrying a weight makes a
    // gradient of the weights impossible to build rather than merely unwritten). Its tangent is the
    // zero of its type, which is what a captured value's tangent is in forward mode, so the lift
    // adds no tangent port for it. A function outside that shape is refused where it is written,
    // not left to fail when the call runs.
    if (function->normTypesCount() == 0) {
        return nullptr;
    }
    FunctionType *lifted = jvpSignature(function);
    if (lifted == nullptr) {
        return nullptr;
    }
    FunctionTypeFactory factory;
    factory.addNormArg("f", function, false);
    factory.setExitType(lifted);
    return factory.build();
}

/// jvp: (f: (float) => float) => (float, float) => (float, float). One pair `(value, tangent)` in
/// per parameter of `f` and the pair `(value, tangent)` out (jvp.h); the seed is the tangent the
/// caller passes, so `jvp(f)(2.0, 1.0)` is the derivative in the direction 1, and for a function of
/// two parameters `jvp(f)(x, dx, y, dy)` is the derivative in the direction `(dx, dy)`.
class JvpResolver final : public FuncTypeResolver {
  public:
    std::optional<FunctionType *>
    resolve(const type_vec_t &with, const type_vec_t &norm) const override {
        if (!with.empty() || norm.size() != 1 || norm[0] == nullptr ||
            norm[0]->code() != TypeCode::Function) {
            return std::nullopt;
        }
        FunctionType *lifted = jvpOperatorSignature(tt::as_ptr<FunctionType>(norm[0]));
        if (lifted == nullptr) {
            return std::nullopt;
        }
        return lifted;
    }

    std::optional<std::string> explainRejection(
        const type_vec_t &with, const type_vec_t &norm,
        type::static_args_t normStatics) const override {
        (void)normStatics;
        if (!with.empty() || norm.size() != 1 || norm[0] == nullptr ||
            norm[0]->code() != TypeCode::Function) {
            return std::nullopt;
        }
        const auto *function = tt::as_ptr<FunctionType>(norm[0]);
        if (function->normTypesCount() == 0) {
            return std::string(
                "`jvp` takes a function of at least one ordinary parameter: a lifted function's "
                "parameters are the value and its tangent, and there has to be one to lift");
        }
        // The only question asked of a parameter is the one design principles 9.9 asks of every
        // value -- does its type have a tangent space -- and the answer is the type's own
        // (`tangentSpaceOf`, `Tangent<T>`), never this transform's state. The two branches that
        // stood here said more than the law does: one refused every parameter that was not a
        // `float` ("which this transform does not lift yet") and one refused every result that was
        // not a `float`. Neither could be reached -- `jvpSignature` already builds the pair out of
        // the tangent space, so the call resolved and this text was never asked for -- but a
        // rejection written outside the declaration is a second law, and this one said a supported
        // thing was unsupported. Measured on `jvp(f)(...)`: `f32` gives `(9.0, 6.0)`, a struct
        // `{a, b}` gives `(6.0, 3.0)`, `float[]` gives `(6.0, 2.0)`.
        for (size_t i = 0; i < function->normTypesCount(); ++i) {
            const camel::core::type::Type *parameter    = function->normTypeAt(i);
            const camel::core::TangentSpaceAnswer space = camel::core::tangentSpaceOf(parameter);
            if (!space.hasSpace()) {
                return std::format(
                    "`jvp` takes a function whose every parameter has a tangent space, and "
                    "parameter {} is a `{}`, which has none",
                    i,
                    parameter->toString());
            }
        }
        // The result is a value the caller receives, so its tangent is the one a user's
        // gradient question gets (`gradientTypeOf`, design principles 9.9): a number or a
        // boolean is its own tangent, with the value zero, and only a type nothing can
        // differentiate (`string`, a function) has none. The machinery keeps its own
        // narrower answer; that one is the transform's business, not the caller's.
        if (function->exitType() != nullptr &&
            camel::core::gradientTypeOf(
                const_cast<camel::core::type::Type *>(function->exitType())) == nullptr) {
            return std::format(
                "`jvp` takes a function whose result has a tangent space, and this one's result "
                "is a `{}`, which has none: the lifted signature answers the pair "
                "(value, tangent)",
                function->exitType()->toString());
        }
        return std::nullopt;
    }

    /// The law, not one instance of it. What `jvp(f)` is for a given `f` is `jvpSignature`'s answer
    /// (`modules/transforms/jvp.cpp`), and the declaration the module publishes says the same thing
    /// in prose (`stdlib/signatures/transforms.cml`, `Jvp<F>`). A single instance such as `(f:
    /// (float) => float) => (float, float) => (float, float)` would stop being true as soon as any
    /// parameter that is not a `float` was accepted, and a diagnostic that states a false type is
    /// worse than one that states the rule (the type follows the declaration, and the declaration
    /// is the only source).
    std::string signature() const override {
        return "(f: (...) => any) => (the parameters and their tangents) => (value, tangent)";
    }

    /// `f` is the only parameter, in every form: `jvp(f: g)` has to bind to it.
    bool
    parameterNames(std::vector<std::string> &with, std::vector<std::string> &norm) const override {
        with.clear();
        norm = {"f"};
        return true;
    }
};

/// The code of the function a lifted value was lifted from: the graph its lineage names.
///
/// A source a table of the value names is reached by the closure walk (`reachableGraphTables`):
/// the lift of a module function, or of a graph the library built before the lift. A lift the run
/// time made of a graph the run time made -- `jvp` of a lifted answer, `split_transpose` of one --
/// has a source no table names: the group that made the lift was opened over the primal value's
/// program and holds the primal's closure, so the program the lifted value was made in holds the
/// source under the lineage's id. The walk is asked first; the program that holds the value is
/// asked second, and only for the graph it keeps under that id.
struct LiftedSource {
    camel::runtime::GCGraph *code              = nullptr;
    const camel::runtime::EnvTable *namedTable = nullptr;
};

LiftedSource liftedSourceOf(const ::Function &lifted, camel::core::context::Context &ctx) {
    LiftedSource answer;
    if (lifted.graph() == nullptr || !camel::runtime::isValid(lifted.graph()->lineage())) {
        return answer;
    }
    const camel::runtime::GraphId from = lifted.graph()->lineage();
    const camel::runtime::Program *owner =
        ctx.programOfRuntimeGraphForFacts(*lifted.graph(), lifted.envTable());
    for (const auto &[graph, home] : camel::runtime::reachableGraphTables(lifted, owner)) {
        if (graph != nullptr && graph->id() == from) {
            answer.code       = graph;
            answer.namedTable = home;
            return answer;
        }
    }
    if (owner != nullptr) {
        camel::runtime::GCGraph *held = owner->graph(from);
        if (held != nullptr && held->id() == from) {
            answer.code = held;
        }
    }
    return answer;
}

/// The program the primal closure is opened on. A source the walk named is held by the value's
/// own closure, and the group is the value's (its tables and the captures the lift carries). A
/// source only the program holds is not among the graphs the walk binds: the group is that
/// program's, which holds the source, and the table the source reads its names in is the one that
/// program keeps for it.
struct PrimalClosure {
    std::optional<camel::runtime::GraphDraftGroup> overValue;
    std::optional<camel::runtime::GraphDraftGroup> overProgram;
    const camel::runtime::Program *program = nullptr;
    const camel::runtime::EnvTable *table  = nullptr;
};

void openPrimalClosure(
    PrimalClosure &answer, const ::Function &lifted, camel::core::context::Context &ctx,
    const LiftedSource &source, const camel::runtime::Program *owner) {
    if (source.namedTable == nullptr && owner != nullptr) {
        answer.overProgram.emplace(ctx.shared_from_this(), owner);
        answer.program = answer.overProgram->program();
        answer.table   = answer.program->tableForGraph(source.code);
        return;
    }
    answer.overValue.emplace(ctx.shared_from_this(), &lifted, owner);
    answer.program = answer.overValue->program();
    answer.table   = source.namedTable;
}

/// jvp(f) at run time: the new graph, as a function value. Nothing of `f`'s graph is changed --
/// `buildJvpGraph` reads it and reserves a member of its own group -- and the value keeps `f`'s
/// closure, because the nodes copied out of the body may read it.
slot_t jvpKernel(ArgsView &with, ArgsView &norm, Context &ctx) {
    // Which rules the lift asks is the call's own answer: the rule set value `reinterp` handed in
    // names the module in its type (`ruleFamilyOfCall`). `transforms:jvp` takes no `with`
    // parameter of its own, so a call of it that carries no rule set value asks the family the
    // registration below filed it under.
    const camel::core::RuleFamily family =
        ruleFamilyOfCall(with.size() == 1 ? with.type(0) : nullptr, &jvpKernel);
    auto *function = norm.get<::Function *>(0);
    if (function == nullptr || function->graph() == nullptr) {
        throwRuntimeFault(RuntimeDiag::RuntimeError, "transforms: jvp needs a function value");
    }
    camel::runtime::requireSingleWriting(*function, ctx, "jvp");

    FunctionType *const answered = tt::as_ptr<FunctionType>(norm.resultType());
    // The label of the answer names how many of the function's **leading** `with` parameters
    // move (`Jvp<F, m>`, `liftSignature`): a lifted closure called with that parameter's value and
    // direction as ordinary arguments carries the count here, and the run time lifts its code with
    // those parameters moving. `Jvp<F>` (no value argument) is the reading a source `jvp(f)` has,
    // the boundary form whose value places are the source's own; the lifted form carries bit 31 of
    // the constant (`kCapturesMoveLabel`) -- the captures move, or a value place is a function
    // whose lifted self differs from the source's function. It is not a `with` position, so the
    // count the runtime lift reads is the low 31 bits. A value that already is the lift its call
    // names is not recognised here by label or lineage: lifted code holds functions only as lifted
    // closures and passes them directly, so a `jvp(v)` the lift writes over a value the body
    // carries is the lift of that value, and nothing else reaches this kernel with a lifted form.
    uint32_t movingWith = 0;
    if (answered != nullptr && answered->isInstanceOfTypeFunction("Jvp") &&
        !answered->nominalValueArguments().empty() &&
        answered->nominalValueArguments().front().isInt()) {
        const int64_t labelled = answered->nominalValueArguments().front().number;
        const size_t moved     = static_cast<size_t>(labelled & 0x7FFFFFFF);
        if (moved > 0 && moved < 32) {
            movingWith = (1U << static_cast<uint32_t>(moved)) - 1U;
        }
    }
    // The operand may itself be a lift: the lift of a call whose callee is a value the lifted body
    // already holds as its own lift (`Lift<F>`, the closure the lifted computation made over its
    // lifted captures and their directions) writes `jvp` of that value, typed `Jvp<F, m>` with the
    // moved count in the label (`liftSignature` of the **source** `F`; `jvp.cpp#liftCall`). The
    // answer names the code the value was lifted from (`GCGraph::lineage`) lifted with those
    // leading `with` parameters moving, closed over the captures the value carries -- not the lift
    // of the lift, which answers `Jvp<Lift<F>, m>`, a function of twice the arity whose direction
    // is the direction of the captures the closure already holds and not of the `with` this call
    // hands a value to. The closure carries the lifted captures followed by their directions, so
    // those directions move in this lift too; `liftTransposeKernel` reads a lifted value's source
    // the same way. A value that is not a lift, or whose source's lift is not the signature this
    // call was resolved to answer (`jvp` of a lifted value in a source program), is lifted as the
    // value it is, below.
    if (answered != nullptr && movingWith != 0) {
        auto *const operand                         = function->graph();
        const LiftedSource source                   = liftedSourceOf(*function, ctx);
        camel::runtime::GCGraph *code               = source.code;
        const camel::runtime::EnvTable *sourceTable = source.namedTable;
        const size_t captures =
            code != nullptr ? code->view().ports(camel::graph::PortGroup::Capture).size() : 0;
        const camel::core::type::TupleType *carriedType = function->tupleType();
        ::Tuple *carried                                = function->tuple();
        const bool carries             = carried != nullptr && carried->size() > captures;
        FunctionType *const sourceLift = code != nullptr && code->funcType() != nullptr
                                             ? liftSignature(code->funcType(), movingWith)
                                             : nullptr;
        const camel::runtime::Program *owner =
            ctx.programOfRuntimeGraphForFacts(*operand, function->envTable());
        PrimalClosure opened;
        if (code != nullptr && (sourceTable != nullptr || owner != nullptr)) {
            openPrimalClosure(opened, *function, ctx, source, owner);
        }
        if (opened.table != nullptr && sourceLift != nullptr && sourceLift->equals(answered) &&
            (carried == nullptr ? captures == 0 : carried->size() >= captures)) {
            // `w`: the code the lift was made from, closed over the captures the value carries.
            const camel::core::type::TupleType *capturedType = carriedType;
            if (carriedType != nullptr && carriedType->size() > captures) {
                std::vector<camel::core::type::Type *> members;
                for (size_t i = 0; i < captures; ++i) {
                    members.push_back(carriedType->typeAt(i));
                }
                capturedType = camel::core::type::TupleType::create(members);
            }
            ::Function *original =
                ::Function::create(code, capturedType, mm::autoSpace(), opened.table);
            for (size_t i = 0; carried != nullptr && i < captures; ++i) {
                original->tuple()->set<slot_t>(i, carried->get<slot_t>(i), capturedType);
            }
            mm::RootHandle originalRoot(
                mm::autoSpace(),
                original,
                original->graph()->funcType(),
                "transforms.jvp.source");
            const JvpGraph liftedAgainst = buildJvpGraph(
                ctx.shared_from_this(),
                originalRoot.getAs<::Function>(),
                readings(),
                family,
                carries,
                movingWith);
            originalRoot.getAs<::Function>()->releaseCount();
            if (liftedAgainst.graph == nullptr) {
                raiseRefusal(TransformName::Jvp, liftedAgainst.stop);
            }
            auto *sourceAnswer = ::Function::create(
                liftedAgainst.graph,
                function->tupleType(),
                mm::autoSpace(),
                closureTableFor(
                    liftedAgainst.program,
                    function,
                    "the lifted jvp value has no module table in the program it was made in"));
            for (size_t i = 0; carried != nullptr && i < carried->size(); ++i) {
                sourceAnswer->tuple()->set<slot_t>(
                    i,
                    carried->get<slot_t>(i),
                    function->tupleType());
            }
            return toSlot<::Function *>(sourceAnswer);
        }
    }

    // The reading is part of the interface (jvp.h): a graph the caller cannot name yet is a graph
    // nobody can check. It goes to the diagnostic side (`readings.h`), not to the program's output:
    // the walk that explains a refusal must not land among the numbers the program prints.
    // Every derivative reads only streams fusion has removed (streams note 2.10/R7). Running the
    // library pass is the caller's step: the entry does not run it, and `buildJvpGraph` refuses an
    // unfused stream construct with the limit of what the pass removes and the route a derivative
    // can read (a terminal reader's finished state).
    // The boundary `Jvp<F>` a source program writes: no moved prefix and no captures bit. A
    // function with a function value place answers a layer over its lifted graph
    // (`buildJvpBoundaryGraph`); the lifted form -- a lifted closure's own `jvp(v)`, a `split`
    // half's call of a lifted member -- answers the lifted graph directly.
    const bool boundary = answered != nullptr && answered->isInstanceOfTypeFunction("Jvp") &&
                          movingWith == 0 &&
                          (answered->nominalValueArguments().empty() ||
                           (answered->nominalValueArguments().front().isInt() &&
                            answered->nominalValueArguments().front().number == 0));
    // A lifted self is a closure over the lifted computation's own captures: its type label says
    // the captures move (`kCapturesMoveLabel`), so the lift is made with them moving. A closure
    // with captures of its own is lifted over the closure the caller holds (the lift reads the
    // source closure tuple); without captures the two layouts are one empty tuple, and the label
    // decides which lift the law states.
    const bool capturesMove =
        answered != nullptr && answered->isInstanceOfTypeFunction("Jvp") &&
        !answered->nominalValueArguments().empty() &&
        answered->nominalValueArguments().front().isInt() &&
        (answered->nominalValueArguments().front().number & kCapturesMoveLabel) != 0 &&
        function->graph()->view().ports(camel::graph::PortGroup::Capture).empty();
    const JvpGraph built =
        boundary ? buildJvpBoundaryGraph(ctx.shared_from_this(), function, readings(), family)
                 : buildJvpGraph(
                       ctx.shared_from_this(),
                       function,
                       readings(),
                       family,
                       capturesMove,
                       movingWith);
    if (built.graph == nullptr) {
        raiseRefusal(TransformName::Jvp, built.stop);
    }
    // The spellings of the operator, side by side. `signature()` is the text a declaration writes
    // (stdlib/signatures/transforms.cml repeats it) and the type `resolve()` gives the call; the
    // two differ only inside the argument's own spelling -- the function value's parameter name and
    // its `pure` clause, which a declaration cannot write and `--verify-ops` does not compare. What
    // has to be one string, and is what the call site relies on, is the lifted half: the type the
    // operator says it returns and the type of the graph it hands back.
    printJvpCallReading(readings(), function->graph()->funcType(), built.graph->funcType());
    // The lifted value keeps the module names of the value it lifts, in the environment-table set
    // of the program its graph was built in.
    auto *result = ::Function::create(
        built.graph,
        function->tupleType(),
        mm::autoSpace(),
        closureTableFor(
            built.program,
            function,
            "the lifted jvp value has no module table in the program it was made in"));
    if (::Tuple *closure = function->tuple()) {
        for (size_t i = 0; i < closure->size(); ++i) {
            result->tuple()->set<slot_t>(i, closure->get<slot_t>(i), function->tupleType());
        }
    }
    return toSlot<::Function *>(result);
}

/// `lift_transpose(v)`, the lift of `transpose(w)` where `v` is the lift of `w` (nested-transforms
/// 2.4). The lift of a function value is its code lifted together with its captures, so `v` is the
/// lifted code closed over `(captures, their directions)`. What is asked is not the transpose of
/// that lift -- the transposed function would have to be handed the values of the captures, and a
/// transposed signature has no place for them -- but the lift of the transpose: the transposed
/// member of `w`'s code, closed over the same captures, lifted with the captures moving, and closed
/// over the same `(captures, directions)` `v` carries. The code of `w` is the graph `v` was lifted
/// from, and its captures are the first members of `v`'s closure; a `v` that carries no directions
/// is the lift of a function whose captures do not move, and its transpose is lifted the same way.
slot_t liftTransposeKernel(ArgsView &with, ArgsView &norm, Context &ctx) {
    (void)with;
    auto *lifted = norm.get<::Function *>(0);
    if (lifted == nullptr || lifted->graph() == nullptr) {
        throwRuntimeFault(
            RuntimeDiag::RuntimeError,
            "transforms: the lift of a transpose needs the lifted function value");
    }
    const LiftedSource source     = liftedSourceOf(*lifted, ctx);
    camel::runtime::GCGraph *code = source.code;
    if (code == nullptr) {
        throwRuntimeFault(
            RuntimeDiag::RuntimeError,
            "transforms: jvp cannot lift the transpose of a function the forward transform did "
            "not make: the transposed code is the transpose of the graph the lift was made from, "
            "and this value does not name one");
    }
    // The captures of the code are the first members of the closure the lift carries; the layout
    // the lift carries lists them and then their directions.
    const size_t captures = code->view().ports(camel::graph::PortGroup::Capture).size();
    const camel::core::type::TupleType *carriedType = lifted->tupleType();
    ::Tuple *carried                                = lifted->tuple();
    if (carried == nullptr ? captures != 0 : carried->size() < captures) {
        throwRuntimeFault(
            RuntimeDiag::RuntimeError,
            "transforms: jvp cannot lift the transpose of a function whose closure is smaller "
            "than the captures of the code it was lifted from");
    }
    // `w`: the code the lift was made from, closed over the captures the lift carries.
    const camel::core::type::TupleType *capturedType = carriedType;
    if (carriedType != nullptr && carriedType->size() > captures) {
        std::vector<camel::core::type::Type *> members;
        for (size_t i = 0; i < captures; ++i) {
            members.push_back(carriedType->typeAt(i));
        }
        capturedType = camel::core::type::TupleType::create(members);
    }
    PrimalClosure opened;
    openPrimalClosure(
        opened,
        *lifted,
        ctx,
        source,
        lifted->graph() != nullptr
            ? ctx.programOfRuntimeGraphForFacts(*lifted->graph(), lifted->envTable())
            : nullptr);
    const camel::runtime::Program *closureProgram = opened.program;
    // The source graph and the table it is read in come from the one walk over the value's
    // closure, or, for a source only the value's program holds, from that program and the table it
    // keeps for the source: a graph a transform made has no module entry of its own, and no
    // default table is guessed for it.
    GUARD(
        opened.table != nullptr,
        "the lifted transpose's source graph has no module table in the value's closure");
    ::Function *original = ::Function::create(code, capturedType, mm::autoSpace(), opened.table);
    for (size_t i = 0; i < captures; ++i) {
        original->tuple()->set<slot_t>(i, carried->get<slot_t>(i), capturedType);
    }
    // The value is made for this lift alone: it carries the code graph and its captured values to
    // the transpose, and nothing else holds it. Rooted while the transpose is built -- the build
    // allocates, and a collection may move the value -- and the count it was made with is given
    // back through the root once the transpose has taken what it names.
    mm::RootHandle originalRoot(
        mm::autoSpace(),
        original,
        original->graph()->funcType(),
        "transforms.jvp.original");
    auto *transposed = camel::core::rtdata::fromSlot<::Function *>(
        transposeFunctionValue(originalRoot.getAs<::Function>(), ctx, transposeRuleFamily()));
    originalRoot.getAs<::Function>()->releaseCount();
    const bool directions = carried != nullptr && carried->size() > captures;
    // The lift made here is the forward one, made for this file's own nested transform, and it is
    // handed no rule set value (`lift_transpose` takes none): the family it asks is the one the
    // forward host was registered with, which is the same family a call through `reinterp` names by
    // the type of the value it carries.
    const camel::core::RuleFamily family = ruleFamilyOfCall(nullptr, &jvpKernel);
    const JvpGraph built =
        buildJvpGraph(ctx.shared_from_this(), transposed, readings(), family, directions);
    if (built.graph == nullptr) {
        raiseRefusal(TransformName::Jvp, built.stop);
    }
    auto *result = ::Function::create(
        built.graph,
        lifted->tupleType(),
        mm::autoSpace(),
        closureTableFor(
            built.program,
            lifted,
            "the lifted transpose result has no module table in the program it was made in"));
    for (size_t i = 0; carried != nullptr && i < carried->size(); ++i) {
        result->tuple()->set<slot_t>(i, carried->get<slot_t>(i), lifted->tupleType());
    }
    return toSlot<::Function *>(result);
}

/// One ordinary operand and nothing else, for the lift helpers below: the transform operator a
/// lifted transform applies to the primal closure its lifted operand was made from takes that
/// closure as its one ordinary argument and no `with` argument.
class OneOperandView final : public ArgsView {
  public:
    OneOperandView(slot_t operand, camel::core::type::Type *operandType)
        : operand_(operand), type_(operandType) {
        setResultType(operandType);
    }
    size_t size() const override { return 1; }
    slot_t slot(size_t index) const override {
        GUARD(index == 0, "a one-operand view has one slot");
        return operand_;
    }
    void setSlot(size_t index, slot_t value) override {
        GUARD(index == 0, "a one-operand view has one slot");
        operand_ = value;
    }
    camel::core::type::TypeCode code(size_t index) const override {
        GUARD(index == 0, "a one-operand view has one slot");
        return type_ != nullptr ? type_->code() : camel::core::type::TypeCode::Function;
    }
    camel::core::type::Type *type(size_t index) const override {
        GUARD(index == 0, "a one-operand view has one slot");
        return type_;
    }

  private:
    slot_t operand_;
    camel::core::type::Type *type_;
};

/// `lift_first_with_as_param(v)` and `lift_split_transpose(v)`: the lift of
/// `first_with_as_param(w)` and of `split_transpose(w)` where `v` is the lift of `w`
/// (nested-transforms 2.4, 2.5). Both operators read the code of the function they are handed and
/// answer a closure over the same captures; a lifted function's code is the lifted code, and
/// splitting or reinterpreting that code is not the lift of what the operator answers at the value
/// level. So the helper rebuilds the primal closure `w` -- the code `v` was lifted from, closed
/// over the captures `v` carries -- runs the operator on it, and lifts the answer with its captures
/// moving, closed over the same
/// `(captures, directions)` `v` carries: the transpose's rule (`liftTransposeKernel`) applied to
/// the two operators whose answer is a function value the same way.
slot_t liftFunctionOperatorKernel(
    ArgsView &norm, Context &ctx, operator_t primal, const char *what, const char *readingsText) {
    auto *lifted = norm.get<::Function *>(0);
    if (lifted == nullptr || lifted->graph() == nullptr) {
        throwRuntimeFault(
            RuntimeDiag::RuntimeError,
            std::format("transforms: the lifted {} needs the lifted function value", what));
    }
    const LiftedSource source     = liftedSourceOf(*lifted, ctx);
    camel::runtime::GCGraph *code = source.code;
    if (code == nullptr) {
        throwRuntimeFault(
            RuntimeDiag::RuntimeError,
            std::format(
                "transforms: jvp cannot lift the {} of a function the forward transform "
                "did not make: the code it reads is the graph the lift was made from, and "
                "this value does not name one",
                what));
    }
    // The captures of the code are the first members of the closure the lift carries; the layout
    // the lift carries lists them and then their directions.
    const size_t captures = code->view().ports(camel::graph::PortGroup::Capture).size();
    const camel::core::type::TupleType *carriedType = lifted->tupleType();
    ::Tuple *carried                                = lifted->tuple();
    if (carried == nullptr ? captures != 0 : carried->size() < captures) {
        throwRuntimeFault(
            RuntimeDiag::RuntimeError,
            std::format(
                "transforms: jvp cannot lift the {} of a function whose closure is smaller "
                "than the captures of the code it was lifted from",
                what));
    }
    // `w`: the code the lift was made from, closed over the captures the lift carries.
    const camel::core::type::TupleType *capturedType = carriedType;
    if (carriedType != nullptr && carriedType->size() > captures) {
        std::vector<camel::core::type::Type *> members;
        for (size_t i = 0; i < captures; ++i) {
            members.push_back(carriedType->typeAt(i));
        }
        capturedType = camel::core::type::TupleType::create(members);
    }
    PrimalClosure opened;
    openPrimalClosure(
        opened,
        *lifted,
        ctx,
        source,
        lifted->graph() != nullptr
            ? ctx.programOfRuntimeGraphForFacts(*lifted->graph(), lifted->envTable())
            : nullptr);
    // The source graph and the table it is read in come from the one walk over the value's
    // closure, or, for a source only the value's program holds, from that program and the table it
    // keeps for the source: a graph a transform made has no module entry of its own, and no
    // default table is guessed for it.
    GUARD(
        opened.table != nullptr,
        "the lifted transform's source graph has no module table in the value's closure");
    ::Function *original = ::Function::create(code, capturedType, mm::autoSpace(), opened.table);
    for (size_t i = 0; i < captures; ++i) {
        original->tuple()->set<slot_t>(i, carried->get<slot_t>(i), capturedType);
    }
    // The value is made for this lift alone: it carries the code graph and its captured values to
    // the operator, and nothing else holds it. Rooted while the operator runs -- it allocates, and
    // a collection may move the value -- and the count it was made with is given back through the
    // root once the operator has taken what it names.
    mm::RootHandle originalRoot(
        mm::autoSpace(),
        original,
        original->graph()->funcType(),
        "transforms.jvp.original");
    OneOperandView view(
        toSlot<::Function *>(originalRoot.getAs<::Function>()),
        originalRoot.getAs<::Function>()->graph()->funcType());
    auto *applied = camel::core::rtdata::fromSlot<::Function *>(primal(view, view, ctx));
    originalRoot.getAs<::Function>()->releaseCount();
    if (applied == nullptr || applied->graph() == nullptr) {
        throwRuntimeFault(
            RuntimeDiag::RuntimeError,
            std::format(
                "transforms: the lifted {} needs the function the transform answers",
                what));
    }
    const bool directions = carried != nullptr && carried->size() > captures;
    // The lift made here is the forward one, made for this file's own nested transform, and it is
    // handed no rule set value (both helpers take none): the family it asks is the one the forward
    // host was registered with, which is the same family a call through `reinterp` names by the
    // type of the value it carries.
    const camel::core::RuleFamily family = ruleFamilyOfCall(nullptr, &jvpKernel);
    const JvpGraph built =
        buildJvpGraph(ctx.shared_from_this(), applied, readings(), family, directions);
    if (built.graph == nullptr) {
        raiseRefusal(TransformName::Jvp, built.stop);
    }
    (void)readingsText;
    auto *result = ::Function::create(
        built.graph,
        lifted->tupleType(),
        mm::autoSpace(),
        closureTableFor(
            built.program,
            lifted,
            "the lifted transform result has no module table in the program it was made in"));
    for (size_t i = 0; carried != nullptr && i < carried->size(); ++i) {
        result->tuple()->set<slot_t>(i, carried->get<slot_t>(i), lifted->tupleType());
    }
    return toSlot<::Function *>(result);
}

slot_t liftFirstWithAsParamKernel(ArgsView &with, ArgsView &norm, Context &ctx) {
    (void)with;
    // The primal operator is the one the module registered: the rule and what it answers are one
    // law (`firstWithAsParamSignature`), and the helper asks that law rather than restating it.
    static const operator_t primal = firstWithAsParamOperatorKernels().at("first_with_as_param");
    return liftFunctionOperatorKernel(
        norm,
        ctx,
        primal,
        "first_with_as_param",
        "first_with_as_param");
}

slot_t liftSplitTransposeKernel(ArgsView &with, ArgsView &norm, Context &ctx) {
    (void)with;
    static const operator_t primal = splitOperatorKernels().at("split_transpose");
    return liftFunctionOperatorKernel(norm, ctx, primal, "split_transpose", "split_transpose");
}

} // namespace

void printJvpCallReading(std::ostream &os, FunctionType *function, const FunctionType *answered) {
    const std::string spelled = JvpResolver{}.signature();
    const auto resolved =
        function != nullptr ? JvpResolver{}.resolve({}, type_vec_t{function}) : std::nullopt;
    const std::string produced   = resolved ? (*resolved)->toString() : std::string("-");
    const std::string lifted     = (resolved && (*resolved)->hasExitType())
                                       ? (*resolved)->exitType()->toString()
                                       : std::string("-");
    const std::string handedBack = answered != nullptr ? answered->toString() : "-";
    os << "REINTERP jvp op signature=" << spelled << " resolved=" << produced
       << " lifted=" << lifted << " graph=" << handedBack
       << " same=" << (lifted == handedBack ? "yes" : "no") << '\n';
}

// The two steps of `vjp` (stdlib/vjp.cml) have rules of their own -- `split` in
// modules/transforms/split_operator.cpp and `transpose` in
// modules/transforms/transpose_operator.cpp
// -- so there are no stand-ins that answer "this step is not bound for this function":
// a step either has a rule or says it has none, and it has no shape without one.
const std::vector<oper_group_ptr_t> &operatorGroups() {
    static const std::vector<oper_group_ptr_t> groups = {
        // One rule: `jvp` takes a function and gives its forward transform (design principles 9.9
        // put the seed in the transformed function's parameters, not in a second argument here).
        OperatorGroup::create("jvp", {{"transforms:jvp", std::make_shared<JvpResolver>()}}),
    };
    return groups;
}

std::unordered_map<std::string, operator_t> operatorKernels() {
    std::unordered_map<std::string, operator_t> kernels = transposeOperatorKernels();
    kernels["jvp"]                                      = &jvpKernel;
    kernels["lift_transpose"]                           = &liftTransposeKernel;
    kernels["lift_first_with_as_param"]                 = &liftFirstWithAsParamKernel;
    kernels["lift_split_transpose"]                     = &liftSplitTransposeKernel;
    return kernels;
}

void registerOperatorMetadata() {
    // The helper variant type: the value projection's ordinary parameters, then the tangent
    // arguments the second argument's tuple names, and the helper's result out. It is a type
    // function of its own, not another expansion of `Jvp`, and it is registered beside the `Jvp`
    // application the forward rule set uses.
    camel::core::type::TypeCallType::registerTypeFunction(
        "JvpTangent",
        [](std::span<Type *const> arguments, std::string &error) -> Type * {
            if (arguments.size() != 2 || arguments[0] == nullptr || arguments[1] == nullptr ||
                arguments[0]->code() != TypeCode::Function ||
                arguments[1]->code() != TypeCode::Tuple) {
                error = "it takes a function type and a tangent tuple";
                return nullptr;
            }
            auto *function       = tt::as_ptr<FunctionType>(arguments[0]);
            FunctionType *answer = jvpTangentSignature(function, arguments[1]);
            if (answer == nullptr) {
                error = function->toString() + " has no tangent signature for the tangent tuple";
                return nullptr;
            }
            return answer;
        });
    // The constant-argument forms: `Jvp<F, m>` expands to `liftSignature(F, m)` and
    // `JvpTangent<F, T, m>` to the helper signature with the same value segment. An application
    // whose only constant is zero is answered by the type-only evaluators above, so an unmoved lift
    // keeps the identity it had before the count existed.
    camel::core::type::TypeCallType::registerValueTypeFunction(
        "Jvp",
        [](std::span<Type *const> arguments, std::span<const TypeValue> values, std::string &error)
            -> Type * {
            if (arguments.size() != 1 || arguments[0] == nullptr ||
                arguments[0]->code() != TypeCode::Function) {
                error = "it takes one function type";
                return nullptr;
            }
            if (values.size() != 1 || !values[0].isInt() || values[0].number < 0) {
                error = "it takes the count of captures that move";
                return nullptr;
            }
            auto *function = tt::as_ptr<FunctionType>(arguments[0]);
            // The label's constant is the moving count in the low 31 bits and
            // `kCapturesMoveLabel` in bit 31 when the value places are the lifted form; the
            // expansion is read from the whole of it, and any other bit is no label this law
            // writes. A label with neither says the boundary form (`jvpBoundarySignature`), whose
            // value places are the source's own.
            if ((values[0].number & ~(int64_t(0x7FFFFFFF) | kCapturesMoveLabel)) != 0) {
                error = "it carries a bit no lift label has";
                return nullptr;
            }
            const size_t moved = static_cast<size_t>(values[0].number & 0x7FFFFFFF);
            if (moved > function->withTypesCount()) {
                error = "it moves more captures than the function has";
                return nullptr;
            }
            const bool lifted = moved != 0 || (values[0].number & kCapturesMoveLabel) != 0;
            const uint32_t moving =
                (moved >= 32 ? 0xFFFFFFFFu : ((uint32_t(1) << moved) - 1U)) |
                ((values[0].number & kCapturesMoveLabel) != 0 ? kMovingCaptures : 0U);
            FunctionType *answer =
                lifted ? liftSignature(function, moving) : jvpBoundarySignature(function);
            if (answer == nullptr) {
                error = function->toString() + " has no lift";
                return nullptr;
            }
            return answer;
        });
    camel::core::type::TypeCallType::registerValueTypeFunction(
        "JvpTangent",
        [](std::span<Type *const> arguments, std::span<const TypeValue> values, std::string &error)
            -> Type * {
            if (arguments.size() != 2 || arguments[0] == nullptr || arguments[1] == nullptr ||
                arguments[0]->code() != TypeCode::Function ||
                arguments[1]->code() != TypeCode::Tuple) {
                error = "it takes a function type and a tangent tuple";
                return nullptr;
            }
            if (values.size() != 1 || !values[0].isInt() || values[0].number < 0) {
                error = "it takes the count of captures that move";
                return nullptr;
            }
            auto *function   = tt::as_ptr<FunctionType>(arguments[0]);
            const auto moved = static_cast<uint32_t>(values[0].number);
            if (moved > function->withTypesCount()) {
                error = "it moves more captures than the function has";
                return nullptr;
            }
            FunctionType *answer = jvpTangentSignature(function, arguments[1], moved);
            if (answer == nullptr) {
                error = function->toString() + " has no tangent signature for the tangent tuple";
                return nullptr;
            }
            return answer;
        });
    // The forward-mode rule set, as a host of `reinterp`: `reinterp<jvp>(f)` is `jvp(f)`.
    registerReinterpHost(
        ReinterpHost{
            .family       = "rulesets.jvp",
            .typeFunction = "Jvp",
            .lifted       = [](FunctionType *function) -> std::optional<FunctionType *> {
                FunctionType *const op = jvpOperatorSignature(function);
                if (op == nullptr || op->exitType() == nullptr) {
                    return std::nullopt;
                }
                return tt::as_ptr<FunctionType>(op->exitType());
            },
            .explain = [](FunctionType *function) -> std::optional<std::string> {
                return JvpResolver{}.explainRejection({}, type_vec_t{function}, {});
            },
            .build = &jvpKernel});
    // `jvp` builds a graph and touches no resource while it does: `jvpKernel` reads the graph of
    // the function value it is handed and answers another function value, and the reading it
    // prints goes to the diagnostic side, not to the program's output (jvp_operator.cpp,
    // `readings()`). So the resource claim it makes is the pure one -- an operator that is not pure
    // and itemizes nothing is refused by the table, and the only clause that would name something
    // here would be an invented access.
    //
    // Pure is not foldable: the call does something the compiler cannot see from the arguments
    // alone, which is why it is not recomputable either (`foldable` false, `mayBeRecomputed`). The
    // two are separate answers here, and both are true.
    camel::core::OperatorTable::instance().set(
        "transforms:jvp",
        {.pure = true, .readsGraphs = true, .macro = true, .foldable = false});
    // `transpose` builds a graph of its own from the one it is handed and touches no resource either,
    // so it states the same reading as `jvp` above: pure, reading the graph, not foldable.
    camel::core::OperatorTable::instance().set(
        std::string(kTransposeUri),
        {.pure = true, .readsGraphs = true, .macro = true, .foldable = false});
    // How a call of each is written: `jvp(f)` and `transpose(f)`, one function and no `with`
    // parameters. Neither has a Camel declaration that could say so -- the result of `jvp` is the
    // forward transform of `f`, the result of `transpose` its reverse transform, and no signature
    // writes either type -- so the call shape is recorded here, where the operator is declared,
    // rather than in a signature invented to make the printer pass.
    camel::core::OperatorTable::instance().declareCallForm(
        "transforms:jvp",
        {.name = "jvp", .minArgs = 1, .withCount = 0, .declaredByModule = true});
    camel::core::OperatorTable::instance().declareCallForm(
        std::string(kTransposeUri),
        {.name = "transpose", .minArgs = 1, .withCount = 0, .declaredByModule = true});
    camel::core::OperatorTable::instance().set(
        "transforms:lift_transpose",
        {.pure = true, .readsGraphs = true, .foldable = false});
    camel::core::OperatorTable::instance().declareCallForm(
        "transforms:lift_transpose",
        {.name = "lift_transpose", .minArgs = 1, .withCount = 0, .declaredByModule = true});
}

} // namespace camel::transforms
