// Copyright (c) the OpenCML Organization
// SPDX-License-Identifier: MIT

// The E8 commit-cost program: one fixed target function, many filler functions, and a loop that
// times two spans over the target, one draft per repetition.
//
// The two spans end the same edit two ways, and the two ways are two kinds of block:
//
//   - `E8-A` is an `edit` block: one node is added and one node is replaced inside it, and closing
//     the block is the commit;
//   - `E8-B` is a `view` block: it reads the same nodes and edits none of them, so nothing is
//     committed.
//
// The commit's cost is `A - B` on the same binary in the same window. A block either edits (and
// commits when it closes) or reads (and commits nothing), so `B` is the block that reads the same
// nodes and edits none of them; the difference is what checking and encoding the commit adds on top
// of that read. The driver (`e8-commit-cost.mjs`) runs both under the two values of `--commit-check`,
// so the cost is read once for the tiered check and once for all six checks.
//
// --- the shape: many functions, one fixed edited graph ----------------------
// The size under test is the PROGRAM's, not the edited graph's: `--nodes` is how many statements the
// filler functions hold, spread over functions of at most `--per-fn` statements, and `target` -- the
// graph the edit is applied to -- is always `--target-steps` statements long. So `target`'s graph
// stays the same size at every point of the curve, which is what "the affected graph is fixed" means
// in the contract page (`internal/plans/2026-12-01-paper-data-contract.cn.md`, ① and ②), and the
// only thing that changes from 10^2 to 10^6 is how many other graphs the program carries.
//
// A single function of 10^5 statements does NOT work: the front end aborts on this binary at
// `--nodes 100000` in one function (signal 11, 27.9 s, 1.2 GB), while the same 10^5 statements
// spread over 200 functions run in 7.3 s. `--per-fn` exists for that reason, not for taste.
//
// The filler functions are called once by `main`, in order: a program that never builds them would
// not carry their graphs, and the `all` tier's question is about the graphs the program publishes.
//
// Why the blocks and no type arguments: a program reads a function with `view d = f { ... }` and
// edits it with `edit d = f { ... }`; the handles a block gives are good for as long as it runs, and
// the value of an `edit` block is the changed function, so no call names the function's type.
//
//   node benchmarks/cc/paper-data/e8-commit-gen.mjs --nodes 4000 --out <dir>   # <dir>/e8_commit.cml
//
// The emitted program prints one `E8-SIZE` line, one `E8-A` and one `E8-B` line per repetition, one
// `E8-PARTS` line (the last filler's answer, so the calls are not dropped), and one `E8-DONE` line.

import fs from 'node:fs'
import path from 'node:path'

function parseArgs(argv) {
    const args = { nodes: 4000, reps: 5, perFn: 500, targetSteps: 100, out: '.', name: 'e8_commit.cml' }
    for (let i = 0; i < argv.length; i++) {
        const arg = argv[i]
        if (arg === '--nodes') args.nodes = Number(argv[++i])
        else if (arg === '--reps') args.reps = Number(argv[++i])
        else if (arg === '--per-fn') args.perFn = Number(argv[++i])
        else if (arg === '--target-steps') args.targetSteps = Number(argv[++i])
        else if (arg === '--out') args.out = argv[++i]
        else if (arg === '--name') args.name = argv[++i]
        else throw new Error(`e8-commit-gen: unknown argument ${arg}`)
    }
    if (!Number.isInteger(args.nodes) || args.nodes < 2) {
        throw new Error('e8-commit-gen: --nodes must be an integer of at least 2')
    }
    if (!Number.isInteger(args.reps) || args.reps < 1) {
        throw new Error('e8-commit-gen: --reps must be a positive integer')
    }
    if (!Number.isInteger(args.perFn) || args.perFn < 2) {
        throw new Error('e8-commit-gen: --per-fn must be an integer of at least 2')
    }
    if (!Number.isInteger(args.targetSteps) || args.targetSteps < 2) {
        throw new Error('e8-commit-gen: --target-steps must be an integer of at least 2')
    }
    return args
}

