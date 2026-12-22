// The pair reading of `map_chunks.cml` and the same program at twice the size, for the two grain
// entries of `handoff.plan.toml`.
//
// A graph with more than one worker runs on the threaded bytecode image: region chains are offered
// to the work pool as tokens, not as Taskflow scopes, so no graph reaches the granularity rule. The
// line is still written in a profile build and reads zero in every field that counts scopes. The
// pair at twice the size reads the same zeros, so the absence of Taskflow scopes does not move with
// the round count; `workers` still names the width the run was given.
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

const GRAIN = /\[taskflow\] grain: asked=(\d+) taken=(\d+) in_place=(\d+) forced=(\d+) workers=(\d+) mask=(\d+) each_asked=(\d+) each_taken=(\d+) each_split=(\d+)/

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
    return {
        asked: Number(m[1]),
        taken: Number(m[2]),
        inPlace: Number(m[3]),
        forced: Number(m[4]),
        workers: Number(m[5]),
        eachAsked: Number(m[7]),
        eachTaken: Number(m[8]),
        eachSplit: Number(m[9])
    }
}

const ledger = (r, what, width) => {
    assert(r.forced === 0, `${what}: forced=${r.forced}, but fanout_all was not asked for`)
    assert(
        r.taken + r.inPlace + r.forced === r.asked,
        `${what}: taken+in_place+forced=${r.taken + r.inPlace + r.forced} but asked=${r.asked}: the three answers are one answer each`
    )
    // The repetition counters are the new path's own: a program with an `each` asks at least once
    // in every build, and on a pool with more than one worker a range is actually taken by another
    // thread (eachTaken > 0); its split was counted before the take. One worker takes nothing.
    assert(r.eachAsked > 0, `${what}: each_asked=${r.eachAsked}, expected the program's repetitions to be asked about`)
    if (width === 1) {
        assert(r.eachTaken === 0, `${what}: each_taken=${r.eachTaken} on one worker, expected no range to be taken`)
        assert(r.eachSplit === 0, `${what}: each_split=${r.eachSplit} on one worker, expected no range to be split`)
    } else {
        assert(r.eachTaken > 0, `${what}: each_taken=${r.eachTaken}, expected a range to be taken on a pool of ${width}`)
        assert(r.eachSplit >= r.eachTaken, `${what}: each_split=${r.eachSplit} is below each_taken=${r.eachTaken}: a taken range follows its split`)
    }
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
        near.asked === 0 && near.taken === 0 && near.inPlace === 0 && near.forced === 0,
        `the bytecode image replaced the Taskflow scopes, so every grain field is zero: asked=${near.asked} taken=${near.taken} in_place=${near.inPlace} forced=${near.forced}`
    )
    ledger(near, 'this entry\'s run', width)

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
    ledger(twice, 'the same program at twice the size', width)
    assert(twice.workers === width, `${twice.workers} worker(s) in the doubled run, not the ${width}`)

    assert(
        twice.asked === 0 && twice.taken === 0 && twice.inPlace === 0 && twice.forced === 0,
        `the doubled run also reads zeros: asked=${twice.asked} taken=${twice.taken} in_place=${twice.inPlace} forced=${twice.forced}`
    )
    console.log(
        `asked=${near.asked} taken=${near.taken} in_place=${near.inPlace} forced=${near.forced} at ${width} workers, and the same zeros at twice the elements: no Taskflow scope reached the granularity rule`
    )
}