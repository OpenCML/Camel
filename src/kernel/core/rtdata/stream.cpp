// Copyright (c) the OpenCML Organization
// SPDX-License-Identifier: MIT

#include "camel/core/rtdata/stream.h"

#include "camel/core/mm.h"

#include <ostream>

Stream *Stream::createSequence(
    rtdata::Object *source, const type::Type *sourceType, const type::Type *elemType, size_t count,
    camel::core::mm::IAllocator &allocator) {
    if (source == nullptr) {
        throw std::bad_alloc();
    }
    void *mem = allocator.alloc(sizeof(Stream), alignof(Stream));
    if (!mem) {
        throw std::bad_alloc();
    }
    Stream *stream        = new (mem) Stream(Form::Sequence);
    stream->sequence_     = source;
    stream->sequenceType_ = sourceType;
    stream->elemType_     = elemType;
    stream->count_        = count;
    // The stream holds the sequence: the barrier is what tells a moving collector that a heap
    // object's slot now names an object that was already there.
    camel::core::mm::writeBarrier(stream, sourceType, source, sourceType);
    return stream;
}

Stream *Stream::createRegion(
    const camel::runtime::Program *program, camel::runtime::GraphId graph, uint32_t construct,
    Tuple *captures, const type::TupleType *captureType, camel::core::mm::IAllocator &allocator) {
    void *mem = allocator.alloc(sizeof(Stream), alignof(Stream));
    if (!mem) {
        throw std::bad_alloc();
    }
    Stream *stream       = new (mem) Stream(Form::Region);
    stream->program_     = program;
    stream->graphId_     = graph;
    stream->construct_   = construct;
    stream->captures_    = captures;
    stream->captureType_ = captureType;
    if (captures != nullptr) {
        camel::core::mm::writeBarrier(stream, captureType, captures, captureType);
    }
    return stream;
}

bool Stream::nextPosition(size_t &index) {
    // One pull of a sequence recipe is one position and one move past it (note 2.2); the elements
    // are already there, so nothing is executed and nothing is allocated.
    if (form_ != Form::Sequence || position_ >= count_) {
        return false;
    }
    index = position_;
    ++position_;
    return true;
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
        // A stream over a sequence is where it is: two of them are the same value when they read
        // the same sequence at the same position. The sequence itself is compared by identity -- an
        // array or a range is one object, and copying one would mean copying every element into a
        // second recipe, which is exactly what this form exists to avoid.
        return sequence_ == streamOther->sequence_ && count_ == streamOther->count_ &&
               position_ == streamOther->position_;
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
    Stream *copy        = new (mem) Stream(form_);
    copy->sequenceType_ = sequenceType_;
    copy->elemType_     = elemType_;
    copy->count_        = count_;
    copy->position_     = position_;
    copy->program_      = program_;
    copy->graphId_      = graphId_;
    copy->construct_    = construct_;
    copy->captureType_  = captureType_;
    copy->sequence_     = sequence_;
    copy->captures_     = captures_;
    if (sequence_ != nullptr) {
        camel::core::mm::writeBarrier(copy, type, sequence_, sequenceType_);
    }
    if (captures_ != nullptr) {
        camel::core::mm::writeBarrier(copy, type, captures_, captureType_);
    }
    (void)deep;
    return reinterpret_cast<rtdata::Object *>(copy);
}

void Stream::print(std::ostream &os, const type::Type *type) const {
    (void)type;
    if (form_ == Form::Sequence) {
        os << "stream over a sequence of " << count_ << " element(s), at " << position_;
        return;
    }
    os << "stream recipe of graph " << camel::runtime::toValue(graphId_) << ", construct "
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
    // The program is a non-owning reference and lives as long as the streams made in it: a stream
    // the collector reaches after the program was freed is dead and names nothing.
}