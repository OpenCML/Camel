// Copyright (c) the OpenCML Organization
// SPDX-License-Identifier: MIT

/**
 * Which changed paths a build could see, as two readings over the changed files: the build's inputs
 * and the scripts a build runs. A build reads the paths its stamp hashes (`BUILD_INFO_ROOTS` and
 * `BUILD_INFO_ROOT_FILES` in `common.js`) and it runs the entry points under `scripts/` with whatever
 * they load -- so a batch that touches neither is a batch whose tree a build would compile to the
 * same result, and the merge seat can skip the build without asking the host for a compile nobody
 * needs.
 *
 * The scripts a build runs are read statically: from each entry point, every relative `import`,
 * `import()` and `require()` is followed, transitively, inside this tree. Only relative specifiers
 * are followed -- a package is not this tree and cannot be changed by a batch -- and a specifier that
 * resolves to no file in the tree is not followed either. `package.json` belongs to the set as well:
 * a script could be swapped for a package entry point there.
 *
 * The generated-file step is asked the same question from the other side: which scripts write the
 * files `scripts/generated-files.json` lists. A batch that touched none of them, and none of the
 * scripts they load, changed no generator, so the step's answer cannot have moved and it is skipped.
 */

import fs from 'node:fs'
import path from 'node:path'

import { BUILD_INFO_ROOT_FILES, BUILD_INFO_ROOTS } from '../common.js'

/** The scripts a build runs: the npm entry points a build or a plan run goes through. */
export const BUILD_SCRIPT_ENTRIES = ['scripts/build.js', 'scripts/collect-out.js', 'scripts/diagnostics-catalog.mjs']

/** The list that says which files are generated, and which command generates each. */
export const GENERATED_LIST = 'scripts/generated-files.json'

const RELATIVE = [
    /\bfrom\s*['"](\.[^'"]*)['"]/g,
    /\bimport\s*\(\s*['"](\.[^'"]*)['"]/g,
    /\brequire\s*\(\s*['"](\.[^'"]*)['"]/g,
]

const CANDIDATES = ['', '.js', '.mjs', '.cjs', '.json']

/** Every relative specifier a script names, as written. */
function specifiers(text) {
    const found = []
    for (const pattern of RELATIVE) {
        pattern.lastIndex = 0
        for (let one = pattern.exec(text); one; one = pattern.exec(text)) found.push(one[1])
    }
    return found
}

/** The file a relative specifier names in this tree, or '' when it names none. */
function resolveRelative(root, fromFile, spec) {
    const base = path.resolve(root, path.dirname(fromFile), spec)
    for (const extension of CANDIDATES) {
        const candidate = base + extension
        if (fs.existsSync(candidate) && fs.statSync(candidate).isFile()) return path.relative(root, candidate).split(path.sep).join('/')
    }
    for (const index of ['index.js', 'index.mjs', 'index.cjs']) {
        const candidate = path.join(base, index)
        if (fs.existsSync(candidate) && fs.statSync(candidate).isFile()) return path.relative(root, candidate).split(path.sep).join('/')
    }
    return ''
}

/**
 * The entry points together with every file they reach through a relative specifier. A file that
 * cannot be read stops the walk there rather than failing: the set is used to decide whether to skip
 * a build, and an unreadable script is a reason to say yes (a build would run it) -- the caller's
 * reading keeps the entry point itself, which is enough to send the batch to a build.
 */
export function scriptClosure(root, entries) {
    const seen = new Set()
    const queue = [...entries]
    while (queue.length) {
        const file = queue.pop()
        if (seen.has(file)) continue
        seen.add(file)
        const full = path.join(root, file)
        let text = ''
        try {
            text = fs.readFileSync(full, 'utf8')
        } catch {
            continue
        }
        for (const spec of specifiers(text)) {
            const resolved = resolveRelative(root, file, spec)
            if (resolved && !seen.has(resolved)) queue.push(resolved)
        }
    }
    return seen
}

const buildSets = new Map()

/** The paths a build reads or runs, as one set: what the stamp hashes, the scripts it runs, package.json. */
export function buildSensitivePaths(root) {
    const key = path.resolve(root)
    const cached = buildSets.get(key)
    if (cached) return cached
    const set = new Set(BUILD_SCRIPT_ENTRIES)
    for (const one of scriptClosure(root, BUILD_SCRIPT_ENTRIES)) set.add(one)
    set.add('package.json')
    buildSets.set(key, set)
    return set
}

/**
 * The changed files a build would see, each with the set it was found in: 'build-input' (a root or a
 * root file the stamp hashes), 'build-script' (an entry point or a file one of them loads), or
 * 'package.json'. Empty means no build could tell the difference -- the seat may skip the compile.
 */
export function buildTouch(files, root) {
    const sensitive = buildSensitivePaths(root)
    const hits = []
    for (const file of files) {
        if (BUILD_INFO_ROOT_FILES.includes(file)) hits.push({ file, set: 'build-input' })
        else if (BUILD_INFO_ROOTS.includes(file.split('/')[0])) hits.push({ file, set: 'build-input' })
        else if (file === 'package.json') hits.push({ file, set: 'package.json' })
        else if (sensitive.has(file)) hits.push({ file, set: 'build-script' })
    }
    return hits
}

const generatorSets = new Map()

/** The scripts that write the generated files: each entry's own commands, and what those load. */
export function generatorPaths(root) {
    const key = path.resolve(root)
    const cached = generatorSets.get(key)
    if (cached) return cached
    const set = new Set([GENERATED_LIST])
    let list = []
    try {
        list = JSON.parse(fs.readFileSync(path.join(root, GENERATED_LIST), 'utf8')).generated ?? []
    } catch {
        list = []
    }
    const scripts = new Set()
    for (const one of list) {
        // A file on the list that the batch itself changed is checked here too: a lane is not supposed
        // to write one, and if it did the step is what puts it back.
        if (typeof one.file === 'string') set.add(one.file)
        for (const command of [one.regenerate, one.check]) {
            if (typeof command !== 'string') continue
            for (const found of command.matchAll(/scripts\/[A-Za-z0-9_.\/-]+\.(?:mjs|js|cjs)/g)) scripts.add(found[0])
        }
    }
    for (const one of scripts) {
        set.add(one)
        for (const loaded of scriptClosure(root, [one])) set.add(loaded)
    }
    generatorSets.set(key, set)
    return set
}

/**
 * The changed files that are a generator or something a generator loads. Empty means the generated
 * files cannot have gone stale for a reason this batch brought -- the step may be skipped.
 */
export function generatorTouch(files, root) {
    const sensitive = generatorPaths(root)
    return files.filter((file) => sensitive.has(file))
}