// Copyright (c) the OpenCML Organization
// SPDX-License-Identifier: MIT

#include "camel/graph/nodekind.h"

#include "graph/node_kind_table.h"

#include <iterator>
#include <string>
#include <vector>

namespace camel::graphmod {

using camel::core::type::EnumDecl;
using camel::core::type::EnumType;
using camel::core::type::EnumVariant;
using camel::graph::kStoredKinds;
using camel::graph::StoredKindPair;
using camel::runtime::GCNodeKind;

EnumType *nodeKindType() {
    static EnumType *type = [] {
        EnumDecl *decl = EnumDecl::create("NodeKind", {});
        std::vector<EnumVariant> variants;
        variants.reserve(std::size(kStoredKinds));
        for (const StoredKindPair &pair : kStoredKinds) {
            variants.push_back(EnumVariant{.name = std::string(pair.camelName)});
        }
        decl->define(std::move(variants));
        return decl->prototype();
    }();
    return type;
}

std::optional<uint32_t> nodeKindTag(GCNodeKind kind) {
    switch (kind) {
    case GCNodeKind::Dead:
        return std::nullopt;
    case GCNodeKind::Data:
    case GCNodeKind::Port:
    case GCNodeKind::Bind:
    case GCNodeKind::Pick:
    case GCNodeKind::Call:
    case GCNodeKind::Func:
    case GCNodeKind::Oper:
    case GCNodeKind::Gate:
    case GCNodeKind::Loop:
    case GCNodeKind::Each:
    case GCNodeKind::Join:
        for (uint32_t i = 0; i < std::size(kStoredKinds); ++i) {
            if (kStoredKinds[i].stored == kind) {
                return i;
            }
        }
    }
    return std::nullopt;
}

std::string_view nodeKindName(uint32_t tag) {
    return tag < std::size(kStoredKinds) ? kStoredKinds[tag].camelName : std::string_view{};
}

} // namespace camel::graphmod