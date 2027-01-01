// Copyright (c) the OpenCML Organization
// SPDX-License-Identifier: MIT

// What this file owns: the module and the declarations in it -- the program, the four dispatchers,
// imports and exports, namespaces, the data, tag, resource and type declarations, the statements
// and blocks they hold -- and the definitions of the build's per-thread state.

#include "builder_internal.h"

#include "camel/core/context/context.h"
#include "camel/core/error/diagnostics/messages/semantic.h"
#include "camel/parse/resource_clause.h"

namespace camel::parse::ast {

// The build in progress, defined here once for every unit (builder_internal.h declares them).
thread_local camel::source::SourceContext *g_sourceContext  = nullptr;
thread_local camel::source::source_file_id_t g_sourceFileId = camel::source::kInvalidSourceFileId;
thread_local const std::shared_ptr<NodeArena> *g_arena      = nullptr;

// One build: the arena the nodes of the tree being built live in (it goes away after, with the
// last node), the tables its origins are made in and the file they point into. The state of the
// build it was opened inside, if any, is put back when it ends.
struct BuildScope {
    BuildScope(camel::source::SourceContext *context, camel::source::source_file_id_t file)
        : previousContext(std::exchange(g_sourceContext, context)),
          previousFile(std::exchange(g_sourceFileId, file)),
          previousArena(std::exchange(g_arena, &arena)) {}
    ~BuildScope() {
        g_arena         = previousArena;
        g_sourceFileId  = previousFile;
        g_sourceContext = previousContext;
    }
    BuildScope(const BuildScope &)            = delete;
    BuildScope &operator=(const BuildScope &) = delete;

    std::shared_ptr<NodeArena> arena = std::make_shared<NodeArena>();

  private:
    camel::source::SourceContext *previousContext;
    camel::source::source_file_id_t previousFile;
    const std::shared_ptr<NodeArena> *previousArena;
};

} // namespace camel::parse::ast

Reference Builder::qualifyRef(const Reference &ref) const {
    if (namespaceStack_.empty()) {
        return ref;
    }

    std::vector<std::string> paths = namespaceStack_;
    paths.insert(paths.end(), ref.paths().begin(), ref.paths().end());
    return Reference(paths, ref.ident());
}

void Builder::pushNamespace(const Reference &ref) {
    namespaceStack_.insert(namespaceStack_.end(), ref.paths().begin(), ref.paths().end());
    namespaceStack_.push_back(ref.ident());
}

void Builder::popNamespace(size_t previousSize) {
    ASSERT(previousSize <= namespaceStack_.size(), "Invalid namespace stack restore point");
    namespaceStack_.resize(previousSize);
}

/*
program : SEP? (decl SEP?)* EOF;
*/
void Builder::collectProgramPermissionGroups(cst::Program program) {
    // The names and members of the groups this program declares (`tag fast = [reassociate,
    // contract]`). Only the module's own, top-level declarations: a requirement is read while
    // the rule that carries it is parsed, before the GCT builder registers anything.
    std::map<std::string, std::vector<std::string>> groups;
    for (const syn::Node &decl : program->nodes()) {
        if (!decl.is(NK::TagDecl)) {
            continue;
        }
        const cst::TagDecl tag(decl);
        const auto name = tag->get<cst::IdentDef>();
        if (!name) {
            continue;
        }
        std::vector<std::string> members;
        if (const auto group = tag->get<cst::BracketIdents>()) {
            if (const auto list = group->get<cst::IdentList>()) {
                for (const auto ident : list->all<cst::IdentDef>()) {
                    members.emplace_back(ident->text());
                }
            }
        }
        if (!members.empty()) {
            groups.emplace(name->text(), std::move(members));
        }
    }
    std::function<camel::core::sem::PermissionMask(const std::string &, std::set<std::string> &)>
        expand = [&](const std::string &name,
                     std::set<std::string> &visiting) -> camel::core::sem::PermissionMask {
        // A core permission (including `finite_math` and its members) grants itself; a group
        // grants what its members grant. A cycle grants nothing and is not followed.
        if (const auto permission = camel::core::sem::parsePermission(name)) {
            return *permission;
        }
        const auto it = groups.find(name);
        if (it == groups.end() || !visiting.insert(name).second) {
            return 0;
        }
        camel::core::sem::PermissionMask mask = 0;
        for (const std::string &member : it->second) {
            mask |= expand(member, visiting);
        }
        return mask;
    };
    for (const auto &[name, members] : groups) {
        std::set<std::string> visiting;
        programPermissions_[name] = expand(name, visiting);
    }
}

camel::core::sem::PermissionMask Builder::programPermissionOf(std::string_view name) const {
    if (const auto it = programPermissions_.find(std::string(name));
        it != programPermissions_.end()) {
        return it->second;
    }
    // A qualified requirement written for a group of this module (`m::fast`).
    if (const size_t sep = name.rfind("::"); sep != std::string_view::npos) {
        if (const auto it = programPermissions_.find(std::string(name.substr(sep + 2)));
            it != programPermissions_.end()) {
            return it->second;
        }
    }
    return 0;
}

/// The module's own top-level value names. A placement of a body variable inside a rule side
/// may connect an entry to any value the module declares (a `let`/`var` binding, a function, a
/// rule, a fact, a resource, an imported name) as well as to a binding introduced beside the
/// placement; a name of the module is in scope in its declarations whatever its order, so every
/// declaration is read before any is built. Only the declared names are taken: a rule's or a
/// function's parameters are not module names, and taking them would hide a missing entry. A
/// name read here that is not really a value in scope only lets a placement through to the type
/// checker, which answers for it.
void Builder::collectModuleValueNames(cst::Program context) {
    for (const syn::Node decl : context->nodes()) {
        if (decl.is(NK::DataDecl)) {
            cst::IdentList idents = decl.get<cst::IdentList>();
            if (!idents) {
                if (const auto parent = decl.get<cst::ParentIdents>()) {
                    idents = parent->get<cst::IdentList>();
                }
            }
            if (idents) {
                for (const auto ident : idents->all<cst::IdentDef>()) {
                    bindValueName(std::string(ident->text()));
                }
            }
        } else if (decl.is(NK::ResourceDecl)) {
            if (const auto ident = decl.get<cst::IdentDef>()) {
                bindValueName(std::string(ident->text()));
            }
        } else if (decl.is(NK::FuncDecl)) {
            if (const auto ident = decl.get<cst::IdentRef>()) {
                bindValueName(std::string(ident->text()));
            }
        } else if (decl.is(NK::RuleDecl) || decl.is(NK::FactDecl)) {
            if (const auto ident = decl.get<cst::IdentDef>()) {
                bindValueName(std::string(ident->text()));
            }
        } else if (decl.is(NK::ImportDecl)) {
            // `import m`, `import m as n`, `import { a, b as c } from m`: the names the import
            // brings in are the module's own name (and alias) and the imported items' local
            // names. The items are nested in their own nodes, so the declaration is walked whole.
            std::vector<syn::Node> stack{decl};
            while (!stack.empty()) {
                syn::Node node = stack.back();
                stack.pop_back();
                if (!node) {
                    continue;
                }
                if (node.is(NK::IdentDef)) {
                    bindValueName(std::string(node.text()));
                    continue;
                }
                if (node.is(NK::IdentRef)) {
                    const std::string text = std::string(node.text());
                    if (!text.empty() && text.find("::") == std::string::npos) {
                        bindValueName(text);
                    }
                    continue;
                }
                for (const syn::Node child : node.nodes()) {
                    stack.push_back(child);
                }
            }
        }
    }
}

