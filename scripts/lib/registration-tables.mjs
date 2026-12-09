// Copyright (c) the OpenCML Organization
// SPDX-License-Identifier: MIT

// The loaders whose pass kernels a generated table collects, read from `cmake/components.json`.
//
// The block table (design 3.4) names the three blocks and the module roots; design 3.6 makes each
// block and each module carry its own registration table, walked by that unit's own entry. So the
// list of tables is not a fact about the tree that anyone should retype: it is the block table plus
// the module roots, and this file derives the remaining details (the id, the two file names, the
// sentence the generated banner says about the caller) by convention.
//
// A module's table sits beside the module's own load entry, `pass_kernels.<id>.generated.h/.cpp`.
// A component's table has no convention to derive -- its two files live where that block's callers
// can reach them -- so the two component tables are written out here.

import fs from 'node:fs'
import path from 'node:path'
import { fileURLToPath } from 'node:url'

export const ROOT = path.resolve(path.dirname(fileURLToPath(import.meta.url)), '..', '..')

/// One `CAMEL_PASS_KERNEL(name, uri, ...)` at the head of a line: the macro is the whole of the fact.
export const MACRO = /^[ \t]*CAMEL_PASS_KERNEL\(\s*([A-Za-z_]\w*)\s*,/gm

/// One `CAMEL_GRAPH_CALLER(name)` at the head of a line: the macro is the whole of the fact.
export const GRAPH_CALLER = /^[ \t]*CAMEL_GRAPH_CALLER\(\s*([A-Za-z_]\w*)\s*\)/gm

/// One `CAMEL_EXECUTOR_FACTORY(name, "protocol", make)` at the head of a line: the macro names the
/// protocol it answers, so the pair is the whole of the fact.
export const EXECUTOR_FACTORY =
    /^[ \t]*CAMEL_EXECUTOR_FACTORY\(\s*([A-Za-z_]\w*)\s*,\s*"([^"]*)"\s*,/gm

/// One `CAMEL_BUILTIN_MODULE(name, "protocol", make)` at the head of a line, for the "is this a
/// registration kind at all" question. What the table needs beyond the pair is the preprocessor
/// condition the macro is written under, which the collector below reads line by line.
export const BUILTIN_MODULE = /^[ \t]*CAMEL_BUILTIN_MODULE\(\s*([A-Za-z_]\w*)\s*,\s*"([^"]*)"\s*,/gm

const GRID = path.join(ROOT, 'cmake', 'components.json')

/// The C++ keywords a unit's directory name can be. A namespace is written with the unit's name, so a
/// unit called after one of these needs the name its block table would give it instead.
const CPP_KEYWORDS = new Set([
    'alignas', 'alignof', 'and', 'and_eq', 'asm', 'auto', 'bitand', 'bitor', 'bool', 'break',
    'case', 'catch', 'char', 'char8_t', 'char16_t', 'char32_t', 'class', 'compl', 'concept',
    'const', 'consteval', 'constexpr', 'constinit', 'const_cast', 'continue', 'co_await',
    'co_return', 'co_yield', 'decltype', 'default', 'delete', 'do', 'double', 'dynamic_cast',
    'else', 'enum', 'explicit', 'export', 'extern', 'false', 'float', 'for', 'friend', 'goto',
    'if', 'inline', 'int', 'long', 'mutable', 'namespace', 'new', 'noexcept', 'not', 'not_eq',
    'nullptr', 'operator', 'or', 'or_eq', 'private', 'protected', 'public', 'register',
    'reinterpret_cast', 'requires', 'return', 'short', 'signed', 'sizeof', 'static',
    'static_assert', 'static_cast', 'struct', 'switch', 'template', 'this', 'thread_local',
    'throw', 'true', 'try', 'typedef', 'typeid', 'typename', 'union', 'unsigned', 'using',
    'virtual', 'void', 'volatile', 'wchar_t', 'while', 'xor', 'xor_eq',
])

