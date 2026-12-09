#!/usr/bin/env node
// Copyright (c) the OpenCML Organization
// SPDX-License-Identifier: MIT

/**
 * The gate list, as one command.
 *
 * A check that is on no list is a check nobody runs, and the cost of that is not hypothetical: the
 * reds name it twice. `frontend.ast_snapshot` went red because a `.cml`
 * change did not re-record `test/plans/feat/parse/golden/ast_hashes.txt`, and the merge that landed
 * it had run what the project called "the six gates" -- a list in somebody's memory, which did not
 * name `scripts/check-ast-hashes.mjs`, a script that existed for exactly that red. The same merge
 * left a table of handover pages with a row no page backed any more, which a documentation check
 * reports. Neither check was broken. Neither was on the list.
 *
 * So the list is this file. A number in a name goes stale -- "the six gates" was already wrong when it
 * was still being said -- so the count is printed by the run and not written anywhere else.
 *
 * What each one answers, in the order they run (cheapest and most structural first, the one that
 * starts the compiler last):
 *
 *   1  check-doc-links --all            every relative link in the reader-facing pages resolves
 *   2  check-doc-links --citations      no source is cited by line outside internal, where a
 *                                       line number is that day's reading and the index says so
 *   3  check-process-traces             no process trace in the lines a change adds (`--range`), or,
 *                                       with no range, a report of the whole tree that does not fail
 *   4  check-plan-fields                a field the entry's kind never reads is not a test, and no
 *                                       rule of test/plan-selection.json names a path that is not
 *                                       there (a rule that matches no file selects nothing)
 *   5  check-grammar --check            the grammar blocks, the token table and the node kinds agree
 *   6  headers --check                  every hand-written source carries the two-line header
 *   7  check-hook-delegation            the hook git runs is one line that hands the push to the
 *                                       one script holding the rules (.husky/pre-push)
 *   8  check-ast-hashes                 every `.cml` file's AST is the one the golden records
 *   9  check-operator-panic             every operator that can fail declares that it can
 *  10  check-generated                  every file a generator writes is byte for byte what that
 *                                       generator produces now, and the artifacts it could not
 *                                       regenerate are named rather than counted as green
 *  11  guards                           the section-7 guards of the architecture (edge kinds, effects,
 *                                       operator URIs, layer includes), each count printed beside its
 *                                       baseline in scripts/guards-baseline.json; a count above it is
 *                                       reported as a new finding, and the gate does not fail on it yet
 *
 * Exit status is 1 when any gate fails, and the summary says which ones: the first line of a failing
 * gate's block carries its number, its exit code and the exact command line, because "one of the
 * gates is red" is the least useful sentence this script could print.
 *
 * Each generated artifact has one gate that reads it. Gate 9 compares the four files the node
 * generators write, and lists the AST golden as gate 7's to read: it prints what gate 7 reported for
 * it in the same run, and says in words whether that report was a reading. It has to: an exit number
 * is a fact about a process, and "gate 8 exits 2 in this run" means gate 8 could not read the golden
 * at all (no build, no `python3`), which is the state the golden's line reads as NOT READ and the
 * summary says its own zero does not cover -- two gates' sentences composing a green over a file
 * neither of them opened was the reading this wording replaced. Reading it twice would
 * look like two pieces of evidence and be one, at the price of a whole corpus of hashing to agree
 * with the first.
 *
 * This is the whole-tree static layer: it needs no install and no build except where a gate says so
 * (8 reads the tree through the parsecheck tool, which a build produces; 10 regenerates the files the
 * node generators write and names the one that needs a build instead of passing over it). It is not
 * `scripts/release-gate.mjs`: that one runs the plan layers and the static checks a release
 * decision needs. These are the ones a change must pass before it is handed over.
 *
 *   node scripts/gates.mjs              # all of them
 *   node scripts/gates.mjs --range A..B # the process-trace gate judges the lines A..B adds
 *   node scripts/gates.mjs --list       # the list, and nothing run
 *   node scripts/gates.mjs --only 5,8   # a PARTIAL run, and it says so in the summary
 *   node scripts/gates.mjs --timeout 60 # one limit, in seconds, for every gate of this run
 *
 * A gate that never returns would block this command for ever, and an outer timeout that ended this
 * process would leave the gate running on its own. So every gate has a time limit (DEFAULT_TIMEOUT_S,
 * or the gate's own `timeoutSeconds`, or `--timeout`), and a gate that exceeds it has its whole process
 * tree killed and counts as a failed gate that did not finish -- the same line as a gate a signal
 * ended.
 */
