// Copyright (c) the OpenCML Organization
// SPDX-License-Identifier: MIT

#pragma once

#include "base.h"
#include "camel/core/error/diagnostics.h"
#include "camel/core/repetition_form.h"

namespace camel::parse::ast {

enum class DataType {
    UnaryExpr,
    BinaryExpr,
    ReservedExpr,
    IfExpr,
    MatchExpr,
    MatchCase,
    TypeMatch,
    TypeCase,
    StaticFor,
    StaticLoop,
    StaticAccess,
    // `static error "…"`: the build stops where the expression is built and reports the text
    // (types/structure.cn.md 2.6); see StaticErrorLoad.
    StaticError,
    // `E::[key]`: a variant of an enum named by a compile-time key; the graph builder resolves
    // the variant, and where it is built, against the enum the path names.
    EnumVariantValue,
    LoopExpr,
    EachExpr,
    Literal,
    Array,
    Tuple,
    Struct,
    //  Comprehensions.: a `static for` in a value position whose rounds are packed
    // back into a struct (`StructComp`) or a tuple (`TupleComp`) of the same shape.
    TupleComp,
    StructComp,
    // `T { static for ... }`: the declared shape `T` gives the field names and the kind.
    ShapeComp,
    Func,
    Ref,
    ConstAs,
    Slice,
    EnumPattern,
    // `..e` in an argument list: the operand is a compile-time tuple whose elements are the
    // arguments (design principles 7.5).
    SpreadArg,
    // `edit d from s { … }` and `view d = f { … }`: the same shape, two blocks; see BlockHeadLoad.
    EditExpr,
    ViewExpr,
    // `=> edit { … }`: the right side of an action rule (graph-editing README 16), a block over the
    // draft the rule engine opened; see the `editActionExpr` production.
    EditActionExpr,
    // `try { … }`: the block's value with its own faults turned into error values; see TryExprLoad.
    TryExpr
};

/// What a `match type` case selects (design principles 7.5, R3): the shape of a type
/// (a structure, an ordinary tuple, a function, an array, a `T?`, a `T!`, a map, a set, or
/// anything), the tag its declaration carries (`case #leaf`, design principles 9.2), or its
/// identity (`case int`, `case MyStruct`, `case T`).
enum class TypeCaseKind : uint8_t {
    Struct = 0,
    Tuple  = 1,
    /// The number 2 belonged to the retired shape word `#leaf`; it is kept out so that the
    /// numbers of the other shapes, which reach the type layer as bits (`typeCaseBit`), do not
    /// shift. A tag pattern is not a shape and occupies no bit (see `tag`).
    Wildcard = 3,
    Func     = 4,
    Identity = 5,
    Array    = 6,
    Nullable = 7,
    Fallible = 8,
    Map      = 9,
    Set      = 10,
    /// A tag pattern (`case #leaf`): the name in `TypeCasePattern::tag`, which selects the types
    /// whose declaration carries that tag.
    Tag = 11
};

std::string to_string(TypeCaseKind kind);

enum class UnaryDataOp { Not, Neg, Inv };

enum class BinaryDataOp {
    Assign,
    AssignAdd,
    AssignSub,
    AssignMul,
    AssignDiv,
    AssignMod,
    AssignMat,
    AssignExp,
    AssignAnd,
    AssignOr,
    Or,         // `|`: both sides evaluated, an ordinary operator
    And,        // `&`
    LogicalOr,  // `||`: reserved, the right side evaluated only when it decides
    LogicalAnd, // `&&`
    Eq,
    Neq,
    StrictEq,
    StrictNeq,
    Less,
    LessEq,
    Greater,
    GreaterEq,
    Add,
    Sub,
    Mul,
    Div,
    Mod,
    Mat,
    Pow,
    Index
};

enum class ReservedDataOp {
    NullThen,
    ErrorThen,
    Access,
    Call,
    Bind,
    Instantiate,
    Comp,    // `..`: the interval `[a, b)`
    Compose, // `<>`: the composition of two functions, and nothing else
    As,
    Unwrap // `x!`: the value out of a `T!`, whose failure is a fault
};

std::string to_string(DataType type);
std::string to_string(UnaryDataOp op);
std::string to_string(BinaryDataOp op);
std::string to_string(ReservedDataOp op);

class DataLoad : public Load {
  public:
    DataLoad(DataType type) : Load(LoadType::Data), dataType_(type) {}

