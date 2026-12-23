// Copyright (c) the OpenCML Organization
// SPDX-License-Identifier: MIT

#include "std_pass_call.h"

#include "camel/core/operator_table.h"
#include "camel/execute/pass/base.h"
#include "camel/execute/pass/params.h"
#include "camel/execute/pass_call.h"

#include <cstdio>
#include <cstdlib>

using namespace camel::core::context;

namespace {

slot_t __pass_inline__(ArgsView &with, ArgsView &norm, Context &ctx) {
    return camel::execute::applyPassToFunctionValue(with, norm, ctx);
}
slot_t __pass_fold__(ArgsView &with, ArgsView &norm, Context &ctx) {
    return camel::execute::applyPassToFunctionValue(with, norm, ctx);
}
slot_t __pass_algebra__(ArgsView &with, ArgsView &norm, Context &ctx) {
    return camel::execute::applyPassToFunctionValue(with, norm, ctx);
}
slot_t __pass_saturate__(ArgsView &with, ArgsView &norm, Context &ctx) {
    return camel::execute::applyPassToFunctionValue(with, norm, ctx);
}
slot_t __pass_cse__(ArgsView &with, ArgsView &norm, Context &ctx) {
    return camel::execute::applyPassToFunctionValue(with, norm, ctx);
}
slot_t __pass_dce__(ArgsView &with, ArgsView &norm, Context &ctx) {
    return camel::execute::applyPassToFunctionValue(with, norm, ctx);
}
slot_t __pass_order__(ArgsView &with, ArgsView &norm, Context &ctx) {
    return camel::execute::applyPassToFunctionValue(with, norm, ctx);
}

// The core's own passes, beside the `cxx::` ones: a pipeline word a program may write as a call
// (`f->std::opt`) enters its own kernel the same way. One function per operator, because the
// executor a call looks up is keyed by the operator and not by the pass; what runs is still the
// pass of the URI's name, through `applyRegisteredPass` -- so a call and the command line's word
// are one entry, and nothing here decides how a pass is applied.
slot_t __pass_std_opt__(ArgsView &with, ArgsView &norm, Context &ctx) {
    return camel::execute::applyPassToFunctionValue(with, norm, ctx);
}
slot_t __pass_std_nvm__(ArgsView &with, ArgsView &norm, Context &ctx) {
    return camel::execute::applyPassToFunctionValue(with, norm, ctx);
}
slot_t __pass_std_macro__(ArgsView &with, ArgsView &norm, Context &ctx) {
    return camel::execute::applyPassToFunctionValue(with, norm, ctx);
}

/// The operators `getStdProtocolOpsMap` names, written once so this file can say which operators
/// its executor answers for. It is not the list of every pass: the executor layer's store is that
/// list, and a module's own pass is answered by the general entry (`Executor::find` answers every
/// filed kernel) rather than by a line here. The two are kept apart on purpose -- this one is an
/// assertion about the store, checked at startup below, not a second copy of its contents.
constexpr const char *kPassCallUris[] = {
    "std:cxx::inline",
    "std:cxx::fold",
    "std:cxx::algebra",
    "std:cxx::saturate",
    "std:cxx::cse",
    "std:cxx::dce",
    "std:cxx::order",
    "std:opt",
    "std:nvm",
    "std:macro",
};

} // namespace

const std::unordered_map<std::string, operator_t> &getStdProtocolOpsMap() {
    // The executor is handed the operator after the protocol's colon: for `std:cxx::cse` that is
    // `cxx::cse` (ExecutorManager::find strips the protocol and one character).
    static const std::unordered_map<std::string, operator_t> map = {
        {"cxx::inline", __pass_inline__},
        {"cxx::fold", __pass_fold__},
        {"cxx::algebra", __pass_algebra__},
        {"cxx::saturate", __pass_saturate__},
        {"cxx::cse", __pass_cse__},
        {"cxx::dce", __pass_dce__},
        {"cxx::order", __pass_order__},
        {"opt", __pass_std_opt__},
        {"nvm", __pass_std_nvm__},
        {"macro", __pass_std_macro__},
    };
    return map;
}

void declareStdPassCallTraits() {
    auto &table = camel::core::OperatorTable::instance();
    for (const char *uri : kPassCallUris) {
        // The list above is an assertion, and this is where it is checked: a name in it that the
        // table does not hold as a pass kernel would be a call this file answers for and the table
        // does not know is a pass. It is a development-time mistake, said out loud rather than
        // discovered later as a call that quietly did nothing. The record of each call is the
        // pass declaration's own, installed where the declaration is compiled.
        if (::passKernelOf(table.intern(uri)) == nullptr) {
            std::fprintf(
                stderr,
                "camel: operator '%s' is listed as callable as a pass but the table holds no pass "
                "kernel for it\n",
                uri);
            std::abort();
        }
    }
}