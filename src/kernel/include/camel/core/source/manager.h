// Copyright (c) the OpenCML Organization
// SPDX-License-Identifier: MIT

#pragma once

#include "camel/core/error/diagnostics/range.h"
#include "camel/core/source/ids.h"
#include "camel/runtime/graph_id.h"
#include "camel/runtime/node_ref.h"

#include <algorithm>
#include <cstdint>
#include <deque>
#include <memory>
#include <mutex>
#include <optional>
#include <string>
#include <string_view>
#include <unordered_map>
#include <utility>
#include <vector>

namespace camel::source {

/// A draft node, as the graph layer names one: its draft, that draft's epoch and the node's number
/// in it. The three together are the identity of a node inside a draft, which a bare number is not:
/// numbers are reused when a draft is rebuilt.
using gir_draft_node_ref_t = camel::runtime::DraftNodeRef;

/// Mark which compilation stage an origin came from, for diagnostics and debugger traces.
enum class OriginStage : uint8_t {
    Parser,
    AST,
    GCT,
    GIR,
    Bytecode,
    Runtime,
    Synthetic,
};

/// Mark the entity kind represented by an origin. An entity's position and semantic identity are
/// described by stage + kind together.
enum class OriginKind : uint8_t {
    Source,
    AstNode,
    GctNode,
    GirNode,
    Graph,
    BytecodePc,
    RuntimeSite,
    Combined,
    Synthetic,
};

std::string to_string(OriginStage stage);
std::string to_string(OriginKind kind);

/// Semantic part roles.
/// These roles do not replace primarySpan; they provide unified names for reverse mapping
/// from "primary span + semantic part".
enum class SemanticRole : uint8_t {
    Whole,
    Operator,
    Keyword,
    Callee,
    Receiver,
    Argument,
    ArgList,
    BranchCondition,
    BranchTarget,
    ValueProducer,
    BindingName,
    MemberName,
    IndexExpr,
    FuncName,
    ReturnType,
    Parameter,
    GenericParameter,
    GenericArgument,
    CaseValue,
    CaseBody,
    Capture,
};

std::string to_string(SemanticRole role);

/// Canonical cache for a single source file. Stores the full text and line start offsets for
/// offset -> line/column queries.
struct SourceFile {
    source_file_id_t id = kInvalidSourceFileId;
    std::string path;    // Logical or absolute path, used as the debugger/LSP file ID.
    std::string content; // Original file text; all span offsets are relative to it.
    std::vector<size_t> lineStarts = {
        0}; // Byte offset of each line start for fast line/column lookup.
};

/// Canonicalized source span. All stages reference it indirectly via SpanId instead of copying
/// CharRange.
struct SourceSpan {
    span_id_t id            = kInvalidSpanId;
    source_file_id_t fileId = kInvalidSourceFileId;
    size_t startOffset      = 0; // Half-open interval start, a byte offset into the file text.
    size_t endOffset        = 0; // Half-open interval end, a byte offset into the file text.

    bool valid() const { return id != kInvalidSpanId && fileId != kInvalidSourceFileId; }
};

/// Unified record for "which source code this entity came from" across stages.
/// parent is the main derivation chain; inputs is an optional multi-source input set.
struct OriginRecord {
    origin_id_t id        = kInvalidOriginId;
    span_id_t primarySpan = kInvalidSpanId; // Primary source span shown for this entity.
    origin_id_t parent =
        kInvalidOriginId; // Main derivation source, e.g. a GCT node from an AST node.
    OriginStage stage = OriginStage::Synthetic;
    OriginKind kind   = OriginKind::Synthetic;
    bool synthetic    = false;       // True if the entity is not directly present in source code.
    std::string label;               // Debug-friendly stage label, such as gct.data / gir.cast.
    std::vector<origin_id_t> inputs; // Extra sources for desugaring or merge scenarios.
};

/// Named source for a semantic part.
/// origin may point to a token-level anchor, an expression source, or a lower-level lowering
/// product.
struct SemanticPart {
    SemanticRole role  = SemanticRole::Whole;
    origin_id_t origin = kInvalidOriginId;
    int32_t slot       = -1; // Ordered index for parameters, branches, etc.; -1 when unnumbered.
    std::string label;       // For example "lhs", "rhs", "else", or "kwargs".
};

/// Semantic source bundle for an execution entity.
/// mainOrigin provides a stable fallback; parts / mergedInputs enable finer-grained debugging and
/// reverse mapping.
struct SemanticBundle {
    origin_id_t mainOrigin = kInvalidOriginId;
    std::vector<SemanticPart> parts;
    std::vector<origin_id_t> mergedInputs;
    bool synthetic = false;
    std::string syntheticReason;
};

/// Source-file registry and line/column lookup service.
class SourceManager {
  public:
    source_file_id_t registerFile(const std::string &path, const std::string &content);
    std::optional<source_file_id_t> findFileId(const std::string &path) const;
    const SourceFile *file(source_file_id_t id) const;
    /// Line and column (both 0-based) of a byte offset; the column counts code points.
    camel::core::error::CharPos offsetToPos(source_file_id_t fileId, size_t offset) const;
    /// The text of a 0-based line without its line terminator; empty when out of range.
    std::string_view lineText(source_file_id_t fileId, size_t line) const;

