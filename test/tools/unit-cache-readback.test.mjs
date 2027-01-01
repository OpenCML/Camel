// Copyright (c) the OpenCML Organization
// SPDX-License-Identifier: MIT

/**
 * The module cache's read and write sides, as a run shows them: the container beside a unit's
 * source is read after the unit is declared, and the `--time-phases` report says what it answered.
 *
 * A function-only unit is written as a body and taken on the next run: the warm run has a
 * `cache.hit` for the imported unit and no `gir` row for it, while the entry module still compiles
 * from source and misses. A unit with a top-level value is written and taken the same way: the
 * body holds its function graphs, the hit builds the values from their declarations, and the
 * captures the body recorded are handed to the cached graphs by their callers, so the warm run
 * prints the bytes the cold one prints. A unit whose function body builds a generic instance is
 * written with the instance in a second segment of its body, under the instance's key: the warm
 * run binds the instance graph at a number of the program's own and the table names it, so a second
 * unit that asks for the same instance calls it by that name. A unit
 * whose graph names a native type
 * a module registered is written and taken the same way, under a cache root of the run's own so the
 * containers such a
 * program writes for the standard library's generic-only units stay out of the shared install: the
 * type's stable description is the module and name the module registered the type under. A unit
 * that holds a graph its body cannot carry, such as a lambda inside a top-level value, still misses
 * and compiles from source. A body whose operator
 * table is emptied while its blocks still name operators is refused by the trial load and the unit
 * compiles from source, with nothing said on a default run. The run's own output does not move
 * between cold, warm and `--no-cache`.
 *
 * The key checks are done against the container a real run wrote, one field at a time, so they see
 * the reader's order (the source key in both stages, then imports, compiler, graph format and
 * options) without this script having to know the build's fingerprints. A test that writes a
 * container of its own still uses the same shape `unit_cache.cpp` reads.
 *
 * Run with `node test/tools/unit-cache-readback.test.mjs`. It needs an install (this tree's
 * `out/latest`, or `CAMEL_BIN`); without one it says so and exits 3, because a machine that never
 * built the tree has measured nothing and a check that answers nothing must not read as a pass.
 */

import { spawnSync } from '../../scripts/lib/child-process.mjs'
import crypto from 'node:crypto'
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
    process.stdout.write(`unit-cache-readback: no camel binary at ${camel}, so nothing was measured and nothing is judged\n`)
    process.exit(3)
}
const home = path.dirname(path.dirname(camel))

const checks = []
function check(name, holds, detail) {
    checks.push({ name, holds: Boolean(holds), detail: detail ?? '' })
}
function skipped(name, reason) {
    checks.push({ name, holds: true, detail: '', skipped: reason })
}

const work = fs.mkdtempSync(path.join(os.tmpdir(), 'unit-cache-'))

const LIB = `func twice(x: int) => int {
    return x + x
}

export func scale(x: int) => int {
    return twice(x) * 3
}
`
const MAIN = `import { scale } from lib

func main() sync {
    println(scale(7))
}
`
const VALUE_LIB = `let factor: int = 3

func twice(x: int) => int {
    return x + x
}

export func scale(x: int) => int {
    return twice(x) * factor
}
`
const VALUE_MAIN = `import { scale } from value_lib

func main() sync {
    println(scale(7))
}
`
// A unit with a top-level value that is a lambda: the lambda is a graph of its own, which a body
// carrying function graphs only cannot hold, so the unit still compiles from source.
const LAMBDA_LIB = `let base: int = 2

let add = func (a: int, b: int) => int { a + b + base }

export func use(x: int) => int {
    return add(x, 3)
}
`
const LAMBDA_MAIN = `import { use } from lambda_lib

func main() sync {
    println(use(4))
}
`
// A unit whose function body holds a capturing lambda that holds another: the inner function
// value is a static slot of the outer lambda's graph, a graph nested in the unit's declared
// function, and its signature is open while the body is built.
const NESTED_LIB = `let base: int = 2

export func use(x: int) => int {
    let outer = func (a: int) => int {
        let inner = func (b: int) => int { return b + base }
        return inner(a)
    }
    return outer(x)
}
`
const NESTED_MAIN = `import { use } from nested_lib

func main() sync {
    println(use(5))
}
`
// The same two levels with a lambda that captures nothing: its value is a static function in the
// outer lambda's body graph, so the open signature sits in that graph's static data type.
const NESTED_STATIC_LIB = `export func use(x: int) => int {
    let outer = func (a: int) => int {
        let inner = func (b: int) => int { return b + 1 }
        return inner(a)
    }
    return outer(x)
}
`
const NESTED_STATIC_MAIN = `import { use } from nested_static_lib

func main() sync {
    println(use(5))
}
`
// A unit whose function body calls a generic function: the body carries its declared graphs and
// the instance graph it built, the instance in a segment of its own under its instance key. A
// second unit calls the same generic with the same type argument: its body only names the
// instance, and the warm run resolves that name through the table the first unit's row fills.
const INSTANCE_LIB = `func twice::<T>(x: T) => T {
    return x + x
}

export func scale(x: int) => int {
    return twice(x) * 3
}
`
const INSTANCE_MAIN = `import { scale } from instance_lib

func main() sync {
    println(scale(7))
}
`
const SHARED_FIRST = `export func twice::<T>(x: T) => T {
    return x + x
}

export func one(x: int) => int {
    return twice(x)
}
`
const SHARED_SECOND = `import { twice } from shared_first

export func two(x: int) => int {
    return twice(x) + 1
}
`
const SHARED_MAIN = `import { two } from shared_second

func main() sync {
    println(two(7))
}
`
const EXPECTED_STDOUT = '42\n'
const RULE_LIB = `import { Rule } from rewrite
import { int_distribute } from rules

func keep_rule(r: Rule) => int {
    return 1
}

export func use_rule() => int {
    return keep_rule(int_distribute)
}
`
const RULE_MAIN = `import { use_rule } from rule_lib

func main() sync {
    println(use_rule())
}
`
const RULE_STDOUT = '1\n'
const ARITY_LIB = `func add3(a: int, b: int, c: int) => int {
    return a + b + c
}

export func one(x: int) => int {
    return add3(x, 2, 3)
}
`
const ARITY_MAIN = `import { one } from arity_lib

func main() sync {
    println(one(7))
}
`
// The same entry with one semantic error of its own: its diagnostic carries the unified text and
// JSON form while the imported unit falls back from its refused body.
const ARITY_DIAG_MAIN = `import { one } from arity_lib

func main() sync {
    println(one(7) + not_here)
}
`
const ARITY_STDOUT = '12\n'

function writeCase() {
    fs.writeFileSync(path.join(work, 'lib.cml'), LIB)
    fs.writeFileSync(path.join(work, 'main.cml'), MAIN)
    fs.writeFileSync(path.join(work, 'value_lib.cml'), VALUE_LIB)
    fs.writeFileSync(path.join(work, 'value_main.cml'), VALUE_MAIN)
    fs.writeFileSync(path.join(work, 'lambda_lib.cml'), LAMBDA_LIB)
    fs.writeFileSync(path.join(work, 'lambda_main.cml'), LAMBDA_MAIN)
    fs.writeFileSync(path.join(work, 'nested_lib.cml'), NESTED_LIB)
    fs.writeFileSync(path.join(work, 'nested_main.cml'), NESTED_MAIN)
    fs.writeFileSync(path.join(work, 'nested_static_lib.cml'), NESTED_STATIC_LIB)
    fs.writeFileSync(path.join(work, 'nested_static_main.cml'), NESTED_STATIC_MAIN)
    fs.writeFileSync(path.join(work, 'instance_lib.cml'), INSTANCE_LIB)
    fs.writeFileSync(path.join(work, 'instance_main.cml'), INSTANCE_MAIN)
    fs.writeFileSync(path.join(work, 'shared_first.cml'), SHARED_FIRST)
    fs.writeFileSync(path.join(work, 'shared_second.cml'), SHARED_SECOND)
    fs.writeFileSync(path.join(work, 'shared_main.cml'), SHARED_MAIN)
    fs.writeFileSync(path.join(work, 'rule_lib.cml'), RULE_LIB)
    fs.writeFileSync(path.join(work, 'rule_main.cml'), RULE_MAIN)
    fs.writeFileSync(path.join(work, 'arity_lib.cml'), ARITY_LIB)
    fs.writeFileSync(path.join(work, 'arity_main.cml'), ARITY_MAIN)
    fs.writeFileSync(path.join(work, 'arity_diag_main.cml'), ARITY_DIAG_MAIN)
}
writeCase()

/** The header fields of a container the test read, as the reader parses them. */
function fieldsOf(text) {
    return readContainer(text).fields
}

