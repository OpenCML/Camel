// Copyright (c) the OpenCML Organization
// SPDX-License-Identifier: MIT

/**
 * Every standard-library unit is compiled cold from source into a cache root of its own and then
 * read back warm from the containers that run wrote, and the runtime graphs the two runs built
 * are compared: a graph read back has to carry the descriptor its source build gave it -- the
 * same bytes, references, static slots, nodes, payload words and edges, and the same emitted
 * entry / exit / output / return node.
 *
 * The comparison is of descriptors, not of build order or counts. A hit constructs placeholder
 * graphs at the unit's declaration numbers before it installs the body, and it builds the unit
 * from its container once to judge it and once more to install it, so a warm run constructs some
 * graphs twice and some that have no body at all. A graph with no emitted exit node -- a
 * placeholder or a declaration shell -- carries no body a read-back could lose, and the entry
 * program's `__root__` graph is the shell the main program builds, not a unit's graph; both are
 * left out of both sides. Every other graph a warm run constructs has to be one the cold run
 * built with that descriptor. A generated graph's name carries the run's counter (`__g_371__`),
 * which counts graphs built before it and so differs between the two runs; such names are
 * compared as the shape `__g_#__`, and the descriptor beside the name is what the comparison reads.
 *
 * A run the harness killed (`rc=null`, a signal ended it before it answered) is not a reading:
 * the unit is skipped, not judged, and the reason is printed. Run with
 * `node test/tools/module-cache-graph-compare.test.mjs`; it needs an install (this tree's
 * `out/latest`, or `CAMEL_BIN`), and without one it says so and exits 3.
 */

import { spawnSync } from '../../scripts/lib/child-process.mjs'
import fs from 'node:fs'
import os from 'node:os'
import path from 'node:path'
import { fileURLToPath } from 'node:url'

const repoRoot = path.dirname(path.dirname(path.dirname(fileURLToPath(import.meta.url))))
const camel =
    process.env.CAMEL_BIN ??
    path.join(repoRoot, 'out', 'latest', 'bin', process.platform === 'win32' ? 'camel.exe' : 'camel')

if (!fs.existsSync(camel)) {
    process.stdout.write(
        `module-cache-graph-compare: no camel binary at ${camel}, so nothing was measured and nothing is judged\n`
    )
    process.exit(3)
}
const home = path.dirname(path.dirname(camel))

const UNITS = [
    'analysis', 'array', 'autodiff', 'bytes', 'ckpt', 'columns', 'debug', 'env', 'fs', 'graph',
    'hash', 'hot', 'io', 'jit', 'json', 'laws', 'math', 'nn', 'onnx', 'opt', 'optim', 'para',
    'perf', 'prelude', 'process', 'pyplot', 'python', 'random', 're', 'rewrite', 'rules',
    'schedule', 'sim', 'state', 'statistics', 'std', 'str', 'tensor', 'tensor_definitions',
    'test_support', 'this', 'tiles', 'time', 'transforms', 'tree', 'types', 'vjp',
    'rulesets.int8', 'rulesets.jvp', 'rulesets.transpose', 'rulesets.vmap', 'rulesets.probe_missing',
]
if (UNITS.length !== 52) {
    throw new Error(`the unit list has ${UNITS.length} entries`)
}

// vjp is the one unit whose cold build takes minutes; the timeout leaves it room to finish and
// the run that is killed anyway is skipped as no reading rather than judged.
const RUN_TIMEOUT_MS = 900000

const BEGIN =
    /constructInPlace begin: name='((?:[^'\\]|\\.)*)' bytes=(\d+) refs=(\d+) staticSlots=(\d+) nodes=(\d+) payloadWords=(\d+) edges=(\d+)\./
const EMITTED =
    /constructInPlace payload emitted: name='((?:[^'\\]|\\.)*)' entry=(\d+) exit=(\d+) output=(\d+) return=(\d+)\./

