#!/usr/bin/env node
/**
 * The build stamp records the configuration as well as the sources, and `-NoBuild` refuses an
 * install whose option set moved.
 *
 * The hole this pins: `out/<tag>/build-info.json` used to carry only a SHA-256 over the source
 * content, and `.camel-opts.json` — where the CMake option values live — is git-ignored, so no
 * fingerprint covered it. A build with `ENABLE_FASTVM_JIT=OFF` and a build with it `ON` stamped the
 * *same* fingerprint, and `camel-remote.ps1 -NoBuild` ("reuse the existing install") would run the
 * no-JIT binary for a JIT tree and report a reading that looked normal.
 *
 * The case builds a fake checkout under `${test_tmp}` — one CMake option, one source file, a
 * `cmake/options.json` and a `.gitignore` that lists `.camel-opts.json` — stamps it with
 * `scripts/build-info.js stamp` (the same file a build writes), then holds:
 *
 *   1. check with the same options: exit 0 and no output at all (a correct run gains no noise);
 *   2. check after `.camel-opts.json` flips the option: exit 4, and the refusal names the option
 *      that moved (`ENABLE_FASTVM_JIT: built ON, a rebuild would use OFF`) and says the sources are
 *      the same bytes — the one sentence the old stamp could not produce;
 *   3. check after flipping it back: exit 0 again, so refusing is not a one-way door;
 *   4. `-AllowStale`: the same refusal, then "continuing anyway", exit 0 — and the run carries
 *      `[STALE-ALLOWED fingerprint=<install> expected-fingerprint=<tree> options=<install>
 *      expected-options=<tree>]`, which is what the runner prints on the plan line, the provenance
 *      line and the `[SUMMARY]`; a refusal that is not overridden carries no mark;
 *   5. a stamp with `buildOptions` deleted: exit 4, "records no build options";
 *   6. a stamp with `schema` 2: exit 4, "different form of this guard", said to be untrustworthy
 *      rather than matched — the old stamp cannot prove which options produced the install;
 *   7. a fresh stamp with the other option value: exit 0, which is the reuse `-NoBuild` must keep;
 *   8. a Debug install: `--tag debug` with no `--config` passes (that is `-Tier debug -NoBuild`,
 *      which verifies out/debug without building), `--config Debug` passes, and `--config Release`
 *      is refused — same sources, same options, another configuration;
 *   9. the sanitizer: `CAMEL_SANITIZE=thread` stamps the same tree, with the same sources and the
 *      same `.camel-opts.json`, to a *different* build options hash (both hashes are printed), the
 *      ordinary stamp records `off`, a check from the ordinary environment refuses the instrumented
 *      install by naming `CAMEL_SANITIZE` (what `camel-remote.ps1 -NoBuild` without `-Sanitize`
 *      does), the instrumented environment accepts it, an unknown name is refused where it is
 *      written, and the ordinary install is accepted again after being stamped again.
 *  10. the profile compile check: it compiles the Release configuration (`--config Release`), and
 *      `CAMEL_COMPILE_CHECK_ONLY=1` stamps a different build options hash, records the value and
 *      names it among the overrides; the ordinary environment refuses that install and names the
 *      variable (both values), the check environment accepts it, a Release `find` (a build looking
 *      for a kept install to reuse) does not select it, and the ordinary install is accepted again
 *      after being stamped again.
 *
 * No compiler runs: the case pins the guard's reading, not the artifact.
 *
 * Usage: node options_change.mjs            (uses CAMEL_TEST_TMPDIR, else a fresh temp directory)
 */

import fs from 'node:fs'
import os from 'node:os'
import path from 'node:path'
import url from 'node:url'
import { spawnSync } from 'node:child_process'

const HERE = path.dirname(url.fileURLToPath(import.meta.url))
const REPO_ROOT = path.resolve(HERE, '..', '..', '..', '..', '..')
const BUILD_INFO = path.join(REPO_ROOT, 'scripts', 'build-info.js')

const SCRATCH = process.env.CAMEL_TEST_TMPDIR || fs.mkdtempSync(path.join(os.tmpdir(), 'camel-stamp-'))
const ROOT = path.join(SCRATCH, 'repo')
const STAMP = path.join(ROOT, 'out', 'latest', 'build-info.json')