import { spawn } from './lib/child-process.mjs'
import path from 'node:path'
import { fileURLToPath } from 'node:url'
import { DETACH_TREE, killProcessTree } from '../test/tools/kill-tree.mjs'

const ROOT = path.resolve(path.dirname(fileURLToPath(import.meta.url)), '..')

/** Seconds a gate may run. The static gates take seconds; the limit is the line between slow and stuck. */
const DEFAULT_TIMEOUT_S = 300

let GATES = [
    {
        name: 'document links: every relative link resolves',
        args: ['scripts/check-doc-links.mjs', '--all'],
    },
    {
        name: 'citations: no source cited by line outside internal',
        args: ['scripts/check-doc-links.mjs', '--citations'],
    },
    {
        name: 'process traces: none in the lines a change adds (a report of the tree when no range is given)',
        // The tree is named here rather than left to the checker's own default: a checker that
        // chose its tree from the process's directory would read a different checkout when this
        // runs from anywhere else. With a range the gate asks what the push hook asks of a push --
        // do the lines it adds carry a trace; without one it lists the whole tree and judges
        // nothing, because a tree that holds older traces is not what a change is answerable for.
        args: ['scripts/check-process-traces.mjs', '--root', ROOT, '--list'],
    },
    {
        name: 'plan fields: no field a kind does not read, no selection rule naming a path the tree lacks',
        args: ['test/tools/check-plan-fields.mjs'],
    },
    {
        name: 'grammar: the grammar blocks, the token table and the node kinds agree',
        args: ['scripts/check-grammar.mjs', '--check'],
    },
    {
        name: 'headers: every hand-written source carries the two-line header',
        args: ['scripts/headers.mjs', '--check'],
    },
    {
        name: 'hook delegation: git runs one line that hands the push to scripts/hooks/pre-push',
        args: ['scripts/check-hook-delegation.mjs'],
    },    {
        name: 'ast hashes: every .cml file is the AST the golden records',
        args: ['scripts/check-ast-hashes.mjs'],
        // Reads the whole corpus through the parser, and re-records through python when asked to.
        timeoutSeconds: 900,
    },
    {
        name: 'operator panic: every operator that can fail declares that it can',
        args: ['scripts/check-operator-panic.mjs'],
    },
    {
        name: 'generated artifacts: every generator\'s file is the bytes it produces now',
        args: ['scripts/check-generated.mjs'],
        // Runs every generator in a copy of the tree, each with its own ten-minute limit.
        timeoutSeconds: 900,
    },
    {
        name: 'architecture guards: each section-7 count against its baseline (report-only)',
        args: ['scripts/guards.mjs'],
    },
]

function usage() {
    console.log('Usage: node scripts/gates.mjs [--list] [--only N,M,...] [--range A..B] [--timeout SECONDS] [--script FILE]')
    console.log('')
    console.log('Runs the gates a change must pass before it is handed over, one after another, and')
    console.log("prints each one's exit code. Exit status 1 when any gate failed, 2 when the command line")
    console.log('is not understood (nothing is run in that case).')
    console.log('--range A..B makes the process-trace gate judge the lines that range adds instead of listing the tree.')
    console.log('--timeout SECONDS replaces the time limit of every gate; a gate over its limit is killed with its')
    console.log('whole process tree and counts as failed. --script FILE runs FILE as the only gate (the self-check of')
    console.log('this tool uses it to run a gate that does not return).')
}

/**
 * Runs one gate and says how it ended. A gate that ran out of time is killed with its process tree and
 * reported as one that did not finish, with no exit code.
 */
function runGate(gate, ran, timeoutSeconds) {
    return new Promise((resolve) => {
        let timedOut = false
        let timer = null
        const child = spawn(process.execPath, gate.args, {
            cwd: ROOT,
            stdio: 'inherit',
            env: { ...process.env, CAMEL_GATES_EXITS: JSON.stringify(ran) },
            detached: DETACH_TREE,
        })
        timer = setTimeout(() => {
            timedOut = true
            killProcessTree(child)
        }, timeoutSeconds * 1000)
        child.on('error', (error) => {
            clearTimeout(timer)
            resolve({ status: null, signal: null, timedOut, error })
        })
        child.on('close', (status, signal) => {
            clearTimeout(timer)
            resolve({ status, signal, timedOut, error: null })
        })
    })
}

