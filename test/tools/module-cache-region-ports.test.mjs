// Copyright (c) the OpenCML Organization
// SPDX-License-Identifier: MIT

/**
 * A unit whose function graphs hold array comprehensions is written to the module cache and read
 * back like any other unit.
 *
 * An array comprehension `[e for x in s]` is built as a collecting LOOP: its arms are built once
 * as temporary regions, the nodes they made are erased and the regions retired, and the rounds are
 * then collected in the LOOP's body. A retired region must not name a form port -- the block
 * format holds every port of a region it writes to be a node of the graph, so a region left naming
 * a node that is gone would make the writer refuse the whole unit. A local library whose exported
 * functions use a range comprehension, a filtered comprehension, a comprehension over a stream, a
 * nested comprehension and the standard library's generic `collect` (its instance is a
 * comprehension graph of the calling unit) is therefore compiled cold and written, and the warm
 * run takes the library from its container: both answer the same, the cache-off, cold and warm
 * runs print the same bytes, and the graphs the read-back constructed carry the descriptor the
 * source build gave them -- the same bytes, references, static slots, nodes, payload words and
 * edges.
 *
 * Run with `node test/tools/module-cache-region-ports.test.mjs`. It needs an install (this tree's
 * `out/latest`, or `CAMEL_BIN`); without one it says so and exits 3.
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
        `module-cache-region-ports: no camel binary at ${camel}, so nothing was measured and nothing is judged\n`
    )
    process.exit(3)
}
const home = path.dirname(path.dirname(camel))

const checks = []
function check(name, holds, detail) {
    checks.push({ name, holds: Boolean(holds), detail: detail ?? '' })
}

const work = fs.mkdtempSync(path.join(os.tmpdir(), 'module-cache-region-ports-'))

function writeFiles(dir, files) {
    fs.mkdirSync(dir, { recursive: true })
    for (const [stem, text] of Object.entries(files)) {
        fs.writeFileSync(path.join(dir, `${stem}.cml`), text)
    }
}

/** One run of a program in `dir` with the cache rooted under `cache` and nothing read beside it. */
function run(dir, cache, extraArgs = [], entry = 'main.cml') {
    return spawnSync(
        camel,
        ['--cache-root-only', '--cache-dir', cache, ...extraArgs, path.join(dir, entry), 'std::nvm'],
        {
            cwd: dir,
            encoding: 'utf-8',
            env: { ...process.env, CAMEL_HOME: home },
            timeout: 180000,
        }
    )
}

/** One run with the cache off. */
function runOff(dir, entry = 'main.cml') {
    return spawnSync(camel, ['--no-cache', path.join(dir, entry), 'std::nvm'], {
        cwd: dir,
        encoding: 'utf-8',
        env: { ...process.env, CAMEL_HOME: home },
        timeout: 180000,
    })
}

/** One run with the report of every graph the run constructs, for the read-back comparison. */
function runVerbose(dir, cache, entry = 'main.cml') {
    return spawnSync(
        camel,
        ['-vv', '--cache-root-only', '--cache-dir', cache, path.join(dir, entry), 'std::nvm'],
        {
            cwd: dir,
            encoding: 'utf-8',
            env: { ...process.env, CAMEL_HOME: home },
            timeout: 180000,
            // `-vv` prints every graph the run builds.
            maxBuffer: 256 * 1024 * 1024,
        }
    )
}

function phaseRows(stderr) {
    const rows = []
    const pattern = /"name":"((?:[^"\\]|\\.)*)","detail":"((?:[^"\\]|\\.)*)"/g
    let found
    while ((found = pattern.exec(stderr)) !== null) {
        rows.push({ name: found[1], detail: found[2] })
    }
    return rows
}

/** The rows a run recorded for one unit: its own phases and its own cache fate. */
function rowsOf(stderr, unit) {
    return phaseRows(stderr).filter((row) => row.detail === unit || row.detail.startsWith(`${unit} `))
}

function namesOf(rows) {
    return rows.map((row) => row.name)
}

function describe(rows) {
    return rows.length === 0 ? 'no row for the unit' : rows.map((row) => `${row.name}(${row.detail})`).join(', ')
}

/** The `.cmc` containers a cache directory holds. */
function containersOf(cache) {
    if (!fs.existsSync(cache)) return []
    return fs.readdirSync(cache).filter((name) => name.endsWith('.cmc'))
}

const BEGIN =
    /constructInPlace begin: name='((?:[^'\\]|\\.)*)' bytes=(\d+) refs=(\d+) staticSlots=(\d+) nodes=(\d+) payloadWords=(\d+) edges=(\d+)\./