Value Builder::visitProgram(cst::Program context) {
    ENTER("Program");
    const BuildScope build(sourceContext_.get(), sourceFileId_);
    // Every node of the tree gets a span and an origin, and there are about as many nodes as the
    // syntax tree has: the tables are given the room at once instead of doubling their way up.
    if (sourceContext_) {
        sourceContext_->reserveOrigins(context.tree()->nodeCount(), context.tree()->nodeCount());
    }

    collectProgramPermissionGroups(context);
    collectModuleValueNames(context);

    root_ = std::make_shared<Node>(module_);

    node_ptr_t stmts = createNodeAs<RepeatedLoad>("Stmts");
    setNodeTokenRangeByContext(stmts, context);
    for (const syn::Node decl : context->nodes()) {
        if (decl.is(NK::Error)) {
            continue;
        }
        Value res = visitDecl(decl);
        if (res.has_value()) {
            if (res.type() == typeid(node_ptr_t)) {
                node_ptr_t node = any2node(res);
                if (node) {
                    *stmts << node;
                }
            } else if (res.type() == typeid(std::vector<node_ptr_t>)) {
                for (const auto &node : value_cast<std::vector<node_ptr_t>>(res)) {
                    if (node) {
                        *stmts << node;
                    }
                }
            }
        }
    }

    node_ptr_t importRep = createNodeAs<RepeatedLoad>("Import");
    for (auto &import_ : imports_) {
        *importRep << std::make_shared<Node>(import_);
    }
    *root_ << importRep;

    node_ptr_t exportOpt = createNodeAs<OptionalLoad>("Export");
    if (!export_->isEmpty()) {
        *exportOpt << std::make_shared<Node>(export_);
    }
    *root_ << exportOpt;

    *root_ << stmts;

    if (namespaceTagUses_) {
        *root_ << namespaceTagUses_;
    }

    LEAVE("Program");
    return root_;
}

/*
decl : importDecl | exportDecl | namespaceDecl | usingNamespaceDecl
     | dataDecl | funcDecl | typeDecl ;
namespaceItem : the same without the module-level declarations.
The tree has no node for either rule: the declaration itself is the child.
*/
Value Builder::visitDecl(syn::Node context) {
    switch (context.kind()) {
    case NK::ImportDecl:
        return visitImportDecl(cst::ImportDecl(context));
    case NK::ExportDecl:
        return visitExportDecl(cst::ExportDecl(context));
    case NK::NamespaceDecl:
        return visitNamespaceDecl(cst::NamespaceDecl(context));
    case NK::UsingNamespaceDecl:
        return visitUsingNamespaceDecl(cst::UsingNamespaceDecl(context));
    case NK::DataDecl:
        return visitDataDecl(cst::DataDecl(context), true);
    case NK::FuncDecl:
        return visitFuncDecl(cst::FuncDecl(context));
    case NK::TypeDecl:
        return visitTypeDecl(cst::TypeDecl(context));
    case NK::ResourceDecl:
        return visitResourceDecl(cst::ResourceDecl(context));
    case NK::TagDecl:
        return visitTagDecl(cst::TagDecl(context));
    case NK::RuleDecl:
        return visitRuleDecl(cst::RuleDecl(context));
    case NK::FactDecl:
        return visitFactDecl(cst::FactDecl(context));
    default:
        return Value();
    }
}

/*
stmt : dataDecl | funcDecl | typeDecl | dataExpr | usingNamespaceDecl | retStmt | blockStmt ;
The tree has no node for the rule: the statement itself is the child.
*/
Value Builder::visitStmt(syn::Node context) {
    if (context.isExpr()) {
        node_ptr_t expr = any2node(visitExpr(context));
        node_ptr_t stmt = createNodeAs<ExprStmtLoad>();
        setNodeTokenRangeByContext(stmt, context);
        *stmt << expr;
        return stmt;
    }
    switch (context.kind()) {
    case NK::DataDecl:
        return visitDataDecl(cst::DataDecl(context));
    case NK::FuncDecl:
        return visitFuncDecl(cst::FuncDecl(context));
    case NK::TypeDecl:
        return visitTypeDecl(cst::TypeDecl(context));
    case NK::UsingNamespaceDecl:
        return visitUsingNamespaceDecl(cst::UsingNamespaceDecl(context));
    case NK::RetStmt:
        return visitRetStmt(cst::RetStmt(context));
    case NK::BlockStmt:
        return visitBlockStmt(cst::BlockStmt(context));
    case NK::StmtBlock:
        return visitStmtBlock(cst::StmtBlock(context));
    default:
        throw std::runtime_error(
            "Builder: not a statement: " + std::string(syn::nodeKindName(context.kind())));
    }
}

/*
stmtList : stmt (SEP? stmt)* SEP? ;
*/
Value Builder::visitStmtList(cst::StmtList context) {
    ENTER("StmtList");
    node_ptr_t block = createNodeAs<StmtBlockLoad>();
    setNodeTokenRangeByContext(block, context);
    node_ptr_t rep = createNodeAs<RepeatedLoad>("Stmt");
    setNodeTokenRangeByContext(rep, context);
    for (const syn::Node stmt : context->nodes()) {
        if (stmt.is(NK::Error)) {
            continue;
        }
        // A rule is a declaration, which a module's top level writes (`visitDecl`). A tag in
        // front of `rule` lets it parse here as well; it is refused with a located diagnostic
        // and leaves the block no statement, so the rest of the block still compiles.
        if (stmt.is(NK::RuleDecl)) {
            diags_->of(SemanticDiag::RuleNotTopLevel)
                .at(rangeOf(stmt.firstToken(), stmt.lastToken()))
                .commit();
            continue;
        }
        *rep << any2node(visitStmt(stmt));
    }
    *block << rep;
    LEAVE("StmtList");
    return block;
}

