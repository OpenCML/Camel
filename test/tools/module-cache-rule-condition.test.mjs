// Copyright (c) the OpenCML Organization
// SPDX-License-Identifier: MIT

/*
 * A rule's condition that calls into a unit the cache served.
 *
 * The condition writes nothing itself: the write is in a function of another unit, reached through
 * a second function there, and that unit's function graphs are placeholders on a hit (its record
 * holds the declarations, its body is loaded after the program is encoded). The report must name
 * the write, the function it is in and its position the way the cold compile names them: the cold
 * compile reads the unit's body from its source, so the hit reads the write from the declaration
 * text its own record points at. The record format is not part of that: no field carries a
 * position.
 *
 * The checks also pin the other way out: a container whose body cannot be read is not a hit, the
 * unit is compiled from its source, and the report is the cold one.
 */

import { spawnSync } from '../../scripts/lib/child-process.mjs'
import fs from 'node:fs'
import os from 'node:os'
import path from 'node:path'
import { fileURLToPath } from 'node:url'
import {
    parseRecord,
    readContainer,
    renderRecord,
} from './unit-cache-record.mjs'

const repoRoot = path.dirname(path.dirname(path.dirname(fileURLToPath(import.meta.url))))
const camel =
    process.env.CAMEL_BIN ??
    path.join(repoRoot, 'out', 'latest', 'bin', process.platform === 'win32' ? 'camel.exe' : 'camel')

if (!fs.existsSync(camel)) {
    process.stdout.write(
        `module-cache-rule-condition: no camel binary at ${camel}, so nothing was measured and nothing is judged\n`
    )
    process.exit(3)
}
const home = path.dirname(path.dirname(camel))
const work = fs.mkdtempSync(path.join(os.tmpdir(), 'module-cache-rule-condition-'))

const LIB = `export func publish_now() => bool {
    println('lib write')
    return true
}

export func outer() => bool {
    return publish_now()
}

export func peek() => int pure {
    return 1
}
`
const WARMUP = `import lib

func main() sync {
    println(lib::outer())
}
`
const MAIN = `import { rewrite } from rewrite
import lib

rule add_zero(x: int) when lib::outer() {
    x + 0 => x
}

func redex(x: int) => int {
    return x * 1
}

func main() sync {
    let p = redex
    match p->rewrite<[add_zero]> {
        case error e => sync {
            println('rewrite error')
            1
        }
        case q => sync {
            println('rewritten')
            0
        }
    }
}
`
const MAIN_PURE = `import { rewrite } from rewrite
import lib

rule add_zero(x: int) when lib::peek() == 1 {
    x + 0 => x
}

func redex(x: int) => int {
    return x * 1
}

func main() sync {
    let p = redex
    match p->rewrite<[add_zero]> {
        case error e => sync {
            println('rewrite error')
            1
        }
        case q => sync {
            println('rewritten')
            0
        }
    }
}
`
fs.writeFileSync(path.join(work, 'lib.cml'), LIB)
fs.writeFileSync(path.join(work, 'warmup.cml'), WARMUP)
fs.writeFileSync(path.join(work, 'main.cml'), MAIN)
fs.writeFileSync(path.join(work, 'main_pure.cml'), MAIN_PURE)
const warmupEntry = path.join(work, 'warmup.cml')
const mainEntry = path.join(work, 'main.cml')
const pureEntry = path.join(work, 'main_pure.cml')
const BACKENDS = ['nvm', 'fvm', 'jit', 'prl']

const checks = []
function check(name, holds, detail) {
    checks.push({ name, holds: Boolean(holds), detail: detail ?? '' })
}

