// Copyright (c) the OpenCML Organization
// SPDX-License-Identifier: MIT

/*
 * The non-template declaration facts of a unit: what an importer reads of the unit's top-level
 * declarations, taken from the unit's name table and exports after the name phase. The facts are
 * the canonical lines `unit_declarations.h` defines and carry only what the export list names; a
 * declaration an importer could need that the facts do not carry leaves the flag clear and the
 * unit is declared from its source.
 */

#include "builder.h"

#include "camel/core/type/stable.h"

namespace camel::compile::gir {

namespace {

std::string hexOfBytes(std::string_view bytes) {
    static constexpr char digits[] = "0123456789abcdef";
    std::string out;
    out.resize(bytes.size() * 2);
    for (std::size_t i = 0; i < bytes.size(); ++i) {
        out[2 * i]     = digits[static_cast<unsigned char>(bytes[i]) >> 4];
        out[2 * i + 1] = digits[static_cast<unsigned char>(bytes[i]) & 0x0f];
    }
    return out;
}

const char *nameKindWord(camel::compile::NameKind kind) {
    using camel::compile::NameKind;
    switch (kind) {
    case NameKind::Value:
        return "value";
    case NameKind::Function:
        return "function";
    case NameKind::Generic:
        return "generic";
    case NameKind::Operator:
        return "operator";
    case NameKind::Decorated:
        return "decorated";
    case NameKind::OverloadSet:
        return "overload-set";
    case NameKind::Type:
        return "type";
    case NameKind::TypeFunction:
        return "type-function";
    case NameKind::Namespace:
        return "namespace";
    case NameKind::Unknown:
        break;
    }
    return "unknown";
}

const char *exportFormWord(camel::compile::name::ExportForm form) {
    using camel::compile::name::ExportForm;
    switch (form) {
    case ExportForm::None:
        return "none";
    case ExportForm::Pass:
        return "pass";
    case ExportForm::Decorated:
        return "decorated";
    case ExportForm::Functions:
        return "functions";
    case ExportForm::Generic:
        return "generic";
    case ExportForm::Value:
        return "value";
    case ExportForm::Tag:
        return "tag";
    case ExportForm::Type:
        return "type";
    case ExportForm::NativeOnly:
        return "native-only";
    case ExportForm::Resource:
        return "resource";
    case ExportForm::OperatorOverloads:
        return "operator-overloads";
    case ExportForm::Skip:
        return "skip";
    case ExportForm::Unresolved:
        return "unresolved";
    }
    return "none";
}

} // namespace

camel::compile::cache::UnitDeclarations
Builder::declarationInterfaceFacts(const ModuleUnit &unit) const {
    camel::compile::cache::UnitDeclarations facts;
    if (unit.module == nullptr) {
        return facts;
    }
    const camel::compile::name::ModuleNames *names = nameTableFor(*unit.module);
    if (names == nullptr) {
        return facts;
    }
    bool declarable = true;
    for (const auto &held : names->declarations) {
        const camel::compile::name::Declaration *declaration = held.get();
        if (declaration == nullptr) {
            continue;
        }
        const bool exported = names->isExported(declaration->name);
        if (!exported) {
            // An unexported declaration an importer does not reach is no part of the interface:
            // its body, and the name a cached body calls, are the unit's own. A plain function is
            // carried by its body; anything else an importer or the unit's own types could need
            // keeps the unit on the source path until a later cut carries it.
            const bool plainFunction =
                declaration->kind == camel::compile::NameKind::Function &&
                declaration->signature != nullptr && declaration->when == nullptr &&
                declaration->defaults == nullptr && !declaration->pass &&
                !declaration->operatorGroup && !names->hasGenerics(declaration->name) &&
                !names->hasDecorated(declaration->name);
            if (!plainFunction) {
                declarable = false;
            }
            continue;
        }
        const bool hasDefaults =
            declaration->defaults != nullptr && !declaration->defaults->empty();
        std::string line = std::string(nameKindWord(declaration->kind)) + " " + declaration->name;
        line += exported ? " exported=1" : " exported=0";
        line += declaration->when != nullptr ? " when=1" : " when=0";
        line += hasDefaults ? " defaults=1" : " defaults=0";
        facts.names.push_back(std::move(line));
        // A condition, a default, a pass, a decorated function or an operator group is not a
        // closed signature yet: a unit holding one is declared from its source.
        if (declaration->when != nullptr || hasDefaults || declaration->pass ||
            declaration->operatorGroup) {
            declarable = false;
            continue;
        }
        if (declaration->kind != camel::compile::NameKind::Function ||
            declaration->signature == nullptr || names->hasGenerics(declaration->name) ||
            names->hasDecorated(declaration->name)) {
            // Types, values, tags, generic and body-less declarations and the rest are facts a
            // later cut of the interface carries; their units keep the source path.
            declarable = false;
            continue;
        }
        // The declared graph is built with this signature: the facts carry the type itself (stable
        // bytes) so the read before the source is parsed declares the function without it. A type
        // the stable grammar cannot describe (an open function type) is not a closed signature.
        std::string typeBytes;
        std::string typeDetail;
        if (!camel::core::type::encodeStableType(declaration->signature, typeBytes, typeDetail)) {
            declarable = false;
            continue;
        }
        std::string function = "function " + declaration->name;
        function += exported ? " exported=1" : " exported=0";
        function += " type=" + hexOfBytes(typeBytes);
        function += " sig=" + declaration->signature->toString();
        facts.functions.push_back(std::move(function));
    }
    for (const camel::compile::name::ExportEntry &entry : names->exports) {
        std::string line = std::string(exportFormWord(entry.form)) + " " + entry.name;
        line += entry.passExportable ? " pass=1" : " pass=0";
        line += entry.decorated ? " decorated=1" : " decorated=0";
        facts.exports.push_back(std::move(line));
        if (entry.form != camel::compile::name::ExportForm::Functions &&
            entry.form != camel::compile::name::ExportForm::Generic) {
            declarable = false;
        }
        if (entry.passExportable || entry.decorated) {
            declarable = false;
        }
    }
    if (!names->decoratedNames.empty()) {
        declarable = false;
    }
    facts.declarable = declarable;
    return facts;
}

} // namespace camel::compile::gir
