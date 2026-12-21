// Copyright (c) the OpenCML Organization
// SPDX-License-Identifier: MIT

// The hand-written program a generated program resembles: only the public runtime facade, the
// static kernel archive, Count mode before any space is made, handles and a region. The allocation
// readings macro prints the exit line; a normal build runs the same program without it.

#include "camel/rt.h"

#include "region_parent.h"

#include <cstdio>

using Object = camel::core::rtdata::Object;

namespace {

const camel::core::type::StructType *miniPairType() {
    static const camel::core::type::StructType *value = [] {
        camel::core::type::StructTypeFactory factory;
        factory.add("x", camel::core::type::Type::Int64());
        factory.add("s", camel::core::type::Type::String());
        return factory.build();
    }();
    return value;
}

const camel::core::type::StructType *miniOuterType() {
    static const camel::core::type::StructType *value = [] {
        camel::core::type::StructTypeFactory factory;
        factory.add("inner", const_cast<camel::core::type::StructType *>(miniPairType()));
        factory.add("n", camel::core::type::Type::Int64());
        return factory.build();
    }();
    return value;
}

} // namespace

struct MiniPair {
    int64_t x;
    camel::rt::heap::Str s;
};

struct MiniOuter {
    MiniPair inner;
    int64_t n;
};

namespace camel::rt::heap {

template <>
camel::core::rtdata::Object *
box<MiniPair>(const MiniPair &value, camel::core::mm::IAllocator &allocator) {
    Struct *record = Struct::createAt(std::source_location::current(), 2, allocator);
    record->setType(miniPairType());
    record->data()[0] = camel::core::rtdata::toSlot(value.x);
    Object *text      = value.s.object();
    if (text != nullptr) {
        text->retainCount();
    }
    record->data()[1] = camel::core::rtdata::toSlot(text);
    return record;
}

template <>
camel::core::rtdata::Object *
box<MiniOuter>(const MiniOuter &value, camel::core::mm::IAllocator &allocator) {
    Struct *record = Struct::createAt(std::source_location::current(), 2, allocator);
    record->setType(miniOuterType());
    record->data()[0] = camel::core::rtdata::toSlot(box<MiniPair>(value.inner));
    record->data()[1] = camel::core::rtdata::toSlot(value.n);
    return record;
}

} // namespace camel::rt::heap

int main() {
    camel::core::mm::selectCollectorMode(camel::core::mm::CollectorMode::Count);
    return camel::rt::run(1000, [] {
        using namespace camel::rt::heap;

        const camel::rt::Site site{};
        Region region;
        bool ok = true;
        {
            Str a      = Str::make(region, "region ");
            Str b      = Str::make(region, "text");
            Str joined = Str::concat(region, a, b);
            ok = ok && a.get() != nullptr && b.get() != nullptr && joined.get() != nullptr;

            camel::rt::heap::Array<int64_t> values =
                camel::rt::heap::Array<int64_t>::make(region, 3);
            camel::rt::heap::Array<int64_t> changed = set(values, 1, int64_t{42}, site);
            ok = ok && at(changed, 1, site) == 42;

            MiniOuter outer{MiniPair{9, Str()}, 3};
            Object *outerBox = box<MiniOuter>(region, outer);
            Object *child    = static_cast<Struct *>(outerBox) == nullptr
                                   ? nullptr
                                   : camel::core::rtdata::fromSlot<Object *>(
                                         static_cast<Struct *>(outerBox)->data()[0]);
            ok = ok && outerBox != nullptr && outerBox->isRegionObject() && outerBox->count() == 0 &&
                 child != nullptr && child->count() == 1 && !child->isRegionObject();

            RegionParent *parent = RegionParent::make(region);
            Object *constructorChild = parent == nullptr ? nullptr : parent->child();
            ok = ok && parent != nullptr && parent->isRegionObject() && parent->count() == 0 &&
                 constructorChild != nullptr && constructorChild->count() == 1 &&
                 !constructorChild->isRegionObject() && constructorChild->isCountedAllocation();
        }
        region.reset();

        std::printf("VALUE_HANDLES_MINI %s\n", ok ? "OK" : "FAILED");
        return ok ? 0 : 1;
    });
}