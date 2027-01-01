// Copyright (c) the OpenCML Organization
// SPDX-License-Identifier: MIT

/*
 * The parser's state and its helpers, shared by the three files that hold the productions:
 * parser.cpp (program, declarations, statements), parser_expr.cpp (expressions) and
 * parser_type.cpp (types).
 *
 * Building the tree. A production takes a mark (the height of the child stack), pushes the
 * tokens it consumes and lets the productions it calls push their nodes, then closes: the
 * entries above the mark become the children of a new node, which is pushed in their place. A
 * production that turns out to have a single child does not close and leaves that child where
 * it is, which is how the pass-through levels of the grammar leave no node. A left operand is
 * wrapped after the fact by closing from the mark taken before it.
 */

#pragma once

#include "camel/parse/syntax/parser.h"

#include <initializer_list>
#include <string_view>

namespace camel::parse::syntax {

using TK = TokenKind;
using NK = NodeKind;

class ParserImpl {
  public:
    explicit ParserImpl(TokenBuffer tokens);
    Tree run();
    /// One expression, to the end of the buffer (see Parser::parseExpression).
    Tree runExpression();

  private:
    // ---- State ----
    Tree tree_;
    const Token *toks_ = nullptr;
    uint32_t count_    = 0;
    uint32_t pos_      = 0;       // the current token (never trivia)
    uint32_t prev_     = 0;       // the last token consumed
    TK cur_            = TK::Eof; // kind of the current token
    std::vector<uint32_t> stack_; // children of the nodes under construction

    static constexpr uint32_t kNone     = UINT32_MAX;
    static constexpr uint8_t kEmptyNode = 1; // NodeData::flags: the node has no token
    /// NodeData::flags: the name was written with a `...` before it, so it is a pack and not one
    /// type (a type parameter of `::<...A>`, design principles 7.6).
    static constexpr uint8_t kPackName = 2;

    // Layout context (see Scope). `nl_`: a line break before a token that could also start a
    // statement ends the expression. `angle_`: the `<` of the angle-bracket list the parser is
    // directly inside (not inside a bracket or a block nested in it), or kNone.
    bool nl_           = true;
    uint32_t angle_    = kNone;
    bool constData_    = false; // the expression being parsed is a `const` type argument
    uint32_t spacedGt_ = kNone; // a `>` after a space read as a comparison inside angle_
    // The parameter list being parsed belongs to a lambda, where a parameter's type may be
    // left out: it comes from the function type of the position the lambda stands in (design
    // principles 7.9). A function declaration's or a function type's parameters always write
    // their types.
    bool lambdaParams_ = false;
    // The expression being parsed is one dimension of a subscript, where `..` is the slice's
    // separator and not the range operator: `t[a..b]` is a slice, not an index by a range value
    // (design principles 6.2).
    bool noRange_ = false;
    // The comma that follows a bare `uses` entry, while it is still the current token. A comma
    // there may belong to the enclosing list (`g(f: () => int uses fs, n: int)`); when no
    // enclosing list takes it, the error at this token is the missing bracket list, not a token
    // that happens to fit nothing. Cleared as soon as the token is consumed.
    uint32_t bareUsesComma_ = kNone;

    bool panic_     = false; // an error was reported and the parser has not resynchronized
    uint32_t depth_ = 0;     // nesting of expressions, types and blocks
    static constexpr uint32_t kMaxDepth = 400;

