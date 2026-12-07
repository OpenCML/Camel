// Copyright (c) the OpenCML Organization
// SPDX-License-Identifier: MIT

/*
 * Which merge made a plan red, asked in whichever direction the tree allows.
 *
 * Who wants the two directions to cross-check has to give a unit that can be judged first: a step
 * is only a step when it builds and the plan runs on it. Weaker than that, the plan never runs and
 * the step answers nothing (exit 7) -- and the two directions then reach different granularities,
 * because a merge inside a train can be reverted on its own but cannot be applied on its own when
 * the commits that complete it landed after it.
 *
 * Two rules for a unit, before anything else:
 *
 *   1. it must build: a merge that lands on a tree the compiler refuses is not a step, and the
 *      script says so and stops (exit 7) rather than calling the plan red there;
 *   2. the plan must run on it: a step whose reading has no `[SUMMARY]` was never measured, and a
 *      measurement that did not happen is not evidence either way. A line is a reading only when it
 *      carries the three cells and they add up -- `total`, `pass` and `fail` are all there,
 *      `total > 0`, and `pass + fail (+ skip)` is `total`. A line that fails that is `no reading`:
 *      it is neither green nor red, the step is measured once more, and a second `no reading` stops
 *      the series (exit 7) instead of being counted as green. Two such lines were taken for green
 *      in one night by a driver that read the exit code alone: a run that ended
 *      `state=build-not-made` (exit 4) because another run held the checkout -- it built nothing,
 *      ran no plan, and printed the cells as zeros -- and a run whose checker failed before the
 *      plan printed `total: 14, pass: 0, fail: 0, no token: 14`. Both look like "not red" and are
 *      in fact "not measured", which is the one verdict a bisect step must never be given;
 *   3. a harmless unit (`--harmless`) must have no ancestor relation to the units after it. When it
 *      contains one, `git merge` answers "Already up to date", that unit is never applied, and the
 *      series reads green because nothing was asked -- refused before anything is built (exit 8).
 *
 * Two directions, one judge (the plan's own exit code):
 *
 *   * `--revert` (default): the tree is already red. Revert its merges one at a time from the tip
 *     until the plan goes green; the revert that does it names the merge. One build per step, and
 *     no hand resolution unless a merge conflicts -- which is why this direction is the cheaper
 *     one, and why `--before` exists: a merge cannot be reverted under the commits built on top of
 *     it, so those are undone first, newest first.
 *   * `--forward`: a sha that is green. Merge the candidates one at a time, in the order given, and
 *     the first merge that turns the plan red names the culprit. This is the direction that also
 *     says whether the red needs one lane or two (a tree that stays green until the last merge was
 *     red because of the pair, and this mode says so instead of blaming the last one).
 *
 * The two directions do not always reach the same granularity. A merge inside a train can be
 * reverted on its own but cannot be applied on its own when the commits that complete it landed
 * after it: merging it into the green base lands on a tree that does not build, and the plan never
 * runs there. The forward series then has to name that unit with `--group` (the merge plus the
 * commits that complete it) or start from the train's tip, and the answer it gives is the unit it
 * was given -- which is a fact about the history, not about the plan.
 *
 * A reading only counts when it came from the tree the script thinks it measured. The wrapper
 * syncs the workstation tree to the host before it builds, so a stale host is repaired by the run
 * itself -- but the reading is checked afterwards: `git rev-parse HEAD` on the host must equal the
 * worktree's, and when it does not the step is refused (exit 5) with both shas printed, because a
 * number measured on another tree is exactly the false green this check exists for.
 *
 *   node scripts/bisect-merge.mjs --path D:/Projects/Camel-wt/h-guard --start 4fbdc4e3a \
 *        --plan test/plans/feat/consistency/runner.plan.toml
 *
 *   node scripts/bisect-merge.mjs --path D:/Projects/Camel-wt/h-guard --forward --start 77b962cc9 \
 *        --plan test/plans/feat/consistency/runner.plan.toml --merge 85664d056 --merge c697a08f6
 *
 *   * `--merge` may be repeated, in the order to try; without it the candidates are read from git
 *     (`--revert`: merges between the start and `--base`, newest first; `--forward`: merges in
 *     `--start..--base`, oldest first).
 *   * every step prints the plan's own `[SUMMARY]` line and its exit code, so the log says what was
 *     measured and not only what was concluded.
 *   * `--jobs` is the width the plan runs at; `--build-jobs` is the width the build runs at, `0` (the
 *     default) meaning "what the host's token pool hands this build". The two are separate numbers
 *     because a bisect step reads a handful of cases at `--jobs 1` while its build has the whole host
 *     to itself: a build capped by the plan's width compiled one file at a time on an empty machine.
 *   * exit 0: a culprit was found (or the tree answered "already green" / "already red, forward
 *     asks no question"); 3: a revert or merge conflicted and the series stops there; 4: the series
 *     finished without an answer; 5: a reading came from a tree that is not this one; 6: forward
 *     was asked of a red baseline; 7: a step got no reading twice, so the series stops without
 *     calling that step anything.
 */
