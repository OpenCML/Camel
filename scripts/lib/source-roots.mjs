// Copyright (c) the OpenCML Organization
// SPDX-License-Identifier: MIT

// The C++ source roots of the repository, named once.
//
// Every script that scans the sources reads its roots from here and may filter by part. Before
// this module each of them typed its own list of `src/...` directories; when a directory moved
// (test passes left `src/stdlib/test/` for `test/passes/`, `tools/` moved under `src/`) the scripts that were not
// edited scanned fewer files and still reported green -- `check-std-includes` missed 111 files that
// way. A root that is missing or a source directory no root owns is now a failure of the check
// below, which `node scripts/lib/source-roots.mjs` runs (plan `tools.portability`).
//
// The list is typed, not derived: `cmake/layout-blocks.cmake` names include roots per CMake block
// (`kernel_utils`, `kernel_core`, ...), a finer cut than a scan needs, and it has no entry for the
// tools or the test passes. The ownership rule below is what keeps this list honest instead.
//
// A directory belongs to the root with the deepest prefix of its path, so a root may sit inside
// another one (`src/stdlib/std` inside `src/stdlib`). Asking for the parts a script reads gives
// back the shortest list of directories that covers them -- `scanDirs(['backends', 'libraries'])`
// is `src/stdlib`, not two overlapping walks. `libraries` owns what is left of `src/stdlib` after
// the roots nested in it, so a script that must exclude backends filters files with `partOf`.

import fs from 'node:fs'
import path from 'node:path'
import { fileURLToPath } from 'node:url'

// The component table is the one statement of what the C++ tree is made of. `part` above keeps the
// old, coarser labels the size reports read; `layout` below reads the table for the units the
// boundary checks read: the three components, every module built by `add_camel_module`, and every
// consumer host. A directory belongs to the unit with the deepest directory that contains it.
const LAYOUTS = new Map()

/** Read `cmake/components.json` from a tree (not necessarily this checkout). */
export function componentTable(repo = REPO_ROOT) {
    return JSON.parse(fs.readFileSync(path.join(repo, 'cmake', 'components.json'), 'utf8'))
}

const MODULE_FLAGS = new Set([
    'NAME',
    'SOURCES',
    'EXTRA_LIBS',
    'LINK_MODULES',
    'EXTRA_INCLUDES',
    'EXTRA_DEFINITIONS',
    'USE_PYTHON',
    'TEST_ONLY',
    'COMPILER',
])

const VARIABLE = /^\$\{(\w+)\}$/

/**
 * The values each list variable of a CMakeLists.txt can hold: `set(VAR ...)` and `list(APPEND VAR ...)`
 * add their items, and an append inside `foreach(X IN ITEMS a b c)` that names `${X}` adds every item
 * the loop walks. A condition around an append is not evaluated: the list is every value the variable
 * can take, which is what a check of the links a module may have needs, since a source that uses a
 * conditional link is compiled under the same condition.
 */
export function cmakeListValues(text) {
    const lists = new Map()
    const loops = []
    const expand = (item) => {
        const variable = VARIABLE.exec(item)?.[1]
        if (variable === undefined) return [item]
        const loop = loops.find((one) => one.variable === variable)
        if (loop) return loop.items
        return lists.get(variable) ?? [item]
    }
    const add = (name, items) => {
        const values = lists.get(name) ?? []
        for (const value of items.flatMap(expand)) if (!values.includes(value)) values.push(value)
        lists.set(name, values)
    }
    for (const match of text.matchAll(/\b(set|list|foreach|endforeach)\s*\(([^)]*)\)/gi)) {
        const verb = match[1].toLowerCase()
        const args = match[2]
            .split(/\s+/)
            .filter(Boolean)
            .map((arg) => arg.replace(/^"|"$/g, ''))
            .filter(Boolean)
        if (verb === 'foreach') {
            const at = args.indexOf('ITEMS')
            loops.unshift({ variable: args[0], items: (at >= 0 ? args.slice(at + 1) : args.slice(1)).flatMap(expand) })
        } else if (verb === 'endforeach') loops.shift()
        else if (verb === 'set' && args.length > 0) add(args[0], args.slice(1).filter((arg) => arg !== 'PARENT_SCOPE'))
        else if (verb === 'list' && args[0]?.toUpperCase() === 'APPEND' && args.length > 1) add(args[1], args.slice(2))
    }
    return lists
}

