// Copyright (c) the OpenCML Organization
// SPDX-License-Identifier: MIT

/*
 * The declaration catalogue of a unit: one row for each top-level declaration the unit wrote,
 * exported or not, with the byte range and hashes of its declaration text and the namespace and
 * `using` bindings it stands in.
 *
 * The rows are taken from the unit's name table and its construction tree: the name table knows the
 * declarations, their kinds and their export forms; the tree's origins know where each declaration
 * is written, and its namespace and `using` tables know the scope the declaration stands in. A
 * non-generic function's text is its head: the type node of the function carries the span from the
 * declaration's first token to the body's `{`, so a body change moves neither its hash nor the
 * interface fingerprint. Every other declaration's text is its whole declaration.
 *
 * The inferred facts are taken after the bodies are built (`inferredInterfaceFacts`).
 */

#include "builder.h"

#include "builder_support.h"
#include "camel/compile/gir/ruleset_tag.h"
#include "camel/core/context/context.h"
#include "camel/core/data/composite/array.h"
#include "camel/core/data/composite/struct.h"
#include "camel/core/data/primary.h"
#include "camel/core/source/manager.h"
#include "camel/core/tags.h"
#include "camel/core/type/composite/array.h"
#include "camel/core/type/composite/struct.h"
#include "camel/core/type/composite/tuple.h"
#include "camel/core/type/enum.h"
#include "camel/core/type/native.h"
#include "camel/core/type/stable.h"
#include "camel/core/type/typevar.h"
#include "camel/parse/ast/resource_modifiers.h"
#include "camel/parse/syntax/lexer.h"
#include "camel/utils/sha256.h"

#include <algorithm>
#include <cstdint>
#include <functional>
#include <optional>
#include <set>
#include <string>
#include <string_view>
#include <unordered_map>
#include <unordered_set>
#include <vector>

