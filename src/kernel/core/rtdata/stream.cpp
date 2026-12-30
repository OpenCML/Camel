// Copyright (c) the OpenCML Organization
// SPDX-License-Identifier: MIT

#include "camel/core/rtdata/stream.h"

#include "camel/core/mm.h"
#include "camel/core/rt/make.h"
#include "camel/core/rtdata/held_program.h"

#include <ostream>

Stream *Stream::createSequenceAt(
    const std::source_location &site, rtdata::Object *source, const type::Type *sourceType,
    const type::Type *elemType, size_t count, camel::core::mm::IAllocator &allocator) {
    if (source == nullptr) {
        throw std::bad_alloc();
    }
    Stream *stream = camel::rt::makeSizedAt<Stream>(
        site,
        sizeof(Stream),
        alignof(Stream),
        [&](void *mem, camel::core::rtdata::MemorySource memorySource) -> Stream * {
            Stream *stream        = new (mem) Stream(Form::Sequence, memorySource);
            stream->sequence_     = source;
            stream->sequenceType_ = sourceType;
            stream->elemType_     = elemType;
            stream->count_        = count;
            return stream;
        },
        allocator);
    // The stream holds the sequence it reads; the sequence outlives the caller's use of it only
    // through this reference, since a stream is a value the frame may keep after the call.
    stream->retainChild(source, sourceType);
    return stream;
}

Stream *Stream::createSequence(
    rtdata::Object *source, const type::Type *sourceType, const type::Type *elemType, size_t count,
    camel::core::mm::IAllocator &allocator, const std::source_location &site) {
    return createSequenceAt(site, source, sourceType, elemType, count, allocator);
}

Stream *Stream::createRegionAt(
    const std::source_location &site, const camel::runtime::Program *program,
    camel::runtime::GraphId graph, uint32_t construct, Tuple *captures,
    const type::TupleType *captureType, camel::core::mm::IAllocator &allocator) {
    return camel::rt::makeSizedAt<Stream>(
        site,
        sizeof(Stream),
        alignof(Stream),
        [&](void *mem, camel::core::rtdata::MemorySource memorySource) -> Stream * {
            Stream *stream       = new (mem) Stream(Form::Region, memorySource);
            stream->program_     = program;
            stream->graphId_     = graph;
            stream->construct_   = construct;
            stream->captures_    = captures;
            stream->captureType_ = captureType;
            // The recipe holds its own reference to the captures it runs with, as it does to a
            // sequence's source and a try's child: the maker keeps its base, and
            // `releaseReferences` gives this one back when the recipe is gone. A recipe copied with
            // `clone` takes its own reference the same way.
            stream->retainChild(captures, captureType);
            // The recipe names the program it runs in: the stream is an explicit root of it while
            // the recipe is a value, and lets go in `finalize`.
            rtdata::pinHeldProgram(program);
            return stream;
        },
        allocator);
}

Stream *Stream::createRegion(
    const camel::runtime::Program *program, camel::runtime::GraphId graph, uint32_t construct,
    Tuple *captures, const type::TupleType *captureType, camel::core::mm::IAllocator &allocator,
    const std::source_location &site) {
    return createRegionAt(site, program, graph, construct, captures, captureType, allocator);
}

Stream *Stream::createJoinAt(
    const std::source_location &site, const camel::runtime::Program *program,
    camel::runtime::GraphId graph, uint32_t construct, Tuple *captures,
    const type::TupleType *captureType, camel::core::mm::IAllocator &allocator) {
    return camel::rt::makeSizedAt<Stream>(
        site,
        sizeof(Stream),
        alignof(Stream),
        [&](void *mem, camel::core::rtdata::MemorySource memorySource) -> Stream * {
            Stream *stream       = new (mem) Stream(Form::Join, memorySource);
            stream->program_     = program;
            stream->graphId_     = graph;
            stream->construct_   = construct;
            stream->captures_    = captures;
            stream->captureType_ = captureType;
            // The recipe holds its own reference to the captures it runs with; see
            // `createRegionAt`.
            stream->retainChild(captures, captureType);
            // The recipe names the program it runs in: the stream is an explicit root of it while
            // the recipe is a value, and lets go in `finalize`.
            rtdata::pinHeldProgram(program);
            return stream;
        },
        allocator);
}

Stream *Stream::createJoin(
    const camel::runtime::Program *program, camel::runtime::GraphId graph, uint32_t construct,
    Tuple *captures, const type::TupleType *captureType, camel::core::mm::IAllocator &allocator,
    const std::source_location &site) {
    return createJoinAt(site, program, graph, construct, captures, captureType, allocator);
}

