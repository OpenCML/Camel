// Copyright (c) the OpenCML Organization
// SPDX-License-Identifier: MIT

/*
 * The environment table a load carries (`docs/design/graph-model/model.cn.md` §2.2):
 * one immutable table per loaded module, holding that module's top-level functions and the
 * generic instances whose template it declares. A name's entry is read through the table of the
 * module that declares it; an import link reaches the target module's table and copies nothing.
 *
 * The check compiles a small program whose modules cover the cases the table has to get right:
 * two overloads and a non-exported function in a cacheable function-only module; a module with a
 * top-level value and generic templates instantiated with different type and constant arguments
 * by two requesters; a module that exports only a type, whose table is empty; and an entry module.
 * It reads the tables a cold load and a cache-hit load carry, the links an importer follows, and
 * the graphs the entries name. A second check rewrites a graph that one function calls by name and
 * another holds as a function value, and compiles its own fixture in a subdirectory of the scratch
 * root. Only counts and stable names are printed; no path, address or hash is.
 *
 * It writes only inside the runner's scratch directory (or the system temporary directory outside
 * the runner) and removes that directory on the way out.
 */

#include "camel/compile/cache/unit_cache.h"
#include "camel/compile/module_source.h"
#include "camel/core/context/context.h"
#include "camel/core/error/diagnostics.h"
#include "camel/core/mm.h"
#include "camel/core/module/module.h"
#include "camel/core/module/userdef.h"
#include "camel/core/rtdata/base.h"
#include "camel/core/rtdata/func.h"
#include "camel/core/symbol.h"
#include "camel/core/type/composite/tuple.h"
#include "camel/core/type/stable.h"
#include "camel/init.h"
#include "camel/parse/parse.h"
#include "camel/runtime/draft_session.h"
#include "camel/runtime/env_table.h"
#include "camel/runtime/graph.h"
#include "camel/runtime/graph_block.h"
#include "camel/runtime/graph_refs.h"
#include "camel/runtime/install.h"
#include "camel/runtime/program.h"
#include "camel/runtime/program_graph_hold.h"
#include "camel/utils/install_layout.h"
#include "camel/utils/path.h"

#include <algorithm>
#include <chrono>
#include <cstdint>
#include <cstdlib>
#include <exception>
#include <filesystem>
#include <fstream>
#include <functional>
#include <iostream>
#include <memory>
#include <span>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace {

using camel::core::context::Context;
using camel::core::context::context_ptr_t;
using camel::core::context::EntryConfig;
using camel::core::error::DiagsConfig;
using camel::core::error::Diagnostics;
using camel::core::module::CompileStage;
using camel::core::module::UserDefinedModule;
using camel::parse::CamelParser;
using camel::runtime::EnvEntry;
using camel::runtime::EnvEntryKey;
using camel::runtime::EnvEntryKind;
using camel::runtime::EnvTable;
using camel::runtime::EnvTableSet;
using camel::runtime::EnvTableSetBuilder;
using camel::runtime::GCGraph;
using camel::runtime::Program;

int failures = 0;

/// The entry some module table of `set` owns for the encoded key `encodedKey`, or nullptr: the
/// key carries its module in its first field, so the set names the declaring table and the
/// table answers for the entry.
const EnvEntry *findEntry(const EnvTableSet *set, std::string_view encodedKey) {
    if (set == nullptr) {
        return nullptr;
    }
    const std::string_view module = camel::runtime::envEntryKeyModule(encodedKey);
    if (module.empty()) {
        return nullptr;
    }
    const EnvTable *table = set->table(module);
    return table != nullptr ? table->lookup(encodedKey) : nullptr;
}

void check(bool condition, const std::string &what) {
    std::cout << (condition ? "ok   " : "FAIL ") << what << '\n';
    if (!condition) {
        ++failures;
    }
}

/// Where the check writes: the runner hands every test a scratch directory in `CAMEL_TEST_TMPDIR`,
/// so a run leaves nothing in the checkout; outside the runner the system's temporary directory is
/// used, made absolute first, because a relative answer would put the scratch inside whatever
/// directory the tool happened to be started from.
std::filesystem::path scratchRoot() {
    std::filesystem::path root;
    const char *fromRunner = std::getenv("CAMEL_TEST_TMPDIR");
    if (fromRunner != nullptr && *fromRunner != '\0') {
        root = camel::utils::pathFromUtf8(fromRunner);
    } else {
        std::error_code error;
        root = std::filesystem::absolute(std::filesystem::temp_directory_path(), error);
    }
    return root / ("camel-envtable-" + std::to_string(static_cast<std::uint64_t>(
                                           std::chrono::steady_clock::now()
                                               .time_since_epoch()
                                               .count())));
}

struct ScratchDirectory {
    std::filesystem::path root;

    explicit ScratchDirectory(std::filesystem::path path) : root(std::move(path)) {
        std::filesystem::create_directories(root);
    }
    ~ScratchDirectory() {
        std::error_code ignored;
        std::filesystem::remove_all(root, ignored);
    }
    ScratchDirectory(const ScratchDirectory &) = delete;
    ScratchDirectory &operator=(const ScratchDirectory &) = delete;
};

void writeModule(const std::filesystem::path &root, const char *name, std::string_view text) {
    const std::filesystem::path path = root / (std::string(name) + ".cml");
    std::ofstream output(path, std::ios::binary | std::ios::trunc);
    output.write(text.data(), static_cast<std::streamsize>(text.size()));
    if (!output) {
        throw std::runtime_error("a fixture module could not be written");
    }
}

void writeFixture(const std::filesystem::path &root) {
    // A function-only module: its table has the two overloads of `add` and the non-exported
    // `hidden`, and it holds no top-level value, so the next load can take its body from the cache.
    writeModule(
        root,
        "purelib",
        R"cml(export func add(x: int) => int { return hidden(x) + 1 }

export func add(x: float) => float { return x + 1.0 }

func hidden(x: int) => int { return x * 2 }
)cml");

    // A module with a top-level value and the templates. Its table holds `twice` and `scaled` as
    // plain entries and the instances of `scale` and `keep`; neither template nor `factor` is an
    // entry. `keep` takes a constant argument, so two calls with the same type argument and a
    // different constant argument are two instances. `unused` is declared and exported and no
    // graph calls it, but it is a declared function of the unit: its graph is part of the
    // program's output like a called one's (a unit's output is all its declared function
    // graphs), so its table entry names a graph the program holds.
    writeModule(
        root,
        "lib",
        R"cml(let factor: int = 3

func twice(x: int) => int { return x + x }

export func scaled(x: int) => int { return twice(x) * factor }

export func scale::<T>(x: T) => T { return x }

export func keep::<T>(probe: T, constas flag: bool) => int {
    return if flag then 1 else 2
}

export func unused() => int { return 0 }
)cml");

    // A module that exports only a type: it is loaded for the type and its table has no entry.
    writeModule(
        root,
        "types_only",
        R"cml(export type Point = { x: int, y: int }
)cml");

    // A second requester: it calls `scale(1)` and `keep(3, true)`, the same instances the entry
    // module requests, and has no instance table of its own.
    writeModule(
        root,
        "other",
        R"cml(import { scale, keep } from lib

export func other_scale() => int { return scale(1) }

export func other_keep() => int { return keep(3, true) }
)cml");

    // The entry module: a top-level value, a helper that uses an imported type, and a function
    // that requests both type and constant-argument instances and calls the other requester.
    writeModule(
        root,
        "main",
        R"cml(import { add } from purelib
import { scaled, scale, keep } from lib
import { other_scale, other_keep } from other
import { Point } from types_only

let base: int = 5

let inc = func (x: int) => int { x + 1 }

func helper(x: int, p: Point) => int {
    return x + p.x + p.y + base
}

func main() sync {
    println(
        add(1),
        add(1.5),
        scaled(2),
        scale(2),
        scale(2.5),
        keep(1, true),
        keep(2, false),
        other_scale(),
        other_keep(),
        helper(1, { x: 2, y: 3 }),
        inc(0)
    )
}
)cml");
}

/// The content fixture for the value rewrite: `target` is called by name from one graph and held
/// as a function value by another, which calls it through the value; `other` is a graph no
/// reference of the fixture names. It sits in its own directory so the modules and counts of the
/// table fixture above stay what they are.
void writeValueFixture(const std::filesystem::path &root) {
    writeModule(
        root,
        "vlib",
        R"cml(export func target(x: int) => int { return x * 2 }

export func other(x: int) => int { return x + 1 }
)cml");
    writeModule(
        root,
        "main",
        R"cml(import { target, other } from vlib

func named(x: int) => int { return target(x) }

func by_value(x: int) => int {
    let f = target
    return f(x)
}

func main() sync {
    println(named(1), by_value(1), other(2))
}
)cml");
}

