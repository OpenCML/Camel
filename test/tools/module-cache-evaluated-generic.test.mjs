// Copyright (c) the OpenCML Organization
// SPDX-License-Identifier: MIT

/*
 * A cached unit's declaration held back for a compile-time evaluation.
 *
 * A unit the cache served keeps its declarations as fact rows: the record names a function and
 * where its body came from, and the body is read from the unit's source the first time something
 * needs it. A compile-time evaluation (`static` over a plain function of that unit) is the first
 * thing that needs a body back, and it reads the body from the source the record points at. The
 * declaration it reads for is checked on a tree of the evaluation's own, with diagnostics of its
 * own; the unit's own checker stays the one that reads its tree. The evaluation must not take the
 * unit's front end over: a checker that replaces the unit's own and is released at the right time
 * clears the typed-body source of the unit's tree on its way out, and every generic instance of
 * that unit checked after that finds nothing to read. The instance's body then goes unchecked by
 * the checker: the call it fails on is built and run instead of being reported.
 *
 * This case pins the shape: the unit is a hit, the evaluation reads the declaration's body from
 * the source, and then a generic of the same unit instantiated with a second type whose body has a
 * type error reports that error. The report is the cold one, byte for byte, on all four back ends,
 * and every warm run ends as the cold one does. Under an instrumented build the same warm run is
 * also where the lifetime of that checked copy is read: the process must tear down with nothing
 * left dangling, so the check fails on a build that keeps the copy alive past the source it names.
 */

import { spawnSync } from '../../scripts/lib/child-process.mjs'
import fs from 'node:fs'
import os from 'node:os'
import path from 'node:path'
import { fileURLToPath } from 'node:url'

const repoRoot = path.dirname(path.dirname(path.dirname(fileURLToPath(import.meta.url))))
const home = process.env.CAMEL_HOME || path.join(repoRoot, 'out', 'latest')
const camel =
    process.env.CAMEL_BIN ??
    path.join(home, 'bin', process.platform === 'win32' ? 'camel.exe' : 'camel')

if (!fs.existsSync(camel)) {
    process.stdout.write(
        `module-cache-evaluated-generic: no camel binary at ${camel}, so nothing was measured and nothing is judged\n`
    )
    process.exit(3)
}
const work = fs.mkdtempSync(path.join(os.tmpdir(), 'module-cache-evaluated-generic-'))

const LIB = `export func shift(k: int) => int pure {
    return k + 2
}

#on(host)
export func twice::<T>(x: T) => T {
    let n: int = x
    return x
}
`
const WARMUP = `import lib

func main() sync {
    println(lib::twice(3))
}
`
const MAIN = `import lib

func probe() => int {
    let a = static lib::shift(2)
    return a
}

func main() sync {
    println(probe())
    println(lib::twice(3))
    println(lib::twice(false))
}
`
fs.writeFileSync(path.join(work, 'lib.cml'), LIB)
fs.writeFileSync(path.join(work, 'warmup.cml'), WARMUP)
fs.writeFileSync(path.join(work, 'main.cml'), MAIN)
const warmupEntry = path.join(work, 'warmup.cml')
const mainEntry = path.join(work, 'main.cml')
const BACKENDS = ['nvm', 'fvm', 'jit', 'prl']
// A process that tears down with a checker reading a tree already released does not always die
// on the same run: the release of the evaluation's tree is what the exit has to read, and the
// allocator decides whether the bytes still look like the tree. A handful of plain warm runs,
// beside the report comparison, is what the reading is.
const WARM_REPEATS = 4

const checks = []
function check(name, holds, detail) {
    checks.push({ name, holds: Boolean(holds), detail: detail ?? '' })
}

/**
 * True when the run's stderr carries no report of a memory error. Under an instrumented build the
 * report is printed at exit, after the compile's own output: a run that reads a released tree is
 * not a run that reported the compile error.
 */
