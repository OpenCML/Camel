// Copyright (c) the OpenCML Organization
// SPDX-License-Identifier: MIT

/*
 * `reinterp<H>(f)` as an operator of the `transforms` module (see reinterp_operator.h).
 *
 * One resolver and one kernel, both of which only look the rule set up in the host table by the
 * module that declares the type of `H`, and hand the question to that host. Nothing here knows
 * what any rule set means.
 */

#include "reinterp_operator.h"

#include "camel/core/context/context.h"
#include "camel/core/error/runtime.h"
#include "camel/core/module/module.h"
#include "camel/core/operator_table.h"
#include "camel/core/rtdata/func.h"
#include "camel/core/type/composite/struct.h"
#include "camel/core/type/resolver.h"
#include "camel/runtime/writings.h"
#include "camel/utils/type.h"

#include "camel/core/type/typecall.h"

#include <format>
#include <mutex>

namespace camel::transforms {

namespace {

using camel::core::context::Context;
using camel::core::error::RuntimeDiag;
using camel::core::error::throwRuntimeFault;
using camel::core::type::FunctionType;
using camel::core::type::FunctionTypeFactory;
using camel::core::type::FuncTypeResolver;
using camel::core::type::StructType;
using camel::core::type::Type;
using camel::core::type::type_vec_t;
using camel::core::type::TypeCode;

std::vector<ReinterpHost> &hosts() {
    static std::vector<ReinterpHost> table;
    return table;
}

/// The module that declares the type of a rule set value, or empty when `type` is not a named
/// struct type of a module.
std::string familyOfType(const Type *type) {
    if (type == nullptr || type->code() != TypeCode::Struct) {
        return {};
    }
    const auto *decl = tt::as_ptr<StructType>(const_cast<Type *>(type))->decl();
    if (decl == nullptr || decl->module() == nullptr || decl->shortName() != "RuleSet") {
        return {};
    }
    return decl->module()->name();
}

const ReinterpHost *hostOf(const Type *type) {
    const std::string family = familyOfType(type);
    if (family.empty()) {
        return nullptr;
    }
    for (const ReinterpHost &host : hosts()) {
        if (host.family == family) {
            return &host;
        }
    }
    return nullptr;
}

class ReinterpResolver final : public FuncTypeResolver {
  public:
    std::optional<FunctionType *>
    resolve(const type_vec_t &with, const type_vec_t &norm) const override {
        if (with.size() != 1 || norm.size() != 1 || norm[0] == nullptr ||
            norm[0]->code() != TypeCode::Function) {
            return std::nullopt;
        }
        const ReinterpHost *host = hostOf(with[0]);
        if (host == nullptr) {
            return std::nullopt;
        }
        auto *function    = tt::as_ptr<FunctionType>(norm[0]);
        const auto lifted = host->lifted(function);
        if (!lifted.has_value() || *lifted == nullptr) {
            return std::nullopt;
        }
        FunctionTypeFactory factory;
        factory.addWithArg("h", with[0], false);
        factory.addNormArg("f", function, false);
        factory.setExitType(*lifted);
        return factory.build();
    }

    std::optional<std::string> explainRejection(
        const type_vec_t &with, const type_vec_t &norm,
        type::static_args_t normStatics) const override {
        (void)normStatics;
        if (with.size() != 1) {
            return std::string(
                "`reinterp` takes one rule set in angle brackets: "
                "`reinterp<jvp>(f)`, with `jvp` the `rules` value of a ruleset module");
        }
        const ReinterpHost *host = hostOf(with[0]);
        if (host == nullptr) {
            return std::format(
                "`reinterp` takes a rule set, the `rules` value a ruleset module exports, and this "
                "is a `{}`",
                with[0] != nullptr ? with[0]->toString() : std::string("?"));
        }
        if (norm.size() != 1 || norm[0] == nullptr || norm[0]->code() != TypeCode::Function) {
            return std::string("`reinterp<H>` takes one function");
        }
        return host->explain(tt::as_ptr<FunctionType>(norm[0]));
    }

    std::string signature() const override {
        return "<h: RuleSet> (f: (...) => any) => the function `h` makes of it";
    }