function blockTable() {
    if (!fs.existsSync(GRID)) {
        console.error(`[registrations] no ${path.relative(ROOT, GRID)}: the block table is missing`)
        process.exit(2)
    }
    return JSON.parse(fs.readFileSync(GRID, 'utf8'))
}

function under(file, dir) {
    return file === dir || file.startsWith(dir + '/')
}

function sourcesUnder(dir, out) {
    const full = path.join(ROOT, dir)
    if (!fs.existsSync(full)) return out
    for (const entry of fs.readdirSync(full, { withFileTypes: true })) {
        const child = path.join(full, entry.name)
        if (entry.isDirectory()) sourcesUnder(path.relative(ROOT, child).split(path.sep).join('/'), out)
        else if (/\.(cpp|h)$/.test(entry.name)) {
            const rel = path.relative(ROOT, child).split(path.sep).join('/')
            if (rel.includes('pass_kernels.') || rel.includes('registrations.gen.')) continue
            out.push(rel)
        }
    }
    return out
}

/// How many macros the sources under `dir` write, and which files write them.
export function macrosUnder(dir) {
    const owners = []
    for (const rel of sourcesUnder(dir, [])) {
        const text = fs.readFileSync(path.join(ROOT, rel), 'utf8')
        MACRO.lastIndex = 0
        if (MACRO.test(text)) owners.push(rel)
    }
    return owners
}

/// The two block tables. Their file names are not derivable: the kernel's table sits where the
/// kernel's install entry can include it, and the std block's beside the module load entry that
/// walks it.
function componentTables(table) {
    return [
        {
            id: 'kernel',
            root: 'src/kernel',
            header: 'src/kernel/include/camel/execute/pass_kernels.kernel.generated.h',
            source: 'src/kernel/execute/pass_kernels.kernel.generated.cpp',
            called: 'camel_install_kernel()',
        },
        {
            id: 'std_module',
            root: 'src/stdlib/std',
            header: 'src/stdlib/std/builtin/modules/pass_kernels.std_module.generated.h',
            source: 'src/stdlib/std/builtin/modules/pass_kernels.std_module.generated.cpp',
            called: "the std module's load entry (GlobalsBuiltinModule::load)",
        },
    ].filter((t) => fs.existsSync(path.join(ROOT, t.root)))
}

/// Every module root's immediate subdirectories, minus the blocks' own directories, whose sources
/// write at least one macro. A module that writes none has no table: an empty table would name a
/// loader that registers nothing, and the point of the table is what the loader does carry.
export function moduleTables(table) {
    const componentDirs = (table.components ?? []).map((c) => c.dirs?.[0]).filter(Boolean)
    const roots = table.modules?.roots ?? []
    const tables = []
    for (const root of roots) {
        const full = path.join(ROOT, root)
        if (!fs.existsSync(full)) continue
        for (const entry of fs.readdirSync(full, { withFileTypes: true })) {
            if (!entry.isDirectory()) continue
            const dir = `${root}/${entry.name}`.replace(/\/+/g, '/')
            if (componentDirs.some((c) => under(dir, c) || under(c, dir))) continue
            const owners = macrosUnder(dir)
            if (owners.length === 0) continue
            // The comment the table carries names the module's entry, so the entry has to be one a
            // source under this directory writes: a table naming `camel_module_create_<dir>()` for a
            // module whose entry is called something else would be the same drifted name the loader
            // reports at load time, only written down where nobody reads it.
            const entrySymbol = `camel_module_create_${entry.name}(`
            const writesEntry = sourcesUnder(dir, []).some((rel) =>
                fs.readFileSync(path.join(ROOT, rel), 'utf8').includes(entrySymbol)
            )
            if (!writesEntry) {
                throw new Error(
                    `[registrations] the module '${dir}' writes pass kernels but no source under it exports ${entrySymbol}...`
                )
            }
            tables.push({
                id: entry.name,
                root: dir,
                header: `${dir}/pass_kernels.${entry.name}.generated.h`,
                source: `${dir}/pass_kernels.${entry.name}.generated.cpp`,
                called: `the ${entry.name} module's load entry (camel_module_create_${entry.name}())`,
            })
        }
    }
    return tables
}

