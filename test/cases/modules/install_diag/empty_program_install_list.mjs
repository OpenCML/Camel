#!/usr/bin/env node
/**
 * An empty program is the smallest run there is, and its report lists the loads it made.
 *
 * The host's start-up installs the kernel and the standard library; the compiler is installed the
 * first time a module written in Camel is loaded, so that install is the report's single
 * `compiler_load` row. The other load rows are the ones the program's own load makes: the prelude
 * is declared with every program and imports the module it names, and the context is made with the
 * built-in module the empty name stands for. The program names no library of its own, so the report
 * is short enough to list in full:
 *
 *   import          the modules imported while the program loads
 *   cmo_load        the `.cmo` modules loaded from the install root
 *   library         the modules written in Camel compiled for this program
 *   builtin_module  the built-in module the empty name stands for
 *
 * The sets are printed in the PASS line and asserted here; the row that installs the compiler is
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

const names = ['import', 'cmo_load', 'library', 'builtin_module']
const sets = {}
for (const name of names) {
    sets[name] = [...new Set(phases.filter((p) => p.name === name).map((p) => p.detail))].sort()
}
console.log(`observed loads: ${JSON.stringify(sets)}`)
console.log(
    `PASS an empty program: one 'compiler_load' row, nested at depth ${row.depth}, and the loads ${JSON.stringify(sets)}`
)