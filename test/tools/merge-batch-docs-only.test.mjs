// Copyright (c) the OpenCML Organization
// SPDX-License-Identifier: MIT

/**
 * `scripts/merge-batch.mjs` over a throwaway remote, for the shape of a batch that changes only pages
 * and internal records: it lands as a documentation merge, builds nothing and reads no plan. Before
 * this path existed such a batch was scheduled a reading because its files reach
 * `reachesCases`/`reachesMachinery`, the selector named plans whose cases are another layer, the
 * fast run started nothing, and the batch ended at `plan run exit 2` with nothing pushed.
 *
 * Four lanes, one batch each, so what the run did is readable one lane at a time:
 *
 *   the pages lane   a page under docs/                -> docs-only: exit 0, no build, no plan run,
 *                                                     no reading line on the merge, and the push
 *                                                     lands it;
 *   the records lane the reports tree only             -> same;
 *   the mixed lane   a page under docs/ + a `thing.cpp` under the fixture's `src/` -> still an ordinary batch: it builds, so
 *                                                     the page in it does not hide the code;
 *   the plan lane    a plan (`x.plan.toml`) in the fixture -> not the documentation path; a plan is
 *                                                     nothing a build reads or runs, so it is not
 *                                                     compiled either (its own case in the build
 *                                                     decision's test).
 *
 *   the refused lane a plan with a field finding + a source -> refused by the plan-field check before
 *                                                     the build, with the lane named.
 *
 * Nothing is read on this path at all -- the merge seat builds and does not read, and the push hook
 * asks a merge for a build record rather than for a `Lane-Reading` line -- so what this file asserts
 * about a reading is that none is written and none is run.
 *
 * A pure `benchmarks/` batch is the same shape of question and is left to `feat/benchmarks`'s own
 * plans; what is asserted here is the rule, not that directory.
 *
 * The build is a stub: it records a line. The seat's selector is a stub too (`scripts/test.js`),
 * answering one plan for `--list` and "no limit" for `--list-backends`: what the tool does with the
 * answer is what this file measures.
 *
 * Exit: 0 when every check holds, 1 when one does not.
 */
import './git-env.mjs';
import fs from 'node:fs'
import os from 'node:os'
import path from 'node:path'
import { execFileSync, spawnSync } from '../../scripts/lib/child-process.mjs'
import { fileURLToPath } from 'node:url'

const here = path.dirname(fileURLToPath(import.meta.url))
// The tool to run: this tree's, unless `MERGE_BATCH_TOOL` names another one. The same fixture then
// answers "what did the tool do before this path existed", which is how the change's own before/after
// reading was taken (point it at a copy of the older `scripts/merge-batch.mjs`).
const tool = process.env.MERGE_BATCH_TOOL ? path.resolve(process.env.MERGE_BATCH_TOOL) : path.resolve(here, '..', '..', 'scripts', 'merge-batch.mjs')

// A `CAMEL_TEST_BASE` from the caller's environment would be inherited by the selector stub's own
// children -- there are none here, but the tool asks `--changed` about this scratch repository, and a
// caller's base would make that answer about a tree this fixture never had.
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
    git(dir, ['config', 'user.name', 'merge-batch docs-only test'])
    git(dir, ['config', 'user.email', 'merge-batch-docs@example.invalid'])
    git(dir, ['config', 'core.autocrlf', 'false'])
    git(dir, ['config', 'commit.gpgsign', 'false'])
}

const root = fs.mkdtempSync(path.join(os.tmpdir(), 'merge-batch-docs-'))
const remote = path.join(root, 'remote.git')
const maker = path.join(root, 'maker')
const seat = path.join(root, 'seat')
const buildStub = path.join(root, 'stub-build.mjs')
const buildLog = path.join(root, 'builds.log')

fs.writeFileSync(buildStub, `import fs from 'node:fs';\nfs.appendFileSync(${JSON.stringify(buildLog)}, 'build\\n');\n`)

execFileSync('git', ['init', '--quiet', '--bare', '--initial-branch=integration', remote])
execFileSync('git', ['init', '--quiet', '--initial-branch=integration', maker])
identity(maker)
git(maker, ['remote', 'add', 'origin', remote])

