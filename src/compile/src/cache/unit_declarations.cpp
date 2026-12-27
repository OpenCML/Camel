// Copyright (c) the OpenCML Organization
// SPDX-License-Identifier: MIT

#include "camel/compile/cache/unit_declarations.h"

#include <algorithm>

namespace camel::compile::cache {

namespace {

constexpr std::uint32_t kLineCeiling = 1u << 20;

void putU32(std::string &bytes, std::uint32_t value) {
    for (int shift = 0; shift < 32; shift += 8) {
        bytes.push_back(static_cast<char>((value >> shift) & 0xFFu));
    }
}

void putString(std::string &bytes, std::string_view text) {
    putU32(bytes, static_cast<std::uint32_t>(text.size()));
    bytes.append(text);
}

class Cursor {
  public:
    explicit Cursor(std::string_view bytes) : bytes_(bytes) {}

    bool u32(std::uint32_t &value) {
        if (bytes_.size() - at_ < 4) {
            return false;
        }
        value = 0;
        for (int shift = 0; shift < 32; shift += 8) {
            value |= static_cast<std::uint32_t>(static_cast<unsigned char>(bytes_[at_++])) << shift;
        }
        return true;
    }

    bool text(std::string &value) {
        std::uint32_t length = 0;
        if (!u32(length)) {
            return false;
        }
        if (bytes_.size() - at_ < length) {
            return false;
        }
        value.assign(bytes_, at_, length);
        at_ += length;
        return true;
    }

    bool atEnd() const { return at_ == bytes_.size(); }

  private:
    std::string_view bytes_;
    std::size_t at_ = 0;
};

/// Puts one group's lines into canonical order: sorted, without repeats, each a non-empty line.
bool canonicalGroup(std::vector<std::string> &lines, const char *group, std::string &detail) {
    if (lines.size() > kLineCeiling) {
        detail =
            std::string("the facts count ") + std::to_string(lines.size()) + " " + group + " lines";
        return false;
    }
    for (const std::string &line : lines) {
        if (line.empty()) {
            detail = std::string("the facts hold an empty ") + group + " line";
            return false;
        }
    }
    std::sort(lines.begin(), lines.end());
    lines.erase(std::unique(lines.begin(), lines.end()), lines.end());
    return true;
}

bool checkGroup(const std::vector<std::string> &lines, const char *group, std::string &detail) {
    if (lines.size() > kLineCeiling) {
        detail =
            std::string("the facts count ") + std::to_string(lines.size()) + " " + group + " lines";
        return false;
    }
    for (std::size_t index = 0; index < lines.size(); ++index) {
        if (lines[index].empty()) {
            detail = std::string("the facts hold an empty ") + group + " line";
            return false;
        }
        if (index > 0 && !(lines[index - 1] < lines[index])) {
            detail = std::string("the facts hold their ") + group + " lines out of order";
            return false;
        }
    }
    return true;
}

} // namespace

UnitDeclarationsEncoding encodeUnitDeclarations(const UnitDeclarations &declarations) {
    UnitDeclarationsEncoding answer;
    std::vector<std::string> names     = declarations.names;
    std::vector<std::string> exports   = declarations.exports;
    std::vector<std::string> functions = declarations.functions;
    std::vector<std::string> types     = declarations.types;
    std::vector<std::string> values    = declarations.values;
    std::vector<std::string> tags      = declarations.tags;
    std::vector<std::string> natives   = declarations.natives;
    std::vector<std::string> slices    = declarations.slices;
    if (!canonicalGroup(names, "name", answer.detail) ||
        !canonicalGroup(exports, "export", answer.detail) ||
        !canonicalGroup(functions, "function", answer.detail) ||
        !canonicalGroup(types, "type", answer.detail) ||
        !canonicalGroup(values, "value", answer.detail) ||
        !canonicalGroup(tags, "tag", answer.detail) ||
        !canonicalGroup(natives, "native", answer.detail) ||
        !canonicalGroup(slices, "slice", answer.detail)) {
        return answer;
    }
    std::string &bytes = answer.bytes;
    bytes.reserve(64);
    putString(bytes, kDeclarationsMagic);
    putU32(bytes, kDeclarationsVersion);
    putU32(bytes, declarations.declarable ? 1u : 0u);
    const std::vector<std::string> *groups[] =
        {&names, &exports, &functions, &types, &values, &tags, &natives, &slices};
    for (const std::vector<std::string> *group : groups) {
        putU32(bytes, static_cast<std::uint32_t>(group->size()));
        for (const std::string &line : *group) {
            putString(bytes, line);
        }
    }
    answer.encoded = true;
    return answer;
}

bool decodeUnitDeclarations(
    std::string_view bytes, UnitDeclarations &declarations, std::string &detail) {
    declarations = UnitDeclarations{};
    Cursor cursor(bytes);
    std::string magic;
    if (!cursor.text(magic) || magic != kDeclarationsMagic) {
        detail = "the declaration facts do not start with their magic";
        return false;
    }
    std::uint32_t version = 0;
    if (!cursor.u32(version) || version != kDeclarationsVersion) {
        detail = "declaration facts version " + std::to_string(version) +
                 ", and this build reads " + std::to_string(kDeclarationsVersion);
        return false;
    }
    std::uint32_t declarable = 0;
    if (!cursor.u32(declarable) || declarable > 1u) {
        detail = "the declaration facts carry no declarable flag";
        return false;
    }
    declarations.declarable            = declarable != 0;
    std::vector<std::string> *groups[] = {
        &declarations.names,
        &declarations.exports,
        &declarations.functions,
        &declarations.types,
        &declarations.values,
        &declarations.tags,
        &declarations.natives,
        &declarations.slices};
    const char *groupNames[] =
        {"name", "export", "function", "type", "value", "tag", "native", "slice"};
    for (std::size_t g = 0; g < std::size(groups); ++g) {
        std::uint32_t count = 0;
        if (!cursor.u32(count)) {
            detail = std::string("the facts end before their ") + groupNames[g] + " count";
            return false;
        }
        if (count > kLineCeiling) {
            detail = std::string("the facts count ") + std::to_string(count) + " " + groupNames[g] +
                     " lines";
            return false;
        }
        groups[g]->resize(count);
        for (std::uint32_t index = 0; index < count; ++index) {
            if (!cursor.text((*groups[g])[index])) {
                detail = std::string("the facts end inside their ") + groupNames[g] + " line " +
                         std::to_string(index);
                return false;
            }
        }
        if (!checkGroup(*groups[g], groupNames[g], detail)) {
            return false;
        }
    }
    if (!cursor.atEnd()) {
        detail = "the facts end before their bytes do";
        return false;
    }
    return true;
}

} // namespace camel::compile::cache
