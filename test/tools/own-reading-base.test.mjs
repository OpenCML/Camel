// Copyright (c) the OpenCML Organization
// SPDX-License-Identifier: MIT

/**
 * The `base=` line of a reading record, written where the record is produced.
 *
 * A batch is stacked on an integration tip with `--stack-on`, so the first parent of a merge is
 * exactly the tip the batch landed on. A reading taken of a named tree had no `--changed` base and
 * wrote `base=` empty, leaving the merge seat to fill it by hand every batch. It is filled here:
 *
 *   - default: the reading's first parent (`git rev-parse "<commit>^1"`);
 *   - `--base <sha>`: overrides it;
 *   - a root commit: no `base=` line at all, and one line saying why -- an empty line reads like a
 *     base of "" and a made-up one reads like a fact.
 *
 * A summary that already carries a base (`--changed` wrote what it compared with) keeps it: the
 * tool does not overwrite a fact the run recorded.
 *
 * Four readings, each on a throwaway repository whose promotion table is one hand-written pair:
 *
 *   1. a named reading's record carries `base=` equal to its commit's first parent;
 *   2. `--base <sha>` wins over the first parent;
 *   3. a root commit's record carries no `base=` line, and the reason is printed;
 *   4. a summary that already carries a base keeps it.
 *
 * Usage: node test/tools/own-reading-base.test.mjs
 * Exit: 0 when all four hold, 1 otherwise.
 */
import fs from 'node:fs'
import os from 'node:os'
import path from 'node:path'
import { execFileSync, spawnSync } from 'node:child_process'
import { fileURLToPath } from 'node:url';

const here = path.dirname(fileURLToPath(import.meta.url));
const tool = path.resolve(here, '..', '..', 'scripts', 'own-reading.mjs');

const checks = []
function check(name, holds, detail) {
    checks.push({ name, holds: Boolean(holds), detail: detail ?? '' })
}

function git(dir, args) {
    return execFileSync('git', ['-C', dir, ...args], { encoding: 'utf8' }).trim()
}

const work = fs.mkdtempSync(path.join(os.tmpdir(), 'own-reading-base-'))
git(work, ['init', '--quiet', '-b', 'main'])
git(work, ['config', 'user.email', 'base@example.invalid'])
git(work, ['config', 'user.name', 'base test'])
fs.writeFileSync(path.join(work, 'a.txt'), 'a\n')
git(work, ['add', '-A'])
git(work, ['commit', '--quiet', '-m', 'the root'])
const root = git(work, ['rev-parse', 'HEAD'])
fs.writeFileSync(path.join(work, 'b.txt'), 'b\n')
git(work, ['add', '-A'])
git(work, ['commit', '--quiet', '-m', 'the second'])
const second = git(work, ['rev-parse', 'HEAD'])

// The one promotion table the tool reads: a dated red list and the record naming the develop push.
const reports = path.join(work, 'internal', 'reports')
fs.mkdirSync(reports, { recursive: true })
fs.writeFileSync(path.join(reports, '2026-12-01-promotion-7-reds.tsv'), 'plan\tcase\towner\n')
fs.writeFileSync(path.join(reports, '2026-12-01-promotion-7.record.json'), JSON.stringify({ pushed_develop_sha: root }))

function summary(name, commit, extra = {}) {
    const tree = git(work, ['rev-parse', `${commit}^{tree}`])
    const file = path.join(work, name)
    fs.writeFileSync(
        file,
        JSON.stringify({
            reading_record: {
                commit,
                tree,
                mode: 'named',
                dirty: 0,
                cases: 'whole',
                plans: ['test/plans/smoke'],
                tier: 'fast',
                total: 5,
                pass: 5,
                fail: 0,
                reds: [],
                ...extra,
            },
        }),
    )
    return file
}

function readRecord(commit) {
    const common = git(work, ['rev-parse', '--git-common-dir'])
    const file = path.resolve(work, common, 'camel-read', `${commit}.lane`)
    return fs.existsSync(file) ? fs.readFileSync(file, 'utf8') : ''
}

function run(args) {
    const result = spawnSync(process.execPath, [tool, ...args, '--repo', work], { encoding: 'utf8', cwd: work })
    return { status: result.status ?? -1, text: `${result.stdout ?? ''}${result.stderr ?? ''}` }
}

// 1. A named reading: base is the first parent.
const first = run([summary('named.json', second)])
const namedText = readRecord(second)
const baseLine = namedText.split('\n').find((one) => one.startsWith('base=')) ?? ''
check(
    "a named reading's record names its first parent as the base",
    first.status === 0 && baseLine === `base=${root}`,
    `exit=${first.status} base=${JSON.stringify(baseLine)} text=${first.text.trim()}`,
)

// 2. `--base` overrides the first parent.
const other = git(work, ['rev-parse', `${root}^{commit}`])
const overridden = run([summary('override.json', second), '--base', other])
const overrideText = readRecord(second)
check(
    'an explicit --base overrides the first parent',
    overridden.status === 0 && overrideText.split('\n').includes(`base=${other}`),
    `exit=${overridden.status} base=${JSON.stringify(overrideText.split('\n').find((one) => one.startsWith('base=')) ?? '')}`,
)

// 3. A root commit: no base line, and one line saying why.
const rooted = run([summary('rooted.json', root)])
const rootText = readRecord(root)
check(
    'a root commit writes no base line and says there is no base to write',
    rooted.status === 0 && !/^base=/m.test(rootText) && /no base to write/.test(rooted.text) && /first parent/.test(rooted.text),
    `exit=${rooted.status} record=${JSON.stringify(rootText)} text=${rooted.text.trim()}`,
)

// 4. A base the summary already carries is kept.
const kept = run([summary('changed.json', second, { mode: 'changed', base: root })])
const keptText = readRecord(second)
check(
    'a base the run already recorded (--changed) is kept as it was written',
    kept.status === 0 && keptText.split('\n').includes(`base=${root}`),
    `exit=${kept.status} record=${JSON.stringify(keptText)}`,
)

fs.rmSync(work, { recursive: true, force: true })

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
console.log(`own-reading base: ${checks.length - failed} of ${checks.length} reading(s) hold`)
process.exit(failed === 0 ? 0 : 1)