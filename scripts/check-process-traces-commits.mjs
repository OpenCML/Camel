// Copyright (c) the OpenCML Organization
// SPDX-License-Identifier: MIT

/**
 * The commits a branch carries, each read on the lines it wrote.
 *
 * `scripts/check-process-traces.mjs` answers one question about one range: are the lines this range
 * adds free of process traces. A range of several commits is read as one diff, and a diff of several
 * commits does not say which commit wrote a line -- worse, a trace written in one commit and rewritten
 * in the next leaves the net diff clean while the branch still publishes the step it recorded on the
 * way. The push hook reads a branch commit by commit for exactly that reason (`judge_range` in
 * `scripts/hooks/pre-push`), and a lane branch never reaches it: the lane's branch hook refuses the
 * push, so the reading a hand-back needs is the one this script takes.
 *
 * It judges no line itself. Every commit is handed to the checker as `<first parent>..<commit>`, which
 * is the same call the hook makes, so there is one pattern and one verdict; what this script adds is
 * the walk, and the commit each verdict belongs to. A merge commit is not read: its sides are commits
 * of their own, and they are in the walk (the hook states the same reason).
 *
 * Usage: node scripts/check-process-traces-commits.mjs --root <dir> [--base <ref>] [--tip <ref>] [--list]
 *   --base is the commit the walk starts after (default `origin/integration`), --tip the one it ends
 *   at (default `HEAD`). The window is `<base>..<tip>`: the commits this branch carries that the base
 *   does not, which is what a hand-back merges.
 *   exit 0 when every commit is clean, 1 with the commits and their lines, 2 when the window could
 *   not be read -- an unreadable window is not an empty one.
 *   `--list` takes the same walk and prints the same report, and exits 0: it asks for the reading and
 *   not for the verdict.
 */
import fs from 'node:fs';
import path from 'node:path';
import { execFileSync } from './lib/child-process.mjs';
import { parseOptions } from './lib/args.mjs';
import { readPublished } from './process-traces-published.mjs';
import { fileURLToPath } from 'node:url';

const here = path.dirname(fileURLToPath(import.meta.url));
const checker = path.join(here, 'check-process-traces.mjs');
// The empty tree, as `git rev-list` and the hook use it: a root commit has no first parent, and the
// lines it wrote are every line it has.
const EMPTY_TREE = '4b825dc642cb6eb9a060e54bf8d69288fbee4904';

const cli = parseOptions(process.argv.slice(2), {
    label: 'check-process-traces-commits',
    usage: 'node scripts/check-process-traces-commits.mjs --root <dir> [--base <ref>] [--tip <ref>] [--ledger <path>] [--list]',
    options: [
        { name: '--root', value: true },
        { name: '--base', value: true },
        { name: '--tip', value: true },
        { name: '--ledger', value: true },
        { name: '--list' },
    ],
});
const listOnly = cli.has('--list');
const root = cli.value('--root');
if (!root) {
    console.log(
        'check-process-traces-commits: --root <dir> is required. The directory a tool was started in is ' +
            'not necessarily the branch to read, so the branch is named by the caller and never inherited.',
    );
    process.exit(2);
}
const ledgerAt = cli.value('--ledger', path.join(here, 'process-traces-published.txt'));
const base = cli.value('--base', 'origin/integration');
const tip = cli.value('--tip', 'HEAD');

const published = readPublished(ledgerAt, 'check-process-traces-commits');

function git(...gitArgs) {
    return execFileSync('git', ['-C', root, '-c', 'core.quotepath=false', ...gitArgs], {
        encoding: 'utf8',
        maxBuffer: 1 << 28,
        stdio: ['ignore', 'pipe', 'pipe'],
    });
}

// The walk: one line per commit, `<sha> <first parent> <rest of the parents>`. A commit with more than
// one parent is a merge and is not read; `git rev-list` lists a merge's sides on their own when they
// are in the window, so nothing is skipped that has lines of its own.
let walk;
try {
    walk = git('rev-list', '--reverse', '--parents', tip, '--not', base);
} catch (error) {
    const why = `${error.stderr ?? ''}`.trim() || `${error.message ?? error}`;
    console.log(`check-process-traces-commits: the window ${base}..${tip} could not be read: ${why}`);
    console.log('check-process-traces-commits: an unreadable window is not a clean one.');
    process.exit(2);
}

const commits = [];
for (const line of walk.split('\n')) {
    const words = line.trim().split(/\s+/).filter(Boolean);
    if (!words.length) continue;
    commits.push({ sha: words[0], parents: words.slice(1) });
}

const traced = [];
let merges = 0;
let exempted = 0;
for (const commit of commits) {
    if (commit.parents.length > 1) {
        merges += 1;
        continue;
    }
    const first = commit.parents[0] ?? EMPTY_TREE;
    const how = `${first}..${commit.sha}`;
    let output = '';
    let clean = true;
    try {
        const asked = [checker, '--root', root, '--range', how];
        // The message of a published commit is the one line of a commit that cannot be repaired;
        // its added lines are asked exactly as before, because a new trace in a comment is still new.
        if (published.has(commit.sha)) asked.push('--exempt-message', commit.sha);
        output = execFileSync(process.execPath, asked, {
            encoding: 'utf8',
            maxBuffer: 1 << 28,
            stdio: ['ignore', 'pipe', 'pipe'],
        });
    } catch (error) {
        const state = error.status ?? -1;
        output = `${error.stdout ?? ''}${error.stderr ?? ''}`;
        if (state === 1) clean = false;
        else {
            console.log(`check-process-traces-commits: ${commit.sha} could not be judged (the checker exited ${state}): ${output.trim()}`);
            process.exit(2);
        }
    }
    if (published.has(commit.sha)) exempted += 1;
    if (clean) continue;
    const subject = safeSubject(commit.sha);
    traced.push({ sha: commit.sha, subject, ranges: how, lines: output.split('\n').filter((one) => one.trim()) });
}

function safeSubject(sha) {
    try {
        return git('log', '-n', '1', '--format=%s', sha).trim();
    } catch {
        return '';
    }
}

for (const commit of traced) {
    console.log(`[traced] ${commit.sha.slice(0, 12)} ${commit.subject}`);
    for (const line of commit.lines) console.log(`         ${line}`);
}
const read = commits.length - merges;
const summary =
    `check-process-traces-commits: ${commits.length} commit(s) in ${base}..${tip}, ${read} read, ` +
    `${merges} merge(s) not read, ${traced.length} with traces, ${exempted} message(s) exempt as published`;
console.log(summary);
if (listOnly) process.exit(0);
process.exit(traced.length ? 1 : 0);