// The seat's selector and its generated-file list: the fixture's own, so the tool runs the answers
// this file wrote and not the real plan tree's.
write(
    maker,
    'scripts/test.js',
    `const argv = process.argv.slice(2);\n` +
        `if (argv.includes('--list-backends')) { process.stdout.write('(the selection file sets no limit)\\n'); process.exit(0); }\n` +
        `if (argv.includes('--list')) { process.stdout.write('test/plans/feat/x.plan.toml\\n'); process.exit(0); }\n` +
        `process.exit(0);\n`,
)
write(maker, 'scripts/generated-files.json', JSON.stringify({ generated: [] }, null, 4) + '\n')
// The entry points a build runs: a scope that cannot read them sends every batch to a build.
for (const entry of ['scripts/build.js', 'scripts/collect-out.js', 'scripts/diagnostics-catalog.mjs']) write(maker, entry, 'export {}\n')
write(maker, '.gitignore', 'test/results/\n')
// The plan-field check, in the two lines the tool reads: a finding for each plan that says it is one.
write(
    maker,
    'test/tools/check-plan-fields.mjs',
    `import fs from 'node:fs'\nimport path from 'node:path'\n` +
        `const root = process.argv[process.argv.indexOf('--root') + 1]\n` +
        `const dir = path.join(root, 'test/plans/feat')\n` +
        `const found = (fs.existsSync(dir) ? fs.readdirSync(dir) : []).filter((name) => fs.readFileSync(path.join(dir, name), 'utf8').includes('no-kind'))\n` +
        `console.log('plan-fields fields=1')\n` +
        `for (const name of found) console.log('plan-field test/plans/feat/' + name + ':1 the entry has no kind')\n`,
)
write(maker, 'internal/reports/2026-12-01-promotion-1.record.json', JSON.stringify({ pushed_develop_sha: '0000000000000000000000000000000000000001' }) + '\n')
write(maker, 'internal/reports/2026-12-01-promotion-1-reds.tsv', '# plan\ttest\n')
write(maker, 'docs/.gitkeep', '')
write(maker, 'internal/collab/README.md', 'the lanes\n')
const root0 = commit(maker, 'the integration tip the lanes branched from')

function lane(name, files, note) {
    git(maker, ['checkout', '--quiet', '-b', name, root0])
    for (const [rel, text] of Object.entries(files)) write(maker, rel, text)
    commit(maker, note)
    git(maker, ['push', '--quiet', 'origin', name])
}

lane('lane/pages', { 'docs/page.md': '# a page\n' }, 'add a page')
lane('lane/records', { 'internal/reports/2026-12-01-note.md': '# a note\n' }, 'add a report')
lane('lane/mixed', { 'docs/more.md': '# more\n', 'src/thing.cpp': 'int thing() { return 1; }\n' }, 'a page and some code')
lane('lane/refused', { 'test/plans/feat/y.plan.toml': 'id = "feat.y" # no-kind\n', 'src/other.cpp': 'int other() { return 2; }\n' }, 'a plan with a missing field and some code')
lane('lane/plan', { 'test/plans/feat/x.plan.toml': 'id = "feat.x"\ntier = "fast"\n' }, 'a plan')

git(maker, ['checkout', '--quiet', 'integration'])
git(maker, ['push', '--quiet', 'origin', 'integration'])
execFileSync('git', ['clone', '--quiet', '-c', 'core.autocrlf=false', remote, seat])
identity(seat)
for (const name of ['lane/pages', 'lane/records', 'lane/mixed', 'lane/plan', 'lane/refused']) git(seat, ['fetch', '--quiet', 'origin', `${name}:${name}`])

function run(laneName, extra = []) {
    fs.rmSync(buildLog, { force: true })
    const result = spawnSync(
        process.execPath,
        [tool, '--seat', seat, '--lane', laneName, '--build', `node "${buildStub}"`, ...extra],
        { encoding: 'utf8' },
    )
    const out = `${result.stdout ?? ''}${result.stderr ?? ''}`
    const line = out.split('\n').find((one) => one.startsWith('MERGE_BATCH_RESULT '))
    const log = (file) => (fs.existsSync(file) ? fs.readFileSync(file, 'utf8').split('\n').filter(Boolean).length : 0)
    return { status: result.status ?? -1, out, result: line ? JSON.parse(line.slice('MERGE_BATCH_RESULT '.length)) : null, builds: log(buildLog) }
}

