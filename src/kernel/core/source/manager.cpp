// Copyright (c) the OpenCML Organization
// SPDX-License-Identifier: MIT

#include "camel/core/source/manager.h"

#include <algorithm>
#include <cstring>

using camel::core::error::CharPos;
using camel::core::error::CharRange;
using camel::core::error::TokenRange;

namespace camel::source {

namespace {

// Precompute each line's start offset so offset -> line/column only needs one upper_bound later.
std::vector<size_t> buildLineStarts(const std::string &content) {
    std::vector<size_t> lineStarts = {0};
    const char *const begin        = content.data();
    const char *const end          = begin + content.size();
    for (const char *at = begin; (at = static_cast<const char *>(std::memchr(at, 10, end - at)));) {
        lineStarts.push_back(static_cast<size_t>(++at - begin));
    }
    return lineStarts;
}

} // namespace

std::string to_string(OriginStage stage) {
    switch (stage) {
    case OriginStage::Parser:
        return "Parser";
    case OriginStage::AST:
        return "AST";
    case OriginStage::GCT:
        return "GCT";
    case OriginStage::GIR:
        return "GIR";
    case OriginStage::Bytecode:
        return "Bytecode";
    case OriginStage::Runtime:
        return "Runtime";
    case OriginStage::Synthetic:
        return "Synthetic";
    }
    return "Unknown";
}

std::string to_string(OriginKind kind) {
    switch (kind) {
    case OriginKind::Source:
        return "Source";
    case OriginKind::AstNode:
        return "AstNode";
    case OriginKind::GctNode:
        return "GctNode";
    case OriginKind::GirNode:
        return "GirNode";
    case OriginKind::Graph:
        return "Graph";
    case OriginKind::BytecodePc:
        return "BytecodePc";
    case OriginKind::RuntimeSite:
        return "RuntimeSite";
    case OriginKind::Combined:
        return "Combined";
    case OriginKind::Synthetic:
        return "Synthetic";
    }
    return "Unknown";
}

std::string to_string(SemanticRole role) {
    switch (role) {
    case SemanticRole::Whole:
        return "whole";
    case SemanticRole::Operator:
        return "operator";
    case SemanticRole::Keyword:
        return "keyword";
    case SemanticRole::Callee:
        return "callee";
    case SemanticRole::Receiver:
        return "receiver";
    case SemanticRole::Argument:
        return "argument";
    case SemanticRole::ArgList:
        return "argList";
    case SemanticRole::BranchCondition:
        return "branchCondition";
    case SemanticRole::BranchTarget:
        return "branchTarget";
    case SemanticRole::ValueProducer:
        return "valueProducer";
    case SemanticRole::BindingName:
        return "bindingName";
    case SemanticRole::MemberName:
        return "memberName";
    case SemanticRole::IndexExpr:
        return "indexExpr";
    case SemanticRole::FuncName:
        return "funcName";
    case SemanticRole::ReturnType:
        return "returnType";
    case SemanticRole::Parameter:
        return "parameter";
    case SemanticRole::GenericParameter:
        return "genericParameter";
    case SemanticRole::GenericArgument:
        return "genericArgument";
    case SemanticRole::CaseValue:
        return "caseValue";
    case SemanticRole::CaseBody:
        return "caseBody";
    case SemanticRole::Capture:
        return "capture";
    }
    return "unknown";
}

source_file_id_t SourceManager::registerFile(const std::string &path, const std::string &content) {
    auto it = pathToId_.find(path);
    if (it != pathToId_.end()) {
        SourceFile &file      = files_.at(it->second);
        file.content          = content;
        file.lineStarts       = buildLineStarts(content);
        return file.id;
    }

    source_file_id_t id = static_cast<source_file_id_t>(files_.size());
    files_.push_back(
        SourceFile{
            .id         = id,
            .path       = path,
            .content    = content,
            .lineStarts = buildLineStarts(content)});
    pathToId_[path] = id;
    return id;
}

std::optional<source_file_id_t> SourceManager::findFileId(const std::string &path) const {
    auto it = pathToId_.find(path);
    if (it == pathToId_.end()) {
        return std::nullopt;
    }
    return it->second;
}

const SourceFile *SourceManager::file(source_file_id_t id) const {
    if (id == kInvalidSourceFileId || id >= files_.size()) {
        return nullptr;
    }
    return &files_[id];
}

CharPos SourceManager::offsetToPos(source_file_id_t fileId, size_t offset) const {
    const SourceFile *src = file(fileId);
    if (!src) {
        return {};
    }
    size_t capped = std::min(offset, src->content.size());
    auto it       = std::upper_bound(src->lineStarts.begin(), src->lineStarts.end(), capped);
    size_t line =
        it == src->lineStarts.begin() ? 0 : static_cast<size_t>(it - src->lineStarts.begin() - 1);
    // The column counts characters (code points), as the positions of tokens do, so a
    // diagnostic placed by a span and one placed by a token agree on a line with non-ASCII
    // text.
    size_t col = 0;
    for (size_t i = src->lineStarts[line]; i < capped; ++i) {
        if ((static_cast<unsigned char>(src->content[i]) & 0xC0) != 0x80) {
            ++col;
        }
    }
    return {line, col};
}

std::string_view SourceManager::lineText(source_file_id_t fileId, size_t line) const {
    const SourceFile *src = file(fileId);
    if (!src || line >= src->lineStarts.size()) {
        return {};
    }
    size_t begin = src->lineStarts[line];
    size_t end =
        line + 1 < src->lineStarts.size() ? src->lineStarts[line + 1] - 1 : src->content.size();
    if (end > begin && src->content[end - 1] == '\r') {
        --end;
    }
    return std::string_view(src->content).substr(begin, end - begin);
}

span_id_t SpanArena::create(source_file_id_t fileId, size_t startOffset, size_t endOffset) {
    if (fileId == kInvalidSourceFileId) {
        return kInvalidSpanId;
    }
    span_id_t id = static_cast<span_id_t>(spans_.size());
    spans_.push_back(
        SourceSpan{
            .id          = id,
            .fileId      = fileId,
            .startOffset = startOffset,
            .endOffset   = std::max(startOffset, endOffset)});
    return id;
}

const SourceSpan *SpanArena::span(span_id_t id) const {
    if (id == kInvalidSpanId || id >= spans_.size()) {
        return nullptr;
    }
    return &spans_[id];
}

origin_id_t OriginTable::create(
    span_id_t primarySpan, OriginStage stage, OriginKind kind, std::string label, bool synthetic,
    std::vector<origin_id_t> inputs) {
    origin_id_t id = static_cast<origin_id_t>(origins_.size());
    origins_.push_back(
        OriginRecord{
            .id          = id,
            .primarySpan = primarySpan,
            .parent      = kInvalidOriginId,
            .stage       = stage,
            .kind        = kind,
            .synthetic   = synthetic,
            .label       = std::move(label),
            .inputs      = std::move(inputs)});
    return id;
}

origin_id_t OriginTable::derive(
    origin_id_t parent, OriginStage stage, OriginKind kind, std::string label,
    span_id_t primarySpan, bool synthetic, std::vector<origin_id_t> inputs) {
    // If the derived node does not specify a span, inherit the parent's primary span along the
    // main derivation chain. This is the basis for source recovery after lossy GCT/GIR lowering.
    if (primarySpan == kInvalidSpanId) {
        if (const OriginRecord *parentOrigin = origin(parent)) {
            primarySpan = parentOrigin->primarySpan;
        }
    }
    origin_id_t id =
        create(primarySpan, stage, kind, std::move(label), synthetic, std::move(inputs));
    origins_.back().parent = parent;
    return id;
}

const OriginRecord *OriginTable::origin(origin_id_t id) const {
    if (id == kInvalidOriginId || id >= origins_.size()) {
        return nullptr;
    }
    return &origins_[static_cast<size_t>(id)];
}

void DebugMap::registerGraphOrigin(camel::runtime::GraphId graph, origin_id_t origin) {
    if (camel::runtime::isValid(graph) && origin != kInvalidOriginId) {
        graphOrigins_[graph] = origin;
    }
}

void DebugMap::registerEntryOrigin(origin_id_t origin) {
    if (origin != kInvalidOriginId) {
        entryOrigin_ = origin;
    }
}

void DebugMap::registerNodeOrigin(const std::string &nodeId, origin_id_t origin) {
    if (!nodeId.empty() && origin != kInvalidOriginId) {
        nodeOrigins_[nodeId] = origin;
    }
}

code_image_id_t DebugMap::openCodeImage() {
    const code_image_id_t image = nextCodeImage_;
    ++nextCodeImage_;
    pcImages_.emplace(image, PcImageRows{});
    return image;
}

void DebugMap::releaseCodeImage(code_image_id_t image) { pcImages_.erase(image); }

void DebugMap::releasePcOrigins(
    code_image_id_t image, camel::runtime::GraphId graph, size_t start) {
    auto imageRows = pcImages_.find(image);
    if (imageRows == pcImages_.end()) {
        return;
    }
    auto graphRows = imageRows->second.byGraph.find(graph);
    if (graphRows == imageRows->second.byGraph.end()) {
        return;
    }
    graphRows->second.erase(start);
    if (graphRows->second.empty()) {
        imageRows->second.byGraph.erase(graphRows);
    }
}

void DebugMap::setPcOrigins(
    code_image_id_t image, camel::runtime::GraphId graph, size_t start, size_t length,
    std::unordered_map<size_t, origin_id_t> origins) {
    if (image == kInvalidCodeImageId || !camel::runtime::isValid(graph)) {
        return;
    }
    auto imageRows = pcImages_.find(image);
    if (imageRows == pcImages_.end()) {
        return;
    }
    // The rows are the rows of this range and no other: the range is replaced whole, and it is
    // registered even when no instruction in it has an origin, so that a pc in the range is
    // answered from this image and does not read a row a range that stood at the same pc before
    // left behind. A range is what a compile made of a graph in one image; an image holds the
    // ranges the graphs it was compiled for were given, and the back end that owns the image
    // gives each back when the version that holds it is freed.
    std::erase_if(origins, [](const auto &row) { return row.second == kInvalidOriginId; });
    auto &range  = imageRows->second.byGraph[graph][start];
    range.length = length;
    range.rows   = std::move(origins);
}

origin_id_t DebugMap::graphOrigin(camel::runtime::GraphId graph) const {
    auto it = graphOrigins_.find(graph);
    return it == graphOrigins_.end() ? kInvalidOriginId : it->second;
}

void DebugMap::registerUnitGraphOrigin(
    std::uint32_t unitIndex, std::uint32_t local, origin_id_t origin) {
    if (origin != kInvalidOriginId) {
        unitGraphOrigins_[(static_cast<std::uint64_t>(unitIndex) << 32) | local] = origin;
    }
}

origin_id_t DebugMap::unitGraphOrigin(std::uint32_t unitIndex, std::uint32_t local) const {
    auto it = unitGraphOrigins_.find((static_cast<std::uint64_t>(unitIndex) << 32) | local);
    return it == unitGraphOrigins_.end() ? kInvalidOriginId : it->second;
}

origin_id_t DebugMap::nodeOrigin(const std::string &nodeId) const {
    auto it = nodeOrigins_.find(nodeId);
    return it == nodeOrigins_.end() ? kInvalidOriginId : it->second;
}

origin_id_t DebugMap::pcOrigin(camel::runtime::GraphId graph, size_t pc) const {
    if (!camel::runtime::isValid(graph)) {
        return kInvalidOriginId;
    }
    // The image is settled before the row: the open images are asked from the newest to the
    // oldest, and the first one whose range of `graph` holds `pc` owns the instruction. Its rows
    // alone answer; no row there means the instruction has no origin, not that an earlier image's
    // row at the same pc is meant.
    for (auto image = pcImages_.rbegin(); image != pcImages_.rend(); ++image) {
        auto graphRows = image->second.byGraph.find(graph);
        if (graphRows == image->second.byGraph.end()) {
            continue;
        }
        auto range = graphRows->second.upper_bound(pc);
        if (range == graphRows->second.begin()) {
            continue;
        }
        --range;
        if (pc >= range->first + range->second.length) {
            continue;
        }
        auto row = range->second.rows.find(pc);
        return row == range->second.rows.end() ? kInvalidOriginId : row->second;
    }
    return kInvalidOriginId;
}

size_t DebugMap::pcOriginRowCount() const {
    size_t count = 0;
    for (const auto &imageRows : pcImages_) {
        for (const auto &graphRows : imageRows.second.byGraph) {
            for (const auto &range : graphRows.second) {
                count += range.second.rows.size();
            }
        }
    }
    return count;
}

void OriginSemanticMap::registerBundle(origin_id_t origin, SemanticBundle bundle) {
    if (origin == kInvalidOriginId) {
        return;
    }
    if (bundle.mainOrigin == kInvalidOriginId) {
        bundle.mainOrigin = origin;
    }
    if (origin >= kDenseLimit) {
        sparse_[origin] = std::move(bundle);
        return;
    }
    const auto index = static_cast<size_t>(origin);
    if (index >= slots_.size()) {
        slots_.resize(index + 1, 0);
    }
    if (slots_[index] != 0) {
        bundles_[slots_[index] - 1] = std::move(bundle);
        return;
    }
    bundles_.push_back(std::move(bundle));
    slots_[index] = static_cast<uint32_t>(bundles_.size());
}

const SemanticBundle *OriginSemanticMap::bundle(origin_id_t origin) const {
    if (origin < slots_.size()) {
        const uint32_t slot = slots_[static_cast<size_t>(origin)];
        return slot == 0 ? nullptr : &bundles_[slot - 1];
    }
    if (sparse_.empty()) {
        return nullptr;
    }
    auto it = sparse_.find(origin);
    return it == sparse_.end() ? nullptr : &it->second;
}

void EntitySemanticMap::registerBundle(const std::string &entityId, SemanticBundle bundle) {
    if (entityId.empty()) {
        return;
    }
    bundles_[entityId] = std::move(bundle);
}

const SemanticBundle *EntitySemanticMap::bundle(const std::string &entityId) const {
    auto it = bundles_.find(entityId);
    return it == bundles_.end() ? nullptr : &it->second;
}

source_file_id_t SourceContext::registerFile(const std::string &path, const std::string &content) {
    return manager_.registerFile(path, content);
}

std::optional<source_file_id_t> SourceContext::findFileId(const std::string &path) const {
    return manager_.findFileId(path);
}

span_id_t
SourceContext::createSpan(source_file_id_t fileId, size_t startOffset, size_t endOffset) {
    return spans_.create(fileId, startOffset, endOffset);
}

origin_id_t SourceContext::createOrigin(
    span_id_t primarySpan, OriginStage stage, OriginKind kind, std::string label, bool synthetic,
    std::vector<origin_id_t> inputs) {
    return origins_
        .create(primarySpan, stage, kind, std::move(label), synthetic, std::move(inputs));
}

origin_id_t SourceContext::deriveOrigin(
    origin_id_t parent, OriginStage stage, OriginKind kind, std::string label,
    span_id_t primarySpan, bool synthetic, std::vector<origin_id_t> inputs) {
    return origins_
        .derive(parent, stage, kind, std::move(label), primarySpan, synthetic, std::move(inputs));
}

CharRange SourceContext::resolveSpan(span_id_t spanId) const {
    const SourceSpan *sp = spans_.span(spanId);
    if (!sp || !sp->valid()) {
        return {};
    }
    return {
        manager_.offsetToPos(sp->fileId, sp->startOffset),
        manager_.offsetToPos(sp->fileId, sp->endOffset)};
}

CharRange SourceContext::resolveOrigin(origin_id_t originId) const {
    const OriginRecord *rec = origins_.origin(originId);
    if (!rec) {
        return {};
    }
    // The current implementation defines an origin's effective source range as primarySpan.
    // Even when inputs contain multiple sources, external presentation still prefers the primary
    // span.
    return resolveSpan(rec->primarySpan);
}

const SourceFile *SourceContext::fileForSpan(span_id_t spanId) const {
    const SourceSpan *sp = spans_.span(spanId);
    if (!sp || !sp->valid()) {
        return nullptr;
    }
    return manager_.file(sp->fileId);
}

const SourceFile *SourceContext::fileForOrigin(origin_id_t originId) const {
    const OriginRecord *rec = origins_.origin(originId);
    if (!rec) {
        return nullptr;
    }
    return fileForSpan(rec->primarySpan);
}

std::string SourceContext::pathForSpan(span_id_t spanId) const {
    const SourceFile *file = fileForSpan(spanId);
    return file ? file->path : "";
}

std::string SourceContext::pathForOrigin(origin_id_t originId) const {
    const SourceFile *file = fileForOrigin(originId);
    return file ? file->path : "";
}

void SourceContext::registerAstSemantic(origin_id_t origin, SemanticBundle bundle) {
    astSemantic_.registerBundle(origin, std::move(bundle));
}

void SourceContext::registerGctSemantic(origin_id_t origin, SemanticBundle bundle) {
    gctSemantic_.registerBundle(origin, std::move(bundle));
}

void SourceContext::registerGirGraphSemantic(camel::runtime::GraphId graph, SemanticBundle bundle) {
    if (camel::runtime::isValid(graph)) {
        girGraphs_[graph] = std::move(bundle);
    }
}

const SemanticBundle *SourceContext::astSemantic(origin_id_t origin) const {
    return astSemantic_.bundle(origin);
}

const SemanticBundle *SourceContext::gctSemantic(origin_id_t origin) const {
    return gctSemantic_.bundle(origin);
}

const SemanticBundle *SourceContext::girGraphSemantic(camel::runtime::GraphId graph) const {
    auto it = girGraphs_.find(graph);
    return it == girGraphs_.end() ? nullptr : &it->second;
}

void SourceContext::registerUnitGirGraphSemantic(
    std::uint32_t unitIndex, std::uint32_t local, SemanticBundle bundle) {
    unitGirGraphs_[(static_cast<std::uint64_t>(unitIndex) << 32) | local] = std::move(bundle);
}

const SemanticBundle *
SourceContext::unitGirGraphSemantic(std::uint32_t unitIndex, std::uint32_t local) const {
    auto it = unitGirGraphs_.find((static_cast<std::uint64_t>(unitIndex) << 32) | local);
    return it == unitGirGraphs_.end() ? nullptr : &it->second;
}

const SemanticBundle *SourceContext::girNodeSemantic(const std::string &entityId) const {
    if (entityId.empty()) {
        return nullptr;
    }
    return girNodes_.bundle(entityId);
}

void SourceContext::cloneGirGraphDebugInfo(
    camel::runtime::GraphId from, camel::runtime::GraphId to) {
    if (!camel::runtime::isValid(from) || !camel::runtime::isValid(to) || from == to) {
        return;
    }
    if (auto origin = debugMap_.graphOrigin(from); origin != kInvalidOriginId) {
        debugMap_.registerGraphOrigin(to, origin);
    }
    if (const auto *bundle = girGraphSemantic(from)) {
        girGraphs_[to] = *bundle;
    }
}

void SourceContext::registerGirNodeOriginBundle(origin_id_t origin, SemanticBundle bundle) {
    if (origin == kInvalidOriginId) {
        return;
    }
    girNodeByOrigin_.registerBundle(origin, std::move(bundle));
}

void SourceContext::setCurrentRuntimeOrigin(origin_id_t origin) {
    std::lock_guard<std::mutex> lock(runtimeOriginMutex_);
    currentRuntimeOrigin_ = origin;
}

origin_id_t SourceContext::currentRuntimeOrigin() const {
    std::lock_guard<std::mutex> lock(runtimeOriginMutex_);
    return currentRuntimeOrigin_;
}

} // namespace camel::source