/// Every table the tree carries, in the order they are written.
export function allTables() {
    const table = blockTable()
    return [...componentTables(table), ...moduleTables(table)]
}

/// The directory a table's sources live under, for the "a macro outside every table" check.
export function tableRoots(tables) {
    return tables.map((t) => t.root)
}

/// The graph callers (`CAMEL_GRAPH_CALLER`) the sources under `dir` write, with the file each is
/// written in. A graph caller is one registration kind, and it is not a pass kernel: its facts are
/// collected apart, into the block's `registrations.gen.*` table.
export function graphCallersUnder(dir) {
    const found = []
    for (const rel of sourcesUnder(dir, [])) {
        const text = fs.readFileSync(path.join(ROOT, rel), 'utf8')
        GRAPH_CALLER.lastIndex = 0
        let match
        while ((match = GRAPH_CALLER.exec(text)) !== null) found.push({ name: match[1], file: rel })
    }
    return found
}

/// The executor factories (`CAMEL_EXECUTOR_FACTORY`) the sources under `dir` write, with the
/// protocol each answers and the file it is written in. Not a pass kernel either: they are collected
/// into the unit's `registrations.gen.*` table, so the entry that installs the unit is the one place
/// that registers them and a static link cannot drop one silently.
export function executorFactoriesUnder(dir) {
    const found = []
    for (const rel of sourcesUnder(dir, [])) {
        const text = fs.readFileSync(path.join(ROOT, rel), 'utf8')
        EXECUTOR_FACTORY.lastIndex = 0
        let match
        while ((match = EXECUTOR_FACTORY.exec(text)) !== null)
            found.push({ name: match[1], protocol: match[2], file: rel })
    }
    return found
}

/// One `CAMEL_BUILTIN_MODULE(...)` at the head of a line, without the global flag: the collector
/// reads a file line by line so that it also sees the preprocessor condition the macro sits in.
const BUILTIN_MODULE_LINE = /^[ \t]*CAMEL_BUILTIN_MODULE\(\s*([A-Za-z_]\w*)\s*,\s*"([^"]*)"\s*,/

/// One preprocessor opening, closing or alternate branch.
const CONDITION = /^\s*#\s*(ifdef|ifndef|if|elif|else|endif)\b/

