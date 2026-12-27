// Copyright (c) the OpenCML Organization
// SPDX-License-Identifier: MIT

/*
 * The unit body's format, as bytes: `unit_body.h` says what a body is and why a callee is written
 * as a unit's key and an id rather than as a program number.
 *
 * The format is written and read one field at a time, with every count checked against the bytes
 * that remain before it is used. A body arrives from a file another build may have written, so a
 * count is a claim about the file and never a size to allocate on trust: a truncated body is
 * refused with the field that ran out, which the container answers as a miss.
 */

#include "camel/compile/cache/unit_body.h"

#include "camel/compile/cache/unit_interface.h"
#include "camel/core/source/manager.h"

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <functional>
#include <map>
#include <string>
#include <utility>
#include <vector>

namespace camel::compile::cache {
namespace {

void putU32(std::string &bytes, std::uint32_t value) {
    for (int shift = 0; shift < 32; shift += 8) {
        bytes.push_back(static_cast<char>((value >> shift) & 0xFFu));
    }
}

void putU64(std::string &bytes, std::uint64_t value) {
    for (int shift = 0; shift < 64; shift += 8) {
        bytes.push_back(static_cast<char>((value >> shift) & 0xFFu));
    }
}

void putString(std::string &bytes, std::string_view text) {
    putU32(bytes, static_cast<std::uint32_t>(text.size()));
    bytes.append(text);
}

/// Reads fields out of the bytes, and answers false at the first one that is not there. Every
/// reader here checks the remaining bytes before it looks at them, so a body whose counts are
/// larger than the file cannot walk past its end.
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

