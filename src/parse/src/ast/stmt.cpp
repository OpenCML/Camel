// Copyright (c) the OpenCML Organization
// SPDX-License-Identifier: MIT

#include "camel/parse/ast/stmt.h"
#include "camel/core/operator_semantics.h"
#include "camel/utils/str.h"

#include <algorithm>

namespace camel::parse::ast {

namespace {

/// The modifiers a resource declaration writes, each preceded by a space, in the table's order.
/// One function for both printers: the dump (`toString`) and the regenerated source (`geneCode`)
/// read the same bits through it, so the two orders cannot drift apart again.
void appendModifiers(std::string &out, const ResourceDeclLoad &decl) {
    for (size_t i = 0; i < kResourceModifierCount; ++i) {
        if (decl.hasModifier(i)) {
            out += " ";
            out.append(kResourceModifierWords[i]);
        }
    }
}

} // namespace

const std::string StmtLoad::geneCode() const { return ""; }

const std::string ImportLoad::toString() const {
    if (path_.empty()) {
        return std::string("ImportDecl: null");
    }
    std::string result = "ImportDecl: ";
    if (!refs_.empty()) {
        result += "{ ";
        for (size_t i = 0; i < refs_.size(); ++i) {
            result += (i ? ", " : "") + refs_[i].toString();
            if (!locals_.empty() && !(locals_[i] == refs_[i])) {
                result += " as " + locals_[i].toString();
            }
        }
        result += " }";
    } else {
        result += "*";
    }
    if (!as_.ident().empty()) {
        result += " as " + as_.toString();
    }
    result += " from " + path_;
    return result;
}

const std::string ExportLoad::toString() const {
    if (refs_.empty()) {
        return std::string("ExportDecl: null");
    }
    std::string result = "ExportDecl: " + strutil::join(refs_, ", ", [](const Reference &ref) {
                             return ref.toString();
                         });
    return result;
}

std::string StmtLoad::docSuffix() const {
    if (doc_.empty()) {
        return "";
    }
    const size_t eol   = doc_.find('\n');
    const size_t more  = static_cast<size_t>(std::count(doc_.begin(), doc_.end(), '\n'));
    std::string suffix = " /// " + doc_.substr(0, eol);
    if (more > 0) {
        suffix += " (+" + std::to_string(more) + (more == 1 ? " line)" : " lines)");
    }
    return suffix;
}

const std::string DataDeclLoad::toString() const {
    std::string result = isVar_ ? "DataDecl: var " : "DataDecl: ";
    if (refs_.size() == 1) {
        result += refs_[0].toString();
    } else {
        // Several names in one declaration: `let a, b = 1, 2` and the parenthesized carrier
        // `let (a, b) = t`, which the tree writes the same way.
        std::string refs =
            strutil::join(refs_, ", ", [](const Reference &ref) { return ref.toString(); });
        result += "(" + refs + ")";
    }
    return result + docSuffix();
}

const std::string TypeDeclLoad::toString() const {
    std::string result = "TypeDecl: ";
    result += ref_.toString();
    if (!params_.empty()) {
        result += "<";
        for (size_t i = 0; i < params_.size(); ++i) {
            result += (i > 0 ? ", " : "") + params_[i];
        }
        result += ">";
    }
    return result + docSuffix();
}

const std::string ResourceDeclLoad::toString() const {
    std::string result = "ResourceDecl: " + ref_.toString();
    if (isGroup()) {
        result += " = [";
        for (size_t i = 0; i < members_.size(); ++i) {
            result += (i > 0 ? ", " : "") + members_[i].toString();
        }
        result += "]";
    } else {
        // The words in the table's order, which is the order the declaration's record keeps them
        // in: a dump of two statements that say the same thing reads the same, and no word is
        // spelled here.
        appendModifiers(result, *this);
    }
    return result + docSuffix();
}

const std::string ResourceDeclLoad::geneCode() const {
    std::string result = "resource " + ref_.toString();
    if (isGroup()) {
        result += " = [";
        for (size_t i = 0; i < members_.size(); ++i) {
            result += (i > 0 ? ", " : "") + members_[i].toString();
        }
        return result + "]";
    }
    appendModifiers(result, *this);
    return result;
}

const std::string ExitStmtLoad::toString() const {
    switch (type_) {
    case ExitType::Yield:
        return "ExitStmt: yield";
    case ExitType::Return:
        return "ExitStmt: return";
    default:
        throw std::runtime_error("Unknown ExitType");
    }
}

const std::string DataDeclLoad::geneCode() const {
    std::string result = isVar_ ? "var " : "let ";

    if (refs_.size() == 1) {
        result += refs_[0].toString();
    } else {
        std::string refs =
            strutil::join(refs_, ", ", [](const Reference &ref) { return ref.toString(); });
        result += "(" + refs + ")";
    }
    return result;
}

const std::string FuncDeclLoad::geneCode() const {
    return "func " + (operatorSymbol_.empty() ? ref_.toString() : "operator " + operatorSymbol_);
}

const std::string TypeDeclLoad::geneCode() const {
    std::string result = "type ";
    result += ref_.toString();
    if (!params_.empty()) {
        result += "<";
        for (size_t i = 0; i < params_.size(); ++i) {
            result += (i > 0 ? ", " : "") + params_[i];
        }
        result += ">";
    }
    return result;
}

const std::string TagDeclLoad::toString() const {
    std::string result = "TagDecl: " + ref_.toString();
    if (!typeParams_.empty()) {
        result += "::<";
        for (size_t i = 0; i < typeParams_.size(); ++i) {
            result += (i > 0 ? ", " : "") + typeParams_[i];
        }
        result += ">";
    }
    if (!params_.empty()) {
        result += "(";
        for (size_t i = 0; i < params_.size(); ++i) {
            result += (i > 0 ? ", " : "") + params_[i].name + ": " + params_[i].type;
        }
        result += ")";
    }
    if (isGroup()) {
        result += " = [";
        for (size_t i = 0; i < aliases_.size(); ++i) {
            result += (i > 0 ? ", " : "") + aliases_[i].toString();
        }
        result += "]";
    } else {
        result += " on ";
        bool first = true;
        for (const auto &[position, name] :
             {std::pair{TagPosition::Func, "func"},
              std::pair{TagPosition::Type, "type"},
              std::pair{TagPosition::Field, "field"},
              std::pair{TagPosition::Nodes, "nodes"},
              std::pair{TagPosition::Param, "param"}}) {
            if (!allows(position)) {
                continue;
            }
            result += (first ? "" : ", ") + std::string(name);
            first = false;
        }
        if (!readBy_.empty()) {
            result += " read_by ";
            for (size_t i = 0; i < readBy_.size(); ++i) {
                result += (i > 0 ? ", " : "") + readBy_[i].toString();
            }
        }
        if (!when_.empty()) {
            result += " when " + when_;
        }
    }
    return result + docSuffix();
}

const std::string TagDeclLoad::geneCode() const {
    std::string result = "tag " + ref_.toString();
    if (!typeParams_.empty()) {
        result += "::<";
        for (size_t i = 0; i < typeParams_.size(); ++i) {
            result += (i > 0 ? ", " : "") + typeParams_[i];
        }
        result += ">";
    }
    if (!params_.empty()) {
        result += "(";
        for (size_t i = 0; i < params_.size(); ++i) {
            result += (i > 0 ? ", " : "") + params_[i].name + ": " + params_[i].type;
        }
        result += ")";
    }
    if (isGroup()) {
        result += " = [";
        for (size_t i = 0; i < aliases_.size(); ++i) {
            result += (i > 0 ? ", " : "") + aliases_[i].toString();
        }
        return result + "]";
    }
    result += " on ";
    bool first = true;
    for (const auto &[position, name] :
         {std::pair{TagPosition::Func, "func"},
          std::pair{TagPosition::Type, "type"},
          std::pair{TagPosition::Field, "field"},
          std::pair{TagPosition::Nodes, "nodes"},
          std::pair{TagPosition::Param, "param"}}) {
        if (!allows(position)) {
            continue;
        }
        result += (first ? "" : ", ") + std::string(name);
        first = false;
    }
    if (!readBy_.empty()) {
        result += " read_by ";
        for (size_t i = 0; i < readBy_.size(); ++i) {
            result += (i > 0 ? ", " : "") + readBy_[i].toString();
        }
    }
    if (!when_.empty()) {
        result += " when " + when_;
    }
    return result;
}

const std::string UsingNamespaceLoad::geneCode() const {
    return "using namespace " + ref_.toString();
}

const std::string ExitStmtLoad::geneCode() const {
    switch (type_) {
    case ExitType::Yield:
        return "yield";
    case ExitType::Return:
        return "return";
    default:
        return "exit";
    }
}
const std::string StmtBlockLoad::toString() const {
    return std::string("StmtBlock: ") + (synced_ ? "sync" : atomic_ ? "atomic" : "");
}

const std::string StmtBlockLoad::geneCode() const {
    std::string result = "block";
    if (synced_) {
        result += " sync";
    }
    if (atomic_) {
        result += " atomic";
    }
    return result;
}

} // namespace camel::parse::ast
