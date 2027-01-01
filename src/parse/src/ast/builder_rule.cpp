// Copyright (c) the OpenCML Organization
// SPDX-License-Identifier: MIT

// What this file owns: the rewrite surface: `rule` and `fact` -- the sides, the const parameters,
// the head the reader indexes a ruleset by, and the names the sides bind. The parameter types and
// the condition are *not* read here: they are types, a declaration read as syntax has none, and
// they are filed from the compiled sides when the module is built (the rule index,
// `camel/core/rule_index.h`, and `camel/compile/gir/rule_templates.h#compiledRuleTypes`).

#include "builder_internal.h"

#include "camel/core/error/diagnostics/messages/semantic.h"
#include "camel/core/rule_index.h"
#include "camel/parse/ast/rule_match.h"

namespace {

// Whether an expression reads a name as data: a `RefData` of that text, at any depth (`x * c`
// reads `x` and `c`). The left side of a rule is what binds its `const` parameters, and a read
// there is the position that matches the constant. A member name (`x.c`) and a type are not
// `RefData` nodes, so neither is read here, and neither binds anything.
inline bool readsDataName(syn::Node node, const std::string &name) {
    if (!node) {
        return false;
    }
    if (node.is(NK::RefData) && node.text() == name) {
        return true;
    }
    for (const syn::Node &child : node.nodes()) {
        if (readsDataName(child, name)) {
            return true;
        }
    }
    return false;
}

// The names read as data in `node`, among `params`.
inline void
collectDataNames(syn::Node node, const std::set<std::string> &params, std::set<std::string> &out) {
    if (!node) {
        return;
    }
    if (node.is(NK::RefData) && params.count(node.text()) != 0) {
        out.insert(node.text());
        return;
    }
    for (const syn::Node &child : node.nodes()) {
        collectDataNames(child, params, out);
    }
}

// The rule parameters a `static loop` or `static for` of a right side reads as its walked shape or
// its first values: the step is unrolled when the side is built, so a parameter it takes its
// rounds from has to be a compile-time value of the instance. The body is left out: a name the
// body reads is a value of the round, not a bound of the step. A step nested in the body is still
// walked for its own bounds.
inline void collectStaticBoundNames(
    syn::Node node, const std::set<std::string> &params, std::set<std::string> &out) {
    if (!node) {
        return;
    }
    if (node.is(NK::StaticLoopExpr)) {
        std::vector<syn::Node> children;
        for (const syn::Node &child : node.nodes()) {
            children.push_back(child);
        }
        for (size_t i = 0; i < children.size(); ++i) {
            if (i + 1 == children.size()) {
                collectStaticBoundNames(children[i], params, out);
                continue;
            }
            collectDataNames(children[i], params, out);
            collectStaticBoundNames(children[i], params, out);
        }
        return;
    }
    if (node.is(NK::StaticForExpr)) {
        std::vector<syn::Node> children;
        for (const syn::Node &child : node.nodes()) {
            children.push_back(child);
        }
        // The head names its bindings and mode before the walked shape; the body is the last
        // child. Only a data name outside the body can be a bound, so the body is walked for
        // nested steps alone and every earlier child is scanned for one.
        for (size_t i = 0; i < children.size(); ++i) {
            if (i + 1 == children.size()) {
                collectStaticBoundNames(children[i], params, out);
                continue;
            }
            collectDataNames(children[i], params, out);
            collectStaticBoundNames(children[i], params, out);
        }
        return;
    }
    for (const syn::Node &child : node.nodes()) {
        collectStaticBoundNames(child, params, out);
    }
}

// Whether a side is written as a statement block: a block of more than one statement, or a block
// whose one statement is not an expression (`let`, a declaration, `return`). Such a side is
// compiled as a `sync` chain, so its statements carry the order the engine reads as the block's
// writing order. A block of one expression is an expression rule, as before, and is not touched.
inline bool isStatementBlock(syn::Node side) {
    if (!side || !side.is(NK::StmtBlock)) {
        return false;
    }
    syn::Node list;
    for (const syn::Node &child : side.nodes()) {
        if (child.is(NK::StmtList)) {
            list = child;
            break;
        }
    }
    if (!list) {
        return false;
    }
    size_t statements   = 0;
    bool onlyExpression = true;
    for (const syn::Node &statement : list.nodes()) {
        ++statements;
        onlyExpression = onlyExpression && statement.isExpr();
    }
    return statements > 1 || (statements == 1 && !onlyExpression);
}

// The names a left `let` gives the value the left side matches (graph-editing README 16.1: "匹配到
// 的值要起名就用左侧的 let"): `{ let m = x * y; m }` names the root `m`. The value a block hands on
// is its last expression (the graph builder and `rule_head.cpp` agree on that), and a name stands
// for the root when that expression is the bare name and a `let` of the same block declared it. A
// `let` of any other value is not read here: the block reads the rule's parameters and these names,
// and a value under the root is reached through the node a parameter was matched to.
inline std::vector<std::string> leftRootAliases(syn::Node side) {
    std::vector<std::string> names;
    if (!side || !side.is(NK::StmtBlock)) {
        return names;
    }
    syn::Node list;
    for (const syn::Node &child : side.nodes()) {
        if (child.is(NK::StmtList)) {
            list = child;
            break;
        }
    }
    if (!list) {
        return names;
    }
    syn::Node value;
    for (const syn::Node &statement : list.nodes()) {
        if (statement.isExpr()) {
            value = statement;
        }
    }
    if (!value) {
        return names;
    }
    // Down the single-child layers to the name: a leaf node with no node children is the name.
    syn::Node expr = value;
    for (;;) {
        syn::Node only;
        size_t nodeChildren = 0;
        for (const syn::Node &child : expr.nodes()) {
            only = child;
            ++nodeChildren;
        }
        if (nodeChildren == 1) {
            expr = only;
            continue;
        }
        if (nodeChildren != 0) {
            return names;
        }
        break;
    }
    const std::string name = expr.text();
    if (name.empty()) {
        return names;
    }
    for (const syn::Node &statement : list.nodes()) {
        if (!statement.is(NK::DataDecl) || !statement.tok(TK::KwLet)) {
            continue;
        }
        const auto idents = statement.get<cst::IdentList>();
        if (!idents) {
            continue;
        }
        for (const auto ident : idents->all<cst::IdentDef>()) {
            if (ident->text() == name) {
                names.push_back(name);
                return names;
            }
        }
    }
    return names;
}

} // namespace

// ---- Body variables: the function value a body formal denotes, where a placement of it stands,
// ---- and the `where` that substitutes some of its entries (graph.cn.md 3.6, graph-editing
// ---- design 2.4: "in meaning it is a function: from the entries to its value, and its resources
// ---- are in the type").

/// The entries of `bodyVar` as the reference text of a diagnostic (`'a', 'b'`, or `none`).
static std::string bodyEntriesText(const std::vector<std::string> &entries) {
    if (entries.empty()) {
        return "none";
    }
    std::string text;
    for (size_t i = 0; i < entries.size(); ++i) {
        if (i != 0) {
            text += ", ";
        }
        text += "'" + entries[i] + "'";
    }
    return text;
}

/// The `RefData` a `whereExpr` starts with: the name `where` follows.
static syn::Node whereBaseOf(syn::Node whereExpr) {
    for (const syn::Node &child : whereExpr.nodes()) {
        if (child.is(NK::RefData)) {
            return child;
        }
    }
    return syn::Node();
}

node_ptr_t Builder::bodyParamTypeNode(cst::BodyParam context) {
    // The type of a body parameter is a function type whose parameters are the entries, whose
    // result is the value and whose resource clause (when written) is its effect: the type is
    // the whole meaning of the formal (graph-editing design 2.4: "its type is a function type,
    // and the resources are written in the type"; a formal without a clause takes the type's
    // resource variables, filled in by the code it is matched to). No `with` parameters and no
    // applicability condition are written on it.
    node_ptr_t funcTypeNode = createNodeAs<FuncTypeLoad>();
    setNodeTokenRangeByContext(funcTypeNode, context);
    auto funcType = unwrapNodeAs<FuncTypeLoad>(funcTypeNode);
    funcType->setTypeParamNames({});
    *funcTypeNode << createNodeAs<RepeatedLoad>("NamedPair");
    if (context->get<cst::ParentParams>()) {
        *funcTypeNode << any2node(visitParentParams(context->get<cst::ParentParams>()));
    } else {
        *funcTypeNode << createNodeAs<RepeatedLoad>("NamedPair");
    }
    node_ptr_t typeOptNode = createNodeAs<OptionalLoad>("Type");
    setNodeTokenRangeByContext(typeOptNode, context);
    if (context->type()) {
        *typeOptNode << any2node(visitType(context->type()));
    }
    *funcTypeNode << typeOptNode;
    if (context->get<cst::ResourceClause>()) {
        *funcTypeNode << any2node(visitResourceClause(context->get<cst::ResourceClause>()));
    }
    return funcTypeNode;
}

Value Builder::visitBodyParam(cst::BodyParam context) {
    ENTER("BodyParam");
    // In a parameter table a body formal is one parameter, named as written, of the function
    // type above; the side function takes the region's code as that function value, and the
    // condition reads it as one. The rule's shape carries the same parameter as a `Region`
    // handle (visitRuleDecl), and the compiler refuses the rule at its declaration until the
    // region matcher it needs is built.
    const auto ident = context->get<cst::IdentDef>();
    node_ptr_t named = createNodeAs<NamedPairLoad>(
        Reference(std::string(ident ? ident->text() : "")),
        false,
        false);
    setNodeTokenRangeByContext(named, context);
    *named << bodyParamTypeNode(context);
    *named << createNodeAs<OptionalLoad>("DataExpr");
    LEAVE("BodyParam");
    return named;
}

node_ptr_t Builder::buildBodyPlacement(
    const BodyVarDecl &bodyVar, cst::WhereExpr where, syn::Node base, syn::Node at) {
    // `where` gives some entries the values written on its right; every other entry connects to
    // the binding of its name where the placement stands. An entry with no binding there is
    // reported here, at the definition, where the writer can fix it: the placement names the
    // body variable, the entry, and the `where` that would give the entry a value.
    std::map<std::string, syn::Node> given;
    if (where) {
        for (const auto binding : where->all<cst::WhereBinding>()) {
            const auto ident = binding->get<cst::IdentDef>();
            if (!ident) {
                continue;
            }
            const std::string entry(ident->text());
            const auto atBinding = rangeOf(binding->firstToken(), binding->lastToken());
            if (std::find(bodyVar.entries.begin(), bodyVar.entries.end(), entry) ==
                bodyVar.entries.end()) {
                if (diags_ != nullptr) {
                    diags_->of(SemanticDiag::WhereEntryNotDeclared)
                        .at(atBinding)
                        .commit(bodyVar.name, entry, bodyEntriesText(bodyVar.entries));
                }
                continue;
            }
            if (given.count(entry) != 0) {
                if (diags_ != nullptr) {
                    diags_->of(SemanticDiag::WhereEntryRepeated)
                        .at(atBinding)
                        .commit(bodyVar.name, entry);
                }
                continue;
            }
            given.emplace(entry, binding->expr());
        }
    }
    const auto baseAt = rangeOf(base->firstToken(), base->lastToken());
    // The placement is the call of the function value the body variable means: one argument per
    // entry, in the order the formal declares them.
    node_ptr_t call = createNodeAs<ReservedExprLoad>(ReservedDataOp::Call);
    setNodeTokenRangeByContext(call, at);
    node_ptr_t callee = createNodeAs<RefDataLoad>(Reference(bodyVar.name));
    setNodeTokenRangeByContext(callee, base);
    node_ptr_t args = createNodeAs<RepeatedLoad>("Data");
    setNodeTokenRangeByContext(args, at);
    for (const std::string &entry : bodyVar.entries) {
        const auto written = given.find(entry);
        if (written != given.end()) {
            *args << any2node(visitExpr(written->second));
            continue;
        }
        if (!valueNameBound(entry) && diags_ != nullptr) {
            diags_->of(SemanticDiag::BodyEntryNotBound).at(baseAt).commit(bodyVar.name, entry);
        }
        node_ptr_t ref = createNodeAs<RefDataLoad>(Reference(entry));
        setNodeTokenRangeByContext(ref, base);
        *args << ref;
    }
    *call << callee << args << createNodeAs<RepeatedLoad>("NamedData");
    return call;
}

