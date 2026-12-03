// Copyright (c) the OpenCML Organization
// SPDX-License-Identifier: MIT

/**
 * `scripts/merge-batch.mjs` over a throwaway remote, for the two layers a reading now compares.
 *
 * A merge reads the fast and the slow entries of the plans its change selects (`--tier fast,slow`),
 * and the two layers are measured by different tables: the fast entries by the newest promotion's
 * table, the slow entries by the newest all-layer daily table whose record says its selection is
 * comparable. The hole this file pins: before the split, the reading compared every row with the
 * promotion's table, which has no slow row at all -- so a slow red counted as new -- and a run that
 * never read the slow layer at all could end at `fail: 0` with five slow reds unfound.
 *
 * Three cases, one lane each run (the same lane, not pushed, so each run merges it into the same
 * integration tip):
 *
 *   1. a fast red the promotion's table lists and a slow red the daily table lists -> `0 new`, the
 *      reading record is written with `tier=fast,slow` and names both tables;
 *   2. a slow red in no table, `new_values.sort_rebinding.graph` -- the counterexample: it is a real
 *      red of this tree that neither table lists, so the batch is refused (exit 5) and nothing is
 *      pushed;
 *   3. the same known slow red with the daily table removed from the tip -> it is new again, and the
 *      refusal says which baseline is missing and that the daily-all reading has to run first (a
 *      missing baseline never passes a red quietly).
 *
 * The read is a stub: it writes the rows `MB_ROWS` names where the tool looks for its run
 * (`test/results/fetched/<run>/summary.json`). The build is a stub that records a line and exits 0.
 *
 * Exit: 0 when every check holds, 1 when one does not.
 */
import './git-env.mjs';
import fs from 'node:fs'
import os from 'node:os'
import path from 'node:path'
import { execFileSync, spawnSync } from 'node:child_process'
import { fileURLToPath } from 'node:url'

const here = path.dirname(fileURLToPath(import.meta.url))
const tool = process.env.MERGE_BATCH_TOOL ? path.resolve(process.env.MERGE_BATCH_TOOL) : path.resolve(here, '..', '..', 'scripts', 'merge-batch.mjs')

// A `CAMEL_TEST_BASE` from the caller's environment would be inherited by the tool's own children.
delete process.env.CAMEL_TEST_BASE

const checks = []
function check(name, holds, detail) {
    checks.push({ name, holds: Boolean(holds), detail: detail ?? '' })
}

function git(dir, args) {
    return execFileSync('git', ['-C', dir, ...args], { encoding: 'utf8' }).replace(/\n+$/, '')
}

function write(dir, rel, text) {
    const full = path.join(dir, rel)
    fs.mkdirSync(path.dirname(full), { recursive: true })
    fs.writeFileSync(full, text, 'utf8')
}

function commit(dir, note) {
    git(dir, ['add', '-A'])
    git(dir, ['commit', '--quiet', '-m', note])
    return git(dir, ['rev-parse', 'HEAD'])
}

function identity(dir) {
    git(dir, ['config', 'user.name', 'merge-batch slow-reds test'])
    git(dir, ['config', 'user.email', 'merge-batch-slow@example.invalid'])
    git(dir, ['config', 'core.autocrlf', 'false'])
    git(dir, ['config', 'commit.gpgsign', 'false'])
}

const root = fs.mkdtempSync(path.join(os.tmpdir(), 'merge-batch-slow-'))
const remote = path.join(root, 'remote.git')
const maker = path.join(root, 'maker')
const seat = path.join(root, 'seat')
const buildStub = path.join(root, 'stub-build.mjs')
const readStub = path.join(root, 'stub-read.mjs')
const buildLog = path.join(root, 'builds.log')

fs.writeFileSync(buildStub, `import fs from 'node:fs';\nfs.appendFileSync(${JSON.stringify(buildLog)}, 'build\\n');\n`)
// The rows the run "found": the caller's `MB_ROWS`, or one green row. Written where the tool looks
// for its run's summary, in the seat's own `test/results/fetched/` (ignored by the fixture's
// `.gitignore`, as the real tree ignores it).
fs.writeFileSync(
    readStub,
    `import fs from 'node:fs';\n` +
        `import path from 'node:path';\n` +
        `const rows = process.env.MB_ROWS ? JSON.parse(process.env.MB_ROWS) : [{ plan: 'feat.x', plan_path: 'test/plans/feat/x.plan.toml', test: 'one', red: false, tier: 'fast' }];\n` +
        `const dir = path.join(process.cwd(), 'test', 'results', 'fetched', 'run-' + Date.now() + '-' + Math.random().toString(16).slice(2));\n` +
        `fs.mkdirSync(dir, { recursive: true });\n` +
        `fs.writeFileSync(path.join(dir, 'summary.json'), JSON.stringify({ test_timings: rows }));\n`,
)

