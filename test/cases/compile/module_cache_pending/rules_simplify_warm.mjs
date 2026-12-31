// Copyright (c) the OpenCML Organization
// SPDX-License-Identifier: MIT

/**
 * A warm cache and a pass library compiled from source, on each of the four back ends.
 *
 * `accuracy_licence_target.cml` imports `log` from `math`; the run applies
 * `accuracy_counts::report`, `rules::simplify`, `accuracy_counts::report` and `std::<backend>`.
 * The cache root starts empty and only that root is read, so the first run compiles `math` from
 * its source and leaves its record in the root. A later run declares `math` from that record,
 * which carries its fact rows and leaves the rest of its declaration rows pending; `rules` is a
 * pass library, declared from its source in the pass program. The condition of the `float_double` rule is `exact_doubling`,
 * whose body calls `abs` and `trunc`, two names `math` declares in its pending rows and the run
 * has not looked up before: building the pass instance asks for them, and the lookup must read
 * their pending group. A lookup answered from what the record states alone leaves an
 * `UnresolvedReference` at the `exact_doubling` condition and the pass reports its library as not
 * compiling.
 *
 * The cold run is checked for the report it prints and the cache it writes; each back end then
 * runs the same warm pipeline and must print the same report and answer, with the pending read of
 * `abs` and `trunc` in the run's own log and no `UnresolvedReference`.
 *
 * Run with `node test/cases/compile/module_cache_pending/rules_simplify_warm.mjs`. It needs an
 * install (this tree's `out/latest`, or `CAMEL_BIN`); without one it says so and exits 3, because
 * a machine that never built the tree has measured nothing and a check that answers nothing must
 * not read as a pass.
 */

import { spawnSync } from '../../../../scripts/lib/child-process.mjs'
import fs from 'node:fs'
import os from 'node:os'
import path from 'node:path'
import { fileURLToPath } from 'node:url'

const here = path.dirname(fileURLToPath(import.meta.url))
const repoRoot = path.resolve(here, '../../../..')
const camel =
    process.env.CAMEL_BIN ??
    path.join(repoRoot, 'out', 'latest', 'bin', process.platform === 'win32' ? 'camel.exe' : 'camel')

if (!fs.existsSync(camel)) {
    process.stdout.write(
        `rules-simplify-warm: no camel binary at ${camel}, so nothing was measured and nothing is judged\n`
    )
    process.exit(3)
}
const home = path.dirname(path.dirname(camel))

const checks = []
function check(name, holds, detail) {
    checks.push({ name, holds: Boolean(holds), detail: detail ?? '' })
}

const target = path.join(repoRoot, 'test', 'cases', 'modules', 'rules', 'accuracy_licence_target.cml')
const caseDir = path.join(repoRoot, 'test', 'cases', 'modules', 'rules')
const env = {
    ...process.env,
    CAMEL_HOME: home,
    // The pass `accuracy_counts::report` is written beside the target, in a module root the plans
    // put on CAMEL_PACKAGES: name the same directory here, so the case runs the same command on a
    // machine that runs it by hand.
    CAMEL_PACKAGES: [process.env.CAMEL_PACKAGES, caseDir].filter(Boolean).join(path.delimiter),
}

const work = fs.mkdtempSync(path.join(os.tmpdir(), 'rules-simplify-warm-'))
const cache = path.join(work, 'cache')
fs.mkdirSync(cache, { recursive: true })

// The report before the pass (three lines), the report after it (three lines) and the program's
// own answer: `plain` keeps `log` and returns 0 at 1e-30, `licensed` gets `log1p` and returns
// 1e-30, `guarded` is `#strict` and keeps `log`.
const linesBefore = ['plain 1 0', 'licensed 1 0', 'guarded 1 0']
const linesAfter = ['plain 1 0', 'licensed 0 1', 'guarded 1 0']
const answer = '0.0 1e-30 0.0'
const expected = [...linesBefore, ...linesAfter, answer]

/** The stdout lines of a run, with CRLF and trailing blanks dropped: the report is text. */
function linesOf(stdout) {
    return String(stdout)
        .replace(/\r\n/g, '\n')
        .split('\n')
        .map((line) => line.replace(/[ \t]+$/, ''))
        .filter((line) => line.length > 0)
}

function run(extraArgs, backend) {
    return spawnSync(
        camel,
        [
            ...extraArgs,
            '--cache-root-only',
            '--cache-dir',
            cache,
            target,
            'accuracy_counts::report',
            'rules::simplify',
            'accuracy_counts::report',
            `std::${backend}`,
        ],
        {
            cwd: repoRoot,
            encoding: 'utf-8',
            env,
            timeout: 120000,
            maxBuffer: 64 * 1024 * 1024,
        }
    )
}

const cold = run([], 'nvm')
check(
    'a cold run of the accuracy report pipeline prints both reports and the answer and writes math to the cache',
    cold.status === 0 &&
        JSON.stringify(linesOf(cold.stdout)) === JSON.stringify(expected) &&
        fs.readdirSync(cache).some((name) => /^math-[0-9a-f]{8}\.cmc$/.test(name)),
    `exit ${cold.status}, stdout ${JSON.stringify(cold.stdout)}, records ${JSON.stringify(
        fs.readdirSync(cache)
    )}, stderr ${JSON.stringify(String(cold.stderr)).slice(-600)}`
)

const backends = ['nvm', 'fvm', 'jit', 'prl']
for (const backend of backends) {
    const warm = run(['-vv'], backend)
    const stdout = linesOf(warm.stdout)
    const stderr = String(warm.stderr)
    const recordHit = new RegExp(
        "Module 'math' is declared from the \\d+ fact row\\(s\\) of its record"
    ).test(stderr)
    const absRead = /on the first lookup of 'abs'/.test(stderr)
    const truncRead = /on the first lookup of 'trunc'/.test(stderr)
    check(
        `a warm run on std::${backend} reports the same lines and the same answer`,
        warm.status === 0 && JSON.stringify(stdout) === JSON.stringify(expected),
        `exit ${warm.status}, stdout ${JSON.stringify(warm.stdout)}, stderr ${JSON.stringify(stderr).slice(-800)}`
    )
    check(
        `a warm run on std::${backend} declares math from its record, reads abs and trunc from its pending rows, and leaves no unresolved name`,
        warm.status === 0 &&
            recordHit &&
            absRead &&
            truncRead &&
            !stderr.includes('UnresolvedReference') &&
            !stderr.includes('PassNotApplicable'),
        `exit ${warm.status}, record ${recordHit}, abs ${absRead}, trunc ${truncRead}, unresolved ${stderr.includes(
            'UnresolvedReference'
        )}, records ${JSON.stringify(fs.readdirSync(cache))}, stderr ${JSON.stringify(stderr).slice(
            -600
        )}`
    )
}

fs.rmSync(work, { recursive: true, force: true })

let failed = 0
for (const one of checks) {
    if (!one.holds) failed += 1
    process.stdout.write(
        `${one.holds ? 'ok  ' : 'FAIL'}  ${one.name}${one.holds ? '' : `\n      ${one.detail}`}\n`
    )
}
process.stdout.write(`rules-simplify-warm: ${checks.length} checks, ${failed} failed\n`)
process.exit(failed === 0 ? 0 : 1)
