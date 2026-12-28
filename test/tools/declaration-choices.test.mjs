// Copyright (c) the OpenCML Organization
// SPDX-License-Identifier: MIT

/**
 * The type checker's records on the declaration path: a cold build of the whole standard library
 * and a warm build of it that reads the units back from their records are compared declaration by
 * declaration, in the order of the checker's choices -- what a name or a call selected, the
 * resolution's answer, a binding, a loop's, a pattern's or a lambda's facts. The two runs are the
 * same program, so a declaration has the same identity in both (its module's identity, its kind,
 * its name and its signature or structure shape) and every record of a declaration the read-back
 * path rebuilt from its declarations' text is the cold one item by item. A declaration read from
 * its recorded facts has no body text to check, so its records are the head records the cold run
 * wrote and the body records are named as not checked; the read-back path never writes a record
 * the cold run did not write.
 *
 * The run also reads the tag and resource rows a record states: every warm `cache.aux.rows` line
 * says how many of a unit's tag and resource rows state their facts and how many were installed
 * from them, the two are equal, and the count is the tag and resource row count the cold run's
 * `interface-aux-rows` line reports for that unit. A unit the warm run reads from its record
 * installs its rows; a unit it builds from its source declares its tags and resources from the
 * text and is not required to have installed rows.
 *
 * Run with `node test/tools/declaration-choices.test.mjs`. It needs an install (this tree's
 * `out/latest`, or `CAMEL_BIN`); without one it says so and exits 3, because a machine that never
 * built the tree has measured nothing and a check that answers nothing must not read as a pass.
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
        `declaration-choices: no camel binary at ${camel}, so nothing was measured and nothing is judged\n`
    )
    process.exit(3)
}
const home = path.dirname(path.dirname(camel))

const checks = []
function check(name, holds, detail) {
    checks.push({ name, holds: Boolean(holds), detail: detail ?? '' })
}

const work = fs.mkdtempSync(path.join(os.tmpdir(), 'declaration-choices-'))
const cacheRoot = path.join(work, 'cache')
const casePath = path.join(repoRoot, 'test', 'cases', 'modules', 'stdlib', 'interface_rows_all.cml')

function run(dumpFile) {
    fs.rmSync(dumpFile, { force: true })
    return spawnSync(
        camel,
        ['-vv', '--cache-root-only', '--cache-dir', cacheRoot, casePath, 'std::nop'],
        {
            cwd: work,
            encoding: 'utf-8',
            env: {
                ...process.env,
                CAMEL_HOME: home,
                CAMEL_TEST_INTERFACE_ROWS: '1',
                CAMEL_TEST_DECLARATION_CHOICES: dumpFile,
            },
            timeout: 600000,
            maxBuffer: 64 * 1024 * 1024,
        }
    )
}

/** The dump's lines: key, read path, declaration, path from the declaration's node, text. */
function readDump(file) {
    const map = new Map()
    for (const line of fs.readFileSync(file, 'utf-8').split('\n')) {
        if (!line) continue
        const parts = line.split('\t')
        if (parts.length !== 5) {
            throw new Error(`a dump line does not have five fields: ${JSON.stringify(line)}`)
        }
        const [key, readPath, declaration, at, text] = parts
        if (!map.has(key)) map.set(key, { readPath, items: new Map(), declarations: new Set() })
        const one = map.get(key)
        one.items.set(`${declaration}\u0000${at}`, text)
        one.declarations.add(declaration)
    }
    return map
}

function countPaths(dump) {
    const units = new Map()
    for (const [key, one] of dump) {
        const unit = key.slice(0, key.indexOf('|'))
        if (!units.has(unit) || one.readPath !== 'source') units.set(unit, one.readPath)
    }
    const counts = { source: 0, rows: 0, facts: 0 }
    for (const readPath of units.values()) counts[readPath] += 1
    return { units: units.size, ...counts }
}

