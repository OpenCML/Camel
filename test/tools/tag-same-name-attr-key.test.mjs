// Copyright (c) the OpenCML Organization
// SPDX-License-Identifier: MIT

/**
 * Two modules named `lib` each declare a tag `t` on a type, with the same parameters and the same
 * display name `lib::t`, and each marks a type of its own: `a.one` loads the `lib` beside it and
 * marks its `Mine` with that tag, `b.one` does the same with the `lib` beside it. `a.one` asks
 * about `b.one`'s type with the tag of `a`'s `lib`, and the tag of one `lib` does not answer for
 * the type the other `lib`'s tag marked, while each tag answers its own module's types: the
 * program prints `other b a a b`. `camel inspect --tags` shows the two `lib` sections, each with
 * its own tag and its own marked type under the one display name `lib::t`.
 *
 * The attribute key of a tag is its own: its identity is the tag's machine key (its module's
 * identity and the name alone), while the name a reader sees stays `lib::t`
 * (`node_attrs.cpp#keyIdentity`, `keyName`). Two tags showing one name are two keys, so each
 * fact is filed under the key of the tag it was written with and read back by that key, never by
 * the name two tags may share.
 *
 * The fixture sits under `test/cases/compile/tag_same_name_attr_key/` and is copied to a scratch
 * directory: cold, warm and cache-off runs print the same line and the same tag listing, and the
 * warm run takes both `lib` units from the cache without a cache entry refused and recompiled
 * from source.
 *
 * Run with `node test/tools/tag-same-name-attr-key.test.mjs`. It needs an install (this tree's
 * `out/latest`, or `CAMEL_BIN`); without one it says so and exits 3, because a machine that never
 * built the tree has measured nothing and a check that answers nothing must not read as a pass.
 */

import { spawnSync } from '../../scripts/lib/child-process.mjs'
import fs from 'node:fs'
import os from 'node:os'
import path from 'node:path'
import { fileURLToPath } from 'node:url'

const repoRoot = path.dirname(path.dirname(path.dirname(fileURLToPath(import.meta.url))))
const camel =
    process.env.CAMEL_BIN ??
    path.join(repoRoot, 'out', 'latest', 'bin', process.platform === 'win32' ? 'camel.exe' : 'camel')

if (!fs.existsSync(camel)) {
    process.stdout.write(
        `tag-same-name-attr-key: no camel binary at ${camel}, so nothing was measured and nothing is judged\n`
    )
    process.exit(3)
}
const home = path.dirname(path.dirname(camel))
const fixtureDir = path.join(repoRoot, 'test', 'cases', 'compile', 'tag_same_name_attr_key')
const work = fs.mkdtempSync(path.join(os.tmpdir(), 'tag-same-name-attr-key-'))
for (const relative of ['main.cml', 'a/lib.cml', 'a/one.cml', 'b/lib.cml', 'b/one.cml']) {
    const target = path.join(work, relative)
    fs.mkdirSync(path.dirname(target), { recursive: true })
    fs.copyFileSync(path.join(fixtureDir, relative), target)
}

const entry = path.join(work, 'main.cml')
const runCacheDir = path.join(work, '__cache__')
const inspectCacheDir = path.join(work, '__inspect_cache__')
// `a`'s tag does not answer `b.one`'s type; `b`'s answers its own; `a`'s answers its own; `A`
// and `B` answer their own `lib`'s tag.
const want = 'other b a a b'

const checks = []
function check(name, holds, detail) {
    checks.push({ name, holds: Boolean(holds), detail: detail ?? '' })
}

/** One invocation of camel: its words, and its streams trimmed to LF. */
function run(args) {
    const r = spawnSync(camel, args, {
        cwd: work,
        encoding: 'utf-8',
        env: { ...process.env, CAMEL_HOME: home },
        timeout: 180000,
    })
    return {
        status: r.status,
        stdout: (r.stdout || '').replace(/\r\n/g, '\n').trim(),
        stderr: (r.stderr || '').replace(/\r\n/g, '\n'),
    }
}

/** The program run: `std::nvm` executes the entry the way the fixture describes. */
function runProgram(extra) {
    return run([...extra, entry, 'std::nvm'])
}

/** `camel inspect --tags`: the tag declarations and declaration facts the program holds. */
function runInspect(extra) {
    return run(['inspect', ...extra, '--tags', entry])
}

