// Copyright (c) the OpenCML Organization
// SPDX-License-Identifier: MIT

#pragma once

#include <array>
#include <cstddef>
#include <vector>

#include "camel/core/operator_semantics.h"

#include "base.h"
#include "resource_modifiers.h"

namespace camel::parse::ast {

// `Name` was the retired `use` declaration (design principles 14.2); the value is kept so that
// the numbering of the others does not change.
enum class StmtType { Name, Data, Type, Func, Expr, Exit, Block, UsingNamespace, Tag, Resource };

/// Which part of a rule declaration a function is: the syntax tree writes the three parts as
/// functions, and the rule's own binding function is a fourth declaration. A function the user
/// writes is not a rule side even when its name ends the way a side's name does.
enum class RuleSide : uint8_t { None, Left, Right, Condition };

/// Where a tag may be written (design principles 9.2). The bits are those of
/// camel::core::tag::Position: the AST builder converts them with a cast.
enum class TagPosition : uint8_t {
    None  = 0,
    Func  = 1u << 0,
    Type  = 1u << 1,
    Field = 1u << 2,
    Nodes = 1u << 3,
    Param = 1u << 4,
};

enum class ExitType { Return };

class StmtLoad : public Load {
  public:
    StmtLoad(StmtType type_) : Load(LoadType::Stmt), StmtType_(type_) {}

    StmtType stmtType() const { return StmtType_; }
    const std::string geneCode() const override;

    /// The documentation of a declaration: the text of the `///` lines right above it, without
    /// the markers; empty if there is none.
    const std::string &doc() const { return doc_; }
    void setDoc(std::string doc) { doc_ = std::move(doc); }

    /// For a declaration written in namespace blocks: the `using namespace` written in those
    /// blocks (design principles 14.2: a `using` applies to the block it is written in; the
    /// blocks are flattened into the module's declarations, so each declaration carries them).
    const std::vector<Reference> &scopeUsings() const { return scopeUsings_; }
    void addScopeUsings(const std::vector<Reference> &usings) {
        scopeUsings_.insert(scopeUsings_.end(), usings.begin(), usings.end());
    }

    /// For a declaration written in namespace blocks: the namespaces of the blocks it is written
    /// in, outermost first. A declaration's name is qualified by them except an operator's, whose
    /// name is the operator's (design principles 6.3) and which is lowered in its block; it is
    /// the same scope the declaration's names are looked up in. Empty for a declaration written
    /// at the module's top level.
    const std::vector<std::string> &declaredIn() const { return declaredIn_; }
    void setDeclaredIn(std::vector<std::string> path) { declaredIn_ = std::move(path); }

  protected:
    /// ` /// first line (+n lines)` for the dump of a documented declaration, else nothing.
    std::string docSuffix() const;

  private:
    StmtType StmtType_;
    std::string doc_;
    std::vector<Reference> scopeUsings_;
    std::vector<std::string> declaredIn_;
};

class DataDeclLoad : public StmtLoad {
  public:
    DataDeclLoad(bool isVar, const std::vector<Reference> &refs)
        : StmtLoad(StmtType::Data), isVar_(isVar), refs_(refs) {}
    const std::string toString() const override;

    bool isVar() const { return isVar_; }
    const std::vector<Reference> &refs() const { return refs_; }
    const std::string geneCode() const override;

  private:
    bool isVar_;
    std::vector<Reference> refs_;
};

class FuncDeclLoad : public StmtLoad {
  public:
    FuncDeclLoad(Reference ref) : StmtLoad(StmtType::Func), ref_(ref) {}

    const Reference &ref() const { return ref_; }

    /// An operator overload, `func operator +(...)` (design principles 6.3): the symbol as
    /// written (`+`, `[]`); empty for an ordinary function. ref() is then the reserved name of
    /// the operator's function (`__add__`), or `operator <symbol>` when the symbol cannot be
    /// overloaded with that many parameters, which the GCT builder reports.
    const std::string &operatorSymbol() const { return operatorSymbol_; }
    void setOperatorSymbol(std::string symbol) { operatorSymbol_ = std::move(symbol); }

    /// The function the compiler writes for a rule that declares `with` parameters: the rule's
    /// own parameters, and a call of it (`name<value>`) is what gives the `Rule` (design
    /// principles 7.5). A program never writes one; the rule declaration does.
    bool ruleBinding() const { return ruleBinding_; }
    void setRuleBinding() { ruleBinding_ = true; }

    /// Which part of a rule this declaration is, when the rule declaration made it. A function
    /// written by the program is `None` whatever its name.
    RuleSide ruleSide() const { return ruleSide_; }
    void setRuleSide(RuleSide side) { ruleSide_ = side; }

    /// The implementation a `native` declaration names, `from 'module:name'` after its signature
    /// (design principles 9.4): the operator of a C++ module, which is what the declaration means
    /// when it has no Camel body. Empty when the declaration names none: a declaration with a
    /// body, or one written `native` and refused for the missing clause.
    const std::string &nativeFrom() const { return nativeFrom_; }
    void setNativeFrom(std::string uri) { nativeFrom_ = std::move(uri); }

