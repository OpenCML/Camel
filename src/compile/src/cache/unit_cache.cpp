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
 *     record 96
 *     payload 0
 *
 * The first line is the magic and the container version, in that order. The fields then name the
 * keys a unit is valid under; `-` is a key nobody computed, and `payload` counts the bytes of the
 * unit that follow the header -- a container that counts none carries nothing to load. `record`
 * counts the bytes of the unit's record, which follow the blank line and come before the unit's
 * own bytes; those bytes are the body `unit_body.h` formats, and a container written by this tree
 * carries the record and, when its caller had one, the body.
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

#include "camel/runtime/graph_block.h"
#include "camel/utils/install_layout.h"
#include "camel/utils/path.h"
#include "camel/utils/phase_timer.h"
#include "camel/utils/sha256.h"

#include <algorithm>
#include <atomic>
#include <chrono>
#include <cstdint>
#include <exception>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <map>
#include <sstream>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include <nlohmann/json.hpp>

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

/// FNV-1a, 32 bits. The options key is a hash and not a digest: it has to change when the set it
/// is computed over changes, and nothing else about it is a promise.
std::uint32_t hashOfText(std::string_view text) {
    std::uint32_t hash = 2166136261u;
    for (const char character : text) {
        hash ^= static_cast<unsigned char>(character);
        hash *= 16777619u;
    }
    return hash;
}

/// The options that decide what the front end builds, in one canonical spelling: one `name=value`
/// per option, `;` between them, in a fixed order.
///
/// The set is empty today -- no command-line option reaches the building of a graph -- so the key
/// is the hash of nothing, and it is stated rather than left at 0 because a reader has to be able
/// to compare a container against it. The day an option does reach the front end, it is added
/// here, and every container written before that stops being read back, which is what the key is
/// for.
std::string frontEndOptionsText() { return std::string(); }

/// The compiler's own build fingerprint: what the install this binary belongs to stamped into its
/// `build-info.json` -- the revision and whether the tree was dirty, the fingerprint of the sources
/// it was built from, and the hash of the build options. Empty when the install does not say which
/// sources it was built from, and a reader that finds it empty answers `KeyUnavailable` instead of
/// pretending the build is one it knows.
///
/// Nothing here may fail a run: an install whose root cannot be found throws when it is asked for,
/// and a cache is an optimization's bookkeeping -- a run that cannot say what it was built from
/// answers `KeyUnavailable` and compiles, exactly as a run with no cache file does.
std::string compilerFingerprintOfTheInstall() {
    static const std::string fingerprint = []() -> std::string {
        try {
            std::error_code error;
            const std::filesystem::path file =
                camel::utils::resolveInstallRoot() / "build-info.json";
            if (!std::filesystem::is_regular_file(file, error)) {
                return std::string();
            }
            std::ifstream input(file, std::ios::binary);
            if (!input.good()) {
                return std::string();
            }
            std::string text;
            const auto add = [&text](std::string_view name, const std::string &value) {
                if (value.empty()) {
                    return;
                }
                if (!text.empty()) {
                    text += ';';
                }
                text += name;
                text += '=';
                text += value;
            };
            const nlohmann::json info = nlohmann::json::parse(input);
            const auto textOf         = [&info](const char *name) -> std::string {
                const auto found = info.find(name);
                if (found == info.end() || !found->is_string()) {
                    return std::string();
                }
                return found->get<std::string>();
            };
            add("revision", textOf("revision"));
            const auto sources = info.find("fingerprint");
            if (sources != info.end() && sources->is_object()) {
                const auto hash = sources->find("hash");
                if (hash != sources->end() && hash->is_string()) {
                    add("sources", hash->get<std::string>());
                }
            }
            add("options", textOf("options"));
            add("config", textOf("config"));
            return text;
        } catch (const std::exception &) {
            return std::string();
        }
    }();
    return fingerprint;
}

