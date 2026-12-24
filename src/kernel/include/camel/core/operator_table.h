// Copyright (c) the OpenCML Organization
// SPDX-License-Identifier: MIT

/*
 * The operator table: one entry per operator URI, referred to by a 32-bit OperId.
 *
 * Part of the graph data model (docs/design/graph-model, sections 3.2, 3.5 and 3.8). An OPER
 * node holds the OperId of the operator it calls instead of the URI text, and everything a
 * pass may ask about an operator without running it is a field of its entry:
 *
 *   uri            "std:op/add_l", "tensor:matmul"
 *   traits         what the operator's module declared about it (OperatorTraits)
 *   type rule      **not** a field of this table: a type rule belongs to the context whose
 *                  declarations wrote it (`Context::registerResolver`, `Context::resolverOf`), and
 *                  two contexts can hold two rules for one operator. The entry keeps only the
 *                  check (`checkResolver`): whether the rule a declaration registered is the one
 *                  this operator's entry was told about.
 *   type folder    the value its result has whenever the argument types fix it
 *   semantics      the versioned record of what it computes (camel/core/operator_semantics.h):
 *                  its stable key "protocol:name@major.minor", its numeric semantics and
 *                  faults (docs/design/op-semantics, section 4)
 *
 * Generic graph passes (constant folding, CSE, DCE) must not know about any particular
 * module, yet they need to know whether an operator may be evaluated early, merged or
 * dropped. Modules and the builtin operator set declare those properties here when they are
 * loaded; passes only query. An operator nobody declared is treated conservatively: it has
 * side effects and may fault (design principles 3.9).
 *
 * Passes and back ends recognise an operator by its OperId, never by comparing URI text
 * (design section 3.8, R10). The operators the core itself knows have compile-time ids
 * (namespace `oper` below): the table interns their URIs first, in a fixed order. An operator
 * of a module that a pass of the same module recognises is interned once by that pass and
 * compared by id. Families are flags of the entry, derived from the URI when it is interned:
 * built-in (`:` prefix: no module protocol) and assignment (`:op/assn...`: `=`
 * and the compound assignments, which store into a variable cell).
 *
 * The implementation (the C++ function pointer) is deliberately not in the table: it is
 * resolved per Context by the executor manager.
 *
 * Ownership and lifetime: entries are created on first mention of a URI (by a declaration, a
 * resolver registration, or a graph being built) and are never removed or renumbered, so an
 * OperId is valid until the process exits. Ids are process-local: anything that leaves the
 * process (a module cache) must store URIs and re-intern them when it is loaded.
 *
 * Thread-safety: every member function may be called from any thread. uri() and the trait
 * queries by OperId take no lock (the parallel scheduler asks them while it runs graphs);
 * traits are one atomic byte per entry, so a declaration racing a query yields either the old
 * or the new traits, never a mixture. The lookups by URI text and the resolver/folder fields
 * are guarded by a reader/writer lock; they are compile-time paths. A semantics record is
 * published through an atomic pointer once it has passed its checks and is never changed or
 * freed afterwards (a replacement publishes a new record), so semantics() is lock-free too.
 */

#pragma once

#include "camel/core/arrival_request.h"
#include "camel/core/mm/alloc/allocator.h"
#include "camel/core/node_attrs.h"
#include "camel/core/oper_id.h"
#include "camel/core/oper_shape.h"
#include "camel/core/operator_semantics.h"
#include "camel/core/rtdata/base.h"
#include "camel/core/sequence_use.h"
#include "camel/core/subscript_form.h"
#include "camel/core/symbol.h"
#include "camel/core/type/resolver.h"
#include "camel/utils/append_only_table.h"

#include <atomic>
#include <cstdint>
#include <functional>
#include <initializer_list>
#include <map>
#include <memory>
#include <optional>
#include <shared_mutex>
#include <span>
#include <string>
#include <string_view>
#include <unordered_map>
#include <utility>
#include <vector>

namespace camel::ops {
struct Record;
} // namespace camel::ops

/// `camel/execute/pass/params.h` defines it, in the global namespace where the pass layer's
/// declarations live. The operator table holds a handle to a pass's kernel and names the type here
/// rather than including the pass headers: what implements an operator's pass belongs to the
/// operator's entry, and that is the one edge this table takes from the pass layer.
struct PassDescriptor;

namespace camel::core::context {
class Context;
} // namespace camel::core::context

namespace camel::core::data {
class Data;
using data_ptr_t = std::shared_ptr<Data>;
} // namespace camel::core::data

namespace camel::core::type {
class FunctionType;
} // namespace camel::core::type

