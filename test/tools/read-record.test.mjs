// Copyright (c) the OpenCML Organization
// SPDX-License-Identifier: MIT

/**
 * The record of a reading, made from the run's own summary: one producer, two entry points, and the
 * same text from both.
 *
 * The record is a function of the summary. The runner makes it at the end of a run from
 * `test/results/log/<run>/summary.json` on the machine that read the plans; `camel-remote` fetches
 * that file back and `scripts/read-record.mjs` -- or `scripts/own-reading.mjs`, the name the host
 * side was built with -- makes it from `test/results/fetched/<run>/summary.json`. These checks hold
 * that the two paths make one record (field for field), that both name the fetched copy of the
 * summary and the run it came from, and that the summary is copied beside the record.
 *
 * The gpu observation is a second plan run whose reds are in the summary's own record rather than in
 * `test_timings`, so the record reads them too, by the rule the promotion compares them with: a
 * table that never held a row of the layer could not have named its cases, so the layer's first
 * appearance is a first reading (`new=0`, and `reds=` counts them); once a table carries the plan,
 * its cases are compared by name, and a case it does not list is news -- the record is refused with
 * the case named.
 *
 * Usage: node test/tools/read-record.test.mjs
 * Exit: 0 when every reading holds, 1 otherwise.
 */
import './git-env.mjs'
import fs from 'node:fs'
import os from 'node:os'
import path from 'node:path'
import { execFileSync, spawnSync } from '../../scripts/lib/child-process.mjs'
import { fileURLToPath } from 'node:url'
import { buildReadRecord } from '../../scripts/lib/read-record.mjs'

const here = path.dirname(fileURLToPath(import.meta.url))
const scripts = path.resolve(here, '..', '..', 'scripts')
const readRecord = path.join(scripts, 'read-record.mjs')
const ownReading = path.join(scripts, 'own-reading.mjs')

const checks = []
function check(name, holds, detail) {
    checks.push({ name, holds: Boolean(holds), detail: detail ?? '' })
}

function git(dir, args) {
    return execFileSync('git', ['-C', dir, ...args], { encoding: 'utf8' }).trim()
}

const work = fs.mkdtempSync(path.join(os.tmpdir(), 'read-record-'))
git(work, ['init', '--quiet', '-b', 'main'])
git(work, ['config', 'user.email', 'record@example.invalid'])
git(work, ['config', 'user.name', 'record test'])
fs.writeFileSync(path.join(work, 'a.txt'), 'a\n')
git(work, ['add', '-A'])
git(work, ['commit', '--quiet', '-m', 'the reading'])
const tip = git(work, ['rev-parse', 'HEAD'])
const tree = git(work, ['rev-parse', 'HEAD^{tree}'])

const reports = path.join(work, 'internal', 'reports')
fs.mkdirSync(reports, { recursive: true })
const tableName = '2026-12-01-promotion-7-reds.tsv'
fs.writeFileSync(path.join(reports, tableName), '# the reds the newest promotion lists\n')
fs.writeFileSync(path.join(reports, '2026-12-01-promotion-7.record.json'), JSON.stringify({ pushed_develop_sha: tip }))

const RUN = '20261206_101010_12345_ab12'
const GPU_CASES = ['gpu_case_a', 'gpu_case_b', 'gpu_case_c', 'gpu_case_d', 'gpu_case_e', 'gpu_case_f']

function summaryDoc(gpuCases = []) {
    return {
        generated_at: '2026-12-06T02:10:10Z',
        tier: 'fast,slow',
        summary: { pass: 1, fail: gpuCases.length === 0 ? 0 : 1, skip: 0, xfail: 0 },
        test_timings: [{ plan: 'test/plans/smoke', test: 'smoke.green', red: false }],
        reading_record: {
            commit: tip,
            tree,
            tier: 'fast,slow',
            dirty: 0,
            cases: 'whole',
            plans: ['test/plans/smoke'],
            reds: gpuCases.map((one) => ({ plan: 'gpu', test: one, plan_path: null })),
        },
    }
}