/// One field of the record, with the three characters that would end or split a line written as
/// `%25`, `%0A` and `%0D`. A warning is a compiler's sentence and may hold anything; a record is
/// lines, and a record that a warning could turn into two records is not one.
std::string escapeField(const std::string &text) {
    std::string escaped;
    escaped.reserve(text.size());
    for (const char character : text) {
        switch (character) {
        case '%':
            escaped += "%25";
            break;
        case '\n':
            escaped += "%0A";
            break;
        case '\r':
            escaped += "%0D";
            break;
        default:
            escaped += character;
            break;
        }
    }
    return escaped;
}

int hexDigit(char character) {
    if (character >= '0' && character <= '9') {
        return character - '0';
    }
    if (character >= 'A' && character <= 'F') {
        return character - 'A' + 10;
    }
    if (character >= 'a' && character <= 'f') {
        return character - 'a' + 10;
    }
    return -1;
}

/// The inverse of `escapeField`. False for an escape this format never writes, which the caller
/// answers as a record it cannot read.
bool unescapeField(const std::string &text, std::string &field) {
    field.clear();
    field.reserve(text.size());
    for (std::size_t index = 0; index < text.size(); ++index) {
        if (text[index] != '%') {
            field += text[index];
            continue;
        }
        if (index + 2 >= text.size()) {
            return false;
        }
        const int high = hexDigit(text[index + 1]);
        const int low  = hexDigit(text[index + 2]);
        if (high < 0 || low < 0) {
            return false;
        }
        field += static_cast<char>(high * 16 + low);
        index += 2;
    }
    return true;
}

constexpr std::uint32_t kResourceCountCeiling  = 1u << 20;
constexpr std::uint32_t kResourceStringCeiling = 1u << 24;

void appendByte(std::string &out, std::uint8_t value) { out.push_back(static_cast<char>(value)); }

void appendWord(std::string &out, std::uint32_t value) {
    out.push_back(static_cast<char>(value & 0xFFu));
    out.push_back(static_cast<char>((value >> 8) & 0xFFu));
    out.push_back(static_cast<char>((value >> 16) & 0xFFu));
    out.push_back(static_cast<char>((value >> 24) & 0xFFu));
}

bool takeByte(std::string_view &in, std::uint8_t &value) {
    if (in.empty()) {
        return false;
    }
    value = static_cast<std::uint8_t>(in.front());
    in.remove_prefix(1);
    return true;
}

bool takeWord(std::string_view &in, std::uint32_t &value) {
    if (in.size() < 4) {
        return false;
    }
    value = static_cast<std::uint32_t>(static_cast<std::uint8_t>(in[0])) |
            (static_cast<std::uint32_t>(static_cast<std::uint8_t>(in[1])) << 8) |
            (static_cast<std::uint32_t>(static_cast<std::uint8_t>(in[2])) << 16) |
            (static_cast<std::uint32_t>(static_cast<std::uint8_t>(in[3])) << 24);
    in.remove_prefix(4);
    return true;
}

bool appendCount(std::string &out, std::size_t count, std::string &detail) {
    if (count > kResourceCountCeiling) {
        detail = "a resource list is larger than a resource signature may carry";
        return false;
    }
    appendWord(out, static_cast<std::uint32_t>(count));
    return true;
}

bool appendText(std::string &out, const std::string &text, std::string &detail) {
    if (text.size() > kResourceStringCeiling) {
        detail = "a resource name is larger than a resource signature may carry";
        return false;
    }
    appendWord(out, static_cast<std::uint32_t>(text.size()));
    out.append(text);
    return true;
}

bool takeText(std::string_view &in, std::string &text, std::string &detail) {
    std::uint32_t size = 0;
    if (!takeWord(in, size) || size > kResourceStringCeiling || in.size() < size) {
        detail = "a resource name runs past the resources";
        return false;
    }
    text.assign(in.data(), size);
    in.remove_prefix(size);
    return true;
}

bool takeCount(std::string_view &in, std::uint32_t &count, std::string &detail) {
    if (!takeWord(in, count) || count > kResourceCountCeiling) {
        detail = "a resource list count is not one this encoding writes";
        return false;
    }
    return true;
}

