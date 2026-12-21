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
 * The producer reads the program's existing export surface. Generic functions are templates, not
 * graphs, and are left out here; values, tags and operators are not function graphs either. An
 * overload of a name has one entry per signature, so a signature is part of the key rather than a
 * replacement for the others.
 *
 * The interface is part of a unit's own bytes, not a cache key. Its fingerprint is not computed
 * here and no cache key reads these bytes.
 */
#pragma once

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

/// The interface format's version. Raised when a field changes meaning, never when one is added.
inline constexpr std::uint32_t kInterfaceVersion = 1;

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

/// The interface of one unit.
struct UnitInterface {
    /// The exported function graphs, in canonical order: by module, then qualified name, then
    /// signature. `encodeUnitInterface` puts them in that order; a duplicate key is refused.
    std::vector<UnitInterfaceEntry> entries;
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
/// signature; every integer four bytes little-endian; every string a count and its bytes.
UnitInterfaceEncoding encodeUnitInterface(const UnitInterface &iface);

/// The inverse of `encodeUnitInterface`. False when `bytes` is not an interface this format
/// writes, with `detail` naming the entry and field that decided it.
bool decodeUnitInterface(std::string_view bytes, UnitInterface &iface, std::string &detail);

/// The key a loaded unit's export table uses for one entry: the module, the qualified name and the
/// signature, length-prefixed so that no two triples can produce the same key.
std::string
unitExportKey(std::string_view module, std::string_view name, std::string_view signature);

/// Builds a unit's interface from the program's export surface.
///
/// `bodyGraphs` lists the graph ids the body carries, in the body's local id order. Every exported
/// function graph the compiler built for `module` is looked up in that list; an exported function
/// whose graph is not in the body is refused rather than silently dropped, because an interface
/// entry would then name no graph of the unit. The entries are returned in canonical order.
bool unitInterfaceFromExports(
    const camel::core::module::Module &module, const camel::core::module::ProgramExports &exports,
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
bool exportedFunctionSignatures(
    const camel::core::module::Module &module, const camel::core::module::ProgramExports &exports,
    std::vector<ExportedFunctionSignature> &out, std::string &detail);

} // namespace camel::compile::cache