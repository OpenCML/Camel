// Copyright (c) the OpenCML Organization
// SPDX-License-Identifier: MIT

/*
 * The parser: expressions.
 *
 * Precedence of expressions, loosest first (the levels of the grammar):
 *
 *   dataExpr        if / match / try, or any expression below
 *   (assignment is not an expression: `assignStmt` is a statement, parsed only as the
 *    expression of a statement -- see parseStmt and parseAssign)
 *   logicalOrExpr   ||                                          left
 *   logicalAndExpr  &&                                          left
 *   orExpr          |                both sides evaluated        left
 *   andExpr         &                both sides evaluated        left
 *   equalityExpr    ===  !==  ==  !=                            left
 *   relationalExpr  <  >  <=  >=                                left
 *   rangeExpr       ..                                          left; looser than `+` and `-`,
 * tighter than the comparisons: `1..n+1` is `1..(n+1)` additiveExpr    +  - left multiplicative  *
 * /  @  %                                  left powerExpr       ^ right nullableExpr    ??  !!
 * right operand: a whole dataExpr unaryExpr       postfix `as T` negExpr         prefix -  !  ~
 * looser than `->` and than `^`, tighter than the other binary operators: `-x->f` is `-(x->f)`,
 * `!xs->is_empty()` is
 *                                    `!(xs->is_empty())`, `-x ^ 2` is `-(x ^ 2)`, `-a * b` is `(-a)
 * * b` linkExpr        ->                                          left annoExpr        [index]
 * (arguments)  <arguments>  .member   postfix, touching accessExpr      .member primaryData name,
 * literal, [array], {struct}, (tuple), lambda
 *
 * Line breaks (rule 2). Where `nl_` is set, an operator that could also start a statement does
 * not continue an expression across a line break: `+`, `-` (a negation) and `@` (an
 * annotation). A symbol of two roles that starts a line has the role that starts something. Every
 * other operator of the table can only be binary and continues the expression wherever it stands. A
 * token the grammar requires (the operand after an operator, `then`, `=>`, a closing bracket) is
 * taken wherever it stands, too.
 */

#include "camel/parse/ast/type_case_words.h"
#include "parser_impl.h"

#include <optional>

