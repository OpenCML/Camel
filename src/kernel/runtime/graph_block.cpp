// Copyright (c) the OpenCML Organization
// SPDX-License-Identifier: MIT

#include "camel/runtime/graph_block.h"
#include "camel/core/context/context.h"

#include "camel/core/mm.h"
#include "camel/core/node_attrs.h"
#include "camel/core/operator_table.h"
#include "camel/core/rtdata/array.h"
#include "camel/core/rtdata/complex.h"
#include "camel/core/rtdata/func.h"
#include "camel/core/rtdata/string.h"
#include "camel/core/rtdata/struct.h"
#include "camel/core/rtdata/tuple.h"
#include "camel/core/rtdata/variant.h"
#include "camel/core/symbol.h"
#include "camel/core/type/base.h"
#include "camel/core/type/composite/array.h"
#include "camel/core/type/composite/func.h"
#include "camel/core/type/composite/struct.h"
#include "camel/core/type/composite/tuple.h"
#include "camel/core/type/enum.h"
#include "camel/core/type/intern.h"
#include "camel/core/type/pure.h"
#include "camel/core/type/stable.h"
#include "camel/graph/graph_view.h"
#include "camel/graph/node_kind.h"
#include "camel/runtime/env_table.h"
#include "camel/runtime/graph_flags.h"
#include "camel/runtime/graph_refs.h"
#include "camel/runtime/program.h"
#include "camel/runtime/static_constant_table.h"
#include "runtime/graph_build.h"

#include <algorithm>
#include <array>
#include <bit>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <format>
#include <limits>
#include <memory>
#include <string>
#include <string_view>
#include <unordered_map>
#include <utility>
#include <vector>

namespace camel::runtime {
namespace {

namespace attr = camel::core::attr;

using camel::core::OperatorTable;
using camel::core::SymbolTable;
using camel::core::SymId;
using camel::core::rtdata::fromSlot;
using camel::core::rtdata::Object;
using camel::core::rtdata::toSlot;
namespace mm = camel::core::mm;
using camel::core::type::ArrayType;
using camel::core::type::FunctionType;
using camel::core::type::StructType;
using camel::core::type::TupleType;
using camel::core::type::Type;
using camel::core::type::TypeCode;
using camel::core::type::TypeId;
using camel::core::type::TypeTable;

constexpr std::size_t kHeaderBytes        = 48;
constexpr std::size_t kSectionTableOffset = 48;
constexpr std::size_t kSectionEntryBytes  = 16;
constexpr std::size_t kSectionTableBytes  = 13 * kSectionEntryBytes;
constexpr std::size_t kFirstSectionOffset = kHeaderBytes + kSectionTableBytes;
constexpr std::size_t kNodeRecordBytes    = 22;
constexpr std::uint32_t kCountCeiling     = 1u << 20;
constexpr std::uint32_t kKnownBlockFlags  = 0x3Fu;
// callee, static, rule. A by-value value reference (a subgraph) carries no role.
constexpr std::uint32_t kKnownRefRoles = 0x0Du;

// The tags a static area's object constants are written with (graph_block.h, "The static area").
enum StaticConstantTag : std::uint8_t {
    kStaticConstantNull         = 0,
    kStaticConstantString       = 1,
    kStaticConstantComplex      = 2,
    kStaticConstantCompactArray = 3,
    kStaticConstantSlotArray    = 4,
    kStaticConstantTuple        = 5,
    kStaticConstantStruct       = 6,
    kStaticConstantFunction     = 7,
    kStaticConstantEnum         = 8,
};

enum BlockFlag : std::uint32_t {
    kBlockHasPermissions = 1u << 0,
    kBlockHasAttrs       = 1u << 1,
    kBlockHasRegions     = 1u << 2,
    kBlockHasFrame       = 1u << 3,
    kBlockHasStaticData  = 1u << 4,
    kBlockHasClosure     = 1u << 5,
};

enum SectionIndex : std::size_t {
    kMetaSection = 0,
    kNodeSection,
    kInputSection,
    kPayloadSection,
    kPortSection,
    kRegionSection,
    kRegionPortSection,
    kRefSection,
    kSlotSection,
    kStaticSection,
    kPermissionSection,
    kAttrSection,
    kNodeRegionSection,
    kSectionCount,
};

constexpr std::array<std::string_view, kSectionCount> kSectionTags = {
    "META",
    "NODE",
    "INPT",
    "PAYL",
    "PORT",
    "REGX",
    "RGPT",
    "REFS",
    "SLOT",
    "STAT",
    "PERM",
    "ATTR",
    "RGNX",
};

struct BlockError {
    std::string detail;
};

[[noreturn]] void fail(std::string detail) { throw BlockError{std::move(detail)}; }

void appendU8(std::string &out, std::uint8_t value) { out.push_back(static_cast<char>(value)); }

void appendU16(std::string &out, std::uint16_t value) {
    appendU8(out, static_cast<std::uint8_t>(value & 0xFFu));
    appendU8(out, static_cast<std::uint8_t>((value >> 8) & 0xFFu));
}

void appendU32(std::string &out, std::uint32_t value) {
    for (int shift = 0; shift < 32; shift += 8) {
        appendU8(out, static_cast<std::uint8_t>((value >> shift) & 0xFFu));
    }
}

void appendU64(std::string &out, std::uint64_t value) {
    for (int shift = 0; shift < 64; shift += 8) {
        appendU8(out, static_cast<std::uint8_t>((value >> shift) & 0xFFu));
    }
}

void appendText(std::string &out, std::string_view text) {
    if (text.size() > std::numeric_limits<std::uint32_t>::max()) {
        fail("a text field is larger than this block format counts");
    }
    appendU32(out, static_cast<std::uint32_t>(text.size()));
    out.append(text.data(), text.size());
}

void writeU32At(std::string &out, std::size_t at, std::uint32_t value) {
    for (int shift = 0; shift < 32; shift += 8) {
        out[at + static_cast<std::size_t>(shift / 8)] = static_cast<char>((value >> shift) & 0xFFu);
    }
}

void writeU16At(std::string &out, std::size_t at, std::uint16_t value) {
    out[at]     = static_cast<char>(value & 0xFFu);
    out[at + 1] = static_cast<char>((value >> 8) & 0xFFu);
}

void writeU64At(std::string &out, std::size_t at, std::uint64_t value) {
    for (int shift = 0; shift < 64; shift += 8) {
        out[at + static_cast<std::size_t>(shift / 8)] = static_cast<char>((value >> shift) & 0xFFu);
    }
}

class Reader {
  public:
    explicit Reader(std::string_view bytes, std::string_view context = {})
        : bytes_(bytes), context_(context) {}

    std::string_view fixed(std::size_t count, std::string_view what) {
        if (bytes_.size() - at_ < count) {
            fail(std::format("{} ends before {}", context_, what));
        }
        const std::string_view out = bytes_.substr(at_, count);
        at_ += count;
        return out;
    }

    std::uint8_t u8(std::string_view what) { return static_cast<std::uint8_t>(fixed(1, what)[0]); }

    std::uint16_t u16(std::string_view what) {
        const std::string_view bytes = fixed(2, what);
        return static_cast<std::uint16_t>(
            static_cast<std::uint8_t>(bytes[0]) |
            (static_cast<std::uint16_t>(static_cast<std::uint8_t>(bytes[1])) << 8));
    }

    std::uint32_t u32(std::string_view what) {
        const std::string_view bytes = fixed(4, what);
        return static_cast<std::uint32_t>(static_cast<std::uint8_t>(bytes[0])) |
               (static_cast<std::uint32_t>(static_cast<std::uint8_t>(bytes[1])) << 8) |
               (static_cast<std::uint32_t>(static_cast<std::uint8_t>(bytes[2])) << 16) |
               (static_cast<std::uint32_t>(static_cast<std::uint8_t>(bytes[3])) << 24);
    }

    std::uint64_t u64(std::string_view what) {
        const std::string_view bytes = fixed(8, what);
        std::uint64_t value          = 0;
        for (int shift = 0; shift < 64; shift += 8) {
            value |= static_cast<std::uint64_t>(static_cast<std::uint8_t>(bytes[shift / 8]))
                     << shift;
        }
        return value;
    }

    std::string text(std::string_view what) {
        const std::uint32_t length   = u32(what);
        const std::string_view bytes = fixed(length, what);
        return std::string(bytes);
    }

    void expectEnd(const char *what) const {
        if (at_ != bytes_.size()) {
            fail(std::format("{} has {} bytes beyond {}", context_, bytes_.size() - at_, what));
        }
    }

    std::size_t remaining() const { return bytes_.size() - at_; }