let failed = false
function check(label, ok, detail) {
    console.log(`${ok ? 'ok  ' : 'FAIL'} ${label}`, ...(ok || detail === undefined ? [] : [`\n     ${detail}`]))
    if (!ok) failed = true
}

function write(rel, text) {
    const file = path.join(ROOT, rel)
    fs.mkdirSync(path.dirname(file), { recursive: true })
    fs.writeFileSync(file, text)
}

function git(args) {
    return spawnSync('git', ['-C', ROOT, ...args], { encoding: 'utf8', windowsHide: true })
}

// The guard's environment is part of what it compares (`CAMEL_TARGET_ARCH`, `CAMEL_SKIP_PYTHON`,
// and the two names a build script sets for one build, `CAMEL_SANITIZE`/`CAMEL_STACK_TRACE`), so
// every run below starts from the same empty ones instead of whatever the gate exported.
const ENV = { ...process.env, CAMEL_TARGET_ARCH: '', CAMEL_SKIP_PYTHON: '', CAMEL_SANITIZE: '', CAMEL_STACK_TRACE: '', CAMEL_COMPILE_CHECK_ONLY: '' }

/** `extraEnv` is how a case asks a run to be the build that recorded the other value. */
function stampInfo(args, extraEnv = {}) {
    const run = spawnSync(process.execPath, [BUILD_INFO, ...args, '--root', ROOT], {
        encoding: 'utf8',
        windowsHide: true,
        env: { ...ENV, ...extraEnv }
    })
    return { status: run.status, output: `${run.stdout || ''}${run.stderr || ''}` }
}

function checkTree(extra = [], extraEnv = {}) {
    return checkTag('latest', extra, extraEnv)
}

function checkTag(tag, extra = [], extraEnv = {}) {
    const run = spawnSync(process.execPath, [BUILD_INFO, 'check', '--tag', tag, '--root', ROOT, ...extra], {
        encoding: 'utf8',
        windowsHide: true,
        env: { ...ENV, ...extraEnv }
    })
    return { status: run.status, output: `${run.stdout || ''}${run.stderr || ''}` }
}

function readStamp() {
    return JSON.parse(fs.readFileSync(STAMP, 'utf-8'))
}

function writeStamp(stamp) {
    fs.writeFileSync(STAMP, JSON.stringify(stamp, null, 2) + '\n')
}

// --- the fake checkout ------------------------------------------------------
fs.rmSync(ROOT, { recursive: true, force: true })
write(
    'cmake/options.json',
    JSON.stringify(
        {
            options: [
                { name: 'ENABLE_FASTVM_JIT', description: 'Enable JIT compilation', default: 'ON', type: 'platform' },
                { name: 'CAMEL_SAMPLE_SECOND', description: 'A second option', default: 'ON', type: 'bool' }
            ]
        },
        null,
        4
    ) + '\n'
)
write('src/main.cpp', '// the one source file this fake checkout builds\n')
write('CMakeLists.txt', 'project(case CXX)\n')
write('.gitignore', '.camel-opts.json\nout/\n')

const init = git(['init', '-q'])
check('git init in the fake checkout', init.status === 0, init.stderr || init.error)
git(['config', 'user.email', 'case@example.invalid'])
git(['config', 'user.name', 'camel test case'])
git(['add', '-A'])
const commit = git(['commit', '-q', '-m', 'the fake checkout'])
check('git commit in the fake checkout', commit.status === 0, commit.stderr || commit.error)

// --- 1. the stamp, with the option at its default ---------------------------
const stampRun = stampInfo(['stamp', '--tag', 'latest', '--config', 'Release'])
check('stamp exits 0', stampRun.status === 0, stampRun.output)
check('the stamp log names the option fingerprint', /options [0-9a-f]{12}/.test(stampRun.output), stampRun.output)

