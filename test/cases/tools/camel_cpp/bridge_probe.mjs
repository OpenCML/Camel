#!/usr/bin/env node
/**
 * `camel-cpp` end to end on a bridged program and on a program with no module.
 *
 *   * A bridged program (`runtime_bridge.cml`, the `this` module's `zen`) is translated, built and
 *     run by the installed `camel-cpp`: the generated main registers the module factory, links the
 *     archives its `CAMEL_LINK` manifest names, prints what `std::fvm` prints, and its `ldd` names
 *     no shared libcamel.
 *   * A program with no module names only `camel-kernel` in its manifest. Its link map must name no
 *     member of `libcamel-std.a`, and the bridged program's link map must name no member of
 *     `libcamel-compiler.a`. The link map is read on Linux with a temporary `CXX` wrapper adding
 *     `-Wl,-Map=...`; on a host without that flag the two checks are skipped with the reason, while
 *     the end-to-end run still has to pass.
 *
 * Usage: node bridge_probe.mjs [--camel <path>]
 */
import { spawnSync } from 'node:child_process'
import fs from 'node:fs'
import os from 'node:os'
import path from 'node:path'
import url from 'node:url'
import { takeCamel } from '../../../tools/camel-arg.mjs'

function usage(message) {
    process.stderr.write(`bridge_probe.mjs: ${message}\n`)
    process.exit(2)
}

const HERE = path.dirname(url.fileURLToPath(import.meta.url))
const REPO_ROOT = path.resolve(HERE, '..', '..', '..', '..')
const { camel } = takeCamel(process.argv.slice(2), REPO_ROOT, usage)
if (!camel) {
    console.log('FAIL the camel executable was not given')
    process.exit(1)
}

const camelCpp = path.join(path.dirname(camel), `camel-cpp${path.extname(camel)}`)
if (!fs.existsSync(camelCpp)) {
    console.log(`FAIL no camel-cpp beside ${camel}: looked for ${camelCpp}`)
    process.exit(1)
}
const bridgedSource = path.join(REPO_ROOT, 'test', 'cases', 'trans', 'cpp', 'runtime_bridge.cml')
const scalarSource = path.join(REPO_ROOT, 'test', 'cases', 'trans', 'cpp', 'exec_mod_scalar.cml')
for (const source of [bridgedSource, scalarSource]) {
    if (!fs.existsSync(source)) {
        console.log(`FAIL the source program is missing: ${source}`)
        process.exit(1)
    }
}

const tmp = fs.mkdtempSync(path.join(process.env.CAMEL_TEST_TMPDIR || os.tmpdir(), 'camel-cpp-bridge-'))
const env = { ...process.env, CAMEL_HOME: path.resolve(path.dirname(camel), '..') }
const exeSuffix = process.platform === 'win32' ? '.exe' : ''

function fail(message) {
    console.log(`FAIL ${message}`)
    process.exit(1)
}

function loadedMembers(mapText, archiveName) {
    const members = []
    const expression = new RegExp(`${archiveName.replace(/[.*+?^${}()|[\]\\]/g, '\\$&')}\\(([^)]+)\\)`, 'g')
    for (const match of mapText.matchAll(expression)) {
        if (!members.includes(match[1])) members.push(match[1])
    }
    return members
}

/**
 * Run `camel-cpp` with a temporary CXX wrapper that adds `-Wl,-Map=<map>`. The wrapper is a shell
 * script, so this is Linux only; a host whose compiler takes no such flag skips the map reading.
 */
