// Copyright (c) the OpenCML Organization
// SPDX-License-Identifier: MIT

/**
 * A generic instance lists its type arguments in the order the declaration writes them, not in
 * the order a call binds them. The fixture under `test/cases/modules/instance_arg_order/` calls
 * the stdlib `fold`, `scan` and `segments`, a local `both` whose callback binds `B` before `A`
 * and whose head writes `<A, B, C>`, and a local `flipped` whose head writes `<A, B>` while its
 * parameters bind `B` then `A`. The cold run prints the instance names through the graph module
 * and, with `--log-include Manifest`, the manifest rows; the key's type arguments are decoded
 * from the length-prefixed key text, so the order is read from the key itself, not from the name.
 *
 * The test locks: the instance names and the key's type arguments in declaration order; the
 * inferred and explicit spellings of `fold`, `flipped`, `both` and `segments` each making one
 * instance, one key and one name, the explicit `::<...><w>` carrying the same callback resource
 * bindings as the inferred spelling; the `lib` container's format version 6 and record version 1;
 * and the cold, warm and cache-off runs printing the same program lines and listing the same
 * instance names. The graphs list's order is not compared: a warm run loads its units from the
 * cache and lists their graphs in that load order. The cold and warm runs use `--cache-root-only`,
 * so the standard library's units are built under the test's own cache root and their containers
 * are read back from there instead of from the caches an install keeps beside its sources; the
 * ambient prelude builds none of the bodies of its declared functions here, so its whole record is
 * not written and no prelude container is left under that root.
 *
 * The rule this locks: a call's `::<...>` types are fixed by the call's own binding, not applied
 * to a declaration value before the call. `fold::<int, int[]><add, 0>` and `fold<add, 0>` name one
 * instance, and `both` and `segments` each make one instance whose key lists the type arguments in
 * declaration order followed by the callback's resource binding (`..., pure`).
 */

import { spawnSync } from '../../scripts/lib/child-process.mjs'
import fs from 'node:fs'
import os from 'node:os'
import path from 'node:path'
import { fileURLToPath } from 'node:url'
import { readContainer, parseRecord } from './unit-cache-record.mjs'

const repoRoot = path.dirname(path.dirname(path.dirname(fileURLToPath(import.meta.url))))
const camel =
    process.env.CAMEL_BIN ??
    path.join(repoRoot, 'out', 'latest', 'bin', process.platform === 'win32' ? 'camel.exe' : 'camel')

if (!fs.existsSync(camel)) {
    process.stdout.write(
        `instance-arg-order: no camel binary at ${camel}, so nothing was measured and nothing is judged\n`,
    )
    process.exit(3)
}
const home = path.dirname(path.dirname(camel))
const fixtureDir = path.join(repoRoot, 'test', 'cases', 'modules', 'instance_arg_order')
const work = fs.mkdtempSync(path.join(os.tmpdir(), 'instance-arg-order-'))
for (const name of ['lib', 'main']) {
    fs.copyFileSync(path.join(fixtureDir, `${name}.cml`), path.join(work, `${name}.cml`))
}
const cacheDir = path.join(work, '__cache__')

/** One run: the fixture entry on std::nvm, its stdout and stderr. */
function run(extra) {
    const r = spawnSync(
        camel,
        [...extra, '--cache-dir', cacheDir, path.join(work, 'main.cml'), 'std::nvm'],
        {
            cwd: work,
            encoding: 'utf-8',
            env: { ...process.env, CAMEL_HOME: home },
            timeout: 60000,
        }
    )
    const stdout = (r.stdout || '').replace(/\r\n/g, '\n').trim()
    const stderr = (r.stderr || '').replace(/\r\n/g, '\n').trim()
    return { status: r.status, stdout, stderr }
}

/** A `ManifestMergedInstance` row: the key, the template's name and the type arguments as text. */
function manifestRow(line) {
    const at = (name) => {
        const start = line.indexOf(` ${name}=`)
        if (start < 0) return -1
        return start + name.length + 2
    }
    const token = (name) => {
        const from = at(name)
        if (from < 0) return null
        const end = line.indexOf(' ', from)
        return line.slice(from, end < 0 ? line.length : end)
    }
    const keyStart = at('key')
    const keyEnd = line.indexOf(' table=', keyStart)
    const typeStart = line.indexOf(' typeArgs=[')
    const typeEnd = line.indexOf('] constArgs=', typeStart)
    if (keyStart < 0 || keyEnd < 0 || typeStart < 0 || typeEnd < 0) return null
    return {
        key: line.slice(keyStart, keyEnd),
        templateName: token('templateName'),
        typeArgsText: line.slice(typeStart + ' typeArgs=['.length, typeEnd),
    }
}

