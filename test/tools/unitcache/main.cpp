// Copyright (c) the OpenCML Organization
// SPDX-License-Identifier: MIT

/*
 * camel-unitcache: the module cache's container, written once and read back once.
 *
 * The container is what a compiled unit is cached in (`docs/design/module-cache/README.cn.md`):
 * a text header of the keys a unit is valid under, then the unit's record, then the unit's own
 * bytes. This tree writes the header and the record and no unit bytes yet, so the reading a
 * second compile gets is `RecordOnly` -- every key agrees and the record is there -- and the load
 * that would follow is the half this check does not reach.
 *
 * `--self-check` puts one source in a temporary directory, writes the record a compile of it
 * would write, reads the container back, and answers three things: the record that came back is
 * the record that went in, field for field; the warnings the record carries come back in the order
 * they went in, because a load must print them as the compile did; and the switch turns both
 * sides off at once, while the entry module is never cached at all.
 *
 * `--read <source>` says what the container beside a source holds, for the check that reads what a
 * real compile wrote. It prints two answers, because they are not the same question: what a *load*
 * would get under the keys this build computes -- `keyunavailable` today, since the compiler
 * fingerprint and the front-end options are not computed in this tree -- and the record itself,
 * parsed by `parseUnitRecord` on its own, without asking the keys.
 *
 * It writes nothing outside its temporary directory and deletes that directory on the way out.
 */

#include "camel/compile/cache/unit_cache.h"
#include "camel/utils/path.h"

#include <chrono>
#include <cstdint>
#include <cstdlib>
#include <exception>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <iterator>
#include <sstream>
#include <string>
#include <vector>

namespace {

using camel::compile::cache::UnitCacheKeys;
using camel::compile::cache::UnitCacheOutcome;
using camel::compile::cache::UnitCacheReading;
using camel::compile::cache::UnitRecord;

int failures = 0;

void check(bool condition, const std::string &what) {
    std::cout << (condition ? "ok   " : "FAIL ") << what << '\n';
    if (!condition) {
        ++failures;
    }
}

/// Where the check writes: the test runner hands every test a scratch directory in
/// `CAMEL_TEST_TMPDIR`, so a run of the suite leaves nothing in the checkout; outside the runner the
/// system's temporary directory is used, made absolute first, because a relative answer would put the
/// scratch inside whatever directory the tool happened to be started from -- which, under the
/// runner, is the checkout.
std::filesystem::path scratchRoot() {
    std::filesystem::path root;
    const char *fromRunner = std::getenv("CAMEL_TEST_TMPDIR");
    if (fromRunner != nullptr && *fromRunner != '\0') {
        root = camel::utils::pathFromUtf8(fromRunner);
    } else {
        std::error_code error;
        root = std::filesystem::absolute(std::filesystem::temp_directory_path(), error);
    }
    return root / ("camel-unitcache-" + std::to_string(static_cast<std::uint64_t>(
                                         std::chrono::steady_clock::now()
                                             .time_since_epoch()
                                             .count())));
}

/// One source file in `directory`, whose bytes the keys are taken from: the source key compares the
/// size and the time, so the file has to exist for a read to agree about them.
std::string writeSource(const std::filesystem::path &directory) {
    const std::filesystem::path source = directory / "unit_check.cml";
    std::ofstream output(source, std::ios::binary | std::ios::trunc);
    output << "export func unit_check_value() => int { 1 }\n";
    output.close();
    return camel::utils::pathToUtf8(source);
}

/// The record a compile of that source would hand the writer: two top-level segments, three
/// function graphs, two generic instances named the way the page names their key, and two warnings,
/// one of which holds a character the record's line format has to escape.
UnitRecord recordOfTheUnit() {
    UnitRecord record;
    record.unit                 = "unit_check";
    record.interfaceFingerprint = "sha256:0f1e2d3c4b5a69788796a5b4c3d2e1f0";
    record.topLevelSegments     = 2;
    record.functionGraphs       = 3;
    record.genericInstances     = {"sum<float>", "sum<int>"};
    record.warnings             = {
        "the unit was compiled with an import nothing uses",
        "100% of the body was inlined, so the second warning is the one that holds a % sign"};
    return record;
}

} // namespace