bool isNamed(std::string_view qualifiedName, std::string_view name) {
    if (qualifiedName == name) {
        return true;
    }
    if (qualifiedName.size() <= name.size()) {
        return false;
    }
    const std::size_t offset = qualifiedName.size() - name.size();
    if (qualifiedName.substr(offset) != name) {
        return false;
    }
    const char separator = qualifiedName[offset - 1];
    return separator == ':' || separator == '.';
}

const char *kindText(EnvEntryKind kind) {
    switch (kind) {
    case EnvEntryKind::Plain:
        return "plain";
    case EnvEntryKind::Instance:
        return "instance";
    }
    return "unknown";
}

std::vector<const EnvEntry *> namedEntries(
    const EnvTable &table, std::string_view name, EnvEntryKind kind) {
    std::vector<const EnvEntry *> found;
    for (const EnvEntry &entry : table.entries()) {
        if (entry.key.kind == kind && isNamed(entry.key.qualifiedName, name)) {
            found.push_back(&entry);
        }
    }
    return found;
}

const EnvEntry *
firstNamedEntry(const EnvTable &table, std::string_view name, EnvEntryKind kind) {
    const std::vector<const EnvEntry *> found = namedEntries(table, name, kind);
    return found.empty() ? nullptr : found.front();
}

/// The module identity the loader gives a fixture module: the entry-root-relative path, named by
/// its root. The fixture files sit directly beside the entry file.
std::string fixtureModuleKey(std::string_view name) {
    return "@entry/" + std::string(name) + ".cml";
}

/// The standard-library table for `name`: the root label is `stdlib`, with `#n` when the search
/// order has more than one root of that name before the one the module is in, so the table is
/// found by its root label and relative path rather than by assuming it is the first root.
std::string ambientModuleKey(const EnvTableSet &set, std::string_view name) {
    const std::string suffix = "/" + std::string(name) + ".cml";
    for (const EnvTable *table : set.all()) {
        const std::string &key = table->moduleKey();
        if (key.size() > suffix.size() && key.ends_with(suffix) &&
            key.compare(0, 7, "@stdlib") == 0 &&
            (key.size() == 7 || key[7] == '/' || key[7] == '#')) {
            return key;
        }
    }
    return std::string();
}

/// The modules the fixture itself writes. Every other table the program carries belongs to an
/// ambient module (the prelude and the modules it imports); the checks read the fixture's counts
/// and only hold the ambient tables to the structural rules.
bool fixtureModule(std::string_view module) {
    return module == fixtureModuleKey("purelib") || module == fixtureModuleKey("lib") ||
           module == fixtureModuleKey("types_only") || module == fixtureModuleKey("other") ||
           module == fixtureModuleKey("main");
}

struct TableFacts {
    const EnvTableSet *set = nullptr;
    const EnvTable *purelib = nullptr;
    const EnvTable *lib = nullptr;
    const EnvTable *typesOnly = nullptr;
    const EnvTable *other = nullptr;
    const EnvTable *main = nullptr;
    std::size_t tables = 0;
    std::size_t rows = 0;
    std::size_t allTables = 0;
    std::size_t allRows = 0;
};

std::string tableSummary(const Program &program) {
    const EnvTableSet *set = program.envTables();
    if (set == nullptr) {
        return "<no tables>";
    }
    std::string out;
    for (const EnvTable *table : set->all()) {
        out += table->moduleKey();
        out += "[";
        for (const EnvEntry &entry : table->entries()) {
            out += entry.key.qualifiedName;
            out += "|";
            out += entry.key.signature;
            out += "|";
            out += kindText(entry.key.kind);
            out += "|";
            for (const std::string &argument : entry.key.typeArguments) {
                out += "t:";
                out += argument;
                out += ",";
            }
            for (const std::string &argument : entry.key.constArguments) {
                out += "c:";
                out += argument;
                out += ",";
            }
            out += "|";
            out += entry.graph != nullptr ? entry.graph->name() : std::string("<null>");
            out += ";";
        }
        out += "]";
    }
    return out;
}

/// The checks every mode reads: one table per loaded module, each entry a function or instance
/// of the program, sorted by its stable key, with no key or graph repeated.
void checkTableStructure(const Program &program, TableFacts &facts) {
    const EnvTableSet *set = program.envTables();
    check(set != nullptr, "the program carries an environment table set");
    if (set == nullptr) {
        return;
    }
    facts.set = set;
    facts.allTables = set->size();
    check(set->all().size() == set->size(), "the set holds each module's table once");

    facts.purelib = set->table(fixtureModuleKey("purelib"));
    facts.lib = set->table(fixtureModuleKey("lib"));
    facts.typesOnly = set->table(fixtureModuleKey("types_only"));
    facts.other = set->table(fixtureModuleKey("other"));
    facts.main = set->table(fixtureModuleKey("main"));
    check(
        facts.purelib != nullptr && facts.lib != nullptr && facts.typesOnly != nullptr &&
            facts.other != nullptr && facts.main != nullptr,
        "every fixture module has its table");
    const std::string preludeKey = ambientModuleKey(*set, "prelude");
    const std::string typesKey   = ambientModuleKey(*set, "types");
    check(
        !preludeKey.empty() && !typesKey.empty() && set->table(preludeKey) != nullptr &&
            set->table(typesKey) != nullptr,
        "the ambient prelude and types modules have their tables");
    check(
        set->table("no_such_module") == nullptr && !set->contains("no_such_module"),
        "a module the program does not have has no table");
    if (facts.purelib == nullptr || facts.lib == nullptr || facts.typesOnly == nullptr ||
        facts.other == nullptr || facts.main == nullptr) {
        return;
    }
    check(facts.purelib->entries().size() == 3, "purelib's table holds its three functions");
    check(facts.lib->entries().size() == 7, "lib's table holds its three functions and four instances");
    check(facts.typesOnly->entries().empty(), "the type-only module has an empty table");
    check(facts.other->entries().size() == 2, "other's table holds its two functions");
    check(facts.main->entries().size() == 2, "main's table holds its two functions");

    std::vector<const GCGraph *> entryGraphs;
    for (const EnvTable *table : set->all()) {
        const bool fixture = fixtureModule(table->moduleKey());
        if (fixture) {
            ++facts.tables;
        }
        std::string previous;
        bool first = true;
        for (const EnvEntry &entry : table->entries()) {
            ++facts.allRows;
            if (fixture) {
                ++facts.rows;
            }
            const std::string encoded = camel::runtime::envEntryKey(entry.key);
            if (!first) {
                check(previous < encoded, "each table's entries are in stable-key order");
            }
            check(first || previous != encoded, "no table holds the same key twice");
            previous = encoded;
            first = false;

            check(
                !entry.key.module.empty() && !entry.key.qualifiedName.empty() &&
                    !entry.key.signature.empty() &&
                    (entry.key.kind == EnvEntryKind::Plain ||
                     entry.key.kind == EnvEntryKind::Instance),
                "every entry has a module, a qualified name, a signature and a kind");
            check(
                entry.key.module == table->moduleKey(),
                "an entry belongs to the table of the module it names");
            check(entry.graph != nullptr, "every entry names a graph");
            if (entry.graph == nullptr) {
                continue;
            }
            check(
                entry.graph != program.root(), "the program's root is not a table entry");
            check(
                program.graph(entry.graph->id()) == entry.graph,
                "an entry's graph is the graph the program holds at its id");
            check(
                !entry.graph->name().empty(), "an entry's graph has a name");
            check(
                std::find(entryGraphs.begin(), entryGraphs.end(), entry.graph) ==
                        entryGraphs.end(),
                "no two entries name the same graph");
            entryGraphs.push_back(entry.graph);
        }
        if (fixture) {
            check(first || !table->entries().empty() ||
                      table->moduleKey() == fixtureModuleKey("types_only"),
                  "only the type-only fixture table is empty");
        }
    }
    check(facts.tables == 5, "the five fixture modules each have a table");
    check(facts.rows == 14, "the five fixture tables hold fourteen entries");
}