let stamp = readStamp()
check('the stamp records a schema this build writes', stamp.schema === 3, `schema ${stamp.schema}`)
check(
    'the stamp records the build options and their hash',
    stamp.buildOptions && /^[0-9a-f]{64}$/.test(stamp.buildOptions.hash || ''),
    JSON.stringify(stamp.buildOptions)
)
check(
    'the recorded option set is the one a build would pass',
    stamp.buildOptions.cmake.ENABLE_FASTVM_JIT === 'ON' && stamp.buildOptions.cmake.CAMEL_SAMPLE_SECOND === 'ON',
    JSON.stringify(stamp.buildOptions.cmake)
)
check(
    'the stamp records the platform and the compiler selection',
    typeof stamp.buildOptions.platform === 'string' && stamp.buildOptions.platform.includes('/') &&
        typeof stamp.buildOptions.compilerFlags === 'string' && stamp.buildOptions.compilerFlags.includes('clang'),
    JSON.stringify({ platform: stamp.buildOptions.platform, compilerFlags: stamp.buildOptions.compilerFlags })
)
const sourceHash = stamp.fingerprint.hash
const optionsHash = stamp.buildOptions.hash

const clean = checkTree()
check('check with the same options exits 0', clean.status === 0, clean.output)
check('check with the same options prints nothing', clean.output.trim() === '', clean.output)

// --- 2. an option moves, the sources do not ---------------------------------
write('.camel-opts.json', '{ "ENABLE_FASTVM_JIT": "OFF" }\n')
const moved = checkTree()
check('check after the option moved exits 4', moved.status === 4, `${moved.status}: ${moved.output}`)
check(
    'the refusal names the option that moved',
    moved.output.includes('ENABLE_FASTVM_JIT: built ON, a rebuild would use OFF'),
    moved.output
)
check(
    'the refusal says the sources are the same bytes',
    moved.output.includes('Same source bytes, other options'),
    moved.output
)
check(
    'the refusal does not claim the sources moved',
    !moved.output.includes('built from different sources'),
    moved.output
)
check(
    'the refusal prints both option fingerprints',
    moved.output.split(optionsHash.slice(0, 12)).length - 1 === 1,
    moved.output
)
check(
    'the sources did not move: the stamp still carries the same source hash',
    readStamp().fingerprint.hash === sourceHash,
    `${readStamp().fingerprint.hash} vs ${sourceHash}`
)

// --- 3. flipping it back is accepted again ----------------------------------
fs.rmSync(path.join(ROOT, '.camel-opts.json'), { force: true })
const back = checkTree()
check('check after the option went back exits 0', back.status === 0, `${back.status}: ${back.output}`)

// --- 4. -AllowStale is loud and continues -----------------------------------
write('.camel-opts.json', '{ "ENABLE_FASTVM_JIT": "OFF" }\n')
const stale = checkTree(['--allow-stale'])
check('check --allow-stale exits 0', stale.status === 0, `${stale.status}: ${stale.output}`)
check(
    'check --allow-stale still prints the refusal, then continues anyway',
    stale.output.includes('ENABLE_FASTVM_JIT: built ON, a rebuild would use OFF') &&
        stale.output.includes('-AllowStale was given: continuing anyway') &&
        stale.output.includes('does not describe this tree'),
    stale.output
)
// The mark a reader needs: the run went ahead on an install the guard refused, so which artifact
// answered and which this tree would have built has to be on the reading itself. Without it the
// hole would only have moved from "silent" to "silent once somebody passes -AllowStale".
const MARKER = /\[STALE-ALLOWED fingerprint=([0-9a-f]{12}) expected-fingerprint=([0-9a-f]{12}) options=([0-9a-f]{12}) expected-options=([0-9a-f]{12})\]/
const marker = stale.output.match(MARKER)
check(
    'the -AllowStale run carries the STALE-ALLOWED mark with both sides of both hashes',
    marker !== null &&
        marker[1] === sourceHash.slice(0, 12) &&
        marker[2] === sourceHash.slice(0, 12) &&
        marker[3] === optionsHash.slice(0, 12) &&
        marker[4] !== optionsHash.slice(0, 12),
    marker ? marker[0] : stale.output
)
check(
    'the mark says which install answered and which options this tree would build',
    marker !== null && marker[1] === marker[2] && marker[3] === optionsHash.slice(0, 12) && marker[4] !== marker[3],
    marker ? marker[0] : stale.output
)
// The other direction: a refusal that is not overridden must not carry it, or the mark would tell
// a reader nothing.
check(
    'a plain refusal (no -AllowStale) carries no STALE-ALLOWED mark',
    !moved.output.includes('STALE-ALLOWED'),
    moved.output
)
// And the runner's side of it: the mark reaches the plan line, the provenance line and the summary
// only when the helper exported one (`camel-remote.ps1` scrapes the guard's output into
// CAMEL_GATE_STALE_ALLOWED).
const provenance = await import('../../../../tools/provenance.mjs')
const carried = marker ? marker[0] : '[STALE-ALLOWED missing]'
check(
    'a run that was not allowed past the guard prints no mark on its lines',
    provenance.staleAllowedMark({}) === '' && provenance.staleAllowedMark({ CAMEL_GATE_STALE_ALLOWED: '  ' }) === '',
    JSON.stringify(provenance.staleAllowedMark({ CAMEL_GATE_STALE_ALLOWED: '  ' }))
)
check(
    'a run that was prints the exported mark verbatim, one space in front',
    provenance.staleAllowedMark({ CAMEL_GATE_STALE_ALLOWED: carried }) === ` ${carried}`,
    JSON.stringify(provenance.staleAllowedMark({ CAMEL_GATE_STALE_ALLOWED: carried }))
)
fs.rmSync(path.join(ROOT, '.camel-opts.json'), { force: true })