    /// Sets the layout context for the inside of a bracket or a block; restores it at the end.
    struct Scope {
        ParserImpl &p;
        bool nl;
        uint32_t angle;
        uint32_t spacedGt;
        Scope(ParserImpl &parser, bool newNl, uint32_t newAngle = kNone)
            : p(parser), nl(parser.nl_), angle(parser.angle_), spacedGt(parser.spacedGt_) {
            p.nl_       = newNl;
            p.angle_    = newAngle;
            p.spacedGt_ = kNone;
        }
        ~Scope() {
            p.nl_       = nl;
            p.angle_    = angle;
            p.spacedGt_ = spacedGt;
        }
    };
    /// Sets `noRange_` for one dimension of a subscript, where `..` separates the two ends of a
    /// slice instead of building a range value; restores it at the end.
    struct NoRangeScope {
        ParserImpl &p;
        bool old;
        NoRangeScope(ParserImpl &parser) : p(parser), old(parser.noRange_) { p.noRange_ = true; }
        ~NoRangeScope() { p.noRange_ = old; }
    };
    /// Sets `constData_` for the expression of a `const` type argument, where `constas` may
    /// appear; restores it at the end.
    struct ConstDataScope {
        ParserImpl &p;
        bool old;
        ConstDataScope(ParserImpl &parser, bool inside) : p(parser), old(parser.constData_) {
            p.constData_ = inside;
        }
        ~ConstDataScope() { p.constData_ = old; }
    };
    /// A type position named by the grammar: after `fields` and after `match type`
    /// the head `(` opens a tuple or a parenthesised type, never a parameter list, so `fields ()`
    /// is the empty tuple type (design principles 7.6). The flag is read and
    /// cleared at the head of the type; a nested type keeps the function-type reading.
    bool typeHead_ = false;
    struct TypeHeadScope {
        ParserImpl &p;
        bool old;
        explicit TypeHeadScope(ParserImpl &parser) : p(parser), old(parser.typeHead_) {
            p.typeHead_ = true;
        }
        ~TypeHeadScope() { p.typeHead_ = old; }
    };
    struct Depth {
        ParserImpl &p;
        explicit Depth(ParserImpl &parser) : p(parser) { ++p.depth_; }
        ~Depth() { --p.depth_; }
        bool tooDeep() const { return p.depth_ > kMaxDepth; }
    };

    // ---- Tokens ----
    bool at(TK kind) const { return cur_ == kind; }
    const Token &tok() const { return toks_[pos_]; }
    /// Kind of the `n`-th token after the current one (0 is the current token).
    TK peek(uint32_t n) const {
        uint32_t i = pos_;
        while (n > 0 && toks_[i].kind != TK::Eof) {
            ++i;
            while (isTrivia(toks_[i].kind)) {
                ++i;
            }
            --n;
        }
        return toks_[i].kind;
    }
    void advance() {
        if (cur_ == TK::Eof) {
            return;
        }
        if (pos_ == bareUsesComma_) {
            bareUsesComma_ = kNone;
        }
        prev_ = pos_;
        do {
            ++pos_;
        } while (isTrivia(toks_[pos_].kind));
        cur_ = toks_[pos_].kind;
    }
    /// Consumes the current token as a child of the node under construction.
    void bump() {
        stack_.push_back(pos_ | Tree::kTokenBit);
        panic_ = false;
        advance();
    }
    bool eat(TK kind) {
        if (cur_ != kind) {
            return false;
        }
        bump();
        return true;
    }
    /// A line break stands before the current token, and line breaks matter here.
    bool lineBreak() const { return nl_ && tok().newlineBefore(); }
    /// The current token touches the one before it.
    bool adjacent() const { return !tok().spaceBefore(); }

    // ---- Tree ----
    size_t mark() const { return stack_.size(); }
    void close(size_t mark, NK kind);

    // ---- Errors ----
    void error(SyntaxError::Kind kind, std::initializer_list<uint8_t> expected, uint32_t at);
    /// The same, with the second token the kind refers to (`aux`): `x as int..5` reports at the
    /// `...` and names the `as` that put a type there.
    void error(
        SyntaxError::Kind kind, std::initializer_list<uint8_t> expected, uint32_t at, uint32_t aux);
    void unexpected(std::initializer_list<uint8_t> expected) {
        error(SyntaxError::Kind::Unexpected, expected, pos_);
    }
    static constexpr uint8_t e(TK kind) { return static_cast<uint8_t>(kind); }
    bool expect(TK kind);
    /// The closing bracket of a list: `,` would have fitted too.
    bool expectListEnd(TK closer);
    /// A name: a keyword in its place is reported as such.
    bool expectName(NK wrapAs);
    void recover(bool inBlock, bool topLevel);

