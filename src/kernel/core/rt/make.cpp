// Copyright (c) the OpenCML Organization
// SPDX-License-Identifier: MIT

#include "camel/core/rt/make.h"
#include "camel/core/mm.h"

#include <atomic>
#include <map>
#include <mutex>
#include <tuple>
#include <vector>

namespace camel::rt {

namespace {

struct SiteKey {
    std::string_view file;
    std::string_view function;
    uint32_t line = 0;
};

struct SiteKeyLess {
    bool operator()(const SiteKey &a, const SiteKey &b) const noexcept {
        return std::make_tuple(a.file, a.function, a.line) <
               std::make_tuple(b.file, b.function, b.line);
    }
};

struct SiteRegistry {
    std::mutex mutex;
    std::vector<AllocationSite> sites;
    std::map<SiteKey, uint32_t, SiteKeyLess> ids;
};

SiteRegistry &siteRegistry() {
    static auto *value = new SiteRegistry();
    return *value;
}

std::string_view directoryOf(std::string_view file) noexcept {
    if (file.empty()) {
        return "unknown";
    }
    // Keep the repository-relative spelling when the compiler wrote a path through the checkout;
    // the report then groups by the directory a reader can find, not by the build machine's prefix.
    const size_t source   = file.find("src/");
    std::string_view path = source == std::string_view::npos ? file : file.substr(source);
    const size_t slash    = path.find_last_of("/\\");
    return slash == std::string_view::npos ? std::string_view{"unknown"} : path.substr(0, slash);
}

std::atomic<uint32_t> nextThreadId{1};

} // namespace

uint32_t registerAllocationSite(const std::source_location &site) noexcept {
    try {
        SiteRegistry &registry = siteRegistry();
        std::lock_guard<std::mutex> lock(registry.mutex);
        const SiteKey key{site.file_name(), site.function_name(), site.line()};
        const auto found = registry.ids.find(key);
        if (found != registry.ids.end()) {
            return found->second;
        }
        const uint32_t id = static_cast<uint32_t>(registry.sites.size()) + 1;
        registry.sites.push_back(
            AllocationSite{
                .id        = id,
                .file      = key.file,
                .function  = key.function,
                .directory = directoryOf(key.file),
                .line      = key.line});
        registry.ids.emplace(key, id);
        return id;
    } catch (...) {
        return 0;
    }
}

AllocationSite allocationSite(uint32_t id) noexcept {
    if (id == 0) {
        return AllocationSite{.file = "unknown", .directory = "unknown"};
    }
    SiteRegistry &registry = siteRegistry();
    std::lock_guard<std::mutex> lock(registry.mutex);
    if (id > registry.sites.size()) {
        return AllocationSite{.file = "unknown", .directory = "unknown"};
    }
    return registry.sites[static_cast<size_t>(id) - 1];
}

std::string_view allocationSiteFile(uint32_t id) noexcept { return allocationSite(id).file; }

std::string_view allocationSiteDirectory(uint32_t id) noexcept {
    return allocationSite(id).directory;
}

uint32_t allocationSiteLine(uint32_t id) noexcept { return allocationSite(id).line; }

uint32_t currentThreadId() noexcept {
    thread_local const uint32_t id = nextThreadId.fetch_add(1, std::memory_order_relaxed);
    return id;
}

void recordAllocation(
    camel::core::rtdata::Object *object, const std::source_location &site) noexcept {
    if (object == nullptr) {
        return;
    }
    object->recordAllocationSite(registerAllocationSite(site), currentThreadId());
}

namespace detail {

camel::core::mm::IAllocator &valueAllocator() { return camel::core::mm::autoSpace(); }

} // namespace detail

} // namespace camel::rt