    bool
    parameterNames(std::vector<std::string> &with, std::vector<std::string> &norm) const override {
        with = {"h"};
        norm = {"f"};
        return true;
    }
};

slot_t reinterpKernel(ArgsView &with, ArgsView &norm, Context &ctx) {
    const ReinterpHost *host = with.size() == 1 ? hostOf(with.type(0)) : nullptr;
    if (host == nullptr) {
        throwRuntimeFault(
            RuntimeDiag::RuntimeError,
            "transforms: reinterp needs a rule set (the `rules` value of a ruleset module)");
    }
    // The rule set decides how the lift reads a value, so the transform reads only a function
    // in which every value has one writing (design 4.1, final 8.3). Choosing a writing is the
    // caller's `extract`, never this kernel's: a multi-writing input is refused here.
    if (norm.size() > 0) {
        if (auto *function = norm.get<::Function *>(0);
            function != nullptr && function->program() != nullptr && function->graph() != nullptr) {
            const std::string &family = host->family;
            const size_t dot          = family.find_last_of('.');
            const std::string reader =
                "reinterp<" + (dot == std::string::npos ? family : family.substr(dot + 1)) + ">";
            requireSingleWriting(*function->program(), function->graph(), ctx, reader);
        }
    }
    return host->build(with, norm, ctx);
}

} // namespace

camel::core::RuleFamily ruleFamilyOfCall(
    const camel::core::type::Type *ruleSetType,
    slot_t (*build)(ArgsView &with, ArgsView &norm, Context &ctx)) {
    // The type of the rule set value names the module its laws are declared in, read off the type
    // both here and in the resolver: a call through `reinterp` hands in the value its own type was
    // resolved against, so it cannot be typed by one rule set and lifted by another.
    const std::string named = familyOfType(ruleSetType);
    if (!named.empty()) {
        return camel::core::RuleFamily(named);
    }
    // A lift the transform makes for itself is handed no rule set value (`lift_transpose`), and the
    // family it files its questions in is the one its host was registered with: asking the table by
    // the build function is asking the registration, not a second list of names.
    for (const ReinterpHost &host : hosts()) {
        if (host.build == build) {
            return camel::core::RuleFamily(host.family);
        }
    }
    return camel::core::RuleFamily(std::string{});
}

void registerReinterpHost(ReinterpHost host) {
    if (!host.typeFunction.empty()) {
        camel::core::type::TypeCallType::registerTypeFunction(
            host.typeFunction,
            [lifted = host.lifted,
             explain =
                 host.explain](std::span<Type *const> arguments, std::string &error) -> Type * {
                if (arguments.size() != 1 || arguments.front() == nullptr ||
                    arguments.front()->code() != TypeCode::Function) {
                    error = "it takes one function type";
                    return nullptr;
                }
                auto *function    = tt::as_ptr<FunctionType>(arguments.front());
                const auto answer = lifted(function);
                if (!answer.has_value() || *answer == nullptr) {
                    const auto why = explain(function);
                    error          = why.value_or(function->toString() + " has no lift");
                    return nullptr;
                }
                return *answer;
            });
    }
    for (ReinterpHost &known : hosts()) {
        if (known.family == host.family) {
            known = std::move(host);
            return;
        }
    }
    hosts().push_back(std::move(host));
}

const std::vector<oper_group_ptr_t> &reinterpOperatorGroups() {
    static const std::vector<oper_group_ptr_t> groups = {
        OperatorGroup::create(
            "reinterp",
            {{"transforms:reinterp", std::make_shared<ReinterpResolver>()}}),
    };
    return groups;
}

std::unordered_map<std::string, operator_t> reinterpOperatorKernels() {
    return {{"reinterp", &reinterpKernel}};
}

void registerReinterpOperatorMetadata() {
    // The same statement `jvp` and `vmap` make: it builds a graph out of the graph of the function
    // value it is given and touches no resource, so it is pure, reads graphs and is not foldable.
    camel::core::OperatorTable::instance().set(
        "transforms:reinterp",
        {.pure = true, .readsGraphs = true, .foldable = false});
}

} // namespace camel::transforms
