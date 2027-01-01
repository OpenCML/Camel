// Copyright (c) the OpenCML Organization
// SPDX-License-Identifier: MIT

// What this file owns: the expression tree: patterns and the value-level `match`, the static forms
// over types, control, every operator level from `=` down to unary, the annotation and the member
// access built from it, and the loop.

#include "builder_internal.h"
#include "camel/core/context/context_fwd.h"
#include "camel/core/error/diagnostics/messages/semantic.h"
#include "camel/core/error/diagnostics/messages/syntax.h"

namespace {

// A token as a diagnostic shows it: quoted, on one line, not longer than a few words.
inline std::string quoteForDiagnostic(std::string text) {
    if (const size_t nl = text.find('\n'); nl != std::string::npos) {
        text = text.substr(0, nl) + "...";
    }
    if (text.size() > 24) {
        size_t cut = 20;
        while (cut > 0 && (static_cast<unsigned char>(text[cut]) & 0xC0) == 0x80) {
            --cut;
        }
        text = text.substr(0, cut) + "...";
    }
    return "'" + text + "'";
}

inline syn::TokenRef tokenOf(syn::Child child) { return child.token(); }

// The full head pattern of an `each`: a name, a tuple of patterns, or a struct whose fields may
// hold patterns of their own. This is the AST form; the flat names are its leaves.
EachPattern eachPatternOfStructOrTupleOrName(cst::Pattern context);
void collectEachLeaves(const EachPattern &pattern, std::vector<Reference> &names);

EachPattern eachPatternOfStruct(cst::EnumStructPattern structPattern) {
    EachPattern pattern;
    pattern.kind = EachPattern::Kind::Struct;
    for (size_t i = 0; i < structPattern->childCount(); ++i) {
        const auto child = structPattern->child(i);
        if (!child.isToken() || child.token()->kind() != TK::Identifier) {
            continue;
        }
        const std::string field = child.text();
        const auto next         = structPattern->child(i + 1);
        pattern.fieldNames.push_back(field);
        if (next.isToken() && next.token()->kind() == TK::Colon) {
            const auto value = structPattern->child(i + 2);
            if (value.isNode()) {
                pattern.children.push_back(
                    eachPatternOfStructOrTupleOrName(cst::Pattern(value.node())));
            } else {
                pattern.children.push_back(EachPattern{});
                pattern.children.back().kind = EachPattern::Kind::Name;
                pattern.children.back().name = field;
            }
        } else {
            EachPattern shorthand;
            shorthand.kind = EachPattern::Kind::Name;
            shorthand.name = field;
            pattern.children.push_back(std::move(shorthand));
        }
    }
    return pattern;
}

EachPattern eachPatternOfTuple(cst::EnumTuplePattern tuplePattern) {
    EachPattern pattern;
    pattern.kind = EachPattern::Kind::Tuple;
    for (const auto field : tuplePattern->all<cst::Pattern>()) {
        pattern.children.push_back(eachPatternOfStructOrTupleOrName(field));
    }
    return pattern;
}

EachPattern eachPatternOfStructOrTupleOrName(cst::Pattern context) {
    if (const auto structPattern = context->get<cst::EnumStructPattern>()) {
        return eachPatternOfStruct(structPattern);
    }
    if (const auto tuplePattern = context->get<cst::EnumTuplePattern>()) {
        return eachPatternOfTuple(tuplePattern);
    }
    EachPattern pattern;
    pattern.kind = EachPattern::Kind::Name;
    if (const auto name = context->get<cst::IdentRef>()) {
        pattern.name = name->text();
    } else {
        pattern.name = "_";
    }
    return pattern;
}

EachPattern eachPatternOfHead(cst::EachFor clause, syn::Node &nameNode) {
    if (const auto tuple = clause->get<cst::EnumTuplePattern>()) {
        nameNode = tuple;
        return eachPatternOfTuple(tuple);
    }
    if (const auto structPattern = clause->get<cst::EnumStructPattern>()) {
        nameNode = structPattern;
        return eachPatternOfStruct(structPattern);
    }
    EachPattern pattern;
    pattern.kind = EachPattern::Kind::Name;
    pattern.name = clause->get<cst::IdentDef>()->text();
    nameNode     = clause->get<cst::IdentDef>();
    return pattern;
}

void collectEachLeaves(const EachPattern &pattern, std::vector<Reference> &names) {
    if (pattern.kind == EachPattern::Kind::Name) {
        names.emplace_back(pattern.name);
        return;
    }
    for (const EachPattern &child : pattern.children) {
        collectEachLeaves(child, names);
    }
}

// The end of an interval the program left out (`..b`, `a..`, `..`): the `null` literal, written
// at the token that leaves it out. An interval's two ends are the `int?` fields of its value, so
// an end that is not written is a field with no value (design principles 6.2), and the tree holds
// the same literal a `null` written by the program is.
inline node_ptr_t openEndOf(syn::Child separator) {
    const syn::TokenRef token = separator.token();
    node_ptr_t node           = createNodeAs<LiteralLoad>(Literal(LiteralType::Null, "null"));
    setNodeTokenRange(
        node,
        static_cast<size_t>(token->index()),
        static_cast<size_t>(token->index()) + 1);
    setNodeOriginByOffsets(node, token->begin(), token->end());
    return node;
}

} // namespace

/*
pattern
    : 'error' identDef
    | identRef (enumTuplePattern | enumStructPattern)?
    | literal
    | '_' // wildcard
    ;
fieldPattern
    : identRef | '_'
    ;
*/
Value Builder::visitPattern(cst::Pattern context) {
    ENTER("Pattern");
    if (context->get<cst::FuncPattern>()) {
        // A `case func` arm's pattern is read by `visitMatchCase`, which builds the arm and
        // refuses it by name (`FunctionMatchUnavailable`); as a pattern node it is the wildcard,
        // since nothing that reads a pattern is reached for the arm.
        node_ptr_t wildcard = createNodeAs<NullLoad>();
        setNodeTokenRangeByContext(wildcard, context);
        LEAVE("Pattern");
        return wildcard;
    }
    node_ptr_t res;
    if (context->get<cst::Literal>()) {
        Literal literal = value_cast<Literal>(visitLiteral(context->get<cst::Literal>()));
        res             = createNodeAs<LiteralLoad>(literal);
        if (context->get<cst::Literal>()->tok(TK::RawString)) {
            // `case r"C:\dir"`: the pattern's value is the text, not what escapes would make.
            unwrapNodeAs<LiteralLoad>(res)->setFromRawString();
        }
        setNodeTokenRangeByContext(res, context->get<cst::Literal>());
    } else if (context->text() == "_") {
        res = createNodeAs<NullLoad>();
        setNodeTokenRangeByContext(res, context);
    } else if (context->get<cst::IdentRef>()) {
        // The two fixed patterns over a tagged value (design principles 3.7): `v` binds the
        // value taken out of a `T?` / `T!`, `error e` binds the error of a failed `T!`. Both
        // are a reference node; `error e` carries the bound name as its child. Whether the
        // scrutinee has such a type is known to the graph builder only, which reports an
        // identifier pattern over any other type by the rule itself: only the two marks `T?` and
        // `T!` can be taken apart (design principles 3.7). The parser reads the second
        // word of a pattern only after `error` (`parsePattern`), so the name here is the error's.
        if (context->get<cst::EnumTuplePattern>() || context->get<cst::EnumStructPattern>() ||
            context->get<cst::EnumVariantKey>() ||
            context->get<cst::IdentRef>()->text().find("::") != std::string::npos) {
            // A variant without fields is written by its qualified name (`case Shape::Empty`):
            // a plain name would be a binding, and what an identifier pattern binds over a
            // value that is not `T?` / `T!` has not been decided. A variant named by a
            // compile-time key (`case Shape::[v]`) is a variant pattern even though the path
            // before the key carries no `::` of its own.
            res = any2node(visitEnumPattern(context, context->get<cst::IdentRef>()));
            LEAVE("Pattern");
            return res;
        }
        res = createNodeAs<RefDataLoad>(Reference(context->get<cst::IdentRef>()->text()));
        setNodeTokenRangeByContext(res, context);
        if (context->get<cst::IdentDef>()) {
            node_ptr_t bound =
                createNodeAs<RefDataLoad>(Reference(context->get<cst::IdentDef>()->text()));
            setNodeTokenRangeByContext(bound, context->get<cst::IdentDef>());
            *res << bound;
        }
    } else {
        // A pattern is an identifier, a variant path, a literal or `_`. What the fields of a
        // variant bind is read by the enum patterns above; the parser builds no other shape.
        ASSERT(false, "a pattern of another shape reached the builder");
        res = createNodeAs<NullLoad>();
        setNodeTokenRangeByContext(res, context);
    }
    LEAVE("Pattern");
    return res;
}

/*
matchCase
    : CASE pattern ('|' pattern)* whenClause? '=>' blockExpr
    ;
*/
Value Builder::visitMatchCase(cst::MatchCase context) {
    ENTER("MatchCase");
    // `case a | b => body` enters the body when any of its patterns matches. A branch has one
    // value per arm, so the case becomes one arm per pattern, each with its own copy of the
    // body (not only the first pattern is read). An alternative that is the wildcard
    // matches everything: the whole case is then the wildcard arm.
    std::vector<node_ptr_t> patterns;
    std::vector<cst::Pattern> patternContexts;
    for (const auto patternContext : context->all<cst::Pattern>()) {
        node_ptr_t pattern;
        if (patternContext->get<cst::FuncPattern>()) {
            // A `case func` arm's pattern is a function-value pattern (graph.cn.md 3.7.2,
            // graph-editing design 2.5): its block names the values the body computes and the
            // body variables the arm declares. Those are read below; the arm itself is refused
            // by name there (`FunctionMatchUnavailable`), and the pattern node kept for it is
            // the wildcard, since nothing that reads a pattern is reached for the arm.
            pattern = createNodeAs<NullLoad>();
            setNodeTokenRangeByContext(pattern, patternContext);
            patterns.push_back(pattern);
            patternContexts.push_back(patternContext);
            continue;
        }
        pattern = any2node(visitPattern(patternContext));
        if (pattern->type() == LoadType::Null) {
            patterns.assign(1, pattern);
            patternContexts.assign(1, patternContext);
            break;
        }
        patterns.push_back(pattern);
        patternContexts.push_back(patternContext);
    }
    // The guard of the case, built once per arm as the body is: each arm builds its own copy of
    // it, in the scope of that arm's pattern, so the names the pattern binds are the ones it
    // reads (and one arm's guard never sees another arm's bindings). One copy per arm is also
    // what the tree asks for -- a node belongs to one parent (tree.h, `operator<<`) -- so an arm
    // cannot hang the node its neighbour already hung.
    const auto whenClause = context->get<cst::WhenClause>();
    std::vector<node_ptr_t> caseNodes;
    for (size_t arm = 0; arm < patterns.size(); ++arm) {
        const node_ptr_t &pattern = patterns[arm];
        const cst::Pattern patternContext =
            arm < patternContexts.size() ? patternContexts[arm] : cst::Pattern();
        node_ptr_t caseNode = createNodeAs<MatchCaseLoad>();
        setNodeTokenRangeByContext(caseNode, context);
        node_ptr_t exprNode;
        if (patternContext && patternContext->get<cst::FuncPattern>()) {
            // `case func (m: Model, d: Batch) { let k = 0.01; body e(m: Model, d: Batch, k: float)
            // => Model } => func (m: Model, d: Batch, lr: float) => Model { e where k = lr }`: the
            // pattern's parameter list names the values the call passes, its `let`s the values the
            // body computes, and its body variables are placed on the right side as a rule's are,
            // their entries connected to the names bound there and `where` substituting entries.
            // Matching the function value by its body needs the region matcher, which is not
            // built, so the arm is read and refused here, at its `case`.
            const auto funcPattern = patternContext->get<cst::FuncPattern>();
            const auto outerBodies = bodyVars_;
            const size_t outerBase = bodyVarScopeBase_;
            // The pattern's own names -- the parameters of the matched value's call and the
            // values its body computes -- are in scope in its `let` values and in the arm's
            // condition. They are not bindings of the arm's right side: the right side is a
            // function value of its own, and the entries of the arm's body variables connect to
            // the bindings where the placement stands there (`func (m, d, lr) => ... { e where k
            // = lr }`), or take a `where` value.
            pushValueScope();
            if (const auto params = funcPattern->get<cst::ParentParams>()) {
                if (const auto pairs = params->get<cst::PairedParams>()) {
                    for (const auto pair : pairs->all<cst::KeyParamPair>()) {
                        if (const auto ident = pair->get<cst::IdentDef>()) {
                            bindValueName(std::string(ident->text()));
                        }
                    }
                }
            }
            for (const auto let : funcPattern->all<cst::FuncPatternLet>()) {
                if (const auto ident = let->get<cst::IdentDef>()) {
                    bindValueName(std::string(ident->text()));
                }
                // The value the body computes is an expression of the pattern and is read as
                // one: a placement written in it is checked at the definition.
                if (let->expr()) {
                    (void)visitExpr(let->expr());
                }
            }
            node_ptr_t guardNode;
            if (whenClause) {
                guardNode = any2node(visitExpr(whenClause->expr()));
            }
            popValueScope();
            bodyVars_.clear();
            for (const auto bodyParam : funcPattern->all<cst::BodyParam>()) {
                BodyVarDecl decl;
                const auto ident = bodyParam->get<cst::IdentDef>();
                decl.name        = ident ? std::string(ident->text()) : std::string();
                if (const auto entries = bodyParam->get<cst::ParentParams>()) {
                    if (const auto pairs = entries->get<cst::PairedParams>()) {
                        for (const auto pair : pairs->all<cst::KeyParamPair>()) {
                            if (const auto entryIdent = pair->get<cst::IdentDef>()) {
                                decl.entries.emplace_back(entryIdent->text());
                            }
                        }
                    }
                }
                bodyVars_.push_back(std::move(decl));
            }
            bodyVarScopeBase_ = valueScopes_.size();
            exprNode          = any2node(visitBlockExpr(context->lastChild().node()));
            *caseNode << pattern << exprNode;
            if (guardNode) {
                *caseNode << guardNode;
            }
            std::string names;
            for (const auto &decl : bodyVars_) {
                if (!names.empty()) {
                    names += ", ";
                }
                names += "'" + decl.name + "'";
            }
            if (diags_ != nullptr) {
                diags_->of(SemanticDiag::FunctionMatchUnavailable)
                    .at(rangeOf(context->tok(TK::KwCase), context->tok(TK::KwCase)))
                    .commit(names.empty() ? std::string("none") : names);
            }
            bodyVars_         = outerBodies;
            bodyVarScopeBase_ = outerBase;
        } else {
            // The names the arm's pattern binds are the value names its condition and its body
            // read: a body variable placed there connects its entries to them (graph.cn.md 3.6).
            pushValueScope();
            bindPatternNames(patternContext);
            exprNode = any2node(visitBlockExpr(context->lastChild().node()));
            *caseNode << pattern << exprNode;
            if (whenClause) {
                *caseNode << any2node(visitExpr(whenClause->expr()));
            }
            popValueScope();
        }
        registerAstSemanticBundle(
            caseNode,
            {
                semanticPart(
                    camel::source::SemanticRole::Keyword,
                    deriveAstAnchorOrigin(caseNode, context->tok(TK::KwCase), "ast.match.case"),
                    -1,
                    "case"),
                semanticPart(
                    camel::source::SemanticRole::CaseValue,
                    nodeOrigin(pattern),
                    0,
                    "pattern"),
                semanticPart(
                    camel::source::SemanticRole::CaseBody,
                    nodeOrigin(exprNode),
                    -1,
                    "body"),
            });
        caseNodes.push_back(caseNode);
    }
    LEAVE("MatchCase");
    return caseNodes;
}