/**
 * The NAME, LINK_MODULES and flags of an `add_camel_module(...)` call, or null when there is none. A
 * `${VAR}` among its arguments is the list `cmakeListValues` reads for VAR above the call; a variable
 * the file does not fill is left as written, so a check names it instead of reading nothing.
 */
export function moduleDeclaration(text) {
    const source = text.replace(/#[^\n]*/g, '')
    const match = /add_camel_module\s*\(([\s\S]*?)\)/i.exec(source)
    if (!match) return null
    const lists = cmakeListValues(source.slice(0, match.index))
    const body = match[1]
    const tokens = body
        .split(/\s+/)
        .filter(Boolean)
        .flatMap((token) => {
            const variable = VARIABLE.exec(token)?.[1]
            return variable !== undefined && lists.has(variable) ? lists.get(variable) : [token]
        })
    let current = null
    let name = null
    const linkModules = []
    const flags = new Set()
    for (const token of tokens) {
        if (MODULE_FLAGS.has(token)) {
            current = token
            if (token === 'TEST_ONLY' || token === 'COMPILER' || token === 'USE_PYTHON') flags.add(token)
            continue
        }
        if (current === 'NAME' && name === null) name = token
        else if (current === 'LINK_MODULES') linkModules.push(token)
    }
    return name === null ? null : { name, linkModules, flags }
}

function moduleRoots(table) {
    return (table.modules?.roots ?? []).map((root) => String(root).replace(/\\/g, '/').replace(/\/+$/, ''))
}

function moduleIsTest(dir, table) {
    const tests = (table.modules?.test ?? []).map((root) => String(root).replace(/\\/g, '/').replace(/\/+$/, ''))
    return tests.some((root) => dir === root || dir.startsWith(`${root}/`))
}

function discoverModules(table, repo) {
    const modules = []
    const seen = new Set()
    const walk = (dir) => {
        const full = path.join(repo, dir)
        let entries
        try {
            entries = fs.readdirSync(full, { withFileTypes: true })
        } catch {
            return
        }
        const cmake = entries.find((entry) => entry.isFile() && entry.name === 'CMakeLists.txt')
        if (cmake) {
            const declared = moduleDeclaration(fs.readFileSync(path.join(full, cmake.name), 'utf8'))
            if (declared !== null) {
                if (seen.has(declared.name)) throw new Error(`source-roots: module '${declared.name}' is declared twice`)
                seen.add(declared.name)
                modules.push({
                    kind: 'module',
                    name: declared.name,
                    dirs: [dir],
                    linkModules: declared.linkModules,
                    test: moduleIsTest(dir, table) || declared.flags.has('TEST_ONLY'),
                    compiler: declared.flags.has('COMPILER'),
                })
                return
            }
        }
        for (const entry of entries) {
            if (!entry.isDirectory() || SKIP_DIRS.has(entry.name)) continue
            walk(`${dir}/${entry.name}`)
        }
    }
    for (const root of moduleRoots(table)) walk(root)
    return modules
}

/**
 * The table and the units read out of it, cached per tree. Each unit carries `kind`
 * (`component`, `module`, `consumer`), `name`, `dirs` and, for a component, its `deps` and
 * `public`; a module carries its `linkModules` and test flag; a consumer its `uses`.
 */
export function layoutOf(repo = REPO_ROOT) {
    const key = path.resolve(repo)
    if (LAYOUTS.has(key)) return LAYOUTS.get(key)
    const table = componentTable(key)
    if (table.format !== 1) throw new Error(`source-roots: components table format ${table.format} is not 1`)
    const components = (table.components ?? []).map((component) => ({
        kind: 'component',
        name: component.name,
        dirs: component.dirs ?? [],
        deps: component.deps ?? [],
        public: component.public ?? [],
        layers: component.layers ?? [],
    }))
    const modules = discoverModules(table, key)
    const consumers = (table.consumers ?? []).map((consumer) => ({
        kind: 'consumer',
        name: consumer.name,
        dirs: consumer.dirs ?? [],
        uses: consumer.uses ?? [],
    }))
    const units = [...components, ...modules, ...consumers]
    const normalize = (relative) => String(relative).replace(/\\/g, '/').replace(/^\.\//, '')

    const unitOf = (relative) => {
        const normal = normalize(relative)
        let best = null
        for (const unit of units) {
            for (const dir of unit.dirs) {
                if (normal === dir || normal.startsWith(`${dir}/`)) {
                    if (best === null || dir.length > best.dir.length) best = { unit, dir }
                }
            }
        }
        return best === null ? null : best.unit
    }

    const kernel = components.find((component) => component.name === 'kernel')
    const kernelLayerOf = (relative) => {
        if (kernel === undefined || !kernel.layers.length) return null
        const normal = normalize(relative)
        let best = null
        kernel.layers.forEach((layer, index) => {
            for (const dir of layer.dirs ?? []) {
                if (normal === dir || normal.startsWith(`${dir}/`)) {
                    if (best === null || dir.length > best.dir.length) best = { index, name: layer.name, dir }
                }
            }
        })
        return best === null ? null : { index: best.index, name: best.name }
    }

    const layout = { table, components, modules, consumers, units, unitOf, kernelLayerOf }
    LAYOUTS.set(key, layout)
    return layout
}

/** A tree-relative path inside one of the roots, with a trailing slash ignored. */
export function underRoot(relative, root) {
    const normal = String(relative).replace(/\\/g, '/')
    const base = String(root).replace(/\\/g, '/').replace(/\/+$/, '')
    return normal === base || normal.startsWith(`${base}/`)
}

const HERE = path.dirname(fileURLToPath(import.meta.url))
export const REPO_ROOT = path.resolve(HERE, '..', '..')

export const PARTS = ['kernel', 'parse', 'compile', 'backends', 'libraries', 'test-passes', 'tools', 'bindings']

/** `optional`: the directory is not in every tree (it has not been created yet), and is skipped when absent. */
export const SOURCE_ROOTS = [
    { dir: 'src/kernel', part: 'kernel' },
    { dir: 'src/parse', part: 'parse' },
    { dir: 'src/compile', part: 'compile' },
    { dir: 'src/stdlib', part: 'libraries' },
    { dir: 'src/stdlib/std', part: 'backends' },
    { dir: 'src/stdlib/std/selftest', part: 'test-passes' },
    { dir: 'test/passes', part: 'test-passes' },
    { dir: 'src/tools', part: 'tools' },
    { dir: 'src/bindings', part: 'bindings' },
]

/** The parts the engine and the libraries are made of: what a run links, tools and bindings aside. */
export const ENGINE_PARTS = ['kernel', 'parse', 'compile', 'backends', 'libraries', 'test-passes']

const isSource = (name) => /\.(h|hpp|hh|cpp|cc|c)$/.test(name)
const SKIP_DIRS = new Set(['node_modules', 'build', 'out', 'third_party', 'sdks', '.git'])

function present(root, repo) {
    return !root.optional || fs.existsSync(path.join(repo, root.dir))
}

/** The roots of these parts (all parts when none is named) that this tree has. */
export function rootsOf(parts = PARTS, repo = REPO_ROOT) {
    for (const part of parts) {
        if (!PARTS.includes(part)) throw new Error(`source-roots: no part named '${part}' (parts: ${PARTS.join(', ')})`)
    }
    return SOURCE_ROOTS.filter((root) => parts.includes(root.part) && present(root, repo))
}

/**
 * The directories to walk for these parts: the roots, minus the ones that lie inside another
 * returned root. Repo-relative with forward slashes, in the order of `SOURCE_ROOTS`.
 */
export function scanDirs(parts = PARTS, repo = REPO_ROOT) {
    return withoutNested(rootsOf(parts, repo).map((root) => root.dir))
}

/** The directories of a list that do not lie inside another one of it (a list holding `test` and `test/passes` walks it once). */
export function withoutNested(dirs) {
    return dirs.filter((dir) => !dirs.some((other) => other !== dir && dir.startsWith(`${other}/`)))
}

/** The part a repo-relative path belongs to (deepest root), or null when no root owns it. */
export function partOf(relative, repo = REPO_ROOT) {
    const normal = relative.split(path.sep).join('/')
    let best = null
    for (const root of SOURCE_ROOTS) {
        if (!present(root, repo)) continue
        if (normal === root.dir || normal.startsWith(`${root.dir}/`)) {
            if (best === null || root.dir.length > best.dir.length) best = root
        }
    }
    return best === null ? null : best.part
}

/** Every directory under `base` that holds a C++ file, repo-relative. */
function sourceDirs(base, repo) {
    const found = []
    const walk = (dir) => {
        let entries
        try {
            entries = fs.readdirSync(path.join(repo, dir), { withFileTypes: true })
        } catch {
            return
        }
        if (entries.some((entry) => entry.isFile() && isSource(entry.name))) found.push(dir)
        for (const entry of entries) {
            if (entry.isDirectory() && !SKIP_DIRS.has(entry.name)) walk(`${dir}/${entry.name}`)
        }
    }
    walk(base)
    return found
}

/**
 * The self-check. Returns the list of problems (empty when the list is sound):
 *   - a non-optional root that is not in the tree (a directory moved and the list did not follow);
 *   - a directory under `src/` or `test/passes/` that holds C++ files and that no root owns;
 *   - a root whose part is not one of `PARTS`, or two roots naming the same directory.
 */
export function checkSourceRoots(repo = REPO_ROOT) {
    const problems = []
    const seen = new Set()
    for (const root of SOURCE_ROOTS) {
        if (!PARTS.includes(root.part)) problems.push(`root ${root.dir}: unknown part '${root.part}'`)
        if (seen.has(root.dir)) problems.push(`root ${root.dir}: listed twice`)
        seen.add(root.dir)
        if (!root.optional && !fs.existsSync(path.join(repo, root.dir))) {
            problems.push(`root ${root.dir} (${root.part}) is not in the tree: a directory moved and this list did not follow`)
        }
    }
    for (const base of ['src', 'test/passes']) {
        if (!fs.existsSync(path.join(repo, base))) continue
        for (const dir of sourceDirs(base, repo)) {
            if (partOf(dir, repo) === null) problems.push(`${dir} holds C++ files and no source root owns it`)
        }
    }
    return problems
}

if (process.argv[1] && path.resolve(process.argv[1]) === fileURLToPath(import.meta.url)) {
    const problems = checkSourceRoots()
    if (problems.length > 0) {
        for (const problem of problems) console.error(`source-roots: ${problem}`)
        console.error(`source-roots: ${problems.length} problem(s) in the list of source roots`)
        process.exitCode = 1
    } else {
        const owned = ['src', 'test/passes'].flatMap((base) => (fs.existsSync(path.join(REPO_ROOT, base)) ? sourceDirs(base, REPO_ROOT) : []))
        console.log(`source-roots: ${SOURCE_ROOTS.length} root(s) in ${PARTS.length} part(s); every one of the ${owned.length} directories holding C++ files under src/ and test/passes/ is owned by exactly one`)
    }
}
