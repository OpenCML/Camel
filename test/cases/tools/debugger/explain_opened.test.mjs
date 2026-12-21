// The debugger opens attribution for the run it starts: a program whose `run` does not write
// `explain: true` still leaves a record, and the program's own print, the debugger's `explain`
// and its `why_not` all read it. The same fixture run directly is the control: no debugger, no
// record, the same program prints its ordinary value and the library's `NoAttribution` answer.

import fs from 'node:fs'
import path from 'node:path'
import { spawnSync } from 'node:child_process'
import { runTest, check, checkEq, fixture, lineOf, REPO_ROOT } from '../../../tools/debugger/client.mjs'

const FILE = fixture('explain_opened.cml')
const CAMEL = path.join(
    process.env.CAMEL_HOME || path.join(REPO_ROOT, 'out', 'latest'),
    'bin',
    process.platform === 'win32' ? 'camel.exe' : 'camel',
)
const stripAnsi = (text) => (text || '').replace(/\x1b\[[0-9;]*m/g, '')

await runTest(async (t) => {
    // A direct run: the program does not ask for attribution, so there is none to read.
    const scratch = t.dir()
    const directFile = path.join(scratch, 'explain_opened.cml')
    fs.copyFileSync(FILE, directFile)
    const direct = spawnSync(CAMEL, [directFile, 'std::nvm'], {
        cwd: scratch,
        env: { ...process.env, CAMEL_HOME: path.dirname(path.dirname(CAMEL)) },
        encoding: 'utf8',
        timeout: 120000,
    })
    const directOut = stripAnsi(direct.stdout)
    check(direct.status === 0, 'the program without the debugger exits 0', direct.stderr || direct.error?.message)
    check(/NoAttribution/.test(directOut), 'without the debugger the run keeps no attribution', directOut)
    check(/the run was made without attribution/.test(directOut), 'the library names the missing request', directOut)
    check(!/by zero_to_one/.test(directOut) && !/chain %/.test(directOut), 'without the debugger no chain is printed', directOut)
    check(/^5$/m.test(directOut), 'the program still prints its ordinary value', directOut)

    const stop = lineOf(FILE, 'mark:stop')
    const repl = await t.repl()

    check(/^Loaded: .*explain_opened\.cml \(task \d+\)\.$/m.test(await repl.command(`file ${FILE}`)), 'the file is loaded')
    check(
        new RegExp(`^Breakpoint \\d+ at explain_opened\\.cml:${stop}$`, 'm').test(await repl.command(`break ${stop}`)),
        'a breakpoint where the run has a record',
    )

    // The debugger starts the run: the program's own explain/why_not now read the opened record.
    const runOut = await repl.command('run std::nvm')
    const libChain = (runOut || '').match(/^chain (%\d+).*?~> (%\d+).*?: 1 rewrite$/m)
    check(libChain, 'the debugged program prints the chain of the record the debugger opened', runOut)
    check(/by zero_to_one/.test(runOut || ''), 'the program names the rule that fired', runOut)
    const libReason = (runOut || '').match(/^`mul_zero` did not fire at (.*)$/m)
    check(libReason, 'the program answers why_not from the opened record', runOut)
    check(
        new RegExp(`^Stopped \\(breakpoint\\) in show.*explain_opened\\.cml:${stop}:`, 'm').test(runOut || ''),
        'the program stops where the record can be read',
        runOut,
    )

    // The debugger commands read the same record as the program did.
    const chain = await repl.command('explain r before after')
    const gotChain = (chain || '').match(/chain (%\d+).*?~> (%\d+).*?: 1 rewrite/)
    check(gotChain, 'explain printed a chain', chain)
    checkEq(gotChain?.slice(1, 3), libChain?.slice(1, 3), 'explain names the same two values the program named')
    check(/by zero_to_one/.test(chain || ''), 'explain names the rule that fired', chain)

    const why = await repl.command('why_not r failing other')
    check(/why_not: `mul_zero` did not fire at /.test(why || ''), 'why_not names the rule', why)
    check((why || '').includes((libReason?.[1] || '').trim()), 'why_not gives the reason the program gave', why)

    check(/^Program finished: completed \(exit code 0\)\.$/m.test(await repl.command('continue')), 'the program finishes')
    checkEq((await repl.quit())?.code, 0, 'quit ends the REPL with exit code 0')
})