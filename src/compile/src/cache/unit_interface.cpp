// Copyright (c) the OpenCML Organization
// SPDX-License-Identifier: MIT

/*
 * The interface of one unit, as bytes: `unit_interface.h` says what an entry is and why it names a
 * graph by its local id. The bytes are read one field at a time, with every count checked against
 * what remains before it is used, so a truncated or corrupt interface is refused before it can
 * size a vector.
 */

#include "camel/compile/cache/unit_interface.h"

#include "camel/compile/gir/draft_graph_builder.h"
#include "camel/utils/sha256.h"
#include "core/module/entity_internal.h"

#include <algorithm>
#include <cstddef>
#include <string>
#include <utility>

namespace camel::compile::cache {
namespace {

using camel::core::module::ProgramExports;
using camel::core::module::detail::EntityAccess;
using camel::runtime::GraphId;

void putU32(std::string &bytes, std::uint32_t value) {
    for (int shift = 0; shift < 32; shift += 8) {
        bytes.push_back(static_cast<char>((value >> shift) & 0xFFu));
    }
}

void putString(std::string &bytes, std::string_view text) {
    putU32(bytes, static_cast<std::uint32_t>(text.size()));
    bytes.append(text);
}

/// Reads fields out of the bytes, and answers false at the first one that is not there.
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

int entryOrder(const UnitInterfaceEntry &a, const UnitInterfaceEntry &b) {
    if (a.module != b.module) {
        return a.module < b.module ? -1 : 1;
    }
    if (a.name != b.name) {
        return a.name < b.name ? -1 : 1;
    }
    if (a.signature != b.signature) {
        return a.signature < b.signature ? -1 : 1;
    }
    return 0;
}

bool checkEntries(const UnitInterface &iface, std::string &detail) {
    if (iface.entries.size() > kInterfaceEntryCeiling) {
        detail = "the interface counts " + std::to_string(iface.entries.size()) + " entries";
        return false;
    }
    for (std::size_t index = 0; index < iface.entries.size(); ++index) {
        const UnitInterfaceEntry &entry = iface.entries[index];
        if (entry.module.empty()) {
            detail = "interface entry " + std::to_string(index) + " names no module";
            return false;
        }
        if (entry.name.empty()) {
            detail = "interface entry " + std::to_string(index) + " names no function";
            return false;
        }
        if (entry.signature.empty()) {
            detail = "interface entry " + std::to_string(index) + " has no signature";
            return false;
        }
        if (entry.localId >= kInterfaceEntryCeiling) {
            detail = "interface entry " + std::to_string(index) + " names local graph id " +
                     std::to_string(entry.localId) + ", past what this format can number";
            return false;
        }
        if (index == 0) {
            continue;
        }
        const UnitInterfaceEntry &previous = iface.entries[index - 1];
        const int order                    = entryOrder(previous, entry);
        if (order > 0) {
            detail = "interface entry " + std::to_string(index) + " (" + entry.module +
                     "::" + entry.name + ") comes before entry " + std::to_string(index - 1) +
                     " (" + previous.module + "::" + previous.name + ")";
            return false;
        }
        if (order == 0) {
            detail = "interface entries " + std::to_string(index - 1) + " and " +
                     std::to_string(index) + " both name " + entry.module + "::" + entry.name +
                     " with the signature '" + entry.signature + "'";
            return false;
        }
    }
    return true;
}

struct CollectedExport {
    UnitInterfaceEntry entry;
    GraphId graph = camel::runtime::kInvalidGraphId;
};

int templateOrder(const UnitInterfaceTemplate &a, const UnitInterfaceTemplate &b) {
    if (a.module != b.module) {
        return a.module < b.module ? -1 : 1;
    }
    if (a.name != b.name) {
        return a.name < b.name ? -1 : 1;
    }
    if (a.overload != b.overload) {
        return a.overload < b.overload ? -1 : 1;
    }
    if (a.signature != b.signature) {
        return a.signature < b.signature ? -1 : 1;
    }
    return 0;
}

bool checkTemplates(const UnitInterface &iface, std::string &detail) {
    if (iface.templates.size() > kInterfaceEntryCeiling) {
        detail = "the interface counts " + std::to_string(iface.templates.size()) + " templates";
        return false;
    }
    for (std::size_t index = 0; index < iface.templates.size(); ++index) {
        const UnitInterfaceTemplate &tmpl = iface.templates[index];
        if (tmpl.module.empty()) {
            detail = "interface template " + std::to_string(index) + " names no module";
            return false;
        }
        if (tmpl.name.empty()) {
            detail = "interface template " + std::to_string(index) + " names no function";
            return false;
        }
        if (tmpl.overload.empty()) {
            detail = "interface template " + std::to_string(index) + " has no overload ordinal";
            return false;
        }
        if (tmpl.signature.empty()) {
            detail = "interface template " + std::to_string(index) + " has no signature";
            return false;
        }
        if (tmpl.digest.empty()) {
            detail = "interface template " + std::to_string(index) + " has no body digest";
            return false;
        }
        if (tmpl.reached.size() > kInterfaceEntryCeiling) {
            detail = "interface template " + std::to_string(index) + " counts " +
                     std::to_string(tmpl.reached.size()) + " reached facts";
            return false;
        }
        for (std::size_t fact = 0; fact < tmpl.reached.size(); ++fact) {
            if (tmpl.reached[fact].empty()) {
                detail = "interface template " + std::to_string(index) + " has an empty fact " +
                         std::to_string(fact);
                return false;
            }
            if (fact > 0 && !(tmpl.reached[fact - 1] < tmpl.reached[fact])) {
                detail = "interface template " + std::to_string(index) + " holds its fact " +
                         std::to_string(fact) + " out of order";
                return false;
            }
        }
        if (index == 0) {
            continue;
        }
        const UnitInterfaceTemplate &previous = iface.templates[index - 1];
        const int order                       = templateOrder(previous, tmpl);
        if (order > 0) {
            detail = "interface template " + std::to_string(index) + " (" + tmpl.module +
                     "::" + tmpl.name + ") comes before template " + std::to_string(index - 1) +
                     " (" + previous.module + "::" + previous.name + ")";
            return false;
        }
        if (order == 0) {
            detail = "interface templates " + std::to_string(index - 1) + " and " +
                     std::to_string(index) + " both name " + tmpl.module + "::" + tmpl.name +
                     " overload " + tmpl.overload + " with the signature '" + tmpl.signature + "'";
            return false;
        }
    }
    return true;
}

} // namespace

std::string
unitExportKey(std::string_view module, std::string_view name, std::string_view signature) {
    std::string key;
    const std::string_view parts[] = {module, name, signature};
    for (const std::string_view part : parts) {
        key += std::to_string(part.size());
        key.push_back(':');
        key.append(part);
    }
    return key;
}

namespace {

/// One catalogue row as the fingerprint reads it: the fields that count, in their written order.
/// The facts a row states for its rule are part of the row's interface -- a change in them is a
/// change in what the record declares -- so they count beside the name, kind, form and hash. A
/// tag or resource row's facts count the same way: a reader rebuilds the declaration from them,
/// and a change in what the declaration holds is a change in the interface. The kernel fact of a
/// function row counts too: the kernel's URI, signature and declaring module are what tells an
/// importer that a direct call of the function is a call of the kernel (units.cn.md 4.1). The
/// condition text (`when`) is no counted field: it is part of the declaration text the row's
/// hash states. A value row's build facts (its type entry, its initializer and whether it writes
/// its type) are the value's body, not its declaration: a change there moves the value's own
/// container and not the declared interface, as the row's hash and the inferred fact already
/// say. The type, structure and signature facts of a type or function row follow its declaration
/// text and an import change, which the counted fields already name.
std::string catalogueRowForFingerprint(const std::string &row) {
    std::vector<std::string_view> fields;
    std::size_t begin = 0;
    while (begin < row.size()) {
        std::size_t end = row.find(' ', begin);
        if (end == std::string::npos) {
            end = row.size();
        }
        fields.emplace_back(row.data() + begin, end - begin);
        begin = end + 1;
    }
    bool valueRow = false;
    for (const std::string_view field : fields) {
        if (field.starts_with("kind=")) {
            valueRow = field == "kind=value";
            break;
        }
    }
    std::string out;
    for (const std::string_view field : fields) {
        const bool valueBuildFact = field.starts_with("value=") || field.starts_with("type=") ||
                                    field.starts_with("init=") || field.starts_with("data=") ||
                                    field.starts_with("declared=");
        const bool counted = !(valueRow && valueBuildFact) &&
                             (field.starts_with("names=") || field.starts_with("kind=") ||
                              field.starts_with("forms=") || field.starts_with("hash=") ||
                              field.starts_with("load=") || field.starts_with("uri=") ||
                              field.starts_with("sig=") || field.starts_with("arity=") ||
                              field.starts_with("with=") || field.starts_with("struct=") ||
                              field.starts_with("enum=") || field.starts_with("native=") ||
                              field.starts_with("alias=") || field.starts_with("type=") ||
                              field.starts_with("fields=") || field.starts_with("variants=") ||
                              field.starts_with("on=") || field.starts_with("params=") ||
                              field.starts_with("typeparams=") || field.starts_with("fparams=") ||
                              field.starts_with("aliases=") || field.starts_with("mods=") ||
                              field.starts_with("members=") || field.starts_with("impl=") ||
                              field.starts_with("impluri=") || field.starts_with("implsig=") ||
                              field.starts_with("implmod=") || field.starts_with("implrun="));
        if (counted) {
            if (!out.empty()) {
                out += ' ';
            }
            out.append(field);
        }
    }
    return out;
}

void putFingerprintFact(std::string &text, const std::string &fact) {
    text += std::to_string(fact.size());
    text.push_back(':');
    text += fact;
    text.push_back(';');
}

} // namespace

std::string interfaceFingerprintText(const UnitInterface &iface) {
    std::string text;
    // Entries by module, qualified name and signature.
    std::vector<const UnitInterfaceEntry *> entries;
    entries.reserve(iface.entries.size());
    for (const UnitInterfaceEntry &entry : iface.entries) {
        entries.push_back(&entry);
    }
    std::sort(entries.begin(), entries.end(), [](const auto *a, const auto *b) {
        return entryOrder(*a, *b) < 0;
    });
    std::vector<std::string> lines;
    for (const UnitInterfaceEntry *entry : entries) {
        lines.push_back("entry " + entry->module + " " + entry->name + " " + entry->signature);
    }
    // Templates by module, qualified name, overload and signature; the digest is the fact.
    std::vector<const UnitInterfaceTemplate *> templates;
    templates.reserve(iface.templates.size());
    for (const UnitInterfaceTemplate &tmpl : iface.templates) {
        templates.push_back(&tmpl);
    }
    std::sort(templates.begin(), templates.end(), [](const auto *a, const auto *b) {
        return templateOrder(*a, *b) < 0;
    });
    for (const UnitInterfaceTemplate *tmpl : templates) {
        lines.push_back(
            "template " + tmpl->module + " " + tmpl->name + " " + tmpl->overload + " " +
            tmpl->signature + " " + tmpl->digest);
    }
    // The catalogue rows' counted fields, and the inferred facts whole.
    for (const std::string &row : iface.declarations.rows) {
        lines.push_back("decl " + catalogueRowForFingerprint(row));
    }
    for (const std::string &fact : iface.declarations.inferred) {
        lines.push_back("inferred " + fact);
    }
    std::sort(lines.begin(), lines.end());
    for (const std::string &line : lines) {
        putFingerprintFact(text, line);
    }
    return text;
}

std::string interfaceFingerprintOf(const UnitInterface &iface) {
    return "sha256:" + camel::utils::sha256Hex(interfaceFingerprintText(iface));
}

UnitInterfaceEncoding encodeUnitInterface(const UnitInterface &iface) {
    UnitInterfaceEncoding answer;
    if (iface.entries.size() > kInterfaceEntryCeiling) {
        answer.detail = "the interface counts " + std::to_string(iface.entries.size()) + " entries";
        return answer;
    }
    UnitInterface sorted = iface;
    std::sort(
        sorted.entries.begin(),
        sorted.entries.end(),
        [](const UnitInterfaceEntry &a, const UnitInterfaceEntry &b) {
            return entryOrder(a, b) < 0;
        });
    std::sort(
        sorted.templates.begin(),
        sorted.templates.end(),
        [](const UnitInterfaceTemplate &a, const UnitInterfaceTemplate &b) {
            return templateOrder(a, b) < 0;
        });
    for (UnitInterfaceTemplate &tmpl : sorted.templates) {
        std::sort(tmpl.reached.begin(), tmpl.reached.end());
        tmpl.reached.erase(
            std::unique(tmpl.reached.begin(), tmpl.reached.end()),
            tmpl.reached.end());
    }
    if (!checkEntries(sorted, answer.detail)) {
        return answer;
    }
    if (!checkTemplates(sorted, answer.detail)) {
        return answer;
    }
    std::string &bytes = answer.bytes;
    bytes.reserve(64);
    putString(bytes, kInterfaceMagic);
    putU32(bytes, kInterfaceVersion);
    putU32(bytes, static_cast<std::uint32_t>(sorted.entries.size()));
    for (const UnitInterfaceEntry &entry : sorted.entries) {
        putString(bytes, entry.module);
        putString(bytes, entry.name);
        putString(bytes, entry.signature);
        putU32(bytes, entry.localId);
    }
    putU32(bytes, static_cast<std::uint32_t>(sorted.templates.size()));
    for (const UnitInterfaceTemplate &tmpl : sorted.templates) {
        putString(bytes, tmpl.module);
        putString(bytes, tmpl.name);
        putString(bytes, tmpl.overload);
        putString(bytes, tmpl.signature);
        putString(bytes, tmpl.digest);
        putU32(bytes, static_cast<std::uint32_t>(tmpl.reached.size()));
        for (const std::string &fact : tmpl.reached) {
            putString(bytes, fact);
        }
    }
    const UnitDeclarationsEncoding facts = encodeUnitDeclarations(sorted.declarations);
    if (!facts.encoded) {
        answer.detail = "the declaration facts cannot be encoded: " + facts.detail;
        return answer;
    }
    putString(bytes, facts.bytes);
    answer.encoded = true;
    return answer;
}

bool decodeUnitInterface(std::string_view bytes, UnitInterface &iface, std::string &detail) {
    iface = UnitInterface{};
    Cursor cursor(bytes);
    std::string magic;
    if (!cursor.text(magic)) {
        detail = "the interface ends before its magic";
        return false;
    }
    if (magic != kInterfaceMagic) {
        detail = "the interface does not start with its magic";
        return false;
    }
    std::uint32_t version = 0;
    if (!cursor.u32(version)) {
        detail = "the interface ends before its version";
        return false;
    }
    if (version != kInterfaceVersion) {
        detail = "interface version " + std::to_string(version) + ", and this build reads " +
                 std::to_string(kInterfaceVersion);
        return false;
    }
    std::uint32_t count = 0;
    if (!cursor.u32(count)) {
        detail = "the interface ends before its entry count";
        return false;
    }
    if (count > kInterfaceEntryCeiling) {
        detail = "the interface counts " + std::to_string(count) + " entries";
        return false;
    }
    iface.entries.resize(count);
    for (std::uint32_t index = 0; index < count; ++index) {
        UnitInterfaceEntry &entry = iface.entries[index];
        if (!cursor.text(entry.module) || !cursor.text(entry.name) ||
            !cursor.text(entry.signature) || !cursor.u32(entry.localId)) {
            detail = "the interface ends inside entry " + std::to_string(index);
            return false;
        }
    }
    // Bytes written before the template section existed end here: they are an older interface,
    // not a corrupt one, and the unit is compiled from source.
    std::uint32_t templates = 0;
    if (!cursor.u32(templates)) {
        detail = "the interface ends before its template count";
        return false;
    }
    if (templates > kInterfaceEntryCeiling) {
        detail = "the interface counts " + std::to_string(templates) + " templates";
        return false;
    }
    iface.templates.resize(templates);
    for (std::uint32_t index = 0; index < templates; ++index) {
        UnitInterfaceTemplate &tmpl = iface.templates[index];
        std::uint32_t facts         = 0;
        if (!cursor.text(tmpl.module) || !cursor.text(tmpl.name) || !cursor.text(tmpl.overload) ||
            !cursor.text(tmpl.signature) || !cursor.text(tmpl.digest) || !cursor.u32(facts)) {
            detail = "the interface ends inside template " + std::to_string(index);
            return false;
        }
        if (facts > kInterfaceEntryCeiling) {
            detail = "interface template " + std::to_string(index) + " counts " +
                     std::to_string(facts) + " reached facts";
            return false;
        }
        tmpl.reached.resize(facts);
        for (std::uint32_t fact = 0; fact < facts; ++fact) {
            if (!cursor.text(tmpl.reached[fact])) {
                detail = "the interface ends inside template " + std::to_string(index) + " fact " +
                         std::to_string(fact);
                return false;
            }
        }
    }
    // Every interface this format writes carries its declaration facts; bytes that end before
    // them are an older interface and are read as a miss.
    std::string declarations;
    if (!cursor.text(declarations)) {
        detail = "the interface ends before its declaration facts";
        return false;
    }
    if (!decodeUnitDeclarations(declarations, iface.declarations, detail)) {
        return false;
    }
    if (!cursor.atEnd()) {
        detail = "the interface ends before its bytes do";
        return false;
    }
    if (!checkEntries(iface, detail)) {
        return false;
    }
    if (!checkTemplates(iface, detail)) {
        return false;
    }
    return true;
}

bool unitInterfaceFromExports(
    const camel::core::module::Module &module, std::string_view moduleKey,
    const ProgramExports &exports, std::span<const GraphId> bodyGraphs, UnitInterface &iface,
    std::string &detail) {
    iface = UnitInterface{};
    std::vector<CollectedExport> collected;
    bool failed = false;
    std::string why;
    exports.forEachExportedEntity(
        module,
        [&](const ::Reference &ref, const camel::core::module::entity &ent) {
            if (failed) {
                return;
            }
            auto addGraph = [&](const EntityAccess::graph_handle_t &handle) {
                if (failed || !handle) {
                    return;
                }
                auto graph =
                    std::static_pointer_cast<camel::compile::gir::DraftGraphBuilder>(handle);
                if (!graph || graph->funcType() == nullptr) {
                    failed = true;
                    why    = "the export '" + ref.toString() + "' of module '" + module.name() +
                             "' has a graph this build cannot read";
                    return;
                }
                const GraphId graphId = graph->graphId();
                if (!camel::runtime::isValid(graphId)) {
                    failed = true;
                    why    = "the export '" + ref.toString() + "' of module '" + module.name() +
                             "' has no graph id";
                    return;
                }
                CollectedExport one;
                one.entry.module    = std::string(moduleKey);
                one.entry.name      = ref.toString();
                one.entry.signature = graph->funcType()->toString();
                one.graph           = graphId;
                collected.push_back(std::move(one));
            };
            if (EntityAccess::isGraphSet(ent)) {
                const EntityAccess::graph_set_ptr_t &graphs = EntityAccess::graphSet(ent);
                if (graphs != nullptr) {
                    for (const EntityAccess::graph_handle_t &graph : *graphs) {
                        addGraph(graph);
                    }
                }
            }
            if (!failed && EntityAccess::isDecoratedGraph(ent)) {
                addGraph(EntityAccess::decoratedGraph(ent));
            }
        });
    if (failed) {
        detail = why;
        return false;
    }
    std::sort(
        collected.begin(),
        collected.end(),
        [](const CollectedExport &a, const CollectedExport &b) {
            return entryOrder(a.entry, b.entry) < 0;
        });
    for (std::size_t index = 1; index < collected.size(); ++index) {
        if (entryOrder(collected[index - 1].entry, collected[index].entry) == 0) {
            detail = "the export surface of module '" + module.name() + "' names '" +
                     collected[index].entry.name + "' twice with the signature '" +
                     collected[index].entry.signature + "'";
            return false;
        }
    }
    iface.entries.reserve(collected.size());
    for (const CollectedExport &one : collected) {
        std::uint32_t localId = 0;
        bool found            = false;
        for (std::size_t index = 0; index < bodyGraphs.size(); ++index) {
            if (bodyGraphs[index] == one.graph) {
                localId = static_cast<std::uint32_t>(index);
                found   = true;
                break;
            }
        }
        if (!found) {
            detail = "the export surface of module '" + module.name() + "' names '" +
                     one.entry.name + "' with the signature '" + one.entry.signature +
                     "', and its graph is not one of the body's graphs";
            return false;
        }
        UnitInterfaceEntry entry = one.entry;
        entry.localId            = localId;
        iface.entries.push_back(std::move(entry));
    }
    const UnitInterfaceEncoding check = encodeUnitInterface(iface);
    if (!check.encoded) {
        detail = check.detail;
        return false;
    }
    return true;
}

bool exportedFunctionSignatures(
    const camel::core::module::Module &module, const ProgramExports &exports,
    std::vector<ExportedFunctionSignature> &out, std::string &detail) {
    out.clear();
    bool failed = false;
    std::string why;
    exports.forEachExportedEntity(
        module,
        [&](const ::Reference &ref, const camel::core::module::entity &ent) {
            if (failed) {
                return;
            }
            auto addGraph = [&](const EntityAccess::graph_handle_t &handle) {
                if (failed || !handle) {
                    return;
                }
                auto graph =
                    std::static_pointer_cast<camel::compile::gir::DraftGraphBuilder>(handle);
                if (!graph || graph->funcType() == nullptr) {
                    failed = true;
                    why    = "the export '" + ref.toString() + "' of module '" + module.name() +
                             "' has a graph this build cannot read";
                    return;
                }
                out.push_back({module.name(), ref.toString(), graph->funcType()->toString()});
            };
            if (EntityAccess::isGraphSet(ent)) {
                const EntityAccess::graph_set_ptr_t &graphs = EntityAccess::graphSet(ent);
                if (graphs != nullptr) {
                    for (const EntityAccess::graph_handle_t &graph : *graphs) {
                        addGraph(graph);
                    }
                }
            }
            if (!failed && EntityAccess::isDecoratedGraph(ent)) {
                addGraph(EntityAccess::decoratedGraph(ent));
            }
        });
    if (failed) {
        detail = why;
        return false;
    }
    std::sort(
        out.begin(),
        out.end(),
        [](const ExportedFunctionSignature &a, const ExportedFunctionSignature &b) {
            if (a.module != b.module) {
                return a.module < b.module;
            }
            if (a.name != b.name) {
                return a.name < b.name;
            }
            return a.signature < b.signature;
        });
    for (std::size_t index = 1; index < out.size(); ++index) {
        const ExportedFunctionSignature &previous = out[index - 1];
        const ExportedFunctionSignature &current  = out[index];
        if (previous.module == current.module && previous.name == current.name &&
            previous.signature == current.signature) {
            detail = "the export surface of module '" + module.name() + "' names '" + current.name +
                     "' twice with the signature '" + current.signature + "'";
            return false;
        }
    }
    return true;
}

} // namespace camel::compile::cache