function writeSummary(file, doc) {
    fs.mkdirSync(path.dirname(file), { recursive: true })
    fs.writeFileSync(file, JSON.stringify(doc))
    return file
}

/** The summary of one run, where it is written and where it is fetched to. */
function runSummaries(gpuCases = []) {
    const doc = summaryDoc(gpuCases)
    const log = writeSummary(path.join(work, 'test', 'results', 'log', RUN, 'summary.json'), doc)
    const fetched = writeSummary(path.join(work, 'test', 'results', 'fetched', RUN, 'summary.json'), doc)
    return { log, fetched }
}

function tooManyFacts() {
    const common = path.resolve(work, git(work, ['rev-parse', '--git-common-dir']))
    const file = path.join(common, 'camel-read', tip)
    return fs.existsSync(file) ? fs.readFileSync(file, 'utf8') : ''
}

function clearRecord() {
    const common = path.resolve(work, git(work, ['rev-parse', '--git-common-dir']))
    fs.rmSync(path.join(common, 'camel-read'), { recursive: true, force: true })
}

function runTool(tool, args) {
    const result = spawnSync(process.execPath, [tool, ...args], { encoding: 'utf8', cwd: work })
    return { status: result.status ?? -1, text: `${result.stdout ?? ''}${result.stderr ?? ''}` }
}

// 1. One summary, two entry points, one record: field for field.
{
    const { log, fetched } = runSummaries()
    const fromLog = buildReadRecord({ root: work, summaryFile: log, tip })
    const fromFetched = buildReadRecord({ root: work, summaryFile: fetched, tip })
    check('the same summary makes a record from the log directory and from the fetched copy', fromLog.ok && fromFetched.ok, `${fromLog.why ?? ''} ${fromFetched.why ?? ''}`)
    check('the two records are the same text, field for field', fromLog.ok && fromFetched.ok && fromLog.text === fromFetched.text, `${fromLog.text ?? ''} !== ${fromFetched.text ?? ''}`)
    check(
        'both name the same run and the fetched copy of its summary',
        fromLog.identity?.run === RUN && fromLog.identity?.summaryPath === `test/results/fetched/${RUN}/summary.json` &&
            fromFetched.identity?.summaryPath === fromLog.identity?.summaryPath,
        JSON.stringify([fromLog.identity, fromFetched.identity]),
    )
    check(
        'both name the commit the reading vouches for',
        fromLog.commit === tip && fromLog.tree === tree && fromLog.commit === fromFetched.commit,
        JSON.stringify({ commit: fromLog.commit, tree: fromLog.tree }),
    )
    check('a reading with no gpu rows says zero reds', fromLog.reds === 0 && fromLog.gpuReds === 0, String(fromLog.reds))
}

// 2. The two programs are the entry points: each writes the record, and the bytes agree.
{
    const { log, fetched } = runSummaries()
    clearRecord()
    const viaFetched = runTool(readRecord, ['--summary', fetched, '--root', work])
    const fromFetched = tooManyFacts()
    const summaryBeside = path.resolve(work, git(work, ['rev-parse', '--git-common-dir']), 'camel-read', `${tip}.summary.json`)
    check('read-record writes the record and copies the summary beside it', viaFetched.status === 0 && fromFetched !== '' && fs.existsSync(summaryBeside), viaFetched.text.trim())
    check('the copy beside the record is the summary it was made from', fs.existsSync(summaryBeside) && fs.readFileSync(summaryBeside).equals(fs.readFileSync(fetched)), 'the copy differs')
    clearRecord()
    const viaLog = runTool(ownReading, [log, '--repo', work])
    const fromLog = tooManyFacts()
    check('own-reading writes the record from the log directory', viaLog.status === 0 && fromLog !== '', viaLog.text.trim())
    check('the two entry points write the same bytes', fromLog === fromFetched && fromLog !== '', JSON.stringify({ fromLog, fromFetched }))
    check('the record says it is a whole reading against the promotion it compared with', /^scope=whole$/m.test(fromLog) && /^baseline=2026-12-01-promotion-7-reds\.tsv$/m.test(fromLog) && /^new=0$/m.test(fromLog), fromLog)
}