/// What the container beside `source` holds: the answer a load would get under this build's keys,
/// and then the record, parsed on its own. The second is read without the keys on purpose -- the
/// writer of this build leaves three key groups unset, so a load's answer is `keyunavailable`
/// long before the record is reached, and a check of what a compile wrote still needs to see it.
int readBeside(const std::string &source) {
    const std::string path = camel::compile::cache::unitCachePath(source);
    std::cout << "container: " << path << '\n';
    std::ifstream input(camel::utils::pathFromUtf8(path), std::ios::binary);
    if (!input) {
        std::cout << "FAIL no container beside " << source << '\n';
        return 1;
    }
    const std::string text(
        (std::istreambuf_iterator<char>(input)), std::istreambuf_iterator<char>());

    const camel::compile::cache::UnitCacheReading underKeys =
        camel::compile::cache::readUnitCache(camel::compile::cache::keysForUnit(source));
    std::cout << "a load under this build's keys: "
              << camel::compile::cache::outcomeName(underKeys.outcome) << " (" << underKeys.detail
              << ")\n";

    // The header, the blank line, then the record: the layout `writeUnitCache` writes.
    const std::size_t split = text.find("\n\n");
    if (split == std::string::npos) {
        std::cout << "FAIL the container has no blank line after its header\n";
        return 1;
    }
    const std::string header = text.substr(0, split);
    const std::string body   = text.substr(split + 2);
    std::cout << "header:\n" << header << '\n';

    std::int64_t recordBytes = -1;
    std::istringstream headerLines(header);
    std::string line;
    while (std::getline(headerLines, line)) {
        if (!line.empty() && line.back() == '\r') {
            line.pop_back();
        }
        const std::size_t space = line.find(' ');
        if (space == std::string::npos || line.compare(0, space, "record") != 0) {
            continue;
        }
        try {
            recordBytes = std::stoll(line.substr(space + 1));
        } catch (const std::exception &) {
            recordBytes = -1;
        }
    }
    if (recordBytes < 0) {
        std::cout << "FAIL the header names no record\n";
        return 1;
    }
    if (static_cast<std::size_t>(recordBytes) > body.size()) {
        std::cout << "FAIL the file ends inside the record (" << recordBytes << " bytes named, "
                  << body.size() << " there)\n";
        return 1;
    }
    UnitRecord record;
    if (!camel::compile::cache::parseUnitRecord(
            body.substr(0, static_cast<std::size_t>(recordBytes)), record)) {
        std::cout << "FAIL the record is not one this format writes\n";
        return 1;
    }
    std::cout << "record, " << recordBytes << " bytes:\n"
              << camel::compile::cache::renderUnitRecord(record);
    std::cout << "camel-unitcache --read: the container holds a record\n";
    return 0;
}

int main(int argc, char **argv) {
    const std::string mode = argc > 1 ? argv[1] : "--self-check";
    if (mode == "--read") {
        if (argc < 3) {
            std::cout << "usage: camel-unitcache --read <source>\n";
            return 2;
        }
        try {
            return readBeside(argv[2]);
        } catch (const std::exception &exception) {
            std::cout << "FAIL the read threw: " << exception.what() << '\n';
            return 1;
        }
    }
    if (mode != "--self-check") {
        std::cout << "usage: camel-unitcache --self-check | --read <source>\n";
        return 2;
    }
    try {
        const std::filesystem::path root = scratchRoot();
        std::cout << "unitcache: the scratch directory is " << camel::utils::pathToUtf8(root) << '\n';
        std::filesystem::create_directories(root);

        const std::string source           = writeSource(root);
        const UnitRecord written           = recordOfTheUnit();
        UnitCacheKeys keys                 = camel::compile::cache::keysForUnit(source);
        keys.importsFingerprint            = "imports:no-unit-imported-yet";
        keys.compilerFingerprint           = "compiler:the-build-that-wrote-it";
        keys.graphFormatVersion            = 3;
        keys.optionsHash                   = 0x0000abcu;

        const std::string path = camel::compile::cache::unitCachePath(source);
        std::cout << "unitcache: the container goes beside the source: " << path << '\n';

        const auto write = camel::compile::cache::writeUnitCache(keys, written);
        check(write.written, "the write put a container beside the source");
        if (!write.written) {
            std::cout << "     write said: " << write.detail << '\n';
        }

        const UnitCacheReading read = camel::compile::cache::readUnitCache(keys);
        std::cout << "read back: "
                  << camel::compile::cache::outcomeName(read.outcome) << " ("
                  << read.detail << ")\n";
        check(
            read.outcome == UnitCacheOutcome::RecordOnly,
            "every key agrees and the record is there, and no unit body is written yet");
        check(read.recordPresent, "the file carried a record");

        const std::string writtenText = camel::compile::cache::renderUnitRecord(written);
        const std::string readText    = camel::compile::cache::renderUnitRecord(read.record);
        std::cout << "written record (" << writtenText.size() << " bytes):\n" << writtenText;
        std::cout << "read back record (" << readText.size() << " bytes):\n" << readText;
        check(readText == writtenText, "the record read back is the record written, byte for byte");

        const std::vector<std::string> replayed =
            camel::compile::cache::warningsToReplay(read);
        check(replayed.size() == written.warnings.size(), "the warnings came back, as many as went in");
        for (std::size_t index = 0; index < replayed.size() && index < written.warnings.size();
             ++index) {
            check(
                replayed[index] == written.warnings[index],
                "warning " + std::to_string(index + 1) + " came back unchanged: " + replayed[index]);
        }

        // The same container, read the way a check of a real compile reads one: `--read` is the
        // mode that answers for a container this tool did not write, so it is exercised here
        // against one it did.
        const int readBackExit = readBeside(source);
        check(readBackExit == 0, "a container reads back through --read as well");

        camel::compile::cache::setEnabled(false);
        const auto refused = camel::compile::cache::writeUnitCache(keys, written);
        std::cout << "switch off: the write said: " << refused.detail << '\n';
        check(!refused.written, "the switch off refuses the write");
        const UnitCacheReading off = camel::compile::cache::readUnitCache(keys);
        check(off.outcome == UnitCacheOutcome::Disabled, "the switch off refuses the read too");
        camel::compile::cache::setEnabled(true);

        check(
            !camel::compile::cache::unitIsCacheable(true),
            "the entry module is not cached");
        check(
            camel::compile::cache::unitIsCacheable(false),
            "a unit an entry imports is cached");

        std::error_code ignored;
        std::filesystem::remove_all(root, ignored);
    } catch (const std::exception &exception) {
        std::cout << "FAIL the check threw: " << exception.what() << '\n';
        return 1;
    }

    if (failures != 0) {
        std::cout << "unitcache self-check: " << failures << " FAIL\n";
        return 1;
    }
    std::cout << "unitcache self-check: passed\n";
    return 0;
}