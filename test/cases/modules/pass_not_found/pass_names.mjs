#!/usr/bin/env node
/**
 * The pass list, as the unknown-pass diagnostic prints it: the set and the order, nothing else.
 *
 * The pipeline answers a name it cannot resolve with the list of the passes it does know
 * (`Pass <name> not found, available passes are:`, one name per line indented two spaces, its
 * description indented six). That list is the pass tables read from outside, so it is what "the
 * pass list did not change" is measured on -- and the criterion asks for the same list as before
 * the split, which is a claim about the names and their order.
 *
 * Only the names are read. A description is prose, rewritten whenever a pass reads better, and it
 * is wrapped to the terminal, so a golden that held it would go red on a reflow that changed
 * nothing. The golden this case compares against holds one printed name per line, in the order the
 * diagnostic prints them, which puts an added, removed or moved pass on one red line of a diff.
 *
 * The printed spelling is what is locked and not the registration string: a registration writes
 * `std:gc::snapshot` and the diagnostic prints `std::gc::snapshot` (the first separator is
 * normalised for reading), and the list a reader sees is the printed one.
 *
 * Usage: node pass_names.mjs --camel <path> [--write]
 *
 * `--write` records the list it just read into the golden; without it the golden is the
 * expectation, and a run whose listing cannot be read is a failure and not an empty list -- a
 * broken run must not read as "nothing changed".
 */
import { spawnSync } from 'node:child_process'
import fs from 'node:fs'
import path from 'node:path'
import url from 'node:url'
import { takeCamel } from '../../../tools/camel-arg.mjs'

const HERE = path.dirname(url.fileURLToPath(import.meta.url))
const ROOT = path.resolve(HERE, '..', '..', '..', '..')
const GOLDEN = path.join(ROOT, 'test/plans/feat/modules/golden/pass_not_found.pass_names.txt')
// The same program and the same name as the entry beside this one, so the two read one situation.
const PROGRAM = 'test/cases/modules/pass_not_found/main.cml'


function usage(message) {
    process.stderr.write(`pass_names.mjs: ${message}\n`)
    process.exit(2)
}
const { camel, rest } = takeCamel(process.argv.slice(2), ROOT, usage)
if (!camel) {
    console.error('usage: pass_names.mjs <camel> [--write]')
    process.exit(2)
}
const write = rest.includes('--write')

const stripAnsi = (text) => text.replace(/\x1b\[[0-9;]*m/g, '')
const run = spawnSync(camel, [PROGRAM, 'none_such::run', 'std::nvm'], {
    cwd: ROOT,
    encoding: 'utf8'
})
const stderr = stripAnsi(run.stderr || '')
if (run.status !== 1) {
    console.error(
        `[FAIL] naming an unknown pass exited ${run.status}, not 1: the listing is not there to read\n` +
            `${stderr}${stripAnsi(run.stdout || '')}`
    )
    process.exit(1)
}

// A name line is exactly two spaces and a name; a description is indented six, so it cannot match.
const names = []
for (const line of stderr.split('\n')) {
    const match = /^ {2}(\S+::\S*)\s*$/.exec(line.replace(/\r$/, ''))
    if (match) names.push(match[1])
}
if (names.length === 0) {
    console.error(`[FAIL] no pass name was read out of the diagnostic:\n${stderr}`)
    process.exit(1)
}

const actual = `${names.join('\n')}\n`
if (write) {
    fs.mkdirSync(path.dirname(GOLDEN), { recursive: true })
    fs.writeFileSync(GOLDEN, actual)
    console.log(`[PASS] recorded ${names.length} pass(es) into ${path.relative(ROOT, GOLDEN)}`)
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
    const missing = wanted.filter((name) => !names.includes(name))
    const added = names.filter((name) => !wanted.includes(name))
    const moved = names.filter((name, at) => wanted[at] !== undefined && wanted[at] !== name && !missing.includes(name) && !added.includes(name))
    console.error(`[FAIL] the pass list differs from ${path.relative(ROOT, GOLDEN)}`)
    console.error(`[FAIL] expected ${wanted.length} name(s), read ${names.length}:`)
    console.error(`expected:\n${expected}actual:\n${actual}`)
    // The summary comes last so that it is the line a reader of a failing run sees even when the
    // two lists are long enough for the runner to print only the end of the output.
    if (missing.length) console.error(`[FAIL] gone: ${missing.join(', ')}`)
    if (added.length) console.error(`[FAIL] new: ${added.join(', ')}`)
    if (moved.length) console.error(`[FAIL] moved: ${moved.join(', ')}`)
    process.exit(1)
}

console.log(`[PASS] ${names.length} pass(es) in the order the diagnostic lists them`)