/// The cold and cache-hit reads: overloads, a non-exported function, the template's instances
/// with their type and constant arguments, no template or top-level value as an entry, and the
/// builder's refusals.
void checkMembership(const Program &program, const TableFacts &facts) {
    const EnvTable &purelib = *facts.purelib;
    const EnvTable &lib = *facts.lib;
    const EnvTable &typesOnly = *facts.typesOnly;
    const EnvTable &other = *facts.other;
    const EnvTable &main = *facts.main;

    const std::vector<const EnvEntry *> adds =
        namedEntries(purelib, "add", EnvEntryKind::Plain);
    check(adds.size() == 2, "the two overloads of add are two entries in purelib's table");
    if (adds.size() == 2) {
        check(
            adds[0]->key.qualifiedName == adds[1]->key.qualifiedName,
            "the two overloads have the same qualified name");
        check(
            adds[0]->key.signature != adds[1]->key.signature,
            "the two overloads have different signatures");
        check(adds[0]->graph != adds[1]->graph, "the two overloads name different graphs");
        check(
            adds[0]->key.typeArguments.empty() && adds[0]->key.constArguments.empty() &&
                adds[1]->key.typeArguments.empty() && adds[1]->key.constArguments.empty(),
            "a plain function carries no type or constant argument");
    }
    check(
        namedEntries(purelib, "hidden", EnvEntryKind::Plain).size() == 1,
        "a non-exported function is in its module's table");
    check(
        namedEntries(purelib, "add", EnvEntryKind::Instance).empty() &&
            namedEntries(purelib, "hidden", EnvEntryKind::Instance).empty(),
        "purelib has no instance entry");

    check(
        namedEntries(lib, "twice", EnvEntryKind::Plain).size() == 1 &&
            namedEntries(lib, "scaled", EnvEntryKind::Plain).size() == 1 &&
            namedEntries(lib, "unused", EnvEntryKind::Plain).size() == 1,
        "lib's three functions are plain entries");
    check(
        namedEntries(lib, "unused", EnvEntryKind::Instance).empty(),
        "a declared function nothing calls is a plain table entry");
    const std::vector<const EnvEntry *> scales =
        namedEntries(lib, "scale", EnvEntryKind::Instance);
    check(scales.size() == 2, "scale has two instances in its template's table");
    if (scales.size() == 2) {
        check(
            scales[0]->key.qualifiedName == scales[1]->key.qualifiedName &&
                scales[0]->key.signature == scales[1]->key.signature,
            "the two scale instances share their template's name and signature");
        check(
            scales[0]->key.typeArguments.size() == 1 &&
                scales[1]->key.typeArguments.size() == 1 &&
                scales[0]->key.typeArguments != scales[1]->key.typeArguments,
            "the two scale instances differ by their type argument");
        check(
            scales[0]->key.constArguments.empty() && scales[1]->key.constArguments.empty(),
            "a scale instance has no constant argument");
        check(
            scales[0]->graph != scales[1]->graph, "the two scale instances name different graphs");
    }
    const std::vector<const EnvEntry *> keeps =
        namedEntries(lib, "keep", EnvEntryKind::Instance);
    check(keeps.size() == 2, "keep has two instances in its template's table");
    if (keeps.size() == 2) {
        check(
            keeps[0]->key.qualifiedName == keeps[1]->key.qualifiedName &&
                keeps[0]->key.signature == keeps[1]->key.signature,
            "the two keep instances share their template's name and signature");
        check(
            keeps[0]->key.typeArguments.size() == 1 &&
                keeps[1]->key.typeArguments.size() == 1 &&
                keeps[0]->key.typeArguments == keeps[1]->key.typeArguments,
            "the two keep instances share their type argument");
        check(
            keeps[0]->key.constArguments.size() == 1 &&
                keeps[1]->key.constArguments.size() == 1 &&
                keeps[0]->key.constArguments != keeps[1]->key.constArguments,
            "the two keep instances differ by their constant argument");
        check(keeps[0]->graph != keeps[1]->graph, "the two keep instances name different graphs");
    }
    check(
        namedEntries(lib, "scale", EnvEntryKind::Plain).empty() &&
            namedEntries(lib, "keep", EnvEntryKind::Plain).empty(),
        "a template declaration is not an entry; only its instances are");

    bool instanceOutsideTemplateModule = false;
    bool topLevelValueIsAnEntry = false;
    for (const EnvTable *table : facts.set->all()) {
        for (const EnvEntry &entry : table->entries()) {
            if (entry.key.kind == EnvEntryKind::Instance &&
                table->moduleKey() != fixtureModuleKey("lib")) {
                instanceOutsideTemplateModule = true;
            }
            if (isNamed(entry.key.qualifiedName, "factor") ||
                isNamed(entry.key.qualifiedName, "base") ||
                isNamed(entry.key.qualifiedName, "Point")) {
                topLevelValueIsAnEntry = true;
            }
        }
    }
    check(
        !instanceOutsideTemplateModule,
        "an instance is in the table of its template's module, not a requester's");
    check(
        !topLevelValueIsAnEntry, "a top-level value or a type is not a table entry");
    check(
        typesOnly.entries().empty(), "the type-only module's empty table stays empty");
    check(
        namedEntries(other, "other_scale", EnvEntryKind::Plain).size() == 1 &&
            namedEntries(other, "other_keep", EnvEntryKind::Plain).size() == 1 &&
            namedEntries(main, "main", EnvEntryKind::Plain).size() == 1 &&
            namedEntries(main, "helper", EnvEntryKind::Plain).size() == 1,
        "each requester's own functions are plain entries in its own table");

    // The stable key: equal keys encode equally, and a different signature, kind or constant
    // argument is a different key.
    EnvEntryKey plain;
    plain.module = "m";
    plain.qualifiedName = "m::f";
    plain.signature = "(x: int) -> int";
    plain.overload = "0";
    plain.kind = EnvEntryKind::Plain;
    EnvEntryKey same = plain;
    check(
        camel::runtime::envEntryKey(plain) == camel::runtime::envEntryKey(same),
        "the same entry key encodes to the same string");
    EnvEntryKey otherOverload = plain;
    otherOverload.overload = "1";
    check(
        camel::runtime::envEntryKey(plain) != camel::runtime::envEntryKey(otherOverload),
        "a different overload ordinal is a different key");
    EnvEntryKey otherModule = plain;
    otherModule.module = "@entry/two/a/lib.cml";
    check(
        camel::runtime::envEntryKey(plain) != camel::runtime::envEntryKey(otherModule),
        "a different module identity is a different key");
    EnvEntryKey otherSignature = plain;
    otherSignature.signature = "(x: float) -> float";
    check(
        camel::runtime::envEntryKey(plain) != camel::runtime::envEntryKey(otherSignature),
        "a different signature is a different key");
    EnvEntryKey instance = plain;
    instance.kind = EnvEntryKind::Instance;
    instance.typeArguments = {"int"};
    check(
        camel::runtime::envEntryKey(instance) != camel::runtime::envEntryKey(plain),
        "an instance key differs from the plain key of the same name");
    EnvEntryKey withConstant = instance;
    withConstant.constArguments = {"true"};
    check(
        camel::runtime::envEntryKey(withConstant) != camel::runtime::envEntryKey(instance),
        "a constant argument is part of the key");
    check(
        camel::runtime::envEntryKey(plain) ==
            "1:m4:m::f15:(x: int) -> int1:01:01:05:plain",
        "a plain key is the manifest byte order with empty argument lists");
    check(
        camel::runtime::envEntryKey(withConstant) ==
            "1:m4:m::f15:(x: int) -> int1:01:13:int1:14:true8:instance",
        "an instance key is the manifest byte order with its arguments and kind");

    // The builder refuses a row it cannot place instead of dropping it.
    GCGraph *someGraph = program.graphs().empty() ? nullptr : program.graphs().front();
    check(someGraph != nullptr, "the compiled program has a graph for the builder checks");
    if (someGraph == nullptr) {
        return;
    }
    EnvEntryKey key;
    key.module = "m";
    key.qualifiedName = "m::f";
    key.signature = "(x: int) -> int";
    key.overload = "0";
    key.kind = EnvEntryKind::Plain;

    {
        EnvTableSetBuilder builder;
        builder.addEntry(key, someGraph);
        EnvTableSet *built = builder.build();
        check(
            built == nullptr && !builder.error().empty(),
            "an entry for an undeclared module is refused");
    }
    {
        EnvTableSetBuilder builder;
        builder.addModule("m");
        builder.addEntry(key, someGraph);
        builder.addEntry(key, someGraph);
        EnvTableSet *built = builder.build();
        check(
            built == nullptr && !builder.error().empty(),
            "a duplicate entry key is refused");
    }
    {
        EnvTableSetBuilder builder;
        builder.addModule("m");
        builder.addEntry(key, nullptr);
        EnvTableSet *built = builder.build();
        check(
            built == nullptr && !builder.error().empty(),
            "an entry with no graph is refused");
    }
    {
        EnvTableSetBuilder builder;
        builder.addModule("m");
        builder.addModule("m");
        EnvTableSet *built = builder.build();
        check(
            built == nullptr && !builder.error().empty(),
            "a module declared twice is refused");
    }
    {
        EnvTableSetBuilder builder;
        builder.addModule("a");
        builder.addImport("a", "no_such_module");
        EnvTableSet *built = builder.build();
        check(
            built == nullptr && !builder.error().empty(),
            "an import to an undeclared module is refused");
    }
    {
        EnvTableSetBuilder builder;
        builder.addModule("a");
        builder.addImport("a", "a");
        EnvTableSet *built = builder.build();
        check(
            built != nullptr && builder.error().empty() && built->table("a") != nullptr &&
                built->table("a")->imports().empty(),
            "a module's self-import is allowed and links nothing");
    }
    {
        EnvTableSetBuilder builder;
        builder.addModule("m");
        builder.addEntry(key, someGraph);
        EnvTableSet *built = builder.build();
        check(
            built != nullptr && builder.error().empty() && built->table("m") != nullptr &&
                built->table("m")->findOwn(camel::runtime::envEntryKey(key)) != nullptr,
            "a valid entry builds a table that finds its own key");
    }
    {
        EnvTableSetBuilder builder;
        builder.addModule("m");
        EnvEntryKey second = key;
        second.overload = "1";
        builder.addEntry(key, someGraph);
        builder.addEntry(second, someGraph);
        EnvTableSet *built = builder.build();
        check(
            built != nullptr && builder.error().empty() && built->table("m") != nullptr &&
                built->table("m")->entries().size() == 2,
            "same-signature overloads are two entries, not a duplicate");
    }
}

