// Copyright (c) the OpenCML Organization
// SPDX-License-Identifier: MIT

// The C++ source roots of the repository, named once.
//
// Every script that scans the sources reads its roots from here and may filter by part. Before
// this module each of them typed its own list of `src/...` directories; when a directory moved
// (test passes left `src/stdlib/test/`, `tools/` moved under `src/`) the scripts that were not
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
    { dir: 'src/stdlib/test', part: 'test-passes' },
    { dir: 'src/stdlib/std/selftest', part: 'test-passes' },
    { dir: 'test/passes', part: 'test-passes', optional: true },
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