// Cache bytes are binary: a body is read and written byte for byte, so the test reads the file as
// latin1 (one character per byte) rather than UTF-8, which would rewrite bytes it cannot decode.
function putCache(text) {
    const directory = path.join(work, '__cmc__')
    fs.mkdirSync(directory, { recursive: true })
    fs.writeFileSync(path.join(directory, 'lib.cmc'), text, 'latin1')
}

function putNamedCache(stem, text) {
    const directory = path.join(work, '__cmc__')
    fs.mkdirSync(directory, { recursive: true })
    fs.writeFileSync(path.join(directory, `${stem}.cmc`), text, 'latin1')
}

function clearCache() {
    fs.rmSync(path.join(work, '__cmc__'), { recursive: true, force: true })
}

/** One run, with the phase report on standard error when asked. */
function run(extraArgs, entry = 'main.cml') {
    const result = spawnSync(camel, [...extraArgs, path.join(work, entry), 'std::nvm'], {
        cwd: work,
        encoding: 'utf-8',
        env: { ...process.env, CAMEL_HOME: home },
        timeout: 120000,
    })
    return result
}

/** The `cache.*` rows of the report: one per unit the builder asked about. */
function cacheRows(stderr) {
    return phaseRows(stderr).filter((row) => row.name.startsWith('cache.'))
}

/** The rows of the units this harness writes and reads: the ambient libraries' rows belong to
 * the installation's own cache directory and are not this case's business. */
function caseRows(stderr) {
    return cacheRows(stderr).filter(
        (row) => !row.detail.startsWith('types') && !row.detail.startsWith('prelude')
    )
}

