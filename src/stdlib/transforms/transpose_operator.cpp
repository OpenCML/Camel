// Copyright (c) the OpenCML Organization
// SPDX-License-Identifier: MIT

#include "transpose_operator.h"

#include "closure_table.h"
#include "readings.h"
#include "reinterp_operator.h"
#include "transpose.h"

#include "lift.h"
#include <sstream>

#include "camel/core/context/context.h"
#include "camel/core/error/runtime.h"
#include "camel/core/mm.h"
#include "camel/core/operator_table.h"
#include "camel/core/rtdata/func.h"
#include "camel/core/rtdata/tuple.h"
#include "camel/core/tangent_space.h"
#include "camel/core/type/resolver.h"
#include "camel/runtime/env_table.h"
#include "camel/runtime/freed_graph_watch.h"
#include "camel/runtime/graph.h"
#include "camel/runtime/writings.h"
#include "camel/utils/type.h"

#include <iostream>
#include <memory>
#include <mutex>
#include <optional>
#include <string>
#include <unordered_map>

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
using camel::core::type::type_vec_t;
using camel::core::type::TypeCode;

/// The type of `transpose(f)`: `(f: (float) => float) => (cotangent: float) => (float,)`. The call
/// takes the cotangent of `f`'s result and answers one cotangent per parameter of `f` -- every
/// parameter is a linear input, so the transposed function takes nothing else, and a value the body
/// needs is captured by the function that is transposed. **The one thing this type cannot say** is
/// that a body reads one of its parameters' own values: that parameter takes a port when the member
/// is built (`transpose/entry.cpp`), and this signature -- written from a type and no body -- has
/// no room for it, so that build is refused by name (`ParameterValueNotPromised`) rather than
/// called with one argument where the graph has two ports. The parameter is
/// named, so the type prints the way the declaration writes it
/// (`stdlib/signatures/transforms.cml`), and the two are one string.
FunctionType *transposeOperatorSignature(FunctionType *function) {
    if (function == nullptr) {
        return nullptr;
    }
    // What `f` may be is `transposeSignature`'s to say: it is the shape law, and it is asked by the
    // compiler before the call is built. This only names the parameter the declaration writes.
    FunctionType *transposed = transposeSignature(function);
    if (transposed == nullptr) {
        return nullptr;
    }
    FunctionTypeFactory factory;
    factory.addNormArg("f", function, false);
    factory.setExitType(transposed);
    // The operator value is the callee of the call of the transposed function, and a call is judged
    // by the clause its callee states: the operator states the function's own
    // (`transposeOperatorType` states the same one).
    return factory.build()->withResources(function->resources());
}

/// transpose: `(f: (float) => float) => (cotangent: float) => (float,)`. The cotangent of `f`'s
/// result goes in and the cotangents of `f`'s parameters come out, one member per parameter -- the
/// pullback of a linear function. Every parameter of `f` is a linear input, so the transposed
/// function is passed no value: `2*x` and `3*x` in the same program are two rules over the same
/// parameter, which is why a value used k times arrives as k cotangents that add.
class TransposeResolver final : public FuncTypeResolver {
  public:
    std::optional<FunctionType *>
    resolve(const type_vec_t &with, const type_vec_t &norm) const override {
        if (!with.empty() || norm.size() != 1 || norm[0] == nullptr ||
            norm[0]->code() != TypeCode::Function) {
            return std::nullopt;
        }
        FunctionType *transposed = transposeOperatorSignature(tt::as_ptr<FunctionType>(norm[0]));
        if (transposed == nullptr) {
            return std::nullopt;
        }
        return transposed;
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
        // Whether `f` has a transpose is `transposeSignature`'s to say, and it is the same answer
        // the call site's type was built from. What is left here is *why* it said no, and the
        // causes are asked in the order the law asks them -- a second spelling of the shape would
        // be a second law, and it drifts: the one that stood here still said "one `float`
        // parameter, or the backward half" while several `float` parameters had been accepted.
        if (transposeSignature(const_cast<FunctionType *>(function)) != nullptr) {
            return std::nullopt;
        }
        // The exit cause, asked of the law itself: `resultCotangentRefusal` is what
        // `transposeSignature` asks one branch up, so the message here cannot drift from the answer
        // there. It names the member that does not hold a cotangent, or the space that registers no
        // addition -- the position, not the type, because "this result type is not supported" is
        // true of every failure and therefore says nothing.
        const std::string why = resultCotangentRefusal(function->exitType());
        if (!why.empty()) {
            return "`transpose` takes a function whose result has a cotangent: " + why;
        }
        return std::string(
            "`transpose` takes a function whose parameters are all linear: each one is what a "
            "cotangent is answered for, so a parameter whose type holds no cotangent -- an "
            "integer, "
            "a `bool`, a string -- leaves the function with no transpose. A value the body needs "
            "is "
            "captured by the function that is transposed, not passed to the transposed one");
    }

