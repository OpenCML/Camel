// Copyright (c) the OpenCML Organization
// SPDX-License-Identifier: MIT

/**
 * `scripts/merge-batch.mjs` when integration moves while a batch builds, over a throwaway remote.
 * The batch's lane changes a build input (`in.txt`) and so makes a generated record stale; the
 * build stub then pushes one commit to integration, as another lane would meanwhile.
 *
 *   a clean arrival     the batch is merged onto the new tip and pushed. The commit the tool wrote for
 *                       the generated-file step carries no path and no date (the process-trace check
 *                       the push hook runs refuses both), and passes that same checker.
 *   a red arrival       the arrival makes a cheap check fail. Nothing is pushed, and the seat is left
 *                       on a commit that holds the arrival: a seat on the batch's own tip would
 *                       be behind integration and refused as a non-fast-forward by its next push.
 *
 *   a quiet arrival    the log says where the tip moved from and to, that the generated-file step
 *                       was skipped and the link check ran.
 *   a build arrival    the run stops at once with the files named in the message; nothing is pushed.
 *                       A batch no build reads is merged over it and pushed: it had no build to lose.
 *   a file both made    the arrival and the batch each rewrote one generated file: it is made again on
 *                       the merged tree, and the batch lands.
 *   a tip that keeps   the push hook moves integration before every push; after five re-merges the
 *   moving             run stops, says how many times the tip moved, and pushes nothing.
 *
 * Exit: 0 when every check holds, 1 when one does not.
 */
import './git-env.mjs'
import fs from 'node:fs'
import os from 'node:os'
import path from 'node:path'
import { execFileSync, spawn, spawnSync } from '../../scripts/lib/child-process.mjs'
import { fileURLToPath } from 'node:url'

const here = path.dirname(fileURLToPath(import.meta.url))
const repo = path.resolve(here, '..', '..')
const tool = process.env.MERGE_BATCH_TOOL ? path.resolve(process.env.MERGE_BATCH_TOOL) : path.join(repo, 'scripts', 'merge-batch.mjs')
const checkerFile = path.join(repo, 'scripts', 'check-process-traces.mjs')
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
    git(dir, ['config', 'user.name', 'merge-batch remerge test'])
    git(dir, ['config', 'user.email', 'merge-batch-remerge@example.invalid'])
    git(dir, ['config', 'core.autocrlf', 'false'])
    git(dir, ['config', 'commit.gpgsign', 'false'])
}

const top = fs.mkdtempSync(path.join(os.tmpdir(), 'merge-batch-remerge-'))
const RECORD = 'internal/reports/2026-12-06-cards.tsv'

