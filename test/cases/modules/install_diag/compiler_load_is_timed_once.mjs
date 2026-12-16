#!/usr/bin/env node
/**
 * Installing the compiler is one phase of the run, and it is timed once.
 *
 * `installCompilerIfNeeded()` opens a `compiler_load` scope around the single call to the provider
 * that the host handed over with `camel_install_compiler_provider()`; `camel::boot()` installs the
 * kernel and the standard library and hands over nothing. Nothing else in the tree opens a scope
 * of that name, so the `--time-phases` report is a reading of the install itself:
 *
 *   * exactly one `compiler_load` row -- two would mean the install ran twice, and none would mean
 *     it is not timed (the row is also not opened per read of the service, which is a hot path);
 *   * the row is nested (`depth` above zero): it is a phase of loading a module, not of compiling
 *     one, so it sits under the `import` that asked for the module;
 *   * the row carries no detail: it is one install, not one per module or per file.
 *
 * Red direction: before the scope existed the report had no such row, and a scope placed on the
 * read of the service instead of on the install shows several rows for a run that loads two
 * modules.
 *
 * Usage: node compiler_load_is_timed_once.mjs <camel> (`--camel`, which the plan passes).
 */
import { spawnSync } from 'node:child_process'
import fs from 'node:fs'
import os from 'node:os'
import path from 'node:path'
import url from 'node:url'
import { takeCamel } from '../../../tools/camel-arg.mjs'


function usage(message) {
    process.stderr.write(`compiler_load_is_timed_once.mjs: ${message}\n`)
    process.exit(2)
}
const HERE = path.dirname(url.fileURLToPath(import.meta.url))
const REPO_ROOT = path.resolve(HERE, '..', '..', '..', '..')
const { camel } = takeCamel(process.argv.slice(2), REPO_ROOT, usage)
if (!camel) {
    console.log('FAIL the camel executable was not given')
    process.exit(1)
}

const tmp = fs.mkdtempSync(path.join(os.tmpdir(), 'camel-phases-'))
const report = path.join(tmp, 'phases.json')

const run = spawnSync(camel, [`--time-phases=${report}`, path.join(HERE, 'hello.cml'), 'std::nop'], {
    encoding: 'utf8',
})
if (run.status !== 0) {
    console.log(`FAIL the program did not run: exit ${run.status}\n      output: ${JSON.stringify(`${run.stdout}${run.stderr}`.trim())}`)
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
    console.log(`FAIL the row carries a detail (${JSON.stringify(row.detail)}): one install, not one per subject`)
    process.exit(1)
}
if (!(row.depth > 0)) {
    console.log(`FAIL the row sits at depth ${row.depth}: the install happens while a module is loaded`)
    process.exit(1)
}
console.log(
    `PASS one 'compiler_load' row, nested at depth ${row.depth}, inside the module load (${phases.length} phase(s) in the report)`
)