function buildWithMap(source, stem, mapPath) {
    const wrapper = path.join(tmp, `cxx-map-${stem}.sh`)
    const realCompiler = process.env.CXX || 'c++'
    fs.writeFileSync(
        wrapper,
        '#!/bin/sh\n' + 'exec "${REAL_CXX:-c++}" "$@" "-Wl,-Map=${MAP_PATH}"\n',
        { encoding: 'utf8', mode: 0o755 },
    )
    const copy = path.join(tmp, `${stem}.cml`)
    fs.copyFileSync(source, copy)
    const executable = path.join(tmp, `${stem}${exeSuffix}`)
    const cpp = path.join(tmp, `${stem}.cpp`)
    const runEnv = { ...env, CXX: wrapper, REAL_CXX: realCompiler, MAP_PATH: mapPath }
    const translated = spawnSync(camelCpp, [copy, '-o', executable], { cwd: tmp, encoding: 'utf8', env: runEnv })
    if (translated.status !== 0) {
        fail(
            `camel-cpp exited ${translated.status} for ${stem}\n` +
                `      stdout: ${JSON.stringify(translated.stdout)}\n` +
                `      stderr: ${JSON.stringify(translated.stderr)}`,
        )
    }
    if (!fs.existsSync(executable) || !fs.existsSync(cpp)) fail(`camel-cpp left no executable/source for ${stem}`)
    if (!fs.existsSync(mapPath)) fail(`the CXX wrapper produced no link map at ${mapPath}`)
    return { executable, cpp, mapText: fs.readFileSync(mapPath, 'utf8') }
}

