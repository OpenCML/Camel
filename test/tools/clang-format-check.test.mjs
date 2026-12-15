// Copyright (c) the OpenCML Organization
// SPDX-License-Identifier: MIT

// `formatWithPin` in check mode: it judges the changed lines with `--dry-run -Werror`, writes nothing,
// and answers with the files the formatter would rewrite -- or null when no pinned formatter is here,
// because "could not judge" is not "nothing to rewrite". The formatter is a stand-in script that
// reports its version, and in a dry run fails for a file that holds two spaces in a row.
import fs from 'node:fs'
import os from 'node:os'
import path from 'node:path'
import { formatWithPin } from '../../scripts/clang-format-pin.js'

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

const dir = fs.mkdtempSync(path.join(os.tmpdir(), 'clang-format-check-'))
const script = path.join(dir, 'fake-clang-format.mjs')
fs.writeFileSync(
    script,
    [
        "const args = process.argv.slice(2)",
        "if (args.includes('--version')) { console.log('clang-format version 22.1.0'); process.exit(0) }",
        "const file = args[args.length - 1]",
        "if (args.includes('-i')) { require('fs').appendFileSync(file, '// formatted\\n'); process.exit(0) }",
        "if (args.includes('--dry-run')) process.exit((await import('node:fs')).readFileSync(file, 'utf8').includes('  ') ? 1 : 0)",
        'process.exit(0)',
    ]
        .join('\n')
        .replace("require('fs')", "(await import('node:fs'))"),
)
const bin =
    process.platform === 'win32'
        ? (() => {
              const wrapper = path.join(dir, 'fake-clang-format.cmd')
              fs.writeFileSync(wrapper, `@"${process.execPath}" "${script}" %*\r\n`)
              return wrapper
          })()
        : (() => {
              const wrapper = path.join(dir, 'fake-clang-format')
              fs.writeFileSync(wrapper, `#!/bin/sh\nexec "${process.execPath}" "${script}" "$@"\n`, { mode: 0o755 })
              return wrapper
          })()

const clean = path.join(dir, 'clean.cpp')
const unformatted = path.join(dir, 'unformatted.cpp')
fs.writeFileSync(clean, 'int a;\n')
fs.writeFileSync(unformatted, 'int  b ;\n')
const rangesOf = () => [[1, 1]]
const quiet = { log: () => {}, logError: () => {} }

const judged = formatWithPin([clean, unformatted], { bin, pin: 22, rangesOf, check: true, ...quiet })
check('check mode names the file the formatter would rewrite, and only that one', Array.isArray(judged) && judged.length === 1 && judged[0] === unformatted, JSON.stringify(judged))
check('check mode writes nothing', fs.readFileSync(clean, 'utf8') === 'int a;\n' && fs.readFileSync(unformatted, 'utf8') === 'int  b ;\n')

const wrongPin = formatWithPin([clean], { bin, pin: 19, rangesOf, check: true, ...quiet })
check('with no formatter of the pinned major, check mode answers null, not an empty list', wrongPin === null, JSON.stringify(wrongPin))

// The file names are the judged tree's, relative to it: the answer must not depend on where the
// caller stands. A same-named file in the caller's directory is formatted and must not be read.
const elsewhere = fs.mkdtempSync(path.join(os.tmpdir(), 'clang-format-check-cwd-'))
fs.writeFileSync(path.join(elsewhere, 'unformatted.cpp'), 'int b;\n')
const callerDir = process.cwd()
process.chdir(elsewhere)
const relative = formatWithPin(['unformatted.cpp'], { bin, pin: 22, rangesOf, check: true, cwd: dir, ...quiet })
process.chdir(callerDir)
fs.rmSync(elsewhere, { recursive: true, force: true })
check('a relative name is judged in the tree named by cwd, not in the directory the caller stands in', Array.isArray(relative) && relative.length === 1, JSON.stringify(relative))

const written = formatWithPin([unformatted], { bin, pin: 22, rangesOf, ...quiet })
check('without check the formatter still rewrites in place', written === true && fs.readFileSync(unformatted, 'utf8').includes('// formatted'))

fs.rmSync(dir, { recursive: true, force: true })
console.log(`clang-format-check: ${checks} checks, ${failed} failed`)
process.exit(failed === 0 ? 0 : 1)