namespace camel::core {

/// The operators the core recognises by identity, with their ids fixed at compile time. The
/// table interns their URIs (kWellKnownOperatorUris, same order) before anything else, so
/// `body->oper == oper::SetIndex` asks the question by operator id, not by comparing the uri.
///
/// The list holds the operators the compiler emits itself, as the
/// lowering of a construct (`__enum_make__`, `__throw__`, `__set_index__`): the builder refers
/// to those by one of these ids, obtained from the table at start-up, not by the entity name
/// a module registered them under. An id names one URI; a group of several URIs (`__assn__` and
/// `__iter__`, whose overloads are chosen by the operand types) has no one id and is referred
/// to by the name of its group.
namespace oper {
inline constexpr OperId SetField      = 1;  // "std:op/set_field"
inline constexpr OperId SetIndex      = 2;  // "std:op/set_index"
inline constexpr OperId TagIsNull     = 3;  // "std:op/tag_is_null"
inline constexpr OperId TagNullValue  = 4;  // "std:op/tag_null_value"
inline constexpr OperId TagIsError    = 5;  // "std:op/tag_is_error"
inline constexpr OperId TagErrorValue = 6;  // "std:op/tag_error_value"
inline constexpr OperId TagErrorInfo  = 7;  // "std:op/tag_error_info"
inline constexpr OperId TagThrow      = 8;  // "std:op/tag_throw"
inline constexpr OperId EnumMake      = 9;  // "std:enum/make"
inline constexpr OperId EnumTag       = 10; // "std:enum/tag"
inline constexpr OperId EnumField     = 11; // "std:enum/field"
inline constexpr OperId CopyArray     = 12; // "std:struct/copy_arr"
inline constexpr OperId AppendOwned   = 13; // "std:struct/append_arr_owned"
inline constexpr OperId MacroCmp      = 14; // "std:macro/cmp"
/// The plain form `append` writes; its in-place form is `AppendOwned`. The compiler writes both
/// itself, so both are named once here and no reader spells the URI to recognise them.
inline constexpr OperId Append          = 15; // "std:struct/append_arr"
inline constexpr OperId kWellKnownCount = 16; // kNoOper included
} // namespace oper

/**
 * The URIs of the operators a module recognises by name and that `oper` above gives no id: the text
 * lives here, with the table that seats the entries, so that a pass or a module names one through a
 * constant and no reader spells a URI of its own (architecture, section 7).
 *
 * `:struct/append_arr` and its owned form have ids (`oper::Append`, `oper::AppendOwned`) and are
 * listed anyway, for the two places in the exporter that were handed a URI and compare that rather
 * than a node's id; a reader that has the node compares the id.
 */
namespace uri {
inline constexpr std::string_view StructAppendArr      = "std:struct/append_arr";
inline constexpr std::string_view StructAppendArrOwned = "std:struct/append_arr_owned";
inline constexpr std::string_view StructCopyArr        = "std:struct/copy_arr";
inline constexpr std::string_view StructLastArr        = "std:struct/last_arr";
inline constexpr std::string_view StructLenArr         = "std:struct/len_arr";
/// The length of a string's code points and the one character at a code point: the same pair of
/// names a string needs that `StructLenArr` and `IndexArr` are for an array. A reader that walks a
/// string by position -- a repetition whose space pairs a string with another sequence -- asks the
/// table for both, and its own file spells neither (architecture, section 7).
inline constexpr std::string_view StructLenStr         = "std:struct/len_str";
inline constexpr std::string_view IndexStr             = "std:op/idx_str";
inline constexpr std::string_view TangentAddArr        = "std:tangent/add_arr";
inline constexpr std::string_view TangentScatterAddArr = "std:tangent/scatter_add_arr";
inline constexpr std::string_view TangentInitArr       = "std:tangent/init_arr";
inline constexpr std::string_view TangentLastArr       = "std:tangent/last_arr";
/// The operators the JIT reads out of a bytecode's operand and compares by id: the element
/// read and write a round of a loop runs most, the in-place form of the write, and the
/// integer-to-float widening. A backend has no declaration in scope to resolve, and the
/// operand may name another form of the operator, so it asks the table for the id of the one
/// it means; the names live here with the table, and no reader spells one (architecture,
/// section 7).
inline constexpr std::string_view IndexArr        = "std:op/idx_arr";
inline constexpr std::string_view SetIndex        = "std:op/set_index";
inline constexpr std::string_view SetIndexInPlace = "std:op/set_index_in_place";
inline constexpr std::string_view IntToFloat      = "std:op/ltod";
/// The conversions and the two-operand arithmetic a backend recognises by name when it
/// lowers a recipe: it keys its table by an operator, so the letters are this table's,
/// not the backend's. `IntToFloat` above is the same kind of name for `std:op/ltod`.
inline constexpr std::string_view FloatToDouble  = "std:op/ftod";
inline constexpr std::string_view DoubleToFloat  = "std:op/dtof";
inline constexpr std::string_view DoubleToDouble = "std:op/dtod";
inline constexpr std::string_view FloatToFloat   = "std:op/ftof";
inline constexpr std::string_view MultiplyDouble = "std:op/mul_d";
inline constexpr std::string_view SubtractDouble = "std:op/sub_d";
inline constexpr std::string_view AddInt64       = "std:op/add_l";
inline constexpr std::string_view AddInt32       = "std:op/add_i";
inline constexpr std::string_view SubInt64       = "std:op/sub_l";
inline constexpr std::string_view EqualsInt64    = "std:op/eq_l";
inline constexpr std::string_view LessThanInt64  = "std:op/lt_l";
/// `:op/tag_unwrap`: the projection of a `T?` that faults where a null arrives.
inline constexpr std::string_view TagUnwrap = "std:op/tag_unwrap";
/// `:io/println`: the print an effect-carrying test graph writes.
inline constexpr std::string_view Println = "std:io/println";
/// The operators a pass, a module or a backend names by the type it is lowering or by the family
/// it walks: the letter after the underscore is the operand type (`_i` int32, `_l` int64, `_f`
/// float, `_f6` float16, `_bf` bfloat16, `_d` double, `_b` bool), so a reader picks the entry it
/// means here instead of assembling `:op/add_` and a letter -- the letters are the table's, not
/// each reader's (architecture, section 7).
inline constexpr std::string_view AddDouble                  = "std:op/add_d";
inline constexpr std::string_view AddFloat                   = "std:op/add_f";
inline constexpr std::string_view AddFloat16                 = "std:op/add_f6";
inline constexpr std::string_view AddBFloat16                = "std:op/add_bf";
inline constexpr std::string_view SubtractFloat              = "std:op/sub_f";
inline constexpr std::string_view SubtractFloat16            = "std:op/sub_f6";
inline constexpr std::string_view SubtractBFloat16           = "std:op/sub_bf";
inline constexpr std::string_view SubInt32                   = "std:op/sub_i";
inline constexpr std::string_view MultiplyFloat              = "std:op/mul_f";
inline constexpr std::string_view MultiplyFloat16            = "std:op/mul_f6";
inline constexpr std::string_view MultiplyBFloat16           = "std:op/mul_bf";
inline constexpr std::string_view MultiplyInt32              = "std:op/mul_i";
inline constexpr std::string_view MultiplyInt64              = "std:op/mul_l";
inline constexpr std::string_view DivideDouble               = "std:op/div_d";
inline constexpr std::string_view DivideFloat                = "std:op/div_f";
inline constexpr std::string_view DivideFloat16              = "std:op/div_f6";
inline constexpr std::string_view DivideBFloat16             = "std:op/div_bf";
inline constexpr std::string_view DivideInt32                = "std:op/div_i";
inline constexpr std::string_view DivideInt64                = "std:op/div_l";
inline constexpr std::string_view PowerDouble                = "std:op/pow_d";
inline constexpr std::string_view PowerFloat                 = "std:op/pow_f";
inline constexpr std::string_view NegateDouble               = "std:op/neg_d";
inline constexpr std::string_view NegateFloat                = "std:op/neg_f";
inline constexpr std::string_view NegateFloat16              = "std:op/neg_f6";
inline constexpr std::string_view NegateBFloat16             = "std:op/neg_bf";
inline constexpr std::string_view NegateInt32                = "std:op/neg_i";
inline constexpr std::string_view NegateInt64                = "std:op/neg_l";
inline constexpr std::string_view ModuloInt32                = "std:op/mod_i";
inline constexpr std::string_view ModuloInt64                = "std:op/mod_l";
inline constexpr std::string_view EqualsBool                 = "std:op/eq_b";
inline constexpr std::string_view GreaterThanInt32           = "std:op/gt_i";
inline constexpr std::string_view GreaterThanOrEqualDouble   = "std:op/ge_d";
inline constexpr std::string_view GreaterThanOrEqualFloat    = "std:op/ge_f";
inline constexpr std::string_view GreaterThanOrEqualFloat16  = "std:op/ge_f6";
inline constexpr std::string_view GreaterThanOrEqualBFloat16 = "std:op/ge_bf";
inline constexpr std::string_view GreaterThanOrEqualInt64    = "std:op/ge_l";
inline constexpr std::string_view LessThanOrEqualDouble      = "std:op/le_d";
inline constexpr std::string_view LessThanOrEqualFloat       = "std:op/le_f";
inline constexpr std::string_view LessThanOrEqualFloat16     = "std:op/le_f6";
inline constexpr std::string_view LessThanOrEqualBFloat16    = "std:op/le_bf";
inline constexpr std::string_view And                        = "std:op/and";
inline constexpr std::string_view Or                         = "std:op/or";
inline constexpr std::string_view Not                        = "std:op/not";
inline constexpr std::string_view ArrayToFloat               = "std:op/atof";
inline constexpr std::string_view ArrayToDouble              = "std:op/atod";
inline constexpr std::string_view ArrayToFloat16             = "std:op/atof6";
inline constexpr std::string_view ArrayToBFloat16            = "std:op/atobf";
inline constexpr std::string_view ArrayToInt32               = "std:op/atoi";
inline constexpr std::string_view ArrayToInt64               = "std:op/atol";
inline constexpr std::string_view EnumMake                   = "std:enum/make";
inline constexpr std::string_view EnumTag                    = "std:enum/tag";
inline constexpr std::string_view EnumField                  = "std:enum/field";
inline constexpr std::string_view SliceSub                   = "std:op/slice_sub";
inline constexpr std::string_view IndexTake                  = "std:op/idx_take";
inline constexpr std::string_view TagIsNull                  = "std:op/tag_is_null";
inline constexpr std::string_view MarkIsolate                = "std:mark/isolate";
/// `:mark/reduce_arr`: the mark a loop's reduction writes. The split pass reads it as a fold that
/// hands a function on, so what is effectful is that function and not this operator.
inline constexpr std::string_view ReduceArr                  = "std:mark/reduce_arr";
inline constexpr std::string_view Yield                      = "std:op/yield";
inline constexpr std::string_view RangeInts                  = "std:range/ints";
inline constexpr std::string_view ToRange                    = "std:range/to_range";
inline constexpr std::string_view StructRange                = "std:struct/range";
inline constexpr std::string_view StructZip                  = "std:struct/zip";
inline constexpr std::string_view TangentZerosArr            = "std:tangent/zeros_arr";
inline constexpr std::string_view TangentZerosN              = "std:tangent/zeros_n";
inline constexpr std::string_view TangentScatterSliceArr     = "std:tangent/scatter_slice_arr";
inline constexpr std::string_view TangentScatterTakeArr      = "std:tangent/scatter_take_arr";
} // namespace uri

/**
 * The operators the compiler itself writes when it lowers a construct, with the ids the table
 * gave them: a copy, a fill, an entering, a conversion, a failure, the check of an extent that a
 * call site makes, the join that puts the pieces of an array literal with a spread together, the
 * graph operators a graph block's lowering writes, and the rule and fact makers a rule value is
 * written by (`:op/copy`, `:op/fill`, `:op/enter`, `:op/cast`, `:op/fail`, `:op/refine_extent`,
 * `:struct/concat_arr`, `graph:open`, `graph:commit`, `graph:graph_of`, `rewrite:rule`,
 * `rewrite:rule_when`, `rewrite:rule_generic`, `rewrite:fact`).
 *
 * **Why these and not the subscript forms.** The builder has to *make* these nodes, and making
 * one means naming the operator it runs: there is no declaration in scope to resolve when the
 * compiler writes the step itself, so it needs the identity, and an id resolved once is that
 * identity. A subscript -- `t[i]`, `t[a..b]`, `range(a, b, s)` -- is the opposite case: the
 * program's own call resolves to a declaration, and what the reader wants to know is not which
 * operator it is but *what kind of form* it is, which its record states
 * (`Record::subscript`). Giving those three ids would turn this table into the same special
 * case by name that it exists to replace.
 *
 * **Where the resolve happens.** On the first call, from `OperatorTable`: each URI is interned,
 * which is the one operation that seats an operator's entry, so these are the entries the
 * built-in group's URIs name whether or not the module has declared them yet -- an id is a
 * position in the table, not a claim that the operator exists. The answer is kept in a function
 * -local static for the life of the process, and every reader takes it from here: nothing is
 * looked up per node, and no reader spells one of these URIs.
 *
 * **What it cannot answer.** Never `kNoOper`. `intern` cannot fail, so there is no fallback to
 * report and no `kNoOper` to guard against: a reader that compared `kNoOper` would match every
 * node that names no operator at all, which is the one answer that would look right and be
 * wrong.
 */
struct ConstructedOperators {
    OperId copy;
    OperId fill;
    OperId enter;
    OperId cast;
    OperId fail;
    /// `:op/refine_extent`: the call site's check that a value's extents meet the position it
    /// enters (`OperShape::Refining`).
    OperId refineExtent;
    /// `:op/access` and `:op/access_key`: the member read by place and by name
    /// (`OperShape::Access`).
    OperId access;
    OperId accessKey;
    /// `:struct/concat_arr`: the join the pieces of an array literal with a spread are put
    /// together by. A program may call `concat_arr` by name; what the compiler answers here is the
    /// id of the operator it writes itself, so that the pieces of a literal are joined by an
    /// operator the table names rather than by a URI spelled at the site.
    OperId concatArr;
    /// `graph:open`, `graph:commit` and `graph:graph_of`: the graph block's opening and commit
    /// calls and the graph a handle belongs to.
    OperId graphOpen;
    OperId graphCommit;
    OperId graphOf;
    /// `rewrite:rule`, `rewrite:rule_when`, `rewrite:rule_generic` and `rewrite:fact`: the
    /// makers the compiler calls for a rule or fact written as a value.
    OperId ruleMaker;
    OperId ruleWhenMaker;
    OperId ruleGenericMaker;
    OperId factMaker;
};

/// The ids above, resolved on the first call and kept (see the struct's comment).
const ConstructedOperators &constructedOperators();

/// The URIs of the ids in namespace `oper`, indexed by id (index 0, kNoOper, is empty).
inline constexpr std::string_view kWellKnownOperatorUris[oper::kWellKnownCount] = {
    "",
    "std:op/set_field",
    "std:op/set_index",
    "std:op/tag_is_null",
    "std:op/tag_null_value",
    "std:op/tag_is_error",
    "std:op/tag_error_value",
    "std:op/tag_error_info",
    "std:op/tag_throw",
    "std:enum/make",
    "std:enum/tag",
    "std:enum/field",
    "std:struct/copy_arr",
    "std:struct/append_arr_owned",
    "std:macro/cmp",
    "std:struct/append_arr",
};

/// The numbering is dense and fixed: an id is the index of its URI in this list. The assertion
/// guards against a later entry inserted in the middle, which would move every id after it.
static_assert(oper::SetField == 1 && oper::AppendOwned == 13 && oper::Append == 15);

/**
 * The types a conversion of the language reads and writes: `std:op/itod` is an i32 going into a
 * float. Both are written where the operator is registered (the builtin executor's conversion
 * table), which is the one place that knows what the operator is; a reader asks the operator
 * table for them instead of reading the letters of the URI (`std:op/dtod` ends in `d`,
 * `:op/var/get` does not, and a variable read whose result is a float converts nothing).
 */
struct ConversionTypes {
    type::TypeCode source = type::TypeCode::Void;
    type::TypeCode target = type::TypeCode::Void;
};

/**
 * The traits of an operator, as `find` reports them. They are not stored: every one is derived
 * from the operator's semantic record (`sem::OperatorSemantics`), the only place a fact is
 * declared (`traitsOf`, operator_table.cpp). Declaring a trait means declaring the fact the
 * record holds; the two cannot disagree.
 */
struct OperatorTraits {
    /// No side effects and no hidden state: the result depends only on the arguments, so a call
    /// may be evaluated at compile time, merged with an identical call, or removed if unused.
    bool pure = false;
    /// Output element i depends only on input elements i (after broadcasting).
    bool elementwise = false;
    /// Not pure, but without an effect outside the program's own variables: it creates, reads
    /// or changes a variable of the program (an assignment); which of them is its
    /// resource declaration's to say, the effect summaries read it there. Its result depends on
    /// when it runs, so it is never folded, merged or moved across a write; it is not an effect a
    /// user can observe, so it is not reported as one (effect trace).
    bool stateOnly = false;
    /// The operator can raise a fault (design principles 3.9: division by zero, an index out
    /// of range, a conversion whose value does not fit). True unless the module declares
    /// otherwise. Passes read it: `src/kernel/runtime/graph.cpp#nodeMayFault` answers with it
    /// (beside `elementwise`, for shapes the type states in full), and `core.arrangeable` hands
    /// that answer to whoever may drop, move or recompute a node -- a node the program observes
    /// is kept alive by a `GATE` when a removal takes its last read
    /// (`src/stdlib/std/cxx/opt/generic/rewrite.cpp#isObservedRun`, `#keepThroughValue`).
    bool mayFault = true;
    /// Running it may not end (design principles 3.4: a node a pass may arrange is pure, cannot
    /// fault and ends; a loop, or a call that may recurse, is the other case). Beside `mayFault`
    /// because it is the same kind of fact -- something about running it that a pass must know
    /// before it moves, copies, drops or evaluates it -- and **not** a second meaning for
    /// `foldable`: the fact layer's termination term and the fold predicate read this field, and
    /// `foldable` goes on saying only "its result may be kept as a value". A field that carries two
    /// meanings cannot be read correctly by a reader that knows only one of them.
    /// Default false: an operator that does not say it may not end, ends.
    bool mayNotTerminate = false;
    /// While it runs, the operator calls function values it received as arguments (the
    /// higher-order operators and `attempt`), so what it does depends on those functions.
    bool callsGraphs = false;
    /// The operator reads the graphs of the function values it receives as arguments (it
    /// compiles, exports or differentiates them) instead of only calling them. Such an operator
    /// sees the program's own graphs, with their structure (a LOOP node and its regions:
    /// docs/design/op-semantics 11.4).
    bool readsGraphs = false;
    /// The operator is a macro operator (design principles 8): a call of it whose arguments are
    /// constants is evaluated ahead of time by `std::macro`, and the result is materialised as a
    /// constant. `grad` and `with_grad` declare it; an ordinary operator does not.
    bool macro = false;
    /// The macro operator expands from the graph of its function operand **as compiled**: a rewrite
    /// pass holds back everything that would change that graph before the operator is expanded
    /// (`std::cxx::inline` inlines nothing into the graphs such an operator can reach, and nothing
    /// anywhere while its operand is not yet a constant). A macro operator that reads the code of
    /// its operand as it stands leaves this false: its operand may be a value the program computes,
    /// which only becomes known when the calls that make it are inlined, so holding the rewrites
    /// back would keep it from ever being expanded (the transforms `jvp`, `split`, `transpose`,
    /// `vmap`, `first_with_as_param`). It is set on the C++ autodiff engine's operators only,
    /// because that engine's pullback builder needs the un-inlined operand; it goes when that
    /// engine stops needing it.
    bool operandAsCompiled = false;
    /// Its calls may be evaluated ahead of time and their results kept as values (the foldable
    /// fact of the record). False for an operator that must run where the program writes it,
    /// though running it has no effect: a rule's value holds the functions of its sides, and a
    /// `fact` installs the fact of its declaration, and neither is a value a pass may
    /// compute, move, merge or drop.
    bool foldable = true;
    /// The operator's kernel takes the with-arguments of a call after the ordinary ones, as one
    /// list (`kernelArgumentsOf`): a fact about the kernel's argument order, not about the
    /// language, where the graph keeps a with-argument on its own edge. `reshape<shape>(x)` is
    /// the kernel's `(x, shape)`.
    bool withAfterNorm = false;
    /// Its result is a value it creates, and that value is its holder's alone: the operator's
    /// contract is that the storage it hands back may be written (a loop state's private copy,
    /// which the rounds append to in place). A pass may therefore not put a constant in the place
    /// of a call of it: a constant is one value every run of the graph shares, so the writes that
    /// follow would carry one run's state into the next (design principles 11.3). This is not
    /// "the result allocates": a value that is allocated and never written in place may be folded
    /// like any other, and `:struct/append_arr` is one of those. The fact is the write the
    /// operator promises to its holder, declared with it and read by both folds (`opt.cml` and
    /// `std/cxx/opt/generic`), so the two answer it by one declaration rather than two names.
    bool freshResult = false;
};

/// The traits as the bits a hash writes, in one place: both `blockFormHash` and the portable graph
/// hash name an operator partly by its traits, and two packings of the same fields are two answers
/// to one question -- the copies had already drifted apart, one of them leaving bits 4 and 5 out.
/// Bits 0..6 are the whole of the layout. `0xFF` is "the table does not know this operator", a
/// value no packing of the fields can produce.
inline uint64_t operatorTraitBits(const std::optional<OperatorTraits> &traits) {
    if (!traits) {
        return 0xFF;
    }
    return uint64_t(traits->pure) | uint64_t(traits->elementwise) << 1 |
           uint64_t(traits->stateOnly) << 2 | uint64_t(traits->mayFault) << 3 |
           uint64_t(traits->callsGraphs) << 4 | uint64_t(traits->readsGraphs) << 5 |
           uint64_t(traits->mayNotTerminate) << 6;
}

/**
 * The value an operator's result has whenever its arguments have the given types, for operators
 * whose result a type can fix: the shape of a tensor whose type carries its shape, its element
 * count, one of its dimensions. `statics` holds the arguments that are constants (aligned with
 * `types`); `allocator` holds any object the value needs. Returns nullopt when the types do not
 * fix the result. std::cxx::fold uses these to turn such results into constants once shape
 * specialization has put the facts into the types.
 */
using TypeFolder = std::function<std::optional<slot_t>(
    std::span<type::Type *const> types, type::static_args_t statics, mm::IAllocator &allocator)>;

/**
 * What the compiler does at a call of the operator because of what the operator is (design
 * principles 6.6): facts of the operator, declared with it, instead of names the compiler
 * knows. Declared at module load time (OperatorTable::declareCallSpec).
 */
struct CallSpec {
    /// When the call is written with this many ordinary arguments (-1: never), the compiler
    /// appends the position of the call as one more, constant string argument: like Rust's
    /// `#[track_caller]`. `error(kind, message)` and `fail(kind, message)` use it; their message
    /// may be left out, so `callSiteAtArityFrom` gives the smallest arity that still takes the
    /// position (-1: only exactly `callSiteAtArity`).
    int8_t callSiteAtArity     = -1;
    int8_t callSiteAtArityFrom = -1;
    /// The index of the with-argument, or of the ordinary argument, that is a format string
    /// (-1: none): when it is a constant, the compiler checks it against the other arguments.
    int8_t formatWithArg = -1;
    int8_t formatNormArg = -1;
    /// Checks a constant format string against the types of the arguments it formats; returns
    /// what is wrong with it, nullopt when it is fine. Set together with the index above.
    std::function<std::optional<std::string>(
        std::string_view pattern, std::span<type::Type *const> argumentTypes)>
        checkFormat;
    /// Whether a call the compiler builds is replaced by the leaves of a tree instead of running
    /// the operator: the checkpoint's tree expansion states this at its declaration, so the
    /// builder does not know the operator by its name.
    bool expandsTree = false;
};

class OperatorTable {
  public:
    static OperatorTable &instance();