async function main(argv) {
    let list = false
    let only = null
    let timeoutOverride = null
    for (let index = 0; index < argv.length; index++) {
        const argument = argv[index]
        if (argument === '--list') {
            list = true
        } else if (argument === '--only') {
            if (index + 1 >= argv.length) {
                console.error('gates: --only needs one or more gate numbers, as in --only 5,8')
                return 2
            }
            only = []
            for (const word of argv[++index].split(',')) {
                const number = Number(word.trim())
                if (!Number.isInteger(number) || number < 1 || number > GATES.length) {
                    console.error(`gates: '${word.trim()}' is not a gate number (1-${GATES.length})`)
                    return 2
                }
                only.push(number)
            }
        } else if (argument === '--range') {
            if (index + 1 >= argv.length || !/^[^.s]+..[^.s]+$/.test(argv[index + 1])) {
                console.error('gates: --range needs a range of the form A..B')
                return 2
            }
            const range = argv[++index]
            for (const gate of GATES) {
                if (gate.args[0] === 'scripts/check-process-traces.mjs') {
                    gate.args = gate.args.filter((word) => word !== '--list').concat(['--range', range])
                }
            }
        } else if (argument === '--timeout') {
            const seconds = Number(argv[index + 1])
            if (!(seconds > 0)) {
                console.error('gates: --timeout needs a number of seconds above zero, as in --timeout 120')
                return 2
            }
            timeoutOverride = seconds
            index++
        } else if (argument === '--script') {
            if (index + 1 >= argv.length) {
                console.error('gates: --script needs the path of a script')
                return 2
            }
            GATES = [{ name: `script ${argv[index + 1]}`, args: [argv[++index]] }]
        } else if (argument === '--help' || argument === '-h') {
            usage()
            return 0
        } else {
            console.error(`gates: unknown argument '${argument}'`)
            usage()
            return 2
        }
    }
    if (list) {
        for (let index = 0; index < GATES.length; index++) {
            const gate = GATES[index]
            console.log(`${index + 1}. ${gate.name}`)
            console.log(`   node ${gate.args.join(' ')}`)
        }
        return 0
    }
    const picked = only === null ? GATES.map((_, index) => index + 1) : only
    const failed = []
    // The exits of the gates that already ran, handed to the next one: a gate whose subject is another
    // gate's to read points at it with a reading rather than a guess, instead of repeating the work to
    // produce a second copy of the same evidence.
    const ran = []
    const startedAll = Date.now()
    for (const number of picked) {
        const gate = GATES[number - 1]
        const command = `node ${gate.args.join(' ')}`
        console.log(`[gate ${number}/${GATES.length}] ${gate.name}`)
        const started = Date.now()
        const limit = timeoutOverride ?? gate.timeoutSeconds ?? DEFAULT_TIMEOUT_S
        const result = await runGate(gate, ran, limit)
        const seconds = ((Date.now() - started) / 1000).toFixed(1)
        // A gate that a signal ended has no exit code, and a missing code is not a pass: `null`
        // there means the process was killed, which is a failed gate and not a green one.
        // A gate that ran out of time was killed by this process, and it is the same verdict.
        const code = result.timedOut
            ? `killed after the ${limit} s limit`
            : result.status === null
              ? `killed by ${result.signal || result.error?.message || 'a signal'}`
              : result.status
        ran.push({ number, code: result.status })
        if (code !== 0) {
            failed.push({ number, name: gate.name, code, command })
            console.log(`[gate ${number}/${GATES.length}] FAIL exit=${code} after ${seconds} s: ${command}`)
        } else {
            console.log(`[gate ${number}/${GATES.length}] ok (${seconds} s)`)
        }
    }
    const failedNumbers = new Set(failed.map((entry) => entry.number))
    const green = picked.filter((number) => !failedNumbers.has(number)).length
    const partial = picked.length === GATES.length ? '' : ` -- PARTIAL: ${picked.length} of ${GATES.length} gates ran`
    console.log(
        `gates: ${green} of ${picked.length} ran green in ${((Date.now() - startedAll) / 1000).toFixed(1)} s${partial}`,
    )
    for (const entry of failed) {
        console.log(`gates: FAIL gate ${entry.number} (${entry.name}) exit=${entry.code}: node ${entry.command.slice(5)}`)
    }
    return failed.length > 0 ? 1 : 0
}

process.exitCode = await main(process.argv.slice(2))