namespace camel::parse::syntax {

bool ParserImpl::startsExpr(TK kind) const {
    switch (kind) {
    case TK::Identifier:
    case TK::Integer:
    case TK::Real:
    case TK::Imaginary:
    case TK::String:
    case TK::RawString:
    case TK::MultiStr:
    case TK::FString:
    case TK::KwTrue:
    case TK::KwFalse:
    case TK::KwNull:
    case TK::LParen:
    case TK::LBracket:
    case TK::LBrace:
    case TK::Lt:
    case TK::LAngle:
    case TK::Minus:
    case TK::Plus:
    case TK::Bang:
    case TK::Tilde:
    case TK::KwIf:
    case TK::KwMatch:
    case TK::KwLoop:
    case TK::KwSync:
    case TK::KwStatic:
        return true;
    default:
        return false;
    }
}

/// dataExpr : ctrlExpr | loopExpr | editExpr | viewExpr | tryExpr
/// ctrlExpr : 'if' logicalOrExpr 'then' blockExpr ('else' blockExpr)?
///          | 'match' identRef '{' matchCase+ '}'
///          | 'match' 'type' typeExpr '{' typeCase* '}'
void ParserImpl::parseExpr(bool allowAssignment) {
    Depth depth(*this);
    if (depth.tooDeep()) {
        unexpected({});
        return;
    }
    // `edit` and `view` are contextual keywords (scripts/context-keywords.mjs): they open a block
    // where a name followed by a source stands, and are ordinary names everywhere else (`edit = 5`
    // assigns to a variable of that name). `edit` reads its source after `from`; `=` is still
    // routed to the edit head so the old spelling is refused as a missing `from` rather than read
    // as an ordinary assignment. The head is read at the level of `if`, `match` and `loop`, so it
    // is an operand only in parentheses, as a loop is.
    if (atWord(0, "edit") && peek(1) == TK::Identifier &&
        (peek(2) == TK::KwFrom || peek(2) == TK::Assign)) {
        return parseEditExpr();
    }
    if (atWord(0, "view") && peek(1) == TK::Identifier && peek(2) == TK::Assign) {
        return parseViewExpr();
    }
    // `each` is a contextual keyword: the word opens a repetition only when `for` follows it, or
    // `arrived for`, so `each(xs)`, `xs->each<p>` and `each = 5` keep their ordinary readings.
    // `arrived` is contextual in the same way: it belongs to `each` only when `each` stands before
    // it and `for` follows it.
    if (atWord(0, "each") && peek(1) == TK::KwFor) {
        return parseEachExpr();
    }
    if (atWord(0, "each") && atWord(1, "arrived") && peek(2) == TK::KwFor) {
        return parseEachExpr();
    }
    switch (cur_) {
    case TK::KwIf:
        return parseIf();
    case TK::KwMatch:
        return parseMatch();
    case TK::KwLoop:
        return parseLoop();
    case TK::KwTry:
        return parseTryExpr();
    case TK::KwStatic:
        // `static for` is a statement. only `static loop` is an expression, so a
        // `static for` here keeps its old reading (the token is unexpected below).
        if (peek(1) == TK::KwLoop) {
            return parseStaticLoop();
        }
        return parseAssign(allowAssignment);
    default:
        return parseAssign(allowAssignment);
    }
}

/// assignStmt : logicalOrExpr (('=' | ':=' | '+=' | '-=' | '*=' | '/=' | '%=' | '^=' | '@='
///              | '&=' | '|=') logicalOrExpr)
/// The one statement an assignment is allowed to stand as: the whole expression of a
/// statement. Every other expression is parsed with `allowAssignment` false, so an assignment
/// inside one is refused at its operator instead of being given a value. `:=` is the one-line
/// reference write (statements 3.2): it is parsed here so it has no value, and the AST builder
/// rewrites it as an edit block over the reference.
void ParserImpl::parseAssign(bool allowAssignment) {
    const size_t m = mark();
    parseLogicalOr();
    switch (cur_) {
    case TK::Assign:
    case TK::ColonAssign:
    case TK::PlusAssign:
    case TK::MinusAssign:
    case TK::StarAssign:
    case TK::SlashAssign:
    case TK::PercentAssign:
    case TK::CaretAssign:
    case TK::AtAssign:
    case TK::AmpAssign:
    case TK::PipeAssign:
        if (panic_) {
            return;
        }
        if (!allowAssignment) {
            error(SyntaxError::Kind::AssignmentInExpression, {}, pos_);
            return;
        }
        bump();
        parseLogicalOr();
        close(m, NK::AssignExpr);
        break;
    default:
        break;
    }
}

/// logicalOrExpr : logicalAndExpr ('||' logicalAndExpr)*
void ParserImpl::parseLogicalOr() {
    const size_t m = mark();
    parseLogicalAnd();
    if (cur_ != TK::PipePipe) {
        return;
    }
    while (cur_ == TK::PipePipe && !panic_) {
        bump();
        parseLogicalAnd();
    }
    close(m, NK::LogicalOrExpr);
}

/// logicalAndExpr : orExpr ('&&' orExpr)*
void ParserImpl::parseLogicalAnd() {
    const size_t m = mark();
    parseOr();
    if (cur_ != TK::AmpAmp) {
        return;
    }
    while (cur_ == TK::AmpAmp && !panic_) {
        bump();
        parseOr();
    }
    close(m, NK::LogicalAndExpr);
}

/// orExpr : andExpr ('|' andExpr)*
/// `|` and `&` are ordinary operators that evaluate both sides (and can be overloaded); `||`
/// and `&&` are reserved and evaluate their right side only when it decides the result.
void ParserImpl::parseOr() {
    const size_t m = mark();
    parseAnd();
    if (cur_ != TK::Pipe) {
        return;
    }
    while (cur_ == TK::Pipe && !panic_) {
        bump();
        parseAnd();
    }
    close(m, NK::OrExpr);
}

/// andExpr : equalityExpr ('&' equalityExpr)*
void ParserImpl::parseAnd() {
    const size_t m = mark();
    parseEquality();
    if (cur_ != TK::Amp) {
        return;
    }
    while (cur_ == TK::Amp && !panic_) {
        bump();
        parseEquality();
    }
    close(m, NK::AndExpr);
}

/// equalityExpr : relationalExpr (('===' | '!==' | '==' | '!=') relationalExpr)*
void ParserImpl::parseEquality() {
    const size_t m = mark();
    parseRelational();
    bool any = false;
    while ((cur_ == TK::EqEq || cur_ == TK::NotEq || cur_ == TK::EqEqEq || cur_ == TK::NotEqEq) &&
           !panic_) {
        bump();
        parseRelational();
        any = true;
    }
    if (any) {
        close(m, NK::EqualityExpr);
    }
}

/// relationalExpr : rangeExpr (('<' | '>' | '<=' | '>=') rangeExpr)*
/// Rule 1. `<` is the comparison only as the token Lt (the lexer made a `<` that touches its
/// left operand an LAngle, which the postfix loop of that operand takes). Directly inside an
/// angle-bracket list a `>` closes the list when it touches the token before it or starts its
/// line; after a space on the same line it is the comparison (`xs->filter<(x: int) => x > 1>`).
void ParserImpl::parseRelational() {
    const size_t m = mark();
    parseRange();
    bool any = false;
    while (!panic_) {
        if (cur_ == TK::Gt) {
            if (angle_ != kNone) {
                if (!tok().spaceBefore() || tok().newlineBefore()) {
                    break;
                }
                spacedGt_ = pos_;
            }
        } else if (cur_ != TK::Lt && cur_ != TK::LtEq && cur_ != TK::GtEq) {
            break;
        }
        bump();
        parseRange();
        any = true;
    }
    if (any) {
        close(m, NK::RelationalExpr);
    }
}

/// rangeExpr : '..' additiveExpr?
///           | additiveExpr (('..' | '<>') additiveExpr?)*
/// The range of two numbers and the composition of two functions, one level: `1..n+1` is
/// `1..(n+1)`, and both are looser than `->`, so `x->f <> g` is `(x->f) <> g` (`x->f->g` is the
/// composition by pipe).
/// `..` is the interval and `<>` is the composition; each has one reading (design principles
/// 6.2), and the AST builder tells them apart by the operator token.
/// An interval's two ends are both optional: `a..`, `..b` and `..` are the same value with one
/// end, or both, left out (design principles 6.2). The value's two ends are the `int?` fields of
/// its record, so an end that is not written is a field with no value and the forms are read here
/// rather than refused; a reader that needs a finished end says so where it reads one. A
/// composition has no open form: after `<>` the right operand is written, and a missing one is
/// the error it always was.
/// Inside a subscript the `..` is the slice's separator, and `noRange_` is on there: the
/// dimension reads `a..b` as two ends, not as a range value (see `parseSliceIndices`).
void ParserImpl::parseRange() {
    const size_t m = mark();
    // An operand that continues the line: a `+` or `-` that starts one starts a statement
    // instead (rule 2), so it is not the end the interval leaves out.
    const auto startsOperand = [&]() {
        return startsExpr(cur_) && !(lineBreak() && (cur_ == TK::Plus || cur_ == TK::Minus));
    };
    // `..b` and `..` begin with the separator: the start of the interval is left out.
    if (cur_ == TK::DotDot && !noRange_ && !panic_) {
        bump();
        if (startsOperand()) {
            parseAdditive();
        }
        close(m, NK::RangeExpr);
        return;
    }
    parseAdditive();
    bool any = false;
    while ((cur_ == TK::DotDot || cur_ == TK::LtGt) && !noRange_ && !panic_) {
        const bool interval = cur_ == TK::DotDot;
        bump();
        // A left-out end is the interval's (`a..`); the composition's right operand is written.
        if (startsOperand() || !interval) {
            parseAdditive();
        }
        any = true;
    }
    if (any) {
        close(m, NK::RangeExpr);
    }
}

/// additiveExpr : multiplicativeExpr (('+' | '-') multiplicativeExpr)*
/// Rule 2: a `+` or `-` that starts a line starts a statement.
void ParserImpl::parseAdditive() {
    const size_t m = mark();
    parseMultiplicative();
    bool any = false;
    while ((cur_ == TK::Plus || cur_ == TK::Minus) && !lineBreak() && !panic_) {
        bump();
        parseMultiplicative();
        any = true;
    }
    if (any) {
        close(m, NK::AdditiveExpr);
    }
}

/// multiplicativeExpr : powerExpr (('*' | '/' | '@' | '%') powerExpr)*
/// Rule 2: an `@` that starts a line starts an annotated function declaration.
void ParserImpl::parseMultiplicative() {
    const size_t m = mark();
    parsePower();
    bool any = false;
    while (!panic_) {
        if (cur_ == TK::At) {
            if (lineBreak()) {
                break;
            }
        } else if (cur_ != TK::Star && cur_ != TK::Slash && cur_ != TK::Percent) {
            break;
        }
        bump();
        parsePower();
        any = true;
    }
    if (any) {
        close(m, NK::MultiplicativeExpr);
    }
}

/// powerExpr : nullableExpr ('^' powerExpr)?
/// One level above the multiplicative operators and right-associative: `2 * 3 ^ 2` is 18,
/// `2 ^ 3 ^ 2` is `2 ^ (3 ^ 2)`.
void ParserImpl::parsePower() {
    const size_t m = mark();
    parseNullable();
    if (cur_ == TK::Caret && !panic_) {
        bump();
        parsePower();
        close(m, NK::PowerExpr);
    }
}

/// nullableExpr : unaryExpr (('??' | '!!') dataExpr)?
void ParserImpl::parseNullable() {
    const size_t m = mark();
    parseUnary();
    if ((cur_ == TK::QuestionQuestion || cur_ == TK::BangBang) && !panic_) {
        bump();
        parseExpr();
        close(m, NK::NullableExpr);
    }
}

/// unaryExpr : negExpr ('as' typeExpr)?
/// (The prefix operators `-`, `!` and `~` are taken by negExpr, which stands above `->`.)
/// The right side is always a type, and the type reads its
/// own marks: `x as int..` is a conversion to the stream type. A number or a name written
/// directly after the `...` is not a type, though — `x as int..5` is the interval reading of `...`
/// written where a type stands — and it is reported as such rather than as a stray token.
void ParserImpl::parseUnary() {
    const size_t m = mark();
    parseNeg(false);
    if (cur_ == TK::KwAs && !panic_) {
        bump();
        const uint32_t opToken = prev_;
        parseType();
        if (prev_ != opToken && toks_[prev_].kind == TK::DotDot && adjacent() && !panic_) {
            // What follows the `...` is an expression's far end written without a space, which
            // is the interval reading and nothing else. A `(`, a `[` or an operator after the
            // `...` is not this: `x as f32[3]..[4]` reads its dimension in parseType, and
            // `x as int.. + 1` is the cast plus one.
            switch (cur_) {
            case TK::Integer:
            case TK::Real:
            case TK::Identifier:
            case TK::String:
                error(SyntaxError::Kind::AsRightSideIsType, {}, prev_, opToken);
                break;
            default:
                break;
            }
        }
        close(m, NK::CastExpr);
    }
}

/// linkExpr : annoExpr ('->' annoExpr)*
void ParserImpl::parseLink() {
    const size_t m = mark();
    parseAnno();
    bool any = false;
    while (cur_ == TK::Arrow && !panic_) {
        bump();
        parseAnno();
        any = true;
    }
    if (any) {
        close(m, NK::LinkExpr);
    }
}

/// negExpr : ('-' | '!' | '~') negPower | linkExpr
/// negPower : ('-' | '!' | '~') negPower | linkExpr ('^' negPower)?
/// The minus is always an operator, never part of a number, and reads the same before a
/// literal and before a name: it binds less tightly than `->` and `^` and more tightly than every
/// other binary operator. `-2 ^ 2` is `-(2 ^ 2)`, `-x->f` is `-(x->f)`, `-a * b` is `(-a) * b`.
/// `!` and `~` are at the same level (design principles 6.2): `!xs->is_empty()` is
/// `!(xs->is_empty())`, `!a ^ b` is `!(a ^ b)`. Under a prefix operator the power is taken here;
/// elsewhere it is powerExpr, whose right operand reaches this function too, so `2 ^ -1` has
/// a signed exponent.
void ParserImpl::parseNeg(bool underMinus) {
    const size_t m = mark();
    if (cur_ == TK::Minus || cur_ == TK::Bang || cur_ == TK::Tilde) {
        Depth depth(*this);
        bump();
        parseNeg(true);
        return close(m, NK::UnaryExpr);
    }
    parseLink();
    if (underMinus && cur_ == TK::Caret && !panic_) {
        bump();
        parseNeg(true);
        close(m, NK::PowerExpr);
    }
}

/// annoExpr : accessExpr (indices | parentArgues | structData | angledValues | typeArguments
///  | enumVariantKey | memberAccess | '!')*
/// memberAccess : '.' (IDENTIFIER | INTEGER | REAL | '[' dataExpr ']')
/// Rule 1: an index, a call, an
/// angle-bracket argument list and a member access touch the expression before them. For `<` the
/// lexer has decided already (LAngle). `Shape::Rect { w: 2 }` is a struct variant construction:
/// a struct literal follows a variant path, never a name that could be a value.
/// The postfix `!` is the suffix `!` of `x!` (design principles 3.6): with no space before it, the
/// `!` after a value takes that value out of a `T!`, and the failure it carries becomes a fault.
/// `x != y` and `x!!y` are untouched: `!=`, `!!` and `!==` are tokens of their own.
void ParserImpl::parseAnno() {
    const size_t m = mark();
    bool any       = false;
    if (shapeCompAhead()) {
        // `T { static for ... }` is a value: the same-shape comprehension. Read before the
        // access chain, so `T` is not taken for a name.
        parseShapeComp();
        any = true;
    } else {
        parseAccess();
    }
    while (!panic_) {
        if (adjacent()) {
            if (cur_ == TK::Bang) {
                const size_t mm = mark();
                bump();
                close(mm, NK::BangExpr);
                any = true;
                continue;
            }
            if (cur_ == TK::ColonColon && (peek(1) == TK::Lt || peek(1) == TK::LAngle)) {
                parseTypeArguments();
                any = true;
                continue;
            }
            if (cur_ == TK::ColonColon && peek(1) == TK::LBracket) {
                // `E::[key]`: the variant named by a compile-time key. The key follows the
                // enum's path and nothing else: a name that is not a path is no variant label.
                if (!lastNodeIsRefData()) {
                    unexpected({});
                    break;
                }
                parseEnumVariantKey();
                any = true;
                continue;
            }
            // `xs[]` is not an index: the empty brackets are an array literal of their own, as
            // they always were (two statements on a line).
            if (cur_ == TK::LBracket && peek(1) != TK::RBracket) {
                parseIndices();
                any = true;
                continue;
            }
            if (cur_ == TK::LParen) {
                parseParentArgues();
                any = true;
                continue;
            }
            if (cur_ == TK::LAngle) {
                parseAngledValues();
                any = true;
                continue;
            }
        }
        if (cur_ == TK::LBrace && braceIsStruct(0) && lastNodeIsEnumVariantKey()) {
            // `E::[key] { w: ... }`: a variant named by a key takes its whole payload in
            // parentheses (`E::[key](p)`); the named-field braces are no form of its label.
            unexpected({});
            break;
        }
        if (cur_ == TK::LBrace && braceIsStruct(0) && lastRefIsPath()) {
            parseStructData();
            any = true;
            continue;
        }
        if (cur_ == TK::Dot) {
            const TK member = peek(1);
            if (member == TK::LBracket) {
                const size_t mm = mark();
                bump(); // .
                bump(); // [
                parseExpr();
                if (!panic_) {
                    expectListEnd(TK::RBracket);
                }
                close(mm, NK::MemberAccess);
                any = true;
                continue;
            }
            if (member == TK::Identifier || member == TK::Integer || member == TK::Real) {
                const size_t mm = mark();
                bump();
                bump();
                close(mm, NK::MemberAccess);
                any = true;
                continue;
            }
        }
        break;
    }
    if (any) {
        close(m, NK::AnnoExpr);
    }
}

/// enumVariantKey : '::' '[' dataExpr ']'
/// The variant a compile-time key names, written after the enum's path (`E::[v]`): the key is
/// the name of the variant as a string, or the `v` of an enclosing `static for`.
void ParserImpl::parseEnumVariantKey() {
    const size_t m = mark();
    bump(); // ::
    bump(); // [
    parseExpr();
    if (!panic_) {
        expectListEnd(TK::RBracket);
    }
    close(m, NK::EnumVariantKey);
}

/// accessExpr : primaryData ('.' (IDENTIFIER | INTEGER | REAL | '[' dataExpr ']'))*
/// `t.0.1` arrives as `t`, `.`, and the REAL `0.1`: the AST builder splits it. `t.[n]` names a
/// field or an element by a compile-time key instead of a literal name.
void ParserImpl::parseAccess() {
    const size_t m = mark();
    parsePrimary();
    bool any = false;
    while (cur_ == TK::Dot && !panic_) {
        const TK member = peek(1);
        if (member == TK::LBracket) {
            bump(); // .
            bump(); // [
            parseExpr();
            if (!panic_) {
                expectListEnd(TK::RBracket);
            }
            any = true;
            continue;
        }
        if (member != TK::Identifier && member != TK::Integer && member != TK::Real) {
            bump();
            if (isKeyword(cur_)) {
                error(SyntaxError::Kind::KeywordAsName, {e(TK::Identifier)}, pos_);
            } else {
                unexpected({e(TK::Identifier), e(TK::Integer)});
            }
            any = true;
            break;
        }
        bump();
        bump();
        any = true;
    }
    if (any) {
        close(m, NK::AccessExpr);
    }
}

namespace {

/// The bracket that ends the group `open` opens, when `open` opens one in a type.
std::optional<TK> bracketCloser(TK open) {
    switch (open) {
    case TK::LParen:
        return TK::RParen;
    case TK::LBracket:
        return TK::RBracket;
    case TK::LBrace:
        return TK::RBrace;
    case TK::LAngle:
        return TK::Gt;
    default:
        return std::nullopt;
    }
}

} // namespace

/// shapeComp : typeExpr '{' staticForExpr '}'
/// The shape comprehension reads a type first, then fills it from the rounds of a `static for` in
/// the same block spelling as the other comprehensions. The type is a whole type expression, as
/// the rule says and as every type position reads one (design principles 7.6): a name path
/// (`T`, `module::T`), a type call (`Tangent<(float, int)>`), a tuple or a struct type, an array
/// of one of them, a mark over one of them, or `typeof` a name. A value followed by `{` is still
/// not a shape.
///
/// The scan below only decides which of the two readings the `{` belongs to: `parseShapeComp`
/// reads the head again with `parseType`. It walks the token array once, skipping the nesting of
/// the brackets a type may hold, and stops at the first token no type holds, so that a statement
/// written after the head is not read as part of it.
bool ParserImpl::shapeCompAhead() const {
    if (!typeStartsAt(0)) {
        return false;
    }
    // `{ static for ... }` is the comprehension without a head: it takes the shape the generator
    // walks, and a `{` there is a block of the comprehension, not a struct type in front of one.
    if (cur_ == TK::LBrace && peek(1) == TK::KwStatic && peek(2) == TK::KwFor) {
        return false;
    }
    const auto skip = [this](uint32_t &at) {
        do {
            ++at;
        } while (isTrivia(toks_[at].kind));
    };
    std::vector<TK> closers;    // the brackets a group opened inside the type still has to close
    std::optional<TK> previous; // the token before, at the type's own level
    uint32_t at = pos_;
    for (uint32_t step = 0; step < 1024; ++step) {
        const TK kind = toks_[at].kind;
        if (kind == TK::Eof || kind == TK::Semi) {
            return false;
        }
        if (!closers.empty()) {
            // Inside a bracket a type holds whatever that bracket holds (a dimension, a `const`
            // argument, a field's tag, a parameter): only the brackets are read here.
            if (kind == closers.back()) {
                closers.pop_back();
                previous = kind;
            } else if (const auto closer = bracketCloser(kind); closer.has_value()) {
                closers.push_back(*closer);
            }
            skip(at);
            continue;
        }
        if (kind == TK::LBrace) {
            // The brace of the comprehension, or the brace of a struct type written as the head.
            uint32_t after = at;
            skip(after);
            if (toks_[after].kind == TK::KwStatic) {
                skip(after);
                if (toks_[after].kind == TK::KwFor) {
                    return true;
                }
            }
            closers.push_back(TK::RBrace);
            previous = kind;
            skip(at);
            continue;
        }
        if (const auto closer = bracketCloser(kind); closer.has_value()) {
            // `f(x)` is a call and `(x)` a parenthesised value where a type has no call: a `(`
            // opens a type only where a type starts, never after a name or a closing bracket.
            if (kind == TK::LParen && previous.has_value() &&
                (*previous == TK::Identifier || *previous == TK::RParen ||
                 *previous == TK::RBracket || *previous == TK::Gt)) {
                return false;
            }
            if (kind == TK::LAngle && previous != TK::Identifier) {
                return false;
            }
            closers.push_back(*closer);
            previous = kind;
            skip(at);
            continue;
        }
        const bool nameHere =
            kind == TK::Identifier &&
            (!previous.has_value() || *previous == TK::ColonColon || *previous == TK::KwTypeof);
        if (!nameHere && kind != TK::ColonColon && kind != TK::Question && kind != TK::Bang &&
            kind != TK::DotDot && kind != TK::Ellipsis) {
            return false;
        }
        previous = kind;
        skip(at);
    }
    return false;
}

void ParserImpl::parseShapeComp() {
    const size_t m = mark();
    {
        // The type before `{` is a type position: `(` there always opens a type.
        TypeHeadScope typeHead(*this);
        parseType();
    }
    if (panic_ || !expect(TK::LBrace)) {
        return close(m, NK::ShapeComp);
    }
    parseStaticFor();
    if (!panic_) {
        expectListEnd(TK::RBrace);
    }
    close(m, NK::ShapeComp);
}

/// whereExpr : identRef 'where' whereBinding (',' whereBinding)*
/// whereBinding : identDef '=' dataExpr
/// A `where` suffix on a body variable's name (graph.cn.md 3.6, graph-editing design 2.4): the
/// entries it binds are given the values written on its right, the others connect to the binding
/// of their name where the variable is placed. `where` is not a keyword: it starts the suffix
/// only where a name stands before it and a binding (`name = value`) after it; a variable named
/// `where` reads as any other name, and `where` in another position is an ordinary identifier.
void ParserImpl::parseWhereBinding() {
    const size_t m = mark();
    parseIdentDef();
    if (!panic_ && expect(TK::Assign)) {
        parseExpr();
    }
    close(m, NK::WhereBinding);
}

void ParserImpl::parseWhereExpr() {
    const size_t m = mark();
    parseIdentRef(NK::RefData);
    bump(); // `where`
    parseWhereBinding();
    while (cur_ == TK::Comma && peek(1) == TK::Identifier && !panic_) {
        bump();
        parseWhereBinding();
    }
    close(m, NK::WhereExpr);
}

/// primaryData : identRef | constasData | literal | arrayData | structData | tupleData
///             | funcData
/// A lambda starts with the `func` keyword (design principles 6.4), so a parenthesised list here
/// is always a tuple or a parenthesised expression. A name followed by `where` is the placement
/// of a body variable that substitutes some of its entries (`whereExpr`).
void ParserImpl::parsePrimary() {
    switch (cur_) {
    case TK::Identifier:
        if (peek(1) == TK::Identifier && atWord(1, "where")) {
            return parseWhereExpr();
        }
        return parseIdentRef(NK::RefData);
    case TK::KwConstas:
        // A named dimension is only meaningful in a `const` type argument (`const [constas n]`).
        if (constData_) {
            return parseConstasData();
        }
        break;
    case TK::KwStatic:
        // `static loop` is an expression of its own and `static for` a statement; `static error`
        // followed by a string literal is the library's own static failure; every other `static`
        // starts a call whose invocation is expanded when the surrounding code is built.
        if (peek(1) != TK::KwLoop) {
            if (atWord(1, "error") &&
                (peek(2) == TK::String || peek(2) == TK::RawString || peek(2) == TK::MultiStr)) {
                return parseStaticErrorExpr();
            }
            return parseStaticCallExpr();
        }
        break;
    case TK::Integer:
    case TK::Real:
    case TK::Imaginary:
    case TK::String:
    case TK::RawString:
    case TK::MultiStr:
    case TK::FString:
    case TK::KwTrue:
    case TK::KwFalse:
    case TK::KwNull:
        return parseLiteral();
    case TK::Plus:
        if (literalSignAhead()) {
            return parseLiteral();
        }
        if (lineBreak()) {
            // Rule 2: the line was meant to continue the one before it.
            error(SyntaxError::Kind::LineStartsWithSign, {SyntaxError::Expression}, pos_);
            return;
        }
        break;
    case TK::LBracket:
        return parseArrayData();
    case TK::LBrace:
        return parseStructData();
    case TK::LParen:
        return parseTupleData();
    case TK::KwFunc:
        return parseFuncData();
    default:
        break;
    }
    unexpected({SyntaxError::Expression});
}

/// constasData : 'constas' identDef
/// A named dimension (design principles 7.4): in a parameter type, `constas n` binds `n` the
/// first time it appears; later occurrences write `n` directly.
void ParserImpl::parseConstasData() {
    const size_t m = mark();
    bump();
    parseIdentDef();
    close(m, NK::ConstasData);
}

/// literal : ('+' | '-')? INTEGER | ('+' | '-')? REAL | STRING | MULTI_STR | FSTRING
///         | 'true' | 'false' | 'null'
/// The `-` is taken here in a pattern only (`case -1 =>`); in an expression a minus is the
/// operator of negExpr. A `+` before a number is part of the literal in both.
void ParserImpl::parseLiteral() {
    const size_t m = mark();
    if (cur_ == TK::Plus || cur_ == TK::Minus) {
        bump();
    }
    bump();
    close(m, NK::Literal);
}

/// spreadValue : '...' dataExpr
/// `...e` stands for the elements of `e`, in the position it is written in: the arguments left
/// over (a compile-time tuple, design principles 7.5), an item of an array literal, or the value
/// a repetition's round hands on. A `..` is reported as the spelling `...` and then read as the
/// spread it was meant to be, so one mistake is one sentence.
void ParserImpl::parseSpreadValue() {
    const size_t m = mark();
    bump();
    parseExpr();
    close(m, NK::RestValue);
}

/// indexValue : '...'? dataExpr
/// `...e` is a rest argument: the arguments left over, as a compile-time tuple (design
/// principles 7.5). A leading `..` is not that mark: `..b` and `..` are intervals leaving an end
/// out (design principles 6.2), so they are read as the expression they start, and only the three
/// dots are the rest argument.
void ParserImpl::parseIndexValue() {
    if (cur_ == TK::Ellipsis) {
        parseSpreadValue();
        return;
    }
    parseExpr();
}

/// keyValuePair : identDef ':' dataExpr
void ParserImpl::parseKeyValuePair() {
    const size_t m = mark();
    parseIdentDef();
    if (!panic_ && expect(TK::Colon)) {
        parseExpr();
    }
    close(m, NK::KeyValuePair);
}

/// pairedValues : keyValuePair (',' keyValuePair)*
void ParserImpl::parsePairedValues(TK closer) {
    const size_t m = mark();
    parseKeyValuePair();
    while (cur_ == TK::Comma && peek(1) != closer && !panic_) {
        bump();
        parseKeyValuePair();
    }
    close(m, NK::PairedValues);
}

/// argumentValues : (keyValuePair | indexValue) (',' (keyValuePair | indexValue))*
/// The named arguments of a call come first; a positional one after them is kept as its own
/// `StrayPositional`, so that the call reports it where it is written instead of the parser
/// failing on a name that is not there (design principles 6.4).
void ParserImpl::parseArgumentValues(TK closer) {
    const size_t m = mark();
    if (pairStartsAt(0)) {
        parseKeyValuePair();
    } else {
        const size_t im = mark();
        parseIndexValue();
        close(im, NK::StrayPositional);
    }
    while (cur_ == TK::Comma && peek(1) != closer && !panic_) {
        bump();
        if (pairStartsAt(0)) {
            parseKeyValuePair();
        } else {
            const size_t im = mark();
            parseIndexValue();
            close(im, NK::StrayPositional);
        }
    }
    close(m, NK::PairedValues);
}

/// dataList : dataExpr (',' dataExpr)*
/// Inside brackets a comma before the closing bracket is the bracket's trailing comma.
void ParserImpl::parseDataList(TK closer) {
    const size_t m = mark();
    parseExpr();
    while (cur_ == TK::Comma && peek(1) != closer && !panic_) {
        bump();
        parseExpr();
    }
    close(m, NK::DataList);
}

/// argumentList : indexValues (',' pairedValues)? | pairedValues
/// indexValues  : indexValue (',' indexValue)*
/// Positional arguments come first; the first `name:` starts the named ones. A `...` before
/// that is a positional spread, after it a named one. A positional written after a name is
/// kept for the call to refuse in its parentheses; in angle brackets it stays a parse error.
void ParserImpl::parseArguments(TK closer) {
    if (cur_ == closer) {
        return;
    }
    if (cur_ == TK::Comma && peek(1) == closer) {
        bump();
        return;
    }
    const size_t m = mark();
    bool named     = pairStartsAt(0);
    if (!named) {
        const size_t im = mark();
        parseIndexValue();
        while (cur_ == TK::Comma && peek(1) != closer && !pairStartsAt(1) && !panic_) {
            bump();
            parseIndexValue();
        }
        close(im, NK::IndexValues);
        if (cur_ == TK::Comma && pairStartsAt(1) && !panic_) {
            bump();
            named = true;
        }
    }
    if (named) {
        if (closer == TK::RParen) {
            parseArgumentValues(closer);
        } else {
            parsePairedValues(closer);
        }
    }
    close(m, NK::ArgumentList);
    eat(TK::Comma);
}

/// indices : '[' (sliceIndices | dataExpr) (',' (sliceIndices | dataExpr))* ']'
void ParserImpl::parseIndices() {
    const size_t m = mark();
    bump();
    {
        Scope scope(*this, false);
        parseSliceIndices();
        while (eat(TK::Comma)) {
            if (cur_ == TK::RBracket) {
                break;
            }
            parseSliceIndices();
        }
    }
    if (!panic_) {
        expect(TK::RBracket);
    }
    close(m, NK::Indices);
}

/// sliceIndices : ('..' dataExpr? | dataExpr ('..' dataExpr?)?) | 'range' '(' dataExpr ','
///                dataExpr ',' dataExpr ')'
///
/// One dimension of a subscript. A dimension that writes `..` is a slice: `t[a..b]`, and either
/// end may be left out, `t[..b]` and `t[a..]`, where the omitted end is the array's bound on that
/// side (design principles 6.2). The node keeps the `..` tokens it consumed as children, so which
/// end was written is read from the tree itself and not recovered from token positions: an
/// expression before the first `..` is the start, one after it the end.
///
/// A stepped slice is written with the core's `range(a, b, s)` as the whole dimension
/// (`t[range(0, n, 2)]`): a range value is not an index, so the three parts are read here as the
/// slice's start, end and step, and the `range` token stays in the tree as the marker of that
/// reading. The step is written only this way; a slice has no third `..`.
void ParserImpl::parseSliceIndices() {
    const size_t m = mark();
    NoRangeScope noRange(*this);
    if (atWord(0, "range") && peek(1) == TK::LParen) {
        bump(); // `range`, kept as the marker of the three parts
        if (!panic_ && expect(TK::LParen)) {
            parseExpr();
            if (!panic_ && expect(TK::Comma)) {
                parseExpr();
            }
            if (!panic_ && expect(TK::Comma)) {
                parseExpr();
            }
            if (!panic_) {
                expect(TK::RParen);
            }
        }
        close(m, NK::SliceIndices);
        return;
    }
    if (cur_ == TK::DotDot) {
        bump();
        if (cur_ != TK::Comma && cur_ != TK::RBracket) {
            parseExpr();
        }
        close(m, NK::SliceIndices);
        return;
    }
    parseExpr();
    if (cur_ == TK::DotDot) {
        bump();
        if (cur_ != TK::Comma && cur_ != TK::RBracket) {
            parseExpr();
        }
        close(m, NK::SliceIndices);
        return;
    }
    // An element index: the expression is the whole dimension, and there is no node to close.
}

/// parentArgues : '(' argumentList? ','? ')'
void ParserImpl::parseParentArgues() {
    const size_t m = mark();
    bump();
    {
        Scope scope(*this, false);
        parseArguments(TK::RParen);
    }
    if (!panic_) {
        expectListEnd(TK::RParen);
    }
    close(m, NK::ParentArgues);
}

/// angledValues : '<' argumentList? ','? '>'
void ParserImpl::parseAngledValues() {
    const size_t m      = mark();
    const uint32_t open = pos_;
    bump();
    {
        Scope scope(*this, false, open);
        parseArguments(TK::Gt);
        if (!panic_ && cur_ != TK::Gt) {
            unexpected({e(TK::Comma), e(TK::Gt)});
        }
    }
    eat(TK::Gt);
    close(m, NK::AngledValues);
}

/// typeArguments : '::' '<' (typeList | namedTypeArgument (',' namedTypeArgument)*) ','? '>'
/// namedTypeArgument : IDENTIFIER ':' typeExpr
/// The arguments are all positional or all named (design principles 7.9): `f::<int, string>`
/// or `f::<A: int, B: string>`. The colon says the argument is named, as it does in a parameter
/// and in a field; written with `=` it is an ordinary syntax error at the `=`.
void ParserImpl::parseTypeArguments() {
    const size_t m = mark();
    bump(); // ::
    const uint32_t open = pos_;
    bump(); // < (not an expression's with-argument list)
    {
        Scope scope(*this, false, open);
        if (cur_ == TK::Identifier && peek(1) == TK::Colon) {
            while (!panic_) {
                const size_t named = mark();
                // The name is not optional: `namedTypeArgument` is `IDENTIFIER ':' typeExpr`, and
                // the AST builder reads the name to reach the type parameter it fills
                // (builder.cpp, visitAnnoExpr). `f::<A: int, = string>` wrote a second argument
                // without one; `eat` said nothing and consumed nothing, the node was closed
                // around `= string` alone, and the read of the name it does not have followed a
                // null tree. The name is asked for where it should stand, as everywhere else a
                // name is required (expectName), and the list stops there: what is left of the
                // line belongs to the statement the list stands in and is recovered with it.
                if (cur_ != TK::Identifier) {
                    if (isKeyword(cur_)) {
                        error(SyntaxError::Kind::KeywordAsName, {e(TK::Identifier)}, pos_);
                    } else {
                        unexpected({e(TK::Identifier)});
                    }
                    break;
                }
                bump();
                eat(TK::Colon);
                parseType();
                close(named, NK::NamedTypeArgument);
                if (cur_ != TK::Comma || peek(1) == TK::Gt)
                    break;
                bump();
            }
        } else {
            parseTypeList(TK::Gt);
        }
        eat(TK::Comma);
        expect(TK::Gt);
    }
    close(m, NK::TypeArguments);
}

/// arrayData : '[' ((indexValues ','?) | dataExpr 'for' identRef 'in' dataExpr ('if' dataExpr)?)?
///             ']'
/// An item written `...e` stands for the elements of `e` where it is written, so a literal's items
/// are the same list a subscript's are: the marker is read by `parseIndexValue`, wherever in the
/// list it stands. The sentence of design principles 7.5 that refused the first item is void
/// (docs/design-principles-log.cn.md; docs/design/README.cn.md 9).
void ParserImpl::parseArrayData() {
    const size_t m = mark();
    bump();
    {
        Scope scope(*this, false);
        if (cur_ != TK::RBracket) {
            const size_t im = mark();
            parseIndexValue();
            if (cur_ == TK::KwFor && !panic_) {
                bump();
                parseIdentRef(NK::IdentRef);
                if (!panic_ && expect(TK::KwIn)) {
                    parseExpr();
                    if (eat(TK::KwIf)) {
                        parseExpr();
                    }
                }
            } else {
                while (cur_ == TK::Comma && peek(1) != TK::RBracket && !panic_) {
                    bump();
                    parseIndexValue();
                }
                close(im, NK::IndexValues);
                eat(TK::Comma);
            }
        }
    }
    if (!panic_) {
        expectListEnd(TK::RBracket);
    }
    close(m, NK::ArrayData);
}

/// structData : '{' (pairedValues ','?)? '}' | '{' staticForExpr '}'
/// The second form is a struct comprehension. `{ static for n, F in fields T => e }`
/// builds a struct with the fields of `T`, in declaration order, each holding one round's value.
/// It is written where a value is needed; the `static for` node itself is the one a statement
/// uses, only here its value is taken.
void ParserImpl::parseStructData() {
    const size_t m = mark();
    bump();
    if (cur_ == TK::KwStatic && peek(1) == TK::KwFor) {
        parseStaticFor();
        if (!panic_) {
            expectListEnd(TK::RBrace);
        }
        close(m, NK::StructData);
        return;
    }
    {
        Scope scope(*this, false);
        if (cur_ != TK::RBrace) {
            parsePairedValues(TK::RBrace);
            eat(TK::Comma);
        }
    }
    if (!panic_) {
        expectListEnd(TK::RBrace);
    }
    close(m, NK::StructData);
}

/// tupleData : '(' dataList? ','? ')' | '(' staticForExpr ')'
/// Also the parenthesized expression: one element and no comma. The second form is a tuple
///  comprehension.: `(static for n, F in fields T => e)` has the elements of `T`
/// in declaration order, each one round's value.
void ParserImpl::parseTupleData() {
    const size_t m = mark();
    bump();
    if (cur_ == TK::KwStatic && peek(1) == TK::KwFor) {
        parseStaticFor();
        if (!panic_) {
            expectListEnd(TK::RParen);
        }
        close(m, NK::TupleData);
        return;
    }
    {
        Scope scope(*this, false);
        if (cur_ != TK::RParen && cur_ != TK::Comma) {
            parseDataList(TK::RParen);
        }
        eat(TK::Comma);
    }
    if (!panic_) {
        expectListEnd(TK::RParen);
    }
    close(m, NK::TupleData);
}

/// funcData : 'func' angledParams? parentParams ('=>' typeExpr)? blockExpr
/// A lambda is a function declaration without a name (design principles 6.4): `func (x) { x * x }`,
/// `func (x: int) => int { x }`. Its body is the brace block and its last statement is the value;
/// an expression body is not a lambda's body, it is the block holding that expression.
/// A lambda has no modifier: `sync` is written before a block (design principles 3.4), so a
/// lambda that needs a synchronous body writes `func (x) sync { ... }`.
void ParserImpl::parseFuncData() {
    const size_t m = mark();
    bump(); // `func`
    // A lambda's parameters may leave the type out: it comes from the function type of the
    // position the lambda stands in (design principles 7.9). Its return type and the types
    // written inside its parameters are parsed with the flag off, as everywhere else.
    const bool outerLambdaParams = lambdaParams_;
    lambdaParams_                = true;
    if (cur_ == TK::Lt || cur_ == TK::LAngle) {
        // A pack among the `with` parameters is the same rule on a lambda as on a declaration
        // (design principles 7.6): `func <...ws> (...xs) { ... }`
        // names the `with` list the position gives the value, so the lambda's body can forward it.
        parseAngledParams(true);
    }
    if (cur_ != TK::LParen) {
        lambdaParams_ = outerLambdaParams;
        unexpected({e(TK::LParen)});
        return close(m, NK::FuncData);
    }
    // A lambda's parameter list takes a rest parameter (`func (...xs) { ... }`). It parses here and
    // is refused where its parameters would have to be built: a lambda's rest parameter stands for
    // parameters that come from the function type the lambda stands in, and the front end does not
    // build those yet (the semantic stage names the refusal).
    parseParentParams(true);
    lambdaParams_ = outerLambdaParams;
    if (eat(TK::FatArrow)) {
        parseType();
    }
    if (!panic_) {
        parseBlockExpr();
    }
    close(m, NK::FuncData);
}

/// The `if` of ctrlExpr.
/// An `else` belongs to the nearest `if`, on whatever line it stands.
void ParserImpl::parseIf() {
    const size_t m = mark();
    bump();
    parseLogicalOr();
    if (!eat(TK::KwThen)) {
        if (cur_ == TK::Assign) {
            error(SyntaxError::Kind::AssignmentInCondition, {e(TK::KwThen)}, pos_);
        } else {
            error(SyntaxError::Kind::MissingThen, {e(TK::KwThen)}, pos_);
        }
        return close(m, NK::IfExpr);
    }
    parseBlockExpr();
    if (cur_ == TK::KwElse && !panic_) {
        bump();
        parseBlockExpr();
    }
    close(m, NK::IfExpr);
}

/// The `match` of ctrlExpr: `match` logicalOrExpr '{' matchCase+ '}'.
/// The subject is any expression; the `{` after it opens the cases (a struct literal after a
/// name is read only when the name is a variant path, `Shape::Rect { ... }`).
void ParserImpl::parseMatch() {
    if (peek(1) == TK::KwType) {
        parseMatchType();
        return;
    }
    const size_t m = mark();
    bump();
    parseLogicalOr();
    if (panic_ || !expect(TK::LBrace)) {
        return close(m, NK::MatchExpr);
    }
    {
        Scope scope(*this, true);
        if (cur_ != TK::KwCase) {
            unexpected({e(TK::KwCase)});
        }
        while (cur_ == TK::KwCase && !panic_) {
            parseMatchCase();
        }
        if (!panic_ && cur_ != TK::RBrace) {
            unexpected({e(TK::KwCase), e(TK::RBrace)});
        }
    }
    eat(TK::RBrace);
    close(m, NK::MatchExpr);
}

/// matchTypeExpr : 'match' 'type' typeExpr '{' typeCase* '}'
/// The type after `match type` is a type position (rule 1): a `(` there always opens a
/// type, so `match type () { ... }` is a match on the empty tuple type.
void ParserImpl::parseMatchType() {
    const size_t m = mark();
    bump(); // match
    bump(); // type
    {
        TypeHeadScope typeHead(*this);
        parseType();
    }
    if (panic_ || !expect(TK::LBrace)) {
        return close(m, NK::MatchTypeExpr);
    }
    {
        Scope scope(*this, true);
        while (cur_ == TK::KwCase && !panic_) {
            parseTypeCase();
        }
        if (!panic_ && cur_ != TK::RBrace) {
            unexpected({e(TK::KwCase), e(TK::RBrace)});
        }
    }
    eat(TK::RBrace);
    close(m, NK::MatchTypeExpr);
}

/// typeCase : 'case' typeCasePattern ('|' typeCasePattern)* whenClause? '=>' blockExpr
/// The optional `when` is the guard of the case, the same clause a value-level `match` case
/// carries (design principles 7.5): the case is taken when its pattern
/// matches *and* the condition holds, so a type function can divide by structure and then by
/// property.
void ParserImpl::parseTypeCase() {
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
        parseBlockExpr();
    }
    close(m, NK::TypeCase);
}