    // ---- Identity -------------------------------------------------------------------------

    /// The id of the operator `uri`, creating an undeclared entry when the URI is new.
    OperId intern(std::string_view uri);

    /// The id of `uri` when the table has an entry for it, nullopt otherwise. Adds nothing.
    std::optional<OperId> lookup(std::string_view uri) const;

    /// The URI of `id`. The view is never invalidated. Lock-free.
    std::string_view uri(OperId id) const { return symbolText(entries_[id].uri); }

    /// Number of entries, kNoOper included.
    uint32_t size() const { return entries_.size(); }

    /// The operator's URI has no module protocol (`:op/add_i`, `:op/set_index`): it is one of the
    /// interpreter's own. Lock-free.
    bool isBuiltin(OperId id) const { return (entries_[id].family & kFamilyBuiltin) != 0; }

    /// The operator declares how it calls the function values it receives (the higher-order
    /// array operators and `attempt`): the schedulers may run it themselves, by that declaration,
    /// rather than through its function pointer. Always a `callsGraphs` operator. Lock-free.
    bool isMarked(OperId id) const { return elementCalls(id) != nullptr; }

    /// The operator's element-call declaration, or nullptr.
    const sem::ElementCalls *elementCalls(OperId id) const {
        const sem::OperatorSemantics *declared = semantics(id);
        return declared && declared->elementCalls ? &*declared->elementCalls : nullptr;
    }