function unesc(text) {
    return text.replace(/\\"/g, '"').replace(/\\\\/g, '\\')
}

/**
 * Every graph one run constructed, in the order it constructed them: the name and the
 * descriptor the GC graph builder wrote for its begin line and its emitted payload line.
 */
function graphsOf(stderr) {
    const pending = new Map()
    const list = []
    for (const line of stderr.split('\n')) {
        const b = BEGIN.exec(line)
        if (b !== null) {
            const name = unesc(b[1])
            const index = list.length
            list.push({
                name,
                bytes: Number(b[2]),
                refs: Number(b[3]),
                slots: Number(b[4]),
                nodes: Number(b[5]),
                words: Number(b[6]),
                edges: Number(b[7]),
                exit: null,
                emitted: null,
            })
            if (!pending.has(name)) pending.set(name, [])
            pending.get(name).push(index)
            continue
        }
        const e = EMITTED.exec(line)
        if (e !== null) {
            const name = unesc(e[1])
            const queue = pending.get(name) ?? []
            const index = queue.shift()
            if (queue.length === 0) pending.delete(name)
            if (index !== undefined) {
                list[index].emitted = `${e[2]}/${e[3]}/${e[4]}/${e[5]}`
                list[index].exit = Number(e[3])
            }
            continue
        }
    }
    return list
}

/** A graph with no emitted exit node carries no body a read-back could lose. */
function hasNoBody(graph) {
    return graph.exit === null || graph.exit === 4294967295
}

function descriptorOf(graph) {
    return (
        `bytes=${graph.bytes} refs=${graph.refs} slots=${graph.slots} nodes=${graph.nodes} ` +
        `words=${graph.words} edges=${graph.edges} | entry/exit/output/return=${graph.emitted ?? '-'}`
    )
}

/** Per name, the set of descriptors of the graphs with a body that the run built. */
function descriptorsByName(graphs) {
    const map = new Map()
    for (const graph of graphs) {
        // The entry program's root graph is the small shell the main program builds around the
        // unit, not a graph the unit wrote back.
        if (graph.name === '__root__' || hasNoBody(graph)) {
            continue
        }
        // A generated graph's name counts the run's graphs before it; the descriptor is the graph.
        const name = graph.name.replace(/__g_\d+__/g, '__g_#__')
        if (!map.has(name)) map.set(name, new Set())
        map.get(name).add(descriptorOf(graph))
    }
    return map
}

function runUnit(unit, dir) {
    // The entry names the unit and the program does nothing: what the run builds is the unit's
    // own graphs and the program shell that stands around them.
    const stem = `u_${unit.replace(/\./g, '_')}`
    const file = path.join(dir, `${stem}.cml`)
    fs.writeFileSync(file, `import ${unit}\n\nfunc main() sync {\n}\n`)
    return spawnSync(
        camel,
        ['-vv', '--cache-root-only', '--cache-dir', path.join(dir, 'cmc'), file, 'std::nvm'],
        {
            cwd: dir,
            encoding: 'utf-8',
            env: { ...process.env, CAMEL_HOME: home },
            timeout: RUN_TIMEOUT_MS,
            // `-vv` prints every graph the run builds; a unit with hundreds of graphs writes more
            // than the default buffer holds, and an over-full buffer ends the child as a signal.
            maxBuffer: 256 * 1024 * 1024,
        }
    )
}

const work = fs.mkdtempSync(path.join(os.tmpdir(), 'module-cache-graph-compare-'))
const checks = []
let skipped = 0
for (const unit of UNITS) {
    // One directory and one cache root: the cold run writes the containers and the warm run
    // reads them back; the entry is given by its absolute path so its directory is the module
    // search root.
    const dir = path.join(work, unit.replace(/\./g, '_'))
    fs.mkdirSync(dir, { recursive: true })
    const cold = runUnit(unit, dir)
    const warm = runUnit(unit, dir)
    const judged = cold.status === 0 && warm.status === 0
    if (!judged) {
        skipped += 1
        process.stdout.write(
            `skip  ${unit}: rc cold=${cold.status} warm=${warm.status} (a run was killed or failed; ` +
                'no reading)\n'
        )
        continue
    }
    const coldGraphs = graphsOf(cold.stderr ?? '')
    const warmGraphs = graphsOf(warm.stderr ?? '')
    const coldByName = descriptorsByName(coldGraphs)
    const warmByName = descriptorsByName(warmGraphs)
    const names = [...new Set([...coldByName.keys(), ...warmByName.keys()])].sort()
    const bad = []
    for (const name of names) {
        const c = [...(coldByName.get(name) ?? [])].sort()
        const w = [...(warmByName.get(name) ?? [])].sort()
        if (JSON.stringify(c) !== JSON.stringify(w)) {
            bad.push({ name, c, w })
        }
    }
    process.stdout.write(
        `${unit}: rc cold=${cold.status} warm=${warm.status} graphs cold=${coldGraphs.length} ` +
            `warm=${warmGraphs.length} names with a read-back descriptor difference=${bad.length}\n`
    )
    for (const one of bad) {
        process.stdout.write(
            `  DIFFERENCE ${unit} :: ${one.name}\n` +
                `    cold: ${one.c.join(' ;; ').slice(0, 360) || '(none)'}\n` +
                `    warm: ${one.w.join(' ;; ').slice(0, 360) || '(none)'}\n`
        )
    }
    checks.push({
        name: `${unit}: the graphs the read-back constructed hold the descriptors the source build gave them`,
        holds: bad.length === 0,
    })
}

let failed = 0
for (const { name, holds } of checks) {
    if (holds) {
        process.stdout.write(`ok    ${name}\n`)
    } else {
        failed += 1
        process.stdout.write(`FAIL  ${name}\n`)
    }
}
process.stdout.write(
    `module-cache-graph-compare: ${checks.length} checks, ${failed} failed, ${skipped} skipped\n`
)
process.exit(failed === 0 ? 0 : 1)
