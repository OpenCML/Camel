// Copyright (c) the OpenCML Organization
// SPDX-License-Identifier: MIT

/*
 * A Program a holder in C++ keeps, and the root that keeping it takes (`ProgramHold`); the run a
 * holder opens around the slots it reads (`ProgramRunScope`).
 */

#pragma once

namespace camel::core::context {
class Context;
}

namespace camel::runtime {

class Program;

/// A Program a holder in C++ keeps, and the root that keeping it takes.
///
/// The collector reaches a Program through the heap or through a root. A holder in C++ -- a draft
/// group's program, a session's committed program and its working copy, a pass's state -- is
/// neither, so it roots the program through this handle: the constructor pins the program
/// (GCGraphManager::pin, one explicit root of the manager) and the destructor lets go of it. A
/// program the collector does not reach is a program whose graphs it does not trace, and a
/// collection that falls in that window moves the values their static areas hold and leaves the
/// old addresses in the slots: measured under --gc-check poison on the two `modules.nn`
/// large-bytecode cases, a program held only by a C++ member is rc=134, and a
/// `--gc-stress safepoint=1,kind=minor` run without poison segfaults for the same reason.
///
/// This is the way a class member names a Program: `scripts/check-program-holders.mjs` reports
/// every other one (a bare `Program *`, a `shared_ptr<Program>`) unless the member declares at its
/// declaration which of four reasons it cannot or must not pin.
/// the two names it exempts outright.
///
/// Move-only: the root has one owner, and moving the handle moves the root. Pins are counted, so
/// two handles on one program unroot it only when both are gone.
class ProgramHold {
  public:
    ProgramHold() = default;
    /// Roots `program` in `context` until this handle is destroyed or reset. A null program is
    /// allowed -- a holder that has not been given its program yet -- and roots nothing.
    ProgramHold(camel::core::context::Context &context, const Program *program);
    ~ProgramHold();

    ProgramHold(const ProgramHold &)            = delete;
    ProgramHold &operator=(const ProgramHold &) = delete;
    ProgramHold(ProgramHold &&other) noexcept;
    ProgramHold &operator=(ProgramHold &&other) noexcept;

    /// The program, for the holder to use it. pin/unpin name a program by a const pointer and no
    /// Program is const in fact -- the const form is a read-only view of an object the manager
    /// rewrites -- so the handle keeps the object itself, and a holder that reserved the program
    /// builds it through here.
    Program *get() const { return program_; }
    Program &operator*() const { return *program_; }
    Program *operator->() const { return program_; }
    explicit operator bool() const { return program_ != nullptr; }
    /// The program, as a name an argument or a comparison can take. It is the object the handle
    /// roots, so it is alive as long as the handle is -- and no longer: it is not a way to keep
    /// one, which is what the handle is for.
    operator const Program *() const { return program_; }

    /// Unroots the program now; the sweep that follows frees it when nothing else reaches it.
    void reset();

  private:
    camel::core::context::Context *context_ = nullptr;
    Program *program_                       = nullptr;
};

/// A run a **holder in C++** opens for itself: it keeps `program` and the value slots a call
/// hands back while those slots are live in C++, so the program is rooted for the whole window
/// (ProgramHold) and the explicit collection is off for it (the run counter). The collector moves
/// a program's static values when it collects, and a `slot_t` in a C++ local is not a root: it is
/// only valid while a run is open and nothing may collect -- which is why the window belongs to
/// whoever holds the slots, and not to the back end that ran the graph inside it.
class ProgramRunScope {
  public:
    ProgramRunScope(camel::core::context::Context &context, const Program *program);
    ~ProgramRunScope();
    ProgramRunScope(const ProgramRunScope &)            = delete;
    ProgramRunScope &operator=(const ProgramRunScope &) = delete;

  private:
    camel::core::context::Context *context_;
    ProgramHold hold_;
};

} // namespace camel::runtime
