// Copyright (c) the OpenCML Organization
// SPDX-License-Identifier: MIT

#include "operators.h"
#include "camel/core/context/context_fwd.h"
#include "camel/core/error/runtime.h"
#include "camel/core/mm.h"
#include "camel/core/operator.h"
#include <format>

#include <chrono>
#include <condition_variable>
#include <cstdint>
#include <fstream>
#include <mutex>
#include <string>

#if defined(_WIN32)
// `windows.h` first: `tlhelp32.h` uses HANDLE, BOOL, DWORD and SIZE_T without declaring them, and
// no header this file includes before it reaches windows.h.
#include <windows.h>
#include <tlhelp32.h>
#elif defined(__APPLE__)
#include <mach/mach.h>
#endif

using namespace camel::core::error;
using namespace camel::core::context;
using namespace camel::core::rtdata;

namespace {

// One meeting point for the whole process.
struct Rendezvous {
    std::mutex mutex;
    std::condition_variable met;
    int64_t waiting   = 0; // calls blocked right now
    uint64_t round    = 0; // bumped every time a group forms
    int64_t lastGroup = 0; // size of the group formed last
};

Rendezvous &rendezvous() {
    static Rendezvous instance;
    return instance;
}

} // namespace

// An ordinary array whose metadata can be observed on any host. Its test-owned backing
// allocation is labelled CUDA; host operators must diagnose it without reading the payload.
static slot_t deviceArray(ArgsView &, ArgsView &, Context &) {
    using namespace camel::core;
    static Int64 values[] = {17, 29};
    const int64_t shape[] = {2};
    auto *block = mm::Block::adoptExternal(values, sizeof(values), {}, {array::kDLCUDA, 7});
    try {
        auto *result = Array::wrap(
            mm::autoSpace(),
            type::ArrayType::create(type::Type::Int64()),
            shape,
            block);
        block->release();
        return toSlot(result);
    } catch (...) {
        block->release();
        throw;
    }
}

// The CPU time this process has used, in seconds: what its threads spent running, not the time
// that passed. A wait the runtime holds adds almost nothing here while the wall clock goes by,
// and a wait the program spins through adds all of it, so a test tells the two apart with this
// reading.
slot_t __test_support_cpu_seconds__(ArgsView &with, ArgsView &norm, Context &ctx) {
#if defined(_WIN32)
    FILETIME creation{};
    FILETIME exit{};
    FILETIME kernel{};
    FILETIME user{};
    if (!GetProcessTimes(GetCurrentProcess(), &creation, &exit, &kernel, &user)) {
        throwRuntimeFault(
            RuntimeDiag::RuntimeError,
            "<cpu_seconds> the process's CPU time could not be read");
    }
    const auto secondsOf = [](const FILETIME &time) {
        ULARGE_INTEGER ticks;
        ticks.LowPart  = time.dwLowDateTime;
        ticks.HighPart = time.dwHighDateTime;
        return static_cast<double>(ticks.QuadPart) * 1.0e-7; // the unit is 100 ns
    };
    return toSlot(secondsOf(kernel) + secondsOf(user));
#else
    timespec cpu{};
    if (clock_gettime(CLOCK_PROCESS_CPUTIME_ID, &cpu) != 0) {
        throwRuntimeFault(
            RuntimeDiag::RuntimeError,
            "<cpu_seconds> the process's CPU time could not be read");
    }
    return toSlot(static_cast<double>(cpu.tv_sec) + static_cast<double>(cpu.tv_nsec) * 1.0e-9);
#endif
}

