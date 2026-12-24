#!/usr/bin/env node
/**
 * The link readings of the static module form.
 *
 *   * The link map of `camel-staticcheck` (the closed host beside this case) names every object the
 *     linker pulled. It must name no member of `libcamel-compiler.a` and no standard-library
 *     scheduler or pass object (`nvm`, `fvm`, `prl`, `macro`, optimizer passes); the host calls the
 *     kernel and builtin entries and the five module entries, not a standard-library pass. Shared
 *     `std` objects such as the CPU feature selection the tensor closure reads are a reading, not
 *     a failure: they are listed with their directory and size.
 *   * Each installed module's static archive is linked, with its `LINK_MODULES` closure, the static
 *     kernel and the static std, by `ld -r` for that module's `camel_module_create_<name>` entry.
 *     The remaining undefined symbols are what those inputs alone do not supply. `compiler` (the
 *     compiler archive defines it) and `camel` (another Camel archive defines it) symbols are
 *     printed one by one; `external` symbols (the C++ runtime, Python or another outside library)
 *     are counted in the module's `PROBE` line, since the host's runtime supplies them. A module
 *     with no `compiler` symbol is compiler-free.
 *   * Standard-library archive members the module's closure pulled are printed with the source
 *     directory and size (the object bytes the linker took), because they are the module's `std`
 *     cost.
 *
 * This is a build-host reading: it uses the link map, `ld`, `nm`, `ar` and `c++filt` the build
 * itself uses. It is not part of any program's runtime path.
 *
 * Usage: node link_map_readings.mjs --camel <path to camel>
 */
import { spawnSync } from 'node:child_process'
import crypto from 'node:crypto'
import fs from 'node:fs'
import os from 'node:os'
import path from 'node:path'
import url from 'node:url'
import { takeCamel } from '../../../tools/camel-arg.mjs'

function usage(message) {
    fs.writeSync(2, `link_map_readings.mjs: ${message}\n`)
    process.exit(2)
}

// A setup failure is one line and must not be lost to `process.exit` closing a piped stdout.
function failNow(message) {
    fs.writeSync(1, `FAIL ${message}\n`)
    process.exit(1)
}

const HERE = path.dirname(url.fileURLToPath(import.meta.url))
const REPO_ROOT = path.resolve(HERE, '..', '..', '..', '..')
const { camel } = takeCamel(process.argv.slice(2), REPO_ROOT, usage)
if (!camel) {
    failNow('the camel executable was not given')
}

function findBuild(camelPath) {
    // The plan runs inside the checkout that owns the build: the test's own repository root has the
    // map, link graph and out/latest even when the binary it was handed is a retained install.
    const repoBuild = path.join(REPO_ROOT, 'build')
    if (fs.existsSync(path.join(repoBuild, 'camel-staticcheck.map'))) {
        return { buildDir: repoBuild, installRoot: path.join(REPO_ROOT, 'out', 'latest') }
    }
    let dir = path.dirname(path.resolve(camelPath))
    for (let i = 0; i < 8; ++i) {
        if (fs.existsSync(path.join(dir, 'build', 'camel-staticcheck.map'))) {
            return { buildDir: path.join(dir, 'build'), installRoot: path.join(dir, 'out', 'latest') }
        }
        const parent = path.dirname(dir)
        if (parent === dir) break
        dir = parent
    }
    // A run that reuses a retained install has no build tree of its own; the slot that built that
    // install is a sibling of this checkout. This is a reading of that build, named by MAP_SOURCE.
    const slotRoot = path.join(path.dirname(REPO_ROOT), '.slots')
    try {
        const want = crypto.createHash('sha256').update(fs.readFileSync(camelPath)).digest('hex')
        const candidates = fs
            .readdirSync(slotRoot)
            .filter((name) => name.startsWith('build-'))
            .map((name) => {
                const buildDir = path.join(slotRoot, name, 'build')
                const map = path.join(buildDir, 'camel-staticcheck.map')
                const binary = path.join(slotRoot, name, 'out', 'latest', 'bin', 'camel')
                let sha = null
                try {
                    sha = crypto.createHash('sha256').update(fs.readFileSync(binary)).digest('hex')
                } catch {
                    // The slot's install is gone; its map cannot be shown to belong to this binary.
                }
                return {
                    buildDir,
                    map,
                    sha,
                    mtime: fs.existsSync(map) ? fs.statSync(map).mtimeMs : -1,
                }
            })
            .filter((candidate) => candidate.mtime >= 0 && candidate.sha === want)
            .sort((a, b) => b.mtime - a.mtime)
        if (candidates.length > 0) {
            const installRoot = path.dirname(path.dirname(path.resolve(camelPath)))
            return {
                buildDir: candidates[0].buildDir,
                installRoot,
                slot: path.basename(path.dirname(candidates[0].buildDir)),
            }
        }
    } catch {
        // No sibling slots: the caller reports no build map.
    }
    return null
}