/*
importDecl : IMPORT (moduleName (AS identDef)? | (importItem | bracedImports) FROM moduleName) ;
*/
Value Builder::visitImportDecl(cst::ImportDecl context) {
    ENTER("ImportDecl");
    auto import_ = std::make_shared<ImportLoad>();
    // Where the import is: a module that is not found is reported here.
    import_->setTokenRange(extractTokenRangeFromContext(context));
    if (context->get<cst::ModuleName>()) {
        import_->setPath(context->get<cst::ModuleName>()->text());
    }
    if (context->get<cst::IdentDef>()) {
        // `import m as x`: the module under another name (design principles 14.2).
        import_->setAs(Reference(context->get<cst::IdentDef>()->text()));
    } else if (context->get<cst::BracedImports>() || context->get<cst::ImportItem>()) {
        // importItem : identDef ('as' identDef)? -- the name in the module, then the name
        // it has here. `import a from m` is `import { a } from m` (design principles 14.2).
        std::vector<Reference> refs;
        std::vector<Reference> locals;
        bool renamed     = false;
        const auto items = context->get<cst::BracedImports>()
                               ? context->get<cst::BracedImports>()->all<cst::ImportItem>()
                               : context->all<cst::ImportItem>();
        for (const auto item : items) {
            const auto name  = item->get<cst::IdentDef>(0);
            const auto local = item->get<cst::IdentDef>(1);
            if (!name) {
                continue;
            }
            refs.emplace_back(name->text());
            locals.emplace_back(local ? local->text() : name->text());
            renamed = renamed || static_cast<bool>(local);
        }
        import_->setRefs(refs);
        if (renamed) {
            import_->setLocals(locals);
        }
    }
    imports_.push_back(import_);
    LEAVE("ImportDecl");
    return Value();
}

/*
exportDecl : EXPORT (dataDecl | typeDecl | bracedIdents) ;
*/
Value Builder::visitExportDecl(cst::ExportDecl context) {
    ENTER("ExportDecl");
    node_ptr_t res = nullptr;
    if (context->get<cst::DataDecl>()) {
        res                  = any2node(visitDataDecl(context->get<cst::DataDecl>(), true));
        const auto &dataDecl = res->loadAs<DataDeclLoad>();
        for (const auto &ref : dataDecl->refs()) {
            export_->addRef(ref);
        }
    } else if (context->get<cst::TypeDecl>()) {
        res = any2node(visitTypeDecl(context->get<cst::TypeDecl>()));
        export_->addRef(res->loadAs<TypeDeclLoad>()->ref());
    } else if (context->get<cst::BracedIdents>()) {
        for (const auto ident :
             context->get<cst::BracedIdents>()->get<cst::IdentList>()->all<cst::IdentDef>()) {
            export_->addRef(qualifyRef(Reference(ident->text())));
        }
    }
    LEAVE("ExportDecl");
    if (res) {
        return res;
    } else {
        return Value();
    }
}

/*
usingNamespaceDecl : USING NAMESPACE identRef ;
*/
Value Builder::visitUsingNamespaceDecl(cst::UsingNamespaceDecl context) {
    ENTER("UsingNamespaceDecl");
    // As written: what it names is found where it is used (design principles 14.2).
    Reference ref        = value_cast<Reference>(visitIdentRef(context->get<cst::IdentRef>()));
    node_ptr_t usingNode = createNodeAs<UsingNamespaceLoad>(ref);
    setNodeTokenRangeByContext(usingNode, context);
    LEAVE("UsingNamespaceDecl");
    return usingNode;
}

/*
blockStmt  : stmtBlock ;
*/
Value Builder::visitBlockStmt(cst::BlockStmt context) {
    ENTER("BlockStmt");
    node_ptr_t res = any2node(visitStmtBlock(context->get<cst::StmtBlock>()));
    // A decorator before a block decorates the block as a function of no parameters called where
    // it is written (docs/reference/tags.cn.md 1): the decorators are the block's second child. The
    // removed spellings and the retired attribute keep their own explanation.
    node_ptr_t decorators = nullptr;
    for (const auto &anno : context->all<cst::FuncAnno>()) {
        if (rejectParenthesizedName(anno) || rejectVjpAnnotation(anno) ||
            rejectRetiredAttribute(anno)) {
            continue;
        }
        if (!decorators) {
            decorators = createNodeAs<RepeatedLoad>("FuncAnno");
        }
        *decorators << any2node(visitFuncAnno(anno));
    }
    if (decorators) {
        *res << decorators;
    }
    // The tag uses written before the block (`#tag { ... }`, design principles 9.2): a third
    // child, after the decorators.
    addTagUses(res, context);
    LEAVE("BlockStmt");
    return res;
}

/*
stmtBlock  : 'sync'? blockBody ;
A block that carries `atomic` is the body of an `each` family node and is written after its `do`
(eachAtomicBody in the parser): the scanner's word is read here so that the block the each body
builds keeps the flag and the locks the block builder reads.
*/
Value Builder::visitStmtBlock(cst::StmtBlock context) {
    ENTER("StmtBlock");
    // A block is a scope of value names: a `let`/`var` binds its names for the rest of the block,
    // and a body variable placed inside the block connects its entries to those bindings
    // (graph.cn.md 3.6).
    pushValueScope();
    node_ptr_t blockNode = nullptr;
    if (context->get<cst::StmtList>()) {
        blockNode = any2node(visitStmtList(context->get<cst::StmtList>()));
        if (context->tok(TK::KwSync)) {
            // If SYNC is present, we treat this as a synchronous block statement.
            unwrapNodeAs<StmtBlockLoad>(blockNode)->sync();
        }
    } else {
        // If no statements are present, we create an empty block.
        blockNode = createNodeAs<StmtBlockLoad>();
        setNodeTokenRangeByContext(blockNode, context);
        *blockNode << createNodeAs<RepeatedLoad>("Stmt");
    }
    if (context->tok(TK::KwAtomic)) {
        unwrapNodeAs<StmtBlockLoad>(blockNode)->setAtomic();
        if (const auto list = context->get<cst::DataList>()) {
            // The resources the block locks, as expressions; the block builder reads them by this
            // name, so the decorators and tags that join the block later keep their places.
            //
            // The expressions are visited into the container the block reads rather than wrapped
            // by it: `visitDataList` makes a `Data` container and puts each expression in it, and a
            // node a container holds cannot be attached to a second one (`operator<<` takes a node
            // only while it belongs to no container, tree.h). One list, one parent.
            node_ptr_t locks = createNodeAs<RepeatedLoad>("AtomicLock");
            setNodeTokenRangeByContext(locks, list);
            locks->reserveChildren(list->exprs().size());
            for (const auto &dataExpr : list->exprs()) {
                *locks << any2node(visitExpr(dataExpr));
            }
            *blockNode << locks;
        }
    }
    popValueScope();
    LEAVE("StmtBlock");
    return blockNode;
}