/*
staticForExpr
    : STATIC staticForHeader '=>' blockExpr
    ;
staticForHeader
    : FOR '(' identDef (',' identDef)* ')' IN ('fields' typeExpr | 'indices' dataExpr)
    ;
`indices` walks the positions of a tuple value; its operand is child 0 as an
ordinary expression, where `fields` has a type there. The head may name up to three things --
`fields`'s element is the triple (name, type, tags), every other element is one thing -- and
whether the count fits is read from the element (`SemanticDiag::StaticHeadNameCount`).
*/
Value Builder::visitStaticForExpr(cst::StaticForExpr context) {
    ENTER("StaticForExpr");
    const auto bindings = context->all<cst::IdentDef>();
    const std::string valueName =
        bindings.size() > 0 ? std::string(bindings[0]->text()) : std::string("_");
    const std::string typeName =
        bindings.size() > 1 ? std::string(bindings[1]->text()) : std::string("_");
    const std::string tagsName =
        bindings.size() > 2 ? std::string(bindings[2]->text()) : std::string("_");
    const auto mode      = context->tok(TK::Identifier);
    const bool byIndices = mode && mode.text() == "indices";
    node_ptr_t forNode =
        createNodeAs<StaticForLoad>(valueName, typeName, tagsName, byIndices, bindings.size());
    setNodeTokenRangeByContext(forNode, context);
    // The header's names are bound in the body (and the walked shape is read in the same scope):
    // a body variable placed inside the generator connects its entries to them.
    pushValueScope();
    bindValueName(valueName);
    bindValueName(typeName);
    bindValueName(tagsName);
    node_ptr_t shapeNode =
        byIndices ? any2node(visitExpr(context->expr())) : any2node(visitType(context->type()));
    *forNode << shapeNode;
    node_ptr_t bodyNode = any2node(visitBlockExpr(context->lastChild().node()));
    popValueScope();
    *forNode << bodyNode;
    registerAstSemanticBundle(
        forNode,
        {
            semanticPart(
                camel::source::SemanticRole::Keyword,
                deriveAstAnchorOrigin(forNode, context->tok(TK::KwStatic), "ast.static.for.strong"),
                -1,
                "static"),
            semanticPart(
                camel::source::SemanticRole::Keyword,
                deriveAstAnchorOrigin(forNode, context->tok(TK::KwFor), "ast.static.for"),
                -1,
                "for"),
            semanticPart(
                camel::source::SemanticRole::BranchCondition,
                nodeOrigin(shapeNode),
                -1,
                byIndices ? "indices" : "type"),
        });
    LEAVE("StaticForExpr");
    return forNode;
}

/*
staticLoopExpr
    : STATIC LOOP loopState (',' loopState)* staticLoopHeader DO blockExpr
    ;
The children of the node are described at StaticLoopLoad: a Repeated Data of the first values,
the walked shape (a type for `fields`, a value for `indices` and for a sequence), and the body.
The head's own production is `staticLoopHeader`: `for i in <序列>`, without the
parentheses `static for` still has.
*/
Value Builder::visitStaticLoopExpr(cst::StaticLoopExpr context) {
    ENTER("StaticLoopExpr");
    std::vector<Reference> state;
    std::vector<node_ptr_t> stateTypes;
    node_ptr_t inits = createNodeAs<RepeatedLoad>("Data");
    setNodeTokenRangeByContext(inits, context);
    for (const auto entry : context->all<cst::LoopState>()) {
        state.emplace_back(entry->get<cst::IdentDef>()->text());
        // A head may write the type of a state; it is read in the order the states are written,
        // and stays empty for every state of a head that writes none.
        const auto written = entry->type();
        stateTypes.push_back(written ? any2node(visitType(written)) : nullptr);
        *inits << any2node(visitExpr(entry->expr()));
    }
    const auto bindings = context->all<cst::IdentDef>();
    const std::string valueName =
        bindings.size() > 0 ? std::string(bindings[0]->text()) : std::string("_");
    const std::string typeName =
        bindings.size() > 1 ? std::string(bindings[1]->text()) : std::string("_");
    const std::string tagsName =
        bindings.size() > 2 ? std::string(bindings[2]->text()) : std::string("_");
    // The subject word of the head is the only direct identifier token of the node (`acc`,
    // `i` and the names of the states are inside their own nodes): `fields`, `indices`, or
    // nothing at all when what follows `in` is a sequence.
    const auto mode       = context->tok(TK::Identifier);
    const bool byIndices  = mode && mode.text() == "indices";
    const bool byFields   = mode && mode.text() == "fields";
    const bool bySequence = !byIndices && !byFields;
    node_ptr_t loopNode   = createNodeAs<StaticLoopLoad>(
        state,
        valueName,
        typeName,
        tagsName,
        byIndices,
        bySequence,
        bindings.size(),
        stateTypes);
    setNodeTokenRangeByContext(loopNode, context);
    *loopNode << inits;
    // The states, and the names the head calls the round's value, type and tags, are bound in
    // the body and the walked shape: a body variable placed there connects entries to them.
    pushValueScope();
    for (const Reference &stateRef : state) {
        bindValueName(stateRef.ident());
    }
    bindValueName(valueName);
    bindValueName(typeName);
    bindValueName(tagsName);
    node_ptr_t shapeNode = byIndices || bySequence ? any2node(visitExpr(context->expr()))
                                                   : any2node(visitType(context->type()));
    *loopNode << shapeNode;
    node_ptr_t bodyNode = any2node(visitBlockExpr(context->lastChild().node()));
    popValueScope();
    *loopNode << bodyNode;
    registerAstSemanticBundle(
        loopNode,
        {
            semanticPart(
                camel::source::SemanticRole::Keyword,
                deriveAstAnchorOrigin(
                    loopNode,
                    context->tok(TK::KwStatic),
                    "ast.static.loop.strong"),
                -1,
                "static"),
            semanticPart(
                camel::source::SemanticRole::Keyword,
                deriveAstAnchorOrigin(loopNode, context->tok(TK::KwLoop), "ast.static.loop"),
                -1,
                "loop"),
            semanticPart(
                camel::source::SemanticRole::BranchCondition,
                nodeOrigin(shapeNode),
                -1,
                byIndices ? "indices" : (bySequence ? "sequence" : "type")),
        });
    LEAVE("StaticLoopExpr");
    return loopNode;
}

/*
staticErrorExpr
    : 'static' 'error' (STRING | MULTI_STR)
    ;
The text is the literal: child [0] is the string literal, kept as written so the diagnostic
carries the library's own message and the formatter prints the expression back.
*/
Value Builder::visitStaticErrorExpr(cst::StaticErrorExpr context) {
    ENTER("StaticErrorExpr");
    node_ptr_t res = createNodeAs<StaticErrorLoad>();
    setNodeTokenRangeByContext(res, context);
    *res << any2node(visitExpr(context->expr()));
    LEAVE("StaticErrorExpr");
    return res;
}

