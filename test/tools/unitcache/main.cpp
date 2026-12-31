// Copyright (c) the OpenCML Organization
// SPDX-License-Identifier: MIT

/*
 * camel-unitcache: the module cache's container, written once and read back once.
 *
 * The container is what a compiled unit is cached in (`docs/design/modules/cache.cn.md`):
 * a text header of the keys a unit is valid under, then the unit's record in its own binary
 * format, then the unit's own bytes. A compile in this tree writes the header and the record and,
 * for a unit whose top level
 * holds no values and whose types the stable descriptions can state, the unit's bytes too; the
 * reading a second compile gets is `Hit` when every key agrees and the body loads, and `RecordOnly`
 * when the container carries no body. The unit's own bytes have a format of their own
 * (`unit_body.h`), and `--body` below is the check that writes and reads one.
 *
 * `--self-check` puts one source in a temporary directory, writes the record a compile of it
 * would write, reads the container back, and answers three things: the record that came back is
 * the record that went in, field for field; the warning documents the record carries come back in
 * the order they went in, decode back into the diagnostics the compile made and re-encode to the
 * same documents, because a load must report them as the compile did; and the switch turns both
 * sides off at once, while the entry module is never cached at all.
 *
 * `--read <source>` says what the container beside a source holds, for the check that reads what a
 * real compile wrote. It prints two answers, because they are not the same question: what a *load*
 * would get under the keys this build computes -- `keyunavailable` today, because the imports'
 * interface fingerprints are what parsing the unit says and this build reads the container before
 * the parse -- and the record itself, parsed by `parseUnitRecord` on its own, without asking the
 * keys.
 *
 * `--body` is the unit's own bytes (`unit_body.h`), version 8, with its type table and interface
 * (`unit_interface.h`) and its source-origin table (`unit_origins.h`): one body encoded, decoded
 * and encoded again; its type table read back unchanged; its operator URI table named by its
 * blocks' operator's URI and read back unchanged, and a body whose operator table is empty while
 * its blocks name an operator refused by a load and the operator named; its interface with two
 * overloads of one qualified name decoded and encoded again; a body of version 1 and a body whose
 * interface names another module, a graph outside its own graphs or one signature twice refused; a
 * body whose type table is missing or whose entry is not a stable description refused by a load,
 * naming the table or the entry; its
 * callee table resolved under two numberings of the same program, where the units are named in
 * another order and so get other program numbers; and a container written with the body and read
 * back, which answers `Hit` while a container carrying a version 1 body answers `Unreadable`.
 * A type a C++ module registered under a (module, name) pair is stated by that pair, not by a
 * declaration in a source module: its description reads back as the very type the module
 * registered, writes the same bytes again, and a pair no module registered is refused with the
 * pair named. A tagged tuple is stated by its tag and its payload type: a nullable tuple's bytes
 * stay the ones it had, a fallible tuple has a description at all, and a tuple whose member is a
 * fallible tuple names that member by the member's own form and payload.
 * The bytes round-trip unchanged, the two orders land every callee on the same graph, and the
 * The bytes round-trip unchanged, the two orders land every callee on the same graph, and the
 * container's answer is `Hit`. The same check then compiles a
 * small unit in process, builds its interface from the program's export surface, freezes two of its
 * function graphs into a body, loads them without a root and links them into a target program's
 * root, checks the exports the linked row gained, links a second unit that calls the first through
 * the unit table, and compares the loaded graphs with the source graphs in `std::jgir canonical=true`
 * form. The owner, the callee links and the exports are read directly, because the canonical form
 * does not show any of them. A second fixture exports one namespaced function with two signatures
 * and checks that the export surface yields one entry per signature. Two contexts on two threads
 * compile the same module group, cold and then warm, and both load the same entry program; a
 * second program of its own, compiled in the context that compiled the entry program, exports the
 * library in the order the same program compiled alone does.
 *
 * It writes nothing outside its temporary directory and deletes that directory on the way out.
 */

#include "camel/compile/cache/unit_body_load.h"
#include "camel/compile/cache/unit_cache.h"
#include "camel/compile/cache/unit_interface.h"
#include "camel/compile/cache/unit_link.h"
#include "camel/compile/cache/unit_origins.h"
#include "camel/compile/gir/static_function.h"
#include "camel/compile/module_source.h"
#include "camel/core/context/context.h"
#include "camel/core/error/diagnostics.h"
#include "camel/core/error/diagnostics/messages/semantic.h"
#include "camel/core/module/module.h"
#include "camel/core/module/userdef.h"
#include "camel/core/operator_table.h"
#include "camel/core/rtdata/func.h"
#include "camel/core/source/manager.h"
#include "camel/core/symbol.h"
#include "camel/core/type/composite/tuple.h"
#include "camel/core/type/enum.h"
#include "camel/core/type/native.h"
#include "camel/core/type/stable.h"
#include "camel/graph/graph_view.h"
#include "camel/init.h"
#include "camel/parse/parse.h"
#include "camel/passes/trans/json/gir.h"
#include "camel/runtime/env_table.h"
#include "camel/runtime/graph.h"
#include "camel/runtime/graph_block.h"
#include "camel/runtime/graph_refs.h"
#include "camel/runtime/install.h"
#include "camel/runtime/program.h"
#include "camel/utils/install_layout.h"
#include "camel/utils/path.h"
#include "camel/utils/sha256.h"
// The builder of a program of its own, whose export table the second-program check reads: the
// context keeps the builders it compiled (`Context::programBuildSessions`) and the table is a
// member of the compiler's builder (`Builder::exports`), which no public header names. The order a
// program brings to a module is only kept in that table, so reading it is the one place this tool
// reaches into the compiler's headers (see `exportsOfLastOwnProgram`).
#include "src/compile/src/gir/builder.h"

#include <algorithm>
#include <atomic>
#include <chrono>
#include <cstdint>
#include <cstdlib>
#include <cstring>
#include <exception>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <iterator>
#include <memory>
#include <optional>
#include <span>
#include <sstream>
#include <string>
#include <string_view>
#include <thread>
#include <unordered_map>
#include <utility>
#include <vector>

namespace {

using camel::compile::cache::UnitCacheKeys;
using camel::compile::cache::UnitCacheOutcome;
using camel::compile::cache::UnitCacheReading;
using camel::compile::cache::UnitGraphEffect;
using camel::compile::cache::UnitRecord;
using camel::compile::cache::encodeUnitGraphAllocates;
using camel::compile::cache::encodeUnitGraphResult;

int failures = 0;

void check(bool condition, const std::string &what) {
    std::cout << (condition ? "ok   " : "FAIL ") << what << '\n';
    if (!condition) {
        ++failures;
    }
}

/// Where the check writes: the test runner hands every test a scratch directory in
/// `CAMEL_TEST_TMPDIR`, so a run of the suite leaves nothing in the checkout; outside the runner the
/// system's temporary directory is used, made absolute first, because a relative answer would put the
/// scratch inside whatever directory the tool happened to be started from -- which, under the
/// runner, is the checkout.
std::filesystem::path scratchRoot() {
    std::filesystem::path root;
    const char *fromRunner = std::getenv("CAMEL_TEST_TMPDIR");
    if (fromRunner != nullptr && *fromRunner != '\0') {
        root = camel::utils::pathFromUtf8(fromRunner);
    } else {
        std::error_code error;
        root = std::filesystem::absolute(std::filesystem::temp_directory_path(), error);
    }
    return root / ("camel-unitcache-" + std::to_string(static_cast<std::uint64_t>(
                                         std::chrono::steady_clock::now()
                                             .time_since_epoch()
                                             .count())));
}

/// One source file in `directory`, whose bytes the keys are taken from: the source key compares the
/// size and the time, so the file has to exist for a read to agree about them.
std::string writeSource(const std::filesystem::path &directory) {
    const std::filesystem::path source = directory / "unit_check.cml";
    std::ofstream output(source, std::ios::binary | std::ios::trunc);
    output << "export func unit_check_value() => int { 1 }\n";
    output.close();
    return camel::utils::pathToUtf8(source);
}

/// The warning documents a compile of that source could hand the writer: each the document
/// `Diagnostic::toJson` writes for the diagnostic, one of which holds a character the record's
/// line format has to escape. The first names a place, a suggestion, a note, a related location
/// and a fix; the second has a cause and a message with a percent sign.
std::vector<std::string> warningDocumentsOfTheUnit() {
    using namespace camel::core::error;
    Diagnostic unused;
    unused.type       = DiagType::SemanticDiag;
    unused.specific   = static_cast<std::uint32_t>(SemanticDiag::UnusedAssignedValue);
    unused.severity   = Severity::Warn;
    unused.name       = "SemanticDiag::UnusedAssignedValue";
    unused.message    = "the value assigned to 'x' is never read";
    unused.suggestion = "remove the assignment or read the value";
    unused.stage      = "GIR";
    unused.moduleName = "unit_check";
    unused.modulePath = "unit_check.cml";
    unused.range      = CharRange{{0, 4}, {0, 5}};
    unused.notes      = {"the assignment is here"};
    DiagLabel label;
    label.message = "the name is declared here";
    label.path    = "unit_check.cml";
    label.range   = CharRange{{0, 4}, {0, 5}};
    unused.related.push_back(label);
    DiagFix fix;
    fix.title = "remove the unused assignment";
    DiagEdit edit;
    edit.range       = CharRange{{0, 4}, {0, 5}};
    edit.replacement = "";
    fix.edits.push_back(edit);
    unused.fixes.push_back(fix);

    Diagnostic inlined;
    inlined.type       = DiagType::SemanticDiag;
    inlined.specific   = static_cast<std::uint32_t>(SemanticDiag::UnusedAssignedValue);
    inlined.severity   = Severity::Warn;
    inlined.name       = "SemanticDiag::UnusedAssignedValue";
    inlined.message    = "100% of the body was inlined";
    inlined.moduleName = "unit_check";
    inlined.modulePath = "unit_check.cml";
    inlined.range      = CharRange{{1, 0}, {1, 3}};
    auto cause         = std::make_shared<Diagnostic>();
    cause->type        = DiagType::SemanticDiag;
    cause->specific    = static_cast<std::uint32_t>(SemanticDiag::UnusedAssignedValue);
    cause->severity    = Severity::Warn;
    cause->name        = "SemanticDiag::UnusedAssignedValue";
    cause->message     = "the body is a single expression";
    cause->moduleName  = "unit_check";
    cause->modulePath  = "unit_check.cml";
    cause->range       = CharRange{{1, 0}, {1, 3}};
    inlined.cause      = std::move(cause);
    return {unused.toJson(), inlined.toJson()};
}

/// The record a compile of that source would hand the writer: two top-level segments, three
/// function graphs, two generic instances named the way the page names their key, the two
/// warnings above, and two tag declarations -- one exported tag of a function with a type
/// parameter its condition selects as a function, one alias group the module does not export --
/// so every field a tag row carries has a value, one of each export state. The bodies it stands
/// for are written with it.
UnitRecord recordOfTheUnit() {
    UnitRecord record;
    record.unit                 = "unit_check";
    record.interfaceFingerprint = "sha256:0f1e2d3c4b5a69788796a5b4c3d2e1f0";
    record.topLevelSegments     = 2;
    record.functionGraphs       = 3;
    record.hasBody              = true;
    record.genericInstances     = {"sum<float>", "sum<int>"};
    record.warnings             = warningDocumentsOfTheUnit();
    UnitRecord::TagDecl marked;
    marked.ident              = "marked";
    marked.on                 = 1; // Func
    marked.exported           = true;
    marked.typeParams         = {"F"};
    marked.functionTypeParams = {"F"};
    marked.when               = "is_function::<F>()";
    marked.params.push_back({"rule", "F", 1, ""}); // kind 1: a function parameter
    UnitRecord::TagDecl group;
    group.ident   = "finite_math";
    group.aliases = {"no_nans", "no_infs"}; // qualified names as the page writes them
    record.tags   = {marked, group};
    {
        // Two declared graphs' body facts: one whose result is the second norm operand, allocates
        // nothing and reaches an atomic region, one whose result is fresh, allocates a handle and
        // reaches none. All three are carried by the record's effect entries and come back with
        // them, so the round trip reads the fields the body alone knows
        // (`UnitGraphEffect::result`, `allocates` and `reachesAtomic`).
        UnitGraphEffect aliased;
        aliased.localId        = 0;
        aliased.signature      = "unit_check::(int&, int&) -> int&";
        aliased.freelyArranged = true;
        aliased.reachesAtomic  = true;
        std::string detail;
        encodeUnitGraphResult(
            camel::core::sem::ResultAlias{camel::core::sem::ResultAlias::Kind::View, 1},
            aliased.result,
            detail);
        encodeUnitGraphAllocates(std::nullopt, aliased.allocates, detail);
        UnitGraphEffect fresh;
        fresh.localId        = 1;
        fresh.signature      = "unit_check::(int) -> int&";
        fresh.freelyArranged = false;
        encodeUnitGraphResult(
            camel::core::sem::ResultAlias{camel::core::sem::ResultAlias::Kind::Fresh, 0xFF},
            fresh.result,
            detail);
        encodeUnitGraphAllocates(
            camel::core::sem::Resource{camel::core::sem::ResourceClass::Handle, "state::Ref"},
            fresh.allocates,
            detail);
        record.effects = {std::move(aliased), std::move(fresh)};
    }
    return record;
}

} // namespace

