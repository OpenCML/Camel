// Copyright (c) the OpenCML Organization
// SPDX-License-Identifier: MIT

// What this is: the readings the pages of `benchmarks/rq1` state, taken again in one pass.
//
// Every page there makes the same claim in the same shape -- one command, three backends, one
// output, byte for byte -- and records it as a sha256 and a byte count. The claim is only worth
// what the command that produced it is worth, so the command lives here rather than in a run
// somebody did once: this script runs the five programs on the backends, prints one line per run
// and refuses to be quiet about a run that failed.
//
//   node benchmarks/rq1/tools/rq1_readings.mjs --camel out/latest/bin/camel
//
// Options:
//   --camel <path>       the camel executable to measure (required; `${camel}` inside a plan)
//   --only a,b           run only these programs (default: all five)
//   --backend nvm,jit    run only these backends (default: nvm, fvm, jit)
//   --timeout-ms <n>     per-run timeout (default 900000; nvm's mandelbrot is the slow one)
//
// The line per run is
//
//   READING <program> std::<backend> --arg <param>=<value> exit=<n> bytes=<raw> trimmed=<n> sha256=<HEX> wall_ms=<n>
//
// `bytes` is the whole output; `trimmed` and `sha256` are of the output with exactly one trailing
// newline removed, which is the rule every page records its numbers by: hashing the whole file
// gives one byte more (the 0x0A) and does not match the page.
//
// The final line says how many runs there were and how many ended with exit 0; the exit code is 1
// when one run did not, so a caller that only wants "did they all run" can read that and nothing
// else. Nothing here compares against a recorded number: the page holds the number, and a script
// that also held it would be a second copy of the page.

import { spawnSync } from 'node:child_process'
import { createHash } from 'node:crypto'

/// The commands the pages state, at the sizes they record them at. `param` is the `--arg` name the
/// program's `main` takes; the value is the one the page's sha256 was taken at.
const CASES = [
    { name: 'binary-trees', program: 'benchmarks/rq1/binary-trees/model.cml', param: 'max_depth', value: '8' },
    { name: 'fannkuch-redux', program: 'benchmarks/rq1/fannkuch-redux/model.cml', param: 'n', value: '7' },
    { name: 'mandelbrot', program: 'benchmarks/rq1/mandelbrot/model.cml', param: 'size', value: '500' },
    { name: 'nbody', program: 'benchmarks/rq1/nbody/model.cml', param: 'steps', value: '1000' },
    { name: 'spectral-norm', program: 'benchmarks/rq1/spectral-norm/model.cml', param: 'n', value: '100' },
]

const BACKENDS = ['nvm', 'fvm', 'jit']

function usage(why) {
    console.error(`rq1_readings: ${why}`)
    console.error('usage: node benchmarks/rq1/tools/rq1_readings.mjs --camel <path> [--only a,b] [--backend nvm,fvm] [--timeout-ms n]')
    process.exit(2)
}

const options = { camel: '', only: '', backends: '', timeoutMs: 900000 }
const argv = process.argv.slice(2)
for (let i = 0; i < argv.length; i += 1) {
    const word = argv[i]
    const next = () => {
        if (i + 1 >= argv.length) usage(`${word} needs a value`)
        i += 1
        return argv[i]
    }
    if (word === '--camel') options.camel = next()
    else if (word.startsWith('--camel=')) options.camel = word.slice('--camel='.length)
    else if (word === '--only') options.only = next()
    else if (word.startsWith('--only=')) options.only = word.slice('--only='.length)
    else if (word === '--backend') options.backends = next()
    else if (word.startsWith('--backend=')) options.backends = word.slice('--backend='.length)
    else if (word === '--timeout-ms') options.timeoutMs = Number(next())
    else usage(`unknown option '${word}'`)
}
if (options.camel === '') usage('--camel names the executable to measure')

const wanted = (text, all) => {
    if (text === '') return all
    const names = text.split(',').map((word) => word.trim()).filter((word) => word !== '')
    const unknown = names.filter((name) => !all.includes(name))
    if (unknown.length > 0) usage(`'${unknown.join(',')}' names nothing here; known: ${all.join(',')}`)
    return names
}

const cases = wanted(options.only, CASES.map((entry) => entry.name))
    .map((name) => CASES.find((entry) => entry.name === name))
const backends = wanted(options.backends, BACKENDS)

/// The output with exactly one trailing newline removed: the form the pages hash.
function trimmed(output) {
    if (output.length > 0 && output[output.length - 1] === 0x0a) return output.subarray(0, output.length - 1)
    return output
}

let runs = 0
let zero = 0
for (const testCase of cases) {
    for (const backend of backends) {
        const args = [testCase.program, `std::${backend}`, '--arg', `${testCase.param}=${testCase.value}`]
        const started = process.hrtime.bigint()
        const run = spawnSync(options.camel, args, {
            encoding: 'buffer',
            maxBuffer: 128 * 1024 * 1024,
            timeout: options.timeoutMs,
            windowsHide: true,
        })
        const wallMs = Number(process.hrtime.bigint() - started) / 1e6
        runs += 1
        if (run.error) {
            console.log(
                `READING ${testCase.name} std::${backend} --arg ${testCase.param}=${testCase.value} exit=none bytes=0 trimmed=0 sha256=none wall_ms=${wallMs.toFixed(1)} error=${run.error.message}`,
            )
            continue
        }
        const output = run.stdout ?? Buffer.alloc(0)
        const kept = trimmed(output)
        const sha256 = createHash('sha256').update(kept).digest('hex').toUpperCase()
        const exit = run.signal ? `signal:${run.signal}` : String(run.status)
        if (run.status === 0) zero += 1
        console.log(
            `READING ${testCase.name} std::${backend} --arg ${testCase.param}=${testCase.value} exit=${exit} bytes=${output.length} trimmed=${kept.length} sha256=${sha256} wall_ms=${wallMs.toFixed(1)}`,
        )
    }
}
console.log(`RQG1 ${runs} run(s), ${zero} exit=0, ${runs - zero} not`)
process.exit(zero === runs ? 0 : 1)