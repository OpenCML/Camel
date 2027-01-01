// Copyright (c) the OpenCML Organization
// SPDX-License-Identifier: MIT

/*
 * The parser: infrastructure, program, declarations and statements.
 * Expressions are in parser_expr.cpp, types in parser_type.cpp.
 */

#include "parser_impl.h"

#include <algorithm>
#include <array>
#include <string_view>

#include "camel/parse/ast/resource_modifiers.h"
#include "camel/parse/syntax/lexer.h"

namespace camel::parse::syntax {

Tree Parser::parse(std::string source) { return parse(Lexer::tokenize(std::move(source))); }

Tree Parser::parse(TokenBuffer tokens) { return ParserImpl(std::move(tokens)).run(); }

Tree Parser::parseExpression(TokenBuffer tokens) {
    return ParserImpl(std::move(tokens)).runExpression();
}

// ---- Node access (cst.h) ----

std::string Node::text() const {
    std::string out;
    const NodeData &d      = tree_->data(id_);
    const TokenBuffer &buf = tree_->tokens();
    if ((d.flags & 1) != 0) {
        return out;
    }
    for (uint32_t i = d.firstToken; i <= d.lastToken; ++i) {
        if (!isTrivia(buf[i].kind)) {
            out.append(buf.text(i));
        }
    }
    return out;
}

Node Node::nodeBy(int filter, size_t nth) const {
    if (tree_ == nullptr) {
        return Node();
    }
    const NodeData &d = tree_->data(id_);
    for (uint32_t i = 0; i < d.childCount; ++i) {
        const uint32_t word = tree_->childWord(d.firstChild + i);
        if ((word & Tree::kTokenBit) == 0 && passes(tree_->data(word).kind, filter)) {
            if (nth == 0) {
                return Node(tree_, word);
            }
            --nth;
        }
    }
    return Node();
}

size_t Node::countBy(int filter) const {
    if (tree_ == nullptr) {
        return 0;
    }
    size_t count      = 0;
    const NodeData &d = tree_->data(id_);
    for (uint32_t i = 0; i < d.childCount; ++i) {
        const uint32_t word = tree_->childWord(d.firstChild + i);
        if ((word & Tree::kTokenBit) == 0 && passes(tree_->data(word).kind, filter)) {
            ++count;
        }
    }
    return count;
}

TokenRef Node::tok(TokenKind k, size_t nth) const {
    if (tree_ == nullptr) {
        return TokenRef();
    }
    const NodeData &d = tree_->data(id_);
    for (uint32_t i = 0; i < d.childCount; ++i) {
        const uint32_t word = tree_->childWord(d.firstChild + i);
        if ((word & Tree::kTokenBit) != 0 && tree_->tokens()[word & ~Tree::kTokenBit].kind == k) {
            if (nth == 0) {
                return TokenRef(tree_, word & ~Tree::kTokenBit);
            }
            --nth;
        }
    }
    return TokenRef();
}

size_t Node::tokCount(TokenKind k) const {
    size_t count = 0;
    if (tree_ == nullptr) {
        return 0;
    }
    const NodeData &d = tree_->data(id_);
    for (uint32_t i = 0; i < d.childCount; ++i) {
        const uint32_t word = tree_->childWord(d.firstChild + i);
        if ((word & Tree::kTokenBit) != 0 && tree_->tokens()[word & ~Tree::kTokenBit].kind == k) {
            ++count;
        }
    }
    return count;
}

// ---- Infrastructure ----

ParserImpl::ParserImpl(TokenBuffer tokens) : tree_(std::move(tokens)) {
    toks_  = tree_.tokens_.tokens().data();
    count_ = static_cast<uint32_t>(tree_.tokens_.size());
    // About one node per two tokens and one child slot per token and per node.
    tree_.nodes_.reserve(count_ / 2 + 16);
    tree_.children_.reserve(count_ + count_ / 2 + 16);
    stack_.reserve(256);
    pos_ = 0;
    while (isTrivia(toks_[pos_].kind)) {
        ++pos_;
    }
    prev_ = pos_;
    cur_  = toks_[pos_].kind;
}

Tree ParserImpl::run() {
    parseProgram();
    tree_.root_ = stack_.empty() ? Tree::kNoNode : stack_.back();
    return std::move(tree_);
}

Tree ParserImpl::runExpression() {
    parseExpr();
    // One expression is the whole input: anything after it is not part of the interpolation.
    if (!panic_ && cur_ != TK::Eof) {
        unexpected({});
    }
    tree_.root_ = stack_.empty() ? Tree::kNoNode : stack_.back();
    return std::move(tree_);
}

void ParserImpl::close(size_t mark, NK kind) {
    NodeData node;
    node.kind         = kind;
    node.firstChild   = static_cast<uint32_t>(tree_.children_.size());
    node.childCount   = static_cast<uint32_t>(stack_.size() - mark);
    const uint32_t id = static_cast<uint32_t>(tree_.nodes_.size());
    // The node spans from its first to its last token. A child without tokens (a node the
    // parser closed empty in a wrong text) does not count.
    bool any = false;
    for (size_t i = mark; i < stack_.size(); ++i) {
        const uint32_t word = stack_[i];
        uint32_t first, last;
        if ((word & Tree::kTokenBit) != 0) {
            first = last = word & ~Tree::kTokenBit;
        } else {
            NodeData &child = tree_.nodes_[word];
            child.parent    = id;
            if ((child.flags & kEmptyNode) != 0) {
                tree_.children_.push_back(word);
                continue;
            }
            first = child.firstToken;
            last  = child.lastToken;
        }
        if (!any) {
            node.firstToken = first;
            any             = true;
        }
        node.lastToken = last;
        tree_.children_.push_back(word);
    }
    if (!any) {
        node.firstToken = node.lastToken = pos_;
        node.flags |= kEmptyNode;
    }
    stack_.resize(mark);
    tree_.nodes_.push_back(node);
    stack_.push_back(id);
}

void ParserImpl::error(
    SyntaxError::Kind kind, std::initializer_list<uint8_t> expected, uint32_t at) {
    if (panic_) {
        return;
    }
    panic_ = true;
    SyntaxError err;
    // A bare `uses` entry is followed by a comma: if the enclosing list does not take it, what
    // failed is the clause's missing bracket list, not the token after the clause. The marker is
    // cleared when a comma is consumed as an enclosing separator, so a comma that was accepted
    // keeps its own error.
    if (at == bareUsesComma_ && kind != SyntaxError::Kind::UsesListNeedsBrackets) {
        kind = SyntaxError::Kind::UsesListNeedsBrackets;
    }
    err.kind     = kind;
    err.token    = at;
    err.expected = expected;
    // Rule 1. The parse failed directly inside an angle-bracket list. If the list was opened by
    // a `<` touching the token before it, the `<` may have been meant as a comparison (`i<n`);
    // if a `>` after a space was read as a comparison in it, that `>` may have been meant to
    // close it (`f<a >`). The plain error is kept for the classifier to describe.
    if ((kind == SyntaxError::Kind::Unexpected || kind == SyntaxError::Kind::Missing) &&
        angle_ != kNone) {
        if (spacedGt_ != kNone) {
            err.kind = SyntaxError::Kind::AngleCloseAfterSpace;
            err.aux  = spacedGt_;
        } else if (toks_[angle_].kind == TK::LAngle) {
            err.kind = SyntaxError::Kind::ComparisonNeedsSpace;
            err.aux  = angle_;
        }
    }
    tree_.errors_.push_back(std::move(err));
}

void ParserImpl::error(
    SyntaxError::Kind kind, std::initializer_list<uint8_t> expected, uint32_t at, uint32_t aux) {
    const size_t before = tree_.errors_.size();
    error(kind, expected, at);
    // The kind a classifier rewrote (`i<n`, `f<a >`) keeps its own second token; only the error
    // this call pushed is given `aux`.
    if (tree_.errors_.size() > before) {
        tree_.errors_.back().aux = aux;
    }
}

bool ParserImpl::expect(TK kind) {
    if (cur_ == kind) {
        bump();
        return true;
    }
    error(SyntaxError::Kind::Missing, {e(kind)}, pos_);
    return false;
}

bool ParserImpl::expectListEnd(TK closer) {
    if (cur_ == closer) {
        bump();
        return true;
    }
    // A list whose text ends before its closer is reported and the list closes without one. The
    // terminal token is not taken: it belongs to the node that closes the Program, and taking it
    // here would leave it out of the tree or, when a caller took it for the closer, in it twice
    //
    unexpected({e(TK::Comma), e(closer)});
    return false;
}

bool ParserImpl::expectName(NK wrapAs) {
    if (cur_ == TK::Identifier) {
        const size_t m = mark();
        bump();
        close(m, wrapAs);
        return true;
    }
    if (isKeyword(cur_)) {
        error(SyntaxError::Kind::KeywordAsName, {e(TK::Identifier)}, pos_);
    } else {
        unexpected({e(TK::Identifier)});
    }
    return false;
}

/// Skips to the next place a statement can start: a `;`, the `}` that closes the block the
/// parser is in, or a line that begins with a token a statement (at top level: a declaration)
/// starts with. Brackets opened on the way are skipped with their contents. What is skipped
/// becomes an Error node.
void ParserImpl::recover(bool inBlock, bool topLevel) {
    const size_t m       = mark();
    const uint32_t start = pos_;
    int nesting          = 0;
    while (cur_ != TK::Eof) {
        if (nesting == 0) {
            if (cur_ == TK::Semi || (cur_ == TK::RBrace && inBlock)) {
                break;
            }
            if (pos_ != start && tok().newlineBefore() &&
                (topLevel ? startsDecl(cur_) || atRuleDecl(0) || atFactDecl(0)
                          : startsStmt(cur_))) {
                break;
            }
            // A declaration keyword starts a declaration wherever it stands.
            if (pos_ != start && (cur_ == TK::KwFunc || cur_ == TK::KwLet || cur_ == TK::KwVar ||
                                  cur_ == TK::KwImport || cur_ == TK::KwNamespace)) {
                break;
            }
        }
        if (cur_ == TK::LParen || cur_ == TK::LBracket || cur_ == TK::LBrace) {
            ++nesting;
        } else if (cur_ == TK::RParen || cur_ == TK::RBracket || cur_ == TK::RBrace) {
            if (nesting > 0) {
                --nesting;
            }
        }
        stack_.push_back(pos_ | Tree::kTokenBit);
        advance();
    }
    if (stack_.size() > m) {
        close(m, NK::Error);
    }
    panic_ = false;
}

// ---- Program ----

bool ParserImpl::startsDecl(TK kind) const {
    switch (kind) {
    case TK::KwImport:
    case TK::KwExport:
    case TK::KwNamespace:
    case TK::KwUsing:
    case TK::KwLet:
    case TK::KwVar:
    case TK::KwFunc:
    case TK::KwType:
    case TK::KwWith:
    case TK::At:
    case TK::Hash:
        return true;
    case TK::Identifier:
        // The declarations that begin with a word rather than a reserved token: `tag x on type`,
        // `resource fs`, and `native func` (the word is a word only in front of `func`, so a value
        // or a function called `native` still reads as itself).
        return atTagDecl(0) || atResourceDecl(0) || atNativeDecl();
    default:
        return false;
    }
}

bool ParserImpl::startsStmt(TK kind) const {
    switch (kind) {
    case TK::KwLet:
    case TK::KwVar:
    case TK::KwFunc:
    case TK::KwType:
    case TK::KwUsing:
    case TK::KwWith:
    case TK::KwExport:
    case TK::KwReturn:
    case TK::At:
    case TK::Hash:
    case TK::KwStatic:
        return true;
    default:
        return startsExpr(kind);
    }
}

/// program : SEP? (decl SEP?)* EOF
void ParserImpl::parseProgram() {
    const size_t m = mark();
    eat(TK::Semi);
    while (cur_ != TK::Eof) {
        const uint32_t before = pos_;
        if (cur_ == TK::Semi) {
            // One separator between declarations was taken already.
            error(SyntaxError::Kind::ExtraSemicolon, {}, pos_);
        } else if (startsDecl(cur_) || atRuleDecl(0) || atFactDecl(0)) {
            parseDecl();
            if (!panic_) {
                eat(TK::Semi);
                continue;
            }
        } else {
            unexpected({SyntaxError::Declaration, e(TK::Eof)});
        }
        recover(false, true);
        if (pos_ == before && cur_ != TK::Eof) {
            // Nothing was consumed and nothing skipped: step over the token.
            const size_t em = mark();
            stack_.push_back(pos_ | Tree::kTokenBit);
            advance();
            close(em, NK::Error);
        }
        eat(TK::Semi);
    }
    stack_.push_back(pos_ | Tree::kTokenBit); // EOF
    close(m, NK::Program);
}

/// The number of tokens the modifiers at the current token take (0 if there is none).
uint32_t ParserImpl::afterModifiers() const {
    uint32_t n = 0;
    while (isModifier(peek(n))) {
        ++n;
    }
    return n;
}

/// decl : importDecl | exportDecl | namespaceDecl | usingNamespaceDecl
///      | tagDecl | resourceDecl | dataDecl | funcDecl | typeDecl | ruleDecl | factDecl
/// Decided on the first token; after `export` on the next one (`export let`, `export type`, ...).
/// The word `tag` is not reserved: a declaration starts with it only when a tag name follows
/// (`atTagDecl`), so a value called `tag` still reads as a value. `native` is read the same way, in
/// front of `func` and nowhere else (`atNativeDecl`), which is what lets a declaration of a C++
/// module's operator be written without `export` -- the word the library migration starts a
/// declaration with.
void ParserImpl::parseDecl() {
    switch (cur_) {
    case TK::KwImport:
        return parseImportDecl();
    case TK::KwNamespace:
        return parseNamespaceDecl();
    case TK::KwUsing:
        return parseUsingNamespaceDecl();
    case TK::KwLet:
    case TK::KwVar:
        return parseDataDecl();
    case TK::KwType:
        return parseTypeDecl();
    case TK::Hash:
    case TK::At:
        // A decorated or tagged function, type, rule, fact, namespace or block declaration (the
        // annotations and tags come first); the declaration word decides which one it is.
        return parseAnnotatedStmt();
    case TK::KwExport: {
        const TK next = peek(1);
        if (atFactDecl(1)) {
            return parseFactDecl();
        }
        if (atRuleDecl(1)) {
            return parseRuleDecl();
        }
        if (atTagDecl(1)) {
            return parseTagDecl();
        }
        if (atResourceDecl(1)) {
            return parseResourceDecl();
        }
        if (next == TK::KwLet || next == TK::KwVar || next == TK::KwType || next == TK::LBrace) {
            return parseExportDecl();
        }
        if (next == TK::Hash) {
            // `export #tag type X = ...` and `export #tag func f() ...`: the tags stand between the
            // `export` and the declaration they are written on, so they are read as part of it, and
            // the word after them decides which declaration it is -- the word the other order
            // (`#tag export ...`, read by `parseAnnotatedStmt`) reads. A type declaration is what
            // `export` closes; a function declaration is written the way `#tag export func ...`
            // writes it, so the two orders produce one declaration.
            const size_t m = mark();
            bump();
            parseFrontMatter(typeDeclFollowsFrontMatter());
            if (cur_ == TK::KwType) {
                // The tags close into the type declaration, the way they do when they are written
                // in front of the `export` (`#tag export type X`, `parseAnnotatedStmt`): a tag
                // belongs to the declaration it selects, so the two orders produce one declaration
                // and a `match type` pattern reads the same tag either way.
                parseTypeDeclRest(m);
                return close(m, NK::ExportDecl);
            }
            return parseFuncDeclRest(m);
        }
        return parseFuncDecl();
    }
    default:
        if (atTagDecl(0)) {
            return parseTagDecl();
        }
        if (atResourceDecl(0)) {
            return parseResourceDecl();
        }
        if (atFactDecl(0)) {
            return parseFactDecl();
        }
        if (atRuleDecl(0)) {
            return parseRuleDecl();
        }
        return parseFuncDecl();
    }
}

/// stmt : dataDecl | funcDecl | typeDecl | dataExpr | usingNamespaceDecl | retStmt
///      | blockStmt | staticForExpr | assignStmt
/// blockStmt : stmtBlock | funcAnno+ stmtBlock
/// An assignment is a statement, not an expression: `assignStmt` is read here and nowhere else.
/// Decided on the first token, except:
///   - `sync` is looked past to see what it is written on: `{` (a synchronous block),
///     anything else (a lambda or a function type, read as an expression);
///   - `{` is a struct literal when it is `{}`, `{ name: ...` or `{ ...`, a block otherwise.
/// `static for` is a statement, not a value: it parses here only, so writing it
/// where a value is needed is a syntax error rather than a silently dropped value.
void ParserImpl::parseStmt() {
    Depth depth(*this);
    if (depth.tooDeep()) {
        unexpected({});
        return;
    }
    switch (cur_) {
    case TK::KwLet:
    case TK::KwVar:
        return parseDataDecl();
    case TK::KwType:
        return parseTypeDecl();
    case TK::KwUsing:
        return parseUsingNamespaceDecl();
    case TK::KwReturn:
        return parseRetStmt();
    case TK::KwFunc:
        // `func` followed by a parameter list is a lambda -- a value, not a declaration
        // (design principles 6.4). Everything else after `func` is a declaration's head.
        if (peek(1) == TK::LParen || peek(1) == TK::Lt || peek(1) == TK::LAngle) {
            return parseExpr();
        }
        return parseFuncDecl();
    case TK::KwWith:
    case TK::KwExport:
        return parseFuncDecl();
    case TK::At:
        return parseAnnotatedStmt();
    case TK::Hash:
        // `#tag func ...`, `#tag type ...` or `#tag { ... }`: the tags are read first, then
        // what they are written on (parseAnnotatedStmt).
        return parseAnnotatedStmt();
    case TK::KwSync: {
        const uint32_t n = afterModifiers();
        if (n == 1 && peek(1) == TK::LBrace) {
            return parseStmtBlock();
        }
        return parseExpr();
    }
    case TK::KwStatic:
        // `static for` is a statement; `static loop` is an expression with a value, and is
        // read by parseExpr (`static` never starts anything else).
        return peek(1) == TK::KwLoop ? parseStaticLoop() : parseStaticFor();
    case TK::LBrace:
        // The expression is the first alternative: `{}` alone is the empty struct.
        if (peek(1) == TK::RBrace || braceIsStruct(0)) {
            return parseExpr();
        }
        return parseStmtBlock();
    default:
        // A declaration of a C++ module's operator written inside a block: `native func` is a
        // declaration wherever a function may be declared, and the word is read before the
        // expression it would otherwise be taken for.
        if (atNativeDecl()) {
            return parseFuncDecl();
        }
        return parseExpr(true);
    }
}

/// stmtList : stmt (SEP? stmt)* SEP?
/// Two statements need nothing between them: the first ends where its expression cannot go on,
/// which a line break makes sure of (rule 2).
void ParserImpl::parseStmtList() {
    const size_t m = mark();
    while (cur_ != TK::RBrace && cur_ != TK::Eof) {
        const uint32_t before = pos_;
        if (cur_ == TK::Semi) {
            if (toks_[prev_].kind == TK::Semi) {
                error(SyntaxError::Kind::ExtraSemicolon, {}, pos_);
            } else {
                unexpected({e(TK::RBrace)});
            }
        } else if (startsStmt(cur_)) {
            parseStmt();
            if (!panic_) {
                eat(TK::Semi);
                continue;
            }
        } else {
            unexpected({e(TK::RBrace)});
        }
        recover(true, false);
        if (pos_ == before && cur_ != TK::Eof && cur_ != TK::RBrace) {
            const size_t em = mark();
            stack_.push_back(pos_ | Tree::kTokenBit);
            advance();
            close(em, NK::Error);
        }
        eat(TK::Semi);
    }
    if (stack_.size() > m) {
        close(m, NK::StmtList);
    }
}

/// stmtBlock : 'sync'? blockBody
/// The modifier is `sync` alone: `atomic` is not a modifier of a statement, it is a property of
/// the rounds of an `each` family body and is written after that body's `do` (eachAtomicBody).
void ParserImpl::parseStmtBlock() {
    const size_t m = mark();
    eat(TK::KwSync);
    parseBlockBody();
    close(m, NK::StmtBlock);
}

/// eachAtomicBody : 'atomic' ('(' dataList ')')? blockBody
/// The body of an `each` whose rounds are indivisible (docs/design/evaluation/concurrency.cn.md 4).
/// `atomic` is written here and nowhere else: it belongs to the rounds and not to a piece of a
/// body, so a program that writes `atomic { ... }` as a statement has written something the
/// language does not have, and the parser refuses it there (the statement dispatcher and
/// `parseBlockExpr` do not name the word). The list names the resources the rounds lock; each entry
/// is an expression, read where the block is built. It is one production and one function: the
/// `each` expression's `do` branch asks whether the word is `atomic` and hands the whole body to
/// this function, which is where the production is parsed.
void ParserImpl::parseEachAtomicBody() {
    const size_t m = mark();
    eat(TK::KwAtomic);
    if (eat(TK::LParen)) {
        parseDataList(TK::RParen);
        expect(TK::RParen);
    }
    parseBlockBody();
    close(m, NK::StmtBlock);
}

/// blockBody : '{' stmtList? '}'
void ParserImpl::parseBlockBody() {
    Depth depth(*this);
    if (!eat(TK::LBrace)) {
        unexpected({e(TK::LBrace)});
        return;
    }
    if (depth.tooDeep()) {
        unexpected({});
        return;
    }
    {
        Scope scope(*this, true);
        parseStmtList();
    }
    expect(TK::RBrace);
}

/// blockExpr : stmtBlock | dataExpr
/// The block is the first alternative: `{}` is the empty block here. `{ name: ...`, `{ ...` and
/// `{ static for...` are expressions: a struct literal or a struct comprehension.
void ParserImpl::parseBlockExpr() {
    if ((cur_ == TK::KwSync && peek(1) == TK::LBrace) ||
        (cur_ == TK::LBrace && !braceIsStruct(0))) {
        return parseStmtBlock();
    }
    parseExpr();
}

// ---- Declarations ----

/// moduleName : ('.' | '..' | '...')? IDENTIFIER ('.' IDENTIFIER)* ('::' IDENTIFIER)*
/// A path after `::` names a namespace of the module (`import { f } from m::N`).
void ParserImpl::parseModuleName() {
    const size_t m = mark();
    if (cur_ == TK::Dot || cur_ == TK::DotDot || cur_ == TK::Ellipsis) {
        bump();
    }
    if (cur_ == TK::Identifier) {
        bump();
        while (cur_ == TK::Dot && peek(1) == TK::Identifier) {
            bump();
            bump();
        }
        while (cur_ == TK::ColonColon && peek(1) == TK::Identifier) {
            bump();
            bump();
        }
    } else if (isKeyword(cur_)) {
        error(SyntaxError::Kind::KeywordAsName, {e(TK::Identifier)}, pos_);
    } else {
        unexpected({e(TK::Identifier)});
    }
    close(m, NK::ModuleName);
}

/// importDecl : 'import' (moduleName ('as' identDef)? | (importItem | bracedImports) 'from'
/// moduleName) A name followed by `from` is the one name imported (design principles 14.2: `import
/// a from m` is `import { a } from m`), otherwise the start of the module name; `import m as x`
/// gives the module another name.
void ParserImpl::parseImportDecl() {
    const size_t m = mark();
    bump();
    if (cur_ == TK::LBrace) {
        parseBracedImports();
        expect(TK::KwFrom);
        parseModuleName();
    } else if (
        cur_ == TK::Identifier && (peek(1) == TK::KwFrom || peek(1) == TK::KwAs) &&
        (peek(1) == TK::KwFrom || peek(3) == TK::KwFrom)) {
        parseImportItem();
        expect(TK::KwFrom);
        parseModuleName();
    } else {
        parseModuleName();
        if (cur_ == TK::KwAs && !panic_) {
            bump();
            parseIdentDef();
        }
    }
    close(m, NK::ImportDecl);
}

/// bracedImports : '{' (importItem (',' importItem)*)? ','? '}'
void ParserImpl::parseBracedImports() {
    const size_t m = mark();
    bump();
    {
        Scope scope(*this, false);
        if (cur_ != TK::RBrace && cur_ != TK::Comma) {
            parseImportItem();
            while (cur_ == TK::Comma && peek(1) != TK::RBrace && !panic_) {
                bump();
                parseImportItem();
            }
        }
        eat(TK::Comma);
    }
    if (!panic_) {
        expectListEnd(TK::RBrace);
    }
    close(m, NK::BracedImports);
}

/// importItem : identDef ('as' identDef)?
/// `find as str_find`: the name in the module, then the name it has in this file.
void ParserImpl::parseImportItem() {
    const size_t m = mark();
    parseIdentDef();
    if (cur_ == TK::KwAs && !panic_) {
        bump();
        parseIdentDef();
    }
    close(m, NK::ImportItem);
}

/// exportDecl : 'export' (dataDecl | typeDecl | bracedIdents)
/// `export resource` is not this: the word after `export` decides, and `parseDecl` reads it as a
/// resource declaration that carries its own `export` (see `resourceDecl`).
void ParserImpl::parseExportDecl() {
    const size_t m = mark();
    bump();
    if (cur_ == TK::LBrace) {
        parseBracketedIdents(TK::RBrace, NK::BracedIdents);
    } else if (cur_ == TK::KwLet || cur_ == TK::KwVar) {
        parseDataDecl(true);
    } else {
        parseTypeDecl();
    }
    close(m, NK::ExportDecl);
}

/// usingNamespaceDecl : 'using' 'namespace' identRef
void ParserImpl::parseUsingNamespaceDecl() {
    const size_t m = mark();
    bump();
    expect(TK::KwNamespace);
    parseIdentRef(NK::IdentRef);
    close(m, NK::UsingNamespaceDecl);
}

/// namespaceDecl : frontMatter? 'namespace' identRef '{' SEP? (namespaceItem SEP?)* '}'
/// namespaceItem : namespaceDecl | importDecl | exportDecl | usingNamespaceDecl | funcDecl
///               | typeDecl | dataDecl | resourceDecl
void ParserImpl::parseNamespaceDecl() {
    const size_t m = mark();
    parseFrontMatter();
    parseNamespaceDeclRest(m);
}

void ParserImpl::parseNamespaceDeclRest(size_t m) {
    Depth depth(*this);
    expect(TK::KwNamespace);
    parseIdentRef(NK::IdentRef);
    if (!expect(TK::LBrace) || depth.tooDeep()) {
        return close(m, NK::NamespaceDecl);
    }
    {
        Scope scope(*this, true);
        eat(TK::Semi);
        while (cur_ != TK::RBrace && cur_ != TK::Eof) {
            const uint32_t before = pos_;
            if (cur_ == TK::Semi) {
                error(SyntaxError::Kind::ExtraSemicolon, {}, pos_);
            } else if (startsDecl(cur_)) {
                parseDecl();
                if (!panic_) {
                    eat(TK::Semi);
                    continue;
                }
            } else {
                unexpected({SyntaxError::Declaration, e(TK::RBrace)});
            }
            recover(true, true);
            if (pos_ == before && cur_ != TK::Eof && cur_ != TK::RBrace) {
                const size_t em = mark();
                stack_.push_back(pos_ | Tree::kTokenBit);
                advance();
                close(em, NK::Error);
            }
            eat(TK::Semi);
        }
    }
    expect(TK::RBrace);
    close(m, NK::NamespaceDecl);
}

/// funcAnno : '@' identRef (angledValues | angledTypes | parentIdents)?
/// `@name` and `@name<args>` are decorators. A type decorator before a type declaration reads
/// its angle-bracket arguments as types; a value decorator reads them as expressions.
/// `@name(a, b)` is the removed spelling of the numeric-permission annotation (design principles
/// 8.2 made permissions tags); it is parsed so that the AST builder can report it where it is
/// written, and grants nothing.
void ParserImpl::parseFuncAnno(bool typeTarget) {
    const size_t m = mark();
    bump();
    parseIdentRef(NK::IdentRef);
    if (cur_ == TK::LAngle) {
        if (typeTarget) {
            parseAngledTypes();
        } else {
            parseAngledValues();
        }
    } else if (cur_ == TK::LParen) {
        parseBracketedIdents(TK::RParen, NK::ParentIdents);
    }
    close(m, NK::FuncAnno);
}

/// Whether the front matter at the current token is followed by a type declaration. The
/// declaration word after the annotations and tags decides whether their angle-bracket
/// arguments are types or values, so it is found before the front matter is read. A declaration
/// word that is not `type` (including `func`, and the `export` before a function) answers no.
bool ParserImpl::typeDeclFollowsFrontMatter() const {
    uint32_t i              = pos_;
    const auto skipTriviaAt = [&]() {
        while (isTrivia(toks_[i].kind)) {
            ++i;
        }
    };
    // Skips a balanced bracketed group; `open` and `close` name its delimiters. An unclosed group
    // ends the scan, and the declaration word is then not found.
    const auto skipGroup = [&](TK open, TK close, bool angled) {
        uint32_t depth = 0;
        while (toks_[i].kind != TK::Eof) {
            const TK kind = toks_[i].kind;
            if (kind == open || (angled && kind == TK::Lt)) {
                ++depth;
            } else if (kind == close) {
                --depth;
                if (depth == 0) {
                    ++i;
                    return;
                }
            }
            ++i;
            skipTriviaAt();
        }
    };
    const auto skipName = [&]() {
        if (toks_[i].kind != TK::Identifier) {
            return;
        }
        ++i;
        skipTriviaAt();
        while (toks_[i].kind == TK::ColonColon) {
            ++i;
            skipTriviaAt();
            if (toks_[i].kind == TK::Identifier) {
                ++i;
                skipTriviaAt();
            }
        }
    };
    const auto skipAnnoArgs = [&]() {
        if (toks_[i].kind == TK::LAngle || toks_[i].kind == TK::Lt) {
            skipGroup(TK::LAngle, TK::Gt, true);
        } else if (toks_[i].kind == TK::LParen) {
            skipGroup(TK::LParen, TK::RParen, false);
        }
    };
    const auto skipTagUse = [&]() {
        if (toks_[i].kind == TK::LBracket) {
            skipGroup(TK::LBracket, TK::RBracket, false);
            return;
        }
        skipName();
        skipAnnoArgs();
        if (toks_[i].kind == TK::LParen) {
            skipGroup(TK::LParen, TK::RParen, false);
        }
    };
    skipTriviaAt();
    while (toks_[i].kind != TK::Eof) {
        if (toks_[i].kind == TK::At) {
            ++i;
            skipTriviaAt();
            skipName();
            skipAnnoArgs();
            skipTriviaAt();
            continue;
        }
        if (toks_[i].kind == TK::Hash) {
            ++i;
            skipTriviaAt();
            skipTagUse();
            skipTriviaAt();
            continue;
        }
        break;
    }
    if (toks_[i].kind == TK::KwExport) {
        ++i;
        skipTriviaAt();
    }
    return toks_[i].kind == TK::KwType;
}

/// A statement that starts with annotations or tag uses: a function declaration, a type
/// declaration, a namespace declaration, a rule declaration (`#requires(...) rule f(...)`), a
/// fact declaration (`#requires(...) fact f(...)`), or an annotated/tagged block
/// (blockStmt's second form; an `@name(args)` annotation, the removed spelling of the numeric
/// permission annotation; `#tag { ... }` on
/// a block, 6.2). They are read first; a block follows when the next token is '{' or `sync {`, a
/// type declaration when it is 'type', a rule when the
/// tags are followed by `rule`, a fact when they are followed by `fact`, anything else continues
/// the function declaration. After a tag use
/// '{' is always a block, never a struct literal.
void ParserImpl::parseAnnotatedStmt() {
    const size_t m = mark();
    parseFrontMatter(typeDeclFollowsFrontMatter());
    if (cur_ == TK::KwNamespace) {
        return parseNamespaceDeclRest(m);
    }
    if (cur_ == TK::KwExport && atRuleDecl(1)) {
        return parseRuleDeclRest(m);
    }
    if (atRuleDecl(0)) {
        return parseRuleDeclRest(m);
    }
    if (cur_ == TK::KwExport && peek(1) == TK::KwType) {
        // `#tag export type X = ...`: the tags read above are written on the type declaration the
        // `export` carries, so they close into that declaration rather than standing beside it --
        // the same declaration `export #tag type X = ...` writes, which `parseExportDecl` reads.
        //
        // This arm does not take the `export` that stands before a function: `#tag export func ...`
        // reaches `parseFuncDeclRest` below, whose grammar reads that `export` itself
        // (`eat(TK::KwExport)`) and marks the declaration it opens. Swallowing it here would leave
        // the function unmarked, which is why the word after the tags decides which arm reads it.
        bump();
        parseTypeDeclRest(m);
        return close(m, NK::ExportDecl);
    }
    if (atFactDecl(0)) {
        return parseFactDeclRest(m);
    }
    if (cur_ == TK::LBrace || (cur_ == TK::KwSync && peek(1) == TK::LBrace)) {
        parseStmtBlock();
        return close(m, NK::BlockStmt);
    }
    if (cur_ == TK::KwType) {
        return parseTypeDeclRest(m);
    }
    parseFuncDeclRest(m);
}

/// frontMatter : (funcAnno | tagUse)*
void ParserImpl::parseFrontMatter(bool typeTarget) {
    while (cur_ == TK::At || cur_ == TK::Hash) {
        if (cur_ == TK::At) {
            parseFuncAnno(typeTarget);
        } else {
            parseTagUse();
        }
    }
}

/// funcDecl : frontMatter ('with' angledParams)? 'export'? 'native'? modifiers?
///            'func' (identRef | operatorName) typeParams? parentParams ('=>' typeExpr)?
///            resourceClause? whenClause? nativeFrom? stmtBlock?
///
/// The result type follows `=>` (design principles 6.4), the arrow a function type and a lambda
/// write before theirs; `: 类型` is not a return type and is refused where a reader would look
/// for one. Without a body the declaration stands for a C++ operator of the module the name is
/// bound in (design principles 9.4): it has no block, and what it declares is its signature. The
/// `uses`/`pure` clause after the result type says which resources a call touches (design
/// effects plan 3.1). The optional `when` after it is the applicability condition (design
/// principles 6.4).
///
/// `native` says the declaration has no Camel body: what it means is the implementation its
/// `from` clause names, and the two are written together -- a declaration that writes `native`
/// and no clause is refused where the clause belongs. The word is read here, in the one position
/// that makes it one: the modifier slot in front of `func`. The clause comes after the signature,
/// the applicability condition included, so a declaration reads signature first and where its
/// implementation lives last.
void ParserImpl::parseFuncDecl() {
    const size_t m = mark();
    parseFrontMatter();
    parseFuncDeclRest(m);
}

/// nativeFrom : 'from' STRING
/// The implementation a `native` declaration names, written after the signature (design
/// principles 9.4): the operator of a C++ module, as `module:name`. The URI is a string literal
/// and the declaration is a statement about it, not a use of a value, which is why it is read
/// here and not as an expression.
void ParserImpl::parseNativeFrom() {
    const size_t m = mark();
    bump(); // `from`
    if (cur_ != TK::String) {
        if (!panic_) {
            unexpected({e(TK::String)});
        }
    } else {
        bump();
    }
    close(m, NK::NativeFrom);
}

/// tagDecl : 'export'? 'tag' identDef typeParams? parentParams? 'on' tagPositions whenClause?
///         | 'export'? 'tag' identDef '=' bracketIdents
///
/// A tag is a name in the namespace of functions and types (design principles 9.2): the
/// positions after `on` say where it may be written, and the second form makes it the group of
/// the tags in the list (`tag finite_math = [no_nans, no_infs]`). A tag declares no readers:
/// whether a pass reads it is the pipeline's business, not the declaration's (there is no
/// `#reads`, no `read_by`, and no warning about a tag nothing reads). The words `tag` and `on`
/// are contextual -- not reserved words -- and a declaration starts with `tag` only when a
/// name, `::`, `(`, `=` or the contextual `on` follows it.
///
/// A tag's parameters are its own -- they are what a use builds its fact from -- so they are
/// written in parentheses, a name and a type each (`tag width(w: int) on field`). Its type
/// parameters are declared `::<...>` after its name and its condition is a `when` clause, the
/// same spelling a function, a rule and a pass use; a parameter that carries a function is
/// therefore either a type parameter the condition holds for
/// (`export tag vjp::<F>(rule: F) on func when is_function::<F>()`) or a concrete function type
/// (`tag rule(f: (x: int) => int) on field`).
void ParserImpl::parseTagDecl() {
    const size_t m = mark();
    eat(TK::KwExport);
    bump(); // `tag`
    expectName(NK::IdentDef);
    if (eat(TK::Assign)) {
        // Same as parseResourceDecl: `tag finite =` with the text ending there must leave the
        // terminal token to the Program node, not read it as the `[` of the group.
        parseBracketedIdents(TK::RBracket, NK::BracketIdents);
        close(m, NK::TagDecl);
        return;
    }
    if (cur_ == TK::ColonColon && (peek(1) == TK::Lt || peek(1) == TK::LAngle)) {
        parseTypeParams();
    }
    if (cur_ == TK::LParen) {
        parseParentParams();
    }
    if (!atWord(0, "on")) {
        unexpected({e(TK::Identifier)});
        return close(m, NK::TagDecl);
    }
    bump(); // `on`
    parseTagPositions();

    if (atWord(0, "when")) {
        parseWhenClause();
    }
    close(m, NK::TagDecl);
}

/// Whether a tag declaration starts at offset `n`: `tag` followed by a name and then `::`, `(`,
/// `=`, or the contextual `on`. A `tag` followed by anything else is an ordinary name.
bool ParserImpl::atTagDecl(uint32_t n) const {
    if (!atWord(n, "tag") || peek(n + 1) != TK::Identifier) {
        return false;
    }
    const TK third = peek(n + 2);
    return third == TK::ColonColon || third == TK::LParen || third == TK::Assign ||
           atWord(n + 2, "on");
}

/// tagPositions : tagPositionName (',' tagPositionName)* ','?
void ParserImpl::parseTagPositions() {
    const size_t m = mark();
    parseTagPositionName();
    while (cur_ == TK::Comma && (peek(1) == TK::Identifier || isKeyword(peek(1))) && !panic_) {
        bump();
        parseTagPositionName();
    }
    eat(TK::Comma);
    close(m, NK::TagPositions);
}

/// tagPositionName : IDENTIFIER
/// The words a tag's `on` lists: `func`, `type`, `field`, `nodes`, `param` (design principles
/// 9.2). The first three are keywords of the language, the last two are not; after `on` all
/// five are read as names, and one that is none of them is reported by the AST builder.
void ParserImpl::parseTagPositionName() {
    static const std::array<std::string_view, 5> kPositions =
        {"func", "type", "field", "nodes", "param"};
    const bool name = cur_ == TK::Identifier &&
                      std::ranges::find(kPositions, tree_.tokens_.text(pos_)) != kPositions.end();
    const bool keyword =
        isKeyword(cur_) &&
        std::ranges::find(kPositions, tree_.tokens_.text(pos_)) != kPositions.end();
    if (!name && !keyword) {
        unexpected({e(TK::Identifier)});
        return;
    }
    const size_t m = mark();
    bump();
    close(m, NK::IdentDef);
}

/// tagUse : '#' (tagRef | '[' (tagRef (',' tagRef)* ','?)? ']')
/// The `#` forms of design principles 9.2: `#name`, `#name(args)` and the group
/// `#[a, b(v)]`. `#` is always a tag, never the start of a comment (2.1).
void ParserImpl::parseTagUse() {
    const size_t m = mark();
    bump(); // `#`
    if (cur_ == TK::LBracket) {
        bump();
        {
            Scope scope(*this, false);
            if (cur_ != TK::RBracket && !panic_) {
                parseTagRef();
                while (cur_ == TK::Comma && peek(1) != TK::RBracket && !panic_) {
                    bump();
                    parseTagRef();
                }
            }
            eat(TK::Comma);
        }
        if (!panic_) {
            expect(TK::RBracket);
        }
    } else if (!panic_) {
        parseTagRef();
    }
    close(m, NK::TagUse);
}

/// tagRef : identRef parentArgues?
///
/// A tag's arguments are its own, so they are written in parentheses (`#width(8)`). A tag is
/// never written before an expression that starts with `(`, so an open parenthesis right after
/// the name is the argument list and nothing else.
void ParserImpl::parseTagRef() {
    const size_t m = mark();
    parseIdentRef(NK::IdentRef);
    if (cur_ == TK::LParen) {
        parseParentArgues();
    }
    close(m, NK::TagRef);
}

/// whenClause : 'when' ('...' dataExpr | logicalOrExpr)
/// The IDENTIFIER is the name `when`, read here only: a declaration's applicability condition,
/// after its signature (design principles 6.4). It is evaluated when the declaration is
/// instantiated, not when it is parsed, and a false condition makes the declaration
/// inapplicable rather than erroneous. It follows the return type and the resource clause and
/// precedes the body, so a body-less native declaration may carry one too.
/// A condition written `...pred::<A>()` holds for every member of the pack its body names (design
/// principles 7.6): the `...` is read here and kept as the rest-value marker the grammar already
/// has for `...e`, so the tree holds what was written and the reader of the condition decides
/// what the marker means in that place.
/// The `funcDecl` production above gains this clause between `resourceClause` and `stmtBlock`;
/// see the comment there.
void ParserImpl::parseWhenClause() {
    const size_t m = mark();
    bump(); // `when`
    if (cur_ == TK::DotDot || cur_ == TK::Ellipsis) {
        // A pack predicate is written `...` (design principles 7.6); `...` is an interval, a
        // composition or a stream type. The `...` is reported here, naming the spelling, and then
        // read on as the pack it was meant to be, so one mistake is one sentence.
        if (cur_ == TK::DotDot) {
            unexpected({e(TK::Ellipsis)});
        }
        const size_t cm = mark();
        bump();
        if (!panic_) {
            parseExpr();
        }
        close(cm, NK::RestValue);
    } else {
        parseExpr();
    }
    close(m, NK::WhenClause);
}

/// The part of funcDecl after its annotations; `m` marks where the declaration began.
void ParserImpl::parseFuncDeclRest(size_t m) {
    // A signature that already failed to parse is answered for what failed, not told that it names
    // no implementation: the recovery of a malformed type or parameter list can come to rest where
    // the head of a declaration is, and the body it never reached is not a body that was left out.
    const size_t errorsBefore = tree_.errors_.size();
    if (eat(TK::KwWith)) {
        parseAngledParams(true, true);
    }
    eat(TK::KwExport);
    // `with <...> rule ...` (`rule tile_matmul(...)`, design principles 7.5): a rule writes the
    // same `with` parameters, in the same place, so the declaration is a rule from here on and
    // the rest of it is read as one.
    if (atRuleDecl(0)) {
        return parseRuleDeclRest(m);
    }
    const bool native = atNativeDecl();
    if (native) {
        bump(); // `native`
    }
    if (!eat(TK::KwFunc)) {
        unexpected({e(TK::KwFunc)});
        return close(m, NK::FuncDecl);
    }
    if (atOperatorName()) {
        parseOperatorName();
    } else {
        parseIdentRef(NK::IdentRef);
    }
    if (cur_ == TK::ColonColon && (peek(1) == TK::Lt || peek(1) == TK::LAngle)) {
        parseTypeParams();
    }
    parseParentParams(true, true);
    // The result type is written `=> T` (design principles 6.4): the same
    // arrow a function type and a lambda write before theirs, so a declaration reads like the
    // type of what it declares. A `:` here introduces no type: it is the older spelling, and a
    // declaration that writes it is refused at the `:`, which is the token the reader has to
    // change.
    bool hasResult = false;
    if (cur_ == TK::FatArrow) {
        hasResult = true;
        bump();
        parseType();
    }
    if (atWord(0, "uses") || atWord(0, "pure") || atWord(0, "panic") || atWord(0, "spelling")) {
        parseResourceClause();
    }
    if (atWord(0, "when")) {
        parseWhenClause();
    }
    // A function written without a body is the declaration of an operator of a C++ module: the
    // signature is the whole of it (design principles 9.4 step 1). A block is still what follows a
    // signature in every other case, so the next token decides; `sync` belongs to the block and is
    // read with it (parseStmtBlock). Where the implementation lives comes after the signature read
    // whole, and a declaration that has no body of its own and leaves `from` out is refused where
    // it belongs rather than told that a token did not fit. `native` says the same thing and is
    // refused the same way when it leaves the clause out.
    const bool hasBlock = cur_ == TK::LBrace || (cur_ == TK::KwSync && peek(1) == TK::LBrace);
    const bool from     = cur_ == TK::KwFrom;
    if (from) {
        parseNativeFrom();
    } else if (
        hasResult && (!hasBlock || native) && !panic_ && tree_.errors_.size() == errorsBefore) {
        // A signature that wrote no result type is answered by `NativeDeclarationIncomplete`
        // (the GIR builder), the same answer a declaration with no result has always had; only a
        // signature that is otherwise whole gets the refusal about the missing implementation.
        error(SyntaxError::Kind::NativeNeedsFrom, {}, pos_);
    }
    if (!panic_ && hasBlock) {
        parseStmtBlock();
    }
    close(m, NK::FuncDecl);
}

/// typeParams : '::' '<' ('...'? identDef) (',' '...'? identDef)* ','? '>'
///
/// The type parameters of a generic declaration, written at its head right after the name
/// (design principles 7.5): `func first::<T>(xs: T[]): T`. The spelling is the one a call site
/// uses for explicit type arguments (`first::<int>(xs)`), so whether a declaration is generic is
/// visible in its head; without `::<...>` it is not generic. `rule` and `fact` declare theirs the
/// same way. A dimension name still binds where a shape first writes it (5.4) and may be listed
/// here too, which is why the list can name one.
/// A parameter written with `...` is a pack and not one type (`func zip::<...A>`, design principles
/// 7.6): a call binds it to one type per member. The `...` is not a token of the parameter's own
/// node, so the name node carries kPackName instead.
void ParserImpl::parseTypeParams() {
    const size_t m = mark();
    bump(); // `::`
    if (!panic_ && cur_ != TK::Lt && cur_ != TK::LAngle) {
        unexpected({e(TK::Lt)});
        return close(m, NK::TypeParams);
    }
    parseTypeParamsBody(m);
}

/// funcTypeParams : '<' identDef (',' identDef)* ','? '>'
///
/// The type parameters of a generic function type (design principles 7.5): `F` in
/// `<F>(f: F) => F!`. A function type writes them without the `::` a declaration's head uses,
/// because it is the type itself and not a name being declared. They are names: a function
/// type's leading `...` is its with pack (`<...WithOf<F>>(...)`), which a parameter list of names
/// would make ambiguous.
void ParserImpl::parseFuncTypeParams() {
    const size_t m = mark();
    if (!panic_ && cur_ != TK::Lt && cur_ != TK::LAngle) {
        unexpected({e(TK::Lt)});
        return close(m, NK::TypeParams);
    }
    parseTypeParamsBody(m, false);
}

void ParserImpl::parseTypeParamsBody(size_t m, bool allowPacks) {
    bump(); // `<`
    {
        Scope scope(*this, false);
        // `::<` at the end of the text: the name is reported, not read. A pack is written `...`
        // (design principles 7.6) and a `...` here is reported as that spelling, then read on as
        // the pack it was meant to be.
        bool pack = allowPacks && (cur_ == TK::DotDot || cur_ == TK::Ellipsis);
        if (pack) {
            if (cur_ == TK::DotDot) {
                unexpected({e(TK::Ellipsis)});
            }
            bump();
        }
        {
            const size_t nm = mark();
            parseIdentDef();
            if (pack) {
                markNameAsPack(nm);
            }
        }
        while (!panic_ && eat(TK::Comma) &&
               (cur_ == TK::Identifier || cur_ == TK::DotDot || cur_ == TK::Ellipsis)) {
            const bool packAgain = allowPacks && (cur_ == TK::DotDot || cur_ == TK::Ellipsis);
            if (packAgain) {
                if (cur_ == TK::DotDot) {
                    unexpected({e(TK::Ellipsis)});
                }
                bump();
            }
            const size_t nm = mark();
            parseIdentDef();
            if (packAgain) {
                markNameAsPack(nm);
            }
        }
    }
    if (!panic_ && !eat(TK::Gt)) {
        unexpected({e(TK::Comma), e(TK::Gt)});
    }
    close(m, NK::TypeParams);
}

/// Marks the IdentDef just closed as one written with `...`: the type parameter is a pack. `mark`
/// is what mark() was before the name was read, so a name the parser could not read (and did not
/// close) leaves nothing marked.
void ParserImpl::markNameAsPack(size_t mark) {
    if (stack_.size() != mark + 1) {
        return;
    }
    const uint32_t word = stack_.back();
    if ((word & Tree::kTokenBit) != 0) {
        return;
    }
    if (tree_.nodes_[word].kind != NK::IdentDef) {
        return;
    }
    tree_.nodes_[word].flags |= kPackName;
}

/// operatorName : IDENTIFIER (OPERATOR | '[' ']' | IDENTIFIER)
///
/// The IDENTIFIER is the name `operator`; OPERATOR is any operator token, punctuation or the word
/// `for`; the last form names a word operator (`edit`, `commit`). An operator overload (design
/// principles 6.3): `func operator +(a: V, b: V): V`, `func operator for(r: Range): int..` for the
/// operator a `for` loop calls, and `func operator edit::<T>(r: T&): T` for a word operator. The
/// notation is provisional, and this production is the whole of it in the parser: `operator` is
/// not a keyword (a function may still be called `operator`), it starts this form only right after
/// `func` and before an operator token or a word other than `(`. Every name is taken here; which
/// of them can be overloaded, and with how many parameters, is decided when the declaration is
/// compiled (camel/core/operator_names.h), so that the error can say why.
bool ParserImpl::atOperatorName() const {
    if (cur_ != TK::Identifier || tree_.tokens_.text(pos_) != "operator") {
        return false;
    }
    return peek(1) == TK::KwFor || peek(1) == TK::Identifier ||
           (isPunctuation(peek(1)) && peek(1) != TK::LParen);
}

void ParserImpl::parseOperatorName() {
    const size_t m = mark();
    bump(); // `operator`
    if (cur_ == TK::LBracket) {
        // Indexing is written with its two brackets: `func operator [](m: M, i: int): T`.
        bump();
        expect(TK::RBracket);
    } else {
        bump();
    }
    close(m, NK::OperatorName);
}

/// dataDecl : ('let' | 'var') carrier (':' typeList)? '=' dataList
///          | 'let' '_' (':' typeList)? '=' dataList
/// carrier  : identList | parentIdents
/// After `export`, `let name: type` with no `=` is also a declaration: the value a C++ module
/// registers under the name (design principles 9.4). Anywhere else the `=` is required.
/// A destructuring declaration binds the fields of a struct or the elements of an array, and
/// neither is in the language: `let {x, y} = p` and `let [x, y] = xs` are syntax errors. A
/// parenthesized carrier (`let (a, b) = t`) destructures a tuple, which the language has.
void ParserImpl::parseDataDecl(bool exported) {
    const size_t m   = mark();
    const bool isLet = cur_ == TK::KwLet;
    bump();
    switch (cur_) {
    case TK::Underscore: {
        // `let _ = e`: the value of `e` is dropped on purpose (design principles 3.6). `_`
        // is not a name; it is taken in this one place, alone, and stands where the single
        // name of a declaration does, so the tree has the shape of `let x = e`.
        if (!isLet) {
            unexpected({e(TK::Identifier)});
            return close(m, NK::DataDecl);
        }
        const size_t list = mark();
        const size_t name = mark();
        bump();
        close(name, NK::IdentDef);
        close(list, NK::IdentList);
    } break;
    case TK::LParen:
        // `let (a, b) = t`: the carrier of a tuple destructuring, where `_` may stand for an
        // element the declaration drops (design principles 3.6, as `let _ = e` does).
        parseBracketedIdents(TK::RParen, NK::ParentIdents, true);
        break;
    case TK::Identifier:
        parseIdentList();
        break;
    default:
        if (isKeyword(cur_)) {
            error(SyntaxError::Kind::KeywordAsName, {e(TK::Identifier)}, pos_);
        } else {
            unexpected({e(TK::Identifier)});
        }
        return close(m, NK::DataDecl);
    }
    bool typed = false;
    if (eat(TK::Colon)) {
        typed = true;
        parseTypeList(TK::Eof);
    }
    if (!eat(TK::Assign)) {
        if (exported && isLet && typed && !panic_) {
            // `export let inf: float`: a value the C++ module of the declaration supplies, as a
            // function without a body stands for its operator (design principles 9.4).
            return close(m, NK::DataDecl);
        }
        if (!typed && !panic_) {
            error(SyntaxError::Kind::MissingInitializer, {e(TK::Colon), e(TK::Assign)}, prev_);
        } else {
            unexpected({e(TK::Assign)});
        }
        return close(m, NK::DataDecl);
    }
    parseDataList(TK::Eof);
    close(m, NK::DataDecl);
}

/// typeDecl : frontMatter? 'type' identRef '&'? ('of' typeExpr)?
///            ('<' typeParam (',' typeParam)* ','? ('>' | '>='))?
///            ('=' typeExpr)?
///
/// A declaration without the right side names a type a C++ module provides (design principles
/// 8.8): `export type Graph`, `export type Txn<F>`. `>=` closes the parameters and is the `=`.
/// A parameter is a type name or a compile-time value (see typeParam). A `&` on the name declares
/// a named reference type: `type Counter& = int` (state in the program), `type Fd&` (state outside
/// it), or `type Node& of P` (derived, owned by `P`); uses write the name alone.
void ParserImpl::parseTypeDecl() {
    const size_t m = mark();
    parseFrontMatter();
    parseTypeDeclRest(m);
}

/// The part of typeDecl after the tags that may precede it; `m` marks where it began.
void ParserImpl::parseTypeDeclRest(size_t m) {
    if (!expect(TK::KwType)) {
        return close(m, NK::TypeDecl);
    }
    parseIdentRef(NK::IdentRef);
    bool reference = false;
    if (cur_ == TK::Amp) {
        bump();
        reference = true;
    }
    if (reference && atWord(0, "of")) {
        bump();
        parseType();
    }
    bool rightSide = false;
    if (cur_ == TK::LAngle || cur_ == TK::Lt) {
        const uint32_t open = pos_;
        bump();
        // The list is an angle-bracket one, so a `>` that touches the token before it closes it
        // instead of standing for the comparison: a value parameter may write a default, and
        // `= 2>` ends the list rather than reading `2 > ...` as a comparison.
        Scope scope(*this, false, open);
        parseTypeParam();
        while (cur_ == TK::Comma && peek(1) != TK::Gt && peek(1) != TK::GtEq) {
            bump();
            parseTypeParam();
        }
        eat(TK::Comma);
        if (eat(TK::GtEq)) {
            rightSide = true;
        } else if (cur_ == TK::Gt) {
            bump();
            rightSide = eat(TK::Assign);
        } else {
            unexpected({e(TK::Comma), e(TK::Gt)});
        }
    } else {
        rightSide = eat(TK::Assign);
    }
    if (panic_) {
        return close(m, NK::TypeDecl);
    }
    if (rightSide) {
        parseType();
    }
    close(m, NK::TypeDecl);
}

/// typeParam : identDef | 'constas' identDef ':' typeExpr ('=' dataExpr)?
///
/// A parameter of a type function (design principles 7.6), as a type name or as a compile-time
/// value the right-hand side reads -- `type Buf<T, constas n: int> = T[n]` is `f32[4]` where a use
/// writes `Buf<f32, const 4>`. The kind is written here, so a use gives a value where the
/// declaration says the position takes one, and it writes that value as `const <expression>`. A
/// value may write a default, the same rule as any other parameter (design principles 6.4), and a
/// parameter without a default may not follow one that has one. The type of a value parameter is
/// required; leaving it out is parsed so that the semantic stage reports it rather than the parser
/// refusing the text.
void ParserImpl::parseTypeParam() {
    const size_t m = mark();
    if (cur_ == TK::KwConstas) {
        bump();
        parseIdentDef();
        if (eat(TK::Colon)) {
            parseType();
            if (eat(TK::Assign)) {
                parseExpr();
            }
        }
    } else {
        parseIdentDef();
    }
    close(m, NK::TypeParam);
}

/// resourceDecl : 'export'? 'resource' identDef ('=' bracketIdents
///   | ('unordered' | 'idempotent' | 'overwriting' | 'readonly' | 'observed')*)?
///
/// A resource declaration (docs/design/evaluation/resources.cn.md 4, design principles 3.3):
/// `resource fs` names an ambient resource of the module, `resource io = [console, fs]` a group of
/// resources and other groups, and the words after a single name are the modifiers of the resource
/// -- the table `kResourceModifierWords` (`parse/ast/resource_modifiers.h`) is the list of them,
/// written out in this production because a production is a specification and has to name what it
/// accepts -- which say which equalities an access to it satisfies (design principles 3.3,
/// "资源修饰词说明写满足哪些等式"). They are written in any order and may be combined; a
/// combination that cannot hold of one resource is reported by the semantic layer at the
/// declaration, not here, so the parser reads the words and those five are all a declaration may
/// carry. The table still holds `exclusive`, which the semantic layer refuses at the word
/// (`ExclusiveResourceModifier`); the parser reads it only so that refusal can name it, and this
/// production does not list it. `resource` and those words are contextual: they are not reserved
/// words, and a declaration starts with `resource` only when a name follows it.
void ParserImpl::parseResourceDecl() {
    const size_t m = mark();
    eat(TK::KwExport);
    bump(); // `resource`
    expectName(NK::IdentDef);
    if (eat(TK::Assign)) {
        // The group of a resource is written in brackets, and the text may end right after the
        // `=`: `parseBracketedIdents` asks for the bracket and reports it when it is not there,
        // rather than taking whatever token stands there.
        parseBracketedIdents(TK::RBracket, NK::BracketIdents);
    } else {
        // The words are read from the table rather than spelled here: the next word is a modifier
        // when the table has it, and the declaration ends at the first word it does not.
        for (;;) {
            bool wroteOne = false;
            for (const std::string_view word : ast::kResourceModifierWords) {
                if (atWord(0, word)) {
                    bump();
                    wroteOne = true;
                    break;
                }
            }
            if (!wroteOne) {
                break;
            }
        }
    }
    close(m, NK::ResourceDecl);
}

/// Whether a resource declaration starts at offset `n`: `resource` followed by a name.
bool ParserImpl::atResourceDecl(uint32_t n) const {
    return atWord(n, "resource") && peek(n + 1) == TK::Identifier;
}

/// retStmt : 'return' dataList
void ParserImpl::parseRetStmt() {
    const size_t m = mark();
    bump();
    parseDataList(TK::Eof);
    close(m, NK::RetStmt);
}

/// modifiers : 'sync'+
void ParserImpl::parseModifiers() {
    const size_t m = mark();
    while (isModifier(cur_)) {
        bump();
    }
    close(m, NK::Modifiers);
}

/// identDef : IDENTIFIER
///
/// The callers that know a name is there read it with `bump()` and wrap it themselves; the callers
/// that only expect one use `expectName`, which reports the token that stands where the name was.
/// Asking through `identDef` is what the parser does where a name is required but the text may end
/// where the name should be. There, taking the token that stands at the end would fold the terminal
/// token into the tree, and `parseProgram` closes the Program node with that same token, so the
/// tree would hold one token twice and stop being lossless.
void ParserImpl::parseIdentDef() { expectName(NK::IdentDef); }

/// identRef : (IDENTIFIER '::')* IDENTIFIER
/// `kind` is IdentRef where a name is required, RefData for an operand, RefType for a type.
void ParserImpl::parseIdentRef(NK kind) {
    if (cur_ != TK::Identifier) {
        if (isKeyword(cur_)) {
            error(SyntaxError::Kind::KeywordAsName, {e(TK::Identifier)}, pos_);
        } else {
            unexpected({e(TK::Identifier)});
        }
        return;
    }
    const size_t m = mark();
    bump();
    // `::<` is a type application, `::[` the key of a variant named by a compile-time key
    // (`E::[v]`): neither continues the name.
    while (cur_ == TK::ColonColon && peek(1) != TK::Lt && peek(1) != TK::LAngle &&
           peek(1) != TK::LBracket) {
        bump();
        if (cur_ != TK::Identifier) {
            if (isKeyword(cur_)) {
                error(SyntaxError::Kind::KeywordAsName, {e(TK::Identifier)}, pos_);
            } else {
                unexpected({e(TK::Identifier)});
            }
            break;
        }
        bump();
    }
    close(m, kind);
}

/// identList : identDef (',' identDef)*
/// Unbracketed (`let a, b = ...`): every comma is followed by a name.
/// A name that is not there (the text ends in the list) is reported, not read.
void ParserImpl::parseIdentList() {
    const size_t m = mark();
    parseIdentDef();
    while (cur_ == TK::Comma && !panic_) {
        bump();
        parseIdentDef();
    }
    close(m, NK::IdentList);
}

/// parentIdents : '(' identList? ','? ')'
/// bracedIdents : '{' identList? ','? '}'
/// bracketIdents : '[' identList? ','? ']'
/// The opening token of the list that `closer` closes.
static TK openOf(TK closer) {
    return closer == TK::RParen ? TK::LParen : closer == TK::RBracket ? TK::LBracket : TK::LBrace;
}

/// The caller passes the opening token it decided on; the function asks for it, so a text that ends
/// where the list opens is reported rather than read: taking the terminal token as the opener would
/// fold it into the tree and leave the Program node without it (or with it twice), which is not
/// lossless. A name that is not there is reported by `parseIdentDef` in the same way.
///
/// `wildcards` is the one place a `_` may stand among the names: the carrier of a declaration that
/// destructures a tuple (`let (x, _) = t`). `let _ = e` accepts it already (design principles 3.6:
/// a value dropped on purpose), and a name list of one of those keeps the same shape -- the `_` is
/// closed as an `IdentDef`, as it is there, so the tree reads the same.
void ParserImpl::parseBracketedIdents(TK closer, NK kind, bool wildcards) {
    const size_t m = mark();
    if (!expect(openOf(closer))) {
        return close(m, kind);
    }
    const auto item = [&]() {
        if (!wildcards || cur_ != TK::Underscore) {
            parseIdentDef();
            return;
        }
        const size_t wm = mark();
        bump();
        close(wm, NK::IdentDef);
    };
    {
        Scope scope(*this, false);
        if (cur_ != closer && cur_ != TK::Comma) {
            const size_t lm = mark();
            item();
            while (cur_ == TK::Comma && peek(1) != closer && !panic_) {
                bump();
                item();
            }
            close(lm, NK::IdentList);
        }
        eat(TK::Comma);
    }
    expectListEnd(closer);
    close(m, kind);
}

/// bodyParam : 'body' identDef parentParams? '=>' typeExpr resourceClause?
/// A body formal (graph.cn.md 3.6, graph-editing design 2.4): the region a rule's sides write by
/// its name, its entries the names in the parameter list before `=>`, its value the type after
/// it. `body inv => V` has no entries. `body` is not a keyword: a parameter named `body`
/// (`body: int`) is the ordinary form, and the word starts a body formal only where a name,
/// `(` or `=>` follows it. The parser reads a body formal only in a rule's parameter list
/// (`parseKeyParamPair` with `allowBody`); no other parameter list takes one.
void ParserImpl::parseBodyParam() {
    const size_t m = mark();
    bump(); // `body`
    parseIdentDef();
    if (cur_ == TK::LParen) {
        parseParentParams(false, false, false, false);
    }
    if (!panic_ && expect(TK::FatArrow)) {
        parseType();
        if (atWord(0, "uses") || atWord(0, "pure") || atWord(0, "panic") || atWord(0, "spelling")) {
            parseResourceClause();
        }
    }
    close(m, NK::BodyParam);
}

/// keyParamPair : ('var' | 'const')? identDef (':' typeExpr ('=' dataExpr)?)?
///              | 'var'? identDef (':' typeExpr ('=' dataExpr)?)?
///              | '...' identDef (':' typeExpr)?
///              | '...' typeExpr
///              | 'constas' identDef (':' typeExpr ('=' dataExpr)?)?
///              | bodyParam
/// The first alternative is a rule's or a fact's parameter, where `const` says the left side
/// matches a constant there (design principles 11.2); everywhere else a parameter writes `var`,
/// `constas` or nothing, and `const` is not a word a parameter takes. A body formal
/// (`bodyParam`) is read in a rule's parameter list only and stands among its ordinary
/// parameters; a function, a lambda or a function type takes none.
/// A rest parameter is written untyped and last in a function declaration's parameter list
/// (design principles 7.5). A `constas` parameter may stand at any position in that list -- the
/// ordinary one or the `with` one, which are an ordinary parameter and a context parameter of
/// the same declaration -- and is a compile-time value, not a runtime parameter (design
/// principles 6.4, 7.4); it may write a default there, as either kind of parameter may
/// (`with <constas stride: int = 1>`, `f(x: int, constas n: int = 1)`). A type written after a
/// rest parameter, or left out of a `constas` one, is parsed so that the semantic stage can
/// report it; the parameter lists of a lambda, a function type and a rule take neither.
void ParserImpl::parseKeyParamPair(
    bool allowRest, bool allowConstas, bool allowConst, bool allowBody) {
    const size_t m = mark();
    if (allowBody && atWord(0, "body") && peek(1) == TK::Identifier &&
        (peek(2) == TK::LParen || peek(2) == TK::FatArrow)) {
        parseBodyParam();
        return;
    }
    if (lambdaParams_ && cur_ == TK::LParen) {
        // A lambda parameter destructured as a tuple: `((a, b)) => ...`. The rule is the one of
        // `let (a, b) = p`: the names take the elements of the tuple the position passes.
        bump();
        parseIdentDef();
        while (cur_ == TK::Comma && peek(1) != TK::RParen && !panic_) {
            bump();
            parseIdentDef();
        }
        eat(TK::Comma);
        if (!panic_) {
            expect(TK::RParen);
        }
        close(m, NK::TupleParam);
        return;
    }
    if (allowRest && (cur_ == TK::DotDot || cur_ == TK::Ellipsis)) {
        // A parameter pack is written `...` (design principles 7.6); `...` is an interval, a
        // composition or a stream type. Reported here, naming the spelling, and read on as the
        // pack it was meant to be, so one mistake is one sentence.
        if (cur_ == TK::DotDot) {
            unexpected({e(TK::Ellipsis)});
        }
        bump();
        // `...ts` (and `...P` in a function type) is a name; `...ParamsOf<F>` is a type expression,
        // a pack written out in a function type's parameter list.
        const bool plain =
            cur_ == TK::Identifier && (peek(1) == TK::Colon || peek(1) == TK::Comma ||
                                       peek(1) == TK::RParen || peek(1) == TK::Gt);
        if (plain) {
            parseIdentDef();
            if (eat(TK::Colon)) {
                parseType();
            }
        } else {
            parseType();
        }
        close(m, NK::KeyParamPair);
        return;
    }
    if (allowConstas && cur_ == TK::KwConstas) {
        // `constas n: int` binds a compile-time value in a function declaration (design
        // principles 7.4). The type is required, but leaving it out is parsed as well, so that
        // the semantic stage reports it with a diagnostic instead of a bare syntax error.
        bump();
        parseIdentDef();
        if (eat(TK::Colon)) {
            parseType();
            // A `constas` parameter may write a default (`with <constas stride: int = 1>`,
            // `f(x: int, constas n: int = 1)`): the value a call leaves out is the
            // declaration's constant, as it is for any other parameter (design principles 6.4).
            if (eat(TK::Assign)) {
                parseExpr();
            }
        }
        close(m, NK::KeyParamPair);
        return;
    }
    if (!eat(TK::KwVar) && allowConst) {
        eat(TK::KwConst);
    }
    parseIdentDef();
    // Only a lambda may leave the type out (see lambdaParams_); a declaration and a function
    // type require it, and report the `:` that is missing.
    if (!panic_ && (lambdaParams_ ? eat(TK::Colon) : expect(TK::Colon))) {
        parseType();
        if (eat(TK::Assign)) {
            parseExpr();
        }
    }
    close(m, NK::KeyParamPair);
}

/// pairedParams : keyParamPair (',' keyParamPair)*
void ParserImpl::parsePairedParams(
    TK closer, bool allowRest, bool allowConstas, bool allowConst, bool allowBody) {
    const size_t m = mark();
    parseKeyParamPair(allowRest, allowConstas, allowConst, allowBody);
    while (cur_ == TK::Comma && peek(1) != closer && !panic_) {
        bump();
        parseKeyParamPair(allowRest, allowConstas, allowConst, allowBody);
    }
    close(m, NK::PairedParams);
}

/// parentParams : '(' pairedParams? ','? ')'
void ParserImpl::parseParentParams(
    bool allowRest, bool allowConstas, bool allowConst, bool allowBody) {
    const size_t m = mark();
    if (!expect(TK::LParen)) {
        return;
    }
    {
        Scope scope(*this, false);
        if (cur_ == TK::Identifier || cur_ == TK::KwVar || (allowConst && cur_ == TK::KwConst) ||
            (lambdaParams_ && cur_ == TK::LParen) ||
            (allowRest && (cur_ == TK::DotDot || cur_ == TK::Ellipsis)) ||
            (allowConstas && cur_ == TK::KwConstas)) {
            parsePairedParams(TK::RParen, allowRest, allowConstas, allowConst, allowBody);
        } else if (cur_ != TK::RParen && cur_ != TK::Comma) {
            unexpected(
                {e(TK::Comma), e(TK::RParen), e(TK::KwVar), e(TK::KwConstas), e(TK::Identifier)});
        }
        eat(TK::Comma);
    }
    if (!panic_) {
        expectListEnd(TK::RParen);
    }
    close(m, NK::ParentParams);
}

/// angledParams : '<' pairedParams? ','? '>'
/// The `<` of a parameter list need not touch anything (`with <T: type>`).
void ParserImpl::parseAngledParams(bool allowRest, bool allowConstas, bool allowConst) {
    if (cur_ != TK::Lt && cur_ != TK::LAngle) {
        unexpected({e(TK::Lt)});
        return;
    }
    const size_t m      = mark();
    const uint32_t open = pos_;
    bump();
    {
        Scope scope(*this, false, open);
        if (!allowConst && cur_ == TK::KwConst) {
            unexpected({e(TK::KwVar), e(TK::KwConstas), e(TK::Identifier), e(TK::Gt)});
        } else if (cur_ != TK::Gt && cur_ != TK::Comma) {
            parsePairedParams(TK::Gt, allowRest, allowConstas, allowConst);
        }
        eat(TK::Comma);
        if (!panic_ && cur_ != TK::Gt) {
            unexpected({e(TK::Comma), e(TK::Gt)});
        }
    }
    eat(TK::Gt);
    close(m, NK::AngledParams);
}

} // namespace camel::parse::syntax
