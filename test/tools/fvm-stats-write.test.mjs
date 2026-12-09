// Copyright (c) the OpenCML Organization
// SPDX-License-Identifier: MIT

// `std::fvm stats="file"` names a report about the run, and a report is an observation: a file that
// cannot be opened or written costs the report and nothing else. The program prints what it prints
// and leaves with its own exit code, and standard error carries one line naming the report that is
// missing -- a line about the report, not a pass that failed. Four readings, on one program:
//   * a path inside a directory that does not exist: the program's own exit code, the line naming
//     the path, no line about a failed pass, and no file;
//   * a program that leaves by `exit(3)` in front of the same unwritable path: exit 3, because a
//     report is not the run's verdict;
//   * a writable path: the program's own exit code, the file present, and nothing said about the
//     report -- a run that got one has nothing to say about it;
//   * no stats word at all: the program's own exit code and no line about a report, so the reading
//     does not reach a run that asked for nothing.
// The writable run also walks the path that drops the statistics on their way out, which clears the
// counter pointer: a pointer cleared only on the failing path would dangle here and show up as a
// crash or a wrong `executed` count rather than as this case's own failure.
import { spawnSync } from '../../scripts/lib/child-process.mjs'
import fs from 'node:fs'
import os from 'node:os'
import path from 'node:path'
import { fileURLToPath } from 'node:url'

const HERE = path.dirname(fileURLToPath(import.meta.url))
const ROOT = path.resolve(HERE, '..', '..')
const HOME = process.env.CAMEL_HOME || path.join(ROOT, 'out', 'latest')
const CAMEL = path.join(HOME, 'bin', process.platform === 'win32' ? 'camel.exe' : 'camel')
const SCRATCH = process.env.CAMEL_TEST_TMPDIR || os.tmpdir()

let checks = 0
let failed = 0

function check(name, ok, detail) {
    checks++
    if (ok) {
        console.log(`ok    ${name}`)
    } else {
        failed++
        console.log(`FAIL  ${name}${detail ? `: ${detail}` : ''}`)
    }
}

const work = fs.mkdtempSync(path.join(SCRATCH, 'fvm-stats-write-'))
const program = path.join(work, 'hello.cml')
fs.writeFileSync(program, 'func main() => int { return 0 }\n')
const exitProgram = path.join(work, 'exit3.cml')
fs.writeFileSync(
    exitProgram,
    "import { exit } from process\n\nfunc main() sync {\n    println('before')\n    exit(3)\n}\n",
)

function run(which, statsPath) {
    const args = [which, 'std::fvm']
    if (statsPath) args.push(`stats=${statsPath}`)
    const child = spawnSync(CAMEL, args, {
        cwd: work,
        encoding: 'utf8',
        timeout: 120000,
        env: { ...process.env, CAMEL_HOME: HOME },
    })
    const stdout = child.stdout || ''
    const stderr = child.stderr || ''
    return { status: child.status, stdout, stderr }
}

const NAMES_PATH = 'cannot append the VM statistics to'
const PASS_FAILURE = 'failed with an internal error'
const NOTHING_ABOUT_A_REPORT = (stderr) => !stderr.includes(NAMES_PATH) && !stderr.includes('statistics')

const missing = path.join(work, 'no-such-directory', 'stats.json')
let reading = run(program, missing)
// The lines are the reading, not decorations: a re-read of this run has what standard error said,
// which the runner's summary does not carry for a case that passed.
console.log(
    `group1(rc=${reading.status} has_the_path_line=${reading.stderr.includes(NAMES_PATH) ? 1 : 0}` +
        ` has_a_pass_failure=${reading.stderr.includes(PASS_FAILURE) ? 1 : 0}` +
        ` file_exists=${fs.existsSync(missing) ? 1 : 0})`,
)
check("a report that cannot be written keeps the run's own exit code", reading.status === 0, `exit ${reading.status}`)
check(
    'the failure names the path it could not write',
    reading.stderr.includes(NAMES_PATH),
    reading.stderr.slice(-500),
)
check(
    'the failure is a line about the report and not a pass that failed',
    reading.stderr.includes(NAMES_PATH) && !reading.stderr.includes(PASS_FAILURE),
    reading.stderr.slice(-500),
)
check('the file the run was asked for is not there', !fs.existsSync(missing))

const missingForExit = path.join(work, 'no-such-directory-either', 'stats.json')
reading = run(exitProgram, missingForExit)
console.log(
    `group1_exit(rc=${reading.status} stdout=${JSON.stringify(reading.stdout)}` +
        ` file_exists=${fs.existsSync(missingForExit) ? 1 : 0})`,
)
check('a program that leaves with a code of its own still leaves with it', reading.status === 3, `exit ${reading.status}`)
check(
    "the program's own output is written before it leaves",
    reading.stdout === 'before\n',
    JSON.stringify(reading.stdout),
)

const writable = path.join(work, 'stats.json')
reading = run(program, writable)
console.log(
    `group2(rc=${reading.status} file_exists=${fs.existsSync(writable) ? 1 : 0}` +
        ` says_nothing_about_it=${NOTHING_ABOUT_A_REPORT(reading.stderr) ? 1 : 0})`,
)
check('a run that can write the report keeps its own exit code', reading.status === 0, `exit ${reading.status}`)
check('the report is there', fs.existsSync(writable))
check('a run that can write the report says nothing about it', NOTHING_ABOUT_A_REPORT(reading.stderr), reading.stderr.slice(-500))

reading = run(program, null)
console.log(`group3(rc=${reading.status} says_nothing_about_it=${NOTHING_ABOUT_A_REPORT(reading.stderr) ? 1 : 0})`)
check('a run that asked for no report keeps its own exit code', reading.status === 0, `exit ${reading.status}`)
check('a run that asked for no report says nothing about one', NOTHING_ABOUT_A_REPORT(reading.stderr), reading.stderr.slice(-400))

fs.rmSync(work, { recursive: true, force: true })
console.log(`fvm-stats-write: ${checks} checks, ${failed} failed`)
process.exit(failed === 0 ? 0 : 1)