/// The loading half: compile a unit in process, freeze two of its function graphs into one body,
/// load the body into a new program and compare the loaded graphs with the source graphs in the
/// canonical form two graphs are compared in.
void checkLoadedGraphs(const std::filesystem::path &root) {
    std::cout << "== the loading half\n";
    camel::ScopedRuntime runtime;
    camel::boot();
    camel_install_compiler_provider();

    const std::filesystem::path libPath  = root / "unitload_lib.cml";
    const std::filesystem::path mainPath = root / "unitload_main.cml";
    {
        std::ofstream lib(libPath, std::ios::binary | std::ios::trunc);
        lib << "func u_twice(x: int) => int { return x + x }\n"
               "export func u_quad(x: int) => int { return u_twice(u_twice(x)) }\n";
    }
    {
        std::ofstream mainFile(mainPath, std::ios::binary | std::ios::trunc);
        mainFile << "import { u_quad } from unitload_lib\n"
                    "func main() sync { println(u_quad(1)) }\n";
    }

    const std::string libText  = camel::utils::pathToUtf8(libPath);
    const std::string mainText = camel::utils::pathToUtf8(mainPath);
    const std::string entryDir = camel::utils::pathToUtf8(root);
    auto diagnostics = std::make_shared<camel::core::error::Diagnostics>(
        "camel-unitcache", mainText);
    auto parser = std::make_shared<camel::parse::CamelParser>(diagnostics);
    auto context = camel::core::context::Context::create(
        camel::core::context::EntryConfig{
            .entryDir = entryDir,
            .entryFile = mainText,
            .searchPaths = camel::utils::buildModuleSearchPaths(entryDir),
        },
        camel::core::error::DiagsConfig{});
    auto mainModule = std::make_shared<camel::core::module::UserDefinedModule>(
        camel::utils::moduleNameOfFile(mainText), mainText, context, parser);
    context->setMainModule(mainModule);
    std::ifstream sourceFile(mainPath);
    if (!sourceFile) {
        check(false, "the unit's source file can be opened");
        return;
    }
    parser->parse(sourceFile);
    sourceFile.close();
    camel::core::module::compileForLoad(mainModule, camel::core::module::CompileStage::Done);
    if (!mainModule->loaded()) {
        diagnostics->dump(std::cerr, false);
        check(false, "the unit's source compiles");
        return;
    }
    check(true, "the unit's source compiles");

    const camel::runtime::Program *source =
        context->entryProgram(camel::compile::entryProgramAssembly(context));
    const std::vector<camel::runtime::GCGraph *> sourceGraphs = source->graphs();
    for (const camel::runtime::GCGraph *graph : sourceGraphs) {
        std::cout << "source graph " << graph->name() << " (id "
                  << camel::runtime::toValue(graph->id()) << ")\n";
    }
    auto findSourceGraph = [&](std::string_view name) -> camel::runtime::GCGraph * {
        camel::runtime::GCGraph *found = nullptr;
        for (camel::runtime::GCGraph *graph : sourceGraphs) {
            if (graph->name().find(name) == std::string::npos) {
                continue;
            }
            if (found != nullptr) {
                return nullptr;
            }
            found = graph;
        }
        return found;
    };
    camel::runtime::GCGraph *twice = findSourceGraph("u_twice");
    camel::runtime::GCGraph *quad  = findSourceGraph("u_quad");
    check(
        twice != nullptr && quad != nullptr,
        "the source program holds the unit's two function graphs");
    if (twice == nullptr || quad == nullptr || source->root() == nullptr) {
        return;
    }

    const std::vector<camel::runtime::GCGraph *> selected = {twice, quad};
    std::vector<const camel::runtime::GCGraph *> selectedConst = {twice, quad};
    camel::core::type::StableTypeTableWriter typeWriter;
    camel::runtime::GraphBlockEncodeContext encodeContext;
    encodeContext.unitGraphs = std::span<const camel::runtime::GCGraph *const>(
        selectedConst.data(), selectedConst.size());
    encodeContext.unitRoot  = source->root();
    encodeContext.typeTable = &typeWriter;

    // The blocks are frozen the way the writer freezes a unit's: every operator a block names is an
    // entry of the body's operator table, named there by URI, and the block carries the entry's
    // local index.
    std::vector<std::string> operatorUris;
    std::unordered_map<camel::core::OperId, std::uint32_t> operatorIndices;
    const auto &operators = camel::core::OperatorTable::instance();
    encodeContext.operatorIndex = [&](const std::uint32_t id) -> std::optional<std::uint32_t> {
        if (id >= operators.size()) {
            return std::nullopt;
        }
        const auto found = operatorIndices.find(id);
        if (found != operatorIndices.end()) {
            return found->second;
        }
        const std::string_view uri = operators.uri(id);
        if (uri.empty()) {
            return std::nullopt;
        }
        const auto local = static_cast<std::uint32_t>(operatorUris.size());
        operatorUris.emplace_back(uri);
        operatorIndices.emplace(id, local);
        return local;
    };

    std::vector<std::string> blocks;
    bool encodedAll = true;
    for (camel::runtime::GCGraph *graph : selected) {
        const camel::runtime::GraphBlockEncoding encoded =
            camel::runtime::encodeGraphBlock(*graph, encodeContext);
        if (!encoded.encoded) {
            std::cout << "     encode of " << graph->name() << " said: " << encoded.detail << '\n';
            encodedAll = false;
            break;
        }
        blocks.push_back(encoded.bytes);
    }
    check(
        encodedAll,
        "the unit's two function graphs freeze into graph blocks");
    if (!encodedAll) {
        return;
    }

    // The same two graphs frozen as bare blocks: their operators are the writing process's own ids,
    // as an encoder with no `operatorIndex` writes them. The negative load below pairs these blocks
    // with an empty operator table and reads the refusal.
    std::vector<std::string> bareBlocks;
    {
        camel::core::type::StableTypeTableWriter bareTypeWriter;
        camel::runtime::GraphBlockEncodeContext bareContext = encodeContext;
        bareContext.typeTable     = &bareTypeWriter;
        bareContext.operatorIndex = nullptr;
        for (camel::runtime::GCGraph *graph : selected) {
            const camel::runtime::GraphBlockEncoding encoded =
                camel::runtime::encodeGraphBlock(*graph, bareContext);
            if (!encoded.encoded) {
                std::cout << "     bare encode of " << graph->name() << " said: " << encoded.detail
                          << '\n';
                return;
            }
            bareBlocks.push_back(encoded.bytes);
        }
    }

    camel::compile::cache::UnitBody body;
    body.segmentCount  = 1;
    body.typeTable     = typeWriter.entries();
    body.operatorTable = operatorUris;
    bool allCalleesLocal = true;
    for (std::size_t i = 0; i < selected.size(); ++i) {
        camel::compile::cache::UnitBodyGraph unitGraph;
        unitGraph.localId = static_cast<std::uint32_t>(i);
        unitGraph.segment = 0;
        unitGraph.block   = blocks[i];
        for (std::size_t r = 0; r < selected[i]->refs().size(); ++r) {
            if (selected[i]->isNamedRef(r)) {
                unitGraph.callees.push_back(
                    {false,
                     0,
                     0,
                     0u,
                     "",
                     std::string(camel::core::symbolText(selected[i]->refName(r)))});
                continue;
            }
            const camel::runtime::GCGraph *held = selected[i]->refs()[r];
            const camel::runtime::GraphId callee =
                held != nullptr ? held->id() : camel::runtime::kInvalidGraphId;
            std::size_t local = selected.size();
            for (std::size_t j = 0; j < selected.size(); ++j) {
                if (selected[j]->id() == callee) {
                    local = j;
                    break;
                }
            }
            if (local == selected.size()) {
                std::cout << "     graph " << selected[i]->name() << " refers to graph "
                          << camel::runtime::toValue(callee)
                          << ", which is not one of the two unit graphs\n";
                allCalleesLocal = false;
                break;
            }
            unitGraph.callees.push_back(
                {false, 0, static_cast<std::uint32_t>(local), 0u, "", ""});
        }
        if (!allCalleesLocal) {
            break;
        }
        body.graphs.push_back(std::move(unitGraph));
    }
    check(
        allCalleesLocal,
        "every graph reference of the two graphs names a graph of this unit or an "
        "environment-table entry");
    if (!allCalleesLocal) {
        return;
    }

    std::shared_ptr<camel::core::module::UserDefinedModule> libModule;
    for (const camel::core::module::Module::ImportSite &site : mainModule->importSites()) {
        if (site.mod != nullptr && site.mod->name() == "unitload_lib") {
            libModule = std::dynamic_pointer_cast<camel::core::module::UserDefinedModule>(site.mod);
            break;
        }
    }
    check(libModule != nullptr, "the importing program holds the unit's module");
    if (libModule == nullptr) {
        return;
    }
    // A unit is keyed by its module's identity -- the file it resolves to -- and not by its name:
    // the interface entries and the body name the unit by that key.
    const std::string unitKey = context->moduleIdentity(*libModule);
    body.unit                 = unitKey;

    const std::vector<camel::runtime::GraphId> bodyGraphIds = {twice->id(), quad->id()};
    camel::compile::cache::UnitInterface iface;
    std::string interfaceWhy;
    const bool interfaceBuilt = camel::compile::cache::unitInterfaceFromExports(
        *libModule, unitKey, context->programExports(), bodyGraphIds, iface, interfaceWhy);
    if (!interfaceBuilt) {
        std::cout << "     interface said: " << interfaceWhy << '\n';
    }
    check(
        interfaceBuilt,
        "the unit's exported function graphs come from the program's export surface");
    if (!interfaceBuilt) {
        return;
    }
    check(
        iface.entries.size() == 1 && iface.entries[0].module == unitKey &&
            iface.entries[0].name == "u_quad" && iface.entries[0].localId == 1,
        "the interface names the unit's module key, the qualified function and its body graph");
    const camel::compile::cache::UnitInterfaceEncoding interfaceEncoded =
        camel::compile::cache::encodeUnitInterface(iface);
    check(interfaceEncoded.encoded, "the interface encodes");
    if (!interfaceEncoded.encoded) {
        std::cout << "     interface encode said: " << interfaceEncoded.detail << '\n';
        return;
    }
    body.interfaceBytes = interfaceEncoded.bytes;

    const camel::compile::cache::UnitBodyEncoding bodyWritten =
        camel::compile::cache::encodeUnitBody(body);
    camel::compile::cache::UnitBody bodyRead;
    std::string bodyWhy;
    const bool bodyDecoded = bodyWritten.encoded &&
                             camel::compile::cache::decodeUnitBody(
                                 bodyWritten.bytes, bodyRead, bodyWhy);
    check(
        bodyDecoded,
        "the two graphs' body is written and decoded");
    if (!bodyDecoded) {
        std::cout << "     body said: " << (bodyWritten.encoded ? bodyWhy : bodyWritten.detail)
                  << '\n';
        return;
    }

    // The source origins of the same two graphs travel in the body, outside the graph blocks.
    // The writer names every source file by its R1 module identity; the reader resolves those
    // identities to its own source files, materializes the origin records and binds each node to
    // the id its body origin took.
    camel::compile::cache::UnitBody originBody = body;
    camel::compile::cache::UnitBody originRead;
    {
        std::string originWhy;
        const auto identityForPath = [&](std::string_view path, std::string &identity,
                                         std::string &detail) -> bool {
            for (const auto &module : context->allUserModules()) {
                if (module != nullptr && module->path() == path) {
                    identity = context->moduleIdentity(*module);
                    return true;
                }
            }
            detail = "the test context has no module for '" + std::string(path) + "'";
            return false;
        };
        const bool attached = camel::compile::cache::attachUnitBodyOrigins(
            originBody, selectedConst, *context->sourceContext(), identityForPath, originWhy);
        check(attached, "the two graphs' source origins attach to the body");
        if (!attached) {
            std::cout << "     attach said: " << originWhy << '\n';
            return;
        }
        bool r1Identities = !originBody.origins.empty();
        bool namesTheUnit   = false;
        for (const camel::compile::cache::UnitBodyOrigin &origin : originBody.origins) {
            if (origin.source.empty()) {
                continue;
            }
            const bool absolute = origin.source.size() > 1 &&
                                  (origin.source[1] == ':' || origin.source[1] == '/' ||
                                   origin.source[1] == '\\');
            r1Identities = r1Identities && origin.source.front() == '@' && !absolute;
            namesTheUnit = namesTheUnit || origin.source == context->moduleIdentity(*libModule);
        }
        check(r1Identities, "every recorded source file is named by its R1 module identity");
        check(namesTheUnit, "the unit's own file is recorded under its R1 identity");

        bool mapsMatchShape = originBody.graphs.size() == selected.size();
        bool nodesCarry     = false;
        for (std::size_t i = 0; mapsMatchShape && i < selected.size(); ++i) {
            const auto &map = originBody.graphs[i].nodeOrigins;
            mapsMatchShape  = map.size() == selected[i]->nodeCount() &&
                              originBody.graphs[i].regionOrigins.size() ==
                                  selected[i]->regionCount();
            for (const std::uint32_t local : map) {
                nodesCarry = nodesCarry || local != 0;
            }
        }
        check(mapsMatchShape, "the body's origin maps have one index per node and per region");
        check(nodesCarry, "the nodes' origin indices name records of the body's origin table");

        const camel::compile::cache::UnitBodyEncoding originEncoded =
            camel::compile::cache::encodeUnitBody(originBody);
        std::string originReadWhy;
        const bool originDecoded =
            originEncoded.encoded &&
            camel::compile::cache::decodeUnitBody(originEncoded.bytes, originRead, originReadWhy);
        if (!originDecoded) {
            std::cout << "     origin body said: "
                      << (originEncoded.encoded ? originReadWhy : originEncoded.detail) << '\n';
        }
        check(originDecoded, "the body's source-origin table is written and decoded");
        if (!originDecoded) {
            return;
        }
        const camel::compile::cache::UnitBodyEncoding originAgain =
            camel::compile::cache::encodeUnitBody(originRead);
        check(
            originAgain.encoded && originAgain.bytes == originEncoded.bytes,
            "the decoded source-origin table encodes to the same bytes");
        bool mapsReadBack = originRead.graphs.size() == originBody.graphs.size();
        for (std::size_t i = 0; mapsReadBack && i < originBody.graphs.size(); ++i) {
            mapsReadBack = originRead.graphs[i].nodeOrigins == originBody.graphs[i].nodeOrigins &&
                           originRead.graphs[i].regionOrigins ==
                               originBody.graphs[i].regionOrigins &&
                           originRead.graphs[i].graphOrigin == originBody.graphs[i].graphOrigin;
        }
        check(mapsReadBack, "the nodes, regions and graph read their origin indices back unchanged");
    }

    const char *names[] = {"u_twice", "u_quad"};

    // A body whose table does not describe its graphs is refused by the loading half, with the
    // table entry or the index named, rather than making a graph out of a wrong type.
    {
        camel::compile::cache::UnitBody noTable = bodyRead;
        noTable.typeTable.clear();
        camel::runtime::Program &scratch = *context->reserveProgram();
        const camel::compile::cache::UnitBodyLoadResult refused =
            camel::compile::cache::loadUnitBodyIntoProgram(
                noTable, camel::runtime::GraphId{1}, scratch);
        std::cout << "     a body with no type table said: " << refused.detail << '\n';
        check(
            !refused.loaded && refused.detail.find("type table") != std::string::npos,
            "a body without its type table is refused and the table is named");

        camel::compile::cache::UnitBody badEntry = bodyRead;
        badEntry.typeTable = {"not a stable type description"};
        camel::runtime::Program &entryScratch = *context->reserveProgram();
        const camel::compile::cache::UnitBodyLoadResult badEntryLoad =
            camel::compile::cache::loadUnitBodyIntoProgram(
                badEntry, camel::runtime::GraphId{1}, entryScratch);
        std::cout << "     a body with a bad type table entry said: " << badEntryLoad.detail
                  << '\n';
        check(
            !badEntryLoad.loaded &&
                badEntryLoad.detail.find("type table entry") != std::string::npos,
            "a body with an unreadable type table entry is refused and the entry is named");
    }

    // The body's operator table comes back with the body, naming the operator its blocks use.
    check(
        bodyRead.operatorTable.size() == operatorUris.size() && !bodyRead.operatorTable.empty() &&
            std::equal(
                bodyRead.operatorTable.begin(),
                bodyRead.operatorTable.end(),
                operatorUris.begin()),
        "the body's operator table comes back unchanged, naming the operator its blocks use");

    // A body with no operator table whose blocks name operator nodes is one no writer writes: the
    // writer always writes the table beside the blocks. The loader reads a body's blocks by their
    // local operator indices whatever the table holds, so an empty table holds no operator and the
    // block is refused -- the cache's trial load answers a miss, and the unit compiles from source.
    // A bare block keeps the ids its writer wrote, by the entry that loads it.
    {
        camel::compile::cache::UnitBody noOperatorTable = bodyRead;
        noOperatorTable.operatorTable.clear();
        for (std::size_t i = 0; i < noOperatorTable.graphs.size() && i < bareBlocks.size(); ++i) {
            noOperatorTable.graphs[i].block = bareBlocks[i];
        }
        camel::runtime::Program &bareScratch = *context->reserveProgram();
        const camel::compile::cache::UnitBodyLoadResult refused =
            camel::compile::cache::loadUnitBodyIntoProgram(
                noOperatorTable, camel::runtime::GraphId{1}, bareScratch);
        std::cout << "     a body with no operator table said: " << refused.detail << '\n';
        check(
            !refused.loaded &&
                refused.detail.find("outside the body's operator table") != std::string::npos,
            "a body without its operator table is refused when a block names an operator, and the "
            "operator is named");
    }

    // A load without a root: the graph arrives with no owner. This is the form a caller uses while
    // the unit's top-level segment does not exist yet. The target is a program of the same
    // context's graph space: binding a graph into a manager-owned program is what gives the graph
    // the fact store validation reads its control regions from. A Program made on the stack outside
    // a context has no such store.
    {
        camel::runtime::Program &rootless = *context->reserveProgram();
        const camel::compile::cache::UnitBodyLoadResult loaded =
            camel::compile::cache::loadUnitBodyIntoProgram(
                bodyRead, camel::runtime::GraphId{1}, rootless);
        if (!loaded.loaded) {
            std::cout << "     rootless load said: " << loaded.detail << '\n';
        }
        check(loaded.loaded, "the body loads into a program that has no root yet");
        if (!loaded.loaded || loaded.graphs.size() != selected.size()) {
            return;
        }
        for (std::size_t i = 0; i < selected.size(); ++i) {
            check(
                loaded.graphs[i]->outerGraphId() == camel::runtime::kInvalidGraphId,
                std::string("graph ") + names[i] +
                    ": a load without a root leaves its owner invalid");
        }
    }

    // A target program with an entry of its own, so it has a root the unit can belong to. The
    // unit's graphs are linked into it at numbers this target's allocator gives, not the source
    // program's numbers: the target is a different program of the same process.
    auto targetDiagnostics =
        std::make_shared<camel::core::error::Diagnostics>("camel-unitcache", mainText);
    auto targetParser = std::make_shared<camel::parse::CamelParser>(targetDiagnostics);
    auto targetContext = camel::core::context::Context::create(
        camel::core::context::EntryConfig{
            .entryDir = entryDir,
            .entryFile = mainText,
            .searchPaths = camel::utils::buildModuleSearchPaths(entryDir),
        },
        camel::core::error::DiagsConfig{});
    auto targetMain = std::make_shared<camel::core::module::UserDefinedModule>(
        camel::utils::moduleNameOfFile(mainText), mainText, targetContext, targetParser);
    targetContext->setMainModule(targetMain);
    {
        std::ifstream targetFile(mainPath);
        targetParser->parse(targetFile);
    }
    camel::core::module::compileForLoad(
        targetMain, camel::core::module::CompileStage::Done);
    check(targetMain->loaded(), "an entry program of the same source compiles as the link target");
    if (!targetMain->loaded()) {
        targetDiagnostics->dump(std::cerr, false);
        return;
    }
    const camel::runtime::Program *target =
        targetContext->entryProgram(camel::compile::entryProgramAssembly(targetContext));
    check(
        target != nullptr && target->root() != nullptr,
        "the link target has an entry graph to own the unit's graphs");
    if (target == nullptr || target->root() == nullptr) {
        return;
    }
    // The entry program is published with its commit and is read-only; a unit links while its
    // program is still a draft. Take a draft copy of the entry program's graphs and root; the name
    // tables are adopted separately from the target (assignment clears them), as the builder's
    // construction table does, and link the unit's graphs into that.
    camel::runtime::Program &targetProgram = *targetContext->reserveProgram();
    targetProgram                          = *target;
    targetProgram.adoptEnvironmentTables(*target);

    auto reserveRange = [&](std::size_t count) -> camel::runtime::GraphId {
        const camel::runtime::GraphId first = targetContext->graphIds().allocate();
        for (std::size_t i = 1; i < count; ++i) {
            (void)targetContext->graphIds().allocate();
        }
        return first;
    };

    // The reader resolves the body's R1 identities to its own modules' files, materializes the
    // origin records and binds each node to the id its body origin took.
    {
        std::unordered_map<std::string, std::string> targetPaths;
        for (const auto &module : targetContext->allUserModules()) {
            if (module != nullptr) {
                targetPaths.emplace(targetContext->moduleIdentity(*module), module->path());
            }
        }
        std::string restoreWhy;
        const camel::compile::cache::UnitBodyOriginLookup lookup =
            [&](std::string_view identity, std::string &path, std::string &content,
                std::string &detail) -> bool {
            const auto found = targetPaths.find(std::string(identity));
            if (found == targetPaths.end()) {
                detail = "the target context has no module named '" + std::string(identity) + "'";
                return false;
            }
            std::ifstream file(camel::utils::pathFromUtf8(found->second), std::ios::binary);
            if (!file) {
                detail = "cannot read '" + found->second + "'";
                return false;
            }
            content.assign(std::istreambuf_iterator<char>(file), std::istreambuf_iterator<char>());
            path = found->second;
            return true;
        };
        std::vector<camel::compile::cache::UnitBodyOriginSource> sources;
        const bool resolved = camel::compile::cache::resolveUnitBodyOriginSources(
            originRead, lookup, sources, restoreWhy);
        if (!resolved) {
            std::cout << "     resolving the body's source files said: " << restoreWhy << '\n';
        }
        check(
            resolved,
            "every R1 identity in the body resolves to the target context's source file");
        if (!resolved) {
            return;
        }
        check(
            camel::compile::cache::preflightUnitBodyOrigins(originRead, sources, restoreWhy),
            "the body's recorded spans lie inside the target context's source files");
        std::vector<camel::source::origin_id_t> originIds64;
        if (!camel::compile::cache::materializeUnitBodyOrigins(
                originRead, sources, *targetContext->sourceContext(), originIds64, restoreWhy)) {
            std::cout << "     materializing the body's origins said: " << restoreWhy << '\n';
        }
        check(
            !originIds64.empty() && originIds64.size() == originRead.origins.size() + 1,
            "the body's origins materialize into the target context, with index 0 unused");
        std::vector<std::uint32_t> originIds(originIds64.size(), 0);
        for (std::size_t i = 0; i < originIds64.size(); ++i) {
            originIds[i] = static_cast<std::uint32_t>(originIds64[i]);
        }

        camel::runtime::Program &refuseTarget = *targetContext->reserveProgram();
        const camel::compile::cache::UnitBodyLoadResult withoutIds =
            camel::compile::cache::loadUnitBodyIntoProgram(
                originRead, camel::runtime::GraphId{1}, refuseTarget);
        check(
            !withoutIds.loaded &&
                withoutIds.detail.find("which has no id in this process") != std::string::npos,
            "a body with origins refuses to load without the materialized ids");

        camel::runtime::Program &originTarget = *targetContext->reserveProgram();
        const camel::compile::cache::UnitBodyLoadResult restored =
            camel::compile::cache::loadUnitBodyIntoProgram(
                originRead,
                camel::runtime::GraphId{1},
                originTarget,
                camel::runtime::kInvalidGraphId,
                {},
                nullptr,
                originIds);
        if (!restored.loaded) {
            std::cout << "     loading the body's origins said: " << restored.detail << '\n';
        }
        check(
            restored.loaded && restored.graphs.size() == selected.size(),
            "the body loads with the materialized origin ids");

        bool sameOrigins   = restored.loaded && restored.graphs.size() == selected.size();
        bool samePositions = sameOrigins;
        bool hasSource     = false;
        const camel::source::SourceContext &fromSource = *context->sourceContext();
        const camel::source::SourceContext &toSource   = *targetContext->sourceContext();
        for (std::size_t i = 0; sameOrigins && i < selected.size(); ++i) {
            const camel::runtime::GCGraph &fromGraph = *selected[i];
            const camel::runtime::GCGraph &toGraph   = *restored.graphs[i];
            sameOrigins = sameOrigins && fromGraph.nodeCount() == toGraph.nodeCount();
            for (std::size_t ref = 0;
                 sameOrigins && ref < static_cast<std::size_t>(fromGraph.nodeCount());
                 ++ref) {
                const auto node     = static_cast<camel::runtime::gc_node_ref_t>(ref);
                const auto body     = static_cast<std::size_t>(ref);
                const auto local    = originRead.graphs[i].nodeOrigins.at(body);
                const auto expected = local == 0 ? std::uint64_t{0}
                                                 : static_cast<std::uint64_t>(originIds[local]);
                const auto actual   = toGraph.nodeOrigin(node);
                sameOrigins = sameOrigins && actual == expected;
                const auto fromOriginId =
                    static_cast<camel::source::origin_id_t>(fromGraph.nodeOrigin(node));
                if (fromOriginId == camel::source::kInvalidOriginId) {
                    continue;
                }
                hasSource = true;
                sameOrigins = sameOrigins && local != 0 && actual != 0;
                const camel::source::OriginRecord *fromOrigin = fromSource.origin(fromOriginId);
                const camel::source::OriginRecord *toOrigin =
                    toSource.origin(static_cast<camel::source::origin_id_t>(actual));
                const camel::source::SourceSpan *fromSpan =
                    fromOrigin == nullptr ? nullptr : fromSource.span(fromOrigin->primarySpan);
                const camel::source::SourceSpan *toSpan =
                    toOrigin == nullptr ? nullptr : toSource.span(toOrigin->primarySpan);
                if (fromOrigin == nullptr || toOrigin == nullptr) {
                    samePositions = false;
                    continue;
                }
                const bool fromHasSpan =
                    fromOrigin->primarySpan != camel::source::kInvalidSpanId;
                const bool toHasSpan = toOrigin->primarySpan != camel::source::kInvalidSpanId;
                if (!fromHasSpan || !toHasSpan) {
                    samePositions = samePositions && !fromHasSpan && !toHasSpan;
                    continue;
                }
                const camel::source::SourceFile *fromFile =
                    fromSpan == nullptr ? nullptr : fromSource.sourceFile(fromSpan->fileId);
                const camel::source::SourceFile *toFile =
                    toSpan == nullptr ? nullptr : toSource.sourceFile(toSpan->fileId);
                samePositions = samePositions && fromSpan != nullptr && toSpan != nullptr &&
                                fromFile != nullptr && toFile != nullptr &&
                                fromSpan->startOffset == toSpan->startOffset &&
                                fromSpan->endOffset == toSpan->endOffset &&
                                fromFile->path == toFile->path;
            }
        }
        check(hasSource, "the unit's graphs have nodes with source origins");
        check(
            sameOrigins,
            "every restored node origin is the id materialized for its body origin");
        check(
            samePositions,
            "every restored node origin keeps its source file, start and end");
    }

    camel::compile::cache::LoadedUnits loadedUnits;
    const camel::runtime::GraphId rootId = targetProgram.root()->id();
    const camel::runtime::GraphId firstLocal = reserveRange(selected.size());
    camel::compile::cache::UnitLinkResult local = camel::compile::cache::linkUnitBodyIntoProgram(
        bodyRead, firstLocal, rootId, targetProgram, loadedUnits);
    if (!local.linked) {
        std::cout << "     link said: " << local.detail << '\n';
    }
    check(local.linked, "the body links into the target's root");
    if (!local.linked || local.graphs.size() != selected.size()) {
        return;
    }

    // The canonical form names a chosen operator by its key, not by the signature the compiler
    // chose; read that record directly from both graphs so a type table that maps the payload word
    // to a different signature is caught here.
    const auto operatorSignatures = [](camel::runtime::GCGraph &graph) {
        std::vector<std::string> signatures;
        for (const camel::runtime::gc_node_ref_t ref : graph.view().nodes()) {
            if (graph.view().kindOf(ref) != camel::graph::NodeKind::Oper) {
                continue;
            }
            const auto *body = graph.nodeBodyAs<camel::runtime::GCOperBody>(ref);
            if (body == nullptr) {
                continue;
            }
            const camel::core::type::FunctionType *chosen = body->chosenSignature();
            signatures.push_back(chosen != nullptr ? chosen->toString() : std::string("<none>"));
        }
        std::sort(signatures.begin(), signatures.end());
        return signatures;
    };

    for (std::size_t i = 0; i < selected.size(); ++i) {
        const std::string sourceCanonical =
            dumpCanonicalRuntimeGraph(*source, selected[i]);
        const std::string loadedCanonical =
            dumpCanonicalRuntimeGraph(targetProgram, local.graphs[i]);
        const std::vector<std::string> sourceSignatures = operatorSignatures(*selected[i]);
        const std::vector<std::string> loadedSignatures = operatorSignatures(*local.graphs[i]);
        if (i == 0) {
            check(
                !sourceSignatures.empty(),
                "the source graph records an operator's chosen signature");
        }
        check(
            sourceSignatures == loadedSignatures,
            std::string("graph ") + names[i] +
                ": every operator keeps its chosen signature across the load");
        std::cout << "source graph " << names[i] << ": " << sourceCanonical.size()
                  << " canonical bytes, sha256 "
                  << camel::utils::sha256Hex(sourceCanonical) << '\n';
        std::cout << "loaded graph " << names[i] << ": " << loadedCanonical.size()
                  << " canonical bytes, sha256 "
                  << camel::utils::sha256Hex(loadedCanonical) << '\n';
        check(
            selected[i]->name() == local.graphs[i]->name(),
            std::string("graph ") + names[i] + ": the loaded graph keeps its name");
        check(
            sourceCanonical == loadedCanonical,
            std::string("graph ") + names[i] +
                ": source and loaded canonical bytes are identical");
        check(
            local.graphs[i]->outerGraphId() == rootId,
            std::string("graph ") + names[i] +
                ": the linked graph is owned by the target root");
    }
    const camel::compile::cache::LoadedUnit *localRow = loadedUnits.find(unitKey);
    check(
        localRow != nullptr && localRow->graphCount == selected.size() &&
            localRow->firstGraphId == firstLocal && localRow->graphs.size() == selected.size(),
        "the linked unit is in the table at the numbers its graphs took");
    const std::string quadKey = camel::compile::cache::unitExportKey(
        iface.entries[0].module, iface.entries[0].name, iface.entries[0].signature);
    bool exportNamesGraph = false;
    if (localRow != nullptr) {
        const auto found     = localRow->exports.find(quadKey);
        exportNamesGraph     = localRow->exports.size() == 1 && found != localRow->exports.end() &&
                           found->second == local.graphs[1]->id();
    }
    check(
        exportNamesGraph,
        "the linked unit's export names its qualified function and the graph it took");
    std::vector<std::string> sourceNames;
    std::vector<std::string> loadedNames;
    for (std::size_t r = 0; r < selected[1]->refs().size(); ++r) {
        if (selected[1]->isNamedRef(r)) {
            sourceNames.push_back(
                std::string(camel::core::symbolText(selected[1]->refName(r))));
        }
    }
    for (std::size_t r = 0; r < local.graphs[1]->refs().size(); ++r) {
        if (local.graphs[1]->isNamedRef(r)) {
            loadedNames.push_back(
                std::string(camel::core::symbolText(local.graphs[1]->refName(r))));
        }
    }
    check(
        !sourceNames.empty() && sourceNames == loadedNames,
        "the unit's own call keeps its callee name across the link");

    // A second unit calls the first unit's graph. Its body stores that callee as the first unit's
    // key and id, so the link has to resolve it through the table, not through a source program's
    // number: the target program's own copy of the library is not what this unit calls.
    camel::compile::cache::UnitBody extraBody = bodyRead;
    extraBody.unit = "unitload_extra";
    const camel::compile::cache::UnitInterfaceEncoding extraInterfaceEncoded =
        camel::compile::cache::encodeUnitInterface(camel::compile::cache::UnitInterface{});
    check(
        extraInterfaceEncoded.encoded,
        "the second unit's empty interface encodes");
    if (!extraInterfaceEncoded.encoded) {
        return;
    }
    extraBody.interfaceBytes = extraInterfaceEncoded.bytes;
    bool switchedToExternal = false;
    for (camel::compile::cache::UnitBodyGraph &graph : extraBody.graphs) {
        for (camel::compile::cache::UnitBodyCallee &callee : graph.callees) {
            if (graph.localId == 1 && !callee.name.empty()) {
                callee.name.clear();
                callee.external  = true;
                callee.moduleKey = unitKey;
                callee.localId   = 0;
                switchedToExternal = true;
            }
        }
    }
    check(
        switchedToExternal,
        "the second unit's body calls the first unit's graph as an external callee");
    if (!switchedToExternal) {
        return;
    }
    const camel::runtime::GraphId firstExtra = reserveRange(selected.size());
    camel::compile::cache::UnitLinkResult extra = camel::compile::cache::linkUnitBodyIntoProgram(
        extraBody, firstExtra, rootId, targetProgram, loadedUnits);
    if (!extra.linked) {
        std::cout << "     second link said: " << extra.detail << '\n';
    }
    check(extra.linked, "a unit that calls a unit already in the table links");
    if (!extra.linked) {
        return;
    }
    for (std::size_t i = 0; i < selected.size(); ++i) {
        check(
            dumpCanonicalRuntimeGraph(*source, selected[i]) ==
                dumpCanonicalRuntimeGraph(targetProgram, extra.graphs[i]),
            std::string("graph ") + names[i] +
                ": the cross-unit link leaves canonical bytes unchanged");
        check(
            extra.graphs[i]->outerGraphId() == rootId,
            std::string("graph ") + names[i] +
                ": the cross-unit link keeps the target root as owner");
    }
    bool callLandsOnTheOtherUnit = false;
    for (const camel::runtime::GCGraph *held : extra.graphs[1]->refs()) {
        if (held != nullptr && held->id() == local.unit.graphs[0]) {
            callLandsOnTheOtherUnit = true;
        }
    }
    check(
        callLandsOnTheOtherUnit,
        "the second unit's call lands on the first unit's linked graph");
    check(
        loadedUnits.size() == 2 && loadedUnits.find("unitload_extra") != nullptr &&
            loadedUnits.find("unitload_extra")->firstGraphId == firstExtra,
        "both linked units are in the table at their own numbers");

    // A call to a unit no table holds is refused before a graph is bound or a row is added.
    camel::compile::cache::UnitBody missingBody = extraBody;
    for (camel::compile::cache::UnitBodyGraph &graph : missingBody.graphs) {
        for (camel::compile::cache::UnitBodyCallee &callee : graph.callees) {
            if (callee.external) {
                callee.moduleKey = "unit_not_loaded";
            }
        }
    }
    const camel::runtime::GraphId firstMissing = reserveRange(selected.size());
    camel::compile::cache::UnitLinkResult missing = camel::compile::cache::linkUnitBodyIntoProgram(
        missingBody, firstMissing, rootId, targetProgram, loadedUnits);
    check(
        !missing.linked && targetProgram.graph(firstMissing) == nullptr &&
            loadedUnits.size() == 2,
        "a call to a unit the table does not hold is refused before binding");

    // The interface the body carries is the unit's own: another module's name, or a graph the row
    // does not hold, is refused before any graph is bound or any row is added.
    {
        camel::compile::cache::UnitInterface wrongModule;
        wrongModule.entries.push_back(
            {"unitload_other", "u_quad", iface.entries[0].signature, 0});
        const auto wrongModuleEncoded = camel::compile::cache::encodeUnitInterface(wrongModule);
        check(wrongModuleEncoded.encoded, "an interface naming another module encodes");
        if (wrongModuleEncoded.encoded) {
            camel::compile::cache::UnitBody wrongBody = bodyRead;
            wrongBody.interfaceBytes                  = wrongModuleEncoded.bytes;
            const camel::runtime::GraphId firstWrong = reserveRange(selected.size());
            const camel::compile::cache::UnitLinkResult result =
                camel::compile::cache::linkUnitBodyIntoProgram(
                    wrongBody, firstWrong, rootId, targetProgram, loadedUnits);
            check(
                !result.linked && targetProgram.graph(firstWrong) == nullptr &&
                    loadedUnits.size() == 2,
                "a body whose interface names another module is refused before binding");
        }
    }
    {
        camel::compile::cache::UnitInterface outside;
        outside.entries.push_back(
            {unitKey, "u_quad", iface.entries[0].signature, 2});
        const auto outsideEncoded = camel::compile::cache::encodeUnitInterface(outside);
        check(outsideEncoded.encoded, "an interface naming a graph outside the body encodes");
        if (outsideEncoded.encoded) {
            camel::compile::cache::UnitBody outsideBody = bodyRead;
            outsideBody.interfaceBytes                  = outsideEncoded.bytes;
            const camel::runtime::GraphId firstOutside  = reserveRange(selected.size());
            const camel::compile::cache::UnitLinkResult result =
                camel::compile::cache::linkUnitBodyIntoProgram(
                    outsideBody, firstOutside, rootId, targetProgram, loadedUnits);
            check(
                !result.linked && targetProgram.graph(firstOutside) == nullptr &&
                    loadedUnits.size() == 2,
                "a body whose interface names a graph outside the unit is refused before binding");
        }
    }
    {
        camel::compile::cache::LoadedUnit outsideRow;
        outsideRow.moduleKey    = "unitload_outside";
        outsideRow.graphCount   = 1;
        outsideRow.firstGraphId = camel::runtime::GraphId{100};
        outsideRow.graphs       = {camel::runtime::GraphId{100}};
        outsideRow.exports.emplace(
            camel::compile::cache::unitExportKey("unitload_outside", "f", "() => int"),
            camel::runtime::GraphId{101});
        std::string outsideWhy;
        check(
            !loadedUnits.add(std::move(outsideRow), outsideWhy),
            "an export naming a graph outside its unit's row is refused");
    }
}

