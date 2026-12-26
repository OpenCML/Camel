// Copyright (c) the OpenCML Organization
// SPDX-License-Identifier: MIT

/**
 * `internal/tools/camel-remote.ps1`: a host checkout that cannot be updated says so as itself.
 *
 * The failure this pins happened four times in one night, to four lanes: the host checkout held
 * `refs/remotes/origin/tmp` as a file (a lane branch named `tmp/spectral-preview` was renamed after it
 * had been fetched), the staging bare gained `refs/heads/tmp/spectral-preview`, and the host's
 * `git fetch -q origin` answered `cannot lock ref ... 'refs/remotes/origin/tmp' exists`, exited 1,
 * and the run script's bare `|| exit 2` ended the run with nothing but that one line in the middle of
 * the output. The summary then read `state=read buildJobs=not built planJobs=no plan exit 2` -- the
 * shape of a build that gave no verdict -- and the seat read it as a build problem or as the lane's.
 *
 * The test runs the *production fragment*: the guard is extracted from the host script here-string in
 * `camel-remote.ps1` (nothing is paraphrased), a real checkout is made to fail the way the host's did,
 * and the fragment is run against it. It asserts the first line is git's own error, that the line after
 * names the checkout update and says it is neither the build nor the lane's change, and that the exit
 * is 8 -- its own class, not the 2 of "the worktree, the push or the transfer failed".
 *
 * Exit: 0 when every check holds, 1 when one does not.
 */
import fs from 'node:fs'
import os from 'node:os'
import path from 'node:path'
import { execFileSync, spawnSync } from '../../scripts/lib/child-process.mjs'
import { fileURLToPath } from 'node:url'

const here = path.dirname(fileURLToPath(import.meta.url))
const source = path.join(here, 'camel-remote.ps1')

const checks = []
function check(name, holds, detail) {
    checks.push({ name, holds: Boolean(holds), detail: detail ?? '' })
}

function git(dir, args, env = {}) {
    return execFileSync('git', ['-C', dir, ...args], { encoding: 'utf8', env: { ...process.env, ...env } })
}

// Git's own `sh` and the tools the guard uses (`printf`, `head`, `sed`) live beside it, and this
// test runs the fragment the way the host does: under sh, with that directory on PATH.
const gitRoot = path.resolve(path.dirname(execFileSync('git', ['--exec-path'], { encoding: 'utf8' }).trim()), '..', '..')
const shellDir = path.join(gitRoot, 'usr', 'bin')
const sh = path.join(shellDir, 'sh.exe')
const shellEnv = { ...process.env, PATH: `${shellDir}${path.delimiter}${process.env.PATH ?? ''}` }

// --- the fragment as the host runs it ------------------------------------------------------
const text = fs.readFileSync(source, 'utf8')
const hostStart = text.indexOf('$remoteScript = @"')
const hostEnd = text.indexOf('\n"@', hostStart)
check('the host script is a here-string in camel-remote.ps1', hostStart >= 0 && hostEnd > hostStart, `${hostStart}, ${hostEnd}`)
const hostScript = hostStart >= 0 && hostEnd > hostStart ? text.slice(hostStart, hostEnd) : ''

const guardStart = hostScript.indexOf("fetch_failed=''")
const guardEnd = guardStart < 0 ? -1 : hostScript.indexOf('\n    fi', guardStart)
const fetchGuard = guardStart >= 0 && guardEnd > guardStart ? hostScript.slice(guardStart, guardEnd + '\n    fi'.length) : ''
check(
    'the fetch guard is in the host script, and the old bare exit-2 path is gone',
    fetchGuard.includes('git fetch -q origin') && fetchGuard.includes('exit 8') && !hostScript.includes('git fetch -q origin || exit 2'),
    fetchGuard || hostScript.slice(0, 400),
)

const root = fs.mkdtempSync(path.join(os.tmpdir(), 'camel-remote-checkout-'))
const bare = path.join(root, 'bare.git')
const seat = path.join(root, 'seat')
const other = path.join(root, 'other')

execFileSync('git', ['init', '--quiet', '--bare', '--initial-branch=integration', bare])
execFileSync('git', ['init', '--quiet', '--initial-branch=main', other])
git(other, ['config', 'user.name', 'camel-remote checkout test'])
git(other, ['config', 'user.email', 'camel-remote-checkout@example.invalid'])
git(other, ['config', 'commit.gpgsign', 'false'])
fs.writeFileSync(path.join(other, 'page.md'), '# a page\n')
git(other, ['add', '-A'])
git(other, ['commit', '--quiet', '-m', 'the first page'])
git(other, ['remote', 'add', 'origin', bare])
git(other, ['push', '--quiet', 'origin', 'main'])