    const std::string toString() const override {
        std::string result = "DataLoad: " + to_string(dataType_);
        return result;
    }

    DataType dataType() const { return dataType_; }

    const std::string geneCode() const override;

  private:
    DataType dataType_;
};

class UnaryExprLoad : public DataLoad {
  public:
    UnaryExprLoad(UnaryDataOp op) : DataLoad(DataType::UnaryExpr), op_(op) {}

    const std::string toString() const override { return "UnaryExpr: " + to_string(op_); }

    UnaryDataOp op() const { return op_; }
    const std::string geneCode() const override;

  private:
    UnaryDataOp op_;
};

class BinaryExprLoad : public DataLoad {
  public:
    BinaryExprLoad(BinaryDataOp op) : DataLoad(DataType::BinaryExpr), op_(op) {}

    const std::string toString() const override { return "BinaryExpr: " + to_string(op_); }

    BinaryDataOp op() const { return op_; }
    const std::string geneCode() const override;

  private:
    BinaryDataOp op_;
};

class ReservedExprLoad : public DataLoad {
  public:
    ReservedExprLoad(ReservedDataOp op) : DataLoad(DataType::ReservedExpr), op_(op) {}

    const std::string toString() const override { return "ReservedExpr: " + to_string(op_); }

    ReservedDataOp op() const { return op_; }
    const std::string geneCode() const override;

    /// A positional argument written after a named one (`f(a: 1, 2)`) is refused where the call
    /// is built (design principles 6.4): its origin is kept here, beside the argument list, so
    /// the report can point at the argument that is out of place. Invalid for every other call.
    void setPositionalAfterNamed(camel::source::origin_id_t origin) {
        positionalAfterNamed_ = origin;
    }
    camel::source::origin_id_t positionalAfterNamed() const { return positionalAfterNamed_; }

    /// A call written with the pipe `x -> f` (design principles 3.6): when `x` is a `T?` or a `T!`
    /// that no overload of `f` takes as it is, the call takes the value out of it.
    void setPipe(bool pipe) { pipe_ = pipe; }
    bool pipe() const { return pipe_; }

    /// A call written after `static`: the call is expanded where the right side or the body is
    /// built, not called. See the static-call production in the parser.
    void setStaticCall(bool staticCall) { staticCall_ = staticCall; }
    bool staticCall() const { return staticCall_; }

  private:
    ReservedDataOp op_;
    bool pipe_                                       = false;
    bool staticCall_                                 = false;
    camel::source::origin_id_t positionalAfterNamed_ = camel::source::kInvalidOriginId;
};

class IfExprLoad : public DataLoad {
  public:
    IfExprLoad() : DataLoad(DataType::IfExpr) {}

    const std::string toString() const override { return "IfExpr"; }
    const std::string geneCode() const override;
};

class MatchExprLoad : public DataLoad {
  public:
    MatchExprLoad() : DataLoad(DataType::MatchExpr) {}

    const std::string toString() const override { return "MatchExpr"; }
    const std::string geneCode() const override;
};

/// `match type T { case ... => ... }`: children [0] the type, [1] Repeated TypeCase.
/// The cases are all kept: the graph builder selects one when the type is known.
class TypeMatchLoad : public DataLoad {
  public:
    TypeMatchLoad() : DataLoad(DataType::TypeMatch) {}

    const std::string toString() const override { return "TypeMatch"; }
    const std::string geneCode() const override { return "match type"; }
};

/// One pattern of a `match type` case. `kind` is a shape, or Identity with the type written
/// in `type` (a TypeLoad): `case int`, `case f32[..]`, `case T`. A Tag pattern names no type:
/// `tag` holds the tag's name as written, plain or qualified (`leaf`, `tree::leaf`).
struct TypeCasePattern {
    TypeCaseKind kind = TypeCaseKind::Wildcard;
    node_ptr_t type; // Identity only
    std::string tag; // Tag only
};

/// One case of `match type`; the body is child [0], and a guard written `when c` is child [1].
/// The patterns are kept in the load because
/// they are shapes, tags and types, not expressions: a shape selects a kind, a tag pattern keeps
/// the tag's name, and an identity pattern keeps the type it names so the graph builder can
/// resolve it (and report an unknown name) where the declaration is read.
class TypeCaseLoad : public DataLoad {
  public:
    explicit TypeCaseLoad(std::vector<TypeCasePattern> patterns)
        : DataLoad(DataType::TypeCase), patterns_(std::move(patterns)) {}