/*
blockExpr  : stmtBlock | dataExpr ;
The tree has no node for the rule: the block or the expression itself is the child.
*/
Value Builder::visitBlockExpr(syn::Node context) {
    node_ptr_t res = nullptr;
    if (context.is(NK::StmtBlock)) {
        res = any2node(visitStmtBlock(cst::StmtBlock(context)));
    } else if (context) {
        node_ptr_t expr = any2node(visitExpr(context));
        node_ptr_t stmt = createNodeAs<ExprStmtLoad>();
        setNodeTokenRangeByContext(stmt, context);
        res = createNodeAs<StmtBlockLoad>();
        setNodeTokenRangeByContext(res, context);
        node_ptr_t rep = createNodeAs<RepeatedLoad>("Stmt");
        setNodeTokenRangeByContext(rep, context);
        *stmt << expr;
        *rep << stmt;
        *res << rep;
    }
    return res;
}
/*
        | ('export')? 'tag' identDef '=' bracketIdents ;
A tag is a name in the namespace of functions and types (design principles 9.2). The AST keeps
the positions as a bit set (TagPosition), the type parameters and the condition as written, the
parameters as written, the members of a group and the passes its declaration names; the GCT
builder registers the tag with them.
*/
Value Builder::visitTagDecl(cst::TagDecl context) {
    ENTER("TagDecl");
    // The name is written as a definition (`identDef`), not a reference: `tag name on ...`.
    const auto name     = context->get<cst::IdentDef>();
    Reference ref       = qualifyRef(Reference(name ? name->text() : std::string{}));
    node_ptr_t declNode = createNodeAs<TagDeclLoad>(ref);
    setNodeTokenRangeByContext(declNode, context);
    auto decl = declNode->loadAs<TagDeclLoad>();
    decl->setDoc(docOf(context));

    if (const auto typeParams = context->get<cst::TypeParams>()) {
        for (const auto ident : typeParams->all<cst::IdentDef>()) {
            decl->addTypeParam(ident->text());
        }
    }
    if (const auto params = context->get<cst::ParentParams>()) {
        const auto paired = params->get<cst::PairedParams>();
        for (const auto pair : paired->all<cst::KeyParamPair>()) {
            TagDeclLoad::Param param;
            if (const auto name = pair->get<cst::IdentDef>()) {
                param.name = name->text();
            }
            if (const auto type = pair->type()) {
                param.type     = std::string(type->sourceText());
                param.typeNode = any2node(visitType(type));
            }
            decl->addParam(std::move(param));
        }
    }

    if (const auto group = context->get<cst::BracketIdents>()) {
        // `tag finite_math = [no_nans, no_infs]`: a group of tags, written where any of them
        // may be written. It has no facts of its own (design principles 9.2).
        if (const auto list = group->get<cst::IdentList>()) {
            for (const auto ident : list->all<cst::IdentDef>()) {
                decl->addAlias(qualifyRef(Reference(ident->text())));
            }
        }
    } else {
        if (const auto positions = context->get<cst::TagPositions>()) {
            for (const auto ident : positions->all<cst::IdentDef>()) {
                const std::string name(ident->text());
                if (const auto position = camel::core::tag::positionFromName(name)) {
                    decl->addPosition(static_cast<TagPosition>(*position));
                }
            }
        }

        if (const auto when = context->get<cst::WhenClause>()) {
            // The condition is kept both as an expression and as written, without the `when`
            // word. The expression is what the compiler reads to learn which type parameters a
            // function argument must satisfy; the text stays for the declaration's dump.
            decl->setWhenExpr(any2node(visitExpr(when->expr())));
            decl->setWhen(std::string(when->expr().sourceText()));
        }
    }

    if (context->tok(TK::KwExport)) {
        export_->addRef(ref);
    }
    LEAVE("TagDecl");
    return declNode;
}

/*
tagUse : '#' (tagRef | '[' (tagRef (',' tagRef)* ','?)? ']') ;
*/
std::vector<node_ptr_t> Builder::tagUsesOf(cst::TagUse context, uint32_t scope) {
    std::vector<node_ptr_t> uses;
    for (const auto ref : context->all<cst::TagRef>()) {
        const auto name = value_cast<Reference>(visitIdentRef(ref->get<cst::IdentRef>()));
        node_ptr_t use  = createNodeAs<TagUseLoad>(name);
        use->loadAs<TagUseLoad>()->setScope(scope);
        setNodeTokenRangeByContext(use, ref);
        if (const auto arguments = ref->get<cst::ParentArgues>()) {
            // A tag whose arguments are names, not values (`#impl(f)`): each argument is the
            // name as written, carried as a string constant. Whether the name is a tag is the
            // GIR builder's question; here it is only text.
            const auto id = camel::core::tag::find(name.toString());
            const camel::core::tag::Decl *decl =
                id.has_value() ? camel::core::tag::get(*id) : nullptr;
            if (decl != nullptr && decl->names) {
                node_ptr_t dataList = createNodeAs<RepeatedLoad>("Data");
                setNodeTokenRangeByContext(dataList, arguments);
                const syn::TokenBuffer &tokens = context.tree()->tokens();
                std::string current;
                const auto flush = [&]() {
                    if (!current.empty()) {
                        node_ptr_t literalNode =
                            createNodeAs<LiteralLoad>(Literal(LiteralType::String, current));
                        setNodeTokenRangeByContext(literalNode, arguments);
                        *dataList << literalNode;
                        current.clear();
                    }
                };
                for (size_t i = arguments->firstToken().index();
                     i <= arguments->lastToken().index() && i < tokens.size();
                     ++i) {
                    if (syn::isTrivia(tokens[i].kind)) {
                        continue;
                    }
                    const std::string_view text = tokens.text(i);
                    if (text == "(" || text == ")") {
                        flush();
                    } else if (text == ",") {
                        flush();
                    } else {
                        current += text;
                    }
                }
                flush();
                *use << dataList;
                uses.push_back(use);
                continue;
            }
            const ArgumentValues args = value_cast<ArgumentValues>(visitParentArgues(arguments));
            if (args.named && args.named->size() > 0) {
                // A tag takes positional arguments only: it names its parameters where it is
                // declared, and the pass that reads the tag matches them by position.
                diags_->of(SemanticDiag::TagArgumentNamed)
                    .at(rangeOf(arguments->firstToken(), arguments->lastToken()))
                    .commit(args.named->at(0)->load()->toString());
            }
            *use << args.data;
        }
        uses.push_back(use);
    }
    return uses;
}

void Builder::addTagUses(const node_ptr_t &owner, const syn::Node &context) {
    if (node_ptr_t list = tagUseListOf(context)) {
        *owner << list;
    }
}