/// staticForExpr : 'static' staticForHeader 'do' blockExpr
/// `static for n, F in fields T do 块`：把结构体或元组的字段表在实例化时展开，
/// 每个字段一份块。`n` 是字段名（元组是十进制下标），`F` 是字段类型；两者都只在块内可见。
/// `static for j in indices ts do 块`：把元组 `ts` 的每个位置展开一次，`j`
/// 是这一轮的位置（编译期整数）。两种头共用一个解析函数，只有 `in` 后面的写法不同。
/// 这是展开机制，不是运行期循环：块里没有 SFOR/LOOP 节点，展开出的代码直接在当前图里。
/// The header is shared with `static loop`: the same `for ... in ...` says what is walked, and
/// the two spell one word after it (`do`), as the ordinary loop does -- `=>` follows a type or a
/// value that stands for another (`case`, a rule), and a loop body is neither (design principles
/// 6.1).
/// `fields` 后面是类型位置：`(` 一律按类型读，`fields ()` 是空元组类型。
void ParserImpl::parseStaticFor() {
    const size_t m = mark();
    bump(); // static
    parseStaticForHeader();
    if (!panic_ && expect(TK::KwDo)) {
        parseBlockExpr();
    }
    close(m, NK::StaticForExpr);
}

/// staticForHeader : 'for' (identDef | '_') (',' (identDef | '_'))* 'in'
///                                          ('fields' typeExpr | 'indices' dataExpr)
/// `fields` walks the fields of a type and binds up to three names (`n`, `F`, `tags`); `indices`
/// walks the elements of an ordinary tuple and binds one name (`j`, the position as an integer).
/// The names and the walked shape become children of the node being built (no node of their own,
/// as the parser of `loop` reads its `loopState` nodes directly). `_` is the wildcard of `match`:
/// that position binds nothing. How many names the element gives is a semantic question -- `fields`
/// gives the triple (name, type, tags), every other element gives one thing -- so any number of
/// names is read here and the count is checked where the walked shape is known
/// (`SemanticDiag::StaticHeadNameCount`).
/// The head is written without parentheses, exactly as the ordinary `loop`'s `for i in <序列>`
/// is; `parseStaticLoopHeader` reads its names the same way (`parseStaticForNameList`).
void ParserImpl::parseStaticForHeader() {
    if (!panic_ && expect(TK::KwFor)) {
        parseStaticForNameList();
        if (!panic_ && expect(TK::KwIn)) {
            if (atWord(0, "fields")) {
                bump();
                // `fields` is followed by a type position (rule 1): the `(` there is
                // always a type, so `fields ()` is the empty tuple. `static for` and
                // `static loop` share this header, so the reading is enforced here rather than
                // at either caller.
                TypeHeadScope typeHead(*this);
                parseType();
            } else if (atWord(0, "indices")) {
                // `indices ts` walks a tuple value; `ts` is an ordinary expression, so this is
                // not a type position and `TypeHeadScope` is not entered. Its element is one
                // thing (`j`), so a second name is refused where the shape is known.
                bump();
                parseExpr();
            } else if (!panic_) {
                unexpected({e(TK::Identifier)});
            }
        }
    }
}

