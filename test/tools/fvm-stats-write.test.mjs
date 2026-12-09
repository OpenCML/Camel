// Copyright (c) the OpenCML Organization
// SPDX-License-Identifier: MIT

// `std::fvm stats="file"` names a report, so the report is part of what the run was asked to do:
// a run that cannot write it has not done what it was asked, and a script reading only the exit
// code must not hear "success" about a file that is not there. Three readings, on one program:
//   * a path inside a directory that does not exist: exit 1, the line naming the path, a line
//     saying the report could not be written, and no file;
//   * a writable path: the program's own exit code, the file present, and the line that says how
//     many lines were appended -- the number is checked against the file's own newlines, because a
//     count of what the writer believed it wrote is the number this case exists to distrust;
//   * no stats word at all: the program's own exit code and no line about a report, so the change
//     does not reach a run that asked for nothing.
// The writable case also walks the success path, which clears the counter pointer before it drops
// the statistics: a pointer cleared only on the failing path would dangle here and show up as a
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

function run(statsPath) {
    const args = [program, 'std::fvm']
    if (statsPath) args.push(`stats=${statsPath}`)
    const child = spawnSync(CAMEL, args, {
        cwd: work,
        encoding: 'utf8',
        timeout: 120000,
        env: { ...process.env, CAMEL_HOME: HOME },
    })
    return { status: child.status, out: `${child.stdout || ''}${child.stderr || ''}` }
}

const missing = path.join(work, 'no-such-directory', 'stats.json')
let reading = run(missing)
// The line is the reading, not a decoration: a re-read of this run has the numbers it decided on,
// which the runner's summary does not carry for a case that passed.
console.log(
    `group1(rc=${reading.status} has_stderr_a=${reading.out.includes('cannot append the VM statistics to') ? 1 : 0}` +
        ` has_stderr_b=${reading.out.includes('the report could not be written') ? 1 : 0}` +
        ` file_exists=${fs.existsSync(missing) ? 1 : 0})`,
)
check('a report that cannot be written fails the run', reading.status === 1, `exit ${reading.status}`)
check('the failure names the path it could not write',
    reading.out.includes('cannot append the VM statistics to'), reading.out.slice(-500))
check('the failure says the report was not written',
    reading.out.includes('the report could not be written'), reading.out.slice(-500))
check('the file the run was asked for is not there', !fs.existsSync(missing))

const writable = path.join(work, 'stats.json')
reading = run(writable)
check('a run that can write the report keeps its own exit code', reading.status === 0, `exit ${reading.status}`)
check('the report is there', fs.existsSync(writable))
const text = fs.existsSync(writable) ? fs.readFileSync(writable, 'utf8') : ''
const newlines = (text.match(/\n/g) || []).length
const said = /appended (\d+) lines? of VM statistics to /.exec(reading.out)
console.log(
    `group2(rc=${reading.status} file_exists=${fs.existsSync(writable) ? 1 : 0} lines_in_file=${newlines}` +
        ` said_appended=${said ? Number(said[1]) : -1})`,
)
check('the run says how many lines it appended', Boolean(said), reading.out.slice(-500))
check('the count it says is the file\'s own count',
    said ? Number(said[1]) === newlines : false,
    said ? `said ${said[1]}, the file has ${newlines} newlines` : 'no count in the output')

reading = run(null)
console.log(
    `group3(rc=${reading.status} has_that_line=${/appended \d+ lines? of VM statistics|the report could not be written/.test(reading.out) ? 1 : 0})`,
)
check('a run that asked for no report keeps its own exit code', reading.status === 0, `exit ${reading.status}`)
check('a run that asked for no report says nothing about one',
    !/appended \d+ lines? of VM statistics|the report could not be written/.test(reading.out),
    reading.out.slice(-400))

fs.rmSync(work, { recursive: true, force: true })
console.log(`fvm-stats-write: ${checks} checks, ${failed} failed`)
process.exit(failed === 0 ? 0 : 1)