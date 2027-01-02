// Copyright (c) the OpenCML Organization
// SPDX-License-Identifier: MIT

/*
 * The declaration facts of a unit's interface: the catalogue of the unit's top-level declarations
 * an importer reads, and the facts inferred for them.
 *
 * The catalogue lists one declaration per line, and only the declarations that are part of the
 * interface: the exported ones, those a generic reaches (exported or not), and those a load has to
 * register (a rule, a `#ruleset` type, a decorated declaration). A declaration that is neither
 * exported nor reached is no part of the interface and has no line here.
 *
 * A line names the declarations the declaration text binds (`names`), the kind of each (`kind`),
 * the export form of each (`forms`), the byte range its text occupies in the unit's source
 * (`span`), the hash of the text that is the fingerprint's (`hash`), the hash of the text a reader
 * parses for it (`text`), the namespace path it stands in (`ns`), the `using` bindings in effect
 * there (`using`), and whether a load has to parse it (`load`).
 *
 * A native declaration's row also states the type facts the unit can state for it: the URI its
 * `from` clause names (`uri`), the index of its signature in the unit's type table (`sig`, the same
 * table a body's types are written in and the same stable description), and the operand counts of
 * its call form (`arity`, `with`); a rule's row carries the condition it applies under as the
 * text's hex (`when`) and whether that condition applies to the root function (`whenroot`). The
 * index is 1 based, of the type table's entry; index 0 is "no type". A row whose declaration writes
 * none of these fields carries none of them, and a declaration whose signature names a type
 * variable or whose rule applies under a condition is stated plain and read from its source span.
 *
 * An ordinary declaration's row also states the facts of its declaration where it can. A
 * non-generic function states the index of its closed signature (`sig`, the same table a native
 * declaration's signature names). A function with a `#impl` kernel states that as an interface
 * fact (units.cn.md 4.1): the kernel's name as the function writes it (`impl`), the URI of the
 * rule of the kernel's declaration that the function's signature selects (`impluri`), that rule's
 * signature entry (`implsig`, the same table), the identity of the module that declares the
 * kernel (`implmod`), and whether that rule is the function's executor (`implrun`: `1` when the
 * rule runs a call of the function, `0` when the rule's condition narrows it and the function runs
 * its body). The five fields are stated together or not at all; a kernel rule with no fixed
 * signature states no signature, and the row is then plain and read from its source span. A type
 * states one of: `native=1`, a native type's identity; a
 * local non-generic struct (`struct=1`, its fields as `fields`: `name:index` items separated by
 * commas, `-` for none); a local non-generic enum (`enum=1`, its variants as `variants`: items
 * separated by `;`, each `name:u` for a unit variant, `name:t:index,index` for a tuple variant or
 * `name:s:field=index,field=index` for a struct variant); or an alias (`alias=1`, its target entry
 * as `type`). A top-level value states its type entry (`type`), its constant (`data`: one of
 * `b:0`, `b:1`, `i32:<decimal>`, `i64:<decimal>`, `f32:<8 hex digits>`, `f64:<16 hex digits>`,
 * `s:<hex>`) or `init=none` when it has no initializer, and `declared=1` when it declares its type.
 * A declaration whose facts cannot be stated stays a plain row and is read from its source span.
 *
 * A tag or resource declaration's row also states the facts of its declaration instead of its
 * text. A tag's row carries the places it applies to (`on`, the words `func`, `type`, `field`,
 * `nodes`, `param` in that order, `-` for none), its parameters (`params`: `name:kind` items
 * separated by `;`, the kind one of `value`, `function`, `type-parameter`, `unresolved`; a `value`
 * parameter names the entry of its type in the unit's type table as a third segment, 1 based, the
 * same table a signature index names), its type parameters (`typeparams`), the function type
 * parameters its condition selects (`fparams`), the member tags of an alias group (`aliases`), its
 * condition (`when`, the text's hex) and whether that condition applies to the root function
 * (`whenroot`, always 0: a tag declaration lowers to no node). A resource's row carries its
 * modifiers (`mods`, the source words in the order `unordered`, `idempotent`, `overwriting`,
 * `readonly`, `observed`, `exclusive`, `-` for none) and the members of its group (`members`). The
 * written type text is not a field: a reader renders a value parameter's type from the table entry.
 * A declaration whose facts cannot be stated stays a plain row and is read from its source span.
 *
 * A row states the relations its declaration stands in: the names its text writes, split by what
 * the text does with them (`deps`: the names of the unit's declared rows the text names, a
 * declaration's, an operator's or a pass's; `calls`: the operator names the text calls; `kernels`:
 * the kernel names its `#impl` tags write), and the rule declaration whose value or generated side
 * it is (`rule`, with `side` one of `lhs`, `rhs`, `when` on a generated side). The reader takes
 * the pending rows a lookup reads from these stated relations and the rows' spans and kinds; it
 * never scans a row's text for them.
 *
 * A plain declaration's text hash is taken over its tokens in order, each followed by a newline:
 * the comments and the white space between them are no part of it (units.cn.md 4.2: positions and
 * comments are not part of the interface fingerprint). A template (a generic function) and a rule
 * are the exception: their text hash is taken over the raw source text of the declaration, because
 * the positions a template's instance records and a rule's sides have are relative to their
 * declaration, and a newline added to it moves every such position (units.cn.md 4.2). `text` and
 * `hash` are the same for every declaration except a value whose fingerprint is its type.
 *
 * What is the declaration text: for a non-generic function its head only (`func`, name, type
 * parameters, parameters with their defaults, the result and the `when` condition: the text before
 * the body's `{`), so that a body change moves no fingerprint; for every other declaration (a
 * type, a generic function, a body-less declaration, a tag, a resource, a rule) the whole
 * declaration text. A top-level value is the exception the interface names: its fingerprint text
 * is its type (or its whole text when it is a compile-time constant a caller folds in), while the
 * text a reader parses is always the whole declaration.
 *
 * The row's span, its parsed text's hash and the relations it states (`deps`, `calls`, `kernels`,
 * `rule`, `side`) are carried by the interface but are no part of the fingerprint (they are
 * grouped with the parser's other inputs, the namespace and the `using` bindings). The relations
 * say which pending rows one lookup reads together; they are not a fact the unit declares. The
 * fingerprint counts a row's `names`, `kind`, `forms`, `hash` and `load`, the facts its row states
 * (a native declaration's type facts, a tag's or resource's declaration facts), and every inferred
 * fact.
 *
 * The inferred facts (`inferred`) are what a declaration does not write and a consumer reads:
 * the result type a body inferred, the effect summary, the arrangement fact, the top-level values a
 * function reaches and the type of an exported top-level value. They are canonical text lines, one
 * fact each; an inferred type is the stable type's hex.
 *
 * The rows and the inferred lines are canonical: sorted, without repeats, one fact a line. The
 * interface fingerprint is taken over a projection of them (see `unit_interface.h`): the position,
 * the namespace, the `using` bindings and the parsed text's hash are carried by the interface but
 * are no part of the fingerprint.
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
/// added. Version 3 is the catalogue and the inferred facts, a native declaration's row naming its
/// signature by the stable description's hex. Version 5: a row's `sig` is an index into the unit's
/// type table, which the record carries with the rows, and the row states the URI and call form of
/// a native declaration; a record written before it is read from the unit's source. Version 6: a
/// tag's or resource's row states the facts of its declaration (`on`, `params`, `typeparams`,
/// `fparams`, `aliases`, `when` for a tag; `mods`, `members` for a resource), and a `params` item
/// names a value parameter's type by its entry in the unit's type table. Version 7: an ordinary
/// declaration's row states its facts -- a non-generic function's signature entry, a type's
/// structure or native identity or alias type entry, a value's type entry and its scalar constant
/// -- so the unit's declarations can be read without its source; a record written before it is
/// read from the unit's source. Version 8: the read side reads a tag's and resource's declaration
/// from the row's facts, and a record's operator and pass rows state their rule in any module.
/// Version 9: every row that can state its declaration states it -- a generic operator's open
/// signature, a function's signature, a type's structure, a value's type and constant -- and the
/// read side holds the rows a declaration model cannot state in the pending store, reading the
/// group of a name at its first lookup; a record written before it is read from the unit's source.
/// Version 10: a row states the relations of its declaration -- the names its text writes
/// (`deps`, `calls`, `kernels`) and the rule declaration it is part of, with its side (`rule`,
/// `side`) -- so the read side closes a lookup's pending rows on stated relations instead of
/// scanning their text; a record written before it is read from the unit's source.
/// Version 11: a row states the slice its declaration is parsed from (`slice`), the writer reading
/// the end off the syntax tree: a function row's span names its head and its slice carries the
/// body, so the read side parses the recorded bounds instead of finding the body in the text. A
/// record written before it is read from the unit's source.
inline constexpr std::uint32_t kDeclarationsVersion = 11;

/// The declaration facts of one unit.
struct UnitDeclarations {
    /// The catalogue: one line per declaration the interface carries, its fields written
    /// `key=value` and separated by single spaces.
    std::vector<std::string> rows;
    /// The inferred facts: the result type, effect summary, arrangement fact, reached top-level
    /// values and value types a declaration does not write.
    std::vector<std::string> inferred;
};

/// The facts as bytes, or the reason they have none.
struct UnitDeclarationsEncoding {
    bool encoded = false;
    std::string bytes;
    std::string detail;
};

/// The facts as bytes: magic, version, then the catalogue rows and the inferred facts (a count and
/// its lines each). Every group is written in canonical order and without repeats; a fact that is
/// empty or does not sort after the one before it is refused, so two equal facts write one byte
/// string.
UnitDeclarationsEncoding encodeUnitDeclarations(const UnitDeclarations &declarations);

/// The inverse of `encodeUnitDeclarations`. False when `bytes` is not facts this format writes.
bool decodeUnitDeclarations(
    std::string_view bytes, UnitDeclarations &declarations, std::string &detail);

} // namespace camel::compile::cache
