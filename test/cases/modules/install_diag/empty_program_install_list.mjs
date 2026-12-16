#!/usr/bin/env node
/**
 * An empty program is the smallest run there is, and its report lists the loads it made.
 *
 * The host's start-up installs the kernel and the standard library (`camel::boot()`); the compiler
 * is installed the first time a module written in Camel is loaded, so that install is the report's
 * single `compiler_load` row. The report's load sets are the ones the program's own load leaves:
 *
 *   import          no C++ module is loaded while the program loads: the prelude and the `types`
 *                   module it imports are `.cml` declarations compiled into the program (their work
 *                   is the `parse`, `gct` and `declare` rows), not C++ modules loaded by
 *                   `Context::importModule`;
 *   cmo_load        no `.cmo` is loaded from the install root for this program;
 *   library         no module is compiled as a library: the entry is compiled as a program;
 *   builtin_module  the built-in module the empty name stands for (`""`, the globals module): the
 *                   context is made with it, and the kernel's built-in entry registers it, so it is
 *                   one of the three the host installed and not a fourth.
 *
 * The sets and the install row's depth are pinned below, not just printed: a new module loaded for
 * the empty program, or a `.cmo` load, changes one and fails this case. The compiler's row is
 * checked separately, because it is the one the host's first use of a module written in Camel
 * opens.
 *
 * Usage: node empty_program_install_list.mjs <camel> (`--camel`, which the plan passes).
 */
import { spawnSync } from 'node:child_process'
import fs from 'node:fs'
import os from 'node:os'
import path from 'node:path'
import url from 'node:url'
import { takeCamel } from '../../../tools/camel-arg.mjs'

function usage(message) {
    process.stderr.write(`empty_program_install_list.mjs: ${message}\n`)
    process.exit(2)
}
const HERE = path.dirname(url.fileURLToPath(import.meta.url))
const REPO_ROOT = path.resolve(HERE, '..', '..', '..', '..')
const { camel } = takeCamel(process.argv.slice(2), REPO_ROOT, usage)
if (!camel) {
    console.log('FAIL the camel executable was not given')
    process.exit(1)
}

const tmp = fs.mkdtempSync(path.join(os.tmpdir(), 'camel-empty-loads-'))
const report = path.join(tmp, 'phases.json')

const run = spawnSync(camel, [`--time-phases=${report}`, path.join(HERE, 'empty.cml')], {
    encoding: 'utf8',
})
if (run.status !== 0) {
    console.log(
        `FAIL the program did not run: exit ${run.status}\n      output: ${JSON.stringify(`${run.stdout}${run.stderr}`.trim())}`
    )
    process.exit(1)
}
if (!fs.existsSync(report)) {
    console.log(`FAIL no phase report at ${report}`)
    process.exit(1)
}

const phases = JSON.parse(fs.readFileSync(report, 'utf8')).phases
const loads = phases.filter((p) => p.name === 'compiler_load')
if (loads.length !== 1) {
    console.log(
        `FAIL the report holds ${loads.length} 'compiler_load' row(s), not one: ${JSON.stringify(
            loads.map((p) => ({ detail: p.detail, depth: p.depth }))
        )}`
    )
    process.exit(1)
}
const [row] = loads
if (row.detail !== '') {
    console.log(
        `FAIL the 'compiler_load' row carries a detail (${JSON.stringify(row.detail)}): one install, not one per subject`
    )
    process.exit(1)
}
// The entry module is built while the host's start-up and context scopes are open: the install is
// a step of building that first module, not of the start-up installs themselves.
if (row.depth !== 2) {
    console.log(
        `FAIL the 'compiler_load' row is nested at depth ${row.depth}, not 2: the install is the entry module's construction inside the start-up and context scopes`
    )
    process.exit(1)
}

const expected = {
    import: [],
    cmo_load: [],
    library: [],
    builtin_module: [''],
}
const sets = {}
for (const name of Object.keys(expected)) {
    sets[name] = [...new Set(phases.filter((p) => p.name === name).map((p) => p.detail))].sort()
    if (JSON.stringify(sets[name]) !== JSON.stringify(expected[name])) {
        console.log(
            `FAIL the report's '${name}' loads are ${JSON.stringify(sets[name])}, not ${JSON.stringify(expected[name])}: the empty program's load set is pinned here`
        )
        process.exit(1)
    }
}
console.log(`observed loads: ${JSON.stringify(sets)}`)
console.log(
    `PASS an empty program: one 'compiler_load' row, nested at depth ${row.depth}, and the loads ${JSON.stringify(sets)}`
)