// Copyright (c) the OpenCML Organization
// SPDX-License-Identifier: MIT

/**
 * `temp-dir.mjs`: a tool's temporary directory is removed on the way out, including a failing exit,
 * and the explicit keep switch leaves it for inspection.
 *
 * A child is used for the exit cases because `exit` is the thing being read; the parent can only
 * observe whether the child's directory is still there afterwards. Both an uncaught throw and an
 * explicit `process.exit(1)` are failure paths; both must remove the directory. `CAMEL_KEEP_TMP=1`
 * and a per-call `{ keep: true }` are the explicit ways to keep the scene.
 *
 * Exit: 0 when every check holds, 1 when one does not.
 */
import fs from 'node:fs'
import os from 'node:os'
import path from 'node:path'
import { tempDir, cleanupTempDirs, tempRegistryDir } from './temp-dir.mjs'
import { tempDirExitProbe } from './temp-dir-probe.mjs'

const checks = []
const check = (name, holds, detail = '') => checks.push({ name, holds: Boolean(holds), detail })

// --- 1. the direct contract: a fresh directory, removed by the same module -------------------------
const direct = tempDir('temp-dir-direct-')
check('tempDir makes a new directory named by its prefix', fs.existsSync(direct) && path.basename(direct).startsWith('temp-dir-direct-'), direct)

// --- 1b. the creation record names the creator, time, purpose and PID -------------------------------
const registryBase = tempDir('temp-dir-registry-')
const recorded = tempDir('temp-dir-record-', { base: registryBase, creator: 'temp-dir-test', purpose: 'check the creation record' })
const registryFiles = fs.existsSync(tempRegistryDir(registryBase))
    ? fs.readdirSync(tempRegistryDir(registryBase)).filter((name) => name.endsWith('.json'))
    : []
const records = registryFiles
    .map((name) => JSON.parse(fs.readFileSync(path.join(tempRegistryDir(registryBase), name), 'utf8')))
    .filter((one) => one.dir === recorded)
check(
    'tempDir records the directory, creator, purpose and PID at creation',
    records.length === 1 &&
        records[0].creator === 'temp-dir-test' &&
        records[0].purpose === 'check the creation record' &&
        records[0].pid === process.pid &&
        Number.isFinite(Date.parse(records[0].createdAt)),
    JSON.stringify(records),
)
const recordBeforeCleanup = records.length === 1 ? registryFiles.find((name) => {
    const one = JSON.parse(fs.readFileSync(path.join(tempRegistryDir(registryBase), name), 'utf8'))
    return one.dir === recorded
}) : null
check('cleanupTempDirs removes the directories it created', cleanupTempDirs() >= 1 && !fs.existsSync(direct) && !fs.existsSync(recorded), direct)
check(
    'the creation record is removed with its directory',
    recordBeforeCleanup !== null && !fs.existsSync(path.join(tempRegistryDir(registryBase), recordBeforeCleanup)),
    recordBeforeCleanup ?? '',
)
fs.rmSync(registryBase, { recursive: true, force: true })

// --- 2. a child that ends normally removes its directory -------------------------------------------
const normal = tempDirExitProbe({ fail: 0 })
check('a child ending with status 0 removes its temp directory', normal.status === 0 && normal.removed && normal.dir !== '', normal.out)

// --- 3. both failure paths: an uncaught throw and an explicit non-zero exit -------------------------
const thrown = tempDirExitProbe({ fail: 'throw' })
check('a child that throws removes its temp directory', thrown.status === 1 && thrown.removed, thrown.out)
const exited = tempDirExitProbe({ fail: 1 })
check('a child that exits 1 removes its temp directory', exited.status === 1 && exited.removed, exited.out)

// --- 4. the explicit keep switches ----------------------------------------------------------------
const envKept = tempDirExitProbe({ fail: 1, keepEnv: true })
check('CAMEL_KEEP_TMP=1 leaves the failing child\'s directory in place', envKept.status === 1 && envKept.kept, envKept.out)
if (envKept.kept) fs.rmSync(envKept.dir, { recursive: true, force: true })

const callKept = tempDirExitProbe({ fail: 'throw', keepCall: true })
check('a per-call { keep: true } leaves the failing child\'s directory in place', callKept.status === 1 && callKept.kept, callKept.out)
if (callKept.kept) fs.rmSync(callKept.dir, { recursive: true, force: true })

// --- 5. base and CAMEL_TEST_TMPDIR: the helper creates below the chosen parent ----------------------
const base = tempDir('temp-dir-base-')
const under = tempDir('temp-dir-under-', { base })
check('an explicit base is honored', path.dirname(under) === base && fs.existsSync(under), `${base} -> ${under}`)
cleanupTempDirs()
fs.rmSync(base, { recursive: true, force: true })

const oldRunnerTmp = process.env.CAMEL_TEST_TMPDIR
const runnerTmp = fs.mkdtempSync(path.join(os.tmpdir(), 'temp-dir-runner-'))
process.env.CAMEL_TEST_TMPDIR = runnerTmp
const underRunner = tempDir('temp-dir-runner-child-')
delete process.env.CAMEL_TEST_TMPDIR
check('CAMEL_TEST_TMPDIR is honored as the parent', path.dirname(underRunner) === runnerTmp, underRunner)
cleanupTempDirs()
fs.rmSync(runnerTmp, { recursive: true, force: true })
if (oldRunnerTmp !== undefined) process.env.CAMEL_TEST_TMPDIR = oldRunnerTmp

const failed = checks.filter((one) => !one.holds)
for (const one of failed) {
    console.log(`FAIL  ${one.name}`)
    if (one.detail) console.log(`      ${one.detail.split('\n').filter(Boolean).slice(0, 6).join('\n      ')}`)
}
console.log(`temp-dir: ${checks.length} checks, ${failed.length} failed`)
process.exit(failed.length === 0 ? 0 : 1)