    /// The operator's kernel may run outside the caller's GC region
    /// (`sem::OperatorSemantics::outsideRegionKernel`): it is one long native computation that
    /// reads and writes only block-backed pure data and allocates nothing, so a scheduler that
    /// holds the thread inside a region may let it out (mm/native_kernel.h). Lock-free. False
    /// when nobody declared it, and false for a record that only carries effect facts: a fact
    /// nobody stated keeps the call inside the region, as it was before this fact existed.
    bool outsideRegionKernel(OperId id) const {
        const sem::OperatorSemantics *facts = semantics(id);
        return facts != nullptr && facts->outsideRegionKernel;
    }

    /// A call of the operator does not answer where it is written
    /// (`sem::OperatorSemantics::arrivesLater`): the node that holds it is complete when the
    /// runtime's table takes the arrival, so a plan that can stop at a node stops here. Lock-free.
    /// False when nobody declared it -- missing reads as not deferred, the conservative direction:
    /// a plan that stopped at an ordinary operator would cut a graph where nothing ever arrives.
    bool arrivesLater(OperId id) const {
        const sem::OperatorSemantics *facts = semantics(id);
        return facts != nullptr && facts->arrivesLater;
    }

    /// The operator's arrival hook (`sem::ArrivalHook`): the declaration that forms the request a
    /// scheduler registers when the operator's result does not answer where it is written. An
    /// operator that declared `arrivesLater` without hooking its request cannot be run by a
    /// scheduler that stops at a wait; one that hooks a request without `arrivesLater` is ignored
    /// by those schedulers, which is the conservative direction. Lock-free; nullptr when none.
    sem::ArrivalHook arrivalHook(OperId id) const {
        return entries_[id].arrivalHook.load(std::memory_order_acquire);
    }

    /// An assignment (`:op/assn`, `:op/assn_l`, `:op/assn_add_i`, ...): `=` or a compound
    /// assignment, storing its second operand (or the result of the operation) into the
    /// variable cell that is its first. Lock-free.
    bool isAssignment(OperId id) const { return (entries_[id].family & kFamilyAssignment) != 0; }

    // ---- Declarations (module load time) --------------------------------------------------

    /// Declares (or replaces) the traits of `uri`, e.g. "tensor:matmul" or "std:op/add_i".
    void set(std::string_view uri, OperatorTraits traits);

    /// Declares the purity of the operators `protocol:name`, one `{name, pure}` each. Every
    /// operator of a module has to be declared, the ones with side effects too (design
    /// principles 3.3): an operator nobody declared is treated as having side effects, and
    /// its module is told so when it is loaded. `pure` means the result depends on the
    /// arguments only: not on a clock, a random generator, the environment or a file.
    void declare(
        std::string_view protocol,
        std::initializer_list<std::pair<std::string_view, bool>> operators);

    /// Declares the operators `protocol:name` that are pure and may not be folded: running one has
    /// no effect, and no pass may compute a call of it ahead of time, keep its result as a
    /// constant, move it, merge it with an identical call or drop it. `rewrite` declares its rule
    /// makers and its `fact` this way: what they make holds the functions of the rule's sides,
    /// which the collector does not trace, and installing the facts of a declaration is the
    /// declaration itself.
    void
    declareUnfoldable(std::string_view protocol, std::initializer_list<std::string_view> operators);

    // ---- Queries --------------------------------------------------------------------------

    /// Declared traits of the operator, or nullopt when nobody declared it.
    std::optional<OperatorTraits> find(OperId id) const;
    std::optional<OperatorTraits> find(std::string_view uri) const;

    /**
     * The operator's record (`camel/ops/operator_record.h`), or nullptr for `kNoOper`. The record
     * is where an item both entrances state is kept once; a reader that holds an `OperId` -- a
     * node, a pass looking at one -- reaches it here, because the record is keyed by its own id
     * and this table seats that id when it interns the URI. Lock-free: the id is seated at intern
     * and never moved, and the record is published once per statement.
     */
    const camel::ops::Record *recordOf(OperId id) const;

    /// Whether a declaration writes `resource`: some operator's clause declares an access to that
    /// resource whose mode writes it (`mode != Read`). The one place the answer is computed, and it
    /// is computed from the declarations themselves -- not from the resource's class, because one
    /// class (`Handle`) covers both a draft, which is written, and a read-only handle, which is
    /// not. `false` when no declaration names the resource: nothing declared writes it.
    bool mayBeWritten(const sem::Resource &resource) const;

    /// True when the operator's kernel takes the with-arguments after the ordinary ones
    /// (OperatorTraits::withAfterNorm).
    bool withAfterNorm(std::string_view uri) const;

    /// The effect of the operator, as the one statement of it reads it
    /// (`sem::OperatorSemantics::effect`): the access list a declaration writes, and nothing
    /// beside it. `Undeclared` when nobody stated one at all -- which is what a listing reports,
    /// while a reader that asks what running the operator may do reads `Effectful` for it (the
    /// conservative reading, design principles 3.3). A reader that has a node asks the fact
    /// (`core.nodeEffects`, `core.operatorEffects`) instead: the node's effect is this clause
    /// united with what its function operand brings.
    sem::Effect effectOf(OperId id) const;
    sem::Effect effectOf(std::string_view uri) const;

    /// True when a call of the operator may be computed by the compiler or a pass itself and its
    /// result treated as a value: it has no effect, and it is foldable (a pure `effectOf` and the
    /// foldable fact). False for every operator that has an effect, and for a pure one that must
    /// run where the program writes it (declareUnfoldable). A pass that folds a call or merges it
    /// with an identical one asks this. Whether a pass may also drop, move or reorder the call
    /// depends on whether it can fault as well: that is `core.arrangeable`
    /// (camel/facts/arrangeable.h), the one question every pass asks.
    bool mayBeRecomputed(OperId id) const;
    bool mayBeRecomputed(std::string_view uri) const;

    /// True when the operator is a passive debug observation
    /// (OperatorSemantics::passiveObservation): its semantic layer is nothing, and it runs only
    /// when its inputs are already computed and its region already runs. A pass must not recompute,
    /// merge or fold it; the planner decides whether it runs at all, and the result is still its
    /// operand's value.
    bool isPassiveObservation(OperId id) const {
        const sem::OperatorSemantics *facts = record(id);
        return facts != nullptr && facts->passiveObservation();
    }
    bool isPassiveObservation(std::string_view uri) const;

    /// True when the operator's result is a value it creates and hands to its holder alone, whose
    /// storage the program may write (OperatorTraits::freshResult). A pass that puts a constant in
    /// the place of a call of it would give every run of the graph the one value, so the fold asks
    /// this before it evaluates: `:struct/copy_arr` answers true, every operator that allocates a
    /// value nothing writes in place answers false. Lock-free.
    bool freshResult(OperId id) const {
        const sem::OperatorSemantics *facts = record(id);
        return facts != nullptr && facts->freshResult;
    }
    bool freshResult(std::string_view uri) const;

    /// True when the operator's result is its ordinary operand 0's value and it touches no
    /// resource: its resource declaration states no access, allocation, external effect or
    /// function operand, and its result aliases operand 0 (`ResultAlias::Same`). This is a pure
    /// value identity (`tiles:upload` and `tiles:download`): a fold may replace a call over a
    /// constant by that constant, which keeps the constant on the host instead of moving it; a
    /// call over a changing value is left to move that value. Lock-free.
    bool valueIdentity(OperId id) const;

    /// True when execution can invoke function inputs. Lock-free.
    bool callsGraphs(OperId id) const {
        const sem::OperatorSemantics *facts = record(id);
        return facts != nullptr && (facts->callsGraphs || facts->elementCalls.has_value());
    }

    /// True when the operator reads the graphs of the function values it receives.
    bool readsGraphs(OperId id) const {
        const sem::OperatorSemantics *facts = record(id);
        return facts != nullptr && facts->readsGraphs;
    }

    /// True when the operator is a macro operator (design principles 8): `std::macro` may
    /// evaluate a call of it ahead of time. Lock-free.
    bool isMacro(OperId id) const {
        const sem::OperatorSemantics *facts = record(id);
        return facts != nullptr && facts->macro;
    }
    /// True when the operator is a macro operator that wants its function operand's graph as
    /// compiled (`OperatorTraits::operandAsCompiled`). Lock-free.
    bool keepsOperandAsCompiled(OperId id) const {
        const sem::OperatorSemantics *facts = record(id);
        return facts != nullptr && facts->macro && facts->operandAsCompiled;
    }
    bool isMacro(std::string_view uri) const {
        const std::optional<OperatorTraits> traits = find(uri);
        return traits.has_value() && traits->macro;
    }

