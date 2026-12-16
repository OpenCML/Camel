#!/usr/bin/env node
/**
 * `camel-cpp` translates a program without running it.
 *
 * The tool asks `camel` for C++ with `std::cpp`, which prints the source and hands the graph on.
 * Without `std::nop` the automatic `std::run` follows, so the program runs while it is being
 * translated and its stdout lands after the generated C++, which then fails to compile. The
 * reading below is end to end on the installed tool:
 *
 *   * a program that prints 832040 is copied to a scratch directory (`camel-cpp` writes its
 *     `.cpp` and executable beside the output path, and the copied entry keeps the tree clean);
 *   * the tool must exit 0 and leave a `.cpp` that compiles, with no standalone `832040` line in
 *     it -- that line would be the output of a translation-time run;
 *   * running the executable built from that `.cpp` must print exactly `832040` once, so the
 *     output comes from the program, not from translation and not twice.
 *
 * Usage: node translate_only.mjs [--camel <path>] (`--camel` is passed by the plan; without it the
 * tree's `out/latest/bin/camel` is used and `camel-cpp` is taken from the same directory, which is
 * where the build collects the tools).
 */
import { spawnSync } from 'node:child_process'
import fs from 'node:fs'
import os from 'node:os'
import path from 'node:path'
import url from 'node:url'
import { takeCamel } from '../../../tools/camel-arg.mjs'

function usage(message) {
    process.stderr.write(`translate_only.mjs: ${message}\n`)
    process.exit(2)
}

const HERE = path.dirname(url.fileURLToPath(import.meta.url))
const REPO_ROOT = path.resolve(HERE, '..', '..', '..', '..')
const { camel } = takeCamel(process.argv.slice(2), REPO_ROOT, usage)
if (!camel) {
    console.log('FAIL the camel executable was not given')
    process.exit(1)
}

const camelCpp = path.join(path.dirname(camel), `camel-cpp${path.extname(camel)}`)
if (!fs.existsSync(camelCpp)) {
    console.log(`FAIL no camel-cpp beside ${camel}: looked for ${camelCpp}`)
    process.exit(1)
}

const source = path.join(REPO_ROOT, 'test', 'cases', 'linear', 'load', 'fib.cml')
if (!fs.existsSync(source)) {
    console.log(`FAIL the source program is missing: ${source}`)
    process.exit(1)
}

const tmp = fs.mkdtempSync(path.join(process.env.CAMEL_TEST_TMPDIR || os.tmpdir(), 'camel-cpp-'))
const sourceCopy = path.join(tmp, 'fib.cml')
const executable = path.join(tmp, `fib${process.platform === 'win32' ? '.exe' : ''}`)
const cpp = path.join(tmp, 'fib.cpp')
const env = { ...process.env, CAMEL_HOME: path.resolve(path.dirname(camel), '..') }

try {
    fs.copyFileSync(source, sourceCopy)

    const translate = spawnSync(camelCpp, [sourceCopy, '-o', executable], {
        cwd: tmp,
        encoding: 'utf8',
        env,
    })
    if (translate.status !== 0) {
        console.log(
            `FAIL camel-cpp exited ${translate.status} on ${sourceCopy}\n` +
                `      stdout: ${JSON.stringify(translate.stdout)}\n` +
                `      stderr: ${JSON.stringify(translate.stderr)}`,
        )
        process.exit(1)
    }
    if (!fs.existsSync(cpp)) {
        console.log(`FAIL camel-cpp left no generated source at ${cpp}`)
        process.exit(1)
    }
    if (!fs.existsSync(executable)) {
        console.log(`FAIL camel-cpp left no executable at ${executable}`)
        process.exit(1)
    }

    const text = fs.readFileSync(cpp, 'utf8')
    if (text.split(/\r?\n/).includes('832040')) {
        console.log(
            'FAIL the generated .cpp holds the program output 832040 on a line of its own: ' +
                'the program ran during translation',
        )
        process.exit(1)
    }

    const run = spawnSync(executable, [], { cwd: tmp, encoding: 'utf8', env })
    if (run.status !== 0) {
        console.log(
            `FAIL the program built from the generated C++ exited ${run.status}\n` +
                `      stdout: ${JSON.stringify(run.stdout)}\n` +
                `      stderr: ${JSON.stringify(run.stderr)}`,
        )
        process.exit(1)
    }
    const output = (run.stdout || '').replace(/\r\n/g, '\n')
    if (output !== '832040\n') {
        console.log(
            `FAIL the program built from the generated C++ printed ${JSON.stringify(output)}, ` +
                'not exactly 832040 once',
        )
        process.exit(1)
    }

    console.log('PASS camel-cpp translated, built, and the generated program printed 832040 once')
} finally {
    fs.rmSync(tmp, { recursive: true, force: true })
}