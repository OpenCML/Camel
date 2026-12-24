#!/usr/bin/env node
/**
 * A declaration with no Camel body names the implementation that computes it: `from 'module:name'`
 * after the signature says which operator the declaration means, with or without `native` before
 * `func` (design principles 6.4). The two spellings are one declaration: a program written each
 * way compiles to graphs whose operator -- the node a call reaches -- is printed with the same
 * URI, character for character.
 *
 * The pairs (a `.cml` beside the C++ module's `.cmo`) are made in the test's own scratch directory.
 * `math:sqrt` is a declaration written with the applicability condition, and twice more with the
 * effect clause beside it: `… => T pure when c from 'uri'` is the whole order, the clause last,
 * before the body. The `hash` declaration is the one the library writes, read here so its URI is
 * pinned outside the library's own diff.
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

// The declaration of one operator of the C++ module `math`, written plainly and with `native`:
// the signature is the same line -- the applicability condition, the effect clause and the clause
// naming the implementation included -- and the clause sits after the whole signature, which is
// `… => T pure when c from 'uri'`.
const TYPES = `import { is_same } from types\n`
const MATH = `export func sqrt_kernel::<T>(x: T) => T when is_same::<T, f32>() from 'math:sqrt'`
const MATH_NATIVE = `export native func sqrt_kernel::<T>(x: T) => T when is_same::<T, f32>() from 'math:sqrt'`
const MATH_PURE = `export func sqrt_kernel::<T>(x: T) => T pure when is_same::<T, f32>() from 'math:sqrt'`
const MATH_NATIVE_PURE = `export native func sqrt_kernel::<T>(x: T) => T pure when is_same::<T, f32>() from 'math:sqrt'`
// The call is written at the one width the declaration's condition admits (`f32`), so the programs
// reach the same instantiation of the same operator.
const MATH_MAIN = `import { sqrt_kernel } from math

func main() sync {
let v: f32 = 4.0
println(sqrt_kernel(v))
}
`
// A declaration of a module of the standard library, as `hash.cml` writes it: the declaration the
// library migrated to the clause, so the operator it names is read outside the library's own diff.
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
    plain: { module: 'math', source: TYPES + MATH + '\n', main: MATH_MAIN, operator: 'math:sqrt' },
    native: {
        module: 'math',
        source: TYPES + MATH_NATIVE + '\n',
        main: MATH_MAIN,
        operator: 'math:sqrt',
    },
    plain_pure: {
        module: 'math',
        source: TYPES + MATH_PURE + '\n',
        main: MATH_MAIN,
        operator: 'math:sqrt',
    },
    native_pure: {
        module: 'math',
        source: TYPES + MATH_NATIVE_PURE + '\n',
        main: MATH_MAIN,
        operator: 'math:sqrt',
    },
    hash_native: {
        module: 'hash',
        source: HASH_NATIVE,
        main: HASH_MAIN,
        operator: 'hash:sha256_bytes',
    },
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
    fs.copyFileSync(
        path.join(HOME, 'stdlib', `${variant.module}.cmo`),
        path.join(dir, `${variant.module}.cmo`),
    )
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

/// A graph line with what legitimately differs between two runs taken out: each spelling is
/// compiled in a directory of its own, the printer numbers the origins of the file it reads, and the
/// span is where the declaration's text stands in its own file -- and the two spellings are
/// different texts. What is compared is the operator the line names: its label, its kind and its
/// value type.
///
/// A DOT string escapes a Windows directory's backslashes by doubling them; the directory is removed
/// in both its raw and its DOT-escaped spelling. The URI is not touched: it is compared as written.
function comparable(line, name, directory = path.join(SCRATCH, name)) {
    const escaped = directory.replace(/\\/g, '\\\\').replace(/"/g, '\\"')
    return line
        .replace(/origin=\d+/g, 'origin=<id>')
        .replace(/span="[^"]*"/g, 'span="<at>"')
        .split(directory)
        .join('<dir>')
        .split(escaped)
        .join('<dir>')
}

const graphs = {}
for (const name of Object.keys(VARIANTS)) {
    const graph = graphOf(name)
    graphs[name] = { ...graph, comparableLines: graph.lines.map((line) => comparable(line, name)) }
}

// A Windows-shaped line, independent of the host: DOT doubles each backslash of the directory.
{
    const directory = 'C:\\camel\\native-from-scratch\\plain'
    const line = `srcfile="${directory.replace(/\\/g, '\\\\')}\\\\main.cml" label="sqrt_kernel" uri="math:sqrt"`
    const normalized = comparable(line, 'plain', directory)
    check(
        'a DOT-escaped Windows directory is removed and the URI stays as written',
        normalized === 'srcfile="<dir>\\\\main.cml" label="sqrt_kernel" uri="math:sqrt"',
        normalized
    )
    const other = comparable(line.replace('uri="math:sqrt"', 'uri="math:pow"'), 'plain', directory)
    check(
        'a different URI is not normalized away',
        normalized !== other && other.includes('uri="math:pow"'),
        other
    )
}

function checkBuilt(name) {
    const graph = graphs[name]
    check(
        `${name}: compiles and builds a graph`,
        graph.status === 0,
        `${graph.status}\n${graph.stderr}`,
    )
}

/// Two spellings of one declaration name the same operator, character for character: the same
/// label, the same kind, the same value type and the same span.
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
    'plain',
    'native',
    'the declaration with and without `native` names the same operator, with the URI written character for character',
)
checkSame(
    'plain_pure',
    'native_pure',
    'the same holds with the effect clause written: `… => T pure when c from \'uri\'`',
)
checkSame('plain', 'plain_pure', 'writing the effect clause changes no graph')
check(
    'the declarations themselves are built as no graph of their own',
    !graphs.plain.stdout.includes('label="sqrt_kernel"') &&
        !graphs.native_pure.stdout.includes('label="sqrt_kernel"') &&
        !graphs.hash_native.stdout.includes('label="sha256_bytes"'),
    'a graph of a declaration was built',
)

console.log(failed ? 'FAIL' : 'PASS')
process.exit(failed ? 1 : 0)