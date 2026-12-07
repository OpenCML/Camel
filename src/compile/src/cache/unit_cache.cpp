// Copyright (c) the OpenCML Organization
// SPDX-License-Identifier: MIT

/*
 * The read side of the module cache's container: does the file beside a unit's source describe the
 * unit as it is now, and if not, which key says so?
 *
 * The container is text, one field per line, so that a person can read a cache file and a test can
 * write one by hand:
 *
 *     CAMELCMC 1
 *     graph 0
 *     options 00000000
 *     size 1234
 *     mtime 638000000000000000
 *     digest -
 *     imports -
 *     compiler -
 *     payload 0
 *
 * The first line is the magic and the container version, in that order. The fields then name the
 * keys a unit is valid under; `-` is a key nobody computed, and `payload` counts the bytes of the
 * unit that follow the header -- a container that counts none carries nothing to load.
 *
 * The source's `digest` is `camel::utils::sha256Hex` of the file's bytes, and the reader computes
 * it only when the size or the time moved: a file that was touched, copied or checked out again
 * keeps its unit, and a load that hits never reads the source at all.
 *
 * Every way this can go wrong is a miss. A cache file is an optimization's bookkeeping: a run must
 * not fail because one was truncated by a crash, written by another version, or left over from a
 * source that has since moved.
 */

#include "camel/compile/cache/unit_cache.h"

#include "camel/utils/path.h"
#include "camel/utils/phase_timer.h"
#include "camel/utils/sha256.h"

#include <atomic>
#include <cstdint>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <map>
#include <sstream>
#include <string>
#include <utility>

