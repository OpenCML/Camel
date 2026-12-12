#!/usr/bin/env node
/**
 * A tool that only reads a profile installs no compiler, and the report says so.
 *
 * `camel-pr` reads what a run left behind; it never compiles a program written in Camel, so no
 * `compiler_load` row is asked for it. The row is opened by `installCompilerIfNeeded()` and by
 * nothing else, so a report with no such row is the reading that the tool never reached the
 * install entry:
 *
 *   * `camel-pr` writes a phase report when the host asks for one (`CAMEL_TIME_PHASES`), and that
 *     report holds no `compiler_load` row;
 *   * the same assertion over a run of `camel` finds exactly one -- the second half is what makes
 *     the first one a reading: a report that cannot hold the row at all would pass it anyway.
 *
 * The tool's own output is read too: a Release build refuses every mode but `help` and says so,
 * a Debug build answers the `report` mode; either way the process ends and leaves its report.
 *
 * Usage: node camel_pr_loads_no_compiler.mjs <camel> (`--camel`, which the plan passes); `camel-pr` is
 * taken from the same directory, which is where the build collects the tools.
 */
import { spawnSync } from 'node:child_process'
import fs from 'node:fs'
import os from 'node:os'
import path from 'node:path'
import url from 'node:url'
import { takeCamel } from '../../../tools/camel-arg.mjs'


function usage(message) {
    process.stderr.write(`camel_pr_loads_no_compiler.mjs: ${message}\n`)
    process.exit(2)
}
const { camel } = takeCamel(process.argv.slice(2), REPO_ROOT, usage)
if (!camel) {
    console.log('FAIL the camel executable was not given')
    process.exit(1)
}

const HERE = path.dirname(url.fileURLToPath(import.meta.url))
const REPO_ROOT = path.resolve(HERE, '..', '..', '..', '..')
const tmp = fs.mkdtempSync(path.join(os.tmpdir(), 'camel-pr-phases-'))
const camelReport = path.join(tmp, 'camel.json')
const prReport = path.join(tmp, 'camel-pr.json')

const camelPr = path.join(path.dirname(camel), `camel-pr${path.extname(camel)}`)
if (!fs.existsSync(camelPr)) {
    console.log(`FAIL no camel-pr beside ${camel}: looked for ${camelPr}`)
    process.exit(1)
}

const loadRows = (file) => JSON.parse(fs.readFileSync(file, 'utf8')).phases.filter((p) => p.name === 'compiler_load')

// The half that says the assertion is not vacuous: a run of `camel` does ask for the compiler, and
// its report holds the row the other half looks for and does not find.
const camelRun = spawnSync(camel, [`--time-phases=${camelReport}`, path.join(HERE, 'hello.cml'), 'std::nop'], {
    encoding: 'utf8',
})
if (camelRun.status !== 0) {
    console.log(`FAIL the program did not run: exit ${camelRun.status}\n      output: ${JSON.stringify(`${camelRun.stdout}${camelRun.stderr}`.trim())}`)
    process.exit(1)
}
if (!fs.existsSync(camelReport)) {
    console.log(`FAIL no phase report from camel at ${camelReport}`)
    process.exit(1)
}
const camelLoads = loadRows(camelReport)
if (camelLoads.length !== 1) {
    console.log(`FAIL camel's report holds ${camelLoads.length} 'compiler_load' row(s), not one: this case asserts an absence and needs a report that can carry the row`)
    process.exit(1)
}

const prRun = spawnSync(camelPr, ['report'], {
    cwd: tmp,
    encoding: 'utf8',
    env: { ...process.env, CAMEL_TIME_PHASES: prReport },
})
if (prRun.status !== 0 && prRun.status !== 1) {
    console.log(`FAIL camel-pr exited ${prRun.status}, which neither build does\n      output: ${JSON.stringify(`${prRun.stdout}${prRun.stderr}`.trim())}`)
    process.exit(1)
}
if (prRun.status === 1 && !/disabled in Release builds/.test(`${prRun.stdout}${prRun.stderr}`)) {
    console.log(`FAIL camel-pr exited 1 without the Release note: ${JSON.stringify(`${prRun.stdout}${prRun.stderr}`.trim())}`)
    process.exit(1)
}
if (!fs.existsSync(prReport)) {
    console.log(`FAIL no phase report from camel-pr at ${prReport}: the tool recorded nothing, so it says nothing`)
    process.exit(1)
}
const prLoads = loadRows(prReport)
if (prLoads.length !== 0) {
    console.log(`FAIL camel-pr's report holds ${prLoads.length} 'compiler_load' row(s): a tool that reads a profile installed the compiler`)
    process.exit(1)
}
console.log(`PASS one 'compiler_load' row from camel (the assertion is not vacuous) and none from camel-pr`)