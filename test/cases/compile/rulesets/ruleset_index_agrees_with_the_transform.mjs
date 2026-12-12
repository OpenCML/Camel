// The batching index has two doors -- the table `std::rulesets` prints, and the `asked=/found=`
// reading the batching transform prints when it meets a primitive -- and this checker compares them
// name for name on one program, so a key that is filed but not printed, or printed but not
// reachable, is red rather than a matter of reading the output carefully.
//
// Three numbers have to be one: the table's size, the answers the index gives for the same keys
// (`std::rulesets query=...`, which is `lookupRule`, the function the transform itself calls), and
// the keys the transform actually hits in the same program. The last is a subset by construction --
// a body reaches only the primitives it writes -- so the check is that every hit is a row of the
// table, that the row's key answers that hit when asked, and that the two full sets (table and
// lookups) are equal.
//
// A row is a key, so a row names the operator's URI: one spelling can name several operators
// (`concat` is `std:struct/concat` and `std:struct/concat_arr`), and a table that printed the
// spelling would show two rows a reader could not tell apart. What the bodies write is therefore
// named here by the *law* each one must reach, and the key is read back from the table -- the
// table's own claim, checked against the index and against the transform, with no spelling copied
// into this file to drift.
import { spawnSync } from 'node:child_process'
import { readFileSync } from 'node:fs'
import { dirname, join, resolve } from 'node:path'
import { fileURLToPath } from 'node:url'
import { takeCamel } from '../../../tools/camel-arg.mjs'

const here = dirname(fileURLToPath(import.meta.url))

// The rulesets moved with the library -- `lib/rulesets/` now that the declarations live one per
// module under `lib/`, `stdlib/rulesets/` before it -- so the root is the first ancestor holding
// either spelling, and the case runs in both trees.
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
        if (parent === dir) throw new Error(`no lib/rulesets/vmap.cml or stdlib/rulesets/vmap.cml above ${start}`)
        dir = parent
    }
}

const root = repositoryRoot(here)

function usage(message) {
    process.stderr.write(`ruleset_index_agrees_with_the_transform.mjs: ${message}\n`)
    process.exit(2)
}
const { camel } = takeCamel(process.argv.slice(2), root, usage)
const bodies = join(root, 'test', 'cases', 'compile', 'rulesets', 'ruleset_index_bodies.cml')

function run(args) {
    const result = spawnSync(camel, args, { cwd: root, encoding: 'utf8', maxBuffer: 1 << 26 })
    if (result.error) throw result.error
    const stdout = result.stdout ?? ''
    const stderr = result.stderr ?? ''
    if (result.status !== 0) {
        throw new Error(`${args.join(' ')} exited ${result.status}\n${stdout}\n${stderr}`)
    }
    return { stdout, stderr }
}

// ---- the table: one row per key, in key order ----
// A row is a key and one law: the filing files a law under every operator its head names, so the
// same law appears once per operator and no key holds two laws of this family.
const table = new Map()
const tableText = run([bodies, 'std::rulesets']).stdout
for (const line of tableText.split('\n')) {
    const row = /^RULESET rulesets\.vmap (\S+)\/(\d+) -> (\S+)/.exec(line.trim())
    if (!row) continue
    const key = `${row[1]}/${row[2]}`
    const rules = table.get(key) ?? []
    rules.push(row[3])
    table.set(key, rules)
}
if (table.size === 0) throw new Error('the table printed no rulesets.vmap row at all')

// ---- the same keys asked of the index the transform reads ----
const questions = [...table.keys()].map((key) => {
    const at = key.lastIndexOf('/')
    return `rulesets.vmap|${key.slice(0, at)}|${key.slice(at + 1)}`
})
const lookupText = run([bodies, 'std::rulesets', `query=${questions.join(';')}`]).stdout
const looked = new Map()
for (const line of lookupText.split('\n')) {
    const answer = /^LOOKUP rulesets\.vmap (.+)\/(\d+) -> (\S+)/.exec(line.trim())
    if (!answer) continue
    looked.set(`${answer[1]}/${answer[2]}`, answer[3])
}
if (looked.size !== table.size) {
    throw new Error(`the table printed ${table.size} keys and the index answered ${looked.size}`)
}
for (const [key, rules] of table) {
    const answer = looked.get(key)
    if (rules.length === 1) {
        if (answer !== rules[0]) {
            throw new Error(`${key}: the table says ${rules[0]}, the index answers ${answer ?? 'nothing'}`)
        }
    } else if (answer !== 'no') {
        // A key can hold two laws -- a reduction over an axis is written with the whole reduction's
        // name, and the ports say which is which (`modules/transforms/rule_expand.cpp`), so both
        // laws are filed under one operator. The singular lookup refuses such a key ("a caller that
        // has only the spelling must not guess which") and the transform asks the plural one, so the
        // table's two rows and the refusal are the same fact.
        throw new Error(
            `${key}: the table holds ${rules.length} laws, and the singular lookup answered ${answer ?? 'nothing'}`
        )
    }
}