    /// True when running the operator **writes** a resource a running region owes (design
    /// principles 3.1, 3.3): the region that runs it owes its running, so the write is a root of
    /// that region (camel/runtime/region_roots.h). Two kinds of write answer true -- one whose
    /// resource reaches outside the program (the console, the file system, a module's own state)
    /// and one to a `Handle`, a `Ref` the program owns whose reader may stand in a graph this one
    /// cannot see. Reading `console` or `fs` reaches outside without being a write, and this
    /// answers false for it. True for an undeclared operator, whose conservative reading is a write
    /// of the global resource (design principles 3.3).
    bool writesForTheRegion(OperId id) const;
    bool writesForTheRegion(std::string_view uri) const;

    /// The operator's declared `arrivesLater`, asked by URI: a compiler pass holds the name of the
    /// operator a program wrote, and no such reader should keep an id of its own. False for a URI
    /// nobody declared and for one that declared nothing about this.
    bool arrivesLater(std::string_view uri) const;

    // ---- In-place forms (design principles 11.3) --------------------------------------
    //
    // An operator returns a new value and never changes its arguments (`sort` returns a new
    // array). Where a variable is bound to the result of the operator applied to the
    // variable's own array, `xs = xs->sort`, and nothing but the variable refers to that
    // array, changing the array in place gives the same result without a copy: an
    // implementation-level optimisation that does not enter the semantics. An operator that
    // can work so declares an in-place form: an operator with the same parameters and the same
    // result type that may change its first ordinary argument (an array) and returns it, which
    // the compiler calls only on an array no one else holds (Builder::inPlaceRebindingOf).
    // The form must change nothing before it can no longer fail: a fault leaves the array as
    // it was. It is not a name a program can write.

    /// Declares that `inPlaceUri` is the in-place form of the operator `uri` (module load time).
    void setInPlaceForm(std::string_view uri, std::string_view inPlaceUri);

    /// The in-place form of the operator `uri`, or nullopt when it has none.
    std::optional<std::string> inPlaceForm(std::string_view uri) const;

    /// The operator an in-place form stands for: the form of `uri` whose result it computes by
    /// changing the first argument (`:op/set_index` for `:op/set_index_in_place`), or nullopt
    /// when `uri` is not an in-place form. The text lives in the table's symbol storage, so the
    /// view stays valid; a node whose storage must not be reused runs this form instead.
    std::optional<std::string_view> plainForm(std::string_view uri) const;

    /// The name the program writes for an operator: the call shape declared for `uri`, or the call
    /// shape of the form it stands for (`plainForm`) when `uri` is one a program cannot write, or
    /// the operator's own tail when nothing declares either. Two readings that report what an
    /// operator's name is both answer here, so they answer the same name; the spelling of `uri`
    /// never decides it.
    ///
    /// Two declarations answer it, both written where the operator is registered: the call shape of
    /// the operator itself (`stdlib/prelude.cml` declares `export func append::<T>(xs: T[])` with
    /// `from 'std:struct/append_arr'`, so `append` is a fact of that declaration and not of the
    /// URI's tail; `array:sort_i` answers `sort_i` the same way, as does the loop-state append,
    /// which states its own shape `:struct/append_arr_owned`), and for a form a program cannot
    /// write, the operator that form stands for (`plainForm`), whose call shape is then the name:
    /// the program wrote the plain call, and the verdict is the form's.
    std::string writtenName(std::string_view uri) const;

    /// Declares that the operator `uri` may return one of its operands, changed in place, when
    /// the compiler hands it a value no one else holds (design principles 11.3; the block must
    /// also be unshared and Camel-owned at run time, Array::canWriteInPlace). One fact, written
    /// where the operator is registered; the builder's temporary-value analysis reads it.
    void declareReusesOperand(std::string_view uri, bool reuses = true);

    /// Whether the operator `uri` was declared to reuse an operand.
    bool reusesOperand(std::string_view uri) const;

    /// Declares that the operator `uri` is a pass that reads tag facts (a node attribute, a numeric
    /// permission): one fact, stated where the operator is registered, so no list beside the table
    /// names the same passes a second time.
    void declareReadsTags(std::string_view uri, bool reads = true);

    /// Whether the operator `uri` was declared to read tag facts.
    bool readsTags(std::string_view uri) const;

    /// The operators declared to read tag facts, in the order their ids were seated.
    std::vector<std::string_view> tagReadingOperators() const;

    /// Declares that the operator is written to see a failed `T!` in one of its inputs and decide
    /// what it means: the operators a program's `!!` arm and its `case error` case are written
    /// with, which read the error arm instead of computing on the value. One fact, stated where
    /// the operator is registered, and the run reads the declaration rather than the name: a failed
    /// input keeps an operator from running unless its position is one the chosen signature
    /// declares `T!`, or the operator says it was written for one (`camel/execute/operator_call.h`,
    /// `faultAmongInputs`).
    void declareHandlesFaults(std::string_view uri, bool handles = true);

    /// Whether the operator was declared to see a failed input (declareHandlesFaults).
    bool handlesFaults(OperId id) const;

    /// Declares which question a body-less native operator asks of a sequence it reads
    /// (`SequenceUse`): it is named here, where the operator is registered, and a reader of a
    /// graph asks the record instead of comparing the operator's URI. A function with a body has
    /// no declaration here: its answer is the program fact its own graph derives
    /// (`core.sequenceUse`).
    void declareSequenceUse(std::string_view uri, SequenceUse use);

    /// The sequence question the operator was declared to ask; `SequenceUse::None` when it
    /// reads its operand whole or the operator is unknown.
    SequenceUse sequenceUseOf(OperId id) const;

    /// Declares that the operator carries no tangent for any of its inputs: every input is
    /// discrete, so there is no input position to take a derivative with respect to. `one_hot` is
    /// the case this exists for: its labels and its class count are integers, and the float rows it
    /// answers are constant in them. A derivative comparison reads this fact rather than naming
    /// the operator; forward and reverse rules may still exist and are not contradicted, because
    /// the question "what is the tangent with respect to an input" has no input to ask about.
    void declareNoTangentInputs(std::string_view uri, bool noTangent = true);

    /// Whether the operator was declared to have no tangent input (declareNoTangentInputs).
    bool noTangentInputs(OperId id) const;

    // ---- The implementation of a pass ------------------------------------------------------
    //
    // A pass is a function of the standard library (design principles 9.3) and it is an operator
    // like any other: its name, documentation and parameters are one body-less declaration in
    // `stdlib/<module>.cml`, and what C++ contributes is the function that makes it. That function
    // is held **here**, on the operator's entry -- beside the operator's traits, rule, semantics
    // and tag-reading flag -- so a pass has one entry and there is no registry of implementations
    // beside the table. A reader that holds the operator id asks by id and does not spell the name
    // again. The entry keeps a handle, not a copy: the descriptor is made once, at registration.

    // ---- What the result is, when it is not a value of the operator's own ---------------------
    //
    // The operator's result is a value one of its operands already holds instead of a value the
    // operator makes: the element read answers the slot the array holds (`__index_arr__`), and the
    // field read answers the slot the variant holds (`__enum_field__`). It is therefore a carrier
    // of that operand's value, as a merge, a GATE and a port are carriers of theirs -- it makes no
    // reference of its own, and the reference of the value it hands on is the holder's. Declared
    // where the operator is registered, beside `declareReusesOperand`, and read by the plan --
    // `forwardsItsValue` (src/stdlib/std/exec/exec_plan.cpp) -- so there is one fact and one place
    // to write it.

    /// Declares that `uri` answers a value an operand already holds; `onlyOutsideArrays` restricts
    /// that to the results that are not arrays (a row of a higher-rank value is its own).
    void declareHandsOnOperandValue(std::string_view uri, bool onlyOutsideArrays = false);

    /// Whether the operator `uri` declares it, and whether it holds only for a result that is not
    /// an array. False for an operator nobody declared.
    bool handsOnOperandValue(std::string_view uri) const;
    bool handsOnOnlyOutsideArrays(std::string_view uri) const;

    /// Declares that `uri` makes the value it answers from the values it reads, instead of
    /// answering a value an operand already holds -- two strings joined into a new one, two
    /// arrays concatenated into a new one, a new table with a key put into it, a variant built
    /// from its fields. Such an operator may take an operand of the type it answers, and the
    /// plan's same-type reading of a counted result would call it a further holder of a value
    /// that is new: declared here, beside the operator, the way `declareHandsOnOperandValue`
    /// states the other answer. Both are about the operator's operands and result, not a
    /// release of its semantics.
    void declareMakesItsValue(std::string_view uri);

    /// Whether the operator `uri` declares that it makes the value it answers. False for an
    /// operator nobody declared.
    bool makesItsValue(std::string_view uri) const;

    // ---- Conversions (the fact a rule's key is read from) -----------------------------------
    //
    // A conversion of the language is written `op/<source>to<destination>` and its rule is filed
    // of the operator a law's left side names (`camel/core/forward.h#ruleKeyOf`). The two types are
    // what the operator *is*, so they are declared with it when it is registered, and the key is
    // read from this declaration rather than decoded from the letters of the URI.

    /// Declares that `uri` is a conversion reading `types.source` and writing `types.target`
    /// (module load time).
    void declareConversion(std::string_view uri, ConversionTypes types);

    /// The types `uri` converts between, or nullopt when it is not a declared conversion.
    std::optional<ConversionTypes> conversionTypesOf(std::string_view uri) const;