Stream *Stream::createTryAt(
    const std::source_location &site, Stream *child, const type::Type *elemType, bool boxesNormals,
    camel::core::mm::IAllocator &allocator) {
    if (child == nullptr) {
        throw std::bad_alloc();
    }
    Stream *stream = camel::rt::makeSizedAt<Stream>(
        site,
        sizeof(Stream),
        alignof(Stream),
        [&](void *mem, camel::core::rtdata::MemorySource memorySource) -> Stream * {
            Stream *stream        = new (mem) Stream(Form::Try, memorySource);
            stream->child_        = child;
            stream->elemType_     = elemType;
            stream->boxesNormals_ = boxesNormals;
            return stream;
        },
        allocator);
    // The boundary reads the child's elements, so the child has to live as long as this recipe.
    stream->retainChild(child);
    return stream;
}

Stream *Stream::createTry(
    Stream *child, const type::Type *elemType, bool boxesNormals,
    camel::core::mm::IAllocator &allocator, const std::source_location &site) {
    return createTryAt(site, child, elemType, boxesNormals, allocator);
}

Stream *Stream::createFailedAt(
    const std::source_location &site, slot_t errorElement, const type::Type *elemType,
    camel::core::mm::IAllocator &allocator) {
    return camel::rt::makeSizedAt<Stream>(
        site,
        sizeof(Stream),
        alignof(Stream),
        [&](void *mem, camel::core::rtdata::MemorySource memorySource) -> Stream * {
            Stream *stream    = new (mem) Stream(Form::Failed, memorySource);
            stream->error_    = errorElement;
            stream->elemType_ = elemType;
            return stream;
        },
        allocator);
}

Stream *Stream::createFailed(
    slot_t errorElement, const type::Type *elemType, camel::core::mm::IAllocator &allocator,
    const std::source_location &site) {
    return createFailedAt(site, errorElement, elemType, allocator);
}

Stream *Stream::createQueueAt(
    const std::source_location &site, StreamQueue *queue, const type::Type *elemType,
    camel::core::mm::IAllocator &allocator) {
    if (queue == nullptr) {
        throw std::bad_alloc();
    }
    return camel::rt::makeSizedAt<Stream>(
        site,
        sizeof(Stream),
        alignof(Stream),
        [&](void *mem, camel::core::rtdata::MemorySource memorySource) -> Stream * {
            Stream *stream    = new (mem) Stream(Form::Queue, memorySource);
            stream->queue_    = queue;
            stream->elemType_ = elemType;
            return stream;
        },
        allocator);
}

Stream *Stream::createQueue(
    StreamQueue *queue, const type::Type *elemType, camel::core::mm::IAllocator &allocator,
    const std::source_location &site) {
    return createQueueAt(site, queue, elemType, allocator);
}

bool Stream::equals(const rtdata::Object *other, const type::Type *type, bool deep) const {
    if (this == other) {
        return true;
    }
    if (!isOfSameCls(this, other)) {
        return false;
    }
    const Stream *streamOther = reinterpret_cast<const Stream *>(other);
    if (form_ != streamOther->form_) {
        return false;
    }
    if (form_ == Form::Sequence) {
        // A stream over a sequence is the recipe: two of them are the same value when they read
        // the same sequence. Where a consumption has got to is not a fact of the value, so it is
        // not compared. The sequence itself is compared by identity -- an array or a range is one
        // object, and copying one would mean copying every element into a second recipe, which is
        // exactly what this form exists to avoid.
        return sequence_ == streamOther->sequence_ && count_ == streamOther->count_;
    }
    if (form_ == Form::Try) {
        if (boxesNormals_ != streamOther->boxesNormals_ || elemType_ != streamOther->elemType_) {
            return false;
        }
        if (!child_ || !streamOther->child_) {
            return child_ == streamOther->child_;
        }
        return child_->equals(streamOther->child_, nullptr, deep);
    }
    if (form_ == Form::Failed) {
        return elemType_ == streamOther->elemType_ && error_ == streamOther->error_;
    }
    if (form_ == Form::Queue) {
        return queue_ == streamOther->queue_ && elemType_ == streamOther->elemType_;
    }
    if (program_ != streamOther->program_ || !(graphId_ == streamOther->graphId_) ||
        construct_ != streamOther->construct_) {
        return false;
    }
    if (!captures_ && !streamOther->captures_) {
        return true;
    }
    if (!captures_ || !streamOther->captures_) {
        return false;
    }
    (void)type;
    return captures_->equals(streamOther->captures_, captureType_, deep);
}