async function scenario(tag, arrivalFile, withHook = false, hookArrivals = 0, noFetchHead = false, { laneFile = 'src/in.txt', hookFile = 'docs/late-N.md', seatMovedBy = '' } = {}) {
    const root = path.join(top, tag)
    const remote = path.join(root, 'remote.git')
    const maker = path.join(root, 'maker')
    const seat = path.join(root, 'seat')
    const buildStub = path.join(root, 'stub-build.mjs')
    fs.mkdirSync(root, { recursive: true })
    execFileSync('git', ['init', '--quiet', '--bare', '--initial-branch=integration', remote])
    execFileSync('git', ['init', '--quiet', '--initial-branch=integration', maker])
    identity(maker)
    git(maker, ['remote', 'add', 'origin', remote])
    write(
        maker,
        'scripts/test.js',
        `const argv = process.argv.slice(2);\n` +
            `if (argv.includes('--list-backends')) { process.stdout.write('(the selection file sets no limit)\\n'); process.exit(0); }\n` +
            `if (argv.includes('--list')) { process.stdout.write('test/plans/feat/x.plan.toml\\n'); process.exit(0); }\n` +
            `process.exit(0);\n`,
    )
    // The record is made from the fixture's `in.txt`; a stale record is rewritten by `write`.
    write(
        maker,
        'gen.mjs',
        `import fs from 'node:fs';\nconst want = 'from ' + fs.readFileSync('src/in.txt', 'utf8');\n` +
            `if (process.argv[2] === 'write') { fs.writeFileSync(${JSON.stringify(RECORD)}, want); process.exit(0); }\n` +
            `process.exit(fs.readFileSync(${JSON.stringify(RECORD)}, 'utf8') === want ? 0 : 1);\n`,
    )
    write(maker, 'scripts/generated-files.json', JSON.stringify({ generated: [{ file: RECORD, regenerate: 'node gen.mjs write', check: 'node gen.mjs check' }] }) + '\n')
    // A cheap check that the red arrival fails.
    write(maker, 'scripts/check-doc-links.mjs', `import fs from 'node:fs';import { execFileSync } from 'node:child_process';\n` +
        (seatMovedBy === 'check' ? `execFileSync('git', ['checkout', '--quiet', '--force', '--detach', 'origin/integration']);\n` : '') +
        `process.exit(fs.existsSync('docs/arrival-bad.md') ? 1 : 0);\n`)
    fs.mkdirSync(path.join(maker, 'scripts'), { recursive: true })
    fs.copyFileSync(checkerFile, path.join(maker, 'scripts', 'check-process-traces.mjs'))
    // What the checker imports comes with it.
    fs.copyFileSync(path.join(path.dirname(checkerFile), 'process-traces-published.mjs'), path.join(maker, 'scripts', 'process-traces-published.mjs'))
    fs.cpSync(path.join(path.dirname(checkerFile), 'lib'), path.join(maker, 'scripts', 'lib'), { recursive: true })
    // The entry points a build runs: with them present the tool can tell a batch no build reads.
    for (const one of ['build.js', 'collect-out.js', 'diagnostics-catalog.mjs']) write(maker, `scripts/${one}`, '')
    write(maker, 'src/in.txt', '1\n')
    write(maker, RECORD, 'from 1\n')
    write(maker, 'docs/.gitkeep', '')
    const root0 = commit(maker, 'the integration tip the lane branched from')
    git(maker, ['checkout', '--quiet', '-b', 'lane/x', root0])
    write(maker, laneFile, '2\n')
    commit(maker, 'change the input')
    git(maker, ['push', '--quiet', 'origin', 'lane/x'])
    git(maker, ['checkout', '--quiet', 'integration'])
    git(maker, ['push', '--quiet', 'origin', 'integration'])
    // The build: the first time it runs, another lane's page arrives on integration.
    fs.writeFileSync(
        buildStub,
        `import fs from 'node:fs';import { execFileSync } from 'node:child_process';\n` +
            `const flag = ${JSON.stringify(path.join(root, 'arrived'))};\nif (${JSON.stringify(Boolean(arrivalFile))} && !fs.existsSync(flag)) {\n  fs.writeFileSync(flag, '1');\n` +
            `  const g = (a) => execFileSync('git', ['-C', ${JSON.stringify(maker)}, ...a]);\n` +
            `  fs.mkdirSync(${JSON.stringify(path.dirname(path.join(maker, arrivalFile ?? 'none')))}, { recursive: true });\n` +
            `  fs.writeFileSync(${JSON.stringify(path.join(maker, arrivalFile ?? 'none'))}, 'x\\n');\n` +
            `  g(['add', '-A']); g(['commit', '--quiet', '-m', 'another lane adds a page']); g(['push', '--quiet', 'origin', 'integration']);\n}\n`,
    )
    execFileSync('git', ['clone', '--quiet', '-c', 'core.autocrlf=false', remote, seat])
    identity(seat)
    git(seat, ['fetch', '--quiet', 'origin', 'lane/x:lane/x'])
    // A fetch in this tree cannot write FETCH_HEAD (a directory stands in its place): the tip it fetched is read from the ref it was fetched into.
    if (noFetchHead) {
        fs.rmSync(path.join(seat, '.git', 'FETCH_HEAD'), { force: true })
        fs.mkdirSync(path.join(seat, '.git', 'FETCH_HEAD'))
    }
    if (withHook) {
        // The pre-push hook's message half: the same checker, asked about what the push would add.
        const hook = path.join(seat, '.git', 'hooks', 'pre-push')
        fs.mkdirSync(path.dirname(hook), { recursive: true })
        fs.writeFileSync(hook, `#!/bin/sh
while read lref lsha rref rsha; do
  [ "$lsha" = 0000000000000000000000000000000000000000 ] && continue
  node "${checkerFile.replace(/\\/g, '/')}" --root "${seat.replace(/\\/g, '/')}" --range "$rsha..$lsha" || exit 1
done
exit 0
`, { mode: 0o755 })
    }
    if (hookArrivals > 0) {
        // Before each of the first push attempts another lane lands a page on integration, so the
        // push that follows is refused as a non-fast-forward. A mover that fails stops the push, and says why.
        const mover = path.join(root, 'mover.mjs')
        const count = path.join(root, 'moves')
        fs.writeFileSync(
            mover,
            `import fs from 'node:fs';import { execFileSync } from 'node:child_process';\n` +
                `const n = fs.existsSync(${JSON.stringify(count)}) ? Number(fs.readFileSync(${JSON.stringify(count)}, 'utf8')) : 0;\n` +
                `if (n < ${hookArrivals}) {\n  fs.writeFileSync(${JSON.stringify(count)}, String(n + 1));\n` +
                `  const g = (a) => execFileSync('git', ['-C', ${JSON.stringify(maker)}, ...a]);\n` +
                `  fs.writeFileSync(${JSON.stringify(path.join(maker, hookFile))}.replace('N', n), 'x\\n');\n` +
                `  g(['add', '-A']); g(['commit', '--quiet', '-m', 'another lane adds a page']); g(['push', '--quiet', 'origin', 'integration']);\n}\n`,
        )
        const hook = path.join(seat, '.git', 'hooks', 'pre-push')
        fs.mkdirSync(path.dirname(hook), { recursive: true })
        fs.writeFileSync(hook, `#!/bin/sh\nnode "${mover.replace(/\\\\/g, '/')}" || exit 1\nexit 0\n`, { mode: 0o755 })
    }
    if (seatMovedBy === 'push') {
        const hook = path.join(seat, '.git', 'hooks', 'pre-push')
        fs.mkdirSync(path.dirname(hook), { recursive: true })
        fs.writeFileSync(hook, '#!/bin/sh\ngit checkout --quiet --force --detach origin/integration\nexit 0\n', { mode: 0o755 })
    }
    const child = spawn(process.execPath, [tool, '--seat', seat, '--lane', 'lane/x', '--push', ...(noFetchHead ? ['--no-fetch'] : []), '--build', `node "${buildStub}"`], { stdio: ['ignore', 'pipe', 'pipe'] })
    let out = ''
    let errors = ''
    child.stdout.setEncoding('utf8').on('data', (chunk) => (out += chunk))
    child.stderr.setEncoding('utf8').on('data', (chunk) => (errors += chunk))
    const status = await new Promise((resolve) => child.on('close', resolve))
    out += errors
    const arrived = git(maker, ['rev-parse', 'HEAD'])
    return { status: status ?? -1, out, seat, remote, arrived }
}