/// The built-in module factories (`CAMEL_BUILTIN_MODULE`) the sources under `dir` write, with the
/// protocol each answers, the file it is written in, and the condition it is written under.
///
/// A factory written under `#ifndef NDEBUG` is a debug build's factory -- the profiler is one -- and
/// the table it is collected into carries the same condition, so which builds register it stays the
/// source's fact rather than a guess made when generating. Any other condition is refused: the
/// generated table is compiled on its own, so a condition it does not carry would either drop a
/// registration that belongs in it or add one that does not.
export function builtinModulesUnder(dir) {
    const found = []
    for (const rel of sourcesUnder(dir, [])) {
        const text = fs.readFileSync(path.join(ROOT, rel), 'utf8')
        const conditions = []
        let lineNumber = 0
        for (const line of text.split('\n')) {
            lineNumber += 1
            if (CONDITION.test(line)) {
                if (/^\s*#\s*endif\b/.test(line)) conditions.pop()
                else if (/^\s*#\s*(else|elif)\b/.test(line)) {
                    // A macro under an alternate branch is under a condition this collector cannot
                    // name, so it is not one it may carry.
                    if (conditions.length > 0) conditions[conditions.length - 1] = 'other'
                } else if (/^\s*#\s*ifndef\s+NDEBUG\b/.test(line)) conditions.push('debug-off')
                else if (/^\s*#\s*ifdef\s+NDEBUG\b/.test(line)) conditions.push('debug-on')
                else conditions.push('other')
                continue
            }
            const match = BUILTIN_MODULE_LINE.exec(line)
            if (!match) continue
            if (conditions.includes('other')) {
                throw new Error(
                    `[registrations] ${rel}:${lineNumber}: a CAMEL_BUILTIN_MODULE is written under a ` +
                        `condition that is not \`#ifndef NDEBUG\` or \`#ifdef NDEBUG\`; the generated ` +
                        `table carries the condition, so it carries those two and no other`
                )
            }
            found.push({
                name: match[1],
                protocol: match[2],
                file: rel,
                guarded: conditions.includes('debug-off')
                    ? 'debug-off'
                    : conditions.includes('debug-on')
                      ? 'debug-on'
                      : null,
            })
        }
    }
    return found
}

/// The units that carry a `registrations.gen.*` table (design 3.6): every block and every module
/// whose sources write a registration kind no pass-kernel table carries -- the graph caller, the
/// executor factory and the built-in module factory today. A block has to have one directory to put
/// the file at its root: `compiler` is two (`src/parse` and `src/compile`), so it carries no table
/// until a block root is written down for it.
export function registrationUnits(table) {
    const units = []
    const componentDirs = (table.components ?? []).map((c) => c.dirs?.[0]).filter(Boolean)
    for (const component of table.components ?? []) {
        const dir = component.dirs?.length === 1 ? component.dirs[0] : null
        if (!dir || !fs.existsSync(path.join(ROOT, dir))) continue
        const unit = registrationUnitOf(dir, component.name, `camel_install_${component.name}()`)
        if (unit) units.push(unit)
    }
    for (const root of table.modules?.roots ?? []) {
        const full = path.join(ROOT, root)
        if (!fs.existsSync(full)) continue
        for (const entry of fs.readdirSync(full, { withFileTypes: true })) {
            if (!entry.isDirectory()) continue
            const dir = `${root}/${entry.name}`.replace(/\/+/g, '/')
            if (componentDirs.some((c) => under(dir, c) || under(c, dir))) continue
            const unit = registrationUnitOf(
                dir,
                entry.name,
                `the ${entry.name} module's load entry (camel_module_create_${entry.name}())`
            )
            if (unit) units.push(unit)
        }
    }
    return units
}

/// One unit's files and the registrations its sources write into them. The table exists when the
/// unit writes at least one kind this file collects: an empty one would name a loader that registers
/// nothing, and the point of the table is what the loader does carry.
function registrationUnitOf(dir, id, called) {
    const graphCallers = graphCallersUnder(dir)
    const executorFactories = executorFactoriesUnder(dir)
    const builtinModules = builtinModulesUnder(dir)
    if (graphCallers.length === 0 && executorFactories.length === 0 && builtinModules.length === 0)
        return null
    return {
        id,
        // The C++ namespace the table is written in. A unit's directory can be named after a
        // keyword -- the `this` module is -- and a namespace cannot: such a unit gets the name its
        // block table would give it, `<id>_module`, and the source that calls the table spells that.
        namespaceId: CPP_KEYWORDS.has(id) ? `${id}_module` : id,
        root: dir,
        header: `${dir}/registrations.gen.h`,
        source: `${dir}/registrations.gen.cpp`,
        called,
        graphCallers,
        executorFactories,
        builtinModules,
    }
}

/// Every file under `src` that writes a registration macro this kind collects outside every unit
/// root: a registration whose unit's entry does not walk it, which is the failure the macro exists
/// to make impossible.
export function registrationsOutsideUnits(units) {
    const roots = units.map((u) => u.root)
    const outside = []
    for (const rel of sourcesUnder('src', [])) {
        const text = fs.readFileSync(path.join(ROOT, rel), 'utf8')
        GRAPH_CALLER.lastIndex = 0
        EXECUTOR_FACTORY.lastIndex = 0
        BUILTIN_MODULE.lastIndex = 0
        if (!GRAPH_CALLER.test(text) && !EXECUTOR_FACTORY.test(text) && !BUILTIN_MODULE.test(text))
            continue
        if (!roots.some((r) => under(rel, r))) outside.push(rel)
    }
    return outside
}

/// Every `registrations.gen.*` unit the tree carries, in the order they are written.
export function allUnits() {
    return registrationUnits(blockTable())
}