/*
staticCallExpr
    : STATIC annoExpr
    ;
The parser keeps `static` on a call: the operand is an `annoExpr` whose last operation is the
call. The mark is passed to the call's AST node; the graph builder reads it there.
*/
Value Builder::visitStaticCallExpr(cst::StaticCallExpr context) {
    ENTER("StaticCallExpr");
    node_ptr_t call = any2node(visitExpr(context->expr()));
    if (call != nullptr && call->type() == LoadType::Data &&
        call->loadAs<DataLoad>()->dataType() == DataType::ReservedExpr &&
        call->loadAs<ReservedExprLoad>()->op() == ReservedDataOp::Call) {
        call->loadAs<ReservedExprLoad>()->setStaticCall(true);
    }
    LEAVE("StaticCallExpr");
    return call;
}
/*
ctrlExpr
    : IF logicalOrExpr THEN blockExpr (ELSE blockExpr)?
    | MATCH identRef '{' matchCase+ '}'
    | TRY stmtBlock catchClause+ (FINALLY stmtBlock)?
    ;
*/
Value Builder::visitCtrlExpr(syn::Node context) {
    ENTER("CtrlExpr");
    node_ptr_t ctrlNode = nullptr;
    switch (context.kind()) {
    case NK::IfExpr: // IF logicalOrExpr THEN blockExpr (ELSE blockExpr)?
    {
        ctrlNode = createNodeAs<IfExprLoad>();
        setNodeTokenRangeByContext(ctrlNode, context);
        node_ptr_t condNode = any2node(visitExpr(context->expr()));
        node_ptr_t thenNode = any2node(visitBlockExpr(context->child(3).node()));
        *ctrlNode << condNode;
        *ctrlNode << thenNode;
        node_ptr_t elseBlockNode = createNodeAs<OptionalLoad>("StmtBlock");
        *ctrlNode << elseBlockNode;
        if (context->child(5).node()) {
            setNodeTokenRangeByContext(elseBlockNode, context->child(5).node());
            *elseBlockNode << any2node(visitBlockExpr(context->child(5).node()));
        } else {
            node_ptr_t stmts = createNodeAs<StmtBlockLoad>();
            *stmts << createNodeAs<RepeatedLoad>("Stmt");
            *elseBlockNode << stmts;
        }
        registerAstSemanticBundle(
            ctrlNode,
            {
                semanticPart(
                    camel::source::SemanticRole::Keyword,
                    deriveAstAnchorOrigin(ctrlNode, context->tok(TK::KwIf), "ast.if.keyword"),
                    -1,
                    "if"),
                semanticPart(
                    camel::source::SemanticRole::Keyword,
                    deriveAstAnchorOrigin(ctrlNode, context->tok(TK::KwThen), "ast.if.then"),
                    -1,
                    "then"),
                semanticPart(
                    camel::source::SemanticRole::Keyword,
                    context->tok(TK::KwElse)
                        ? deriveAstAnchorOrigin(ctrlNode, context->tok(TK::KwElse), "ast.if.else")
                        : camel::source::kInvalidOriginId,
                    -1,
                    "else"),
                semanticPart(
                    camel::source::SemanticRole::BranchCondition,
                    nodeOrigin(condNode),
                    -1,
                    "condition"),
                semanticPart(
                    camel::source::SemanticRole::BranchTarget,
                    nodeOrigin(thenNode),
                    0,
                    "then"),
                semanticPart(
                    camel::source::SemanticRole::BranchTarget,
                    elseBlockNode->empty() ? camel::source::kInvalidOriginId
                                           : nodeOrigin(elseBlockNode->front()),
                    1,
                    "else"),
            });
    } break;
    case NK::MatchTypeExpr: // MATCH TYPE typeExpr '{' typeCase* '}'
    {
        ctrlNode = any2node(visitMatchTypeExpr(cst::MatchTypeExpr(context)));
    } break;
    case NK::StaticForExpr: {
        ctrlNode = any2node(visitStaticForExpr(cst::StaticForExpr(context)));
    } break;
    case NK::MatchExpr: // MATCH logicalOrExpr '{' matchCase+ '}'
    {
        ctrlNode = createNodeAs<MatchExprLoad>();
        setNodeTokenRangeByContext(ctrlNode, context);
        node_ptr_t subjectNode = any2node(visitExpr(context->expr()));
        // The subject is evaluated once, before the cases; the graph builder tests its value.
        *ctrlNode << subjectNode;
        node_ptr_t casesNode = createNodeAs<RepeatedLoad>("MatchCase");
        setNodeTokenRangeByContext(casesNode, context);
        cst::MatchCase wildcardCase;
        bool wildcardSeen = false;
        for (const auto matchCase : context->all<cst::MatchCase>()) {
            if (wildcardSeen) {
                // The branch takes its last arm when no value matches, and `case _` always
                // matches: a case written after it is never taken (it is not entered in
                // the wildcard's place).
                diags_->of(SemanticDiag::MatchCaseAfterWildcard)
                    .at(rangeOf(matchCase->firstToken(), matchCase->lastToken()))
                    .commit();
                continue;
            }
            // A `case func` arm's pattern is a function-value pattern, not the wildcard: it
            // matches only a function value that computes the arm's body (graph.cn.md 3.7.2).
            // The arm is refused by name where it is built, and a case that holds one is never
            // the wildcard case an arm after it -- or a match of one arm alone -- is read as.
            bool caseHasFuncArm = false;
            for (const auto patternCtx : matchCase->all<cst::Pattern>()) {
                if (patternCtx->get<cst::FuncPattern>()) {
                    caseHasFuncArm = true;
                    break;
                }
            }
            // One node per pattern of the case (see visitMatchCase).
            for (const node_ptr_t &caseNode :
                 value_cast<std::vector<node_ptr_t>>(visitMatchCase(matchCase))) {
                *casesNode << caseNode;
            }
            // The first case that matches is taken, so nothing after the wildcard can be. A
            // guarded wildcard is not a wildcard: `case _ when c` is not taken when `c` is
            // false, so the cases written after it are still reached (and the guarded case
            // does not cover the match by itself).
            if (casesNode->size() > 0 && !caseHasFuncArm) {
                const node_ptr_t &lastCase = casesNode->at(casesNode->size() - 1);
                if (lastCase->front()->type() == LoadType::Null && lastCase->size() <= 2) {
                    wildcardCase = matchCase;
                    wildcardSeen = true;
                }
            }
        }
        if (wildcardCase && casesNode->size() == 1 &&
            subjectNode->load()->type() == LoadType::Data &&
            std::dynamic_pointer_cast<RefDataLoad>(subjectNode->load()) != nullptr) {
            // Only the wildcard is left: the match is its body, whatever the value. A branch
            // without a value to compare is read as an `if` on a boolean, so this is built as
            // one whose condition is true. Reading the name has no effect, so dropping the
            // read is not observable; a subject that is a call is kept in the general form
            // below, which evaluates it.
            // The arm's body is taken out of the case it was built in rather than hung here a
            // second time: the case is dropped in this form, and a node belongs to one parent
            // (tree.h, `operator<<`).
            ctrlNode = createNodeAs<IfExprLoad>();
            setNodeTokenRangeByContext(ctrlNode, context);
            node_ptr_t condNode = createNodeAs<LiteralLoad>(Literal(LiteralType::Boolean, "true"));
            setNodeTokenRangeByContext(condNode, context);
            node_ptr_t thenNode      = casesNode->at(0)->takeAt(1);
            node_ptr_t elseBlockNode = createNodeAs<OptionalLoad>("StmtBlock");
            setNodeTokenRangeByContext(elseBlockNode, wildcardCase->lastChild().node());
            *elseBlockNode << any2node(visitBlockExpr(wildcardCase->lastChild().node()));
            *ctrlNode << condNode << thenNode << elseBlockNode;
            registerAstSemanticBundle(
                ctrlNode,
                {
                    semanticPart(
                        camel::source::SemanticRole::Keyword,
                        deriveAstAnchorOrigin(
                            ctrlNode,
                            context->tok(TK::KwMatch),
                            "ast.match.keyword"),
                        -1,
                        "match"),
                    semanticPart(
                        camel::source::SemanticRole::BranchCondition,
                        nodeOrigin(condNode),
                        -1,
                        "condition"),
                    semanticPart(
                        camel::source::SemanticRole::BranchTarget,
                        nodeOrigin(thenNode),
                        0,
                        "then"),
                    semanticPart(
                        camel::source::SemanticRole::BranchTarget,
                        nodeOrigin(elseBlockNode->front()),
                        1,
                        "else"),
                });
            break;
        }
        *ctrlNode << casesNode;
        std::string subjectText                        = syn::Node(context->expr())->text();
        std::vector<camel::source::SemanticPart> parts = {
            semanticPart(
                camel::source::SemanticRole::Keyword,
                deriveAstAnchorOrigin(ctrlNode, context->tok(TK::KwMatch), "ast.match.keyword"),
                -1,
                "match"),
            semanticPart(
                camel::source::SemanticRole::BranchCondition,
                nodeOrigin(subjectNode),
                -1,
                subjectText),
        };
        for (size_t i = 0; i < casesNode->size(); ++i) {
            auto caseOrigin = nodeOrigin(casesNode->at(i));
            parts.push_back(semanticPart(
                camel::source::SemanticRole::BranchTarget,
                caseOrigin,
                static_cast<int32_t>(i),
                "case"));
        }
        registerAstSemanticBundle(ctrlNode, std::move(parts));
    } break;

    default:
        // Every kind `visitExpr` sends here has a case above. `try`/`catch`/`finally` are not
        // part of the language (design principles 3.6) and are not tokens, so the
        // parser never builds a node for them.
        throw std::runtime_error("Invalid control expression");
    }
    LEAVE("CtrlExpr");
    return ctrlNode;
}

/*
assignStmt
    : logicalOrExpr (
        ('=' | ':=' | '+=' | '-=' | '*=' | '/=' | '%=' | '^=' | '@=' | '&=' | '|=')
        logicalOrExpr
    )
    ;
`:=` is the one-line reference write (statements 3.2): it is not lowered as an assignment.
The block builder rewrites it into an edit block over the path's root, with one assignment of the
draft, and wraps the block's value so the write has no value and a failed write is a fault.
*/
Value Builder::visitAssignExpr(cst::AssignExpr context) {
    ENTER("AssignExpr");
    node_ptr_t lhsNode = any2node(visitExpr(context->expr(0)));
    if (context->exprs().size() == 2 && context->child(1)->text() == ":=") {
        node_ptr_t rhsNode = any2node(visitExpr(context->expr(1)));
        Value written      = visitReferenceWrite(context, lhsNode, rhsNode);
        LEAVE("AssignExpr");
        return written;
    }
    for (size_t i = 1; i < context->exprs().size(); i++) {
        BinaryDataOp op;
        string strOp = context->child(i * 2 - 1)->text();
        if (strOp == "=") {
            op = BinaryDataOp::Assign;
        } else if (strOp == "+=") {
            op = BinaryDataOp::AssignAdd;
        } else if (strOp == "-=") {
            op = BinaryDataOp::AssignSub;
        } else if (strOp == "*=") {
            op = BinaryDataOp::AssignMul;
        } else if (strOp == "/=") {
            op = BinaryDataOp::AssignDiv;
        } else if (strOp == "%=") {
            op = BinaryDataOp::AssignMod;
        } else if (strOp == "^=") {
            op = BinaryDataOp::AssignExp;
        } else if (strOp == "@=") {
            op = BinaryDataOp::AssignMat;
        } else if (strOp == "&=") {
            op = BinaryDataOp::AssignAnd;
        } else if (strOp == "|=") {
            op = BinaryDataOp::AssignOr;
        } else {
            throw std::runtime_error("Invalid assignment operator: " + strOp);
        }
        node_ptr_t rhsNode      = any2node(visitExpr(context->expr(i)));
        node_ptr_t dataExprNode = createNodeAs<BinaryExprLoad>(op);
        setNodeTokenRangeByContext(dataExprNode, context->expr(i));
        *dataExprNode << lhsNode << rhsNode;
        registerAstSemanticBundle(
            dataExprNode,
            {
                semanticPart(
                    camel::source::SemanticRole::Operator,
                    deriveAstAnchorOrigin(
                        dataExprNode,
                        tokenOf(context->child(i * 2 - 1)),
                        "ast.assign.operator"),
                    -1,
                    strOp),
                semanticPart(camel::source::SemanticRole::Argument, nodeOrigin(lhsNode), 0, "lhs"),
                semanticPart(camel::source::SemanticRole::Argument, nodeOrigin(rhsNode), 1, "rhs"),
            });
        lhsNode = dataExprNode;
    }
    LEAVE("AssignExpr");
    return lhsNode;
}

/*
The `:=` statement (statements 3.2): `r := v` is `edit d from r { d = v }`, and `r.f := v` is
`edit d from r { d.f = v }`. The source is the path's root expression, evaluated once; the target
path starts at a fresh draft name; the block's value is taken out so the assignment is a statement
with no value, and a failure of the write becomes a fault like `x!`.
*/
Value Builder::visitReferenceWrite(
    cst::AssignExpr context, node_ptr_t lhsNode, node_ptr_t rhsNode) {
    ENTER("ReferenceWrite");
    ensureGraphImport(context);
    auto pathRoot = [](node_ptr_t node) {
        while (node != nullptr) {
            const AST::Load *load = node->load().get();
            if (const auto *access = dynamic_cast<const ReservedExprLoad *>(load);
                access != nullptr && access->op() == ReservedDataOp::Access) {
                if (node->size() == 0) {
                    break;
                }
                node = node->at(0);
                continue;
            }
            if (const auto *index = dynamic_cast<const BinaryExprLoad *>(load);
                index != nullptr && index->op() == BinaryDataOp::Index) {
                if (node->size() == 0) {
                    break;
                }
                node = node->at(0);
                continue;
            }
            break;
        }
        return node;
    };

    const std::string draftName = "$ref" + std::to_string(nextReferenceWrite_++);
    const Reference draftRef(draftName);
    node_ptr_t sourceRoot = pathRoot(lhsNode);
    node_ptr_t sourceNode = sourceRoot->clone();
    node_ptr_t targetNode = nullptr;
    if (sourceRoot == lhsNode) {
        targetNode = createNodeAs<RefDataLoad>(draftRef);
        setNodeTokenRangeByContext(targetNode, context);
    } else {
        targetNode            = lhsNode->clone();
        node_ptr_t targetRoot = pathRoot(targetNode);
        node_ptr_t newRoot    = createNodeAs<RefDataLoad>(draftRef);
        setNodeTokenRangeByContext(newRoot, context);
        targetRoot->load() = newRoot->load();
    }

    node_ptr_t assign = createNodeAs<BinaryExprLoad>(BinaryDataOp::Assign);
    setNodeTokenRangeByContext(assign, context);
    *assign << targetNode << rhsNode;
    registerAstSemanticBundle(
        assign,
        {
            semanticPart(
                camel::source::SemanticRole::Operator,
                deriveAstAnchorOrigin(assign, tokenOf(context->child(1)), "ast.refassign.operator"),
                -1,
                ":="),
            semanticPart(camel::source::SemanticRole::Argument, nodeOrigin(targetNode), 0, "lhs"),
            semanticPart(camel::source::SemanticRole::Argument, nodeOrigin(rhsNode), 1, "rhs"),
        });
    node_ptr_t written = createNodeAs<ExprStmtLoad>();
    setNodeTokenRangeByContext(written, context);
    *written << assign;

    node_ptr_t body = createNodeAs<StmtBlockLoad>();
    setNodeTokenRangeByContext(body, context);
    node_ptr_t bodyStmts = createNodeAs<RepeatedLoad>("Stmt");
    setNodeTokenRangeByContext(bodyStmts, context);
    *bodyStmts << written;
    *body << bodyStmts;

    node_ptr_t node = createNodeAs<BlockHeadLoad>(DataType::EditExpr, draftRef);
    setNodeTokenRangeByContext(node, context);
    node->loadAs<BlockHeadLoad>()->markReferenceWrite();
    *node << sourceNode << body;

    // The execution block has the same shape as a written edit block: the statement itself among
    // the block's statements, then the hand-over of the draft name. The statement stays in the
    // block's own statement list so its effects are ordered before the commit; a block of its own
    // would end its sync chain before the commit and let the commit run beside a failing write.
    node_ptr_t execStmts = createNodeAs<RepeatedLoad>("Stmt");
    setNodeTokenRangeByContext(execStmts, context);
    *execStmts << written->clone();
    node_ptr_t handOver = createNodeAs<RefDataLoad>(draftRef);
    setNodeTokenRangeByContext(handOver, context);
    node_ptr_t handOverStmt = createNodeAs<ExprStmtLoad>();
    setNodeTokenRangeByContext(handOverStmt, context);
    *handOverStmt << handOver;
    *execStmts << handOverStmt;
    node_ptr_t exec = createNodeAs<StmtBlockLoad>();
    setNodeTokenRangeByContext(exec, context);
    *exec << execStmts;
    *node << exec;

    node_ptr_t unwrap = createNodeAs<ReservedExprLoad>(ReservedDataOp::Unwrap);
    setNodeTokenRangeByContext(unwrap, context);
    *unwrap << node;
    registerAstSemanticBundle(
        unwrap,
        {
            semanticPart(
                camel::source::SemanticRole::Operator,
                deriveAstAnchorOrigin(unwrap, tokenOf(context->child(1)), "ast.refassign.unwrap"),
                -1,
                ":="),
            semanticPart(camel::source::SemanticRole::Receiver, nodeOrigin(node), -1, "value"),
        });
    LEAVE("ReferenceWrite");
    return unwrap;
}