import { spawnSync } from './lib/child-process.mjs'
import path from 'path'
import { fileURLToPath } from 'url'

/// The gate's one entry, resolved from this script's own location instead of from where the worktree
/// sits. `<tree>/../camel-remote.ps1` is a copy left over from before the machine-specific values moved
/// into `internal/tools/camel-gate.local.json`; it runs, it prints `[camel-remote]` lines, and the
/// reading it gives is about an install the tree never built (see `agents/test.md`, "闸门的入口只有一个文件").
const GATE_ENTRY = path.resolve(
    path.dirname(fileURLToPath(import.meta.url)),
    '..',
    'internal',
    'tools',
    'camel-remote.ps1'
)

function parseArgs(argv) {
    const args = {
        path: null,
        start: null,
        plan: null,
        base: 'origin/develop',
        branch: null,
        jobs: 1,
        buildJobs: 0,
        tier: 'fast',
        wrapper: null,
        host: '88zjwei',
        hostRoot: null,
        forward: false,
        printWrapper: false,
        merges: [],
        groups: [],
        harmless: [],
        before: [],
    }
    for (let i = 0; i < argv.length; i += 1) {
        const key = argv[i]
        const value = argv[i + 1]
        switch (key) {
            case '--path':
                args.path = value
                i += 1
                break
            case '--start':
                args.start = value
                i += 1
                break
            case '--plan':
                args.plan = value
                i += 1
                break
            case '--base':
                args.base = value
                i += 1
                break
            case '--branch':
                args.branch = value
                i += 1
                break
            case '--jobs':
                args.jobs = Number(value)
                i += 1
                break
            case '--build-jobs':
                args.buildJobs = Number(value)
                i += 1
                break
            case '--tier':
                args.tier = value
                i += 1
                break
            case '--wrapper':
                args.wrapper = value
                i += 1
                break
            case '--host':
                args.host = value
                i += 1
                break
            case '--host-root':
                args.hostRoot = value
                i += 1
                break
            case '--merge':
                args.merges.push(value)
                i += 1
                break
            case '--harmless':
                args.harmless.push(value)
                i += 1
                break
            case '--group':
                args.groups.push(value)
                i += 1
                break
            case '--before':
                args.before.push(value)
                i += 1
                break
            case '--forward':
                args.forward = true
                break
            case '--print-wrapper':
                // Prints the resolved wrapper and stops, before anything is built or pushed. This is
                // how the default is read back: a guard on the default that cannot print what it
                // resolved would be a guard nobody can falsify (see the case in test/).
                args.printWrapper = true
                break
            default:
                throw new Error(`unknown argument: ${key}`)
        }
    }
    for (const required of ['path', 'start', 'plan']) {
        if (args[required] === null) {
            throw new Error(`--${required} is required`)
        }
    }
    args.path = path.resolve(args.path)
    args.wrapper ??= GATE_ENTRY
    args.hostRoot ??= `$HOME/camel-work/${path.basename(args.path)}`
    args.branch ??= args.forward ? 'probe/bisect-forward' : 'probe/bisect-revert'
    return args
}

/// Runs one command in the worktree and returns its status and combined output.
function run(command, args, cwd) {
    const result = spawnSync(command, args, { cwd, encoding: 'utf8', maxBuffer: 256 * 1024 * 1024 })
    return {
        code: result.status ?? 1,
        output: `${result.stdout ?? ''}${result.stderr ?? ''}`,
    }
}

