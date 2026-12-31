// Copyright (c) the OpenCML Organization
// SPDX-License-Identifier: MIT

#pragma once

#include "tuple.h"

#include "camel/core/rt/make.h"
#include "camel/core/slot.h"

#include <cstddef>
#include <cstdint>
#include <new>
#include <source_location>

namespace camel::runtime {
class Program;
/// GraphId is the kernel's identity of a graph, and this file names one without knowing how it
/// is defined: an opaque declaration of an enum with a fixed underlying type is complete, so a
/// member of that type is a member like any other, and the runtime layer stays the layer that
/// owns the identity. 	oValue and 	oText need the definition, so only a source that prints
/// one includes the header.
enum class GraphId : uint32_t;
} // namespace camel::runtime

namespace rtdata = camel::core::rtdata;
namespace type   = camel::core::type;

/// What one pull from a queue-backed stream answers: an element, the end once the producer has
/// closed the queue, or Pending while the queue is open and empty. A queue form exists for the
/// substreams a keyed EACH hands to one group's body: the group's router fills them as source
/// elements arrive, and the body's own pull waits for more instead of reading them as ended.
enum class StreamQueueAnswer : uint8_t { Element = 0, End = 1, Pending = 2 };

/// The producer side of a queue-backed stream recipe. The stream value holds only this interface,
/// so it stays a recipe: what has been read belongs to the consumption, and the elements belong to
/// whoever fills the queue.
class StreamQueue {
  public:
    virtual ~StreamQueue() = default;
    /// Each consumption has its own cursor: a stream fans out, so several consumers of the same
    /// substream (the pattern's names are projections of one whole-element substream) each see
    /// every element from the start.
    virtual StreamQueueAnswer pull(std::size_t &cursor, slot_t &element) = 0;
};

/**
 * The value is the recipe and nothing else (internal/work/release-0-3-0/streams-core-spec.cn.md,
 * line 7): one consumption of it is an *activation*, a run of that recipe, and an activation
 * belongs to the place that pulls it (same spec, D6) and is opened and closed where a back end
 * keeps one (stream_runtime, std/exec). So nothing of a run in progress is kept in this value:
 * copying a value copies the recipe and nothing that has started, and each consumer that drives the
 * same value drives its own activation (docs/design/streams, section 3).
 *
 * The runtime value of `T..`: a *recipe*, an unexecuted computation, the way a function value is
 * (design principles 5.3, "effect belongs to a computation not yet executed"). Defining a stream
 * executes nothing; it copies the values the recipe holds.
 *
 * Two forms are the value's own (docs/design/streams, section 2), and the difference is what the
 * recipe holds, not what a consumer does with it:
 *
 *   * `Sequence` -- the value an array or a range has where a stream is expected (note 1.4): the
 *     recipe is the sequence itself, and one pull is a position that moves past one element.
 * Nothing else is kept: the elements already exist.
 *   * `Region` -- a producer's recipe: the graph and its version, which construct of the plan
 *     produces it (the whole graph, or one `LOOP`/`EACH` whose exit is a stream), the program, and
 *     the values captured out of the construct's body. A pull resumes the producer
 * (docs/design/streams, section 6), which is the backend's work; this form is declared here so
 * the value has one shape and the region producer does not need a second object when the backends
 * can suspend.
 *
 * A native source (a clock, a file read line by line) is not a third form: it is written as a
 * generator and is a `Region`, so a consumer reads the same thing from every producer.
 *
 * A stream value is a recipe and is consumed as many times as a program consumes it: each
 * consumption is an activity that keeps its own state (design principles 5.3, "consuming it twice
 * runs it twice"; the linear-consumption check was removed for this reason). A stream value still
 * cannot be an element of an array, a map or a set -- the type system refuses that (StreamType,
 * `SemanticDiag::StreamInContainer`) -- but the reason is the value's type, not a rule that a
 * value may be read once: a value in a container would share one recipe between many readers,
 * which is what consumers of a sequence-valued recipe must not do.
 */
class Stream : public rtdata::Object {
  public:
    Stream(const Stream &)            = delete;
    Stream &operator=(const Stream &) = delete;

    enum class Form : uint8_t {
        /// An array or a range in a stream position: the elements already exist, and a pull moves
        /// the position.
        Sequence = 0,
        /// A producer's recipe: a graph and a construct in its plan, with the values captured from
        /// outside the construct.
        Region = 1,
        /// A join's recipe: a graph and a JOIN in its plan, with the values captured from outside
        /// its segments. It is a producer too, but its segments are not a repetition and the plan
        /// names it in the join table.
        Join = 2,
        /// The recipe a fault boundary hands on for a stream body: the child's elements, boxed
        /// into the fallible element type when the body's element is not already fallible, and a
        /// fault of the child turned into an error element at the position it was raised.
        Try = 3,
        /// The recipe a fault boundary hands on when its body faulted before it handed a stream
        /// over: one failed element, then the end.
        Failed = 4,
        /// A queue a keyed EACH's router fills for one group: one element per pull while one is
        /// queued, Pending while the queue is still open and empty, End after it is closed and
        /// drained. The recipe holds the queue; the elements are the router's, not the value's.
        Queue = 5,
    };

