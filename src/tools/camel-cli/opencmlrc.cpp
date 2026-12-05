// Copyright (c) the OpenCML Organization
// SPDX-License-Identifier: MIT

#include "opencmlrc.h"

#include "camel/execute/pass/base.h"
#include "camel/utils/path.h"

#include "nlohmann/json.hpp"

#include <cerrno>
#include <cstddef>
#include <cstring>
#include <fstream>
#include <iostream>
#include <string>
#include <utility>
#include <vector>

#include <algorithm>
#include <filesystem>

namespace fs = std::filesystem;

namespace opencmlrc {

namespace {

constexpr const char *OPENCMLRC_FILENAME = ".opencmlrc";

// The file holds one object with one member, `passes`, and that object the two keys below
// (docs/design/release/pipeline/pipeline.cn.md 4). A key the file does not read is an error, not
// an ignored setting: the file says what the project runs, and a line nobody reads says nothing.
constexpr const char *KEY_PASSES  = "passes";
constexpr const char *KEY_DEFAULT = "default";
constexpr const char *KEY_RUN     = "run";

// Defensive limits
constexpr std::size_t MAX_CONFIG_FILE_SIZE = 512 * 1024; // 512 KiB
constexpr std::size_t MAX_PASSES_PER_LIST  = 512;
constexpr std::size_t MAX_PATH_LENGTH      = 8192;
constexpr std::size_t MAX_TOTAL_PASSES     = 1024;

struct RcPassesConfig {
    /// `passes.default`: the pipeline a command line that writes no pass runs.
    std::vector<std::string> defaultPasses;
    /// The scheduling pass `std::run` stands for; empty when the file names none.
    std::string run;
};

bool isPathAcceptable(const fs::path &p) {
    try {
        return camel::utils::pathToUtf8(p).size() <= MAX_PATH_LENGTH;
    } catch (...) {
        return false;
    }
}

/// 1-based line and column of a byte offset. The text reported from is the file's own bytes (see
/// `blankLineComments`), so the answer can be read in the file.
std::pair<std::size_t, std::size_t> lineAndColumn(const std::string &text, std::size_t offset) {
    std::size_t line   = 1;
    std::size_t column = 1;
    for (std::size_t i = 0; i < offset && i < text.size(); ++i) {
        if (text[i] == '\n') {
            ++line;
            column = 1;
        } else {
            ++column;
        }
    }
    return {line, column};
}

/// Where `"key"` is first written as a complete JSON string token, or npos when it is not written.
/// The position of a key the file does not read points at the place the reader has to look.
std::size_t keyOffset(const std::string &text, const std::string &key) {
    return text.find(std::string("\"") + key + "\"");
}

void reportAt(
    const std::string &path, std::size_t line, std::size_t column, const std::string &what) {
    std::cerr << path << ':' << line << ':' << column << ": " << what << std::endl;
}

void reportAtKey(
    const std::string &path, const std::string &text, const std::string &key,
    const std::string &what) {
    const auto [line, column] = lineAndColumn(text, keyOffset(text, key));
    reportAt(path, line, column, what);
}

/// Replace `//` line comments with spaces. The JSON parser must not see them, and blanking instead
/// of erasing keeps every byte offset -- so a position reported from this text is the one of the
/// file. Inside a string literal there is no comment.
void blankLineComments(std::string &s) {
    bool inString = false;
    bool escape   = false;
    for (std::size_t i = 0; i < s.size(); ++i) {
        const char c = s[i];
        if (escape) {
            escape = false;
            continue;
        }
        if (inString) {
            if (c == '\\')
                escape = true;
            else if (c == '"')
                inString = false;
            continue;
        }
        if (c == '"') {
            inString = true;
            continue;
        }
        if (c == '/' && i + 1 < s.size() && s[i + 1] == '/') {
            while (i < s.size() && s[i] != '\n') {
                s[i] = ' ';
                ++i;
            }
        }
    }
}

enum class ReadResult { Read, Missing, Failed };

/// The system's own words for why a file could not be opened or read, so "cannot be read" and
/// "too large" and "not JSON" are three different answers rather than one vague one.
std::string reasonText(int reason) {
    return reason == 0 ? std::string() : std::string(": ") + std::strerror(reason);
}

/// Reads the file into `out`. A file that exists but cannot be read is an error here, as it is in
/// the design: a run without the configuration the project wrote is not the same run.
ReadResult readRcFile(const fs::path &path, std::string &out) {
    std::error_code ec;
    if (!fs::is_regular_file(path, ec)) {
        if (ec) {
            reportAt(
                camel::utils::pathToUtf8(path),
                1,
                1,
                "the file cannot be read: " + ec.message());
            return ReadResult::Failed;
        }
        return ReadResult::Missing;
    }
    const std::string shown = camel::utils::pathToUtf8(path);
    std::ifstream f(path, std::ios::binary);
    if (!f.is_open()) {
        const int reason = errno;
        reportAt(shown, 1, 1, "the file cannot be opened" + reasonText(reason));
        return ReadResult::Failed;
    }
    f.seekg(0, std::ios::end);
    const std::streamsize size = f.tellg();
    if (size < 0) {
        const int reason = errno;
        reportAt(shown, 1, 1, "the file cannot be read" + reasonText(reason));
        return ReadResult::Failed;
    }
    if (static_cast<std::size_t>(size) > MAX_CONFIG_FILE_SIZE) {
        // Both numbers, so "too large" is told apart from "cannot be read" and from "not JSON".
        reportAt(
            shown,
            1,
            1,
            "the file is " + std::to_string(size) + " bytes; at most " +
                std::to_string(MAX_CONFIG_FILE_SIZE) + " are read from a .opencmlrc");
        return ReadResult::Failed;
    }
    f.seekg(0, std::ios::beg);
    out.resize(static_cast<std::size_t>(size));
    if (size > 0 && !f.read(out.data(), size)) {
        const int reason = errno;
        reportAt(shown, 1, 1, "the file cannot be read" + reasonText(reason));
        return ReadResult::Failed;
    }
    return ReadResult::Read;
}

/// Reads the configuration out of the file's text. Returns false with the reason already on
/// standard error; a file with no `passes` member is a configuration that names nothing.
bool parseRcText(const std::string &path, const std::string &text, RcPassesConfig &out) {
    nlohmann::json j;
    try {
        j = nlohmann::json::parse(text);
    } catch (const nlohmann::json::parse_error &e) {
        const auto [line, column] =
            lineAndColumn(text, e.byte > 0 ? static_cast<std::size_t>(e.byte) - 1 : 0);
        reportAt(path, line, column, std::string("not valid JSON: ") + e.what());
        return false;
    } catch (const std::exception &e) {
        reportAt(path, 1, 1, std::string("not valid JSON: ") + e.what());
        return false;
    }
    if (!j.is_object()) {
        reportAt(path, 1, 1, "the file must be one JSON object");
        return false;
    }
    for (auto it = j.begin(); it != j.end(); ++it) {
        if (it.key() != KEY_PASSES) {
            reportAtKey(
                path,
                text,
                it.key(),
                "unknown key '" + it.key() + "'; this file holds only '" + KEY_PASSES + "'");
            return false;
        }
    }
    const auto passes = j.find(KEY_PASSES);
    if (passes == j.end())
        return true;
    if (!passes->is_object()) {
        reportAtKey(path, text, KEY_PASSES, "'passes' must be an object");
        return false;
    }
    for (auto it = passes->begin(); it != passes->end(); ++it) {
        if (it.key() != KEY_DEFAULT && it.key() != KEY_RUN) {
            reportAtKey(
                path,
                text,
                it.key(),
                "unknown key 'passes." + it.key() + "'; this file reads only 'passes." +
                    KEY_DEFAULT + "' and 'passes." + KEY_RUN + "'");
            return false;
        }
    }
    if (const auto def = passes->find(KEY_DEFAULT); def != passes->end()) {
        if (!def->is_array()) {
            // A single string is a type error, not a one-pass list: the design says a list, and a
            // file that says something else is told so rather than read leniently.
            reportAtKey(
                path,
                text,
                KEY_DEFAULT,
                "'passes.default' expects a list of pass names, written as [\"a\", \"b\"]");
            return false;
        }
        if (def->size() > MAX_PASSES_PER_LIST) {
            reportAtKey(
                path,
                text,
                KEY_DEFAULT,
                "'passes.default' has more than " + std::to_string(MAX_PASSES_PER_LIST) +
                    " passes");
            return false;
        }
        for (std::size_t i = 0; i < def->size(); ++i) {
            const auto &entry = (*def)[i];
            if (!entry.is_string() || entry.get<std::string>().empty()) {
                reportAtKey(
                    path,
                    text,
                    KEY_DEFAULT,
                    "'passes.default[" + std::to_string(i) +
                        "]' expects one pass name, written as a non-empty string");
                return false;
            }
            out.defaultPasses.push_back(entry.get<std::string>());
        }
    }
    if (const auto run = passes->find(KEY_RUN); run != passes->end()) {
        if (!run->is_string() || run->get<std::string>().empty()) {
            reportAtKey(
                path,
                text,
                KEY_RUN,
                "'passes.run' expects one pass name, written as a string");
            return false;
        }
        out.run = run->get<std::string>();
    }
    return true;
}

/// The nearest `.opencmlrc` at or above `startDir`, or an empty path when there is none. The walk
/// is the design's (docs/design/release/pipeline/pipeline.cn.md 4): the entry file's directory and
/// then its parents, one file, no merging -- and nothing to do with the directory the command was
/// typed in, so the same command line gives the same pipeline wherever it is typed (design
/// principles 9.3).
fs::path findRcFile(const fs::path &startDir) {
    if (startDir.empty())
        return {};
    fs::path dir = startDir;
    for (;;) {
        std::error_code ec;
        const fs::path candidate = dir / OPENCMLRC_FILENAME;
        if (fs::is_regular_file(candidate, ec))
            return candidate;
        const fs::path parent = dir.parent_path();
        if (parent.empty() || parent == dir)
            return {};
        dir = parent;
    }
}

/// Reads the configuration for an entry file in `startDir`. Returns false when a file was found and
/// it is wrong -- the reason is already on standard error, and nothing may run.
bool loadRcConfig(const std::string &startDir, RcPassesConfig &out) {
    if (startDir.size() > MAX_PATH_LENGTH)
        return true;
    const fs::path start = camel::utils::pathFromUtf8(startDir);
    if (!isPathAcceptable(start))
        return true;
    const fs::path file = findRcFile(start);
    if (file.empty())
        return true;
    std::string text;
    switch (readRcFile(file, text)) {
    case ReadResult::Missing:
        return true; // it went away between the walk and the read
    case ReadResult::Failed:
        return false;
    case ReadResult::Read:
        break;
    }
    blankLineComments(text);
    return parseRcText(camel::utils::pathToUtf8(file), text, out);
}

} // namespace

bool resolvePassListWithRc(
    const std::string &entryDir, const std::string &cwd,
    const std::vector<std::string> &cliPassList, std::vector<std::string> &outPassList,
    std::string *outRunTarget) {
    // The walk starts where the entry file is. Without one there is no directory to walk from, and
    // the directory the command was typed in is the only one left.
    const std::string &start = entryDir.empty() ? cwd : entryDir;
    RcPassesConfig rc;
    if (!loadRcConfig(start, rc))
        return false;
    // The pass `std::run` stands for: `passes.run` when the file names one, empty otherwise (the
    // kernel's default, `std::fvm`, then applies). It is not part of any list.
    if (outRunTarget)
        *outRunTarget = rc.run;
    // A command line that writes a pass is the pipeline, as written; `passes.default` is what a
    // command line that writes none runs instead. There is no prefix, suffix or fallback: whatever
    // is left when the list is done goes to `std::run`.
    outPassList = cliPassList.empty() ? rc.defaultPasses : cliPassList;
    if (outPassList.size() > MAX_TOTAL_PASSES)
        outPassList.resize(MAX_TOTAL_PASSES);
    return true;
}

} // namespace opencmlrc