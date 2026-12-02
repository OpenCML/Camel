// Copyright (c) the OpenCML Organization
// SPDX-License-Identifier: MIT

#include "camel/core/mm/native_kernel.h"

#include <atomic>

namespace camel::core::mm {

namespace {

std::atomic<NativeKernelEnter> enterHook{nullptr};
std::atomic<NativeKernelLeave> leaveHook{nullptr};

// One call on one thread: the scheduler writes it before the call and restores it after, so it is
// thread-local rather than shared. A thread that runs no operator keeps it false and every kernel
// it runs stays inside its region.
thread_local bool permitted = false;

} // namespace

void setNativeKernelHooks(NativeKernelEnter enter, NativeKernelLeave leave) {
    // The pair is read and written whole: a scheduler sets it before any worker starts.
    enterHook.store(enter, std::memory_order_release);
    leaveHook.store(leave, std::memory_order_release);
}

void permitNativeKernelEscape(bool allow) { permitted = allow; }

bool escapePermitted() { return permitted; }

bool enterNativeKernel() {
    if (!permitted) {
        return false;
    }
    NativeKernelEnter hook = enterHook.load(std::memory_order_acquire);
    if (hook == nullptr) {
        return false;
    }
    hook();
    return true;
}

void leaveNativeKernel() {
    if (NativeKernelLeave hook = leaveHook.load(std::memory_order_acquire)) {
        hook();
    }
}

} // namespace camel::core::mm