    bool u64(std::uint64_t &value) {
        if (bytes_.size() - at_ < 8) {
            return false;
        }
        value = 0;
        for (int shift = 0; shift < 64; shift += 8) {
            value |= static_cast<std::uint64_t>(static_cast<unsigned char>(bytes_[at_++])) << shift;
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

/// A count of graphs or callees a body of this format can hold. It is a limit on what a corrupt
/// count may ask a reader to allocate, not on what a unit may have: a unit with this many graphs is
/// refused where the graph format itself would refuse it long before.
constexpr std::uint32_t kCountCeiling = 1u << 20;

/// One graph of the body in unit-local order: the top-level graphs in body order, then the nested
/// graphs in pre-order (for each top-level graph, the graphs it writes and the graphs they write,
/// before the next top-level graph). `owner` is the unit-local id of the graph this one is written
/// in (-1 for a top-level graph) and `ordinal` its position in that owner's nested list.
struct FlatGraph {
    const UnitBodyGraph *graph = nullptr;
    std::int64_t owner         = -1;
    std::uint32_t ordinal      = 0;
};

bool collectNested(
    const UnitBodyGraph &owner, std::int64_t ownerFlat, std::vector<FlatGraph> &flat,
    std::size_t depth, std::string &detail) {
    if (depth > kBodyNestingDepth) {
        detail = "the body nests graphs more than " + std::to_string(kBodyNestingDepth) + " deep";
        return false;
    }
    for (std::size_t i = 0; i < owner.nested.size(); ++i) {
        const std::int64_t self = static_cast<std::int64_t>(flat.size());
        FlatGraph entry;
        entry.graph   = &owner.nested[i];
        entry.owner   = ownerFlat;
        entry.ordinal = static_cast<std::uint32_t>(i);
        flat.push_back(entry);
        if (!collectNested(owner.nested[i], self, flat, depth + 1, detail)) {
            return false;
        }
    }
    return true;
}

bool flatGraphsOf(const UnitBody &body, std::vector<FlatGraph> &flat, std::string &detail) {
    flat.clear();
    flat.reserve(body.graphs.size());
    for (const UnitBodyGraph &graph : body.graphs) {
        FlatGraph entry;
        entry.graph = &graph;
        flat.push_back(entry);
    }
    for (std::size_t i = 0; i < body.graphs.size(); ++i) {
        if (!collectNested(body.graphs[i], static_cast<std::int64_t>(i), flat, 1, detail)) {
            return false;
        }
    }
    if (flat.size() > kCountCeiling) {
        detail = "the body holds more graphs than this format counts, the nested graphs included";
        return false;
    }
    return true;
}

bool checkUnit(const UnitBody &body, std::string &detail) {
    if (body.unit.empty()) {
        detail = "the body names no unit";
        return false;
    }
    if (body.graphs.size() > kCountCeiling) {
        detail = "the body holds more graphs than this format counts";
        return false;
    }
    if (body.typeTable.size() > kCountCeiling) {
        detail = "the body holds more types than this format counts";
        return false;
    }
    for (std::size_t index = 0; index < body.typeTable.size(); ++index) {
        if (body.typeTable[index].empty()) {
            detail = "type table entry " + std::to_string(index + 1) + " is empty";
            return false;
        }
    }
    if (body.operatorTable.size() > kCountCeiling) {
        detail = "the body holds more operators than this format counts";
        return false;
    }
    for (std::size_t index = 0; index < body.operatorTable.size(); ++index) {
        if (body.operatorTable[index].empty()) {
            detail = "operator table entry " + std::to_string(index + 1) + " is empty";
            return false;
        }
    }
    if (body.origins.size() > kCountCeiling) {
        detail = "the body holds more source origins than this format counts";
        return false;
    }
    for (std::size_t index = 0; index < body.origins.size(); ++index) {
        const UnitBodyOrigin &origin = body.origins[index];
        const std::string where      = "source origin " + std::to_string(index + 1);
        if (origin.source.empty()) {
            if (origin.startOffset != 0 || origin.endOffset != 0) {
                detail = where + " has no source identity and a non-empty span";
                return false;
            }
        } else {
            if (origin.source.front() != '@') {
                detail = where + " names its file '" + origin.source +
                         "', which is not an R1 root-relative identity";
                return false;
            }
            if (origin.startOffset > origin.endOffset) {
                detail = where + " has a span that ends before it starts";
                return false;
            }
        }
        if (origin.stage > static_cast<std::uint32_t>(camel::source::OriginStage::Synthetic) ||
            origin.kind > static_cast<std::uint32_t>(camel::source::OriginKind::Synthetic)) {
            detail = where + " names a stage or kind this format does not know";
            return false;
        }
        if (origin.parent > index) {
            detail = where + " names its parent as origin " + std::to_string(origin.parent) +
                     ", and origins are stored in dependency order (its own index is " +
                     std::to_string(index + 1) + ")";
            return false;
        }
        if (origin.inputs.size() > kCountCeiling) {
            detail = where + " has more inputs than this format counts";
            return false;
        }
        for (const std::uint32_t input : origin.inputs) {
            if (input == 0 || input > index) {
                detail = where + " names input origin " + std::to_string(input) +
                         ", and origins are stored in dependency order (its own index is " +
                         std::to_string(index + 1) + ")";
                return false;
            }
        }
    }
    if (body.segmentCount > 2) {
        detail = "the body names " + std::to_string(body.segmentCount) +
                 " segments, and a body holds at most two: its declared graphs and its instance "
                 "graphs";
        return false;
    }
    // The graphs are stored segment 0 first and then segment 1, each in ascending ordinal order; a
    // segment's graphs are numbered from 0 without gaps. What a callee's ordinal and an interface
    // entry name is checked against the count of the segment they belong to.
    std::vector<FlatGraph> flat;
    if (!flatGraphsOf(body, flat, detail)) {
        return false;
    }
    std::uint32_t segmentGraphs[2] = {0, 0};
    for (std::size_t index = 0; index < body.graphs.size(); ++index) {
        const UnitBodyGraph &graph = body.graphs[index];
        if (graph.segment >= body.segmentCount) {
            detail = "graph " + std::to_string(index) + " belongs to segment " +
                     std::to_string(graph.segment) + " of " + std::to_string(body.segmentCount);
            return false;
        }
        if (index > 0 && graph.segment < body.graphs[index - 1].segment) {
            detail = "graph " + std::to_string(index) + " is on segment " +
                     std::to_string(graph.segment) + " after segment " +
                     std::to_string(body.graphs[index - 1].segment) +
                     ": a body stores segment 0 and then segment 1";
            return false;
        }
        if (graph.localId != segmentGraphs[graph.segment]) {
            detail = "graph " + std::to_string(index) + " of segment " +
                     std::to_string(graph.segment) + " is numbered " +
                     std::to_string(graph.localId) +
                     ": a segment's graphs are numbered from 0 without gaps, so that a callee can "
                     "name one by its ordinal";
            return false;
        }
        ++segmentGraphs[graph.segment];
        if (graph.segment == 0) {
            if (!graph.instanceKey.empty() || !graph.templateName.empty() ||
                !graph.templateNamespace.empty() || !graph.instanceName.empty() ||
                !graph.qualifiedName.empty() || !graph.signature.empty() ||
                !graph.closedSignature.empty()) {
                detail = "graph " + std::to_string(index) +
                         " is one of the unit's declared graphs and carries instance identity";
                return false;
            }
        } else if (graph.instanceKey.empty()) {
            detail = "graph " + std::to_string(index) +
                     " is an instance graph and carries no instance key";
            return false;
        } else if (graph.templateNamespace.size() > kCountCeiling) {
            detail = "graph " + std::to_string(index) +
                     " holds more template namespace parts than this format counts";
            return false;
        }
    }
    if ((body.segmentCount >= 1 && segmentGraphs[0] == 0) ||
        (body.segmentCount < 1 && segmentGraphs[0] != 0) ||
        (body.segmentCount == 2 && segmentGraphs[1] == 0) ||
        (body.segmentCount < 2 && segmentGraphs[1] != 0)) {
        detail = "the body says it holds " + std::to_string(body.segmentCount) +
                 " segment(s) and holds " + std::to_string(segmentGraphs[0]) + " declared and " +
                 std::to_string(segmentGraphs[1]) +
                 " instance graph(s): a body counts the segments it holds, and each is non-empty";
        return false;
    }
    if (body.interfaceBytes.empty()) {
        detail = "the body carries no interface";
        return false;
    }
    UnitInterface iface;
    std::string interfaceWhy;
    if (!decodeUnitInterface(body.interfaceBytes, iface, interfaceWhy)) {
        detail = "the body's interface is not one this format writes: " + interfaceWhy;
        return false;
    }
    for (const UnitInterfaceEntry &entry : iface.entries) {
        if (entry.module != body.unit) {
            detail = "the interface names module '" + entry.module + "' and the body is '" +
                     body.unit + "'";
            return false;
        }
        if (entry.localId >= segmentGraphs[0]) {
            detail = "the interface names graph " + std::to_string(entry.localId) + " of '" +
                     entry.module + "', and the unit declares " + std::to_string(segmentGraphs[0]) +
                     " function graph(s)";
            return false;
        }
    }
    for (std::size_t index = 0; index < flat.size(); ++index) {
        const UnitBodyGraph &graph = *flat[index].graph;
        const bool topLevel        = index < body.graphs.size();
        const std::string where    = "graph " + std::to_string(graph.localId) + " of segment " +
                                     std::to_string(graph.segment);
        if (topLevel) {
            if (graph.segment == 2) {
                detail = "graph " + std::to_string(index) +
                         " is on segment 2; a body's top-level graphs are its declared graphs and "
                         "the graphs of its instances";
                return false;
            }
        } else {
            if (graph.segment != 2) {
                detail = where + " is nested inside graph " + std::to_string(flat[index].owner) +
                         " and does not say segment 2";
                return false;
            }
            if (graph.localId != flat[index].ordinal) {
                detail = where + " is nested at position " + std::to_string(flat[index].ordinal) +
                         " of its owner's list and numbered " + std::to_string(graph.localId) +
                         ": a nested graph is numbered by its position in its owner's list";
                return false;
            }
            if (!graph.instanceKey.empty() || !graph.templateName.empty() ||
                !graph.templateNamespace.empty() || !graph.instanceName.empty() ||
                !graph.qualifiedName.empty() || !graph.signature.empty() ||
                !graph.closedSignature.empty()) {
                detail = where + " is a nested graph and carries instance identity";
                return false;
            }
            if (graph.templateNamespace.size() > kCountCeiling) {
                detail = where + " holds more template namespace parts than this format counts";
                return false;
            }
        }
        for (const UnitBodyCallee &callee : graph.callees) {
            if (!callee.name.empty()) {
                if (callee.external || callee.segment != 0 || callee.localId != 0 ||
                    callee.nestedOwner != 0 || !callee.moduleKey.empty()) {
                    detail = where +
                             " names a callee by name and also gives it a graph id, a segment, a "
                             "nested owner or a unit key";
                    return false;
                }
                continue;
            }
            if (callee.external) {
                if (callee.moduleKey.empty()) {
                    detail = where + " calls another unit's graph and names no unit";
                    return false;
                }
                if (callee.segment != 0) {
                    detail = where + " calls another unit's graph on segment " +
                             std::to_string(callee.segment) +
                             ", and another unit's graphs are its declared ones";
                    return false;
                }
                if (callee.nestedOwner != 0) {
                    detail = where + " calls another unit's graph and names a nested owner";
                    return false;
                }
            } else {
                if (!callee.moduleKey.empty()) {
                    detail = where + " calls its own unit's graph and names a unit key as well";
                    return false;
                }
                if (callee.segment == 2) {
                    if (callee.nestedOwner >= flat.size()) {
                        detail = where + " calls a nested graph of graph " +
                                 std::to_string(callee.nestedOwner) + ", and the body holds " +
                                 std::to_string(flat.size()) + " graph(s)";
                        return false;
                    }
                    const UnitBodyGraph &owner = *flat[callee.nestedOwner].graph;
                    if (callee.localId >= owner.nested.size()) {
                        detail = where + " calls nested graph " + std::to_string(callee.localId) +
                                 " of graph " + std::to_string(callee.nestedOwner) +
                                 ", which holds " + std::to_string(owner.nested.size()) +
                                 " nested graph(s)";
                        return false;
                    }
                    continue;
                }
                if (callee.segment >= body.segmentCount) {
                    detail = where + " calls a graph on segment " + std::to_string(callee.segment) +
                             ", and the body holds " + std::to_string(body.segmentCount) +
                             " segment(s)";
                    return false;
                }
                if (callee.nestedOwner != 0) {
                    detail = where + " calls graph " + std::to_string(callee.localId) +
                             " of segment " + std::to_string(callee.segment) +
                             " and names a nested owner";
                    return false;
                }
                if (callee.localId >= segmentGraphs[callee.segment]) {
                    detail = where + " calls graph " + std::to_string(callee.localId) +
                             " of segment " + std::to_string(callee.segment) +
                             ", and the unit "
                             "holds " +
                             std::to_string(segmentGraphs[callee.segment]) + " graph(s) in it";
                    return false;
                }
            }
        }
        if (graph.nodeOrigins.size() > kCountCeiling ||
            graph.regionOrigins.size() > kCountCeiling) {
            detail = where + " has more origin entries than this format counts";
            return false;
        }
        const auto checkOriginIndex = [&](std::uint32_t origin, const char *what) -> bool {
            if (origin > body.origins.size()) {
                detail = where + "'s " + what + " names origin " + std::to_string(origin) +
                         ", and the body holds " + std::to_string(body.origins.size());
                return false;
            }
            return true;
        };
        for (const std::uint32_t origin : graph.nodeOrigins) {
            if (!checkOriginIndex(origin, "node")) {
                return false;
            }
        }
        for (const std::uint32_t origin : graph.regionOrigins) {
            if (!checkOriginIndex(origin, "region")) {
                return false;
            }
        }
        if (!checkOriginIndex(graph.graphOrigin, "graph")) {
            return false;
        }
        if (graph.subGraphs.size() > kCountCeiling) {
            detail = where + " lists more subgraphs than this format counts";
            return false;
        }
        std::uint32_t nextNested = 0;
        for (const UnitBodySubGraph &sub : graph.subGraphs) {
            if (sub.kind == 0) {
                if (sub.segment >= 2 || sub.localId >= segmentGraphs[sub.segment]) {
                    detail = where + " lists graph " + std::to_string(sub.localId) +
                             " of segment " + std::to_string(sub.segment) +
                             ", which the body does not hold as a top-level graph";
                    return false;
                }
                continue;
            }
            if (sub.kind != 1) {
                detail = where + " lists a subgraph of kind " + std::to_string(sub.kind) +
                         "; an entry is a top-level graph or a nested graph";
                return false;
            }
            if (sub.segment != 0) {
                detail = where + " lists a nested subgraph and gives it segment " +
                         std::to_string(sub.segment);
                return false;
            }
            if (sub.localId != nextNested || sub.localId >= graph.nested.size()) {
                detail = where +
                         " lists its nested graphs out of order or names one it does not "
                         "hold (entry " +
                         std::to_string(sub.localId) + ", next " + std::to_string(nextNested) +
                         ", holds " + std::to_string(graph.nested.size()) + ")";
                return false;
            }
            ++nextNested;
        }
        if (nextNested != graph.nested.size()) {
            detail = where + " holds " + std::to_string(graph.nested.size()) +
                     " nested graph(s) and lists " + std::to_string(nextNested) +
                     " of them in its subgraphs";
            return false;
        }
    }
    return true;
}

} // namespace

UnitBodyEncoding encodeUnitBody(const UnitBody &body) {
    UnitBodyEncoding answer;
    if (!checkUnit(body, answer.detail)) {
        return answer;
    }
    std::string &bytes = answer.bytes;
    bytes.reserve(64 + body.interfaceBytes.size());
    putString(bytes, kBodyMagic);
    putU32(bytes, kBodyVersion);
    putU32(bytes, body.segmentCount);
    putU32(bytes, static_cast<std::uint32_t>(body.graphs.size()));
    putString(bytes, body.unit);
    putString(bytes, body.interfaceBytes);
    putU32(bytes, static_cast<std::uint32_t>(body.typeTable.size()));
    for (const std::string &entry : body.typeTable) {
        putString(bytes, entry);
    }
    putU32(bytes, static_cast<std::uint32_t>(body.origins.size()));
    for (const UnitBodyOrigin &origin : body.origins) {
        putString(bytes, origin.source);
        putU64(bytes, origin.startOffset);
        putU64(bytes, origin.endOffset);
        putU32(bytes, origin.parent);
        putU32(bytes, origin.stage);
        putU32(bytes, origin.kind);
        putU32(bytes, origin.synthetic ? 1u : 0u);
        putString(bytes, origin.label);
        putU32(bytes, static_cast<std::uint32_t>(origin.inputs.size()));
        for (const std::uint32_t input : origin.inputs) {
            putU32(bytes, input);
        }
    }
    const auto putGraph = [&](const UnitBodyGraph &graph, auto &self) -> void {
        putU32(bytes, graph.localId);
        putU32(bytes, graph.segment);
        putString(bytes, graph.instanceKey);
        putString(bytes, graph.templateName);
        putU32(bytes, static_cast<std::uint32_t>(graph.templateNamespace.size()));
        for (const std::string &part : graph.templateNamespace) {
            putString(bytes, part);
        }
        putString(bytes, graph.instanceName);
        putString(bytes, graph.qualifiedName);
        putString(bytes, graph.signature);
        putString(bytes, graph.closedSignature);
        putString(bytes, graph.block);
        putU32(bytes, static_cast<std::uint32_t>(graph.callees.size()));
        for (const UnitBodyCallee &callee : graph.callees) {
            putU32(bytes, callee.external ? 1u : 0u);
            putU32(bytes, callee.segment);
            putU32(bytes, callee.localId);
            putU32(bytes, callee.nestedOwner);
            putString(bytes, callee.moduleKey);
            putString(bytes, callee.name);
        }
        putU32(bytes, static_cast<std::uint32_t>(graph.nodeOrigins.size()));
        for (const std::uint32_t origin : graph.nodeOrigins) {
            putU32(bytes, origin);
        }
        putU32(bytes, static_cast<std::uint32_t>(graph.regionOrigins.size()));
        for (const std::uint32_t origin : graph.regionOrigins) {
            putU32(bytes, origin);
        }
        putU32(bytes, graph.graphOrigin);
        putU32(bytes, static_cast<std::uint32_t>(graph.subGraphs.size()));
        for (const UnitBodySubGraph &sub : graph.subGraphs) {
            putU32(bytes, sub.kind);
            putU32(bytes, sub.segment);
            putU32(bytes, sub.localId);
        }
        putU32(bytes, static_cast<std::uint32_t>(graph.nested.size()));
        for (const UnitBodyGraph &nested : graph.nested) {
            self(nested, self);
        }
    };
    for (const UnitBodyGraph &graph : body.graphs) {
        putGraph(graph, putGraph);
    }
    putU32(bytes, static_cast<std::uint32_t>(body.operatorTable.size()));
    for (const std::string &uri : body.operatorTable) {
        putString(bytes, uri);
    }
    answer.encoded = true;
    return answer;
}

bool decodeUnitBody(std::string_view bytes, UnitBody &body, std::string &detail) {
    body = UnitBody{};
    Cursor cursor(bytes);
    std::string magic;
    if (!cursor.text(magic)) {
        detail = "the body ends before its magic";
        return false;
    }
    if (magic != kBodyMagic) {
        detail = "the body does not start with its magic";
        return false;
    }
    std::uint32_t version = 0;
    if (!cursor.u32(version)) {
        detail = "the body ends before its version";
        return false;
    }
    if (version != kBodyVersion) {
        detail = "body version " + std::to_string(version) + ", and this build reads " +
                 std::to_string(kBodyVersion);
        return false;
    }
    std::uint32_t graphCount = 0;
    if (!cursor.u32(body.segmentCount) || !cursor.u32(graphCount)) {
        detail = "the body ends before its counts";
        return false;
    }
    if (graphCount > kCountCeiling) {
        detail = "the body counts " + std::to_string(graphCount) + " graphs";
        return false;
    }
    if (!cursor.text(body.unit) || !cursor.text(body.interfaceBytes)) {
        detail = "the body ends inside its unit's name or interface";
        return false;
    }
    std::uint32_t typeCount = 0;
    if (!cursor.u32(typeCount)) {
        detail = "the body ends before its type table count";
        return false;
    }
    if (typeCount > kCountCeiling) {
        detail = "the body counts " + std::to_string(typeCount) + " types";
        return false;
    }
    body.typeTable.resize(typeCount);
    for (std::uint32_t index = 0; index < typeCount; ++index) {
        if (!cursor.text(body.typeTable[index]) || body.typeTable[index].empty()) {
            detail = "the body ends inside type table entry " + std::to_string(index + 1);
            return false;
        }
    }
    std::uint32_t originCount = 0;
    if (!cursor.u32(originCount)) {
        detail = "the body ends before its source origin count";
        return false;
    }
    if (originCount > kCountCeiling) {
        detail = "the body counts " + std::to_string(originCount) + " source origins";
        return false;
    }
    body.origins.resize(originCount);
    for (std::uint32_t index = 0; index < originCount; ++index) {
        UnitBodyOrigin &origin = body.origins[index];
        if (!cursor.text(origin.source) || !cursor.u64(origin.startOffset) ||
            !cursor.u64(origin.endOffset)) {
            detail = "the body ends inside source origin " + std::to_string(index + 1);
            return false;
        }
        std::uint32_t synthetic = 0;
        if (!cursor.u32(origin.parent) || !cursor.u32(origin.stage) || !cursor.u32(origin.kind) ||
            !cursor.u32(synthetic) || !cursor.text(origin.label)) {
            detail = "the body ends inside source origin " + std::to_string(index + 1);
            return false;
        }
        if (synthetic > 1) {
            detail = "source origin " + std::to_string(index + 1) + " says " +
                     std::to_string(synthetic) + ", and an origin is synthetic or it is not";
            return false;
        }
        origin.synthetic         = synthetic == 1;
        std::uint32_t inputCount = 0;
        if (!cursor.u32(inputCount)) {
            detail =
                "the body ends before source origin " + std::to_string(index + 1) + "'s inputs";
            return false;
        }
        if (inputCount > kCountCeiling) {
            detail = "source origin " + std::to_string(index + 1) + " counts " +
                     std::to_string(inputCount) + " inputs";
            return false;
        }
        origin.inputs.resize(inputCount);
        for (std::uint32_t &input : origin.inputs) {
            if (!cursor.u32(input)) {
                detail =
                    "the body ends inside source origin " + std::to_string(index + 1) + "'s inputs";
                return false;
            }
        }
    }
    std::function<bool(UnitBodyGraph &, const std::string &, std::size_t)> readGraph =
        [&](UnitBodyGraph &graph, const std::string &label, std::size_t depth) -> bool {
        if (depth > kBodyNestingDepth) {
            detail =
                "the body nests graphs more than " + std::to_string(kBodyNestingDepth) + " deep";
            return false;
        }
        if (!cursor.u32(graph.localId) || !cursor.u32(graph.segment)) {
            detail = "the body ends inside " + label;
            return false;
        }
        if (!cursor.text(graph.instanceKey) || !cursor.text(graph.templateName)) {
            detail = "the body ends inside " + label + "'s instance identity";
            return false;
        }
        std::uint32_t namespaceCount = 0;
        if (!cursor.u32(namespaceCount)) {
            detail = "the body ends before " + label + "'s template namespace";
            return false;
        }
        if (namespaceCount > kCountCeiling) {
            detail =
                label + " counts " + std::to_string(namespaceCount) + " template namespace parts";
            return false;
        }
        graph.templateNamespace.resize(namespaceCount);
        for (std::string &part : graph.templateNamespace) {
            if (!cursor.text(part)) {
                detail = "the body ends inside " + label + "'s template namespace";
                return false;
            }
        }
        if (!cursor.text(graph.instanceName) || !cursor.text(graph.qualifiedName) ||
            !cursor.text(graph.signature) || !cursor.text(graph.closedSignature)) {
            detail = "the body ends inside " + label + "'s instance names";
            return false;
        }
        if (!cursor.text(graph.block)) {
            detail = "the body ends inside " + label + "'s block";
            return false;
        }
        std::uint32_t calleeCount = 0;
        if (!cursor.u32(calleeCount)) {
            detail = "the body ends before " + label + "'s callees";
            return false;
        }
        if (calleeCount > kCountCeiling) {
            detail = label + " counts " + std::to_string(calleeCount) + " callees";
            return false;
        }
        graph.callees.resize(calleeCount);
        for (UnitBodyCallee &callee : graph.callees) {
            std::uint32_t external = 0;
            if (!cursor.u32(external) || !cursor.u32(callee.segment) ||
                !cursor.u32(callee.localId) || !cursor.u32(callee.nestedOwner) ||
                !cursor.text(callee.moduleKey) || !cursor.text(callee.name)) {
                detail = "the body ends inside a callee of " + label;
                return false;
            }
            if (external > 1) {
                detail = "a callee of " + label + " says " + std::to_string(external) +
                         ", and a callee is this unit's or another's";
                return false;
            }
            callee.external = external == 1;
        }
        std::uint32_t nodeOriginCount = 0;
        if (!cursor.u32(nodeOriginCount)) {
            detail = "the body ends before " + label + "'s node origins";
            return false;
        }
        if (nodeOriginCount > kCountCeiling) {
            detail = label + " counts " + std::to_string(nodeOriginCount) + " node origins";
            return false;
        }
        graph.nodeOrigins.resize(nodeOriginCount);
        for (std::uint32_t &origin : graph.nodeOrigins) {
            if (!cursor.u32(origin)) {
                detail = "the body ends inside " + label + "'s node origins";
                return false;
            }
        }
        std::uint32_t regionOriginCount = 0;
        if (!cursor.u32(regionOriginCount)) {
            detail = "the body ends before " + label + "'s region origins";
            return false;
        }
        if (regionOriginCount > kCountCeiling) {
            detail = label + " counts " + std::to_string(regionOriginCount) + " region origins";
            return false;
        }
        graph.regionOrigins.resize(regionOriginCount);
        for (std::uint32_t &origin : graph.regionOrigins) {
            if (!cursor.u32(origin)) {
                detail = "the body ends inside " + label + "'s region origins";
                return false;
            }
        }
        if (!cursor.u32(graph.graphOrigin)) {
            detail = "the body ends before " + label + "'s graph origin";
            return false;
        }
        std::uint32_t subGraphCount = 0;
        if (!cursor.u32(subGraphCount)) {
            detail = "the body ends before " + label + "'s subgraphs";
            return false;
        }
        if (subGraphCount > kCountCeiling) {
            detail = label + " counts " + std::to_string(subGraphCount) + " subgraphs";
            return false;
        }
        graph.subGraphs.resize(subGraphCount);
        for (UnitBodySubGraph &sub : graph.subGraphs) {
            if (!cursor.u32(sub.kind) || !cursor.u32(sub.segment) || !cursor.u32(sub.localId)) {
                detail = "the body ends inside a subgraph entry of " + label;
                return false;
            }
        }
        std::uint32_t nestedCount = 0;
        if (!cursor.u32(nestedCount)) {
            detail = "the body ends before " + label + "'s nested graphs";
            return false;
        }
        if (nestedCount > kCountCeiling) {
            detail = label + " counts " + std::to_string(nestedCount) + " nested graphs";
            return false;
        }
        graph.nested.resize(nestedCount);
        for (std::uint32_t nested = 0; nested < nestedCount; ++nested) {
            if (!readGraph(
                    graph.nested[nested],
                    label + "'s nested graph " + std::to_string(nested),
                    depth + 1)) {
                return false;
            }
        }
        return true;
    };
    body.graphs.resize(graphCount);
    for (std::uint32_t index = 0; index < graphCount; ++index) {
        if (!readGraph(body.graphs[index], "graph " + std::to_string(index), 1)) {
            return false;
        }
    }
    std::uint32_t operatorCount = 0;
    if (!cursor.u32(operatorCount)) {
        detail = "the body ends before its operator table count";
        return false;
    }
    if (operatorCount > kCountCeiling) {
        detail = "the body counts " + std::to_string(operatorCount) + " operators";
        return false;
    }
    body.operatorTable.resize(operatorCount);
    for (std::uint32_t index = 0; index < operatorCount; ++index) {
        if (!cursor.text(body.operatorTable[index]) || body.operatorTable[index].empty()) {
            detail = "the body ends inside operator table entry " + std::to_string(index + 1);
            return false;
        }
    }
    if (!cursor.atEnd()) {
        detail = "the body ends before its bytes do";
        return false;
    }
    std::string reason;
    if (!checkUnit(body, reason)) {
        detail = reason;
        return false;
    }
    return true;
}

bool resolveUnitBody(
    const UnitBody &body, std::span<const UnitNumbering> units,
    std::vector<std::vector<UnitBodyCalleeTarget>> &resolved, std::string &detail,
    std::span<const std::uint32_t> nestedGraphNumbers) {
    std::map<std::string, const UnitNumbering *> byKey;
    for (const UnitNumbering &numbering : units) {
        if (!byKey.emplace(numbering.moduleKey, &numbering).second) {
            detail = "the program numbers unit '" + numbering.moduleKey + "' twice";
            return false;
        }
    }
    std::vector<FlatGraph> flat;
    if (!flatGraphsOf(body, flat, detail)) {
        return false;
    }
    if (flat.size() - body.graphs.size() != nestedGraphNumbers.size()) {
        detail = "the body holds " + std::to_string(flat.size() - body.graphs.size()) +
                 " nested graph(s) and the caller gave " +
                 std::to_string(nestedGraphNumbers.size()) + " number(s)";
        return false;
    }
    resolved.assign(flat.size(), {});
    for (std::size_t index = 0; index < flat.size(); ++index) {
        const UnitBodyGraph &graph                 = *flat[index].graph;
        std::vector<UnitBodyCalleeTarget> &targets = resolved[index];
        targets.reserve(graph.callees.size());
        const std::string graphName = "graph " + std::to_string(graph.localId) + " of segment " +
                                      std::to_string(graph.segment);
        for (const UnitBodyCallee &callee : graph.callees) {
            if (!callee.name.empty()) {
                UnitBodyCalleeTarget target;
                target.named = true;
                target.name  = callee.name;
                targets.push_back(std::move(target));
                continue;
            }
            const std::string key = callee.external ? callee.moduleKey : body.unit;
            const auto found      = byKey.find(key);
            if (found == byKey.end()) {
                detail = graphName + " calls unit '" + key + "', and the program does not hold it";
                return false;
            }
            const UnitNumbering &numbering = *found->second;
            uint32_t programNumber         = 0;
            if (!callee.external && callee.segment == 2) {
                if (callee.nestedOwner >= flat.size() ||
                    callee.localId >= flat[callee.nestedOwner].graph->nested.size()) {
                    detail = graphName + " calls nested graph " + std::to_string(callee.localId) +
                             " of graph " + std::to_string(callee.nestedOwner) +
                             ", and the body does not hold it";
                    return false;
                }
                // The nested graphs follow the top-level ones in the flat list, in the order the
                // owner lists them; a child's flat id is the entry whose owner and ordinal name it.
                for (std::size_t nested = body.graphs.size(); nested < flat.size(); ++nested) {
                    if (flat[nested].owner == static_cast<std::int64_t>(callee.nestedOwner) &&
                        flat[nested].ordinal == callee.localId) {
                        programNumber = nestedGraphNumbers[nested - body.graphs.size()];
                        break;
                    }
                }
            } else if (!callee.external && callee.segment == 1) {
                if (callee.localId >= numbering.instanceGraphNumbers.size()) {
                    detail = graphName + " calls instance graph " + std::to_string(callee.localId) +
                             " of its own unit, and the unit has no program number for it";
                    return false;
                }
                programNumber = numbering.instanceGraphNumbers[callee.localId];
            } else {
                if (callee.localId >= numbering.graphCount) {
                    detail = graphName + " calls graph " + std::to_string(callee.localId) +
                             " of '" + key + "', which holds " +
                             std::to_string(numbering.graphCount);
                    return false;
                }
                programNumber = numbering.firstGraphNumber + callee.localId;
            }
            UnitBodyCalleeTarget target;
            target.moduleKey          = key;
            target.localId            = callee.localId;
            target.programGraphNumber = programNumber;
            targets.push_back(std::move(target));
        }
    }
    return true;
}

bool unitBodyLoadable() { return true; }

} // namespace camel::compile::cache