    const std::vector<TypeCasePattern> &patterns() const { return patterns_; }
    /// The condition of a `case p when c` as the program wrote it, or empty when the case writes
    /// none. The source text and not the generated code: a type built from this case prints the
    /// guard back (`MatchTypeType::toString`), and what it prints has to be what the declaration
    /// says, down to the type arguments the predicate is given.
    const std::string &guardText() const { return guardText_; }
    void setGuardText(std::string text) { guardText_ = std::move(text); }
    const std::string toString() const override;
    const std::string geneCode() const override;

  private:
    std::vector<TypeCasePattern> patterns_;
    std::string guardText_;
};

/// The guard a `match type` case writes (`case p when c`), or null when it writes none: child [1]
/// of the case, after the body (or the type) it answers, which stays child [0]. A case is taken
/// when its pattern matches *and* the condition holds; one whose guard does not hold sends the
/// subject on to the case written after it (design principles 7.5).
inline node_ptr_t typeCaseGuardOf(const node_ptr_t &caseNode) {
    return caseNode != nullptr && caseNode->size() > 1 ? caseNode->at(1) : nullptr;
}

/// `static for n, F in fields T => body` or `static for j in indices ts => body`:
/// children [0] the walked shape (a type for `fields`, a value for `indices`), [1] the body (a
/// block). The load holds the names: for `fields`, `n` is the field name (a tuple's index in
/// decimal), `F` the field type and `tags` the field's tags; for `indices`, only `j` (the
/// position as an integer) is bound. A head may name fewer of them than the element has parts,
/// never more (`SemanticDiag::StaticHeadNameCount`); `_` at a position binds nothing. None is a
/// declaration of the enclosing scope: they live in the body only.
class StaticForLoad : public DataLoad {
  public:
    StaticForLoad(
        std::string valueName, std::string typeName, std::string tagsName = {},
        bool byIndices = false, size_t nameCount = 0)
        : DataLoad(DataType::StaticFor), valueName_(std::move(valueName)),
          typeName_(std::move(typeName)), tagsName_(std::move(tagsName)), byIndices_(byIndices),
          nameCount_(nameCount) {}

    const std::string &valueName() const { return valueName_; }
    const std::string &typeName() const { return typeName_; }
    /// The third name of `(n, F, tags)`: the field's tags. Empty when the head names two things
    /// or one; also empty when the position is the wildcard `_`, which binds nothing.
    const std::string &tagsName() const { return tagsName_; }
    /// How many names the head writes, in all: the count the element must have parts for
    /// (`SemanticDiag::StaticHeadNameCount`). The three names above are the first three written;
    /// a head may write more than three, and only the count says so.
    size_t nameCount() const { return nameCount_; }
    /// `indices ts` walks the positions of a tuple value; `fields T` walks the fields of a type.
    bool byIndices() const { return byIndices_; }
    const std::string toString() const override { return "StaticFor"; }
    const std::string geneCode() const override { return "static for"; }

  private:
    std::string valueName_;
    std::string typeName_;
    std::string tagsName_;
    bool byIndices_   = false;
    size_t nameCount_ = 0;
};

/// `static loop s1 = a1, ..., sk = ak for i in <序列> do body` (`in fields T`, `in indices ts`,
/// or a sequence the compiler works out): children [0] a Repeated Data of the first values, [1] the
/// walked shape (a type for `fields`, a value for `indices` and for a sequence), [2] the body (a
/// block). The load holds the names of the state and the generator's bindings; the rounds are the
/// fields of `T`, the positions of `ts`, or the elements of the sequence. `byIndices` and
/// `bySequence` are never both set, and neither is set for `fields`.
class StaticLoopLoad : public DataLoad {
  public:
    StaticLoopLoad(
        std::vector<Reference> state, std::string valueName, std::string typeName,
        std::string tagsName = {}, bool byIndices = false, bool bySequence = false,
        size_t nameCount = 0, std::vector<node_ptr_t> stateTypes = {})
        : DataLoad(DataType::StaticLoop), state_(std::move(state)),
          valueName_(std::move(valueName)), typeName_(std::move(typeName)),
          tagsName_(std::move(tagsName)), byIndices_(byIndices), bySequence_(bySequence),
          nameCount_(nameCount), stateTypes_(std::move(stateTypes)) {}