bool encodeResourceBytes(
    const camel::core::sem::ResourceSignature &resources, std::string &out, std::string &detail) {
    using camel::core::sem::ResourceSignature;
    out.clear();
    appendByte(out, static_cast<std::uint8_t>(resources.mode));
    if (!appendCount(out, resources.params.size(), detail)) {
        return false;
    }
    for (const auto &use : resources.params) {
        appendByte(out, use.index);
        appendByte(out, static_cast<std::uint8_t>(use.cls));
        if (!appendText(out, use.name, detail)) {
            return false;
        }
        appendByte(out, static_cast<std::uint8_t>(use.mode));
    }
    if (!appendCount(out, resources.captures.size(), detail)) {
        return false;
    }
    for (const std::uint8_t capture : resources.captures) {
        appendByte(out, capture);
    }
    if (!appendCount(out, resources.ambient.size(), detail)) {
        return false;
    }
    for (const auto &use : resources.ambient) {
        if (!appendText(out, use.name, detail)) {
            return false;
        }
        appendByte(out, static_cast<std::uint8_t>(use.mode));
        std::uint8_t words = 0;
        for (std::size_t index = 0; index < 6; ++index) {
            if (use.modifiers.hasModifier(index)) {
                words = static_cast<std::uint8_t>(words | (1u << index));
            }
        }
        appendByte(out, words);
    }
    if (!appendCount(out, resources.anyOf.size(), detail)) {
        return false;
    }
    for (const auto cls : resources.anyOf) {
        appendByte(out, static_cast<std::uint8_t>(cls));
    }
    appendByte(out, static_cast<std::uint8_t>(resources.result.kind));
    appendByte(out, resources.result.operand);
    appendByte(out, resources.allocates ? 1 : 0);
    if (resources.allocates) {
        appendByte(out, static_cast<std::uint8_t>(resources.allocates->cls));
        if (!appendText(out, resources.allocates->name, detail)) {
            return false;
        }
    }
    appendByte(out, resources.external ? 1 : 0);
    appendByte(out, resources.spelling ? 1 : 0);
    return true;
}