  private:
    std::string_view bytes_;
    std::string_view context_;
    std::size_t at_ = 0;
};

struct WireNode {
    GCNodeKind kind           = GCNodeKind::Data;
    std::uint8_t flags        = 0;
    std::int32_t dataIndex    = 0;
    std::uint32_t typeId      = 0;
    std::uint16_t normCount   = 0;
    std::uint16_t withCount   = 0;
    std::uint16_t syncCount   = 0;
    std::uint16_t orderCount  = 0;
    std::uint32_t chainPrev   = kInvalidNodeRef;
};

struct WireRegion {
    GCRegionKind kind          = GCRegionKind::Root;
    GCRegionExit exit          = GCRegionExit::Value;
    std::uint32_t parent       = 0;
    std::uint32_t owner        = kInvalidNodeRef;
    std::uint32_t index        = 0;
    std::uint32_t result       = kInvalidNodeRef;
    std::uint32_t portBegin    = 0;
    std::uint32_t portCount    = 0;
    std::uint32_t origin       = 0;
    std::uint32_t attrs        = 0;
    std::uint32_t inlineOf     = kGraphBlockRefNone;
    std::uint32_t callSite     = kInvalidNodeRef;
    std::uint32_t inlineName   = 0;
    std::uint32_t paramsTypeId = 0;
};

bool knownKind(GCNodeKind kind) {
    for (GCNodeKind known : kAllKinds) {
        if (known == kind) {
            return true;
        }
    }
    return false;
}

std::size_t roundPayloadBytes(std::size_t bytes) {
    return (bytes + sizeof(gc_payload_word_t) - 1) / sizeof(gc_payload_word_t) *
           sizeof(gc_payload_word_t);
}

const char *kindName(GCNodeKind kind) {
    for (GCNodeKind known : kAllKinds) {
        if (known == kind) {
            return kindFactsOf(known).displayName;
        }
    }
    return "<unknown>";
}

void validateNodeKindForEncode(const GCNode &node) {
    if (!knownKind(node.kind)) {
        fail("a node record names a kind this build does not know");
    }
}

void validateTypeIdForEncode(const TypeTable &types, TypeId id, const char *what) {
    if (!types.holds(id)) {
        fail(std::format("{} names a type id that is not in the type table", what));
    }
}

void validateNodeTypeForEncode(const TypeTable &types, const GCNode &node) {
    if (node.typeId != 0 && !types.holds(node.typeId)) {
        fail("a node names a type id that is not in the type table");
    }
}

std::uint32_t
localTypeForEncode(const GraphBlockEncodeContext &context, TypeId id, const char *what) {
    if (id == 0) {
        return 0;
    }
    if (context.typeTable == nullptr) {
        fail(std::format("{} names a type and the encoding has no unit type table", what));
    }
    std::uint32_t local = 0;
    std::string detail;
    if (!context.typeTable->indexOf(id, local, detail)) {
        fail(std::format("{} cannot be described: {}", what, detail));
    }
    return local;
}

TypeId typeIdForDecode(
    const GraphBlockLoadContext &context, std::uint32_t local, const TypeTable &types,
    const char *what) {
    if (local == 0) {
        return 0;
    }
    if (local >= context.typeTable.size()) {
        fail(
            std::format(
                "{} names local type {} and the unit body's type table holds {} entries",
                what,
                local,
                context.typeTable.size() - (context.typeTable.empty() ? 0 : 1)));
    }
    const TypeId id = context.typeTable[local];
    if (!types.holds(id)) {
        fail(std::format("{} names a type the unit body's type table does not hold", what));
    }
    return id;
}

std::uint32_t
refTokenForEncode(GraphId id, std::string_view what, const GraphBlockEncodeContext &context) {
    if (!isValid(id)) {
        return kGraphBlockRefNone;
    }
    if (context.unitRoot != nullptr && id == context.unitRoot->id()) {
        return kGraphBlockRefUnitRoot;
    }
    for (std::size_t i = 0; i < context.unitGraphs.size(); ++i) {
        if (context.unitGraphs[i] != nullptr && context.unitGraphs[i]->id() == id) {
            return static_cast<std::uint32_t>(i);
        }
    }
    fail(
        std::format(
            "{} names graph {}, which is neither a graph of the unit nor its root",
            what,
            toText(id)));
}

// A declaration fact or a node or region attribute is written by its key's identity and shown name
// and its value's kind and content; a graph value names a graph of the unit by its unit-local
// reference token, or a graph the target program's environment tables name by that entry's key.
// The writer's graph number and the interned set number are process-local and are never written
// (graph_block.h).
constexpr std::uint8_t kFactValueUnit   = 0;
constexpr std::uint8_t kFactValueFlags  = 1;
constexpr std::uint8_t kFactValueInt    = 2;
constexpr std::uint8_t kFactValueFloat  = 3;
constexpr std::uint8_t kFactValueSymbol = 4;
constexpr std::uint8_t kFactValueGraph  = 5;
constexpr std::uint8_t kFactValueTuple  = 6;

constexpr std::uint8_t kFactGraphNone  = 0;
constexpr std::uint8_t kFactGraphLocal = 1;
constexpr std::uint8_t kFactGraphKey   = 2;

/// A graph of the unit or its root: the reference token the block writes for it. Nullopt for a
/// graph outside the unit.
std::optional<std::uint32_t> localFactRefToken(GraphId id, const GraphBlockEncodeContext &context) {
    if (!isValid(id)) {
        return std::nullopt;
    }
    if (context.unitRoot != nullptr && id == context.unitRoot->id()) {
        return kGraphBlockRefUnitRoot;
    }
    for (std::size_t i = 0; i < context.unitGraphs.size(); ++i) {
        if (context.unitGraphs[i] != nullptr && context.unitGraphs[i]->id() == id) {
            return static_cast<std::uint32_t>(i);
        }
    }
    return std::nullopt;
}

/// One attribute value as the block states it: the declaration facts and the node and region
/// attribute sets share the encoding. The value's kind and content are written, never an interned
/// id; `what` names the kind of entry the reader is looking at in a refusal.
void encodeAttrValue(
    std::string &out, attr::AttrValueId id, const GraphBlockEncodeContext &context,
    std::string_view what) {
    const attr::Value value = attr::value(id);
    switch (value.kind) {
    case attr::ValueKind::Unit:
        appendU8(out, kFactValueUnit);
        return;
    case attr::ValueKind::Flags:
        if (value.words.size() > kCountCeiling) {
            fail(std::format("{}'s flags have more words than this block format counts", what));
        }
        appendU8(out, kFactValueFlags);
        appendU32(out, static_cast<std::uint32_t>(value.words.size()));
        for (const std::uint64_t word : value.words) {
            appendU64(out, word);
        }
        return;
    case attr::ValueKind::Int:
        appendU8(out, kFactValueInt);
        appendU64(out, static_cast<std::uint64_t>(value.integer));
        return;
    case attr::ValueKind::Float:
        appendU8(out, kFactValueFloat);
        appendU64(out, std::bit_cast<std::uint64_t>(value.real));
        return;
    case attr::ValueKind::Symbol:
        appendU8(out, kFactValueSymbol);
        appendText(out, value.text);
        return;
    case attr::ValueKind::Graph: {
        GraphId graph = kInvalidGraphId;
        try {
            graph = static_cast<GraphId>(std::stoul(value.text));
        } catch (const std::exception &) {
            graph = kInvalidGraphId;
        }
        appendU8(out, kFactValueGraph);
        if (!isValid(graph)) {
            appendU8(out, kFactGraphNone);
            return;
        }
        if (const std::optional<std::uint32_t> local = localFactRefToken(graph, context);
            local.has_value()) {
            appendU8(out, kFactGraphLocal);
            appendU32(out, *local);
            return;
        }
        const std::string key = context.factGraphKey ? context.factGraphKey(graph) : std::string();
        if (key.empty()) {
            fail(
                std::format(
                    "{} names graph {}, which is neither a graph of the unit nor named by the "
                    "environment tables",
                    what,
                    toText(graph)));
        }
        appendU8(out, kFactGraphKey);
        appendText(out, key);
        return;
    }
    case attr::ValueKind::Tuple:
        if (value.items.size() > kCountCeiling) {
            fail(std::format("{}'s tuple has more items than this block format counts", what));
        }
        appendU8(out, kFactValueTuple);
        appendU32(out, static_cast<std::uint32_t>(value.items.size()));
        for (const attr::AttrValueId item : value.items) {
            encodeAttrValue(out, item, context, what);
        }
        return;
    }
    fail(std::format("{} has value kind {}", what, static_cast<std::uint32_t>(value.kind)));
}

void encodeDeclarationFacts(
    std::string &out, const GCGraph &graph, const GraphBlockEncodeContext &context) {
    const attr::AttrSetId set = graph.declarationFacts();
    if (set == attr::kNoAttrs) {
        appendU32(out, 0);
        return;
    }
    const std::vector<attr::Attr> facts = attr::entries(set);
    if (facts.size() > kCountCeiling) {
        fail("a graph declares more facts than this block format counts");
    }
    appendU32(out, static_cast<std::uint32_t>(facts.size()));
    for (const attr::Attr &fact : facts) {
        appendText(out, attr::keyIdentity(fact.key));
        appendText(out, attr::keyName(fact.key));
        encodeAttrValue(out, fact.value, context, "a declaration fact");
    }
}

/// One attribute set as its entries: the key's identity and the name a reader shows, and the
/// value. A node or a region writes its set's index in the block's set table, never the set's
/// interned number, which names no set in the process that reads the block.
void encodeAttrSet(std::string &out, attr::AttrSetId id, const GraphBlockEncodeContext &context) {
    if (id == attr::kNoAttrs) {
        appendU32(out, 0);
        return;
    }
    const std::vector<attr::Attr> entries = attr::entries(id);
    if (entries.size() > kCountCeiling) {
        fail("an attribute set has more entries than this block format counts");
    }
    appendU32(out, static_cast<std::uint32_t>(entries.size()));
    for (const attr::Attr &entry : entries) {
        appendText(out, attr::keyIdentity(entry.key));
        appendText(out, attr::keyName(entry.key));
        encodeAttrValue(out, entry.value, context, "an attribute");
    }
}

void appendWireNode(std::string &out, const WireNode &node) {
    appendU8(out, static_cast<std::uint8_t>(node.kind));
    appendU8(out, node.flags);
    appendU32(out, static_cast<std::uint32_t>(node.dataIndex));
    appendU32(out, node.typeId);
    appendU16(out, node.normCount);
    appendU16(out, node.withCount);
    appendU16(out, node.syncCount);
    appendU16(out, node.orderCount);
    appendU32(out, node.chainPrev);
}

void appendWireRegion(std::string &out, const WireRegion &region) {
    appendU8(out, static_cast<std::uint8_t>(region.kind));
    appendU8(out, static_cast<std::uint8_t>(region.exit));
    appendU16(out, 0);
    appendU32(out, region.parent);
    appendU32(out, region.owner);
    appendU32(out, region.index);
    appendU32(out, region.result);
    appendU32(out, region.portBegin);
    appendU32(out, region.portCount);
    appendU32(out, region.origin);
    appendU32(out, region.attrs);
    appendU32(out, region.inlineOf);
    appendU32(out, region.callSite);
    appendU32(out, region.inlineName);
    appendU32(out, region.paramsTypeId);
    appendU32(out, 0);
}

// ---------------------------------------------------------------------------------------------
// Encoding
// ---------------------------------------------------------------------------------------------

std::string
encodeMeta(const GCGraph &graph, const GraphBlockEncodeContext &context, TypeTable &types) {
    const FunctionType *funcType = graph.funcType();
    if (funcType == nullptr) {
        fail("the graph has no function type");
    }
    // A function graph's signature is often an open signature while the compiler builds it. What
    // the graph records for that signature is its closed, interned form (FunctionType::closed):
    // the same parameters, names, marks, resources and result, held by the type table like every
    // other type this block names.
    Type *const closedFuncType = funcType->closed();
    const TypeId funcTypeId =
        closedFuncType != nullptr ? closedFuncType->typeId() : camel::core::type::kNoTypeId;
    if (!types.holds(funcTypeId) || types.get(funcTypeId)->code() != TypeCode::Function) {
        fail("the graph's function type could not be interned as a function type");
    }

    TypeId closureTypeId = 0;
    if (const TupleType *closure = graph.closureType(); closure != nullptr) {
        closureTypeId = closure->typeId();
        if (!types.holds(closureTypeId) || types.get(closureTypeId)->code() != TypeCode::Tuple) {
            fail("the graph's closure type is not an interned tuple type");
        }
    }

    TypeId staticDataTypeId = 0;
    if (const TupleType *staticType = graph.staticDataType(); staticType != nullptr) {
        staticDataTypeId = staticType->typeId();
        if (!types.holds(staticDataTypeId) ||
            types.get(staticDataTypeId)->code() != TypeCode::Tuple) {
            fail("the graph's static data type is not an interned tuple type");
        }
    }

    if (graph.isRoot()) {
        fail("the unit root graph is not a unit function graph and is not encoded by this format");
    }
    if (!graph.executable() || !graph.writings().empty()) {
        fail("the graph is not in the executable state");
    }

    std::string meta;
    appendU32(meta, graph.flags());
    appendU32(
        meta,
        refTokenForEncode(graph.typeSpecializationRoot(), "type-specialization root", context));
    appendU32(meta, refTokenForEncode(graph.outerGraphId(), "owner", context));
    appendU32(meta, localTypeForEncode(context, funcTypeId, "the graph's function type"));
    appendU32(meta, localTypeForEncode(context, closureTypeId, "the graph's closure type"));
    appendU32(meta, graph.entryNodeRef());
    appendU32(meta, graph.exitNodeRef());
    appendU32(meta, graph.outputNodeRef());
    appendU32(meta, graph.returnNodeRef());
    appendU32(meta, static_cast<std::uint32_t>(graph.returnKind()));
    // The facts are rebuilt by the reader in its own process: the set's number is a number of the
    // writing process (graph_block.h, "The declaration facts"). A graph without facts writes the
    // count alone, which is the word the format wrote before the facts were written by content.
    encodeDeclarationFacts(meta, graph, context);
    const auto captures = graph.captureNames();
    if (captures.size() > kCountCeiling) {
        fail("the graph captures more names than this block format counts");
    }
    appendU32(meta, static_cast<std::uint32_t>(captures.size()));
    appendU32(meta, graph.nameComesFromSource() ? 1u : 0u);
    for (std::size_t index = 0; index < captures.size(); ++index) {
        const SymId capture = captures[index];
        if (capture >= SymbolTable::instance().size()) {
            fail("a captured name is not in the symbol table");
        }
        // The name itself, not its id: a symbol id means a symbol of this process only. What the
        // text means is the caller's; the context may answer another spelling of the name.
        const std::string_view written = camel::core::symbolText(capture);
        const std::string named =
            context.captureText ? context.captureText(graph, index, written) : std::string();
        appendText(meta, named.empty() ? written : std::string_view(named));
    }
    appendText(meta, graph.mangledName());
    appendText(meta, graph.name());
    appendText(meta, graph.implKernelUri());
    return meta;
}

std::string encodeNodes(
    const GCGraph &graph, const GraphBlockEncodeContext &context, TypeTable &types,
    std::vector<std::uint32_t> &inputs, std::vector<gc_payload_word_t> &payloadWords,
    std::vector<std::uint32_t> &permissions, std::vector<std::uint32_t> &attrs,
    std::vector<std::uint32_t> &nodeRegions) {
    const std::uint32_t nodeCount = graph.nodeCount();
    if (nodeCount > kCountCeiling) {
        fail("the graph has more node places than this block format counts");
    }

    std::string nodeSection;
    appendU32(nodeSection, nodeCount);
    inputs.clear();
    payloadWords.clear();
    permissions.clear();
    attrs.clear();
    nodeRegions.clear();

    for (std::uint32_t ref = 0; ref < nodeCount; ++ref) {
        const GCNode *node = graph.node(ref);
        if (node == nullptr) {
            fail(std::format("node place {} has no record", ref));
        }
        validateNodeKindForEncode(*node);
        const KindFacts facts = kindFactsOf(node->kind);
        validateNodeTypeForEncode(types, *node);

        const camel::graph::GraphView &view = graph.view();
        const auto norm                     = view.inputs(ref, camel::graph::PortGroup::Normal);
        const auto with                     = view.inputs(ref, camel::graph::PortGroup::Context);
        const std::vector<camel::graph::NodeRef> sync =
            view.predecessors(ref, camel::graph::EdgeKind::Sync);
        const std::vector<camel::graph::NodeRef> order =
            view.predecessors(ref, camel::graph::EdgeKind::Order);
        const std::size_t totalInputs = norm.size() + with.size() + sync.size() + order.size();
        if (norm.size() > 0xFFFFu || with.size() > 0xFFFFu || sync.size() > 0xFFFFu ||
            order.size() > 0xFFFFu || totalInputs > 0xFFFFu) {
            fail(std::format("node {} has more inputs than a node can name", ref));
        }
        const auto appendRun = [&](const auto &run) {
            for (const gc_node_ref_t input : run) {
                if (input != kInvalidNodeRef && input >= nodeCount) {
                    fail(std::format("node {} names input {} outside the graph", ref, input));
                }
                inputs.push_back(input);
            }
        };
        appendRun(norm);
        appendRun(with);
        appendRun(sync);
        appendRun(order);

        const std::uint32_t normCount  = static_cast<std::uint32_t>(norm.size());
        const std::uint32_t withCount  = static_cast<std::uint32_t>(with.size());
        const std::uint32_t syncCount  = static_cast<std::uint32_t>(sync.size());
        const std::uint32_t orderCount = static_cast<std::uint32_t>(order.size());

        if (facts.body == NodeBody::None) {
            if (node->hasPayload()) {
                fail(
                    std::format(
                        "node {} of kind {} carries a payload its kind has no body for",
                        ref,
                        kindName(node->kind)));
            }
        } else {
            if (!node->hasPayload()) {
                fail(std::format("node {} of kind {} has no payload", ref, kindName(node->kind)));
            }
            const auto bytes           = graph.nodePayloadBytes(ref);
            const std::size_t expected = roundPayloadBytes(facts.bodyBytes);
            if (bytes.size() != expected) {
                fail(
                    std::format(
                        "node {} has {} payload bytes and its kind wants {}",
                        ref,
                        bytes.size(),
                        expected));
            }
            std::vector<gc_payload_word_t> words(expected / sizeof(gc_payload_word_t), 0);
            std::memcpy(words.data(), bytes.data(), expected);

            switch (facts.body) {
            case NodeBody::OperBody: {
                if (words.size() != sizeof(GCOperBody) / sizeof(gc_payload_word_t)) {
                    fail("an operator payload has the wrong size");
                }
                const auto *body = reinterpret_cast<const GCOperBody *>(words.data());
                if (body->oper >= OperatorTable::instance().size()) {
                    fail("an operator node names an operator id outside the operator table");
                }
                if (context.operatorIndex) {
                    const std::optional<std::uint32_t> local = context.operatorIndex(body->oper);
                    if (!local.has_value()) {
                        fail("an operator node names an operator the body's table cannot hold");
                    }
                    std::memcpy(
                        reinterpret_cast<std::byte *>(words.data()) + offsetof(GCOperBody, oper),
                        &*local,
                        sizeof(*local));
                }
                if (body->signature != 0 && !types.holds(body->signature)) {
                    fail("an operator node names a signature type outside the type table");
                }
                const TypeId signature = body->signature;
                // The implementation pointer is a scheduler cache. The operator id and signature
                // are the node's content; the block writes no process address and names the
                // signature by its index in the unit body's type table.
                words[0] = 0;
                if (signature != 0) {
                    const std::uint32_t local =
                        localTypeForEncode(context, signature, "an operator's chosen signature");
                    std::memcpy(
                        reinterpret_cast<std::byte *>(words.data()) +
                            offsetof(GCOperBody, signature),
                        &local,
                        sizeof(local));
                }
            } break;
            case NodeBody::FuncRef: {
                if (words.size() != 1) {
                    fail("a function-reference payload has the wrong size");
                }
                std::memset(
                    reinterpret_cast<std::byte *>(&words[0]) + sizeof(GCFuncRef),
                    0,
                    sizeof(gc_payload_word_t) - sizeof(GCFuncRef));
            } break;
            case NodeBody::None:
                fail("internal error: a payload body was handled as none");
            default:
                break;
            }
            payloadWords.insert(payloadWords.end(), words.begin(), words.end());
        }

        const gc_node_ref_t chainPrev = node->chainPrev();
        if (chainPrev != kInvalidNodeRef) {
            if (node->kind == GCNodeKind::Gate) {
                fail(std::format("GATE node {} records a chain predecessor", ref));
            }
            if (chainPrev >= nodeCount ||
                std::find(sync.begin(), sync.end(), chainPrev) == sync.end()) {
                fail(
                    std::format(
                        "node {} records chain predecessor {} that is no sync predecessor",
                        ref,
                        chainPrev));
            }
        }
        WireNode wire;
        wire.kind        = node->kind;
        wire.flags       = node->flags;
        wire.dataIndex   = node->dataIndex;
        wire.typeId      = localTypeForEncode(context, node->typeId, "a node");
        wire.normCount   = static_cast<std::uint16_t>(normCount);
        wire.withCount   = static_cast<std::uint16_t>(withCount);
        wire.syncCount   = static_cast<std::uint16_t>(syncCount);
        wire.orderCount  = static_cast<std::uint16_t>(orderCount);
        wire.chainPrev   = chainPrev;
        appendWireNode(nodeSection, wire);
    }

    if (inputs.size() != graph.edgeCount()) {
        fail(
            std::format(
                "the graph's input table holds {} entries and its nodes hold {}",
                graph.edgeCount(),
                inputs.size()));
    }
    if (payloadWords.size() != graph.nodePayload()->payloadWordCount) {
        fail("the graph's payload area does not match its node payloads");
    }

    if (graph.nodePayload()->hasPermissions) {
        for (std::uint32_t ref = 0; ref < nodeCount; ++ref) {
            permissions.push_back(static_cast<std::uint32_t>(graph.nodePermissions(ref)));
        }
    }
    if (graph.nodePayload()->hasAttrs) {
        for (std::uint32_t ref = 0; ref < nodeCount; ++ref) {
            attrs.push_back(graph.nodeAttrs(ref));
        }
    }
    if (graph.nodePayload()->hasRegions) {
        for (std::uint32_t ref = 0; ref < nodeCount; ++ref) {
            nodeRegions.push_back(graph.nodeRegion(ref));
        }
    }
    return nodeSection;
}

std::string encodeRegions(
    const GCGraph &graph, const GraphBlockEncodeContext &context, TypeTable &types,
    std::vector<std::uint32_t> &regionPorts,
    const std::function<std::uint32_t(attr::AttrSetId)> &attrIndex) {
    const std::uint32_t regionCount = graph.regionCount();
    if (regionCount > kCountCeiling) {
        fail("the graph has more regions than this block format counts");
    }
    std::string regionSection;
    appendU32(regionSection, regionCount);
    regionPorts.clear();

    for (std::uint32_t regionId = 0; regionId < regionCount; ++regionId) {
        const GCRegion *region = graph.region(regionId);
        if (region == nullptr) {
            fail(std::format("region {} has no record", regionId));
        }
        WireRegion wire;
        wire.kind         = region->kind;
        wire.exit         = region->exit;
        wire.parent       = region->parent;
        wire.owner        = region->owner;
        wire.index        = region->index;
        wire.result       = region->result;
        wire.portBegin    = region->portBegin;
        wire.portCount    = region->portCount;
        // A region's origin names a source record of the writing process. The unit body carries
        // its region origins and a load with body origins takes them from there, so the block
        // writes no process-local id in this column (the format has no origin of its own).
        wire.origin       = 0;
        wire.attrs        = attrIndex(region->attrs);
        wire.inlineOf     = refTokenForEncode(region->inlineOf, "inline region source", context);
        wire.callSite     = region->callSite;
        wire.inlineName   = region->inlineName;
        wire.paramsTypeId = 0;
        if (region->params != nullptr) {
            const TypeId paramsTypeId = region->params->typeId();
            if (!types.holds(paramsTypeId) ||
                types.get(paramsTypeId)->code() != TypeCode::Function) {
                fail("a region's form parameters are not an interned function type");
            }
            wire.paramsTypeId =
                localTypeForEncode(context, paramsTypeId, "a region's form parameter type");
        }
        if (wire.inlineName >= SymbolTable::instance().size()) {
            fail("a region's inline name is not in the symbol table");
        }
        const auto ports = graph.regionPorts(regionId);
        if (ports.size() != region->portCount) {
            fail("a region's form-port list does not match its port count");
        }
        if (region->portBegin > kCountCeiling || region->portCount > kCountCeiling ||
            region->portBegin + region->portCount > kCountCeiling) {
            fail("a region's form-port range is larger than this block format counts");
        }
        if (regionPorts.size() < region->portBegin + region->portCount) {
            regionPorts.resize(region->portBegin + region->portCount, 0);
        }
        for (std::size_t i = 0; i < ports.size(); ++i) {
            const gc_node_ref_t port = ports[i];
            if (port == kInvalidNodeRef || port >= graph.nodeCount()) {
                fail("a region's form port is not a node of the graph");
            }
            regionPorts[region->portBegin + i] = port;
        }
        appendWireRegion(regionSection, wire);
    }
    if (regionPorts.size() > kCountCeiling) {
        fail("the graph has more region ports than this block format counts");
    }
    return regionSection;
}

std::string encodePorts(const GCGraph &graph) {
    std::string ports;
    const auto norm    = graph.normPorts();
    const auto with    = graph.withPorts();
    const auto closure = graph.closureNodes();
    appendU32(ports, static_cast<std::uint32_t>(norm.size()));
    for (const auto ref : norm) {
        if (ref == kInvalidNodeRef || ref >= graph.nodeCount()) {
            fail("a normal form port is not a node of the graph");
        }
        appendU32(ports, ref);
    }
    appendU32(ports, static_cast<std::uint32_t>(with.size()));
    for (const auto ref : with) {
        if (ref == kInvalidNodeRef || ref >= graph.nodeCount()) {
            fail("a with form port is not a node of the graph");
        }
        appendU32(ports, ref);
    }
    appendU32(ports, static_cast<std::uint32_t>(closure.size()));
    for (const auto ref : closure) {
        if (ref == kInvalidNodeRef || ref >= graph.nodeCount()) {
            fail("a closure node is not a node of the graph");
        }
        appendU32(ports, ref);
    }
    return ports;
}

// One value of the static area, by its slot's type. A scalar is its word; an empty slot is tag 0
// before the type is read; an object constant is a tag and a payload that the type says how to
// read. The constants written here are the ones the reader rebuilds, the kinds the table of
// `staticConstantTypeInTable` names: a string, a complex number, an array, a tuple, a struct, a
// function value and an enum value. Anything else refuses the whole encoding, so the unit is
// compiled from source on every run instead of being written unreadable.
void appendStaticConstant(
    const GCGraph &graph, const GraphBlockEncodeContext &context, slot_t slot, const Type *type,
    std::string &out) {
    if (type == nullptr) {
        fail("a static slot has no type");
    }
    if (type->isPrimitive() && !type->isGCTraced()) {
        appendU64(out, static_cast<std::uint64_t>(slot));
        return;
    }
    // An empty slot is written before its type is asked about: the table says what a value of a
    // type is, and an empty slot is no value of any type (units.cn.md section 3.1). A type the
    // table does not name therefore still enters as an empty slot, which is how a constant of an
    // out-of-table type that was made as a graph's empty placeholder is carried at all.
    if (slot == NullSlot) {
        appendU8(out, kStaticConstantNull);
        return;
    }
    // The one table of the kinds a constant area carries: the writer, the reader and the check a
    // unit's output gets all ask it, so the three cannot drift apart.
    if (!camel::runtime::staticConstantTypeInTable(type)) {
        fail(
            std::format(
                "a constant of type '{}' in the static area is not part of this block format",
                type->toString()));
    }
    if (const auto *enumType = camel::core::type::asEnumType(type); enumType != nullptr) {
        const auto *value = fromSlot<camel::core::rtdata::Variant *>(slot);
        if (value == nullptr) {
            fail("an enum constant in the static area is null");
        }
        if (!enumType->complete() || enumType->pending()) {
            fail(
                std::format(
                    "an enum constant of type '{}' in the static area has variants this block "
                    "format does not know",
                    type->toString()));
        }
        const std::uint32_t variantTag = value->tag();
        if (variantTag >= enumType->variantCount()) {
            fail(
                std::format(
                    "an enum constant of type '{}' names variant {}, and the type declares {} "
                    "variant(s)",
                    type->toString(),
                    variantTag,
                    enumType->variantCount()));
        }
        const camel::core::type::EnumVariant &variant = enumType->variant(variantTag);
        if (value->fieldCount() != variant.fieldTypes.size()) {
            fail(
                std::format(
                    "an enum constant of type '{}' holds {} field(s) and the variant '{}' "
                    "declares {}",
                    type->toString(),
                    value->fieldCount(),
                    variant.name,
                    variant.fieldTypes.size()));
        }
        appendU8(out, kStaticConstantEnum);
        appendU32(out, variantTag);
        for (std::size_t i = 0; i < variant.fieldTypes.size(); ++i) {
            appendStaticConstant(graph, context, value->get(i), variant.fieldTypes[i], out);
        }
        return;
    }
    switch (type->code()) {
    case TypeCode::String: {
        const auto *text = fromSlot<::String *>(slot);
        if (text == nullptr) {
            fail("a string constant in the static area is null");
        }
        appendU8(out, kStaticConstantString);
        appendText(out, std::string_view(text->data(), text->size()));
        return;
    }
    case TypeCode::Complex64:
    case TypeCode::Complex128: {
        const auto *value = fromSlot<camel::core::rtdata::Complex *>(slot);
        if (value == nullptr) {
            fail("a complex constant in the static area is null");
        }
        appendU8(out, kStaticConstantComplex);
        appendU64(out, std::bit_cast<std::uint64_t>(value->real()));
        appendU64(out, std::bit_cast<std::uint64_t>(value->imaginary()));
        return;
    }
    case TypeCode::Array: {
        const auto *array     = fromSlot<::Array *>(slot);
        const auto *arrayType = static_cast<const ArrayType *>(type);
        if (array == nullptr) {
            fail("an array constant in the static area is null");
        }
        const bool compact = camel::core::type::arrayStorageFor(arrayType->elemType()) ==
                             camel::core::type::ArrayStorage::Compact;
        if (compact != array->isCompact()) {
            fail(
                std::format(
                    "an array constant of type '{}' in the static area is not stored as its "
                    "element type says",
                    type->toString()));
        }
        appendU8(out, compact ? kStaticConstantCompactArray : kStaticConstantSlotArray);
        if (array->rank() > kCountCeiling) {
            fail("an array constant has more dimensions than this block format counts");
        }
        appendU32(out, static_cast<std::uint32_t>(array->rank()));
        for (const std::int64_t extent : array->shapeSpan()) {
            if (extent < 0) {
                fail("an array constant has a negative extent");
            }
            appendU64(out, static_cast<std::uint64_t>(extent));
        }
        if (compact) {
            appendU64(out, static_cast<std::uint64_t>(array->byteSize()));
            out.append(
                reinterpret_cast<const char *>(array->rawData()),
                static_cast<std::size_t>(array->byteSize()));
            return;
        }
        for (std::uint64_t i = 0; i < array->numel(); ++i) {
            appendStaticConstant(graph, context, array->get<slot_t>(i), arrayType->elemType(), out);
        }
        return;
    }
    case TypeCode::Tuple: {
        const auto *tuple     = fromSlot<::Tuple *>(slot);
        const auto *tupleType = static_cast<const TupleType *>(type);
        if (tuple == nullptr) {
            fail("a tuple constant in the static area is null");
        }
        appendU8(out, kStaticConstantTuple);
        for (std::size_t i = 0; i < tupleType->size(); ++i) {
            appendStaticConstant(graph, context, tuple->get<slot_t>(i), tupleType->typeAt(i), out);
        }
        return;
    }
    case TypeCode::Struct: {
        const auto *value      = fromSlot<::Struct *>(slot);
        const auto *structType = static_cast<const StructType *>(type);
        if (value == nullptr) {
            fail("a struct constant in the static area is null");
        }
        appendU8(out, kStaticConstantStruct);
        for (std::size_t i = 0; i < structType->size(); ++i) {
            appendStaticConstant(graph, context, value->get<slot_t>(i), structType->typeAt(i), out);
        }
        return;
    }
    case TypeCode::Function: {
        auto *value = fromSlot<camel::core::rtdata::Object *>(slot);
        if (value == nullptr) {
            fail("a function constant in the static area is null");
        }
        if (!context.functionConstant) {
            fail(
                "a function constant in the static area is not part of this block encoding: the "
                "encoder does not say what function values are");
        }
        const GCGraph *target                       = nullptr;
        const camel::core::type::TupleType *closure = nullptr;
        camel::core::SymId name                     = camel::core::kEmptySym;
        std::string detail;
        if (!context.functionConstant(value, type, target, closure, name, detail)) {
            fail(
                detail.empty()
                    ? std::string("a function constant in the static area cannot be written")
                    : detail);
        }
        if (target == nullptr) {
            fail("a function constant in the static area names no graph");
        }
        if (closure != nullptr && closure->size() != 0) {
            fail(
                std::format(
                    "a function constant of type '{}' captures {} value(s), and this block format "
                    "does not carry captured values",
                    type->toString(),
                    closure->size()));
        }
        std::uint32_t refIndex = 0;
        bool found             = false;
        const auto refs        = graph.refs();
        if (name != camel::core::kEmptySym) {
            // A function constant by name: its entry is the graph's by-name static reference with
            // that environment-table key. The target graph may be another unit's, so the entry is
            // all the block carries; the load resolves the key through the target program.
            for (std::size_t i = 0; i < refs.size(); ++i) {
                if (graph.isNamedRef(i) && graph.refName(i) == name &&
                    (graph.refRoles(i) & kGraphRefStatic) != 0) {
                    refIndex = static_cast<std::uint32_t>(i);
                    found    = true;
                    break;
                }
            }
            if (!found) {
                fail(
                    std::format(
                        "a function constant of type '{}' names the environment-table key '{}', "
                        "which is not one of the graph's by-name static references",
                        type->toString(),
                        camel::core::symbolText(name)));
            }
        } else {
            for (std::size_t i = 0; i < refs.size(); ++i) {
                if (refs[i] == target && !graph.isNamedRef(i)) {
                    refIndex = static_cast<std::uint32_t>(i);
                    found    = true;
                    break;
                }
            }
            if (!found) {
                fail(
                    std::format(
                        "a function constant of type '{}' names graph '{}', which is not one of "
                        "the "
                        "graph's by-value references; a statically held function value has to name "
                        "a graph the graph already references by value",
                        type->toString(),
                        target->name()));
            }
        }
        appendU8(out, kStaticConstantFunction);
        appendU32(out, refIndex);
        appendU32(out, 0); // no closure: a value with captures refuses above
        return;
    }
    default:
        fail(
            std::format(
                "a constant of type '{}' in the static area is not part of this block format",
                type->toString()));
    }
}

void encodeSlotsAndStatic(
    const GCGraph &graph, const GraphBlockEncodeContext &context, TypeTable &types,
    std::string &slotSection, std::string &staticSection, std::uint32_t &frameSlotCount,
    std::uint32_t &staticSlotCount) {
    frameSlotCount = 0;
    slotSection.clear();
    const bool hasFrame = graph.hasFrameLayout();
    if (hasFrame) {
        const TupleType *frame = graph.runtimeDataType();
        if (frame == nullptr) {
            fail("the graph has a frame layout and no frame type");
        }
        const FrameTail tail = frameTailOf(graph);
        if (tail.branchBegin > frame->size() || tail.collectionBegin > frame->size()) {
            fail("the graph's frame has fewer slots than its branches and collection arrays");
        }
        frameSlotCount = static_cast<std::uint32_t>(tail.nodeSlots);
        appendU32(slotSection, frameSlotCount);
        for (std::uint32_t i = 0; i < frameSlotCount; ++i) {
            const Type *slot = frame->typeAt(i);
            if (slot == nullptr) {
                fail("a frame slot has no type");
            }
            const TypeId id = slot->typeId();
            validateTypeIdForEncode(types, id, "a frame slot");
            appendU32(slotSection, localTypeForEncode(context, id, "a frame slot"));
        }
        // The frame keeps one branch-choice slot per branch after the value slots and the
        // collection arrays of the loops that collect after those; a layout whose tail is not
        // those slots is not one this block can rebuild.
        for (std::uint32_t i = static_cast<std::uint32_t>(tail.branchBegin);
             i < static_cast<std::uint32_t>(tail.collectionBegin);
             ++i) {
            const Type *slot = frame->typeAt(i);
            if (slot == nullptr || slot->code() != TypeCode::Int64) {
                fail("the graph's frame has a branch tail that is not branch-choice slots");
            }
        }
        for (std::uint32_t i = static_cast<std::uint32_t>(tail.collectionBegin); i < frame->size();
             ++i) {
            const Type *slot = frame->typeAt(i);
            if (slot == nullptr || slot->code() != TypeCode::Array) {
                fail("the graph's frame has a collection tail that is not collection-array slots");
            }
        }
    } else {
        if (graph.runtimeDataType() != nullptr) {
            fail("the graph has a frame type and no frame layout");
        }
        appendU32(slotSection, 0);
    }

    staticSlotCount = 0;
    staticSection.clear();
    const TupleType *staticType = graph.staticDataType();
    const auto slots            = graph.staticSlots();
    if (staticType == nullptr) {
        if (!slots.empty()) {
            fail("the graph has static slots and no static data type");
        }
        appendU32(staticSection, 0);
        appendU32(staticSection, 0);
        return;
    }
    const TypeId staticTypeId = staticType->typeId();
    if (!types.holds(staticTypeId) || types.get(staticTypeId)->code() != TypeCode::Tuple) {
        fail("the graph's static data type is not an interned tuple type");
    }
    appendU32(
        staticSection,
        localTypeForEncode(context, staticTypeId, "the graph's static data type"));
    staticSlotCount = static_cast<std::uint32_t>(slots.size());
    if (staticSlotCount > staticType->size()) {
        fail("the graph has more static slots than its static data type");
    }
    if (staticSlotCount != 0 && staticSlotCount != staticType->size()) {
        fail("the graph's static slots are not the whole static data type");
    }
    appendU32(staticSection, staticSlotCount);
    for (std::uint32_t i = 0; i < staticSlotCount; ++i) {
        const Type *slotType = staticType->typeAt(i);
        if (slotType == nullptr) {
            fail("a static slot has no type");
        }
        appendStaticConstant(graph, context, slots[i], slotType, staticSection);
    }
}

GraphBlockEncoding
encodeGraphBlockImpl(const GCGraph &graph, const GraphBlockEncodeContext &context) {
    if (context.unitGraphs.empty()) {
        fail("the unit holds no graphs");
    }
    bool isUnitGraph = false;
    for (std::size_t i = 0; i < context.unitGraphs.size(); ++i) {
        const GCGraph *unitGraph = context.unitGraphs[i];
        if (unitGraph == nullptr) {
            fail("the unit's graph list holds a null entry");
        }
        if (unitGraph == &graph) {
            isUnitGraph = true;
        }
    }
    if (!isUnitGraph) {
        fail("the graph is not one of the unit's graphs");
    }
    if (!isValid(graph.id())) {
        fail("the graph has no graph id");
    }
    if (graph.nodePayload() == nullptr || !graph.hasNodePayload()) {
        fail("the graph has no node payload");
    }
    if (graph.nodeCount() == 0) {
        fail("the graph has no node places");
    }

    TypeTable &types       = TypeTable::instance();
    const std::string meta = encodeMeta(graph, context, types);

    std::vector<std::uint32_t> inputs;
    std::vector<gc_payload_word_t> payloadWords;
    std::vector<std::uint32_t> permissions;
    std::vector<std::uint32_t> attrs;
    std::vector<std::uint32_t> nodeRegions;
    // The attribute sets the block's nodes and regions use, one per distinct set: the node
    // column and a region's record index this table, 0 meaning no attributes.
    std::vector<attr::AttrSetId> attrSets;
    std::unordered_map<attr::AttrSetId, std::uint32_t> attrIndices;
    const auto attrIndexOf = [&](attr::AttrSetId id) -> std::uint32_t {
        if (id == attr::kNoAttrs) {
            return 0;
        }
        const auto [found, inserted] =
            attrIndices.emplace(id, static_cast<std::uint32_t>(attrSets.size() + 1));
        if (inserted) {
            attrSets.push_back(id);
        }
        return found->second;
    };
    const std::string nodes =
        encodeNodes(graph, context, types, inputs, payloadWords, permissions, attrs, nodeRegions);
    std::vector<std::uint32_t> nodeAttrIndices;
    nodeAttrIndices.reserve(attrs.size());
    for (const std::uint32_t id : attrs) {
        nodeAttrIndices.push_back(attrIndexOf(id));
    }

    std::vector<std::uint32_t> regionPorts;
    const std::string regions = encodeRegions(graph, context, types, regionPorts, attrIndexOf);

    std::string inpt;
    appendU32(inpt, static_cast<std::uint32_t>(inputs.size()));
    for (const auto ref : inputs) {
        appendU32(inpt, ref);
    }

    std::string payl;
    appendU32(payl, static_cast<std::uint32_t>(payloadWords.size()));
    for (const auto word : payloadWords) {
        appendU64(payl, word);
    }

    const std::string port = encodePorts(graph);

    std::string rgpt;
    appendU32(rgpt, static_cast<std::uint32_t>(regionPorts.size()));
    for (const auto ref : regionPorts) {
        appendU32(rgpt, ref);
    }

    if (graph.refs().size() > kCountCeiling) {
        fail("the graph has more references than this block format counts");
    }
    std::string refs;
    appendU32(refs, static_cast<std::uint32_t>(graph.refs().size()));
    for (std::size_t i = 0; i < graph.refs().size(); ++i) {
        const std::uint32_t roles = graph.refRoles(i);
        if ((roles & ~kKnownRefRoles) != 0) {
            fail("a graph reference has an unknown role");
        }
        appendU32(refs, roles);
    }

    std::string slotSection;
    std::string staticSection;
    std::uint32_t frameSlotCount  = 0;
    std::uint32_t staticSlotCount = 0;
    encodeSlotsAndStatic(
        graph,
        context,
        types,
        slotSection,
        staticSection,
        frameSlotCount,
        staticSlotCount);

    std::string perm;
    std::string attr;
    std::string rgnx;
    if (graph.nodePayload()->hasPermissions) {
        appendU32(perm, static_cast<std::uint32_t>(permissions.size()));
        for (const auto value : permissions) {
            if (value > 0xFFFFu) {
                fail("a node permission is larger than a permission mask");
            }
            appendU32(perm, value);
        }
    }
    // The ATTR section always names the block's attribute sets; the node column follows only
    // when the block has one. A region names its set's index in its own record.
    appendU32(attr, static_cast<std::uint32_t>(attrSets.size()));
    for (const attr::AttrSetId set : attrSets) {
        encodeAttrSet(attr, set, context);
    }
    if (graph.nodePayload()->hasAttrs) {
        appendU32(attr, static_cast<std::uint32_t>(attrs.size()));
        for (const std::uint32_t index : nodeAttrIndices) {
            appendU32(attr, index);
        }
    }
    if (graph.nodePayload()->hasRegions) {
        appendU32(rgnx, static_cast<std::uint32_t>(nodeRegions.size()));
        for (const auto value : nodeRegions) {
            if (value != 0 && value >= graph.regionCount()) {
                fail("a node names a region outside the graph's region table");
            }
            appendU32(rgnx, value);
        }
    }

    const std::array<std::string, kSectionCount> sections = {
        meta,
        nodes,
        inpt,
        payl,
        port,
        regions,
        rgpt,
        refs,
        slotSection,
        staticSection,
        perm,
        attr,
        rgnx,
    };

    std::uint32_t flags = 0;
    if (graph.nodePayload()->hasPermissions) {
        flags |= kBlockHasPermissions;
    }
    if (graph.nodePayload()->hasAttrs) {
        flags |= kBlockHasAttrs;
    }
    if (graph.nodePayload()->hasRegions) {
        flags |= kBlockHasRegions;
    }
    if (graph.hasFrameLayout()) {
        flags |= kBlockHasFrame;
    }
    if (graph.staticDataType() != nullptr) {
        flags |= kBlockHasStaticData;
    }
    if (graph.closureType() != nullptr) {
        flags |= kBlockHasClosure;
    }

    std::string out(kFirstSectionOffset, '\0');
    std::string table;
    table.reserve(kSectionTableBytes);
    for (std::size_t i = 0; i < kSectionCount; ++i) {
        while (out.size() % 8 != 0) {
            out.push_back('\0');
        }
        const std::size_t offset = out.size();
        if (offset > std::numeric_limits<std::uint32_t>::max() ||
            sections[i].size() > std::numeric_limits<std::uint32_t>::max()) {
            fail("the block is larger than this block format counts");
        }
        table.append(kSectionTags[i]);
        appendU32(table, 0);
        appendU32(table, static_cast<std::uint32_t>(offset));
        appendU32(table, static_cast<std::uint32_t>(sections[i].size()));
        out.append(sections[i]);
    }
    if (out.size() > std::numeric_limits<std::uint32_t>::max()) {
        fail("the block is larger than this block format counts");
    }
    if (table.size() != kSectionTableBytes) {
        fail("internal error: the section table has the wrong size");
    }

    out.replace(0, kGraphBlockMagic.size(), kGraphBlockMagic.data(), kGraphBlockMagic.size());
    writeU16At(out, 8, kGraphBlockMajorVersion);
    writeU16At(out, 10, kGraphBlockMinorVersion);
    writeU32At(out, 12, flags);
    writeU32At(out, 16, static_cast<std::uint32_t>(out.size()));
    writeU32At(out, 20, static_cast<std::uint32_t>(kSectionCount));
    writeU32At(out, 24, static_cast<std::uint32_t>(kSectionTableOffset));
    writeU32At(out, 28, static_cast<std::uint32_t>(kHeaderBytes));
    writeU64At(out, 32, 0);
    writeU64At(out, 40, 0);
    out.replace(kSectionTableOffset, kSectionTableBytes, table.data(), table.size());

    GraphBlockEncoding answer;
    answer.encoded = true;
    answer.bytes   = std::move(out);
    (void)frameSlotCount;
    (void)staticSlotCount;
    return answer;
}

// ---------------------------------------------------------------------------------------------
// Decoding
// ---------------------------------------------------------------------------------------------

// One value of the static area as the block states it, before any object is made for it. Reading
// checks the tag, the shape and the counts against the types the block names; a load that only
// preflights the block ends here and leaves no object behind.
struct WireConstant {
    enum class Kind : std::uint8_t {
        Scalar,
        Null,
        String,
        Complex,
        CompactArray,
        SlotArray,
        Tuple,
        Struct,
        Function,
        Enum,
    };