const layout = findBuild(camel)
if (!layout) {
    failNow(`no build/camel-staticcheck.map above ${camel}`)
}
const libsDir = path.join(layout.installRoot, 'libs')
const mapPath = path.join(layout.buildDir, 'camel-staticcheck.map')
const linksPath = path.join(layout.buildDir, 'camel-module-links-Release.txt')
if (!fs.existsSync(linksPath)) {
    failNow(`no module link graph at ${linksPath}`)
}
if (!fs.existsSync(libsDir)) {
    failNow(`no installed static libraries at ${libsDir}`)
}

function run(command, args, options = {}) {
    // `nm` over `libcamel-compiler.a` prints more than Node's 1 MiB default child buffer.
    const result = spawnSync(command, args, {
        encoding: 'utf8',
        timeout: 120000,
        maxBuffer: 256 * 1024 * 1024,
        ...options,
    })
    if (result.error) {
        throw new Error(`${command} did not start: ${result.error.message}`)
    }
    return result
}

function firstTool(candidates) {
    for (const candidate of candidates) {
        if (spawnSync(candidate, ['--version'], { encoding: 'utf8', timeout: 10000 }).status === 0) {
            return candidate
        }
    }
    return candidates[0]
}
const LD = firstTool(['ld', 'ld.lld'])
const NM = firstTool(['nm', 'llvm-nm'])
const AR = firstTool(['ar', 'llvm-ar'])
const CXXFILT = firstTool(['c++filt', 'llvm-cxxfilt'])

// Object member names in an archive are the source basename plus `.o`; compile_commands.json is
// the build's own record of which source directory produced each one. A basename may be shared
// (`module.cpp.o`), so a member maps to every matching directory and the reading keeps them all.
const stdDirs = new Map()
try {
    const compileCommands = JSON.parse(
        fs.readFileSync(path.join(layout.buildDir, 'compile_commands.json'), 'utf8')
    )
    for (const entry of compileCommands) {
        const file = String(entry.file ?? '').replace(/\\/g, '/')
        const marker = '/src/stdlib/std/'
        const at = file.indexOf(marker)
        if (at < 0) continue
        const relative = file.slice(at + marker.length)
        const object = entry.output
            ? path.posix.basename(String(entry.output).replace(/\\/g, '/'))
            : `${path.posix.basename(relative)}.o`
        const dir = `src/stdlib/std/${path.posix.dirname(relative)}`
        if (!stdDirs.has(object)) stdDirs.set(object, [])
        if (!stdDirs.get(object).includes(dir)) stdDirs.get(object).push(dir)
    }
} catch {
    // A build without compile_commands still gets the size reading; the directory is then unknown.
}
function stdDirOf(member) {
    const dirs = stdDirs.get(member) ?? []
    return dirs.length > 0 ? dirs.join('|') : 'unknown'
}
const forbiddenStdDirs = [
    'src/stdlib/std/fvm',
    'src/stdlib/std/nvm',
    'src/stdlib/std/prl',
    'src/stdlib/std/macro',
    'src/stdlib/std/cxx/opt',
]
function isForbiddenStdMember(member) {
    if (member === 'pass_call_operator.cpp.o' || member === 'std_pass_call.cpp.o') return true
    return (stdDirs.get(member) ?? []).some((dir) =>
        forbiddenStdDirs.some((prefix) => dir === prefix || dir.startsWith(`${prefix}/`))
    )
}