std::vector<std::string> importNames(const EnvTable &table) {
    std::vector<std::string> names;
    for (const auto &[target, targetTable] : table.imports()) {
        (void)targetTable;
        names.push_back(target);
    }
    return names;
}

bool containsName(const std::vector<std::string> &names, std::string_view name) {
    return std::find(names.begin(), names.end(), name) != names.end();
}

/// The import links: the importer reaches a target table in the same set, does not copy the
/// target's entry, and reads the target's own entry through the link. The link is tried for a
/// plain entry, an instance of another module's template and a second importer's function.
void checkImports(const Program &program, const TableFacts &facts) {
    const EnvTableSet &set = *facts.set;
    const EnvTable &main = *facts.main;
    const EnvTable &other = *facts.other;
    const EnvTable &purelib = *facts.purelib;
    const EnvTable &lib = *facts.lib;
    const EnvTable &typesOnly = *facts.typesOnly;

    const std::vector<std::string> mainImports = importNames(main);
    check(
        containsName(mainImports, fixtureModuleKey("purelib")) &&
            containsName(mainImports, fixtureModuleKey("lib")) &&
            containsName(mainImports, fixtureModuleKey("other")),
        "main's table links the modules whose entries it names");
    const std::vector<std::string> mainAllowed = {
        fixtureModuleKey("purelib"),
        fixtureModuleKey("lib"),
        fixtureModuleKey("other"),
        fixtureModuleKey("types_only"),
        ambientModuleKey(*facts.set, "prelude"),
        ambientModuleKey(*facts.set, "types")};
    bool mainUnexpected = false;
    for (const std::string &target : mainImports) {
        if (std::find(mainAllowed.begin(), mainAllowed.end(), target) == mainAllowed.end()) {
            mainUnexpected = true;
        }
    }
    check(
        !mainUnexpected,
        "main links only the modules it imports, its named targets and the ambient modules");
    check(
        importNames(other) == std::vector<std::string>{fixtureModuleKey("lib")},
        "other's table links its one imported module");
    check(importNames(purelib).empty(), "purelib's table links nothing");
    check(importNames(lib).empty(), "lib's table links nothing");
    check(importNames(typesOnly).empty(), "the type-only module's table links nothing");

    bool linksSelfOrMissing = false;
    bool linksWrongTable = false;
    for (const EnvTable *table : set.all()) {
        for (const auto &[target, targetTable] : table->imports()) {
            if (target == table->moduleKey() || targetTable == table) {
                linksSelfOrMissing = true;
            }
            const EnvTable *expected = set.table(target);
            if (expected == nullptr || targetTable != expected) {
                linksWrongTable = true;
            }
        }
        check(
            std::is_sorted(
                table->imports().begin(),
                table->imports().end(),
                [](const auto &left, const auto &right) { return left.first < right.first; }),
            "import links are sorted by target module key");
        bool duplicateLink = false;
        for (std::size_t index = 1; index < table->imports().size(); ++index) {
            if (table->imports()[index - 1].first == table->imports()[index].first) {
                duplicateLink = true;
            }
        }
        check(!duplicateLink, "a table links a target module at most once");
    }
    check(!linksSelfOrMissing, "an import link names another table in the same set");
    check(!linksWrongTable, "an import link points at the table of the module it names");

    const std::vector<const EnvEntry *> adds =
        namedEntries(purelib, "add", EnvEntryKind::Plain);
    if (!adds.empty()) {
        const EnvEntry *target = adds.front();
        const std::string encoded = camel::runtime::envEntryKey(target->key);
        const EnvEntry *own = purelib.findOwn(encoded);
        check(own == target, "the target table finds its own entry");
        check(
            main.findOwn(encoded) == nullptr,
            "the importer's own table does not hold the target's entry");
        const EnvEntry *through = main.lookup(target->key);
        check(
            through == target, "the importer reads the target table's entry through its import link");
        if (through != nullptr) {
            check(
                through->graph == target->graph &&
                    program.graph(through->graph->id()) == through->graph,
                "the entry read through the link names the target table's graph");
        }
        const std::size_t mainRows = main.entries().size();
        (void)main.lookup(target->key);
        check(
            main.entries().size() == mainRows,
            "an importer's own table is unchanged by a lookup through a link");
    } else {
        check(false, "purelib has a plain entry for the import check");
    }

    const std::vector<const EnvEntry *> scaled =
        namedEntries(lib, "scaled", EnvEntryKind::Plain);
    if (!scaled.empty()) {
        const EnvEntry *target = scaled.front();
        const EnvEntry *through = main.lookup(target->key);
        check(
            through == target,
            "the importer reads a second target module's entry through its import link");
        check(
            main.findOwn(camel::runtime::envEntryKey(target->key)) == nullptr,
            "the second target's entry is not copied into the importer's own table");
    } else {
        check(false, "lib has a plain entry for the import check");
    }

    const std::vector<const EnvEntry *> scales =
        namedEntries(lib, "scale", EnvEntryKind::Instance);
    if (!scales.empty()) {
        const EnvEntry *target = scales.front();
        const EnvEntry *through = main.lookup(target->key);
        check(
            through == target,
            "the requester reads an instance from its template's table through its import link");
        check(
            main.findOwn(camel::runtime::envEntryKey(target->key)) == nullptr,
            "an instance requested by the importer stays in its template's table");
    } else {
        check(false, "lib has a scale instance for the import check");
    }

    const std::vector<const EnvEntry *> otherScale =
        namedEntries(other, "other_scale", EnvEntryKind::Plain);
    if (!otherScale.empty()) {
        const EnvEntry *target = otherScale.front();
        const EnvEntry *through = main.lookup(target->key);
        check(
            through == target,
            "the importer reads a second requester's function through its import link");
        check(
            main.findOwn(camel::runtime::envEntryKey(target->key)) == nullptr,
            "the second requester's function is not copied into the importer's own table");
    } else {
        check(false, "other has a plain entry for the import check");
    }

    EnvEntryKey missing;
    missing.module = fixtureModuleKey("purelib");
    missing.qualifiedName = "purelib::missing";
    missing.signature = "() -> int";
    missing.overload = "0";
    missing.kind = EnvEntryKind::Plain;
    check(purelib.lookup(missing) == nullptr, "a target table does not answer an unknown key");
    check(main.lookup(missing) == nullptr, "an importer does not answer an unknown key");
}

void countGraphs(const Program &program, std::size_t &graphs, std::size_t &nodes) {
    graphs = program.graphs().size();
    nodes = 0;
    for (const GCGraph *graph : program.graphs()) {
        nodes += static_cast<std::size_t>(graph->nodeCount());
    }
}

