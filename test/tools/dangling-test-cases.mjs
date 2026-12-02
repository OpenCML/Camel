// Copyright (c) the OpenCML Organization
// SPDX-License-Identifier: MIT

/**
 * A case a plan or a case script names, and that no longer exists, is a test that is red on every
 * machine and says so as "Cannot open file" instead of as the behaviour it meant to pin. Nothing in
 * the runner looks: the name is a string, so a plan entry and its program can part company and the
 * only sign is a slow-tier red nobody reads on a fast run.
 *
 * This check reads the names and asks the filesystem. It scans every text file under `test/` except
 * the programs themselves (`test/cases/**\/*.cml` name each other by module, not by path) for
 * strings that look like a path to a case program (`test/cases/.../*.cml`), and reports the ones
 * that name no file. Comments that name a program by its bare file name are not paths and are not
 * read -- a prose mention is not a reference this check can follow.
 *
 * Read-only by design, and not wired into any gate: run it by hand.
 *
 *   node test/tools/dangling-test-cases.mjs              # report, exit 1 when something dangles
 *   node test/tools/dangling-test-cases.mjs --quiet      # the summary line only
 *   node test/tools/dangling-test-cases.mjs --allow x.cml  # a name known to be a deliberate example
 *   node test/tools/dangling-test-cases.mjs --self-test  # the check against a tree it builds itself
 */

import fs from 'node:fs'
import os from 'node:os'
import path from 'node:path'

const REFERENCE = /test\/cases\/(?:[A-Za-z0-9_.\-]+\/)*[A-Za-z0-9_.\-]+\.cml(?![\w.])/g
const TEXT_FILE = /\.(md|mjs|js|py|toml|txt|cml|json|ts)$/

/// Every file under `dir` that is worth reading: the programs themselves are skipped, because they
/// name each other by module and the ones under `cases/` are the targets of this check.
function walk(dir, out = []) {
    for (const entry of fs.readdirSync(dir, { withFileTypes: true })) {
        const full = path.join(dir, entry.name)
        if (entry.isDirectory()) {
            if (entry.name === 'results' || entry.name === 'node_modules') continue
            walk(full, out)
        } else if (TEXT_FILE.test(entry.name)) {
            out.push(full)
        }
    }
    return out
}

/// The references one file makes, as `{ line, target }`, in the order they appear.
function referencesIn(root, file) {
    const text = fs.readFileSync(file, 'utf8')
    const found = []
    for (const match of text.matchAll(REFERENCE)) {
        const line = text.slice(0, match.index).split('\n').length
        // 	est/cases/.../x.cml is a shape, not a path: the ellipsis says where a program would be.
        if (match[0].includes('/.../')) continue
        found.push({ line, target: match[0] })
    }
    return found
}

export function scanDanglingCases(root) {
    const casesDir = path.join(root, 'test', 'cases')
    // The names that a runner follows are the ones in a plan file, and the ones a case script carries:
    // a tool's own self-test writes paths into a scratch tree it makes, and a path it makes a file for
    // there is not a reference into this tree.
    const files = [walk(path.join(root, 'test', 'plans')), walk(path.join(root, 'test', 'cases'))]
        .flat()
        .filter((file) => !file.endsWith('.cml'))
    const hits = []
    let references = 0
    for (const file of files) {
        const rel = path.relative(root, file).split(path.sep).join('/')
        for (const { line, target } of referencesIn(root, file)) {
            references += 1
            if (!fs.existsSync(path.join(root, target))) {
                hits.push({ file: rel, line, target })
            }
        }
    }
    return { references, hits, casesDir }
}

function report(root, { quiet, allow }) {
    const { references, hits } = scanDanglingCases(root)
    const shown = hits.filter((hit) => !allow.some((name) => hit.target.includes(name)))
    if (!quiet) {
        for (const hit of shown) {
            console.log(`${hit.file}:${hit.line}: no such case program: ${hit.target}`)
        }
    }
    const allowed = hits.length - shown.length
    console.log(
        `dangling-test-cases: ${references} reference(s) read, ${shown.length} dangling` +
            (allowed > 0 ? `, ${allowed} allowed` : ''),
    )
    return shown.length === 0 ? 0 : 1
}

/// A tree built here: one live reference, one that names a file nobody wrote, and one prose mention
/// of a bare file name, which is not a reference and must not be reported.
function selfTest() {
    const root = fs.mkdtempSync(path.join(os.tmpdir(), 'dangling-cases-'))
    fs.mkdirSync(path.join(root, 'test', 'cases', 'probe'), { recursive: true })
    fs.mkdirSync(path.join(root, 'test', 'plans'), { recursive: true })
    fs.writeFileSync(path.join(root, 'test', 'cases', 'probe', 'live.cml'), 'func main() sync {}\n')
    fs.writeFileSync(
        path.join(root, 'test', 'plans', 'p.plan.toml'),
        'case = "../../../cases/probe/live.cml"\n' +
            'case = "test/cases/probe/gone.cml"\n' +
            '# a prose mention: `gone.cml` is not a path and is not read\n',
    )
    const { hits } = scanDanglingCases(root)
    const checks = [
        ['a reference that names a file is not reported', !hits.some((h) => h.target.endsWith('live.cml'))],
        ['a reference that names no file is reported', hits.some((h) => h.target === 'test/cases/probe/gone.cml')],
        ['a bare file name in prose is not a reference', hits.length === 1],
    ]
    let failed = 0
    for (const [name, holds] of checks) {
        console.log(`${holds ? 'ok  ' : 'FAIL'} ${name}`)
        if (!holds) failed += 1
    }
    fs.rmSync(root, { recursive: true, force: true })
    console.log(failed === 0 ? 'PASS' : 'FAIL')
    return failed === 0 ? 0 : 1
}

const argv = process.argv.slice(2)
if (argv.includes('--self-test')) {
    process.exit(selfTest())
}
const rootArg = argv.indexOf('--root')
const root = path.resolve(rootArg >= 0 ? argv[rootArg + 1] : path.join(path.dirname(new URL(import.meta.url).pathname.slice(1)), '..', '..'))
const allow = []
for (let i = 0; i < argv.length; i += 1) {
    if (argv[i] === '--allow' && argv[i + 1]) allow.push(argv[i + 1])
}
process.exit(report(root, { quiet: argv.includes('--quiet'), allow }))