// Copyright (c) the OpenCML Organization
// SPDX-License-Identifier: MIT

/*
 * The container a compiled unit is cached in: the read side, and the switch that turns both sides
 * off.
 *
 * The module cache (`docs/design/modules/cache.cn.md`) puts a compiled unit -- the graph of
 * one file of a program -- into a file beside the source, so that a second compile of the tree
 * reads what the first wrote instead of parsing and building the file again. This header owns the
 * container's read side: its magic and format version, the keys a cached unit is valid under, and
 * the answer a loader gets -- a unit, or the reason there is none.
 *
 * The keys are the four the design lists, in the order a read compares them: the source (its size
 * and time first, its digest only when either moved), the interface fingerprints of the units it
 * imports, the front end's own build fingerprint, and the graph format version with the front-end
 * options. A cached unit is used only when all four agree, and the reading names the first that did
 * not.
 *
 * The write side is here too, as one function: `writeUnitCache`. It is called on a miss, by the
 * stage that has just compiled the unit, and it never reports an error -- a cache that cannot be
 * written is a miss next time and nothing more.
 *
 * What a cache read does not do is load the body. The loading core is in `unit_body_load.h` and
 * `unit_link.h`: it decodes a body's blocks, numbers them in a program, and links a unit's graphs
 * to an existing root and to the units already loaded, and fills the unit's exports from its
 * interface. The graph builder (`Builder`) is the reader that takes a `Hit`: it asks for the key
 * after the module's declarations and imports are known, skips the unit's function bodies, and
 * loads the body at the same graph numbers before the program runs. A unit whose top level holds
 * values is not written as a body by this slice and is compiled from its source; a container that
 * carries a body is a `Hit` only when this build can load it (`unitBodyLoadable`).
 * `readBackUnit` answers what the container on its own says.
 */
#pragma once

#include "camel/compile/cache/unit_body.h"
#include "camel/core/error/diagnostics.h"
#include "camel/core/resource_types.h"

#include <cstdint>
#include <memory>
#include <string>
#include <string_view>
#include <vector>

