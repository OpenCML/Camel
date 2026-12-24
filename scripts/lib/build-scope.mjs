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
 *
 * Every reading says whether it is complete. A script the walk cannot read, and the list of generated
 * files when it is missing, leave the reading open: the files it would have named are unknown, and
 * unknown is not "none". The caller is given those in `unreadable`, and it answers "a build is needed"
 * and says why -- a scope that quietly came out empty would skip the compile it was asked about, and
 * skipping is the answer that looks like a pass.
 */

import fs from 'node:fs'
import path from 'node:path'

import { isBuildInput } from '../common.js'

/** The scripts a build runs: the npm entry points a build or a plan run goes through. */
export const BUILD_SCRIPT_ENTRIES = ['scripts/build.js', 'scripts/collect-out.js', 'scripts/diagnostics-catalog.mjs']

/**
 * The imports a build's own way of running a script never reaches: the build runs the diagnostics
 * catalog with `--check`, and the catalog loads the plan runner only in the modes that write or
 * verify its page. Without this the walk takes the runner and all it loads for build scripts, and
 * every change to a test tool asks for a compile. `build-scope.test.mjs` runs the build's command
 * and fails if it loads one of these.
 */
export const NOT_LOADED_BY_BUILD = { 'scripts/diagnostics-catalog.mjs': ['test/tools/run-tests.mjs'] }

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
 * The entry points together with every file they reach through a relative specifier, and the files
 * the walk could not read.
 *
 * A file that cannot be read stops the walk there rather than failing: what it loads is unknown, and
 * a set that leaves those files out says a build does not read them. The entry stays in the set (a
 * build would run it) and the gap is reported to the caller, which reads an open scope as "build".
 */
export function scriptClosure(root, entries, notLoaded = {}) {
    const seen = new Set()
    const unreadable = []
    const queue = [...entries]
    while (queue.length) {
        const file = queue.pop()
        if (seen.has(file)) continue
        seen.add(file)
        const full = path.join(root, file)
        let text
        try {
            text = fs.readFileSync(full, 'utf8')
        } catch (error) {
            unreadable.push({ file, reason: error.code || 'unreadable' })
            continue
        }
        for (const spec of specifiers(text)) {
            const resolved = resolveRelative(root, file, spec)
            if (resolved && !seen.has(resolved) && !(notLoaded[file] ?? []).includes(resolved)) queue.push(resolved)
        }
    }
    return { files: seen, unreadable }
}

const buildSets = new Map()

/** The paths a build reads or runs, as one set, and the entries the reading could not follow. */
export function buildSensitivePaths(root) {
    const key = path.resolve(root)
    const cached = buildSets.get(key)
    if (cached) return cached
    const closure = scriptClosure(root, BUILD_SCRIPT_ENTRIES, NOT_LOADED_BY_BUILD)
    const files = new Set(BUILD_SCRIPT_ENTRIES)
    for (const one of closure.files) files.add(one)
    files.add('package.json')
    const reading = { files, unreadable: closure.unreadable }
    buildSets.set(key, reading)
    return reading
}

/**
 * The changed files a build would see, each with the set it was found in: 'build-input' (a root or a
 * root file the stamp hashes), 'build-script' (an entry point or a file one of them loads),
 * 'package.json', or 'scope-unreadable' when the scope itself could not be read.
 *
 * Empty hits means no build could tell the difference -- the seat may skip the compile. That answer
 * is only given when the scope was read in full: with a file unread, every changed file is a hit and
 * `unreadable` names what was missed.
 */
export function buildTouch(files, root) {
    const reading = buildSensitivePaths(root)
    if (reading.unreadable.length > 0) {
        return { hits: files.map((file) => ({ file, set: 'scope-unreadable' })), unreadable: reading.unreadable }
    }
    const hits = []
    for (const file of files) {
        if (isBuildInput(file)) hits.push({ file, set: 'build-input' })
        else if (file === 'package.json') hits.push({ file, set: 'package.json' })
        else if (reading.files.has(file)) hits.push({ file, set: 'build-script' })
    }
    return { hits, unreadable: [] }
}

const generatorSets = new Map()

/** The scripts that write the generated files, and the list the reading could not be made from. */
export function generatorPaths(root) {
    const key = path.resolve(root)
    const cached = generatorSets.get(key)
    if (cached) return cached
    const set = new Set([GENERATED_LIST])
    const unreadable = []
    let list = []
    try {
        list = JSON.parse(fs.readFileSync(path.join(root, GENERATED_LIST), 'utf8')).generated ?? []
    } catch (error) {
        // The list is the reading: without it the scripts that write the generated files are unknown,
        // not absent, so the step cannot be skipped on this answer.
        unreadable.push({ file: GENERATED_LIST, reason: error.code || 'unreadable' })
        list = []
    }
    const scripts = new Set()
    const inputs = []
    for (const one of list) {
        // `inputs` is the entry's own statement of the data it is generated from: a changed path that
        // matches one of its globs can make the file stale though no generator script changed.
        if (typeof one.file === 'string' && Array.isArray(one.inputs)) {
            for (const glob of one.inputs) if (typeof glob === 'string') inputs.push({ entry: one.file, host: one.host === true, glob, pattern: globPattern(glob) })
        }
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
        for (const loaded of scriptClosure(root, [one]).files) set.add(loaded)
    }
    const reading = { files: set, inputs, unreadable }
    generatorSets.set(key, reading)
    return reading
}

/** A glob over repository-relative paths as a RegExp: `**` crosses directories, `*` and `?` stay inside one. */
export function globPattern(glob) {
    let out = ''
    for (let i = 0; i < glob.length; i++) {
        const c = glob[i]
        if (c === '*' && glob[i + 1] === '*') {
            i += 1
            if (glob[i + 1] === '/') {
                i += 1
                out += '(?:.*/)?'
            } else out += '.*'
        } else if (c === '*') out += '[^/]*'
        else if (c === '?') out += '[^/]'
        else out += c.replace(/[.+^$|(){}[\]\\]/g, '\\$&')
    }
    return new RegExp(`^${out}$`)
}

/**
 * The changed files that are a generator, something a generator loads, or a path an entry names in
 * its `inputs`. Empty means the generated files cannot have gone stale for a reason this batch
 * brought -- the step may be skipped. `inputHits` names, for each changed file an entry's `inputs`
 * matched, the entry it can make stale. A list that could not be read returns every changed file,
 * with `unreadable` naming the list.
 */
export function generatorTouch(files, root) {
    const reading = generatorPaths(root)
    if (reading.unreadable.length > 0) return { files: [...files], inputHits: [], unreadable: reading.unreadable }
    const inputHits = []
    for (const file of files) {
        for (const one of reading.inputs) if (one.pattern.test(file)) inputHits.push({ file, entry: one.entry, host: one.host, glob: one.glob })
    }
    const hit = new Set(inputHits.map((one) => one.file))
    return { files: files.filter((file) => reading.files.has(file) || hit.has(file)), inputHits, unreadable: [] }
}