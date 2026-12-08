// Copyright (c) the OpenCML Organization
// SPDX-License-Identifier: MIT

/**
 * A case program that writes a file names the file, not the directory it lands in.
 *
 * `onnx::export_model` is a translation pass, and it refuses an output path that is a value rather
 * than a constant of the graph (`the output path of onnx.export_model is a value computed by
 * 'std:str/format', not a constant of the graph; name the model file`), so
 * `test/cases/modules/onnx/ort_const_under_as.cml` writes `affine.onnx` beside the process's current
 * directory and cannot choose one of its own. What keeps such a model out of the checkout is the
 * host: every harness starts a case program in a directory of its own -- the sweep's worker makes
 * one per case under its run root (`check-plan-refs.mjs#worker`), the ONNX drivers run the compiler
 * in a `TemporaryDirectory()` (`ort_const_under_as.py#main`).
 *
 * Without that layer the models land in whatever directory the case was started in. Started from the
 * checkout root they sit at the root of the tree: the tree is dirty before anything ran, `[provenance]`
 * reads it that way, every push to the build host carries the untracked files, and a change set names
 * files nobody changed.
 *
 * This test holds the layer still. Its own working directory is the checkout -- the same directory a
 * case program would land its files in -- and it starts the case in a directory of its own, the way
 * the sweep does, then requires the checkout's `git status --porcelain --untracked-files=all` to read
 * exactly the same before and after. Started in the checkout instead, three of its checks fail and
 * the difference lists the models as `?? <model>.onnx`.
 *
 * Run with `node test/tools/case-writes-stay-out-of-the-checkout.test.mjs`.
 */

import './git-env.mjs';
import { spawnSync } from '../../scripts/lib/child-process.mjs'
import fs from 'node:fs'
import os from 'node:os'
import path from 'node:path'
import { fileURLToPath } from 'node:url'

const ROOT = path.resolve(path.dirname(fileURLToPath(import.meta.url)), '..', '..')
const CASE = path.join(ROOT, 'test', 'cases', 'modules', 'onnx', 'ort_const_under_as.cml')
// The three names `ort_const_under_as.cml` exports. They are literals in the case and have to be:
// a translation pass refuses a path that is a value (the header quotes it).
const MODELS = ['affine.onnx', 'checked.onnx', 'step.onnx']

const home = process.env.CAMEL_HOME || path.join(ROOT, 'out', 'latest')
const camel = path.join(home, 'bin', process.platform === 'win32' ? 'camel.exe' : 'camel')

const checks = []
function check(name, holds, detail) {
    checks.push({ name, holds: Boolean(holds), detail: detail ?? '' })
}

/// What the checkout holds, as `git status` reads it: one line per path, sorted, `-uall` so a new
/// directory is listed by its files. `asked and there are none` and `could not ask` are different
/// states, so a `git status` that fails is an error and not an empty reading.
function checkoutState() {
    const proc = spawnSync('git', ['status', '--porcelain', '--untracked-files=all'], {
        cwd: ROOT,
        encoding: 'utf8',
        windowsHide: true,
        timeout: 120000,
    })
    if (proc.error || proc.status !== 0) {
        return { ok: false, reason: (proc.stderr || (proc.error && proc.error.message) || '').trim() }
    }
    return {
        ok: true,
        lines: String(proc.stdout)
            .split(/\r?\n/)
            .filter((line) => line !== '')
            .sort(),
    }
}

function differ(before, after) {
    const seen = new Set(before)
    const lines = []
    for (const line of after) if (!seen.has(line)) lines.push(`+ ${line}`)
    const now = new Set(after)
    for (const line of before) if (!now.has(line)) lines.push(`- ${line}`)
    return lines
}

function main() {
    check('the install names a camel binary', fs.existsSync(camel), camel)
    check('the case this test starts exists', fs.existsSync(CASE), CASE)
    if (checks.some((one) => !one.holds)) return

    // The checkout as this process sees it. Its working directory is the runner's (`cwd: REPO_ROOT`),
    // which is the directory a case program started here would write its models into.
    const before = checkoutState()
    check('the checkout can be read before the run', before.ok, before.reason)

    const work = fs.mkdtempSync(path.join(os.tmpdir(), 'camel-case-cwd-'))
    const proc = spawnSync(camel, [CASE, 'test::plan_refs'], {
        cwd: work,
        encoding: 'utf8',
        windowsHide: true,
        timeout: 300000,
        env: { ...process.env, CAMEL_HOME: home },
    })
    const stderr = `${proc.stderr ?? ''}`.trim().split(/\r?\n/).slice(0, 4).join(' | ')
    check('the case exits 0', proc.status === 0, `exit ${proc.status}: ${stderr}`)

    // The case has to have written something, or "nothing in the checkout" would hold for a case that
    // never ran: the models are the evidence that this test is about a program that writes files.
    const written = MODELS.filter((name) => fs.existsSync(path.join(work, name)))
    check('the case writes its models in the directory it was started in',
        written.length === MODELS.length, `${written.length}/${MODELS.length} of ${MODELS.join(', ')} in ${work}`)

    const leftHere = MODELS.filter((name) => fs.existsSync(path.join(ROOT, name)))
    check('no model the case names is in the checkout', leftHere.length === 0, `found ${leftHere.join(', ')} in ${ROOT}`)

    const after = checkoutState()
    check('the checkout can be read after the run', after.ok, after.reason)
    if (before.ok && after.ok) {
        const lines = differ(before.lines, after.lines)
        check('the checkout reads the same before and after the run', lines.length === 0, lines.join('\n      '))
    }

    fs.rmSync(work, { recursive: true, force: true })
}

main()

let failed = 0
for (const one of checks) {
    if (!one.holds) failed += 1
    process.stdout.write(`${one.holds ? 'ok  ' : 'FAIL'}  ${one.name}${one.holds ? '' : `\n      ${one.detail}`}\n`)
}
process.stdout.write(`case-writes-stay-out-of-the-checkout: ${checks.length} checks, ${failed} failed\n`)
process.exit(failed === 0 ? 0 : 1)
