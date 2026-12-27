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
#include "camel/core/source/manager.h"
#include "camel/core/type/composite/tuple.h"
#include "camel/core/type/stable.h"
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

} // namespace

camel::compile::cache::UnitDeclarations
Builder::declarationInterfaceFacts(const ModuleUnit &unit, bool settled) {
    camel::compile::cache::UnitDeclarations facts;
    if (program_ == nullptr || unit.module == nullptr || unit.tree == nullptr ||
        context_ == nullptr) {
        return facts;
    }
    const camel::compile::name::ModuleNames *names = nameTableFor(*unit.module);
    const camel::source::source_context_ptr_t sourceContext = context_->sourceContext();
    const camel::compile::gct::node_ptr_t root              = unit.tree->root();
    if (names == nullptr || sourceContext == nullptr || root == nullptr) {
        return facts;
    }
    const camel::source::SourceContext &source = *sourceContext;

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
            const camel::core::type::Type *type = child->at(0)->dataType();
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

        // A prelude declaration of a built-in operator that exports nothing (`name:skip`): the
        // row carries the facts the declaration gives the rule -- the URI its `from` clause names,
        // the signature with its resources (`encodeStableType`), and the operand counts a call form
        // states -- so a cache read can give the declaration its rule without parsing it. Whether
        // the declaration claims a rule of the built-in group or is a rule of the module's own
        // group depends on the rules that group holds when the declaration is read, not on
        // anything written here, so the row states both the name and the URI and the reader
        // decides. A field is written only when the encoded signature decodes without a program's
        // type context and reads back as the same type: a reader that never asks for the signature
        // then needs nothing from the program, and a row that does not qualify stays a plain one
        // and is parsed.
        std::string factFields;
        const bool preludeUnit = context_ != nullptr && context_->preludeModule() != nullptr &&
                                 context_->preludeModule().get() == unit.module.get();
        if (kind == "operator" && rowNames.size() == 1 && node != nullptr &&
            node->type() == camel::compile::gct::NodeKind::DECL && node->nativeDeclaration() &&
            preludeUnit) {
            const auto form    = exportFormOf.find(rowNames.front());
            const bool skipped = forms.size() == 1 && forms.front() == rowNames.front() + ":skip" &&
                                 form != exportFormOf.end() &&
                                 form->second == camel::compile::name::ExportForm::Skip;
            camel::core::type::FunctionType *funcType =
                node->size() > 0 && node->at(0) != nullptr
                    ? camel::core::type::asFunctionType(node->at(0)->dataType())
                    : nullptr;
            // A declaration head is built as an open signature while its result is being decided;
            // its closed form is the signature the declaration states, and the signature a rule is
            // held to.
            camel::core::type::FunctionType *described =
                funcType != nullptr && funcType->hasExitType()
                    ? camel::core::type::asFunctionType(funcType->closed())
                    : nullptr;
            if (skipped && described != nullptr) {
                try {
                    const TagFacts tagFacts = tagFactsOf(node, camel::core::tag::Func);
                    const auto uri          = nativeOperatorUri(node);
                    if (tagFacts.permissions == 0 &&
                        !camel::core::tag::declaresMacro(tagFacts.declaration) && uri.has_value() &&
                        uri->find('*') == std::string::npos &&
                        uri->find(' ') == std::string::npos) {
                        std::string encoded;
                        std::string encodedDetail;
                        camel::core::type::Type *decoded = nullptr;
                        std::string decodedDetail;
                        if (camel::core::type::encodeStableType(
                                described,
                                encoded,
                                encodedDetail) &&
                            camel::core::type::decodeStableType(
                                encoded,
                                decoded,
                                decodedDetail,
                                nullptr) &&
                            decoded != nullptr && decoded->toString() == described->toString()) {
                            factFields = " uri=" + *uri + " sig=" + hexOfBytes(encoded) +
                                         " arity=" + std::to_string(described->normTypesCount()) +
                                         " with=" + std::to_string(described->withTypesCount());
                        }
                    }
                } catch (const std::exception &) {
                    // A declaration already read: a tag it cannot take was reported there and this
                    // row is a plain one.
                }
            }
        }
        std::string row = "decl names=" + joinLines(rowNames, ",") + " kind=" + kind +
                          " forms=" + joinLines(forms, ",") +
                          " span=" + std::to_string(span.start) + ":" + std::to_string(span.end) +
                          " hash=" + hash + " text=" + textHash +
                          " ns=" + (ns.empty() ? std::string("-") : ns) +
                          " using=" + (usings.empty() ? std::string("-") : usings) +
                          " load=" + (load ? "1" : "0") + factFields;
        facts.rows.push_back(std::move(row));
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
        facts.rows.push_back(
            "decl names=" + declared.name + " kind=" + kindWord + " forms=" + rowForm +
            " span=" + std::to_string(span.start) + ":" + std::to_string(span.end) +
            " hash=" + textHash + " text=" + textHash +
            " ns=" + (ns.empty() ? std::string("-") : ns) + " using=- load=0");
    };
    for (const camel::compile::gct::DeclaredAux &tag : unit.tree->tagDeclarations()) {
        addAuxRow(tag, "tag");
    }
    for (const camel::compile::gct::DeclaredAux &resource : unit.tree->resourceDeclarations()) {
        addAuxRow(resource, "resource");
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
    return facts;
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
        // node's origin gives, cut before the body's `{`.
        const SourceChunk head = chunkOfOrigin(source, functionNode->at(0)->origin());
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
        std::string line = "fn " + key +
                           " resources=" + (resourceHex.empty() ? std::string("-") : resourceHex) +
                           " arrange=" + (effect.freelyArranged ? "1" : "0");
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
