#!/usr/bin/env node
/**
 * The static host (`camel-staticcheck`) and the interpreter run the same five module operators on
 * the same fixed inputs. The host is linked from `camel-kernel-static`, `camel-std-static` and the
 * five module archives, with no `libcamel` and no compiler; it installs the kernel and builtin
 * entries, creates a `staticModulesOnly` context, registers the five modules through the kernel's
 * static entry, and calls each operator through the executor table.
 *
 * This case also reads the refusal and the control beside the values: the static context refuses a
 * `.cmo` through both `loadCmoModule` and `importModule`, and an ordinary context in the same
 * process still attempts the dynamic load.
 *
 * Usage: node static_vs_interpreter.mjs --camel <path to camel>
 */
import { spawnSync } from 'node:child_process'
import fs from 'node:fs'
import os from 'node:os'
import path from 'node:path'
import url from 'node:url'
import { takeCamel } from '../../../tools/camel-arg.mjs'

function usage(message) {
    process.stderr.write(`static_vs_interpreter.mjs: ${message}\n`)
    process.exit(2)
}

const HERE = path.dirname(url.fileURLToPath(import.meta.url))
const REPO_ROOT = path.resolve(HERE, '..', '..', '..', '..')
const { camel } = takeCamel(process.argv.slice(2), REPO_ROOT, usage)
if (!camel) {
    console.log('FAIL the camel executable was not given')
    process.exit(1)
}

const staticCheck = path.join(
    path.dirname(camel),
    process.platform === 'win32' ? 'camel-staticcheck.exe' : 'camel-staticcheck'
)
if (!fs.existsSync(staticCheck)) {
    console.log(`FAIL no static host at ${staticCheck}`)
    process.exit(1)
}

const operators = ['math:sqrt', 'str:to_upper', 'rand:philox', 'time:strftime', 'env:get_env']
const envName = 'CAMEL_STATICCHECK'
const envValue = 'static-link-ok'

const program = `import { sqrt } from math
import { to_upper } from str
import { key, randint } from random
import { strftime } from time
import { get_env } from env

func main() sync {
    println("math:sqrt", sqrt(2.0))
    println("str:to_upper", to_upper('camel'))
    println("rand:philox", key(42)->randint<1, 7>)
    println("time:strftime", 0.0->strftime<'%Y-%m-%d %H:%M:%S'>)
    println("env:get_env", get_env('${envName}') ?? '<unset>')
}
`
const tmp = fs.mkdtempSync(path.join(os.tmpdir(), 'camel-static-'))
process.on('exit', () => fs.rmSync(tmp, { recursive: true, force: true }))
const programPath = path.join(tmp, 'static_ops.cml')
fs.writeFileSync(programPath, program)

// The static host must not need CAMEL_HOME or a standard library directory. Start it from a fresh
// temporary directory with those variables removed; the interpreter is then run with the install
// root, as any Camel program is.
const staticEnv = { ...process.env }
delete staticEnv.CAMEL_HOME
delete staticEnv.CAMEL_STD_LIB
delete staticEnv.CAMEL_PACKAGES
staticEnv[envName] = envValue

const host = spawnSync(staticCheck, [], {
    cwd: os.tmpdir(),
    env: staticEnv,
    encoding: 'utf8',
    timeout: 30000,
})
if (host.error) {
    console.log(`FAIL the static host did not start: ${host.error.message}`)
    process.exit(1)
}
if (host.status !== 0) {
    console.log(`FAIL the static host exited ${host.status}\n      stdout: ${host.stdout}\n      stderr: ${host.stderr}`)
    process.exit(1)
}

const interpreter = spawnSync(camel, [programPath], {
    cwd: REPO_ROOT,
    env: {
        ...process.env,
        CAMEL_HOME: path.dirname(path.dirname(camel)),
        CAMEL_STD_LIB: '',
        CAMEL_PACKAGES: '',
        [envName]: envValue,
    },
    encoding: 'utf8',
    timeout: 60000,
})
if (interpreter.error) {
    console.log(`FAIL the interpreter did not start: ${interpreter.error.message}`)
    process.exit(1)
}
if (interpreter.status !== 0) {
    console.log(`FAIL the interpreter exited ${interpreter.status}\n      stdout: ${interpreter.stdout}\n      stderr: ${interpreter.stderr}`)
    process.exit(1)
}

