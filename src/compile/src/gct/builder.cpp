// Copyright (c) the OpenCML Organization
// SPDX-License-Identifier: MIT

// What this file owns: the lowering of a module's declarations -- its head, imports, exports, and
// the data, tag, resource, function, type, enum and struct declarations.

#include "builder.h"
#include <algorithm>
#include <exception>
#include <set>

#include "camel/compile/gct/function_condition.h"
#include "camel/compile/semantic_recorder.h"
#include "camel/core/context/context.h"
#include "camel/core/data/composite/array.h"
#include "camel/core/data/composite/struct.h"
#include "camel/core/data/composite/tuple.h"
#include "camel/core/error/diagnostics/messages/semantic.h"
#include "camel/core/module/userdef.h"
#include "camel/core/operator_names.h"
#include "camel/core/tags.h"
#include "camel/core/type/bytes.h"
#include "camel/core/type/collection.h"
#include "camel/core/type/composite/array.h"
#include "camel/core/type/composite/func.h"
#include "camel/core/type/composite/stream.h"
#include "camel/core/type/composite/struct.h"
#include "camel/core/type/composite/tuple.h"
#include "camel/core/type/enum.h"
#include "camel/core/type/native.h"
#include "camel/core/type/other.h"
#include "camel/core/type/ref.h"
#include "camel/core/type/text.h"
#include "camel/core/type/typecall.h"
#include "camel/core/type/typevar.h"
#include "camel/parse/ast/type.h"
#include "camel/parse/resource_clause.h"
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

// The resource model of a function type (docs/design/evaluation/resources.cn.md 4): short, as
// `Type` is.
namespace sem = camel::core::sem;
namespace res = camel::core::sem::resource;

Builder::Builder(
    const camel::core::context::context_ptr_t &context,
    const camel::core::module::module_ptr_t &module)
    : context_(camel::core::context::Context::handleOf(context)), module_(module) {
    typeScope_ = std::make_shared<Scope<Reference, Type *>>();
}

Reference defaultImportNamespace(const std::string &path);

pair<node_ptr_t, data_ptr_t>
Builder::makeRefData(const node_ptr_t &expr, std::optional<size_t> slot) {
    const string id    = std::to_string(idIndex_++);
    node_ptr_t refNode = tree_->makeNRef(id);
    *refNode << expr;
    if (slot.has_value() && expr != nullptr && expr->type() == NodeKind::DREF) {
        // The name the operand hoists is kept with the slot it was written at, so the type checker
        // reads the written name and its place from the tree (`Tree::hoistedLiteralNameOf`).
        tree_->setHoistedLiteralName(refNode, Tree::LiteralName{*slot, expr->name()});
    }
    data_ptr_t data = make_shared<RefData>(id);
    return make_pair(refNode, data);
}

bool Builder::flushPendingNames(const node_ptr_t &execNode) {
    const auto entry =
        std::find_if(pendingNames_.begin(), pendingNames_.end(), [&](const auto &candidate) {
            return candidate.first == execNode;
        });
    if (entry == pendingNames_.end() || entry->second.empty()) {
        return false;
    }
    for (const PendingName &name : entry->second) {
        auto [nameNode, nameData] = makeRefData(name.expr, name.slot);
        *execNode << nameNode;
        if (name.data != nullptr) {
            name.data->rename(
                std::dynamic_pointer_cast<camel::core::data::RefData>(nameData)->ref());
        }
    }
    entry->second.clear();
    return true;
}

pair<data_ptr_t, bool>
Builder::extractData(const node_ptr_t &node, node_ptr_t &execNode, std::optional<size_t> slot) {
    const data_ptr_t data = extractStaticDataFromNode(node);
    // An enclosing literal only fills the names among its own elements (CompositeData::refs),
    // so an inner literal with names of its own is an element computed like any other
    // expression: `((h, k), 1)` is `let a = (h, k)` then `(a, 1)`. Embedded as a constant it
    // kept its unresolved element types ("(ref, ref)") and its names were never filled.
    if (data && !isUnresolvedLiteral(data)) {
        if (node->type() == NodeKind::DREF) {
            // A name: read where the literal is built, unless an element computed after it is
            // hoisted first.
            auto entry = std::find_if(
                pendingNames_.begin(),
                pendingNames_.end(),
                [&](const auto &candidate) { return candidate.first == execNode; });
            if (entry == pendingNames_.end()) {
                pendingNames_.emplace_back(execNode, std::vector<PendingName>{});
                entry = std::prev(pendingNames_.end());
            }
            entry->second.push_back(
                PendingName{
                    std::dynamic_pointer_cast<camel::core::data::RefData>(data),
                    node,
                    slot.value_or(0)});
        }
        return make_pair(data, false);
    } else {
        // The names written before this element are used before it: they are hoisted ahead of it.
        flushPendingNames(execNode);
        auto [refNode, refData] = makeRefData(node);
        *execNode << refNode;
        return make_pair(refData, true);
    }
}

pair<data_ptr_t, bool> Builder::extractData(
    const node_ptr_t &node, node_ptr_t &execNode, bool &dangling, std::optional<size_t> slot) {
    auto [refData, dang] = extractData(node, execNode, slot);
    if (dang) {
        dangling = true;
    }
    return make_pair(refData, dang);
}

node_ptr_t Builder::attachLiteralOperands(const node_ptr_t &execNode, const node_ptr_t &literal) {
    tree_->setLiteralScope(execNode, literal);
    *execNode << literal;
    return execNode;
}

void Builder::initInnerTypes() {
    typeScope_->clear();
    // The integer types of docs/design/operators/integers, section 1: `i8`..`i64` and
    // `u8`..`u64`; `int` is the name `i64` is written under.
    typeScope_->insert(Reference("i8"), Type::Int8());
    typeScope_->insert(Reference("i16"), Type::Int16());
    typeScope_->insert(Reference("i32"), Type::Int32());
    typeScope_->insert(Reference("i64"), Type::Int64());
    typeScope_->insert(Reference("int"), Type::Int64());
    typeScope_->insert(Reference("u8"), Type::UInt8());
    typeScope_->insert(Reference("u16"), Type::UInt16());
    typeScope_->insert(Reference("u32"), Type::UInt32());
    typeScope_->insert(Reference("u64"), Type::UInt64());
    typeScope_->insert(Reference("f32"), Type::Float32());
    typeScope_->insert(Reference("f64"), Type::Float64());
    typeScope_->insert(Reference("float"), Type::Float64());
    typeScope_->insert(Reference("c64"), Type::Complex64());
    typeScope_->insert(Reference("c128"), Type::Complex128());
    // Reduced-precision tensor element types (design principles 8.3). They are names a
    // program writes only as an argument of an array spelling and of `from_bytes::<...>`; no
    // literal or scalar operator produces a value of either.
    typeScope_->insert(Reference("bf16"), Type::BFloat16());
    typeScope_->insert(Reference("f16"), Type::Float16());
    typeScope_->insert(Reference("bool"), Type::Bool());
    typeScope_->insert(Reference("string"), Type::String());
    // The type of binary data (design principles 14.5), a built-in name like `string`.
    typeScope_->insert(Reference("Bytes"), camel::core::type::BytesType::get());
    typeScope_->insert(Reference("void"), Type::Void());
    // The bottom type (design principles 3.6): `never` is the type of a function that never
    // returns and of an expression that leaves the function.
    typeScope_->insert(Reference("never"), Type::Never());
    // The built-in collection types, written `Map<K, V>` and `Set<T>` (design principles 14.5).
    typeScope_->insert(Reference("Map"), MapType::prototype());
    typeScope_->insert(Reference("Set"), SetType::prototype());
}

/*
Module(Ref ref) : ImportDecl* import, ExportDecl? export, Stmt* ;
*/

node_ptr_t Builder::visitModule(const AST::node_ptr_t &ast) {
    ENTER("Module");
    // The root of a file, and the module the file is; the file's name is its name.
    GUARD(ast->type() == AST::LoadType::Module, "Expected the module load at the root");
    // Extract different parts of the module node
    auto importNodes   = ast->atAs<AST::RepeatedLoad>(0);
    auto exportOptNode = ast->atAs<AST::OptionalLoad>(1);
    auto stmtNodes     = ast->atAs<AST::RepeatedLoad>(2);

    // The names the module exports: a type among them is exported as soon as it is declared,
    // for the modules that import this one back (see below).
    exportedRefs_.clear();
    if (!exportOptNode->empty()) {
        for (const Reference &ref : exportOptNode->front()->loadAs<AST::ExportLoad>()->getRefs()) {
            exportedRefs_.insert(ref.toString());
        }
    }
    for (const std::string &name : presetExports_) {
        exportedRefs_.insert(name);
    }
    presetExports_.clear();

    // Loading in steps (design principles 14.1: modules may import each other; the graph
    // model, 3.9.4). First every import is bound: the modules are found, nothing of them is
    // compiled. Then the module declares its types, compiling an imported module only when one
    // of its types is named. Then the imported modules are compiled as far as their
    // declarations, and only then the rest of this module. A module that imports this one back
    // finds it in the middle of this: with its types declared, and the rest of its
    // declarations known before any function body of the program is built. One import that
    // fails is reported and the others are still processed.
    importedModules_.clear();
    for (const auto &import : *importNodes) {
        try {
            visitImport(import);
        } catch (const BuildAbortException &) {
            continue;
        }
    }

    vector<node_ptr_t> decls;
    vector<node_ptr_t> stmts;

    node_ptr_t root = makeExec();

    // The tags of the namespace blocks of the module are kept beside the module node, with the
    // block each belongs to. The GIR builder resolves them against the declarations the blocks
    // contain; a module whose namespaces write no tag has no such child at all.
    attachNamespaceTagScopes(ast);

    // The namespaces the module declares, and the `using namespace` of its top level, which
    // apply to the whole module whatever their position (design principles 14.2).
    ownNamespaces_.clear();
    namespacePath_.clear();
    usingFrames_.clear();
    std::vector<Reference> moduleUsings;
    for (const auto &stmt : *stmtNodes) {
        if (stmt->type() != AST::LoadType::Stmt) {
            continue;
        }
        const auto &load = stmt->loadAs<AST::StmtLoad>();
        std::vector<std::string> path;
        switch (load->stmtType()) {
        case AST::StmtType::Func:
            path = stmt->loadAs<AST::FuncDeclLoad>()->ref().paths();
            break;
        case AST::StmtType::Type:
            path = stmt->loadAs<AST::TypeDeclLoad>()->ref().paths();
            break;
        case AST::StmtType::Data:
            if (!stmt->loadAs<AST::DataDeclLoad>()->refs().empty()) {
                path = stmt->loadAs<AST::DataDeclLoad>()->refs().front().paths();
            }
            break;
        case AST::StmtType::UsingNamespace:
            moduleUsings.push_back(stmt->loadAs<AST::UsingNamespaceLoad>()->ref());
            break;
        default:
            break;
        }
        std::string prefix;
        for (const std::string &part : path) {
            prefix += (prefix.empty() ? "" : "::") + part;
            ownNamespaces_.insert(prefix);
        }
    }
    usingFrames_.push_back(moduleUsings);
    tree_->addUsings(root, moduleUsings);
    // A top-level declaration is lowered in its namespace, with the `using namespace` of the
    // namespace blocks it is written in; the GIR builder finds them on its node.
    const auto visitTopLevel = [&](const AST::node_ptr_t &stmt) {
        std::vector<std::string> path;
        std::vector<std::string> blockPath;
        std::vector<Reference> usings;
        if (stmt->type() == AST::LoadType::Stmt) {
            const auto &load = stmt->loadAs<AST::StmtLoad>();
            // A module's top level is evaluated once, so a name written there is bound once and
            // no later statement rebinds it: a `var` there has nothing to rebind (design
            // principles 14.1). The refusal is here, where every top-level declaration is lowered
            // and nowhere else, so a module's own top level and an imported module's are the same
            // reading. A value the module keeps and its functions change is a resource (3.3).
            //
            // `var` and `let` are the same three characters in the same place, so the text to
            // write is known exactly and the refusal carries it as a fix: the registry marks this
            // code `edit`, and a case that applies the fix has to make the diagnostic go away.
            if (load->stmtType() == AST::StmtType::Data &&
                stmt->loadAs<AST::DataDeclLoad>()->isVar()) {
                const TokenRange keyword = load->tokenRange();
                diags_->of(SemanticDiag::TopLevelVarMutable)
                    .at(keyword)
                    .fix("write 'let'", TokenRange{keyword.start, keyword.start + 1}, "let")
                    .commit();
                throw BuildAbortException();
            }
            usings = load->scopeUsings();
            // The block the declaration is written in, whatever its name says: the block of a
            // declaration is the scope it is lowered in and the one a declaration record rebuilt
            // from the rows is written back into.
            blockPath = load->declaredIn();
            if (load->stmtType() == AST::StmtType::Func) {
                // An operator is named without its namespaces (it belongs to the module,
                // design principles 6.3); it is still lowered in the block it is written in.
                const auto &func = stmt->loadAs<AST::FuncDeclLoad>();
                path = func->operatorSymbol().empty() ? func->ref().paths() : func->declaredIn();
            } else if (load->stmtType() == AST::StmtType::Type) {
                path = stmt->loadAs<AST::TypeDeclLoad>()->ref().paths();
            } else if (load->stmtType() == AST::StmtType::Tag) {
                path = stmt->loadAs<AST::TagDeclLoad>()->ref().paths();
            } else if (
                load->stmtType() == AST::StmtType::Data &&
                !stmt->loadAs<AST::DataDeclLoad>()->refs().empty()) {
                path = stmt->loadAs<AST::DataDeclLoad>()->refs().front().paths();
            }
        }
        struct Scope {
            Builder &self;
            std::vector<std::string> path;
            Scope(Builder &b, std::vector<std::string> p, const std::vector<Reference> &u)
                : self(b), path(std::move(b.namespacePath_)) {
                self.namespacePath_ = std::move(p);
                self.usingFrames_.push_back(u);
            }
            ~Scope() {
                self.namespacePath_ = std::move(path);
                self.usingFrames_.pop_back();
            }
        } scope(*this, path, usings);
        for (const Reference &using_ : usings) {
            if (!usableNamespace(using_)) {
                diags_->of(SemanticDiag::UnresolvedReference)
                    .at(stmt->load()->tokenRange())
                    .commit(using_.toString());
                throw BuildAbortException();
            }
        }
        node_ptr_t node = visitStmt(stmt);
        tree_->addUsings(node, usings);
        tree_->setNamespaceOf(node, namespacePath_);
        tree_->setBlockNamespaceOf(node, blockPath);
        return node;
    };

    // The statements in two passes, types first; the results are put back in source order.
    const auto isTypeDecl = [](const AST::node_ptr_t &stmt) {
        return stmt->type() == AST::LoadType::Stmt &&
               stmt->loadAs<AST::StmtLoad>()->stmtType() == AST::StmtType::Type;
    };
    std::vector<node_ptr_t> visited(stmtNodes->size(), nullptr);
    std::vector<bool> failed(stmtNodes->size(), false);
    // A tag declaration is registered before anything is lowered (design principles 9.2): a `#`
    // use written before it in this module reads it, and so does every tag of a type or a
    // field. It lowers to no node, so it takes no part in the two passes below.
    for (const auto &stmt : *stmtNodes) {
        if (stmt->type() != AST::LoadType::Stmt ||
            stmt->loadAs<AST::StmtLoad>()->stmtType() != AST::StmtType::Tag) {
            continue;
        }
        try {
            visitTagDecl(stmt);
        } catch (const BuildAbortException &) {
        }
    }
    // A resource declaration is registered before anything is lowered
    // (docs/design/evaluation/resources.cn.md 1): a clause written above it reads it, and so does
    // every signature. It lowers to no node, so it takes no part in the two passes below. The
    // groups are checked once every member is known, so a group may name a resource declared later
    // in the module.
    for (const auto &stmt : *stmtNodes) {
        if (stmt->type() != AST::LoadType::Stmt ||
            stmt->loadAs<AST::StmtLoad>()->stmtType() != AST::StmtType::Resource) {
            continue;
        }
        try {
            visitResourceDecl(stmt);
        } catch (const BuildAbortException &) {
        }
    }
    // A `var` at the top level is not a resource of the module, and no resource is declared for
    // one: a `var` says a name may be rebound, and at a module's top level nothing rebinds it
    // (design principles 14.1, 3.5 -- "a `var` is not a resource"), so the declaration is refused
    // where it is lowered (`visitTopLevel`). A value the module keeps and its functions change is
    // a named reference type the module declares itself.
    try {
        checkResourceGroups();
    } catch (const BuildAbortException &) {
    }
    for (size_t i = 0; i < stmtNodes->size(); ++i) {
        const auto &stmt = stmtNodes->at(i);
        if (!isTypeDecl(stmt)) {
            continue;
        }
        try {
            visited[i] = visitTopLevel(stmt);
        } catch (const BuildAbortException &) {
            failed[i] = true;
        }
    }
    compileImportedModules();
    // The prelude carries the core tags' types: its own types are declared and its imports are
    // compiled by now. This is the one place those types are resolved; a context without a
    // prelude resolves none, and no module fills them in later.
    if (context_ != nullptr && module_ == context_->preludeModule() && !sliceBuild_) {
        resolveCoreTagParamTypes();
    }
    for (size_t i = 0; i < stmtNodes->size(); ++i) {
        if (isTypeDecl(stmtNodes->at(i))) {
            continue;
        }
        try {
            visited[i] = visitTopLevel(stmtNodes->at(i));
        } catch (const BuildAbortException &) {
            failed[i] = true;
        }
    }

    for (size_t i = 0; i < stmtNodes->size(); ++i) {
        const auto &stmt = stmtNodes->at(i);
        if (failed[i] || visited[i] == nullptr) {
            continue;
        }
        try {
            node_ptr_t node = visited[i];
            if (node->type() == GCT::NodeKind::DECL) {
                decls.push_back(node);
            } else if (node->type() == GCT::NodeKind::FUNC) {
                // Handle function declarations
                node_ptr_t declNode = tree_->makeDecl(node->name(), true);
                // The declaration record stands in the block and the `using` scope of the
                // function it records: a reader rebuilding the declaration from the record's
                // rows writes it back into the same block.
                if (const auto *block = tree_->blockNamespaceOf(node); block != nullptr) {
                    tree_->setBlockNamespaceOf(declNode, *block);
                }
                if (const auto *scopeUsings = tree_->usingsOf(node); scopeUsings != nullptr) {
                    tree_->setScopeUsingsOf(declNode, *scopeUsings);
                }
                node_ptr_t typeNode = node->at(0);
                *declNode << tree_->clone(typeNode);
                // The declaration record is the same declaration: a head type the signature
                // never writes (`func is_numeric::<T>(): bool`) makes it a template there too,
                // so the graph builder does not give the declaration an empty graph of its own.
                if (const auto *head = tree_->headTypeParamsOf(node)) {
                    tree_->setHeadTypeParams(declNode, *head);
                }

                // The defaults of the declaration's parameters are the declaration's, and
                // the graph builder evaluates them when it sees the declaration (before any body
                // is built, so that a call written above the definition finds them too).
                if (const auto *defaults = tree_->parameterDefaultsOf(node)) {
                    tree_->setParameterDefaults(declNode, *defaults);
                }
                // The condition goes with the declaration record too, for every function and not
                // only for a body-less one: a body-less declaration with the pass applicability
                // is a pass, not an operator, and the graph builder tells them apart by it
                // (design principles 10.1), and for a function with a body the record is where the
                // condition of the declaration is read while the declarations of one name are
                // compared -- two of them whose conditions exclude each other are overloads and
                // may stand side by side (design principles 6.4).
                if (const auto *when = tree_->whenOf(node); when != nullptr) {
                    tree_->setWhen(declNode, *when);
                }
                if (node->nativeDeclaration()) {
                    // The declaration keeps what makes it one: no body, so the graph builder
                    // makes an operator rule of it instead of a graph (design principles 8.8),
                    // and its tag uses go with it (`from 'module:function'`; design principles
                    // 9.2).
                    declNode->setNativeDeclaration();
                    if (const auto *uses = tree_->tagUsesOf(node); uses != nullptr) {
                        tree_->addTagUses(declNode, *uses);
                    }
                }
                setOriginFromAst(
                    context_,
                    declNode,
                    stmt,
                    camel::source::OriginKind::GctNode,
                    "gct.func.decl",
                    true,
                    {nodeOrigin(node)});
                registerGctSemantic(
                    context_,
                    declNode,
                    stmt,
                    {
                        semanticPart(
                            camel::source::SemanticRole::FuncName,
                            findSemanticOrigin(
                                astSemantic(context_, stmt),
                                camel::source::SemanticRole::FuncName),
                            -1,
                            node->name()),
                        semanticPart(
                            camel::source::SemanticRole::ReturnType,
                            nodeOrigin(typeNode),
                            -1,
                            "type"),
                    },
                    {nodeOrigin(node)},
                    true,
                    "synthetic function declaration");
                decls.push_back(declNode);
                stmts.push_back(node);
            } else {
                stmts.push_back(node);
            }
        } catch (const BuildAbortException &) {
            continue;
        }
    }

    // Add collected declarations to the root node
    if (!decls.empty()) {
        for (const auto &decl : decls) {
            *root << decl;
        }
    }

    // Add collected statements to the root node
    for (const auto &stmt : stmts) {
        *root << stmt;
    }

    // Process the optional export declaration if it exists
    if (!exportOptNode->empty()) {
        node_ptr_t exportNode = visitExport(exportOptNode->front());
        setOriginFromAst(
            context_,
            exportNode,
            exportOptNode->front(),
            camel::source::OriginKind::GctNode,
            "gct.export");
        *root << exportNode;
    }

    LEAVE("Module");
    setOriginFromAst(context_, root, ast, camel::source::OriginKind::GctNode, "gct.module");
    registerGctSemantic(context_, root, ast);
    return root;
}

