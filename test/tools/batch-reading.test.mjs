// Copyright (c) the OpenCML Organization
// SPDX-License-Identifier: MIT

/**
 * The reading a merge batch leaves, as `scripts/promote.mjs --from-batch` has to read it.
 *
 * Three defects of `findBatchReading` are pinned here, each by a record shaped as the merge seat
 * actually writes one:
 *
 *   1. the file is `<sha>.lane` (a bare `<sha>` was read; the `.lane` suffix was not);
 *   2. "the whole layer" is `cases=whole` (`scope=whole` is the older field's name);
 *   3. `new>0` with an `attribute=` line for every `red=` is a usable reading, and a record without
 *      its runner `summary.json` still names the reading: `total=`/`pass=`/`fail=` stand in for it.
 *
 * The first reading is the batch-4 record itself (`camel-read/725e332d56….lane`, `new=8` with eight
 * `attribute=` lines and no `summary.json`), read where this checkout keeps it: it must be found, be
 * usable, and carry the numbers the promotion then reuses instead of measuring again.
 *
 * Usage: node test/tools/batch-reading.test.mjs
 * Exit: 0 when every reading holds, 1 otherwise.
 */
import fs from 'node:fs'
import os from 'node:os'
import path from 'node:path'
import { execFileSync } from 'node:child_process'
import { fileURLToPath } from 'node:url'
import { findBatchReading, recordStands, recordReading, batchRecordLines } from '../../scripts/lib/batch-reading.mjs';

const here = path.dirname(fileURLToPath(import.meta.url));
const root = path.resolve(here, '..', '..');

const checks = []
function check(name, holds, detail) {
    checks.push({ name, holds: Boolean(holds), detail: detail ?? '' })
}

const work = fs.mkdtempSync(path.join(os.tmpdir(), 'batch-reading-'))
const readDir = path.join(work, 'camel-read')
fs.mkdirSync(readDir, { recursive: true })

/** A record as `scripts/own-reading.mjs` writes it. */
function record(name, fields) {
    const lines = [
        `commit=${fields.commit ?? 'a'.repeat(40)}`,
        `tree=${fields.tree ?? 'b'.repeat(40)}`,
        `mode=${fields.mode ?? 'named'}`,
        ...(fields.base ? [`base=${fields.base}`] : []),
        'dirty=0',
        `cases=${fields.cases ?? 'whole'}`,
        'plans=test/plans',
        'tier=fast',
        `total=${fields.total ?? 10}`,
        `pass=${fields.pass ?? 9}`,
        `fail=${fields.fail ?? 1}`,
        `new=${fields.new ?? 0}`,
        ...(fields.reds ?? []).map((one) => `red=${one}`),
        ...(fields.attributes ?? []).map((one) => `attribute=${one}`),
    ]
    fs.writeFileSync(path.join(readDir, name), `${lines.join('\n')}\n`)
}

// 1. The batch-4 record itself, read where this checkout keeps it.
const commonDir = execFileSync('git', ['-C', root, 'rev-parse', '--path-format=absolute', '--git-common-dir'], { encoding: 'utf8' }).trim()
const shared = path.join(commonDir, 'camel-read')
const real = path.join(shared, '725e332d56c38764e13b8571f85874c41e71aa5b.lane')
if (fs.existsSync(real)) {
    const realDir = path.join(work, 'real')
    fs.mkdirSync(realDir, { recursive: true })
    fs.copyFileSync(real, path.join(realDir, '725e332d56c38764e13b8571f85874c41e71aa5b.lane'))
    const found = findBatchReading(realDir, ['725e332d56c38764e13b8571f85874c41e71aa5b', '9e62d629edce'])
    check(
        'the batch-4 record is found, is whole, and its eight reds all name a lane',
        found?.sha === '725e332d56c38764e13b8571f85874c41e71aa5b' && found.summary === null &&
            found.attributes.length === 8 && found.record.totals.total === 8723 && found.record.rows.length === 8,
        `found=${JSON.stringify({ sha: found?.sha, summary: found?.summary, attributes: found?.attributes?.length, totals: found?.record?.totals })}`,
    )
    check(
        'a record without its summary.json still carries the numbers a promotion reuses',
        found?.record?.totals?.total === 8723 && found?.record?.totals?.pass === 5176 && found?.record?.totals?.fail === 8 &&
            found?.record?.rows?.length === 8 && found?.record?.tier === 'fast',
        JSON.stringify(found?.record?.totals),
    )
} else {
    check('the batch-4 record is found, is whole, and its eight reds all name a lane', false, `not found at ${real}`)
    check('a record without its summary.json still carries the numbers a promotion reuses', false, `not found at ${real}`)
}

// 2. `cases=named` is not a whole-layer reading, whatever `new=` says.
record('n'.repeat(40) + '.lane', { cases: 'named', new: 0, reds: [], attributes: [] })
const named = findBatchReading(readDir, ['n'.repeat(40)])
check(
    'a reading of the plans a batch touched is not taken as the whole layer',
    named?.selected === 'n'.repeat(40) && named.sha === undefined,
    JSON.stringify(named),
)

// 3. `new>0` with every red attributed is usable; one without its attribute is not.
const reds = ['plan.one\tcase.one\t/tmp/a.plan.toml\t', 'plan.two\tcase.two\t/tmp/b.plan.toml\t']
record('w'.repeat(40) + '.lane', {
    new: 2,
    reds,
    attributes: ['plan.one/case.one\trun\tlane/one\tx', 'plan.two/case.two\trun\tlane/two\ty'],
    total: 100,
    pass: 98,
    fail: 2,
})
record('p'.repeat(40) + '.lane', { new: 2, reds, attributes: ['plan.one/case.one\trun\tlane/one\tx'], total: 100, pass: 98, fail: 2 })
const whole = findBatchReading(readDir, ['w'.repeat(40)])
const partial = findBatchReading(readDir, ['p'.repeat(40)])
check(
    'a reading whose new reds each name a lane is usable; one that leaves a red unanswered is not',
    whole?.sha === 'w'.repeat(40) && whole.summary === null && partial?.selected === 'p'.repeat(40),
    `whole=${JSON.stringify(whole?.sha)} partial=${JSON.stringify(partial)}`,
)

// 4. The older names still read: a bare `<sha>` file and `scope=whole`.
fs.writeFileSync(path.join(readDir, 'o'.repeat(40)), 'commit=' + 'o'.repeat(40) + '\ntree=' + 'c'.repeat(40) + '\nmode=named\nscope=whole\ntier=fast\ntotal=5\npass=5\nfail=0\nnew=0\n')
const legacy = findBatchReading(readDir, ['o'.repeat(40)])
check(
    'an older record (bare file name, scope=whole, new=0) is still usable',
    legacy?.sha === 'o'.repeat(40) && recordStands(batchRecordLines(readDir, 'o'.repeat(40))) === true,
    JSON.stringify(legacy?.sha),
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
console.log(`batch reading: ${checks.length - failed} of ${checks.length} reading(s) hold`)
process.exit(failed === 0 ? 0 : 1)