/// Static function constants: a function value in a graph's static area that names a top-level
/// function or generic instance is written by its environment-table key -- the index of the
/// graph's by-name static reference entry, then an empty closure marker (graph_block.h, "The static
/// area", version 3.4). The check compiles a unit whose exported function passes a declared
/// function as a value, freezes that function's block and reads it back: the source graph's value
/// names the declared function by its environment-table key and the graph's reference table holds
/// one by-name static entry for it; an encoder that does not say what function values are refuses
/// the slot; a load builds the value over the graph the key resolves to, with an empty closure; a
/// key the resolver does not know, or whose graph the target program does not hold, is refused
/// naming the key; a value whose key waits for the target program's graphs is left empty and
/// filled once the program holds its graph and a table; a block that names a reference outside
/// the table, carries a closure type index other than 0, or was written by version 3.2, is refused.
void checkFunctionConstants(const std::filesystem::path &root) {
    std::cout << "== static function constants\n";
    camel::ScopedRuntime runtime;
    camel::boot();
    camel_install_compiler_provider();

    const std::filesystem::path libPath  = root / "unitfn_lib.cml";
    const std::filesystem::path mainPath = root / "unitfn_main.cml";
    {
        std::ofstream lib(libPath, std::ios::binary | std::ios::trunc);
        lib << "func u_inc(x: int) => int { return x + 1 }\n"
               "func u_twice(x: int) => int { return x + x }\n"
               "func u_apply(f: (x: int) => int, x: int) => int { return f(x) }\n"
               "export func u_quad(x: int) => int { return u_apply(u_inc, u_twice(u_twice(x))) }\n";
    }
    {
        std::ofstream mainFile(mainPath, std::ios::binary | std::ios::trunc);
        mainFile << "import { u_quad } from unitfn_lib\n"
                    "func main() { println(u_quad(2)) }\n";
    }

    const std::string mainText = camel::utils::pathToUtf8(mainPath);
    const std::string entryDir = camel::utils::pathToUtf8(root);
    auto diagnostics = std::make_shared<camel::core::error::Diagnostics>(
        "camel-unitcache", mainText);
    auto parser  = std::make_shared<camel::parse::CamelParser>(diagnostics);
    auto context = camel::core::context::Context::create(
        camel::core::context::EntryConfig{
            .entryDir    = entryDir,
            .entryFile   = mainText,
            .searchPaths = camel::utils::buildModuleSearchPaths(entryDir),
        },
        camel::core::error::DiagsConfig{});
    auto mainModule = std::make_shared<camel::core::module::UserDefinedModule>(
        camel::utils::moduleNameOfFile(mainText), mainText, context, parser);
    context->setMainModule(mainModule);
    std::ifstream sourceFile(mainPath);
    if (!sourceFile) {
        check(false, "the function-value fixture's source file can be opened");
        return;
    }
    parser->parse(sourceFile);
    sourceFile.close();
    camel::core::module::compileForLoad(mainModule, camel::core::module::CompileStage::Done);
    if (!mainModule->loaded()) {
        diagnostics->dump(std::cerr, false);
        check(false, "the function-value fixture compiles");
        return;
    }
    check(true, "the function-value fixture compiles");

    const camel::runtime::Program *source =
        context->entryProgram(camel::compile::entryProgramAssembly(context));
    auto findGraph = [&](std::string_view suffix) -> camel::runtime::GCGraph * {
        camel::runtime::GCGraph *found = nullptr;
        for (camel::runtime::GCGraph *graph : source->graphs()) {
            if (graph == nullptr || graph->name().size() < suffix.size() ||
                graph->name().compare(graph->name().size() - suffix.size(), suffix.size(), suffix) !=
                    0) {
                continue;
            }
            if (found != nullptr) {
                return nullptr;
            }
            found = graph;
        }
        return found;
    };
    camel::runtime::GCGraph *inc  = findGraph("::u_inc");
    camel::runtime::GCGraph *quad = findGraph("::u_quad");
    // The function-typed static slot of a graph and the value in it (null while the slot is empty).
    const auto functionSlotOf = [](const camel::runtime::GCGraph *graph,
                                   ::Function **value) -> std::size_t {
        *value                                          = nullptr;
        const camel::core::type::TupleType *staticType = graph->staticDataType();
        const auto staticSlots                          = graph->staticSlots();
        std::size_t slot                                = staticSlots.size();
        for (std::size_t i = 0;
             staticType != nullptr && i < staticSlots.size() && i < staticType->size();
             ++i) {
            const camel::core::type::Type *slotType = staticType->typeAt(i);
            if (slotType == nullptr || slotType->code() != camel::core::type::TypeCode::Function) {
                continue;
            }
            slot = i;
            if (staticSlots[i] != 0) {
                *value = camel::core::rtdata::fromSlot<::Function *>(staticSlots[i]);
            }
        }
        return slot;
    };
    ::Function *sourceValue = nullptr;
    if (quad != nullptr) {
        functionSlotOf(quad, &sourceValue);
    }
    const camel::core::SymId valueName =
        sourceValue != nullptr ? sourceValue->nameSym() : camel::core::kEmptySym;
    std::size_t staticRef       = quad != nullptr ? quad->refs().size() : 0;
    std::size_t namedStaticRefs = 0;
    bool byValueTarget          = false;
    for (std::size_t r = 0; quad != nullptr && r < quad->refs().size(); ++r) {
        if (quad->isNamedRef(r)) {
            if ((quad->refRoles(r) & camel::runtime::kGraphRefStatic) != 0) {
                ++namedStaticRefs;
                if (quad->refName(r) == valueName) {
                    staticRef = r;
                }
            }
            continue;
        }
        if (quad->refs()[r] == inc) {
            byValueTarget = true;
        }
    }
    check(
        inc != nullptr && quad != nullptr && sourceValue != nullptr &&
            sourceValue->targetKind() == ::FunctionTargetKind::Graph && sourceValue->graph() == inc &&
            valueName != camel::core::kEmptySym && staticRef < quad->refs().size() &&
            namedStaticRefs == 1 && !byValueTarget,
        "the fixture's function graph holds a function value written by its environment-table key");
    if (inc == nullptr || quad == nullptr || sourceValue == nullptr || source->root() == nullptr) {
        return;
    }

    camel::core::type::StableTypeTableWriter typeWriter;
    camel::runtime::GraphBlockEncodeContext encodeContext;
    const std::vector<const camel::runtime::GCGraph *> unitGraphs = {quad};
    encodeContext.unitGraphs = std::span<const camel::runtime::GCGraph *const>(
        unitGraphs.data(), unitGraphs.size());
    encodeContext.unitRoot  = source->root();
    encodeContext.typeTable = &typeWriter;

    const camel::runtime::GraphBlockEncoding withoutValues =
        camel::runtime::encodeGraphBlock(*quad, encodeContext);
    check(
        !withoutValues.encoded &&
            withoutValues.detail.find("does not say what function values are") != std::string::npos,
        "a function-typed static slot refuses an encoder that names no function values");
    std::cout << "     encode without a function-value callback said: " << withoutValues.detail
              << '\n';

    encodeContext.functionConstant =
        [](camel::core::rtdata::Object *object, const camel::core::type::Type *type,
           const camel::runtime::GCGraph *&target, const camel::core::type::TupleType *&closure,
           camel::core::SymId &name, std::string &detail) -> bool {
        (void)type;
        if (object == nullptr || object->kind() != camel::core::rtdata::ValueKind::Function) {
            detail = "the fixture holds a value that is not a runtime function value";
            return false;
        }
        auto *func = static_cast<::Function *>(object);
        if (func->targetKind() != ::FunctionTargetKind::Graph) {
            detail = "the fixture holds a native function value";
            return false;
        }
        target  = func->graph();
        closure = func->closureType();
        name    = func->nameSym();
        return target != nullptr;
    };
    const camel::runtime::GraphBlockEncoding written =
        camel::runtime::encodeGraphBlock(*quad, encodeContext);
    check(written.encoded, "the function value is written into its graph's block");
    if (!written.encoded) {
        std::cout << "     encode said: " << written.detail << '\n';
        return;
    }
    const std::string block = written.bytes;

    std::vector<camel::core::type::TypeId> typeIds;
    typeIds.push_back(0);
    for (const std::string &description : typeWriter.entries()) {
        camel::core::type::TypeId id = 0;
        std::string why;
        if (!camel::core::type::internStableType(description, id, why)) {
            check(false, "the block's type table entries intern in this process");
            std::cout << "     type entry said: " << why << '\n';
            return;
        }
        typeIds.push_back(id);
    }
    check(
        typeIds.size() == typeWriter.entries().size() + 1,
        "the block's type table entries intern in this process");

    std::vector<camel::runtime::GraphId> refs;
    for (std::size_t r = 0; r < quad->refs().size(); ++r) {
        if (quad->isNamedRef(r)) {
            refs.push_back(camel::runtime::kInvalidGraphId);
            continue;
        }
        const camel::runtime::GCGraph *held = quad->refs()[r];
        refs.push_back(held == inc ? camel::runtime::GraphId{1}
                                   : camel::runtime::GraphId{
                                         static_cast<std::uint32_t>(2 + r)});
    }
    std::vector<camel::core::SymId> refNames(refs.size(), camel::core::kEmptySym);
    for (std::size_t r = 0; r < quad->refs().size(); ++r) {
        if (quad->isNamedRef(r)) {
            refNames[r] =
                camel::core::internSymbol(std::string(camel::core::symbolText(quad->refName(r))));
        }
    }
    check(
        staticRef < refs.size() &&
            !camel::runtime::isValid(refs[staticRef]) && refNames[staticRef] != camel::core::kEmptySym &&
            camel::core::symbolText(refNames[staticRef]) == camel::core::symbolText(valueName),
        "the function value's block reference is the graph's by-name static reference entry");

    camel::runtime::Program &program = *context->reserveProgram();
    const camel::runtime::GraphId blockId{10};
    camel::runtime::GraphBlockLoadContext loadContext;
    loadContext.program    = &program;
    loadContext.id         = blockId;
    loadContext.refs       = std::span<const camel::runtime::GraphId>(refs.data(), refs.size());
    loadContext.refNames   = std::span<const camel::core::SymId>(refNames.data(), refNames.size());
    loadContext.unitRoot   = camel::runtime::GraphId{4};
    loadContext.typeTable  = std::span<const camel::core::type::TypeId>(typeIds.data(), typeIds.size());
    // A bare block is loaded into a program that holds no tables: its function value is made with
    // the one table this load names. A value whose key resolves to a graph the program holds is
    // made at the load; a key that names no held graph yet leaves the slot empty and waits for
    // `fillGraphBlockFunctionValues` once the program holds both the graph and a table.
    camel::runtime::EnvTableSetBuilder tableBuilder;
    tableBuilder.addModule("unitfn");
    camel::runtime::EnvTableSet *tableSet = tableBuilder.build();
    check(
        tableSet != nullptr && tableSet->table("unitfn") != nullptr,
        "the bare block's function value has a table to carry");
    const camel::runtime::EnvTable *unitfnTable =
        tableSet != nullptr ? tableSet->table("unitfn") : nullptr;
    loadContext.functionTable = unitfnTable;

    // The resolver the check uses: the value's key names graph 1 and waits while the program does
    // not hold graph 1 yet; it knows no other key.
    const std::function<camel::runtime::GraphNameTarget(camel::core::SymId)> valueResolver =
        [&program, valueName](camel::core::SymId name) -> camel::runtime::GraphNameTarget {
        camel::runtime::GraphNameTarget target;
        if (name != valueName) {
            return target;
        }
        target.known = true;
        if (program.graph(camel::runtime::GraphId{1}) == nullptr) {
            target.pending = true;
            return target;
        }
        target.graph = camel::runtime::GraphId{1};
        return target;
    };
    loadContext.resolveFunctionName = valueResolver;
    // A key the resolver does not know is refused by the load, naming the key. The resolvers below
    // know the fixture's declared function by its name and no other key.
    const camel::core::SymId unknownName = camel::core::internSymbol("unitfn_lib::u_not_there");
    {
        std::vector<camel::core::SymId> names = refNames;
        names[staticRef]                      = unknownName;
        loadContext.refNames = std::span<const camel::core::SymId>(names.data(), names.size());
        const camel::runtime::GraphBlockLoad refused =
            camel::runtime::loadGraphBlock(block, loadContext);
        check(
            !refused.loaded && !refused.deferred &&
                refused.detail.find("does not resolve") != std::string::npos &&
                refused.detail.find("unitfn_lib::u_not_there") != std::string::npos,
            "a by-name function value whose key the resolver does not know is refused naming the "
            "key");
        std::cout << "     the unknown key said: " << refused.detail << '\n';
        loadContext.refNames = std::span<const camel::core::SymId>(refNames.data(), refNames.size());
    }
    // A key the resolver knows but the target program holds no graph for is refused by the load.
    {
        loadContext.resolveFunctionName =
            [](camel::core::SymId) -> camel::runtime::GraphNameTarget {
            camel::runtime::GraphNameTarget target;
            target.known = true;
            target.graph = camel::runtime::GraphId{5};
            return target;
        };
        const camel::runtime::GraphBlockLoad refused =
            camel::runtime::loadGraphBlock(block, loadContext);
        check(
            !refused.loaded && !refused.deferred &&
                refused.detail.find("whose graph the target program does not hold") !=
                    std::string::npos,
            "a by-name function value whose graph the target program does not hold is refused");
        std::cout << "     the unheld graph said: " << refused.detail << '\n';
    }
    // The check's own resolver again: the value's key names graph 1, and waits while the program
    // does not hold graph 1 yet.
    loadContext.resolveFunctionName = valueResolver;
    // A key whose graph the program does not hold yet leaves the slot empty and waits: the load
    // hands the value to `fillGraphBlockFunctionValues`, which resolves the key again.
    {
        const camel::runtime::GraphBlockLoad waiting =
            camel::runtime::loadGraphBlock(block, loadContext);
        ::Function *value = nullptr;
        check(
            waiting.loaded && !waiting.deferred && waiting.graph != nullptr &&
                waiting.deferredFunctionValues.size() == 1 &&
                functionSlotOf(waiting.graph, &value) < waiting.graph->staticSlots().size() &&
                value == nullptr,
            "a by-name function value whose graph is not held yet waits empty for its fill");
        std::cout << "     the waiting load said: "
                  << (waiting.detail.empty() ? "loaded" : waiting.detail) << '\n';
        if (waiting.loaded && waiting.graph != nullptr) {
            program.bind(camel::runtime::GraphId{1}, inc);
            const std::string detail = camel::runtime::fillGraphBlockFunctionValues(
                program, waiting.deferredFunctionValues, unitfnTable);
            functionSlotOf(waiting.graph, &value);
            check(
                detail.empty() && value != nullptr &&
                    value->targetKind() == ::FunctionTargetKind::Graph && value->graph() == inc &&
                    value->nameSym() == valueName && value->closureType() != nullptr &&
                    value->closureType()->size() == 0,
                "the fill makes the function value over the graph its key resolves to and an empty "
                "closure");
            if (!detail.empty()) {
                std::cout << "     the fill said: " << detail << '\n';
            }
            program.bind(blockId, nullptr);
            program.bind(camel::runtime::GraphId{1}, nullptr);
        }
    }
    // Once the program holds the graph, a load makes the value itself.
    program.bind(camel::runtime::GraphId{1}, inc);
    {
        const camel::runtime::GraphBlockLoad answer =
            camel::runtime::loadGraphBlock(block, loadContext);
        ::Function *value = nullptr;
        check(
            answer.loaded && answer.graph != nullptr && answer.deferredFunctionValues.empty() &&
                functionSlotOf(answer.graph, &value) < answer.graph->staticSlots().size() &&
                value != nullptr && value->targetKind() == ::FunctionTargetKind::Graph &&
                value->graph() == inc && value->nameSym() == valueName &&
                value->closureType() != nullptr && value->closureType()->size() == 0,
            "a by-name function value whose graph the program holds is made at the load");
        std::cout << "     the resolved load said: "
                  << (answer.detail.empty() ? "loaded" : answer.detail) << '\n';
        program.bind(blockId, nullptr);
    }

    // The tag's two words sit at the end of the static section: the graph's last static slot is
    // the function value, so the closure type is the static section's final word and the reference
    // index the one before it. Sections are 13 entries of tag, flags, offset and length from byte
    // 48; the three after the static section (PERM, ATTR, RGNX) hold nothing for this fixture, so
    // the static section is the last section with content and ends the block's bytes.
    std::uint32_t statOffset = 0;
    std::uint32_t statLength = 0;
    {
        const std::size_t entry = 48 + 9 * 16;
        std::memcpy(&statOffset, &block[entry + 8], sizeof(statOffset));
        std::memcpy(&statLength, &block[entry + 12], sizeof(statLength));
        bool restEmpty = true;
        for (std::size_t i = 10; i < 13; ++i) {
            const std::size_t at = 48 + i * 16;
            std::uint32_t offset = 0;
            std::uint32_t length = 0;
            std::memcpy(&offset, &block[at + 8], sizeof(offset));
            std::memcpy(&length, &block[at + 12], sizeof(length));
            if (length != 0 || offset != block.size()) {
                restEmpty = false;
            }
        }
        check(
            restEmpty && statLength >= 16 && statOffset + statLength <= block.size(),
            "the static section is the last section with content, so the function value is its "
            "last word");
    }
    const auto patched = [&](std::size_t at, std::uint32_t value) {
        std::string bytes = block;
        std::memcpy(&bytes[at], &value, sizeof(value));
        return bytes;
    };
    {
        const camel::runtime::GraphBlockLoad outside = camel::runtime::loadGraphBlock(
            patched(statOffset + statLength - 4, 999), loadContext);
        check(
            !outside.loaded &&
                outside.detail.find("states closure type index 999") != std::string::npos,
            "a function value whose closure type index is not 0 is refused");
        std::cout << "     the closure type index said: " << outside.detail << '\n';
    }
    {
        const camel::runtime::GraphBlockLoad outside = camel::runtime::loadGraphBlock(
            patched(statOffset + statLength - 8, 7), loadContext);
        check(
            !outside.loaded &&
                outside.detail.find("names reference 7") != std::string::npos,
            "a function value whose reference is outside the block's reference table is refused");
        std::cout << "     the reference outside the table said: " << outside.detail << '\n';
    }
    {
        std::vector<camel::core::SymId> names = refNames;
        names[staticRef]                      = camel::core::kEmptySym;
        loadContext.refNames = std::span<const camel::core::SymId>(names.data(), names.size());
        const camel::runtime::GraphBlockLoad refused =
            camel::runtime::loadGraphBlock(block, loadContext);
        check(
            !refused.loaded && !refused.deferred &&
                refused.detail.find("invalid graph reference without a name") != std::string::npos,
            "a by-name block whose load gives its reference no name is refused");
        std::cout << "     the unnamed reference said: " << refused.detail << '\n';
        loadContext.refNames = std::span<const camel::core::SymId>(refNames.data(), refNames.size());
    }
    {
        std::string oldVersion = block;
        oldVersion[10]         = 2;
        oldVersion[11]         = 0;
        const camel::runtime::GraphBlockLoad refused =
            camel::runtime::loadGraphBlock(oldVersion, loadContext);
        check(
            !refused.loaded &&
                refused.detail.find("block version 3.2; this build reads 3.6") != std::string::npos,
            "a block written by the version before the function value is refused as another "
            "version");
        std::cout << "     the version-3.2 block said: " << refused.detail << '\n';
    }
    program.bind(camel::runtime::GraphId{1}, nullptr);
}

