// Copyright (c) the OpenCML Organization
// SPDX-License-Identifier: MIT

#pragma once

#include "sched.h"

class RuntimeGraphSchedulePass : public GraphSchedulePass {
  public:
    RuntimeGraphSchedulePass(const camel::core::context::context_ptr_t &ctx)
        : GraphSchedulePass(ctx) {};
    ~RuntimeGraphSchedulePass() override = default;

    /// The clock mode the pass factory read from its `clock` parameter. A pass opens its run with
    /// `camel::execute::ClockRunScope(context_->arrivalTable(), virtualClock())`; nested back ends
    /// on the same context inherit the outer mode.
    void setVirtualClock(bool virtualClock) { virtualClock_ = virtualClock; }
    bool virtualClock() const { return virtualClock_; }

  private:
    bool virtualClock_ = false;
};