try {
    // The bridged program: build, run and compare with the interpreter.
    const bridgedCopy = path.join(tmp, 'runtime_bridge.cml')
    fs.copyFileSync(bridgedSource, bridgedCopy)
    const bridgedExe = path.join(tmp, `runtime_bridge${exeSuffix}`)
    const bridgedCpp = path.join(tmp, 'runtime_bridge.cpp')
    const bridged = spawnSync(camelCpp, [bridgedCopy, '-o', bridgedExe], { cwd: tmp, encoding: 'utf8', env })
    if (bridged.status !== 0) {
        fail(
            `camel-cpp exited ${bridged.status} on the bridged program\n` +
                `      stdout: ${JSON.stringify(bridged.stdout)}\n` +
                `      stderr: ${JSON.stringify(bridged.stderr)}`,
        )
    }
    if (!fs.existsSync(bridgedExe) || !fs.existsSync(bridgedCpp)) {
        fail('camel-cpp left no executable/source for the bridged program')
    }
    const bridgedText = fs.readFileSync(bridgedCpp, 'utf8')
    const bridgedManifest = bridgedText.split(/\r?\n/).find((line) => line.includes('// CAMEL_LINK:'))
    if (!bridgedManifest) fail('the bridged source has no CAMEL_LINK manifest')
    if (!bridgedManifest.includes('modules=this;')) {
        fail(`the bridged manifest does not name the this module: ${bridgedManifest}`)
    }
    if (!bridgedManifest.includes('camel-std')) {
        fail(`the bridged manifest does not name camel-std: ${bridgedManifest}`)
    }
    if (!bridgedText.includes('camel_module_create_this')) {
        fail('the generated main does not register the this module factory')
    }
    const reference = spawnSync(camel, [bridgedCopy, 'std::fvm'], { cwd: tmp, encoding: 'utf8', env })
    if (reference.status !== 0) {
        fail(`std::fvm exited ${reference.status}\n      stdout: ${JSON.stringify(reference.stdout)}\n      stderr: ${JSON.stringify(reference.stderr)}`)
    }
    const bridgedRun = spawnSync(bridgedExe, [], { cwd: tmp, encoding: 'utf8', env })
    if (bridgedRun.status !== 0) {
        fail(
            `the bridged program exited ${bridgedRun.status}\n` +
                `      stdout: ${JSON.stringify(bridgedRun.stdout)}\n      stderr: ${JSON.stringify(bridgedRun.stderr)}`,
        )
    }
    const output = (bridgedRun.stdout || '').replace(/\r\n/g, '\n')
    const expected = (reference.stdout || '').replace(/\r\n/g, '\n')
    if (output !== expected) {
        fail(`the bridged program printed ${JSON.stringify(output)}, std::fvm printed ${JSON.stringify(expected)}`)
    }
    if (process.platform === 'linux') {
        const ldd = spawnSync('ldd', [bridgedExe], { encoding: 'utf8' })
        if (ldd.status !== 0) fail(`ldd exited ${ldd.status}: ${ldd.stderr}`)
        const camelLibraries = ldd.stdout
            .split(/\r?\n/)
            .map((line) => line.trim().split(/\s+/)[0])
            .filter((name) => /^libcamel(?:\.so(?:\.\d+)*|\.dylib|\.dll)$/.test(name))
        if (camelLibraries.length > 0) fail(`the bridged executable still links libcamel: ${camelLibraries.join(', ')}\n${ldd.stdout}`)
    }

    // A program with no module: its manifest names only the kernel.
    const scalarCopy = path.join(tmp, 'exec_mod_scalar.cml')
    fs.copyFileSync(scalarSource, scalarCopy)
    const scalarExe = path.join(tmp, `exec_mod_scalar${exeSuffix}`)
    const scalarCpp = path.join(tmp, 'exec_mod_scalar.cpp')
    const scalar = spawnSync(camelCpp, [scalarCopy, '-o', scalarExe], { cwd: tmp, encoding: 'utf8', env })
    if (scalar.status !== 0) {
        fail(
            `camel-cpp exited ${scalar.status} on the no-module program\n` +
                `      stdout: ${JSON.stringify(scalar.stdout)}\n      stderr: ${JSON.stringify(scalar.stderr)}`,
        )
    }
    if (!fs.existsSync(scalarExe) || !fs.existsSync(scalarCpp)) {
        fail('camel-cpp left no executable/source for the no-module program')
    }
    const scalarText = fs.readFileSync(scalarCpp, 'utf8')
    const scalarManifest = scalarText.split(/\r?\n/).find((line) => line.includes('// CAMEL_LINK:'))
    if (!scalarManifest) fail('the no-module source has no CAMEL_LINK manifest')
    if (!scalarManifest.includes('modules=;') || !scalarManifest.includes('libraries=camel-kernel;')) {
        fail(`the no-module manifest names more than the kernel: ${scalarManifest}`)
    }
    const scalarRun = spawnSync(scalarExe, [], { cwd: tmp, encoding: 'utf8', env })
    if (scalarRun.status !== 0) fail(`the no-module program exited ${scalarRun.status}\n      stderr: ${JSON.stringify(scalarRun.stderr)}`)

    if (process.platform !== 'linux') {
        console.log(`skip link map: this host has no -Wl,-Map= wrapper (platform ${process.platform})`)
    } else {
        const bridgedMap = buildWithMap(bridgedSource, 'runtime_bridge_map', path.join(tmp, 'bridged.map'))
        const scalarMap = buildWithMap(scalarSource, 'exec_mod_scalar_map', path.join(tmp, 'scalar.map'))
        const bridgedCompiler = loadedMembers(bridgedMap.mapText, 'libcamel-compiler.a')
        const bridgedStd = loadedMembers(bridgedMap.mapText, 'libcamel-std.a')
        const scalarCompiler = loadedMembers(scalarMap.mapText, 'libcamel-compiler.a')
        const scalarStd = loadedMembers(scalarMap.mapText, 'libcamel-std.a')
        if (bridgedCompiler.length > 0) {
            fail(`the bridged link map names compiler objects: ${bridgedCompiler.join(', ')}`)
        }
        if (scalarStd.length > 0) {
            fail(`the no-module link map names std objects: ${scalarStd.join(', ')}`)
        }
        if (scalarCompiler.length > 0) {
            fail(`the no-module link map names compiler objects: ${scalarCompiler.join(', ')}`)
        }
        console.log(
            `link map: bridged compiler_members=${bridgedCompiler.length} std_members=${bridgedStd.length}; ` +
                `no-module compiler_members=${scalarCompiler.length} std_members=${scalarStd.length}`,
        )
    }
    console.log(`PASS camel-cpp bridged: ${bridgedManifest.trim()} stdout=${JSON.stringify(output)} ldd has no libcamel`)
} finally {
    fs.rmSync(tmp, { recursive: true, force: true })
}