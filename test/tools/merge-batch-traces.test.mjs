// Copyright (c) the OpenCML Organization
// SPDX-License-Identifier: MIT

/**
 * `scripts/merge-batch.mjs` reads a lane the way the pre-push hook reads a push: one commit at a
 * time, against that commit's own first parent. The difference this pins is a lane that adds a line
 * carrying a process trace in one commit and removes it in the next. Read as one diff from the merge
 * base the line is on neither side, so the lane merges and the hook refuses the push that would carry
 * it -- which is the moment the batch has already spent its build. Read commit by commit, the commit
 * that added the line is refused before the build starts.
 *
 * Three lanes, one question each: the first adds a traced line and removes it in the next commit
 * (the case that separates the two readings), the second puts a trace in a commit message, which
 * both readings see, so the message half is pinned against regressing, and the third adds a clean
 * file (nothing to refuse; it must still merge, and the batch must still build). The checker the
 * batch asks is the
 * repository's own `scripts/check-process-traces.mjs`, copied into the fixture repository at its
 * first commit, because a seat without the checker is a seat the batch reports and merges unchecked.
 *
 * Read from the result: which lanes merged and which were skipped with the reason the batch gives,
 * that the reason names the file and the line, that no trace line or message reaches the pushed tree,
 * and that the clean lane is merged and built.
 *
 * Exit: 0 when every check holds, 1 when one does not.
 */
import fs from 'node:fs';
import os from 'node:os';
import path from 'node:path';
import { execFileSync, spawnSync } from 'node:child_process';
import { fileURLToPath } from 'node:url';

const here = path.dirname(fileURLToPath(import.meta.url));
const repo = path.resolve(here, '..', '..');
const tool = path.join(repo, 'scripts', 'merge-batch.mjs');
const checkerFile = path.join(repo, 'scripts', 'check-process-traces.mjs');

// A `CAMEL_TEST_BASE` from the caller's environment would be inherited by every child process here
// and make a tool answer about a tree these scratch repositories never had.
delete process.env.CAMEL_TEST_BASE;

const checks = [];
function check(name, holds, detail) {
    checks.push({ name, holds: Boolean(holds), detail: detail ?? '' });
}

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

function identity(dir) {
    git(dir, ['config', 'user.name', 'merge-batch traces test']);
    git(dir, ['config', 'user.email', 'merge-batch-traces@example.invalid']);
    git(dir, ['config', 'core.autocrlf', 'false']);
    git(dir, ['config', 'commit.gpgsign', 'false']);
}

const root = fs.mkdtempSync(path.join(os.tmpdir(), 'merge-batch-traces-'));
const remote = path.join(root, 'remote.git');
const maker = path.join(root, 'maker');
const seat = path.join(root, 'seat');
const buildStub = path.join(root, 'stub-build.mjs');
const buildLog = path.join(root, 'builds.log');

// The stub build: it records every call and passes. The build is not what this fixture is about; what
// matters is that the batch reaches it (the traces lane must be refused before it does) and that the
// clean lane is merged by a batch that did build.
fs.writeFileSync(
    buildStub,
    `import fs from 'node:fs';\n` +
        `fs.appendFileSync(${JSON.stringify(buildLog)}, 'build\\n');\n` +
        `process.exit(0);\n`,
);

execFileSync('git', ['init', '--quiet', '--bare', '--initial-branch=integration', remote]);
execFileSync('git', ['init', '--quiet', '--initial-branch=integration', maker]);
identity(maker);
git(maker, ['remote', 'add', 'origin', remote]);
// The checker the batch asks for is committed with the tip, the way it is in this repository: the
// batch refuses an uncommitted seat, so a fixture that dropped the file in would not be the shape.
fs.mkdirSync(path.join(maker, 'scripts'), { recursive: true });
fs.copyFileSync(checkerFile, path.join(maker, 'scripts', 'check-process-traces.mjs'));
write(maker, 'src/base.cpp', '// what the tip holds\nint base() { return 0; }\n');
const root0 = commit(maker, 'the integration tip the lanes branch from');
git(maker, ['push', '--quiet', 'origin', 'integration']);

/** A lane of one or more commits, branched from `from`; each commit is `{files, note}`. */
function laneOf(name, from, commits) {
    git(maker, ['checkout', '--quiet', '-b', name, from]);
    let sha = from;
    for (const one of commits) {
        for (const [rel, text] of Object.entries(one.files)) {
            if (text === null) fs.rmSync(path.join(maker, rel), { force: true });
            else write(maker, rel, text);
        }
        sha = commit(maker, one.note);
    }
    git(maker, ['push', '--quiet', 'origin', name]);
    git(maker, ['checkout', '--quiet', 'integration']);
    return sha;
}

