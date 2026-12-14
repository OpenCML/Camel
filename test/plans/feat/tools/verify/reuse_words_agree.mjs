// The plan's answer for an update, read twice in one check: as the word `camel inspect --copies`
// prints for it, and as the word the code `std::cpp` writes for the same node hands the standalone
// runtime (`rt::Reuse`, camel/standalone/array.h).
//
// This is the check the "one place" rule of docs/design/arrays-memory/README.cn.md 4.3.1 needs
// while the decision is still made in the build: the reading and the generated program must name
// the same answer for the same node, in the same order. A back end that decided again would show
// here as a word that is not the reading's, and a reading that stopped reading the plan would show
// as a word the code does not have.
//
// Both words come from the same table -- `updateVerdictOf` answers the reading's row, and the
// emitter puts that same word into the call (camel/runtime/storage_reuse.h,
// src/stdlib/std/cpp/operator_rules.cpp) -- so this compares the two *uses* of the answer, not two
// computations of it: the entry runs `std::cpp` once (its stdout is the code), and this script asks
// the same executable for the reading. The case (test/cases/tools/inspect/reuse_words.cml) puts its
// updates in one graph, so the reading's rows and the code's words stand in one order.
import { execFileSync } from 'node:child_process'
import fs from 'node:fs'

const payload = JSON.parse(fs.readFileSync(process.argv[2], 'utf8'))

function fail(message) {
    console.error(message)
    process.exit(1)
}

if (payload.exit_code !== 0) {
    fail(
        `${payload.test_name}: std::cpp exited ${payload.exit_code}\n` +
            `---- output ----\n${payload.output}`
    )
}

// The reading. `camel` is the word the runner ran for this case (payload.command); the
// subcommand is the other reading of the same subject, over the same file.
const exe = payload.command.split(/\s+/)[0]
let reading
try {
    reading = execFileSync(exe, ['inspect', '--copies', payload.case_path], { encoding: 'utf8' })
} catch (error) {
    fail(
        `${payload.test_name}: camel inspect --copies failed: ` +
            `${error.stderr ?? error.message ?? String(error)}`
    )
}

// A row of the reading: the place, the operator's written name, and the plan's word. The graph
// summary lines (`updates <n> ...`) and `no-plan` lines are not rows.
const rowShape = /^COPIES (\S+:\d+:\d+) (\S+) (in-place|by-count|declared|copied|undecided)$/
const rows = reading
    .split(/\r?\n/)
    .map((line) => rowShape.exec(line))
    .filter((found) => found !== null)
    .map((found) => ({ name: found[2], word: found[3] }))

// The updates the standalone runtime names: an append, a sort rebinding, a path assignment. An
// update the writer hands to the Camel runtime through the bridge (an operator that only
// declares it reuses an operand) has no word in the code, and this check claims none for it.
const carried = /^(append|sort|set_index)/
// `undecided` and `copied` are one tag in the code: the plan deciding nothing and the plan deciding
// to copy both run the form that allocates. The reading tells them apart (that is the point of the
// word); the code has one answer for both, and this maps the reading's word onto it.
const codeOfReading = { 'in-place': 'in-place', 'by-count': 'by-count', copied: 'copied', undecided: 'copied' }
const readWords = rows
    .filter((row) => carried.test(row.name))
    .map((row) => codeOfReading[row.word])

// The code's words, in the order the code writes them. Three tags for five reading words:
// `declared` is the block's count in the code too (the declaration *is* that the leaf asks the
// array), which is `ByCount` there; and `undecided` is `Copy` (above).
const codeWords = [...payload.stdout.matchAll(/rt::Reuse::(InPlace|ByCount|Copy)\b/g)].map(
    (found) => ({ InPlace: 'in-place', ByCount: 'by-count', Copy: 'copied' })[found[1]]
)

if (readWords.length === 0) {
    fail(
        `${payload.test_name}: the case has no update the reading names and the code carries, so ` +
            `this check examines nothing\n---- the reading ----\n${reading}`
    )
}

if (codeWords.length !== readWords.length) {
    fail(
        `${payload.test_name}: the reading names ${readWords.length} update(s) and the code ` +
            `carries ${codeWords.length} word(s)\n` +
            `---- the reading ----\n${readWords.join(' ')}\n` +
            `---- the code ----\n${codeWords.join(' ')}\n` +
            `---- the reading's rows ----\n${reading}`
    )
}

const parted = []
for (let i = 0; i < readWords.length; ++i) {
    if (readWords[i] !== codeWords[i]) {
        parted.push(`${i}: reading ${readWords[i]}, code ${codeWords[i]}`)
    }
}
if (parted.length > 0) {
    fail(
        `${payload.test_name}: the two readings of the plan part:\n    ${parted.join('\n    ')}\n` +
            `---- the reading ----\n${readWords.join(' ')}\n` +
            `---- the code ----\n${codeWords.join(' ')}\n` +
            `---- the reading's rows ----\n${reading}`
    )
}

console.log(
    `${readWords.length} update(s) in the same order on both sides: ${readWords.join(' ')}`
)