/// Exports come from the program's export surface: an overloaded function in a namespace yields
/// one interface entry per signature, both naming their module and qualified name, and each points
/// at its own graph in the body.
void checkExportSurface(const std::filesystem::path &root) {
    std::cout << "== the export surface\n";
    camel::ScopedRuntime runtime;
    camel::boot();
    camel_install_compiler_provider();

    const std::filesystem::path libPath  = root / "unitiface_lib.cml";
    const std::filesystem::path mainPath = root / "unitiface_main.cml";
    {
        std::ofstream lib(libPath, std::ios::binary | std::ios::trunc);
        lib << "namespace Tools {\n"
               "    export func pick(x: int) => int { return x }\n"
               "    export func pick(x: int, y: int) => int { return x + y }\n"
               "}\n";
    }
    {
        std::ofstream mainFile(mainPath, std::ios::binary | std::ios::trunc);
        mainFile << "import unitiface_lib\n"
                    "func main() sync {\n"
                    "    println(unitiface_lib::Tools::pick(1))\n"
                    "    println(unitiface_lib::Tools::pick(1, 2))\n"
                    "}\n";
    }

    const std::string mainText = camel::utils::pathToUtf8(mainPath);
    const std::string entryDir = camel::utils::pathToUtf8(root);
    auto diagnostics = std::make_shared<camel::core::error::Diagnostics>(
        "camel-unitcache", mainText);
    auto parser      = std::make_shared<camel::parse::CamelParser>(diagnostics);
    auto context     = camel::core::context::Context::create(
        camel::core::context::EntryConfig{
            .entryDir    = entryDir,
            .entryFile   = mainText,
            .searchPaths = camel::utils::buildModuleSearchPaths(entryDir),
        },
        camel::core::error::DiagsConfig{});
    auto mainModule = std::make_shared<camel::core::module::UserDefinedModule>(
        camel::utils::moduleNameOfFile(mainText), mainText, context, parser);
    context->setMainModule(mainModule);
    std::ifstream sourceFile(mainPath);
    if (!sourceFile) {
        check(false, "the overload fixture's source file can be opened");
        return;
    }
    parser->parse(sourceFile);
    sourceFile.close();
    camel::core::module::compileForLoad(mainModule, camel::core::module::CompileStage::Done);
    if (!mainModule->loaded()) {
        diagnostics->dump(std::cerr, false);
        check(false, "the overload fixture compiles");
        return;
    }
    check(true, "the overload fixture compiles");

    std::shared_ptr<camel::core::module::UserDefinedModule> libModule;
    for (const camel::core::module::Module::ImportSite &site : mainModule->importSites()) {
        if (site.mod != nullptr && site.mod->name() == "unitiface_lib") {
            libModule = std::dynamic_pointer_cast<camel::core::module::UserDefinedModule>(site.mod);
            break;
        }
    }
    check(libModule != nullptr, "the program holds the overloaded unit's module");
    if (libModule == nullptr) {
        return;
    }
    const std::string unitKey = context->moduleIdentity(*libModule);

    std::vector<camel::runtime::GCGraph *> pickGraphs;
    for (camel::runtime::GCGraph *graph :
         context->entryProgram(camel::compile::entryProgramAssembly(context))->graphs()) {
        if (graph->name().find("pick") != std::string::npos) {
            pickGraphs.push_back(graph);
        }
    }
    check(pickGraphs.size() == 2, "the program holds both function graphs of the overloaded name");
    if (pickGraphs.size() != 2) {
        return;
    }
    std::vector<camel::runtime::GraphId> bodyGraphIds = {
        pickGraphs[0]->id(), pickGraphs[1]->id()};

    camel::compile::cache::UnitInterface iface;
    std::string why;
    const bool built = camel::compile::cache::unitInterfaceFromExports(
        *libModule, unitKey, context->programExports(), bodyGraphIds, iface, why);
    if (!built) {
        std::cout << "     interface said: " << why << '\n';
    }
    check(built, "the overloaded exports become an interface from the export surface");
    if (!built) {
        return;
    }
    check(
        iface.entries.size() == 2 && iface.entries[0].module == unitKey &&
            iface.entries[1].module == unitKey &&
            iface.entries[0].name == "Tools::pick" && iface.entries[1].name == "Tools::pick",
        "one qualified function gives one entry per signature, each naming its module key");
    check(
        iface.entries.size() == 2 && !iface.entries[0].signature.empty() &&
            !iface.entries[1].signature.empty() &&
            iface.entries[0].signature != iface.entries[1].signature,
        "the two overloads keep two different signatures");
    check(
        iface.entries.size() == 2 &&
            ((iface.entries[0].localId == 0 && iface.entries[1].localId == 1) ||
             (iface.entries[0].localId == 1 && iface.entries[1].localId == 0)),
        "the two entries point at the two graphs the body carries");
    if (iface.entries.size() == 2) {
        const std::string firstKey = camel::compile::cache::unitExportKey(
            iface.entries[0].module, iface.entries[0].name, iface.entries[0].signature);
        const std::string secondKey = camel::compile::cache::unitExportKey(
            iface.entries[1].module, iface.entries[1].name, iface.entries[1].signature);
        check(firstKey != secondKey, "the two exports have different keys");
    }
    const camel::compile::cache::UnitInterfaceEncoding encoded =
        camel::compile::cache::encodeUnitInterface(iface);
    camel::compile::cache::UnitInterface decoded;
    std::string decodeWhy;
    check(
        encoded.encoded &&
            camel::compile::cache::decodeUnitInterface(encoded.bytes, decoded, decodeWhy) &&
            decoded.entries.size() == iface.entries.size(),
        "the overloaded interface round-trips through its bytes");
}

