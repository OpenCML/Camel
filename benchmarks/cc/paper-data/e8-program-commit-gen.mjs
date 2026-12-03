// Copyright (c) the OpenCML Organization
// SPDX-License-Identifier: MIT

// The program-level commit-cost program: one program of many graphs, and one commit whose object is
// the whole program.
//
// The commit-cost fixture beside this one (`e8-commit-gen.mjs`) opens a draft on ONE graph of a wide
// program, edits that graph, and commits it: its numbers say what a graph-level commit costs while
// the program around it grows. This one asks the other question -- what a commit costs when the whole
// program is the object: one block is entered over `prog`, every graph `prog` calls is edited inside
// it, and closing the block publishes them all.
//
//   - `E8P-A` is the span of edit every graph -> close the block (the commit);
//   - `E8P-B` is the span of the block that reads the program and hands nothing back (no commit).
//
// The cost is `A - B` on one binary in one window: entering the program is in both spans, so the
// difference is what checking and encoding a program-level commit adds on top of the read. A block
// either edits (and commits when it closes) or reads (and commits nothing), so `B` is the block that
// reads the same nodes and edits none of them. The `--commit-
// check` tier is the caller's, as in the graph-level fixture: `tiered` asks the graphs the commit
// re-encoded, `all` asks every graph the program publishes.
//
// --- the shape --------------------------------------------------------------
// `--nodes` statements are spread over functions of at most `--per-fn` statements (a single 10^5
// statement function aborts the front end on this binary; the same statements over 200 functions
// compile), and `prog` calls every one of them once, in order, so every part's graph is in the
// program's closure and the draft over `prog` carries all of them. The edits walk `graphs(d)` -- the
// draft's graphs, `d` included -- and give each graph one added constant and one replaced node.
//
// The counts are printed once, before the spans: how many graphs the program has, how many nodes they
// hold together, how many functions and calls it was written from, and how many graphs one commit of
// it edited. The counts are the reading that says the object was the program and not one graph.
//
//   node benchmarks/cc/paper-data/e8-program-commit-gen.mjs --nodes 4000 --out <dir>
//
// The emitted program prints one `E8P-SIZE` line, one `E8P-COMMITTED`/`E8P-NOT-EDITED` line per span,
// one `E8P-A`/`E8P-B` line per repetition, and one `E8P-DONE` line.

import fs from 'node:fs'
import path from 'node:path'

function parseArgs(argv) {
    const args = { nodes: 4000, reps: 5, perFn: 500, out: '.', name: 'e8_program_commit.cml' }
    for (let i = 0; i < argv.length; i++) {
        const arg = argv[i]
        if (arg === '--nodes') args.nodes = Number(argv[++i])
        else if (arg === '--reps') args.reps = Number(argv[++i])
        else if (arg === '--per-fn') args.perFn = Number(argv[++i])
        else if (arg === '--out') args.out = argv[++i]
        else if (arg === '--name') args.name = argv[++i]
        else throw new Error(`e8-program-commit-gen: unknown argument ${arg}`)
    }
    if (!Number.isInteger(args.nodes) || args.nodes < 2) {
        throw new Error('e8-program-commit-gen: --nodes must be an integer of at least 2')
    }
    if (!Number.isInteger(args.reps) || args.reps < 1) {
        throw new Error('e8-program-commit-gen: --reps must be a positive integer')
    }
    if (!Number.isInteger(args.perFn) || args.perFn < 2) {
        throw new Error('e8-program-commit-gen: --per-fn must be an integer of at least 2')
    }
    return args
}

const { nodes, reps, perFn, out, name } = parseArgs(process.argv.slice(2))

// A straight dataflow line: every statement reads the one before it, so length is the only difference
// between two sizes, and the shapes are the ones the integer rules fire on.
function chain(n) {
    const body = []
    body.push('    let a0 = x + 0')
    for (let i = 1; i < n; i++) {
        body.push(i % 2 === 1 ? `    let a${i} = a${i - 1} * 1` : `    let a${i} = a${i - 1} + 0`)
    }
    body.push(`    return a${n - 1}`)
    return body.join('\n')
}

const partCount = Math.max(1, Math.ceil(nodes / perFn))
const partSteps = Array.from({ length: partCount }, (_, i) => Math.min(perFn, Math.max(2, nodes - i * perFn)))
const parts = partSteps.map((steps, i) => `func part${i}(x: int) => int {\n${chain(steps)}\n}`)