Value Builder::visitWhereExpr(cst::WhereExpr context) {
    ENTER("WhereExpr");
    // `e where s = first, i = 2 * j`: a placement of the body variable `e` with the listed
    // entries given the values on the right (graph.cn.md 3.6, graph-editing design 2.4). `where`
    // substitutes entries of a body variable only where the variable is placed -- a rule's two
    // sides, the right side of a `case func` arm; in a rule's `when` clause a body variable is a
    // function value, and in a function body it is no body variable at all.
    const syn::Node baseNode   = whereBaseOf(context);
    const std::string baseName = baseNode ? std::string(baseNode.text()) : std::string();
    const BodyVarDecl *bodyVar =
        baseNode && !valueNameBoundLocally(baseName) ? bodyVarNamed(baseName) : nullptr;
    node_ptr_t result;
    if (bodyVar == nullptr) {
        if (diags_ != nullptr && baseNode) {
            diags_->of(SemanticDiag::WhereBaseNotBodyVariable)
                .at(rangeOf(baseNode->firstToken(), baseNode->lastToken()))
                .commit(baseName);
        }
        result = createNodeAs<RefDataLoad>(Reference(baseName));
        setNodeTokenRangeByContext(result, baseNode ? baseNode : syn::Node(context));
    } else {
        result = buildBodyPlacement(*bodyVar, context, baseNode, syn::Node(context));
    }
    LEAVE("WhereExpr");
    return result;
}

void Builder::pushValueScope() { valueScopes_.emplace_back(); }

void Builder::popValueScope() {
    if (!valueScopes_.empty()) {
        valueScopes_.pop_back();
    }
}

void Builder::bindValueName(const std::string &name) {
    if (name.empty()) {
        return;
    }
    if (valueScopes_.empty()) {
        moduleValueNames_.insert(name);
        return;
    }
    valueScopes_.back().insert(name);
}

bool Builder::valueNameBound(const std::string &name) const {
    if (moduleValueNames_.count(name) != 0) {
        return true;
    }
    for (auto scope = valueScopes_.rbegin(); scope != valueScopes_.rend(); ++scope) {
        if (scope->count(name) != 0) {
            return true;
        }
    }
    return false;
}

bool Builder::valueNameBoundLocally(const std::string &name) const {
    for (size_t i = bodyVarScopeBase_; i < valueScopes_.size(); ++i) {
        if (valueScopes_[i].count(name) != 0) {
            return true;
        }
    }
    return false;
}

const Builder::BodyVarDecl *Builder::bodyVarNamed(const std::string &name) const {
    for (auto it = bodyVars_.rbegin(); it != bodyVars_.rend(); ++it) {
        if (it->name == name) {
            return &*it;
        }
    }
    return nullptr;
}

void Builder::bindPatternNames(syn::Node pattern) {
    if (!pattern) {
        return;
    }
    // The names a pattern binds: a plain name (`x`), the name after `error` (`error e`), the
    // fields of a variant pattern (`Shape::Circle(r)`, `Shape::Rect { w: width }`). What a
    // pattern shape reads is the pattern visitor's business; here only the names it may put in
    // scope are collected. A name that is not bound would only let a placement through to the
    // type checker, so reading every field name of a variant pattern is enough.
    std::vector<syn::Node> stack{pattern};
    while (!stack.empty()) {
        syn::Node node = stack.back();
        stack.pop_back();
        if (!node) {
            continue;
        }
        if (node.is(NK::Pattern)) {
            if (const auto ident = node.get<cst::IdentDef>()) {
                // `error e`: the bound name is the one after the word.
                bindValueName(std::string(ident->text()));
                for (const syn::Node child : node.nodes()) {
                    if (!child.is(NK::IdentRef) && !child.is(NK::IdentDef)) {
                        stack.push_back(child);
                    }
                }
                continue;
            }
            if (const auto ref = node.get<cst::IdentRef>()) {
                const std::string text(ref->text());
                if (!text.empty() && text != "_" && text.find("::") == std::string::npos) {
                    bindValueName(text);
                }
                for (const syn::Node child : node.nodes()) {
                    if (!child.is(NK::IdentRef)) {
                        stack.push_back(child);
                    }
                }
                continue;
            }
            for (const syn::Node child : node.nodes()) {
                stack.push_back(child);
            }
            continue;
        }
        if (node.is(NK::EnumTuplePattern) || node.is(NK::EnumStructPattern)) {
            // Field patterns are whole patterns (tuple) or `identRef | '_'` (struct fields, whose
            // field names are child tokens: `{ w, h }` binds w and h).
            if (node.is(NK::EnumStructPattern)) {
                for (size_t i = 0; i < node.tokCount(TK::Identifier); ++i) {
                    bindValueName(std::string(node.tok(TK::Identifier, i).text()));
                }
            }
            for (const syn::Node child : node.nodes()) {
                stack.push_back(child);
            }
            continue;
        }
        if (node.is(NK::IdentRef)) {
            const std::string text(node.text());
            if (!text.empty() && text != "_" && text.find("::") == std::string::npos) {
                bindValueName(text);
            }
            continue;
        }
        if (node.is(NK::IdentDef)) {
            bindValueName(std::string(node.text()));
            continue;
        }
    }
}