/** Runs the scenarios four at a time: each has a remote and a seat of its own, and mostly waits for git. */
async function atOnce(scenarios) {
    const results = []
    const left = scenarios.entries()
    const next = async () => {
        for (const [at, start] of left) results[at] = await start()
    }
    await Promise.all([next(), next(), next(), next()])
    return results
}

const [clean, movedInCheck, movedInPush, bare, red, tools, built, apart, bothMade, moving, twice, hooked] = await atOnce([
    () => scenario('clean', 'docs/arrival.md'),
    () => scenario('seat-moved-in-check', null, false, 0, false, { seatMovedBy: 'check' }),
    () => scenario('seat-moved-in-push', null, false, 0, false, { seatMovedBy: 'push' }),
    () => scenario('no-fetch-head', 'docs/arrival.md', false, 0, true),
    () => scenario('red', 'docs/arrival-bad.md'),
    () => scenario('tools', 'internal/tools/arrival.mjs'),
    () => scenario('built', 'src/arrival.cpp'),
    () => scenario('apart', null, false, 1, false, { laneFile: 'internal/tools/lane.mjs', hookFile: 'src/late-N.cpp' }),
    () => scenario('both-made', RECORD),
    () => scenario('moving', null, false, 6),
    () => scenario('twice', null, false, 2),
    () => scenario('hooked', 'docs/arrival.md', true),
])