    const std::vector<Reference> &state() const { return state_; }
    /// The type written for each state of the head, in the order `state()` gives it; the entry is
    /// empty where that state writes none (which the semantic stage refuses: a head states the
    /// type of all its states or of none).
    const std::vector<node_ptr_t> &stateTypes() const { return stateTypes_; }
    const std::string &valueName() const { return valueName_; }
    const std::string &typeName() const { return typeName_; }
    /// The third name of `(n, F, tags)`: see `StaticForLoad::tagsName`.
    const std::string &tagsName() const { return tagsName_; }
    /// How many names the head writes, in all: see `StaticForLoad::nameCount`.
    size_t nameCount() const { return nameCount_; }
    bool byIndices() const { return byIndices_; }
    /// The head is `in <序列>`: the written sequence, whose elements the compiler must work out
    /// (a constant interval today). Only one name is bound, the element itself, not a position.
    bool bySequence() const { return bySequence_; }
    const std::string toString() const override { return "StaticLoop"; }
    const std::string geneCode() const override { return "static loop"; }

  private:
    std::vector<Reference> state_;
    std::string valueName_;
    std::string typeName_;
    std::string tagsName_;
    bool byIndices_   = false;
    bool bySequence_  = false;
    size_t nameCount_ = 0;
    std::vector<node_ptr_t> stateTypes_;
};

/// `t.[key]`: children [0] the target, [1] the key expression. The key must be a compile-time
/// constant (a literal or the `n` of an enclosing `static for`); the graph builder decides.
class StaticAccessLoad : public DataLoad {
  public:
    StaticAccessLoad() : DataLoad(DataType::StaticAccess) {}

    const std::string toString() const override { return "StaticAccess"; }
    const std::string geneCode() const override { return ".[]"; }
};

/// `static error "…"`: the library's own static failure (types/structure.cn.md 2.6). Child [0]
/// is the message literal; the text is the literal's value, never a computed string.
class StaticErrorLoad : public DataLoad {
  public:
    StaticErrorLoad() : DataLoad(DataType::StaticError) {}

    const std::string toString() const override { return "StaticError"; }
    const std::string geneCode() const override { return "static error"; }
};

/// `E::[key]`: a variant of an enum named by a compile-time key. Child [0] is the key
/// expression; the path of the enum is held in `ref_`. The key must be a compile-time string
/// constant (a literal or the `v` of an enclosing `static for`); the graph builder resolves
/// the variant where the value is built.
class EnumVariantValueLoad : public DataLoad {
  public:
    explicit EnumVariantValueLoad(const Reference &ref)
        : DataLoad(DataType::EnumVariantValue), ref_(ref) {}

    const Reference &ref() const { return ref_; }
    /// The key expression, which is also child [0] of the node; held here so `geneCode` can
    /// write the label back.
    const node_ptr_t &key() const { return key_; }
    void setKey(node_ptr_t key) { key_ = std::move(key); }

    const std::string toString() const override { return "EnumVariantValue: " + ref_.toString(); }
    const std::string geneCode() const override;

  private:
    Reference ref_;
    node_ptr_t key_ = nullptr;
};

/// One arm of a `match`: `case pattern ('|' pattern)* when guard? => arm`.
///
/// A case with `|` becomes one arm per pattern (the graph builder's branch has one value per
/// arm), and the arms share the arm and the guard. Children, always in this order:
///   [0] Data     PATTERN: one per arm, the pattern that arm names;
///   [1] StmtBlock ARM: the body, shared by the arms of the case;
///   [2] Data     GUARD: the condition of `when`, present only when the case has one. It is
///                evaluated in the arm's scope, so it reads the names the pattern binds, and a
///                false guard sends the value on to the cases written after this one.
class MatchCaseLoad : public DataLoad {
  public:
    MatchCaseLoad() : DataLoad(DataType::MatchCase) {}

    const std::string toString() const override {
        if (!funcArm_) {
            return "MatchCase";
        }
        std::string text = "MatchCase: func";
        for (const BodyVarDeclWritten &bodyVar : funcArmBodyVars_) {
            text += " " + bodyVar.name + "(";
            for (size_t i = 0; i < bodyVar.entries.size(); ++i) {
                if (i != 0) {
                    text += ", ";
                }
                text += bodyVar.entries[i];
            }
            text += ")";
        }
        return text;
    }

