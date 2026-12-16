// Copyright (c) the OpenCML Organization
// SPDX-License-Identifier: MIT

#include "camel/graph/stored_kind_name.h"

#include "graph/node_kind_table.h"

namespace camel::graph {

std::string_view kindName(NodeKind kind) noexcept {
    for (const StoredKindPair &pair : kStoredKinds) {
        if (pair.view == kind) {
            return pair.word;
        }
    }
    return {};
}

std::string_view liveKindName(camel::runtime::GCNodeKind kind) noexcept {
    for (const StoredKindPair &pair : kStoredKinds) {
        if (pair.stored == kind) {
            return pair.word;
        }
    }
    return {};
}

} // namespace camel::graph