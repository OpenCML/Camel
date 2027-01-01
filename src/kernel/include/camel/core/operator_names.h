// Copyright (c) the OpenCML Organization
// SPDX-License-Identifier: MIT

/*
 * The operators of the language that are calls of a function, and the reserved names of
 * those functions.
 *
 * `a + b` is the call `__add__(a, b)`: the operator group `__add__` holds the built-in
 * overloads and those of the C++ modules, and a program adds its own with
 * `func operator +(a: V, b: V): V` (design principles 6.3; the notation is provisional).
 * `for x in c` is the call `__iter__(c)` in the same way, with one parameter: the group
 * answers with the values the loop reads, round by round.
 * This table is the one place that says which symbol is which function, which symbols can be
 * overloaded and with how many parameters, and why the others cannot: the parser takes any
 * operator token after `func operator`, the compiler checks the declaration here, the
 * resolution of a call recognises an operator by its group name, and the diagnostics and the
 * language server show the symbol instead of the reserved name.
 *
 * Not in the table as overloadable: `&&` and `||` are branches (4.2); `??` and `!!` are
 * branches on the mark of a `T?` / `T!`; `->` passes a value to a function (and carries a null
 * or an error along); `..` composes two
 * functions; `=` and the compound assignments write a variable (`a += b` is `a = a + b`, so it
 * follows `+`); `!=` follows `==` and `!==` follows `===`.
 */

#pragma once

#include "camel/core/type/base.h"

#include <cstddef>
#include <optional>
#include <string>
#include <string_view>