/*
ImportDecl(string path, Ref[] refs, Ref as) ;
*/
std::unique_ptr<Tree> Builder::buildSlices(
    const std::vector<AST::node_ptr_t> &slices, const std::vector<std::string> &exports,
    camel::core::error::diagnostics_ptr_t diags) {
    std::unique_ptr<Tree> built;
    if (!buildSlicesCore(slices, exports, diags, nullptr, built)) {
        return nullptr;
    }
    return built;
}

bool Builder::buildSlicesInto(
    Tree &tree, const std::vector<AST::node_ptr_t> &slices, const std::vector<std::string> &exports,
    camel::core::error::diagnostics_ptr_t diags) {
    std::unique_ptr<Tree> built;
    return buildSlicesCore(slices, exports, diags, &tree, built);
}

bool Builder::buildSlicesCore(
    const std::vector<AST::node_ptr_t> &slices, const std::vector<std::string> &exports,
    camel::core::error::diagnostics_ptr_t diags, Tree *into, std::unique_ptr<Tree> &built) {
    idIndex_         = 0;
    expressionDepth_ = 0;
    pendingNames_.clear();
    sliceBuild_ = true;
    diags_      = diags;
    // A tree handed in is borrowed for the lowering: its nodes stay the caller's, and the
    // pointer is released back to the caller in every outcome, an exception that leaves the
    // function without passing the handler below included.
    struct BorrowedTree {
        std::unique_ptr<Tree> &slot;
        Tree *into;
        ~BorrowedTree() {
            if (into != nullptr && slot.get() == into) {
                slot.release();
            }
        }
    };
    tree_ = into != nullptr ? std::unique_ptr<Tree>(into) : std::make_unique<Tree>();
    BorrowedTree borrowed{tree_, into};
    bool failed = false;
    initInnerTypes();
    // The types the tree the slices are added to already declares are in scope while the slices
    // are lowered: a unit declared from its record's facts holds those declarations as nodes, and
    // a row read later names them (a signature's `Point`). A module lowered in one go lowers its
    // type declarations before the declarations that name them, so the rows are given the same
    // scope here.
    if (into != nullptr && tree_->root() != nullptr) {
        const node_ptr_t &root = tree_->root();
        for (std::size_t i = 0; i < root->size(); ++i) {
            const node_ptr_t &child = root->at(i);
            if (child == nullptr || child->type() != NodeKind::DECL || child->isFunc() ||
                child->nativeDeclaration() || child->size() == 0 || child->at(0) == nullptr ||
                child->at(0)->type() != NodeKind::TYPE) {
                continue;
            }
            Type *declared = child->at(0)->dataType();
            if (declared != nullptr) {
                typeScope_->insert(Reference(child->name()), declared);
            }
        }
    }
    // What a declaration slice is: its kind decides when it is lowered, and its place in `slices`
    // decides where its declarations stand on the root.
    const auto kindOf = [](const AST::node_ptr_t &slice) -> AST::StmtType {
        const auto stmts = slice != nullptr && slice->type() == AST::LoadType::Module
                               ? slice->atAs<AST::RepeatedLoad>(2)
                               : nullptr;
        if (stmts == nullptr || stmts->empty()) {
            return AST::StmtType::UsingNamespace;
        }
        const AST::node_ptr_t &stmt = stmts->front();
        if (stmt == nullptr || stmt->type() != AST::LoadType::Stmt) {
            return AST::StmtType::UsingNamespace;
        }
        return stmt->loadAs<AST::StmtLoad>()->stmtType();
    };
    try {
        std::vector<std::vector<node_ptr_t>> childrenOf(slices.size());
        // The tags and resources of all slices are registered before anything is lowered, then
        // the types, then the rest in the order the rows stand: a tag, resource or type may be
        // named by a declaration written before it.
        for (int pass = 0; pass < 4; ++pass) {
            for (std::size_t i = 0; i < slices.size(); ++i) {
                const AST::StmtType kind = kindOf(slices[i]);
                const int which          = kind == AST::StmtType::Tag        ? 0
                                           : kind == AST::StmtType::Resource ? 1
                                           : kind == AST::StmtType::Type     ? 2
                                                                             : 3;
                if (which != pass) {
                    continue;
                }
                presetExports_        = exports;
                const node_ptr_t root = visitModule(slices[i]);
                buildRuleMatchTypes(slices[i]);
                if (root == nullptr) {
                    continue;
                }
                for (std::size_t c = 0; c < root->size(); ++c) {
                    const node_ptr_t &child = root->at(c);
                    if (child != nullptr && child->type() != NodeKind::EXPT) {
                        childrenOf[i].push_back(child);
                    }
                }
                // The children are this slice's own; they move onto the root the slices share.
                tree_->releaseChildren(*root);
            }
        }
        if (context_ != nullptr && module_ == context_->preludeModule()) {
            // The prelude's core tag parameter types are resolved once its own types are
            // declared, before the declarations after them are lowered. Every type slice stands
            // in the type pass, so the types are all in scope only after that pass: the `place`
            // tag's parameter names the prelude's `Place`, which a type slice of its own declares.
            resolveCoreTagParamTypes();
        }
        node_ptr_t root = makeExec();
        // A tree the slices are added to keeps what it already declares: the declarations it
        // held stand first, in the order they stand, and the names both roots export are
        // exported together.
        const node_ptr_t previous = into != nullptr ? tree_->root() : nullptr;
        std::vector<Reference> inheritedExports;
        if (previous != nullptr) {
            // The children keep their identity but change root: a node hangs on one parent, so
            // they are released from the root they stood on before they hang on the new one. The
            // names that root exported are read before the release, which empties it.
            std::vector<node_ptr_t> inherited;
            for (std::size_t c = 0; c < previous->size(); ++c) {
                const node_ptr_t &child = previous->at(c);
                if (child == nullptr) {
                    continue;
                }
                if (child->type() == NodeKind::EXPT) {
                    for (std::size_t n = 0; n < child->exportCount(); ++n) {
                        inheritedExports.emplace_back(child->exportName(n));
                    }
                } else {
                    inherited.push_back(child);
                }
            }
            tree_->releaseChildren(*previous);
            for (const node_ptr_t &child : inherited) {
                *root << child;
            }
        }
        for (const std::vector<node_ptr_t> &children : childrenOf) {
            for (const node_ptr_t &child : children) {
                *root << child;
            }
        }
        std::vector<Reference> refs = std::move(inheritedExports);
        for (const std::string &name : exports) {
            refs.emplace_back(name);
        }
        if (!refs.empty()) {
            // Each name once, in the order the two lists write it.
            std::vector<Reference> unique;
            std::unordered_set<std::string> seen;
            for (const Reference &ref : refs) {
                if (seen.insert(ref.toString()).second) {
                    unique.push_back(ref);
                }
            }
            *root << tree_->makeExpt(unique);
        }
        tree_->setRoot(root);
        if (!slices.empty()) {
            setOriginFromAst(
                context_,
                root,
                slices.front(),
                camel::source::OriginKind::GctNode,
                "gct.module");
        }
    } catch (camel::core::error::Diagnostic &d) {
        diags_->add(std::move(d));
        failed = true;
    }
    sliceBuild_ = false;
    if (into != nullptr) {
        // The tree is the caller's: it keeps the root it had when the lowering did not reach
        // its end, and `BorrowedTree` hands the pointer back.
        return !failed;
    }
    if (failed) {
        tree_.reset();
    }
    built = std::move(tree_);
    return built != nullptr;
}

void_ptr_t Builder::visitImport(const AST::node_ptr_t &ast) {
    ENTER("ImportDecl");
    // Ensure the AST node is of the expected type
    GUARD(ast->type() == AST::LoadType::Import, "Expected ImportLoad type");

    // Extract the import load details
    const auto &load     = ast->loadAs<AST::ImportLoad>();
    const auto &fullPath = load->getPath();
    const auto &refs     = load->refs();
    // `from m::N`: the module `m`, and the namespace `N` of it the names are taken from
    // (design principles 14.2).
    const size_t nsAt      = fullPath.find("::");
    const std::string path = nsAt == std::string::npos ? fullPath : fullPath.substr(0, nsAt);
    std::vector<std::string> nsPath;
    if (nsAt != std::string::npos) {
        const Reference ns(fullPath.substr(nsAt + 2));
        nsPath = ns.paths();
        nsPath.push_back(ns.ident());
    }
    // A name of the module as the import names it: under the namespace, when there is one.
    const auto inModule = [&](const Reference &ref) {
        if (nsPath.empty()) {
            return ref;
        }
        std::vector<std::string> parts = nsPath;
        parts.insert(parts.end(), ref.paths().begin(), ref.paths().end());
        parts.push_back(ref.ident());
        return Reference(parts);
    };

    // Attempt to import the module (importModule throws ModuleNotFound with detail on failure).
    // The failure is reported at the import, and what the import would have declared is
    // remembered so that its uses are not reported as well.
    module_ptr_t mod;
    try {
        mod = context_->importModule(path, module_.get());
    } catch (Diagnostic &d) {
        if (refs.empty()) {
            wholeImportFailed_ = true;
        }
        for (const Reference &ref : refs) {
            poisonedTypes_.insert(ref.toString());
        }
        if (ast->load()->origin() != camel::source::kInvalidOriginId) {
            d.range = ast->load()->origin();
        } else {
            // An import has no origin of its own; its tokens say where it is.
            d.range = load->tokenRange();
        }
        diags_->add(std::move(d));
        throw BuildAbortException();
    }
    if (!mod) {
        diags_->of(SemanticDiag::ModuleNotFound)
            .at(load->tokenRange())
            .commit(path, "import returned empty.");
        throw BuildAbortException();
    }

    // A module importing itself: allowed, and it has no effect (design principles 14.1). Its
    // names are its own already (with or without its own name in front, 10.2); the import
    // binds nothing, and records no import a cycle could be made of.
    if (mod == module_) {
        LEAVE("ImportDecl");
        return nullptr;
    }

    // Where the import stands, for the errors of the imported module and for the importers
    // the program's graph builder reports when it is in error.
    const auto origin = ast->load()->origin();
    module_->noteImport(mod, origin, load->tokenRange().start, load->tokenRange().end);
    {
        // The statement itself, with what it binds: the cache records it with the unit so the
        // read before the source is parsed can resolve and replay the import without the AST.
        std::vector<std::pair<std::string, std::string>> importRefs;
        importRefs.reserve(refs.size());
        for (size_t i = 0; i < refs.size(); ++i) {
            importRefs.emplace_back(load->localOf(i).toString(), inModule(refs[i]).toString());
        }
        module_->noteImportFact(
            fullPath,
            load->hasAs() ? load->getAs().toString() : std::string(),
            std::move(importRefs));
    }
    importedModules_.push_back({ast, mod});

    // Import all references if none are specified; otherwise still import the module's
    // default-import refs so operator groups and other ambient symbols can participate
    // in name/operator resolution after a normal import.
    if (refs.empty()) {
        module_->importDefaultRefsFromMod(mod);
        // `import m` binds `m`, `import m as x` binds `x` (design principles 14.2), `import
        // m::N` binds `N` to that namespace of the module.
        if (nsPath.empty()) {
            const Reference localNamespace =
                load->hasAs() ? load->getAs() : defaultImportNamespace(path);
            module_->markImportedNamespaceFromMod(
                localNamespace,
                mod,
                origin,
                load->tokenRange().start,
                load->tokenRange().end);
        } else {
            const Reference localNamespace =
                load->hasAs() ? load->getAs() : Reference(nsPath.back());
            module_->markImportedNamespaceFromMod(
                localNamespace,
                Reference(nsPath),
                mod,
                origin,
                load->tokenRange().start,
                load->tokenRange().end);
        }
    } else {
        module_->importDefaultRefsFromMod(mod);
        // Import specific references
        for (size_t i = 0; i < refs.size(); ++i) {
            // `import { find as str_find }`: the entity `find` of the module under the
            // local name `str_find`; without `as` the two are the same.
            const Reference ref    = inModule(refs[i]);
            const Reference &local = load->localOf(i);
            module_->markImportedRefFromMod(local, ref, mod);
            module_->noteNamedImport(
                local,
                ref,
                mod,
                ast->load()->origin(),
                load->tokenRange().start,
                load->tokenRange().end);
            module_->markImportedNamespaceFromMod(local, ref, mod);
        }
    }

    LEAVE("ImportDecl");
    return nullptr;
}

