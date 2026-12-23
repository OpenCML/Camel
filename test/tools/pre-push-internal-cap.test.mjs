// Copyright (c) the OpenCML Organization
// SPDX-License-Identifier: MIT

/**
 * The pre-push hook refuses a tip whose internal tree is over a cap, and judges the tree the push
 * sends rather than the checkout that happens to be underneath it.
 *
 * Every push here goes from a throw-away repository to a throw-away bare repository. The hook is the
 * real `scripts/hooks/pre-push`; the fixture carries copies of `scripts/guards.mjs`,
 * `scripts/check-internal-size.mjs`, its baseline and its helpers so the cap numbers and the count
 * stay in one place. The fixture's `scripts/work.mjs` is a stub: the work-panel check has its own
 * test. Nothing in the real internal tree is read or moved.
 *
 * The checks:
 *
 *   1. a pushed tip under the cap is allowed, even while the checkout is over the cap;
 *   2. a pushed tip one file over is refused: the refusal says how far over, names the first commit
 *      in the push whose tree crosses it, and carries the retention cleanup, while the checkout is
 *      under the cap;
 *   3. the same at the line cap: exactly one line over is refused and names the commit;
 *   4. a tip under the cap on `fsh-dev` is allowed, and a tip one file over there is refused.
 *
 * Usage: node test/tools/pre-push-internal-cap.test.mjs
 * Exit: 0 when every check holds, 1 otherwise.
 */
import './git-env.mjs'

import { spawnSync } from '../../scripts/lib/child-process.mjs'
import fs from 'node:fs'
import os from 'node:os'
import path from 'node:path'
import { fileURLToPath } from 'node:url'

const HERE = path.dirname(fileURLToPath(import.meta.url))
const REPO = path.resolve(HERE, '..', '..')
const BASELINE = JSON.parse(fs.readFileSync(path.join(REPO, 'scripts', 'guards-baseline.json'), 'utf8'))
const FILE_CAP = BASELINE['check-internal-files']
const LINE_CAP = BASELINE['check-internal-lines']

let checks = 0
let failed = 0
function check(name, ok, detail = '') {
    checks += 1
    if (!ok) failed += 1
    console.log(`${ok ? 'ok  ' : 'FAIL'} ${name}${ok || !detail ? '' : `: ${detail}`}`)
}

const scratchRoot = fs.mkdtempSync(path.join(os.tmpdir(), 'pre-push-internal-cap-'))
const gitConfig = path.join(scratchRoot, 'gitconfig')
fs.writeFileSync(gitConfig, '')
const env = {
    ...process.env,
    HOME: scratchRoot,
    USERPROFILE: scratchRoot,
    GIT_CONFIG_NOSYSTEM: '1',
    GIT_CONFIG_GLOBAL: gitConfig,
    GIT_TERMINAL_PROMPT: '0',
}

function git(cwd, args) {
    const run = spawnSync('git', ['-C', cwd, ...args], { encoding: 'utf8', env })
    if (run.status !== 0) {
        throw new Error(`git ${args.join(' ')}: ${(run.stderr || run.stdout || '').trim()}`)
    }
    return run.stdout.trim()
}

function write(work, name, text) {
    const full = path.join(work, name)
    fs.mkdirSync(path.dirname(full), { recursive: true })
    fs.writeFileSync(full, text)
}

function copyFixtureScripts(work) {
    fs.mkdirSync(path.join(work, 'scripts'), { recursive: true })
    for (const name of ['guards.mjs', 'check-internal-size.mjs', 'guards-baseline.json']) {
        fs.copyFileSync(path.join(REPO, 'scripts', name), path.join(work, 'scripts', name))
    }
    fs.cpSync(path.join(REPO, 'scripts', 'lib'), path.join(work, 'scripts', 'lib'), { recursive: true })
    // The work-panel check is another test's subject; this fixture only needs its answer for a tree
    // with nothing in flight.
    fs.writeFileSync(path.join(work, 'scripts', 'work.mjs'), 'process.exit(0);\n')
}

/**
 * A tree whose `branch` is the pushed line, its remote at the base commit, and a lane merged into it
 * after the listed commits. The base's internal tree holds `baseFiles` one-line files.
 */
