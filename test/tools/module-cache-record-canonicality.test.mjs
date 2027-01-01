// Copyright (c) the OpenCML Organization
// SPDX-License-Identifier: MIT

/**
 * A unit's cache record belongs to the unit: the program that builds it, the entry that reached
 * it and the back end that runs it do not change what the unit's container says.
 *
 * Two programs both import `graph`; one declares the rules of `rulesets.transpose` by name and the
 * other imports `vjp`. Each is compiled cold into a cache root of its own on the two interpreter
 * back ends (`std::nvm` and `std::fvm`). The first program writes `graph` and `transpose`; the
 * second reaches `jvp` as well and writes it too. The four `graph` containers are compared byte for
 * byte: the graph block writes no process-local region origin, and names node and region attribute
 * sets by their index in the block's set table, not by the writing process's interned set number.
 * Every unit the four runs share has its record compared byte for byte, and its body compared with
 * the counter in a generated graph's name written as `__g_#__`: a generated graph is named after
 * the number of graphs its run built before it, so the name counts the run and the graph it names
 * is the same. The unit `jvp`, which declares rules whose generic functions other programs
 * instantiate, is written by the `vjp` program with no instance graph of its own: a program that
 * needs an instance writes it in itself, not in the unit that declares the rule. `transpose`
 * declares rules whose instances its own declared graphs reach, and its instance graphs are the
 * same in the four runs.
 *
 * Each entry then runs again against the cache it wrote: the warm run hits the units it reads
 * without a miss, prints what the cold run printed, and leaves every container as it was. A run
 * the harness killed (`status === null`) is judged as not reading rather than as a failure of a
 * container comparison it never made.
 *
 * Run with `node test/tools/module-cache-record-canonicality.test.mjs`. It needs an install (this
 * tree's `out/latest`, or `CAMEL_BIN`); without one it says so and exits 3.
 */

import { spawnSync } from '../../scripts/lib/child-process.mjs'
import fs from 'node:fs'
import os from 'node:os'
import path from 'node:path'
import { fileURLToPath } from 'node:url'
import { readContainer } from './unit-cache-record.mjs'

const repoRoot = path.dirname(path.dirname(path.dirname(fileURLToPath(import.meta.url))))
const camel =
    process.env.CAMEL_BIN ??
    path.join(repoRoot, 'out', 'latest', 'bin', process.platform === 'win32' ? 'camel.exe' : 'camel')

if (!fs.existsSync(camel)) {
    process.stdout.write(
        `module-cache-record-canonicality: no camel binary at ${camel}, so nothing was measured and nothing is judged\n`
    )
    process.exit(3)
}
const home = path.dirname(path.dirname(camel))

// A cold build reaches the whole closure of the entry; the vjp entry is the slow one, so the
// timeout leaves it room to finish and a run the harness killed is reported as no reading.
const RUN_TIMEOUT_MS = 900000

const ENTRIES = [
    {
        name: 'transpose_rules',
        file: 'graph_transpose.cml',
        want: '1',
        units: ['graph', 'transpose'],
        source:
            'import graph\nimport { rules as tr } from rulesets.transpose\n\nfunc main() sync {\n' +
            '    println(1)\n}\n',
    },
    {
        name: 'vjp',
        file: 'graph_vjp.cml',
        want: '2',
        units: ['graph', 'jvp', 'transpose'],
        source: 'import graph\nimport vjp\n\nfunc main() sync {\n    println(2)\n}\n',
    },
]
const BACKENDS = ['nvm', 'fvm']

const work = fs.mkdtempSync(path.join(os.tmpdir(), 'module-cache-record-canonicality-'))
for (const entry of ENTRIES) {
    fs.writeFileSync(path.join(work, entry.file), entry.source)
}

const checks = []
function check(name, holds, detail) {
    checks.push({ name, holds: Boolean(holds), detail: detail ?? '' })
}

/** One run of an entry under the given cache root, its streams trimmed to LF lines. */
function run(entry, backend, cacheDir) {
    const r = spawnSync(
        camel,
        [
            '--cache-root-only',
            '--cache-dir',
            cacheDir,
            '--time-phases',
            path.join(work, entry.file),
            `std::${backend}`,
        ],
        {
            cwd: work,
            encoding: 'utf-8',
            env: { ...process.env, CAMEL_HOME: home },
            timeout: RUN_TIMEOUT_MS,
            maxBuffer: 256 * 1024 * 1024,
        }
    )
    return {
        status: r.status,
        stdout: (r.stdout || '').replace(/\r\n/g, '\n').trim(),
        stderr: (r.stderr || '').replace(/\r\n/g, '\n'),
    }
}

