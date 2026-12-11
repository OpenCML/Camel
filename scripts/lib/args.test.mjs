// Copyright (c) the OpenCML Organization
// SPDX-License-Identifier: MIT

/**
 * `scripts/lib/args.mjs`: a check script refuses an argument it did not declare, by name and with exit
 * 2, before it reads anything.
 *
 * The case this file exists for is a command line that looks like a scope and is not one: a check reads
 * `--before` and `--after`, `--base` and `--tip`, or `--range`, and a caller who writes a flag the
 * script does not take must be told so. Ignoring it is not a smaller failure than reporting it -- the
 * script goes on to read whatever it reads by default and prints a green answer about that, and the
 * caller reads the answer as the answer to the command it wrote. So:
 *
 *   `--root . --range <a>..<b>` on the commit walk   -> exit 2, `unknown option: --range`, and no
 *                                                       `0 commit(s)` line at all
 *   no `--root`                                      -> exit 2, naming `--root`
 *   `--path` with no word after it                   -> exit 2, naming `--path`
 *   the walk's own command line                      -> exit 0, the same reading as before
 *
 * Exit: 0 when every check holds, 1 when one does not.
 */
import path from 'node:path'
import { spawnSync } from './child-process.mjs'
import { fileURLToPath } from 'node:url'

const here = path.dirname(fileURLToPath(import.meta.url))
const repo = path.resolve(here, '..', '..')

const checks = []
const check = (name, holds, detail) => checks.push({ name, holds: Boolean(holds), detail: detail ?? '' })

function run(script, args) {
    const result = spawnSync(process.execPath, [path.join(repo, 'scripts', script), ...args], {
        cwd: repo,
        encoding: 'utf8',
        maxBuffer: 256 * 1024 * 1024,
    })
    return { status: result.status ?? -1, out: `${result.stdout ?? ''}`, err: `${result.stderr ?? ''}` }
}

// What a failed check shows: the tail of both streams, since a refusal is written to stderr.
function shown(result, tail = 1200) {
    const last = (text) => (text.length > tail ? `...${text.slice(-tail)}` : text)
    return `${result.status}: stdout: ${last(result.out)}
  stderr: ${last(result.err)}`
}

// --- 1. the argument the script does not take: refused, not ignored -------------------------------
const wrongRange = run('check-process-traces-commits.mjs', ['--root', '.', '--range', 'origin/integration~1..origin/integration'])
check('an argument the walk does not take ends the run with exit 2', wrongRange.status === 2, shown(wrongRange))
check('and it is named, with the usage line after it', /unknown option: --range/.test(wrongRange.err) && /usage: node scripts\/check-process-traces-commits\.mjs/.test(wrongRange.err), wrongRange.err)
check(
    'and no reading is printed for the range it was not asked to read',
    !/0 commit\(s\)/.test(wrongRange.out) && wrongRange.out.trim() === '',
    wrongRange.out,
)

// --- 2. the same refusal in the other walk, and a flag that takes a word --------------------------
const wrongFlag = run('check-process-traces.mjs', ['--root', '.', '--definitely-not-a-flag'])
check('the other walk refuses an argument it does not take too', wrongFlag.status === 2 && /unknown option: --definitely-not-a-flag/.test(wrongFlag.err), shown(wrongFlag))
const missingValue = run('check-child-process-imports.mjs', ['--path'])
check(
    'an option that wants a word and gets none is refused by name',
    missingValue.status === 2 && /--path wants a value/.test(missingValue.err),
    shown(missingValue),
)

// --- 3. a missing required option is named --------------------------------------------------------
const noRoot = run('check-process-traces-commits.mjs', [])
check(
    'a required option that is missing is named rather than assumed',
    noRoot.status === 2 && /--root <dir> is required/.test(noRoot.out + noRoot.err),
    shown(noRoot),
)

// --- 4. the command line the tool actually writes still reads the same ----------------------------
const legit = run('check-process-traces-commits.mjs', ['--root', '.', '--base', 'origin/integration~3', '--tip', 'origin/integration'])
check(
    'the walk\'s own command line still answers as it did',
    legit.status === 0 && /commit\(s\) in origin\/integration~3\.\.origin\/integration/.test(legit.out),
    `${legit.status}: ${legit.out}`,
)
const regions = run('check-index-lock.mjs', ['--root', '.'])
check(
    'and a script that takes one option still reads its own tree',
    regions.status === 0 && /index-lock:/.test(regions.out),
    shown(regions),
)
const unknownOnOneOption = run('check-index-lock.mjs', ['--root', '.', '--definitely-not-a-flag'])
check(
    'and refuses a word it does not take as well',
    unknownOnOneOption.status === 2 && /unknown option: --definitely-not-a-flag/.test(unknownOnOneOption.err),
    shown(unknownOnOneOption),
)

const failed = checks.filter((one) => !one.holds)
for (const one of checks) {
    process.stdout.write(`  ${one.holds ? 'pass' : 'FAIL'}  ${one.name}\n`)
    if (!one.holds && one.detail) process.stdout.write(`${one.detail.trimEnd().replace(/^/gm, '        ')}\n`)
}
process.stdout.write(`args: ${checks.length} checks, ${failed.length} failed\n`)
process.exitCode = failed.length === 0 ? 0 : 1