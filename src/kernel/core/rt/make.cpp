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

namespace {

struct AllocationReadingState {
    std::atomic<uint64_t> countedAllocations{0};
    std::atomic<uint64_t> countedBytes{0};
    std::atomic<uint64_t> countedLive{0};
    std::atomic<uint64_t> regionObjects{0};
    std::atomic<uint64_t> regionObjectBytes{0};
    std::atomic<uint64_t> regionBlocks{0};
    std::atomic<uint64_t> regionBlockBytes{0};
    std::atomic<uint64_t> regionLiveObjects{0};
    std::atomic<uint64_t> regionLiveBytes{0};
};

AllocationReadingState &allocationReadingsState() {
    static auto *state = new AllocationReadingState();
    return *state;
}

} // namespace

void noteCountedValueAllocation(size_t bytes) noexcept {
    AllocationReadingState &state = allocationReadingsState();
    state.countedAllocations.fetch_add(1, std::memory_order_relaxed);
    state.countedBytes.fetch_add(bytes, std::memory_order_relaxed);
    state.countedLive.fetch_add(1, std::memory_order_relaxed);
}

void noteCountedValueRelease() noexcept {
    allocationReadingsState().countedLive.fetch_sub(1, std::memory_order_relaxed);
}

void noteRegionBlockAllocation(size_t bytes) noexcept {
    AllocationReadingState &state = allocationReadingsState();
    state.regionBlocks.fetch_add(1, std::memory_order_relaxed);
    state.regionBlockBytes.fetch_add(bytes, std::memory_order_relaxed);
}

void noteRegionObjectAllocation(size_t bytes) noexcept {
    AllocationReadingState &state = allocationReadingsState();
    state.regionObjects.fetch_add(1, std::memory_order_relaxed);
    state.regionObjectBytes.fetch_add(bytes, std::memory_order_relaxed);
    state.regionLiveObjects.fetch_add(1, std::memory_order_relaxed);
    state.regionLiveBytes.fetch_add(bytes, std::memory_order_relaxed);
}

void noteRegionObjectsReleased(size_t objects, size_t bytes) noexcept {
    AllocationReadingState &state = allocationReadingsState();
    state.regionLiveObjects.fetch_sub(objects, std::memory_order_relaxed);
    state.regionLiveBytes.fetch_sub(bytes, std::memory_order_relaxed);
}

void printAllocationReadings(std::FILE *out) noexcept {
    if (out == nullptr) {
        return;
    }
    AllocationReadingState &state = allocationReadingsState();
    std::fprintf(
        out,
        "camel-alloc: counted_allocs=%llu counted_bytes=%llu live=%llu "
        "region_objects=%llu region_object_bytes=%llu region_blocks=%llu "
        "region_block_bytes=%llu region_live=%llu\n",
        static_cast<unsigned long long>(state.countedAllocations.load(std::memory_order_relaxed)),
        static_cast<unsigned long long>(state.countedBytes.load(std::memory_order_relaxed)),
        static_cast<unsigned long long>(state.countedLive.load(std::memory_order_relaxed)),
        static_cast<unsigned long long>(state.regionObjects.load(std::memory_order_relaxed)),
        static_cast<unsigned long long>(state.regionObjectBytes.load(std::memory_order_relaxed)),
        static_cast<unsigned long long>(state.regionBlocks.load(std::memory_order_relaxed)),
        static_cast<unsigned long long>(state.regionBlockBytes.load(std::memory_order_relaxed)),
        static_cast<unsigned long long>(state.regionLiveObjects.load(std::memory_order_relaxed)));
    std::fflush(out);
}

camel::core::mm::IAllocator &valueAllocator() { return camel::core::mm::autoSpace(); }

} // namespace detail

} // namespace camel::rt