/*
ruleDecl : frontMatter? ('with' angledParams)? 'export'? IDENTIFIER identDef typeParams?
           parentParams whenClause? '{' ruleBody '}' ;
ruleBody : dataExpr ('=>' | '<=>') dataExpr ;

An action rule (`=> edit { … }`, graph-editing README 16) is one way only, and its right side is a
block the engine runs over the draft rather than a pattern it builds:

    func name__lhs(params) => left
    func name__rhs(params, <the names the left `let`s give the matched value>) => edit { ... }
    let name = __rule('name', twoWay, needs, consts, name__lhs, name__rhs, true)

The block takes the rule's own parameters followed by those aliases, and its value is the node the
matched value becomes. An action rule cannot be written with `<=>` and declares no type or `with`
parameters (`RuleActionUnsupported`).

A rule is the shorthand of a pair of functions with the same parameters, the left one the pattern
and the right one what it becomes (rewrite design 2.1, graph store 5.2), and of the value that
holds them (rewrite design 2 (second version) 8.5):

    func name__lhs(params) => left
    func name__rhs(params) => right
    let name = __rule('name', twoWay, needs, consts, name__lhs, name__rhs)

`__rule` is an operator of the module `rewrite`, imported by the declaration itself. The rule is
the value `name` (type `Rule`): it is held in a variable, passed and returned like any value,
stored in a `Rule[]`, exported and imported. `consts` has bit i set when the parameter i is
`const`.

A rule that declares `with` parameters is a function of them instead (design principles 7.5):

    with <tile: int>
    rule tile_matmul(a: f32[m, k], b: f32[k, n]) when m % tile == 0 { ... }

makes the three sides functions of `tile` as well, and

    with <tile: int>
    func tile_matmul(): Rule => __rule_when('tile_matmul', ..., tile_matmul__lhs<tile>, ...)

so that `tile_matmul<64>` -- the same spelling a function's partial application has -- calls it
and gives the `Rule`, and `tile_matmul` alone does too when every parameter has a default.
*/
Value Builder::visitRuleDecl(cst::RuleDecl context) {
    ENTER("RuleDecl");
    // A rule carries facts as tags, never a decorator (design principles 9.1, 9.2).
    for (const auto &funcAnno : context->all<cst::FuncAnno>()) {
        rejectDecoratorOnDeclaration(
            funcAnno,
            "a decorator decorates a function or a block, not a rule declaration; a rule takes "
            "tags");
    }
    const std::string name = std::string(context->get<cst::IdentDef>()->text());
    const Reference ref    = qualifyRef(Reference(name));
    if (context->has(TK::KwExport)) {
        export_->addRef(ref);
    }
    const auto body  = context->get<cst::RuleBody>();
    // The sides are the two child nodes: an expression side is an expression, and a statement
    // block side is a `StmtBlock`, which `exprs()` would skip (a block is not an expression kind).
    const auto sides = body->nodes();
    // The right side as an action block (`=> edit { … }`, graph-editing README 16): a block over
    // the draft the engine opens, whose value is the matched value's new writing.
    const bool actionRhs = sides[1] && sides[1].is(NK::EditActionExpr);
    // The head of the rule's left side, read here, where the left side is still syntax: at the
    // stage a module's declarations are read a rule's `__lhs` has no body, so nothing later can
    // read the head from the graphs. A module is a rule set by what it declares: the module that
    // writes a rule is one, whatever it is called, and here it is named explicitly by the module
    // identity the diagnostics of the module being read carry (`Context::moduleIdentity`) -- the
    // key the compiler files its heads under, the same key a unit's record rows carry. A parse
    // that was not made from a module has no identity there and falls back to the name it was
    // given (no compiler reader asks the pool under that name).
    if (diags_ != nullptr && sides[0]) {
        std::string shape;
        uint32_t arity        = 0;
        std::string head      = leftHeadOf(sides[0], shape, arity);
        const auto range      = extractTokenRangeFromContext(context);
        std::string rhsCallee = sides[1] && !actionRhs ? rightCalleeOf(sides[1]) : std::string();
        // The names the left side binds, read here for the same reason as the head: the tuple both
        // sides of the rule take is written in this expression and nowhere else.
        std::string variables = variableNamesOf(sides[0]);
        // Where the left side writes a pack's spread, read here for the same reason: the call or
        // tuple that holds it is written in this expression and nowhere else, and whether a
        // commutative operator is the pack's call (the refusal) is asked of that call alone.
        uint32_t packArity  = 0;
        bool packTuple      = false;
        bool packToken      = false;
        uint32_t packBefore = 0;
        uint32_t packAfter  = 0;
        std::vector<uint32_t> packPath;
        std::string packHead = packSiteHeadOf(
            sides[0],
            packArity,
            packTuple,
            packToken,
            packPath,
            packBefore,
            packAfter);
        // Which of the pattern's names the right side writes: a family whose transform calls only
        // the name the right side names has nothing to bind them with, so the index refuses such a
        // rule where it is written (the rule is wrong here, not at the call that would use it).
        // An action block names the pattern's values because the engine hands them to it as nodes;
        // it calls no transform the family would hand its batch to, so neither question is about
        // it: the action block is not a rule a family transforms.
        std::string outerUses =
            sides[1] && !actionRhs ? outerNamesUsedInRight(sides[0], sides[1]) : std::string();
        // The rule's condition, and the type of each of its parameters, are *not* read here. They
        // are what the declaration compiled to, and they are filed from the sides the compiler
        // built (`program.cpp`, `camel/compile/gir/rule_templates.h#compiledRuleTypes`) for the
        // reason the whole of this pass exists: a type is not its text, and a text that two
        // different types can be written with is not a thing to judge a rule by. What is read here
        // is what only the declaration's syntax can answer -- the head, the callee, the names each
        // side binds, and whether it binds one the right side also writes.
        camel::core::collectRuleHead(
            diags_->moduleIdentity().empty() ? diags_->moduleName() : diags_->moduleIdentity(),
            std::move(head),
            name,
            std::move(rhsCallee),
            std::move(shape),
            std::move(variables),
            std::move(outerUses),
            arity,
            range.start,
            range.end,
            std::move(packHead),
            packArity,
            packTuple,
            packToken,
            packBefore,
            packAfter,
            std::move(packPath));
    }
    const bool twoWay = body->has(TK::Equiv);
    const auto params = context->get<cst::ParentParams>();
    // The rule's `with` parameters, written before `export` as a function writes them (design
    // principles 6.4, 7.5). They are the rule's own, so the left side, the right side and the
    // condition are all functions of them and read them by name, and the value the rule is
    // written as is a function of them too.
    const auto withParams = context->get<cst::AngledParams>();
    // The rule's parameter table, read once: the match shape, the pack checks and the sides the
    // declaration becomes all read the same written parameters.
    const auto paired = params ? params->get<cst::PairedParams>() : cst::PairedParams();
    // The rule's body formals (`body e(s: S, x: X) => S`, graph.cn.md 3.6, graph-editing design
    // 2.4): the piece of code the two sides write by its name. Each is a parameter of both sides
    // and of the condition whose type is a function type (its entries and its value, the
    // resources written after `=>` the type's own), a `Region` handle in `Match<rule>`, and it
    // makes the rule one the compiler cannot run until region matching exists: it is refused at
    // the declaration, where the rule's head is filed (`RuleBodyFormalUnavailable`).
    std::vector<cst::BodyParam> bodyParams;
    if (paired) {
        for (const syn::Node &entry : paired->nodes()) {
            if (entry.is(NK::BodyParam)) {
                bodyParams.push_back(cst::BodyParam(entry));
            }
        }
    }
    // The rule's applicability condition is part of its signature, so it is written between the
    // parameters and the body (`rule add_zero::<T>(x: T) when is_integer::<T>() { … }`, design
    // principles 6.4). A trailing `when` is a syntax error and is
    // reported by name (`SyntaxDiag::WhenAfterBody`); its expression is still read here, so the
    // refusal that follows is about the placement and not about a missing condition.
    const auto whenClause = context->get<cst::WhenClause>();
    const auto when       = whenClause ? whenClause->expr() : context->expr();
    // A rule declares its type parameters the way a function does, after its name
    // (`rule sub_self::<T>(x: T) { ... }`): every function the rule becomes is generic over
    // them, so the sides bind and instantiate like an ordinary generic function.
    std::vector<std::string> typeParams;
    // What each type parameter was declared as: a name and whether it was written as a pack
    // (`...P`). The sides' signatures keep the pack, because a pack parameter's type (`...P`)
    // expands to one parameter per member of the pack when the instance is made; a list of names
    // alone would lose that and leave `...P` as a pack nothing ranges over.
    std::vector<TypeParam> typeParamDecls;
    std::vector<std::string> packTypeParams;
    if (const auto declared = context->get<cst::TypeParams>()) {
        for (const auto ident : declared->all<cst::IdentDef>()) {
            typeParams.emplace_back(ident->text());
            typeParamDecls.emplace_back(ident->text(), ident->writtenAsPack());
            if (ident->writtenAsPack()) {
                packTypeParams.emplace_back(ident->text());
            }
        }
    }
    // An action rule is not a pattern the engine builds both ways and not a template it
    // instantiates from its two sides: its block runs over the draft. (`<=>` is the same value
    // written twice, and `type` and `with` parameters make the sides templates; none of them is a
    // block the engine can run.) Refused where the rule is written.
    if (actionRhs && (body->has(TK::Equiv) || !typeParams.empty() || withParams)) {
        const std::string what = body->has(TK::Equiv)  ? "be written both ways (`<=>`)"
                                 : !typeParams.empty() ? "declare type parameters"
                                                       : "declare `with` parameters";
        if (diags_ != nullptr) {
            diags_->of(SemanticDiag::RuleActionUnsupported)
                .at(extractTokenRangeFromContext(context))
                .commit(name, what);
        }
    }
    // A body formal is a region a side places and the right side builds; an action rule's right
    // side is a block over the draft, not a side that builds a region, so it takes none.
    if (actionRhs && !bodyParams.empty()) {
        if (diags_ != nullptr) {
            diags_->of(SemanticDiag::RuleActionUnsupported)
                .at(extractTokenRangeFromContext(context))
                .commit(name, "declare body parameters");
        }
    }
    // ---- pack parameters ---------------------------------------------------------------------
    // A rule's argument table may write one pack parameter (`...xs: ...P`): a run of zero or more
    // arguments whose member types are the members of the pack type parameter `P` (graph.cn.md
    // 3.1, rules.cn.md section 2). How long that run is, is a length of the instance's type tuple,
    // known when the instance is made -- before any matching -- so the declaration has to name a
    // pack type parameter its head declares. The run expands into that many ordinary parameters
    // on the rule's sides below; here the declaration is checked and refused where a pack it
    // writes could not have a length.
    //
    // The rest spelling (`...xs`) is the parameter table's rest form and the pack's type is what
    // makes the parameter a pack: `...xs: ...P`. `...xs` with another type (or none) has no
    // length any instance could give it, and a pack type that names no pack type parameter the
    // head declares is refused by name.
    const auto packTypeNameOf = [&](const cst::KeyParamPair &pair) -> std::string {
        const auto written = pair->type();
        if (!written || !written.is(NK::PackType)) {
            return {};
        }
        const auto inner = written.type();
        if (!inner || !inner.is(NK::RefType)) {
            return {};
        }
        // A type's name is the RefType node's own tokens: a type reference is not an IdentRef.
        const std::string writtenName(inner.text());
        return std::find(packTypeParams.begin(), packTypeParams.end(), writtenName) !=
                       packTypeParams.end()
                   ? writtenName
                   : std::string();
    };
    const auto isPackParam = [&](const cst::KeyParamPair &pair) {
        const auto written = pair->type();
        if (written && written.is(NK::PackType)) {
            return true;
        }
        return pair->has(TK::Ellipsis) || pair->has(TK::DotDot);
    };
    if (paired) {
        uint32_t packParams = 0;
        for (const auto pair : paired->all<cst::KeyParamPair>()) {
            if (!isPackParam(pair)) {
                continue;
            }
            ++packParams;
            const auto ident = pair->get<cst::IdentDef>();
            const std::string written(ident ? ident->text() : std::string("..."));
            const auto at = rangeOf(pair->firstToken(), pair->lastToken());
            if (diags_ != nullptr && pair->has(TK::KwConst)) {
                diags_->of(SemanticDiag::RuleConstPackParam).at(at).commit(written, name);
            }
            if (diags_ != nullptr && packTypeNameOf(pair).empty()) {
                diags_->of(SemanticDiag::RulePackTypeNotParameter).at(at).commit(written, name);
            }
            if (diags_ != nullptr && packParams == 2) {
                // One report at the second pack: the table has no one place to split two runs,
                // and the first pack is where the writer starts reading.
                diags_->of(SemanticDiag::RulePackCount).at(at).commit(name);
            }
        }
    }
    if (paired && diags_ != nullptr) {
        // A function parameter matches a call whose callee it is (`h: (...P) => R`): the run of
        // arguments comes from the pack its function type writes in its parameter list. Two packs
        // there leave no one place for the run to begin, so the parameter is refused where it is
        // written; the match that calls it never has to guess a split (graph.cn.md 3.1,
        // rules.cn.md section 2).
        for (const auto pair : paired->all<cst::KeyParamPair>()) {
            if (isPackParam(pair)) {
                continue;
            }
            const auto written = pair->type();
            if (!written || !written.is(NK::FuncType)) {
                continue;
            }
            uint32_t packs = 0;
            if (const auto params = written.get<cst::ParentParams>()) {
                if (const auto list = params->get<cst::PairedParams>()) {
                    for (const auto inner : list->all<cst::KeyParamPair>()) {
                        if (isPackParam(inner)) {
                            ++packs;
                        }
                    }
                }
            }
            if (packs < 2) {
                continue;
            }
            const auto ident = pair->get<cst::IdentDef>();
            const std::string writtenName(ident ? ident->text() : std::string("..."));
            diags_->of(SemanticDiag::RuleFunctionPackCount)
                .at(rangeOf(pair->firstToken(), pair->lastToken()))
                .commit(writtenName, name);
        }
    }
    {
        // What `Match<rule>` reads from the declaration: the rule's parameters in order, each a
        // handle, a constant or a function value. The type of a constant or function field is
        // kept as the declaration wrote it; a generic rule reads those fields as handles, because
        // what the type parameter is becomes known only at a match. The shape is filed under the
        // module identity the rule head above is filed under: a rule name means a rule of one
        // module, so two modules of one name keep two tables and each `Match<rule>` reads the
        // declaration of its own scope.
        camel::parse::ast::RuleMatchShape shape;
        shape.name      = name;
        shape.qualified = ref.toString();
        shape.module    = diags_ != nullptr && !diags_->moduleIdentity().empty()
                              ? diags_->moduleIdentity()
                              : (diags_ ? diags_->moduleName() : std::string());
        shape.generic   = !typeParams.empty();
        if (paired) {
            for (const syn::Node &entry : paired->nodes()) {
                if (entry.is(NK::BodyParam)) {
                    // A body variable is a handle of the region its code is (`Region`,
                    // graph.cn.md 3.6, graph-editing design 2.2): which entries and value the code
                    // has is the body's own, not the field's. Its written type is kept for the
                    // generic-off shape, as a function field's is, and read by no field reader.
                    const auto bodyParam = cst::BodyParam(entry);
                    camel::parse::ast::RuleMatchField field;
                    const auto ident = bodyParam->get<cst::IdentDef>();
                    field.name       = ident ? std::string(ident->text()) : std::string("__body");
                    field.kind       = camel::parse::ast::RuleFieldKind::Body;
                    if (!shape.generic) {
                        field.type = bodyParamTypeNode(bodyParam);
                    }
                    shape.fields.push_back(std::move(field));
                    continue;
                }
                const auto pair = cst::KeyParamPair(entry);
                camel::parse::ast::RuleMatchField field;
                const auto ident = pair->get<cst::IdentDef>();
                field.name       = ident ? std::string(ident->text()) : std::string("__pack");
                node_ptr_t typeNode;
                if (pair->type()) {
                    typeNode = any2node(visitType(pair->type()));
                }
                const bool isFunction =
                    typeNode != nullptr && typeNode->type() == AST::LoadType::Type &&
                    typeNode->loadAs<AST::TypeLoad>()->typeType() == AST::TypeType::Func;
                // A pack field is read as the array of the handles the run's members were matched
                // to (`Node[]`, graph.cn.md 3.1): what the field holds is one per member, not one
                // handle. Read before `const`: a `const` written on a pack is refused above, and
                // the field still has the pack's shape.
                field.kind = isPackParam(pair)        ? camel::parse::ast::RuleFieldKind::Pack
                             : pair->has(TK::KwConst) ? camel::parse::ast::RuleFieldKind::Const
                             : isFunction             ? camel::parse::ast::RuleFieldKind::Function
                                                      : camel::parse::ast::RuleFieldKind::Value;
                if (!shape.generic && field.kind != camel::parse::ast::RuleFieldKind::Value) {
                    field.type = typeNode;
                }
                shape.fields.push_back(std::move(field));
            }
        }
        camel::parse::ast::registerRuleMatchShape(name, ref.toString(), std::move(shape));
    }
    int64_t consts = 0;
    if (paired) {
        int bit = 0;
        for (const syn::Node &entry : paired->nodes()) {
            // The bit of a parameter is its position in the table as written; a body formal is a
            // parameter of the rule like the others (it is never `const`), so it takes a
            // position and leaves its bit clear.
            if (entry.is(NK::KeyParamPair)) {
                const auto pair = cst::KeyParamPair(entry);
                if (pair->has(TK::KwConst) && !isPackParam(pair)) {
                    consts |= int64_t{1} << bit;
                }
            }
            ++bit;
        }
    }

    // A `const` parameter is matched by the left side, and the left side is what binds it: the
    // parameter it is declared with is the constant's value in the condition, and the node of
    // that constant is the hidden node parameter the condition takes when the declaration has
    // one. A left side that reads no such name gives the parameter no position to match a
    // constant in, so the declaration is refused here, where it is written: the rule says
    // nothing about the program, and a condition that reaches the node through `node_of` has no
    // node to read -- which is the state the engine's own guards report as an internal error at
    // every match. `consts` is what the rule value carries (`__rule`), and it is read here the
    // same way, so the check covers exactly the parameters the engine treats as constant.
    if (paired) {
        for (const auto pair : paired->all<cst::KeyParamPair>()) {
            if (!pair->has(TK::KwConst) || isPackParam(pair)) {
                // A pack parameter is one run of operands, not one constant to match; the
                // declaration refuses that above, and no second report is asked for here.
                continue;
            }
            const auto ident = pair->get<cst::IdentDef>();
            if (!ident) {
                continue;
            }
            const std::string written(ident->text());
            if (readsDataName(sides[0], written)) {
                continue;
            }
            diags_->of(SemanticDiag::RuleConstParamNotMatched)
                .at(rangeOf(ident->firstToken(), ident->lastToken()))
                .commit(written, name);
        }
    }

    // A `with` parameter of a rule is a compile-time value the rule is specialised by: every
    // function the declaration becomes -- the two sides and the condition -- takes it as a
    // `constas` parameter, so the instance an application makes reads it from a static slot and
    // both sides may write it (design principles 7.4, 7.5). The grammar writes the type of a `with`
    // parameter of a rule, and `constasParams` below reads every pair it writes: a pair without one
    // is the parser's to refuse, not this pass's.
    // `#requires(...)`: the numeric permissions the rule needs (design principles 8.2). The
    // arguments are the names of the standard permission tags, not values: a permission tag is
    // a compile-time fact, so the requirement is checked here, when the rule is compiled, and
    // an argument that names no permission is a located diagnostic rather than a silent pass.
    // The mask is handed to `__rule`, which the rewrite engines compare with the policy (a rule
    // whose requirement is not met is not applied).
    camel::core::sem::PermissionMask needs = 0;
    for (const auto use : context->all<cst::TagUse>()) {
        for (const auto tagRef : use->all<cst::TagRef>()) {
            const auto ident = tagRef->get<cst::IdentRef>();
            const std::string written(ident->text());
            if (written != "requires") {
                diags_->of(SemanticDiag::RuleTagNotRequires)
                    .at(rangeOf(ident->firstToken(), ident->lastToken()))
                    .commit(written);
                continue;
            }
            const syn::TokenBuffer &tokens = context.tree()->tokens();
            const size_t begin             = tagRef->firstToken().index();
            const size_t end               = tagRef->lastToken().index();
            size_t argCount                = 0;
            const auto resolve             = [&](size_t first, size_t last) {
                while (first <= last && syn::isTrivia(tokens[first].kind)) {
                    ++first;
                }
                while (last >= first && last != SIZE_MAX && syn::isTrivia(tokens[last].kind)) {
                    --last;
                }
                if (first > last || last == SIZE_MAX) {
                    return;
                }
                ++argCount;
                std::string name;
                for (size_t i = first; i <= last; ++i) {
                    if (!syn::isTrivia(tokens[i].kind)) {
                        name += tokens.text(i);
                    }
                }
                camel::core::sem::PermissionMask permission =
                    camel::core::tag::permissionOfName(name);
                if (permission == 0) {
                    // A group this program declares (`tag fast = [reassociate, contract]`):
                    // its declaration is not in the core's registry, so it is expanded here.
                    permission = programPermissionOf(name);
                }
                if (permission != 0) {
                    needs = static_cast<camel::core::sem::PermissionMask>(needs | permission);
                    return;
                }
                const auto at = rangeOf(
                    syn::TokenRef(context.tree(), first),
                    syn::TokenRef(context.tree(), last));
                // `#requires` names the core's permission tags; a name that is not one (a typo,
                // or a tag of the program that grants no permission) is reported here, at the
                // argument, with the list of the permissions that can be named.
                diags_->of(SemanticDiag::TagNotAPermission).at(at).commit(name);
            };
            bool inArguments = false;
            size_t argFrom   = 0;
            for (size_t i = begin; i <= end; ++i) {
                if (syn::isTrivia(tokens[i].kind)) {
                    continue;
                }
                const std::string_view text = tokens.text(i);
                if (!inArguments) {
                    if (text == "(") {
                        inArguments = true;
                        argFrom     = i + 1;
                    }
                    continue;
                }
                if (text == ")") {
                    resolve(argFrom, i == 0 ? 0 : i - 1);
                    inArguments = false;
                } else if (text == ",") {
                    resolve(argFrom, i == 0 ? 0 : i - 1);
                    argFrom = i + 1;
                }
            }
            if (!inArguments && argCount == 0) {
                // `#requires` without any argument requires nothing, which is never
                // what was meant, so say how many arguments the form takes.
                diags_->of(SemanticDiag::TagArgumentCount)
                    .at(rangeOf(tagRef->firstToken(), tagRef->lastToken()))
                    .commit("requires", "1", "0");
            }
        }
    }

    if (!ruleImportAdded_ && typeParams.empty()) {
        ruleImportAdded_ = true;
        auto import_     = std::make_shared<ImportLoad>();
        import_->setTokenRange(extractTokenRangeFromContext(context));
        import_->setPath("rewrite");
        import_->setRefs({Reference("__rule")});
        imports_.push_back(import_);
    }

    // The rule's `with` parameters as the `constas` parameters of every function the declaration
    // becomes: same names, same declared types, in the order they are written, ahead of the rule's
    // own parameters. A `constas` parameter is a compile-time value, so it is no port of a side:
    // the ports stay the rule's own parameters, and the value an application binds is read from the
    // instance's static slot (design principles 7.4, 7.5).
    const auto constasParams = [&](node_ptr_t ownParams) {
        node_ptr_t list = createNodeAs<RepeatedLoad>("NamedPair");
        setNodeTokenRangeByContext(list, context);
        if (withParams) {
            for (const auto pair : withParams->get<cst::PairedParams>()->all<cst::KeyParamPair>()) {
                const auto ident = pair->get<cst::IdentDef>();
                if (!ident || !pair->type()) {
                    continue;
                }
                node_ptr_t named = createNodeAs<NamedPairLoad>(
                    Reference(std::string(ident->text())),
                    false,
                    false,
                    false,
                    true);
                setNodeTokenRangeByContext(named, pair);
                *named << any2node(visitType(pair->type()));
                node_ptr_t noDefault = createNodeAs<OptionalLoad>("DataExpr");
                setNodeTokenRangeByContext(noDefault, pair);
                *named << noDefault;
                *list << named;
            }
        }
        // The rule's own parameters follow the `with` ones. They come from `ownParams`, a list
        // the caller builds to hand them over and keeps nothing else of, so each one is taken
        // out of it before it is attached: a node belongs to the container that lists it and to
        // no other (tree.h, `operator<<`), and the pair `visitPairedParams` attached to
        // `ownParams` still has that list as its parent here.
        while (!ownParams->empty()) {
            *list << ownParams->takeAt(0);
        }
        return list;
    };

    // The type parameters the rule writes *anywhere* -- its parameter list, its left side, its
    // right side, its condition. A rule's head is written once, but the sides are three
    // declarations of the compiler's making, so a name the user writes on the right is absent from
    // the left: the unused-parameter check reads one declaration's own signature, and `rule
    // mul_tensor_t::<T, X, W>(x: X, w: W) { mul_tensor(x, w) => (ct: T[...]) => … }` names `T`
    // only in the right side's cotangent. A pack type parameter may be written only in the rule's
    // own parameters (`...xs: ...P`), which no side's signature repeats. What the rule uses is the
    // union, read here from the rule's own tokens, and carried to every side.
    std::vector<std::string> writtenAcrossTheRule;
    {
        const syn::TokenBuffer &tokens = context.tree()->tokens();
        const auto writesName          = [&](syn::Node node, const std::string &name) {
            if (!node) {
                return false;
            }
            // Token *indices*, not byte offsets: `begin()`/`end()` are offsets into the source.
            const uint32_t first = node->firstToken().index();
            const uint32_t last  = node->lastToken().index();
            for (uint32_t i = first; i <= last && i < tokens.size(); ++i) {
                if (!syn::isTrivia(tokens[i].kind) && tokens.text(i) == name) {
                    return true;
                }
            }
            return false;
        };
        for (const std::string &name : typeParams) {
            if (writesName(params, name) || writesName(sides[0], name) ||
                writesName(sides[1], name) || writesName(when, name)) {
                writtenAcrossTheRule.push_back(name);
            }
        }
    }
    // One side as a function of the rule's parameters: `func name__<side>(params) => expr`. A side
    // is read as a pattern the engine matches and rebuilds with, so its ports are the rule's own
    // parameters; a `with` parameter is a `constas` parameter of it, which the instance reads from
    // a static slot, and either side may write it (design principles 7.5).
    //
    // An action block is not read as a pattern and not called with the values a match bound: the
    // engine hands it the nodes of the draft being rewritten. Its parameters are the rule's value
    // parameters as `graph::Node<T>`, a `const` parameter as its value, and the names the left
    // `let`s give the matched value as `graph::Node` -- the nodes the condition's parameters are.
    const bool leftStatements  = isStatementBlock(sides[0]);
    const bool rightStatements = isStatementBlock(sides[1]);
    const std::vector<std::string> actionAliases =
        actionRhs ? leftRootAliases(sides[0]) : std::vector<std::string>{};
    // The right side's `static loop` or `static for` accepts a rule parameter as its walked shape
    // only when the parameter is a compile-time value of the instance: the side is a function of
    // its parameters when it is written, and `const k` (or any parameter the step takes its rounds
    // from) is a `constas` of that side, while the left side still matches the parameter. Such a
    // rule's right side is a template, instantiated at application with the value the left side
    // matched.
    std::set<std::string> rhsBoundNames;
    if (!actionRhs) {
        std::set<std::string> writtenParams;
        if (params) {
            for (const auto pair : params->get<cst::PairedParams>()->all<cst::KeyParamPair>()) {
                const auto ident = pair->get<cst::IdentDef>();
                if (ident) {
                    writtenParams.insert(std::string(ident->text()));
                }
            }
        }
        collectStaticBoundNames(sides[1], writtenParams, rhsBoundNames);
        if (params) {
            for (const auto pair : params->get<cst::PairedParams>()->all<cst::KeyParamPair>()) {
                const auto ident = pair->get<cst::IdentDef>();
                if (!ident) {
                    continue;
                }
                const std::string name = std::string(ident->text());
                if (rhsBoundNames.count(name) != 0 && !pair->type()) {
                    // A parameter without a written type cannot be a compile-time value of the
                    // side; the loop's own refusal names the sequence when the body is built.
                    rhsBoundNames.erase(name);
                }
            }
        }
    }
    const auto constValueParam = [](cst::KeyParamPair pair) {
        return static_cast<bool>(pair->has(TK::KwConst)) && static_cast<bool>(pair->type());
    };
    // The parameters of a right side whose `static loop` reads a rule parameter: the `with` values
    // first, then the value of each parameter the loop takes its rounds from as a `constas`, then
    // the rule's parameters as before. The ports stay the parameters of the left side in the same
    // order, so a match binds the same positions; the right side's face of the loop's bound is the
    // `constas`, which an instance of the rule reads from the binding its application gives.
    const auto constasParamsWith = [&](node_ptr_t ownParams) {
        // The own parameters keep their order and types; the one a bound name takes out of the
        // right side's face of the rule stays a port under a name of its own, so the ports line up
        // with the left side's. The right side reads the name as the `constas` added above it.
        node_ptr_t normal = createNodeAs<RepeatedLoad>("NamedPair");
        setNodeTokenRangeByContext(normal, context);
        while (!ownParams->empty()) {
            node_ptr_t pair         = ownParams->takeAt(0);
            const auto named        = pair->loadAs<NamedPairLoad>();
            const std::string param = named->getRef().ident();
            if (rhsBoundNames.count(param) != 0) {
                node_ptr_t renamed = createNodeAs<NamedPairLoad>(
                    Reference(param + "__slot"),
                    named->isVar(),
                    named->isConst(),
                    named->isRest(),
                    named->isConstas());
                renamed->load()->setTokenRange(pair->load()->tokenRange());
                renamed->load()->setOrigin(pair->load()->origin());
                while (!pair->empty()) {
                    *renamed << pair->takeAt(0);
                }
                *normal << renamed;
                continue;
            }
            *normal << pair;
        }
        node_ptr_t list = createNodeAs<RepeatedLoad>("NamedPair");
        setNodeTokenRangeByContext(list, context);
        if (withParams) {
            for (const auto pair : withParams->get<cst::PairedParams>()->all<cst::KeyParamPair>()) {
                const auto ident = pair->get<cst::IdentDef>();
                if (!ident || !pair->type()) {
                    continue;
                }
                node_ptr_t named = createNodeAs<NamedPairLoad>(
                    Reference(std::string(ident->text())),
                    false,
                    false,
                    false,
                    true);
                setNodeTokenRangeByContext(named, pair);
                *named << any2node(visitType(pair->type()));
                node_ptr_t noDefault = createNodeAs<OptionalLoad>("DataExpr");
                setNodeTokenRangeByContext(noDefault, pair);
                *named << noDefault;
                *list << named;
            }
        }
        if (params) {
            for (const auto pair : paired->all<cst::KeyParamPair>()) {
                const auto ident = pair->get<cst::IdentDef>();
                if (!ident) {
                    continue;
                }
                const std::string name = std::string(ident->text());
                if (rhsBoundNames.count(name) == 0 || !pair->type()) {
                    continue;
                }
                node_ptr_t bound =
                    createNodeAs<NamedPairLoad>(Reference(name), false, false, false, true);
                setNodeTokenRangeByContext(bound, pair);
                *bound << any2node(visitType(pair->type()));
                node_ptr_t noDefault = createNodeAs<OptionalLoad>("DataExpr");
                setNodeTokenRangeByContext(noDefault, pair);
                *bound << noDefault;
                *list << bound;
            }
        }
        while (!normal->empty()) {
            *list << normal->takeAt(0);
        }
        return list;
    };
    // A rule's parameter as the condition and the action block read it: the declaration's type is
    // the type of the value the node stands for, so the parameter is a node whose value type is
    // that type (`x: T` is `Node<T>`, `x: int` is `Node<int>`), and a parameter written without a
    // type is a node whose value type the declaration does not state (design principles 7.9).
    const auto nodeParamType = [&](cst::KeyParamPair at) -> node_ptr_t {
        if (!at->type()) {
            node_ptr_t bare = createNodeAs<RefTypeLoad>(Reference("Node"));
            setNodeTokenRangeByContext(bare, at);
            return bare;
        }
        node_ptr_t applied = createNodeAs<SpecTypeLoad>();
        setNodeTokenRangeByContext(applied, at);
        node_ptr_t arguments = createNodeAs<RepeatedLoad>("TypeOrData");
        setNodeTokenRangeByContext(arguments, at);
        *arguments << any2node(visitType(at->type()));
        node_ptr_t head = createNodeAs<RefTypeLoad>(Reference("Node"));
        setNodeTokenRangeByContext(head, at);
        *applied << head << arguments;
        return applied;
    };
    // A pack parameter as the condition reads it: the array of the nodes its run matched
    // (`Node[]`, graph.cn.md 3.1). The condition's own parameters are the rule's parameters -- the
    // pack one as that array -- and the runtime hands the run of node handles to it as one array
    // value; the sides, which match one port per member, expand the pack into its members instead.
    const auto packNodeParamType = [&](const std::string &, cst::KeyParamPair at) -> node_ptr_t {
        node_ptr_t node = createNodeAs<RefTypeLoad>(Reference("Node"));
        setNodeTokenRangeByContext(node, at);
        node_ptr_t array = createNodeAs<ArrayTypeLoad>(std::vector<DimGroup>(1));
        setNodeTokenRangeByContext(array, at);
        *array << node;
        return array;
    };
    // The rule's own parameters as its sides take them: a pack parameter written `...xs: ...P` is
    // the sides' named expand parameter `xs: ...P`. A rule side is matched one port per operand,
    // so the pack's type expands, when the instance is made, into one ordinary parameter per
    // member of `P` in the place it was written (`graph.cn.md` 3.1, `rules.cn.md` section 2); the
    // body's name `xs` is the tuple of those parameters. A rest parameter that names no pack type
    // was refused above; it is written as an ordinary `Node` parameter as well, so the
    // declaration is read on and reported once.
    // The declared pack type parameter a written parameter's type is (`...P`), read from the
    // tree the parse builder made: empty when the parameter is not written as a pack of one of the
    // rule's pack type parameters. The declaration's own check above reported those; the sides
    // write them as an ordinary `Node` parameter so the declaration is read on and reported once.
    const auto astPackTypeParam = [&](const node_ptr_t &pair) -> std::string {
        if (pair == nullptr || pair->empty() || pair->at(0) == nullptr ||
            pair->at(0)->type() != AST::LoadType::Type) {
            return {};
        }
        const auto writtenType = pair->at(0)->loadAs<AST::TypeLoad>();
        if (writtenType == nullptr || writtenType->typeType() != AST::TypeType::Expr) {
            return {};
        }
        const auto expand = std::dynamic_pointer_cast<AST::TypeExprLoad>(writtenType);
        if (expand == nullptr || expand->op() != AST::TypeOp::Pack || pair->at(0)->empty()) {
            return {};
        }
        const node_ptr_t inner = pair->at(0)->at(0);
        if (inner == nullptr || inner->type() != AST::LoadType::Type) {
            return {};
        }
        const auto writtenInner = inner->loadAs<AST::TypeLoad>();
        if (writtenInner == nullptr) {
            return {};
        }
        const auto ref = std::dynamic_pointer_cast<AST::RefTypeLoad>(writtenInner);
        if (ref == nullptr) {
            return {};
        }
        const std::string writtenName = ref->ref().toString();
        return std::find(packTypeParams.begin(), packTypeParams.end(), writtenName) !=
                       packTypeParams.end()
                   ? writtenName
                   : std::string();
    };
    const auto packExpandedOwnParams = [&]() -> node_ptr_t {
        node_ptr_t list = createNodeAs<RepeatedLoad>("NamedPair");
        setNodeTokenRangeByContext(list, context);
        if (!params) {
            return list;
        }
        // The pairs come from `written`, a list this lambda only reads from: a node belongs to the
        // container that lists it and to no other (tree.h, `operator<<`), so each pair is taken
        // out of `written` before it is attached to `list` or `expanded`, and the type node a
        // pack's expanded pair reuses is taken out of its pair before it is attached again.
        const node_ptr_t written = any2node(visitParentParams(params));
        while (!written->empty()) {
            const node_ptr_t pair          = written->takeAt(0);
            const auto named               = pair->loadAs<NamedPairLoad>();
            const std::string packTypeName = astPackTypeParam(pair);
            // A pack is the parameter table's rest form (`...xs: ...P`) or a parameter of a pack
            // type (`const xs: ...P`, refused above): both are a run of arguments on the sides and
            // become that many ordinary parameters when the instance is made.
            if (!named->isRest() && packTypeName.empty()) {
                *list << pair;
                continue;
            }
            node_ptr_t expanded =
                createNodeAs<NamedPairLoad>(named->getRef(), named->isVar(), false, false, false);
            expanded->load()->setTokenRange(pair->load()->tokenRange());
            expanded->load()->setOrigin(pair->load()->origin());
            if (!packTypeName.empty() && !pair->empty()) {
                *expanded << pair->takeAt(0);
            } else {
                node_ptr_t node = createNodeAs<RefTypeLoad>(Reference("Node"));
                setNodeTokenRangeByContext(node, context);
                *expanded << node;
            }
            node_ptr_t noDefault = createNodeAs<OptionalLoad>("DataExpr");
            setNodeTokenRangeByContext(noDefault, context);
            *expanded << noDefault;
            *list << expanded;
        }
        return list;
    };
    const auto actionParams = [&]() -> node_ptr_t {
        node_ptr_t list = createNodeAs<RepeatedLoad>("NamedPair");
        setNodeTokenRangeByContext(list, context);
        if (params) {
            for (const auto pair : paired->all<cst::KeyParamPair>()) {
                const auto ident = pair->get<cst::IdentDef>();
                if (!ident) {
                    continue;
                }
                node_ptr_t named = createNodeAs<NamedPairLoad>(
                    Reference(std::string(ident->text())),
                    false,
                    false);
                setNodeTokenRangeByContext(named, pair);
                // A parameter written without a type is a node whose value type the declaration
                // does not state, as it is in the condition: `nodeParamType` answers bare `Node`.
                node_ptr_t paramType =
                    constValueParam(pair) ? any2node(visitType(pair->type())) : nodeParamType(pair);
                *named << paramType << createNodeAs<OptionalLoad>("DataExpr");
                *list << named;
            }
        }
        for (const std::string &alias : actionAliases) {
            node_ptr_t named = createNodeAs<NamedPairLoad>(Reference(alias), false, false);
            setNodeTokenRangeByContext(named, context);
            node_ptr_t paramType = createNodeAs<RefTypeLoad>(Reference("Node"));
            setNodeTokenRangeByContext(paramType, context);
            *named << paramType << createNodeAs<OptionalLoad>("DataExpr");
            *list << named;
        }
        return list;
    };
    // The rule's two sides are where a body variable is a placement: writing `e` there places the
    // piece of code the body formal declares, its entries connected to the bindings of their
    // names where the placement stands (`e where s = ...` substitutes some of them), and the
    // placement is built as the call of the function value that means (graph.cn.md 3.6,
    // graph-editing design 2.4). So `bodyVars_` holds the body formals, and the current value
    // scope the rule's own parameters, while a side is built. The condition is not a placement:
    // there a body variable is the function value itself (`size(e)`, `commute(e, f)`), it is
    // never a body variable at all, and `bodyVars_` is empty while it is built.
    const auto beginSideBodyVars = [&]() {
        bodyVars_.clear();
        for (const auto &bodyParam : bodyParams) {
            BodyVarDecl decl;
            const auto ident = bodyParam->get<cst::IdentDef>();
            decl.name        = ident ? std::string(ident->text()) : std::string();
            if (const auto entries = bodyParam->get<cst::ParentParams>()) {
                if (const auto pairs = entries->get<cst::PairedParams>()) {
                    for (const auto entry : pairs->all<cst::KeyParamPair>()) {
                        const auto entryIdent = entry->get<cst::IdentDef>();
                        if (entryIdent) {
                            decl.entries.emplace_back(entryIdent->text());
                        }
                    }
                }
            }
            bodyVars_.push_back(std::move(decl));
        }
        pushValueScope();
        bodyVarScopeBase_ = valueScopes_.size();
        if (paired) {
            for (const auto pair : paired->all<cst::KeyParamPair>()) {
                if (const auto ident = pair->get<cst::IdentDef>()) {
                    bindValueName(std::string(ident->text()));
                }
            }
        }
        if (withParams) {
            for (const auto pair : withParams->get<cst::PairedParams>()->all<cst::KeyParamPair>()) {
                if (const auto ident = pair->get<cst::IdentDef>()) {
                    bindValueName(std::string(ident->text()));
                }
            }
        }
    };
    const auto endSideBodyVars = [&]() {
        popValueScope();
        bodyVars_.clear();
        bodyVarScopeBase_ = 0;
    };
    const auto side = [&](const std::string &suffix,
                          RuleSide sideKind,
                          syn::Node expr,
                          bool statementBlock,
                          bool action,
                          bool boundRhs) {
        const Reference sideRef = qualifyRef(Reference(name + suffix));
        node_ptr_t funcTypeNode = createNodeAs<FuncTypeLoad>();
        setNodeTokenRangeByContext(funcTypeNode, context);
        unwrapNodeAs<FuncTypeLoad>(funcTypeNode)->setTypeParams(typeParamDecls);
        unwrapNodeAs<FuncTypeLoad>(funcTypeNode)
            ->setTypeParamsWrittenElsewhere(writtenAcrossTheRule);
        *funcTypeNode << createNodeAs<RepeatedLoad>("NamedPair");
        if (action) {
            *funcTypeNode << actionParams();
        } else {
            node_ptr_t ownParams = packExpandedOwnParams();
            *funcTypeNode << (boundRhs ? constasParamsWith(ownParams) : constasParams(ownParams));
        }
        node_ptr_t typeOptNode = createNodeAs<OptionalLoad>("Type");
        setNodeTokenRangeByContext(typeOptNode, context);
        *funcTypeNode << typeOptNode;

        node_ptr_t funcNode = createNodeAs<FuncDataLoad>(sideRef);
        setNodeTokenRangeByContext(funcNode, context);
        *funcNode << funcTypeNode;
        beginSideBodyVars();
        node_ptr_t sideBody = any2node(visitBlockExpr(expr));
        endSideBodyVars();
        if (expr.is(NK::StmtBlock) || expr.is(NK::EditActionExpr)) {
            // A side written as a block is a `sync` block, so the statements the pattern reader
            // takes are the chain the engine reads its writing order from. The rule's semantics
            // still orders accesses only where they conflict (principle 11.2); the chain is the
            // reader's. A block of one expression has no earlier statement and still reads as the
            // expression rule it was. An action block is a `sync` block for the same reason: its
            // statements are the engine's operations, in the order they are written.
            unwrapNodeAs<StmtBlockLoad>(sideBody)->sync();
        }
        *funcNode << sideBody;

        node_ptr_t funcDeclNode = createNodeAs<FuncDeclLoad>(sideRef);
        unwrapNodeAs<FuncDeclLoad>(funcDeclNode)->setRuleSide(sideKind);
        *funcDeclNode << funcNode;
        setNodeTokenRangeByContext(funcDeclNode, context);
        return funcDeclNode;
    };
    if (actionRhs) {
        // The action block's own parameters are the draft's nodes (`Node<T>` for a value parameter,
        // `Node` for an alias of the matched root): the type is the one `graph` exports by name, as
        // the condition's node parameters are. The names the block reads by bare name (`eval`,
        // `erase`, `order`, `Node`) are the graph module's through the block's head, so the module
        // is imported for the type alone here.
        bool nodeImported = false;
        for (const auto &imported : imports_) {
            if (!imported->hasPath() || imported->getPath() != "graph") {
                continue;
            }
            for (const Reference &ref : imported->refs()) {
                if (ref.toString() == "Node") {
                    nodeImported = true;
                    break;
                }
            }
            if (nodeImported) {
                break;
            }
        }
        if (!nodeImported) {
            auto graphImport = std::make_shared<ImportLoad>();
            graphImport->setTokenRange(extractTokenRangeFromContext(context));
            graphImport->setPath("graph");
            graphImport->setRefs({Reference("Node")});
            imports_.push_back(graphImport);
        }
    }
    node_ptr_t lhsFunc = side("__lhs", RuleSide::Left, sides[0], leftStatements, false, false);
    node_ptr_t rhsFunc = side(
        "__rhs",
        RuleSide::Right,
        sides[1],
        rightStatements,
        actionRhs,
        !rhsBoundNames.empty());

    // A condition is a fourth function of the same parameters: `func name__when(params) => expr`.
    // A parameter that is not `const` is a node of the draft being rewritten (`graph::Node`); a
    // `const` one is the constant's value, of the type it was declared with (rewrite design 2
    // (second version) 1), so the guard is written on the value
    // and needs neither `constant(node, sample)` nor the `match … case null` layers around it.
    node_ptr_t whenFunc;
    if (when) {
        // The condition of this rule is being built: `node_of(c)` is read here and nowhere else
        // and the name of the rule is what
        // a refusal names.
        ruleWhenName_     = name;
        bool nodesUsed = false;
        if (params) {
            for (const auto pair : paired->all<cst::KeyParamPair>()) {
                nodesUsed = nodesUsed || !constValueParam(pair);
            }
        }
        if (!whenImportAdded_ && typeParams.empty()) {
            whenImportAdded_   = true;
            auto rewriteImport = std::make_shared<ImportLoad>();
            rewriteImport->setTokenRange(extractTokenRangeFromContext(context));
            rewriteImport->setPath("rewrite");
            rewriteImport->setRefs({Reference("__rule_when")});
            imports_.push_back(rewriteImport);
        }
        if (nodesUsed && !whenNodeImportAdded_) {
            whenNodeImportAdded_ = true;
            auto graphImport     = std::make_shared<ImportLoad>();
            graphImport->setTokenRange(extractTokenRangeFromContext(context));
            graphImport->setPath("graph");
            graphImport->setRefs({Reference("Node")});
            imports_.push_back(graphImport);
        }
        const Reference whenRef = qualifyRef(Reference(name + "__when"));
        // The hidden node parameter of every `const` parameter (the rule on
        // `rule_when_const_node`: "条件函数按 `const` 形参追加隐藏的节点形参，构建期把
        // `node_of(c)` 换成它；不引入新类型"). The condition takes the rule's parameters first,
        // in the order they are written, and then one node per `const` parameter, in the same
        // order. `node_of(c)` becomes the name of that parameter, and the map is what refuses a
        // name that is not one of this rule's own `const` parameters.
        std::vector<std::string> whenNodeNames;
        // Each hidden parameter is the node of a `const` parameter, so its value type is the
        // declared type of that parameter (`node_of(c)` with `const c: int` is a `Node<int>`).
        std::vector<std::pair<std::string, syn::Node>> whenNodeTypes;
        if (params) {
            for (const auto pair : paired->all<cst::KeyParamPair>()) {
                if (constValueParam(pair) && !isPackParam(pair)) {
                    whenNodeNames.emplace_back(
                        std::string(pair->get<cst::IdentDef>()->text()) + "__node");
                    whenNodeTypes.emplace_back(whenNodeNames.back(), pair->type());
                }
            }
        }
        for (const std::string &nodeName : whenNodeNames) {
            ruleWhenNodeParams_.emplace(nodeName.substr(0, nodeName.size() - 6), nodeName);
        }
        node_ptr_t whenParams = createNodeAs<RepeatedLoad>("NamedPair");
        setNodeTokenRangeByContext(whenParams, context);
        if (params) {
            for (const syn::Node &entry : paired->nodes()) {
                if (entry.is(NK::BodyParam)) {
                    // A body variable in the condition is the function value the formal denotes
                    // (`size(e)` is the one-argument `size::<F>(f: F) when is_function::<F>()`,
                    // `commute(e, f)` the commutation of two regions): no node parameter is made
                    // for it, and its type is the function type of its entries and value.
                    *whenParams << any2node(visitBodyParam(cst::BodyParam(entry)));
                    continue;
                }
                const auto pair  = cst::KeyParamPair(entry);
                node_ptr_t named = createNodeAs<NamedPairLoad>(
                    Reference(std::string(pair->get<cst::IdentDef>()->text())),
                    false,
                    false);
                setNodeTokenRangeByContext(named, pair);
                node_ptr_t paramType;
                if (const std::string packName = packTypeNameOf(pair); !packName.empty()) {
                    paramType = packNodeParamType(packName, pair);
                } else if (constValueParam(pair)) {
                    paramType = any2node(visitType(pair->type()));
                } else {
                    paramType = nodeParamType(pair);
                }
                *named << paramType << createNodeAs<OptionalLoad>("DataExpr");
                *whenParams << named;
            }
        }
        for (const auto &[nodeName, nodeValueType] : whenNodeTypes) {
            node_ptr_t named = createNodeAs<NamedPairLoad>(Reference(nodeName), false, false);
            setNodeTokenRangeByContext(named, context);
            node_ptr_t paramType;
            if (nodeValueType) {
                paramType = createNodeAs<SpecTypeLoad>();
                setNodeTokenRangeByContext(paramType, context);
                node_ptr_t arguments = createNodeAs<RepeatedLoad>("TypeOrData");
                setNodeTokenRangeByContext(arguments, context);
                *arguments << any2node(visitType(nodeValueType));
                node_ptr_t head = createNodeAs<RefTypeLoad>(Reference("Node"));
                setNodeTokenRangeByContext(head, context);
                *paramType << head << arguments;
            } else {
                paramType = createNodeAs<RefTypeLoad>(Reference("Node"));
                setNodeTokenRangeByContext(paramType, context);
            }
            *named << paramType << createNodeAs<OptionalLoad>("DataExpr");
            *whenParams << named;
        }
        node_ptr_t whenType = createNodeAs<FuncTypeLoad>();
        setNodeTokenRangeByContext(whenType, when);
        unwrapNodeAs<FuncTypeLoad>(whenType)->setTypeParams(typeParamDecls);
        // A type parameter written in the sides or the parameters is written across the rule: the
        // condition reads it there even when its own signature never names it (a pack written only
        // as `...xs: ...P` reaches the condition as `Node[]`), so it is not an unused variable.
        unwrapNodeAs<FuncTypeLoad>(whenType)->setTypeParamsWrittenElsewhere(writtenAcrossTheRule);
        // The condition is a function of the rule's `with` parameters as the sides are, so it
        // reads them by name (`when m % tile == 0`) and they are `constas` parameters of it too.
        *whenType << createNodeAs<RepeatedLoad>("NamedPair");
        *whenType << constasParams(whenParams);
        node_ptr_t whenResult = createNodeAs<OptionalLoad>("Type");
        node_ptr_t boolType   = createNodeAs<RefTypeLoad>(Reference("bool"));
        setNodeTokenRangeByContext(boolType, when);
        *whenResult << boolType;
        *whenType << whenResult;
        node_ptr_t whenData = createNodeAs<FuncDataLoad>(whenRef);
        setNodeTokenRangeByContext(whenData, when);
        *whenData << whenType << any2node(visitBlockExpr(when));
        // `node_of` reaches a node only here, in the condition of the rule it belongs to: the two
        // sides and every other condition of the program meet an empty map and are refused.
        ruleWhenNodeParams_.clear();
        ruleWhenName_.clear();
        whenFunc = createNodeAs<FuncDeclLoad>(whenRef);
        unwrapNodeAs<FuncDeclLoad>(whenFunc)->setRuleSide(RuleSide::Condition);
        setNodeTokenRangeByContext(whenFunc, when);
        *whenFunc << whenData;
    }

    // let name = __rule('name', twoWay, needs, consts, name__lhs, name__rhs)
    const auto literal = [&](LiteralType type, const std::string &text) {
        node_ptr_t literalNode = createNodeAs<LiteralLoad>(Literal(type, text));
        setNodeTokenRangeByContext(literalNode, context);
        return literalNode;
    };
    const auto reference = [&](const std::string &text) {
        node_ptr_t refNode = createNodeAs<RefDataLoad>(Reference(text));
        setNodeTokenRangeByContext(refNode, context);
        return refNode;
    };
    // One side as the maker takes it: the name of the side's function; or, for the condition, which
    // is a function of the rule's `with` parameters, that name with the parameters bound
    // (`name__when<tile>`), the partial application of the condition. The condition is called by
    // the engine with the values its function value carries, so the value reaches it there, while
    // the two sides are patterns and take the rule's parameters alone.
    node_ptr_t args = createNodeAs<RepeatedLoad>("Data");
    setNodeTokenRangeByContext(args, context);
    *args << literal(LiteralType::String, name);
    *args << literal(LiteralType::Boolean, twoWay ? "true" : "false");
    *args << literal(LiteralType::Integer, std::to_string(needs));
    *args << literal(LiteralType::Integer, std::to_string(consts));
    *args << reference(name + "__lhs");
    *args << reference(name + "__rhs");
    std::string makerName = "__rule";
    if (whenFunc) {
        *args << reference(name + "__when");
        makerName = "__rule_when";
    }
    // An action rule is marked after its sides (and condition): the engine runs its right side as a
    // block over the draft and does not read it as a pattern. A rule with type or `with` parameters
    // is instantiated from the templates of both sides and never takes the mark (refused above).
    if (actionRhs && typeParams.empty() && !withParams) {
        *args << literal(LiteralType::Boolean, "true");
    }
    // A rule that is instantiated -- one whose head declares type parameters, or whose `with`
    // parameters the instance is specialised by -- has no function values to give: its functions
    // are templates (a generic function is instantiated where it is called, and a function of a
    // `constas` parameter has no value either). The builder gives the maker the key of the module
    // that declares the rule, between `consts` and the sides, and the values bound to the `with`
    // parameters follow them, so the rule value is a `Rule` of the values it was bound to (design
    // principles 7.4, 7.5).
    // A right side whose `static loop` takes its rounds from a rule parameter is a template as
    // well, even when the rule has no type or `with` parameters: its right side is a function of
    // the matched value, so the rule value is made by a maker that is given its module and the
    // side is made again for the binding its application gives.
    const bool boundRhs     = !rhsBoundNames.empty() && !actionRhs;
    const bool instantiated = !typeParams.empty() || withParams || boundRhs;
    if (instantiated) {
        makerName = "__rule_generic";
        if (!genericRuleImportAdded_) {
            genericRuleImportAdded_ = true;
            auto rewriteImport      = std::make_shared<ImportLoad>();
            rewriteImport->setTokenRange(extractTokenRangeFromContext(context));
            rewriteImport->setPath("rewrite");
            rewriteImport->setRefs({Reference("__rule_generic")});
            imports_.push_back(rewriteImport);
        }
        // The value of each `with` parameter, in the order it is declared: the maker puts them in
        // the rule value, and the instance the engine makes reads them from there.
        if (withParams) {
            for (const auto pair : withParams->get<cst::PairedParams>()->all<cst::KeyParamPair>()) {
                *args << reference(std::string(pair->get<cst::IdentDef>()->text()));
            }
        }
    }
    node_ptr_t call = createNodeAs<ReservedExprLoad>(ReservedDataOp::Call);
    setNodeTokenRangeByContext(call, context);
    *call << reference(makerName) << args << createNodeAs<RepeatedLoad>("NamedData");

    if (withParams) {
        // A rule with `with` parameters is a function of them (design principles 7.5):
        // `with <tile: int> func name(): Rule => __rule_generic('name', ..., name__lhs, name__rhs,
        // tile)`. `name<64>`, the spelling a function's partial application has, calls it and gives
        // the `Rule`; used as it is (`name`), the call is made with the defaults, so a rule whose
        // parameters all have one is a `Rule` value by its name alone.
        if (!ruleTypeImportAdded_) {
            ruleTypeImportAdded_ = true;
            auto ruleImport      = std::make_shared<ImportLoad>();
            ruleImport->setTokenRange(extractTokenRangeFromContext(context));
            ruleImport->setPath("rewrite");
            ruleImport->setRefs({Reference("Rule")});
            imports_.push_back(ruleImport);
        }
        node_ptr_t bindType = createNodeAs<FuncTypeLoad>();
        setNodeTokenRangeByContext(bindType, context);
        unwrapNodeAs<FuncTypeLoad>(bindType)->setTypeParamNames({});
        *bindType << any2node(visitAngledParams(withParams));
        *bindType << createNodeAs<RepeatedLoad>("NamedPair");
        node_ptr_t bindResult = createNodeAs<OptionalLoad>("Type");
        setNodeTokenRangeByContext(bindResult, context);
        node_ptr_t ruleType = createNodeAs<RefTypeLoad>(Reference("Rule"));
        setNodeTokenRangeByContext(ruleType, context);
        *bindResult << ruleType;
        *bindType << bindResult;

        node_ptr_t stmts = createNodeAs<RepeatedLoad>("Stmt");
        setNodeTokenRangeByContext(stmts, context);
        node_ptr_t valueStmt = createNodeAs<ExprStmtLoad>();
        setNodeTokenRangeByContext(valueStmt, context);
        *valueStmt << call;
        *stmts << valueStmt;
        node_ptr_t bindBody = createNodeAs<StmtBlockLoad>();
        setNodeTokenRangeByContext(bindBody, context);
        *bindBody << stmts;

        node_ptr_t bindData = createNodeAs<FuncDataLoad>(ref);
        setNodeTokenRangeByContext(bindData, context);
        *bindData << bindType << bindBody;
        node_ptr_t bindDecl = createNodeAs<FuncDeclLoad>(ref);
        setNodeTokenRangeByContext(bindDecl, context);
        // The function the declaration is written as, not one the program wrote: the graph
        // builder marks its graph, and a use of the name as a value makes the call that binds
        // the parameters instead of a function value (`ruleBindingValueOf`).
        unwrapNodeAs<FuncDeclLoad>(bindDecl)->setRuleBinding();
        *bindDecl << bindData;

        LEAVE("RuleDecl");
        std::vector<node_ptr_t> bound{lhsFunc, rhsFunc};
        if (whenFunc) {
            bound.push_back(whenFunc);
        }
        bound.push_back(bindDecl);
        return bound;
    }

    // A rule without `with` parameters is a module-level value, not a function:
    // `let name = __rule(...)` (rewrite design 2 (second version) 8.5). A value can be held,
    // passed, returned and put in a `Rule[]`; a function that made one could only be called.
    node_ptr_t typeList = createNodeAs<RepeatedLoad>("Type");
    setNodeTokenRangeByContext(typeList, context);
    node_ptr_t dataList = createNodeAs<RepeatedLoad>("Data");
    setNodeTokenRangeByContext(dataList, context);
    *dataList << call;
    node_ptr_t valueDecl = createNodeAs<DataDeclLoad>(false, std::vector<Reference>{ref});
    unwrapNodeAs<DataDeclLoad>(valueDecl)->setDoc(docOf(context));
    setNodeTokenRangeByContext(valueDecl, context);
    *valueDecl << typeList << dataList;
    // The AST tooling reads the binding and the initializer of a declaration; a rule declaration
    // has the same two, under the name of the rule.
    std::vector<camel::source::SemanticPart> parts;
    const auto nameToken = context->get<cst::IdentDef>();
    parts.push_back(semanticPart(
        camel::source::SemanticRole::BindingName,
        nameToken ? deriveAstAnchorOrigin(valueDecl, nameToken, "ast.data.binding")
                  : nodeOrigin(valueDecl),
        0,
        name));
    parts.push_back(semanticPart(
        camel::source::SemanticRole::ValueProducer,
        nodeOrigin(valueDecl->atAs<RepeatedLoad>(1)),
        -1,
        "initializer"));
    registerAstSemanticBundle(valueDecl, std::move(parts));

    LEAVE("RuleDecl");
    std::vector<node_ptr_t> declarations{lhsFunc, rhsFunc};
    if (whenFunc) {
        declarations.push_back(whenFunc);
    }
    declarations.push_back(valueDecl);
    return declarations;
}