bool decodeResourceBytes(
    std::string_view bytes, camel::core::sem::ResourceSignature &resources, std::string &detail) {
    using camel::core::sem::AccessMode;
    using camel::core::sem::ResourceClass;
    using camel::core::sem::ResourceSignature;
    using camel::core::sem::ResultAlias;
    resources           = ResourceSignature{};
    std::string_view in = bytes;
    std::uint8_t mode   = 0;
    if (!takeByte(in, mode) ||
        mode > static_cast<std::uint8_t>(ResourceSignature::Mode::Concrete)) {
        detail = "the resources' mode is not one this encoding writes";
        return false;
    }
    resources.mode      = static_cast<ResourceSignature::Mode>(mode);
    std::uint32_t count = 0;
    if (!takeCount(in, count, detail)) {
        return false;
    }
    for (std::uint32_t index = 0; index < count; ++index) {
        ResourceSignature::ParamUse use;
        std::uint8_t cls    = 0;
        std::uint8_t access = 0;
        if (!takeByte(in, use.index) || !takeByte(in, cls) || !takeText(in, use.name, detail) ||
            !takeByte(in, access) || cls > static_cast<std::uint8_t>(ResourceClass::Handle) ||
            access > static_cast<std::uint8_t>(AccessMode::AtomicUpdate)) {
            detail = "a parameter use is not one this encoding writes";
            return false;
        }
        use.cls  = static_cast<ResourceClass>(cls);
        use.mode = static_cast<AccessMode>(access);
        resources.params.push_back(std::move(use));
    }
    if (!takeCount(in, count, detail)) {
        return false;
    }
    for (std::uint32_t index = 0; index < count; ++index) {
        std::uint8_t capture = 0;
        if (!takeByte(in, capture)) {
            detail = "the captures run past the resources";
            return false;
        }
        resources.captures.push_back(capture);
    }
    if (!takeCount(in, count, detail)) {
        return false;
    }
    for (std::uint32_t index = 0; index < count; ++index) {
        ResourceSignature::AmbientUse use;
        std::uint8_t access = 0;
        std::uint8_t words  = 0;
        if (!takeText(in, use.name, detail) || !takeByte(in, access) || !takeByte(in, words) ||
            access > static_cast<std::uint8_t>(AccessMode::AtomicUpdate) || (words & 0xC0u) != 0) {
            detail = "an ambient use is not one this encoding writes";
            return false;
        }
        use.mode = static_cast<AccessMode>(access);
        for (std::size_t bit = 0; bit < 6; ++bit) {
            use.modifiers.setModifier(bit, (words & (1u << bit)) != 0);
        }
        resources.ambient.push_back(std::move(use));
    }
    if (!takeCount(in, count, detail)) {
        return false;
    }
    for (std::uint32_t index = 0; index < count; ++index) {
        std::uint8_t cls = 0;
        if (!takeByte(in, cls) || cls > static_cast<std::uint8_t>(ResourceClass::Handle)) {
            detail = "an `any` resource class is not one this encoding writes";
            return false;
        }
        resources.anyOf.push_back(static_cast<ResourceClass>(cls));
    }
    std::uint8_t kind    = 0;
    std::uint8_t operand = 0;
    if (!takeByte(in, kind) || !takeByte(in, operand) ||
        kind > static_cast<std::uint8_t>(ResultAlias::Kind::Unknown)) {
        detail = "a result alias is not one this encoding writes";
        return false;
    }
    resources.result.kind    = static_cast<ResultAlias::Kind>(kind);
    resources.result.operand = operand;
    std::uint8_t allocates   = 0;
    if (!takeByte(in, allocates) || allocates > 1) {
        detail = "the allocation flag is not one this encoding writes";
        return false;
    }
    if (allocates != 0) {
        std::uint8_t cls = 0;
        camel::core::sem::Resource resource;
        if (!takeByte(in, cls) || !takeText(in, resource.name, detail) ||
            cls > static_cast<std::uint8_t>(ResourceClass::Handle)) {
            detail = "an allocated resource is not one this encoding writes";
            return false;
        }
        resource.cls        = static_cast<ResourceClass>(cls);
        resources.allocates = std::move(resource);
    }
    std::uint8_t external = 0;
    std::uint8_t spelling = 0;
    if (!takeByte(in, external) || !takeByte(in, spelling) || external > 1 || spelling > 1) {
        detail = "the external or spelling flag is not one this encoding writes";
        return false;
    }
    resources.external = external != 0;
    resources.spelling = spelling != 0;
    if (!in.empty()) {
        detail = "the resources have bytes after their last field";
        return false;
    }
    return true;
}

std::string hexOfBytes(std::string_view bytes) {
    static constexpr char digits[] = "0123456789abcdef";
    std::string out;
    out.resize(bytes.size() * 2);
    for (std::size_t index = 0; index < bytes.size(); ++index) {
        const unsigned value = static_cast<unsigned char>(bytes[index]);
        out[index * 2]       = digits[(value >> 4) & 0x0Fu];
        out[index * 2 + 1]   = digits[value & 0x0Fu];
    }
    return out;
}

bool bytesOfHex(std::string_view text, std::string &bytes) {
    if (text.size() % 2 != 0) {
        return false;
    }
    bytes.clear();
    bytes.reserve(text.size() / 2);
    for (std::size_t index = 0; index < text.size(); index += 2) {
        const int high = hexDigit(text[index]);
        const int low  = hexDigit(text[index + 1]);
        if (high < 0 || low < 0) {
            return false;
        }
        bytes.push_back(static_cast<char>(high * 16 + low));
    }
    return true;
}