/*
logicalOrExpr
    : logicalAndExpr ('||' logicalAndExpr)*
    ;
*/
Value Builder::visitLogicalOrExpr(cst::LogicalOrExpr context) {
    ENTER("LogicalOrExpr");
    node_ptr_t lhsNode = any2node(visitExpr(context->expr(0)));
    for (size_t i = 1; i < context->exprs().size(); ++i) {
        node_ptr_t rhsNode      = any2node(visitExpr(context->expr(i)));
        node_ptr_t dataExprNode = createNodeAs<BinaryExprLoad>(BinaryDataOp::LogicalOr);
        setNodeTokenRangeByContext(dataExprNode, context->expr(i));
        *dataExprNode << lhsNode << rhsNode;
        registerAstSemanticBundle(
            dataExprNode,
            {
                semanticPart(
                    camel::source::SemanticRole::Operator,
                    deriveAstAnchorOrigin(
                        dataExprNode,
                        tokenOf(context->child(i * 2 - 1)),
                        "ast.logic.or"),
                    -1,
                    "||"),
                semanticPart(camel::source::SemanticRole::Argument, nodeOrigin(lhsNode), 0, "lhs"),
                semanticPart(camel::source::SemanticRole::Argument, nodeOrigin(rhsNode), 1, "rhs"),
            });
        lhsNode = dataExprNode;
    }
    LEAVE("LogicalOrExpr");
    return lhsNode;
}

/*
orExpr  : andExpr ('|' andExpr)* ;
andExpr : equalityExpr ('&' equalityExpr)* ;
Ordinary binary operators that evaluate both sides: BinaryDataOp::Or and And. `||` and `&&`
are LogicalOr and LogicalAnd, which a later stage turns into branches.
*/
Value Builder::visitEagerLogicExpr(syn::Node context) {
    const bool isOr    = context.is(NK::OrExpr);
    node_ptr_t lhsNode = any2node(visitExpr(context->expr(0)));
    const size_t count = context->exprs().size();
    for (size_t i = 1; i < count; ++i) {
        node_ptr_t rhsNode = any2node(visitExpr(context->expr(i)));
        node_ptr_t dataExprNode =
            createNodeAs<BinaryExprLoad>(isOr ? BinaryDataOp::Or : BinaryDataOp::And);
        setNodeTokenRangeByContext(dataExprNode, context->expr(i));
        *dataExprNode << lhsNode << rhsNode;
        registerAstSemanticBundle(
            dataExprNode,
            {
                semanticPart(
                    camel::source::SemanticRole::Operator,
                    deriveAstAnchorOrigin(
                        dataExprNode,
                        tokenOf(context->child(i * 2 - 1)),
                        isOr ? "ast.or" : "ast.and"),
                    -1,
                    isOr ? "|" : "&"),
                semanticPart(camel::source::SemanticRole::Argument, nodeOrigin(lhsNode), 0, "lhs"),
                semanticPart(camel::source::SemanticRole::Argument, nodeOrigin(rhsNode), 1, "rhs"),
            });
        lhsNode = dataExprNode;
    }
    return lhsNode;
}

/*
logicalAndExpr
    : orExpr ('&&' orExpr)*
    ;
*/
Value Builder::visitLogicalAndExpr(cst::LogicalAndExpr context) {
    ENTER("LogicalAndExpr");
    node_ptr_t lhsNode = any2node(visitExpr(context->expr(0)));
    for (size_t i = 1; i < context->exprs().size(); ++i) {
        node_ptr_t rhsNode      = any2node(visitExpr(context->expr(i)));
        node_ptr_t dataExprNode = createNodeAs<BinaryExprLoad>(BinaryDataOp::LogicalAnd);
        setNodeTokenRangeByContext(dataExprNode, context->expr(i));
        *dataExprNode << lhsNode << rhsNode;
        registerAstSemanticBundle(
            dataExprNode,
            {
                semanticPart(
                    camel::source::SemanticRole::Operator,
                    deriveAstAnchorOrigin(
                        dataExprNode,
                        tokenOf(context->child(i * 2 - 1)),
                        "ast.logic.and"),
                    -1,
                    "&&"),
                semanticPart(camel::source::SemanticRole::Argument, nodeOrigin(lhsNode), 0, "lhs"),
                semanticPart(camel::source::SemanticRole::Argument, nodeOrigin(rhsNode), 1, "rhs"),
            });
        lhsNode = dataExprNode;
    }
    LEAVE("LogicalAndExpr");
    return lhsNode;
}

/*
equalityExpr
    : relationalExpr (('===' | '!==' | '==' | '!=') relationalExpr)*
    ;
*/
Value Builder::visitEqualityExpr(cst::EqualityExpr context) {
    ENTER("EqualityExpr");
    node_ptr_t lhsNode =
        any2node(visitExpr(context->expr(0))); // get the left hand side of the equality expr
    for (size_t i = 1; i < context->exprs().size(); ++i) {
        BinaryDataOp op;
        string strOp = context->child(i * 2 - 1)->text();
        if (strOp == "===") {
            op = BinaryDataOp::StrictEq;
        } else if (strOp == "!==") {
            op = BinaryDataOp::StrictNeq;
        } else if (strOp == "==") {
            op = BinaryDataOp::Eq;
        } else if (strOp == "!=") {
            op = BinaryDataOp::Neq;
        } else {
            throw std::runtime_error("Invalid equality operator: " + strOp);
        }
        node_ptr_t rhsNode      = any2node(visitExpr(context->expr(i)));
        node_ptr_t dataExprNode = createNodeAs<BinaryExprLoad>(op);
        setNodeTokenRangeByContext(dataExprNode, context->expr(i));
        *dataExprNode << lhsNode << rhsNode;
        registerAstSemanticBundle(
            dataExprNode,
            {
                semanticPart(
                    camel::source::SemanticRole::Operator,
                    deriveAstAnchorOrigin(
                        dataExprNode,
                        tokenOf(context->child(i * 2 - 1)),
                        "ast.equality.operator"),
                    -1,
                    strOp),
                semanticPart(camel::source::SemanticRole::Argument, nodeOrigin(lhsNode), 0, "lhs"),
                semanticPart(camel::source::SemanticRole::Argument, nodeOrigin(rhsNode), 1, "rhs"),
            });
        lhsNode = dataExprNode;
    }
    LEAVE("EqualityExpr");
    return lhsNode;
}

/*
relationalExpr
    : additiveExpr (('<' | '>' | '<=' | '>=') additiveExpr)*
    ;
*/
Value Builder::visitRelationalExpr(cst::RelationalExpr context) {
    ENTER("RelationalExpr");
    node_ptr_t lhsNode = any2node(visitExpr(context->expr(0)));
    for (size_t i = 1; i < context->exprs().size(); ++i) {
        BinaryDataOp op;
        string strOp = context->child(i * 2 - 1)->text();
        if (strOp == "<") {
            op = BinaryDataOp::Less;
        } else if (strOp == ">") {
            op = BinaryDataOp::Greater;
        } else if (strOp == "<=") {
            op = BinaryDataOp::LessEq;
        } else if (strOp == ">=") {
            op = BinaryDataOp::GreaterEq;
        } else {
            throw std::runtime_error("Invalid relational operator: " + strOp);
        }
        if (strOp == ">" && context->exprs().size() > 2) {
            // `f<a, 0>` at the end of a line, followed by a line that goes on to contain a
            // `<...>` of its own (`'total = {}'->format<total>->println`): the first `>` is
            // read as a comparison between `0` and the next line, that line's `<` as another,
            // and its `>` closes the arguments. The errors that follow (an undefined
            // operator, a name used before its declaration) do not point there. A chain of
            // comparisons (`a > b < c`) is never what a program means, so a `>` in one that
            // ends its line is reported.
            syn::TokenRef opToken   = tokenOf(context->child(i * 2 - 1));
            syn::TokenRef nextToken = context->expr(i)->firstToken();
            if (opToken && nextToken && nextToken->line() > opToken->line()) {
                diags_->of(SyntaxDiag::ComparisonAcrossLines)
                    .at(rangeOf(opToken))
                    .commit(quoteForDiagnostic(nextToken->text()));
            }
        }
        node_ptr_t rhsNode      = any2node(visitExpr(context->expr(i)));
        node_ptr_t dataExprNode = createNodeAs<BinaryExprLoad>(op);
        setNodeTokenRangeByContext(dataExprNode, context->expr(i));
        *dataExprNode << lhsNode << rhsNode;
        registerAstSemanticBundle(
            dataExprNode,
            {
                semanticPart(
                    camel::source::SemanticRole::Operator,
                    deriveAstAnchorOrigin(
                        dataExprNode,
                        tokenOf(context->child(i * 2 - 1)),
                        "ast.relational.operator"),
                    -1,
                    strOp),
                semanticPart(camel::source::SemanticRole::Argument, nodeOrigin(lhsNode), 0, "lhs"),
                semanticPart(camel::source::SemanticRole::Argument, nodeOrigin(rhsNode), 1, "rhs"),
            });
        lhsNode = dataExprNode;
    }
    LEAVE("RelationalExpr");
    return lhsNode;
}

/*
additiveExpr
    : multiplicativeExpr (('+' | '-') multiplicativeExpr)*
    ;
*/
Value Builder::visitAdditiveExpr(cst::AdditiveExpr context) {
    ENTER("AdditiveExpr");
    node_ptr_t lhsNode = any2node(visitExpr(context->expr(0)));
    for (size_t i = 1; i < context->exprs().size(); i++) {
        BinaryDataOp op;
        string strOp = context->child(i * 2 - 1)->text();
        if (strOp == "+") {
            op = BinaryDataOp::Add;
        } else if (strOp == "-") {
            op = BinaryDataOp::Sub;
        } else {
            throw std::runtime_error("Invalid additive operator: " + strOp);
        }
        node_ptr_t rhsNode      = any2node(visitExpr(context->expr(i)));
        node_ptr_t dataExprNode = createNodeAs<BinaryExprLoad>(op);
        setNodeTokenRangeByContext(dataExprNode, context->expr(i));
        *dataExprNode << lhsNode << rhsNode;
        registerAstSemanticBundle(
            dataExprNode,
            {
                semanticPart(
                    camel::source::SemanticRole::Operator,
                    deriveAstAnchorOrigin(
                        dataExprNode,
                        tokenOf(context->child(i * 2 - 1)),
                        "ast.additive.operator"),
                    -1,
                    strOp),
                semanticPart(camel::source::SemanticRole::Argument, nodeOrigin(lhsNode), 0, "lhs"),
                semanticPart(camel::source::SemanticRole::Argument, nodeOrigin(rhsNode), 1, "rhs"),
            });
        lhsNode = dataExprNode;
    }
    LEAVE("AdditiveExpr");
    return lhsNode;
}

