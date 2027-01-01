#!/usr/bin/env node
/**
 * Two `--timeit` iterations compile the same program in two fresh contexts of one process. A
 * `Match` record holds the `Node` and `Graph` types of the context that built it, so the second
 * iteration must build its own record instead of reading the first context's: both runs have to
 * compile and execute, and the report has to carry both samples.
 *
 * Usage: node timeit_match_types.mjs --camel <camel>
 */

import path from 'path'
import url from 'url'
import { spawnSync } from 'child_process'
import { takeCamel } from '../../../tools/camel-arg.mjs'

const HERE = path.dirname(url.fileURLToPath(import.meta.url))
const REPO_ROOT = path.resolve(HERE, '..', '..', '..', '..')

function usage(message) {
    process.stderr.write(`timeit_match_types.mjs: ${message}\n`)
    process.exit(2)
}
const { camel: CAMEL } = takeCamel(process.argv.slice(2), REPO_ROOT, usage)
const env = { ...process.env, CAMEL_HOME: path.dirname(path.dirname(CAMEL)) }
const program = path.join(HERE, 'match_types_across_contexts.cml')

let failed = false
{
    const proc = spawnSync(
        CAMEL,
        ['--diag-format', 'json', '--no-cache', '--timeit', 'std::nvm/2', program],
        { env, encoding: 'utf8' },
    )
    const out = proc.stdout
    let report = null
    try {
        const start = out.indexOf('{')
        report = JSON.parse(out.slice(start))
    } catch (e) {
        report = null
    }
    const samples = report && Array.isArray(report.samples_ms) ? report.samples_ms.length : -1
    const failure = report && report.failure ? String(report.failure) : ''
    const diagnostics = report && Array.isArray(report.diagnostics) ? report.diagnostics : []
    const ok =
        proc.status === 0 && report !== null && samples === 2 && failure === '' && diagnostics.length === 0
    console.log(
        ok
            ? `timeit two contexts: samples=${samples}`
            : `FAIL timeit two contexts: exit ${proc.status}, samples=${samples}, failure=${failure}, diagnostics=${diagnostics.length}: ${proc.stderr || out}`,
    )
    failed ||= !ok
}
console.log(failed ? 'FAIL' : 'PASS')
process.exit(failed ? 1 : 0)