    const std::string toString() const override {
        return "FuncDecl: " + ref_.toString() +
               (operatorSymbol_.empty() ? std::string() : " (operator " + operatorSymbol_ + ")") +
               docSuffix();
    }
    const std::string geneCode() const override;

  private:
    Reference ref_;
    std::string operatorSymbol_;
    bool ruleBinding_ = false;
    RuleSide ruleSide_ = RuleSide::None;
    std::string nativeFrom_;
};

class TypeDeclLoad : public StmtLoad {
  public:
    TypeDeclLoad(Reference ref) : StmtLoad(StmtType::Type), ref_(ref) {}

    const Reference &ref() const { return ref_; }
    /// The parameters of a type function, `T` and `U` in `type Pair<T, U> = ...`; empty for
    /// an ordinary type declaration.
    const std::vector<std::string> &params() const { return params_; }
    void setParams(std::vector<std::string> params) { params_ = std::move(params); }
    /// Whether the declaration writes `&` after its name: `type X& = T`, `type X&`, or
    /// `type X& of P`. The name is then a reference type of its own, used bare (`X`).
    bool reference() const { return reference_; }
    void setReference(bool reference) { reference_ = reference; }
    /// Whether the right-hand side names the owner of a derived reference (`type X& of P`).
    bool derived() const { return derived_; }
    void setDerived(bool derived) { derived_ = derived; }

    const std::string toString() const override;
    const std::string geneCode() const override;

  private:
    Reference ref_;
    std::vector<std::string> params_;
    bool reference_ = false;
    bool derived_   = false;
};

/// A resource declaration (docs/design/evaluation/resources.cn.md 4, design principles 3.3, 11.3):
///
///   resource fs
///   resource io = [console, fs]
///   resource net unordered
///   resource graph readonly
///   resource cell unordered idempotent
///
/// A single resource names ambient state that no value carries; the list form makes the name a
/// group of the resources and groups it lists, expanded where it is used. The words after the name
/// are the modifiers of the resource (design principles 3.3): the table `kResourceModifierWords`
/// (`resource_modifiers.h`) is the list of them, written in any order and combined freely; whether
/// a combination is possible is the semantic layer's question, not this one (`sem::conflictOf`).
class ResourceDeclLoad : public StmtLoad {
  public:
    ResourceDeclLoad(Reference ref) : StmtLoad(StmtType::Resource), ref_(ref) {}

    const Reference &ref() const { return ref_; }

    /// Whether the modifier at `index` -- a position in `kResourceModifierWords` -- is written.
    bool hasModifier(size_t index) const {
        return index < modifiers_.size() && modifiers_[index];
    }
    void setModifier(size_t index, bool written) {
        if (index < modifiers_.size()) {
            modifiers_[index] = written;
        }
    }
    /// Where the modifier word at `index` stands, so a refusal can point at the word itself.
    camel::core::error::CharRange modifierRange(size_t index) const {
        return index < modifierRanges_.size() ? modifierRanges_[index]
                                              : camel::core::error::CharRange{};
    }
    void setModifierRange(size_t index, camel::core::error::CharRange range) {
        if (index < modifierRanges_.size()) {
            modifierRanges_[index] = range;
        }
    }

    void addMember(Reference member) { members_.push_back(std::move(member)); }
    const std::vector<Reference> &members() const { return members_; }
    /// A group (`resource io = [console, fs]`): every use of it stands for its members.
    bool isGroup() const { return group_; }
    void setGroup(bool group) { group_ = group; }

    const std::string toString() const override;
    const std::string geneCode() const override;

  private:
    Reference ref_;
    std::array<bool, kResourceModifierCount> modifiers_{};
    std::array<camel::core::error::CharRange, kResourceModifierCount> modifierRanges_{};
    bool group_ = false;
    std::vector<Reference> members_;
};

class UsingNamespaceLoad : public StmtLoad {
  public:
    UsingNamespaceLoad(Reference ref) : StmtLoad(StmtType::UsingNamespace), ref_(ref) {}

    const Reference &ref() const { return ref_; }
    const std::string toString() const override { return "UsingNamespace: " + ref_.toString(); }
    const std::string geneCode() const override;

  private:
    Reference ref_;
};

class ExprStmtLoad : public StmtLoad {
  public:
    ExprStmtLoad() : StmtLoad(StmtType::Expr) {}
    const std::string toString() const override { return "ExprStmt"; }
};

class ExitStmtLoad : public StmtLoad {
  public:
    ExitStmtLoad(ExitType type) : StmtLoad(StmtType::Exit), type_(type) {}
    ExitType exitType() const { return type_; }
    const std::string toString() const override;
    const std::string geneCode() const override;

  private:
    ExitType type_;
};

class StmtBlockLoad : public StmtLoad {
  public:
    StmtBlockLoad(bool sync = false) : StmtLoad(StmtType::Block), synced_(sync) {}

