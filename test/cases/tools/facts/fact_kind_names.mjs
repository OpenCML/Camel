#!/usr/bin/env node
/**
 * The kinds of fact `--facts` prints, as a list: the set the tool prints and the order it prints
 * them in, over the programs this case inspects.
 *
 * `camel inspect --facts <program>` prints one `FACT {json}` line per fact of every kind that has a
 * fact on that program, and each line names the `kind` it is about. The distinct kinds over these
 * programs, in the order the tool first prints one of each, are the fact-kind table as a reader
 * sees it: that is what "the kind table did not change" is measured on.
 *
 * Only the kind names are read. An `anchors` entry is about the graph the tool compiled, a `library`
 * says which store answers the kind, and a value is the fact itself -- none of them belongs in a
 * golden of the table. The golden holds one kind name per line, in that order.
 *
 * Both commands name the same table. `--facts` prints one line per fact of every kind that has one,
 * and `--fact <kind>` prints the lines of the single kind it is asked for: a kind the older store
 * answers is asked for by name like any other, so `core.effects` answers both ways. So this case
 * reads the printed lines; no command lists the whole table.
 *
 * Usage: node fact_kind_names.mjs --camel <path> [--write]
 *
 * `--write` records the list it just read into the golden; without it the golden is the
 * expectation, and a run that prints no `FACT` line is a failure and not an empty list -- a broken
 * run must not read as "nothing changed".
 */
import { spawnSync } from 'node:child_process'
import fs from 'node:fs'
import path from 'node:path'
import url from 'node:url'
import { takeCamel } from '../../../tools/camel-arg.mjs'

const HERE = path.dirname(url.fileURLToPath(import.meta.url))
const ROOT = path.resolve(HERE, '..', '..', '..', '..')
const GOLDEN = path.join(ROOT, 'test/plans/feat/tools/golden/facts.fact_kinds.txt')
// Every program the facts cases inspect, so the kinds that need a program of their own are read
// too: a tensor, a loop, a gradient and a body with an exit gate each ask for facts of their own.
const PROGRAMS = [
    'test/cases/tools/facts/two_functions.cml',
    'test/cases/tools/facts/conversions.cml',
    'test/cases/tools/facts/tensors_and_loops.cml',
    'test/cases/tools/facts/a_gradient_value.cml',
    'test/cases/tools/facts/a_body_exit_gate_reads_its_writes.cml'
]


function usage(message) {
    process.stderr.write(`fact_kind_names.mjs: ${message}\n`)
    process.exit(2)
}
const { camel, rest } = takeCamel(process.argv.slice(2), ROOT, usage)
if (!camel) {
    console.error('usage: fact_kind_names.mjs <camel> [--write]')
    process.exit(2)
}
const write = rest.includes('--write')

const stripAnsi = (text) => text.replace(/\x1b\[[0-9;]*m/g, '')
const runCamel = (args) => {
    const run = spawnSync(camel, args, { cwd: ROOT, encoding: 'utf8' })
    return {
        status: run.status,
        stdout: stripAnsi(run.stdout || ''),
        stderr: stripAnsi(run.stderr || '')
    }
}

const kinds = []
let facts = 0
for (const program of PROGRAMS) {
    const run = runCamel(['inspect', '--facts', program])
    if (run.status !== 0) {
        console.error(
            `[FAIL] 'inspect --facts ${program}' exited ${run.status}: the kinds are not there to read\n` +
                run.stderr
        )
        process.exit(1)
    }
    for (const line of run.stdout.split('\n')) {
        if (!line.startsWith('FACT ')) continue
        facts += 1
        const fact = JSON.parse(line.slice('FACT '.length))
        if (typeof fact.kind !== 'string' || fact.kind === '') {
            console.error(`[FAIL] a FACT line names no kind: ${line}`)
            process.exit(1)
        }
        if (!kinds.includes(fact.kind)) kinds.push(fact.kind)
    }
}
if (facts === 0 || kinds.length === 0) {
    console.error('[FAIL] no FACT line at all: an empty list is what a broken run reads like')
    process.exit(1)
}

const actual = `${kinds.join('\n')}\n`
if (write) {
    fs.mkdirSync(path.dirname(GOLDEN), { recursive: true })
    fs.writeFileSync(GOLDEN, actual)
    console.log(`[PASS] recorded ${kinds.length} kind(s) into ${path.relative(ROOT, GOLDEN)}`)
    process.exit(0)
}
if (!fs.existsSync(GOLDEN)) {
    console.error(
        `[FAIL] no golden at ${path.relative(ROOT, GOLDEN)}; the list read was:\n${actual}` +
            'run this with --write to record it'
    )
    process.exit(1)
}

const expected = fs.readFileSync(GOLDEN, 'utf8').replace(/\r\n/g, '\n')
if (expected !== actual) {
    const wanted = expected.split('\n').filter((line) => line !== '')
    const missing = wanted.filter((kind) => !kinds.includes(kind))
    const added = kinds.filter((kind) => !wanted.includes(kind))
    console.error(`[FAIL] the kind list differs from ${path.relative(ROOT, GOLDEN)}`)
    console.error(`[FAIL] expected ${wanted.length} kind(s), read ${kinds.length}:`)
    console.error(`expected:\n${expected}actual:\n${actual}`)
    // The summary comes last so that it is the line a reader of a failing run sees even when the
    // two lists are long enough for the runner to print only the end of the output.
    if (missing.length) console.error(`[FAIL] gone: ${missing.join(', ')}`)
    if (added.length) console.error(`[FAIL] new: ${added.join(', ')}`)
    process.exit(1)
}

console.log(
    `[PASS] ${kinds.length} kind(s) in the order --facts prints them, from ${facts} FACT line(s) ` +
        `over ${PROGRAMS.length} program(s)`
)