function phaseRows(stderr) {
    const rows = []
    const pattern = /"name":"([^"]+)","detail":"([^"]*)"/g
    let found
    while ((found = pattern.exec(stderr)) !== null) {
        rows.push({ name: found[1], detail: found[2] })
    }
    return rows
}

function allNamed(rows, name) {
    return rows.length > 0 && rows.every((row) => row.name === name)
}

function describe(rows) {
    return rows.length === 0
        ? 'no cache row at all'
        : rows.map((row) => `${row.name}(${row.detail})`).join(', ')
}

function cacheFile(stem = 'lib') {
    return path.join(work, '__cmc__', `${stem}.cmc`)
}

function readCache(stem = 'lib') {
    return fs.readFileSync(cacheFile(stem), 'latin1')
}

/** Reads a little-endian 32-bit word out of a latin1 string, at a byte offset. */
function readU32At(text, at) {
    return (
        (text.charCodeAt(at) |
            (text.charCodeAt(at + 1) << 8) |
            (text.charCodeAt(at + 2) << 16) |
            (text.charCodeAt(at + 3) << 24)) >>>
        0
    )
}

/**
 * Skips one graph record of a unit body -- the record as version 15 writes it, with a nested owner
 * word in every callee entry, the graphs the record lists at its end and the nested graph records
 * after that list, recursively -- and returns the offset of the next word.
 */
function skipBodyGraph(text, at) {
    const readString = () => {
        const length = readU32At(text, at)
        at += 4 + length
    }
    at += 8 // local id, segment
    readString() // instance key
    readString() // template name
    const templateNamespace = readU32At(text, at)
    at += 4
    for (let k = 0; k < templateNamespace; k++) readString()
    readString() // instance name
    readString() // qualified name
    readString() // signature
    readString() // closed signature
    readString() // block
    const calleeCount = readU32At(text, at)
    at += 4
    for (let j = 0; j < calleeCount; j++) {
        at += 16 // external, segment, local id, nested owner
        readString() // module key
        readString() // name
    }
    const nodeOrigins = readU32At(text, at)
    at += 4 + nodeOrigins * 4
    const regionOrigins = readU32At(text, at)
    at += 4 + regionOrigins * 4
    at += 4 // graph origin
    const subGraphCount = readU32At(text, at)
    at += 4 + subGraphCount * 12 // kind, segment, local id of each listed graph
    const nestedCount = readU32At(text, at)
    at += 4
    for (let n = 0; n < nestedCount; n++) at = skipBodyGraph(text, at)
    return at
}

/** Where the unit body starts in a container, and where its first type-table entry starts. */
function bodyLayoutOf(text) {
    const start = text.indexOf('CAMELCMB')
    if (start < 0) throw new Error('the container has no unit body')
    // magic, version, segment count, graph count, unit name, interface, then the type table.
    let at = start + 8 + 4 + 4 + 4
    for (let field = 0; field < 2; ++field) {
        at += 4 + readU32At(text, at)
    }
    const count = readU32At(text, at)
    return { start, typeCountAt: at, typeCount: count, firstEntryAt: at + 4 }
}

/** The container a real run wrote, with its unit body's version changed. */
function withBadBodyVersion(text) {
    return withBodyVersion(text, 0x7f)
}

/** The container a real run wrote, with its body's version changed to `version`. */
function withBodyVersion(text, version) {
    const { start } = bodyLayoutOf(text)
    const encoded = String.fromCharCode(
        version & 0xff,
        (version >>> 8) & 0xff,
        (version >>> 16) & 0xff,
        (version >>> 24) & 0xff
    )
    return text.slice(0, start + 8) + encoded + text.slice(start + 12)
}

/** The container a real run wrote, with the first byte of its first type-table entry changed. */
function withBadTypeEntry(text) {
    const { typeCount, firstEntryAt } = bodyLayoutOf(text)
    if (typeCount < 1) throw new Error('the container has no type-table entry to change')
    // The entry is length-prefixed; its first description byte is a tag this format never writes.
    return text.slice(0, firstEntryAt + 4) + '\x00' + text.slice(firstEntryAt + 5)
}

/** The container a real run wrote, with its body's interface magic changed to one it never writes. */
function withBadBodyInterface(text) {
    const start = text.indexOf('CAMELCMB')
    if (start < 0) throw new Error('the container has no unit body')
    let at = start + 20
    const nameLength = readU32At(text, at)
    at += 4 + nameLength
    const interfaceLength = readU32At(text, at)
    if (interfaceLength < 1) throw new Error('the unit body carries no interface to change')
    return text.slice(0, at + 4) + '\x00' + text.slice(at + 5)
}

/**
 * The container a real run wrote, with the last bytes of its body cut away and its payload count
 * following: every field the body counts is no longer all there is to read.
 */
function withCutBody(text) {
    const start = text.indexOf('CAMELCMB')
    if (start < 0) throw new Error('the container has no unit body')
    const bodyLength = text.length - start
    if (bodyLength < 64) throw new Error('the container body is too short to cut')
    const kept = bodyLength - 12
    const cut = text.slice(0, start + kept)
    const headerEnd = cut.indexOf('\n\n')
    if (headerEnd < 0) throw new Error('the container has no header end')
    const header = cut
        .slice(0, headerEnd)
        .split('\n')
        .map((line) => (line.startsWith('payload ') ? `payload ${kept}` : line))
        .join('\n')
    return header + cut.slice(headerEnd)
}

/** Where a unit body's operator table sits: its count word, the count, and the end of its entries. */
function operatorTableOf(text) {
    const start = text.indexOf('CAMELCMB')
    if (start < 0) throw new Error('the container has no unit body')
    let at = start + 20
    const readString = () => {
        const length = readU32At(text, at)
        at += 4
        const value = text.slice(at, at + length)
        at += length
        return value
    }
    readString() // unit name
    readString() // interface
    const typeCount = readU32At(text, at)
    at += 4
    for (let i = 0; i < typeCount; i++) readString()
    const originCount = readU32At(text, at)
    at += 4
    for (let i = 0; i < originCount; i++) {
        readString() // source identity
        at += 8 + 8 + 4 * 4 // start, end, parent, stage, kind, synthetic
        readString() // label
        const inputs = readU32At(text, at)
        at += 4 + inputs * 4
    }
    const graphCount = readU32At(text, start + 16)
    for (let i = 0; i < graphCount; i++) {
        at = skipBodyGraph(text, at)
    }
    const countAt = at
    const count = readU32At(text, at)
    let end = at + 4
    for (let i = 0; i < count; i++) {
        const length = readU32At(text, end)
        end += 4 + length
    }
    return { countAt, count, end }
}

/**
 * The container a real run wrote, with its body's operator table emptied: the count is zeroed, the
 * entries are dropped and the header's payload count follows. The blocks keep the local operator
 * indices they named, so the body now names operators its table does not hold -- a body no writer
 * of this tree writes.
 */
function withEmptyOperatorTable(text) {
    const { countAt, count, end } = operatorTableOf(text)
    if (count < 1) throw new Error('the unit body names no operator to drop')
    const dropped = end - (countAt + 4)
    const oldPayload = Number(fieldsOf(text).payload)
    const headerEnd = text.indexOf('\n\n')
    const header = text.slice(0, headerEnd)
    const newHeader = header.replace(`payload ${oldPayload}`, `payload ${oldPayload - dropped}`)
    if (newHeader === header) throw new Error('the container header has no payload to adjust')
    return newHeader + text.slice(headerEnd, countAt) + '\x00\x00\x00\x00' + text.slice(end)
}

/** Where each graph of a unit body ends and where its callee table starts. */
function bodyGraphsOf(text) {
    const start = text.indexOf('CAMELCMB')
    if (start < 0) throw new Error('the container has no unit body')
    const graphCount = readU32At(text, start + 16)
    let at = start + 20
    const readString = () => {
        const length = readU32At(text, at)
        at += 4
        const value = text.slice(at, at + length)
        at += length
        return value
    }
    readString() // unit name
    readString() // interface
    const typeCount = readU32At(text, at)
    at += 4
    for (let i = 0; i < typeCount; i++) readString()
    const originCount = readU32At(text, at)
    at += 4
    for (let i = 0; i < originCount; i++) {
        readString() // source identity
        at += 8 + 8 + 4 * 4 // start, end, parent, stage, kind, synthetic
        readString() // label
        const inputs = readU32At(text, at)
        at += 4 + inputs * 4
    }
    const graphs = []
    for (let index = 0; index < graphCount; index++) {
        const localId = readU32At(text, at)
        at += 4
        const segment = readU32At(text, at)
        at += 4
        readString() // instance key
        readString() // template name
        const templateNamespace = readU32At(text, at)
        at += 4
        for (let k = 0; k < templateNamespace; k++) readString()
        readString() // instance name
        readString() // qualified name
        readString() // signature
        readString() // closed signature
        readString() // block
        const calleeCount = readU32At(text, at)
        at += 4
        const firstCalleeAt = at
        const callees = []
        for (let j = 0; j < calleeCount; j++) {
            const external = readU32At(text, at)
            at += 4
            const calleeSegment = readU32At(text, at)
            at += 4
            const calleeLocalId = readU32At(text, at)
            at += 4
            const nestedOwner = readU32At(text, at)
            at += 4
            const moduleKey = readString()
            const name = readString()
            callees.push({ external, segment: calleeSegment, localId: calleeLocalId, nestedOwner, moduleKey, name })
        }
        const nodeOrigins = readU32At(text, at)
        at += 4 + nodeOrigins * 4
        const regionOrigins = readU32At(text, at)
        at += 4 + regionOrigins * 4
        at += 4 // graph origin
        const subGraphCount = readU32At(text, at)
        at += 4 + subGraphCount * 12 // kind, segment, local id of each listed graph
        const nestedCount = readU32At(text, at)
        at += 4
        for (let n = 0; n < nestedCount; n++) at = skipBodyGraph(text, at)
        graphs.push({ localId, segment, calleeCount, firstCalleeAt, callees })
    }
    return graphs
}

/**
 * A body whose graph with a callee calls itself instead of its declared target. The callee's unit
 * key is empty and its id stays inside the body, so the body still passes every check made without
 * the program; binding it is where the call's argument types and the callee's ports disagree.
 * A callee the body names (a direct call written by name) is rewritten as an internal by-value
 * entry for the same graph, keeping the body a valid one for every check made without the program.
 */
function withFirstCalleeCallingItsOwnGraph(text) {
    const graph = bodyGraphsOf(text).find((one) => one.calleeCount > 0)
    if (graph === undefined) throw new Error('the unit body has no callee to redirect')
    if (readU32At(text, graph.firstCalleeAt) !== 0) {
        throw new Error('the unit body has an external callee where an internal one was expected')
    }
    const at = graph.firstCalleeAt
    const name = graph.callees[0].name
    // The entry is external 0, the callee's segment and local id, a nested owner word, an empty
    // module key and a name. An entry that names its callee is replaced by an internal by-value
    // entry for the graph itself and the body is shortened by the name's length; an entry that
    // already is internal keeps its length and only takes the graph's own segment and local id.
    const u32 = (value) =>
        String.fromCharCode(
            value & 0xff,
            (value >>> 8) & 0xff,
            (value >>> 16) & 0xff,
            (value >>> 24) & 0xff
        )
    const own = u32(graph.segment) + u32(graph.localId)
    if (name === '') {
        return text.slice(0, at + 4) + own + text.slice(at + 12)
    }
    const moduleLength = readU32At(text, at + 16)
    const nameLengthAt = at + 20 + moduleLength
    const nameLength = readU32At(text, nameLengthAt)
    const entryEnd = nameLengthAt + 4 + nameLength
    const replacement = u32(0) + own + u32(0) + u32(0) + u32(0)
    const shortened =
        text.slice(0, at) + replacement + text.slice(entryEnd)
    const split = shortened.indexOf('\n\n')
    if (split < 0) throw new Error('the container has no header boundary')
    const header = shortened.slice(0, split)
    const payload = header.match(/^payload (\d+)$/m)
    if (payload === null) throw new Error('the container has no payload count')
    const oldPayload = Number(payload[1])
    const newPayload = oldPayload - (entryEnd - at - replacement.length)
    const newHeader = header.replace(/^payload \d+$/m, `payload ${newPayload}`)
    return newHeader + shortened.slice(split)
}

/** The container a real run wrote, with one or more header fields replaced and its record and body kept. */
function withHeader(changes) {
    const split = real.indexOf('\n\n')
    const lines = real.slice(0, split).split('\n')
    for (const [name, value] of Object.entries(changes)) {
        const at = lines.findIndex((line) => line.startsWith(`${name} `))
        if (at < 0) throw new Error(`the container has no ${name} field`)
        lines[at] = `${name} ${value}`
    }
    return lines.join('\n') + real.slice(split)
}

// --- the ordinary run: cold writes a container, warm reads it, the switch turns both off --------

clearCache()
const cold = run([])
check(
    'a cold run compiles the program and prints its answer',
    cold.status === 0 && cold.stdout === EXPECTED_STDOUT,
    `exit ${cold.status}, stdout ${JSON.stringify(cold.stdout)}, stderr ${JSON.stringify(cold.stderr)}`
)
check(
    'the cold run leaves a container beside the function-only unit',
    fs.existsSync(cacheFile('lib')),
    `${cacheFile('lib')} ${fs.existsSync(cacheFile('lib')) ? 'exists' : 'was not created'}`
)
check(
    'a container is written only for a unit this slice can take',
    !fs.existsSync(cacheFile('main')),
    `${cacheFile('main')} ${fs.existsSync(cacheFile('main')) ? 'exists' : 'was not created'}`
)

const warm = run([])
check(
    'a warm run prints what the cold run printed, byte for byte',
    warm.status === 0 && warm.stdout === cold.stdout && warm.stderr === cold.stderr,
    `exit ${warm.status}, stdout ${JSON.stringify(warm.stdout)}, stderr ${JSON.stringify(warm.stderr)}`
)

const switchedOff = run(['--no-cache'])
check(
    'a run with --no-cache prints what the cold run printed, byte for byte',
    switchedOff.status === 0 &&
        switchedOff.stdout === cold.stdout &&
        switchedOff.stderr === cold.stderr,
    `exit ${switchedOff.status}, stdout ${JSON.stringify(switchedOff.stdout)}, stderr ${JSON.stringify(switchedOff.stderr)}`
)

/** One run that prints the canonical graph instead of executing the program. */
function runGraph(extraArgs, entry = 'main.cml') {
    const result = spawnSync(
        camel,
        [...extraArgs, path.join(work, entry), 'std::jgir', 'canonical=true', 'std::nop'],
        {
            cwd: work,
            encoding: 'utf-8',
            env: { ...process.env, CAMEL_HOME: home },
            timeout: 120000,
        }
    )
    return result
}

function firstDifference(left, right) {
    const common = Math.min(left.length, right.length)
    let at = 0
    while (at < common && left[at] === right[at]) at += 1
    if (at === common && left.length === right.length) {
        return 'the texts are equal'
    }
    const from = Math.max(0, at - 40)
    return `at byte ${at}: ${JSON.stringify(left.slice(from, at + 80))} != ${JSON.stringify(right.slice(from, at + 80))}`
}

clearCache()
const coldGraph = runGraph([])
const warmGraph = runGraph([])
const offGraph = runGraph(['--no-cache'])
check(
    'a warm run reads the graph a cold run wrote, byte for byte',
    warmGraph.status === 0 &&
        coldGraph.status === 0 &&
        warmGraph.stdout === coldGraph.stdout,
    `exit ${coldGraph.status}/${warmGraph.status}, ${coldGraph.stdout.length}/${warmGraph.stdout.length} bytes, ${firstDifference(coldGraph.stdout, warmGraph.stdout)}`
)
check(
    'a run with --no-cache reads the graph a cold run wrote, byte for byte',
    offGraph.status === 0 &&
        coldGraph.status === 0 &&
        offGraph.stdout === coldGraph.stdout,
    `exit ${coldGraph.status}/${offGraph.status}, ${coldGraph.stdout.length}/${offGraph.stdout.length} bytes, ${firstDifference(coldGraph.stdout, offGraph.stdout)}`
)

// --- the module-import cases whose canonical graph once carried a call's sync edge only warm -----
// Each program is compiled in five separate processes against one cache root: the first is cold,
// the later ones read the imported units warm. The graph must be the same bytes in every process,
// including the effect chain's first node, whose `sync` input must not depend on the cache state.

const FRONT_END_CASES = [
    ['d5_overload', 'test/cases/compile/module_imports/d5_overload.cml'],
    ['d5_qualified', 'test/cases/compile/module_imports/d5_qualified.cml'],
    ['d5_same_twice', 'test/cases/compile/module_imports/d5_same_twice.cml'],
    ['by_module', 'test/cases/consistency/imported_value/by_module.cml'],
    ['by_name', 'test/cases/consistency/imported_value/by_name.cml'],
]

function runFrontEndCase(cacheRoot, caseFile) {
    return spawnSync(
        camel,
        [
            '--diag-format',
            'json',
            '--color',
            'never',
            '--max-errors',
            '0',
            '--time-phases',
            '--cache-dir',
            cacheRoot,
            path.resolve(repoRoot, caseFile),
            'std::jgir canonical=true',
            'std::nop',
        ],
        {
            cwd: repoRoot,
            encoding: 'utf-8',
            env: { ...process.env, CAMEL_HOME: home },
            timeout: 120000,
        }
    )
}

const frontEndCache = path.join(work, 'front-end-cache')
fs.rmSync(frontEndCache, { recursive: true, force: true })
for (const [name, caseFile] of FRONT_END_CASES) {
    const graphs = []
    let hits = 0
    let failure = ''
    for (let round = 0; round < 5; round++) {
        const result = runFrontEndCase(frontEndCache, caseFile)
        if (result.status !== 0) {
            failure = `process ${round + 1} exited ${result.status}: ${String(result.stderr).slice(0, 1600)}${String(result.stdout).slice(0, 200)}`
            break
        }
        graphs.push(result.stdout)
        hits += cacheRows(result.stderr).filter((row) => row.name === 'cache.hit').length
    }
    const baseline = graphs[0] ?? ''
    let difference = ''
    for (let round = 1; round < graphs.length; round++) {
        if (graphs[round] !== baseline) {
            difference = `process ${round + 1}: ${firstDifference(baseline, graphs[round])}`
            break
        }
    }
    check(
        `${name} keeps one canonical graph across five separate processes`,
        graphs.length === 5 && difference === '' && hits > 0,
        `${failure || (graphs.length !== 5 ? `only ${graphs.length} process(es) finished` : 'graphs match')}${difference ? `, ${difference}` : ''}, ${baseline.length} bytes, ${hits} cache hit(s)`
    )
}

// --- the phase report: the cold run misses every unit, the warm run hits the imported one -------

clearCache()
const coldPhases = run(['--time-phases'])
const coldRows = cacheRows(coldPhases.stderr)
check(
    'a cold run compiles every unit and says so',
    coldPhases.status === 0 &&
        coldPhases.stdout === EXPECTED_STDOUT &&
        caseRows(coldPhases.stderr).length >= 2 &&
        allNamed(caseRows(coldPhases.stderr), 'cache.miss'),
    `exit ${coldPhases.status}, stdout ${JSON.stringify(coldPhases.stdout)}, rows ${describe(coldRows)}`
)
check(
    'no cold row claims a unit was read back',
    !caseRows(coldPhases.stderr).some((row) => row.name === 'cache.hit'),
    describe(coldRows)
)
check(
    'every cache row names the unit it is about',
    coldRows.length > 0 && coldRows.every((row) => row.detail.length > 0),
    describe(coldRows)
)

const real = readCache('lib')
const realFields = fieldsOf(real)
const warmPhases = run(['--time-phases'])
const warmRows = cacheRows(warmPhases.stderr)
check(
    'a warm run takes the function-only unit from its body',
    warmPhases.status === 0 &&
        warmPhases.stdout === EXPECTED_STDOUT &&
        warmRows.some((row) => row.name === 'cache.hit' && row.detail.startsWith('lib')),
    `exit ${warmPhases.status}, rows ${describe(warmRows)}`
)
check(
    'the warm run does not build the imported unit: no gir row names it',
    !phaseRows(warmPhases.stderr).some((row) => row.name === 'gir' && row.detail === 'lib'),
    phaseRows(warmPhases.stderr)
        .filter((row) => row.name === 'gir')
        .map((row) => row.detail)
        .join(', ')
)
check(
    'the entry module is still compiled from source on a warm run',
    warmRows.some((row) => row.name === 'cache.miss' && row.detail.startsWith('main')),
    describe(warmRows)
)

// --- a top-level value: the body carries the function graphs, the values are built on the hit -----

clearCache()
const valueCold = run(['--time-phases'], 'value_main.cml')
const valueColdRows = cacheRows(valueCold.stderr)
check(
    'a unit with a top-level value runs cold and writes its container',
    valueCold.status === 0 &&
        valueCold.stdout === EXPECTED_STDOUT &&
        fs.existsSync(cacheFile('value_lib')) &&
        valueColdRows.some((row) => row.name === 'cache.miss' && row.detail.includes('value_lib')),
    `exit ${valueCold.status}, stdout ${JSON.stringify(valueCold.stdout)}, rows ${describe(valueColdRows)}`
)
const valueWarm = run(['--time-phases'], 'value_main.cml')
const valueWarmRows = cacheRows(valueWarm.stderr)
check(
    'a warm run takes the unit with a top-level value from its body and prints the same answer',
    valueWarm.status === 0 &&
        valueWarm.stdout === EXPECTED_STDOUT &&
        valueWarmRows.some(
            (row) => row.name === 'cache.hit' && row.detail.startsWith('value_lib')
        ),
    `exit ${valueWarm.status}, stdout ${JSON.stringify(valueWarm.stdout)}, rows ${describe(valueWarmRows)}`
)
check(
    'the warm run does not build the top-level-value unit: no gir row names it',
    !phaseRows(valueWarm.stderr).some((row) => row.name === 'gir' && row.detail === 'value_lib'),
    phaseRows(valueWarm.stderr)
        .filter((row) => row.name === 'gir')
        .map((row) => row.detail)
        .join(', ')
)
const valueOff = run(['--time-phases', '--no-cache'], 'value_main.cml')
check(
    'a run with --no-cache prints the top-level-value program the same bytes',
    valueOff.status === 0 &&
        valueOff.stdout === EXPECTED_STDOUT &&
        !cacheRows(valueOff.stderr).some((row) => row.name === 'cache.hit'),
    `exit ${valueOff.status}, stdout ${JSON.stringify(valueOff.stdout)}, rows ${describe(cacheRows(valueOff.stderr))}`
)

// --- a lambda in a top-level value is a graph the body cannot carry: still a miss ----------------

clearCache()
const lambdaCold = run(['--time-phases'], 'lambda_main.cml')
check(
    'a unit whose top-level value holds a lambda still runs and is not written',
    lambdaCold.status === 0 &&
        lambdaCold.stdout === '9\n' &&
        !fs.existsSync(cacheFile('lambda_lib')) &&
        cacheRows(lambdaCold.stderr).some(
            (row) => row.name === 'cache.miss' && row.detail.includes('lambda_lib')
        ),
    `exit ${lambdaCold.status}, stdout ${JSON.stringify(lambdaCold.stdout)}, rows ${describe(cacheRows(lambdaCold.stderr))}`
)
const lambdaWarm = run(['--time-phases'], 'lambda_main.cml')
check(
    'a warm run still compiles the lambda-holding unit from source and prints the same answer',
    lambdaWarm.status === 0 &&
        lambdaWarm.stdout === '9\n' &&
        !fs.existsSync(cacheFile('lambda_lib')) &&
        !cacheRows(lambdaWarm.stderr).some(
            (row) => row.name === 'cache.hit' && row.detail.startsWith('lambda_lib')
        ),
    `exit ${lambdaWarm.status}, stdout ${JSON.stringify(lambdaWarm.stdout)}, rows ${describe(cacheRows(lambdaWarm.stderr))}`
)
// --- a capturing lambda inside a capturing lambda: the nested graph's static slot is frozen ---

clearCache()
const nestedOff = run(['--no-cache'], 'nested_main.cml')
const nestedCold = run(['--time-phases'], 'nested_main.cml')
check(
    'a unit whose nested lambda holds a function value runs cold and writes its container',
    nestedCold.status === 0 &&
        nestedCold.stdout === '7\n' &&
        fs.existsSync(cacheFile('nested_lib')),
    `exit ${nestedCold.status}, stdout ${JSON.stringify(nestedCold.stdout)}, cache ${fs.existsSync(cacheFile('nested_lib'))}, rows ${describe(cacheRows(nestedCold.stderr))}`
)
const nestedWarm = run(['--time-phases'], 'nested_main.cml')
check(
    'the warm run reads that container back and prints the same bytes as --no-cache',
    nestedWarm.status === 0 &&
        nestedWarm.stdout === '7\n' &&
        nestedOff.status === 0 &&
        nestedOff.stdout === nestedWarm.stdout &&
        cacheRows(nestedWarm.stderr).some(
            (row) => row.name === 'cache.hit' && row.detail.startsWith('nested_lib')
        ),
    `warm exit ${nestedWarm.status}, stdout ${JSON.stringify(nestedWarm.stdout)}, off ${JSON.stringify(nestedOff.stdout)}, rows ${describe(cacheRows(nestedWarm.stderr))}`
)
const staticOff = run(['--no-cache'], 'nested_static_main.cml')
const staticCold = run(['--time-phases'], 'nested_static_main.cml')
check(
    'a unit whose nested lambda value is a static function runs cold and writes its container',
    staticCold.status === 0 &&
        staticCold.stdout === '6\n' &&
        fs.existsSync(cacheFile('nested_static_lib')),
    `exit ${staticCold.status}, stdout ${JSON.stringify(staticCold.stdout)}, cache ${fs.existsSync(cacheFile('nested_static_lib'))}, rows ${describe(cacheRows(staticCold.stderr))}`
)
const staticWarm = run(['--time-phases'], 'nested_static_main.cml')
check(
    'the warm run reads that container back and prints the same bytes as --no-cache',
    staticWarm.status === 0 &&
        staticWarm.stdout === '6\n' &&
        staticOff.status === 0 &&
        staticOff.stdout === staticWarm.stdout &&
        cacheRows(staticWarm.stderr).some(
            (row) => row.name === 'cache.hit' && row.detail.startsWith('nested_static_lib')
        ),
    `warm exit ${staticWarm.status}, stdout ${JSON.stringify(staticWarm.stdout)}, off ${JSON.stringify(staticOff.stdout)}, rows ${describe(cacheRows(staticWarm.stderr))}`
)
clearCache()

// --- a generic instance: the body's second segment, and a second unit naming the same instance --

const instanceCold = run(['--time-phases'], 'instance_main.cml')
check(
    'a unit whose function body builds a generic instance runs cold and writes its container',
    instanceCold.status === 0 &&
        instanceCold.stdout === EXPECTED_STDOUT &&
        fs.existsSync(cacheFile('instance_lib')) &&
        cacheRows(instanceCold.stderr).some(
            (row) => row.name === 'cache.miss' && row.detail.includes('instance_lib')
        ),
    `exit ${instanceCold.status}, stdout ${JSON.stringify(instanceCold.stdout)}, rows ${describe(cacheRows(instanceCold.stderr))}`
)
const instanceWarm = run(['--time-phases'], 'instance_main.cml')
check(
    'a warm run takes the instance-holding unit from its body and prints the same answer',
    instanceWarm.status === 0 &&
        instanceWarm.stdout === EXPECTED_STDOUT &&
        cacheRows(instanceWarm.stderr).some(
            (row) => row.name === 'cache.hit' && row.detail.startsWith('instance_lib')
        ) &&
        !phaseRows(instanceWarm.stderr).some(
            (row) => row.name === 'gir' && row.detail === 'instance_lib'
        ),
    `exit ${instanceWarm.status}, stdout ${JSON.stringify(instanceWarm.stdout)}, rows ${describe(cacheRows(instanceWarm.stderr))}`
)
const sharedCold = run(['--time-phases'], 'shared_main.cml')
check(
    'two units asking one instance both run cold and print the same answer',
    sharedCold.status === 0 &&
        sharedCold.stdout === '15\n' &&
        fs.existsSync(cacheFile('shared_first')) &&
        fs.existsSync(cacheFile('shared_second')),
    `exit ${sharedCold.status}, stdout ${JSON.stringify(sharedCold.stdout)}, rows ${describe(cacheRows(sharedCold.stderr))}`
)
const sharedWarm = run(['--time-phases'], 'shared_main.cml')
check(
    'a warm run takes both units from their bodies, the second naming the instance the first owns',
    sharedWarm.status === 0 &&
        sharedWarm.stdout === '15\n' &&
        cacheRows(sharedWarm.stderr).some(
            (row) => row.name === 'cache.hit' && row.detail.startsWith('shared_first')
        ) &&
        cacheRows(sharedWarm.stderr).some(
            (row) => row.name === 'cache.hit' && row.detail.startsWith('shared_second')
        ),
    `exit ${sharedWarm.status}, stdout ${JSON.stringify(sharedWarm.stdout)}, rows ${describe(cacheRows(sharedWarm.stderr))}`
)
const sharedOff = run(['--time-phases', '--no-cache'], 'shared_main.cml')
check(
    'a run with --no-cache prints the shared-instance program the same bytes',
    sharedOff.status === 0 && sharedOff.stdout === '15\n',
    `exit ${sharedOff.status}, stdout ${JSON.stringify(sharedOff.stdout)}`
)
clearCache()

// --- the switch, in the phase report -----------------------------------------------------------

const offPhases = run(['--time-phases', '--no-cache'])
const offRows = cacheRows(offPhases.stderr)
check(
    '--no-cache turns the read off and the run still prints what it printed',
    offPhases.status === 0 &&
        offPhases.stdout === EXPECTED_STDOUT &&
        offRows.length > 0 &&
        allNamed(offRows, 'cache.disabled'),
    `exit ${offPhases.status}, stdout ${JSON.stringify(offPhases.stdout)}, rows ${describe(offRows)}`
)

// --- a file that is not a container, and a container of another version -------------------------

clearCache()
putCache('this is not a cache file\n')
const notContainers = run(['--time-phases'])
check(
    'a file beside the source that is not a container is a miss, not an error',
    notContainers.status === 0 &&
        notContainers.stdout === EXPECTED_STDOUT &&
        cacheRows(notContainers.stderr).some((row) => row.name === 'cache.badmagic'),
    `exit ${notContainers.status}, stdout ${JSON.stringify(notContainers.stdout)}, rows ${describe(cacheRows(notContainers.stderr))}`
)

// The version this format writes moves when the container does; the check asks the stamp the
// container carries, not a number written here, so the next move of the format does not turn the
// replacement into a no-op. The replacement must have happened before the other-version run: a
// container that kept its stamp would be a legal one, and the miss below would prove nothing.
const oldVersion = real.replace(/CAMELCMC \d+/, 'CAMELCMC 0')
check(
    'the version stamp is in the container',
    oldVersion !== real,
    `container header ${JSON.stringify(real.slice(0, 24))}`
)
putCache(oldVersion)
const otherVersion = run(['--time-phases'])
check(
    'a container of another version is a miss',
    otherVersion.status === 0 && cacheRows(otherVersion.stderr).some((row) => row.name === 'cache.badversion'),
    `exit ${otherVersion.status}, rows ${describe(cacheRows(otherVersion.stderr))}`
)

// --- the keys, in the order the reader compares them ---------------------------------------------

putCache(real)
const source = path.join(work, 'lib.cml')

// --- a container whose body this build cannot read compiles from source rather than failing ----

putCache(withBadBodyVersion(real))
const badBodyVersion = run(['--time-phases'])
check(
    'a unit body of another version is a miss and the source is compiled instead',
    badBodyVersion.status === 0 &&
        badBodyVersion.stdout === EXPECTED_STDOUT &&
        !badBodyVersion.stderr.includes('internal error') &&
        cacheRows(badBodyVersion.stderr).some(
            (row) => row.name === 'cache.unreadable' && row.detail.includes('body version')
        ),
    `exit ${badBodyVersion.status}, stdout ${JSON.stringify(badBodyVersion.stdout)}, rows ${describe(cacheRows(badBodyVersion.stderr))}, stderr ${JSON.stringify(badBodyVersion.stderr.slice(-400))}`
)

putCache(withBodyVersion(real, 6))
const oldBodyVersion = run(['--time-phases'])
check(
    'a unit body of the previous version is a miss and the source is compiled instead',
    oldBodyVersion.status === 0 &&
        oldBodyVersion.stdout === EXPECTED_STDOUT &&
        !oldBodyVersion.stderr.includes('internal error') &&
        cacheRows(oldBodyVersion.stderr).some(
            (row) =>
                row.name === 'cache.unreadable' && row.detail.includes('body version 6')
        ),
    `exit ${oldBodyVersion.status}, stdout ${JSON.stringify(oldBodyVersion.stdout)}, rows ${describe(cacheRows(oldBodyVersion.stderr))}, stderr ${JSON.stringify(oldBodyVersion.stderr.slice(-400))}`
)

putCache(withBadTypeEntry(real))
const badTypeEntry = run(['--time-phases'])
check(
    'a type table entry that is not a stable type description is a bad record and the source is compiled instead',
    badTypeEntry.status === 0 &&
        badTypeEntry.stdout === EXPECTED_STDOUT &&
        !badTypeEntry.stderr.includes('internal error') &&
        cacheRows(badTypeEntry.stderr).some(
            (row) =>
                row.name === 'cache.badrecord' &&
                row.detail.includes("the signature of the function 'twice' does not read back")
        ),
    `exit ${badTypeEntry.status}, stdout ${JSON.stringify(badTypeEntry.stdout)}, rows ${describe(cacheRows(badTypeEntry.stderr))}, stderr ${JSON.stringify(badTypeEntry.stderr.slice(-400))}`
)

putCache(withBadBodyInterface(real))
const badBodyInterface = run(['--time-phases'])
check(
    'a body interface that does not decode is a miss and the source is compiled instead',
    badBodyInterface.status === 0 &&
        badBodyInterface.stdout === EXPECTED_STDOUT &&
        !badBodyInterface.stderr.includes('internal error') &&
        cacheRows(badBodyInterface.stderr).some(
            (row) =>
                row.name === 'cache.unreadable' &&
                row.detail.includes('interface is not one this format writes')
        ),
    `exit ${badBodyInterface.status}, stdout ${JSON.stringify(badBodyInterface.stdout)}, rows ${describe(cacheRows(badBodyInterface.stderr))}, stderr ${JSON.stringify(badBodyInterface.stderr.slice(-400))}`
)

putCache(withCutBody(real))
const cutBody = run(['--time-phases'])
check(
    'a body whose last bytes are missing is a miss and the source is compiled instead',
    cutBody.status === 0 &&
        cutBody.stdout === EXPECTED_STDOUT &&
        !cutBody.stderr.includes('internal error') &&
        cacheRows(cutBody.stderr).some(
            (row) =>
                row.name === 'cache.unreadable' &&
                row.detail.includes("the unit's body is not one this format writes")
        ),
    `exit ${cutBody.status}, stdout ${JSON.stringify(cutBody.stdout)}, rows ${describe(cacheRows(cutBody.stderr))}, stderr ${JSON.stringify(cutBody.stderr.slice(-400))}`
)

// --- a cached body that cannot be loaded: the trial refusal falls back to a cold compile --------
// The trial load refuses a body the hit would later fail to bind; the run succeeds, the entry is
// replaced by the cold compile, and only `--time-phases` and `-v` say the entry was refused. The
// unified diagnostic form is asserted on the entry's own typecheck error, produced while the
// imported unit falls back; a refused cache entry leaves the CLI's outer diagnostic handler no
// diagnostic to report.

clearCache()
const arityCold = run(['--time-phases'], 'arity_main.cml')
const arityWarm = run(['--time-phases'], 'arity_main.cml')
check(
    'a unit whose functions call one another is written and read back',
    arityCold.status === 0 &&
        arityCold.stdout === ARITY_STDOUT &&
        arityWarm.status === 0 &&
        arityWarm.stdout === ARITY_STDOUT &&
        cacheRows(arityWarm.stderr).some(
            (row) => row.name === 'cache.hit' && row.detail.startsWith('arity_lib')
        ),
    `exit ${arityCold.status}/${arityWarm.status}, stdout ${JSON.stringify(arityCold.stdout)}/${JSON.stringify(arityWarm.stdout)}, rows ${describe(cacheRows(arityWarm.stderr))}, stderr ${JSON.stringify(arityWarm.stderr.slice(-400))}`
)
if (fs.existsSync(cacheFile('arity_lib'))) {
    const good = readCache('arity_lib')
    const before = bodyGraphsOf(good)
    const mutant = withFirstCalleeCallingItsOwnGraph(good)
    putNamedCache('arity_lib', mutant)
    const secondLayer = run([], 'arity_main.cml')
    check(
        'a cached body whose callee is redirected is refused by the trial load and the unit compiles from source',
        secondLayer.status === 0 &&
            secondLayer.stdout === ARITY_STDOUT &&
            secondLayer.stderr === '' &&
            !secondLayer.stderr.includes('CacheBodyLoadFailed') &&
            !secondLayer.stderr.includes('internal error'),
        `exit ${secondLayer.status}, signal ${secondLayer.signal}, stdout ${JSON.stringify(secondLayer.stdout)}, graphs ${JSON.stringify(before)} -> ${JSON.stringify(bodyGraphsOf(mutant))}, stderr ${JSON.stringify(secondLayer.stderr)}`
    )
    check(
        'the cold compile after the trial refusal overwrites the redirected entry with the body the source makes',
        readCache('arity_lib') === good &&
            JSON.stringify(bodyGraphsOf(readCache('arity_lib'))) === JSON.stringify(before),
        `entry bytes equal ${readCache('arity_lib') === good}, graphs ${JSON.stringify(bodyGraphsOf(readCache('arity_lib')))} vs ${JSON.stringify(before)}`
    )
    putNamedCache('arity_lib', mutant)
    const secondLayerPhases = run(['--time-phases'], 'arity_main.cml')
    const invalidRow = cacheRows(secondLayerPhases.stderr).find(
        (row) => row.name === 'cache.keymismatch' && row.detail.includes('arity_lib')
    )
    check(
        'the trial refusal is a cache.keymismatch row saying the cached body cannot be loaded and why',
        secondLayerPhases.status === 0 &&
            secondLayerPhases.stdout === ARITY_STDOUT &&
            invalidRow !== undefined &&
            invalidRow.detail.includes('the cached body cannot be loaded:') &&
            invalidRow.detail.includes('which takes 1') &&
            !cacheRows(secondLayerPhases.stderr).some(
                (row) => row.name === 'cache.hit' && row.detail.startsWith('arity_lib')
            ),
        `exit ${secondLayerPhases.status}, rows ${describe(cacheRows(secondLayerPhases.stderr))}`
    )
    putNamedCache('arity_lib', mutant)
    const quiet = run([], 'arity_main.cml')
    putNamedCache('arity_lib', mutant)
    const loud = run(['-v'], 'arity_main.cml')
    check(
        'a default run does not warn about the refused entry; -v does, in the module log',
        quiet.status === 0 &&
            quiet.stderr === '' &&
            loud.status === 0 &&
            loud.stdout === ARITY_STDOUT &&
            loud.stderr.includes("Module 'arity_lib' cache entry cannot be loaded (") &&
            loud.stderr.includes('which takes 1') &&
            loud.stderr.includes('); compiling from source.') &&
            !loud.stderr.includes('Uncaught diagnostic:') &&
            !loud.stderr.includes('error['),
        `quiet exit ${quiet.status} stderr ${JSON.stringify(quiet.stderr)}, loud exit ${loud.status} stderr ${JSON.stringify(loud.stderr)}`
    )
    // The unified diagnostic form: a semantic diagnostic is one report, with the rich location
    // and one JSON array. The cache refusal produces no cache diagnostic, so the form is read on
    // the entry's typecheck error while the imported unit falls back; the refusal's own trace is
    // the `cache.keymismatch` row and the `-v` warning above.
    putNamedCache('arity_lib', mutant)
    const unifiedText = run([], 'arity_diag_main.cml')
    check(
        'the entry diagnostic reported while the imported unit falls back has the unified rich form, no outer frame and no empty location',
        unifiedText.status === 1 &&
            unifiedText.stdout === '' &&
            unifiedText.stderr.startsWith('error[SemanticDiag::') &&
            !unifiedText.stderr.includes('Uncaught diagnostic:') &&
            !unifiedText.stderr.includes('():?:?:') &&
            unifiedText.stderr.includes('arity_diag_main.cml:'),
        `exit ${unifiedText.status}, stderr ${JSON.stringify(unifiedText.stderr)}`
    )
    putNamedCache('arity_lib', mutant)
    const unifiedJson = run(['--diag-format', 'json'], 'arity_diag_main.cml')
    let parsedUnified = null
    let unifiedWhy = ''
    try {
        parsedUnified = JSON.parse(unifiedJson.stderr)
    } catch (error) {
        unifiedWhy = error instanceof Error ? error.message : String(error)
    }
    const unifiedFound = Array.isArray(parsedUnified)
        ? parsedUnified.find((d) => d?.data?.name === 'SemanticDiag::UnresolvedReference')
        : undefined
    check(
        'the same entry diagnostic is one valid JSON array in the unified form, at the caller',
        unifiedJson.status === 1 &&
            unifiedJson.stdout === '' &&
            !unifiedJson.stderr.includes('Uncaught diagnostic:') &&
            !unifiedJson.stderr.includes('():?:?:') &&
            unifiedFound !== undefined &&
            unifiedFound.data?.stage === 'typecheck' &&
            unifiedFound.data?.moduleName === 'arity_diag_main' &&
            String(unifiedFound.data?.modulePath).endsWith('arity_diag_main.cml') &&
            String(unifiedFound.message).includes('not_here') &&
            String(unifiedFound.data?.suggestion).length > 0,
        `exit ${unifiedJson.status}, stdout ${JSON.stringify(unifiedJson.stdout)}, json ${unifiedWhy || 'ok'}, stderr ${JSON.stringify(unifiedJson.stderr)}`
    )
    const opening = (text) => text.split('\n').slice(0, 2).join('\n')
    process.stdout.write(`fallback cache rows:\n${describe(cacheRows(secondLayerPhases.stderr))}\n`)
    process.stdout.write(
        `fallback -v warning:\n${loud.stderr.split('\n').filter((line) => line.includes('cache entry cannot be loaded')).slice(0, 1).join('\n')}\n`
    )
    process.stdout.write(`unified text opening:\n${opening(unifiedText.stderr)}\n`)
    process.stdout.write(`unified json opening:\n${opening(unifiedJson.stderr)}\n`)
} else {
    check(
        'a cached body whose callee is redirected is refused by the trial load and the unit compiles from source',
        false,
        `the cold run wrote no ${cacheFile('arity_lib')}`
    )
}
clearCache()

// --- a cached body whose operator table is empty while its blocks name operators ------------------
// The writer never writes such a body: a block names operators by their entries in the body's
// table. The loader reads a body's blocks by those local indices whatever the table holds, so an
// empty table holds no operator and the trial load refuses the body. The run compiles the unit
// from source, prints the same answer, and the cold compile replaces the entry; a default run says
// nothing and nothing reaches the user as a load error.

clearCache()
const operatorCold = run([], 'arity_main.cml')
if (fs.existsSync(cacheFile('arity_lib'))) {
    const goodOperators = readCache('arity_lib')
    const table = operatorTableOf(goodOperators)
    check(
        'a unit whose functions name an operator is written with an operator table naming the operator by URI',
        operatorCold.status === 0 &&
            operatorCold.stdout === ARITY_STDOUT &&
            table.count >= 1,
        `exit ${operatorCold.status}, stdout ${JSON.stringify(operatorCold.stdout)}, operator table count ${table.count}`
    )
    const emptyTable = withEmptyOperatorTable(goodOperators)
    putNamedCache('arity_lib', emptyTable)
    const refusedTable = run([], 'arity_main.cml')
    check(
        'a cached body whose operator table is empty while its blocks name operators is refused by the trial load and the unit compiles from source',
        refusedTable.status === 0 &&
            refusedTable.stdout === ARITY_STDOUT &&
            refusedTable.stderr === '' &&
            !refusedTable.stderr.includes('CacheBodyLoadFailed'),
        `exit ${refusedTable.status}, stdout ${JSON.stringify(refusedTable.stdout)}, stderr ${JSON.stringify(refusedTable.stderr)}`
    )
    check(
        'the cold compile after the empty operator table refusal overwrites the entry with the body the source makes',
        readCache('arity_lib') === goodOperators,
        `entry bytes equal ${readCache('arity_lib') === goodOperators}`
    )
    putNamedCache('arity_lib', emptyTable)
    const refusedTablePhases = run(['--time-phases'], 'arity_main.cml')
    const emptyRow = cacheRows(refusedTablePhases.stderr).find(
        (row) => row.name === 'cache.keymismatch' && row.detail.startsWith('arity_lib')
    )
    check(
        'the empty operator table refusal is a cache.keymismatch row saying the cached body cannot be loaded and naming the operator',
        refusedTablePhases.status === 0 &&
            refusedTablePhases.stdout === ARITY_STDOUT &&
            emptyRow !== undefined &&
            emptyRow.detail.includes('the cached body cannot be loaded:') &&
            emptyRow.detail.includes("outside the body's operator table") &&
            !cacheRows(refusedTablePhases.stderr).some(
                (row) => row.name === 'cache.hit' && row.detail.startsWith('arity_lib')
            ),
        `exit ${refusedTablePhases.status}, rows ${describe(cacheRows(refusedTablePhases.stderr))}`
    )
    putNamedCache('arity_lib', emptyTable)
    const loudTable = run(['-v'], 'arity_main.cml')
    check(
        'a -v run warns about the refused empty operator table and the program still runs from source',
        loudTable.status === 0 &&
            loudTable.stdout === ARITY_STDOUT &&
            loudTable.stderr.includes("Module 'arity_lib' cache entry cannot be loaded (") &&
            loudTable.stderr.includes("outside the body's operator table") &&
            loudTable.stderr.includes('); compiling from source.') &&
            !loudTable.stderr.includes('Uncaught diagnostic:') &&
            !loudTable.stderr.includes('error['),
        `exit ${loudTable.status}, stdout ${JSON.stringify(loudTable.stdout)}, stderr ${JSON.stringify(loudTable.stderr)}`
    )
} else {
    check(
        'a cached body whose operator table is empty while its blocks name operators is refused by the trial load and the unit compiles from source',
        false,
        `the cold run wrote no ${cacheFile('arity_lib')}`
    )
}
clearCache()

// --- hit, invalidated and cold form one answer, and one canonical graph -------------------------

clearCache()
const formCold = run([], 'arity_main.cml')
const formGood = readCache('arity_lib')
const formHit = run([], 'arity_main.cml')
const formHitRow = cacheRows(run(['--time-phases'], 'arity_main.cml').stderr)
putNamedCache('arity_lib', withFirstCalleeCallingItsOwnGraph(formGood))
const formInvalid = run([], 'arity_main.cml')
const formOverwritten = readCache('arity_lib') === formGood
const formRerun = run(['--time-phases'], 'arity_main.cml')
const formRerunRows = cacheRows(formRerun.stderr)
check(
    'a hit, an invalidated entry and a cold compile print the same stdout, stderr and exit byte for byte',
    formCold.status === 0 &&
        formHit.status === 0 &&
        formInvalid.status === 0 &&
        formCold.stdout === ARITY_STDOUT &&
        formCold.stderr === '' &&
        formHit.stdout === formCold.stdout &&
        formHit.stderr === formCold.stderr &&
        formInvalid.stdout === formCold.stdout &&
        formInvalid.stderr === formCold.stderr &&
        formHitRow.some((row) => row.name === 'cache.hit' && row.detail.startsWith('arity_lib')) &&
        formHitRow.some(
            (row) => row.name === 'cache.miss' && row.detail.startsWith('arity_main')
        ),
    `exit ${formCold.status}/${formHit.status}/${formInvalid.status}, stdout ${JSON.stringify(formCold.stdout)}/${JSON.stringify(formHit.stdout)}/${JSON.stringify(formInvalid.stdout)}, stderr ${JSON.stringify(formCold.stderr)}/${JSON.stringify(formHit.stderr)}/${JSON.stringify(formInvalid.stderr)}, hit rows ${describe(formHitRow)}`
)
check(
    'the invalidated entry is overwritten by the cold compile, and the rerun hits the new body',
    formOverwritten &&
        formRerun.status === 0 &&
        formRerun.stdout === ARITY_STDOUT &&
        formRerunRows.some(
            (row) => row.name === 'cache.hit' && row.detail.startsWith('arity_lib')
        ) &&
        !formRerunRows.some((row) => row.name === 'cache.keymismatch'),
    `entry overwritten ${formOverwritten}, rerun exit ${formRerun.status}, rows ${describe(formRerunRows)}`
)

clearCache()
const formColdGraph = runGraph([], 'arity_main.cml')
putNamedCache('arity_lib', withFirstCalleeCallingItsOwnGraph(readCache('arity_lib')))
const formFallbackGraph = runGraph([], 'arity_main.cml')
check(
    'the graph a fallback cold compile reaches is the graph a cold run reaches, byte for byte',
    formColdGraph.status === 0 &&
        formFallbackGraph.status === 0 &&
        formColdGraph.stdout === formFallbackGraph.stdout,
    `exit ${formColdGraph.status}/${formFallbackGraph.status}, ${formColdGraph.stdout.length}/${formFallbackGraph.stdout.length} bytes, ${firstDifference(formColdGraph.stdout, formFallbackGraph.stdout)}`
)
clearCache()

putCache(withHeader({ size: BigInt(realFields.size) + 1n, digest: '-' }))
const sizeOnly = run(['--time-phases'])
check(
    'the source key comes first: a container written for another size and no digest is a miss',
    sizeOnly.status === 0 &&
        cacheRows(sizeOnly.stderr).some((row) => row.name === 'cache.keymismatch') &&
        !caseRows(sizeOnly.stderr).some((row) => row.name === 'cache.hit'),
    `exit ${sizeOnly.status}, rows ${describe(cacheRows(sizeOnly.stderr))}`
)

const sourceDigest = crypto.createHash('sha256').update(fs.readFileSync(source)).digest('hex')
putCache(withHeader({ size: BigInt(realFields.size) + 1n, digest: sourceDigest }))
const contentStayed = run(['--time-phases'])
check(
    'a source whose size moved but whose content did not is read past the source key and hits',
    contentStayed.status === 0 &&
        caseRows(contentStayed.stderr).some((row) => row.name === 'cache.hit') &&
        !cacheRows(contentStayed.stderr).some((row) => row.name === 'cache.keymismatch'),
    `exit ${contentStayed.status}, rows ${describe(cacheRows(contentStayed.stderr))}`
)

putCache(withHeader({ size: BigInt(realFields.size) + 1n, digest: '0'.repeat(64) }))
const contentMoved = run(['--time-phases'])
check(
    'a source whose content moved is refused by the content, not only by the size',
    contentMoved.status === 0 &&
        cacheRows(contentMoved.stderr).some((row) => row.name === 'cache.keymismatch'),
    `exit ${contentMoved.status}, rows ${describe(cacheRows(contentMoved.stderr))}`
)

putCache(withHeader({ imports: 'imports:another-unit' }))
const importsMoved = run(['--time-phases'])
check(
    'an imported interface fingerprint that moved is a key mismatch',
    importsMoved.status === 0 &&
        cacheRows(importsMoved.stderr).some((row) => row.name === 'cache.keymismatch'),
    `exit ${importsMoved.status}, rows ${describe(cacheRows(importsMoved.stderr))}`
)

putCache(withHeader({ compiler: 'compiler:another-build' }))
const compilerMoved = run(['--time-phases'])
check(
    'a compiler that is not the one that wrote the unit is a key mismatch',
    compilerMoved.status === 0 &&
        cacheRows(compilerMoved.stderr).some((row) => row.name === 'cache.keymismatch'),
    `exit ${compilerMoved.status}, rows ${describe(cacheRows(compilerMoved.stderr))}`
)

putCache(withHeader({ graph: BigInt(realFields.graph) + 1n }))
const graphMoved = run(['--time-phases'])
check(
    'a graph format that moved is a key mismatch',
    graphMoved.status === 0 &&
        cacheRows(graphMoved.stderr).some((row) => row.name === 'cache.keymismatch'),
    `exit ${graphMoved.status}, rows ${describe(cacheRows(graphMoved.stderr))}`
)

putCache(withHeader({ options: String(BigInt(realFields.options) + 1n) }))
const optionsMoved = run(['--time-phases'])
check(
    'front-end options that moved are a key mismatch',
    optionsMoved.status === 0 &&
        cacheRows(optionsMoved.stderr).some((row) => row.name === 'cache.keymismatch'),
    `exit ${optionsMoved.status}, rows ${describe(cacheRows(optionsMoved.stderr))}`
)

// --- a stale container changes nothing a run prints ---------------------------------------------

putCache(withHeader({ size: BigInt(realFields.size) + 1n, digest: '-' }))
const stale = run([])
check(
    'a stale container does not change what the run prints',
    stale.status === 0 && stale.stdout === cold.stdout && stale.stderr === cold.stderr,
    `exit ${stale.status}, stdout ${JSON.stringify(stale.stdout)} vs ${JSON.stringify(cold.stdout)}`
)

// --- a unit whose graph names a native type a module registered is written and read back ---------

// The program imports `rules`, which imports `tensor` and `array`: a run with no cache root writes
// a container beside every unit it caches, and those would land in the standard library this
// install shares with every other run. A root of the test's own keeps the containers beside the
// work it owns; a unit the root holds no container for is still read from the container beside
// its source.
const ruleRoot = path.join(work, 'rule-cache')
fs.rmSync(ruleRoot, { recursive: true, force: true })
const ruleContainers = () =>
    fs.existsSync(ruleRoot)
        ? fs.readdirSync(ruleRoot).filter((name) => /^rule_lib-[0-9a-f]{8}\.cmc$/.test(name))
        : []
const rule = run([`--cache-dir=${ruleRoot}`, '--time-phases'], 'rule_main.cml')
const ruleRows = cacheRows(rule.stderr)
check(
    'a unit whose graph names a native type a module registered runs and writes its container',
    rule.status === 0 &&
        rule.stdout === RULE_STDOUT &&
        !rule.stderr.includes('internal error') &&
        ruleContainers().length === 1 &&
        !fs.existsSync(cacheFile('rule_lib')) &&
        ruleRows.some((row) => row.name === 'cache.miss' && row.detail.startsWith('rule_lib')),
    `exit ${rule.status}, stdout ${JSON.stringify(rule.stdout)}, root ${JSON.stringify(ruleContainers())}, rows ${describe(ruleRows)}`
)
const ruleAgain = run([`--cache-dir=${ruleRoot}`, '--time-phases'], 'rule_main.cml')
const ruleAgainRows = cacheRows(ruleAgain.stderr)
check(
    'a warm run takes the rule-naming unit from its body and still prints its answer',
    ruleAgain.status === 0 &&
        ruleAgain.stdout === RULE_STDOUT &&
        ruleAgainRows.some((row) => row.name === 'cache.hit' && row.detail.startsWith('rule_lib')) &&
        !phaseRows(ruleAgain.stderr).some((row) => row.name === 'gir' && row.detail === 'rule_lib'),
    `exit ${ruleAgain.status}, stdout ${JSON.stringify(ruleAgain.stdout)}, rows ${describe(ruleAgainRows)}`
)

// --- --cache-dir: a run names the root, and --no-cache still touches no cache -------------------

clearCache()
const root = path.join(work, 'cache-root')
fs.rmSync(root, { recursive: true, force: true })
const coldRoot = run(['--cache-dir', root, '--time-phases'])
const coldRootRows = cacheRows(coldRoot.stderr)
const rooted = fs.existsSync(root)
    ? fs.readdirSync(root).filter((name) => /^lib-[0-9a-f]{8}\.cmc$/.test(name))
    : []
check(
    '--cache-dir puts the function-only unit under the named root, not beside the source',
    coldRoot.status === 0 &&
        coldRoot.stdout === EXPECTED_STDOUT &&
        rooted.length === 1 &&
        !fs.existsSync(path.join(work, '__cmc__')) &&
        allNamed(caseRows(coldRoot.stderr), 'cache.miss'),
    `exit ${coldRoot.status}, stdout ${JSON.stringify(coldRoot.stdout)}, root ${JSON.stringify(rooted)}, rows ${describe(coldRootRows)}`
)
const warmRoot = run([`--cache-dir=${root}`, '--time-phases'])
const warmRootRows = cacheRows(warmRoot.stderr)
check(
    'the = spelling reads the same root back: the warm run takes the function-only unit',
    warmRoot.status === 0 &&
        warmRoot.stdout === EXPECTED_STDOUT &&
        warmRootRows.some((row) => row.name === 'cache.hit' && row.detail.startsWith('lib')),
    `exit ${warmRoot.status}, rows ${describe(warmRootRows)}`
)
const unusedRoot = path.join(work, 'cache-unused')
fs.rmSync(unusedRoot, { recursive: true, force: true })
const offRoot = run(['--cache-dir', unusedRoot, '--no-cache', '--time-phases'])
const offRootRows = cacheRows(offRoot.stderr)
check(
    '--no-cache leaves a named root untouched: no file, no directory',
    offRoot.status === 0 &&
        offRoot.stdout === EXPECTED_STDOUT &&
        allNamed(offRootRows, 'cache.disabled') &&
        !fs.existsSync(unusedRoot),
    `exit ${offRoot.status}, rows ${describe(offRootRows)}, root exists ${fs.existsSync(unusedRoot)}`
)
const notADirectory = path.join(work, 'not-a-cache-root')
fs.writeFileSync(notADirectory, 'x\n')
const badRoot = run(['--cache-dir', notADirectory])
check(
    'a cache root that cannot be a directory is an error naming the path',
    badRoot.status !== 0 &&
        String(badRoot.stderr).includes(notADirectory) &&
        String(badRoot.stderr).includes('cache directory'),
    `exit ${badRoot.status}, stderr ${JSON.stringify(badRoot.stderr)}`
)

fs.rmSync(work, { recursive: true, force: true })

let failed = 0
for (const one of checks) {
    if (!one.holds) failed += 1
    if (one.skipped) {
        process.stdout.write(`skip  ${one.name} (${one.skipped})\n`)
    } else {
        process.stdout.write(
            `${one.holds ? 'ok  ' : 'FAIL'}  ${one.name}${one.holds ? '' : `\n      ${one.detail}`}\n`
        )
    }
}
process.stdout.write(`unit-cache-readback: ${checks.length} checks, ${failed} failed\n`)
process.exit(failed === 0 ? 0 : 1)