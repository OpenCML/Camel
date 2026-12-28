// Check the residency conclusion (docs/design/targets/gpu/values.cn.md 4) against the compiled graph.
//
// `TILES_RESIDENCY` is the conclusion the transfer-inserting half of the step reads, and the
// outlines the same run prints are what today's pass does with it. The relation pinned here is the
// one the plan names: a call between two graphs of one class moves no value (its parameters follow
// their arguments), and the callee's body is one region of its own, reached through that graph's
// single exec block. Its entry moves nothing -- the transfer an earlier outline left at the
// callee's entry is not there any more, and the residency numbers above say the same thing
// (`transfers: 0`); the loop's state stays on the device, so a round adds no transfer.
//
// The driver is a node script rather than a Python one so that it is not a Python test of a plan
// tagged `gpu`: it starts camel with `--devices cpu`, so there is no device to declare and nothing
// for the device-layer census (test/tools/check-cuda-visibility.mjs) to count.
import { execFileSync } from 'node:child_process'
import path from 'node:path'
import { fileURLToPath } from 'node:url'
import { takeCamel } from '../../../tools/camel-arg.mjs'

const here = path.dirname(fileURLToPath(import.meta.url))
const root = path.resolve(here, '../../../..')
// The install this case measures: `--camel <path>` names it, this tree's `out/latest/bin/camel` without it. One rule, in one place: test/tools/camel-arg.mjs.
function usage(message) {
    if (message) console.error(`resident_loop: ${message}`)
    console.error('usage: node test/cases/modules/tiles/resident_loop.mjs [--camel PATH]')
    process.exit(2)
}

const { camel: exe } = takeCamel(process.argv.slice(2), root, usage)
const kase = path.join(here, 'resident_loop.cml')

const stdout = execFileSync(exe, ['--devices', 'cpu', kase, 'tiles::compile', 'std::jgir'], {
    cwd: root,
    env: { ...process.env, CUDA_VISIBLE_DEVICES: '-1' },
    encoding: 'utf8',
    maxBuffer: 64 * 1024 * 1024,
})

const lines = stdout.split('\n')
const residency = {}
for (const line of lines) {
    if (line.startsWith('TILES_RESIDENCY ')) {
        const entry = JSON.parse(line.slice('TILES_RESIDENCY '.length))
        residency[entry.graph] = entry
    }
}
const names = Object.keys(residency)
if (names.length === 0) throw new Error(`no residency conclusion was printed: ${stdout.slice(0, 400)}`)

const step = residency.step
if (step.body !== 'device') throw new Error(`step is not a device body: ${JSON.stringify(step)}`)
// The call's parameters follow the argument's block: two device graphs, one block, no transfer.
const calls = step.calls.filter((call) => call.callee === 'twice')
if (calls.length !== 1) throw new Error(`step does not call twice once: ${JSON.stringify(step.calls)}`)
const expected = { callee: 'twice', callee_at: 'device', caller: 'device', transfers: 0 }
if (JSON.stringify(calls[0]) !== JSON.stringify(expected)) {
    throw new Error(`the call does not move its argument in one block: ${JSON.stringify(calls[0])}`)
}
// The loop's state is made on the device and read on the device, so no round transfers anything.
if (step.per_round !== 0) throw new Error(`a round transfers ${step.per_round} value(s): ${JSON.stringify(step)}`)
if (step.crossings.length !== 0) throw new Error(`the device body crosses a boundary: ${JSON.stringify(step.crossings)}`)
// A host scope calling a device graph is the boundary that does transfer, and it transfers once
// for the call, not once per value.
const main = residency.main
if (main.body !== 'host') throw new Error(`main is not a host body: ${JSON.stringify(main)}`)
const into = main.calls.filter((call) => call.callee === 'step')
if (into.length !== 1 || into[0].transfers !== 1) {
    throw new Error(`the host-to-device call does not transfer once: ${JSON.stringify(main.calls)}`)
}

// The document the pass wrote, not everything from its first brace on: `std::jgir` prints the dump
// and the program itself runs on the same stream after it, so the tail holds `main`'s own answer
// (`36.0` twice here) and a `JSON.parse` of the whole tail fails on it. Braces are counted outside
// string literals, so a `}` inside a label does not close the document early; what follows the
// closing brace -- the program's output -- is left where it is.
function girDocument(text) {
    const opening = /^\{/m.exec(text)
    if (opening === null) throw new Error(`no GIR document in the output: ${text.slice(0, 400)}`)
    let depth = 0
    let quoted = false
    let escaped = false
    for (let i = opening.index; i < text.length; i += 1) {
        const ch = text[i]
        if (quoted) {
            if (escaped) escaped = false
            else if (ch === '\\') escaped = true
            else if (ch === '"') quoted = false
        } else if (ch === '"') {
            quoted = true
        } else if (ch === '{') {
            depth += 1
        } else if (ch === '}') {
            depth -= 1
            if (depth === 0) return text.slice(opening.index, i + 1)
        }
    }
    throw new Error(`the GIR document at ${opening.index} does not close: ${text.slice(opening.index, opening.index + 400)}`)
}

// What today's outline does with that conclusion: the callee's body is one region of its own, and
// the call reaches it through the callee graph's one exec block, which retains the argument instead
// of moving it. The wrapper an earlier outline wrote as a `tiles:run_preferred_resident` node is
// that block pair now, so the node is not looked for; what is looked for is the shape that carries
// the same conclusion, and the entry that moves nothing, which the residency numbers above pin too.
const document = JSON.parse(girDocument(stdout))
const graphs = new Map(document.graphs.map((graph) => [graph.id, graph]))
const named = (name) => document.graphs.filter((graph) => graph.name === name)
const twice = named('twice')
if (twice.length !== 1) {
    throw new Error(`the document names ${twice.length} graph(s) twice: ${JSON.stringify([...graphs.keys()])}`)
}
const regions = document.graphs.filter((graph) => graph.name.startsWith('twice/tiles.region/'))
if (regions.length !== 1) {
    throw new Error(`twice is not one region: ${JSON.stringify(document.graphs.map((graph) => graph.name))}`)
}
const labels = twice[0].nodes.map((node) => node.label)
for (const block of ['tiles:exec_block', 'tiles:retain_block']) {
    const written = labels.filter((label) => label === block).length
    if (written !== 1) throw new Error(`twice writes ${written} ${block} node(s): ${JSON.stringify(labels)}`)
}
// The region belongs to that graph and is reached from it alone, so the call is the block's callee
// rather than a second copy of the body under another name.
const callers = document.graphs.filter((graph) =>
    graph.nodes.some((node) => node.callee === regions[0].id),
)
if (callers.length !== 1 || callers[0].id !== twice[0].id) {
    throw new Error(`twice's region is called from ${JSON.stringify(callers.map((graph) => graph.name))}`)
}
// The entry moves nothing: `transfers: 0` above is that conclusion, and a document that disagreed
// would have to carry a transfer node in the callee or in its region.
const moved = [...twice[0].nodes, ...regions[0].nodes].filter(
    (node) => node.label === 'tiles:download' || node.label === 'tiles:upload',
)
if (moved.length !== 0) throw new Error(`twice's entry carries ${moved.length} transfer(s)`)

console.log('Resident loop: PASS')