    std::string signature() const override {
        // The result is any type that has a cotangent, and the parameter the transposed function
        // takes is that cotangent -- `Tangent<result>`, not a `float` it would have to be read into
        // (design principles 12.1).
        return "(f: (params..) => result) => (Tangent<result>) => (cotangents..)";
    }

    bool
    parameterNames(std::vector<std::string> &with, std::vector<std::string> &norm) const override {
        with.clear();
        norm = {"f"};
        return true;
    }
};

/// The member `transpose(f)` built for one graph version.
///
/// `transpose` answers a graph built by reading another one (`buildTransposeGraph`), and what the
/// walk reads is that graph and every graph it refers to -- never the value of any call. Two calls
/// that hand it the same graph version therefore ask for the same member, and building it again is
/// work with no answer to show for it. The cut is already made once, where `vjp(f)` and `grad(f)`
/// are evaluated (`lib/vjp/vjp.cml#vjp`); this is the other half of that step: `lin` is a new value
/// on every call of a reading and always one of the same graph, so the walk runs once for that
/// graph and the calls after it name the member the walk built.
///
/// What a call still does per call is what only it can do: `Function::create` over the member's
/// graph, closed over the residuals *this* call's `lin` carries.
///
/// The table holds the member's graph by address and does not keep it alive: a member that no value
/// reaches is garbage like any graph, and a table that rooted it would keep every transpose a run
/// ever made (a program that takes a gradient in each of its rounds held every round's graphs, and
/// each sweep walked them all). A graph the manager frees is told to the table
/// (`FreedGraphWatch`), which drops the entries that named it as the source or as the member.
///
/// The member was made in the program `buildTransposeGraph` returned, and that program is the one
/// that holds it and the table it resolves names in. The entry keeps that table (the table of the
/// source's module in the program the member was made in), not the program: it is the table a
/// value over the member carries, and the value made on a memo hit is made over it. The member
/// graph and its table live in the graph space, and the entry is dropped when the graph is freed
/// (`FreedGraphWatch`). A graph later carried into a committed program is still named by the
/// entry's table until this entry is dropped, and its member is the same graph version.
struct TransposeMemo {
    struct Entry {
        camel::runtime::GCGraph *member = nullptr;
        camel::runtime::GraphId id      = camel::runtime::kInvalidGraphId;
        /// The table a value over the member resolves its names in: the table of the source's
        /// module in the program the member was made in.
        const camel::runtime::EnvTable *table = nullptr;
        /// What the walk printed when it built the member: the reading describes *this* member,
        /// and a caller that asked about the same version is handed it again.
        std::string reading;
    };
    std::mutex mutex;
    std::unique_ptr<camel::runtime::FreedGraphWatch> watch;
    std::unordered_map<const camel::runtime::GCGraph *, Entry> bySource;

    /// Forgets what the manager has freed since the last look. Under `mutex`.
    void dropFreed() {
        if (!watch->pending()) {
            return;
        }
        for (const camel::runtime::GCGraph *freed : watch->take()) {
            bySource.erase(freed);
            std::erase_if(bySource, [&](const auto &entry) {
                return entry.second.member == freed;
            });
        }
        watch->settled();
    }
};

TransposeMemo &transposeMemoOf(Context &ctx) {
    std::shared_ptr<void> &slot = ctx.libraryState("transforms.transpose_members");
    if (!slot) {
        auto memo   = std::make_shared<TransposeMemo>();
        memo->watch = ctx.watchFreedGraphs();
        slot        = std::move(memo);
    }
    return *static_cast<TransposeMemo *>(slot.get());
}

