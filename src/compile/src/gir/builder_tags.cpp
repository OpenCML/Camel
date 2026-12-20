// Copyright (c) the OpenCML Organization
// SPDX-License-Identifier: MIT

/*
 * Resolving the `#` tags of a program (design principles 6.2).
 *
 * The GCT builder keeps the uses written on a declaration beside its node (GCT::Tree). Here,
 * where imports and this module are known, each use is resolved once: which tag it names,
 * whether the tag may be written there, what value its arguments give, and where the facts go.
 *
 *   - `on nodes`: the facts become node attributes of everything written below the use (`TagFacts
 *     .nodes`), which the callers pass into the attribute scope of a body or a block. The
 *     attribute key's combine rule accumulates the facts of the enclosing regions, and an inner
 *     same-name tag with a parameter wins (attr::rules::inner) -- that is the whole mechanism
 *     (camel/core/node_attrs.h).
 *   - `on func`, `on type`, `on field`: the facts are attached to the declaration, in the module
 *     that declares it (tag::attachToDeclaration / attachToField), and read by a C++ module with
 *     tag::ofDeclaration / ofField.
 *
 * A tag keeps the name it is written with and does not enter the value namespace (design
 * principles 6.2): `#tag` resolves among the tags -- declared
 * here, imported by name, or qualified through an imported module -- and a function, a type or a
 * value of that name is a different name, which `#tag` neither finds nor hides.
 */

#include "builder.h"

#include <algorithm>
#include <cctype>
#include <format>
#include <functional>
#include <optional>
#include <string>
#include <vector>

#include "builder_helpers.h"
#include "camel/core/data/composite/struct.h"
#include "camel/core/data/composite/tuple.h"
#include "camel/core/data/primary.h"
#include "camel/core/error/diagnostics.h"
#include "camel/core/error/diagnostics/messages/semantic.h"
#include "camel/core/tags.h"
#include "camel/core/type/composite/struct.h"
#include "camel/core/type/composite/tuple.h"
#include "camel/core/type/enum.h"
#include "camel/utils/number_text.h"
#include "gct/const_value.h"