function loadedMembers(mapText, archiveName) {
    const members = []
    const expression = new RegExp(`${archiveName.replace(/[.*+?^${}()|[\]\\]/g, '\\$&')}\\(([^)]+)\\)`, 'g')
    for (const match of mapText.matchAll(expression)) {
        if (!members.includes(match[1])) members.push(match[1])
    }
    return members
}

const mapText = fs.readFileSync(mapPath, 'utf8')
if (layout.slot) console.log(`MAP_SOURCE slot=${layout.slot} build=${layout.buildDir} install=${layout.installRoot}`)
const compilerMembers = loadedMembers(mapText, 'libcamel-compiler.a')
const stdMembers = loadedMembers(mapText, 'libcamel-std.a')
console.log(`MAP staticcheck compiler_members=${compilerMembers.length} std_members=${stdMembers.length}`)
for (const member of compilerMembers) console.log(`MAP staticcheck compiler_member ${member}`)
for (const member of stdMembers) {
    console.log(`MAP staticcheck std_member ${member} dir=${stdDirOf(member)}`)
}

const libs = fs.readdirSync(libsDir)
const moduleArchives = new Map()
for (const file of libs) {
    const match = /^libcamel-module-(.+)\.a$/.exec(file)
    if (match) moduleArchives.set(match[1], path.join(libsDir, file))
}
const kernelArchive = path.join(libsDir, 'libcamel-kernel.a')
const stdArchive = path.join(libsDir, 'libcamel-std.a')
const compilerArchive = path.join(libsDir, 'libcamel-compiler.a')
for (const [label, archive] of [
    ['kernel', kernelArchive],
    ['std', stdArchive],
    ['compiler', compilerArchive],
]) {
    if (!fs.existsSync(archive)) {
        failNow(`no static ${label} archive at ${archive}`)
    }
}

// The module graph is the configure's own: one line per declared LINK_MODULES pair.
const links = new Map()
for (const line of fs.readFileSync(linksPath, 'utf8').split(/\r?\n/)) {
    const [dependent, needed] = line.trim().split(/\s+/)
    if (!dependent || !needed) continue
    if (!links.has(dependent)) links.set(dependent, [])
    links.get(dependent).push(needed)
}
function closureOf(name) {
    const seen = new Set()
    const pending = [name]
    while (pending.length > 0) {
        const current = pending.pop()
        if (seen.has(current)) continue
        seen.add(current)
        for (const needed of links.get(current) ?? []) pending.push(needed)
    }
    return [...seen]
}

// One `nm -A -g` reads every archive and every linked probe object at once. The archive rows give
// the definitions (`compiler` and `camel` names); the probe rows give the undefined names each
// probe leaves. An archive row names its member before the symbol fields, so it has two separators
// after the path; a plain object row has one.
function parseNm(text, inputs) {
    const definitions = new Map()
    const undefinedByFile = new Map()
    // `nm -A` prints a file's rows together, so holding the file the last row named makes the
    // common case one prefix test instead of one per input; a row for another file falls back to
    // the longest-first search. Only this call adds the prefix fields.
    for (const input of inputs) {
        input.colonPrefix = `${input.path}:`
        input.parenPrefix = `${input.path}(`
    }
    const ordered = [...inputs].sort((a, b) => b.path.length - a.path.length)
    const add = (map, key, symbol) => {
        if (!map.has(key)) map.set(key, new Set())
        map.get(key).add(symbol)
    }
    let current = null
    for (const line of text.split(/\r?\n/)) {
        if (!line.trim()) continue
        let input = null
        let insideMember = false
        if (current && line.startsWith(current.colonPrefix)) {
            input = current
        } else if (current && current.archive && line.startsWith(current.parenPrefix)) {
            input = current
            insideMember = true
        } else {
            for (const candidate of ordered) {
                if (line.startsWith(candidate.colonPrefix)) {
                    input = candidate
                    break
                }
                if (candidate.archive && line.startsWith(candidate.parenPrefix)) {
                    input = candidate
                    insideMember = true
                    break
                }
            }
            current = input
        }
        if (!input) continue
        let rest
        if (insideMember) {
            const close = line.indexOf('):', input.path.length + 1)
            if (close < 0) continue
            rest = line.slice(close + 2)
        } else {
            rest = line.slice(input.path.length + 1)
            if (input.archive) {
                const colon = rest.indexOf(':')
                if (colon < 0) continue
                rest = rest.slice(colon + 1)
            }
        }
        const match = /^\s*(?:([0-9a-fA-F]+)\s+)?([A-Za-z?])\s+(\S+)\s*$/.exec(rest)
        if (!match) continue
        const [, address, type, symbol] = match
        if (address) {
            if (input.archive) add(definitions, input.path, symbol)
        } else if (!input.archive && type === 'U') {
            add(undefinedByFile, input.path, symbol)
        }
    }
    return { definitions, undefinedByFile }
}

