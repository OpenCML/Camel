// Copyright (c) the OpenCML Organization
// SPDX-License-Identifier: MIT

// H4 = N3 driver: one function, read two ways, compared with three different rulers.
//
//   (a) the word on the command line   `camel subject.cml std::opt std::gir`  (and `std::jgir canonical=true`)
//   (b) the same implementation inside a program, scoped to one function
//       `f->std::opt` then `->std::gir` / `->std::jgir<canonical: true>`
//       (the shape `test/cases/compile/pass_call/jgir_canonical_from_a_call.cml` proves:
//        a pass's name in a program and on a command line are one entry, design principles 10.1)
//
// The three rulers, and why three (the comparison is not one ruler on purpose):
//   isomorphism  GIR DOT of both readings -> test/tools/gir-dot.mjs#compareGirDotIsomorphic
//                (that comparator takes DOT text, parseDot, node signature `type|shape|style|in:N|out:M`;
//                 it cannot read a jgir document, so the document is never handed to it)
//   consistency  `std::jgir canonical=true` of both readings -> byte-for-byte equality of the
//                canonical document (jgir is already the canonical form: nothing is relaxed,
//                re-sorted or renamed here)
//   execution    both binaries run the same program on the same input -> stdout compared byte for byte
//
// Usage (from wherever the tree's binary is; the 88 host runs this, not the workstation):
//   node test/tools/h4-n3-driver.mjs --bin <tree>/out/latest/bin/camel.exe \
//        [--binB <another tree>/out/latest/bin/camel.exe] [--function cost] [--keep]
//
// Output: one parseable line `H4_N3 {json}` and a non-zero exit when any ruler says no.

import { execFileSync } from '../../scripts/lib/child-process.mjs'
import { mkdtempSync, writeFileSync, readFileSync, rmSync } from 'node:fs'
import { tmpdir } from 'node:os'
import { join, dirname, resolve } from 'node:path'
import { fileURLToPath } from 'node:url'

const here = dirname(fileURLToPath(import.meta.url))
const { compareGirDotIsomorphic } = await import(new URL('./gir-dot.mjs', import.meta.url).href)

function arg(name, fallback = undefined) {
    const i = process.argv.indexOf(`--${name}`)
    return i >= 0 && i + 1 < process.argv.length ? process.argv[i + 1] : fallback
}
const binA = arg('bin')
const binB = arg('binB', binA)
const fn = arg('function', 'cost')
const keep = process.argv.includes('--keep')
if (!binA) {
    console.error('usage: node test/tools/h4-n3-driver.mjs --bin <camel.exe> [--binB <camel.exe>] [--function name] [--keep]')
    process.exit(2)
}

// The subject: one function whose body has something for `std::opt` to do (a folded add, a common
// subexpression), and a `main` that prints the same value on both binaries so execution is comparable.
const subject = (name) => `// The function under comparison, and a main that only prints its value.
func ${name}(a: int, b: int) => int {
    let k = a * 2 + 0
    let m = b * 2 + 0
    return (k + m) * 2
}

func main() sync {
    println("value=", ${name}(3, 4))
}
`

// The same function read inside a program: the call's `with` word is the command line's word, so
// `std::opt` and `std::jgir<canonical: true>` here are the very implementations (a) ran.
const inProgram = (name, exporter) => `// The same function, the same pass implementations, called from a program.
func ${name}(a: int, b: int) => int {
    let k = a * 2 + 0
    let m = b * 2 + 0
    return (k + m) * 2
}

func main() sync {
    let f = ${name}
    let g = match f->std::opt {
        case error e => -1
        case h => h
    }
    let d = match g->${exporter} {
        case error e => -1
        case h => h
    }
    d
}
`

function run(bin, args, cwd) {
    const env = { ...process.env, CAMEL_HOME: resolve(dirname(bin), '..') }
    const stdout = execFileSync(bin, args, { cwd, env, encoding: 'utf8', stdio: ['ignore', 'pipe', 'pipe'] })
    return stdout.replace(/\r\n/g, '\n')
}

