// Copyright (c) the OpenCML Organization
// SPDX-License-Identifier: MIT

/**
 * `scripts/merge-batch.mjs` and the guard ratchet: what the batch judges is the growth it makes, not the
 * debt the tip already carries, and a batch that lowers a count lowers the baseline in the same push.
 *
 * So what is judged is growth **this batch** makes, not the debt the tip already carries: a batch is red
 * for a count **above the tip it merged onto** (`NEW FINDING: N above the tip it merged onto`) and not
 * for a count the tip already held above its baseline -- those are another lane's finding, repaid where
 * that lane is, and a batch that refused on them would refuse every batch until then. `--enforce` keeps
 * the baseline meaning and stays red while that debt stands; once the counts are at or under the baseline
 * it is green and becomes the gate itself.
 *
 * The tree this fixture builds starts **in debt**: `check-edge-kind-layer` is 6 while the baseline says 5.
 *
 *   a page, counts untouched           -> green: the debt is not this batch's finding, the baseline
 *                                         stays 5
 *   a count raised 6 -> 7              -> red, `rose from 6 to 7 -- NEW FINDING: 1 above the tip it
 *                                         merged onto`, the lane named with the commit it was merged
 *                                         at, nothing pushed, and the stop is the tool's own (`exit 2`,
 *                                         no stack) rather than it falling over describing why
 *   a count lowered 6 -> 3             -> green, the baseline is lowered to 3 in the same push, and
 *                                         `--enforce` accepts that tree
 *   a count raised 3 -> 4 after that   -> red (and `--enforce` is red on that tree too: past the debt,
 *                                         the baseline is the measure)
 *   a guard that cannot be read        -> red: a guard that reads nothing proves nothing, and a stop
 *                                         with no lane to name says so in words (no `undefined`)
 *   a page after all that              -> green, the baseline stays where it was left
 *
 * The counts are the fixture's own (`scripts/guards.mjs`, `guards-count.json` and
 * `scripts/guards-baseline.json` are written here, in the shape the real tool prints and reads), so what
 * this file measures is what the batch does with a count that moved, not any guard's own findings. The
 * build and the read are stubs, as in `merge-batch-docs-only.test.mjs`.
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
    git(dir, ['config', 'user.name', 'merge-batch guards test'])
    git(dir, ['config', 'user.email', 'merge-batch-guards@example.invalid'])
    git(dir, ['config', 'core.autocrlf', 'false'])
    git(dir, ['config', 'commit.gpgsign', 'false'])
}

const root = fs.mkdtempSync(path.join(os.tmpdir(), 'merge-batch-guards-'))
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

// The seat's selector, its generated-file list and its guard tool: the fixture's own, so the batch runs
// the answers written here. The guard tool prints the rows of the real one and honours `--enforce`, which
// is the mode the batch verifies the baseline it writes against.
write(
    maker,
    'scripts/test.js',
    `const argv = process.argv.slice(2);\n` +
        `if (argv.includes('--list-backends')) { process.stdout.write('(the selection file sets no limit)\\n'); process.exit(0); }\n` +
        `if (argv.includes('--list')) { process.stdout.write('test/plans/feat/x.plan.toml\\n'); process.exit(0); }\n` +
        `process.exit(0);\n`,
)
write(maker, 'scripts/generated-files.json', JSON.stringify({ generated: [] }, null, 4) + '\n')
write(
    maker,
    'scripts/guards.mjs',
    `import fs from 'node:fs';\n` +
        `import path from 'node:path';\n` +
        `import { fileURLToPath } from 'node:url';\n` +
        `const here = path.dirname(fileURLToPath(import.meta.url));\n` +
        `const counts = JSON.parse(fs.readFileSync(path.join(here, 'guards-count.json'), 'utf8'));\n` +
        `const unreadableFile = path.join(here, 'guards-unreadable.json');\n` +
        `const unreadable = fs.existsSync(unreadableFile) ? JSON.parse(fs.readFileSync(unreadableFile, 'utf8')) : [];\n` +
        `const baseline = JSON.parse(fs.readFileSync(path.join(here, 'guards-baseline.json'), 'utf8'));\n` +
        `const enforce = process.argv.includes('--enforce');\n` +
        `let rose = 0;\n` +
        `for (const name of unreadable) {\n` +
        `    console.log('  ' + name + ': UNREADABLE (exit 1); it measured nothing');\n` +
        `}\n` +
        `for (const name of Object.keys(counts).sort()) {\n` +
        `    if (unreadable.includes(name)) continue;\n` +
        `    const note = counts[name] > baseline[name] ? 'NEW FINDING: ' + (counts[name] - baseline[name]) + ' above the baseline ' + baseline[name] : 'at the baseline ' + baseline[name];\n` +
        `    if (counts[name] > baseline[name]) rose += 1;\n` +
        `    console.log('  ' + name + ': ' + counts[name] + ' measured -- ' + note);\n` +
        `}\n` +
        `console.log('guards: ' + rose + ' guard(s) above the baseline, 0 unreadable, 0 without a baseline');\n` +
        `process.exit(enforce && rose > 0 ? 1 : 0);\n`,
)
// The tip starts in debt: 6 while the baseline says 5.
write(maker, 'scripts/guards-count.json', JSON.stringify({ 'check-edge-kind-layer': 6, 'check-effect-facts': 0 }) + '\n')
write(maker, 'scripts/guards-baseline.json', JSON.stringify({ 'check-edge-kind-layer': 5, 'check-effect-facts': 0 }, null, 4) + '\n')
write(maker, 'scripts/guards-guard.txt', 'the counts this fixture moves live in scripts/guards-count.json\n')
write(maker, '.gitignore', 'test/results/\n')
write(maker, 'internal/reports/2026-12-01-promotion-1.record.json', JSON.stringify({ pushed_develop_sha: '0000000000000000000000000000000000000001' }) + '\n')
write(maker, 'internal/reports/2026-12-01-promotion-1-reds.tsv', '# plan\ttest\n')
write(maker, 'docs/.gitkeep', '')
write(maker, 'internal/collab/README.md', 'the lanes\n')
const root0 = commit(maker, 'the integration tip the lanes branched from')

// A lane is made when its case runs: it branches from the integration as that moment has it, so a batch
// that landed before it cannot leave the counts file in a conflict with the next lane's copy.
const countsFile = (value) => JSON.stringify({ 'check-edge-kind-layer': value, 'check-effect-facts': 0 }) + '\n'
function prepare(name, files, note) {
    git(maker, ['fetch', '--quiet', 'origin', 'integration'])
    git(maker, ['checkout', '--quiet', '-b', name, git(maker, ['rev-parse', 'origin/integration'])])
    for (const [rel, text] of Object.entries(files)) write(maker, rel, text)
    commit(maker, note)
    git(maker, ['push', '--quiet', 'origin', name])
    git(seat, ['fetch', '--quiet', 'origin', `+${name}:${name}`])
}

git(maker, ['checkout', '--quiet', 'integration'])
git(maker, ['push', '--quiet', 'origin', 'integration'])
execFileSync('git', ['clone', '--quiet', '-c', 'core.autocrlf=false', remote, seat])
identity(seat)

const remoteIntegration = () => git(remote, ['rev-parse', 'integration'])

function run(laneName, _reading, extra = []) {
    fs.rmSync(buildLog, { force: true })
    const result = spawnSync(
        process.execPath,
        [tool, '--seat', seat, '--lane', laneName, '--build', `node "${buildStub}"`, ...extra],
        { encoding: 'utf8' },
    )
    const out = `${result.stdout ?? ''}${result.stderr ?? ''}`
    const line = out.split('\n').find((one) => one.startsWith('MERGE_BATCH_RESULT '))
    return { status: result.status ?? -1, out, result: line ? JSON.parse(line.slice('MERGE_BATCH_RESULT '.length)) : null }
}

const baselineOf = (rev) => (rev === '' ? 'no tip' : git(seat, ['show', `${rev}:scripts/guards-baseline.json`]))
const countOf = (rev) => (rev === '' ? 'no tip' : git(seat, ['show', `${rev}:scripts/guards-count.json`]))

// --- 1. the debt is not this batch's finding: a batch that holds the counts lands ------------------
const before1 = remoteIntegration()
prepare('lane/docs', { 'docs/page.md': '# a page\n' }, 'a page, counts untouched')
const docs = run('lane/docs', 'adds a page', ['--push'])
check('a batch that holds a count the tip is already over lands', docs.status === 0 && docs.result?.pushed === true, docs.out)
const docsTip = docs.result?.tip ? git(seat, ['rev-parse', docs.result.tip]) : ''
check('and it says nothing is above the tip it merged onto', /none above the tip it merged onto/.test(docs.out), docs.out)
check(
    'and the baseline is left where it was: 5',
    docsTip !== '' && JSON.parse(baselineOf(docsTip))['check-edge-kind-layer'] === 5,
    baselineOf(docsTip),
)

// --- 2. growth over the tip: red, the growth named, the lane named, nothing pushed -----------------
const beforeRaise = remoteIntegration()
prepare('lane/raise', { 'scripts/guards-count.json': countsFile(7) }, 'raise the count from 6 to 7')
const raise = run('lane/raise', 'raises the guard count to 7', ['--push'])
check('a count above the tip it merged onto stops the batch', raise.status !== 0, raise.out)
check(
    'and the sentence names the growth as growth, not as a baseline finding',
    /check-edge-kind-layer rose from 6 to 7 -- NEW FINDING: 1 above the tip it merged onto/.test(raise.out),
    raise.out,
)
check('and it names the lane that raised it', /lane\/raise/.test(raise.out), raise.out)
check(
    'and the stop names the commit the lane was merged at, not only the lane',
    raise.out.includes(`first failing lane: lane/raise (${git(seat, ['rev-parse', 'refs/heads/lane/raise']).slice(0, 12)})`),
    raise.out,
)
check(
    'and the stop is the tool stopping, not the tool falling over describing it',
    raise.status === 2 && !/TypeError|Cannot read properties/.test(raise.out),
    `${raise.status}: ${raise.out}`,
)
check('and nothing was pushed', remoteIntegration() === beforeRaise, `${beforeRaise} -> ${remoteIntegration()}`)
check('and it stopped before the build, so the refusal cost no build', !fs.existsSync(buildLog), fs.existsSync(buildLog) ? fs.readFileSync(buildLog, 'utf8') : '')

// --- 3. a count it lowers: the baseline is lowered with the batch, and --enforce accepts it --------
prepare('lane/lower', { 'scripts/guards-count.json': countsFile(3) }, 'lower the count from 6 to 3')
const lower = run('lane/lower', 'lowers the guard count to 3', ['--push'])
check('a batch that lowers a count below the baseline lands', lower.status === 0 && lower.result?.pushed === true, lower.out)
const lowerTip = lower.result?.tip ? git(seat, ['rev-parse', lower.result.tip]) : ''
check(
    'the baseline is lowered to 3 in the same push, which clears the debt',
    lowerTip !== '' && JSON.parse(baselineOf(lowerTip))['check-edge-kind-layer'] === 3,
    baselineOf(lowerTip),
)
check('and the remote integration is that commit', lowerTip !== '' && remoteIntegration() === lowerTip, `${remoteIntegration()}`)
const enforcedTip = spawnSync(process.execPath, [path.join(seat, 'scripts', 'guards.mjs'), '--enforce'], { cwd: seat, encoding: 'utf8' })
check('and --enforce accepts the tree that was pushed: the debt is gone', enforcedTip.status === 0, `${enforcedTip.status}: ${enforcedTip.stdout}`)

// --- 4. past the debt, the baseline is the measure again: a rise is red both ways -------------------
prepare('lane/raise-again', { 'scripts/guards-count.json': countsFile(4) }, 'raise the count from 3 to 4')
const raiseAgain = run('lane/raise-again', 'raises the guard count to 4', ['--push'])
check('a rise after the debt is red', raiseAgain.status !== 0, raiseAgain.out)
check(
    'and the sentence is the growth sentence again',
    /check-edge-kind-layer rose from 3 to 4 -- NEW FINDING: 1 above the tip it merged onto/.test(raiseAgain.out),
    raiseAgain.out,
)
const enforcedRise = spawnSync(process.execPath, [path.join(seat, 'scripts', 'guards.mjs'), '--enforce'], { cwd: seat, encoding: 'utf8' })
check(
    'and --enforce is red on a tree past the baseline, so the two modes agree once the debt is gone',
    enforcedRise.status === 1 && /above the baseline 3/.test(`${enforcedRise.stdout ?? ''}`),
    `${enforcedRise.status}: ${enforcedRise.stdout}`,
)
check('and nothing was pushed for it', remoteIntegration() === lowerTip, `${lowerTip} -> ${remoteIntegration()}`)

// --- 5. a guard that cannot be read: red, because a guard that reads nothing proves nothing --------
const beforeUnread = remoteIntegration()
prepare('lane/unreadable', { 'scripts/guards-unreadable.json': JSON.stringify(['check-effect-facts']) + '\n' }, 'a guard that cannot be read')
const unread = run('lane/unreadable', 'a guard that cannot be read', ['--push'])
check('a guard that cannot be read stops the batch', unread.status !== 0, unread.out)
check(
    'and the sentence says a guard that reads nothing proves nothing',
    /check-effect-facts could not be read, and a guard that reads nothing proves nothing/.test(unread.out),
    unread.out,
)
check(
    'a stop with no lane to name says so in words, and prints neither a half attribution nor "undefined"',
    unread.status === 2 && !/first failing lane|<no sha>|undefined/.test(unread.out),
    `${unread.status}: ${unread.out}`,
)
check('and nothing was pushed', remoteIntegration() === beforeUnread, `${beforeUnread} -> ${remoteIntegration()}`)

// --- 6. a batch that leaves the counts where they are: green, and the baseline does not move -------
prepare('lane/same', { 'docs/page.md': '# another page\n' }, 'a page, counts untouched')
const same = run('lane/same', 'adds a page', ['--push'])
check('a batch that holds the counts lands', same.status === 0 && same.result?.pushed === true, same.out)
const sameTip = same.result?.tip ? git(seat, ['rev-parse', same.result.tip]) : ''
check(
    'and the baseline stays where the batch before it left it',
    sameTip !== '' && JSON.parse(baselineOf(sameTip))['check-edge-kind-layer'] === 3,
    baselineOf(sameTip),
)

// --- 7. the tool itself has the batch mode: growth over the counts it is given, not the baseline ----
// The fixture above drives the batch through the library; this drives `scripts/guards.mjs` on the real
// tree, which is where a person asks the same question. The tip is compared with itself (no growth) and
// with one count a number lower (growth), so the repo's own debt is neither needed nor moved.
const guardsTool = path.resolve(here, '..', '..', 'scripts', 'guards.mjs')
const guardsJson = spawnSync(process.execPath, [guardsTool, '--json'], { encoding: 'utf8', cwd: path.resolve(here, '..', '..') })
const jsonLine = `${guardsJson.stdout ?? ''}`.split('\n').filter((one) => one.trim().startsWith('{')).pop() ?? '{}'
const realCounts = JSON.parse(jsonLine || '{}').counts ?? {}
check('the tool reports its counts as one line for a caller to compare with', Object.keys(realCounts).length > 0, jsonLine)
const sameCounts = path.join(root, 'counts-same.json')
fs.writeFileSync(sameCounts, `${JSON.stringify(realCounts)}\n`)
const holdRun = spawnSync(process.execPath, [guardsTool, '--mode', 'batch', '--before', sameCounts], { encoding: 'utf8', cwd: path.resolve(here, '..', '..') })
const holdOut = `${holdRun.stdout ?? ''}${holdRun.stderr ?? ''}`
check(
    'batch mode against the same counts is green, whatever the baselines say',
    holdRun.status === 0 && /0 guard\(s\) above the tip it merged onto/.test(holdOut),
    `${holdRun.status}: ${holdOut}`,
)
const lowerCounts = { ...realCounts }
const grown = Object.keys(realCounts)[0]
if (grown) lowerCounts[grown] = realCounts[grown] - 1
const grewFile = path.join(root, 'counts-grew.json')
fs.writeFileSync(grewFile, `${JSON.stringify(lowerCounts)}\n`)
const grewRun = spawnSync(process.execPath, [guardsTool, '--mode', 'batch', '--before', grewFile], { encoding: 'utf8', cwd: path.resolve(here, '..', '..') })
const grewOut = `${grewRun.stdout ?? ''}${grewRun.stderr ?? ''}`
check(
    'batch mode is red for a count above the tip it is compared with, and says so in those words',
    grewRun.status === 1 && new RegExp(`${grown}: \\d+ .*NEW FINDING: 1 above the tip it merged onto`).test(grewOut),
    `${grewRun.status}: ${grewOut}`,
)
const noBefore = spawnSync(process.execPath, [guardsTool, '--mode', 'batch'], { encoding: 'utf8', cwd: path.resolve(here, '..', '..') })
check(
    'batch mode without counts to compare with refuses instead of guessing',
    noBefore.status === 2 && /needs --before/.test(`${noBefore.stderr ?? ''}`),
    `${noBefore.status}: ${noBefore.stderr ?? ''}`,
)

fs.rmSync(root, { recursive: true, force: true })

const failed = checks.filter((one) => !one.holds)
for (const one of failed) {
    console.log(`FAIL  ${one.name}`)
    console.log(`      ${one.detail.split('\n').filter(Boolean).slice(0, 8).join('\n      ')}`)
}
console.log(`merge-batch-guards: ${checks.length} checks, ${failed.length} failed`)
process.exit(failed.length === 0 ? 0 : 1)