namespace camel::compile::cache {

/// The magic a cache file starts with, eight bytes of ASCII, followed by one space and the format
/// version. A file that does not start with it is not a cache file, whatever else it holds.
inline constexpr std::string_view kMagic = "CAMELCMC";

/// The container's version. Raised when a field changes meaning, never when one is added; a file
/// of another version is a miss, not an error, because the next compile rewrites it. Version 2
/// adds the unit's import statements, the closure of units those imports reach and the interface
/// bytes its declarations had to the record; a version-1 container carries none of them and is a
/// miss. Version 3 has the record say whether the container carries the unit's bodies: a
/// version-2 record said nothing of it, and a container whose record stood for a unit the compile
/// only declared was read as a hit whose functions had no body. A version-2 container is a miss
/// whatever it holds. Version 4 has the record carry the rules a unit registers, each by its
/// module, its name in that module, its operand count and the operator head URIs the declaration
/// resolved to, never by a rule table number: another program numbers its rules otherwise. A
/// version-3 record carries none of them and is a miss, since a rule-declaring unit was never
/// written under it. Version 5 has the record area binary (`kRecordMagic` and `kRecordVersion`)
/// instead of lines of text; a version-4 container's record is text and is a miss. Version 6 lists
/// a generic instance's type arguments and its name in the order the declaration writes them; a
/// version-5 record's instance keys and names were in the order a call bound them, and both are
/// part of the record, so a version-5 container is a miss.
inline constexpr std::uint32_t kFormatVersion = 6;

/// The magic the record area starts with and the record format's own version, one little-endian
/// u32 after it. The record is a format of its own inside the container: its bytes are read after
/// the header's `record` count and before the unit's body, and its version moves with the fields it
/// carries, so a reader names the magic or the version it cannot read rather than guessing at
/// bytes. It is the container's version that decides whether a file is asked about at all; this
/// one says what the bytes inside it are.
inline constexpr std::string_view kRecordMagic = "CAMELCMR";
/// Version 2 adds each declared graph's result alias and allocation to its effect: the two facts
/// of a body's footprint a function type does not carry, which a caller reads when a hit left the
/// body unbuilt -- and whether the graph reaches an atomic region, which the caller's `do atomic`
/// block reads the same way. A version-1 record carries none of them and is a miss, because a hit
/// that answered "fresh" for a result it never recorded dropped writes through it. Version 3 adds
/// the shapes of the rules the unit declares: what `Match<rule>` is built from, so a module
/// declared from its record answers the match records of its rules before their text is read;
/// its declaration rows also carry the slice each declaration is parsed from
/// (`kDeclarationsVersion` 11).
inline constexpr std::uint32_t kRecordVersion = 3;

/// The line `payload <bytes>` counts: a container with nothing after the header carries no unit.
inline constexpr std::uint64_t kNoPayload = 0;

/// Everything a cached unit is valid under. A field left empty or at `-1` was never computed, and
/// a read that needs it answers `KeyUnavailable` rather than guessing it agrees.
struct UnitCacheKeys {
    /// Where the unit's source is. The cache file sits beside it; see `unitCachePath`.
    std::string source;
    /// The source's size and last-write time, in the filesystem's own ticks. They are compared and
    /// never interpreted -- a tick has no meaning outside the clock that produced it, which is the
    /// point: a copy made elsewhere does not agree by accident.
    std::int64_t sourceSize          = -1;
    std::int64_t sourceModifiedTicks = -1;
    /// The content digest: `camel::utils::sha256Hex` of the source's bytes, which is the spelling
    /// the writer stores. `writeUnitCache` takes it from the source while it writes, on the thread
    /// that writes the container, so that the read which meets a moved size or time compares it
    /// instead of compiling, and a hit on an unchanged stamp reads no source at all. A caller
    /// that already has it may hand it over; `readUnitCache` computes it from the source when it
    /// was left empty.
    std::string sourceDigest;
    /// The interface fingerprints of the units this one imports: what a unit's importers must see
    /// unchanged for the stored graph to mean the same thing.
    std::string importsFingerprint;
    /// The front end's own build fingerprint: the compiler's revision, whether the tree was dirty,
    /// the fingerprint of its sources and the options it was built with (`build-info.json`).
    std::string compilerFingerprint;
    /// The graph format's version and a hash of the front-end options. Two fields that belong to
    /// one key: a graph read back under another format or another set of options is not the graph
    /// the writer meant.
    std::uint32_t graphFormatVersion = 0;
    std::uint32_t optionsHash        = 0;
};

/// What a cached unit records about itself, apart from its frozen body.
///
/// What a unit produces, as `docs/design/modules/cache.cn.md` ("于是每个单位的产出是") lists
/// it:
/// its own top-level segment and function graphs, the generic instances it asked for, and one
/// interface -- the exported functions' signatures with their inferred result types, the effect
/// summary, the module-level values their function bodies reach transitively, and the bodies of
/// generic functions, which the importer instantiates for itself. A reference to another unit is
/// never an id here: it is written as a module and a qualified name, and the loader is what turns
/// the ids inside a unit into the program's.
///
/// The warnings are carried because a load from the cache must print them exactly as the compile
/// that filled the cache did; a library that warned once and then went silent would make the
/// cache's presence observable (`docs/design-principles.cn.md` §14.3).
/// What one of a unit's declared function graphs became after its body was built, for the facts a
/// declaration does not already carry: the resources the body was measured to reach, the exit type
/// its body inferred, and whether a call of the body can be arranged freely. The declaration's
/// interface is what a hit compares with; these are what the hit applies to the unit's declarations
/// before anyone reads them, so a caller sees the same signatures after a hit as after a cold
/// compile, and a body graph whose function signature the body changed finds its type in the
/// process's type table when the body is loaded.
///
/// The resources are `encodeUnitResources`' bytes, opaque to the record; `signature` is the
/// post-body closed signature the body's graph block names; `exitType` is the mangled post-body
/// exit type, kept only when it differs from the declaration's. One entry is written for every
/// declared function graph, exported or not. `freelyArranged` is what the body's call order rests
/// on: the body holds no chain statement and reaches only bodies that hold none either. A caller
/// asks this before the hit's body can be built, so the record carries the answer with the effects
/// instead of leaving a caller to read an unbuilt body as not freely arranged.
///
/// `result` and `allocates` are the other two facts a body carries and a declaration does not
/// (docs/design/evaluation/resources.cn.md 6): where the graph's return value comes from and what
/// it allocates. A caller that reaches the callee while its body is still unbuilt reads them from
/// here; without them the call's result would read as newly made, and a write through it would be
/// dropped from the caller's reach (the hot compile of a cross-module `pick` that returns an
/// argument lost its write). They are `encodeUnitGraphResult`'s and `encodeUnitGraphAllocates`'
/// bytes; every body record writes every fact for every declared graph, and a record that does
/// not name one is not a hit (the unit compiles from its source). Both enter the record's
/// interface facts and the arrangement fingerprint an importer keys on, as the freely arranged
/// flag does.
struct UnitGraphEffect {
    /// The graph's id inside the unit's body, as the interface names it.
    std::uint32_t localId = 0;
    bool exitTypeChanged  = false;
    bool freelyArranged   = false;
    std::string signature;
    std::string exitType;
    std::string resources;
    /// Where the body's return value comes from (`ResultAlias`), as bytes.
    std::string result;
    /// What the body allocates, if anything (`Resource`), as bytes.
    std::string allocates;
    /// Whether the body, or a function one of its direct calls names followed transitively, holds
    /// an atomic region. `settleAtomicBlock` asks this of a callee whose body the hit left unbuilt;
    /// without the bit, a cache hit lost the nested `do atomic` diagnostic the cold compile makes.
    bool reachesAtomic = false;
};

/// The resource signature as bytes, one canonical encoding that only this file reads. It is a
/// record field, not part of the interface format; a value that is not one this encoding writes is
/// refused by the decoder.
bool encodeUnitResources(
    const camel::core::sem::ResourceSignature &resources, std::string &bytes, std::string &detail);
bool decodeUnitResources(
    std::string_view bytes, camel::core::sem::ResourceSignature &resources, std::string &detail);

/// Where a graph's return value comes from, as `UnitGraphEffect::result` carries it: the alias kind
/// and its operand, two bytes, with the operand `0xFF` when the kind names none. A value that does
/// not name an operand for a kind that names one, or is not two bytes, is refused by the decoder.
bool encodeUnitGraphResult(
    const camel::core::sem::ResultAlias &result, std::string &bytes, std::string &detail);
bool decodeUnitGraphResult(
    std::string_view bytes, camel::core::sem::ResultAlias &result, std::string &detail);
/// What a graph allocates, as `UnitGraphEffect::allocates` carries it: one flag byte and, when it
/// allocates, the resource's class and name. Empty bytes name nothing: a record that does not
/// carry the fact is not a hit; a value that does not start with a 0 or 1 flag, or names a class
/// this build does not know, is refused.
bool encodeUnitGraphAllocates(
    const std::optional<camel::core::sem::Resource> &allocates, std::string &bytes,
    std::string &detail);
bool decodeUnitGraphAllocates(
    std::string_view bytes, std::optional<camel::core::sem::Resource> &allocates,
    std::string &detail);

struct UnitRecord {
    /// The unit's name: the file's stem, which is the module's name -- the only source of it.
    std::string unit;
    /// The interface's fingerprint: the number an importer's cache keys on for the declarations
    /// this unit exports. An importer's `imports` key also carries the arrangement facts of this
    /// unit's declared function graphs, because a caller's graph depends on them as well.
    std::string interfaceFingerprint;
    /// The fingerprint of the interface the unit's declarations had before their bodies were
    /// built. A hit compares this with the interface the source declares now; the interface in the
    /// body is the one after the bodies, and its fingerprint is `interfaceFingerprint`.
    std::string declaredInterfaceFingerprint;
    /// What the unit's declared function graphs became after their bodies were built, one per
    /// declared graph in local id order. A container that names neither this nor the declaration
    /// fingerprint is a record-only container from before the read-back side and is not a hit.
    std::vector<UnitGraphEffect> effects;
    /// How many top-level segments and function graphs the unit's body holds. Both are counts of
    /// the body this record describes, and both are 0 until the body is written.
    std::uint32_t topLevelSegments = 0;
    std::uint32_t functionGraphs   = 0;
    /// Whether the container carries the unit's bodies: every function the unit declares has its
    /// body in the payload. A unit that declares no function has none to need, so its body record
    /// carries the flag as well. False is the declaration-only record: it stands for the unit at
    /// its declaration -- its declarations, its interface -- and no read that needs a function
    /// body may take it; such a read is a miss and compiles the unit from its source.
    bool hasBody = false;
    /// One compile-time parameter of a tag a unit declares, as the module declared it and as the
    /// declaring module resolved it: `name` and `type` are the declaration's text; `kind` is
    /// `camel::core::tag::ParamTypeKind` (0 Value, 1 Function, 2 TypeParameter, 3 Unresolved), and
    /// `valueType` is the stable description of the resolved type when `kind` is Value (empty
    /// otherwise). A reader of the tag reads the resolved kind and type from the declaring module,
    /// so a tag declared from a record carries both.
    struct TagParam {
        std::string name;
        std::string type;
        std::uint8_t kind = 3;
        std::string valueType;
    };
    /// One tag a unit declares (`camel::core::tag::Decl`): its name as the module writes it, where
    /// it may be written (`Positions`), whether the module exports it, the type parameters and the
    /// function type parameters its condition selects, the condition as written, the members of a
    /// group tag, and its compile-time parameters. A record carries the tag declarations because a
    /// module whose declarations are its tags alone has no interface to declare them from: the
    /// record is its only declaration. A record is written only when every declared tag is
    /// carried.
    struct TagDecl {
        std::string ident;
        std::uint8_t on = 0;
        bool exported   = false;
        std::vector<std::string> typeParams;
        std::vector<std::string> functionTypeParams;
        std::string when;
        std::vector<std::string> aliases;
        std::vector<TagParam> params;
    };
    std::vector<TagDecl> tags;
    /// One rule a unit registers, carried by its identity and never by its rule table number: the
    /// unit's module key (`Context::moduleIdentity` of the module that declares it), the rule's
    /// name in that module, the head the declaration writes, whether that head is an operator
    /// token, how many operands it takes, and the operator URIs the head resolved to (one for a
    /// single operator, the group's entries for a spelling that names several). A rule's number is
    /// the order the program that registers it gives its rules, so it is not a fact another program
    /// can read: the reader checks each row against the rules the unit declares in this program,
    /// and the hit registers those rules again from their declarations under this program's
    /// numbers. A record whose rows are not the rules the module declares is not a hit.
    struct RuleRow {
        std::string module;
        std::string name;
        std::string head;
        bool operatorHead   = false;
        std::uint32_t arity = 0;
        std::vector<std::string> operatorUris;
    };
    std::vector<RuleRow> rules;
    /// One parameter of a rule as its `Match<rule>` record carries it: the name the declaration
    /// gave it, the kind the declaration read (`RuleFieldKind`: 0 Value, 1 Const, 2 Function,
    /// 3 Pack, 4 Body), and -- for a field whose type the declaration states (a `const`
    /// parameter, or a function parameter of a non-generic rule) -- the stable description of
    /// the type. A shape the parse read files its fields here as the record's declaration of
    /// what `Match<rule>` holds.
    struct ShapeField {
        std::string name;
        std::uint8_t kind = 0;
        std::string type;
    };
    /// The shape of one rule the unit declares: its name, the name its declaration qualified it
    /// as, the module identity of the declaring module, whether the rule is generic, and its
    /// fields in parameter order. A module declared from its record installs these shapes in its
    /// context's rule shape table, so a `Match<rule>` a later module names is answered from the
    /// record; a reader of the shape never parses the rule's text for it.
    struct ShapeRow {
        std::string module;
        std::string name;
        std::string qualified;
        bool generic = false;
        std::vector<ShapeField> fields;
    };
    std::vector<ShapeRow> shapes;
    /// The generic instances the unit asked for, each named "template entity + type arguments",
    /// as that page defines the key. Sorted and without repeats when rendered, so that two records
    /// of the same unit compare equal.
    std::vector<std::string> genericInstances;
    /// The compiler warnings the unit's compile produced, in the order it produced them, each one
    /// the document `Diagnostic::toJson` wrote for it. The reader hands them back unchanged;
    /// `decodeWarningDocument` turns one back into the diagnostic, and adding it to the unit's
    /// diagnostics container is the loader's job.
    std::vector<std::string> warnings;
    /// The unit's `import` statements as it was written, in order: each the full module path (with
    /// its `::` namespace part), its `as` name if any, and its named refs as the local name and the
    /// name taken from the module, tab-separated in one line (`import` / `as` / `local` / `remote`
    /// fields). The read before the source is parsed resolves these and replays the imports without
    /// the AST.
    std::vector<std::string> imports;
    /// The units those imports reach, directly or through their own imports: one tab-separated
    /// line per unit with its module name, its source path, the fingerprint of the interface it
    /// exports and the fingerprint of its arrangement facts. The read before the source is parsed
    /// checks the current closure against these rows before it trusts the record.
    std::vector<std::string> importUnits;
    /// The interface bytes the unit's declarations had before its bodies were built, as the body
    /// carries the post-body interface. The read before the source is parsed declares the module
    /// from these facts; every later read recomputes the declared interface and compares its
    /// fingerprint with `declaredInterfaceFingerprint`.
    std::string declaredInterface;
};

/// The record as the container stores it: `kRecordMagic`, one little-endian u32 version, then the
/// fields in a fixed order, each string as a little-endian u32 length and its bytes (no escaping
/// and no hex), each count as a u32 and each flag as one byte holding 0 or 1: `unit`, the
/// interface fingerprint, the declared interface fingerprint, one entry per declared function graph
/// (`localId`, the exit-type-changed flag, signature, exit type, resources, the freely-arranged
/// flag), `topLevelSegments`, `functionGraphs`, `hasBody`, the tags (ident, position, exported
/// flag, the type parameters and function type parameters, the condition, the aliases and the
/// parameters, each with its name, type, kind and value type, sorted by ident), the rules (module,
/// name, head, the operator-head flag, arity and the operator URIs, sorted as `describeUnitRecord`
/// sorts them), the rule shapes (module, name, qualified name, the generic flag, and the fields:
/// each with its name, kind and the stable description of its type, sorted by module and name),
/// the generic instances (sorted and without repeats), the warnings in the order they
/// were produced, the import statements, the units those imports reach, and the declared interface
/// bytes. The bytes after the version are all the record holds: a reader refuses trailing bytes.
std::string renderUnitRecord(const UnitRecord &record);

/// The inverse of `renderUnitRecord`. False when the bytes are not a record this format writes --
/// another magic or version, a field or count that runs past the end, a flag other than 0 or 1, a
/// tag that breaks the tag invariants, or bytes after the last field; a caller treats that as a
/// miss, never as a partial record.
bool parseUnitRecord(std::string_view text, UnitRecord &record);

/// The record as a reader reads it: one `name value` line per field, one `effect` line per declared
/// function graph, then one `instance` line per generic instance and one `warning` line per
/// warning. The import statements and the units they reach are one `import` and one `import-unit`
/// line each, the declared interface is its bytes in hex, and a line's `%`, newlines, carriage
/// returns and tabs are written as `%25`, `%0A`, `%0D` and `%09`; the effect's signature, exit
/// mangle and resource bytes are hex, so a record always occupies whole lines. The effect line's
/// sixth field is the freely-arranged flag, 0 or 1. The `bodies` line says whether the payload
/// carries the unit's bodies (`1`) or the record stands for the declared unit alone (`0`). One
/// `tag` line carries one tag declaration the unit makes: every field of it is hex (or `-` for an
/// empty one) so a tag's written condition or parameter type, which may hold spaces, is one token;
/// the line is `tag <ident> <on> <exported> <type-param count> <hex...> <function-type-param
/// count> <hex...> <when> <alias count> <hex...> <param count> <name> <type> <kind> <value type>`
/// per parameter; the exported flag says whether the module exports the tag (`1`) or keeps it to
/// itself (`0`). One `rule` line carries one rule the unit registers, by identity: `rule <module>
/// <name> <head> <operator head> <arity> <URI count> <URI...>`, every text field hex (or `-` for
/// an empty one), sorted by module, name, operand count, head URIs, head and operator-head flag, so
/// that two records of the same unit's rules are one line each and no rule table number appears.
/// This is the form `camel-unitcache` prints; the container holds the binary record above.
std::string describeUnitRecord(const UnitRecord &record);

/// What a write did, and one line saying why when it wrote nothing.
struct UnitCacheWrite {
    bool written = false;
    std::string detail;
};

class UnitCacheImages;

/// Writes the container for `keys`, `record` and the unit's own bytes at `unitCachePath`: under the
/// cache root when one was named, `__cmc__/<stem>.cmc` beside the source otherwise, through a
/// temporary file renamed over the old one, so that a reader never sees a half-written container
/// and two processes writing the same unit cannot corrupt it. Called on a miss only.
///
/// A container already on disk that holds exactly the bytes this write would write (the header,
/// the record and the body) is not rewritten: the answer says the container is there, the file and
/// its time stay as they are, and an image the caller holds for the source stays valid. A unit
/// rebuilt to the same record and body therefore leaves the file it found, where a rewrite would
/// have moved the file's time for no change and made the next read compare the source's content
/// digest where the unchanged time alone would have kept it unread.
///
/// `images` is the context's set of container images (`UnitCacheImages`), when the caller keeps
/// one. A write that replaces the container on disk drops the source's image, so the next read of
/// the unit opens the file again; the caller's own context is the only one whose images the write
/// touches, and a write that found the bytes already there drops nothing.
///
/// `body` is the unit body as `unit_body.h` formats it, and it is written after the record; an
/// empty one writes `payload 0`, which is a container with a record and no unit. A body that is not
/// that format is refused rather than written, because a reader that cannot parse it would answer a
/// miss and the bytes would be worse than useless.
///
/// It never throws and never reports an error: the caller has just compiled the unit and has the
/// right answer either way, a cache that cannot be written is a miss next time, and a run may not
/// fail over an optimization's bookkeeping. The switch covers both sides -- with it off nothing is
/// read and nothing is written.
UnitCacheWrite writeUnitCache(
    const UnitCacheKeys &keys, const UnitRecord &record, const std::string &body = {},
    UnitCacheImages *images = nullptr);

/// Whether a container written under `keys` would ever be read back, and when it would not, the one
/// sentence naming the key that stops it. A writer asks this before it writes: a container whose
/// keys this build cannot compare can never be taken, so writing it leaves a file that looks like a
/// cache and is not one -- a read next time spends a read to learn what the writer already knew.
///
/// The answer is a question about the keys, not about a switch: a build that computes every key
/// writes, and a build that does not says which one it is missing.
bool containerWouldBeReadBack(const UnitCacheKeys &keys, std::string &why);

/// Whether a unit of this kind may be cached at all: the entry module is not, because it is the
/// file that changes most and recompiling it is cheap, while a run of a tree of small test programs
/// would leave one cache file beside each (`docs/design/modules/cache.cn.md`).
bool unitIsCacheable(bool isEntry);
enum class UnitCacheOutcome {
    /// The file is there, every key agrees, and it carries a unit body this build can load
    /// (`unitBodyLoadable`). The graph builder loads its function graph blocks at the unit's graph
    /// numbers instead of compiling its bodies from source.
    Hit,
    /// The file is there and every key agrees; it carries the unit's record and no body this build
    /// can load. The source is compiled and the record is what a later writer can use. A
    /// declaration-only record (its `hasBody` false) is this outcome: it answers for the unit at
    /// its declaration and no read that needs a function body may take it.
    RecordOnly,
    /// The switch is off: neither read nor written.
    Disabled,
    /// No cache file where this read looked: the ordinary first compile.
    NoFile,
    /// The file is there and cannot be opened or read.
    Unreadable,
    /// It is not a cache file.
    BadMagic,
    /// A cache file of another container version.
    BadVersion,
    /// Every key parsed, and one of them disagrees: the first that did is named in `detail`.
    KeyMismatch,
    /// A key this read needs was never computed for this read: a caller that has not filled the
    /// imports' fingerprints, or a key this build cannot state.
    KeyUnavailable,
    /// Every key parsed and agreed, and the record's own facts do not read back: its rows, the
    /// types and signatures they name, the constants and defaults they state, the facts of its
    /// tags and resources, or the consistency of its fingerprints, body and effects. The record is
    /// no record either the declaration read or the body read takes; the unit comes from its
    /// source and the writer replaces the entry.
    BadRecord,
};

/// The word a phase carries for `outcome`, as `cache.<word>`: "hit", "miss", "disabled", and one
/// word for each way a container that is there can be unusable.
std::string_view outcomeName(UnitCacheOutcome outcome);

/// One answer: what was found, plus one line saying which key decided it -- for `--time-phases` and
/// for the tests that pin it.
struct UnitCacheReading {
    UnitCacheOutcome outcome = UnitCacheOutcome::NoFile;
    std::string detail;
    /// The record the container carried, when one could be read. `recordPresent` says whether the
    /// file held one at all -- an empty `record` is a record of a unit with no instances and no
    /// warnings, which is not the same as a container that never wrote one.
    UnitRecord record;
    bool recordPresent = false;
    /// The unit body the container carried, when it carried one this build can read. `bodyPresent`
    /// says whether the file held the body's bytes at all: a container written before bodies were
    /// written carries a record and no body, which is not the same as a body of no graphs.
    std::string bodyBytes;
    UnitBody body;
    bool bodyPresent = false;
    /// The header's `imports` field as the container states it: the imports key the container
    /// claims, whether or not this read computed the imports to check it against. A read that
    /// takes the record's facts before its imports are known compares the field with the closure
    /// rows the record carries.
    std::string importsKey;
    /// The header's `digest` field as the container states it: the sha256 of the source the record
    /// and the body were written from, or `-` when the header names none. A reader that is about to
    /// read a row's declaration from the unit's source compares the source text with this digest,
    /// so a record written from another source is not taken as this source's record.
    std::string sourceDigest;
    /// For a hit: how many of the unit's declaration rows were rebuilt from the record's catalogue
    /// rows, and how many rows the record lists (`decls=K/M`). A unit declared from its record's
    /// rows rebuilds all of them before its source is read; a unit declared from its source
    /// rebuilds none of them from the record.
    std::string declarations;
};

/// The recorded warnings a read must replay, each the document its compile wrote for the
/// diagnostic, in the order it produced them, so that a load from the cache says exactly what the
/// compile that filled it said (`docs/design-principles.cn.md` §14.3,
/// "命中缓存时输出与诊断与不用缓存 完全一样"). Empty for every answer that carries no record.
std::vector<std::string> warningsToReplay(const UnitCacheReading &reading);

/// Decodes one recorded warning's document back into the diagnostic it was: its type and code,
/// severity, name, message, place, suggestion, notes, related locations and fixes. False when the
/// text is not a document this build wrote; a reader then takes the reading as a miss. Adding the
/// diagnostic to a diagnostics container applies this run's warning policy and the report is
/// rendered with this run's format, as a compile from source would have been.
bool decodeWarningDocument(std::string_view document, camel::core::error::Diagnostic &diagnostic);

/// The switch `--no-cache` turns off. One flag covers both sides: a run that may not read what was
/// written may not write what it will not read, so turning one off turns the other off with it.
void setEnabled(bool enabled);
bool enabled();

/// The root `--cache-dir` names: empty keeps `__cmc__/<stem>.cmc` beside each source; a directory
/// named here puts every unit's container at `<root>/<stem>-<eight hex digits of the source
/// path>.cmc`, so two units with the same stem do not share a file. A run under a root reads there
/// first and, when there is no container there for the unit, reads the one beside the source and
/// never writes beside it. Set once, before the first unit is asked about; a run that must touch no
/// cache at all does not set it (see `--no-cache`).
void setCacheDirectory(const std::string &directory);
const std::string &cacheDirectory();

/// Makes a run under a cache root read only that root (`--cache-root-only`): a miss there is not
/// followed by a read of the container beside the source. Off by default. The switch a test that
/// must watch a cold unit write its container names, because an install pre-generates its standard
/// library's caches beside the installed sources and a run under a root reads them on a miss.
void setCacheRootOnly(bool on);
bool cacheRootOnly();

/// Makes the named cache directory and proves it can be written (a probe file is written and
/// removed), so a path that cannot be used is an error before the first unit is looked at rather
/// than a cache that is silently turned off. False names the problem in `detail`.
bool prepareCacheDirectory(const std::string &directory, std::string &detail);

/// The file the unit of `source` is cached in: `__cmc__/<stem>.cmc` in the source's directory, or
/// `<cacheDirectory()>/<stem>-<eight hex digits of the source path>.cmc` when a root was named.
/// Empty for a source path that is empty.
std::string unitCachePath(const std::string &source);

/// One container as a run has read it: its bytes, the fields of its header, and whatever has been
/// made of them so far. An implementation shape of `UnitCacheImages`, not part of this header's
/// contract.
struct UnitCacheImage;

/// The containers a run has already read, one image per source, so that a unit's container is read
/// from the file and its record and body are decoded once (`docs/design/modules/cache.cn.md` §4).
/// The images are the compile state of one `Context`: the context keeps them, and the graph
/// builders of every program it compiles read and write the same set. A read handed no images
/// keeps the old behaviour -- one file, one record decode and one body decode per call -- which is
/// what a tool asking a container one question wants.
///
/// An image answers what a fresh read would: every key is compared on every call, in the same order
/// and with the same sentences, so a key that moved between two reads is still the one that refuses
/// the container. The image keeps the file's bytes, the header fields, and -- once a call has asked
/// for them -- the decoded record and the decoded body. The record and the body are decoded at most
/// once per image: `cache.record.reads` counts the file reads, `cache.record.decoded` the record
/// decodes and `cache.body.decoded` the body decodes.
///
/// A container this context writes is never answered from an image made before it: the successful
/// write drops the source's image (`forget`), so the next read of the unit opens the file again. A
/// write in another context touches that context's images only: the images belong to the context,
/// and so does the evidence about which files it wrote.
///
/// One compile is one thread, and the images are that thread's: they are not locked.
class UnitCacheImages {
  public:
    UnitCacheImages();
    ~UnitCacheImages();
    UnitCacheImages(UnitCacheImages &&) noexcept;
    UnitCacheImages &operator=(UnitCacheImages &&) noexcept;
    UnitCacheImages(const UnitCacheImages &)            = delete;
    UnitCacheImages &operator=(const UnitCacheImages &) = delete;

