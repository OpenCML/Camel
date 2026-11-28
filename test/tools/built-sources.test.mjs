// Copyright (c) the OpenCML Organization
// SPDX-License-Identifier: MIT

/**
 * A build input whose content changed since the last successful build is given the current time, so
 * the generator rebuilds what depends on it even when the file arrived with an older time; an input
 * with unchanged content keeps its time. Run with `node test/tools/built-sources.test.mjs`.
 */

import fs from 'node:fs'
import os from 'node:os'
import path from 'node:path'
import { recordBuiltSources, touchChangedSources } from '../../scripts/common.js'

const checks = []
function check(name, holds, detail) {
    checks.push({ name, holds: Boolean(holds), detail: detail ?? '' })
}

const root = fs.mkdtempSync(path.join(os.tmpdir(), 'built-sources-'))
const buildDir = path.join(root, 'build')
fs.mkdirSync(path.join(root, 'src'), { recursive: true })
fs.mkdirSync(buildDir)
const old = new Date('2020-01-01T00:00:00Z')
for (const name of ['a.cpp', 'b.cpp']) {
    fs.writeFileSync(path.join(root, 'src', name), name)
    fs.utimesSync(path.join(root, 'src', name), old, old)
}
const mtime = (name) => fs.statSync(path.join(root, 'src', name)).mtimeMs

check('a build directory with nothing built touches nothing',
    touchChangedSources(root, { fileHashes: { 'src/a.cpp': '1', 'src/b.cpp': '2' } }, buildDir) === 0)

fs.writeFileSync(path.join(buildDir, '.ninja_log'), '# ninja log v5\n')
const unvouched = touchChangedSources(root, { fileHashes: { 'src/a.cpp': '1', 'src/b.cpp': '2' } }, buildDir)
check('outputs with no record of what produced them: every input is marked new',
    unvouched === 2 && mtime('a.cpp') > old.getTime() && mtime('b.cpp') > old.getTime(), `touched ${unvouched}`)

for (const name of ['a.cpp', 'b.cpp']) fs.utimesSync(path.join(root, 'src', name), old, old)
recordBuiltSources({ fileHashes: { 'src/a.cpp': '1', 'src/b.cpp': '2' } }, buildDir)
check('unchanged content keeps its time',
    touchChangedSources(root, { fileHashes: { 'src/a.cpp': '1', 'src/b.cpp': '2' } }, buildDir) === 0 &&
        mtime('a.cpp') === old.getTime())

const changed = touchChangedSources(root, { fileHashes: { 'src/a.cpp': '1', 'src/b.cpp': '3' } }, buildDir)
check('changed content is marked new even when its time is older than the build',
    changed === 1 && mtime('b.cpp') > old.getTime() && mtime('a.cpp') === old.getTime(), `touched ${changed}`)

fs.rmSync(root, { recursive: true, force: true })

let failed = 0
for (const one of checks) {
    if (!one.holds) failed += 1
    process.stdout.write(`${one.holds ? 'ok  ' : 'FAIL'}  ${one.name}${one.holds ? '' : `\n      ${one.detail}`}\n`)
}
process.stdout.write(`built-sources: ${checks.length} checks, ${failed} failed\n`)
process.exit(failed === 0 ? 0 : 1)