/// What one compile of an entry module in a fresh context came to: whether the module loaded, and
/// whether the context holds the entry program and how many graphs it has.
struct ContextCompile {
    bool loaded        = false;
    bool program       = false;
    std::size_t graphs = 0;
    std::string detail;
};

/// Compiles `entryFile` in a fresh context whose entry directory is `directory`. The context is
/// handed back through `keep` when the caller needs what it wrote; the caller then keeps it alive
/// past the check.
ContextCompile compileEntry(
    const std::filesystem::path &directory, const std::string &entryFile,
    std::shared_ptr<camel::core::context::Context> *keep = nullptr) {
    using camel::core::context::Context;
    using camel::core::error::Diagnostics;
    using camel::core::error::DiagsConfig;
    using camel::core::module::UserDefinedModule;
    using camel::core::module::compileForLoad;
    using camel::core::module::CompileStage;

    const std::string entryPath = camel::utils::pathToUtf8(directory / entryFile);
    const std::string entryDir  = camel::utils::pathToUtf8(directory);
    auto diagnostics            = std::make_shared<Diagnostics>("camel-unitcache", entryPath);
    auto parser                 = std::make_shared<camel::parse::CamelParser>(diagnostics);
    auto context                = Context::create(
        camel::core::context::EntryConfig{
            .entryDir    = entryDir,
            .entryFile   = entryPath,
            .searchPaths = camel::utils::buildModuleSearchPaths(entryDir),
        },
        DiagsConfig{});
    auto entry = std::make_shared<UserDefinedModule>(
        camel::utils::moduleNameOfFile(entryPath), entryPath, context, parser);
    context->setMainModule(entry);
    std::ifstream sourceFile(directory / entryFile);
    ContextCompile result;
    if (!sourceFile) {
        result.detail = "the source file cannot be opened";
        return result;
    }
    parser->parse(sourceFile);
    sourceFile.close();
    compileForLoad(entry, CompileStage::Done);
    result.loaded = entry->loaded();
    if (result.loaded &&
        context->entryProgram(camel::compile::entryProgramAssembly(context)) != nullptr) {
        result.program = true;
        result.graphs =
            context->entryProgram(camel::compile::entryProgramAssembly(context))->graphs().size();
    } else if (!result.loaded) {
        std::ostringstream text;
        if (entry->diagnostics() != nullptr) {
            entry->diagnostics()->dump(text, false);
        }
        result.detail = text.str();
    }
    if (keep != nullptr) {
        *keep = context;
    }
    return result;
}

/// Two contexts on two threads compile the same group of modules at the same time: the cold round
/// in both, then the warm round in both. Each context holds its own images of the containers it
/// read, so a write of one context neither answers the other's read nor drops the other's image;
/// both rounds produce the same entry program, and the library's container stands beside its
/// source for the warm round to read.
void checkTwoContexts(const std::filesystem::path &root) {
    std::cout << "== two contexts, two threads, one module group\n";
    camel::ScopedRuntime runtime;
    camel::boot();
    camel_install_compiler_provider();

    const std::filesystem::path dir = root / "two_contexts";
    std::error_code ignored;
    std::filesystem::create_directories(dir, ignored);
    {
        std::ofstream lib(dir / "two_contexts_lib.cml", std::ios::binary | std::ios::trunc);
        lib << "export func twice(x: int) => int { return x + x }\n"
               "export func third(x: int) => int { return x / 3 }\n";
    }
    {
        std::ofstream mainFile(dir / "two_contexts_main.cml", std::ios::binary | std::ios::trunc);
        mainFile << "import two_contexts_lib\n"
                    "func main() sync {\n"
                    "    println(two_contexts_lib::twice(21))\n"
                    "    println(two_contexts_lib::third(9))\n"
                    "}\n";
    }
    const std::filesystem::path container = camel::utils::pathFromUtf8(
        camel::compile::cache::unitCachePath(
            camel::utils::pathToUtf8(dir / "two_contexts_lib.cml")));

    const auto round = [&](const char *name) {
        std::atomic<int> ready{0};
        std::atomic<bool> go{false};
        ContextCompile outcomes[2];
        std::thread workers[2];
        for (int i = 0; i < 2; ++i) {
            workers[i] = std::thread([&, i]() {
                ready.fetch_add(1, std::memory_order_acq_rel);
                while (!go.load(std::memory_order_acquire)) {
                    std::this_thread::yield();
                }
                outcomes[i] = compileEntry(dir, "two_contexts_main.cml");
            });
        }
        while (ready.load(std::memory_order_acquire) < 2) {
            std::this_thread::yield();
        }
        go.store(true, std::memory_order_release);
        for (auto &worker : workers) {
            worker.join();
        }
        std::cout << " " << name << ": loaded=" << outcomes[0].loaded << "/"
                  << outcomes[1].loaded << " program=" << outcomes[0].program << "/"
                  << outcomes[1].program << " graphs=" << outcomes[0].graphs << "/"
                  << outcomes[1].graphs << '\n';
        if (!outcomes[0].detail.empty()) {
            std::cout << outcomes[0].detail;
        }
        if (!outcomes[1].detail.empty()) {
            std::cout << outcomes[1].detail;
        }
        check(
            outcomes[0].loaded && outcomes[1].loaded,
            std::string(name) + ": both contexts load the entry module");
        check(
            outcomes[0].program && outcomes[1].program,
            std::string(name) + ": both contexts hold an entry program");
        check(
            outcomes[0].graphs == outcomes[1].graphs && outcomes[0].graphs != 0,
            std::string(name) + ": both entry programs hold the same graphs");
    };
    round("cold");
    check(
        std::filesystem::exists(container, ignored),
        "the library's container stands beside its source after the cold round");
    round("warm");
}

/// The export table of the program of its own the context compiled last. The table belongs to the
/// compiler's builder, which the context keeps in `Context::programBuildSessions` as an opaque
/// pointer; the compiler's header is included by this file for that access alone. The order a
/// program brings to a module is only held in that table: the runtime program holds no export list,
/// the interface a container carries is sorted by module and name, and the semantic model reads the
/// context's own program. A second program's export order is what the check below is about, so it
/// reads the second program's table itself.
camel::core::module::ProgramExports &exportsOfLastOwnProgram(
    const std::shared_ptr<camel::core::context::Context> &context) {
    using camel::compile::gir::Builder;
    std::shared_ptr<void> &session = context->programBuildSessions().back();
    return static_cast<Builder *>(session.get())->exports();
}

/// The names a program brings to `module` in the order it visits them: one name per exported
/// entity, the program's own names in the order they were declared and the module's native names
/// after them.
std::vector<std::string> exportedOrderOf(
    camel::core::module::ProgramExports &exports, const camel::core::module::Module &module) {
    std::vector<std::string> order;
    exports.forEachExportedEntity(
        module,
        [&](const Reference &ref, const camel::core::module::entity &) {
            order.push_back(ref.toString());
        });
    return order;
}

std::shared_ptr<camel::core::module::UserDefinedModule> importedModule(
    const std::shared_ptr<camel::core::module::UserDefinedModule> &module, const std::string &name) {
    for (const camel::core::module::Module::ImportSite &site : module->importSites()) {
        if (site.mod != nullptr && site.mod->name() == name) {
            return std::dynamic_pointer_cast<camel::core::module::UserDefinedModule>(site.mod);
        }
    }
    return nullptr;
}

/// A second program compiled in a context that already compiled the entry program exports a module
/// in the order the same program compiled alone does. The fixtures declare a type, an operator
/// overload, a plain function and a generic function, so a program's view of the library holds
/// program names before the library's native names, and the entry program's body uses a generic
/// function of the library so that program exports names beyond its declaration; a view the entry
/// program left behind would put those names into the second program's view.
void checkSecondProgramExportOrder(const std::filesystem::path &root) {
    using camel::core::context::Context;
    using camel::core::error::Diagnostics;
    using camel::core::error::DiagsConfig;
    using camel::core::module::CompileStage;
    using camel::core::module::ProgramExports;
    using camel::core::module::UserDefinedModule;
    using camel::core::module::compileForLoad;

    std::cout << "== a second program's export order\n";
    camel::ScopedRuntime runtime;
    camel::boot();
    camel_install_compiler_provider();

    const std::filesystem::path dir = root / "two_programs";
    std::error_code ignored;
    std::filesystem::create_directories(dir, ignored);
    {
        std::ofstream lib(dir / "two_programs_lib.cml", std::ios::binary | std::ios::trunc);
        lib << "export type Box = { v: int }\n"
               "\n"
               "export func operator +(a: Box, b: Box) => Box {\n"
               "    return { v: a.v + b.v }\n"
               "}\n"
               "\n"
               "export func mk(n: int) => Box {\n"
               "    return { v: n }\n"
               "}\n"
               "\n"
               "export func identity::<T>(x: T) => T {\n"
               "    return x\n"
               "}\n";
    }
    {
        std::ofstream mainFile(dir / "two_programs_main.cml", std::ios::binary | std::ios::trunc);
        mainFile << "import two_programs_lib\n"
                    "\n"
                    "func main() sync {\n"
                    "    let box = two_programs_lib::mk(2)\n"
                    "    println(box.v)\n"
                    "    println(two_programs_lib::identity(7))\n"
                    "}\n";
    }
    {
        std::ofstream secondFile(
            dir / "two_programs_second.cml", std::ios::binary | std::ios::trunc);
        secondFile << "import two_programs_lib\n"
                      "\n"
                      "export func entry() => int {\n"
                      "    let box = two_programs_lib::mk(2)\n"
                      "    return box.v + two_programs_lib::identity(7)\n"
                      "}\n";
    }

    const std::string dirText = camel::utils::pathToUtf8(dir);
    const auto makeContext    = [&]() {
        return Context::create(
            camel::core::context::EntryConfig{
                .entryDir    = dirText,
                .entryFile   = camel::utils::pathToUtf8(dir / "two_programs_main.cml"),
                .searchPaths = camel::utils::buildModuleSearchPaths(dirText),
            },
            DiagsConfig{});
    };
    const auto loadModule =
        [&](const std::shared_ptr<Context> &context, const std::string &file) {
            const std::string path = camel::utils::pathToUtf8(dir / file);
            auto diagnostics =
                std::make_shared<Diagnostics>("camel-unitcache", path);
            auto parser = std::make_shared<camel::parse::CamelParser>(diagnostics);
            auto module = std::make_shared<UserDefinedModule>(
                camel::utils::moduleNameOfFile(path), path, context, parser);
            std::ifstream sourceFile(dir / file);
            parser->parse(sourceFile);
            return module;
        };

    // The context that compiles the entry program and then the second program: the library is
    // declared from the source tree the entry program's compile read (no container stands before
    // the first compile), and the second program's declaration of it reuses that tree.
    auto withFirst = makeContext();
    auto first     = loadModule(withFirst, "two_programs_main.cml");
    withFirst->setMainModule(first);
    compileForLoad(first, CompileStage::Done);
    check(first->loaded(), "the first program compiles");
    auto libInFirst = importedModule(first, "two_programs_lib");
    auto secondInFirst = loadModule(withFirst, "two_programs_second.cml");
    std::string problem;
    std::shared_ptr<void> secondRoot;
    const auto secondStatus = secondInFirst->compileAsProgram("entry", problem, secondRoot, nullptr);
    check(
        secondStatus == UserDefinedModule::ProgramStatus::Built && secondRoot != nullptr,
        "the second program compiles in the context that compiled the first");
    if (libInFirst == nullptr || secondStatus != UserDefinedModule::ProgramStatus::Built) {
        if (!problem.empty()) {
            std::cout << "     second program said: " << problem << '\n';
        }
        return;
    }
    ProgramExports &secondExports = exportsOfLastOwnProgram(withFirst);
    const std::vector<std::string> inFirstContext = exportedOrderOf(secondExports, *libInFirst);

    // The same program compiled alone in a fresh context: its own declaration of the library, and
    // nothing another program exported for it.
    auto alone      = makeContext();
    auto secondAlone = loadModule(alone, "two_programs_second.cml");
    std::string aloneProblem;
    std::shared_ptr<void> aloneRoot;
    const auto aloneStatus = secondAlone->compileAsProgram("entry", aloneProblem, aloneRoot, nullptr);
    check(
        aloneStatus == UserDefinedModule::ProgramStatus::Built && aloneRoot != nullptr,
        "the second program compiles alone");
    if (aloneStatus != UserDefinedModule::ProgramStatus::Built) {
        if (!aloneProblem.empty()) {
            std::cout << "     the alone program said: " << aloneProblem << '\n';
        }
        return;
    }
    auto libInAlone = importedModule(secondAlone, "two_programs_lib");
    if (libInAlone == nullptr) {
        check(false, "the alone program holds the library's module");
        return;
    }
    ProgramExports &aloneExports = exportsOfLastOwnProgram(alone);
    const std::vector<std::string> aloneOrder = exportedOrderOf(aloneExports, *libInAlone);

    std::cout << " after the first program:";
    for (const std::string &name : inFirstContext) {
        std::cout << ' ' << name;
    }
    std::cout << "\n alone:";
    for (const std::string &name : aloneOrder) {
        std::cout << ' ' << name;
    }
    std::cout << '\n';
    check(
        inFirstContext == aloneOrder,
        "the second program exports the library in the order the program compiled alone does");
}

/// A type a C++ module registered has a stable description even when its declaration is outside a
/// module: the pair the module registered it under is the identity the description writes, and a
/// reader resolves the pair in its own process. An enum prototype registered that way round-trips
/// to the very type the module registered, and a pair no module registered is refused with the pair
/// named.
void checkStableNativeTypes() {
    using namespace camel::core::type;
    EnumDecl *decl = EnumDecl::create("Kind", {});
    decl->define({EnumVariant{.name = "First"}, EnumVariant{.name = "Second"}});
    EnumType *kind = decl->prototype();
    check(
        kind != nullptr && kind->decl() != nullptr && kind->decl()->module() == nullptr,
        "the check's enum is a prototype declared outside a module");
    registerNativeType("unitcache_probe", "Kind", kind);
    std::string bytes;
    std::string detail;
    check(
        encodeStableType(kind, bytes, detail),
        "a type a module registered has a stable description: " + detail);
    Type *read = nullptr;
    std::string readDetail;
    check(
        decodeStableType(bytes, read, readDetail),
        "the native type's description reads back: " + readDetail);
    check(read == kind, "the description names the very type the module registered");
    std::string again;
    std::string againDetail;
    check(
        read != nullptr && encodeStableType(read, again, againDetail) && again == bytes,
        "the native type's description is canonical: read and written again it is the same bytes");
    // The same bytes with the name moved to a pair no module registered: the read refuses and says
    // which type of which module it would have needed.
    std::string missing = bytes;
    const std::size_t named = missing.rfind("Kind");
    if (named != std::string::npos) {
        missing[named + 3] = 'e';
    }
    Type *unregistered = nullptr;
    std::string missingDetail;
    check(
        named != std::string::npos &&
            !decodeStableType(missing, unregistered, missingDetail) &&
            missingDetail.find("unitcache_probe::Kine") != std::string::npos,
        "a native type no module registered is refused, naming the pair: " + missingDetail);
    // A type declared outside a module that no module registered has no stable description: the
    // writer refuses it, which is the answer a unit whose graph names one gets, and the unit stays
    // uncached.
    EnumDecl *looseDecl = EnumDecl::create("Unregistered", {});
    looseDecl->define({EnumVariant{.name = "First"}, EnumVariant{.name = "Second"}});
    EnumType *loose = looseDecl->prototype();
    std::string looseBytes;
    std::string looseDetail;
    check(
        loose != nullptr && !encodeStableType(loose, looseBytes, looseDetail) &&
            looseDetail.find("no declaration in a module") != std::string::npos,
        "a type no module registered has no stable description: " + looseDetail);
}

