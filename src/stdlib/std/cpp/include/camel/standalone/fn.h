// Copyright (c) the OpenCML Organization
// SPDX-License-Identifier: MIT

/*
 * Function values and `var` cells in the programs std::cpp writes
 * (docs/design/cpp-standalone/README.cn.md, 4 and 5.3).
 *
 * A function value is "a graph and the values it captured" (design principles 2.1).
 * Fn<R(A...)> is one pointer to a counted block that holds the code to run and the captured
 * values; calling it passes the count of open calls first, as every generated function takes
 * it. A function constant without captures is a block too (made once where it is used).
 *
 * A Cell<T> is a `var` variable that leaves the function that declares it (a closure captures
 * it, or it is passed as a `var` argument): every holder reads and writes the same value
 * (design principles 3.5: a capture of a variable is a reference). A variable that does not
 * leave its function is a plain C++ local and needs none of this. A cell that holds a closure
 * that holds the cell is a cycle the count never frees (design principles 10.5 allows a back
 * end not to collect it).
 */

#pragma once

#include "camel/rt/core.h"

#include <cstddef>
#include <functional>
#include <new>
#include <optional>
#include <type_traits>
#include <utility>

namespace camel::standalone {

using namespace camel::rt;

/// One step of a tail call: either the value an activation gives back already, or the next
/// activation to run. Statements that tail-call a function return one of these instead of calling
/// it, and `tailRun` keeps taking the next activation in a loop, so a chain of tail calls uses no
/// more stack than its first call. A function value's code has the same shape; `Fn::operator()`
/// drains it, and `Fn::tail` hands one step back to the caller.
template <typename R> class TailBox {
  public:
    using Thunk = std::function<TailBox<R>()>;

    TailBox(R value) : value_(std::move(value)) {}
    explicit TailBox(Thunk next) : next_(std::move(next)) {}

    bool hasValue() const noexcept { return value_.has_value(); }
    R take() { return std::move(*value_); }
    Thunk takeNext() { return std::move(next_); }

  private:
    std::optional<R> value_;
    Thunk next_;
};

template <> class TailBox<void> {
  public:
    using Thunk = std::function<TailBox<void>()>;

    TailBox() = default;
    explicit TailBox(Thunk next) : next_(std::move(next)) {}

    bool hasValue() const noexcept { return !next_; }
    void take() {}
    Thunk takeNext() { return std::move(next_); }

  private:
    Thunk next_;
};

template <typename R> TailBox<R> tailValue(R value) { return TailBox<R>(std::move(value)); }
inline TailBox<void> tailValue() { return TailBox<void>(); }

template <typename R, typename F> TailBox<R> tailCall(F &&next) {
    return TailBox<R>(typename TailBox<R>::Thunk(std::forward<F>(next)));
}

template <typename R> R tailRun(TailBox<R> box) {
    while (!box.hasValue()) {
        box = box.takeNext()();
    }
    return box.take();
}
inline void tailRun(TailBox<void> box) {
    while (!box.hasValue()) {
        box = box.takeNext()();
    }
}

template <typename Signature> class Fn;

template <typename R, typename... A> class Fn<R(A...)> {
  public:
    Fn() noexcept = default;

    /// A function value running `code(depth, args...)`; `text` is what printing it writes, the
    /// value's signature (`(x: int) => int pure`), which the emitter spells from the type -- the
    /// interpreter writes the same text for the same value. `opensBoundary` says that the graph
    /// this value runs turns faults into errors: a tail call through such a value is an ordinary
    /// counted call (its own activation opens the boundary) and the caller checks it before
    /// handing the call to the trampoline.
    template <typename F> Fn(const char *text, F code, bool opensBoundary = false) {
        auto *holder =
            new Holder<F>{{1, &invoke<F>, &destroy<F>, text, opensBoundary}, std::move(code)};
        rep_ = holder;
    }

    Fn(const Fn &other) noexcept : rep_(other.rep_) {
        if (rep_ != nullptr) {
            ++rep_->references;
        }
    }
    Fn(Fn &&other) noexcept : rep_(std::exchange(other.rep_, nullptr)) {}
    Fn &operator=(Fn other) noexcept {
        std::swap(rep_, other.rep_);
        return *this;
    }
    ~Fn() {
        if (rep_ != nullptr && --rep_->references == 0) {
            rep_->destroy(rep_);
        }
    }

    /// The call: `depth` is the count of open calls the callee runs at. The code gives back a step;
    /// this drains its tail chain before the caller sees the value.
    R operator()(Depth depth, A... args) const {
        return tailRun(rep_->invoke(rep_, depth, std::move(args)...));
    }
    /// One step of the call, for a tail position: the caller hands the step to its own trampoline.
    TailBox<R> tail(Depth depth, A... args) const {
        return rep_->invoke(rep_, depth, std::move(args)...);
    }
    bool opensBoundary() const noexcept { return rep_ != nullptr && rep_->opensBoundary; }

    const char *text() const noexcept { return rep_ != nullptr ? rep_->text : "null"; }
    bool isNull() const noexcept { return rep_ == nullptr; }

  private:
    struct Rep {
        std::size_t references;
        TailBox<R> (*invoke)(Rep *, Depth, A...);
        void (*destroy)(Rep *);
        const char *text;
        bool opensBoundary;
    };
    template <typename F> struct Holder : Rep {
        F code;
    };
    template <typename F> static TailBox<R> invoke(Rep *rep, Depth depth, A... args) {
        return static_cast<Holder<F> *>(rep)->code(depth, std::move(args)...);
    }
    template <typename F> static void destroy(Rep *rep) { delete static_cast<Holder<F> *>(rep); }

    Rep *rep_ = nullptr;
};

template <typename T> class Cell {
  public:
    Cell() = default; // only to be assigned
    explicit Cell(T value) : rep_(new Rep{1, std::move(value)}) {}
    Cell(const Cell &other) noexcept : rep_(other.rep_) {
        if (rep_ != nullptr) {
            ++rep_->references;
        }
    }
    Cell(Cell &&other) noexcept : rep_(std::exchange(other.rep_, nullptr)) {}
    Cell &operator=(Cell other) noexcept {
        std::swap(rep_, other.rep_);
        return *this;
    }
    ~Cell() {
        if (rep_ != nullptr && --rep_->references == 0) {
            delete rep_;
        }
    }

    /// The value the cell holds.
    const T &get() const noexcept { return rep_->value; }
    /// An assignment (`:op/assn`): stores `value` and gives it.
    const T &set(T value) const {
        rep_->value = std::move(value);
        return rep_->value;
    }
    /// The value, moved out for an assignment that computes the new value from it and then
    /// stores it with set() (`acc = acc->append<v>`, the in-place form of `append`): an array
    /// the cell held alone is then grown in place. Nothing reads the cell between take() and
    /// set().
    T take() const noexcept { return std::move(rep_->value); }

  private:
    struct Rep {
        std::size_t references;
        T value;
    };
    Rep *rep_ = nullptr;
};

} // namespace camel::standalone
