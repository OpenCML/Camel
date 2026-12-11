// Copyright (c) the OpenCML Organization
// SPDX-License-Identifier: MIT

/**
 * `scripts/merge-batch.mjs` over a throwaway remote, for generated-file entries that share one check
 * command and one regenerate command (as the registrations tables do): on one tree the command runs
 * once for the whole group, and a stale group is regenerated once.
 *
 * The fixture has three entries whose check is one script that compares all three files with a listing
 * of `data/`; the script appends each call to a log, which the test counts.
 *
 *   the stale lane  adds a data file and leaves the tables alone -> every check call is one printed
 *                                                                   group line naming all three files, and
 *                                                                   the regenerate ran once;
 *   the fresh lane  adds a data file and the tables with it      -> the checks pass, no regenerate.
 *
 * Exit: 0 when every check holds, 1 when one does not.
 */
import './git-env.mjs'
import fs from 'node:fs'
import os from 'node:os'
import path from 'node:path'
import { execFileSync, spawnSync } from '../../scripts/lib/child-process.mjs'
import { fileURLToPath } from 'node:url'

const here = path.dirname(fileURLToPath(import.meta.url))
const tool = process.env.MERGE_BATCH_TOOL ? path.resolve(process.env.MERGE_BATCH_TOOL) : path.resolve(here, '..', '..', 'scripts', 'merge-batch.mjs')
delete process.env.CAMEL_TEST_BASE

const checks = []
const check = (name, holds, detail) => checks.push({ name, holds: Boolean(holds), detail: detail ?? '' })
const git = (dir, args) => execFileSync('git', ['-C', dir, ...args], { encoding: 'utf8' }).replace(/\n+$/, '')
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
    git(dir, ['config', 'user.name', 'merge-batch shared-check test'])
    git(dir, ['config', 'user.email', 'merge-batch-shared@example.invalid'])
    git(dir, ['config', 'core.autocrlf', 'false'])
    git(dir, ['config', 'commit.gpgsign', 'false'])
}

const root = fs.mkdtempSync(path.join(os.tmpdir(), 'merge-batch-shared-'))
const remote = path.join(root, 'remote.git')
const maker = path.join(root, 'maker')
const seat = path.join(root, 'seat')
const buildStub = path.join(root, 'stub-build.mjs')
const callLog = path.join(root, 'calls.log')
fs.writeFileSync(buildStub, '')
process.env.SHARED_CALL_LOG = callLog

execFileSync('git', ['init', '--quiet', '--bare', '--initial-branch=integration', remote])
execFileSync('git', ['init', '--quiet', '--initial-branch=integration', maker])
identity(maker)
git(maker, ['remote', 'add', 'origin', remote])

write(maker, 'scripts/test.js', `const a = process.argv.slice(2);\nif (a.includes('--list-backends')) process.stdout.write('(the selection file sets no limit)\\n');\nelse if (a.includes('--list')) process.stdout.write('test/plans/feat/x.plan.toml\\n');\nprocess.exit(0);\n`)
// One script writes (or, with --check, compares) all three tables, and logs the call.
write(
    maker,
    'scripts/tables.mjs',
    `import fs from 'node:fs';\n` +
        `const check = process.argv.includes('--check');\n` +
        `fs.appendFileSync(process.env.SHARED_CALL_LOG, (check ? 'check' : 'regenerate') + '\\n');\n` +
        `const want = fs.readdirSync('data').sort().join('\\n') + '\\n';\n` +
        `const files = ['gen/a.txt', 'gen/b.txt', 'gen/c.txt'];\n` +
        `if (check) process.exit(files.every((f) => fs.existsSync(f) && fs.readFileSync(f, 'utf8') === want) ? 0 : 1);\n` +
        `fs.mkdirSync('gen', { recursive: true });\nfor (const f of files) fs.writeFileSync(f, want);\n`,
)
write(
    maker,
    'scripts/generated-files.json',
    JSON.stringify(
        {
            generated: ['a', 'b', 'c'].map((name) => ({ file: `gen/${name}.txt`, regenerate: 'node scripts/tables.mjs', check: 'node scripts/tables.mjs --check', inputs: ['data/**'] })),
        },
        null,
        4,
    ) + '\n',
)
write(maker, '.gitignore', 'test/results/\n')
write(maker, 'data/a.txt', 'a\n')
for (const name of ['a', 'b', 'c']) write(maker, `gen/${name}.txt`, 'a.txt\n')
const root0 = commit(maker, 'the integration tip the lanes branched from')