/// The table names graphs the load already built: every entry is a graph the program holds, the
/// entries name distinct graphs, a lookup adds neither a graph nor a node, and building a table
/// set from existing graphs adds none either.
void checkNoGraph(const Program &program, const TableFacts &facts) {
    std::size_t graphs = 0;
    std::size_t nodes = 0;
    countGraphs(program, graphs, nodes);
    check(graphs > 0 && nodes > 0, "the program has graphs and nodes to read");

    std::vector<const GCGraph *> entryGraphs;
    bool allPresent = true;
    for (const EnvTable *table : facts.set->all()) {
        for (const EnvEntry &entry : table->entries()) {
            if (entry.graph == nullptr) {
                allPresent = false;
                continue;
            }
            const bool present =
                std::find(program.graphs().begin(), program.graphs().end(), entry.graph) !=
                program.graphs().end();
            if (!present || program.graph(entry.graph->id()) != entry.graph) {
                allPresent = false;
            }
            entryGraphs.push_back(entry.graph);
        }
    }
    check(allPresent, "every table entry names a graph the program already has");
    std::sort(entryGraphs.begin(), entryGraphs.end());
    check(
        std::adjacent_find(entryGraphs.begin(), entryGraphs.end()) == entryGraphs.end(),
        "the table entries name distinct graphs");
    check(
        entryGraphs.size() == facts.allRows,
        "the number of distinct graphs named by entries is the number of entries");

    const EnvEntry *sample = nullptr;
    for (const EnvEntry &entry : facts.lib->entries()) {
        if (entry.key.kind == EnvEntryKind::Instance) {
            sample = &entry;
            break;
        }
    }
    if (sample == nullptr) {
        check(false, "lib has an instance entry to look up");
        return;
    }
    const std::size_t rowsBefore = facts.rows;
    (void)facts.main->lookup(sample->key);
    std::size_t afterGraphs = 0;
    std::size_t afterNodes = 0;
    countGraphs(program, afterGraphs, afterNodes);
    check(
        afterGraphs == graphs && afterNodes == nodes,
        "a table lookup adds no graph and no node");

    EnvTableSetBuilder builder;
    builder.addModule("fresh");
    EnvEntryKey key = sample->key;
    key.module = "fresh";
    builder.addEntry(key, sample->graph);
    EnvTableSet *built = builder.build();
    check(
        built != nullptr && built->table("fresh") != nullptr &&
            built->table("fresh")->findOwn(camel::runtime::envEntryKey(key)) != nullptr,
        "a table set can be built over a graph the program already has");
    std::size_t builtGraphs = 0;
    std::size_t builtNodes = 0;
    countGraphs(program, builtGraphs, builtNodes);
    check(
        builtGraphs == graphs && builtNodes == nodes,
        "building a table set adds no graph to the program");
    check(
        facts.set->table(fixtureModuleKey("lib"))->entries().size() == 7 && rowsBefore == 14,
        "the lookup and the fresh table set do not change the load's tables");
}

bool compileOnce(
    const std::filesystem::path &root,
    const std::function<void(const Program &program, const context_ptr_t &context)> &inspect) {
    const std::filesystem::path mainPath = root / "main.cml";
    const std::string mainText = camel::utils::pathToUtf8(mainPath);
    const std::string entryDir = camel::utils::pathToUtf8(root);
    auto diagnostics = std::make_shared<Diagnostics>("camel-envtable", mainText);
    auto parser = std::make_shared<CamelParser>(diagnostics);
    auto context = Context::create(
        EntryConfig{
            .entryDir = entryDir,
            .entryFile = mainText,
            .searchPaths = camel::utils::buildModuleSearchPaths(entryDir),
        },
        DiagsConfig{});
    auto mainModule = std::make_shared<UserDefinedModule>(
        camel::utils::moduleNameOfFile(mainText), mainText, context, parser);
    context->setMainModule(mainModule);
    std::ifstream sourceFile(mainPath);
    if (!sourceFile) {
        check(false, "the fixture's entry source opens");
        return false;
    }
    parser->parse(sourceFile);
    sourceFile.close();
    camel::core::module::compileForLoad(mainModule, CompileStage::Done);
    if (!mainModule->loaded()) {
        check(false, "the fixture compiles and loads");
        return false;
    }
    check(true, "the fixture compiles and loads");
    const Program *program = context->entryProgram();
    if (program == nullptr) {
        check(false, "the load produced an entry program");
        return false;
    }
    inspect(*program, context);
    return true;
}

void checkCalleeRefs(const Program &program, const TableFacts &facts) {
    const EnvEntry *hidden = firstNamedEntry(*facts.purelib, "hidden", EnvEntryKind::Plain);
    const EnvEntry *mainFunction =
        firstNamedEntry(*facts.main, "main", EnvEntryKind::Plain);
    check(
        hidden != nullptr && mainFunction != nullptr,
        "the fixture has the hidden function and the entry function");
    if (hidden == nullptr || mainFunction == nullptr) {
        return;
    }
    const camel::core::SymId hiddenName =
        camel::core::internSymbol(camel::runtime::envEntryKey(hidden->key));
    bool hiddenCallNamed = false;
    bool namedNodeHasNoId = true;
    bool namedNodeResolves = true;
    bool namedNodeNameResolves = true;
    bool namedRefInTable = false;
    bool namedNodeLeavesNoValueCallee = true;
    std::size_t namedFuncNodes = 0;
    std::size_t valueFuncNodes = 0;
    std::size_t valueBindNodes = 0;
    bool mainHasNamedCall = false;
    for (const GCGraph *graph : program.graphs()) {
        for (camel::runtime::gc_node_ref_t ref = 0; ref < graph->nodeCount(); ++ref) {
            const camel::runtime::GCNode *node = graph->node(ref);
            if (node == nullptr) {
                continue;
            }
            if (node->kind == camel::runtime::GCNodeKind::Bind) {
                if (camel::runtime::isValid(graph->calleeIdOf(ref)) &&
                    graph->calleeNameOf(ref) == camel::core::kEmptySym) {
                    ++valueBindNodes;
                }
                continue;
            }
            if (node->kind != camel::runtime::GCNodeKind::Func) {
                continue;
            }
            const camel::core::SymId name = graph->calleeNameOf(ref);
            if (name == camel::core::kEmptySym) {
                if (camel::runtime::isValid(graph->calleeIdOf(ref))) {
                    ++valueFuncNodes;
                }
                continue;
            }
            ++namedFuncNodes;
            if (graph == mainFunction->graph) {
                mainHasNamedCall = true;
            }
            if (name == hiddenName) {
                hiddenCallNamed = true;
                namedNodeHasNoId =
                    namedNodeHasNoId &&
                    graph->calleeIdOf(ref) == camel::runtime::kInvalidGraphId;
                namedNodeResolves =
                    namedNodeResolves &&
                    program.calleeOf(program.enclosingTable(*graph), *graph, ref) == hidden->graph;
                namedNodeNameResolves =
                    namedNodeNameResolves &&
                    program.calleeOfName(program.enclosingTable(*graph), name) == hidden->graph;
                for (std::size_t i = 0; i < graph->refs().size(); ++i) {
                    if (graph->isNamedRef(i) && graph->refName(i) == name) {
                        namedRefInTable = true;
                    }
                }
                for (const camel::runtime::GCGraph *held :
                     graph->refsWithRole(camel::runtime::kGraphRefCallee)) {
                    if (held != nullptr && held->id() == hidden->graph->id()) {
                        namedNodeLeavesNoValueCallee = false;
                    }
                }
            }
        }
    }
    bool rootHasValueRef = false;
    for (std::size_t i = 0; i < program.root()->refs().size(); ++i) {
        const camel::runtime::GCGraph *held = program.root()->refs()[i];
        if (!program.root()->isNamedRef(i) && held != nullptr &&
            camel::runtime::isValid(held->id())) {
            rootHasValueRef = true;
        }
    }
    check(hiddenCallNamed, "a direct call to an environment-table entry is written by name");
    check(namedNodeHasNoId, "a by-name direct call carries no graph id");
    check(namedRefInTable, "the graph's reference table carries the direct call by name");
    check(
        namedNodeLeavesNoValueCallee,
        "the named direct call leaves no by-value callee entry");
    check(namedNodeResolves, "the program resolves the named call to the table entry's graph");
    check(
        namedNodeNameResolves,
        "the program resolves the named call by name to the table entry's graph");
    check(mainHasNamedCall, "the entry function's direct calls are written by name");
    check(
        valueFuncNodes > 0 || valueBindNodes > 0 || rootHasValueRef,
        "a lambda or function value is still held by value");
    std::cout << "named function nodes: " << namedFuncNodes
              << ", by-value function nodes: " << valueFuncNodes
              << ", by-value bind nodes: " << valueBindNodes
              << ", root by-value references: " << (rootHasValueRef ? 1 : 0) << '\n';
}