function git(args, cwd) {
    return run('git', args, cwd)
}

/// The plan's own summary line, which every step prints; `(no [SUMMARY])` when the run never got
/// that far (a build failure, a missing binary).
function summaryOf(output) {
    const lines = output.split(/\r?\n/).filter((line) => line.includes('[SUMMARY] total:'))
    return lines.length ? lines[lines.length - 1].trim() : '(no [SUMMARY])'
}

/// What one `[SUMMARY]` line says: `good`, `red`, or `no reading`.
///
/// The three cells have to be there and to add up -- that is the whole criterion, and it is the one
/// place a step's verdict is decided. A line that does not pass it says the plan was
/// not measured, and the two shapes that produced it in one night are named here rather than left
/// to the reader: `[SUMMARY] total: 14, pass: 0, fail: 0, no token: 14` is a run whose checker
/// failed before the plan (its exit code is the checker's, and a driver reading that as "not red"
/// calls an unmeasured step green); `state=build-not-made` (exit 4) is a run that never started
/// because another run held the checkout, and its cells are the same zeros.
///
/// `skip` arrives in two spellings -- `skip 3631` and `skip: 0` -- and it is optional: when the
/// line carries no skip cell, `pass + fail` has to be `total`. A `no token` cell means the runner
/// handed some cases no token, which is not a reading however the numbers add up.
export function readingOf(summary) {
    const line = summary.match(/^\[SUMMARY\] total: (\d+), pass: (\d+), fail: (\d+)/)
    if (!line) {
        return { verdict: 'no reading', why: 'no [SUMMARY] line, so the plan did not get far enough to be measured' }
    }
    const total = Number(line[1])
    const pass = Number(line[2])
    const fail = Number(line[3])
    const skipCell = summary.match(/(?:^|[,\s])skip(?::|\s)\s*(\d+)/)
    const skip = skipCell ? Number(skipCell[1]) : null
    const tokenCell = summary.match(/(?:^|[,\s])no token(?::|\s)\s*(\d+)/)
    const noToken = tokenCell ? Number(tokenCell[1]) : 0
    if (total === 0) {
        return { verdict: 'no reading', why: 'the plan listed no case, so nothing was measured', total, pass, fail }
    }
    if (noToken > 0) {
        return {
            verdict: 'no reading',
            why: `${noToken} case(s) got no token, so the summary counts no measurement of them`,
            total,
            pass,
            fail,
        }
    }
    const counted = pass + fail + (skip ?? 0)
    if (counted !== total) {
        return {
            verdict: 'no reading',
            why: `the cells do not add up (pass ${pass} + fail ${fail}${skip === null ? '' : ` + skip ${skip}`} = ${counted}, total ${total})`,
            total,
            pass,
            fail,
        }
    }
    return { verdict: fail === 0 ? 'good' : 'red', why: '', total, pass, fail }
}

/// The sha the host built from: the reading is taken on the host, so this is the tree it came from.
function hostHead(args) {
    const result = run(
        'ssh',
        ['-o', 'BatchMode=yes', args.host, `cd ${args.hostRoot} && git rev-parse HEAD`],
        args.path,
    )
    const sha = result.output.trim().split(/\s+/).pop()
    return { code: result.code, sha: sha ?? '' }
}