  private:
    std::vector<SourceFile> files_ = {SourceFile{}};
    std::unordered_map<std::string, source_file_id_t> pathToId_; // path -> SourceFileId
};

/// Centralized storage for spans. A span has no stage semantics; it only identifies a source range.
class SpanArena {
  public:
    span_id_t create(source_file_id_t fileId, size_t startOffset, size_t endOffset);
    const SourceSpan *span(span_id_t id) const;
    /// Room for `more` spans, so that creating them does not move the ones there are.
    void reserve(size_t more) {
        if (spans_.capacity() - spans_.size() < more) {
            spans_.reserve(std::max(spans_.capacity() * 2, spans_.size() + more));
        }
    }

  private:
    std::vector<SourceSpan> spans_ = {SourceSpan{}};
};

/// Centralized storage for origins. create creates root origins; derive walks the compilation chain
/// to create new entities.
class OriginTable {
  public:
    origin_id_t create(
        span_id_t primarySpan, OriginStage stage, OriginKind kind, std::string label = "",
        bool synthetic = false, std::vector<origin_id_t> inputs = {});
    origin_id_t derive(
        origin_id_t parent, OriginStage stage, OriginKind kind, std::string label = "",
        span_id_t primarySpan = kInvalidSpanId, bool synthetic = false,
        std::vector<origin_id_t> inputs = {});
    const OriginRecord *origin(origin_id_t id) const;
    /// Room for `more` origins, so that creating them does not move the ones there are.
    void reserve(size_t more) {
        if (origins_.capacity() - origins_.size() < more) {
            origins_.reserve(std::max(origins_.capacity() * 2, origins_.size() + more));
        }
    }

  private:
    std::vector<OriginRecord> origins_ = {OriginRecord{}};
};

/// Lightweight index for debugger queries.
/// It stores no spans, only stable execution-entity -> OriginId mappings.
class DebugMap {
  public:
    void registerGraphOrigin(camel::runtime::GraphId graph, origin_id_t origin);
    /// Where `main` is written. The entry graph is rewritten (and renamed) by passes, the
    /// question "where is main" outlives that.
    void registerEntryOrigin(origin_id_t origin);
    void registerNodeOrigin(const std::string &nodeId, origin_id_t origin);
    /// The origin of every instruction of `graph`'s bytecode that has one, replacing the rows the
    /// graph had: a compile produces a graph's table whole, and a version compiled again publishes
    /// a new table instead of adding rows to the old one, so an instruction the image no longer
    /// holds cannot be answered.
    void
    setPcOrigins(camel::runtime::GraphId graph, std::unordered_map<size_t, origin_id_t> origins);
    origin_id_t graphOrigin(camel::runtime::GraphId graph) const;
    /// The same question asked of a compile: a unit numbers its own graphs (handoff section 6, step
    /// 2), so before a program gives a graph an id, the graph is named by the unit's index and its
    /// id in that unit -- a name that does not depend on what the other units are or the order they
    /// are loaded in. The program-id table above is what a loaded program asks; both exist until
    /// the loader republishes one from the other, which is what makes this a step and not a
    /// rewrite.
    void registerUnitGraphOrigin(std::uint32_t unitIndex, std::uint32_t local, origin_id_t origin);
    origin_id_t unitGraphOrigin(std::uint32_t unitIndex, std::uint32_t local) const;
    origin_id_t entryOrigin() const { return entryOrigin_; }
    origin_id_t nodeOrigin(const std::string &nodeId) const;
    /// The origin of instruction `pc` in `graph`'s bytecode, or invalid when the graph has no row
    /// for it. The graph is part of the question: one process compiles more than one program, and
    /// each numbers instructions from the start of its own image, so a pc alone names an
    /// instruction of some graph and not the instruction of a particular one -- asking with the
    /// graph that is running is what makes a pc of another graph answer "not mine".
    origin_id_t pcOrigin(camel::runtime::GraphId graph, size_t pc) const;