function lane(name, files, note) {
    git(maker, ['checkout', '--quiet', '-b', name, root0])
    for (const [rel, text] of Object.entries(files)) write(maker, rel, text)
    commit(maker, note)
    git(maker, ['push', '--quiet', 'origin', name])
}
lane('lane/stale', { 'data/b.txt': 'b\n' }, 'add a data file and leave the tables alone')
git(maker, ['checkout', '--quiet', 'integration'])
git(maker, ['push', '--quiet', 'origin', 'integration'])
execFileSync('git', ['clone', '--quiet', '-c', 'core.autocrlf=false', remote, seat])
identity(seat)
git(seat, ['fetch', '--quiet', 'origin', 'lane/stale:lane/stale'])

function run(laneName) {
    fs.rmSync(callLog, { force: true })
    const result = spawnSync(process.execPath, [tool, '--seat', seat, '--lane', laneName, '--build', `node "${buildStub}"`, '--push'], { encoding: 'utf8' })
    const out = `${result.stdout ?? ''}${result.stderr ?? ''}`
    const calls = fs.existsSync(callLog) ? fs.readFileSync(callLog, 'utf8').split('\n').filter(Boolean) : []
    const groupLines = (what) => out.split('\n').filter((one) => new RegExp(`^merge-batch: ${what} node scripts/tables\\.mjs.* \\(3 files: gen/a\\.txt, gen/b\\.txt, gen/c\\.txt\\)$`).test(one))
    return { status: result.status ?? -1, out, checks: calls.filter((one) => one === 'check').length, regenerates: calls.filter((one) => one === 'regenerate').length, checkLines: groupLines('check').length, regenerateLines: groupLines('regenerate').length }
}

const stale = run('lane/stale')
check('stale lane: the batch finishes with exit 0', stale.status === 0, stale.out)
check('stale lane: the three entries are one check call per printed group line', stale.checks > 0 && stale.checks === stale.checkLines, `${stale.checks} calls, ${stale.checkLines} lines\n${stale.out}`)
check('stale lane: a group is checked once per tree (two trees at most) and once after its regenerate', stale.checks <= 3, `${stale.checks} calls\n${stale.out}`)
check('stale lane: the shared regenerate ran once', stale.regenerates === 1 && stale.regenerateLines === 1, `${stale.regenerates} calls, ${stale.regenerateLines} lines\n${stale.out}`)

// A lane that brings its tables with it: the checks pass and nothing is regenerated.
git(maker, ['fetch', '--quiet', 'origin', 'integration'])
git(maker, ['checkout', '--quiet', '-b', 'lane/fresh', 'origin/integration'])
write(maker, 'data/c.txt', 'c\n')
const names = fs.readdirSync(path.join(maker, 'data')).sort().join('\n') + '\n'
for (const name of ['a', 'b', 'c']) write(maker, `gen/${name}.txt`, names)
commit(maker, 'add a data file and its tables')
git(maker, ['push', '--quiet', 'origin', 'lane/fresh'])
git(seat, ['fetch', '--quiet', 'origin', 'lane/fresh:lane/fresh'])
const fresh = run('lane/fresh')
check('fresh lane: the batch finishes with exit 0', fresh.status === 0, fresh.out)
check('fresh lane: one check call per printed group line and no regenerate', fresh.checks > 0 && fresh.checks === fresh.checkLines && fresh.regenerates === 0, `${fresh.checks} calls, ${fresh.checkLines} lines, ${fresh.regenerates} regenerates\n${fresh.out}`)

fs.rmSync(root, { recursive: true, force: true })
const failed = checks.filter((one) => !one.holds)
for (const one of failed) {
    console.log(`FAIL  ${one.name}`)
    console.log(`      ${one.detail.split('\n').filter(Boolean).slice(0, 14).join('\n      ')}`)
}
console.log(`merge-batch-shared-check: ${checks.length} checks, ${failed.length} failed`)
process.exit(failed.length === 0 ? 0 : 1)