function demangle(names) {
    if (names.length === 0) return []
    const result = run(CXXFILT, [], { input: names.join('\n') })
    if (result.status !== 0) return names
    const lines = result.stdout.split(/\r?\n/)
    return names.map((name, index) => lines[index] ?? name)
}

function archiveSizes(archive) {
    const sizes = new Map()
    const result = run(AR, ['tv', archive])
    if (result.status !== 0) return sizes
    for (const line of result.stdout.split(/\r?\n/)) {
        const fields = line.trim().split(/\s+/)
        if (fields.length < 7) continue
        const size = Number(fields[2])
        const name = fields[fields.length - 1]
        if (Number.isFinite(size)) sizes.set(name, size)
    }
    return sizes
}
const stdSizes = archiveSizes(stdArchive)

const tmp = fs.mkdtempSync(path.join(os.tmpdir(), 'camel-static-link-'))
process.on('exit', () => fs.rmSync(tmp, { recursive: true, force: true }))

// `test`, `test_support` and `dup_probe` are the test channel's modules: they are not part of a
// deployed program's module closure and may keep compiler symbols. The three transform modules are
// the runtime graph-rewriting ones the design names.
const exceptions = new Set([
    'transforms',
    'rewrite',
    'autodiff',
    'test',
    'test_support',
    'dup_probe'
])
const compilerFree = []
const failedModules = []
const failedChecks = []
let failed = false
const linked = new Map()
const linkFailures = new Map()
const moduleNames = [...moduleArchives.keys()].sort()
for (const name of moduleNames) {
    try {
        const needed = closureOf(name)
        const missingModules = needed.filter((module) => !moduleArchives.has(module))
        if (missingModules.length > 0) {
            linkFailures.set(name, `closure lacks modules ${missingModules.join(',')}`)
            failed = true
            failedModules.push(`${name} closure lacks modules ${missingModules.join(',')}`)
            continue
        }
        const probeMap = path.join(tmp, `${name}.map`)
        const outFile = path.join(tmp, `${name}.o`)
        const archives = needed.map((module) => moduleArchives.get(module))
        const link = run(LD, [
            '-r',
            '-u',
            `camel_module_create_${name}`,
            '--start-group',
            ...archives,
            stdArchive,
            kernelArchive,
            '--end-group',
            `-Map=${probeMap}`,
            '-o',
            outFile,
        ])
        if (link.status !== 0) {
            linkFailures.set(
                name,
                `ld exit ${link.status}: ${link.stderr.trim().split(/\r?\n/)[0]}`
            )
            failed = true
            failedModules.push(`${name} ld exit ${link.status}`)
            continue
        }
        const probeText = fs.readFileSync(probeMap, 'utf8')
        linked.set(name, {
            outFile,
            pulledStd: loadedMembers(probeText, 'libcamel-std.a'),
        })
    } catch (error) {
        const message = error?.message ?? String(error)
        linkFailures.set(name, `threw ${message}`)
        failed = true
        failedModules.push(`${name} threw ${message}`)
    }
}

const archivePaths = [compilerArchive, kernelArchive, stdArchive, ...moduleArchives.values()]
const probeInputs = [...linked.values()].map((probe) => probe.outFile)
const nmResult = run(NM, ['-A', '-g', ...archivePaths, ...probeInputs])
if (nmResult.status !== 0) {
    failed = true
    failedChecks.push(`the static link symbol read (nm) exited ${nmResult.status}`)
    console.log(`FAIL the static link symbol read (nm) exited ${nmResult.status}`)
}
const symbolRead = parseNm(nmResult.stdout, [
    ...archivePaths.map((archive) => ({ path: archive, archive: true })),
    ...probeInputs.map((outFile) => ({ path: outFile, archive: false })),
])
const compilerDefined = symbolRead.definitions.get(compilerArchive) ?? new Set()
const allCamelDefined = new Set(compilerDefined)
for (const archive of [kernelArchive, stdArchive, ...moduleArchives.values()]) {
    for (const symbol of symbolRead.definitions.get(archive) ?? []) allCamelDefined.add(symbol)
}

