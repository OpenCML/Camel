// Copyright (c) the OpenCML Organization
// SPDX-License-Identifier: MIT

/**
 * The relaxed switch: `scripts/hooks/relaxed` names the checks that only warn tonight.
 *
 * Two checks read it, and each has one condition for a warning:
 *
 *   - `process-traces` (.husky/pre-push): a finding is printed and appended to
 *     `scripts/hooks/relaxed-traces.list`; a commit whose traces cannot be read still refuses.
 *   - `work-panel`: a report that does not read only warns.
 *
 * The reading is not one of them any more: the pre-push hook asks a merge on `integration` for a build
 * record and nothing else, so no name here relaxes a reading.
 *
 * The readings below run the real hooks over throwaway repositories, with the refs a push sends on
 * stdin, and never push anywhere:
 *
 *   1. no `relaxed` file -> the refusal is back (the deadline's restore, measured);
 *   2. an empty `relaxed` file -> still refused (only a listed name relaxes);
 *   3. `work-panel` listed -> the push is allowed even though the merges carry no Lane-Reading line:
 *      the reading is no longer a condition of this hook;
 *   4. a Lane-Reading naming a record that does not stand -> still allowed, for the same reason;
 *   5. a trace -> warning and one more line in the list file;
 *   6. the names absent from `relaxed` -> the same pushes are refused as before.
 *
 * Usage: node test/tools/relaxed-switch.test.mjs
 * Exit: 0 when every reading holds, 1 otherwise.
 */
import fs from 'node:fs'
import os from 'node:os'
import path from 'node:path'
import { execFileSync, spawnSync } from '../../scripts/lib/child-process.mjs'
import { fileURLToPath } from 'node:url';

const here = path.dirname(fileURLToPath(import.meta.url));
const repoRoot = path.resolve(here, '..', '..');
const hookScript = path.join(repoRoot, 'scripts', 'hooks', 'pre-push');
const husky = path.join(repoRoot, '.husky', 'pre-push');
const remoteUrl = 'https://github.com/OpenCML/Camel.git';

const checks = []
function check(name, holds, detail) {
    checks.push({ name, holds: Boolean(holds), detail: detail ?? '' })
}

function git(dir, args) {
    return execFileSync('git', ['-C', dir, ...args], { encoding: 'utf8' }).replace(/\n+$/, '')
}
function commit(dir, note) {
    git(dir, ['add', '-A'])
    git(dir, ['commit', '--quiet', '--allow-empty', '-m', note])
    return git(dir, ['rev-parse', 'HEAD'])
}
function hookShell() {
    const onPath = spawnSync('sh', ['-c', 'echo ok'], { encoding: 'utf8' })
    if (onPath.status === 0) return { sh: 'sh' }
    return null
}

const shell = hookShell()
if (!shell) {
    console.log('the relaxed switch: skipped (no sh on this machine, and the hooks are shell)')
    process.exit(0)
}

/** A repository whose `integration` is the base and which is the tree doing the push. */
function makeTree() {
    const dir = fs.mkdtempSync(path.join(os.tmpdir(), 'relaxed-'))
    fs.mkdirSync(dir, { recursive: true })
    git(dir, ['init', '--quiet', '-b', 'integration'])
    git(dir, ['config', 'user.email', 'relaxed@example.invalid'])
    git(dir, ['config', 'user.name', 'relaxed test'])
    // The real hooks run from the tree that pushes, so the tree carries copies of them.
    for (const rel of ['scripts/hooks/pre-push', 'scripts/lib', 'scripts/check-process-traces.mjs']) {
        const from = path.join(repoRoot, rel)
        const to = path.join(dir, rel)
        fs.mkdirSync(path.dirname(to), { recursive: true })
        fs.cpSync(from, to, { recursive: true })
    }
    fs.mkdirSync(path.join(dir, '.husky'), { recursive: true })
    fs.copyFileSync(husky, path.join(dir, '.husky', 'pre-push'))
    fs.writeFileSync(path.join(dir, 'base.txt'), 'base\n')
    const base = commit(dir, 'a base')
    return { dir, base }
}

// git passes the remote's name and URL as the hook's two arguments; the URL is what makes the push
// one to the project's remote, which is the only branch that reads process traces.
function pushHook(tree, localSha, remoteSha, extraArgs = ['origin', remoteUrl]) {
    const stdin = `refs/heads/integration ${localSha} refs/heads/integration ${remoteSha}\n`
    const run = spawnSync('sh', [path.join(tree.dir, '.husky', 'pre-push'), ...extraArgs], { input: stdin, encoding: 'utf8', cwd: tree.dir })
    return { status: run.status ?? -1, text: `${run.stdout ?? ''}${run.stderr ?? ''}` }
}

function hookApi(tree, args) {
    const run = spawnSync('sh', [path.join(tree.dir, 'scripts', 'hooks', 'pre-push'), ...args], { encoding: 'utf8', cwd: tree.dir })
    return { status: run.status ?? -1, text: `${run.stdout ?? ''}${run.stderr ?? ''}` }
}

