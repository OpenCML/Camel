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
            if (
                    rel.includes('pass_kernels.') ||
                    rel.includes('registrations.gen.') ||
                    rel.includes('registrations.kernel.')
                )
                    continue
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

/// The pass-kernel tables of the blocks. Each block declares its own under `tables.passKernels` in
/// `cmake/components.json`: the root its sources live under, the two generated files (their names are
/// not derivable -- a block's table sits where the entry that walks it can include it) and that
/// entry. An install entry walks its own table, so a block's kernels are not filed by a module's load
/// entry. A block that declares none keeps its pass kernels where its sources are written them: the
/// module tables carry them instead.
function componentTables(table) {
    const tables = []
    for (const component of table.components ?? []) {
        const declared = component.tables?.passKernels
        if (!declared) continue
        const root = declared.root ?? component.dirs?.[0]
        if (!root || !fs.existsSync(path.join(ROOT, root))) continue
        tables.push({
            id: declared.id ?? component.name,
            root,
            header: declared.header,
            source: declared.source,
            called: declared.called,
        })
    }
    return tables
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

/// One `CAMEL_PASS_CALL_OPERATOR(name, fn)` at the head of a line: the macro names the operator the
/// unit answers a pass call with, so the name is the whole of the fact.
export const PASS_CALL_OPERATOR = /^[ \t]*CAMEL_PASS_CALL_OPERATOR\(\s*([A-Za-z_]\w*)\s*,/gm

/// One `CAMEL_FACT_KIND(namespace, name, ...)` at the head of a line: the macro names the namespace
/// whose code owns the kind (the generated table declares and calls `<namespace>::<name>()`) and the
/// accessor the unit's own code calls; the registration expression after them is the kind itself.
export const FACT_KIND = /^[ \t]*CAMEL_FACT_KIND\(\s*([A-Za-z_]\w*(?:::\w+)*)\s*,\s*([A-Za-z_]\w*)\s*,/gm

/// The pass call operators (`CAMEL_PASS_CALL_OPERATOR`) the sources under `dir` write, with the
/// file each is written in. The slot holds one operator, so a unit writes the macro at most once.
export function passCallOperatorsUnder(dir) {
    const found = []
    for (const rel of sourcesUnder(dir, [])) {
        const text = fs.readFileSync(path.join(ROOT, rel), 'utf8')
        PASS_CALL_OPERATOR.lastIndex = 0
        let match
        while ((match = PASS_CALL_OPERATOR.exec(text)) !== null)
            found.push({ name: match[1], file: rel })
    }
    return found
}

/// The kinds of fact (`CAMEL_FACT_KIND`) the sources under `dir` write, with the namespace and the
/// accessor each names and the file it is written in.
export function factKindsUnder(dir) {
    const found = []
    for (const rel of sourcesUnder(dir, [])) {
        const text = fs.readFileSync(path.join(ROOT, rel), 'utf8')
        FACT_KIND.lastIndex = 0
        let match
        while ((match = FACT_KIND.exec(text)) !== null)
            found.push({ namespace: match[1], name: match[2], file: rel })
    }
    return found
}

/// One `CAMEL_BUILTIN_MODULE(...)` at the head of a line, without the global flag: the collector
/// reads a file line by line so that it also sees the preprocessor condition the macro sits in.
const BUILTIN_MODULE_LINE = /^[ \t]*CAMEL_BUILTIN_MODULE\(\s*([A-Za-z_]\w*)\s*,\s*"([^"]*)"\s*,/

/// One preprocessor opening, closing or alternate branch.
const CONDITION = /^\s*#\s*(ifdef|ifndef|if|elif|else|endif)\b/

/// The preprocessor guard in effect on each line of `text`, read from its `#if`/`#ifdef` lines:
/// `debug-off` for `#ifndef NDEBUG`, `debug-on` for `#ifdef NDEBUG`, `other` for a condition this
/// reader cannot carry, and nothing outside one. An alternate branch (`#else`, `#elif`) is `other`:
/// the registration under it is in neither the guard's build nor the one it excludes. A line that
/// closes a guard has it removed before its own state is recorded.
export function guardsByLine(text) {
    const guards = []
    const open = []
    for (const line of text.split('\n')) {
        if (CONDITION.test(line)) {
            if (/^\s*#\s*endif\b/.test(line)) open.pop()
            else if (/^\s*#\s*(else|elif)\b/.test(line)) {
                if (open.length > 0) open[open.length - 1] = 'other'
            } else if (/^\s*#\s*ifndef\s+NDEBUG\b/.test(line)) open.push('debug-off')
            else if (/^\s*#\s*ifdef\s+NDEBUG\b/.test(line)) open.push('debug-on')
            else open.push('other')
        }
        guards.push([...open])
    }
    return guards
}

/// The guard a registration's table carries, from the guards in effect where it is written:
/// `debug-off` or `debug-on`; `null` outside any guard; `other` for a condition a table cannot carry.
export function guardOf(conditions) {
    if (conditions.includes('other')) return 'other'
    if (conditions.includes('debug-off')) return 'debug-off'
    if (conditions.includes('debug-on')) return 'debug-on'
    return null
}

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
        const guards = guardsByLine(text)
        const lines = text.split('\n')
        for (let index = 0; index < lines.length; index += 1) {
            const line = lines[index]
            if (CONDITION.test(line)) continue
            const match = BUILTIN_MODULE_LINE.exec(line)
            if (!match) continue
            const guard = guardOf(guards[index])
            if (guard === 'other') {
                throw new Error(
                    `[registrations] ${rel}:${index + 1}: a CAMEL_BUILTIN_MODULE is written under a ` +
                        `condition that is not \`#ifndef NDEBUG\` or \`#ifdef NDEBUG\`; the generated ` +
                        `table carries the condition, so it carries those two and no other`
                )
            }
            found.push({ name: match[1], protocol: match[2], file: rel, guarded: guard })
        }
    }
    return found
}

/// The units that carry a `registrations.gen.*` table (design 3.6): every block and every module
/// whose sources write a registration kind no pass-kernel table carries -- the graph caller, the
/// executor factory and the built-in module factory today. A block has to have one directory to put
/// the file at its root: `compiler` is two (`src/parse` and `src/compile`), so it carries no table
/// until a block root is written down for it.
///
/// A block whose table is not at its root says so under `tables.registrations` in
/// `cmake/components.json` -- the header it is included as, the source when it has one, and the entry
/// that walks it. A block that declares nothing keeps the module convention (`registrations.gen.*` at
/// its root), which is what `std` does.
export function registrationUnits(table) {
    const units = []
    const componentDirs = (table.components ?? []).map((c) => c.dirs?.[0]).filter(Boolean)
    for (const component of table.components ?? []) {
        const dir = component.dirs?.length === 1 ? component.dirs[0] : null
        if (!dir || !fs.existsSync(path.join(ROOT, dir))) continue
        const declared = component.tables?.registrations ?? null
        const entries  = declared === null ? [null] : Array.isArray(declared) ? declared : [declared]
        for (const entry of entries) {
            const unit = registrationUnitOf(
                dir,
                component.name,
                entry?.called ?? `camel_install_${component.name}()`,
                entry,
                entry?.kinds ?? null
            )
            if (unit) units.push(unit)
        }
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
///
/// `paths` says where a block's table sits when the block's own root is not an include root: the
/// kernel's table is included as `camel/...` from the block's install entry, so it sits under the
/// block's include tree with the same name the other kernel generated table carries rather than at
/// the block root as `registrations.gen.*`. A module's root is an include root, so a module's table
/// keeps the conventional name.
function registrationUnitOf(dir, id, called, paths = null, kinds = null) {
    // A block whose registration table is several -- the kernel's entries each walk their own --
    // names under `kinds` the macro kinds its table carries, and the other kinds stay out of it.
    const wanted = kinds ? new Set(kinds) : null
    const takes = (kind) => wanted === null || wanted.has(kind)
    const graphCallers = takes('graphCaller') ? graphCallersUnder(dir) : []
    const executorFactories = takes('executorFactory') ? executorFactoriesUnder(dir) : []
    const builtinModules = takes('builtinModule') ? builtinModulesUnder(dir) : []
    const passCallOperators = takes('passCallOperator') ? passCallOperatorsUnder(dir) : []
    const factKinds = takes('factKind') ? factKindsUnder(dir) : []
    if (
        graphCallers.length === 0 &&
        executorFactories.length === 0 &&
        builtinModules.length === 0 &&
        passCallOperators.length === 0 &&
        factKinds.length === 0
    )
        return null
    return {
        id,
        // The C++ namespace the table is written in. A unit's directory can be named after a
        // keyword -- the `this` module is -- and a namespace cannot: such a unit gets the name its
        // block table would give it, `<id>_module`, and the source that calls the table spells that.
        namespaceId: CPP_KEYWORDS.has(id) ? `${id}_module` : id,
        root: dir,
        header: paths?.header ?? `${dir}/registrations.gen.h`,
        // `null` is a block whose table is one header: the install entry is its only includer, and an
        // inline definition needs no translation unit of its own.
        source: paths && 'source' in paths ? paths.source : `${dir}/registrations.gen.cpp`,
        called,
        graphCallers,
        executorFactories,
        builtinModules,
        passCallOperators,
        factKinds,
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
        PASS_CALL_OPERATOR.lastIndex = 0
        FACT_KIND.lastIndex = 0
        if (
            !GRAPH_CALLER.test(text) &&
            !EXECUTOR_FACTORY.test(text) &&
            !BUILTIN_MODULE.test(text) &&
            !PASS_CALL_OPERATOR.test(text) &&
            !FACT_KIND.test(text)
        )
            continue
        if (!roots.some((r) => under(rel, r))) outside.push(rel)
    }
    return outside
}

/// Every `registrations.gen.*` unit the tree carries, in the order they are written.
export function allUnits() {
    return registrationUnits(blockTable())
}