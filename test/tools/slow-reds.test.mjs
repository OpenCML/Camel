// Copyright (c) the OpenCML Organization
// SPDX-License-Identifier: MIT

/**
 * `scripts/slow-reds.mjs` takes its judgement from the promotion's own code.
 *
 * Three things are measured on a throwaway repository, a summary and a previous table, with no build
 * host:
 *
 *   1. a slow fail row gets the class and the evidence `redClass` (`scripts/lib/promotion-cards.mjs`,
 *      the function a promotion's red table is written with) gives the same row;
 *   2. a case measured over back ends is owned by the card of its case, read from the card table the
 *      reports directory holds, and a case with no card stays `-`;
 *   3. a row the previous table did not have is listed as new.
 *
 * Exit: 0 when every check holds, 1 when one does not.
 */
import fs from 'node:fs'
import os from 'node:os'
import path from 'node:path'
import { spawnSync } from '../../scripts/lib/child-process.mjs'
import { fileURLToPath } from 'node:url'
import { redClass } from '../../scripts/lib/promotion-cards.mjs'

const HERE = path.dirname(fileURLToPath(import.meta.url))
const REPO_ROOT = path.resolve(HERE, '..', '..')
const TOOL = path.join(REPO_ROOT, 'scripts', 'slow-reds.mjs')

const checks = []
function check(name, holds, detail) {
    checks.push({ name, holds: Boolean(holds), detail: detail ?? '' })
}

function finish() {
    const failed = checks.filter((one) => !one.holds)
    for (const one of failed) {
        console.log(`FAIL  ${one.name}`)
        for (const line of String(one.detail).split('\n').filter(Boolean).slice(0, 6)) console.log(`      ${line}`)
    }
    console.log(`slow-reds: ${checks.length} checks, ${failed.length} failed`)
    process.exit(failed.length === 0 ? 0 : 1)
}

const scratch = fs.mkdtempSync(path.join(os.tmpdir(), 'slow-reds-'))
const repo = path.join(scratch, 'repo')
fs.mkdirSync(path.join(repo, 'internal', 'reports'), { recursive: true })
const git = (...args) => spawnSync('git', ['-C', repo, ...args], { encoding: 'utf8' })
git('init', '-q')
fs.writeFileSync(
    path.join(repo, 'internal', 'reports', '2026-12-06-promotion-reds-cards.tsv'),
    '# plan\tentry\titem\nlinear.faults\tdiag_case\tcard-7\n',
)
git('add', '.')
git('-c', 'user.name=t', '-c', 'user.email=t@t', 'commit', '-q', '-m', 'cards')

const rows = [
    { plan: 'linear.faults', test: 'diag_case.fvm', tier: 'slow', status: 'fail', red_reason: 'assertion', first_failure: 'expected\tA\nbut got B' },
    { plan: 'linear.faults', test: 'diag_case.jit', tier: 'slow', status: 'fail', red_reason: 'assertion', first_failure: 'expected A' },
    { plan: 'mm.gc_pacing', test: 'pace', tier: 'slow', status: 'fail', red_reason: 'timeout', first_failure: 'timed out' },
    { plan: 'smoke.core', test: 'fast_one', tier: 'fast', status: 'fail', red_reason: 'exit', first_failure: 'x' },
    { plan: 'mm.gc_pacing', test: 'ok_one', tier: 'slow', status: 'pass' },
]
const summary = { tier: 'fast,slow', jobs: 8, build: 'release', wall_ms: 1, generated_at: '2026-12-11T00:00:00Z', test_timings: rows }
const summaryFile = path.join(scratch, 'summary.json')
fs.writeFileSync(summaryFile, JSON.stringify(summary))
const previous = path.join(scratch, 'previous.tsv')
fs.writeFileSync(previous, '# plan\ttest\nlinear.faults\tdiag_case.fvm\n')

const run = spawnSync(
    process.execPath,
    [TOOL, '--from', summaryFile, '--previous', previous, '--worktree', repo, '--host', 'testhost', '--print'],
    { encoding: 'utf8' },
)
const lines = run.stdout.split('\n')
const cells = (prefix) => lines.filter((l) => l.startsWith(prefix)).map((l) => l.split('\t'))
const body = lines.filter((l) => l && !l.startsWith('#')).map((l) => l.split('\t'))

check('the tool runs', run.status === 0, `${run.status}\n${run.stderr}`)
check('only the slow fail rows are the table', body.length === 3 && body.every((r) => r[5] === 'slow'), JSON.stringify(body))

const first = body.find((r) => r[1] === 'diag_case.fvm') || []
const said = redClass(rows[0])
check('class and evidence are the ones redClass gives the same row', first[2] === said.cls && first[3] === said.evidence.replace(/[\t\r\n]+/g, ' '), JSON.stringify(first))

const fresh = cells('# new\t')
check('a row the previous table lacks is listed as new, one the previous table holds is not',
    fresh.length === 2 && fresh.every((r) => r[2] !== 'diag_case.fvm') && fresh.some((r) => r[2] === 'diag_case.jit'),
    JSON.stringify(fresh))
const jit = fresh.find((r) => r[2] === 'diag_case.jit') || []
check('a copy named with a back end suffix is owned by the card of its case', jit[6] === 'card-7', JSON.stringify(jit))
const pace = fresh.find((r) => r[1] === 'mm.gc_pacing') || []
check('a case with no card stays unowned', pace[6] === '-', JSON.stringify(pace))

const headOf = (extra) => {
    const file = path.join(scratch, 'h.json')
    fs.writeFileSync(file, JSON.stringify({ ...summary, ...extra }))
    const r = spawnSync(process.execPath, [TOOL, '--from', file, '--worktree', repo, '--host', 'testhost', '--print'], { encoding: 'utf8' })
    return r.stdout.split('\n')
}
const sha = 'cc063fc8f8aabbccddee'
const named = headOf({ reading_record: { commit: sha, mode: 'named', base: '' } })[0]
check('a named reading is described as a tree and its mode', named.startsWith('# tree: tree cc063fc8f8, named |'), named)
const whole = headOf({ reading_record: { tree: sha, mode: 'whole' } })[0]
check('a reading with no commit and no base still names its tree and mode', whole.startsWith('# tree: tree cc063fc8f8, whole |'), whole)
const merged = headOf({ reading_record: { commit: sha, mode: 'merge', base: '1234567890abcdef' } })[0]
check('a merge reading with a base is a merge onto it', merged.startsWith('# tree: merge of cc063fc8f8 onto 1234567890 |'), merged)
const approved = headOf({ approved_by: 'D-1202-340' })
check('the header names the dispatch that approved the run', approved.includes('# approved by: D-1202-340'), approved.join('\n'))
const unapproved = headOf({ approved_by: null })
check('a run with no approval id says it was not recorded', unapproved.includes('# approved by: (not recorded)'), unapproved.join('\n'))

fs.rmSync(scratch, { recursive: true, force: true })
finish()
