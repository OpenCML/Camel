#!/usr/bin/env node
// Copyright (c) the OpenCML Organization
// SPDX-License-Identifier: MIT

/**
 * W9, the cells that were missing: how many operators each module exports **at run time**.
 *
 * The declaration face of a module is counted from its `.cml` file (`#op('…')` and `export func`).
 * That is not the same number as the operators a program can see when it imports the module: the
 * record also holds the operators a module's C++ table declares, one row per type it is specialised
 * for, and the declaration face counts the declaration once. `camel inspect --ops <program>` prints
 * that record -- one `OPERATOR {…}` line per operator of every module the program imports -- so the
 * run-time number is the number of lines whose `"module"` is the module, and both numbers are
 * reported side by side here.
 *
 * Why a program per module: `inspect --ops` reads the modules of the program it is given, and
 * `import <module>` alone (with no name taken from it) is accepted and imports the module whole.
 *
 * Run:  node benchmarks/cc/paper-data/w9-module-operators.mjs [--bin <camel>]
 * Out:  benchmarks/cc/paper-data/w9-module-operators.csv   (one row per module)
 *
 * Nothing here is timed: the two columns are counts.
 *
 * Retaken at `9033673061`: the numbers moved and the CSV above is the new record. 27 modules sum to
 * **455** run-time operators (was 454), `graph` declares **70** operators in **408** rows (was
 * 69 / 407), and `rewrite` totals **426** (was 425). One operator was added to the graph module's
 * declaration face and one row to rewrite's record between the two bases; nothing else moved. The
 * interesting cells of the page therefore read, at that tip: json 37 against 3 declared, tensor 110
 * against 0, **graph 70 against 10**, rewrite 18 against 13.
 */

import { execFileSync } from 'node:child_process'
import fs from 'node:fs'
import os from 'node:os'
import path from 'node:path'
import { fileURLToPath } from 'node:url'

const here = path.dirname(fileURLToPath(import.meta.url))
const root = path.resolve(here, '..', '..', '..')

const argv = process.argv.slice(2)
const binArg = argv.indexOf('--bin')
const defaultBin = path.join(root, 'out', 'latest', 'bin', process.platform === 'win32' ? 'camel.exe' : 'camel')
const bin =
    binArg >= 0 ?
        path.resolve(argv[binArg + 1]) :
        (process.env.CAMEL_BIN ?? defaultBin)
if (!fs.existsSync(bin)) {
    // Every module would read 0 operators with status "spawn-failed"; that table would look like a
    // module registry that lost its contents. Refuse instead of writing it.
    console.error(`no camel binary at ${bin}: pass --bin <camel> or set CAMEL_BIN`)
    process.exit(2)
}

// The whole module list is written in one place (CMakeLists.txt, CAMEL_ALL_MODULES) so that a module
// added there is added here by the same act. `verify` is in that list but has no `.cml`: it is the
// C++ source directory behind `rewrite`, not a language module -- the cell is "not applicable", not
// "not obtained" (decision D-1130-338 (3)).
const MODULES = (
    'io process math time random this fs hash re str env json para test_support ' +
    'sim tensor tiles nn transforms autodiff laws ckpt bytes graph state verify rewrite onnx'
).split(/\s+/)

const tmp = fs.mkdtempSync(path.join(os.tmpdir(), 'w9-'))

/** Count, on the declaration face, the `#op('…')` entries and the `export func` entries of a module. */
function declarationFace(module) {
    const file = path.join(root, 'src', 'stdlib', `${module}.cml`)
    if (!fs.existsSync(file)) return { file: null, ope: 0, funcs: 0 }
    const text = fs.readFileSync(file, 'utf8')
    const ope = (text.match(/^\s*#op\('/gm) ?? []).length
    const funcs = (text.match(/^\s*export\s+func\s/gm) ?? []).length
    return { file: path.relative(root, file), ope, funcs }
}

function runTime(module) {
    // Not `<module>.cml`: a module is found by its name, and a program named the way the module is
    // resolved to itself, which imports nothing.
    const program = path.join(tmp, `w9_${module}.cml`)
    fs.writeFileSync(program, `import ${module}\n\nfunc main() {\n    println(1)\n}\n`)
    let out = ''
    let status = 0
    let stderr = ''
    try {
        out = execFileSync(bin, ['inspect', '--ops', program], {
            encoding: 'utf8',
            stdio: ['ignore', 'pipe', 'pipe'],
            maxBuffer: 256 * 1024 * 1024,
        })
    } catch (error) {
        status = error.status ?? 'spawn-failed'
        out = error.stdout ?? ''
        // A run that never started has no stderr; without its code the note would read the same as a
        // module that ran and listed nothing.
        const detail = (error.stderr ?? '') || (error.code ? `${error.code} ${String(error.message).split('\n')[0]}` : '')
        stderr = String(detail).split('\n')[0].replaceAll(',', ';')
    }
    const rows = out.split('\n').filter((line) => line.startsWith('OPERATOR '))
    const ofModule = (name) =>
        rows.filter((line) => line.includes(`"module":"${name}"`)).length
    return {
        status,
        stderr,
        rows: rows.length,
        own: ofModule(module),
        builtin: ofModule('<builtin>'),
    }
}

const NOT_A_MODULE = 'no top-level .cml: a C++ source directory, not a language module (D-1130-338 (3))'

const lines = ['module,run_time_operators,builtin_operators,total_rows,declared_op,declared_func,declared_file,status,note']
const summary = []
for (const module of MODULES) {
    const face = declarationFace(module)
    if (face.file === null) {
        // `verify` is in CAMEL_ALL_MODULES but resolves to a C++ source directory: there is no
        // module to import and no run-time operator count to take. The cell is "not applicable".
        lines.push([module, 'n/a', 'n/a', 'n/a', 0, 0, '', 'n/a', NOT_A_MODULE].join(','))
        summary.push({ module, own: 0, total: 0, ope: 0, funcs: 0, status: 'n/a', note: NOT_A_MODULE })
        continue
    }
    const rt = runTime(module)
    const note = rt.stderr !== '' ? rt.stderr.replaceAll(',', ';') : ''
    lines.push([module, rt.own, rt.builtin, rt.rows, face.ope, face.funcs, face.file, rt.status, note].join(','))
    summary.push({ module, own: rt.own, total: rt.rows, ope: face.ope, funcs: face.funcs, status: rt.status, note })
}

const outFile = path.join(here, 'w9-module-operators.csv')
fs.writeFileSync(outFile, lines.join('\n') + '\n')
fs.rmSync(tmp, { recursive: true, force: true })

const pad = (value, width) => String(value).padEnd(width)
console.log(`${pad('module', 14)}${pad('run-time', 9)}${pad('rows', 6)}${pad('#op', 5)}${pad('export func', 12)}status`)
for (const row of summary) {
    console.log(
        `${pad(row.module, 14)}${pad(row.own, 9)}${pad(row.total, 6)}${pad(row.ope, 5)}${pad(row.funcs, 12)}${row.status}${
            row.note ? '  ' + row.note : ''
        }`,
    )
}
const applicable = summary.filter((row) => row.status !== 'n/a')
console.log(
    `\n${applicable.length} module(s) with a declaration file; run-time operators summed: ${applicable.reduce(
        (sum, row) => sum + Number(row.own || 0),
        0,
    )}`,
)
console.log(`csv: ${path.relative(root, outFile)}`)