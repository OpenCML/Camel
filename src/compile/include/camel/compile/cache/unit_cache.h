// Copyright (c) the OpenCML Organization
// SPDX-License-Identifier: MIT

/*
 * The container a compiled unit is cached in: the read side, and the switch that turns both sides
 * off.
 *
 * The module cache (`docs/design/module-cache/README.cn.md`) puts a compiled unit -- the graph of
 * one file of a program -- into a file beside the source, so that a second compile of the tree
 * reads what the first wrote instead of parsing and building the file again. This header owns the
 * container's read side: its magic and format version, the keys a cached unit is valid under, and
 * the answer a loader gets -- a unit, or the reason there is none.
 *
 * The keys are the four the design lists, in the order a read compares them: the source (its size
 * and time first, its digest only when either moved), the interface fingerprints of the units it
 * imports, the front end's own build fingerprint, and the graph format version with the front-end
 * options. A cached unit is used only when all four agree, and the reading names the first that did
 * not.
 *
 * What is not here is why every read today answers "no file": there is no writer, no interface
 * fingerprint is computed for a unit yet, and the loading half -- mapping a stored unit's local ids
 * onto the program's -- is a later step. A loader handed a unit it cannot load would be worse than
 * one that compiles the source, so the reading is decided here and the load is not attempted: see
 * `recordReadBack`.
 */
#pragma once

#include <cstdint>
#include <string>
#include <string_view>

namespace camel::compile::cache {

/// The magic a cache file starts with, eight bytes of ASCII, followed by one space and the format
/// version. A file that does not start with it is not a cache file, whatever else it holds.
inline constexpr std::string_view kMagic = "CAMELCMC";

/// The container's version. Raised when a field changes meaning, never when one is added; a file
/// of another version is a miss, not an error, because the next compile rewrites it.
inline constexpr std::uint32_t kFormatVersion = 1;

/// The line `payload <bytes>` counts: a container with nothing after the header carries no unit.
inline constexpr std::uint64_t kNoPayload = 0;

/// Everything a cached unit is valid under. A field left empty or at `-1` was never computed, and
/// a read that needs it answers `KeyUnavailable` rather than guessing it agrees.
struct UnitCacheKeys {
    /// Where the unit's source is. The cache file sits beside it; see `unitCachePath`.
    std::string source;
    /// The source's size and last-write time, in the filesystem's own ticks. They are compared and
    /// never interpreted -- a tick has no meaning outside the clock that produced it, which is the
    /// point: a copy made elsewhere does not agree by accident.
    std::int64_t sourceSize          = -1;
    std::int64_t sourceModifiedTicks = -1;
    /// The content digest, computed only when the size or the time moved, so that a hit does not
    /// read and hash the whole source on every load. It is `camel::utils::sha256Hex` of the
    /// source's bytes, which is the spelling the writer stores; a caller that already has it may
    /// hand it over, and `readUnitCache` computes it from the source when it was left empty.
    std::string sourceDigest;
    /// The interface fingerprints of the units this one imports: what a unit's importers must see
    /// unchanged for the stored graph to mean the same thing.
    std::string importsFingerprint;
    /// The front end's own build fingerprint: the compiler's revision, whether the tree was dirty,
    /// the fingerprint of its sources and the options it was built with (`build-info.json`).
    std::string compilerFingerprint;
    /// The graph format's version and a hash of the front-end options. Two fields that belong to
    /// one key: a graph read back under another format or another set of options is not the graph
    /// the writer meant.
    std::uint32_t graphFormatVersion = 0;
    std::uint32_t optionsHash        = 0;
};

/// What a read found, and therefore what a loader does next.
enum class UnitCacheOutcome {
    /// The file is there, every key agrees, and it carries a unit.
    Hit,
    /// The switch is off: neither read nor written.
    Disabled,
    /// No cache file beside the source: the ordinary first compile.
    NoFile,
    /// The file is there and cannot be opened or read.
    Unreadable,
    /// It is not a cache file.
    BadMagic,
    /// A cache file of another container version.
    BadVersion,
    /// Every key parsed, and one of them disagrees: the first that did is named in `detail`.
    KeyMismatch,
    /// A key this read needs was never computed. Today this is where a container that parses stops,
    /// because no writer has ever filled it.
    KeyUnavailable,
};

/// The word a phase carries for `outcome`, as `cache.<word>`: "hit", "miss", "disabled", and one
/// word for each way a container that is there can be unusable.
std::string_view outcomeName(UnitCacheOutcome outcome);

/// One answer: what was found, plus one line saying which key decided it -- for `--time-phases` and
/// for the tests that pin it.
struct UnitCacheReading {
    UnitCacheOutcome outcome = UnitCacheOutcome::NoFile;
    std::string detail;
};

/// The switch `--no-cache` turns off. One flag covers both sides: a run that may not read what was
/// written may not write what it will not read, so turning one off turns the other off with it.
void setEnabled(bool enabled);
bool enabled();

/// The file the unit of `source` is cached in: `__cmc__/<stem>.cmc` in the source's directory, so
/// that a unit and its cache travel together and a cache written by another build never sits in a
/// shared directory. Empty for a source path that is empty.
std::string unitCachePath(const std::string &source);

/// Reads the cache file beside `keys.source` and decides. It never throws and never reports an
/// error: a cache file that cannot be understood is a miss, because the compile that follows
/// produces the right answer anyway, and a run may not fail over an optimization's bookkeeping.
UnitCacheReading readUnitCache(const UnitCacheKeys &keys);

/// The keys of the unit at `source`, filled with what is known without compiling it: the path, the
/// size and the time. The digest is left empty here and computed by `readUnitCache` when the size
/// or the time moved -- the stage that costs a read is the one a load that hits never reaches. The
/// import fingerprints, the compiler fingerprint and the option hash are left empty -- see
/// `KeyUnavailable` -- because filling them is the writer's half.
UnitCacheKeys keysForUnit(const std::string &source);

/// Asks the cache whether the unit of `modulePath` can be read back, and records the answer as one
/// `cache.<word>` phase under `moduleName`. The answer is the whole of what happens here: a hit is
/// not loaded, because the loading half is not in this tree yet, so every module is compiled from
/// its source exactly as it was before this existed. The phase is what `--time-phases` gains.
UnitCacheOutcome recordReadBack(std::string_view moduleName, const std::string &modulePath);

} // namespace camel::compile::cache