const isAncestor = (dir, a, b) => spawnSync('git', ['-C', dir, 'merge-base', '--is-ancestor', a, b]).status === 0

check('a clean arrival: the batch is merged over it and pushed', clean.status === 0 && git(clean.remote, ['rev-parse', 'integration']) !== clean.arrived && isAncestor(clean.remote, clean.arrived, 'integration'), clean.out)
const regen = git(clean.seat, ['log', '--format=%H%x1f%B%x1e', clean.arrived + '..HEAD'])
    .split('\x1e').map((one) => one.trim()).filter((one) => /generated files checked/.test(one))
check('the regeneration commit message names no file and no date', regen.length > 0 && regen.every((one) => !/2026|\.tsv|internal\/|: /.test(one.split('\x1f')[1] ?? '')), regen.join('\n'))
check('the file list is in the output instead', clean.out.includes(`generated ${RECORD}`), clean.out)
const range = spawnSync(process.execPath, [checkerFile, '--root', clean.seat, '--range', `${clean.arrived}..${git(clean.remote, ['rev-parse', 'integration'])}`], { encoding: 'utf8' })
check('the process-trace checker finds no trace in those messages', !/process traces in commit messages/.test(range.stdout), range.stdout)

// After a re-merge the commit that was pushed is not the one the batch built. The log line, the
// summary and the result line all name the pushed one, which is what integration holds afterwards.
const tipsReported = (out) => {
    const resultLine = out.split('\n').find((one) => one.startsWith('MERGE_BATCH_RESULT '))
    return {
        log: (out.match(/^merge-batch: pushed ([0-9a-f]{40}) to /m) ?? [])[1] ?? '',
        summary: (out.match(/^ {2}tip {7}([0-9a-f]{40})$/m) ?? [])[1] ?? '',
        result: resultLine ? JSON.parse(resultLine.slice('MERGE_BATCH_RESULT '.length)).tip : '',
    }
}
const reported = tipsReported(clean.out)
check('after a re-merge the logged pushed sha, the summary tip and the result tip are one value', reported.log !== '' && reported.log === reported.summary && reported.log === reported.result, JSON.stringify(reported) + '\n' + clean.out)
check('after a re-merge that value is what integration holds after the push', reported.result === git(clean.remote, ['rev-parse', 'integration']), JSON.stringify(reported) + '\n' + clean.out)

// Another program checks the seat's directory out at integration's tip. Integration already holds that
// commit, so a push of wherever the seat stands succeeds and lands nothing.
check(
    'a seat another program moved during the last check: nothing is reported as pushed',
    movedInCheck.status !== 0 && !/^merge-batch: pushed /m.test(movedInCheck.out) && git(movedInCheck.remote, ['rev-parse', 'integration']) === movedInCheck.arrived && movedInCheck.out.includes('nothing is pushed'),
    movedInCheck.out,
)
check(
    'a seat another program moved during the push: the batch lands and the reported tip is the landed one',
    movedInPush.status === 0 && git(movedInPush.remote, ['rev-parse', 'integration']) !== movedInPush.arrived && tipsReported(movedInPush.out).result === git(movedInPush.remote, ['rev-parse', 'integration']),
    movedInPush.out,
)

