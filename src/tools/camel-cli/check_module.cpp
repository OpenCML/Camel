// Copyright (c) the OpenCML Organization
// SPDX-License-Identifier: MIT

#include "check_module.h"

#include "config.h"

#include "camel/compile/cache/unit_interface.h"
#include "camel/core/context/context.h"
#include "camel/core/module/userdef.h"

#include <algorithm>
#include <cstddef>
#include <filesystem>
#include <format>
#include <fstream>
#include <iostream>
#include <map>
#include <optional>
#include <sstream>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace camel_cli {
namespace {

using camel::compile::cache::ExportedFunctionSignature;
using camel::compile::cache::exportedFunctionSignatures;

constexpr std::string_view kBaselineMagic = "# camel check-module baseline v1";

std::string baselinePathFor(const std::string &modulePath) {
    if (!CLI::CheckModule::baseline.empty()) {
        return CLI::CheckModule::baseline;
    }
    return modulePath + ".interface.tsv";
}

using FunctionKey = std::pair<std::string, std::string>;
using Recorded    = std::map<FunctionKey, std::vector<std::string>>;

Recorded groupByFunction(const std::vector<ExportedFunctionSignature> &entries) {
    Recorded grouped;
    for (const ExportedFunctionSignature &entry : entries) {
        grouped[{entry.module, entry.name}].push_back(entry.signature);
    }
    for (auto &[key, signatures] : grouped) {
        std::sort(signatures.begin(), signatures.end());
    }
    return grouped;
}

bool writeBaseline(
    const std::string &path, const std::vector<ExportedFunctionSignature> &entries,
    std::string &error) {
    std::error_code ec;
    const std::filesystem::path target(path);
    if (target.has_parent_path()) {
        std::filesystem::create_directories(target.parent_path(), ec);
        if (ec) {
            error = "cannot create the directory of the baseline '" + path + "': " + ec.message();
            return false;
        }
    }
    std::ofstream out(path, std::ios::binary | std::ios::trunc);
    if (!out) {
        error = "cannot write the baseline '" + path + "'";
        return false;
    }
    out << kBaselineMagic << "\n";
    for (const ExportedFunctionSignature &entry : entries) {
        out << entry.module << "\t" << entry.name << "\t" << entry.signature << "\n";
    }
    if (!out) {
        error = "cannot write the baseline '" + path + "'";
        return false;
    }
    return true;
}

std::optional<Recorded> readBaseline(const std::string &path, std::string &error) {
    std::ifstream in(path, std::ios::binary);
    if (!in) {
        return std::nullopt;
    }
    std::string line;
    if (!std::getline(in, line) || line != kBaselineMagic) {
        error = "the baseline '" + path + "' is not a check-module baseline (first line must be '" +
                std::string(kBaselineMagic) + "')";
        return std::nullopt;
    }
    std::vector<ExportedFunctionSignature> entries;
    size_t lineNumber = 1;
    while (std::getline(in, line)) {
        ++lineNumber;
        if (!line.empty() && line.back() == '\r') {
            line.pop_back();
        }
        if (line.empty()) {
            continue;
        }
        const size_t first = line.find('\t');
        const size_t second =
            first == std::string::npos ? std::string::npos : line.find('\t', first + 1);
        if (first == std::string::npos || second == std::string::npos) {
            error = "the baseline '" + path + "' line " + std::to_string(lineNumber) +
                    " is not 'module, name, signature' separated by tabs";
            return std::nullopt;
        }
        entries.push_back(
            {line.substr(0, first),
             line.substr(first + 1, second - first - 1),
             line.substr(second + 1)});
    }
    return groupByFunction(entries);
}

std::string joinSignatures(const std::vector<std::string> &signatures) {
    std::string joined;
    for (size_t index = 0; index < signatures.size(); ++index) {
        if (index != 0) {
            joined += " | ";
        }
        joined += signatures[index];
    }
    return joined;
}

} // namespace

int runCheckModule(
    camel::core::context::Context &context, const camel::core::module::UserDefinedModule &module,
    std::ostream &out, std::ostream &diagOut, bool jsonFormat) {
    (void)jsonFormat;
    std::vector<ExportedFunctionSignature> now;
    std::string detail;
    if (!exportedFunctionSignatures(module, context.programExports(), now, detail)) {
        diagOut << "camel check-module: " << detail << "\n";
        return 1;
    }
    const std::string path = baselinePathFor(module.path());
    if (CLI::CheckModule::writeBaseline) {
        std::string error;
        if (!writeBaseline(path, now, error)) {
            diagOut << "camel check-module: " << error << "\n";
            return 1;
        }
        return 0;
    }

    std::string error;
    std::optional<Recorded> recorded = readBaseline(path, error);
    if (!recorded.has_value()) {
        if (!error.empty()) {
            diagOut << "camel check-module: " << error << "\n";
            return 1;
        }
        // A module checked for the first time records its interface. The baseline is the tool's
        // own file, apart from the module cache; a missing baseline is not a difference.
        if (!writeBaseline(path, now, error)) {
            diagOut << "camel check-module: " << error << "\n";
            return 1;
        }
        return 0;
    }

    const Recorded current = groupByFunction(now);
    bool differed          = false;
    auto itNow             = current.begin();
    auto itOld             = recorded->begin();
    while (itNow != current.end() || itOld != recorded->end()) {
        if (itOld == recorded->end() || (itNow != current.end() && itNow->first < itOld->first)) {
            out << std::format(
                "{}: {}: exported function is not in the baseline: {}\n",
                itNow->first.first,
                itNow->first.second,
                joinSignatures(itNow->second));
            differed = true;
            ++itNow;
            continue;
        }
        if (itNow == current.end() || itOld->first < itNow->first) {
            out << std::format(
                "{}: {}: baseline entry is no longer exported: {}\n",
                itOld->first.first,
                itOld->first.second,
                joinSignatures(itOld->second));
            differed = true;
            ++itOld;
            continue;
        }
        if (itNow->second != itOld->second) {
            out << std::format(
                "{}: {}: exported resources differ from the baseline: baseline {}; now {}\n",
                itNow->first.first,
                itNow->first.second,
                joinSignatures(itOld->second),
                joinSignatures(itNow->second));
            differed = true;
        }
        ++itNow;
        ++itOld;
    }
    return differed ? 1 : 0;
}

} // namespace camel_cli
