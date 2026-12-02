// Copyright (c) the OpenCML Organization
// SPDX-License-Identifier: MIT

#pragma once

/// A long native kernel, announced to the runtime.
///
/// A cooperative stop-the-world collection runs only while no other thread is inside a GC region.
/// Regions are leaf work, so a thread normally never holds one for long -- but a kernel that
/// sorts a hundred thousand elements, merges two of them, or walks a device buffer does hold one
/// for milliseconds, and for as long as it holds it nothing can be collected: the collector waits,
/// gives up, and the heap grows uncollected. Saying so around the kernel lets the scheduler leave
/// the region for it and re-enter it after, so a worker in a long kernel is not what stops the
/// world.
///
/// This is not `BlockingWaitScope` (mm/blocking.h) under another name, and the difference is the
/// contract the kernel takes on. A wait does not touch the heap, so it can leave the region and
/// re-enter it and see nothing changed. A kernel does touch the heap, and a collection that runs
/// while it is outside moves the objects in it, so the kernel promises:
///
///   * it reads and writes only the bytes of `mm::Block`s (pure data the type system proved holds
///     no reference to a Camel object, and that the block space never moves), and it allocates
///     nothing while it is outside;
///   * every Camel object it held across the scope is rooted (`mm::RootHandle`) and re-read from
///     its handle after the scope, so a moved object is not used through a stale address; an
///     object whose bytes are inline in it (an array smaller than `kInlineBlockBytes`) moves with
///     its bytes and is not a kernel this scope may cover -- the kernel keeps that case inside.
///
/// The scheduler of the running program registers the hooks (`setNativeKernelHooks`) and says
/// which calls are allowed to take them (`NativeKernelPermission`, from the operator's own
/// declaration: `sem::OperatorSemantics::outsideRegionKernel`). A kernel is written as
///
///     mm::NativeKernelScope outside;   // one scope per kernel, after the roots are taken
///
/// and costs one relaxed load and no call when no hooks are registered, no permission was given,
/// or the kernel decided the values it was handed do not qualify (every other back end, every
/// serial run, and every operator whose declaration does not claim the fact).
namespace camel::core::mm {

using NativeKernelEnter = void (*)();
using NativeKernelLeave = void (*)();

/// Registers the pair, or clears it with two nulls. One process-level pair: the runtime has one
/// scheduler per process at a time.
void setNativeKernelHooks(NativeKernelEnter enter, NativeKernelLeave leave);

/// Says whether a kernel running on this thread may take it out of the region. The scheduler sets
/// it for the length of one call, from the operator's declaration; it is thread-local, so a worker
/// that runs another operator in between does not inherit it.
void permitNativeKernelEscape(bool permitted);
bool escapePermitted();

/// Takes this thread out of its region, or returns false when it may not (no permission, no
/// hooks): a kernel asks before it does the work, because it must not start a computation whose
/// objects it cannot keep alive. The pair `enterNativeKernel` / `leaveNativeKernel` nests: the
/// hooks see one leave and one re-entry per nesting level and put the depth back exactly.
bool enterNativeKernel();
void leaveNativeKernel();

/// The permission for one call, from the declaration of the operator about to run: the scheduler
/// writes it before the call and restores it after, including when the call throws. Nesting keeps
/// the outer permission.
struct NativeKernelPermission {
    explicit NativeKernelPermission(bool permitted = false) : previous_(escapePermitted()) {
        if (permitted && !previous_) {
            permitNativeKernelEscape(true);
        }
    }
    ~NativeKernelPermission() {
        if (previous_ != escapePermitted()) {
            permitNativeKernelEscape(previous_);
        }
    }
    NativeKernelPermission(const NativeKernelPermission &)            = delete;
    NativeKernelPermission &operator=(const NativeKernelPermission &) = delete;

  private:
    bool previous_ = false;
};

/// The pair around one kernel, entered only when `enterNativeKernel` took the thread out.
/// Destroying a scope that did not enter calls nothing: the flag is what keeps the two sides
/// paired when the kernel turned the escape down.
struct NativeKernelScope {
    NativeKernelScope() { outside_ = enterNativeKernel(); }
    ~NativeKernelScope() {
        if (outside_) {
            leaveNativeKernel();
        }
    }
    NativeKernelScope(const NativeKernelScope &)            = delete;
    NativeKernelScope &operator=(const NativeKernelScope &) = delete;

  private:
    bool outside_ = false;
};

} // namespace camel::core::mm