/// A tagged tuple's description is its tag and its payload type: `T?` is its payload or the null
/// arm, `T!` is its payload or its error, and the error type is part of the form itself. A reader
/// rebuilds the tagged form from that payload, so a fallible tuple has a description at all while a
/// nullable tuple's bytes are the ones it had before; both read back as the type written, written
/// again as the same bytes, and a tuple whose member is a fallible tuple names that member by the
/// member's own form and payload.
void checkStableTaggedTuples() {
    using namespace camel::core::type;
    Type *text          = Type::String();
    TupleType *nullable = TupleType::nullable(text);
    TupleType *fallible = TupleType::fallible(text);
    check(nullable != nullptr && fallible != nullptr, "the check's tagged tuples are made");
    if (nullable == nullptr || fallible == nullptr) {
        return;
    }
    std::string detail;
    std::string nullableBytes;
    check(
        encodeStableType(nullable, nullableBytes, detail),
        "a nullable tuple has a stable description: " + detail);
    check(
        nullableBytes == std::string("\x15\x01\x01\x00\x00\x00\x07", 7),
        "a nullable tuple's description is the tag, the nullable form and its payload type");
    std::string fallibleBytes;
    check(
        encodeStableType(fallible, fallibleBytes, detail),
        "a fallible tuple has a stable description: " + detail);
    check(
        fallibleBytes == std::string("\x15\x02\x01\x00\x00\x00\x07", 7),
        "a fallible tuple's description is the tag, the fallible form and its payload type");
    Type *readNullable = nullptr;
    Type *readFallible = nullptr;
    std::string readDetail;
    check(
        decodeStableType(nullableBytes, readNullable, readDetail) && readNullable == nullable,
        "a nullable tuple's description reads back as the type written: " + readDetail);
    check(
        decodeStableType(fallibleBytes, readFallible, readDetail) && readFallible == fallible,
        "a fallible tuple's description reads back as the type written: " + readDetail);
    std::string again;
    check(
        readNullable != nullptr && encodeStableType(readNullable, again, detail) &&
            again == nullableBytes,
        "a nullable tuple's description is written again as the same bytes");
    again.clear();
    check(
        readFallible != nullptr && encodeStableType(readFallible, again, detail) &&
            again == fallibleBytes,
        "a fallible tuple's description is written again as the same bytes");
    TupleType *holding = TupleType::create(std::vector<Type *>{text, fallible});
    std::string holdingBytes;
    check(
        holding != nullptr && encodeStableType(holding, holdingBytes, detail),
        "a tuple that holds a fallible tuple has a stable description: " + detail);
    check(
        holdingBytes ==
            std::string("\x15\x00\x02\x00\x00\x00\x07\x15\x02\x01\x00\x00\x00\x07", 14),
        "a tuple's fallible member is described by the member's tag, form and payload type");
    Type *readHolding = nullptr;
    check(
        decodeStableType(holdingBytes, readHolding, readDetail) && readHolding == holding,
        "a tuple holding a fallible tuple reads back as the type written: " + readDetail);
    again.clear();
    check(
        readHolding != nullptr && encodeStableType(readHolding, again, detail) &&
            again == holdingBytes,
        "a tuple holding a fallible tuple is written again as the same bytes");
}