void Builder::addInheritedTagUses(const node_ptr_t &owner) {
    if (namespaceTagScopes_.empty()) {
        return;
    }
    node_ptr_t list = createNodeAs<RepeatedLoad>("InheritedTagUse");
    for (const NamespaceTagScope &scope : namespaceTagScopes_) {
        for (const node_ptr_t &use : scope.uses) {
            *list << use->clone();
        }
    }
    if (list->size() == 0) {
        return;
    }
    list->load()->setTokenRange(owner->load()->tokenRange());
    // A function declaration keeps its `FuncData` as the last child (GCT reads the last child as
    // the data of the declaration). A tag list is a sibling written before it, as an own tag
    // list is, so the inherited list goes before that child instead of after it.
    node_ptr_t funcData;
    if (!owner->empty()) {
        if (std::dynamic_pointer_cast<FuncDataLoad>(owner->back()->load()) != nullptr) {
            funcData = owner->takeAt(owner->size() - 1);
        }
    }
    *owner << list;
    if (funcData != nullptr) {
        *owner << funcData;
    }
}

/// The tag uses written in `context`, as one repeated node, or null when there are none. Kept
/// apart from addTagUses because a module's tags belong to a node (the module's) that is made
/// after the declaration has been visited.
node_ptr_t Builder::tagUseListOf(const syn::Node &context) {
    node_ptr_t list = nullptr;
    for (const auto tagUse : context->all<cst::TagUse>()) {
        for (const auto &use : tagUsesOf(tagUse)) {
            if (!list) {
                list = createNodeAs<RepeatedLoad>("TagUse");
                setNodeTokenRangeByContext(list, tagUse);
            }
            *list << use;
        }
    }
    return list;
}
/*
namespaceDecl : frontMatter? 'namespace' identRef '{' SEP? (namespaceItem SEP?)* '}'
*/
Value Builder::visitNamespaceDecl(cst::NamespaceDecl context) {
    ENTER("NamespaceDecl");
    // A namespace carries facts as tags, never a decorator (design principles 9.1, 9.2).
    for (const auto &funcAnno : context->all<cst::FuncAnno>()) {
        rejectDecoratorOnDeclaration(
            funcAnno,
            "a decorator decorates a function or a block, not a namespace declaration; a "
            "namespace takes tags");
    }
    const Reference nsRef = value_cast<Reference>(visitIdentRef(context->get<cst::IdentRef>()));

    // Tags written before the block are read in the scope that encloses it, and hold for the
    // declarations written directly in the block and recursively for its nested namespaces.
    // Each tagged block is one scope with its own id; a member carries the tags of every
    // enclosing scope, outer first. A use carries the id so a fact can be attributed to the
    // namespace whose tag it was and an inner namespace tag can win over an outer one.
    const size_t previousTagScopes = namespaceTagScopes_.size();
    std::vector<cst::TagUse> scopeTagUses;
    for (const auto tagUse : context->all<cst::TagUse>()) {
        scopeTagUses.push_back(tagUse);
    }
    if (!scopeTagUses.empty()) {
        const uint32_t scopeId = nextNamespaceTagScope_++;
        if (!namespaceTagUses_) {
            namespaceTagUses_ = createNodeAs<RepeatedLoad>("NamespaceTagUse");
            setNodeTokenRangeByContext(namespaceTagUses_, scopeTagUses.front());
        }
        NamespaceTagScope scope;
        scope.id = scopeId;
        for (const auto tagUse : scopeTagUses) {
            for (const node_ptr_t &use : tagUsesOf(tagUse, scopeId)) {
                *namespaceTagUses_ << use;
                scope.uses.push_back(use);
            }
        }
        namespaceTagScopes_.push_back(std::move(scope));
    }

    const size_t previousSize = namespaceStack_.size();
    pushNamespace(nsRef);

    // The `using namespace` of the block apply to the declarations of the block (design
    // principles 14.2), wherever in the block they are written: each declaration carries them,
    // and they are not declarations of the module.
    std::vector<Reference> usings;
    for (const syn::Node item : context->nodes()) {
        if (item.is(NK::UsingNamespaceDecl)) {
            const auto using_ = cst::UsingNamespaceDecl(item);
            usings.push_back(value_cast<Reference>(visitIdentRef(using_->get<cst::IdentRef>())));
        }
    }
    std::vector<node_ptr_t> nodes;
    for (const syn::Node item : context->nodes()) {
        if (item.is(NK::Error) || item.is(NK::IdentRef) || item.is(NK::UsingNamespaceDecl) ||
            item.is(NK::TagUse) || item.is(NK::FuncAnno)) {
            continue;
        }
        // A nested namespace is a declaration that takes the tags through its own scope; its
        // members already carry the enclosing scopes' tags, so they are not added twice here.
        const bool nestedNamespace = item.is(NK::NamespaceDecl);
        const auto remember        = [&](const node_ptr_t &node) {
            if (!node) {
                return;
            }
            nodes.push_back(node);
            if (nestedNamespace || node->load()->type() != LoadType::Stmt) {
                return;
            }
            const StmtType stmtType = node->loadAs<StmtLoad>()->stmtType();
            if (stmtType == StmtType::Func || stmtType == StmtType::Type) {
                addInheritedTagUses(node);
            }
        };
        Value res = visitDecl(item);
        if (!res.has_value()) {
            continue;
        }
        if (res.type() == typeid(node_ptr_t)) {
            remember(any2node(res));
        } else if (res.type() == typeid(std::vector<node_ptr_t>)) {
            for (const node_ptr_t &node : value_cast<std::vector<node_ptr_t>>(res)) {
                remember(node);
            }
        }
    }

    // Each declaration of the block knows the block it is written in; a function knew it when
    // it was built (the builder there records the namespace stack), and every other declaration
    // learns it here. A nested namespace's declarations already know their own blocks.
    for (const node_ptr_t &node : nodes) {
        if (node->load()->type() == LoadType::Stmt) {
            auto &load = *node->loadAs<StmtLoad>();
            if (load.declaredIn().empty()) {
                load.setDeclaredIn(namespaceStack_);
            }
            if (!usings.empty()) {
                load.addScopeUsings(usings);
            }
        }
    }
    namespaceTagScopes_.resize(previousTagScopes);
    popNamespace(previousSize);
    LEAVE("NamespaceDecl");
    return nodes;
}