// --- 5. a stamp with no option record is untrustworthy ----------------------
const withoutOptions = readStamp()
delete withoutOptions.buildOptions
writeStamp(withoutOptions)
const noOptions = checkTree()
check('a stamp with no buildOptions is refused (exit 4)', noOptions.status === 4, `${noOptions.status}: ${noOptions.output}`)
check(
    'the refusal says the options were never recorded',
    noOptions.output.includes('records no build options') && noOptions.output.includes('two different installs'),
    noOptions.output
)

// --- 6. an older stamp is refused, not matched ------------------------------
const oldSchema = readStamp()
oldSchema.schema = 2
writeStamp(oldSchema)
const oldForm = checkTree()
check('a schema-2 stamp is refused (exit 4)', oldForm.status === 4, `${oldForm.status}: ${oldForm.output}`)
check(
    'the refusal says an old stamp is untrustworthy rather than matching',
    oldForm.output.includes('different form of this guard') &&
        oldForm.output.includes('cannot prove which options produced the install'),
    oldForm.output
)

// --- 7. a rebuild with the other options is reusable again ------------------
write('.camel-opts.json', '{ "ENABLE_FASTVM_JIT": "OFF" }\n')
const restamp = stampInfo(['stamp', '--tag', 'latest'])
check('stamping the other option set exits 0', restamp.status === 0, restamp.output)
stamp = readStamp()
check(
    'the second stamp records the other value',
    stamp.buildOptions.cmake.ENABLE_FASTVM_JIT === 'OFF' && stamp.buildOptions.hash !== optionsHash,
    JSON.stringify(stamp.buildOptions.cmake)
)
check(
    'the two builds have the same source fingerprint and different option hashes',
    stamp.fingerprint.hash === sourceHash,
    `${stamp.fingerprint.hash} vs ${sourceHash}`
)
const reuse = checkTree()
check('check with the rebuilt options exits 0 (the reuse -NoBuild must keep)', reuse.status === 0, reuse.output)

