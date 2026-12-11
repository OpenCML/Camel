// Copyright (c) the OpenCML Organization
// SPDX-License-Identifier: MIT

/**
 * The commits a branch carries, and the segment they form, read as two layers.
 *
 * A commit message is read per commit: it is the one line of a commit that cannot be repaired once it
 * is public, so a trace in it is a trace the branch published, and a later commit taking the text back
 * out cannot undo a message. The published ledger exempts the message of a commit that was already
 * public and nothing else of it.
 *
 * The lines the segment adds are read once, over `<base>..<tip>`: a line one commit writes and a later
 * commit takes back is not among the lines that arrive, so a branch is not refused for the step it
 * recorded on the way and removed before the tip.
 *
 * Both layers are `scripts/lib/process-traces.mjs`, the function the merge batch asks before it merges
 * a lane: a push and a merge read a branch the same way or the batch merges what the push refuses.
 *
 * Usage: node scripts/check-process-traces-commits.mjs --root <dir> [--base <ref>] [--tip <ref>] [--list]
 *   --base is the commit the segment grows from (default `origin/integration`), --tip the one it ends
 *   at (default `HEAD`). The segment is `<merge base of the two>..<tip>`: the commits this branch
 *   carries that the base does not, which is what a hand-back merges.
 *   exit 0 when both layers are clean, 1 with the commit whose message carries a trace and the lines
 *   the segment adds, 2 when the segment could not be read -- an unreadable segment is not an empty
 *   one.
 *   `--list` takes the same reading and prints the same report, and exits 0: it asks for the reading
 *   and not for the verdict.
 */
import { parseOptions } from './lib/args.mjs'
import { readProcessTraces, processTracesFindings } from './lib/process-traces.mjs'

const cli = parseOptions(process.argv.slice(2), {
    label: 'check-process-traces-commits',
    usage:
        'node scripts/check-process-traces-commits.mjs --root <dir> [--base <ref>] [--tip <ref>] [--ledger <path>] [--list]',
    options: [
        { name: '--root', value: true },
        { name: '--base', value: true },
        { name: '--tip', value: true },
        { name: '--ledger', value: true },
        { name: '--list' },
    ],
})
const listOnly = cli.has('--list')
const root = cli.value('--root')
if (!root) {
    console.log(
        'check-process-traces-commits: --root <dir> is required. The directory a tool was started in is ' +
            'not necessarily the branch to read, so the branch is named by the caller and never inherited.',
    )
    process.exit(2)
}
const ledger = cli.value('--ledger')
const base = cli.value('--base', 'origin/integration')
const tip = cli.value('--tip', 'HEAD')

const reading = readProcessTraces({ root, base, tip, ledger })
if (!reading.ok) {
    console.log(`check-process-traces-commits: the segment ${base}..${tip} could not be read: ${reading.why}`)
    console.log('check-process-traces-commits: an unreadable segment is not a clean one.')
    process.exit(2)
}

for (const group of processTracesFindings(reading, { limit: 12 })) {
    console.log(`[traced] ${group.what}`)
    for (const line of group.lines) console.log(`         ${line}`)
}
if (reading.messages.exempted) {
    console.log(
        `check-process-traces-commits: ${reading.messages.exempted} message(s) exempt as published; ` +
            'the lines those commits add are read with the segment',
    )
}
const { total, read, merges } = reading.commits
// The range is shown as the caller wrote it; when the base was a ref that resolved to a different
// commit, the commit it resolved to follows, so the line says which segment was really read.
const resolvedNote =
    reading.base === base || reading.base.startsWith(base) ? '' : ` (base resolved to ${reading.base.slice(0, 10)})`
const summary =
    `check-process-traces-commits: ${total} commit(s) in ${base}..${tip}${resolvedNote}, ${read} read, ` +
    `${merges} merge(s) not read, ${reading.messages.traced.length} with traces, ` +
    `${reading.messages.exempted} message(s) exempt as published, ` +
    `${reading.added.hits.length} trace(s) in the lines the segment adds`
console.log(summary)
const traced = reading.messages.traced.length > 0 || reading.added.hits.length > 0
if (listOnly) process.exit(0)
process.exit(traced ? 1 : 0)