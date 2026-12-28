#!/usr/bin/env node
// Copyright (c) the OpenCML Organization
// SPDX-License-Identifier: MIT

/**
 * Exemplar checker: re-runs every exemplar and checks what it claims.
 *
 * Each exemplar directory holds `program.cml`, a manifest `exemplar.toml`, its
 * expected outputs under `expected/` (graph dumps, program output), and
 * `run.log`, the record of the last recorded run. The manifest lists runs:
 *
 *   [[runs]]
 *   name = "dump"                     # names the run in reports and run.log
 *   args = ["std::agir"]              # after `camel program.cml`
 *   env = ["MODE=static", "ONNX_OUT={tmp}/model.onnx"]   # {tmp}: a fresh directory
 *   exit = 0
 *   stdout = "expected/dump.dot"      # exact (normalized) stdout
 *   output_contains = ["..."]         # substrings of stdout + stderr
 *   diagnostic = "RuntimeDiag::DimensionMismatch"  # the reported diagnostic ...
 *   diagnostic_line = 11              # ... and its source position
 *   diagnostic_column = 25
 *   onnx = "{tmp}/model.onnx"         # a written model to inspect:
 *   onnx_ops = "Gather,Greater,If,Identity"               # top-level operators, in order
 *   onnx_inputs = "w1,b1,input1"
 *   onnx_outputs = "output"
 *
 * Usage:
 *   node test/exemplars/check.mjs [--update] [exemplar ...]   (a directory, or a name under test/exemplars/)
 * --update rewrites the expected stdout files and run.log from the current
 * build (review the diff); without it the exemplars are checked. Exits 1 when
 * a check fails.
 */

import fs from 'fs'
import os from 'os'
import path from 'path'
import url from 'url'
import { spawnSync } from 'child_process'
import { applyNormalizers } from '../../test/tools/normalizers.mjs'

const HERE = path.dirname(url.fileURLToPath(import.meta.url))
// The checker sits two levels below the repository root (`test/exemplars/`), so the root is the
// grandparent of this file: the goldens' `srcfile` is a path relative to it.
const REPO_ROOT = path.dirname(path.dirname(HERE))
const { parseTomlFile } = await import(url.pathToFileURL(path.join(REPO_ROOT, 'test/tools/toml-lite.mjs')).href)
const { readOnnxModel } = await import(
    url.pathToFileURL(path.join(REPO_ROOT, 'test/cases/modules/onnx/onnx_ops.mjs')).href
)

const CAMEL = path.join(REPO_ROOT, 'out', 'latest', 'bin', process.platform === 'win32' ? 'camel.exe' : 'camel')
// The install the runs read: the `CAMEL_HOME` the child gets, resolved to the directory it names.
// A build kept outside the checkout is reached through the `out/latest` symlink, and the compiler
// names the files it reads under the directory its executable resolves to. The resolved directory
// is passed as the install root, as the plan runner does; the goldens keep the checkout's
// `<ROOT>/out/latest/...` spelling, so `<INSTALL>` is folded back to it below.
const INSTALL_ROOT = (() => {
    const home = process.env.CAMEL_HOME || path.join(REPO_ROOT, 'out', 'latest')
    try {
        return fs.realpathSync(home)
    } catch {
        return home
    }
})()