const trailerOf = (tip) => (tip ? git(seat, ['log', '-n', '1', '--format=%(trailers:key=Lane-Reading,valueonly)', tip]).trim() : '')
const messageOf = (tip) => (tip ? git(seat, ['log', '-n', '1', '--format=%B', tip]) : 'no tip')

// --- a page only: a documentation merge, no build and no reading, pushed -------------------------
const pages = run('lane/pages', ['--push'])
check('a docs-only batch finishes with exit 0 and pushes', pages.status === 0 && pages.result?.pushed === true, pages.out)
check('it builds nothing', pages.builds === 0 && pages.result?.builds === 0, `${pages.builds} build(s): ${pages.out}`)
check('it says the batch changes only pages and internal records', /the batch changes only pages and internal records/.test(pages.out), pages.out)
const pagesTip = pages.result?.tip ? git(seat, ['rev-parse', pages.result.tip]) : ''
check('its merge carries no Lane-Reading line', pagesTip !== '' && trailerOf(pagesTip) === '', messageOf(pagesTip))
check(
    'the remote integration moved to it',
    pagesTip !== '' && git(remote, ['rev-parse', 'integration']) === pagesTip,
    git(remote, ['rev-parse', 'integration']),
)

// --- internal records only: the same path ------------------------------------------------
const records = run('lane/records', ['--push'])
check('an internal-records-only batch is a documentation merge too', records.status === 0 && records.result?.pushed === true && records.builds === 0, records.out)
const recordsTip = records.result?.tip ? git(seat, ['rev-parse', records.result.tip]) : ''
check('its merge carries no Lane-Reading line either', recordsTip !== '' && trailerOf(recordsTip) === '', messageOf(recordsTip))

// --- a page and some code: still an ordinary batch -------------------------------------------
// The `src/` file is what keeps it out of the documentation path: an ordinary batch builds, and the
// page in the batch does not hide the code.
const mixed = run('lane/mixed')
check('a batch with a src/ file is not the documentation path', !/landing it as a documentation merge/.test(mixed.out), mixed.out)
check('it builds', mixed.builds > 0 && (mixed.result?.builds ?? 0) > 0, `${mixed.builds} build(s): ${mixed.out}`)
check('it finishes with exit 0 without pushing (no --push given)', mixed.status === 0 && mixed.result?.pushed === false, mixed.out)
check('its merge carries no Lane-Reading line', mixed.result?.tip && trailerOf(mixed.result.tip) === '', messageOf(mixed.result?.tip))

// --- a plan only: not the documentation path, and compiled only if a build could see it --------
// A plan is nothing a build reads or runs, so this batch is not compiled either -- and it is still
// not a documentation merge: the two paths say different things about why nothing was built.
const plan = run('lane/plan')
check('a batch that changes a plan is not the documentation path', !/landing it as a documentation merge/.test(plan.out), plan.out)
check('it is not compiled either, and says so', plan.builds === 0 && plan.status === 0 && /no compile:/.test(plan.out), `${plan.builds} build(s): ${plan.out}`)

check('a clean plan is asked of the plan-field check', /check-plan-fields\.mjs: 0 finding\(s\)/.test(plan.out), plan.out)

// --- a plan the plan-field check refuses, beside a source: refused before the build -----------------
const refused = run('lane/refused')
check('a plan-field finding refuses the batch', refused.status === 2 && /the entry has no kind/.test(refused.out), refused.out)
check('nothing was built for it', refused.builds === 0, `${refused.builds} build(s): ${refused.out}`)
check('the lane that brought it is named', refused.result?.attribution?.firstFailingLane === 'lane/refused', JSON.stringify(refused.result))

fs.rmSync(root, { recursive: true, force: true })

const failed = checks.filter((one) => !one.holds)
for (const one of failed) {
    console.log(`FAIL  ${one.name}`)
    console.log(`      ${one.detail.split('\n').filter(Boolean).slice(0, 8).join('\n      ')}`)
}
console.log(`merge-batch-docs-only: ${checks.length} checks, ${failed.length} failed`)
process.exit(failed.length === 0 ? 0 : 1)