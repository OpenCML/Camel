// Copyright (c) the OpenCML Organization
// SPDX-License-Identifier: MIT

// What this file owns: the lowering of statements and of control-flow expressions -- blocks, exits,
// if/loop/match, the static forms, the operator expressions and shape comprehensions.

#include "builder.h"
#include <exception>

#include "camel/compile/block_position.h"
#include "camel/compile/semantic_recorder.h"
#include "camel/core/data/composite/array.h"
#include "camel/core/data/composite/struct.h"
#include "camel/core/data/composite/tuple.h"
#include "camel/core/error/diagnostics/messages/semantic.h"
#include "camel/core/module/userdef.h"
#include "camel/core/operator_names.h"
#include "camel/core/operator_table.h"
#include "camel/core/tags.h"
#include "camel/core/type/bytes.h"
#include "camel/core/type/collection.h"
#include "camel/core/type/composite/stream.h"
#include "camel/core/type/composite/tuple.h"
#include "camel/core/type/enum.h"
#include "camel/core/type/native.h"
#include "camel/core/type/other.h"
#include "camel/core/type/text.h"
#include "camel/core/type/typecall.h"
#include "camel/core/type/typevar.h"
#include "camel/execute/fault_isolation.h"
#include "camel/execute/limits.h"
#include "camel/parse/ast/type.h"
#include "camel/utils/escape.h"
#include "camel/utils/number_text.h"
#include "camel/utils/scope.h"
#include "camel/utils/token.h"
#include "camel/utils/type.h"
#include <stdexcept>

#include "builder_internal.h"

#define DEBUG_LEVEL -1

using namespace std;
using namespace camel::core::error;
using namespace camel::core::context;
using namespace camel::core::module;
using namespace camel::core::data;
using namespace camel::core::type;

