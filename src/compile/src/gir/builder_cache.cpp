// Copyright (c) the OpenCML Organization
// SPDX-License-Identifier: MIT

/*
 * The module cache at the graph builder: the one place a unit is compiled asks whether the unit
 * beside its source can be taken instead, and the encoder's caller writes the units that were
 * compiled from source once the runtime graphs exist.
 *
 * A unit is taken only when this slice can carry its graphs: its declared function graphs, in
 * declaration order, and the graphs of the generic instances the unit built that the program
 * holds, each under its instance key. An instance the build made only to answer a guard is folded
 * into the answer and is not a graph of the program, so no body carries it. A graph of any other
 * kind (an operator graph made while building, a function value or an object constant) is not in
 * the body, and no call may name a graph outside the unit's declared graphs and its instance
 * graphs (the writer refuses a callee that is not one of them). A unit's top-level values are not
 * in the body either: a hit builds them from their declarations
 * while the function graphs come from the body, and the capture names the body recorded for those
 * graphs are restored to the captures their callers pass. An instance graph is placed on the
 * number the program's instance table gives its instance: an instance another unit already built
 * or loaded is shared, not copied, and one no other unit has is registered under the body's key.
 * The units that pass are the units the cache slice owns; the others are compiled from source and
 * the cache row says which of those facts stopped a body.
 */

#include "builder.h"

#include "builder_helpers.h"
#include "builder_support.h"
#include "camel/compile/gir/encode.h"
#include "camel/compile/gir/reachable.h"

#include "camel/compile/cache/unit_body.h"
#include "camel/compile/cache/unit_body_load.h"
#include "camel/compile/cache/unit_cache.h"
#include "camel/compile/cache/unit_interface.h"
#include "camel/compile/cache/unit_link.h"
#include "camel/compile/cache/unit_origins.h"
#include "camel/compile/gct/tree.h"
#include "camel/compile/gir/static_function.h"
#include "camel/compile/rule_match_table.h"
#include "camel/core/context/context.h"
#include "camel/core/data/composite/array.h"
#include "camel/core/data/composite/struct.h"
#include "camel/core/data/primary.h"
#include "camel/core/error/diagnostics.h"
#include "camel/core/error/diagnostics/messages/semantic.h"
#include "camel/core/module/userdef.h"
#include "camel/core/operator_names.h"
#include "camel/core/operator_table.h"
#include "camel/core/rtdata/func.h"
#include "camel/core/rtdata/string.h"
#include "camel/core/rule_index.h"
#include "camel/core/source/manager.h"
#include "camel/core/symbol.h"
#include "camel/core/tag_param_type.h"
#include "camel/core/tags.h"
#include "camel/core/type/composite/array.h"
#include "camel/core/type/composite/func.h"
#include "camel/core/type/composite/struct.h"
#include "camel/core/type/enum.h"
#include "camel/core/type/intern.h"
#include "camel/core/type/native.h"
#include "camel/core/type/stable.h"
#include "camel/core/type/text.h"
#include "camel/core/type/typevar.h"
#include "camel/graph/graph_view.h"
#include "camel/parse/ast/builder.h"
#include "camel/parse/ast/resource_modifiers.h"
#include "camel/parse/syntax/lexer.h"
#include "camel/parse/syntax/parser.h"
#include "camel/parse/syntax/report.h"
#include "camel/utils/env.h"
#include "camel/utils/path.h"
#include "camel/utils/phase_timer.h"
#include "core/module/entity_internal.h"
#include "src/compile/src/gct/builder.h"
#include <cstdio>
namespace camel::compile::gct {
/// The namespace an import of the module at `path` binds when it writes no `as`: the GCT
/// builder derives it from the path and the read before the source is parsed replays that rule.
Reference defaultImportNamespace(const std::string &path);
} // namespace camel::compile::gct

#include "camel/core/error/diagnostics/messages/internal.h"
#include "camel/runtime/env_table.h"
#include "camel/runtime/graph.h"
#include "camel/runtime/graph_block.h"
#include "camel/runtime/program.h"
#include "camel/runtime/program_env_tables.h"
#include "camel/utils/log.h"
#include "camel/utils/path.h"
#include "camel/utils/sha256.h"

#include <algorithm>
#include <cstdint>
#include <cstring>
#include <filesystem>
#include <format>
#include <fstream>
#include <functional>
#include <iterator>
#include <limits>
#include <optional>
#include <set>
#include <span>
#include <stdexcept>
#include <string>
#include <unordered_map>
#include <unordered_set>
#include <vector>

namespace camel::compile::gir {

/// One unit a unit's imports reach: its module's name and source path, and the fingerprints
/// of the interface and of the arrangement facts its program entry holds.
struct ImportClosureRow {
    std::string name;
    std::string path;
    std::string interfaceKey;
    std::string arrangementKey;
};

namespace {

std::uint32_t graphNumber(const camel::runtime::GraphId id) {
    return static_cast<std::uint32_t>(camel::runtime::toValue(id));
}

/// What a cache refusal calls one graph: the name a reader knows it by, and the number the source
/// gave an unnamed graph. A graph the program does not hold is named as what it is.
std::string graphLabelOf(const camel::runtime::GCGraph *graph) {
    if (graph == nullptr) {
        return "a graph the program does not hold";
    }
    return graph->name().empty() ? "graph " + std::to_string(graphNumber(graph->id()))
                                 : "graph '" + graph->name() + "'";
}

/// One graph of a unit body in unit-local order, as the body reader numbers it
/// (`camel::compile::cache::UnitBodyFlatGraph`): the top-level graphs (declared, then instance),
/// then the nested graphs in pre-order.
using BodyFlatGraph = camel::compile::cache::UnitBodyFlatGraph;

/// The body's graphs in that order. A body too deeply nested for the shared order was refused
/// before it reached here and has no graph in it.
void flattenUnitBodyGraphs(
    const camel::compile::cache::UnitBody &body, std::vector<BodyFlatGraph> &flat) {
    std::string detail;
    if (!camel::compile::cache::flatGraphsOf(body, flat, detail)) {
        flat.clear();
    }
}

/// How many graphs a body carries, the nested graphs included: the count of its unit-local order.
std::size_t unitBodyFlatGraphCount(const camel::compile::cache::UnitBody &body) {
    std::vector<BodyFlatGraph> flat;
    flattenUnitBodyGraphs(body, flat);
    return flat.size();
}

/// Counts a cache read that did not declare a unit from its record, by the stage the read
/// stopped at and the reason it gives. The counters stand beside `cache.claims.decoded` in the
/// `--time-phases` report, so a unit that falls back to its rows or its source is counted, with
/// why.
void noteCacheMiss(std::string_view stage, std::string_view reason) {
    camel::utils::phase::count(
        std::string("cache.miss.") + std::string(stage) + "." + std::string(reason),
        1);
}

/// The stage a `cache.source.<why>` counter names for a read outcome: `keymismatch` when a key
/// refused the container, `badrecord` when the record's own facts do not read back, `unreadable`
/// when the container could not be read or is not one this build reads, and empty when no
/// container was there at all (the ordinary first compile, the entry module, a module the cache
/// was not asked about). Empty records nothing: a unit whose declaration comes from its source
/// because the cache was never asked is not a fallback.
std::string_view sourceWhyOf(camel::compile::cache::UnitCacheOutcome outcome) {
    switch (outcome) {
    case camel::compile::cache::UnitCacheOutcome::KeyMismatch:
        return "keymismatch";
    case camel::compile::cache::UnitCacheOutcome::BadRecord:
        return "badrecord";
    case camel::compile::cache::UnitCacheOutcome::Unreadable:
    case camel::compile::cache::UnitCacheOutcome::BadMagic:
    case camel::compile::cache::UnitCacheOutcome::BadVersion:
    case camel::compile::cache::UnitCacheOutcome::KeyUnavailable:
        return "unreadable";
    default:
        return {};
    }
}

/// The body-derived facts an importer's key carries for a unit it calls: whether each declared
/// function graph can be arranged freely, where its result comes from, what it allocates and
/// whether it reaches an atomic region. The effects record carries those facts after a hit has
/// restored the body's signatures; the imports fingerprint includes them so a caller whose graph
/// depends on an answer cannot take a key built under another answer.
std::string
arrangementFingerprintOf(const std::vector<camel::compile::cache::UnitGraphEffect> &effects) {
    std::vector<const camel::compile::cache::UnitGraphEffect *> ordered;
    ordered.reserve(effects.size());
    for (const camel::compile::cache::UnitGraphEffect &effect : effects) {
        ordered.push_back(&effect);
    }
    std::sort(ordered.begin(), ordered.end(), [](const auto *a, const auto *b) {
        return a->localId < b->localId;
    });
    std::string text;
    text += std::to_string(ordered.size());
    text += ';';
    for (const camel::compile::cache::UnitGraphEffect *effect : ordered) {
        text += std::to_string(effect->localId);
        text += ':';
        text += effect->freelyArranged ? '1' : '0';
        text += ':';
        text += std::to_string(effect->result.size());
        text += ':';
        text += effect->result;
        text += ':';
        text += std::to_string(effect->allocates.size());
        text += ':';
        text += effect->allocates;
        text += ':';
        text += effect->reachesAtomic ? '1' : '0';
        text += ';';
    }
    return "arrange:sha256:" + camel::utils::sha256Hex(text);
}

/// The post-body exit type as a mangle, or empty when the signature has none. The cached body's
/// interface keeps the signature and the record keeps this when the body moved the exit type; a
/// hit finds the type by the same mangle in the process's type table.
std::string exitMangleOf(const camel::core::type::FunctionType *type) {
    if (type == nullptr || !type->hasExitType()) {
        return {};
    }
    return type->exitType()->mangle();
}

/// The fields of a generic instance's key. The key is the instance table's own spelling
/// (`typecheck/generics.h#encodeInstanceKey`): its length-prefixed fields name the template's
/// module, its qualified name, signature and overload, then the type and const arguments. A cached
/// instance graph carries the same key, and the load reads these fields back to register the
/// instance under the key it answers to and to give its manifest row the template it came from.
struct InstanceKeyFields {
    std::string moduleIdentity;
    std::string templateQualifiedName;
    std::string templateSignature;
    std::string templateOverload;
    std::vector<std::string> typeArgs;
    std::vector<std::string> constArgs;
    std::vector<std::string> expandedArgs;
    std::string declarationIdentity;
    std::string enclosingInstance;
};

bool readInstanceKeyField(std::string_view text, std::size_t &at, std::string &out) {
    const std::size_t colon = text.find(':', at);
    if (colon == std::string_view::npos || colon == at || colon - at > 9) {
        return false;
    }
    std::size_t length = 0;
    for (std::size_t i = at; i < colon; ++i) {
        const char digit = text[i];
        if (digit < '0' || digit > '9') {
            return false;
        }
        length = length * 10 + static_cast<std::size_t>(digit - '0');
    }
    at = colon + 1;
    if (length > text.size() - at) {
        return false;
    }
    out.assign(text.substr(at, length));
    at += length;
    return true;
}

bool readInstanceKeyList(
    std::string_view text, std::size_t &at, std::vector<std::string> &out, std::size_t ceiling) {
    std::string digits;
    if (!readInstanceKeyField(text, at, digits) || digits.empty() || digits.size() > 6) {
        return false;
    }
    std::size_t count = 0;
    for (const char digit : digits) {
        if (digit < '0' || digit > '9') {
            return false;
        }
        count = count * 10 + static_cast<std::size_t>(digit - '0');
    }
    if (count > ceiling) {
        return false;
    }
    out.clear();
    out.reserve(count);
    for (std::size_t i = 0; i < count; ++i) {
        std::string value;
        if (!readInstanceKeyField(text, at, value)) {
            return false;
        }
        out.push_back(std::move(value));
    }
    return true;
}

/// Reads one reading of the key's tail: the two optional parts (`expandedArgs` and the identity
/// pair) are present only in a rest expansion or in an instance of a template written inside a
/// body, and no field says which parts follow. Each reading is therefore read to the end and kept
/// only when writing its fields again gives the text back, so the one reading that is the writer's
/// is the one taken. `expanded` and `identity` say which parts this reading expects.
bool parseInstanceKeyAs(
    std::string_view text, InstanceKeyFields &fields, bool expanded, bool identity) {
    std::size_t at = 0;
    if (!readInstanceKeyField(text, at, fields.moduleIdentity) ||
        !readInstanceKeyField(text, at, fields.templateQualifiedName) ||
        !readInstanceKeyField(text, at, fields.templateSignature) ||
        !readInstanceKeyField(text, at, fields.templateOverload) ||
        !readInstanceKeyList(text, at, fields.typeArgs, 1024) ||
        !readInstanceKeyList(text, at, fields.constArgs, 1024)) {
        return false;
    }
    fields.expandedArgs.clear();
    fields.declarationIdentity.clear();
    fields.enclosingInstance.clear();
    if (expanded && !readInstanceKeyList(text, at, fields.expandedArgs, 1024)) {
        return false;
    }
    if (identity && (!readInstanceKeyField(text, at, fields.declarationIdentity) ||
                     fields.declarationIdentity.empty() ||
                     !readInstanceKeyField(text, at, fields.enclosingInstance))) {
        return false;
    }
    std::string kind;
    if (!readInstanceKeyField(text, at, kind) || kind != "instance" || at != text.size()) {
        return false;
    }
    return camel::compile::typecheck::encodeInstanceKey(
               fields.moduleIdentity,
               fields.templateQualifiedName,
               fields.templateSignature,
               fields.templateOverload,
               fields.typeArgs,
               fields.constArgs,
               fields.declarationIdentity,
               fields.enclosingInstance,
               fields.expandedArgs) == text;
}

bool parseInstanceKey(std::string_view text, InstanceKeyFields &fields) {
    InstanceKeyFields attempt;
    if (parseInstanceKeyAs(text, attempt, true, true)) {
        fields = std::move(attempt);
        return true;
    }
    if (parseInstanceKeyAs(text, attempt, false, true)) {
        fields = std::move(attempt);
        return true;
    }
    if (parseInstanceKeyAs(text, attempt, true, false)) {
        fields = std::move(attempt);
        return true;
    }
    if (parseInstanceKeyAs(text, attempt, false, false)) {
        fields = std::move(attempt);
        return true;
    }
    return false;
}

/// A nested graph of a body is one of the unit's own, written inside one of its top-level graphs;
/// the manifest rows name only the top-level graphs, so the table such a graph reads its names in
/// is recorded here, at the number the loaded graph took in `program`. A top-level graph is a
/// declared graph of `unitKey`'s module or an instance (whose nested graphs read names in the
/// template's module table). `graphs` is the load's flat list: top-level graphs first, then the
/// nested graphs in pre-order; a nested graph the load skipped (under an instance the program
/// already holds) has a null entry and records nothing.
void recordNestedGraphTables(
    camel::runtime::Program &program, const camel::compile::cache::UnitBody &body,
    const std::string &unitKey, const std::vector<camel::runtime::GCGraph *> &graphs) {
    const std::size_t topCount = body.graphs.size();
    if (graphs.size() <= topCount) {
        return;
    }
    std::vector<std::size_t> topOfFlat;
    topOfFlat.reserve(graphs.size());
    for (std::size_t i = 0; i < topCount; ++i) {
        topOfFlat.push_back(i);
    }
    std::function<void(const camel::compile::cache::UnitBodyGraph &, std::size_t)> addNested =
        [&](const camel::compile::cache::UnitBodyGraph &owner, std::size_t top) {
            for (const camel::compile::cache::UnitBodyGraph &child : owner.nested) {
                topOfFlat.push_back(top);
                addNested(child, top);
            }
        };
    for (std::size_t i = 0; i < topCount; ++i) {
        addNested(body.graphs[i], i);
    }
    if (topOfFlat.size() != graphs.size()) {
        return;
    }
    std::vector<std::string> topModules(topCount);
    for (std::size_t i = 0; i < topCount; ++i) {
        if (body.graphs[i].segment == 1) {
            InstanceKeyFields fields;
            if (parseInstanceKey(body.graphs[i].instanceKey, fields)) {
                topModules[i] = fields.moduleIdentity;
            }
        } else {
            topModules[i] = unitKey;
        }
    }
    for (std::size_t flat = topCount; flat < graphs.size(); ++flat) {
        camel::runtime::GCGraph *graph = graphs[flat];
        if (graph == nullptr) {
            continue;
        }
        const std::string &module = topModules[topOfFlat[flat]];
        if (!module.empty()) {
            camel::runtime::ProgramEnvTables(program).recordGraphTableModule(graph->id(), module);
        }
    }
}

/// One declared graph's post-body state, decoded and checked against the declaration before
/// anything is applied to the graph.
struct PreparedGraphEffect {
    DraftGraphBuilder *graph = nullptr;
    camel::core::sem::ResourceSignature resources;
    bool setExit                      = false;
    bool freelyArranged               = false;
    camel::core::type::Type *exitType = nullptr;
    /// Where the graph's result comes from, what it allocates and whether it reaches an atomic
    /// region, read from the record: the body facts a caller reads before the hit's body is
    /// loaded. Every one of them must be there: a record that does not name them is not a hit, so
    /// the unit compiles from its source instead of a caller guessing the facts.
    runtime::GraphBodyFacts bodyFacts;
};

/// Checks the record's per-graph effects against the declarations a hit has now, and prepares what
/// to apply. The check builds the signature each graph would have and compares it with the one the
/// body froze, so a record whose effect data does not reproduce the body's signature refuses the
/// hit before any declaration is changed. The comparison for an exit the body inferred looks for a
/// type of that mangle already in this process's table (the body's type was interned by the build
/// that wrote it; a type whose body inferred it is rebuilt here by `withExitType`).
bool prepareCachedGraphEffects(
    const camel::compile::cache::UnitRecord &record,
    const std::vector<const DraftGraphBuilder *> &graphs,
    std::vector<PreparedGraphEffect> &prepared, std::string &why) {
    using camel::compile::cache::UnitGraphEffect;
    prepared.clear();
    // The record's verdict judged its effects against its function rows and its interface against
    // its effects. This read applies them: it rebuilds the resources, the result and the
    // allocation each graph's effect names and the signature its body froze, and a rebuild the
    // program's types cannot reproduce is no hit.
    if (record.effects.size() != graphs.size()) {
        why = "the record carries " + std::to_string(record.effects.size()) + " effect(s) for " +
              std::to_string(graphs.size()) + " declared graph(s)";
        return false;
    }
    for (std::size_t i = 0; i < graphs.size(); ++i) {
        const UnitGraphEffect &effect = record.effects[i];
        if (graphs[i] == nullptr || graphs[i]->funcType() == nullptr) {
            why = "graph " + std::to_string(i) + " has no declared function type";
            return false;
        }
        PreparedGraphEffect entry;
        entry.graph          = const_cast<DraftGraphBuilder *>(graphs[i]);
        entry.freelyArranged = effect.freelyArranged;
        std::string detail;
        if (!camel::compile::cache::decodeUnitResources(
                effect.resources,
                entry.resources,
                detail)) {
            why = "the effect of graph " + std::to_string(i) + " cannot be read: " + detail;
            return false;
        }
        const camel::core::type::FunctionType *base = graphs[i]->funcType();
        camel::core::type::FunctionType *candidate  = base->withResources(entry.resources);
        // Where the graph's return value comes from and what it allocates (docs/design/evaluation/
        // resources.cn.md 6), recorded by the body's build. The record's verdict judged the facts
        // it states; this read rebuilds them for the program's graphs.
        if (!camel::compile::cache::decodeUnitGraphResult(
                effect.result,
                entry.bodyFacts.result,
                detail)) {
            why = "the result of graph " + std::to_string(i) + " cannot be read: " + detail;
            return false;
        }
        if ((entry.bodyFacts.result.kind == camel::core::sem::ResultAlias::Kind::Same ||
             entry.bodyFacts.result.kind == camel::core::sem::ResultAlias::Kind::View) &&
            entry.bodyFacts.result.operand >= base->normTypesCount()) {
            why = "the result of graph " + std::to_string(i) + " names norm operand " +
                  std::to_string(entry.bodyFacts.result.operand) + ", which it does not have";
            return false;
        }
        if (!camel::compile::cache::decodeUnitGraphAllocates(
                effect.allocates,
                entry.bodyFacts.allocates,
                detail)) {
            why = "the allocation of graph " + std::to_string(i) + " cannot be read: " + detail;
            return false;
        }
        // Whether the graph, or a function a direct call of it names, holds an atomic region: the
        // `do atomic` block of a caller refuses the nested call by this fact, and a hit has to
        // refuse it where the cold compile does.
        entry.bodyFacts.reachesAtomic = effect.reachesAtomic;
        if (effect.exitTypeChanged) {
            camel::core::type::TypeTable &types = camel::core::type::TypeTable::instance();
            const std::uint32_t typeCount       = types.size();
            for (std::uint32_t id = 1; id < typeCount; ++id) {
                camel::core::type::Type *candidateExit =
                    types.get(static_cast<camel::core::type::TypeId>(id));
                if (candidateExit == nullptr || candidateExit->mangle() != effect.exitType) {
                    continue;
                }
                camel::core::type::FunctionType *withExit = candidate->withExitType(candidateExit);
                if (withExit->closed()->toString() == effect.signature) {
                    entry.setExit  = true;
                    entry.exitType = candidateExit;
                    break;
                }
            }
            if (!entry.setExit) {
                why = "the exit type of graph " + std::to_string(i) +
                      " is not one this program can rebuild";
                return false;
            }
        } else if (candidate->closed()->toString() != effect.signature) {
            why = "the effect of graph " + std::to_string(i) +
                  " does not make the signature its body wrote";
            return false;
        }
        prepared.push_back(std::move(entry));
    }
    return true;
}

} // namespace

bool Builder::cachedOriginSource(
    std::string_view identity, std::string &path, std::string &content, std::string &detail) const {
    if (context_ == nullptr || program_ == nullptr) {
        detail = "the builder has no program to resolve a source file in";
        return false;
    }
    for (ModuleUnit *unit : program_->unitOrder_) {
        if (unit == nullptr || unit->module == nullptr) {
            continue;
        }
        if (context_->moduleIdentity(*unit->module) != identity) {
            continue;
        }
        path = unit->module->path();
        if (path.empty()) {
            detail = "module '" + unit->module->name() + "' names an identity but has no file";
            return false;
        }
        if (const auto sourceContext = context_->sourceContext()) {
            if (const auto fileId = sourceContext->findFileId(path)) {
                if (const camel::source::SourceFile *file = sourceContext->sourceFile(*fileId);
                    file != nullptr) {
                    content = file->content;
                    return true;
                }
            }
        }
        std::ifstream input(camel::utils::pathFromUtf8(path));
        if (!input) {
            detail = "source file '" + path + "' cannot be read";
            return false;
        }
        content.assign(std::istreambuf_iterator<char>(input), std::istreambuf_iterator<char>());
        return true;
    }
    detail = "no module of this program has the identity '" + std::string(identity) + "'";
    return false;
}

bool Builder::cacheAppliesToThisBuilder() const {
    return cacheProgram_ && context_ != nullptr && program_ != nullptr &&
           program_->exports_ != nullptr && program_->exports_ == &context_->programExports();
}

bool Builder::trialLoadCachedBody(
    const camel::compile::cache::UnitBody &body, camel::runtime::GraphId firstGraphId,
    camel::runtime::GraphId unitRoot, std::vector<std::vector<std::string>> &captures,
    std::string &why, const camel::core::type::StableTypeContext *types) {
    captures.clear();
    camel::runtime::Program *trial = trialProgram_;
    if (trial == nullptr) {
        // The context reserves one program for this builder's trials and owns it; a trial binds
        // only graphs the context's manager will collect once they are unbound below.
        trial         = context_->reserveProgram();
        trialProgram_ = trial;
    }
    // The trial's origin ids are stand-ins: the graphs only check that a body origin index names
    // a table entry, and the real ids are materialized after the hit is accepted.
    std::vector<std::uint32_t> originIds(body.origins.size() + 1, 1);
    originIds[0]                                           = 0;
    const camel::core::type::StableTypeContext ownTypes     = stableTypeContext();
    const camel::core::type::StableTypeContext &typeContext = types != nullptr ? *types : ownTypes;
    // The trial is the reserved program on its own: no other unit's instance is in it to hold, so
    // each instance graph of the body is tried at a slot of its own past the unit's declared
    // stretch. The load proper takes the numbers the instance table gives each instance.
    std::size_t declaredCount = 0;
    for (const auto &graph : body.graphs) {
        if (graph.segment == 0) {
            ++declaredCount;
        }
    }
    const std::uint64_t first = camel::runtime::toValue(firstGraphId);
    std::vector<camel::compile::cache::UnitBodyInstancePlacement> trialPlacements;
    trialPlacements.reserve(body.graphs.size() - declaredCount);
    for (std::size_t i = declaredCount; i < body.graphs.size(); ++i) {
        camel::compile::cache::UnitBodyInstancePlacement placement;
        placement.programGraphNumber = static_cast<std::uint32_t>(first + i);
        trialPlacements.push_back(placement);
    }
    // The nested graphs are placed after every top-level graph of the trial, one slot each, the
    // way the load proper places the numbers the caller allocated.
    const std::size_t topCount    = body.graphs.size();
    const std::size_t nestedCount = unitBodyFlatGraphCount(body) - topCount;
    std::vector<std::uint32_t> trialNestedNumbers;
    trialNestedNumbers.reserve(nestedCount);
    for (std::size_t i = 0; i < nestedCount; ++i) {
        trialNestedNumbers.push_back(static_cast<std::uint32_t>(first + topCount + i));
    }
    const camel::compile::cache::UnitBodyLoadResult loaded =
        camel::compile::cache::loadUnitBodyIntoProgram(
            body,
            firstGraphId,
            *trial,
            unitRoot,
            {},
            &typeContext,
            std::span<const std::uint32_t>(originIds.data(), originIds.size()),
            false,
            trialPlacements,
            std::span<const std::uint32_t>(trialNestedNumbers.data(), trialNestedNumbers.size()));
    // Whether the trial passed or was refused, the scratch keeps no graph: every slot the body
    // could have bound is cleared and the graphs become unreachable to the manager, which frees
    // them when it next collects.
    for (std::size_t i = 0; i < topCount + nestedCount; ++i) {
        trial->bind(static_cast<camel::runtime::GraphId>(first + i), nullptr);
    }
    if (!loaded.loaded) {
        why = loaded.detail;
        return false;
    }
    // What each loaded graph captures, by name: the callers of the unit hand those values to it
    // as the graph's capture ports. The block stores the names as text, and the load has interned
    // them into this process's symbol table, so the names read here are the ones the writer wrote.
    // A body takes one capture shape: a graph that records captures has one capture port per
    // recorded name. A loaded graph whose capture ports disagree with the names it records is a
    // body this compiler does not take: the unit compiles from source and its writer replaces the
    // entry.
    captures.resize(body.graphs.size());
    for (std::size_t i = 0; i < body.graphs.size() && i < loaded.graphs.size(); ++i) {
        if (loaded.graphs[i] == nullptr) {
            continue;
        }
        const auto names = loaded.graphs[i]->captureNames();
        if (names.empty()) {
            continue;
        }
        const size_t closureCount = loaded.graphs[i]->closureNodes().size();
        if (closureCount != names.size()) {
            why = std::format(
                "its function graph '{}' records {} capture(s) and has {} capture port(s)",
                loaded.graphs[i]->name(),
                names.size(),
                closureCount);
            captures.clear();
            return false;
        }
        for (const camel::core::SymId name : names) {
            captures[i].emplace_back(camel::core::symbolText(name));
        }
    }
    return true;
}

camel::core::type::StableTypeContext Builder::stableTypeContext() const {
    // The reader names a module by its identity (`moduleIdentityText`), the producer
    // `typeIdentityText` names a declaration's module by: two units of one program may share a
    // module name, and the description the writer wrote still names one of them. The table is
    // taken once here, so a description's every named type asks one lookup instead of walking
    // the program's units.
    std::unordered_map<std::string, ModuleUnit *> unitsByIdentity;
    for (ModuleUnit *unit : program_->unitOrder_) {
        if (unit != nullptr && unit->module != nullptr) {
            unitsByIdentity.emplace(
                camel::core::type::moduleIdentityText(unit->module.get()),
                unit);
        }
    }
    const camel::core::context::context_ptr_t context = context_;
    camel::core::type::StableTypeContext reading;
    reading.named = [unitsByIdentity = std::move(unitsByIdentity), context](
                        bool isEnum,
                        std::string_view moduleIdentity,
                        std::string_view name,
                        std::span<camel::core::type::Type *const>
                            args,
                        std::string &detail) -> camel::core::type::Type * {
        const std::string typeName(name);
        const Reference reference(typeName);
        const auto foundUnit = unitsByIdentity.find(std::string(moduleIdentity));
        if (foundUnit == unitsByIdentity.end()) {
            detail = std::format("module '{}' is not one of this program's units", moduleIdentity);
            return nullptr;
        }
        ModuleUnit *unit                  = foundUnit->second;
        camel::core::type::Type *declared = nullptr;
        const auto found                  = unit->typeDecls.find(reference);
        if (found != unit->typeDecls.end()) {
            declared = found->second;
        } else if (const auto exported = unit->module->getExportedType(reference)) {
            declared = *exported;
        }
        if (declared == nullptr && context != nullptr) {
            // A type a unit's record leaves to its text has no declaration yet (units.cn.md 6):
            // the one ask the type lookup makes (the export table's type hook), then the unit's
            // types again. A module whose record declares its types already answers above.
            context->programExports().askMissingType(*unit->module, reference);
            if (const auto again = unit->typeDecls.find(reference);
                again != unit->typeDecls.end()) {
                declared = again->second;
            } else if (const auto exported = unit->module->getExportedType(reference)) {
                declared = *exported;
            }
        }
        if (declared == nullptr) {
            detail = std::format("module '{}' declares no type '{}'", moduleIdentity, name);
            return nullptr;
        }
        if (isEnum) {
            camel::core::type::EnumType *enumType = camel::core::type::asEnumType(declared);
            if (enumType == nullptr || enumType->decl() == nullptr) {
                detail = std::format(
                    "module '{}' names '{}' as an enum and declares another kind of type",
                    moduleIdentity,
                    name);
                return nullptr;
            }
            if (enumType->decl()->params().size() != args.size()) {
                detail = std::format(
                    "enum '{}::{}' takes {} type argument(s) and the description gives {}",
                    moduleIdentity,
                    name,
                    enumType->decl()->params().size(),
                    args.size());
                return nullptr;
            }
            if (enumType->decl()->generic() && args.empty()) {
                detail = std::format(
                    "enum '{}::{}' is generic and the description names its prototype, not an "
                    "instance",
                    moduleIdentity,
                    name);
                return nullptr;
            }
            return camel::core::type::EnumType::get(enumType->decl(), args);
        }
        if (declared->code() != camel::core::type::TypeCode::Struct) {
            detail = std::format(
                "module '{}' names '{}' as a struct and declares another kind of type",
                moduleIdentity,
                name);
            return nullptr;
        }
        auto *structType = static_cast<camel::core::type::StructType *>(declared);
        if (structType->decl() == nullptr) {
            detail = std::format(
                "struct '{}::{}' has no declaration to instantiate",
                moduleIdentity,
                name);
            return nullptr;
        }
        if (structType->decl()->params().size() != args.size()) {
            detail = std::format(
                "struct '{}::{}' takes {} type argument(s) and the description gives {}",
                moduleIdentity,
                name,
                structType->decl()->params().size(),
                args.size());
            return nullptr;
        }
        if (structType->decl()->generic() && args.empty()) {
            detail = std::format(
                "struct '{}::{}' is generic and the description names its prototype, not an "
                "instance",
                moduleIdentity,
                name);
            return nullptr;
        }
        return camel::core::type::StructType::get(structType->decl(), args);
    };
    return reading;
}

std::vector<camel::runtime::GraphId> Builder::declaredFunctionGraphs(const ModuleUnit &unit) const {
    std::vector<camel::runtime::GraphId> ids;
    for (const auto &declaration : unit.declarations) {
        if (declaration == nullptr || declaration->graph == nullptr) {
            continue;
        }
        const camel::runtime::GraphId id = declaration->graph->graphId();
        if (camel::runtime::isValid(id)) {
            ids.push_back(id);
        }
    }
    std::sort(ids.begin(), ids.end(), [](camel::runtime::GraphId a, camel::runtime::GraphId b) {
        return graphNumber(a) < graphNumber(b);
    });
    ids.erase(std::unique(ids.begin(), ids.end()), ids.end());
    return ids;
}

namespace {

/// A slot list is a layout a graph records as a type: the frame's runtime data type and the static
/// area's type are the tuples of the slot types, encoded and compared as types. An open signature
/// is a function's identity while its body is built and has no place in the type table
/// (`FunctionType::isOpen`), so a slot that still declared one could be neither encoded nor read
/// back. The graph is frozen once its body's facts are in, and a slot that declared a signature
/// whose result the body decided records the closed signature of the same parts, interned like any
/// other type (`FunctionType::closed`). A signature whose result is undecided (a resource-generic
/// template) stays live, and so does a composite over an open signature: neither is a type the
/// type table holds. Only a slot whose recorded type is an open, decided function is closed, and a
/// list is set only when one of its slots changed, so a graph whose slots are already closed keeps
/// the layout it has.
void freezeSlotTypes(camel::runtime::GraphTransaction &transaction) {
    auto &draft = transaction.edit();
    auto closed = [](camel::core::type::Type *type) -> camel::core::type::Type * {
        if (type == nullptr || type->code() != camel::core::type::TypeCode::Function) {
            return type;
        }
        auto *signature = static_cast<camel::core::type::FunctionType *>(type);
        if (!signature->isOpen() || !signature->hasExitType()) {
            return type;
        }
        return signature->closed();
    };
    if (draft.hasFrameLayout()) {
        const auto slots = draft.runtimeSlotTypes();
        std::vector<camel::core::type::Type *> frozen(slots.begin(), slots.end());
        bool changed = false;
        for (camel::core::type::Type *&slot : frozen) {
            camel::core::type::Type *const was = slot;
            slot                               = closed(slot);
            changed                            = changed || slot != was;
        }
        if (changed) {
            draft.setRuntimeSlotTypes(frozen);
        }
    }
    const auto staticSlots = draft.staticSlotTypes();
    if (!staticSlots.empty()) {
        std::vector<camel::core::type::Type *> frozen(staticSlots.begin(), staticSlots.end());
        bool changed = false;
        for (camel::core::type::Type *&slot : frozen) {
            camel::core::type::Type *const was = slot;
            slot                               = closed(slot);
            changed                            = changed || slot != was;
        }
        if (changed) {
            draft.setStaticSlotTypes(frozen);
        }
    }
}

} // namespace

std::vector<compile_graph_ptr_t>
Builder::programTopSubgraphs(const ProgramAssembly &assembly) const {
    // The program's top-level graphs are the top-level graphs of the units it is made of, in
    // unit order: a unit's top graph's children, which a top-level declaration, an instance and
    // a rule side all hang from. The splice copies this list into the root's own child list at
    // the time it runs; reading the units here as well names a graph a later build hung from a
    // unit's top graph (an instance asked for while the entry call was built), which the root's
    // snapshot does not hold. The root owns the list, no graph in it hangs from the root.
    if (assembly.root == nullptr) {
        return {};
    }
    std::vector<compile_graph_ptr_t> graphs;
    std::unordered_set<const DraftGraphBuilder *> taken;
    const auto take = [&](const compile_graph_ptr_t &graph) {
        if (graph != nullptr && taken.insert(graph.get()).second) {
            graphs.push_back(graph);
        }
    };
    if (program_ != nullptr) {
        for (const ModuleUnit *unit : programUnits(assembly)) {
            if (unit == nullptr || !unit->topGraph || unit->topGraph == assembly.root) {
                continue;
            }
            for (const compile_graph_ptr_t &child : unit->topGraph->subGraphs()) {
                take(child);
            }
        }
    }
    for (const compile_graph_ptr_t &graph : assembly.root->subGraphs()) {
        take(graph);
    }
    return graphs;
}

std::vector<compile_graph_ptr_t> Builder::unitGraphsToEncode(const ProgramAssembly &assembly) {
    std::vector<compile_graph_ptr_t> graphs;
    if (program_ == nullptr) {
        return graphs;
    }
    freezeStoredTypes();
    for (const ModuleUnit *unit : programUnits(assembly)) {
        if (unit == nullptr || unit->module == nullptr) {
            continue;
        }
        const auto found = program_->cacheUnits_.find(unit);
        // A unit whose body the record carries is put in at its declarations' numbers by the
        // body's load; its declaration graphs are not encoded from here. The ambient prelude's
        // record is its declarations alone: the graphs this compile made for those declarations
        // are the unit's output and stand in the program like any source-declared function's,
        // their bodies built where they are called.
        if (found != program_->cacheUnits_.end() && found->second.hit &&
            !(found->second.declaredFromCatalogue && found->second.body.graphs.empty())) {
            continue;
        }
        for (const auto &declaration : unit->declarations) {
            if (declaration == nullptr || declaration->graph == nullptr ||
                !camel::runtime::isValid(declaration->graph->graphId())) {
                continue;
            }
            graphs.push_back(declaration->graph);
        }
    }
    std::sort(
        graphs.begin(),
        graphs.end(),
        [](const compile_graph_ptr_t &a, const compile_graph_ptr_t &b) {
            return graphNumber(a->graphId()) < graphNumber(b->graphId());
        });
    graphs.erase(
        std::unique(
            graphs.begin(),
            graphs.end(),
            [](const compile_graph_ptr_t &a, const compile_graph_ptr_t &b) {
                return a.get() == b.get();
            }),
        graphs.end());
    return graphs;
}

std::vector<compile_graph_ptr_t>
Builder::buildNamedFunctionTargets(const ProgramAssembly &assembly) {
    std::vector<const camel::compile::cache::UnitBody *> bodies;
    if (program_ != nullptr) {
        for (const ModuleUnit *unit : programUnits(assembly)) {
            if (unit == nullptr) {
                continue;
            }
            const auto found = program_->cacheUnits_.find(unit);
            if (found == program_->cacheUnits_.end() || !found->second.hit ||
                found->second.body.graphs.empty()) {
                continue;
            }
            bodies.push_back(&found->second.body);
        }
    }
    return namedFunctionTargetsOf(bodies, assembly);
}

std::vector<compile_graph_ptr_t> Builder::namedFunctionTargetsOf(
    const std::vector<const camel::compile::cache::UnitBody *> &bodies,
    const ProgramAssembly &assembly) {
    std::vector<compile_graph_ptr_t> named;
    if (program_ == nullptr) {
        return named;
    }
    // The names the bodies hold: a by-name callee and a by-name function value both name their
    // graph by environment-table key. The key's signature is the declared one, so the key is the
    // same before and after the named function's body is built here.
    std::set<std::string> names;
    for (const camel::compile::cache::UnitBody *body : bodies) {
        if (body == nullptr) {
            continue;
        }
        std::vector<camel::compile::cache::UnitBodyFlatGraph> flat;
        std::string detail;
        if (!camel::compile::cache::flatGraphsOf(*body, flat, detail)) {
            continue; // the load refuses the body with its own reason
        }
        for (const camel::compile::cache::UnitBodyFlatGraph &row : flat) {
            if (row.graph == nullptr) {
                continue;
            }
            for (const camel::compile::cache::UnitBodyCallee &callee : row.graph->callees) {
                if (!callee.name.empty()) {
                    names.insert(callee.name);
                }
            }
        }
    }
    if (names.empty()) {
        return named;
    }
    // The graph each name names in this program's own table rows (the same map the encode reads
    // its direct-call names from). A key that names an instance graph the row table here does not
    // hold is left to the body load, which places the loaded bodies' instances itself.
    const std::unordered_map<std::string, DraftGraphBuilder *> graphs =
        environmentGraphsByKey(false, assembly);
    std::unordered_set<const DraftGraphBuilder *> seen;
    for (const std::string &name : names) {
        const auto found = graphs.find(name);
        if (found == graphs.end() || found->second == nullptr) {
            continue;
        }
        DraftGraphBuilder *const graph = found->second;
        if (!seen.insert(graph).second) {
            continue;
        }
        compile_graph_ptr_t target;
        const auto function = program_->topLevelFunctions_.find(graph);
        if (function != program_->topLevelFunctions_.end() && function->second != nullptr) {
            // A name of a cached body stands for a function its writer built from source: build
            // the body here too, so the graph the name points at is not the empty declaration
            // graph a program that only read the tables would hold. A declaration graph a hit
            // left as a placeholder is already Built and takes its body from the body load.
            if (function->second->state == BuildState::Declared) {
                ensureFunctionBuilt(function->second->graph);
            }
            target = function->second->graph;
        } else {
            for (const ProgramState::GenericInstanceRecord &record : program_->genericInstances_) {
                if (record.graph.get() == graph) {
                    target = record.graph;
                    break;
                }
            }
        }
        // A declaration graph a hit left as a placeholder is not a graph this encode builds: the
        // unit's body is loaded for it, at the number the declaration holds (the entry program
        // binds it there; a program of its own loads the unit's whole body when the body that
        // names the graph is loaded), and the name resolves to the loaded graph through the
        // manifest rows or the body's instance placements, not through this encode's numbers.
        // Encoding the placeholder would bind an empty graph and, in a program of its own,
        // refuse the encode for a body that is already loaded.
        if (target != nullptr && !target->isCachedPlaceholder()) {
            named.push_back(std::move(target));
        }
    }
    return named;
}

std::vector<const DraftGraphBuilder *> Builder::ownedGraphs(const ModuleUnit &unit) const {
    std::vector<const DraftGraphBuilder *> graphs;
    if (program_ == nullptr) {
        return graphs;
    }
    // A unit's top-level graphs are the graphs hanging from its own top graph: the ownership is
    // the outer link, and a graph hangs from the top graph of the unit that asked for it.
    if (unit.topGraph != nullptr) {
        for (const compile_graph_ptr_t &graph : unit.topGraph->subGraphs()) {
            if (graph != nullptr) {
                graphs.push_back(graph.get());
            }
        }
    }
    std::sort(
        graphs.begin(),
        graphs.end(),
        [](const DraftGraphBuilder *a, const DraftGraphBuilder *b) {
            return graphNumber(a->graphId()) < graphNumber(b->graphId());
        });
    graphs.erase(std::unique(graphs.begin(), graphs.end()), graphs.end());
    return graphs;
}

bool Builder::unitDeclaresRules(const ModuleUnit &unit) const {
    if (unit.module == nullptr) {
        return false;
    }
    const std::string moduleKey =
        context_ != nullptr ? context_->moduleIdentity(*unit.module) : unit.module->name();
    return unit.declaresRuleSet || !camel::core::ruleHeads(moduleKey).empty();
}

namespace {

/// The rule row's identity, in the order a record writes it: the module key first, then the name,
/// the operand count, the operator head URIs, the head as written and whether it is an operator
/// token. Two rows are one rule when every field agrees; a rule table number is in none of them.
bool sameRuleRow(
    const camel::compile::cache::UnitRecord::RuleRow &a,
    const camel::compile::cache::UnitRecord::RuleRow &b) {
    return a.module == b.module && a.name == b.name && a.arity == b.arity &&
           a.operatorUris == b.operatorUris && a.head == b.head && a.operatorHead == b.operatorHead;
}

} // namespace

std::vector<camel::compile::cache::UnitRecord::RuleRow>
Builder::ruleRowsOf(const ModuleUnit &unit) {
    std::vector<camel::compile::cache::UnitRecord::RuleRow> rows;
    if (unit.module == nullptr || context_ == nullptr) {
        return rows;
    }
    const std::string moduleKey = context_->moduleIdentity(*unit.module);
    for (const camel::core::RuleObject &rule : resolvedRuleHeads(unit)) {
        camel::compile::cache::UnitRecord::RuleRow row;
        row.module = moduleKey;
        row.name   = rule.name;
        row.head   = rule.head;
        row.operatorHead =
            camel::core::overloadableOperatorGroup(rule.head, rule.arity).has_value();
        row.arity        = rule.arity;
        row.operatorUris = rule.lhsOperatorUris;
        rows.push_back(std::move(row));
    }
    std::sort(rows.begin(), rows.end(), [](const auto &a, const auto &b) {
        if (a.module != b.module) {
            return a.module < b.module;
        }
        if (a.name != b.name) {
            return a.name < b.name;
        }
        if (a.arity != b.arity) {
            return a.arity < b.arity;
        }
        if (a.operatorUris != b.operatorUris) {
            return a.operatorUris < b.operatorUris;
        }
        if (a.head != b.head) {
            return a.head < b.head;
        }
        return a.operatorHead < b.operatorHead;
    });
    return rows;
}

std::string
Builder::ruleRecordDetail(const ModuleUnit &unit, const camel::compile::cache::UnitRecord &record) {
    const std::vector<camel::compile::cache::UnitRecord::RuleRow> expected  = ruleRowsOf(unit);
    const std::vector<camel::compile::cache::UnitRecord::RuleRow> &recorded = record.rules;
    for (const camel::compile::cache::UnitRecord::RuleRow &row : expected) {
        const bool found = std::any_of(recorded.begin(), recorded.end(), [&](const auto &one) {
            return sameRuleRow(one, row);
        });
        if (!found) {
            return std::format(
                "the record lists no rule '{}', which the module declares (module key '{}', {} "
                "operand(s), operator head URIs {})",
                row.name,
                row.module,
                row.arity,
                row.operatorUris.empty() ? std::string("none") : row.operatorUris.front());
        }
    }
    for (const camel::compile::cache::UnitRecord::RuleRow &row : recorded) {
        const bool found = std::any_of(expected.begin(), expected.end(), [&](const auto &one) {
            return sameRuleRow(one, row);
        });
        if (!found) {
            return std::format(
                "the record lists the rule '{}', which the module does not declare as the record "
                "describes it",
                row.name);
        }
    }
    return {};
}

void Builder::freezeStoredTypes() {
    if (program_ == nullptr) {
        return;
    }
    for (const ModuleUnit *unit : program_->unitOrder_) {
        if (unit == nullptr || unit->module == nullptr) {
            continue;
        }
        // A unit taken from the cache has its graphs laid in by the load, and its declarations are
        // not encoded from source; the graphs this build built are the ones that are frozen.
        const auto found = program_->cacheUnits_.find(unit);
        if (found != program_->cacheUnits_.end() && found->second.hit) {
            continue;
        }
        // Every graph the build made for the unit is frozen, the graphs written inside its
        // declared functions included: a lambda's body graph is not a root subgraph, and a lambda
        // written inside it records the inner function's open signature in its own slot list,
        // which the type table can hold only as the closed signature.
        std::vector<const DraftGraphBuilder *> pending = ownedGraphs(*unit);
        std::unordered_set<const DraftGraphBuilder *> seen;
        while (!pending.empty()) {
            const DraftGraphBuilder *graph = pending.back();
            pending.pop_back();
            if (graph == nullptr || !seen.insert(graph).second) {
                continue;
            }
            freezeSlotTypes(const_cast<DraftGraphBuilder *>(graph)->transaction());
            for (const auto &sub : graph->subGraphs()) {
                if (sub != nullptr) {
                    pending.push_back(sub.get());
                }
            }
        }
    }
}

namespace {
/// One module-search root as a record names the modules found under it. Every root that holds
/// the standard library is named `stdlib` -- the label `Context::identityPaths` gives it -- so an
/// install and a copy of it name the same module alike; every other root only places a module
/// relative to the unit it is imported from.
struct CachePathRoot {
    std::string path;
    std::string label;
    bool stdlib = false;
};

/// The roots a record's module paths are written against, in search order, the way
/// `Context::identityPaths` builds them from the context's entry directory and `CAMEL_STD_LIB`.
std::vector<CachePathRoot> cachePathRootsOf(const camel::core::context::Context &context) {
    namespace fs = std::filesystem;
    std::vector<CachePathRoot> roots;
    const fs::path entryDir =
        context.entryDir().empty()
            ? fs::path()
            : fs::absolute(camel::utils::pathFromUtf8(context.entryDir())).lexically_normal();
    fs::path stdlibEnv;
    if (const std::string raw = getEnv("CAMEL_STD_LIB"); !raw.empty()) {
        fs::path path = camel::utils::pathFromUtf8(raw);
        if (path.is_relative() && !entryDir.empty()) {
            path = entryDir / path;
        }
        stdlibEnv = fs::absolute(path).lexically_normal();
    }
    std::unordered_set<std::string> seen;
    std::unordered_map<std::string, int> nameCount;
    for (const std::string &raw : context.searchPaths()) {
        fs::path root = camel::utils::pathFromUtf8(raw);
        if (root.is_relative() && !entryDir.empty()) {
            root = entryDir / root;
        }
        root                  = fs::absolute(root).lexically_normal();
        const std::string key = camel::utils::genericPathToUtf8(root);
        if (!seen.insert(key).second) {
            continue;
        }
        CachePathRoot item;
        item.path                  = key;
        const std::string baseName = camel::utils::genericPathToUtf8(root.filename()).empty()
                                         ? std::string("root")
                                         : camel::utils::genericPathToUtf8(root.filename());
        item.stdlib = baseName == "stdlib" || (!stdlibEnv.empty() && root == stdlibEnv);
        // Every standard-library root is named `stdlib`, whichever of the search-order positions
        // carries it: the install's own root and a copy another run was pointed at are the same
        // root to a record, and the number of roots in front of one is a property of the run, not
        // of the library. Any other root keeps its directory's name, numbered when two share it.
        if (item.stdlib) {
            item.label = "stdlib";
        } else {
            const int nth = ++nameCount[baseName];
            item.label    = baseName + (nth > 1 ? "#" + std::to_string(nth) : "");
        }
        roots.push_back(std::move(item));
    }
    return roots;
}

/// A path under `root` as `path` relative to it, when it is one; `rel` is left holding it.
bool relativeUnderRoot(
    const std::filesystem::path &path, const std::filesystem::path &root,
    std::filesystem::path &rel) {
    rel = path.lexically_relative(root);
    if (rel.empty() || rel == ".") {
        return false;
    }
    const std::filesystem::path first = *rel.begin();
    return first != "..";
}

/// The path a unit's record writes for a module of its import closure. A standard-library module
/// is named by its root's label and its path inside it, so every copy of the install names it the
/// same way; any other module is named by its path relative to the unit's source file, so a user
/// tree may be renamed or moved whole; a module the compiler carries without a path is `builtin`.
/// The read side computes the same name from the unit's source file and the module it resolved,
/// so the two compares are between names, not between the directories the two runs happened to sit
/// in. An absolute path is only written for a module on another drive, which no relative name can
/// reach.
std::string cacheRecordPathOf(
    const std::vector<CachePathRoot> &roots, const std::string &unitPath,
    const std::string &modulePath) {
    namespace fs = std::filesystem;
    if (modulePath.empty()) {
        return "builtin";
    }
    const fs::path module = fs::absolute(camel::utils::pathFromUtf8(modulePath)).lexically_normal();
    for (const CachePathRoot &root : roots) {
        if (!root.stdlib) {
            continue;
        }
        fs::path rel;
        if (relativeUnderRoot(module, fs::path(camel::utils::pathFromUtf8(root.path)), rel)) {
            return root.label + ":" + camel::utils::genericPathToUtf8(rel);
        }
    }
    if (!unitPath.empty()) {
        const fs::path unit = fs::absolute(camel::utils::pathFromUtf8(unitPath)).lexically_normal();
        const fs::path rel  = module.lexically_relative(unit.parent_path());
        if (!rel.empty()) {
            return "unit:" + camel::utils::genericPathToUtf8(rel);
        }
    }
    return "abs:" + camel::utils::genericPathToUtf8(module);
}
} // namespace

bool Builder::importsClosureOf(const ModuleUnit &unit, std::vector<ImportClosureRow> &rows) const {
    rows.clear();
    // A unit's key names every unit whose interface its compile can depend on, not only the units
    // it imports itself: the declarations an imported unit exports can name types and templates its
    // own imports brought in, so the closure of the import graph is what a cached body was built
    // against. Every unit in that closure must have its interface and arrangement facts
    // fingerprinted before this unit's key can be computed; a closure member that has none yet
    // leaves the key unavailable and the unit compiles from its source.
    const std::vector<CachePathRoot> pathRoots =
        context_ != nullptr ? cachePathRootsOf(*context_) : std::vector<CachePathRoot>{};
    const std::string unitPath = unit.module != nullptr ? unit.module->path() : std::string();
    std::vector<const camel::core::module::Module *> pending;
    std::unordered_set<const camel::core::module::Module *> visited;
    const auto enqueue = [&](const camel::core::module::Module *module) {
        // A module that imports itself, directly or through the cycle it is part of, does not
        // read its own interface: the unit is what is being keyed, not something it depends on.
        if (module != nullptr && module != unit.module.get() && visited.insert(module).second) {
            pending.push_back(module);
        }
    };
    if (unit.module != nullptr) {
        for (const camel::core::module::Module *dependency : unit.module->dependencyModules()) {
            enqueue(dependency);
        }
    }
    while (!pending.empty()) {
        const camel::core::module::Module *module = pending.back();
        pending.pop_back();
        const auto imported = program_->units_.find(module);
        if (imported != program_->units_.end()) {
            const auto found = program_->cacheUnits_.find(imported->second.get());
            if (found == program_->cacheUnits_.end() || !found->second.interfaceReady ||
                !found->second.arrangementReady) {
                return false;
            }
            rows.push_back(
                {module->name(),
                 cacheRecordPathOf(pathRoots, unitPath, module->path()),
                 found->second.interfaceFingerprint,
                 found->second.arrangementFingerprint});
            for (const camel::core::module::Module *dependency : module->dependencyModules()) {
                enqueue(dependency);
            }
        } else {
            // A module the compiler is built with, not one of this program's units: its identity
            // is the module's, and the compiler's build fingerprint already covers the binary that
            // carries it and the modules it imports in turn.
            const std::string path = cacheRecordPathOf(pathRoots, unitPath, module->path());
            rows.push_back({module->name(), path, "module:" + module->name() + ":" + path, {}});
        }
    }
    std::sort(rows.begin(), rows.end(), [](const ImportClosureRow &a, const ImportClosureRow &b) {
        if (a.name != b.name) {
            return a.name < b.name;
        }
        if (a.interfaceKey != b.interfaceKey) {
            return a.interfaceKey < b.interfaceKey;
        }
        return a.arrangementKey < b.arrangementKey;
    });
    return true;
}

bool Builder::importsFingerprintOf(const ModuleUnit &unit, std::string &fingerprint) const {
    std::vector<ImportClosureRow> rows;
    if (!importsClosureOf(unit, rows)) {
        return false;
    }
    std::string text;
    for (const ImportClosureRow &row : rows) {
        text += std::to_string(row.name.size());
        text += ':';
        text += row.name;
        text += std::to_string(row.interfaceKey.size());
        text += ':';
        text += row.interfaceKey;
        text += std::to_string(row.arrangementKey.size());
        text += ':';
        text += row.arrangementKey;
        text += ';';
    }
    fingerprint = "imports:sha256:" + camel::utils::sha256Hex(text);
    return true;
}

namespace {

std::string hexTextOf(std::string_view bytes) {
    static constexpr char digits[] = "0123456789abcdef";
    std::string out;
    out.resize(bytes.size() * 2);
    for (std::size_t i = 0; i < bytes.size(); ++i) {
        const auto value = static_cast<unsigned char>(bytes[i]);
        out[2 * i]       = digits[value >> 4];
        out[2 * i + 1]   = digits[value & 0x0f];
    }
    return out;
}

// The facts an interface fingerprint text is built from, split back out: `<length>:<fact>;`.
// Read only to name the first facts that differ when a settled interface is not the record's.
std::vector<std::string> fingerprintFactsOf(const std::string &text) {
    std::vector<std::string> facts;
    std::size_t at = 0;
    while (at < text.size()) {
        const std::size_t colon = text.find(':', at);
        if (colon == std::string::npos || colon == at) {
            break;
        }
        std::size_t length = 0;
        try {
            length = static_cast<std::size_t>(std::stoul(text.substr(at, colon - at)));
        } catch (...) {
            break;
        }
        if (colon + 1 + length > text.size()) {
            break;
        }
        facts.push_back(text.substr(colon + 1, length));
        at = colon + 1 + length + 1;
    }
    return facts;
}

} // namespace

void Builder::freezeDeclaredInterface(ModuleUnit &unit) {
    if (program_ == nullptr || unit.module == nullptr) {
        return;
    }
    // The names the module brings to its importers are read from the module's export view:
    // build it here, when the declaration interface is final, so the operator lookups of every
    // importer and the interface readers read that one list instead of walking the program's
    // export table and the module's own table again for each lookup.
    exports().freezeExportView(*unit.module);
    auto &info                                          = program_->cacheUnits_[&unit];
    const std::vector<camel::runtime::GraphId> declared = declaredFunctionGraphs(unit);
    const std::vector<const DraftGraphBuilder *> owned  = ownedGraphs(unit);
    info.declaredFromCatalogue = program_->catalogueDeclaredModules_.contains(unit.module.get());
    // A unit's owned graphs are its declared function graphs and the graphs of the generic
    // instances it built. The exit types its declarations have are those of the declared
    // function graphs, matched by graph number: a declaration whose graph the unit does not
    // own has no exit type to record.
    bool declaredAllOwned = true;
    for (const auto id : declared) {
        const bool isOwned =
            std::any_of(owned.begin(), owned.end(), [id](const DraftGraphBuilder *graph) {
                return graph != nullptr && graphNumber(graph->graphId()) == graphNumber(id);
            });
        if (!isOwned) {
            declaredAllOwned = false;
            break;
        }
    }
    if (declaredAllOwned) {
        info.declaredExitMangles.resize(declared.size());
        for (std::size_t i = 0; i < declared.size(); ++i) {
            for (const DraftGraphBuilder *graph : owned) {
                if (graph != nullptr && graphNumber(graph->graphId()) == graphNumber(declared[i])) {
                    info.declaredExitMangles[i] = exitMangleOf(graph->funcType());
                    break;
                }
            }
        }
    }
    // The interface the declarations have now, before any body is built. A hit compares this
    // fingerprint with the record's; the cached body's interface is the one after the bodies, so it
    // is not the same bytes. Its signature is the effect data's check that a hit reproduces what
    // the bodies wrote.
    // The unit's one type table starts before any declaration fact names an entry of it: the rows'
    // signatures, the inferred facts and the body all write their types into it.
    if (!info.interfaceTypes) {
        info.interfaceTypes = std::make_shared<camel::core::type::StableTypeTableWriter>();
    }
    if (const auto carried = program_->catalogueTypeTables_.find(unit.module.get());
        carried != program_->catalogueTypeTables_.end()) {
        info.interfaceTypes->adopt(carried->second);
        program_->catalogueTypeTables_.erase(carried);
    }
    // A unit whose record leaves declaration rows pending froze the interface its record states:
    // its rows are that interface's declaration surface, the facts its record declared stand
    // declared and the pending rows stand in the unit's text until a lookup reads their group
    // (units.cn.md 6). The interface, its fingerprint and the row count are the record's. The
    // rows the unit holds are the fact rows and the pending rows read so far; the settled
    // interface and the arrangement facts the record carries are published here as a declaration
    // hit publishes them, so an importer whose key closure names this unit has both fingerprints.
    if (const auto pending = program_->pendingDeclaredInterfaces_.find(unit.module.get());
        pending != program_->pendingDeclaredInterfaces_.end()) {
        info.declaredInterfaceFingerprint = pending->second.fingerprint;
        info.declaredInterfaceBytes       = pending->second.bytes;
        info.declaredReady                = true;
        info.declarationsTotal            = pending->second.rows;
        info.declarationsParsed           = pending->second.parsedRows;
        info.interfaceFingerprint         = pending->second.interfaceFingerprint;
        info.interfaceReady               = true;
        info.arrangementFingerprint       = pending->second.arrangementFingerprint;
        info.arrangementReady             = true;
        info.declaredDetail.clear();
        return;
    }
    camel::compile::cache::UnitInterface declaredIface;
    std::string declaredDetail;
    if (camel::compile::cache::unitInterfaceFromExports(
            *unit.module,
            context_ != nullptr ? context_->moduleIdentity(*unit.module) : unit.module->name(),
            exports(),
            declared,
            declaredIface,
            declaredDetail)) {
        declaredIface.templates    = templateInterfaceFacts(unit);
        declaredIface.declarations = declarationInterfaceFacts(unit, false);
        const camel::compile::cache::UnitInterfaceEncoding encoded =
            camel::compile::cache::encodeUnitInterface(declaredIface);
        if (encoded.encoded) {
            info.declaredInterfaceFingerprint =
                camel::compile::cache::interfaceFingerprintOf(declaredIface);
            info.declaredInterfaceBytes       = encoded.bytes;
            info.declaredReady                = true;
            // The declaration rows the unit has, and how many of them stand declared: a unit
            // declared from its record's facts holds every row of its record (`decls=M/M`), and a
            // unit declared from its source holds none of them. The hit row says `decls=K/M`.
            info.declarationsTotal  = declaredIface.declarations.rows.size();
            info.declarationsParsed = program_->catalogueFactModules_.contains(unit.module.get())
                                          ? info.declarationsTotal
                                          : 0;
        } else {
            declaredDetail = "the declaration interface cannot be encoded: " + encoded.detail;
        }
    } else {
        declaredDetail = "the declaration interface cannot be built: " + declaredDetail;
    }
    info.declaredDetail = declaredDetail;
}

/// Files the rule index of a unit whose body came from the cache: the rules and their heads were
/// read with the module's declarations, so the pool holds them for a cached body exactly as it
/// does for a body built from source, and the same filing runs for both.
void Builder::fileRulesOfCachedUnit(ModuleUnit &unit) { fileRuleHeads(unit); }

void Builder::noteSourceRead(const camel::core::module::Module &module) {
    if (program_ == nullptr || context_ == nullptr) {
        return;
    }
    if (!camel::compile::cache::enabled()) {
        return;
    }
    if (context_->mainModule().get() != &module) {
        return;
    }
    if (program_->exports_ == nullptr || program_->exports_ != &context_->programExports()) {
        return;
    }
    cacheReadEnabled_    = true;
    cacheProgram_        = true;
    cacheEntryCompiling_ = true;
}

void Builder::noteOwnProgramCompiling(bool compiling) { cacheOwnProgramCompiling_ = compiling; }

void Builder::noteCacheDecline(const camel::core::module::Module &module, std::string_view why) {
    if (program_ == nullptr || why.empty()) {
        return;
    }
    program_->cacheSourceWhys_[&module] = std::string(why);
}

void Builder::noteCacheSourceFallback(const camel::core::module::Module &module) {
    if (program_ == nullptr) {
        return;
    }
    const auto found = program_->cacheSourceWhys_.find(&module);
    if (found == program_->cacheSourceWhys_.end()) {
        return;
    }
    const std::string why = found->second;
    program_->cacheSourceWhys_.erase(found);
    camel::utils::phase::count("cache.source." + why, 1);
    CAMEL_LOG_INFO_S(
        "Module",
        "Module '{}' is declared from its source after the cache declined: {}.",
        module.name(),
        why);
}

namespace {

/// The tag declarations `module` makes, written as the record carries them: the name it writes,
/// where the tag may be written, whether the module exports it (`names` says which names the
/// module exports), its parameters' names and written types, the type parameters and the function
/// type parameters its condition selects, the condition as written, a group's members, and each
/// parameter's resolved kind and -- for a value parameter -- the stable description of its
/// resolved type. False with `detail` when a declared tag is not one a record can carry (a C++ tag
/// with a callback or a permission, one whose resolved parameter types are not stored, or a tag
/// whose exports are not known); the caller leaves the whole unit unwritten rather than write a
/// record without it.
bool tagDeclsOf(
    const camel::core::module::Module &module, const camel::compile::name::ModuleNames *names,
    std::vector<camel::compile::cache::UnitRecord::TagDecl> &rows, std::string &detail) {
    rows.clear();
    if (!module.declaredTags().empty() && names == nullptr) {
        detail = "the module's exports are not known, so which of its tags it exports is not";
        return false;
    }
    for (const auto &[ident, id] : module.declaredTags()) {
        const camel::core::tag::Decl *decl = camel::core::tag::get(id);
        if (decl == nullptr) {
            detail = "tag '" + ident + "' has no declaration";
            return false;
        }
        if (decl->names || !decl->namesAreTags || decl->variadic || decl->permission != 0 ||
            decl->value != nullptr) {
            detail = "tag '" + ident +
                     "' is a tag a C++ declaration makes, which the record "
                     "cannot state";
            return false;
        }
        if (decl->module != module.name() || decl->ident != ident) {
            detail = "tag '" + ident + "' is not declared by its own module";
            return false;
        }
        camel::compile::cache::UnitRecord::TagDecl row;
        row.ident              = ident;
        row.on                 = static_cast<std::uint8_t>(decl->on);
        row.exported           = names != nullptr && names->isExported(ident);
        row.when               = decl->when;
        row.typeParams         = decl->typeParams;
        row.functionTypeParams = decl->functionTypeParams;
        for (const Reference &alias : decl->aliases) {
            row.aliases.push_back(alias.toString());
        }
        const std::vector<camel::core::tag::ParamType> *resolved =
            decl->params.empty() ? nullptr : module.tagParameterTypes(id);
        if (!decl->params.empty() &&
            (resolved == nullptr || resolved->size() != decl->params.size())) {
            detail = "the resolved parameter types of tag '" + ident + "' are not stored";
            return false;
        }
        for (std::size_t i = 0; i < decl->params.size(); ++i) {
            camel::compile::cache::UnitRecord::TagParam param;
            param.name                              = decl->params[i].name;
            param.type                              = decl->params[i].type;
            const camel::core::tag::ParamType &type = (*resolved)[i];
            param.kind                              = static_cast<std::uint8_t>(type.kind);
            if (type.kind == camel::core::tag::ParamTypeKind::Value) {
                std::string why;
                if (type.type == nullptr ||
                    !camel::core::type::encodeStableType(type.type, param.valueType, why)) {
                    detail = "the value type of parameter '" + param.name + "' of tag '" + ident +
                             "' cannot be described: " + why;
                    return false;
                }
            }
            row.params.push_back(std::move(param));
        }
        rows.push_back(std::move(row));
    }
    return true;
}

/// Declares on `module` the tags a record carries: each row's declaration into the tag registry
/// and the module's own tag list, and each parameter's resolved kind and value type onto the
/// module, so a reader of the tag reads what a module declared from source would have resolved.
/// False with `detail` when a row is not one this build can restore: the caller treats the record
/// as no answer and lets the source declare the module. Every row is checked and its declaration
/// prepared before the first is registered, so a false answer registers no tag. A tag the row
/// says the module exports is exported as the module's own name in `exports`, the table an
/// importer reaches a qualified tag through: a source-built module's export phase writes it
/// there, and a module declared from its record has no export phase to write it.
bool restoreTagDecls(
    camel::core::module::Module &module,
    const std::vector<camel::compile::cache::UnitRecord::TagDecl> &rows,
    camel::core::module::ProgramExports &exports, std::string &detail) {
    struct Prepared {
        camel::core::tag::Decl decl;
        std::string ident;
        std::vector<camel::core::tag::ParamType> types;
        bool exported = false;
    };
    std::vector<Prepared> prepared;
    prepared.reserve(rows.size());
    std::set<std::string> idents;
    for (const camel::compile::cache::UnitRecord::TagDecl &row : rows) {
        if (row.ident.empty() || !idents.insert(row.ident).second ||
            module.declaredTag(row.ident).has_value()) {
            detail = "tag '" + row.ident + "' is declared twice or has no name";
            return false;
        }
        Prepared one;
        one.ident                   = row.ident;
        one.exported                = row.exported;
        one.decl.module             = module.name();
        one.decl.ident              = row.ident;
        // The key the registry files the declaration under: the unit's module identity and the
        // name, the same key the source declaration got (the display name stays `module::ident`).
        one.decl.machineKey         = camel::core::tag::machineKey(module, row.ident);
        one.decl.on                 = static_cast<camel::core::tag::Positions>(row.on);
        one.decl.typeParams         = row.typeParams;
        one.decl.functionTypeParams = row.functionTypeParams;
        one.decl.when               = row.when;
        for (const std::string &alias : row.aliases) {
            one.decl.aliases.emplace_back(alias);
        }
        for (const camel::compile::cache::UnitRecord::TagParam &param : row.params) {
            if (param.name.empty() || param.kind > 3) {
                detail = "a parameter of tag '" + row.ident + "' is not one this format writes";
                return false;
            }
            one.decl.params.push_back(camel::core::tag::TagParam{param.name, param.type});
            camel::core::tag::ParamType type;
            type.kind = static_cast<camel::core::tag::ParamTypeKind>(param.kind);
            if (type.kind == camel::core::tag::ParamTypeKind::Value) {
                std::string why;
                if (param.valueType.empty() || !camel::core::type::decodeStableType(
                                                   param.valueType,
                                                   type.type,
                                                   why,
                                                   nullptr)) {
                    detail = "the value type of parameter '" + param.name + "' of tag '" +
                             row.ident + "' cannot be resolved: " + why;
                    return false;
                }
            } else if (!param.valueType.empty()) {
                detail = "a non-value parameter of tag '" + row.ident + "' carries a value type";
                return false;
            }
            one.types.push_back(type);
        }
        prepared.push_back(std::move(one));
    }
    for (Prepared &one : prepared) {
        const camel::core::tag::TagId id = camel::core::tag::declare(std::move(one.decl));
        if (id == camel::core::tag::kNoTag) {
            detail = "tag '" + one.ident + "' cannot be declared";
            return false;
        }
        module.addDeclaredTag(one.ident, id);
        module.setTagParameterTypes(id, std::move(one.types));
        if (one.exported) {
            exports.exportEntity(
                module,
                Reference(one.ident),
                camel::core::module::detail::EntityAccess::makeTag(id));
        }
    }
    return true;
}

} // namespace

namespace {

/// One parameter of a tag row's `params` field: the name it is written with, the kind it
/// resolves to, and -- for a Value parameter -- the entry of its type in the unit's type table
/// (1 based, the table a signature index names). The written type text is never a field.
struct AuxParamFact {
    std::string name;
    camel::core::tag::ParamTypeKind kind = camel::core::tag::ParamTypeKind::Unresolved;
    bool hasTypeIndex                    = false;
    std::size_t typeIndex                = 0;
    /// The stable description of the Value type the parameter names (bytes, not hex); empty
    /// for the other kinds. It is what the table entry the row names must hold.
    std::string typeEntry;

    bool sameKindAs(const AuxParamFact &other) const {
        return name == other.name && kind == other.kind;
    }
};

/// One declaration row the record's declared interface carries: the names it binds, its kind
/// and export forms, the span its declaration text occupies in the source, and the hashes it
/// states. A reader rebuilds the declaration from the text the span names.
struct CatalogueRow {
    std::string names;
    std::string kind;
    std::vector<std::string> namesList;
    std::vector<std::string> forms;
    std::size_t start = 0;
    std::size_t end   = 0;
    // The slice the row's declaration is parsed from, as the writer took it from the syntax tree:
    // the parse begins at the row's start and runs to `sliceEnd`; a function row's span names its
    // head and its slice adds the body the declaration writes (units.cn.md 6).
    std::size_t sliceStart = 0;
    std::size_t sliceEnd   = 0;
    std::string hash;
    std::string textHash;
    std::string ns;
    std::string usingList;
    bool load = false;
    // The type facts a native declaration's row states: the URI its `from` clause names, the
    // index of its signature in the unit's type table (1 based; entry 0 is "no type"), and the
    // operand counts of its call form. `hasFacts` is true when the row states all four, the form
    // a claimed prelude operator is declared from; a row that states some of them is parsed as
    // always and the check compares what it states. `when` is the hex of the condition text and
    // `whenRoot` whether that condition applies to the root function.
    bool hasFacts = false;
    bool hasUri   = false;
    std::string uri;
    bool hasSig          = false;
    std::size_t sigIndex = 0;
    bool hasArity        = false;
    std::size_t arity = 0;
    bool hasWith         = false;
    std::size_t with     = 0;
    // The signature of an operator or pass row names a type of this program: the row's `sig`
    // entry is read with the unit's type table and the declarations the unit stands in, the same
    // reading its own type rows got (`sigctx=1`). The defaults a declaration writes are stated as
    // items (`w<index>=<word>` for a `with` parameter, `n<index>=<word>` for an ordinary one, the
    // word a scalar constant or `q` for a null), and only with a signature (`def`).
    bool hasSigContext = false;
    bool hasDefaults   = false;
    std::string defaultFact;
    bool hasWhen         = false;
    std::string whenHex;
    bool hasWhenRoot = false;
    bool whenRoot    = false;
    // The facts a tag or resource row states (the auxiliary rows): a tag's places it applies
    // to, its parameters with the kind each resolves to, its type parameters, the function type
    // parameters its condition selects, its aliases and its condition; a resource's modifiers
    // and the members of its group. Each field is recorded with whether the row states it, so a
    // field the row lost is compared as missing rather than as an empty set.
    bool hasOn      = false;
    std::uint8_t on = 0; ///< camel::core::tag::Positions bits
    bool hasParams  = false;
    std::vector<AuxParamFact> params;
    bool hasTypeParams = false;
    std::vector<std::string> typeParams;
    bool hasFparams = false;
    std::vector<std::string> fparams;
    bool hasAliases = false;
    std::vector<std::string> aliases;
    bool hasMods      = false;
    std::uint8_t mods = 0; ///< bits in the resource modifier word order
    bool hasMembers   = false;
    std::vector<std::string> members;
    // The facts of an ordinary declaration's row (the writer in builder_declaration_facts.cpp): a
    // non-generic function's signature entry is the `sig` above; a type row states its structure
    // (`struct` with `fields`, `enum` with `variants`), its native identity (`native`), or an alias
    // type entry (`alias` with `type`); a value row states its type entry (`value` with `type`)
    // and either `init=none` or its scalar constant `data`. `declared` says the declaration wrote
    // the type. A row states at most one shape, and a shape is kept only when it is complete.
    bool hasStruct        = false;
    bool hasEnum          = false;
    bool hasNative        = false;
    bool hasAlias         = false;
    bool hasValue         = false;
    bool hasType          = false;
    std::size_t typeIndex = 0;
    bool hasFields        = false;
    std::vector<std::pair<std::string, std::size_t>> structFields;
    bool hasVariants = false;
    std::string variantsText;
    bool hasInit  = false;
    bool initNone = false;
    bool hasData  = false;
    std::string dataFact;
    bool declaredType = false;
    // The native kernel a non-generic function runs (units.cn.md 4.1, design principles 8.8): the
    // kernel's name as the function writes it, the URI and signature entry of the rule of the
    // kernel's declaration that the function's signature selects, the identity of the module that
    // declares the kernel, and whether that rule is the function's executor (`implrun`; a rule's
    // condition may narrow it, and the function then runs its body). The five fields are stated
    // together or not at all.
    bool hasImpl = false;
    std::string implName;
    std::string implUri;
    std::size_t implSigIndex = 0;
    std::string implModule;
    bool implRun = false;
    // The relations the row states: the names its declaration text writes -- the declarations it
    // names (`deps`), the operators it calls (`calls`) and the kernels its `#impl` tags write
    // (`kernels`) -- and the rule declaration it is part of (`rule`), with the side it is when its
    // declaration generated it (`side`, one of `lhs`, `rhs`, `when`). A pending lookup closes its
    // rows on these facts; the text is not scanned for relations.
    std::vector<std::string> deps;
    std::vector<std::string> calls;
    std::vector<std::string> kernels;
    std::string rule;
    std::string side;

    /// The export form the row states for `name`, or "none" when it states none.
    std::string formOf(const std::string &name) const {
        const std::string prefix = name + ":";
        for (const std::string &form : forms) {
            if (form.starts_with(prefix)) {
                return form.substr(prefix.size());
            }
        }
        return "none";
    }
    bool exported(const std::string &name) const { return formOf(name) != "none"; }
};

std::vector<std::string> splitCatalogueField(const std::string &text, char separator) {
    std::vector<std::string> items;
    std::size_t begin = 0;
    while (begin <= text.size()) {
        const std::size_t end = text.find(separator, begin);
        if (end == std::string::npos) {
            items.push_back(text.substr(begin));
            break;
        }
        items.push_back(text.substr(begin, end - begin));
        begin = end + 1;
    }
    if (items.size() == 1 && items.front().empty()) {
        items.clear();
    }
    return items;
}

/// The namespace blocks a row names: `-` for the module's top level, else `a::b`, one part per
/// written block, outermost first.
bool cataloguePathParts(const std::string &text, std::vector<std::string> &parts) {
    parts.clear();
    if (text == "-") {
        return true;
    }
    std::size_t begin = 0;
    while (begin <= text.size()) {
        const std::size_t at = text.find("::", begin);
        const std::string part =
            text.substr(begin, at == std::string::npos ? std::string::npos : at - begin);
        if (part.empty()) {
            return false;
        }
        parts.push_back(part);
        if (at == std::string::npos) {
            break;
        }
        begin = at + 2;
    }
    return !parts.empty();
}

/// The `using namespace` a row names: `-` for none, else the names separated by `;`.
bool catalogueUsingNames(const std::string &text, std::vector<std::string> &names) {
    names.clear();
    if (text == "-") {
        return true;
    }
    for (const std::string &name : splitCatalogueField(text, ';')) {
        if (name.empty()) {
            return false;
        }
        names.push_back(name);
    }
    return !names.empty();
}

/// A catalogue row line: `decl` followed by space-separated `key=value` fields.
bool parseCatalogueRow(const std::string &line, CatalogueRow &row) {
    std::unordered_map<std::string, std::string> fields;
    std::size_t begin = 0;
    bool sawDecl      = false;
    while (begin < line.size()) {
        std::size_t end = line.find(' ', begin);
        if (end == std::string::npos) {
            end = line.size();
        }
        const std::string_view field(line.data() + begin, end - begin);
        if (field == "decl" && !sawDecl) {
            sawDecl = true;
        } else {
            const std::size_t equals = field.find('=');
            if (equals == std::string_view::npos || equals == 0) {
                return false;
            }
            fields.emplace(
                std::string(field.substr(0, equals)),
                std::string(field.substr(equals + 1)));
        }
        begin = end + 1;
    }
    if (!sawDecl) {
        return false;
    }
    static const char *const required[] =
        {"names", "kind", "forms", "span", "slice", "hash", "text", "ns", "using", "load"};
    for (const char *key : required) {
        if (!fields.contains(key)) {
            return false;
        }
    }
    row.names     = fields["names"];
    row.kind      = fields["kind"];
    row.namesList = splitCatalogueField(row.names, ',');
    row.forms     = splitCatalogueField(fields["forms"], ',');
    if (row.namesList.empty() || row.forms.size() != row.namesList.size()) {
        return false;
    }
    for (const std::string &name : row.namesList) {
        if (name.empty()) {
            return false;
        }
        bool hasForm = false;
        for (const std::string &form : row.forms) {
            if (form.starts_with(name + ":")) {
                hasForm = true;
            }
        }
        if (!hasForm) {
            return false;
        }
    }
    const std::string &span = fields["span"];
    const std::size_t colon = span.find(':');
    if (colon == std::string::npos || colon == 0 || colon + 1 >= span.size()) {
        return false;
    }
    try {
        row.start = std::stoull(span.substr(0, colon));
        row.end   = std::stoull(span.substr(colon + 1));
    } catch (const std::exception &) {
        return false;
    }
    {
        const std::string &slice = fields["slice"];
        const std::size_t colon  = slice.find(':');
        if (colon == std::string::npos || colon == 0 || colon + 1 >= slice.size()) {
            return false;
        }
        try {
            row.sliceStart = std::stoull(slice.substr(0, colon));
            row.sliceEnd   = std::stoull(slice.substr(colon + 1));
        } catch (const std::exception &) {
            return false;
        }
    }
    row.hash      = fields["hash"];
    row.textHash  = fields["text"];
    row.ns        = fields["ns"];
    row.usingList = fields["using"];
    {
        std::vector<std::string> parts;
        if (!cataloguePathParts(row.ns, parts) || !catalogueUsingNames(row.usingList, parts)) {
            return false;
        }
    }
    if (fields["load"] != "0" && fields["load"] != "1") {
        return false;
    }
    row.load = fields["load"] == "1";
    // The relations the row states. A row written without them states none of its declaration
    // text's names and belongs to no rule declaration; the relations are never taken from the
    // text itself.
    const auto readRelation = [&](const char *key, std::vector<std::string> &items) -> bool {
        const auto at = fields.find(key);
        if (at == fields.end()) {
            return true;
        }
        if (at->second.empty() || at->second == "-") {
            return false;
        }
        items = splitCatalogueField(at->second, ',');
        for (const std::string &item : items) {
            if (item.empty()) {
                return false;
            }
        }
        return !items.empty();
    };
    if (!readRelation("deps", row.deps) || !readRelation("calls", row.calls) ||
        !readRelation("kernels", row.kernels)) {
        return false;
    }
    if (const auto at = fields.find("rule"); at != fields.end()) {
        if (at->second.empty()) {
            return false;
        }
        row.rule = at->second;
    }
    if (const auto at = fields.find("side"); at != fields.end()) {
        if (row.rule.empty() ||
            (at->second != "lhs" && at->second != "rhs" && at->second != "when")) {
            return false;
        }
        row.side = at->second;
    }
    // The type facts of a native declaration's row, as the writer records them: each field is
    // optional, and the four operator facts together mark a row a claimed prelude operator can be
    // declared from without parsing it.
    if (const auto at = fields.find("uri"); at != fields.end()) {
        if (at->second.empty()) {
            return false;
        }
        row.uri    = at->second;
        row.hasUri = true;
    }
    const auto readCount = [&](const char *key, bool &present, std::size_t &value) {
        const auto at = fields.find(key);
        if (at == fields.end()) {
            return true;
        }
        if (at->second.empty() || !std::all_of(at->second.begin(), at->second.end(), [](char c) {
                return c >= '0' && c <= '9';
            })) {
            return false;
        }
        try {
            value = std::stoull(at->second);
        } catch (const std::exception &) {
            return false;
        }
        present = true;
        return true;
    };
    if (!readCount("sig", row.hasSig, row.sigIndex) ||
        !readCount("arity", row.hasArity, row.arity) || !readCount("with", row.hasWith, row.with)) {
        return false;
    }
    if (row.hasSig && row.sigIndex == 0) {
        return false;
    }
    if (const auto at = fields.find("sigctx"); at != fields.end()) {
        if ((at->second != "0" && at->second != "1") || !row.hasSig) {
            return false;
        }
        row.hasSigContext = at->second == "1";
    }
    if (const auto at = fields.find("def"); at != fields.end()) {
        if ((at->second.empty() || !row.hasSig)) {
            return false;
        }
        row.defaultFact = at->second;
        row.hasDefaults = true;
    }
    // The kernel a non-generic function runs (units.cn.md 4.1): the five fields of the fact, or
    // none of them. A row that states some of them is one this format does not write.
    bool sawImplName = false, sawImplUri = false, sawImplSig = false, sawImplModule = false,
         sawImplRun = false;
    if (const auto at = fields.find("impl"); at != fields.end()) {
        if (at->second.empty()) {
            return false;
        }
        row.implName = at->second;
        sawImplName  = true;
    }
    if (const auto at = fields.find("impluri"); at != fields.end()) {
        if (at->second.empty()) {
            return false;
        }
        row.implUri = at->second;
        sawImplUri  = true;
    }
    if (!readCount("implsig", sawImplSig, row.implSigIndex) ||
        (sawImplSig && row.implSigIndex == 0)) {
        return false;
    }
    if (const auto at = fields.find("implmod"); at != fields.end()) {
        if (at->second.empty()) {
            return false;
        }
        row.implModule = at->second;
        sawImplModule  = true;
    }
    if (const auto at = fields.find("implrun"); at != fields.end()) {
        if (at->second != "0" && at->second != "1") {
            return false;
        }
        row.implRun = at->second == "1";
        sawImplRun  = true;
    }
    const int implFields = (sawImplName ? 1 : 0) + (sawImplUri ? 1 : 0) + (sawImplSig ? 1 : 0) +
                           (sawImplModule ? 1 : 0) + (sawImplRun ? 1 : 0);
    if (implFields != 0 && implFields != 5) {
        return false;
    }
    row.hasImpl = implFields == 5;
    if (const auto at = fields.find("when"); at != fields.end()) {
        const std::string &text = at->second;
        if (text.empty() || text.size() % 2 != 0 ||
            !std::all_of(text.begin(), text.end(), [](char c) {
                return (c >= '0' && c <= '9') || (c >= 'a' && c <= 'f');
            })) {
            return false;
        }
        row.whenHex = text;
        row.hasWhen = true;
    }
    if (const auto at = fields.find("whenroot"); at != fields.end()) {
        if (!row.hasWhen || (at->second != "0" && at->second != "1")) {
            return false;
        }
        row.hasWhenRoot = true;
        row.whenRoot    = at->second == "1";
    }
    // The facts of a tag or resource row, each field optional and read when the row states it.
    // `on` and `mods` are word lists (`-` for none) mapped back to the bits the declaration
    // states; `params` is `name:kind[:index]` items separated by `;`, the index present only on
    // a Value parameter; the other lists name their members as written. A word no table names,
    // or a badly formed item, makes the row unreadable.
    if (const auto at = fields.find("on"); at != fields.end()) {
        if (at->second != "-") {
            for (const std::string &word : splitCatalogueField(at->second, ',')) {
                const std::optional<camel::core::tag::Position> position =
                    camel::core::tag::positionFromName(word);
                if (!position.has_value()) {
                    return false;
                }
                row.on |= static_cast<std::uint8_t>(*position);
            }
        }
        row.hasOn = true;
    }
    if (const auto at = fields.find("params"); at != fields.end()) {
        if (at->second != "-") {
            for (const std::string &item : splitCatalogueField(at->second, ';')) {
                const std::size_t colon = item.find(':');
                if (colon == std::string::npos || colon == 0) {
                    return false;
                }
                AuxParamFact param;
                param.name               = item.substr(0, colon);
                const std::string rest   = item.substr(colon + 1);
                const std::size_t second = rest.find(':');
                const std::string kindWord =
                    second == std::string::npos ? rest : rest.substr(0, second);
                const std::optional<camel::core::tag::ParamTypeKind> kind =
                    tagParamKindFromWord(kindWord);
                if (!kind.has_value()) {
                    return false;
                }
                param.kind = *kind;
                if (second != std::string::npos) {
                    const std::string indexText = rest.substr(second + 1);
                    if (param.kind != camel::core::tag::ParamTypeKind::Value || indexText.empty() ||
                        !std::all_of(indexText.begin(), indexText.end(), [](char c) {
                            return c >= '0' && c <= '9';
                        })) {
                        return false;
                    }
                    try {
                        param.typeIndex = std::stoull(indexText);
                    } catch (const std::exception &) {
                        return false;
                    }
                    if (param.typeIndex == 0) {
                        return false;
                    }
                    param.hasTypeIndex = true;
                } else if (param.kind == camel::core::tag::ParamTypeKind::Value) {
                    return false;
                }
                row.params.push_back(std::move(param));
            }
        }
        row.hasParams = true;
    }
    const auto readNameList =
        [&](const char *key, bool &has, std::vector<std::string> &items) -> bool {
        const auto at = fields.find(key);
        if (at == fields.end()) {
            return true;
        }
        has = true;
        if (at->second == "-") {
            return true;
        }
        items = splitCatalogueField(at->second, ',');
        for (const std::string &item : items) {
            if (item.empty()) {
                return false;
            }
        }
        return !items.empty();
    };
    if (!readNameList("typeparams", row.hasTypeParams, row.typeParams) ||
        !readNameList("fparams", row.hasFparams, row.fparams) ||
        !readNameList("aliases", row.hasAliases, row.aliases) ||
        !readNameList("members", row.hasMembers, row.members)) {
        return false;
    }
    if (const auto at = fields.find("mods"); at != fields.end()) {
        if (at->second != "-") {
            for (const std::string &word : splitCatalogueField(at->second, ',')) {
                const std::optional<std::size_t> index =
                    camel::parse::ast::resourceModifierIndex(word);
                if (!index.has_value()) {
                    return false;
                }
                row.mods |= static_cast<std::uint8_t>(1u << *index);
            }
        }
        row.hasMods = true;
    }
    row.hasFacts = row.hasUri && row.hasSig && row.hasArity && row.hasWith;
    // The ordinary declaration facts: each is optional, and a shape the row states must be
    // complete and well formed, or the row is not one this format writes.
    const auto presentFlag = [&](const char *key, bool &seen) -> bool {
        const auto at = fields.find(key);
        if (at == fields.end()) {
            return true;
        }
        if (at->second != "1") {
            return false;
        }
        seen = true;
        return true;
    };
    if (!presentFlag("struct", row.hasStruct) || !presentFlag("enum", row.hasEnum) ||
        !presentFlag("native", row.hasNative) || !presentFlag("alias", row.hasAlias) ||
        !presentFlag("value", row.hasValue) || !presentFlag("declared", row.declaredType)) {
        return false;
    }
    const auto allDigits = [](const std::string &text) {
        return !text.empty() &&
               std::all_of(text.begin(), text.end(), [](char c) { return c >= '0' && c <= '9'; });
    };
    if (const auto at = fields.find("type"); at != fields.end()) {
        if (!allDigits(at->second)) {
            return false;
        }
        try {
            row.typeIndex = std::stoull(at->second);
        } catch (const std::exception &) {
            return false;
        }
        if (row.typeIndex == 0) {
            return false;
        }
        row.hasType = true;
    }
    if (row.hasStruct) {
        const auto at = fields.find("fields");
        if (at == fields.end()) {
            return false;
        }
        row.hasFields = true;
        if (at->second != "-") {
            for (const std::string &item : splitCatalogueField(at->second, ',')) {
                const std::size_t colon = item.find(':');
                if (colon == std::string::npos || colon == 0 || colon + 1 >= item.size() ||
                    !allDigits(item.substr(colon + 1))) {
                    return false;
                }
                try {
                    row.structFields.emplace_back(
                        item.substr(0, colon),
                        std::stoull(item.substr(colon + 1)));
                } catch (const std::exception &) {
                    return false;
                }
            }
        }
    }
    if (row.hasEnum) {
        const auto at = fields.find("variants");
        if (at == fields.end() || at->second.empty()) {
            return false;
        }
        const std::string &text = at->second;
        if (text != "-" && !std::all_of(text.begin(), text.end(), [](char c) {
                return (c >= '0' && c <= '9') || (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') ||
                       c == '_' || c == ':' || c == ',' || c == ';' || c == '=';
            })) {
            return false;
        }
        row.hasVariants  = true;
        row.variantsText = text;
    }
    if (const auto at = fields.find("init"); at != fields.end()) {
        if (at->second != "none") {
            return false;
        }
        row.hasInit  = true;
        row.initNone = true;
    }
    if (const auto at = fields.find("data"); at != fields.end()) {
        if (at->second.empty()) {
            return false;
        }
        row.hasData  = true;
        row.dataFact = at->second;
    }
    const int shapes = (row.hasStruct ? 1 : 0) + (row.hasEnum ? 1 : 0) + (row.hasNative ? 1 : 0) +
                       (row.hasAlias ? 1 : 0) + (row.hasValue ? 1 : 0);
    if (shapes > 1) {
        return false;
    }
    if ((row.hasAlias || row.hasValue) && !row.hasType) {
        return false;
    }
    if (row.hasValue && row.hasInit == row.hasData) {
        return false;
    }
    if ((row.hasStruct || row.hasEnum || row.hasNative || row.hasAlias) &&
        (row.hasInit || row.hasData)) {
        return false;
    }
    return true;
}

/// The token hash the declaration rows state: the text's tokens in order, each followed by a
/// newline, without comments or the white space between them.
std::string canonicalCatalogueTextHash(const std::string &text) {
    const camel::parse::syntax::TokenBuffer buffer = camel::parse::syntax::Lexer::tokenize(text);
    std::string canonical;
    for (const camel::parse::syntax::Token &token : buffer.tokens()) {
        if (token.kind == camel::parse::syntax::TokenKind::Eof ||
            camel::parse::syntax::isTrivia(token.kind)) {
            continue;
        }
        canonical.append(buffer.source(), token.begin, token.length());
        canonical.push_back('\n');
    }
    return camel::utils::sha256Hex(canonical);
}

std::string trimCatalogueRight(std::string text) {
    while (!text.empty() && (text.back() == ' ' || text.back() == '\t' || text.back() == '\n' ||
                             text.back() == '\r')) {
        text.pop_back();
    }
    return text;
}

/// One import statement the record carries: the path it names, its `as` name and the pairs of
/// local and remote names it binds. A `read` line names a module whose interface the unit reads
/// without importing it (`Module::noteInterfaceRead`) and binds nothing.
struct CatalogueImport {
    std::string fullPath;
    std::string asName;
    std::vector<std::pair<std::string, std::string>> refs;
    bool interfaceRead = false;
};

bool parseCatalogueImport(const std::string &line, CatalogueImport &import) {
    std::vector<std::string> fields;
    std::string field;
    for (const char character : line) {
        if (character == '\t') {
            fields.push_back(std::move(field));
            field.clear();
            continue;
        }
        field += character;
    }
    fields.push_back(std::move(field));
    if (fields.size() == 2 && fields[0] == "read") {
        import = CatalogueImport{fields[1], {}, {}, true};
        return true;
    }
    if (fields.size() < 3 || fields[0] != "import" || (fields.size() - 3) % 2 != 0) {
        return false;
    }
    import.fullPath = fields[1];
    import.asName   = fields[2];
    for (std::size_t i = 3; i < fields.size(); i += 2) {
        import.refs.emplace_back(fields[i], fields[i + 1]);
    }
    return true;
}

/// One row of the closure an import key is written over: `name`, `path`, interface key and
/// arrangement key, separated by tabs.
bool parseCatalogueClosureRow(
    const std::string &line, std::string &name, std::string &path, std::string &interfaceKey,
    std::string &arrangementKey) {
    std::vector<std::string> fields;
    std::string field;
    for (const char character : line) {
        if (character == '\t') {
            fields.push_back(std::move(field));
            field.clear();
            continue;
        }
        field += character;
    }
    fields.push_back(std::move(field));
    if (fields.size() != 4) {
        return false;
    }
    name           = fields[0];
    path           = fields[1];
    interfaceKey   = fields[2];
    arrangementKey = fields[3];
    return true;
}

/// Whether a tag or resource row states its whole declaration: the facts `installCatalogueAuxRows`
/// reads back. A row that states only some of them is a declaration slice.
bool catalogueAuxRowStatesFacts(const CatalogueRow &row) {
    if (row.kind == "tag") {
        return row.hasOn && row.hasParams && row.hasTypeParams && row.hasFparams &&
               row.hasAliases && !(row.hasWhenRoot && row.whenRoot);
    }
    if (row.kind == "resource") {
        return row.hasMods && row.hasMembers;
    }
    return false;
}

/// Whether a row states none of the facts a declaration row carries beyond its text: the row is
/// then a plain row whose declaration is parsed from its span. Shared by the record's facts read
/// and its verdict, so both read a row the same way.
bool plainFacts(const CatalogueRow &row) {
    return !row.hasStruct && !row.hasEnum && !row.hasNative && !row.hasAlias && !row.hasValue &&
           !row.hasType && !row.hasFields && !row.hasVariants && !row.hasInit && !row.hasData &&
           !row.declaredType;
}

/// Whether a row states its declaration as facts the facts read declares: a function row states
/// its closed signature and, when it has a kernel, that kernel, and nothing the facts do not
/// carry. A unit whose body the record answers declares its functions from those facts when every
/// function row states them; a rule's side function, a function under a condition and a function
/// with a default are rows that state none, and the unit reads every one of its functions from
/// the rows instead (units.cn.md 6). An operator overload's row states facts like an ordinary
/// function's: the operator's form (`operator-overloads`) is the one its export states, read with
/// the module's names where the declaration is made. The ambient prelude is the unit whose
/// functions are built where they are called: none of its function rows is a declaration the
/// record states, and a record that carries no body maps no function graph to them.
bool functionRowStatesFacts(const CatalogueRow &row, std::size_t typeTableSize) {
    if (row.kind != "function") {
        return true;
    }
    if (row.namesList.size() != 1) {
        return false;
    }
    const std::string form = row.formOf(row.namesList.front());
    return (form == "functions" || form == "none" || form == "operator-overloads") &&
           !row.hasWhen && !row.hasWhenRoot && !row.hasSigContext && !row.hasDefaults &&
           !row.hasOn && !row.hasParams && !row.hasTypeParams && !row.hasFparams &&
           !row.hasAliases && !row.hasMods && !row.hasMembers && row.hasSig && row.sigIndex != 0 &&
           row.sigIndex <= typeTableSize && !row.hasUri && !row.hasArity && !row.hasWith &&
           plainFacts(row);
}

/// One declaration slice a unit's source is parsed for: the row it stands for and the span of the
/// declaration in the source.
struct CatalogueSlice {
    std::size_t row   = 0;
    std::size_t begin = 0;
    std::size_t end   = 0;
};

/// One declaration row's place in its unit's source, as the rows are read from it: the slice the
/// row's declaration is parsed from and the read range the parser is handed, which is the source
/// itself or a copy with the row's namespace blocks and `using namespace` written ahead of the
/// declaration and the closing braces after it, so the declaration is parsed in its block with its
/// offsets unchanged (units.cn.md 4.3). The same plan checks a record's rows against its source
/// before the record is taken and parses them when a lookup reads them.
struct CatalogueSlicePlan {
    std::size_t row       = 0;
    std::size_t begin     = 0;
    std::size_t end       = 0;
    std::size_t readBegin = 0;
    std::size_t readEnd   = 0;
    std::shared_ptr<const std::string> text;
};

/// Reads the place of the declaration slices of `rows[rowOrder[i]]` in `module`'s source text: each
/// row's span, slice, text hash and scope are checked against the text, and the plan of the slice
/// it is parsed from is built. Nothing is parsed and nothing of the module is changed: a row whose
/// place does not read back is no row a read takes, and `miss` takes the reason key and detail.
bool planCatalogueSlices(
    const camel::core::context::context_ptr_t &context, const camel::core::module::Module &module,
    const std::string &sourceText, const std::vector<CatalogueRow> &rows,
    const std::vector<std::size_t> &rowOrder, std::vector<CatalogueSlicePlan> &plans,
    const std::function<void(const char *, const std::string &)> &miss) {
    const auto *user = dynamic_cast<const camel::core::module::UserDefinedModule *>(&module);
    if (context == nullptr || user == nullptr || user->diagnostics() == nullptr) {
        miss("source-context", "the unit has no source context or module path");
        return false;
    }
    // The source text the spans are in, registered for the AST builder before any slice is
    // parsed: the origins of the slices are the offsets of the file.
    const std::string diagPath                              = user->diagnostics()->modulePath();
    const camel::source::source_context_ptr_t sourceContext = context->sourceContext();
    if (sourceContext == nullptr || diagPath.empty()) {
        miss("source-context", "the unit has no source context or module path");
        return false;
    }
    sourceContext->registerFile(diagPath, sourceText);
    // The text every slice is lexed from is one text, shared by the slices' buffers: a row that
    // names no namespace block and no `using namespace` is lexed straight out of it.
    const std::shared_ptr<const std::string> sharedSource =
        std::make_shared<const std::string>(sourceText);
    // A rule's generated sides (`<rule>__lhs`, `<rule>__rhs` and `<rule>__when`) state the rule
    // they belong to and the side they are (`rule`, `side`). They stand in the source inside the
    // rule's own declaration and are declared by its parse: a slice of their own would parse the
    // rule again or a `when` fragment alone, so they get none. Otherwise a span written once is
    // one declaration, and the first row at it is the one parsed.
    const auto sideOfRule = [&](const std::size_t index) { return !rows[index].side.empty(); };
    std::set<std::pair<std::size_t, std::size_t>> writtenSpans;
    plans.clear();
    plans.reserve(rowOrder.size());
    for (const std::size_t index : rowOrder) {
        const CatalogueRow &row = rows[index];
        if (sideOfRule(index) || !writtenSpans.insert({row.start, row.end}).second) {
            continue;
        }
        if (row.start >= row.end || row.end > sourceText.size()) {
            miss("span", "a row's span is outside its source");
            return false;
        }
        // The slice is the text the row's declaration is parsed from, as the writer read it off
        // the syntax tree: it begins where the row does and ends where the declaration does. A
        // function row's span names its head; its slice carries the body. The reader takes the
        // bounds the row states and does not look for the body in the text.
        if (row.sliceStart != row.start || row.sliceEnd < row.end ||
            row.sliceEnd > sourceText.size()) {
            miss("slice", "a row's slice is outside its source or does not start at its span");
            return false;
        }
        const std::size_t end   = row.sliceEnd;
        const std::string chunk = sourceText.substr(row.start, row.end - row.start);
        if (row.kind == "function") {
            // A function row names its head; the row's hash is the head's token hash.
            if (row.hash != row.textHash ||
                canonicalCatalogueTextHash(trimCatalogueRight(chunk)) != row.textHash) {
                miss("hash", "a row's text hash is not the one its span gives");
                return false;
            }
        } else {
            // A generic's text is its raw declaration text; every other declaration's is its
            // token text. A value's declared hash is `none` (its type settles it later).
            if (row.hash != row.textHash) {
                if (!(row.kind == "value" && row.hash == "none")) {
                    miss("hash", "a row's text hash is not the one its span gives");
                    return false;
                }
            }
            const bool raw = row.kind == "generic";
            const std::string computed =
                raw ? camel::utils::sha256Hex(chunk) : canonicalCatalogueTextHash(chunk);
            if (computed != row.textHash) {
                miss("hash", "a row's text hash is not the one its span gives");
                return false;
            }
        }
        // The text the slice is parsed from: the source itself (shared, not copied), or a copy
        // with the row's namespace blocks and `using namespace` written where the trivia before
        // the declaration stands, so the declaration is parsed in its block with the declaration's
        // offsets unchanged.
        std::size_t readBegin                        = row.start;
        std::size_t readEnd                          = end;
        std::shared_ptr<const std::string> sliceText = sharedSource;
        {
            std::vector<std::string> blocks;
            std::vector<std::string> usings;
            if (!cataloguePathParts(row.ns, blocks) ||
                !catalogueUsingNames(row.usingList, usings)) {
                miss("scope", "a row's namespace or using list does not read");
                return false;
            }
            if (!blocks.empty() || !usings.empty()) {
                std::string prefix;
                for (const std::string &block : blocks) {
                    prefix += "namespace " + block + " { ";
                }
                for (const std::string &using_ : usings) {
                    prefix += "using namespace " + using_ + "; ";
                }
                std::string suffix;
                for (std::size_t block = 0; block < blocks.size(); ++block) {
                    suffix += " }";
                }
                if (row.start < prefix.size()) {
                    miss("prefix", "a row's span starts inside its namespace prefix");
                    return false;
                }
                std::string prefixed = sourceText.substr(0, row.start - prefix.size()) + prefix +
                                       sourceText.substr(row.start, end - row.start) + suffix;
                if (end + suffix.size() < sourceText.size()) {
                    prefixed += sourceText.substr(end + suffix.size());
                }
                sliceText = std::make_shared<const std::string>(std::move(prefixed));
                readBegin = row.start - prefix.size();
                readEnd   = end + suffix.size();
            }
        }
        plans.push_back({index, row.start, end, readBegin, readEnd, std::move(sliceText)});
    }
    return true;
}

/// Parses the declaration slices of `rows[rowOrder[i]]` for `module`: the unit's source text is
/// given, the place of each row in it is read by `planCatalogueSlices`, and the slice is parsed in
/// `parse`. Every declaration slice is checked and parsed before the module is touched: a slice
/// that does not read back or does not parse is a record for another text, and the module is left
/// to its source; the parse diagnostics are the read's alone. `miss` takes the reason key and
/// detail of a slice that cannot be read.
bool parseCatalogueSlices(
    const camel::core::context::context_ptr_t &context,
    const camel::core::module::module_ptr_t &module, const std::string &sourceText,
    const std::vector<CatalogueRow> &rows, const std::vector<std::size_t> &rowOrder,
    std::vector<CatalogueSlice> &slices, std::vector<camel::parse::ast::node_ptr_t> &asts,
    const std::function<void(const char *, const std::string &)> &miss,
    const char *parsePhase = "parse") {
    std::vector<CatalogueSlicePlan> plans;
    if (module == nullptr) {
        miss("source-context", "the unit has no source context or module path");
        return false;
    }
    if (!planCatalogueSlices(context, *module, sourceText, rows, rowOrder, plans, miss)) {
        return false;
    }
    const auto user = std::dynamic_pointer_cast<camel::core::module::UserDefinedModule>(module);
    const std::string diagPath                              = user->diagnostics()->modulePath();
    const camel::source::source_context_ptr_t sourceContext = context->sourceContext();
    // The line table the slices are lexed with: the file's own, taken once from its token stream.
    std::vector<uint32_t> lineStarts;
    {
        const camel::parse::syntax::TokenBuffer buffer =
            camel::parse::syntax::Lexer::tokenize(sourceText);
        lineStarts.reserve(buffer.lineCount());
        for (std::size_t line = 0; line < buffer.lineCount(); ++line) {
            lineStarts.push_back(buffer.lineStart(line));
        }
    }
    slices.clear();
    slices.reserve(plans.size());
    for (const CatalogueSlicePlan &plan : plans) {
        slices.push_back({plan.row, plan.begin, plan.end});
    }
    asts.clear();
    {
        camel::utils::phase::Scope parseScope(parsePhase, module->name());
        const auto diagnostics = std::make_shared<camel::core::error::Diagnostics>(
            module->name(),
            diagPath,
            sourceContext);
        diagnostics->setConfig(context->diagConfig());
        diagnostics->setModuleIdentity(context->moduleIdentity(*module));
        for (std::size_t i = 0; i < plans.size(); ++i) {
            const CatalogueSlicePlan &plan           = plans[i];
            camel::parse::syntax::TokenBuffer tokens = camel::parse::syntax::Lexer::tokenizeRange(
                plan.text,
                plan.readBegin,
                plan.readEnd,
                &lineStarts);
            camel::parse::syntax::Tree cst = camel::parse::syntax::Parser::parse(std::move(tokens));
            camel::parse::syntax::reportLexicalErrors(cst.tokens(), *diagnostics);
            if (cst.tokens().errors().empty()) {
                camel::parse::syntax::reportSyntaxErrors(cst, *diagnostics);
            }
            if (diagnostics->hasErrors()) {
                break;
            }
            camel::parse::ast::node_ptr_t ast =
                camel::parse::ast::Builder()
                    .ruleMatchSink(&camel::compile::ruleMatchTableOf(*context))
                    .build(cst, diagnostics);
            if (ast == nullptr || diagnostics->hasErrors() ||
                ast->type() != camel::parse::ast::LoadType::Module) {
                break;
            }
            asts.push_back(std::move(ast));
        }
        if (diagnostics->hasErrors() || asts.size() != plans.size()) {
            std::string detail = "the declaration slices did not parse";
            if (diagnostics->hasErrors()) {
                const auto errors = diagnostics->errors();
                if (!errors.empty()) {
                    detail += ": " + errors.front()->name + ": " + errors.front()->message;
                }
            }
            miss("parse-errors", detail);
            return false;
        }
    }
    return true;
}

} // namespace

std::string Builder::importsDriftDetail(
    const ModuleUnit &unit, const camel::compile::cache::UnitRecord &record) const {
    std::vector<ImportClosureRow> current;
    if (!importsClosureOf(unit, current)) {
        return "the closure is not available yet";
    }
    std::vector<ImportClosureRow> stored;
    for (const std::string &line : record.importUnits) {
        ImportClosureRow row;
        if (!parseCatalogueClosureRow(
                line,
                row.name,
                row.path,
                row.interfaceKey,
                row.arrangementKey)) {
            return "the record's closure rows do not read back";
        }
        stored.push_back(std::move(row));
    }
    const auto before = [](const ImportClosureRow &left, const ImportClosureRow &right) {
        if (left.name != right.name) {
            return left.name < right.name;
        }
        if (left.interfaceKey != right.interfaceKey) {
            return left.interfaceKey < right.interfaceKey;
        }
        return left.arrangementKey < right.arrangementKey;
    };
    std::sort(current.begin(), current.end(), before);
    std::sort(stored.begin(), stored.end(), before);
    const auto shortOf = [](const std::string &text) {
        constexpr std::size_t shown = 28;
        return text.size() > shown ? text.substr(0, shown) + "..." : text;
    };
    std::string drift;
    const auto add = [&drift](const std::string &text) {
        if (!drift.empty()) {
            drift += "; ";
        }
        drift += text;
    };
    // The rows are sorted by name, then by the keys, and a unit's closure names each module once:
    // walking both lists by name names what was added, what is gone and which key of a member the
    // read now computes differently from the row its record kept.
    std::size_t now = 0;
    std::size_t was = 0;
    while (now < current.size() || was < stored.size()) {
        if (was == stored.size() ||
            (now < current.size() && current[now].name < stored[was].name)) {
            add("'" + current[now].name + "' is in the closure now and not in the record");
            ++now;
        } else if (now == current.size() || stored[was].name < current[now].name) {
            add("'" + stored[was].name + "' is in the record and not in the closure now");
            ++was;
        } else {
            if (current[now].path != stored[was].path ||
                current[now].interfaceKey != stored[was].interfaceKey ||
                current[now].arrangementKey != stored[was].arrangementKey) {
                std::string row = "'" + current[now].name + "'";
                if (current[now].path != stored[was].path) {
                    row +=
                        " path " + shortOf(stored[was].path) + " -> " + shortOf(current[now].path);
                }
                if (current[now].interfaceKey != stored[was].interfaceKey) {
                    row += " interface " + shortOf(stored[was].interfaceKey) + " -> " +
                           shortOf(current[now].interfaceKey);
                }
                if (current[now].arrangementKey != stored[was].arrangementKey) {
                    row += " arrangement " + shortOf(stored[was].arrangementKey) + " -> " +
                           shortOf(current[now].arrangementKey);
                }
                add(row);
            }
            ++now;
            ++was;
        }
    }
    return drift;
}

bool Builder::takeContextUnitBodyHit(ModuleUnit &unit) {
    if (program_ == nullptr || context_ == nullptr || unit.module == nullptr ||
        cacheAppliesToThisBuilder()) {
        return false;
    }
    if (!context_->graphBuildSession()) {
        return false;
    }
    Builder &session = Builder::of(context_);
    if (&session == this || session.program_ == nullptr || session.program_ == program_) {
        return false;
    }
    if (const auto known = program_->cacheUnits_.find(&unit);
        known != program_->cacheUnits_.end() && known->second.hit) {
        return false;
    }
    // The unit of the context's program the same module is, and the hit it was answered with:
    // its function graphs are the body's, and its declarations are what this program declares
    // from the tree the context's program built.
    const std::string identity = context_->moduleIdentity(*unit.module);
    const ModuleUnit *source   = nullptr;
    for (const ModuleUnit *candidate : session.program_->unitOrder_) {
        if (candidate != nullptr && candidate->module != nullptr &&
            context_->moduleIdentity(*candidate->module) == identity) {
            source = candidate;
            break;
        }
    }
    if (source == nullptr) {
        return false;
    }
    // A function's key names the signature its declaration writes. The context's declaration
    // holds it as its tree stated it when the declaration was read; a row this program reads from
    // the same tree later takes the type the tree carries then, which a body settled since. Both
    // programs declare the same nodes, so the context's declared signature is the key the body's
    // calls were written under.
    std::unordered_map<const camel::compile::gct::Node *, std::string> declaredSignatures;
    for (const auto &declaration : source->declarations) {
        if (declaration != nullptr && declaration->gct != nullptr) {
            declaredSignatures.emplace(declaration->gct, declaration->declaredSignature);
        }
    }
    for (auto &declaration : unit.declarations) {
        if (declaration == nullptr || declaration->gct == nullptr) {
            continue;
        }
        const auto known = declaredSignatures.find(declaration->gct);
        if (known != declaredSignatures.end()) {
            declaration->declaredSignature = known->second;
        }
    }
    const auto found = session.program_->cacheUnits_.find(source);
    if (found == session.program_->cacheUnits_.end() || !found->second.hit ||
        found->second.body.graphs.empty()) {
        return false;
    }
    const auto &hit = found->second;
    // The function declarations this program made from the tree, in the order the body's first
    // segment holds them: the graph numbers the program gave them. The body must carry one
    // declared graph for each, or it is not this unit's body and the unit is built from its tree.
    const std::vector<camel::runtime::GraphId> declared = declaredFunctionGraphs(unit);
    const std::vector<const DraftGraphBuilder *> owned  = ownedGraphs(unit);
    std::vector<const DraftGraphBuilder *> declaredDrafts;
    declaredDrafts.reserve(declared.size());
    for (const camel::runtime::GraphId id : declared) {
        const DraftGraphBuilder *match = nullptr;
        for (const DraftGraphBuilder *graph : owned) {
            if (graph != nullptr && graphNumber(graph->graphId()) == graphNumber(id)) {
                match = graph;
                break;
            }
        }
        if (match == nullptr) {
            return false;
        }
        declaredDrafts.push_back(match);
    }
    std::size_t bodyDeclared = 0;
    for (const auto &graph : hit.body.graphs) {
        if (graph.segment == 0) {
            ++bodyDeclared;
        }
    }
    if (bodyDeclared == 0 || bodyDeclared != declaredDrafts.size()) {
        return false;
    }
    // A hit states the facts the body's graphs and interface were written from: a body whose
    // interface does not decode, whose captures do not trial-load, or whose record cannot state
    // the facts of the declarations this program made is no hit, and the unit is declared and
    // built from its tree or its source instead.
    camel::compile::cache::UnitInterface iface;
    std::string ifaceDetail;
    if (!camel::compile::cache::decodeUnitInterface(hit.body.interfaceBytes, iface, ifaceDetail)) {
        return false;
    }
    if (declared.empty() || declaredDrafts.front() == nullptr || rootGraph() == nullptr) {
        return false;
    }
    std::vector<std::vector<std::string>> captures;
    {
        std::string why;
        if (!trialLoadCachedBody(
                hit.body,
                declared.front(),
                rootGraph()->graphId(),
                captures,
                why)) {
            return false;
        }
    }
    // The trial reads captures for every graph the body carries; the instance graphs of the second
    // segment take theirs where the encode binds the instance, at the number the instance table
    // gives it, and this build hands back the captures of the unit's declared graphs only.
    captures.resize(declaredDrafts.size());
    // The effects the record settled for the declared graphs are applied to this program's
    // declarations as the context's program applies them to its own: the body the encode loads
    // is the one they were settled for.
    camel::compile::cache::UnitRecord record;
    record.effects = hit.effects;
    std::vector<PreparedGraphEffect> prepared;
    std::string effectWhy;
    if (!prepareCachedGraphEffects(record, declaredDrafts, prepared, effectWhy)) {
        return false;
    }
    auto &info                  = program_->cacheUnits_[&unit];
    info.hit                    = true;
    info.body                   = hit.body;
    info.takenCaptures          = std::move(captures);
    info.effects                = hit.effects;
    info.graphShape             = true;
    info.effectsReady           = true;
    info.arrangementReady       = true;
    info.arrangementFingerprint = arrangementFingerprintOf(info.effects);
    info.interfaceBytes         = hit.body.interfaceBytes;
    info.interfaceFingerprint   = camel::compile::cache::interfaceFingerprintOf(iface);
    info.interfaceReady         = true;
    for (PreparedGraphEffect &effect : prepared) {
        effect.graph->setResources(effect.resources);
        if (effect.setExit) {
            effect.graph->setExitType(effect.exitType);
        }
        effects().freelyArrangedGraphs_[effect.graph] = effect.freelyArranged;
        // The context's program settled where each callee's result comes from and what it
        // allocates before its bodies were built; a caller here reads the same facts from the
        // body it takes, before any of its own bodies are built.
        effects().bodyFactsGraphs_[effect.graph] = effect.bodyFacts;
    }
    // The unit's function declarations are placeholders: their bodies are the body this
    // program loads when it is encoded, at the numbers the declarations hold. A caller that
    // names one of the functions must not build its body from the tree.
    for (auto &declaration : unit.declarations) {
        if (declaration != nullptr && declaration->graph != nullptr) {
            declaration->state = BuildState::Built;
            declaration->graph->markCachedPlaceholder(identity);
        }
    }
    return true;
}

bool Builder::buildUnitWithTakenBody(ModuleUnit &unit) {
    if (program_ == nullptr || context_ == nullptr || unit.module == nullptr ||
        cacheAppliesToThisBuilder()) {
        return false;
    }
    const auto found = program_->cacheUnits_.find(&unit);
    if (found == program_->cacheUnits_.end() || !found->second.hit ||
        found->second.body.graphs.empty()) {
        return false;
    }
    const std::vector<camel::runtime::GraphId> declared = declaredFunctionGraphs(unit);
    const std::vector<const DraftGraphBuilder *> owned  = ownedGraphs(unit);
    std::vector<const DraftGraphBuilder *> declaredDrafts;
    declaredDrafts.reserve(declared.size());
    for (const camel::runtime::GraphId id : declared) {
        const DraftGraphBuilder *match = nullptr;
        for (const DraftGraphBuilder *graph : owned) {
            if (graph != nullptr && graphNumber(graph->graphId()) == graphNumber(id)) {
                match = graph;
                break;
            }
        }
        declaredDrafts.push_back(match);
    }
    // The capture names the body records for its declared graphs were read by the trial that
    // accepted the body for this program's declarations: a body whose captures no longer match
    // the graphs is no hit and the unit is built from its tree or source.
    const std::vector<std::vector<std::string>> &bodyCaptures = found->second.takenCaptures;
    if (bodyCaptures.size() != declaredDrafts.size()) {
        program_->cacheUnits_.erase(&unit);
        return false;
    }
    for (std::size_t i = 0; i < declaredDrafts.size(); ++i) {
        DraftGraphBuilder *const graph = const_cast<DraftGraphBuilder *>(declaredDrafts[i]);
        if (graph == nullptr || bodyCaptures[i].empty() || !capturedValues_[graph].empty()) {
            continue;
        }
        program_->cachedCaptureNames_[graph] = bodyCaptures[i];
    }
    // The unit's top-level values are built from their declarations, as a hit in the context's
    // program builds them; the cached graphs' captures are the values their callers hand them.
    buildTopLevelValues(unit);
    for (const DraftGraphBuilder *graph : declaredDrafts) {
        if (graph != nullptr) {
            restoreCachedCaptures(const_cast<DraftGraphBuilder *>(graph));
        }
    }
    // The rules the unit's module declared were read with its declarations, and the build that
    // skipped the unit's bodies did not file them: the index is filed here as a hit files it.
    fileRulesOfCachedUnit(unit);
    return true;
}

void Builder::checkInterfaceRowFacts(const ModuleUnit &unit) {
    if (program_ == nullptr || context_ == nullptr || unit.module == nullptr ||
        unit.tree == nullptr) {
        return;
    }
    const auto found = program_->cacheUnits_.find(&unit);
    if (found == program_->cacheUnits_.end() || !found->second.interfaceTypes) {
        return;
    }
    const auto &info                               = found->second;
    const std::vector<std::string> &typeTable      = info.interfaceTypes->entries();
    const camel::compile::name::ModuleNames *names = nameTableFor(*unit.module);
    if (names == nullptr) {
        return;
    }
    camel::compile::cache::UnitInterface declared;
    std::string why;
    if (!camel::compile::cache::decodeUnitInterface(info.declaredInterfaceBytes, declared, why)) {
        throw std::runtime_error(
            "interface rows of unit '" + unit.module->name() + "' cannot be decoded: " + why);
    }
    const auto joinWith = [](const std::vector<std::string> &items, const char *separator) {
        std::string out;
        for (const std::string &item : items) {
            if (!out.empty()) {
                out += separator;
            }
            out += item;
        }
        return out;
    };
    const auto keyOf = [&](const std::string &namesJoined,
                           const std::string &kind,
                           const std::vector<std::string> &forms) {
        return namesJoined + "|" + kind + "|" + joinWith(forms, ",");
    };
    // What the unit's declarations say each row of the operator and pass kinds states: the URI of
    // the rule the declaration names, the entry of its closed signature in the unit's type table
    // (with the stable description that entry must be), the counts of its call form, and the
    // condition it applies under. The declarations are grouped by their node the way the facts
    // writer groups them.
    struct ExpectedRow {
        const camel::compile::name::Declaration *first = nullptr;
        camel::compile::gct::node_ptr_t node;
        std::string kind;
        bool usable = false;
        std::string gap;
        std::string uri;
        std::string signatureEntry;
        std::uint32_t sigIndex = 0;
        bool contextSignature  = false;
        std::size_t arity      = 0;
        std::size_t with       = 0;
        std::string defaultFact;
        bool hasWhen           = false;
        std::string whenHex;
        bool whenRoot = true;
        bool consumed = false;
    };
    std::unordered_map<std::string, std::vector<ExpectedRow>> expectedByKey;
    std::vector<const camel::compile::name::Declaration *> order;
    std::unordered_map<
        const camel::compile::gct::Node *,
        std::vector<const camel::compile::name::Declaration *>>
        groupOf;
    for (const auto &held : names->declarations) {
        const camel::compile::name::Declaration *declaration = held.get();
        if (declaration == nullptr || declaration->node == nullptr) {
            continue;
        }
        const camel::compile::gct::Node *key = declaration->node;
        if (!groupOf.contains(key)) {
            order.push_back(declaration);
        }
        groupOf[key].push_back(declaration);
    }
    std::unordered_map<std::string, camel::compile::name::ExportForm> exportFormOf;
    for (const camel::compile::name::ExportEntry &entry : names->exports) {
        exportFormOf[entry.name] = entry.form;
    }
    for (const camel::compile::name::Declaration *first : order) {
        const camel::compile::gct::node_ptr_t node = first->node;
        const auto &group                          = groupOf[node];
        std::vector<std::string> rowNames;
        std::vector<std::string> forms;
        for (const camel::compile::name::Declaration *declaration : group) {
            rowNames.push_back(declaration->name);
            const auto form = exportFormOf.find(declaration->name);
            forms.push_back(
                declaration->name + ":" +
                std::string(exportFormWord(
                    form == exportFormOf.end() ? camel::compile::name::ExportForm::None
                                               : form->second)));
        }
        if (rowNames.size() != 1 || node == nullptr ||
            node->type() != camel::compile::gct::NodeKind::DECL || !node->nativeDeclaration()) {
            continue;
        }
        std::string kind = first->pass ? "pass" : "";
        if (kind.empty() && first->kind == camel::compile::NameKind::Operator) {
            kind = "operator";
        }
        if (kind.empty()) {
            continue;
        }
        std::sort(forms.begin(), forms.end());
        ExpectedRow expected;
        expected.first = first;
        expected.node  = node;
        expected.kind  = kind;
        camel::core::type::FunctionType *funcType =
            node->size() > 0 && node->at(0) != nullptr
                ? camel::core::type::asFunctionType(node->at(0)->dataType())
                : nullptr;
        camel::core::type::FunctionType *described =
            funcType != nullptr && funcType->hasExitType()
                ? camel::core::type::asFunctionType(funcType->closed())
                : nullptr;
        if (described == nullptr) {
            expected.gap = "it states no closed signature";
        } else if (unit.tree->whenOf(node) != nullptr) {
            expected.gap = "it applies under a condition, which a reader cannot apply yet";
        } else if (!Builder::defaultFactsOf(
                       unit.tree->parameterDefaultsOf(node),
                       expected.defaultFact)) {
            expected.gap = "it writes a default on one of its parameters, which a row cannot state";
        } else {
            expected.usable  = true;
            const auto named = nativeOperatorUri(node);
            expected.uri =
                named.has_value()
                    ? *named
                    : camel::compile::name::moduleQualifiedKey(*unit.module, node->name());
            if (expected.uri.empty() || expected.uri.find('*') != std::string::npos ||
                expected.uri.find(' ') != std::string::npos) {
                expected.usable = false;
                expected.gap    = "its URI cannot be stated in a row field";
            }
            // The row's facts do not state the tag that grants an operator's permissions or
            // declares it a macro, so such a row stays plain and a reader reads the declaration
            // from its source: the expected row is then a gap, not a disagreement to report.
            if (expected.usable && kind == "operator") {
                try {
                    const TagFacts tagFacts = tagFactsOf(node, camel::core::tag::Func);
                    if (tagFacts.permissions != 0 ||
                        camel::core::tag::declaresMacro(tagFacts.declaration)) {
                        expected.usable = false;
                        expected.gap    = "its tag grants permissions or declares a macro";
                    }
                } catch (const std::exception &) {
                    expected.usable = false;
                    expected.gap    = "its tag cannot be read";
                }
            }
            if (expected.usable) {
                std::string detail;
                if (!camel::core::type::encodeStableType(
                        described,
                        expected.signatureEntry,
                        detail)) {
                    expected.usable = false;
                    expected.gap = "the stable type grammar cannot state its signature: " + detail;
                }
            }
            if (expected.usable) {
                // A signature that names only built-in types is read with no declaration table; one
                // that names a type of this program is read with the unit's table and the
                // declarations the unit stands in (sigctx), the way the facts writer writes it.
                camel::core::type::Type *decoded = nullptr;
                std::string decodeDetail;
                if (!camel::core::type::decodeStableType(
                        expected.signatureEntry,
                        decoded,
                        decodeDetail,
                        nullptr) ||
                    decoded == nullptr || decoded->toString() != described->toString()) {
                    decoded = nullptr;
                    decodeDetail.clear();
                    const camel::core::type::StableTypeContext context = stableTypeContext();
                    if (camel::core::type::decodeStableType(
                            expected.signatureEntry,
                            decoded,
                            decodeDetail,
                            &context) &&
                        decoded != nullptr && decoded->toString() == described->toString()) {
                        expected.contextSignature = true;
                    } else {
                        expected.usable = false;
                        expected.gap =
                            "the stable type grammar does not read its signature back: " +
                            decodeDetail;
                    }
                }
            }
            if (expected.usable) {
                std::string detail;
                if (!info.interfaceTypes->indexOf(described->typeId(), expected.sigIndex, detail) ||
                    expected.sigIndex == 0) {
                    expected.usable = false;
                    expected.gap = "its signature has no entry in the unit's type table: " + detail;
                }
            }
            if (expected.usable) {
                expected.arity = described->normTypesCount();
                expected.with  = described->withTypesCount();
            }
        }
        expectedByKey[keyOf(rowNames.front(), kind, forms)].push_back(std::move(expected));
    }
    // The rows the record carries, compared by the names, kind and forms each states.
    std::vector<std::string> problems;
    std::vector<std::string> gaps;
    std::size_t operatorRows = 0;
    std::size_t passRows     = 0;
    std::size_t compared     = 0;
    const auto reportProblem = [&](const std::string &names,
                                   const std::string &kind,
                                   const std::string &item,
                                   const std::string &got,
                                   const std::string &want) {
        problems.push_back(
            "row [" + names + " kind=" + kind + "] " + item + ": the row states '" + got +
            "', the declaration states '" + want + "'");
    };
    for (const std::string &line : declared.declarations.rows) {
        CatalogueRow row;
        if (!parseCatalogueRow(line, row)) {
            throw std::runtime_error(
                "interface rows of unit '" + unit.module->name() +
                "': a row cannot be read: " + line);
        }
        if (row.kind != "operator" && row.kind != "pass") {
            continue;
        }
        (row.kind == "operator" ? operatorRows : passRows) += 1;
        auto &bucket = expectedByKey[keyOf(row.names, row.kind, row.forms)];
        if (bucket.empty()) {
            // An operator or pass row a declaration of the facts writer does not state: the
            // declaration is no native one (an alias the name table holds as an operator, say),
            // so the row carries no facts and a reader parses it from its source span.
            gaps.push_back(
                "row [" + row.names + " kind=" + row.kind +
                "]: no native declaration states facts for it, so a reader parses its source span");
            continue;
        }
        // A row and a declaration of the same names, kind and forms stand for each other when
        // their signatures agree; declarations that share a signature are taken in order. A row
        // nothing agrees with is compared against the first declaration left.
        ExpectedRow *match = nullptr;
        for (ExpectedRow &expected : bucket) {
            if (expected.consumed) {
                continue;
            }
            if (match == nullptr) {
                match = &expected;
            }
            if (!expected.usable) {
                if (!row.hasSig) {
                    match = &expected;
                    break;
                }
                continue;
            }
            if (!row.hasSig || row.sigIndex != expected.sigIndex) {
                continue;
            }
            if (!row.hasWhen) {
                match = &expected;
                break;
            }
        }
        if (match == nullptr) {
            problems.push_back(
                "row [" + row.names + " kind=" + row.kind + "] states facts no declaration states");
            continue;
        }
        match->consumed           = true;
        const std::string rowKind = row.kind;
        if (!match->usable) {
            gaps.push_back("declaration [" + row.names + " kind=" + rowKind + "]: " + match->gap);
            continue;
        }
        ++compared;
        if (!row.hasUri || row.uri != match->uri) {
            reportProblem(row.names, rowKind, "uri", row.hasUri ? row.uri : "(none)", match->uri);
        }
        const bool sigIndexOk = row.hasSig && row.sigIndex == match->sigIndex;
        const std::string rowEntry =
            row.hasSig && row.sigIndex > 0 && row.sigIndex <= typeTable.size()
                ? hexOfBytes(typeTable[row.sigIndex - 1])
                : std::string("(no entry)");
        const std::string wantEntry = hexOfBytes(match->signatureEntry);
        if (!sigIndexOk || rowEntry != wantEntry) {
            reportProblem(
                row.names,
                rowKind,
                "signature",
                (row.hasSig ? "index " + std::to_string(row.sigIndex) + " " : "(none) ") + rowEntry,
                "index " + std::to_string(match->sigIndex) + " " + wantEntry);
        }
        if (rowKind == "operator") {
            if (!row.hasArity || row.arity != match->arity) {
                reportProblem(
                    row.names,
                    rowKind,
                    "arity",
                    row.hasArity ? std::to_string(row.arity) : "(none)",
                    std::to_string(match->arity));
            }
            if (!row.hasWith || row.with != match->with) {
                reportProblem(
                    row.names,
                    rowKind,
                    "with",
                    row.hasWith ? std::to_string(row.with) : "(none)",
                    std::to_string(match->with));
            }
        }
        if (match->hasWhen) {
            if (!row.hasWhen || row.whenHex != match->whenHex) {
                reportProblem(
                    row.names,
                    rowKind,
                    "when",
                    row.hasWhen ? row.whenHex : "(none)",
                    match->whenHex);
            }
            if (!row.hasWhenRoot || row.whenRoot != match->whenRoot) {
                reportProblem(
                    row.names,
                    rowKind,
                    "whenroot",
                    row.hasWhenRoot ? (row.whenRoot ? "1" : "0") : "(none)",
                    match->whenRoot ? "1" : "0");
            }
        } else if (row.hasWhen || row.hasWhenRoot) {
            reportProblem(
                row.names,
                rowKind,
                "when",
                row.hasWhen ? row.whenHex : "(none)",
                "(none)");
        }
        if (match->contextSignature) {
            if (!row.hasSigContext) {
                reportProblem(row.names, rowKind, "signature context", "(none)", "sigctx=1");
            }
        } else if (row.hasSigContext) {
            reportProblem(row.names, rowKind, "signature context", "sigctx=1", "(none)");
        }
        const bool wantDefaults = match->defaultFact != "-";
        if (wantDefaults || row.hasDefaults) {
            if (!row.hasDefaults || row.defaultFact != match->defaultFact) {
                reportProblem(
                    row.names,
                    rowKind,
                    "defaults",
                    row.hasDefaults ? row.defaultFact : "(none)",
                    wantDefaults ? match->defaultFact : "(none)");
            }
        }
    }
    // Declarations no row answered: every operator or pass declaration the rows do not state is
    // one the catalogue lost.
    for (auto &[key, bucket] : expectedByKey) {
        for (ExpectedRow &expected : bucket) {
            if (!expected.consumed) {
                problems.push_back(
                    "declaration [" + expected.first->name + " kind=" + expected.kind +
                    "] has no row that states it");
            }
        }
    }
    if (!problems.empty()) {
        std::string message =
            "interface rows of unit '" + unit.module->name() + "' disagree with its declarations:";
        for (const std::string &problem : problems) {
            std::fprintf(
                stderr,
                "interface-rows-problem: unit=%s %s\n",
                unit.module->name().c_str(),
                problem.c_str());
            message += " " + problem + ";";
        }
        throw std::runtime_error(message);
    }
    // A declaration whose facts a row cannot state is a row parsed from its source instead: it is
    // counted, and its reason is printed, so a row that lost its facts is not read as a plain one.
    for (const std::string &gap : gaps) {
        std::fprintf(
            stderr,
            "interface-rows-gap: unit=%s %s\n",
            unit.module->name().c_str(),
            gap.c_str());
    }
    std::fprintf(
        stderr,
        "interface-rows: unit=%s rows=%zu operator=%zu pass=%zu compared=%zu unstated=%zu\n",
        unit.module->name().c_str(),
        declared.declarations.rows.size(),
        operatorRows,
        passRows,
        compared,
        gaps.size());
}

void Builder::checkInterfaceAuxFacts(const ModuleUnit &unit) {
    if (program_ == nullptr || context_ == nullptr || unit.module == nullptr ||
        unit.tree == nullptr) {
        return;
    }
    const auto found = program_->cacheUnits_.find(&unit);
    if (found == program_->cacheUnits_.end() || !found->second.interfaceTypes) {
        return;
    }
    const auto &info                               = found->second;
    const std::vector<std::string> &typeTable      = info.interfaceTypes->entries();
    const camel::compile::name::ModuleNames *names = nameTableFor(*unit.module);
    if (names == nullptr) {
        return;
    }
    camel::compile::cache::UnitInterface declared;
    std::string why;
    if (!camel::compile::cache::decodeUnitInterface(info.declaredInterfaceBytes, declared, why)) {
        throw std::runtime_error(
            "interface auxiliary rows of unit '" + unit.module->name() +
            "' cannot be decoded: " + why);
    }
    const auto joinWith = [](const std::vector<std::string> &items, const char *separator) {
        std::string out;
        for (const std::string &item : items) {
            if (!out.empty()) {
                out += separator;
            }
            out += item;
        }
        return out;
    };
    const auto keyOf = [&](const std::string &namesJoined,
                           const std::string &kind,
                           const std::vector<std::string> &forms) {
        return namesJoined + "|" + kind + "|" + joinWith(forms, ",");
    };
    std::unordered_map<std::string, camel::compile::name::ExportForm> exportFormOf;
    for (const camel::compile::name::ExportEntry &entry : names->exports) {
        exportFormOf[entry.name] = entry.form;
    }
    // What the unit's declarations state for each tag or resource row: the tag's places it
    // applies to, its parameters with the kind each resolves to (a Value one names the entry of
    // its type in the unit's type table, with the stable description that entry must hold), its
    // type parameters and function type parameters, the aliases of an alias group and its
    // condition; the resource's modifiers and the members of its group. The written type text is
    // never a fact: a reader renders a Value parameter's type from the table entry.
    struct ExpectedAux {
        std::string name;
        std::string kind;
        bool usable = false;
        std::string gap;
        std::uint8_t on   = 0;
        std::uint8_t mods = 0;
        std::vector<AuxParamFact> params;
        std::vector<std::string> typeParams;
        std::vector<std::string> fparams;
        std::vector<std::string> aliases;
        std::vector<std::string> members;
        bool hasWhen = false;
        std::string whenHex;
        bool consumed = false;
    };
    std::unordered_map<std::string, std::vector<ExpectedAux>> expectedByKey;
    const auto expectedRowForm = [&](const std::string &name) {
        const auto form = exportFormOf.find(name);
        return name + ":" +
               std::string(exportFormWord(
                   form == exportFormOf.end() ? camel::compile::name::ExportForm::None
                                              : form->second));
    };
    for (const auto &[ident, tagId] : unit.module->declaredTags()) {
        ExpectedAux expected;
        expected.name                     = ident;
        expected.kind                     = "tag";
        expected.usable                   = true;
        const camel::core::tag::Decl *tag = camel::core::tag::get(tagId);
        if (tag == nullptr) {
            expected.usable = false;
            expected.gap    = "its declaration is not in the tag registry";
        } else {
            expected.on         = static_cast<std::uint8_t>(tag->on);
            expected.typeParams = tag->typeParams;
            expected.fparams    = tag->functionTypeParams;
            for (const Reference &alias : tag->aliases) {
                expected.aliases.push_back(alias.toString());
            }
            expected.hasWhen = !tag->when.empty();
            expected.whenHex = hexOfBytes(tag->when);
            const std::vector<camel::core::tag::ParamType> *resolved =
                unit.module->tagParameterTypes(tagId);
            if (!tag->params.empty() &&
                (resolved == nullptr || resolved->size() != tag->params.size())) {
                expected.usable = false;
                expected.gap    = "its parameter types were not resolved";
            }
            for (std::size_t i = 0; expected.usable && i < tag->params.size(); ++i) {
                AuxParamFact param;
                param.name = tag->params[i].name;
                param.kind = (*resolved)[i].kind;
                if (param.kind == camel::core::tag::ParamTypeKind::Value) {
                    camel::core::type::Type *type = (*resolved)[i].type;
                    std::string encoded;
                    std::string detail;
                    camel::core::type::Type *decoded = nullptr;
                    if (type == nullptr ||
                        !camel::core::type::encodeStableType(type, encoded, detail) ||
                        !camel::core::type::decodeStableType(encoded, decoded, detail, nullptr) ||
                        decoded == nullptr || decoded->toString() != type->toString()) {
                        expected.usable = false;
                        expected.gap    = "the stable type grammar cannot state its parameter '" +
                                          param.name + "': " + detail;
                        break;
                    }
                    std::uint32_t index = 0;
                    if (!info.interfaceTypes->indexOf(type->typeId(), index, detail) ||
                        index == 0) {
                        expected.usable = false;
                        expected.gap    = "its parameter '" + param.name +
                                          "' has no entry in the unit's type table: " + detail;
                        break;
                    }
                    param.hasTypeIndex = true;
                    param.typeIndex    = index;
                    param.typeEntry    = std::move(encoded);
                }
                expected.params.push_back(std::move(param));
            }
        }
        expectedByKey[keyOf(ident, "tag", {expectedRowForm(ident)})].push_back(std::move(expected));
    }
    for (const auto &[name, resource] : unit.module->resources()) {
        ExpectedAux expected;
        expected.name   = name;
        expected.kind   = "resource";
        expected.usable = true;
        for (std::size_t i = 0; i < camel::parse::ast::kResourceModifierCount; ++i) {
            if (resource.modifiers.hasModifier(i)) {
                expected.mods |= static_cast<std::uint8_t>(1u << i);
            }
        }
        for (const Reference &member : resource.members) {
            expected.members.push_back(member.toString());
        }
        expectedByKey[keyOf(name, "resource", {expectedRowForm(name)})].push_back(
            std::move(expected));
    }
    const auto positionsText = [](std::uint8_t bits) {
        std::string out;
        for (int bit = 0; bit < 5; ++bit) {
            const auto position = static_cast<camel::core::tag::Position>(1u << bit);
            if ((bits & static_cast<std::uint8_t>(position)) == 0) {
                continue;
            }
            if (!out.empty()) {
                out += ",";
            }
            out += std::string(camel::core::tag::positionName(position));
        }
        return out.empty() ? std::string("-") : out;
    };
    const auto modifiersText = [](std::uint8_t bits) {
        std::string out;
        for (std::size_t i = 0; i < camel::parse::ast::kResourceModifierCount; ++i) {
            if ((bits & static_cast<std::uint8_t>(1u << i)) == 0) {
                continue;
            }
            if (!out.empty()) {
                out += ",";
            }
            out += std::string(camel::parse::ast::kResourceModifierWords[i]);
        }
        return out.empty() ? std::string("-") : out;
    };
    const auto paramsText = [](const std::vector<AuxParamFact> &params) {
        std::string out;
        for (const AuxParamFact &param : params) {
            if (!out.empty()) {
                out += ";";
            }
            out += param.name + ":" + tagParamKindWord(param.kind);
            if (param.hasTypeIndex) {
                out += ":" + std::to_string(param.typeIndex);
            }
        }
        return out.empty() ? std::string("-") : out;
    };
    std::vector<std::string> problems;
    std::vector<std::string> gaps;
    std::size_t tagRows      = 0;
    std::size_t resourceRows = 0;
    std::size_t compared     = 0;
    const auto reportProblem = [&](const std::string &names,
                                   const std::string &kind,
                                   const std::string &item,
                                   const std::string &got,
                                   const std::string &want) {
        problems.push_back(
            "row [" + names + " kind=" + kind + "] " + item + ": the row states '" + got +
            "', the declaration states '" + want + "'");
    };
    const auto compareList = [&](const std::string &names,
                                 const std::string &kind,
                                 const char *item,
                                 bool has,
                                 const std::vector<std::string> &got,
                                 const std::vector<std::string> &want) {
        if (!has || got != want) {
            reportProblem(
                names,
                kind,
                item,
                has ? (got.empty() ? std::string("-") : joinWith(got, ",")) : std::string("(none)"),
                want.empty() ? std::string("-") : joinWith(want, ","));
        }
    };
    for (const std::string &line : declared.declarations.rows) {
        CatalogueRow row;
        if (!parseCatalogueRow(line, row)) {
            throw std::runtime_error(
                "interface rows of unit '" + unit.module->name() +
                "': a row cannot be read: " + line);
        }
        if (row.kind != "tag" && row.kind != "resource") {
            continue;
        }
        (row.kind == "tag" ? tagRows : resourceRows) += 1;
        auto &bucket = expectedByKey[keyOf(row.names, row.kind, row.forms)];
        if (bucket.empty()) {
            // A tag or resource row no declaration of the unit states facts for: a row a reader
            // parses from its source span. It is counted as unstated so a lost declaration is not
            // read as a plain row.
            gaps.push_back(
                "row [" + row.names + " kind=" + row.kind +
                "]: no declaration states facts for it, so a reader parses its source span");
            continue;
        }
        ExpectedAux *match = nullptr;
        for (ExpectedAux &expected : bucket) {
            if (!expected.consumed) {
                match = &expected;
                break;
            }
        }
        if (match == nullptr) {
            problems.push_back(
                "row [" + row.names + " kind=" + row.kind + "] states facts no declaration states");
            continue;
        }
        match->consumed           = true;
        const std::string rowKind = row.kind;
        if (!match->usable) {
            gaps.push_back("declaration [" + row.names + " kind=" + rowKind + "]: " + match->gap);
            continue;
        }
        ++compared;
        if (rowKind == "tag") {
            if (!row.hasOn || row.on != match->on) {
                reportProblem(
                    row.names,
                    rowKind,
                    "on",
                    row.hasOn ? positionsText(row.on) : "(none)",
                    positionsText(match->on));
            }
            bool paramsAgree = row.hasParams && row.params.size() == match->params.size();
            if (paramsAgree) {
                for (std::size_t i = 0; i < match->params.size(); ++i) {
                    if (!row.params[i].sameKindAs(match->params[i]) ||
                        row.params[i].hasTypeIndex != match->params[i].hasTypeIndex ||
                        row.params[i].typeIndex != match->params[i].typeIndex) {
                        paramsAgree = false;
                        break;
                    }
                }
            }
            if (!paramsAgree) {
                reportProblem(
                    row.names,
                    rowKind,
                    "params",
                    row.hasParams ? paramsText(row.params) : std::string("(none)"),
                    paramsText(match->params));
            }
            // A Value parameter's type index names an entry of the unit's type table: the entry
            // must hold the type the declaration resolved (the same comparison a signature index
            // gets), so a row naming another entry is not read as the right type.
            for (std::size_t i = 0;
                 row.hasParams && i < row.params.size() && i < match->params.size();
                 ++i) {
                const AuxParamFact &want = match->params[i];
                if (!want.hasTypeIndex || !row.params[i].hasTypeIndex) {
                    continue;
                }
                const std::string rowEntry =
                    row.params[i].typeIndex >= 1 && row.params[i].typeIndex <= typeTable.size()
                        ? hexOfBytes(typeTable[row.params[i].typeIndex - 1])
                        : std::string("(no entry)");
                const std::string wantEntry = hexOfBytes(want.typeEntry);
                if (rowEntry != wantEntry) {
                    reportProblem(
                        row.names,
                        rowKind,
                        "param " + want.name + " type",
                        "index " + std::to_string(row.params[i].typeIndex) + " " + rowEntry,
                        "index " + std::to_string(want.typeIndex) + " " + wantEntry);
                }
            }
            compareList(
                row.names,
                rowKind,
                "typeparams",
                row.hasTypeParams,
                row.typeParams,
                match->typeParams);
            compareList(row.names, rowKind, "fparams", row.hasFparams, row.fparams, match->fparams);
            compareList(row.names, rowKind, "aliases", row.hasAliases, row.aliases, match->aliases);
            if (match->hasWhen) {
                if (!row.hasWhen || row.whenHex != match->whenHex) {
                    reportProblem(
                        row.names,
                        rowKind,
                        "when",
                        row.hasWhen ? row.whenHex : "(none)",
                        match->whenHex);
                }
                // A tag declaration lowers to no node, so it has no condition root flag: a row
                // states `whenroot=0` and a reader reads it as false.
                if (!row.hasWhenRoot || row.whenRoot) {
                    reportProblem(
                        row.names,
                        rowKind,
                        "whenroot",
                        row.hasWhenRoot ? (row.whenRoot ? "1" : "0") : "(none)",
                        "0");
                }
            } else if (row.hasWhen || row.hasWhenRoot) {
                reportProblem(
                    row.names,
                    rowKind,
                    "when",
                    row.hasWhen ? row.whenHex : "(none)",
                    "(none)");
            }
        } else {
            if (!row.hasMods || row.mods != match->mods) {
                reportProblem(
                    row.names,
                    rowKind,
                    "mods",
                    row.hasMods ? modifiersText(row.mods) : "(none)",
                    modifiersText(match->mods));
            }
            compareList(row.names, rowKind, "members", row.hasMembers, row.members, match->members);
        }
    }
    // Declarations no row answered: every tag or resource declaration the rows do not state is
    // one the catalogue lost.
    for (auto &[key, bucket] : expectedByKey) {
        for (ExpectedAux &expected : bucket) {
            if (!expected.consumed) {
                problems.push_back(
                    "declaration [" + expected.name + " kind=" + expected.kind +
                    "] has no row that states it");
            }
        }
    }
    if (!problems.empty()) {
        std::string message = "interface auxiliary rows of unit '" + unit.module->name() +
                              "' disagree with its declarations:";
        for (const std::string &problem : problems) {
            std::fprintf(
                stderr,
                "interface-aux-rows-problem: unit=%s %s\n",
                unit.module->name().c_str(),
                problem.c_str());
            message += " " + problem + ";";
        }
        throw std::runtime_error(message);
    }
    for (const std::string &gap : gaps) {
        std::fprintf(
            stderr,
            "interface-aux-rows-gap: unit=%s %s\n",
            unit.module->name().c_str(),
            gap.c_str());
    }
    std::fprintf(
        stderr,
        "interface-aux-rows: unit=%s rows=%zu tag=%zu resource=%zu compared=%zu unstated=%zu\n",
        unit.module->name().c_str(),
        declared.declarations.rows.size(),
        tagRows,
        resourceRows,
        compared,
        gaps.size());
}

namespace {

/// The rows of a unit's record that state its declaration in text, and the declaration made from
/// them on the first lookup of a name they hold (the pending store, units.cn.md 6). A unit
/// declared from its record without those rows fills this when it reads the record; a lookup of
/// a name one of them holds builds from the unit's own text the group of rows that name stands
/// in, once.
struct PendingUnits {
    struct Unit {
        /// The rows the record leaves to the unit's text, in record order.
        std::vector<CatalogueRow> rows;
        /// A group of the rows the declaration reads with the module, parsed once before the
        /// declaration stands: the rows of the group, in the store's order, and the ASTs of
        /// their slices. The lookup that reads the group takes these ASTs instead of parsing the
        /// rows again, so a hit parses each declaration slice once.
        struct PreparedRead {
            std::vector<std::size_t> group;
            std::vector<camel::parse::ast::node_ptr_t> asts;
        };
        /// The groups the declaration reads, parsed ahead of it and not yet committed.
        std::vector<PreparedRead> prepared;
        /// The names the rows hold, as written.
        std::unordered_set<std::string> names;
        /// The names the rows export, in record order.
        std::vector<std::string> exports;
        /// The declaration check and its cleanup, kept from the record read: the check answers
        /// whether the checker accepts the declarations it is handed, with diagnostics of its own.
        std::function<bool(camel::compile::gct::Tree &)> check;
        std::function<void()> clearCheck;
        /// The fact rows the record declared beside these, so `decls=K/M` answers the rows the
        /// unit holds: the facts it was declared from and the pending rows read so far.
        std::size_t factRows = 0;
        /// The rows already read from the unit's text.
        std::vector<bool> read;
        /// The names whose group was read, or whose read gave up: a lookup of one does not read
        /// twice.
        std::unordered_set<std::string> readGroups;
        /// The rows read from the unit's text so far.
        std::size_t parsedRows = 0;
        /// The unit's source text, read once the first group is asked for: the group of a name is
        /// the rows holding it and the rows its stated relations (`deps`, `calls`, `kernels`,
        /// `rule`) and shared spans add, as `cataloguePendingGroup` reads them.
        std::shared_ptr<const std::string> source;
        /// The rows the record declared from facts, with their spans. A fact function's function
        /// node in the unit's tree has no body; the body an evaluation asks for is the declaration
        /// text this row's span names in the unit's source.
        std::vector<CatalogueRow> factRowCells;
        /// The check of one declaration read from the unit's source for an evaluation, kept from
        /// the record read: it checks the body it is handed on a tree the body read built, on a
        /// diagnostics of its own, and returns the set that owns the tree with its candidates and
        /// checker -- or null when the check does not accept the body. The module's front end is
        /// not touched: the unit's own tree keeps its check.
        std::function<std::shared_ptr<camel::compile::detail::DeclarationCheck>(
            std::unique_ptr<camel::compile::gct::Tree>)>
            evaluationCheck;
        /// The bodies evaluations asked for, by declaration ordinal, and the sets that hold the
        /// trees with the checked records of their bodies. Each declaration is read at most once.
        std::unordered_map<std::uint32_t, const camel::compile::gct::Node *> evaluationBodies;
        std::vector<std::shared_ptr<camel::compile::detail::DeclarationCheck>> evaluationSets;
        std::unordered_set<std::uint32_t> evaluationTried;
        bool built    = false;
        bool building = false;
    };
    std::unordered_map<const camel::core::module::Module *, Unit> units;
};

/// The rows of the pending store a lookup of `name` reads, in the store's order: the unread rows
/// that hold the name; the unread rows holding a name one of them states its text names (`deps`);
/// the unread rows standing at the same span as one of them (a rule's value and the side functions
/// the front end generated for it share the rule's span and are declared by the one read); the
/// unread rows of a rule declaration one of them belongs to (`rule`); the unread rows holding a
/// kernel the group's `#impl` tags name (`kernels`); the unread rows holding an operator whose
/// name the group's text states it calls (`calls`); and the unread rows whose stated names
/// (`deps`) include a name the group's rows hold. The relations are the facts the rows state;
/// the text is not scanned for them. A generic function's body is read with its declaration, so
/// the call it writes needs the rule, while a type written beside a name is not a call of that
/// name's rule. The group is closed under the relations, so a row is declared with everything its
/// declaration names and no lookup reads a row twice.
std::vector<std::size_t>
cataloguePendingGroup(const PendingUnits::Unit &pending, const std::string &name) {
    const std::size_t count = pending.rows.size();
    std::vector<bool> inGroup(count, false);
    std::vector<std::size_t> group;
    const auto add = [&](const std::size_t row) {
        if (row < count && !inGroup[row] && !pending.read[row]) {
            inGroup[row] = true;
            group.push_back(row);
        }
    };
    // The names whose declaration a row of a group can stand on: a type, function, generic,
    // value, tag or resource row's. A name an operator or a pass row holds is a rule of an
    // overload set, not a type or a predicate: `int` in a signature is the built-in type, not
    // the conversion rule.
    std::unordered_set<std::string> declarationNames;
    for (const CatalogueRow &row : pending.rows) {
        if (row.kind == "operator" || row.kind == "pass") {
            continue;
        }
        for (const std::string &heldName : row.namesList) {
            if (pending.names.contains(heldName)) {
                declarationNames.insert(heldName);
            }
        }
    }
    // The operator rows a declaration's text calls: an operator's name is not a declaration name,
    // but a generic function's body is read with its declaration (the names it calls are resolved
    // before any instance exists), so a call written in the text needs the row its rule lives on
    // in the same read. Only a name written as a call (`name(...)`, `name::<T>`) is taken; a type
    // or a value written beside such a name is not a call of its rule.
    std::unordered_set<std::string> callableOperatorNames;
    for (const CatalogueRow &row : pending.rows) {
        if (row.kind != "operator") {
            continue;
        }
        for (const std::string &heldName : row.namesList) {
            if (pending.names.contains(heldName)) {
                callableOperatorNames.insert(heldName);
            }
        }
    }
    for (std::size_t r = 0; r < count; ++r) {
        if (std::find(pending.rows[r].namesList.begin(), pending.rows[r].namesList.end(), name) !=
            pending.rows[r].namesList.end()) {
            add(r);
        }
    }
    if (group.empty()) {
        return group;
    }
    // The unit's function rows are declared together: the body's declared graphs are placed on the
    // numbers the declaration gave its function graphs, in the order of the source, so a unit whose
    // function rows are read from their text reads them all in one read -- the declared graphs are
    // then made in the source's order, before the rules of the unit register and make their
    // instances' graphs. A lookup that starts on a function row therefore takes the unit's other
    // function rows with it.
    bool functionRowLookup = false;
    for (std::size_t r = 0; r < count; ++r) {
        if (pending.rows[r].kind == "function" &&
            std::find(pending.rows[r].namesList.begin(), pending.rows[r].namesList.end(), name) !=
                pending.rows[r].namesList.end()) {
            functionRowLookup = true;
            break;
        }
    }
    if (functionRowLookup) {
        for (std::size_t r = 0; r < count; ++r) {
            if (pending.rows[r].kind == "function") {
                add(r);
            }
        }
    }
    bool changed = true;
    while (changed) {
        changed = false;
        // A rule's side functions and its value stand at one span: they are one declaration.
        const std::size_t groupSize = group.size();
        for (std::size_t i = 0; i < groupSize; ++i) {
            const CatalogueRow &row = pending.rows[group[i]];
            for (std::size_t r = 0; r < count; ++r) {
                if (inGroup[r] || pending.read[r] || pending.rows[r].start != row.start ||
                    pending.rows[r].end != row.end) {
                    continue;
                }
                add(r);
                changed = true;
            }
        }
        // A rule declaration is read whole: the rule row and the side rows its declaration
        // generates state the rule they belong to (`rule`), and a side row the side it is.
        for (std::size_t i = 0; i < groupSize; ++i) {
            const CatalogueRow &row = pending.rows[group[i]];
            if (row.rule.empty()) {
                continue;
            }
            for (std::size_t r = 0; r < count; ++r) {
                if (inGroup[r] || pending.read[r] || pending.rows[r].rule != row.rule) {
                    continue;
                }
                add(r);
                changed = true;
            }
        }
        // A row states the declarations its text names (`deps`): a type function's alias, the
        // types a signature writes, the predicate of a condition, the rules a value's initializer
        // lists, the names a generic function's body calls. A declaration read here does not ask
        // the pending store, which is building, so those rows are declared by the same read.
        for (std::size_t i = 0; i < groupSize; ++i) {
            const CatalogueRow &row = pending.rows[group[i]];
            for (const std::string &declaredName : row.deps) {
                if (!declarationNames.contains(declaredName)) {
                    continue;
                }
                for (std::size_t r = 0; r < count; ++r) {
                    if (inGroup[r] || pending.read[r]) {
                        continue;
                    }
                    const std::vector<std::string> &names = pending.rows[r].namesList;
                    if (std::find(names.begin(), names.end(), declaredName) != names.end()) {
                        add(r);
                        changed = true;
                    }
                }
            }
        }
        // A row whose stated names (`deps`) name a name the group holds is declared by the same
        // read: it names a declaration the group's rows hold, so it is read with them.
        std::unordered_set<std::string> heldNames;
        for (std::size_t i = 0; i < groupSize; ++i) {
            for (const std::string &held : pending.rows[group[i]].namesList) {
                if (pending.names.contains(held)) {
                    heldNames.insert(held);
                }
            }
        }
        if (!heldNames.empty()) {
            for (std::size_t r = 0; r < count; ++r) {
                if (inGroup[r] || pending.read[r]) {
                    continue;
                }
                for (const std::string &declaredName : pending.rows[r].deps) {
                    if (heldNames.contains(declaredName)) {
                        add(r);
                        changed = true;
                        break;
                    }
                }
            }
        }
        // The operators the group's rows state they call (`calls`) are declared by this read too:
        // a row holds the rule the call resolves to, and the call made while the declaration is
        // read does not ask the pending store (it is building).
        for (std::size_t i = 0; i < groupSize; ++i) {
            const CatalogueRow &row = pending.rows[group[i]];
            for (const std::string &calledName : row.calls) {
                if (!callableOperatorNames.contains(calledName)) {
                    continue;
                }
                for (std::size_t r = 0; r < count; ++r) {
                    if (inGroup[r] || pending.read[r]) {
                        continue;
                    }
                    const std::vector<std::string> &names = pending.rows[r].namesList;
                    if (std::find(names.begin(), names.end(), calledName) != names.end()) {
                        add(r);
                        changed = true;
                    }
                }
            }
        }
        // A rule's `#impl` tag names the kernel its body is built by (`kernels`): the kernel is an
        // operator row of the module (`native func ... from`), which `declarationNames` leaves
        // out, and the body the declaration builds resolves it while the declaration is read.
        for (std::size_t i = 0; i < groupSize; ++i) {
            const CatalogueRow &row = pending.rows[group[i]];
            for (const std::string &kernelName : row.kernels) {
                for (std::size_t r = 0; r < count; ++r) {
                    if (inGroup[r] || pending.read[r]) {
                        continue;
                    }
                    const std::vector<std::string> &names = pending.rows[r].namesList;
                    if (std::find(names.begin(), names.end(), kernelName) != names.end()) {
                        add(r);
                        changed = true;
                    }
                }
            }
        }
    }
    std::sort(group.begin(), group.end());
    return group;
}

/// The unit's source text, read once for every read of its record: the one read the check of a
/// record's rows against the source, the pending rows read later and the evaluation bodies share.
/// The context's override stands for the file when one is set. Null when the unit has no source
/// this read can open, with `why` naming which of the two it was.
std::shared_ptr<const std::string> pendingSourceText(
    const camel::core::context::context_ptr_t &context, const camel::core::module::Module &module,
    std::string *why = nullptr) {
    if (module.path().empty()) {
        if (why != nullptr) {
            *why = "the unit has no module path";
        }
        return nullptr;
    }
    std::string text;
    if (const auto override = context->sourceOverride(module.path()); override.has_value()) {
        text = *override;
    } else {
        std::ifstream input(camel::utils::pathFromUtf8(module.path()), std::ios::binary);
        if (!input.good()) {
            if (why != nullptr) {
                *why = "the unit's source file cannot be read";
            }
            return nullptr;
        }
        text.assign(std::istreambuf_iterator<char>(input), std::istreambuf_iterator<char>());
    }
    return std::make_shared<const std::string>(std::move(text));
}

/// Loads the import statements of `record` for `module`: each one is parsed and its module
/// imported, and `declare` declares the imported unit down to its declarations, the way the
/// construction tree would have. A read of a module's interface is not an import: it binds no
/// name and takes only the module's native operator group, so its unit is not declared and a
/// module the compiler carries (or a `tensor.cml` beside it) does not become a unit of this
/// program. `imports` and `importedModules` take the statements and their modules in the record's
/// order. False when one of them cannot be loaded; only the builder's own aborts and diagnostics
/// are caught, as the failure of an import, and any other failure is not this read's to swallow.
bool loadCatalogueImports(
    const camel::core::context::context_ptr_t &context, camel::core::module::Module *module,
    const camel::compile::cache::UnitRecord &record, bool declare,
    std::vector<CatalogueImport> &imports,
    std::vector<camel::core::module::module_ptr_t> &importedModules) {
    if (context == nullptr || module == nullptr) {
        return false;
    }
    for (const std::string &line : record.imports) {
        CatalogueImport import;
        if (!parseCatalogueImport(line, import)) {
            return false;
        }
        const std::size_t nsAt = import.fullPath.find("::");
        const std::string importPath =
            nsAt == std::string::npos ? import.fullPath : import.fullPath.substr(0, nsAt);
        camel::core::module::module_ptr_t imported;
        try {
            imported = context->importModule(importPath, module);
        } catch (const camel::core::error::BuildAbortException &) {
            return false;
        } catch (const camel::core::error::Diagnostic &) {
            return false;
        }
        if (imported == nullptr) {
            return false;
        }
        if (declare) {
            if (auto target =
                    std::dynamic_pointer_cast<camel::core::module::UserDefinedModule>(imported);
                target != nullptr && !target->compiling() && !import.interfaceRead) {
                bool declaredBefore = false;
                try {
                    declaredBefore = target->compile(camel::core::module::CompileStage::Declared);
                } catch (const camel::core::error::BuildAbortException &) {
                    return false;
                } catch (const camel::core::error::Diagnostic &) {
                    return false;
                }
                if (!declaredBefore) {
                    return false;
                }
            }
        }
        imports.push_back(std::move(import));
        importedModules.push_back(std::move(imported));
    }
    return true;
}

} // namespace

void Builder::installPendingHook() {
    if (program_ == nullptr || program_->exports_ == nullptr) {
        return;
    }
    // The hook holds the builder weakly. The context's own builder (the entry program's) outlives
    // its compile, so a lookup made afterwards -- a pass library or an instance program built in
    // the same context -- reaches it and reads the group it asks for; a builder of a program
    // compiled on its own is gone with it, and its lookups find nothing to ask.
    const std::weak_ptr<Builder> weak = weak_from_this();
    program_->exports_->setMissingHook(
        [weak](const camel::core::module::Module &module, const std::string &name) {
            if (const std::shared_ptr<Builder> builder = weak.lock(); builder != nullptr) {
                builder->ensurePending(module, name);
            }
        });
    // The name table answers a lookup of a name an import reads: the same ask through the same
    // one entry, so a name a record left to its text is made before the lookup is refused.
    program_->nameTable_.setMissingHook(
        [weak](const camel::core::module::Module &module, const std::string &name) {
            if (const std::shared_ptr<Builder> builder = weak.lock(); builder != nullptr) {
                builder->ensurePending(module, name);
            }
        });
    // A type is read from a module's exported types, not from these tables: a lookup that finds
    // no type asks the same one entry through the export table and reads again.
    program_->exports_->setMissingTypeHook(
        [weak](const camel::core::module::Module &module, const Reference &ref) {
            if (const std::shared_ptr<Builder> builder = weak.lock(); builder != nullptr) {
                builder->ensurePending(module, ref.toString());
            }
        });
}

void Builder::readPendingRows() {
    if (program_ == nullptr || program_->pendingUnits_ == nullptr) {
        return;
    }
    auto &store = *static_cast<PendingUnits *>(program_->pendingUnits_.get());
    std::vector<const camel::core::module::Module *> held;
    held.reserve(store.units.size());
    for (const auto &entry : store.units) {
        held.push_back(entry.first);
    }
    for (const camel::core::module::Module *module : held) {
        std::vector<std::string> names;
        if (const auto found = store.units.find(module); found != store.units.end()) {
            names.assign(found->second.names.begin(), found->second.names.end());
        }
        for (const std::string &name : names) {
            ensurePending(*module, name);
        }
    }
}

void Builder::ensurePending(const camel::core::module::Module &module, const std::string &name) {
    if (program_ == nullptr || context_ == nullptr || program_->pendingUnits_ == nullptr) {
        return;
    }
    auto &store     = *static_cast<PendingUnits *>(program_->pendingUnits_.get());
    const auto held = store.units.find(&module);
    if (held == store.units.end()) {
        return;
    }
    PendingUnits::Unit &pending = held->second;
    // A name the pending rows do not hold is a name the unit does not declare; a name whose group
    // was read already, a unit whose rows were read already, and one being read now (a lookup of
    // its own rows during that read) answer from what its declaration holds.
    if (pending.built || pending.building || !pending.names.contains(name) ||
        pending.readGroups.contains(name)) {
        return;
    }
    const auto slot = program_->units_.find(&module);
    if (slot == program_->units_.end() || slot->second == nullptr ||
        slot->second->tree == nullptr) {
        return;
    }
    ModuleUnit &unit = *slot->second;
    Builder &target  = builderFor(unit);
    if (&target != this) {
        target.ensurePending(module, name);
        return;
    }
    // The unit's source: the text the record's rows were checked against when the record was
    // taken, held on the store. A unit whose store holds no text was declared without the check,
    // and a source that cannot be opened is a defect of that read: the record is dropped, since
    // the rows it states cannot be read from the text they name.
    if (pending.source == nullptr) {
        std::string why;
        pending.source = pendingSourceText(context_, *unit.module, &why);
        if (pending.source == nullptr) {
            dropCatalogueRecord(*unit.module, "pending", "source-context: " + why);
            pending.built = true;
            return;
        }
    }
    // The rows the lookup reads: the group of the name, in the store's order (the rows stand in
    // the source's order). A name whose rows were all read with another group reads nothing.
    const std::vector<std::size_t> group = cataloguePendingGroup(pending, name);
    if (group.empty()) {
        pending.readGroups.insert(name);
        return;
    }
    std::vector<std::string> groupExports;
    for (const std::size_t r : group) {
        const CatalogueRow &row = pending.rows[r];
        for (const std::string &exported : row.namesList) {
            if (row.exported(exported)) {
                groupExports.push_back(exported);
            }
        }
    }
    // The rows are read once: the store's guard lets a lookup made while the group is being
    // declared through.
    struct Reading {
        PendingUnits::Unit &pending;
        ~Reading() { pending.building = false; }
    } reading{pending};
    pending.building           = true;
    // The declarations the unit already holds stand at the root when the rows are added, so
    // their count is the index the declarations the rows add begin at.
    std::size_t declaredBefore = 0;
    if (unit.tree->root() != nullptr) {
        for (std::size_t i = 0; i < unit.tree->root()->size(); ++i) {
            if (unit.tree->root()->at(i)->type() != camel::compile::gct::NodeKind::EXPT) {
                ++declaredBefore;
            }
        }
    }
    const std::string unitName = module.name();
    // The read is charged to its own phase and counters, not to the unit's declaration: a hit
    // unit parses, lowers, checks and declares nothing unless a name its record left pending is
    // asked for, and then the read is the separate `cache.pending` row.
    camel::utils::phase::Scope pendingScope("cache.pending", unitName);
    // The one reading of "a pending row does not read back": the lookup that asked is answered
    // from the unit as it was declared, the miss is counted by the stage and the reason
    // (`cache.miss.pending.<reason>`), and the reason is logged.
    bool read = false;
    std::string why;
    std::string missKey = "read";
    auto miss           = [&](const char *reason, const std::string &detail) {
        why     = std::string(reason) + ": " + detail;
        missKey = reason;
    };
    std::vector<camel::parse::ast::node_ptr_t> slicesAst;
    const auto prepared = std::find_if(
        pending.prepared.begin(),
        pending.prepared.end(),
        [&](const PendingUnits::Unit::PreparedRead &one) { return one.group == group; });
    if (prepared != pending.prepared.end()) {
        // The group was parsed before the declaration stood: the lookup declares the held parse
        // instead of parsing the rows a second time.
        slicesAst = std::move(prepared->asts);
        pending.prepared.erase(prepared);
        read = true;
    } else {
        std::vector<CatalogueSlice> parsedSlices;
        try {
            read = parseCatalogueSlices(
                context_,
                unit.module,
                *pending.source,
                pending.rows,
                group,
                parsedSlices,
                slicesAst,
                miss,
                "cache.pending.parse");
        } catch (const camel::core::error::BuildAbortException &) {
            // The parse of a slice aborts: the lookup that asked keeps the declaration the record
            // gave and no exception leaves the lookup.
            read    = false;
            why     = "parse: the declaration slices report an abort";
            missKey = "parse";
        } catch (const camel::core::error::Diagnostic &) {
            read    = false;
            why     = "parse: the declaration slices report a diagnostic";
            missKey = "parse";
        }
    }
    if (read) {
        std::vector<camel::parse::ast::node_ptr_t> slices;
        slices.reserve(slicesAst.size());
        for (auto &ast : slicesAst) {
            slices.push_back(std::move(ast));
        }
        try {
            read = camel::compile::gct::Builder(context_, unit.module)
                       .buildSlicesInto(*unit.tree, slices, groupExports, unit.diags);
        } catch (const camel::core::error::BuildAbortException &) {
            read = false;
        } catch (const camel::core::error::Diagnostic &) {
            read = false;
        }
        if (!read) {
            why     = "gct: the slices do not lower";
            missKey = "gct";
        }
    }
    if (read) {
        // The rows stand in the unit's tree now: the reading the declaration-site check of a
        // generic template took of the names the module's tree carries is taken again, so a
        // name the rows declare (a kernel of a function read earlier) is seen as the source's.
        unit.sourceNamesRead = false;
        unit.sourceNames.clear();
        // The checker rejected the declarations read from the rows: the unit keeps the
        // declaration it was given, its names are dropped and the reason is logged. A source
        // that changed under a record is the one way here; the unit is not declared from it.
        const auto dropCheck = [&](const char *reason, const char *detail) {
            if (pending.clearCheck) {
                pending.clearCheck();
            }
            program_->nameTable_.release(module);
            why     = std::string(reason) + ": " + detail;
            missKey = reason;
            read    = false;
        };
        try {
            rebuildNamesInPlace(unit.module, *unit.tree);
            if (pending.check && !pending.check(*unit.tree)) {
                dropCheck(
                    "check",
                    "the checker does not accept the declarations read from the rows");
            } else {
                declarePendingUnit(unit.module, unit, declaredBefore);
            }
        } catch (const camel::core::error::BuildAbortException &) {
            dropCheck("check", "the declarations read from the rows report an abort");
        } catch (const camel::core::error::Diagnostic &) {
            dropCheck("check", "the declarations read from the rows report a diagnostic");
        }
    }
    if (read) {
        // The rows stand in the unit's tree now: the hit row counts the rows the unit holds
        // (`decls=K/M`), the facts it was declared from and the pending rows read so far.
        for (const std::size_t r : group) {
            pending.read[r] = true;
        }
        pending.parsedRows += group.size();
        for (const std::size_t r : group) {
            for (const std::string &heldName : pending.rows[r].namesList) {
                pending.readGroups.insert(heldName);
            }
        }
        if (pending.parsedRows >= pending.rows.size()) {
            pending.built = true;
        }
        if (const auto cacheUnit = program_->cacheUnits_.find(&unit);
            cacheUnit != program_->cacheUnits_.end()) {
            cacheUnit->second.declarationsParsed = pending.factRows + pending.parsedRows;
        }
        if (const auto declared = program_->pendingDeclaredInterfaces_.find(unit.module.get());
            declared != program_->pendingDeclaredInterfaces_.end()) {
            declared->second.parsedRows = pending.factRows + pending.parsedRows;
        }
    } else {
        // The rows did not read back after the record was taken: the check the facts read made
        // against the source before it declared anything found them there, so the failure is the
        // reader's defect. The record is dropped, a debug build stops, and the lookup keeps the
        // declaration the unit was declared with; a lookup of any other name it holds is not read
        // again.
        pending.built = true;
        dropCatalogueRecord(
            module,
            "pending",
            (missKey.empty() ? std::string("read") : missKey) + ": " + why);
    }
    camel::utils::phase::count("cache.pending.units", 1);
    if (read) {
        std::size_t templates = 0;
        for (const std::size_t r : group) {
            if (pending.rows[r].kind == "generic") {
                ++templates;
            }
        }
        camel::utils::phase::count("cache.pending.rows", group.size());
        camel::utils::phase::count("cache.pending.templates", templates);
        CAMEL_LOG_INFO_S(
            "Module",
            "Module '{}' reads {} of its {} pending declaration row(s) ({}) on the first lookup of "
            "'{}'.",
            unitName,
            group.size(),
            pending.rows.size(),
            std::to_string(templates) + " template(s)",
            name);
    }
}

const GCT::Node *Builder::evaluatedBodyOf(const GCT::TypedTree::ResolutionRecord &resolution) {
    if (resolution.checkedBody != nullptr &&
        resolution.checkedBody->type() == GCT::NodeKind::FUNC &&
        resolution.checkedBody->size() >= 2) {
        return resolution.checkedBody;
    }
    if (resolution.checkedBody != nullptr) {
        CAMEL_LOG_INFO_S(
            "Module",
            "Module '{}': the resolved body of '{}' is not a function with a body ({} node, {} "
            "child(ren)); the record's declaration is read from its source.",
            module_ != nullptr ? module_->name() : std::string(),
            resolution.selectedModule != nullptr ? resolution.selectedModule->name()
                                                 : std::string(),
            resolution.checkedBody->type() == GCT::NodeKind::FUNC ? "FUNC" : "other",
            resolution.checkedBody->size());
    }
    // A declaration the record selected by its stable identity is one the unit's name table
    // holds: a fact row's declaration, whose function node in the unit's tree carries no body. A
    // generic instance copy is the checker's own body and is never read here.
    if (resolution.selectedModule == nullptr ||
        resolution.selectedDeclarationOrdinal ==
            GCT::TypedTree::ResolutionRecord::kNoDeclarationOrdinal ||
        !resolution.instanceKey.empty()) {
        return nullptr;
    }
    if (program_ == nullptr || program_->pendingUnits_ == nullptr) {
        return nullptr;
    }
    PendingUnits &store = *static_cast<PendingUnits *>(program_->pendingUnits_.get());
    const auto held     = store.units.find(resolution.selectedModule);
    if (held == store.units.end()) {
        return nullptr;
    }
    PendingUnits::Unit &pending = held->second;
    const std::uint32_t ordinal = resolution.selectedDeclarationOrdinal;
    if (const auto body = pending.evaluationBodies.find(ordinal);
        body != pending.evaluationBodies.end()) {
        return body->second;
    }
    if (pending.evaluationTried.contains(ordinal)) {
        return nullptr;
    }
    const auto slot = program_->units_.find(resolution.selectedModule);
    if (slot == program_->units_.end() || slot->second == nullptr ||
        slot->second->tree == nullptr) {
        return nullptr;
    }
    // The unit's own builder reads the declaration from its source: the declaration check it
    // keeps on the front end is the one the record read left it.
    Builder &target = builderFor(*slot->second);
    if (&target != this) {
        return target.evaluatedBodyOf(resolution);
    }
    if (!pending.evaluationTried.insert(ordinal).second) {
        return nullptr;
    }
    ModuleUnit &unit                               = *slot->second;
    const camel::compile::name::ModuleNames *names = nameTableFor(*unit.module);
    const std::string functionName = names != nullptr && ordinal < names->declarations.size() &&
                                             names->declarations[ordinal] != nullptr
                                         ? names->declarations[ordinal]->name
                                         : std::string();
    const auto miss                = [&](const char *stage, const std::string &why) {
        noteCacheMiss("evaluation", stage);
        CAMEL_LOG_INFO_S(
            "Module",
            "Module '{}' keeps its record's declaration: the fact function '{}' is not read from "
            "its source ({}: {}).",
            unit.module->name(),
            functionName,
            stage,
            why);
        return nullptr;
    };
    if (names == nullptr || ordinal >= names->declarations.size()) {
        return miss("declaration", "the name table holds no declaration at the selected ordinal");
    }
    const camel::compile::name::Declaration *decl = names->declarations[ordinal].get();
    if (decl == nullptr || decl->kind != camel::compile::NameKind::Function ||
        decl->node == nullptr || decl->node->type() != GCT::NodeKind::DECL ||
        !decl->node->isFunc() || unit.tree == nullptr || unit.tree->root() == nullptr) {
        return miss("declaration", "the selected declaration is not a function declaration");
    }
    if (decl->definition != nullptr && decl->definition->type() == GCT::NodeKind::FUNC &&
        decl->definition->size() >= 2) {
        return decl->definition;
    }
    // The function's row is the row its declaration node stands at: the declaration nodes of the
    // facts tree are built in the source order of the function and type rows, so the row is the
    // one of the same name at the same position among the declaration nodes of that name.
    std::size_t sameBefore                     = 0;
    bool foundDecl                             = false;
    const camel::compile::gct::node_ptr_t root = unit.tree->root();
    for (std::size_t i = 0; i < root->size(); ++i) {
        const camel::compile::gct::node_ptr_t &child = root->at(i);
        if (child == nullptr || child->type() != GCT::NodeKind::DECL) {
            continue;
        }
        if (child == decl->node) {
            foundDecl = true;
            break;
        }
        if (child->isFunc() && child->name() == decl->name) {
            ++sameBefore;
        }
    }
    if (!foundDecl || pending.factRowCells.empty()) {
        return miss(
            "row",
            !foundDecl ? "the declaration node is not a child of the unit's tree root"
                       : "the unit holds no fact row cells");
    }
    std::vector<std::size_t> functionRows;
    for (std::size_t r = 0; r < pending.factRowCells.size(); ++r) {
        const CatalogueRow &row = pending.factRowCells[r];
        if (row.kind == "function" && !row.namesList.empty() &&
            row.namesList.front() == decl->name) {
            functionRows.push_back(r);
        }
    }
    std::sort(
        functionRows.begin(),
        functionRows.end(),
        [&](const std::size_t left, const std::size_t right) {
            const CatalogueRow &a = pending.factRowCells[left];
            const CatalogueRow &b = pending.factRowCells[right];
            if (a.start != b.start) {
                return a.start < b.start;
            }
            if (a.end != b.end) {
                return a.end < b.end;
            }
            return left < right;
        });
    if (sameBefore >= functionRows.size()) {
        return miss("row", "no fact row of the unit's function kind stands at this declaration");
    }
    const std::size_t rowIndex = functionRows[sameBefore];
    const GCT::node_ptr_t body = sourceBodyAtRow(unit, rowIndex, functionName, "evaluation");
    if (body != nullptr) {
        // The body read is the declaration's body for every later evaluation of the same
        // selection: the check has run once and the tree that holds its records stays with the
        // store.
        pending.evaluationBodies[ordinal] = body;
    }
    return body;
}

GCT::node_ptr_t Builder::sourceBodyAtRow(
    ModuleUnit &unit, std::size_t rowIndex, const std::string &functionName, const char *what) {
    if (program_ == nullptr || program_->pendingUnits_ == nullptr || unit.module == nullptr) {
        return nullptr;
    }
    PendingUnits &store = *static_cast<PendingUnits *>(program_->pendingUnits_.get());
    const auto held     = store.units.find(unit.module.get());
    if (held == store.units.end()) {
        return nullptr;
    }
    PendingUnits::Unit &pending = held->second;
    // A body that does not read back after the record was taken is the record reader's defect:
    // the rows were checked against the source when the record was taken, and the check found the
    // body's row there. The record is dropped and a debug build stops.
    const auto miss = [&](const char *stage, const std::string &why) {
        dropCatalogueRecord(
            *unit.module,
            what,
            "the fact function '" + functionName + "' is not read from its source (" +
                std::string(stage) + ": " + why + ")");
        return GCT::node_ptr_t{};
    };
    // The unit's source: the text the record's rows were checked against when the record was
    // taken. A store without it was filled without the check, and a source that cannot be opened
    // is a defect of that read.
    if (pending.source == nullptr) {
        if (context_ == nullptr) {
            return miss("source-context", "the module has no source context");
        }
        std::string sourceWhy;
        pending.source = pendingSourceText(context_, *unit.module, &sourceWhy);
        if (pending.source == nullptr) {
            return miss("source-context", sourceWhy);
        }
    }
    // The declaration's text is the one the row's span names, read the way a pending row is: its
    // namespace blocks and `using namespace` written in, its head's hash checked, its body taken
    // to the brace that closes it.
    std::vector<CatalogueSlice> parsedSlices;
    std::vector<camel::parse::ast::node_ptr_t> sliceAsts;
    std::string why;
    const auto parseMiss = [&](const char *reason, const std::string &detail) {
        why = std::string(reason) + ": " + detail;
    };
    const std::string parsePhase = std::string("cache.") + what + ".parse";
    if (!parseCatalogueSlices(
            context_,
            unit.module,
            *pending.source,
            pending.factRowCells,
            {rowIndex},
            parsedSlices,
            sliceAsts,
            parseMiss,
            parsePhase.c_str())) {
        return miss("parse", why);
    }
    std::vector<camel::parse::ast::node_ptr_t> slices;
    slices.reserve(sliceAsts.size());
    for (auto &ast : sliceAsts) {
        slices.push_back(std::move(ast));
    }
    // The body is lowered and checked on a tree of its own, on diagnostics of its own: the unit's
    // declarations are already declared and its diagnostics are not this read's to report on.
    auto trial = std::make_shared<camel::core::error::Diagnostics>(
        unit.module->name(),
        unit.diags != nullptr ? unit.diags->modulePath() : std::string(),
        unit.diags != nullptr ? unit.diags->sourceContext() : nullptr);
    if (unit.diags != nullptr) {
        trial->setConfig(unit.diags->getConfig());
        trial->setModuleIdentity(unit.diags->moduleIdentity());
    }
    std::unique_ptr<camel::compile::gct::Tree> scratch;
    try {
        scratch =
            camel::compile::gct::Builder(context_, unit.module).buildSlices(slices, {}, trial);
    } catch (const camel::core::error::BuildAbortException &) {
        scratch.reset();
    } catch (const camel::core::error::Diagnostic &) {
        scratch.reset();
    }
    if (scratch == nullptr || scratch->root() == nullptr) {
        std::string firstError;
        const std::vector<const camel::core::error::Diagnostic *> errors = trial->errors();
        if (!errors.empty() && errors.front() != nullptr) {
            firstError = errors.front()->name + ": " + errors.front()->message;
        }
        return miss("gct", firstError.empty() ? "the slice tree is not built" : firstError);
    }
    std::shared_ptr<camel::compile::detail::DeclarationCheck> checked;
    if (!pending.evaluationCheck) {
        return miss("check", "the checker does not accept the body read from its source");
    }
    checked = pending.evaluationCheck(std::move(scratch));
    if (checked == nullptr || checked->tree == nullptr) {
        return miss("check", "the checker does not accept the body read from its source");
    }
    // The checked body is the function node the check recorded its body under; the set holds the
    // tree with its records and stays alive with the store.
    const camel::compile::gct::node_ptr_t checkedRoot = checked->tree->root();
    GCT::node_ptr_t body;
    for (std::size_t i = 0; i < checkedRoot->size(); ++i) {
        const camel::compile::gct::node_ptr_t &child = checkedRoot->at(i);
        if (child != nullptr && child->type() == GCT::NodeKind::FUNC &&
            child->name() == functionName && child->size() >= 2) {
            body = child;
            break;
        }
    }
    if (body == nullptr) {
        return miss("body", "the checked tree holds no function node of that name with a body");
    }
    const GCT::Tree *retained = checked->tree.get();
    pending.evaluationSets.push_back(std::move(checked));
    program_->evaluationTreeModules_[retained] = unit.module.get();
    return body;
}

GCT::node_ptr_t Builder::bodyFromSourceForDiagnostic(const TopLevelDeclaration &declaration) {
    ModuleUnit *unit = declaration.unit;
    if (unit == nullptr || unit->tree == nullptr || unit->tree->root() == nullptr ||
        unit->module == nullptr || declaration.gct == nullptr ||
        declaration.gct->type() != GCT::NodeKind::FUNC || program_ == nullptr ||
        program_->pendingUnits_ == nullptr) {
        return nullptr;
    }
    PendingUnits &store = *static_cast<PendingUnits *>(program_->pendingUnits_.get());
    const auto held     = store.units.find(unit->module.get());
    if (held == store.units.end()) {
        return nullptr;
    }
    PendingUnits::Unit &pending = held->second;
    const std::string name      = declaration.gct->name();
    // The function is the k-th declaration of its name in the unit's tree: the k-th function row
    // of the unit's facts is the text it writes, the way an evaluation reads a fact function's
    // row. (The rows are the unit's, in source order; a generic template's row is counted here as
    // its declaration node is.)
    std::size_t sameBefore                     = 0;
    bool found                                 = false;
    const camel::compile::gct::node_ptr_t root = unit->tree->root();
    for (std::size_t i = 0; i < root->size(); ++i) {
        const camel::compile::gct::node_ptr_t &child = root->at(i);
        if (child == nullptr) {
            continue;
        }
        if (child == declaration.gct) {
            found = true;
            break;
        }
        if (child->type() == GCT::NodeKind::FUNC && child->name() == name) {
            ++sameBefore;
        }
    }
    if (!found) {
        return nullptr;
    }
    std::vector<std::size_t> functionRows;
    for (std::size_t r = 0; r < pending.factRowCells.size(); ++r) {
        const CatalogueRow &row = pending.factRowCells[r];
        if (row.kind == "function" && !row.namesList.empty() && row.namesList.front() == name) {
            functionRows.push_back(r);
        }
    }
    std::sort(
        functionRows.begin(),
        functionRows.end(),
        [&](const std::size_t left, const std::size_t right) {
            const CatalogueRow &a = pending.factRowCells[left];
            const CatalogueRow &b = pending.factRowCells[right];
            if (a.start != b.start) {
                return a.start < b.start;
            }
            if (a.end != b.end) {
                return a.end < b.end;
            }
            return left < right;
        });
    if (sameBefore >= functionRows.size()) {
        return nullptr;
    }
    // The unit's record has no node of the function's body: the write and its position are read
    // from the declaration text the row's span names, as the cold compile reads them.
    CAMEL_LOG_INFO_S(
        "Module",
        "Module '{}': the function '{}' a rule condition calls is a cache hit's placeholder; its "
        "declaration is read from the unit's source to report the effect.",
        unit->module->name(),
        name);
    return sourceBodyAtRow(*unit, functionRows[sameBefore], name, "diagnostic");
}

compile_graph_ptr_t Builder::conditionCalleeBody(const compile_graph_ptr_t &placeholder) {
    if (placeholder == nullptr || program_ == nullptr || !placeholder->isCachedPlaceholder()) {
        return nullptr;
    }
    const auto known = program_->topLevelFunctions_.find(placeholder.get());
    if (known == program_->topLevelFunctions_.end() || known->second == nullptr) {
        return nullptr;
    }
    TopLevelDeclaration &declaration = *known->second;
    if (declaration.unit == nullptr || declaration.graph == nullptr ||
        declaration.state != BuildState::Built) {
        return nullptr;
    }
    // The function's own unit's builder reads one declaration's source body: one draft per callee,
    // kept for the program's reports, as a cold body is one per callee.
    Builder &owner = builderFor(*declaration.unit);
    if (const auto made = owner.conditionCalleeBodies_.find(placeholder.get());
        made != owner.conditionCalleeBodies_.end()) {
        return made->second;
    }
    owner.conditionCalleeBodies_[placeholder.get()] = nullptr;
    const GCT::node_ptr_t body = owner.bodyFromSourceForDiagnostic(declaration);
    if (body == nullptr) {
        return nullptr;
    }
    compile_graph_ptr_t graph = owner.buildConditionCalleeBody(declaration, body);
    owner.conditionCalleeBodies_[placeholder.get()] = graph;
    return graph;
}

compile_graph_ptr_t Builder::buildConditionCalleeBody(
    const TopLevelDeclaration &declaration, const GCT::node_ptr_t &body) {
    if (body == nullptr || body->size() < 2 || declaration.unit == nullptr ||
        declaration.unit->module == nullptr || declaration.graph == nullptr) {
        return nullptr;
    }
    // The body is built on diagnostics of its own: the unit's declarations were reported when the
    // unit was declared and the body's errors are the record's to replay, not this read's to
    // report a second time.
    auto silent = std::make_shared<camel::core::error::Diagnostics>(
        declaration.unit->module->name(),
        declaration.unit->diags != nullptr ? declaration.unit->diags->modulePath() : std::string(),
        declaration.unit->diags != nullptr ? declaration.unit->diags->sourceContext() : nullptr);
    if (declaration.unit->diags != nullptr) {
        silent->setConfig(declaration.unit->diags->getConfig());
        silent->setModuleIdentity(declaration.unit->diags->moduleIdentity());
    }
    compile_graph_ptr_t graph;
    const bool ran = inModule(
        declaration.unit->module,
        [&](Builder &self) {
            const GCT::Tree *tree = GCT::Tree::of(body);
            if (tree == nullptr || !self.appliedDecoratorsOf(body).empty()) {
                return; // a decorated function's graph is the decorators' work, not its body
            }
            camel::core::type::Type *const type =
                body->at(0) != nullptr ? body->at(0)->dataType() : nullptr;
            camel::core::type::FunctionType *const funcType =
                camel::core::type::asFunctionType(type);
            if (funcType == nullptr || self.isGenericHere(funcType, body)) {
                return;
            }
            compile_graph_ptr_t draft = createCompileGraph(
                self.draftOwners(),
                *self.context_->sourceContext(),
                self.context_->graphIds().allocate(),
                funcType,
                nullptr,
                body->name(),
                parameterPortOrigins(self.context_, body));
            self.noteGraphCreator(draft.get());
            self.namespacePath_.clear();
            if (const auto *path = tree->namespaceOf(body); path != nullptr) {
                self.namespacePath_ = *path;
            }
            UsingScope usings(self, tree->usingsOf(body));
            self.graphGctOf_[draft.get()] = body;
            self.currGraph_               = draft;
            self.enterGraphScope(draft, body->name());
            const TagFacts tags{};
            // The graph is the report's, not a body of the unit the build is on: the unit's built
            // bodies are the bodies its own build made, which the encoder and the warnings read.
            // A body built inside it (a lambda) is the report's too.
            std::vector<compile_graph_ptr_t> &bodies = self.currentUnit()->builtBodies;
            const std::size_t bodiesBefore           = bodies.size();
            try {
                struct DeclarationScope {
                    camel::core::attr::AttrSetId &slot;
                    camel::core::attr::AttrSetId outer;
                    explicit DeclarationScope(camel::core::attr::AttrSetId &s) : slot(s), outer(s) {
                        slot = camel::core::attr::kNoAttrs;
                    }
                    ~DeclarationScope() { slot = outer; }
                } declarationScope(self.enclosingDeclaration_);
                self.buildFuncBody(body, draft, funcType, body->name(), tags, nullptr);
            } catch (const camel::core::error::BuildAbortException &) {
                draft.reset();
            } catch (camel::core::error::Diagnostic &) {
                draft.reset();
            }
            self.leaveScope();
            bodies.resize(bodiesBefore);
            if (draft != nullptr) {
                // The report names the function the way the cold compile's graph is named.
                draft->setName(declaration.graph->name());
            }
            graph = draft;
        },
        silent);
    return ran ? graph : nullptr;
}

bool Builder::declareUnitBeforeParse(
    const camel::core::module::module_ptr_t &module,
    std::unique_ptr<camel::compile::gct::Tree> &tree,
    const std::function<bool(camel::compile::gct::Tree &)> &typeCheck,
    const std::function<bool(camel::compile::gct::Tree &)> &declarationCheck,
    const std::function<void()> &clearCheck,
    const std::function<std::shared_ptr<camel::compile::detail::DeclarationCheck>(
        std::unique_ptr<camel::compile::gct::Tree>)> &evaluationCheck) {
    tree.reset();
    if (module == nullptr || program_ == nullptr || context_ == nullptr || !cacheEntryCompiling_ ||
        !camel::compile::cache::enabled() || !cacheAppliesToThisBuilder()) {
        return false;
    }
    if (context_->mainModule() == module || module->path().empty()) {
        return false;
    }
    // A module whose declarations this program already holds keeps them: the record is not read
    // and the source path answers.
    if (program_->units_.find(module.get()) != program_->units_.end() ||
        program_->nameTable_.find(module.get()) != nullptr) {
        return false;
    }
    // The declaration this read makes belongs to the program whose scope is current, or to the
    // context's entry program outside any scope; the scope keeps that assembly current for the
    // deep helpers of the declaration, as `declareModule` does for a module declared from source.
    ProgramAssembly &declaration = declarationAssembly();
    ensureRootGraph(declaration);
    ProgramAssemblyScope activeDeclaration(*this, declaration);
    installPendingHook();
    camel::compile::cache::UnitCacheKeys keys = camel::compile::cache::keysForUnit(module->path());
    keys.importsFingerprint.clear();
    camel::compile::cache::UnitCacheReading reading =
        camel::compile::cache::readUnitCacheBeforeImports(keys, &unitCacheImages());
    // Without the imports key the answer is a record that agreed on every other key; the read at
    // the unit's build states the imports key and decides the hit itself.
    if ((reading.outcome != camel::compile::cache::UnitCacheOutcome::Hit &&
         reading.outcome != camel::compile::cache::UnitCacheOutcome::RecordOnly) ||
        !reading.recordPresent || !reading.bodyPresent) {
        const std::string_view outcome = camel::compile::cache::outcomeName(reading.outcome);
        noteCacheMiss("read", outcome);
        noteCacheDecline(*module, sourceWhyOf(reading.outcome));
        CAMEL_LOG_INFO_S(
            "Module",
            "Module '{}' is not declared from its record: no usable record ({}: {}).",
            module->name(),
            outcome,
            reading.detail);
        return false;
    }
    const camel::compile::cache::UnitRecord &record = reading.record;
    // The record's own facts are decoded here, once, when the record is first taken in
    // (`recordDecode`): the facts read and the body read both take the record this decode read,
    // and a record that does not read back is no record either of them takes. The unit is
    // declared from its source and the source build writes the record again.
    if (recordBad(*module, reading)) {
        return false;
    }
    // A module whose declarations are no more than its tags (or nothing at all): a record whose
    // catalogue is empty, whose imports reach no unit, and whose body holds no graph. Its
    // declaration is the empty one plus the tags the record's rows declare, and no source is
    // read for it. A record whose catalogue is not empty is declared from the facts its rows
    // state, and a record whose rows do not state them is answered after its source is read for
    // its declarations.
    const bool tagsOnly = record.imports.empty() && record.importUnits.empty() &&
                          record.effects.empty() && record.functionGraphs == 0 &&
                          reading.body.graphs.empty() && !record.declaredInterface.empty() &&
                          !record.declaredInterfaceFingerprint.empty();
    if (!tagsOnly) {
        return declareUnitFromCatalogueFacts(
            module,
            reading,
            tree,
            typeCheck,
            declarationCheck,
            clearCheck,
            evaluationCheck);
    }
    camel::compile::cache::UnitInterface declared;
    std::string why;
    if (!camel::compile::cache::decodeUnitInterface(record.declaredInterface, declared, why)) {
        noteCacheMiss("tags", "interface");
        noteCacheDecline(*module, "facts");
        CAMEL_LOG_INFO_S(
            "Module",
            "Module '{}' is not declared from its record: the tag-only record's declared "
            "interface does not read back: {}.",
            module->name(),
            why);
        return false;
    }
    if (!declared.entries.empty() || !declared.templates.empty() ||
        !declared.declarations.rows.empty() || !declared.declarations.inferred.empty()) {
        // The record's catalogue states declarations: the rows state them as facts, or the type
        // functions and generic functions among them are left to the unit's text and read when a
        // lookup holds one of their names (units.cn.md 6). The facts path decides which, from the
        // rows; only the tag-only shape is settled here.
        return declareUnitFromCatalogueFacts(
            module,
            reading,
            tree,
            typeCheck,
            declarationCheck,
            clearCheck,
            evaluationCheck);
    }
    auto user = std::dynamic_pointer_cast<camel::core::module::UserDefinedModule>(module);
    if (user == nullptr) {
        noteCacheMiss("tags", "module");
        noteCacheDecline(*module, "facts");
        return false;
    }
    // The record's tag declarations are declared on the module before its declaration tree is
    // built: a module whose declarations are its tags alone has no source read to declare them
    // from, and its interface is empty, so the record's tag rows are its only declaration. A tag
    // row this build cannot restore leaves the record no answer, and the source declares the
    // module, tags and all.
    if (!record.tags.empty()) {
        std::string tagDetail;
        if (!restoreTagDecls(*module, record.tags, *program_->exports_, tagDetail)) {
            noteCacheMiss("tags", "tags");
            noteCacheDecline(*module, "facts");
            CAMEL_LOG_INFO_S(
                "Module",
                "Module '{}' was not declared from its record: {}.",
                module->name(),
                tagDetail);
            return false;
        }
    }
    // The declaration tree of a module with no declaration: a root with no child. The name
    // phase, the declaration and the declared interface are made by the same declaration the
    // source-built module goes through.
    auto built      = std::make_unique<camel::compile::gct::Tree>();
    const auto root = built->makeVari();
    built->setRoot(root);
    declareModule(module, *built, user->diagnostics());
    if (user->diagnostics()->hasErrors()) {
        noteCacheMiss("tags", "declare");
        noteCacheDecline(*module, "facts");
        return false;
    }
    if (const auto found = program_->units_.find(module.get()); found != program_->units_.end()) {
        program_->cacheUnits_[found->second.get()].declaredFromRecord = true;
    }
    tree = std::move(built);
    return true;
}

namespace {

/// The scalar constant a row's `data` fact states: the inverse of the writer in
/// builder_declaration_facts.cpp. Null when the fact names no scalar this reader makes.
camel::core::data::data_ptr_t scalarDataOfFact(const std::string &fact) {
    using camel::core::data::BoolData;
    using camel::core::data::DoubleData;
    using camel::core::data::FloatData;
    using camel::core::data::IntData;
    using camel::core::data::LongData;
    using camel::core::data::StringData;
    const std::size_t colon = fact.find(':');
    if (colon == std::string::npos) {
        return nullptr;
    }
    const std::string kind = fact.substr(0, colon);
    const std::string body = fact.substr(colon + 1);
    const auto readInteger = [&body](long long &out) {
        if (body.empty() || body.size() > 24) {
            return false;
        }
        std::size_t at = body[0] == '-' ? 1 : 0;
        if (at == body.size()) {
            return false;
        }
        for (std::size_t i = at; i < body.size(); ++i) {
            if (body[i] < '0' || body[i] > '9') {
                return false;
            }
        }
        try {
            out = std::stoll(body);
        } catch (const std::exception &) {
            return false;
        }
        return true;
    };
    if (kind == "b") {
        if (body == "0") {
            return std::make_shared<BoolData>(false);
        }
        if (body == "1") {
            return std::make_shared<BoolData>(true);
        }
        return nullptr;
    }
    if (kind == "i32" || kind == "i64") {
        long long value = 0;
        if (!readInteger(value)) {
            return nullptr;
        }
        if (kind == "i32") {
            if (value < std::numeric_limits<std::int32_t>::min() ||
                value > std::numeric_limits<std::int32_t>::max()) {
                return nullptr;
            }
            return std::make_shared<IntData>(static_cast<std::int32_t>(value));
        }
        return std::make_shared<LongData>(static_cast<std::int64_t>(value));
    }
    if (kind == "f32" || kind == "f64") {
        const std::size_t bytesWanted = kind == "f32" ? 4 : 8;
        if (body.size() != bytesWanted * 2) {
            return nullptr;
        }
        const std::string bytes = bytesOfHexText(body);
        if (bytes.size() != bytesWanted) {
            return nullptr;
        }
        if (bytesWanted == 4) {
            std::uint32_t bits = 0;
            std::memcpy(&bits, bytes.data(), sizeof(bits));
            float value = 0;
            std::memcpy(&value, &bits, sizeof(value));
            return std::make_shared<FloatData>(value);
        }
        std::uint64_t bits = 0;
        std::memcpy(&bits, bytes.data(), sizeof(bits));
        double value = 0;
        std::memcpy(&value, &bits, sizeof(value));
        return std::make_shared<DoubleData>(value);
    }
    if (kind == "s") {
        if (body.size() % 2 != 0) {
            return nullptr;
        }
        const std::string bytes = bytesOfHexText(body);
        if (bytes.size() * 2 != body.size()) {
            return nullptr;
        }
        return std::make_shared<StringData>(bytes);
    }
    return nullptr;
}

/// The shape word of a `variants=` fact: the inverse of enumVariantShapeWord in
/// builder_declaration_facts.cpp.
bool enumShapeOfFactWord(char word, camel::core::type::VariantShape &shape) {
    switch (word) {
    case 'u':
        shape = camel::core::type::VariantShape::Unit;
        return true;
    case 't':
        shape = camel::core::type::VariantShape::Tuple;
        return true;
    case 's':
        shape = camel::core::type::VariantShape::Struct;
        return true;
    default:
        return false;
    }
}

/// Whether a type entry that does not read back is one this build cannot judge yet: a type
/// another module declares is named by a stable description or a native type that module's own
/// code registers, and the record is read in before the unit's imports are loaded. The facts
/// read, which takes the unit once its imports are in, reads and judges such an entry with its
/// table; a record read-in leaves it to that read rather than calling the record bad.
bool undecidableTypeDetail(const std::string &detail) {
    return detail.find("has no stable description registered") != std::string::npos ||
           detail.find("is not registered in this program") != std::string::npos;
}

} // namespace

bool Builder::ProgramState::catalogueOperatorDefaults(
    const CatalogueOperatorFact &fact, camel::core::type::FunctionType *signature, GCT::Tree *tree,
    DeclarationDefaults &out) {
    out = DeclarationDefaults{};
    if (signature == nullptr) {
        return false;
    }
    out.with.assign(signature->withTypesCount(), std::nullopt);
    out.norm.assign(signature->normTypesCount(), std::nullopt);
    if (fact.defaultFact.empty()) {
        return true;
    }
    std::size_t at = 0;
    while (at < fact.defaultFact.size()) {
        std::size_t end = fact.defaultFact.find(';', at);
        if (end == std::string::npos) {
            end = fact.defaultFact.size();
        }
        const std::string item = fact.defaultFact.substr(at, end - at);
        at                     = end + 1;
        if (item.empty()) {
            continue;
        }
        const std::size_t equals = item.find('=');
        if (equals <= 1 || equals == std::string::npos) {
            return false;
        }
        const bool isWith = item[0] == 'w';
        if (!isWith && item[0] != 'n') {
            return false;
        }
        std::size_t index = 0;
        for (std::size_t i = 1; i < equals; ++i) {
            if (item[i] < '0' || item[i] > '9') {
                return false;
            }
            index = index * 10 + static_cast<std::size_t>(item[i] - '0');
            if (index > 4096) {
                return false;
            }
        }
        auto &list = isWith ? out.with : out.norm;
        if (index >= list.size()) {
            return false;
        }
        camel::core::type::Type *paramType =
            isWith ? signature->withTypeAt(index) : signature->normTypeAt(index);
        if (paramType == nullptr) {
            return false;
        }
        camel::core::data::data_ptr_t data;
        if (item.compare(equals + 1, std::string::npos, "q") == 0) {
            data = camel::core::data::Data::null(paramType);
        } else {
            data = scalarDataOfFact(item.substr(equals + 1));
            if (data != nullptr && data->type() != nullptr &&
                !paramType->assignableFrom(data->type())) {
                data = data->convertTo(paramType);
            }
        }
        if (data == nullptr || data->type() == nullptr) {
            return false;
        }
        list[index] = ParameterDefaultValue{data, tree != nullptr ? tree->makeData(data) : nullptr};
    }
    return true;
}

/// The types a record's rows name: the unit's own types, the declarations its type rows make (the
/// facts decoder holds them in `localTypes`), the native types of the C++ module the unit belongs
/// to, and the program's. A row naming a type of the unit the record leaves to its text
/// (`localTypeNames`) is no bad record: it is a type this read has not declared yet.
static camel::core::type::StableTypeContext catalogueTypeContext(
    const camel::core::module::Module &module, camel::core::type::StableTypeContext base,
    const std::unordered_map<std::string, camel::core::type::Type *> &localTypes,
    const std::unordered_set<std::string> *localTypeNames) {
    const std::string localIdentity = camel::core::type::moduleIdentityText(&module);
    camel::core::type::StableTypeContext types;
    types.named = [&module, localIdentity, &localTypes, localTypeNames, base](
                      bool isEnum,
                      std::string_view identity,
                      std::string_view name,
                      std::span<camel::core::type::Type *const>
                          args,
                      std::string &detail) -> camel::core::type::Type * {
        if (identity == localIdentity) {
            const auto found = localTypes.find(std::string(name));
            if (found != localTypes.end()) {
                camel::core::type::Type *declaredType = found->second;
                if (isEnum) {
                    auto *declaredEnum = camel::core::type::asEnumType(declaredType);
                    if (declaredEnum == nullptr || declaredEnum->decl() == nullptr) {
                        detail = std::format(
                            "module '{}' names '{}' as an enum and declares another kind of type",
                            identity,
                            name);
                        return nullptr;
                    }
                    if (args.empty() && !declaredEnum->decl()->generic()) {
                        return declaredEnum;
                    }
                    return camel::core::type::EnumType::get(declaredEnum->decl(), args);
                }
                if (declaredType->code() != camel::core::type::TypeCode::Struct) {
                    detail = std::format(
                        "module '{}' names '{}' as a struct and declares another kind of type",
                        identity,
                        name);
                    return nullptr;
                }
                auto *declaredStruct = static_cast<camel::core::type::StructType *>(declaredType);
                if (declaredStruct->decl() == nullptr) {
                    detail = std::format(
                        "struct '{}::{}' has no declaration to instantiate",
                        identity,
                        name);
                    return nullptr;
                }
                if (args.empty() && !declaredStruct->decl()->generic()) {
                    return declaredStruct;
                }
                return camel::core::type::StructType::get(declaredStruct->decl(), args);
            }
            if (args.empty()) {
                if (camel::core::type::Type *native =
                        camel::core::type::findNativeType(module.name(), std::string(name));
                    native != nullptr) {
                    return native;
                }
            }
            if (localTypeNames != nullptr && localTypeNames->contains(std::string(name))) {
                detail = "the unit's type '" + std::string(name) + "' is read from its row's text";
                return nullptr;
            }
        }
        return base.named(isEnum, identity, name, args, detail);
    };
    return types;
}

// The record's own facts, decoded once for the module: the rows as written, the types and
// signatures they state, the constants of the values, the defaults of the rules and the facts of
// the tags and resources. A record whose own parts do not read back is no record either read
// takes: the declaration read leaves the unit to its source and the body read misses, so the
// source build writes the record again. What is left to the reads is the comparison with the
// current program (the imports it holds, the types it declares already, the body it can load)
// and the rows a record leaves to the unit's text.
struct Builder::ProgramState::DecodedRecord {
    // The reason the record's own facts do not read back; empty when they do.
    std::string problem;
    // The unit's source text the record's rows were checked against, when the record was taken:
    // the one read the pending rows and the evaluation bodies read later.
    std::shared_ptr<const std::string> source;
    // The record's imports could not be loaded, so its rows are not judged here: not badness.
    bool importsUnavailable = false;
    // A row names a type this build has not declared (a module the record does not reach, or a
    // type row the record leaves to its text): not badness, a record this read cannot take yet.
    bool undecodable         = false;
    bool hasDeclarationFacts = false;
    bool functionsFromFacts  = false;
    bool hasPendingRows      = false;
    mutable bool reported    = false;
    std::size_t functionRows = 0;
    // The first row the facts read leaves to its source (a row read from its text, a tag or
    // resource row that states no fact): not record badness, a decline the facts read reports.
    std::string policy;
    std::string policyKey;
    std::vector<CatalogueRow> rows;
    std::vector<CatalogueRow> keptRows;
    std::vector<std::size_t> keptRowIndex;
    std::vector<CatalogueRow> pendingRows;
    camel::compile::cache::UnitInterface declared;
    std::vector<camel::core::type::Type *> rowType;
    std::vector<camel::core::type::FunctionType *> rowFunction;
    std::vector<camel::core::type::FunctionType *> contextSignatures;
    std::vector<camel::core::data::data_ptr_t> rowData;
    std::unordered_map<std::string, camel::core::type::Type *> localTypes;
    std::vector<Builder::ImplKernelRecordFact> kernelFacts;
    std::vector<Builder::ProgramState::CatalogueAuxRow> auxRows;
    std::size_t auxRowCount   = 0;
    std::size_t statedAuxRows = 0;
};

const Builder::ProgramState::DecodedRecord &Builder::recordDecode(
    camel::core::module::Module &module, const camel::compile::cache::UnitCacheReading &reading) {
    static const ProgramState::DecodedRecord none;
    if (program_ == nullptr) {
        return none;
    }
    auto &decodes = program_->recordDecodes_;
    if (const auto found = decodes.find(&module); found != decodes.end()) {
        return *found->second;
    }
    auto decoded     = std::make_shared<ProgramState::DecodedRecord>();
    decoded->problem = recordProblem(module, reading, *decoded);
    return *decodes.emplace(&module, std::move(decoded)).first->second;
}

bool Builder::recordBad(
    camel::core::module::Module &module, const camel::compile::cache::UnitCacheReading &reading) {
    const ProgramState::DecodedRecord &decoded = recordDecode(module, reading);
    if (decoded.problem.empty()) {
        return false;
    }
    if (!decoded.reported) {
        decoded.reported = true;
        noteCacheMiss("read", "badrecord");
        noteCacheDecline(module, "badrecord");
        CAMEL_LOG_INFO_S(
            "Module",
            "Module '{}' is not declared from its record: the record does not read back: {}.",
            module.name(),
            decoded.problem);
    }
    return true;
}

void Builder::dropCatalogueRecord(
    const camel::core::module::Module &module, const char *stage, const std::string &detail) {
    noteCacheMiss(stage, "badrecord");
    noteCacheDecline(module, "badrecord");
    CAMEL_LOG_INFO_S(
        "Module",
        "Module '{}' drops the record its declaration was taken from: a row of the record no "
        "longer reads back from the unit's source ({}: {}).",
        module.name(),
        stage,
        detail);
    // The record is not kept: its container and the image a context holds of it go, and the unit
    // is no longer a hit the writer leaves alone, so the next run compiles the unit from source.
    if (context_ != nullptr && !module.path().empty()) {
        std::error_code ignored;
        std::filesystem::remove(camel::compile::cache::unitCachePath(module.path()), ignored);
        unitCacheImages().forget(module.path());
    }
    if (program_ != nullptr) {
        for (auto &one : program_->cacheUnits_) {
            if (one.first != nullptr && one.first->module.get() == &module) {
                one.second.hit         = false;
                one.second.declaredHit = false;
            }
        }
    }
    // A row that passed the check the facts read made against the source text before the record
    // was taken, and does not read back at a later read, is the record reader's defect: a debug
    // build stops on it. The branch above has already dropped the record.
    ASSERT(
        false,
        "a record's rows read back from the unit's source when the record was taken, and one of "
        "them does not at a later read");
}

std::string Builder::recordProblem(
    camel::core::module::Module &module, const camel::compile::cache::UnitCacheReading &reading,
    ProgramState::DecodedRecord &decoded) {
    using namespace camel::compile::cache;
    if (program_ == nullptr || context_ == nullptr || !reading.recordPresent) {
        return {};
    }
    const UnitRecord &record                  = reading.record;
    const std::vector<std::string> &typeTable = reading.body.typeTable;
    const std::size_t typeCount               = typeTable.size();
    // The imports key the header states is the one the record's closure rows give: a container
    // whose header names another imports key is not a record whose declarations a build may take
    // before its imports are known.
    {
        std::vector<ImportClosureRow> stored;
        for (const std::string &line : record.importUnits) {
            ImportClosureRow row;
            if (!parseCatalogueClosureRow(
                    line,
                    row.name,
                    row.path,
                    row.interfaceKey,
                    row.arrangementKey)) {
                return "the record's imports closure does not read back";
            }
            stored.push_back(std::move(row));
        }
        std::sort(
            stored.begin(),
            stored.end(),
            [](const ImportClosureRow &left, const ImportClosureRow &right) {
                if (left.name != right.name) {
                    return left.name < right.name;
                }
                if (left.interfaceKey != right.interfaceKey) {
                    return left.interfaceKey < right.interfaceKey;
                }
                return left.arrangementKey < right.arrangementKey;
            });
        std::string text;
        for (const ImportClosureRow &row : stored) {
            text += std::to_string(row.name.size());
            text += ':';
            text += row.name;
            text += std::to_string(row.interfaceKey.size());
            text += ':';
            text += row.interfaceKey;
            text += std::to_string(row.arrangementKey.size());
            text += ':';
            text += row.arrangementKey;
            text += ';';
        }
        if (reading.importsKey != "imports:sha256:" + camel::utils::sha256Hex(text)) {
            return "the record's imports key is not the one its imports closure rows give";
        }
    }
    // The import statements the record states: the facts read binds them, and a line that does
    // not parse is no statement a read takes.
    for (const std::string &line : record.imports) {
        CatalogueImport import;
        if (!parseCatalogueImport(line, import)) {
            return "the record's import statements do not read back";
        }
    }
    const std::string moduleKey     = context_->moduleIdentity(module);
    const std::string localIdentity = camel::core::type::moduleIdentityText(&module);
    const bool preludeUnit =
        context_->preludeModule() != nullptr && context_->preludeModule().get() == &module;
    if (record.unit != moduleKey) {
        return "the record names unit '" + record.unit + "' and the unit is '" + moduleKey + "'";
    }
    if (reading.bodyPresent && reading.body.unit != record.unit) {
        return "the body names unit '" + reading.body.unit + "' and the record names '" +
               record.unit + "'";
    }
    // The record's rows: a row that does not read back is no row. The declared interface carries
    // them and its fingerprint names it.
    decoded.hasDeclarationFacts = !record.declaredInterface.empty();
    if (decoded.hasDeclarationFacts) {
        std::string detail;
        if (!decodeUnitInterface(record.declaredInterface, decoded.declared, detail)) {
            return "the record's declared interface cannot be read: " + detail;
        }
        if (interfaceFingerprintOf(decoded.declared) != record.declaredInterfaceFingerprint) {
            return "the record's declared interface is not the interface its fingerprint names";
        }
    }
    decoded.rows.reserve(decoded.declared.declarations.rows.size());
    for (const std::string &line : decoded.declared.declarations.rows) {
        CatalogueRow row;
        if (!parseCatalogueRow(line, row)) {
            return "a declaration row of the record does not read back: " +
                   line.substr(0, std::min<std::size_t>(line.size(), 160));
        }
        decoded.rows.push_back(std::move(row));
    }
    // A record whose function rows all state their facts declares the unit's functions from them;
    // otherwise every function row is read from its own text and the entries its signature names
    // are not decoded.
    decoded.functionsFromFacts = record.hasBody && !preludeUnit;
    if (decoded.functionsFromFacts) {
        for (const CatalogueRow &row : decoded.rows) {
            if (!functionRowStatesFacts(row, typeCount)) {
                decoded.functionsFromFacts = false;
                break;
            }
        }
    }
    for (const CatalogueRow &row : decoded.rows) {
        if (row.kind == "function") {
            ++decoded.functionRows;
        }
    }
    // The row values, sized by the record's rows; the rows that state their facts fill them.
    decoded.rowType.assign(decoded.rows.size(), nullptr);
    decoded.rowFunction.assign(decoded.rows.size(), nullptr);
    decoded.contextSignatures.assign(decoded.rows.size(), nullptr);
    decoded.rowData.assign(decoded.rows.size(), nullptr);
    std::vector<bool> kept(decoded.rows.size(), false);
    const auto kindKey = [](const std::string &kind) -> const char * {
        if (kind == "function") {
            return "pending-function-body";
        }
        if (kind == "generic") {
            return "pending-generic";
        }
        if (kind == "value") {
            return "pending-value";
        }
        if (kind == "operator") {
            return "pending-operator";
        }
        if (kind == "pass") {
            return "pending-pass";
        }
        if (kind == "type") {
            return "pending-type";
        }
        return nullptr;
    };
    const auto holdPending = [&](const CatalogueRow &row) { decoded.pendingRows.push_back(row); };
    // Every row states its declaration as facts, or leaves it to the unit's text: a row that
    // states what no declaration of its kind can state is a record that does not read back.
    for (std::size_t rowIndex = 0; rowIndex < decoded.rows.size(); ++rowIndex) {
        const CatalogueRow &row = decoded.rows[rowIndex];
        const std::string where =
            "row " + std::to_string(rowIndex + 1) + " '" +
            (row.namesList.empty() ? std::string("?") : row.namesList.front()) + "' kind " +
            row.kind;
        if (row.load) {
            decoded.policy    = where + " is read from its text";
            decoded.policyKey = "row";
            break;
        }
        if (row.namesList.size() != 1) {
            return where + " binds more than one name";
        }
        if ((row.hasWhen || row.hasWhenRoot) &&
            (row.kind != "tag" || (row.hasWhenRoot && row.whenRoot))) {
            if (const char *key = kindKey(row.kind); key != nullptr) {
                holdPending(row);
                continue;
            }
            return where + " states a condition";
        }
        if ((row.hasOn || row.hasParams || row.hasTypeParams || row.hasFparams || row.hasAliases ||
             row.hasMods || row.hasMembers) &&
            row.kind != "tag" && row.kind != "resource") {
            return where + " states tag or resource facts";
        }
        const std::string form = row.formOf(row.namesList.front());
        if (row.hasImpl && row.kind != "function") {
            return where + " states a kernel fact its declaration cannot have";
        }
        if (row.kind == "function") {
            // An operator overload is exported by its operator group (`operator-overloads`): the
            // row states its facts as an ordinary function's, and the module's names read its form
            // from the export list the row's name stands in, as they do for a source declaration.
            if (form != "functions" && form != "none" && form != "operator-overloads") {
                return where + " has export form '" + form + "'";
            }
            if (row.hasSigContext || row.hasDefaults) {
                return where + " states operator facts";
            }
            if (!decoded.functionsFromFacts) {
                holdPending(row);
                continue;
            }
            if (row.hasImpl && (row.implName.find(' ') != std::string::npos ||
                                row.implUri.find('*') != std::string::npos ||
                                row.implUri.find(' ') != std::string::npos ||
                                row.implModule.find(' ') != std::string::npos)) {
                return where + " states a kernel name it does not write";
            }
        } else if (row.kind == "type") {
            if (row.hasSigContext || row.hasDefaults) {
                return where + " states operator facts";
            }
            if (plainFacts(row) && !row.hasSig && !row.hasUri && !row.hasArity && !row.hasWith) {
                // No type fact at all: a declaration the record leaves to its text, such as a type
                // whose parameters keep its type entry out of the fact table.
                if (form != "type" && form != "none") {
                    return where + " has export form '" + form + "'";
                }
                holdPending(row);
                continue;
            }
            const int shapes = (row.hasStruct ? 1 : 0) + (row.hasEnum ? 1 : 0) +
                               (row.hasNative ? 1 : 0) + (row.hasAlias ? 1 : 0);
            if (row.hasSig || row.hasUri || row.hasArity || row.hasWith || row.hasValue ||
                row.hasInit || row.hasData || row.declaredType || shapes != 1 ||
                (row.hasAlias && !row.hasType) ||
                ((row.hasStruct || row.hasEnum || row.hasNative) && row.hasType)) {
                return where + " states no complete type fact";
            }
            if (form != "type" && form != "none") {
                return where + " has export form '" + form + "'";
            }
        } else if (row.kind == "value") {
            if (row.hasSigContext || row.hasDefaults) {
                return where + " states operator facts";
            }
            if (plainFacts(row) && !row.hasSig && !row.hasUri && !row.hasArity && !row.hasWith) {
                // A value whose type the record states as an inferred fact carries no value fact.
                if (form != "value" && form != "none") {
                    return where + " has export form '" + form + "'";
                }
                holdPending(row);
                continue;
            }
            if (!row.hasValue || !row.hasType || row.hasSig || row.hasUri || row.hasArity ||
                row.hasWith || row.hasStruct || row.hasEnum || row.hasNative || row.hasAlias ||
                row.hasFields || row.hasVariants || row.hasInit == row.hasData) {
                return where + " states no complete value fact";
            }
            if (form != "value" && form != "none") {
                return where + " has export form '" + form + "'";
            }
        } else if (row.kind == "operator" || row.kind == "pass") {
            if (row.kind == "pass") {
                // A pass is a declaration with a condition (`when is_function::<F>()`); the row
                // states its rule's facts but no condition, so the declaration is read from its
                // text.
                holdPending(row);
                continue;
            }
            if (!row.hasFacts || row.uri.empty() || row.uri.find('*') != std::string::npos ||
                row.uri.find(' ') != std::string::npos || row.sigIndex == 0 ||
                row.sigIndex > typeTable.size() || !plainFacts(row)) {
                holdPending(row);
                continue;
            }
            if (row.hasSigContext) {
                if (row.hasDefaults && row.defaultFact.empty()) {
                    return where + " states a default it does not write";
                }
            } else {
                // A rule is asked its signature with no declaration table to resolve a named type
                // in, so the entry must read back as a signature that way. The signature is read
                // here, once, for the rule's defaults as well.
                camel::core::type::Type *signature = nullptr;
                std::string detail;
                if (!camel::core::type::decodeStableType(
                        typeTable[row.sigIndex - 1],
                        signature,
                        detail,
                        nullptr) ||
                    camel::core::type::asFunctionType(signature) == nullptr) {
                    return where + " names a signature the rule cannot be given";
                }
                decoded.rowFunction[rowIndex] = camel::core::type::asFunctionType(signature);
            }
        } else if (row.kind == "tag" || row.kind == "resource") {
            const bool statedAny =
                row.kind == "tag"
                    ? (row.hasOn || row.hasParams || row.hasTypeParams || row.hasFparams ||
                       row.hasAliases || row.hasWhen || row.hasWhenRoot)
                    : (row.hasMods || row.hasMembers);
            if (!catalogueAuxRowStatesFacts(row)) {
                if (!statedAny) {
                    decoded.policy    = where + " states not all of its facts";
                    decoded.policyKey = "row";
                    break;
                }
                return where + " states not all of its facts";
            }
            if (form != row.kind && form != "none") {
                return where + " has export form '" + form + "'";
            }
        } else if (row.kind == "generic") {
            // A generic function's declaration is its template, which the type check makes from
            // the declaration: the row states no facts.
            holdPending(row);
            continue;
        } else {
            return where + " states its declaration in text";
        }
        kept[rowIndex] = true;
        decoded.keptRows.push_back(row);
        decoded.keptRowIndex.push_back(rowIndex);
    }
    decoded.hasPendingRows = !decoded.pendingRows.empty();
    // The types the record's own rows declare: the unit's types have no declaration yet when its
    // record is read, so the rows that name one are read against the declarations made here.
    std::unordered_set<std::string> localTypeNames;
    for (const CatalogueRow &row : decoded.rows) {
        // Every row of kind type declares a name of this unit, whether the row states its
        // structure, names an alias or keeps its declaration in the unit's text.
        if (row.kind == "type" || row.declaredType) {
            for (const std::string &name : row.namesList) {
                localTypeNames.insert(name);
            }
        }
    }
    // The imports the record's rows name types from: the facts read takes the unit once they are
    // declared, so the rows are judged with them declared. A record whose imports cannot be
    // loaded is not a bad record: the facts read declines its imports and the body read refuses
    // the record on its keys.
    if (!decoded.rows.empty() && decoded.policy.empty()) {
        std::vector<CatalogueImport> imports;
        std::vector<camel::core::module::module_ptr_t> importedModules;
        if (!loadCatalogueImports(context_, &module, record, true, imports, importedModules)) {
            decoded.importsUnavailable = true;
            return {};
        }
    }
    // The types the record names: the unit's type rows, its native types and the program's.
    const camel::core::type::StableTypeContext types =
        catalogueTypeContext(module, stableTypeContext(), decoded.localTypes, &localTypeNames);

    const auto typeOfEntry =
        [&](std::size_t index, camel::core::type::Type *&out, std::string &detail) -> bool {
        out = nullptr;
        if (index == 0 || index > typeTable.size()) {
            detail = "the entry is not one of the record's type table";
            return false;
        }
        camel::core::type::Type *decodedType = nullptr;
        if (!camel::core::type::decodeStableType(
                typeTable[index - 1],
                decodedType,
                detail,
                &types) ||
            decodedType == nullptr) {
            out = nullptr;
            return false;
        }
        out = decodedType;
        return true;
    };
    // The type rows first: a struct or enum is declared before the fields, signatures and
    // constants that name it are read, so a field may name the type it is part of.
    for (std::size_t i = 0; i < decoded.rows.size(); ++i) {
        if (!kept[i] || decoded.rows[i].kind != "type") {
            continue;
        }
        const CatalogueRow &row = decoded.rows[i];
        const std::string &name = row.namesList.front();
        if (row.hasStruct) {
            std::vector<std::string> fieldNames;
            fieldNames.reserve(row.structFields.size());
            for (const auto &[fieldName, fieldIndex] : row.structFields) {
                fieldNames.push_back(fieldName);
            }
            auto *declaration = camel::core::type::StructDecl::create(name, {}, &module);
            auto *instance    = camel::core::type::StructType::declare(declaration, {}, fieldNames);
            if (declaration == nullptr || instance == nullptr) {
                return "the struct type '" + name + "' cannot be declared";
            }
            decoded.localTypes[name] = instance;
            decoded.rowType[i]       = instance;
        } else if (row.hasEnum) {
            auto *declaration = camel::core::type::EnumDecl::create(name, {}, &module);
            if (declaration == nullptr) {
                return "the enum type '" + name + "' cannot be declared";
            }
            camel::core::type::EnumType *instance = declaration->prototype();
            if (instance == nullptr) {
                return "the enum type '" + name + "' cannot be declared";
            }
            decoded.localTypes[name] = instance;
            decoded.rowType[i]       = instance;
        }
    }
    for (std::size_t i = 0; i < decoded.rows.size(); ++i) {
        if (!kept[i] || decoded.rows[i].kind != "type") {
            continue;
        }
        const CatalogueRow &row = decoded.rows[i];
        const std::string &name = row.namesList.front();
        const auto undecidable  = [&](std::string &detail) {
            if (!undecidableTypeDetail(detail)) {
                return false;
            }
            decoded.undecodable = true;
            decoded.localTypes.erase(name);
            decoded.rowType[i] = nullptr;
            return true;
        };
        if (row.hasStruct) {
            auto *instance = static_cast<camel::core::type::StructType *>(decoded.rowType[i]);
            std::vector<std::pair<std::string, camel::core::type::Type *>> fields;
            fields.reserve(row.structFields.size());
            for (const auto &[fieldName, fieldIndex] : row.structFields) {
                camel::core::type::Type *fieldType = nullptr;
                std::string detail;
                if (!typeOfEntry(fieldIndex, fieldType, detail)) {
                    if (undecidable(detail)) {
                        break;
                    }
                    return "a field type of the struct type '" + name + "' does not read back";
                }
                fields.emplace_back(fieldName, fieldType);
            }
            if (decoded.rowType[i] == nullptr) {
                continue;
            }
            instance->decl()->define(std::move(fields));
            instance->completeFields(instance->decl()->fields());
        } else if (row.hasEnum) {
            auto *instance = camel::core::type::asEnumType(decoded.rowType[i]);
            std::vector<camel::core::type::EnumVariant> variants;
            for (const std::string &item : splitCatalogueField(row.variantsText, ';')) {
                camel::core::type::EnumVariant variant;
                const std::size_t nameAt = item.find(':');
                if (nameAt == std::string::npos || nameAt == 0 || nameAt + 1 >= item.size()) {
                    return "a variant of the enum type '" + name + "' states no name and shape";
                }
                variant.name           = item.substr(0, nameAt);
                const std::string rest = item.substr(nameAt + 1);
                if (!enumShapeOfFactWord(rest[0], variant.shape)) {
                    return "a variant of the enum type '" + name +
                           "' states a shape its fact does not define";
                }
                if (rest.size() == 1) {
                    if (variant.shape != camel::core::type::VariantShape::Unit) {
                        return "a variant of the enum type '" + name +
                               "' states no fields after its shape";
                    }
                } else {
                    if (rest[1] != ':' || rest.size() == 2) {
                        return "a variant of the enum type '" + name +
                               "' states no field after its shape";
                    }
                    for (const std::string &field : splitCatalogueField(rest.substr(2), ',')) {
                        std::string fieldName;
                        std::string indexText = field;
                        if (variant.shape == camel::core::type::VariantShape::Struct) {
                            const std::size_t equal = field.find('=');
                            if (equal == std::string::npos || equal == 0 ||
                                equal + 1 >= field.size()) {
                                return "a field of a variant of the enum type '" + name +
                                       "' states no name and type";
                            }
                            fieldName = field.substr(0, equal);
                            indexText = field.substr(equal + 1);
                        } else if (field.find('=') != std::string::npos) {
                            return "a field of a variant of the enum type '" + name +
                                   "' states a name in a shape that has none";
                        }
                        for (const char digit : indexText) {
                            if (digit < '0' || digit > '9') {
                                return "a field of a variant of the enum type '" + name +
                                       "' names no type entry";
                            }
                        }
                        std::size_t fieldIndex = 0;
                        try {
                            fieldIndex = std::stoull(indexText);
                        } catch (const std::exception &) {
                            return "a field type index of a variant of the enum type '" + name +
                                   "' is out of range";
                        }
                        camel::core::type::Type *fieldType = nullptr;
                        std::string detail;
                        if (!typeOfEntry(fieldIndex, fieldType, detail)) {
                            if (undecidable(detail)) {
                                break;
                            }
                            return "a field type of a variant of the enum type '" + name +
                                   "' does not read back";
                        }
                        if (variant.shape == camel::core::type::VariantShape::Struct) {
                            variant.fieldNames.push_back(fieldName);
                        }
                        variant.fieldTypes.push_back(fieldType);
                        variant.fieldOrigins.push_back(camel::source::kInvalidOriginId);
                    }
                    if (decoded.rowType[i] == nullptr) {
                        break;
                    }
                    if (variant.shape != camel::core::type::VariantShape::Unit &&
                        variant.fieldTypes.empty()) {
                        return "a variant of the enum type '" + name +
                               "' states a shape but no field";
                    }
                }
                variants.push_back(std::move(variant));
            }
            if (decoded.rowType[i] == nullptr) {
                continue;
            }
            if (variants.empty()) {
                return "the enum type '" + name + "' states no variant";
            }
            instance->decl()->define(std::move(variants));
        } else if (row.hasAlias) {
            camel::core::type::Type *aliasType = nullptr;
            std::string detail;
            if (!typeOfEntry(row.typeIndex, aliasType, detail)) {
                if (undecidable(detail)) {
                    continue;
                }
                return "the type of the alias '" + name + "' does not read back";
            }
            decoded.rowType[i] = aliasType;
        } else if (row.hasNative) {
            camel::core::type::Type *nativeType =
                camel::core::type::findNativeType(module.name(), name);
            if (nativeType == nullptr) {
                decoded.undecodable = true;
                continue;
            }
            decoded.rowType[i]       = nativeType;
            decoded.localTypes[name] = nativeType;
        }
    }
    // The constant a `data` fact states: a scalar's word, or the nested description of a struct's
    // fields or an array's elements (`V<type index>:` items, then `o<count>:` in the type's field
    // order or `a<count>:` elements), the inverse of the writer's valueDataFact.
    std::function<camel::core::data::data_ptr_t(const CatalogueRow &, std::size_t &)> readValueFact;
    readValueFact = [&](const CatalogueRow &row, std::size_t &at) -> camel::core::data::data_ptr_t {
        const std::string &fact = row.dataFact;
        if (at >= fact.size() || fact[at] != 'V') {
            return nullptr;
        }
        const std::size_t colon = fact.find(':', at + 1);
        if (colon == std::string::npos || colon == at + 1 || colon - at - 1 > 9) {
            return nullptr;
        }
        std::size_t typeIndex = 0;
        for (std::size_t i = at + 1; i < colon; ++i) {
            if (fact[i] < '0' || fact[i] > '9') {
                return nullptr;
            }
            typeIndex = typeIndex * 10 + static_cast<std::size_t>(fact[i] - '0');
        }
        if (typeIndex == 0) {
            return nullptr;
        }
        camel::core::type::Type *itemType = nullptr;
        std::string detail;
        if (!typeOfEntry(typeIndex, itemType, detail) || itemType == nullptr) {
            return nullptr;
        }
        at = colon + 1;
        if (at >= fact.size()) {
            return nullptr;
        }
        if (fact[at] == 'o' || fact[at] == 'a') {
            const char shape           = fact[at];
            const std::size_t shapeEnd = fact.find(':', at + 1);
            if (shapeEnd == std::string::npos || shapeEnd == at + 1 || shapeEnd - at - 1 > 9) {
                return nullptr;
            }
            std::size_t count = 0;
            for (std::size_t i = at + 1; i < shapeEnd; ++i) {
                if (fact[i] < '0' || fact[i] > '9') {
                    return nullptr;
                }
                count = count * 10 + static_cast<std::size_t>(fact[i] - '0');
            }
            at = shapeEnd + 1;
            if (shape == 'o') {
                if (itemType->code() != camel::core::type::TypeCode::Struct) {
                    return nullptr;
                }
                auto *record = static_cast<camel::core::type::StructType *>(itemType);
                if (!record->named() || record->decl() == nullptr || !record->decl()->defined()) {
                    return nullptr;
                }
                const auto &fields = record->decl()->fields();
                if (fields.size() != count) {
                    return nullptr;
                }
                camel::core::data::StructDataFactory factory;
                for (const auto &[fieldName, fieldType] : fields) {
                    camel::core::data::data_ptr_t value = readValueFact(row, at);
                    if (value == nullptr || value->type() == nullptr) {
                        return nullptr;
                    }
                    if (!fieldType->assignableFrom(value->type())) {
                        value = value->convertTo(fieldType);
                        if (value == nullptr) {
                            return nullptr;
                        }
                    }
                    factory.add(fieldName, value);
                }
                return factory.buildAs(record);
            }
            const auto *array = camel::core::type::asArrayType(itemType);
            if (array == nullptr) {
                return nullptr;
            }
            std::vector<camel::core::data::data_ptr_t> elements;
            elements.reserve(count);
            for (std::size_t e = 0; e < count; ++e) {
                camel::core::data::data_ptr_t element = readValueFact(row, at);
                if (element == nullptr) {
                    return nullptr;
                }
                elements.push_back(element);
            }
            return camel::core::data::ArrayData::from(array->elemType(), elements);
        }
        // A scalar's word ends where the next item's type prefix begins (`V`) or the fact ends.
        const std::size_t next = fact.find('V', at);
        const std::string word =
            fact.substr(at, next == std::string::npos ? std::string::npos : next - at);
        at = next == std::string::npos ? fact.size() : next;
        return scalarDataOfFact(word);
    };
    // The rows are judged in the order the source wrote them, the order the facts read declares
    // them in, so a broken row is reported by the name the source gives it first.
    std::vector<std::size_t> rowOrder(decoded.rows.size());
    for (std::size_t i = 0; i < decoded.rows.size(); ++i) {
        rowOrder[i] = i;
    }
    std::stable_sort(rowOrder.begin(), rowOrder.end(), [&](std::size_t left, std::size_t right) {
        return decoded.rows[left].start < decoded.rows[right].start;
    });
    for (const std::size_t i : rowOrder) {
        const CatalogueRow &row = decoded.rows[i];
        if (decoded.policyKey.empty() == false) {
            break;
        }
        const std::string name = row.namesList.empty() ? std::string("?") : row.namesList.front();
        if (row.hasSig && row.kind == "function") {
            if (!decoded.functionsFromFacts) {
                continue;
            }
            camel::core::type::Type *type = nullptr;
            std::string detail;
            if (!typeOfEntry(row.sigIndex, type, detail)) {
                if (undecidableTypeDetail(detail)) {
                    decoded.undecodable = true;
                    continue;
                }
                return "the signature of the function '" + name + "' does not read back: " + detail;
            }
            auto *closed = camel::core::type::asFunctionType(type);
            if (closed == nullptr) {
                return "the signature of the function '" + name + "' is not a closed function type";
            }
            if (!closed->hasExitType() || camel::core::type::containsTypeVar(closed)) {
                return "the signature of the function '" + name + "' is not a closed function type";
            }
            if (row.hasImpl) {
                camel::core::type::Type *kernelType = nullptr;
                std::string kernelDetail;
                if (row.implSigIndex == 0 ||
                    !typeOfEntry(row.implSigIndex, kernelType, kernelDetail) ||
                    camel::core::type::asFunctionType(kernelType) == nullptr ||
                    !sameImplSignature(closed, camel::core::type::asFunctionType(kernelType))) {
                    return "the kernel signature of the function '" + name +
                           "' is not its signature";
                }
                if (row.implModule != localIdentity) {
                    return "the function '" + name + "' states a kernel another module declares";
                }
            }
            decoded.rowFunction[i] = closed;
            if (row.hasImpl && kept[i]) {
                // The kernel facts the record states: `declareModule` reads them when it resolves
                // the module's `#impl` declarations, since a unit declared from facts has no
                // declaration text to write the tag in (units.cn.md 4.1).
                camel::core::type::Type *kernelType = nullptr;
                std::string kernelDetail;
                if (row.implSigIndex == 0 ||
                    !typeOfEntry(row.implSigIndex, kernelType, kernelDetail)) {
                    return "the kernel facts of the function '" + name + "' do not read back";
                }
                auto *kernelSignature = camel::core::type::asFunctionType(kernelType);
                if (kernelSignature == nullptr) {
                    return "the kernel facts of the function '" + name + "' do not read back";
                }
                ImplKernelRecordFact fact;
                fact.function               = name;
                fact.signature              = closed->toString();
                fact.kernel.kernel          = row.implName;
                fact.kernel.uri             = row.implUri;
                fact.kernel.signature       = kernelSignature;
                fact.kernel.declaringModule = row.implModule;
                fact.kernel.executor        = row.implRun;
                decoded.kernelFacts.push_back(std::move(fact));
            }
        } else if (row.hasSig && (row.kind == "operator" || row.kind == "pass")) {
            if (row.kind == "operator" && !row.hasSigContext) {
                // A rule with no type of this program in its signature: the signature was read
                // once with no table when the row was judged.
            } else {
                camel::core::type::Type *type = nullptr;
                std::string detail;
                if (!typeOfEntry(row.sigIndex, type, detail)) {
                    if (undecidableTypeDetail(detail)) {
                        decoded.undecodable = true;
                        continue;
                    }
                    return "the signature of the " + row.kind + " '" + name +
                           "' does not read back: " + detail;
                }
                auto *function = camel::core::type::asFunctionType(type);
                if (function == nullptr) {
                    return "the signature of the " + row.kind + " '" + name +
                           "' is not a function type";
                }
                decoded.rowFunction[i] = function;
                if (row.kind == "operator") {
                    decoded.contextSignatures[i] = function;
                }
            }
        } else if (row.hasSig) {
            return "the row '" + name + "' kind " + row.kind + " states a signature it cannot have";
        }
        if (row.kind == "operator" && row.hasDefaults && kept[i]) {
            // A rule that states defaults: the defaults read with the signature's parameter types,
            // the way the source path reads them at the declaration.
            camel::core::type::FunctionType *signature =
                row.hasSigContext ? decoded.contextSignatures[i] : decoded.rowFunction[i];
            if (signature != nullptr) {
                const ProgramState::CatalogueOperatorFact fact = ProgramState::operatorFactOf(
                    row,
                    typeTable[row.sigIndex - 1],
                    std::string(),
                    0,
                    row.start);
                DeclarationDefaults ignored;
                if (!ProgramState::catalogueOperatorDefaults(fact, signature, nullptr, ignored)) {
                    return "the defaults of the operator '" + name + "' do not read back";
                }
            }
        } else if (row.kind == "value" && kept[i]) {
            camel::core::type::Type *valueType = nullptr;
            std::string detail;
            if (!typeOfEntry(row.typeIndex, valueType, detail)) {
                if (undecidableTypeDetail(detail)) {
                    decoded.undecodable = true;
                    continue;
                }
                return "the type of the value '" + name + "' does not read back: " + detail;
            }
            decoded.rowType[i] = valueType;
            if (row.hasInit && row.initNone) {
                // A native value: the declaration marks the node with the type, no constant.
                continue;
            }
            camel::core::data::data_ptr_t data;
            if (!row.dataFact.empty() && row.dataFact[0] == 'V') {
                std::size_t at = 0;
                data           = readValueFact(row, at);
                if (data != nullptr && at != row.dataFact.size()) {
                    data = nullptr;
                }
            } else {
                data = scalarDataOfFact(row.dataFact);
            }
            if (data == nullptr || data->type() == nullptr) {
                return "the constant of the value '" + name + "' does not read back";
            }
            if (data->type()->toString() != valueType->toString()) {
                return "the constant of the value '" + name + "' is not of the type the row states";
            }
            decoded.rowData[i] = data;
        }
    }
    // The tags and resources a record states as facts are the declarations the record carries
    // outside its declaration catalogue rows: each complete row becomes the declaration it stands
    // for (`declareCatalogueAuxRows`), with the types of its Value parameters read here, once.
    for (std::size_t i = 0; i < decoded.rows.size(); ++i) {
        const CatalogueRow &row = decoded.rows[i];
        if (row.kind != "tag" && row.kind != "resource") {
            continue;
        }
        ++decoded.auxRowCount;
        if (!kept[i]) {
            continue;
        }
        ProgramState::CatalogueAuxRow one;
        one.kind     = row.kind;
        one.name     = row.namesList.front();
        one.exported = row.exported(one.name);
        if (row.kind == "tag") {
            one.on = row.on;
            for (const AuxParamFact &param : row.params) {
                ProgramState::CatalogueAuxRow::Param stored;
                stored.name = param.name;
                stored.kind = static_cast<std::uint8_t>(param.kind);
                if (param.kind == camel::core::tag::ParamTypeKind::Value) {
                    camel::core::type::Type *paramType = nullptr;
                    std::string detail;
                    if (!param.hasTypeIndex || !typeOfEntry(param.typeIndex, paramType, detail) ||
                        paramType == nullptr) {
                        if (param.hasTypeIndex && undecidableTypeDetail(detail)) {
                            decoded.undecodable = true;
                            continue;
                        }
                        return "the value type of parameter '" + param.name + "' of tag '" +
                               one.name + "' does not read back";
                    }
                    stored.type = paramType;
                } else if (param.hasTypeIndex) {
                    return "parameter '" + param.name + "' of tag '" + one.name +
                           "' states a value type for another kind";
                }
                one.params.push_back(std::move(stored));
            }
            one.typeParams = row.typeParams;
            one.fparams    = row.fparams;
            one.aliases    = row.aliases;
            if (row.hasWhen) {
                one.when = bytesOfHexText(row.whenHex);
            }
        } else {
            one.mods    = row.mods;
            one.members = row.members;
        }
        ++decoded.statedAuxRows;
        decoded.auxRows.push_back(std::move(one));
    }
    // A kernel fact names a rule of a body-less declaration of the unit: the record's operator
    // rows state the rule a direct call runs. Every kernel row that is the executor names a rule
    // the record's operator rows state.
    if (decoded.functionsFromFacts) {
        for (const CatalogueRow &row : decoded.rows) {
            if (!row.hasImpl || !row.implRun) {
                continue;
            }
            bool declaredRule = false;
            for (const CatalogueRow &rule : decoded.rows) {
                if (rule.kind != "operator" || !rule.hasUri || rule.uri != row.implUri ||
                    !rule.hasSig || rule.sigIndex != row.implSigIndex) {
                    continue;
                }
                declaredRule = true;
                break;
            }
            if (!declaredRule) {
                return "row '" + row.namesList.front() +
                       "' states a kernel fact that the unit's declared rules do not give";
            }
        }
    }
    // The entries the record's declared interface states are the exported function rows, on the
    // numbers the rows give the declared graphs.
    if (decoded.hasDeclarationFacts) {
        struct ExpectedEntry {
            std::string name;
            std::string signature;
            std::uint32_t localId = 0;
        };
        std::vector<std::size_t> listed;
        for (std::size_t i = 0; i < decoded.rows.size(); ++i) {
            if (decoded.rows[i].kind == "function") {
                listed.push_back(i);
            }
        }
        std::sort(listed.begin(), listed.end(), [&](std::size_t left, std::size_t right) {
            return decoded.rows[left].start < decoded.rows[right].start;
        });
        std::vector<ExpectedEntry> expected;
        expected.reserve(listed.size());
        for (std::size_t i = 0; i < listed.size(); ++i) {
            const CatalogueRow &row = decoded.rows[listed[i]];
            const std::string name =
                row.namesList.empty() ? std::string("?") : row.namesList.front();
            if (!row.exported(name)) {
                continue;
            }
            std::string signature;
            if (decoded.rowFunction[listed[i]] != nullptr) {
                if (auto *open =
                        camel::core::type::OpenFunctionType::copyOf(decoded.rowFunction[listed[i]]);
                    open != nullptr) {
                    signature = open->toString();
                }
            }
            expected.push_back({name, signature, static_cast<std::uint32_t>(i)});
        }
        std::sort(
            expected.begin(),
            expected.end(),
            [](const ExpectedEntry &left, const ExpectedEntry &right) {
                if (left.name != right.name) {
                    return left.name < right.name;
                }
                return left.signature < right.signature;
            });
        std::vector<UnitInterfaceEntry> have = decoded.declared.entries;
        std::sort(
            have.begin(),
            have.end(),
            [](const UnitInterfaceEntry &left, const UnitInterfaceEntry &right) {
                if (left.module != right.module) {
                    return left.module < right.module;
                }
                if (left.name != right.name) {
                    return left.name < right.name;
                }
                return left.signature < right.signature;
            });
        if (have.size() != expected.size()) {
            return "the record states " + std::to_string(have.size()) +
                   " interface entr(ies) and its exported function rows give " +
                   std::to_string(expected.size());
        }
        for (std::size_t i = 0; i < have.size(); ++i) {
            const UnitInterfaceEntry &one = have[i];
            if (one.module != moduleKey || one.name != expected[i].name ||
                (!expected[i].signature.empty() && one.signature != expected[i].signature) ||
                one.localId != expected[i].localId) {
                return "the record's interface entry '" + one.name +
                       "' is not the one its rows state";
            }
        }
    }
    // The record's rows are places in the unit's source: the record is this source's record only
    // when the source is still the one it was written from (the content digest its container
    // states) and every row a read takes from the text still reads back from it. Read here once
    // with the record's own facts: the facts read and the body read both take or refuse the whole
    // record on this, and the text read is the one the pending rows and the evaluation bodies read
    // later. A record the keys already refused is no record this read takes: it is not judged
    // against the source, and the miss names its key.
    const auto sourceProblem = [&]() -> std::string {
        if (reading.outcome != UnitCacheOutcome::Hit &&
            reading.outcome != UnitCacheOutcome::RecordOnly) {
            return {};
        }
        const camel::utils::phase::Scope readback("source.readback", module.name());
        std::string why;
        std::shared_ptr<const std::string> source = pendingSourceText(context_, module, &why);
        if (source == nullptr) {
            return "the unit's source cannot be read: " + why;
        }
        if (reading.sourceDigest.empty() || reading.sourceDigest == "-") {
            return "the record states no source content digest its rows can be checked against";
        }
        if (camel::utils::sha256Hex(*source) != reading.sourceDigest) {
            return "the source content digest is not the one the record was written from";
        }
        // The rows a read takes from the unit's source: every row the record leaves pending (a
        // generic, a rule's row, a type or a function its text declares) and every function row
        // it states as facts, whose body an evaluation reads from the source by the row's span.
        // The other rows are declared from the facts they state and read no slice of the text.
        std::vector<CatalogueSlicePlan> plans;
        std::string rowWhy;
        const auto rowMiss = [&](const char *reason, const std::string &detail) {
            rowWhy = std::string(reason) + ": " + detail;
        };
        const auto checkRows = [&](const std::vector<CatalogueRow> &check) {
            std::vector<std::size_t> order(check.size());
            for (std::size_t i = 0; i < order.size(); ++i) {
                order[i] = i;
            }
            return check.empty() ||
                   planCatalogueSlices(context_, module, *source, check, order, plans, rowMiss);
        };
        if (!checkRows(decoded.pendingRows)) {
            return "a pending declaration row does not read back: " + rowWhy;
        }
        std::vector<CatalogueRow> functionRows;
        for (const CatalogueRow &row : decoded.keptRows) {
            if (row.kind == "function" && !row.namesList.empty()) {
                functionRows.push_back(row);
            }
        }
        if (!checkRows(functionRows)) {
            return "a fact function row does not read back: " + rowWhy;
        }
        decoded.source = std::move(source);
        return {};
    };
    // The graphs, effects and body interface the record carries map one for one to the function
    // rows it states: a record that carries no body states none of them, and a record that carries
    // a body states its declared function graphs and the instances of its generics in two
    // segments, with an effect summary for every declared graph.
    const std::size_t functionRows = decoded.functionRows;
    if (!record.hasBody) {
        if (record.functionGraphs != 0 || !reading.body.graphs.empty()) {
            return "the record carries no body and states function graphs";
        }
        if (reading.bodyPresent && reading.body.segmentCount != 0) {
            return "the record carries no body and its container holds graphs";
        }
        return sourceProblem();
    }
    if (!reading.bodyPresent) {
        return "the record states a body the container does not carry";
    }
    if (record.functionGraphs != functionRows) {
        return "the record states " + std::to_string(record.functionGraphs) +
               " function graph(s) for " + std::to_string(functionRows) + " function row(s)";
    }
    if (record.effects.size() != functionRows) {
        return "the record states " + std::to_string(record.effects.size()) +
               " effect summary(ies) for " + std::to_string(functionRows) + " function row(s)";
    }
    {
        std::size_t declaredGraphs = 0;
        std::size_t instances      = 0;
        bool shape                 = true;
        for (const UnitBodyGraph &graph : reading.body.graphs) {
            if (graph.segment == 0) {
                shape = shape && instances == 0 && graph.localId == declaredGraphs;
                ++declaredGraphs;
            } else if (graph.segment == 1) {
                shape = shape && graph.localId == instances;
                ++instances;
            } else {
                shape = false;
            }
        }
        const std::uint32_t bodySegments =
            reading.body.graphs.empty() ? 0u : (instances == 0 ? 1u : 2u);
        if (!shape || reading.body.segmentCount != bodySegments || declaredGraphs != functionRows) {
            return "the body's graphs are not its declared function graphs and its generic "
                   "instances in two segments";
        }
    }
    for (std::size_t i = 0; i < record.effects.size(); ++i) {
        const UnitGraphEffect &effect = record.effects[i];
        if (effect.localId != i) {
            return "the record's effect summary " + std::to_string(i) + " is not graph " +
                   std::to_string(i) + "'s";
        }
        std::string detail;
        camel::core::sem::ResultAlias result;
        std::optional<camel::core::sem::Resource> allocates;
        camel::core::sem::ResourceSignature resources;
        if (effect.result.empty() || !decodeUnitGraphResult(effect.result, result, detail)) {
            return "the record does not say where graph " + std::to_string(i) +
                   "'s result comes from";
        }
        if (effect.allocates.empty() ||
            !decodeUnitGraphAllocates(effect.allocates, allocates, detail)) {
            return "the record does not say what graph " + std::to_string(i) + " allocates";
        }
        if (!decodeUnitResources(effect.resources, resources, detail)) {
            return "the effect of graph " + std::to_string(i) + " cannot be read: " + detail;
        }
        if (effect.exitTypeChanged && effect.exitType.empty()) {
            return "the effect of graph " + std::to_string(i) + " removes an exit type";
        }
    }
    // The body's interface names the graphs its effects carry, with the signatures the effects
    // closed to, and its fingerprint names it.
    {
        UnitInterface bodyInterface;
        std::string detail;
        if (!decodeUnitInterface(reading.body.interfaceBytes, bodyInterface, detail)) {
            return "the record's body interface cannot be read: " + detail;
        }
        if (interfaceFingerprintOf(bodyInterface) != record.interfaceFingerprint) {
            return "the record's interface fingerprint is not its body interface's";
        }
        for (const UnitInterfaceEntry &entry : bodyInterface.entries) {
            if (entry.module != moduleKey) {
                return "the body's interface names module '" + entry.module + "'";
            }
            if (entry.localId >= record.effects.size()) {
                return "the body's interface names graph " + std::to_string(entry.localId) +
                       ", which its effects do not carry";
            }
            if (record.effects[entry.localId].signature != entry.signature) {
                return "graph " + std::to_string(entry.localId) + " is exported as '" +
                       entry.signature + "' and its effect closed it as '" +
                       record.effects[entry.localId].signature + "'";
            }
        }
    }
    return sourceProblem();
}

bool Builder::declareUnitFromCatalogueFacts(
    const camel::core::module::module_ptr_t &module,
    const camel::compile::cache::UnitCacheReading &reading,
    std::unique_ptr<camel::compile::gct::Tree> &tree,
    const std::function<bool(camel::compile::gct::Tree &)> &typeCheck,
    const std::function<bool(camel::compile::gct::Tree &)> &declarationCheck,
    const std::function<void()> &clearCheck,
    const std::function<std::shared_ptr<camel::compile::detail::DeclarationCheck>(
        std::unique_ptr<camel::compile::gct::Tree>)> &evaluationCheck) {
    using namespace camel::compile::cache;
    if (module == nullptr || program_ == nullptr || context_ == nullptr || !cacheEntryCompiling_ ||
        !camel::compile::cache::enabled() || !cacheAppliesToThisBuilder()) {
        return false;
    }
    if (context_->mainModule() == module || module->path().empty()) {
        return false;
    }
    if (program_->units_.find(module.get()) != program_->units_.end() ||
        program_->nameTable_.find(module.get()) != nullptr) {
        return false;
    }
    auto user = std::dynamic_pointer_cast<camel::core::module::UserDefinedModule>(module);
    if (user == nullptr || user->diagnostics() == nullptr) {
        return false;
    }
    // The rule heads the pool holds for this module before the declaration's rows are parsed: the
    // rows parsed ahead of the declaration file their heads, and a record declined after that
    // leaves the unit to its source, which files the rules once more. A decline drops what this
    // read filed, so a parse that is thrown away leaves no head behind.
    const std::string declarationModuleKey = context_->moduleIdentity(*module);
    const std::size_t ruleHeadsBefore      = camel::core::ruleHeadCount(declarationModuleKey);
    // A record this read leaves to another path states why in the log and in the miss counter of
    // the `--time-phases` report, so a unit that loses its facts is not taken for a unit the cache
    // does not answer. `key` is the short name the counter carries; a row-level refusal is one
    // kind (`row`), a refusal of the whole record names what the record failed.
    const auto decline = [&](const std::string &reason, const char *key = "declined") {
        noteCacheMiss("facts", key);
        noteCacheDecline(*module, "facts");
        camel::core::dropRuleHeadsFrom(declarationModuleKey, ruleHeadsBefore);
        CAMEL_LOG_INFO_S(
            "Module",
            "Module '{}' is not declared from the facts in its record: {}.",
            module->name(),
            reason);
        return false;
    };
    const UnitRecord &record = reading.record;
    if (record.declaredInterface.empty() || record.declaredInterfaceFingerprint.empty() ||
        record.interfaceFingerprint.empty()) {
        return decline("the record carries no declaration facts", "no-record");
    }
    // The record's own facts, decoded once when the record was read in (`recordDecode`): a record
    // whose facts do not read back answers neither read, and a record whose imports cannot be
    // loaded is no record this read takes yet.
    const ProgramState::DecodedRecord &decoded = recordDecode(*module, reading);
    if (decoded.importsUnavailable) {
        return decline("the record's imports are not the closure the program holds", "imports");
    }
    if (!decoded.problem.empty()) {
        return decline("the record does not read back: " + decoded.problem, "record");
    }
    // The warnings the compile wrote are the documents its diagnostics were (see
    // `warningsToReplay`). One this build cannot read is a field the record cannot state, and the
    // unit is declared from its source; the warnings a record does carry are replayed when its
    // declarations are taken.
    for (const std::string &document : record.warnings) {
        camel::core::error::Diagnostic warning;
        if (!camel::compile::cache::decodeWarningDocument(document, warning)) {
            return decline(
                "a recorded warning is not a document this build can replay",
                "warnings");
        }
    }
    // The record's rows were checked against the unit's source when the record was decoded
    // (`recordProblem`): the source is still the one the record was written from and every row a
    // read takes from the text reads back from it. That check is what let the record be taken at
    // all, and the text it read is the one the pending rows and the evaluation bodies read later:
    // a record that reached here with no text was not checked, and is no record this read takes.
    const std::shared_ptr<const std::string> sourceText = decoded.source;
    if (sourceText == nullptr) {
        noteCacheMiss("read", "badrecord");
        noteCacheDecline(*module, "badrecord");
        CAMEL_LOG_INFO_S(
            "Module",
            "Module '{}' is not declared from its record: the record's rows were not checked "
            "against its source.",
            module->name());
        return false;
    }
    const UnitInterface &declared                = decoded.declared;
    const std::vector<std::string> &typeTable    = reading.body.typeTable;
    const std::vector<CatalogueRow> &rows        = decoded.keptRows;
    const std::vector<std::size_t> &keptRowIndex = decoded.keptRowIndex;
    if (declared.declarations.rows.empty()) {
        return decline("the record's catalogue states no declaration row", "no-rows");
    }
    // A function whose row states its facts is declared from them, and its body is the record's:
    // those functions have no declaration text to build bodies from. A record can declare a unit
    // whose functions are its facts only when the program's build reads that body. A program of
    // its own reads no record at its build (see `buildClosure`), so the unit is declared from its
    // source, as it is when the record's facts are declined.
    if (decoded.functionsFromFacts && cacheOwnProgramCompiling_) {
        return decline(
            "the record states its functions as facts, and a program of its own reads no body "
            "from a record",
            "body");
    }
    // A row the record leaves to the unit's text (a row read from its text, a tag or resource row
    // that states no facts): the unit is declared from its source and the reason is the row's.
    if (!decoded.policy.empty()) {
        return decline(decoded.policy, decoded.policyKey.c_str());
    }
    // A unit's record may leave some declaration rows to the unit's text: a generic function
    // (its template is made from its declaration), a rule's value or side function, a type the
    // record does not state. Such a row is held pending: the unit is declared from the facts of
    // the rows that state them, and the first lookup of a name a pending row holds reads the row
    // (units.cn.md 6). A unit whose rows all state their facts has nothing pending.
    const bool hasPendingRows = decoded.hasPendingRows;
    // Facts the rows above do not state: a result type an inferred fact names (a rule's side
    // function, an ordinary function whose exit the body decided) or the templates a type check
    // made from generic declarations. A unit that has pending rows reads those with them, so
    // they are not a reason to decline; a unit whose rows account for every declaration is
    // answered by the rows alone.
    if (!hasPendingRows) {
        if (!declared.declarations.inferred.empty()) {
            return decline("the record carries inferred facts", "inferred");
        }
        if (!declared.templates.empty()) {
            return decline("the unit declares generic templates", "templates");
        }
    }
    if (decoded.functionRows == 0 && !hasPendingRows) {
        // A unit that declares only tags or resources has no declaration the row facts state as a
        // signature, a value or an operator: its rows are the tags and resources themselves, and
        // the record states each in full. It is declared from those rows like any other unit, with
        // no function graph to map.
        const bool auxOnly =
            !rows.empty() && std::all_of(rows.begin(), rows.end(), [](const CatalogueRow &row) {
                return row.kind == "tag" || row.kind == "resource";
            });
        if (!auxOnly) {
            return decline("the unit declares no function", "no-function");
        }
    }
    // The rows the declaration reads with the module -- the function rows of a record that carries
    // its body, and the pending rows of the names its fact rows also declare -- are parsed from
    // the unit's source before the declaration stands: the slices of their groups are parsed once
    // and held, and the lookup that reads a group declares it from the held parse instead of
    // parsing the rows again. A record whose rows do not read back is no declaration this read
    // can take: the unit is left to its source before any state of this program changes, rather
    // than declared and then found to have lost the rows it needed.
    std::vector<std::string> eagerPendingNames;
    PendingUnits::Unit pendingSeed;
    if (hasPendingRows) {
        // The rows stand in the source's order, as the rows path puts its slices back where the
        // source wrote them: the names the unit exports are read in that order, and the lookup
        // reads the rows in it too.
        pendingSeed.rows = decoded.pendingRows;
        std::vector<std::size_t> pendingOrder(pendingSeed.rows.size());
        for (std::size_t i = 0; i < pendingOrder.size(); ++i) {
            pendingOrder[i] = i;
        }
        std::sort(
            pendingOrder.begin(),
            pendingOrder.end(),
            [&](const std::size_t left, const std::size_t right) {
                const CatalogueRow &a = pendingSeed.rows[left];
                const CatalogueRow &b = pendingSeed.rows[right];
                if (a.start != b.start) {
                    return a.start < b.start;
                }
                if (a.end != b.end) {
                    return a.end < b.end;
                }
                return left < right;
            });
        std::vector<CatalogueRow> orderedRows;
        orderedRows.reserve(pendingOrder.size());
        for (const std::size_t i : pendingOrder) {
            const CatalogueRow &row = pendingSeed.rows[i];
            for (const std::string &name : row.namesList) {
                pendingSeed.names.insert(name);
                if (row.exported(name)) {
                    pendingSeed.exports.push_back(name);
                }
            }
            orderedRows.push_back(std::move(pendingSeed.rows[i]));
        }
        pendingSeed.rows = std::move(orderedRows);
        // Names the fact rows and the pending rows both declare: an operator group or an overload
        // set of such a name holds the rules of both, and a lookup that finds the fact declaration
        // does not ask the pending store. The rows of the name are read with the declaration, so
        // the group the first call sees is the whole one.
        std::unordered_set<std::string> factNames;
        for (const CatalogueRow &row : rows) {
            for (const std::string &name : row.namesList) {
                factNames.insert(name);
            }
        }
        std::unordered_set<std::string> seen;
        for (const CatalogueRow &row : decoded.pendingRows) {
            for (const std::string &name : row.namesList) {
                if (factNames.contains(name) && seen.insert(name).second) {
                    eagerPendingNames.push_back(name);
                }
            }
        }
        // A record that carries the unit's body maps its declared graphs to the unit's functions
        // in the order the declarations were made, the source's order, and the body is read after
        // the declaration: a function row the record leaves to its text is read with the
        // declaration, in that order, so the graphs it makes stand where the body's graphs stand.
        // A rule's side is one such function, so its rule family is read with it. A unit whose
        // record carries no body has no graph to map and leaves every row to its lookups.
        const bool preludeUnit =
            context_->preludeModule() != nullptr && context_->preludeModule().get() == module.get();
        const bool functionsFromRows =
            record.hasBody && !preludeUnit && !decoded.functionsFromFacts;
        if (functionsFromRows) {
            for (const CatalogueRow &row : pendingSeed.rows) {
                if (row.kind == "function" && !row.namesList.empty()) {
                    eagerPendingNames.push_back(row.namesList.front());
                }
            }
        }
        pendingSeed.read.assign(pendingSeed.rows.size(), false);
        if (!eagerPendingNames.empty()) {
            // The source the rows were checked against when the record was taken: the check read
            // it already, and the same text is what the declaration and later lookups read.
            pendingSeed.source = sourceText;
            // The groups the declaration reads: the same closure and the same order the lookups
            // take, so each group is parsed once here and the lookup takes its ASTs as they are.
            std::string why;
            std::string missKey;
            const auto miss = [&](const char *reason, const std::string &detail) {
                missKey = std::string(reason) + ": " + detail;
            };
            for (const std::string &name : eagerPendingNames) {
                if (pendingSeed.built || pendingSeed.building ||
                    !pendingSeed.names.contains(name) || pendingSeed.readGroups.contains(name)) {
                    continue;
                }
                const std::vector<std::size_t> group = cataloguePendingGroup(pendingSeed, name);
                if (group.empty()) {
                    pendingSeed.readGroups.insert(name);
                    continue;
                }
                PendingUnits::Unit::PreparedRead held;
                held.group = group;
                std::vector<CatalogueSlice> parsedSlices;
                bool read = false;
                try {
                    read = parseCatalogueSlices(
                        context_,
                        module,
                        *pendingSeed.source,
                        pendingSeed.rows,
                        group,
                        parsedSlices,
                        held.asts,
                        miss,
                        "cache.pending.parse");
                } catch (const camel::core::error::BuildAbortException &) {
                    read    = false;
                    why     = "parse: the declaration slices report an abort";
                    missKey = "parse";
                } catch (const camel::core::error::Diagnostic &) {
                    read    = false;
                    why     = "parse: the declaration slices report a diagnostic";
                    missKey = "parse";
                }
                if (!read) {
                    why = missKey.empty() ? std::string("the declaration slices do not parse")
                                          : missKey;
                    return decline(
                        "the declaration rows it reads with the module do not read back: " + why,
                        "pending");
                }
                for (const std::size_t r : group) {
                    pendingSeed.read[r] = true;
                }
                pendingSeed.parsedRows += group.size();
                for (const std::size_t r : group) {
                    for (const std::string &heldName : pendingSeed.rows[r].namesList) {
                        pendingSeed.readGroups.insert(heldName);
                    }
                }
                if (pendingSeed.parsedRows >= pendingSeed.rows.size()) {
                    pendingSeed.built = true;
                }
                pendingSeed.prepared.push_back(std::move(held));
            }
            // The store hands each group to its lookup from its own read marks, as a lookup that
            // has not read the group yet: the reads above only decided which groups stand.
            pendingSeed.read.assign(pendingSeed.rows.size(), false);
            pendingSeed.readGroups.clear();
            pendingSeed.parsedRows = 0;
            pendingSeed.built      = false;
        }
    }
    if (!prepareCatalogueImports(module, record)) {
        return decline("the record's imports are not the closure the program holds", "imports");
    }
    // A row whose type the record does not state, or that names a type this build has not
    // declared, is no record this read can take from facts: the unit is declared from its source.
    if (decoded.undecodable) {
        return decline("the record names a type this build does not hold");
    }
    // The shapes of the unit's rules, as the record carries them: installed in the context's
    // table before the unit's declarations are made, so a `Match<rule>` the unit or a later
    // module names is answered from the record and not from a process-wide table a parse filled.
    // The field types the record wrote are read in the record's type context; a shape whose field
    // type does not read back is left to the rule's own text.
    {
        camel::compile::RuleMatchTable &table = camel::compile::ruleMatchTableOf(*context_);
        const camel::core::type::StableTypeContext types =
            catalogueTypeContext(*module, stableTypeContext(), decoded.localTypes, nullptr);
        for (const camel::compile::cache::UnitRecord::ShapeRow &row : record.shapes) {
            camel::compile::RuleMatchShape shape;
            shape.module    = row.module;
            shape.name      = row.name;
            shape.qualified = row.qualified;
            shape.generic   = row.generic;
            bool usable     = true;
            for (const camel::compile::cache::UnitRecord::ShapeField &field : row.fields) {
                camel::compile::RuleMatchFieldShape out;
                out.name = field.name;
                out.kind = static_cast<camel::parse::ast::RuleFieldKind>(field.kind);
                if (!field.type.empty()) {
                    camel::core::type::Type *type = nullptr;
                    std::string detail;
                    if (!camel::core::type::decodeStableType(field.type, type, detail, &types)) {
                        usable = false;
                        break;
                    }
                    out.resolved = type;
                }
                shape.fields.push_back(std::move(out));
            }
            if (usable) {
                table.addRecordShape(std::move(shape));
            }
        }
    }
    // No `gct` row is opened: the tree is assembled from the record's facts, so nothing of the
    // unit is parsed from its source or built from a parse tree.
    auto built = std::make_unique<camel::compile::gct::Tree>();
    // The construction tree: the declarations first, in the order the source writes them (the
    // rows stand in the name table's order, so each row's span puts it back where the source had
    // it, the order the declared graphs are numbered in), then the bodies' function nodes and
    // the value statements in the same order, with the export list last.
    std::vector<std::size_t> sourceOrder(rows.size());
    for (std::size_t i = 0; i < rows.size(); ++i) {
        sourceOrder[i] = i;
    }
    std::sort(
        sourceOrder.begin(),
        sourceOrder.end(),
        [&](const std::size_t left, const std::size_t right) {
            if (rows[left].start != rows[right].start) {
                return rows[left].start < rows[right].start;
            }
            if (rows[left].end != rows[right].end) {
                return rows[left].end < rows[right].end;
            }
            return left < right;
        });
    std::vector<camel::compile::gct::node_ptr_t> declNodes;
    std::vector<camel::compile::gct::node_ptr_t> stmtNodes;
    std::vector<std::string> exports;
    std::unordered_set<std::string> exportAdded;
    // The types the rows declare and export, exported with the declaration once the record is
    // taken: a record whose body or checker declines leaves the module's exports as it found
    // them, so the source the unit is then declared from exports its own types and no name
    // answers with two instances of one declaration.
    std::vector<std::pair<std::string, camel::core::type::Type *>> rowExportedTypes;
    for (const std::size_t i : sourceOrder) {
        const CatalogueRow &row = rows[i];
        const std::string &name = row.namesList.front();
        const std::size_t orig  = keptRowIndex[i];
        const auto addExport    = [&](const std::string &exportName) {
            if (exportAdded.insert(exportName).second) {
                exports.push_back(exportName);
            }
        };
        if (row.kind == "function") {
            auto *open = camel::core::type::OpenFunctionType::copyOf(decoded.rowFunction[orig]);
            if (open == nullptr) {
                return decline("the signature of the function '" + name + "' cannot be opened");
            }
            camel::compile::gct::node_ptr_t declNode = built->makeDecl(name, true);
            *declNode << built->makeType(open);
            declNodes.push_back(declNode);
            camel::compile::gct::node_ptr_t funcNode = built->makeFunc(name);
            *funcNode << built->makeType(open);
            stmtNodes.push_back(funcNode);
            if (row.exported(name)) {
                addExport(name);
            }
        } else if (row.kind == "type") {
            camel::compile::gct::node_ptr_t declNode = built->makeDecl(name, false);
            *declNode << built->makeType(decoded.rowType[orig]);
            declNodes.push_back(declNode);
            if (row.exported(name)) {
                addExport(name);
                rowExportedTypes.emplace_back(name, decoded.rowType[orig]);
            }
        } else if (row.kind == "value") {
            camel::compile::gct::node_ptr_t node = built->makeNRef(name);
            if (row.hasInit && row.initNone) {
                built->markNativeValue(node, decoded.rowType[orig]);
            } else {
                *node << built->makeData(decoded.rowData[orig]);
            }
            if (row.declaredType) {
                node->setDeclaresType();
            }
            stmtNodes.push_back(node);
            if (row.exported(name)) {
                addExport(name);
            }
        } else if (row.kind == "operator" || row.kind == "tag" || row.kind == "resource") {
            // A rule, a tag or a resource the record states is a declaration of its module: an
            // exported one stands in the export list the root carries, and the name phase reads
            // its form there.
            if (row.exported(name)) {
                addExport(name);
            }
        }
    }
    auto root = built->makeVari();
    for (const auto &node : declNodes) {
        *root << node;
    }
    for (const auto &node : stmtNodes) {
        *root << node;
    }
    if (!exports.empty()) {
        std::vector<Reference> refs;
        refs.reserve(exports.size());
        for (const std::string &name : exports) {
            refs.emplace_back(name);
        }
        *root << built->makeExpt(refs);
    }
    built->setRoot(root);
    // The rule of an operator declaration the record states: the declaration is no node of the
    // tree, so its rule is given the URI, the signature and the call form the row states, the
    // same way the record's operator rows of the prelude are.
    std::vector<ProgramState::CatalogueOperatorFact> operatorFacts;
    for (std::size_t i = 0; i < rows.size(); ++i) {
        const CatalogueRow &row = rows[i];
        if (row.kind != "operator") {
            continue;
        }
        const std::size_t orig = keptRowIndex[i];
        operatorFacts.push_back(
            ProgramState::operatorFactOf(
                row,
                typeTable[row.sigIndex - 1],
                declared.declarations.rows[orig],
                0,
                row.start));
        if (auto *signature = decoded.contextSignatures[orig]; signature != nullptr) {
            // The row's signature names a type of this program: the rule and the checker's
            // candidate ask the cell, which already holds the signature read with the unit's
            // table. One decode, counted here as a claim decoded.
            operatorFacts.back().signatureCell->value = signature;
            operatorFacts.back().signatureCell->eager = true;
            camel::utils::phase::count("cache.claims.decoded", 1);
        }
    }
    // The record's body is tried before the unit is declared: the facts of a record are taken
    // only for a body this build loads, the trial the body read at the unit's build runs. A body
    // the trial refuses is a record the source answers, and nothing of the unit is declared from
    // facts a build cannot take. The trial resolves the body's named types against the rows this
    // read declared and the units the program holds, the context the rows were decoded in.
    if (!reading.body.graphs.empty()) {
        if (reading.body.unit != context_->moduleIdentity(*module)) {
            return decline("the record's body names another unit", "body-unit");
        }
        // The body's declared graphs come first, one for each function the record states, and the
        // graphs of its generic instances follow, the way the read at a unit's build segments
        // them: the trial loads the instances at slots past the declared stretch, and the hit
        // places them on the numbers the instance table gives them.
        std::size_t bodyFunctions = 0;
        std::size_t bodyInstances = 0;
        bool shape                = true;
        for (std::size_t i = 0; i < reading.body.graphs.size(); ++i) {
            const auto &graph = reading.body.graphs[i];
            if (graph.segment == 0) {
                shape = shape && bodyInstances == 0 && graph.localId == bodyFunctions;
                ++bodyFunctions;
            } else if (graph.segment == 1) {
                shape = shape && graph.localId == bodyInstances;
                ++bodyInstances;
            } else {
                shape = false;
            }
        }
        shape = shape && reading.body.segmentCount == (bodyInstances == 0 ? 1u : 2u);
        if (!shape) {
            return decline(
                "the record's body is not its function graphs and its instance graphs in two "
                "segments",
                "body-shape");
        }
        // The declaration reads the cache into the program whose scope is current (a program of
        // its own declaring its modules), or, outside any program's scope, into the context's
        // entry program's assembly (the one the context holds).
        ProgramAssembly &declaration = declarationAssembly();
        ensureRootGraph(declaration);
        ProgramAssemblyScope activeDeclaration(*this, declaration);
        const camel::runtime::GraphId unitRoot = declaration.root != nullptr
                                                     ? declaration.root->graphId()
                                                     : camel::runtime::kInvalidGraphId;
        std::vector<std::vector<std::string>> captures;
        std::string bodyWhy;
        const camel::core::type::StableTypeContext bodyTypes =
            catalogueTypeContext(*module, stableTypeContext(), decoded.localTypes, nullptr);
        const bool tried =
            camel::runtime::isValid(unitRoot) &&
            trialLoadCachedBody(
                reading.body,
                static_cast<camel::runtime::GraphId>(camel::runtime::toValue(unitRoot) + 1),
                unitRoot,
                captures,
                bodyWhy,
                &bodyTypes);
        if (!tried) {
            return decline(
                "the record's body cannot be loaded: " +
                    (bodyWhy.empty() ? std::string("the program has no root graph for it")
                                     : bodyWhy),
                "body-load");
        }
    }
    // The record is taken: its import statements are the module's, noted in the order they were
    // written, the same bindings its source would note.
    if (!noteCatalogueImports(module, record)) {
        return decline("the record's import statements do not read back", "imports");
    }
    // The tags and resources the record states are installed in the types the rows were read in:
    // the declaration a tag stands for is made before the module's declarations are named.
    program_->catalogueAuxRows_[module.get()] = decoded.auxRows;
    if (decoded.auxRowCount > 0) {
        CAMEL_LOG_INFO_S(
            "Module",
            "cache.aux.rows {} rows={} fromRows={}.",
            module->name(),
            decoded.auxRowCount,
            decoded.statedAuxRows);
    }
    // A unit whose record leaves rows to its text is not a unit of facts only: its tree carries
    // those declarations once a lookup reads them, so a program that declares the unit again
    // from its tree builds it from them (a types-only unit's body is the empty one). Only a unit
    // whose every declaration is the record's facts has no declaration text at all.
    if (!hasPendingRows) {
        program_->catalogueFactModules_.insert(module.get());
    }
    program_->catalogueFactRows_[module.get()]   = declared.declarations.rows;
    program_->catalogueTypeTables_[module.get()] = typeTable;
    if (!operatorFacts.empty()) {
        program_->catalogueNativeOperators_[module.get()] = std::move(operatorFacts);
    }
    if (!decoded.kernelFacts.empty()) {
        program_->implKernelRecordFacts_[module.get()] = decoded.kernelFacts;
    }
    program_->catalogueDeclaredModules_.insert(module.get());
    // The declarations are read the way the rows read-back path reads them: the tags and
    // resources the record states are declared, the module's names are read from the tree, and
    // the type-checking stage runs over the declarations before the module is declared. A
    // checker error is a declaration read from facts the checker does not accept: the unit is
    // left to the rows or source path, with the trial's names, catalogue state and tag and
    // resource declarations released, and the reason is logged.
    declareCatalogueAuxRows(module);
    declareNames(module, *built);
    bool checked = !user->diagnostics()->hasErrors();
    if (checked && typeCheck) {
        // The check answers whether it accepted the declarations; its diagnostics are its own and
        // are reported by the path that takes the unit after this one declines.
        checked = typeCheck(*built);
    }
    if (!checked) {
        program_->nameTable_.release(*module);
        program_->catalogueFactModules_.erase(module.get());
        program_->catalogueFactRows_.erase(module.get());
        program_->catalogueTypeTables_.erase(module.get());
        program_->catalogueNativeOperators_.erase(module.get());
        program_->catalogueNativeOperatorsDeclared_.erase(module.get());
        program_->implKernelRecordFacts_.erase(module.get());
        program_->catalogueDeclaredModules_.erase(module.get());
        program_->catalogueAuxRows_.erase(module.get());
        program_->catalogueAuxDeclared_.erase(module.get());
        // The check's objects hold the trial tree: they are dropped before it is released.
        if (clearCheck) {
            clearCheck();
        }
        return decline("the checker does not accept the declarations read from its facts", "check");
    }
    std::size_t pendingRowCountKept = 0;
    if (hasPendingRows) {
        // The rows the record leaves to the unit's text (units.cn.md 6): the unit is declared
        // without them and the first lookup of a name one of them holds reads them. The
        // interface the record states is the one the unit freezes: its rows are the declaration
        // surface, so a cache read answers from the record until a lookup makes the rows. The
        // rows were ordered and their names and parse reads taken before the declaration.
        PendingUnits::Unit pendingUnit = std::move(pendingSeed);
        pendingRowCountKept            = pendingUnit.rows.size();
        pendingUnit.check              = declarationCheck;
        pendingUnit.clearCheck         = clearCheck;
        // The rows the record declared from its facts are the rows the unit holds beside these;
        // the pending rows are counted as the lookups read them (`decls=K/M`).
        pendingUnit.factRows = declared.declarations.rows.size() - pendingRowCountKept;
        pendingUnit.read.assign(pendingRowCountKept, false);
        if (program_->pendingUnits_ == nullptr) {
            program_->pendingUnits_ = std::make_shared<PendingUnits>();
        }
        static_cast<PendingUnits *>(program_->pendingUnits_.get())->units[module.get()] =
            std::move(pendingUnit);
        ProgramState::PendingDeclaredInterface declaredInterface;
        declaredInterface.bytes                  = record.declaredInterface;
        declaredInterface.fingerprint            = record.declaredInterfaceFingerprint;
        declaredInterface.rows                   = declared.declarations.rows.size();
        // The hit row counts the rows the facts declared: a pending row stands in that count
        // once a lookup has read it (`decls=K/M`), none at the hit.
        declaredInterface.parsedRows             = pendingUnit.factRows;
        declaredInterface.interfaceFingerprint   = record.interfaceFingerprint;
        declaredInterface.arrangementFingerprint = arrangementFingerprintOf(record.effects);
        program_->pendingDeclaredInterfaces_[module.get()] = std::move(declaredInterface);
    }
    // Every unit the record declared keeps the rows it declared from facts, with their spans, and
    // the declaration check kept from the record read: an evaluation that runs a function the
    // record states as facts reads the function's body from the unit's source through them. The
    // pending store of a unit that left rows to its text already holds the same rows and check;
    // a unit of facts only gets the entry here so its fact functions are reached the same way.
    if (program_->pendingUnits_ == nullptr) {
        program_->pendingUnits_ = std::make_shared<PendingUnits>();
    }
    {
        PendingUnits &store      = *static_cast<PendingUnits *>(program_->pendingUnits_.get());
        PendingUnits::Unit &held = store.units[module.get()];
        if (!hasPendingRows) {
            held.factRows = declared.declarations.rows.size();
        }
        // The source the rows and the fact-row bodies are read from: the one the record's rows
        // were checked against when the record was taken, so a later read opens no other text.
        held.source          = sourceText;
        held.factRowCells    = rows;
        held.evaluationCheck = evaluationCheck;
    }
    // The pending rows of a name that also has fact rows are read with the declaration: a lookup
    // of the name finds the fact declaration and does not ask the pending store, and the group of
    // the name has to hold all its rules the first time it is asked. The declaration reads them
    // itself, after its own nodes stand and before its interface and hit row are counted. A
    // function row the body needs mapped is read with the declaration for the same reason.
    if (!eagerPendingNames.empty()) {
        program_->eagerPendingNames_[module.get()] = std::move(eagerPendingNames);
    }
    for (const auto &[typeName, type] : rowExportedTypes) {
        module->exportType(Reference(typeName), type);
    }
    declareModule(module, *built, user->diagnostics());
    tree = std::move(built);
    // The unit's declarations are the record's facts. The warnings the record carries are
    // replayed where the unit's body is taken from the record (the body hit); a unit whose
    // functions are built from their declarations on demand reports the warnings of the bodies
    // it builds, as the cold build does.
    if (pendingRowCountKept != 0) {
        CAMEL_LOG_INFO_S(
            "Module",
            "Module '{}' is declared from the {} fact row(s) of its record; {} declaration row(s) "
            "are read when a name they hold is first looked up.",
            module->name(),
            rows.size(),
            pendingRowCountKept);
    } else {
        CAMEL_LOG_INFO_S(
            "Module",
            "Module '{}' is declared from the {} fact row(s) of its record.",
            module->name(),
            rows.size());
    }
    // The unit's declarations are its record's facts: its declaration is a hit, and a hit writes
    // no record. A unit the program never builds leaves the record that declared it untouched,
    // full or not; a unit whose body the program later builds from its source is a miss at that
    // build and writes the record then.
    if (const auto found = program_->units_.find(module.get()); found != program_->units_.end()) {
        program_->cacheUnits_[found->second.get()].declaredHit = true;
    }
    return true;
}

void Builder::declareCatalogueAuxRows(const camel::core::module::module_ptr_t &module) {
    if (module == nullptr || program_ == nullptr || program_->exports_ == nullptr) {
        return;
    }
    const auto found = program_->catalogueAuxRows_.find(module.get());
    if (found == program_->catalogueAuxRows_.end() || found->second.empty()) {
        return;
    }
    if (!program_->catalogueAuxDeclared_.insert(module.get()).second) {
        return;
    }
    const auto &rows = found->second;
    // The tags and resources are declared together, before the module's names are read: the
    // place the source path registers them (`gct::Builder::visitModule`: every tag, then every
    // resource, before any declaration is lowered). A tag carries its condition text and the
    // kind of each parameter as the row states them; a parameter the row states a Value type for
    // carries the type the row's table entry decodes to, rendered as its written text. A
    // resource carries the modifier bits and the members of its group. A name the module already
    // declares as its tag or resource is left as it is: a declaration already admitted from the
    // record's rows is not made a second time.
    for (const ProgramState::CatalogueAuxRow &row : rows) {
        if (row.kind == "tag") {
            if (!module->declaredTag(row.name).has_value()) {
                camel::core::tag::Decl decl;
                decl.module     = module->name();
                decl.ident      = row.name;
                decl.machineKey = camel::core::tag::machineKey(*module, row.name);
                decl.name = decl.module.empty() ? decl.ident : decl.module + "::" + decl.ident;
                decl.on   = static_cast<camel::core::tag::Positions>(row.on);
                decl.typeParams         = row.typeParams;
                decl.functionTypeParams = row.fparams;
                decl.when               = row.when;
                for (const std::string &alias : row.aliases) {
                    decl.aliases.emplace_back(alias);
                }
                std::vector<camel::core::tag::ParamType> types;
                types.reserve(row.params.size());
                for (const ProgramState::CatalogueAuxRow::Param &param : row.params) {
                    const auto kind = static_cast<camel::core::tag::ParamTypeKind>(param.kind);
                    camel::core::tag::ParamType type;
                    type.kind = kind;
                    std::string written;
                    if (kind == camel::core::tag::ParamTypeKind::Value && param.type != nullptr) {
                        type.type = param.type;
                        written   = param.type->toString();
                    }
                    decl.params.push_back(
                        camel::core::tag::TagParam{param.name, std::move(written)});
                    types.push_back(type);
                }
                const camel::core::tag::TagId id = camel::core::tag::declare(std::move(decl));
                if (id == camel::core::tag::kNoTag) {
                    continue;
                }
                module->addDeclaredTag(row.name, id);
                module->setTagParameterTypes(id, std::move(types));
            }
            if (row.exported) {
                if (const auto id = module->declaredTag(row.name); id.has_value()) {
                    program_->exports_->exportEntity(
                        *module,
                        Reference(row.name),
                        camel::core::module::detail::EntityAccess::makeTag(*id));
                }
            }
        } else if (row.kind == "resource") {
            if (module->resource(Reference(row.name)) == nullptr) {
                camel::core::module::Module::ResourceDecl resource;
                for (std::size_t i = 0; i < camel::parse::ast::kResourceModifierCount; ++i) {
                    resource.modifiers.setModifier(
                        i,
                        (row.mods & static_cast<std::uint8_t>(1u << i)) != 0);
                }
                for (const std::string &member : row.members) {
                    resource.members.emplace_back(member);
                }
                module->declareResource(Reference(row.name), std::move(resource));
            }
            if (row.exported) {
                module->setResourceExported(Reference(row.name));
            }
        }
    }
}

bool Builder::prepareCatalogueImports(
    const camel::core::module::module_ptr_t &module,
    const camel::compile::cache::UnitRecord &record) {
    std::vector<CatalogueImport> imports;
    std::vector<camel::core::module::module_ptr_t> importedModules;
    if (!loadCatalogueImports(context_, module.get(), record, true, imports, importedModules)) {
        return false;
    }
    // The closure the record was written under, read from the records of the units it names:
    // every unit reached through the imports has a record whose keys (but the imports one)
    // agree, and the interface and arrangement fingerprints keyed on are that record's.
    std::vector<ImportClosureRow> current;
    {
        const std::vector<CachePathRoot> pathRoots = cachePathRootsOf(*context_);
        const std::string unitPath = module != nullptr ? module->path() : std::string();
        std::vector<const camel::core::module::Module *> pending;
        std::unordered_set<const camel::core::module::Module *> visited;
        const auto enqueue = [&](const camel::core::module::Module *member) {
            if (member != nullptr && member != module.get() && visited.insert(member).second) {
                pending.push_back(member);
            }
        };
        for (const auto &imported : importedModules) {
            enqueue(imported.get());
        }
        while (!pending.empty()) {
            const camel::core::module::Module *member = pending.back();
            pending.pop_back();
            // The closure the record was written under is the keys of the units the program held,
            // not the keys their records state: a unit rebuilt from its source holds the keys its
            // build settled, and a unit read from its record holds the keys the record stated.
            // The write takes the closure from the program's units, so the read takes it from
            // them too; a module the program has not declared yet stands for its record's keys
            // (its imports' records are read before its own), and a module the compiler carries,
            // which has no record, stands for its own identity.
            const auto unit = program_->units_.find(member);
            if (unit != program_->units_.end()) {
                const auto known = program_->cacheUnits_.find(unit->second.get());
                if (known != program_->cacheUnits_.end() && known->second.interfaceReady &&
                    known->second.arrangementReady) {
                    current.push_back(
                        {member->name(),
                         cacheRecordPathOf(pathRoots, unitPath, member->path()),
                         known->second.interfaceFingerprint,
                         known->second.arrangementFingerprint});
                    for (const camel::core::module::Module *dependency :
                         member->dependencyModules()) {
                        enqueue(dependency);
                    }
                    continue;
                }
            }
            camel::compile::cache::UnitCacheKeys memberKeys =
                camel::compile::cache::keysForUnit(member->path());
            memberKeys.importsFingerprint.clear();
            const camel::compile::cache::UnitCacheReading memberReading =
                camel::compile::cache::readUnitCacheBeforeImports(memberKeys, &unitCacheImages());
            if (memberReading.outcome != camel::compile::cache::UnitCacheOutcome::Hit) {
                if (unit != program_->units_.end()) {
                    return false;
                }
                const std::string memberPath =
                    cacheRecordPathOf(pathRoots, unitPath, member->path());
                current.push_back(
                    {member->name(),
                     memberPath,
                     "module:" + member->name() + ":" + memberPath,
                     {}});
                continue;
            }
            current.push_back(
                {member->name(),
                 cacheRecordPathOf(pathRoots, unitPath, member->path()),
                 memberReading.record.interfaceFingerprint,
                 arrangementFingerprintOf(memberReading.record.effects)});
            for (const camel::core::module::Module *dependency : member->dependencyModules()) {
                enqueue(dependency);
            }
        }
        const auto before = [](const ImportClosureRow &left, const ImportClosureRow &right) {
            if (left.name != right.name) {
                return left.name < right.name;
            }
            if (left.interfaceKey != right.interfaceKey) {
                return left.interfaceKey < right.interfaceKey;
            }
            return left.arrangementKey < right.arrangementKey;
        };
        std::sort(current.begin(), current.end(), before);
        std::vector<ImportClosureRow> stored;
        for (const std::string &line : record.importUnits) {
            std::string name;
            std::string path;
            std::string interfaceKey;
            std::string arrangementKey;
            if (!parseCatalogueClosureRow(line, name, path, interfaceKey, arrangementKey)) {
                return false;
            }
            stored.push_back({name, path, interfaceKey, arrangementKey});
        }
        std::sort(stored.begin(), stored.end(), before);
        bool same = current.size() == stored.size();
        for (std::size_t i = 0; same && i < current.size(); ++i) {
            same = current[i].name == stored[i].name && current[i].path == stored[i].path &&
                   current[i].interfaceKey == stored[i].interfaceKey &&
                   current[i].arrangementKey == stored[i].arrangementKey;
        }
        if (!same) {
            return false;
        }
    }
    return true;
}

bool Builder::noteCatalogueImports(
    const camel::core::module::module_ptr_t &module,
    const camel::compile::cache::UnitRecord &record) {
    const auto origin = camel::source::kInvalidOriginId;
    std::vector<CatalogueImport> imports;
    std::vector<camel::core::module::module_ptr_t> importedModules;
    if (!loadCatalogueImports(context_, module.get(), record, false, imports, importedModules)) {
        return false;
    }
    // The import statements, replayed in the order they were written: the bindings the
    // construction tree would have noted, and the facts the module's own record is written
    // from.
    for (std::size_t i = 0; i < imports.size(); ++i) {
        const CatalogueImport &import                     = imports[i];
        const camel::core::module::module_ptr_t &imported = importedModules[i];
        if (imported == nullptr || imported.get() == module.get()) {
            continue;
        }
        if (import.interfaceRead) {
            // A read of that module's interface (Module::noteInterfaceRead) is not an import:
            // it replays the read and binds no name.
            module->noteInterfaceRead(imported);
            continue;
        }
        const std::size_t nsAt = import.fullPath.find("::");
        const std::string importPath =
            nsAt == std::string::npos ? import.fullPath : import.fullPath.substr(0, nsAt);
        std::vector<std::string> nsPath;
        if (nsAt != std::string::npos) {
            const Reference ns(import.fullPath.substr(nsAt + 2));
            nsPath = ns.paths();
            nsPath.push_back(ns.ident());
        }
        module->noteImport(imported, origin, 0, 0);
        module->noteImportFact(import.fullPath, import.asName, import.refs);
        module->importDefaultRefsFromMod(imported);
        if (import.refs.empty()) {
            if (nsPath.empty()) {
                const Reference localNamespace =
                    import.asName.empty() ? camel::compile::gct::defaultImportNamespace(importPath)
                                          : Reference(import.asName);
                module->markImportedNamespaceFromMod(localNamespace, imported, origin, 0, 0);
            } else {
                const Reference localNamespace =
                    import.asName.empty() ? Reference(nsPath.back()) : Reference(import.asName);
                module->markImportedNamespaceFromMod(
                    localNamespace,
                    Reference(nsPath),
                    imported,
                    origin,
                    0,
                    0);
            }
        } else {
            for (const auto &[localName, remoteName] : import.refs) {
                const Reference local(localName);
                const Reference remote(remoteName);
                module->markImportedRefFromMod(local, remote, imported);
                module->noteNamedImport(local, remote, imported, origin, 0, 0);
                module->markImportedNamespaceFromMod(local, remote, imported);
            }
        }
    }
    return true;
}

std::vector<compile_graph_ptr_t> Builder::declaredFunctionGraphsOf(const ModuleUnit &unit) {
    std::vector<compile_graph_ptr_t> graphs;
    for (const auto &declaration : unit.declarations) {
        if (declaration != nullptr && declaration->graph != nullptr &&
            camel::runtime::isValid(declaration->graph->graphId())) {
            graphs.push_back(declaration->graph);
        }
    }
    std::sort(
        graphs.begin(),
        graphs.end(),
        [](const compile_graph_ptr_t &a, const compile_graph_ptr_t &b) {
            return graphNumber(a->graphId()) < graphNumber(b->graphId());
        });
    graphs.erase(
        std::unique(
            graphs.begin(),
            graphs.end(),
            [](const compile_graph_ptr_t &a, const compile_graph_ptr_t &b) {
                return graphNumber(a->graphId()) == graphNumber(b->graphId());
            }),
        graphs.end());
    return graphs;
}

bool Builder::readDeclarationRecord(ModuleUnit &unit) {
    if (program_ == nullptr || context_ == nullptr || unit.module == nullptr) {
        return false;
    }
    if (!cacheEntryCompiling_ || !cacheAppliesToThisBuilder() ||
        !camel::compile::cache::enabled()) {
        return false;
    }
    auto &info = program_->cacheUnits_[&unit];
    if (info.declaredFromRecord || info.hit) {
        return false;
    }
    if (context_->mainModule() == unit.module || unit.module->path().empty() || unit.failed) {
        return false;
    }
    if (!info.declaredReady || info.declaredInterfaceBytes.empty()) {
        return false;
    }
    std::string imports;
    if (!importsFingerprintOf(unit, imports)) {
        return false;
    }
    camel::compile::cache::UnitCacheKeys keys =
        camel::compile::cache::keysForUnit(unit.module->path());
    keys.importsFingerprint = imports;
    keys.graphFormatVersion = camel::compile::cache::graphFormatVersion();
    camel::compile::cache::UnitCacheReading reading =
        camel::compile::cache::readUnitCache(keys, &unitCacheImages());
    // A record that stands for the unit's declarations alone is answered here, where the unit's
    // declarations are the question: a declaration-only record ('hasBody' false) is no answer
    // for a body, and no read that needs one takes it.
    const bool preludeUnit    = context_->preludeModule().get() == unit.module.get();
    const bool ambientPrelude = preludeUnit && info.declaredFromCatalogue;
    const auto declined       = [&](const std::string &why) {
        CAMEL_LOG_INFO_S(
            "Module",
            "Module '{}' is not read from its declaration record: {}.",
            unit.module->name(),
            why);
        return false;
    };
    if (reading.outcome != camel::compile::cache::UnitCacheOutcome::Hit &&
        reading.outcome != camel::compile::cache::UnitCacheOutcome::RecordOnly) {
        std::string detail = reading.detail;
        if (reading.recordPresent && detail == "an imported unit's interface moved") {
            if (const std::string drift = importsDriftDetail(unit, reading.record);
                !drift.empty()) {
                detail += " (" + drift + ")";
            }
        }
        if (reading.recordPresent ||
            reading.outcome != camel::compile::cache::UnitCacheOutcome::NoFile) {
            CAMEL_LOG_INFO_S(
                "Module",
                "Module '{}' is not read from its declaration record: {} ({}).",
                unit.module->name(),
                camel::compile::cache::outcomeName(reading.outcome),
                detail);
        }
        return false;
    }
    if (!reading.recordPresent) {
        return declined("the container carries no record");
    }
    if (!reading.bodyPresent && !ambientPrelude) {
        return declined("the record carries no body and the unit is not the ambient prelude");
    }
    const camel::compile::cache::UnitRecord &record = reading.record;
    // The record's own facts were decoded when the record was read in (`recordDecode`): a record
    // whose facts do not read back answers no declaration read either, and the unit is declared
    // from its source and its body read misses the record on the same ground.
    if (const ProgramState::DecodedRecord &decoded = recordDecode(*unit.module, reading);
        !decoded.problem.empty()) {
        return declined("the record does not read back: " + decoded.problem);
    }
    // The rules the module declares were filed with its declarations, and the record carries
    // them by identity: a record that lists a rule the module does not declare as it describes
    // it, or lacks one it declares, is no answer for the declarations. Nothing is taken and the
    // source build repeats the declaration and files the rules again.
    if (const std::string ruleWhy = ruleRecordDetail(unit, record); !ruleWhy.empty()) {
        return declined("the record's rules are not the module's: " + ruleWhy);
    }
    // The ambient prelude declared from its record's catalogue rows: the rows are its declarations
    // (the declared interface derived from them is checked against the record's below), its
    // functions are built where they are called from those declarations, and the body the record
    // carries is either the declaration stubs the writer made of the same declarations or the
    // body of a record a full build wrote, neither of which is a body this read can take. The
    // record is taken on its declarations alone. A record that carries no body (a
    // declaration-only record) is taken here for the same reason: its function rows are the
    // declarations, and the body a caller needs is built from them where the function is called.
    // Only a record whose body carries no graph is answered here. A unit whose function graphs
    // are in the record is read at its build, when the units it imports have been built.
    if (!reading.body.graphs.empty() && !ambientPrelude) {
        return declined("the record carries a body; the unit's graphs are read at its build");
    }
    if (record.declaredInterfaceFingerprint != info.declaredInterfaceFingerprint ||
        record.declaredInterface != info.declaredInterfaceBytes) {
        return declined("the declarations this run made are not the record's");
    }
    const std::vector<camel::runtime::GraphId> declared = declaredFunctionGraphs(unit);
    const std::vector<const DraftGraphBuilder *> owned  = ownedGraphs(unit);
    // The record answered here is the one of a unit whose owned graphs are exactly its declared
    // function graphs, except the ambient prelude: the program creates graphs for its declarations
    // beyond the declared functions (the template graphs its generic declarations name), and each
    // declared graph is looked for among the owned ones below. A record that carries no body maps
    // no effect summary to a graph either: its function rows are read from their text.
    if (!ambientPrelude && record.hasBody &&
        (owned.size() != declared.size() || record.effects.size() != declared.size())) {
        return declined("the record's effect rows do not match the unit's declared graphs");
    }
    // The ambient prelude's record carries the effect rows of the bodies the writer built; this
    // read builds none of the prelude's bodies, so those rows are the record's settled facts and
    // are not compared with the declared stubs. Each declared graph and its exit type are still
    // checked below.
    const bool compareEffects = !ambientPrelude && record.hasBody;
    if (ambientPrelude && record.hasBody && record.effects.size() != declared.size()) {
        return declined("the record's effect rows do not match the prelude's declared graphs");
    }
    // The effect each declared graph has now, from its declaration alone, is the one the record
    // holds for it: a unit whose declared graphs its body built would differ, and its record is
    // an answer for its build.
    for (std::size_t i = 0; i < declared.size(); ++i) {
        const DraftGraphBuilder *graph = nullptr;
        for (const DraftGraphBuilder *candidate : owned) {
            if (candidate != nullptr &&
                graphNumber(candidate->graphId()) == graphNumber(declared[i])) {
                graph = candidate;
                break;
            }
        }
        if (graph == nullptr) {
            return declined("a declared function graph is not built in this run");
        }
        const camel::core::type::FunctionType *type = graph->funcType();
        if (type == nullptr) {
            return declined("a declared function graph has no signature");
        }
        camel::compile::cache::UnitGraphEffect effect;
        effect.localId = static_cast<std::uint32_t>(i);
        std::string resourceDetail;
        if (!camel::compile::cache::encodeUnitResources(
                type->resources(),
                effect.resources,
                resourceDetail)) {
            return declined("a declared function graph's resources cannot be encoded");
        }
        if (exitMangleOf(type) != info.declaredExitMangles[i]) {
            return declined("a declared function graph's exit type moved");
        }
        if (!compareEffects) {
            continue;
        }
        effect.signature = type->closed()->toString();
        effect.freelyArranged =
            effects().calleeIsFreelyArranged(const_cast<DraftGraphBuilder *>(graph));
        const camel::compile::cache::UnitGraphEffect &recorded = record.effects[i];
        if (recorded.localId != effect.localId ||
            recorded.freelyArranged != effect.freelyArranged || recorded.exitTypeChanged ||
            !recorded.exitType.empty() || recorded.signature != effect.signature ||
            recorded.resources != effect.resources) {
            const auto cut = [](const std::string &text) {
                return text.size() > 80 ? text.substr(0, 80) + "..." : text;
            };
            std::string detail = "graph " + std::to_string(i) + ":";
            if (recorded.localId != effect.localId) {
                detail += " localId " + std::to_string(recorded.localId) + "/" +
                          std::to_string(effect.localId);
            }
            if (recorded.freelyArranged != effect.freelyArranged) {
                detail += std::string(" freelyArranged ") +
                          (recorded.freelyArranged ? "true" : "false") + "/" +
                          (effect.freelyArranged ? "true" : "false");
            }
            if (recorded.exitTypeChanged) {
                detail += " exitTypeChanged true";
            }
            if (!recorded.exitType.empty()) {
                detail += " exitType '" + cut(recorded.exitType) + "'";
            }
            if (recorded.signature != effect.signature) {
                detail +=
                    " signature '" + cut(recorded.signature) + "'/'" + cut(effect.signature) + "'";
            }
            if (recorded.resources != effect.resources) {
                detail += " resources differ";
            }
            return declined(
                "the record's effect row of a declared graph is not the one this build states (" +
                detail + ")");
        }
    }
    if (!ambientPrelude) {
        camel::compile::cache::UnitInterface settled;
        std::string detail;
        if (!settledInterfaceFacts(
                unit,
                context_ != nullptr ? context_->moduleIdentity(*unit.module) : unit.module->name(),
                declared,
                settled,
                detail)) {
            return declined("the settled interface cannot be built: " + detail);
        }
        // A unit whose declared graphs the record carries no body for (the ambient prelude): the
        // settled interface holds the function facts of those graphs, read from the declared graphs
        // as the writer read them from the built ones.
        if (!declared.empty()) {
            const std::vector<compile_graph_ptr_t> declaredGraphs = declaredFunctionGraphsOf(unit);
            if (declaredGraphs.size() != declared.size()) {
                return declined("a declared function graph is not owned by the unit");
            }
            functionInterfaceFacts(
                unit,
                record.effects,
                declaredGraphs,
                info.declaredExitMangles,
                settled.declarations.rows,
                settled.declarations.inferred);
        }
        // A unit declared from its record states its templates in the record's declaration
        // surface: its generic rows may stand pending, so the tree has registered no template of
        // them yet, and the settled interface takes the record's templates -- the declarations
        // themselves are the record's.
        if (info.declaredFromCatalogue) {
            camel::compile::cache::UnitInterface declaredRecord;
            std::string decodeWhy;
            if (!camel::compile::cache::decodeUnitInterface(
                    record.declaredInterface,
                    declaredRecord,
                    decodeWhy)) {
                return declined("the record's declared interface does not read back: " + decodeWhy);
            }
            settled.templates = declaredRecord.templates;
        }
        const std::string settledFingerprint =
            camel::compile::cache::interfaceFingerprintOf(settled);
        if (settledFingerprint != record.interfaceFingerprint) {
            const auto cut = [](const std::string &text) {
                return text.size() > 110 ? text.substr(0, 110) + "..." : text;
            };
            std::string detail = "settled " + std::to_string(settled.entries.size()) +
                                 " entries, " + std::to_string(settled.templates.size()) +
                                 " templates, " + std::to_string(settled.declarations.rows.size()) +
                                 " rows, " + std::to_string(settled.declarations.inferred.size()) +
                                 " inferred, " + settledFingerprint + " vs record " +
                                 record.interfaceFingerprint;
            camel::compile::cache::UnitInterface declaredIface;
            std::string decodeWhy;
            if (camel::compile::cache::decodeUnitInterface(
                    record.declaredInterface,
                    declaredIface,
                    decodeWhy)) {
                const std::vector<std::string> declaredFacts = fingerprintFactsOf(
                    camel::compile::cache::interfaceFingerprintText(declaredIface));
                const std::vector<std::string> settledFacts =
                    fingerprintFactsOf(camel::compile::cache::interfaceFingerprintText(settled));
                const std::unordered_set<std::string> declaredSet(
                    declaredFacts.begin(),
                    declaredFacts.end());
                const std::unordered_set<std::string> settledSet(
                    settledFacts.begin(),
                    settledFacts.end());
                std::string onlySettled;
                std::string onlyDeclared;
                std::size_t shownSettled  = 0;
                std::size_t shownDeclared = 0;
                for (const std::string &fact : settledFacts) {
                    if (declaredSet.contains(fact)) {
                        continue;
                    }
                    if (shownSettled < 2) {
                        onlySettled += (onlySettled.empty() ? "" : " | ") + cut(fact);
                    }
                    ++shownSettled;
                }
                for (const std::string &fact : declaredFacts) {
                    if (settledSet.contains(fact)) {
                        continue;
                    }
                    if (shownDeclared < 2) {
                        onlyDeclared += (onlyDeclared.empty() ? "" : " | ") + cut(fact);
                    }
                    ++shownDeclared;
                }
                detail += "; declared " + std::to_string(declaredIface.entries.size()) +
                          " entries, " + std::to_string(declaredIface.templates.size()) +
                          " templates, " + std::to_string(declaredIface.declarations.rows.size()) +
                          " rows, " + std::to_string(declaredIface.declarations.inferred.size()) +
                          " inferred; only settled(" + std::to_string(shownSettled) +
                          "): " + (onlySettled.empty() ? "none" : onlySettled) +
                          "; only declared(" + std::to_string(shownDeclared) +
                          "): " + (onlyDeclared.empty() ? "none" : onlyDeclared);
            } else {
                detail += "; declared interface undecodable: " + decodeWhy;
            }
            return declined("the settled interface is not the record's (" + detail + ")");
        }
    }
    if (declared.empty() && reading.body.interfaceBytes.empty()) {
        return declined("the unit declares nothing and the record's body states no interface");
    }
    reading.declarations = "decls=" + std::to_string(info.declarationsParsed) + "/" +
                           std::to_string(info.declarationsTotal);
    if (ambientPrelude) {
        // The prelude's record is read for its declarations, and its rows hold all of them: the
        // declarations were rebuilt from the rows before the source was read, and the record's
        // body is the declaration stubs of the same declarations. Its fate is the hit the
        // declarations are, not a record with a body this build cannot take.
        reading.outcome = camel::compile::cache::UnitCacheOutcome::Hit;
        reading.detail  = "the unit's declarations are rebuilt from its record's catalogue rows";
    }
    camel::compile::cache::recordCacheReading(unit.module->name(), reading);
    if (!declared.empty() && !ambientPrelude) {
        // Declared graphs the program builds on demand. The ambient prelude is the unit whose
        // declarations are the whole of it: its functions are built where they are called, and
        // the interface the record names is the one the declarations alone settle to. It was
        // answered above when its declarations came from its catalogue rows. Any other unit with
        // declared graphs is left to its build: the record carries the graphs of a body this unit
        // did not build here, so nothing is taken and its record is written again.
        if (!preludeUnit) {
            return true;
        }
    }
    info.interfaceBytes         = reading.body.interfaceBytes;
    info.interfaceFingerprint   = record.interfaceFingerprint;
    info.interfaceReady         = true;
    info.graphShape             = true;
    info.hit                    = true;
    // Declarations taken on their own (a declaration-only record or the ambient prelude) bring
    // no warning from the record: the functions the record warned about are built from their
    // declarations when they are called, as the cold build builds them, and warn there.
    // The ambient prelude's body is never taken: its record's graphs are the declaration stubs
    // of the same declarations, and its functions are built from the declarations on demand.
    info.loaded                 = ambientPrelude || !declared.empty();
    info.effects                = record.effects;
    info.effectsReady           = true;
    info.arrangementFingerprint = arrangementFingerprintOf(info.effects);
    info.arrangementReady       = true;
    info.body                   = ambientPrelude ? camel::compile::cache::UnitBody{} : reading.body;
    return true;
}

bool Builder::readUnitFromTheCache(ModuleUnit &unit) {
    if (program_ == nullptr || unit.module == nullptr || !cacheReadEnabled_) {
        return false;
    }
    // A unit of declarations only whose record answered at its declaration was taken there: the
    // row is recorded and its body is the empty one, so nothing is asked a second time.
    if (const auto found = program_->cacheUnits_.find(&unit);
        found != program_->cacheUnits_.end() && found->second.hit) {
        return true;
    }
    camel::compile::cache::UnitCacheReading reading;
    const auto record = [&]() {
        camel::compile::cache::recordCacheReading(unit.module->name(), reading);
    };
    if (!camel::compile::cache::enabled()) {
        reading.outcome = camel::compile::cache::UnitCacheOutcome::Disabled;
        reading.detail  = "the switch is off";
        record();
        return false;
    }
    if (!cacheAppliesToThisBuilder()) {
        reading.outcome = camel::compile::cache::UnitCacheOutcome::NoFile;
        reading.detail  = "a program of its own is not read from or written to the cache";
        record();
        return false;
    }
    const bool isEntry = context_->mainModule() == unit.module;
    if (isEntry) {
        reading.outcome = camel::compile::cache::UnitCacheOutcome::NoFile;
        reading.detail  = "the entry module is not cached";
        record();
        return false;
    }
    if (unit.failed) {
        reading.outcome = camel::compile::cache::UnitCacheOutcome::NoFile;
        reading.detail  = "the unit is in error";
        record();
        return false;
    }
    // A unit that declares rules is read like any other: the record carries its rules by identity
    // (module key, name, operand count, operator head URIs), and the hit checks that identity
    // against the rules the declarations state. The declaration registered each rule's entry, with
    // its head, when the module was declared, in a hit as on a cold build, so the body's rule
    // values -- which name their rule by its module and the name that module declares -- resolve
    // it without a body being built. No rule table number is read from, or written to, the record.
    if (unit.module->path().empty()) {
        reading.outcome = camel::compile::cache::UnitCacheOutcome::NoFile;
        reading.detail  = "the unit has no source path to cache beside";
        record();
        return false;
    }
    std::string imports;
    if (!importsFingerprintOf(unit, imports)) {
        reading.outcome = camel::compile::cache::UnitCacheOutcome::NoFile;
        reading.detail  = "an imported unit's interface is not known yet";
        record();
        return false;
    }
    // The function rows a record leaves to their text are read before the record's body is
    // mapped: the body's declared graphs are one for each function the unit declares, in the
    // declaration order the record wrote the rows in, and the rows stand in the source's order.
    // A function read here is declared from its row's text, and the record's body replaces the
    // text's body when the record is taken; a record that misses builds the body from the text.
    {
        auto held = program_->pendingUnits_ == nullptr
                        ? nullptr
                        : static_cast<PendingUnits *>(program_->pendingUnits_.get());
        if (held != nullptr) {
            if (const auto found = held->units.find(unit.module.get());
                found != held->units.end()) {
                for (std::size_t r = 0; r < found->second.rows.size(); ++r) {
                    if (found->second.read[r]) {
                        continue;
                    }
                    const CatalogueRow &row = found->second.rows[r];
                    if (row.kind != "function" || row.namesList.empty()) {
                        continue;
                    }
                    ensurePending(*unit.module, row.namesList.front());
                }
            }
        }
    }
    auto &info                                          = program_->cacheUnits_[&unit];
    const std::vector<camel::runtime::GraphId> declared = declaredFunctionGraphs(unit);
    const std::vector<const DraftGraphBuilder *> owned  = ownedGraphs(unit);
    const std::uint32_t first = declared.empty() ? 0 : graphNumber(declared.front());
    // A unit that declares no function graph (a module of native declarations only, or a module
    // with no declarations at all) has no graphs to be in a stretch: the empty list is its own
    // shape, and its body carries no function graph either.
    bool contiguous = true;
    for (std::size_t i = 0; i < declared.size(); ++i) {
        contiguous = contiguous && graphNumber(declared[i]) == first + i;
    }
    // The unit's graphs at this point are its declared function graphs, in one stretch -- the
    // numbers the body's first segment is placed on -- and the graphs of the generic instances it
    // built so far: an instance a template's declaration or a guard answer asked for, whose graph
    // the program may not hold at all. The body carries the declared graphs and the instance graphs
    // the program holds, so the extra instance graphs are no obstacle to a hit: the shape is the
    // declared stretch and the unit's instances, whether or not a body carries each one.
    std::unordered_set<std::uint32_t> declaredNumbers;
    for (const camel::runtime::GraphId id : declared) {
        declaredNumbers.insert(graphNumber(id));
    }
    bool same                 = true;
    std::size_t declaredOwned = 0;
    for (const DraftGraphBuilder *graph : owned) {
        if (graph == nullptr) {
            same = false;
            break;
        }
        if (declaredNumbers.contains(graphNumber(graph->graphId()))) {
            ++declaredOwned;
            continue;
        }
        if (!program_->genericInstanceGraphs_.contains(const_cast<DraftGraphBuilder *>(graph))) {
            same = false;
            break;
        }
    }
    same = same && declaredOwned == declared.size();
    // The declared graphs in declaration order: the body's first segment and the record's effects
    // are the declared graphs only, one per graph, while the unit's instances are keyed by the
    // program's instance table.
    std::vector<const DraftGraphBuilder *> declaredDrafts;
    declaredDrafts.reserve(declared.size());
    for (const camel::runtime::GraphId id : declared) {
        const DraftGraphBuilder *match = nullptr;
        for (const DraftGraphBuilder *graph : owned) {
            if (graph != nullptr && graphNumber(graph->graphId()) == graphNumber(id)) {
                match = graph;
                break;
            }
        }
        declaredDrafts.push_back(match);
    }
    camel::compile::cache::UnitCacheKeys keys =
        camel::compile::cache::keysForUnit(unit.module->path());
    keys.importsFingerprint = imports;
    keys.graphFormatVersion = camel::compile::cache::graphFormatVersion();
    reading                 = camel::compile::cache::readUnitCache(keys, &unitCacheImages());
    info.keys               = keys;
    // An imports key that moved is one hash to the read; the rows it is written over name the
    // member that moved and which of its keys did, so the miss row states it.
    if (reading.recordPresent &&
        reading.outcome == camel::compile::cache::UnitCacheOutcome::KeyMismatch &&
        reading.detail == "an imported unit's interface moved") {
        if (const std::string drift = importsDriftDetail(unit, reading.record); !drift.empty()) {
            reading.detail += " (" + drift + ")";
        }
    } else if (
        reading.outcome == camel::compile::cache::UnitCacheOutcome::KeyMismatch &&
        reading.detail == "an imported unit's interface moved") {
        // A key mismatch answers before the record is decoded, so the closure rows are read from
        // the container without its imports key: the same read the declaration made.
        camel::compile::cache::UnitCacheKeys driftKeys = keys;
        driftKeys.importsFingerprint.clear();
        const camel::compile::cache::UnitCacheReading withRecord =
            camel::compile::cache::readUnitCacheBeforeImports(driftKeys, &unitCacheImages());
        if (withRecord.recordPresent) {
            if (const std::string drift = importsDriftDetail(unit, withRecord.record);
                !drift.empty()) {
                reading.detail += " (" + drift + ")";
            }
        }
    }
    // The rules a record lists are read before the record's rules are checked against the
    // module's: the check reads the module's rule heads, and a rule whose row the record leaves to
    // its text states its head only when the row is read. The rule's family of rows is read with
    // it, so the rule stands declared with its sides and its condition as the record describes it.
    if (reading.recordPresent) {
        for (const auto &rule : reading.record.rules) {
            if (!rule.name.empty()) {
                ensurePending(*unit.module, rule.name);
            }
        }
    }
    bool accepted           = reading.outcome == camel::compile::cache::UnitCacheOutcome::Hit;
    std::string why;
    // The record's own facts were decoded when the record was read in (`recordDecode`), and the
    // declaration read took that decode: a record whose facts do not read back is no record this
    // read takes either. The miss names the reason; the unit is compiled from its source and the
    // writer replaces the entry.
    if (reading.recordPresent) {
        const ProgramState::DecodedRecord &decoded = recordDecode(*unit.module, reading);
        if (!decoded.problem.empty()) {
            accepted        = false;
            reading.outcome = camel::compile::cache::UnitCacheOutcome::BadRecord;
            reading.detail  = "the record does not read back: " + decoded.problem;
            if (!decoded.reported) {
                decoded.reported = true;
                noteCacheMiss("read", "badrecord");
                noteCacheDecline(*unit.module, "badrecord");
                CAMEL_LOG_INFO_S(
                    "Module",
                    "Module '{}' is not declared from its record: the record does not read back: "
                    "{}.",
                    unit.module->name(),
                    decoded.problem);
            }
        }
    }
    // The body's declared graphs are segment 0 and the graphs of the unit's generic instances are
    // segment 1. Only the declared graphs are the unit's declarations, and the record's verdict
    // judged the segments against the function rows it states; the program's own declared graphs
    // are the rows' declarations, and the body must hold one for each of them.
    std::size_t bodyDeclared = 0;
    for (const auto &graph : reading.body.graphs) {
        if (graph.segment == 0) {
            ++bodyDeclared;
        }
    }
    // The capture names each body graph recorded, filled by the trial load: a hit needs them to
    // restore the values its callers hand the cached function graphs.
    std::vector<std::vector<std::string>> bodyCaptures;
    if (accepted) {
        if (!reading.recordPresent || !reading.bodyPresent) {
            why = "the container carries no record and body";
        } else if (reading.body.unit != context_->moduleIdentity(*unit.module)) {
            why = "the body names unit '" + reading.body.unit + "'";
        } else if (bodyDeclared != declared.size()) {
            why = "the body holds " + std::to_string(bodyDeclared) +
                  " declared graph(s) and the unit declares " + std::to_string(declared.size());
        } else if (
            const std::string ruleWhy = ruleRecordDetail(unit, reading.record); !ruleWhy.empty()) {
            // The rules the record carries, read against the rules the module declares in this
            // program: a record whose rule identity is not this module's is a miss, so a hit never
            // runs a body under rule numbers that belong to other rules. Nothing has been moved or
            // marked yet, and the source build repeats the declaration and files the rules again.
            why = "the record's rules are not the rules the module declares: " + ruleWhy;
        } else if (!info.declaredReady) {
            why = info.declaredDetail;
        } else if (!same || !contiguous) {
            why = "the unit's owned graphs are not its declared function graphs in one stretch and "
                  "its generic instances";
        } else if (reading.record.declaredInterfaceFingerprint.empty()) {
            why = "the record names no interface its declarations had";
        } else if (
            reading.record.declaredInterfaceFingerprint != info.declaredInterfaceFingerprint) {
            why = "the cached declaration interface is not the interface this source declares";
        } else if (context_->sourceContext() == nullptr) {
            why = "the cached body's source origins need the program's source context";
        } else {
            {
                // The body is tried into the context's reserved program with the same loader
                // the hit will later use, at the numbers the unit's declarations already
                // have. A body that cannot be loaded is not a hit: the unit compiles from
                // source and the writer replaces the entry. The trial targets the reserved
                // program (empty, with no root yet), resolves callees within the unit and uses
                // stand-in origin ids; the target program's own link checks and the
                // materialized origins remain the load's to make.
                const camel::runtime::GraphId unitRoot = programAssembly().root != nullptr
                                                             ? programAssembly().root->graphId()
                                                             : camel::runtime::kInvalidGraphId;
                std::string preflightWhy;
                // A body with no graph has nothing to try into the program: it is the body a
                // unit of declarations only records, and the unit's graphs are its declarations
                // themselves.
                const bool trialAccepted =
                    reading.body.graphs.empty() ||
                    (camel::runtime::isValid(unitRoot) && trialLoadCachedBody(
                                                              reading.body,
                                                              declared.front(),
                                                              unitRoot,
                                                              bodyCaptures,
                                                              preflightWhy));
                if (!trialAccepted) {
                    if (preflightWhy.empty()) {
                        preflightWhy = "the program has no root graph for the cached body";
                    }
                    why = preflightWhy;
                    // A default run prints nothing extra: the warning threshold is fatal
                    // unless the command asks for warnings (-v). The `--time-phases` cache
                    // row carries the same detail.
                    CAMEL_LOG_WARN_S(
                        "Module",
                        "Module '{}' cache entry cannot be loaded ({}); compiling from "
                        "source.",
                        unit.module->name(),
                        preflightWhy);
                }
                if (why.empty()) {
                    // A cached function graph's captures are the values its callers pass it as
                    // With inputs. The hit builds those values from their declarations, so every
                    // name the body recorded must name a top-level value this program has: one
                    // whose declaration can be built. The body names each by the value's
                    // declaration identity; a report shows the module by its name, the way a
                    // program writes it, and keeps the identity when no unit is that module.
                    const auto shownCapture = [this](const std::string &name) -> std::string {
                        const auto separator = name.rfind("::");
                        if (separator == std::string::npos) {
                            return name;
                        }
                        const std::string identity = name.substr(0, separator);
                        for (const ModuleUnit *unit : program_->unitOrder_) {
                            if (unit != nullptr && unit->module != nullptr &&
                                camel::core::type::moduleIdentityText(unit->module.get()) ==
                                    identity) {
                                return unit->module->name() + "::" + name.substr(separator + 2);
                            }
                        }
                        return name;
                    };
                    // A body's capture names a top-level value by its declaration identity: when
                    // the value is a row its unit's record leaves to its text, the capture is the
                    // lookup that reads the row, as a lookup of the value's name would be.
                    const auto readCapturedRow = [this, &unit](const std::string &name) {
                        std::string moduleIdentity;
                        std::string valueName = name;
                        if (const auto separator = name.rfind("::");
                            separator != std::string::npos) {
                            moduleIdentity = name.substr(0, separator);
                            valueName      = name.substr(separator + 2);
                        }
                        const ModuleUnit *owner = &unit;
                        if (!moduleIdentity.empty()) {
                            owner = nullptr;
                            for (const ModuleUnit *candidate : program_->unitOrder_) {
                                if (candidate != nullptr && candidate->module != nullptr &&
                                    camel::core::type::moduleIdentityText(
                                        candidate->module.get()) == moduleIdentity) {
                                    owner = candidate;
                                    break;
                                }
                            }
                        }
                        if (owner != nullptr && owner->module != nullptr) {
                            ensurePending(*owner->module, valueName);
                        }
                    };
                    for (std::size_t i = 0; why.empty() && i < bodyCaptures.size(); ++i) {
                        for (const std::string &name : bodyCaptures[i]) {
                            TopLevelDeclaration *declaration = nullptr;
                            std::string detail;
                            readCapturedRow(name);
                            if (!cachedCaptureValue(unit, name, declaration, detail)) {
                                why =
                                    "the body captures '" + shownCapture(name) + "', and " + detail;
                                break;
                            }
                        }
                    }
                }
                if (why.empty()) {
                    std::vector<camel::compile::cache::UnitBodyOriginSource> originSources;
                    std::string originWhy;
                    if (!camel::compile::cache::resolveUnitBodyOriginSources(
                            reading.body,
                            [this](
                                std::string_view identity,
                                std::string &path,
                                std::string &content,
                                std::string &detail) {
                                return cachedOriginSource(identity, path, content, detail);
                            },
                            originSources,
                            originWhy) ||
                        !camel::compile::cache::preflightUnitBodyOrigins(
                            reading.body,
                            originSources,
                            originWhy)) {
                        why = "the cached body's source origins cannot be restored in this "
                              "program: " +
                              originWhy;
                    }
                }
                std::vector<PreparedGraphEffect> prepared;
                if (why.empty() && !prepareCachedGraphEffects(
                                       reading.record,
                                       declaredDrafts,
                                       prepared,
                                       why)) {
                    // `why` names what refused the record.
                }
                if (why.empty()) {
                    for (PreparedGraphEffect &effect : prepared) {
                        effect.graph->setResources(effect.resources);
                        if (effect.setExit) {
                            effect.graph->setExitType(effect.exitType);
                        }
                        // The hit's bodies will not build the declarations they came from, so the
                        // caller's question about a freely arranged callee is answered from the
                        // record before any caller body is built.
                        effects().freelyArrangedGraphs_[effect.graph] = effect.freelyArranged;
                        // Likewise where the callee's result comes from and what it allocates:
                        // its body is not here yet, and a caller reading its result as fresh
                        // would drop a write through it.
                        effects().bodyFactsGraphs_[effect.graph] = effect.bodyFacts;
                    }
                }
            }
        }
        // A recorded warning is the document its compile wrote for the diagnostic (see
        // `warningsToReplay`). One this build cannot read is a field the reading cannot take,
        // like any other; the unit then compiles from its source.
        std::vector<camel::core::error::Diagnostic> replayedWarnings;
        if (why.empty()) {
            for (const std::string &document : reading.record.warnings) {
                camel::core::error::Diagnostic warning;
                if (!camel::compile::cache::decodeWarningDocument(document, warning)) {
                    why = "a recorded warning is not a document this build can replay";
                    break;
                }
                replayedWarnings.push_back(std::move(warning));
            }
        }
        if (why.empty()) {
            info.interfaceBytes       = reading.body.interfaceBytes;
            info.interfaceFingerprint = reading.record.interfaceFingerprint;
            info.interfaceReady       = true;
            info.graphShape           = true;
            info.hit                  = true;
            info.effects                = reading.record.effects;
            info.effectsReady           = true;
            // A cached graph's direct calls name their callees by environment key; the callee
            // graphs of the body keep their captures as capture ports, the one shape a call passes
            // values to and a function value binds, so a callee built from source already has the
            // shape the body's calls read.
            info.body                 = std::move(reading.body);
            info.arrangementFingerprint = arrangementFingerprintOf(info.effects);
            info.arrangementReady       = true;
            // A hit says what the compile that filled the cache said: the warnings the record
            // carries go back into the unit's diagnostics as the diagnostics they were, so the
            // warning policy and the report format of this run apply to them exactly as they do
            // to a unit compiled from its source. This is the only place a record's warnings are
            // replayed: a unit whose declarations are taken on their own builds the bodies it
            // warns about from those declarations, and warns when it builds them.
            if (unit.diags != nullptr) {
                for (camel::core::error::Diagnostic &warning : replayedWarnings) {
                    unit.diags->add(std::move(warning));
                }
            }
            // The unit's function graphs are in the body, not in the draft: a caller that names one
            // must not build its body from the source tree when it reaches for a function node.
            // The declaration graph is a placeholder the encode may meet only where the body is
            // loaded later, at the declaration's number, so each one is marked with the unit
            // whose hit left it unbuilt: the encode refuses to write one of its own from it.
            const std::string unitKey = context_->moduleIdentity(*unit.module);
            for (auto &declaration : unit.declarations) {
                if (declaration != nullptr && declaration->graph != nullptr) {
                    declaration->state = BuildState::Built;
                    declaration->graph->markCachedPlaceholder(unitKey);
                }
            }
            // The capture names the body recorded for each function graph are the top-level
            // values its callers hand it as With inputs. They are kept by graph before any value
            // is built, so a value's initializer that calls a cached function of this unit links
            // its captures; a graph whose body a caller already built from source keeps the
            // captures that build recorded.
            for (std::size_t i = 0; i < declaredDrafts.size() && i < bodyCaptures.size(); ++i) {
                if (bodyCaptures[i].empty() || declaredDrafts[i] == nullptr) {
                    continue;
                }
                DraftGraphBuilder *const graph = const_cast<DraftGraphBuilder *>(declaredDrafts[i]);
                // A cached function graph keeps its captures as capture ports (the one shape a
                // body carries, checked by the trial load): the placeholder the hit left stands
                // for such a graph. A direct call passes the capture values as trailing context
                // arguments after the declared `with` ones, and a function value is their BIND.
                if (capturedValues_[graph].empty()) {
                    program_->cachedCaptureNames_[graph] = bodyCaptures[i];
                }
            }
            // The body carries the function graphs, not the unit's top-level values: the values
            // are built from their declarations, so the nodes a cached function's captures and
            // another unit's reads name exist before the program is encoded. Their function
            // bodies stay in the body.
            buildTopLevelValues(unit);
            if (unit.diags != nullptr && unit.diags->hasErrors()) {
                unit.failed = true;
            }
            // The values this unit's own captures name are in the program now; a graph whose
            // captures are still pending one this module's values do not name is restored when a
            // caller first reaches for it.
            for (std::size_t i = 0; i < declaredDrafts.size() && i < bodyCaptures.size(); ++i) {
                if (!bodyCaptures[i].empty() && declaredDrafts[i] != nullptr) {
                    restoreCachedCaptures(const_cast<DraftGraphBuilder *>(declaredDrafts[i]));
                }
            }
            // The rules the unit's module declared were read with its declarations, and a body
            // taken from the cache skipped the build that files them: the index is rebuilt here so
            // a hit asks the same table a cold build asks.
            fileRulesOfCachedUnit(unit);
            reading.outcome      = camel::compile::cache::UnitCacheOutcome::Hit;
            reading.detail       = "the unit's function graphs are taken from its body";
            reading.declarations = "decls=" + std::to_string(info.declarationsParsed) + "/" +
                                   std::to_string(info.declarationsTotal);
            record();
            return true;
        }
        reading.outcome = camel::compile::cache::UnitCacheOutcome::KeyMismatch;
        reading.detail  = "the cached body cannot be loaded: " + why;
    }
    record();
    return false;
}

void Builder::finishUnitCache(ModuleUnit &unit) {
    if (program_ == nullptr || unit.module == nullptr) {
        return;
    }
    auto &info = program_->cacheUnits_[&unit];
    if (info.hit) {
        return;
    }
    // The entry module's record is never written: no later program compiles it from the cache, and
    // no unit's import key names it. Its record is not built here either.
    if (context_ == nullptr || context_->mainModule() == unit.module) {
        return;
    }
    const std::vector<camel::runtime::GraphId> declared = declaredFunctionGraphs(unit);
    // The arrangement fact each declared function's body gives its callers is known here, even
    // when the unit itself is not one the cache can carry: its bodies have all been built by now.
    const std::vector<compile_graph_ptr_t> declaredGraphs = declaredFunctionGraphsOf(unit);
    std::vector<camel::compile::cache::UnitGraphEffect> arrangementFacts;
    arrangementFacts.reserve(declaredGraphs.size());
    for (std::size_t i = 0; i < declaredGraphs.size(); ++i) {
        camel::compile::cache::UnitGraphEffect fact;
        fact.localId        = static_cast<std::uint32_t>(i);
        fact.freelyArranged = effects().calleeIsFreelyArranged(declaredGraphs[i].get());
        arrangementFacts.push_back(std::move(fact));
    }
    info.arrangementFingerprint = arrangementFingerprintOf(arrangementFacts);
    info.arrangementReady       = true;
    camel::compile::cache::UnitInterface iface;
    std::string detail;
    if (settledInterfaceFacts(
            unit,
            context_->moduleIdentity(*unit.module),
            declared,
            iface,
            detail)) {
        const camel::compile::cache::UnitInterfaceEncoding encoded =
            camel::compile::cache::encodeUnitInterface(iface);
        if (encoded.encoded) {
            info.interfaceBytes       = encoded.bytes;
            info.interfaceFingerprint = camel::compile::cache::interfaceFingerprintOf(iface);
            info.interfaceReady       = true;
        } else {
            info.interfaceDetail = "the interface cannot be encoded: " + encoded.detail;
        }
    } else {
        info.interfaceDetail = "the interface cannot be built: " + detail;
    }
    const std::vector<const DraftGraphBuilder *> owned = ownedGraphs(unit);
    // A body carries the unit's declared function graphs and the graphs of the generic instances
    // the unit built; an owned graph of the one kind or the other is a graph a body can carry, and
    // an owned graph of neither is not.
    bool shaped = true;
    {
        std::unordered_set<std::uint32_t> declaredNumbers;
        for (const auto id : declared) {
            declaredNumbers.insert(graphNumber(id));
        }
        for (const DraftGraphBuilder *graph : owned) {
            if (graph == nullptr) {
                shaped = false;
                break;
            }
            if (declaredNumbers.contains(graphNumber(graph->graphId()))) {
                continue;
            }
            if (!program_->genericInstanceGraphs_.contains(
                    const_cast<DraftGraphBuilder *>(graph))) {
                shaped = false;
                break;
            }
        }
        for (const auto id : declared) {
            const bool isOwned =
                std::any_of(owned.begin(), owned.end(), [&](const DraftGraphBuilder *graph) {
                    return graph != nullptr && graphNumber(graph->graphId()) == graphNumber(id);
                });
            if (!isOwned) {
                shaped = false;
                break;
            }
        }
    }
    const std::uint32_t first = declared.empty() ? 0 : graphNumber(declared.front());
    bool contiguous           = true;
    for (std::size_t i = 0; i < declared.size(); ++i) {
        contiguous = contiguous && graphNumber(declared[i]) == first + i;
    }
    info.graphShape   = shaped && contiguous;
    info.effectsReady = false;
    info.effects.clear();
    if (!info.interfaceReady || !info.declaredReady || !info.graphShape ||
        info.declaredExitMangles.size() != declared.size()) {
        if (!info.interfaceReady) {
            info.effectsDetail = "its interface cannot be built from its exports";
        } else if (!info.declaredReady) {
            info.effectsDetail = info.declaredDetail.empty()
                                     ? "an imported unit's interface is not known yet"
                                     : info.declaredDetail;
        } else if (!info.graphShape) {
            const auto listOf = [](const auto &ids) -> std::string {
                std::string text;
                for (const auto id : ids) {
                    if (!text.empty()) {
                        text += ", ";
                    }
                    text += std::to_string(graphNumber(id));
                }
                return "[" + text + "]";
            };
            std::vector<camel::runtime::GraphId> ownedIds;
            ownedIds.reserve(owned.size());
            for (const DraftGraphBuilder *graph : owned) {
                if (graph != nullptr) {
                    ownedIds.push_back(graph->graphId());
                }
            }
            info.effectsDetail = "its graphs are not its declared function graphs and its generic "
                                 "instances in one stretch (it owns " +
                                 listOf(ownedIds) + ", its declarations name " + listOf(declared) +
                                 ")";
        } else {
            info.effectsDetail =
                "it does not declare an exit type for each of its declared function graphs";
        }
        return;
    }
    // Which declared graphs this program built a body for: a declaration-only record (the unit was
    // declared and never built here) stands for graphs without bodies, and its facts state unknown
    // rather than claim the facts of a body another program would build. Such a record is read for
    // the declarations it carries and is not a hit whose functions are taken as bodies.
    std::unordered_set<std::uint32_t> builtDeclaredNumbers;
    for (const auto &declaration : unit.declarations) {
        if (declaration != nullptr && declaration->graph != nullptr &&
            declaration->state == BuildState::Built &&
            camel::runtime::isValid(declaration->graph->graphId())) {
            builtDeclaredNumbers.insert(graphNumber(declaration->graph->graphId()));
        }
    }
    std::vector<camel::compile::cache::UnitGraphEffect> effects;
    effects.reserve(declared.size());
    for (std::size_t i = 0; i < declared.size(); ++i) {
        const DraftGraphBuilder *const bodyGraph    = declaredGraphs[i].get();
        const camel::core::type::FunctionType *type = bodyGraph->funcType();
        if (type == nullptr) {
            info.effectsDetail = "graph " + std::to_string(i) + " has no function type";
            return;
        }
        camel::compile::cache::UnitGraphEffect effect;
        effect.localId = static_cast<std::uint32_t>(i);
        std::string resourceDetail;
        if (!camel::compile::cache::encodeUnitResources(
                type->resources(),
                effect.resources,
                resourceDetail)) {
            info.effectsDetail = "graph " + std::to_string(i) +
                                 " publishes resources that cannot be recorded: " + resourceDetail;
            return;
        }
        const std::string postExit = exitMangleOf(type);
        const std::string preExit  = info.declaredExitMangles[i];
        if (postExit != preExit) {
            if (postExit.empty()) {
                info.effectsDetail = "graph " + std::to_string(i) +
                                     " had an exit type its declaration gave it and its body "
                                     "has none";
                return;
            }
            effect.exitTypeChanged = true;
            effect.exitType        = postExit;
        }
        effect.signature = type->closed()->toString();
        effect.freelyArranged =
            this->effects().calleeIsFreelyArranged(const_cast<DraftGraphBuilder *>(bodyGraph));
        // The facts of the body a declaration does not carry: where its return value comes from
        // and what it allocates (docs/design/evaluation/resources.cn.md 6), and whether it reaches
        // an atomic region. The body's footprint and the one reach walk are their source; a caller
        // that reaches this graph while a hit leaves the body unbuilt reads them from the record.
        // A declared graph this program never built has no body to measure -- a declaration-only
        // record -- and states unknown, never fresh: the facts of the body another program would
        // build are not this program's to claim. A record whose bodies are carried must name every
        // one of them: the hit refuses a record that does not (`prepareCachedGraphEffects`), so a
        // body-less graph a caller meets is either a hit's recorded fact or a native function.
        std::string factDetail;
        runtime::GraphFootprint bodyFootprint;
        const bool bodyBuilt = builtDeclaredNumbers.contains(graphNumber(bodyGraph->graphId()));
        if (bodyBuilt) {
            bodyFootprint = runtime::footprintOf(this->resourceOwner(), bodyGraph->view());
        } else {
            bodyFootprint.result =
                camel::core::sem::ResultAlias{.kind = camel::core::sem::ResultAlias::Kind::Unknown};
            bodyFootprint.allocates =
                camel::core::sem::Resource{.cls = camel::core::sem::ResourceClass::Unknown};
        }
        effect.reachesAtomic = this->effects().graphReachesAtomic(declaredGraphs[i]);
        if (!camel::compile::cache::encodeUnitGraphResult(
                bodyFootprint.result,
                effect.result,
                factDetail)) {
            info.effectsDetail = "graph " + std::to_string(i) +
                                 " has a result that cannot be recorded: " + factDetail;
            return;
        }
        if (!camel::compile::cache::encodeUnitGraphAllocates(
                bodyFootprint.allocates,
                effect.allocates,
                factDetail)) {
            info.effectsDetail = "graph " + std::to_string(i) +
                                 " allocates a resource that cannot be recorded: " + factDetail;
            return;
        }
        effects.push_back(std::move(effect));
    }
    for (const camel::compile::cache::UnitInterfaceEntry &entry : iface.entries) {
        if (entry.localId >= effects.size()) {
            info.effectsDetail = "its interface names graph " + std::to_string(entry.localId) +
                                 ", which its bodies do not record";
            return;
        }
        if (effects[entry.localId].signature != entry.signature) {
            info.effectsDetail = "graph " + std::to_string(entry.localId) + " is exported as '" +
                                 entry.signature + "' and its body closed it as '" +
                                 effects[entry.localId].signature + "'";
            return;
        }
    }
    info.effects      = std::move(effects);
    info.effectsReady = true;
    info.effectsDetail.clear();
    // The arrangement fingerprint is taken over the facts the record carries, which include where
    // each result comes from and what it allocates: the reader derives it from the record's
    // effects (`arrangementFingerprintOf(record.effects)`), so the writer derives it from the same
    // facts. The declaration-only `arrangementFacts` above answers a unit whose effects cannot be
    // taken, which is a unit no record is written for.
    info.arrangementFingerprint = arrangementFingerprintOf(info.effects);
    // The facts the bodies settled to are part of the interface now that the effect summary is
    // known; the interface bytes and the fingerprint are taken again over them.
    if (info.interfaceReady && declaredGraphs.size() == info.effects.size()) {
        functionInterfaceFacts(
            unit,
            info.effects,
            declaredGraphs,
            info.declaredExitMangles,
            iface.declarations.rows,
            iface.declarations.inferred);
        const camel::compile::cache::UnitInterfaceEncoding encoded =
            camel::compile::cache::encodeUnitInterface(iface);
        if (encoded.encoded) {
            info.interfaceBytes       = encoded.bytes;
            info.interfaceFingerprint = camel::compile::cache::interfaceFingerprintOf(iface);
        }
    }
}

bool Builder::cachedCaptureValue(
    const ModuleUnit &capturing, const std::string &name, TopLevelDeclaration *&declaration,
    std::string &detail) const {
    declaration = nullptr;
    std::string moduleIdentity;
    std::string valueName = name;
    // A cached body names a capture of a top-level value by the value's declaration identity
    // (`moduleIdentity::value`, `declarationIdentityText`), the identity the unit and its named
    // types use; a name without one names a value of the capturing module.
    if (const auto separator = name.rfind("::"); separator != std::string::npos) {
        moduleIdentity = name.substr(0, separator);
        valueName      = name.substr(separator + 2);
    }
    const ModuleUnit *owner = &capturing;
    if (!moduleIdentity.empty()) {
        owner = nullptr;
        for (const ModuleUnit *unit : program_->unitOrder_) {
            if (unit != nullptr && unit->module != nullptr &&
                camel::core::type::moduleIdentityText(unit->module.get()) == moduleIdentity) {
                owner = unit;
                break;
            }
        }
        if (owner == nullptr) {
            detail = "no unit of this program is the module '" + moduleIdentity + "'";
            return false;
        }
    }
    if (owner == nullptr || owner->module == nullptr) {
        detail = "the capturing unit has no module";
        return false;
    }
    const auto value = owner->values.find(valueName);
    if (value == owner->values.end() || value->second == nullptr) {
        detail = "module '" + owner->module->name() + "' declares no top-level value '" +
                 valueName + "'";
        return false;
    }
    declaration = value->second;
    return true;
}

void Builder::restoreCachedCaptures(DraftGraphBuilder *callee) {
    if (program_ == nullptr || callee == nullptr) {
        return;
    }
    const auto pending = program_->cachedCaptureNames_.find(callee);
    if (pending == program_->cachedCaptureNames_.end()) {
        return;
    }
    std::vector<std::string> names = std::move(pending->second);
    program_->cachedCaptureNames_.erase(pending);
    // A declared function graph's unit is the unit of its declaration; the value a name names is
    // built in the value's own module. The body names each capture by the value's declaration
    // identity; the entry this makes carries the shown name the way a build from source names it
    // (`captureNameOf`: the value's own name in the capturing module, `module::name` otherwise), so
    // a port the callers make for the capture is named as a cold build names it.
    const auto function = program_->topLevelFunctions_.find(callee);
    if (function == program_->topLevelFunctions_.end() || function->second == nullptr ||
        function->second->unit == nullptr) {
        return;
    }
    const ModuleUnit &capturing          = *function->second->unit;
    std::vector<CapturedValue> &captured = capturedValues_[callee];
    for (const std::string &name : names) {
        TopLevelDeclaration *declaration = nullptr;
        std::string detail;
        if (!cachedCaptureValue(capturing, name, declaration, detail)) {
            continue; // a name the hit accepted cannot be missing here
        }
        buildTopLevelValue(*declaration);
        std::string valueName = name;
        if (const auto separator = name.rfind("::"); separator != std::string::npos) {
            valueName = name.substr(separator + 2);
        }
        auto node = declaration->unit != nullptr && declaration->unit->nodeScope != nullptr
                        ? declaration->unit->nodeScope->get(valueName, false)
                        : std::nullopt;
        if (!node.has_value()) {
            continue;
        }
        node                    = canonicalTopNode(*node);
        const std::string shown = declaration->unit != nullptr &&
                                          declaration->unit->module != nullptr &&
                                          declaration->unit != &capturing
                                      ? declaration->unit->module->name() + "::" + valueName
                                      : valueName;
        captured.push_back({*node, nullptr, shown});
    }
}

bool Builder::loadUnitBodies(
    UnitBodiesLoad &load, const ProgramAssembly &assembly, std::string &why,
    std::string *failedUnit) {
    camel::runtime::Program &program = *load.program;
    const bool entry                 = load.numbering == UnitBodyNumbering::Shared;
    const auto failUnit              = [&](std::string unitName, std::string whyText) -> bool {
        why = std::move(whyText);
        if (failedUnit != nullptr) {
            *failedUnit = std::move(unitName);
        }
        return false;
    };
    if (program_ == nullptr) {
        return failUnit({}, "the program has no compiler state");
    }
    if (!entry && load.roots == nullptr) {
        return failUnit({}, "a program of its own names no roots to load from");
    }
    if (entry && (!cacheAppliesToThisBuilder() || program.root() == nullptr)) {
        return true;
    }
    // While a body is linked the fill reads the program through the compiler state; the entry
    // program is the runtime's only when its caller hands it over, so the state forgets it when
    // this load returns or refuses.
    struct RuntimeProgramScope {
        ProgramState *state = nullptr;
        ~RuntimeProgramScope() {
            if (state != nullptr) {
                state->runtimeProgram_ = nullptr;
            }
        }
    } runtimeProgramScope;
    if (entry) {
        program_->runtimeProgram_ = &program;
        runtimeProgramScope.state = program_;
    }
    // The units whose bodies this load takes: the entry program takes every unit whose record
    // holds a hit body the program does not hold yet, in the program's order; a program of its own
    // takes the units of the hit bodies its roots reach, and the units those bodies call, until
    // no new unit appears. A unit serves the callees its whole body names, so its graphs are all
    // loaded, while a unit no root reaches and no body calls is not.
    std::vector<const ModuleUnit *> units;
    std::unordered_map<const ModuleUnit *, const camel::compile::cache::UnitBody *> bodies;
    std::vector<const camel::compile::cache::UnitBody *> bodiesInOrder;
    std::unordered_map<const ModuleUnit *, std::vector<const DraftGraphBuilder *>> placeholders;
    if (entry) {
        for (ModuleUnit *unit : programUnits(assembly)) {
            if (unit == nullptr || unit->module == nullptr) {
                continue;
            }
            auto found = program_->cacheUnits_.find(unit);
            if (found == program_->cacheUnits_.end() || !found->second.hit ||
                found->second.loaded) {
                continue;
            }
            units.push_back(unit);
            bodies[unit] = &found->second.body;
            bodiesInOrder.push_back(&found->second.body);
        }
    } else {
        const std::vector<compile_graph_ptr_t> &roots = *load.roots;
        // The reachable compile graphs, in the order the roots' closures meet them: the placeholder
        // declaration graphs among them are the hits whose bodies this program needs.
        std::vector<compile_graph_ptr_t> reachable;
        std::unordered_set<const DraftGraphBuilder *> seen;
        for (const compile_graph_ptr_t &root : roots) {
            if (root == nullptr) {
                continue;
            }
            camel::compile::gir::forEachReachableGraph(root, [&](const compile_graph_ptr_t &graph) {
                if (graph != nullptr && seen.insert(graph.get()).second) {
                    reachable.push_back(graph);
                }
            });
        }
        std::unordered_map<std::string, const ModuleUnit *> byName;
        for (const ModuleUnit *candidate : program_->unitOrder_) {
            if (candidate != nullptr && candidate->module != nullptr) {
                // An environment-table key, an external callee and the placement of a hit unit's
                // declaration graph all name a unit by its module identity, which is what an
                // environment table carries as its key; a module name is not a unit key.
                byName.emplace(context_->moduleIdentity(*candidate->module), candidate);
            }
        }
        const auto unitFor = [&](const std::string &name) -> const ModuleUnit * {
            const auto found = byName.find(name);
            return found == byName.end() ? nullptr : found->second;
        };
        const auto addUnit = [&](const ModuleUnit *unit) -> bool {
            if (bodies.find(unit) != bodies.end()) {
                return true;
            }
            const auto found = program_->cacheUnits_.find(unit);
            if (found == program_->cacheUnits_.end() || !found->second.hit) {
                return failUnit(
                    unit->module->name(),
                    std::format("the unit '{}' has no cached body to load", unit->module->name()));
            }
            units.push_back(unit);
            bodies[unit] = &found->second.body;
            bodiesInOrder.push_back(&found->second.body);
            return true;
        };
        for (const compile_graph_ptr_t &graph : reachable) {
            if (graph == nullptr || !graph->isCachedPlaceholder()) {
                continue;
            }
            const ModuleUnit *unit = unitFor(graph->cachedPlaceholderUnit());
            if (unit == nullptr) {
                return failUnit(
                    graph->cachedPlaceholderUnit(),
                    std::format(
                        "the unit '{}' a program of its own reaches is not in the program",
                        graph->cachedPlaceholderUnit()));
            }
            if (!addUnit(unit)) {
                return false;
            }
            placeholders[unit].push_back(graph.get());
        }
        const std::unordered_map<std::string, DraftGraphBuilder *> namedGraphs =
            environmentGraphsByKey(false, assembly);
        for (std::size_t i = 0; i < bodiesInOrder.size(); ++i) {
            std::vector<BodyFlatGraph> bodyGraphs;
            flattenUnitBodyGraphs(*bodiesInOrder[i], bodyGraphs);
            for (const BodyFlatGraph &row : bodyGraphs) {
                for (const auto &callee : row.graph->callees) {
                    if (!callee.name.empty()) {
                        // A by-name callee names no unit: the key is the environment-table key its
                        // graph's table holds, and the compile-time rows name the unit whose graph
                        // the key finds. That unit's body is loaded with the rest when the cache
                        // holds one, so the name resolves to a graph this program holds at the same
                        // number. A unit the cache holds no body for (a source-built unit, the
                        // ambient prelude whose declarations are built here rather than read from a
                        // body) adds nothing to load: the encode builds the graph the name points
                        // at, and the name resolves to it through the encode's numbers, or the fill
                        // after the encode refuses it naming the key.
                        const auto graph = namedGraphs.find(callee.name);
                        if (graph == namedGraphs.end() || graph->second == nullptr) {
                            continue;
                        }
                        const DraftGraphBuilder *const target = graph->second;
                        const ModuleUnit *calleeUnit =
                            target->isCachedPlaceholder() ? unitFor(target->cachedPlaceholderUnit())
                                                          : nullptr;
                        if (calleeUnit == nullptr) {
                            continue;
                        }
                        const auto cached   = program_->cacheUnits_.find(calleeUnit);
                        const bool loadable = cached != program_->cacheUnits_.end() &&
                                              cached->second.hit &&
                                              !cached->second.body.graphs.empty();
                        if (loadable && !addUnit(calleeUnit)) {
                            return false;
                        }
                        continue;
                    }
                    if (!callee.external) {
                        continue;
                    }
                    const ModuleUnit *calleeUnit = unitFor(callee.moduleKey);
                    if (calleeUnit == nullptr) {
                        return failUnit(
                            callee.moduleKey,
                            std::format(
                                "the unit '{}' a cached body calls is not in the program",
                                callee.moduleKey));
                    }
                    if (!addUnit(calleeUnit)) {
                        return false;
                    }
                }
            }
        }
    }
    if (!entry) {
        if (load.namedTargets != nullptr) {
            *load.namedTargets = namedFunctionTargetsOf(bodiesInOrder, assembly);
        }
        if (units.empty()) {
            return true;
        }
    }
    // The numbers a unit's body takes in this program: its declared graphs from the base of one
    // stretch (the numbers the unit's declarations hold), its instance graphs at the numbers
    // placed for them, and its nested graphs past those. The entry program settles them one unit
    // at a time, because placing an instance reads the graphs the program holds and the records
    // earlier units added; a program of its own settles them all before any body is loaded,
    // because a body's callees may name a graph of another unit the load numbers.
    struct BodyNumbers {
        std::vector<camel::runtime::GraphId> declared;
        camel::runtime::GraphId base = camel::runtime::kInvalidGraphId;
        std::vector<camel::compile::cache::UnitBodyInstancePlacement> placements;
        std::vector<std::optional<InstanceKeyFields>> instanceKeys;
        std::vector<std::size_t> existing;
        std::vector<std::uint32_t> nested;
    };
    const std::size_t count = units.size();
    std::vector<BodyNumbers> numbers(count);
    // The environment-table key an instance graph's key fields name: the key a by-name function
    // constant of a loaded body names the instance graph by.
    const auto instanceEnvKey = [](const InstanceKeyFields &fields) {
        camel::runtime::EnvEntryKey key;
        key.module              = fields.moduleIdentity;
        key.qualifiedName       = fields.templateQualifiedName;
        key.signature           = fields.templateSignature;
        key.overload            = fields.templateOverload;
        key.typeArguments       = fields.typeArgs;
        key.constArguments      = fields.constArgs;
        key.expandedArguments   = fields.expandedArgs;
        key.declarationIdentity = fields.declarationIdentity;
        key.enclosingInstance   = fields.enclosingInstance;
        key.kind                = camel::runtime::EnvEntryKind::Instance;
        return key;
    };
    // A by-name function constant of a loaded body names its graph by its environment-table key.
    // A key that names an instance graph of one of these bodies resolves to the number this
    // program places that instance at; every other key resolves through the manifest rows, which
    // name the declared graphs at the numbers they are loaded at here.
    auto instanceNameNumbers = std::make_shared<std::unordered_map<std::string, std::uint32_t>>();
    if (!entry) {
        camel::runtime::GraphIdAllocator &ids = context_->graphIds();
        // The declared graphs of a body of a program of its own stand at the numbers its
        // declarations hold in the entry program -- the numbers the tables it pins name. Each
        // instance and nested graph takes a number of its own.
        for (std::size_t u = 0; u < count; ++u) {
            const ModuleUnit *const unit = units[u];
            BodyNumbers &numbering       = numbers[u];
            numbering.declared           = declaredFunctionGraphs(*unit);
            std::size_t declaredCount    = 0;
            for (const camel::compile::cache::UnitBodyGraph &graph : bodies[unit]->graphs) {
                if (graph.segment == 0) {
                    ++declaredCount;
                }
            }
            if (declaredCount != numbering.declared.size()) {
                return failUnit(
                    unit->module->name(),
                    std::format(
                        "the body of unit '{}' carries {} declared graphs and the unit declares {}",
                        unit->module->name(),
                        declaredCount,
                        numbering.declared.size()));
            }
            if (numbering.declared.empty()) {
                return failUnit(
                    unit->module->name(),
                    std::format("the unit '{}' declares no graph to load", unit->module->name()));
            }
            numbering.base = numbering.declared.front();
            for (std::size_t i = 0; i < declaredCount; ++i) {
                if (graphNumber(numbering.declared[i]) != graphNumber(numbering.base) + i) {
                    return failUnit(
                        unit->module->name(),
                        std::format(
                            "the unit '{}' declares its graphs at numbers that are not one block",
                            unit->module->name()));
                }
            }
        }
        // The numbers the entry program's loaded instance records hold, so a cached instance this
        // program loads stands at the same number its manifest row names.
        std::unordered_map<std::string, std::uint32_t> loadedRecordNumbers;
        for (const ProgramState::GenericInstanceRecord &record : program_->genericInstances_) {
            if (record.graph != nullptr || record.loadedGraphNumber == 0 ||
                record.templateQualifiedName.empty() || record.templateSignature.empty()) {
                continue;
            }
            std::string tableModule = record.loadedTemplateModuleKey;
            if (tableModule.empty() && record.templateModule != nullptr) {
                tableModule = context_->moduleIdentity(*record.templateModule);
            }
            if (tableModule.empty()) {
                continue;
            }
            loadedRecordNumbers.try_emplace(
                camel::compile::typecheck::encodeInstanceKey(
                    tableModule,
                    record.templateQualifiedName,
                    record.templateSignature,
                    record.templateOverload,
                    record.typeArgs,
                    record.constArgs,
                    record.declarationIdentity,
                    record.enclosingInstance,
                    record.expandedArgs),
                record.loadedGraphNumber);
        }
        for (std::size_t u = 0; u < count; ++u) {
            const ModuleUnit *const unit = units[u];
            BodyNumbers &numbering       = numbers[u];
            for (const camel::compile::cache::UnitBodyGraph &graph : bodies[unit]->graphs) {
                if (graph.segment != 1) {
                    continue;
                }
                camel::compile::cache::UnitBodyInstancePlacement placement;
                placement.programGraphNumber = graphNumber(ids.allocate());
                placement.held               = false;
                InstanceKeyFields fields;
                const bool parsed = parseInstanceKey(graph.instanceKey, fields);
                if (parsed) {
                    // A loaded instance the entry program already holds keeps its entry-program
                    // number here: the manifest rows of the entry program name it at that number
                    // and the tables this program pins resolve the name there. Giving the same
                    // instance another number would leave the rows naming a graph this program
                    // does not hold.
                    const std::string keyText = camel::compile::typecheck::encodeInstanceKey(
                        fields.moduleIdentity,
                        fields.templateQualifiedName,
                        fields.templateSignature,
                        fields.templateOverload,
                        fields.typeArgs,
                        fields.constArgs,
                        fields.declarationIdentity,
                        fields.enclosingInstance,
                        fields.expandedArgs);
                    const auto held = loadedRecordNumbers.find(keyText);
                    if (held != loadedRecordNumbers.end()) {
                        placement.programGraphNumber = held->second;
                        placement.held =
                            program.graph(static_cast<camel::runtime::GraphId>(held->second)) !=
                            nullptr;
                    }
                }
                numbering.placements.push_back(placement);
                if (parsed) {
                    numbering.instanceKeys.push_back(fields);
                } else {
                    numbering.instanceKeys.push_back(std::nullopt);
                }
            }
            const std::size_t nestedCount =
                unitBodyFlatGraphCount(*bodies[unit]) - bodies[unit]->graphs.size();
            numbering.nested.reserve(nestedCount);
            for (std::size_t k = 0; k < nestedCount; ++k) {
                numbering.nested.push_back(graphNumber(ids.allocate()));
            }
        }
        for (std::size_t u = 0; u < count; ++u) {
            BodyNumbers &numbering = numbers[u];
            for (std::size_t i = 0; i < numbering.placements.size(); ++i) {
                if (!numbering.instanceKeys[i].has_value()) {
                    continue;
                }
                instanceNameNumbers->try_emplace(
                    camel::runtime::envEntryKey(instanceEnvKey(*numbering.instanceKeys[i])),
                    numbering.placements[i].programGraphNumber);
            }
        }
    }
    const auto envNumbers = environmentFunctionNumbers(assembly);
    // A by-name function constant of a loaded body names a compile graph through its environment
    // key. A graph this load bound into the program is at its entry-program number (`envNumbers`);
    // a graph the encode builds instead -- a source-built unit's function or the ambient prelude's
    // -- takes a fresh number, and the key reaches it through the compile graph the key names and
    // the number the encode gave it (`encodedNumbers`, filled by the caller's encode). This map is
    // the compile graph of every environment key of the entry program; instances are answered
    // from the placements above first. A program of its own is the one that fills it.
    std::shared_ptr<std::unordered_map<std::string, std::uint32_t>> nameCompileGraphs;
    if (!entry && load.encodedNumbers != nullptr) {
        nameCompileGraphs = std::make_shared<std::unordered_map<std::string, std::uint32_t>>();
        for (const auto &[graphId, key] : environmentKeysByGraph(assembly, true)) {
            nameCompileGraphs->try_emplace(
                key,
                static_cast<std::uint32_t>(camel::runtime::toValue(graphId)));
        }
    }
    const auto resolveNameNumber =
        [instanceNameNumbers, envNumbers, nameCompileGraphs, encodedNumbers = load.encodedNumbers](
            std::string_view key) -> std::optional<std::uint32_t> {
        const std::string text(key);
        if (const auto found = instanceNameNumbers->find(text);
            found != instanceNameNumbers->end()) {
            return found->second;
        }
        if (nameCompileGraphs != nullptr && encodedNumbers != nullptr) {
            const auto name = nameCompileGraphs->find(text);
            if (name != nameCompileGraphs->end()) {
                const auto encoded = encodedNumbers->find(name->second);
                if (encoded != encodedNumbers->end()) {
                    return encoded->second;
                }
            }
        }
        const auto found = envNumbers->find(text);
        if (found == envNumbers->end()) {
            return std::nullopt;
        }
        return found->second;
    };
    // The instance graphs a loaded body brings are the program's once the load binds them: each
    // takes a record under its body's key, as the entry program's load registers the instances it
    // links, so the manifest names the instances its tables hold. An instance the program already
    // records under the same key gains this unit as a requester; the numbers this load placed the
    // copies at resolve the bodies' by-name references, and the table names the recorded graph.
    // The entry program's records state the instance's table module with the owner's module when
    // the record names none; a program of its own records only what its tables name.
    std::unordered_map<std::string, std::size_t> instanceRecordOfKey;
    for (std::size_t i = 0; i < program_->genericInstances_.size(); ++i) {
        const ProgramState::GenericInstanceRecord &record = program_->genericInstances_[i];
        if (!entry && record.graph == nullptr && record.loadedGraphNumber == 0) {
            continue;
        }
        if (!entry && (record.templateQualifiedName.empty() || record.templateSignature.empty())) {
            continue;
        }
        std::string tableModule = record.loadedTemplateModuleKey;
        if (tableModule.empty() && record.templateModule != nullptr) {
            tableModule = context_->moduleIdentity(*record.templateModule);
        }
        if (!entry && tableModule.empty()) {
            continue;
        }
        instanceRecordOfKey.try_emplace(
            camel::compile::typecheck::encodeInstanceKey(
                tableModule,
                record.templateQualifiedName,
                record.templateSignature,
                record.templateOverload,
                record.typeArgs,
                record.constArgs,
                record.declarationIdentity,
                record.enclosingInstance,
                record.expandedArgs),
            i);
    }
    // A body's source origins are materialized into this process the way the unit's own hit
    // materializes them: the block names an origin by its index in the materialized table.
    const auto sourceContext = context_ ? context_->sourceContext() : nullptr;
    if (!entry && !sourceContext) {
        return failUnit({}, "the source origins of the cached body cannot be restored");
    }
    // Registers the instances a loaded body brought under the program's instance records: a key
    // the program already records gains the unit as a requester, and a new one takes the number
    // the load placed it at. True when a record was added.
    const auto recordLoadedInstances = [&](const ModuleUnit *unit,
                                           const std::string &unitKey,
                                           const camel::compile::cache::UnitBody &body,
                                           const BodyNumbers &numbering) -> bool {
        bool added          = false;
        std::size_t ordinal = 0;
        for (const camel::compile::cache::UnitBodyGraph &graph : body.graphs) {
            if (graph.segment != 1) {
                continue;
            }
            const std::size_t placementIndex = ordinal++;
            if (!numbering.instanceKeys[placementIndex].has_value()) {
                continue;
            }
            const InstanceKeyFields &fields = *numbering.instanceKeys[placementIndex];
            const std::string keyText       = camel::runtime::envEntryKey(instanceEnvKey(fields));
            std::size_t existing            = std::numeric_limits<std::size_t>::max();
            if (entry) {
                existing = numbering.existing[placementIndex];
            } else {
                const auto found = instanceRecordOfKey.find(keyText);
                if (found != instanceRecordOfKey.end()) {
                    existing = found->second;
                }
            }
            if (existing != std::numeric_limits<std::size_t>::max()) {
                ProgramState::GenericInstanceRecord &record = program_->genericInstances_[existing];
                if (std::find(record.requesters.begin(), record.requesters.end(), unitKey) ==
                    record.requesters.end()) {
                    record.requesters.push_back(unitKey);
                }
                continue;
            }
            ProgramState::GenericInstanceRecord record;
            record.owner                   = const_cast<ModuleUnit *>(unit);
            record.templateModule          = nullptr;
            record.loadedTemplateModuleKey = fields.moduleIdentity;
            for (ModuleUnit *known : program_->unitOrder_) {
                if (known != nullptr && known->module != nullptr &&
                    context_->moduleIdentity(*known->module) == fields.moduleIdentity) {
                    record.templateModule = known->module.get();
                    break;
                }
            }
            record.templateName          = graph.templateName;
            record.templateNamespace     = graph.templateNamespace;
            record.templateQualifiedName = fields.templateQualifiedName;
            record.templateSignature     = fields.templateSignature;
            record.templateOverload      = fields.templateOverload;
            record.instanceName          = graph.instanceName;
            record.qualifiedName         = graph.qualifiedName;
            record.signature             = graph.signature;
            record.closedSignature       = graph.closedSignature;
            record.typeArgs              = fields.typeArgs;
            record.constArgs             = fields.constArgs;
            record.expandedArgs          = fields.expandedArgs;
            record.declarationIdentity   = fields.declarationIdentity;
            record.enclosingInstance     = fields.enclosingInstance;
            record.requesters            = {unitKey};
            record.loadedGraphNumber     = numbering.placements[placementIndex].programGraphNumber;
            if (!entry) {
                instanceRecordOfKey.emplace(keyText, program_->genericInstances_.size());
            }
            program_->genericInstances_.push_back(std::move(record));
            added = true;
        }
        return added;
    };
    bool linkedAny = false;
    std::vector<camel::runtime::GraphId> installedGraphs;
    for (std::size_t u = 0; u < count; ++u) {
        const ModuleUnit *const unit                = units[u];
        const std::string unitName                  = unit->module->name();
        const std::string unitKey                   = context_->moduleIdentity(*unit->module);
        const camel::compile::cache::UnitBody &body = *bodies[unit];
        BodyNumbers &numbering                      = numbers[u];
        bool addedInstanceRecord                    = false;
        if (!entry) {
            // A cached instance another unit of this load already placed at its number is held:
            // the body's copy is that graph, not a second graph at the same number.
            for (camel::compile::cache::UnitBodyInstancePlacement &placement :
                 numbering.placements) {
                if (!placement.held && program.graph(
                                           static_cast<camel::runtime::GraphId>(
                                               placement.programGraphNumber)) != nullptr) {
                    placement.held = true;
                }
            }
        }
        if (entry) {
            auto &info         = program_->cacheUnits_.find(unit)->second;
            numbering.declared = declaredFunctionGraphs(*unit);
            if (numbering.declared.empty()) {
                // A unit that declares no function graph has no body to load: its declarations
                // are the whole of what it holds, and the body a hit takes carries no graph.
                if (!body.graphs.empty()) {
                    return failUnit(
                        unitName,
                        "a cached unit has no declared function graph: " + unitName);
                }
                info.loaded = true;
                continue;
            }
            numbering.base = numbering.declared.front();
            for (std::size_t i = 0; i < numbering.declared.size(); ++i) {
                if (graphNumber(numbering.declared[i]) !=
                    graphNumber(numbering.base) + static_cast<std::uint32_t>(i)) {
                    return failUnit(
                        unitName,
                        "a cached unit's graphs are not one stretch: " + unitName);
                }
            }
            if (program_->loadedUnits_.find(unitKey) != nullptr) {
                info.loaded = true;
                continue;
            }
            for (std::size_t i = 0; i < numbering.declared.size(); ++i) {
                program.bind(numbering.declared[i], nullptr);
            }
        }
        if (entry && !sourceContext) {
            return failUnit(
                unitName,
                "the cached body's source origins need the program's source context");
        }
        std::vector<camel::compile::cache::UnitBodyOriginSource> originSources;
        std::string originWhy;
        const auto lookup = [this](
                                std::string_view identity,
                                std::string &path,
                                std::string &content,
                                std::string &detail) {
            return cachedOriginSource(identity, path, content, detail);
        };
        const std::string originUnit = entry ? unitName : unitKey;
        if (!camel::compile::cache::resolveUnitBodyOriginSources(
                body,
                lookup,
                originSources,
                originWhy) ||
            !camel::compile::cache::preflightUnitBodyOrigins(body, originSources, originWhy)) {
            return failUnit(
                originUnit,
                "the cached body's source origins cannot be restored: " + originWhy);
        }
        std::vector<camel::source::origin_id_t> originIds64;
        if (!camel::compile::cache::materializeUnitBodyOrigins(
                body,
                originSources,
                *sourceContext,
                originIds64,
                originWhy)) {
            return failUnit(
                originUnit,
                "the cached body's source origins cannot be restored: " + originWhy);
        }
        std::vector<std::uint32_t> originIds(originIds64.size(), 0);
        for (std::size_t i = 0; i < originIds64.size(); ++i) {
            if (originIds64[i] > std::numeric_limits<std::uint32_t>::max()) {
                return failUnit(
                    originUnit,
                    entry ? "a restored source origin is past the id a graph node can hold: " +
                                std::to_string(originIds64[i])
                          : std::string(
                                "a restored source origin is past the id a graph node can hold"));
            }
            originIds[i] = static_cast<std::uint32_t>(originIds64[i]);
        }
        if (entry) {
            // The instance graphs take the number the program holds their instance at, or a free
            // number; the nested graphs under a held instance are the held graph's own and are
            // not loaded.
            std::unordered_set<std::string> instanceKeys;
            for (const camel::compile::cache::UnitBodyGraph &graph : body.graphs) {
                if (graph.segment != 1) {
                    continue;
                }
                if (!instanceKeys.insert(graph.instanceKey).second) {
                    return failUnit(
                        unitName,
                        "a cached body holds one instance key twice: " + graph.instanceKey);
                }
                InstanceKeyFields fields;
                if (!parseInstanceKey(graph.instanceKey, fields)) {
                    return failUnit(
                        unitName,
                        "a cached instance graph's key cannot be read: " + graph.instanceKey);
                }
                std::size_t match = std::numeric_limits<std::size_t>::max();
                for (std::size_t r = 0; r < program_->genericInstances_.size(); ++r) {
                    const ProgramState::GenericInstanceRecord &record =
                        program_->genericInstances_[r];
                    const std::string templateModule =
                        !record.loadedTemplateModuleKey.empty() ? record.loadedTemplateModuleKey
                        : record.templateModule != nullptr
                            ? context_->moduleIdentity(*record.templateModule)
                        : record.owner != nullptr && record.owner->module != nullptr
                            ? unitKey
                            : std::string();
                    const std::string key = camel::compile::typecheck::encodeInstanceKey(
                        templateModule,
                        record.templateQualifiedName,
                        record.templateSignature,
                        record.templateOverload,
                        record.typeArgs,
                        record.constArgs,
                        record.declarationIdentity,
                        record.enclosingInstance,
                        record.expandedArgs);
                    if (key == graph.instanceKey) {
                        match = r;
                        break;
                    }
                }
                camel::compile::cache::UnitBodyInstancePlacement placement;
                if (match != std::numeric_limits<std::size_t>::max()) {
                    const ProgramState::GenericInstanceRecord &record =
                        program_->genericInstances_[match];
                    placement.programGraphNumber = record.graph != nullptr
                                                       ? graphNumber(record.graph->graphId())
                                                       : record.loadedGraphNumber;
                    if (placement.programGraphNumber == 0) {
                        return failUnit(
                            unitName,
                            "an instance this body holds has no program graph number: " +
                                graph.instanceKey);
                    }
                    placement.held =
                        program.graph(
                            static_cast<camel::runtime::GraphId>(placement.programGraphNumber)) !=
                        nullptr;
                } else {
                    placement.programGraphNumber = graphNumber(context_->graphIds().allocate());
                }
                numbering.placements.push_back(placement);
                numbering.instanceKeys.push_back(fields);
                numbering.existing.push_back(match);
                instanceNameNumbers->try_emplace(
                    camel::runtime::envEntryKey(instanceEnvKey(fields)),
                    numbering.placements.back().programGraphNumber);
            }
            std::vector<BodyFlatGraph> flat;
            flattenUnitBodyGraphs(body, flat);
            const std::size_t topCount = body.graphs.size();
            std::vector<bool> skipped(flat.size(), false);
            for (std::size_t i = 0; i < topCount; ++i) {
                skipped[i] = body.graphs[i].segment == 1 &&
                             numbering.placements[body.graphs[i].localId].held;
            }
            for (std::size_t i = topCount; i < flat.size(); ++i) {
                skipped[i] = skipped[static_cast<std::size_t>(flat[i].owner)];
            }
            numbering.nested.assign(flat.size() - topCount, 0);
            for (std::size_t i = topCount; i < flat.size(); ++i) {
                if (skipped[i]) {
                    continue;
                }
                numbering.nested[i - topCount] = graphNumber(context_->graphIds().allocate());
            }
        }
        // The graphs the load bound, in the body's flat order (the declared graphs first).
        std::vector<camel::runtime::GCGraph *> loadedGraphs;
        if (entry) {
            const camel::core::type::StableTypeContext typeContext = stableTypeContext();
            std::vector<camel::compile::cache::UnitNumbering> otherUnits;
            camel::compile::cache::UnitLinkResult linked =
                camel::compile::cache::linkUnitBodyIntoProgram(
                    body,
                    numbering.declared.front(),
                    program.root()->id(),
                    program,
                    program_->loadedUnits_,
                    otherUnits,
                    &typeContext,
                    std::span<const std::uint32_t>(originIds.data(), originIds.size()),
                    numbering.placements,
                    std::span<const std::uint32_t>(
                        numbering.nested.data(),
                        numbering.nested.size()),
                    nullptr,
                    resolveNameNumber);
            if (!linked.linked) {
                return failUnit(unitName, linked.detail);
            }
            loadedGraphs = std::move(linked.graphs);
            for (const camel::runtime::GCGraph *graph : loadedGraphs) {
                if (graph != nullptr) {
                    installedGraphs.push_back(graph->id());
                }
            }
            for (camel::runtime::GraphBlockDeferredFunctionValue &pending :
                 linked.deferredFunctionValues) {
                if (load.deferredFunctionValues != nullptr) {
                    load.deferredFunctionValues->push_back(std::move(pending));
                }
            }
        } else {
            std::vector<camel::compile::cache::UnitNumbering> numberings;
            numberings.reserve(count);
            for (std::size_t k = 0; k < count; ++k) {
                camel::compile::cache::UnitNumbering numbering;
                numbering.moduleKey        = context_->moduleIdentity(*units[k]->module);
                numbering.graphCount       = static_cast<std::uint32_t>(numbers[k].declared.size());
                numbering.firstGraphNumber = graphNumber(numbers[k].base);
                numbering.instanceGraphNumbers.reserve(numbers[k].placements.size());
                for (const camel::compile::cache::UnitBodyInstancePlacement &placement :
                     numbers[k].placements) {
                    numbering.instanceGraphNumbers.push_back(placement.programGraphNumber);
                }
                numberings.push_back(std::move(numbering));
            }
            std::vector<std::vector<camel::compile::cache::UnitBodyCalleeTarget>> resolved;
            std::string resolveWhy;
            if (!camel::compile::cache::resolveUnitBody(
                    body,
                    numberings,
                    resolved,
                    resolveWhy,
                    numbering.nested)) {
                return failUnit(
                    unitKey,
                    "the cached body's callees cannot be resolved: " + resolveWhy);
            }
            const camel::core::type::StableTypeContext typeContext = stableTypeContext();
            camel::compile::cache::UnitBodyLoadResult loaded =
                camel::compile::cache::loadUnitBodyIntoProgram(
                    body,
                    numbering.base,
                    program,
                    camel::runtime::kInvalidGraphId,
                    resolved,
                    &typeContext,
                    originIds,
                    true,
                    numbering.placements,
                    std::span<const std::uint32_t>(
                        numbering.nested.data(),
                        numbering.nested.size()),
                    nullptr,
                    resolveNameNumber);
            if (!loaded.loaded) {
                return failUnit(
                    unitKey,
                    std::format(
                        "the body of unit '{}' cannot be loaded into a program of its own: {}",
                        unitKey,
                        loaded.detail));
            }
            loadedGraphs = std::move(loaded.graphs);
            for (camel::runtime::GraphBlockDeferredFunctionValue &pending :
                 loaded.deferredFunctionValues) {
                if (load.deferredFunctionValues != nullptr) {
                    load.deferredFunctionValues->push_back(std::move(pending));
                }
            }
        }
        recordNestedGraphTables(program, body, unitKey, loadedGraphs);
        addedInstanceRecord = recordLoadedInstances(unit, unitKey, body, numbering);
        if (entry) {
            std::vector<BodyFlatGraph> flatGraphs;
            flattenUnitBodyGraphs(body, flatGraphs);
            std::size_t planIndex = 0;
            for (std::size_t i = 0; i < loadedGraphs.size() && i < flatGraphs.size(); ++i) {
                bool heldInstance = false;
                if (i < body.graphs.size() && body.graphs[i].segment == 1) {
                    heldInstance = numbering.placements[planIndex++].held;
                }
                if (loadedGraphs[i] == nullptr) {
                    continue;
                }
                const std::uint32_t localOrigin = flatGraphs[i].graph->graphOrigin;
                if (localOrigin == 0 || heldInstance) {
                    continue;
                }
                if (localOrigin >= originIds64.size()) {
                    return failUnit(
                        unitName,
                        "a cached graph names source origin " + std::to_string(localOrigin) +
                            ", which the body does not hold");
                }
                camel::runtime::GCGraph *const graph  = loadedGraphs[i];
                const camel::runtime::GraphId graphId = graph->id();
                camel::source::DebugMap &map          = sourceContext->debugMap();
                map.registerGraphOrigin(graphId, originIds64[localOrigin]);
                const std::uint32_t unitIndex = unitIndexOf(unit);
                if (unitIndex != kNoUnitIndex) {
                    map.registerUnitGraphOrigin(unitIndex, i, originIds64[localOrigin]);
                }
            }
            program_->cacheUnits_.find(unit)->second.loaded = true;
            if (addedInstanceRecord) {
                fillUnitManifest(*unit, assembly);
            }
            linkedAny = true;
        } else {
            if (program_->loadedUnits_.find(unitKey) == nullptr) {
                camel::compile::cache::LoadedUnit row;
                row.moduleKey    = unitKey;
                row.graphCount   = static_cast<std::uint32_t>(numbering.declared.size());
                row.firstGraphId = numbering.base;
                row.graphs       = numbering.declared;
                row.instanceGraphNumbers.reserve(numbering.placements.size());
                for (const camel::compile::cache::UnitBodyInstancePlacement &placement :
                     numbering.placements) {
                    row.instanceGraphNumbers.push_back(placement.programGraphNumber);
                }
                std::string rowDetail;
                if (!program_->loadedUnits_.add(std::move(row), rowDetail)) {
                    return failUnit(
                        unitKey,
                        "the loaded unit's numbering is not one this program can name: " +
                            rowDetail);
                }
            }
            const auto held = placeholders.find(unit);
            if (held != placeholders.end()) {
                for (const DraftGraphBuilder *placeholder : held->second) {
                    std::size_t local = numbering.declared.size();
                    for (std::size_t j = 0; j < numbering.declared.size(); ++j) {
                        if (graphNumber(numbering.declared[j]) ==
                            graphNumber(placeholder->graphId())) {
                            local = j;
                            break;
                        }
                    }
                    if (local == numbering.declared.size() || local >= loadedGraphs.size() ||
                        loadedGraphs[local] == nullptr) {
                        return failUnit(
                            unitKey,
                            std::format(
                                "the body of unit '{}' does not load the declaration graph '{}'",
                                unitKey,
                                placeholder->name()));
                    }
                    if (load.preloaded != nullptr) {
                        load.preloaded->emplace(placeholder, loadedGraphs[local]);
                    }
                }
            }
            fillUnitManifest(*unit, assembly);
        }
    }
    if (entry) {
        if (linkedAny) {
            camel::runtime::bindLoadedDeclarations(
                program,
                std::span<const camel::runtime::GraphId>(installedGraphs));
        }
        if (runtimeProgramScope.state != nullptr) {
            program_->runtimeProgram_ = nullptr;
            runtimeProgramScope.state = nullptr;
        }
        reportProgramManifest(assembly);
    }
    return true;
}

bool Builder::encodeOwnProgramRoots(
    camel::runtime::Program &program, const std::vector<compile_graph_ptr_t> &roots,
    const ProgramAssembly &assembly, std::vector<camel::runtime::GCGraph *> &encoded,
    std::string &why, std::string *failedUnit, std::unique_ptr<DeferredFunctionValues> *deferred,
    std::vector<camel::runtime::GraphBlockDeferredFunctionValue> *loaderDeferred) {
    encoded.clear();
    // The one place a program of its own is encoded from graphs that may reach a cache hit's
    // declaration placeholder: the bodies of the hit units the roots reach are loaded into the
    // program first, at the numbers their declarations hold, and the encode takes each loaded
    // graph for its placeholder (`preloaded`). A rule instance's sides and a definition's or
    // pass library's root both come through here; nothing encodes a placeholder as if it were a
    // body.
    std::unordered_map<const DraftGraphBuilder *, camel::runtime::GCGraph *> preloaded;
    // Where each compile graph of this program's encode lands: a program of its own gives a graph
    // it builds a fresh number, and a by-name function constant of a loaded body -- whose entry
    // program number is not this program's number for a graph the encode builds -- resolves to
    // this number when the fill after the encode picks the constant up.
    auto encodedNumbers = std::make_shared<std::unordered_map<std::uint32_t, std::uint32_t>>();
    // The graphs the loaded bodies' names refer to: a body this program loads names its callees
    // and function values by environment-table key, and the key names a function its writer built
    // from source, so the load builds each named function that was only declared here. Each named
    // graph joins the roots of the encode, so the program holds it and a by-name value resolves to
    // a graph this program holds; the caller's roots stay first, so `encoded` answers them first.
    std::vector<compile_graph_ptr_t> namedTargets;
    UnitBodiesLoad load;
    load.program                = &program;
    load.numbering              = UnitBodyNumbering::Fresh;
    load.roots                  = &roots;
    load.namedTargets           = &namedTargets;
    load.preloaded              = &preloaded;
    load.encodedNumbers         = encodedNumbers;
    load.deferredFunctionValues = loaderDeferred;
    if (!loadUnitBodies(load, assembly, why, failedUnit)) {
        return false;
    }
    std::vector<compile_graph_ptr_t> encodeRoots = roots;
    // A by-name key names a function the entry program built from source and its tables name at
    // the entry-program number. A program of its own pins those tables, so a named graph stands
    // at that number here too, not at a fresh one: a function value written by name names the
    // graph the key resolves to (`validateRuntimeGraphCalls`), and the pinned table names the
    // entry program's graph at the same number. The manifest row's program id is that number.
    std::unordered_map<std::uint32_t, std::uint32_t> namedEntryNumbers;
    if (!namedTargets.empty()) {
        const auto keys       = environmentKeysByGraph(assembly, true);
        const auto envNumbers = environmentFunctionNumbers(assembly);
        for (const compile_graph_ptr_t &target : namedTargets) {
            if (target == nullptr || !camel::runtime::isValid(target->graphId())) {
                continue;
            }
            const auto key = keys.find(target->graphId());
            if (key == keys.end()) {
                continue;
            }
            const auto number = envNumbers->find(key->second);
            if (number == envNumbers->end()) {
                continue;
            }
            namedEntryNumbers.emplace(
                static_cast<std::uint32_t>(camel::runtime::toValue(target->graphId())),
                number->second);
        }
        // A named graph the caller's own roots already reach is encoded with them, at its
        // entry-program number, and needs no root of its own; so does a named graph an earlier
        // named graph reaches.
        std::unordered_set<const DraftGraphBuilder *> reached;
        const auto addReached = [&](const compile_graph_ptr_t &from) {
            if (from == nullptr) {
                return;
            }
            forEachReachableGraph(from, [&](const compile_graph_ptr_t &graph) {
                if (graph != nullptr) {
                    reached.insert(graph.get());
                }
            });
        };
        for (const compile_graph_ptr_t &root : roots) {
            addReached(root);
        }
        for (const compile_graph_ptr_t &target : namedTargets) {
            if (target == nullptr || reached.contains(target.get())) {
                continue;
            }
            if (std::find(encodeRoots.begin(), encodeRoots.end(), target) == encodeRoots.end()) {
                encodeRoots.push_back(target);
            }
            addReached(target);
        }
    }
    const std::unordered_map<std::uint32_t, std::uint32_t> *const fixedNumbers =
        namedEntryNumbers.empty() ? nullptr : &namedEntryNumbers;
    camel::runtime::GraphIdAllocator &ids = context_->graphIds();
    // The named targets are encoded after the caller's roots, so the last graph encoded is one of
    // them: the program's root stays the caller's last root, as it was before they joined the
    // encode (a rule instance's program is entered through its sides and condition, not through a
    // function its bodies named).
    const auto restoreRoot = [&]() {
        if (encodeRoots.size() == roots.size()) {
            return;
        }
        for (auto it = roots.rbegin(); it != roots.rend(); ++it) {
            if (*it == nullptr) {
                continue;
            }
            const auto mapped = encodedNumbers->find(
                static_cast<std::uint32_t>(camel::runtime::toValue((*it)->graphId())));
            if (mapped != encodedNumbers->end()) {
                if (camel::runtime::GCGraph *root =
                        program.graph(static_cast<camel::runtime::GraphId>(mapped->second))) {
                    program.setRoot(root);
                }
            }
            return;
        }
    };
    if (deferred != nullptr) {
        *deferred = encodeToRuntimeProgramDeferringFunctionValues(
            encodeRoots,
            program,
            &ids,
            nullptr,
            &preloaded,
            false,
            &encoded,
            encodedNumbers.get(),
            fixedNumbers);
        restoreRoot();
        return true;
    }
    for (const compile_graph_ptr_t &root : encodeRoots) {
        if (root == nullptr) {
            continue;
        }
        encodeToRuntimeProgram(
            root,
            program,
            &ids,
            nullptr,
            {},
            &preloaded,
            false,
            encodedNumbers.get(),
            fixedNumbers);
        encoded.push_back(program.root());
    }
    restoreRoot();
    return true;
}

/// The import statements of a module as the record keeps them: one tab-separated line per
/// statement, the path, the `as` name (empty when there is none) and each named ref's local name
/// and the name taken from the module, then a `read` line per module whose interface the unit
/// reads without importing it (`Module::noteInterfaceRead`). The record renders the line with
/// tabs escaped; the read before the source is parsed parses it back and replays it without the
/// AST.
static std::vector<std::string> importFactLines(const camel::core::module::Module &module) {
    std::vector<std::string> lines;
    lines.reserve(module.importFacts().size() + module.interfaceReads().size());
    for (const camel::core::module::Module::ImportFact &fact : module.importFacts()) {
        std::string line = "import\t" + fact.fullPath + '\t' + fact.asName;
        for (const auto &[local, remote] : fact.refs) {
            line += '\t';
            line += local;
            line += '\t';
            line += remote;
        }
        lines.push_back(std::move(line));
    }
    for (const auto &read : module.interfaceReads()) {
        if (read != nullptr) {
            lines.push_back("read\t" + read->name());
        }
    }
    return lines;
}
std::string Builder::cacheRecordRefusal(
    const ModuleUnit &unit, std::vector<camel::compile::cache::UnitRecord::TagDecl> *tagRows,
    std::vector<camel::compile::cache::UnitRecord::RuleRow> *ruleRows) {
    if (program_ == nullptr || unit.module == nullptr) {
        return {};
    }
    std::vector<camel::compile::cache::UnitRecord::TagDecl> localTagRows;
    auto &tags = tagRows != nullptr ? *tagRows : localTagRows;
    std::string tagDetail;
    bool tagRowsReady = true;
    if (!unit.module->declaredTags().empty()) {
        tagRowsReady =
            tagDeclsOf(*unit.module, program_->nameTable_.find(unit.module.get()), tags, tagDetail);
    }
    std::size_t declaredFunctions = 0;
    std::size_t builtFunctions    = 0;
    for (const auto &declaration : unit.declarations) {
        if (declaration == nullptr || declaration->graph == nullptr ||
            !camel::runtime::isValid(declaration->graph->graphId())) {
            continue;
        }
        ++declaredFunctions;
        if (declaration->state == BuildState::Built) {
            ++builtFunctions;
        }
    }
    // A function row a record leaves to the unit's text and that this read did not declare yet has
    // no graph a body record could carry: a body record holds one declared graph for every
    // function row it writes, and the rows are written with it. A unit with such a row writes
    // nothing: a record that carries declarations without the bodies of the functions it declares
    // would describe a different build than the one this program made, and over the installed
    // container of a build that did carry them it would lose them.
    std::size_t unreadFunctionRows = 0;
    if (program_->pendingUnits_ != nullptr) {
        const auto &store = *static_cast<PendingUnits *>(program_->pendingUnits_.get());
        if (const auto pending = store.units.find(unit.module.get());
            pending != store.units.end()) {
            for (std::size_t r = 0; r < pending->second.rows.size(); ++r) {
                if (!pending->second.read[r] && pending->second.rows[r].kind == "function") {
                    ++unreadFunctionRows;
                }
            }
        }
    }
    // A rule row is the rule's declared identity: the module that declares it and its name.
    if (ruleRows != nullptr) {
        *ruleRows = ruleRowsOf(unit);
    }
    std::string reason;
    if (builtFunctions != declaredFunctions) {
        reason = "its declared function graphs have bodies the unit did not build here (" +
                 std::to_string(builtFunctions) + " of " + std::to_string(declaredFunctions) +
                 " built)";
    }
    if (reason.empty() && unreadFunctionRows != 0) {
        reason = "it has " + std::to_string(unreadFunctionRows) +
                 " function row(s) the read did not declare, so the bodies a record carries "
                 "would not be the functions its source declares";
    }
    if (reason.empty() && !tagRowsReady) {
        reason = "its tag declaration is not one a record can carry: " + tagDetail;
    }
    return reason;
}

bool Builder::unitIsCacheWritable(const ModuleUnit &unit) {
    if (program_ == nullptr || context_ == nullptr || unit.module == nullptr || unit.failed) {
        return false;
    }
    if (context_->mainModule() == unit.module) {
        return false;
    }
    const auto found = program_->cacheUnits_.find(&unit);
    if (found == program_->cacheUnits_.end() || found->second.hit || found->second.written ||
        !found->second.arrangementReady) {
        return false;
    }
    const auto &info = found->second;
    if (!info.interfaceReady || !info.effectsReady || info.declaredInterfaceFingerprint.empty()) {
        return false;
    }
    std::string imports;
    if (!importsFingerprintOf(unit, imports)) {
        return false;
    }
    return cacheRecordRefusal(unit, nullptr, nullptr).empty();
}

void Builder::writeUnitsToCache(
    const camel::runtime::Program &program, const ProgramAssembly &assembly) {
    if (!cacheAppliesToThisBuilder() || !camel::compile::cache::enabled()) {
        return;
    }
    // The origin table stores each source file by its R1 module identity, never by a host path.
    // The writer knows the modules of this program, so this is the one point that can name an
    // origin's file; a file no module owns leaves the unit uncached. The table is built when the
    // first body reaches its origin rows: a program whose units are all refused on write (a unit
    // whose record cannot carry its declarations) never pays for the identities and path
    // normalisations of every module.
    std::unordered_map<std::string, std::string> originIdentitiesByPath;
    const auto normalPathKey = [](const std::string &text) -> std::string {
        if (text.empty()) {
            return text;
        }
        return camel::utils::genericPathToUtf8(
            std::filesystem::absolute(camel::utils::pathFromUtf8(text)).lexically_normal());
    };
    bool originIdentitiesBuilt       = false;
    const auto buildOriginIdentities = [&]() {
        if (originIdentitiesBuilt) {
            return;
        }
        originIdentitiesBuilt = true;
        for (ModuleUnit *known : program_->unitOrder_) {
            if (known == nullptr || known->module == nullptr || known->module->path().empty()) {
                continue;
            }
            const std::string identity = context_->moduleIdentity(*known->module);
            originIdentitiesByPath.emplace(known->module->path(), identity);
            originIdentitiesByPath.emplace(normalPathKey(known->module->path()), identity);
        }
    };
    const auto identityForPath = [&originIdentitiesByPath, &normalPathKey, &buildOriginIdentities](
                                     std::string_view path,
                                     std::string &identity,
                                     std::string &detail) -> bool {
        buildOriginIdentities();
        const std::string text(path);
        if (const auto found = originIdentitiesByPath.find(text);
            found != originIdentitiesByPath.end()) {
            identity = found->second;
            return true;
        }
        try {
            if (const auto found = originIdentitiesByPath.find(normalPathKey(text));
                found != originIdentitiesByPath.end()) {
                identity = found->second;
                return true;
            }
        } catch (const std::exception &) {
            // A path the filesystem cannot normalise is simply not a module of this program.
        }
        detail = "it is not a file of a module of this program";
        return false;
    };
    // A declaration fact names a rule graph another unit declares by that graph's environment-table
    // key, the way a by-name reference names its target, so a reader rebuilds the fact set in its
    // own process (graph_block.h, "The declaration facts"). The keys are the graph's own table
    // entry's: the manifest rows and instance rows the program's tables are built from name every
    // graph a body's facts can name outside the unit.
    std::unordered_map<camel::runtime::GraphId, std::string> factGraphKeys;
    if (const camel::runtime::EnvTableSet *tables = program.envTables(); tables != nullptr) {
        for (const camel::runtime::EnvTable *table : tables->all()) {
            if (table == nullptr) {
                continue;
            }
            for (const camel::runtime::EnvEntry &entry : table->entries()) {
                if (entry.graph == nullptr || !camel::runtime::isValid(entry.graph->id())) {
                    continue;
                }
                const std::string key        = camel::runtime::envEntryKey(entry.key);
                const auto [found, inserted] = factGraphKeys.try_emplace(entry.graph->id(), key);
                if (!inserted && key < found->second) {
                    found->second = key;
                }
            }
        }
    }
    // The records a program writes cover the units it declares: its graph closure (the entry's
    // import closure and the prelude) and the units those declarations import (the prelude's type
    // library). A unit another program declared into the same builder is not one of them. The
    // declaration order writes an imported unit's record before its importer's.
    std::unordered_set<const ModuleUnit *> declaredUnits;
    {
        std::vector<const ModuleUnit *> pending(
            programUnits(assembly).begin(),
            programUnits(assembly).end());
        while (!pending.empty()) {
            const ModuleUnit *unit = pending.back();
            pending.pop_back();
            if (unit == nullptr || !declaredUnits.insert(unit).second || unit->module == nullptr) {
                continue;
            }
            for (const camel::core::module::Module *dependency :
                 unit->module->dependencyModules()) {
                if (const auto found = program_->units_.find(dependency);
                    found != program_->units_.end() && found->second != nullptr) {
                    pending.push_back(found->second.get());
                }
            }
        }
    }
    for (ModuleUnit *unit : program_->unitOrder_) {
        if (unit == nullptr || !declaredUnits.contains(unit)) {
            continue;
        }
        auto found = program_->cacheUnits_.find(unit);
        if (found == program_->cacheUnits_.end()) {
            continue;
        }
        auto &info = found->second;
        // Only a miss writes. A record that declared the unit is the unit's record and is not
        // written again: a unit the program never built keeps the record that declared it as it
        // stands, whatever that record carries, and a unit whose body the program built from its
        // source is a miss at that build and writes the whole record there. A unit whose
        // declaration was taken from its record's tags alone asks for nothing more than it was
        // given, so it is not written again either.
        if (info.hit || info.written || info.declaredFromRecord ||
            (info.declaredHit && !unit->built)) {
            continue;
        }
        // The entry module is never written, and its record is not built for the write either: no
        // later program compiles it from the cache.
        const bool isEntry = context_->mainModule() == unit->module;
        if (isEntry) {
            continue;
        }
        // A unit whose body the compiler built had its facts taken in buildFrom. A unit that was
        // declared from its source and never built in this program -- the ambient prelude, a
        // module that is only declared -- is a record with no body segment: the facts it carries
        // are the declared ones frozen at its declaration (templates, catalogue rows and the
        // values its top graph built). finishUnitCache takes those facts as they are, and refuses
        // the record when a declared graph has no built body to match it.
        if (!info.arrangementReady) {
            finishUnitCache(*unit);
            if (!info.arrangementReady) {
                continue;
            }
        }
        // A unit that declares tags is handled after its declarations are known: see the tag
        // guard below, which refuses the record exactly when the record would carry no declaration
        // for those tags.
        if (unit->failed) {
            CAMEL_LOG_INFO_S(
                "Module",
                "Module '{}' is not cached: the unit is in error.",
                unit->module->name());
            continue;
        }
        if (!info.interfaceReady) {
            CAMEL_LOG_INFO_S(
                "Module",
                "Module '{}' is not cached: its interface cannot be built from its exports{}{}.",
                unit->module->name(),
                info.interfaceDetail.empty() ? "" : ": ",
                info.interfaceDetail);
            continue;
        }
        if (!info.effectsReady || info.declaredInterfaceFingerprint.empty()) {
            const std::string why =
                !info.effectsReady && !info.effectsDetail.empty()
                    ? info.effectsDetail
                    : (info.declaredInterfaceFingerprint.empty() && !info.declaredDetail.empty()
                           ? info.declaredDetail
                           : std::string("its bodies' signatures and effects cannot be recorded"));
            CAMEL_LOG_INFO_S("Module", "Module '{}' is not cached: {}.", unit->module->name(), why);
            continue;
        }
        std::string imports;
        if (!importsFingerprintOf(*unit, imports)) {
            CAMEL_LOG_INFO_S(
                "Module",
                "Module '{}' is not cached: an imported unit's interface is not known yet.",
                unit->module->name());
            continue;
        }
        const std::vector<camel::runtime::GraphId> declared = declaredFunctionGraphs(*unit);
        const std::vector<const DraftGraphBuilder *> owned  = ownedGraphs(*unit);
        const std::uint32_t first = declared.empty() ? 0 : graphNumber(declared.front());
        bool contiguous           = true;
        for (std::size_t i = 0; i < declared.size(); ++i) {
            contiguous = contiguous && graphNumber(declared[i]) == first + i;
        }
        // A body carries the unit's declared function graphs (segment 0, in declaration order) and
        // the graphs of the generic instances those graphs need (segment 1, in the order of their
        // instance keys). A unit that owns a graph of neither kind is not cached.
        struct BodyInstance {
            std::string key;
            const ProgramState::GenericInstanceRecord *record = nullptr;
        };
        const auto instanceKeyOf =
            [&](const ProgramState::GenericInstanceRecord &record) -> std::string {
            const std::string fallback =
                unit->module != nullptr && context_ != nullptr
                    ? context_->moduleIdentity(*unit->module)
                    : (unit->module != nullptr ? unit->module->name() : std::string());
            const std::string templateModule =
                record.templateModule != nullptr && context_ != nullptr
                    ? context_->moduleIdentity(*record.templateModule)
                    : fallback;
            return camel::compile::typecheck::encodeInstanceKey(
                templateModule,
                record.templateQualifiedName,
                record.templateSignature,
                record.templateOverload,
                record.typeArgs,
                record.constArgs,
                record.declarationIdentity,
                record.enclosingInstance,
                record.expandedArgs);
        };
        std::vector<BodyInstance> instances;
        std::unordered_set<std::uint32_t> declaredNumbers;
        for (const auto id : declared) {
            declaredNumbers.insert(graphNumber(id));
        }
        std::string shapeWhy;
        bool shaped = contiguous;
        if (!shaped) {
            shapeWhy = "its declared function graphs are not in one stretch";
        }
        // An instance graph belongs to the body of the unit whose code needs it: the declared
        // function graphs and what they reach -- directly or through the instances they name --
        // are the unit's own. An instance the unit owns but none of its declared graphs reaches
        // was asked for by a program while it instantiated this unit's rules (or checked a guard),
        // and belongs to that program's build: the program makes it for its own graphs, and a
        // record that carried it would change with every program that uses the module, though the
        // module's own code is the same.
        std::unordered_set<std::uint32_t> ownedNumbers;
        for (const DraftGraphBuilder *graph : owned) {
            if (!shaped) {
                break;
            }
            if (graph == nullptr) {
                shaped   = false;
                shapeWhy = "it owns a graph with no number";
                break;
            }
            ownedNumbers.insert(graphNumber(graph->graphId()));
            if (declaredNumbers.contains(graphNumber(graph->graphId()))) {
                continue;
            }
            bool isInstance = false;
            if (program_->genericInstanceGraphs_.contains(const_cast<DraftGraphBuilder *>(graph))) {
                for (const ProgramState::GenericInstanceRecord &candidate :
                     program_->genericInstances_) {
                    if (candidate.owner == unit && candidate.graph.get() == graph) {
                        isInstance = true;
                        break;
                    }
                }
            }
            if (!isInstance) {
                shaped   = false;
                shapeWhy = "it owns graph " + std::to_string(graphNumber(graph->graphId())) +
                           ", which is neither a declared function graph nor a generic instance";
                break;
            }
        }
        for (const std::uint32_t number : declaredNumbers) {
            if (!shaped) {
                break;
            }
            const bool isOwned =
                std::any_of(owned.begin(), owned.end(), [number](const DraftGraphBuilder *graph) {
                    return graph != nullptr && graphNumber(graph->graphId()) == number;
                });
            if (!isOwned) {
                shaped   = false;
                shapeWhy = "it does not own its declared function graph " + std::to_string(number);
            }
        }
        // A graph writes inside itself the graphs its source built as its own, and the runtime
        // graph's `subGraphs()` answer (role-0 references) leaves out a nested graph the graph
        // also calls. Walk the compile graphs' lists of the unit's graphs and of every instance
        // the program made, so a nested graph naming another unit's instance is scanned too.
        std::unordered_map<std::uint32_t, const DraftGraphBuilder *> draftOf;
        {
            std::vector<const DraftGraphBuilder *> draftWork;
            for (const DraftGraphBuilder *candidate : owned) {
                if (candidate != nullptr) {
                    draftWork.push_back(candidate);
                }
            }
            for (const ProgramState::GenericInstanceRecord &record : program_->genericInstances_) {
                if (record.graph != nullptr) {
                    draftWork.push_back(record.graph.get());
                }
            }
            while (!draftWork.empty()) {
                const DraftGraphBuilder *draft = draftWork.back();
                draftWork.pop_back();
                if (draft == nullptr ||
                    !draftOf.emplace(graphNumber(draft->graphId()), draft).second) {
                    continue;
                }
                for (const auto &sub : draft->subGraphs()) {
                    if (sub != nullptr) {
                        draftWork.push_back(sub.get());
                    }
                }
            }
        }
        // The instance table holds one graph per key, and the program's graph for an instance is
        // what a body reference names; index the records by that graph.
        std::unordered_map<std::uint32_t, const ProgramState::GenericInstanceRecord *> instanceOf;
        for (const ProgramState::GenericInstanceRecord &candidate : program_->genericInstances_) {
            if (candidate.graph != nullptr &&
                program.graph(candidate.graph->graphId()) != nullptr) {
                instanceOf.emplace(graphNumber(candidate.graph->graphId()), &candidate);
            }
        }
        // The instance graph `graph` names, if the program holds it as a generic instance of any
        // unit (this one or the one that built it for a program's names).
        const auto instanceRecordOf = [&](const camel::runtime::GCGraph *graph)
            -> const ProgramState::GenericInstanceRecord * {
            if (graph == nullptr) {
                return nullptr;
            }
            const auto found = instanceOf.find(graphNumber(graph->id()));
            if (found == instanceOf.end() ||
                program.graph(found->second->graph->graphId()) != graph) {
                return nullptr;
            }
            return found->second;
        };
        std::unordered_set<std::string> known;
        std::unordered_set<std::uint32_t> seen;
        std::vector<const camel::runtime::GCGraph *> work;
        for (const camel::runtime::GraphId id : declared) {
            if (const camel::runtime::GCGraph *graph = program.graph(id); graph != nullptr) {
                work.push_back(graph);
            }
        }
        // A by-name callee (or function value, or rule entry) names an environment-table entry;
        // the table holds the graph the name was bound to in this program. An entry naming a
        // generic instance is followed: the body carries that instance graph so a program that
        // loads this unit without the unit that built it still has the name. A by-value reference
        // to an instance of this unit's graphs is the same need, one step earlier. A reference to
        // a declared graph of this unit is already a root; a reference to another unit's graph
        // that is not an instance is none of this body's business.
        if (shaped) {
            const camel::runtime::EnvTableSet *tables = program.envTables();
            while (!work.empty()) {
                const camel::runtime::GCGraph *graph = work.back();
                work.pop_back();
                if (!seen.insert(graphNumber(graph->id())).second) {
                    continue;
                }
                for (std::size_t ref = 0; ref < graph->refs().size(); ++ref) {
                    const camel::core::SymId name = graph->refName(ref);
                    const camel::runtime::GCGraph *target = nullptr;
                    bool byValue                          = false;
                    if (name != camel::core::kEmptySym) {
                        if (tables == nullptr) {
                            continue;
                        }
                        // The key declares the module whose table owns the entry.
                        const std::string_view entryModule =
                            camel::runtime::envEntryKeyModule(camel::core::symbolText(name));
                        const camel::runtime::EnvTable *ownerTable =
                            entryModule.empty() ? nullptr : tables->table(entryModule);
                        const camel::runtime::EnvEntry *entry =
                            ownerTable != nullptr
                                ? ownerTable->findOwn(camel::core::symbolText(name))
                                : nullptr;
                        if (entry == nullptr || entry->graph == nullptr) {
                            continue;
                        }
                        target = entry->graph;
                    } else {
                        target  = graph->refs()[ref];
                        byValue = true;
                    }
                    if (target == nullptr) {
                        continue;
                    }
                    const ProgramState::GenericInstanceRecord *record = instanceRecordOf(target);
                    if (record == nullptr) {
                        // A by-value reference to another graph of this unit: a declared graph is
                        // a root already, and a nested graph is walked with its parent.
                        if (byValue && ownedNumbers.contains(graphNumber(target->id()))) {
                            work.push_back(target);
                        }
                        continue;
                    }
                    std::string key = instanceKeyOf(*record);
                    if (!known.insert(key).second) {
                        continue;
                    }
                    BodyInstance row;
                    row.key    = std::move(key);
                    row.record = record;
                    instances.push_back(std::move(row));
                    // The instance graph may itself name other units' instances; scan it the
                    // same way, so the closure of named instances is carried.
                    work.push_back(target);
                }
                const auto nested = draftOf.find(graphNumber(graph->id()));
                if (nested != draftOf.end()) {
                    for (const auto &sub : nested->second->subGraphs()) {
                        if (sub == nullptr) {
                            continue;
                        }
                        if (const camel::runtime::GCGraph *child = program.graph(sub->graphId());
                            child != nullptr) {
                            work.push_back(child);
                        }
                    }
                } else {
                    for (const camel::runtime::GraphId child : graph->subGraphs()) {
                        if (const camel::runtime::GCGraph *sub = program.graph(child);
                            sub != nullptr) {
                            work.push_back(sub);
                        }
                    }
                }
            }
        }
        std::sort(
            instances.begin(),
            instances.end(),
            [](const BodyInstance &a, const BodyInstance &b) { return a.key < b.key; });
        if (shaped) {
            for (std::size_t i = 1; i < instances.size(); ++i) {
                if (instances[i].key == instances[i - 1].key) {
                    shaped   = false;
                    shapeWhy = "two of the instances it built have one instance key";
                    break;
                }
            }
        }
        if (shaped && declared.empty() && !instances.empty()) {
            shaped   = false;
            shapeWhy = "it declares no function graph and built generic instances: the body's "
                       "declared segment would be empty";
        }
        if (!shaped) {
            const auto listOf = [](const auto &ids) -> std::string {
                std::string text;
                for (const auto id : ids) {
                    if (!text.empty()) {
                        text += ", ";
                    }
                    text += std::to_string(graphNumber(id));
                }
                return "[" + text + "]";
            };
            std::vector<camel::runtime::GraphId> ownedIds;
            ownedIds.reserve(owned.size());
            for (const DraftGraphBuilder *graph : owned) {
                if (graph != nullptr) {
                    ownedIds.push_back(graph->graphId());
                }
            }
            CAMEL_LOG_INFO_S(
                "Module",
                "Module '{}' is not cached: its graphs are not the declared function graphs and "
                "the generic instances it built ({}; it owns {}, its declarations name {}).",
                unit->module->name(),
                shapeWhy,
                listOf(ownedIds),
                listOf(declared));
            continue;
        }
        camel::compile::cache::UnitCacheKeys keys = info.keys;
        if (keys.source.empty()) {
            keys = camel::compile::cache::keysForUnit(unit->module->path());
        }
        keys.importsFingerprint = imports;
        keys.graphFormatVersion = camel::compile::cache::graphFormatVersion();
        std::string why;
        if (!camel::compile::cache::containerWouldBeReadBack(keys, why)) {
            CAMEL_LOG_INFO_S("Module", "Module '{}' is not cached: {}.", unit->module->name(), why);
            continue;
        }
        // What the unit's record carries, decided in one place below; the tag rows are filled
        // there and read by `baseRecord`.
        std::vector<camel::compile::cache::UnitRecord::TagDecl> tagRows;
        std::vector<camel::compile::cache::UnitRecord::RuleRow> ruleRows;
        std::vector<camel::compile::cache::UnitRecord::ShapeRow> shapeRows;
        const auto baseRecord = [&]() {
            camel::compile::cache::UnitRecord record;
            record.unit                         = context_->moduleIdentity(*unit->module);
            record.interfaceFingerprint         = info.interfaceFingerprint;
            record.declaredInterfaceFingerprint = info.declaredInterfaceFingerprint;
            record.effects                      = info.effects;
            record.imports                      = importFactLines(*unit->module);
            record.tags                         = tagRows;
            record.rules                        = ruleRows;
            record.shapes                       = shapeRows;
            {
                std::vector<ImportClosureRow> closureRows;
                if (importsClosureOf(*unit, closureRows)) {
                    for (const ImportClosureRow &row : closureRows) {
                        record.importUnits.push_back(
                            row.name + '\t' + row.path + '\t' + row.interfaceKey + '\t' +
                            row.arrangementKey);
                    }
                }
            }
            record.declaredInterface = info.declaredInterfaceBytes;
            if (unit->diags != nullptr) {
                for (const camel::core::error::Diagnostic *warning : unit->diags->warnings()) {
                    if (warning != nullptr) {
                        // The diagnostic's whole document, not its sentence: a hit rebuilds the
                        // diagnostic from it and reports it again, with its code, place, help
                        // text and fixes, so the warning a hit prints is the one the compile
                        // made.
                        record.warnings.push_back(warning->toJson());
                    }
                }
            }
            return record;
        };
        // The one place that decides what a unit's record carries: every kind of declaration the
        // unit makes is looked at, and the record is written only when it carries every kind the
        // unit makes, whole. The kinds the record carries are read here too: the tags are rendered
        // into rows first, so a tag whose declaration cannot be written leaves the unit unwritten
        // instead of a record that loses it. A declared function graph the unit did not build
        // here, or a function row the read left to the unit's text, leaves no record at all: a
        // container of declarations alone would describe a build that did not carry the bodies,
        // and over the installed whole record of a build that did it would lose them. A unit that
        // declares no function graph leaves a whole record with an empty body: there are no
        // bodies its declarations are missing.
        //
        // Rules are carried: one `rule` row per rule the unit registers, by the identity its
        // declaration gives it and never by this program's rule table number.
        if (const std::string reason = cacheRecordRefusal(*unit, &tagRows, &ruleRows);
            !reason.empty()) {
            CAMEL_LOG_INFO_S(
                "Module",
                "Module '{}' is not cached: {}.",
                unit->module->name(),
                reason);
            camel::compile::cache::recordCacheMiss(unit->module->name(), reason);
            continue;
        }
        // The shapes of the rules the unit declares, as the context read them from its text: what
        // a module declared from this record answers `Match<rule>` from before the rule's text is
        // read. A shape whose field states a type the record cannot describe is left out: its rule
        // is then read from its text before a `Match` names it.
        {
            camel::compile::RuleMatchTable &shapeTable =
                camel::compile::ruleMatchTableOf(*context_);
            const std::string moduleKey = context_->moduleIdentity(*unit->module);
            for (const camel::compile::RuleMatchShape *shape : shapeTable.ofModule(moduleKey)) {
                camel::compile::cache::UnitRecord::ShapeRow row;
                row.module       = shape->module;
                row.name         = shape->name;
                row.qualified    = shape->qualified;
                row.generic      = shape->generic;
                bool describable = true;
                for (const camel::compile::RuleMatchFieldShape &field : shape->fields) {
                    camel::compile::cache::UnitRecord::ShapeField out;
                    out.name         = field.name;
                    out.kind         = static_cast<std::uint8_t>(field.kind);
                    const bool typed = !shape->generic &&
                                       (field.kind == camel::parse::ast::RuleFieldKind::Const ||
                                        field.kind == camel::parse::ast::RuleFieldKind::Function);
                    if (typed) {
                        std::string detail;
                        if (field.resolved == nullptr || !camel::core::type::encodeStableType(
                                                             field.resolved,
                                                             out.type,
                                                             detail)) {
                            describable = false;
                            break;
                        }
                    }
                    row.fields.push_back(std::move(out));
                }
                if (describable) {
                    shapeRows.push_back(std::move(row));
                }
            }
        }
        std::vector<const camel::runtime::GCGraph *> graphs;
        graphs.reserve(declared.size() + instances.size());
        std::vector<const DraftGraphBuilder *> bodyDrafts;
        bodyDrafts.reserve(declared.size() + instances.size());
        bool present = true;
        for (std::size_t i = 0; i < declared.size(); ++i) {
            const camel::runtime::GCGraph *graph = program.graph(declared[i]);
            if (graph == nullptr) {
                present = false;
                break;
            }
            graphs.push_back(graph);
            const DraftGraphBuilder *draft = nullptr;
            for (const DraftGraphBuilder *candidate : owned) {
                if (candidate != nullptr &&
                    graphNumber(candidate->graphId()) == graphNumber(declared[i])) {
                    draft = candidate;
                    break;
                }
            }
            bodyDrafts.push_back(draft);
        }
        for (const BodyInstance &row : instances) {
            if (!present) {
                break;
            }
            const camel::runtime::GCGraph *graph = program.graph(row.record->graph->graphId());
            if (graph == nullptr) {
                present = false;
                break;
            }
            graphs.push_back(graph);
            bodyDrafts.push_back(row.record->graph.get());
        }
        if (!present) {
            CAMEL_LOG_INFO_S(
                "Module",
                "Module '{}' is not cached: an encoded graph of the unit is not in the program.",
                unit->module->name());
            continue;
        }
        // The graph block records the names of the values a graph captures as text, and a hit turns
        // them back into captures of top-level values. The text the body writes for such a capture
        // is the value's declaration identity (`declarationIdentityText`), not the name a program
        // shows (`module::value`): the identity tells two modules of one name apart, and the reader
        // finds the value by it with one lookup. A graph whose capture is not a top-level value (a
        // function value, or a value of a graph the unit does not carry) has no identity a reader
        // could resolve to the same value, so the unit compiles from source on the next run.
        bool capturesAreValues = true;
        for (std::size_t i = 0; i < bodyDrafts.size() && capturesAreValues; ++i) {
            const auto captured =
                capturedValues_.find(const_cast<DraftGraphBuilder *>(bodyDrafts[i]));
            const std::size_t count =
                captured == capturedValues_.end() ? 0 : captured->second.size();
            const auto names = graphs[i]->captureNames();
            if (count != names.size()) {
                capturesAreValues = false;
                break;
            }
            for (std::size_t k = 0; k < count; ++k) {
                if (!program_->topLevelValues_.contains(captured->second[k].origin) ||
                    captured->second[k].name != camel::core::symbolText(names[k])) {
                    capturesAreValues = false;
                    break;
                }
            }
        }
        if (!capturesAreValues) {
            CAMEL_LOG_INFO_S(
                "Module",
                "Module '{}' is not cached: a graph captures something that is not a top-level "
                "value.",
                unit->module->name());
            continue;
        }
        // The graphs the unit body carries, in unit-local order: its declared graphs (segment 0)
        // and the graphs of its generic instances (segment 1), then the graphs written inside
        // those, in pre-order. A graph written inside another is carried with its owner, in the
        // owner's `subGraphs()` list; a top-level graph that is written inside another (a generic
        // instance built in a body) is carried as itself, at its top-level place.
        const std::size_t topCount = graphs.size();
        struct FlatRow {
            const camel::runtime::GCGraph *graph = nullptr;
            /// The compile graph the runtime graph was built from, when the unit's source is at
            /// hand: its `subGraphs()` list is the one the body records, in the order the source
            /// built it.
            const DraftGraphBuilder *draft = nullptr;
            std::size_t owner              = static_cast<std::size_t>(-1);
            std::uint32_t ordinal          = 0;
            /// The graphs written inside this one, in its `subGraphs()` order, as unit-local ids.
            std::vector<std::size_t> children;
        };
        std::vector<FlatRow> flat;
        flat.reserve(topCount);
        for (std::size_t i = 0; i < topCount; ++i) {
            FlatRow row;
            row.graph = graphs[i];
            row.draft = bodyDrafts[i];
            flat.push_back(row);
        }
        std::unordered_map<std::uint32_t, std::size_t> flatOf;
        flatOf.reserve(topCount);
        for (std::size_t i = 0; i < topCount; ++i) {
            flatOf.emplace(graphNumber(graphs[i]->id()), i);
        }
        std::string flatWhy;
        std::function<bool(std::size_t, std::size_t)> collectNested =
            [&](std::size_t ownerFlat, std::size_t depth) -> bool {
            if (depth > camel::compile::cache::kBodyNestingDepth) {
                flatWhy = "graph " + graphLabelOf(flat[ownerFlat].graph) + " holds graphs " +
                          std::to_string(camel::compile::cache::kBodyNestingDepth) +
                          " deep, deeper than a cached body carries";
                return false;
            }
            // A graph writes inside itself the graphs its source built as its own: the compile
            // graph keeps that list in build order (`DraftGraphBuilder::subGraphs`), the order the
            // body format records. The runtime graph's `subGraphs()` answer reads the role-0
            // references, which leaves out a nested graph the graph also calls; the source list is
            // the one the body carries.
            std::vector<camel::runtime::GraphId> children;
            std::vector<const DraftGraphBuilder *> childDrafts;
            if (flat[ownerFlat].draft != nullptr) {
                const auto &nested = flat[ownerFlat].draft->subGraphs();
                children.reserve(nested.size());
                childDrafts.reserve(nested.size());
                for (const auto &sub : nested) {
                    if (sub == nullptr) {
                        continue;
                    }
                    children.push_back(sub->graphId());
                    childDrafts.push_back(sub.get());
                }
            } else {
                children = flat[ownerFlat].graph->subGraphs();
                childDrafts.assign(children.size(), nullptr);
            }
            std::uint32_t ordinal = 0;
            for (std::size_t c = 0; c < children.size(); ++c) {
                const camel::runtime::GraphId childId = children[c];
                const auto known                      = flatOf.find(graphNumber(childId));
                if (known != flatOf.end()) {
                    flat[ownerFlat].children.push_back(known->second);
                    continue;
                }
                const camel::runtime::GCGraph *child = program.graph(childId);
                if (child == nullptr) {
                    flatWhy = "its " + graphLabelOf(flat[ownerFlat].graph) + " writes graph " +
                              std::to_string(graphNumber(childId)) +
                              " inside itself, and the program does not hold that graph";
                    return false;
                }
                if (flat.size() >= (1u << 20)) {
                    flatWhy =
                        "the unit writes more graphs inside its graphs than a cached body counts";
                    return false;
                }
                const std::size_t self = flat.size();
                FlatRow row;
                row.graph   = child;
                row.draft   = childDrafts[c];
                row.owner   = ownerFlat;
                row.ordinal = ordinal++;
                flat.push_back(row);
                flatOf.emplace(graphNumber(childId), self);
                flat[ownerFlat].children.push_back(self);
                if (!collectNested(self, depth + 1)) {
                    return false;
                }
            }
            return true;
        };
        bool collected = true;
        for (std::size_t i = 0; i < topCount && collected; ++i) {
            collected = collectNested(i, 1);
        }
        // A graph written inside another that captures values needs no name: the value that holds
        // it supplies the captures in capture-port order (a BIND does, and records nothing else),
        // so the body carries the capture types and their order in the graph's closure type and
        // nothing is resolved by name. Only a capture of a top-level value by a top-level graph is
        // a declaration fact -- the identity of the value its graph names -- and it is not mixed
        // with these ports.
        if (!collected) {
            CAMEL_LOG_INFO_S(
                "Module",
                "Module '{}' is not cached: {}.",
                unit->module->name(),
                flatWhy);
            camel::compile::cache::recordCacheMiss(unit->module->name(), flatWhy);
            continue;
        }
        // The text the body writes for a capture of a top-level value: the value's declaration
        // identity (`declarationIdentityText`), which is the identity the unit and its named types
        // carry, plus the value's name. Only a capture of a top-level graph is named this way: a
        // graph written inside another supplies its captures by position (the comment above), so
        // its names stay as the build recorded them. A graph whose captures are not all top-level
        // values keeps the names it recorded; a top-level graph with such a capture was refused
        // above.
        std::unordered_map<const camel::runtime::GCGraph *, std::vector<std::string>>
            captureIdentities;
        for (std::size_t i = 0; i < topCount; ++i) {
            const FlatRow &row = flat[i];
            if (row.draft == nullptr || row.graph == nullptr) {
                continue;
            }
            const auto captured = capturedValues_.find(const_cast<DraftGraphBuilder *>(row.draft));
            const auto names    = row.graph->captureNames();
            if (captured == capturedValues_.end() || names.empty() ||
                captured->second.size() != names.size()) {
                continue;
            }
            std::vector<std::string> identities;
            identities.reserve(names.size());
            bool allValues = true;
            for (const CapturedValue &value : captured->second) {
                const auto top = program_->topLevelValues_.find(value.origin);
                if (top == program_->topLevelValues_.end() || top->second.module == nullptr) {
                    allValues = false;
                    break;
                }
                identities.push_back(
                    camel::core::type::declarationIdentityText(
                        top->second.module,
                        top->second.name));
            }
            if (allValues) {
                captureIdentities.emplace(row.graph, std::move(identities));
            }
        }
        std::vector<const camel::runtime::GCGraph *> unitGraphs;
        unitGraphs.reserve(flat.size());
        for (const FlatRow &row : flat) {
            unitGraphs.push_back(row.graph);
        }
        if (!info.interfaceTypes) {
            info.interfaceTypes = std::make_shared<camel::core::type::StableTypeTableWriter>();
        }
        camel::core::type::StableTypeTableWriter &typeWriter = *info.interfaceTypes;
        std::vector<std::string> operatorUris;
        std::unordered_map<camel::core::OperId, std::uint32_t> operatorIndices;
        const auto &operators = camel::core::OperatorTable::instance();
        camel::runtime::GraphBlockEncodeContext context;
        context.unitGraphs =
            std::span<const camel::runtime::GCGraph *const>(unitGraphs.data(), unitGraphs.size());
        context.unitRoot  = program.root();
        context.typeTable = &typeWriter;
        // A declaration fact's graph outside the unit and its root is written by the table key the
        // program's tables name it by, which a reader resolves through its own tables.
        context.factGraphKey = [&factGraphKeys](camel::runtime::GraphId id) -> std::string {
            const auto found = factGraphKeys.find(id);
            return found != factGraphKeys.end() ? found->second : std::string();
        };
        context.operatorIndex = [&](const std::uint32_t id) -> std::optional<std::uint32_t> {
            if (id >= operators.size()) {
                return std::nullopt;
            }
            const auto found = operatorIndices.find(id);
            if (found != operatorIndices.end()) {
                return found->second;
            }
            const std::string_view uri = operators.uri(id);
            if (uri.empty()) {
                return std::nullopt;
            }
            const auto local = static_cast<std::uint32_t>(operatorUris.size());
            operatorUris.emplace_back(uri);
            operatorIndices.emplace(id, local);
            return local;
        };
        camel::compile::cache::UnitBody body;
        body.unit           = context_->moduleIdentity(*unit->module);
        body.interfaceBytes = info.interfaceBytes;
        // A unit with no function graph records no segment: its body is its interface and nothing
        // else. A unit with declared graphs records the one segment they are in, and a unit that
        // also built generic instances records the second segment their graphs are in.
        const std::size_t segmentZero = declared.size();
        body.segmentCount             = segmentZero == 0 ? 0u : (instances.empty() ? 1u : 2u);
        bool encodedAll               = true;
        // A function value in a graph's static area is written as its environment-table key when
        // the value names its graph by name (graph_block.h, "The static area"): the graph's
        // reference table carries a by-name static entry with that key, and the load resolves the
        // key through the target program, so the value may name a graph of another unit. A value
        // written by value names its graph through the reference entry that holds the graph: the
        // graph has to be one of the unit's graphs the body carries (a declared graph, an instance
        // graph, or a graph written inside one of them), because a hit binds that graph before it
        // builds the value. A value of another unit's program (a transform's graph) has no graph
        // this body carries and is refused with the reason. A function constant carries no
        // captured values: a function value that captures is the node that made it, and a value
        // whose closure has members is refused by the block encoder.
        context.functionConstant = [&](camel::core::rtdata::Object *object,
                                       const camel::core::type::Type *type,
                                       const camel::runtime::GCGraph *&target,
                                       const camel::core::type::TupleType *&closure,
                                       camel::core::SymId &name,
                                       std::string &detail) -> bool {
            const std::string typeText = type != nullptr ? type->toString() : std::string("?");
            if (object == nullptr || object->kind() != camel::core::rtdata::ValueKind::Function) {
                detail =
                    "a static slot of type '" + typeText + "' holds a value that is not a function";
                return false;
            }
            auto *func = static_cast<::Function *>(object);
            target  = func->graph();
            closure = func->closureType();
            name    = func->nameSym();
            if (target == nullptr) {
                detail = "a function value of type '" + typeText + "' names no graph";
                return false;
            }
            if (name == camel::core::kEmptySym && !flatOf.contains(graphNumber(target->id()))) {
                detail = "a function value of type '" + typeText + "' names " +
                         graphLabelOf(target) +
                         ", which is not one of the unit's graphs: a cached unit body carries "
                         "only the unit's declared graphs, its instance graphs and the graphs "
                         "they write inside themselves";
                return false;
            }
            return true;
        };
        std::vector<camel::compile::cache::UnitBodyGraph> records;
        records.resize(flat.size());
        for (std::size_t i = 0; i < flat.size(); ++i) {
            const camel::runtime::GCGraph *graph = flat[i].graph;
            // An `#impl` function's body is a function body like any other here: the block carries
            // its flags and the kernel URI, and the unit's `#impl` declarations are read before the
            // cache question is asked, so the hit adopts the same kernel the source build does and
            // the body it holds is the semantic body the record wrote.
            const auto identities = captureIdentities.find(graph);
            if (identities == captureIdentities.end()) {
                context.captureText = nullptr;
            } else {
                const std::vector<std::string> *texts = &identities->second;
                context.captureText = [texts](
                                          const camel::runtime::GCGraph &,
                                          std::size_t capture,
                                          std::string_view written) -> std::string {
                    return capture < texts->size() ? (*texts)[capture] : std::string(written);
                };
            }
            const camel::runtime::GraphBlockEncoding encoded =
                camel::runtime::encodeGraphBlock(*graph, context);
            if (!encoded.encoded) {
                why        = graphLabelOf(graph) + ": " + encoded.detail;
                encodedAll = false;
                break;
            }
            camel::compile::cache::UnitBodyGraph &record = records[i];
            if (i < topCount) {
                record.segment = i < segmentZero ? 0u : 1u;
                record.localId = static_cast<std::uint32_t>(i < segmentZero ? i : i - segmentZero);
            } else {
                record.segment = 2u;
                record.localId = flat[i].ordinal;
            }
            record.block = encoded.bytes;
            if (record.segment == 1) {
                const ProgramState::GenericInstanceRecord &instance =
                    *instances[record.localId].record;
                record.instanceKey       = instances[record.localId].key;
                record.templateName      = instance.templateName;
                record.templateNamespace = instance.templateNamespace;
                record.instanceName      = instance.instanceName;
                record.qualifiedName     = instance.qualifiedName;
                record.signature         = instance.signature;
                record.closedSignature   = instance.closedSignature;
            }
            // The graph's own subGraphs list, in order: a top-level graph by segment and ordinal,
            // a nested graph by its ordinal in this record's nested list.
            for (const std::size_t child : flat[i].children) {
                if (child < topCount) {
                    record.subGraphs.push_back(
                        {0u,
                         child < segmentZero ? 0u : 1u,
                         static_cast<std::uint32_t>(
                             child < segmentZero ? child : child - segmentZero)});
                } else {
                    record.subGraphs.push_back({1u, 0u, flat[child].ordinal});
                }
            }
            for (std::size_t refIndex = 0; refIndex < graph->refs().size(); ++refIndex) {
                if (const camel::core::SymId name = graph->refName(refIndex);
                    name != camel::core::kEmptySym) {
                    record.callees.push_back(
                        {false,
                         0,
                         0,
                         0,
                         std::string(),
                         std::string(camel::core::symbolText(name))});
                    continue;
                }
                const camel::runtime::GCGraph *held = graph->refs()[refIndex];
                const auto local =
                    held != nullptr ? flatOf.find(graphNumber(held->id())) : flatOf.end();
                if (local == flatOf.end()) {
                    why = "its " + graphLabelOf(graph) + " refers to " + graphLabelOf(held) +
                          ", which is not one of the unit's graphs: a cached unit body carries "
                          "only the unit's declared graphs, its instance graphs and the graphs "
                          "they write inside themselves";
                    encodedAll = false;
                    break;
                }
                const std::size_t target = local->second;
                if (target < topCount) {
                    record.callees.push_back(
                        {false,
                         target < segmentZero ? 0u : 1u,
                         static_cast<std::uint32_t>(
                             target < segmentZero ? target : target - segmentZero),
                         0u,
                         std::string(),
                         std::string()});
                } else {
                    record.callees.push_back(
                        {false,
                         2u,
                         flat[target].ordinal,
                         static_cast<std::uint32_t>(flat[target].owner),
                         std::string(),
                         std::string()});
                }
            }
            if (!encodedAll) {
                break;
            }
        }
        if (encodedAll) {
            // Assemble the records into the body's tree: each graph carries the records of the
            // nested graphs it writes inside itself, in the order its nested list names them.
            std::function<camel::compile::cache::UnitBodyGraph(std::size_t)> takeRecord =
                [&](std::size_t id) -> camel::compile::cache::UnitBodyGraph {
                camel::compile::cache::UnitBodyGraph record = std::move(records[id]);
                for (const std::size_t child : flat[id].children) {
                    if (child >= topCount) {
                        record.nested.push_back(takeRecord(child));
                    }
                }
                return record;
            };
            body.graphs.reserve(topCount);
            for (std::size_t i = 0; i < topCount; ++i) {
                body.graphs.push_back(takeRecord(i));
            }
        }
        if (!encodedAll) {
            CAMEL_LOG_INFO_S("Module", "Module '{}' is not cached: {}.", unit->module->name(), why);
            camel::compile::cache::recordCacheMiss(unit->module->name(), why);
            continue;
        }
        body.operatorTable       = std::move(operatorUris);
        if (getEnvIfSet("CAMEL_TEST_INTERFACE_ROWS").has_value()) {
            checkInterfaceRowFacts(*unit);
            checkInterfaceAuxFacts(*unit);
        }
        body.typeTable           = typeWriter.entries();
        const auto sourceContext = context_ ? context_->sourceContext() : nullptr;
        if (!sourceContext) {
            const std::string reason = "the program has no source context to take origins from";
            CAMEL_LOG_INFO_S(
                "Module",
                "Module '{}' is not cached: {}.",
                unit->module->name(),
                reason);
            camel::compile::cache::recordCacheMiss(unit->module->name(), reason);
            continue;
        }
        if (!camel::compile::cache::attachUnitBodyOrigins(
                body,
                std::span<const camel::runtime::GCGraph *const>(
                    unitGraphs.data(),
                    unitGraphs.size()),
                *sourceContext,
                identityForPath,
                why)) {
            CAMEL_LOG_INFO_S(
                "Module",
                "Module '{}' is not cached: its source origins cannot be recorded: {}.",
                unit->module->name(),
                why);
            camel::compile::cache::recordCacheMiss(
                unit->module->name(),
                "its source origins cannot be recorded: " + why);
            continue;
        }
        const camel::compile::cache::UnitBodyEncoding bodyEncoded =
            camel::compile::cache::encodeUnitBody(body);
        if (!bodyEncoded.encoded) {
            CAMEL_LOG_INFO_S(
                "Module",
                "Module '{}' is not cached: its body cannot be encoded: {}.",
                unit->module->name(),
                bodyEncoded.detail);
            camel::compile::cache::recordCacheMiss(
                unit->module->name(),
                "its body cannot be encoded: " + bodyEncoded.detail);
            continue;
        }
        camel::compile::cache::UnitRecord record = baseRecord();
        // The declared graphs are the body's first segment, one for every function row the record
        // states; the unit's generic instances are the second segment and are not function rows.
        record.functionGraphs                    = static_cast<std::uint32_t>(declared.size());
        record.hasBody                           = true;
        const camel::compile::cache::UnitCacheWrite written = camel::compile::cache::writeUnitCache(
            keys,
            record,
            bodyEncoded.bytes,
            &unitCacheImages());
        if (!written.written) {
            CAMEL_LOG_INFO_S(
                "Module",
                "Module '{}' was not cached: {}.",
                unit->module->name(),
                written.detail);
            camel::compile::cache::recordCacheMiss(
                unit->module->name(),
                "the container was not written: " + written.detail);
            continue;
        }
        info.written = true;
    }
}

void reportCacheBodyLoadFailure(
    const CacheBodyLoadFailure &failure, camel::core::error::Diagnostics &diagnostics) {
    throw diagnostics.of(camel::core::error::SemanticDiag::CacheBodyLoadFailed)
        .commit(failure.unitName(), failure.what());
}

} // namespace camel::compile::gir
