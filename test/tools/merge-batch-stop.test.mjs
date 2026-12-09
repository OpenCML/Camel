// Copyright (c) the OpenCML Organization
// SPDX-License-Identifier: MIT

/**
 * `scripts/merge-batch.mjs` over a throwaway remote, for the stop file: `.merge-batch-stop` in the
 * seat's root, looked for at every stage boundary of a run.
 *
 * When the file is there the run says where it stopped, puts the seat back on the commit the run
 * started from with nothing else in it, deletes the file, pushes nothing and exits 9. The file is
 * made at three different moments so that each boundary is the one that stops:
 *
 *   before the run starts   -> the first boundary, before the build (nothing was built);
 *   by the build            -> before the generated-file step (the build ran, the step did not);
 *   by the second run of the generated file's check (the step runs it once, the gate on the tree to
 *   push runs it again)     -> before the push (everything ran, the push did not start).
 *
 * The fixture has no host entry, so it needs no `pwsh`. A run without the file is the control: it
 * pushes.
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
    git(dir, ['config', 'user.name', 'merge-batch stop test'])
    git(dir, ['config', 'user.email', 'merge-batch-stop@example.invalid'])
    git(dir, ['config', 'core.autocrlf', 'false'])
    git(dir, ['config', 'commit.gpgsign', 'false'])
}

const root = fs.mkdtempSync(path.join(os.tmpdir(), 'merge-batch-stop-'))
const remote = path.join(root, 'remote.git')
const maker = path.join(root, 'maker')
const seat = path.join(root, 'seat')
const buildStub = path.join(root, 'stub-build.mjs')
const buildLog = path.join(root, 'builds.log')
const stopFile = path.join(seat, '.merge-batch-stop')
// What the stubs read: which moment makes the stop file in this run.
const modeFile = path.join(root, 'mode')
const checkCount = path.join(root, 'check-count')

fs.writeFileSync(
    buildStub,
    [
        "import fs from 'node:fs';",
        `fs.appendFileSync(${JSON.stringify(buildLog)}, 'build\\n');`,
        `if (fs.readFileSync(${JSON.stringify(modeFile)}, 'utf8') === 'build') fs.writeFileSync(${JSON.stringify(stopFile)}, 'stop\\n');`,
        '',
    ].join('\n'),
)

execFileSync('git', ['init', '--quiet', '--bare', '--initial-branch=integration', remote])
execFileSync('git', ['init', '--quiet', '--initial-branch=integration', maker])
identity(maker)
git(maker, ['remote', 'add', 'origin', remote])

// The generated file's check: it passes, counts its runs, and on the second one makes the stop file.
write(
    maker,
    'scripts/work.mjs',
    [
        "import fs from 'node:fs';",
        `const mode = fs.readFileSync(${JSON.stringify(modeFile)}, 'utf8');`,
        `const seen = (fs.existsSync(${JSON.stringify(checkCount)}) ? Number(fs.readFileSync(${JSON.stringify(checkCount)}, 'utf8')) : 0) + 1;`,
        `fs.writeFileSync(${JSON.stringify(checkCount)}, String(seen));`,
        `if (mode === 'late' && seen === 2) fs.writeFileSync(${JSON.stringify(stopFile)}, 'stop\\n');`,
        'process.exit(0);',
        '',
    ].join('\n'),
)
write(
    maker,
    'scripts/generated-files.json',
    JSON.stringify({ generated: [{ file: 'gen/out.txt', regenerate: 'node scripts/work.mjs', check: 'node scripts/work.mjs' }] }, null, 4) + '\n',
)
write(maker, 'gen/out.txt', 'generated\n')
write(maker, '.gitignore', 'test/results/\n')
const root0 = commit(maker, 'the integration tip the lanes branched from')

function lane(name, files, note) {
    git(maker, ['checkout', '--quiet', '-b', name, root0])
    for (const [rel, text] of Object.entries(files)) write(maker, rel, text)
    commit(maker, note)
    git(maker, ['push', '--quiet', 'origin', name])
}
lane('topic/one', { 'src/one.txt': 'one\n' }, 'add the first lane')
lane('topic/two', { 'src/two.txt': 'two\n' }, 'add the second lane')
git(maker, ['checkout', '--quiet', 'integration'])
git(maker, ['push', '--quiet', 'origin', 'integration'])
execFileSync('git', ['clone', '--quiet', '-c', 'core.autocrlf=false', remote, seat])
identity(seat)
for (const name of ['topic/one', 'topic/two']) git(seat, ['fetch', '--quiet', 'origin', `${name}:${name}`])

const lanesFile = path.join(root, 'lanes.json')
fs.writeFileSync(lanesFile, JSON.stringify([{ branch: 'topic/one' }, { branch: 'topic/two' }]))

function run(mode) {
    fs.rmSync(buildLog, { force: true })
    fs.rmSync(checkCount, { force: true })
    fs.writeFileSync(modeFile, mode)
    const result = spawnSync(process.execPath, [tool, '--seat', seat, '--lanes', lanesFile, '--build', `node "${buildStub}"`, '--push'], {
        encoding: 'utf8',
        maxBuffer: 256 * 1024 * 1024,
    })
    return {
        status: result.status ?? -1,
        out: `${result.stdout ?? ''}${result.stderr ?? ''}`,
        builds: fs.existsSync(buildLog) ? fs.readFileSync(buildLog, 'utf8').split('\n').filter(Boolean).length : 0,
    }
}

const remoteTip = () => git(remote, ['rev-parse', 'integration'])

function stopped(label, mode, stage, expectBuilds, beforeRun) {
    const tipBefore = remoteTip()
    const startAt = git(seat, ['rev-parse', 'HEAD'])
    if (beforeRun) beforeRun()
    const done = run(mode)
    check(`${label}: exits 9`, done.status === 9, done.out)
    check(`${label}: says it stopped before ${stage} and that nothing was pushed`, done.out.includes(`merge-batch: stop requested (.merge-batch-stop); stopping before ${stage}; nothing was pushed`), done.out)
    check(`${label}: nothing was pushed`, remoteTip() === tipBefore, `${tipBefore} -> ${remoteTip()}`)
    check(`${label}: the seat is back on the commit the run started from, with nothing else in it`, git(seat, ['rev-parse', 'HEAD']) === startAt && git(seat, ['status', '--porcelain', '--untracked-files=all']) === '', `${git(seat, ['rev-parse', 'HEAD'])} vs ${startAt}`)
    check(`${label}: the stop file is deleted`, !fs.existsSync(stopFile), '')
    check(`${label}: the build ran ${expectBuilds} time(s)`, done.builds === expectBuilds, `${done.builds}`)
}

stopped('a stop file there from the start', 'none', 'the build', 0, () => fs.writeFileSync(stopFile, 'stop\n'))
stopped('a stop file made by the build', 'build', 'the generated-file step', 1)
stopped('a stop file made after the checks', 'late', 'the push', 1)

// The control: without the file the same run pushes, and a seat that kept no stop file starts clean.
const tipBefore = remoteTip()
const control = run('none')
check('without the stop file the batch is pushed', control.status === 0 && remoteTip() !== tipBefore, control.out)
check('the push is not preceded by a stop', !control.out.includes('stop requested'), control.out)

fs.rmSync(root, { recursive: true, force: true })

const failed = checks.filter((one) => !one.holds)
for (const one of failed) {
    console.log(`FAIL  ${one.name}`)
    console.log(`      ${one.detail.split('\n').filter(Boolean).slice(0, 8).join('\n      ')}`)
}
console.log(`merge-batch-stop: ${checks.length} checks, ${failed.length} failed`)
process.exit(failed.length === 0 ? 0 : 1)