void Builder::compileImportedModules() {
    for (const auto &[ast, mod] : importedModules_) {
        auto ud = std::dynamic_pointer_cast<UserDefinedModule>(mod);
        if (!ud || ud->compiling()) {
            // Not written in Camel (loaded where it was found), or this import closes a cycle
            // of imports: the module is being compiled further up and will be complete before
            // any function body is built.
            continue;
        }
        bool ok = false;
        std::optional<Diagnostic> failure;
        try {
            ok = ud->compile(CompileStage::Declared);
        } catch (Diagnostic &d) {
            failure = std::move(d);
        }
        if (ok && !failure) {
            continue;
        }
        if (!failure) {
            // A module that was found and is in error is not a module that was not found:
            // its own diagnostics say what is wrong with it. The report exists twice, and each
            // pass has its own half: this one answers for the errors the front end's own pass
            // finds, and the gir's answers for the errors the module's bodies give, which are
            // found after this pass is done -- a module with an error here is never built.
            failure = DiagnosticBuilder::of(SemanticDiag::ImportedModuleHasErrors)
                          .commit(mod->name(), mod->path());
        }
        const auto &load = ast->loadAs<AST::ImportLoad>();
        if (load->refs().empty()) {
            wholeImportFailed_ = true;
        }
        for (const Reference &ref : load->refs()) {
            poisonedTypes_.insert(ref.toString());
        }
        if (ast->load()->origin() != camel::source::kInvalidOriginId) {
            failure->range = ast->load()->origin();
        } else {
            failure->range = load->tokenRange();
        }
        diags_->add(std::move(*failure));
    }
}

/*
ExportDecl(Ref[] refs) ;
*/
node_ptr_t Builder::visitExport(const AST::node_ptr_t &ast) {
    ENTER("ExportDecl");
    // Ensure the AST node is of the expected type
    GUARD(ast->type() == AST::LoadType::Export, "Expected ExportLoad type");

    // Extract the export load details
    const auto &load = ast->loadAs<AST::ExportLoad>();
    const auto &refs = load->getRefs();

    // Create an export node with the extracted references
    node_ptr_t res = tree_->makeExpt(refs);

    LEAVE("ExportDecl");
    return res;
}

node_ptr_t Builder::visitStmt(const AST::node_ptr_t &ast) {
    ENTER("Stmt");
    GUARD(ast->type() == AST::LoadType::Stmt, "Expected StmtLoad type");
    const auto &stmt    = ast->loadAs<AST::StmtLoad>();
    node_ptr_t stmtNode = nullptr;

    switch (stmt->stmtType()) {
    case AST::StmtType::Data:
        stmtNode = visitDataDecl(ast);
        break;
    case AST::StmtType::Func:
        stmtNode = visitFuncDecl(ast);
        break;
    case AST::StmtType::Type:
        stmtNode = visitTypeDecl(ast);
        break;
    case AST::StmtType::UsingNamespace:
        stmtNode = visitUsingNamespaceDecl(ast);
        break;
    case AST::StmtType::Expr:
        stmtNode = visitExprStmt(ast);
        break;
    case AST::StmtType::Exit:
        stmtNode = visitExitStmt(ast);
        break;
    case AST::StmtType::Block:
        stmtNode = visitStmtBlock(ast);
        break;
    case AST::StmtType::Tag:
        // A tag declaration has no node: it is registered when the module is entered
        // (visitTagDecl, visitModule), so that a use written before it reads it. Its parameter
        // types are resolved here, in the second pass, after the module's types and imports exist.
        resolveTagParamTypes(ast);
        LEAVE("Stmt");
        return nullptr;
    case AST::StmtType::Resource:
        // A resource declaration has no node either: it is registered when the module is
        // entered (visitResourceDecl, visitModule), before any clause reads it.
        LEAVE("Stmt");
        return nullptr;
    default:
        throw std::runtime_error("Unknown statement type");
    }

    LEAVE("Stmt");
    // The same for a write written as a statement: the statement node gives it the place the
    // statement stands at, and the parts it carries -- the operator's place among them -- stay its
    // own (visitData).
    const auto ownParts = ownSemanticParts(context_, stmtNode);
    setOriginFromAst(context_, stmtNode, ast, camel::source::OriginKind::GctNode, "gct.stmt");
    registerGctSemantic(context_, stmtNode, ast, ownParts.parts, ownParts.inputs);
    return stmtNode;
}

Reference defaultImportNamespace(const std::string &path) {
    size_t begin = 0;
    while (begin < path.size() && path[begin] == '.') {
        ++begin;
    }
    const size_t dot = path.find_last_of('.');
    if (dot != std::string::npos && dot + 1 < path.size()) {
        begin = dot + 1;
    }
    std::string name = path.substr(begin);
    if (name.empty()) {
        name = path;
    }
    return Reference(name);
}

/*
DataDecl(bool isVar, Ref[] refs) : Type* type, Data* value;
*/
node_ptr_t Builder::visitDataDecl(const AST::node_ptr_t &ast) {
    ENTER("DataDecl");
    // Ensure the provided AST node is of type Stmt
    GUARD(ast->type() == AST::LoadType::Stmt, "Expected StmtLoad type for DataDecl");

    // Extract data declaration details, including whether it's a variable, references, type nodes,
    // and data nodes
    const auto &dataDeclLoad = ast->loadAs<AST::DataDeclLoad>();
    bool isVar               = dataDeclLoad->isVar();
    const auto &refs         = dataDeclLoad->refs();
    const auto &typeNodes    = ast->atAs<AST::RepeatedLoad>(0);
    const auto &dataNodes    = ast->atAs<AST::RepeatedLoad>(1);

    // A local variable may not share a name with a dimension the enclosing signature binds:
    // dimension names live only in types (design principles 7.4; types.cn.md 5.2). `dimNames_`
    // is the set of the body the declaration is in; outside a function body it is empty.
    const auto rejectDimensionName = [&](const Reference &ref) {
        if (dimNames_ == nullptr || !dimNames_->contains(ref.ident())) {
            return;
        }
        diags_->of(SemanticDiag::DimensionNameIsVariable)
            .at(dataDeclLoad->tokenRange())
            .commit(ref.ident());
        throw BuildAbortException();
    };

    // The names of the declaration get a scope of their own, which is not a block of the
    // program: in a sync block the initializer keeps its place in the block's order.
    node_ptr_t res = makeExec(false, true);

    if (dataNodes->size() == 0) {
        // `export let inf: float`: no right side. The value is the one the C++ module of the
        // declaration registers under the name (design principles 9.4); the declaration is its
        // type, and the graph builder reads the module.
        if (refs.size() != 1 || typeNodes->size() != 1 || isVar) {
            diags_->of(SemanticDiag::TupleUnpackingCountMismatch)
                .at(ast->load()->tokenRange())
                .commit();
            throw BuildAbortException();
        }
        if (!validateIdent(refs[0].ident())) {
            diags_->of(SemanticDiag::ReservedIdentifier).at(dataDeclLoad->tokenRange()).commit();
            throw BuildAbortException();
        }
        Type *declaredType  = visitType(typeNodes->atAs<AST::TypeLoad>(0));
        node_ptr_t nRefNode = tree_->makeNRef(refs[0].toString());
        tree_->markNativeValue(nRefNode, declaredType);
        setOriginFromOrigin(
            context_,
            nRefNode,
            findBindingOrigin(context_, ast, 0),
            camel::source::OriginKind::GctNode,
            "gct.nref");
        LEAVE("DataDecl");
        return nRefNode;
    }

    // The declaration binds one name, several names, or the elements of a tuple (the
    // parenthesized carrier). A struct or an array carrier is not in the language: the
    // parser refuses it, so no declaration reaches here with one.
    if (refs.size() == dataNodes->size()) {
        for (size_t i = 0; i < refs.size(); ++i) {
            const auto &ref         = refs[i];
            rejectDimensionName(ref);
            const auto &dataASTNode = dataNodes->atAs<AST::DataLoad>(i);
            // The declared type first: an array literal takes the form of its elements
            // from it (visitDataInto).
            Type *declaredType = nullptr;
            if (i < typeNodes->size()) {
                declaredType = visitType(typeNodes->atAs<AST::TypeLoad>(i));
            }
            bool enteredLiteral = false;
            node_ptr_t dataNode = declaredType != nullptr
                                      ? visitDataInto(dataASTNode, declaredType, enteredLiteral)
                                      : visitData(dataASTNode);

            // Validate the identifier
            if (!validateIdent(ref.ident())) {
                diags_->of(SemanticDiag::ReservedIdentifier)
                    .at(dataDeclLoad->tokenRange())
                    .commit();
                throw BuildAbortException();
            }

            if (i < typeNodes->size() && !enteredLiteral) {
                dataNode = declaredValue(dataNode, declaredType, ast);
            }

            // Ensure the data node is of type Data
            GUARD(
                dataASTNode->type() == AST::LoadType::Data,
                "A declaration requires Data type nodes");
            // Create a reference node and link the data node to it. A value of a
            // namespace block is named with its namespaces (`Config::limit`).
            node_ptr_t nRefNode = tree_->makeNRef(ref.toString());
            *nRefNode << dataNode;
            // The declaration wrote the name's type, so that type is the bound its later values
            // fit (design principles 3.5): the graph builder keeps an array's shape on a `var`
            // that was written this way, and widens the type of one that was not.
            if (i < typeNodes->size()) {
                nRefNode->setDeclaresType();
            }
            setOriginFromOrigin(
                context_,
                nRefNode,
                findBindingOrigin(context_, ast, i),
                camel::source::OriginKind::GctNode,
                "gct.nref");
            if (refs.size() == 1) {
                res = nRefNode;
            } else {
                // `let a, b = 1, 2` binds every name, not only the last one.
                *res << nRefNode;
            }
        }
    } else {
        if (dataNodes->size() == 1) {
            // If there is only one data node, process it as a reference and access node
            const auto &dataASTNode = dataNodes->atAs<AST::DataLoad>(0);
            node_ptr_t dataNode     = visitData(dataASTNode);

            if (typeNodes->size() > 0) {
                const auto &typeASTNode = typeNodes->atAs<AST::TypeLoad>(0);
                Type *type              = nullptr;
                {
                    type = visitType(typeASTNode);
                }
                dataNode = declaredValue(dataNode, type, ast);
            }

            const string id     = std::to_string(idIndex_++);
            node_ptr_t nRefNode = tree_->makeNRef(id);
            node_ptr_t dRefNode = tree_->makeDRef(id);
            *nRefNode << dataNode;
            *res << nRefNode;
            for (size_t i = 0; i < refs.size(); ++i) {
                const auto &ref = refs[i];
                rejectDimensionName(ref);
                if (!validateIdent(ref.ident())) {
                    diags_->of(SemanticDiag::ReservedIdentifier)
                        .at(dataDeclLoad->tokenRange())
                        .commit();
                    throw BuildAbortException();
                }
                node_ptr_t nRefNode = tree_->makeNRef(ref.toString());
                node_ptr_t accsNode = tree_->makeAccs(i);
                *accsNode << tree_->clone(dRefNode);
                // How many names this declaration wrote, so the graph builder can refuse a count
                // the value's tuple cannot meet -- in either direction -- at the declaration, and
                // not at an element that happens to be past the end.
                tree_->markUnpack(accsNode, refs.size());
                setOriginFromAst(
                    context_,
                    accsNode,
                    ast,
                    camel::source::OriginKind::GctNode,
                    "gct.accs");
                *nRefNode << accsNode;
                setOriginFromOrigin(
                    context_,
                    nRefNode,
                    findBindingOrigin(context_, ast, i),
                    camel::source::OriginKind::GctNode,
                    "gct.nref");
                *res << nRefNode;
            }
        } else {
            // If the number of data nodes does not match, log diagnostics and throw an
            // exception
            diags_->of(SemanticDiag::TupleUnpackingCountMismatch)
                .at(ast->load()->tokenRange())
                .commit();
            throw BuildAbortException();
        }
    }

    // If it's a variable declaration, create a variable node and link the result node to it
    if (isVar) {
        node_ptr_t variNode = tree_->makeVari();
        *variNode << res;
        setOriginFromAst(context_, variNode, ast, camel::source::OriginKind::GctNode, "gct.var");
        registerGctSemantic(
            context_,
            variNode,
            ast,
            {
                semanticPart(
                    camel::source::SemanticRole::BindingName,
                    findSemanticOrigin(
                        astSemantic(context_, ast),
                        camel::source::SemanticRole::BindingName),
                    -1,
                    "binding"),
                semanticPart(
                    camel::source::SemanticRole::ValueProducer,
                    nodeOrigin(res),
                    -1,
                    "initializer"),
            },
            {nodeOrigin(res)});
        res = variNode;
    }

    LEAVE("DataDecl");
    return res;
}

