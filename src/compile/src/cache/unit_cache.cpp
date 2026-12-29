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

#include "camel/core/type/stable.h"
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
#include <memory>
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

/// The cache root `--cache-dir` names, empty for the `__cmc__` beside each source. Set before the
/// first unit is asked about and read by the read and the write path; no second switch for it.
std::string &cacheRoot() {
    static std::string root;
    return root;
}

/// The cache root, never the cache beside a source (`--cache-root-only`): a run under it starts
/// with no cache anywhere, which is what a test that must watch a cold unit write its container
/// names. Off unless that option is given; the write path never goes beside a source under a root
/// anyway.
std::atomic<bool> &rootOnlySwitch() {
    static std::atomic<bool> on{false};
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
        case '\t':
            escaped += "%09";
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
    return camel::core::type::encodeStableResources(resources, bytes, detail);
}

bool decodeUnitResources(
    std::string_view bytes, camel::core::sem::ResourceSignature &resources, std::string &detail) {
    return camel::core::type::decodeStableResources(bytes, resources, detail);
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

void setCacheRootOnly(bool on) { rootOnlySwitch().store(on, std::memory_order_release); }

bool cacheRootOnly() { return rootOnlySwitch().load(std::memory_order_acquire); }

namespace {
/// The container beside `source`: `__cmc__/<stem>.cmc` in its directory, whatever `--cache-dir`
/// names. An install pre-generates its standard library's caches here, so a run under a cache root
/// reads this one on a miss there; the name does not depend on the root, and the keys do not name
/// the source path, so the same container answers for any copy of the same bytes.
std::string besideSourceCachePath(const std::string &source) {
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
} // namespace

namespace {

/// The epoch a successful write of any container last moved, and the epoch each source last moved
/// at: a source's entry is absent until this run writes its container, which makes an image made
/// before that write stale the next time it is asked for. One compile is one thread; no lock is
/// taken here on purpose.
std::atomic<std::uint64_t> &writeEpochCounter() {
    static std::atomic<std::uint64_t> counter{0};
    return counter;
}

std::map<std::string, std::uint64_t> &writeEpochs() {
    static std::map<std::string, std::uint64_t> epochs;
    return epochs;
}

std::uint64_t writeEpochOf(const std::string &source) {
    const auto found = writeEpochs().find(source);
    return found == writeEpochs().end() ? 0 : found->second;
}

/// Moves the epoch of `source` after a container for it was written, so that no image made before
/// the write answers a read of the unit again.
void noteContainerWritten(const std::string &source) {
    writeEpochs()[source] = ++writeEpochCounter();
}

} // namespace

struct UnitCacheImage {
    /// A number field of the header, parsed the first time a read asks for it. `detail` is the
    /// sentence a failed parse answers with.
    struct Number {
        bool parsed        = false;
        bool ok            = false;
        std::int64_t value = 0;
        std::string detail;
    };

    std::string cacheRootAtCreation;
    bool rootOnlyAtCreation       = false;
    std::uint64_t epochAtCreation = 0;

    /// False when the lookup or the part of the header before the keys stopped the read: the answer
    /// is then `earlyOutcome` and `earlyDetail`, the same for every key.
    bool usable                   = false;
    UnitCacheOutcome earlyOutcome = UnitCacheOutcome::NoFile;
    std::string earlyDetail;

    std::string path;
    std::map<std::string, std::string> fields;
    /// The whole container, read once, so that every later question is asked of the same bytes.
    std::string bytes;
    std::size_t recordOffset = 0;

    Number size;
    Number modified;
    Number graph;
    Number options;
    Number payload;
    Number recordCount;

    /// The record decode: attempted once per image, whether it succeeded or not.
    bool recordAttempted = false;
    bool recordOk        = false;
    std::string recordDetail;
    UnitRecord record;

    /// The body decode: attempted once per image, whether it succeeded or not.
    bool bodyAttempted = false;
    bool bodyOk        = false;
    std::string bodyDetail;
    std::string bodyBytes;
    UnitBody body;
};

struct UnitCacheImages::Impl {
    std::map<std::string, std::unique_ptr<UnitCacheImage>> images;
};

namespace {

/// Reads the container of `source` into `image`, which is first cleared to an image with nothing
/// read yet. The lookup is the one the read has always made -- the path in the cache root first,
/// then the one beside the source -- and the bytes are read whole, once. A failed lookup or a
/// header the part before the keys refuses becomes the image's early answer, not a return, so that
/// the answer is kept like any other and the file is not looked at again until this source is
/// written or the images are dropped.
void readContainerInto(UnitCacheImage &image, const std::string &source) {
    image                     = UnitCacheImage();
    image.cacheRootAtCreation = cacheRoot();
    image.rootOnlyAtCreation  = rootOnlySwitch().load(std::memory_order_acquire);
    image.epochAtCreation     = writeEpochOf(source);

    std::string path = unitCachePath(source);
    if (path.empty()) {
        image.earlyOutcome = UnitCacheOutcome::NoFile;
        image.earlyDetail  = "the unit has no source path to cache beside";
        return;
    }
    const bool underRoot = !image.cacheRootAtCreation.empty();
    const bool rootOnly  = underRoot && image.rootOnlyAtCreation;
    std::error_code error;
    bool found = std::filesystem::exists(camel::utils::pathFromUtf8(path), error) && !error;
    if (!found && underRoot && !rootOnly) {
        // A miss under the cache root reads the container beside the source, and only reads it: an
        // install pre-generates its standard library's caches there and the root stays the one
        // place this run writes. Every key is checked the same way whichever file answered, so a
        // container another build wrote is a miss and the unit is compiled and written under the
        // root.
        const std::string beside = besideSourceCachePath(source);
        std::error_code besideError;
        if (!beside.empty() && beside != path &&
            std::filesystem::exists(camel::utils::pathFromUtf8(beside), besideError) &&
            !besideError) {
            path  = beside;
            found = true;
        }
    }
    if (!found) {
        image.earlyOutcome = UnitCacheOutcome::NoFile;
        image.earlyDetail  = !underRoot ? "no cache file beside the source"
                             : rootOnly
                                 ? "no cache file in the cache directory"
                                 : "no cache file in the cache directory or beside the source";
        return;
    }
    image.path = path;
    std::ifstream input(camel::utils::pathFromUtf8(path), std::ios::binary);
    if (!input.good()) {
        image.earlyOutcome = UnitCacheOutcome::Unreadable;
        image.earlyDetail  = "the cache file cannot be opened";
        return;
    }
    image.bytes.assign((std::istreambuf_iterator<char>(input)), std::istreambuf_iterator<char>());
    if (input.bad()) {
        image.earlyOutcome = UnitCacheOutcome::Unreadable;
        image.earlyDetail  = "the cache file cannot be read";
        return;
    }
    camel::utils::phase::count("cache.record.reads", 1);

    // The header: the magic line, then one `name value` line per field up to the first empty line;
    // what follows is the record and the unit's own bytes.
    std::size_t cursor  = 0;
    const auto nextLine = [&image, &cursor](std::string &line) -> bool {
        if (cursor >= image.bytes.size()) {
            return false;
        }
        const std::size_t newline = image.bytes.find('\n', cursor);
        if (newline == std::string::npos) {
            line.assign(image.bytes, cursor, std::string::npos);
            cursor = image.bytes.size();
        } else {
            line.assign(image.bytes, cursor, newline - cursor);
            cursor = newline + 1;
        }
        if (!line.empty() && line.back() == '\r') {
            line.pop_back();
        }
        return true;
    };

    std::string line;
    if (!nextLine(line)) {
        image.earlyOutcome = UnitCacheOutcome::Unreadable;
        image.earlyDetail  = "the cache file is empty";
        return;
    }
    std::string magic;
    std::uint32_t version = 0;
    if (!parseMagicLine(line, magic, version)) {
        image.earlyOutcome = UnitCacheOutcome::BadMagic;
        image.earlyDetail  = "the first line is not a magic and a version";
        return;
    }
    if (magic != kMagic) {
        image.earlyOutcome = UnitCacheOutcome::BadMagic;
        image.earlyDetail = "the file starts with '" + magic + "', not with " + std::string(kMagic);
        return;
    }
    if (version != kFormatVersion) {
        image.earlyOutcome = UnitCacheOutcome::BadVersion;
        image.earlyDetail  = "container version " + std::to_string(version) +
                             ", and this build reads " + std::to_string(kFormatVersion);
        return;
    }

    std::map<std::string, std::string> fields;
    while (nextLine(line)) {
        if (line.empty()) {
            break; // the header ends at the first empty line; what follows is the unit's bytes
        }
        std::string name;
        std::string value;
        if (!parseFieldLine(line, name, value)) {
            image.earlyOutcome = UnitCacheOutcome::Unreadable;
            image.earlyDetail  = "a header line is not a name and a value";
            return;
        }
        fields.insert_or_assign(std::move(name), std::move(value));
    }
    for (const char *required :
         {"graph",
          "options",
          "size",
          "mtime",
          "digest",
          "imports",
          "compiler",
          "record",
          "payload"}) {
        if (fields.find(required) == fields.end()) {
            image.earlyOutcome = UnitCacheOutcome::Unreadable;
            image.earlyDetail  = std::string("the header carries no '") + required + "' field";
            return;
        }
    }
    image.fields       = std::move(fields);
    image.recordOffset = cursor;
    image.usable       = true;
}

/// The number field `name` in `slot`, parsed once: a failed parse is remembered with `detail`, and
/// a later read gets the same answer without parsing the field again.
bool numberOf(
    UnitCacheImage &image, UnitCacheImage::Number &slot, const char *name, const char *detail) {
    if (!slot.parsed) {
        slot.parsed = true;
        slot.ok     = parseNumber(fieldOf(image.fields, name), slot.value);
        if (!slot.ok) {
            slot.detail = detail;
        }
    }
    return slot.ok;
}

/// The record, decoded once per image. The count is counted on the attempt, not on success: what
/// the counter answers is how many times the bytes were made a record.
bool decodeRecordOf(UnitCacheImage &image) {
    if (!image.recordAttempted) {
        image.recordAttempted = true;
        const std::string_view text(
            image.bytes.data() + image.recordOffset,
            static_cast<std::size_t>(image.recordCount.value));
        image.recordOk = parseUnitRecord(text, image.record);
        if (!image.recordOk) {
            image.recordDetail = "the record is not one this format writes";
        }
        camel::utils::phase::count("cache.record.decoded", 1);
    }
    return image.recordOk;
}

/// The body, decoded once per image, in the same way as the record.
bool decodeBodyOf(UnitCacheImage &image) {
    if (!image.bodyAttempted) {
        image.bodyAttempted = true;
        const std::size_t start =
            image.recordOffset + static_cast<std::size_t>(image.recordCount.value);
        image.bodyBytes.assign(image.bytes, start, static_cast<std::size_t>(image.payload.value));
        std::string why;
        image.bodyOk = decodeUnitBody(image.bodyBytes, image.body, why);
        if (!image.bodyOk) {
            image.bodyDetail = "the unit's body is not one this format writes: " + why;
        }
        camel::utils::phase::count("cache.body.decoded", 1);
    }
    return image.bodyOk;
}

/// Whether `image` may no longer answer for `source`: the run wrote its container since the image
/// was made, or the cache root the read looks under moved.
bool imageIsStale(const UnitCacheImage &image, const std::string &source) {
    return image.epochAtCreation != writeEpochOf(source) ||
           image.cacheRootAtCreation != cacheRoot() ||
           image.rootOnlyAtCreation != rootOnlySwitch().load(std::memory_order_acquire);
}

} // namespace

UnitCacheImage *imageForSource(UnitCacheImages &images, const std::string &source) {
    std::map<std::string, std::unique_ptr<UnitCacheImage>> &kept = images.impl_->images;
    const auto found                                             = kept.find(source);
    if (found == kept.end()) {
        auto created = std::make_unique<UnitCacheImage>();
        readContainerInto(*created, source);
        return kept.emplace(source, std::move(created)).first->second.get();
    }
    if (imageIsStale(*found->second, source)) {
        readContainerInto(*found->second, source);
    }
    return found->second.get();
}

UnitCacheImages::UnitCacheImages() : impl_(std::make_unique<Impl>()) {}
UnitCacheImages::~UnitCacheImages()                                      = default;
UnitCacheImages::UnitCacheImages(UnitCacheImages &&) noexcept            = default;
UnitCacheImages &UnitCacheImages::operator=(UnitCacheImages &&) noexcept = default;

void UnitCacheImages::forget(const std::string &source) { impl_->images.erase(source); }

void UnitCacheImages::clear() { impl_->images.clear(); }

std::string unitCachePath(const std::string &source) {
    const std::filesystem::path path = asPath(source);
    if (path.empty() || path.filename().empty()) {
        return std::string();
    }
    if (!cacheRoot().empty()) {
        // Two units with the same stem in different directories get two files; the suffix is taken
        // from the source path the run named, so the path is stable across runs that name it the
        // same way.
        const std::string stem   = path.stem().string();
        const std::string suffix = camel::utils::sha256Hex(source).substr(0, 8);
        return camel::utils::pathToUtf8(asPath(cacheRoot()) / (stem + "-" + suffix + ".cmc"));
    }
    return besideSourceCachePath(source);
}

void setCacheDirectory(const std::string &directory) { cacheRoot() = directory; }

const std::string &cacheDirectory() { return cacheRoot(); }

bool prepareCacheDirectory(const std::string &directory, std::string &detail) {
    if (directory.empty()) {
        detail = "the cache directory has no name";
        return false;
    }
    const std::filesystem::path root = asPath(directory);
    std::error_code error;
    std::filesystem::create_directories(root, error);
    if (error || !std::filesystem::is_directory(root, error) || error) {
        detail = "the cache directory cannot be created";
        return false;
    }
    // A probe file proves the directory can be written before any unit is looked at; a failure is
    // an error naming the path, not a cache quietly turned off.
    const std::filesystem::path probe = root / (".probe-" + std::to_string(temporarySuffix()));
    {
        std::ofstream output(probe, std::ios::binary | std::ios::trunc);
        if (!output.good()) {
            detail = "the cache directory cannot be written";
            return false;
        }
        output << "camel module cache\n";
        output.flush();
        if (!output.good()) {
            output.close();
            std::error_code ignored;
            std::filesystem::remove(probe, ignored);
            detail = "the cache directory cannot be written";
            return false;
        }
    }
    std::error_code ignored;
    std::filesystem::remove(probe, ignored);
    return true;
}

static UnitCacheReading
readUnitCacheWith(const UnitCacheKeys &keys, bool checkImports, UnitCacheImages *images) {
    if (!enabled()) {
        return miss(UnitCacheOutcome::Disabled, "the switch is off");
    }
    std::unique_ptr<UnitCacheImage> own;
    UnitCacheImage *image = nullptr;
    if (images != nullptr) {
        image = imageForSource(*images, keys.source);
    } else {
        // No images: the call gets an image of its own, so every call reads and decodes the file
        // again and a caller that asks one question sees the file as it is now.
        own = std::make_unique<UnitCacheImage>();
        readContainerInto(*own, keys.source);
        image = own.get();
    }
    if (!image->usable) {
        return miss(image->earlyOutcome, image->earlyDetail);
    }

    // The keys, in the order the design lists them. The source comes first, in two stages: while
    // the size and the time both agree the source is taken as unchanged and its bytes are never
    // read -- that read is the cost a valid cache exists to avoid -- and only when one of them
    // moved is the content compared. A file that was touched, copied or checked out again keeps
    // its unit; only a content that moved refuses it. A container that carries no digest cannot
    // excuse a moved size or time, because nothing here could show that the content stayed.
    if (!numberOf(*image, image->size, "size", "the source size or time is not a number") ||
        !numberOf(*image, image->modified, "mtime", "the source size or time is not a number")) {
        return miss(UnitCacheOutcome::Unreadable, "the source size or time is not a number");
    }
    const std::int64_t size          = image->size.value;
    const std::int64_t modifiedTicks = image->modified.value;
    // A tick is not a count of anything: the clock's epoch can lie after the filesystem's, and a
    // file older than the epoch then has a negative tick, as every source here does. The marker of
    // a key nobody computed is the value `UnitCacheKeys` gives it, -1, and that alone: a sign test
    // would read a real time as "not computed" and take a moved source for an unchanged one.
    const bool sizeMoved = keys.sourceSize != -1 && size != keys.sourceSize;
    const bool timeMoved =
        keys.sourceModifiedTicks != -1 && modifiedTicks != keys.sourceModifiedTicks;
    if (sizeMoved || timeMoved) {
        const std::string stored = fieldOf(image->fields, "digest");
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
    if (checkImports) {
        if (isUnset(keys.importsFingerprint)) {
            return miss(
                UnitCacheOutcome::KeyUnavailable,
                "the imports' interface fingerprints were not computed for this read");
        }
        if (fieldOf(image->fields, "imports") != keys.importsFingerprint) {
            return miss(UnitCacheOutcome::KeyMismatch, "an imported unit's interface moved");
        }
    }
    if (isUnset(keys.compilerFingerprint)) {
        return miss(
            UnitCacheOutcome::KeyUnavailable,
            "no compiler fingerprint is computed in this tree");
    }
    if (fieldOf(image->fields, "compiler") != keys.compilerFingerprint) {
        return miss(
            UnitCacheOutcome::KeyMismatch,
            "the compiler that wrote the unit is not this one");
    }
    if (!numberOf(
            *image,
            image->graph,
            "graph",
            "the graph format or the options are not numbers") ||
        !numberOf(
            *image,
            image->options,
            "options",
            "the graph format or the options are not numbers")) {
        return miss(
            UnitCacheOutcome::Unreadable,
            "the graph format or the options are not numbers");
    }
    const std::int64_t graphFormat = image->graph.value;
    const std::int64_t optionsHash = image->options.value;
    if (keys.graphFormatVersion == 0 || keys.optionsHash == 0) {
        return miss(UnitCacheOutcome::KeyUnavailable, "a key this read needs was not computed");
    }
    if (static_cast<std::uint32_t>(graphFormat) != keys.graphFormatVersion) {
        return miss(UnitCacheOutcome::KeyMismatch, "the graph format moved");
    }
    if (static_cast<std::uint32_t>(optionsHash) != keys.optionsHash) {
        return miss(UnitCacheOutcome::KeyMismatch, "the front-end options moved");
    }

    if (!numberOf(*image, image->payload, "payload", "the payload count is not a number")) {
        return miss(UnitCacheOutcome::Unreadable, "the payload count is not a number");
    }
    const std::int64_t payload = image->payload.value;

    // The record sits between the header and the unit's own bytes.
    if (!numberOf(
            *image,
            image->recordCount,
            "record",
            "the record count is not a positive number") ||
        image->recordCount.value <= 0) {
        return miss(UnitCacheOutcome::Unreadable, "the record count is not a positive number");
    }
    const std::int64_t recordBytes = image->recordCount.value;
    if (static_cast<std::size_t>(recordBytes) > image->bytes.size() - image->recordOffset) {
        return miss(UnitCacheOutcome::Unreadable, "the file ends inside the record");
    }
    if (!decodeRecordOf(*image)) {
        return miss(UnitCacheOutcome::Unreadable, image->recordDetail);
    }

    UnitCacheReading reading;
    reading.record        = image->record;
    reading.recordPresent = true;
    reading.importsKey    = fieldOf(image->fields, "imports");
    if (payload > 0) {
        // The unit's own bytes sit after the record: the body `unit_body.h` formats, which is what
        // a load would take. It is decoded even though nothing here loads it, because a container
        // whose body does not parse is one no build wrote, and answering a load over it would hide
        // that.
        if (payload > kBodyCeiling) {
            return miss(
                UnitCacheOutcome::Unreadable,
                "the payload count is larger than a unit's body can be: " +
                    std::to_string(payload));
        }
        const std::size_t bodyStart = image->recordOffset + static_cast<std::size_t>(recordBytes);
        if (static_cast<std::size_t>(payload) > image->bytes.size() - bodyStart) {
            return miss(UnitCacheOutcome::Unreadable, "the file ends inside the unit's body");
        }
        if (!decodeBodyOf(*image)) {
            return miss(UnitCacheOutcome::Unreadable, image->bodyDetail);
        }
        reading.bodyBytes   = image->bodyBytes;
        reading.body        = image->body;
        reading.bodyPresent = true;
        if (!reading.record.hasBody) {
            // A declaration-only record stands for the unit's declarations alone; its payload is
            // the record's empty body and holds no graph. A container whose declaration-only
            // record carries graphs is one no build wrote.
            if (!reading.body.graphs.empty() || reading.body.segmentCount != 0) {
                return miss(
                    UnitCacheOutcome::Unreadable,
                    "the record says the container carries no unit body and its payload holds "
                    "graphs");
            }
            reading.outcome = UnitCacheOutcome::RecordOnly;
            reading.detail  = "the record declares the unit and carries no body: a read that needs "
                              "the unit's function bodies is a miss and compiles its source";
            return reading;
        }
        reading.outcome = UnitCacheOutcome::Hit;
        reading.detail = "the keys agree, the record and a unit body this build can load are there";
        return reading;
    }
    // Every key agrees and the unit's record is there. A record whose `bodies` flag says it
    // carries the unit's bodies cannot stand without them: a container that says so and holds
    // none is one no build wrote.
    if (reading.record.hasBody) {
        return miss(
            UnitCacheOutcome::Unreadable,
            "the record says the container carries the unit's bodies and it carries none");
    }
    reading.outcome = UnitCacheOutcome::RecordOnly;
    reading.detail  = "the keys agree and the record is there; no unit body is written under "
                      "these keys";
    return reading;
}

UnitCacheReading readUnitCache(const UnitCacheKeys &keys, UnitCacheImages *images) {
    return readUnitCacheWith(keys, true, images);
}

UnitCacheReading readUnitCacheBeforeImports(const UnitCacheKeys &keys, UnitCacheImages *images) {
    return readUnitCacheWith(keys, false, images);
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
    if (!record.declaredInterface.empty()) {
        const std::string hex = hexOfBytes(record.declaredInterface);
        text << "declared-interface-bytes " << (hex.empty() ? std::string("-") : hex) << '\n';
    }
    for (const std::string &import : record.imports) {
        text << "import " << escapeField(import) << '\n';
    }
    for (const std::string &unit : record.importUnits) {
        text << "import-unit " << escapeField(unit) << '\n';
    }
    text << "top-segments " << record.topLevelSegments << '\n';
    text << "function-graphs " << record.functionGraphs << '\n';
    text << "bodies " << (record.hasBody ? 1 : 0) << '\n';
    for (const UnitGraphEffect &effect : record.effects) {
        const auto field = [](const std::string &bytes) {
            const std::string hex = hexOfBytes(bytes);
            return hex.empty() ? std::string("-") : hex;
        };
        text << "effect " << effect.localId << ' ' << (effect.exitTypeChanged ? 1 : 0) << ' '
             << field(effect.signature) << ' ' << field(effect.exitType) << ' '
             << field(effect.resources) << ' ' << (effect.freelyArranged ? 1 : 0) << '\n';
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
    {
        // One `tag` line per tag the unit declares, in the order their names sort: a record built
        // two ways writes the same bytes. Every field is hex (or `-` for empty), so a written
        // condition or parameter type with spaces in it stays one token.
        std::vector<const UnitRecord::TagDecl *> tags;
        tags.reserve(record.tags.size());
        for (const UnitRecord::TagDecl &tag : record.tags) {
            tags.push_back(&tag);
        }
        std::sort(tags.begin(), tags.end(), [](const auto *a, const auto *b) {
            return a->ident < b->ident;
        });
        const auto hexField = [](const std::string &bytes) {
            const std::string hex = hexOfBytes(bytes);
            return hex.empty() ? std::string("-") : hex;
        };
        for (const UnitRecord::TagDecl *tag : tags) {
            text << "tag " << hexField(tag->ident) << ' ' << static_cast<unsigned>(tag->on);
            text << ' ' << (tag->exported ? 1 : 0);
            text << ' ' << tag->typeParams.size();
            for (const std::string &name : tag->typeParams) {
                text << ' ' << hexField(name);
            }
            text << ' ' << tag->functionTypeParams.size();
            for (const std::string &name : tag->functionTypeParams) {
                text << ' ' << hexField(name);
            }
            text << ' ' << hexField(tag->when);
            text << ' ' << tag->aliases.size();
            for (const std::string &alias : tag->aliases) {
                text << ' ' << hexField(alias);
            }
            text << ' ' << tag->params.size();
            for (const UnitRecord::TagParam &param : tag->params) {
                text << ' ' << hexField(param.name) << ' ' << hexField(param.type) << ' '
                     << static_cast<unsigned>(param.kind) << ' ' << hexField(param.valueType);
            }
            text << '\n';
        }
    }
    {
        // One `rule` line per rule the unit registers, by identity: the module key, the rule's
        // name in it, the head as written, whether that head is an operator token, the operand
        // count and the operator URIs the head resolved to. Written in a fixed order, so two
        // records of one unit's rules write the same bytes, and never as a rule table number: the
        // number a program gives a rule is its own order, not a fact another program reads.
        std::vector<const UnitRecord::RuleRow *> rows;
        rows.reserve(record.rules.size());
        for (const UnitRecord::RuleRow &row : record.rules) {
            rows.push_back(&row);
        }
        std::sort(rows.begin(), rows.end(), [](const auto *a, const auto *b) {
            if (a->module != b->module) {
                return a->module < b->module;
            }
            if (a->name != b->name) {
                return a->name < b->name;
            }
            if (a->arity != b->arity) {
                return a->arity < b->arity;
            }
            if (a->operatorUris != b->operatorUris) {
                return a->operatorUris < b->operatorUris;
            }
            if (a->head != b->head) {
                return a->head < b->head;
            }
            return a->operatorHead < b->operatorHead;
        });
        const auto hexField = [](const std::string &bytes) {
            const std::string hex = hexOfBytes(bytes);
            return hex.empty() ? std::string("-") : hex;
        };
        for (const UnitRecord::RuleRow *row : rows) {
            text << "rule " << hexField(row->module) << ' ' << hexField(row->name) << ' '
                 << hexField(row->head) << ' ' << (row->operatorHead ? 1 : 0) << ' ' << row->arity
                 << ' ' << row->operatorUris.size();
            for (const std::string &uri : row->operatorUris) {
                text << ' ' << hexField(uri);
            }
            text << '\n';
        }
    }
    return text.str();
}

bool parseUnitRecord(std::string_view text, UnitRecord &record) {
    UnitRecord parsed;
    bool sawUnit      = false;
    bool sawInterface = false;
    bool sawSegments  = false;
    bool sawGraphs    = false;
    bool sawBodies    = false;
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
        } else if (name == "declared-interface-bytes") {
            if (value != "-") {
                if (!bytesOfHex(value, parsed.declaredInterface)) {
                    return false;
                }
            }
        } else if (name == "import") {
            if (!unescapeField(value, field)) {
                return false;
            }
            parsed.imports.push_back(std::move(field));
        } else if (name == "import-unit") {
            if (!unescapeField(value, field)) {
                return false;
            }
            parsed.importUnits.push_back(std::move(field));
        } else if (name == "effect") {
            std::istringstream fields(value);
            std::string idText;
            std::string movedText;
            std::string signatureHex;
            std::string exitHex;
            std::string resourcesHex;
            std::string freelyText;
            std::string extra;
            if (!(fields >> idText >> movedText >> signatureHex >> exitHex >> resourcesHex >>
                  freelyText)) {
                return false;
            }
            if ((freelyText != "0" && freelyText != "1") || (fields >> extra)) {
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
            effect.freelyArranged  = freelyText == "1";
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
        } else if (name == "bodies") {
            if (value != "0" && value != "1") {
                return false;
            }
            parsed.hasBody = value == "1";
            sawBodies      = true;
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
        } else if (name == "tag") {
            // `tag <ident> <on> <exported> <type-param count> <name...> <function-type-param
            //  count> <name...> <when> <alias count> <alias...> <param count>
            //  <name> <type> <kind> <value type>` per parameter. Every field but the four counts,
            // the position, the exported flag and the kind is hex, `-` for empty; a token the line
            // lacks, a count the line cannot hold, or an exported flag other than 0 or 1 makes the
            // line not one this format writes.
            std::istringstream stream(value);
            const auto hexToken = [](const std::string &token, std::string &out) {
                if (token == "-") {
                    out.clear();
                    return true;
                }
                return bytesOfHex(token, out);
            };
            const auto countToken = [](const std::string &token, std::size_t &count) {
                std::int64_t number = 0;
                if (!parseNumber(token, number) || number < 0) {
                    return false;
                }
                count = static_cast<std::size_t>(number);
                return true;
            };
            const auto readCount = [&stream, &countToken](std::size_t &count) {
                std::string token;
                return static_cast<bool>(stream >> token) && countToken(token, count);
            };
            const auto readHex = [&stream, &hexToken](std::string &out) {
                std::string token;
                return static_cast<bool>(stream >> token) && hexToken(token, out);
            };
            UnitRecord::TagDecl tag;
            std::string token;
            std::size_t count = 0;
            if (!(stream >> token) || !hexToken(token, tag.ident) || tag.ident.empty()) {
                return false;
            }
            if (!(stream >> token) || !countToken(token, count) || count > 255) {
                return false;
            }
            tag.on = static_cast<std::uint8_t>(count);
            if (!(stream >> token) || (token != "0" && token != "1")) {
                return false;
            }
            tag.exported = token == "1";
            // A count is read as a number and its items are read one by one: a count the line
            // cannot hold runs out of tokens at the first item a token is missing, and no
            // allocation is made from the count alone.
            const auto readName = [&readHex](std::string &out) {
                return readHex(out) && !out.empty();
            };
            if (!readCount(count)) {
                return false;
            }
            for (std::size_t i = 0; i < count; ++i) {
                std::string entry;
                if (!readName(entry)) {
                    return false;
                }
                tag.typeParams.push_back(std::move(entry));
            }
            if (!readCount(count)) {
                return false;
            }
            for (std::size_t i = 0; i < count; ++i) {
                std::string entry;
                if (!readName(entry)) {
                    return false;
                }
                tag.functionTypeParams.push_back(std::move(entry));
            }
            if (!readHex(tag.when)) {
                return false;
            }
            if (!readCount(count)) {
                return false;
            }
            for (std::size_t i = 0; i < count; ++i) {
                std::string entry;
                if (!readName(entry)) {
                    return false;
                }
                tag.aliases.push_back(std::move(entry));
            }
            if (!readCount(count)) {
                return false;
            }
            for (std::size_t i = 0; i < count; ++i) {
                UnitRecord::TagParam param;
                if (!readName(param.name) || !readHex(param.type)) {
                    return false;
                }
                std::size_t kind = 0;
                if (!(stream >> token) || !countToken(token, kind) || kind > 3) {
                    return false;
                }
                param.kind = static_cast<std::uint8_t>(kind);
                if (!readHex(param.valueType)) {
                    return false;
                }
                if ((param.kind == 0) != !param.valueType.empty()) {
                    return false;
                }
                tag.params.push_back(std::move(param));
            }
            if (static_cast<bool>(stream >> token)) {
                return false;
            }
            parsed.tags.push_back(std::move(tag));
        } else if (name == "rule") {
            // `rule <module> <name> <head> <operator head> <arity> <URI count> <hex URI...>`
            // carries one rule the unit registers, by identity and never by a rule table number.
            // Every text field is hex (or `-` for an empty one); the operator-head flag is 0 or 1;
            // the operand count and the URI count are decimal; a token the line lacks, a flag
            // other than 0 or 1, or a trailing token makes the line not one this format writes.
            std::istringstream stream(value);
            std::string token;
            const auto hexToken = [](const std::string &text, std::string &out) {
                if (text == "-") {
                    out.clear();
                    return true;
                }
                return bytesOfHex(text, out);
            };
            const auto countToken = [](const std::string &text, std::uint32_t &out) {
                if (text.empty() || text.size() > 10) {
                    return false;
                }
                std::uint64_t number = 0;
                for (const char c : text) {
                    if (c < '0' || c > '9') {
                        return false;
                    }
                    number = number * 10 + static_cast<std::uint64_t>(c - '0');
                }
                if (number > 0xFFFFFFFFull) {
                    return false;
                }
                out = static_cast<std::uint32_t>(number);
                return true;
            };
            UnitRecord::RuleRow row;
            std::uint32_t count = 0;
            std::string flag;
            if (!(stream >> token) || !hexToken(token, row.module) || row.module.empty() ||
                !(stream >> token) || !hexToken(token, row.name) || row.name.empty() ||
                !(stream >> token) || !hexToken(token, row.head) || !(stream >> flag) ||
                (flag != "0" && flag != "1") || !(stream >> token) ||
                !countToken(token, row.arity) || !(stream >> token) || !countToken(token, count)) {
                return false;
            }
            row.operatorHead = flag == "1";
            // The operator-head flag is read above before the tokens that follow it; the count is
            // `count` and the loop below reads exactly that many URIs, never allocating from the
            // count alone.
            for (std::uint32_t i = 0; i < count; ++i) {
                std::string uri;
                if (!(stream >> token) || !hexToken(token, uri)) {
                    return false;
                }
                row.operatorUris.push_back(std::move(uri));
            }
            if (static_cast<bool>(stream >> token)) {
                return false;
            }
            parsed.rules.push_back(std::move(row));
        } else {
            return false;
        }
    }
    if (!sawUnit || !sawInterface || !sawSegments || !sawGraphs || !sawBodies) {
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
        // The record and the payload say the same thing: a declaration-only record carries a body
        // with no graph. A record that carries the unit's bodies takes the body it was given.
        if (!record.hasBody && (!parsed.graphs.empty() || parsed.segmentCount != 0)) {
            result.detail = "the record says the container carries no unit body and the body given "
                            "holds graphs";
            return result;
        }
    } else if (record.hasBody) {
        result.detail = "the record says it carries the unit's bodies and no body was given";
        return result;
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
        // The source's content digest is taken here, on the thread that writes the container: a
        // compile does not read the source for a digest it would only store, and the read that
        // meets a moved time or size is the one that must not open the source when the bytes
        // stood still. A caller that has the digest hands it over in `keys.sourceDigest`.
        std::string sourceDigest = keys.sourceDigest;
        if (sourceDigest.empty()) {
            // The digest describes the source the unit was built from, which is the source at
            // the stamp the keys carry. A source that moved while the unit was built would
            // otherwise be stored under the old stamp with the new bytes' digest, and the next
            // read would take this unit for the new source.
            std::int64_t size          = -1;
            std::int64_t modifiedTicks = -1;
            if (statSource(asPath(keys.source), size, modifiedTicks) && size == keys.sourceSize &&
                modifiedTicks == keys.sourceModifiedTicks) {
                sourceDigest = digestOfSource(asPath(keys.source));
            }
        }
        std::ostringstream header;
        header << kMagic << ' ' << kFormatVersion << '\n';
        header << "graph " << keys.graphFormatVersion << '\n';
        header << "options " << keys.optionsHash << '\n';
        header << "size " << keys.sourceSize << '\n';
        header << "mtime " << keys.sourceModifiedTicks << '\n';
        header << "digest " << (sourceDigest.empty() ? std::string("-") : sourceDigest) << '\n';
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
        // A container this run wrote is never answered from an image read before it: the source's
        // epoch moves so the next read of the unit looks at the file again.
        noteContainerWritten(keys.source);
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

namespace {

/// One range of a warning document: `{"start":{"line":..,"character":..},"end":{..}}`.
bool decodeDocumentRange(const nlohmann::json &range, camel::core::error::CharRange &out) {
    if (!range.is_object()) {
        return false;
    }
    const auto start = range.find("start");
    const auto end   = range.find("end");
    if (start == range.end() || end == range.end() || !start->is_object() || !end->is_object()) {
        return false;
    }
    const auto position = [](const nlohmann::json &place, camel::core::error::CharPos &at) {
        const auto line   = place.find("line");
        const auto column = place.find("character");
        if (line == place.end() || column == place.end() || !line->is_number_unsigned() ||
            !column->is_number_unsigned()) {
            return false;
        }
        at.line      = line->get<std::size_t>();
        at.character = column->get<std::size_t>();
        return true;
    };
    return position(*start, out.start) && position(*end, out.end);
}

/// The document one recorded warning is, back as the diagnostic its compile made. Every field is
/// read with its type checked: a document this build did not write is refused, never half taken.
bool decodeWarningJson(const nlohmann::json &doc, camel::core::error::Diagnostic &out) {
    using namespace camel::core::error;
    if (!doc.is_object()) {
        return false;
    }
    Diagnostic warning;
    const std::string codeText = doc.value("code", std::string());
    if (codeText.size() != 10 || codeText[0] != '0' || (codeText[1] != 'x' && codeText[1] != 'X')) {
        return false;
    }
    std::uint32_t code = 0;
    for (std::size_t i = 2; i < codeText.size(); ++i) {
        const char c      = codeText[i];
        std::uint32_t hex = 0;
        if (c >= '0' && c <= '9') {
            hex = static_cast<std::uint32_t>(c - '0');
        } else if (c >= 'a' && c <= 'f') {
            hex = static_cast<std::uint32_t>(c - 'a' + 10);
        } else if (c >= 'A' && c <= 'F') {
            hex = static_cast<std::uint32_t>(c - 'A' + 10);
        } else {
            return false;
        }
        code = (code << 4) | hex;
    }
    warning.type               = extractDiagType(code);
    warning.specific           = extractSpecific(code);
    const std::string severity = doc.value("severity", std::string());
    if (severity == "Error") {
        warning.severity = Severity::Error;
    } else if (severity == "Warn") {
        warning.severity = Severity::Warn;
    } else if (severity == "Info") {
        warning.severity = Severity::Info;
    } else if (severity == "Hint") {
        warning.severity = Severity::Hint;
    } else {
        return false;
    }
    warning.message = doc.value("message", std::string());
    CharRange range;
    const auto rangeIt = doc.find("range");
    if (rangeIt == doc.end() || !decodeDocumentRange(*rangeIt, range)) {
        return false;
    }
    warning.range   = range;
    const auto data = doc.find("data");
    if (data == doc.end() || !data->is_object()) {
        return false;
    }
    warning.name          = data->value("name", std::string());
    warning.stage         = data->value("stage", std::string());
    warning.moduleName    = data->value("moduleName", std::string());
    warning.modulePath    = data->value("modulePath", std::string());
    warning.suggestion    = data->value("suggestion", std::string());
    warning.relatedElided = data->value("relatedElided", false);
    warning.promoted      = data->value("promotedFromWarning", false);
    if (const auto notes = data->find("notes"); notes != data->end() && notes->is_array()) {
        for (const auto &note : *notes) {
            if (!note.is_string()) {
                return false;
            }
            warning.notes.push_back(note.get<std::string>());
        }
    }
    if (const auto fixes = data->find("fixes"); fixes != data->end() && fixes->is_array()) {
        for (const auto &fix : *fixes) {
            if (!fix.is_object()) {
                return false;
            }
            DiagFix entry;
            entry.title      = fix.value("title", std::string());
            const auto edits = fix.find("edits");
            if (edits == fix.end() || !edits->is_array()) {
                return false;
            }
            for (const auto &edit : *edits) {
                if (!edit.is_object()) {
                    return false;
                }
                DiagEdit change;
                CharRange changeRange;
                const auto changeIt = edit.find("range");
                if (changeIt == edit.end() || !decodeDocumentRange(*changeIt, changeRange)) {
                    return false;
                }
                change.range       = changeRange;
                change.replacement = edit.value("replacement", std::string());
                entry.edits.push_back(std::move(change));
            }
            warning.fixes.push_back(std::move(entry));
        }
    }
    if (const auto related = doc.find("relatedInformation");
        related != doc.end() && related->is_array()) {
        for (const auto &label : *related) {
            if (!label.is_object()) {
                return false;
            }
            const auto location = label.find("location");
            if (location == label.end() || !location->is_object()) {
                return false;
            }
            DiagLabel entry;
            entry.message = label.value("message", std::string());
            entry.path    = location->value("path", std::string());
            CharRange labelRange;
            const auto labelIt = location->find("range");
            if (labelIt == location->end() || !decodeDocumentRange(*labelIt, labelRange)) {
                return false;
            }
            entry.range = labelRange;
            warning.related.push_back(std::move(entry));
        }
    }
    if (const auto cause = doc.find("cause"); cause != doc.end() && cause->is_object()) {
        auto inner = std::make_shared<Diagnostic>();
        if (!decodeWarningJson(*cause, *inner)) {
            return false;
        }
        warning.cause = std::move(inner);
    }
    out = std::move(warning);
    return true;
}

} // namespace

bool decodeWarningDocument(std::string_view document, camel::core::error::Diagnostic &diagnostic) {
    try {
        const nlohmann::json doc = nlohmann::json::parse(document.begin(), document.end());
        return decodeWarningJson(doc, diagnostic);
    } catch (const std::exception &) {
        return false;
    }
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
    if (reading.outcome == UnitCacheOutcome::Hit && !reading.declarations.empty()) {
        // The count is written beside the unit's name inside parentheses: a cache row's unit is
        // the detail's name alone, and a reader that asks for one unit's rows matches the name
        // the row has always written (`lib`, then `lib (decls=1/1)`).
        detail += " (" + reading.declarations + ")";
    }
    const camel::utils::phase::Scope scope(row, detail);
}

void recordCacheMiss(std::string_view moduleName, std::string_view detail) {
    UnitCacheReading reading;
    reading.outcome = UnitCacheOutcome::NoFile;
    reading.detail  = std::string(detail);
    recordCacheReading(moduleName, reading);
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