std::unordered_map<std::string, operator_t> getTestSupportOpsMap() {
    return {
        {"cpu_seconds", __test_support_cpu_seconds__},
        {"device_array", deviceArray},
        {"rendezvous", __test_support_rendezvous__},
        {"thread_count", __test_support_thread_count__},
        {"with_probe", __test_support_with_probe__},
        {"with_probe_array", __test_support_with_probe_array__},
        {"arity_two", __test_support_arity_two__},
        {"op/impl_ordinary_add_l", __test_support_add__},
        {"op/impl_agreement_add_l", __test_support_add__},
        {"op/impl_differential_add_l", __test_support_add__},
        {"op/impl_generic_add_l", __test_support_add__},
        {"op/impl_kernel_arms_add_i", __test_support_add__},
        {"op/impl_kernel_arms_sub_i", __test_support_sub__},
        {"op/impl_disagreement_sub_l", __test_support_sub_wrong__},
        {"op/impl_disagreement_compile_sub_l", __test_support_sub__},
        {"op/held_graphs_add_l", __test_support_add__},
        {"op/opt_keeps_body_div_d", __test_support_div__},
        {"op/impl_body_within_div_d", __test_support_div__},
        {"op/impl_grad_body_library_div_d", __test_support_div__},
        {"op/impl_grad_body_div_d", __test_support_div__},
        {"op/impl_grad_body_ambiguous_div_d", __test_support_div__},
        {"op/tag_below_sub_l", __test_support_sub__},
        {"op/tag_below_add_l", __test_support_add__},
        {"op/tag_above_sub_l", __test_support_sub__},
        {"op/tag_above_add_l", __test_support_add__},
        {"op/nondeterministic_sub_l", __test_support_sub__},
        {"op/when_arms_disjoint_add_l", __test_support_add__},
        {"op/when_arms_disjoint_sub_i", __test_support_sub__},
        {"op/impl_generic_fixed_add_l", __test_support_add__},
        {"op/at_add_l", __test_support_add__},
        {"op/at_private_add_l", __test_support_add__},
        {"op/impl_pass_optimizer_add_l", __test_support_add__},
        {"op/impl_kernel_arms_agreement_add_i", __test_support_add__},
        {"op/impl_kernel_arms_plain_sub_l", __test_support_sub__},
        // The kernel beside a same-named Camel body (the overload-set fixture): the C++ `add`,
        // so a call that takes the declaration answers 42 where the body answers `body text`.
        {"op/overload_set_add_l", __test_support_add__},
    };
}

// The calls that wait here leave together once as many of them have arrived as the caller asked
// for, and each of them is told how many met. The wait is bounded by the timeout, in seconds.
slot_t __test_support_rendezvous__(ArgsView &with, ArgsView &norm, Context &ctx) {
    const Int64 parties         = norm.get<Int64>(0);
    const double timeoutSeconds = norm.get<double>(1);
    if (parties < 1 || timeoutSeconds < 0) {
        throwRuntimeFault(
            RuntimeDiag::InvalidArgument,
            "test_support.rendezvous",
            std::format(
                "the number of parties is {} and the timeout is {} seconds; parties must be at "
                "least 1 and the timeout must not be negative",
                parties,
                timeoutSeconds));
    }

    Rendezvous &point = rendezvous();
    std::unique_lock lock(point.mutex);
    ++point.waiting;
    if (point.waiting >= parties) {
        // This call completes a group: everyone waiting leaves with it.
        const int64_t group = point.waiting;
        point.lastGroup     = group;
        point.waiting       = 0;
        ++point.round;
        point.met.notify_all();
        return toSlot(static_cast<Int64>(group));
    }

    const uint64_t round = point.round;
    const bool met       = point.met.wait_for(lock, std::chrono::duration<double>(timeoutSeconds), [&] {
        return point.round != round;
    });
    if (met) {
        return toSlot(static_cast<Int64>(point.lastGroup));
    }
    // Timed out: report who was waiting with this call, and stop waiting.
    const int64_t together = point.waiting;
    --point.waiting;
    return toSlot(static_cast<Int64>(together));
}