/** A merge on integration, made by hand (no trailer) or with one. */
function merge(dir, branch, message) {
    git(dir, ['checkout', '--quiet', '-b', branch, 'integration'])
    fs.writeFileSync(path.join(dir, `${branch.replace('/', '-')}.txt`), 'x\n')
    commit(dir, `work on ${branch}`)
    git(dir, ['checkout', '--quiet', 'integration'])
    git(dir, ['merge', '--quiet', '--no-ff', '-m', message, branch])
    return git(dir, ['rev-parse', 'HEAD'])
}

function writeRelaxed(dir, names) {
    const file = path.join(dir, 'scripts', 'hooks', 'relaxed')
    if (names === null) {
        fs.rmSync(file, { force: true })
        return
    }
    fs.writeFileSync(file, names.length === 0 ? '' : `${names.join('\n')}\n`)
}

// A tree with two merges, neither of them carrying a Lane-Reading line: the reading is not what this
// hook reads, so the switch under test is the panel's and the traces'.
const tree = makeTree()
merge(tree.dir, 'lane/one', 'Merge lane/one\n\n- a change, with no reading line on it\n')
const handMade = merge(tree.dir, 'lane/two', 'Merge lane/two\n\n- another change\n')
const tip = handMade

// 1. The switch file absent: the refusal is back -- this fixture has no item panel, so the panel's
// own refusal is the one that returns.
writeRelaxed(tree.dir, null)
const absent = pushHook(tree, tip, tree.base)
check(
    'with no relaxed file the push is refused again (the deadline restores the rule)',
    absent.status === 1 && /internal\/work does not read/.test(absent.text),
    `exit=${absent.status} ${absent.text.trim()}`,
)

// 2. An empty file relaxes nothing.
writeRelaxed(tree.dir, [])
const empty = pushHook(tree, tip, tree.base)
check('an empty relaxed file refuses as well: only a listed name relaxes', empty.status === 1 && /internal\/work does not read/.test(empty.text), `exit=${empty.status} ${empty.text.trim()}`)

// 3. The panel relaxed: the push is allowed, and no reading is asked for on the way. (The trace
// check is relaxed too: the fixture's commit messages trip it, and the trace is another rule.)
writeRelaxed(tree.dir, ['process-traces', 'work-panel'])
const relaxed = pushHook(tree, tip, tree.base)
check(
    'a listed work-panel allows a push whose merges carry no Lane-Reading line',
    relaxed.status === 0 && !/Lane-Reading/.test(relaxed.text),
    `exit=${relaxed.status} ${relaxed.text.trim()}`,
)

// 4. A Lane-Reading naming a record that does not stand is not this hook's subject any more.
writeRelaxed(tree.dir, ['process-traces', 'work-panel'])
const badMerge = merge(tree.dir, 'lane/red', 'Merge lane/red\n\n- a red\n\nLane-Reading: fedcba9876543210fedcba9876543210fedcba98\n')
const refused = pushHook(tree, badMerge, tip)
check(
    'a Lane-Reading whose record does not stand no longer refuses the push',
    refused.status === 0 && !/has no attribution|does not stand/.test(refused.text),
    `exit=${refused.status} ${refused.text.trim()}`,
)

// 5. A trace: warning and a list line. The trace arrives in a merge that carries no reading, which is
// now beside the point: the only thing left that could refuse it is the trace itself.
const traceTree = makeTree()
writeRelaxed(traceTree.dir, ['process-traces', 'work-panel'])
const traceDir = path.join(traceTree.dir, 'scripts', 'probe')
fs.mkdirSync(traceDir, { recursive: true })
fs.writeFileSync(path.join(traceDir, 'x.mjs'), "// The record is the operator's own (D-1123-78).\n")
const tracedTip = merge(traceTree.dir, 'lane/trace', 'Merge lane/trace\n\n- a probe\n')
const listFile = path.join(traceTree.dir, 'scripts', 'hooks', 'relaxed-traces.list')
const traced = pushHook(traceTree, tracedTip, traceTree.base)
const listText = fs.existsSync(listFile) ? fs.readFileSync(listFile, 'utf8') : ''
check(
    'a process trace only warns, and the finding is kept in the list file',
    traced.status === 0 && /process-traces is relaxed/.test(traced.text) && /scripts[\\/]probe[\\/]x\.mjs/.test(listText) && listText.split('\n').filter(Boolean).length >= 1,
    `exit=${traced.status} list=${JSON.stringify(listText)} ${traced.text.trim()}`,
)

// 6. The names absent: the same push refuses again.
writeRelaxed(traceTree.dir, ['work-panel'])
const strict = pushHook(traceTree, tracedTip, traceTree.base)
check('a trace refuses again once process-traces is not listed', strict.status === 1, `exit=${strict.status} ${strict.text.trim()}`)


fs.rmSync(tree.dir, { recursive: true, force: true })
fs.rmSync(traceTree.dir, { recursive: true, force: true })

let failed = 0
for (const one of checks) {
    if (one.holds) {
        console.log(`ok    ${one.name}`)
    } else {
        failed += 1
        console.log(`FAIL  ${one.name}`)
        if (one.detail) console.log(`      ${one.detail}`)
    }
}
console.log(`relaxed switch: ${checks.length - failed} of ${checks.length} reading(s) hold`)
process.exit(failed === 0 ? 0 : 1)