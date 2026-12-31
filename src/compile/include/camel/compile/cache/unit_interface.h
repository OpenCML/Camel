// Copyright (c) the OpenCML Organization
// SPDX-License-Identifier: MIT

/*
 * The interface a unit's body carries: the exported function graphs of one module, each named by
 * the module it belongs to, its qualified name and its signature, and pointing at its graph in the
 * body that carries it.
 *
 * The interface is a list of entries in a canonical order, with a magic and a version in front. An
 * entry names a graph by its id inside the unit, never by a program number: a body is loaded into
 * programs that number their graphs in different orders, and the name is the identity that does
 * not move. The module is written with every entry because a name alone is not a unit's identity:
 * two modules may export the same qualified name and signature, and their graphs are different.
 *
 * The producer reads the program's existing export surface. An overload of a name has one entry per
 * signature, so a signature is part of the key rather than a replacement for the others; values,
 * tags and operators are not function graphs either.
 *
 * After the function graphs comes the unit's generic templates: a generic function is not a graph
 * of the unit (its instances are built by the units that call it), yet the declaration, body
 * included, is what an importer compiles its instances against. Each exported template carries the
 * digest of its declaration as a name-resolved declaration -- its GCT without positions, with the
 * interface facts of the declarations its names reach (an unexported function, value or type the
 * template reaches is in the interface too, under the name it cannot be written by) -- and a group
 * of templates that reach each other is one digest. A template body that changed while the
 * signature stood still is a different template, and every importer's key moves. The reached facts
 * are carried beside the digest so that a reader can see what the digest was taken over; the
 * digest is the one field the fingerprint reads.
 *
 * After the templates come the unit's declaration facts (`unit_declarations.h`): one catalogue row
 * per declaration the interface carries and the facts inferred for them. The facts are a
 * versioned block of their own; an interface that ends before them is an older one and is read as
 * a miss.
 *
 * The interface is part of a unit's own bytes, not a cache key. The fingerprint is not the hash of
 * these bytes: it is the hash of the projection `interfaceFingerprintText` writes, which leaves out
 * what the interface carries but does not count (a declaration's position, its namespace,
 * `using` bindings, the relations its row states and the hash of the text a reader parses). No
 * cache key reads these bytes.
 */
#pragma once

#include "camel/compile/cache/unit_declarations.h"
#include "camel/core/graph_id.h"
#include "camel/core/module/module.h"

#include <cstdint>
#include <span>
#include <string>
#include <string_view>
#include <vector>