void Builder::checkOperatorDeclaration(
    const std::string &symbol, const AST::node_ptr_t &funcData, const AST::node_ptr_t &decl) {
    const auto at = decl->load()->tokenRange();
    if (const auto reason = camel::core::whyNotOverloadable(symbol)) {
        diags_->of(SemanticDiag::OperatorNotOverloadable).at(at).commit(symbol, *reason);
        throw BuildAbortException();
    }
    // FuncData: FuncType (with-parameters, parameters, return type), then the body.
    const auto &funcType   = funcData->atAs<AST::FuncTypeLoad>(0);
    const auto &withParams = funcType->atAs<AST::RepeatedLoad>(0);
    const auto &normParams = funcType->atAs<AST::RepeatedLoad>(1);
    if (!camel::core::overloadableOperatorGroup(symbol, normParams->size())) {
        diags_->of(SemanticDiag::OperatorOverloadInvalid)
            .at(at)
            .commit(
                symbol,
                std::format(
                    "it takes {}, and this declaration has {}",
                    camel::core::arityOf(symbol),
                    normParams->size()));
        throw BuildAbortException();
    }
    // `a + b` has nowhere to give a with-argument, and does not write its operands.
    if (withParams->size() > 0) {
        diags_->of(SemanticDiag::OperatorOverloadInvalid)
            .at(at)
            .commit(
                symbol,
                "an operator has no with-parameters: its operands are all it is given (a "
                "type parameter is declared after the operator's name, 'func operator "
                "+::<T>(...)')");
        throw BuildAbortException();
    }
    for (const auto &param : *normParams) {
        if (param->loadAs<AST::NamedPairLoad>()->isVar()) {
            diags_->of(SemanticDiag::OperatorOverloadInvalid)
                .at(param->load()->tokenRange())
                .commit(symbol, "an operator does not change its operands: no var parameters");
            throw BuildAbortException();
        }
    }
    // `for x in c` reads what the operator answers round by round, so what it answers is a
    // stream (design principles 5.1): `func operator for(r: Range): int..`. A `for` that answers
    // a value has no reading in a loop, and a loop that would use it cannot be the place that
    // finds out.
    if (symbol == "for") {
        const AST::node_ptr_t returned = funcType->optAtAs<AST::TypeLoad>(2);
        if (returned == nullptr ||
            returned->loadAs<AST::TypeLoad>()->typeType() != AST::TypeType::Stream) {
            diags_->of(SemanticDiag::OperatorOverloadInvalid)
                .at(at)
                .commit(
                    symbol,
                    "what it answers is what the loop reads round by round, so its return type is "
                    "a stream ('func operator for(r: Range): int..')");
            throw BuildAbortException();
        }
    }
}

/*
FuncDecl(Ref ref) : FuncAnno* anno, FuncData ;
*/
/*
tagDecl : 'export'? 'tag' identDef typeParams? parentParams? 'on' tagPositions whenClause?
        | 'export'? 'tag' identDef '=' bracketIdents ;
The tag is registered here, before any type is declared (visitModule), so that a `#` use reads
it. It lowers to no node: a tag is a compile-time name, not a value of the program (design
principles 9.2).
*/
void Builder::visitTagDecl(const AST::node_ptr_t &ast) {
    ENTER("TagDecl");
    const auto decl = ast->loadAs<AST::TagDeclLoad>();
    camel::core::tag::Decl tag;
    tag.module = module_->name();
    tag.ident  = decl->ref().toString();
    // A program may not declare a tag with the name of a core permission or of `strict`:
    // `#reassociate` in the program would still mean the core's permission, so the declaration
    // would never be read (design principles 9.2, 8.4).
    if (tag.ident == "finite_math" || tag.ident == "strict" ||
        camel::core::sem::parsePermission(tag.ident).has_value()) {
        diags_->of(SemanticDiag::TagShadowsPermission)
            .at(ast->load()->tokenRange())
            .commit(tag.ident);
    }
    tag.name = tag.module.empty() ? tag.ident : tag.module + "::" + tag.ident;
    // The registry files the tag under its module's identity and its name, so two modules of
    // one name each keep their own tag; the display name above is what a reader sees.
    tag.machineKey = camel::core::tag::machineKey(*module_, tag.ident);
    tag.on         = static_cast<camel::core::tag::Positions>(decl->on());
    for (const auto &param : decl->params()) {
        tag.params.push_back({param.name, param.type});
    }
    tag.typeParams = decl->typeParams();
    tag.when       = decl->when();
    if (decl->whenExpr() != nullptr) {
        // The condition is read in the scope of the tag's own type parameters, as a function
        // declaration's condition is. The tag has no instance to bind them in, but its
        // parameters are still the names the condition asks about.
        pushScope();
        for (const std::string &name : decl->typeParams()) {
            typeScope_->insert(Reference(name), TypeVarType::create(name, false));
        }
        const std::set<std::string> selected =
            requiredFunctionTypeParams(visitData(decl->whenExpr()));
        popScope();
        tag.functionTypeParams.assign(selected.begin(), selected.end());
    }
    for (const auto &alias : decl->aliases()) {
        tag.aliases.push_back(alias);
    }

    {
        // The declaration rows the cache writes keep the tag's facts as the declaration states
        // them (design principles 9.6, the tag row): the places it applies to, its parameters
        // and their kinds, its type parameters and aliases, and its condition. The parameter
        // kinds are resolved in the second pass and filled in by resolveTagParamTypes.
        camel::compile::gct::DeclaredAux declared;
        declared.name          = decl->ref().toString();
        declared.origin        = ast->load()->origin();
        declared.namespacePath = decl->declaredIn();
        declared.tagOn         = tag.on;
        for (const camel::core::tag::TagParam &param : tag.params) {
            declared.tagParams.push_back({param.name, {}});
        }
        declared.tagTypeParams         = tag.typeParams;
        declared.tagFunctionTypeParams = tag.functionTypeParams;
        for (const Reference &alias : tag.aliases) {
            declared.tagAliases.push_back(alias.toString());
        }
        declared.tagWhen = tag.when;
        tree_->addTagDeclaration(std::move(declared));
    }

    const auto id = camel::core::tag::declare(std::move(tag));
    module_->addDeclaredTag(decl->ref().toString(), id);
    LEAVE("TagDecl");
}

camel::core::tag::ParamType Builder::resolveTagParamType(
    const AST::node_ptr_t &typeNode, const std::vector<std::string> &typeParams,
    const std::vector<std::string> &functionTypeParams) {
    camel::core::tag::ParamType result;
    if (typeNode == nullptr) {
        return result;
    }
    pushScope();
    for (const std::string &name : typeParams) {
        typeScope_->insert(Reference(name), TypeVarType::create(name, false));
    }
    // The resolver reports at the node it was given and records the type it finds; a tag
    // parameter's type is not a type expression the program writes there, so both are kept away
    // from the module's diagnostics and its semantic records. An unresolved type is a result
    // (Unresolved), not a failed declaration.
    const camel::core::error::diagnostics_ptr_t savedDiags = diags_;
    diags_                 = std::make_shared<camel::core::error::Diagnostics>("", "");
    resolvingTagParamType_ = true;
    Type *resolved         = nullptr;
    try {
        resolved = visitType(typeNode);
    } catch (const BuildAbortException &) {
        resolved = nullptr;
    } catch (...) {
        resolvingTagParamType_ = false;
        diags_                 = savedDiags;
        popScope();
        throw;
    }
    resolvingTagParamType_ = false;
    diags_                 = savedDiags;
    popScope();

    if (resolved == nullptr) {
        return result;
    }
    if (resolved->code() == camel::core::type::TypeCode::Function) {
        result.kind = camel::core::tag::ParamTypeKind::Function;
        return result;
    }
    if (resolved->code() == camel::core::type::TypeCode::TypeVar) {
        const auto *variable = static_cast<const TypeVarType *>(resolved);
        result.kind =
            std::find(functionTypeParams.begin(), functionTypeParams.end(), variable->name()) !=
                    functionTypeParams.end()
                ? camel::core::tag::ParamTypeKind::Function
                : camel::core::tag::ParamTypeKind::TypeParameter;
        return result;
    }
    result.kind = camel::core::tag::ParamTypeKind::Value;
    result.type = resolved;
    return result;
}

void Builder::resolveTagParamTypes(const AST::node_ptr_t &ast) {
    const auto decl = ast->loadAs<AST::TagDeclLoad>();
    if (decl == nullptr) {
        return;
    }
    const std::optional<camel::core::tag::TagId> id = module_->declaredTag(decl->ref().toString());
    if (!id.has_value()) {
        return;
    }
    const camel::core::tag::Decl *tag = camel::core::tag::get(*id);
    const std::vector<std::string> functionTypeParams =
        tag != nullptr ? tag->functionTypeParams : std::vector<std::string>{};
    std::vector<camel::core::tag::ParamType> results;
    results.reserve(decl->params().size());
    for (const AST::TagDeclLoad::Param &param : decl->params()) {
        results.push_back(
            resolveTagParamType(param.typeNode, decl->typeParams(), functionTypeParams));
    }
    tree_->setTagParamTypes(decl->ref().toString(), results);
    module_->setTagParameterTypes(*id, std::move(results));
}

void Builder::resolveCoreTagParamTypes() {
    for (const camel::core::tag::TagId id : camel::core::tag::coreParameterTagIds()) {
        const camel::core::tag::Decl *tag = camel::core::tag::get(id);
        if (tag == nullptr) {
            continue;
        }
        std::vector<camel::core::tag::ParamType> results;
        results.reserve(tag->params.size());
        for (const camel::core::tag::TagParam &param : tag->params) {
            AST::node_ptr_t typeNode;
            if (!param.type.empty()) {
                typeNode = std::make_shared<AST::Node>(
                    std::make_shared<AST::RefTypeLoad>(Reference(param.type)));
            }
            results.push_back(resolveTagParamType(typeNode, {}, {}));
        }
        context_->setCoreTagParameterTypes(id, std::move(results));
    }
}

namespace {
/// The text of a resource name as a diagnostic shows it: a resource of the module it is
/// declared in is written with that module (`fs::handle`), a standard one as itself.
std::string resourceCycleText(const std::vector<std::string> &chain, const std::string &closing) {
    std::string text;
    for (const std::string &step : chain) {
        text += (text.empty() ? "" : " -> ") + step;
    }
    text += (text.empty() ? "" : " -> ") + closing;
    return text;
}
} // namespace

node_ptr_t Builder::visitResourceDecl(const AST::node_ptr_t &ast) {
    ENTER("ResourceDecl");
    const auto decl = ast->loadAs<AST::ResourceDeclLoad>();
    camel::core::module::Module::ResourceDecl resource;
    // The tree's bits and the kernel's record are filled by the same index, in the table's order:
    // the parse layer names the words (`parse/ast/resource_modifiers.h`) and the kernel keeps its
    // own record, so neither this mapping nor either of them spells a word twice.
    for (size_t i = 0; i < AST::kResourceModifierCount; ++i) {
        resource.modifiers.setModifier(i, decl->hasModifier(i));
    }
    for (const Reference &member : decl->members()) {
        resource.members.push_back(member);
    }
    const std::string name = decl->ref().toString();
    // `exclusive` was a declaration about concurrency; concurrency is written on the block that
    // must not interleave (`do atomic`), not on the resource. The word stays readable so the
    // refusal points at it and says where the requirement is written now.
    if (const std::optional<size_t> exclusive = AST::resourceModifierIndex("exclusive");
        exclusive.has_value() && decl->hasModifier(*exclusive)) {
        diags_->of(SemanticDiag::ExclusiveResourceModifier)
            .at(decl->modifierRange(*exclusive))
            .commit(name);
        throw BuildAbortException();
    }
    // A combination of words no resource can hold is refused where it is written (design principles
    // 3.3: the combinations the resource effect system refuses). The check is `conflictOf`'s, the
    // same one every reader of a record goes through; this is the one place a program is told about
    // it.
    switch (sem::conflictOf(resource.modifiers)) {
    case sem::ResourceModifierConflict::None:
        break;
    case sem::ResourceModifierConflict::UnorderedOverwriting: {
        diags_->of(SemanticDiag::UnorderedOverwritingResource)
            .at(ast->load()->tokenRange())
            .commit(name);
        throw BuildAbortException();
    }
    case sem::ResourceModifierConflict::ReadonlyWritten: {
        const auto words =
            sem::conflictWords(resource.modifiers, sem::ResourceModifierConflict::ReadonlyWritten);
        diags_->of(SemanticDiag::ReadonlyWriteModifier)
            .at(ast->load()->tokenRange())
            .commit(name, words.second);
        throw BuildAbortException();
    }
    case sem::ResourceModifierConflict::ObservedReadonly: {
        const auto words =
            sem::conflictWords(resource.modifiers, sem::ResourceModifierConflict::ObservedReadonly);
        diags_->of(SemanticDiag::ObservedReadonlyResource)
            .at(ast->load()->tokenRange())
            .commit(name);
        throw BuildAbortException();
    }
    }
    if (module_->resource(decl->ref()) != nullptr) {
        // One name, one resource (design principles 14.2: a name is declared once in a scope).
        diags_->of(SemanticDiag::Redeclaration).at(ast->load()->tokenRange()).commit(name);
        throw BuildAbortException();
    }
    module_->declareResource(decl->ref(), std::move(resource));
    if (exportedRefs_.contains(name)) {
        module_->setResourceExported(decl->ref());
    }
    resourceDecls_[name] = ast;
    {
        // The declaration rows the cache writes keep the resource's facts as the declaration
        // states them: the modifiers it writes (the same index the kernel record was filled
        // through) and the members of a group. A reader rebuilds the same record from the row.
        camel::compile::gct::DeclaredAux declared;
        declared.name          = name;
        declared.origin        = ast->load()->origin();
        declared.namespacePath = decl->declaredIn();
        for (size_t i = 0; i < AST::kResourceModifierCount; ++i) {
            declared.resourceModifiers.setModifier(i, decl->hasModifier(i));
        }
        for (const Reference &member : decl->members()) {
            declared.resourceMembers.push_back(member.toString());
        }
        tree_->addResourceDeclaration(std::move(declared));
    }
    LEAVE("ResourceDecl");
    return nullptr;
}

void Builder::checkResourceGroups() {
    for (const auto &[name, ast] : resourceDecls_) {
        const auto *decl = module_->resource(Reference(name));
        if (decl == nullptr || decl->members.empty()) {
            continue;
        }
        std::vector<AmbientEntry> expanded;
        std::vector<std::string> active;
        std::string failed;
        if (!resolveAmbientResource(module_, Reference(name), expanded, active, &failed, ast)) {
            diags_->of(SemanticDiag::UnknownResource)
                .at(ast->load()->tokenRange())
                .commit(failed, name);
            throw BuildAbortException();
        }
    }
}

bool Builder::resolveAmbientResource(
    const camel::core::module::module_ptr_t &in, const Reference &name,
    std::vector<AmbientEntry> &out, std::vector<std::string> &active, std::string *failed,
    const AST::node_ptr_t &where) {
    const std::string written = name.toString();
    const std::string key     = (in ? in->name() : std::string()) + "::" + written;
    if (std::find(active.begin(), active.end(), key) != active.end()) {
        diags_->of(SemanticDiag::ResourceGroupCycle)
            .at(where->load()->tokenRange())
            .commit(written, resourceCycleText(active, key));
        throw BuildAbortException();
    }
    struct ActiveGuard {
        std::vector<std::string> &active;
        ~ActiveGuard() { active.pop_back(); }
    } guard{active};
    active.push_back(key);
    if (in) {
        if (const auto *decl = in->resource(name)) {
            if (in.get() == module_.get() || decl->exported) {
                if (decl->members.empty()) {
                    // A resource of a module is named with the module, as an operator of one is
                    // (design principles 14.2): `fs::handle` is one thing, wherever it is used.
                    // A name shown for a resource of this module leaves the module out, since
                    // there is nothing to tell it apart from; the module the resource is declared
                    // in is half of its identity, and that is what the operator's own declaration
                    // and this clause are compared as (see resourceIdentities).
                    out.push_back(
                        AmbientEntry{
                            .key =
                                in.get() == module_.get() ? written : in->name() + "::" + written,
                            // A `resource` declaration is state outside the program, and it is
                            // the only thing a clause names (design principles 3.3): a `var` is
                            // not a resource, and a module's top level has none (205).
                            .external = true,
                            // The words the declaration wrote: how the effects on the resource may
                            // be ordered follows from them, and a clause may write a `readonly`
                            // resource never (design principles 11.3, 3.3).
                            .modifiers = decl->modifiers});
                    return true;
                }
                for (const Reference &member : decl->members) {
                    if (!resolveAmbientResource(in, member, out, active, failed, where)) {
                        return false;
                    }
                }
                return true;
            }
        }
    }
    if (sem::isStandardResource(written)) {
        out.push_back(AmbientEntry{.key = written, .external = true});
        return true;
    }
    if (in) {
        // A name imported by name (`import { r } from m`), then a module prefix (`m::r`).
        if (auto source = in->importedSource(name)) {
            return resolveAmbientResource(
                source->first,
                source->second,
                out,
                active,
                failed,
                where);
        }
        for (const auto &[prefix, mod] : in->importedNamespaces()) {
            if (written.size() > prefix.size() + 2 &&
                written.compare(0, prefix.size(), prefix) == 0 &&
                written.compare(prefix.size(), 2, "::") == 0) {
                return resolveAmbientResource(
                    mod,
                    Reference(written.substr(prefix.size() + 2)),
                    out,
                    active,
                    failed,
                    where);
            }
        }
    }
    if (failed != nullptr) {
        *failed = written;
    }
    return false;
}