    /// A `case func` arm's pattern block declares body variables the arm's right side places as a
    /// rule side places the rule's (`body e(s: S) => S`). The arm's pattern is the wildcard for
    /// every reader of patterns, and the arm itself is refused by the type checker at its `case`;
    /// the declaration written here is what those checks read.
    bool funcArm() const { return funcArm_; }
    const std::vector<BodyVarDeclWritten> &funcArmBodyVars() const { return funcArmBodyVars_; }
    void setFuncArm(std::vector<BodyVarDeclWritten> bodyVars) {
        funcArm_         = true;
        funcArmBodyVars_ = std::move(bodyVars);
    }

  private:
    bool funcArm_ = false;
    std::vector<BodyVarDeclWritten> funcArmBodyVars_;
};

/// loop S1 = INIT1, ..., Sk = INITk (for BINDER in SEQUENCE)? (while CONDITION)? (if FILTER)? do
/// BODY
///
/// A loop is an expression with a state (design principles 4.3, the `do` form); a loop that only
/// walks a sequence for its effects has no state (k = 0). The load holds the names:
///   state()    the names of the state, in the order written (k >= 0);
///   binders()  the names the element of each round is given; empty without `for`. A space that
///              pairs several sequences by position hands out one tuple per round, and the round
///              takes one name per component (`for (x, y) in (xs, ys)`), so there is one name per
///              component there and one name without a pair.
/// The node has four children when there is no `if` and five when there is, in this order:
///   [0] Repeated Data INIT1 ... INITk: the first values of the state, evaluated once, outside
///                     the scope of the state names and of the binders; none when k = 0;
///   [1] Optional Data SEQUENCE: what `for` iterates over, evaluated once, outside that scope
///                     too; empty without `for`;
///   [2] Optional Data CONDITION of `while`: evaluated before each round with the state names
///                     in scope (not the binders: the element is taken after the condition
///                     holds); empty without `while`;
///   [3] Optional Data FILTER of `if`: present only when there is an `if`; evaluated after the
///                     condition holds and the element is taken, with the state names and the
///                     binders in scope; a round whose filter does not hold runs no body, leaves
///                     the state where it was and hands out no value;
///   [3 or 4] StmtBlock BODY: evaluated each round with the state names and the binders in scope;
///                     [3] without `if`, [4] with it; its value is the state of the next round,
///                     a k-tuple when k > 1.
/// The value of the expression is the state after the last round: the one value when k = 1,
/// the k-tuple of the values when k > 1. A head of no state hands out what its body gives, one
/// position a round: the delivery is the position's where the type stage has one (an expected
/// stream is a stream, repetition 5), and without one an array where the space is an
/// array/range/string/map and a stream where the space is a stream or the head is `while` alone;
/// void when the body is void. With `for` and `while` both, a round runs while the condition
/// holds and there is an element left.
class LoopExprLoad : public DataLoad {
  public:
    LoopExprLoad(
        std::vector<Reference> state, std::vector<Reference> binders,
        std::vector<node_ptr_t> stateTypes = {})
        : DataLoad(DataType::LoopExpr), state_(std::move(state)), binders_(std::move(binders)),
          stateTypes_(std::move(stateTypes)) {}

    const std::vector<Reference> &state() const { return state_; }
    /// The type written for each state, in the order `state()` gives it; the entry is empty where
    /// that state writes none, which is every state of a head that writes no type at all.
    const std::vector<node_ptr_t> &stateTypes() const { return stateTypes_; }
    /// The state has several names: the body gives, and the loop is, a tuple.
    bool isTuple() const { return state_.size() > 1; }
    bool hasFor() const { return !binders_.empty(); }
    const std::vector<Reference> &binders() const { return binders_; }

    const std::string toString() const override;