namespace camel::compile::gct {

namespace {

EachPattern eachPatternFromAst(const AST::EachPattern &from) {
    EachPattern pattern;
    switch (from.kind) {
    case AST::EachPattern::Kind::Name:
        pattern.kind = EachPattern::Kind::Name;
        pattern.name = from.name;
        break;
    case AST::EachPattern::Kind::Tuple:
        pattern.kind = EachPattern::Kind::Tuple;
        for (const auto &child : from.children) {
            pattern.children.push_back(eachPatternFromAst(child));
        }
        break;
    case AST::EachPattern::Kind::Struct:
        pattern.kind       = EachPattern::Kind::Struct;
        pattern.fieldNames = from.fieldNames;
        for (const auto &child : from.children) {
            pattern.children.push_back(eachPatternFromAst(child));
        }
        break;
    }
    return pattern;
}

} // namespace

/*
ExprStmt() : Data data ;
*/
node_ptr_t Builder::visitExprStmt(const AST::node_ptr_t &ast) {
    ENTER("ExprStmt");
    GUARD(ast->type() == AST::LoadType::Stmt, "Expected StmtLoad type for ExprStmt");
    node_ptr_t exprNode = visitData(ast->atAs<AST::DataLoad>(0));
    LEAVE("ExprStmt");
    return exprNode;
}

/*
ExitStmt(ExitType type) : Data* data ;
*/
node_ptr_t Builder::visitExitStmt(const AST::node_ptr_t &ast) {
    ENTER("ExitStmt");
    // Ensure the AST node is of the expected type (Stmt)
    GUARD(ast->type() == AST::LoadType::Stmt, "Expected StmtLoad type for ExitStmt");

    // Create an ExitLoad node to represent the exit statement. A body has one exit that carries a
    // value out of the function it belongs to; the value a repetition hands out is the loop's own.
    node_ptr_t exitNode = tree_->makeExit(ExitType::Return);
    reportExitInUnusedArm(ast);

    // Retrieve the data nodes associated with the exit statement
    const auto &dataNodes = ast->atAs<AST::RepeatedLoad>(0);

    // If there are data nodes, process them
    if (dataNodes->size() > 0) {
        // Case 1: Single data node
        if (dataNodes->size() == 1) {
            // Lowered once: lowering twice and dropping the first result would double the
            // work at every `return` nested in the returned expression (2^n lowerings at
            // depth n) and repeat the diagnostics of the expression.
            *exitNode << visitValueExpecting(dataNodes->front(), currentReturnType());
        } else {
            // Case 2: Multiple data nodes - build once with Factory to avoid recomputing the type.
            TupleDataFactory tupleFactory;
            bool dangling       = false;
            node_ptr_t execNode = makeExec(false, true);
            // The names the returned values are written as, with the slot each one stands at:
            // a name written at a function-typed slot of the returned tuple is filled from here.
            std::vector<Tree::LiteralName> literalNames;

            for (size_t i = 0; i < dataNodes->size(); ++i) {
                node_ptr_t dataNode = visitData(dataNodes->at(i));
                if (dataNode != nullptr && dataNode->type() == NodeKind::DREF) {
                    literalNames.push_back(Tree::LiteralName{i, dataNode->name()});
                }
                auto [data, _] = extractData(dataNode, execNode, dangling, i);
                tupleFactory.add(data);
            }

            auto tupleData      = tupleFactory.build();
            tree_->setLiteralNames(tupleData, std::move(literalNames));
            node_ptr_t dataNode = tree_->makeData(tupleData);

            if (dangling) {
                dataNode = attachLiteralOperands(execNode, dataNode);
            }

            *exitNode << dataNode;
        }
    }

    LEAVE("ExitStmt");
    return exitNode;
}

void Builder::enterArmOf(const AST::node_ptr_t &ctrl, bool valueUnused) {
    valueUse_.unusedCtrl  = nullptr;
    valueUse_.blockUnused = valueUnused;
    valueUse_.unusedArmOf = valueUnused ? ctrl : nullptr;
}

void Builder::reportExitInUnusedArm(const AST::node_ptr_t &exit) {
    const AST::node_ptr_t &ctrl = valueUse_.unusedArmOf;
    if (ctrl == nullptr) {
        return;
    }
    // `return null` and a bare `return` are reported like any other: an arm needs no value
    // to compile (design principles 4.1: an `if` without `else` has none, and its arm may
    // be of any type), so one written there was most likely meant to leave the function.
    // One report per statement: the arm of `case a | b` is lowered once for each pattern.
    const auto range = exit->load()->tokenRange();
    if (!reportedExits_.insert({range.start, range.end}).second) {
        return;
    }
    const bool isMatch  = ctrl->loadAs<AST::DataLoad>()->dataType() == AST::DataType::MatchExpr;
    const char *keyword = "return";
    const char *branch  = isMatch ? "match" : "if";
    diags_->of(SemanticDiag::ExitInUnusedBranch)
        .at(range)
        .relatedOrigin(
            ctrl->load()->origin(),
            std::format("the value of this '{}' is not used", branch))
        .commit(keyword, branch);
}

/// An EXEC of the statement block.
node_ptr_t Builder::makeExec(bool synced, bool operands) {
    return tree_->makeExec(synced, operands);
}

/*
Whether this subtree writes a `return` of its own: one that ends a block of the body it is written
in rather than the body of a function written inside it.

A block's body has no `return` (design `docs/design/graph-editing/edit.cn.md` 1): the
body ends where it ends, and an edit block's commit is written after it, so a `return` written in
the body ends the body before that commit -- the block would hand on neither the committed function
nor the draft's changes. "Leave the function alone" is written by writing no edit: a `view` first,
then an `edit` only for the changes that are real.

A function written in the body (`func f() { ... }`, or a lambda) has a body of its own, where
`return` is that body's exit, so the walk stops at one: the question is about the block's body and
not about every `return` under it. The body of a `loop` is a construct of its own as well: a
`return` there ends the round of that loop and hands on its next state. A block written in the body
has its own body and is asked where it is read. A `yield` or an `exit` is an exit of its own kind
and not the one this rule refuses.
*/
AST::node_ptr_t firstReturnOfItsOwn(const AST::node_ptr_t &ast) {
    if (ast == nullptr) {
        return nullptr;
    }
    const AST::Load *load = ast->load().get();
    if (dynamic_cast<const AST::FuncDataLoad *>(load) != nullptr ||
        dynamic_cast<const AST::FuncDeclLoad *>(load) != nullptr ||
        dynamic_cast<const AST::LoopExprLoad *>(load) != nullptr ||
        dynamic_cast<const AST::StaticLoopLoad *>(load) != nullptr ||
        dynamic_cast<const AST::BlockHeadLoad *>(load) != nullptr) {
        return nullptr;
    }
    if (const auto *stmt = dynamic_cast<const AST::StmtLoad *>(load);
        stmt != nullptr && stmt->stmtType() == AST::StmtType::Exit) {
        const auto *exit = dynamic_cast<const AST::ExitStmtLoad *>(load);
        if (exit != nullptr && exit->exitType() == AST::ExitType::Return) {
            return ast;
        }
        return nullptr;
    }
    for (size_t index = 0; index < ast->size(); ++index) {
        if (AST::node_ptr_t found = firstReturnOfItsOwn(ast->at(index)); found != nullptr) {
            return found;
        }
    }
    return nullptr;
}

/*
EditExpr(Function) : Data over, StmtBlock body, StmtBlock block ;
ViewExpr(Function) : Data over, StmtBlock body, StmtBlock block ;
A block over a function value (graph-editing design 15.1): the head binds the name the body reads
the graph by, and the body is what runs. It is read as a block applied at once -- a function with
no parameters whose body is that block, called where the block stands -- which is how the value of
a block is already read elsewhere (a decorated block, an arm whose value is used): the block's own
value is the last statement's, and the closure is made where the block is written, so a name the
body uses from outside is captured as any block's is.
Both kinds have the same lowering here. What differs -- `view` has no draft, `edit` commits one --
is what the body does with the binding and what the block hands on.
*/
node_ptr_t Builder::visitBlockHeaded(const AST::node_ptr_t &ast, Type *expected) {
    ENTER("BlockHeaded");
    // The body has no `return` (design 2, 15.1): the body ends where it ends, and the commit of an
    // edit block is written after it, so a `return` in the body would end the body before that
    // commit. The block would then hand on neither the committed function nor the draft's changes,
    // which is not a program the writer asked for: it is refused here, where the block is read,
    // and the report says what to write instead. The body is still lowered, so a second error in it
    // is reported as it stands.
    if (const AST::node_ptr_t earlyExit = firstReturnOfItsOwn(ast->atAs<AST::StmtBlockLoad>(2));
        earlyExit != nullptr) {
        diags_->of(SemanticDiag::BlockBodyExitSkipsTheCommit)
            .at(earlyExit->load()->tokenRange())
            .commit();
    }
    // The head is the block's one source of handle types (design 15.1), so the module it imports is
    // read in its body and only there: the scope is pushed for the body the head stands for. The
    // module is the one the import already loaded, so nothing is imported twice and an import that
    // failed is not reported a second time here.
    camel::core::module::module_ptr_t headModule;
    for (const auto &[importAst, mod] : importedModules_) {
        (void)importAst;
        if (mod && mod->name() == "graph") {
            headModule = mod;
            break;
        }
    }
    if (headModule) {
        blockHeadModules_.push_back(headModule);
    }
    // The type a head writes is the declaration the block answers for (design 15.1); it is read
    // before the body, so a type it cannot resolve is reported where the head stands.
    Type *writtenResult = nullptr;
    if (ast->size() > 3) {
        writtenResult = visitType(ast->at(3));
    }
    node_ptr_t execNode = visitStmtBlock(ast->atAs<AST::StmtBlockLoad>(2), false);
    if (headModule) {
        blockHeadModules_.pop_back();
    }
    const bool isEdit = ast->loadAs<AST::BlockHeadLoad>()->dataType() == AST::DataType::EditExpr;
    // The head's name is the block's root, and the module the head is read through gives its type.
    const std::string headRoot = ast->loadAs<AST::BlockHeadLoad>()->root().toString();
    Type *rootType             = nullptr;
    if (headModule != nullptr) {
        if (const auto exported = headModule->getExportedType(Reference("Graph"));
            exported.has_value()) {
            rootType = *exported;
        }
    }
    // The head's function, visited once: this tree gives a node one parent (tree.cpp, `append`),
    // because the same expression hanging here twice would be evaluated twice. The one function an
    // edit block both opens and commits is therefore bound to a name and read by that name, and the
    // binding is where the head expression is evaluated -- once. The name is internal: no program
    // can write it, and it lives only in the closure's body.
    node_ptr_t headValue = nullptr;
    if (ast->at(0) != nullptr) {
        headValue = visitData(ast->atAs<AST::DataLoad>(0));
    }
    const std::string overName = headRoot + "$over";
    // The body of the closure, which for a view is the block's own statements.
    node_ptr_t bodyNode = execNode;
    if (isEdit && headValue != nullptr) {
        // An edit block's value is what its commit returns, not what its body writes (design
        // 6, 15.1). Order and condition are the same sentence here: the commit is the last
        // statement of the closure's body, after the body's own block, so a `return` written in the
        // body ends the body and the commit still runs (design 15.1); and a body that faults never
        // reaches the commit at all -- the fault boundary is outside the closure, so it catches the
        // fault and answers with the error, the draft is never committed and the source is
        // untouched (design 6: the changes are all in or not at all). The two ends of the block are
        // calls of the source type's `operator edit` and `operator commit` (graph-editing
        // design 5.5): the block thaws a draft and freezes the latest version back. They are
        // overload groups, so both calls name the group and the call resolves the declaration by
        // the source's type -- state's reference wrappers or the graph module's function wrappers.
        // The marks keep a program from writing the groups itself and tell the graph builder which
        // call is which.
        node_ptr_t overNameNode = tree_->makeNRef(overName);
        *overNameNode << headValue;
        node_ptr_t editCall   = tree_->makeLink(2);
        node_ptr_t editCallee = tree_->makeDRef(std::string(camel::core::kEditOperatorGroup));
        tree_->setBlockEdit(editCallee);
        if (ast->loadAs<AST::BlockHeadLoad>()->isReferenceWrite()) {
            tree_->setReferenceWrite(editCallee);
        }
        *editCall << editCallee << tree_->makeDRef(overName);
        setOriginFromAst(
            context_,
            editCall,
            ast,
            camel::source::OriginKind::GctNode,
            "gct.block.edit");
        // The draft: the value `operator edit` answers, read by the name the body reads the draft
        // by. It is a variable (the body writes it with `=` and path assignments; a plain scan
        // hands the next version to the next write), so the body's references and the commit's
        // argument are reads of the same name.
        node_ptr_t draftDecl = tree_->makeExec(false, true);
        node_ptr_t draftName = tree_->makeNRef(headRoot);
        *draftName << editCall;
        *draftDecl << draftName;
        node_ptr_t draftVar = tree_->makeVari();
        *draftVar << draftDecl;
        setOriginFromAst(
            context_,
            draftVar,
            ast,
            camel::source::OriginKind::GctNode,
            "gct.block.draft");
        // The commit receives the source and the latest draft. The source is the value bound once
        // above; the draft is the variable's latest version, read at the hand-over.
        node_ptr_t commit = tree_->makeLink(2);
        node_ptr_t commitCallee = tree_->makeDRef(std::string(camel::core::kCommitOperatorGroup));
        // The mark the graph builder reads: this call is an edit block's commit, whatever the
        // module's names are (a program that shadows `commit` changes nothing here, and nothing
        // downstream asks for the callee's name).
        tree_->setBlockCommit(commitCallee);
        *commit << commitCallee << tree_->makeDRef(overName) << tree_->makeDRef(headRoot);
        setOriginFromAst(
            context_,
            commit,
            ast,
            camel::source::OriginKind::GctNode,
            "gct.block.commit");
        // The draft is one thing the body's statements and this commit all touch, but they do not
        // all name it: an edit names a node of the draft, and a node handle and the draft's own
        // handle are two handles. The order those statements were written in is therefore the only
        // order there is, and the block is lowered as the ordered block it is: the body's own
        // statements first, the commit last. Without it the commit may be reached before a read or
        // an edit of the same draft, and the draft is over while the program still speaks of it.
        if (execNode->type() == GCT::NodeKind::EXEC) {
            // The exec block the parser gives an edit is the body's block followed by the read
            // of the draft the commit takes. Its own body is a block inside it, so both the
            // wrapper and that block are ordered: the wrapper continues the chain the edit call
            // opens, and the body's statements -- an assignment, a call that may fault, an
            // output -- continue it in written order up to the commit.
            execNode->setSynced();
            for (size_t index = 0; index < execNode->size(); ++index) {
                if (execNode->at(index)->type() == GCT::NodeKind::EXEC) {
                    execNode->at(index)->setSynced();
                }
            }
        }
        bodyNode = makeExec(true);
        *bodyNode << overNameNode << draftVar << execNode << commit;
    }
    // The head's name is the block's root, and a view's body runs as a call of a closure that takes
    // it as its first argument (design `docs/design/graph-editing/edit.cn.md` 1), so the
    // parameter is in that closure's type: a view's root is the read-only graph. An edit's root is
    // the draft, which the body's own closure binds from `operator edit` -- there is no parameter
    // to give, because nothing outside that closure has the draft.
    FunctionTypeFactory factory; // a view's root is a parameter; the result is the block's value
    const bool hasRootParam = !isEdit && rootType != nullptr && !headRoot.empty();
    if (hasRootParam) {
        factory.addNormArg(headRoot, rootType, false);
    }
    // The block's value is the type it answers for (design `2`, `15.1`). A written head states
    // that type itself: an edit writes `G`, the function its commit answers for, and the fault
    // boundary hands out `G!`; a view writes the type its body delivers. A written head stands
    // over the position outside, which still judges the value the block hands there. Without a
    // written type the position gives it: the closure's result is the expectation's payload for
    // a function edit, the expectation itself for a view, and the fault boundary hands out `G!`.
    // Without a written type and without a position the result stays open and the commit's `F!`
    // is the value -- the page's fallback. A function edit's payload is a function type; a
    // reference edit yields `void`, and its `void!` is read from the commit when the body is
    // built, so a `void` position leaves the closure open.
    Type *declaredResult = nullptr;
    if (ast->size() > 3) {
        // A type the head wrote is the declaration, even when it could not be resolved; the
        // unresolved type has already been reported and the closure is not asked to fall back to
        // the position.
        if (writtenResult != nullptr) {
            declaredResult = isEdit ? TupleType::fallible(writtenResult) : writtenResult;
        }
    } else if (expected != nullptr) {
        // What the position gives the block, where the head wrote no type: the rule is read from
        // the same function for every place a block stands (`block_position.h`), the position
        // itself for a view block and, for an edit block, the function its commit answers for or
        // the type it is refused against. Here the expectation is the block's own value: an edit
        // block's body ends with the commit, whose value is `F!`, and the fault boundary adds no
        // second `!`, so the closure's result is the position itself (`G!`).
        const BlockPositionValue place = blockValueAtPosition(isEdit, expected);
        declaredResult                 = place.value;
        if (declaredResult == nullptr && place.refusedAgainst != nullptr) {
            diags_->of(SemanticDiag::EditBlockTypeNotAFunction)
                .at(ast->loadAs<AST::BlockHeadLoad>()->tokenRange())
                .commit(place.refusedAgainst->toString());
        }
    }
    if (declaredResult != nullptr) {
        factory.setExitType(declaredResult);
    }
    FunctionType *type  = factory.buildOpen();
    node_ptr_t typeNode = tree_->makeType(type);
    node_ptr_t funcNode = tree_->makeFunc("");
    *funcNode << typeNode << bodyNode;
    // The body is the block's, and the module the head named is a name layer of that body alone
    // (design 15.1): kept beside the node, so the graph builder reads the same module the type
    // scope did, and no scope outside the body gains a name from it.
    if (headModule) {
        tree_->setBlockHeadModule(funcNode, headModule);
    }
    tree_->setBlockKind(funcNode, isEdit ? 2 : 1);
    setOriginFromAst(context_, typeNode, ast, camel::source::OriginKind::GctNode, "gct.block.type");
    setOriginFromAst(context_, funcNode, ast, camel::source::OriginKind::GctNode, "gct.block.func");
    // An edit block's changes are all in or not at all (design 6, 15.1): the block's value is the
    // function those changes make of the one the head named, or the error that stopped them, and
    // never the fault itself. The steps therefore run inside a fault boundary, and what the block
    // hands on is the value of that boundary -- the closure called at the place the block stands,
    // which is `T!` of the closure's result. A `view` block reads and
    // changes nothing, so it keeps the plain call: a fault in a view is the program's, not a value.
    // The block closure's one parameter is the block's root: the handle the compiler gives the
    // body, which no source name reaches (design `docs/design/graph-editing/edit.cn.md` 1). It
    // is asked for from the head's function value -- the block's `f` -- and the operator answers
    // with the read-only graph; a view's root is a `Graph` like a handle.
    node_ptr_t rootHandle = nullptr;
    if (hasRootParam && headValue != nullptr) {
        // The handle is asked for by the id the compiler resolved once: a program that shadows
        // `graph` or its operator names gets its own module for the head and changes nothing here.
        // The head's import still supplies the module the graph comes from.
        const camel::core::ConstructedOperators &constructed = camel::core::constructedOperators();
        const camel::core::OperId graphOfOper                = constructed.graphOf;
        if (camel::core::OperatorTable::instance().recordOf(graphOfOper) == nullptr) {
            throw std::runtime_error("gct: a view block is lowered without `graph`'s graph_of");
        }
        rootHandle = tree_->makeLink(1);
        *rootHandle << tree_->makeDRef(graphOfOper, "graph_of") << headValue;
        setOriginFromAst(
            context_,
            rootHandle,
            ast,
            camel::source::OriginKind::GctNode,
            "gct.block.root");
    }
    // The value at the place the block stands: one call of the block's own graph. An edit block's
    // body is a fault boundary -- its changes are all in or not at all -- and what that boundary
    // does is written on the graph, so the call adds no transform of its own.
    node_ptr_t valueNode = nullptr;
    if (isEdit) {
        tree_->setTryBlock(funcNode);
        valueNode = tree_->makeLink(1);
        *valueNode << funcNode;
    } else {
        valueNode = rootHandle != nullptr ? tree_->makeLink(2) : tree_->makeLink(1);
        *valueNode << funcNode;
        if (rootHandle != nullptr) {
            *valueNode << rootHandle;
        }
    }
    setOriginFromAst(
        context_,
        valueNode,
        ast,
        camel::source::OriginKind::GctNode,
        "gct.block.call");
    // What this node is: the block's own value, the place the type the position gives the block is
    // stated. A position that knows a type states it on this node instead of converting the value
    // to it (`docs/design/graph-editing/edit.cn.md` 1: the block is where the declaration is
    // written).
    tree_->setBlockValue(valueNode);
    LEAVE("BlockHeaded");
    return valueNode;
}

/*
TryExpr(StmtBlock body) : Data ;
A `try` block (design principles 3.6) is a block applied where it is written, the way a headed
block's body already is: a function with no parameters whose body is that block, made where the
block stands, so a name the body uses from outside is captured as any block's is. What is
different is the boundary: the block is its own graph, and what the graph does at its exit is
decided by the block -- the faults that arise in it become error values, so the value of the
expression is the block's with `!` appended (`T` becomes `T!`, and a block whose value already is
`U!` keeps `U!`: there is no `U!!`).
The tree therefore keeps two things: the closure's graph is marked as a `try` block's (the mark is
what the graph builder sets the exit behaviour and the subgraph's type from), and the value is the
closure called where the block stands. Nothing else is written at the call: the boundary is the
graph's, and the type the block gives is the graph's own.
*/
node_ptr_t Builder::visitTryExpr(const AST::node_ptr_t &ast) {
    ENTER("TryExpr");
    node_ptr_t execNode = visitStmtBlock(ast->atAs<AST::StmtBlockLoad>(0), false);
    FunctionTypeFactory factory; // no parameters; the result is the block's value
    FunctionType *type  = factory.buildOpen();
    node_ptr_t typeNode = tree_->makeType(type);
    node_ptr_t funcNode = tree_->makeFunc("");
    // The mark the graph builder reads: this body is a `try` block's, so its graph's exit
    // behaviour is the one that turns the faults arising in it into error values.
    tree_->setTryBlock(funcNode);
    *funcNode << typeNode << execNode;
    setOriginFromAst(context_, typeNode, ast, camel::source::OriginKind::GctNode, "gct.try.type");
    setOriginFromAst(context_, funcNode, ast, camel::source::OriginKind::GctNode, "gct.try.func");
    // The value at the place the block stands: one call of the block's own graph.
    node_ptr_t valueNode = tree_->makeLink(1);
    *valueNode << funcNode;
    setOriginFromAst(context_, valueNode, ast, camel::source::OriginKind::GctNode, "gct.try.call");
    LEAVE("TryExpr");
    return valueNode;
}

/*
StmtBlock(bool sync) : Stmt* stmts ;
*/
node_ptr_t Builder::visitDecoratedBlock(const AST::node_ptr_t &ast) {
    ENTER("DecoratedBlock");
    node_ptr_t execNode = visitStmtBlock(ast, false);
    FunctionTypeFactory factory; // no parameters; the result is the block's value
    FunctionType *type  = factory.buildOpen();
    node_ptr_t typeNode = tree_->makeType(type);
    node_ptr_t funcNode = tree_->makeFunc("");
    funcNode->setDecoratedBlock();
    *funcNode << typeNode << execNode;
    AST::node_ptr_t annos;
    for (size_t i = 1; i < ast->size() && annos == nullptr; ++i) {
        if (ast->at(i)->type() == AST::LoadType::Repeated &&
            ast->at(i)->loadAs<AST::RepeatedLoad>()->nodeName() == "FuncAnno") {
            annos = ast->at(i);
        }
    }
    for (const auto &annoAst : *annos) {
        GUARD(annoAst->type() == AST::LoadType::Data, "A decorator should lower to AST Data.");
        node_ptr_t annoNode = tree_->makeAnno();
        *annoNode << visitData(annoAst);
        *funcNode << annoNode;
    }
    node_ptr_t linkNode = tree_->makeLink(0);
    *linkNode << funcNode;
    setOriginFromAst(context_, typeNode, ast, camel::source::OriginKind::GctNode, "gct.block.type");
    setOriginFromAst(context_, funcNode, ast, camel::source::OriginKind::GctNode, "gct.block.func");
    setOriginFromAst(context_, linkNode, ast, camel::source::OriginKind::GctNode, "gct.block.call");
    LEAVE("DecoratedBlock");
    return linkNode;
}

node_ptr_t Builder::visitValueExpecting(const AST::node_ptr_t &ast, Type *expected) {
    // Only a block-headed expression has a type to take from its position here: a block's value
    // is `G!`, the expectation (`docs/design/graph-editing/edit.cn.md` 1), and the block is the one
    // place the declaration is written, so the block takes it while it is lowered. Every other
    // value is built as it stands and checked where it is used, which is where it was checked
    // before.
    if (expected != nullptr && ast != nullptr && ast->type() == AST::LoadType::Data) {
        const auto dataType = ast->loadAs<AST::DataLoad>()->dataType();
        if (dataType == AST::DataType::EditExpr || dataType == AST::DataType::ViewExpr) {
            return visitBlockHeaded(ast, expected);
        }
    }
    return visitData(ast);
}

std::vector<GCT::AtomicLock> Builder::atomicLocksOf(const AST::node_ptr_t &ast) {
    std::vector<GCT::AtomicLock> locks;
    for (size_t i = 1; i < ast->size(); ++i) {
        const auto &child = ast->at(i);
        if (child->type() != AST::LoadType::Repeated ||
            child->loadAs<AST::RepeatedLoad>()->nodeName() != "AtomicLock") {
            continue;
        }
        for (const auto &item : *child) {
            const camel::source::origin_id_t origin = item->load()->origin();
            const std::string text                  = item->load()->geneCode();
            if (item->type() == AST::LoadType::Data &&
                item->loadAs<AST::DataLoad>()->dataType() == AST::DataType::Ref) {
                // A name a `resource` declaration gives is a resource of its own, not a value.
                std::vector<AmbientEntry> entries;
                std::vector<std::string> active;
                std::string failed;
                if (resolveAmbientResource(
                        module_,
                        item->loadAs<AST::RefDataLoad>()->ref(),
                        entries,
                        active,
                        &failed,
                        item)) {
                    for (const AmbientEntry &entry : entries) {
                        locks.push_back(GCT::AtomicLock{entry.key, nullptr, text, origin});
                    }
                    continue;
                }
            }
            locks.push_back(GCT::AtomicLock{{}, visitData(item), text, origin});
        }
    }
    return locks;
}

node_ptr_t Builder::visitStmtBlock(const AST::node_ptr_t &ast, bool decorators) {
    ENTER("StmtBlock");
    // Ensure the AST node is of the expected type (Stmt)
    GUARD(ast->type() == AST::LoadType::Stmt, "Expected StmtLoad type for StmtBlock");
    // The block's children after the statement list are its decorators (`FuncAnno`) and the
    // tags written before it (`#tag { ... }`); only a decorator list makes it decorated.
    const auto repeatedNamed = [&](std::string_view name) -> AST::node_ptr_t {
        for (size_t i = 1; i < ast->size(); ++i) {
            if (ast->at(i)->type() == AST::LoadType::Repeated &&
                ast->at(i)->loadAs<AST::RepeatedLoad>()->nodeName() == name) {
                return ast->at(i);
            }
        }
        return nullptr;
    };
    const bool decorated = decorators && repeatedNamed("FuncAnno") != nullptr;
    if (decorated) {
        LEAVE("StmtBlock");
        return visitDecoratedBlock(ast);
    }

    // Extract the statement block load and create an ExecLoad node
    // The ExecLoad node represents the execution of the statement block
    const auto &stmtBlock = ast->loadAs<AST::StmtBlockLoad>();
    // Numeric permissions are permission tags, resolved by the graph builder where they are
    // written (design principles 8.2, 8.5): the statement block carries none of its own.
    node_ptr_t execNode = makeExec(stmtBlock->synced());
    // An `atomic` block: its list is read where the block is written, outside the block, and a
    // second `atomic` inside it is refused (it would take resources while holding some).
    const bool outerInsideAtomic = insideAtomic_;
    struct AtomicFrame {
        bool &flag;
        bool outer;
        ~AtomicFrame() { flag = outer; }
    } atomicFrame{insideAtomic_, outerInsideAtomic};
    if (stmtBlock->atomic()) {
        if (outerInsideAtomic) {
            diags_->of(SemanticDiag::AtomicNested).at(ast->load()->tokenRange()).commit();
            throw BuildAbortException();
        }
        execNode->setAtomic();
        insideAtomic_ = true;
        tree_->addAtomicLocks(execNode, atomicLocksOf(ast));
    }

    // Push a new scope for the statement block
    pushScope();
    // The `using namespace` written in the block apply to the whole block, and to it only
    // (design principles 14.2).
    std::vector<Reference> blockUsings;
    for (const auto &stmt : *ast->atAs<AST::RepeatedLoad>(0)) {
        if (stmt->type() == AST::LoadType::Stmt &&
            stmt->loadAs<AST::StmtLoad>()->stmtType() == AST::StmtType::UsingNamespace) {
            blockUsings.push_back(stmt->loadAs<AST::UsingNamespaceLoad>()->ref());
        }
    }
    tree_->addUsings(execNode, blockUsings);
    struct UsingFrame {
        std::vector<std::vector<Reference>> &frames;
        UsingFrame(std::vector<std::vector<Reference>> &f, std::vector<Reference> u) : frames(f) {
            frames.push_back(std::move(u));
        }
        ~UsingFrame() { frames.pop_back(); }
    } usingFrame(usingFrames_, blockUsings);

    // Whether anything takes the value of this block (see ValueUse). The value of a block is
    // that of its last statement; the value of any other statement nothing takes.
    // (A function or type declaration is not a statement with a value.)
    const bool blockUnused = std::exchange(valueUse_.blockUnused, false);
    const auto &stmts      = ast->atAs<AST::RepeatedLoad>(0);
    const AST::Node *last  = nullptr;
    for (const auto &stmt : *stmts) {
        const auto stmtType = stmt->loadAs<AST::StmtLoad>()->stmtType();
        if (stmtType != AST::StmtType::Func && stmtType != AST::StmtType::Type) {
            last = stmt.get();
        }
    }
    for (const auto &stmt : *stmts) {
        // Ensure each item in the block is a statement
        GUARD(stmt->type() == AST::LoadType::Stmt, "Expected a statement in StmtBlock");
        const bool stmtUnused = blockUnused || stmt.get() != last;
        const auto stmtType   = stmt->loadAs<AST::StmtLoad>()->stmtType();
        valueUse_.unusedCtrl  = nullptr;
        valueUse_.blockUnused = false;
        valueUse_.stmtExpr =
            stmtType == AST::StmtType::Expr && stmt->size() > 0 ? stmt->at(0).get() : nullptr;
        if (stmtUnused && stmtType == AST::StmtType::Expr && stmt->size() > 0) {
            // An `if` / `match` written as a statement whose value nothing takes.
            const auto &expr = stmt->at(0);
            const auto kind  = expr->type() == AST::LoadType::Data
                                   ? expr->loadAs<AST::DataLoad>()->dataType()
                                   : AST::DataType::Literal;
            if (kind == AST::DataType::IfExpr || kind == AST::DataType::MatchExpr) {
                valueUse_.unusedCtrl = expr.get();
            }
        } else if (stmtType == AST::StmtType::Block) {
            // A block written as a statement is part of this body: its exits are exits of
            // the enclosing arm, and its value is used when the statement's is.
            valueUse_.blockUnused = stmtUnused;
        }
        // Process the statement and attach it to the ExecLoad node
        *execNode << visitStmt(stmt);
    }
    valueUse_.unusedCtrl  = nullptr;
    valueUse_.blockUnused = false;

    // Pop the scope after processing the block
    popScope();

    LEAVE("StmtBlock");
    setOriginFromAst(context_, execNode, ast, camel::source::OriginKind::GctNode, "gct.block");
    registerGctSemantic(context_, execNode, ast);
    // The tags written before the block (`#kernel { ... }`): they hold for the statements
    // written in it (design principles 9.2).
    attachTagUses(execNode, ast);
    // Return the ExecLoad node representing the processed statement block
    return execNode;
}

node_ptr_t Builder::visitData(const AST::node_ptr_t &ast) {
    ENTER("Data");
    // The AST is read one operand at a time: a left-associative chain of `n` terms is `n` nested
    // Data expressions, and the count refuses the layer past
    // `camel::compile::kMaxExpressionNestingDepth`. The stack guard after it stays as the last
    // resort for a shape that gets this deep on a stack that cannot hold it.
    if (expressionDepth_ >= camel::compile::kMaxExpressionNestingDepth) [[unlikely]] {
        diags_->of(SemanticDiag::ExpressionNestedTooDeep)
            .atOrigin(ast->load()->origin())
            .commit(camel::compile::kMaxExpressionNestingDepth);
        throw camel::core::error::BuildAbortException{};
    }
    if (camel::execute::nativeStackNearlyExhausted()) [[unlikely]] {
        diags_->of(SemanticDiag::ExpressionNestedTooDeep)
            .atOrigin(ast->load()->origin())
            .commit(camel::compile::kMaxExpressionNestingDepth);
        throw camel::core::error::BuildAbortException{};
    }
    struct ExpressionDepthScope {
        size_t &depth;
        explicit ExpressionDepthScope(size_t &depth) : depth(depth) { ++depth; }
        ~ExpressionDepthScope() { --depth; }
    } depthScope(expressionDepth_);
    GUARD(ast->type() == AST::LoadType::Data, "Expected DataLoad type for visitData");
    const auto &data    = ast->loadAs<AST::DataLoad>();
    node_ptr_t dataNode = nullptr;

    switch (data->dataType()) {
    case AST::DataType::UnaryExpr:
        dataNode = visitUnaryExpr(ast);
        break;
    case AST::DataType::BinaryExpr:
        dataNode = visitBinaryExpr(ast);
        break;
    case AST::DataType::ReservedExpr:
        dataNode = visitReservedExpr(ast);
        break;
    case AST::DataType::IfExpr:
        dataNode = visitIfExpr(ast);
        break;
    case AST::DataType::MatchExpr:
        dataNode = visitMatchExpr(ast);
        break;
    case AST::DataType::TypeMatch:
        dataNode = visitMatchType(ast);
        break;
    case AST::DataType::StaticFor:
        dataNode = visitStaticFor(ast);
        break;
    case AST::DataType::StaticLoop:
        dataNode = visitStaticLoop(ast);
        break;
    case AST::DataType::StaticAccess:
        dataNode = visitStaticAccess(ast);
        break;
    case AST::DataType::StaticError:
        dataNode = visitStaticError(ast);
        break;
    case AST::DataType::EnumVariantValue:
        dataNode = visitEnumVariantValue(ast);
        break;
    case AST::DataType::LoopExpr:
        dataNode = visitLoopExpr(ast);
        break;
    case AST::DataType::EachExpr:
        dataNode = visitEachExpr(ast);
        break;
    case AST::DataType::EditExpr:
    case AST::DataType::ViewExpr:
        dataNode = visitBlockHeaded(ast);
        break;
    case AST::DataType::EditActionExpr: {
        // The right side of an action rule (graph-editing README 16): a block over the engine's
        // draft, with the `graph` module as its head module -- `eval`, `erase`, `order`, `inline`
        // and `Node` are the names the block writes by bare name, as an `edit` block's body does,
        // and their source is the head and not a second import the writer answers. Lowered to a
        // closure of no parameters whose body is the block, called where the expression stands:
        // the module is a name layer of that body alone, and the closure's value is the block's.
        camel::core::module::module_ptr_t headModule;
        for (const auto &[importAst, mod] : importedModules_) {
            (void)importAst;
            if (mod && mod->name() == "graph") {
                headModule = mod;
                break;
            }
        }
        if (headModule) {
            blockHeadModules_.push_back(headModule);
        }
        node_ptr_t bodyNode = visitStmtBlock(ast->at(0), false);
        if (headModule) {
            blockHeadModules_.pop_back();
        }
        FunctionTypeFactory factory;
        FunctionType *type  = factory.buildOpen();
        node_ptr_t typeNode = tree_->makeType(type);
        node_ptr_t funcNode = tree_->makeFunc("");
        *funcNode << typeNode << bodyNode;
        if (headModule) {
            tree_->setBlockHeadModule(funcNode, headModule);
        }
        setOriginFromAst(
            context_,
            typeNode,
            ast,
            camel::source::OriginKind::GctNode,
            "gct.action.type");
        setOriginFromAst(
            context_,
            funcNode,
            ast,
            camel::source::OriginKind::GctNode,
            "gct.action.func");
        node_ptr_t valueNode = tree_->makeLink(1);
        *valueNode << funcNode;
        setOriginFromAst(
            context_,
            valueNode,
            ast,
            camel::source::OriginKind::GctNode,
            "gct.action.call");
        dataNode = valueNode;
        break;
    }
    case AST::DataType::TryExpr:
        dataNode = visitTryExpr(ast);
        break;
    case AST::DataType::Literal:
        dataNode = visitLiteral(ast);
        break;
    case AST::DataType::Array:
        dataNode = visitArrayData(ast);
        break;
    case AST::DataType::Struct:
        dataNode = visitStructData(ast);
        break;
    case AST::DataType::Tuple:
        dataNode = visitTupleData(ast);
        break;
    case AST::DataType::SpreadArg:
        dataNode = visitSpreadArg(ast);
        break;
    case AST::DataType::StructComp:
        dataNode = visitStaticComprehension(ast, true);
        break;
    case AST::DataType::TupleComp:
        dataNode = visitStaticComprehension(ast, false);
        break;
    case AST::DataType::ShapeComp:
        dataNode = visitShapeComprehension(ast);
        break;
    case AST::DataType::Func:
        dataNode = visitFuncData(ast);
        break;
    case AST::DataType::Ref:
        dataNode = visitRefData(ast);
        break;
    case AST::DataType::ConstAs:
        // Only the expression of a `const` type argument can hold one, and visitSpecType reads
        // it before visiting the expression as data.
        diags_->of(SemanticDiag::ConstasNotAllowed)
            .at(ast->load()->tokenRange())
            .commit(ast->loadAs<AST::ConstAsLoad>()->ref().toString());
        throw BuildAbortException();
    default:
        throw std::runtime_error("Unknown data type");
    }

    LEAVE("Data");
    // A write's parts are the write's: what names its two sides and the place of the operator it
    // was written with is what it said itself (visitBinaryExpr), and the AST node here is one
    // expression that stands for both sides at once. Only the place the node stands at follows the
    // AST node, as it does for every other data node.
    const auto ownParts = ownSemanticParts(context_, dataNode);
    setOriginFromAst(context_, dataNode, ast, camel::source::OriginKind::GctNode, "gct.data");
    registerGctSemantic(context_, dataNode, ast, ownParts.parts, ownParts.inputs);
    return dataNode;
}

/*
enum UnaryDataOp {
    Not,
    Neg,
    Inv
}
UnaryExpr(UnaryDataOp op) := Data data ;
*/
node_ptr_t Builder::visitUnaryExpr(const AST::node_ptr_t &ast) {
    ENTER("UnaryExpr");
    // Ensure the AST node is of the expected type (Data)
    GUARD(ast->type() == AST::LoadType::Data, "Expected DataLoad type for UnaryExpr");

    // Extract the unary expression load and the associated data node
    const auto &unaryExpr   = ast->loadAs<AST::UnaryExprLoad>();
    const auto &dataASTNode = ast->atAs<AST::DataLoad>(0);

    node_ptr_t opNode = nullptr;

    // Determine the unary operator and create the corresponding node
    switch (unaryExpr->op()) {
    case AST::UnaryDataOp::Not: {
        opNode = tree_->makeDRef("__not__");
    } break;
    case AST::UnaryDataOp::Neg: {
        opNode = tree_->makeDRef("__neg__");
    } break;
    case AST::UnaryDataOp::Inv: {
        opNode = tree_->makeDRef("__inv__");
    } break;
    default:
        // If the operator is unknown, assert and return nullptr
        throw std::runtime_error("Unknown unary operation");
        return nullptr;
    }
    auto unaryAstBundle = astSemantic(context_, ast);
    setOriginFromOrigin(
        context_,
        opNode,
        findSemanticOrigin(unaryAstBundle, camel::source::SemanticRole::Operator),
        camel::source::OriginKind::GctNode,
        "gct.unary.operator");

    // Create a LinkLoad node to link the operator and the operand
    node_ptr_t operandNode = visitData(dataASTNode);
    node_ptr_t linkNode    = tree_->makeLink(1);
    *linkNode << opNode << operandNode;
    setOriginFromAst(context_, linkNode, ast, camel::source::OriginKind::GctNode, "gct.unary.link");
    registerGctSemantic(
        context_,
        linkNode,
        ast,
        {
            semanticPart(camel::source::SemanticRole::Operator, nodeOrigin(opNode), -1, "operator"),
            semanticPart(
                camel::source::SemanticRole::Argument,
                nodeOrigin(operandNode),
                0,
                "operand"),
        },
        {nodeOrigin(opNode), nodeOrigin(operandNode)});

    LEAVE("UnaryExpr");
    // Return the constructed LinkLoad node
    return linkNode;
}

/*
enum BinaryDataOp {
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
    Or,
    And,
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
    Index, // Data obj, Data* indices
}
BinaryExpr(BinaryDataOp op) := Data lhs, Data rhs ;
*/
node_ptr_t Builder::visitBinaryExpr(const AST::node_ptr_t &ast) {
    ENTER("BinaryExpr");
    // Ensure the AST node is of the expected type (Data)
    GUARD(ast->type() == AST::LoadType::Data, "Expected DataLoad type for BinaryExpr");

    // Extract the binary expression load and the left-hand side (LHS) AST node
    const auto &binaryExpr = ast->loadAs<AST::BinaryExprLoad>();
    const auto &lhsASTNode = ast->atAs<AST::DataLoad>(0);

    node_ptr_t opNode = nullptr;

    // A subscript writes each dimension of the value it reads: a position `i`, a range `a:b`
    // (either end left out, a step after a second colon) or an integer array `idx` (design
    // principles 7.4). A dimension written `:` names nothing and is kept whole. Every written
    // dimension is one node of the core's own -- the index along that dimension for a position or
    // an integer array, which drops the dimension, and the slice along it for a range, which keeps
    // it -- so they are collected here in the order the subscript wrote them and built from the
    // last one back.
    struct SubscriptDimension {
        size_t axis          = 0;       // the dimension of the value the subscript writes on
        AST::node_ptr_t item = nullptr; // the dimension as written
        bool namesRange      = false;   // its load names a bound: a range, not a position
    };
    std::vector<SubscriptDimension> writtenDimensions;
    if (binaryExpr->op() == AST::BinaryDataOp::Index) {
        size_t dimension = 0;
        for (const auto &item : *ast->atAs<AST::RepeatedLoad>(1)) {
            const size_t at = dimension++;
            if (item->type() != AST::LoadType::Data ||
                item->loadAs<AST::DataLoad>()->dataType() != AST::DataType::Slice) {
                writtenDimensions.push_back({at, item, false});
                continue;
            }
            bool namesRange = false;
            for (size_t part = 0; part < 3; ++part) {
                namesRange = namesRange || item->at(part)->type() != AST::LoadType::Null;
            }
            if (namesRange) {
                writtenDimensions.push_back({at, item, true});
            }
        }
    }

    // A subscript is one node per written dimension, from the last dimension written back to the
    // first (design principles 7.4). Going backwards is what keeps the axis of every dimension the
    // one the subscript gave it: a node takes or slices one dimension and leaves the number of
    // every dimension before it as it was, so `t[a..b, c]` slices on axis 0 and then takes the
    // position on axis 1 of that slice, and the reading of the sliced dimension is the same one
    // `t[a..b]` has. The dimensions the subscript does not write are kept whole and stay where they
    // are; the axis of a written dimension is the position it has in the subscript, counted from
    // the first dimension, so `t[i]` -- the first dimension's position -- is the node a two-word
    // call is.
    if (binaryExpr->op() == AST::BinaryDataOp::Index) {
        const auto intConstant = [this](int64_t value) {
            return tree_->makeData(makeDataFromLiteral<int64_t>(value));
        };
        // The value of `null` at a bound the subscript did not write: the `null` literal's own
        // value, the null of no type in particular, which enters the bound's nullable port (`int?`:
        // `entersImplicitly`, `camel/core/type/composite/tuple.h`). A reader of the node tests the
        // slot for the null and not the port's type, so the two spellings of "left out" -- this one
        // and a declaration's default -- read the same (`sliceBound`, `sliceIndexing`,
        // `boundLeftOut`).
        const auto nullConstant = [this]() { return tree_->makeData(Data::null()); };
        // The operator of one dimension's node: the subscript's own operator, which is what a
        // diagnostic about any of the dimensions it wrote points at.
        const auto makeOperator = [&](std::string_view group) {
            node_ptr_t node = tree_->makeDRef(std::string(group));
            setOriginFromOrigin(
                context_,
                node,
                findSemanticOrigin(
                    astSemantic(context_, ast),
                    camel::source::SemanticRole::Operator),
                camel::source::OriginKind::GctNode,
                "gct.binary.operator");
            return node;
        };
        // A dimension written as a position or an integer array: the index node along that
        // dimension, which is the value with the dimension dropped. The axis is the node's third
        // word and is written only when it is not the first dimension, so `t[i]` is the two-word
        // call the module declarations of `__idx__` carry and the adjoints' call sites write.
        const auto buildIndex = [&](const SubscriptDimension &dim, const node_ptr_t &base) {
            node_ptr_t indexNode = visitData(dim.item);
            node_ptr_t opNode    = makeOperator(camel::core::subscriptOperatorGroup());
            node_ptr_t node      = tree_->makeLink(2);
            *node << opNode << base << indexNode;
            if (dim.axis != 0) {
                *node << intConstant(static_cast<int64_t>(dim.axis));
            }
            setOriginFromAst(
                context_,
                node,
                ast,
                camel::source::OriginKind::GctNode,
                "gct.binary.link");
            registerGctSemantic(
                context_,
                node,
                ast,
                {
                    semanticPart(
                        camel::source::SemanticRole::Operator,
                        nodeOrigin(opNode),
                        -1,
                        "operator"),
                    semanticPart(camel::source::SemanticRole::Argument, nodeOrigin(base), 0, "lhs"),
                    semanticPart(
                        camel::source::SemanticRole::IndexExpr,
                        nodeOrigin(indexNode),
                        0,
                        "index"),
                },
                {nodeOrigin(opNode), nodeOrigin(base), nodeOrigin(indexNode)});
            return node;
        };
        // A dimension written as a range: the slice node along it, which is the value with that
        // dimension taking the positions the range names. The call is the slice node itself: the
        // value, the axis, the two bounds and the step. A bound the range did not write is null
        // (`t[a..]` leaves the end null, `t[..b]` the start), which is the fact the kernel reads to
        // tell the two apart; the step a range left out stands for 1. The null is a null constant,
        // the value the `null` literal lowers to, and the port's type is `int?`.
        const auto buildSlice = [&](const SubscriptDimension &dim, const node_ptr_t &base) {
            const AST::node_ptr_t &boundsOf = dim.item;
            node_ptr_t bound[3]             = {nullptr, nullptr, nullptr};
            bool written[3]                 = {false, false, false};
            for (size_t i = 0; i < 3; ++i) {
                written[i] = boundsOf != nullptr && boundsOf->at(i)->type() != AST::LoadType::Null;
                if (written[i]) {
                    bound[i] = visitData(boundsOf->at(i));
                }
            }
            bound[0]                  = written[0] ? bound[0] : nullConstant();
            bound[1]                  = written[1] ? bound[1] : nullConstant();
            bound[2]                  = written[2] ? bound[2] : intConstant(1);
            node_ptr_t opNode         = makeOperator("__slice__");
            node_ptr_t node           = tree_->makeLink(2);
            *node << opNode << base << intConstant(static_cast<int64_t>(dim.axis));
            std::vector<camel::source::SemanticPart> parts = {
                semanticPart(
                    camel::source::SemanticRole::Operator,
                    nodeOrigin(opNode),
                    -1,
                    "operator"),
                semanticPart(camel::source::SemanticRole::Argument, nodeOrigin(base), 0, "lhs"),
            };
            std::vector<camel::source::origin_id_t> inputs = {nodeOrigin(opNode), nodeOrigin(base)};
            for (size_t i = 0; i < 3; ++i) {
                *node << bound[i];
                if (written[i]) {
                    inputs.push_back(nodeOrigin(bound[i]));
                    parts.push_back(semanticPart(
                        camel::source::SemanticRole::IndexExpr,
                        nodeOrigin(bound[i]),
                        static_cast<int32_t>(i),
                        i == 0 ? "start" : (i == 1 ? "end" : "step")));
                }
            }
            setOriginFromAst(
                context_,
                node,
                ast,
                camel::source::OriginKind::GctNode,
                "gct.binary.link");
            registerGctSemantic(context_, node, ast, std::move(parts), std::move(inputs));
            return node;
        };
        if (writtenDimensions.empty()) {
            // A subscript that writes no bound anywhere (`t[..]`, `t[.., ..]`) keeps every
            // dimension, which is the whole slice of the first axis: the same value, and the one
            // node an all-`:` subscript builds.
            writtenDimensions.push_back({0, nullptr, true});
        }
        node_ptr_t value = visitData(lhsASTNode);
        for (size_t i = writtenDimensions.size(); i-- > 0;) {
            const SubscriptDimension &dim = writtenDimensions[i];
            value = dim.namesRange ? buildSlice(dim, value) : buildIndex(dim, value);
        }
        LEAVE("BinaryExpr");
        return value;
    }

    // Determine the binary operator and create the corresponding node
    const bool negatedStrictNeq = binaryExpr->op() == AST::BinaryDataOp::StrictNeq;
    switch (binaryExpr->op()) {
    case AST::BinaryDataOp::LogicalOr:
    case AST::BinaryDataOp::LogicalAnd: {
        // `||` and `&&` are branches, not operators (design principles 6.2).
        node_ptr_t res = visitLogicalExpr(ast);
        LEAVE("BinaryExpr");
        return res;
    }
    case AST::BinaryDataOp::StrictEq: {
        // `a === b` is the elementwise equality (design principles 6.2): the group holding the
        // scalar comparison, which the tensor module also exports its array entry into. The
        // whole comparison is `==`, the reduction of this one, and is a different group.
        opNode = tree_->makeDRef("__strict_eq__");
    } break;
    case AST::BinaryDataOp::StrictNeq: {
        // `a !== b` is the negation of `a === b` (design principles 6.2, 6.3): the comparison
        // built here is `===`'s, resolved in its group with whatever overloads `===` has, and
        // the negation is wrapped around its call below, so the operands are evaluated once and
        // the result is negated element by element. It is built here rather than in the builder
        // -- where `!=` becomes `!(==)` -- because `!==` is not an overloadable form
        // (operator_names.cpp): no name is looked up for it, so it never reaches the code that
        // would give it a written group to negate.
        opNode = tree_->makeDRef("__strict_eq__");
    } break;
    case AST::BinaryDataOp::Index:
        // A subscript is built above, one node per dimension it writes (design principles 7.4).
        throw std::runtime_error("A subscript reached the ordinary binary operands");
        return nullptr;
    default: {
        // Every other operator is a call of the group the table of operator_names.cpp gives
        // its symbol: plain and compound alike.
        const auto group = camel::core::binaryOperatorGroup(AST::to_string(binaryExpr->op()));
        GUARD(group.has_value(), "Unknown binary operation");
        if (!group)
            return nullptr;
        const std::string groupName(*group);
        // `a = b` and `a op= b` write the left side; they are not calls (design principles 3.5).
        // One node of kind ASSIGN carries the two sides, and a compound assignment carries the
        // group of the operator it follows: that operator's set of operand types is what decides
        // whether the write is defined, so it is the operator the graph builder asks. Which group
        // is the plain assignment, and which are the compound ones, is the table in
        // `operator_names.cpp`: this line asks it instead of
        // spelling the name.
        const bool compound = camel::core::plainGroupOfCompoundAssignment(groupName).has_value();
        if (groupName == camel::core::kAssignmentGroup || compound) {
            const auto &rhsASTNode = ast->atAs<AST::DataLoad>(1);
            node_ptr_t target      = visitData(lhsASTNode);
            node_ptr_t value       = visitData(rhsASTNode);
            node_ptr_t write       = tree_->makeAssign(
                compound ? AssignmentForm::Compound : AssignmentForm::Plain,
                compound ? std::string_view(groupName) : std::string_view());
            *write << target << value;
            const auto operatorOrigin = findSemanticOrigin(
                astSemantic(context_, ast),
                camel::source::SemanticRole::Operator);
            // The write stands where the statement does (`x += 5`), and it keeps the operator's
            // own place as a part of what it stands for: the token the program wrote, which is
            // where a fault of the operator is reported (a `%=` by zero is a DivisionByZero at
            // the `%=`, test/plans/feat/linear/operators.plan.toml). The store the write makes
            // reads that part back, as a call reads its callee's place from the reference it was
            // written with (Builder::storeOperatorOrigin): a node carries one origin, so the
            // operator's place is a part of the bundle rather than the node's own origin.
            setOriginFromAst(context_, write, ast, camel::source::OriginKind::GctNode, "gct.data");
            registerGctSemantic(
                context_,
                write,
                ast,
                {semanticPart(
                     camel::source::SemanticRole::Operator,
                     operatorOrigin,
                     -1,
                     "operator"),
                 semanticPart(camel::source::SemanticRole::Argument, nodeOrigin(target), 0, "lhs"),
                 semanticPart(camel::source::SemanticRole::Argument, nodeOrigin(value), 1, "rhs")},
                {operatorOrigin, nodeOrigin(target), nodeOrigin(value)});
            LEAVE("BinaryExpr");
            return write;
        }
        opNode = tree_->makeDRef(groupName);
    } break;
    }
    auto binaryAstBundle = astSemantic(context_, ast);
    setOriginFromOrigin(
        context_,
        opNode,
        findSemanticOrigin(binaryAstBundle, camel::source::SemanticRole::Operator),
        camel::source::OriginKind::GctNode,
        "gct.binary.operator");

    // Create a LinkLoad node to link the operator and the operands
    node_ptr_t res     = tree_->makeLink(2);
    node_ptr_t lhsNode = visitData(lhsASTNode);
    *res << opNode << lhsNode;
    std::vector<camel::source::SemanticPart> parts = {
        semanticPart(camel::source::SemanticRole::Operator, nodeOrigin(opNode), -1, "operator"),
        semanticPart(camel::source::SemanticRole::Argument, nodeOrigin(lhsNode), 0, "lhs"),
    };
    std::vector<camel::source::origin_id_t> mergedInputs = {
        nodeOrigin(opNode),
        nodeOrigin(lhsNode)};

    // The right-hand side of an ordinary binary operator. A subscript never reaches here: it is
    // built above, one node per dimension it writes (design principles 7.4).
    {
        const auto &rhsASTNode = ast->atAs<AST::DataLoad>(1);
        node_ptr_t rhsNode     = visitData(rhsASTNode);
        *res << rhsNode;
        mergedInputs.push_back(nodeOrigin(rhsNode));
        parts.push_back(
            semanticPart(camel::source::SemanticRole::Argument, nodeOrigin(rhsNode), 1, "rhs"));
    }
    setOriginFromAst(context_, res, ast, camel::source::OriginKind::GctNode, "gct.binary.link");
    registerGctSemantic(context_, res, ast, std::move(parts), std::move(mergedInputs));

    if (negatedStrictNeq) {
        // `!(a === b)`: one call of `!` over the comparison linked above, so the operands are
        // evaluated once. The negation carries the operator's origin, so a diagnostic about it
        // points at `!==` and not at a name the program did not write.
        node_ptr_t notOperator = tree_->makeDRef("__not__");
        setOriginFromOrigin(
            context_,
            notOperator,
            nodeOrigin(opNode),
            camel::source::OriginKind::GctNode,
            "gct.binary.negation");
        node_ptr_t negation = tree_->makeLink(1);
        *negation << notOperator << res;
        setOriginFromAst(
            context_,
            negation,
            ast,
            camel::source::OriginKind::GctNode,
            "gct.binary.negation");
        res = negation;
    }

    LEAVE("BinaryExpr");
    return res;
}

/*
`a && b` is `if a then b else false`, `a || b` is `if a then true else b` (design principles
6.2): a branch on the left side with the right side as one arm, so the right side is
evaluated only when the left does not decide. The node built has the children the `if` would
have; its kind keeps what was written (see BranchKind). Neither can be overloaded: no
name is looked up for them. The eager, overloadable pair is `&` and `|` (`__and__`,
`__or__`).
*/
node_ptr_t Builder::visitLogicalExpr(const AST::node_ptr_t &ast) {
    ENTER("LogicalExpr");
    const auto &logicalExpr = ast->loadAs<AST::BinaryExprLoad>();
    const bool isAnd        = logicalExpr->op() == AST::BinaryDataOp::LogicalAnd;

    node_ptr_t pickNode = tree_->makePick(isAnd ? BranchKind::LogicalAnd : BranchKind::LogicalOr);
    // Located where the binary expression is, like the operators `&` and `|`.
    setOriginFromAst(context_, pickNode, ast, camel::source::OriginKind::GctNode, "gct.logical");

    node_ptr_t lhsNode = visitData(ast->atAs<AST::DataLoad>(0));
    node_ptr_t rhsNode = visitData(ast->atAs<AST::DataLoad>(1));
    // The arm that is not the right side: the value the left side has already decided.
    node_ptr_t decidedNode =
        tree_->makeData(tt::as_shared<Data>(make_shared<PrimaryData<bool>>(!isAnd)));
    setOriginFromAst(
        context_,
        decidedNode,
        ast,
        camel::source::OriginKind::GctNode,
        "gct.logical.decided");

    const auto armOf = [&](CaseType caseType, node_ptr_t value) {
        node_ptr_t execNode = makeExec();
        setOriginFromOrigin(
            context_,
            execNode,
            nodeOrigin(value),
            camel::source::OriginKind::GctNode,
            "gct.logical.arm");
        *execNode << value;
        node_ptr_t caseNode = tree_->makeCase(caseType);
        *caseNode << execNode;
        return caseNode;
    };
    *pickNode << lhsNode << armOf(CaseType::True, isAnd ? rhsNode : decidedNode)
              << armOf(CaseType::Else, isAnd ? decidedNode : rhsNode);

    node_ptr_t res = pickNode;
    LEAVE("LogicalExpr");
    return res;
}

/*
enum ReservedDataOp {
    NullThen,
    NullThen,
    ErrorThen,
    Call, // Data obj, Data* args, NamedData* kwargs
    Bind, // Data obj, Data* args, NamedData* kwargs
    Comp, // Data lhs, Data rhs -- `a..b`, the interval
    Compose, // Data lhs, Data rhs -- `a<>b`, the composition alone
    As, // Data lhs, Type rhs
    Access, // Data obj, RefData ref
    Unwrap, // Data lhs -- `x!`, a branch whose arms the graph builder makes from the tag of `x`
}
ReservedExpr(ReservedDataOp op) := Data lhs, Any? rhs ;
*/
node_ptr_t Builder::visitReservedExpr(const AST::node_ptr_t &ast) {
    ENTER("ReservedExpr");
    // Ensure the AST node is of the expected type (Data)
    GUARD(ast->type() == AST::LoadType::Data, "Expected DataLoad type for ReservedExpr");

    node_ptr_t res           = nullptr;
    const auto &reservedExpr = ast->loadAs<AST::ReservedExprLoad>();
    const auto &lhsASTNode   = ast->atAs<AST::DataLoad>(0);

    // Handle different reserved operators
    switch (reservedExpr->op()) {
    case AST::ReservedDataOp::NullThen:
    case AST::ReservedDataOp::ErrorThen: {
        // `a ?? b` / `a !! b`: a branch on the tag of `a` whose first arm is `b` (design
        // principles 3.6). The graph builder knows the types; it adds the arm that takes the
        // value out of `a`.
        const bool onNull = reservedExpr->op() == AST::ReservedDataOp::NullThen;
        res               = tree_->makePick(onNull ? BranchKind::NullThen : BranchKind::ErrorThen);
        // The node is located at the operator.
        setOriginFromAst(
            context_,
            res,
            ast,
            camel::source::OriginKind::GctNode,
            "gct.tagged.branch");
        node_ptr_t lhsNode  = visitData(lhsASTNode);
        node_ptr_t rhsNode  = visitData(ast->atAs<AST::DataLoad>(1));
        node_ptr_t execNode = makeExec();
        setOriginFromOrigin(
            context_,
            execNode,
            nodeOrigin(rhsNode),
            camel::source::OriginKind::GctNode,
            "gct.tagged.fallback");
        *execNode << rhsNode;
        node_ptr_t caseNode = tree_->makeCase(CaseType::True);
        *caseNode << execNode;
        *res << lhsNode << caseNode;
    } break;
    case AST::ReservedDataOp::Unwrap: {
        // `x!`: the value out of `x`, and the failure it carries becomes a fault (design
        // principles 3.6). Whether `x` is a `T?` or a `T!` is a question of its type, which this
        // builder does not know, so the two arms are made by the graph builder; what is written
        // here is the branch and the value it takes apart. The node is located at the mark.
        res = tree_->makePick(BranchKind::Unwrap);
        setOriginFromAst(
            context_,
            res,
            ast,
            camel::source::OriginKind::GctNode,
            "gct.tagged.unwrap");
        node_ptr_t lhsNode = visitData(lhsASTNode);
        *res << lhsNode;
    } break;
    case AST::ReservedDataOp::Call: {
        // Handle the "Call" operator
        const auto &argsNode   = ast->atAs<AST::RepeatedLoad>(1);
        const auto &kwargsNode = ast->atAs<AST::RepeatedLoad>(2);
        // A positional argument written after a named one is refused where the call is built:
        // the parser keeps it apart (an argument list writes its positional arguments first),
        // and the call names itself in the report (design principles 6.4).
        if (const camel::source::origin_id_t stray = reservedExpr->positionalAfterNamed();
            stray != camel::source::kInvalidOriginId) {
            AST::node_ptr_t at = lhsASTNode;
            while (at != nullptr && at->type() == AST::LoadType::Data &&
                   at->loadAs<AST::DataLoad>()->dataType() == AST::DataType::ReservedExpr &&
                   at->loadAs<AST::ReservedExprLoad>()->op() == AST::ReservedDataOp::Bind &&
                   at->size() > 0) {
                at = at->at(0);
            }
            const std::string name =
                at != nullptr && at->type() == AST::LoadType::Data &&
                        at->loadAs<AST::DataLoad>()->dataType() == AST::DataType::Ref
                    ? at->loadAs<AST::RefDataLoad>()->ref().toString()
                    : std::string("the call");
            diags_->of(SemanticDiag::ParamArgumentPositionalAfterNamed)
                .atOrigin(stray)
                .commit(name);
            throw BuildAbortException();
        }
        // `..(1, 2)` is the two arguments written out: a tuple literal is expanded here,
        // where its elements are still AST nodes. Any other `..e` keeps its marker for GIR,
        // which expands a `..ts` rest binding or a tuple comprehension.
        const auto spreadLiteral = [](const AST::node_ptr_t &arg) -> AST::node_ptr_t {
            if (arg->type() != AST::LoadType::Data ||
                arg->loadAs<AST::DataLoad>()->dataType() != AST::DataType::SpreadArg) {
                return nullptr;
            }
            const auto &operand = arg->atAs<AST::DataLoad>(0);
            if (operand->type() != AST::LoadType::Data ||
                operand->loadAs<AST::DataLoad>()->dataType() != AST::DataType::Tuple) {
                return nullptr;
            }
            return operand;
        };
        size_t argCount = 0;
        for (const auto &argNode : *argsNode) {
            const AST::node_ptr_t literal = spreadLiteral(argNode);
            argCount += literal != nullptr ? literal->atAs<AST::RepeatedLoad>(0)->size() : 1;
        }
        res = tree_->makeLink(argCount);
        if (reservedExpr->pipe()) {
            tree_->markPipe(res);
        }
        if (reservedExpr->staticCall()) {
            tree_->markStaticCall(res);
        }
        node_ptr_t calleeNode = visitData(lhsASTNode);
        *res << calleeNode;
        std::vector<camel::source::SemanticPart> parts = {
            semanticPart(camel::source::SemanticRole::Callee, nodeOrigin(calleeNode), -1, "callee"),
        };
        std::vector<camel::source::origin_id_t> mergedInputs = {nodeOrigin(calleeNode)};
        int32_t argSlot                                      = 0;
        // The name of each argument, aligned with the arguments in the order written: empty for
        // a positional one. The name is not a child of the LINK; the call checks it against the
        // callee when the call is resolved (design principles 6.4).
        std::vector<std::optional<std::string>> argNames;
        const auto appendArgument = [&](node_ptr_t gctArg) {
            *res << gctArg;
            argNames.push_back(std::nullopt);
            mergedInputs.push_back(nodeOrigin(gctArg));
            parts.push_back(semanticPart(
                camel::source::SemanticRole::Argument,
                nodeOrigin(gctArg),
                argSlot++,
                "arg"));
        };
        for (size_t ai = 0; ai < argsNode->size(); ++ai) {
            const auto &argNode = argsNode->at(ai);
            if (const AST::node_ptr_t literal = spreadLiteral(argNode); literal != nullptr) {
                if (ai + 1 != argsNode->size()) {
                    // `..e` stands for every argument it leaves: nothing can follow it. This half
                    // of the rule answers only for the spread whose elements are known here, where
                    // it is expanded (`spreadLiteral`); a spread that stays a node is the gir's
                    // half, and it reports the same code.
                    const auto &operand = argNode->atAs<AST::DataLoad>(0);
                    diags_->of(SemanticDiag::RestArgumentNotLast)
                        .atOrigin(operand->load()->origin())
                        .commit(
                            operand->type() == AST::LoadType::Data &&
                                    operand->loadAs<AST::DataLoad>()->dataType() ==
                                        AST::DataType::Ref
                                ? operand->loadAs<AST::RefDataLoad>()->ref().toString()
                                : std::string("expression"));
                    throw BuildAbortException();
                }
                for (const auto &element : *literal->atAs<AST::RepeatedLoad>(0)) {
                    appendArgument(visitData(element));
                }
                continue;
            }
            node_ptr_t gctArg = visitData(argNode);
            appendArgument(gctArg);
        }
        for (const auto &argNode : *kwargsNode) {
            // `f(1, by: 2)`: an ordinary argument given by name (design principles 6.4). The
            // value is an argument of the call like any other; the name is kept beside it and
            // resolved against the callee's declaration when the call is built.
            const auto &named = argNode->loadAs<AST::NamedDataLoad>();
            node_ptr_t gctArg = visitData(argNode->at(0));
            *res << gctArg;
            argNames.push_back(named->ref().ident());
            mergedInputs.push_back(nodeOrigin(gctArg));
            parts.push_back(semanticPart(
                camel::source::SemanticRole::Argument,
                nodeOrigin(gctArg),
                argSlot++,
                "arg"));
        }
        tree_->setArgumentNames(res, std::move(argNames));
        setOriginFromAst(context_, res, ast, camel::source::OriginKind::GctNode, "gct.call");
        registerGctSemantic(context_, res, ast, std::move(parts), std::move(mergedInputs));
    } break;

    case AST::ReservedDataOp::Instantiate: {
        res = tree_->makeTypeApplication();
        *res << visitData(lhsASTNode);
        for (const auto &argument : *ast->atAs<AST::RepeatedLoad>(1)) {
            if (argument->type() == AST::LoadType::NamedType) {
                // `A = int`: the name as a constant, then the type (design principles 7.9).
                const auto &named = argument->loadAs<AST::NamedTypeLoad>();
                *res << tree_->makeData(std::make_shared<StringData>(named->getRef().toString()));
                node_ptr_t namedType = tree_->makeType(visitType(argument->at(0)));
                setOriginFromAst(
                    context_,
                    namedType,
                    argument->at(0),
                    camel::source::OriginKind::GctNode,
                    "gct.type_application.argument");
                *res << namedType;
                continue;
            }
            Type *type          = visitType(argument);
            node_ptr_t typeNode = tree_->makeType(type);
            setOriginFromAst(
                context_,
                typeNode,
                argument,
                camel::source::OriginKind::GctNode,
                "gct.type_application.argument");
            *res << typeNode;
        }
        setOriginFromAst(
            context_,
            res,
            ast,
            camel::source::OriginKind::GctNode,
            "gct.type_application");
    } break;

    case AST::ReservedDataOp::Bind: {
        const auto &argsNode   = ast->atAs<AST::RepeatedLoad>(1);
        const auto &kwargsNode = ast->atAs<AST::RepeatedLoad>(2);
        res                    = tree_->makeWith(argsNode->size() + kwargsNode->size());
        node_ptr_t calleeNode  = visitData(lhsASTNode);
        *res << calleeNode;
        std::vector<camel::source::SemanticPart> parts = {
            semanticPart(camel::source::SemanticRole::Callee, nodeOrigin(calleeNode), -1, "callee"),
        };
        std::vector<camel::source::origin_id_t> mergedInputs = {nodeOrigin(calleeNode)};
        int32_t argSlot                                      = 0;
        // The name of each argument, aligned with the arguments; empty for a positional one.
        // The name is not a child of the WITH: the binding checks it against the callee when
        // the call is resolved (design principles 6.4).
        std::vector<std::optional<std::string>> argNames;
        for (auto &argNode : *argsNode) {
            node_ptr_t gctArg = visitData(argNode);
            *res << gctArg;
            argNames.push_back(std::nullopt);
            mergedInputs.push_back(nodeOrigin(gctArg));
            parts.push_back(semanticPart(
                camel::source::SemanticRole::GenericArgument,
                nodeOrigin(gctArg),
                argSlot++,
                "withArg"));
        }
        for (auto &argNode : *kwargsNode) {
            const auto &named = argNode->loadAs<AST::NamedDataLoad>();
            node_ptr_t gctArg = visitData(argNode->at(0));
            *res << gctArg;
            argNames.push_back(named->ref().ident());
            mergedInputs.push_back(nodeOrigin(gctArg));
            parts.push_back(semanticPart(
                camel::source::SemanticRole::GenericArgument,
                nodeOrigin(gctArg),
                argSlot++,
                "withArg"));
        }
        tree_->setArgumentNames(res, std::move(argNames));
        setOriginFromAst(context_, res, ast, camel::source::OriginKind::GctNode, "gct.bind");
        registerGctSemantic(context_, res, ast, std::move(parts), std::move(mergedInputs));
    } break;

    case AST::ReservedDataOp::Comp:
    case AST::ReservedDataOp::Compose: {
        // `a..b` is the interval and `a <> b` the composition (design principles 6.2). GCT has no
        // types, so each goes on as a call of the compiler's own name for it, which the GIR
        // builder resolves: `Comp` is the interval alone and `Compose` the composition alone; the
        // token the program wrote decides which, so no reader has to guess from the operands.
        //
        // It is not handed to the built-in macro operator `oper::MacroCmp` (`:macro/cmp`,
        // src/kernel/builtin/operators/macro.cpp), whose resolver takes two functions and answers
        // with the exit type of the right one. That path cannot build a composition at all — a
        // value of a function type is a graph, and no built-in executor has one — and it has no
        // reading for two integers. The operator and its executor stay registered; the compiler
        // has no user for them.
        const bool compose     = reservedExpr->op() == AST::ReservedDataOp::Compose;
        const auto &rhsASTNode = ast->atAs<AST::DataLoad>(1);
        node_ptr_t opNode      = tree_->makeDRef(
            std::string(compose ? camel::core::kComposeCall : camel::core::kCompositionCall));
        res                = tree_->makeLink(2);
        auto compAstBundle = astSemantic(context_, ast);
        setOriginFromOrigin(
            context_,
            opNode,
            findSemanticOrigin(compAstBundle, camel::source::SemanticRole::Operator),
            camel::source::OriginKind::GctNode,
            "gct.comp.operator");
        node_ptr_t lhsNode = visitData(lhsASTNode);
        node_ptr_t rhsNode = visitData(rhsASTNode);
        *res << opNode << lhsNode << rhsNode;
        setOriginFromAst(context_, res, ast, camel::source::OriginKind::GctNode, "gct.comp");
        registerGctSemantic(
            context_,
            res,
            ast,
            {
                semanticPart(
                    camel::source::SemanticRole::Operator,
                    nodeOrigin(opNode),
                    -1,
                    "operator"),
                semanticPart(camel::source::SemanticRole::Argument, nodeOrigin(lhsNode), 0, "lhs"),
                semanticPart(camel::source::SemanticRole::Argument, nodeOrigin(rhsNode), 1, "rhs"),
            },
            {nodeOrigin(opNode), nodeOrigin(lhsNode), nodeOrigin(rhsNode)});
    } break;

    case AST::ReservedDataOp::As: {
        const auto &rhsASTNode = ast->atAs<AST::TypeLoad>(1);
        Type *dstType          = nullptr;
        {
            dstType = visitType(rhsASTNode);
        }
        // `[1, null] as (int?)[]`: the literal takes the form of its elements from the type.
        bool enteredLiteral  = false;
        const auto &dataNode = visitDataInto(lhsASTNode, dstType, enteredLiteral);
        if (enteredLiteral) {
            res = dataNode;
            break;
        }
        // A conversion to a type written with a type variable is decided when the generic
        // function is instantiated, for a literal as for any other value.
        // A conversion into `T?` / `T!` is a CAST node for a literal too: the value is put
        // into the form when the program runs.
        // A conversion into a Map or a Set builds the collection when the program runs (a
        // CAST), for a literal too; what can be said about the literal is said here.
        const bool intoCollection = asCollectionTypeOrPrototype(dstType) != nullptr;
        if (intoCollection && dataNode->type() == NodeKind::DATA) {
            rejectDuplicateLiteralKeys(dataNode->data(), dstType, ast);
        }
        const auto buildCastNode = [&] {
            res = tree_->makeCast(dstType);
            *res << dataNode;
            setOriginFromAst(context_, res, ast, camel::source::OriginKind::GctNode, "gct.cast");
            registerGctSemantic(
                context_,
                res,
                ast,
                {
                    semanticPart(
                        camel::source::SemanticRole::Receiver,
                        nodeOrigin(dataNode),
                        -1,
                        "value"),
                    semanticPart(
                        camel::source::SemanticRole::ReturnType,
                        findSemanticOrigin(
                            astSemantic(context_, ast),
                            camel::source::SemanticRole::ReturnType),
                        -1,
                        "type"),
                },
                {nodeOrigin(dataNode)});
        };
        if (dataNode->type() == NodeKind::DATA && !containsTypeVar(dstType) &&
            asTagged(dstType) == nullptr && !intoCollection) {
            const auto &data        = dataNode->data();
            const CastSafety safety = dstType->castSafetyFrom(data->type());
            // `as` is the conversion `T(x)` (docs/design/operators/integers, section 4): a
            // pair the table conversion accepts (`5 as float`, `200 as i8`, `'42' as int`) is a
            // CAST node like any other cast, so the conversion happens when the program runs --
            // a value the target cannot hold is the run-time fault of section 4, warned about
            // and left to run time when the operands are constants (section 6). A cast the
            // table forbids (`5 as bool`) is reported by the GIR type check at the same cast
            // position. Only a cast that changes nothing (to the type the literal already has)
            // stays a literal here.
            if (safety == CastSafety::Safe) {
                auto convertedData = data->convertTo(dstType);
                if (convertedData) {
                    res = tree_->makeData(convertedData);
                } else {
                    reportLiteralCastFailure(diags_, ast->load()->tokenRange(), data, dstType, {});
                    throw BuildAbortException();
                }
            } else {
                buildCastNode();
            }
        } else {
            buildCastNode();
        }
    } break;

    case AST::ReservedDataOp::Access: {
        const auto &refASTNode  = ast->atAs<AST::RefDataLoad>(1);
        const auto &refDataLoad = refASTNode->loadAs<AST::RefDataLoad>();
        const auto &ref         = refDataLoad->ref();
        try {
            size_t index = std::stoul(ref.ident());
            res          = tree_->makeAccs(index);
        } catch (const std::exception &) {
            // Not an index, treat as named access
            res = tree_->makeAccs(ref);
        }
        node_ptr_t targetNode = visitData(lhsASTNode);
        *res << targetNode;
        setOriginFromAst(context_, res, ast, camel::source::OriginKind::GctNode, "gct.access");
        registerGctSemantic(
            context_,
            res,
            ast,
            {
                semanticPart(
                    camel::source::SemanticRole::Receiver,
                    nodeOrigin(targetNode),
                    -1,
                    "target"),
                semanticPart(
                    camel::source::SemanticRole::MemberName,
                    findSemanticOrigin(
                        astSemantic(context_, ast),
                        camel::source::SemanticRole::MemberName),
                    -1,
                    ref.ident()),
            },
            {nodeOrigin(targetNode)});
    } break;

    default:
        throw std::runtime_error("Unknown reserved operation");
        res = nullptr;
    }

    LEAVE("ReservedExpr");
    return res;
}
/*
IfExpr() : Data cond, StmtBlock then, StmtBlock? else ;
*/
node_ptr_t Builder::visitIfExpr(const AST::node_ptr_t &ast) {
    ENTER("IfExpr");
    // Ensure the AST node is of the expected type (Data)
    GUARD(ast->type() == AST::LoadType::Data, "Expected DataLoad type for IfExpr");

    // Create a branch node to represent the conditional expression
    node_ptr_t pickNode = tree_->makePick();
    setOriginFromAst(context_, pickNode, ast, camel::source::OriginKind::GctNode, "gct.if");

    // Whether this `if` is a statement whose value nothing takes: its arms are then lowered
    // as arms of an unused branch (see ValueUse).
    const bool valueUnused = std::exchange(valueUse_.unusedCtrl, nullptr) == ast.get();
    // Design principles 4.1: an `if` without `else` has no value, so it can only stand as
    // a statement. (As the last statement of a block it gives the block no value either;
    // what then expects one reports the missing value by the type.)
    const bool isStatement = std::exchange(valueUse_.stmtExpr, nullptr) == ast.get();
    // The AST gives an `if` without `else` an empty block in its place, so an `else` that
    // is written and empty is the same thing here and in the GIR builder (buildBranch).
    const auto &elseBlock = ast->optAtAs<AST::StmtBlockLoad>(2);
    if (!isStatement && (!elseBlock || elseBlock->atAs<AST::RepeatedLoad>(0)->size() == 0)) {
        diags_->of(SemanticDiag::IfWithoutElseAsValue).at(ast->load()->tokenRange()).commit();
        throw BuildAbortException();
    }
    const ValueUseScope valueUseScope(*this);

    // condition
    // Process the condition expression and attach it to the branch node
    node_ptr_t condNode = visitData(ast->atAs<AST::DataLoad>(0));
    *pickNode << condNode;

    // Process the "then" block and attach it as the "True" case
    const auto &thenBlock = ast->atAs<AST::StmtBlockLoad>(1);
    enterArmOf(ast, valueUnused);
    node_ptr_t thenNode = visitStmtBlock(thenBlock);
    node_ptr_t trueCase = tree_->makeCase(CaseType::True);
    setOriginFromOrigin(
        context_,
        trueCase,
        findSemanticOrigin(
            astSemantic(context_, ast),
            camel::source::SemanticRole::BranchTarget,
            0),
        camel::source::OriginKind::GctNode,
        "gct.if.then");
    *trueCase << thenNode;
    *pickNode << trueCase;

    // Process the optional "else" block and attach it as the "Else" case
    const auto &elseNode = ast->optAtAs<AST::StmtBlockLoad>(2);
    node_ptr_t elseCase  = tree_->makeCase(CaseType::Else);
    setOriginFromOrigin(
        context_,
        elseCase,
        findSemanticOrigin(
            astSemantic(context_, ast),
            camel::source::SemanticRole::BranchTarget,
            1),
        camel::source::OriginKind::GctNode,
        "gct.if.else");
    *pickNode << elseCase;
    if (elseNode) {
        // If an "else" block exists, process and attach it
        enterArmOf(ast, valueUnused);
        node_ptr_t elseBlock = visitStmtBlock(elseNode);
        *elseCase << elseBlock;
    } else {
        // empty else block
        // If no "else" block exists, attach an empty execution block
        *elseCase << makeExec();
    }
    registerGctSemantic(
        context_,
        pickNode,
        ast,
        {
            semanticPart(
                camel::source::SemanticRole::BranchCondition,
                nodeOrigin(condNode),
                -1,
                "condition"),
            semanticPart(
                camel::source::SemanticRole::BranchTarget,
                nodeOrigin(trueCase),
                0,
                "then"),
            semanticPart(
                camel::source::SemanticRole::BranchTarget,
                nodeOrigin(elseCase),
                1,
                "else"),
        },
        {nodeOrigin(condNode), nodeOrigin(trueCase), nodeOrigin(elseCase)});
    LEAVE("IfExpr");
    return pickNode;
}

/*
LoopExpr(state, binder) : Repeated Data inits, Optional Data sequence, Optional Data condition,
                          Optional Data filter, StmtBlock body ;
The filter child is written only when the loop has an `if`; without it the body is the fourth child,
with it the fifth (src/parse/include/camel/parse/ast/data.h, LoopExprLoad).
A loop (design principles 4.3) becomes one LOOP node (camel/compile/gct/node.h,
Node::loopKind): the first values and the sequence are expressions where the loop is; the
condition and the body are scopes of their own, the way the arms of an `if` are; a loop body
written in a block or a function under a permission tag is part of it. The names of the state
and of the element are declared by the
graph builder, which gives the condition and the body their own graphs.
*/
node_ptr_t Builder::visitLoopExpr(const AST::node_ptr_t &ast) {
    ENTER("LoopExpr");
    const auto &load    = ast->loadAs<AST::LoopExprLoad>();
    const auto &condAst = ast->optAtAs<AST::DataLoad>(2);
    // The filter child is there only with an `if` (LoopExprLoad): the first values are one Repeated
    // child however many state names the head has, so the node has four children without a filter
    // and five with it. The body is child 3 or 4; reading the count keeps a loop without `if`
    // exactly the four children and the AST snapshot it always had.
    const bool hasFilter  = ast->size() == 5;
    const auto &filterAst = hasFilter ? ast->optAtAs<AST::DataLoad>(3) : nullptr;
    const bool hasFor     = load->hasFor();
    const auto kind = hasFor
                          ? (condAst ? camel::core::LoopKind::ForWhile : camel::core::LoopKind::For)
                          : camel::core::LoopKind::While;
    std::vector<std::string> state;
    for (const Reference &name : load->state()) {
        state.push_back(name.toString());
    }
    // The element of a round takes one name, or one name per component of a space that pairs
    // several sequences by position (`for (x, y) in (xs, ys)`); the names come in the order the
    // pattern writes them, and `_` is the name of a position that binds nothing.
    std::vector<std::string> elements;
    for (const Reference &name : load->binders()) {
        elements.push_back(name.toString());
    }
    // A dimension name lives only in types: a loop state or element name may not share it
    // (design principles 7.4; types.cn.md 5.2). `_` binds no name.
    if (dimNames_ != nullptr && !dimNames_->empty()) {
        const auto rejectDimensionName = [&](const Reference &name) {
            if (name.ident() == "_" || !dimNames_->contains(name.ident())) {
                return;
            }
            diags_->of(SemanticDiag::DimensionNameIsVariable)
                .at(ast->load()->tokenRange())
                .commit(name.ident());
            throw BuildAbortException();
        };
        for (const Reference &name : load->state()) {
            rejectDimensionName(name);
        }
        for (const Reference &name : load->binders()) {
            rejectDimensionName(name);
        }
    }
    node_ptr_t loopNode = tree_->makeLoop(kind, state, elements);
    if (filterAst) {
        loopNode->setLoopFilter();
    }
    setOriginFromAst(context_, loopNode, ast, camel::source::OriginKind::GctNode, "gct.loop");
    // The head may write the type of its states (`loop acc: int[] = []`): each is resolved where
    // the loop stands, in the order the states are written, and stands as a TYPE child after the
    // body, tagged with the state it belongs to. A head that writes none adds nothing, so a loop
    // without one keeps the node it had.
    std::vector<node_ptr_t> stateTypeNodes;
    const auto &stateTypes = load->stateTypes();
    for (size_t j = 0; j < stateTypes.size(); ++j) {
        const auto &typeAst = stateTypes[j];
        if (typeAst == nullptr) {
            continue;
        }
        node_ptr_t typeNode = tree_->makeType(visitType(typeAst));
        setOriginFromAst(
            context_,
            typeNode,
            typeAst,
            camel::source::OriginKind::GctNode,
            "gct.loop.state.type");
        typeNode->setLoopStateIndex(static_cast<uint16_t>(j + 1));
        stateTypeNodes.push_back(typeNode);
    }
    const ValueUseScope valueUseScope(*this);
    valueUse_ = {};

    // The first values, then the sequence: evaluated once, where the loop is.
    for (const auto &init : *ast->atAs<AST::RepeatedLoad>(0)) {
        *loopNode << visitData(init);
    }
    if (hasFor) {
        *loopNode << visitData(ast->optAtAs<AST::DataLoad>(1));
    }
    // The condition: a scope of its own whose one statement is the condition.
    if (condAst) {
        node_ptr_t condExec = makeExec();
        setOriginFromAst(
            context_,
            condExec,
            condAst,
            camel::source::OriginKind::GctNode,
            "gct.loop.condition");
        *condExec << visitData(condAst);
        *loopNode << condExec;
    }
    // The filter: an EXEC of its own, after the condition and before the body, whose value is the
    // bool that says whether the round runs.
    if (filterAst) {
        node_ptr_t filterExec = makeExec();
        setOriginFromAst(
            context_,
            filterExec,
            filterAst,
            camel::source::OriginKind::GctNode,
            "gct.loop.filter");
        *filterExec << visitData(filterAst);
        *loopNode << filterExec;
    }
    // The body: its value is the next state, so a `return` in it ends the body with that
    // value, as in an arm whose value is used.
    enterArmOf(ast, false);
    *loopNode << visitStmtBlock(ast->atAs<AST::StmtBlockLoad>(hasFilter ? 4 : 3));
    for (const node_ptr_t &typeNode : stateTypeNodes) {
        *loopNode << typeNode;
    }
    registerGctSemantic(context_, loopNode, ast);
    LEAVE("LoopExpr");
    return loopNode;
}

/*
EachExpr(names, arrived) : Data space, Optional Data condition, StmtBlock body ;
The `each` expression (design repetition). It builds the node a bracket comprehension builds, the
COMPREHENSION, with the form `Each` and the `arrived` modifier when `each` wrote it: the iteration
space, the condition's EXEC when it has one, and the body's. The space is one value and the node
keeps it as one: a space whose rounds pair several sequences by position is a tuple value, and a
round's element is that tuple, whose fields the names take.
*/
node_ptr_t Builder::visitEachExpr(const AST::node_ptr_t &ast) {
    ENTER("EachExpr");
    const auto &load = ast->loadAs<AST::EachExprLoad>();
    std::vector<std::string> names;
    for (const Reference &name : load->names()) {
        if (!validateIdent(name.ident())) {
            diags_->of(SemanticDiag::ReservedIdentifier).at(ast->load()->tokenRange()).commit();
            throw BuildAbortException();
        }
        if (name.ident() != "_" && dimNames_ != nullptr && dimNames_->contains(name.ident())) {
            diags_->of(SemanticDiag::DimensionNameIsVariable)
                .at(ast->load()->tokenRange())
                .commit(name.ident());
            throw BuildAbortException();
        }
        names.push_back(name.ident());
    }
    const auto &spaces  = ast->atAs<AST::RepeatedLoad>(0);
    const auto &condAst = ast->optAtAs<AST::DataLoad>(1);
    const auto place    = [&](const node_ptr_t &node, const char *what) {
        setOriginFromAst(context_, node, ast, camel::source::OriginKind::GctNode, what);
        return node;
    };
    const bool keep     = condAst != nullptr;
    node_ptr_t eachNode = place(
        tree_->makeComprehension(
            names,
            keep,
            camel::core::RepetitionForm::Each,
            load->arrived(),
            load->hasBy()),
        "gct.each");
    EachPattern keyedPattern = eachPatternFromAst(load->pattern());
    keyedPattern.keyName     = load->byName();
    keyedPattern.keyDefined  = load->byDefined();
    tree_->setEachPattern(eachNode, std::move(keyedPattern));
    const ValueUseScope valueUseScope(*this);
    valueUse_ = {};
    *eachNode << visitData(spaces->at(0));
    if (condAst) {
        *eachNode << visitRepetitionRegion(condAst, "gct.each.cond");
    }
    // The body is a block of its own, as the body of a loop is: its statements may write, and its
    // value is the round's.
    enterArmOf(ast, false);
    *eachNode << visitStmtBlock(ast->atAs<AST::StmtBlockLoad>(2));
    if (load->hasBy()) {
        // The key is the child the AST documents for `by`; the projections and the key region are
        // made by the typechecker and the graph builder, which know the pattern's leaves and the
        // source element types.
        *eachNode << visitData(ast->atAs<AST::DataLoad>(3));
    }
    registerGctSemantic(context_, eachNode, ast);
    LEAVE("EachExpr");
    return eachNode;
}

node_ptr_t Builder::visitRepetitionRegion(const AST::node_ptr_t &expr, const char *what) {
    const ValueUseScope valueUseScope(*this);
    valueUse_           = {};
    node_ptr_t bodyNode = makeExec(false);
    setOriginFromAst(context_, bodyNode, expr, camel::source::OriginKind::GctNode, what);
    *bodyNode << visitData(expr);
    return bodyNode;
}

/*

*/
node_ptr_t Builder::visitMatchExpr(const AST::node_ptr_t &ast) {
    ENTER("MatchExpr");
    // Ensure the AST node is of the expected type (Data)
    GUARD(ast->type() == AST::LoadType::Data, "Expected DataLoad type for MatchExpr");

    // The subject is any expression, evaluated once before the cases; a name among them is
    // read here, once, and the arms read the value through the branch.
    const auto &subjectAst = ast->atAs<AST::DataLoad>(0);
    const bool valueUnused = std::exchange(valueUse_.unusedCtrl, nullptr) == ast.get();
    const ValueUseScope valueUseScope(*this);

    node_ptr_t subjectNode = visitData(subjectAst);
    node_ptr_t pickNode    = tree_->makePick();
    setOriginFromOrigin(
        context_,
        subjectNode,
        findSemanticOrigin(
            astSemantic(context_, ast),
            camel::source::SemanticRole::BranchCondition),
        camel::source::OriginKind::GctNode,
        "gct.match.scrutinee");
    setOriginFromAst(context_, pickNode, ast, camel::source::OriginKind::GctNode, "gct.match");
    *pickNode << subjectNode;
    const node_ptr_t dRefNode = subjectNode;
    // A dimension name lives only in types: a name a `match` pattern binds may not share it
    // (design principles 7.4; types.cn.md 5.2). `_` binds no name.
    const auto rejectDimensionName = [&](const std::string &name, auto where) {
        if (name.empty() || name == "_" || dimNames_ == nullptr || !dimNames_->contains(name)) {
            return;
        }
        diags_->of(SemanticDiag::DimensionNameIsVariable).at(where).commit(name);
        throw BuildAbortException();
    };

    std::vector<camel::source::SemanticPart> parts = {
        semanticPart(
            camel::source::SemanticRole::BranchCondition,
            nodeOrigin(dRefNode),
            -1,
            "scrutinee"),
    };
    std::vector<camel::source::origin_id_t> mergedInputs = {nodeOrigin(dRefNode)};

    for (const auto &aCaseNode : *ast->atAs<AST::RepeatedLoad>(1)) {
        // Handle a value case
        const auto &caseLoadType = aCaseNode->front()->type();
        node_ptr_t gCaseNode     = nullptr;

        if (caseLoadType == AST::LoadType::Data &&
            aCaseNode->front()->loadAs<AST::DataLoad>()->dataType() == AST::DataType::EnumPattern) {
            // `case Shape::Rect { w, h }`: the variant is written by its name and the fields
            // the pattern binds; the graph builder resolves it against the enum matched.
            const auto &pattern = aCaseNode->front()->loadAs<AST::EnumPatternLoad>();
            std::vector<std::string> fields, bindings;
            for (const AST::EnumPatternField &field : pattern->fields()) {
                fields.push_back(field.name);
                bindings.push_back(field.binding);
                rejectDimensionName(field.binding, pattern->tokenRange());
            }
            gCaseNode = tree_->makeEnumCase(
                pattern->ref().toString(),
                fields,
                bindings,
                pattern->structShape());
            if (pattern->key() != nullptr) {
                // A variant named by a compile-time key (`case E::[v](p)`, `case E::[v]`): the
                // key stays beside the case for the graph builder, which resolves the variant
                // against the enum matched.
                tree_->setCaseKey(gCaseNode, visitData(pattern->key()));
            }
            enterArmOf(ast, valueUnused);
            node_ptr_t caseExprNode = visitStmtBlock(aCaseNode->atAs<AST::StmtBlockLoad>(1));
            *gCaseNode << caseExprNode;
        } else if (
            caseLoadType == AST::LoadType::Data &&
            aCaseNode->front()->loadAs<AST::DataLoad>()->dataType() == AST::DataType::Ref) {
            // `case v` / `case error` / `case error e`: the fixed patterns over a `T?` / `T!`
            // (design principles 3.7). `error` at the start of a pattern is a keyword, not a name:
            // the pattern's own reference is that word, and the child, if any, is the name the
            // error is bound to. So `case error` matches the error and binds nothing, and `case
            // error e` binds it under `e`. The graph builder, which knows the scrutinee's type,
            // binds the name in the arm or reports the pattern.
            const auto &pattern   = aCaseNode->front();
            const auto refPattern = pattern->loadAs<AST::RefDataLoad>();
            const bool isError    = refPattern->ref().toString() == "error";
            const std::string name =
                pattern->size() > 0 ? pattern->front()->loadAs<AST::RefDataLoad>()->ref().toString()
                                    : (isError ? std::string() : refPattern->ref().toString());
            rejectDimensionName(name, pattern->load()->tokenRange());
            gCaseNode = tree_->makeCase(isError ? CaseType::Error : CaseType::Bind, name);
            enterArmOf(ast, valueUnused);
            node_ptr_t caseExprNode = visitStmtBlock(aCaseNode->atAs<AST::StmtBlockLoad>(1));
            *gCaseNode << caseExprNode;
        } else if (caseLoadType != AST::LoadType::Null) {
            gCaseNode               = tree_->makeCase(CaseType::Value);
            node_ptr_t caseDataNode = visitData(aCaseNode->atAs<AST::DataLoad>(0));
            enterArmOf(ast, valueUnused);
            node_ptr_t caseExprNode = visitStmtBlock(aCaseNode->atAs<AST::StmtBlockLoad>(1));
            *gCaseNode << caseDataNode << caseExprNode;
            mergedInputs.push_back(nodeOrigin(caseDataNode));
            parts.push_back(semanticPart(
                camel::source::SemanticRole::CaseValue,
                nodeOrigin(caseDataNode),
                static_cast<int32_t>(parts.size()),
                "caseValue"));
        } else {
            // Handle the "else" case
            gCaseNode = tree_->makeCase(CaseType::Else);
            enterArmOf(ast, valueUnused);
            node_ptr_t caseExprNode = visitStmtBlock(aCaseNode->atAs<AST::StmtBlockLoad>(1));
            *gCaseNode << caseExprNode;
        }

        setOriginFromOrigin(
            context_,
            gCaseNode,
            aCaseNode->load()->origin(),
            camel::source::OriginKind::GctNode,
            "gct.match.case");

        // A `case func` arm: the body variables its pattern block declares are recorded on the
        // CASE, with the origin of the arm's `case` keyword where the type checker refuses the arm
        // (`FunctionMatchUnavailable`) once it has read the placements of the arm's right side.
        // The arm's pattern is the wildcard and its body the right side, as for any arm.
        if (const auto matchCase = aCaseNode->loadAs<AST::MatchCaseLoad>(); matchCase->funcArm()) {
            Tree::FuncArm arm;
            arm.bodyVars.reserve(matchCase->funcArmBodyVars().size());
            for (const AST::BodyVarDeclWritten &written : matchCase->funcArmBodyVars()) {
                arm.bodyVars.push_back(Tree::BodyFormal{written.name, written.entries});
            }
            arm.caseOrigin = findSemanticOrigin(
                astSemantic(context_, aCaseNode),
                camel::source::SemanticRole::Keyword);
            tree_->setFuncArm(gCaseNode, std::move(arm));
        }

        // The guard of the case, when it has one. `case p when c => ...` is taken only when the
        // pattern matches *and* `c` holds, so the graph builder evaluates the guard in the arm
        // this case becomes and sends the value on to the cases written after it when it does
        // not hold. The guard is kept beside the
        // CASE rather than among its children: the arm's body is the last child every reader of
        // that node takes, and the guard is read in the arm's scope, where the names the
        // pattern binds are in force.
        if (aCaseNode->size() > 2) {
            enterArmOf(ast, valueUnused);
            tree_->setCaseGuard(gCaseNode, visitData(aCaseNode->at(2)));
            gCaseNode->setGuardedCase();
        }
        mergedInputs.push_back(nodeOrigin(gCaseNode));
        parts.push_back(semanticPart(
            camel::source::SemanticRole::BranchTarget,
            nodeOrigin(gCaseNode),
            static_cast<int32_t>(parts.size()),
            "case"));

        // Attach the case node to the branch node
        *pickNode << gCaseNode;
    }
    registerGctSemantic(context_, pickNode, ast, std::move(parts), std::move(mergedInputs));
    LEAVE("MatchExpr");
    return pickNode;
}

/*
matchTypeExpr
    : MATCH TYPE typeExpr '{' typeCase* '}'
    ;
*/
node_ptr_t Builder::visitMatchType(const AST::node_ptr_t &ast) {
    ENTER("MatchType");
    GUARD(ast->type() == AST::LoadType::Data, "Expected DataLoad type for MatchType");
    node_ptr_t matchNode = tree_->makeTypeMatch();
    setOriginFromAst(
        context_,
        matchNode,
        ast,
        camel::source::OriginKind::GctNode,
        "gct.match.type");

    const auto &typeAst = ast->atAs<AST::TypeLoad>(0);
    Type *subject       = visitType(typeAst);
    node_ptr_t typeNode = tree_->makeType(subject);
    setOriginFromAst(
        context_,
        typeNode,
        typeAst,
        camel::source::OriginKind::GctNode,
        "gct.match.type.subject");
    *matchNode << typeNode;

    for (const auto &caseAst : *ast->atAs<AST::RepeatedLoad>(1)) {
        const auto &caseLoad = caseAst->loadAs<AST::TypeCaseLoad>();
        uint16_t patterns    = 0;
        std::vector<Type *> identities;
        std::vector<std::string> tags;
        bool catchAll        = false;
        bool unreachableSeen = false;
        // A guarded `_` selects the types its predicate holds for, so a case after it is
        // reachable (design principles 7.5).
        const bool guarded = AST::typeCaseGuardOf(caseAst) != nullptr;
        for (const AST::TypeCasePattern &pattern : caseLoad->patterns()) {
            const GCT::TypeCaseKind kind = static_cast<GCT::TypeCaseKind>(pattern.kind);
            if (kind == GCT::TypeCaseKind::Tag) {
                // A tag pattern selects the types whose declaration carries the tag. The case keeps
                // the name as it is written: what the name stands for is read where the module's
                // imports are known (gir/builder_static.cpp reports a name that is no tag there).
                // The same name written twice in one case selects nothing extra, as a shape word
                // written twice does not.
                if (catchAll && !unreachableSeen) {
                    diags_->of(SemanticDiag::StaticMatchUnreachableCase)
                        .at(caseAst->load()->tokenRange())
                        .commit("this case");
                    unreachableSeen = true;
                }
                tags.push_back(pattern.tag);
                continue;
            }
            if (kind == GCT::TypeCaseKind::Identity) {
                Type *patternType = visitType(pattern.type);
                if (patternType == nullptr) {
                    continue;
                }
                const std::string written = pattern.type->load()->geneCode();
                if (patternType->code() == TypeCode::Void) {
                    diags_->of(SemanticDiag::StaticMatchPatternCannotMatch)
                        .atOrigin(pattern.type->load()->origin())
                        .commit(written, "'void' is not the type of a value");
                    throw BuildAbortException();
                }
                if (isTypeOfPlaceholder(patternType)) {
                    diags_->of(SemanticDiag::StaticMatchPatternCannotMatch)
                        .atOrigin(pattern.type->load()->origin())
                        .commit(written, "a 'typeof' expression is not a type identity");
                    throw BuildAbortException();
                }
                for (Type *earlier : identities) {
                    if (earlier == patternType || typeEquals(earlier, patternType)) {
                        diags_->of(SemanticDiag::StaticMatchPatternCannotMatch)
                            .atOrigin(pattern.type->load()->origin())
                            .commit(
                                written,
                                "the same type is already written earlier in this case");
                        throw BuildAbortException();
                    }
                }
                if (catchAll && !unreachableSeen) {
                    // `_` selects every type, so nothing after it can be selected.
                    diags_->of(SemanticDiag::StaticMatchUnreachableCase)
                        .at(caseAst->load()->tokenRange())
                        .commit("this case");
                    unreachableSeen = true;
                }
                identities.push_back(patternType);
                continue;
            }
            patterns |= typeCaseBit(kind);
            if (!guarded && kind == GCT::TypeCaseKind::Wildcard) {
                catchAll = true;
            }
        }
        node_ptr_t caseNode = tree_->makeTypeCase(patterns, identities, tags);
        setOriginFromAst(
            context_,
            caseNode,
            caseAst,
            camel::source::OriginKind::GctNode,
            "gct.match.type.case");
        node_ptr_t bodyNode = visitStmtBlock(caseAst->atAs<AST::StmtBlockLoad>(0));
        *caseNode << bodyNode;
        // The guard of the case is the case's own, kept by the tree beside it rather than made a
        // child: the body stays child 0, exactly as a value `match` case keeps its guard
        // (Tree::setCaseGuard). The graph builder reads it once the pattern has selected the
        // subject, with the type arguments of the instance bound.
        if (const AST::node_ptr_t guardAst = AST::typeCaseGuardOf(caseAst)) {
            tree_->setCaseGuard(caseNode, visitData(guardAst));
        }
        *matchNode << caseNode;
    }
    LEAVE("MatchType");
    return matchNode;
}

void Builder::checkStaticHeadNames(
    const AST::node_ptr_t &ast, const std::string &shape, size_t named) {
    // The parts of the element, in order: `fields T` gives the field's name, its type and its
    // tags; `indices ts` gives the position and a written sequence gives the element, each one
    // thing. A head may write fewer names than the element has parts -- `for n in fields T` reads
    // the field's name and nothing else -- never more: there would be nothing for the extra name
    // to be, and the names are read positionally, so `_` takes a position like any other.
    const size_t parts = shape == "fields" ? 3 : 1;
    if (named <= parts) {
        return;
    }
    diags_->of(SemanticDiag::StaticHeadNameCount)
        .at(ast->load()->tokenRange())
        .commit(std::to_string(named), shape, std::to_string(parts));
    throw BuildAbortException();
}

/*
staticForExpr
    : STATIC staticForHeader '=>' blockExpr
    ;
staticForHeader
    : FOR '(' identDef (',' identDef)* ')' IN ('fields' typeExpr | 'indices' dataExpr)
    ;
The walked shape is child 0: a TYPE for `fields`, the operand value for `indices`.
The head names up to three things, and how many the element gives is read here, where the walked
shape is known (`checkStaticHeadNames`): `fields` gives the triple (name, type, tags) and
`indices` gives one thing.
*/
node_ptr_t Builder::visitStaticFor(const AST::node_ptr_t &ast) {
    ENTER("StaticFor");
    GUARD(ast->type() == AST::LoadType::Data, "Expected DataLoad type for StaticFor");
    const auto &load = ast->loadAs<AST::StaticForLoad>();
    checkStaticHeadNames(ast, load->byIndices() ? "indices" : "fields", load->nameCount());

    node_ptr_t forNode = tree_->makeStaticFor(
        load->valueName(),
        load->typeName(),
        load->tagsName(),
        load->byIndices());
    setOriginFromAst(context_, forNode, ast, camel::source::OriginKind::GctNode, "gct.static.for");

    Type *fieldSubject = nullptr;
    if (load->byIndices()) {
        // `indices ts` walks a tuple value: the operand is an ordinary expression whose type is
        // read when the expansion happens, so it is built as one here.
        *forNode << visitData(ast->at(0));
    } else {
        const auto &typeAst = ast->atAs<AST::TypeLoad>(0);
        fieldSubject        = visitType(typeAst);
        node_ptr_t typeNode = tree_->makeType(fieldSubject);
        setOriginFromAst(
            context_,
            typeNode,
            typeAst,
            camel::source::OriginKind::GctNode,
            "gct.static.for.type");
        *forNode << typeNode;
    }

    // `F` names the type of one field in the body only. It is an ordinary type variable of the
    // enclosing function's instance: the graph builder binds it to the field type per round.
    pushScope();
    if (!load->byIndices()) {
        typeScope_->insert(
            Reference(load->typeName()),
            TypeVarType::create(load->typeName(), false));
    }
    // The round key is a compile-time number when the walk is `indices` over a tuple or a constant
    // sequence, and also when it is `fields` over a tuple (a tuple's field name is its decimal
    // index). A type written in the body may name that number as an extent (types.cn.md 5.2: the
    // names a dimension expression writes are the dimension names, the `constas` parameters and
    // the `static for` round key). Over a struct or an enum the key is a field or variant name,
    // not a number: it is recorded so a dimension that writes it gets its own message instead of
    // reading it as a number. The names are restored after the walk; the body's declarations
    // shadow them inside their own scope.
    std::set<std::string> outerExtentNames = constasExtentNames_;
    std::set<std::string> outerFieldNames  = staticForFieldNames_;
    const std::string roundName            = load->valueName();
    if (!roundName.empty() && roundName != "_") {
        const bool walksTuple = !load->byIndices() && fieldSubject != nullptr &&
                                fieldSubject->code() == TypeCode::Tuple;
        const bool walksName =
            !load->byIndices() && fieldSubject != nullptr &&
            (fieldSubject->code() == TypeCode::Struct || asEnumType(fieldSubject) != nullptr);
        if (load->byIndices() || walksTuple) {
            constasExtentNames_.insert(roundName);
        } else if (walksName) {
            staticForFieldNames_.insert(roundName);
        }
    }
    node_ptr_t bodyNode = visitStmtBlock(ast->atAs<AST::StmtBlockLoad>(1));
    constasExtentNames_  = std::move(outerExtentNames);
    staticForFieldNames_ = std::move(outerFieldNames);
    popScope();
    *forNode << bodyNode;

    LEAVE("StaticFor");
    return forNode;
}

/*
staticLoopExpr
    : STATIC LOOP loopState (',' loopState)* staticLoopHeader DO blockExpr
staticLoopHeader
    : FOR (identDef | '_') (',' (identDef | '_'))* IN
      ('fields' typeExpr | 'indices' dataExpr | dataExpr)
The AST node holds the first values of the state (a Repeated Data), the walked shape, and the
body (StaticLoopLoad). The GCT node holds the shape first, then the first values, then the EXEC
body. `F` is an ordinary type variable of the enclosing function's instance, bound per field
by the graph builder; `n` (or `j` for `indices`, or the element's name for a written sequence)
and the state names are bound per round. The head of `static loop` writes `in <序列>`; `static for`
still writes it between parentheses.
How many names the element gives is read here (`checkStaticHeadNames`): the triple (name, type,
tags) for `fields`, one thing for everything else.
*/
node_ptr_t Builder::visitStaticLoop(const AST::node_ptr_t &ast) {
    ENTER("StaticLoop");
    GUARD(ast->type() == AST::LoadType::Data, "Expected DataLoad type for StaticLoop");
    const auto &load = ast->loadAs<AST::StaticLoopLoad>();
    // `fields T` is the only head that names a type (`F`): `indices ts` and a written sequence
    // bind one name, the entry itself.
    const bool byFields = !load->byIndices() && !load->bySequence();
    checkStaticHeadNames(
        ast,
        byFields ? "fields" : (load->byIndices() ? "indices" : "a written sequence"),
        load->nameCount());

    std::vector<std::string> state;
    state.reserve(load->state().size());
    for (const Reference &name : load->state()) {
        state.push_back(name.toString());
    }
    node_ptr_t loopNode = tree_->makeStaticLoop(
        state,
        load->valueName(),
        load->typeName(),
        load->tagsName(),
        load->byIndices(),
        load->bySequence());
    setOriginFromAst(
        context_,
        loopNode,
        ast,
        camel::source::OriginKind::GctNode,
        "gct.static.loop");

    const ValueUseScope valueUseScope(*this);
    valueUse_ = {};

    // The head may write the type of its states: each is resolved where the loop stands, in the
    // order the states are written, and stands as a TYPE child after the body, tagged with the
    // state it belongs to.
    std::vector<node_ptr_t> stateTypeNodes;
    const auto &stateTypes = load->stateTypes();
    for (size_t j = 0; j < stateTypes.size(); ++j) {
        const auto &typeAst = stateTypes[j];
        if (typeAst == nullptr) {
            continue;
        }
        node_ptr_t typeNode = tree_->makeType(visitType(typeAst));
        setOriginFromAst(
            context_,
            typeNode,
            typeAst,
            camel::source::OriginKind::GctNode,
            "gct.static.loop.state.type");
        typeNode->setLoopStateIndex(static_cast<uint16_t>(j + 1));
        stateTypeNodes.push_back(typeNode);
    }

    if (byFields) {
        const auto &typeAst = ast->atAs<AST::TypeLoad>(1);
        Type *subject       = visitType(typeAst);
        node_ptr_t typeNode = tree_->makeType(subject);
        setOriginFromAst(
            context_,
            typeNode,
            typeAst,
            camel::source::OriginKind::GctNode,
            "gct.static.loop.type");
        *loopNode << typeNode;
    } else {
        // `indices ts` walks a tuple value and a written sequence is an ordinary expression:
        // both are built as data, and what they hold is read when the expansion happens.
        *loopNode << visitData(ast->at(1));
    }

    // The first values, evaluated once where the loop is, before the names of the head exist.
    for (const auto &init : *ast->atAs<AST::RepeatedLoad>(0)) {
        *loopNode << visitData(init);
    }

    // `F` names the type of one field in the body only (as in `static for`).
    pushScope();
    if (byFields) {
        typeScope_->insert(
            Reference(load->typeName()),
            TypeVarType::create(load->typeName(), false));
    }
    // A written sequence's round name is a value, never a type: `for i in 0..5` binds the round's
    // integer and `for x in ts` binds the element `ts.[i]`, whose type is the type at that
    // position. It is bound by the graph builder at each round,
    // as the `j` of `indices` is, so nothing of it goes into the type scope here; a body that uses
    // it where a type belongs writes `typeof x`, and `fields T` is the spelling that gives a
    // field's name and type.
    node_ptr_t bodyNode = visitStmtBlock(ast->atAs<AST::StmtBlockLoad>(2));
    popScope();
    *loopNode << bodyNode;
    for (const node_ptr_t &typeNode : stateTypeNodes) {
        *loopNode << typeNode;
    }

    registerGctSemantic(context_, loopNode, ast);
    LEAVE("StaticLoop");
    return loopNode;
}

node_ptr_t Builder::visitStaticAccess(const AST::node_ptr_t &ast) {
    ENTER("StaticAccess");
    GUARD(ast->type() == AST::LoadType::Data, "Expected DataLoad type for StaticAccess");
    node_ptr_t accessNode = tree_->makeStaticAccess();
    setOriginFromAst(
        context_,
        accessNode,
        ast,
        camel::source::OriginKind::GctNode,
        "gct.static.access");
    node_ptr_t targetNode = visitData(ast->at(0));
    node_ptr_t keyNode    = visitData(ast->at(1));
    *accessNode << targetNode << keyNode;
    LEAVE("StaticAccess");
    return accessNode;
}

node_ptr_t Builder::visitStaticError(const AST::node_ptr_t &ast) {
    ENTER("StaticError");
    GUARD(ast->type() == AST::LoadType::Data, "Expected DataLoad type for StaticError");
    node_ptr_t errorNode = tree_->makeStaticError();
    setOriginFromAst(
        context_,
        errorNode,
        ast,
        camel::source::OriginKind::GctNode,
        "gct.static.error");
    *errorNode << visitLiteral(ast->at(0));
    LEAVE("StaticError");
    return errorNode;
}

node_ptr_t Builder::visitEnumVariantValue(const AST::node_ptr_t &ast) {
    ENTER("EnumVariantValue");
    GUARD(ast->type() == AST::LoadType::Data, "Expected DataLoad type for EnumVariantValue");
    const auto &value    = ast->loadAs<AST::EnumVariantValueLoad>();
    node_ptr_t valueNode = tree_->makeEnumVariantValue(value->ref().toString());
    setOriginFromAst(
        context_,
        valueNode,
        ast,
        camel::source::OriginKind::GctNode,
        "gct.enum.variant");
    if (value->key() != nullptr) {
        *valueNode << visitData(value->key());
    }
    LEAVE("EnumVariantValue");
    return valueNode;
}

/*
structData : '{' (pairedValues ','?)? '}' | '{' staticForExpr '}'
tupleData  : '(' dataList? ','? ')' | '(' staticForExpr ')'
The comprehension alternatives are their own AST nodes (StructComp / TupleComp): a generator and
nothing else. The GCT node holds the shape and the generator; the rounds are packed in GIR.
*/
node_ptr_t Builder::visitStaticComprehension(const AST::node_ptr_t &ast, bool isStruct) {
    ENTER("StaticComprehension");
    node_ptr_t compNode = tree_->makeComprehension(isStruct);
    setOriginFromAst(
        context_,
        compNode,
        ast,
        camel::source::OriginKind::GctNode,
        "gct.static.comprehension");
    GUARD(ast->size() == 1, "A static comprehension has its generator as its only child.");
    *compNode << visitStaticFor(ast->at(0));
    LEAVE("StaticComprehension");
    return compNode;
}

node_ptr_t Builder::visitShapeComprehension(const AST::node_ptr_t &ast) {
    ENTER("ShapeComprehension");
    GUARD(
        ast->size() == 2 && ast->at(0)->type() == AST::LoadType::Type,
        "A shape comprehension has its type first, its generator second.");
    node_ptr_t compNode = tree_->makeShapeComprehension();
    setOriginFromAst(
        context_,
        compNode,
        ast,
        camel::source::OriginKind::GctNode,
        "gct.static.shape");
    *compNode << visitStaticFor(ast->at(1));
    Type *shape          = visitType(ast->at(0));
    node_ptr_t shapeNode = tree_->makeType(shape);
    setOriginFromAst(
        context_,
        shapeNode,
        ast->at(0),
        camel::source::OriginKind::GctNode,
        "gct.static.shape.type");
    *compNode << shapeNode;
    LEAVE("ShapeComprehension");
    return compNode;
}

} // namespace camel::compile::gct