/// A suffix that tells two writes of the same unit apart, so the temporary file one of them is
/// writing is never the one the other renames into place.
std::uint64_t temporarySuffix() {
    static std::atomic<std::uint64_t> counter{0};
    const auto ticks =
        static_cast<std::uint64_t>(std::chrono::steady_clock::now().time_since_epoch().count());
    return ticks ^ (counter.fetch_add(1, std::memory_order_relaxed) << 32);
}

/// A body larger than this is not a unit's body. It is a limit on what a `payload` line in a file
/// another build may have written is allowed to make a reader size, not a limit on what a unit may
/// hold: a unit that large is refused by the graph format long before this.
constexpr std::int64_t kBodyCeiling = 1LL << 30;

} // namespace

bool encodeUnitResources(
    const camel::core::sem::ResourceSignature &resources, std::string &bytes, std::string &detail) {
    return encodeResourceBytes(resources, bytes, detail);
}

bool decodeUnitResources(
    std::string_view bytes, camel::core::sem::ResourceSignature &resources, std::string &detail) {
    return decodeResourceBytes(bytes, resources, detail);
}

std::string_view outcomeName(UnitCacheOutcome outcome) {
    switch (outcome) {
    case UnitCacheOutcome::Hit:
        return "hit";
    case UnitCacheOutcome::RecordOnly:
        return "recordonly";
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
            "the imports' interface fingerprints were not computed for this read");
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
        return miss(UnitCacheOutcome::KeyUnavailable, "a key this read needs was not computed");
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

    // The record, when the container carries one, sits between the header and the unit's own bytes.
    // A container without the field is one written before the record existed, or by hand; it is
    // read as a unit and no record, which is what it is.
    UnitRecord record;
    bool recordPresent = false;
    if (fields.find("record") != fields.end()) {
        std::int64_t recordBytes = 0;
        if (!parseNumber(fieldOf(fields, "record"), recordBytes) || recordBytes < 0) {
            return miss(UnitCacheOutcome::Unreadable, "the record count is not a number");
        }
        if (recordBytes > 0) {
            std::string text(static_cast<std::size_t>(recordBytes), '\0');
            if (!input.read(text.data(), recordBytes)) {
                return miss(UnitCacheOutcome::Unreadable, "the file ends inside the record");
            }
            if (!parseUnitRecord(text, record)) {
                return miss(
                    UnitCacheOutcome::Unreadable,
                    "the record is not one this format writes");
            }
            recordPresent = true;
        }
    }

    UnitCacheReading reading;
    reading.record        = std::move(record);
    reading.recordPresent = recordPresent;
    if (payload > 0) {
        // The unit's own bytes sit after the record: the body `unit_body.h` formats, which is what
        // a load would take. It is read and parsed even though nothing here loads it, because a
        // container whose body does not parse is one no build wrote, and answering a load over it
        // would hide that.
        if (payload > kBodyCeiling) {
            return miss(
                UnitCacheOutcome::Unreadable,
                "the payload count is larger than a unit's body can be: " +
                    std::to_string(payload));
        }
        std::string bytes(static_cast<std::size_t>(payload), '\0');
        if (!input.read(bytes.data(), payload)) {
            return miss(UnitCacheOutcome::Unreadable, "the file ends inside the unit's body");
        }
        UnitBody body;
        std::string why;
        if (!decodeUnitBody(bytes, body, why)) {
            return miss(
                UnitCacheOutcome::Unreadable,
                "the unit's body is not one this format writes: " + why);
        }
        reading.bodyBytes   = std::move(bytes);
        reading.body        = std::move(body);
        reading.bodyPresent = true;
        if (!unitBodyLoadable()) {
            // Every key agrees and the body is there, and a body no load can take is not a hit:
            // the compile that follows produces the answer, and the bytes are what the loading
            // half, when it exists, will be checked against.
            reading.outcome = UnitCacheOutcome::RecordOnly;
            reading.detail  = "the keys agree, the record and the unit's body are there, and this "
                              "build cannot load the body: the unit is compiled from its source";
            return reading;
        }
        reading.outcome = UnitCacheOutcome::Hit;
        reading.detail = "the keys agree, the record and a unit body this build can load are there";
        return reading;
    }
    if (recordPresent) {
        // What this tree writes when it has no body to write: every key agrees and the unit's
        // record is there.
        reading.outcome = UnitCacheOutcome::RecordOnly;
        reading.detail  = "the keys agree and the record is there; no unit body is written under "
                          "these keys";
        return reading;
    }
    return miss(UnitCacheOutcome::Unreadable, "the file holds a header and no unit");
}