namespace camel::compile::gir {

using namespace camel::core::error;

namespace {

/// The kind a tag parameter declares, as far as a tag can carry it. A tag argument is a
/// compile-time constant: an integer, a real, a boolean, a string, a struct or a tuple of
/// compile-time values, or, for a parameter declared as a function (a concrete function type, or
/// a type parameter the condition selects with `is_function::<F>()`), a function of the program
/// (carried as its graph reference).
enum class ArgKind { Int, Float, Bool, String, Struct, Tuple, Func, Other };

/// The type a tag parameter is declared with, as it is compared: letters lowercased and spaces
/// dropped, so `Int` and `int ` are the same declaration.
std::string foldedType(std::string_view type) {
    std::string t;
    for (const char c : type) {
        if (!std::isspace(static_cast<unsigned char>(c))) {
            t += static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
        }
    }
    return t;
}

/// Whether the declared type is written out as a function type (`(x: int) => int`). The arrow
/// is what tells it from every other type a parameter could declare, and it is the parameter
/// that fixes the signature: the tag machinery checks the function's own signature against it.
bool isFunctionTypeText(std::string_view type) {
    return type.find("=>") != std::string_view::npos;
}

/// Whether the declared type is one of the declaration's type parameters (`::<F>`).
bool namesTypeParameter(const camel::core::tag::Decl &decl, std::string_view type) {
    const std::string t = foldedType(type);
    for (const std::string &param : decl.typeParams) {
        if (foldedType(param) == t) {
            return true;
        }
    }
    return false;
}

/// Whether the declaration's condition says the parameter's type is a function
/// (`when is_function::<F>()`). The condition is one text and the name is matched in it with the
/// spaces dropped, exactly as a pass declaration's condition is (Builder::isPassDeclaration): a
/// tag carries no instance of its own for the type parameter to be bound in, so there is no
/// other reading of it. A condition that also says something else still selects every type
/// parameter it names this way.
bool conditionSelectsFunction(const camel::core::tag::Decl &decl, std::string_view type) {
    return foldedType(decl.when).find("is_function::<" + foldedType(type) + ">()") !=
           std::string::npos;
}

ArgKind kindOfDeclaredType(
    const camel::core::tag::Decl &decl, std::string_view type, Type *resolved = nullptr) {
    const std::string t = foldedType(type);
    if (t == "int" || t == "int8" || t == "int16" || t == "int32" || t == "int64" || t == "i8" ||
        t == "i16" || t == "i32" || t == "i64" || t == "u8" || t == "u16" || t == "u32" ||
        t == "u64" || t == "uint" || t == "integer") {
        return ArgKind::Int;
    }
    if (t == "float" || t == "float32" || t == "float64" || t == "f32" || t == "f64" ||
        t == "double" || t == "real" || t == "bf16" || t == "f16") {
        return ArgKind::Float;
    }
    if (t == "bool" || t == "boolean") {
        return ArgKind::Bool;
    }
    if (t == "string" || t == "str" || t == "text") {
        return ArgKind::String;
    }
    if (isFunctionTypeText(type)) {
        return ArgKind::Func;
    }
    if (namesTypeParameter(decl, type) && conditionSelectsFunction(decl, type)) {
        return ArgKind::Func;
    }
    // A named struct or tuple type is a tag parameter when its value is in the closed set of
    // compile-time values: a struct whose fields are constant kinds, or a tuple of them.
    if (resolved != nullptr && GCT::isConstValue(resolved)) {
        if (resolved->code() == camel::core::type::TypeCode::Struct) {
            return ArgKind::Struct;
        }
        if (resolved->code() == camel::core::type::TypeCode::Tuple) {
            return ArgKind::Tuple;
        }
    }
    // No other type a tag parameter may declare: a parameter of any other type is reported
    // where the tag is written (TagParameterType).
    return ArgKind::Other;
}

/// The comparable form of a function type: lowercased, without spaces and without the parameter
/// names, so the type a declaration writes (`(x: int) => int`) and the type a function of the
/// program has (`(n: i64) => i64`) compare as the signature they are.
std::string foldedSignature(std::string_view text) {
    const std::string folded = foldedType(text);
    std::string out;
    size_t i = 0;
    while (i < folded.size()) {
        const char c = folded[i];
        const bool word = (c >= 'a' && c <= 'z') || c == '_';
        if (word) {
            size_t end = i;
            while (end < folded.size() &&
                   ((folded[end] >= 'a' && folded[end] <= 'z') ||
                    (folded[end] >= '0' && folded[end] <= '9') || folded[end] == '_')) {
                ++end;
            }
            // `name:` is a parameter's name, not part of its type; `::` never is.
            if (end < folded.size() && folded[end] == ':' &&
                (end + 1 >= folded.size() || folded[end + 1] != ':')) {
                i = end + 1;
                continue;
            }
            out += folded.substr(i, end - i);
            i = end;
            continue;
        }
        out += c;
        ++i;
    }
    return out;
}

/// The compile-time kind a tag parameter restores to, read from the type name the declaration
/// writes. The language's own names are `int` (i64) and `float` (f64), and their explicit
/// spellings name the same objects, so a parameter restores as the type it names and not as the
/// kind the fact happens to be stored in (`int8`, `bf16` and the like are `Other`: the
/// compile-time value layer has no value of those types to make, so those fall back to the stored
/// kind rather than inventing one).
enum class RestoredKind {
    Int64,
    Int32,
    Float64,
    Float32,
    Bool,
    String,
    Struct,
    Tuple,
    Func,
    Other
};

RestoredKind restoredKindOf(
    const camel::core::tag::Decl &decl, std::string_view type, Type *resolved = nullptr) {
    const std::string t = foldedType(type);
    if (t == "int" || t == "int64" || t == "i64" || t == "integer") {
        return RestoredKind::Int64;
    }
    if (t == "int32" || t == "i32") {
        return RestoredKind::Int32;
    }
    if (t == "float" || t == "float64" || t == "f64" || t == "double" || t == "real") {
        return RestoredKind::Float64;
    }
    if (t == "float32" || t == "f32") {
        return RestoredKind::Float32;
    }
    if (t == "bool" || t == "boolean") {
        return RestoredKind::Bool;
    }
    if (t == "string" || t == "str" || t == "text") {
        return RestoredKind::String;
    }
    if (kindOfDeclaredType(decl, type, resolved) == ArgKind::Func) {
        return RestoredKind::Func;
    }
    if (kindOfDeclaredType(decl, type, resolved) == ArgKind::Struct) {
        return RestoredKind::Struct;
    }
    if (kindOfDeclaredType(decl, type, resolved) == ArgKind::Tuple) {
        return RestoredKind::Tuple;
    }
    return RestoredKind::Other;
}

/// The compile-time kind of a field or tuple element read from its type: the same scalar
/// restoration a parameter's written type name gives, for a composite's parts.
RestoredKind restoredKindOfType(Type *type) {
    if (type == nullptr) {
        return RestoredKind::Other;
    }
    using camel::core::type::TypeCode;
    switch (type->code()) {
    case TypeCode::Int64:
        return RestoredKind::Int64;
    case TypeCode::Int32:
        return RestoredKind::Int32;
    case TypeCode::Float64:
        return RestoredKind::Float64;
    case TypeCode::Float32:
        return RestoredKind::Float32;
    case TypeCode::Bool:
        return RestoredKind::Bool;
    case TypeCode::String:
        return RestoredKind::String;
    case TypeCode::Struct:
        return RestoredKind::Struct;
    case TypeCode::Tuple:
        return RestoredKind::Tuple;
    default:
        return RestoredKind::Other;
    }
}

/// The empty record: one object per build, interned by its (empty) field list, so every `{}` a
/// tag with no arguments gives is the same type.
data_ptr_t emptyRecord() {
    camel::core::data::StructDataFactory empty;
    return empty.build();
}

ArgKind kindOfValue(camel::core::type::TypeCode code) {
    using camel::core::type::TypeCode;
    switch (code) {
    case TypeCode::Int8:
    case TypeCode::Int16:
    case TypeCode::Int32:
    case TypeCode::Int64:
    case TypeCode::UInt8:
    case TypeCode::UInt16:
    case TypeCode::UInt32:
    case TypeCode::UInt64:
        return ArgKind::Int;
    case TypeCode::Float32:
    case TypeCode::Float64:
    case TypeCode::BFloat16:
    case TypeCode::Float16:
        return ArgKind::Float;
    case TypeCode::Bool:
        return ArgKind::Bool;
    case TypeCode::String:
        return ArgKind::String;
    case TypeCode::Struct:
        return ArgKind::Struct;
    case TypeCode::Tuple:
        return ArgKind::Tuple;
    default:
        return ArgKind::Other;
    }
}

const char *kindName(ArgKind kind) {
    switch (kind) {
    case ArgKind::Int:
        return "int";
    case ArgKind::Float:
        return "float";
    case ArgKind::Bool:
        return "bool";
    case ArgKind::String:
        return "string";
    case ArgKind::Struct:
        return "struct";
    case ArgKind::Tuple:
        return "tuple";
    case ArgKind::Func:
        return "a function";
    default:
        return "other";
    }
}

/// What a name written as a tag argument declares, when it is a declaration rather than the value
/// the tag carries (SemanticDiag::TagArgumentNotValue). A tag argument is resolved at the tag, not as an
/// expression: `#vjp(rule)` names a function, and everything else a program can write there is a
/// declaration with no value of the kind the parameter takes. A tag and a type are declarations,
/// not values; a top-level value that is not a function (a rule, a kernel) has no function graph
/// for the fact to be. None of them is a name the program does not know, which is what "not a
/// function of the program" would say.
enum class ArgumentDeclaration { Tag, Type, Rule, Value, Nothing };

/// The positions of a declaration as the source writes them (`func, nodes`).
std::string positionsText(camel::core::tag::Positions positions) {
    std::string text;
    for (camel::core::tag::Position position :
         {camel::core::tag::Func,
          camel::core::tag::Type,
          camel::core::tag::Field,
          camel::core::tag::Nodes,
          camel::core::tag::Param}) {
        if ((positions & position) == 0) {
            continue;
        }
        text += (text.empty() ? "" : ", ") + std::string(camel::core::tag::positionName(position));
    }
    return text;
}

} // namespace

std::optional<camel::core::tag::TagId> Builder::tagNamed(const std::string &written) {
    if (auto local = module_->declaredTag(written); local.has_value()) {
        return local;
    }
    // The language's own tags (`reassociate`, `finite_math`, ...) are names of the core: a
    // program writes them without importing anything, as it writes `#macro`.
    if (written.find("::") == std::string::npos) {
        if (auto core = camel::core::tag::find(std::string_view{}, written); core.has_value()) {
            return core;
        }
    }
    // An imported tag is reached the way an imported function is -- by name, or through the module
    // that exports it -- and its name is its own: a function, a type or a value of that name is a
    // different name and leaves the tag where it is (design principles 6.2).
    const Reference ref(written);
    if (auto entity = importedEntity(ref); entity.has_value() && entity->isTag()) {
        return entity->tagId();
    }
    return std::nullopt;
}

Type *Builder::tagTypeNamed(const std::string &written) {
    if (written.empty()) {
        return nullptr;
    }
    // A tuple type is written out (`(int, int)`) rather than named, so it is built from its
    // elements; a parenthesized single type is that type. A named type has no outer parenthesis
    // and is found below.
    const auto trimmedText = [](std::string_view text) {
        size_t first = 0;
        size_t last  = text.size();
        while (first < last && (text[first] == ' ' || text[first] == '\t' || text[first] == '\n' ||
                                text[first] == '\r')) {
            ++first;
        }
        while (last > first && (text[last - 1] == ' ' || text[last - 1] == '\t' ||
                                text[last - 1] == '\n' || text[last - 1] == '\r')) {
            --last;
        }
        return text.substr(first, last - first);
    };
    std::string text = std::string(trimmedText(written));
    if (text.size() >= 2 && text.front() == '(') {
        size_t depth     = 0;
        bool closesOuter = false;
        for (size_t i = 0; i < text.size(); ++i) {
            if (text[i] == '(') {
                ++depth;
            } else if (text[i] == ')') {
                --depth;
                if (depth == 0) {
                    closesOuter = i + 1 == text.size();
                    break;
                }
            }
        }
        if (closesOuter) {
            const std::string inside = text.substr(1, text.size() - 2);
            std::vector<std::string> parts;
            size_t start = 0;
            depth        = 0;
            for (size_t i = 0; i <= inside.size(); ++i) {
                const char c = i < inside.size() ? inside[i] : ',';
                if (c == '(' || c == '[' || c == '{' || c == '<') {
                    ++depth;
                } else if (c == ')' || c == ']' || c == '}' || c == '>') {
                    --depth;
                } else if (c == ',' && depth == 0) {
                    parts.push_back(
                        std::string(
                            trimmedText(std::string_view(inside).substr(start, i - start))));
                    start = i + 1;
                }
            }
            if (parts.size() == 1) {
                return tagTypeNamed(parts.front());
            }
            std::vector<Type *> elements;
            elements.reserve(parts.size());
            for (const std::string &part : parts) {
                Type *element = tagTypeNamed(part);
                if (element == nullptr) {
                    return nullptr;
                }
                elements.push_back(element);
            }
            return camel::core::type::TupleType::create(std::move(elements));
        }
    }
    const Reference ref(text);
    if (const ModuleUnit *unit = currentModuleUnit(); unit != nullptr) {
        if (const auto at = unit->typeDecls.find(ref); at != unit->typeDecls.end()) {
            return at->second;
        }
    }
    if (auto imported = importedType(ref, camel::core::module::ImportLayer::All);
        imported.has_value()) {
        return imported.value();
    }
    if (context_ != nullptr && context_->preludeModule() != nullptr) {
        if (auto fromPrelude = context_->preludeModule()->getExportedType(ref);
            fromPrelude.has_value()) {
            return fromPrelude.value();
        }
    }
    // The builtin scalar names are not declarations. A tuple written out names its elements
    // with these.
    using camel::core::type::Type;
    if (text == "int" || text == "int64" || text == "i64" || text == "integer") {
        return Type::Int64();
    }
    if (text == "int32" || text == "i32") {
        return Type::Int32();
    }
    if (text == "float" || text == "float64" || text == "f64" || text == "double" ||
        text == "real") {
        return Type::Float64();
    }
    if (text == "float32" || text == "f32") {
        return Type::Float32();
    }
    if (text == "bool" || text == "boolean") {
        return Type::Bool();
    }
    if (text == "string" || text == "str" || text == "text") {
        return Type::String();
    }
    return nullptr;
}

data_ptr_t Builder::tagTopLevelConstant(const std::string &written) {
    if (written.empty()) {
        return nullptr;
    }
    ModuleUnit *unit = currentModuleUnit();
    if (unit != nullptr) {
        // A top-level value of this module hides every imported one of the same name, whether or
        // not it is constant: a `var` or an initializer that is not a compile-time value must not
        // fall through to a constant some other module exports under the name.
        if (const auto at = unit->values.find(written); at != unit->values.end()) {
            TopLevelDeclaration &declaration = *at->second;
            if (declaration.isVar || declaration.state == BuildState::Building ||
                declaration.state == BuildState::Failed) {
                return nullptr;
            }
            if (declaration.state != BuildState::Built) {
                buildTopLevelValue(declaration);
            }
            if (declaration.state != BuildState::Built) {
                return nullptr;
            }
            const auto node = unit->nodeScope->get(written, false);
            if (!node.has_value()) {
                return nullptr;
            }
            return constantOfNode(*node);
        }
        const Reference ref(written);
        if (unit->typeDecls.contains(ref) || module_->declaredTag(written).has_value()) {
            return nullptr;
        }
    }
    // A function of this module or one of its imports is a declaration, not the value a constant
    // parameter takes; it hides a prelude value of the same name.
    if (const auto graphs = graphsAt(written); graphs.has_value() && !graphs.value()->empty()) {
        return nullptr;
    }
    using camel::core::module::detail::EntityAccess;
    const auto valueOfEntity = [&](const camel::core::module::entity &entity) -> data_ptr_t {
        if (entity.isValue()) {
            return entity.value();
        }
        if (EntityAccess::isNode(entity)) {
            ExportedValue &exported = *static_cast<ExportedValue *>(EntityAccess::node(entity));
            auto *declaration       = static_cast<TopLevelDeclaration *>(exported.declaration);
            if (declaration != nullptr && declaration->isVar) {
                return nullptr;
            }
            const node_handle_t node = exportedValueNode(exported);
            return node != nullptr ? constantOfNode(node) : nullptr;
        }
        return nullptr;
    };
    if (auto imported = importedEntity(Reference(written)); imported.has_value()) {
        return valueOfEntity(imported.value());
    }
    if (auto fromPrelude = preludeEntity(written); fromPrelude.has_value()) {
        return valueOfEntity(fromPrelude.value());
    }
    return nullptr;
}

namespace {

/// Where a type's declaration is written, when it has one: the module and the name a tag fact of
/// the declaration is filed under. A builtin scalar, a tuple, an array and a function type are not
/// declarations, and a tag on one of them would belong to no declaration.
struct TypeDeclarationSite {
    const camel::core::module::Module *module = nullptr;
    const std::string *name                   = nullptr;
};

TypeDeclarationSite declarationSiteOf(const Type *type) {
    if (type == nullptr) {
        return {};
    }
    if (type->code() == TypeCode::Struct) {
        const StructDecl *decl = static_cast<const StructType *>(type)->decl();
        return decl != nullptr ? TypeDeclarationSite{decl->module(), &decl->name()}
                               : TypeDeclarationSite{};
    }
    if (const EnumType *enumType = asEnumType(type); enumType != nullptr) {
        const EnumDecl *decl = enumType->decl();
        return decl != nullptr ? TypeDeclarationSite{decl->module(), &decl->name()}
                               : TypeDeclarationSite{};
    }
    return {};
}

} // namespace

/// Whether a declaration's facts carry the tag `ruleset` (`stdlib/rewrite.cml`): the mark a
/// module writes to say that the type it declares is the rule set its rules are filed in.
///
/// The tag is resolved by the name it is written with, exactly as the declaration's own tag uses
/// are (`addTagFacts`); the facts are the ones just attached for that declaration. A caller that
/// read this fact later, at the index step, would have to resolve the name there too, and
/// resolution enters the imports of a module that is still being compiled.
bool Builder::declarationIsARuleSet(camel::core::attr::AttrSetId facts) {
    if (facts == camel::core::attr::kNoAttrs) {
        return false;
    }
    const std::optional<camel::core::tag::TagId> id = tagNamed("ruleset");
    if (!id.has_value()) {
        return false;
    }
    const camel::core::tag::Decl *declaration = camel::core::tag::get(*id);
    if (declaration == nullptr || declaration->key == camel::core::attr::kNoKey) {
        return false;
    }
    return camel::core::attr::valueOf(facts, declaration->key) != camel::core::attr::kNoValue;
}

bool Builder::typeCarriesTag(Type *type, camel::core::tag::TagId tagId) const {
    const TypeDeclarationSite site = declarationSiteOf(type);
    if (site.module == nullptr || site.name == nullptr) {
        return false;
    }
    const camel::core::tag::Decl *tag = camel::core::tag::get(tagId);
    if (tag == nullptr || tag->key == camel::core::attr::kNoKey) {
        return false;
    }
    // The facts of a declaration live in the module that declares it (`on type` attaches there),
    // and a type declared in another module is read there, not in this one.
    const camel::core::attr::AttrSetId facts =
        camel::core::tag::ofDeclaration(*site.module, Reference(*site.name));
    if (facts == camel::core::attr::kNoAttrs) {
        return false;
    }
    return camel::core::attr::valueOf(facts, tag->key) != camel::core::attr::kNoValue;
}

std::optional<bool> Builder::caseTagAnswer(const std::string &tag, Type *subject) {
    // No bindings are needed to answer: the type layer asks once the subject is substituted and
    // holds no type variable, so the answer is the declaration's own fact (typevar.h
    // `TypeCaseTagEvaluator`).
    const std::optional<camel::core::tag::TagId> tagId = tagNamed(tag);
    if (!tagId.has_value()) {
        // A name this build cannot resolve is not an answer: the match waits rather than deciding
        // that the type carries a tag nobody declared.
        return std::nullopt;
    }
    return typeCarriesTag(subject, *tagId);
}

camel::core::attr::AttrValueId
Builder::tagValueOf(const camel::core::tag::Decl &decl, const GCT::TagUse &use) {
    if (decl.variadic) {
        if (use.args.empty()) {
            diags_->of(SemanticDiag::TagArgumentCount)
                .atOrigin(use.origin)
                .commit(use.name, "1 or more", "0");
            throw BuildAbortException();
        }
    } else if (static_cast<size_t>(decl.params.size()) != use.args.size()) {
        diags_->of(SemanticDiag::TagArgumentCount)
            .atOrigin(use.origin)
            .commit(use.name, std::to_string(decl.params.size()), std::to_string(use.args.size()));
        throw BuildAbortException();
    }
    // The value of one constant argument, by the kind of data it is. A struct or a tuple is a
    // tuple of its fields in declared order: the generic form the kernel and a pass read, with
    // the field names and the declared type known to the tag's own reader (`Place`).
    std::function<camel::core::attr::AttrValueId(const camel::core::data::data_ptr_t &)> valueOf;
    valueOf = [&](const camel::core::data::data_ptr_t &data) -> camel::core::attr::AttrValueId {
        using camel::core::type::TypeCode;
        switch (data->type()->code()) {
        case TypeCode::Int32:
            return camel::core::attr::integer(
                std::static_pointer_cast<camel::core::data::IntData>(data)->data());
        case TypeCode::Int64:
            return camel::core::attr::integer(
                std::static_pointer_cast<camel::core::data::LongData>(data)->data());
        case TypeCode::Float32:
            return camel::core::attr::real(
                std::static_pointer_cast<camel::core::data::FloatData>(data)->data());
        case TypeCode::Float64:
            return camel::core::attr::real(
                std::static_pointer_cast<camel::core::data::DoubleData>(data)->data());
        case TypeCode::BFloat16:
        case TypeCode::Float16:
            // A bf16 or f16 constant is a real to the pass that reads it: the attribute carries
            // the value, so the f32 it widens to is what it means (design principles 7.3).
            return camel::core::attr::real(
                std::static_pointer_cast<camel::core::data::HalfData>(data)->toFloat());
        case TypeCode::Bool:
            return camel::core::attr::integer(
                std::static_pointer_cast<camel::core::data::BoolData>(data)->data() ? 1 : 0);
        case TypeCode::String:
            return camel::core::attr::symbol(
                std::static_pointer_cast<camel::core::data::StringData>(data)->data());
        case TypeCode::Struct: {
            const auto *type  = static_cast<const camel::core::type::StructType *>(data->type());
            const auto fields = std::static_pointer_cast<camel::core::data::StructData>(data);
            std::vector<camel::core::attr::AttrValueId> items;
            items.reserve(type->size());
            for (size_t i = 0; i < type->size(); ++i) {
                const camel::core::data::data_ptr_t field =
                    fields->get(std::string(type->fieldName(i)));
                if (field == nullptr) {
                    throw BuildAbortException();
                }
                items.push_back(valueOf(field));
            }
            return camel::core::attr::tuple(items);
        }
        case TypeCode::Tuple: {
            const auto values = std::static_pointer_cast<camel::core::data::TupleData>(data);
            std::vector<camel::core::attr::AttrValueId> items;
            items.reserve(values->size());
            for (const camel::core::data::data_ptr_t &item : values->raw()) {
                items.push_back(valueOf(item));
            }
            return camel::core::attr::tuple(items);
        }
        default:
            // Every kind this switch does not handle is refused by the parameter's declared
            // kind before the value is read (TagParameterType / TagArgumentType), so no
            // argument of such a type reaches this point.
            throw BuildAbortException();
        }
    };
    // The written form of a constant, not the data's six-decimal rendering.
    const auto writtenText = [](const camel::core::data::data_ptr_t &data) {
        std::string written = data->toString();
        if (data->type()->code() == camel::core::type::TypeCode::Float32) {
            written = camel::utils::floatText(
                std::static_pointer_cast<camel::core::data::FloatData>(data)->data());
        } else if (data->type()->code() == camel::core::type::TypeCode::Float64) {
            written = camel::utils::floatText(
                std::static_pointer_cast<camel::core::data::DoubleData>(data)->data());
        }
        return written;
    };
    // Which declaration a name written in the argument's place is, when it is not the value the
    // parameter takes (ArgumentDeclaration). The refusal then says what the argument is instead of
    // reporting a kind mismatch on a name the program declares.
    //
    // A rule is told apart by what its declaration was lowered to, and by nothing else: a rule
    // becomes `let <name> = __rule(...)` (`__rule_generic(...)` when it is instantiated), so the
    // name is a *value* of the library's `Rule` type -- no graph stands for it, and the value
    // namespace is the only place it appears. The maker it calls is the test, the same one the
    // link builder uses to settle a generic rule by name (`ops->name() == "__rule_generic"`).
    // Do not test the declaration's type spelling: reading it on a value declaration has taken
    // the compiler down (the tag suite crashed on both the accepting and the refusing case), and
    // a rule with `with` parameters is the one form the graph-side mark `ruleBinding` tells.
    const auto ruleMakerCalled = [](const GCT::node_ptr_t &node) -> bool {
        const std::function<bool(const GCT::node_ptr_t &)> called =
            [&](const GCT::node_ptr_t &at) -> bool {
            if (at == nullptr) {
                return false;
            }
            if (at->type() == GCT::NodeKind::TAPP || at->type() == GCT::NodeKind::WITH) {
                return called(at->at(0));
            }
            if (at->type() != GCT::NodeKind::LINK || at->size() == 0) {
                return false;
            }
            const GCT::node_ptr_t &callee = at->at(0);
            if (callee == nullptr) {
                return false;
            }
            const std::string &name = callee->name();
            return name == "__rule" || name == "__rule_generic";
        };
        return called(node);
    };
    const auto declarationOf = [&](const std::string &written) -> ArgumentDeclaration {
        if (tagNamed(written).has_value()) {
            return ArgumentDeclaration::Tag;
        }
        const Reference ref(written);
        if (currentUnit()->typeDecls.contains(ref) ||
            importedType(ref, camel::core::module::ImportLayer::All).has_value()) {
            return ArgumentDeclaration::Type;
        }
        if (const auto it = currentUnit()->values.find(written);
            it != currentUnit()->values.end()) {
            const GCT::node_ptr_t &declaration = it->second == nullptr ? nullptr : it->second->gct;
            // A `rule` with `with` parameters never arrives here as a FUNC: a use of its name as a
            // value becomes the call `name()` (`ruleBindingValueOf`, builder_expr.cpp), so a tag
            // argument takes the maker branch below. If some input ever does arrive here, what
            // changed is that rewriting, and this is not the place to bring back a case for it.
            if (declaration != nullptr && declaration->type() == GCT::NodeKind::NREF &&
                declaration->size() == 1 && ruleMakerCalled(declaration->at(0))) {
                return ArgumentDeclaration::Rule;
            }
            return ArgumentDeclaration::Value;
        }
        if (module_->getNativeEntity(ref).has_value()) {
            return ArgumentDeclaration::Value;
        }
        return ArgumentDeclaration::Nothing;
    };
    // The words the refusal uses for each of them. A tag argument is a compile-time value or the
    // name of a function; the rest are declarations, and the message says which one it is (design
    // principles 6.2: a tag is not a value).
    const auto declarationText = [](ArgumentDeclaration declaration) -> std::string {
        switch (declaration) {
        case ArgumentDeclaration::Tag:
            return "a tag, and a tag is not a value";
        case ArgumentDeclaration::Type:
            return "a type, and a type is not a value";
        case ArgumentDeclaration::Rule:
            return "a rule, and a rule is a declaration of this program, not a value of it";
        case ArgumentDeclaration::Value:
            return "a declaration of this program that is not one function";
        default:
            return "nothing this program declares";
        }
    };
    // A name that is not the value the parameter takes: reported at the tag, naming what the name
    // is. `#jvp(mul_jvp)` -- the shape docs/design/program-transforms/README.cn.md section 3
    // writes, whose argument is a `rule` -- reaches this report: a rule is a declaration, and
    // whether a tag parameter may carry one is open, so the
    // writer is told what was written instead of being told the name is unknown.
    const auto reportNotValue = [&](const std::string &written) {
        const ArgumentDeclaration declaration = declarationOf(written);
        diags_->of(SemanticDiag::TagArgumentNotValue)
            .atOrigin(use.origin)
            .commit(written, use.name, declarationText(declaration));
    };
    // The argument as the source writes it, for a refusal that names it. A call has no single
    // name of its own: its written text is what the writer recognizes.
    const auto writtenArgument = [&](const GCT::node_ptr_t &arg) -> std::string {
        if (arg == nullptr) {
            return {};
        }
        if (arg->type() == GCT::NodeKind::DREF) {
            return arg->name();
        }
        std::string source = sourceTextOf(arg);
        return source.empty() ? arg->name() : source;
    };
    // The value of one tag argument: a literal, a top-level constant (this module's, an
    // imported one, or one the prelude provides), or a pure call. A declaration written where a
    // value belongs is reported as what it names (`notValue`), not as a missing constant.
    const auto resolveArgument = [&](const GCT::node_ptr_t &arg, bool &notValue) -> data_ptr_t {
        notValue = false;
        if (arg == nullptr) {
            return nullptr;
        }
        if (arg->type() == GCT::NodeKind::DATA) {
            return arg->data();
        }
        if (arg->type() == GCT::NodeKind::DREF) {
            const std::string &name = arg->name();
            // A parameter, a local or a block's binding hides a top-level constant of the same
            // name at the tag; it is not the constant the fact would carry.
            if (declaredLocally(name)) {
                return nullptr;
            }
            const ArgumentDeclaration declaration = declarationOf(name);
            if (declaration != ArgumentDeclaration::Nothing &&
                declaration != ArgumentDeclaration::Value) {
                notValue = true;
                return nullptr;
            }
        }
        return tagArgumentConstant(arg);
    };
    // Whether a value of `data`'s type may be the argument of `param`, whose declared kind is
    // `declared`. A scalar compares its kind; a struct or tuple compares its closed value type
    // (a struct literal's field order is the declaration's, and its named type is the declared
    // one; a named struct of another type is not this parameter's struct).
    const auto argumentCompatible = [&](const camel::core::tag::TagParam &param,
                                        ArgKind declared,
                                        const data_ptr_t &data) -> bool {
        Type *actualType = data != nullptr ? data->type() : nullptr;
        if (actualType == nullptr) {
            return false;
        }
        if (declared == ArgKind::Struct) {
            Type *declaredType = tagTypeNamed(param.type);
            if (declaredType == nullptr ||
                declaredType->code() != camel::core::type::TypeCode::Struct ||
                actualType->code() != camel::core::type::TypeCode::Struct) {
                return false;
            }
            const auto *target = static_cast<const camel::core::type::StructType *>(declaredType);
            const auto *source = static_cast<const camel::core::type::StructType *>(actualType);
            if (target == source) {
                return true;
            }
            return !source->named() && camel::core::type::relateStructs(target, source) !=
                                           camel::core::type::StructRelation::None;
        }
        if (declared == ArgKind::Tuple) {
            Type *declaredType = tagTypeNamed(param.type);
            return declaredType != nullptr && declaredType->code() == actualType->code() &&
                   (declaredType == actualType || declaredType->assignableFrom(actualType));
        }
        return kindOfValue(actualType->code()) == declared;
    };
    // A struct argument enters the declared struct type before its fact is written: the fact's
    // fields are in the declaration's order (design principles 5.2, 5.4), whatever order the
    // literal wrote them in or the anonymous struct kept them.
    const auto coerceArgument = [&](const camel::core::tag::TagParam &param,
                                    ArgKind declared,
                                    data_ptr_t data) -> data_ptr_t {
        if (declared != ArgKind::Struct || data == nullptr || data->type() == nullptr ||
            data->type()->code() != camel::core::type::TypeCode::Struct) {
            return data;
        }
        Type *declaredType = tagTypeNamed(param.type);
        if (declaredType == nullptr || data->type() == declaredType) {
            return data;
        }
        data_ptr_t converted = data->convertTo(declaredType);
        return converted != nullptr ? converted : data;
    };
    const auto declaredKindOf = [&](const camel::core::tag::TagParam &param) {
        return kindOfDeclaredType(decl, param.type, tagTypeNamed(param.type));
    };
    bool takesFunction = false;
    for (const camel::core::tag::TagParam &param : decl.params) {
        takesFunction = takesFunction || declaredKindOf(param) == ArgKind::Func;
    }
    if (takesFunction) {
        // A parameter declared as a function names a function of the program (design principles
        // 6.2: `#vjp(cube_rule)`). Its fact is the graph reference of the function
        // (attr::graphRef), not a data value: the graph is added to the reference table of the
        // declaring graph by attachRuleGraphs, so the tag's reader finds it in the frozen graph
        // instead of resolving the name again.
        std::vector<camel::core::attr::AttrValueId> values;
        values.reserve(use.args.size());
        for (size_t i = 0; i < use.args.size(); ++i) {
            const camel::core::tag::TagParam &param = decl.params[i];
            const ArgKind declared                  = declaredKindOf(param);
            const GCT::node_ptr_t &arg              = use.args[i];
            if (declared == ArgKind::Func) {
                std::optional<compile_graph_ptr_t> graph;
                if (arg != nullptr && arg->type() == GCT::NodeKind::DREF) {
                    graph = functionGraphNamed(arg->name());
                }
                if (!graph.has_value()) {
                    // A rule has no function graph of its own -- its declaration is a value of the
                    // `Rule` type -- so the fact a parameter that carries a function keeps for a
                    // rule is the name itself ( a tag argument is
                    // a function or a rule declaration, and a rule is named). A reader of the tag
                    // looks the name up among the rules of the module.
                    if (declarationOf(arg == nullptr ? std::string{} : arg->name()) ==
                        ArgumentDeclaration::Rule) {
                        values.push_back(camel::core::attr::symbol(arg->name()));
                        continue;
                    }
                    reportNotValue(arg == nullptr ? std::string{} : arg->name());
                    throw BuildAbortException();
                }
                // A parameter whose type is written out as a function type fixes the signature
                // the argument must have: the check is made here, where the tag is pasted. A
                // parameter declared as a type parameter (`rule: F`) names no signature for
                // this machinery to compare, so what its condition asks for is the reader's
                // question, answered at the tag's position when it reads the version it asks
                // the function to build.
                const camel::core::type::FunctionType *type = graph.value()->funcType();
                const std::string actual =
                    type == nullptr
                        ? std::string{}
                        : camel::core::type::sourceTypeSpelling(type->toString());
                if (isFunctionTypeText(param.type) && type != nullptr &&
                    foldedSignature(param.type) != foldedSignature(actual)) {
                    diags_->of(SemanticDiag::TagArgumentType)
                        .atOrigin(use.origin)
                        .commit(param.name, use.name, param.type, arg->name(), actual);
                    throw BuildAbortException();
                }
                const camel::runtime::GraphId id                = graph.value()->graphId();
                tagFunctionGraphs_[camel::runtime::toValue(id)] = graph.value();
                values.push_back(camel::core::attr::graphRef(id));
                continue;
            }
            bool notValue   = false;
            data_ptr_t data = resolveArgument(arg, notValue);
            if (data == nullptr) {
                const std::string written = writtenArgument(arg);
                // A parameter of a constant kind takes a literal, a constant or a string. A name
                // that is a declaration of the program is not one of those, and saying so beats
                // telling the writer that what they wrote is not a compile-time value: a tag and a
                // type are declarations, and a rule or a kernel is a declaration too.
                if (notValue) {
                    reportNotValue(written);
                } else {
                    diags_->of(SemanticDiag::TagArgumentNotConstant)
                        .atOrigin(use.origin)
                        .commit(written, use.name);
                }
                throw BuildAbortException();
            }
            if (declared == ArgKind::Other) {
                diags_->of(SemanticDiag::TagParameterType)
                    .atOrigin(use.origin)
                    .commit(param.name, use.name, param.type);
                throw BuildAbortException();
            }
            if (!argumentCompatible(param, declared, data)) {
                const ArgKind actual = kindOfValue(data->type()->code());
                diags_->of(SemanticDiag::TagArgumentType)
                    .atOrigin(use.origin)
                    .commit(param.name, use.name, param.type, writtenText(data), kindName(actual));
                throw BuildAbortException();
            }
            values.push_back(valueOf(coerceArgument(param, declared, data)));
        }
        if (values.empty()) {
            return camel::core::attr::unit();
        }
        if (values.size() == 1) {
            return values.front();
        }
        return camel::core::attr::tuple(values);
    }
    // A parameter of a kind a tag cannot carry is refused by name whatever argument is written
    // (TagParameterType): the declared kind is the same rule in this branch as in the one above,
    // and a function name written for a parameter declared with a kind the language does not have
    // would otherwise be reported as an argument that is not a compile-time value -- telling the
    // writer to write what they wrote.
    for (const camel::core::tag::TagParam &param : decl.params) {
        if (declaredKindOf(param) == ArgKind::Other) {
            diags_->of(SemanticDiag::TagParameterType)
                .atOrigin(use.origin)
                .commit(param.name, use.name, param.type);
            throw BuildAbortException();
        }
    }
    std::vector<camel::core::data::data_ptr_t> args;
    args.reserve(use.args.size());
    for (size_t i = 0; i < use.args.size(); ++i) {
        const GCT::node_ptr_t &arg = use.args[i];
        bool notValue              = false;
        data_ptr_t data            = resolveArgument(arg, notValue);
        if (data == nullptr) {
            const std::string written = writtenArgument(arg);
            if (notValue) {
                reportNotValue(written);
            } else {
                diags_->of(SemanticDiag::TagArgumentNotConstant)
                    .atOrigin(use.origin)
                    .commit(written, use.name);
            }
            throw BuildAbortException();
        }
        // A parameter of a kind a tag cannot carry was refused above; a value of another kind
        // than the one the parameter declares is refused here, before a names or value tag reads
        // it. The declared kind is the same rule in this branch as in the function branch above.
        if (i < decl.params.size()) {
            const camel::core::tag::TagParam &param = decl.params[i];
            const ArgKind declared                  = declaredKindOf(param);
            if (!argumentCompatible(param, declared, data)) {
                const ArgKind actual = kindOfValue(data->type()->code());
                diags_->of(SemanticDiag::TagArgumentType)
                    .atOrigin(use.origin)
                    .commit(param.name, use.name, param.type, writtenText(data), kindName(actual));
                throw BuildAbortException();
            }
            data = coerceArgument(param, declared, data);
        }
        args.push_back(data);
    }
    if (decl.names) {
        // The arguments are names, not values (`#impl(f)`): the fact is
        // the tuple of them, one item per argument, always a tuple however many there are.
        std::vector<camel::core::attr::AttrValueId> items;
        items.reserve(args.size());
        for (const auto &arg : args) {
            if (arg->type()->code() != camel::core::type::TypeCode::String) {
                diags_->of(SemanticDiag::TagArgumentType)
                    .atOrigin(use.origin)
                    .commit("", use.name, "string", arg->toString(), "another kind");
                throw BuildAbortException();
            }
            const auto name = std::static_pointer_cast<camel::core::data::StringData>(arg)->data();
            // A reader names tags, so a name that is not a declared one is a typo, not a fact.
            if (decl.namesAreTags && !tagNamed(name).has_value()) {
                diags_->of(SemanticDiag::TagUndeclared).atOrigin(use.origin).commit(name);
                throw BuildAbortException();
            }
            items.push_back(camel::core::attr::symbol(name));
        }
        return camel::core::attr::tuple(items);
    }
    if (decl.value) {
        if (auto value = decl.value(args); value.has_value()) {
            return *value;
        }
        diags_->of(SemanticDiag::TagArgumentNotConstant)
            .atOrigin(use.origin)
            .commit(use.name + " arguments", use.name);
        throw BuildAbortException();
    }
    if (args.empty()) {
        return camel::core::attr::unit();
    }
    if (args.size() == 1) {
        return valueOf(args.front());
    }
    std::vector<camel::core::attr::AttrValueId> items;
    items.reserve(args.size());
    for (const auto &arg : args) {
        items.push_back(valueOf(arg));
    }
    return camel::core::attr::tuple(items);
}

camel::core::data::data_ptr_t Builder::tagArgumentValue(
    const camel::core::tag::Decl *decl, const std::string &qualified, size_t index,
    camel::core::attr::AttrValueId id, const GCT::node_ptr_t &head) {
    using camel::core::attr::ValueKind;
    using camel::core::data::data_ptr_t;
    const camel::core::attr::Value value = camel::core::attr::value(id);
    Type *declaredType                   = nullptr;
    RestoredKind declared                = RestoredKind::Other;
    if (decl != nullptr && index < decl->params.size()) {
        declaredType = tagTypeNamed(decl->params[index].type);
        declared     = restoredKindOf(*decl, decl->params[index].type, declaredType);
    }
    // Restores one stored fact (a scalar, or a tuple of them for a struct or tuple argument) to
    // the value of its declared type. A composite gets its declared struct type back, so a
    // field read (`tags.tag.place.kind`) sees a `Place`, not a bare tuple; a value that cannot be
    // restored falls back to the generic scalar/tuple reading below.
    std::function<data_ptr_t(const camel::core::attr::Value &, RestoredKind, Type *)> restore;
    restore =
        [&](const camel::core::attr::Value &fact, RestoredKind kind, Type *type) -> data_ptr_t {
        switch (kind) {
        case RestoredKind::Bool:
            // The fact of a boolean argument is the 0 or 1 an integer holds (attr keeps no
            // boolean kind): the parameter's declared type is what says the program reads it
            // back as a bool.
            return std::make_shared<camel::core::data::BoolData>(fact.integer != 0);
        case RestoredKind::Int64:
            return std::make_shared<camel::core::data::LongData>(fact.integer);
        case RestoredKind::Int32:
            return std::make_shared<camel::core::data::IntData>(static_cast<int32_t>(fact.integer));
        case RestoredKind::Float64:
            return std::make_shared<camel::core::data::DoubleData>(fact.real);
        case RestoredKind::Float32:
            return std::make_shared<camel::core::data::FloatData>(static_cast<float>(fact.real));
        case RestoredKind::String:
            return std::make_shared<camel::core::data::StringData>(fact.text);
        case RestoredKind::Func:
            return nullptr;
        case RestoredKind::Struct: {
            if (fact.kind != ValueKind::Tuple || type == nullptr ||
                type->code() != camel::core::type::TypeCode::Struct) {
                return nullptr;
            }
            const auto *structType = static_cast<const camel::core::type::StructType *>(type);
            if (fact.items.size() != structType->size()) {
                return nullptr;
            }
            camel::core::data::StructDataFactory fields;
            for (size_t i = 0; i < structType->size(); ++i) {
                Type *fieldType        = structType->typeAt(i);
                const data_ptr_t field = restore(
                    camel::core::attr::value(fact.items[i]),
                    restoredKindOfType(fieldType),
                    fieldType);
                if (field == nullptr) {
                    return nullptr;
                }
                fields.add(std::string(structType->fieldName(i)), field);
            }
            const auto restored =
                fields.buildAs(const_cast<camel::core::type::StructType *>(structType));
            return restored != nullptr ? data_ptr_t(restored) : nullptr;
        }
        case RestoredKind::Tuple: {
            if (fact.kind != ValueKind::Tuple || type == nullptr ||
                type->code() != camel::core::type::TypeCode::Tuple) {
                return nullptr;
            }
            const auto *tupleType = static_cast<const camel::core::type::TupleType *>(type);
            if (fact.items.size() != tupleType->size()) {
                return nullptr;
            }
            std::vector<data_ptr_t> elements;
            elements.reserve(fact.items.size());
            for (size_t i = 0; i < tupleType->size(); ++i) {
                Type *elementType        = tupleType->typeAt(i);
                const data_ptr_t element = restore(
                    camel::core::attr::value(fact.items[i]),
                    restoredKindOfType(elementType),
                    elementType);
                if (element == nullptr) {
                    return nullptr;
                }
                elements.push_back(element);
            }
            return camel::core::data::TupleData::create(type, std::move(elements));
        }
        case RestoredKind::Other:
            break;
        }
        // A tag this does not know, or a parameter type the compile-time value layer has no kind
        // for: the stored kind is all there is to go by.
        switch (fact.kind) {
        case ValueKind::Int:
            return std::make_shared<camel::core::data::LongData>(fact.integer);
        case ValueKind::Float:
            return std::make_shared<camel::core::data::DoubleData>(fact.real);
        case ValueKind::Symbol:
            return std::make_shared<camel::core::data::StringData>(fact.text);
        case ValueKind::Tuple: {
            camel::core::data::TupleDataFactory items;
            for (const camel::core::attr::AttrValueId item : fact.items) {
                const data_ptr_t element =
                    restore(camel::core::attr::value(item), RestoredKind::Other, nullptr);
                if (element == nullptr) {
                    return nullptr;
                }
                items.add(element);
            }
            return items.build();
        }
        default:
            return emptyRecord();
        }
    };
    if (declared == RestoredKind::Func || value.kind == ValueKind::Graph) {
        // The argument is the graph reference of a function of the program: an internal number
        // the language has no value for. Until the reading can give that function itself, the
        // reading is refused here rather than given the decimal text of the id.
        diags_->of(SemanticDiag::TagFunctionArgumentNotReadable)
            .atOrigin(head->origin())
            .commit(
                qualified,
                decl != nullptr && index < decl->params.size() ? decl->params[index].name
                                                               : std::string("?"));
        throw BuildAbortException();
    }
    if (data_ptr_t restored = restore(value, declared, declaredType); restored != nullptr) {
        return restored;
    }
    return restore(value, RestoredKind::Other, nullptr);
}

std::optional<compile_graph_ptr_t> Builder::functionGraphNamed(const std::string &written) {
    if (auto graphs = graphsAt(written); graphs.has_value() && graphs.value()->size() == 1) {
        return graphs.value()->front();
    }
    if (auto decorated = decoratedGraphAt(written);
        decorated.has_value() && overloadsOfDecorated(written, *decorated) == nullptr) {
        return decorated.value();
    }
    if (auto entity = importedEntity(Reference(written)); entity.has_value()) {
        using camel::core::module::detail::EntityAccess;
        if (EntityAccess::isGraphSet(*entity)) {
            auto set = asCompileGraphSet(EntityAccess::graphSet(*entity));
            if (set != nullptr && set->size() == 1) {
                return set->front();
            }
        } else if (EntityAccess::isDecoratedGraph(*entity)) {
            // A name that is a decorated function and other functions of the same name stands
            // for all of them, and the one function a tag reaches is what the decorators made
            // (overloadsOfDecorated refuses a decorated function that has overloads).
            return asCompileGraph(EntityAccess::decoratedGraph(*entity));
        }
    }
    return std::nullopt;
}

void Builder::attachRuleGraphs(const compile_graph_ptr_t &graph, camel::core::attr::AttrSetId set) {
    if (!graph || set == camel::core::attr::kNoAttrs) {
        return;
    }
    const std::function<void(camel::core::attr::AttrValueId)> attach =
        [&](camel::core::attr::AttrValueId id) {
            const camel::core::attr::Value value = camel::core::attr::value(id);
            if (value.kind == camel::core::attr::ValueKind::Graph) {
                const uint32_t key = static_cast<uint32_t>(std::stoul(value.text));
                if (const auto it = tagFunctionGraphs_.find(key); it != tagFunctionGraphs_.end()) {
                    graph->addRuleGraphRef(it->second);
                }
            } else if (value.kind == camel::core::attr::ValueKind::Tuple) {
                for (camel::core::attr::AttrValueId item : value.items) {
                    attach(item);
                }
            }
        };
    for (const camel::core::attr::Attr &attr : camel::core::attr::entries(set)) {
        attach(attr.value);
    }
}

void Builder::addTagFacts(
    const GCT::TagUse &use, camel::core::tag::Position at, TagFacts &facts,
    std::unordered_set<camel::core::tag::TagId> &seen, std::string_view positionLabel) {
    const auto id = tagNamed(use.name);
    if (!id.has_value()) {
        diags_->of(SemanticDiag::TagUndeclared).atOrigin(use.origin).commit(use.name);
        throw BuildAbortException();
    }
    const camel::core::tag::Decl *decl = camel::core::tag::get(*id);
    if (decl == nullptr) {
        return;
    }
    if (decl->isGroup()) {
        // A group stands for its members: each is used, and each must allow the position.
        if (!seen.insert(*id).second) {
            return; // a group that (through another) mentions itself
        }
        for (const Reference &member : decl->aliases) {
            GCT::TagUse memberUse = use;
            memberUse.name        = member.toString();
            addTagFacts(memberUse, at, facts, seen, positionLabel);
        }
        return;
    }
    const bool allows = (decl->on & at) != 0;
    // A tag written before a function may be a tag of the function (its declaration) or of the
    // nodes of its body: the declaration lists which. Anywhere else only the written position.
    const bool asDeclaration = at == camel::core::tag::Func || at == camel::core::tag::Type ||
                               at == camel::core::tag::Field;
    const bool asNodes       = at == camel::core::tag::Nodes;
    const bool declaration   = allows && asDeclaration;
    const bool nodes =
        ((decl->on & camel::core::tag::Nodes) != 0) && (asNodes || at == camel::core::tag::Func);
    if (!declaration && !nodes) {
        diags_->of(SemanticDiag::TagNotAtPosition)
            .atOrigin(use.origin)
            .commit(
                use.name,
                std::string(
                    positionLabel.empty() ? camel::core::tag::positionName(at) : positionLabel),
                positionsText(decl->on));
        throw BuildAbortException();
    }
    const auto value = tagValueOf(*decl, use);
    if (decl->permission != 0) {
        // A numeric permission is a tag (design principles 6.6, 7.2) but its fact is the
        // permission column, not an attribute: the nodes get it through the permission scope
        // of the body or block (see visitExecNode and buildFuncBody). On a declaration the tag
        // is recorded too, so the facts query reports what the declaration grants.
        facts.permissions =
            static_cast<camel::core::sem::PermissionMask>(facts.permissions | decl->permission);
        if (declaration) {
            facts.declaration = camel::core::attr::unite(
                facts.declaration,
                camel::core::attr::single(decl->key, value));
        }
        return;
    }
    const auto mergeFact = [&](camel::core::attr::AttrSetId &set) {
        const camel::core::attr::AttrValueId current = camel::core::attr::valueOf(set, decl->key);
        if (current != camel::core::attr::kNoValue && current != value) {
            diags_->of(SemanticDiag::TagValueConflict)
                .atOrigin(use.origin)
                .commit(
                    use.name,
                    std::string(camel::core::attr::keyName(decl->key)),
                    camel::core::attr::valueText(value),
                    camel::core::attr::valueText(current));
            throw BuildAbortException();
        }
        set = camel::core::attr::unite(set, camel::core::attr::single(decl->key, value));
    };
    if (declaration) {
        mergeFact(facts.declaration);
    }
    if (nodes) {
        mergeFact(facts.nodes);
    }
}

Builder::TagFacts Builder::tagFactsOfList(
    const std::vector<GCT::TagUse> &uses, camel::core::tag::Position at,
    std::string_view positionLabel) {
    TagFacts facts;
    std::unordered_set<camel::core::tag::TagId> seen;
    for (const auto &use : uses) {
        addTagFacts(use, at, facts, seen, positionLabel);
        seen.clear(); // a group may be used twice; only a cycle within one use is a cycle
    }
    return facts;
}

/// Whether a tag use can be applied to a function (or to a type) declaration of a namespace
/// block. A group applies only when every member does, as it does at a declaration.
void Builder::tagUseKinds(
    const GCT::TagUse &use, std::unordered_set<camel::core::tag::TagId> &seen, bool &func,
    bool &type) {
    const auto id = tagNamed(use.name);
    if (!id.has_value()) {
        func = false;
        type = false;
        return;
    }
    const camel::core::tag::Decl *decl = camel::core::tag::get(*id);
    if (decl == nullptr) {
        func = false;
        type = false;
        return;
    }
    if (decl->isGroup()) {
        if (!seen.insert(*id).second) {
            return;
        }
        for (const Reference &member : decl->aliases) {
            GCT::TagUse memberUse = use;
            memberUse.name        = member.toString();
            bool memberFunc       = true;
            bool memberType       = true;
            tagUseKinds(memberUse, seen, memberFunc, memberType);
            func = func && memberFunc;
            type = type && memberType;
        }
        return;
    }
    func = func && (decl->on & (camel::core::tag::Func | camel::core::tag::Nodes)) != 0;
    type = type && (decl->on & camel::core::tag::Type) != 0;
}

void Builder::reportNamespaceTagNotAtPosition(const GCT::TagUse &use, bool emptyBlock) {
    std::unordered_set<camel::core::tag::TagId> seen;
    const std::function<void(const GCT::TagUse &)> report = [&](const GCT::TagUse &current) {
        const auto id = tagNamed(current.name);
        if (!id.has_value()) {
            diags_->of(SemanticDiag::TagUndeclared).atOrigin(current.origin).commit(current.name);
            throw BuildAbortException();
        }
        const camel::core::tag::Decl *decl = camel::core::tag::get(*id);
        if (decl == nullptr) {
            return;
        }
        if (decl->isGroup()) {
            if (!seen.insert(*id).second) {
                return;
            }
            for (const Reference &member : decl->aliases) {
                GCT::TagUse memberUse = current;
                memberUse.name        = member.toString();
                report(memberUse);
            }
            return;
        }
        auto builder = diags_->of(SemanticDiag::TagNotAtPosition).atOrigin(current.origin);
        if (emptyBlock) {
            builder.note(
                "The namespace block has no function or type declaration that can take "
                "the tag.");
        }
        builder.commit(current.name, "namespace block", positionsText(decl->on));
        throw BuildAbortException();
    };
    report(use);
}

void Builder::ensureNamespaceScope(const GCT::Tree *tree, uint32_t scope) {
    const std::pair<const GCT::Tree *, uint32_t> key{tree, scope};
    if (namespaceScopeDone_.contains(key)) {
        return;
    }
    const auto *scopes = tree != nullptr ? tree->namespaceTagScopes() : nullptr;
    if (scopes == nullptr) {
        return;
    }
    const auto found = scopes->find(scope);
    if (found == scopes->end()) {
        namespaceScopeDone_.insert(key);
        return;
    }
    const GCT::NamespaceTagScope &info = found->second;
    const bool emptyBlock              = !info.hasFunc && !info.hasType;
    std::vector<GCT::TagUse> funcUses;
    std::vector<GCT::TagUse> typeUses;
    for (const GCT::TagUse &use : info.uses) {
        bool func = true;
        bool type = true;
        std::unordered_set<camel::core::tag::TagId> seen;
        tagUseKinds(use, seen, func, type);
        const bool funcApplies = info.hasFunc && func;
        const bool typeApplies = info.hasType && type;
        if (!funcApplies && !typeApplies) {
            reportNamespaceTagNotAtPosition(use, emptyBlock);
        }
        if (funcApplies) {
            funcUses.push_back(use);
        }
        if (typeApplies) {
            typeUses.push_back(use);
        }
    }
    NamespaceScopeFacts facts;
    if (info.hasFunc) {
        facts.func = tagFactsOfList(funcUses, camel::core::tag::Func);
    }
    if (info.hasType) {
        facts.type = tagFactsOfList(typeUses, camel::core::tag::Type);
    }
    namespaceScopeFacts_[key] = std::move(facts);
    namespaceScopeDone_.insert(key);
}

void Builder::validateNamespaceScopes() {
    const auto *scopes = tree_->namespaceTagScopes();
    if (scopes == nullptr) {
        return;
    }
    for (const auto &[scope, info] : *scopes) {
        (void)info;
        ensureNamespaceScope(tree_, scope);
    }
}

Builder::TagFacts Builder::tagFactsOf(const GCT::node_ptr_t &gct, camel::core::tag::Position at) {
    if (gct == nullptr) {
        return {};
    }
    if (const auto it = tagFacts_.find(gct); it != tagFacts_.end()) {
        return it->second;
    }
    TagFacts facts;
    const GCT::Tree *tree = GCT::Tree::of(gct);
    if (tree == nullptr) {
        return {};
    }
    const auto *uses = tree->tagUsesOf(gct);
    if (uses == nullptr) {
        tagFacts_[gct] = facts;
        return facts;
    }
    // The tags of the enclosing namespace blocks, outer first, are the facts of the declaration
    // the function or type writes; the declaration's own uses are united over them, so its value
    // wins for a key both write (the key's own rule). A tag that the written declaration cannot
    // take is not among its inherited facts: the scope applies each tag to the declaration kinds
    // that can take it.
    if (at == camel::core::tag::Func || at == camel::core::tag::Type) {
        std::unordered_set<uint32_t> seenScopes;
        for (const GCT::TagUse &use : *uses) {
            if (!use.inherited || use.scope == 0 || !seenScopes.insert(use.scope).second) {
                continue;
            }
            ensureNamespaceScope(tree, use.scope);
            const auto found = namespaceScopeFacts_.find({tree, use.scope});
            if (found == namespaceScopeFacts_.end()) {
                continue;
            }
            const TagFacts &outer =
                at == camel::core::tag::Func ? found->second.func : found->second.type;
            facts.declaration = camel::core::attr::unite(facts.declaration, outer.declaration);
            facts.nodes       = camel::core::attr::unite(facts.nodes, outer.nodes);
            facts.permissions = static_cast<camel::core::sem::PermissionMask>(
                facts.permissions | outer.permissions);
        }
    }
    std::vector<GCT::TagUse> ownUses;
    for (const GCT::TagUse &use : *uses) {
        if (!use.inherited) {
            ownUses.push_back(use);
        }
    }
    if (!ownUses.empty()) {
        const TagFacts own = tagFactsOfList(ownUses, at);
        facts.declaration  = camel::core::attr::unite(facts.declaration, own.declaration);
        facts.nodes        = camel::core::attr::unite(facts.nodes, own.nodes);
        facts.permissions =
            static_cast<camel::core::sem::PermissionMask>(facts.permissions | own.permissions);
    }
    tagFacts_[gct] = facts;
    return facts;
}

void Builder::recordFieldTags(const GCT::node_ptr_t &decl) {
    const auto *fields = GCT::Tree::of(decl)->fieldTagUsesOf(decl);
    if (fields == nullptr) {
        return;
    }
    const Reference typeName(decl->name());
    for (const auto &[index, uses] : *fields) {
        const TagFacts facts = tagFactsOfList(uses, camel::core::tag::Field);
        camel::core::tag::attachToField(*module_, typeName, index, facts.declaration);
    }
}

std::optional<Builder::ImplTag> Builder::implTagOf(const GCT::node_ptr_t &gct) {
    if (gct == nullptr) {
        return std::nullopt;
    }
    // `impl` is a tag of the core, so a program writes it without importing anything. The
    // standard declaration is the one this reads; a module that declares a tag of its own with
    // that name is a different tag, and a use of it is not this one (design principles 10.2).
    const auto implTag = camel::core::tag::find(std::string_view{}, "impl");
    if (!implTag.has_value()) {
        return std::nullopt;
    }
    const camel::core::tag::Decl *decl = camel::core::tag::get(*implTag);
    const auto *uses                   = GCT::Tree::of(gct)->tagUsesOf(gct);
    if (decl == nullptr || uses == nullptr) {
        return std::nullopt;
    }
    for (const GCT::TagUse &use : *uses) {
        const auto named = tagNamed(use.name);
        if (!named.has_value() || *named != *implTag) {
            continue;
        }
        // The argument is one name, carried as a one-item tuple of symbols (`namesAreTags`
        // false: the name is a declaration, not a tag). A wrong number or kind is reported by
        // tagValueOf here, at the tag, like every other argument mistake.
        const camel::core::attr::Value value = camel::core::attr::value(tagValueOf(*decl, use));
        if (value.kind != camel::core::attr::ValueKind::Tuple || value.items.size() != 1) {
            continue;
        }
        const camel::core::attr::Value kernel = camel::core::attr::value(value.items.front());
        if (kernel.kind != camel::core::attr::ValueKind::Symbol || kernel.text.empty()) {
            continue;
        }
        return ImplTag{std::move(kernel.text), use.origin};
    }
    return std::nullopt;
}

} // namespace camel::compile::gir