function fixture({ branch, baseFiles, laneCommits }) {
    const root = fs.mkdtempSync(path.join(scratchRoot, 'tree-'))
    const remote = path.join(root, 'remote.git')
    const work = path.join(root, 'work')
    git(root, ['init', '--quiet', '--bare', '--initial-branch=integration', remote])
    git(root, ['init', '--quiet', '--initial-branch=integration', work])
    for (const [key, value] of [
        ['user.name', 'cap test'],
        ['user.email', 'cap@example.invalid'],
        ['core.autocrlf', 'false'],
        ['commit.gpgsign', 'false'],
        ['core.hooksPath', path.join(REPO, 'scripts', 'hooks')],
    ]) {
        git(work, ['config', key, value])
    }
    copyFixtureScripts(work)
    for (let index = 0; index < baseFiles; index += 1) {
        write(work, `internal/base/page-${String(index).padStart(3, '0')}.md`, 'one line\n')
    }
    git(work, ['add', '-A'])
    git(work, ['commit', '--quiet', '-m', 'a base internal tree'])
    const base = git(work, ['rev-parse', 'HEAD'])
    git(remote, ['fetch', '--quiet', work, `refs/heads/integration:refs/heads/${branch}`])
    if (branch !== 'integration') git(work, ['checkout', '--quiet', '-B', branch, base])

    git(work, ['checkout', '--quiet', '-B', 'lane/cap', base])
    const commits = []
    for (const [index, spec] of laneCommits.entries()) {
        for (const [name, text] of Object.entries(spec.files ?? {})) write(work, name, text)
        for (const [name, lines] of Object.entries(spec.lines ?? {})) {
            write(work, name, `${'x\n'.repeat(lines)}`)
        }
        git(work, ['add', '-A'])
        git(work, ['commit', '--quiet', '-m', spec.message ?? `lane change ${index + 1}`])
        commits.push(git(work, ['rev-parse', 'HEAD']))
    }
    git(work, ['checkout', '--quiet', branch])
    git(work, ['merge', '--quiet', '--no-ff', 'lane/cap', '-m', 'Merge lane/cap'])
    const tip = git(work, ['rev-parse', 'HEAD'])
    return { work, remote, base, commits, tip }
}

function push(tree, branch) {
    const run = spawnSync('git', ['-C', tree.work, 'push', tree.remote, `${branch}:refs/heads/${branch}`], {
        encoding: 'utf8',
        env,
    })
    return { status: run.status, out: `${run.stdout ?? ''}${run.stderr ?? ''}` }
}

/** What the checkout (index included) holds now, through the checker's own report-only reading. */
function checkoutCount(tree, name) {
    const run = spawnSync(process.execPath, [path.join(tree.work, 'scripts', 'check-internal-size.mjs')], {
        cwd: tree.work,
        encoding: 'utf8',
        env,
    })
    const match = new RegExp(`guard-count: ${name} (\\d+)`).exec(run.stdout ?? '')
    return match ? Number(match[1]) : NaN
}

