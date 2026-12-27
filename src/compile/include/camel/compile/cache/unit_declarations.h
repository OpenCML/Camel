// Copyright (c) the OpenCML Organization
// SPDX-License-Identifier: MIT

/*
 * The declaration facts of a unit's interface: what an importer reads of the unit's top-level
 * declarations without the source. A unit whose facts are complete can be declared from its
 * interface alone; `declarable` says whether this unit's facts are complete, and a unit whose
 * declaration is outside the facts (a decorated function, a rule, a type other than the plain
 * forms) is not declarable and is compiled from its source as before.
 *
 * The facts are canonical text lines, one fact each, grouped by the part of the interface they
 * belong to. A line is a kind word, the qualified name, and the fields the reader of that fact
 * reads, written `key=value` separated by single spaces in the order the writer writes them; a
 * value that carries spaces is written last. The bytes are the fields: every non-constant part
 * of an interface fingerprint is bytes here, so a changed fact moves every importer's key, and a
 * source position or a comment is not a fact and is not written. The format puts each group's
 * lines in order and keeps one of a repeated line, as the template reached facts are.
 *
 * The source-slice facts (a `when` condition, a generic declaration's signature) carry what the
 * reader needs to parse that one declaration later: its span in the unit's source file, the
 * namespace block it stands in, the `using` bindings in effect there, the hash of the declaration
 * text, and the names it reaches with what each resolves to. The span is written, and is not part
 * of the fingerprint: see `unit_interface.h`.
 */

#pragma once

#include <cstdint>
#include <string>
#include <string_view>
#include <vector>

namespace camel::compile::cache {

/// The magic the declaration facts start with, eight bytes of ASCII, then the format's version.
inline constexpr std::string_view kDeclarationsMagic = "CAMELCMD";

/// The declaration facts' format version. Raised when a field changes meaning, never when one is
/// added.
inline constexpr std::uint32_t kDeclarationsVersion = 2;

/// The declaration facts of one unit.
struct UnitDeclarations {
    /// Whether the unit's declarations are all in these facts: a unit whose flag is clear is
    /// declared from its source and its facts are only what the writer could read.
    bool declarable = false;
    /// The top-level names an importer reads: kind, qualified name, whether the export list
    /// names the name, and the flags the reader needs (a `when` clause, parameter defaults). An
    /// unexported declaration nobody reaches is no part of the interface.
    std::vector<std::string> names;
    /// The export list's entries: the form of each exported name.
    std::vector<std::string> exports;
    /// The closed signatures of the unit's exported plain function declarations: the line
    /// `function <name> exported=<0|1> type=<hex of the stable FunctionType> sig=<written
    /// signature>`. The stable type is the one the declared graph is built with; the written
    /// signature is the same type as the report shows it.
    std::vector<std::string> functions;
    /// The type declarations.
    std::vector<std::string> types;
    /// The top-level values and compile-time constants.
    std::vector<std::string> values;
    /// The tags the unit declares and the tag uses on its declarations.
    std::vector<std::string> tags;
    /// The body-less declarations (operators and passes) and the operator facts a load replays.
    std::vector<std::string> natives;
    /// The declarations whose facts are a source slice parsed on first use.
    std::vector<std::string> slices;
};

/// The facts as bytes, or the reason they have none.
struct UnitDeclarationsEncoding {
    bool encoded = false;
    std::string bytes;
    std::string detail;
};

/// The facts as bytes: magic, version, the declarable flag, then one section per group (a count
/// and its lines). Every group is written in canonical order and without repeats; a fact that is
/// empty or does not sort after the one before it is refused, so two equal facts write one byte
/// string.
UnitDeclarationsEncoding encodeUnitDeclarations(const UnitDeclarations &declarations);

/// The inverse of `encodeUnitDeclarations`. False when `bytes` is not facts this format writes.
bool decodeUnitDeclarations(
    std::string_view bytes, UnitDeclarations &declarations, std::string &detail);

} // namespace camel::compile::cache
