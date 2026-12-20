// Copyright (c) the OpenCML Organization
// SPDX-License-Identifier: MIT

/**
 * `scripts/slow-reds.mjs` takes its judgement from the promotion's own code.
 *
 * Seven things are measured on a throwaway repository, a summary and a previous table, with no build
 * host:
 *
 *   1. a slow fail row gets the class and the evidence `redClass` (`scripts/lib/promotion-cards.mjs`,
 *      the function a promotion's red table is written with) gives the same row;
 *   2. a case measured over back ends is owned by the card of its case, read from the card table the
 *      reports directory holds, and a case with no card stays `-`;
 *   3. a row the previous table did not have is listed as new;
 *   4. the family of a row is the item of the card that owns its case, and the plan id when no card does;
 *   5. a run with no `--from` is refused, with the reason in words;
 *   6. a copy is written only where `--copy-to` names;
 *   7. the table is written as `<date>-daily-all-<sha10>-reds.tsv` beside a `.record.json` whose
 *      `comparison.comparable` follows the selection, and `scripts/lib/known-reds.mjs` finds that
 *      table as the slow layer's baseline and knows its cases.
 *
 * Exit: 0 when every check holds, 1 when one does not.
 */
import fs from 'node:fs'
import os from 'node:os'
import path from 'node:path'
import { spawnSync } from '../../scripts/lib/child-process.mjs'
import { fileURLToPath } from 'node:url'
import { redClass } from '../../scripts/lib/promotion-cards.mjs'
import { redRowKeys, slowRedTable, verdictOf } from '../../scripts/lib/known-reds.mjs'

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

const fam = (test) => (body.find((r) => r[1] === test) || [])[4]
check('a case a card owns is in the family of that card', fam('diag_case.fvm') === 'card-7' && fam('diag_case.jit') === 'card-7', JSON.stringify(body))
check('a case with no card is in the family of its plan id', fam('pace') === 'mm.gc_pacing', JSON.stringify(body))
check('the header counts the families as the rows are filed',
    lines.includes('# family: card-7 2, mm.gc_pacing 1'), lines.slice(0, 6).join('\n'))
for (const r of body) {
    const source = rows.find((x) => x.plan === r[0] && x.test === r[1])
    const wants = redClass(source)
    check(`class and evidence of ${r[1]} are redClass's`, r[2] === wants.cls && r[3] === wants.evidence.replace(/[\t\r\n]+/g, ' '), JSON.stringify(r))
}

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
const noReason = { plan: 'mm.gc_pacing', test: 'old', tier: 'slow', status: 'fail' }
const oldFile = path.join(scratch, 'old.json')
fs.writeFileSync(oldFile, JSON.stringify({ ...summary, test_timings: [noReason] }))
const oldRow = spawnSync(process.execPath, [TOOL, '--from', oldFile, '--worktree', repo, '--host', 'testhost', '--print'], { encoding: 'utf8' })
    .stdout.split('\n').filter((l) => l && !l.startsWith('#')).map((l) => l.split('\t'))[0] || []
check('a row the run wrote no reason for is the class redClass gives it',
    oldRow[2] === redClass(noReason).cls && oldRow[3] === redClass(noReason).evidence, JSON.stringify(oldRow))

const noFrom = spawnSync(process.execPath, [TOOL, '--print', '--worktree', repo], { encoding: 'utf8' })
check('a run with no --from is refused and says what to pass',
    noFrom.status === 2 && noFrom.stderr.includes('--from <summary.json> is required'), `${noFrom.status}\n${noFrom.stderr}`)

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

// The files known-reds reads: a table and a record under one stem.
const written = (extra, previousTable) => {
    const dir = path.join(scratch, 'out')
    fs.mkdirSync(dir, { recursive: true })
    const file = path.join(scratch, 'w.json')
    fs.writeFileSync(file, JSON.stringify({ ...summary, ...extra }))
    const stem = '2026-12-11-daily-all-cc063fc8f8'
    const args = [TOOL, '--from', file, '--worktree', repo, '--host', 'testhost', '--out', path.join(dir, stem + '-reds.tsv')]
    if (previousTable) args.push('--previous', previousTable)
    const r = spawnSync(process.execPath, args, { encoding: 'utf8' })
    return { r, dir, table: path.join(dir, stem + '-reds.tsv'), record: path.join(dir, stem + '.record.json') }
}
const copyDir = path.join(scratch, 'copy')
const reading = { commit: sha, mode: 'named', base: '', cases: 'whole', backends: null }
const firstOut = written({ reading_record: reading, approved_by: 'D-1' })
check('the table and its record are written under the daily-all names', firstOut.r.status === 0 && fs.existsSync(firstOut.table) && fs.existsSync(firstOut.record), firstOut.r.stderr)
check('no copy is written without --copy-to', !fs.existsSync(copyDir), copyDir)
const copied = spawnSync(process.execPath, [TOOL, '--from', path.join(scratch, 'w.json'), '--worktree', repo, '--host', 'testhost',
    '--out', path.join(scratch, 'out2', '2026-12-11-daily-all-cc063fc8f8-reds.tsv'), '--copy-to', copyDir], { encoding: 'utf8' })
