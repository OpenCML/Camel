// Copyright (c) the OpenCML Organization
// SPDX-License-Identifier: MIT

/**
 * The `test/cases` sources the build's own CMake source lists compile.
 *
 * Most of `test/` is read by the plan runner and is not a build input: a change there does not move
 * the install stamp. Some test cases are different: the native check executables are compiled from
 * sources under `test/cases/` and copied into the install, so their bytes are part of the install.
 * The list of those sources is read from the CMake source lists instead of being typed here; a new
 * check source added to a CMake target is covered without a second list to remember. Only the
 * directories those sources live in enter the fingerprint: the rest of `test/cases` stays out.
 */
import fs from 'node:fs'
import path from 'node:path'
import { cmakeListValues } from './source-roots.mjs'

const SKIP_DIRS = new Set(['.git', 'node_modules', 'build', 'out', 'test/results'])

function walkCmakeLists(root) {
    const found = []
    const walk = (dir) => {
        let entries
        try {
            entries = fs.readdirSync(dir, { withFileTypes: true })
        } catch {
            return
        }
        for (const entry of entries) {
            const full = path.join(dir, entry.name)
            if (entry.isDirectory()) {
                if (!SKIP_DIRS.has(entry.name) && !SKIP_DIRS.has(path.relative(root, full).split(path.sep).join('/'))) {
                    walk(full)
                }
            } else if (entry.isFile() && entry.name === 'CMakeLists.txt') {
                found.push(full)
            }
        }
    }
    walk(root)
    return found.sort()
}

/**
 * The repository-relative `test/cases` sources named in CMake's `add_library`, `add_executable` and
 * `target_sources` commands. Relative tokens are resolved against the CMakeLists' directory;
 * variables filled in the same file (`set`, `list(APPEND ...)`, `foreach`) are expanded first.
 *
 * @param {string} root
 * @returns {string[]} sorted, `/`-separated paths below `test/cases/`
 */
export function testCaseSourcesCompiledIntoInstall(root) {
    const sources = new Set()
    for (const file of walkCmakeLists(root)) {
        let text
        try {
            text = fs.readFileSync(file, 'utf8').replace(/#[^\n]*/g, '')
        } catch {
            continue
        }
        if (!text.includes('test/cases/')) continue
        const dir = path.dirname(file)
        const lists = cmakeListValues(text)
        for (const match of text.matchAll(/\b(add_library|add_executable|target_sources)\s*\(([^)]*)\)/gi)) {
            for (const raw of match[2].split(/\s+/).filter(Boolean)) {
                let token = raw.replace(/^"|"$/g, '')
                const variable = /^\$\{(\w+)\}$/.exec(token)?.[1]
                if (variable !== undefined && lists.has(variable)) {
                    for (const value of lists.get(variable)) sources.add(path.join(dir, value))
                    continue
                }
                token = token
                    .replace(/\$\{CMAKE_SOURCE_DIR\}/g, root)
                    .replace(/\$\{PROJECT_SOURCE_DIR\}/g, root)
                    .replace(/\$\{CMAKE_CURRENT_SOURCE_DIR\}/g, dir)
                    .replace(/\$\{CMAKE_CURRENT_LIST_DIR\}/g, dir)
                if (token.includes('${') || token.includes('$<')) continue
                const full = path.resolve(dir, token)
                const rel = path.relative(root, full).split(path.sep).join('/')
                if (rel.startsWith('test/cases/')) sources.add(full)
            }
        }
    }
    return [...sources]
        .map((full) => path.relative(root, full).split(path.sep).join('/'))
        .filter((rel) => rel.startsWith('test/cases/') && fs.existsSync(path.join(root, rel)))
        .sort()
}

/**
 * The directories that hold the `test/cases` sources CMake compiles, relative to `root`.
 *
 * @param {string} root
 * @returns {string[]}
 */
export function testCaseSourceRoots(root) {
    const roots = new Set()
    for (const source of testCaseSourcesCompiledIntoInstall(root)) {
        roots.add(path.posix.dirname(source))
    }
    return [...roots].sort()
}
