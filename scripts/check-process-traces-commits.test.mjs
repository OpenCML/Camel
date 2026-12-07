// Copyright (c) the OpenCML Organization
// SPDX-License-Identifier: MIT

/**
 * The walk that reads a branch commit by commit, against the one range it replaces.
 *
 * The case that matters is the one a net diff cannot see: a commit carries a trace and the next one
 * rewrites the line, so `base..tip` adds nothing the checker refuses while the branch still published
 * the step it recorded on the way. The first test builds exactly that shape and asks both readers -- the
 * checker over the whole range, and this walk -- so the difference between them is the file's subject.
 */
import { test } from 'node:test';
import assert from 'node:assert/strict';
import fs from 'node:fs';
import os from 'node:os';
import path from 'node:path';
import { execFileSync } from './lib/child-process.mjs';
import { fileURLToPath } from 'node:url';
// The scratch repository is made with `cwd` and the caller's environment, so a `GIT_DIR` inherited from
// a hook would point every `git config user.*` at the real checkout's config instead of the fixture.
import '../test/tools/git-env.mjs';

const here = path.dirname(fileURLToPath(import.meta.url));
const walker = path.join(here, 'check-process-traces-commits.mjs');
const checker = path.join(here, 'check-process-traces.mjs');

function git(dir, args) {
    return execFileSync('git', ['-C', dir, ...args], { encoding: 'utf8' }).replace(/\n+$/, '');
}

function write(dir, rel, text) {
    const full = path.join(dir, rel);
    fs.mkdirSync(path.dirname(full), { recursive: true });
    fs.writeFileSync(full, text, 'utf8');
}

function commit(dir, note) {
    git(dir, ['add', '-A']);
    git(dir, ['commit', '--quiet', '-m', note]);
    return git(dir, ['rev-parse', 'HEAD']);
}

// A repository with `integration` at a clean tree, and a lane branch cut from it.
function fixture() {
    const dir = fs.mkdtempSync(path.join(os.tmpdir(), 'trace-commits-'));
    execFileSync('git', ['init', '--quiet', '--initial-branch=integration', dir]);
    for (const [key, value] of [
        ['user.name', 'trace commits test'],
        ['user.email', 'traces@example.invalid'],
        ['core.autocrlf', 'false'],
        ['commit.gpgsign', 'false'],
    ]) {
        git(dir, ['config', key, value]);
    }
    write(dir, 'src/kernel/ops/keep.h', '// The kernel keeps this one.\n');
    const base = commit(dir, 'the integration tip');
    git(dir, ['checkout', '--quiet', '-b', 'lane/x', base]);
    return { dir, base };
}

function run(script, args) {
    try {
        const stdout = execFileSync(process.execPath, [script, ...args], { encoding: 'utf8' });
        return { status: 0, out: stdout };
    } catch (error) {
        return { status: error.status ?? -1, out: `${error.stdout ?? ''}${error.stderr ?? ''}` };
    }
}

const TRACE = '// The record is the operator\'s own (D-1123-78).\n';

// The commit that carries the trace, and the commit that takes it back out. Neither message is a
// trace itself: the message is judged too (the checker reads a range's messages), so the fixture keeps
// them plain and puts the trace in a comment, which is the shape this walk exists for.
function tracedBranch() {
    const { dir, base } = fixture();
    write(dir, 'src/kernel/ops/note.h', '// The note the record is read from.\n');
    commit(dir, 'add the note header');
    write(dir, 'src/kernel/ops/note.h', TRACE);
    const offender = commit(dir, 'name the record');
    write(dir, 'src/kernel/ops/note.h', '// The note the record is read from.\n');
    commit(dir, 'drop the parenthetical');
    return { dir, base, offender };
}

test('a trace a later commit rewrites leaves the range clean and the commit traced', () => {
    const { dir, base, offender } = tracedBranch();
    // The reading this walk exists to replace: one range over the branch, which sees the net diff.
    const asOneRange = run(checker, ['--root', dir, '--range', `${base}..HEAD`]);
    assert.equal(asOneRange.status, 0, asOneRange.out);
    // The walk finds the commit that wrote it, and names that commit.
    const walked = run(walker, ['--root', dir, '--base', base]);
    assert.equal(walked.status, 1, walked.out);
    assert.match(walked.out, new RegExp(`\\[traced\\] ${offender.slice(0, 12)} name the record`));
    // The checker prints the path the way the host spells it, so either separator is the same file.
    assert.match(walked.out, /src[\\/]kernel[\\/]ops[\\/]note\.h/);
    fs.rmSync(dir, { recursive: true, force: true });
});