const EMITTED =
    /constructInPlace payload emitted: name='((?:[^'\\]|\\.)*)' entry=(\d+) exit=(\d+) output=(\d+) return=(\d+)\./

function unesc(text) {
    return text.replace(/\\"/g, '"').replace(/\\\\/g, '\\')
}

/**
 * Every graph one run constructed, in the order it constructed them: the name and the descriptor
 * the GC graph builder wrote for its begin line and its emitted payload line.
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
 * count and bytes, and the reference count kept apart, because the shell rule compares that count
 * only as "a cold compile names the top-level generic instances it built, a hit names fewer" and
 * leaves the shell's static bytes (the top-level values rebuilt on a hit) out of the comparison.
 */
function rootShells(graphs) {
    return graphs
        .filter((graph) => graph.name === '__root__')
        .map((graph) => ({
            form: descriptorOf(graph).replace(/bytes=\d+ refs=\d+ /, ''),
            refs: graph.refs,
        }))
}

/** The shell's form is equal and the cold shell names at least as many references as the warm one. */
function rootShellsAgree(cold, warm) {
    if (cold.length === 0 || cold.length !== warm.length) {
        return false
    }
    for (let i = 0; i < cold.length; i += 1) {
        if (cold[i].form !== warm[i].form || warm[i].refs > cold[i].refs) {
            return false
        }
    }
    return true
}

// A local library whose exported functions hold the shapes a comprehension lowers to: range,
// filtered, over a stream, nested, and the generic `collect` whose instance, owned by this unit,
// is itself a comprehension graph.
const LIB = `export func squares(n: int) => int[] {
    return [i * i for i in 0 .. n]
}

export func evens(n: int) => int[] {
    return [i for i in 0 .. n if i % 2 == 0]
}

export func doubled(xs: int[]) => int[] {
    let s = xs->stream
    return [x * 2 for x in s]
}

export func nested(n: int) => int[] {
    return [len([j for j in 0 .. i]) for i in 0 .. n]
}

export func collected(xs: int[]) => int[] {
    return xs->stream->collect
}
`
const MAIN = `import { squares, evens, doubled, nested, collected } from lib

func main() sync {
    println(squares(5))
    println(evens(10))
    println(doubled([1, 2, 3]))
    println(nested(4))
    println(collected([4, 5, 6]))
}
`
const EXPECTED = '[0, 1, 4, 9, 16]\n[0, 2, 4, 6, 8]\n[2, 4, 6]\n[0, 1, 2, 3]\n[4, 5, 6]\n'

{
    const dir = path.join(work, 'comprehensions')
    writeFiles(dir, { lib: LIB, main: MAIN })

    const off = runOff(dir)
    check(
        'comprehensions: the cache off prints the expected answer',
        off.status === 0 && off.stdout === EXPECTED,
        `exit ${off.status}, stdout ${JSON.stringify(off.stdout)}, stderr ${JSON.stringify(off.stderr)}`
    )

    const rowsCache = path.join(dir, 'rows-cmc')
    const cold = run(dir, rowsCache, ['--time-phases'])
    const coldRows = rowsOf(cold.stderr, 'lib')
    check(
        'comprehensions: the cold run compiles the library and writes it with its comprehensions',
        cold.status === 0 &&
            cold.stdout === EXPECTED &&
            namesOf(coldRows).includes('gir') &&
            !coldRows.some(
                (row) =>
                    row.detail.includes('not a node of the graph') ||
                    row.detail.includes('not part of this block format')
            ),
        `exit ${cold.status}, stdout ${JSON.stringify(cold.stdout)}, rows ${describe(coldRows)}`
    )
    const containers = containersOf(rowsCache)
    const container = containers.find((name) => /^lib-[0-9a-f]{8}\.cmc$/.test(name))
    const written = container === undefined ? null : fs.readFileSync(path.join(rowsCache, container))
    check(
        'comprehensions: the cold run leaves the library a container of its own',
        container !== undefined && written !== null && written.length > 0,
        `containers ${JSON.stringify(containers)}`
    )

    const warm = run(dir, rowsCache, ['--time-phases'])
    const warmRows = rowsOf(warm.stderr, 'lib')
    check(
        'comprehensions: the warm run takes the library from the cache and prints the same answer',
        warm.status === 0 &&
            warm.stdout === EXPECTED &&
            namesOf(warmRows).includes('cache.hit') &&
            !namesOf(warmRows).includes('gir') &&
            !namesOf(warmRows).some((name) => name === 'cache.miss' || name === 'cache.keymismatch'),
        `exit ${warm.status}, stdout ${JSON.stringify(warm.stdout)}, rows ${describe(warmRows)}`
    )
    const readBack = container === undefined ? null : fs.readFileSync(path.join(rowsCache, container))
    check(
        'comprehensions: the container the warm run read is the one the cold run wrote, byte for byte',
        written !== null && readBack !== null && Buffer.compare(written, readBack) === 0,
        container === undefined ? 'no container for lib' : `container ${container}, ${readBack?.length} bytes`
    )

    const bytesCache = path.join(dir, 'bytes-cmc')
    const coldAgain = run(dir, bytesCache)
    const warmAgain = run(dir, bytesCache)
    check(
        'comprehensions: the cache off, a cold run and a warm run print the same bytes',
        off.status === 0 &&
            coldAgain.status === 0 &&
            warmAgain.status === 0 &&
            off.stdout === coldAgain.stdout &&
            coldAgain.stdout === warmAgain.stdout &&
            off.stderr === coldAgain.stderr &&
            coldAgain.stderr === warmAgain.stderr,
        `exit ${[off.status, coldAgain.status, warmAgain.status]}, stdout ${JSON.stringify(
            [off.stdout, coldAgain.stdout, warmAgain.stdout]
        )}, stderr ${JSON.stringify([off.stderr, coldAgain.stderr, warmAgain.stderr])}`
    )

    const verboseCache = path.join(dir, 'verbose-cmc')
    const coldVerbose = runVerbose(dir, verboseCache)
    const warmVerbose = runVerbose(dir, verboseCache)
    const coldGraphs = graphsOf(coldVerbose.stderr ?? '')
    const warmGraphs = graphsOf(warmVerbose.stderr ?? '')
    const coldByName = descriptorsByName(coldGraphs)
    const warmByName = descriptorsByName(warmGraphs)
    const names = [...new Set([...coldByName.keys(), ...warmByName.keys()])].sort()
    const bad = []
    for (const name of names) {
        if (name === '__root__') {
            if (!rootShellsAgree(rootShells(coldGraphs), rootShells(warmGraphs))) {
                bad.push({ name, c: ['__root__'], w: ['__root__'] })
            }
            continue
        }
        const c = [...(coldByName.get(name) ?? [])].sort()
        const w = [...(warmByName.get(name) ?? [])].sort()
        if (JSON.stringify(c) !== JSON.stringify(w)) {
            bad.push({ name, c, w })
        }
    }
    check(
        'comprehensions: the graphs the read-back constructed hold the descriptor the source build gave them',
        coldVerbose.status === 0 &&
            warmVerbose.status === 0 &&
            coldByName.size > 0 &&
            bad.length === 0 &&
            names.some((name) => name.startsWith('lib::')),
        `exit ${coldVerbose.status}/${warmVerbose.status}, graphs cold=${coldGraphs.length} warm=${warmGraphs.length}, names with a difference=${bad.length}` +
            bad
                .slice(0, 4)
                .map(
                    (one) =>
                        `\n      DIFFERENCE ${one.name}\n        cold: ${one.c.slice(0, 3).join(' ;; ').slice(0, 360)}\n        warm: ${one.w.slice(0, 3).join(' ;; ').slice(0, 360)}`
                )
                .join('')
    )
}

fs.rmSync(work, { recursive: true, force: true })

let failed = 0
for (const one of checks) {
    if (!one.holds) failed += 1
    process.stdout.write(`${one.holds ? 'ok  ' : 'FAIL'}  ${one.name}${one.holds ? '' : `\n      ${one.detail}`}\n`)
}
process.stdout.write(`module-cache-region-ports: ${checks.length} checks, ${failed} failed\n`)
process.exit(failed === 0 ? 0 : 1)