/*
factDecl : ('with' angledParams)? 'export'? 'fact' identDef typeParams? parentParams? ':' typeExpr
           'match' logicalOrExpr '{' factCase* '}' factClause*
factCase : 'case' factPattern '=>' dataExpr
factPattern : 'const' identDef (':' typeExpr)? | dataExpr
factClause : IDENTIFIER dataExpr

A fact is compiled to plain functions and one call of `__fact`:

    func depth__initial() => 0
    func depth__join(a0: int, a1: int) => max(a0, a1)
    func depth__case0(c: int) => c                      (a `const` case: the matcher binds the
    func depth__case0_fact(c: int) => 1                  value, not a node)
    func depth__case1(x: int, y: int) => x + y          (a case over the construction: the
    func depth__case1_fact(x: Node, y: Node) => max(depth::<int>(x), depth::<int>(y)) + 1
    func depth(v: Node<int>): int => __fact('depth', depth__initial, depth__join, ...)     matcher
reads it, nothing runs it)

The cases are the engine's clauses: a pattern function carries the shape the matcher reads (its
parameters are the pattern variables, typed `int`; a `const` case declares the type of its
constant), and a fact function computes the fact of a value that matched. `case _`, which must be
the last case, becomes `initial`: what the fact says of a value no other case matched, and what a
value that depends on itself settles on.

Each trailing clause names one binary function, and the fact merges two facts by calling it:
`join` (required) is how the facts of two writings of one value are merged, `meet` how equivalent
writings meet, `widen` accelerates a loop and `narrow` tightens it afterwards. `meet`, `widen` and
`narrow` default to `join`; the first version computes no loop acceleration. A clause is read in a
function of its own, of the fact's type, so that a name of several overloads (or a lambda) is
resolved where the fact's type is known.

The declaration's `with` parameters are the arguments the query is written with
(`depth<8>(x)`, and one with a default may be left out). They are copied onto the query function
and marked `const` there: the compiler must compute the argument, since the argument is part of
which fact this is, and the engine computes and caches one fact per argument. Every function the
declaration becomes carries them as well, so a case or a trailing clause names one and reads the
value: on the query they are `const`, and on the functions the engine calls they are plain
`with` parameters, which the engine fills with the arguments the query was written with.

The head parameters are the parts of a value the query is written on
(`aligned(x, y)` for `fact aligned(a: int, b: int)`), and are `Node` in the generated function; a
parameter whose type the head writes is a node of that value type (`Node<T>`, `Node<int>`), so a
caller's node gives the query its type arguments and a `const` case's constant is the head's type.
A declaration with none is the one-value form (`depth(n)`).

A fact may declare type parameters (`fact range::<T>(v: T): Interval`, rewrite design 7.5): every
function the declaration becomes is generic over them, so an instance of the query is an instance
of all of them at once. The query names them, in the order the declaration writes them, as the
argument after the fact's name; the type arguments of the instance replace that text, and they are
part of which fact this is: two queries at two types are two instances, computed and kept apart.
*/
Value Builder::visitFactDecl(cst::FactDecl context) {
    ENTER("FactDecl");
    // A fact carries facts as tags, never a decorator (design principles 9.1, 9.2).
    for (const auto &funcAnno : context->all<cst::FuncAnno>()) {
        rejectDecoratorOnDeclaration(
            funcAnno,
            "a decorator decorates a function or a block, not a fact declaration; a fact takes "
            "tags");
    }
    if (!factImportAdded_) {
        factImportAdded_   = true;
        auto rewriteImport = std::make_shared<ImportLoad>();
        rewriteImport->setTokenRange(extractTokenRangeFromContext(context));
        rewriteImport->setPath("rewrite");
        rewriteImport->setRefs({Reference("__fact")});
        imports_.push_back(rewriteImport);
        auto graphImport = std::make_shared<ImportLoad>();
        graphImport->setTokenRange(extractTokenRangeFromContext(context));
        graphImport->setPath("graph");
        graphImport->setRefs({Reference("Node")});
        imports_.push_back(graphImport);
    }

    const std::string name = std::string(context->get<cst::IdentDef>()->text());
    const Reference ref    = qualifyRef(Reference(name));
    if (context->has(TK::KwExport)) {
        export_->addRef(ref);
    }
    // The type parameters, as the declaration writes them (`fact range::<T>(v: T)`): every
    // function the declaration becomes is generic over them, and the query names them to the
    // engine so that the instance it is asked for says which types its functions were made at.
    std::vector<std::string> typeParams;
    if (const auto declared = context->get<cst::TypeParams>()) {
        for (const auto ident : declared->all<cst::IdentDef>()) {
            typeParams.emplace_back(ident->text());
        }
    }
    std::string typeParamNames;
    for (const std::string &one : typeParams) {
        typeParamNames += (typeParamNames.empty() ? "" : ",") + one;
    }
    const auto typeExprs = context->types();
    if (typeExprs.size() != 1) {
        // A fact declaration writes the type of the fact after its parameters, and that is the
        // only type it writes here (`fact depth(n): int`): the cases and the `join` all give a
        // value of it (rewrite design 7.5). The declaration that writes none is refused by the
        // parser, where the `:` and its type belong, and a file the parser refused is never given
        // an AST, so no program reaches this; the guard keeps the read below off an empty list.
        ASSERT(false, "a fact declaration with no single type reached the builder");
        LEAVE("FactDecl");
        return Value();
    }
    const syn::Node factType = typeExprs[0];

    std::vector<syn::Node> cases;
    if (const auto body = context->get<cst::FactBody>()) {
        for (const auto each : body->all<cst::FactCase>()) {
            cases.push_back(each);
        }
    }
    // One case takes whatever the others do not, and it is written last: the value of `case _` is
    // also what a value that depends on itself settles on, so every fact needs it (rewrite design
    // 7.5). A body that writes no case at all is the same defect -- the parser asks for a case
    // where the body is empty, before this builder is reached -- and `cases.back()` is only read
    // once there is one.
    const syn::Node lastPattern =
        cases.empty() ? syn::Node() : cases.back()->get<cst::FactPattern>();
    if (!lastPattern || !lastPattern->has(TK::Underscore)) {
        diags_->of(SemanticDiag::FactCaseDefaultMissing)
            .at(rangeOf(context->firstToken()))
            .commit(name);
        LEAVE("FactDecl");
        return Value();
    }
    const syn::Node initialRhs = cases.back()->expr(0);

    // The trailing clauses, as written. Each names one binary function; only `join` is required.
    syn::Node joinClause, meetClause, widenClause, narrowClause;
    for (const auto clause : context->all<cst::FactClause>()) {
        const std::string keyword = clause->tok(TK::Identifier).text();
        const auto exprs          = clause->exprs();
        if (exprs.size() != 1) {
            continue;
        }
        if (keyword == "join") {
            joinClause = exprs[0];
        } else if (keyword == "meet") {
            meetClause = exprs[0];
        } else if (keyword == "widen") {
            widenClause = exprs[0];
        } else if (keyword == "narrow") {
            narrowClause = exprs[0];
        }
    }
    if (!joinClause) {
        // `join` says how the facts of two writings of one value are merged, and it is the one
        // clause that has no default: a fact without it has no value for a value the program
        // wrote two ways (rewrite design 7.5).
        diags_->of(SemanticDiag::FactJoinRequired).at(rangeOf(context->firstToken())).commit(name);
        LEAVE("FactDecl");
        return Value();
    }

    // The `with` parameters, as written. Every function that carries them builds its own copy:
    // an expression tree is not shared between two declarations.
    std::vector<std::string> withNames;
    if (const auto params = context->get<cst::AngledParams>()) {
        if (const auto paired = params->get<cst::PairedParams>()) {
            for (const auto pair : paired->all<cst::KeyParamPair>()) {
                if (pair->get<cst::IdentDef>()) {
                    withNames.push_back(std::string(pair->get<cst::IdentDef>()->text()));
                }
            }
        }
    }
    // The `with` parameters of the declaration, once per function that carries them: an expression
    // tree is not shared between two declarations. On the query function they are `const`, the
    // mark that says "the compiler must compute this argument"; on the functions the engine calls
    // they are plain `with` parameters, because the engine passes the query's arguments to them as
    // the `with` arguments of the call, so a case names one and reads the value.
    const auto withPairs = [&](bool asConstas) {
        std::vector<node_ptr_t> built;
        const auto params = context->get<cst::AngledParams>();
        if (!params) {
            return built;
        }
        const auto paired = params->get<cst::PairedParams>();
        if (!paired) {
            return built;
        }
        for (const auto pair : paired->all<cst::KeyParamPair>()) {
            if (!pair->get<cst::IdentDef>()) {
                continue;
            }
            const std::string paramName(pair->get<cst::IdentDef>()->text());
            node_ptr_t named = createNodeAs<NamedPairLoad>(
                Reference(paramName),
                false,
                /*isConst=*/asConstas,
                false,
                false);
            setNodeTokenRangeByContext(named, context);
            if (pair->type()) {
                *named << any2node(visitType(pair->type()));
            } else {
                node_ptr_t inferNode = createNodeAs<InferTypeLoad>(Reference());
                setNodeTokenRangeByContext(inferNode, pair->get<cst::IdentDef>());
                *named << inferNode;
            }
            node_ptr_t defaultOpt = createNodeAs<OptionalLoad>("DataExpr");
            if (pair->expr()) {
                setNodeTokenRangeByContext(defaultOpt, pair->expr());
                *defaultOpt << any2node(visitExpr(pair->expr()));
            }
            *named << defaultOpt;
            built.push_back(named);
        }
        return built;
    };

    const auto literal = [&](LiteralType type, const std::string &text) {
        node_ptr_t node = createNodeAs<LiteralLoad>(Literal(type, text));
        setNodeTokenRangeByContext(node, context);
        return node;
    };
    const auto reference = [&](const std::string &text) {
        node_ptr_t node = createNodeAs<RefDataLoad>(Reference(text));
        setNodeTokenRangeByContext(node, context);
        return node;
    };
    const auto callOf = [&](node_ptr_t callee, std::vector<node_ptr_t> theArgs) {
        node_ptr_t dataList = createNodeAs<RepeatedLoad>("Data");
        setNodeTokenRangeByContext(dataList, context);
        for (const auto &each : theArgs) {
            *dataList << each;
        }
        node_ptr_t namedList = createNodeAs<RepeatedLoad>("NamedData");
        setNodeTokenRangeByContext(namedList, context);
        node_ptr_t call = createNodeAs<ReservedExprLoad>(ReservedDataOp::Call);
        setNodeTokenRangeByContext(call, context);
        *call << callee << dataList << namedList;
        return call;
    };
    const auto blockOf = [&](node_ptr_t expr) {
        node_ptr_t stmt = createNodeAs<ExprStmtLoad>();
        setNodeTokenRangeByContext(stmt, context);
        *stmt << expr;
        node_ptr_t stmts = createNodeAs<RepeatedLoad>("Stmt");
        setNodeTokenRangeByContext(stmts, context);
        *stmts << stmt;
        node_ptr_t block = createNodeAs<StmtBlockLoad>();
        setNodeTokenRangeByContext(block, context);
        *block << stmts;
        return block;
    };
    const auto makeFunc = [&](const std::string &fname,
                              const std::vector<node_ptr_t> &withParams,
                              const std::vector<std::pair<std::string, node_ptr_t>> &params,
                              node_ptr_t retType,
                              node_ptr_t body) -> node_ptr_t {
        const Reference fnRef = qualifyRef(Reference(fname));
        node_ptr_t funcType   = createNodeAs<FuncTypeLoad>();
        setNodeTokenRangeByContext(funcType, context);
        unwrapNodeAs<FuncTypeLoad>(funcType)->setTypeParamNames(typeParams);
        node_ptr_t withList = createNodeAs<RepeatedLoad>("NamedPair");
        setNodeTokenRangeByContext(withList, context);
        for (const auto &each : withParams) {
            *withList << each;
        }
        *funcType << withList;
        node_ptr_t normParams = createNodeAs<RepeatedLoad>("NamedPair");
        setNodeTokenRangeByContext(normParams, context);
        for (const auto &[pname, ptype] : params) {
            node_ptr_t named = createNodeAs<NamedPairLoad>(Reference(pname), false, false);
            setNodeTokenRangeByContext(named, context);
            *named << ptype << createNodeAs<OptionalLoad>("DataExpr");
            *normParams << named;
        }
        *funcType << normParams;
        node_ptr_t returnType = createNodeAs<OptionalLoad>("Type");
        setNodeTokenRangeByContext(returnType, context);
        *returnType << retType;
        *funcType << returnType;
        node_ptr_t funcData = createNodeAs<FuncDataLoad>(fnRef);
        setNodeTokenRangeByContext(funcData, context);
        *funcData << funcType << body;
        node_ptr_t decl = createNodeAs<FuncDeclLoad>(fnRef);
        setNodeTokenRangeByContext(decl, context);
        *decl << funcData;
        return decl;
    };
    const auto typeOf  = [&](syn::Node node) { return any2node(visitType(node)); };
    const auto refType = [&](const std::string &typeName) {
        node_ptr_t node = createNodeAs<RefTypeLoad>(Reference(typeName));
        setNodeTokenRangeByContext(node, context);
        return node;
    };

    std::vector<node_ptr_t> declarations;
    declarations.push_back(makeFunc(
        name + "__initial",
        withPairs(false),
        {},
        typeOf(factType),
        any2node(visitBlockExpr(initialRhs))));
    // One function per clause: it calls the function the clause names, of the fact's type, so that
    // a name with several overloads is resolved where the type is known.
    const auto mergeFunc = [&](const std::string &suffix, syn::Node clause) -> node_ptr_t {
        std::vector<std::pair<std::string, node_ptr_t>> params = {
            {"a0", typeOf(factType)},
            {"a1", typeOf(factType)}};
        node_ptr_t callee = any2node(visitExpr(clause));
        node_ptr_t body   = blockOf(callOf(callee, {reference("a0"), reference("a1")}));
        return makeFunc(name + suffix, withPairs(false), params, typeOf(factType), body);
    };
    declarations.push_back(mergeFunc("__join", joinClause));
    if (meetClause) {
        declarations.push_back(mergeFunc("__meet", meetClause));
    }
    if (widenClause) {
        declarations.push_back(mergeFunc("__widen", widenClause));
    }
    if (narrowClause) {
        declarations.push_back(mergeFunc("__narrow", narrowClause));
    }

    // The head parameters: what the query is written on. A parameter's declared type is the type
    // of the value the node stands for, so the query's parameter is `Node<T>` -- a node whose
    // value type is `T` -- and `T` is inferred from a caller's node the way any generic call infers
    // its type arguments (design principles 7.9). Parameters written without a type are nodes
    // whose value type the declaration does not state. The first one gives a `const` case the type
    // of its constant when the case writes none.
    const auto nodeOfType = [&](syn::Node valueType, cst::KeyParamPair at) -> node_ptr_t {
        node_ptr_t applied = createNodeAs<SpecTypeLoad>();
        setNodeTokenRangeByContext(applied, at);
        node_ptr_t arguments = createNodeAs<RepeatedLoad>("TypeOrData");
        setNodeTokenRangeByContext(arguments, at);
        *arguments << any2node(visitType(valueType));
        *applied << refType("Node") << arguments;
        return applied;
    };
    std::vector<std::pair<std::string, node_ptr_t>> queryParams;
    std::vector<std::string> queryArgs;
    syn::Node firstHeadType;
    if (const auto params = context->get<cst::ParentParams>()) {
        if (const auto paired = params->get<cst::PairedParams>()) {
            for (const auto pair : paired->all<cst::KeyParamPair>()) {
                if (!pair->get<cst::IdentDef>()) {
                    continue;
                }
                queryArgs.push_back(std::string(pair->get<cst::IdentDef>()->text()));
                queryParams.emplace_back(
                    queryArgs.back(),
                    pair->type() ? nodeOfType(pair->type(), pair) : refType("Node"));
                if (!firstHeadType && pair->type()) {
                    firstHeadType = pair->type();
                }
            }
        }
    }
    if (queryArgs.empty()) {
        // The one-value form: the query is written on the value itself, as a node whose value type
        // the declaration does not state.
        queryArgs.push_back("n");
        queryParams.emplace_back("n", refType("Node"));
    }

    // The names bound by a case's pattern. A bare reference is a variable; the callee of a call is
    // not (`abs(x)` binds x, not abs), and a qualified name belongs to a module.
    const std::function<void(syn::Node, std::vector<std::string> &)> collectVars =
        [&](syn::Node node, std::vector<std::string> &out) {
            if (!node || node.empty()) {
                return;
            }
            if (node.kind() == NK::RefData) {
                const std::string text = std::string(node.text());
                if (text.find("::") == std::string::npos &&
                    std::find(out.begin(), out.end(), text) == out.end()) {
                    out.push_back(text);
                }
                return;
            }
            if (node.kind() == NK::AnnoExpr && node->get<cst::ParentArgues>()) {
                for (size_t i = 1; i < node->childCount(); ++i) {
                    collectVars(node->child(i).node(), out);
                }
                return;
            }
            for (size_t i = 0; i < node->childCount(); ++i) {
                collectVars(node->child(i).node(), out);
            }
        };

    struct CompiledCase {
        std::string patternFn;
        std::string factFn;
        uint64_t constMask = 0;
    };
    std::vector<CompiledCase> compiled;
    for (size_t index = 0; index + 1 < cases.size(); ++index) {
        const syn::Node one         = cases[index];
        const auto pattern          = one->get<cst::FactPattern>();
        const syn::Node patternExpr = pattern ? pattern->expr(0) : syn::Node();
        const syn::Node constDef    = pattern ? pattern->get<cst::IdentDef>() : syn::Node();
        const std::string constName = constDef ? constDef->text() : std::string();
        const syn::Node rhs         = one->expr(0);
        // `case const c => ...`: the case is about one constant, and the fact function is given
        // the value itself. The type is the one written, or the head's first parameter's.
        syn::Node constType;
        if (!constName.empty() && pattern) {
            const auto written = pattern->types();
            constType          = written.size() == 1 ? written[0] : syn::Node();
        }
        if (!constName.empty()) {
            if (!constType) {
                constType = firstHeadType;
            }
            if (!constType) {
                // A `const` case matches one constant and the fact function is given the value
                // itself, so the constant needs a type: written in the case, or the head's first
                // parameter's, which is what the declaration says the value it is about is
                // (rewrite design 7.5).
                diags_->of(SemanticDiag::FactConstCaseTypeRequired)
                    .at(rangeOf(context->firstToken()))
                    .commit(constName, name);
                LEAVE("FactDecl");
                return Value();
            }
        }
        std::vector<std::string> vars;
        if (!constName.empty()) {
            vars.push_back(constName);
        } else {
            collectVars(patternExpr, vars);
        }
        if (vars.empty()) {
            // The cases read how a value was built, and the parts they read are the variables
            // their patterns name (`case x + y` binds the two operands), so a case whose pattern
            // names none leaves the fact nothing to compute from (rewrite design 7.5).
            diags_->of(SemanticDiag::FactCaseBindsNoVariable)
                .at(rangeOf(context->firstToken()))
                .commit(name);
            LEAVE("FactDecl");
            return Value();
        }

        std::vector<std::pair<std::string, node_ptr_t>> patternParams;
        std::vector<std::pair<std::string, node_ptr_t>> factParams;
        uint64_t mask = 0;
        for (size_t i = 0; i < vars.size(); ++i) {
            if (i == 0 && !constName.empty()) {
                patternParams.emplace_back(vars[i], typeOf(constType));
                factParams.emplace_back(vars[i], typeOf(constType));
                mask |= uint64_t{1} << i;
            } else {
                patternParams.emplace_back(vars[i], refType("int"));
                factParams.emplace_back(vars[i], refType("Node"));
            }
        }
        const std::string prefix = name + "__case" + std::to_string(index);
        node_ptr_t patternBody;
        if (!constName.empty()) {
            // The pattern binds the constant itself: the matcher binds the node and the fact
            // function receives the value.
            patternBody = blockOf(reference(constName));
        } else {
            patternBody = any2node(visitBlockExpr(patternExpr));
        }
        declarations.push_back(makeFunc(
            prefix,
            withPairs(false),
            patternParams,
            constName.empty() ? refType("int") : typeOf(constType),
            patternBody));
        declarations.push_back(makeFunc(
            prefix + "_fact",
            withPairs(false),
            factParams,
            typeOf(factType),
            any2node(visitBlockExpr(rhs))));
        compiled.push_back({prefix, prefix + "_fact", mask});
    }

    // The query function: `func depth(n: Node): int => __fact(...)`. Its parameters are the parts
    // of a value a rule's condition hands it; without a parameter list the query takes the value
    // itself (`depth(n)`), as it always has.
    node_ptr_t args = createNodeAs<RepeatedLoad>("Data");
    setNodeTokenRangeByContext(args, context);
    *args << literal(LiteralType::String, name);
    // The type parameters, named so that the maker knows which types its functions were made at;
    // the type arguments of the instance replace this text (the fact's type arguments are part of
    // what the fact is).
    *args << literal(LiteralType::String, typeParamNames);
    *args << reference(name + "__initial");
    *args << reference(name + "__join");
    *args << reference(meetClause ? name + "__meet" : name + "__join");
    *args << reference(widenClause ? name + "__widen" : name + "__join");
    *args << reference(narrowClause ? name + "__narrow" : name + "__join");
    // How many arguments the query was written with, then the arguments themselves: the engine
    // computes and caches one fact per argument.
    *args << literal(LiteralType::Integer, std::to_string(withNames.size()));
    for (const std::string &paramName : withNames) {
        *args << reference(paramName);
    }
    for (const std::string &arg : queryArgs) {
        *args << reference(arg);
    }
    for (const CompiledCase &one : compiled) {
        *args << reference(one.patternFn);
        *args << reference(one.factFn);
        *args << literal(LiteralType::Integer, std::to_string(one.constMask));
    }
    node_ptr_t call = createNodeAs<ReservedExprLoad>(ReservedDataOp::Call);
    setNodeTokenRangeByContext(call, context);
    *call << reference("__fact") << args << createNodeAs<RepeatedLoad>("NamedData");
    declarations.push_back(
        makeFunc(name, withPairs(true), queryParams, typeOf(factType), blockOf(call)));

    LEAVE("FactDecl");
    return declarations;
}