namespace camel::compile::cache {
namespace {

/// The one switch, out of line because libcamel is a DLL on Windows and exports functions rather
/// than variables (`camel/utils/phase_timer.h` says the same of its own flag).
std::atomic<bool> &cacheSwitch() {
    static std::atomic<bool> on{true};
    return on;
}

/// `path`, as the filesystem sees it, or an empty path when the text names none.
std::filesystem::path asPath(const std::string &text) {
    return text.empty() ? std::filesystem::path() : camel::utils::pathFromUtf8(text);
}

/// The size and last-write time of `path` in the filesystem's own ticks. False when either cannot
/// be read, which is the ordinary case of a source a build never saw on disk (an in-memory module).
bool statSource(
    const std::filesystem::path &path, std::int64_t &size, std::int64_t &modifiedTicks) {
    std::error_code error;
    const auto bytes = std::filesystem::file_size(path, error);
    if (error) {
        return false;
    }
    const auto stamp = std::filesystem::last_write_time(path, error);
    if (error) {
        return false;
    }
    size          = static_cast<std::int64_t>(bytes);
    modifiedTicks = static_cast<std::int64_t>(stamp.time_since_epoch().count());
    return true;
}

/// The digest the source has now: `camel::utils::sha256Hex` of its bytes, which is the spelling the
/// writer stores. Empty when the file cannot be read, which the reader answers as a key it cannot
/// compare rather than as one that disagrees.
std::string digestOfSource(const std::filesystem::path &path) {
    std::ifstream input(path, std::ios::binary);
    if (!input.good()) {
        return std::string();
    }
    const std::string bytes(
        (std::istreambuf_iterator<char>(input)),
        std::istreambuf_iterator<char>());
    if (input.bad()) {
        return std::string();
    }
    return camel::utils::sha256Hex(bytes);
}

/// The header's first line as (magic, version); false when the line is not two words.
bool parseMagicLine(const std::string &line, std::string &magic, std::uint32_t &version) {
    std::istringstream stream(line);
    std::string versionText;
    if (!(stream >> magic >> versionText)) {
        return false;
    }
    try {
        std::size_t used  = 0;
        const auto number = std::stoul(versionText, &used);
        if (used != versionText.size()) {
            return false;
        }
        version = static_cast<std::uint32_t>(number);
    } catch (const std::exception &) {
        return false;
    }
    std::string extra;
    return !(stream >> extra);
}

/// One `name value` line, split at the first space. An empty value is the empty string, which is
/// how a key nobody computed is written (`-` is kept as written and compared as text).
bool parseFieldLine(const std::string &line, std::string &name, std::string &value) {
    const std::size_t space = line.find(' ');
    if (space == std::string::npos || space == 0) {
        return false;
    }
    name  = line.substr(0, space);
    value = line.substr(space + 1);
    return true;
}

/// A decimal field, or false when it is not one. `-` and an empty value are not.
bool parseNumber(const std::string &text, std::int64_t &number) {
    if (text.empty()) {
        return false;
    }
    try {
        std::size_t used = 0;
        number           = std::stoll(text, &used);
        return used == text.size();
    } catch (const std::exception &) {
        return false;
    }
}

/// A field of the header as it was read, or `-` when the file did not carry it.
std::string fieldOf(const std::map<std::string, std::string> &fields, const char *name) {
    const auto found = fields.find(name);
    return found == fields.end() ? std::string("-") : found->second;
}

/// `-`, and the empty string, both mean "nobody computed this key".
bool isUnset(const std::string &text) { return text.empty() || text == "-"; }

UnitCacheReading miss(UnitCacheOutcome outcome, std::string detail) {
    UnitCacheReading reading;
    reading.outcome = outcome;
    reading.detail  = std::move(detail);
    return reading;
}

} // namespace

std::string_view outcomeName(UnitCacheOutcome outcome) {
    switch (outcome) {
    case UnitCacheOutcome::Hit:
        return "hit";
    case UnitCacheOutcome::Disabled:
        return "disabled";
    case UnitCacheOutcome::NoFile:
        return "miss";
    case UnitCacheOutcome::Unreadable:
        return "unreadable";
    case UnitCacheOutcome::BadMagic:
        return "badmagic";
    case UnitCacheOutcome::BadVersion:
        return "badversion";
    case UnitCacheOutcome::KeyMismatch:
        return "keymismatch";
    case UnitCacheOutcome::KeyUnavailable:
        return "keyunavailable";
    }
    return "unknown";
}

void setEnabled(bool enabled) { cacheSwitch().store(enabled, std::memory_order_release); }

bool enabled() { return cacheSwitch().load(std::memory_order_acquire); }

std::string unitCachePath(const std::string &source) {
    const std::filesystem::path path = asPath(source);
    if (path.empty() || path.filename().empty()) {
        return std::string();
    }
    std::filesystem::path directory = path.parent_path();
    if (directory.empty()) {
        directory = std::filesystem::path(".");
    }
    return camel::utils::pathToUtf8(directory / "__cmc__" / (path.stem().string() + ".cmc"));
}

UnitCacheReading readUnitCache(const UnitCacheKeys &keys) {
    if (!enabled()) {
        return miss(UnitCacheOutcome::Disabled, "the switch is off");
    }
    const std::string path = unitCachePath(keys.source);
    if (path.empty()) {
        return miss(UnitCacheOutcome::NoFile, "the unit has no source path to cache beside");
    }
    std::error_code error;
    if (!std::filesystem::exists(camel::utils::pathFromUtf8(path), error) || error) {
        return miss(UnitCacheOutcome::NoFile, "no cache file beside the source");
    }
    std::ifstream input(camel::utils::pathFromUtf8(path), std::ios::binary);
    if (!input.good()) {
        return miss(UnitCacheOutcome::Unreadable, "the cache file cannot be opened");
    }

    std::string line;
    if (!std::getline(input, line)) {
        return miss(UnitCacheOutcome::Unreadable, "the cache file is empty");
    }
    if (!line.empty() && line.back() == '\r') {
        line.pop_back();
    }
    std::string magic;
    std::uint32_t version = 0;
    if (!parseMagicLine(line, magic, version)) {
        return miss(UnitCacheOutcome::BadMagic, "the first line is not a magic and a version");
    }
    if (magic != kMagic) {
        return miss(
            UnitCacheOutcome::BadMagic,
            "the file starts with '" + magic + "', not with " + std::string(kMagic));
    }
    if (version != kFormatVersion) {
        return miss(
            UnitCacheOutcome::BadVersion,
            "container version " + std::to_string(version) + ", and this build reads " +
                std::to_string(kFormatVersion));
    }

    std::map<std::string, std::string> fields;
    while (std::getline(input, line)) {
        if (!line.empty() && line.back() == '\r') {
            line.pop_back();
        }
        if (line.empty()) {
            break; // the header ends at the first empty line; what follows is the unit's bytes
        }
        std::string name;
        std::string value;
        if (!parseFieldLine(line, name, value)) {
            return miss(UnitCacheOutcome::Unreadable, "a header line is not a name and a value");
        }
        fields.insert_or_assign(std::move(name), std::move(value));
    }

    for (const char *required :
         {"graph", "options", "size", "mtime", "digest", "imports", "compiler", "payload"}) {
        if (fields.find(required) == fields.end()) {
            return miss(
                UnitCacheOutcome::Unreadable,
                std::string("the header carries no '") + required + "' field");
        }
    }

    // The keys, in the order the design lists them. The source comes first, in two stages: while
    // the size and the time both agree the source is taken as unchanged and its bytes are never
    // read -- that read is the cost a valid cache exists to avoid -- and only when one of them
    // moved is the content compared. A file that was touched, copied or checked out again keeps
    // its unit; only a content that moved refuses it. A container that carries no digest cannot
    // excuse a moved size or time, because nothing here could show that the content stayed.
    std::int64_t size          = 0;
    std::int64_t modifiedTicks = 0;
    if (!parseNumber(fieldOf(fields, "size"), size) ||
        !parseNumber(fieldOf(fields, "mtime"), modifiedTicks)) {
        return miss(UnitCacheOutcome::Unreadable, "the source size or time is not a number");
    }
    const bool sizeMoved = keys.sourceSize >= 0 && size != keys.sourceSize;
    const bool timeMoved =
        keys.sourceModifiedTicks >= 0 && modifiedTicks != keys.sourceModifiedTicks;
    if (sizeMoved || timeMoved) {
        const std::string stored = fieldOf(fields, "digest");
        if (isUnset(stored)) {
            return miss(
                UnitCacheOutcome::KeyMismatch,
                sizeMoved ? "the source size moved" : "the source time moved");
        }
        std::string now = keys.sourceDigest;
        if (isUnset(now)) {
            now = digestOfSource(asPath(keys.source));
        }
        if (isUnset(now)) {
            return miss(
                UnitCacheOutcome::KeyUnavailable,
                "the source cannot be read to compare its content");
        }
        if (stored != now) {
            return miss(UnitCacheOutcome::KeyMismatch, "the source content moved");
        }
    }
    if (isUnset(keys.importsFingerprint)) {
        return miss(
            UnitCacheOutcome::KeyUnavailable,
            "no import fingerprint is computed in this tree");
    }
    if (fieldOf(fields, "imports") != keys.importsFingerprint) {
        return miss(UnitCacheOutcome::KeyMismatch, "an imported unit's interface moved");
    }
    if (isUnset(keys.compilerFingerprint)) {
        return miss(
            UnitCacheOutcome::KeyUnavailable,
            "no compiler fingerprint is computed in this tree");
    }
    if (fieldOf(fields, "compiler") != keys.compilerFingerprint) {
        return miss(
            UnitCacheOutcome::KeyMismatch,
            "the compiler that wrote the unit is not this one");
    }
    std::int64_t graphFormat = 0;
    std::int64_t optionsHash = 0;
    if (!parseNumber(fieldOf(fields, "graph"), graphFormat) ||
        !parseNumber(fieldOf(fields, "options"), optionsHash)) {
        return miss(
            UnitCacheOutcome::Unreadable,
            "the graph format or the options are not numbers");
    }
    if (keys.graphFormatVersion == 0 || keys.optionsHash == 0) {
        return miss(UnitCacheOutcome::KeyUnavailable, "the front-end options are not keyed yet");
    }
    if (static_cast<std::uint32_t>(graphFormat) != keys.graphFormatVersion) {
        return miss(UnitCacheOutcome::KeyMismatch, "the graph format moved");
    }
    if (static_cast<std::uint32_t>(optionsHash) != keys.optionsHash) {
        return miss(UnitCacheOutcome::KeyMismatch, "the front-end options moved");
    }

    std::int64_t payload = 0;
    if (!parseNumber(fieldOf(fields, "payload"), payload)) {
        return miss(UnitCacheOutcome::Unreadable, "the payload count is not a number");
    }
    if (payload <= 0) {
        return miss(UnitCacheOutcome::Unreadable, "the file holds a header and no unit");
    }

    return miss(UnitCacheOutcome::Hit, "the cached unit is valid under every key");
}

UnitCacheKeys keysForUnit(const std::string &source) {
    UnitCacheKeys keys;
    keys.source                = source;
    std::int64_t size          = -1;
    std::int64_t modifiedTicks = -1;
    if (statSource(asPath(source), size, modifiedTicks)) {
        keys.sourceSize          = size;
        keys.sourceModifiedTicks = modifiedTicks;
    }
    return keys;
}

UnitCacheOutcome recordReadBack(std::string_view moduleName, const std::string &modulePath) {
    const UnitCacheReading reading = readUnitCache(keysForUnit(modulePath));
    // The row says what the answer was, not how long deciding it took: `--time-phases` reads the
    // name of a `cache.*` row as the unit's fate. The compile that follows is the `parse` and `gct`
    // rows the loader already opens.
    const std::string row = std::string("cache.") + std::string(outcomeName(reading.outcome));
    const camel::utils::phase::Scope scope(row, moduleName);
    return reading.outcome;
}

} // namespace camel::compile::cache