function normalize(text) {
    // The same normalizers the plan runner applies, from the one definition in test/tools, so an
    // exemplar golden cannot pin an id or a path that a plan snapshot would have normalized. The
    // backslash folding is this checker's own: a program may print a path in any separator style.
    //
    // A path inside a quoted DOT attribute arrives with every backslash **escaped** -- the writer
    // must escape it (`src/stdlib/std/gir/dot/graphviz.cpp`, `escape`: `\` -> `\\`, DOT's own rule),
    // so a Windows tree prints `srcfile="D:\\a\\Camel\\out\\latest\\stdlib\\x.cml"`. Folding the
    // doubled pair straight to `//` would leave `D://a//Camel//…`, which is a spelling no root can be
    // recognised in: `normalize_paths` handles the escaped form and the native form, not that one,
    // so `<ROOT>` went unsubstituted and the dump differed from its golden for a reason that is not
    // a defect. Undo the escape first, then fold: one `\` and one `\\` both become one `/`, which is
    // what this folding has always meant.
    const normalized = applyNormalizers(text.replace(/\\\\/g, '\\').replace(/\\/g, '/'), [
        'strip_ansi',
        'normalize_newlines',
        'trim_trailing_space',
        'normalize_paths',
        'normalize_origins',
        // A rich exemplar dump prints a tooltip per node, and the tooltip's `<graph>::node#N` is
        // the allocator's numbering of one graph, not structure: a plan snapshot of the same dump
        // names this normalizer, so this path must not compare more than that one does.
        'normalize_node_ids',
    ], { installRoot: INSTALL_ROOT })
    // The exemplar goldens name an install file the way a checkout-local build prints it,
    // `<ROOT>/out/latest/...`: a kept install reaches the run through that symlink, so the
    // install root's `<INSTALL>` is folded back to the checkout's spelling on both sides.
    return normalized.replaceAll('<INSTALL>', '<ROOT>/out/latest')
}

/** The first diagnostic of a run: {name, line, column}. */
function diagnosticOf(output) {
    const m = output.match(/[.]cml:(\d+):(\d+): \[(?:Error|Warn)[^\]]*\]: [\s\S]*?\(name=([A-Za-z:]+), code=/)
    return m ? { line: Number(m[1]), column: Number(m[2]), name: m[3] } : null
}

function runOne(dir, run, update, log) {
    const failures = []
    const tmp = fs.mkdtempSync(path.join(os.tmpdir(), 'camel-exemplar-'))
    const fill = (text) => String(text).replaceAll('{tmp}', tmp)
    // The diagnostic of a refused example is matched in the one-line text format: asked for on the
    // command line, because the format changes what a run prints and such a setting does not come
    // from the environment (design principles 10.3).
    const env = { ...process.env, CAMEL_HOME: process.env.CAMEL_HOME || path.join(REPO_ROOT, 'out', 'latest') }
    for (const entry of run.env || []) {
        const text = fill(entry)
        const eq = text.indexOf('=')
        env[text.slice(0, eq)] = text.slice(eq + 1)
    }
    const program = path.relative(REPO_ROOT, path.join(dir, 'program.cml')).replace(/\\/g, '/')
    const args = ['--diag-format', 'short', program, ...(run.args || []).map(fill)]
    const proc = spawnSync(CAMEL, args, { cwd: REPO_ROOT, env, encoding: 'utf8', timeout: 120000 })
    const stdout = normalize(proc.stdout || '')
    const output = normalize((proc.stdout || '') + (proc.stderr || ''))
    log.push(`$ ${(run.env || []).map((e) => e.replaceAll('{tmp}', '<tmp>') + ' ').join('')}camel ${args.map((a) => a.replaceAll(tmp, '<tmp>')).join(' ')}`)
    log.push(`exit ${proc.status}`)
    log.push(output.replaceAll(normalize(tmp), '<tmp>').trimEnd(), '')

    if (typeof run.exit === 'number' && proc.status !== run.exit) {
        failures.push(`exit ${proc.status}, expected ${run.exit}`)
    }
    if (run.stdout) {
        const file = path.join(dir, run.stdout)
        if (update) {
            fs.mkdirSync(path.dirname(file), { recursive: true })
            fs.writeFileSync(file, stdout)
        } else if (!fs.existsSync(file)) {
            failures.push(`missing ${run.stdout} (run with --update)`)
        } else {
            const raw = fs.readFileSync(file, 'utf8')
            const expected = normalize(raw)
            if (expected !== stdout) {
                // The first line that differs, so that a run on another platform shows what it printed.
                const want = expected.split('\n'), got = stdout.split('\n')
                let line = 0
                while (line < want.length && want[line] === got[line]) line++
                failures.push(
                    `stdout differs from ${run.stdout} at line ${line + 1}:\n` +
                        `       expected: ${JSON.stringify(want[line] ?? '<end>')}\n` +
                        `       got:      ${JSON.stringify(got[line] ?? '<end>')}`
                )
            }
            // An origin id is a compiler-internal identifier, renumbered whenever another file is
            // parsed first: the comparison above normalizes it, but a golden that still
            // records the number advertises a pin that will break the next time the tree shifts.
            // Re-record with --update; it writes origin=<ORIGIN>, which still asserts a node has
            // one. This is the guard that makes the class of failure visible, not just this file.
            const pinned = raw.match(/\borigin=[0-9]+/g)
            if (pinned) {
                failures.push(
                    `${run.stdout} records ${pinned.length} raw origin id(s) (${pinned[0]}): ` +
                        `an origin id is a compiler-internal identifier that renumbers when any ` +
                        `other file is parsed first, so the golden must not pin it; re-record ` +
                        `with --update, which writes origin=<ORIGIN> (docs/test-plans.md)`
                )
            }
        }
    }
    for (const needle of run.output_contains || []) {
        if (!output.includes(needle)) failures.push(`output lacks '${needle}'`)
    }
    if (run.diagnostic) {
        const d = diagnosticOf(output)
        if (!d || d.name !== run.diagnostic) {
            failures.push(`expected diagnostic ${run.diagnostic}, got ${d ? d.name : 'none'}`)
        } else {
            if (typeof run.diagnostic_line === 'number' && d.line !== run.diagnostic_line) {
                failures.push(`diagnostic line ${d.line}, expected ${run.diagnostic_line}`)
            }
            if (typeof run.diagnostic_column === 'number' && d.column !== run.diagnostic_column) {
                failures.push(`diagnostic column ${d.column}, expected ${run.diagnostic_column}`)
            }
        }
    }
    if (run.onnx) {
        const file = fill(run.onnx)
        if (!fs.existsSync(file)) {
            failures.push(`no model written at ${run.onnx}`)
        } else {
            const model = readOnnxModel(file)
            for (const [key, actual] of [
                ['onnx_ops', model.ops],
                ['onnx_inputs', model.inputs],
                ['onnx_outputs', model.outputs],
            ]) {
                if (run[key] !== undefined && actual.join() !== run[key]) {
                    failures.push(`${key} ${actual.join()}, expected ${run[key]}`)
                }
            }
        }
    }
    fs.rmSync(tmp, { recursive: true, force: true })
    return failures
}