void checkTableCalls(const Program &program, const TableFacts &facts) {
    const EnvEntry *mainFunction =
        firstNamedEntry(*facts.main, "main", EnvEntryKind::Plain);
    check(mainFunction != nullptr, "the entry module's main function has a table entry");
    if (mainFunction == nullptr) {
        return;
    }
    std::vector<const GCGraph *> entryGraphs;
    for (const EnvTable *table : facts.set->all()) {
        if (!fixtureModule(table->moduleKey())) {
            continue;
        }
        for (const EnvEntry &entry : table->entries()) {
            entryGraphs.push_back(entry.graph);
        }
    }
    std::size_t namedCalls = 0;
    bool allResolve = true;
    bool allByKey = true;
    bool allTablesMatch = true;
    bool allCallersHaveTable = true;
    bool mainCallsImported = false;
    for (const EnvTable *table : facts.set->all()) {
        if (!fixtureModule(table->moduleKey())) {
            continue;
        }
        for (const EnvEntry &entry : table->entries()) {
            const GCGraph *caller = entry.graph;
            for (camel::runtime::gc_node_ref_t ref = 0; ref < caller->nodeCount(); ++ref) {
                const camel::runtime::GCNode *node = caller->node(ref);
                if (node == nullptr || node->kind != camel::runtime::GCNodeKind::Func) {
                    continue;
                }
                const camel::core::SymId name = caller->calleeNameOf(ref);
                if (name == camel::core::kEmptySym) {
                    continue;
                }
                ++namedCalls;
                const GCGraph *target = program.calleeOf(table, *caller, ref);
                allResolve = allResolve && target != nullptr;
                const EnvEntry *byKey =
                    findEntry(program.envTables(), camel::core::symbolText(name));
                allByKey = allByKey && byKey != nullptr && byKey->graph == target;
                const EnvTable *targetTable =
                    target != nullptr ? program.enclosingTable(target) : nullptr;
                const EnvTable *callerTable = table;
                allCallersHaveTable = allCallersHaveTable && callerTable != nullptr;
                allTablesMatch =
                    allTablesMatch && byKey != nullptr && targetTable != nullptr &&
                    targetTable == program.envTables()->table(byKey->key.module);
                if (caller == mainFunction->graph && byKey != nullptr &&
                    byKey->key.module != fixtureModuleKey("main")) {
                    mainCallsImported = true;
                }
            }
        }
    }
    check(namedCalls > 0, "the fixture graphs hold named direct calls");
    check(allResolve, "every named direct call resolves through the program's tables");
    check(allByKey, "every named direct call resolves to the entry its key names");
    check(allTablesMatch, "every resolved callee belongs to the table its entry names");
    check(allCallersHaveTable, "every calling graph belongs to a module table");
    check(
        mainCallsImported,
        "the entry module's named call resolves to an imported module's entry");
    std::cout << "named direct calls in the fixture graphs: " << namedCalls << '\n';
}

void checkFunctionTables(const Program &program, const TableFacts &facts) {
    const EnvEntry *hidden = firstNamedEntry(*facts.purelib, "hidden", EnvEntryKind::Plain);
    check(hidden != nullptr, "the fixture has a function entry to make a value of");
    if (hidden == nullptr) {
        return;
    }
    auto &heap = camel::core::mm::autoSpace();
    auto *emptyClosure =
        camel::core::type::TupleType::create(std::vector<camel::core::type::Type *>{});
    ::Function *fromProgram = ::Function::create(
        hidden->graph, emptyClosure, heap, program.enclosingTable(hidden->graph));
    check(
        fromProgram->graph() == hidden->graph,
        "a function value made for an entry names that entry's graph");
    check(
        fromProgram->envTable() == facts.purelib,
        "a function value made with the program's table for its graph finds the module's table");
    ::Function *explicitTable = ::Function::create(
        hidden->graph, emptyClosure, heap, facts.typesOnly);
    check(
        explicitTable->envTable() == facts.typesOnly,
        "a function value's own table is the table it was made with");
    check(
        explicitTable->graph() == hidden->graph,
        "a function value with its own table still names the entry's graph");
}

void checkRebind(
    const Program &program, const context_ptr_t &context, const TableFacts &facts) {
    const EnvEntry *hidden = firstNamedEntry(*facts.purelib, "hidden", EnvEntryKind::Plain);
    check(hidden != nullptr, "the fixture has a function entry to rebind");
    if (hidden == nullptr) {
        return;
    }
    const camel::core::SymId hiddenName =
        camel::core::internSymbol(camel::runtime::envEntryKey(hidden->key));
    GCGraph *caller = nullptr;
    camel::runtime::gc_node_ref_t callRef = camel::runtime::kInvalidNodeRef;
    for (const EnvEntry &entry : facts.purelib->entries()) {
        for (camel::runtime::gc_node_ref_t ref = 0; ref < entry.graph->nodeCount(); ++ref) {
            const camel::runtime::GCNode *node = entry.graph->node(ref);
            if (node != nullptr && node->kind == camel::runtime::GCNodeKind::Func &&
                entry.graph->calleeNameOf(ref) == hiddenName) {
                caller = entry.graph;
                callRef = ref;
                break;
            }
        }
        if (caller != nullptr) {
            break;
        }
    }
    check(caller != nullptr, "another module function calls the entry by name");
    if (caller == nullptr) {
        return;
    }
    GCGraph *oldHidden = hidden->graph;
    const EnvTable *oldTable = facts.purelib;
    check(
        program.calleeOf(program.enclosingTable(*caller), *caller, callRef) == oldHidden,
        "before the change the caller's named call resolves to the old graph");
    auto &heap = camel::core::mm::autoSpace();
    auto *emptyClosure =
        camel::core::type::TupleType::create(std::vector<camel::core::type::Type *>{});
    ::Function *oldFunction =
        ::Function::create(oldHidden, emptyClosure, heap, program.enclosingTable(oldHidden));
    check(
        oldFunction->graph() == oldHidden && oldFunction->envTable() == oldTable,
        "an old function value names the old graph and the old table");
    ::Function *oldCallerFunction =
        ::Function::create(caller, emptyClosure, heap, program.enclosingTable(caller));
    check(
        oldCallerFunction->graph() == caller && oldCallerFunction->envTable() == oldTable,
        "an old function value over the unchanged caller carries the old table");

    camel::runtime::RuntimeGraphDraftSession session(context, &program);
    camel::runtime::GraphDraft &draft = session.edit(oldHidden).edit();
    bool changed = false;
    for (camel::runtime::gc_node_ref_t ref = 0; ref < draft.nodeSlotCount(); ++ref) {
        if (!draft.alive(ref)) {
            continue;
        }
        const camel::runtime::DraftNodeHeader *header = draft.header(ref);
        if (header == nullptr || header->kind != camel::runtime::GCNodeKind::Data ||
            header->dataIndex >= 0) {
            continue;
        }
        const std::size_t slot = static_cast<std::size_t>(-header->dataIndex);
        if (slot < draft.staticSlots().size() &&
            camel::core::rtdata::fromSlot<std::int32_t>(draft.staticSlots()[slot]) == 2) {
            draft.setStaticSlot(
                slot, camel::core::rtdata::toSlot<std::int32_t>(3));
            changed = true;
            break;
        }
    }
    check(changed, "the called function's constant is found in its static slots");
    if (!changed) {
        return;
    }
    const Program *next = session.commit();
    check(next != nullptr && next != &program, "the commit produces a new program version");
    if (next == nullptr) {
        return;
    }
    const EnvEntry *newHiddenEntry =
        findEntry(next->envTables(), camel::runtime::envEntryKey(hidden->key));
    GCGraph *newHidden = newHiddenEntry != nullptr ? newHiddenEntry->graph : nullptr;
    check(
        newHidden != nullptr && newHidden != oldHidden,
        "the changed function is a new graph in the new program's table");
    GCGraph *newCaller = next->graph(caller->id());
    check(
        newCaller == caller,
        "the caller graph is taken over unchanged, not re-encoded");
    check(
        newHidden != nullptr && newCaller != nullptr &&
            next->calleeOf(next->enclosingTable(*newCaller), *newCaller, callRef) == newHidden,
        "the new program resolves the unchanged caller's named call to the new graph");
    check(
        newHidden != nullptr &&
            next->calleeOfName(next->enclosingTable(*newCaller), hiddenName) == newHidden,
        "the new program's named lookup answers the new graph");
    check(
        program.calleeOf(program.enclosingTable(*caller), *caller, callRef) == oldHidden &&
            program.calleeOfName(program.enclosingTable(*caller), hiddenName) == oldHidden,
        "the old program still resolves the caller's named call to the old graph");
    const EnvTable *newTable =
        newHidden != nullptr ? next->enclosingTable(newHidden) : nullptr;
    check(
        newTable != nullptr && newTable != oldTable,
        "the new program's table is a new table");
    check(
        program.enclosingTable(oldHidden) == oldTable &&
            next->enclosingTable(caller) != nullptr,
        "the old program keeps its table and the caller has a table in the new program");
    ::Function *newFunction = newHidden != nullptr
                                  ? ::Function::create(
                                        newHidden, emptyClosure, heap, next->enclosingTable(newHidden))
                                  : nullptr;
    check(
        newFunction != nullptr && newFunction->graph() == newHidden &&
            newFunction->envTable() == newTable,
        "a new function value names the new graph and the new table");
    check(
        oldFunction->graph() == oldHidden && oldFunction->envTable() == oldTable,
        "the old function value still names the old graph and the old table");
    ::Function *newCallerFunction =
        newCaller != nullptr
            ? ::Function::create(newCaller, emptyClosure, heap, next->enclosingTable(newCaller))
            : nullptr;
    check(
        newCallerFunction != nullptr && newCallerFunction->graph() == newCaller &&
            newCallerFunction->envTable() != oldTable &&
            newCallerFunction->envTable() == next->enclosingTable(newCaller),
        "a new function value over the unchanged caller carries the new table");
    check(
        newCallerFunction != nullptr && newHidden != nullptr &&
            next->calleeOf(oldCallerFunction->envTable(), *newCaller, callRef) == oldHidden &&
            next->calleeOf(newCallerFunction->envTable(), *newCaller, callRef) == newHidden,
        "resolution follows the table the function value holds, not the program's table set");
}