/*
dataDecl   : (LET | VAR) carrier (':' typeList)? '=' dataList ;
*/
Value Builder::visitDataDecl(cst::DataDecl context, bool topLevel) {
    ENTER("DataDecl");
    bool isVar = false;
    if (context->tok(TK::KwVar)) {
        isVar = true;
    }
    // carrier : identList | parentIdents
    // A parenthesized carrier destructures a tuple; the parser refuses `{` and `[` here, so a
    // declaration never binds the fields of a struct or the elements of an array.
    cst::IdentList identList = context->get<cst::IdentList>();
    if (auto parent = context->get<cst::ParentIdents>()) {
        identList = parent->get<cst::IdentList>();
    }
    vector<Reference> refs;
    std::vector<cst::IdentDef> bindingIdents;
    for (const auto ident : identList->all<cst::IdentDef>()) {
        refs.push_back(topLevel ? qualifyRef(Reference(ident->text())) : Reference(ident->text()));
        bindingIdents.push_back(ident);
    }
    node_ptr_t dataDeclNode = createNodeAs<DataDeclLoad>(isVar, refs);
    setNodeTokenRangeByContext(dataDeclNode, context);
    unwrapNodeAs<DataDeclLoad>(dataDeclNode)->setDoc(docOf(context));
    if (context->get<cst::TypeList>()) {
        *dataDeclNode << any2node(visitTypeList(context->get<cst::TypeList>()));
    } else {
        node_ptr_t typeListNode = createNodeAs<RepeatedLoad>("Type");
        *dataDeclNode << typeListNode;
    }

    if (context->get<cst::DataList>()) {
        *dataDeclNode << any2node(visitDataList(context->get<cst::DataList>()));
    } else {
        // `export let inf: float`: no right side, the value the C++ module supplies.
        node_ptr_t none = createNodeAs<RepeatedLoad>("Data");
        setNodeTokenRangeByContext(none, context);
        *dataDeclNode << none;
    }
    std::vector<camel::source::SemanticPart> parts;
    if (context->tok(TK::KwLet)) {
        parts.push_back(semanticPart(
            camel::source::SemanticRole::Keyword,
            deriveAstAnchorOrigin(dataDeclNode, context->tok(TK::KwLet), "ast.data.let"),
            -1,
            "let"));
    } else if (context->tok(TK::KwVar)) {
        parts.push_back(semanticPart(
            camel::source::SemanticRole::Keyword,
            deriveAstAnchorOrigin(dataDeclNode, context->tok(TK::KwVar), "ast.data.var"),
            -1,
            "var"));
    }
    for (size_t i = 0; i < refs.size(); ++i) {
        parts.push_back(semanticPart(
            camel::source::SemanticRole::BindingName,
            (i < bindingIdents.size()
                 ? deriveAstAnchorOrigin(dataDeclNode, bindingIdents[i], "ast.data.binding")
                 : nodeOrigin(dataDeclNode)),
            static_cast<int32_t>(i),
            refs[i].ident()));
    }
    parts.push_back(semanticPart(
        camel::source::SemanticRole::ValueProducer,
        nodeOrigin(dataDeclNode->atAs<RepeatedLoad>(1)),
        -1,
        "initializer"));
    registerAstSemanticBundle(dataDeclNode, std::move(parts));
    if (!topLevel && !bindingIdents.empty()) {
        // A `let`/`var` binds its names for the rest of the block it stands in (after its
        // initializers: a binding does not read itself), so a body variable placed below it
        // connects an entry to the name (graph.cn.md 3.6).
        for (const auto &ident : bindingIdents) {
            bindValueName(std::string(ident->text()));
        }
    }
    LEAVE("DataDecl");
    return dataDeclNode;
}

/*
typeDecl
    : TYPE identRef ('<' identDef (',' identDef)* ','? ('>' | '>='))? ('=' typeExpr)?
    ;
*/
/*
resourceDecl -- the production is written where it is parsed, at `ParserImpl::parseResourceDecl`
(syntax/parser.cpp); this visitor reads the same tree. The words after the name come from the
parse layer's table (`kResourceModifierWords`), so neither this file nor the parser spells them.
*/
Value Builder::visitResourceDecl(cst::ResourceDecl context) {
    ENTER("ResourceDecl");
    const auto name = context->get<cst::IdentDef>();
    node_ptr_t declNode =
        createNodeAs<ResourceDeclLoad>(qualifyRef(Reference(name ? name->text() : std::string{})));
    setNodeTokenRangeByContext(declNode, context);
    auto decl = declNode->loadAs<ResourceDeclLoad>();
    decl->setDoc(docOf(context));
    if (const auto group = context->get<cst::BracketIdents>()) {
        decl->setGroup(true);
        if (const auto list = group->get<cst::IdentList>()) {
            for (const auto member : list->all<cst::IdentDef>()) {
                // A member is a name as written: `console` is the resource every program has,
                // and `m::r` one of another module's. An enclosing namespace is not implied
                // (a group may name a standard resource from inside a namespace block).
                decl->addMember(Reference(member->text()));
            }
        }
    } else {
        // The words after the name are the modifiers, contextual words kept as tokens of this
        // declaration (so the tree stays lossless) rather than child nodes (design principles 3.3).
        // Which words there are is the table's answer (`kResourceModifierWords`), not a list here:
        // a word the table does not name is not read. The parser accepts only what the table has,
        // so nothing else reaches this loop.
        for (size_t i = 0; i < context->childCount(); ++i) {
            const auto child = context->child(i);
            if (!child.isToken()) {
                continue;
            }
            if (const std::optional<size_t> index = resourceModifierIndex(child.text());
                index.has_value()) {
                decl->setModifier(*index, true);
                const auto token = child.token();
                decl->setModifierRange(*index, rangeOf(token));
            }
        }
    }
    if (context->tok(TK::KwExport)) {
        // `export resource` is this declaration, not an `ExportDecl` around it (the word
        // `resource` follows `export`): it is exported like a type or a data declaration.
        export_->addRef(decl->ref());
    }
    LEAVE("ResourceDecl");
    return declNode;
}

/*
resourceClause : ('spelling'? ('pure' | 'panic')* ('uses' useEntry (',' useEntry)* | 'pure')*)
useEntry : 'var'? identRef
*/
Value Builder::visitResourceClause(cst::ResourceClause context) {
    ENTER("ResourceClause");
    node_ptr_t clauseNode = createNodeAs<ResourceClauseLoad>();
    setNodeTokenRangeByContext(clauseNode, context);
    auto clause = unwrapNodeAs<ResourceClauseLoad>(clauseNode);
    // The clause's words (`spelling`, `pure`, `panic`) are read by the clause component
    // (`readClauseWords`), which is the one place that tells them apart: the tokens run together
    // without white space, so a leading `pure` is the word while `uses pure` names a resource of
    // that name, and `panic` stands beside `pure` (design principles 3.6) with no list to follow.
    // This visit builds the node out of what that reading gives it and then reads the entries.
    const ClauseWords words = readClauseWords(context->text());
    clause->setSpelling(words.spelling);
    if (words.pure) {
        clause->setPure(true);
    }
    if (words.panic) {
        clause->setPanic(true);
    }
    for (const auto entry : context->all<cst::UsesEntry>()) {
        // One resource, and whether it is written with `var` (design principles 3.3): the entry
        // reads the resource without it and writes the resource with it. An entry that names no
        // resource is the `*` every resource is written as (docs/reference/evaluation.cn.md 6.6).
        // The entry's own token range goes with it, so a clause that breaks the rule is reported
        // where the word belongs.
        const auto ident = entry->get<cst::IdentRef>();
        if (!ident) {
            clause->addUseStar(entry->has(TK::KwVar), extractTokenRangeFromContext(entry));
            continue;
        }
        clause->addUse(
            value_cast<Reference>(visitIdentRef(ident)),
            entry->has(TK::KwVar),
            extractTokenRangeFromContext(ident));
    }
    if (context->get<cst::OnlySelector>()) {
        clause->setOnly(true);
    }
    for (const auto entry : context->all<cst::OnlySelector>()) {
        ResourceClauseLoad::OnlySelector selector;
        selector.writable = entry->has(TK::KwVar);
        selector.range    = extractTokenRangeFromContext(entry);
        const auto ident  = entry->get<cst::IdentRef>();
        if (ident) {
            selector.kind     = ResourceClauseLoad::OnlySelector::Kind::Name;
            selector.resource = value_cast<Reference>(visitIdentRef(ident));
        } else {
            selector.kind = entry->text().find('*') != std::string::npos
                                ? ResourceClauseLoad::OnlySelector::Kind::Star
                                : ResourceClauseLoad::OnlySelector::Kind::Handle;
        }
        clause->addOnly(std::move(selector));
    }
    LEAVE("ResourceClause");
    return clauseNode;
}