  private:
    std::unordered_map<camel::runtime::GraphId, origin_id_t> graphOrigins_; // GraphId -> origin
    std::unordered_map<std::uint64_t, origin_id_t> unitGraphOrigins_; // (unit index, local id)
    origin_id_t entryOrigin_ = kInvalidOriginId;
    std::unordered_map<std::string, origin_id_t> nodeOrigins_;       // node entity id -> origin
    // One table per graph, keyed by the graph the pcs belong to. A table is the whole of its
    // graph's pc numbering: the compile that made the bytecode filled it, and nothing else writes
    // a row into another graph's table.
    std::unordered_map<camel::runtime::GraphId, std::unordered_map<size_t, origin_id_t>>
        pcOrigins_; // (graph, bytecode pc) -> origin
};

/// Semantic side table keyed by OriginId, mainly for tree-like stages such as AST/GCT.
///
/// Origin ids are handed out in order by the OriginTable, and a stage registers a bundle for
/// most of the origins it creates, so the table is an array indexed by origin, not a hash
/// table: every AST and GCT node is looked up here while the next stage is built.
///  - `slots_[origin]` is 1 + the index of the origin's bundle in `bundles_`, 0 for none.
///  - `bundles_` is a deque: a bundle keeps its address while others are registered, so a
///    pointer returned by bundle() stays valid for the life of the table.
///  - An id beyond kDenseLimit (none is created today) is kept in `sparse_`, so that an id
///    that did not come from the table cannot make the array grow without bound.
class OriginSemanticMap {
  public:
    /// Stores `bundle` for `origin`, replacing one registered before. The invalid origin is
    /// ignored.
    void registerBundle(origin_id_t origin, SemanticBundle bundle);
    /// The bundle of `origin`, or null.
    const SemanticBundle *bundle(origin_id_t origin) const;

  private:
    static constexpr origin_id_t kDenseLimit = origin_id_t{1} << 28;

    std::vector<uint32_t> slots_;
    std::deque<SemanticBundle> bundles_;
    std::unordered_map<origin_id_t, SemanticBundle> sparse_;
};

/// A side table keyed by stable execution entity IDs. It mainly serves GIR graphs/nodes and the
/// debugger.
class EntitySemanticMap {
  public:
    void registerBundle(const std::string &entityId, SemanticBundle bundle);
    const SemanticBundle *bundle(const std::string &entityId) const;

  private:
    std::unordered_map<std::string, SemanticBundle> bundles_;
};

/// Shared source-code mapping context for both compile time and runtime.
/// This is the single entry point for the whole system: files, spans, origins, debug map, and
/// the current execution point all live here.
class SourceContext {
  public:
    source_file_id_t registerFile(const std::string &path, const std::string &content);
    std::optional<source_file_id_t> findFileId(const std::string &path) const;

    /// A span of `fileId` from byte offset `startOffset` to `endOffset` (half-open).
    span_id_t createSpan(source_file_id_t fileId, size_t startOffset, size_t endOffset);
    /// Announces `spans` spans and `origins` origins to come, on top of those there are: the
    /// tables grow once instead of doubling their way up, and the ones already made stay put.
    void reserveOrigins(size_t spans, size_t origins) {
        spans_.reserve(spans);
        origins_.reserve(origins);
    }

    origin_id_t createOrigin(
        span_id_t primarySpan, OriginStage stage, OriginKind kind, std::string label = "",
        bool synthetic = false, std::vector<origin_id_t> inputs = {});
    origin_id_t deriveOrigin(
        origin_id_t parent, OriginStage stage, OriginKind kind, std::string label = "",
        span_id_t primarySpan = kInvalidSpanId, bool synthetic = false,
        std::vector<origin_id_t> inputs = {});

    camel::core::error::CharRange resolveSpan(span_id_t spanId) const;
    camel::core::error::CharRange resolveOrigin(origin_id_t originId) const;

    const SourceSpan *span(span_id_t spanId) const { return spans_.span(spanId); }
    const OriginRecord *origin(origin_id_t originId) const { return origins_.origin(originId); }
    const SourceFile *sourceFile(source_file_id_t fileId) const { return manager_.file(fileId); }
    const SourceFile *fileForSpan(span_id_t spanId) const;
    const SourceFile *fileForOrigin(origin_id_t originId) const;
    std::string pathForSpan(span_id_t spanId) const;
    std::string pathForOrigin(origin_id_t originId) const;

