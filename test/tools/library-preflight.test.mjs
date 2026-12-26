// Copyright (c) the OpenCML Organization
// SPDX-License-Identifier: MIT

/**
 * The library pre-compile, end to end: a healthy install reads no library red, and one whose `opt.cml`
 * does not compile reads exactly one, by name, with the cases that needed it marked `未跑`.
 *
 * A build whose `opt` library was broken read forty-nine cases as red, every one of them
 * `PassNotApplicable: its library 'opt' does not compile`. The runner now compiles this run's
 * libraries before the first case starts (`test/tools/run-tests.mjs#preflightLibraries`), and a case
 * whose output names a refused library is `未跑` rather than red (`libraryRefusalOf`,
 * `libraryNamedByDiagnostics`). This checks both answers against a real install, and the pair is the
 * point: the anti-false-red reading (a healthy install must read 0) matters more than finding a red.
 *
 * Cheap on purpose, and self-cleaning: the install is linked, not copied -- hard links where the
 * platform allows them, a copy of the one file that is edited, and the whole tree removed at the end.
 * Nothing is written inside `out/latest`, and the broken tree lives and dies inside this test's own
 * root under `out/.library-preflight-test/`.
 *
 * A run on a host with no install skips and says so: nothing here can be read without a binary, and
 * a skip is not a red.
 *
 *   node test/tools/library-preflight.test.mjs
 *
 * `CAMEL_LIBRARY_TEST_INSTALL` names another install (the default is `out/latest`).
 */

import fs from 'node:fs'
import os from 'node:os'
import path from 'node:path'
import { spawnSync } from '../../scripts/lib/child-process.mjs'
import { fileURLToPath } from 'node:url'

const HERE = path.dirname(fileURLToPath(import.meta.url))
const REPO_ROOT = path.resolve(HERE, '..', '..')
const RUNNER = path.join(HERE, 'run-tests.mjs')
const INSTALL = process.env.CAMEL_LIBRARY_TEST_INSTALL || path.join(REPO_ROOT, 'out', 'latest')
const TEST_ROOT = path.join(REPO_ROOT, 'out', '.library-preflight-test')
const BROKEN_INSTALL = path.join(TEST_ROOT, 'install-broken')
const PLAN_WITH_CAMEL_PASS = path.join(REPO_ROOT, 'test', 'plans', 'feat', 'opt', 'camel_inline.plan.toml')
const PLAN_THAT_IMPORTS_LIBRARY = path.join(REPO_ROOT, 'test', 'plans', 'feat', 'compile', 'n4_accept_chain.plan.toml')

let checks = 0
let failed = 0

function check(what, ok, reading = '') {
    checks += 1
    if (ok) return
    failed += 1
    console.log(`  not ok  ${what}${reading ? ` -- ${reading}` : ''}`)
}

/** Link a directory tree; files are hard links where the volume allows them, and the one edited file is copied. */
function linkTree(from, to, { copy = [] } = {}) {
    fs.mkdirSync(to, { recursive: true })
    for (const entry of fs.readdirSync(from, { withFileTypes: true })) {
        const source = path.join(from, entry.name)
        const target = path.join(to, entry.name)
        if (entry.isDirectory()) {
            linkTree(source, target, { copy })
            continue
        }
        if (copy.includes(path.relative(from, source).split(path.sep).join('/'))) {
            fs.copyFileSync(source, target)
            continue
        }
        try {
            fs.linkSync(source, target)
        } catch (error) {
            fs.copyFileSync(source, target)
        }
    }
}

/**
 * A copy of the install with `opt.cml` made not to compile: a function says `int` and returns a
 * string. The break is a line appended, not one of the library's own rewritten, so it stays a break
 * wherever the library's lines have moved to.
 */
function makeBrokenInstall() {
    fs.rmSync(TEST_ROOT, { recursive: true, force: true })
    fs.mkdirSync(TEST_ROOT, { recursive: true })
    fs.mkdirSync(BROKEN_INSTALL, { recursive: true })
    for (const entry of fs.readdirSync(INSTALL, { withFileTypes: true })) {
        const source = path.join(INSTALL, entry.name)
        const target = path.join(BROKEN_INSTALL, entry.name)
        if (entry.isDirectory()) linkTree(source, target, { copy: ['opt.cml'] })
        else fs.copyFileSync(source, target)
    }
    const opt = path.join(BROKEN_INSTALL, 'stdlib', 'opt.cml')
    fs.appendFileSync(
        opt,
        '\nfunc preflight_probe_broken() => int {\n    return "a string where the signature says int"\n}\n',
    )
    return opt
}

const runName = (tag) => `library-preflight-${tag}-${process.pid}`

