#!/usr/bin/env node
/**
 * A declaration with no Camel body names the implementation that computes it: `native … from
 * 'module:name'` says which operator the declaration means, where `#op('module:name')` wrote the
 * same fact before the declaration (design principles 6.4). The two spellings are not two
 * mechanisms: one program written each way compiles to graphs whose operator -- the node a call
 * reaches -- is printed with the same URI, character for character.
 *
 * The pairs (a `.cml` beside the C++ module's `.cmo`) are made in the test's own scratch directory,
 * because the standard library still writes its declarations the older way. `math:sqrt` is a
 * declaration written with the applicability condition, and twice more with the effect clause beside
 * it: `… => T pure when c from 'uri'` is the whole order, the clause last, before the body. The
 * `hash` pair is the declaration the library migration moves between the two spellings, so what the
 * migration does is compared here rather than only in the library's own diff.
 *
 * Usage: node native_from.mjs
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
const SCRATCH =
    process.env.CAMEL_TEST_TMPDIR || fs.mkdtempSync(path.join(os.tmpdir(), 'camel-native-from-'))
const env = { ...process.env, CAMEL_HOME: HOME }

// The declaration of one operator of the C++ module `math`, in both spellings: the signature is the
// same line -- the applicability condition included -- so the graphs can only differ in where the
// implementation is named. The clause sits after the condition, which is to say after the whole
// signature, and after the effect clause when one is written: `… => T pure when c from 'uri'` is the
// whole order, and a declaration that writes all of it is the one the library migration writes.
const TYPES = `import { is_same } from types\n`
const MATH = `export func sqrt_kernel::<T>(x: T) => T when is_same::<T, f32>()`
const MATH_PURE = `export func sqrt_kernel::<T>(x: T) => T pure when is_same::<T, f32>()`
const MATH_CLAUSE = `export native func sqrt_kernel::<T>(x: T) => T when is_same::<T, f32>() from 'math:sqrt'`
const MATH_CLAUSE_PURE = `export native func sqrt_kernel::<T>(x: T) => T pure when is_same::<T, f32>() from 'math:sqrt'`
// The call is written at the one width the declaration's condition admits (`f32`), so the programs
// reach the same instantiation of the same operator.
const MATH_MAIN = `import { sqrt_kernel } from math

func main() sync {
    let v: f32 = 4.0
    println(sqrt_kernel(v))
}
`
// A declaration of a module of the standard library, in the two spellings the migration moves
// between: `hash.cml` as it was written, and as the clause writes it. The digests are the same
// whatever the spelling is, and so is the operator the call reaches.
const HASH_TAG = `import { encode } from bytes

#op('hash:sha256_bytes')
func sha256_bytes(data: Bytes) => string

export func sha256(text: string) => string {
    return sha256_bytes(encode(text))
}
`
const HASH_NATIVE = `import { encode } from bytes

native func sha256_bytes(data: Bytes) => string from 'hash:sha256_bytes'

export func sha256(text: string) => string {
    return sha256_bytes(encode(text))
}
`
const HASH_MAIN = `import { sha256 } from hash

func main() sync {
    println(sha256('abc'))
}
`

// One program per spelling: the module its `.cml` declares (beside the C++ module's `.cmo`), that
// `.cml`, the program, and the operator the graph is expected to name.
const VARIANTS = {
    tag: { module: 'math', source: TYPES + `#op('math:sqrt')\n` + MATH + '\n', main: MATH_MAIN, operator: 'math:sqrt' },
    native: { module: 'math', source: TYPES + MATH_CLAUSE + '\n', main: MATH_MAIN, operator: 'math:sqrt' },
    tag_pure: { module: 'math', source: TYPES + `#op('math:sqrt')\n` + MATH_PURE + '\n', main: MATH_MAIN, operator: 'math:sqrt' },
    native_pure: { module: 'math', source: TYPES + MATH_CLAUSE_PURE + '\n', main: MATH_MAIN, operator: 'math:sqrt' },
    hash_tag: { module: 'hash', source: HASH_TAG, main: HASH_MAIN, operator: 'hash:sha256_bytes' },
    hash_native: { module: 'hash', source: HASH_NATIVE, main: HASH_MAIN, operator: 'hash:sha256_bytes' },
}

let failed = false
function check(label, ok, detail) {
    console.log(`${ok ? 'ok  ' : 'FAIL'} ${label}${ok ? '' : ': ' + detail}`)
    if (!ok) failed = true
}

/// The lines of the graph that name the operator, one program per spelling.
function graphOf(name) {
    const variant = VARIANTS[name]
    const dir = path.join(SCRATCH, name)
    fs.mkdirSync(dir, { recursive: true })
    fs.copyFileSync(path.join(HOME, 'stdlib', `${variant.module}.cmo`), path.join(dir, `${variant.module}.cmo`))
    fs.writeFileSync(path.join(dir, `${variant.module}.cml`), variant.source)
    fs.writeFileSync(path.join(dir, 'main.cml'), variant.main)
    const proc = spawnSync(CAMEL, [path.join(dir, 'main.cml'), 'std::gir', 'std::nop'], {
        env,
        encoding: 'utf8',
        cwd: dir,
        timeout: 120000,
    })
    const lines = (proc.stdout || '')
        .split('\n')
        .filter((line) => line.includes(variant.operator))
        .map((line) => line.trim())
    return { status: proc.status, stdout: proc.stdout, stderr: proc.stderr, lines }
}

/// A graph line with what legitimately differs between the two runs taken out: each spelling is
/// compiled in a directory of its own, the printer numbers the origins of the file it reads, and the
/// span is where the declaration's text stands in its own file -- and the two spellings are
/// different texts, one line apart. What is compared is the operator the line names: its label, its
/// kind and its value type.
function comparable(line, name) {
    return line
        .replace(/origin=\d+/g, 'origin=<id>')
        .replace(/span="[^"]*"/g, 'span="<at>"')
        .split(path.join(SCRATCH, name))
        .join('<dir>')
}

const graphs = {}
for (const name of Object.keys(VARIANTS)) {
    const graph = graphOf(name)
    graphs[name] = { ...graph, comparableLines: graph.lines.map((line) => comparable(line, name)) }
}

function checkBuilt(name) {
    const graph = graphs[name]
    check(
        `${name}: compiles and builds a graph`,
        graph.status === 0,
        `${graph.status}\n${graph.stderr}`,
    )
}

/// Two spellings of one declaration name the same operator, character for character: the same label,
/// the same kind, the same value type and the same span.
function checkSame(first, second, what) {
    const a = graphs[first].comparableLines
    const b = graphs[second].comparableLines
    check(
        what,
        a.length > 0 && a.length === b.length && a.every((line, i) => line === b[i]),
        `${first}=${JSON.stringify(a)} ${second}=${JSON.stringify(b)}`,
    )
}

for (const name of Object.keys(VARIANTS)) {
    checkBuilt(name)
}
checkSame(
    'tag',
    'native',
    'the clause and the tag name the same operator, with the URI written character for character',
)
checkSame(
    'tag_pure',
    'native_pure',
    'the same holds with the effect clause written: `… => T pure when c from \'uri\'`',
)
checkSame(
    'tag',
    'tag_pure',
    'writing the effect clause changes no graph',
)
checkSame(
    'hash_tag',
    'hash_native',
    'the declaration the migration moved in the library names the same operator it did before',
)
check(
    'the declarations themselves are built as no graph of their own',
    !graphs.tag.stdout.includes('label="sqrt_kernel"') &&
        !graphs.native_pure.stdout.includes('label="sqrt_kernel"') &&
        !graphs.hash_tag.stdout.includes('label="sha256_bytes"') &&
        !graphs.hash_native.stdout.includes('label="sha256_bytes"'),
    'a graph of a declaration was built',
)

console.log(failed ? 'FAIL' : 'PASS')
process.exit(failed ? 1 : 0)