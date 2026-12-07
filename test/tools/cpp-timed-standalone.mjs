#!/usr/bin/env node
// Copyright (c) the OpenCML Organization
// SPDX-License-Identifier: MIT

// `time::timed` in the C++ that `std::cpp` writes, read the way a user would read it.
//
// The pass writes a standalone program: it must translate the operator at all (before the rule the
// pass refused the graph with "the operator 'time:timed' on a value of type '(x: int) => int pure'
// has no translation in std::cpp yet"), the emitted C++ must build, and the program it builds must
// print what the back ends print, byte for byte.
//
// The case asserts three things and says each one as a line:
//
//   [fvm]   the reading the C++ has to reproduce: `camel <case> std::fvm`.
//   [cpp]   `camel <case> std::cpp std::nop` exits 0 and its standard output has the call of the
//           span helper in it (`rt::timedAs`).
//   [run]   the emitted source builds with the installation's headers (the command the generated
//           file itself names), and the executable prints exactly what `std::fvm` printed.
//
// `expect=identical` is the verdict: the two texts are the same bytes, so the C++ column measures
// the same work segment the interpreter does and not an approximation of it.
//
// Usage: node test/tools/cpp-timed-standalone.mjs [<case.cml>]

import fs from 'node:fs'
import os from 'node:os'
import path from 'node:path'
import { spawnSync } from '../../scripts/lib/child-process.mjs'
import { fileURLToPath } from 'node:url'

const ROOT = path.resolve(path.dirname(fileURLToPath(import.meta.url)), '..', '..')
const home = process.env.CAMEL_HOME || path.join(ROOT, 'out', 'latest')
const camel = path.join(home, 'bin', process.platform === 'win32' ? 'camel.exe' : 'camel')
const program = process.argv[2]
    ? path.resolve(process.argv[2])
    : path.join(ROOT, 'test', 'cases', 'cpp', 'timed_standalone.cml')

if (!fs.existsSync(camel)) {
    console.log(`cpp-timed-standalone: no camel at ${camel}`)
    process.exit(1)
}

function environment() {
    // `text` (the rich form) is the default, and the format is not read out of the environment
    // (design principles 9.3): a run this tool starts asks for it by leaving the switch off.
    const env = { ...process.env, CAMEL_HOME: home }
    // The runner hands a newer `libstdc++` to its children through this variable rather than
    // through `LD_LIBRARY_PATH`; without it the binary does not start at all (the same join
    // `check-tuple-trace.mjs` makes for the same reason).
    const dirs = (process.env.CAMEL_TEST_EXTRA_LIB_DIRS || '').split(':').filter(Boolean)
    if (dirs.length > 0 && process.platform !== 'win32') {
        env.LD_LIBRARY_PATH = [...dirs, env.LD_LIBRARY_PATH].filter(Boolean).join(':')
    }
    return env
}

function run(binary, args) {
    const proc = spawnSync(binary, args, {
        cwd: ROOT,
        encoding: 'utf8',
        env: environment(),
        timeout: 300000,
    })
    return {
        status: proc.status,
        signal: proc.signal,
        out: `${proc.stdout || ''}`.replace(/\r/g, ''),
        text: `${proc.stdout || ''}${proc.stderr || ''}`.replace(/\r/g, ''),
    }
}

const said = []
const failures = []

// 1. What the back ends print: the reading the C++ has to reproduce.
const vm = run(camel, [program, 'std::fvm'])
said.push(`[fvm] exit ${vm.status} stdout=${JSON.stringify(vm.out)}`)
if (vm.status !== 0) {
    failures.push(`std::fvm exited ${vm.status}: ${vm.text.trim()}`)
} else if (!/^49true/.test(vm.out)) {
    failures.push(`the back ends print ${JSON.stringify(vm.out)}, which is not the value 49: the case changed`)
}

// 2. The translation: it must exist, and it must be the C++ of the call.
const translated = run(camel, [program, 'std::cpp', 'std::nop'])
said.push(
    `[cpp] exit ${translated.status} source=${translated.out.length} bytes ` +
        `timedAs=${translated.out.includes('rt::timedAs<')}`,
)
if (translated.status !== 0) {
    failures.push(`std::cpp refused the graph: ${translated.text.trim()}`)
} else if (!translated.out.includes('rt::timedAs<')) {
    failures.push('the emitted C++ has no `rt::timedAs` call: the operator was translated as something else')
}

// 3. The program the C++ builds, read against step 1.
if (failures.length === 0) {
    const dir = fs.mkdtempSync(path.join(os.tmpdir(), 'camel-cpp-timed-'))
    const source = path.join(dir, 'timed_standalone.cpp')
    const binary = path.join(dir, process.platform === 'win32' ? 'timed_standalone.exe' : 'timed_standalone')
    fs.writeFileSync(source, translated.out)
    // The command the generated file names in its own header: a C++20 compiler, the installation's
    // headers, and `-ffp-contract=off` so that the arithmetic rounds as the interpreter's does.
    const compiler = process.env.CXX || (process.platform === 'win32' ? 'clang++' : 'c++')
    const built = run(compiler, [
        '-std=c++20',
        '-O2',
        '-ffp-contract=off',
        `-I${path.join(home, 'include')}`,
        source,
        '-o',
        binary,
    ])
    said.push(`[build] ${compiler} exit ${built.status}`)
    if (built.status !== 0) {
        failures.push(`the emitted C++ did not build: ${built.text.trim().split('\n').slice(0, 12).join(' | ')}`)
    } else {
        const ran = run(binary, [])
        said.push(`[run] exit ${ran.status} stdout=${JSON.stringify(ran.out)}`)
        if (ran.status !== 0) {
            failures.push(`the program built from the C++ exited ${ran.status}: ${ran.text.trim()}`)
        } else if (ran.out !== vm.out) {
            failures.push(`the C++ prints ${JSON.stringify(ran.out)}, the back ends print ${JSON.stringify(vm.out)}`)
        } else {
            said.push('expect=identical')
        }
    }
    fs.rmSync(dir, { recursive: true, force: true })
}

for (const line of said) {
    console.log(line)
}
if (failures.length > 0) {
    for (const failure of failures) {
        console.log(`FAIL ${failure}`)
    }
    process.exit(1)
}