std::string renderUnitRecord(const UnitRecord &record) {
    std::ostringstream text;
    text << "unit " << escapeField(record.unit) << '\n';
    text << "interface "
         << (record.interfaceFingerprint.empty() ? std::string("-")
                                                 : escapeField(record.interfaceFingerprint))
         << '\n';
    if (!record.declaredInterfaceFingerprint.empty()) {
        text << "declared-interface " << escapeField(record.declaredInterfaceFingerprint) << '\n';
    }
    text << "top-segments " << record.topLevelSegments << '\n';
    text << "function-graphs " << record.functionGraphs << '\n';
    for (const UnitGraphEffect &effect : record.effects) {
        const auto field = [](const std::string &bytes) {
            const std::string hex = hexOfBytes(bytes);
            return hex.empty() ? std::string("-") : hex;
        };
        text << "effect " << effect.localId << ' ' << (effect.exitTypeChanged ? 1 : 0) << ' '
             << field(effect.signature) << ' ' << field(effect.exitType) << ' '
             << field(effect.resources) << '\n';
    }
    std::vector<std::string> instances = record.genericInstances;
    std::sort(instances.begin(), instances.end());
    instances.erase(std::unique(instances.begin(), instances.end()), instances.end());
    for (const std::string &instance : instances) {
        text << "instance " << escapeField(instance) << '\n';
    }
    for (const std::string &warning : record.warnings) {
        text << "warning " << escapeField(warning) << '\n';
    }
    return text.str();
}

bool parseUnitRecord(std::string_view text, UnitRecord &record) {
    UnitRecord parsed;
    bool sawUnit      = false;
    bool sawInterface = false;
    bool sawSegments  = false;
    bool sawGraphs    = false;
    std::size_t start = 0;
    while (start < text.size()) {
        std::size_t end = text.find('\n', start);
        if (end == std::string_view::npos) {
            end = text.size();
        }
        std::string line(text.substr(start, end - start));
        start = end + 1;
        if (!line.empty() && line.back() == '\r') {
            line.pop_back();
        }
        if (line.empty()) {
            continue;
        }
        const std::size_t space = line.find(' ');
        if (space == std::string::npos || space == 0) {
            return false;
        }
        const std::string name  = line.substr(0, space);
        const std::string value = line.substr(space + 1);
        std::string field;
        if (name == "unit") {
            if (!unescapeField(value, field)) {
                return false;
            }
            parsed.unit = std::move(field);
            sawUnit     = true;
        } else if (name == "interface") {
            if (value != "-") {
                if (!unescapeField(value, field)) {
                    return false;
                }
                parsed.interfaceFingerprint = std::move(field);
            }
            sawInterface = true;
        } else if (name == "declared-interface") {
            if (value != "-") {
                if (!unescapeField(value, field)) {
                    return false;
                }
                parsed.declaredInterfaceFingerprint = std::move(field);
            }
        } else if (name == "effect") {
            std::istringstream fields(value);
            std::string idText;
            std::string movedText;
            std::string signatureHex;
            std::string exitHex;
            std::string resourcesHex;
            std::string extra;
            if (!(fields >> idText >> movedText >> signatureHex >> exitHex >> resourcesHex) ||
                (fields >> extra)) {
                return false;
            }
            std::int64_t localId = 0;
            if (!parseNumber(idText, localId) || localId < 0 ||
                localId > static_cast<std::int64_t>(0xFFFFFFFFu) ||
                (movedText != "0" && movedText != "1")) {
                return false;
            }
            const auto hexField = [](const std::string &token, std::string &bytes) {
                if (token == "-") {
                    bytes.clear();
                    return true;
                }
                return bytesOfHex(token, bytes);
            };
            UnitGraphEffect effect;
            effect.localId         = static_cast<std::uint32_t>(localId);
            effect.exitTypeChanged = movedText == "1";
            if (!hexField(signatureHex, effect.signature) || !hexField(exitHex, effect.exitType) ||
                !hexField(resourcesHex, effect.resources)) {
                return false;
            }
            parsed.effects.push_back(std::move(effect));
        } else if (name == "top-segments" || name == "function-graphs") {
            std::int64_t number = 0;
            if (!parseNumber(value, number) || number < 0) {
                return false;
            }
            if (name == "top-segments") {
                parsed.topLevelSegments = static_cast<std::uint32_t>(number);
                sawSegments             = true;
            } else {
                parsed.functionGraphs = static_cast<std::uint32_t>(number);
                sawGraphs             = true;
            }
        } else if (name == "instance") {
            if (!unescapeField(value, field)) {
                return false;
            }
            parsed.genericInstances.push_back(std::move(field));
        } else if (name == "warning") {
            if (!unescapeField(value, field)) {
                return false;
            }
            parsed.warnings.push_back(std::move(field));
        } else {
            return false;
        }
    }
    if (!sawUnit || !sawInterface || !sawSegments || !sawGraphs) {
        return false;
    }
    record = std::move(parsed);
    return true;
}