// ---- what the transform hits in the same program ----
// One entry per function the bodies write, in the order they write them. The law each one reaches
// and the key it is filed under are read back from the table, so nothing here copies a spelling or
// a law's name into this file to drift; what is asserted is the relation between them.
const expected = [
    // the five arithmetic primitives of a scalar
    'plus',
    'minus',
    'times',
    'divide',
    'negate',
    // the whole-row reductions
    'row_sum',
    'row_mean',
    'row_max',
    'row_min',
    'row_argmax',
    'row_argmin',
    // the same six with an axis word: a reduction over an axis is written with the whole
    // reduction's name (`sum<0>(xs)`), so the axis law and the whole law are two laws of one key --
    // the axis word is not part of the key
    'plane_sum_axis',
    'plane_mean_axis',
    'plane_max_axis',
    'plane_min_axis',
    'plane_argmax_axis',
    'plane_argmin_axis',
    // a row's matrix product
    'flat_mul',
    // the layout tier: the shape, axis and permutation written in angle brackets
    'row_reshape',
    'row_unsqueeze',
    'plane_transpose',
    'plane_permute',
    'plane_concat',
    'plane_dim',
    // the condition is not a value arm: where/3 is instantiated on the arms' element
    'row_where',
]

// The pairs the axis word joins: one key, two laws.
const axisPairs = [
    ['row_sum', 'plane_sum_axis'],
    ['row_mean', 'plane_mean_axis'],
    ['row_max', 'plane_max_axis'],
    ['row_min', 'plane_min_axis'],
    ['row_argmax', 'plane_argmax_axis'],
    ['row_argmin', 'plane_argmin_axis'],
]

// The transform's hits are spoken by the library, so they arrive on the diagnostic side, not in
// the program's stdout (`modules/transforms/readings.h`); the two are read together here because
// this checker cares which keys were hit, not which channel carried them.
const transformRun = run(['--trace', 'transforms', bodies, 'std::nvm'])
const transformText = `${transformRun.stdout}\n${transformRun.stderr}`
const hits = new Map()
for (const line of transformText.split('\n')) {
    const hit = /REINTERP vmap function=(\S+) .*asked=(\d+) found=(\d+) missing=(\d+) rules=(\S+)/.exec(line)
    if (!hit) continue
    const [, fn, asked, found, missing, rule] = hit
    if (asked !== '1' || found !== '1' || missing !== '0') {
        throw new Error(`${fn}: asked=${asked} found=${found} missing=${missing}`)
    }
    hits.set(fn, rule)
}

// The keys a law is filed under, read off the table: a law is filed under every operator its head
// names -- `+` is a group, so one law answers for each of its operators -- and a law no key holds
// is a law no transform can reach.
function keysOfLaw(rule) {
    const keys = [...table].filter(([, rules]) => rules.includes(rule)).map(([key]) => key)
    if (keys.length === 0) throw new Error(`${rule}: the table files it under no key`)
    return keys
}

const wrong = []
const lawKeys = new Map()
for (const fn of expected) {
    const rule = hits.get(fn)
    if (!rule) {
        wrong.push(`${fn} reached no law`)
        continue
    }
    try {
        lawKeys.set(fn, keysOfLaw(rule))
    } catch (error) {
        wrong.push(error.message)
    }
}
if (wrong.length > 0) throw new Error(wrong.join('\n'))
if (hits.size !== expected.length) {
    throw new Error(`the transform hit ${hits.size} functions, the program writes ${expected.length}`)
}

// ---- the axis word is not part of the key ----
// `sum<0>(xs)` and `sum(xs)` are two laws (the axis form keeps the axis it reduced over, the whole
// form does not), and both are filed under the reduction's own operator, so they answer one key
// between them: the transform asks by the node's operator and the ports choose between the two.
for (const [whole, axis] of axisPairs) {
    const wholeRule = hits.get(whole)
    const axisRule = hits.get(axis)
    if (wholeRule === axisRule) {
        throw new Error(`${whole} and ${axis} reached the same law ${wholeRule}: the axis form is its own law`)
    }
    const wholeKeys = lawKeys.get(whole).join(',')
    const axisKeys = lawKeys.get(axis).join(',')
    if (wholeKeys !== axisKeys) {
        throw new Error(`${whole} is filed under [${wholeKeys}], ${axis} under [${axisKeys}]: one key`)
    }
}

// ---- the eight laws this run exists for ----
// The ones a reader of the *tail* of the table's output does not see (the plan report elides the
// head of a long stdout as `... N line(s) before`, which is what made a complete table look like a
// table of twelve): the five arithmetic primitives and three of the arg*/reduction family. Each
// must be a row of the table, and no two of them may be filed under the same set of keys -- two
// laws filed alike would be two rows a transform could not choose between.
const eight = ['times', 'plus', 'negate', 'minus', 'divide', 'row_argmax', 'row_argmin', 'row_sum']
const eightSets = eight.map((fn) => lawKeys.get(fn))
for (const [index, keys] of eightSets.entries()) {
    if (keys === undefined || keys.length === 0) {
        throw new Error(`the table holds no key for ${eight[index]}`)
    }
}
const shapes = new Set(eightSets.map((keys) => keys.join(',')))
if (shapes.size !== eight.length) {
    throw new Error(`the eight laws are filed under ${shapes.size} distinct key set(s), not ${eight.length}`)
}

console.log(
    `keys=${table.size} looked=${looked.size} hit=${hits.size} ` +
        `six_eights=${eight.length} first=${[...table.keys()][0]} last=${[...table.keys()].at(-1)}`
)