/// One unit body, twice through the format, then twice through a program's numbering, then once
/// through a container.
///
/// The body is the unit's own bytes (`unit_body.h`): two graphs, one of them calling a graph of its
/// own unit and the graphs of two other units. Three things are asked of it. First, that the bytes
/// are canonical -- decoding them and encoding the result gives the same bytes, which is what lets a
/// container count a payload and check it. Second, that a callee of another unit is stored as that
/// unit's key and an id, so that naming the same two units in another order lands every callee on
/// the same graph: the program numbers move with the unit's base, the identity does not. Third, that
/// a container carrying the body reads it back unchanged and answers `Hit`, because the loading half
/// is wired into the cache.
int checkBody() {
    std::cout << "== the body's bytes\n";
    camel::compile::cache::UnitBody body;
    body.unit         = "unit_check";
    body.segmentCount = 2;
    body.typeTable    = {"\x01", "\x02"};
    camel::compile::cache::UnitInterface bodyInterface;
    bodyInterface.entries = {
        {"unit_check", "f", "(x: int) => int", 0},
        {"unit_check", "f", "(x: int, y: int) => int", 1},
    };
    const camel::compile::cache::UnitInterfaceEncoding bodyInterfaceEncoded =
        camel::compile::cache::encodeUnitInterface(bodyInterface);
    check(bodyInterfaceEncoded.encoded, "the body's interface encodes");
    if (!bodyInterfaceEncoded.encoded) {
        std::cout << "     interface encode said: " << bodyInterfaceEncoded.detail << '\n';
        return 1;
    }
    body.interfaceBytes = bodyInterfaceEncoded.bytes;

    camel::compile::cache::UnitBodyGraph first;
    first.localId = 0;
    first.segment = 0;
    first.block   = "block-of-graph-0";
    first.callees.push_back({false, 1, 0, 0u, "", ""});

    camel::compile::cache::UnitBodyGraph second;
    second.localId = 1;
    second.segment = 0;
    second.block   = "block-of-graph-1";
    second.callees.push_back({true, 0, 2, 0u, "math", ""});
    second.callees.push_back({true, 0, 0, 0u, "app", ""});

    camel::compile::cache::UnitBodyGraph instance;
    instance.localId         = 0;
    instance.segment         = 1;
    instance.instanceKey     = "key-of-instance";
    instance.templateName    = "pick";
    instance.templateNamespace = {"unit_check"};
    instance.instanceName    = "pick<int>";
    instance.qualifiedName   = "unit_check::pick<int>";
    instance.signature       = "(x: int) => int";
    instance.closedSignature = "(x: int) => int!";
    instance.block           = "block-of-graph-2";
    instance.callees.push_back({false, 0, 0, 0u, "", ""});

    body.graphs = {first, second, instance};

    const camel::compile::cache::UnitBodyEncoding once = camel::compile::cache::encodeUnitBody(body);
    check(once.encoded, "the body encodes");
    if (!once.encoded) {
        std::cout << "     encode said: " << once.detail << '\n';
        return 1;
    }
    std::cout << "the body as bytes, " << once.bytes.size() << " bytes\n";

    camel::compile::cache::UnitBody decoded;
    std::string why;
    const bool decodes = camel::compile::cache::decodeUnitBody(once.bytes, decoded, why);
    check(decodes, "the bytes decode as a body");
    if (!decodes) {
        std::cout << "     decode said: " << why << '\n';
        return 1;
    }
    check(
        decoded.unit == body.unit && decoded.interfaceBytes == body.interfaceBytes &&
            decoded.segmentCount == body.segmentCount && decoded.graphs.size() == 3,
        "the unit's name, its interface, its segments and its three graphs came back");
    check(
        decoded.graphs.size() == 3 && decoded.graphs[0].block == first.block &&
            decoded.graphs[1].block == second.block && decoded.graphs[2].block == instance.block,
        "the unit's graph blocks came back byte for byte");
    check(
        decoded.typeTable == body.typeTable,
        "the unit's type table came back in the order it was written");
    check(
        decoded.graphs[1].callees.size() == 2 && decoded.graphs[1].callees[0].external &&
            decoded.graphs[1].callees[0].moduleKey == "math" &&
            decoded.graphs[1].callees[0].localId == 2,
        "a callee of another unit came back as its unit's key and the graph's id in it");
    check(
        decoded.graphs[2].instanceKey == instance.instanceKey &&
            decoded.graphs[2].templateName == instance.templateName &&
            decoded.graphs[2].templateNamespace == instance.templateNamespace &&
            decoded.graphs[2].instanceName == instance.instanceName &&
            decoded.graphs[2].qualifiedName == instance.qualifiedName &&
            decoded.graphs[2].signature == instance.signature &&
            decoded.graphs[2].closedSignature == instance.closedSignature,
        "the instance graph came back with its key and the identity its manifest row prints");
    check(
        decoded.graphs[0].instanceKey.empty() && decoded.graphs[0].instanceName.empty() &&
            decoded.graphs[0].templateNamespace.empty() && decoded.graphs[1].instanceKey.empty() &&
            decoded.graphs[1].instanceName.empty(),
        "the declared graphs came back with no instance identity");
    check(
        decoded.graphs[0].callees.size() == 1 && !decoded.graphs[0].callees[0].external &&
            decoded.graphs[0].callees[0].segment == 1 &&
            decoded.graphs[0].callees[0].localId == 0,
        "a callee of this unit came back as the segment and the ordinal inside it");

    const camel::compile::cache::UnitBodyEncoding twice =
        camel::compile::cache::encodeUnitBody(decoded);
    check(
        twice.encoded && twice.bytes == once.bytes,
        "the body read back is the body written, byte for byte");
    std::cout << "sha256 of the bytes written:    " << camel::utils::sha256Hex(once.bytes) << '\n';
    std::cout << "sha256 of the bytes re-encoded: " << camel::utils::sha256Hex(twice.bytes) << '\n';

    // A body whose graphs carry graphs written inside them: the nested records sit in their
    // owner's `nested` list, the owner lists them in its `subGraphs` in order, a nested graph may
    // carry graphs of its own, and a callee of a nested graph names it by segment 2, the unit-local
    // id of the graph that writes it and its ordinal inside that owner's list.
    {
        camel::compile::cache::UnitBody nestedBody;
        nestedBody.unit           = body.unit;
        nestedBody.interfaceBytes = body.interfaceBytes;
        nestedBody.segmentCount   = 1;
        nestedBody.typeTable      = body.typeTable;

        camel::compile::cache::UnitBodyGraph grandchild;
        grandchild.segment = 2;
        grandchild.localId = 0;
        grandchild.block   = "block-of-grandchild";
        grandchild.callees.push_back({false, 0, 0, 0u, "", ""});

        camel::compile::cache::UnitBodyGraph childA;
        childA.segment = 2;
        childA.localId = 0;
        childA.block   = "block-of-child-a";
        childA.callees.push_back({true, 0, 2, 0u, "math", ""});
        childA.nested.push_back(grandchild);
        childA.subGraphs.push_back({1u, 0u, 0u});

        camel::compile::cache::UnitBodyGraph childB;
        childB.segment = 2;
        childB.localId = 1;
        childB.block   = "block-of-child-b";

        camel::compile::cache::UnitBodyGraph childC;
        childC.segment = 2;
        childC.localId = 0;
        childC.block   = "block-of-child-c";
        childC.callees.push_back({false, 0, 1, 0u, "", ""});

        camel::compile::cache::UnitBodyGraph owner;
        owner.segment = 0;
        owner.localId = 0;
        owner.block   = "block-of-owner";
        owner.callees.push_back({false, 2, 0, 0u, "", ""});
        owner.callees.push_back({false, 2, 0, 2u, "", ""});
        owner.nested.push_back(childA);
        owner.nested.push_back(childB);
        owner.subGraphs.push_back({1u, 0u, 0u});
        owner.subGraphs.push_back({1u, 0u, 1u});

        camel::compile::cache::UnitBodyGraph secondOwner;
        secondOwner.segment = 0;
        secondOwner.localId = 1;
        secondOwner.block   = "block-of-second-owner";
        secondOwner.nested.push_back(childC);
        secondOwner.subGraphs.push_back({0u, 0u, 0u});
        secondOwner.subGraphs.push_back({1u, 0u, 0u});

        nestedBody.graphs = {owner, secondOwner};

        const camel::compile::cache::UnitBodyEncoding nestedOnce =
            camel::compile::cache::encodeUnitBody(nestedBody);
        check(nestedOnce.encoded, "the body with nested graphs encodes");
        if (!nestedOnce.encoded) {
            std::cout << "     encode said: " << nestedOnce.detail << '\n';
        }
        camel::compile::cache::UnitBody nestedRead;
        std::string nestedWhy;
        const bool nestedDecodes =
            nestedOnce.encoded &&
            camel::compile::cache::decodeUnitBody(nestedOnce.bytes, nestedRead, nestedWhy);
        check(nestedDecodes, "the body with nested graphs decodes");
        if (!nestedDecodes) {
            std::cout << "     decode said: " << nestedWhy << '\n';
        }
        const camel::compile::cache::UnitBodyEncoding nestedTwice =
            nestedDecodes ? camel::compile::cache::encodeUnitBody(nestedRead)
                          : camel::compile::cache::UnitBodyEncoding{};
        check(
            nestedTwice.encoded && nestedTwice.bytes == nestedOnce.bytes,
            "the body with nested graphs read back is the body written, byte for byte");
        check(
            nestedDecodes && nestedRead.graphs.size() == 2 &&
                nestedRead.graphs[0].nested.size() == 2 &&
                nestedRead.graphs[0].nested[0].nested.size() == 1 &&
                nestedRead.graphs[0].nested[0].nested[0].block == grandchild.block &&
                nestedRead.graphs[0].nested[1].block == childB.block &&
                nestedRead.graphs[1].nested.size() == 1 &&
                nestedRead.graphs[1].nested[0].block == childC.block,
            "the nested graphs came back with their owners and their blocks");
        check(
            nestedDecodes && nestedRead.graphs[0].subGraphs.size() == 2 &&
                nestedRead.graphs[0].subGraphs[0].kind == 1 &&
                nestedRead.graphs[0].subGraphs[0].localId == 0 &&
                nestedRead.graphs[0].subGraphs[1].localId == 1 &&
                nestedRead.graphs[1].subGraphs.size() == 2 &&
                nestedRead.graphs[1].subGraphs[0].kind == 0 &&
                nestedRead.graphs[1].subGraphs[0].segment == 0 &&
                nestedRead.graphs[1].subGraphs[0].localId == 0 &&
                nestedRead.graphs[1].subGraphs[1].kind == 1 &&
                nestedRead.graphs[0].nested[0].subGraphs.size() == 1 &&
                nestedRead.graphs[0].nested[0].subGraphs[0].localId == 0,
            "each graph's subGraphs list came back in the order it was written");
        check(
            nestedDecodes && nestedRead.graphs[0].callees.size() == 2 &&
                nestedRead.graphs[0].callees[0].segment == 2 &&
                nestedRead.graphs[0].callees[0].nestedOwner == 0 &&
                nestedRead.graphs[0].callees[0].localId == 0 &&
                nestedRead.graphs[0].callees[1].segment == 2 &&
                nestedRead.graphs[0].callees[1].nestedOwner == 2 &&
                nestedRead.graphs[0].callees[1].localId == 0 &&
                !nestedRead.graphs[0].callees[1].external &&
                nestedRead.graphs[0].nested[0].callees.size() == 1 &&
                nestedRead.graphs[0].nested[0].callees[0].external &&
                nestedRead.graphs[0].nested[0].callees[0].moduleKey == "math",
            "a nested callee came back with its owner and its ordinal, and an external callee of a "
            "nested graph with its unit's key");

        // The same body resolved under a numbering: the nested graphs take the numbers the caller
        // gives them, one per nested graph in the body's pre-order, and a nested callee lands on
        // its own nested graph's number.
        std::vector<camel::compile::cache::UnitNumbering> nestedNumberings(2);
        nestedNumberings[0].moduleKey          = "unit_check";
        nestedNumberings[0].graphCount         = 2;
        nestedNumberings[0].firstGraphNumber   = 10;
        nestedNumberings[1].moduleKey          = "math";
        nestedNumberings[1].graphCount         = 4;
        nestedNumberings[1].firstGraphNumber   = 20;
        const std::vector<std::uint32_t> nestedNumbers = {101, 102, 103, 104};
        std::vector<std::vector<camel::compile::cache::UnitBodyCalleeTarget>> nestedResolved;
        std::string nestedResolveWhy;
        const bool resolved = camel::compile::cache::resolveUnitBody(
            nestedRead, nestedNumberings, nestedResolved, nestedResolveWhy, nestedNumbers);
        check(resolved, "the body with nested graphs resolves its callees");
        if (!resolved) {
            std::cout << "     resolve said: " << nestedResolveWhy << '\n';
        }
        check(
            resolved && nestedResolved.size() == 6 && nestedResolved[0].size() == 2 &&
                nestedResolved[0][0].programGraphNumber == 101 &&
                nestedResolved[0][1].programGraphNumber == 102 &&
                nestedResolved[2].size() == 1 &&
                nestedResolved[2][0].programGraphNumber == 22 &&
                nestedResolved[3].size() == 1 &&
                nestedResolved[3][0].programGraphNumber == 10 &&
                nestedResolved[5].size() == 1 &&
                nestedResolved[5][0].programGraphNumber == 11,
            "a nested callee resolves to the number its nested graph was given");
        check(
            !resolved ||
                (nestedResolved[0][0].moduleKey == "unit_check" &&
                 nestedResolved[0][0].localId == 0 &&
                 nestedResolved[0][1].moduleKey == "unit_check" &&
                 nestedResolved[0][1].localId == 0),
            "a nested callee's target names the unit, its owner's graph and its ordinal");

        // A body whose nested entries or nested callees disagree with the records it carries is
        // refused before it is written, so a corrupt nested record reads as no body at all.
        camel::compile::cache::UnitBodyGraph reordered = owner;
        reordered.subGraphs = {{1u, 0u, 1u}, {1u, 0u, 0u}};
        camel::compile::cache::UnitBody outOfOrder = nestedBody;
        outOfOrder.graphs[0]                       = reordered;
        check(
            !camel::compile::cache::encodeUnitBody(outOfOrder).encoded,
            "a graph that lists its nested graphs out of order is refused");

        camel::compile::cache::UnitBodyGraph shortList = owner;
        shortList.subGraphs                            = {{1u, 0u, 0u}};
        camel::compile::cache::UnitBody shortBody      = nestedBody;
        shortBody.graphs[0]                            = shortList;
        check(
            !camel::compile::cache::encodeUnitBody(shortBody).encoded,
            "a graph that holds two nested graphs and lists one in its subgraphs is refused");

        camel::compile::cache::UnitBodyGraph wrongNumber = childB;
        wrongNumber.localId                              = 5;
        camel::compile::cache::UnitBody notNumbered      = nestedBody;
        notNumbered.graphs[0].nested[1]                  = wrongNumber;
        check(
            !camel::compile::cache::encodeUnitBody(notNumbered).encoded,
            "a nested graph not numbered by its position in its owner's list is refused");

        camel::compile::cache::UnitBody outsideOwner = nestedBody;
        outsideOwner.graphs[0].callees.push_back({false, 2, 0, 9u, "", ""});
        check(
            !camel::compile::cache::encodeUnitBody(outsideOwner).encoded,
            "a nested callee whose owner is outside the body is refused");

        camel::compile::cache::UnitBody outsideOrdinal = nestedBody;
        outsideOrdinal.graphs[0].callees.push_back({false, 2, 5, 0u, "", ""});
        check(
            !camel::compile::cache::encodeUnitBody(outsideOrdinal).encoded,
            "a nested callee whose ordinal the owner does not hold is refused");

        camel::compile::cache::UnitBody topLevelOnTwo = nestedBody;
        topLevelOnTwo.graphs[0].segment               = 2;
        check(
            !camel::compile::cache::encodeUnitBody(topLevelOnTwo).encoded,
            "a top-level graph that says segment 2 is refused");
    }

    camel::compile::cache::UnitInterface interfaceRead;
    std::string interfaceReadWhy;
    check(
        camel::compile::cache::decodeUnitInterface(
            decoded.interfaceBytes, interfaceRead, interfaceReadWhy),
        "the body's interface decodes on its own");
    check(
        interfaceRead.entries.size() == 2 && interfaceRead.entries[0].name == "f" &&
            interfaceRead.entries[0].signature == "(x: int) => int" &&
            interfaceRead.entries[0].localId == 0 && interfaceRead.entries[1].name == "f" &&
            interfaceRead.entries[1].signature == "(x: int, y: int) => int" &&
            interfaceRead.entries[1].localId == 1,
        "both overloads of the name come back with their signature and local graph");
    const camel::compile::cache::UnitInterfaceEncoding interfaceTwice =
        camel::compile::cache::encodeUnitInterface(interfaceRead);
    check(
        interfaceTwice.encoded && interfaceTwice.bytes == body.interfaceBytes,
        "the interface read back is the interface written, byte for byte");

    camel::compile::cache::UnitInterface notAnInterface;
    std::string notAnInterfaceWhy;
    check(
        !camel::compile::cache::decodeUnitInterface(
            "not an interface", notAnInterface, notAnInterfaceWhy),
        "bytes that are not an interface are refused");
    camel::compile::cache::UnitInterface duplicateInterface;
    duplicateInterface.entries = {
        {"unit_check", "f", "(x: int) => int", 0},
        {"unit_check", "g", "(x: int) => int", 1},
    };
    const camel::compile::cache::UnitInterfaceEncoding distinctInterface =
        camel::compile::cache::encodeUnitInterface(duplicateInterface);
    check(distinctInterface.encoded, "two signatures for one name encode");
    if (distinctInterface.encoded) {
        std::string duplicateBytes = distinctInterface.bytes;
        const std::size_t gAt      = duplicateBytes.find('g', 16);
        check(gAt != std::string::npos, "the second entry's name is in the interface");
        if (gAt != std::string::npos) {
            duplicateBytes[gAt] = 'f';
            camel::compile::cache::UnitInterface duplicateRead;
            std::string duplicateWhy;
            check(
                !camel::compile::cache::decodeUnitInterface(
                    duplicateBytes, duplicateRead, duplicateWhy),
                "an interface naming one function signature twice is refused");
        }
    }
    camel::compile::cache::UnitInterface duplicateKeys;
    duplicateKeys.entries = {
        {"unit_check", "f", "(x: int) => int", 0},
        {"unit_check", "f", "(x: int) => int", 1},
    };
    check(
        !camel::compile::cache::encodeUnitInterface(duplicateKeys).encoded,
        "encoding an interface that names one function signature twice is refused");

    // The template section: an exported generic function's declaration travels with the interface,
    // so what an importer builds its instances from is part of the bytes and of the fingerprint the
    // bytes are hashed into.
    camel::compile::cache::UnitInterface withTemplate;
    withTemplate.entries = {{"unit_check", "f", "(x: int) => int", 0}};
    camel::compile::cache::UnitInterfaceTemplate declared;
    declared.module    = "unit_check";
    declared.name      = "pick";
    declared.overload  = "1";
    declared.signature = "(a: T, b: T) => T";
    declared.digest    = "sha256:aa";
    declared.reached   = {"function unit_check::helper sig=(n: int) => int captures="};
    withTemplate.templates = {declared};
    const camel::compile::cache::UnitInterfaceEncoding withTemplateEncoded =
        camel::compile::cache::encodeUnitInterface(withTemplate);
    check(withTemplateEncoded.encoded, "an interface carrying a template encodes");
    if (withTemplateEncoded.encoded) {
        camel::compile::cache::UnitInterface templateRead;
        std::string templateWhy;
        check(
            camel::compile::cache::decodeUnitInterface(
                withTemplateEncoded.bytes, templateRead, templateWhy) &&
                templateRead.templates.size() == 1 && templateRead.entries.size() == 1 &&
                templateRead.templates[0].module == "unit_check" &&
                templateRead.templates[0].name == "pick" &&
                templateRead.templates[0].overload == "1" &&
                templateRead.templates[0].signature == "(a: T, b: T) => T" &&
                templateRead.templates[0].digest == "sha256:aa" &&
                templateRead.templates[0].reached == declared.reached,
            "the template comes back with its name, overload, signature, digest and reached facts");
        const camel::compile::cache::UnitInterfaceEncoding templateTwice =
            camel::compile::cache::encodeUnitInterface(templateRead);
        check(
            templateTwice.encoded && templateTwice.bytes == withTemplateEncoded.bytes,
            "the interface carrying a template read back is the interface written, byte for byte");

        camel::compile::cache::UnitInterface movedDigest = withTemplate;
        movedDigest.templates[0].digest                  = "sha256:bb";
        const camel::compile::cache::UnitInterfaceEncoding movedEncoded =
            camel::compile::cache::encodeUnitInterface(movedDigest);
        check(
            movedEncoded.encoded && movedEncoded.bytes != withTemplateEncoded.bytes,
            "a moved template digest moves the interface bytes");

        camel::compile::cache::UnitInterface unsortedReached = withTemplate;
        unsortedReached.templates[0].reached                 = {"function b", "function a", "function b"};
        const camel::compile::cache::UnitInterfaceEncoding sortedEncoded =
            camel::compile::cache::encodeUnitInterface(unsortedReached);
        camel::compile::cache::UnitInterface sortedRead;
        std::string sortedWhy;
        check(
            sortedEncoded.encoded &&
                camel::compile::cache::decodeUnitInterface(sortedEncoded.bytes, sortedRead, sortedWhy) &&
                sortedRead.templates.size() == 1 &&
                sortedRead.templates[0].reached ==
                    std::vector<std::string>{"function a", "function b"},
            "reached facts out of order encode in canonical order and a repeat is kept once");

        camel::compile::cache::UnitInterface repeatedTemplate = withTemplate;
        repeatedTemplate.templates.push_back(declared);
        check(
            !camel::compile::cache::encodeUnitInterface(repeatedTemplate).encoded,
            "one template named twice is refused when encoding");

        // The template section is what makes an interface this format's: bytes that stop inside
        // the count are an older format, not a template-less interface.
        camel::compile::cache::UnitInterface shortRead;
        std::string shortWhy;
        check(
            !camel::compile::cache::decodeUnitInterface(
                std::string_view(withTemplateEncoded.bytes)
                    .substr(0, withTemplateEncoded.bytes.size() - 4),
                shortRead, shortWhy),
            "an interface that ends before its template count is refused");
        camel::compile::cache::UnitInterface trailingRead;
        std::string trailingWhy;
        check(
            !camel::compile::cache::decodeUnitInterface(
                withTemplateEncoded.bytes + std::string(1, '\0'), trailingRead, trailingWhy),
            "an interface with bytes after its template section is refused");
    }

    camel::compile::cache::UnitBody bodyWithBadInterface = body;
    bodyWithBadInterface.interfaceBytes                  = "not an interface";
    check(
        !camel::compile::cache::encodeUnitBody(bodyWithBadInterface).encoded,
        "a body whose interface is not one this format writes is refused");
    camel::compile::cache::UnitBody bodyWithoutInterface = body;
    bodyWithoutInterface.interfaceBytes.clear();
    check(
        !camel::compile::cache::encodeUnitBody(bodyWithoutInterface).encoded,
        "a body with no interface is refused");
    camel::compile::cache::UnitInterface otherModule;
    otherModule.entries = {{"unit_other", "f", "() => int", 0}};
    const auto otherModuleEncoded = camel::compile::cache::encodeUnitInterface(otherModule);
    check(otherModuleEncoded.encoded, "an interface naming another module encodes");
    if (otherModuleEncoded.encoded) {
        camel::compile::cache::UnitBody bodyWithOtherModule = body;
        bodyWithOtherModule.interfaceBytes                  = otherModuleEncoded.bytes;
        check(
            !camel::compile::cache::encodeUnitBody(bodyWithOtherModule).encoded,
            "a body whose interface names another module is refused");
    }
    camel::compile::cache::UnitInterface outsideGraph;
    outsideGraph.entries = {{"unit_check", "f", "() => int", 2}};
    const auto outsideGraphEncoded = camel::compile::cache::encodeUnitInterface(outsideGraph);
    check(outsideGraphEncoded.encoded, "an interface naming a graph outside the body encodes");
    if (outsideGraphEncoded.encoded) {
        camel::compile::cache::UnitBody bodyWithOutsideGraph = body;
        bodyWithOutsideGraph.interfaceBytes                  = outsideGraphEncoded.bytes;
        check(
            !camel::compile::cache::encodeUnitBody(bodyWithOutsideGraph).encoded,
            "a body whose interface names a graph outside its own graphs is refused");
    }

    camel::compile::cache::UnitBody instanceWithoutKey = body;
    instanceWithoutKey.graphs[2].instanceKey.clear();
    check(
        !camel::compile::cache::encodeUnitBody(instanceWithoutKey).encoded,
        "an instance graph that carries no instance key is refused");
    camel::compile::cache::UnitBody declaredWithIdentity = body;
    declaredWithIdentity.graphs[0].instanceKey           = "key-of-instance";
    check(
        !camel::compile::cache::encodeUnitBody(declaredWithIdentity).encoded,
        "a declared graph that carries instance identity is refused");
    camel::compile::cache::UnitBody segmentsOutOfOrder = body;
    segmentsOutOfOrder.graphs                          = {first, instance, second};
    check(
        !camel::compile::cache::encodeUnitBody(segmentsOutOfOrder).encoded,
        "a body that puts an instance graph before a declared one is refused");
    camel::compile::cache::UnitBody ordinalGap = body;
    ordinalGap.graphs[2].localId               = 1;
    check(
        !camel::compile::cache::encodeUnitBody(ordinalGap).encoded,
        "an instance graph whose ordinal is not 0 is refused: a segment numbers from 0");
    camel::compile::cache::UnitBody calleePastSegment = body;
    calleePastSegment.graphs[0].callees[0].segment    = 1;
    calleePastSegment.graphs[0].callees[0].localId    = 1;
    check(
        !camel::compile::cache::encodeUnitBody(calleePastSegment).encoded,
        "a callee that names an ordinal its segment does not hold is refused");
    camel::compile::cache::UnitBody externalOnInstance = body;
    externalOnInstance.graphs[2].callees[0].external   = true;
    externalOnInstance.graphs[2].callees[0].segment    = 1;
    externalOnInstance.graphs[2].callees[0].moduleKey  = "math";
    check(
        !camel::compile::cache::encodeUnitBody(externalOnInstance).encoded,
        "an external callee on segment 1 is refused: another unit's graphs are its declared ones");
    const camel::compile::cache::UnitNumbering withoutInstanceNumber[] = {
        {"unit_check", 2, 1, {}}, {"math", 3, 3, {}}, {"app", 1, 6, {}}};
    std::vector<std::vector<camel::compile::cache::UnitBodyCalleeTarget>> unnumbered;
    std::string unnumberedWhy;
    check(
        !camel::compile::cache::resolveUnitBody(
            body, withoutInstanceNumber, unnumbered, unnumberedWhy),
        "a callee of an instance graph is refused when its unit has no program number for it");

    std::string versionOneBody = once.bytes;
    const std::size_t versionAt =
        sizeof(std::uint32_t) + camel::compile::cache::kBodyMagic.size();
    for (std::size_t i = 0; i < 4; ++i) {
        versionOneBody[versionAt + i] = static_cast<char>((i == 0 ? 1u : 0u) << (8 * i));
    }
    camel::compile::cache::UnitBody versionOneRead;
    std::string versionOneWhy;
    check(
        !camel::compile::cache::decodeUnitBody(versionOneBody, versionOneRead, versionOneWhy),
        "a body of version 1 is not read");
    check(
        versionOneWhy.find("version 1") != std::string::npos,
        "the refusal names the version the body carries");

    // The same two units in another order: unit_check first, then math and app; and app first, then
    // math and unit_check. Every unit's graphs get a base of their own, so the numbers move.
    const camel::compile::cache::UnitNumbering orderA[] = {
        {"unit_check", 2, 1, {4}}, {"math", 3, 3, {}}, {"app", 1, 6, {}}};
    const camel::compile::cache::UnitNumbering orderB[] = {
        {"app", 1, 1, {}}, {"math", 3, 2, {}}, {"unit_check", 2, 5, {8}}};
    std::vector<std::vector<camel::compile::cache::UnitBodyCalleeTarget>> resolvedA;
    std::vector<std::vector<camel::compile::cache::UnitBodyCalleeTarget>> resolvedB;
    std::string detailA;
    std::string detailB;
    check(
        camel::compile::cache::resolveUnitBody(decoded, orderA, resolvedA, detailA),
        "the callees resolve in the first order");
    check(
        camel::compile::cache::resolveUnitBody(decoded, orderB, resolvedB, detailB),
        "the callees resolve in the second order");
    bool sameIdentity = resolvedA.size() == resolvedB.size() && resolvedA.size() == 3;
    for (std::size_t graph = 0; sameIdentity && graph < resolvedA.size(); ++graph) {
        if (resolvedA[graph].size() != resolvedB[graph].size()) {
            sameIdentity = false;
            break;
        }
        for (std::size_t callee = 0; callee < resolvedA[graph].size(); ++callee) {
            const camel::compile::cache::UnitBodyCalleeTarget &a = resolvedA[graph][callee];
            const camel::compile::cache::UnitBodyCalleeTarget &b = resolvedB[graph][callee];
            std::cout << "order 1: graph " << graph << " calls " << a.moduleKey << ':'
                      << a.localId << " at program graph " << a.programGraphNumber << '\n';
            std::cout << "order 2: graph " << graph << " calls " << b.moduleKey << ':'
                      << b.localId << " at program graph " << b.programGraphNumber << '\n';
            if (a.moduleKey != b.moduleKey || a.localId != b.localId ||
                a.programGraphNumber == b.programGraphNumber) {
                sameIdentity = false;
            }
        }
    }
    check(
        sameIdentity,
        "the two orders name the same graph for every callee, and a different program number for "
        "each");
    const camel::compile::cache::UnitBodyEncoding afterFirstOrder =
        camel::compile::cache::encodeUnitBody(decoded);
    const camel::compile::cache::UnitBodyEncoding afterSecondOrder =
        camel::compile::cache::encodeUnitBody(decoded);
    check(
        afterFirstOrder.encoded && afterSecondOrder.encoded &&
            afterFirstOrder.bytes == once.bytes && afterSecondOrder.bytes == once.bytes,
        "the unit's body bytes are the same after both numbering orders");

    // A container that carries the body: what a compiler with a unit to write would leave beside the
    // source. The read answers `Hit` because this build can load the body, and the body bytes are
    // handed back unchanged.
    const std::filesystem::path root = scratchRoot();
    std::filesystem::create_directories(root);
    const std::string source = writeSource(root);
    UnitCacheKeys keys       = camel::compile::cache::keysForUnit(source);
    keys.importsFingerprint  = "imports:no-unit-imported-yet";
    keys.compilerFingerprint = "compiler:the-build-that-wrote-it";
    keys.graphFormatVersion  = 3;
    keys.optionsHash         = 0x0000abcu;

    const camel::compile::cache::UnitCacheWrite written =
        camel::compile::cache::writeUnitCache(keys, recordOfTheUnit(), once.bytes);
    check(written.written, "the container with the unit's body was written");
    if (!written.written) {
        std::cout << "     write said: " << written.detail << '\n';
    }
    std::cout << "container: " << camel::compile::cache::unitCachePath(source) << '\n';

    const camel::compile::cache::UnitCacheReading carried =
        camel::compile::cache::readUnitCache(keys);
    std::cout << "read back: " << camel::compile::cache::outcomeName(carried.outcome) << " ("
              << carried.detail << ")\n";
    check(carried.bodyPresent, "the file carried the unit's body");
    check(
        carried.bodyBytes == once.bytes,
        "the body read out of the container is the body written, byte for byte");
    check(
        carried.outcome == UnitCacheOutcome::Hit,
        "a container with a body is a hit: the loading half is wired");
    check(
        camel::compile::cache::unitBodyLoadable(),
        "the cache takes a body");
    check(
        carried.recordPresent &&
            camel::compile::cache::renderUnitRecord(carried.record) ==
                camel::compile::cache::renderUnitRecord(recordOfTheUnit()),
        "the record came back beside the body");

    // A container whose body says version 1 is not a body this build reads: the answer is
    // `Unreadable`, not `RecordOnly`, because the bytes are not one this format wrote.
    const std::filesystem::path containerPath =
        camel::utils::pathFromUtf8(camel::compile::cache::unitCachePath(source));

    // Writing the same container again leaves the file it already is: the bytes on disk are the
    // ones the write would write, so the write says the container is there and replaces no file.
    // The file is back-dated first, so a rewrite cannot pass for the unchanged file by its time.
    {
        std::error_code stampError;
        const std::filesystem::file_time_type oldTime =
            std::filesystem::file_time_type::clock::now() - std::chrono::hours(24 * 30);
        std::filesystem::last_write_time(containerPath, oldTime, stampError);
        const camel::compile::cache::UnitCacheWrite again =
            camel::compile::cache::writeUnitCache(keys, recordOfTheUnit(), once.bytes);
        const std::filesystem::file_time_type after =
            std::filesystem::last_write_time(containerPath, stampError);
        std::cout << "second write: " << again.detail << '\n';
        check(again.written, "the unchanged container's write says the container is there");
        check(
            !stampError && after == oldTime,
            "a container that already holds the bytes the write would write is not rewritten");
    }
    bool versionMoved = false;
    {
        std::fstream file(containerPath, std::ios::binary | std::ios::in | std::ios::out);
        const std::uintmax_t fileSize = std::filesystem::file_size(containerPath);
        if (file.good() && fileSize >= once.bytes.size()) {
            file.seekp(static_cast<std::streamoff>(fileSize - once.bytes.size() + versionAt));
            const char version = 1;
            const char zeros[3] = {0, 0, 0};
            file.write(&version, 1);
            file.write(zeros, 3);
            versionMoved = file.good();
        }
    }
    check(versionMoved, "the container's body was moved to version 1");
    if (versionMoved) {
        const camel::compile::cache::UnitCacheReading oldBody =
            camel::compile::cache::readUnitCache(keys);
        std::cout << "version 1 read: " << camel::compile::cache::outcomeName(oldBody.outcome)
                  << " (" << oldBody.detail << ")\n";
        check(
            oldBody.outcome == UnitCacheOutcome::Unreadable,
            "a container carrying a body of version 1 is unreadable");
        check(!oldBody.bodyPresent, "a body of version 1 is not handed back");
    }

    // And the container written with no body is a declaration-only record: the record says it
    // carries no body, it reads as its record with no body to hand back, and no read that needs a
    // body may take it.
    UnitRecord declarationOnly                = recordOfTheUnit();
    declarationOnly.hasBody                   = false;
    declarationOnly.topLevelSegments          = 0;
    declarationOnly.functionGraphs            = 0;
    const camel::compile::cache::UnitCacheWrite bare =
        camel::compile::cache::writeUnitCache(keys, declarationOnly);
    check(bare.written, "a declaration-only record was written over it");
    const camel::compile::cache::UnitCacheReading bareRead = camel::compile::cache::readUnitCache(keys);
    check(!bareRead.bodyPresent, "a container written with no body carries none");
    check(bareRead.outcome == UnitCacheOutcome::RecordOnly, "and still reads as its record");
    check(!bareRead.record.hasBody, "the record says it carries no body");

    // A version-2 container is a miss whatever it holds: a record of that version said nothing of
    // whether it carried bodies and a declaration-only unit's record could be taken as a body
    // with a declared function left without one, so the whole container is refused and the next
    // compile writes it again.
    {
        std::string text;
        {
            std::ifstream in(containerPath, std::ios::binary);
            text.assign(std::istreambuf_iterator<char>(in), std::istreambuf_iterator<char>());
        }
        const std::string current = std::string(camel::compile::cache::kMagic) + " " +
                                    std::to_string(camel::compile::cache::kFormatVersion);
        const std::size_t at = text.find(current);
        check(at != std::string::npos, "the container names the current format version");
        if (at != std::string::npos) {
            const std::string previous = std::string(camel::compile::cache::kMagic) + " " +
                                         std::to_string(camel::compile::cache::kFormatVersion - 1);
            text.replace(at, current.size(), previous);
            std::ofstream out(containerPath, std::ios::binary | std::ios::trunc);
            out.write(text.data(), static_cast<std::streamsize>(text.size()));
        }
        const camel::compile::cache::UnitCacheReading oldContainer =
            camel::compile::cache::readUnitCache(keys);
        std::cout << "version 2 container read: "
                  << camel::compile::cache::outcomeName(oldContainer.outcome) << " ("
                  << oldContainer.detail << ")\n";
        check(
            oldContainer.outcome == UnitCacheOutcome::BadVersion,
            "a version-2 container is refused as another version");
    }

    // A record that says it carries the unit's bodies is not written without them, and a
    // declaration-only record is not written with a body that holds graphs.
    const camel::compile::cache::UnitCacheWrite noBody =
        camel::compile::cache::writeUnitCache(keys, recordOfTheUnit());
    check(!noBody.written, "a record that carries bodies is not written with no body");
    std::cout << "     write said: " << noBody.detail << '\n';
    const camel::compile::cache::UnitCacheWrite graphsInDeclarationOnly =
        camel::compile::cache::writeUnitCache(keys, declarationOnly, once.bytes);
    check(
        !graphsInDeclarationOnly.written,
        "a declaration-only record is not written with a body that holds graphs");
    std::cout << "     write said: " << graphsInDeclarationOnly.detail << '\n';

    // A body that is not this format is refused rather than written: a reader that could not parse
    // it would answer a miss, and the bytes would be worse than no body at all.
    const camel::compile::cache::UnitCacheWrite refused =
        camel::compile::cache::writeUnitCache(keys, recordOfTheUnit(), "not a unit body");
    check(!refused.written, "a body that is not this format is not written");
    std::cout << "     write said: " << refused.detail << '\n';

    // A source that moved while its unit was being built: the writer keeps no digest it cannot
    // vouch for, and the read under the moved source's keys refuses the entry on the moved size
    // instead of taking the old unit for the new source.
    {
        const std::filesystem::path movedSource = root / "moved_check.cml";
        {
            std::ofstream output(movedSource, std::ios::binary | std::ios::trunc);
            output << "export func moved_value() => int { 1 }\n";
        }
        const std::string movedPath = camel::utils::pathToUtf8(movedSource);
        UnitCacheKeys movedKeys      = camel::compile::cache::keysForUnit(movedPath);
        movedKeys.importsFingerprint = "imports:no-unit-imported-yet";
        {
            std::ofstream output(movedSource, std::ios::binary | std::ios::trunc);
            output << "export func moved_value() => int { 1 + 0 }\n";
        }
        UnitRecord movedRecord       = recordOfTheUnit();
        movedRecord.hasBody          = false;
        movedRecord.topLevelSegments = 0;
        movedRecord.functionGraphs   = 0;
        movedRecord.genericInstances.clear();
        const camel::compile::cache::UnitCacheWrite movedWrite =
            camel::compile::cache::writeUnitCache(movedKeys, movedRecord);
        check(movedWrite.written, "a container is written for the unit built from the old source");
        if (!movedWrite.written) {
            std::cout << "     write said: " << movedWrite.detail << '\n';
        }
        std::string movedText;
        {
            std::ifstream input(
                camel::utils::pathFromUtf8(camel::compile::cache::unitCachePath(movedPath)),
                std::ios::binary);
            movedText.assign(std::istreambuf_iterator<char>(input),
                             std::istreambuf_iterator<char>());
        }
        const std::size_t movedEnd = movedText.find("\n\n");
        const std::string movedHeader =
            movedEnd == std::string::npos ? movedText : movedText.substr(0, movedEnd);
        check(
            movedHeader.find("digest -") != std::string::npos,
            "a source that moved while the unit was built is stored with no digest");
        const camel::compile::cache::UnitCacheReading movedRead =
            camel::compile::cache::readUnitCache(camel::compile::cache::keysForUnit(movedPath));
        std::cout << "moved source read: "
                  << camel::compile::cache::outcomeName(movedRead.outcome) << " ("
                  << movedRead.detail << ")\n";
        check(
            movedRead.outcome == UnitCacheOutcome::KeyMismatch &&
                movedRead.detail == "the source size moved",
            "the read under the moved source refuses the entry on the moved size");
    }

    checkLoadedGraphs(root);
    checkFunctionConstants(root);
    checkExportSurface(root);
    checkTwoContexts(root);
    checkSecondProgramExportOrder(root);
    checkStableNativeTypes();
    checkStableTaggedTuples();

    std::error_code ignored;
    std::filesystem::remove_all(root, ignored);

    if (failures != 0) {
        std::cout << "unitcache --body: " << failures << " FAIL\n";
        return 1;
    }
    std::cout << "unitcache --body: passed\n";
    return 0;
}