Value Builder::visitTypeDecl(cst::TypeDecl context) {
    ENTER("TypeDecl");
    // A type decorator is a type function applied to the declared type (design principles 9.1):
    // `@D type T = E` is `type T = D<E>`, `@D<a>` makes the declared type the last type argument,
    // a generic declaration is decorated per instance, and a struct or enum is decorated with the
    // named type it declares. The decorators apply bottom-up, so `@A @B type T = E` is
    // `A<B<E>>`. Their heads are kept on the declaration for the compiler to apply; a decorated
    // declaration must have a right-hand side.
    std::vector<cst::FuncAnno> annotations;
    for (const auto funcAnno : context->all<cst::FuncAnno>()) {
        annotations.push_back(funcAnno);
    }
    bool rejected = false;
    for (const auto funcAnno : annotations) {
        const std::string annotation = funcAnno->get<cst::IdentRef>()->text();
        if (funcAnno->get<cst::ParentIdents>() && annotation != "numeric" && annotation != "vjp" &&
            annotation != "jvp") {
            diags_->of(SemanticDiag::InvalidAnnotation)
                .at(rangeOf(funcAnno->firstToken(), funcAnno->lastToken()))
                .commit(
                    annotation,
                    "a type decorator writes its arguments in '<...>', not '(...)': write '@" +
                        annotation + "<...>' before the type declaration; the old '@" + annotation +
                        "(...)' spelling of an annotation is written '@" + annotation + "<...>'");
            rejected = true;
            continue;
        }
        if (rejectParenthesizedName(funcAnno) || rejectVjpAnnotation(funcAnno) ||
            rejectRetiredAttribute(funcAnno)) {
            rejected = true;
            continue;
        }
        if (funcAnno->get<cst::AngledValues>()) {
            diags_->of(SemanticDiag::InvalidAnnotation)
                .at(rangeOf(funcAnno->firstToken(), funcAnno->lastToken()))
                .commit(
                    annotation,
                    "a type decorator's arguments are types: write '@" + annotation +
                        "<...>' before the type declaration");
            rejected = true;
            continue;
        }
        if (!context->type()) {
            diags_->of(SemanticDiag::InvalidAnnotation)
                .at(rangeOf(funcAnno->firstToken(), funcAnno->lastToken()))
                .commit(
                    annotation,
                    "a type decorator decorates a type declaration with a right-hand side; this "
                    "type declaration has none");
            rejected = true;
        }
    }
    Reference ref = qualifyRef(value_cast<Reference>(visitIdentRef(context->get<cst::IdentRef>())));

    node_ptr_t typeDeclNode = createNodeAs<TypeDeclLoad>(ref);
    setNodeTokenRangeByContext(typeDeclNode, context);
    unwrapNodeAs<TypeDeclLoad>(typeDeclNode)->setDoc(docOf(context));
    // A reference declaration writes `&` on its name; `of` after it names the owner of a derived
    // reference. The owner and the right-hand side are both the declaration's one type child; a
    // declaration writes at most one of them.
    const bool referenceDeclaration = context->has(TK::Amp);
    bool derivedDeclaration         = false;
    if (referenceDeclaration) {
        for (size_t i = 0; i < context->childCount(); ++i) {
            const syntax::Child child = context->child(i);
            if (!child.isNode() && child.text() == "of") {
                derivedDeclaration = true;
                break;
            }
        }
        unwrapNodeAs<TypeDeclLoad>(typeDeclNode)->setReference(true);
        unwrapNodeAs<TypeDeclLoad>(typeDeclNode)->setDerived(derivedDeclaration);
    }
    // A parameter of a type function is a type name or a compile-time value (design principles
    // 7.6): `type Pair<T> = (T, T)` names types, `type Buf<T, constas n: int> = T[n]` also takes
    // the value a use writes at that position. The names are kept in the order written, which is
    // the order a use gives its arguments in; a value is kept beside them, with the type it is
    // declared at and the default it may write, in the node a parameter of a function is
    // (`NamedPairLoad`), so that the two lists of parameters are read alike.
    std::vector<std::string> params;
    std::vector<node_ptr_t> valueParams;
    for (const auto param : context->all<cst::TypeParam>()) {
        const auto ident       = param->get<cst::IdentDef>();
        const std::string name = ident ? ident->text() : std::string("_");
        params.push_back(name);
        if (!param->has(TK::KwConstas)) {
            continue;
        }
        node_ptr_t valueNode =
            createNodeAs<NamedPairLoad>(Reference(name), false, false, false, true);
        setNodeTokenRangeByContext(valueNode, param);
        // A value parameter writes its type; one that does not keeps a pair with no type child, as
        // a `constas` parameter of a function does, so that the semantic stage reports the type it
        // needs instead of the parser refusing the text (design principles 7.4).
        if (param->type()) {
            *valueNode << any2node(visitType(param->type()));
            node_ptr_t dataExprOptNode = createNodeAs<OptionalLoad>("DataExpr");
            if (param->expr()) {
                setNodeTokenRangeByContext(dataExprOptNode, param->expr());
                *dataExprOptNode << any2node(visitExpr(param->expr()));
            }
            *valueNode << dataExprOptNode;
        }
        valueParams.push_back(valueNode);
    }
    if (!params.empty()) {
        unwrapNodeAs<TypeDeclLoad>(typeDeclNode)->setParams(std::move(params));
    }

    node_ptr_t typeOptNode = createNodeAs<OptionalLoad>("Type");
    if (context->type()) {
        setNodeTokenRangeByContext(typeOptNode, context->type());
        node_ptr_t typeNode = any2node(visitType(context->type()));
        *typeOptNode << typeNode;
    }

    *typeDeclNode << typeOptNode;
    for (const node_ptr_t &valueNode : valueParams) {
        *typeDeclNode << valueNode;
    }
    // A decorator head is the type function the annotation names, with the arguments written in
    // its angle brackets. The declared type is the last type argument and is supplied by the
    // compiler; keeping the head lets a generic declaration be decorated per instance and a
    // struct or enum be decorated with its named type.
    if (!rejected && !annotations.empty()) {
        node_ptr_t decorators = createNodeAs<RepeatedLoad>("TypeDecorator");
        setNodeTokenRangeByContext(decorators, context);
        for (const auto funcAnno : annotations) {
            Reference decorator =
                value_cast<Reference>(visitIdentRef(funcAnno->get<cst::IdentRef>()));
            node_ptr_t base = createNodeAs<RefTypeLoad>(decorator);
            setNodeTokenRangeByContext(base, funcAnno);
            node_ptr_t head = base;
            if (const auto angled = funcAnno->get<cst::AngledTypes>()) {
                node_ptr_t arguments = any2node(visitAngledTypes(angled));
                node_ptr_t applied   = createNodeAs<SpecTypeLoad>();
                setNodeTokenRangeByContext(applied, funcAnno);
                *applied << base << arguments;
                head = applied;
            }
            *decorators << head;
        }
        *typeDeclNode << decorators;
    }
    // The tag uses written before the type declaration (design principles 9.2): read when the
    // type is compiled, `on type` for the declaration and `on field` for its fields.
    addTagUses(typeDeclNode, context);
    LEAVE("TypeDecl");
    return typeDeclNode;
}