// The threads this run owns, the caller included: the count `/proc/self/status` reports as
// `Threads:`, not the process's CPU count. A test that reads it pins how many threads a run
// creates, which is how a second worker pool is detected without timing anything.
//
// Windows' own thread pool is not one of the run's threads: ntdll starts those workers for work
// the operating system queues (an ordinary console program carries them too) and no setting of
// the run, `-t` included, says how many there are. A thread the run starts runs in the C
// runtime's start routine instead, so the threads whose start address lies in ntdll are left out
// and everything the run asked for is counted. A start address that cannot be read leaves the
// thread counted: a thread counted that the run does not own is the reading this probe exists to
// fail on, not one to hide.
slot_t __test_support_thread_count__(ArgsView &with, ArgsView &norm, Context &ctx) {
#if defined(_WIN32)
    const DWORD pid = GetCurrentProcessId();
    HANDLE snapshot = CreateToolhelp32Snapshot(TH32CS_SNAPTHREAD, 0);
    if (snapshot == INVALID_HANDLE_VALUE) {
        throwRuntimeFault(RuntimeDiag::RuntimeError, "<thread_count> failed");
    }
    HMODULE ntdll = GetModuleHandleW(L"ntdll.dll");
    using QueryStartAddress = LONG(__stdcall *)(void *, int, void *, unsigned long, unsigned long *);
    const auto startAddress = ntdll == nullptr
                                ? nullptr
                                : reinterpret_cast<QueryStartAddress>(
                                      GetProcAddress(ntdll, "NtQueryInformationThread"));
    // ThreadQuerySetWin32StartAddress: the address the thread was started at.
    constexpr int threadQuerySetWin32StartAddress = 9;
    THREADENTRY32 entry;
    entry.dwSize = sizeof(entry);
    Int64 count  = 0;
    if (Thread32First(snapshot, &entry)) {
        do {
            if (entry.th32OwnerProcessID != pid) {
                continue;
            }
            bool inThreadPool = false;
            HANDLE thread     = startAddress == nullptr
                                    ? nullptr
                                    : OpenThread(THREAD_QUERY_INFORMATION, FALSE, entry.th32ThreadID);
            if (thread != nullptr) {
                void *start = nullptr;
                const LONG status =
                    startAddress(thread, threadQuerySetWin32StartAddress, &start, sizeof(start), nullptr);
                CloseHandle(thread);
                HMODULE owner = nullptr;
                inThreadPool =
                    status == 0 && start != nullptr &&
                    GetModuleHandleExW(
                        GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS |
                            GET_MODULE_HANDLE_EX_FLAG_UNCHANGED_REFCOUNT,
                        reinterpret_cast<LPCWSTR>(start),
                        &owner) != 0 &&
                    owner == ntdll;
            }
            if (!inThreadPool) {
                ++count;
            }
        } while (Thread32Next(snapshot, &entry));
    }
    CloseHandle(snapshot);
    return toSlot(count);
#elif defined(__APPLE__)
    thread_act_array_t threads = nullptr;
    mach_msg_type_number_t count = 0;
    if (task_threads(mach_task_self(), &threads, &count) != KERN_SUCCESS) {
        throwRuntimeFault(RuntimeDiag::RuntimeError, "<thread_count> failed");
    }
    for (mach_msg_type_number_t i = 0; i < count; ++i) {
        mach_port_deallocate(mach_task_self(), threads[i]);
    }
    vm_deallocate(
        mach_task_self(), reinterpret_cast<vm_address_t>(threads), count * sizeof(thread_act_t));
    return toSlot(static_cast<Int64>(count));
#else
    std::ifstream status("/proc/self/status");
    std::string line;
    while (std::getline(status, line)) {
        if (line.compare(0, 8, "Threads:") == 0) {
            return toSlot(static_cast<Int64>(std::stoll(line.substr(8))));
        }
    }
    throwRuntimeFault(RuntimeDiag::RuntimeError, "<thread_count> failed");
#endif
}