namespace camel::compile::cache {

/// The magic an interface starts with, eight bytes of ASCII, then the format's version.
inline constexpr std::string_view kInterfaceMagic = "CAMELCMI";

/// The interface format's version. Raised when a field changes meaning, never when one is added;
/// version 3 carries the declaration catalogue and inferred facts after the template section, so
/// the bytes of an earlier interface end before them and are read as a miss; version 4 names an
/// entry's module, and the templates' module key, by the module's identity
/// (`Context::moduleIdentity`) rather than by its name, so two same-named modules are two units.
inline constexpr std::uint32_t kInterfaceVersion = 4;

/// A count of interface entries, and a bound on the local graph ids they name, that a corrupt
/// count or id may not exceed. It is a limit on what a reader will allocate, not on what a module
/// may export.
inline constexpr std::uint32_t kInterfaceEntryCeiling = 1u << 20;

/// One exported function graph of the unit.
struct UnitInterfaceEntry {
    /// The module the function belongs to: the unit's module key.
    std::string module;
    /// The function's qualified name inside `module`, with any namespace it was declared in.
    std::string name;
    /// The function's signature: the parameters, the parameter names, the result type and the
    /// effects the signature records. Parameter names are part of it because a caller may name
    /// them at the call.
    std::string signature;
    /// The graph's id inside the body the interface belongs to.
    std::uint32_t localId = 0;
};

/// One exported generic template of the unit: the declaration an importer builds its instances
/// from.
struct UnitInterfaceTemplate {
    /// The module the template belongs to: the unit's module key.
    std::string module;
    /// The template's qualified name inside `module`, with any namespace it was declared in.
    std::string name;
    /// The template's ordinal among the same name and declared signature of its module: the
    /// overload identity its instances are keyed by.
    std::string overload;
    /// The template's declared signature: parameters, result and the resources it names.
    std::string signature;
    /// The digest of the declaration as a name-resolved declaration: the template's GCT without
    /// positions (so comments and spacing are not in it) and the facts of the declarations its
    /// names reach. A group of templates that reach each other shares one digest.
    std::string digest;
    /// The interface facts of the declarations this template's body reaches that the module does
    /// not export, each one line; a template that reaches another carries that template's digest
    /// here as well. `encodeUnitInterface` puts them in order and keeps one of a repeated line.
    std::vector<std::string> reached;
};

/// The interface of one unit.
struct UnitInterface {
    /// The exported function graphs, in canonical order: by module, then qualified name, then
    /// signature. `encodeUnitInterface` puts them in that order; a duplicate key is refused.
    std::vector<UnitInterfaceEntry> entries;
    /// The exported generic templates, in canonical order: by module, qualified name, overload and
    /// signature. A duplicate key is refused.
    std::vector<UnitInterfaceTemplate> templates;
    /// The unit's declaration catalogue and inferred facts: one row for each top-level declaration
    /// the interface carries and the facts a consumer reads that the declaration does not write.
    UnitDeclarations declarations;
};

/// An interface as bytes, or the reason it has none.
struct UnitInterfaceEncoding {
    bool encoded = false;
    std::string bytes;
    /// One line saying why the interface cannot be encoded: an empty field, a local id past the
    /// ceiling, or one function signature named twice.
    std::string detail;
};

/// The interface as bytes, in canonical form: entries sorted by module, qualified name and
/// signature, then the templates sorted by module, qualified name, overload and signature, each
/// with its reached facts sorted; every integer four bytes little-endian; every string a count and
/// its bytes. A template section that is empty is written as a count of zero, so bytes without one
/// are an older format and are refused by `decodeUnitInterface` rather than guessed at. The
/// declaration facts come last, as the bytes `encodeUnitDeclarations` writes for them.
UnitInterfaceEncoding encodeUnitInterface(const UnitInterface &iface);

/// The inverse of `encodeUnitInterface`. False when `bytes` is not an interface this format
/// writes, with `detail` naming the entry and field that decided it.
bool decodeUnitInterface(std::string_view bytes, UnitInterface &iface, std::string &detail);

/// The canonical text the interface fingerprint is the hash of: the entries (module, name and
/// signature), the templates (module, name, overload, signature and digest) and the declaration
/// facts' fingerprint fields, each fact length-prefixed and in canonical order. The catalogue rows
/// enter with their names, kind, export forms, fingerprint text hash and load flag only: the
/// position, the namespace, the `using` bindings, the parsed text's hash and the relations a row
/// states (`deps`, `calls`, `kernels`, `rule`, `side`) are no part of the fingerprint. The
/// inferred facts enter whole.
std::string interfaceFingerprintText(const UnitInterface &iface);

/// The interface's fingerprint: `sha256:` and the hash of `interfaceFingerprintText`.
std::string interfaceFingerprintOf(const UnitInterface &iface);

/// The key a loaded unit's export table uses for one entry: the module, the qualified name and the
/// signature, length-prefixed so that no two triples can produce the same key.
std::string
unitExportKey(std::string_view module, std::string_view name, std::string_view signature);

/// Builds a unit's interface entries from the program's export surface. The templates are not a
/// function graph and are not read here: the builder that holds the unit's declaration tree fills
/// `templates` after this call.
///
/// `bodyGraphs` lists the graph ids the body carries, in the body's local id order. Every exported
/// function graph the compiler built for `module` is looked up in that list; an exported function
/// whose graph is not in the body is refused rather than silently dropped, because an interface
/// entry would then name no graph of the unit. The entries are returned in canonical order.
///
/// `moduleKey` is the module's key in the program (`Context::moduleIdentity`): the file the module
/// resolves to, never its name, so two same-named modules have separate entries. It is the key the
/// body names its unit by, which `decodeUnitBody` and `linkUnitBodyIntoProgram` check each entry
/// against. `exports` is asked for its export view of the module (which the table builds for this
/// program on first ask), so it is not const: the view belongs to the program's table.
bool unitInterfaceFromExports(
    const camel::core::module::Module &module, std::string_view moduleKey,
    camel::core::module::ProgramExports &exports,
    std::span<const camel::runtime::GraphId> bodyGraphs, UnitInterface &iface, std::string &detail);

/// One exported function's signature as a tool reads it: the module, the qualified name and the
/// signature text (parameters, result and the resources the body settled to). This is the same
/// reading `UnitInterfaceEntry::signature` carries, without the body's local graph id, for a tool
/// that records an interface baseline beside its source rather than in the module cache.
struct ExportedFunctionSignature {
    std::string module;
    std::string name;
    std::string signature;
};

/// Every exported function graph of `module`, in canonical order (module, name, signature). Generic
/// functions and values are not function graphs and are left out, as in `unitInterfaceFromExports`.
/// `exports` is asked for its export view, as there.
bool exportedFunctionSignatures(
    const camel::core::module::Module &module, camel::core::module::ProgramExports &exports,
    std::vector<ExportedFunctionSignature> &out, std::string &detail);

} // namespace camel::compile::cache