/// The function value of the member `graph`, closed over `source`'s closure -- the residuals its
/// `lin` carries. The walk's own answer and the stored one are made here, so the two cannot differ
/// in what a call site receives. The member keeps the module names of the source value, in the
/// table the member was made in.
slot_t transposeMemberValue(
    ::Function *source, const camel::runtime::EnvTable *table, camel::runtime::GCGraph *graph) {
    auto *result = ::Function::create(graph, source->tupleType(), mm::autoSpace(), table);
    if (::Tuple *closure = source->tuple()) {
        for (size_t i = 0; i < closure->size(); ++i) {
            result->tuple()->set<slot_t>(i, closure->get<slot_t>(i), source->tupleType());
        }
    }
    return toSlot<::Function *>(result);
}

/// transpose(f) at run time: the new graph, as a function value. Nothing of `f` is changed, and the
/// value keeps `f`'s closure. A graph version whose member was built already is answered with that
/// member; `TransposeMember` says why that is the same answer.
slot_t
transposeFunction(::Function *function, Context &ctx, const camel::core::RuleFamily &family) {
    if (function == nullptr || function->graph() == nullptr) {
        throwRuntimeFault(
            RuntimeDiag::RuntimeError,
            "transforms: transpose needs a function value");
    }
    // The member this graph version's walk already built, when it has run and is still alive.
    TransposeMemo &memo = transposeMemoOf(ctx);
    {
        std::lock_guard lock(memo.mutex);
        memo.dropFreed();
        if (const auto known = memo.bySource.find(function->graph());
            known != memo.bySource.end()) {
            readings() << known->second.reading;
            return transposeMemberValue(function, known->second.table, known->second.member);
        }
    }
    // The reading log is what a reader greps and what the plan's cases assert, so it is copied out
    // and then forwarded, not replaced. *Why* the build refused is not read back out of
    // it -- `built.refusal` is what the walk recorded, and the sentence below is its reading.
    std::ostringstream why;
    TransposeGraph built = buildTransposeGraph(
        ctx.shared_from_this(),
        function,
        why,
        family,
        /*promisedToTheOperator=*/true);
    // The walk is a reading, and the run has to ask for it; the sentence of a *refused* build is
    // not, because a reader who never heard of `readings=true` still has to be able to read why
    // their derivative was refused (`readings.h`, `verdicts`). One site, two channels, same text.
    const std::string walked = why.str();
    if (built.graph == nullptr) {
        verdicts() << walked;
    } else {
        readings() << walked;
    }
    if (built.graph == nullptr) {
        throwTransposeRefusal(built.refusal);
    }
    const std::string spelled = TransposeResolver{}.signature();
    const auto resolved =
        TransposeResolver{}.resolve({}, type_vec_t{function->graph()->funcType()});
    const std::string produced = resolved ? (*resolved)->toString() : std::string("-");
    const std::string given    = (resolved && (*resolved)->hasExitType())
                                     ? (*resolved)->exitType()->toString()
                                     : std::string("-");
    const std::string handedBack =
        built.graph->funcType() != nullptr ? built.graph->funcType()->toString() : "-";
    std::ostringstream op;
    op << "TRANSPOSE op signature=" << spelled << " resolved=" << produced
       << " transposed=" << given << " graph=" << handedBack
       << " same=" << (given == handedBack ? "yes" : "no") << '\n';
    readings() << op.str();
    // The ports the member takes against the ports `Transpose<F>` promises. A call site fills the
    // parameters a type writes and nothing else, so the two counts are a **check**: they are
    // compared, the numbers are reported when they differ, and no site takes one of them as the
    // count to allocate from while the other stands beside it. Both facts are in hand -- the
    // resolver answered the promise just above, and the graph is the one just built -- and the
    // reading one line up already spells the difference as `same=no`.
    //
    // Two things can make a member take a port the promise does not write, and the sentence names
    // which one it is, because the repair is different:
    //
    //   - the signature is a lift (`GCGraph::lineage`), so the member takes its **value half**
    //     as ports before the cotangent. A type states the lift's two halves as one shape -- a
    //     lifted signature and an ordinary two-parameter cut's backward half are the same type --
    //     so no promise written from a type can say `lifted` and none can carry those ports. The
    //     reader that fills them is a cut, which holds the shape; the operator does not.
    //   - the body reads a parameter's **value**, and `transpose`'s law says a parameter of the
    //     function is a linear input whose cotangent is answered for and whose value is never
    //     passed. A cotangent of that parameter is built from it: `idx_arr_t` answers a zero array
    //     of the operand's shape, and `mean_axis_cotangent` reads `xs` for `numel`/`ones_like`.
    //     That ask is a fact of the body and not of the type, and the run could only say so as a
    //     count
    //     (`nargs` against `normPorts`), naming neither the parameter nor the reason: on
    //     `pick(x: float[3]) = x[1]` the fast VM aborts (`expected 2, got 1`) and `std::nvm`
    //     reports a defect of the compiler instead of a fact about the program.
    //
    // This refusal is also what leaves `RuntimeDiag::PassInternalError`'s norm-arity text unreached
    // from `transpose`: no call of a member is built whose argument count the member's own
    // ports do not fit, because the operator stops where the two counts are known. The pass-level
    // report is kept as the internal fallback it is for every other pass -- its help is written for
    // the whole pipeline and is true there, so it is not rewritten for one operator's old wall.
    {
        // What the call site fills and what the member takes, compared once. The site is typed by
        // the operator's own answer -- `Transpose<F>`, the resolver's exit type -- and a call of the
        // member hands it the parameters that type writes and nothing else. So the count to compare
        // is the promise's **ports**, not the operator's own argument count: the operator takes one
        // argument (`f`) and the member it produces takes the cotangent, and reading the first as
        // the second is a coincidence that holds only while a member has one port.
        camel::core::type::Type *const promiseType =
            resolved && (*resolved)->hasExitType() ? (*resolved)->exitType() : nullptr;
        const auto *sitePromise =
            promiseType != nullptr && promiseType->code() == TypeCode::Function
                ? tt::as_ptr<FunctionType>(promiseType)
                : nullptr;
        FunctionType *const member     = built.graph->funcType();
        const size_t promisedCount     = sitePromise != nullptr ? sitePromise->normTypesCount() : 0;
        const size_t memberCount       = member != nullptr ? member->normTypesCount() : 0;
        // A promise with no parameter at all is not a shape this operator writes -- the cotangent
        // is always one -- so it is not a difference to read, and the count is not subtracted from.
        if (promisedCount != 0 && memberCount != promisedCount) {
            // The extra parameters stand where `transposeSignature` writes them: after the values
            // the caller passes and before the cotangent, so the promise's last parameter is the
            // first one the member adds. Their types are what the body asked for, and they are what
            // the sentence names: a reader has the source's parameter types in front of them, and a
            // count is a number they would have to look up.
            std::string carried;
            for (size_t at = promisedCount - 1; at + 1 < memberCount; ++at) {
                const camel::core::type::Type *const extra = member->normTypeAt(at);
                carried += (carried.empty() ? "" : ", ") +
                           (extra != nullptr ? extra->toString() : std::string("?"));
            }
            const std::string counts = " (ports=" + std::to_string(memberCount) +
                                       " promised=" + std::to_string(promisedCount) + ")";
            // What those ports are is asked of the law that says which half of a signature is a
            // value (`lift.h#liftedParametersOf`), read with the graph's own record of having been
            // lifted (`GCGraph::lineage`) rather than guessed from the type: the lift reading
            // and the ordinary one are one type, so a reader that read the type would be guessing.
            const bool liftedSignature =
                function->graph()->lineage() != camel::runtime::kInvalidGraphId;
            const LiftedParameters places =
                function->graph()->funcType() != nullptr
                    ? liftedParametersOf(function->graph()->funcType(), liftedSignature)
                    : LiftedParameters{};
            if (places.isLift && places.hasValues()) {
                // Which of those ports the lift's value half is, named from the law's own places:
                // the value half stands where the law says a place is a value, and that is not
                // "everything after the promise's last parameter" -- a capture can stand beside it.
                std::string valueHalf;
                for (size_t at = 0; at < places.places.size(); ++at) {
                    if (places.places[at] != LiftedPlace::Value) {
                        continue;
                    }
                    const camel::core::type::Type *const place =
                        function->graph()->funcType()->normTypeAt(at);
                    valueHalf += (valueHalf.empty() ? "" : ", ") +
                                 (place != nullptr ? place->toString() : std::string("?"));
                }
                if (valueHalf.empty()) {
                    valueHalf = carried;
                }
                // The signature is a lift, so its value half is a port the member takes. That port
                // is not a value the body reads: it is the parameter the lift put in front of its
                // own tangent, and a type cannot state it, so no promise written from a type can
                // carry it. What is left is the count, said as two numbers, and the reason.
                throwRuntimeFault(
                    RuntimeDiag::RuntimeError,
                    "transforms: transpose has no transpose for this function: the signature is a "
                    "lift, so the member takes its value half as a port (`" +
                        valueHalf + "`) before the cotangent, and `Transpose<F>` promises the "
                        "cotangent alone" +
                        counts +
                        ": a type states the lift's two halves as one shape, so a type cannot say "
                        "`lifted`, and the operator's promise is written from a type. A cut holds "
                        "the shape and fills those ports; the operator does not");
            }
            throwRuntimeFault(
                RuntimeDiag::RuntimeError,
                "transforms: transpose has no transpose for this function: the body reads the "
                "value of its `" +
                    carried + "` parameter, and the transposed function `" + given +
                    "` has no parameter for it: a parameter of the function is a linear input, so "
                    "only its cotangent is passed" +
                    counts +
                    ". Take the cotangent through `vjp`, whose cut carries that value in its "
                    "backward half's closure");
        }
    }
    const camel::runtime::EnvTable *const table = closureTableFor(
        built.program.get(),
        function,
        "the transposed value has no module table in the program it was made in");
    const slot_t value = transposeMemberValue(function, table, built.graph);
    // The member is now this graph version's answer, so the calls after this one name it instead
    // of walking the body again, for as long as a value reaches the member.
    {
        std::lock_guard lock(memo.mutex);
        memo.bySource[function->graph()] =
            TransposeMemo::Entry{built.graph, built.graph->id(), table, walked + op.str()};
    }
    return value;
}

