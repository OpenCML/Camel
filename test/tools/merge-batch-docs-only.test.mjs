// Copyright (c) the OpenCML Organization
// SPDX-License-Identifier: MIT

/**
 * `scripts/merge-batch.mjs` over a throwaway remote, for the shape of a batch that changes only pages
 * and internal records: it lands as a documentation merge (`Lane-Reading: docs-only`), builds nothing
 * and reads no plan. Before this path existed such a batch was scheduled a reading because its files
 * reach `reachesCases`/`reachesMachinery`, the selector named plans whose cases are another layer, the
 * fast run started nothing, and the batch ended at `plan run exit 2` with nothing pushed.
 *
 * Four lanes, one batch each, so what the run did is readable one lane at a time:
 *
 *   the pages lane   a page under docs/                -> docs-only: exit 0, `docs-only` trailer, no
 *                                                     build, no plan run, and the push lands it;
 *   the records lane the reports tree only      -> same;
 *   the mixed lane   a page under docs/ + `src/thing.cpp` -> still an ordinary batch: it builds and reads
 *                                                     (the build stub's log has a line, the read stub
 *                                                     ran), so the page in it does not hide the code;
 *   the plan lane    `test/plans/feat/x.plan.toml`     -> still an ordinary batch.
 *
 * A pure `benchmarks/` batch is the same shape of question for the reading and is left to
 * `feat/benchmarks`'s own plans; what is asserted here is the rule, not that directory.
 *
 * The build and the read are stubs: the build records a line, the read records a line and leaves a
 * `summary.json` where the tool looks for its run (`test/results/fetched/<run>/summary.json`), with
 * one green row of the fast layer, so an ordinary batch runs to a reading. The seat's selector is a
 * stub too (`scripts/test.js`), answering one plan for `--list` and "no limit" for `--list-backends`:
 * what the tool does with the answer is what this file measures.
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
// The tool to run: this tree's, unless `MERGE_BATCH_TOOL` names another one. The same fixture then
// answers "what did the tool do before this path existed", which is how the change's own before/after
// reading was taken (point it at a copy of the older `scripts/merge-batch.mjs`).
const tool = process.env.MERGE_BATCH_TOOL ? path.resolve(process.env.MERGE_BATCH_TOOL) : path.resolve(here, '..', '..', 'scripts', 'merge-batch.mjs')
// How the read stub answers. `ok` is an ordinary reading; `nothing` is the shape a fast run of a plan
// whose cases are all another layer takes -- `[tier] fast: 0 plan file(s)` and exit 2 -- which is what
// a batch of pages and records used to meet.
const readNothing = process.env.MB_READ_MODE === 'nothing'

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
const readStub = path.join(root, 'stub-read.mjs')
const buildLog = path.join(root, 'builds.log')
const readLog = path.join(root, 'reads.log')

fs.writeFileSync(buildStub, `import fs from 'node:fs';\nfs.appendFileSync(${JSON.stringify(buildLog)}, 'build\\n');\n`)
fs.writeFileSync(
    readStub,
    `import fs from 'node:fs';\nimport path from 'node:path';\n` +
        `fs.appendFileSync(${JSON.stringify(readLog)}, 'read\\n');\n` +
        (readNothing ? `process.stderr.write('[tier] fast: 0 plan file(s)\\n');\nprocess.exit(2);\n` : ``) +
        `const dir = path.join(process.cwd(), 'test', 'results', 'fetched', 'run-' + Date.now());\n` +
        `fs.mkdirSync(dir, { recursive: true });\n` +
        `fs.writeFileSync(path.join(dir, 'summary.json'), JSON.stringify({ test_timings: [` +
        `{ plan: 'test/plans/feat/x.plan.toml', plan_path: 'test/plans/feat/x.plan.toml', test: 'one', red: false, tier: 'fast' }` +
        `] }));\n`,
)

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
write(maker, '.gitignore', 'test/results/\n')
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
lane('lane/plan', { 'test/plans/feat/x.plan.toml': 'id = "feat.x"\ntier = "fast"\n' }, 'a plan')

git(maker, ['checkout', '--quiet', 'integration'])
git(maker, ['push', '--quiet', 'origin', 'integration'])
execFileSync('git', ['clone', '--quiet', '-c', 'core.autocrlf=false', remote, seat])
identity(seat)
for (const name of ['lane/pages', 'lane/records', 'lane/mixed', 'lane/plan']) git(seat, ['fetch', '--quiet', 'origin', `${name}:${name}`])

function run(laneName, reading, extra = []) {
    fs.rmSync(buildLog, { force: true })
    fs.rmSync(readLog, { force: true })
    const result = spawnSync(
        process.execPath,
        [tool, '--seat', seat, '--lane', `${laneName}=${reading}`, '--build', `node "${buildStub}"`, '--read', `node "${readStub}"`, ...extra],
        { encoding: 'utf8' },
    )
    const out = `${result.stdout ?? ''}${result.stderr ?? ''}`
    const line = out.split('\n').find((one) => one.startsWith('MERGE_BATCH_RESULT '))
    const log = (file) => (fs.existsSync(file) ? fs.readFileSync(file, 'utf8').split('\n').filter(Boolean).length : 0)
    return { status: result.status ?? -1, out, result: line ? JSON.parse(line.slice('MERGE_BATCH_RESULT '.length)) : null, builds: log(buildLog), reads: log(readLog) }
}

// --- a page only: a documentation merge, no build and no reading, pushed -------------------------
const pages = run('lane/pages', 'adds docs/page.md', ['--push'])
check('a docs-only batch finishes with exit 0 and pushes', pages.status === 0 && pages.result?.pushed === true, pages.out)
check('it builds nothing', pages.builds === 0 && pages.result?.builds === 0, `${pages.builds} build(s): ${pages.out}`)
check('it reads nothing', pages.reads === 0 && /not needed \(pages and internal records only/.test(pages.out), pages.out)
const pagesTip = pages.result?.tip ? git(seat, ['rev-parse', pages.result.tip]) : ''
check(
    'its merge carries Lane-Reading: docs-only, not the lane line',
    pagesTip !== '' && git(seat, ['log', '-n', '1', '--format=%(trailers:key=Lane-Reading,valueonly)', pagesTip]).trim() === 'docs-only',
    pagesTip === '' ? 'no tip' : git(seat, ['log', '-n', '1', '--format=%B', pagesTip]),
)
check(
    'the remote integration moved to it',
    pagesTip !== '' && git(remote, ['rev-parse', 'integration']) === pagesTip,
    git(remote, ['rev-parse', 'integration']),
)

// --- internal records only: the same path ------------------------------------------------
const records = run('lane/records', 'adds internal/reports/2026-12-01-note.md', ['--push'])
check('an internal-records-only batch is a documentation merge too', records.status === 0 && records.result?.pushed === true && records.builds === 0 && records.reads === 0, records.out)
const recordsTip = records.result?.tip ? git(seat, ['rev-parse', records.result.tip]) : ''
check(
    'its merge carries Lane-Reading: docs-only',
    recordsTip !== '' && git(seat, ['log', '-n', '1', '--format=%(trailers:key=Lane-Reading,valueonly)', recordsTip]).trim() === 'docs-only',
    recordsTip === '' ? 'no tip' : git(seat, ['log', '-n', '1', '--format=%B', recordsTip]),
)

// --- a page and some code: still an ordinary batch -------------------------------------------
// The `src/` file is what keeps it out of the documentation path; the build and the reading are the
// ones every batch of that shape gets, so the page in the batch does not hide the code. These two
// sections need a reading that runs to an answer, so they are read only in `ok` mode: in `nothing`
// mode the read stub answers like a fast run of another layer's plan, which is the shape the
// documentation path exists for and which an ordinary batch is right to stop on.
if (!readNothing) {
    const mixed = run('lane/mixed', 'a page and src/thing.cpp')
    check('a batch with a src/ file is not the documentation path', !/landing it as a documentation merge/.test(mixed.out), mixed.out)
    check('it builds', mixed.builds > 0 && (mixed.result?.builds ?? 0) > 0, `${mixed.builds} build(s): ${mixed.out}`)
    check('it reads the touched plan', mixed.reads === 1 && /1 case\(s\) read, 0 fast red .*0 slow red .*0 new/.test(mixed.out), mixed.out)
    check('it finishes with exit 0 without pushing (no --push given)', mixed.status === 0 && mixed.result?.pushed === false, mixed.out)
    check(
        'its merge carries the lane reading, not docs-only',
        mixed.result?.tip && git(seat, ['log', '-n', '1', '--format=%(trailers:key=Lane-Reading,valueonly)', mixed.result.tip]).trim() === 'a page and src/thing.cpp',
        mixed.result?.tip ? git(seat, ['log', '-n', '1', '--format=%B', mixed.result.tip]) : 'no tip',
    )

    // --- a plan only: still an ordinary batch -----------------------------------------------------
    const plan = run('lane/plan', 'adds a plan')
    check('a batch that changes a plan is not the documentation path', !/landing it as a documentation merge/.test(plan.out), plan.out)
    check('it builds and reads too', plan.builds > 0 && plan.reads === 1 && plan.status === 0, `${plan.builds} build(s), ${plan.reads} read(s): ${plan.out}`)
}

fs.rmSync(root, { recursive: true, force: true })

const failed = checks.filter((one) => !one.holds)
for (const one of failed) {
    console.log(`FAIL  ${one.name}`)
    console.log(`      ${one.detail.split('\n').filter(Boolean).slice(0, 8).join('\n      ')}`)
}
console.log(`merge-batch-docs-only: ${checks.length} checks, ${failed.length} failed`)
process.exit(failed.length === 0 ? 0 : 1)