// --- 8. the configuration is compared only where the caller names one -------
// `camel-remote.ps1 -Tier debug -NoBuild` verifies out/debug without building and passes no
// `--config`; that run must keep working. When a configuration is named, an install collected as
// the other one is refused.
const debugStampRun = stampInfo(['stamp', '--tag', 'debug', '--config', 'Debug'])
check('stamping a debug install exits 0', debugStampRun.status === 0, debugStampRun.output)
const debugStamp = JSON.parse(fs.readFileSync(path.join(ROOT, 'out', 'debug', 'build-info.json'), 'utf-8'))
check('the debug stamp records its configuration', debugStamp.config === 'Debug', debugStamp.config)
check(
    'both stamps carry the same source and option hashes: only the configuration differs',
    debugStamp.fingerprint.hash === stamp.fingerprint.hash && debugStamp.buildOptions.hash === stamp.buildOptions.hash,
    `${debugStamp.fingerprint.hash} / ${debugStamp.buildOptions.hash}`
)
const bareDebug = checkTag('debug')
check(
    'check --tag debug with no --config passes, as -Tier debug -NoBuild does',
    bareDebug.status === 0 && bareDebug.output.trim() === '',
    `${bareDebug.status}: ${bareDebug.output}`
)
const asDebug = checkTag('debug', ['--config', 'Debug'])
check('check --config Debug on a Debug install exits 0', asDebug.status === 0, `${asDebug.status}: ${asDebug.output}`)
const asRelease = checkTag('debug', ['--config', 'Release'])
check('check --config Release on a Debug install is refused (exit 4)', asRelease.status === 4, `${asRelease.status}: ${asRelease.output}`)
check(
    'the refusal names both configurations',
    asRelease.output.includes('collected as a Debug build') && asRelease.output.includes('about the Release build'),
    asRelease.output
)
check(
    'the refusal says the sources and the options are unchanged',
    asRelease.output.includes('Same source bytes, another configuration') &&
        !asRelease.output.includes('built from different sources'),
    asRelease.output
)

// --- 9. the sanitizer is part of the build's name ---------------------------
// `camel-remote.ps1 -Sanitize thread` builds an instrumented install into `out/sanitize-thread`, and
// a `-NoBuild` run that did not ask for it must not read that install as this tree's release build.
// The two builds differ in bytes the artifact keeps (a different runtime is linked in), so the stamp
// records the value: `scripts/common.js: buildOptions` puts `CAMEL_SANITIZE` in the environment
// section, and the same tree, the same `.camel-opts.json` and the same sources therefore hash
// differently. Both hashes are printed, and the reuse the guard must keep is asked for last.
const plainRun = stampInfo(['stamp', '--tag', 'latest', '--config', 'Release'])
check('stamping an ordinary build exits 0', plainRun.status === 0, plainRun.output)
const plain = readStamp()
const plainHash = plain.buildOptions.hash
check('the ordinary build records CAMEL_SANITIZE=off', plain.buildOptions.env.CAMEL_SANITIZE === 'off', JSON.stringify(plain.buildOptions.env))
check('and names no sanitizer among its overrides', !(plain.buildOptions.overrides || []).some((word) => word.startsWith('CAMEL_SANITIZE=')), JSON.stringify(plain.buildOptions.overrides))

const threadRun = stampInfo(['stamp', '--tag', 'latest', '--config', 'Release'], { CAMEL_SANITIZE: 'thread' })
check('stamping a ThreadSanitizer build exits 0', threadRun.status === 0, threadRun.output)
const thread = readStamp()
const threadHash = thread.buildOptions.hash
console.log(`     sanitizer hashes: off=${plainHash} thread=${threadHash}`)
check('the instrumented stamp records thread', thread.buildOptions.env.CAMEL_SANITIZE === 'thread', JSON.stringify(thread.buildOptions.env))
check('and names it among its overrides', (thread.buildOptions.overrides || []).includes('CAMEL_SANITIZE=thread'), JSON.stringify(thread.buildOptions.overrides))
check('the sources are still the same bytes', thread.fingerprint.hash === sourceHash, `${thread.fingerprint.hash} vs ${sourceHash}`)
check('the sanitizer changes the build options hash', plainHash !== threadHash, `${plainHash} vs ${threadHash}`)