function memoryClean(stderr) {
    return !stderr.includes('AddressSanitizer') && !stderr.includes('MemorySanitizer')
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
 * The diagnostic report of a failed compile: from its first error line through the closing
 * `camel:` count, with the log lines a verbose run prints before it and the phase report a
 * `--time-phases` run prints after it left out.
 */
function errorReport(text) {
    const lines = text.split('\n')
    const start = lines.findIndex((line) => line.startsWith('error['))
    if (start < 0) return null
    const close = lines.findIndex((line, index) => index >= start && /^camel: \d+ errors?$/.test(line))
    if (close >= 0) return lines.slice(start, close + 1).join('\n')
    let end = lines.length
    while (end > start && lines[end - 1].trim() === '') end -= 1
    return lines.slice(start, end).join('\n')
}

const coldReports = {}
const warmReports = {}

for (const backend of BACKENDS) {
    const coldCache = path.join(work, `cache-cold-${backend}`)
    const warmCache = path.join(work, `cache-warm-${backend}`)

    // Cold: the unit is compiled from its source; the second instance's body is checked against
    // its concrete type, and the declaration's own type error is reported at the declaration in
    // the instance it was written for.
    const cold = run(['--cache-dir', coldCache, '--time-phases', mainEntry, `std::${backend}`])
    coldReports[backend] = errorReport(cold.stderr)
    check(
        `cold ${backend}: the instance's type error is reported at the declaration in the instance`,
        cold.status === 1 &&
            cold.stdout === '' &&
            memoryClean(cold.stderr) &&
            coldReports[backend] !== null &&
            coldReports[backend].includes('error[SemanticDiag::DeclaredTypeMismatch]') &&
            coldReports[backend].includes(
                "This value has type 'bool', which is not the declared type 'int'."
            ) &&
            coldReports[backend].includes('lib.cml:7:5') &&
            coldReports[backend].includes(
                "note: in the instance 'twice<bool>' of the generic function 'twice' with T = bool, instantiated by the call"
            ) &&
            coldReports[backend].includes('main.cml:11:23'),
        `exit ${cold.status}, stdout ${JSON.stringify(cold.stdout)}, report ${JSON.stringify(coldReports[backend])}`
    )
    check(
        `cold ${backend}: the lib unit is a miss and no body is read from a record's source`,
        cold.status === 1 &&
            libRows(cold.stderr).some((row) => row.name === 'cache.miss') &&
            !libRows(cold.stderr).some((row) => row.name === 'cache.hit') &&
            !cold.stderr.includes('read from its source'),
        `rows ${JSON.stringify(libRows(cold.stderr))}`
    )

    // Warm: prime the unit's cache from a program that instantiates it once, then run the entry.
    fs.rmSync(warmCache, { recursive: true, force: true })
    const prime = run(['--cache-dir', warmCache, '--time-phases', warmupEntry, `std::${backend}`])
    check(
        `warm ${backend}: the priming program builds the lib unit`,
        prime.status === 0 && prime.stdout === '3',
        `exit ${prime.status}, stdout ${JSON.stringify(prime.stdout)}`
    )

    const warm = run(['--cache-dir', warmCache, '--time-phases', mainEntry, `std::${backend}`])
    warmReports[backend] = errorReport(warm.stderr)
    check(
        `warm ${backend}: the lib unit is a hit`,
        warm.status === 1 &&
            libRows(warm.stderr).some((row) => row.name === 'cache.hit') &&
            !libRows(warm.stderr).some((row) => row.name === 'cache.miss'),
        `exit ${warm.status}, rows ${JSON.stringify(libRows(warm.stderr))}`
    )
    check(
        `warm ${backend}: the cached run reports the same error as the cold compile`,
        warm.status === 1 &&
            warm.stdout === '' &&
            memoryClean(warm.stderr) &&
            warmReports[backend] !== null &&
            warmReports[backend] === coldReports[backend],
        `warm ${JSON.stringify(warmReports[backend])}, cold ${JSON.stringify(coldReports[backend])}`
    )

    // The verbose warm run is where the evaluation's read of the record's declaration is seen:
    // the declaration is the unit's fact row, whose body is read from the source the record names,
    // and the pending declaration row is the one the second instance comes from.
    const verbose = run([
        '-vv',
        '--cache-dir',
        warmCache,
        '--time-phases',
        mainEntry,
        `std::${backend}`,
    ])
    check(
        `warm ${backend}: the evaluation reads the declaration's body back from its source`,
        verbose.status === 1 &&
            memoryClean(verbose.stderr) &&
            errorReport(verbose.stderr) === coldReports[backend] &&
            verbose.stderr.includes(
                "the resolved body of 'lib' is not a function with a body"
            ) &&
            verbose.stderr.includes("the record's declaration is read from its source"),
        `exit ${verbose.status}, eval read ${JSON.stringify(
            verbose.stderr
                .split('\n')
                .filter((line) => line.includes('resolved body'))
                .slice(0, 2)
        )}`
    )

    // Plain warm runs again: the process ends the way the cold compile does, every time. On the
    // unfixed tree the checker released with the evaluation's tree is still the unit's own: it
    // reads the unit's tree back when it goes down and the process can die at exit.
    let unstable = null
    for (let i = 0; i < WARM_REPEATS; i += 1) {
        const again = run(['--cache-dir', warmCache, '--time-phases', mainEntry, `std::${backend}`])
        const report = errorReport(again.stderr)
        if (
            again.status !== 1 ||
            report !== coldReports[backend] ||
            !memoryClean(again.stderr)
        ) {
            unstable = {
                run: i + 1,
                status: again.status,
                stdout: again.stdout.slice(0, 200),
                stderr: again.stderr.slice(-400),
            }
            break
        }
    }
    check(
        `warm ${backend}: every warm run ends as the cold compile does`,
        unstable === null,
        `first unstable run ${JSON.stringify(unstable)}`
    )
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
process.stdout.write(
    `module-cache-evaluated-generic: ${checks.length} checks, ${failed} failed\n`
)
process.stdout.write(
    failed === 0
        ? 'module-cache-evaluated-generic: ok\n'
        : 'module-cache-evaluated-generic: failed\n'
)
process.exit(failed === 0 ? 0 : 1)