/// One name of a `for` head: a name, or `_`, a place that binds nothing (the wildcard of
/// `match`). It is closed as an `identDef` whose text is `_`, so `n, _` keeps both positions
/// and the walked entry still has a type name (`F`) where one is written.
void ParserImpl::parseStaticForName() {
    if (cur_ == TK::Underscore && !panic_) {
        const size_t m = mark();
        bump();
        close(m, NK::IdentDef);
        return;
    }
    parseIdentDef();
}

/// The names of a `for` head, shared by `static for` and `static loop` so that the two spell one
/// head -- any number of names, separated by commas, ending at `in`. How many the element gives
/// is a semantic question (`fields` gives three, everything else one), so a head that names more
/// than that is `SemanticDiag::StaticHeadNameCount`, not a syntax error.
void ParserImpl::parseStaticForNameList() {
    if (panic_) {
        return;
    }
    parseStaticForName();
    while (cur_ == TK::Comma && !panic_) {
        bump();
        parseStaticForName();
    }
}

/// staticLoopExpr : 'static' 'loop' loopState (',' loopState)* staticLoopHeader 'do' blockExpr
/// `static loop acc = 0 for i in 0..5 do 表达式`：在实例化时展开的折叠。状态头与普通的 `loop`
/// 相同（一个名字时结果就是这个值，多个名字时是元组）；`for ... in ...` 这一段与 `static for`
/// 同形，不写括号，只由后面的 `do 表达式` / `=> 块` 区分（头由下面的 `staticLoopHeader` 给出）。
/// 序列是 `in fields T`（按结构体的字段）、`in indices ts`（按元组的位置），或任何编译期能求出的
///  序列（只由编译期常量经可自由排布的运算组成就求值展开）：
/// 常量区间 `a..b`、`range(a, b, step)`、数组字面量与常量数组、编译期元组 `ts`（那时每轮的
/// 名字是该位置的类型）。节点的图 builder 判不出时报 `SemanticDiag::StaticLoopSequenceNotKnown`。
/// 没有 `while`，也没有运行期序列的 `for`，因为轮数必须在编译期确定。`do` 后面是循环体，它的值
/// 是下一轮的状态；展开后没有 LOOP 节点。迭代变量是编译期常量：`acc + i` 和 `t.[i]` 都能写。
void ParserImpl::parseStaticLoop() {
    const size_t m = mark();
    bump(); // static
    bump(); // loop
    for (;;) {
        const size_t sm = mark();
        parseIdentDef();
        if (!panic_ && eat(TK::Colon)) {
            parseType();
        }
        if (panic_ || !expect(TK::Assign)) {
            close(sm, NK::LoopState);
            return close(m, NK::StaticLoopExpr);
        }
        parseLogicalOr();
        close(sm, NK::LoopState);
        if (cur_ == TK::Comma && peek(1) == TK::Identifier &&
            (peek(2) == TK::Assign || peek(2) == TK::Colon) && !panic_) {
            bump();
            continue;
        }
        break;
    }
    parseStaticLoopHeader();
    if (!panic_ && expect(TK::KwDo)) {
        parseBlockExpr();
    }
    close(m, NK::StaticLoopExpr);
}