// A `-NoBuild` run without the switch, against the instrumented install: exit 4, and the refusal
// names the variable that moved rather than the sources.
const refused = checkTree()
check('check without -Sanitize refuses the instrumented install (exit 4)', refused.status === 4, `${refused.status}: ${refused.output}`)
check(
    'and the refusal names CAMEL_SANITIZE, both values',
    refused.output.includes('CAMEL_SANITIZE') && refused.output.includes('thread') && refused.output.includes('off'),
    refused.output
)
// The other direction: the instrumented environment reads the instrumented install, which is what
// `-Sanitize thread -NoBuild` does.
const asThread = checkTree([], { CAMEL_SANITIZE: 'thread' })
check('check with -Sanitize against the instrumented install exits 0', asThread.status === 0 && asThread.output.trim() === '', `${asThread.status}: ${asThread.output}`)
// And a misspelt name is refused where it is written, not hashed as a build nobody asked for.
const typo = stampInfo(['stamp', '--tag', 'latest'], { CAMEL_SANITIZE: 'threadz' })
check('an unknown sanitizer name is refused', typo.status !== 0 && typo.output.includes('threadz'), `${typo.status}: ${typo.output}`)
// The ordinary install is accepted again once it is stamped again: refusing is not a one-way door.
const restoreRun = stampInfo(['stamp', '--tag', 'latest', '--config', 'Release'])
check('stamping the ordinary build again exits 0', restoreRun.status === 0, restoreRun.output)
const restored = checkTree()
check('and the ordinary install is accepted again', restored.status === 0 && restored.output.trim() === '', `${restored.status}: ${restored.output}`)

// --- 10. the profile compile check is part of the build's name -----------------
// `camel-remote.ps1 -CompileCheck` builds the Release configuration with CAMEL_PROFILE_BUILD=1 and
// collects no install; were one stamped, it would still be a different build from the Release one:
// the stamp records CAMEL_COMPILE_CHECK_ONLY, so a Release run that did not ask for it (or a `find`
// looking for a kept install to reuse) cannot take the check install for the ordinary one, and one
// that did ask reads it.
const checkRun = stampInfo(['stamp', '--tag', 'latest', '--config', 'Release'], { CAMEL_COMPILE_CHECK_ONLY: '1' })
check('stamping a profile compile-check build exits 0', checkRun.status === 0, checkRun.output)
const checkStamp = readStamp()
const checkHash = checkStamp.buildOptions.hash
check('the compile-check stamp records CAMEL_COMPILE_CHECK_ONLY=1', checkStamp.buildOptions.env.CAMEL_COMPILE_CHECK_ONLY === '1', JSON.stringify(checkStamp.buildOptions.env))
check('and names it among its overrides', (checkStamp.buildOptions.overrides || []).includes('CAMEL_COMPILE_CHECK_ONLY=1'), JSON.stringify(checkStamp.buildOptions.overrides))
check('the compile check changes the build options hash', plainHash !== checkHash, `${plainHash} vs ${checkHash}`)
const refusedCheck = checkTree()
check('check without -CompileCheck refuses the check install (exit 4)', refusedCheck.status === 4, `${refusedCheck.status}: ${refusedCheck.output}`)
check(
    'and the refusal names CAMEL_COMPILE_CHECK_ONLY, both values',
    refusedCheck.output.includes('CAMEL_COMPILE_CHECK_ONLY') && refusedCheck.output.includes('1') && refusedCheck.output.includes('0'),
    refusedCheck.output
)
const findCheck = stampInfo(['find', '--config', 'Release', path.join(ROOT, 'out', 'latest')])
check('a Release find selects no check install (a Release build never reuses one)', findCheck.status === 4 && findCheck.output.trim() === '', `${findCheck.status}: ${findCheck.output}`)
const asCheck = checkTree([], { CAMEL_COMPILE_CHECK_ONLY: '1' })
check('check with -CompileCheck against the check install exits 0 and prints nothing', asCheck.status === 0 && asCheck.output.trim() === '', `${asCheck.status}: ${asCheck.output}`)
const restoreAfterCheck = stampInfo(['stamp', '--tag', 'latest', '--config', 'Release'])
check('stamping the ordinary build again exits 0', restoreAfterCheck.status === 0, restoreAfterCheck.output)
const restoredAfterCheck = checkTree()
check('and the ordinary install is accepted again', restoredAfterCheck.status === 0 && restoredAfterCheck.output.trim() === '', `${restoredAfterCheck.status}: ${restoredAfterCheck.output}`)

console.log(failed ? 'FAIL' : 'PASS')
process.exit(failed ? 1 : 0)