/// One measurement: the plan through the wrapper, built, one job -- and the tree it was measured on.
function measure(args, tag, label) {
    const result = run(
        'pwsh',
        [
            '-NoProfile',
            '-File',
            args.wrapper,
            '-Path',
            args.path,
            '-Plan',
            args.plan,
            '-Tier',
            args.tier,
            '-Jobs',
            String(args.jobs),
            '-BuildJobs',
            String(args.buildJobs),
        ],
        args.path,
    )
    const summary = summaryOf(result.output)
    const local = git(['rev-parse', 'HEAD'], args.path).output.trim()
    const host = hostHead(args)
    if (host.code !== 0 || host.sha !== local) {
        console.log(`${tag} ${label} exit=${result.code} ${summary}`)
        console.log(`[bisect] REFUSED: the reading came from another tree`)
        console.log(`[bisect]   worktree ${local}`)
        console.log(`[bisect]   host     ${host.sha === '' ? '(unreadable)' : host.sha}`)
        return { green: false, code: 5, summary, refused: true }
    }
    console.log(`${tag} ${label} exit=${result.code} ${summary} (tree ${local.slice(0, 9)})`)
    if (result.code !== 0 && /error:|BUILD_EXIT=1/.test(result.output)) {
        const failure = result.output
            .split(/\r?\n/)
            .filter((line) => /error:|BUILD_EXIT=1/.test(line))
            .slice(0, 3)
        for (const line of failure) {
            console.log(`[bisect]   build: ${line.trim()}`)
        }
    }
    const reading = readingOf(summary)
    // `green` is "the plan ran and said no failure", never "the exit code was zero": a run that
    // measured nothing is not green, and `revert` treats a green step as the culprit -- an unread
    // step there names the wrong merge.
    return { green: result.code === 0 && reading.verdict === 'good', code: result.code, summary, reading }
}

/// One measurement, and one more when the first got no reading.
///
/// The two shapes of "no reading" are not the same event twice: a held checkout is released when
/// the run holding it ends (the second run usually finds it free), and a checker that failed at a
/// commit is a property of that commit -- so the retry either reads the plan or says the same thing
/// about the same tree. A series that stopped on the first no-reading would report "not a step"
/// about a tree nobody looked at, and a series that counted it green would move the answer to the
/// other side of the step.
function measureWithRetry(args, tag, label) {
    const first = measure(args, tag, label)
    if (first.refused || first.reading.verdict !== 'no reading') {
        return first
    }
    console.log(`[bisect] no reading from this step: ${first.reading.why}`)
    console.log('[bisect]   measuring it again, once')
    return measure(args, `${tag} retry`, label)
}

/// The candidates the caller named, or the merges git knows about in the direction being asked.
function mergesOf(args) {
    if (args.merges.length) {
        return args.merges.map((merge) => {
            if (merge.includes(' ')) {
                return merge
            }
            const subject = git(['log', '-1', '--format=%s', merge], args.path).output.trim()
            return `${merge} ${subject}`
        })
    }
    const range = args.forward
        ? ['--merges', '--reverse', '--first-parent', `${args.start}..${args.base}`]
        : ['--merges', '--first-parent', args.start, '--not', args.base]
    const log = git(['log', ...range, '--format=%H%x09%s'], args.path)
    if (log.code !== 0) {
        throw new Error(`git log failed: ${log.output.trim()}`)
    }
    return log.output
        .split(/\r?\n/)
        .filter((line) => line.trim() !== '')
        .map((line) => {
            const [sha, ...subject] = line.split('\t')
            return `${sha} ${subject.join('\t')}`
        })
}

/// Reverts a plain commit that a merge cannot be reverted under: newest first, no hand resolution.
function revertBefore(args) {
    for (const commit of args.before) {
        const revert = git(['revert', '--no-edit', commit], args.path)
        if (revert.code !== 0) {
            git(['revert', '--abort'], args.path)
            console.log(`[bisect] before-revert ${commit} CONFLICTED`)
            console.log(`[bisect]   ${revert.output.split(/\r?\n/).slice(0, 4).join('\n[bisect]   ')}`)
            return 3
        }
        const head = git(['rev-parse', '--short', 'HEAD'], args.path).output.trim()
        const subject = git(['log', '-1', '--format=%s', commit], args.path).output.trim()
        console.log(`[bisect] before-revert ${commit} ${subject} -> ${head}`)
    }
    return 0
}