namespace camel::compile::gir {

namespace {

constexpr std::size_t kMaxOriginHops = 128;

/// The declaration text as the interface counts it: its tokens in order, comments and the white
/// space between them left out (units.cn.md 4.2: positions and comments are not part of the
/// fingerprint, so a comment or spacing added to a declaration does not move its hash). Each
/// token keeps its own spelling and is followed by a newline, so two token sequences cannot run
/// into one.
std::string canonicalTextHash(const std::string &text) {
    const camel::parse::syntax::TokenBuffer buffer = camel::parse::syntax::Lexer::tokenize(text);
    std::string canonical;
    for (const camel::parse::syntax::Token &token : buffer.tokens()) {
        if (token.kind == camel::parse::syntax::TokenKind::Eof ||
            camel::parse::syntax::isTrivia(token.kind)) {
            continue;
        }
        canonical.append(buffer.source(), token.begin, token.length());
        canonical.push_back('\n');
    }
    return camel::utils::sha256Hex(canonical);
}

/// The key an inferred fact names its declaration row by: the names the row binds, its kind and
/// the hash of the source text a reader parses. The source text does not move with the bodies or
/// the inferred facts, so the key is the same before and after the bodies are built.
std::string rowKey(const std::string &names, const std::string &kind, const std::string &textHash) {
    return "names=" + names + " kind=" + kind + " text=" + textHash;
}

/// The key of one catalogue row line, or empty when the line carries no one.
std::string keyOfRow(const std::string &row) {
    std::string names;
    std::string kind;
    std::string text;
    std::size_t begin = 0;
    while (begin < row.size()) {
        std::size_t end = row.find(' ', begin);
        if (end == std::string::npos) {
            end = row.size();
        }
        const std::string_view field(row.data() + begin, end - begin);
        if (field.starts_with("names=")) {
            names.assign(field.substr(6));
        } else if (field.starts_with("kind=")) {
            kind.assign(field.substr(5));
        } else if (field.starts_with("text=")) {
            text.assign(field.substr(5));
        }
        begin = end + 1;
    }
    if (names.empty() || kind.empty() || text.empty()) {
        return {};
    }
    return rowKey(names, kind, text);
}


std::string leafOf(const std::string &name) {
    const std::size_t at = name.rfind("::");
    return at == std::string::npos ? name : name.substr(at + 2);
}

std::string joinLines(const std::vector<std::string> &items, const std::string &separator) {
    std::string out;
    for (const std::string &item : items) {
        if (!out.empty()) {
            out += separator;
        }
        out += item;
    }
    return out;
}

/// A byte range of one source file.
struct SourceChunk {
    bool valid                             = false;
    camel::source::source_file_id_t fileId = camel::source::kInvalidSourceFileId;
    std::size_t start                      = 0;
    std::size_t end                        = 0;
};

/// The range a node's origin names: its primary span, or the nearest one on its parent chain.
SourceChunk
chunkOfOrigin(const camel::source::SourceContext &source, camel::source::origin_id_t originId) {
    SourceChunk chunk;
    for (std::size_t hop = 0; originId != camel::source::kInvalidOriginId && hop < kMaxOriginHops;
         ++hop) {
        const camel::source::OriginRecord *origin = source.origin(originId);
        if (origin == nullptr) {
            break;
        }
        if (origin->primarySpan != camel::source::kInvalidSpanId) {
            const camel::source::SourceSpan *span = source.span(origin->primarySpan);
            if (span != nullptr && span->fileId != camel::source::kInvalidSourceFileId &&
                span->endOffset > span->startOffset) {
                chunk.valid  = true;
                chunk.fileId = span->fileId;
                chunk.start  = span->startOffset;
                chunk.end    = span->endOffset;
                return chunk;
            }
        }
        originId = origin->parent;
    }
    return chunk;
}

std::string textOfChunk(const camel::source::SourceContext &source, const SourceChunk &chunk) {
    if (!chunk.valid) {
        return {};
    }
    const camel::source::SourceFile *file = source.sourceFile(chunk.fileId);
    if (file == nullptr || chunk.end > file->content.size()) {
        return {};
    }
    return file->content.substr(chunk.start, chunk.end - chunk.start);
}

/// A declaration's text without the whitespace between its last token and the body's `{`.
std::string trimmedRight(std::string text) {
    while (!text.empty() && (text.back() == ' ' || text.back() == '\t' || text.back() == '\n' ||
                             text.back() == '\r')) {
        text.pop_back();
    }
    return text;
}

/// Widen a declaration's range to the `export` keyword the source writes directly before it: an
/// exported value is `export let ...`, while the declaration's own origin starts at `let`. The
/// row names the declaration as the source writes it, so a reader parses the range as it stands,
/// including the exported value form the parser knows without an initializer. A range with
/// anything but whitespace between it and the keyword is left as it is.
void extendToExportKeyword(const camel::source::SourceContext &source, SourceChunk &chunk) {
    if (!chunk.valid) {
        return;
    }
    const camel::source::SourceFile *file = source.sourceFile(chunk.fileId);
    if (file == nullptr || chunk.start > file->content.size()) {
        return;
    }
    std::size_t at = chunk.start;
    while (at > 0 && (file->content[at - 1] == ' ' || file->content[at - 1] == '\t' ||
                      file->content[at - 1] == '\n' || file->content[at - 1] == '\r')) {
        --at;
    }
    constexpr std::string_view keyword("export");
    if (at < keyword.size() ||
        file->content.compare(at - keyword.size(), keyword.size(), keyword) != 0) {
        return;
    }
    const std::size_t before = at - keyword.size();
    if (before > 0) {
        const char previous   = file->content[before - 1];
        const bool identifier = (previous >= 'a' && previous <= 'z') ||
                                (previous >= 'A' && previous <= 'Z') ||
                                (previous >= '0' && previous <= '9') || previous == '_';
        if (identifier) {
            return;
        }
    }
    chunk.start = before;
}

/// A top-level function node of the unit's tree: the name it is stored under, its signature text
/// and the span of its head (the type node's origin, from the first token to the body's `{`).
struct TopFunction {
    std::string name;
    std::string signature;
    SourceChunk head;
};

/// Whether the node's subtree holds a rule's binding or one of its sides: a rule declaration's
/// value is registered at load, so its row says so.
bool holdsRule(const camel::compile::gct::node_ptr_t &node) {
    if (node == nullptr) {
        return false;
    }
    if (node->type() == camel::compile::gct::NodeKind::FUNC &&
        (node->ruleBinding() || node->ruleSide() != camel::compile::gct::RuleSide::None)) {
        return true;
    }
    for (std::size_t index = 0; index < node->size(); ++index) {
        if (holdsRule(node->at(index))) {
            return true;
        }
    }
    return false;
}

/// The shape a row's `variants` fact writes for one enum variant: `u` unit, `t` tuple, `s` struct.
char enumVariantShapeWord(camel::core::type::VariantShape shape) {
    switch (shape) {
    case camel::core::type::VariantShape::Tuple:
        return 't';
    case camel::core::type::VariantShape::Struct:
        return 's';
    case camel::core::type::VariantShape::Unit:
    default:
        return 'u';
    }
}

/// The `data` fact of a scalar top-level constant: the kind word and the value's bytes in hex (a
/// float by its bits, so a NaN payload and a signed zero each keep their identity). Empty for a
/// constant this encoding does not state: the row stays plain and is parsed from its text.
std::string scalarDataFact(const camel::core::data::data_ptr_t &data) {
    using camel::core::type::TypeCode;
    if (data == nullptr || data->type() == nullptr) {
        return {};
    }
    const auto bytesOf = [](const void *address, std::size_t size) {
        return hexOfBytes(std::string_view(static_cast<const char *>(address), size));
    };
    switch (data->type()->code()) {
    case TypeCode::Bool: {
        const auto *value = static_cast<const camel::core::data::BoolData *>(data.get());
        return value->data() ? std::string("b:1") : std::string("b:0");
    }
    case TypeCode::Int32: {
        const auto *value = static_cast<const camel::core::data::IntData *>(data.get());
        return "i32:" + std::to_string(value->data());
    }
    case TypeCode::Int64: {
        const auto *value = static_cast<const camel::core::data::LongData *>(data.get());
        return "i64:" + std::to_string(value->data());
    }
    case TypeCode::Float32: {
        const auto *value = static_cast<const camel::core::data::FloatData *>(data.get());
        const float bits  = value->data();
        return "f32:" + bytesOf(&bits, sizeof(bits));
    }
    case TypeCode::Float64: {
        const auto *value = static_cast<const camel::core::data::DoubleData *>(data.get());
        const double bits = value->data();
        return "f64:" + bytesOf(&bits, sizeof(bits));
    }
    case TypeCode::String: {
        const auto *value = static_cast<const camel::core::data::StringData *>(data.get());
        return "s:" + hexOfBytes(value->data());
    }
    default:
        return {};
    }
}

/// A constant value as its fact, for a value whose type is not a scalar: a struct's fields or an
/// array's elements, each written as `V<type index>:<payload>` so the value is read back with the
/// type it has, not one inferred from its fields. `o<count>:` names the fields in the type's
/// order; `a<count>:` names the elements. Empty when the value is not one this description states
/// (a rule object, a reference or a hole, a type no entry holds).
bool nestedValueFact(
    const camel::core::data::data_ptr_t &data,
    const std::function<bool(camel::core::type::Type *, std::uint32_t &)> &typeEntry,
    std::string &out) {
    using camel::core::data::ArrayData;
    using camel::core::data::StructData;
    using camel::core::type::TypeCode;
    if (data == nullptr || data->type() == nullptr) {
        return false;
    }
    std::uint32_t typeIndex = 0;
    if (!typeEntry(data->type(), typeIndex)) {
        return false;
    }
    std::string item         = "V" + std::to_string(typeIndex) + ":";
    const std::string scalar = scalarDataFact(data);
    if (!scalar.empty()) {
        out += item + scalar;
        return true;
    }
    if (data->type()->code() == TypeCode::Struct) {
        const auto *value = static_cast<const StructData *>(data.get());
        if (value == nullptr || !value->resolved() || value->type()->code() != TypeCode::Struct) {
            return false;
        }
        const auto *structType = static_cast<const camel::core::type::StructType *>(data->type());
        if (!structType->named() || structType->decl() == nullptr ||
            !structType->decl()->defined()) {
            return false;
        }
        const auto &fields = structType->decl()->fields();
        item += "o" + std::to_string(fields.size()) + ":";
        out += item;
        for (const auto &[fieldName, fieldType] : fields) {
            const camel::core::data::data_ptr_t field = value->get(fieldName);
            if (field == nullptr || !nestedValueFact(field, typeEntry, out)) {
                return false;
            }
        }
        return true;
    }
    if (data->type()->code() == TypeCode::Array) {
        const auto *value = static_cast<const ArrayData *>(data.get());
        if (value == nullptr || !value->resolved() || value->isRankZero()) {
            return false;
        }
        const auto &elements = value->raw();
        out += item + "a" + std::to_string(elements.size()) + ":";
        for (const camel::core::data::data_ptr_t &element : elements) {
            if (element == nullptr || !nestedValueFact(element, typeEntry, out)) {
                return false;
            }
        }
        return true;
    }
    return false;
}

/// The `data` fact of a top-level constant: a scalar's word, or a struct's or array's nested
/// description (a struct of scalars, an array of them). Empty for a constant this description
/// does not state.
std::string valueDataFact(
    const camel::core::data::data_ptr_t &data,
    const std::function<bool(camel::core::type::Type *, std::uint32_t &)> &typeEntry) {
    const std::string scalar = scalarDataFact(data);
    if (!scalar.empty()) {
        return scalar;
    }
    std::string nested;
    if (!nestedValueFact(data, typeEntry, nested) || nested.empty()) {
        return {};
    }
    return nested;
}

} // namespace

/// The `def` fact of a declaration's parameter defaults: one item per defaulted parameter,
/// `w<index>=<word>` for a `with` parameter and `n<index>=<word>` for an ordinary one, the word a
/// scalar's data fact or `q` for a null. A default that is not a constant this description states
/// leaves the row plain, to be parsed. The fact is `-` when the declaration writes no default.
bool Builder::defaultFactsOf(
    const camel::compile::gct::Tree::ParameterDefaults *defaults, std::string &out) {
    out = "-";
    if (defaults == nullptr) {
        return true;
    }
    std::string text;
    bool statable      = true;
    const auto addList = [&](char listWord,
                             const std::vector<camel::compile::gct::Tree::ParameterDefault> &list) {
        for (std::size_t index = 0; index < list.size() && statable; ++index) {
            const camel::compile::gct::Tree::ParameterDefault &entry = list[index];
            if (entry.expr == nullptr) {
                continue;
            }
            if (entry.expr->type() != camel::compile::gct::NodeKind::DATA ||
                entry.expr->data() == nullptr) {
                statable = false;
                break;
            }
            std::string word = entry.expr->data()->isNull() ? std::string("q")
                                                            : scalarDataFact(entry.expr->data());
            if (word.empty()) {
                statable = false;
                break;
            }
            if (!text.empty()) {
                text += ';';
            }
            text += listWord;
            text += std::to_string(index);
            text += '=';
            text += word;
        }
    };
    addList('w', defaults->with);
    addList('n', defaults->norm);
    if (!statable) {
        return false;
    }
    if (!text.empty()) {
        out = text;
    }
    return true;
}

bool Builder::writesParameterDefault(const camel::compile::gct::Tree::ParameterDefaults *defaults) {
    if (defaults == nullptr) {
        return false;
    }
    const auto anyDefault =
        [](const std::vector<camel::compile::gct::Tree::ParameterDefault> &list) {
            return std::any_of(
                list.begin(),
                list.end(),
                [](const camel::compile::gct::Tree::ParameterDefault &entry) {
                    return entry.expr != nullptr;
                });
        };
    return anyDefault(defaults->with) || anyDefault(defaults->norm);
}

namespace {

/// Whether a declaration's text names `what` as a word: the characters around an occurrence are
/// not identifier characters a name is written with. A qualified use (`m::what`) and a generic
/// application (`what::<T>`) both name it, so a `:` beside the occurrence is not an identifier
/// character.
bool declarationTextNames(const std::string &text, const std::string &what) {
    if (what.empty()) {
        return false;
    }
    const auto identifier = [](char c) {
        return (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9') ||
               c == '_';
    };
    for (std::size_t at = text.find(what); at != std::string::npos; at = text.find(what, at + 1)) {
        const bool leftOk       = at == 0 || !identifier(text[at - 1]);
        const std::size_t after = at + what.size();
        const bool rightOk      = after >= text.size() || !identifier(text[after]);
        if (leftOk && rightOk) {
            return true;
        }
    }
    return false;
}

/// Whether a declaration's text calls `what`: the name stands as a word and the next thing
/// written is the application (`what(...)`, `what::<T>(...)`), not a type or a value beside it. A
/// declaration's text calls an operator out of its overload set this way; `int` in `(x: int)` is
/// the built-in type a signature writes, not a call of the conversion rule.
bool declarationTextCallsName(const std::string &text, const std::string &what) {
    if (what.empty()) {
        return false;
    }
    const auto identifier = [](char c) {
        return (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9') ||
               c == '_';
    };
    for (std::size_t at = text.find(what); at != std::string::npos; at = text.find(what, at + 1)) {
        const bool leftOk       = at == 0 || !identifier(text[at - 1]);
        const std::size_t after = at + what.size();
        const bool rightOk      = after >= text.size() || !identifier(text[after]);
        if (!leftOk || !rightOk) {
            continue;
        }
        std::size_t next = after;
        while (next < text.size() && (text[next] == ' ' || text[next] == '\t' ||
                                      text[next] == '\n' || text[next] == '\r')) {
            ++next;
        }
        if (next < text.size() && (text[next] == '(' || text[next] == ':')) {
            return true;
        }
    }
    return false;
}

/// The names a declaration's text writes as `#impl(name)`: the kernels its body is built by
/// (units.cn.md 4.1). A kernel is an operator row (`native func ... from`), which the declaration
/// names it holds do not cover, so a lookup reads it by this tag.
std::vector<std::string> declarationImplKernelNames(const std::string &text) {
    std::vector<std::string> names;
    const auto blank = [](char c) { return c == ' ' || c == '\t' || c == '\n' || c == '\r'; };
    for (std::size_t at = text.find("#impl("); at != std::string::npos;
         at             = text.find("#impl(", at + 1)) {
        const std::size_t open  = at + 6;
        const std::size_t close = text.find(')', open);
        if (close == std::string::npos) {
            break;
        }
        std::size_t from = open;
        std::size_t to   = close;
        while (from < to && blank(text[from])) {
            ++from;
        }
        while (to > from && blank(text[to - 1])) {
            --to;
        }
        if (to > from) {
            std::string name = text.substr(from, to - from);
            if (std::find(names.begin(), names.end(), name) == names.end()) {
                names.push_back(std::move(name));
            }
        }
    }
    return names;
}

} // namespace

camel::compile::cache::UnitDeclarations
Builder::declarationInterfaceFacts(const ModuleUnit &unit, bool settled) {
    camel::compile::cache::UnitDeclarations facts;
    if (program_ == nullptr || unit.module == nullptr || unit.tree == nullptr ||
        context_ == nullptr) {
        return facts;
    }
    // The rows the writer writes, with the text each states and the names it holds, so the
    // relations a row stands in are written with the row: the names its text writes (the
    // declarations it names, the operators it calls, the kernels its `#impl` tags name) and the
    // rule declaration whose value or generated side it is. A reader takes the pending rows a
    // lookup reads from these stated relations, not from the text.
    struct WrittenRow {
        std::string row;
        std::string text;
        std::string kind;
        std::vector<std::string> names;
        std::size_t start = 0;
        std::size_t end   = 0;
    };
    std::vector<WrittenRow> writtenRows;
    // A unit declared from its record's catalogue keeps the rows the record states as its
    // declaration surface: they are the declarations themselves, and a unit declared from its
    // record's facts has no declaration text its tree could be read from. The interface the
    // declarations settle to is not these rows: a row names the type it states by its entry in
    // the unit's type table, and the entries the settled signatures have are the ones the rows
    // the tree gives name, the same rows a unit declared from its source writes.
    if (const std::vector<std::string> *stored = program_->catalogueStoredRows(*unit.module);
        stored != nullptr && !settled) {
        facts.rows = *stored;
        return facts;
    }
    const camel::compile::name::ModuleNames *names = nameTableFor(*unit.module);
    const camel::source::source_context_ptr_t sourceContext = context_->sourceContext();
    const camel::compile::gct::node_ptr_t root              = unit.tree->root();
    if (names == nullptr || sourceContext == nullptr || root == nullptr) {
        return facts;
    }
    const camel::source::SourceContext &source = *sourceContext;

    // The unit's type table: a row's `sig` is the index of the declaration's signature in it, and
    // the inferred facts name their types by the same indices. The writer is the one the body is
    // written with, so the declared interface, the settled interface and the body share one table.
    camel::core::type::StableTypeTableWriter *typeTable = nullptr;
    if (const auto found = program_->cacheUnits_.find(&unit);
        found != program_->cacheUnits_.end()) {
        auto &info = found->second;
        if (!info.interfaceTypes) {
            info.interfaceTypes = std::make_shared<camel::core::type::StableTypeTableWriter>();
        }
        typeTable = info.interfaceTypes.get();
    }

    // The declarations a generic reaches: the body of an exported generic and the facts its names
    // resolve to. They are in the interface under the name they cannot be written by, so a value
    // among them is one a caller's instantiation folds in.
    std::set<std::string> reached;
    templateInterfaceFacts(unit, &reached);

    // Every top-level declaration the unit has is a row of its catalogue: the rows are what a
    // cache read rebuilds the unit's declarations from, so the catalogue names each declaration
    // the unit wrote, exported or not, with the export form it has (none for a declaration the
    // module does not export). A name reachable only through the declaration text of another
    // (a private helper a body calls, a private operator a generic's body calls) is a declaration
    // the rebuilt unit needs too, and the export list the unit's readers see is unchanged: a row
    // with form none names no export.

    // The type a declaration states: its first child, and a type only when that child is a TYPE
    // node. A function's or a type's declaration record wraps its type in its first child; a
    // value's node is the statement that binds the value, whose first child is the value itself.
    // The type accessor is for a TYPE node only, so every read of a declaration's type goes
    // through here.
    const auto declarationTypeOf =
        [](const camel::compile::gct::node_ptr_t &gctNode) -> camel::core::type::Type * {
        if (gctNode == nullptr || gctNode->size() == 0 || gctNode->at(0) == nullptr ||
            gctNode->at(0)->type() != camel::compile::gct::NodeKind::TYPE) {
            return nullptr;
        }
        return gctNode->at(0)->dataType();
    };

    // The unit's top-level function nodes, by name, with the signature and head span of each.
    std::unordered_map<std::string, std::vector<TopFunction>> functionsByName;
    for (std::size_t index = 0; index < root->size(); ++index) {
        const camel::compile::gct::node_ptr_t child = root->at(index);
        if (child == nullptr || child->type() != camel::compile::gct::NodeKind::FUNC) {
            continue;
        }
        TopFunction function;
        function.name = child->name();
        if (child->size() > 0 && child->at(0) != nullptr) {
            const camel::core::type::Type *type = declarationTypeOf(child);
            if (type != nullptr) {
                function.signature = type->toString();
            }
            function.head = chunkOfOrigin(source, child->at(0)->origin());
        }
        functionsByName[function.name].push_back(std::move(function));
    }

    // The export form of each name the export list names.
    std::unordered_map<std::string, camel::compile::name::ExportForm> exportFormOf;
    for (const camel::compile::name::ExportEntry &entry : names->exports) {
        exportFormOf[entry.name] = entry.form;
    }

    // A declaration the load has to register: a rule's value, a type carrying the rule-set tag, a
    // decorated function.
    const auto registersAtLoad = [&](const camel::compile::name::Declaration &declaration,
                                     const camel::compile::gct::node_ptr_t &node) -> bool {
        if (names->decoratedNames.contains(declaration.name)) {
            return true;
        }
        if (node == nullptr) {
            return false;
        }
        if (declaration.kind == camel::compile::NameKind::Value && holdsRule(node)) {
            return true;
        }
        if (declaration.kind == camel::compile::NameKind::Type &&
            node->type() == camel::compile::gct::NodeKind::DECL && !node->isFunc()) {
            if (const auto *uses = unit.tree->tagUsesOf(node); uses != nullptr) {
                for (const camel::compile::gct::TagUse &use : *uses) {
                    if (camel::compile::gir::tagUseIsRuleSet(*unit.module, exports(), use.name)) {
                        return true;
                    }
                }
            }
        }
        return false;
    };

    // Declarations that share one node are bound by one declaration text; one row names them all.
    std::vector<const camel::compile::name::Declaration *> order;
    std::unordered_map<
        const camel::compile::gct::Node *,
        std::vector<const camel::compile::name::Declaration *>>
        groupOf;
    for (const auto &held : names->declarations) {
        const camel::compile::name::Declaration *declaration = held.get();
        if (declaration == nullptr || declaration->node == nullptr) {
            continue;
        }
        const camel::compile::gct::Node *key = declaration->node;
        if (!groupOf.contains(key)) {
            order.push_back(declaration);
        }
        groupOf[key].push_back(declaration);
    }

    // A type a non-generic declaration's row states names an entry of the unit's type table: the
    // row carries the entry's index, so a reader that has the table and its stable description
    // needs no type text of the row. A fact is written only when the description of the type
    // decodes again to the type it was written from (named types among this program's units
    // included), so a reader never has a fact it cannot intern.
    const auto *tagScopes       = unit.tree->namespaceTagScopes();
    const bool unitHasTagScopes = tagScopes != nullptr && !tagScopes->empty();
    std::optional<camel::core::type::StableTypeContext> factsTypeContext;
    const auto typeEntry = [&](camel::core::type::Type *type, std::uint32_t &index) -> bool {
        if (type == nullptr || typeTable == nullptr) {
            return false;
        }
        if (!factsTypeContext) {
            factsTypeContext = stableTypeContext();
        }
        std::string encoded;
        std::string detail;
        camel::core::type::Type *decoded = nullptr;
        if (!camel::core::type::encodeStableType(type, encoded, detail) ||
            !camel::core::type::decodeStableType(encoded, decoded, detail, &*factsTypeContext) ||
            decoded == nullptr || decoded->toString() != type->toString()) {
            return false;
        }
        return typeTable->indexOf(type->typeId(), index, detail) && index != 0;
    };
    const auto exactlyNamed = [](const camel::compile::gct::node_ptr_t &gctNode) {
        const auto *uses = gctNode != nullptr && camel::compile::gct::Tree::of(gctNode) != nullptr
                               ? camel::compile::gct::Tree::of(gctNode)->tagUsesOf(gctNode)
                               : nullptr;
        return uses == nullptr || uses->empty();
    };
    // The kernel a non-generic function declared (`builder_modules.cpp#resolveImplDeclarations`),
    // by the function's graph: the declaration resolved it before the interface is frozen. The
    // declaration node names the function; the graph the declaration made is the one of the
    // function with that name and declared type.
    const auto kernelOf =
        [&](const camel::compile::gct::node_ptr_t &gctNode) -> const ImplKernelDeclaration * {
        if (gctNode == nullptr || gctNode->size() == 0 || gctNode->at(0) == nullptr) {
            return nullptr;
        }
        camel::core::type::FunctionType *funcType =
            camel::core::type::asFunctionType(declarationTypeOf(gctNode));
        if (funcType == nullptr) {
            return nullptr;
        }
        for (const auto &declaration : unit.declarations) {
            if (declaration == nullptr || declaration->gct == nullptr ||
                declaration->graph == nullptr || declaration->gct->name() != gctNode->name() ||
                declaration->graph->funcType() != funcType) {
                continue;
            }
            const auto at = program_->implKernelDeclarations_.find(declaration->graph.get());
            if (at != program_->implKernelDeclarations_.end()) {
                return &at->second;
            }
        }
        return nullptr;
    };

    for (const camel::compile::name::Declaration *first : order) {
        const camel::compile::gct::node_ptr_t node                          = first->node;
        const std::vector<const camel::compile::name::Declaration *> &group = groupOf[node];
        std::vector<std::string> rowNames;
        std::vector<std::string> forms;
        bool load = false;
        // Whether the declaration is part of the interface a caller reads: exported, reached by an
        // exported generic, or registered at load. A row outside it is catalogue only.
        bool callerVisible = false;
        for (const camel::compile::name::Declaration *declaration : group) {
            const bool exported = names->isExported(declaration->name);
            const bool reachedHere =
                reached.contains(declaration->name) || reached.contains(leafOf(declaration->name));
            const bool loadHere = registersAtLoad(*declaration, node);
            load                = load || loadHere;
            callerVisible       = callerVisible || exported || reachedHere || loadHere;
            rowNames.push_back(declaration->name);
            const auto form = exportFormOf.find(declaration->name);
            forms.push_back(
                declaration->name + ":" +
                std::string(exportFormWord(
                    form == exportFormOf.end() ? camel::compile::name::ExportForm::None
                                               : form->second)));
        }
        if (rowNames.empty()) {
            continue;
        }
        std::sort(forms.begin(), forms.end());

        // The declaration's text and the span it occupies. A non-generic function with a body is
        // its head; every other declaration is its whole declaration text.
        SourceChunk span;
        bool headOnly = false;
        if (first->kind == camel::compile::NameKind::Function && !first->pass && node->isFunc()) {
            const std::string signature =
                first->signature != nullptr ? first->signature->toString() : std::string();
            const auto found = functionsByName.find(first->name);
            if (found != functionsByName.end()) {
                for (const TopFunction &function : found->second) {
                    if (function.head.valid &&
                        (signature.empty() || function.signature == signature)) {
                        span     = function.head;
                        headOnly = true;
                        break;
                    }
                }
            }
        }
        if (!span.valid) {
            span     = chunkOfOrigin(source, node->origin());
            headOnly = false;
        }
        if (!span.valid) {
            continue;
        }
        // An exported value is written `export let ...` in its source: its declaration's origin
        // starts at `let`, and its row's range starts at the `export` keyword, so the row names
        // the declaration the source writes and a reader reads the range as it stands.
        if (!headOnly && first->kind == camel::compile::NameKind::Value && !first->pass) {
            bool exported = false;
            for (const camel::compile::name::Declaration *declaration : group) {
                const auto form = exportFormOf.find(declaration->name);
                exported = exported || (form != exportFormOf.end() &&
                                        form->second != camel::compile::name::ExportForm::None);
            }
            if (exported) {
                extendToExportKeyword(source, span);
            }
        }
        // The slice the reader parses the declaration from: the declaration's text begins at the
        // row's span start and runs to the end the syntax tree gives the declaration. A function
        // row's span names its head, and its slice adds the body the declaration writes.
        std::size_t sliceEnd = span.end;
        if (headOnly) {
            const SourceChunk whole = chunkOfOrigin(source, node->origin());
            if (whole.valid) {
                sliceEnd = whole.end;
            }
        }
        std::string text = textOfChunk(source, span);
        if (headOnly) {
            text = trimmedRight(std::move(text));
        }
        if (text.empty()) {
            continue;
        }
        std::string kind = nameKindWord(first->kind);
        bool ruleRow     = false;
        if (first->pass) {
            kind = "pass";
        } else if (
            first->kind == camel::compile::NameKind::Value && load && holdsRule(node) &&
            !names->decoratedNames.contains(first->name)) {
            kind    = "rule";
            ruleRow = true;
        }
        // A rule's declaration row is not a rule fact. A plain or `const` rule writes its value
        // and its sides as separate functions, so `holdsRule` is false and the row stays
        // `kind=value`; a `with` rule writes the function binding its parameters, so its row is
        // `kind=function`. Both keep load=0 and stay pending rows. The rule's identity travels in
        // UnitRecord::rules and its `Match` shape in UnitRecord::shapes; `ruleRecordDetail` checks
        // the identity on readback. Do not record these rows as `kind=rule`: no reader knows it.
        // A template and a rule are hashed by their raw source text: the positions a template's
        // instance records and a rule's sides have are relative to their declaration, and a row
        // hash that dropped spacing would let a cached instance keep an offset the source no
        // longer has (units.cn.md 4.2). Every other declaration's positions are
        // absolute, so its text is hashed by its token sequence, without comments or spacing.
        const bool rawText = kind == "generic" || ruleRow;
        const std::string textHash =
            rawText ? camel::utils::sha256Hex(text) : canonicalTextHash(text);

        // A top-level value's fingerprint text is its type, unless its initializer is a
        // compile-time constant a caller folds in -- one the interface exposes, exported or reached
        // by an exported generic or registered at load; the text a reader parses is the whole
        // declaration. The type is known only once the value is built, which is after the declared
        // interface is frozen; the declared interface names no hash for a value then (`none`), so a
        // changed initializer moves no declared fingerprint, and the settled interface names the
        // type's hash. A constant a closure in the unit captures is not one a caller folds in, so a
        // changed initializer moves neither the declared nor the settled interface.
        std::string hash    = textHash;
        const bool valueRow = first->kind == camel::compile::NameKind::Value && !ruleRow;
        if (valueRow) {
            hash = "none";
            if (settled && unit.nodeScope != nullptr) {
                bool built    = true;
                bool constant = false;
                std::vector<std::string> types;
                for (const std::string &name : rowNames) {
                    const auto at = unit.values.find(name);
                    if (at == unit.values.end() || at->second == nullptr) {
                        built = false;
                        break;
                    }
                    const std::optional<node_handle_t> bound = unit.nodeScope->get(name, false);
                    if (!bound.has_value() || at->second->state != BuildState::Built) {
                        built = false;
                        break;
                    }
                    camel::core::type::Type *type =
                        camel::core::type::valueTypeOf(nodeTypeOf(*bound));
                    std::string encoded;
                    std::string typeDetail;
                    if (type == nullptr ||
                        !camel::core::type::encodeStableType(type, encoded, typeDetail)) {
                        built = false;
                        break;
                    }
                    if (constantOfNode(*bound) != nullptr) {
                        constant = true;
                    }
                    types.push_back(name + ":" + hexOfBytes(encoded));
                }
                if (built) {
                    const std::string typeText = joinLines(types, ";");
                    hash =
                        (constant && callerVisible) ? textHash : camel::utils::sha256Hex(typeText);
                    // The inferred type is a fact a caller reads: it is recorded for a value the
                    // interface exposes. A private value a closure in the unit captures is
                    // catalogue text, its initializer's text no part of the interface.
                    if (callerVisible) {
                        facts.inferred.push_back(
                            "value " + rowKey(joinLines(rowNames, ","), kind, textHash) +
                            " types=" + typeText);
                    }
                }
            }
        }

        // The block the declaration is written in and the `using namespace` in force for it: the
        // scope a reader writes the declaration back into (units.cn.md 4.3). The block is the
        // path of the enclosing namespace blocks, whatever the name says; for a function the
        // record carries them, its own node being the function the record stands for.
        std::string ns;
        if (const std::vector<std::string> *path = unit.tree->blockNamespaceOf(node);
            path != nullptr) {
            ns = joinLines(*path, "::");
        }
        std::string usings;
        const std::vector<Reference> *usingList = unit.tree->scopeUsingsOf(node);
        if (usingList == nullptr) {
            usingList = unit.tree->usingsOf(node);
        }
        if (usingList != nullptr) {
            const std::vector<Reference> &list = *usingList;
            std::vector<std::string> written;
            for (const auto &reference : list) {
                const std::string text = reference.toString();
                if (std::find(written.begin(), written.end(), text) == written.end()) {
                    written.push_back(text);
                }
            }
            usings = joinLines(written, ";");
        }

        // The facts a native declaration's row states: the URI its `from` clause names, the index
        // of the signature it writes (its closed form, the one the declaration check and the
        // checker's candidate hold) in the unit's type table, the counts of the call form a call
        // of it states, and the defaults its parameters write. The signature is not written as
        // text: the row names its entry in the table a body's types are written in, so a reader
        // that has the table and its stable description needs no type text of the row. A signature
        // naming this program's types is read with the table the unit stands in (`sigctx`): the
        // reader decodes it when it reads the row, where the unit's own declarations and its
        // imports are in reach. A rule a reader builds from the row publishes the signature with
        // the resources the operator's record states (declareCatalogueNativeOperators), as the
        // source path publishes it.
        // A row whose declaration the statement cannot be made for stays a plain one and is
        // parsed: a signature the stable grammar cannot state (a deferred type function call, a
        // result the description has no tag for), a declaration with a condition (a rule the
        // reader would install without one), a default that is not a constant the row states, an
        // operator whose tag grants permissions or declares a macro, and a URI that names a
        // pattern or carries a space. A generic declaration's signature is written over the type
        // variables its head names: the description states them, and a reader's own table holds
        // the same variable, so the row is the declaration's open signature too.
        std::string factFields;
        if ((kind == "operator" || kind == "pass") && rowNames.size() == 1 && node != nullptr &&
            node->type() == camel::compile::gct::NodeKind::DECL && node->nativeDeclaration()) {
            camel::core::type::FunctionType *funcType =
                camel::core::type::asFunctionType(declarationTypeOf(node));
            // A declaration head is built as an open signature while its result is being decided;
            // its closed form is the signature the declaration states, and the signature a rule is
            // held to.
            camel::core::type::FunctionType *described =
                funcType != nullptr && funcType->hasExitType()
                    ? camel::core::type::asFunctionType(funcType->closed())
                    : nullptr;
            std::string defaultFact;
            std::string uri;
            bool usable = described != nullptr && typeTable != nullptr &&
                          unit.tree->whenOf(node) == nullptr &&
                          defaultFactsOf(unit.tree->parameterDefaultsOf(node), defaultFact);
            if (usable) {
                const auto named = nativeOperatorUri(node);
                uri    = named.has_value()
                             ? *named
                             : camel::compile::name::moduleQualifiedKey(*unit.module, node->name());
                usable = !uri.empty() && uri.find('*') == std::string::npos &&
                         uri.find(' ') == std::string::npos;
            }
            // The row states the signature the declaration writes, the one the declaration check
            // and the checker's candidate hold. A rule a reader builds from the row publishes the
            // operator's record's resources over it (declareCatalogueNativeOperators), the
            // signature declareNativeOperator publishes from the source declaration.
            if (usable && kind == "operator") {
                try {
                    const TagFacts tagFacts = tagFactsOf(node, camel::core::tag::Func);
                    usable = tagFacts.permissions == 0 &&
                             !camel::core::tag::declaresMacro(tagFacts.declaration);
                } catch (const std::exception &) {
                    // A declaration already read: a tag it cannot take was reported there and this
                    // row is a plain one.
                    usable = false;
                }
            }
            // The signature is written by its stable description and read by the unit's reader with
            // no declaration table when every type it names is a built-in: such a row is a fact of
            // the record itself. A signature naming a type of this program is read with the unit's
            // table and the declarations the unit stands in (sigctx); it is decoded while the row
            // is read, so the row carries the same signature the source declaration states.
            bool contextSignature = false;
            if (usable) {
                std::string encoded;
                std::string encodeDetail;
                camel::core::type::Type *decoded = nullptr;
                std::string decodeDetail;
                if (camel::core::type::encodeStableType(described, encoded, encodeDetail)) {
                    if (camel::core::type::decodeStableType(
                            encoded,
                            decoded,
                            decodeDetail,
                            nullptr) &&
                        decoded != nullptr && decoded->toString() == described->toString()) {
                        usable = true;
                    } else {
                        decoded = nullptr;
                        decodeDetail.clear();
                        if (!factsTypeContext) {
                            factsTypeContext = stableTypeContext();
                        }
                        contextSignature = camel::core::type::decodeStableType(
                                               encoded,
                                               decoded,
                                               decodeDetail,
                                               &*factsTypeContext) &&
                                           decoded != nullptr &&
                                           decoded->toString() == described->toString();
                        usable           = contextSignature;
                    }
                } else {
                    usable = false;
                }
            }
            std::uint32_t sigIndex = 0;
            if (usable) {
                std::string why;
                if (!typeTable->indexOf(described->typeId(), sigIndex, why) || sigIndex == 0) {
                    usable = false;
                }
            }
            if (usable) {
                factFields = " uri=" + uri + " sig=" + std::to_string(sigIndex);
                if (contextSignature) {
                    factFields += " sigctx=1";
                }
                if (kind == "operator") {
                    factFields += " arity=" + std::to_string(described->normTypesCount()) +
                                  " with=" + std::to_string(described->withTypesCount());
                }
                if (defaultFact != "-") {
                    factFields += " def=" + defaultFact;
                }
            }
        }
        // The facts of an ordinary declaration: a non-generic function's signature entry, a type's
        // structure (or the name of the native type it is), a top-level value's type and scalar
        // constant. A declaration whose row does not state it completely stays a plain row and is
        // parsed from its text: a declaration under a tag or in a namespace block that writes one,
        // a condition or a default argument, a signature or type the stable description does not
        // decode again, a constant that is not a scalar, and every generic, which is its template.
        const bool tagged = unitHasTagScopes || !exactlyNamed(node);
        if (factFields.empty() && rowNames.size() == 1 && node != nullptr && !tagged) {
            camel::core::type::Type *declaredType = declarationTypeOf(node);
            if (kind == "function" && node->type() == camel::compile::gct::NodeKind::DECL &&
                node->isFunc() && !node->nativeDeclaration() && declaredType != nullptr) {
                camel::core::type::FunctionType *funcType =
                    camel::core::type::asFunctionType(declaredType);
                // The signature the declaration states is the closed form of its head; a head
                // whose result it does not state yet has no closed form to record.
                camel::core::type::FunctionType *described =
                    funcType != nullptr && funcType->hasExitType()
                        ? camel::core::type::asFunctionType(funcType->closed())
                        : nullptr;
                const auto *defaults = unit.tree->parameterDefaultsOf(node);
                // The defaults are aligned with the parameters: an entry whose expression is null
                // is a parameter that writes no default, and a default the declaration writes is
                // an expression the rows would have to carry.
                const bool usable = described != nullptr && unit.tree->whenOf(node) == nullptr &&
                                    !writesParameterDefault(defaults) &&
                                    !camel::core::type::containsTypeVar(described);
                std::uint32_t sigIndex = 0;
                if (usable && typeEntry(described, sigIndex)) {
                    factFields = " sig=" + std::to_string(sigIndex);
                    // The kernel the declaration resolved (units.cn.md 4.1, design principles
                    // 8.8): the row states the kernel's name, its URI, its signature and the
                    // module that declares it, and whether its rule is the function's executor. A
                    // kernel rule with no fixed signature states no signature: the row is then
                    // plain, and the unit is declared from its source or its rows rather than
                    // from its facts.
                    if (const ImplKernelDeclaration *kernel = kernelOf(node); kernel != nullptr) {
                        std::uint32_t kernelSigIndex = 0;
                        if (kernel->signature == nullptr || kernel->declaringModule.empty() ||
                            !typeEntry(kernel->signature, kernelSigIndex)) {
                            factFields.clear();
                        } else {
                            factFields += " impl=" + kernel->kernel + " impluri=" + kernel->uri +
                                          " implsig=" + std::to_string(kernelSigIndex) +
                                          " implmod=" + kernel->declaringModule +
                                          " implrun=" + (kernel->executor ? "1" : "0");
                        }
                    }
                }
            } else if (
                kind == "type" && node->type() == camel::compile::gct::NodeKind::DECL &&
                !node->isFunc() && !node->nativeDeclaration() && declaredType != nullptr) {
                const auto *fieldTags = unit.tree->fieldTagUsesOf(node);
                const bool usable     = fieldTags == nullptr || fieldTags->empty();
                const auto local      = unit.typeDecls.find(Reference(node->name()));
                const bool localType =
                    local != unit.typeDecls.end() && local->second == declaredType;
                const auto typeCode = declaredType->code();
                // The name a module registered as its native type is the fact of that type: the
                // reader takes the type from the registration, not from a structure the written
                // declaration may not have (a native type is anonymous or built elsewhere). This
                // is asked before the structure: a native struct with no name of its own would
                // otherwise take the struct branch and state no fact at all.
                if (usable &&
                    declaredType ==
                        camel::core::type::findNativeType(unit.module->name(), node->name())) {
                    factFields = " native=1";
                } else if (usable && typeCode == camel::core::type::TypeCode::Struct && localType) {
                    auto *structType = static_cast<camel::core::type::StructType *>(declaredType);
                    if (structType->named() && structType->decl() != nullptr &&
                        structType->decl()->module() == unit.module.get() &&
                        !structType->decl()->generic() &&
                        structType->decl()->name() == node->name() &&
                        structType->decl()->defined()) {
                        std::string fields;
                        bool ok = true;
                        for (const auto &[fieldName, fieldType] : structType->decl()->fields()) {
                            std::uint32_t fieldIndex = 0;
                            if (!typeEntry(fieldType, fieldIndex)) {
                                ok = false;
                                break;
                            }
                            if (!fields.empty()) {
                                fields += ',';
                            }
                            fields += fieldName + ":" + std::to_string(fieldIndex);
                        }
                        if (ok) {
                            factFields =
                                " struct=1 fields=" + (fields.empty() ? std::string("-") : fields);
                        }
                    }
                } else if (
                    usable && camel::core::type::asEnumType(declaredType) != nullptr && localType) {
                    auto *enumType = camel::core::type::asEnumType(declaredType);
                    if (enumType->decl() != nullptr &&
                        enumType->decl()->module() == unit.module.get() &&
                        !enumType->decl()->generic() && enumType->decl()->name() == node->name() &&
                        enumType->decl()->defined() && enumType->complete() &&
                        !enumType->pending()) {
                        std::string variants;
                        bool ok = true;
                        for (const auto &variant : enumType->variants()) {
                            std::string item = variant.name;
                            item += ':';
                            item += enumVariantShapeWord(variant.shape);
                            if (variant.shape != camel::core::type::VariantShape::Unit) {
                                item += ':';
                            }
                            for (std::size_t i = 0; i < variant.fieldTypes.size(); ++i) {
                                std::uint32_t fieldIndex = 0;
                                if (!typeEntry(variant.fieldTypes[i], fieldIndex)) {
                                    ok = false;
                                    break;
                                }
                                if (i > 0) {
                                    item += ',';
                                }
                                if (variant.shape == camel::core::type::VariantShape::Struct &&
                                    i < variant.fieldNames.size()) {
                                    item += variant.fieldNames[i] + "=";
                                }
                                item += std::to_string(fieldIndex);
                            }
                            if (!ok) {
                                break;
                            }
                            if (!variants.empty()) {
                                variants += ';';
                            }
                            variants += item;
                        }
                        if (ok) {
                            factFields = " enum=1 variants=" +
                                         (variants.empty() ? std::string("-") : variants);
                        }
                    }
                } else if (usable) {
                    std::uint32_t typeIndex = 0;
                    if (typeEntry(declaredType, typeIndex)) {
                        factFields = " alias=1 type=" + std::to_string(typeIndex);
                    }
                }
            } else if (
                kind == "value" && !load && node->type() == camel::compile::gct::NodeKind::NREF) {
                if (node->size() == 0) {
                    camel::core::type::Type *valueType = unit.tree->nativeValueTypeOf(node);
                    std::uint32_t typeIndex            = 0;
                    if (valueType != nullptr && typeEntry(valueType, typeIndex)) {
                        factFields = " value=1 type=" + std::to_string(typeIndex) + " init=none";
                        if (node->declaresType()) {
                            factFields += " declared=1";
                        }
                    }
                } else if (
                    node->size() == 1 && node->at(0) != nullptr &&
                    node->at(0)->type() == camel::compile::gct::NodeKind::DATA &&
                    node->at(0)->data() != nullptr) {
                    camel::core::type::Type *valueType = node->at(0)->data()->type();
                    const std::string dataFact = valueDataFact(node->at(0)->data(), typeEntry);
                    std::uint32_t typeIndex    = 0;
                    if (!dataFact.empty() && typeEntry(valueType, typeIndex)) {
                        factFields =
                            " value=1 type=" + std::to_string(typeIndex) + " data=" + dataFact;
                        if (node->declaresType()) {
                            factFields += " declared=1";
                        }
                    }
                }
            }
        }
        std::string row = "decl names=" + joinLines(rowNames, ",") + " kind=" + kind +
                          " forms=" + joinLines(forms, ",") +
                          " span=" + std::to_string(span.start) + ":" + std::to_string(span.end) +
                          " slice=" + std::to_string(span.start) + ":" + std::to_string(sliceEnd) +
                          " hash=" + hash + " text=" + textHash +
                          " ns=" + (ns.empty() ? std::string("-") : ns) +
                          " using=" + (usings.empty() ? std::string("-") : usings) +
                          " load=" + (load ? "1" : "0") + factFields;
        writtenRows.push_back({std::move(row), text, kind, rowNames, span.start, span.end});
    }

    // The tag and resource declarations of the module: each lowers to no node, so its row comes
    // from the name, span and namespace the GCT build recorded for it, and its export form from
    // the export list the name table read. Their rows follow the declarations, each kind in
    // declaration order; a rebuilt unit's GCT build registers them in the same two prepasses and
    // records them in the same order, so the rows it derives are the rows here.
    const auto addAuxRow = [&](const camel::compile::gct::DeclaredAux &declared,
                               const char *kindWord) {
        const SourceChunk span = chunkOfOrigin(source, declared.origin);
        if (!span.valid) {
            return;
        }
        const std::string text = textOfChunk(source, span);
        if (text.empty()) {
            return;
        }
        const std::string textHash = canonicalTextHash(text);
        const auto form            = exportFormOf.find(declared.name);
        const std::string rowForm =
            declared.name + ":" +
            std::string(exportFormWord(
                form == exportFormOf.end() ? camel::compile::name::ExportForm::None
                                           : form->second));
        const std::string ns = joinLines(declared.namespacePath, "::");
        const auto listOrDash = [](const std::vector<std::string> &items) {
            return items.empty() ? std::string("-") : joinLines(items, ",");
        };
        // The facts the row states after its text and scope: a tag's places it applies to, its
        // parameters with the kind each resolves to (a Value one names the entry of its type in
        // the unit's type table, 1 based, the same table a signature index names), its type
        // parameters, the function type parameters its condition selects, its aliases and its
        // condition; a resource's modifiers and the members of its group. The written type text
        // is not stated: a reader renders a Value parameter's type from the table entry. A
        // declaration whose facts cannot be stated -- a Value type the stable grammar cannot
        // state or the table cannot hold -- writes a plain row, which a reader parses from its
        // span.
        std::string auxFacts;
        bool statable = true;
        if (std::string_view(kindWord) == "tag") {
            std::string on;
            for (int bit = 0; bit < 5; ++bit) {
                const auto position = static_cast<camel::core::tag::Position>(1u << bit);
                if ((declared.tagOn & static_cast<std::uint8_t>(position)) == 0) {
                    continue;
                }
                if (!on.empty()) {
                    on += ",";
                }
                on += std::string(camel::core::tag::positionName(position));
            }
            std::string params;
            for (const camel::compile::gct::DeclaredAuxParam &param : declared.tagParams) {
                if (!params.empty()) {
                    params += ";";
                }
                params += param.name + ":" + tagParamKindWord(param.type.kind);
                if (param.type.kind != camel::core::tag::ParamTypeKind::Value) {
                    continue;
                }
                std::string encoded;
                std::string detail;
                std::uint32_t index              = 0;
                camel::core::type::Type *decoded = nullptr;
                if (param.type.type == nullptr || typeTable == nullptr ||
                    !camel::core::type::encodeStableType(param.type.type, encoded, detail) ||
                    !camel::core::type::decodeStableType(encoded, decoded, detail, nullptr) ||
                    decoded == nullptr ||
                    !typeTable->indexOf(param.type.type->typeId(), index, detail) || index == 0) {
                    statable = false;
                    break;
                }
                params += ":" + std::to_string(index);
            }
            if (statable) {
                auxFacts = " on=" + (on.empty() ? std::string("-") : on) +
                           " params=" + (params.empty() ? std::string("-") : params) +
                           " typeparams=" + listOrDash(declared.tagTypeParams) +
                           " fparams=" + listOrDash(declared.tagFunctionTypeParams) +
                           " aliases=" + listOrDash(declared.tagAliases);
                if (!declared.tagWhen.empty()) {
                    auxFacts += " when=" + hexOfBytes(declared.tagWhen) + " whenroot=0";
                }
            }
        } else {
            std::string mods;
            for (std::size_t i = 0; i < camel::parse::ast::kResourceModifierCount; ++i) {
                if (!declared.resourceModifiers.hasModifier(i)) {
                    continue;
                }
                if (!mods.empty()) {
                    mods += ",";
                }
                mods += std::string(camel::parse::ast::kResourceModifierWords[i]);
            }
            auxFacts = " mods=" + (mods.empty() ? std::string("-") : mods) +
                       " members=" + listOrDash(declared.resourceMembers);
        }
        writtenRows.push_back(
            {"decl names=" + declared.name + " kind=" + kindWord + " forms=" + rowForm +
                 " span=" + std::to_string(span.start) + ":" + std::to_string(span.end) +
                 " slice=" + std::to_string(span.start) + ":" + std::to_string(span.end) +
                 " hash=" + textHash + " text=" + textHash +
                 " ns=" + (ns.empty() ? std::string("-") : ns) + " using=- load=0" + auxFacts,
             text,
             kindWord,
             {declared.name},
             span.start,
             span.end});
    };
    for (const camel::compile::gct::DeclaredAux &tag : unit.tree->tagDeclarations()) {
        addAuxRow(tag, "tag");
    }
    for (const camel::compile::gct::DeclaredAux &resource : unit.tree->resourceDeclarations()) {
        addAuxRow(resource, "resource");
    }
    // The relations the rows stand in. A declaration's row states the names its text writes: the
    // declarations it names (`deps`), the operators it calls (`calls`) and the kernels its `#impl`
    // tags write (`kernels`). A rule's value row and the side rows its declaration generates state
    // the rule they belong to (`rule`), and a side row the side it is (`side`). A reader takes the
    // pending rows a lookup reads from these stated facts: the names are read once, when the
    // group's text is parsed, and never scanned for relations again.
    {
        // The names a row's text can stand in a relation with: every name a written row holds.
        // The reader narrows a `deps` entry to the declarations a pending lookup can read and
        // reads a row that names a name its group holds with it; a name held by an operator or a
        // pass row is in both, while a call of an operator is a `calls` entry.
        std::unordered_set<std::string> declaredNames;
        std::unordered_set<std::string> callableNames;
        for (const WrittenRow &row : writtenRows) {
            for (const std::string &name : row.names) {
                declaredNames.insert(name);
                if (row.kind == "operator") {
                    callableNames.insert(name);
                }
            }
        }
        std::vector<std::string> ruleOf(writtenRows.size());
        std::vector<std::string> sideOf(writtenRows.size());
        for (std::size_t r = 0; r < writtenRows.size(); ++r) {
            const WrittenRow &row = writtenRows[r];
            for (const std::string &held : row.names) {
                for (const char *side : {"lhs", "rhs", "when"}) {
                    const std::string sideName = held + "__" + side;
                    for (std::size_t s = 0; s < writtenRows.size(); ++s) {
                        const WrittenRow &candidate = writtenRows[s];
                        if (s == r ||
                            (candidate.kind != "function" && candidate.kind != "generic")) {
                            continue;
                        }
                        if (candidate.names.size() != 1 || candidate.names.front() != sideName) {
                            continue;
                        }
                        if (row.start > candidate.start || row.end < candidate.end) {
                            continue;
                        }
                        if (ruleOf[r].empty()) {
                            ruleOf[r] = held;
                        }
                        ruleOf[s] = held;
                        sideOf[s] = side;
                    }
                }
            }
        }
        for (std::size_t r = 0; r < writtenRows.size(); ++r) {
            WrittenRow &row = writtenRows[r];
            std::vector<std::string> deps;
            std::vector<std::string> calls;
            for (const std::string &name : declaredNames) {
                if (declarationTextNames(row.text, name)) {
                    deps.push_back(name);
                }
            }
            for (const std::string &name : callableNames) {
                if (declarationTextCallsName(row.text, name)) {
                    calls.push_back(name);
                }
            }
            std::vector<std::string> kernels = declarationImplKernelNames(row.text);
            std::sort(deps.begin(), deps.end());
            std::sort(calls.begin(), calls.end());
            std::sort(kernels.begin(), kernels.end());
            kernels.erase(std::unique(kernels.begin(), kernels.end()), kernels.end());
            if (!deps.empty()) {
                row.row += " deps=" + joinLines(deps, ",");
            }
            if (!calls.empty()) {
                row.row += " calls=" + joinLines(calls, ",");
            }
            if (!kernels.empty()) {
                row.row += " kernels=" + joinLines(kernels, ",");
            }
            if (!ruleOf[r].empty()) {
                row.row += " rule=" + ruleOf[r];
                if (!sideOf[r].empty()) {
                    row.row += " side=" + sideOf[r];
                }
            }
            facts.rows.push_back(std::move(row.row));
        }
    }
    // The rows a cache read made facts of: the record's rows for them are the unit's declaration
    // surface too, though nothing of their text was parsed, so the interface the unit states
    // carries them as the record wrote them.
    if (const auto stored = program_->catalogueNativeOperators_.find(unit.module.get());
        stored != program_->catalogueNativeOperators_.end()) {
        for (const auto &fact : stored->second) {
            facts.rows.push_back(fact.row);
        }
    }
    // The record's rows the tree did not give: the tags and resources it states as facts and the
    // declarations that are facts of the record alone. The rows the tree gave name the types the
    // unit settled to; a row only the record states is kept as the record wrote it.
    if (const std::vector<std::string> *stored = program_->catalogueStoredRows(*unit.module);
        stored != nullptr) {
        std::set<std::string> keys;
        for (const std::string &row : facts.rows) {
            const std::string key = keyOfRow(row);
            if (!key.empty()) {
                keys.insert(key);
            }
        }
        for (const std::string &row : *stored) {
            const std::string key = keyOfRow(row);
            if (key.empty() || keys.contains(key)) {
                continue;
            }
            keys.insert(key);
            facts.rows.push_back(row);
        }
    }
    return facts;
}

bool Builder::settledInterfaceFacts(
    const ModuleUnit &unit, const std::string &moduleIdentity,
    const std::vector<camel::runtime::GraphId> &declared,
    camel::compile::cache::UnitInterface &iface, std::string &detail) {
    if (!camel::compile::cache::unitInterfaceFromExports(
            *unit.module,
            moduleIdentity,
            exports(),
            declared,
            iface,
            detail)) {
        return false;
    }
    // The templates and the declaration catalogue are the facts the declarations alone state; the
    // facts the function bodies settle to are added after (`functionInterfaceFacts`).
    iface.templates    = templateInterfaceFacts(unit);
    iface.declarations = declarationInterfaceFacts(unit, true);
    return true;
}

void Builder::functionInterfaceFacts(
    const ModuleUnit &unit, const std::vector<camel::compile::cache::UnitGraphEffect> &effects,
    const std::vector<compile_graph_ptr_t> &declaredGraphs,
    const std::vector<std::string> &declaredExitMangles, const std::vector<std::string> &rows,
    std::vector<std::string> &inferred) {
    if (program_ == nullptr || unit.tree == nullptr || context_ == nullptr) {
        return;
    }
    const camel::source::source_context_ptr_t sourceContext = context_->sourceContext();
    if (sourceContext == nullptr) {
        return;
    }
    const camel::source::SourceContext &source = *sourceContext;
    std::set<std::string> keys;
    for (const std::string &row : rows) {
        const std::string key = keyOfRow(row);
        if (!key.empty()) {
            keys.insert(key);
        }
    }
    const auto graphNumber = [](const camel::runtime::GraphId id) {
        return static_cast<std::uint32_t>(camel::runtime::toValue(id));
    };
    for (const auto &declaration : unit.declarations) {
        if (declaration == nullptr || declaration->graph == nullptr ||
            declaration->gct == nullptr) {
            continue;
        }
        const camel::compile::gct::node_ptr_t functionNode = declaration->gct;
        if (functionNode->type() != camel::compile::gct::NodeKind::FUNC ||
            functionNode->size() == 0 || functionNode->at(0) == nullptr) {
            continue;
        }
        std::size_t index = declaredGraphs.size();
        for (std::size_t i = 0; i < declaredGraphs.size(); ++i) {
            if (declaredGraphs[i] != nullptr && graphNumber(declaredGraphs[i]->graphId()) ==
                                                    graphNumber(declaration->graph->graphId())) {
                index = i;
                break;
            }
        }
        if (index >= effects.size() || index >= declaredExitMangles.size()) {
            continue;
        }
        // The row the declaration has is named by the hash of its head text: the span the type
        // node's origin gives, cut before the body's `{`. A function the rules are written as (a
        // rule's side function) has no head of its own in the source: its declaration was made
        // from the rule's text, and its type node keeps no usable origin. Its row names the rule
        // text the function was made from, so the function node's own origin -- the rule's span --
        // is the text to hash.
        SourceChunk head = chunkOfOrigin(source, functionNode->at(0)->origin());
        if (!head.valid) {
            head = chunkOfOrigin(source, functionNode->origin());
        }
        if (!head.valid) {
            continue;
        }
        const std::string text = trimmedRight(textOfChunk(source, head));
        if (text.empty()) {
            continue;
        }
        const std::string names =
            !declaration->names.empty() ? declaration->names.front() : functionNode->name();
        const std::string key = rowKey(names, "function", canonicalTextHash(text));
        if (!keys.contains(key)) {
            continue;
        }
        const camel::compile::cache::UnitGraphEffect &effect = effects[index];
        const std::string resourceHex                        = hexOfBytes(effect.resources);
        std::string line =
            "fn " + key + " resources=" + (resourceHex.empty() ? std::string("-") : resourceHex) +
            " arrange=" + (effect.freelyArranged ? "1" : "0") +
            " alias=" + (effect.result.empty() ? std::string("-") : hexOfBytes(effect.result)) +
            " allocates=" +
            (effect.allocates.empty() ? std::string("-") : hexOfBytes(effect.allocates)) +
            " atomic=" + (effect.reachesAtomic ? "1" : "0");
        const camel::core::type::FunctionType *type = declaration->graph->funcType();
        if (type != nullptr && declaredExitMangles[index].empty() && type->hasExitType() &&
            type->exitType() != nullptr) {
            std::string exitBytes;
            std::string exitDetail;
            if (camel::core::type::encodeStableType(type->exitType(), exitBytes, exitDetail)) {
                line += " result=" + hexOfBytes(exitBytes);
            }
        }
        std::vector<std::string> used;
        for (const std::string_view name : declaration->graph->captureNames()) {
            if (!name.empty()) {
                used.emplace_back(name);
            }
        }
        std::sort(used.begin(), used.end());
        used.erase(std::unique(used.begin(), used.end()), used.end());
        if (!used.empty()) {
            line += " uses=" + joinLines(used, ";");
        }
        inferred.push_back(std::move(line));
    }
}

} // namespace camel::compile::gir
