// Copyright (c) the OpenCML Organization
// SPDX-License-Identifier: MIT

/**
 * What the generated-file step asks the build host, and what it does with the answer.
 *
 * The step runs on the merged tree of a batch that changes nothing the build reads, with `-NoBuild`,
 * because the install the seat holds is then the one this tree's sources build. That claim can be
 * false for a tree the seat did not build, and the guard inside `camel-remote.ps1` is what checks it
 * on the host. The three shapes below are the three things a seat can meet, driven through the same
 * function `scripts/merge-batch.mjs` uses with a fake `run`, so what is checked is the sequence of
 * commands, not a description of it:
 *
 *   1. a guard refusal (`__CAMEL_REMOTE_STALE_BINARY__` / `-NoBuild refused`) -> ask again with the
 *      build, once, and take the second answer. This is the shape that used to end a pure
 *      `benchmarks/` batch as `exit 4, nothing was pushed`;
 *   2. an install that stands for the tree -> one ask, no build (`-NoBuild` kept);
 *   3. any other failure -> one ask, the failure is the answer (a seat checkout another run holds
 *      exits 4 too, and building again behind it is not a repair).
 *
 * Exit: 0 when every check holds, 1 when one does not.
 */
import { hostGenerateCommand, hostGenerateWithFallback, staleInstallRefusal } from '../../scripts/lib/host-generate.mjs'

const checks = []
function check(name, holds, detail) {
    checks.push({ name, holds: Boolean(holds), detail: detail ?? '' })
}

const tool = '/seat/internal/tools/camel-remote.ps1'
const seat = '/seat'
const withBuild = hostGenerateCommand({ tool, seat, noBuild: false })
const noBuild = hostGenerateCommand({ tool, seat, noBuild: true })

check('the two asks differ only by -NoBuild', withBuild === noBuild.replace(' -NoBuild', '') && noBuild.includes(' -NoBuild'), `${withBuild}\n${noBuild}`)

check('the step builds the configuration it is given', hostGenerateCommand({ tool, seat, noBuild: false, buildConfig: 'profile' }).includes(' -Build profile'), withBuild)

// 1. The guard refused the install: the step builds once and runs again.
{
    const calls = []
    const first = { status: 4, stdout: '', stderr: '[camel-remote] -NoBuild refused: the products are not the ones this install\'s own build recorded: camel sha256 now=abc recorded=def;\n__CAMEL_REMOTE_STALE_BINARY__\n' }
    const second = { status: 0, stdout: 'generated 1 file\n', stderr: '' }
    const said = []
    const { done, built } = hostGenerateWithFallback({
        noBuild: true,
        tool,
        seat,
        run: (command) => {
            calls.push(command)
            return calls.length === 1 ? first : second
        },
        say: (line) => said.push(line),
    })
    check('a refused -NoBuild is answered by one build and the step passes', done.status === 0 && built === true && calls.length === 2, JSON.stringify({ done: done.status, built, calls }))
    check('the second ask is the one without -NoBuild', calls.length === 2 && calls[0] === noBuild && calls[1] === withBuild, calls.join('\n'))
    check('the line says why it built', said.length === 1 && /-NoBuild guard refused/.test(said[0]), said.join('\n'))
    check('a second failure after the build is returned as it is', (() => {
        const calls2 = []
        const { done: again, built: built2 } = hostGenerateWithFallback({
            noBuild: true,
            tool,
            seat,
            run: (command) => {
                calls2.push(command)
                return calls2.length === 1 ? first : { status: 2, stdout: 'check failed\n', stderr: '' }
            },
        })
        return again.status === 2 && built2 === true && calls2.length === 2
    })(), 'the retry does not swallow the second answer')
}

// 2. The install stands for the tree: one ask, no build.
{
    const calls = []
    const { done, built } = hostGenerateWithFallback({
        noBuild: true,
        tool,
        seat,
        run: (command) => {
            calls.push(command)
            return { status: 0, stdout: 'every file current\n', stderr: '' }
        },
    })
    check('a current install keeps -NoBuild and runs once', done.status === 0 && built === false && calls.length === 1 && calls[0] === noBuild, calls.join('\n'))
}

// 3. Any other failure is the answer; it is not retried as if the guard had refused.
{
    const calls = []
    const held = { status: 4, stdout: '[camel-remote] the seat checkout is held by another run\n', stderr: '' }
    const { done, built } = hostGenerateWithFallback({
        noBuild: true,
        tool,
        seat,
        run: (command) => {
            calls.push(command)
            return held
        },
    })
    check('a checkout held by another run is not retried with a build', done === held && built === false && calls.length === 1, calls.join('\n'))
    check('a build-input batch asks once, with the build', (() => {
        const calls2 = []
        const { built: built2 } = hostGenerateWithFallback({
            noBuild: false,
            tool,
            seat,
            run: (command) => {
                calls2.push(command)
                return { status: 0, stdout: '', stderr: '' }
            },
        })
        return built2 === false && calls2.length === 1 && calls2[0] === withBuild
    })(), 'no batch that already asks for the build pays for a second ask')
}

check('the marker and the line are both read as the guard', staleInstallRefusal('__CAMEL_REMOTE_STALE_BINARY__\n') && staleInstallRefusal('[camel-remote] -NoBuild refused: nope\n'), 'both shapes name the guard')
check('a sentence that merely mentions -NoBuild is not a refusal', !staleInstallRefusal('ok: -NoBuild was passed and the install matched\n'), 'the line must say refused')

const failed = checks.filter((one) => !one.holds)
for (const one of failed) {
    console.log(`FAIL  ${one.name}`)
    console.log(`      ${one.detail.split('\n').filter(Boolean).slice(0, 6).join('\n      ')}`)
}
console.log(`host-generate: ${checks.length} checks, ${failed.length} failed`)
process.exit(failed.length === 0 ? 0 : 1)