slot_t transposeKernel(ArgsView &with, ArgsView &norm, Context &ctx) {
    // Which rules the member is transposed by is the call's own answer: the rule set value
    // `reinterp` handed in names the module in its type (`ruleFamilyOfCall`). A call of the
    // `transpose` operator carries no rule set value of its own, so it takes the family the
    // registration below filed the host under -- one answer for both spellings, which is why the
    // two build the same graph.
    const camel::core::RuleFamily family =
        ruleFamilyOfCall(with.size() == 1 ? with.type(0) : nullptr, &transposeKernel);
    auto *function = norm.get<::Function *>(0);
    if (function != nullptr) {
        camel::runtime::requireSingleWriting(*function, ctx, "transpose");
    }
    return transposeFunction(function, ctx, family);
}

} // namespace

slot_t
transposeFunctionValue(::Function *function, Context &ctx, const camel::core::RuleFamily &family) {
    return transposeFunction(function, ctx, family);
}

camel::core::RuleFamily transposeRuleFamily() {
    // The host is this file's kernel, so the answer is the registration's own `family`, read by
    // the one function that knows how a host's family is found.
    return ruleFamilyOfCall(nullptr, &transposeKernel);
}

std::unordered_map<std::string, operator_t> transposeOperatorKernels() {
    return {
        {"transpose", &transposeKernel},
    };
}

camel::core::OperId transposeOperator() {
    static const camel::core::OperId id =
        camel::core::OperatorTable::instance().lookup(kTransposeUri).value_or(camel::core::kNoOper);
    return id;
}

void registerTransposeOperatorMetadata() {
    // The reverse-mode rule set, as a host of `reinterp`: `reinterp<transpose_rules>(f)` is
    // `transpose(f)`, and both are built by this file's kernel. The rules are the ones the module
    // that declares the rule set type files, and the lifted signature is the one the operator's own
    // resolver promises (`Transpose<F>`), so a call written through `reinterp` and a call written
    // through the operator answer one type (reinterp_operator.h, `ReinterpHost`).
    registerReinterpHost(
        ReinterpHost{
            .family = "rulesets.transpose",
            .lifted = [](FunctionType *function) -> std::optional<FunctionType *> {
                return TransposeResolver{}.resolve({}, type_vec_t{function});
            },
            .explain = [](FunctionType *function) -> std::optional<std::string> {
                return TransposeResolver{}.explainRejection({}, type_vec_t{function}, {});
            },
            .build = &transposeKernel});
}

} // namespace camel::transforms
