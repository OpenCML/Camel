#!/usr/bin/env node
/**
 * The signature of `#impl` compares types by identity (design principles 10.4), and a stream type
 * is one of the types that identity compares: a kernel declared `(a: int, b: int) => int` and a
 * function written `(a: int, b: int..) => int` are different functions, so the tag is refused with
 * SemanticDiag::ImplSignatureMismatch, printing the stream in the signature it names. That is the
 * one fact this case pins and no other case does: `impl.signature` refuses the same tag over types
 * that differ by a plain type, and nothing there would notice if a stream were compared as its
 * element type.
 *
 * Why the fixture has to be a scratch declaration module: the kernel a `#impl` tag names must be a
 * body-less declaration of the tagged function's own module (a kernel of another module is
 * ImplKernelForeign), and a test module has no native side of its own, so a case file cannot
 * declare the kernel it tags: a declaration written there names an operator no loaded module
 * implements (NativeDeclarationNotLoaded, 0x17C), and a program names no core operator either.
 * A `.cml` written beside a `.cmo` of the same name is that module's declarations, and a module's
 * own protocol is writable from it (the shape impl_kernel_site's third section pins for `tensor`),
 * so the pair is made here out of the installed `test_support.cmo`: the `.cmo` carries the
 * operator, the `.cml` declares its kernel and writes the tagged function over the stream type,
 * and one module holds both sides of the tag.
 *
 * The refusal is located in the scratch declaration file, not in the program that imports it: the
 * diagnostic is raised while the module is built, which is what the check on the module path says.
 * Line and column are not pinned: they are the appended lines of a file this driver writes.
 *
 * Usage: node type_impl_signature.mjs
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
const SCRATCH = process.env.CAMEL_TEST_TMPDIR || fs.mkdtempSync(path.join(os.tmpdir(), 'camel-stream-sig-'))
const env = { ...process.env, CAMEL_HOME: HOME }

let failed = false
const failures = []
function check(label, ok, detail) {
    console.log(`${ok ? 'ok  ' : 'FAIL'} ${label}${ok ? '' : ': ' + detail}`)
    if (!ok) {
        failed = true
        failures.push(`${label}: ${detail}`)
    }
}

// The pair this case makes is the installed module and a declaration file beside it; without the
// `.cmo` there is no operator for the `.cml` to declare, and the run would pass for the wrong reason
// only if this were skipped, so a missing file is a failure that names what is missing.
const CMO = path.join(HOME, 'stdlib', 'test_support.cmo')
check(
    'the installed test_support.cmo is there to pair the declaration file with',
    fs.existsSync(CMO),
    `no ${CMO}: this case needs a built and installed stdlib (out/latest/stdlib/test_support.cmo)`,
)
if (!fs.existsSync(CMO)) {
    console.log('FAIL')
    process.exit(1)
}

const DIR = path.join(SCRATCH, 'stream_signature')
fs.mkdirSync(DIR, { recursive: true })
fs.copyFileSync(CMO, path.join(DIR, 'test_support.cmo'))

// The module's own file: its operator's kernel, declared body-less over the two ints the module
// implements, and the definition written over the stream type. The two signatures are one type
// apart, and the stream is the type that differs.
const moduleFile = `#op('test_support:op/impl_ordinary_add_l')
func kernel(a: int, b: int) => int panic

#impl(kernel)
export func stream_add(a: int, b: int..) => int {
    return 0
}
`
fs.writeFileSync(path.join(DIR, 'test_support.cml'), moduleFile)
fs.writeFileSync(
    path.join(DIR, 'main.cml'),
    `import test_support

func main() sync {
    println(0)
}
`,
)

const proc = spawnSync(CAMEL, ['--diag-format', 'json', path.join(DIR, 'main.cml')], {
    env,
    encoding: 'utf8',
    cwd: DIR,
    timeout: 120000,
})

let diagnostics = []
const text = proc.stderr.trim()
if (text.length > 0 && text.startsWith('[')) {
    try {
        diagnostics = JSON.parse(text)
    } catch {
        check('the run prints a diagnostics array', false, `${proc.stdout} ${proc.stderr}`)
    }
}
const names = diagnostics.map((d) => d.data && d.data.name)
console.log(`--- exit ${proc.status}, diagnostics ${JSON.stringify(names)}`)

check('the program does not compile', proc.status === 1, `${proc.status}: ${proc.stdout} ${proc.stderr}`)
check(
    'the refusal is the signature comparison',
    names.includes('SemanticDiag::ImplSignatureMismatch'),
    JSON.stringify(names),
)

const found = diagnostics.find((d) => d.data && d.data.name === 'SemanticDiag::ImplSignatureMismatch')
if (found) {
    check('the code is the catalog code', found.code === '0x030001DB', String(found.code))
    check(
        'the message prints the stream where the signatures differ',
        String(found.message).includes(
            'has the signature (a: int, b: int) => int, but the function has (a: int, b: int..) => int.',
        ),
        String(found.message),
    )
    check(
        'the stream type is what makes the two signatures different',
        String(found.message).includes('int..'),
        String(found.message),
    )
    check(
        'the refusal is located in the module that holds the tag',
        path.basename(String((found.data && found.data.modulePath) || '')) === 'test_support.cml',
        String(found.data && found.data.modulePath),
    )
}

console.log(failed ? `FAILURES: ${JSON.stringify(failures)}` : 'FAILURES: none')
console.log(failed ? 'FAIL' : 'PASS')
process.exit(failed ? 1 : 0)