/// The series the caller asked for, and the one relation that makes it a wrong question.
function planSteps(args) {
    // A step is one unit of history: a single merge, or a group of commits the caller names
    // because the unit only builds once all of them are applied (a merge whose follow-up commits
    // land after it is such a unit). `--harmless` names units applied before the series, to prove
    // that an order does not change the answer.
    const steps = args.groups.length
        ? args.groups.map((group) => group.split(',').map((sha) => sha.trim()))
        : mergesOf(args).map((merge) => [merge.split(' ')[0]])
    if (args.harmless.length === 0) {
        return { steps }
    }
    // A harmless unit that contains a later one swallows it: `git merge` answers "Already up to
    // date", the later unit is never applied, and a series that reads green is green because
    // nothing was asked. That is a wrong question, not a measurement, so it is refused here.
    const all = [...args.harmless, ...steps.flat()]
    for (const harmless of args.harmless) {
        for (const other of all) {
            if (other === harmless) {
                continue
            }
            const contained = git(['merge-base', '--is-ancestor', other, harmless], args.path).code === 0
            const equal =
                git(['rev-parse', harmless], args.path).output.trim() ===
                git(['rev-parse', other], args.path).output.trim()
            if (contained || equal) {
                console.log(
                    `[bisect] REFUSED: the harmless unit ${harmless} already contains ${other}; ` +
                        "git merge answers 'Already up to date' and swallows it, so the series " +
                        'would read green because nothing after it was applied',
                )
                return { refused: true }
            }
        }
    }
    return { steps: [...args.harmless.map((sha) => [sha]), ...steps] }
}

function forward(args, baseline, steps) {
    if (!baseline.green) {
        console.log(
            '[bisect] baseline already red: forward asks which merge turns a green tree red, and ' +
                'this tree is red before the first one is applied -- nothing to learn',
        )
        return 6
    }
    if (steps.length === 0) {
        console.log(`[bisect] no merges between ${args.start} and ${args.base}: nothing to apply`)
        return 4
    }
    console.log(`[bisect] ${steps.length} unit(s) to apply, one at a time`)
    let step = 0
    for (const shas of steps) {
        step += 1
        const subject = git(['log', '-1', '--format=%s', shas[shas.length - 1]], args.path)
            .output.trim()
        const label =
            shas.length === 1 ? `${shas[0]} ${subject}` : `group ${shas.join(',')} ${subject}`
        for (const sha of shas) {
            const applied = git(['merge', '--no-ff', '--no-edit', sha], args.path)
            if (applied.code !== 0) {
                git(['merge', '--abort'], args.path)
                console.log(`[bisect] step ${step}/${steps.length} apply ${label} CONFLICTED at ${sha}`)
                console.log(
                    `[bisect]   ${applied.output.split(/\r?\n/).slice(0, 4).join('\n[bisect]   ')}`,
                )
                console.log('[bisect] the series stops here: resolve the merge by hand and re-run')
                return 3
            }
        }
        const result = measureWithRetry(args, '[forward]', `step ${step}/${steps.length} apply ${label}`)
        if (result.refused) {
            return 5
        }
        if (result.reading.verdict === 'no reading') {
            const head = git(['rev-parse', '--short', 'HEAD'], args.path).output.trim()
            console.log(
                `[bisect] step ${step}/${steps.length} was not read (at ${head}): ${result.reading.why}`,
            )
            console.log(
                '[bisect] the plan did not run on this unit, so it is neither green nor red: forward ' +
                    'can only judge a state the plan ran on -- this unit needs more of its history ' +
                    'before it is a unit, and `--group` is how the caller says so',
            )
            return 7
        }
        if (!result.green) {
            const head = git(['rev-parse', '--short', 'HEAD'], args.path).output.trim()
            console.log(`[bisect] CULPRIT ${shas.join(',')} ${subject}`)
            console.log(`[bisect] red at ${head} after ${step} step(s); the plan's own reading:`)
            console.log(`[bisect]   ${result.summary}`)
            return 0
        }
    }
    console.log(
        `[bisect] every one of ${steps.length} unit(s) was applied and the plan stayed green: ` +
            'no single unit of this list turns it red',
    )
    return 4
}