const coldFile = path.join(work, 'cold.txt')
const warmFile = path.join(work, 'warm.txt')
const cold = run(coldFile)
const warm = run(warmFile)

check(
    'a cold run of the whole standard library checks every declaration from its source and dumps its records',
    cold.status === 0 && fs.existsSync(coldFile) && fs.statSync(coldFile).size > 0,
    `exit ${cold.status}, dump ${fs.existsSync(coldFile) ? fs.statSync(coldFile).size : 'missing'}, stderr tail ${JSON.stringify(String(cold.stderr).slice(-600))}`
)
check(
    'a warm run of the same program leaves a non-empty dump of the declarations it checked again',
    warm.status === 0 && fs.existsSync(warmFile) && fs.statSync(warmFile).size > 0,
    `exit ${warm.status}, dump ${fs.existsSync(warmFile) ? fs.statSync(warmFile).size : 'missing'}, stderr tail ${JSON.stringify(String(warm.stderr).slice(-600))}`
)

const coldDump = cold.status === 0 && fs.existsSync(coldFile) ? readDump(coldFile) : new Map()
const warmDump = warm.status === 0 && fs.existsSync(warmFile) ? readDump(warmFile) : new Map()
const coldCounts = countPaths(coldDump)
const warmCounts = countPaths(warmDump)
process.stdout.write(
    `declaration-choices: cold units=${coldCounts.units} source=${coldCounts.source} rows=${coldCounts.rows} facts=${coldCounts.facts}; ` +
        `warm units=${warmCounts.units} source=${warmCounts.source} rows=${warmCounts.rows} facts=${warmCounts.facts}\n`
)

check(
    'the warm run reads units back both from their declaration rows and from their recorded facts',
    warmCounts.rows > 0 && warmCounts.facts > 0,
    `read paths ${JSON.stringify(warmCounts)}`
)

/** Every record item of the warm run: the same declaration's same node carries the same text in
 * the cold run. Cold-only records of a declaration are its body records, allowed only where the
 * warm run read the declaration from facts; a declaration the warm tree lacks may have a head
 * line only (a declaration node a read path states as facts leaves no node). */
const problems = []
let records = 0
let bodyOnly = 0
let headOnly = 0
let missingDeclarations = 0
for (const [key, one] of warmDump) {
    const base = coldDump.get(key)
    if (base === undefined) {
        missingDeclarations += 1
        if (problems.length < 12) problems.push(`the warm run has a declaration the cold run does not: ${key}`)
        continue
    }
    for (const [where, text] of one.items) {
        const coldText = base.items.get(where)
        if (coldText === undefined) {
            if (problems.length < 12) problems.push(`the warm run writes a record the cold run has not: ${key} ${where}`)
        } else if (coldText !== text) {
            if (problems.length < 12) problems.push(`records differ: ${key} ${where}\n      cold ${coldText}\n      warm ${text}`)
        } else if (!where.endsWith('\u0000-')) {
            records += 1
        }
    }
    for (const [where, text] of base.items) {
        if (one.items.has(where)) continue
        if (where.endsWith('\u0000-')) {
            if (problems.length < 12) problems.push(`the head of a declaration differs: ${key} ${text}`)
            continue
        }
        if (one.readPath === 'facts') {
            bodyOnly += 1
        } else if (problems.length < 12) {
            problems.push(`the warm run read the declaration from its ${one.readPath} and lost a record: ${key} ${where}`)
        }
    }
}
for (const [key, one] of coldDump) {
    if (warmDump.has(key)) continue
    const withRecords = [...one.items.keys()].filter((where) => !where.endsWith('\u0000-'))
    if (withRecords.length > 0) {
        missingDeclarations += 1
        if (problems.length < 12) {
            problems.push(`the cold run has records for a declaration the warm run has not: ${key} ${withRecords[0]}`)
        }
    } else {
        headOnly += 1
    }
}
process.stdout.write(
    `declaration-choices: compared records=${records} body-records-not-checked=${bodyOnly} declarations-with-a-head-only=${headOnly}\n`
)
check(
    'every choice record the warm run writes is the record the cold run wrote for the same declaration, item by item',
    problems.length === 0,
    problems.join('\n      ')
)

