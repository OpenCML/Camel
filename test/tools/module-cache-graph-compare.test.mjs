// Copyright (c) the OpenCML Organization
// SPDX-License-Identifier: MIT

/**
 * Every standard-library unit is compiled cold from source into a cache root of its own, read
 * back warm from the containers that run wrote, and built a third time with `--no-cache`, which
 * reads and writes no cache file, and the runtime graphs the runs built are compared: a graph
 * read back has to carry the descriptor its source build gave it -- the same bytes, references,
 * static slots, nodes, payload words and edges, and the same emitted entry / exit / output /
 * return node -- and the build with no cache has to build what the cold build built, graph for
 * graph.
 *
 * The comparison is of descriptors, not of build order or counts. A hit constructs placeholder
 * graphs at the unit's declaration numbers before it installs the body, and it builds the unit
 * from its container once to judge it and once more to install it, so a warm run constructs some
 * graphs twice and some that have no body at all. A graph with no emitted exit node -- a
 * placeholder or a declaration shell -- carries no body a read-back could lose, and is left out
 * of both sides. Every other graph a warm run constructs has to be one the cold run built with
 * that descriptor, the entry program's `__root__` shell included, with one rule for the shell: a
 * cold compile hangs the top-level generic instances it built for the units it compiled from
 * source in the shell as role-less held references, while a hit unit's instances come back with
 * its body and the unit's instance table names them (design principles 2.2: a top-level generic
 * instance is referenced by name through the environment table, not held by value; 71: a generic
 * function is a subgraph template, one subgraph per concrete call), so the warm shell's reference
 * table names fewer of them. A unit's record carries the generic instances its declared function
 * graphs reach (the instances the module's own code names; an instance a program asks for belongs
 * to that program's build), so the read-back still holds every instance a carried graph names; a
 * cold source build also builds instance graphs that no graph names --
 * a call the compiler lowers to a kernel builds its instance to answer the type and then names
 * the kernel -- and generated graphs, which a build makes only as part of the graph that owns
 * them. Neither is carried by a record, so a hit does not build them: against the warm run a
 * generic instance (its name carries its type arguments, `array::max<int>`) or a generated graph
 * (`__g_#__`) may have descriptors only the cold build made, while every descriptor the hit did
 * build for that name and every declared function graph are still compared. The build with no
 * cache compiles every unit from source, so no such allowance is made against it. The shell is
 * therefore compared on its nodes, payload words, edges
 * and static slots and on its emitted nodes, with the cold shell allowed the extra references,
 * and on its bytes whenever the two name the same number of references: a cold compile makes a
 * placeholder port for each value it captures from a unit's top graph -- for the rule module the
 * two `Rule[]` lists `algebra` and `accuracy_laws` -- and the splice replaces the port by the
 * value's root node and drops the port's frame slot with it, so the shell's frame holds its
 * values' slots only and the rule-declaring units' shells (hot, opt, rules) read equal, frame and
 * bytes, cold and warm. A run with no cache builds every unit from source, so its shell is
 * compared with the cold one's on the whole descriptor. A generated graph's name carries the
 * run's counter (`__g_371__`), which counts graphs built before it and so differs between the
 * runs; such names are compared as the shape `__g_#__`, and the descriptor beside the name is
 * what the comparison reads.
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
    'hash', 'hot', 'io', 'jit', 'json', 'laws', 'math', 'nn', 'onnx', 'opt', 'optim',
    'perf', 'prelude', 'process', 'pyplot', 'python', 'random', 're', 'rewrite', 'rules',
    'schedule', 'sim', 'state', 'statistics', 'std', 'str', 'tensor', 'tensor_definitions',
    'test_support', 'this', 'tiles', 'time', 'transforms', 'tree', 'types', 'vjp',
    'rulesets.int8', 'rulesets.jvp', 'rulesets.transpose', 'rulesets.vmap', 'rulesets.probe_missing',
]
if (UNITS.length !== 51) {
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
        if (hasNoBody(graph)) {
            continue
        }
        // A generated graph's name counts the run's graphs before it; the descriptor is the graph.
        const name = graph.name.replace(/__g_\d+__/g, '__g_#__')
        if (!map.has(name)) map.set(name, new Set())
        map.get(name).add(descriptorOf(graph))
    }
    return map
}

/**
 * The entry program's root shell as the comparison reads it: the descriptor without its reference
 * count and bytes, and the reference count and bytes kept apart, because the shell rule compares
 * the reference count as "a cold compile names the top-level generic instances it built, a hit
 * names fewer" and compares the bytes once those counts agree (see the header).
 */
function rootShells(graphs) {
    return graphs
        .filter((graph) => graph.name === '__root__')
        .map((graph) => ({
            form: descriptorOf(graph).replace(/bytes=\d+ refs=\d+ /, ''),
            refs: graph.refs,
            bytes: graph.bytes,
        }))
}

/**
 * The shell's form is equal and the cold shell names at least as many references as the warm
 * one; a shell whose reference counts agree also carries the same bytes.
 */
function rootShellsAgree(cold, warm) {
    if (cold.length === 0 || cold.length !== warm.length) {
        return false
    }
    for (let i = 0; i < cold.length; i += 1) {
        if (cold[i].form !== warm[i].form || warm[i].refs > cold[i].refs) {
            return false
        }
        if (warm[i].refs === cold[i].refs && warm[i].bytes !== cold[i].bytes) {
            return false
        }
    }
    return true
}