const { nodes, reps, perFn, targetSteps, out, name } = parseArgs(process.argv.slice(2))

// A single straight dataflow line: every statement reads the one before it, so length is the only
// difference between two sizes. The shapes are the ones the integer rules fire on.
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

const calls = []
let previous = 'v0'
for (let i = 0; i < partCount; i++) {
    calls.push(`    let v${i + 1} = part${i}(${previous})`)
    previous = `v${i + 1}`
}

// One edit, two endings. The replaced node is one in the middle of the chain, so the edit does not
// shorten the chain to nothing: what the replaced node fed reads the new constant instead.
//
// The two endings are two blocks. `E8-A`'s block edits one node and closes, so closing it is the
// commit; `E8-B`'s block reads the same nodes and edits none of them, so there is nothing to commit.
// The read is not decoration: a `view` block with an empty body would measure entering the block and
// nothing else, and the number the pair is read as (`A - B`) would then be the whole cost of the edit
// rather than the cost the commit adds on top of it. Reading the node the edit would replace is the
// cheapest body that makes both blocks do the work of finding the same node.
const committing = `    edit d = target {
        let g = graphs(d)[0]
        let added = add_constant(g, index)
        let before = nodes(g)
        replace(before[before->len / 2], added)
    }`

const not_editing = `    view d = target {
        let g = graphs(d)[0]
        let before = nodes(g)
        len(inputs(before[before->len / 2]))
    }`

const totalSteps = partSteps.reduce((a, b) => a + b, 0)

const program = `// Copyright (c) the OpenCML Organization
// SPDX-License-Identifier: MIT

// Generated by benchmarks/cc/paper-data/e8-commit-gen.mjs (${totalSteps} steps over ${partCount}
// function(s), ${reps} repetitions). Not edited by hand: the size is the variable under test, and
// each span holds the whole edit. The edited graph is \`target\`, always ${targetSteps} steps.

import { graphs, add_constant, inputs, nodes, replace } from graph
import { timed } from time

// The graph the edit is applied to. Its size does not change with --nodes.
func target(x: int) => int {
${chain(targetSteps)}
}

// The filler: the rest of the program's statements, in functions of at most ${perFn} steps.
${parts.join('\n\n')}

func commit_span(index: int) => float sync {
    let (_, nanoseconds) = timed(func (u: int) => void {
${committing}
    }, index)
    'E8-A rep={} ns={}'->format<index, nanoseconds>->println
    return float(nanoseconds)
}

func read_span(index: int) => float sync {
    let (_, nanoseconds) = timed(func (u: int) => void {
${not_editing}
    }, index)
    'E8-B rep={} ns={}'->format<index, nanoseconds>->println
    return float(nanoseconds)
}

// The repetitions are a fold, so the spans are not dropped: every turn enters the graph again, and
// the turn that commits starts from the function as it stands, because the block hands the changed
// function back and the next turn reads that one.
func main() sync {
    let target_nodes = view d = target {
        len(nodes(d))
    }
    'E8-SIZE steps=${totalSteps} functions=${partCount} nodes={}'->format<target_nodes>->println

    // The filler graphs are built here, once: a program that never calls them carries no graphs.
    let v0 = 0
${calls.join('\n')}
    'E8-PARTS last={}'->format<${previous}>->println

    let run_commits = func (spans: float[], index: int) => float[] {
        spans->append<commit_span(index)>
    }
    let run_reads = func (spans: float[], index: int) => float[] {
        spans->append<read_span(index)>
    }
    let commits = (0 .. ${reps})->reduce<run_commits, []>
    let reads = (0 .. ${reps})->reduce<run_reads, []>
    'E8-DONE reps=${reps} A={} B={}'->format<commits->len, reads->len>->println
}
`

fs.mkdirSync(out, { recursive: true })
const file = path.join(out, name)
fs.writeFileSync(file, program, 'utf8')
console.log(`e8-commit-gen: wrote ${file} (${totalSteps} steps over ${partCount} function(s), edited graph ${targetSteps} steps, ${reps} repetitions)`)