try {
    // 1. The tip is under the cap while the checkout is over it: the hook must read the tip's tree.
    const under = fixture({
        branch: 'integration',
        baseFiles: FILE_CAP - 1,
        laneCommits: [{ files: { 'lane.txt': 'a lane change\n' }, message: 'a lane change outside internal' }],
    })
    write(under.work, 'internal/base/staged-one.md', 'one line\n')
    write(under.work, 'internal/base/staged-two.md', 'one line\n')
    git(under.work, ['add', 'internal/base/staged-one.md', 'internal/base/staged-two.md'])
    check(
        'the positive fixture checkout is over the file cap',
        checkoutCount(under, 'check-internal-files') > FILE_CAP,
        `checkout files=${checkoutCount(under, 'check-internal-files')}, cap=${FILE_CAP}`,
    )
    const allowed = push(under, 'integration')
    check(
        'a pushed tip under the cap is allowed even when the checkout is over it',
        allowed.status === 0,
        `exit=${allowed.status} ${allowed.out}`,
    )

    // 2. One file over the cap on the pushed tip, with the checkout under it.
    const overFiles = fixture({
        branch: 'integration',
        baseFiles: FILE_CAP - 2,
        laneCommits: [
            { files: { 'internal/lane/one.md': 'one line\n' }, message: 'first lane change' },
            {
                files: { 'internal/lane/two.md': 'one line\n', 'internal/lane/three.md': 'one line\n' },
                message: 'second lane change',
            },
        ],
    })
    git(overFiles.work, ['rm', '--quiet', '--', 'internal/lane/two.md', 'internal/lane/three.md'])
    check(
        'the negative fixture checkout is under the file cap',
        checkoutCount(overFiles, 'check-internal-files') <= FILE_CAP,
        `checkout files=${checkoutCount(overFiles, 'check-internal-files')}, cap=${FILE_CAP}`,
    )
    const refusedFiles = push(overFiles, 'integration')
    check(
        'a pushed tip one file over the cap is refused, and says by how much',
        refusedFiles.status !== 0 &&
            /OVER THE CAP \d+ by 1/.test(refusedFiles.out) &&
            /check-internal-files/.test(refusedFiles.out),
        `exit=${refusedFiles.status} ${refusedFiles.out}`,
    )
    check(
        'the refusal names the first commit in the push whose tree crosses the cap',
        refusedFiles.out.includes(overFiles.commits[1]) && /first commit this push carries/.test(refusedFiles.out),
        refusedFiles.out,
    )
    check(
        'the refusal carries the retention cleanup the guard names',
        /clean up per internal\/collab\/references\/dead-and-live-trees\.md/.test(refusedFiles.out) &&
            /Raising the cap is not the cleanup/.test(refusedFiles.out),
        refusedFiles.out,
    )

    // 3. One line over the line cap, with a file count well under its cap.
    const overLines = fixture({
        branch: 'integration',
        baseFiles: 0,
        laneCommits: [{ lines: { 'internal/reports/huge.md': LINE_CAP + 1 }, message: 'the oversized record' }],
    })
    git(overLines.work, ['rm', '--quiet', '--', 'internal/reports/huge.md'])
    check(
        'the negative fixture checkout is under the line cap',
        checkoutCount(overLines, 'check-internal-lines') <= LINE_CAP,
        `checkout lines=${checkoutCount(overLines, 'check-internal-lines')}, cap=${LINE_CAP}`,
    )
    const refusedLines = push(overLines, 'integration')
    check(
        'a pushed tip one line over the cap is refused, and names the commit that crosses it',
        refusedLines.status !== 0 &&
            /OVER THE CAP \d+ by 1/.test(refusedLines.out) &&
            /check-internal-lines/.test(refusedLines.out) &&
            refusedLines.out.includes(overLines.commits[0]),
        `exit=${refusedLines.status} ${refusedLines.out}`,
    )

    // 4. The same wall is on fsh-dev: under the cap passes, one file over refuses.
    const fshUnder = fixture({
        branch: 'fsh-dev',
        baseFiles: FILE_CAP - 2,
        laneCommits: [{ files: { 'internal/lane/fsh-under.md': 'one line\n' }, message: 'a change under the cap' }],
    })
    const fshAllowed = push(fshUnder, 'fsh-dev')
    check('an fsh-dev tip under the cap is allowed', fshAllowed.status === 0, `exit=${fshAllowed.status} ${fshAllowed.out}`)

    const fshOver = fixture({
        branch: 'fsh-dev',
        baseFiles: FILE_CAP - 1,
        laneCommits: [
            { files: { 'internal/lane/fsh-one.md': 'one line\n' }, message: 'the change that reaches the cap' },
            { files: { 'internal/lane/fsh-two.md': 'one line\n' }, message: 'the change that passes the cap' },
        ],
    })
    const fshRefused = push(fshOver, 'fsh-dev')
    check(
        'an fsh-dev tip one file over the cap is refused and names the commit',
        fshRefused.status !== 0 &&
            /OVER THE CAP \d+ by 1/.test(fshRefused.out) &&
            fshRefused.out.includes(fshOver.commits[1]),
        `exit=${fshRefused.status} ${fshRefused.out}`,
    )
} finally {
    fs.rmSync(scratchRoot, { recursive: true, force: true })
}

console.log(`pre-push-internal-cap: ${checks} checks, ${failed} failed`)
process.exit(failed ? 1 : 0)