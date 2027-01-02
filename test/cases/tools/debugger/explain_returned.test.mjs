// A stop after the last use of a formal and of a local in a sequential body: the last use has
// emptied their slots, so the debugger must say where they were last used instead of showing
// `null`. A true null that is still live stays `null`. Commands that need a value refuse a
// returned name by name, and neither refusal nor the check leaves the worker dead: the session
// stays paused and the later reads and `continue` still work.

import { runTest, check, fixture, lineOf } from '../../../tools/debugger/client.mjs'

const FILE = fixture('explain.cml')

await runTest(async (t) => {
    const stop = lineOf(FILE, 'mark:after')
    const beforeUse = lineOf(FILE, 'r->explain<before, after>', 2)
    const afterUse = lineOf(FILE, 'r->explain<afterLocal, after>')
    const whyUse = lineOf(FILE, 'r->why_not<failing, other>', 2)
    const afterLocalUse = afterUse
    const repl = await t.repl()

    check(/^Loaded: .*explain\.cml \(task \d+\)\.$/m.test(await repl.command(`file ${FILE}`)), 'the file is loaded')
    check(
        new RegExp(`^Breakpoint \\d+ at explain\\.cml:${stop}$`, 'm').test(await repl.command(`break ${stop}`)),
        'a breakpoint after the names were last used',
    )

    const runOut = await repl.command('run std::nvm')
    check(
        new RegExp(`^Stopped \\(breakpoint\\) in show.*explain\\.cml:${stop}:`, 'm').test(runOut || ''),
        'the program stops after the names were last used',
        runOut,
    )

    const returned = (name, type, line) =>
        new RegExp(`^${name}: ${type} = 已交还（最后一次使用在 .*explain\\.cml:${line}）$`, 'm')
    const localReturned = (name, type, line) =>
        new RegExp(`^  ${name}: ${type} = 已交还（最后一次使用在 .*explain\\.cml:${line}）$`, 'm')

    // Formals: a name the frame no longer holds says where it was last used, never `null`.
    const beforeOut = await repl.command('print before')
    check(returned('before', 'Node', beforeUse).test(beforeOut || ''), 'a returned formal says where it was last used', beforeOut)
    const afterOut = await repl.command('print after')
    check(returned('after', 'Node', afterUse).test(afterOut || ''), 'the other returned formal says so as well', afterOut)
    const rOut = await repl.command('print r')
    check(
        new RegExp(`^r: .* = 已交还（最后一次使用在 .*explain\\.cml:${afterUse}）$`, 'm').test(rOut || ''),
        'a returned run says where it was last used',
        rOut,
    )

    // A local: the same rule as a formal, not a separate display.
    const localOut = await repl.command('print afterLocal')
    check(
        returned('afterLocal', 'Node', afterLocalUse).test(localOut || ''),
        'a returned local says where it was last used',
        localOut,
    )

    // A live true null is still a value, not the returned marker.
    const nullOut = await repl.command('print nullable')
    check(/^nullable: .* = null$/m.test(nullOut || ''), 'a live true null is shown as null', nullOut)

    // locals shows the same marker for formals and locals, and the true null as a value.
    const locals = await repl.command('locals')
    check(localReturned('before', 'Node', beforeUse).test(locals || ''), 'locals marks the returned formal', locals)
    check(localReturned('afterLocal', 'Node', afterLocalUse).test(locals || ''), 'locals marks the returned local', locals)
    check(/^  nullable: .* = null$/m.test(locals || ''), 'locals keeps the live true null', locals)

    // A command that needs the value refuses the returned name, says where it was last used, and
    // returns to the same stop rather than ending the worker.
    const refused = await repl.command('explain r before after')
    check(
        new RegExp(
            `explain\\.cml:${stop}:\\d+: 'before' 已交还（最后一次使用在 .*explain\\.cml:${beforeUse}）$`,
            'm',
        ).test(refused || ''),
        'explain refuses a returned argument by name and last use',
        refused,
    )
    check(!/Target unreachable|worker exited|process exited/i.test(refused || ''), 'the refused command leaves the worker alive', refused)

    const allRefused = await repl.command('explain r')
    check(
        new RegExp(`explain\\.cml:${stop}:\\d+: 'r' 已交还（最后一次使用在 .*explain\\.cml:${afterUse}）$`, 'm').test(
            allRefused || '',
        ),
        'another command that reads a returned name refuses it too',
        allRefused,
    )

    // Still paused and usable after the refusals: reads, locals and a command that is not refused.
    const chainOut = await repl.command('print chain')
    check(/^chain: int = 0$/m.test(chainOut || ''), 'the session still reads a live local', chainOut)
    check(
        new RegExp(
            `explain\\.cml:${stop}:\\d+: 'failing' 已交还（最后一次使用在 .*explain\\.cml:${whyUse}）$`,
            'm',
        ).test((await repl.command('why_not r failing other')) || ''),
        'why_not refuses a returned argument by name and last use',
    )
    check(
        localReturned('before', 'Node', beforeUse).test((await repl.command('locals')) || ''),
        'locals still works after the refusals',
    )

    check(
        /^Program finished: completed \(exit code 0\)\.$/m.test((await repl.command('continue')) || ''),
        'and the program still finishes',
    )
    check((await repl.quit())?.code === 0, 'quit ends the REPL with exit code 0')
})