// `base * 10000 + step * 100 + mode`: the three `with` values the call ended with.
slot_t __test_support_with_probe__(ArgsView &with, ArgsView &, Context &) {
    return toSlot(
        with.get<Int64>(0) * 10000 + with.get<Int64>(1) * 100 + with.get<Int64>(2));
}

// The same number, plus the length of the array: which of the two declarations answered.
slot_t __test_support_with_probe_array__(ArgsView &with, ArgsView &norm, Context &) {
    return toSlot(
        with.get<Int64>(0) * 10000 + with.get<Int64>(1) * 100 + with.get<Int64>(2) +
        static_cast<Int64>(norm.arrayValue(0)->size()));
}

// `tag * 10 + length of the axes`: the two-argument declaration of the same name.
slot_t __test_support_arity_two__(ArgsView &with, ArgsView &, Context &) {
    return toSlot(with.get<Int64>(0) * 10 + static_cast<Int64>(with.arrayValue(1)->size()));
}

// One add under the three operator names the #impl fixtures register: the tests pin that a direct
// call of an #impl function is one call of its kernel operator, so what the kernel computes is the
// sum of its two ordinary arguments at whichever type the call was instantiated with.
slot_t __test_support_add__(ArgsView &, ArgsView &norm, Context &) {
    switch (norm.code(0)) {
    case camel::core::type::TypeCode::Int32:
        return toSlot(norm.get<Int32>(0) + norm.get<Int32>(1));
    case camel::core::type::TypeCode::Float32:
        return toSlot(norm.get<Float32>(0) + norm.get<Float32>(1));
    case camel::core::type::TypeCode::Float64:
        return toSlot(norm.get<Float64>(0) + norm.get<Float64>(1));
    default:
        return toSlot(norm.get<Int64>(0) + norm.get<Int64>(1));
    }
}
// The subtract the fixtures register.
slot_t __test_support_sub__(ArgsView &, ArgsView &norm, Context &) {
    switch (norm.code(0)) {
    case camel::core::type::TypeCode::Int32:
        return toSlot(norm.get<Int32>(0) - norm.get<Int32>(1));
    case camel::core::type::TypeCode::Float32:
        return toSlot(norm.get<Float32>(0) - norm.get<Float32>(1));
    case camel::core::type::TypeCode::Float64:
        return toSlot(norm.get<Float64>(0) - norm.get<Float64>(1));
    default:
        return toSlot(norm.get<Int64>(0) - norm.get<Int64>(1));
    }
}

// Deliberately one more than the difference: impl.disagreement pins that the kernel and the body
// are allowed to disagree, and the test reads which of the two answers it got.
slot_t __test_support_sub_wrong__(ArgsView &, ArgsView &norm, Context &) {
    switch (norm.code(0)) {
    case camel::core::type::TypeCode::Int32:
        return toSlot(norm.get<Int32>(0) - norm.get<Int32>(1) + 1);
    case camel::core::type::TypeCode::Float32:
        return toSlot(norm.get<Float32>(0) - norm.get<Float32>(1) + 1.0f);
    case camel::core::type::TypeCode::Float64:
        return toSlot(norm.get<Float64>(0) - norm.get<Float64>(1) + 1.0);
    default:
        return toSlot(norm.get<Int64>(0) - norm.get<Int64>(1) + 1);
    }
}
// The divide the gradient fixtures register: the body those fixtures differentiate.
slot_t __test_support_div__(ArgsView &, ArgsView &norm, Context &) {
    switch (norm.code(0)) {
    case camel::core::type::TypeCode::Int32:
        return toSlot(norm.get<Int32>(0) / norm.get<Int32>(1));
    case camel::core::type::TypeCode::Float32:
        return toSlot(norm.get<Float32>(0) / norm.get<Float32>(1));
    case camel::core::type::TypeCode::Float64:
        return toSlot(norm.get<Float64>(0) / norm.get<Float64>(1));
    default:
        return toSlot(norm.get<Int64>(0) / norm.get<Int64>(1));
    }
}