// 3. The gpu observation's reds are read: six cases the table never named are a first reading, and
// they are counted -- a record that looked only at `test_timings` would say zero.
{
    const { log, fetched } = runSummaries(GPU_CASES)
    const built = buildReadRecord({ root: work, summaryFile: fetched, tip })
    check('six gpu reds are read from the summary’s own record', built.ok && built.gpuReds === 6, `${built.why ?? ''} gpuReds=${built.gpuReds}`)
    check('the record counts them in `reds=`', built.ok && /^reds=6$/m.test(built.text), built.text ?? '')
    check('a table that never held the layer makes them a first reading, not news', built.ok && built.gpuCompared === false && /^new=0$/m.test(built.text), built.text ?? '')
    check('and the text is the same from either path', built.ok && built.text === buildReadRecord({ root: work, summaryFile: log, tip }).text, 'the two texts differ')
}

// 4. Seven cases against a table that names six of them: the seventh is news, and the refusal names
// it. Nothing is written.
{
    const gpuTable = ['# the reds the newest promotion lists', ...GPU_CASES.map((one) => `gpu\t${one}\tC-0000-000`), ''].join('\n')
    fs.writeFileSync(path.join(reports, tableName), gpuTable)
    const { log, fetched } = runSummaries([...GPU_CASES, 'gpu_case_g'])
    const built = buildReadRecord({ root: work, summaryFile: fetched, tip })
    check('a table that names the plan makes its cases comparable', built.ok === false || built.gpuCompared === true, JSON.stringify(built.gpuCompared))
    check(
        'a seventh case the table does not name is news, named in the refusal',
        built.ok === false && Array.isArray(built.newReds) && built.newReds.includes('gpu/gpu_case_g') && built.newReds.length === 1,
        JSON.stringify(built.newReds ?? built.why),
    )
    clearRecord()
    const refused = runTool(ownReading, [log, '--repo', work])
    check('the refusal writes no record', refused.status !== 0 && tooManyFacts() === '', `exit=${refused.status} text=${refused.text.trim()}`)
    check('the refusal names the case and what the table is', /gpu\/gpu_case_g/.test(refused.text) && /promotion 7/.test(refused.text), refused.text.trim())
}

// 5. Seven cases against a table with no row of the layer: still a first reading.
{
    fs.writeFileSync(path.join(reports, tableName), '# the reds the newest promotion lists\n')
    const { fetched } = runSummaries([...GPU_CASES, 'gpu_case_g'])
    const built = buildReadRecord({ root: work, summaryFile: fetched, tip })
    check('seven gpu reds are counted, and the layer is read first', built.ok && built.reds === 7 && built.gpuCompared === false, `${built.why ?? ''} reds=${built.reds}`)
}

// 6. A summary that is not where a run leaves one is not a run's summary.
{
    const stray = writeSummary(path.join(work, 'test', 'results', 'stray', 'summary.json'), summaryDoc())
    const built = buildReadRecord({ root: work, summaryFile: stray, tip })
    check('a summary outside the run directories is refused', built.ok === false && /no run's summary/.test(built.why), built.why ?? '')
}

fs.rmSync(work, { recursive: true, force: true })

let failed = 0
for (const one of checks) {
    if (one.holds) {
        console.log(`ok    ${one.name}`)
    } else {
        failed += 1
        console.log(`FAIL  ${one.name}`)
        if (one.detail) console.log(`      ${one.detail}`)
    }
}
console.log(`read-record: ${checks.length} checks, ${failed} failed`)
process.exit(failed === 0 ? 0 : 1)