execFileSync('git', ['init', '--quiet', '--bare', '--initial-branch=integration', remote])
execFileSync('git', ['init', '--quiet', '--initial-branch=integration', maker])
identity(maker)
git(maker, ['remote', 'add', 'origin', remote])

// The seat's selector: one plan for `--list`, "no limit" for `--list-backends`. It answers the
// same way whatever the change is, which is what lets one lane stand for "a change that reaches a
// plan".
write(
    maker,
    'scripts/test.js',
    `const argv = process.argv.slice(2);\n` +
        `if (argv.includes('--list-backends')) { process.stdout.write('(the selection file sets no limit)\\n'); process.exit(0); }\n` +
        `if (argv.includes('--list')) { process.stdout.write('test/plans/feat/x.plan.toml\\n'); process.exit(0); }\n` +
        `process.exit(0);\n`,
)
write(maker, 'scripts/generated-files.json', JSON.stringify({ generated: [] }, null, 4) + '\n')
write(maker, '.gitignore', 'test/results/\n')
// The two tables, each beside the record that makes it stand: the promotion's, and the all-layer
// table whose record says its selection is comparable with the previous reading's.
const promotionTable = 'internal/reports/2026-12-01-promotion-1-reds.tsv'
const dailyTable = 'internal/reports/2026-12-02-daily-all-abc123-reds.tsv'
write(maker, 'internal/reports/2026-12-01-promotion-1.record.json', JSON.stringify({ pushed_develop_sha: '0000000000000000000000000000000000000001' }) + '\n')
write(maker, promotionTable, '# plan\ttest\nfeat.x\tfast_known\n')
write(
    maker,
    'internal/reports/2026-12-02-daily-all-abc123.record.json',
    JSON.stringify({ red_table: '2026-12-02-daily-all-abc123-reds.tsv', comparison: { with: '2026-12-01-daily-all-0000000-reds.tsv', comparable: true } }) + '\n',
)
write(maker, dailyTable, '# plan\ttest\nfeat.x\tslow_known\n')
write(maker, 'test/plans/feat/x.plan.toml', 'id = "feat.x"\ntier = "fast"\n')
write(maker, 'docs/.gitkeep', '')
const root0 = commit(maker, 'the integration tip the lane branched from')

// One lane of code -- an ordinary batch, so it builds and reads -- merged into the same tip each run.
git(maker, ['checkout', '--quiet', '-b', 'lane/code', root0])
write(maker, 'src/thing.cpp', 'int thing() { return 1; }\n')
commit(maker, 'a code change')
git(maker, ['push', '--quiet', 'origin', 'lane/code'])
git(maker, ['checkout', '--quiet', 'integration'])
git(maker, ['push', '--quiet', 'origin', 'integration'])
execFileSync('git', ['clone', '--quiet', '-c', 'core.autocrlf=false', remote, seat])
identity(seat)
git(seat, ['fetch', '--quiet', 'origin', 'lane/code:lane/code'])

function run(rows, extra = []) {
    fs.rmSync(buildLog, { force: true })
    const result = spawnSync(
        process.execPath,
        [tool, '--seat', seat, '--lane', 'lane/code=a code change', '--build', `node "${buildStub}"`, '--read', `node "${readStub}"`, ...extra],
        { encoding: 'utf8', env: { ...process.env, MB_ROWS: JSON.stringify(rows) } },
    )
    const out = `${result.stdout ?? ''}${result.stderr ?? ''}`
    const line = out.split('\n').find((one) => one.startsWith('MERGE_BATCH_RESULT '))
    return { status: result.status ?? -1, out, result: line ? JSON.parse(line.slice('MERGE_BATCH_RESULT '.length)) : null }
}

const recordOf = (tip) => path.join(seat, '.git', 'camel-read', tip)