check(
    'a tree where FETCH_HEAD cannot be written: the push refused as a moved tip is healed and lands',
    bare.status === 0 && isAncestor(bare.remote, bare.arrived, 'integration') && git(bare.remote, ['rev-parse', 'integration']) !== bare.arrived,
    bare.out,
)

check('a red arrival: nothing is pushed', red.status !== 0 && git(red.remote, ['rev-parse', 'integration']) === red.arrived, red.out)
check('the seat is left on a commit that holds the arrival', isAncestor(red.seat, red.arrived, 'HEAD'), `${git(red.seat, ['status', '-sb']).split('\n')[0]}\n${red.out}`)

// A merge reads no plan, so a tool that arrives does not undo the batch's build: the batch is merged
// over it and pushed. A change the build reads does: nothing is pushed.
check(
    'a tool arrival: the batch is merged over it and pushed',
    tools.status === 0 && isAncestor(tools.remote, tools.arrived, 'integration') && git(tools.remote, ['rev-parse', 'integration']) !== tools.arrived && tools.out.includes('touch no build input'),
    tools.out,
)
check(
    'an arrival the build reads: nothing is pushed, and the batch is to be run again',
    built.status !== 0 && git(built.remote, ['rev-parse', 'integration']) === built.arrived && built.out.includes('the new commits touch build inputs (src/arrival.cpp)') && built.out.includes('stopped before pushing, rebase the batch on the new tip'),
    built.out,
)

check(
    'an arrival that touches no input of the generated files: the step is skipped and the log says so',
    /the tip moved from [0-9a-f]{12} to [0-9a-f]{12}, the 1 new commit\(s\) touch no build input; after the re-merge it ran: [^\n]*check-doc-links\.mjs[^\n]*; skipped: [^\n]*the generated-file step/.test(clean.out),
    clean.out,
)
check(
    'an arrival the build reads, a batch no build reads: merged over it and pushed',
    apart.status === 0 && isAncestor(apart.remote, apart.arrived, 'integration') && git(apart.remote, ['show', 'integration:internal/tools/lane.mjs']) === '2' && git(apart.remote, ['show', 'integration:src/late-0.cpp']) === 'x' && apart.out.includes('the batch touches none'),
    apart.out,
)
check('a build-input arrival is not re-merged', !built.out.includes('after the re-merge'), built.out)

check(
    'an arrival that rewrote the same generated file: the file is made again on the merged tree and the batch lands',
    bothMade.status === 0 && isAncestor(bothMade.remote, bothMade.arrived, 'integration') && git(bothMade.remote, ['show', `integration:${RECORD}`]) === 'from 2' && bothMade.out.includes('conflicts only in generated files'),
    bothMade.out,
)

check(
    'a tip that keeps moving: stopped after five re-merges, nothing pushed',
    moving.status !== 0 && /the tip moved 6 times while the batch ran/.test(moving.out) && git(moving.remote, ['show', 'integration:src/in.txt']) === '1',
    moving.out,
)
check('a tip that moves twice: re-merged over both and pushed', twice.status === 0 && twice.out.includes('after the re-merge'), twice.out)

const remoteTip = git(hooked.remote, ['rev-parse', 'integration'])
check('with the push hook on: the batch lands over the arrival', hooked.status === 0 && isAncestor(hooked.remote, hooked.arrived, 'integration') && remoteTip !== hooked.arrived, hooked.out)
const behindNote = `${git(hooked.seat, ['status', '-sb']).split('\n')[0]}\n${hooked.out}`
check('with the push hook on: the seat holds the arrival and is not behind', isAncestor(hooked.seat, hooked.arrived, 'HEAD'), behindNote)

fs.rmSync(top, { recursive: true, force: true })
const failed = checks.filter((one) => !one.holds)
for (const one of failed) {
    console.log(`FAIL  ${one.name}`)
    console.log(`      ${one.detail.split('\n').filter(Boolean).slice(0, 12).join('\n      ')}`)
}
console.log(`merge-batch-remerge: ${checks.length} checks, ${failed.length} failed`)
process.exit(failed.length ? 1 : 0)