namespace {

/// What one entry of a `uses` clause promises (design principles 3.3): an entry without `var` is a
/// read and one with `var` is a write, and a function that both reads and writes a resource lists
/// both entries -- the two unite to the read-modify-write. `uses *` and `uses var *` are the same
/// two promises for every resource at once. This is the one reading every place that turns a
/// clause into a signature uses.
sem::AccessMode clauseAccess(bool write) {
    return write ? sem::AccessMode::Write : sem::AccessMode::Read;
}

} // namespace

sem::ResourceSignature
Builder::streamResourceSignatureOf(const AST::node_ptr_t &streamTypeAst, const StreamType *built) {
    sem::ResourceSignature signature;
    const AST::ResourceClauseLoad *clause = nullptr;
    if (streamTypeAst != nullptr && streamTypeAst->size() > 1) {
        const AST::node_ptr_t &clauseNode = streamTypeAst->at(1);
        if (clauseNode != nullptr && clauseNode->load()->type() == AST::LoadType::ResourceClause) {
            clause = clauseNode->loadAs<AST::ResourceClauseLoad>().get();
        }
    }
    if (clause == nullptr || built == nullptr) {
        return signature;
    }
    // The clause of a stream names no parameter: a stream is pulled, not called with arguments,
    // so every name in it is a resource the pull reaches directly (`resolveAmbientResource`).
    static const std::vector<std::string_view> clauseParameters{};
    const parse::ClauseReading reading = parse::readResourceClause(clause, clauseParameters);
    signature.spelling                 = reading.spelling;
    // The capability words alone promise nothing about the rest: Generic, as for a function.
    if ((reading.spelling || reading.panic) && reading.clause.form() == res::ClauseForm::Open) {
        return signature;
    }
    signature.mode = sem::ResourceSignature::Mode::Concrete;
    if (clause->pure() && !clause->uses().empty()) {
        diags_->of(SemanticDiag::PureAndUses).at(clause->tokenRange()).commit(built->toString());
        throw BuildAbortException();
    }
    if (reading.clause.isPure()) {
        return signature;
    }
    std::vector<AmbientEntry> ambient;
    std::vector<sem::ResourceSignature::AmbientUse> ambientUses;
    std::vector<std::string> active;
    std::string failed;
    for (const AST::ResourceClauseLoad::Uses &use : clause->uses()) {
        if (use.star) {
            // `*`: every resource, read without `var` and written with it; both entries list both
            // and unite to the read-modify-write.
            signature.anyResource =
                signature.anyResource.has_value()
                    ? sem::uniteAccess(*signature.anyResource, clauseAccess(use.write))
                    : clauseAccess(use.write);
            continue;
        }
        const std::string written = use.resource.toString();
        ambient.clear();
        if (!resolveAmbientResource(
                module_,
                use.resource,
                ambient,
                active,
                &failed,
                streamTypeAst)) {
            diags_->of(SemanticDiag::UnknownResource)
                .at(clause->tokenRange())
                .commit(written, built->toString());
            throw BuildAbortException();
        }
        for (const AmbientEntry &entry : ambient) {
            if (entry.modifiers.readonly && use.write) {
                diags_->of(SemanticDiag::ReadonlyResourceWritten)
                    .at(use.range)
                    .commit(sem::resourceDisplayName(entry.key), clause->geneCode());
                throw BuildAbortException();
            }
            const auto known =
                std::find_if(ambientUses.begin(), ambientUses.end(), [&](const auto &other) {
                    return other.name == entry.key;
                });
            if (known != ambientUses.end()) {
                known->mode      = sem::uniteAccess(known->mode, clauseAccess(use.write));
                known->modifiers = sem::uniteModifiers(known->modifiers, entry.modifiers);
                continue;
            }
            ambientUses.push_back(
                sem::ResourceSignature::AmbientUse{
                    .name      = entry.key,
                    .mode      = clauseAccess(use.write),
                    .modifiers = entry.modifiers});
        }
    }
    std::sort(ambientUses.begin(), ambientUses.end(), [](const auto &a, const auto &b) {
        return a.name < b.name;
    });
    signature.ambient = std::move(ambientUses);
    sem::ambientCarriesExternal(signature);
    return signature;
}

sem::ResourceSignature Builder::resourceSignatureOf(
    const AST::node_ptr_t &funcTypeAst, const FunctionType *built, bool declaration) {
    sem::ResourceSignature signature;
    const AST::ResourceClauseLoad *clause = nullptr;
    if (funcTypeAst != nullptr && funcTypeAst->size() > 3) {
        const AST::node_ptr_t &clauseNode = funcTypeAst->at(3);
        if (clauseNode != nullptr && clauseNode->load()->type() == AST::LoadType::ResourceClause) {
            clause = clauseNode->loadAs<AST::ResourceClauseLoad>().get();
        }
    }
    if (clause == nullptr || built == nullptr) {
        // No clause: a type that promises nothing about resources (Generic).
        return signature;
    }
    // What the clause says -- which words it writes and which form it takes -- is read in one place
    // (parse::readResourceClause). What a signature does with that reading (which entries become
    // parameters, which become ambient accesses, and which promises they make) is the signature's
    // own business and stays below.
    std::vector<std::string_view> clauseParameters;
    clauseParameters.reserve(built->withTypesCount() + built->normTypesCount());
    for (size_t i = 0; i < built->withTypesCount() + built->normTypesCount(); ++i) {
        const bool isWith = i < built->withTypesCount();
        if (isWith ? built->withIsConstasAt(i)
                   : built->normIsConstasAt(i - built->withTypesCount())) {
            continue;
        }
        clauseParameters.push_back(std::string_view(built->argNameAt(i)));
    }
    const parse::ClauseReading reading = parse::readResourceClause(clause, clauseParameters);
    signature.spelling                 = reading.spelling;
    // A clause that writes a capability and nothing else (`f! spelling`, `f(): T panic`) declares
    // that capability without promising anything about the rest: the same reading as a declaration
    // that writes no clause at all, which promises nothing (Generic). Otherwise the word could only
    // be written beside a full account of the body's resources -- and a pass that reads the
    // spelling and does anything else could not declare it (design principles 10.4), while `panic`
    // would claim the empty resource set (`pure`) merely by being written. A fault statement is not
    // a promise about effects: an operator that faults may still write `console` (design principles
    // 3.6), and the resources a declaration publishes stay the operator's own
    // (docs/design/evaluation/resources.cn.md 4).
    if ((reading.spelling || reading.panic) && reading.clause.form() == res::ClauseForm::Open) {
        return signature;
    }
    signature.mode = sem::ResourceSignature::Mode::Concrete;
    if (clause->pure() && !clause->uses().empty()) {
        diags_->of(SemanticDiag::PureAndUses).at(clause->tokenRange()).commit(built->toString());
        throw BuildAbortException();
    }
    if (reading.clause.isPure()) {
        // `pure` promises no write (docs/design/evaluation/resources.cn.md 4, step 5; design
        // principles 3.3: a read is a dependency and not an effect, so what the body reads keeps
        // the promise). The signature published here is the empty one, because the reads are the
        // function's own business: a caller is told what it may assume, and what it may assume is
        // that nothing is written. A `var` parameter is a value handed in and handed back, not a
        // resource of the call, so it adds nothing to the promise.
        return signature;
    }
    if (reading.clause.form() == res::ClauseForm::Only) {
        // `uses only [...]` limits what an instantiation may touch. A name that resolves to a group
        // stands for each member (the same expansion `uses` makes), so a selector list names the
        // resources themselves; `*` and `handle` are selectors of their own. The set the clause
        // constrains is measured later, from the body; the selectors are what this position keeps.
        signature.onlySet = true;
        for (const res::Selector &selector : reading.clause.selectors()) {
            if (selector.kind() != res::SelectorKind::Name) {
                signature.onlySelectors.push_back(selector);
                continue;
            }
            std::vector<AmbientEntry> expanded;
            std::vector<std::string> active;
            std::string failed;
            if (!resolveAmbientResource(
                    module_,
                    Reference(std::string(selector.name())),
                    expanded,
                    active,
                    &failed,
                    funcTypeAst)) {
                diags_->of(SemanticDiag::UnknownResource)
                    .at(clause->tokenRange())
                    .commit(std::string(selector.name()), built->toString());
                throw BuildAbortException();
            }
            for (const AmbientEntry &entry : expanded) {
                signature.onlySelectors.push_back(
                    res::Selector::named(entry.key, selector.writable()));
            }
        }
        return signature;
    }
    // The parameters the clause may name, in the numbering a call uses: with parameters first,
    // ordinary ones after them; the `constas` parameter is not a runtime argument and is
    // dropped from that numbering (builder_generics.cpp: signatureIndexAt).
    struct Parameter {
        std::string name;
        uint8_t index = 0;
        /// The parameter's place in the numbering a call uses, before it is narrowed to the one
        /// byte a signature entry holds. A parameter past the 256th has no entry a signature can
        /// carry, which is what the measurement gives up on (builder_resources.cpp:
        /// addVarParameters).
        size_t runtime = 0;
        Type *type     = nullptr;
        bool isVar     = false;
    };
    std::vector<Parameter> parameters;
    const size_t withCount = built->withTypesCount();
    const size_t normCount = built->normTypesCount();
    size_t runtimeIndex    = 0;
    for (size_t i = 0; i < withCount + normCount; ++i) {
        const bool isWith = i < withCount;
        if (isWith ? built->withIsConstasAt(i) : built->normIsConstasAt(i - withCount)) {
            continue;
        }
        Parameter param;
        param.name    = std::string(built->argNameAt(i));
        param.index   = static_cast<uint8_t>(runtimeIndex);
        param.runtime = runtimeIndex++;
        param.type    = isWith ? built->withTypeAt(i) : built->normTypeAt(i - withCount);
        param.isVar   = isWith ? built->withIsVarAt(i) : built->normIsVarAt(i - withCount);
        parameters.push_back(std::move(param));
    }
    std::vector<AmbientEntry> ambient;
    std::vector<sem::ResourceSignature::AmbientUse> ambientUses;
    std::vector<std::string> active;
    std::string failed;
    for (const AST::ResourceClauseLoad::Uses &use : clause->uses()) {
        if (use.star) {
            // `*`: every resource, read without `var` and written with it; both entries list both
            // and unite to the read-modify-write. The entry names no parameter and no module
            // resource, so nothing is resolved for it.
            signature.anyResource =
                signature.anyResource.has_value()
                    ? sem::uniteAccess(*signature.anyResource, clauseAccess(use.write))
                    : clauseAccess(use.write);
            continue;
        }
        const std::string written = use.resource.toString();
        const auto param =
            std::find_if(parameters.begin(), parameters.end(), [&](const Parameter &candidate) {
                return use.resource.plain() && candidate.name == use.resource.ident();
            });
        if (param != parameters.end()) {
            // A `var` parameter is a variable, and a clause never names one (design principles
            // 3.3): the `var` in the parameter list is where the cell is declared, and which
            // calls touch it is measured from the body. A handle parameter is the other kind of
            // entry a clause may name -- it says which handle the call is handed.
            if (param->isVar && !sem::isHandleType(param->type)) {
                diags_->of(SemanticDiag::VariableInUses)
                    .at(use.range)
                    .commit(written, clause->geneCode());
                throw BuildAbortException();
            }
            sem::ResourceSignature::ParamUse paramUse;
            paramUse.index = param->index;
            const bool handle = sem::isHandleType(param->type);
            // `var` in a clause says the call writes the resource; without it the call reads the
            // resource (design principles 3.3). A function that reads and writes the same
            // resource lists both entries: `uses [c, var c]` says the call reads the handle and
            // writes it, and the two uses are one entry with the read-modify-write mode. Only an
            // operator whose own record states the narrower access is read through that record.
            paramUse.mode = clauseAccess(use.write);
            if (handle) {
                paramUse.cls  = sem::ResourceClass::Handle;
                paramUse.name = sem::handleResourceName(param->type);
            } else {
                paramUse.cls = sem::ResourceClass::Object;
            }
            // A resource of a parameter is named by the parameter's number, its class and its name:
            // two writings of one clause name the same resource exactly when all three agree, and
            // the promise is the wider access (`uses [c, var c]` says the call read-modify-writes
            // the handle, not that it reads it). A writing of another class is another resource of
            // the same parameter, and the parameter list keeps it as another entry.
            const auto known = std::find_if(
                signature.params.begin(),
                signature.params.end(),
                [&](const auto &other) {
                    return other.index == paramUse.index && other.cls == paramUse.cls &&
                           other.name == paramUse.name;
                });
            if (known != signature.params.end()) {
                known->mode = sem::uniteAccess(known->mode, paramUse.mode);
                continue;
            }
            signature.params.push_back(std::move(paramUse));
            continue;
        }
        if (use.resource.plain() &&
            std::any_of(parameters.begin(), parameters.end(), [&](const Parameter &candidate) {
                return candidate.name == use.resource.ident();
            })) {
            continue;
        }
        // A type declaration has no parameter names, so its clause may name a type parameter in
        // scope (`uses F`, docs/reference/evaluation.cn.md 6.6): the clause is the resources of the
        // function type the parameter stands for, and it is read where the parameter is
        // substituted (`rebuildFunctionType`). Until then it is an entry of the signature that
        // promises nothing. `var F` asks to write what the type parameter is not, so it is refused
        // by the same rule a `var` parameter is. A declaration's own clause keeps naming the
        // declaration's parameters: it has no type parameters in the type it publishes.
        if (!declaration && use.resource.plain()) {
            const auto binding = typeScope_->get(Reference(use.resource.ident()));
            if (binding.has_value() && *binding != nullptr &&
                (*binding)->code() == TypeCode::TypeVar) {
                if (use.write) {
                    diags_->of(SemanticDiag::FunctionInUsesWritable).at(use.range).commit(written);
                    throw BuildAbortException();
                }
                const bool known = std::any_of(
                    signature.typeUses.begin(),
                    signature.typeUses.end(),
                    [&](const auto &other) { return other.name == written; });
                if (!known) {
                    sem::ResourceSignature::TypeUse entry;
                    entry.name = written;
                    signature.typeUses.push_back(std::move(entry));
                }
                continue;
            }
        }
        ambient.clear();
        if (!resolveAmbientResource(module_, use.resource, ambient, active, &failed, funcTypeAst)) {
            diags_->of(SemanticDiag::UnknownResource)
                .at(clause->tokenRange())
                .commit(written, built->toString());
            throw BuildAbortException();
        }
        for (const AmbientEntry &entry : ambient) {
            // Every entry a clause resolves to is a resource of a module (design principles 3.3):
            // a `var` is not one, and a module's top level holds no `var` (205), so there is no
            // "the module's own cell" for a clause to name and nothing to refuse here.
            if (entry.modifiers.readonly && use.write) {
                // A read-only resource is only ever read (design principles 11.3, 3.3): the graph
                // a function is and the spelling of a name are values nothing that runs writes, so
                // no clause can declare a write of one. The refusal names the resource and the
                // modifier that forbids it, so that it reads as the declaration's answer and not
                // as the clause's.
                diags_->of(SemanticDiag::ReadonlyResourceWritten)
                    .at(use.range)
                    .commit(sem::resourceDisplayName(entry.key), clause->geneCode());
                throw BuildAbortException();
            }
            const auto known =
                std::find_if(ambientUses.begin(), ambientUses.end(), [&](const auto &other) {
                    return other.name == entry.key;
                });
            if (known != ambientUses.end()) {
                // One ambient resource is one use: `uses [fs, var fs]` says nothing twice. The
                // read and the write of the two entries are one entry with the read-modify-write
                // mode; `uses var fs` alone is a write and no read.
                known->mode      = sem::uniteAccess(known->mode, clauseAccess(use.write));
                known->modifiers = sem::uniteModifiers(known->modifiers, entry.modifiers);
                continue;
            }
            ambientUses.push_back(
                sem::ResourceSignature::AmbientUse{
                    .name      = entry.key,
                    .mode      = clauseAccess(use.write),
                    .modifiers = entry.modifiers});
        }
    }
    std::sort(ambientUses.begin(), ambientUses.end(), [](const auto &a, const auto &b) {
        return a.name < b.name;
    });
    signature.ambient = std::move(ambientUses);
    // `uses [F, G]` and `uses [G, F]` name one clause: the type parameters the clause reads are
    // held the way the ambient resources are, sorted by name.
    std::sort(
        signature.typeUses.begin(),
        signature.typeUses.end(),
        [](const auto &a, const auto &b) { return a.name < b.name; });
    // One order for a parameter's resources, the one `uniteReach` sorts by: the number, then
    // the class, then the name. Two entries of one parameter are otherwise printed in the order
    // the clause and the parameter list happened to add them, and the same declaration would
    // read two ways depending on which half was written first.
    std::sort(signature.params.begin(), signature.params.end(), [](const auto &a, const auto &b) {
        if (a.index != b.index) {
            return a.index < b.index;
        }
        if (a.cls != b.cls) {
            return static_cast<int>(a.cls) < static_cast<int>(b.cls);
        }
        if (a.kind != b.kind) {
            return static_cast<int>(a.kind) < static_cast<int>(b.kind);
        }
        return a.name < b.name;
    });
    // The resources the clause wrote are what it promises, and a resource the program does not own
    // brings its effect on the world with it (design principles 3.3): a clause that names one
    // covers the body that reaches it, and one that leaves it out does not.
    sem::ambientCarriesExternal(signature);
    return signature;
}