/// What the container beside `source` holds: the answer a load would get under this build's keys,
/// and then the record, parsed on its own. The second is read without the keys on purpose -- the
/// writer of this build leaves three key groups unset, so a load's answer is `keyunavailable`
/// long before the record is reached, and a check of what a compile wrote still needs to see it.
int readBeside(const std::string &source) {
    const std::string path = camel::compile::cache::unitCachePath(source);
    std::cout << "container: " << path << '\n';
    std::ifstream input(camel::utils::pathFromUtf8(path), std::ios::binary);
    if (!input) {
        std::cout << "FAIL no container beside " << source << '\n';
        return 1;
    }
    const std::string text(
        (std::istreambuf_iterator<char>(input)), std::istreambuf_iterator<char>());

    const camel::compile::cache::UnitCacheReading underKeys =
        camel::compile::cache::readUnitCache(camel::compile::cache::keysForUnit(source));
    std::cout << "a load under this build's keys: "
              << camel::compile::cache::outcomeName(underKeys.outcome) << " (" << underKeys.detail
              << ")\n";

    // The header, the blank line, then the record: the layout `writeUnitCache` writes.
    const std::size_t split = text.find("\n\n");
    if (split == std::string::npos) {
        std::cout << "FAIL the container has no blank line after its header\n";
        return 1;
    }
    const std::string header = text.substr(0, split);
    const std::string body   = text.substr(split + 2);
    std::cout << "header:\n" << header << '\n';

    std::int64_t recordBytes = -1;
    std::istringstream headerLines(header);
    std::string line;
    while (std::getline(headerLines, line)) {
        if (!line.empty() && line.back() == '\r') {
            line.pop_back();
        }
        const std::size_t space = line.find(' ');
        if (space == std::string::npos || line.compare(0, space, "record") != 0) {
            continue;
        }
        try {
            recordBytes = std::stoll(line.substr(space + 1));
        } catch (const std::exception &) {
            recordBytes = -1;
        }
    }
    if (recordBytes < 0) {
        std::cout << "FAIL the header names no record\n";
        return 1;
    }
    if (static_cast<std::size_t>(recordBytes) > body.size()) {
        std::cout << "FAIL the file ends inside the record (" << recordBytes << " bytes named, "
                  << body.size() << " there)\n";
        return 1;
    }
    UnitRecord record;
    if (!camel::compile::cache::parseUnitRecord(
            body.substr(0, static_cast<std::size_t>(recordBytes)), record)) {
        std::cout << "FAIL the record is not one this format writes\n";
        return 1;
    }
    std::cout << "record, " << recordBytes << " bytes:\n"
              << camel::compile::cache::describeUnitRecord(record);
    std::cout << "camel-unitcache --read: the container holds a record\n";
    return 0;
}

int main(int argc, char **argv) {
    camel::initialize();
    const std::string mode = argc > 1 ? argv[1] : "--self-check";
    if (mode == "--body") {
        try {
            return checkBody();
        } catch (const std::exception &exception) {
            std::cout << "FAIL the body check threw: " << exception.what() << '\n';
            return 1;
        }
    }
    if (mode == "--read") {
        if (argc < 3) {
            std::cout << "usage: camel-unitcache --read <source>\n";
            return 2;
        }
        try {
            return readBeside(argv[2]);
        } catch (const std::exception &exception) {
            std::cout << "FAIL the read threw: " << exception.what() << '\n';
            return 1;
        }
    }
    if (mode != "--self-check") {
        std::cout << "usage: camel-unitcache --self-check | --body | --read <source>\n";
        return 2;
    }
    try {
        const std::filesystem::path root = scratchRoot();
        std::cout << "unitcache: the scratch directory is " << camel::utils::pathToUtf8(root) << '\n';
        std::filesystem::create_directories(root);

        const std::string source = writeSource(root);
        // The container written here carries a record and no body: the record is a declaration-only
        // one (`bodies 0`), the only record a container without a body can hold.
        UnitRecord written       = recordOfTheUnit();
        written.hasBody          = false;
        written.topLevelSegments = 0;
        written.functionGraphs   = 0;
        written.genericInstances.clear();
        UnitCacheKeys keys       = camel::compile::cache::keysForUnit(source);
        keys.importsFingerprint            = "imports:no-unit-imported-yet";
        keys.compilerFingerprint           = "compiler:the-build-that-wrote-it";
        keys.graphFormatVersion            = 3;
        keys.optionsHash                   = 0x0000abcu;

        const std::string path = camel::compile::cache::unitCachePath(source);
        std::cout << "unitcache: the container goes beside the source: " << path << '\n';

        const auto write = camel::compile::cache::writeUnitCache(keys, written);
        check(write.written, "the write put a container beside the source");
        if (!write.written) {
            std::cout << "     write said: " << write.detail << '\n';
        }

        const UnitCacheReading read = camel::compile::cache::readUnitCache(keys);
        std::cout << "read back: "
                  << camel::compile::cache::outcomeName(read.outcome) << " ("
                  << read.detail << ")\n";
        check(
            read.outcome == UnitCacheOutcome::RecordOnly,
            "every key agrees and the record is there, and no unit body is written yet");
        check(read.recordPresent, "the file carried a record");

        const std::string writtenBytes = camel::compile::cache::renderUnitRecord(written);
        const std::string readBytes    = camel::compile::cache::renderUnitRecord(read.record);
        std::cout << "written record (" << writtenBytes.size() << " bytes):\n"
                  << camel::compile::cache::describeUnitRecord(written);
        std::cout << "read back record (" << readBytes.size() << " bytes):\n"
                  << camel::compile::cache::describeUnitRecord(read.record);
        check(readBytes == writtenBytes, "the record read back is the record written, byte for byte");

        // The record area is its own binary format: the magic and the version open it, the bytes
        // the container holds between the header and the body are exactly the record's bytes, and
        // bytes that are not one this format writes are refused rather than read as a record.
        {
            std::ifstream file(camel::utils::pathFromUtf8(path), std::ios::binary);
            const std::string container(
                (std::istreambuf_iterator<char>(file)), std::istreambuf_iterator<char>());
            const std::size_t split     = container.find("\n\n");
            const std::size_t recordAt  = split == std::string::npos ? container.size() : split + 2;
            const std::size_t recordEnd = recordAt + writtenBytes.size();
            check(
                recordEnd <= container.size() &&
                    container.compare(recordAt, writtenBytes.size(), writtenBytes) == 0,
                "the container's record area holds the record's bytes, not text");
            check(
                writtenBytes.size() > 12 && writtenBytes.compare(0, 8, "CAMELCMR") == 0 &&
                    static_cast<unsigned char>(writtenBytes[8]) ==
                        camel::compile::cache::kRecordVersion,
                "the record area opens with its magic and version");
            UnitRecord rejected;
            check(
                !camel::compile::cache::parseUnitRecord(
                    std::string_view(writtenBytes).substr(0, writtenBytes.size() - 1), rejected),
                "a record cut short is not one this format writes");
            std::string otherMagic = writtenBytes;
            otherMagic[0]          = 'X';
            check(
                !camel::compile::cache::parseUnitRecord(otherMagic, rejected),
                "a record of another magic is not one this format writes");
            std::string otherVersion = writtenBytes;
            otherVersion[8]          = static_cast<char>(camel::compile::cache::kRecordVersion + 1);
            check(
                !camel::compile::cache::parseUnitRecord(otherVersion, rejected),
                "a record of another version is not one this format writes");
            std::string trailing = writtenBytes;
            trailing.push_back('x');
            check(
                !camel::compile::cache::parseUnitRecord(trailing, rejected),
                "a record with bytes after its last field is not one this format writes");
        }

        const std::vector<std::string> replayed =
            camel::compile::cache::warningsToReplay(read);
        check(replayed.size() == written.warnings.size(), "the warnings came back, as many as went in");
        for (std::size_t index = 0; index < replayed.size() && index < written.warnings.size();
             ++index) {
            camel::core::error::Diagnostic decoded;
            const bool decodedAsDiagnostic =
                camel::compile::cache::decodeWarningDocument(replayed[index], decoded);
            check(
                replayed[index] == written.warnings[index],
                "warning " + std::to_string(index + 1) + " came back unchanged: " +
                    (decodedAsDiagnostic ? decoded.message : replayed[index]));
            check(
                decodedAsDiagnostic, "warning " + std::to_string(index + 1) +
                                         " decodes back into a diagnostic");
            check(
                decoded.toJson() == replayed[index],
                "warning " + std::to_string(index + 1) +
                    " re-encodes to the document the compile wrote");
        }
        camel::core::error::Diagnostic notADocument;
        check(
            !camel::compile::cache::decodeWarningDocument("not a warning document", notADocument),
            "a text this build did not write is not taken as a warning");

        // The same container, read the way a check of a real compile reads one: `--read` is the
        // mode that answers for a container this tool did not write, so it is exercised here
        // against one it did.
        const int readBackExit = readBeside(source);
        check(readBackExit == 0, "a container reads back through --read as well");

        camel::compile::cache::setEnabled(false);
        const auto refused = camel::compile::cache::writeUnitCache(keys, written);
        std::cout << "switch off: the write said: " << refused.detail << '\n';
        check(!refused.written, "the switch off refuses the write");
        const UnitCacheReading off = camel::compile::cache::readUnitCache(keys);
        check(off.outcome == UnitCacheOutcome::Disabled, "the switch off refuses the read too");
        camel::compile::cache::setEnabled(true);

        check(
            !camel::compile::cache::unitIsCacheable(true),
            "the entry module is not cached");
        check(
            camel::compile::cache::unitIsCacheable(false),
            "a unit an entry imports is cached");

        // The write side's gate, which is what a compile asks before it writes anything: the keys
        // this build computes for a real unit, and whether a container written under them would
        // ever be read back. The two keys no part of this tree computes are the ones the refusal
        // has to name -- so a compile leaves nothing beside a unit, and a build that computed them
        // would write.
        const UnitCacheKeys aCompileKnows = camel::compile::cache::keysForUnit(source);
        std::cout << "the keys a compile computes: compiler "
                  << (aCompileKnows.compilerFingerprint.empty()
                          ? std::string("-")
                          : aCompileKnows.compilerFingerprint)
                  << ", options " << aCompileKnows.optionsHash << ", imports "
                  << (aCompileKnows.importsFingerprint.empty()
                          ? std::string("-")
                          : aCompileKnows.importsFingerprint)
                  << ", graph " << aCompileKnows.graphFormatVersion << '\n';
        check(
            !aCompileKnows.compilerFingerprint.empty(),
            "the compiler's build fingerprint is read from the install's build-info.json");
        check(aCompileKnows.optionsHash != 0, "the front-end options hash is computed");
        check(
            aCompileKnows.graphFormatVersion != 0,
            "the graph format's version is stated");

        std::string why;
        const bool wouldBeReadBack =
            camel::compile::cache::containerWouldBeReadBack(aCompileKnows, why);
        check(
            !wouldBeReadBack && why.find("imports") != std::string::npos,
            "a compile writes no container, and the gate names the key it cannot compute: " + why);
        check(
            camel::compile::cache::containerWouldBeReadBack(keys, why),
            "a container whose keys are all computed would be written");

        std::error_code ignored;
        std::filesystem::remove_all(root, ignored);
    } catch (const std::exception &exception) {
        std::cout << "FAIL the check threw: " << exception.what() << '\n';
        return 1;
    }

    if (failures != 0) {
        std::cout << "unitcache self-check: " << failures << " FAIL\n";
        return 1;
    }
    std::cout << "unitcache self-check: passed\n";
    return 0;
}