/// staticErrorExpr : 'static' 'error' (STRING | MULTI_STR)
/// `static error "…"` ends the build where the expression is built and reports the text as the
/// library's own message (types/structure.cn.md 2.6). `error` is an ordinary name everywhere
/// else, so only a string literal after `static error` is this form; `static error(x)` stays a
/// call to a function named `error`. The text is the literal: child [0] is the string literal,
/// which the AST builder keeps and the graph builder reads.
void ParserImpl::parseStaticErrorExpr() {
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
    close(m, NK::StaticErrorExpr);
}

/// staticCallExpr : 'static' annoExpr
/// `static h(x)` expands the call when the code around it is built. Only a call can be expanded;
/// the production keeps the mark and the AST builder hands it to the call's node.
void ParserImpl::parseStaticCallExpr() {
    const size_t m = mark();
    bump(); // static
    parseAnno();
    bool call = false;
    if (!panic_ && !stack_.empty()) {
        const uint32_t word = stack_.back();
        if ((word & Tree::kTokenBit) == 0) {
            const NodeData &node = tree_.nodes_[word];
            if (node.kind == NK::AnnoExpr && node.childCount > 0) {
                const uint32_t last = tree_.children_[node.firstChild + node.childCount - 1];
                call = (last & Tree::kTokenBit) == 0 && tree_.nodes_[last].kind == NK::ParentArgues;
            }
        }
    }
    if (!call && !panic_) {
        unexpected({SyntaxError::Expression});
    }
    close(m, NK::StaticCallExpr);
}