// --- 1. a fast red and a slow red, both in the table that measures their layer ----------------
const known = run([
    { plan: 'feat.x', plan_path: 'test/plans/feat/x.plan.toml', test: 'fast_known', red: true, tier: 'fast' },
    { plan: 'feat.x', plan_path: 'test/plans/feat/x.plan.toml', test: 'slow_known', red: true, tier: 'slow' },
])
check('a fast red and a slow red, each listed by its own table, are known', known.status === 0, known.out)
check(
    'the reading counts both layers and no new red',
    /2 case\(s\) read, 1 fast red \(baseline 2026-12-01-promotion-1-reds\.tsv[^)]*\), 1 slow red \(baseline 2026-12-02-daily-all-abc123-reds\.tsv, comparable=true\); 0 new/.test(known.out),
    known.out,
)
const knownTip = known.result?.tip ?? ''
const knownRecord = knownTip ? recordOf(knownTip) : ''
const knownText = knownRecord && fs.existsSync(knownRecord) ? fs.readFileSync(knownRecord, 'utf8') : ''
check('a reading with no new red writes the record the hook asks for', knownText !== '', knownRecord || 'no tip')
check(
    'the record says it read both layers',
    /^tier=fast,slow$/m.test(knownText),
    knownText,
)
check(
    'the record names both tables, and the all-layer one as comparable',
    new RegExp('^baseline=.*2026-12-01-promotion-1-reds\\.tsv.*2026-12-02-daily-all-abc123-reds\\.tsv.*comparable=true', 'm').test(knownText),
    knownText,
)
check('the remote integration did not move (no --push given)', git(remote, ['rev-parse', 'integration']) === root0, git(remote, ['rev-parse', 'integration']))

// --- 2. the counterexample: a slow red no table lists ----------------------------------------
// `new_values.sort_rebinding.graph` is a real red of this tree. If it is red here and neither table
// lists it, the batch must refuse -- a slow red is not excused by the fast table's silence.
const fresh = run([{ plan: 'feat.x', plan_path: 'test/plans/feat/x.plan.toml', test: 'new_values.sort_rebinding.graph', red: true, tier: 'slow' }])
check('a slow red in no table refuses the batch (exit 5)', fresh.status === 5, `${fresh.status}: ${fresh.out}`)
check('the refusal names the new red', /new red {2}feat\.x {2}new_values\.sort_rebinding\.graph/.test(fresh.out), fresh.out)
check('nothing is pushed for it', fresh.result?.pushed === false && git(remote, ['rev-parse', 'integration']) === root0, fresh.out)
const freshTip = fresh.result?.tip ?? ''
check('no reading record is written for a refused reading', freshTip === '' || !fs.existsSync(recordOf(freshTip)), freshTip)

// --- 3. the same known slow red, with no all-layer table in the tip ---------------------------
// "No table" is not "no baseline to worry about": the red is new again, and the refusal names the
// missing baseline and says what to run. This is the shape of a day whose daily-all reading has not
// run yet.
git(maker, ['checkout', '--quiet', 'integration'])
git(maker, ['rm', '--quiet', dailyTable, 'internal/reports/2026-12-02-daily-all-abc123.record.json'])
commit(maker, 'the all-layer table of the day is not there yet')
git(maker, ['push', '--quiet', 'origin', 'integration'])
git(seat, ['fetch', '--quiet', 'origin', 'integration:integration'])
const noTable = run([{ plan: 'feat.x', plan_path: 'test/plans/feat/x.plan.toml', test: 'slow_known', red: true, tier: 'slow' }])
check('a known slow red with no all-layer table is new (exit 5)', noTable.status === 5, `${noTable.status}: ${noTable.out}`)
check('the refusal names the missing all-layer baseline', /no all-layer baseline: .*comparison\.comparable/.test(noTable.out), noTable.out)
check('the refusal says the daily-all reading has to run first', /daily-all reading first/.test(noTable.out), noTable.out)
check('the fast table does not excuse a slow red', /new red {2}feat\.x {2}slow_known/.test(noTable.out), noTable.out)

fs.rmSync(root, { recursive: true, force: true })

const failed = checks.filter((one) => !one.holds)
for (const one of failed) {
    console.log(`FAIL  ${one.name}`)
    console.log(`      ${one.detail.split('\n').filter(Boolean).slice(0, 12).join('\n      ')}`)
}
console.log(`merge-batch-slow-reds: ${checks.length} checks, ${failed.length} failed`)
process.exit(failed.length === 0 ? 0 : 1)