  private:
    std::vector<Reference> state_;
    std::vector<Reference> binders_;
    std::vector<node_ptr_t> stateTypes_;
};

/// The head pattern of an `each`: a name (`_` binds nothing), a tuple of patterns, or a struct
/// pattern whose fields name the element's fields (`{ id: k, amount: a }`). The tree is kept whole
/// because `by` reads a name from its own source and the body sees every other name as a
/// projection; the flat `names()` of EachExprLoad is the leaves in written order.
struct EachPattern {
    enum class Kind { Name, Tuple, Struct };
    Kind kind = Kind::Name;
    std::string name;
    /// Struct only: the field names, parallel to `children`. A shorthand `{ k }` has Name("k").
    std::vector<std::string> fieldNames;
    std::vector<EachPattern> children;
};

/// each for X in SPACE (if CONDITION)? (by KEY)? (do BODY)?, or each arrived for X in SPACE ...
///
/// A repetition whose rounds have no order against each other (design repetition). The load holds
/// what the program wrote that is not an expression:
///   arrived()  whether `each` wrote `arrived` and numbers the rounds by the order they finish;
///   names()    the loop variables, the head pattern's leaves in the order written (n >= 1);
///   pattern()  the head pattern tree the names are the leaves of;
///   byName()   the name after `by` (a pattern leaf, or the name `by e = expr` declares);
///   byDefined() whether `by` wrote `= expr` (the key is the expression, not a pattern leaf).
/// The node has children in this order:
///   [0] Repeated Data SPACE: the iteration space, one value evaluated once, outside the scope of
///                     the names; a space that pairs several sequences by position is one tuple
///                     value, and the rounds take its elements' tuple;
///   [1] Optional Data CONDITION of `if`: evaluated each round with the names in scope, before the
///                     body; empty without `if`;
///   [2] StmtBlock     BODY: evaluated each round with the names in scope. Without `do` it is the
///                     one name itself (the parser refuses that for a tuple head);
///   [3] Data KEY: only with `by`; the key expression of a round (`RefDataLoad` of the name when
///                     the clause is a bare name).
class EachExprLoad : public DataLoad {
  public:
    EachExprLoad(
        std::vector<Reference> names, bool arrived = false, EachPattern pattern = {},
        std::string byName = {}, bool byDefined = false)
        : DataLoad(DataType::EachExpr), names_(std::move(names)), arrived_(arrived),
          pattern_(std::move(pattern)), byName_(std::move(byName)), byDefined_(byDefined) {}

    bool arrived() const { return arrived_; }
    const std::vector<Reference> &names() const { return names_; }
    const EachPattern &pattern() const { return pattern_; }
    const std::string &byName() const { return byName_; }
    bool byDefined() const { return byDefined_; }
    bool hasBy() const { return !byName_.empty(); }

    const std::string toString() const override;

  private:
    std::vector<Reference> names_;
    bool arrived_ = false;
    EachPattern pattern_;
    std::string byName_;
    bool byDefined_ = false;
};

/// `edit d from s { 语句 }`, `view d = f { 表达式 }`, and the typed heads `edit d from s => T { …
/// }` and `view d = f => T { … }` (graph-editing design 15.1): a block over a draft. The head binds
/// the name the body reads the block's draft by, and the draft is what the body's operations query
/// or change; the braces are the body, always a block, whose last expression is the block's value
/// and whose `return` ends the block itself.
///   [0] the source the draft is thawed from (the `s` of `edit d from s`, the function of `view`);
///   [1] StmtBlock the body, one block whether the source wrote statements or one expression;
///   [2] the block the head stands for: for an edit, the body as a block followed by the hand-over
///       of the draft name; for a view, the body's statements. The graph builder reads this child;
///   [3] the type the head writes after `=>`, when it writes one.
/// `edit`'s value is the error form of the function its commit publishes (`G!` for a function, or
/// `void!` for a reference), and `view`'s is the body's value. A written head states the
/// declaration the block answers for: for `edit` that is `G`, the new function type its commit
/// checks; for `view` it is the type the body delivers. A head that writes no type takes its type
/// from the block's position; an `edit` with neither answers for the function it opened, and a
/// `view` without either stands for its body's value. The kind of the node says which of the two
/// was written.
class BlockHeadLoad : public DataLoad {
  public:
    BlockHeadLoad(DataType type, Reference root) : DataLoad(type), root_(std::move(root)) {}

    /// The name the block's root is read by in the body: `d` in `edit d from s { … }`.
    const Reference &root() const { return root_; }

    /// A block the parser wrote as `:=` (statements 3.2): the source is the reference's root and
    /// the body assigns the draft. The graph builder marks this edit call so the call is checked
    /// to have a reference source and is not a general operator edit.
    bool isReferenceWrite() const { return referenceWrite_; }
    void markReferenceWrite() { referenceWrite_ = true; }

    const std::string toString() const override;
    const std::string geneCode() const override;

  private:
    Reference root_;
    bool referenceWrite_ = false;
};

/// `try { 语句 }` (design principles 3.6): the block's value with the faults that arise in it
/// turned into error values. The value of the expression is `T!` where the block's value is `T`,
/// and a block whose value already is `U!` keeps `U!`: there is no `U!!`, because the error the
/// block hands out is the error it produced, not a second failure on top of it.
///   [0] StmtBlock the body, one block whether the source wrote statements or one expression.
/// The block is the boundary: at graph-building time it becomes a subgraph of its own and this
/// expression is the one call of it (design principles 3.6, "边界是块"). The source writes no type.
class TryExprLoad : public DataLoad {
  public:
    TryExprLoad() : DataLoad(DataType::TryExpr) {}