/// staticLoopHeader : 'for' (identDef | '_') (',' (identDef | '_'))* 'in'
///                    ('fields' typeExpr | 'indices' dataExpr | dataExpr)
/// The head is the same one `static for` writes: both read their names with
/// `parseStaticForNameList`, so the two constructs cannot drift apart. The subject after `in` is a
/// type for `fields`, a value for `indices`, and in every other case a sequence the compiler must
/// be able to work out: one rule draws the line (the rules) -- an expression built only from
/// compile-time constants through operations that are pure and cannot fail is evaluated and
/// unrolled, so `a..b`,
/// `range(a, b, step)` with constant arguments, an array literal, a constant array and a
/// compile-time tuple all count, and anything else is refused by the graph builder.
/// The head may name up to three things: `fields` gives the triple (name, type, tags) and every
/// other element gives one thing, and a head that names more than the element has parts is
/// `SemanticDiag::StaticHeadNameCount` (the same reading as `staticForHeader`'s).
void ParserImpl::parseStaticLoopHeader() {
    if (panic_ || !expect(TK::KwFor)) {
        return;
    }
    parseStaticForNameList();
    if (panic_ || !expect(TK::KwIn)) {
        return;
    }
    if (atWord(0, "fields")) {
        bump();
        TypeHeadScope typeHead(*this);
        parseType();
        return;
    }
    if (atWord(0, "indices")) {
        // `indices ts` walks a tuple value; `ts` is an ordinary expression, so this is not a
        // type position and `TypeHeadScope` is not entered. Its element is one thing (`j`).
        bump();
    }
    if (!panic_) {
        parseExpr();
    }
}

/// typeCasePattern : ('struct' | 'tuple' | 'func' | 'array' | 'nullable' | 'fallible' | 'map'
///                    | 'set') | '#' identRef | '_' | typeExpr
/// The shape words are contextual: only here do they name a shape, not a type. `#` names a tag --
/// a fact a type's declaration carries (design principles 9.2, 9.3) -- and what follows is the
/// tag's name, not a shape: `case #leaf` selects the types the `tree` module marked as leaves.
/// Anything else that starts a type is an identity pattern (`case int`, `case f32[...]`,
/// `case T`): the same clause with a type written in it (design principles 7.5).
void ParserImpl::parseTypeCasePattern() {
    const size_t m = mark();
    switch (cur_) {
    case TK::Identifier: {
        const std::string_view word = tree_.tokens().text(pos_);
        if (camel::parse::ast::typeCaseKindOfWord(word).has_value()) {
            bump();
            break;
        }
        if (!typeStartsAt(0)) {
            unexpected({e(TK::Identifier)});
            break;
        }
        TypeHeadScope typeHead(*this);
        parseType();
        break;
    }
    case TK::Hash:
        // A tag pattern: `#` and the name of the tag (`#leaf`). The name is an ordinary name --
        // plain or qualified (`tree::leaf`) -- and is not looked up here: whether a tag of that
        // name is declared is a question for the declaration, not the syntax (design principles
        // 9.3).
        bump();
        parseIdentRef(NK::IdentRef);
        break;
    case TK::Underscore:
        bump();
        break;
    case TK::KwFunc:
        // `func` is a keyword, and here it names the shape of a function type.
        bump();
        break;
    default:
        if (typeStartsAt(0)) {
            TypeHeadScope typeHead(*this);
            parseType();
            break;
        }
        unexpected({e(TK::Identifier), e(TK::Hash), e(TK::Underscore)});
        break;
    }
    close(m, NK::TypeCasePattern);
}

/// matchCase : 'case' pattern ('|' pattern)* whenClause? '=>' blockExpr
/// The optional `when` is the guard of the case (docs/reference/statements.cn.md 4.2; design
/// principles 6.4): the case is taken when its pattern matches *and* the condition holds. The
/// condition is written in the one position a condition is written in (`when` before the body it
/// guards, the same clause a declaration carries), so a `when` after the body is named rather than
/// left as a token that did not fit (`SyntaxDiag::WhenAfterBody`).
void ParserImpl::parseMatchCase() {
    const size_t m = mark();
    bump();
    parsePattern(false, /*allowFunc=*/true);
    while (cur_ == TK::Pipe && !panic_) {
        bump();
        parsePattern(false, /*allowFunc=*/true);
    }
    if (!panic_ && atWord(0, "when")) {
        parseWhenClause();
    }
    if (!panic_ && expect(TK::FatArrow)) {
        parseBlockExpr();
    }
    // `case p => e when c`: the guard of a case belongs before the body, like a declaration's
    // condition. The trailing form is not read as a guard and is not reported as a token that
    // did not fit: the program is told where the guard belongs.
    if (!panic_ && cur_ == TK::Identifier && tree_.tokens_.text(pos_) == "when") {
        error(SyntaxError::Kind::WhenAfterBody, {}, pos_);
        bump(); // `when`: consumed, so the parse goes on after the guard
        parseExpr();
    }
    close(m, NK::MatchCase);
}

/// funcPattern : 'func' parentParams? '{' (funcPatternLet | bodyParam)* '}'
/// funcPatternLet : 'let' identDef '=' dataExpr
/// A function-value pattern, the pattern of a `case func` arm of a `match` on a function value
/// (graph.cn.md 3.7.2, graph-editing design 2.5): the entries of the matched function's body as
/// its parameter list, and a block that names the values the body computes (`let k = 0.01`) and
/// the body variables it declares (`body e(m: Model, d: Batch, k: float) => Model`). A block is
/// read only after `func` inside a `match` case's pattern; in an `each` head `func` is not a
/// pattern.
void ParserImpl::parseFuncPatternLet() {
    const size_t m = mark();
    bump(); // `let`
    parseIdentDef();
    if (!panic_ && expect(TK::Assign)) {
        parseExpr();
    }
    close(m, NK::FuncPatternLet);
}