/*
multiplicativeExpr
    : nullableExpr (('*' | '/' | '^' | '@' | '%') nullableExpr)*
    ;
*/
Value Builder::visitMultiplicativeExpr(cst::MultiplicativeExpr context) {
    ENTER("MultiplicativeExpr");
    BinaryDataOp op;
    node_ptr_t lhsNode = any2node(visitExpr(context->expr(0)));
    for (size_t i = 1; i < context->exprs().size(); i++) {
        string strOp = context->child(i * 2 - 1)->text();
        if (strOp == "*") {
            op = BinaryDataOp::Mul;
        } else if (strOp == "/") {
            op = BinaryDataOp::Div;
        } else if (strOp == "^") {
            op = BinaryDataOp::Pow;
        } else if (strOp == "@") {
            op = BinaryDataOp::Mat;
        } else if (strOp == "%") {
            op = BinaryDataOp::Mod;
        } else {
            throw std::runtime_error("Invalid multiplicative operator: " + strOp);
        }
        node_ptr_t rhsNode      = any2node(visitExpr(context->expr(i)));
        node_ptr_t dataExprNode = createNodeAs<BinaryExprLoad>(op);
        setNodeTokenRangeByContext(dataExprNode, context->expr(i));
        *dataExprNode << lhsNode << rhsNode;
        registerAstSemanticBundle(
            dataExprNode,
            {
                semanticPart(
                    camel::source::SemanticRole::Operator,
                    deriveAstAnchorOrigin(
                        dataExprNode,
                        tokenOf(context->child(i * 2 - 1)),
                        "ast.multiplicative.operator"),
                    -1,
                    strOp),
                semanticPart(camel::source::SemanticRole::Argument, nodeOrigin(lhsNode), 0, "lhs"),
                semanticPart(camel::source::SemanticRole::Argument, nodeOrigin(rhsNode), 1, "rhs"),
            });
        lhsNode = dataExprNode;
    }
    LEAVE("MultiplicativeExpr");
    return lhsNode;
}

/*
nullableExpr
    : unaryExpr (('??' | '!!') dataExpr)?
    ;
*/
Value Builder::visitNullableExpr(cst::NullableExpr context) {
    ENTER("NullableExpr");
    node_ptr_t res = any2node(visitExpr(context->expr()));

    if (context->childCount() > 1) {
        string strOp = context->child(1)->text();
        ReservedDataOp op;
        if (strOp == "??") {
            op = ReservedDataOp::NullThen;
        } else if (strOp == "!!") {
            op = ReservedDataOp::ErrorThen;
        } else {
            throw std::runtime_error("Invalid nullable operator: " + strOp);
        }
        // `a ?? b` / `a !! b`: a branch on the tag of `a` (design principles 3.6).
        if (context->expr(1)) {
            node_ptr_t dataExprNode = createNodeAs<ReservedExprLoad>(op);
            // Located at the operator: that is where its diagnostics point.
            syn::TokenRef opToken = tokenOf(context->child(1));
            setNodeTokenRange(dataExprNode, opToken->index(), opToken->index() + 1);
            setNodeOriginByOffsets(
                dataExprNode,
                static_cast<size_t>(opToken->begin()),
                static_cast<size_t>(opToken->end()));
            node_ptr_t rhsNode = any2node(visitExpr(context->expr(1)));
            *dataExprNode << res << rhsNode;
            registerAstSemanticBundle(
                dataExprNode,
                {
                    semanticPart(
                        camel::source::SemanticRole::Operator,
                        deriveAstAnchorOrigin(
                            dataExprNode,
                            tokenOf(context->child(1)),
                            "ast.nullable.operator"),
                        -1,
                        strOp),
                    semanticPart(camel::source::SemanticRole::Receiver, nodeOrigin(res), -1, "lhs"),
                    semanticPart(
                        camel::source::SemanticRole::Argument,
                        nodeOrigin(rhsNode),
                        0,
                        "rhs"),
                });
            res = dataExprNode;
        }
    }

    LEAVE("NullableExpr");
    return res;
}

/*
unaryExpr
    : linkExpr (AS typeExpr)?
    | ('!' | '-' | '~') linkExpr
    ;
*/
Value Builder::visitUnaryExpr(syn::Node context) {
    ENTER("UnaryExpr");
    node_ptr_t res = nullptr;

    switch (context.is(NK::CastExpr) ? 1 : 2) {
    case 1: {
        {
            if (!context->tok(TK::KwAs)) {
                throw std::runtime_error("Invalid unary operator: " + context->child(0)->text());
            }
            node_ptr_t dataNode = any2node(visitExpr(context->expr()));
            node_ptr_t typeNode = any2node(visitType(context->type()));
            res                 = createNodeAs<ReservedExprLoad>(ReservedDataOp::As);
            setNodeTokenRangeByContext(res, context);
            *res << dataNode << typeNode;
            registerAstSemanticBundle(
                res,
                {
                    semanticPart(
                        camel::source::SemanticRole::Operator,
                        deriveAstAnchorOrigin(res, context->tok(TK::KwAs), "ast.unary.keyword"),
                        -1,
                        "as"),
                    semanticPart(
                        camel::source::SemanticRole::Receiver,
                        nodeOrigin(dataNode),
                        -1,
                        "value"),
                    semanticPart(
                        camel::source::SemanticRole::ReturnType,
                        nodeOrigin(typeNode),
                        -1,
                        "type"),
                });
        }
        break;
    }
    case 2: {
        UnaryDataOp op;
        string strOp = context->child(0)->text();
        if (strOp == "!") {
            op = UnaryDataOp::Not;
        } else if (strOp == "-") {
            op = UnaryDataOp::Neg;
        } else if (strOp == "~") {
            op = UnaryDataOp::Inv;
        } else {
            throw std::runtime_error("Invalid unary operator: " + strOp);
        }
        if (op == UnaryDataOp::Neg && context->expr().is(NK::Literal)) {
            // A minus applied directly to a number is the negative number: the literal -2, the
            // smallest integer -9223372036854775808 (whose digits alone do not fit), a typed
            // `let b: i32 = -2147483648`. Only the minus right before the literal: `-2 ^ 2`
            // negates the power and `-(2)` the parenthesis.
            const auto literal   = cst::Literal(context->expr());
            const bool integer   = static_cast<bool>(literal->tok(TK::Integer));
            const bool imaginary = static_cast<bool>(literal->tok(TK::Imaginary));
            if ((integer || literal->tok(TK::Real) || imaginary) && literal->childCount() == 1) {
                res = createNodeAs<LiteralLoad>(Literal(
                    imaginary ? LiteralType::Imaginary
                              : (integer ? LiteralType::Integer : LiteralType::Real),
                    "-" + literal->text()));
                setNodeTokenRangeByContext(res, context);
                break;
            }
        }
        node_ptr_t dataNode = any2node(visitExpr(context->expr()));
        res                 = createNodeAs<UnaryExprLoad>(op);
        setNodeTokenRangeByContext(res, context);
        *res << dataNode;
        registerAstSemanticBundle(
            res,
            {
                semanticPart(
                    camel::source::SemanticRole::Operator,
                    deriveAstAnchorOrigin(res, tokenOf(context->child(0)), "ast.unary.operator"),
                    -1,
                    strOp),
                semanticPart(
                    camel::source::SemanticRole::Argument,
                    nodeOrigin(dataNode),
                    0,
                    "operand"),
            });
        break;
    }
    default:
        throw std::runtime_error("Invalid alternative in UnaryExpr");
    }

    LEAVE("UnaryExpr");
    return res;
}

/*
linkExpr
    : annoExpr ('->' annoExpr)*
    ;
*/
Value Builder::visitLinkExpr(cst::LinkExpr context) {
    ENTER("LinkExpr");
    node_ptr_t lhsNode = any2node(visitExpr(context->expr(0)));
    for (size_t i = 1; i < context->exprs().size(); i++) {
        string strOp        = context->child(i * 2 - 1)->text();
        node_ptr_t rhsNode  = any2node(visitExpr(context->expr(i)));
        node_ptr_t linkNode = createNodeAs<ReservedExprLoad>(ReservedDataOp::Call);
        setNodeTokenRangeByContext(linkNode, context);
        linkNode->loadAs<ReservedExprLoad>()->setPipe(true);
        // What the arrow hands on is the receiver of the call, wherever the call is written.
        node_ptr_t dataList      = nullptr;
        node_ptr_t calleeNode    = rhsNode;
        node_ptr_t namedDataList = nullptr;
        if (rhsNode->type() == LoadType::Data &&
            rhsNode->loadAs<DataLoad>()->dataType() == DataType::ReservedExpr &&
            rhsNode->loadAs<ReservedExprLoad>()->op() == ReservedDataOp::Call) {
            // `x->f(a, b)` is `f(x, a, b)` (design principles 6.4): the receiver is the first
            // ordinary argument of the call written on the right, not the value its result is
            // applied to. The call keeps its callee and its named arguments.
            calleeNode    = rhsNode->at(0);
            namedDataList = rhsNode->at(2);
            // The merged call stands for the one on the right: a positional argument written
            // after a name there is still the same refusal.
            linkNode->loadAs<ReservedExprLoad>()->setPositionalAfterNamed(
                rhsNode->loadAs<ReservedExprLoad>()->positionalAfterNamed());
            calleeNode->setParent(nullptr);
            namedDataList->setParent(nullptr);
            dataList = createNodeAs<RepeatedLoad>("Data");
            setNodeTokenRangeBetween(dataList, context->expr(i - 1), context->expr(i));
            *dataList << lhsNode;
            // The written arguments move from the call on the right into the merged list; a
            // node is in one place, so they are detached from it first.
            node_ptr_t written = rhsNode->at(1);
            for (const auto &argument : *written) {
                argument->setParent(nullptr);
                *dataList << argument;
            }
        } else {
            dataList = createNodeAs<RepeatedLoad>("Data");
            setNodeTokenRangeByContext(dataList, context->expr(i));
            namedDataList = createNodeAs<RepeatedLoad>("NamedData");
            setNodeTokenRangeByContext(namedDataList, context->expr(i));
            *dataList << lhsNode;
        }
        *linkNode << calleeNode << dataList << namedDataList;
        std::vector<camel::source::SemanticPart> parts = {
            semanticPart(
                camel::source::SemanticRole::Operator,
                deriveAstAnchorOrigin(
                    linkNode,
                    tokenOf(context->child(i * 2 - 1)),
                    "ast.link.operator"),
                -1,
                strOp),
            semanticPart(camel::source::SemanticRole::Callee, nodeOrigin(calleeNode), -1, "callee"),
            semanticPart(
                camel::source::SemanticRole::Receiver,
                nodeOrigin(lhsNode),
                -1,
                "receiver"),
            semanticPart(camel::source::SemanticRole::ArgList, nodeOrigin(dataList), -1, "args"),
        };
        // The receiver is argument 0; the arguments written after the arrow follow it.
        int32_t slot = 0;
        for (const auto &argument : *dataList) {
            const char *label = slot == 0 ? "receiver" : "arg";
            parts.push_back(semanticPart(
                camel::source::SemanticRole::Argument,
                nodeOrigin(argument),
                slot++,
                label));
        }
        registerAstSemanticBundle(linkNode, std::move(parts));
        lhsNode = linkNode;
    }
    LEAVE("LinkExpr");
    return lhsNode;
}