// `prog` calls every part once: a program that never calls them carries no graphs, and the object of
// this fixture's commit is the closure of `prog`.
const calls = []
let previous = 'x'
for (let i = 0; i < partCount; i++) {
    calls.push(`    let v${i + 1} = part${i}(${previous})`)
    previous = `v${i + 1}`
}

// One span, two kinds of block: the one that edits ends by committing the program it edited, the
// one that reads commits nothing. `edited` is how many graphs the program is, taken in a `view` block
// before the edit, and the span that reads the same nodes prints the same number, so the two lines stay
// comparable.
const spanBody = (opening, tag, label) => `func ${label}(index: int) => float sync {
    let (_, nanoseconds) = timed(func (u: int) => void {
        let edited = view d = prog {
            len(graphs(d))
        }
${opening}
        '${tag} edited={}'->format<edited>->println
    }, index)
    '${label === 'commit_span' ? 'E8P-A' : 'E8P-B'} rep={} ns={}'->format<index, nanoseconds>->println
    return float(nanoseconds)
}`

// The span that commits: every graph of the program gets one added constant and one replaced node,
// and closing the block publishes them. The loop is a `loop` and not a `reduce` over a closure
// because the graphs are block handles: they are good for as long as the block runs and cannot be
// carried into a closure of their own.
const committing = `        let committed = (edit d = prog {
            let gs = graphs(d)
            loop i = 0 while i < len(gs) do {
                let g = gs[i]
                let a = add_constant(g, u + i)
                let ns = nodes(g)
                replace(ns[ns->len / 2], a)
                i + 1
            }
        }) !! prog`

// The span that does not edit: the block reads the program and hands nothing back, so nothing is
// committed -- the same nodes read, none of them changed.
const not_editing = `        // reading the program, editing nothing: nothing is committed`

const totalSteps = partSteps.reduce((a, b) => a + b, 0)

const program = `// Copyright (c) the OpenCML Organization
// SPDX-License-Identifier: MIT

// Generated by benchmarks/cc/paper-data/e8-program-commit-gen.mjs (${totalSteps} steps over
// ${partCount} function(s), ${reps} repetitions). Not edited by hand: the size is the variable under
// test. One block is entered over \`prog\`, every graph of it is edited, and closing the block
// publishes them.

import { graphs, add_constant, replace, nodes } from graph
import { Graph } from graph
import { timed } from time

// The program under test: every part is called once, so its graph is in the program's closure.
func prog(x: int) => int {
${calls.join('\n')}
    return ${previous}
}

// The filler: the rest of the program's statements, in functions of at most ${perFn} steps.
${parts.join('\n\n')}

func sum_nodes(total: int, g: Graph) => int {
    return total + nodes(g)->len
}

${spanBody(committing, 'E8P-COMMITTED', 'commit_span')}

${spanBody(not_editing, 'E8P-NOT-EDITED', 'read_span')}

// The repetitions are a fold, so the spans are not dropped: every turn enters the program again, and
// the turn that commits starts from the program as it stands, because the block hands the changed
// function back and the next turn reads that one.
func main() sync {
    let counts = view d = prog {
        let gs = graphs(d)
        [len(gs), gs->reduce<sum_nodes, 0>]
    }
    'E8P-SIZE steps=${totalSteps} functions=${partCount} calls=${partCount} graphs={} nodes={}'->format<counts[0], counts[1]>->println

    let run_commits = func (spans: float[], index: int) => float[] {
        spans->append<commit_span(index)>
    }
    let run_reads = func (spans: float[], index: int) => float[] {
        spans->append<read_span(index)>
    }
    let commits = (0 .. ${reps})->reduce<run_commits, []>
    let reads = (0 .. ${reps})->reduce<run_reads, []>
    'E8P-DONE reps=${reps} A={} B={}'->format<${reps}, commits->len, reads->len>->println
}
`

fs.mkdirSync(out, { recursive: true })
const file = path.join(out, name)
fs.writeFileSync(file, program, 'utf8')
console.log(
    `e8-program-commit-gen: wrote ${file} (${totalSteps} steps over ${partCount} function(s), one commit per repetition, ${reps} repetitions)`,
)