function checkExemplar(dir, update) {
    const manifestPath = path.join(dir, 'exemplar.toml')
    if (!fs.existsSync(manifestPath)) {
        console.log(`FAIL ${path.basename(dir)}: no exemplar.toml; nothing was checked`)
        return false
    }
    const manifest = parseTomlFile(manifestPath)
    const runs = manifest.runs || []
    // A manifest whose `[[runs]]` were removed (or never written) used to print "all checks
    // passed": an exemplar with no run asserts nothing.
    if (runs.length === 0) {
        console.log(`FAIL ${path.basename(dir)}: the manifest lists no [[runs]]; nothing was checked`)
        return false
    }
    const log = [`# ${manifest.title}`, `# recorded by exemplars/check.mjs --update`, '']
    let ok = true
    for (const run of runs) {
        const failures = runOne(dir, run, update, log)
        const label = `${path.basename(dir)}/${run.name}`
        if (failures.length) {
            ok = false
            console.log(`FAIL ${label}`)
            for (const f of failures) console.log(`     ${f}`)
        } else {
            console.log(`ok   ${label}`)
        }
    }
    if (update) fs.writeFileSync(path.join(dir, 'run.log'), log.join('\n') + '\n')
    return ok
}

const argv = process.argv.slice(2)
const update = argv.includes('--update')
const named = argv.filter((a) => a !== '--update')
const dirs = named.length
    ? named.map((d) => (fs.existsSync(path.join(HERE, d)) ? path.join(HERE, d) : path.resolve(d)))
    : fs
          .readdirSync(HERE)
          .map((d) => path.join(HERE, d))
          .filter((d) => fs.existsSync(path.join(d, 'exemplar.toml')))
          .sort()
if (dirs.length === 0) {
    console.log('exemplars: no exemplar.toml found under exemplars/; nothing was checked')
    process.exit(1)
}
let allOk = true
for (const dir of dirs) allOk = checkExemplar(dir, update) && allOk
console.log(allOk ? 'exemplars: all checks passed' : 'exemplars: FAILED')
process.exit(allOk ? 0 : 1)