    /// Drops the image of `source`, so the next read of it reads the file again. A write through
    /// `writeUnitCache` that replaced the container drops it for the source it wrote; a container
    /// written some other way is dropped here.
    void forget(const std::string &source);

    /// Drops every image.
    void clear();

  private:
    struct Impl;
    std::unique_ptr<Impl> impl_;
    friend UnitCacheImage *imageForSource(UnitCacheImages &images, const std::string &source);
};

/// Reads the unit's container and decides. Without a cache root that is the file beside
/// `keys.source`; under a root it is the one under the root first and, when there is none there,
/// the one beside the source, which is read and never written (`setCacheRootOnly` turns that second
/// read off). It never throws and never reports an error: a cache file that cannot be understood is
/// a miss, because the compile that follows produces the right answer anyway, and a run may not
/// fail over an optimization's bookkeeping.
///
/// A non-null `images` makes the read use the images a run keeps (`UnitCacheImages`): the container
/// is read from the file once and its record decoded once for all the reads of the unit. With none,
/// every call reads and decodes the file again.
UnitCacheReading readUnitCache(const UnitCacheKeys &keys, UnitCacheImages *images = nullptr);

/// The same read before the unit's imports are known: every key is checked except the imports
/// one, which the caller fills in and checks itself from what it resolves out of the record's
/// import statements. The answer carries the record the rest of the check and the declaration
/// read need; it is a `Hit` or `RecordOnly` only when every other key agrees, so a caller that
/// resolves the imports from the record never trusts a container this build would not read.
UnitCacheReading
readUnitCacheBeforeImports(const UnitCacheKeys &keys, UnitCacheImages *images = nullptr);

/// The graph format's version both the key and the body are under: `graph_block.h`'s major and
/// minor versions, major in the high half. No second version is invented for the cache.
std::uint32_t graphFormatVersion();

/// The keys of the unit at `source`, filled with what is known without compiling it: the path, the
/// size and the time; the compiler's own build fingerprint, read from the `build-info.json` of the
/// install this binary belongs to; the hash of the options that decide what the front end builds;
/// and the graph format's version. The digest is left empty here and computed by `readUnitCache`
/// when the size or the time moved -- the stage that costs a read is the one a load that hits never
/// reaches.
///
/// The `imports` key is deliberately not computed here. Which units this one imports is what the
/// builder knows after the module's declarations and imports are read; the builder fills the
/// fingerprint of their interfaces before it asks for the unit. A reader that has no import key
/// answers `KeyUnavailable` rather than guessing they agree.
UnitCacheKeys keysForUnit(const std::string &source);

/// Records one answer as its `cache.<word>` phase under `moduleName`, with the line that decided a
/// miss beside the unit's name. The builder asks `readUnitCache` itself so that it can refuse a
/// body it cannot load before the phase says `hit`; this opens the row a read answers and
/// `recordCacheMiss` opens the one a read that was later not written answers.
void recordCacheReading(std::string_view moduleName, const UnitCacheReading &reading);

/// Records a miss the write side decided after the read side already answered: the unit was
/// compiled from source and is not written, with `detail` saying what stopped the write. It is the
/// same `cache.miss` row a read miss opens, so `--time-phases` reads every unit's fate one way.
void recordCacheMiss(std::string_view moduleName, std::string_view detail);

/// Asks the cache whether the unit of `modulePath` can be read back, records the answer as one
/// `cache.<word>` phase under `moduleName`, and hands the whole answer back -- the record, the
/// unit's bytes when the container carries them, and the line saying which key decided it. This is
/// what a loader asks: a hit carries everything a load would need; the graph builder is the caller
/// that loads it.
UnitCacheReading readBackUnit(std::string_view moduleName, const std::string &modulePath);

/// Asks the cache the same question and answers only the outcome, for a caller that only wants to
/// know what the container beside a unit says. The unit still compiles from its source; the graph
/// builder is the caller that takes a `Hit`.
UnitCacheOutcome recordReadBack(std::string_view moduleName, const std::string &modulePath);

} // namespace camel::compile::cache