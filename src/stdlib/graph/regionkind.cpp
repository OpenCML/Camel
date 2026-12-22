// Copyright (c) the OpenCML Organization
// SPDX-License-Identifier: MIT

#include "regionkind.h"

#include <iterator>

namespace camel::graphmod {

using camel::core::type::EnumDecl;
using camel::core::type::EnumType;
using camel::core::type::EnumVariant;
using camel::runtime::GCRegionKind;

namespace {

constexpr std::pair<GCRegionKind, const char *> kRegionKinds[] = {
    {GCRegionKind::Root, "Root"},
    {GCRegionKind::Arm, "Arm"},
    {GCRegionKind::LoopCond, "LoopCond"},
    {GCRegionKind::LoopBody, "LoopBody"},
    {GCRegionKind::LoopFilter, "LoopFilter"},
    {GCRegionKind::EachBody, "EachBody"},
    {GCRegionKind::EachCond, "EachCond"},
    {GCRegionKind::EachKey, "EachKey"},
    {GCRegionKind::Inline, "Inline"},
    {GCRegionKind::JoinSegment, "JoinSegment"},
    {GCRegionKind::Block, "Block"},
    {GCRegionKind::Atomic, "Atomic"},
    {GCRegionKind::Dead, "Dead"},
};

} // namespace

EnumType *regionKindType() {
    static EnumType *type = [] {
        EnumDecl *decl = EnumDecl::create("RegionKind", {});
        std::vector<EnumVariant> variants;
        for (const auto &entry : kRegionKinds) {
            variants.push_back(EnumVariant{.name = entry.second});
        }
        decl->define(std::move(variants));
        return decl->prototype();
    }();
    return type;
}

std::optional<uint32_t> regionKindTag(GCRegionKind kind) {
    for (uint32_t i = 0; i < std::size(kRegionKinds); ++i) {
        if (kRegionKinds[i].first == kind) {
            return i;
        }
    }
    return std::nullopt;
}

const char *regionKindName(uint32_t tag) {
    // A tag this table does not have is not a region kind: the enum type and this table are written
    // together, so a caller holding one is a bug of the caller, and it gets a name of no kind
    // rather than the name of a slot past the end.
    return tag < std::size(kRegionKinds) ? kRegionKinds[tag].second : "Region";
}

} // namespace camel::graphmod