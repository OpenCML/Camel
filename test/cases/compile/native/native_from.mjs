#!/usr/bin/env node
/**
 * A declaration with no Camel body names the implementation that computes it: `native … from
 * 'module:name'` says which operator the declaration means, where `#op('module:name')` wrote the
 * same fact before the declaration (design principles 6.4). The two spellings are not two
 * mechanisms: one program written each way compiles to graphs whose operator -- the node a call
 * reaches -- is printed with the same URI, character for character.
 *
 * The pair (a `math.cml` beside `math.cmo`) is made in the test's own scratch directory, because
 * the standard library still writes its declarations the older way: `math:sqrt` is the operator the
 * C++ module implements, and either spelling declares it. What the two programs differ in is the
 * clause, and nothing else.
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
// signature.
const HEAD = `import { is_same } from types\n`
const SIGNATURE = `export func sqrt_kernel::<T>(x: T) => T when is_same::<T, f32>()`
const SPELLINGS = {
    tag: `${HEAD}#op('math:sqrt')\n${SIGNATURE}\n`,
    native: `${HEAD}export native func sqrt_kernel::<T>(x: T) => T when is_same::<T, f32>() from 'math:sqrt'\n`,
}
// The call is written at the one width the declaration's condition admits (`f32`), so the two
// programs reach the same instantiation of the same operator.
const MAIN = `import { sqrt_kernel } from math

func main() sync {
    let v: f32 = 4.0
    println(sqrt_kernel(v))
}
`

let failed = false
function check(label, ok, detail) {
    console.log(`${ok ? 'ok  ' : 'FAIL'} ${label}${ok ? '' : ': ' + detail}`)
    if (!ok) failed = true
}

/// The lines of the graph that name the operator, one program per spelling.
function graphOf(spelling) {
    const dir = path.join(SCRATCH, spelling)
    fs.mkdirSync(dir, { recursive: true })
    fs.copyFileSync(path.join(HOME, 'stdlib', 'math.cmo'), path.join(dir, 'math.cmo'))
    fs.writeFileSync(path.join(dir, 'math.cml'), SPELLINGS[spelling])
    fs.writeFileSync(path.join(dir, 'main.cml'), MAIN)
    const proc = spawnSync(CAMEL, [path.join(dir, 'main.cml'), 'std::gir', 'std::nop'], {
        env,
        encoding: 'utf8',
        cwd: dir,
        timeout: 120000,
    })
    const lines = (proc.stdout || '')
        .split('\n')
        .filter((line) => line.includes('math:sqrt'))
        .map((line) => line.trim())
    return { status: proc.status, stdout: proc.stdout, stderr: proc.stderr, lines }
}

/// A graph line with what legitimately differs between the two runs taken out: each spelling is
/// compiled in a directory of its own, and the printer numbers the origins of the file it reads. What
/// is compared is the operator the line names -- its label, its kind, its value type and the span the
/// call covers.
function comparable(line, spelling) {
    return line
        .replace(/origin=\d+/g, 'origin=<id>')
        .split(path.join(SCRATCH, spelling))
        .join('<dir>')
}

const tag = graphOf('tag')
const native = graphOf('native')
const tagLines = tag.lines.map((line) => comparable(line, 'tag'))
const nativeLines = native.lines.map((line) => comparable(line, 'native'))

check('the older spelling compiles and builds a graph', tag.status === 0, `${tag.status}\n${tag.stderr}`)
check(
    'the new spelling compiles and builds a graph',
    native.status === 0,
    `${native.status}\n${native.stderr}`,
)
check(
    'a call reaches an operator of the C++ module, not a graph of the declaration',
    tagLines.length > 0 && nativeLines.length > 0,
    `tag=${JSON.stringify(tagLines)} native=${JSON.stringify(nativeLines)}`,
)
check(
    'both spellings name the same operator, with the URI written character for character',
    tagLines.length === nativeLines.length && tagLines.every((line, i) => line === nativeLines[i]),
    `tag=${JSON.stringify(tagLines)} native=${JSON.stringify(nativeLines)}`,
)
check(
    'the declaration itself is built as no graph of its own',
    !tag.stdout.includes('sqrt_kernel') && !native.stdout.includes('sqrt_kernel'),
    'a graph of the declaration was built',
)

console.log(failed ? 'FAIL' : 'PASS')
process.exit(failed ? 1 : 0)