for (const name of moduleNames) {
    if (linkFailures.has(name)) {
        console.log(`PROBE_FAIL ${name} ${linkFailures.get(name)}`)
        continue
    }
    const probe = linked.get(name)
    const undefinedNames = [...(symbolRead.undefinedByFile.get(probe.outFile) ?? [])].sort()
    const compilerMissing = undefinedNames.filter((symbol) => compilerDefined.has(symbol))
    const otherCamelMissing = undefinedNames.filter(
        (symbol) => !compilerDefined.has(symbol) && allCamelDefined.has(symbol)
    )
    const externalMissing = undefinedNames.filter((symbol) => !allCamelDefined.has(symbol))
    console.log(
        `PROBE ${name} missing=${undefinedNames.length} compiler_missing=${compilerMissing.length} ` +
            `other_camel_missing=${otherCamelMissing.length} external_missing=${externalMissing.length} ` +
            `std_members=${probe.pulledStd.length}`
    )
    for (const member of probe.pulledStd) {
        console.log(
            `STD_OBJECT ${name} ${member} dir=${stdDirOf(member)} size=${stdSizes.get(member) ?? 'unknown'}`
        )
    }
    const compilerMissingDisplay = demangle(compilerMissing)
    for (const [index, label] of compilerMissing.entries()) {
        console.log(`COMPILER_MISSING ${name} ${compilerMissingDisplay[index]} raw=${label}`)
    }
    const otherDisplay = demangle(otherCamelMissing)
    for (const [index, symbol] of otherCamelMissing.entries()) {
        console.log(`OTHER_CAMEL_MISSING ${name} ${otherDisplay[index]} raw=${symbol}`)
    }
    if (compilerMissing.length === 0) {
        compilerFree.push(name)
    } else if (!exceptions.has(name)) {
        failed = true
        failedModules.push(`${name} compiler_missing=${compilerMissing.length}`)
        console.log(`UNEXPECTED_COMPILER_DEPENDENT ${name}`)
    }
}

if (compilerMembers.length !== 0) {
    failed = true
    failedChecks.push('the static host link map names compiler objects')
    console.log('FAIL the static host link map names compiler objects')
}
for (const member of stdMembers) {
    if (isForbiddenStdMember(member)) {
        failed = true
        const failure = `the static host link map names a std scheduler/pass object: ${member}`
        failedChecks.push(failure)
        console.log(`FAIL ${failure}`)
    }
}
// A std object the closed host's module closures pull (for example the CPU feature selection the
// tensor closure reads) is not a scheduler or a pass: the list above is the reading, and the
// per-module section below names every std archive member each module closure takes.
for (const required of ['onnx', 'tiles']) {
    if (!compilerFree.includes(required)) {
        failed = true
        const failure = `${required} is not compiler-free in this reading`
        failedChecks.push(failure)
        console.log(`FAIL ${failure}`)
    }
}
if (failed) {
    // Read the tail of a failed run without a `process.exit`: with piped stdout an immediate exit
    // can drop every line written since the last flush, which is exactly the failure summary.
    console.log('FAIL static link map readings')
    console.log(`FAIL_SUMMARY failed_modules=${failedModules.length} failed_checks=${failedChecks.length}`)
    for (const failure of failedModules) console.log(`FAIL_MODULE ${failure}`)
    for (const failure of failedChecks) console.log(`FAIL_CHECK ${failure}`)
    console.log(`--- map: ${mapPath}`)
    process.exitCode = 1
} else {
    console.log(`COMPILER_FREE ${compilerFree.join(' ')}`)
    console.log(`PASS static link readings: no compiler objects and no std scheduler/pass objects in the closed host map; ${moduleArchives.size} modules probed; onnx and tiles are compiler-free`)
}
