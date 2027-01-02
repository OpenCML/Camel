// A stop after the last read of a value that two arms of a `sync` group share and before the
// group joins: the value is still held, so the debugger shows it in use, not as returned.

import { runTest, check, fixture, lineOf } from '../../../tools/debugger/client.mjs'

const FILE = fixture('explain_shared_live.cml')

await runTest(async (t) => {
    const stop = lineOf(FILE, 'mark:live')
    const repl = await t.repl()

    check(
        /^Loaded: .*explain_shared_live\.cml \(task \d+\)\.$/m.test(await repl.command(`file ${FILE}`)),
        'the file is loaded',
    )
    check(
        new RegExp(`^Breakpoint \\d+ at explain_shared_live\\.cml:${stop}$`, 'm').test(
            await repl.command(`break ${stop}`),
        ),
        'a breakpoint before the group joins',
    )

    const runOut = await repl.command('run std::nvm')
    check(
        new RegExp(
            `^Stopped \\(breakpoint\\) in shared.*explain_shared_live\\.cml:${stop}:`,
            'm',
        ).test(runOut || ''),
        'the program stops in the sync body before the group joins',
        runOut,
    )

    const xOut = await repl.command('print x')
    check(
        /^x: .* = \(1\) \[1\]$/m.test(xOut || ''),
        'a shared formal is still in use before the group joins',
        xOut,
    )
    check(!/已交还/.test(xOut || ''), 'the shared formal is not marked returned before the group joins', xOut)

    check(
        /^Program finished: completed \(exit code 0\)\.$/m.test((await repl.command('continue')) || ''),
        'and the program still finishes',
    )
    check((await repl.quit())?.code === 0, 'quit ends the REPL with exit code 0')
})