UnitCacheWrite
writeUnitCache(const UnitCacheKeys &keys, const UnitRecord &record, const std::string &body) {
    UnitCacheWrite result;
    if (!enabled()) {
        result.detail = "the switch is off";
        return result;
    }
    const std::string path = unitCachePath(keys.source);
    if (path.empty()) {
        result.detail = "the unit has no source path to cache beside";
        return result;
    }
    if (!body.empty()) {
        // The bytes are the body's format's, not this container's: a reader parses them before it
        // answers anything, so bytes that do not parse are a container no build can use.
        UnitBody parsed;
        std::string why;
        if (!decodeUnitBody(body, parsed, why)) {
            result.detail = "the unit's body is not one this format writes: " + why;
            return result;
        }
    }
    const std::string recordText = renderUnitRecord(record);
    try {
        const std::filesystem::path target = camel::utils::pathFromUtf8(path);
        std::error_code error;
        std::filesystem::create_directories(target.parent_path(), error);
        if (error) {
            result.detail = "the cache directory cannot be created";
            return result;
        }
        std::ostringstream header;
        header << kMagic << ' ' << kFormatVersion << '\n';
        header << "graph " << keys.graphFormatVersion << '\n';
        header << "options " << keys.optionsHash << '\n';
        header << "size " << keys.sourceSize << '\n';
        header << "mtime " << keys.sourceModifiedTicks << '\n';
        header << "digest " << (keys.sourceDigest.empty() ? std::string("-") : keys.sourceDigest)
               << '\n';
        header << "imports "
               << (keys.importsFingerprint.empty() ? std::string("-") : keys.importsFingerprint)
               << '\n';
        header << "compiler "
               << (keys.compilerFingerprint.empty() ? std::string("-") : keys.compilerFingerprint)
               << '\n';
        header << "record " << recordText.size() << '\n';
        // The unit's own bytes after the record, or `kNoPayload` when the caller has none: the
        // reader tells the two apart, and a body no load can take is still the unit's own bytes.
        header << "payload " << (body.empty() ? kNoPayload : body.size()) << '\n';

        const std::filesystem::path temporary =
            target.parent_path() /
            (target.filename().string() + ".tmp." + std::to_string(temporarySuffix()));
        {
            std::ofstream output(temporary, std::ios::binary | std::ios::trunc);
            if (!output.good()) {
                result.detail = "the temporary file cannot be opened";
                return result;
            }
            output << header.str() << '\n' << recordText;
            if (!body.empty()) {
                output.write(body.data(), static_cast<std::streamsize>(body.size()));
            }
            output.flush();
            if (!output.good()) {
                output.close();
                std::error_code ignored;
                std::filesystem::remove(temporary, ignored);
                result.detail = "the container cannot be written";
                return result;
            }
        }
        std::filesystem::rename(temporary, target, error);
        if (error) {
            std::error_code ignored;
            std::filesystem::remove(temporary, ignored);
            result.detail = "the container cannot be renamed into place";
            return result;
        }
        result.written = true;
        return result;
    } catch (const std::exception &) {
        result.written = false;
        result.detail  = "the container cannot be written";
        return result;
    }
}

