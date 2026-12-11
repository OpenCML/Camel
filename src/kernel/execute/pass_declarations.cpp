// Copyright (c) the OpenCML Organization
// SPDX-License-Identifier: MIT

#include "pass_declarations.h"

#include "camel/core/error/diagnostics.h"
#include "camel/core/module/compiler_service.h"
#include "camel/core/operator_table.h"
#include "camel/core/source/manager.h"
#include "camel/utils/path.h"

#include <algorithm>
#include <cctype>
#include <filesystem>
#include <format>
#include <map>
#include <memory>
#include <mutex>

namespace camel::execute::detail {

namespace {

/// The file a module's declarations are in, when the module resolves to one: the file the name
/// stands for, as the loader resolves it (`Context::getModulePath`, design principles 10.2) -- the
/// importing module's own directory first, and for a name the pipeline resolves from the entry
/// program that is the entry program's own directory, then the module roots, then the standard
/// library. A module is a file, and a pass's parameters are the declaration's `with` list in that
/// file, so the pipeline and the load read one file and not two that happen to agree today. Asked
/// for the module the pipeline names from the entry program (`entryModuleNameOf`), which is the one
/// name the roots do not answer: a library pass asks the roots, as it always did.
///
/// A `.cmo` stands for its module and the `.cml` beside it is that module's declaration module
/// (design principles 6.4), which is where the parameters are written.
std::optional<std::string>
resolvedDeclarationFile(const std::string &module, const camel::core::context::context_ptr_t &ctx) {
    if (module.empty() || module.find("::") != std::string::npos || !ctx) {
        return std::nullopt;
    }
    const std::string path = ctx->getModulePath(module);
    if (path.empty()) {
        return std::nullopt;
    }
    std::filesystem::path file = camel::utils::pathFromUtf8(path);
    if (file.extension() != ".cml") {
        file.replace_extension(".cml");
    }
    std::error_code ec;
    if (!std::filesystem::is_regular_file(file, ec) || ec) {
        return std::nullopt;
    }
    return camel::utils::pathToUtf8(file);
}

/// The files a declaration of `module` could be in, as the file system writes them. A module root
/// is Camel text (UTF-8, design principles 11.1), so it meets the file system through
/// `camel::utils::pathFromUtf8` and not through `std::filesystem::path`'s narrow constructor: that
/// one decodes the bytes in the process code page, and a root outside it then names a file that
/// does not exist -- the search "found" nothing while every candidate the message printed looked
/// right.
///
/// This is the report's answer to "where was it looked for" (`moduleDeclarationCandidates`), and
/// the fallback of the lookup below for a name that resolves to no module file at all. The entry
/// program's own directory is a candidate in the one case the roots cannot answer: the module the
/// pipeline names from the entry program (`entryModuleNameOf`), whose file is the entry program and
/// whose directory is deliberately not a module root (design principles 10.2). For every other
/// module this is the list it always was, in the order it always had.
std::vector<std::filesystem::path> declarationCandidatesFor(
    const std::string &module, const camel::core::context::context_ptr_t &ctx) {
    std::vector<std::filesystem::path> candidates;
    if (module.empty() || module.find("::") != std::string::npos || !ctx) {
        return candidates;
    }
    const std::filesystem::path file = camel::utils::pathFromUtf8(module + ".cml");
    if (module == entryModuleNameOf(ctx)) {
        if (const std::string &entryDir = ctx->entryDir(); !entryDir.empty()) {
            candidates.push_back(camel::utils::pathFromUtf8(entryDir) / file);
        }
    }
    for (const auto &root : ctx->searchPaths()) {
        if (root.empty()) {
            continue;
        }
        const std::filesystem::path base = camel::utils::pathFromUtf8(root);
        for (const auto &candidate :
             {base / file, base / module / file, base / "stdlib" / file}) {
            candidates.push_back(candidate);
        }
    }
    return candidates;
}

/// The file the declarations of `module` are in, or empty when nothing names one. A pass resolves
/// through this for every word of the pass list: a module the entry program declares is asked the
/// loader's way first (`resolvedDeclarationFile`: the file the name stands for, design principles
/// 10.2 and 6.4), because the entry program's directory is not a module root and no root can name
/// it; then the roots as the report lists them, and each search builds the candidate paths and asks
/// the file system about them, so a search that found its file is kept, under the module and the
/// directories it searched. A module that is not the entry program's is asked the roots first, as
/// it always was: a lookup that found its file keeps finding it in the same place, and nothing
/// about a library pass moves. A search that found nothing is made again: a file may be written
/// after the question was first asked.
std::string declarationPathFor(
    const std::string &module, const camel::core::context::context_ptr_t &ctx) {
    static std::mutex mutex;
    static std::map<std::string, std::string> found;
    std::string key = module;
    if (ctx) {
        key += '\n';
        key += ctx->entryDir();
        for (const auto &root : ctx->searchPaths()) {
            key += '\n';
            key += root;
        }
    }
    {
        const std::lock_guard lock(mutex);
        if (const auto it = found.find(key); it != found.end()) {
            return it->second;
        }
    }
    if (ctx && module == entryModuleNameOf(ctx)) {
        if (auto resolved = resolvedDeclarationFile(module, ctx)) {
            const std::lock_guard lock(mutex);
            found.emplace(key, *resolved);
            return *resolved;
        }
    }
    for (const auto &candidate : declarationCandidatesFor(module, ctx)) {
        std::error_code ec;
        if (std::filesystem::is_regular_file(candidate, ec)) {
            std::string path = camel::utils::pathToUtf8(candidate);
            const std::lock_guard lock(mutex);
            found.emplace(key, path);
            return path;
        }
    }
    return {};
}


/// The one cache: a file is read once, and both answers it can give (its declarations, the reason
/// it has none) come from that one read. Keyed by path, in the order the search found them.
const DeclarationFile *declarationFileOf(
    const std::string &module, const camel::core::context::context_ptr_t &ctx) {
    static std::mutex mutex;
    static std::map<std::string, std::shared_ptr<const DeclarationFile>> cache;
    const std::string path = declarationPathFor(module, ctx);
    if (path.empty()) {
        return nullptr;
    }
    std::lock_guard lock(mutex);
    if (const auto it = cache.find(path); it != cache.end()) {
        return it->second.get();
    }
    // The one installed reader, for the one cache below, as the compiler service published it.
    const camel::core::module::CompilerService *service = camel::core::module::compilerService();
    const PassSourceReader *reader = service == nullptr ? nullptr : service->reader;
    DeclarationFile read;
    if (reader == nullptr) {
        // Only possible before the parse layer has loaded, which is to say never in a program: the
        // sentence is the one every other path gets, and the diagnostic carries it too.
        if (auto sink = ctx->rtmDiags()) {
            camel::core::module::reportNoCompiler(*sink);
        }
        read.problem = DeclarationProblem{
            std::format(
                "its library '{}' does not compile: {}",
                module,
                camel::core::module::noCompilerSentence()),
            std::nullopt};
    } else {
        read = reader->declarationFile(module, path);
    }
    auto stored = std::make_shared<const DeclarationFile>(std::move(read));
    const DeclarationFile *result = stored.get();
    cache.emplace(path, std::move(stored));
    return result;
}

namespace {

} // namespace

const std::vector<PassDeclaration> &declarationsOf(
    const std::string &module, const camel::core::context::context_ptr_t &ctx) {
    static const std::vector<PassDeclaration> none;
    const DeclarationFile *read = declarationFileOf(module, ctx);
    return read == nullptr ? none : read->declarations;
}

bool isIdentifierText(const std::string &text) {
    if (text.empty()) {
        return false;
    }
    return std::all_of(text.begin(), text.end(), [](char c) {
        return std::isalnum(static_cast<unsigned char>(c)) || c == '_';
    });
}

std::string withoutSpaces(const std::string &text) {
    std::string out;
    for (const char c : text) {
        if (!std::isspace(static_cast<unsigned char>(c))) {
            out += c;
        }
    }
    return out;
}

} // namespace

std::string moduleDeclarationPath(
    const std::string &module, const camel::core::context::context_ptr_t &ctx) {
    return declarationPathFor(module, ctx);
}

std::vector<std::string> moduleDeclarationCandidates(
    const std::string &module, const camel::core::context::context_ptr_t &ctx) {
    std::vector<std::string> candidates;
    for (const auto &candidate : declarationCandidatesFor(module, ctx)) {
        candidates.push_back(camel::utils::pathToUtf8(candidate));
    }
    return candidates;
}

const std::vector<PassDeclaration> &passDeclarations(
    const std::string &module, const camel::core::context::context_ptr_t &ctx) {
    return declarationsOf(module, ctx);
}

std::optional<DeclarationProblem> declarationProblem(
    const std::string &module, const camel::core::context::context_ptr_t &ctx) {
    const DeclarationFile *read = declarationFileOf(module, ctx);
    if (read == nullptr) {
        return std::nullopt;
    }
    return read->problem;
}

const PassDeclaration *findPassDeclaration(
    const std::string &module, const std::string &name,
    const camel::core::context::context_ptr_t &ctx) {
    const auto &declarations = declarationsOf(module, ctx);
    for (const auto &declaration : declarations) {
        if (declaration.name == name) {
            return &declaration;
        }
    }
    return nullptr;
}

bool passDeclarationApplies(const PassDeclaration &declaration, std::string &why) {
    if (declaration.when.empty()) {
        return true;
    }
    // The pipeline applies a pass to the program's root function, so `is_function::<F>()` holds
    // there for the declaration's type parameter. Any other condition is refused rather than
    // treated as true: a declaration whose applicability the pipeline cannot show is not a pass.
    const std::string text = withoutSpaces(declaration.when);
    const std::string prefix = "is_function::<";
    if (text.rfind(prefix, 0) == 0 && text.size() > prefix.size() + 3 &&
        text.compare(text.size() - 3, 3, ">()") == 0) {
        const std::string parameter = text.substr(prefix.size(), text.size() - prefix.size() - 3);
        if (isIdentifierText(parameter)) {
            return true;
        }
    }
    why = std::format(
        "its applicability condition `when {}` is not one the pipeline can show to hold for the "
        "program's root function",
        declaration.when);
    return false;
}

std::string entryModuleNameOf(const camel::core::context::context_ptr_t &ctx) {
    if (!ctx) {
        return {};
    }
    const std::string &file = ctx->entryFile();
    return file.empty() ? std::string() : camel::utils::moduleNameOfFile(file);
}

std::optional<ParamProblem> parsePassSpec(const std::string &spec, ParsedSpec &out) {
    const camel::core::module::CompilerService *service = camel::core::module::compilerService();
    const PassSourceReader *reader = service == nullptr ? nullptr : service->reader;
    if (reader == nullptr) {
        out = {};
        ParamProblem problem;
        problem.kind = ParamProblemKind::Syntax;
        problem.text = camel::core::module::noCompilerSentence();
        return problem;
    }
    return reader->specification(spec, out);
}

} // namespace camel::execute::detail