    Kind kind   = Kind::Null;
    slot_t word = NullSlot;
    /// A string's bytes, a complex number's two IEEE doubles, or a compact array's element bytes.
    std::string bytes;
    std::vector<std::int64_t> extents;
    std::vector<WireConstant> children;
    /// An enum value's variant; the fields of that variant are the children.
    std::uint32_t enumTag = 0;
    /// A function value's reference entry (the target graph).
    std::uint32_t refIndex = 0;
    /// The block names a target graph the target program does not hold yet and the load offered a
    /// deferral: no value is built for the constant and the load answers `deferred`.
    bool targetNotBoundYet = false;
    /// A function value written by name: its environment-table key (kEmptySym for a by-value
    /// value), the graph the key resolved to at decode, and whether the key waited for the target
    /// program's graphs instead (the value is made after the load, when the key resolves again).
    camel::core::SymId name = camel::core::kEmptySym;
    GraphId target          = kInvalidGraphId;
    bool namePending        = false;
};

WireConstant readStaticConstant(
    Reader &reader, const Type *type, const GraphBlockLoadContext &context, TypeTable &types) {
    WireConstant constant;
    if (type == nullptr) {
        fail("a static slot has no type");
    }
    if (type->isPrimitive() && !type->isGCTraced()) {
        constant.kind = WireConstant::Kind::Scalar;
        constant.word = static_cast<slot_t>(reader.u64("a scalar constant value"));
        return constant;
    }
    const std::uint8_t tag = reader.u8("a static constant tag");
    if (tag == kStaticConstantNull) {
        // An empty slot is the same for every type and is read before the type is asked about
        // (units.cn.md section 3.1).
        constant.kind = WireConstant::Kind::Null;
        return constant;
    }
    if (!camel::runtime::staticConstantTypeInTable(type)) {
        fail(
            std::format(
                "a constant of type '{}' in the static area is not part of this block format",
                type->toString()));
    }
    const auto rejectTag = [&]() {
        fail(std::format("a static constant of type '{}' carries tag {}", type->toString(), tag));
    };
    if (const auto *enumType = camel::core::type::asEnumType(type); enumType != nullptr) {
        if (tag != kStaticConstantEnum) {
            rejectTag();
        }
        constant.kind    = WireConstant::Kind::Enum;
        constant.enumTag = reader.u32("an enum constant's variant");
        if (!enumType->complete() || enumType->pending()) {
            fail(
                std::format(
                    "an enum constant of type '{}' in the static area has variants this block "
                    "format does not know",
                    type->toString()));
        }
        if (constant.enumTag >= enumType->variantCount()) {
            fail(
                std::format(
                    "an enum constant of type '{}' names variant {}, and the type declares {} "
                    "variant(s)",
                    type->toString(),
                    constant.enumTag,
                    enumType->variantCount()));
        }
        const camel::core::type::EnumVariant &variant = enumType->variant(constant.enumTag);
        constant.children.reserve(variant.fieldTypes.size());
        for (std::size_t i = 0; i < variant.fieldTypes.size(); ++i) {
            constant.children.push_back(
                readStaticConstant(reader, variant.fieldTypes[i], context, types));
        }
        return constant;
    }
    switch (type->code()) {
    case TypeCode::String: {
        if (tag != kStaticConstantString) {
            rejectTag();
        }
        constant.kind  = WireConstant::Kind::String;
        constant.bytes = reader.text("a string constant");
        return constant;
    }
    case TypeCode::Complex64:
    case TypeCode::Complex128: {
        if (tag != kStaticConstantComplex) {
            rejectTag();
        }
        constant.kind  = WireConstant::Kind::Complex;
        constant.bytes = std::string(reader.fixed(16, "a complex constant"));
        return constant;
    }
    case TypeCode::Array: {
        const auto *arrayType = static_cast<const ArrayType *>(type);
        const bool compact    = camel::core::type::arrayStorageFor(arrayType->elemType()) ==
                                camel::core::type::ArrayStorage::Compact;
        if (tag != (compact ? kStaticConstantCompactArray : kStaticConstantSlotArray)) {
            rejectTag();
        }
        constant.kind = compact ? WireConstant::Kind::CompactArray : WireConstant::Kind::SlotArray;
        const std::uint32_t rank = reader.u32("an array constant's rank");
        if (rank > kCountCeiling) {
            fail("an array constant has more dimensions than this block format counts");
        }
        constant.extents.reserve(rank);
        std::uint64_t numel = 1;
        bool empty          = false;
        for (std::uint32_t d = 0; d < rank; ++d) {
            const auto extent = static_cast<std::int64_t>(reader.u64("an array constant's extent"));
            if (extent < 0) {
                fail("an array constant has a negative extent");
            }
            constant.extents.push_back(extent);
            if (extent == 0) {
                empty = true;
                continue;
            }
            if (!empty) {
                const auto factor = static_cast<std::uint64_t>(extent);
                if (numel > std::numeric_limits<std::uint64_t>::max() / factor) {
                    fail("an array constant's shape is larger than this block format counts");
                }
                numel *= factor;
            }
        }
        if (empty) {
            numel = 0;
        }
        if (compact) {
            const auto *layout = camel::core::type::pureDataLayout(arrayType->elemType());
            const auto elementBytes =
                layout != nullptr ? static_cast<std::uint64_t>(layout->size) : 0;
            if (elementBytes == 0) {
                fail("a compact array constant has an element type with no bytes");
            }
            if (numel > std::numeric_limits<std::uint64_t>::max() / elementBytes) {
                fail("a compact array constant's bytes are larger than this block format counts");
            }
            const auto expected = numel * elementBytes;
            const auto written  = reader.u64("a compact array constant's byte count");
            if (written != expected) {
                fail(
                    std::format(
                        "a compact array constant states {} bytes and its shape holds {}",
                        written,
                        expected));
            }
            constant.bytes = std::string(reader.fixed(
                static_cast<std::size_t>(written),
                "a compact array constant's bytes"));
            return constant;
        }
        if (numel > reader.remaining()) {
            fail("a slot array constant has more elements than its bytes hold");
        }
        constant.children.reserve(static_cast<std::size_t>(numel));
        for (std::uint64_t i = 0; i < numel; ++i) {
            constant.children.push_back(
                readStaticConstant(reader, arrayType->elemType(), context, types));
        }
        return constant;
    }
    case TypeCode::Tuple: {
        if (tag != kStaticConstantTuple) {
            rejectTag();
        }
        constant.kind         = WireConstant::Kind::Tuple;
        const auto *tupleType = static_cast<const TupleType *>(type);
        constant.children.reserve(tupleType->size());
        for (std::size_t i = 0; i < tupleType->size(); ++i) {
            constant.children.push_back(
                readStaticConstant(reader, tupleType->typeAt(i), context, types));
        }
        return constant;
    }
    case TypeCode::Struct: {
        if (tag != kStaticConstantStruct) {
            rejectTag();
        }
        constant.kind          = WireConstant::Kind::Struct;
        const auto *structType = static_cast<const StructType *>(type);
        constant.children.reserve(structType->size());
        for (std::size_t i = 0; i < structType->size(); ++i) {
            constant.children.push_back(
                readStaticConstant(reader, structType->typeAt(i), context, types));
        }
        return constant;
    }
    case TypeCode::Function: {
        if (tag != kStaticConstantFunction) {
            rejectTag();
        }
        constant.kind     = WireConstant::Kind::Function;
        constant.refIndex = reader.u32("a function constant's reference");
        if (constant.refIndex >= context.refs.size()) {
            fail(
                std::format(
                    "a function constant names reference {}, and the block's reference table "
                    "holds {} entries",
                    constant.refIndex,
                    context.refs.size()));
        }
        const bool named = !context.refNames.empty() &&
                           context.refNames[constant.refIndex] != camel::core::kEmptySym;
        if (named) {
            // A function constant written by its environment-table key: the key names a graph of
            // the target program, which the caller's resolver answers for. A key the resolver does
            // not know refuses the load here, naming the key; a key whose graph is not bound yet
            // waits for the value to be made after the load; no resolver at all (a trial load that
            // only checks the block) leaves every by-name value waiting.
            constant.name = context.refNames[constant.refIndex];
            if (context.resolveFunctionName) {
                const GraphNameTarget resolved = context.resolveFunctionName(constant.name);
                if (!resolved.known) {
                    fail(
                        std::format(
                            "a function constant names environment-table entry '{}', which the "
                            "target program does not resolve",
                            camel::core::symbolText(constant.name)));
                }
                if (!resolved.pending && (!isValid(resolved.graph) || context.program == nullptr ||
                                          context.program->graph(resolved.graph) == nullptr)) {
                    fail(
                        std::format(
                            "a function constant names environment-table entry '{}', whose graph "
                            "the target program does not hold",
                            camel::core::symbolText(constant.name)));
                }
                if (resolved.pending || context.program == nullptr ||
                    context.program->graph(resolved.graph) == nullptr) {
                    constant.namePending = true;
                } else {
                    constant.target = resolved.graph;
                }
            } else {
                constant.namePending = true;
            }
        } else {
            if (!isValid(context.refs[constant.refIndex])) {
                fail("a function constant names a reference with no graph");
            }
            if (context.program == nullptr ||
                context.program->graph(context.refs[constant.refIndex]) == nullptr) {
                if (!context.deferFunctionTarget) {
                    fail(
                        std::format(
                            "a function constant names graph {}, which the target program does not "
                            "hold yet",
                            toText(context.refs[constant.refIndex])));
                }
                context.deferFunctionTarget();
                constant.targetNotBoundYet = true;
            }
        }
        const std::uint32_t closureIndex = reader.u32("a function constant's closure type");
        if (closureIndex != 0) {
            fail(
                std::format(
                    "a function constant of type '{}' states closure type index {}, and a function "
                    "value in a static area carries no captured values",
                    type->toString(),
                    closureIndex));
        }
        return constant;
    }
    default:
        fail(
            std::format(
                "a constant of type '{}' in the static area is not part of this block format",
                type->toString()));
    }
}

// True when rebuilding the constant makes an object of its own: a value that carries the one count
// its creator takes. A scalar and an empty slot are not objects and take none.
bool staticConstantIsObject(const WireConstant &constant) {
    return constant.kind != WireConstant::Kind::Scalar && constant.kind != WireConstant::Kind::Null;
}

// True when the constant, or a constant nested in it, is a function value whose target graph the
// target program does not hold yet: the load answers `deferred` before it builds anything.
bool staticConstantTargetNotBound(const WireConstant &constant) {
    if (constant.kind == WireConstant::Kind::Function && constant.targetNotBoundYet) {
        return true;
    }
    for (const WireConstant &child : constant.children) {
        if (staticConstantTargetNotBound(child)) {
            return true;
        }
    }
    return false;
}

// True when the constant, or a constant nested in it, is a function value written by name whose
// key waited for the target program's graphs at decode: the top-level slot waits and the value is
// made once the program holds its graphs and tables, when the key resolves again.
bool staticConstantHasPendingName(const WireConstant &constant) {
    if (constant.kind == WireConstant::Kind::Function && constant.name != camel::core::kEmptySym &&
        constant.namePending) {
        return true;
    }
    for (const WireConstant &child : constant.children) {
        if (staticConstantHasPendingName(child)) {
            return true;
        }
    }
    return false;
}

// True when the constant, or a constant nested in it, is a function value: such a top-level slot
// waits for the program's tables when the load was given no table to make the value with.
bool staticConstantHasFunction(const WireConstant &constant) {
    if (constant.kind == WireConstant::Kind::Function) {
        return true;
    }
    for (const WireConstant &child : constant.children) {
        if (staticConstantHasFunction(child)) {
            return true;
        }
    }
    return false;
}

// Gives back the creator's count of the children a rebuilt parent now holds. The parent's typed
// `set` retained each child, so the count `buildStaticConstant` returned is the parent's to give
// back once its slot holds the value (draft_session.cpp, cloneStaticSlot, rules the same).
void releaseAdopted(std::vector<Object *> &adopted) {
    for (Object *value : adopted) {
        if (value != nullptr) {
            value->releaseCount();
        }
    }
    adopted.clear();
}

// The object a block's constant states, in the process's value space. The top-level slot keeps the
// count the rebuild gave it for the graph's pool; a nested child's count is given back by its
// parent here, so each value is held exactly once. A function value names the graph of its
// reference entry, which the load has bound before this runs (a target not bound yet defers the
// load), and carries the table of the graph that holds it: the table the program records for the
// value's graph, else the table the program records for the graph whose slot holds it, else the
// table the load was given (see `GraphBlockLoadContext::functionTable`). A load into a program with
// no tables yet leaves these values to be made after the tables are built
// (`GraphBlockDeferredFunctionValue`).
slot_t buildStaticConstant(
    const WireConstant &constant, const Type *type, const GraphBlockLoadContext &context,
    const EnvTable *functionTable) {
    switch (constant.kind) {
    case WireConstant::Kind::Scalar:
        return constant.word;
    case WireConstant::Kind::Null:
        return NullSlot;
    case WireConstant::Kind::String:
        return toSlot<Object *>(::String::from(constant.bytes, mm::autoSpace()));
    case WireConstant::Kind::Complex: {
        std::uint64_t realBits = 0;
        std::uint64_t imagBits = 0;
        std::memcpy(&realBits, constant.bytes.data(), sizeof(realBits));
        std::memcpy(&imagBits, constant.bytes.data() + sizeof(realBits), sizeof(imagBits));
        return toSlot<Object *>(camel::core::rtdata::Complex::create(
            std::bit_cast<double>(realBits),
            std::bit_cast<double>(imagBits),
            type->code(),
            mm::autoSpace()));
    }
    case WireConstant::Kind::CompactArray: {
        const auto *arrayType = static_cast<const ArrayType *>(type);
        auto *array           = ::Array::create(mm::autoSpace(), arrayType, constant.extents);
        if (array == nullptr || !array->isCompact() || array->byteSize() != constant.bytes.size()) {
            fail("a compact array constant cannot be rebuilt with the shape and bytes it states");
        }
        std::memcpy(array->rawData(), constant.bytes.data(), constant.bytes.size());
        return toSlot<Object *>(array);
    }
    case WireConstant::Kind::SlotArray: {
        const auto *arrayType = static_cast<const ArrayType *>(type);
        auto *array           = ::Array::create(mm::autoSpace(), arrayType, constant.extents);
        std::vector<Object *> adopted;
        for (std::uint64_t i = 0; i < array->numel(); ++i) {
            const WireConstant &child = constant.children[static_cast<std::size_t>(i)];
            const slot_t value =
                buildStaticConstant(child, arrayType->elemType(), context, functionTable);
            array->set<slot_t>(i, value, arrayType);
            if (staticConstantIsObject(child)) {
                adopted.push_back(fromSlot<Object *>(value));
            }
        }
        releaseAdopted(adopted);
        return toSlot<Object *>(array);
    }
    case WireConstant::Kind::Tuple: {
        const auto *tupleType = static_cast<const TupleType *>(type);
        auto *tuple           = ::Tuple::create(tupleType->size(), mm::autoSpace());
        std::vector<Object *> adopted;
        for (std::size_t i = 0; i < tupleType->size(); ++i) {
            const WireConstant &child = constant.children[i];
            const slot_t value =
                buildStaticConstant(child, tupleType->typeAt(i), context, functionTable);
            tuple->set<slot_t>(i, value, tupleType);
            if (staticConstantIsObject(child)) {
                adopted.push_back(fromSlot<Object *>(value));
            }
        }
        releaseAdopted(adopted);
        return toSlot<Object *>(tuple);
    }
    case WireConstant::Kind::Struct: {
        const auto *structType = static_cast<const StructType *>(type);
        auto *value            = ::Struct::create(structType->size(), mm::autoSpace());
        std::vector<Object *> adopted;
        for (std::size_t i = 0; i < structType->size(); ++i) {
            const WireConstant &child = constant.children[i];
            const slot_t member =
                buildStaticConstant(child, structType->typeAt(i), context, functionTable);
            value->set<slot_t>(i, member, structType);
            if (staticConstantIsObject(child)) {
                adopted.push_back(fromSlot<Object *>(member));
            }
        }
        releaseAdopted(adopted);
        return toSlot<Object *>(value);
    }
    case WireConstant::Kind::Enum: {
        const auto *enumType = camel::core::type::asEnumType(type);
        if (enumType == nullptr || !enumType->complete() || enumType->pending()) {
            fail("an enum constant states a type whose variants this block format does not know");
        }
        if (constant.enumTag >= enumType->variantCount()) {
            fail(
                std::format(
                    "an enum constant of type '{}' names variant {}, and the type declares {} "
                    "variant(s)",
                    type->toString(),
                    constant.enumTag,
                    enumType->variantCount()));
        }
        const camel::core::type::EnumVariant &variant = enumType->variant(constant.enumTag);
        if (constant.children.size() != variant.fieldTypes.size()) {
            fail(
                std::format(
                    "an enum constant of type '{}' states {} field(s) and the variant '{}' "
                    "declares {}",
                    type->toString(),
                    constant.children.size(),
                    variant.name,
                    variant.fieldTypes.size()));
        }
        auto *value = camel::core::rtdata::Variant::create(
            constant.enumTag,
            variant.fieldTypes.size(),
            mm::autoSpace());
        value->setType(enumType);
        std::vector<Object *> adopted;
        for (std::size_t i = 0; i < variant.fieldTypes.size(); ++i) {
            const WireConstant &child = constant.children[i];
            const slot_t member =
                buildStaticConstant(child, variant.fieldTypes[i], context, functionTable);
            value->set(i, member);
            if (staticConstantIsObject(child)) {
                adopted.push_back(fromSlot<Object *>(member));
            }
        }
        releaseAdopted(adopted);
        return toSlot<Object *>(value);
    }
    case WireConstant::Kind::Function: {
        GCGraph *target = nullptr;
        if (constant.name != camel::core::kEmptySym) {
            // A function constant written by its environment-table key. Decode resolved the key
            // already (constant.target); a key that waited resolves again here, once the target
            // program holds its graphs, and a key still unresolved refuses naming the key: the
            // slot stays empty and no placeholder value is made.
            GraphId targetId = constant.target;
            if (!isValid(targetId) && context.resolveFunctionName) {
                const GraphNameTarget resolved = context.resolveFunctionName(constant.name);
                if (resolved.known && !resolved.pending && isValid(resolved.graph)) {
                    targetId = resolved.graph;
                }
            }
            target = context.program != nullptr && isValid(targetId)
                         ? context.program->graph(targetId)
                         : nullptr;
            if (target == nullptr) {
                fail(
                    std::format(
                        "a function constant names environment-table entry '{}', which the target "
                        "program does not hold",
                        camel::core::symbolText(constant.name)));
            }
        } else {
            if (constant.refIndex >= context.refs.size()) {
                fail("a function constant names a reference outside the block's table");
            }
            target = context.program != nullptr
                         ? context.program->graph(context.refs[constant.refIndex])
                         : nullptr;
            if (target == nullptr) {
                fail("a function constant names a graph the target program does not hold");
            }
        }
        const EnvTable *targetTable =
            context.program != nullptr ? context.program->enclosingTable(target) : nullptr;
        if (targetTable == nullptr) {
            targetTable = functionTable;
        }
        if (targetTable == nullptr) {
            fail(
                std::format(
                    "a function constant names graph '{}', and the target program holds no table "
                    "for it",
                    target->name()));
        }
        const TupleType *expected = target->closureTupleType();
        if (expected != nullptr && expected->size() != 0) {
            fail(
                std::format(
                    "a function constant of type '{}' states an empty closure and the graph "
                    "'{}' it names captures {} value(s)",
                    type->toString(),
                    target->name(),
                    expected->size()));
        }
        const TupleType *empty = expected != nullptr ? expected : TupleType::create();
        return toSlot<Object *>(
            ::Function::createConstant(target, empty, mm::autoSpace(), targetTable, constant.name));
    }
    }
    fail("a static constant has a kind this block format does not know");
}

struct DecodedBlock {
    std::uint32_t flags = 0;
    std::vector<WireNode> nodes;
    std::vector<std::uint32_t> inputs;
    std::vector<gc_payload_word_t> payloadWords;
    std::vector<std::uint32_t> normPorts;
    std::vector<std::uint32_t> withPorts;
    std::vector<std::uint32_t> closurePorts;
    std::vector<WireRegion> regions;
    std::vector<std::uint32_t> regionPorts;
    std::vector<std::uint32_t> refRoles;
    std::vector<Type *> frameTypes;
    const TupleType *staticType = nullptr;
    std::vector<slot_t> staticSlots;
    std::vector<WireConstant> staticConstants;
    std::vector<std::uint32_t> permissions;
    std::vector<std::uint32_t> attrs;
    std::vector<std::uint32_t> nodeRegions;