    // ---- The shape of the four operations ------------------------------------------------
    //
    // A conversion, a copy, a construction and a member read are four operators the front end
    // builds (`prelude.cml`) and four node kinds it still builds for the same operations; what a
    // reader needs to know is "which of the four does this node perform". The answer is the
    // operator's (`Record::shape`, camel/core/oper_shape.h), stated here where the operator is
    // registered with its implementation -- one statement, read by the operator's identity, and no
    // reader comparing the letters of a URI (design section 3.8, R10).

    /// Declares which of the four `uri` is (module load time). An operator that is not one of them
    /// declares nothing, which is what `shapeOfOperator` (camel/graph/oper_shape.h) reads as
    /// None.
    void declareShape(std::string_view uri, camel::ops::OperShape shape);

    // ---- The subscript forms of the language ----------------------------------------------
    //
    // `t[i]`, `t[a..b:s]` and the `range(a, b, s)` that writes a step are three forms a reader has
    // to tell apart to know how many ordinary operands the node carries and which of them is the
    // step (design principles 5.4). The answer is a fact of the operator
    // (`Record::subscript`, camel/core/subscript_form.h), stated here where the operator is
    // registered, so a reader asks what kind of form it is instead of comparing URI text. These
    // three deliberately have **no** compile-time id: an id would say which operator it is, and
    // what a reader wants here is which form it is -- a list of ids for them would be the same
    // special case by name, kept in another table.

    /// Declares which subscript form `uri` is (module load time).
    void declareSubscriptForm(std::string_view uri, camel::ops::SubscriptForm form);

    /// Which subscript form the operator `id` is, or None -- an operator that is not one of the
    /// three, and one nobody stated anything about. Lock-free, like `shapeOfOperator`.
    camel::ops::SubscriptForm subscriptFormOf(OperId id) const;

    // ---- Call-site facts (CallSpec) --------------------------------------------------------

    /// Declares the call-site facts of the operator `uri` (module load time).
    void declareCallSpec(std::string_view uri, CallSpec spec);

    /// The call-site facts of the operator, or nullptr when it declares none. The pointer stays
    /// valid until the spec of the same operator is replaced (load time only).
    const CallSpec *callSpec(std::string_view uri) const;

    // ---- Type rules -----------------------------------------------------------------------

    /// Checks the type rule of an operator overload against what the operator declares, and
    /// answers the id the URI is interned under. The rule itself is not kept here: it is the
    /// context's, which is where a call is typed through it (`Context::registerResolver`), so a
    /// second context answers with its own rule and no rule outlives the context that wrote it.
    /// The check is the one direction this table owns: what an operator does to its operands is
    /// declared to the table, and a rule written for it must agree (a `var` parameter and the
    /// operand that is written are the same operand).
    OperId checkResolver(std::string_view uri, const type::resolver_ptr_t &resolver);

    //  ---- Groups, and the types a group registered ---------------------------

    /// Declares the overloads of one operator group, at module load time: its name and the URI of
    /// each of its overloads. `OperatorGroup` declares itself here when it is created, so the
    /// table can answer which types a group was registered for -- what `check` takes the
    /// instances of a generic rule from (the rule on
    /// `generic-rule-check-surface-and-multi-parameter-instances`), and what a future `vmap` or
    /// a target's element-type extraction reads. Declaring the same group twice adds to it: the
    /// groups of one name a program sees are merged (OperatorGroup::merged).
    void declareGroup(std::string_view group, const std::vector<std::string> &uris);

    /// The names of the declared groups, in the order they were first declared.
    std::vector<std::string> groups() const;

    /// The URIs of the overloads declared for the group `group`, in declaration order, and empty
    /// when no group of that name was declared. The group name is the one the language writes for
    /// it (`println`), so a reader of a program's text can tell whether a name is an operator and
    /// what its overloads are.
    std::vector<std::string> groupOperators(std::string_view group) const;

    /// The group `uri` was declared in -- the name the language writes for it (`__add__`,
    /// `println`) -- or an empty string when no declaration registered it. The reverse of
    /// `groupOperators`, and the one reading a client that has a URI and needs the source form
    /// takes: everything is decided where the operator is declared, and nothing keeps a second
    /// copy of it. A copy rather than a view: a call asks once per node and the table may still be
    /// growing while modules load.
    std::string groupOf(std::string_view uri) const;

    /// How an operator is written when it is called by name rather than by a sign: the name, the
    /// number of ordinary arguments, and how many of its parameters are `with` parameters. An
    /// operator of this kind (`println`, `tensor:sum`, `jvp`) is a declaration of a function, and
    /// the declaration is where its call shape is written: the name is the function's, the count
    /// is its parameter list, and the `with` count is the list of parameters a call may state in
    /// `<...>`.
    struct CallForm {
        std::string name;
        /// The fewest ordinary arguments a call of this operator takes. A declaration is one
        /// overload of several and may end in a rest parameter, so the count is a lower bound:
        /// there is no upper one.
        size_t minArgs = 0;
        /// The parameters a call may state in `<...>`, before the ordinary ones. Printing such a
        /// call means printing those values too, so a form with them is not a call this table can
        /// hand out for printing yet: it is kept, and it is what tells a reader why.
        size_t withCount = 0;
        /// Whether the operator's own module stated this shape, rather than the shape being read
        /// off a Camel declaration. A module that declares its call shape states that a program
        /// writes that call (`jvp(f)` is an operator of `transforms` a program can name). A shape
        /// derived from a Camel declaration is the *callee's* name: the declaration may be a kernel
        /// the module never exports (`array:sum_kernel` is `#impl(sum_kernel)`), and whether a
        /// program can write that name is a fact about the module's exports that a graph does not
        /// carry, so the printer uses a derived shape only for an operator of the core (`:`
        /// prefix), whose names every program has in scope.
        bool declaredByModule = false;
        /// Whether the declaration this shape was read off is body-less: a kernel the module
        /// declares for its C++ side (`#impl(sum_kernel)` and the `from 'array:sum_l'` that names
        /// one instance), whose name is not one a program writes. Such an operator has a name in
        /// this table and no name in the language, which is a different thing from an operator
        /// nobody declared, so the printer says which (design principles 6.4).
        bool kernelDeclaration = false;
        /// Whether the module that declared this shape exports the name. A body-less declaration
        /// is not the same thing as a private one: the body says where the implementation is, the
        /// export says whether a program may write the name (`shl` is `from 'math:shl_i'` with no
        /// body and `export func shl::<T>(x: T)`, so `1->shl<4>` is a call a program writes; the
        /// kernel of an `#impl` function is declared without exporting and is not). Filled at
        /// export, so the printer reads a fact about the program rather than guessing one from the
        /// declaration's spelling.
        bool exported = false;
    };

    /// Records the call shape of `uri`, from the declaration that made it an operator. A second
    /// declaration of the same URI adds to the first: the argument count is the smallest either
    /// asks for, a form without `with` parameters wins (that is the one shape every call can be
    /// written in), and the name is the first declaration's, since one operator may be declared
    /// under two spellings (`std:op/itol` is both `int` and `i64`).
    void declareCallForm(std::string_view uri, const CallForm &form);

    /// Records that a module exported the operator `uri`: a program of that module may write the
    /// name, so a body-less declaration whose shape is this one is a call the printer can write
    /// (see `CallForm::exported`). A URI the table has no shape for is left alone: the export
    /// happens while modules load, and a module of the core exports operators whose shape comes
    /// from somewhere else.
    void markExported(std::string_view uri);

    /// The call shape of `uri`, or nothing when no declaration of it is a named call (an operator
    /// written with a sign, or one of the core's conversions that is declared as a call of a type
    /// name has one; a rule the core computes alone has none).
    std::optional<CallForm> callFormOf(std::string_view uri) const;

    /// The operator a declaration's call shape names, asked from the name: which operator is a
    /// program writing when a declaration calls it `name` with `operandCount` operands. The name
    /// comes from the declaration that gave the operator that name (`from 'std:op/idx_arr'` on
    /// `index_into_axis`), so this reads the declarations' own statement of what an operator is
    /// called, not a spelling a reader guesses from a URI.
    ///
    /// Empty when no declaration names it, and empty when two operators are named so: a name a
    /// program writes for two operators names no one key, and a reader holding only the name must
    /// not choose.
    std::optional<std::string> uriOfCallForm(std::string_view name, size_t operandCount) const;

    /// Records that a declaration names the operator `uri` as a function `name` taking
    /// `operandCount` ordinary arguments, for a declaration whose shape the table cannot otherwise
    /// print: a body-less generic declaration (`from 'std:op/idx_arr' export func
    /// index_into_axis::<T>(x, i, at)`) is instantiated by its resolver rather than from a
    /// template, so `declareCallForm` is not reached for it, and this keeps the name it states. The
    /// name is the declaration's own (`from` names the operator, the function names the call); a
    /// reader holding the name asks `uriOfCallForm`.
    void declareNameForm(
        std::string_view uri, std::string_view name,
        size_t operandCount); /// The types one group registered: every type the fixed signature of
                              /// one of its overloads
    /// mentions (its `with` parameters, its ordinary parameters and its result), each once, in
    /// the order they were registered. An overload whose resolver declares no fixed signature
    /// (a dynamic one: `__rule`, the tensor shape rules) contributes nothing, and neither does a
    /// signature that still writes a type variable: a generic overload (`map::<T, U>`) names no
    /// concrete type, and a rule cannot be instantiated at one.
    std::vector<type::Type *>
    registeredTypes(camel::core::context::Context &context, std::string_view group) const;

    /// Every type any declared group registered, each once, in group and overload order. This is
    /// the candidate set `check` enumerates the instances of a generic rule over when it is given
    /// no program.
    std::vector<type::Type *> allRegisteredTypes(camel::core::context::Context &context) const;

