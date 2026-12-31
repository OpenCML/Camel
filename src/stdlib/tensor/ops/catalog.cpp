// Copyright (c) the OpenCML Organization
// SPDX-License-Identifier: MIT

/*
 * Registration of the tensor module's operator catalog.
 */

#include "catalog.h"
#include "binary_ops.h"
#include "camel/core/resource_semantics.h"
#include "registry.h"

#include "../type.h"
#include "camel/core/forward.h"
#include "camel/core/operator_table.h"
#include "camel/runtime/core_facts.h"

#include <mutex>

namespace camel::tensor::ops {

namespace {

/**
 * What the operators that are not pure touch (docs/design/operators/record.cn.md 1): the module's
 * generator, the console, the file system, the size of its thread pool. And the operators
 * whose normative definition is written in Camel (docs/internals/operators.cn.md 4): the functions
 * of stdlib/tensor_definitions.cml, compiled when a definition is first asked for. After the
 * operators' traits and semantics, which a declaration is checked against and adds to.
 */
void declareResourcesAndDefinitions() {
    using namespace camel::core::sem;
    auto &table = camel::core::OperatorTable::instance();
    table.declareResources(
        "tensor",
        {
            {"show", externalAmbient("console", AccessMode::Write)},
            // `save_npy` writes the array's bytes, which its argument owns: the write is not a
            // read of what the file held before (`uses var fs`).
            {"save_npy", externalAmbient("fs", AccessMode::Write)},
            {"set_num_threads", externalAmbient("tensor:threads", AccessMode::Write)},
            {"num_threads", externalAmbient("tensor:threads", AccessMode::Read)},
            {"gemm_threads", externalAmbient("tensor:threads", AccessMode::Read)},
            // The library pool's count of the most recent call, the same reading `gemm_threads`
            // gives of the pool this module owns: `gemmLibraryThreadsKernel` answers
            // `k::gemmLibraryThreadsUsed()` (utility_ops.cpp), the counter `gemm.cpp` sets on
            // every product. The name has to be declared here with its three siblings
            // (`set_num_threads`, `num_threads`, `gemm_threads`): left out of the list it falls
            // back to the conservative reading -- every operand read-modify-written -- and a body
            // that calls it proves its effect to no clause.
            {"gemm_library_threads", externalAmbient("tensor:threads", AccessMode::Read)},
        });
    // `load_npy` is not one operator but one per element type a `.npy` file can hold, registered
    // under its own URI each (`utility_ops.cpp#kNpyElementTypes`). The declaration goes on those
    // five: `tensor:load_npy` is the group's head, which answers a call and is no operator, so a
    // declaration written there reached none of them and each fell back to "writes the resource
    // every effect conflicts with". Two loads of two different files then met as two writes of one
    // resource, and a commit that published them unordered -- a splice that carries the callee's
    // own two loads into a caller -- was refused for a conflict the program never had.
    // Reading a file is a read of `fs`, the answer `fs:read_bytes` gives.
    for (std::string_view name : npyLoadOperatorNames()) {
        table.declareResources(
            std::string("tensor:") + std::string(name),
            externalAmbient("fs", AccessMode::Read));
    }
    const auto operand = [](uint8_t index,
                            std::optional<DefinitionDefault> fallback = std::nullopt) {
        return DefinitionParam{
            .kind     = DefinitionParam::Kind::Norm,
            .operand  = index,
            .fallback = fallback};
    };
    const std::string library = "tensor_definitions";
    // softmax(t, axis = -1), log_softmax(t, axis = -1): the axis may be left out.
    for (const char *name : {"softmax", "log_softmax"}) {
        table.declareDefinition(
            std::string("tensor:") + name,
            Definition{
                .module   = library,
                .function = name,
                .params   = {operand(0), operand(1, int64_t{-1})}});
    }
    for (const char *name : {"mean", "relu", "sigmoid"}) {
        table.declareDefinition(
            std::string("tensor:") + name,
            Definition{.module = library, .function = name, .params = {operand(0)}});
    }
}

/**
 * The keys this module's batching rules are filed under. A rule is filed in `rulesets.vmap` under
 * the head of its left side and the number of operands that head takes (`matmul(x, w)` is `matmul`
 * at two, `sum_axis(xs, axis, keepdims)` is `sum_axis` at three), and the key is a property of the
 * operator -- not of the family that happens to hold a rule for it -- so the operator's own module
 * records it. What a batching transform reads from here is the key, never the rule: the rule's name is
 * read from the family's index at the moment it is asked (camel/core/forward.h), so this table cannot
 * drift from the ruleset that is written.
 *
 * `matmul` is keyed by the call, because that is the spelling its rule is written with
 * (stdlib/rulesets/vmap.cml): the same primitive is also spelled `x @ w`, and a rule written that way
 * would be filed under `@` at two -- one head per rule, and the head the ruleset writes is the one
 * this table names. The reductions take their own names, because they are ordinary functions of an
 * axis -- there is no operator to spell them with.
 *
 * `argmax_axis` and `argmin_axis` are here for the reason the transform reads the rule's type off an
 * operand: they answer `int64` positions over any numeric operand, so their rules are generic in the
 * operand's element and the key alone would not say which type the instance is made at.
 *
 * Only the operators whose batched meaning is a rule this ruleset writes have a key: the six
 * reductions along an axis, and the six over every axis. The four that fold (`tensor:sum`,
 * `tensor:mean`, `tensor:max`, `tensor:min`) keep the batch axis in front and fold away the axes the
 * row had after it; `tensor:argmax` and `tensor:argmin` answer a position that no fold produces, so
 * their rule reads the batch as one line (`reshape<[shape(xs)[0], -1]>(xs)`) and reduces its last
 * axis, which is one row's elements.
 */
void declareVmapRuleKeys() {
    // Nothing to declare: the key a batching rule is filed under is read off the operator itself
    // (`camel/core/forward.h#ruleKeyOf`), and every tensor operator here is written as a call of its
    // own name -- `matmul(x, w)`, `sum_axis(xs, axis, keepdims)`, `where(c, a, b)`. The arity is the
    // one the family's index filed it under, so this function would only be able to say it twice.
}

} // namespace

void registerTensorOps() {
    static std::once_flag once;
    std::call_once(once, [] {
        std::vector<OpDef> defs;
        for (auto family :
             {elementwiseOps,
              creationOps,
              layoutOps,
              reductionOps,
              linalgOps,
              utilityOps,
              binaryOps,
              gradientOps}) {
            for (OpDef &def : family()) {
                defs.push_back(std::move(def));
            }
        }
        attachSemantics(defs);
        OpRegistry::instance().add("tensor", std::move(defs));
        declareResourcesAndDefinitions();
        declareVmapRuleKeys();
        registerTensorTangentSpace();
        // The core's `:op/idx_take` is differentiated by the core's own rule, registered with the
        // builtins when the context is built: this module publishes no rule for that URI, so one
        // rule answers it whatever the load order (design principles 7.4).
        // `t[a:b:s]` and `slice(t, axis, a, b, s)` are one node of the core's, and the read it
        // declares is a tensor's: this module publishes that declaration (indexing.cpp).
        registerCoreSliceIndexing();
        // The core's shape facts (core.shape, camel/runtime/core_facts.h) read a tensor's
        // element type and extents from its type, which this module defines.
        camel::runtime::fact::registerShapeReader(
            [](const camel::core::type::Type *type)
                -> std::optional<camel::runtime::fact::TensorShape> {
                if (!isTensorType(type)) {
                    return std::nullopt;
                }
                const TensorFacts facts = tensorFactsOf(type);
                return camel::runtime::fact::TensorShape{
                    .dtype = facts.dtype,
                    .dims  = facts.shape};
            });
    });
}

} // namespace camel::tensor::ops
