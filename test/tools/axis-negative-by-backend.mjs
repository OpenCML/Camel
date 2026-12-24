#!/usr/bin/env node
// Copyright (c) the OpenCML Organization
// SPDX-License-Identifier: MIT

// What each back end does with an axis written as a position, and with one written `-1`.
//
// An axis is a position counted from 0 (design principles 5.4), and a negative one is not a
// position: the interpreter's kernel refuses it (`tensor:sum_axis`, reduce.cpp#reduceAxis) and
// names the axis in the fault, and the C++ the `std::cpp` pass writes refuses it in the same words.
// The axes a value has are still written the ordinary way of course (`0`, `1`, and the last one as
// `2` on a rank-three value), and those programs answer a value, which is the text that must not
// change.
//
// The reading is one line per case and back end, printed rather than judged: exit status, standard
// output, the line that names the axis, and the last lines of the report. `std::cpp` is read by
// building the source it writes and running the program it builds, so the line says what that
// program does and not only what the pass wrote.
//
// Usage: node test/tools/axis-negative-by-backend.mjs [<case.cml>...]

import fs from 'node:fs'
import os from 'node:os'
import path from 'node:path'
import { spawnSync } from '../../scripts/lib/child-process.mjs'
import { fileURLToPath } from 'node:url'

const ROOT = path.resolve(path.dirname(fileURLToPath(import.meta.url)), '..', '..')
const home = process.env.CAMEL_HOME || path.join(ROOT, 'out', 'latest')
const camel = path.join(home, 'bin', process.platform === 'win32' ? 'camel.exe' : 'camel')
const caseDir = path.join(ROOT, 'test', 'cases', 'modules', 'tensor', 'axis_negative')
const cases = process.argv.length > 2
    ? process.argv.slice(2).map((arg) => path.resolve(arg))
    : [
          'negative_sum_axis.cml',
          'negative_max_axis.cml',
          'negative_sum_axis_rank_one.cml',
          'negative_dim.cml',
          'tensor_dim_negative.cml',
          'dim_positions.cml',
          'nonnegative_axes.cml',
          'nonnegative_sum.cml',
          'outside_rank_axis.cml',
      ].map((name) => path.join(caseDir, name))

if (!fs.existsSync(camel)) {
    console.log(`axis-negative-by-backend: no camel at ${camel}`)
    process.exit(1)
}

function environment() {
    const env = { ...process.env, CAMEL_HOME: home }
    // The runner hands a newer `libstdc++` to its children through this variable rather than
    // through `LD_LIBRARY_PATH`; without it a built binary does not start at all.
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

/// The last few non-empty lines, so a long report stays one line here.
function tail(text, lines = 2) {
    const kept = text.trim().split('\n').filter((line) => line.trim() !== '')
    return kept.slice(-lines).join(' / ')
}

/// The line that carries the fault, which is what a refusal is read for; the first line when the
/// run printed no fault.
function errorLine(text) {
    const lines = text.split('\n').map((line) => line.trim()).filter((line) => line !== '')
    return lines.find((line) => /Invalid argument|axis/i.test(line)) ?? lines[0] ?? ''
}

for (const program of cases) {
    const label = path.basename(program)
    for (const pass of ['std::nvm', 'std::fvm', 'std::jit', 'std::prl']) {
        const r = run(camel, [program, pass])
        console.log(
            `[${label}] [${pass}] exit=${r.status} stdout=${JSON.stringify(r.out)} ` +
                `error=${JSON.stringify(errorLine(r.text))}`,
        )
    }
    const translated = run(camel, [program, 'std::cpp', 'std::nop'])
    console.log(
        `[${label}] [std::cpp] exit=${translated.status} source=${translated.out.length} bytes ` +
            `error=${JSON.stringify(errorLine(translated.text))}`,
    )
    if (translated.status !== 0) {
        continue
    }
    const dir = fs.mkdtempSync(path.join(os.tmpdir(), 'camel-axis-negative-'))
    const source = path.join(dir, 'program.cpp')
    const binary = path.join(dir, process.platform === 'win32' ? 'program.exe' : 'program')
    fs.writeFileSync(source, translated.out)
    // The command the generated file names in its own header: a C++20 compiler, the installation's
    // headers, and `-ffp-contract=off` so that the arithmetic rounds as the interpreter's does.
    // The compile is at -O0: the entry reads the program's printed values, and optimization only
    // made the five builds slower.
    const compiler = process.env.CXX || (process.platform === 'win32' ? 'clang++' : 'c++')
    const built = run(compiler, [
        '-std=c++20',
        '-O0',
        '-ffp-contract=off',
        `-I${path.join(home, 'include')}`,
        source,
        '-o',
        binary,
    ])
    console.log(`[${label}] [build] ${compiler} exit=${built.status} last=${JSON.stringify(tail(built.text, 2))}`)
    if (built.status === 0) {
        const ran = run(binary, [])
        console.log(
            `[${label}] [cpp-run] exit=${ran.status} stdout=${JSON.stringify(ran.out)} ` +
                `error=${JSON.stringify(errorLine(ran.text))} last=${JSON.stringify(tail(ran.text))}`,
        )
    }
    fs.rmSync(dir, { recursive: true, force: true })
}