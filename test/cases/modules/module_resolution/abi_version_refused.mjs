#!/usr/bin/env node
/**
 * A module compiled against an older module ABI is refused, and the refusal names both versions.
 *
 * The version is not a field in the file's header: the loader opens the module and calls the
 * exported `camel_module_abi_version`, then compares it with `CAMEL_MODULE_ABI_VERSION` in the
 * headers it was built from. So a module that answers an older number is refused before its
 * factory is looked up, and that is what a `.cmo` from an older install gets.
 *
 * The case builds two real shared objects in its scratch directory, each beside the program that
 * imports it (the `.cmo` beside its `.cml` rule):
 *
 *   1. `stub.cmo` answers 3 where the host expects the current number: the program is refused
 *      with "ABI version mismatch: .cmo has version 3, host expects <current>". If the loader
 *      accepted any version, the program would run and print the value the stub declares.
 *   2. `noversion.cmo` exports no `camel_module_abi_version` at all: "camel_module_abi_version not
 *      found in <path> (rebuild .cmo with current SDK)". That is the module older than the check.
 *
 * Both refusals are read as they are printed, so a host that changed the wording, the version it
 * expects, or the symbol it looks for turns this red.
 *
 * Usage: node abi_version_refused.mjs   (CAMEL_HOME names the install to drive)
 */

import fs from 'node:fs'
import os from 'node:os'
import path from 'node:path'
import url from 'node:url'
import { spawnSync } from 'node:child_process'

const HERE = path.dirname(url.fileURLToPath(import.meta.url))

function fail(why, detail) {
    console.log(`FAIL ${why}${detail ? `\n     ${detail}` : ''}`)
    process.exit(1)
}

const camelHome = process.env.CAMEL_HOME
if (!camelHome) fail('CAMEL_HOME is not set: the install to drive is not named')
const camel = path.join(camelHome, 'bin', process.platform === 'win32' ? 'camel.exe' : 'camel')
if (!fs.existsSync(camel)) fail(`no camel binary at ${camel}`)

function findCompiler() {
    const candidates = [process.env.CXX, 'clang++', 'g++', 'c++'].filter(Boolean)
    for (const candidate of candidates) {
        const probe = spawnSync(candidate, ['--version'], { encoding: 'utf8' })
        if (probe.status === 0) return candidate
    }
    return null
}

const compiler = findCompiler()
if (!compiler) fail('no C++ compiler: set CXX or put clang++/g++/c++ on PATH')

// The ABI the host expects, read from the headers the install was built from.
const header = fs.readFileSync(path.join(HERE, '..', '..', '..', '..', 'src', 'kernel', 'include', 'camel', 'core', 'module', 'dynamic.h'), 'utf8')
const expected = /#define\s+CAMEL_MODULE_ABI_VERSION\s+(\d+)/.exec(header)
if (!expected) fail('CAMEL_MODULE_ABI_VERSION is not defined in src/kernel/include/camel/core/module/dynamic.h')
const hostAbi = Number(expected[1])

const scratch = process.env.CAMEL_TEST_TMPDIR
    ? path.join(process.env.CAMEL_TEST_TMPDIR, 'abi-version')
    : fs.mkdtempSync(path.join(os.tmpdir(), 'camel-abi-'))
fs.mkdirSync(scratch, { recursive: true })

const PROGRAM = 'import { value } from stub\n\nfunc main() sync {\n    println(value)\n}\n'

// A Windows module exports only what it marks, and the loader finds the version by exported name.
const EXPORT = `#ifdef _WIN32
#define CAMEL_TEST_EXPORT __declspec(dllexport)
#else
#define CAMEL_TEST_EXPORT
#endif
`

function sharedObject(name, source) {
    const cpp = path.join(scratch, `${name}.cpp`)
    fs.writeFileSync(cpp, source)
    const out = path.join(scratch, `${name}.cmo`)
    // `-fPIC` is a POSIX option: a link on Windows makes the module position independent
    // without it, and clang++ targeting x86_64-pc-windows-msvc refuses the option outright.
    const pic = process.platform === 'win32' ? [] : ['-fPIC']
    const build = spawnSync(compiler, ['-shared', ...pic, '-o', out, cpp], {
        encoding: 'utf8',
    })
    if (build.status !== 0) {
        fail(`could not build ${name}.cmo`, `${build.stdout}${build.stderr}`)
    }
    return out
}

// 1. A module that answers an older ABI.
sharedObject('stub', `${EXPORT}extern "C" CAMEL_TEST_EXPORT int camel_module_abi_version() { return 3; }\n`)
fs.writeFileSync(path.join(scratch, 'stub.cml'), 'export let value = 3\n')
const stale = path.join(scratch, 'stale.cml')
fs.writeFileSync(stale, PROGRAM)
const staleRun = spawnSync(camel, ['--diag-format', 'short', stale, 'std::nvm'], {
    encoding: 'utf8',
    env: { ...process.env, CAMEL_HOME: camelHome },
})
const staleText = `${staleRun.stdout}${staleRun.stderr}`
const wanted = `ABI version mismatch: .cmo has version 3, host expects ${hostAbi}`
if (!staleText.includes(wanted)) {
    fail(
        `the older module was not refused with the expected sentence (exit ${staleRun.status})`,
        `wanted: ${wanted}\n     got: ${staleText.trim().split('\n').slice(0, 4).join('\n          ')}`,
    )
}
if (staleRun.status === 0) fail('the program ran with a module the host refuses')
console.log(`ok   a module answering 3 is refused: ${wanted}`)

// 2. A module that exports no version at all.
sharedObject('noversion', `${EXPORT}extern "C" CAMEL_TEST_EXPORT int someOtherSymbol() { return 0; }\n`)
fs.writeFileSync(path.join(scratch, 'noversion.cml'), 'export let value = 4\n')
const silent = path.join(scratch, 'silent.cml')
fs.writeFileSync(silent, PROGRAM.replace('stub', 'noversion'))
const silentRun = spawnSync(camel, ['--diag-format', 'short', silent, 'std::nvm'], {
    encoding: 'utf8',
    env: { ...process.env, CAMEL_HOME: camelHome },
})
const silentText = `${silentRun.stdout}${silentRun.stderr}`
if (!silentText.includes('camel_module_abi_version not found in')) {
    fail(
        `a module that exports no version was not named (exit ${silentRun.status})`,
        silentText.trim().split('\n').slice(0, 4).join('\n     '),
    )
}
if (silentRun.status === 0) fail('the program ran with a module that declares no ABI version')
console.log('ok   a module exporting no version is refused: camel_module_abi_version not found in')

console.log(`PASS both refusals read: the host expects ${hostAbi}, a stale module says 3`)