/// A function constant of `graph`'s static area whose value names `target`, or null.
const ::Function *staticFunctionValueNaming(const GCGraph &graph, const GCGraph *target) {
    const camel::core::type::TupleType *types = graph.staticDataType();
    if (types == nullptr) {
        return nullptr;
    }
    const auto slots = graph.staticSlots();
    for (std::size_t i = 1; i < slots.size() && i < types->size(); ++i) {
        const camel::core::type::Type *type = types->typeAt(i);
        if (type == nullptr || type->code() != camel::core::type::TypeCode::Function ||
            slots[i] == NullSlot) {
            continue;
        }
        auto *value = camel::core::rtdata::fromSlot<::Function *>(slots[i]);
        if (value != nullptr && value->graph() == target) {
            return value;
        }
    }
    return nullptr;
}

/// The bytes `graph` freezes into, or false when the block cannot be written.
bool encodeGraphBytes(
    const GCGraph &graph, const GCGraph &root, camel::core::type::StableTypeTableWriter &typeWriter,
    std::string &bytes) {
    const std::vector<const GCGraph *> unit = {&graph};
    camel::runtime::GraphBlockEncodeContext encodeContext;
    encodeContext.unitGraphs = std::span<const GCGraph *const>(unit.data(), unit.size());
    encodeContext.unitRoot   = &root;
    encodeContext.typeTable  = &typeWriter;
    const camel::runtime::GraphBlockEncoding encoded =
        camel::runtime::encodeGraphBlock(graph, encodeContext);
    if (!encoded.encoded) {
        std::cout << "     encode of " << graph.name() << " said: " << encoded.detail << '\n';
        bytes.clear();
        return false;
    }
    bytes = encoded.bytes;
    return true;
}

/// The content check of a rewrite of a graph one function calls by name and another holds as a
/// function value: a constant of `target` is changed and the commit is read for which graphs got
/// new versions. The graph that holds a function value of `target` is the caller a new target
/// drags along -- the value is written by name, so the holder's reference table names the graph
/// by its key and the holder reaches it as a value-holding reference; the graphs that call
/// `target` by name and an unrelated graph are the same objects with the same block bytes. The
/// entry program's root is a new version too: it declares `target` as one of its nested graphs,
/// so the commit encodes a new root that names the new target, and the root holds the entry
/// function value whose table the commit rebinds into the new program.
/// The graphs the old program keeps are the graphs the new one keeps (`ProgramGraphHold::keptGraphs`): a
/// compiled program also holds table entries that nothing reaches, and a commit hands on what the
/// program keeps, not those entries.
void checkValueRewrite(const Program &program, const context_ptr_t &context) {
    const EnvTableSet *set  = program.envTables();
    const EnvTable *vlib    = set != nullptr ? set->table(fixtureModuleKey("vlib")) : nullptr;
    const EnvTable *mainTbl = set != nullptr ? set->table(fixtureModuleKey("main")) : nullptr;
    const EnvEntry *target =
        vlib != nullptr ? firstNamedEntry(*vlib, "target", EnvEntryKind::Plain) : nullptr;
    const EnvEntry *other =
        vlib != nullptr ? firstNamedEntry(*vlib, "other", EnvEntryKind::Plain) : nullptr;
    const EnvEntry *byValue =
        mainTbl != nullptr ? firstNamedEntry(*mainTbl, "by_value", EnvEntryKind::Plain) : nullptr;
    const EnvEntry *named =
        mainTbl != nullptr ? firstNamedEntry(*mainTbl, "named", EnvEntryKind::Plain) : nullptr;
    const EnvEntry *mainFunction =
        mainTbl != nullptr ? firstNamedEntry(*mainTbl, "main", EnvEntryKind::Plain) : nullptr;
    check(
        target != nullptr && other != nullptr && byValue != nullptr && named != nullptr &&
            mainFunction != nullptr,
        "the value fixture's tables name target, other, named, by_value and main");
    if (target == nullptr || other == nullptr || byValue == nullptr || named == nullptr ||
        mainFunction == nullptr) {
        return;
    }
    GCGraph *targetGraph = target->graph;
    GCGraph *otherGraph  = other->graph;
    GCGraph *namedGraph  = named->graph;
    GCGraph *mainGraph   = mainFunction->graph;
    GCGraph *holderGraph = byValue->graph;
    const camel::core::SymId targetName =
        camel::core::internSymbol(camel::runtime::envEntryKey(target->key));
    camel::runtime::gc_node_ref_t namedCall = camel::runtime::kInvalidNodeRef;
    for (camel::runtime::gc_node_ref_t ref = 0; ref < namedGraph->nodeCount(); ++ref) {
        const camel::runtime::GCNode *node = namedGraph->node(ref);
        if (node != nullptr && node->kind == camel::runtime::GCNodeKind::Func &&
            namedGraph->calleeNameOf(ref) == targetName) {
            namedCall = ref;
            break;
        }
    }
    check(
        namedCall != camel::runtime::kInvalidNodeRef &&
            program.calleeOf(program.enclosingTable(*namedGraph), *namedGraph, namedCall) ==
                targetGraph,
        "the named caller calls target by name and the program resolves it to the old graph");
    if (namedCall == camel::runtime::kInvalidNodeRef) {
        return;
    }
    std::vector<GCGraph *> holders;
    for (GCGraph *graph : program.graphs()) {
        if (staticFunctionValueNaming(*graph, targetGraph) != nullptr) {
            holders.push_back(graph);
        }
    }
    check(
        holders.size() == 1 && holders.front() == holderGraph,
        "by_value is the only graph that holds target by value");
    if (holders.size() != 1 || holders.front() != holderGraph) {
        std::cout << "     graphs holding target by value: " << holders.size() << '\n';
        return;
    }
    const ::Function *oldValue = staticFunctionValueNaming(*holderGraph, targetGraph);
    check(
        oldValue != nullptr && oldValue->graph() == targetGraph,
        "the value holder's function constant names the old target graph");

    camel::core::type::StableTypeTableWriter typeWriter;
    std::string namedBefore;
    std::string otherBefore;
    const bool encodedBefore =
        encodeGraphBytes(*namedGraph, *program.root(), typeWriter, namedBefore) &&
        encodeGraphBytes(*otherGraph, *program.root(), typeWriter, otherBefore);
    check(
        encodedBefore,
        "the named caller and the unrelated graph freeze into graph blocks before the commit");
    if (!encodedBefore) {
        return;
    }

    camel::runtime::RuntimeGraphDraftSession session(context, &program);
    camel::runtime::GraphDraft &draft = session.edit(targetGraph).edit();
    bool changed                      = false;
    for (camel::runtime::gc_node_ref_t ref = 0; ref < draft.nodeSlotCount(); ++ref) {
        if (!draft.alive(ref)) {
            continue;
        }
        const camel::runtime::DraftNodeHeader *header = draft.header(ref);
        if (header == nullptr || header->kind != camel::runtime::GCNodeKind::Data ||
            header->dataIndex >= 0) {
            continue;
        }
        const std::size_t slot = static_cast<std::size_t>(-header->dataIndex);
        if (slot < draft.staticSlots().size() &&
            camel::core::rtdata::fromSlot<std::int32_t>(draft.staticSlots()[slot]) == 2) {
            draft.setStaticSlot(slot, camel::core::rtdata::toSlot<std::int32_t>(3));
            changed = true;
            break;
        }
    }
    check(changed, "the rewritten function's constant is found in its static slots");
    if (!changed) {
        return;
    }
    const Program *next = session.commit();
    check(next != nullptr && next != &program, "the commit produces a new program version");
    if (next == nullptr) {
        return;
    }
    GCGraph *newTarget = next->graph(targetGraph->id());
    GCGraph *newHolder = next->graph(holderGraph->id());
    GCGraph *newNamed  = next->graph(namedGraph->id());
    GCGraph *newOther  = next->graph(otherGraph->id());
    GCGraph *newMain   = next->graph(mainGraph->id());
    GCGraph *newRoot   = next->root();
    check(
        newTarget != nullptr && newTarget != targetGraph,
        "the rewritten target is a new graph version");
    check(
        newHolder != nullptr && newHolder != holderGraph,
        "the graph that holds target by value gets a new version");
    check(
        newRoot != nullptr && newRoot != program.root() && newRoot->id() == program.root()->id(),
        "the entry root graph gets a new version for its entry function value");
    check(newNamed == namedGraph, "the by-name caller is taken over unchanged, same graph object");
    check(newMain == mainGraph, "the entry function is taken over unchanged, same graph object");
    check(newOther == otherGraph, "the unrelated graph is taken over unchanged");
    std::vector<camel::runtime::GraphId> replaced;
    for (const GCGraph *graph : next->graphs()) {
        const GCGraph *before = program.graph(graph->id());
        if (before != nullptr && before != graph) {
            replaced.push_back(graph->id());
        }
    }
    const auto idSet = [](const std::vector<GCGraph *> &graphs) {
        std::vector<uint32_t> ids;
        ids.reserve(graphs.size());
        for (const GCGraph *graph : graphs) {
            ids.push_back(camel::runtime::toValue(graph->id()));
        }
        std::sort(ids.begin(), ids.end());
        return ids;
    };
    const std::vector<uint32_t> keptBefore = idSet(camel::runtime::ProgramGraphHold(program).keptGraphs());
    const std::vector<uint32_t> keptAfter  = idSet(camel::runtime::ProgramGraphHold(*next).keptGraphs());
    check(keptBefore == keptAfter, "the new program keeps the same set of graph ids");
    const auto replacedHas = [&](const GCGraph *graph) {
        return std::find(replaced.begin(), replaced.end(), graph->id()) != replaced.end();
    };
    check(
        replaced.size() == 3 && replacedHas(targetGraph) && replacedHas(holderGraph) &&
            replacedHas(program.root()),
        "only the rewritten graph, its by-value holder and the entry root get new versions");
    if (replaced.size() != 3) {
        std::cout << "     graphs with a new version: " << replaced.size() << '\n';
    }
    if (newTarget == nullptr || newHolder == nullptr) {
        return;
    }
    check(
        oldValue != nullptr && oldValue->graph() == targetGraph,
        "the old function value still names the old target graph");
    check(
        next->calleeOf(next->enclosingTable(*namedGraph), *namedGraph, namedCall) == newTarget,
        "the new program resolves the unchanged by-name caller to the new graph");
    check(
        program.calleeOf(program.enclosingTable(*namedGraph), *namedGraph, namedCall) ==
                targetGraph &&
            program.graph(targetGraph->id()) == targetGraph,
        "the old program keeps its target and its resolution of the named call");
    const ::Function *newValue = staticFunctionValueNaming(*newHolder, newTarget);
    check(
        newValue != nullptr && newValue->graph() == newTarget,
        "the new holder's function value names the new target graph");
    check(
        newValue != nullptr && newValue->nameSym() != camel::core::kEmptySym &&
            next->calleeOfName(next->enclosingTable(*newHolder), newValue->nameSym()) == newTarget,
        "the new holder's function value is written by name and the new program resolves its key to the new target graph");
    std::string namedAfter;
    std::string otherAfter;
    const bool encodedAfter =
        encodeGraphBytes(*namedGraph, *next->root(), typeWriter, namedAfter) &&
        encodeGraphBytes(*otherGraph, *next->root(), typeWriter, otherAfter);
    check(
        encodedAfter && namedAfter == namedBefore,
        "the named caller's graph bytes are identical before and after the commit");
    check(
        encodedAfter && otherAfter == otherBefore,
        "the unrelated graph's bytes are identical before and after the commit");
}