GCT::TagUse Builder::tagUseOf(const AST::node_ptr_t &useAst) {
    GCT::TagUse use;
    const auto tagUse = useAst->loadAs<AST::TagUseLoad>();
    use.name          = tagUse->name().toString();
    use.origin        = useAst->load()->origin();
    for (size_t a = 0; a < useAst->size(); ++a) {
        // The uses are attached as a list of `Data` lists (one per use); the arguments are
        // compile-time values, lowered like any other expression. The GIR builder keeps the
        // constant ones and reports the others.
        const AST::node_ptr_t &dataList = useAst->at(a);
        for (const auto &argument : *dataList) {
            use.args.push_back(visitData(argument));
        }
    }
    return use;
}

std::vector<GCT::TagUse> Builder::tagUsesOf(const AST::node_ptr_t &ast) {
    std::vector<GCT::TagUse> uses;
    if (ast == nullptr) {
        return uses;
    }
    for (size_t i = 0; i < ast->size(); ++i) {
        const auto &child = ast->at(i);
        // Where the implementation of a declaration without a body lives (design principles 9.4):
        // the `from` clause is one fact of the declaration, carried as a use of the `from` clause
        // (it cannot be written as `#from`: `from` is a keyword). The declaration's readers read
        // that one use.
        if (child->type() == AST::LoadType::Repeated &&
            child->loadAs<AST::RepeatedLoad>()->nodeName() == "NativeFrom") {
            for (const auto &uri : *child) {
                GCT::TagUse use;
                use.name   = "from";
                use.origin = uri->load()->origin();
                use.args.push_back(visitData(uri));
                uses.push_back(std::move(use));
            }
            continue;
        }
        if (child->type() != AST::LoadType::Repeated) {
            continue;
        }
        const std::string &name = child->loadAs<AST::RepeatedLoad>()->nodeName();
        const bool inherited    = name == "InheritedTagUse";
        if (name != "TagUse" && !inherited) {
            continue;
        }
        for (const auto &useAst : *child) {
            GCT::TagUse use = tagUseOf(useAst);
            use.inherited   = inherited;
            use.scope       = useAst->loadAs<AST::TagUseLoad>()->scope();
            uses.push_back(std::move(use));
        }
    }
    return uses;
}

void Builder::attachTagUses(const GCT::node_ptr_t &gct, const AST::node_ptr_t &ast) {
    if (gct == nullptr) {
        return;
    }
    const std::vector<GCT::TagUse> uses = tagUsesOf(ast);
    bool func                           = false;
    bool type                           = false;
    if (ast != nullptr && ast->type() == AST::LoadType::Stmt) {
        const AST::StmtType stmtType = ast->loadAs<AST::StmtLoad>()->stmtType();
        func                         = stmtType == AST::StmtType::Func;
        type                         = stmtType == AST::StmtType::Type;
    }
    for (const GCT::TagUse &use : uses) {
        if (use.inherited && use.scope != 0) {
            tree_->markNamespaceTagScope(use.scope, func, type);
        }
    }
    tree_->addTagUses(gct, uses);
}

void Builder::attachNamespaceTagScopes(const AST::node_ptr_t &ast) {
    if (ast == nullptr) {
        return;
    }
    for (size_t i = 0; i < ast->size(); ++i) {
        const auto &child = ast->at(i);
        if (child->type() != AST::LoadType::Repeated ||
            child->loadAs<AST::RepeatedLoad>()->nodeName() != "NamespaceTagUse") {
            continue;
        }
        for (const auto &useAst : *child) {
            GCT::TagUse use = tagUseOf(useAst);
            use.inherited   = true;
            use.scope       = useAst->loadAs<AST::TagUseLoad>()->scope();
            tree_->addNamespaceTagUse(use.scope, std::move(use));
        }
    }
}

node_ptr_t Builder::visitFuncDecl(const AST::node_ptr_t &ast) {
    ENTER("FuncDecl");
    GUARD(ast->type() == AST::LoadType::Stmt, "Expected StmtLoad type for FuncDecl");
    GUARD(ast->size() >= 1, "FuncDecl AST should have at least one child.");

    const auto &funcDataNode = ast->atAs<AST::FuncDataLoad>(ast->size() - 1);
    const auto &declLoad     = ast->loadAs<AST::FuncDeclLoad>();
    if (!declLoad->operatorSymbol().empty()) {
        // `func operator +(a: V, b: V): V` (design principles 6.3): the function of the
        // operator's reserved name, which the parser and the AST builder chose.
        checkOperatorDeclaration(declLoad->operatorSymbol(), funcDataNode, ast);
    } else if (!validateIdent(funcDataNode->loadAs<AST::FuncDataLoad>()->ref().ident())) {
        // The names of the form `__x__` are the compiler's: the operators are functions of
        // such names (`a + b` is `__add__(a, b)`), and code the compiler writes itself refers
        // to them (`t += u` on a tensor, the tag operators of `??`). A `let` could not take
        // one; a function could, and `func __add__` then replaced `+` in the whole module. A
        // program overloads an operator with `func operator +` instead.
        diags_->of(SemanticDiag::ReservedIdentifier).at(ast->load()->tokenRange()).commit();
        throw BuildAbortException();
    }
    funcDeclPending_    = true;
    // An exported function that is not generic writes the type it gives (design principles 6.4):
    // a module that imports it reads the declaration and never the body, and a function with no
    // head parameter has nothing the result's type could be read from, so what it gives is
    // written after `=>`. A function the module keeps private may leave it out and have it
    // inferred from the body, and a generic one may leave it out and have it inferred for each
    // instance -- the three facts are read off one declaration: exported, not generic, no result
    // type written. An operator overload is read from its symbol (its name is the compiler's) and
    // a body-less declaration has NativeDeclarationIncomplete to answer for its signature, so
    // both are left to their own checks.
    if (declLoad->operatorSymbol().empty() && !declLoad->ruleBinding() &&
        funcDataNode->size() >= 2 && exportedRefs_.contains(declLoad->ref().toString())) {
        const auto &funcTypeNode = funcDataNode->atAs<AST::FuncTypeLoad>(0);
        const bool generic       = !funcTypeNode->loadAs<AST::FuncTypeLoad>()->typeParams().empty();
        const bool written       = !funcTypeNode->atAs<AST::OptionalLoad>(2)->empty();
        if (!generic && !written) {
            diags_->of(SemanticDiag::ExportedFunctionNeedsResultType)
                .at(funcTypeNode->load()->tokenRange())
                .commit(declLoad->ref().toString());
            throw BuildAbortException();
        }
    }
    node_ptr_t funcNode = visitFuncData(funcDataNode);
    if (declLoad->ruleBinding()) {
        // The function a rule with `with` parameters is written as: a use of its name as a value
        // is the call that binds them and gives the `Rule`, not a function value (design
        // principles 7.5). The graph builder reads the mark from the FUNC node.
        funcNode->setRuleBinding();
    }
    switch (declLoad->ruleSide()) {
    case AST::RuleSide::None:
        break;
    case AST::RuleSide::Left:
        funcNode->setRuleSide(camel::compile::gct::RuleSide::Left);
        break;
    case AST::RuleSide::Right:
        funcNode->setRuleSide(camel::compile::gct::RuleSide::Right);
        break;
    case AST::RuleSide::Condition:
        funcNode->setRuleSide(camel::compile::gct::RuleSide::Condition);
        break;
    }

    // Decorator annotations are lowered to ANNO nodes attached after FUNC payload.
    // Each ANNO node owns one lowered GCT expression (currently lowered from funcAnno -> Data).
    // The tag uses written before the declaration are in a repeated child of their own; they
    // are kept beside the node (Tree::addTagUses), not in it.
    for (size_t i = 0; i + 1 < ast->size(); ++i) {
        const auto &child = ast->at(i);
        if (child->type() != AST::LoadType::Repeated ||
            child->loadAs<AST::RepeatedLoad>()->nodeName() != "FuncAnno") {
            continue;
        }
        for (const auto &annoAst : *child) {
            GUARD(annoAst->type() == AST::LoadType::Data, "FuncAnno should lower to AST Data.");
            node_ptr_t annoExprNode = visitData(annoAst);
            node_ptr_t annoNode     = tree_->makeAnno();
            *annoNode << annoExprNode;
            *funcNode << annoNode;
        }
    }
    attachTagUses(funcNode, ast);

    LEAVE("FuncDecl");
    return funcNode;
}

/*
TypeDecl(Ref ref, string uri) : Type? type ;
*/
namespace {

/// A mention of the type being declared, and whether it is held directly.
struct TypeMention {
    bool any      = false; // the type names itself somewhere in its right-hand side
    bool directly = false; // ... in a place a value of it would be held in, not behind `[]`
    // ... behind a map, a set or another non-array collection: legal by 5.2, but only the array
    // case has a representation today.
    bool viaOtherCollection = false;
};

/// Whether a type holds a reference anywhere inside it: a reference type itself, a part of a
/// tuple, a field of a struct, an element, a stream element, a function's parameters or result,
/// an enum payload, or a type argument. This is the static content rule of a reference's state
/// (design principles 3.3): the state may hold no reference, directly or through a value type.
bool typeHoldsReference(Type *type, int depth = 0) {
    if (type == nullptr || depth > 16) {
        return false;
    }
    if (RefType::is(type)) {
        return true;
    }
    switch (type->code()) {
    case TypeCode::Tuple: {
        const auto *tuple = static_cast<const TupleType *>(type);
        for (size_t i = 0; i < tuple->size(); ++i) {
            if (typeHoldsReference(tuple->typeAt(i), depth + 1)) {
                return true;
            }
        }
        return false;
    }
    case TypeCode::Struct: {
        const auto *record = static_cast<const StructType *>(type);
        for (size_t i = 0; i < record->size(); ++i) {
            if (typeHoldsReference(record->typeAt(i), depth + 1)) {
                return true;
            }
        }
        return false;
    }
    case TypeCode::Array: {
        const auto *array = static_cast<const ArrayType *>(type);
        return typeHoldsReference(array->elemType(), depth + 1);
    }
    case TypeCode::Stream: {
        const auto *stream = static_cast<const StreamType *>(type);
        return typeHoldsReference(stream->elemType(), depth + 1);
    }
    case TypeCode::Function: {
        const auto *function = static_cast<const FunctionType *>(type);
        for (size_t i = 0; i < function->withTypesCount() + function->normTypesCount(); ++i) {
            Type *parameter = i < function->withTypesCount()
                                  ? function->withTypeAt(i)
                                  : function->normTypeAt(i - function->withTypesCount());
            if (typeHoldsReference(parameter, depth + 1)) {
                return true;
            }
        }
        return function->hasExitType() && typeHoldsReference(function->exitType(), depth + 1);
    }
    default:
        break;
    }
    if (const auto *enumType = asEnumType(type); enumType != nullptr) {
        for (size_t tag = 0; tag < enumType->variantCount(); ++tag) {
            for (Type *field : enumType->variant(tag).fieldTypes) {
                if (typeHoldsReference(field, depth + 1)) {
                    return true;
                }
            }
        }
        return false;
    }
    if (isOtherType(type->code())) {
        const auto *other = static_cast<const OtherType *>(type);
        for (Type *argument : other->paramsSpan()) {
            if (typeHoldsReference(argument, depth + 1)) {
                return true;
            }
        }
    }
    return false;
}

void findTypeMention(
    const AST::node_ptr_t &ast, const std::string &name, bool inCollection, bool inArray,
    TypeMention &out) {
    if (ast == nullptr || out.directly) {
        return;
    }
    if (ast->type() == AST::LoadType::Type) {
        const AST::TypeType typeType = ast->loadAs<AST::TypeLoad>()->typeType();
        if (typeType == AST::TypeType::Ref &&
            ast->loadAs<AST::RefTypeLoad>()->ref().toString() == name) {
            out.any = true;
            out.directly |= !inCollection;
            out.viaOtherCollection |= inCollection && !inArray;
            return;
        }
        // An array or another collection type holds its elements by reference, which is what
        // lets a type contain itself (design principles 7.2). Anything else holds its parts in
        // the value.
        const bool indirect =
            inCollection || typeType == AST::TypeType::Array || typeType == AST::TypeType::Spec;
        // `Node[]` is the case with a representation (a slot array); a map or a set is not
        // handled yet, so its mentions are told apart here.
        const bool intoArray = inArray || typeType == AST::TypeType::Array;
        for (size_t i = 0; i < ast->size(); ++i) {
            findTypeMention(ast->at(i), name, indirect, intoArray, out);
        }
        return;
    }
    for (size_t i = 0; i < ast->size(); ++i) {
        findTypeMention(ast->at(i), name, inCollection, inArray, out);
    }
}

} // namespace