bool unitIsCacheable(bool isEntry) { return !isEntry; }

std::uint32_t graphFormatVersion() {
    return (static_cast<std::uint32_t>(camel::runtime::kGraphBlockMajorVersion) << 16) |
           static_cast<std::uint32_t>(camel::runtime::kGraphBlockMinorVersion);
}

bool containerWouldBeReadBack(const UnitCacheKeys &keys, std::string &why) {
    // The reader compares every key below against the file. A build that cannot compute one of them
    // cannot write a container that a read of the same build will take, so the write is refused and
    // the sentence says which key it was -- not because a switch is off, but because the file would
    // be one nobody could accept.
    if (keys.source.empty()) {
        why = "the unit has no source path, so there is nowhere to put the container";
        return false;
    }
    if (isUnset(keys.compilerFingerprint)) {
        why = "the compiler's build fingerprint is not known: the install has no build-info.json "
              "saying which sources it was built from";
        return false;
    }
    if (isUnset(keys.importsFingerprint)) {
        why = "the imports' interface fingerprints are not computed for this unit: without them no "
              "container can be read back";
        return false;
    }
    if (keys.graphFormatVersion == 0) {
        why = "the graph format's version is not stated: this build writes no container it cannot "
              "read back";
        return false;
    }
    if (keys.optionsHash == 0) {
        why = "the front-end options are not hashed";
        return false;
    }
    return true;
}

std::vector<std::string> warningsToReplay(const UnitCacheReading &reading) {
    if (!reading.recordPresent) {
        return {};
    }
    if (reading.outcome != UnitCacheOutcome::Hit &&
        reading.outcome != UnitCacheOutcome::RecordOnly) {
        return {};
    }
    return reading.record.warnings;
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
    // What this build can say about itself without reading the unit: the install's own fingerprint
    // and the set of options that decide what the front end builds. The imports' fingerprints and
    // the graph format's version are not computed here -- see the note on the declaration.
    keys.compilerFingerprint = compilerFingerprintOfTheInstall();
    keys.optionsHash         = hashOfText(frontEndOptionsText());
    keys.graphFormatVersion  = graphFormatVersion();
    return keys;
}

void recordCacheReading(std::string_view moduleName, const UnitCacheReading &reading) {
    // The row says what the answer was, not how long deciding it took: `--time-phases` reads the
    // name of a `cache.*` row as the unit's fate. A miss carries the sentence that decided it
    // beside the unit's name, so a unit the builder does not even ask about says why.
    const std::string row = std::string("cache.") + std::string(outcomeName(reading.outcome));
    std::string detail(moduleName);
    if (reading.outcome != UnitCacheOutcome::Hit &&
        reading.outcome != UnitCacheOutcome::RecordOnly && !reading.detail.empty()) {
        detail += " (" + reading.detail + ")";
    }
    const camel::utils::phase::Scope scope(row, detail);
}

UnitCacheReading readBackUnit(std::string_view moduleName, const std::string &modulePath) {
    UnitCacheReading reading = readUnitCache(keysForUnit(modulePath));
    recordCacheReading(moduleName, reading);
    return reading;
}

UnitCacheOutcome recordReadBack(std::string_view moduleName, const std::string &modulePath) {
    return readBackUnit(moduleName, modulePath).outcome;
}

} // namespace camel::compile::cache