void printValueSummary() {
    if (failures != 0) {
        std::cout << "envtable value-rewrite: FAIL\n";
        return;
    }
    std::cout << "envtable value-rewrite: ok\n";
}

void printSummary(
    const char *mode, const TableFacts &facts, std::size_t graphs = 0, std::size_t nodes = 0) {
    if (failures != 0) {
        std::cout << "envtable " << mode << ": FAIL\n";
        return;
    }
    std::cout << "envtable " << mode << ": ok tables=" << facts.tables << " rows=" << facts.rows;
    if (graphs != 0 || nodes != 0) {
        std::cout << " graphs=" << graphs << " nodes=" << nodes;
    }
    std::cout << " allTables=" << facts.allTables << " allRows=" << facts.allRows << '\n';
}

int run(const std::string &mode) {
    camel::ScopedRuntime runtime;
    camel::boot();
    camel_install_compiler_provider();
    ScratchDirectory scratch(scratchRoot());
    writeFixture(scratch.root);

    if (mode == "--membership") {
        std::string coldSummary;
        TableFacts coldFacts;
        const bool cold = compileOnce(scratch.root, [&](const Program &program, const context_ptr_t &) {
            checkTableStructure(program, coldFacts);
            if (coldFacts.set != nullptr) {
                checkMembership(program, coldFacts);
            }
            coldSummary = tableSummary(program);
        });
        if (cold) {
            const std::string purelibSource =
                camel::utils::pathToUtf8(scratch.root / "purelib.cml");
            const std::filesystem::path container = camel::utils::pathFromUtf8(
                camel::compile::cache::unitCachePath(purelibSource));
            check(
                std::filesystem::exists(container),
                "the function-only module left a container beside its source");
        }
        std::string warmSummary;
        TableFacts warmFacts;
        if (cold) {
            const bool warm = compileOnce(scratch.root, [&](const Program &program, const context_ptr_t &) {
                checkTableStructure(program, warmFacts);
                if (warmFacts.set != nullptr) {
                    checkMembership(program, warmFacts);
                }
                warmSummary = tableSummary(program);
            });
            check(warm, "the cache-hit load compiles and loads");
            check(
                coldSummary == warmSummary && !coldSummary.empty(),
                "the cache-hit load gives the same tables as the cold load");
            if (warmFacts.set != nullptr) {
                check(
                    warmFacts.purelib != nullptr &&
                        warmFacts.purelib->entries().size() == 3,
                    "the cache-hit load keeps purelib's three function entries");
                check(
                    warmFacts.lib != nullptr && warmFacts.lib->entries().size() == 7,
                    "the cache-hit load keeps lib's functions and instances");
            }
        }
        printSummary("membership", warmFacts.set != nullptr ? warmFacts : coldFacts);
        return failures == 0 ? 0 : 1;
    }

    if (mode == "--imports") {
        TableFacts facts;
        compileOnce(scratch.root, [&](const Program &program, const context_ptr_t &) {
            checkTableStructure(program, facts);
            if (facts.set != nullptr) {
                checkImports(program, facts);
            }
        });
        printSummary("imports", facts);
        return failures == 0 ? 0 : 1;
    }

    if (mode == "--no-graph") {
        TableFacts facts;
        std::size_t graphs = 0;
        std::size_t nodes = 0;
        compileOnce(scratch.root, [&](const Program &program, const context_ptr_t &) {
            checkTableStructure(program, facts);
            if (facts.set != nullptr) {
                checkNoGraph(program, facts);
                countGraphs(program, graphs, nodes);
            }
        });
        printSummary("no-graph", facts, graphs, nodes);
        return failures == 0 ? 0 : 1;
    }

    if (mode == "--callee-refs") {
        TableFacts facts;
        compileOnce(scratch.root, [&](const Program &program, const context_ptr_t &) {
            checkTableStructure(program, facts);
            if (facts.set != nullptr) {
                checkCalleeRefs(program, facts);
            }
        });
        printSummary("callee-refs", facts);
        return failures == 0 ? 0 : 1;
    }

    if (mode == "--table-calls") {
        TableFacts facts;
        compileOnce(scratch.root, [&](const Program &program, const context_ptr_t &) {
            checkTableStructure(program, facts);
            if (facts.set != nullptr) {
                checkTableCalls(program, facts);
            }
        });
        printSummary("table-calls", facts);
        return failures == 0 ? 0 : 1;
    }

    if (mode == "--function-tables") {
        TableFacts facts;
        compileOnce(scratch.root, [&](const Program &program, const context_ptr_t &) {
            checkTableStructure(program, facts);
            if (facts.set != nullptr) {
                checkFunctionTables(program, facts);
            }
        });
        printSummary("function-tables", facts);
        return failures == 0 ? 0 : 1;
    }

    if (mode == "--rebind") {
        TableFacts facts;
        compileOnce(scratch.root, [&](const Program &program, const context_ptr_t &context) {
            checkTableStructure(program, facts);
            if (facts.set != nullptr) {
                checkRebind(program, context, facts);
            }
        });
        printSummary("rebind", facts);
        return failures == 0 ? 0 : 1;
    }

    if (mode == "--value-rewrite") {
        const std::filesystem::path valueRoot = scratch.root / "value_rewrite";
        std::filesystem::create_directories(valueRoot);
        writeValueFixture(valueRoot);
        compileOnce(valueRoot, [&](const Program &program, const context_ptr_t &context) {
            checkValueRewrite(program, context);
        });
        printValueSummary();
        return failures == 0 ? 0 : 1;
    }

    std::cout << "usage: camel-envtable --membership | --imports | --no-graph | --callee-refs | "
                 "--table-calls | --function-tables | --rebind | --value-rewrite\n";
    return 2;
}

} // namespace

int main(int argc, char **argv) {
    const std::string mode = argc > 1 ? argv[1] : "--membership";
    try {
        return run(mode);
    } catch (const std::exception &) {
        std::cout << "FAIL the check threw\n";
        return 1;
    }
}