    /// A stream over the sequence `source`, which is an array or a range of `count` elements laid
    /// out as `sourceType` and whose elements are `elemType`. The stream holds `source`; it does
    /// not copy it. The factory entry with the caller's site.
    static Stream *createSequenceAt(
        const std::source_location &site, rtdata::Object *source, const type::Type *sourceType,
        const type::Type *elemType, size_t count, camel::core::mm::IAllocator &allocator);
    static Stream *createSequence(
        rtdata::Object *source, const type::Type *sourceType, const type::Type *elemType,
        size_t count, camel::core::mm::IAllocator &allocator,
        const std::source_location &site = std::source_location::current());

    /// A recipe for the producer `construct` of the graph `graph` in its version `program`, holding
    /// the values captured out of the construct's body as the tuple `captures` of the layout
    /// `captureType`. The values were already computed; nothing here executes `graph`. The recipe
    /// holds its own reference to `captures` (as it does to a sequence's source), so the caller
    /// keeps the maker's own count and gives it back; the recipe gives its reference back when it
    /// is released. The factory entry with the caller's site.
    static Stream *createRegionAt(
        const std::source_location &site, const camel::runtime::Program *program,
        camel::runtime::GraphId graph, uint32_t construct, Tuple *captures,
        const type::TupleType *captureType, camel::core::mm::IAllocator &allocator);
    static Stream *createRegion(
        const camel::runtime::Program *program, camel::runtime::GraphId graph, uint32_t construct,
        Tuple *captures, const type::TupleType *captureType, camel::core::mm::IAllocator &allocator,
        const std::source_location &site = std::source_location::current());

    /// A recipe for the join `construct` of the graph `graph` in its version `program`; the
    /// values captured out of its segments are the tuple `captures` of `captureType`. The recipe
    /// holds its own reference to `captures`, as `createRegion` does; the factory entry with the
    /// caller's site.
    static Stream *createJoinAt(
        const std::source_location &site, const camel::runtime::Program *program,
        camel::runtime::GraphId graph, uint32_t construct, Tuple *captures,
        const type::TupleType *captureType, camel::core::mm::IAllocator &allocator);
    static Stream *createJoin(
        const camel::runtime::Program *program, camel::runtime::GraphId graph, uint32_t construct,
        Tuple *captures, const type::TupleType *captureType, camel::core::mm::IAllocator &allocator,
        const std::source_location &site = std::source_location::current());

    /// A recipe for a fault boundary over a stream body: `child` is the body's recipe, `elemType`
    /// is the target stream's element type (the fallible form of the body's element), and
    /// `boxesNormals` says whether the child's elements are plain values to be boxed as success.
    /// The factory entry with the caller's site.
    static Stream *createTryAt(
        const std::source_location &site, Stream *child, const type::Type *elemType,
        bool boxesNormals, camel::core::mm::IAllocator &allocator);
    static Stream *createTry(
        Stream *child, const type::Type *elemType, bool boxesNormals,
        camel::core::mm::IAllocator &allocator,
        const std::source_location &site = std::source_location::current());

    /// The recipe a fault boundary hands on when the body faulted before producing a stream:
    /// `errorElement` is one failed element of `elemType`, and the consumption yields it once.
    /// The factory entry with the caller's site.
    static Stream *createFailedAt(
        const std::source_location &site, slot_t errorElement, const type::Type *elemType,
        camel::core::mm::IAllocator &allocator);
    static Stream *createFailed(
        slot_t errorElement, const type::Type *elemType, camel::core::mm::IAllocator &allocator,
        const std::source_location &site = std::source_location::current());

    /// A recipe over a queue the router of a keyed EACH fills for one group. The queue outlives
    /// every consumption of this recipe; the recipe holds no elements and executes nothing.
    static Stream *createQueueAt(
        const std::source_location &site, StreamQueue *queue, const type::Type *elemType,
        camel::core::mm::IAllocator &allocator);
    static Stream *createQueue(
        StreamQueue *queue, const type::Type *elemType, camel::core::mm::IAllocator &allocator,
        const std::source_location &site = std::source_location::current());

    Form form() const { return form_; }
    bool isSequence() const { return form_ == Form::Sequence; }
    bool isRegion() const { return form_ == Form::Region; }
    bool isJoin() const { return form_ == Form::Join; }
    bool isTry() const { return form_ == Form::Try; }
    bool isFailed() const { return form_ == Form::Failed; }
    bool isQueue() const { return form_ == Form::Queue; }