    const std::string toString() const override;
    const std::string geneCode() const override;
};

class LiteralLoad : public DataLoad {
  public:
    LiteralLoad(Literal value) : DataLoad(DataType::Literal), value_(value) {}

    const std::string toString() const override { return value_.toString(); }

    const Literal &value() const { return value_; }
    const std::string geneCode() const override;

    /// Set on the pattern literal that a formatted string was lowered to (the `'...'` of
    /// `'...'->format<...>`). A bad format specification is then reported where the
    /// interpolation is, not at the whole string.
    bool fromFormattedString() const { return fromFormattedString_; }
    void setFromFormattedString() { fromFormattedString_ = true; }

    /// Set on the literal of a raw string (`r"..."`, `r#"..."#`). Its text is the value: the
    /// GCT does not run the escape table over it, and a backslash in it is an ordinary character
    /// -- which is what makes `r"C:\dir"` the way to write such a path.
    bool fromRawString() const { return fromRawString_; }
    void setFromRawString() { fromRawString_ = true; }

  private:
    Literal value_;
    bool fromFormattedString_ = false;
    bool fromRawString_       = false;
};

class ArrayDataLoad : public DataLoad {
  public:
    ArrayDataLoad() : DataLoad(DataType::Array) {}

    const std::string toString() const override { return "ArrayData"; }
    const std::string geneCode() const override;
};

class StructDataLoad : public DataLoad {
  public:
    StructDataLoad() : DataLoad(DataType::Struct) {}

    const std::string toString() const override { return "StructData"; }
    const std::string geneCode() const override;
};

class TupleDataLoad : public DataLoad {
  public:
    TupleDataLoad() : DataLoad(DataType::Tuple) {}

    const std::string toString() const override { return "TupleData"; }
    const std::string geneCode() const override;
};

/// `( static for n, F in fields T => e )`: the generator is child 0. The elements come from
/// the rounds in declaration order; the type is `TupleType` of the rounds' value types.
class TupleCompLoad : public DataLoad {
  public:
    TupleCompLoad() : DataLoad(DataType::TupleComp) {}

    const std::string toString() const override { return "TupleComp"; }
    const std::string geneCode() const override;
};

/// `{ static for n, F in fields T => e }`: the generator is child 0. The fields keep the names
/// and order of `T`; the type is a `StructType` of the rounds' value types.
class StructCompLoad : public DataLoad {
  public:
    StructCompLoad() : DataLoad(DataType::StructComp) {}

    const std::string toString() const override { return "StructComp"; }
    const std::string geneCode() const override;
};

/// `T { static for n, F in fields T => e }`: child 0 is the type `T`, child 1 the generator.
/// The result has the field names and the kind of `T`, and the rounds' value types.
class ShapeCompLoad : public DataLoad {
  public:
    ShapeCompLoad() : DataLoad(DataType::ShapeComp) {}

    const std::string toString() const override { return "ShapeComp"; }
    const std::string geneCode() const override;
};

class FuncDataLoad : public DataLoad {
  public:
    FuncDataLoad() : DataLoad(DataType::Func) {} // anonymous function
    FuncDataLoad(const Reference &ref) : DataLoad(DataType::Func), ref_(ref) {}

    const std::string toString() const override { return "FuncData: " + ref_.toString(); }

    const Reference &ref() const { return ref_; }
    /// The declaration's applicability condition: the expression after `when`, or null. It is
    /// not one of the node's children (a body-less declaration has one child), because it is
    /// not part of the signature or the body: it is evaluated when the declaration is
    /// instantiated (design principles 6.4).
    const node_ptr_t &when() const { return when_; }
    void setWhen(const node_ptr_t &when) { when_ = when; }
    const std::string &whenText() const { return whenText_; }
    void setWhenText(std::string text) { whenText_ = std::move(text); }
    /// Whether the declaration's applicability condition is one the pipeline can show to hold for
    /// the program's root function: a single `is_function::<F>()` call on a head type parameter,
    /// or no condition at all. The parser's shape check records this verdict once; the pass
    /// declaration reader and the graph builder's pass check both read it.
    bool whenAppliesToRootFunction() const { return whenAppliesToRootFunction_; }
    void setWhenAppliesToRootFunction(bool applies) { whenAppliesToRootFunction_ = applies; }
    const std::string geneCode() const override;

