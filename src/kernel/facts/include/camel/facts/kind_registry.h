// Copyright (c) the OpenCML Organization
// SPDX-License-Identifier: MIT

/*
 * The one directory of fact-kind keys shared by the runtime fact store (`camel/runtime/facts.h`)
 * and the fact framework (`camel/facts/facts.h`).
 *
 * Two registries numbering and naming their kinds apart would hand out the same id for different
 * keys and the same key for different kinds. Registration goes through this directory: a key names
 * one kind across both, and every kind of either store has a process-wide id. Each store keeps its
 * own record of a kind -- the two `KindInfo` types describe different stores -- and this directory
 * keeps only the key, the owning store and the record's index there.
 *
 * A store enumerates its own kinds: `registeredKinds` of either store lists only the ids its
 * records answer for. `findKind` reads the shared key table and answers any key, whichever store
 * registered it; `kindLibraryOf` answers which store that is. `kindInfo` reads the record of the
 * calling store; an id of the other store has no record of that type and is refused.
 */

#pragma once

#include <cstddef>
#include <cstdint>
#include <deque>
#include <format>
#include <mutex>
#include <optional>
#include <shared_mutex>
#include <stdexcept>
#include <string>
#include <string_view>
#include <unordered_map>
#include <vector>

namespace camel::fact_detail {

using KindId                    = std::uint32_t;
inline constexpr KindId kNoKind = UINT32_MAX;

enum class KindLibrary : std::uint8_t { Runtime = 0, Facts = 1 };

struct KindRecord {
    std::string key;
    KindLibrary library;
    std::size_t localIndex;
};

struct KindDirectory {
    std::shared_mutex mutex;
    std::deque<KindRecord> records; // index is the process-wide KindId
    std::unordered_map<std::string, KindId> byKey;
};

/// The process-wide directory (kind_registry.cpp).
KindDirectory &kindDirectory();

/// The store that registered `key`, empty when neither store did.
std::optional<KindLibrary> kindLibraryOf(std::string_view key);

/// Registers `info` in the calling store's `kinds` under the shared key directory and returns its
/// process-wide id. A key already registered by the other store is refused; a key registered by
/// this store must name the same kind (version, value type, class and scope).
template <typename Info>
KindId registerKindIn(KindLibrary library, std::deque<Info> &kinds, Info info) {
    KindDirectory &directory = kindDirectory();
    std::unique_lock lock(directory.mutex);
    if (auto it = directory.byKey.find(info.key); it != directory.byKey.end()) {
        const KindRecord &known = directory.records[it->second];
        if (known.library != library) {
            throw std::invalid_argument(
                std::format(
                    "fact kind '{}': the key is already registered by the other fact store",
                    info.key));
        }
        const Info &before = kinds[known.localIndex];
        if (before.version != info.version || before.payload != info.payload ||
            before.cls != info.cls || before.scope != info.scope) {
            throw std::invalid_argument(
                std::format(
                    "fact kind '{}': registered before as another kind (version, value type, class "
                    "or scope)",
                    info.key));
        }
        return it->second;
    }
    const KindId id              = static_cast<KindId>(directory.records.size());
    const std::size_t localIndex = kinds.size();
    directory.byKey.emplace(info.key, id);
    directory.records.push_back({info.key, library, localIndex});
    kinds.push_back(std::move(info));
    return id;
}

/// The id of `key` in either store, kNoKind when neither registered it.
template <typename Info> KindId findKindIn(const std::deque<Info> &, std::string_view key) {
    KindDirectory &directory = kindDirectory();
    std::shared_lock lock(directory.mutex);
    const auto it = directory.byKey.find(std::string(key));
    return it == directory.byKey.end() ? kNoKind : it->second;
}

/// The record this store keeps for `kind`, in registration order.
template <typename Info>
const Info &kindInfoIn(const std::deque<Info> &kinds, KindId kind, KindLibrary library) {
    KindDirectory &directory = kindDirectory();
    std::shared_lock lock(directory.mutex);
    if (kind >= directory.records.size()) {
        throw std::out_of_range(std::format("no fact kind has the id {}", kind));
    }
    const KindRecord &record = directory.records[kind];
    if (record.library != library) {
        throw std::out_of_range(std::format("no fact kind of this store has the id {}", kind));
    }
    return kinds[record.localIndex]; // a deque never moves its elements
}

/// The ids this store registered, in registration order.
template <typename Info>
std::vector<KindId> registeredKindsIn(const std::deque<Info> &, KindLibrary library) {
    KindDirectory &directory = kindDirectory();
    std::shared_lock lock(directory.mutex);
    std::vector<KindId> ids;
    for (KindId id = 0; id < directory.records.size(); ++id) {
        if (directory.records[id].library == library) {
            ids.push_back(id);
        }
    }
    return ids;
}

/// The shared spelling of a read's outcome.
template <typename Status> std::string_view statusNameFor(Status status) {
    switch (status) {
    case Status::Absent:
        return "absent";
    case Status::Valid:
        return "valid";
    case Status::Revalidated:
        return "revalidated";
    case Status::Stale:
        return "stale";
    }
    return "?";
}

} // namespace camel::fact_detail