/** The key's length-prefixed fields: `moduleIdentity`, `qualifiedName`, signature, overload, ... */
function keyFields(key) {
    const bytes = Buffer.from(key, 'utf8')
    const fields = []
    let at = 0
    while (at < bytes.length) {
        const colon = bytes.indexOf(0x3a, at)
        if (colon < 0) throw new Error(`the key has no length before its field at byte ${at}`)
        const length = Number(bytes.subarray(at, colon).toString('latin1'))
        if (!Number.isInteger(length) || length < 0 || colon + 1 + length > bytes.length) {
            throw new Error(`the key's field at byte ${at} has the length ${JSON.stringify(length)}`)
        }
        fields.push(bytes.subarray(colon + 1, colon + 1 + length).toString('utf8'))
        at = colon + 1 + length
    }
    return fields
}

/** The type arguments a key's text carries, in the key's own order. */
function keyTypeArgs(key) {
    const fields = keyFields(key)
    const count = Number(fields[4])
    if (!Number.isInteger(count) || count < 0 || 5 + count > fields.length) {
        throw new Error(`the key's type argument count is ${JSON.stringify(fields[4])}`)
    }
    return { fields, typeArgs: fields.slice(5, 5 + count) }
}

/** How many times `name` stands as a whole name in a printed list `[a, b, c]`. */
function countName(text, name) {
    let count = 0
    let at = text.indexOf(name)
    while (at >= 0) {
        const before = at === 0 || text.startsWith('[', at - 1) || text.startsWith(', ', at - 2)
        const end = at + name.length
        const after = end === text.length || text.startsWith(', ', end) || text[end] === ']'
        if (before && after) count += 1
        at = text.indexOf(name, at + 1)
    }
    return count
}

const wantLines = ['8', '8', 'x', 'x', 'x', 'x', '4', '3', '3']
// The names a graphs() list may hold, as whole names, and how many instances each spelling makes.
// The inferred and the explicit spelling of each generic share one instance; the name without the
// callback's resource binding belongs to an instance neither spelling makes.
const wantNames = [
    ['prelude::fold<int, int[], pure>', 1],
    ['prelude::scan<int, float, pure>', 1],
    ['prelude::scan<float, int, pure>', 0],
    ['prelude::segments<int[], int, pure, pure>', 1],
    ['prelude::segments<int[], int>', 0],
    ['prelude::segments<int, int[], pure, pure>', 0],
    ['lib::both<int, string, string, pure>', 1],
    ['lib::both<int, string, string>', 0],
    ['lib::both<string, int, string, pure>', 0],
    ['lib::flipped<string, int>', 1],
    ['lib::flipped<int, string>', 0],
]

const cold = run(['--log-level', 'info', '--log-include', 'Manifest', '--cache-root-only'])
const warm = run(['-v', '--cache-root-only'])
const off = run(['--no-cache'])
const failed = []
for (const [name, reading] of [
    ['cold', cold],
    ['warm', warm],
    ['off', off],
]) {
    if (reading.status !== 0) failed.push(`${name} exited ${reading.status}`)
    const lines = reading.stdout.split('\n')
    if (lines.length !== wantLines.length + 1) {
        failed.push(`the ${name} run printed ${lines.length} line(s), not ${wantLines.length + 1}`)
    }
    for (let i = 0; i < wantLines.length && i < lines.length; i += 1) {
        if (lines[i] !== wantLines[i]) {
            failed.push(
                `the ${name} run's line ${i + 1} is ${JSON.stringify(lines[i])}, not ${JSON.stringify(wantLines[i])}`
            )
        }
    }
    const graphText = lines.slice(wantLines.length).join('\n')
    for (const [wantName, want] of wantNames) {
        const got = countName(graphText, wantName)
        if (got !== want) failed.push(`the ${name} run's graphs list holds ${got} ${wantName}, not ${want}`)
    }
}

const rows = []
const seenKeys = new Set()
for (const line of cold.stderr.split('\n')) {
    if (!line.includes('ManifestMergedInstance')) continue
    const row = manifestRow(line)
    if (row === null) {
        failed.push(`a manifest row could not be read: ${JSON.stringify(line.slice(0, 160))}`)
        continue
    }
    if (seenKeys.has(row.key)) continue
    seenKeys.add(row.key)
    rows.push(row)
}
const rowsOf = (templateName) => rows.filter((row) => row.templateName === templateName)
const readKey = (row) => {
    const { fields, typeArgs } = keyTypeArgs(row.key)
    return { module: fields[0], typeArgs }
}
const expectKey = (templateName, typeArgs, moduleEnd) => {
    const found = rowsOf(templateName)
    if (found.length !== 1) {
        failed.push(`the manifest holds ${found.length} ${templateName} instance(s), not 1`)
        return null
    }
    const { module, typeArgs: got } = readKey(found[0])
    if (!module.endsWith(moduleEnd)) {
        failed.push(`the ${templateName} instance is declared in ${module}, not under ${moduleEnd}`)
    }
    if (got.length !== typeArgs.length) {
        failed.push(`the ${templateName} key lists ${got.length} type argument(s), not ${typeArgs.length}`)
        return found[0]
    }
    for (let i = 0; i < typeArgs.length; i += 1) {
        const want = typeArgs[i]
        const ok = typeof want === 'function' ? want(got[i]) : got[i] === want
        if (!ok) {
            failed.push(
                `the ${templateName} key's type argument ${i} is ${JSON.stringify(got[i])}, not ${JSON.stringify(want)}`
            )
        }
    }
    return { row: found[0], typeArgs: got }
}