node_ptr_t Builder::visitTypeDecl(const AST::node_ptr_t &ast) {
    ENTER("TypeDecl");
    GUARD(ast->type() == AST::LoadType::Stmt, "Expected StmtLoad type for TypeDecl");
    const auto &typeNode = ast->optAtAs<AST::TypeLoad>(0);
    Type *type;
    const auto &typeLoad = ast->loadAs<AST::TypeDeclLoad>();
    std::vector<AST::node_ptr_t> decorators;
    for (size_t i = 0; i < ast->size(); ++i) {
        const AST::node_ptr_t &child = ast->at(i);
        if (child == nullptr || child->type() != AST::LoadType::Repeated ||
            child->loadAs<AST::RepeatedLoad>()->nodeName() != "TypeDecorator") {
            continue;
        }
        for (const AST::node_ptr_t &head : *child) {
            decorators.push_back(head);
        }
    }
    // A declaration in error declares nothing; uses of the name follow from that error.
    struct PoisonOnFailure {
        Builder &self;
        std::string name;
        int exceptions = std::uncaught_exceptions();
        ~PoisonOnFailure() {
            if (std::uncaught_exceptions() > exceptions) {
                self.poisonedTypes_.insert(name);
            }
        }
    } poisonOnFailure{*this, typeLoad->ref().toString()};
    // In progress until it is declared, for a module whose types this one needs and which
    // needs this one back (rejectTypeCycle).
    struct InProgress {
        camel::core::context::Context &context;
        InProgress(
            camel::core::context::Context &ctx, const camel::core::module::Module *mod,
            const std::string &name)
            : context(ctx) {
            context.enterTypeDeclaration(mod, name);
        }
        ~InProgress() { context.leaveTypeDeclaration(); }
    } inProgress{*context_, module_.get(), typeLoad->ref().toString()};
    // The declaration's node is made first: the tags written on its fields are recorded on it
    // while the type is lowered (visitStructType).
    node_ptr_t declNode = tree_->makeDecl(typeLoad->ref(), false);
    struct FieldTagOwner {
        Builder &self;
        node_ptr_t outer;
        FieldTagOwner(Builder &b, node_ptr_t owner)
            : self(b), outer(std::exchange(b.fieldTagOwner_, owner)) {}
        ~FieldTagOwner() { self.fieldTagOwner_ = outer; }
    } fieldTagOwner(*this, declNode);
    // A parameter of a type function may take a compile-time value rather than a type
    // (`type Buf<T, constas n: int> = T[n]`, design principles 7.6). Which parameters those are
    // is read from the declaration's parameter list, in the order it writes it.
    std::vector<bool> valueParams(typeLoad->params().size(), false);
    std::vector<AST::node_ptr_t> valueParamNodes;
    for (size_t i = 1; i < ast->size(); ++i) {
        const AST::node_ptr_t &child = ast->at(i);
        if (child == nullptr || child->type() != AST::LoadType::NamedPair) {
            continue;
        }
        if (!child->loadAs<AST::NamedPairLoad>()->isConstas()) {
            continue;
        }
        valueParamNodes.push_back(child);
        const std::string &valueName = child->loadAs<AST::NamedPairLoad>()->getRef().ident();
        const auto position =
            std::find(typeLoad->params().begin(), typeLoad->params().end(), valueName);
        if (position != typeLoad->params().end()) {
            valueParams[static_cast<size_t>(position - typeLoad->params().begin())] = true;
        }
    }
    const std::shared_ptr<AST::TypeLoad> declaredType =
        typeNode ? typeNode->loadAs<AST::TypeLoad>() : nullptr;
    const bool declaresTypeExpression = declaredType != nullptr &&
                                        declaredType->typeType() != AST::TypeType::Enum &&
                                        declaredType->typeType() != AST::TypeType::Struct;
    if (!valueParamNodes.empty() && !declaresTypeExpression && typeNode != nullptr) {
        // A value shapes the type the declaration computes, so it needs a right-hand side that is
        // a type expression: a struct writes fields, an enum its variants, and a native type is
        // provided elsewhere. A declaration without a body is answered by a module, and that
        // module's evaluator may read its value parameters too (`Jvp<F, m>`).
        diags_->of(SemanticDiag::TypeFunctionArguments)
            .at(valueParamNodes.front()->load()->tokenRange())
            .commit(
                typeLoad->ref().toString(),
                "a 'constas' parameter needs a declaration whose right-hand side is a type "
                "expression");
        throw BuildAbortException();
    }
    if (typeLoad->reference()) {
        // `type X& = T`, `type X&`, `type X& of P`: each declares a named reference type with its
        // own identity. `X& = T` states the content of a reference in the program; `X&` names one
        // whose state is outside it; `X& of P` is a derived reference owned by `P`. Uses write `X`
        // alone, never `X&` (the `&` already says it is a reference).
        const std::string name = typeLoad->ref().toString();
        if (!typeLoad->params().empty()) {
            diags_->of(SemanticDiag::TypeFunctionArguments)
                .at(ast->load()->tokenRange())
                .commit(name, "a reference type declaration cannot take type parameters");
            throw BuildAbortException();
        }
        Type *content = nullptr;
        Type *owner   = nullptr;
        if (typeLoad->derived()) {
            if (typeNode == nullptr) {
                diags_->of(SemanticDiag::UnresolvedTypeReference)
                    .at(ast->load()->tokenRange())
                    .commit("of");
                throw BuildAbortException();
            }
            owner = visitType(typeNode);
        } else if (typeNode != nullptr) {
            // The name of this declaration is a reference type, so writing it inside the content
            // is already a reference in the state: report it here, while the name is in scope as
            // the very type being declared, rather than leaving a self-reference unresolved.
            TypeMention mention;
            findTypeMention(typeNode, name, false, false, mention);
            if (mention.any) {
                diags_->of(SemanticDiag::RefContentHoldsRef)
                    .at(ast->load()->tokenRange())
                    .commit(name, "it holds a reference");
                throw BuildAbortException();
            }
            content = visitType(typeNode);
            if (typeHoldsReference(content)) {
                diags_->of(SemanticDiag::RefContentHoldsRef)
                    .at(ast->load()->tokenRange())
                    .commit(content->toString(), "it holds a reference");
                throw BuildAbortException();
            }
        }
        const std::string qualifiedName = module_->name() + "::" + name;
        type                            = RefType::named(qualifiedName, content, owner);
    } else if (
        !typeNode && !typeLoad->params().empty() &&
        camel::core::type::findNativeType(module_->name(), typeLoad->ref().toString()) == nullptr) {
        // `export type PayloadOf<T>`: a type function (design principles 7.6) -- any parameterised
        // type declared without a body that no native module provides, in any module --
        // declared here without a body; the compiler answers it, because what it answers is a field
        // of the type that a `match type` case cannot name. A module may answer one too (`Jvp<F>`,
        // which the transforms module registers): a call of a name nobody answers stays a type call
        // and is reported where the type is used. A type function that only takes a type
        // apart or puts one back together is written in the library as a `match type` instead.
        const string typeName = typeLoad->ref().toString();
        struct TypeScopeGuard {
            Builder &self;
            scope_ptr_t<Reference, Type *> outer;
            std::shared_ptr<std::set<std::string>> names;
            std::shared_ptr<std::set<std::string>> bound;
            std::shared_ptr<std::set<std::string>> packs;
            std::shared_ptr<std::map<std::string, size_t>> uses;
            bool bind;
            TypeScopeGuard(Builder &builder, scope_ptr_t<Reference, Type *> types)
                : self(builder), outer(std::move(types)), names(builder.dimNames_),
                  bound(builder.boundDims_), packs(builder.dimPacks_), uses(builder.dimUses_),
                  bind(builder.dimBindAllowed_) {}
            ~TypeScopeGuard() {
                self.typeScope_      = outer;
                self.dimNames_       = names;
                self.boundDims_      = bound;
                self.dimPacks_       = packs;
                self.dimUses_        = uses;
                self.dimBindAllowed_ = bind;
            }
        } typeScopeGuard{*this, typeScope_};
        pushScope();
        const std::vector<Type *> parameters =
            bindTypeParameters(typeLoad.get(), ast, typeName, &valueParams);
        std::vector<TypeValueParam> valueDefs;
        if (!valueParamNodes.empty()) {
            // The value parameter names are read as names of values, not as types, while the
            // declaration's constant arguments are checked and defaulted.
            dimNames_  = std::make_shared<std::set<std::string>>();
            boundDims_ = std::make_shared<std::set<std::string>>();
            dimPacks_  = std::make_shared<std::set<std::string>>();
            dimUses_   = std::make_shared<std::map<std::string, size_t>>();
            valueDefs  = bindTypeValueParameters(ast, typeLoad.get(), valueParams);
        }
        TypeFunctionType *function = TypeFunctionType::create(
            typeName,
            typeLoad->params(),
            TypeCallType::create(typeName, parameters),
            valueParams,
            true);
        if (!valueDefs.empty()) {
            function->setValueParamDefs(std::move(valueDefs));
        }
        type = function;
    } else if (!typeNode) {
        // `export type Graph`, `export type Txn<F>`: the type is provided by the C++ module of
        // the same name, under this name (design principles 8.8), like a function without a
        // body. Its identity is the module and the name.
        type = camel::core::type::findNativeType(module_->name(), typeLoad->ref().toString());
        if (type == nullptr) {
            diags_->of(SemanticDiag::NativeTypeNotProvided)
                .at(ast->load()->tokenRange())
                .commit(typeLoad->ref().toString(), module_->name());
            throw BuildAbortException();
        }
    } else if (typeNode->loadAs<AST::TypeLoad>()->typeType() == AST::TypeType::Enum) {
        // The name is in scope before the variants are read, so that a variant field can hold
        // the enum itself (`type Tree = enum { Node(Tree, Tree) }`).
        type = declareEnumType(typeNode, typeLoad.get(), decorators);
    } else if (typeNode->loadAs<AST::TypeLoad>()->typeType() == AST::TypeType::Struct) {
        // `type Name<params> = { field: T, ... }` declares a named struct type (design
        // principles 7.2). A name used where a value of a struct type is expected declares
        // nothing: `type Alias = Other` stays an alias for the type `Other` (structural).
        if (typeLoad->params().empty()) {
            // A type that mentions itself where a value of it would have to be held: a cycle
            // that can never be built (design principles 7.2). Recursion through an array, a map,
            // a set or an enum is admitted by the rule and needs a shape this compiler does not
            // have, so it is named rather than left unresolved.
            TypeMention mention;
            findTypeMention(typeNode, typeLoad->ref().toString(), false, false, mention);
            if (mention.any) {
                const std::string name = typeLoad->ref().toString();
                if (mention.directly) {
                    diags_->of(SemanticDiag::ModuleTypeCycle)
                        .at(ast->load()->tokenRange())
                        .commit(name, name + " -> " + name);
                    throw BuildAbortException();
                }
                if (mention.viaOtherCollection) {
                    diags_->of(SemanticDiag::TypeAliasRecursionUnrepresented)
                        .at(ast->load()->tokenRange())
                        .commit(name);
                    throw BuildAbortException();
                }
                // Through an array: declareStructType puts the name in scope before the fields
                // are read, so `type Node = { children: Node[] }` denotes one type object.
            }
        }
        type = declareStructType(typeNode, typeLoad.get(), decorators);
    } else if (typeLoad->params().empty()) {
        // A type that mentions itself where a value of it would have to be held: a cycle that
        // can never be built. Only an enum is declared with its name in scope, so any other
        // self-reference is reported here, with the chain that closes it (design principles
        // 7.2: recursion is through an array, a map, a set or an enum).
        TypeMention mention;
        findTypeMention(typeNode, typeLoad->ref().toString(), false, false, mention);
        if (mention.any) {
            const std::string name = typeLoad->ref().toString();
            if (!mention.directly) {
                // A recursion the rule admits, whose shape this compiler does not have: the
                // diagnostic names the rule and what to write instead of leaving the name
                // unresolved.
                diags_->of(SemanticDiag::TypeAliasRecursionUnrepresented)
                    .at(ast->load()->tokenRange())
                    .commit(name);
            } else {
                diags_->of(SemanticDiag::ModuleTypeCycle)
                    .at(ast->load()->tokenRange())
                    .commit(name, name + " -> " + name);
            }
            throw BuildAbortException();
        }
        type = applyTypeDecorators(visitType(typeNode), decorators);
    } else {
        // A type function (`type Pair<T> = (T, T)`, `type Buf<T, constas n: int> = T[n]`): the
        // right-hand side is an ordinary type expression in which the type parameters are type
        // variables and a value parameter's name is an extent (design principles 7.4, 7.6). A use
        // gives the values its own way -- `Buf<f32, const 4>` -- and the body computes the type it
        // means (visitSpecType); nothing of the declaration reaches a graph.
        const string typeName = typeLoad->ref().toString();
        struct TypeFunctionGuard {
            Builder &self;
            scope_ptr_t<Reference, Type *> types;
            std::shared_ptr<std::set<std::string>> names;
            std::shared_ptr<std::set<std::string>> bound;
            std::shared_ptr<std::set<std::string>> packs;
            std::shared_ptr<std::map<std::string, size_t>> uses;
            bool bind;
            explicit TypeFunctionGuard(Builder &builder)
                : self(builder), types(builder.typeScope_), names(builder.dimNames_),
                  bound(builder.boundDims_), packs(builder.dimPacks_), uses(builder.dimUses_),
                  bind(builder.dimBindAllowed_) {}
            ~TypeFunctionGuard() {
                self.typeScope_      = types;
                self.dimNames_       = names;
                self.boundDims_      = bound;
                self.dimPacks_       = packs;
                self.dimUses_        = uses;
                self.dimBindAllowed_ = bind;
            }
        } typeFunctionGuard(*this);
        pushScope();
        bindTypeParameters(typeLoad.get(), ast, typeName, &valueParams);
        // The names of the value parameters are what the right-hand side reads where an extent is
        // written, and a name that stands for a value is not a type: both come from here
        // (dimNames_, design principles 7.4).
        dimNames_  = std::make_shared<std::set<std::string>>();
        boundDims_ = std::make_shared<std::set<std::string>>();
        dimPacks_  = std::make_shared<std::set<std::string>>();
        dimUses_   = std::make_shared<std::map<std::string, size_t>>();
        std::vector<TypeValueParam> values =
            bindTypeValueParameters(ast, typeLoad.get(), valueParams);
        // The body is a type expression that is evaluated where the declaration is applied: a
        // `static error` reached in it is the body's result and is reported at the application
        // that reached it (visitSpecType, TypeCallType::evaluate).
        TypeFunctionType *function = TypeFunctionType::create(
            typeName,
            typeLoad->params(),
            [&] {
                const StaticErrorDeferralScope deferring(*this);
                return applyTypeDecorators(visitType(typeNode), decorators);
            }(),
            valueParams);
        if (!values.empty()) {
            // What a use is checked and completed against: the type of each value and the default
            // the declaration writes. Kept on the declaration, which the modules importing it use
            // (design principles 6.4, 7.6).
            function->setValueParamDefs(std::move(values));
        }
        type = function;
    }
    // A program's own `Map` or `Set` takes the place of the built-in collection type of that
    // name: programs written before those existed keep their meaning.
    if (const auto builtin = typeScope_->get(typeLoad->ref(), false);
        builtin.has_value() && isCollectionPrototype(builtin.value())) {
        typeScope_->erase(typeLoad->ref(), false);
    }
    // A handle type is a reference type: `type X& = T` (state in the program) or `type X&`
    // (state outside it). Its values are references and `isHandleType` reads the reference type
    // (design principles 3.3, 3.5); a declaration no longer marks its struct or enum as a handle.
    typeScope_->insert(typeLoad->ref(), type);
    // The context carries the recorder as the opaque handle the runtime side keeps, so the type
    // comes back here, where the recorder's interface is known.
    if (auto *recorder = static_cast<camel::compile::SemanticRecorder *>(
            context_ ? context_->semanticRecorder() : nullptr)) {
        recorder->typeDeclared(ast->load()->origin(), typeLoad->ref().toString(), type);
    }
    // Where a use of this name is to say it was declared: the language server answers
    // "where is this type declared" from this, in this module and in the modules importing it.
    {
        std::vector<std::string> declared(namespacePath_);
        const auto paths = typeLoad->ref().paths();
        declared.insert(declared.end(), paths.begin(), paths.end());
        declared.push_back(typeLoad->ref().ident());
        module_->noteTypeDeclarationOrigin(Reference(declared), ast->load()->origin());
    }
    if (exportedRefs_.contains(typeLoad->ref().toString())) {
        // Exported at once: a module that imports this one back may need it before this one
        // is through (see visitModule).
        module_->exportType(typeLoad->ref(), type);
    }
    *declNode << tree_->makeType(type);
    // The tags written before the declaration itself (`#tag type P = ...`).
    attachTagUses(declNode, ast);
    LEAVE("TypeDecl");
    return declNode;
}

std::vector<Type *> Builder::bindTypeParameters(
    const AST::TypeDeclLoad *decl, const AST::node_ptr_t &ast, const std::string &name,
    const std::vector<bool> *valueParams) {
    std::vector<Type *> parameters;
    parameters.reserve(decl->params().size());
    for (size_t index = 0; index < decl->params().size(); ++index) {
        const string &param = decl->params()[index];
        if (valueParams != nullptr && index < valueParams->size() && (*valueParams)[index]) {
            // A value parameter is no type variable: its name is what a use gives a value to, and
            // the right-hand side reads it where an extent is written (design principles 7.4,
            // 7.6), so it binds nothing here.
            continue;
        }
        const Reference paramRef(param);
        if (typeScope_->has(paramRef, false)) {
            diags_->of(SemanticDiag::DuplicateParameter)
                .at(ast->load()->tokenRange())
                .commit(param);
            throw BuildAbortException();
        }
        if (typeScope_->get(paramRef).has_value() ||
            module_->getImportedType(paramRef).has_value()) {
            diags_->of(SemanticDiag::TypeFunctionArguments)
                .at(ast->load()->tokenRange())
                .commit(name, "its parameter '" + param + "' already denotes a type here");
            throw BuildAbortException();
        }
        Type *variable = TypeVarType::create(param, false);
        typeScope_->insert(paramRef, variable);
        parameters.push_back(variable);
    }
    return parameters;
}

