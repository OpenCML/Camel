// Copyright (c) the OpenCML Organization
// SPDX-License-Identifier: MIT

/*
 * What the core asks of the profile session: the hooks its own hot paths call, without the report
 * the session keeps.
 *
 * The core's allocators time the allocations they serve (`AllocationScope`, `noteAllocation`),
 * its array primitives say where a copy came from and whether an update wrote in place
 * (`arrayCopy`, `arrayCountAnswer`), and the runtime asks whether the variant trace is on
 * (`variantTrace`). Each hook is already gone in a Release build and, in a profile build with no
 * session, one flag read (`enabledInline`, `enabled`); the counters behind them and the report
 * that prints them live with the session (`camel/profile/profile.h`).
 *
 * The hooks live in the core because the core calls them: a header or a primitive of the core's
 * that times an allocation or an array copy must not hold the session's report. The session's
 * header includes this one, so a reader of the report still sees every hook.
 */

#pragma once

#include <atomic>
#include <chrono>
#include <cstdint>

#include "camel/core/build_mode.h"

namespace camel::profile {

#ifdef CAMEL_DLL_EXPORTS
namespace detail {
/// The flag enabled() reads. Only the core's own translation units see it: libcamel exports
/// functions, not variables, so a module (and the tool) keeps calling the function.
extern std::atomic<bool> enabledFlag;
} // namespace detail
#endif

/// Whether the session is recording. Out of line on purpose: libcamel is a DLL on Windows,
/// which exports functions but not variables. One call, no branch in the caller's hot path.
bool enabled() noexcept;

/// `enabled()` for the core's own hot paths, where the call is measurable: an interpreter asks
/// once a round of a loop (camel/execute/loop_frame.h). Inside libcamel it is the flag itself;
/// anywhere else it is the exported call.
///
/// The answer is a constant `false` in a build without the session (`camel/core/build_mode.h`):
/// the session's recorders and its per-round call stand in `if constexpr (kProfile)` at their call
/// sites, so a Release build carries neither the load nor the call, and the compiler folds the
/// branch away. A profile build reads the flag exactly as before, so what it prints is decided by
/// the pass parameters as it always was.
inline bool enabledInline() noexcept {
    if constexpr (!camel::profile::kProfile) {
        return false;
    }
#ifdef CAMEL_DLL_EXPORTS
    return detail::enabledFlag.load(std::memory_order_relaxed);
#else
    return enabled();
#endif
}

/// One allocation the Camel allocators served: `ns` inside the allocator, `bytes` requested and
/// whether it was a data block's payload. Attributed to the operator call on this thread when
/// there is one, and counted apart otherwise. Does nothing while the session is off.
void noteAllocation(uint64_t ns, uint64_t bytes, bool block) noexcept;

/// Times one allocation call while the session records. `bytes` is what the caller asked the
/// allocator for; for a block it is the payload length (`Block::create`'s argument), not the
/// block space's rounded-up request.
class AllocationScope final {
  public:
    AllocationScope(uint64_t bytes, bool block) noexcept : bytes_(bytes), block_(block) {
        if (enabledInline()) {
            start_   = std::chrono::steady_clock::now();
            running_ = true;
        }
    }

    ~AllocationScope() noexcept {
        if (!running_) {
            return;
        }
        const uint64_t ns =
            static_cast<uint64_t>(std::chrono::duration_cast<std::chrono::nanoseconds>(
                                      std::chrono::steady_clock::now() - start_)
                                      .count());
        noteAllocation(ns, bytes_, block_);
    }

    AllocationScope(const AllocationScope &)            = delete;
    AllocationScope &operator=(const AllocationScope &) = delete;

  private:
    uint64_t bytes_ = 0;
    bool block_     = false;
    bool running_   = false;
    std::chrono::steady_clock::time_point start_{};
};

/// An update operator asked the array itself whether its storage may be written where it is
/// (Array::canWriteInPlace) and this is the answer: true when the only reference to a block the
/// array owns is its own, so the update changed it there, false when the update copied. Asked at
/// every update an in-place form runs.
void arrayCountAnswer(bool inPlace) noexcept;

/// Which array primitive moved the payload: one per place that copies a whole array's elements --
/// the array primitives of `camel/core/rtdata/array.cpp`, and `Block::grow` in
/// `camel/core/mm/block.cpp`, which moves the bytes when the block under a growing array is
/// reallocated -- so a reading says where the copy came from and not only that one happened. The
/// primitive names the storage it moved as well: `GrowSlots` copies a slot array's own storage, the
/// others copy a compact array's data block.
enum class ArrayCopySite : std::uint8_t {
    GrowSlots,   ///< `Array::reallocateSlots`: a slot array grew into its own storage
    GrowBlock,   ///< `Array::growCompact`: inline data, or a shared block, moved into a fresh block
    BlockGrow,   ///< `Block::grow`: the block under a growing array was reallocated and its bytes
                 ///< moved
    ReuseBlock,  ///< `Array::reusableBlock`: an update moved the payload into the block it will
                 ///< write
    EnsureBlock, ///< `Array::ensureBlock`: inline data moved into a block so another name can share
                 ///< it
    Clone,       ///< `Array::clone`: a whole array copied (the copying form of an operator runs it)
    Count
};

inline constexpr size_t kArrayCopySites = static_cast<size_t>(ArrayCopySite::Count);

/// Records one array copy: `site` is the primitive that moved the payload, `elements` how many
/// elements it copied and `bytes` the payload bytes they took. Called from the array primitives
/// while the session is on.
void arrayCopied(ArrayCopySite site, uint64_t elements, uint64_t bytes) noexcept;

/// `arrayCopied`, asked the way the array primitives ask it: the call and its branch are absent
/// from a release build (`camel/core/build_mode.h`, `kProfile`), and a run with no session
/// (`std::profile` off) pays one flag read and no atomic.
inline void arrayCopy(ArrayCopySite site, uint64_t elements, uint64_t bytes) noexcept {
    if constexpr (camel::profile::kProfile) {
        if (enabledInline()) {
            arrayCopied(site, elements, bytes);
        }
    }
}

/// The variant trace (`std::profile variant_trace=true`): one line for every value whose type the
/// runtime reads while relocating it, with the three things that can disagree -- the value, the
/// type it is read as, and the tag and field count it carries. A reading of its own; it starts
/// nothing.
void setVariantTrace(bool on);
bool variantTrace() noexcept;

} // namespace camel::profile