function revert(args, baseline) {
    if (baseline.green) {
        console.log('[bisect] baseline already green: nothing to revert, no culprit to name')
        return 0
    }
    const before = revertBefore(args)
    if (before !== 0) {
        return before
    }
    const merges = mergesOf(args)
    if (merges.length === 0) {
        console.log(`[bisect] no merges between ${args.start} and ${args.base}: nothing to revert`)
        return 4
    }
    console.log(`[bisect] ${merges.length} merge(s) to try, one at a time`)
    let step = 0
    for (const merge of merges) {
        const [sha] = merge.split(' ')
        step += 1
        const reverted = git(['revert', '-m', '1', '--no-edit', sha], args.path)
        if (reverted.code !== 0) {
            git(['revert', '--abort'], args.path)
            console.log(`[bisect] step ${step}/${merges.length} revert ${merge} CONFLICTED`)
            console.log(
                `[bisect]   ${reverted.output.split(/\r?\n/).slice(0, 4).join('\n[bisect]   ')}`,
            )
            console.log(
                '[bisect] the series stops here: resolve the revert by hand, or undo the commits ' +
                    'built on this merge with --before, and re-run',
            )
            return 3
        }
        const result = measureWithRetry(args, '[revert]', `step ${step}/${merges.length} revert ${merge}`)
        if (result.refused) {
            return 5
        }
        if (result.reading.verdict === 'no reading') {
            const head = git(['rev-parse', '--short', 'HEAD'], args.path).output.trim()
            console.log(
                `[bisect] step ${step}/${merges.length} was not read (at ${head}): ${result.reading.why}`,
            )
            console.log(
                '[bisect] a revert nobody read is not "still red" -- the series stops here rather ' +
                    'than reverting the next merge on top of an unmeasured tree',
            )
            return 7
        }
        if (result.green) {
            const head = git(['rev-parse', '--short', 'HEAD'], args.path).output.trim()
            console.log(`[bisect] CULPRIT ${merge}`)
            console.log(`[bisect] green at ${head} after ${step} revert(s); the plan's own reading:`)
            console.log(`[bisect]   ${result.summary}`)
            return 0
        }
    }
    console.log(
        `[bisect] every one of ${merges.length} merges was reverted one at a time and the plan stayed red: ` +
            'no single merge is the cause',
    )
    return 4
}

function main() {
    const args = parseArgs(process.argv.slice(2))
    if (args.printWrapper) {
        console.log(`[bisect] wrapper ${args.wrapper}`)
        return 0
    }
    const status = git(['status', '--porcelain'], args.path)
    if (status.code !== 0) {
        throw new Error(`git status failed: ${status.output.trim()}`)
    }
    if (status.output.trim() !== '') {
        console.log('[bisect] the worktree has uncommitted changes; commit or stash them first')
        return 2
    }
    const checkout = git(['checkout', '-B', args.branch, args.start], args.path)
    if (checkout.code !== 0) {
        throw new Error(`git checkout failed: ${checkout.output.trim()}`)
    }
    const start = git(['rev-parse', '--short', 'HEAD'], args.path).output.trim()
    console.log(
        `[bisect] baseline ${start} (branch ${args.branch}), ${args.forward ? 'forward' : 'revert'}, plan ${args.plan}`,
    )
    const stale = hostHead(args)
    const local = git(['rev-parse', 'HEAD'], args.path).output.trim()
    if (stale.code === 0 && stale.sha !== '' && stale.sha !== local) {
        console.log(
            `[bisect] host sits on ${stale.sha.slice(0, 9)} before the run; the wrapper checks this ` +
                'tree out before it builds, and the reading is refused if it did not',
        )
    }

    // The series is checked before anything is built: a wrong question costs no build.
    const planned = args.forward ? planSteps(args) : null
    if (planned?.refused) {
        return 8
    }
    const baseline = measureWithRetry(args, '[baseline]', start)
    if (baseline.refused) {
        return 5
    }
    if (baseline.reading.verdict === 'no reading') {
        // A baseline nobody read is not a red baseline: exit 6 would say forward was asked the wrong
        // question, and the tree would be blamed for a run that measured nothing.
        console.log(`[bisect] the baseline was not read: ${baseline.reading.why}`)
        console.log('[bisect] nothing is concluded here: measure again before asking which unit turned it red')
        return 7
    }
    return args.forward ? forward(args, baseline, planned.steps) : revert(args, baseline)
}

// `main` runs only when this file is the program. A test imports `readingOf` from it, and a module
// that measurement-ran on import would bisect the tree the test happens to sit in.
if (process.argv[1] && path.resolve(process.argv[1]) === fileURLToPath(import.meta.url)) {
    process.exitCode = main()
}