#!/usr/bin/env node
/**
 * A built-in operator's signature is written once, in the prelude's declaration file:
 * the rule a call resolves to is that declaration, so a change there is read by the
 * type checker, by the static resolution that puts the operator on the graph, and by
 * `inspect --ops`. A copy of the standard library in the test's own scratch directory
 * declares `~` over `int` as returning `i32`; against that copy the promise is refused
 * where an `int` is expected, `~a + 1` resolves to the `i32` addition, and the listing
 * shows the `i32` result. The real library is read beside it and still says `int`.
 *
 * Every invocation passes `--no-cache`: the reading is of the declarations, not of a
 * unit container an earlier run left beside them.
 *
 * Usage: node signature_one_place.mjs
 */

import fs from 'fs'
import os from 'os'
import path from 'path'
import url from 'url'
import { spawnSync } from 'child_process'

const HERE = path.dirname(url.fileURLToPath(import.meta.url))
const REPO_ROOT = path.resolve(HERE, '..', '..', '..', '..')
const HOME = process.env.CAMEL_HOME || path.join(REPO_ROOT, 'out', 'latest')
const CAMEL = path.join(HOME, 'bin', process.platform === 'win32' ? 'camel.exe' : 'camel')
const STD_SOURCE = process.env.CAMEL_STD_LIB || path.join(HOME, 'stdlib')
const SCRATCH =
    process.env.CAMEL_TEST_TMPDIR || fs.mkdtempSync(path.join(os.tmpdir(), 'camel-signature-'))

const DECLARED = "export native func operator ~(x: int) => int pure from 'std:op/inv_l'"
const CHANGED = "export native func operator ~(x: int) => i32 pure from 'std:op/inv_l'"

fs.mkdirSync(SCRATCH, { recursive: true })

let failed = false
const verdict = (label, ok, detail) => {
    console.log(`${ok ? 'ok  ' : 'FAIL'} ${label}${ok ? '' : ': ' + detail}`)
    if (!ok) failed = true
}

const realPrelude = fs.readFileSync(path.join(STD_SOURCE, 'prelude.cml'), 'utf8')
verdict(
    'the real prelude declares `~` over `int` once, as returning `int`',
    realPrelude.split(DECLARED).length - 1 === 1,
    'the real prelude no longer holds its declaration of `~`',
)

const stdlib = path.join(SCRATCH, 'stdlib')
fs.cpSync(STD_SOURCE, stdlib, {
    recursive: true,
    filter: (source) => !source.split(/[\\/]/).includes('__cmc__'),
})
const prelude = path.join(stdlib, 'prelude.cml')
const before = fs.readFileSync(prelude, 'utf8')
verdict(
    'the copied prelude declares `~` over `int` once',
    before.split(DECLARED).length - 1 === 1,
    `${before.split(DECLARED).length - 1} occurrence(s)`,
)
fs.writeFileSync(prelude, before.replace(DECLARED, CHANGED))

const run = (args, extra) =>
    spawnSync(CAMEL, args, {
        encoding: 'utf8',
        cwd: SCRATCH,
        env: { ...process.env, CAMEL_HOME: HOME, ...extra },
        timeout: 60000,
    })

// ---- The type checker: the declared result is the type a call gives back ----

const checker = path.join(SCRATCH, 'checker.cml')
fs.writeFileSync(
    checker,
    'func main() => int sync {\n    let a: int = 5\n    let r: int = ~a\n    return r\n}\n',
)

const realCheck = run(['check', '--no-cache', checker], {})
verdict(
    'an `int` result is accepted where the real prelude declares `~` over `int` as `int`',
    realCheck.status === 0,
    `${realCheck.status}\n${realCheck.stdout}${realCheck.stderr}`,
)

const changedCheck = run(['check', '--no-cache', checker], { CAMEL_STD_LIB: stdlib })
const changedText = `${changedCheck.stdout}${changedCheck.stderr}`
verdict(
    'an `int` result is refused where the changed prelude declares `~` over `int` as `i32`',
    changedCheck.status !== 0,
    `check exited ${changedCheck.status}\n${changedText}`,
)
verdict(
    'the refusal names the changed result type at the call site',
    /checker\.cml/.test(changedText) && /i32/.test(changedText),
    changedText,
)

// ---- Static resolution: the operator the graph records is the one the changed type picks ----

const resolve = path.join(SCRATCH, 'resolve.cml')
fs.writeFileSync(
    resolve,
    'func main() => int sync {\n    let a: int = 5\n    let b = ~a + 1\n    println(b)\n    return 0\n}\n',
)

