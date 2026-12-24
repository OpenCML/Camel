// Copyright (c) the OpenCML Organization
// SPDX-License-Identifier: MIT

/**
 * The develop layer's rule about new reds, which used to be stricter than the push's: a promotion
 * record with `comparison.new_reds > 0` was refused outright, while the push had already learned that
 * a red a lane owns and has named is a red a merge may land on.
 *
 * The record now says how many of its new reds name a lane (`attributed_reds`) and which name none
 * (`unattributed_reds`), and the checker refuses only the unanswered ones -- naming the red and the
 * plan it lives in, so the repair is one `attribute=` line.
 *
 * Three readings on a throwaway repository whose `HEAD` carries the record above the tip it names:
 *
 *   1. every new red attributed -> the record holds (exit 0);
 *   2. one new red with no lane -> refused (exit 1), and the sentence names the red and its plan;
 *   3. a record with new reds that does not say which of them are attributed -> refused (exit 1),
 *      because the question cannot be answered from the record.
 *
 * Usage: node test/tools/promotion-record-newreds.test.mjs
 * Exit: 0 when every reading holds, 1 otherwise.
 */
import fs from 'node:fs'
import os from 'node:os'
import path from 'node:path'
import { execFileSync, spawnSync } from '../../scripts/lib/child-process.mjs'
import { fileURLToPath } from 'node:url';
import { tempDir } from '../../scripts/lib/temp-dir.mjs'
import { tempDirExitProbe } from '../../scripts/lib/temp-dir-probe.mjs'

const here = path.dirname(fileURLToPath(import.meta.url));
const tool = path.resolve(here, '..', '..', 'scripts', 'promotion-record.mjs');

const checks = []
function check(name, holds, detail) {
    checks.push({ name, holds: Boolean(holds), detail: detail ?? '' })
}

function git(dir, args) {
    return execFileSync('git', ['-C', dir, ...args], { encoding: 'utf8' }).trim()
}

function repoTip() {
    const dir = tempDir('promotion-record-')
    git(dir, ['init', '--quiet', '-b', 'develop'])
    git(dir, ['config', 'user.email', 'record@example.invalid'])
    git(dir, ['config', 'user.name', 'record test'])
    fs.mkdirSync(path.join(dir, 'scripts'), { recursive: true })
    fs.copyFileSync(tool, path.join(dir, 'scripts', 'promotion-record.mjs'))
    fs.mkdirSync(path.join(dir, 'scripts', 'lib'), { recursive: true })
    fs.copyFileSync(path.join(path.dirname(tool), 'lib', 'child-process.mjs'), path.join(dir, 'scripts', 'lib', 'child-process.mjs'))
    fs.mkdirSync(path.join(dir, 'internal', 'reports'), { recursive: true })
    fs.writeFileSync(path.join(dir, 'internal', 'reports', 'keep.tsv'), 'plan\tcase\n')
    git(dir, ['add', '-A'])
    git(dir, ['commit', '--quiet', '-m', 'the tip to publish'])
    return { dir, tip: git(dir, ['rev-parse', 'HEAD']) }
}

/** The record for `tip`, committed above it, exactly as the promotion writes one. */
function withRecord(tree, tip, comparison, name = '2026-12-03-promotion-9.record.json') {
    const doc = {
        kind: 'promotion',
        promotion: 9,
        tip,
        tier: 'fast',
        scope: 'whole fast layer',
        readings: { total: 8723, pass: 5176, fail: 8, skip: 0 },
        comparison: { against: '2026-12-02-promotion-8-reds.tsv', new_reds: 0, vanished_reds: 0, ...comparison },
        timeouts_rerun: { count: 0, green: [], still_red_not_timeout: [], run_alone: true },
    }
    const file = path.join(tree.dir, 'internal', 'reports', name)
    fs.writeFileSync(file, JSON.stringify(doc, null, 2))
    git(tree.dir, ['add', '-A'])
    git(tree.dir, ['commit', '--quiet', '-m', 'the promotion record'])
    return file
}

function verify(tree, tip) {
    const run = spawnSync(process.execPath, [path.join(tree.dir, 'scripts', 'promotion-record.mjs'), tip], { encoding: 'utf8', cwd: tree.dir })
    return { status: run.status ?? -1, text: `${run.stdout ?? ''}${run.stderr ?? ''}` }
}

// 1. Every new red names a lane: the record holds.
const allAnswered = repoTip()
withRecord(allAnswered, allAnswered.tip, { new_reds: 2, attributed_reds: 2, unattributed_reds: [] })
const answered = verify(allAnswered, allAnswered.tip)
check(
    'a promotion record whose new reds all name a lane holds (exit 0)',
    answered.status === 0,
    `exit=${answered.status} ${answered.text.trim()}`,
)

// 2. One new red with no lane: refused, naming the red and the plan it lives in.
const oneMissing = repoTip()
withRecord(oneMissing, oneMissing.tip, {
    new_reds: 2,
    attributed_reds: 1,
    unattributed_reds: ['runtime.cost_probes cost_probes.commit_counts_all_asks_the_whole_program'],
})
const missing = verify(oneMissing, oneMissing.tip)
check(
    'a new red that names no lane still refuses, and the sentence names the red and its plan',
    missing.status === 1 && /runtime\.cost_probes/.test(missing.text) && /cost_probes\.commit_counts_all_asks_the_whole_program/.test(missing.text) && /name no lane/.test(missing.text),
    `exit=${missing.status} ${missing.text.trim()}`,
)

// 3. A record with new reds that does not say which are attributed cannot be read.
const saysNothing = repoTip()
withRecord(saysNothing, saysNothing.tip, { new_reds: 2 })
const unknown = verify(saysNothing, saysNothing.tip)
check(
    'a record with new reds that does not say which of them are attributed is refused',
    unknown.status === 1 && /attributed_reds/.test(unknown.text) && /unattributed_reds/.test(unknown.text),
    `exit=${unknown.status} ${unknown.text.trim()}`,
)

for (const one of [allAnswered, oneMissing, saysNothing]) fs.rmSync(one.dir, { recursive: true, force: true })

const exitProbe = tempDirExitProbe({ fail: 'throw' })
check('a failing child removes its temporary directory', exitProbe.status === 1 && exitProbe.removed, exitProbe.out)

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
console.log(`promotion record new reds: ${checks.length - failed} of ${checks.length} reading(s) hold`)
process.exit(failed === 0 ? 0 : 1)