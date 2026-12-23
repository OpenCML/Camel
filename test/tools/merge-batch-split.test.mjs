// Copyright (c) the OpenCML Organization
// SPDX-License-Identifier: MIT

/**
 * `scripts/merge-batch.mjs` over a throwaway remote, for what it does with a failure that names no
 * lane: it takes the batch apart and lands the lanes that hold.
 *
 * A batch's failures are searched for a lane when a search can answer -- a prefix that does not build
 * names the lane that broke it, and a check of the merged tree is asked after each prefix. Some
 * failures cannot be searched. The one this file constructs is the generated-file step's **host**
 * half: its check can only run on the tree the batch made, with the compiler built for it, so the
 * tool cannot name a lane for it (its own words: "cannot attribute on the intermediate trees"). Before
 * this path such a batch stopped with "nothing was read or pushed", and a batch of two good lanes and
 * one bad one landed nothing at all -- the good lanes went back to their owners with the bad one.
 *
 * The fixture is the repository the tool pushes to, three lanes on one tip, and a stub host command
 * (`pwsh -File internal/tools/camel-remote.ps1 -Generate`, which is what the tool runs, answered by a stub `pwsh`) that fails on
 * exactly the trees this file wants it to fail on:
 *
 *   the two-lane batch   `topic/good` + `topic/bad` -> the merged tree makes the host step fail, no lane
 *                        can be named, so the batch is retried one lane at a time: `topic/good` lands
 *                        on integration, `topic/bad` is returned to its owner with the step and the
 *                        line that failed, and nothing of `topic/bad` is on integration;
 *   the good batch       `topic/ok-1` + `topic/ok-2` -> one merge, one build, one push, no split: the
 *                        ordinary multi-lane batch is not made dearer by this path;
 *   the single lane      `topic/solo` -> a batch of one lane has nowhere to split to: it stops in the
 *                        old words and pushes nothing.
 *
 * The stub host command reads the checked-out tree (the tool's cwd is the seat), so "fails on the
 * merged tree" is a file pair and not a flag: it fails when `good.txt` and `bad.txt` are both
 * there (the merged tree and, after `topic/good` landed, the tree `topic/bad` is retried on), and when
 * `solo.txt` is there.
 *
 * With `--atomic` the same failing batch is not taken apart: it stops with the reason and the line that
 * says the batch is atomic, nothing is pushed, the seat is put back on the commit the run started on, and no lane is retried on its own. Without it, the run
 * says which branches it is about to merge and push one by one before the first retry.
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
    git(dir, ['config', 'user.name', 'merge-batch split test'])
    git(dir, ['config', 'user.email', 'merge-batch-split@example.invalid'])
    git(dir, ['config', 'core.autocrlf', 'false'])
    git(dir, ['config', 'commit.gpgsign', 'false'])
}

const root = fs.mkdtempSync(path.join(os.tmpdir(), 'merge-batch-split-'))
const remote = path.join(root, 'remote.git')
const maker = path.join(root, 'maker')
const seat = path.join(root, 'seat')
const buildStub = path.join(root, 'stub-build.mjs')
const buildLog = path.join(root, 'builds.log')

// The build always passes here: the step this file is about is the generated-file step, and a build
// that also failed would name a lane first (that is the search the tool already had).
fs.writeFileSync(buildStub, `import fs from 'node:fs';\nfs.appendFileSync(${JSON.stringify(buildLog)}, 'build\\n');\n`)

execFileSync('git', ['init', '--quiet', '--bare', '--initial-branch=integration', remote])
execFileSync('git', ['init', '--quiet', '--initial-branch=integration', maker])
identity(maker)
git(maker, ['remote', 'add', 'origin', remote])

// The fixture's own host command: the tool runs `pwsh -File <seat>/internal/tools/camel-remote.ps1`
// and reads only the exit code. A host may have no `pwsh`, so the `pwsh` this run puts first on the
// tool's PATH is a stub that runs `host-command.mjs` in the directory it was started in (the seat),
// and that script judges the tree it finds there. A failed regeneration leaves what it wrote behind:
// an edited tracked file and an untracked one.
const hostCommand = path.join(root, 'host-command.mjs')
fs.writeFileSync(
    hostCommand,
    [
        "import fs from 'node:fs'",
        'const fail = () => {',
        "    fs.mkdirSync('gen', { recursive: true })",
        "    fs.appendFileSync('gen/host.txt', 'half regenerated\\n')",
        "    fs.writeFileSync('gen/leftover.txt', 'left behind\\n')",
        "    console.error('the generated file is stale on this tree')",
        '    process.exit(1)',
        '}',
        "if (fs.existsSync('src/solo.txt')) fail()",
        "if (fs.existsSync('src/good.txt') && fs.existsSync('src/bad.txt')) fail()",
        '',
    ].join('\n'),
)
const stubDir = path.join(root, 'stub-bin')
fs.mkdirSync(stubDir, { recursive: true })
const runHostCommand = `node "${hostCommand}"`
fs.writeFileSync(path.join(stubDir, 'pwsh.cmd'), `@echo off\r\n${runHostCommand}\r\n`)
fs.writeFileSync(path.join(stubDir, 'pwsh'), `#!/bin/sh\nexec ${runHostCommand}\n`, { mode: 0o755 })
// The push hook the repository enforces for real: the seat carries it, so the split's children push
// through the same shape rules a batch does. Its work-panel check runs this seat's own reader.
write(maker, 'scripts/work.mjs', 'process.exit(0);\n')
write(
    maker,
    'scripts/generated-files.json',
    JSON.stringify(
        {
            generated: [
                {
                    file: 'gen/host.txt',
                    regenerate: 'node scripts/work.mjs',
                    check: 'node scripts/work.mjs',
                    host: true,
                },
            ],
        },
        null,
        4,
    ) + '\n',
)
write(maker, '.gitignore', 'test/results/\n')
write(maker, 'src/.gitkeep', '')
// The file the generated entry names has to be in the tree: the step stages it by path, and a path
// no tree carries stops the step before any check runs.
write(maker, 'gen/host.txt', 'the fixture\'s generated file\n')
const root0 = commit(maker, 'the integration tip the lanes branched from')

function lane(name, files, note) {
    git(maker, ['checkout', '--quiet', '-b', name, root0])
    for (const [rel, text] of Object.entries(files)) write(maker, rel, text)
    commit(maker, note)
    git(maker, ['push', '--quiet', 'origin', name])
}

lane('topic/good', { 'src/good.txt': 'good\n' }, 'add the good lane')
lane('topic/bad', { 'src/bad.txt': 'bad\n' }, 'add the bad lane')
lane('topic/ok-1', { 'src/ok1.txt': 'one\n' }, 'add the first ok lane')
lane('topic/ok-2', { 'src/ok2.txt': 'two\n' }, 'add the second ok lane')
lane('topic/solo', { 'src/solo.txt': 'solo\n' }, 'add the lane that fails alone')

git(maker, ['checkout', '--quiet', 'integration'])
git(maker, ['push', '--quiet', 'origin', 'integration'])
execFileSync('git', ['clone', '--quiet', '-c', 'core.autocrlf=false', remote, seat])
identity(seat)
for (const name of ['topic/good', 'topic/bad', 'topic/ok-1', 'topic/ok-2', 'topic/solo']) {
    git(seat, ['fetch', '--quiet', 'origin', `${name}:${name}`])
}
const hooksDir = path.resolve(seat, git(seat, ['rev-parse', '--git-path', 'hooks']))
fs.mkdirSync(hooksDir, { recursive: true })
fs.copyFileSync(path.resolve(here, '..', '..', 'scripts', 'hooks', 'pre-push'), path.join(hooksDir, 'pre-push'))

function run(lanes, extra = []) {
    fs.rmSync(buildLog, { force: true })
    const lanesFile = path.join(root, `lanes-${lanes.join('-').replace(/[\/]/g, '_')}.json`)
    fs.writeFileSync(lanesFile, JSON.stringify(lanes.map((branch) => ({ branch }))))
    const result = spawnSync(
        process.execPath,
        [tool, '--seat', seat, '--lanes', lanesFile, '--build', `node "${buildStub}"`, ...extra],
        { encoding: 'utf8', maxBuffer: 256 * 1024 * 1024, env: { ...process.env, PATH: `${stubDir}${path.delimiter}${process.env.PATH}` } },
    )
    const out = `${result.stdout ?? ''}${result.stderr ?? ''}`
    const resultText = out.split('\n').find((one) => one.startsWith('MERGE_BATCH_RESULT '))
    const splitText = out.split('\n').find((one) => one.startsWith('MERGE_BATCH_SPLIT_RESULT '))
    return {
        status: result.status ?? -1,
        out,
        result: resultText ? JSON.parse(resultText.slice('MERGE_BATCH_RESULT '.length)) : null,
        split: splitText ? JSON.parse(splitText.slice('MERGE_BATCH_SPLIT_RESULT '.length)) : null,
        builds: fs.existsSync(buildLog) ? fs.readFileSync(buildLog, 'utf8').split('\n').filter(Boolean).length : 0,
        lanesFile,
    }
}

const remoteTip = () => git(remote, ['rev-parse', 'integration'])
const filesOf = (rev) => git(remote, ['ls-tree', '-r', '--name-only', rev]).split('\n').filter(Boolean)

// --- the same batch with --atomic: not taken apart, nothing pushed ----------------------------------
const atomicBefore = remoteTip()
const atomicStart = git(seat, ['rev-parse', 'HEAD'])
const atomic = run(['topic/good', 'topic/bad'], ['--push', '--atomic'])
check('an atomic batch whose step fails exits non-zero', atomic.status !== 0, atomic.out)
check('it prints the reason and says the batch is atomic and was not pushed lane by lane', /the generated-file step on the host failed/.test(atomic.out) && /this batch is atomic: it was not taken apart and no lane was pushed on its own/.test(atomic.out), atomic.out)
check('it does not enter the split: no split line, no retry, no per-lane result', !/merge-batch: split:/.test(atomic.out) && !atomic.out.includes('will merge ') && atomic.split === null, atomic.out)
check('nothing was pushed', remoteTip() === atomicBefore && (atomic.result === null || atomic.result.pushed === false), `${atomicBefore} -> ${remoteTip()}`)
check('the seat is reset to the commit the run started on, with the line saying so', atomic.out.includes(`merge-batch: atomic: the seat: the seat is reset to ${atomicStart.slice(0, 12)}`), atomic.out)
check('the seat is clean afterwards, so the next run is not refused for a dirty tree', git(seat, ['rev-parse', 'HEAD']) === atomicStart && git(seat, ['status', '--porcelain', '--untracked-files=all']) === '', git(seat, ['status', '--porcelain', '--untracked-files=all']))

// --- two lanes, the generated-file step failing with no lane to name ------------------------------
// The merged tree makes the host step fail, and no prefix of the chain does: the search has no lane to
// name, so the batch is taken apart. `topic/good` lands; `topic/bad` is retried on top of what landed
// (both files are in that tree) and is returned to its owner.
const before = remoteTip()
const split = run(['topic/good', 'topic/bad'], ['--push'])
const landedTip = (/MERGE_BATCH_SPLIT_RESULT (.*)/.exec(split.out) ? JSON.parse(/MERGE_BATCH_SPLIT_RESULT (.*)/.exec(split.out)[1]).landed[0]?.tip : '') ?? ''
check('the run finishes with exit 0: the lane that held landed', split.status === 0, split.out)
check(
    'the failure names no lane and the batch is taken apart',
    /merge-batch: split: no lane can be named for it, so the batch is retried one lane at a time: topic\/good, topic\/bad/.test(split.out),
    split.out,
)
check(
    'before the first retry it says which branches it will merge and push one by one',
    split.out.includes('merge-batch: will merge 2 branch(es) one by one and push each on its own: topic/good, topic/bad') && split.out.indexOf('will merge 2 branch') < split.out.indexOf('retrying it as a batch of its own'),
    split.out,
)
check(
    'the split names the lane that landed and the lane it returned',
    split.split !== null &&
        split.split.landed.length === 1 &&
        split.split.landed[0].branch === 'topic/good' &&
        split.split.returned.length === 1 &&
        split.split.returned[0].branch === 'topic/bad',
    JSON.stringify(split.split),
)
check(
    'the returned lane is printed with the step that failed and its own sentence, not as skipped',
    split.split !== null &&
        split.split.returned[0].why.includes('the generated-file step on the host failed') &&
        /merge-batch: split: lane topic\/bad: returned to its owner: the generated-file step on the host failed/.test(split.out) &&
        !/skipped/.test(`merge-batch: split: lane topic\/bad: returned to its owner: ${split.split.returned[0].why}`),
    JSON.stringify(split.split && split.split.returned[0]),
)
check(
    'the seat left dirty by the failed step is reset before the first lane is retried, and the line says what was dropped',
    /merge-batch: split: lane topic\/good: the seat is reset to [0-9a-f]{12}; dropped 2 path\(s\) the failed step left: .*gen\/host\.txt.*gen\/leftover\.txt/.test(split.out) && !/is not the committed tree this batch reads/.test(split.out),
    split.out,
)
check('the lane retried after a landing starts from that landing', new RegExp(`topic/bad: the seat is reset to ${landedTip.slice(0, 12)}`).test(split.out), split.out)
check('the summary says what landed and what was returned', /merge-batch: split: landed 1 of 2 lane\(s\): topic\/good/.test(split.out) && /merge-batch: split: returned to the owner: topic\/bad/.test(split.out), split.out)
check('the run does not end in the old "nothing was pushed and no lane was dropped"', !/nothing was pushed and no lane was dropped/.test(split.out), split.out)
check('integration advanced to the tip the good lane landed', split.split !== null && landedTip !== '' && remoteTip() === landedTip, `${remoteTip()} vs ${JSON.stringify(split.split && split.split.landed)}`)
check(
    'integration holds the good lane and nothing of the returned one',
    split.split !== null && filesOf(remoteTip()).includes('src/good.txt') && !filesOf(remoteTip()).includes('src/bad.txt'),
    split.split ? filesOf(remoteTip()).join(',') : split.out,
)
check('the returned lane is not on the branch it came from', git(remote, ['rev-parse', 'integration']) !== before, `${before} -> ${remoteTip()}`)
check('the run result says it pushed, and names the tip that is on integration', split.result !== null && split.result.pushed === true && split.result.tip === remoteTip(), JSON.stringify(split.result))

// --- two lanes that are fine: one merge, one build, one push, no split ---------------------------
// The ordinary multi-lane batch keeps its throughput: nothing about this path is entered when no step
// fails, and the batch is still merged and built once.
const okBefore = remoteTip()
const ok = run(['topic/ok-1', 'topic/ok-2'], ['--push'])
check('a batch whose steps hold finishes with exit 0', ok.status === 0, ok.out)
check('it is not taken apart', !/merge-batch: split:/.test(ok.out) && ok.split === null, ok.out)
check(
    'both lanes are merged in one batch',
    ok.result !== null && ok.result.merged.length === 2 && ok.result.merged[0].branch === 'topic/ok-1' && ok.result.merged[1].branch === 'topic/ok-2',
    JSON.stringify(ok.result && ok.result.merged),
)
check('it builds once and pushes once', ok.builds === 1 && ok.result !== null && ok.result.pushed === true && ok.result.builds === 1, `${ok.builds} build(s): ${JSON.stringify(ok.result)}`)
check('the generated files are read off the build it just made, not off a second one', /regenerate on the host \(gen\/host\.txt\), with the install this tree was built for \(-NoBuild\)/.test(ok.out), ok.out)
check('integration advanced once, to the batch tip', okBefore !== remoteTip() && ok.result !== null && ok.result.tip === remoteTip(), `${okBefore} -> ${remoteTip()}`)
check('both lanes are on integration', filesOf(remoteTip()).includes('src/ok1.txt') && filesOf(remoteTip()).includes('src/ok2.txt'), filesOf(remoteTip()).join(','))

// --- one lane whose step fails: there is nowhere to split to ------------------------------------
// A batch of one lane already names its lane; it stops in the old words and pushes nothing, and it
// does not spin: no child is run and no second batch is started.
const soloBefore = remoteTip()
const solo = run(['topic/solo'], ['--push'])
check('a single lane that fails does not finish with exit 0', solo.status !== 0, solo.out)
check('it is not taken apart', !/merge-batch: split:/.test(solo.out) && solo.split === null, solo.out)
check('it stops in the old words, naming the step that failed', /nothing was read or pushed/.test(solo.out) && /the generated-file step on the host failed/.test(solo.out), solo.out)
check('nothing was pushed', soloBefore === remoteTip(), `${soloBefore} -> ${remoteTip()}`)
check('only the batch itself was built', solo.builds === 1, `${solo.builds} build(s)`)

fs.rmSync(root, { recursive: true, force: true })

const failed = checks.filter((one) => !one.holds)
for (const one of failed) {
    console.log(`FAIL  ${one.name}`)
    console.log(`      ${one.detail.split('\n').filter(Boolean).slice(0, 8).join('\n      ')}`)
}
console.log(`merge-batch-split: ${checks.length} checks, ${failed.length} failed`)
process.exit(failed.length === 0 ? 0 : 1)