    // ---- Program, declarations, statements (parser.cpp) ----
    void parseProgram();
    bool startsDecl(TK kind) const;
    bool startsStmt(TK kind) const;
    void parseDecl();
    void parseStmt();
    void parseStmtList();
    void parseStmtBlock();
    void parseEachAtomicBody();
    void parseBlockBody();
    void parseBlockExpr();
    void parseModuleName();
    void parseImportDecl();
    void parseBracedImports();
    void parseImportItem();
    void parseExportDecl();
    void parseUsingNamespaceDecl();
    void parseNamespaceDecl();
    /// `namespace` after its front matter, which may carry tags for the block.
    void parseNamespaceDeclRest(size_t m);
    /// One `@` decorator: a value decorator before a function or block, or a type decorator before
    /// a type declaration, whose arguments are types.
    void parseFuncAnno(bool typeTarget);
    /// Whether the declaration the front matter at the current token precedes is a type
    /// declaration. A type decorator reads its angle-bracket arguments as types, a value
    /// decorator as expressions; the declaration word after the front matter decides which.
    bool typeDeclFollowsFrontMatter() const;
    void parseFuncDecl();
    void parseFuncDeclRest(size_t m);
    /// The type parameters a generic declaration declares at its head, `::<T, ...A>` after its name
    /// (design principles 7.5, 7.6): `func first::<T>(xs: T[]): T`, `rule sub_self::<T>(x: T) { ...
    /// }`. A parameter written with `...` is a pack (kPackName).
    void parseTypeParams();
    /// The type parameters of a generic function type, written `<F, G>` without the `::` a
    /// declaration's head uses. They are names: a function type's leading `...` is its with pack.
    void parseFuncTypeParams();
    /// The names and closing `>` of a type parameter list, after its opening `<`. `allowPacks`
    /// is false for a generic function type, whose parameters are names only.
    void parseTypeParamsBody(size_t m, bool allowPacks = true);
    void parseAnnotatedStmt();
    /// The `@` decorators and `#` tag uses before a declaration or a block, in either order.
    /// A decorator reads its arguments as types when the front matter precedes a type
    /// declaration, and as values otherwise.
    void parseFrontMatter(bool typeTarget = false);
    /// At `tag` naming a tag declaration (offset `n`): `tag name(...) on ...`, `tag name on ...`
    /// or `tag name = [...]`.
    bool atTagDecl(uint32_t n) const;
    void parseTagDecl();
    /// One `#` form: `#name`, `#name(args)`, or `#[a, b(v)]` (each member a tagRef).
    void parseTagUse();
    /// tagRef : identRef angledValues?
    void parseTagRef();
    /// tagPositions : tagPositionName (',' tagPositionName)* ','?
    void parseTagPositions();
    /// A position name: `func`, `type`, `field`, `nodes`, `param` (design principles 9.2). The
    /// first three are keywords of the language; all five are names here only.
    void parseTagPositionName();

    /// At `operator` followed by an operator symbol, right after `func`: the name of an
    /// operator overload rather than a function named `operator`.
    bool atOperatorName() const;
    void parseOperatorName();
    /// At the name `rule` (offset `n`) that starts a rule declaration.
    bool atRuleDecl(uint32_t n) const;
    /// At the name `native` (offset `n`) in front of `func`: the declaration has no Camel body
    /// and names the implementation that computes it (design principles 9.4).
    bool atNativeDecl() const;
    /// nativeFrom : 'from' STRING -- where a `native` declaration's implementation lives.
    void parseNativeFrom();
    void parseRuleDecl();
    /// ruleDecl after the tag uses that may precede it; `m` marks where they began.
    void parseRuleDeclRest(size_t m);
    void parseRuleBody();
    /// At the name `fact` (offset `n`, after the `with` parameters and an `export` when they are
    /// written) that starts a fact declaration.
    bool atFactDecl(uint32_t n) const;
    void parseFactDecl();
    /// factDecl after the tags and decorators that may precede it; `m` marks where it began.
    void parseFactDeclRest(size_t m);
    void parseFactBody();
    void parseFactCase();
    void parseFactPattern();
    void parseFactClause();
    /// The index of the token at the offset `n` from the current position, trivia skipped.
    uint32_t tokenIndexAt(uint32_t n) const;
    /// The offset just after the `<...>` whose `<` is at the offset `angle`, or kNone.
    uint32_t afterAngledParams(uint32_t angle) const;
    void parseDataDecl(bool exported = false);
    void parseTypeDecl();
    /// typeDecl after the tags and decorators that may precede it; `m` marks where it began.
    void parseTypeDeclRest(size_t m);
    /// typeParam : identDef | 'constas' identDef ':' typeExpr ('=' dataExpr)?
    ///
    /// A parameter of a type function (design principles 7.6), a type name or a compile-time value
    /// the right-hand side reads, which may write a default (design principles 6.4).
    void parseTypeParam();
    /// At `resource` naming a resource declaration (offset `n`).
    bool atResourceDecl(uint32_t n) const;
    void parseResourceDecl();
    /// resourceClause : ('uses' usesEntry | 'uses' '[' usesEntry (',' usesEntry)* ']' | 'pure')+
    /// The clause after a function's result type (docs/design/evaluation/resources.cn.md 4): the
    /// resources a call touches. `uses` and `pure` are contextual keywords. A bare `uses` names one
    /// resource; two or more are written as one bracket list.
    void parseResourceClause();
    /// usesEntry : 'var'? ( identRef | '*' )
    /// One resource of the clause, and whether the entry writes it (design principles 3.3): an
    /// entry without `var` reads the resource, one with `var` writes it, and a resource read and
    /// written lists both entries. `*` is every resource (docs/reference/evaluation.cn.md 6.6).
    void parseUsesEntry();
    /// whenClause : 'when' ('...' dataExpr | logicalOrExpr)
    /// A declaration's applicability condition, after its signature (design principles 6.4). A
    /// condition written with `...` holds for every member of the pack its body names (5.6).
    void parseWhenClause();
    void parseRetStmt();