// The host checkout, fetched while the bare held only `main`.
execFileSync('git', ['clone', '--quiet', '-c', 'core.autocrlf=false', bare, seat])
const head = git(other, ['rev-parse', 'HEAD']).trim()
// The stale entry the night's failures had: `refs/remotes/origin/tmp` as a *file* (a branch that was
// named `tmp/...` and fetched before it was renamed).
git(seat, ['update-ref', 'refs/remotes/origin/tmp', head])

// The bare now gains a branch under that name, which is what a lane renamed to `tmp/spectral-preview`
// would do.
git(other, ['checkout', '--quiet', '-b', 'tmp/spectral-preview'])
fs.writeFileSync(path.join(other, 'tmp-page.md'), '# a temporary page\n')
git(other, ['add', '-A'])
git(other, ['commit', '--quiet', '-m', 'a lane branch named under tmp/'])
git(other, ['push', '--quiet', 'origin', 'tmp/spectral-preview'])

// The failure as git gives it, with no script around it: a nonzero exit and git's own error line.
// The wording differs by git version (the host's said `cannot lock ref ... exists`; git 2.51 on this
// machine summarises it as `some local refs could not be updated`), so the test asks that git
// *failed* and that its answer is an error line, not for one version's sentence.
const plain = spawnSync('git', ['-C', seat, 'fetch', '-q', 'origin'], { encoding: 'utf8', env: shellEnv })
const plainText = `${plain.stderr}${plain.stdout}`
check(
    'the fixture reproduces the night\'s failure: a plain git fetch fails on the stale origin/tmp entry',
    plain.status !== 0 && /could not be updated|cannot lock ref/.test(plainText),
    `${plain.status}: ${plainText}`,
)

// The production fragment, with `$R` the checkout it updates (the host script `cd`s there first).
// The here-string escapes a bash `$` as a PowerShell backtick-dollar; what the host receives is the
// unescaped text, so the test translates exactly that one escape.
const bashGuard = fetchGuard.replace(/`\$/g, '$').replaceAll('${scratchRef}', 'refs/heads/main')
const script = path.join(root, 'guard.sh')
fs.writeFileSync(script, `R='${seat.replace(/\\/g, '/')}'\ncd "$R" || exit 99\nwait_notice_end() { :; }\n${bashGuard}\n`)
const ran = spawnSync(sh, [script], { encoding: 'utf8', env: shellEnv })
const lines = `${ran.stdout ?? ''}`.split('\n').filter(Boolean)
check('the guard exits 8, its own class -- not the 2 of "the worktree, the push or the transfer"', ran.status === 8, `${ran.status}: ${ran.stdout}${ran.stderr}`)
check(
    'its first line is git\'s own error, before any sentence of the script',
    lines.length > 0 && lines[0].startsWith('[camel-remote] ') && /error|fatal|cannot lock ref/.test(lines[0]),
    lines.slice(0, 3).join('\n'),
)
check(
    'the line after it names the checkout update, and says it is neither the build nor the lane\'s change',
    lines.slice(1).some((line) => line.includes('the host checkout could not be updated') && line.includes('not the build and not the lane') && line.includes('nothing was built or planned')),
    lines.slice(0, 4).join('\n'),
)
check(
    'git\'s remaining output is printed verbatim under the same marker (nothing is dropped)',
    lines.some((line) => line.startsWith('[camel-remote]   ') && /prune|could not be updated|lock/.test(line)),
    lines.join('\n'),
)

// --- and the workstation side says the same thing in its own words ---------------------------
check(
    'the exit code is in the header\'s list, as its own meaning',
    /# 8 means \*\*the host checkout could not be updated\*\*/.test(text),
    text.split('\n').find((line) => line.startsWith('# 8 means')) ?? 'no `# 8 means` line',
)
check(
    'the verdict line tags exit 8 with its reason, like exit 4 is tagged',
    text.includes("elseif ($code -eq 8) { 'the host checkout could not be updated; ' }"),
    text.split('\n').filter((line) => line.includes("$code -eq 8")).join('\n'),
)
check(
    'and says that nothing about the lane was decided',
    text.includes('this is not a build that gave no verdict and not a red'),
    '',
)

fs.rmSync(root, { recursive: true, force: true })

const failed = checks.filter((one) => !one.holds)
for (const one of failed) {
    console.log(`FAIL  ${one.name}`)
    console.log(`      ${one.detail.split('\n').filter(Boolean).slice(0, 10).join('\n      ')}`)
}
console.log(`camel-remote-checkout-update: ${checks.length} checks, ${failed.length} failed`)
process.exit(failed.length === 0 ? 0 : 1)