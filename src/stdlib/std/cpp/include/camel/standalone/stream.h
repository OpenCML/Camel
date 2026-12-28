// Copyright (c) the OpenCML Organization
// SPDX-License-Identifier: MIT

/*
 * `T..` in the programs std::cpp writes (docs/design/targets/cpp.cn.md 3 and 5; design
 * principles 5.1 and 5.3).
 *
 * A stream is a value, a recipe, not a handle to a run in progress: it holds one pointer to a
 * counted block that holds the code one consumption runs, and the values that code captured
 * (the values of the place it was written at, the loop state included). Defining it runs nothing:
 * opening it and pulling from the open is what runs the recipe.
 *
 * `Stream<T>::open()` opens one activity of its own; each activity runs the recipe from its
 * start and keeps its own state, so the same stream consumed twice runs twice and the two runs
 * see nothing of each other. `Activity::next()` answers the next element or nothing once the
 * recipe is spent; a consumer that has seen enough stops calling it and the recipe stops with
 * it (docs/design/streams/streams.cn.md 3). A fault inside the recipe is raised from `next()`,
 * at the place the fault was written.
 */

#pragma once

#include "camel/rt.h"

#include "camel/standalone/opt.h"

#include <cstddef>
#include <type_traits>
#include <utility>

namespace camel::standalone {

using namespace camel::rt;

/// `T..`: the recipe, and the one activity of it a consumer opens.
template <typename T> class Stream {
  public:
    /// One consumption of the stream: a run of its recipe, with the state (cursor) that run
    /// keeps to itself. `next()` answers an element, or nothing when the recipe is spent.
    class Activity {
      public:
        Activity() noexcept = default; // no run yet (`open()` gives one)
        template <typename F> explicit Activity(F code) {
            static_assert(
                std::is_invocable_r_v<Opt<T>, F &>,
                "a stream recipe answers rt::Opt of its element type on every pull");
            rep_ = new Holder<F>{{1, &nextOf<F>, &destroyOf<F>}, std::move(code)};
        }
        Activity(const Activity &other) noexcept : rep_(other.rep_) {
            if (rep_ != nullptr) {
                ++rep_->references;
            }
        }
        Activity(Activity &&other) noexcept : rep_(std::exchange(other.rep_, nullptr)) {}
        Activity &operator=(Activity other) noexcept {
            std::swap(rep_, other.rep_);
            return *this;
        }
        ~Activity() {
            if (rep_ != nullptr && --rep_->references == 0) {
                rep_->destroy(rep_);
            }
        }

        /// The next element, or null (nothing further) once the recipe is spent.
        Opt<T> next() {
            if (rep_ == nullptr) {
                return Opt<T>();
            }
            return rep_->next(rep_);
        }
        bool isNull() const noexcept { return rep_ == nullptr; }

      private:
        struct Rep {
            std::size_t references;
            Opt<T> (*next)(Rep *);
            void (*destroy)(Rep *);
        };
        template <typename F> struct Holder : Rep {
            F code;
        };
        template <typename F> static Opt<T> nextOf(Rep *rep) {
            return static_cast<Holder<F> *>(rep)->code();
        }
        template <typename F> static void destroyOf(Rep *rep) {
            delete static_cast<Holder<F> *>(rep);
        }
        Rep *rep_ = nullptr;
    };

    Stream() noexcept = default; // null: no recipe (the empty `Opt` of a value never made)
    /// A recipe running `code()` on each pull; the code is copied into the recipe, so every
    /// activity opened from it starts from the values the recipe holds.
    template <typename F> explicit Stream(F code) {
        rep_ = new Recipe<F>{{1, &openOf<F>, &destroyOf<F>}, std::move(code)};
    }
    Stream(const Stream &other) noexcept : rep_(other.rep_) {
        if (rep_ != nullptr) {
            ++rep_->references;
        }
    }
    Stream(Stream &&other) noexcept : rep_(std::exchange(other.rep_, nullptr)) {}
    Stream &operator=(Stream other) noexcept {
        std::swap(rep_, other.rep_);
        return *this;
    }
    ~Stream() {
        if (rep_ != nullptr && --rep_->references == 0) {
            rep_->destroy(rep_);
        }
    }

    /// A new consumption of the recipe: its own activity, from the first element.
    Activity open() const {
        if (rep_ == nullptr) {
            return Activity();
        }
        return rep_->open(rep_);
    }
    bool isNull() const noexcept { return rep_ == nullptr; }

  private:
    struct Rep {
        std::size_t references;
        Activity (*open)(const Rep *);
        void (*destroy)(Rep *);
    };
    template <typename F> struct Recipe : Rep {
        F code;
    };
    template <typename F> static Activity openOf(const Rep *rep) {
        return Activity(static_cast<const Recipe<F> *>(rep)->code);
    }
    template <typename F> static void destroyOf(Rep *rep) { delete static_cast<Recipe<F> *>(rep); }
    Rep *rep_ = nullptr;
};

/// An array as the stream of its elements, in order (`:std/op/stream`, `->stream`): the recipe
/// is the sequence itself, and a pull is the next position. Each activity walks the whole
/// sequence from the start.
template <typename T> Stream<T> streamOf(Array<T> items) {
    return Stream<T>([items = std::move(items), next = std::size_t{0}]() mutable -> Opt<T> {
        if (next >= items.size()) {
            return Opt<T>();
        }
        return Opt<T>(items[next++]);
    });
}

/// A stream in the text of a value that holds one. A program here cannot print a stream: the
/// interpreter's text names the run (a sequence's count, or the graph and construct of a recipe),
/// and a recipe value holds neither, so printing a value with a stream in it is refused at
/// translation (docs/design/targets/cpp.cn.md 3). The printer of a struct whose type holds a
/// stream is still written of every field; this overload is what such a field's call is written
/// against, and no translated program reads its text.
template <typename T> inline void appendText(std::string &out, const Stream<T> &) {
    out += "stream";
}

} // namespace camel::standalone