    void parseModifiers();
    void parseIdentDef();
    void parseIdentRef(NK kind);
    void parseIdentList();
    void parseBracketedIdents(TK closer, NK kind, bool wildcards = false);
    void parseBodyParam();
    void parseKeyParamPair(
        bool allowRest, bool allowConstas, bool allowConst = false, bool allowBody = false);
    bool parenClosesBeforeArrow() const;
    void parsePairedParams(
        TK closer, bool allowRest, bool allowConstas, bool allowConst = false,
        bool allowBody = false);
    void parseParentParams(
        bool allowRest = false, bool allowConstas = false, bool allowConst = false,
        bool allowBody = false);
    void
    parseAngledParams(bool allowRest = false, bool allowConstas = false, bool allowConst = false);
    void parseEnumType();
    void parseEnumVariant();
    void parseEnumField();
    /// Whether a function declaration follows after the modifiers at the current token.
    uint32_t afterModifiers() const;
    /// The index of the `n`-th token after the current one (0 is the current token), trivia
    /// skipped.
    uint32_t offsetOf(uint32_t n) const {
        uint32_t i = pos_;
        while (n > 0 && toks_[i].kind != TK::Eof) {
            ++i;
            while (isTrivia(toks_[i].kind)) {
                ++i;
            }
            --n;
        }
        return i;
    }
    /// The token at offset `n` is the identifier `word` (a contextual keyword: `tag` and `on`
    /// are not reserved words).
    bool atWord(uint32_t n, std::string_view word) const {
        const uint32_t i = offsetOf(n);
        return toks_[i].kind == TK::Identifier && tree_.tokens_.text(i) == word;
    }
    /// `{` at token offset `n` opens a struct literal: `{ name: ...`, or a struct
    /// comprehension `{ static for...`. Anything else is a block.
    bool braceIsStruct(uint32_t n) const {
        const TK next = peek(n + 1);
        return (next == TK::Identifier && peek(n + 2) == TK::Colon) ||
               (next == TK::KwStatic && peek(n + 2) == TK::KwFor);
    }