    /// Registers (or replaces) the type folder of an operator.
    void setTypeFolder(std::string_view uri, TypeFolder folder);

    /// The type folder of the operator, or nullptr. The pointer stays valid until the folder
    /// of the same operator is replaced, which only happens while modules load.
    const TypeFolder *typeFolder(OperId id) const;
    const TypeFolder *typeFolder(std::string_view uri) const;

    // ---- Semantics (docs/design/op-semantics, section 4) ------------------------------------

    /**
     * Declares (or replaces) the semantics of the operator `uri`, at module load time. The
     * record is checked before it is published (design section 4.4); a record that fails is
     * rejected with std::invalid_argument naming the operator and the reason, and the table
     * is left as it was. The checks:
     *
     *   1. `semantics.key` names `uri`; a replacement does not lower the version.
     *   2. It does not contradict the traits: an operator declared never to fault declares no
     *      fault.
     *   3. The numeric part is consistent: Bounded has a positive ulpBound and is sensitive to
     *      approx_math; Exact and CorrectlyRounded have no ulpBound; Exact is sensitive at most
     *      to the finite_math assumptions (it has no rounding a permission could change);
     *      Opaque is sensitive to everything; CorrectlyRounded and Bounded name the type
     *      (Float32 or Float64) their steps are rounded in.
     *   4. Every reduction law is consistent in itself (sem::checkLaw): its constants fit the
     *      accumulator, a float add or multiply does not claim exact associativity, a law that
     *      starts from its first contribution faults on an empty domain.
     *   5. The resources are consistent in themselves (sem::checkResources) and with the
     *      traits: a pure operator touches none; any other touches, allocates or affects
     *      something; an external effect only where the traits allow one (not pure, not
     *      state-only), while an operator the traits count as external may declare none (a
     *      refinement: an assignment writes the program's own cell). Checked against the
     *      traits declared so far: declare them first.
     *   6. A definition names a library module and a function, and binds every parameter to
     *      an operand (the rest is checked when the library is compiled).
     *
     * The instances an instantiation function returns cannot be checked here (it is code);
     * sem::instantiate validates each one structurally, and the property tests compare the
     * declarations with the kernels (docs/design/op-semantics, section 12).
     *
     * Every declaration, new or replacing, increments declarationEpoch().
     */
    void declareSemantics(std::string_view uri, sem::OperatorSemantics semantics);

    /// Declares the resources of the operator `uri` (docs/design/op-semantics, section 8): its
    /// semantics record gets them, a record of its own (`uri@1.0`, nothing else declared) when
    /// it has none, otherwise the same record one minor version up. Checked as
    /// declareSemantics checks (check 5); throws std::invalid_argument when rejected.
    void declareResources(std::string_view uri, sem::ResourceSpec resources);

    /// Declares the definition of the operator `uri` (docs/design/op-semantics, section 9): a
    /// function of a library module written in Camel that is its normative definition. Its
    /// semantics record gets it, as declareResources gives resources (a record of its own, or
    /// the existing one a minor version up: a definition is a fact added). Checked as
    /// declareSemantics checks (check 6); the definition itself is compiled and checked when it
    /// is first asked for (camel/runtime/definitions.h).
    void declareDefinition(std::string_view uri, sem::Definition definition);

    /// Declares that the kernel of the operator `uri` may run outside the caller's GC region
    /// (`sem::OperatorSemantics::outsideRegionKernel`): one long native computation over
    /// block-backed pure data that allocates nothing. Its semantics record gets the fact, as
    /// declareResources gives resources (a record of its own, or the existing one a minor version
    /// up: a fact added). It is a promise about the kernel, not something the table can check, so
    /// a kernel whose arrays are not block-backed must still keep the call inside the region --
    /// the fact only lets the kernel ask (mm/native_kernel.h).
    void declareOutsideRegionKernel(std::string_view uri, bool outside = true);

    /// declareOutsideRegionKernel for `protocol:name`, one name each (a module's load).
    void declareOutsideRegionKernel(
        std::string_view protocol, std::initializer_list<std::string_view> operators);

    /// Declares that a call of the operator `uri` does not answer where it is written
    /// (`sem::OperatorSemantics::arrivesLater`): the node that holds it registers the wait with the
    /// runtime's table and is complete when the arrival comes, so a walk that can stop at a node
    /// stops here and one that cannot must refuse the graph. Its semantics record gets the fact, as
    /// declareResources gives resources (a record of its own, or the existing one a minor version
    /// up: a fact added). It is a promise about the kernel, not something the table can check: an
    /// operator that declares it and then answers at once leaves a node waiting for an arrival
    /// nothing will make.
    void declareArrivesLater(std::string_view uri, bool arrives = true);

    /// declareArrivesLater for `protocol:name`, one name each (a module's load).
    void declareArrivesLater(
        std::string_view protocol, std::initializer_list<std::string_view> operators);

    /// Declares how a call of the operator `uri` forms its arrival request (`sem::ArrivalHook`):
    /// the other half of `arrivesLater`. The fact says a scheduler may stop at the node; the hook
    /// says what it waits for without running the kernel. The hook is a runtime declaration like
    /// traits, not a versioned semantics fact; it reads the same call's views and raises the same
    /// faults the kernel would. Load time only.
    void declareArrivalHook(std::string_view uri, sem::ArrivalHook hook);

    /// declareArrivalHook for `protocol:name`, one `{name, hook}` each (a module's load).
    void declareArrivalHook(
        std::string_view protocol,
        std::initializer_list<std::pair<std::string_view, sem::ArrivalHook>> operators);

    /// declareResources for `protocol:name`, one `{name, resources}` each (a module's load).
    void declareResources(
        std::string_view protocol,
        std::initializer_list<std::pair<std::string_view, sem::ResourceSpec>> operators);

    /// Declares the faults of the operator `uri` — the one place "it may fault" is stated
    /// (design principles 3.3, docs/design/op-semantics/README.cn.md 4.2). An empty list declares
    /// the operator has no fault path at all, which is what a pure one needs to be freely
    /// schedulable (design principles 3.4); an operator that declares none may fault. The
    /// record gets the table the way it gets a trait -- the same facts one step further, with no
    /// version of its own, because a fault table says what the operator can raise and not what a
    /// new release of it is. Writing a non-empty table where the record already says it never
    /// faults throws std::invalid_argument (check 2 of declareSemantics).
    void declareFaults(std::string_view uri, std::vector<sem::FaultSpec> faults);

    /// The declared semantics, or nullptr when nobody declared any. Lock-free; the record
    /// stays valid until the process exits. A record that only carries the effect facts (set or
    /// declareFaults without declareSemantics) is not semantics: this returns nullptr for it.
    const sem::OperatorSemantics *semantics(OperId id) const {
        return entries_[id].declared.load(std::memory_order_acquire);
    }

    /// The operator's facts record, traits included, or nullptr when nothing is declared of it.
    /// The record a body-less declaration states its resources against: a trait (`set`) that says
    /// the operator is pure states the empty access list there, the same statement a module's
    /// resource declaration makes, so both entrances are read from one record.
    const sem::OperatorSemantics *facts(OperId id) const { return record(id); }

    /// Whether running the operator writes the resource the ordinary (or with) operand `index`
    /// names: from its resource declaration (design principles 3.3), the one source of what
    /// an operator writes. An operator without a declaration is read conservatively: every
    /// operand of a non-pure one, except that the operands of one that calls or reads the graphs
    /// of the function values it receives are not written by the operator (what the callee does
    /// to them is the callee's, reached through the function value).
    bool writesOperand(OperId id, bool isWith, size_t index) const;

    /// Whether the operator declares an access to a resource of class `cls` (`writesOnly`: a
    /// write). An undeclared operator declares none.
    bool touchesClass(OperId id, sem::ResourceClass cls, bool writesOnly = false) const;

    /// The operator's access list (sem::OperatorSemantics::accessList): what it touches besides
    /// its operands' values, one (resource, mode) per item, or -- for an operator that declares
    /// none -- the conservative reading, one write of the global resource. Empty means the
    /// operator is pure. `camel inspect --ops` prints it and the reference checker compares it
    /// with the `uses` clause a declaration writes, so a declaration and its reader cannot mean
    /// two different lists.
    std::vector<sem::ResourceAccess> accessList(OperId id) const;

    /// Whether the operator itemizes the accesses accessList returns: false for one that declares
    /// none, whose list is the conservative reading of writing the global resource.
    bool declaresAccesses(OperId id) const {
        const sem::OperatorSemantics *facts = record(id);
        return facts != nullptr && facts->resources.has_value();
    }

    /// Whether the operator declares a write to a cell or to an object changed in place: state
    /// of the program itself (not ambient state, not a module's objects).
    bool writesProgramState(OperId id) const {
        return touchesClass(id, sem::ResourceClass::Variable, true) ||
               touchesClass(id, sem::ResourceClass::Object, true);
    }

    /// The stable key of an operator that has semantics, nullopt otherwise.
    std::optional<sem::OperatorKey> key(OperId id) const;

    /// The process-local id of a stable key read back from outside the process (a cache):
    /// nullopt when the operator is unknown, has no semantics, or its version cannot satisfy
    /// `key` (another major version, or a lower minor version than the one recorded).
    std::optional<OperId> bind(const sem::OperatorKey &key) const;

    /// Incremented whenever a semantics declaration is added or replaced (module load). A fact
    /// derived from declarations records it and is stale when it changed.
    uint64_t declarationEpoch() const { return epoch_.load(std::memory_order_acquire); }

  private:
    OperatorTable();

    // Family bits of an entry, fixed when the URI is interned (see isBuiltin, isAssignment).
    enum : uint8_t {
        kFamilyBuiltin    = 1 << 0,
        kFamilyAssignment = 1 << 2,
    };