const opsOf = (extra) => {
    const out = run([resolve, 'std::jgir', 'std::nop', '--no-cache'], extra)
    if (out.status !== 0) {
        verdict('the resolution program builds', false, `${out.status}\n${out.stdout}${out.stderr}`)
        return null
    }
    let doc = null
    try {
        doc = JSON.parse(out.stdout)
    } catch (err) {
        verdict('the resolution program prints a JSON document', false, `${err.message}\n${out.stdout}`)
        return null
    }
    const main = doc.graphs.find((g) => g.name === 'main')
    if (!main) {
        verdict(
            'the resolution program has a `main` graph',
            false,
            doc.graphs.map((g) => g.name).join(', '),
        )
        return null
    }
    return main.nodes.filter((n) => n.kind === 'OPER')
}

const realOps = opsOf({})
if (realOps !== null) {
    const not = realOps.find((n) => n.label === 'std:op/inv_l')
    const add = realOps.find((n) => n.label.startsWith('std:op/add_'))
    verdict(
        'with the real prelude `~a` is an `int` and `~a + 1` resolves to the `int` addition',
        not && not.outputType === 'int' && add && add.label === 'std:op/add_l' && add.outputType === 'int',
        JSON.stringify(realOps.map((n) => [n.label, n.outputType])),
    )
}

const changedOps = opsOf({ CAMEL_STD_LIB: stdlib })
if (changedOps !== null) {
    const not = changedOps.find((n) => n.label === 'std:op/inv_l')
    const add = changedOps.find((n) => n.label.startsWith('std:op/add_'))
    verdict(
        'with the changed prelude `~a` is an `i32` and `~a + 1` resolves to the `i32` addition',
        not && not.outputType === 'i32' && add && add.label === 'std:op/add_i' && add.outputType === 'i32',
        JSON.stringify(changedOps.map((n) => [n.label, n.outputType])),
    )
}

// ---- `inspect --ops`: the listing shows the changed result, and where the signature comes from ----

const plain = path.join(SCRATCH, 'plain.cml')
fs.writeFileSync(plain, 'func main() => int sync {\n    return 0\n}\n')

const listing = (extra) => {
    const out = run(['inspect', '--ops', '--no-cache', plain], extra)
    if (out.status !== 0) {
        verdict(
            'inspect --ops lists the built-in module',
            false,
            `${out.status}\n${out.stdout}${out.stderr}`,
        )
        return null
    }
    return out.stdout
        .split('\n')
        .filter((line) => line.startsWith('OPERATOR '))
        .map((line) => JSON.parse(line.slice(9)))
}

const findOp = (ops, uri) => ops.find((op) => op.uri === uri && op.module === '<builtin>')

const realOpsList = listing({})
if (realOpsList !== null) {
    const inv = findOp(realOpsList, 'std:op/inv_l')
    verdict(
        'inspect --ops shows `std:op/inv_l` as `(x: int) => int` against the real prelude',
        inv && /=>\s*int(\s+pure)?\s*$/.test(inv.signature) && !/i32/.test(inv.signature),
        inv ? inv.signature : 'std:op/inv_l is not listed',
    )
    verdict(
        '`std:op/inv_l` is a declared rule: the prelude declaration is its signature',
        inv && inv.resolver === 'declared',
        inv ? `resolver is ${inv.resolver}` : 'std:op/inv_l is not listed',
    )
    const atos = findOp(realOpsList, 'std:op/atos')
    const extent = findOp(realOpsList, 'std:op/extent_of')
    verdict(
        'the listing names the rules whose signatures the core computes: dynamic and helper',
        atos && atos.resolver === 'dynamic' && extent && extent.resolver === 'helper',
        `std:op/atos is ${atos && atos.resolver}, std:op/extent_of is ${extent && extent.resolver}`,
    )
}

const changedOpsList = listing({ CAMEL_STD_LIB: stdlib })
if (changedOpsList !== null) {
    const inv = findOp(changedOpsList, 'std:op/inv_l')
    verdict(
        'inspect --ops shows `std:op/inv_l` as `(x: int) => i32` against the changed prelude',
        inv && /=>\s*i32(\s+pure)?\s*$/.test(inv.signature),
        inv ? inv.signature : 'std:op/inv_l is not listed',
    )
}

console.log(failed ? 'FAIL' : 'PASS')
process.exit(failed ? 1 : 0)