/** One run of a fixture entry under the given arguments, its streams trimmed to LF. */
function run(args, cacheDir) {
    const r = spawnSync(camel, args, {
        cwd: work,
        encoding: 'utf-8',
        env: { ...process.env, CAMEL_HOME: home, CAMEL_PACKAGES: work },
        timeout: 600000,
    })
    const stdout = (r.stdout || '').replace(/\r\n/g, '\n').trim()
    const stderr = (r.stderr || '').replace(/\r\n/g, '\n')
    return { status: r.status, stdout, stderr, text: `${stdout}\n${stderr}`, cacheDir }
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

/** The cache rows a run recorded for the `lib` unit. */
function libRows(stderr) {
    return phaseRows(stderr).filter((row) => row.detail === 'lib' || row.detail.startsWith('lib '))
}

/**
 * The EffectInRuleCondition report of a run, from its error line through the rule's position, up
 * to the help: the subject, the position of the write and the rule's own position, verbatim.
 */
function ruleConditionReport(text) {
    const lines = text.split('\n')
    const start = lines.findIndex((line) =>
        line.startsWith('error[SemanticDiag::EffectInRuleCondition]')
    )
    if (start < 0) return null
    let end = start + 1
    while (end < lines.length && !lines[end].startsWith('help:') && !lines[end].startsWith('camel:')) {
        end += 1
    }
    let last = end - 1
    while (last > start && lines[last].trim() === '') last -= 1
    return lines.slice(start, last + 1).join('\n')
}

/** The containers a run wrote under a cache root for one source file. */
function containersOf(dir, stem) {
    if (!fs.existsSync(dir)) return []
    return fs
        .readdirSync(dir)
        .filter((name) => name.startsWith(`${stem}-`) && name.endsWith('.cmc'))
        .sort()
}

/** The container's header with its payload count shortened, so the body no longer reads back. */
function shortenPayload(bytes, drop) {
    const text = bytes.toString('latin1')
    const headerEnd = text.indexOf('\n\n')
    if (headerEnd < 0) throw new Error('the container has no blank line after its header')
    let seen = false
    const lines = text.slice(0, headerEnd).split('\n').map((line) => {
        if (!line.startsWith('payload ')) return line
        seen = true
        const count = Number(line.slice('payload '.length))
        return `payload ${Math.max(0, count - drop)}`
    })
    if (!seen) throw new Error('the container header has no payload count')
    return Buffer.concat([
        Buffer.from(`${lines.join('\n')}\n\n`, 'latin1'),
        bytes.subarray(headerEnd + 2),
    ])
}

/** Every key a parsed record carries, paths included. */
function keysOf(value, trail = '') {
    if (value === null || typeof value !== 'object') return []
    const keys = []
    for (const [key, inner] of Object.entries(value)) {
        const here = trail === '' ? key : `${trail}.${key}`
        keys.push(here)
        keys.push(...keysOf(inner, here))
    }
    return keys
}

const coldReports = {}
const pureContainers = {}
const warmReports = {}

for (const backend of BACKENDS) {
    const coldCache = path.join(work, `cache-cold-${backend}`)
    const pureCache = path.join(work, `cache-pure-${backend}`)
    const warmCache = path.join(work, `cache-warm-${backend}`)
    const brokenCache = path.join(work, `cache-broken-${backend}`)

    // Cold: the unit is compiled from its source, and the write is reported in the function that
    // makes it, at the write.
    const cold = run(['--cache-dir', coldCache, '--time-phases', mainEntry, `std::${backend}`])
    coldReports[backend] = ruleConditionReport(cold.text)
    check(
        `cold ${backend}: the write in the condition's callee is reported by its subject and position`,
        cold.status !== 0 &&
            coldReports[backend] !== null &&
            coldReports[backend].includes(
                "The call of 'println' in the function 'lib::publish_now' has an effect, and it is inside the condition of the rule 'add_zero'."
            ) &&
            coldReports[backend].includes('note: the rule'),
        `exit ${cold.status}, report ${JSON.stringify(coldReports[backend])}`
    )
    check(
        `cold ${backend}: the lib unit is a miss`,
        libRows(cold.stderr).some((row) => row.name === 'cache.miss') &&
            !libRows(cold.stderr).some((row) => row.name === 'cache.hit'),
        `rows ${JSON.stringify(libRows(cold.stderr))}`
    )

    // Cold, pure: a condition that calls a pure function of the cached unit is accepted, and the
    // unit's container is one this tree's record format reads and renders back unchanged.
    const pureCold = run(['--cache-dir', pureCache, '--time-phases', pureEntry, `std::${backend}`])
    const pureFiles = containersOf(pureCache, 'lib')
    check(
        `cold ${backend}: a pure callee in the condition is accepted`,
        pureCold.status === 0 && pureCold.stdout.includes('rewritten') &&
            ruleConditionReport(pureCold.text) === null,
        `exit ${pureCold.status}, stdout ${JSON.stringify(pureCold.stdout)}, text ${JSON.stringify(pureCold.text.slice(-200))}`
    )
    check(
        `cold ${backend}: the lib unit is written as one container`,
        pureFiles.length === 1,
        `files ${JSON.stringify(pureFiles)}`
    )
    if (pureFiles.length === 1) {
        pureContainers[backend] = fs.readFileSync(path.join(pureCache, pureFiles[0]))
        const container = readContainer(pureContainers[backend])
        const record = parseRecord(container.record)
        const keys = keysOf(record)
        const positionKeys = keys.filter((key) =>
            /(^|\.)(origin|origins|position|positions|line|lines|column|columns|span|spans|location|locations|source|sources)$/.test(key)
        )
        check(
            `cold ${backend}: the record is the format this tree writes and carries no position`,
            renderRecord(record).equals(container.record) && positionKeys.length === 0,
            `container version ${container.version}, position keys ${JSON.stringify(positionKeys)}`
        )
    }

    // Warm: prime the unit's cache from a program that only runs it, then run the rule's entry.
    fs.rmSync(warmCache, { recursive: true, force: true })
    const prime = run(['--cache-dir', warmCache, '--time-phases', warmupEntry, `std::${backend}`])
    check(
        `warm ${backend}: the priming program writes the lib unit`,
        prime.status === 0 && prime.stdout.includes('true') &&
            containersOf(warmCache, 'lib').length === 1,
        `exit ${prime.status}, stdout ${JSON.stringify(prime.stdout)}, files ${JSON.stringify(containersOf(warmCache, 'lib'))}`
    )
    const warm = run(['--cache-dir', warmCache, '--time-phases', mainEntry, `std::${backend}`])
    warmReports[backend] = ruleConditionReport(warm.text)
    check(
        `warm ${backend}: the lib unit is a hit`,
        libRows(warm.stderr).some((row) => row.name === 'cache.hit') &&
            !libRows(warm.stderr).some((row) => row.name === 'cache.miss'),
        `rows ${JSON.stringify(libRows(warm.stderr))}`
    )
    check(
        `warm ${backend}: the hit reports the same subject and position as the cold compile`,
        warm.status !== 0 &&
            warmReports[backend] !== null &&
            warmReports[backend] === coldReports[backend],
        `warm ${JSON.stringify(warmReports[backend])}, cold ${JSON.stringify(coldReports[backend])}`
    )
    const warmPure = run(['--cache-dir', warmCache, '--time-phases', pureEntry, `std::${backend}`])
    check(
        `warm ${backend}: a pure callee in the condition is accepted on a hit`,
        warmPure.status === 0 && warmPure.stdout.includes('rewritten') &&
            ruleConditionReport(warmPure.text) === null &&
            libRows(warmPure.stderr).some((row) => row.name === 'cache.hit'),
        `exit ${warmPure.status}, rows ${JSON.stringify(libRows(warmPure.stderr))}`
    )

    // A container whose body cannot be read: the unit is not a hit, its source is compiled, and
    // the report is the cold one.
    if (pureContainers[backend] !== undefined && pureFiles.length === 1) {
        fs.rmSync(brokenCache, { recursive: true, force: true })
        fs.mkdirSync(brokenCache)
        fs.writeFileSync(
            path.join(brokenCache, pureFiles[0]),
            shortenPayload(pureContainers[backend], 8)
        )
        const broken = run(['--cache-dir', brokenCache, '--time-phases', mainEntry, `std::${backend}`])
        const brokenReport = ruleConditionReport(broken.text)
        check(
            `warm ${backend}: a body that cannot be read is not a hit and the report is the cold one`,
            broken.status !== 0 &&
                brokenReport === coldReports[backend] &&
                !libRows(broken.stderr).some((row) => row.name === 'cache.hit') &&
                libRows(broken.stderr).some(
                    (row) => row.name === 'cache.miss' || row.name === 'cache.unreadable'
                ),
            `exit ${broken.status}, rows ${JSON.stringify(libRows(broken.stderr))}, report ${JSON.stringify(brokenReport)}`
        )
    }
}

const firstBackend = BACKENDS[0]
check(
    'the cold report is the same on every backend',
    BACKENDS.every((backend) => coldReports[backend] === coldReports[firstBackend]),
    `reports ${JSON.stringify(coldReports)}`
)
check(
    'the warm report is the same on every backend',
    BACKENDS.every((backend) => warmReports[backend] === warmReports[firstBackend]),
    `reports ${JSON.stringify(warmReports)}`
)

fs.rmSync(work, { recursive: true, force: true })

let failed = 0
for (const one of checks) {
    if (!one.holds) failed += 1
    process.stdout.write(
        `${one.holds ? 'ok  ' : 'FAIL'}  ${one.name}${one.holds ? '' : `\n      ${one.detail}`}\n`
    )
}
process.stdout.write(`module-cache-rule-condition: ${checks.length} checks, ${failed} failed\n`)
process.stdout.write(failed === 0 ? 'module-cache-rule-condition: ok\n' : 'module-cache-rule-condition: failed\n')
process.exit(failed === 0 ? 0 : 1)