// A per-function DOT: the whole-program dump draws each function as a `subgraph cluster_*` whose
// label is the function's name (the E3 per-function readings of the dump split it the same way).
function functionDot(whole, name) {
    const blocks = whole.split(/\n(?=\s*subgraph cluster_)/)
    const wanted = blocks.filter((block) => new RegExp(`label\\s*=\\s*"?[^"\\n]*\\b${name}\\b`).test(block))
    return wanted.length === 1 ? wanted[0] : null
}

// The jgir document of one graph: its canonical shape is an object per graph, so the graph whose
// name is the function's is taken out and compared as it stands.
function graphOf(document, name) {
    let parsed
    try {
        parsed = JSON.parse(document)
    } catch {
        return null
    }
    const graphs = parsed.graphs || []
    const hit = graphs.filter((g) => typeof g.name === 'string' && g.name.includes(name))
    return hit.length === 1 ? hit[0] : null
}

const dir = mkdtempSync(join(tmpdir(), 'h4-n3-'))
const result = { function: fn, iso: null, sameDocument: null, sameOutput: null, detail: [] }
try {
    writeFileSync(join(dir, 'subject.cml'), subject(fn))
    writeFileSync(join(dir, 'in_gir.cml'), inProgram(fn, 'std::gir'))
    writeFileSync(join(dir, 'in_jgir.cml'), inProgram(fn, 'std::jgir<canonical: true>'))

    // (a) the command line word
    const dotA = run(binA, ['subject.cml', 'std::opt', 'std::gir'], dir)
    const jgirA = run(binA, ['subject.cml', 'std::opt', 'std::jgir', 'canonical=true'], dir)
    // (b) the same implementations inside a program
    const dotB = run(binA, ['in_gir.cml', 'std::nvm'], dir)
    const jgirB = run(binA, ['in_jgir.cml', 'std::nvm'], dir)

    const dotAFn = functionDot(dotA, fn)
    const dotBFn = functionDot(dotB, fn)
    if (dotAFn === null || dotBFn === null) {
        result.detail.push(
            `the per-function DOT was not found (a=${dotAFn === null ? 'missing' : 'ok'}, b=${dotBFn === null ? 'missing' : 'ok'})`,
        )
    } else {
        const verdict = compareGirDotIsomorphic(dotAFn, dotBFn)
        result.iso = verdict.ok === true
        if (!result.iso) result.detail.push(`iso: ${verdict.message}`)
    }

    const gA = graphOf(jgirA, fn)
    const gB = graphOf(jgirB, fn)
    if (gA === null || gB === null) {
        result.detail.push(
            `the function's graph was not found in the canonical document (a=${gA === null ? 'missing' : 'ok'}, b=${gB === null ? 'missing' : 'ok'})`,
        )
    } else {
        const textA = JSON.stringify(gA)
        const textB = JSON.stringify(gB)
        result.sameDocument = textA === textB
        if (!result.sameDocument) {
            const firstDiff = [...textA].findIndex((ch, i) => ch !== textB[i])
            result.detail.push(`canonical document differs at character ${firstDiff}`)
        }
    }

    // Execution: both binaries, the same program, the same input.
    const outA = run(binA, ['subject.cml', 'std::fvm'], dir)
    const outB = run(binB, ['subject.cml', 'std::fvm'], dir)
    result.sameOutput = outA === outB
    if (!result.sameOutput) result.detail.push(`stdout differs: a=${JSON.stringify(outA)} b=${JSON.stringify(outB)}`)

    result.binA = binA
    result.binB = binB
    result.checked = ['iso(compareGirDotIsomorphic)', 'same(canonical jgir bytes)', 'same(stdout)']
    if (keep) result.keptAt = dir
} catch (error) {
    result.detail.push(`error: ${error && error.message ? error.message : String(error)}`)
} finally {
    if (!keep) rmSync(dir, { recursive: true, force: true })
}

const ok = result.iso === true && result.sameDocument === true && result.sameOutput === true
console.log(`H4_N3 ${JSON.stringify({ ...result, verdict: ok ? 'isomorphic' : 'not-isomorphic' })}`)
process.exit(ok ? 0 : 1)