    // ---- Expressions (parser_expr.cpp) ----
    bool startsExpr(TK kind) const;
    /// The last closed node is a `RefData` whose path has a `::`: the type of a variant
    /// construction (`Shape::Rect { ... }`) or the constructor of a pattern (`case Shape::Rect …`).
    bool lastRefIsPath() const {
        if (stack_.empty()) {
            return false;
        }
        const uint32_t word = stack_.back();
        if ((word & Tree::kTokenBit) != 0) {
            return false;
        }
        const NodeData &node = tree_.nodes_[word];
        if (node.kind != NK::RefData) {
            return false;
        }
        for (uint32_t token = node.firstToken; token <= node.lastToken; ++token) {
            if (toks_[token].kind == TK::ColonColon) {
                return true;
            }
        }
        return false;
    }
    /// The last closed node is a `RefData`: the name written before `::[key]` is the enum path
    /// of a variant named by a compile-time key (`E::[v]`).
    bool lastNodeIsRefData() const {
        if (stack_.empty()) {
            return false;
        }
        const uint32_t word = stack_.back();
        if ((word & Tree::kTokenBit) != 0) {
            return false;
        }
        return tree_.nodes_[word].kind == NK::RefData;
    }
    /// The last closed node is an `EnumVariantKey`: a keyed label (`E::[key]`) takes no
    /// named-field braces, so `E::[key] { w: ... }` is no construction.
    bool lastNodeIsEnumVariantKey() const {
        if (stack_.empty()) {
            return false;
        }
        const uint32_t word = stack_.back();
        if ((word & Tree::kTokenBit) != 0) {
            return false;
        }
        return tree_.nodes_[word].kind == NK::EnumVariantKey;
    }
    void parseExpr(bool allowAssignment = false);
    void parseAssign(bool allowAssignment = false);
    void parseLogicalOr();
    void parseLogicalAnd();
    void parseEquality();
    void parseRelational();
    void parseRange();
    void parseAdditive();
    void parseMultiplicative();
    void parsePower();
    void parseNullable();
    void parseUnary();
    void parseLink();
    void parseAnno();
    void parseAccess();
    void parsePrimary();
    void parseConstasData();
    void parseLiteral();
    void parseArrayData();
    void parseStructData();
    void parseTupleData();
    void parseShapeComp();
    void parseFuncData();
    void parseIf();
    void parseMatch();
    void parseMatchType();
    void parseStaticFor();
    void parseStaticForHeader();
    void parseStaticForName();
    void parseStaticForNameList();
    void parseStaticLoop();
    void parseStaticLoopHeader();
    void parseStaticCallExpr();
    void parseStaticErrorExpr();
    void parseMatchCase();
    void parseTypeCase();
    void parseTypeCasePattern();
    void parseEnumTuplePattern();
    void parseEnumStructPattern();
    /// `::[key]` after an enum path: the variant named by a compile-time key.
    void parseEnumVariantKey();
    /// `fieldPosition` reads a `fieldPattern` (`identRef | '_'`) instead of a whole `pattern`;
    /// `allowFunc` lets a `match` arm's pattern be a `funcPattern` (`case func … { … }`).
    void parsePattern(bool fieldPosition = false, bool allowFunc = false);
    /// An `each` head pattern: a name, or a tuple/struct pattern whose fields are whole patterns
    /// (nested tuples and structs included). `parseEachHeadPattern` closes the pattern node.
    void parseEachHeadPattern();
    void parseEachHeadTuple();
    void parseEachHeadStruct();
    /// `identRef 'where' identDef '=' dataExpr (',' ...)*`: a body variable's placement whose
    /// entries are substituted by the values written after `where`.
    void parseWhereExpr();
    void parseWhereBinding();
    /// `func parentParams? '{' (funcPatternLet | bodyParam)* '}'`: the pattern of a `case func`
    /// arm of a match on a function value.
    void parseFuncPattern();
    void parseFuncPatternLet();
    void parseLoop();
    void parseEachExpr();
    void parseEditExpr();
    void parseViewExpr();
    /// The right side of an action rule: `edit { … }` with no `name = function` head.
    void parseEditActionExpr();
    void parseTryExpr();
    /// The two productions above, which differ only in the word that opens them and the node kind
    /// the block is closed as.
    void parseBlockHeaded(NK kind);
    void parseOr();
    void parseAnd();
    void parseNeg(bool underMinus);
    void parseIndexValue();
    /// `'...' dataExpr`: a spread, read the same way wherever a position takes one -- an
    /// argument, an array literal's item, the value a repetition's round hands on.
    void parseSpreadValue();
    /// `spreadValue | blockExpr`: what a repetition's round hands on.
    void parseLoopBody();
    void parseKeyValuePair();
    void parsePairedValues(TK closer);
    /// `pairedValues`, and in a call's parentheses also a positional written after a named one,
    /// kept apart so that the call can refuse it (design principles 6.4).
    void parseArgumentValues(TK closer);
    void parseDataList(TK closer);
    void parseArguments(TK closer);
    void parseIndices();
    void parseSliceIndices();
    void parseParentArgues();
    void parseAngledValues();
    void parseAngledTypes();
    void parseTypeArguments();
    bool literalSignAhead() const {
        if ((cur_ != TK::Minus && cur_ != TK::Plus) ||
            (peek(1) != TK::Integer && peek(1) != TK::Real && peek(1) != TK::Imaginary)) {
            return false;
        }
        return true;
    }
    bool pairStartsAt(uint32_t n) const {
        return peek(n) == TK::Identifier && peek(n + 1) == TK::Colon;
    }
    /// A shape comprehension is ahead: a name path, `{`, and the `static for` that fills it.
    bool shapeCompAhead() const;

    // ---- Types (parser_type.cpp) ----
    bool typeStartsAt(uint32_t n) const;
    void parseType();
    void parseArrayType();
    void parseArrayDim();
    void parseSpecType();
    void parseMatchTypeType();
    void parseTypeArm();
    void parseStaticErrorType();
    void parsePrimaryType();
    /// Marks the IdentDef just closed, if `mark` is what it was before the name was read, as one
    /// written with `...` (kPackName).
    void markNameAsPack(size_t mark);
    void parseStructType();
    void parseFuncType();
    void parseTypeList(TK closer);
};

constexpr bool isModifier(TK kind) { return kind == TK::KwSync; }

} // namespace camel::parse::syntax