/** Every phase row a report holds: its name and its detail. */
function phaseRows(stderr) {
    const rows = []
    const pattern = /"name":"((?:[^"\\]|\\.)*)","detail":"((?:[^"\\]|\\.)*)"/g
    let found
    while ((found = pattern.exec(stderr)) !== null) {
        rows.push({ name: found[1], detail: found[2] })
    }
    return rows
}

/** The last dotted part of a row's detail: the unit a cache fate names (`rulesets.jvp` -> `jvp`). */
function unitOfDetail(detail) {
    return detail.split(' ')[0].split('.').pop()
}

/** The cache rows a run recorded for the unit whose short name is `unit`. */
function cacheRowsOf(stderr, unit) {
    return phaseRows(stderr)
        .filter(
            (row) =>
                row.name.startsWith('cache.') &&
                !row.name.startsWith('cache.pending') &&
                unitOfDetail(row.detail) === unit
        )
        .map((row) => row.name)
}

/** The containers under a cache root: unit stem -> its container's bytes and sections. */
function containersOf(cacheDir) {
    const out = new Map()
    if (!fs.existsSync(cacheDir)) {
        return out
    }
    for (const fileName of fs.readdirSync(cacheDir).sort()) {
        const stem = /^(.+)-[0-9a-f]+\.cmc$/.exec(fileName)?.[1]
        if (stem === undefined) {
            continue
        }
        const bytes = fs.readFileSync(path.join(cacheDir, fileName))
        const container = readContainer(bytes)
        out.set(stem, {
            fileName,
            bytes,
            record: Buffer.from(container.record),
            body: Buffer.from(container.body),
        })
    }
    return out
}

/** A body's bytes with a generated graph's counter written as `__g_#__`. */
function normalizedBody(body) {
    return body.toString('latin1').replace(/__g_\d+__/g, '__g_#__')
}

/** How many graphs of a unit body each segment holds: 0 declared, 1 instance, 2 nested. */
function segmentsOf(body) {
    let at = 0
    const u32 = () => {
        const value = body.readUInt32LE(at)
        at += 4
        return value
    }
    const skip = (count) => {
        at += count
    }
    const u64 = () => skip(8)
    const text = () => {
        const length = u32()
        const value = body.toString('utf8', at, at + length)
        at += length
        return value
    }
    text()
    u32()
    u32()
    const graphCount = u32()
    text()
    text()
    const typeCount = u32()
    for (let i = 0; i < typeCount; i += 1) {
        text()
    }
    const originCount = u32()
    for (let i = 0; i < originCount; i += 1) {
        text()
        u64()
        u64()
        skip(4 * 4)
        text()
        const inputCount = u32()
        skip(4 * inputCount)
    }
    const counts = {}
    function graph() {
        u32()
        const segment = u32()
        text()
        text()
        const nsCount = u32()
        for (let i = 0; i < nsCount; i += 1) {
            text()
        }
        text()
        text()
        text()
        text()
        const blockLength = u32()
        skip(blockLength)
        const calleeCount = u32()
        for (let i = 0; i < calleeCount; i += 1) {
            skip(4 * 4)
            text()
            text()
        }
        const nodeOriginCount = u32()
        skip(4 * nodeOriginCount)
        const regionOriginCount = u32()
        skip(4 * regionOriginCount)
        u32()
        const subGraphCount = u32()
        skip(12 * subGraphCount)
        const nestedCount = u32()
        counts[segment] = (counts[segment] ?? 0) + 1
        for (let i = 0; i < nestedCount; i += 1) {
            graph()
        }
    }
    for (let i = 0; i < graphCount; i += 1) {
        graph()
    }
    return counts
}

const runs = []
for (const entry of ENTRIES) {
    for (const backend of BACKENDS) {
        const dir = path.join(work, `${entry.name}_${backend}`)
        fs.mkdirSync(dir, { recursive: true })
        const cacheDir = path.join(dir, 'cmc')
        const cold = run(entry, backend, cacheDir)
        runs.push({ entry, backend, cacheDir, cold, coldContainers: containersOf(cacheDir) })
    }
}

for (const one of runs) {
    const label = `${one.entry.name}/${one.backend}`
    check(
        `${label}: the cold run compiles the entry and prints its value`,
        one.cold.status === 0 && one.cold.stdout === one.entry.want,
        `exit ${one.cold.status}, stdout ${JSON.stringify(one.cold.stdout)}`
    )
    const missing = one.entry.units.filter((unit) => !one.coldContainers.has(unit))
    const misses = one.entry.units.filter((unit) =>
        cacheRowsOf(one.cold.stderr, unit).some(
            (name) => name === 'cache.hit' || name === 'cache.keymismatch'
        )
    )
    check(
        `${label}: the cold run writes the ${one.entry.units.join(', ')} containers and reads each from source`,
        missing.length === 0 && misses.length === 0,
        `missing ${JSON.stringify(missing)}, not read from source ${JSON.stringify(misses)}`
    )
}

const graphs = runs.map((one) => one.coldContainers.get('graph'))
check(
    'graph: the four containers the two entries wrote on the two back ends are byte for byte the same file',
    graphs.every((one) => one !== undefined) &&
        graphs.every((one) => one.fileName === graphs[0].fileName && one.bytes.equals(graphs[0].bytes)),
    `files ${JSON.stringify(graphs.map((one) => one?.fileName ?? null))}`
)

const common = runs.reduce(
    (shared, one) =>
        shared.filter((stem) => one.coldContainers.has(stem)),
    [...runs[0].coldContainers.keys()].sort()
)
const vjpRuns = runs.filter((one) => one.entry.units.includes('jvp'))
const sharedEnough =
    ['graph', 'transpose'].every((unit) => common.includes(unit)) &&
    common.length >= 8 &&
    vjpRuns.length === BACKENDS.length &&
    vjpRuns.every((one) => one.coldContainers.has('jvp'))
check(
    'shared: the four runs share the graph and transpose units and enough others to compare; the two vjp runs also write jvp',
    sharedEnough,
    `shared ${common.length}: ${common.join(', ')}; vjp runs ${vjpRuns.length}`
)
if (sharedEnough) {
    const recordOffenders = []
    const bodyOffenders = []
    const groups = [
        ...common.map((stem) => ({ stem, holders: runs })),
        { stem: 'jvp', holders: vjpRuns },
    ]
    for (const { stem, holders } of groups) {
        const all = holders.map((one) => one.coldContainers.get(stem))
        if (!all.every((one) => one.record.equals(all[0].record))) {
            recordOffenders.push(stem)
        }
        if (!all.every((one) => normalizedBody(one.body) === normalizedBody(all[0].body))) {
            bodyOffenders.push(stem)
        }
    }
    check(
        'shared: every unit the runs share has the same record (the four runs\' common units, and jvp between the two vjp runs)',
        recordOffenders.length === 0,
        `different records: ${recordOffenders.join(', ')}`
    )
    check(
        'shared: every unit the runs share has the same body once a generated graph\'s counter is written as __g_#__',
        bodyOffenders.length === 0,
        `different bodies: ${bodyOffenders.join(', ')}`
    )
    for (const unit of ['jvp', 'transpose']) {
        const holders = runs.filter((one) => one.coldContainers.has(unit))
        const instances = holders.map(
            (one) => segmentsOf(one.coldContainers.get(unit).body)[1] ?? 0
        )
        check(
            `${unit}: the ${holders.length} containers that carry it write the same instance graphs (${instances[0]})` +
                (unit === 'jvp'
                    ? ' and the rule-declaring unit owns no instance the entry does not need'
                    : ''),
            instances.every((count) => count === instances[0]) &&
                (unit !== 'jvp' || instances.every((count) => count === 0)),
            `instance graphs per container: ${instances.join('/')}`
        )
    }
}

for (const one of runs) {
    const label = `${one.entry.name}/${one.backend}`
    const warm = run(one.entry, one.backend, one.cacheDir)
    const after = containersOf(one.cacheDir)
    const sameContainers =
        after.size === one.coldContainers.size &&
        [...one.coldContainers.entries()].every(
            ([stem, before]) =>
                after.has(stem) &&
                after.get(stem).bytes.equals(before.bytes) &&
                after.get(stem).fileName === before.fileName
        )
    const notHit = one.entry.units.filter((unit) => {
        const rows = cacheRowsOf(warm.stderr, unit)
        return !rows.includes('cache.hit') || rows.some((name) => name === 'cache.miss' || name === 'cache.keymismatch')
    })
    check(
        `${label}: the warm run hits ${one.entry.units.join(', ')} without a miss, prints what the cold run printed and leaves every container as it was`,
        warm.status === 0 &&
            warm.stdout === one.cold.stdout &&
            notHit.length === 0 &&
            sameContainers,
        `exit ${warm.status}, stdout ${JSON.stringify(warm.stdout)}, units not hit cleanly ${JSON.stringify(notHit)}, containers kept ${sameContainers}`
    )
}

fs.rmSync(work, { recursive: true, force: true })

let failed = 0
for (const one of checks) {
    if (!one.holds) {
        failed += 1
    }
    process.stdout.write(
        `${one.holds ? 'ok  ' : 'FAIL'}  ${one.name}${one.holds ? '' : `\n      ${one.detail}`}\n`
    )
}
process.stdout.write(`module-cache-record-canonicality: ${checks.length} checks, ${failed} failed\n`)
process.stdout.write(
    failed === 0
        ? 'module-cache-record-canonicality: ok\n'
        : 'module-cache-record-canonicality: failed\n'
)
process.exit(failed === 0 ? 0 : 1)
