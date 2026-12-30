// Copyright (c) the OpenCML Organization
// SPDX-License-Identifier: MIT

/*
 * The parser: type expressions.
 *
 *   typeExpr          T?  T!  T..  T&  (marks, any number, read left to right)
 *   arrayType         T[]
 *   specType          T<arguments>
 *   primaryType       name, {struct}, (T), (tuple), function type, typeof e
 *
 * A type never continues with an operator. The type operators (`A & B`, `A \ B`, `A + B`,
 * `A ^ B`) are not in the language, so writing one where a type is
 * expected is an ordinary syntax error, and the operand of a cast ends at the type: `x as T + U`
 * is a cast to `T` and then the expression's `+ U`.
 */

#include "parser_impl.h"

namespace camel::parse::syntax {

/// Whether the `(` at the current token is closed by a `)` that `=>` follows: a function type whose
/// parameter list starts with a pack written out (`(...ParamsOf<F>) => R`), not a tuple of packs.
bool ParserImpl::parenClosesBeforeArrow() const {
    int depth = 0;
    for (uint32_t n = 0; n < 512; ++n) {
        const TK kind = peek(n);
        if (kind == TK::Eof) {
            return false;
        }
        if (kind == TK::LParen) {
            ++depth;
        } else if (kind == TK::RParen && --depth == 0) {
            return peek(n + 1) == TK::FatArrow;
        }
    }
    return false;
}

/// Whether a type can start at the `n`-th token from the current one. A modifier does not: `sync`
/// is a property of a block, and a function type has none (design principles 3.3).
bool ParserImpl::typeStartsAt(uint32_t n) const {
    const TK kind = peek(n);
    switch (kind) {
    case TK::Identifier:
    case TK::LParen:
    case TK::LBrace:
    case TK::Lt:
    case TK::KwTypeof:
    case TK::KwEnum:
        return true;
    default:
        return false;
    }
}

/// typeExpr : '...' typeExpr | arrayType ('?' | '!' | '..' resourceClause?)*
/// A mark is `?` (may be null), `!` (may have failed) or `..` (the type is a stream). The marks
/// are read left to right and each one wraps what is written before it, with no special case
/// `T?..` is `(T?)..`, the stream of a nullable `T`, and
/// `T..?` is the possibly absent stream. `T..` and `T[...]` are therefore two types.
///
/// A resource clause after `..` belongs to the stream that mark just made: `T.. uses fs` is the
/// stream of `T` whose pull reaches `fs` (`T..` is the open stream). The clause is attached to the
/// innermost stream standing before it, so `T.. uses fs..` is a stream of streams whose inner one
/// names `fs`; a stream returned by a function type takes the function's clause, so a returned
/// stream with a clause of its own is written between parentheses when the function writes one
/// too (`() => (T.. uses fs) uses fs`).
///
/// A dimension written after a stream mark applies to the stream: `T..[3]` is an array of three
/// streams (the builder of the array reports that a stream is linear and cannot be an element —
/// SemanticDiag::StreamInContainer). Written without a stream mark nothing changes: `T?[3]` is
/// still a syntax error, and only the mark that was just read reopens the bracket.
///
/// `&` after a type is the anonymous reference type `T&` (design principles 3.3); it is a mark
/// like `?`, read left to right, so `T?&` is a reference to a nullable `T` and `T&?` is a nullable
/// reference. A named declaration writes `&` on its name (`type X& = T`, `type X&`, `type X& of P`)
/// and is read in `parseTypeDeclRest`. The type operators `A \ B`, `A + B` and `A ^ B` are not in
/// the language; `A of B` is only read in a named reference declaration and its uses.
void ParserImpl::parseType() {
    Depth depth(*this);
    if (depth.tooDeep()) {
        unexpected({});
        return;
    }
    const size_t m = mark();
    if (cur_ == TK::DotDot || cur_ == TK::Ellipsis) {
        // `...E`: a type pack expanded, one member for each member of the packs `E` uses (design
        // principles 7.6). It is read where a type is, and the builder says where it may stand.
        // The body is a whole type expression, so `...A[]` is the expansion of the array type
        // `A[]` and not the array of `...A`: an expansion is one type, and an array of it is
        // written `(...A)[]` or after a parenthesised body. A `...` here is reported as the
        // spelling `...` and read on as the expansion it was meant to be.
        if (cur_ == TK::DotDot) {
            unexpected({e(TK::Ellipsis)});
        }
        bump();
        parseType();
        return close(m, NK::PackType);
    }
    parseArrayType();
    bool any    = false;
    bool stream = false;
    while (!lineBreak() && !panic_) {
        if (cur_ == TK::Question || cur_ == TK::Bang) {
            bump();
            any = true;
            continue;
        }
        if (cur_ == TK::Amp) {
            bump();
            any = true;
            continue;
        }
        if (cur_ == TK::DotDot) {
            bump();
            any    = true;
            stream = true;
            if (atWord(0, "uses") || atWord(0, "pure") || atWord(0, "panic") ||
                atWord(0, "spelling")) {
                parseResourceClause();
            }
            continue;
        }
        if (stream && cur_ == TK::LBracket) {
            // The mark read above is a type of its own: close it, and let the dimensions be
            // read against it as the dimensions of an array type are read against one.
            if (any) {
                close(m, NK::TypeExpr);
                any = false;
            }
            bool anyDim = false;
            while (cur_ == TK::LBracket && !lineBreak() && !panic_) {
                parseArrayDim();
                anyDim = true;
            }
            if (anyDim) {
                close(m, NK::ArrayType);
            }
            stream = false;
            continue;
        }
        break;
    }
    if (any) {
        close(m, NK::TypeExpr);
    }
}

/// arrayType : specType arrayDim+
void ParserImpl::parseArrayType() {
    const size_t m = mark();
    parseSpecType();
    bool any = false;
    while (cur_ == TK::LBracket && !lineBreak() && !panic_) {
        parseArrayDim();
        any = true;
    }
    if (any) {
        close(m, NK::ArrayType);
    }
}

/// arrayDim     : '[' (']' | arrayDimItem (',' arrayDimItem)* ','?)? ']'
/// arrayDimItem : '?' | '...' identDef? | dataExpr
/// A dimension is an unknown extent (`?`, or the empty `[]`), an expression over integers and
/// dimension names, or the trailing pack (`...`, `...rest`). The parser keeps a pack that is not
/// last (and a second pack) so the tree still holds what was written; GCT reports it.
void ParserImpl::parseArrayDim() {
    const size_t m = mark();
    bump();
    {
        Scope scope(*this, false);
        if (cur_ != TK::RBracket && !panic_) {
            while (!panic_) {
                if (cur_ == TK::Question) {
                    bump();
                } else if (cur_ == TK::DotDot || cur_ == TK::Ellipsis) {
                    // The trailing pack of a dimension list is written `...` -- `T[...]` for any
                    // rank, `f32[n, ...rest]` for the rest of them (design principles 7.4). A `...`
                    // is reported as that spelling and read on, so one mistake is one sentence.
                    if (cur_ == TK::DotDot) {
                        unexpected({e(TK::Ellipsis)});
                    }
                    bump();
                    if (cur_ == TK::Identifier) {
                        parseIdentDef();
                    }
                } else {
                    parseExpr();
                }
                if (!eat(TK::Comma) || cur_ == TK::RBracket) {
                    break;
                }
            }
        }
        if (!panic_ && cur_ != TK::RBracket) {
            unexpected({e(TK::Comma), e(TK::RBracket)});
        }
    }
    eat(TK::RBracket);
    close(m, NK::ArrayDim);
}

/// specType   : primaryType ('<' typeOrData (',' typeOrData)* '>')?
/// typeOrData : typeExpr | arrayDim | 'const' dataExpr
/// Rule 1: the `<` of type arguments touches the type (LAngle), as that of `with` arguments.
/// A shape argument (`f32[n, 784]`) is written without `const`; the `const` branch
/// stays for the other constant arguments a module type may take.
void ParserImpl::parseSpecType() {
    const size_t m = mark();
    parsePrimaryType();
    if (cur_ != TK::LAngle || panic_) {
        return;
    }
    const uint32_t open = pos_;
    bump();
    {
        Scope scope(*this, false, open);
        do {
            if (cur_ == TK::KwConst) {
                const size_t cm = mark();
                bump();
                {
                    // A `constas` type argument is a constant expression, and this is the only
                    // position that reads one.
                    ConstDataScope constData(*this, true);
                    parseExpr();
                }
                close(cm, NK::ConstData);
            } else if (cur_ == TK::LBracket) {
                parseArrayDim();
            } else if (
                cur_ == TK::Integer || cur_ == TK::Real || cur_ == TK::Imaginary ||
                cur_ == TK::String || cur_ == TK::RawString || cur_ == TK::MultiStr ||
                cur_ == TK::FString || cur_ == TK::KwTrue || cur_ == TK::KwFalse ||
                cur_ == TK::KwNull ||
                ((cur_ == TK::Plus || cur_ == TK::Minus) &&
                 (peek(1) == TK::Integer || peek(1) == TK::Real))) {
                // A literal written where a type argument stands is a data argument without its
                // `const`; it is kept as one (the typeOrData alternative that is data) so the
                // semantic layer says it is a value where a type is required, instead of the
                // parser refusing the spelling (design principles 7.6: the angle brackets hold
                // types and `const <expression>` values).
                const size_t bm = mark();
                parseLiteral();
                close(bm, NK::ConstData);
            } else {
                parseType();
            }
        } while (!panic_ && eat(TK::Comma));
        if (!panic_ && cur_ != TK::Gt) {
            unexpected({e(TK::Comma), e(TK::Gt)});
        }
    }
    eat(TK::Gt);
    close(m, NK::SpecType);
}

/// angledTypes : '<' typeOrData (',' typeOrData)* '>'
/// The arguments of a type decorator. They are the type arguments a specialization writes
/// after the type's name: the decorated type is the type function's last type argument, so the
/// arguments follow the same rule (`const` marks a value, everything else is a type).
void ParserImpl::parseAngledTypes() {
    const size_t m      = mark();
    const uint32_t open = pos_;
    bump();
    {
        Scope scope(*this, false, open);
        do {
            if (cur_ == TK::KwConst) {
                const size_t cm = mark();
                bump();
                {
                    ConstDataScope constData(*this, true);
                    parseExpr();
                }
                close(cm, NK::ConstData);
            } else if (cur_ == TK::LBracket) {
                parseArrayDim();
            } else {
                parseType();
            }
        } while (!panic_ && eat(TK::Comma));
        if (!panic_ && cur_ != TK::Gt) {
            unexpected({e(TK::Comma), e(TK::Gt)});
        }
    }
    eat(TK::Gt);
    close(m, NK::AngledTypes);
}

/// matchTypeType : 'match' 'type' typeExpr '{' typeArm* '}'
/// A type function's body that chooses by the shape or the identity of a type (design principles
/// 7.6): the cases are those of the `match type` of values, and each gives a type.
void ParserImpl::parseMatchTypeType() {
    const size_t m = mark();
    bump(); // match
    if (!expect(TK::KwType)) {
        return close(m, NK::MatchTypeType);
    }
    {
        TypeHeadScope typeHead(*this);
        parseType();
    }
    if (panic_ || !expect(TK::LBrace)) {
        return close(m, NK::MatchTypeType);
    }
    {
        Scope scope(*this, true);
        while (cur_ == TK::KwCase && !panic_) {
            parseTypeArm();
        }
        if (!panic_ && cur_ != TK::RBrace) {
            unexpected({e(TK::KwCase), e(TK::RBrace)});
        }
    }
    eat(TK::RBrace);
    close(m, NK::MatchTypeType);
}

/// typeArm : 'case' typeCasePattern ('|' typeCasePattern)* whenClause? '=>' typeExpr
/// A case of a type function's `match type` takes the guard a value-level `match` case takes
/// (design principles 7.5): `case _ when is_numeric::<T>() => int[0]` is
/// taken only where the predicate holds, and a case whose guard does not hold falls through to
/// the one written after it.
void ParserImpl::parseTypeArm() {
    const size_t m = mark();
    bump(); // case
    parseTypeCasePattern();
    while (cur_ == TK::Pipe && !panic_) {
        bump();
        parseTypeCasePattern();
    }
    if (!panic_ && atWord(0, "when")) {
        parseWhenClause();
    }
    if (!panic_ && expect(TK::FatArrow)) {
        parseType();
    }
    close(m, NK::TypeArm);
}

/// staticErrorType : 'static' 'error' (STRING | MULTI_STR)
/// `static error "…"` in a type position is the failure a type function's body gives the
/// application that selects it (reference/types.cn.md 8.3): the text is the library's own
/// message, the literal is child [0], and the build reports it at the application that reached
/// it. `error` is an ordinary name everywhere else, so only a string literal after `static error`
/// is this form; `static error(x)` is no type expression.
void ParserImpl::parseStaticErrorType() {
    const size_t m = mark();
    bump(); // static
    bump(); // error
    if (!panic_) {
        if (cur_ == TK::String || cur_ == TK::RawString || cur_ == TK::MultiStr) {
            parseLiteral();
        } else {
            unexpected({e(TK::String)});
        }
    }
    close(m, NK::StaticErrorType);
}

/// primaryType : structType | enumType | identRef | '(' typeExpr ')' | tupleType | funcType
///             | matchTypeType
///             | staticErrorType
///             | 'typeof' dataExpr
/// tupleType   : '(' typeList? ','? ')'
/// A `(` opens a function type when its head is that of a parameter list (`(name:`, `(var`, or
/// an empty list followed by `=>`); otherwise `(T)` is the parenthesized type and anything
/// else a tuple type.
void ParserImpl::parsePrimaryType() {
    // After `fields` and after `match type` the parser is in a type position: the head `(` opens
    // a tuple or a parenthesised type, so `fields ` is the empty tuple type (rule 1).
    // The flag belongs to the head only: a type nested in the parentheses keeps the
    // function-type reading, and a function type at that head is written between one more pair
    // of parentheses (`fields ((x: int) => int)`).
    const bool typeHead = typeHead_;
    typeHead_           = false;
    switch (cur_) {
    case TK::Identifier:
        return parseIdentRef(NK::RefType);
    case TK::KwMatch:
        return parseMatchTypeType();
    case TK::LBrace:
        return parseStructType();
    case TK::KwEnum:
        return parseEnumType();
    case TK::Lt:
        return parseFuncType();
    case TK::KwSync:
        // A function type has no modifiers: `sync` belongs to a block (design principles 3.3).
        return unexpected({SyntaxError::TypeExpression});
    case TK::KwStatic:
        // `static error` followed by a string literal is the failure a body gives where a type
        // stands; every other `static` is no type expression.
        if (atWord(1, "error") &&
            (peek(2) == TK::String || peek(2) == TK::RawString || peek(2) == TK::MultiStr)) {
            return parseStaticErrorType();
        }
        return unexpected({SyntaxError::TypeExpression});
    case TK::KwTypeof: {
        // The operand stops before an assignment: `let v: typeof a = b` declares `v`.
        const size_t m = mark();
        bump();
        if (cur_ == TK::KwIf || cur_ == TK::KwMatch) {
            parseExpr();
        } else {
            parseLogicalOr();
        }
        return close(m, NK::TypeOfExpr);
    }
    case TK::LParen: {
        const TK t1 = peek(1);
        if (!typeHead && (t1 == TK::KwVar || (t1 == TK::Identifier && peek(2) == TK::Colon) ||
                          (t1 == TK::RParen && peek(2) == TK::FatArrow) ||
                          (t1 == TK::DotDot && peek(2) == TK::Identifier && peek(3) == TK::RParen &&
                           peek(4) == TK::FatArrow) ||
                          (t1 == TK::Ellipsis && peek(2) == TK::Identifier &&
                           peek(3) == TK::RParen && peek(4) == TK::FatArrow) ||
                          (t1 == TK::DotDot && parenClosesBeforeArrow()) ||
                          (t1 == TK::Ellipsis && parenClosesBeforeArrow()) ||
                          (t1 == TK::Comma && peek(2) == TK::RParen && peek(3) == TK::FatArrow))) {
            return parseFuncType();
        }
        const size_t m = mark();
        bump();
        bool parenthesized = false;
        {
            Scope scope(*this, false);
            if (cur_ != TK::RParen && cur_ != TK::Comma) {
                const size_t lm = mark();
                // `(...E)` is a tuple of the members `E` stands for, not a parenthesised type.
                const bool pack = cur_ == TK::DotDot || cur_ == TK::Ellipsis;
                parseType();
                if (cur_ == TK::RParen && !pack) {
                    parenthesized = true;
                } else {
                    while (cur_ == TK::Comma && peek(1) != TK::RParen && !panic_) {
                        bump();
                        parseType();
                    }
                    close(lm, NK::TypeList);
                }
            }
            eat(TK::Comma);
        }
        if (!panic_) {
            expectListEnd(TK::RParen);
        }
        return close(m, parenthesized ? NK::ParenType : NK::TupleType);
    }
    default:
        break;
    }
    if (isKeyword(cur_) && cur_ != TK::KwConst) {
        error(SyntaxError::Kind::KeywordAsName, {SyntaxError::TypeExpression}, pos_);
    } else {
        unexpected({SyntaxError::TypeExpression});
    }
}

/// structType  : '{' (keyTypePair (',' keyTypePair)*)? ','? '}'
/// keyTypePair : tagUse* identDef ':' typeExpr
/// A field may be tagged (`#tag x: int`, design principles 9.2).
void ParserImpl::parseStructType() {
    const size_t m = mark();
    bump();
    {
        Scope scope(*this, false);
        while ((cur_ == TK::Identifier || cur_ == TK::Hash) && !panic_) {
            const size_t pm = mark();
            while (cur_ == TK::Hash) {
                parseTagUse();
            }
            parseIdentDef();
            if (expect(TK::Colon)) {
                parseType();
            }
            close(pm, NK::KeyTypePair);
            if (cur_ != TK::Comma || (peek(1) != TK::Identifier && peek(1) != TK::Hash)) {
                break;
            }
            bump();
        }
        eat(TK::Comma);
    }
    if (!panic_) {
        expectListEnd(TK::RBrace);
    }
    close(m, NK::StructType);
}

/// funcType : funcTypeParams? angledParams? parentParams '=>' typeExpr resourceClause? whenClause?
void ParserImpl::parseFuncType() {
    const size_t m = mark();
    bool hasTypeParams = false;
    if (cur_ == TK::Lt || cur_ == TK::LAngle) {
        // `<F>` is the type parameter list of a generic function type; `<x: T>` is the existing
        // with-parameter list of a function type. A with parameter always writes its name and
        // `:`, so the token after the first name tells the two apart. A leading `...` stays the
        // with pack a function type already writes (`<...WithOf<F>>(...)`), not a type parameter:
        // a generic function type's parameters are names.
        const bool typeParams = peek(1) == TK::Identifier && peek(2) != TK::Colon;
        if (typeParams) {
            parseFuncTypeParams();
            hasTypeParams = true;
        } else {
            parseAngledParams(true);
        }
    }
    if (hasTypeParams && (cur_ == TK::Lt || cur_ == TK::LAngle)) {
        parseAngledParams(true);
    }
    if (cur_ != TK::LParen) {
        unexpected({e(TK::LParen)});
        return close(m, NK::FuncType);
    }
    parseParentParams(true);
    if (!panic_ && expect(TK::FatArrow)) {
        parseType();
    }
    if (atWord(0, "uses") || atWord(0, "pure") || atWord(0, "panic") || atWord(0, "spelling")) {
        parseResourceClause();
    }
    if (hasTypeParams && atWord(0, "when")) {
        parseWhenClause();
    }
    close(m, NK::FuncType);
}

/// resourceClause : 'spelling'? ('pure' | 'panic')* ('uses' usesEntry | 'uses' '[' usesEntry
///   (',' usesEntry)* ']' | 'uses' 'only' '[' onlySelector (',' onlySelector)* ']' | 'pure')*
/// onlySelector : 'var'? (identRef | '*' | 'handle')
///
/// What a function type says about the resources a call touches
/// (docs/design/evaluation/resources.cn.md 4): `pure` says none; `uses` names parameters (the
/// values a call touches) and resources (ambient state, a module's resource, or a group of them). A
/// bare `uses` names one resource; two or more are one bracket list. A comma after a bare `uses` is
/// therefore not a second entry: it belongs to the enclosing parameter or field list, as the comma
/// in `g(f: () => int uses fs, n: int)` does. `spelling` is the clause's leading word and says
/// something of the same kind (design principles 10.4): the body may read the spelling of the
/// program -- a name, a source position, creation order and creation numbers, the text a node shows
/// -- which is a capability rather than an effect, so it is written in this clause and carried by
/// the same type. It is leading for the same reason `pure` is: the AST reads both as the clause's
/// own text, and a resource may legitimately be named `spelling`
/// (`uses spelling` names one). `uses`, `pure` and `spelling` are contextual. A `pure` followed by
/// a `uses` is read here and refused when the clause is compiled (PureAndUses), so the error names
/// the two words rather than the token after them.
///
/// `panic` is the fourth word of this position (design principles 3.6): a call of
/// the operator it is written on can fail, and a declaration that leaves it out promises that no
/// call does. It takes no list, unlike `uses`, and it is written beside `pure`. It is consumed in
/// the run of words before `uses` -- the run `Builder::visitResourceClause` reads as the clause's
/// own words -- and not inside the loop below, because `uses panic` names a resource of that name
/// and that spelling is an entry of the list.
void ParserImpl::parseResourceClause() {
    const size_t m = mark();
    bareUsesComma_ = kNone;
    if (atWord(0, "spelling")) {
        bump();
    }
    while (!panic_ && (atWord(0, "pure") || atWord(0, "panic"))) {
        bump();
    }
    while (!panic_ && (atWord(0, "pure") || atWord(0, "uses"))) {
        if (atWord(0, "pure")) {
            bump();
            continue;
        }
        bump(); // `uses`
        if (atWord(0, "only") && peek(1) == TK::LBracket && !panic_) {
            // `uses only [selectors]`: one list, comma-separated; each entry is `[var]` followed by
            // a resource name, `*` or `handle`. `only` is contextual: a resource named `only`
            // still reads as `uses only` when no list follows.
            bump(); // `only`
            bump(); // `[`
            while (!panic_ && cur_ != TK::RBracket) {
                const size_t selector = mark();
                if (cur_ == TK::KwVar) {
                    bump();
                }
                if (cur_ == TK::Star) {
                    bump();
                } else if (atWord(0, "handle")) {
                    bump();
                } else {
                    parseIdentRef(NK::IdentRef);
                }
                close(selector, NK::OnlySelector);
                if (cur_ != TK::Comma) {
                    break;
                }
                bump();
            }
            if (!panic_) {
                expect(TK::RBracket);
            }
            continue;
        }
        if (cur_ == TK::LBracket && !panic_) {
            // Several resources of one clause are one bracket list, comma-separated; a single
            // resource needs no brackets. `uses only [...]` was read above and is a different
            // clause.
            bump(); // `[`
            parseUsesEntry();
            while (!panic_ && cur_ == TK::Comma) {
                bump();
                parseUsesEntry();
            }
            if (!panic_) {
                expect(TK::RBracket);
            }
            continue;
        }
        parseUsesEntry();
        if (!panic_ && cur_ == TK::Comma) {
            bareUsesComma_ = pos_;
        }
    }
    close(m, NK::ResourceClause);
}

/// usesEntry : 'var'? ( identRef | '*' )
///
/// One resource of the clause, written the way a parameter is (design principles 3.3): without
/// `var` the call reads it, with `var` it writes it, and a function that both reads and writes a
/// resource lists both entries. `*` is every resource: `uses *` reads every one, `uses var *`
/// writes every one, and `uses [*, var *]` does both (docs/reference/evaluation.cn.md 6.6);
/// `process::exit` is the one standard declaration that writes every resource. `var` is a
/// reserved word, so an entry that starts with it can only be the written one; a resource whose
/// name is `var` cannot be named in a clause, as it cannot be named anywhere.
void ParserImpl::parseUsesEntry() {
    const size_t m = mark();
    if (cur_ == TK::KwVar) {
        bump();
    }
    if (cur_ == TK::Star) {
        bump();
    } else {
        parseIdentRef(NK::IdentRef);
    }
    close(m, NK::UsesEntry);
}

/// typeList : typeExpr (',' typeExpr)*
void ParserImpl::parseTypeList(TK closer) {
    const size_t m = mark();
    parseType();
    while (cur_ == TK::Comma && peek(1) != closer && !panic_) {
        bump();
        parseType();
    }
    close(m, NK::TypeList);
}

/// enumType : 'enum' '{' (enumVariant (',' enumVariant)*)? ','? '}'
/// A variant without a field list is a unit variant; `Name(T, ...)` carries a tuple and
/// `Name { field: T, ... }` a struct. The names of the fields of a struct variant are part of
/// its declaration, so a variant is written in one of those two shapes only.
void ParserImpl::parseEnumType() {
    const size_t m = mark();
    bump();
    if (!expect(TK::LBrace)) {
        return;
    }
    {
        Scope scope(*this, false);
        if (cur_ == TK::Identifier) {
            parseEnumVariant();
            while (cur_ == TK::Comma && peek(1) == TK::Identifier && !panic_) {
                bump();
                parseEnumVariant();
            }
        }
        eat(TK::Comma);
    }
    if (!panic_) {
        expectListEnd(TK::RBrace);
    }
    close(m, NK::EnumType);
}

/// enumVariant : identDef ('(' typeList? ','? ')' | '{' (enumField (',' enumField)*)? ','? '}')?
void ParserImpl::parseEnumVariant() {
    const size_t m = mark();
    parseIdentDef();
    if (!panic_ && cur_ == TK::LParen) {
        bump();
        {
            Scope scope(*this, false);
            if (cur_ != TK::RParen && cur_ != TK::Comma) {
                parseTypeList(TK::RParen);
            }
            eat(TK::Comma);
        }
        if (!panic_) {
            expectListEnd(TK::RParen);
        }
    } else if (!panic_ && cur_ == TK::LBrace) {
        bump();
        {
            Scope scope(*this, false);
            if (cur_ == TK::Identifier) {
                parseEnumField();
                while (cur_ == TK::Comma && peek(1) == TK::Identifier && !panic_) {
                    bump();
                    parseEnumField();
                }
            }
            eat(TK::Comma);
        }
        if (!panic_) {
            expectListEnd(TK::RBrace);
        }
    }
    close(m, NK::EnumVariant);
}

/// enumField : identDef ':' typeExpr
void ParserImpl::parseEnumField() {
    const size_t m = mark();
    parseIdentDef();
    if (!panic_ && expect(TK::Colon)) {
        parseType();
    }
    close(m, NK::EnumField);
}

} // namespace camel::parse::syntax
