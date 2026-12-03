// Copyright (c) the OpenCML Organization
// SPDX-License-Identifier: MIT

/**
 * `scripts/merge-batch.mjs`: the configuration the merge builds is named, and it is the profile one.
 *
 * The decision this pins: the merge gate builds `RelWithDebInfo` by default. The diagnostic counts
 * are compiled out of Release (`if constexpr` / `NDEBUG`), so a gate that only ever built Release
 * read every "two readings" promise about diagnostics in its refusal branch alone -- the accepting
 * branch was never compiled, let alone run. The gate therefore builds `npm run profile` by default,
 * and a caller that wants the faster Release build says `--build-config release`.
 *
 * The test does not build anything: `-Build` is an argument of the *command* the tool runs, so the
 * thing to pin is the command. A stub `pwsh` earlier on PATH records the argv the tool hands it,
 * which is the same argv the host would receive; the seat, the lane and the merge are the smallest
 * ones that reach the build step. A bad `--build-config` is refused before any build runs.
 *
 * Exit: 0 when every check holds, 1 when one does not.
 */
import './git-env.mjs';
import fs from 'node:fs'
import os from 'node:os'
import path from 'node:path'
import { execFileSync, spawnSync } from 'node:child_process'
import { fileURLToPath } from 'node:url'

const here = path.dirname(fileURLToPath(import.meta.url))
const tool = path.resolve(here, '..', '..', 'scripts', 'merge-batch.mjs')

const checks = []
function check(name, holds, detail) {
    checks.push({ name, holds: Boolean(holds), detail: detail ?? '' })
}

function git(dir, args) {
    return execFileSync('git', ['-C', dir, ...args], { encoding: 'utf8' }).replace(/\n+$/, '')
}

function identity(dir) {
    git(dir, ['config', 'user.name', 'merge-batch build-config test'])
    git(dir, ['config', 'user.email', 'merge-batch-build-config@example.invalid'])
    git(dir, ['config', 'core.autocrlf', 'false'])
    git(dir, ['config', 'commit.gpgsign', 'false'])
}

const root = fs.mkdtempSync(path.join(os.tmpdir(), 'merge-batch-build-config-'))
const remote = path.join(root, 'remote.git')
const maker = path.join(root, 'maker')
const seat = path.join(root, 'seat')
const stubDir = path.join(root, 'stub-bin')
const argvFile = path.join(root, 'pwsh-argv.txt')
fs.mkdirSync(stubDir, { recursive: true })

// The stub `pwsh`: it records the argv `merge-batch` passed and exits 0, so the batch goes on to its
// plan run (which the caller stubs as a failure -- the build step is what this test reads).
fs.writeFileSync(path.join(stubDir, 'pwsh.cmd'), '@echo off\r\n> "%BUILD_ARGV%" echo %*\r\n')

execFileSync('git', ['init', '--quiet', '--bare', '--initial-branch=integration', remote])
execFileSync('git', ['init', '--quiet', '--initial-branch=integration', maker])
identity(maker)
git(maker, ['remote', 'add', 'origin', remote])
fs.writeFileSync(path.join(maker, 'shared.txt'), 'line one\n')
git(maker, ['add', '-A'])
git(maker, ['commit', '--quiet', '-m', 'the integration tip'])
const root0 = git(maker, ['rev-parse', 'HEAD'])
git(maker, ['push', '--quiet', 'origin', 'integration'])

// One lane that changes a path the build reads, so the batch reaches the build.
git(maker, ['checkout', '--quiet', '-b', 'lane/one', root0])
fs.writeFileSync(path.join(maker, 'src-thing.cpp'), 'int thing = 1;\n')
git(maker, ['add', '-A'])
git(maker, ['commit', '--quiet', '-m', 'a source change'])
git(maker, ['push', '--quiet', 'origin', 'lane/one'])

execFileSync('git', ['clone', '--quiet', '-c', 'core.autocrlf=false', remote, seat])
identity(seat)
git(seat, ['fetch', '--quiet', 'origin', 'lane/one:lane/one'])

const lanesFile = path.join(root, 'lanes.json')
fs.writeFileSync(lanesFile, JSON.stringify([{ branch: 'lane/one', reading: 'adds src-thing.cpp' }]))

// `--read` is stubbed: after the build step the tool would look for a summary the stub does not
// write, which stops it -- after the argv this test reads has already been recorded.
function run(extra) {
    fs.rmSync(argvFile, { force: true })
    const result = spawnSync(
        process.execPath,
        [tool, '--seat', seat, '--lanes', lanesFile, '--no-fetch', '--read', 'node -e "process.exit(2)"', ...extra],
        {
            encoding: 'utf8',
            env: { ...process.env, PATH: `${stubDir}${path.delimiter}${process.env.PATH ?? ''}`, BUILD_ARGV: argvFile },
        },
    )
    const argv = fs.existsSync(argvFile) ? fs.readFileSync(argvFile, 'utf8').trim() : ''
    return { status: result.status ?? -1, out: `${result.stdout ?? ''}${result.stderr ?? ''}`, argv }
}

const byDefault = run([])
check(
    'the default build is the profile configuration: the command handed to camel-remote names -Build profile',
    /-Build\s+profile\b/.test(byDefault.argv),
    byDefault.argv || `(no argv recorded; output: ${byDefault.out.split('\n').slice(0, 12).join('\n')})`,
)
check(
    'and the log says which configuration it is, in the configuration name and the command name it maps to',
    byDefault.out.includes('merge-batch: the build configuration is RelWithDebInfo (profile)'),
    byDefault.out.split('\n').slice(0, 6).join('\n'),
)

const asRelease = run(['--build-config', 'release'])
check(
    '--build-config release switches the same command back to Release',
    /-Build\s+release\b/.test(asRelease.argv),
    asRelease.argv || asRelease.out.split('\n').slice(0, 12).join('\n'),
)
check(
    'and the log says so, rather than leaving it to the build time',
    asRelease.out.includes('merge-batch: the build configuration is Release (release)'),
    asRelease.out.split('\n').slice(0, 6).join('\n'),
)

const bad = run(['--build-config', 'debug'])
check(
    'a configuration the tool does not offer is refused before any build runs (exit 2, no argv)',
    bad.status === 2 && bad.argv === '' && bad.out.includes('--build-config must be one of profile, release'),
    `${bad.status}: ${bad.out.split('\n').slice(0, 4).join('\n')}`,
)

// The seat is left with the stub's argv file outside it; nothing to clean up in a throwaway tree.
fs.rmSync(root, { recursive: true, force: true })

const failed = checks.filter((one) => !one.holds)
for (const one of failed) {
    console.log(`FAIL  ${one.name}`)
    console.log(`      ${one.detail.split('\n').filter(Boolean).slice(0, 10).join('\n      ')}`)
}
console.log(`merge-batch-build-config: ${checks.length} checks, ${failed.length} failed`)
process.exit(failed.length === 0 ? 0 : 1)
