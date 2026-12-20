// How the debugger maps an instruction's pc to a node of the graph it runs in, read from the one
// line a run ends with (`DBG_INDEX {json}` on the console channel): the three routes, and the two
// different reasons a pc writes no node's value.
//
// The route matters because a frame slot is not a route. Two nodes of one graph can own one slot,
// so an answer taken from the slot alone would name another node's value as this instruction's --
// silently, and with a value the program never had in that slot. An instruction whose origin names
// no node of the running graph answers "not found" instead, and an instruction that names no place
// at all answers that; both are answers, and neither is "nothing".

import fs from 'node:fs'
import path from 'node:path'
import { runTest, check, checkEq, fixture } from '../../../tools/debugger/client.mjs'

const CALLS = fixture('calls.cml')
const VALUES = fixture('values.cml')

/** The counts of the run's `DBG_INDEX` line, or null when the run printed no line or several. */
function indexCounts(text) {
    const lines = (text || '').split('\n').filter((l) => l.startsWith('DBG_INDEX '))
    if (lines.length !== 1) {
        return null
    }
    try {
        return JSON.parse(lines[0].slice('DBG_INDEX '.length))
    } catch {
        return null
    }
}

await runTest(async (t) => {
    // The compiler's module cache writes `__cmc__` beside each imported module. Run a copy of
    // the fixture and its imports from the test's scratch directory, so no cache lands in the checkout.
    const namesDir = t.dir()
    for (const name of ['names.cml', 'names_lib.cml', 'names_other.cml']) {
        fs.copyFileSync(fixture(name), path.join(namesDir, name))
    }
    const NAMES = path.join(namesDir, 'names.cml')
    // A program read as it is written, one whose instructions are partly nameless (`names.cml` has
    // library code of its own), and one the optimiser rewrote. `required` names a count that the
    // run has to have for its own reason: the tests below are about the relations, not numbers
    // that a change of the back end's instruction set would move.
    const runs = [
        { what: 'calls.cml by std::fvm', file: CALLS, passes: ['std::fvm'], named: 0 },
        { what: 'names.cml by std::fvm', file: NAMES, passes: ['std::fvm'], nameless: true },
        { what: 'values.cml by std::opt std::fvm', file: VALUES, passes: ['std::opt', 'std::fvm'], named: 0 },
    ]
    for (const run of runs) {
        const on = (text) => `${run.what}: ${text}`
        const dap = await t.dap()
        const launched = await dap.launch(run.file, { passes: run.passes })
        check(launched.initialize.success && launched.launch.success, on('the session starts'), launched)

        const exited = await dap.waitEvent('exited')
        checkEq(exited?.body?.exitCode, 0, on('the program ends'))
        const console = dap.outputOf('console')
        const counts = indexCounts(console)
        check(counts !== null, on('the run ends with one DBG_INDEX line'), console)
        if (counts !== null) {
            checkEq(
                counts.pcs,
                counts.byOrigin + counts.notFound + counts.noOrigin,
                on('every pc the mapping was asked about has one route'),
            )
            checkEq(
                counts.byOrigin,
                counts.valueNode + counts.otherPc,
                on('and a pc that finds its node says whether it writes the node value'),
            )
            check(counts.byOrigin > 0, on('nodes are found by the origin of their instruction'), counts)
            check(counts.valueNode > 0, on('and most are the pc the node runs as'), counts)
            // An instruction and its node are removed together by a pass, so a program that runs
            // has no instruction left whose origin names a node of the graph no more. The count
            // exists to be read when that changes, not to be ignored.
            checkEq(counts.notFound, 0, on('no instruction is left behind by the node that was removed'), counts)
            if (run.nameless) {
                // The instructions of the library code that names no place of the source: they are
                // the ones a lookup could only have answered from the frame slot they write.
                check(counts.noOrigin >= 1, on('an instruction that names no place answers so'), counts)
            } else {
                checkEq(counts.noOrigin, 0, on('every instruction names a place of the source'), counts)
            }
            if (run.file === CALLS) {
                // A stop at a node that is not the pc's own value: it can stop here and still not
                // be the instruction that makes the value -- which is not "not found".
                check(counts.otherPc >= 1, on('a pc that stops at a node without writing its value says so'), counts)
            }
        }
        await dap.stop()
    }
})