void ParserImpl::parseFuncPattern() {
    const size_t m = mark();
    bump(); // `func`
    if (cur_ == TK::LParen) {
        parseParentParams(false, false, false, false);
    }
    if (!panic_ && expect(TK::LBrace)) {
        while (cur_ != TK::RBrace && cur_ != TK::Eof && !panic_) {
            if (cur_ == TK::KwLet) {
                parseFuncPatternLet();
            } else if (
                atWord(0, "body") && peek(1) == TK::Identifier &&
                (peek(2) == TK::LParen || peek(2) == TK::FatArrow)) {
                parseBodyParam();
            } else {
                unexpected({e(TK::RBrace)});
                break;
            }
            if (!panic_) {
                eat(TK::Semi);
            }
        }
        if (!panic_) {
            expect(TK::RBrace);
        }
    }
    close(m, NK::FuncPattern);
}

/// pattern : 'error' identDef?
///         | identRef (enumVariantKey? (enumTuplePattern | enumStructPattern)?)
///         | literal
///         | '_'
///         | funcPattern
/// fieldPattern : identRef | '_'
/// The fields of a variant are destructured by the enum pattern after its path (`::` followed by
/// `(` or `{`): the variant and the fields it binds. A pattern of its own is a name, a constant
/// literal or `_`; a `(` or a `{` here is refused like any other token that fits nothing.
/// A field of an enum pattern is a `fieldPattern` and nothing else, so nesting
/// (`case Shape::Circle(Shape::Square(x))`) is refused where it is written: what a nested pattern
/// would bind has no meaning in the language, and the reading is not kept for a message.
/// The only pattern of two words is `error e`, the second word of which is the name the error is
/// bound to (design principles 3.7). `error` is a keyword at the start of a pattern, so `case
/// error` is the case that matches the error and binds nothing, and the name it binds is written
/// after it. `when` is not a keyword of the lexer but the guard of a `match` case (and the
/// condition of a declaration), and it is written after the pattern: reading it as the second word
/// here would swallow the guard, so `case error e when c` keeps its condition. A formatted string
/// is not among the literals a pattern takes: an interpolation is not a constant, so `` case `...`
/// `` is refused here, by the same rule that keeps a pattern a constant. `func` is a pattern only
/// where the caller allows it: a `match` arm (`allowFunc`), never an `each` head.
void ParserImpl::parsePattern(bool fieldPosition, bool allowFunc) {
    const size_t m = mark();
    if (allowFunc && cur_ == TK::KwFunc) {
        parseFuncPattern();
        close(m, NK::Pattern);
        return;
    }
    if (fieldPosition) {
        if (cur_ == TK::Underscore) {
            bump();
        } else if (cur_ == TK::Identifier) {
            parseIdentRef(NK::IdentRef);
        } else {
            unexpected({SyntaxError::PatternItem});
        }
        close(m, NK::Pattern);
        return;
    }
    switch (cur_) {
    case TK::Identifier: {
        const bool isError = atWord(0, "error");
        parseIdentRef(NK::IdentRef);
        bool keyed = false;
        if (cur_ == TK::ColonColon && peek(1) == TK::LBracket) {
            parseEnumVariantKey();
            keyed = true;
        }
        if (cur_ == TK::LParen) {
            parseEnumTuplePattern();
        } else if (cur_ == TK::LBrace) {
            if (keyed) {
                // A variant named by a key binds its whole payload: the fields of this variant
                // are not named by the pattern, so `case E::[v] { ... }` is no form of it.
                unexpected({});
            } else {
                parseEnumStructPattern();
            }
        } else if (!keyed && isError && cur_ == TK::Identifier && !atWord(0, "when")) {
            // The second word of `case error e` is the name the error is bound to, and it is a
            // name like any other: `error` is the keyword here, so writing it again asks for a
            // name that is the keyword (`case error error`), which is refused as such. The
            // pattern keeps the shape of the two-word form without the name, so that the case is
            // still read as the error case and one report says what is wrong.
            if (atWord(0, "error")) {
                error(SyntaxError::Kind::KeywordAsName, {e(TK::Identifier)}, pos_);
            } else {
                parseIdentDef();
            }
        }
        break;
    }
    case TK::Underscore:
        bump();
        break;
    default:
        if (cur_ == TK::Integer || cur_ == TK::Real || cur_ == TK::String ||
            cur_ == TK::RawString || cur_ == TK::MultiStr || cur_ == TK::KwTrue ||
            cur_ == TK::KwFalse || cur_ == TK::KwNull || literalSignAhead()) {
            parseLiteral();
        } else {
            unexpected({SyntaxError::PatternItem});
            return;
        }
    }
    close(m, NK::Pattern);
}

/// enumTuplePattern : '(' (fieldPattern (',' fieldPattern)*)? ','? ')'
/// A field the branch does not need is `_`.
void ParserImpl::parseEnumTuplePattern() {
    const size_t m = mark();
    bump();
    {
        Scope scope(*this, false);
        if (cur_ != TK::RParen && cur_ != TK::Comma) {
            parsePattern(/*fieldPosition=*/true);
            while (cur_ == TK::Comma && peek(1) != TK::RParen && !panic_) {
                bump();
                parsePattern(/*fieldPosition=*/true);
            }
        }
        eat(TK::Comma);
    }
    if (!panic_) {
        expectListEnd(TK::RParen);
    }
    close(m, NK::EnumTuplePattern);
}

/// enumStructPattern : '{' (IDENTIFIER (':' fieldPattern)? ','?)* '}'
/// `{ w, h }` binds the fields of those names, `{ w: width }` binds the field `w` to `width`,
/// and `{ w: _ }` binds nothing.
void ParserImpl::parseEnumStructPattern() {
    const size_t m = mark();
    bump();
    {
        Scope scope(*this, false);
        while (cur_ == TK::Identifier && !panic_) {
            bump();
            if (eat(TK::Colon)) {
                parsePattern(/*fieldPosition=*/true);
            }
            if (cur_ != TK::Comma) {
                break;
            }
            bump();
        }
    }
    if (!panic_) {
        expectListEnd(TK::RBrace);
    }
    close(m, NK::EnumStructPattern);
}

/// The head of an `each`: a whole pattern tree, so a tuple can hold structs and a struct can hold
/// tuples (`{ id: k, amount: a }`, `((k, a), (k, p))`). The tuple/struct productions here are the
/// full-pattern forms; `match`'s `enumTuplePattern` keeps its field patterns (`identRef | '_'`).
void ParserImpl::parseEachHeadPattern() {
    if (cur_ == TK::LParen) {
        parseEachHeadTuple();
    } else if (cur_ == TK::LBrace) {
        parseEachHeadStruct();
    } else {
        parsePattern(/*fieldPosition=*/false);
    }
}

/// A full tuple pattern in an `each` head, with a whole pattern per field.
void ParserImpl::parseEachHeadTuple() {
    const size_t m = mark();
    bump();
    {
        Scope scope(*this, false);
        if (cur_ != TK::RParen && cur_ != TK::Comma) {
            const size_t fm = mark();
            if (cur_ == TK::LParen) {
                parseEachHeadTuple();
                close(fm, NK::Pattern);
            } else if (cur_ == TK::LBrace) {
                parseEachHeadStruct();
                close(fm, NK::Pattern);
            } else {
                parsePattern(/*fieldPosition=*/false);
            }
            while (cur_ == TK::Comma && peek(1) != TK::RParen && !panic_) {
                bump();
                const size_t fm2 = mark();
                if (cur_ == TK::LParen) {
                    parseEachHeadTuple();
                    close(fm2, NK::Pattern);
                } else if (cur_ == TK::LBrace) {
                    parseEachHeadStruct();
                    close(fm2, NK::Pattern);
                } else {
                    parsePattern(/*fieldPosition=*/false);
                }
            }
        }
        eat(TK::Comma);
    }
    if (!panic_) {
        expectListEnd(TK::RParen);
    }
    close(m, NK::EnumTuplePattern);
}

/// A full struct pattern in an `each` head: `field` is shorthand for `field: field`, and a field
/// after a colon is a whole pattern.
void ParserImpl::parseEachHeadStruct() {
    const size_t m = mark();
    bump();
    {
        Scope scope(*this, false);
        while (cur_ == TK::Identifier && !panic_) {
            bump();
            if (eat(TK::Colon)) {
                const size_t fm = mark();
                if (cur_ == TK::LParen) {
                    parseEachHeadTuple();
                    close(fm, NK::Pattern);
                } else if (cur_ == TK::LBrace) {
                    parseEachHeadStruct();
                    close(fm, NK::Pattern);
                } else {
                    parsePattern(/*fieldPosition=*/false);
                }
            }
            if (cur_ != TK::Comma) {
                break;
            }
            bump();
        }
    }
    if (!panic_) {
        expectListEnd(TK::RBrace);
    }
    close(m, NK::EnumStructPattern);
}

