// Copyright (c) the OpenCML Organization
// SPDX-License-Identifier: MIT

/*
 * `test::short_record`: makes the checked build write the record of a block's length short by
 * `short_by` bytes, so the release of the first value in such a block stops on the comparison
 * against the length its kind derives. It exists for the plan entries that assert that stop, and
 * only a checked build has the switch and the comparison
 * (`camel/core/mm/alloc/free_list.h`).
 */

#include "camel/passes/test/short_record.h"

#include "camel/core/mm/alloc/free_list.h"
#include "camel/execute/pass/registration.h"

#include <cstddef>
#include <cstdint>
#include <memory>
#include <ostream>
#include <vector>

using camel::core::context::context_ptr_t;

#ifndef NDEBUG

namespace {

constexpr int64_t kDefaultShortBy = 1;

/// The pass that sets the checked build's test switch. The switch is one value for the process
/// and this pass is the only thing that sets it.
class ShortRecordTestPass final : public GraphIRPass {
  public:
    ShortRecordTestPass(const context_ptr_t &ctx, int64_t shortBy)
        : GraphIRPass(ctx), shortBy_(shortBy) {}

    const Function *apply(const camel::runtime::Program *program, std::ostream &) override {
        camel::core::mm::setShortRecordBytesForTest(static_cast<size_t>(shortBy_));
        return passResultFunction(program);
    }

  private:
    int64_t shortBy_;
};

} // namespace

CAMEL_PASS_KERNEL(
    shortRecordKernel, kShortRecordTestPass,
    [](const context_ptr_t &ctx, const PassArgs &args) -> std::unique_ptr<GraphIRPass> {
        return std::make_unique<ShortRecordTestPass>(ctx, args.getInt("short_by"));
    },
    std::vector<PassParam>{
        {"short_by", PassParamType::Int, kDefaultShortBy,
         "How many bytes the record is written short by", false},
    });

#endif