/** Run the runner on one plan and read back what it printed, plus the transcript of that run. */
function runRunner(plan, camel, tag) {
    const name = runName(tag)
    const probe = spawnSync(
        process.execPath,
        [RUNNER, plan, '--camel', camel, '--jobs', '1'],
        {
            cwd: REPO_ROOT,
            encoding: 'utf8',
            env: { ...process.env, CAMEL_TEST_RUN_NAME: name },
            maxBuffer: 256 * 1024 * 1024,
            timeout: 30 * 60 * 1000,
        },
    )
    const output = `${probe.stdout || ''}${probe.stderr || ''}`
    const summary = output.split(/\r?\n/).find((line) => line.includes('[SUMMARY]')) || ''
    const libraries = output.split(/\r?\n/).filter((line) => line.includes('[LIBRARY]'))
    const notRun = output.split(/\r?\n/).filter((line) => line.includes('[NOTRUN]'))
    const runDir = path.join(REPO_ROOT, 'test', 'results', 'log', name)
    const transcript = fs.existsSync(path.join(runDir, 'transcript.txt'))
        ? fs.readFileSync(path.join(runDir, 'transcript.txt'), 'utf8')
        : ''
    // The record of the run is evidence too, and a run that could not write one is not this test's
    // subject: the runner's own transcript check refuses that run by itself.
    fs.rmSync(runDir, { recursive: true, force: true })
    return { status: probe.status, output, summary: plain(summary), libraries: libraries.map(plain), notRun: notRun.map(plain), transcript }
}

const plain = (line) => line.replace(/\u001b\[[0-9;]*m/g, '')
const camelOf = (root) => path.join(root, 'bin', process.platform === 'win32' ? 'camel.exe' : 'camel')

try {
    if (!fs.existsSync(camelOf(INSTALL))) {
        // No install, nothing to read. A skip that says why and exits 0: the summary line names no
        // check run and the reason is on the line, so a skip is not read as a pass.
        console.log(
            `library preflight: 0 checks, 0 failed (skipped: no install at ${INSTALL}; ` +
                'name another with CAMEL_LIBRARY_TEST_INSTALL; a worktree has no out/ of its own)',
        )
        process.exit(0)
    }

    // 1. The healthy install: the field that must stay at zero. The anti-false-red reading is the point
    //    of this half -- a pre-compile that declares a good install broken would redden every run.
    const healthy = runRunner(PLAN_WITH_CAMEL_PASS, camelOf(INSTALL), 'healthy')
    check('a healthy install reads no library red', healthy.libraries.length === 0, healthy.libraries.join(' | '))
    check('a healthy install prints no library field', !/library:|not run:/.test(healthy.summary), healthy.summary)
    check('a healthy install prints no NOTRUN case', healthy.notRun.length === 0, healthy.notRun.join(' | '))
    check('a healthy install keeps the run green', healthy.status === 0, `exit ${healthy.status}: ${healthy.summary}`)

    // 2. One library broken in a link of the same install: exactly one red, by name, and the cases that
    //    asked for a pass from it are `未跑` -- counted apart from `fail`.
    const opt = makeBrokenInstall()
    const broken = runRunner(PLAN_WITH_CAMEL_PASS, camelOf(BROKEN_INSTALL), 'broken')
    check('the broken library is named, once', broken.libraries.length === 1 && /\[LIBRARY\] opt does not compile/.test(broken.libraries[0]), broken.libraries.join(' | '))
    check('the summary counts one library red and no case red', /library: 1 not compiling \(opt\)/.test(broken.summary) && /fail: 0/.test(broken.summary), broken.summary)
    check('the cases that needed it are not run', broken.notRun.length > 0 && /not run: \d+/.test(broken.summary), `${broken.notRun.length} NOTRUN line(s): ${broken.summary}`)
    check('a library red reddens the run', broken.status === 1, `exit ${broken.status}`)
    check('the transcript counts the not-run cases', broken.transcript.includes('[NOTRUN]'), '')

    // 3. The other shape of the same fact: a case whose diagnostics name the refused library file is
    //    `未跑` too (`libraryNamedByDiagnostics`). This case imports the library, so its refusal is
    //    reported as a module that failed to parse rather than as a pass that could not be applied.
    const imported = runRunner(PLAN_THAT_IMPORTS_LIBRARY, camelOf(BROKEN_INSTALL), 'imports')
    check('a case refused by a named library file is not run', imported.notRun.length > 0, `${imported.notRun.length} NOTRUN line(s): ${imported.summary}`)
    check('it is still not a case red', /fail: 0/.test(imported.summary), imported.summary)
} finally {
    fs.rmSync(TEST_ROOT, { recursive: true, force: true })
}

console.log(`library preflight: ${checks} checks, ${failed} failed`)
if (failed > 0) process.exitCode = 1