function parseValues(text) {
    const values = new Map()
    for (const line of text.split(/\r?\n/)) {
        const match = /^(math:sqrt|str:to_upper|rand:philox|time:strftime|env:get_env) (.*)$/.exec(line)
        if (match) {
            values.set(match[1], match[2].trim())
        }
    }
    return values
}

const hostValues = parseValues(host.stdout)
const interpreted = parseValues(interpreter.stdout)
let failed = false
function fail(message) {
    failed = true
    console.log(`FAIL ${message}`)
}

for (const key of operators) {
    if (!hostValues.has(key)) {
        fail(`static host printed no ${key}`)
        continue
    }
    if (!interpreted.has(key)) {
        fail(`interpreter printed no ${key}`)
        continue
    }
    if (key === 'math:sqrt') {
        const a = Number(hostValues.get(key))
        const b = Number(interpreted.get(key))
        if (!(Math.abs(a - b) <= 1e-12)) {
            fail(`math:sqrt differs: host=${hostValues.get(key)} interpreter=${interpreted.get(key)}`)
        }
    } else if (hostValues.get(key) !== interpreted.get(key)) {
        fail(`${key} differs: host=${JSON.stringify(hostValues.get(key))} interpreter=${JSON.stringify(interpreted.get(key))}`)
    }
}

const wordsLine = host.stdout.split(/\r?\n/).find((line) => line.startsWith('rand:philox.words '))
if (!wordsLine) {
    fail('static host printed no rand:philox.words')
} else {
    const words = wordsLine.slice('rand:philox.words '.length).trim().split(/\s+/)
    if (words.length !== 4 || !words.every((w) => /^-?\d+$/.test(w))) {
        fail(`rand:philox.words is not four integers: ${JSON.stringify(words)}`)
    } else {
        const bits = ((BigInt(words[0]) % 1073741824n) * 4294967296n + BigInt(words[1]))
        const limit = (4611686018427387904n / 6n) * 6n
        if (bits >= limit) {
            fail('rand:philox first draw is at the rejection limit; the case needs a fresh key')
        } else {
            const derived = 1n + (bits % 6n)
            if (String(derived) !== hostValues.get('rand:philox')) {
                fail(`rand:philox host value ${hostValues.get('rand:philox')} is not the ${derived} derived from its words`)
            }
        }
    }
}

if (hostValues.get('env:get_env') !== envValue) {
    fail(`env:get_env did not read ${envName}: ${JSON.stringify(hostValues.get('env:get_env'))}`)
}

for (const expected of [
    'context: staticModulesOnly=1',
    'module: math registered',
    'module: str registered',
    'module: random registered',
    'module: time registered',
    'module: env registered',
    'import: registered math found',
    'refusal: loadCmoModule result=null named=yes',
    'refusal: importModule named=yes',
    'control: dynamic_context staticModulesOnly=0 attempted_dynamic_load=1 result=null',
]) {
    if (!host.stdout.split(/\r?\n/).includes(expected)) {
        fail(`static host output lacks ${JSON.stringify(expected)}`)
    }
}
if (!host.stdout.includes('static deployment refuses')) {
    fail('the refusal text does not name the static deployment')
}
if (host.stdout.includes('FAIL')) {
    fail('the static host reported a failure')
}

if (failed) {
    console.log('--- static host stdout ---')
    console.log(host.stdout)
    console.log('--- static host stderr ---')
    console.log(host.stderr)
    process.exit(1)
}

for (const key of operators) {
    console.log(`READ ${key} host=${hostValues.get(key)} interpreter=${interpreted.get(key)}`)
}
console.log(
    `PASS the static host and the interpreter agree on ${operators.length} module operators; ` +
        'the static context refuses .cmo through the loader and an import, and a dynamic context in the same process still attempts a load'
)