    struct Entry {
        SymId uri      = kEmptySym;
        uint8_t family = 0;
        /// The operator's id in the operator registry (`camel/ops/operator_record.h`), seated when
        /// the URI is interned and never changed after: `recordOf` reads this. A node holds an
        /// `OperId` and the record is keyed by its own id, so this is the one place the two are
        /// joined, and joining them at intern is what keeps a reader from searching by URI text.
        std::uint32_t record = 0;
        // Guarded by mutex_. A folder is heap-allocated once and replaced only at load time, so
        // readers may keep the pointer after releasing the lock. There is no rule here: a rule
        // belongs to the context whose declarations wrote it (`Context::resolverOf`), and this
        // entry keeps what an operator is -- its URI, its record, its traits, its effects.
        std::unique_ptr<TypeFolder> folder;
        /// The rule registered for this operator, held weakly: a rule is the context's, and the
        /// table only reads it to check the agreement between the rule and the resources declared
        /// for the operator, in either order the two arrive (checkVarAgainstResources). The check
        /// is the table's business -- what a call may write is declared to the table.
        std::weak_ptr<const type::FuncTypeResolver> rule;
        /// The in-place form (setInPlaceForm); kEmptySym when there is none.
        SymId inPlace = kEmptySym;
        /// What this operator is the in-place form of (setInPlaceForm, written on the form's own
        /// entry); kEmptySym for every operator that is not one.
        SymId plain = kEmptySym;
        /// The operator may return its operand (declareReusesOperand): an elementwise operator
        /// that writes into an operand it owns, rather than allocating a result.
        bool reusesOperand = false;
        /// The operator is a pass that reads tag facts (declareReadsTags): the tag registry answers
        /// from here, and no separate list of readers is kept beside it.
        bool readsTags = false;
        /// The operator is written to see a failed `T!` in an input and decide what it means
        /// (declareHandlesFaults): the run does not skip it when an input carries a failure.
        bool handlesFaults = false;
        /// What the operator asks of a sequence it reads (declareSequenceUse): `Last`, `LastOr`,
        /// `Count`, or `First`, and `None` when it reads the sequence whole. Written at module
        /// load time only.
        SequenceUse sequenceUse = SequenceUse::None;
        /// The operator carries no tangent for any of its inputs (declareNoTangentInputs): every
        /// input is discrete, so there is no input position to differentiate with respect to.
        bool noTangentInputs = false;
        /// The operator answers a value an operand already holds (declareHandsOnOperandValue):
        /// the element read hands on the slot the array holds. `handsOnOnlyOutsideArrays` says
        /// that holds only when the result is not an array -- a row of a higher-rank value is a
        /// value of its own. Guarded by mutex_, written at module load time only.
        bool handsOnOperandValue      = false;
        bool handsOnOnlyOutsideArrays = false;
        /// The operator makes the value it answers instead of answering one an operand holds
        /// (declareMakesItsValue). Guarded by mutex_, written at module load time only.
        bool makesItsValue = false;
        /// The types this operator converts between (declareConversion), or nullopt when it is
        /// not a conversion. Guarded by mutex_, written at module load time only.
        std::optional<ConversionTypes> conversion;

        /// The call-site facts (declareCallSpec), or null.
        std::unique_ptr<CallSpec> callSpec;
        /// The facts record (owned by declarations_), or nullptr when nothing is declared. Its
        /// effect/elementwise/callsGraphs/readsGraphs/faults members are what the traits are
        /// derived from; set() may publish one before there is any semantics.
        std::atomic<const sem::OperatorSemantics *> facts{nullptr};
        /// How the operator forms the request a stopping scheduler waits on (declareArrivalHook).
        std::atomic<sem::ArrivalHook> arrivalHook{nullptr};
        /// The published semantics record (owned by declarations_), or nullptr while only
        /// traits are declared. It is `facts` whenever that has real semantics.
        std::atomic<const sem::OperatorSemantics *> declared{nullptr};
    };

    /// The traits of `facts`, derived here and nowhere else.
    static OperatorTraits traitsOf(const sem::OperatorSemantics &facts);
    /// The facts record of `id` (traits included), or nullptr. Lock-free, never freed.
    const sem::OperatorSemantics *record(OperId id) const {
        return entries_[id].facts.load(std::memory_order_acquire);
    }

    /// intern() for callers that already hold mutex_ exclusively.
    OperId internLocked(std::string_view uri);

    mutable std::shared_mutex mutex_;
    std::unordered_map<SymId, OperId> ids_; // URI symbol -> entry index
    camel::utils::AppendOnlyTable<Entry> entries_;
    /// Every facts record ever published, replaced ones included (a reader may still hold one).
    /// Guarded by mutex_.
    std::vector<std::unique_ptr<const sem::OperatorSemantics>> declarations_;
    /// The overloads of every declared group (declareGroup), in declaration order. Guarded by
    /// mutex_. The types are read out of the overloads' resolvers when they are asked for, so a
    /// resolver replaced at load time is not read twice.
    std::vector<std::pair<std::string, std::vector<std::string>>> groups_;
    /// The call shape of each URI a declaration named as a function (see `CallForm`), guarded by
    /// mutex_. Merged while modules load: one URI may be declared by several overloads.
    std::vector<std::pair<std::string, CallForm>> callForms_;
    /// One name a declaration gave an operator, as the declaration stated it: the name a call
    /// writes, the count of its ordinary parameters, and the operator it names. `callForms_` above
    /// keeps one name per operator -- the first declaration's, which is the one a printer writes --
    /// and an operator declared twice under two names (`std:op/idx_arr` is both `operator []` and
    /// `index_into_axis`) is therefore named by both here and by one there: this list is what a
    /// reader holding a name asks (`uriOfCallForm`). Guarded by mutex_.
    struct NameForm {
        std::string name;
        size_t minArgs = 0;
        std::string uri;
    };
    std::vector<NameForm> nameForms_;
    std::atomic<uint64_t> epoch_{0};
};

/**
 * The one place the kernel's argument order is decided. An operator registered with
 * `withAfterNorm` has a kernel that reads the ordinary arguments and then the with-arguments as one
 * list; for it this moves `with` behind `norm` (types, nodes, constants alike) and leaves `with`
 * empty. For every other operator both lists stay as they are. Every reader that hands arguments
 * to a kernel, a derivative rule, a lowering, an index instance or a type rule calls this, or
 * `kernelArgumentsOf` (runtime/operator_instance.h) for a node.
 */
template <typename T>
void joinKernelArguments(std::string_view uri, std::vector<T> &norm, std::vector<T> &with) {
    if (!with.empty() && OperatorTable::instance().withAfterNorm(uri)) {
        norm.insert(norm.end(), with.begin(), with.end());
        with.clear();
    }
}

/**
 * The clause a function value's type writes: what a call through that value reaches, which is also
 * what a higher-order operator reaches through the value at the operand its declaration names.
 *
 * A clause is present iff the type writes one (`Concrete`); a type that writes none (`Generic`)
 * answers nullopt, and every caller keeps the conservative reading there -- never "touches
 * nothing", because an unread clause is not an empty one. `pure` is not an absence: it is the
 * clause that names nothing, so it comes back as a `Concrete` signature whose `pure()` is true and
 * whose reach is the empty set. That distinction is the whole point of this one function, and it is
 * why the two answers are `has_value()` and `->pure()` rather than a single bool.
 */
std::optional<sem::ResourceSignature> functionValueClause(const type::FunctionType *value);

/**
 * Where a clause's `with` parameters land once the value stands at an operand of a node: the value
 * itself takes a slot, so the clause starts one past it. A call through a value keeps the value as
 * its first `with` input (`with` 0), and a higher-order operator's function operand is the `with`
 * operand its declaration names; a value taken as an ordinary operand leaves the base at 0.
 *
 * This is the base both sides use: the runtime passes `1` for a call and `index + 1` for an
 * operand, the builder `isWith && isCall ? 1 : 0`, and it is written here so that one reading
 * answers for both.
 */
size_t functionValueWithBase(sem::ResourceBinding::Kind kind, size_t index);

/**
 * A function value's clause together with where it lands: `clause` is the reading above, and the
 * other two are what a `with` parameter of the clause needs to reach the node's operand. One answer
 * for every reader, so a call through a value and a higher-order operator's operand cannot disagree
 * about the same type; an absent clause means the caller keeps its conservative reading.
 */
struct FunctionValueClause {
    std::optional<sem::ResourceSignature> clause;
    size_t withArgBase = 0;
    size_t withCount   = 0;
};

/**
 * One rule, read wherever a call stands (design principles 3.3): a call through a function value
 * takes its accesses from the value's type (`Builder::reachOfCall`, `Builder::isEffectNode`'s
 * `Call` case, `Resolver::call`), and a higher-order operator's call is that same reading with the
 * value at the operands its declaration names (`sem::ResourceSpec::functionSlots`) -- the
 * builder's ordering
 * (`Builder::reachOfOper`) and effect check (`Builder::isEffectNode`'s operator case), both through
 * `Builder::functionValueAt`; the node-role registry; the effect summary (`EffectWalk::ofNodes`);
 * and `Resolver::fromFunctionSlots`. The clause itself is read once (`functionValueClause`,
 * above), and every one of those readers asks this reading for it -- through
 * `functionValueClauseAt` here, or the clause alone where the base and the count are not needed --
 * rather than reading the type's `resources()` itself. The one reader that does read the signature
 * itself is `declaredClauseAt`, because a call site that writes no clause has to be judged there
 * and not declined.
 */
FunctionValueClause functionValueClauseAt(
    const type::FunctionType *value, sem::ResourceBinding::Kind kind, size_t index);

} // namespace camel::core
