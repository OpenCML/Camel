// The pair reading of `map_chunks.cml` and the same program at twice the size, for the two grain
// entries of `handoff.plan.toml`.
//
// The granularity rule counts the scopes that are worth a dispatch. A scope whose work is a
// repetition's round is measured as the round's own work and is never handed out, however many
// rounds the repetition runs; the scopes `main` holds a call in are handed out, because the cost of
// a call is the callee's and not the item count. So the same program with twice the elements must
// ask the rule about twice as often and be handed out **the same number of times**. That equality
// is the assertion, and it is why this entry writes no bound down: a number written here would move
// the day the case grows, while the point is that the count does not move with the round count.
//
// A plan entry is one run, so the second run is this script's work, taken from the executable and
// arguments the runner ran for this case (`payload.command`), the way
// `test/plans/feat/format/verify/comments_kept.mjs` re-runs the formatter. Both readings come from
// the same binary, so the pair differs in the case alone.
import { spawnSync } from 'node:child_process'
import fs from 'node:fs'

const payload = JSON.parse(fs.readFileSync(process.argv[2], 'utf8'))

const fail = (message) => {
    throw new Error(`${payload.test_name}: ${message}`)
}
const assert = (condition, message) => {
    if (!condition) fail(message)
}

const GRAIN = /\[taskflow\] grain: asked=(\d+) taken=(\d+) in_place=(\d+) forced=(\d+) workers=(\d+)/

// One reading, or null where the build keeps no counts: the two prints that say so are the ones the
// entries quoted before this pair existed (`not recorded: ...`, `kept only by a profile build`), and
// a build that keeps no counts has nothing to compare.
const reading = (stderr, what) => {
    const refused = stderr.includes('not recorded: ') && stderr.includes('kept only by a profile build')
    const counted = /\[taskflow\] grain: asked=/.test(stderr)
    assert(counted !== refused, `${what}: the run gave both readings or neither: refused=${refused} counted=${counted}`)
    if (!counted) return null
    const m = GRAIN.exec(stderr)
    assert(m !== null, `${what}: no grain line: ${stderr}`)
    return { asked: Number(m[1]), taken: Number(m[2]), inPlace: Number(m[3]), forced: Number(m[4]), workers: Number(m[5]) }
}

const ledger = (r, what) => {
    assert(r.forced === 0, `${what}: forced=${r.forced}, but fanout_all was not asked for`)
    assert(
        r.taken + r.inPlace + r.forced === r.asked,
        `${what}: taken+in_place+forced=${r.taken + r.inPlace + r.forced} but asked=${r.asked}: the three answers are one answer each`
    )
}

const near = reading(payload.normalized.stderr, 'this entry\'s run')
if (near !== null) {
    // The width the entry asked for, read off its own command line: the pair is one program at two
    // widths, never two widths at once.
    const words = payload.command.split(/\s+/).filter(Boolean)
    const widthAt = words.indexOf('-t')
    assert(widthAt > 0 && /^\d+$/.test(words[widthAt + 1] || ''), `no -t <width> in the command line: ${payload.command}`)
    const width = Number(words[widthAt + 1])
    assert(near.workers === width, `${near.workers} worker(s), not the ${width} the run was given`)
    assert(
        near.asked >= 1000,
        `asked=${near.asked}: the element loop is not what reached the question, and this program asks about six hundred thousand times`
    )
    ledger(near, 'this entry\'s run')

    // The other half of the pair: everything from the command line but the case, which is the same
    // file with twice the elements.
    const caseAt = words.findIndex((w) => /\.cml$/.test(w))
    assert(caseAt > 0, `the command line does not hold the case it ran: ${payload.command}`)
    const ran = words[caseAt]
    const base = ran.split(/[\\/]/).pop()
    assert(
        base === payload.case_path.split(/[\\/]/).pop(),
        `the command line ran ${ran}, which is not the case the entry names (${payload.case_path})`
    )
    assert(/_double\.cml$/.test(ran) === false, `this entry runs the doubled half itself: ${ran}`)
    const args = words.slice(1)
    args[caseAt - 1] = ran.replace(/\.cml$/, '_double.cml')
    const far = spawnSync(words[0], args, { encoding: 'utf8', cwd: payload.repo_root, timeout: 300000 })
    assert(far.error === undefined, `the doubled run did not start: ${far.error && far.error.message}`)
    assert(far.status === 0, `the doubled run exited ${far.status}: ${String(far.stderr || '').slice(-2000)}`)
    const twice = reading(String(far.stderr || ''), 'the same program at twice the size')
    assert(twice !== null, 'the doubled run kept no counts while this run did')
    ledger(twice, 'the same program at twice the size')
    assert(twice.workers === width, `${twice.workers} worker(s) in the doubled run, not the ${width}`)

    // The size actually moved, or the equality below says nothing: twice the elements, and a
    // recursion whose total activation count grows a little faster than its element count (the
    // collatz map reaches larger numbers, and each of them takes more steps), so the window is a
    // window and not a two.
    const ratio = twice.asked / near.asked
    assert(
        ratio >= 1.9 && ratio <= 2.3,
        `asked ${near.asked} -> ${twice.asked} (x${ratio.toFixed(3)}): the doubled program did not ask about twice as often, so an equal taken says nothing`
    )
    assert(
        twice.taken === near.taken,
        `taken=${near.taken} at ${near.asked} asks and taken=${twice.taken} at ${twice.asked}: the number of dispatches moved with the round count`
    )
    console.log(
        `taken=${near.taken} at ${near.asked} asks and taken=${twice.taken} at ${twice.asked} (x${ratio.toFixed(3)}): the count does not move with the round count`
    )
}