    DebugMap &debugMap() { return debugMap_; }
    const DebugMap &debugMap() const { return debugMap_; }

    void registerAstSemantic(origin_id_t origin, SemanticBundle bundle);
    void registerGctSemantic(origin_id_t origin, SemanticBundle bundle);
    void registerGirGraphSemantic(camel::runtime::GraphId graph, SemanticBundle bundle);
    /// The same bundle under the name a compile per unit can use: the unit's index in the program's
    /// unit order and the graph's id in that unit. See `DebugMap::registerUnitGraphOrigin` for why
    /// both names exist until the loader republishes one from the other.
    void registerUnitGirGraphSemantic(
        std::uint32_t unitIndex, std::uint32_t local, SemanticBundle bundle);

    const SemanticBundle *astSemantic(origin_id_t origin) const;
    const SemanticBundle *gctSemantic(origin_id_t origin) const;
    const SemanticBundle *girGraphSemantic(camel::runtime::GraphId graph) const;
    const SemanticBundle *unitGirGraphSemantic(std::uint32_t unitIndex, std::uint32_t local) const;
    /// GIR node semantics: draft-time uses draft-node keys, while sealed entities use the stable
    /// entity ID side (`gnode:...`).
    const SemanticBundle *girNodeSemantic(const std::string &entityId) const;

    void cloneGirGraphDebugInfo(camel::runtime::GraphId from, camel::runtime::GraphId to);

    /// Draft-stage binding: do not write string keys into DebugMap before sealing. The key is the
    /// draft node's own handle, so a number a later draft reuses is a different key.
    void bindGirNodeDraftDebug(
        gir_draft_node_ref_t draftNodeRef, origin_id_t origin, SemanticBundle bundle);
    void unbindGirNodeDraftDebug(gir_draft_node_ref_t draftNodeRef);
    /// Drops every binding whose node belongs to `draft`: what a draft's death leaves behind is
    /// nothing, so the table is emptied as the draft it describes goes away.
    void unbindGirDraftNodeDebug(const camel::runtime::GraphDraft *draft);

    origin_id_t girNodeDraftOrigin(gir_draft_node_ref_t draftNodeRef) const;
    /// How many draft node origins the record holds right now: a reading for the tests that a
    /// draft's death is what empties it, not a value anything compiles from.
    std::size_t girDraftNodeOriginCount() const;
    origin_id_t
    resolveGirNodeOrigin(gir_draft_node_ref_t draftNodeRef, const std::string &entityId = "") const;

    void setCurrentRuntimeOrigin(origin_id_t origin);
    origin_id_t currentRuntimeOrigin() const;

  private:
    SourceManager manager_;         // Owns source files and line/column lookup.
    SpanArena spans_;               // Stores source spans.
    OriginTable origins_;           // Stores derivation relationships across stages.
    DebugMap debugMap_;             // Fast lookup table for runtime/debugger queries.
    OriginSemanticMap astSemantic_; // AST semantic anchor side table.
    OriginSemanticMap gctSemantic_; // GCT lowering semantic source side table.
    std::unordered_map<camel::runtime::GraphId, SemanticBundle>
        girGraphs_; // GIR graph-level semantic source side table.
    std::unordered_map<std::uint64_t, SemanticBundle>
        unitGirGraphs_; // GIR graph-level semantic, keyed (unit index, the unit's own id)
    EntitySemanticMap
        girNodes_; // GIR node-level semantic source side table (stable ID after sealing).
    /// GIR node semantics indexed by origin, matching the draft-node mapping to avoid
    /// depending on constructor-time string IDs.
    OriginSemanticMap girNodeByOrigin_;
    /// A draft node's origin, keyed by the node's handle: the draft it lives in, that draft's epoch
    /// and its number there. Emptied as drafts die (`unbindGirDraftNodeDebug`).
    std::unordered_map<gir_draft_node_ref_t, origin_id_t> girDraftNodeOrigins_;

    mutable std::mutex runtimeOriginMutex_;
    origin_id_t currentRuntimeOrigin_ =
        kInvalidOriginId; // Most recent source origin executed by the current thread.
};

using source_context_ptr_t = std::shared_ptr<SourceContext>;

} // namespace camel::source
