// Whether a run without `--devices` says what design principles 13.4 says it must say: when the
// machine has no device, the host runs the `#on(tiles::gpu(0))` scope and the run warns -- once for the process,
// with the reason -- instead of falling back quietly. A `--devices cpu` run selected the host on
// purpose, so it is not a fallback and says nothing.
//
// The case has two `#on(tiles::gpu(0))` scopes, which is what makes "once" countable: a run that warned per graph
// would say it twice.
//
// A machine that has a device is made to look like one that does not by the environment these two
// runs are given: `CUDA_VISIBLE_DEVICES=-1` hides every CUDA device, so the probe answers
// "unavailable" -- the first of the two reasons the warning names. The variable is set for these
// runs only, so the reading is the same on a machine with a device and on one without.
import { spawnSync } from 'node:child_process'
import path from 'node:path'
import { fileURLToPath } from 'node:url'
import { takeCamel } from '../../../tools/camel-arg.mjs'

const here = path.dirname(fileURLToPath(import.meta.url))
const root = path.resolve(here, '../../../..')

// The sentence a run says when it falls back: one fixed prefix, so a reader and a test can both
// find it, and the reason after it, which is the probe's own sentence (no device, or the driver or
// NVRTC that did not load).
const PREFIX = 'warning: tiles: no device for a #on(tiles::gpu(0)) scope, so the host runs it'

// The program's own numbers, in the order it prints them: the tagged scopes and their host twins,
// which have to agree -- a host fallback computes the program, it does not break it.
const NUMBERS = ['12.0', '9.0', '12.0', '9.0']

function usage(message) {
    if (message) console.error(`devices_fallback: ${message}`)
    console.error(
        'usage: node test/cases/modules/tiles/devices_fallback.mjs [--camel PATH] warn-once|cpu-silent',
    )
    process.exit(2)
}

const { camel: exe, rest } = takeCamel(process.argv.slice(2), root, usage)
const check = rest[0]
if (check !== 'warn-once' && check !== 'cpu-silent') usage(`unknown check '${check}'`)
const kase = path.join(here, 'devices_fallback.cml')

function runCamel(args) {
    const result = spawnSync(exe, args, {
        cwd: root,
        env: { ...process.env, CUDA_VISIBLE_DEVICES: '-1' },
        encoding: 'utf8',
        maxBuffer: 64 * 1024 * 1024,
    })
    if (result.error) throw result.error
    return { status: result.status, stdout: result.stdout || '', stderr: result.stderr || '' }
}

function expectProgramRan(result) {
    if (result.status !== 0) {
        // The child's own words, on stdout one short line at a time, so a run of the plan shows
        // them instead of eliding the middle of a long stderr.
        for (const line of result.stderr.split('\n')) {
            if (line.trim() !== '') console.log(`child-stderr: ${line.trim().slice(0, 160)}`)
        }
        for (const line of result.stdout.split('\n').slice(-4)) {
            if (line.trim() !== '') console.log(`child-stdout: ${line.trim().slice(0, 160)}`)
        }
        throw new Error(`the program exited ${result.status}`)
    }
    const printed = result.stdout
        .split('\n')
        .map((line) => line.trim())
        .filter((line) => /^[-0-9.]+$/.test(line))
    if (JSON.stringify(printed) !== JSON.stringify(NUMBERS)) {
        throw new Error(`the program printed ${JSON.stringify(printed)}, not ${JSON.stringify(NUMBERS)}`)
    }
}

function saidTheWarning(result) {
    return result.stderr.split('\n').filter((line) => line.includes(PREFIX))
}

if (check === 'warn-once') {
    const result = runCamel([kase, 'tiles::compile', 'std::fvm'])
    expectProgramRan(result)
    const lines = saidTheWarning(result)
    if (lines.length !== 1) {
        throw new Error(
            `the run said the warning ${lines.length} time(s), not once; stderr:\n${result.stderr.slice(0, 600)}`,
        )
    }
    // The reason is on the same line: a warning that does not say why is the quiet fallback with a
    // sentence in front of it.
    const match = /\(reason: (.+)\)$/.exec(lines[0].trim())
    if (!match || match[1].trim() === '') {
        throw new Error(`the warning does not name a reason: ${JSON.stringify(lines[0])}`)
    }
    console.log(`devices fallback warns once: PASS (${lines[0].trim()})`)
} else {
    const result = runCamel(['--devices', 'cpu', kase, 'tiles::compile', 'std::fvm'])
    expectProgramRan(result)
    const lines = saidTheWarning(result)
    if (lines.length !== 0) {
        throw new Error(
            `--devices cpu said the fallback warning ${lines.length} time(s); stderr:\n${result.stderr.slice(0, 600)}`,
        )
    }
    console.log('devices fallback cpu selection is silent: PASS')
}