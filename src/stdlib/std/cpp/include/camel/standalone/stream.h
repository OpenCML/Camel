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
 *
 * The terminal a stream ends with is a value of the type the stream's type states
 * (docs/reference/streams.cn.md 3.7): a LOOP's last state, an EACH's space terminal, the empty
 * tuple for a stream over an array. The recipe leaves it in an `Ending` beside the place its
 * pull answers, and the activity the pull belongs to holds it: a consumer reads it after the
 * last `next()` answered nothing, `Activity::terminal()`, and the ending record `rt::ending`
 * reads it with the number of elements that consumption delivered (`:std/op/ending`). The value
 * is type-erased: the element type is the stream's template argument and the terminal type is
 * the flow's declared state, which the one `T..` spelling does not carry beside the element.
 */

#pragma once

#include "camel/rt.h"

#include "camel/standalone/opt.h"

#include <cstddef>
#include <cstdint>
#include <cstdlib>
#include <type_traits>
#include <utility>

namespace camel::standalone {

using namespace camel::rt;

/// The terminal a stream ends with: one value of the type the stream's type states, handed from
/// the recipe that produced the run to the consumer that read it to its end. A null `Ending` is
/// the absent terminal: a stream whose type states an empty terminal (`()`) ends with `()`
/// whether or not its producer wrote one, and a reader of such a stream takes `V{}`.
class Ending {
  public:
    Ending() noexcept = default; // absent
    /// `value` as the terminal a stream ends with. The reader takes it as the type its stream's
    /// type states; the translation matches the two, so a read of another type is a program the
    /// translation never wrote.
    template <typename V> static Ending of(V value) {
        Ending out;
        out.rep_ = new Holder<V>{{1, tagOf<V>(), &destroyOf<V>}, std::move(value)};
        return out;
    }
    Ending(const Ending &other) noexcept : rep_(other.rep_) {
        if (rep_ != nullptr) {
            ++rep_->references;
        }
    }
    Ending(Ending &&other) noexcept : rep_(std::exchange(other.rep_, nullptr)) {}
    Ending &operator=(Ending other) noexcept {
        std::swap(rep_, other.rep_);
        return *this;
    }
    ~Ending() {
        if (rep_ != nullptr && --rep_->references == 0) {
            rep_->destroy(rep_);
        }
    }

    /// Whether the producer ended with a terminal.
    bool has() const noexcept { return rep_ != nullptr; }
    /// The terminal, as the type the stream's type states. An absent terminal reads as `V{}`,
    /// which is the empty tuple of a stream whose type states none; a terminal of another type
    /// is a fault of the translation and not of the run.
    template <typename V> V take() const {
        if (rep_ == nullptr) {
            return V{};
        }
        if (rep_->tag != tagOf<V>()) {
            std::abort();
        }
        return static_cast<const Holder<V> *>(rep_)->value;
    }

  private:
    struct Rep {
        std::size_t references;
        const void *tag;
        void (*destroy)(Rep *);
    };
    template <typename V> struct Holder : Rep {
        V value;
    };
    template <typename V> static const void *tagOf() {
        static const char tag = 0;
        return &tag;
    }
    template <typename V> static void destroyOf(Rep *rep) { delete static_cast<Holder<V> *>(rep); }
    Rep *rep_ = nullptr;
};

/// `T..`: the recipe, and the one activity of it a consumer opens.
template <typename T> class Stream {
  public:
    /// One consumption of the stream: a run of its recipe, with the state (cursor) that run
    /// keeps to itself. `next()` answers an element, or nothing when the recipe is spent; the
    /// terminal the run ended with is `terminal()`. A recipe is `Opt<T>(Ending &)`: every pull
    /// gets the place the terminal is left in when the run ends, and a run that handed out its
    /// last element leaves it there before the pull that answers nothing.
    class Activity {
      public:
        Activity() noexcept = default; // no run yet (`open()` gives one)
        template <typename F> explicit Activity(F code) {
            static_assert(
                std::is_invocable_r_v<Opt<T>, F &, Ending &>,
                "a stream recipe answers rt::Opt of its element type on every pull, and takes "
                "the ending to leave its terminal in");
            rep_ = new Holder<F>(std::move(code));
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
        /// The terminal the run ended with, read once `next()` answered null. Null when the run
        /// has not ended, or ended with none (a stream whose type states an empty terminal).
        const Ending &terminal() const noexcept {
            static const Ending none;
            return rep_ != nullptr ? rep_->ending : none;
        }

      private:
        struct Rep {
            std::size_t references;
            Opt<T> (*next)(Rep *);
            void (*destroy)(Rep *);
            Ending ending; // the terminal the recipe left where its run ended
        };
        template <typename F> struct Holder : Rep {
            F code;
            explicit Holder(F c)
                : Rep{1, &nextOf<F>, &destroyOf<F>, Ending{}}, code(std::move(c)) {}
        };
        template <typename F> static Opt<T> nextOf(Rep *rep) {
            Holder<F> *holder = static_cast<Holder<F> *>(rep);
            return holder->code(holder->ending);
        }
        template <typename F> static void destroyOf(Rep *rep) {
            delete static_cast<Holder<F> *>(rep);
        }
        Rep *rep_ = nullptr;
    };

    Stream() noexcept = default; // null: no recipe (the empty `Opt` of a value never made)
    /// A recipe running `code(ending)` on each pull; the code is copied into the recipe, so every
    /// activity opened from it starts from the values the recipe holds.
    template <typename F> explicit Stream(F code) {
        static_assert(
            std::is_invocable_r_v<Opt<T>, F &, Ending &>,
            "a stream recipe answers rt::Opt of its element type on every pull, and takes the "
            "ending to leave its terminal in");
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
/// sequence from the start. A stream over an array states the empty terminal, and this recipe
/// leaves none: its ending reads `()`.
template <typename T> Stream<T> streamOf(Array<T> items) {
    return Stream<T>([items = std::move(items), next = std::size_t{0}](Ending &) mutable -> Opt<T> {
        if (next >= items.size()) {
            return Opt<T>();
        }
        return Opt<T>(items[next++]);
    });
}

/// The ending of a stream (`:std/op/ending`, the terminal read a state name after a
/// stream-delivering repetition is written as): one consumption drained to its end, answering the
/// record `(terminal, rounds)` -- the terminal the stream ends with and the number of elements
/// this consumption delivered (`docs/reference/streams.cn.md` 3.7; loop_frame.h,
/// endedWithRepetition). A stream whose type states an empty terminal ends with `()`, whether or
/// not its producer left one (`emptyWhenAbsent`, the translation's answer for that type); one
/// whose type states a terminal and ends without it is a fault at `site`, as the interpreter's
/// ending reader faults.
template <typename Record, typename Terminal, typename T>
Record ending(const Stream<T> &stream, const Site &site, bool emptyWhenAbsent) {
    typename Stream<T>::Activity activity = stream.open();
    std::int64_t rounds                   = 0;
    for (Opt<T> item = activity.next(); item.hasValue(); item = activity.next()) {
        ++rounds;
    }
    if (activity.terminal().has()) {
        return Record{activity.terminal().template take<Terminal>(), rounds};
    }
    if (!emptyWhenAbsent) {
        fault(site);
    }
    return Record{Terminal{}, rounds};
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