/*
rangeExpr
    : '..' additiveExpr?
    | additiveExpr (('..' | '<>') additiveExpr?)*
    ;
`..` is the interval and `<>` the composition (design principles 6.2). The two are different node
kinds below, so the readings are decided by the token rather than left to the types of the
operands: an interval and a composition are not one construct in the tree. An interval's end may be
left out (`a..`, `..b`, `..`): the value's two ends are the `int?` fields of its record, so the
operand a separator has not got is the `null` literal, written at that separator. A composition has
both of its operands, so the same rule never leaves one out there.
*/
Value Builder::visitRangeExpr(cst::RangeExpr context) {
    ENTER("RangeExpr");
    // The operators are the node's token children, in the order the program wrote them, and the
    // operands are its expression children: the ends one operator joins are the operands on
    // either side of it.
    std::vector<syn::Child> operators;
    for (size_t i = 0; i < context->childCount(); i++) {
        if (context->child(i).isToken()) {
            operators.push_back(context->child(i));
        }
    }
    const auto isSeparator = [](const syn::Child &child) {
        return child.isToken() &&
               (child.token()->kind() == TK::DotDot || child.token()->kind() == TK::LtGt);
    };
    std::vector<node_ptr_t> operands;
    const size_t childCount = context->childCount();
    const bool openStart    = childCount > 0 && isSeparator(context->child(0));
    const bool openEnd      = childCount > 0 && isSeparator(context->child(childCount - 1));
    if (openStart) {
        operands.push_back(openEndOf(context->child(0)));
    }
    for (const auto &operand : context->exprs()) {
        operands.push_back(any2node(visitExpr(operand)));
    }
    if (openEnd) {
        operands.push_back(openEndOf(context->child(childCount - 1)));
    }
    if (operands.empty()) {
        // A tree with errors: the operator was reported with nothing to join, and there is no
        // value here to build.
        LEAVE("RangeExpr");
        return any2node(node_ptr_t{});
    }
    node_ptr_t lhsNode = operands.front();
    for (size_t i = 1; i < operands.size() && (i - 1) < operators.size(); i++) {
        string strOp        = operators[i - 1].text();
        const bool compose  = strOp == "<>";
        node_ptr_t dataNode = createNodeAs<ReservedExprLoad>(
            compose ? ReservedDataOp::Compose : ReservedDataOp::Comp);
        setNodeTokenRangeByContext(dataNode, context);
        node_ptr_t rhsNode = operands[i];
        *dataNode << lhsNode << rhsNode;
        registerAstSemanticBundle(
            dataNode,
            {
                semanticPart(
                    camel::source::SemanticRole::Operator,
                    deriveAstAnchorOrigin(dataNode, tokenOf(operators[i - 1]), "ast.comp.operator"),
                    -1,
                    strOp),
                semanticPart(camel::source::SemanticRole::Argument, nodeOrigin(lhsNode), 0, "lhs"),
                semanticPart(camel::source::SemanticRole::Argument, nodeOrigin(rhsNode), 1, "rhs"),
            });
        lhsNode = dataNode;
    }
    LEAVE("RangeExpr");
    return lhsNode;
}

/*
annoExpr
    : accessExpr (({isAdjacent()}? (indices | parentArgues | angledValues | '!')) | memberAccess)*
    ;
*/
Value Builder::visitAnnoExpr(cst::AnnoExpr context) {
    ENTER("AnnoExpr");
    // `node_of(c)` in a rule's condition :
    // "条件函数按 `const` 形参追加隐藏的节点形参，构建期把 `node_of(c)` 换成它；不引入新类型"
    // and "名字是 `node_of(c)`，只接受该规则（或 `fact` 的 `case`）自己的形参名". The call is
    // read here, before the callee is built, and becomes the hidden node parameter the rule
    // declaration appended for that `const` parameter. A name that is not a `const` parameter of
    // this rule is refused here, by name, and `node_of` written where no such parameter exists is
    // refused too, because the map is empty outside a rule condition.
    if (context->expr().is(NK::RefData) && context->expr().text() == "node_of") {
        // The argument is read from the tree, not built: `node_of(c)` is not a call of a
        // function, and building `c` would put a node in the tree that nothing reads. It is one
        // written name and nothing else: `node_of` names a parameter, so anything else (a call,
        // an arithmetic expression) has no parameter to name and is refused below, by name.
        std::string argument;
        if (const cst::ParentArgues argues = context->get<cst::ParentArgues>()) {
            if (const cst::ArgumentList args = argues->get<cst::ArgumentList>()) {
                if (const cst::IndexValues values = args->get<cst::IndexValues>()) {
                    const auto exprs = values->exprs();
                    if (exprs.size() == 1 && exprs[0].kind() == NK::RefData) {
                        argument = std::string(exprs[0].text());
                    }
                }
            }
        }
        const bool writtenArgument = !argument.empty();
        const auto found =
            writtenArgument ? ruleWhenNodeParams_.find(argument) : ruleWhenNodeParams_.end();
        if (writtenArgument && found != ruleWhenNodeParams_.end()) {
            node_ptr_t nodeRef = createNodeAs<RefDataLoad>(Reference(found->second));
            setNodeTokenRangeByContext(nodeRef, context);
            LEAVE("AnnoExpr");
            return nodeRef;
        }
        diags_->of(SemanticDiag::NodeOfNotAParameter)
            .at(rangeOf(context->firstToken(), context->lastToken()))
            .commit(argument, ruleWhenName_);
        // The diagnostic is the report; the condition still needs a value, and `false` says
        // "this rule does not apply here", which is what a name that holds no node means.
        node_ptr_t noNode = createNodeAs<LiteralLoad>(Literal(LiteralType::Boolean, "false"));
        setNodeTokenRangeByContext(noNode, context);
        LEAVE("AnnoExpr");
        return noNode;
    }
    // As the callee of a call (`e(args)`, `e { ... }`) a body variable is the function value the
    // side or arm received, not a placement of it: the call keeps the name as the value it reads.
    const bool called    = context->get<cst::ParentArgues>() || context->get<cst::StructData>();
    const bool wasCallee = bodyVarAsCallee_;
    bodyVarAsCallee_     = wasCallee || called;
    node_ptr_t lhsNode = any2node(visitExpr(context->expr()));
    bodyVarAsCallee_     = wasCallee;
    for (size_t i = 1; i < context->childCount(); i++) {
        auto child = context->child(i);
        if (child.isNode()) {
            node_ptr_t exprNode = nullptr;
            if (child.node().is(NK::Indices)) {
                exprNode = createNodeAs<BinaryExprLoad>(BinaryDataOp::Index);
                setNodeTokenRangeByContext(exprNode, cst::Indices(child.node()));
                node_ptr_t rhsNode = any2node(visitIndices(cst::Indices(child.node())));
                *exprNode << lhsNode << rhsNode;
                registerAstSemanticBundle(
                    exprNode,
                    {
                        // The operator is the bracket: a fault of the index (out of range) is
                        // reported there, as a division by zero is reported at its `/`.
                        semanticPart(
                            camel::source::SemanticRole::Operator,
                            deriveAstAnchorOrigin(
                                exprNode,
                                cst::Indices(child.node())->firstToken(),
                                "ast.index.operator"),
                            -1,
                            "[]"),
                        semanticPart(
                            camel::source::SemanticRole::IndexExpr,
                            nodeOrigin(rhsNode),
                            -1,
                            "indices"),
                        semanticPart(
                            camel::source::SemanticRole::Receiver,
                            nodeOrigin(lhsNode),
                            -1,
                            "target"),
                    });
            } else if (child.node().is(NK::ParentArgues)) {
                exprNode = createNodeAs<ReservedExprLoad>(ReservedDataOp::Call);
                setNodeTokenRangeByContext(exprNode, cst::ParentArgues(child.node()));
                const ArgumentValues values =
                    value_cast<ArgumentValues>(visitParentArgues(cst::ParentArgues(child.node())));
                node_ptr_t dataList      = values.data;
                node_ptr_t namedDataList = values.named;
                if (values.positionalAfterNamed != nullptr) {
                    // `f(a: 1, 2)`: the call refuses it, at the argument out of place
                    // (design principles 6.4).
                    exprNode->loadAs<ReservedExprLoad>()->setPositionalAfterNamed(
                        nodeOrigin(values.positionalAfterNamed));
                }
                *exprNode << lhsNode << dataList << namedDataList;
                std::vector<camel::source::SemanticPart> parts = {
                    semanticPart(
                        camel::source::SemanticRole::Callee,
                        nodeOrigin(lhsNode),
                        -1,
                        "callee"),
                    semanticPart(
                        camel::source::SemanticRole::ArgList,
                        nodeOrigin(dataList),
                        -1,
                        "args"),
                };
                for (size_t argIndex = 0; argIndex < dataList->size(); ++argIndex) {
                    parts.push_back(semanticPart(
                        camel::source::SemanticRole::Argument,
                        nodeOrigin(dataList->at(argIndex)),
                        static_cast<int32_t>(argIndex),
                        "arg"));
                }
                registerAstSemanticBundle(exprNode, std::move(parts));
            } else if (child.node().is(NK::MemberAccess)) {
                auto access = cst::MemberAccess(child.node());
                if (access->child(1).isToken() && access->child(1).text() == "[") {
                    exprNode = makeStaticAccess(
                        lhsNode,
                        access->child(0),
                        access->child(2).node(),
                        access);
                } else {
                    exprNode =
                        makeMemberAccess(lhsNode, access->child(0), access->child(1), access);
                }
            } else if (child.node().is(NK::StructData)) {
                // `Shape::Rect { w: 2 }`: a struct-shape variant is built from a struct literal,
                // which is one argument. The graph builder decides by the shape of the variant
                // whether the literal is its payload or its only field.
                exprNode = createNodeAs<ReservedExprLoad>(ReservedDataOp::Call);
                setNodeTokenRangeByContext(exprNode, cst::StructData(child.node()));
                node_ptr_t dataList = createNodeAs<RepeatedLoad>("Data");
                *dataList << any2node(visitStructData(cst::StructData(child.node())));
                *exprNode << lhsNode << dataList << createNodeAs<RepeatedLoad>("NamedData");
                registerAstSemanticBundle(
                    exprNode,
                    {
                        semanticPart(
                            camel::source::SemanticRole::Callee,
                            nodeOrigin(lhsNode),
                            -1,
                            "callee"),
                        semanticPart(
                            camel::source::SemanticRole::ArgList,
                            nodeOrigin(dataList),
                            -1,
                            "args"),
                        semanticPart(
                            camel::source::SemanticRole::Argument,
                            nodeOrigin(dataList->front()),
                            0,
                            "payload"),
                    });
            } else if (child.node().is(NK::EnumVariantKey)) {
                // `E::[key]`: the variant named by a compile-time key. The path before it names
                // the enum and is kept in the node; the key is child 0, and the graph builder
                // resolves the variant where the value is built.
                ASSERT(
                    lhsNode != nullptr &&
                        std::dynamic_pointer_cast<RefDataLoad>(lhsNode->load()) != nullptr,
                    "A variant key follows a name path");
                const cst::EnumVariantKey key = cst::EnumVariantKey(child.node());
                exprNode                      = createNodeAs<EnumVariantValueLoad>(Reference(
                    std::dynamic_pointer_cast<RefDataLoad>(lhsNode->load())->ref().toString()));
                setNodeTokenRangeBetween(exprNode, context->expr(), key);
                node_ptr_t keyNode = any2node(visitExpr(key->expr()));
                exprNode->loadAs<EnumVariantValueLoad>()->setKey(keyNode);
                *exprNode << keyNode;
                registerAstSemanticBundle(
                    exprNode,
                    {
                        semanticPart(
                            camel::source::SemanticRole::IndexExpr,
                            nodeOrigin(keyNode),
                            -1,
                            "key"),
                    });
            } else if (child.node().is(NK::TypeArguments)) {
                exprNode = createNodeAs<ReservedExprLoad>(ReservedDataOp::Instantiate);
                setNodeTokenRangeByContext(exprNode, cst::TypeArguments(child.node()));
                // Positional (`typeList`) or named (`A = int`): a named argument is a
                // NamedTypeLoad that holds its type.
                node_ptr_t typeArgs;
                if (child.node().get<cst::TypeList>()) {
                    typeArgs = any2node(visitTypeList(child.node().get<cst::TypeList>()));
                } else {
                    typeArgs = createNodeAs<RepeatedLoad>("Type");
                    setNodeTokenRangeByContext(typeArgs, cst::TypeArguments(child.node()));
                    for (const auto named : child.node().all<cst::NamedTypeArgument>()) {
                        node_ptr_t namedNode = createNodeAs<NamedTypeLoad>(
                            Reference(named->tok(TK::Identifier)->text()));
                        setNodeTokenRangeByContext(namedNode, named);
                        *namedNode << any2node(visitType(named->type()));
                        *typeArgs << namedNode;
                    }
                }
                *exprNode << lhsNode << typeArgs;
                registerAstSemanticBundle(
                    exprNode,
                    {
                        semanticPart(
                            camel::source::SemanticRole::Callee,
                            nodeOrigin(lhsNode),
                            -1,
                            "callee"),
                        semanticPart(
                            camel::source::SemanticRole::GenericArgument,
                            nodeOrigin(exprNode->at(1)),
                            -1,
                            "typeArgs"),
                    });
            } else if (child.node().is(NK::AngledValues)) {
                exprNode = createNodeAs<ReservedExprLoad>(ReservedDataOp::Bind);
                setNodeTokenRangeByContext(exprNode, cst::AngledValues(child.node()));
                const ArgumentValues values =
                    value_cast<ArgumentValues>(visitAngledValues(cst::AngledValues(child.node())));
                node_ptr_t dataList      = values.data;
                node_ptr_t namedDataList = values.named;
                *exprNode << lhsNode << dataList << namedDataList;
                std::vector<camel::source::SemanticPart> parts = {
                    semanticPart(
                        camel::source::SemanticRole::Callee,
                        nodeOrigin(lhsNode),
                        -1,
                        "callee"),
                    semanticPart(
                        camel::source::SemanticRole::GenericArgument,
                        nodeOrigin(dataList),
                        -1,
                        "typeArgs"),
                };
                for (size_t argIndex = 0; argIndex < dataList->size(); ++argIndex) {
                    parts.push_back(semanticPart(
                        camel::source::SemanticRole::GenericArgument,
                        nodeOrigin(dataList->at(argIndex)),
                        static_cast<int32_t>(argIndex),
                        "typeArg"));
                }
                registerAstSemanticBundle(exprNode, std::move(parts));
            } else if (child.node().is(NK::BangExpr)) {
                // `xs!`: the value out, and the failure it carries is a fault (design principles
                // 3.6). The mark is the whole node, and it is where a report about the take points.
                exprNode = createNodeAs<ReservedExprLoad>(ReservedDataOp::Unwrap);
                setNodeTokenRangeByContext(exprNode, cst::BangExpr(child.node()));
                *exprNode << lhsNode;
                registerAstSemanticBundle(
                    exprNode,
                    {
                        semanticPart(
                            camel::source::SemanticRole::Operator,
                            deriveAstAnchorOrigin(
                                exprNode,
                                cst::BangExpr(child.node())->firstToken(),
                                "ast.unwrap.operator"),
                            -1,
                            "!"),
                        semanticPart(
                            camel::source::SemanticRole::Receiver,
                            nodeOrigin(lhsNode),
                            -1,
                            "value"),
                    });
            }
            lhsNode = exprNode;
        } else {
            // Every shape of an `annoExpr` is read above, and the parser closes an `annoExpr` only
            // over them: a child of any other shape is a defect here, not a shape to read.
            ASSERT(false, "an annoExpr child of another shape reached the builder");
        }
    }
    LEAVE("AnnoExpr");
    return lhsNode;
}