    /// The body of a `Try` recipe. Null on every other form.
    Stream *child() const { return child_; }
    /// Whether a `Try` recipe boxes its child's plain elements into its fallible element type.
    bool boxesNormals() const { return boxesNormals_; }
    /// The one failed element a `Failed` recipe hands out. The null slot on every other form.
    slot_t failedElement() const { return error_; }
    /// The queue a `Queue` recipe reads from. Null on every other form.
    StreamQueue *queue() const { return queue_; }

    /// The sequence a `Sequence` recipe holds, and its layout. Null on a `Region` recipe, which
    /// holds a graph instead of data.
    rtdata::Object *sequence() const { return sequence_; }
    const type::Type *sequenceType() const { return sequenceType_; }
    /// The type of one element of the stream.
    const type::Type *elemType() const { return elemType_; }

    /// How many elements the sequence has. A `Region` recipe answers 0 and is not counted: its
    /// end is the producer's, not a length. Where a consumption has read up to belongs to that
    /// consumption, not to this value: the value is the recipe, and a copy of it starts nothing
    /// (design principles 5.3, "consuming a stream twice runs it twice"). The position is kept by
    /// the activity that reads (stream_runtime, `SequenceActivity`), so two consumers of one value
    /// each read it from the beginning.
    size_t count() const { return count_; }

    /// The graph a `Region` recipe produces from, its version, the construct in its plan, and the
    /// values it captured. All empty on a `Sequence` recipe. The program the recipe names is the
    /// stream's own: the stream pins it as an explicit root and traces it in `updateRefs`, so the
    /// recipe names the code it runs for as long as the recipe is a value.
    const camel::runtime::Program *program() const { return program_; }
    camel::runtime::GraphId graphId() const { return graphId_; }
    uint32_t construct() const { return construct_; }
    Tuple *captures() { return captures_; }
    const Tuple *captures() const { return captures_; }
    const type::TupleType *captureType() const { return captureType_; }

    virtual bool
    equals(const rtdata::Object *other, const type::Type *type, bool deep = false) const override;
    virtual rtdata::Object *clone(
        camel::core::mm::IAllocator &allocator, const type::Type *type,
        bool deep = false) const override;
    virtual void print(std::ostream &os, const type::Type *type) const override;
    virtual void
    updateRefs(const rtdata::Object::RefRelocator &relocate, const type::Type *type) override;
    /// Gives back the explicit root the stream took on the program its recipe names
    /// (`ProgramGraphHold::unpinHolder`). The collector calls this once for a swept stream and a
    /// release that reaches zero once for the last holder; the flag `finalizeOnce` keeps the two
    /// from giving the same root back twice.
    void finalize() noexcept override;
    void releaseReferences(rtdata::ReleaseQueue *queue) noexcept override;

  private:
    explicit Stream(
        Form form,
        camel::core::rtdata::MemorySource source = camel::core::rtdata::MemorySource::Counted)
        : Object(
              camel::core::rtdata::ValueKind::Stream, static_cast<uint32_t>(sizeof(Stream)),
              source),
          form_(form) {}

    Form form_;
    // `Sequence`: the sequence and its layout. The stream does not own a copy of it; it holds it.
    rtdata::Object *sequence_       = nullptr;
    const type::Type *sequenceType_ = nullptr;
    const type::Type *elemType_     = nullptr;
    size_t count_                   = 0;
    // `Region`: the recipe. The stream pins the program its recipe names as an explicit root when
    // it is made (`ProgramGraphHold::pinHolder`) and traces it in `updateRefs`: in count mode the
    // root is what keeps the program alive, and under the collector the slot names it. The captures
    // are traced too. program-holder-exempt: heap-self-tracking -- Stream is a heap object, and its
    // updateRefs relocates the recipe's program and writes the slot back (stream.cpp); the stream
    // pins that program as an explicit root when it is made and lets go in `finalize`.
    const camel::runtime::Program *program_ = nullptr;
    camel::runtime::GraphId graphId_        = {};
    uint32_t construct_                 = 0;
    Tuple *captures_                    = nullptr;
    const type::TupleType *captureType_ = nullptr;
    // `Try`: the body's recipe and whether its plain elements are boxed. `Failed`: the failed
    // element it yields once. Both are traced by `updateRefs`; `elemType_` is the target stream's
    // element type (the fallible form) on both.
    Stream *child_     = nullptr;
    bool boxesNormals_ = false;
    slot_t error_      = NullSlot;
    // `Queue`: the router's queue for one group's substream. The queue is not a GC object; the
    // router that owns it traces its elements while the keyed EACH runs.
    StreamQueue *queue_ = nullptr;
};