/** The tag and resource rows: the cold hook reports the rows each cached unit has and the warm
 * run reports how many of a unit's tag and resource rows state their facts and how many were
 * installed from them. */
function auxRowsOf(stderr) {
    const out = new Map()
    for (const found of String(stderr).matchAll(/interface-aux-rows: unit=(\S+) rows=(\d+) tag=(\d+) resource=(\d+) compared=(\d+) unstated=(\d+)/g)) {
        out.set(found[1], { tag: Number(found[3]), resource: Number(found[4]), compared: Number(found[5]), unstated: Number(found[6]) })
    }
    return out
}
function installedAuxOf(stderr) {
    const out = new Map()
    for (const found of String(stderr).matchAll(/cache\.aux\.rows (\S+) rows=(\d+) fromRows=(\d+)\./g)) {
        out.set(found[1], { rows: Number(found[2]), fromRows: Number(found[3]) })
    }
    return out
}
const coldAux = auxRowsOf(cold.stderr)
const warmAux = installedAuxOf(warm.stderr)
/** The units the warm run read from their records: their tag and resource rows are rows of the
 * record, so those are the units that have to install them. A unit the warm run built from its
 * source declares its tags and resources from the text, whether or not its record states rows. */
const warmReadPathOf = new Map()
for (const [key, one] of warmDump) {
    const unit = key.slice(0, key.indexOf('|'))
    if (!warmReadPathOf.has(unit) || one.readPath !== 'source') warmReadPathOf.set(unit, one.readPath)
}
const auxProblems = []
let auxRows = 0
let auxFromRows = 0
let auxUnits = 0
for (const [name, installed] of warmAux) {
    auxUnits += 1
    auxRows += installed.rows
    auxFromRows += installed.fromRows
    if (installed.rows !== installed.fromRows) {
        auxProblems.push(`${name} reports ${installed.rows} tag and resource row(s) and installs ${installed.fromRows}`)
    }
    const held = coldAux.get(name)
    if (held === undefined) {
        auxProblems.push(`${name} was read from its record and the cold run reported no tag or resource row for it`)
    } else if (held.tag + held.resource !== installed.rows) {
        auxProblems.push(
            `${name} reports ${installed.rows} tag and resource row(s) and the cold run reported ${held.tag} tag and ${held.resource} resource row(s)`
        )
    }
}
for (const [name, held] of coldAux) {
    if (held.tag + held.resource === 0 || warmAux.has(name)) continue
    const readPath = warmReadPathOf.get(name)
    if (readPath !== 'rows' && readPath !== 'facts') continue
    auxProblems.push(
        `${name} has ${held.tag} tag and ${held.resource} resource row(s), was read from its ${readPath} and the warm run installed none`
    )
}
for (const one of coldAux.values()) {
    if (one.unstated !== 0) auxProblems.push(`a unit has ${one.unstated} tag or resource row(s) whose facts the cold hook did not compare`)
}
process.stdout.write(
    `declaration-choices: aux units=${auxUnits} rows=${auxRows} fromRows=${auxFromRows}\n`
)
check(
    'every unit read from its record installs each tag and resource row that states its facts',
    auxProblems.length === 0 && auxUnits > 0 && auxRows > 0 && auxRows === auxFromRows,
    auxProblems.join('\n      ')
)

fs.rmSync(work, { recursive: true, force: true })

let failed = 0
for (const one of checks) {
    if (!one.holds) failed += 1
    process.stdout.write(
        `${one.holds ? 'ok  ' : 'FAIL'}  ${one.name}${one.holds ? '' : `\n      ${one.detail}`}\n`
    )
}
process.stdout.write(`declaration-choices: ${checks.length} checks, ${failed} failed\n`)
process.exit(failed === 0 ? 0 : 1)