  private:
    Reference ref_;
    /// Empty until a declaration's `when` sets it (`setWhen`); the two constructors above leave it
    /// out, so the declaration says so here instead.
    node_ptr_t when_ = nullptr;
    std::string whenText_;
    bool whenAppliesToRootFunction_ = true;
};

class RefDataLoad : public DataLoad {
  public:
    RefDataLoad(const Reference &ref) : DataLoad(DataType::Ref), ref_(ref) {}

    const std::string toString() const override {
        std::string text = "RefData: " + ref_.toString();
        if (!whereBindings_.empty()) {
            text += " where";
            for (const WhereBindingWritten &binding : whereBindings_) {
                text += " " + binding.entry;
            }
        }
        return text;
    }

    const Reference &ref() const { return ref_; }
    const std::string geneCode() const override;

    /// The `where` a name is written with (`e where s = first, k = 2 * j`): the entries it gives
    /// values to, in written order; the node's children are those values in the same order. The
    /// parser records the bindings as written -- whether the name is a body variable placed here,
    /// whether the formal declares the entry and gives it one value, is the type checker's rule.
    const std::vector<WhereBindingWritten> &whereBindings() const { return whereBindings_; }
    void addWhereBinding(WhereBindingWritten binding) {
        whereBindings_.push_back(std::move(binding));
    }

  private:
    Reference ref_;
    std::vector<WhereBindingWritten> whereBindings_;
};

/// `constas n`: the name of a dimension, bound by the first parameter type of a signature that
/// writes it (design principles 7.4). Only meaningful inside a `const` type argument; the
/// compiler reports one anywhere else.
class ConstAsLoad : public DataLoad {
  public:
    ConstAsLoad(const Reference &ref) : DataLoad(DataType::ConstAs), ref_(ref) {}

    const std::string toString() const override { return "ConstAsData: " + ref_.toString(); }
    const Reference &ref() const { return ref_; }
    const std::string geneCode() const override;

  private:
    Reference ref_;
};

/// One dimension of a subscript that is a slice, `t[a..b]`, `t[..b]`, `t[a..]`, `t[range(a, b,
/// s)]`: its start, end and step, in that order. A part that was not written is a null load in its
/// slot, an empty part, never an omitted value (design principles 7.4).
class SliceLoad : public DataLoad {
  public:
    SliceLoad() : DataLoad(DataType::Slice) {}

    const std::string toString() const override { return "DataLoad: " + to_string(dataType()); }
    const std::string geneCode() const override;
};

/// One field the pattern of an enum variant names. A tuple variant writes the bindings in
/// order (no name); a struct variant names the field it takes. An empty binding is `_`: the
/// value is matched but not bound.
struct EnumPatternField {
    std::string name;
    std::string binding;
};

/// A pattern over an enum variant, `Shape::Circle(r)` or `Shape::Rect { w, h: height }`: the
/// variant it names and what it binds out of the fields. A variant named by a compile-time key
/// (`case Shape::[v](p)` or `case Shape::[v]`) holds the key expression as child [0], and `ref_`
/// is the enum path it names.
class EnumPatternLoad : public DataLoad {
  public:
    EnumPatternLoad(const Reference &ref, bool structShape)
        : DataLoad(DataType::EnumPattern), ref_(ref), structShape_(structShape) {}

    const Reference &ref() const { return ref_; }
    /// Whether the pattern was written with field names (`{ w, h }`) rather than in order.
    bool structShape() const { return structShape_; }
    std::vector<EnumPatternField> &fields() { return fields_; }
    const std::vector<EnumPatternField> &fields() const { return fields_; }
    /// The compile-time key of a variant written `E::[key]`, which is also child [0] of the
    /// pattern node; nullptr for a pattern written by name. Held here so `geneCode` can write
    /// the label back.
    const node_ptr_t &key() const { return key_; }
    void setKey(node_ptr_t key) { key_ = std::move(key); }

    const std::string toString() const override { return "EnumPattern: " + ref_.toString(); }
    const std::string geneCode() const override;

  private:
    Reference ref_;
    bool structShape_ = false;
    std::vector<EnumPatternField> fields_;
    node_ptr_t key_ = nullptr;
};

} // namespace camel::parse::ast