node_ptr_t
Builder::makeMemberAccess(node_ptr_t lhs, syn::Child dot, syn::Child member, syn::Node range) {
    syn::TokenRef memberToken = tokenOf(member);
    std::string memberText    = member->text();
    size_t memberBegin        = memberToken ? memberToken->begin() : 0;
    size_t memberEnd          = memberToken ? memberToken->end() : 0;
    if (memberToken && memberToken.kind() == TK::Real) {
        // `t.0.1`: the lexer reads `0.1` as one REAL. It stands for two indices, the first
        // applied here and the second to its result.
        const size_t split = memberText.find('.');
        const bool plain   = split != std::string::npos &&
                             memberText.find_first_not_of("0123456789.") == std::string::npos;
        if (!plain) {
            diags_->of(SemanticDiag::InvalidLiteral)
                .at(rangeOf(memberToken))
                .commit("member index", memberText);
        } else {
            node_ptr_t first = createNodeAs<ReservedExprLoad>(ReservedDataOp::Access);
            setNodeTokenRangeByContext(first, range);
            Reference firstRef(memberText.substr(0, split));
            node_ptr_t firstMember = createNodeAs<RefDataLoad>(firstRef);
            setNodeTokenRange(
                firstMember,
                static_cast<size_t>(memberToken->index()),
                static_cast<size_t>(memberToken->index() + 1));
            setNodeOriginByOffsets(
                firstMember,
                memberBegin,
                memberBegin + split,
                "ast.access.member");
            *first << lhs << firstMember;
            registerAstSemanticBundle(
                first,
                {
                    semanticPart(
                        camel::source::SemanticRole::Operator,
                        deriveAstAnchorOrigin(first, tokenOf(dot), "ast.access.dot"),
                        -1,
                        "."),
                    semanticPart(
                        camel::source::SemanticRole::Receiver,
                        nodeOrigin(lhs),
                        -1,
                        "target"),
                    semanticPart(
                        camel::source::SemanticRole::MemberName,
                        nodeOrigin(firstMember),
                        -1,
                        firstRef.ident()),
                });
            lhs         = first;
            memberBegin = memberBegin + split + 1;
            memberText  = memberText.substr(split + 1);
        }
    }
    node_ptr_t dataNode = createNodeAs<ReservedExprLoad>(ReservedDataOp::Access);
    setNodeTokenRangeByContext(dataNode, range);
    Reference ref(memberText);
    node_ptr_t rhsNode = createNodeAs<RefDataLoad>(ref);
    if (memberToken) {
        setNodeTokenRange(
            rhsNode,
            static_cast<size_t>(memberToken->index()),
            static_cast<size_t>(memberToken->index() + 1));
        setNodeOriginByOffsets(rhsNode, memberBegin, memberEnd, "ast.access.member");
    }
    *dataNode << lhs << rhsNode;
    registerAstSemanticBundle(
        dataNode,
        {
            semanticPart(
                camel::source::SemanticRole::Operator,
                deriveAstAnchorOrigin(dataNode, tokenOf(dot), "ast.access.dot"),
                -1,
                "."),
            semanticPart(camel::source::SemanticRole::Receiver, nodeOrigin(lhs), -1, "target"),
            semanticPart(
                camel::source::SemanticRole::MemberName,
                nodeOrigin(rhsNode),
                -1,
                ref.ident()),
        });
    return dataNode;
}

/*
accessExpr
    : primaryData ('.' (IDENTIFIER | INTEGER | REAL | '[' dataExpr ']'))*
    ;
*/
Value Builder::visitAccessExpr(cst::AccessExpr context) {
    ENTER("AccessExpr");
    node_ptr_t lhsNode = any2node(visitExpr(context->expr()));
    size_t i           = 1;
    while (i < context->childCount()) {
        std::string strOp = context->child(i)->text();
        if (strOp != ".") {
            throw std::runtime_error("Invalid access operator: " + strOp);
        }
        if (context->child(i + 1).isToken() && context->child(i + 1).text() == "[") {
            // `.` '[' dataExpr ']': a field or element named by a compile-time key.
            const auto &keyChild = context->child(i + 2);
            lhsNode = makeStaticAccess(lhsNode, context->child(i), keyChild.node(), context);
            i += 4;
            continue;
        }
        lhsNode = makeMemberAccess(lhsNode, context->child(i), context->child(i + 1), context);
        i += 2;
    }
    LEAVE("AccessExpr");
    return lhsNode;
}

node_ptr_t
Builder::makeStaticAccess(node_ptr_t lhs, syn::Child dot, syn::Node key, syn::Node range) {
    node_ptr_t dataNode = createNodeAs<StaticAccessLoad>();
    setNodeTokenRangeByContext(dataNode, range);
    node_ptr_t keyNode = any2node(visitExpr(key));
    *dataNode << lhs << keyNode;
    registerAstSemanticBundle(
        dataNode,
        {
            semanticPart(
                camel::source::SemanticRole::Operator,
                deriveAstAnchorOrigin(dataNode, tokenOf(dot), "ast.access.static"),
                -1,
                ".[]"),
            semanticPart(camel::source::SemanticRole::Receiver, nodeOrigin(lhs), -1, "target"),
            semanticPart(camel::source::SemanticRole::IndexExpr, nodeOrigin(keyNode), -1, "key"),
        });
    return dataNode;
}

/*
pattern
    : identRef ('(' (pattern (',' pattern)*)? ','? ')' | '{' (IDENTIFIER (':' pattern)? ','?)* '}'
      | identDef)?
    | literal
    | '_'
    ;
*/
Value Builder::visitEnumPattern(cst::Pattern context, cst::IdentRef ref) {
    ENTER("EnumPattern");
    const auto structPattern = context->get<cst::EnumStructPattern>();
    node_ptr_t node =
        createNodeAs<EnumPatternLoad>(Reference(ref->text()), static_cast<bool>(structPattern));
    setNodeTokenRangeByContext(node, context);
    auto &pattern = *node->loadAs<EnumPatternLoad>();
    if (const auto key = context->get<cst::EnumVariantKey>()) {
        // A variant named by a compile-time key: the key is the pattern's child 0, and `ref_`
        // is the enum path it names.
        node_ptr_t keyNode = any2node(visitExpr(key->expr()));
        pattern.setKey(keyNode);
        *node << keyNode;
    }
    auto &fields    = pattern.fields();
    const auto bind = [&](cst::Pattern pattern, const std::string &name) {
        std::string binding;
        if (pattern->text() != "_") {
            // A field is a `fieldPattern`: a name or `_`. The parser refuses a nested pattern and
            // a literal where it is written (`parsePattern`), so a name is all that arrives.
            ASSERT(
                pattern->get<cst::IdentRef>() && !pattern->get<cst::EnumTuplePattern>() &&
                    !pattern->get<cst::EnumStructPattern>(),
                "a field pattern of another shape reached the builder");
            binding = pattern->get<cst::IdentRef>()->text();
        }
        fields.push_back(EnumPatternField{name, binding});
    };
    if (structPattern) {
        for (size_t i = 0; i < structPattern->childCount(); ++i) {
            const auto child = structPattern->child(i);
            if (!child.isToken() || child.token()->kind() != TK::Identifier) {
                continue;
            }
            std::string name = child.text();
            const auto next  = structPattern->child(i + 1);
            if (next.isToken() && next.token()->kind() == TK::Colon) {
                const auto value = structPattern->child(i + 2);
                if (value.isNode()) {
                    bind(cst::Pattern(value.node()), name);
                }
            } else {
                // `{ w, h }` binds the field of that name.
                fields.push_back(EnumPatternField{name, name});
            }
        }
    } else if (const auto tuplePattern = context->get<cst::EnumTuplePattern>()) {
        for (const auto pattern : tuplePattern->all<cst::Pattern>()) {
            bind(pattern, "");
        }
    }
    LEAVE("EnumPattern");
    return node;
}

/*
loopExpr : 'loop' loopState (',' loopState)* loopFor? loopWhile? loopIf? 'do' blockExpr ;
loopState : identDef (':' typeExpr)? '=' logicalOrExpr ;
The children of the node are described at LoopExprLoad.
*/
Value Builder::visitLoopExpr(cst::LoopExpr context) {
    std::vector<Reference> state;
    std::vector<node_ptr_t> stateTypes;
    node_ptr_t inits = createNodeAs<RepeatedLoad>("Data");
    setNodeTokenRangeByContext(inits, context);
    for (const auto entry : context->all<cst::LoopState>()) {
        state.emplace_back(entry->get<cst::IdentDef>()->text());
        // A head may write the type of a state (`loop acc: int[] = []`): it is read in the order
        // the states are written, and stays empty for every state of a head that writes none.
        const auto written = entry->type();
        stateTypes.push_back(written ? any2node(visitType(written)) : nullptr);
        *inits << any2node(visitExpr(entry->expr()));
    }
    const auto forClause   = context->get<cst::LoopFor>();
    const auto whileClause = context->get<cst::LoopWhile>();
    const auto ifClause    = context->get<cst::LoopIf>();
    if (const auto byClause = context->get<cst::EachBy>()) {
        // `by` groups the rounds of an `each`; a loop has no group to make, and its value is one
        // state per round. The word is read here so the report names it instead of leaving a stray
        // expression after `do`.
        diags_->of(SemanticDiag::ByOnlyWithEach)
            .at(rangeOf(byClause->firstToken(), byClause->lastToken()))
            .commit();
    }
    std::vector<Reference> binders;
    if (forClause) {
        if (const auto tuple = forClause->get<cst::EnumTuplePattern>()) {
            // One name per sequence of a space that pairs several by position: the pattern the
            // `each` head reads (`visitEachExpr`). A leaf that binds nothing takes its position
            // like the names beside it and names nothing (`_`), so the positions after it still
            // name the components they were written against.
            for (const auto field : tuple->all<cst::Pattern>()) {
                if (const auto name = field->get<cst::IdentRef>()) {
                    binders.emplace_back(name->text());
                } else {
                    binders.emplace_back("_");
                }
            }
        } else {
            binders.emplace_back(forClause->get<cst::IdentDef>()->text());
        }
    }
    node_ptr_t loopNode = createNodeAs<LoopExprLoad>(state, binders, stateTypes);
    setNodeTokenRangeByContext(loopNode, context);
    *loopNode << inits;
    // The loop's states and the names its `for` head binds are in scope in the walked sequence,
    // the conditions and the body: a body variable placed there connects its entries to them.
    pushValueScope();
    for (const Reference &stateRef : state) {
        bindValueName(stateRef.ident());
    }
    for (const Reference &binder : binders) {
        bindValueName(binder.ident());
    }
    node_ptr_t sequence = createNodeAs<OptionalLoad>("Data");
    if (forClause) {
        setNodeTokenRangeByContext(sequence, forClause);
        *sequence << any2node(visitExpr(forClause->expr()));
    }
    node_ptr_t condition = createNodeAs<OptionalLoad>("Data");
    if (whileClause) {
        setNodeTokenRangeByContext(condition, whileClause);
        *condition << any2node(visitExpr(whileClause->expr()));
    }
    // `if` filters the rounds: a separate condition from the `while` stop guard, so both can be
    // written and the runtime knows which question each answers. The filter child is written only
    // when there is an `if`: a loop that has none keeps the four children it always had, so its
    // normalized AST -- and the AST snapshot every case records -- does not change.
    *loopNode << sequence << condition;
    if (ifClause) {
        node_ptr_t filter = createNodeAs<OptionalLoad>("Data");
        setNodeTokenRangeByContext(filter, ifClause);
        *filter << any2node(visitExpr(ifClause->expr()));
        *loopNode << filter;
    }
    // The expression after `do`, read as the arm of an `if` is: always a block on the AST.
    *loopNode << any2node(visitBlockExpr(context->lastChild().node()));
    popValueScope();
    return loopNode;
}