rtdata::Object *
Stream::clone(camel::core::mm::IAllocator &allocator, const type::Type *type, bool deep) const {
    void *mem = allocator.alloc(sizeof(Stream), alignof(Stream));
    if (!mem) {
        throw std::bad_alloc();
    }
    const camel::core::rtdata::MemorySource source = camel::rt::memorySourceOf(allocator);
    Stream *copy        = new (mem) Stream(form_, source);
    copy->sequenceType_ = sequenceType_;
    copy->elemType_     = elemType_;
    copy->count_        = count_;
    copy->program_      = program_;
    copy->graphId_      = graphId_;
    copy->construct_    = construct_;
    copy->captureType_  = captureType_;
    copy->sequence_     = sequence_;
    copy->captures_     = captures_;
    copy->child_        = child_;
    copy->boxesNormals_ = boxesNormals_;
    copy->error_        = error_;
    copy->queue_                                   = queue_;
    (void)deep;
    if (allocator.isRegionAllocator()) {
        copy->markRegionObject();
        allocator.noteRegionObject(copy, sizeof(Stream));
    }
    // A copy of a recipe holds the same program, sequence, captures or child; it takes its own root
    // of the program and its own reference to each value, as the recipe itself does: the copy must
    // give back a reference of its own when it is released.
    rtdata::pinHeldProgram(program_);
    if (sequence_ != nullptr) {
        copy->retainChild(sequence_, sequenceType_);
    }
    if (captures_ != nullptr) {
        copy->retainChild(captures_, captureType_);
    }
    if (child_ != nullptr) {
        copy->retainChild(child_);
    }
    return reinterpret_cast<rtdata::Object *>(copy);
}

void Stream::finalize() noexcept {
    // The explicit root a stream took on the program its recipe names ends with the stream: in
    // count mode this is what lets the program go once no other value names it, and under the
    // collector the program was reached through the stream too, so the root ends with the same
    // reach.
    rtdata::unpinHeldProgram(program_);
}

void Stream::releaseReferences(rtdata::ReleaseQueue *queue) noexcept {
    if (sequence_ != nullptr) {
        rtdata::dropCountedReference(sequence_, queue);
    }
    // A region's or join's recipe holds the values the construct read from outside it, and the
    // factory took its own reference to the tuple: the recipe gives that reference back here.
    if (captures_ != nullptr) {
        rtdata::dropCountedReference(captures_, queue);
    }
    if (child_ != nullptr) {
        rtdata::dropCountedReference(child_, queue);
    }
}

void Stream::print(std::ostream &os, const type::Type *type) const {
    (void)type;
    if (form_ == Form::Sequence) {
        os << "stream over a sequence of " << count_ << " element(s)";
        return;
    }
    if (form_ == Form::Try) {
        os << "stream with a fault boundary";
        return;
    }
    if (form_ == Form::Failed) {
        os << "stream that failed before it began";
        return;
    }
    if (form_ == Form::Queue) {
        os << "stream over a group's substream queue";
        return;
    }
    os << "stream recipe of graph " << static_cast<uint32_t>(graphId_) << ", construct "
       << construct_;
}

void Stream::updateRefs(const rtdata::Object::RefRelocator &relocate, const type::Type *type) {
    if (sequence_ != nullptr) {
        relocate(
            sequence_,
            sequenceType_,
            rtdata::RefTraceInfo{
                .owner     = this,
                .ownerType = type,
                .slotType  = sequenceType_,
                .ownerKind = "Stream",
                .slotName  = "sequence",
                .slotIndex = rtdata::RefTraceInfo::npos,
            });
    }
    if (captures_ != nullptr) {
        relocate(
            captures_,
            captureType_,
            rtdata::RefTraceInfo{
                .owner     = this,
                .ownerType = type,
                .slotType  = captureType_,
                .ownerKind = "Stream",
                .slotName  = "captures",
                .slotIndex = rtdata::RefTraceInfo::npos,
            });
    }
    if (child_ != nullptr) {
        Stream *moved = static_cast<Stream *>(relocate(
            child_,
            type,
            rtdata::RefTraceInfo{
                .owner     = this,
                .ownerType = type,
                .slotType  = type,
                .ownerKind = "Stream",
                .slotName  = "child",
                .slotIndex = rtdata::RefTraceInfo::npos,
            }));
        if (moved != child_) {
            child_ = moved;
        }
    }
    if (error_ != NullSlot) {
        rtdata::Object *failed = rtdata::fromSlot<rtdata::Object *>(error_);
        rtdata::Object *original = failed;
        failed                   = relocate(
            failed,
            elemType_,
            rtdata::RefTraceInfo{
                .owner     = this,
                .ownerType = type,
                .slotType  = elemType_,
                .ownerKind = "Stream",
                .slotName  = "failed element",
                .slotIndex = rtdata::RefTraceInfo::npos,
            });
        if (failed != original) {
            error_ = toSlot(failed);
        }
    }
    // The program a region recipe names is a graph-space object like the graphs: the collector
    // marks it through this slot, follows it where the graph space moves it, and the slot is
    // written back here.
    program_ = rtdata::traceHeldProgram(
        program_,
        relocate,
        rtdata::RefTraceInfo{
            .owner     = this,
            .ownerType = type,
            .slotType  = nullptr,
            .ownerKind = "Stream",
            .slotName  = "program",
        });
}