const endsPure = (text) => typeof text === 'string' && text.endsWith(' pure')
const fold = expectKey('fold', ['int', 'int[]', endsPure], '/prelude.cml')
const scan = expectKey('scan', ['int', 'float', endsPure], '/prelude.cml')
const flipped = expectKey('flipped', ['string', 'int'], '/lib.cml')

const bothRows = rowsOf('both')
if (bothRows.length !== 1) {
    failed.push(`the manifest holds ${bothRows.length} both instance(s), not 1`)
} else {
    const inferred = readKey(bothRows[0])
    if (
        inferred.typeArgs.length !== 4 ||
        inferred.typeArgs.slice(0, 3).join(',') !== 'int,string,string' ||
        !endsPure(inferred.typeArgs[3])
    ) {
        failed.push(`the both key lists ${JSON.stringify(inferred.typeArgs)}`)
    }
}
const segmentRows = rowsOf('segments')
if (segmentRows.length !== 1) {
    failed.push(`the manifest holds ${segmentRows.length} segments instance(s), not 1`)
} else {
    const inferred = readKey(segmentRows[0])
    if (
        inferred.typeArgs.length !== 4 ||
        inferred.typeArgs.slice(0, 2).join(',') !== 'int[],int' ||
        !endsPure(inferred.typeArgs[2]) ||
        !endsPure(inferred.typeArgs[3])
    ) {
        failed.push(`the segments key lists ${JSON.stringify(inferred.typeArgs)}`)
    }
}

// The `lib` container the cold run wrote is format version 6: version 5's instance arguments were
// in binding order, and a version-5 container is a miss. The record format stays at version 1.
// The ambient prelude is compiled from source here and builds none of the bodies of its declared
// functions, so its whole record is not written under this cache root and no prelude container is
// left: the cache holds a unit whole or not at all.
const containers = (stem) =>
    fs.existsSync(cacheDir) ? fs.readdirSync(cacheDir).filter((name) => name.startsWith(`${stem}-`) && name.endsWith('.cmc')) : []
const containerVersions = []
const libFiles = containers('lib')
if (libFiles.length !== 1) {
    failed.push(`the cold run left ${libFiles.length} lib container(s), not 1`)
} else {
    const container = readContainer(fs.readFileSync(path.join(cacheDir, libFiles[0])))
    containerVersions.push(container.version)
    if (container.version !== 6) {
        failed.push(`the lib container is format version ${container.version}, not 6`)
    }
    const record = parseRecord(container.record)
    if (!record.unit.endsWith('/lib.cml')) {
        failed.push(`the lib container's record names ${record.unit}, not a unit under /lib.cml`)
    }
}
const preludeFiles = containers('prelude')
if (preludeFiles.length !== 0) {
    failed.push(`the cold run left ${preludeFiles.length} prelude container(s), not 0`)
}
if (warm.stderr.includes('cache entry cannot be loaded')) {
    failed.push('the warm run refused a cache entry and recompiled from source')
}

const readings =
    `keys fold=${rowsOf('fold').length} flipped=${rowsOf('flipped').length} both=${rowsOf('both').length} ` +
    `scan=${rowsOf('scan').length} segments=${rowsOf('segments').length} | ` +
    `container=${containerVersions.join('/')} record=1 | ` +
    `flipped key=[${flipped?.typeArgs.join(',') ?? ''}]`
if (failed.length === 0) {
    process.stdout.write(`instance-arg-order: ${readings}\n`)
    process.stdout.write('instance-arg-order: ok\n')
    process.exit(0)
}
process.stdout.write(`instance-arg-order: cold=${cold.status} warm=${warm.status} off=${off.status}\n`)
for (const [name, reading] of [
    ['cold', cold],
    ['warm', warm],
    ['off', off],
]) {
    process.stdout.write(`  ${name}: exit ${reading.status} stdout ${JSON.stringify(reading.stdout.slice(0, 500))}\n`)
    const first = (reading.stderr.split('\n').find((line) => line.trim() !== '') || '').trim()
    if (first !== '') process.stdout.write(`  ${name}: stderr ${first}\n`)
}
for (const line of failed) {
    process.stdout.write(`  failed: ${line}\n`)
}
process.exit(1)