    std::uint32_t graphFlags             = 0;
    std::uint32_t typeSpecializationRoot = kGraphBlockRefNone;
    std::uint32_t outerGraph             = kGraphBlockRefNone;
    TypeId funcTypeId                    = 0;
    TypeId closureTypeId                 = 0;
    std::uint32_t entry                  = kInvalidNodeRef;
    std::uint32_t exit                   = kInvalidNodeRef;
    std::uint32_t output                 = kInvalidNodeRef;
    std::uint32_t returned               = kInvalidNodeRef;
    std::uint32_t returnKind             = 0;
    std::uint32_t declarationFacts       = 0;
    std::vector<SymId> captures;
    std::string mangledName;
    std::string name;
    std::string implKernelUri;
    bool nameComesFromSource = false;
};

std::array<std::string_view, kSectionCount>
splitSections(std::string_view bytes, std::uint32_t &flagsOut) {
    if (bytes.size() < kFirstSectionOffset) {
        fail("the block ends before its section table");
    }
    Reader header(bytes.substr(0, kHeaderBytes), "block header");
    const std::string_view magic = header.fixed(8, "the magic");
    if (magic != kGraphBlockMagic) {
        fail("the block does not start with its magic");
    }
    const std::uint16_t major        = header.u16("the major version");
    const std::uint16_t minor        = header.u16("the minor version");
    const std::uint32_t flags        = header.u32("the block flags");
    const std::uint32_t blockBytes   = header.u32("the block size");
    const std::uint32_t sectionCount = header.u32("the section count");
    const std::uint32_t tableOffset  = header.u32("the section table offset");
    const std::uint32_t headerBytes  = header.u32("the header size");
    const std::uint64_t reserved0    = header.u64("the first reserved word");
    const std::uint64_t reserved1    = header.u64("the second reserved word");
    header.expectEnd("the header");

    if (major != kGraphBlockMajorVersion || minor != kGraphBlockMinorVersion) {
        fail(
            std::format(
                "block version {}.{}; this build reads {}.{}",
                major,
                minor,
                kGraphBlockMajorVersion,
                kGraphBlockMinorVersion));
    }
    if ((flags & ~kKnownBlockFlags) != 0) {
        fail("the block has flags this build does not know");
    }
    if (blockBytes != bytes.size()) {
        fail(
            std::format(
                "the block header counts {} bytes and the block has {}",
                blockBytes,
                bytes.size()));
    }
    if (headerBytes != kHeaderBytes || tableOffset != kSectionTableOffset ||
        sectionCount != kSectionCount) {
        fail("the block's header shape is not this format's");
    }
    if (reserved0 != 0 || reserved1 != 0) {
        fail("the block header has a non-zero reserved word");
    }

    std::array<std::string_view, kSectionCount> sections{};
    std::array<bool, kSectionCount> seen{};
    std::vector<std::pair<std::size_t, std::size_t>> spans;
    Reader table(bytes.substr(kSectionTableOffset, kSectionTableBytes), "section table");
    for (std::size_t i = 0; i < kSectionCount; ++i) {
        const std::string_view tag     = table.fixed(4, "a section tag");
        const std::uint32_t entryFlags = table.u32("a section flag");
        const std::uint32_t offset     = table.u32("a section offset");
        const std::uint32_t length     = table.u32("a section length");
        if (entryFlags != 0) {
            fail("a section table entry has flags this build does not know");
        }
        std::size_t index = kSectionCount;
        for (std::size_t j = 0; j < kSectionCount; ++j) {
            if (tag == kSectionTags[j]) {
                index = j;
                break;
            }
        }
        if (index == kSectionCount) {
            fail(std::format("the section table names unknown section '{}'", tag));
        }
        if (seen[index]) {
            fail(std::format("the section table names section '{}' twice", tag));
        }
        seen[index] = true;
        if (offset < kFirstSectionOffset || offset % 8 != 0 || offset > bytes.size() ||
            length > bytes.size() - offset) {
            fail(std::format("section '{}' is outside the block or not aligned", tag));
        }
        if (length != 0) {
            for (const auto &[otherOffset, otherLength] : spans) {
                if (offset < otherOffset + otherLength && otherOffset < offset + length) {
                    fail(std::format("section '{}' overlaps another section", tag));
                }
            }
            spans.emplace_back(offset, length);
        }
        sections[index] = bytes.substr(offset, length);
    }
    table.expectEnd("the section table");
    for (std::size_t i = 0; i < kSectionCount; ++i) {
        if (!seen[i]) {
            fail(std::format("the block has no '{}' section", kSectionTags[i]));
        }
    }
    flagsOut = flags;
    return sections;
}

attr::AttrValueId
decodeAttrValue(Reader &facts, const GraphBlockLoadContext &context, std::string_view what) {
    const std::uint8_t kind = facts.u8(std::format("{}'s value kind", what));
    switch (kind) {
    case kFactValueUnit:
        return attr::unit();
    case kFactValueFlags: {
        const std::uint32_t count = facts.u32(std::format("{}'s flag word count", what));
        if (count > kCountCeiling) {
            fail(std::format("{}'s flags have more words than this block format counts", what));
        }
        std::vector<std::uint64_t> words;
        words.reserve(count);
        for (std::uint32_t i = 0; i < count; ++i) {
            words.push_back(facts.u64(std::format("{}'s flag word", what)));
        }
        return attr::flagWords(std::move(words));
    }
    case kFactValueInt:
        return attr::integer(
            static_cast<std::int64_t>(facts.u64(std::format("{}'s integer", what))));
    case kFactValueFloat:
        return attr::real(std::bit_cast<double>(facts.u64(std::format("{}'s float", what))));
    case kFactValueSymbol:
        return attr::symbol(facts.text(std::format("{}'s symbol", what)));
    case kFactValueGraph: {
        const std::uint8_t where = facts.u8(std::format("{}'s graph reference kind", what));
        switch (where) {
        case kFactGraphNone:
            return attr::graphRef(kInvalidGraphId);
        case kFactGraphLocal: {
            const std::uint32_t token = facts.u32(std::format("{}'s graph reference", what));
            if (token == kGraphBlockRefNone) {
                return attr::graphRef(kInvalidGraphId);
            }
            if (token == kGraphBlockRefUnitRoot) {
                if (!isValid(context.unitRoot)) {
                    fail(
                        std::format("{} names the unit root and this load has no unit root", what));
                }
                return attr::graphRef(context.unitRoot);
            }
            if (token >= kGraphBlockRefExternal) {
                fail(std::format("{} names the reserved graph reference {}", what, token));
            }
            const GraphId graph =
                context.resolveLocal ? context.resolveLocal(token) : kInvalidGraphId;
            if (!isValid(graph)) {
                fail(
                    std::format(
                        "{} names local graph {}, which the unit does not hold",
                        what,
                        token));
            }
            return attr::graphRef(graph);
        }
        case kFactGraphKey: {
            const std::string key = facts.text(std::format("{}'s environment-table key", what));
            if (!context.resolveFunctionName) {
                // A load without a resolver is a trial load that checks the block in a scratch
                // program holding no tables (graph_block.h): the key names no graph the trial can
                // find, and the trial's graphs are never read. The load a hit uses resolves the
                // key and names the graph, refusing a key the target program cannot name.
                return attr::graphRef(kInvalidGraphId);
            }
            const GraphNameTarget target =
                context.resolveFunctionName(camel::core::internSymbol(key));
            if (isValid(target.graph)) {
                return attr::graphRef(target.graph);
            }
            if (isValid(target.number)) {
                return attr::graphRef(target.number);
            }
            fail(
                std::format(
                    "{} names the environment-table key '{}', which the target program does not "
                    "hold",
                    what,
                    key));
        }
        default:
            fail(std::format("{} names graph reference kind {}", what, where));
        }
    }
    case kFactValueTuple: {
        const std::uint32_t count = facts.u32(std::format("{}'s tuple count", what));
        if (count > kCountCeiling) {
            fail(std::format("{}'s tuple has more items than this block format counts", what));
        }
        std::vector<attr::AttrValueId> items;
        items.reserve(count);
        for (std::uint32_t i = 0; i < count; ++i) {
            items.push_back(decodeAttrValue(facts, context, what));
        }
        return attr::tuple(items);
    }
    default:
        fail(std::format("{} has value kind {}", what, kind));
    }
}

attr::AttrSetId decodeDeclarationFacts(Reader &facts, const GraphBlockLoadContext &context) {
    const std::uint32_t count = facts.u32("the declaration fact count");
    if (count > kCountCeiling) {
        fail("the block declares more facts than this format counts");
    }
    std::vector<attr::Attr> attrs;
    attrs.reserve(count);
    for (std::uint32_t i = 0; i < count; ++i) {
        const std::string identity = facts.text("a declaration fact's key identity");
        const std::string shown    = facts.text("a declaration fact's key name");
        if (identity.empty() || shown.empty()) {
            fail("a declaration fact's key has no identity or no name");
        }
        const attr::AttrKey key       = attr::key(identity, shown);
        const attr::AttrValueId value = decodeAttrValue(facts, context, "a declaration fact");
        attrs.push_back(attr::Attr{key, value});
    }
    if (attrs.empty()) {
        return attr::kNoAttrs;
    }
    try {
        return attr::intern(attrs);
    } catch (const std::exception &error) {
        fail(std::format("the declaration facts cannot be read: {}", error.what()));
    }
}

/// One attribute set from the block's set table, interned again in this process: the set's
/// entries are read as key identity, key name and value, the same form a declaration fact has.
attr::AttrSetId decodeAttrSet(Reader &sets, const GraphBlockLoadContext &context) {
    const std::uint32_t count = sets.u32("an attribute set's entry count");
    if (count > kCountCeiling) {
        fail("an attribute set has more entries than this block format counts");
    }
    std::vector<attr::Attr> attrs;
    attrs.reserve(count);
    for (std::uint32_t i = 0; i < count; ++i) {
        const std::string identity = sets.text("an attribute's key identity");
        const std::string shown    = sets.text("an attribute's key name");
        if (identity.empty() || shown.empty()) {
            fail("an attribute's key has no identity or no name");
        }
        const attr::AttrKey key       = attr::key(identity, shown);
        const attr::AttrValueId value = decodeAttrValue(sets, context, "an attribute");
        attrs.push_back(attr::Attr{key, value});
    }
    if (attrs.empty()) {
        return attr::kNoAttrs;
    }
    try {
        return attr::intern(attrs);
    } catch (const std::exception &error) {
        fail(std::format("the attributes cannot be read: {}", error.what()));
    }
}

GraphBlockLoad loadGraphBlockImpl(std::string_view bytes, const GraphBlockLoadContext &context) {
    if (context.program == nullptr) {
        fail("no target program was given");
    }
    if (!isValid(context.id)) {
        fail("no target graph id was given");
    }
    if (context.program->graph(context.id) != nullptr) {
        fail(std::format("the target program already holds graph {}", toText(context.id)));
    }

    TypeTable &types         = TypeTable::instance();
    std::uint32_t blockFlags = 0;
    const auto sections      = splitSections(bytes, blockFlags);
    Reader nodeReader(sections[kNodeSection], "the NODE section");
    const std::uint32_t nodeCount = nodeReader.u32("the node count");
    if (nodeCount == 0 || nodeCount > kCountCeiling) {
        fail("the block's node count is outside this format's range");
    }
    if (sections[kNodeSection].size() !=
        4 + static_cast<std::size_t>(nodeCount) * kNodeRecordBytes) {
        fail("the NODE section does not hold the node records it counts");
    }
    DecodedBlock decoded;
    decoded.flags = blockFlags;
    decoded.nodes.resize(nodeCount);
    std::uint32_t edgeCount        = 0;
    std::uint32_t payloadWordCount = 0;
    std::uint32_t branchCount      = 0;
    for (std::uint32_t i = 0; i < nodeCount; ++i) {
        WireNode &node          = decoded.nodes[i];
        const std::uint8_t kind = nodeReader.u8("a node kind");
        if (!knownKind(static_cast<GCNodeKind>(kind))) {
            fail("the NODE section names a kind this build does not know");
        }
        node.kind        = static_cast<GCNodeKind>(kind);
        node.flags       = nodeReader.u8("a node flags byte");
        node.dataIndex   = std::bit_cast<std::int32_t>(nodeReader.u32("a node data index"));
        node.typeId = typeIdForDecode(context, nodeReader.u32("a node type id"), types, "a node");
        node.normCount   = nodeReader.u16("a node's normal-input count");
        node.withCount   = nodeReader.u16("a node's with-input count");
        node.syncCount   = nodeReader.u16("a node's sync-input count");
        node.orderCount  = nodeReader.u16("a node's order-input count");
        node.chainPrev   = nodeReader.u32("a node's chain predecessor");
        const std::uint32_t total = static_cast<std::uint32_t>(node.normCount) + node.withCount +
                                    node.syncCount + node.orderCount;
        if (total > 0xFFFFu) {
            fail("a node has more inputs than a node can name");
        }
        edgeCount += total;
        if (edgeCount > kCountCeiling) {
            fail("the block has more input entries than this format counts");
        }
        const KindFacts facts = kindFactsOf(node.kind);
        if (facts.body != NodeBody::None) {
            payloadWordCount += roundPayloadBytes(facts.bodyBytes) / sizeof(gc_payload_word_t);
            if (payloadWordCount > kCountCeiling) {
                fail("the block has more payload words than this format counts");
            }
        }
        if (node.kind == GCNodeKind::Pick) {
            ++branchCount;
        }
    }
    nodeReader.expectEnd("the node records");

    Reader inpt(sections[kInputSection], "the INPT section");
    if (inpt.u32("the input count") != edgeCount) {
        fail("the INPT section does not hold the input entries the nodes count");
    }
    decoded.inputs.resize(edgeCount);
    for (std::uint32_t i = 0; i < edgeCount; ++i) {
        decoded.inputs[i] = inpt.u32("an input entry");
        if (decoded.inputs[i] != kInvalidNodeRef && decoded.inputs[i] >= nodeCount) {
            fail("the INPT section names a node outside the graph");
        }
    }
    inpt.expectEnd("the input entries");

    Reader payl(sections[kPayloadSection], "the PAYL section");
    if (payl.u32("the payload word count") != payloadWordCount) {
        fail("the PAYL section does not hold the payload words the nodes count");
    }
    decoded.payloadWords.resize(payloadWordCount);
    for (std::uint32_t i = 0; i < payloadWordCount; ++i) {
        decoded.payloadWords[i] = payl.u64("a payload word");
    }
    payl.expectEnd("the payload words");

    Reader port(sections[kPortSection], "the PORT section");
    auto readPortGroup = [&](std::vector<std::uint32_t> &into, const char *what) {
        const std::uint32_t count = port.u32(what);
        if (count > nodeCount) {
            fail(std::format("the PORT section's {} count is larger than the graph", what));
        }
        into.resize(count);
        for (std::uint32_t i = 0; i < count; ++i) {
            into[i] = port.u32(what);
            if (into[i] == kInvalidNodeRef || into[i] >= nodeCount) {
                fail("a form port is not a node of the graph");
            }
        }
    };
    readPortGroup(decoded.normPorts, "the normal form-port count");
    readPortGroup(decoded.withPorts, "the with form-port count");
    readPortGroup(decoded.closurePorts, "the closure-node count");
    port.expectEnd("the form ports");

    // The ATTR section names the attribute sets the block's nodes and regions use; the node
    // column follows only when the block has one. Each set is read once here and interned again
    // in this process, so nothing in the block names a set by another process's number.
    std::vector<attr::AttrSetId> attrSets;
    attrSets.push_back(attr::kNoAttrs);
    {
        Reader attr(sections[kAttrSection], "the ATTR section");
        const std::uint32_t setCount = attr.u32("the attribute set count");
        if (setCount > kCountCeiling) {
            fail("the block has more attribute sets than this format counts");
        }
        attrSets.reserve(setCount + 1);
        for (std::uint32_t i = 0; i < setCount; ++i) {
            attrSets.push_back(decodeAttrSet(attr, context));
        }
        if ((decoded.flags & kBlockHasAttrs) != 0) {
            if (attr.u32("the attr column count") != nodeCount) {
                fail("the attr column does not hold the node count");
            }
            decoded.attrs.resize(nodeCount);
            for (std::uint32_t i = 0; i < nodeCount; ++i) {
                const std::uint32_t index = attr.u32("a node attr set");
                if (index >= attrSets.size()) {
                    fail(
                        std::format(
                            "node {} names attribute set {}, which is outside the block's table",
                            i,
                            index));
                }
                decoded.attrs[i] = attrSets[index];
            }
        }
        attr.expectEnd("the attribute sets");
    }

    Reader regx(sections[kRegionSection], "the REGX section");
    const std::uint32_t regionCount = regx.u32("the region count");
    if (regionCount > kCountCeiling) {
        fail("the block has more regions than this format counts");
    }
    decoded.regions.resize(regionCount);
    for (std::uint32_t i = 0; i < regionCount; ++i) {
        WireRegion &region           = decoded.regions[i];
        const std::uint8_t kind      = regx.u8("a region kind");
        const std::uint8_t exit      = regx.u8("a region exit kind");
        const std::uint16_t reserved = regx.u16("a region's reserved field");
        if (reserved != 0) {
            fail("a region has a non-zero reserved field");
        }
        // `LoopFilter` is the last kind the region enum adds before the `Dead` sentinel; this
        // bound follows the largest kind the build knows, so a kind added after it moves it too.
        if (kind != static_cast<std::uint8_t>(GCRegionKind::Dead) &&
            kind > static_cast<std::uint8_t>(GCRegionKind::LoopFilter)) {
            fail("the REGX section names a region kind this build does not know");
        }
        if (exit > static_cast<std::uint8_t>(GCRegionExit::Spread)) {
            fail("the REGX section names an exit kind this build does not know");
        }
        region.kind                   = static_cast<GCRegionKind>(kind);
        region.exit                   = static_cast<GCRegionExit>(exit);
        region.parent                 = regx.u32("a region parent");
        region.owner                  = regx.u32("a region owner");
        region.index                  = regx.u32("a region index");
        region.result                 = regx.u32("a region result");
        region.portBegin              = regx.u32("a region port begin");
        region.portCount              = regx.u32("a region port count");
        region.origin                 = regx.u32("a region origin");
        {
            const std::uint32_t attrSet = regx.u32("a region attr set");
            if (attrSet >= attrSets.size()) {
                fail(
                    std::format(
                        "region {} names attribute set {}, which is outside the block's table",
                        i,
                        attrSet));
            }
            region.attrs = attrSets[attrSet];
        }
        region.inlineOf               = regx.u32("a region inline source");
        region.callSite               = regx.u32("a region call site");
        region.inlineName             = regx.u32("a region inline name");
        region.paramsTypeId           = typeIdForDecode(
            context,
            regx.u32("a region parameter type"),
            types,
            "a region's form parameters");
        const std::uint32_t reserved2 = regx.u32("a region's second reserved field");
        if (reserved2 != 0) {
            fail("a region has a non-zero second reserved field");
        }
        if (region.parent >= regionCount) {
            fail("a region names a parent outside the region table");
        }
        for (const auto ref : {region.owner, region.result, region.callSite}) {
            if (ref != kInvalidNodeRef && ref >= nodeCount) {
                fail("a region names a node outside the graph");
            }
        }
        if (region.inlineName >= SymbolTable::instance().size()) {
            fail("a region's inline name is not in the symbol table");
        }
        if (region.paramsTypeId != 0 &&
            types.get(region.paramsTypeId)->code() != TypeCode::Function) {
            fail("a region's form parameters are not an interned function type");
        }
        if (region.portBegin > kCountCeiling || region.portCount > kCountCeiling ||
            region.portBegin + region.portCount > kCountCeiling) {
            fail("a region's form-port range is larger than this format counts");
        }
    }
    regx.expectEnd("the region records");

    Reader rgpt(sections[kRegionPortSection], "the RGPT section");
    const std::uint32_t regionPortCount = rgpt.u32("the region-port count");
    if (regionPortCount > kCountCeiling) {
        fail("the block has more region ports than this format counts");
    }
    decoded.regionPorts.resize(regionPortCount);
    for (std::uint32_t i = 0; i < regionPortCount; ++i) {
        decoded.regionPorts[i] = rgpt.u32("a region port");
        if (decoded.regionPorts[i] == kInvalidNodeRef || decoded.regionPorts[i] >= nodeCount) {
            fail("a region port is not a node of the graph");
        }
    }
    rgpt.expectEnd("the region ports");
    for (const WireRegion &region : decoded.regions) {
        if (region.portBegin + region.portCount > regionPortCount) {
            fail("a region's form ports run past the region-port table");
        }
    }

    Reader refs(sections[kRefSection], "the REFS section");
    const std::uint32_t refCount = refs.u32("the reference count");
    if (refCount > kCountCeiling) {
        fail("the block has more references than this format counts");
    }
    if (context.refs.size() != refCount) {
        fail(
            std::format(
                "the block's reference table has {} entries and the load resolved {}",
                refCount,
                context.refs.size()));
    }
    if (!context.refNames.empty() && context.refNames.size() != refCount) {
        fail(
            std::format(
                "the block's reference table has {} entries and the load named {}",
                refCount,
                context.refNames.size()));
    }
    decoded.refRoles.resize(refCount);
    for (std::uint32_t i = 0; i < refCount; ++i) {
        const std::uint32_t roles = refs.u32("a reference's roles");
        if ((roles & ~kKnownRefRoles) != 0) {
            fail("a block reference has an unknown role");
        }
        decoded.refRoles[i] = roles;
    }
    refs.expectEnd("the reference roles");
    for (size_t i = 0; i < context.refs.size(); ++i) {
        const bool named =
            !context.refNames.empty() && context.refNames[i] != camel::core::kEmptySym;
        if (!named && !isValid(context.refs[i])) {
            fail("the load supplied an invalid graph reference without a name");
        }
        if (named && isValid(context.refs[i])) {
            fail("the load supplied both a graph id and a name for one reference");
        }
    }

    Reader slot(sections[kSlotSection], "the SLOT section");
    const std::uint32_t frameSlotCount = slot.u32("the frame slot count");
    if (frameSlotCount > kCountCeiling) {
        fail("the block has more frame slots than this format counts");
    }
    const bool hasFrame = (decoded.flags & kBlockHasFrame) != 0;
    if (!hasFrame && frameSlotCount != 0) {
        fail("the block has frame slots and no frame flag");
    }
    decoded.frameTypes.resize(frameSlotCount);
    for (std::uint32_t i = 0; i < frameSlotCount; ++i) {
        const TypeId id =
            typeIdForDecode(context, slot.u32("a frame slot type"), types, "a frame slot");
        if (id == 0) {
            fail("a frame slot names no type");
        }
        decoded.frameTypes[i] = types.get(id);
    }
    slot.expectEnd("the frame slots");

    Reader stat(sections[kStaticSection], "the STAT section");
    decoded.staticType                  = nullptr;
    const TypeId staticTypeId           = typeIdForDecode(
        context,
        stat.u32("the static data type id"),
        types,
        "the graph's static data type");
    const std::uint32_t staticSlotCount = stat.u32("the static slot count");
    const bool hasStatic                = (decoded.flags & kBlockHasStaticData) != 0;
    if (!hasStatic && (staticTypeId != 0 || staticSlotCount != 0)) {
        fail("the block has static data and no static-data flag");
    }
    if (hasStatic) {
        if (staticTypeId == 0 || types.get(staticTypeId)->code() != TypeCode::Tuple) {
            fail("the block's static data type is not a tuple type");
        }
        decoded.staticType = static_cast<const TupleType *>(types.get(staticTypeId));
        if (staticSlotCount > decoded.staticType->size()) {
            fail("the block has more static slots than its static data type");
        }
        if (staticSlotCount != 0 &&
            staticSlotCount != static_cast<std::uint32_t>(decoded.staticType->size())) {
            fail("the block's static slots are not the whole static data type");
        }
    } else if (staticTypeId != 0 || staticSlotCount != 0) {
        fail("the block names static data without the flag");
    }
    decoded.staticSlots.clear();
    decoded.staticConstants.clear();
    for (std::uint32_t i = 0; i < staticSlotCount; ++i) {
        const Type *slotType = static_cast<const TupleType *>(decoded.staticType)->typeAt(i);
        decoded.staticConstants.push_back(readStaticConstant(stat, slotType, context, types));
    }
    stat.expectEnd("the static slots");

    auto readNodeColumns =
        [&](std::size_t section, std::vector<std::uint32_t> &into, bool flag, const char *what) {
            if (!flag) {
                if (!sections[section].empty()) {
                    fail(std::format("the block has {} columns without its flag", what));
                }
                return;
            }
            Reader r(sections[section], what);
            if (r.u32("the column count") != nodeCount) {
                fail(std::format("the {} column does not hold the node count", what));
            }
            into.resize(nodeCount);
            for (std::uint32_t i = 0; i < nodeCount; ++i) {
                into[i] = r.u32(what);
                if (std::strcmp(what, "the permission column") == 0 && into[i] > 0xFFFFu) {
                    fail("a node permission is larger than a permission mask");
                }
                if (std::strcmp(what, "the node-region column") == 0 && into[i] != 0 &&
                    into[i] >= regionCount) {
                    fail("a node names a region outside the region table");
                }
            }
            r.expectEnd(what);
        };
    const bool hasPermissions = (decoded.flags & kBlockHasPermissions) != 0;
    const bool hasRegions     = (decoded.flags & kBlockHasRegions) != 0;
    readNodeColumns(
        kPermissionSection,
        decoded.permissions,
        hasPermissions,
        "the permission column");
    readNodeColumns(kNodeRegionSection, decoded.nodeRegions, hasRegions, "the node-region column");

    Reader meta(sections[kMetaSection], "the META section");
    decoded.graphFlags               = meta.u32("the graph flags");
    decoded.typeSpecializationRoot   = meta.u32("the type-specialization root");
    decoded.outerGraph               = meta.u32("the graph owner");
    decoded.funcTypeId               = typeIdForDecode(
        context,
        meta.u32("the function type id"),
        types,
        "the block's function type");
    decoded.closureTypeId = typeIdForDecode(
        context,
        meta.u32("the closure type id"),
        types,
        "the block's closure type");
    decoded.entry                    = meta.u32("the entry node");
    decoded.exit                     = meta.u32("the exit node");
    decoded.output                   = meta.u32("the output node");
    decoded.returned                 = meta.u32("the return node");
    decoded.returnKind               = meta.u32("the return kind");
    // The facts come back as a set interned in this process, from their keys and the content of
    // their values (their number is the writing process's; graph_block.h, "The declaration
    // facts").
    decoded.declarationFacts         = decodeDeclarationFacts(meta, context);
    const std::uint32_t captureCount = meta.u32("the capture count");
    if (captureCount > kCountCeiling) {
        fail("the block captures more names than this format counts");
    }
    decoded.nameComesFromSource = meta.u32("the name provenance") != 0;
    decoded.captures.resize(captureCount);
    for (std::uint32_t i = 0; i < captureCount; ++i) {
        // A captured name is written as text, so it is interned into this process's symbol table
        // under the name the writer used rather than read as an id of the writer's table.
        decoded.captures[i] = camel::core::internSymbol(meta.text("a captured name"));
    }
    decoded.mangledName   = meta.text("the mangled name");
    decoded.name          = meta.text("the graph name");
    decoded.implKernelUri = meta.text("the implementation kernel URI");
    meta.expectEnd("the graph metadata");

    if (decoded.graphFlags & kGraphFlagHasWritings) {
        fail("the graph is not in the executable state");
    }
    if ((decoded.flags & kBlockHasClosure) != 0) {
        if (decoded.closureTypeId == 0 ||
            types.get(decoded.closureTypeId)->code() != TypeCode::Tuple) {
            fail("the block's closure type is not a tuple type");
        }
    } else if (decoded.closureTypeId != 0) {
        fail("the block names a closure type without its flag");
    }
    if (decoded.funcTypeId == 0 || types.get(decoded.funcTypeId)->code() != TypeCode::Function) {
        fail("the block's function type is not a function type");
    }
    if (decoded.returnKind > static_cast<std::uint32_t>(GCReturnKind::LastDataInput)) {
        fail("the block names a return kind this build does not know");
    }
    for (const auto ref : {decoded.entry, decoded.exit, decoded.output, decoded.returned}) {
        if (ref != kInvalidNodeRef && ref >= nodeCount) {
            fail("the block's graph anchors name a node outside the graph");
        }
    }

    const Type *funcType     = types.get(decoded.funcTypeId);
    const FunctionType *func = static_cast<const FunctionType *>(funcType);
    const TupleType *closure =
        (decoded.flags & kBlockHasClosure) != 0
            ? static_cast<const TupleType *>(types.get(decoded.closureTypeId))
            : nullptr;

    const std::uint32_t ownerToken = decoded.outerGraph;
    if (ownerToken == kGraphBlockRefNone) {
        fail("the unit root graph is not loaded by this slice");
    }
    if (ownerToken == kGraphBlockRefExternal) {
        fail("the graph owner is outside the unit, which this format does not load");
    }
    GraphId outerGraph = kInvalidGraphId;
    if (ownerToken == kGraphBlockRefUnitRoot) {
        outerGraph = context.unitRoot;
    } else {
        if (!context.resolveLocal) {
            fail("the graph owner names a local graph and the load has no local resolver");
        }
        outerGraph = context.resolveLocal(ownerToken);
        if (!isValid(outerGraph)) {
            fail("the graph owner names a local graph the unit does not hold");
        }
    }

    auto resolveNonOwner = [&](std::uint32_t token, const char *what) -> GraphId {
        if (token == kGraphBlockRefNone) {
            return kInvalidGraphId;
        }
        if (token == kGraphBlockRefExternal) {
            fail(std::format("{} is outside the unit, which this format does not load", what));
        }
        if (token == kGraphBlockRefUnitRoot) {
            if (!isValid(context.unitRoot)) {
                fail(std::format("{} names the unit root, and this load has no unit root", what));
            }
            return context.unitRoot;
        }
        if (!context.resolveLocal) {
            fail(std::format("{} names a local graph, and the load has no local resolver", what));
        }
        const GraphId resolved = context.resolveLocal(token);
        if (!isValid(resolved)) {
            fail(std::format("{} names a local graph the unit does not hold", what));
        }
        return resolved;
    };

    const GraphId typeSpecializationRoot =
        resolveNonOwner(decoded.typeSpecializationRoot, "the type-specialization root");

    // The unit body's reference table is already in its final order, and the block's role bytes
    // belong to that order. Payload indices therefore stay as they are; a by-name entry has no
    // graph id and keeps its name.
    std::vector<GCGraphRef> runtimeRefs;
    runtimeRefs.reserve(context.refs.size());
    for (std::size_t i = 0; i < context.refs.size(); ++i) {
        const bool named =
            !context.refNames.empty() && context.refNames[i] != camel::core::kEmptySym;
        runtimeRefs.push_back(
            GCGraphRef{
                .id    = named ? kInvalidGraphId : context.refs[i],
                .name  = named ? context.refNames[i] : camel::core::kEmptySym,
                .roles = static_cast<std::uint8_t>(decoded.refRoles[i])});
    }
    std::vector<std::uint32_t> newRefIndex(context.refs.size());
    for (std::size_t i = 0; i < newRefIndex.size(); ++i) {
        newRefIndex[i] = static_cast<std::uint32_t>(i);
    }

    // Build the node records and patch function-reference payloads to the merged table.
    std::vector<GCNode> nodes(static_cast<std::size_t>(nodeCount) + 1);
    std::uint32_t edgeAt    = 0;
    std::uint32_t payloadAt = 0;
    for (std::uint32_t ref = 0; ref < nodeCount; ++ref) {
        const WireNode &wire = decoded.nodes[ref];
        GCNode &node         = nodes[ref];
        node.kind            = wire.kind;
        node.flags           = wire.flags;
        node.dataIndex       = wire.dataIndex;
        node.typeId          = wire.typeId;
        node.inBegin         = edgeAt;
        node.withOff         = wire.normCount;
        node.syncOff         = static_cast<std::uint16_t>(wire.normCount + wire.withCount);
        node.orderOff =
            static_cast<std::uint16_t>(wire.normCount + wire.withCount + wire.syncCount);
        node.setChainPrev(wire.chainPrev);
        if (wire.chainPrev != kInvalidNodeRef) {
            if (wire.kind == GCNodeKind::Gate || wire.chainPrev >= nodeCount) {
                fail("a node records a chain predecessor this block cannot hold");
            }
            const std::uint32_t syncBegin =
                edgeAt + static_cast<std::uint32_t>(wire.normCount) + wire.withCount;
            bool recorded = false;
            for (std::uint32_t at = 0; at < wire.syncCount; ++at) {
                if (decoded.inputs[syncBegin + at] == wire.chainPrev) {
                    recorded = true;
                    break;
                }
            }
            if (!recorded) {
                fail("a node's chain predecessor is not one of its sync predecessors");
            }
        }
        edgeAt += static_cast<std::uint32_t>(wire.normCount) + wire.withCount + wire.syncCount +
                  wire.orderCount;

        const KindFacts facts = kindFactsOf(wire.kind);
        if (facts.body == NodeBody::None) {
            node.payload = kNoPayload;
            continue;
        }
        node.payload            = payloadAt;
        const std::size_t words = roundPayloadBytes(facts.bodyBytes) / sizeof(gc_payload_word_t);
        if (payloadAt + words > decoded.payloadWords.size()) {
            fail("a node's payload runs past the PAYL section");
        }
        if (facts.body == NodeBody::OperBody) {
            if (words != sizeof(GCOperBody) / sizeof(gc_payload_word_t) ||
                decoded.payloadWords[payloadAt] != 0) {
                fail("an operator payload carries a pointer or has the wrong size");
            }
            GCOperBody body{};
            std::memcpy(&body, &decoded.payloadWords[payloadAt], sizeof(GCOperBody));
            if (context.operatorsFromBody) {
                if (body.oper >= context.operatorTable.size()) {
                    fail("an operator node names an operator outside the body's operator table");
                }
                body.oper = context.operatorTable[body.oper];
                std::memcpy(
                    reinterpret_cast<std::byte *>(&decoded.payloadWords[payloadAt]) +
                        offsetof(GCOperBody, oper),
                    &body.oper,
                    sizeof(body.oper));
            }
            if (body.oper >= OperatorTable::instance().size()) {
                fail("an operator node names an operator id outside the operator table");
            }
            if (body.signature != 0) {
                const TypeId signature = typeIdForDecode(
                    context,
                    body.signature,
                    types,
                    "an operator's chosen signature");
                if (types.get(signature)->code() != TypeCode::Function) {
                    fail("an operator's chosen signature is not a function type");
                }
                // The graph reads its payload as C++ values; put the TypeId this process gave the
                // signature back where the block stored the body's local index.
                std::memcpy(
                    reinterpret_cast<std::byte *>(&decoded.payloadWords[payloadAt]) +
                        offsetof(GCOperBody, signature),
                    &signature,
                    sizeof(signature));
            }
        } else if (facts.body == NodeBody::FuncRef) {
            if (words != 1) {
                fail("a function-reference payload has the wrong size");
            }
            std::uint32_t oldIndex = kNoLoopGraph;
            std::memcpy(&oldIndex, &decoded.payloadWords[payloadAt], sizeof(GCFuncRef));
            if (oldIndex != kNoLoopGraph) {
                if (oldIndex >= newRefIndex.size()) {
                    fail("a function-reference payload names a reference outside the table");
                }
                const std::uint32_t replacement = newRefIndex[oldIndex];
                if (replacement == kInvalidNodeRef) {
                    fail("a function-reference payload names a reference with no role");
                }
                std::memcpy(&decoded.payloadWords[payloadAt], &replacement, sizeof(GCFuncRef));
                std::memset(
                    reinterpret_cast<std::byte *>(&decoded.payloadWords[payloadAt]) +
                        sizeof(GCFuncRef),
                    0,
                    sizeof(gc_payload_word_t) - sizeof(GCFuncRef));
            }
        }
        payloadAt += static_cast<std::uint32_t>(words);
    }
    if (payloadAt != decoded.payloadWords.size()) {
        fail("the PAYL section holds words no node claims");
    }
    nodes[nodeCount].inBegin = edgeAt;

    if (edgeAt != edgeCount) {
        fail("the node input runs do not hold the graph's input table");
    }

    // The unit body's origin indices become this process's origin ids here. A block itself carries
    // no node origins, and the region origin bytes it was written with are handles of the process
    // that wrote it; a body load replaces both. The arrays must match the block's shape, so a body
    // whose origin maps and graph disagree is refused before anything is bound.
    std::vector<std::uint32_t> nodeOriginValues;
    std::vector<std::uint32_t> regionOriginValues;
    if (context.originsFromBody) {
        if (context.nodeOrigins.size() != nodeCount) {
            fail(
                "the unit body has " + std::to_string(context.nodeOrigins.size()) +
                " node origin(s) and the block has " + std::to_string(nodeCount) + " node(s)");
        }
        if (context.regionOrigins.size() != regionCount) {
            fail(
                "the unit body has " + std::to_string(context.regionOrigins.size()) +
                " region origin(s) and the block has " + std::to_string(regionCount) +
                " region(s)");
        }
        nodeOriginValues.resize(nodeCount);
        for (std::uint32_t i = 0; i < nodeCount; ++i) {
            const std::uint32_t local = context.nodeOrigins[i];
            if (local == 0) {
                nodeOriginValues[i] = 0;
                continue;
            }
            if (local >= context.originIds.size() || context.originIds[local] == 0) {
                fail(
                    "node " + std::to_string(i) + " names unit-body origin " +
                    std::to_string(local) + ", which has no id in this process");
            }
            nodeOriginValues[i] = context.originIds[local];
        }
        regionOriginValues.resize(regionCount);
        for (std::uint32_t i = 0; i < regionCount; ++i) {
            const std::uint32_t local = context.regionOrigins[i];
            if (local == 0) {
                regionOriginValues[i] = 0;
                continue;
            }
            if (local >= context.originIds.size() || context.originIds[local] == 0) {
                fail(
                    "region " + std::to_string(i) + " names unit-body origin " +
                    std::to_string(local) + ", which has no id in this process");
            }
            regionOriginValues[i] = context.originIds[local];
        }
    }

    // Build the region records now that owner/local references resolve.
    std::vector<GCRegion> regionTable(regionCount);
    for (std::uint32_t i = 0; i < regionCount; ++i) {
        const WireRegion &wire = decoded.regions[i];
        GCRegion &region       = regionTable[i];
        region.kind            = wire.kind;
        region.exit            = wire.exit;
        region.reserved1       = 0;
        region.parent          = wire.parent;
        region.owner           = wire.owner;
        region.index           = wire.index;
        region.result          = wire.result;
        region.portBegin       = wire.portBegin;
        region.portCount       = wire.portCount;
        region.origin          = context.originsFromBody ? regionOriginValues[i] : wire.origin;
        region.attrs           = wire.attrs;
        region.inlineOf        = resolveNonOwner(wire.inlineOf, "an inline region's source");
        region.callSite        = wire.callSite;
        region.inlineName      = wire.inlineName;
        region.params = wire.paramsTypeId == 0
                            ? nullptr
                            : static_cast<const FunctionType *>(types.get(wire.paramsTypeId));
    }

    std::vector<Type *> frameTypes;
    frameTypes.reserve(decoded.frameTypes.size());
    for (Type *type : decoded.frameTypes) {
        frameTypes.push_back(type);
    }
    // The block keeps the value slots and the branches, not the collection-array slots: those
    // follow the branch slots, and each collecting loop's form says how many it has and its value
    // type says which arrays they are (`FrameTail`).
    std::vector<Type *> collectionFrameSlots;
    if ((decoded.flags & kBlockHasFrame) != 0) {
        for (gc_node_ref_t ref = 0; ref < nodeCount; ++ref) {
            const GCNode &node = nodes[ref];
            if (node.kind != GCNodeKind::Loop) {
                continue;
            }
            GCLoopRef loop{};
            std::memcpy(&loop, &decoded.payloadWords[node.payload], sizeof(GCLoopRef));
            if (loop.collectionCount == 0) {
                continue;
            }
            const Type *value = types.get(node.typeId);
            if (!loopValueHoldsCollectionSlots(value, loop.collectionCount)) {
                continue; // a loop whose value is not the tuple that holds its collection arrays
            }
            const auto *components  = static_cast<const TupleType *>(value);
            const size_t stateCount = components->size() - loop.collectionCount;
            for (size_t c = 0; c < loop.collectionCount; ++c) {
                collectionFrameSlots.push_back(components->typeAt(stateCount + c));
            }
        }
    }
    FrameSlotTypes frameSlots;
    if ((decoded.flags & kBlockHasFrame) != 0) {
        frameSlots.emplace(std::span<Type *const>(frameTypes.data(), frameTypes.size()));
    }

    GCGraphPayloadShape shape;
    shape.nodeCount        = nodeCount;
    shape.edgeCount        = edgeCount;
    shape.payloadWordCount = static_cast<std::uint32_t>(decoded.payloadWords.size());
    shape.normPortCount    = static_cast<std::uint32_t>(decoded.normPorts.size());
    shape.withPortCount    = static_cast<std::uint32_t>(decoded.withPorts.size());
    shape.closureCount     = static_cast<std::uint32_t>(decoded.closurePorts.size());
    shape.permissions      = (decoded.flags & kBlockHasPermissions) != 0;
    shape.attrs            = (decoded.flags & kBlockHasAttrs) != 0;
    shape.regions          = (decoded.flags & kBlockHasRegions) != 0;
    shape.regionCount      = regionCount;
    shape.regionPortCount  = regionPortCount;
    shape.writingCount     = 0;
    shape.orderEdgeCount   = 0;
    shape.syncEdgeCount    = 0;
    for (const WireNode &node : decoded.nodes) {
        shape.syncEdgeCount += node.syncCount;
        shape.orderEdgeCount += node.orderCount;
    }
    shape.branchCount = branchCount;
    shape.base        = nullptr;

    // A function value names a graph the target program has to hold already: a constant whose
    // target is not bound yet stops the load here, before anything is created, so the caller can
    // load the same block again once more graphs are bound (the block is still fully checked).
    bool targetNotBoundYet = false;
    for (const WireConstant &constant : decoded.staticConstants) {
        targetNotBoundYet = targetNotBoundYet || staticConstantTargetNotBound(constant);
    }
    if (targetNotBoundYet) {
        GraphBlockLoad answer;
        answer.deferred = true;
        answer.detail   = "a function constant names a graph the target program does not hold yet";
        return answer;
    }

    if (context.preflightOnly) {
        GraphBlockLoad answer;
        answer.loaded = true;
        return answer;
    }

    // The objects of the static area are made here, after a preflight load has answered, so a
    // block that is only being tried leaves nothing behind. Each top-level slot keeps the one count
    // its rebuild gave it: the graph's pool is that slot's holder (`poolOwnsStaticCounts` below).
    // A load into a program with no tables yet leaves a slot that holds a function value empty and
    // records how to make it once the program has its tables: a function value is born carrying
    // the table of the graph that holds it, and the tables are built after the bodies are loaded.
    bool holdsObjectConstants = false;
    std::vector<GraphBlockDeferredFunctionValue> deferredPending;
    auto graphSlot = std::make_shared<GCGraph *>(nullptr);
    if (!decoded.staticConstants.empty()) {
        decoded.staticSlots.assign(decoded.staticConstants.size(), NullSlot);
        for (std::size_t i = 0; i < decoded.staticConstants.size(); ++i) {
            const Type *slotType = decoded.staticType->typeAt(i);
            holdsObjectConstants =
                holdsObjectConstants || staticConstantIsObject(decoded.staticConstants[i]);
            if (staticConstantHasFunction(decoded.staticConstants[i]) &&
                (context.functionTable == nullptr ||
                 staticConstantHasPendingName(decoded.staticConstants[i]))) {
                GraphBlockDeferredFunctionValue pending;
                pending.slot  = static_cast<std::uint32_t>(i);
                auto constant = std::make_shared<WireConstant>(decoded.staticConstants[i]);
                auto refs     = std::make_shared<std::vector<GraphId>>(
                    context.refs.begin(),
                    context.refs.end());
                auto names = std::make_shared<std::vector<camel::core::SymId>>(
                    context.refNames.begin(),
                    context.refNames.end());
                auto resolveName = context.resolveFunctionName;
                Program *program = context.program;
                pending.fill =
                    [program, constant, slotType, refs, names, resolveName, i, graphSlot](
                        const EnvTable *fallback,
                        std::string &detail) -> bool {
                    try {
                        GraphBlockLoadContext fc;
                        fc.program = program;
                        fc.refs    = std::span<const GraphId>(refs->data(), refs->size());
                        fc.refNames =
                            std::span<const camel::core::SymId>(names->data(), names->size());
                        fc.resolveFunctionName = resolveName;
                        fc.functionTable       = fallback;
                        const slot_t value = buildStaticConstant(*constant, slotType, fc, fallback);
                        GCGraph *graph     = *graphSlot;
                        if (graph == nullptr || graph->staticArea() == nullptr) {
                            detail = "the deferred function value's graph is no longer held";
                            return false;
                        }
                        // The value was just made with its creator's one count; the slot hands that
                        // count to the graph's pool, which gives it back when the graph goes.
                        GCGraphBuildAccess::setStaticSlot(
                            graph,
                            static_cast<std::size_t>(i),
                            value);
                        return true;
                    } catch (const BlockError &error) {
                        detail = error.detail;
                        return false;
                    } catch (const std::exception &error) {
                        detail = error.what();
                        return false;
                    }
                };
                deferredPending.push_back(std::move(pending));
                continue;
            }
            decoded.staticSlots[i] = buildStaticConstant(
                decoded.staticConstants[i],
                slotType,
                context,
                context.functionTable);
        }
    }

    GCGraphDebugRecord *debug =
        createGraphDebugRecord(decoded.mangledName, decoded.name, decoded.nameComesFromSource);
    debug->captureNames     = decoded.captures;
    debug->implKernelUri    = decoded.implKernelUri;
    debug->declarationFacts = decoded.declarationFacts;
    // The graphs this one holds by value are the reference entries with no role. Their list is
    // cold, and this is the one place a loaded block can rebuild it from what it encoded.
    for (size_t i = 0; i < runtimeRefs.size() && i < decoded.refRoles.size(); ++i) {
        if (decoded.refRoles[i] == 0 && isValid(runtimeRefs[i].id)) {
            debug->subGraphs.push_back(runtimeRefs[i].id);
        }
    }

    const GCGraphDerivation derivation{
        typeSpecializationRoot,
        static_cast<std::uint8_t>(decoded.graphFlags)};
    GCGraph *graph = GCGraphBuildAccess::create(
        context.id,
        derivation,
        debug,
        const_cast<FunctionType *>(func),
        frameSlots,
        collectionFrameSlots,
        const_cast<TupleType *>(decoded.staticType),
        const_cast<TupleType *>(closure),
        outerGraph,
        runtimeRefs,
        shape,
        [&](GCGraphPayloadArena &arena) {
            std::memcpy(
                arena.nodes,
                nodes.data(),
                (static_cast<std::size_t>(nodeCount) + 1) * sizeof(GCNode));
            for (std::uint32_t i = 0; i < nodeCount; ++i) {
                arena.origins[i] = context.originsFromBody ? nodeOriginValues[i] : 0;
            }
            if (shape.permissions) {
                for (std::uint32_t i = 0; i < nodeCount; ++i) {
                    arena.permissions[i] =
                        static_cast<camel::core::sem::PermissionMask>(decoded.permissions[i]);
                }
            }
            if (shape.attrs) {
                std::memcpy(
                    arena.attrs,
                    decoded.attrs.data(),
                    static_cast<std::size_t>(nodeCount) * sizeof(std::uint32_t));
            }
            if (shape.regions) {
                std::memcpy(
                    arena.regions,
                    decoded.nodeRegions.data(),
                    static_cast<std::size_t>(nodeCount) * sizeof(std::uint32_t));
            }
            if (shape.regionCount != 0) {
                std::memcpy(
                    arena.regionTable,
                    regionTable.data(),
                    regionTable.size() * sizeof(GCRegion));
            }
            if (shape.regionPortCount != 0) {
                std::memcpy(
                    arena.regionPorts,
                    decoded.regionPorts.data(),
                    decoded.regionPorts.size() * sizeof(gc_node_ref_t));
            }
            if (shape.edgeCount != 0) {
                std::memcpy(
                    arena.inputs,
                    decoded.inputs.data(),
                    decoded.inputs.size() * sizeof(gc_node_ref_t));
            }
            if (shape.payloadWordCount != 0) {
                std::memcpy(
                    arena.payload,
                    decoded.payloadWords.data(),
                    decoded.payloadWords.size() * sizeof(gc_payload_word_t));
            }
            if (shape.normPortCount != 0) {
                std::memcpy(
                    arena.normPorts,
                    decoded.normPorts.data(),
                    decoded.normPorts.size() * sizeof(gc_node_ref_t));
            }
            if (shape.withPortCount != 0) {
                std::memcpy(
                    arena.withPorts,
                    decoded.withPorts.data(),
                    decoded.withPorts.size() * sizeof(gc_node_ref_t));
            }
            if (shape.closureCount != 0) {
                std::memcpy(
                    arena.closure,
                    decoded.closurePorts.data(),
                    decoded.closurePorts.size() * sizeof(gc_node_ref_t));
            }
            arena.entryNode        = decoded.entry;
            arena.exitNode         = decoded.exit;
            arena.outputNode       = decoded.output;
            arena.returnNode       = decoded.returned;
            arena.returnKind       = static_cast<GCReturnKind>(decoded.returnKind);
            arena.nodeCount        = shape.nodeCount;
            arena.edgeCount        = shape.edgeCount;
            arena.payloadWordCount = shape.payloadWordCount;
            arena.normPortCount    = shape.normPortCount;
            arena.withPortCount    = shape.withPortCount;
            arena.closureCount     = shape.closureCount;
            arena.orderEdgeCount   = shape.orderEdgeCount;
            arena.syncEdgeCount    = shape.syncEdgeCount;
            arena.writingCount     = 0;
        },
        decoded.staticSlots,
        [&context](GraphId target) -> GCGraph * {
            return context.program != nullptr ? context.program->graph(target) : nullptr;
        });

    if (holdsObjectConstants) {
        // The slot's rebuild gave the top-level object one count and nothing else holds it: the
        // graph's pool is its holder, so the pool gives that count back when the graph goes
        // (GCGraph::~GCGraph).
        GCGraphBuildAccess::poolOwnsStaticCounts(graph);
    }
    *graphSlot = graph;
    for (GraphBlockDeferredFunctionValue &pending : deferredPending) {
        pending.graph = graph;
    }

    context.program->bind(context.id, graph);

    GraphBlockLoad answer;
    answer.loaded = true;
    answer.graph  = graph;
    answer.deferredFunctionValues = std::move(deferredPending);
    return answer;
}

} // namespace

GraphBlockEncoding encodeGraphBlock(const GCGraph &graph, const GraphBlockEncodeContext &context) {
    try {
        return encodeGraphBlockImpl(graph, context);
    } catch (const BlockError &error) {
        GraphBlockEncoding answer;
        answer.detail = error.detail;
        return answer;
    }
}

GraphBlockLoad loadGraphBlock(std::string_view block, const GraphBlockLoadContext &context) {
    try {
        return loadGraphBlockImpl(block, context);
    } catch (const BlockError &error) {
        GraphBlockLoad answer;
        answer.detail = error.detail;
        return answer;
    }
}

std::string fillGraphBlockFunctionValues(
    const Program &program, std::span<const GraphBlockDeferredFunctionValue> values,
    const EnvTable *fallback) {
    const EnvTable *rootFallback = fallback != nullptr ? fallback : program.rootTable();
    std::vector<GCGraph *> touched;
    for (const GraphBlockDeferredFunctionValue &value : values) {
        const EnvTable *table = rootFallback;
        if (value.graph != nullptr) {
            if (const EnvTable *held = program.enclosingTable(value.graph); held != nullptr) {
                table = held;
            }
        }
        std::string detail;
        if (!value.fill || !value.fill(table, detail)) {
            return detail.empty() ? std::string("a deferred function value could not be made")
                                  : detail;
        }
        if (value.graph != nullptr &&
            std::find(touched.begin(), touched.end(), value.graph) == touched.end()) {
            touched.push_back(value.graph);
        }
    }
    // A slot filled after the load was validated adds a graph reference the load's check could
    // not read yet: the call check runs again over the graphs a value was filled in.
    for (GCGraph *graph : touched) {
        try {
            validateRuntimeGraphCalls(program, graph);
        } catch (const std::exception &error) {
            return error.what();
        }
    }
    return {};
}

} // namespace camel::runtime