/*
eachExpr : 'each' 'arrived'? eachFor eachIf? ('do' (eachAtomicBody | blockExpr))? ; The
children of the node are described at EachExprLoad. One head names one iteration space, and a space
whose rounds pair several sequences by position is one tuple value whose names the head takes as a
tuple pattern: the names are the pattern's leaves, and a leaf that binds nothing (`_`) leaves its
position unnamed. The body after `do` is a block either way: the atomic body is a block carrying the
word and the list of resources its rounds lock (visitStmtBlock reads them), and a body that is not
written is the loop variable read as a value, in a block of its own, as the body of `do x` would be.
*/
Value Builder::visitEachExpr(cst::EachExpr context) {
    ENTER("EachExpr");
    // The head's second name token is the contextual `arrived`; `for` is a keyword and the body is
    // a node, so no other direct identifier stands between `each` and it.
    const syn::TokenRef arrivedToken = context->tok(TK::Identifier, 1);
    const bool arrived               = arrivedToken && arrivedToken.text() == "arrived";
    std::vector<Reference> names;
    node_ptr_t spaces = createNodeAs<RepeatedLoad>("Data");
    setNodeTokenRangeByContext(spaces, context);
    syn::Node lastName;
    EachPattern headPattern;
    for (const auto clause : context->all<cst::EachFor>()) {
        headPattern = eachPatternOfHead(clause, lastName);
        collectEachLeaves(headPattern, names);
        *spaces << any2node(visitExpr(clause->expr()));
    }
    const auto byClause = context->get<cst::EachBy>();
    std::string byName;
    bool byDefined = false;
    if (byClause) {
        byName    = byClause->get<cst::IdentDef>()->text();
        byDefined = static_cast<bool>(byClause->tok(TK::Assign));
    }
    node_ptr_t eachNode =
        createNodeAs<EachExprLoad>(names, arrived, headPattern, byName, byDefined);
    setNodeTokenRangeByContext(eachNode, context);
    *eachNode << spaces;
    // The names the head binds -- the leaves of its pattern and the `by` key -- are in scope in
    // the filter, the body and the key's value: a body variable placed there connects its entries
    // to them.
    pushValueScope();
    for (const Reference &name : names) {
        bindValueName(name.ident());
    }
    if (byClause) {
        bindValueName(byName);
    }
    node_ptr_t condition = createNodeAs<OptionalLoad>("Data");
    if (const auto clause = context->get<cst::EachIf>()) {
        setNodeTokenRangeByContext(condition, clause);
        *condition << any2node(visitExpr(clause->expr()));
    }
    *eachNode << condition;
    if (context->tok(TK::KwDo)) {
        *eachNode << any2node(visitBlockExpr(context->lastChild().node()));
    } else {
        // `do` left out: the value is the loop variable.
        node_ptr_t value = createNodeAs<RefDataLoad>(names.front());
        setNodeTokenRangeByContext(value, lastName);
        node_ptr_t stmt = createNodeAs<ExprStmtLoad>();
        setNodeTokenRangeByContext(stmt, lastName);
        node_ptr_t block = createNodeAs<StmtBlockLoad>();
        setNodeTokenRangeByContext(block, lastName);
        node_ptr_t stmts = createNodeAs<RepeatedLoad>("Stmt");
        setNodeTokenRangeByContext(stmts, lastName);
        *stmt << value;
        *stmts << stmt;
        *block << stmts;
        *eachNode << block;
    }
    if (byClause) {
        node_ptr_t key;
        if (byDefined) {
            key = any2node(visitExpr(byClause->lastChild().node()));
        } else {
            key = createNodeAs<RefDataLoad>(byName);
            setNodeTokenRangeByContext(key, byClause);
        }
        *eachNode << key;
    }
    popValueScope();
    LEAVE("EachExpr");
    return eachNode;
}

/*
editExpr : 'edit' identDef 'from' logicalOrExpr ('=>' typeExpr)? stmtBlock ;
viewExpr : 'view' identDef '=' logicalOrExpr ('=>' typeExpr)? stmtBlock ;
The children of the node are described at BlockHeadLoad. The third child is the block the head
stands for: for an edit block, the body as a block of its own followed by the hand-over of the
draft name (the commit reads it); for a view block, the body's statements as they were written.
The fourth child, when the head writes one, is the type after `=>`.
Every later stage therefore reads one shape (a block) and writes one lowering, for both kinds of
block; the kind stays in the node so that what was written is still what the tree says.
*/
Value Builder::visitEditExpr(cst::EditExpr context) {
    return visitBlockHeaded(context, DataType::EditExpr);
}

Value Builder::visitViewExpr(cst::ViewExpr context) {
    return visitBlockHeaded(context, DataType::ViewExpr);
}

void Builder::ensureGraphImport(syn::Node context) {
    bool graphRead = false;
    for (const auto &imported : imports_) {
        if (imported->hasPath() && imported->getPath() == "graph" && !imported->hasRefs()) {
            graphRead = true;
            break;
        }
    }
    if (!graphRead) {
        auto imported = std::make_shared<ImportLoad>();
        imported->setPath("graph");
        imported->setTokenRange(extractTokenRangeFromContext(context));
        imports_.push_back(imported);
    }
}

/*
editActionExpr : 'edit' stmtBlock ;
The right side of an action rule (graph-editing README 16): a block over the draft the rule engine
opened, with no head naming a root -- the engine's draft is the root -- so the node holds the block
alone. The block is a `sync` block: its statements are the engine's operations in the order they
are written, and its value is the block's value. The head asks for the `graph` module the way an
`edit` block's head does: `eval`, `inline`, `erase`, `order` and `Node` are the names the block
writes, and which module declares them is not a second thing the writer answers.
*/
Value Builder::visitEditAction(cst::EditActionExpr context) {
    ENTER("EditActionExpr");
    node_ptr_t node = createNodeAs<DataLoad>(DataType::EditActionExpr);
    setNodeTokenRangeByContext(node, context);
    ensureGraphImport(context);
    // [0] the block: a StmtBlock whether the source wrote statements or a single expression.
    if (const syn::Child body = context.lastChild(); body.isNode()) {
        node_ptr_t bodyNode = any2node(visitBlockExpr(body.node()));
        unwrapNodeAs<StmtBlockLoad>(bodyNode)->sync();
        *node << bodyNode;
    }
    LEAVE("EditActionExpr");
    return node;
}

/*
tryExpr : 'try' stmtBlock ;
The children of the node are described at TryExprLoad: one block, whether the source wrote
statements or a single expression, as the arm of an `if` is. Nothing but the block stands in the
node: the keyword writes no name and takes no second word (`try` has no `catch` and no `finally`),
and the type of the value is not written -- it is the block's, plus `!`.
*/
Value Builder::visitTryExpr(cst::TryExpr context) {
    ENTER("TryExpr");
    node_ptr_t node = createNodeAs<TryExprLoad>();
    setNodeTokenRangeByContext(node, context);
    // [0] the body: a StmtBlock whether the source wrote statements or a single expression. A block
    // that lost its pieces to a syntax error is not built here; the parser reports the error and
    // the node keeps what it has.
    if (const syn::Child body = context.lastChild(); body.isNode()) {
        *node << any2node(visitBlockExpr(body.node()));
    }
    LEAVE("TryExpr");
    return node;
}

Value Builder::visitBlockHeaded(syn::Node context, DataType type) {
    const char *kindName = type == DataType::EditExpr ? "EditExpr" : "ViewExpr";
    ENTER(kindName);
    const Reference root(context.get<cst::IdentDef>().text());
    node_ptr_t node = createNodeAs<BlockHeadLoad>(type, root);
    setNodeTokenRangeByContext(node, context);
    // A block's head names the draft the body reads, and a graph draft's handles are types the
    // `graph` module exports (graph-editing design 15.1: the handle comes from the head and from
    // nowhere else), so a program that writes a headed block reads that module whether it wrote the
    // import or not. A reference draft uses no graph handle, but reading the module is harmless and
    // keeps the head's module the same for every headed block. The import is the head's own: which
    // module declares a handle is not a second thing the writer answers.
    // What the head needs is the module itself, and only an import that names no subset is that
    // module: `import { Node } from graph` brings the names it lists, not the names the module
    // writes itself -- the operators are of the module rather than items a list can be asked for,
    // so such an import does not answer this head.
    ensureGraphImport(context);
    // The head's name is the block's root: it is in scope in the source expression and the body,
    // so a body variable placed there connects an entry to it.
    pushValueScope();
    bindValueName(root.ident());
    // [0] the source the block is over. [1] the body: a StmtBlock whether the source wrote
    // statements or a single expression, as the arm of an `if` is. A head that lost a piece to a
    // syntax error is built with the pieces it kept.
    node_ptr_t overNode = nullptr;
    if (const syn::Node over = context.expr(); over) {
        overNode = any2node(visitExpr(over));
        *node << overNode;
    }
    node_ptr_t bodyNode = nullptr;
    if (const syn::Node body = context.node(NK::StmtBlock); body) {
        bodyNode = any2node(visitBlockExpr(body));
        *node << bodyNode;
    }
    // [2] the block the head stands for: the body, followed by the hand-over an edit block commits.
    if (bodyNode) {
        // The head's name is not a binding written into the body: it is the block closure's
        // parameter (design `docs/design/graph-editing/edit.cn.md` 1: the body runs as a call of
        // a closure whose argument is the block's root), so the compiler gives the value where that
        // closure is built and `root()` stays on the head to name it. One shape for both kinds of
        // block, and one lowering.
        node_ptr_t stmts = createNodeAs<RepeatedLoad>("Stmt");
        setNodeTokenRangeByContext(stmts, context);
        // The body's own statements follow the binding, in the order they were written; a body
        // written as one expression is one expression statement, as visitBlockExpr made it.
        //
        // An edit block's body is a block of its own inside this one, not a range of statements
        // spliced into it. A `return` written in the body ends the block it is written in, and
        // design 15.1 says it ends the body and the block still commits: spliced in, that `return`
        // would give the value of the block the head stands for and the hand-over written after it
        // would be a statement after a `return` -- refused, and the block would give the returned
        // expression instead of its function.
        // The statements under this child are a copy of the body's, not the body's own nodes: the
        // body keeps its own (child [1] is what the source wrote), and this child is the block the
        // head stands for (child [2]). A node belongs to one parent (tree.h, `operator<<`), so the
        // second child cannot hang what the first already hung.
        if (type == DataType::EditExpr) {
            node_ptr_t bodyBlock = createNodeAs<StmtBlockLoad>();
            setNodeTokenRangeByContext(bodyBlock, context);
            node_ptr_t bodyStmts = createNodeAs<RepeatedLoad>("Stmt");
            setNodeTokenRangeByContext(bodyStmts, context);
            for (const auto &stmt : *bodyNode->atAs<RepeatedLoad>(0)) {
                *bodyStmts << stmt->clone();
            }
            *bodyBlock << bodyStmts;
            *stmts << bodyBlock;
        } else {
            for (const auto &stmt : *bodyNode->atAs<RepeatedLoad>(0)) {
                *stmts << stmt->clone();
            }
        }
        // An edit block's value is what its commit returns, not the last expression its body
        // writes (graph-editing design 6, 15.1), so the block ends by naming what the commit
        // receives: the draft's name. A view block ends with the body's own last statement, which
        // is its value.
        if (type == DataType::EditExpr) {
            node_ptr_t handOver = createNodeAs<RefDataLoad>(root);
            setNodeTokenRangeByContext(handOver, context);
            node_ptr_t last = createNodeAs<ExprStmtLoad>();
            setNodeTokenRangeByContext(last, context);
            *last << handOver;
            *stmts << last;
        }
        node_ptr_t block = createNodeAs<StmtBlockLoad>();
        setNodeTokenRangeByContext(block, context);
        *block << stmts;
        *node << block;
    }
    // [3] the type the head writes after `=>`, when it writes one. Appended after the block so the
    // children before it keep the shape every later stage reads; a head that writes no type has
    // three children.
    if (bodyNode) {
        if (const syn::Node writtenType = context.type(); writtenType) {
            *node << any2node(visitType(writtenType));
        }
    }
    popValueScope();
    LEAVE(kindName);
    return node;
}

// ---- Dispatch on the kind of a node ----