/*
retStmt    : 'return' dataList ;
*/
Value Builder::visitRetStmt(cst::RetStmt context) {
    ENTER("RetStmt");
    node_ptr_t exitNode = createNodeAs<ExitStmtLoad>(ExitType::Return);
    setNodeTokenRangeByContext(exitNode, context);
    if (context->get<cst::DataList>()) {
        *exitNode << any2node(visitDataList(context->get<cst::DataList>()));
    }
    LEAVE("RetStmt");
    return exitNode;
}

/// Any expression (what `dataExpr` derives).
Value Builder::visitExpr(syn::Node context) {
    switch (context.kind()) {
    case NK::RestValue:
        return visitRestValue(cst::RestValue(context));
    case NK::IfExpr:
    case NK::MatchExpr:
    case NK::MatchTypeExpr:
    case NK::StaticForExpr:
        return visitCtrlExpr(context);
    case NK::LoopExpr:
        return visitLoopExpr(cst::LoopExpr(context));
    case NK::EditExpr:
        return visitEditExpr(cst::EditExpr(context));
    case NK::ViewExpr:
        return visitViewExpr(cst::ViewExpr(context));
    case NK::EditActionExpr:
        return visitEditAction(cst::EditActionExpr(context));
    case NK::TryExpr:
        return visitTryExpr(cst::TryExpr(context));
    case NK::EachExpr:
        return visitEachExpr(cst::EachExpr(context));
    case NK::StaticLoopExpr:
        return visitStaticLoopExpr(cst::StaticLoopExpr(context));
    case NK::StaticCallExpr:
        return visitStaticCallExpr(cst::StaticCallExpr(context));
    case NK::StaticErrorExpr:
        return visitStaticErrorExpr(cst::StaticErrorExpr(context));
    case NK::AssignExpr:
        return visitAssignExpr(cst::AssignExpr(context));
    case NK::LogicalOrExpr:
        return visitLogicalOrExpr(cst::LogicalOrExpr(context));
    case NK::LogicalAndExpr:
        return visitLogicalAndExpr(cst::LogicalAndExpr(context));
    case NK::EqualityExpr:
        return visitEqualityExpr(cst::EqualityExpr(context));
    case NK::RelationalExpr:
        return visitRelationalExpr(cst::RelationalExpr(context));
    case NK::AdditiveExpr:
        return visitAdditiveExpr(cst::AdditiveExpr(context));
    case NK::MultiplicativeExpr:
    case NK::PowerExpr:
        // operand '^' operand: built as the multiplicative operators are.
        return visitMultiplicativeExpr(cst::MultiplicativeExpr(context));
    case NK::NullableExpr:
        return visitNullableExpr(cst::NullableExpr(context));
    case NK::OrExpr:
    case NK::AndExpr:
        return visitEagerLogicExpr(context);
    case NK::CastExpr:
    case NK::UnaryExpr:
        return visitUnaryExpr(context);
    case NK::LinkExpr:
        return visitLinkExpr(cst::LinkExpr(context));
    case NK::RangeExpr:
        return visitRangeExpr(cst::RangeExpr(context));
    case NK::AnnoExpr:
        return visitAnnoExpr(cst::AnnoExpr(context));
    case NK::AccessExpr:
        return visitAccessExpr(cst::AccessExpr(context));
    case NK::RefData:
        return visitRefData(cst::RefData(context));
    case NK::WhereExpr:
        return visitWhereExpr(cst::WhereExpr(context));
    case NK::ConstasData:
        return visitConstasData(cst::ConstasData(context));
    case NK::Literal:
        return visitLiteralData(cst::Literal(context));
    case NK::ArrayData:
        return visitArrayData(cst::ArrayData(context));
    case NK::StructData:
        return visitStructData(cst::StructData(context));
    case NK::TupleData:
        return visitTupleData(cst::TupleData(context));
    case NK::ShapeComp:
        return visitShapeComp(cst::ShapeComp(context));
    case NK::FuncData:
        return visitFuncData(cst::FuncData(context));
    default:
        throw std::runtime_error(
            "Builder: not an expression: " + std::string(syn::nodeKindName(context.kind())));
    }
}

/// Any type expression (what `typeExpr` and `typeOrData` derive).
Value Builder::visitType(syn::Node context) {
    switch (context.kind()) {
    case NK::TypeExpr:
        return visitTypeExpr(cst::TypeExpr(context));
    case NK::ArrayType:
        return visitArrayType(cst::ArrayType(context));
    case NK::ArrayDim:
        return visitArrayDim(cst::ArrayDim(context));
    case NK::SpecType:
        return visitSpecType(cst::SpecType(context));
    case NK::ConstData:
        return visitConstData(cst::ConstData(context));
    case NK::StructType:
        return visitStructType(cst::StructType(context));
    case NK::RefType:
        return visitRefType(cst::RefType(context));
    case NK::PackType:
        return visitPackType(cst::PackType(context));
    case NK::ParenType:
        return visitType(context.type());
    case NK::TupleType:
        return visitTupleType(cst::TupleType(context));
    case NK::FuncType:
        return visitFuncType(cst::FuncType(context));
    case NK::TypeOfExpr:
        return visitTypeOfExpr(cst::TypeOfExpr(context));
    case NK::MatchTypeType:
        return visitMatchTypeType(cst::MatchTypeType(context));
    case NK::StaticErrorType:
        return visitStaticErrorType(cst::StaticErrorType(context));
    case NK::EnumType:
        return visitEnumType(cst::EnumType(context));
    default:
        throw std::runtime_error(
            "Builder: not a type: " + std::string(syn::nodeKindName(context.kind())));
    }
}