namespace camel::core {

/// The function of the operator `symbol` declared with `paramCount` parameters: `__add__` for
/// `+` with two, `__neg__` for `-` with one, `__idx__` for `[]` with two or more. nullopt when
/// that operator cannot be overloaded with that many parameters (whyNotOverloadable and
/// arityOf say why).
std::optional<std::string_view>
overloadableOperatorGroup(std::string_view symbol, size_t paramCount);

/// The group a binary operator written `symbol` calls: `__add__` for `+`, `__assn_add__` for
/// `+=`, `__assn__` for `=`, `__idx__` for `[]`. One table for the plain operators, the compound
/// assignments and the groups the compiler looks them up by; nullopt for a symbol that is not
/// a call of a function (`&&`, `||`, `!==`, ...).
std::optional<std::string_view> binaryOperatorGroup(std::string_view symbol);

/// The group `x = e` writes through: the group `=` maps to in `binaryOperatorGroup`, and the name a
/// reference to it is built with. A write has no single operator id -- the group holds one overload
/// per type (design principles 3.5) -- so the reference stays a name, and this constant is where
/// that name is stated: code that spells `"__assn__"` itself is a second copy of this table.
inline constexpr std::string_view kAssignmentGroup = "__assn__";

/// The groups `operator edit` and `operator commit` declare into: the block's head calls edit to
/// thaw a draft, and its end calls commit to freeze the latest draft. The groups are the source
/// type's, so a reference type and a function type each declare their own overload, and the
/// written words `edit` and `commit` are the only spelling a program uses; these constants name
/// the groups the compiler's own calls and their guard read.
inline constexpr std::string_view kEditOperatorGroup   = "__edit__";
inline constexpr std::string_view kCommitOperatorGroup = "__commit__";

/// The protocol the core's own operators are registered under: the name the core takes for the
/// operators it implements, and the one place the protocol of a core operator URI is written
/// (`std` gives `std:op/add_i`, `std:enum/make`). Every rule that decides from the shape of a URI
/// asks `isCoreOperatorUri` below, so the move from the empty protocol to this name is this
/// constant rather than a sweep of prefix tests in the kernel, the compiler and the semantics.
inline constexpr std::string_view kCoreOperatorProtocol = "std";

/// The URI of the operator that reads a stream's ending value. The compiler builds the node for
/// it itself rather than through a library declaration, so the builder names that operator here
/// instead of spelling its URI.
inline constexpr std::string_view kEndingOperatorUri = "std:op/ending";

/// Whether `uri` names an operator of the core rather than one of a module. The core writes its
/// protocol like every other owner (`std:op/add_i`, `std:enum/make`), so the answer is that
/// protocol and the colon that starts the path and nothing else: the empty-protocol spelling the
/// definitions carried during the move (`:op/add_i`) is retired with the move, and a reader that
/// still accepted it would answer for a name no definition has any more. The table's
/// `kFamilyBuiltin` bit, the refusal of a built-in operator that itemizes no access, and the
/// compiler's reading of a declaration's owning module all ask this one answer rather than
/// comparing `':'` themselves.
inline bool isCoreOperatorUri(std::string_view uri) {
    return uri.size() > kCoreOperatorProtocol.size() &&
           uri.substr(0, kCoreOperatorProtocol.size()) == kCoreOperatorProtocol &&
           uri[kCoreOperatorProtocol.size()] == ':';
}

/// The path of the core operator `uri`: what follows its protocol and colon (`op/add_i` for
/// `:op/add_i` and for `std:op/add_i`, `enum/make` for `:enum/make`). Only meaningful once
/// `isCoreOperatorUri(uri)` holds.
inline std::string_view coreOperatorPath(std::string_view uri) {
    return uri.substr(uri.find(':') + 1);
}

/// The URI of the core operator at `path`: `coreOperatorUri("op/add_i")` is `std:op/add_i`. A
/// reader that names an operator the core implements builds the URI here rather than spelling the
/// protocol beside it, so the protocol stays stated once (`kCoreOperatorProtocol`) and a reader
/// depends on the operator's path -- the part the declarations in the kernel fill -- instead of on
/// the protocol in front of it.
inline std::string coreOperatorUri(std::string_view path) {
    std::string uri(kCoreOperatorProtocol);
    uri += ':';
    uri += path;
    return uri;
}

/// The beginning of the names the core writes for its own operators: `std:op/` is added to the path
/// of every operator the core implements, so a reader that asks whether a URI is one of them, or
/// that walks the family an operator belongs to, compares this beginning instead of pasting it
/// together from `coreOperatorUri` and a literal of its own.
inline constexpr std::string_view kCoreOperatorOpNamespace = "std:op/";

/// The beginning of the names of the operators whose running is observed (`std:io/println`): the
/// family of effects, as the beginning of a name rather than a name.
inline constexpr std::string_view kCoreOperatorIoNamespace = "std:io/";

/// The stems of the families a reader walks by the operand type's letter: the operators of
/// `kAddFamilyStem` are `std:op/add_` and `_f`, `_i`, `_l`, `_d`, one of which `operator_table.h`'s
/// `uri::AddFloat` states in full. A reader that counts a family names the stem here rather than
/// pasting it together with the namespace.
inline constexpr std::string_view kAddFamilyStem      = "std:op/add_";
inline constexpr std::string_view kMultiplyFamilyStem = "std:op/mul_";
inline constexpr std::string_view kDivideFamilyStem   = "std:op/div_";

/// Whether `uri` names an assignment operator: `:op/assn`, `:op/assn_i` and the compound
/// families. The table's `kFamilyAssignment` bit is set from this one answer
/// (`OperatorTable::internLocked`), so "is this operator a write" is asked one way, and the
/// compiler layer asks it by calling this rather than comparing the prefix itself.
inline bool isAssignmentUri(std::string_view uri) {
    return isCoreOperatorUri(uri) && coreOperatorPath(uri).starts_with("op/assn");
}

/// The prefix of a name the compiler writes for a built-in operator it means itself, when the name
/// is not the program's: `$builtin::filter`, `$builtin::map`, `$builtin::range`. No program can
/// write it, and no declaration of the program is looked at when it is resolved (the GIR builder
/// resolves it in the built-in module).
inline constexpr std::string_view kBuiltinPrefix = "$builtin::";

/// The name the compiler writes for the built-in operator `plain`: the one place a compiler-made
/// operator name is built, so the three builders that need one -- a list comprehension's `filter`
/// and `map`, and the `range` an interval `a..b` is -- do not each paste the prefix in front of a
/// word.
inline std::string compilerNamedOperator(std::string_view plain) {
    return std::string(kBuiltinPrefix) + std::string(plain);
}

/// The conversion function of a scalar type: the prelude declares the conversion of each scalar
/// type under the type's own name (`float(x)`, `f32(x)`, `int(x)`, ...), and a type variable
/// bound to such a type converts through the same function (`T(x)` in `sum::<T>` is `f32(x)`
/// where `T = f32`; design principles 7.1). null for a type that has no conversion named after
/// it. The one table both the type checker and the graph builder read, so a conversion the
/// checker selected and the one the builder builds are named alike.
inline const char *conversionNameOf(const camel::core::type::Type &type) {
    switch (type.code()) {
    case camel::core::type::TypeCode::Int8:
        return "i8";
    case camel::core::type::TypeCode::Int16:
        return "i16";
    case camel::core::type::TypeCode::Int32:
        return "i32";
    case camel::core::type::TypeCode::Int64:
        return "int";
    case camel::core::type::TypeCode::UInt8:
        return "u8";
    case camel::core::type::TypeCode::UInt16:
        return "u16";
    case camel::core::type::TypeCode::UInt32:
        return "u32";
    case camel::core::type::TypeCode::UInt64:
        return "u64";
    case camel::core::type::TypeCode::Float32:
        return "f32";
    case camel::core::type::TypeCode::Float64:
        return "float";
    case camel::core::type::TypeCode::BFloat16:
        return "bf16";
    case camel::core::type::TypeCode::Float16:
        return "f16";
    case camel::core::type::TypeCode::Complex64:
        return "c64";
    case camel::core::type::TypeCode::Complex128:
        return "c128";
    case camel::core::type::TypeCode::String:
        return "string";
    default:
        return nullptr;
    }
}

/// The one conversion the library writes from a range to the array of its integers (`to_array` in
/// the prelude). A range is a value of its own type and not an array (design principles 7.4), so a
/// position that expects `int[]` materializes one by this declaration, whose signature also says
/// which two types take part in it -- the compiler reads both from there and names neither. It is
/// a function and not an operator, and its name is stated here for the same reason as the names
/// above: the compiler writes it, and a declaration of the program that happens to have the name
/// must not be read in its place.
inline constexpr std::string_view kRangeToArray = "to_array";

/// The name the compiler writes for `a..b`, the interval (design principles 6.2; the rule on
/// the rule): the integers from `a` to `b - 1`, and nothing else -- the composition is `f <> g`
/// and has the name of its own below. The graph builder writes the construct as one call of this
/// name and the GIR builder resolves it. No program writes the name.
inline constexpr std::string_view kCompositionCall = "$comp::..";

/// The name the compiler writes for `f <> g` (design principles 6.2): the
/// composition of two functions, and nothing else -- an interval is written `a..b` and a `<>`
/// between two integers has no reading. It has a name of its own so that the GIR builder can
/// refuse everything but two functions without looking at the spelling of the source. No program
/// writes the name.
inline constexpr std::string_view kComposeCall = "$comp::<>";

/// The operator of the shape check a **call site** makes on an extent (design principles 7.4): a
/// parameter's type may write its extent over the names the call bound (`f32[n - w + 1]`) or leave
/// one as `?`, and the check that the value really has that shape is made where the call runs, "the
/// same check `as` makes". It is not a conversion the program wrote, and not a conversion at all --
/// it checks a shape and hands the value on -- so it is a call of an operator of its own, with an
/// identity a graph can read: `:op/cast` keeps meaning the conversion the *program* wrote (`T(x)`,
/// `x as T`), which a program may bind or shadow and which a compiler-made check is not.
///
/// The compiler writes this URI and no program does: nothing declares it, `prelude.cml` says
/// nothing about it, and the builder makes the node directly (`Builder::refineExtentNodeOf`). It
/// has a kernel and a record like every other built-in operator (`:op/cast`'s kernel,
/// `src/kernel/builtin/executors/builtin_semantics.cpp` for the fault), so the operator table
/// answers `mayFault` for it -- a pass that moves, drops or recomputes a node reads that this check
/// can stop the program.
inline constexpr std::string_view kRefineExtentOperatorUri = "std:op/refine_extent";

/// The operator of `fail('Kind', message)` (design principles 3.6), declared in
/// `stdlib/prelude.cml` and built in as the group `fail`: the program's own premise
/// check, whose call gives the bottom type `never`. A program never writes the URI; the builder
/// reads the nodes of the calls back by it, for what a `fail` written as a statement of its own
/// means (it is no effect, so nothing runs it where its value is not wanted) and for the
/// statements it leaves unreachable.
inline constexpr std::string_view kFailOperatorUri = "std:op/fail";

/// The four operators the compiler writes itself when it lowers a construct, besides `fail` and
/// the shape check above: the copy a value is handed on as, the fill an aggregate is made by, the
/// entering that makes two types meet, and the conversion a program writes with `as`. A program
/// writes all four by name as well (`copy`, `fill`, `cast`, `enter`), which is why their
/// declarations live in the prelude -- but the compiler does not look them up by name: it turns
/// these four URIs into ids once (`camel::core::constructedOperators`, operator_table.h) and
/// names the operator by id from then on.
inline constexpr std::string_view kCopyOperatorUri  = "std:op/copy";
inline constexpr std::string_view kFillOperatorUri  = "std:op/fill";
inline constexpr std::string_view kEnterOperatorUri = "std:op/enter";
inline constexpr std::string_view kCastOperatorUri  = "std:op/cast";

/// The join an array literal whose items include a spread is built by: the value is the items
/// written around the spread put end to end, which the builder writes as one call per pair of
/// neighbouring pieces (`Builder::visitArrayLiteralWithSpreads`). The declaration is the struct
/// library's, where `concat_arr` is a name a program may call as well; the compiler does not look
/// it up by that name -- it interns this URI once (`camel::core::constructedOperators`) and names
/// the operator by id from then on, like the four above.
inline constexpr std::string_view kConcatArrOperatorUri = "std:struct/concat_arr";

/// The graph operators the compiler writes when it lowers a graph block and holds a graph: opening
/// a draft, committing a draft into the graph it edits, and naming the graph a value belongs to.
/// The declarations belong to the graph module, which a program may import or not; the compiler
/// writes these calls itself and names the operators by the ids `constructedOperators` holds,
/// never by these URIs or the names a program could write in their place.
inline constexpr std::string_view kGraphOpenOperatorUri   = "graph:open";
inline constexpr std::string_view kGraphCommitOperatorUri = "graph:commit";
inline constexpr std::string_view kGraphOfOperatorUri     = "graph:graph_of";

/// The graph operators the compiler writes for a draft's own fields (`d.exit`, `d.ports`): the
/// reads of the field a field expression stands for and the writes a path assignment to it makes.
/// The graph module declares them as body-less natives (not exported: a program writes the field,
/// not the call); the compiler writes these calls by the ids `constructedOperators` holds. A
/// draft's field is the draft's, so the field read of `exit` answers a `Node` (a graph that hands
/// nothing out faults when it is read) and the read of `ports` the `Node[]` of `params(d)`.
inline constexpr std::string_view kGraphDraftExitUri     = "graph:draft_exit";
inline constexpr std::string_view kGraphDraftPortsUri    = "graph:draft_ports";
inline constexpr std::string_view kGraphDraftSetExitUri  = "graph:set_draft_exit";
inline constexpr std::string_view kGraphDraftSetPortsUri = "graph:set_draft_ports";
inline constexpr std::string_view kGraphDraftSetPortUri  = "graph:set_draft_port";

/// The rule and fact making operators the compiler writes for a rule written as a value. A rule
/// with a guard is made by `rewrite:rule_when`, one without by `rewrite:rule`, a generic rule by
/// `rewrite:rule_generic`, and a fact by `rewrite:fact`; the rewrite module declares them, and the
/// compiler names the calls by the ids `constructedOperators` holds. These constants state the
/// identities once, so the builders and the diagnostics that ask whether a call is one of them do
/// not each spell the protocol and path.
inline constexpr std::string_view kRuleOperatorUri        = "rewrite:rule";
inline constexpr std::string_view kRuleWhenOperatorUri    = "rewrite:rule_when";
inline constexpr std::string_view kRuleGenericOperatorUri = "rewrite:rule_generic";
inline constexpr std::string_view kFactOperatorUri        = "rewrite:fact";

/// The checkpoint module's operator that expands a tree into its leaves. The compiler does not
/// call it as a library function: `builder` replaces the call with the leaves themselves, and
/// `CallSpec::expandsTree` states that property so the compiler reads it from the operator's
/// declaration instead of knowing the name.
inline constexpr std::string_view kTreeLeavesOperatorUri = "ckpt:tree_leaves";

/// A sequence value as a stream value: the recipe that holds the sequence and the type of its
/// elements (`rtdata/stream.h`, `Stream::createSequence`). The operator makes no element and runs
/// nothing -- an element of a stream exists when a consumer asks for it -- so what it answers is
/// the value a consumer reads through. The declaration is the prelude's
/// (`stream::<T>(xs: T[]) => T..`, `prelude.cml`) and is also the name a program writes; the
/// builder keeps the URI for the one question the type cannot answer: whether a `for` over this
/// value walks a sequence by position or pulls a computed stream (`builder_control.cpp`,
/// visitLoopNode).
inline constexpr std::string_view kStreamOperatorUri = "std:op/stream";

/// The two member reads the compiler writes when it lowers `t.0`, `t[0]` and `s.x`: the read by
/// place and the read by name. The member is the call's `with` argument, a constant.
inline constexpr std::string_view kAccessOperatorUri    = "std:op/access";
inline constexpr std::string_view kAccessKeyOperatorUri = "std:op/access_key";

/// The collection of the runtime's heap a program asks for with `std::mem::collect()`, the
/// measurement entry declared beside the block counters (`stdlib/prelude.cml`). The call answers
/// nothing: it asks for a collection, taken up at the caller's next safepoint, so a reading of the
/// counters after it sees a collected heap. A program `std::cpp` writes has no runtime heap of its
/// own, so the emitter refuses this operator by name instead of emitting a call.
inline constexpr char kMemCollectOperatorUri[] = "std:op/mem_collect";

/// The plain operator a compound assignment follows: `__add__` for `__assn_add__`; nullopt
/// for any other group.
std::optional<std::string_view> plainGroupOfCompoundAssignment(std::string_view group);

/// Why the operator `symbol` cannot be overloaded at all (for the diagnostic), or nullopt when
/// it can be overloaded for some number of parameters.
std::optional<std::string_view> whyNotOverloadable(std::string_view symbol);

/// How many parameters an overload of `symbol` takes, in words ("two parameters", ...), for the
/// diagnostic of a declaration with another number. Empty when the symbol cannot be overloaded.
std::string_view arityOf(std::string_view symbol);

/// True when `group` is the reserved name of an operator a program can overload
/// (`__add__`, `__neg__`, `__idx__`, ...).
bool isOverloadableOperatorGroup(std::string_view group);

/// True when `group` is one of the operators the language gives a numeric array: `+ - * / % ^`,
/// unary `-`, the order comparisons and the element-wise `===` / `!==` (design principles 7.7).
/// They belong to the module that declares them (`tensor`); that library's other operators (`@`,
/// `sum`, ...) and the core's array groups (`==`, `!=`, `[]`, `for ... in`) are not here.
bool isNumericArrayOperatorGroup(std::string_view group);

/// The group the subscript `[]` is a call of: the operator's reserved name, read from the table
/// above. This is the one place code that has to name the subscript asks, so the name is written
/// once (in the table row) rather than in each reader.
std::string_view subscriptOperatorGroup();

/// True when `group` is that group: the question "is this the subscript?" asked of an operator's
/// own identity instead of comparing its reserved name in each place that reads a node.
bool isSubscriptOperatorGroup(std::string_view group);

/// The group a program's `==` calls: the operator's reserved name, read from the table above.
const char *equalityOperatorGroup();

/// The group a program's `!=` calls.
const char *inequalityOperatorGroup();

/// The group a program's `!` calls.
const char *negationOperatorGroup();

/// The group a program's `for` calls.
const char *iterationOperatorGroup();

/// True when `group` is the group `==` calls.
bool isEqualityOperatorGroup(std::string_view group);

/// True when `group` is the group `!=` calls.
bool isInequalityOperatorGroup(std::string_view group);

/// True when `group` is the group `!` calls.
bool isNegationOperatorGroup(std::string_view group);

/// How a program writes the operator behind the group `group` (`+` for `__add__`, `+=` for
/// `__assn_add__`, `[]` for `__idx__`); nullptr for a group that is not an operator of the
/// language.
const char *operatorSymbolOf(std::string_view group);

/// The name to show for a function called `name`: `operator +` for `__add__`, `name` itself
/// otherwise. Diagnostics and the language server use it; the reserved name is never shown
/// for an overload a program declared.
std::string displayNameOf(std::string_view name);

} // namespace camel::core
