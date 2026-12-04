// Copyright (c) the OpenCML Organization
// SPDX-License-Identifier: MIT

/**
 * What the push hook asks of a reading that carries reds the newest promotion does not list: a lane
 * owns each one. The rule is one sentence -- a merge may land on a reading whose every new red names
 * the lane that owns it -- and it is what replaced "a reading carries no new red".
 *
 * The record the hook reads is `<git common dir>/camel-read/<sha>`: `new=` says how many of its reds
 * the newest promotion does not list, `red=` lines are the reds themselves, and an `attribute=` line
 * (`<plan>/<case>`, run, lane, files) says who answered for one.
 *
 * Seven readings are put in front of `scripts/hooks/reading-record-check.mjs`, and each is judged by
 * its exit code and by the sentence it prints:
 *
 *   1. `new=2` with a line for each red                       -> stands
 *   2. `new=2` with a line for one of them                    -> refused, naming the other and the gap
 *   3. a record whose `new=` is not a number                  -> refused (the record does not say)
 *   4. `new=2` with no `red=` line behind it                  -> refused (a count with nothing counted)
 *   5. `new=0`                                                -> stands (the old reading)
 *   6. `new=1` over two reds, the one the promotion lists answered for, the other not
 *                                                             -> stands (the listed red needs no line)
 *   7. the same, with the unlisted red answered for by nobody  -> refused, naming it
 *
 * The last two are the defect this file was extended for: the rule is one sentence -- a merge may land
 * on a reading whose every *new* red names its lane -- and the check used to ask a line for every red,
 * so a reading with a hundred reds and eighty-seven new ones was refused for the thirteen the promotion
 * already lists. Which reds are new is now asked of `newRedsOf`, the same function the writer asks.
 *
 * Usage: node test/tools/reading-attribution.test.mjs
 * Exit: 0 when every reading is judged as above, 1 when one is not.
 */
import './git-env.mjs';
import fs from 'node:fs'
import os from 'node:os'
import path from 'node:path'
import { spawnSync } from 'node:child_process'
import { fileURLToPath } from 'node:url'

const here = path.dirname(fileURLToPath(import.meta.url))
const root = path.resolve(here, '..', '..')
const checker = path.join(root, 'scripts', 'hooks', 'reading-record-check.mjs')
const sha = '1234567890abcdef1234567890abcdef12345678'

const checks = []
function check(name, holds, detail) {
    checks.push({ name, holds: Boolean(holds), detail: detail ?? '' })
}

const work = fs.mkdtempSync(path.join(os.tmpdir(), 'reading-attribution-'))
// The hook asks the record's base to be a commit the tree can point at, so the fixture is a real
// repository with one commit: its tip is the base every record here names. A tree with no promotion
// record answers null to "newest promotion", and the base rule then has nothing to compare with.
const repo = path.join(work, 'repo')
fs.mkdirSync(repo, { recursive: true })
const git = (...args) => spawnSync('git', ['-C', repo, ...args], { encoding: 'utf8' })
git('init', '--quiet')
git('config', 'user.email', 'attribution@example.invalid')
git('config', 'user.name', 'attribution')
fs.writeFileSync(path.join(repo, 'a.txt'), 'a\n')
git('add', '-A')
git('commit', '--quiet', '-m', 'a base')
const baseSha = (git('rev-parse', 'HEAD').stdout ?? '').trim()
const common = path.join(repo, '.git')
fs.mkdirSync(path.join(common, 'camel-read'), { recursive: true })
// The newest promotion, as a tree holds it: a red table beside a record naming the tip it was measured
// on and the develop sha it pushed. One red of the two below is on it, so "the reds the newest promotion
// does not list" is a real subset here and not the whole record.
const reports = path.join(repo, 'internal', 'reports')
fs.mkdirSync(reports, { recursive: true })
fs.writeFileSync(path.join(reports, '2026-12-04-promotion-200-reds.tsv'), 'parse.frontend\tfrontend.ast_record_changed\n')
fs.writeFileSync(
    path.join(reports, '2026-12-04-promotion-200.record.json'),
    JSON.stringify({ tip: baseSha, pushed_develop_sha: baseSha }),
)
function put(text) {
    fs.writeFileSync(path.join(common, 'camel-read', sha), text)
}

function judge() {
    const run = spawnSync(process.execPath, [checker, repo, common, sha], { encoding: 'utf8' })
    return { status: run.status ?? -1, out: `${run.stdout ?? ''}${run.stderr ?? ''}` }
}

const header = `commit=abc\ntree=def\nbase=${baseSha}\nnew=`
const reds = 'red=parse.frontend\tfrontend.ast_record_changed\ttest/plans/parse/frontend.plan.toml\t\nred=prl.gc_stress_9\tprl.gc_stress_9\ttest/plans/feat/para/prl.plan.toml\t\n'

// 1. every new red names a lane.
put(`${header}2\n${reds}attribute=parse.frontend/frontend.ast_record_changed\t20261203_120000_1\tsome-lane\tsrc/frontend.cpp\nattribute=prl.gc_stress_9/prl.gc_stress_9\t20261203_120000_1\tsome-other-lane\tsrc/stdlib/std/prl/handoff.cpp\n`)
const all = judge()
check('a reading whose every new red names a lane stands', all.status === 0, all.out)

// 2. one red has no line.
put(`${header}2\n${reds}attribute=parse.frontend/frontend.ast_record_changed\t20261203_120000_1\tsome-lane\tsrc/frontend.cpp\n`)
const gap = judge()
check(
    'a reading with a red nobody answered for is refused, naming that red',
    gap.status === 1 && gap.out.includes('prl.gc_stress_9/prl.gc_stress_9') && gap.out.includes('no attribution'),
    gap.out,
)

// 3. the record does not say how many.
put(`${header}\n${reds}`)
const mute = judge()
check('a record whose new= is not a number is refused', mute.status === 1 && mute.out.includes('new='), mute.out)

// 4. a count with nothing counted behind it.
put(`${header}2\n`)
const empty = judge()
check(
    'a record that says new=2 with no red line is refused',
    empty.status === 1 && empty.out.includes('carries no red line'),
    empty.out,
)

// 5. the old reading: no red the promotion does not list.
put(`${header}0\n`)
const clean = judge()
check('a reading with new=0 stands, as it always has', clean.status === 0, clean.out)

// 6. one of the two reds is on the promotion's table: it needs no line, and the one that is not has one.
put(`${header}1\n${reds}attribute=prl.gc_stress_9/prl.gc_stress_9\t20261203_120000_1\tsome-lane\tsrc/stdlib/std/prl/handoff.cpp\n`)
const partial = judge()
check(
    'a red the promotion already lists needs no attribution of its own',
    partial.status === 0,
    partial.out,
)

// 7. the red the table does not list has no line: the same refusal as before, by name.
put(`${header}1\n${reds}`)
const unlisted = judge()
check(
    'a red the table does not list, with no line, is still refused by name',
    unlisted.status === 1 && unlisted.out.includes('prl.gc_stress_9/prl.gc_stress_9') && unlisted.out.includes('no attribution'),
    unlisted.out,
)

fs.rmSync(work, { recursive: true, force: true })

let failed = 0
for (const one of checks) {
    if (one.holds) {
        console.log(`ok    ${one.name}`)
    } else {
        failed += 1
        console.log(`FAIL  ${one.name}`)
        if (one.detail) console.log(`      ${one.detail.trim().split('\n').join('\n      ')}`)
    }
}
console.log(`reading-attribution: ${checks.length - failed} of ${checks.length} reading(s) judged as the rule says`)
process.exit(failed === 0 ? 0 : 1)