/// loopExpr : 'loop' loopState (',' loopState)* loopFor loopWhile? loopIf? 'do' loopBody
///          | 'loop' loopState (',' loopState)* loopWhile loopIf? 'do' loopBody
///          | 'loop' loopFor loopWhile? loopIf? 'do' loopBody
/// loopState : identDef (':' typeExpr)? '=' logicalOrExpr
/// loopFor : 'for' (identDef | enumTuplePattern) 'in' logicalOrExpr
/// loopWhile : 'while' logicalOrExpr
/// loopIf : 'if' logicalOrExpr
/// A loop is an expression with a state (design principles 4.3): each
/// name of the state is declared once in the head with its first value, several separated by
/// commas; the expression after `do` is evaluated once per round and its value is the state of
/// the next round (a tuple when the state has several names); the value of the loop is the last
/// state. `for` takes the elements of a sequence one per round, and `while` goes on as long as its
/// condition holds; with both the loop ends when either does. `if` filters the rounds instead: a
/// round whose condition does not hold runs no body, hands out no value and leaves the state where
/// it was, and the next round follows. `while` is checked first, then the element is taken, then
/// the `if` is asked; both may be written, in that order (`for … while … if … do`). `if` does not
/// take the place of `for` or `while`: after a state it is read only when one of them is written,
/// so `loop s = a if c do …` is refused where its `if` stands. A space whose
/// rounds pair several sequences by position is one tuple value, and the head takes one name per
/// sequence as a tuple pattern -- `for (x, y) in (xs, ys)` -- so the round sees the pair; the
/// pattern is the one `match` reads, as in an `each` head.
/// The state may be left out when the loop only walks a sequence -- `loop for x in xs do
/// println(x)`: nothing is carried from one round to the next, so there is no first value to write
/// either. The loop's value is then its body's: a body with a value hands out one position a round,
/// in the space the rounds walk (an array for an array/range/string/map, a stream for a stream or a
/// `while`-only loop), and a body of type void hands out void; the delivery follows the iteration
/// space. `while` alone is still refused (a loop with no state and no sequence would have nothing
/// to end it; 3.10). The first values, the sequence and the condition are operator expressions, not
/// `if`, `match` or an assignment (write those in parentheses), so each ends at the comma or
/// keyword that follows. A comma after a first value starts another name of the state only when a
/// name and
/// `=` follow; otherwise it belongs to what the loop is written in (`f(loop a = 0 for ..., 5)`).
/// What follows `do` is read as what follows `then`: `{ x: 1 }` is a struct, `{ 5 }` a block.
/// A body written `...e` hands on the elements of `e` instead of one value: the round puts a
/// whole segment into what the repetition hands out, where the round stands (
/// docs/design/structures/join.cn.md 2). Only a loop whose head declares no state has that position
/// -- a loop with a state hands on the next state, which is one value -- and the builder refuses
/// the rest by name. `by` is not part of the loop head: it belongs to `each` (5.4), and the parser
/// still reads it here so the builder refuses it by name (`ByOnlyWithEach`).
void ParserImpl::parseLoop() {
    const size_t m = mark();
    bump();
    // `loop for x in xs do ...`: the head opens with the sequence, so there is no state to read.
    // Only `for` may open that way; `loop while c do ...` keeps the reading below (a state, or the
    // complaint that the head has nothing to carry).
    if (cur_ != TK::KwFor || panic_) {
        for (;;) {
            const size_t sm = mark();
            parseIdentDef();
            if (!panic_ && eat(TK::Colon)) {
                parseType();
            }
            if (panic_ || !expect(TK::Assign)) {
                close(sm, NK::LoopState);
                return close(m, NK::LoopExpr);
            }
            parseLogicalOr();
            close(sm, NK::LoopState);
            if (cur_ == TK::Comma && peek(1) == TK::Identifier &&
                (peek(2) == TK::Assign || peek(2) == TK::Colon) && !panic_) {
                bump();
                continue;
            }
            break;
        }
    }
    bool hasLoop = false;
    if (cur_ == TK::KwFor && !panic_) {
        const size_t fm = mark();
        bump();
        // One name per sequence of a paired space: the tuple pattern `match` reads, which is the
        // one an `each` head reads too (`parseEnumTuplePattern`).
        if (cur_ == TK::LParen) {
            parseEnumTuplePattern();
        } else {
            parseIdentDef();
        }
        if (!panic_ && expect(TK::KwIn)) {
            parseLogicalOr();
        }
        close(fm, NK::LoopFor);
        hasLoop = true;
    }
    if (cur_ == TK::KwWhile && !panic_) {
        const size_t wm = mark();
        bump();
        parseLogicalOr();
        close(wm, NK::LoopWhile);
        hasLoop = true;
    }
    if (!hasLoop && !panic_) {
        if (cur_ == TK::KwIf) {
            unexpected({e(TK::KwFor), e(TK::KwWhile)});
        } else {
            unexpected({e(TK::KwFor), e(TK::KwWhile), e(TK::KwIf)});
        }
    }
    if (cur_ == TK::KwIf && !panic_) {
        const size_t im = mark();
        bump();
        parseLogicalOr();
        close(im, NK::LoopIf);
    }
    // `by` belongs to `each` (repetition 5.4): read it here so the builder names it
    // `ByOnlyWithEach` instead of stopping at the word as an ordinary name.
    if (atWord(0, "by") && !panic_) {
        const size_t bm = mark();
        bump();
        parseIdentDef();
        if (eat(TK::Assign)) {
            parseLogicalOr();
        }
        close(bm, NK::EachBy);
    }
    if (!panic_ && expect(TK::KwDo)) {
        parseLoopBody();
    }
    close(m, NK::LoopExpr);
}

/// loopBody : spreadValue | blockExpr
/// What a round hands on is the body's value; `...e` puts the elements of `e` there instead of
/// one value, and every other body is read the way what follows `then` is.
void ParserImpl::parseLoopBody() {
    if (cur_ == TK::DotDot || cur_ == TK::Ellipsis) {
        if (cur_ == TK::DotDot) {
            unexpected({e(TK::Ellipsis)});
        }
        parseSpreadValue();
        return;
    }
    parseBlockExpr();
}

/// eachExpr : 'each' 'arrived'? eachFor eachIf? eachBy?
///            ('do' ('atomic' ('(' dataList ')')? blockBody | loopBody))?
/// eachFor : 'for'? (identDef | enumTuplePattern | enumStructPattern) 'in' logicalOrExpr
/// eachIf : 'if' logicalOrExpr
/// eachBy : 'by' identDef ('=' logicalOrExpr)?
/// A repetition whose rounds have no order against each other (design repetition, `each`). The
/// head reads as `loop`'s does: `for x in xs`, then `if c`, then `do e`, over one iteration space.
/// `arrived` after `each` says the rounds are numbered by the order they finish, not by their
/// place in the space; it is written only there and is an ordinary name elsewhere. A space whose
/// rounds pair several sequences by position is one tuple value, and the head takes one name per
/// sequence as a tuple pattern -- `for (x, y) in (xs, ys)` -- so the round sees the pair; the
/// pattern is the one `match` reads (`parseEnumTuplePattern`), with no variant in front of it
/// because what the head walks is a tuple and not a variant's fields. The body after `do` is read
/// as what follows `then` is; it may be left out when the head names one variable, and then the
/// body is that variable (a tuple pattern names one variable per sequence, so it needs `do`).
/// `atomic` after the `do` makes the rounds indivisible (docs/design/evaluation/concurrency.cn.md
/// 4), and is the only place the word is written; the block after it is the body. The word is a
/// contextual keyword (scripts/context-keywords.mjs): it opens the head only when `for` follows it;
/// `arrived` opens the arrived form only when `each` stands before it and `for` follows it.
void ParserImpl::parseEachExpr() {
    const size_t m = mark();
    bump(); // 'each'
    if (atWord(0, "arrived") && peek(1) == TK::KwFor) {
        bump(); // 'arrived'
    }
    bool tupleHead = false;
    {
        const size_t fm = mark();
        if (!expect(TK::KwFor)) {
            close(fm, NK::EachFor);
            return close(m, NK::EachExpr);
        }
        if (cur_ == TK::LParen) {
            tupleHead = true;
            parseEachHeadPattern();
        } else if (cur_ == TK::LBrace) {
            tupleHead = true;
            parseEachHeadPattern();
        } else {
            parseIdentDef();
        }
        if (!panic_ && expect(TK::KwIn)) {
            parseLogicalOr();
        }
        close(fm, NK::EachFor);
        if (panic_) {
            return close(m, NK::EachExpr);
        }
    }
    if (cur_ == TK::KwIf) {
        const size_t im = mark();
        bump();
        parseLogicalOr();
        close(im, NK::EachIf);
    }
    if (atWord(0, "by") && !panic_) {
        const size_t bm = mark();
        bump();
        parseIdentDef();
        if (eat(TK::Assign)) {
            parseLogicalOr();
        }
        close(bm, NK::EachBy);
    }
    if (cur_ == TK::KwDo && !panic_) {
        bump();
        // `do atomic` is the one place the word is written
        // (docs/design/evaluation/concurrency.cn.md 4): the round of an `each` family body is
        // indivisible, and the block after it is that body.
        if (cur_ == TK::KwAtomic) {
            parseEachAtomicBody();
        } else {
            // A round of an `each` may hand out a run (`...e`) the way a `loop`'s round may.
            parseLoopBody();
        }
    } else if (tupleHead && !panic_) {
        // Without `do` the value is the loop variable, and a tuple pattern names one variable per
        // sequence: which of them the value would be has no answer.
        unexpected({e(TK::KwDo)});
    }
    close(m, NK::EachExpr);
}

/// editExpr : 'edit' identDef 'from' logicalOrExpr ('=>' typeExpr)? stmtBlock
/// viewExpr : 'view' identDef '=' logicalOrExpr ('=>' typeExpr)? stmtBlock
/// A block over a draft (graph-editing design 15.1). `edit d from s` reads as "a draft `d` thawed
/// from `s`": the source is a function value, a reference `T&`, or a writable handle a library
/// hands out. A `view` block still opens its root from a read and keeps `=`. The name is visible in
/// the block and nowhere else, and the head is not an assignment.
/// The braces are the body and are always a block: what follows `then` and `do` may be a struct
/// literal, but here the block is the construct, so `{ name: ... }` is not a struct.
/// A head may write the type the block answers for after `=>` (design 15.1): an `edit` block writes
/// `G`, the new function type its commit answers for, and the block's value is `G!`; a `view` block
/// writes the type its body delivers. A head without one takes its type from the position outside
/// the block, and an `edit` with neither answers for the function it opened; a `view` without
/// either stands for its body's value.
void ParserImpl::parseEditExpr() { parseBlockHeaded(NK::EditExpr); }
void ParserImpl::parseViewExpr() { parseBlockHeaded(NK::ViewExpr); }

void ParserImpl::parseBlockHeaded(NK kind) {
    const size_t m = mark();
    bump(); // 'edit' / 'view'
    parseIdentDef();
    if (panic_ || !(kind == NK::EditExpr ? expect(TK::KwFrom) : expect(TK::Assign))) {
        return close(m, kind);
    }
    parseLogicalOr();
    if (!panic_ && eat(TK::FatArrow)) {
        parseType();
    }
    if (!panic_) {
        parseStmtBlock();
    }
    close(m, kind);
}

/// tryExpr : 'try' stmtBlock
/// A block whose value is fallible (design principles 3.6): the block's own faults become error
/// values, so the value of the expression is `T!` where the block's value is `T`, and a block whose
/// value already is `U!` keeps `U!`. The braces are the block and always a block, as they are after
/// `then` and after `edit`'s root: `try { name: ... }` is not a struct literal. There is no `catch`
/// and no `finally` (`try` has no room for one), so the keyword takes the block and stops there.
void ParserImpl::parseTryExpr() {
    const size_t m = mark();
    bump(); // `try`
    if (!panic_) {
        parseStmtBlock();
    }
    close(m, NK::TryExpr);
}

} // namespace camel::parse::syntax
