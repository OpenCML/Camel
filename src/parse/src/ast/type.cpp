// Copyright (c) the OpenCML Organization
// SPDX-License-Identifier: MIT

#include "camel/parse/ast/type.h"
#include "camel/parse/resource_clause.h"
#include "camel/utils/str.h"

namespace camel::parse::ast {

namespace {

/// One `[extent, ...]` as it is written: `[]` for the unknown dimension, `?` for an unknown
/// extent next to others, `...name` for a pack (design principles 7.4).
std::string dimGroupCode(const DimGroup &group) {
    if (group.empty()) {
        return "[]";
    }
    std::string result = "[";
    bool first         = true;
    for (const node_ptr_t &extent : group.extents) {
        if (!first) {
            result += ", ";
        }
        first = false;
        result += extent ? extent->load()->geneCode() : "?";
    }
    if (group.pack != DimPack::None) {
        if (!first) {
            result += ", ";
        }
        result += group.pack == DimPack::Named ? "..." + group.packName : "...";
    }
    return result + "]";
}

} // namespace

std::string to_string(TypeType type) {
    switch (type) {
    case TypeType::Null:
        return "Null";
    case TypeType::Stream:
        return "Stream";
    case TypeType::Expr:
        return "Expr";
    case TypeType::Array:
        return "List";
    case TypeType::ArrayDim:
        return "ArrayDim";
    case TypeType::Struct:
        return "Struct";
    case TypeType::Tuple:
        return "Tuple";
    case TypeType::Func:
        return "Func";
    case TypeType::Spec:
        return "Spec";
    case TypeType::Infer:
        return "Infer";
    case TypeType::Ref:
        return "Ref";
    case TypeType::Match:
        return "Match";
    case TypeType::StaticError:
        return "StaticError";
    default:
        ASSERT(false, "Unknown TypeType");
        return "Unknown";
    }
}

std::string to_string(TypeOp op) {
    if (op == TypeOp::TypeOf) {
        return "typeof";
    }
    if (op == TypeOp::Pack) {
        return "...";
    }
    ASSERT(false, "Unknown TypeOp");
    return "Unknown";
}

const std::string ResourceClauseLoad::toString() const {
    std::string result = "ResourceClause: ";
    if (spelling_) {
        result += "spelling";
        if (pure_ || only_ || panic_ || !uses_.empty()) {
            result += " ";
        }
    }
    if (pure_) {
        result += "pure";
        if (panic_) {
            result += " panic";
        }
        return result;
    }
    if (only_) {
        result += "only [";
        for (size_t i = 0; i < onlySelectors_.size(); ++i) {
            const auto &selector = onlySelectors_[i];
            result += (i > 0 ? ", " : "");
            result += selector.writable ? "var " : "";
            switch (selector.kind) {
            case OnlySelector::Kind::Star:
                result += "*";
                break;
            case OnlySelector::Kind::Handle:
                result += "handle";
                break;
            case OnlySelector::Kind::Name:
                result += selector.resource.toString();
                break;
            }
        }
        result += "]";
        if (panic_) {
            result += " panic";
        }
        return result;
    }
    if (uses_.size() > 1) {
        result += "[";
    }
    for (size_t i = 0; i < uses_.size(); ++i) {
        result += (i > 0 ? ", " : "") + std::string(uses_[i].write ? "var " : "") +
                  (uses_[i].star ? std::string("*") : uses_[i].resource.toString());
    }
    if (uses_.size() > 1) {
        result += "]";
    }
    // `panic` is written last, after the resources it is declared beside (3.9): `uses fs panic`
    // reads as the clause it is, and a clause that writes only `panic` is that word alone.
    if (panic_) {
        result += (spelling_ || only_ || !uses_.empty() ? " " : "") + std::string("panic");
    }
    return result;
}

const std::string ResourceClauseLoad::geneCode() const {
    // The clause's canonical text: the reading spells the resources, and the two words that are not
    // resources -- `spelling` first, `panic` last, after what they are declared beside -- are the
    // reading's own flags rather than part of the resource set.
    const ClauseReading reading = readResourceClause(this, {});
    const std::string spelled   = spellResourceClause(reading.clause, {});
    std::string result;
    if (reading.spelling) {
        result = "spelling";
        if (!spelled.empty() || reading.panic) {
            result += " ";
        }
    }
    result += spelled;
    if (reading.panic) {
        if (!result.empty()) {
            result += " ";
        }
        result += "panic";
    }
    return result;
}

const std::string FuncTypeLoad::toString() const {
    std::string result = "FuncType:";
    if (!modifiers_.empty()) {
        result += " " + std::string(modifiers_);
    }
    if (!uri_.empty()) {
        result += " [" + uri_ + "]";
    }
    for (const BodyVarDeclWritten &formal : bodyFormals_) {
        result += " body " + formal.name + "(";
        for (size_t i = 0; i < formal.entries.size(); ++i) {
            if (i != 0) {
                result += ", ";
            }
            result += formal.entries[i];
        }
        result += ")";
    }
    return result;
}

const std::string NullableTypeLoad::geneCode() const { return fallible_ ? "!" : "?"; }

const std::string StreamTypeLoad::geneCode() const { return ".."; }

const std::string TypeExprLoad::geneCode() const { return to_string(op_); }

const std::string SpecTypeLoad::geneCode() const { return "<>"; }

const std::string ArrayTypeLoad::geneCode() const {
    std::string result = "";
    for (const DimGroup &group : dims_) {
        result += dimGroupCode(group);
    }
    return result;
}

const std::string ArrayDimLoad::geneCode() const { return dimGroupCode(dim_); }

const std::string StructTypeLoad::geneCode() const { return "{}"; }

const std::string EnumTypeLoad::geneCode() const {
    std::string result = "enum {";
    for (size_t i = 0; i < variants_.size(); ++i) {
        if (i > 0) {
            result += ",";
        }
        result += variants_[i].name;
    }
    return result + "}";
}

const std::string TupleTypeLoad::geneCode() const { return "()"; }

const std::string FuncTypeLoad::geneCode() const {
    std::string result = "";
    if (!modifiers_.empty()) {
        result += std::string(modifiers_) + " ";
    }
    if (!typeParams_.empty()) {
        result += "::<";
        for (size_t i = 0; i < typeParams_.size(); ++i) {
            result += (i > 0 ? ", " : "") + typeParams_[i].toString();
        }
        result += "> ";
    }
    return result;
}

const std::string InferTypeLoad::geneCode() const { return ref_.toString(); }

const std::string RefTypeLoad::toString() const {
    return anonymous_ ? std::string("RefType: anonymous") : "RefType: " + ref_.toString();
}

const std::string RefTypeLoad::geneCode() const {
    if (anonymous_) {
        return "&";
    }
    return ref_.toString();
}

} // namespace camel::parse::ast
