// Copyright (c) the OpenCML Organization
// SPDX-License-Identifier: MIT

#include "camel/facts/kind_registry.h"

namespace camel::fact_detail {

KindDirectory &kindDirectory() {
    static KindDirectory directory;
    return directory;
}

std::optional<KindLibrary> kindLibraryOf(std::string_view key) {
    KindDirectory &directory = kindDirectory();
    std::shared_lock lock(directory.mutex);
    const auto it = directory.byKey.find(std::string(key));
    if (it == directory.byKey.end()) {
        return std::nullopt;
    }
    return directory.records[it->second].library;
}

} // namespace camel::fact_detail