std::vector<TypeValueParam> Builder::bindTypeValueParameters(
    const AST::node_ptr_t &ast, const AST::TypeDeclLoad *decl,
    const std::vector<bool> &valueParams) {
    std::vector<TypeValueParam> valueArguments;
    std::string lastDefaultName;
    // The declaration's children after its right-hand side are its value parameters, in the order
    // it writes them; the type parameters are not among them.
    size_t nextParamNode = 1;
    for (size_t index = 0; index < decl->params().size(); ++index) {
        const string &name = decl->params()[index];
        if (!valueParams[index]) {
            // A type parameter writes no default, so a type parameter after one that does could
            // never be left out by a use (design principles 6.4).
            if (!lastDefaultName.empty()) {
                diags_->of(SemanticDiag::ParamAfterDefault)
                    .at(ast->load()->tokenRange())
                    .commit(name, lastDefaultName);
                throw BuildAbortException();
            }
            continue;
        }
        while (nextParamNode < ast->size() &&
               (ast->at(nextParamNode) == nullptr ||
                ast->at(nextParamNode)->type() != AST::LoadType::NamedPair ||
                !ast->at(nextParamNode)->loadAs<AST::NamedPairLoad>()->isConstas())) {
            ++nextParamNode;
        }
        if (nextParamNode >= ast->size()) {
            // The declaration writes a value parameter but the tree does not carry its type, and a
            // use's value is read as that type (design principles 7.4).
            diags_->of(SemanticDiag::ConstasTypeRequired)
                .at(ast->load()->tokenRange())
                .commit(name);
            throw BuildAbortException();
        }
        const AST::node_ptr_t &paramNode = ast->at(nextParamNode++);
        const auto paramLoad             = paramNode->loadAs<AST::NamedPairLoad>();
        if (!dimNames_->insert(name).second) {
            diags_->of(SemanticDiag::DuplicateParameter).at(paramLoad->tokenRange()).commit(name);
            throw BuildAbortException();
        }
        if (paramNode->size() == 0) {
            diags_->of(SemanticDiag::ConstasTypeRequired).at(paramLoad->tokenRange()).commit(name);
            throw BuildAbortException();
        }
        // The declared type of the value: what a use's value is read as, and what says so when it
        // is not a number a type can count with (design principles 7.4).
        Type *type = visitType(paramNode->at(0));
        const auto &defaultNode =
            paramNode->size() > 1 ? paramNode->optAtAs<AST::DataLoad>(1) : nullptr;
        TypeValueParam value{name, type};
        if (defaultNode) {
            // The default is a value the declaration writes once, so it must be readable here: a
            // use that leaves the parameter out computes the type with it (design principles 6.4).
            // A default is of the type the parameter declares: a number for `int`, a bool for
            // `bool`, and a value of another kind is no default a use could take.
            const std::optional<TypeValue> folded = foldTypeValue(defaultNode);
            const bool fits =
                folded.has_value() &&
                ((folded->isBool() && type != nullptr && type->code() == TypeCode::Bool) ||
                 (folded->isInt() && type != nullptr && type->code() != TypeCode::Bool));
            if (!fits) {
                diags_->of(SemanticDiag::ConstasValueNotConstant)
                    .at(defaultNode->load()->tokenRange())
                    .commit(name, type->toString());
                throw BuildAbortException();
            }
            value.hasDefault   = true;
            value.defaultValue = *folded;
            lastDefaultName    = name;
        } else if (!lastDefaultName.empty()) {
            diags_->of(SemanticDiag::ParamAfterDefault)
                .at(paramLoad->tokenRange())
                .commit(name, lastDefaultName);
            throw BuildAbortException();
        }
        valueArguments.push_back(value);
    }
    return valueArguments;
}

Type *Builder::applyTypeDecorators(Type *type, const std::vector<AST::node_ptr_t> &decorators) {
    for (auto it = decorators.rbegin(); it != decorators.rend(); ++it) {
        const AST::node_ptr_t &head = *it;
        const bool hasArguments = head->type() == AST::LoadType::Type &&
                                  head->loadAs<AST::TypeLoad>()->typeType() == AST::TypeType::Spec;
        // The head is the annotation's type function application; the declared type is the last
        // type argument and is not written in source, so it is handed in as a resolved target.
        // Binding that target under a name no source identifier can spell lets the ordinary
        // specialization path check and apply the decorator's arguments.
        const AST::node_ptr_t &base = hasArguments ? head->at(0) : head;
        const std::string targetName =
            "$decorator_target_" + std::to_string(++decoratorTargetIndex_);
        const Reference targetRef(targetName);
        AST::node_ptr_t arguments =
            std::make_shared<AST::Node>(std::make_shared<AST::RepeatedLoad>("TypeOrData"));
        arguments->load()->setTokenRange(head->load()->tokenRange());
        arguments->load()->setOrigin(head->load()->origin());
        // The head and its written arguments are children of the declaration's AST and stay there:
        // the application read below is a temporary tree, so it takes copies of them. Attaching
        // the originals would give each of them a second parent and move it out of the declaration.
        if (hasArguments) {
            for (const AST::node_ptr_t &written : *head->at(1)) {
                *arguments << written->clone();
            }
        }
        AST::node_ptr_t target =
            std::make_shared<AST::Node>(std::make_shared<AST::RefTypeLoad>(targetRef));
        target->load()->setTokenRange(head->load()->tokenRange());
        target->load()->setOrigin(head->load()->origin());
        *arguments << target;
        AST::node_ptr_t application =
            std::make_shared<AST::Node>(std::make_shared<AST::SpecTypeLoad>());
        application->load()->setTokenRange(head->load()->tokenRange());
        application->load()->setOrigin(head->load()->origin());
        *application << base->clone() << arguments;
        scope_ptr_t<Reference, Type *> outer = typeScope_;
        pushScope();
        typeScope_->insert(targetRef, type);
        Type *decorated = nullptr;
        try {
            decorated = visitType(application);
        } catch (...) {
            typeScope_ = outer;
            throw;
        }
        typeScope_ = outer;
        if (decorated == nullptr) {
            throw BuildAbortException();
        }
        type = decorated;
    }
    return type;
}

Type *Builder::declareEnumType(
    const AST::node_ptr_t &ast, const AST::TypeDeclLoad *decl,
    const std::vector<AST::node_ptr_t> &decorators) {
    const string name                    = decl->ref().toString();
    const auto enumLoad                  = ast->loadAs<AST::EnumTypeLoad>();
    EnumDecl *declaration                = EnumDecl::create(name, decl->params(), module_.get());
    const bool generic                   = !decl->params().empty();
    scope_ptr_t<Reference, Type *> outer = typeScope_;
    if (generic) {
        pushScope();
        bindTypeParameters(decl, ast, name);
    }
    Type *result;
    if (!generic) {
        // Without parameters the declaration has one instance, which is the type itself; its
        // name denotes it from here on.
        EnumType *instance = declaration->prototype();
        typeScope_->insert(decl->ref(), instance);
        declaration->define(buildEnumVariants(ast, instance));
        // The declared name is the named type's identity while the variants are read; after the
        // decoration it denotes what the decorators return (the named type itself when they hand
        // it back unchanged, another type when they do not).
        result = applyTypeDecorators(instance, decorators);
        // The name was bound to the named type while the variants were read; the final binding
        // replaces it.
        typeScope_->erase(decl->ref(), false);
        typeScope_->insert(decl->ref(), result);
    } else {
        // The written field types are those of the instance whose arguments are the parameters
        // themselves; a use `Name<int>` replaces them (as `type Pair<T> = (T, T)` does).
        std::vector<Type *> parameters;
        parameters.reserve(decl->params().size());
        for (const string &param : decl->params()) {
            parameters.push_back(TypeVarType::create(param, false));
        }
        EnumType *body = EnumType::get(declaration, parameters);
        // The name is in scope before the variants are read, so that a field can hold an
        // instance of the enum being declared (`type Tree<T> = enum { Node { left: Tree<T> } }`).
        Type *function = TypeFunctionType::create(name, decl->params(), body);
        typeScope_->insert(decl->ref(), function);
        declaration->define(buildEnumVariants(ast, body));
        // Decoration is per instance: the body with the type parameters as type variables is
        // what each use's `Name<arguments>` replaces, so the decorator applies to every instance.
        // The name bound while the variants were read is replaced by the decorated function; the
        // fields that named the enum itself already resolved to its undecorated body.
        if (!decorators.empty()) {
            Type *decorated = TypeFunctionType::create(
                name,
                decl->params(),
                applyTypeDecorators(body, decorators));
            typeScope_->erase(decl->ref(), false);
            typeScope_->insert(decl->ref(), decorated);
            function = decorated;
        }
        result = function;
    }
    if (generic) {
        typeScope_ = outer;
    }
    return result;
}

Type *Builder::declareStructType(
    const AST::node_ptr_t &ast, const AST::TypeDeclLoad *decl,
    const std::vector<AST::node_ptr_t> &decorators) {
    const string name                    = decl->ref().toString();
    const bool generic                   = !decl->params().empty();
    StructDecl *declaration              = StructDecl::create(name, decl->params(), module_.get());
    scope_ptr_t<Reference, Type *> outer = typeScope_;
    std::vector<Type *> parameters;
    if (generic) {
        pushScope();
        parameters = bindTypeParameters(decl, ast, name);
    }
    std::vector<std::pair<std::string, Type *>> fields;
    std::unordered_set<string> fieldNames;
    // The tags written on the fields belong to the type declaration (visitTypeDecl made its
    // node the owner); a named struct type is declared here, not through visitStructType.
    const node_ptr_t fieldTagOwner = std::exchange(fieldTagOwner_, nullptr);
    // A non-generic declaration is read with its own name in scope, so a field may hold the
    // type being declared behind an array (`type Node = { children: Node[] }`, design
    // principles 7.2). The names are collected first, the instance is made from them, and the
    // field types are filled in when they have been read: the one type object is what the name
    // denotes inside the fields and after the declaration.
    StructType *instance = nullptr;
    if (!generic) {
        std::vector<std::string> names;
        names.reserve(ast->atAs<AST::RepeatedLoad>(0)->size());
        for (const auto &child : *ast->atAs<AST::RepeatedLoad>(0)) {
            const auto &namedType   = child->loadAs<AST::NamedTypeLoad>();
            const string &fieldName = namedType->getRef().ident();
            if (!fieldNames.insert(fieldName).second) {
                diags_->of(SemanticDiag::DuplicateDictKey)
                    .at(namedType->tokenRange())
                    .commit(fieldName);
                throw BuildAbortException();
            }
            names.push_back(fieldName);
        }
        instance = StructType::declare(declaration, std::span<Type *const>{}, names);
        typeScope_->insert(decl->ref(), instance);
    }
    size_t fieldIndex = 0;
    for (const auto &child : *ast->atAs<AST::RepeatedLoad>(0)) {
        const auto &namedType   = child->loadAs<AST::NamedTypeLoad>();
        const string &fieldName = namedType->getRef().ident();
        if (fieldTagOwner != nullptr) {
            tree_->addFieldTagUses(fieldTagOwner, fieldIndex, tagUsesOf(child));
        }
        ++fieldIndex;
        // The fields are read in the order written: that order is the type's, and every
        // instance keeps it (design principles 7.2).
        Type *fieldType = visitType(child->atAs<AST::TypeLoad>(0));
        if (generic && !fieldNames.insert(fieldName).second) {
            diags_->of(SemanticDiag::DuplicateDictKey)
                .at(namedType->tokenRange())
                .commit(fieldName);
            throw BuildAbortException();
        }
        fields.emplace_back(fieldName, fieldType);
    }
    declaration->define(std::move(fields));
    Type *result;
    if (!generic) {
        // Without parameters the declaration has one instance, which is the type itself; its
        // name denotes it from here on (it was already in scope while the fields were read).
        instance->completeFields(declaration->fields());
        // The declared name denotes the named type while the fields are read; after the
        // decoration it denotes what the decorators return (the named type itself when they hand
        // it back unchanged, another type when they do not).
        result = applyTypeDecorators(instance, decorators);
        // The name was bound to the named type while the fields were read; the final binding
        // replaces it.
        typeScope_->erase(decl->ref(), false);
        typeScope_->insert(decl->ref(), result);
    } else {
        // The written field types are those of the instance whose arguments are the parameters
        // themselves; a use `Name<int>` replaces them (as `type Pair<T> = (T, T)` does).
        StructType *body = StructType::get(declaration, parameters);
        // Decoration is per instance: the body with the type parameters as type variables is
        // what each use's `Name<arguments>` replaces, so the decorator applies to every instance.
        Type *function =
            TypeFunctionType::create(name, decl->params(), applyTypeDecorators(body, decorators));
        typeScope_->insert(decl->ref(), function);
        result     = function;
        typeScope_ = outer;
    }
    return result;
}

std::vector<EnumVariant>
Builder::buildEnumVariants(const AST::node_ptr_t &ast, const EnumType *instance) {
    const auto enumLoad = ast->loadAs<AST::EnumTypeLoad>();
    GUARD(
        enumLoad->variants().size() == ast->size(),
        "Every variant of an enum has one node with its field types");
    std::vector<EnumVariant> variants;
    variants.reserve(enumLoad->variants().size());
    std::unordered_set<string> variantNames;
    for (size_t i = 0; i < enumLoad->variants().size(); ++i) {
        const AST::EnumVariantDecl &written = enumLoad->variants()[i];
        EnumVariant variant;
        variant.name  = written.name;
        variant.shape = written.shape == AST::EnumVariantShape::Tuple    ? VariantShape::Tuple
                        : written.shape == AST::EnumVariantShape::Struct ? VariantShape::Struct
                                                                         : VariantShape::Unit;
        const auto fieldTypes = ast->atAs<AST::RepeatedLoad>(i);
        if (!variantNames.insert(variant.name).second) {
            diags_->of(SemanticDiag::DuplicateEnumVariant)
                .at(fieldTypes->load()->tokenRange())
                .commit(variant.name, instance->decl()->name());
            throw BuildAbortException();
        }
        variant.fieldNames = written.fieldNames;
        std::unordered_set<string> fieldNames;
        for (const auto &field : *fieldTypes) {
            variant.fieldTypes.push_back(visitType(field));
            // Where the field's type is written: a field that cannot be a key is reported
            // there (a map key of enum type, design principles 14.5).
            variant.fieldOrigins.push_back(field->load()->origin());
        }
        if (variant.shape == VariantShape::Struct) {
            for (const string &fieldName : variant.fieldNames) {
                if (!fieldNames.insert(fieldName).second) {
                    diags_->of(SemanticDiag::DuplicateEnumField)
                        .at(fieldTypes->load()->tokenRange())
                        .commit(fieldName, variant.name, instance->decl()->name());
                    throw BuildAbortException();
                }
            }
        }
        variants.push_back(std::move(variant));
    }
    return variants;
}

/*
UsingNamespace(Ref ref) ;
*/
node_ptr_t Builder::visitUsingNamespaceDecl(const AST::node_ptr_t &ast) {
    ENTER("UsingNamespaceDecl");
    GUARD(ast->type() == AST::LoadType::Stmt, "Expected StmtLoad type for UsingNamespace");
    const auto &load = ast->loadAs<AST::UsingNamespaceLoad>();
    // It applies to the block it is written in (visitStmtBlock, visitModule), and what it
    // names is found where a name is used (design principles 14.2); here it is only checked.
    if (!usableNamespace(load->ref())) {
        diags_->of(SemanticDiag::UnresolvedReference)
            .at(ast->load()->tokenRange())
            .commit(load->ref().toString());
        throw BuildAbortException();
    }
    LEAVE("UsingNamespaceDecl");
    return makeExec();
}

} // namespace camel::compile::gct