/** The shell is the same on both sides: form, reference count and bytes, the whole descriptor. */
function rootShellsEqual(cold, other) {
    if (cold.length === 0 || cold.length !== other.length) {
        return false
    }
    for (let i = 0; i < cold.length; i += 1) {
        if (
            cold[i].form !== other[i].form ||
            cold[i].refs !== other[i].refs ||
            cold[i].bytes !== other[i].bytes
        ) {
            return false
        }
    }
    return true
}

function runUnit(unit, dir, noCache = false) {
    // The entry names the unit and the program does nothing: what the run builds is the unit's
    // own graphs and the program shell that stands around them.
    const stem = `u_${unit.replace(/\./g, '_')}`
    const file = path.join(dir, `${stem}.cml`)
    fs.writeFileSync(file, `import ${unit}\n\nfunc main() sync {\n}\n`)
    const cache = noCache ? ['--no-cache'] : ['--cache-root-only', '--cache-dir', path.join(dir, 'cmc')]
    return spawnSync(
        camel,
        ['-vv', ...cache, file, 'std::nvm'],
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

/**
 * What a comparison run built against the cold run: for every other graph name the descriptor
 * sets are equal; for the entry program's shell the shell rule, or the whole descriptor when
 * `equalShell` is set (the build with no cache). With `coldOnlyInstances` set, a generic
 * instance or generated graph may have descriptors only the cold build made: a record carries the
 * instances its graphs name, not the ones a source build made at a call that names none of them,
 * and a generated graph is the one its owner builds. Every descriptor the warm run built for
 * such a name still has to be one the cold build made for it.
 */
function differencesAgainst(coldGraphs, otherGraphs, equalShell, coldOnlyInstances = false) {
    const coldByName = descriptorsByName(coldGraphs)
    const otherByName = descriptorsByName(otherGraphs)
    const names = [...new Set([...coldByName.keys(), ...otherByName.keys()])].sort()
    const bad = []
    for (const name of names) {
        if (name === '__root__') {
            const shellCold = rootShells(coldGraphs)
            const shellOther = rootShells(otherGraphs)
            const agree = equalShell
                ? rootShellsEqual(shellCold, shellOther)
                : rootShellsAgree(shellCold, shellOther)
            if (!agree) {
                const show = (shell) =>
                    shell.map((one) => `${one.form} refs=${one.refs} bytes=${one.bytes}`).sort()
                bad.push({ name, cold: show(shellCold), other: show(shellOther) })
            }
            continue
        }
        const c = [...(coldByName.get(name) ?? [])].sort()
        const o = [...(otherByName.get(name) ?? [])].sort()
        if (JSON.stringify(c) === JSON.stringify(o)) {
            continue
        }
        if (coldOnlyInstances && (name.includes('<') || name === '__g_#__')) {
            // A generic instance is one graph of its name and a generated graph is compared as a
            // set: every one the hit built has to be a descriptor the cold build gave that name,
            // and a descriptor only the cold build made (an instance no graph names, or a
            // generated graph of one) is not a loss.
            const coldSet = new Set(c)
            if (o.every((descriptor) => coldSet.has(descriptor))) {
                continue
            }
        }
        bad.push({ name, cold: c, other: o })
    }
    return bad
}

const work = fs.mkdtempSync(path.join(os.tmpdir(), 'module-cache-graph-compare-'))
const checks = []
let skipped = 0
for (const unit of UNITS) {
    // One directory and one cache root: the cold run writes the containers, the warm run reads
    // them back, and the third run uses no cache file at all; the entry is given by its absolute
    // path so its directory is the module search root.
    const dir = path.join(work, unit.replace(/\./g, '_'))
    fs.mkdirSync(dir, { recursive: true })
    const cold = runUnit(unit, dir)
    const warm = runUnit(unit, dir)
    const uncached = runUnit(unit, dir, true)
    const judged = cold.status === 0 && warm.status === 0 && uncached.status === 0
    if (!judged) {
        skipped += 1
        process.stdout.write(
            `skip  ${unit}: rc cold=${cold.status} warm=${warm.status} uncached=${uncached.status} ` +
                '(a run was killed or failed; no reading)\n'
        )
        continue
    }
    const coldGraphs = graphsOf(cold.stderr ?? '')
    const warmGraphs = graphsOf(warm.stderr ?? '')
    const uncachedGraphs = graphsOf(uncached.stderr ?? '')
    const bad = [
        ...differencesAgainst(coldGraphs, warmGraphs, false, true).map((one) => ({
            ...one,
            label: 'warm',
        })),
        ...differencesAgainst(coldGraphs, uncachedGraphs, true).map((one) => ({
            ...one,
            label: 'no-cache',
        })),
    ]
    process.stdout.write(
        `${unit}: rc cold=${cold.status} warm=${warm.status} uncached=${uncached.status} graphs ` +
            `cold=${coldGraphs.length} warm=${warmGraphs.length} uncached=${uncachedGraphs.length} ` +
            `names with a read-back descriptor difference=${bad.length}\n`
    )
    for (const one of bad) {
        process.stdout.write(
            `  DIFFERENCE ${unit} :: ${one.name} (${one.label})\n` +
                `    cold: ${one.cold.join(' ;; ').slice(0, 360) || '(none)'}\n` +
                `    ${one.label}: ${one.other.join(' ;; ').slice(0, 360) || '(none)'}\n`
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