const traced = '// measured at 2026-12-03 20:11 on camel-remote-merge-seat-1-29056\n';
laneOf('lane/trace-then-clean', root0, [
    {
        files: { 'src/z_note.cpp': `// what z does\n${traced}int z() { return 0; }\n` },
        note: 'record where the number came from',
    },
    {
        files: { 'src/z_note.cpp': '// what z does\nint z() { return 0; }\n' },
        note: 'the note, without the aside',
    },
]);
laneOf('lane/message-trace', root0, [
    {
        files: { 'src/m.cpp': '// what m does\nint m() { return 1; }\n' },
        note: 'src: measured 2026-12-03 20:11 by lane/witness on camel-remote-merge-seat-1-29056',
    },
]);
laneOf('lane/clean', root0, [{ files: { 'src/c.cpp': '// what c does\nint c() { return 2; }\n' }, note: 'add c' }]);

execFileSync('git', ['clone', '--quiet', '-c', 'core.autocrlf=false', remote, seat]);
identity(seat);
for (const name of ['lane/trace-then-clean', 'lane/message-trace', 'lane/clean']) {
    git(seat, ['fetch', '--quiet', 'origin', `${name}:${name}`]);
}
// A batch that starts on a detached tip, as the seat does.
git(seat, ['checkout', '--quiet', '--detach', 'origin/integration']);

const lanesFile = path.join(root, 'lanes.json');
fs.writeFileSync(
    lanesFile,
    JSON.stringify([
        { branch: 'lane/trace-then-clean', reading: 'camel-read/1111111111111111111111111111111111111111' },
        { branch: 'lane/message-trace', reading: 'camel-read/2222222222222222222222222222222222222222' },
        { branch: 'lane/clean', reading: 'camel-read/3333333333333333333333333333333333333333' },
    ]),
);

fs.rmSync(buildLog, { force: true });
const runOne = spawnSync(
    process.execPath,
    [tool, '--seat', seat, '--lanes', lanesFile, '--build', `node "${buildStub}"`],
    { encoding: 'utf8' },
);
const out = `${runOne.stdout ?? ''}${runOne.stderr ?? ''}`;
const line = out.split('\n').find((one) => one.startsWith('MERGE_BATCH_RESULT '));
const result = line ? JSON.parse(line.slice('MERGE_BATCH_RESULT '.length)) : null;
const builds = fs.existsSync(buildLog) ? fs.readFileSync(buildLog, 'utf8').split('\n').filter(Boolean).length : 0;
const names = (list) => list.map((one) => one.branch).join(',');
const skipOf = (branch) => (result ? result.skipped.find((one) => one.branch === branch) : undefined);
const treeOf = (tip) => git(seat, ['ls-tree', '-r', '--name-only', tip]).split('\n');

check('the batch finishes with exit 0', runOne.status === 0 && result !== null, out);
if (result) {
    check(
        'only the clean lane is merged',
        names(result.merged) === 'lane/clean',
        `merged: ${names(result.merged)} / skipped: ${names(result.skipped)}`,
    );
    const addedThenRemoved = skipOf('lane/trace-then-clean');
    check(
        'a lane that added a traced line and removed it again is refused for the line, not merged',
        addedThenRemoved !== undefined && addedThenRemoved.reason.includes('process traces'),
        JSON.stringify(result.skipped),
    );
    check(
        'the refusal names the file and the line the commit added',
        addedThenRemoved !== undefined && /z_note\.cpp:2/.test(addedThenRemoved.reason),
        addedThenRemoved ? addedThenRemoved.reason : 'lane not skipped',
    );
    const messageTrace = skipOf('lane/message-trace');
    check(
        'a trace in a commit message is refused too',
        messageTrace !== undefined && messageTrace.reason.includes('process traces'),
        JSON.stringify(result.skipped),
    );
    check(
        'neither refused lane reaches the pushed tree',
        !treeOf(result.tip).includes('src/z_note.cpp') && !treeOf(result.tip).includes('src/m.cpp'),
        treeOf(result.tip).join(','),
    );
    check('the clean lane is in the pushed tree', treeOf(result.tip).includes('src/c.cpp'), treeOf(result.tip).join(','));
    check('the batch reached its build with the clean lane in it', builds >= 1, `${builds} build(s)`);
}

const failed = checks.filter((one) => !one.holds);
for (const one of checks) process.stdout.write(`${one.holds ? 'ok  ' : 'FAIL'} ${one.name}\n`);
if (failed.length) {
    process.stdout.write(`\n${failed.length} check(s) failed:\n`);
    for (const one of failed) process.stdout.write(`  ${one.name}\n    ${one.detail}\n`);
}
process.exit(failed.length ? 1 : 0);