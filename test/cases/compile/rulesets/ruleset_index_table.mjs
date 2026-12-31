// The whole `rulesets.vmap` index, compared as text against a recorded table.
//
// The entry this replaced pinned the table inside `plan.toml`, which made the plan file a table to
// search through line by line. The table is the object of the check, so it is recorded whole, in a
// file of its own, and this checker compares the two texts line for line: a row added, dropped,
// reordered or renamed is red here, and the reader is sent to the first line that differs.
//
// `--record` writes the table back, so it can be re-recorded without the plan runner. A plain run
// compares only; recording and checking are never the same run, because a run that writes its own
// expectation cannot also be the reading that it matched.
//
// A rule whose left side is written as a call (`stack(rows)`) is filed under the operator's URI and
// under the word written with, so one call-head rule adds two rows to a family (`array:stack/1` and
// `stack/1`, the double filing `tensor:sum_axis/1` and `sum_axis/1` already have). That is the
// filing's own rule (`src/compile/src/gir/program.cpp#fileRuleHeads`), so the rows a change adds
// are counted one call-head rule at a time, not one row at a time.
import { spawnSync } from 'node:child_process'
import { readFileSync, writeFileSync } from 'node:fs'
import { dirname, join, relative, resolve } from 'node:path'
import { fileURLToPath } from 'node:url'

import { applyNormalizers } from '../../../tools/normalizers.mjs'
import { takeCamel } from '../../../tools/camel-arg.mjs'

const NORMALIZERS = ['strip_ansi', 'normalize_newlines', 'trim_trailing_space']

const here = dirname(fileURLToPath(import.meta.url))

// The rulesets moved with the library -- `lib/rulesets/` once the declarations live one per module,
// `stdlib/rulesets/` before it -- so the root is the first ancestor holding either spelling.
function rulesetPath(dir) {
    for (const parts of [
        ['src', 'stdlib', 'rulesets', 'vmap.cml'],
        ['lib', 'rulesets', 'vmap.cml'],
        ['stdlib', 'rulesets', 'vmap.cml'],
    ]) {
        const file = join(dir, ...parts)
        try {
            readFileSync(file, 'utf8')
            return file
        } catch {
            // The next spelling, and then the parent directory.
        }
    }
    return null
}

function repositoryRoot(start) {
    let dir = resolve(start)
    for (;;) {
        if (rulesetPath(dir)) return dir
        const parent = dirname(dir)
        if (parent === dir) {
            throw new Error(`no lib/rulesets/vmap.cml or stdlib/rulesets/vmap.cml above ${start}`)
        }
        dir = parent
    }
}

const root = repositoryRoot(here)

function usage(message) {
    process.stderr.write(`ruleset_index_table.mjs: ${message}\n`)
    process.exit(2)
}
const { camel } = takeCamel(process.argv.slice(2), root, usage)
const program = join(here, 'ruleset_index_only.cml')
const golden = join(root, 'test', 'plans', 'feat', 'compile', 'golden', 'rulesets', 'vmap_index_table.txt')
const goldenLabel = relative(root, golden).split('\\').join('/')

const record = process.argv.includes('--record')

const result = spawnSync(camel, [program, 'std::rulesets'], { cwd: root, encoding: 'utf8', maxBuffer: 1 << 26 })
if (result.error) throw result.error
if (result.status !== 0) {
    console.log(`ruleset index table: camel exited ${result.status}`)
    console.log(result.stdout ?? '')
    console.log(result.stderr ?? '')
    process.exit(1)
}

const table = applyNormalizers(result.stdout ?? '', NORMALIZERS).replace(/\n+$/, '\n')
const rows = table.split('\n').filter((line) => line.length > 0)

if (record) {
    writeFileSync(golden, table)
    console.log(`ruleset index table: recorded ${rows.length} row(s) into ${goldenLabel}`)
    process.exit(0)
}

let expected
try {
    expected = readFileSync(golden, 'utf8')
} catch {
    console.log(`ruleset index table: no table at ${goldenLabel}; record one with --record`)
    process.exit(1)
}

const wanted = expected.replace(/\r\n/g, '\n')
const wantedRows = wanted.split('\n').filter((line) => line.length > 0)
const counted = wantedRows.length === rows.length
if (counted) {
    for (let index = 0; index < rows.length; index += 1) {
        if (rows[index] !== wantedRows[index]) {
            console.log(`ruleset index table: row ${index + 1} differs`)
            console.log(`  recorded: ${wantedRows[index]}`)
            console.log(`  printed : ${rows[index]}`)
            process.exit(1)
        }
    }
} else {
    console.log(`ruleset index table: ${rows.length} row(s) printed, ${wantedRows.length} recorded`)
    process.exit(1)
}

console.log(`[PASS] rulesets.vmap index table: all ${rows.length} row(s) compare as text with ${goldenLabel}`)