check('--copy-to writes the table and its record there',
    copied.status === 0 && fs.existsSync(path.join(copyDir, '2026-12-11-daily-all-cc063fc8f8-reds.tsv'))
        && fs.existsSync(path.join(copyDir, '2026-12-11-daily-all-cc063fc8f8.record.json')), copied.stderr)
const firstRecord = JSON.parse(fs.readFileSync(firstOut.record, 'utf8'))
check('the first record is comparable and names the tree, tier, approval and summary',
    firstRecord.comparison.comparable === true && firstRecord.tip === sha && firstRecord.tier === 'fast,slow'
        && firstRecord.approved_by === 'D-1' && firstRecord.summary.endsWith('w.json'), JSON.stringify(firstRecord))

// A tree holding the pair, as known-reds looks for it.
const tree = path.join(scratch, 'tree')
fs.mkdirSync(path.join(tree, 'internal', 'reports'), { recursive: true })
for (const f of [firstOut.table, firstOut.record]) fs.copyFileSync(f, path.join(tree, 'internal', 'reports', path.basename(f)))
const baseline = slowRedTable(tree)
check('known-reds finds the table as the slow baseline', baseline.name === path.basename(firstOut.table), JSON.stringify(baseline.missing ?? baseline.name))
const known = baseline.keys ? verdictOf({ plan: 'mm.gc_pacing', test: 'pace' }, { known: baseline.keys }) : {}
check('a case in the table is known to known-reds, one not in it is not',
    known.state === 'known' && verdictOf({ plan: 'mm.gc_pacing', test: 'other' }, { known: baseline.keys }).state === 'unknown'
        && redRowKeys({ plan: 'a', test: 'b' }).length > 0, JSON.stringify(known))

const same = written({ reading_record: reading }, firstOut.table)
check('a reading of the same selection is comparable with the previous table',
    JSON.parse(fs.readFileSync(same.record, 'utf8')).comparison.comparable === true)
const perf = written({ reading_record: reading, test_timings: [...rows, { plan: 'perf.x', test: 't', tier: 'slow', status: 'pass', plan_path: 'test/plans/perf/x.plan.toml' }] }, firstOut.table)
const perfComparison = JSON.parse(fs.readFileSync(perf.record, 'utf8')).comparison
check('a reading that includes perf is not comparable and says why', perfComparison.comparable === false && perfComparison.why.includes('perf'), JSON.stringify(perfComparison))
const narrowed = written({ reading_record: { ...reading, cases: 'narrowed' } }, firstOut.table)
fs.copyFileSync(narrowed.record, path.join(tree, 'internal', 'reports', '2026-12-12-daily-all-cc063fc8f8.record.json'))
fs.copyFileSync(narrowed.table, path.join(tree, 'internal', 'reports', '2026-12-12-daily-all-cc063fc8f8-reds.tsv'))
check('a record that is not comparable is not taken as the baseline by known-reds',
    slowRedTable(tree).name === path.basename(firstOut.table), slowRedTable(tree).name)

{
    // A failure line that quotes output across lines, or holds a tab, stays one cell of its row:
    // written with its breaks spelled out, so the red table keeps one line per red.
    const said = redClass({ status: 'fail', red_reason: 'assertion', first_failure: "no 'a\n'\tb\\c" })
    check(
        'a failure line that spans lines or holds a tab stays one cell',
        !/[\t\r\n]/.test(said.evidence) && said.evidence === String.raw`no 'a\n'\tb\\c`,
        said.evidence,
    )
}

fs.rmSync(scratch, { recursive: true, force: true })
finish()