test('a branch whose commits write no trace passes, one line per commit', () => {
    const { dir, base } = fixture();
    write(dir, 'src/kernel/ops/note.h', '// The note the record is read from.\n');
    commit(dir, 'add the note header');
    write(dir, 'src/kernel/ops/other.h', '// The other header the kernel keeps.\n');
    commit(dir, 'add the other header');
    const walked = run(walker, ['--root', dir, '--base', base]);
    assert.equal(walked.status, 0, walked.out);
    assert.match(walked.out, /in .*\.\..*, 2 read, 0 merge\(s\) not read, 0 with traces/);
    fs.rmSync(dir, { recursive: true, force: true });
});

test('--list takes the same walk and asks for no verdict', () => {
    const { dir, base, offender } = tracedBranch();
    const listed = run(walker, ['--root', dir, '--base', base, '--list']);
    assert.equal(listed.status, 0, listed.out);
    assert.match(listed.out, new RegExp(`\\[traced\\] ${offender.slice(0, 12)}`));
    fs.rmSync(dir, { recursive: true, force: true });
});

test('a window that cannot be read is a refusal, not an empty one', () => {
    const { dir } = fixture();
    const walked = run(walker, ['--root', dir, '--base', 'origin/no-such-base']);
    assert.equal(walked.status, 2, walked.out);
    fs.rmSync(dir, { recursive: true, force: true });
});
// ---------------------------------------------------------------------------------------------
// The published ledger: a message that is already public is the one thing a lane cannot repair, so a
// named commit's message is exempt -- and its added lines are asked exactly as before. The third case
// is the one that keeps the ledger from becoming a place to write anything: a name that is not a commit
// of this repository is a refusal.
const DATED = 'name the record (D-1123-78)';

test('a published message is exempt, and its added lines are still read', () => {
    const { dir, base } = fixture();
    write(dir, 'src/kernel/ops/note.h', '// The note the record is read from.\n');
    const published = commit(dir, DATED);
    const ledger = path.join(dir, 'published.txt');
    fs.writeFileSync(ledger, `# a message published before the rule\n${published}  published before the rule\n`, 'utf8');
    // The message would be refused on its own; the ledger is why the walk passes it.
    const withoutLedger = run(walker, ['--root', dir, '--base', base, '--ledger', path.join(dir, 'nothing.txt')]);
    assert.equal(withoutLedger.status, 1, withoutLedger.out);
    const withLedger = run(walker, ['--root', dir, '--base', base, '--ledger', ledger]);
    assert.equal(withLedger.status, 0, withLedger.out);
    assert.match(withLedger.out, /1 message\(s\) exempt as published/);
    fs.rmSync(dir, { recursive: true, force: true });
});

test('the exemption is the message only: a traced line of that same commit is still refused', () => {
    const { dir, base } = fixture();
    write(dir, 'src/kernel/ops/note.h', TRACE);
    const published = commit(dir, DATED);
    const ledger = path.join(dir, 'published.txt');
    fs.writeFileSync(ledger, `${published}  published before the rule\n`, 'utf8');
    const walked = run(walker, ['--root', dir, '--base', base, '--ledger', ledger]);
    assert.equal(walked.status, 1, walked.out);
    assert.match(walked.out, /src[\\/]kernel[\\/]ops[\\/]note\.h/);
    assert.match(walked.out, /1 message\(s\) exempt as published/);
    fs.rmSync(dir, { recursive: true, force: true });
});

test('a ledger that names a commit this repository does not have is a refusal', () => {
    const { dir, base } = fixture();
    write(dir, 'src/kernel/ops/note.h', '// The note the record is read from.\n');
    commit(dir, 'add the note header');
    const ledger = path.join(dir, 'published.txt');
    fs.writeFileSync(ledger, `0123456789abcdef0123456789abcdef01234567  a commit that never existed\n`, 'utf8');
    const walked = run(walker, ['--root', dir, '--base', base, '--ledger', ledger]);
    assert.equal(walked.status, 2, walked.out);
    assert.match(walked.out, /is not a commit of this repository/);
    fs.rmSync(dir, { recursive: true, force: true });
});