/** Every phase row a report holds: its name and its detail. */
function phaseRows(stderr) {
    const rows = []
    const pattern = /"name":"((?:[^"\\]|\\.)*)","detail":"((?:[^"\\]|\\.)*)"/g
    let found
    while ((found = pattern.exec(stderr)) !== null) {
        rows.push({ name: found[1], detail: found[2] })
    }
    return rows
}

/** The cache rows a run recorded for the modules named `lib`: both units share the detail text. */
function libCacheRows(stderr) {
    return phaseRows(stderr).filter(
        (row) =>
            (row.name === 'cache.hit' || row.name === 'cache.miss') &&
            (row.detail === 'lib' || row.detail.startsWith('lib '))
    )
}

/** The sections of an `inspect --tags` listing: a `tags of <module>:` header and its lines. */
function sections(stdout) {
    const blocks = []
    let current = null
    for (const line of stdout.split('\n')) {
        if (line.startsWith('tags of ')) {
            current = { header: line, lines: [] }
            blocks.push(current)
            continue
        }
        if (current !== null) current.lines.push(line)
    }
    return blocks
}

/** The facts one section lists. */
function sectionFacts(block) {
    return block.lines.filter((line) => /^  \S+ : /.test(line))
}

/** Whether the listing names the two `lib` tags and each module's own marked type. */
function libSectionsHold(stdout) {
    const libs = sections(stdout).filter((block) => block.header === 'tags of lib:')
    if (libs.length !== 2) return false
    return (
        libs.every((block) =>
            block.lines.includes('  lib::t on type<x: int>') &&
            sectionFacts(block).length === 1 &&
            (sectionFacts(block)[0] === '  A : lib::t=1' || sectionFacts(block)[0] === '  B : lib::t=2')
        ) &&
        libs.some((block) => sectionFacts(block)[0] === '  A : lib::t=1') &&
        libs.some((block) => sectionFacts(block)[0] === '  B : lib::t=2')
    )
}

// `--cache-root-only` keeps every container under the scratch cache, so nothing lands beside the
// fixture and the cache directory is the whole cache the run can read.
const coldInspect = runInspect(['--cache-root-only', '--cache-dir', inspectCacheDir, '--time-phases', '-v'])
check(
    'inspect cold: each `lib` module lists its tag and its own marked type under `lib::t`',
    coldInspect.status === 0 && libSectionsHold(coldInspect.stdout),
    `exit ${coldInspect.status}, lib sections ${JSON.stringify(
        sections(coldInspect.stdout)
            .filter((block) => block.header === 'tags of lib:')
            .map((block) => block.lines)
    )}`
)

const cold = runProgram(['--cache-root-only', '--cache-dir', runCacheDir, '--time-phases'])
check(
    'cold: each tag answers the types its own module marked and not the other `lib`\'s type',
    cold.status === 0 && cold.stdout === want,
    `exit ${cold.status}, stdout ${JSON.stringify(cold.stdout)}`
)

// `-v` lets the compiler report a cache entry it refused and recompiled from source. A clean
// warm run has no such line; a silent miss is a failure even when the program prints right.
const warm = runProgram(['--cache-root-only', '--cache-dir', runCacheDir, '--time-phases', '-v'])
const warmLib = libCacheRows(warm.stderr)
check(
    'warm: the program answers as the cold run does',
    warm.status === 0 && warm.stdout === want && warm.stdout === cold.stdout,
    `exit ${warm.status}, stdout ${JSON.stringify(warm.stdout)}`
)
check(
    'warm: both `lib` units are taken from the cache and neither misses',
    warmLib.length === 2 && warmLib.every((row) => row.name === 'cache.hit'),
    `rows ${JSON.stringify(warmLib)}`
)
check(
    'warm: no cache entry of the program was refused and recompiled from source',
    !warm.stderr.includes('cache entry cannot be loaded') &&
        phaseRows(warm.stderr).every((row) => row.name !== 'cache.keymismatch'),
    `stderr ${JSON.stringify(warm.stderr.split('\n').filter((line) => line.trim() !== '').slice(-4))}`
)

const warmInspect = runInspect(['--cache-root-only', '--cache-dir', runCacheDir, '--time-phases', '-v'])
const warmInspectLib = libCacheRows(warmInspect.stderr)
check(
    'warm inspect: the tag listing names each `lib` module\'s own tag and fact as the cold listing does',
    warmInspect.status === 0 &&
        warmInspect.stdout === coldInspect.stdout &&
        libSectionsHold(warmInspect.stdout),
    `exit ${warmInspect.status}, lib sections ${JSON.stringify(
        sections(warmInspect.stdout)
            .filter((block) => block.header === 'tags of lib:')
            .map((block) => block.lines)
    )}`
)
check(
    'warm inspect: both `lib` units are taken from the cache and neither misses',
    warmInspectLib.length === 2 && warmInspectLib.every((row) => row.name === 'cache.hit'),
    `rows ${JSON.stringify(warmInspectLib)}`
)
check(
    'warm inspect: no cache entry was refused and recompiled from source',
    !warmInspect.stderr.includes('cache entry cannot be loaded') &&
        phaseRows(warmInspect.stderr).every((row) => row.name !== 'cache.keymismatch'),
    `stderr ${JSON.stringify(warmInspect.stderr.split('\n').filter((line) => line.trim() !== '').slice(-4))}`
)

const off = runProgram(['--no-cache'])
check(
    'cache off: the program answers as the cold run does',
    off.status === 0 && off.stdout === want && off.stdout === cold.stdout,
    `exit ${off.status}, stdout ${JSON.stringify(off.stdout)}`
)
const offInspect = runInspect(['--no-cache'])
check(
    'cache off inspect: the tag listing is the cold listing',
    offInspect.status === 0 && offInspect.stdout === coldInspect.stdout && libSectionsHold(offInspect.stdout),
    `exit ${offInspect.status}, lib sections ${JSON.stringify(
        sections(offInspect.stdout)
            .filter((block) => block.header === 'tags of lib:')
            .map((block) => block.lines)
    )}`
)

fs.rmSync(work, { recursive: true, force: true })

let failed = 0
for (const one of checks) {
    if (!one.holds) failed += 1
    process.stdout.write(`${one.holds ? 'ok  ' : 'FAIL'}  ${one.name}${one.holds ? '' : `\n      ${one.detail}`}\n`)
}
process.stdout.write(`tag-same-name-attr-key: ${checks.length} checks, ${failed} failed\n`)
process.stdout.write(failed === 0 ? 'tag-same-name-attr-key: ok\n' : 'tag-same-name-attr-key: failed\n')
process.exit(failed === 0 ? 0 : 1)