    void sync() { synced_ = true; }
    bool synced() const { return synced_; }

    /// An `atomic` block (docs/design/evaluation/concurrency.cn.md 4). Its list of resources, when it wrote one,
    /// is the child "AtomicLock" below.
    void setAtomic() { atomic_ = true; }
    bool atomic() const { return atomic_; }

    // The children of a block, in this order (each only when it is there):
    //   [0] RepeatedLoad("Stmt")          the statements (always)
    //   [1] RepeatedLoad("FuncAnno")      the decorators after the statements' child, in the
    //                                    order written (`@d { ... }`, docs/reference/tags.cn.md 1)
    //   [2] RepeatedLoad("TagUse")        the tag uses written `#tag` before the block
    //       RepeatedLoad("AtomicLock")    the list written after `atomic`: data expressions, each
    //                                    a resource the block locks (only when a list was written)
    // The GCT builder finds them by their nodeName, not by their index.

    const std::string toString() const override;
    const std::string geneCode() const override;

  private:
    bool synced_ = false;
    bool atomic_ = false;
};

/// One `#` form (design principles 9.2): `#name`, `#name(args)`, and each member of
/// `#[a, b(v)]`. Its arguments, when it has any, are one RepeatedLoad("Data") child of data
/// expressions (compile-time values). The tag is resolved where it is written, when the tree is
/// built: a tag written at a position it does not list, or with the wrong number of arguments,
/// is reported at the tag.
class TagUseLoad : public Load {
  public:
    TagUseLoad(Reference name) : Load(LoadType::TagUse), name_(std::move(name)) {}

    const Reference &name() const { return name_; }
    /// The namespace-tag scope this use was inherited from; 0 for a use written on its own
    /// declaration.
    uint32_t scope() const { return scope_; }
    void setScope(uint32_t scope) { scope_ = scope; }
    const std::string toString() const override { return "TagUse: " + name_.toString(); }
    const std::string geneCode() const override { return ""; }

  private:
    Reference name_;
    uint32_t scope_ = 0;
};

/// A tag declaration (design principles 9.2):
///
///   tag width(w: int) on field
///   export tag vjp::<F>(rule: F) on func when is_function::<F>()
///   tag finite_math = [no_nans, no_infs]
///
/// The parameters are the tag's own, in parentheses, a name and a type as written: the number
/// of a use's arguments is checked against them, and a type the tag cannot carry is reported
/// where the tag is written. The type parameters (`::<F>`) and the condition (`when`) are the
/// ones a function, a rule and a pass declare, and the reader of the tag is what checks that an
/// argument's signature fits.
class TagDeclLoad : public StmtLoad {
  public:
    TagDeclLoad(Reference ref) : StmtLoad(StmtType::Tag), ref_(ref) {}

    const Reference &ref() const { return ref_; }

    struct Param {
        std::string name;
        /// The type as written, for the report; empty when the parser recovered.
        std::string type;
        /// The type as written, as a syntax node the compiler resolves: the type its declaration
        /// names is read from here, not from the text. Null when the parser recovered.
        node_ptr_t typeNode = nullptr;
    };
    void addParam(Param param) { params_.push_back(std::move(param)); }
    const std::vector<Param> &params() const { return params_; }

    /// The type parameters (`::<F>`), as written. A parameter declared with one of these names
    /// is a function when the condition says so.
    void addTypeParam(std::string name) { typeParams_.push_back(std::move(name)); }
    const std::vector<std::string> &typeParams() const { return typeParams_; }

    /// The applicability condition (`when is_function::<F>()`) as written; empty when the
    /// declaration carries none.
    void setWhen(std::string text) { when_ = std::move(text); }
    const std::string &when() const { return when_; }
    /// The condition as an expression, kept beside its source text the way a function
    /// declaration keeps its own: the compiler reads the condition's structure to decide which
    /// type parameters a function argument must satisfy.
    void setWhenExpr(const node_ptr_t &when) { whenExpr_ = when; }
    const node_ptr_t &whenExpr() const { return whenExpr_; }

    void addPosition(TagPosition position) {
        on_ = static_cast<uint8_t>(on_) | static_cast<uint8_t>(position);
    }
    uint8_t on() const { return on_; }
    bool allows(TagPosition position) const {
        return (on_ & static_cast<uint8_t>(position)) != 0;
    }

    /// The tags of an alias group (`tag finite_math = [no_nans, no_infs]`); empty for an
    /// ordinary tag.
    void addAlias(Reference alias) { aliases_.push_back(std::move(alias)); }
    const std::vector<Reference> &aliases() const { return aliases_; }
    bool isGroup() const { return !aliases_.empty(); }


    const std::string toString() const override;
    const std::string geneCode() const override;

  private:
    Reference ref_;
    std::vector<Param> params_;
    std::vector<std::string> typeParams_;
    std::string when_;
    node_ptr_t whenExpr_ = nullptr;
    uint8_t on_ = 0;
    std::vector<Reference> aliases_;
};

} // namespace camel::parse::ast

