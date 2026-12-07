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
 * A second repository asks the other half of the same rule: a range the checker cannot read is a
 * refusal on both sides. The hook refuses a push whose commits could not be read, so a lane whose
 * range could not be read is skipped here and named, not merged unchecked into a push that will
 * refuse it. That scenario's checker answers what the real one's unreadable-range path answers
 * (exit 2), and the lane it is asked about has nothing else wrong with it.
 *
 * Exit: 0 when every check holds, 1 when one does not.
 */
import fs from 'node:fs';
import os from 'node:os';
import path from 'node:path';
import { execFileSync, spawnSync } from '../../scripts/lib/child-process.mjs';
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
// The checker reads the published ledger and starts its children through the shared helper: both come with it.
fs.copyFileSync(path.join(repo, 'scripts', 'process-traces-published.mjs'), path.join(maker, 'scripts', 'process-traces-published.mjs'));
fs.mkdirSync(path.join(maker, 'scripts', 'lib'), { recursive: true });
fs.copyFileSync(path.join(repo, 'scripts', 'lib', 'child-process.mjs'), path.join(maker, 'scripts', 'lib', 'child-process.mjs'));
write(maker, 'src/base.cpp', '// what the tip holds\nint base() { return 0; }\n');
const root0 = commit(maker, 'the integration tip the lanes branch from');
git(maker, ['push', '--quiet', 'origin', 'integration']);

/** A lane of one or more commits, branched from `from`; each commit is `{files, note}`. */
function laneOf(work, name, from, commits) {
    git(work, ['checkout', '--quiet', '-b', name, from]);
    let sha = from;
    for (const one of commits) {
        for (const [rel, text] of Object.entries(one.files)) {
            if (text === null) fs.rmSync(path.join(work, rel), { force: true });
            else write(work, rel, text);
        }
        sha = commit(work, one.note);
    }
    git(work, ['push', '--quiet', 'origin', name]);
    git(work, ['checkout', '--quiet', 'integration']);
    return sha;
}

const traced = '// measured at 2026-12-03 20:11 on camel-remote-merge-seat-1-29056\n';
laneOf(maker, 'lane/trace-then-clean', root0, [
    {
        files: { 'src/z_note.cpp': `// what z does\n${traced}int z() { return 0; }\n` },
        note: 'record where the number came from',
    },
    {
        files: { 'src/z_note.cpp': '// what z does\nint z() { return 0; }\n' },
        note: 'the note, without the aside',
    },
]);
laneOf(maker, 'lane/message-trace', root0, [
    {
        files: { 'src/m.cpp': '// what m does\nint m() { return 1; }\n' },
        note: 'src: measured 2026-12-03 20:11 by lane/witness on camel-remote-merge-seat-1-29056',
    },
]);
laneOf(maker, 'lane/clean', root0, [{ files: { 'src/c.cpp': '// what c does\nint c() { return 2; }\n' }, note: 'add c' }]);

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
        { branch: 'lane/trace-then-clean' },
        { branch: 'lane/message-trace' },
        { branch: 'lane/clean' },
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

// --- a reading the checker cannot produce is a refusal, as the hook refuses it ----------
// The hook refuses a push whose commits could not be read, so a batch that merged a lane it could
// not read would hand the push a lane that is refused there. The checker here answers what its own
// unreadable-range path answers (exit 2), on a lane with nothing else wrong with it: the batch must
// skip the lane and name the reading, not merge it unchecked.
const unreadableRoot = path.join(root, 'unreadable');
const unreadableRemote = path.join(unreadableRoot, 'remote.git');
const unreadableMaker = path.join(unreadableRoot, 'maker');
const unreadableSeat = path.join(unreadableRoot, 'seat');
execFileSync('git', ['init', '--quiet', '--bare', '--initial-branch=integration', unreadableRemote]);
execFileSync('git', ['init', '--quiet', '--initial-branch=integration', unreadableMaker]);
identity(unreadableMaker);
git(unreadableMaker, ['remote', 'add', 'origin', unreadableRemote]);
write(
    unreadableMaker,
    'scripts/check-process-traces.mjs',
    `const at = process.argv.indexOf('--range');\n` +
        `console.log('check-process-traces: the range ' + (process.argv[at + 1] || '') + ' could not be read: fatal: bad object');\n` +
        `console.log('An unreadable range is not an empty one, so nothing is passed on it.');\n` +
        `process.exit(2);\n`,
);
write(unreadableMaker, 'src/base.cpp', '// what the tip holds\nint base() { return 0; }\n');
const unreadableRoot0 = commit(unreadableMaker, 'the integration tip the lane branches from');
git(unreadableMaker, ['push', '--quiet', 'origin', 'integration']);
const readableLane = laneOf(unreadableMaker, 'lane/readable', unreadableRoot0, [
    { files: { 'src/r.cpp': '// what r does\nint r() { return 3; }\n' }, note: 'add r' },
]);
execFileSync('git', ['clone', '--quiet', '-c', 'core.autocrlf=false', unreadableRemote, unreadableSeat]);
identity(unreadableSeat);
git(unreadableSeat, ['fetch', '--quiet', 'origin', `lane/readable:lane/readable`]);
git(unreadableSeat, ['checkout', '--quiet', '--detach', 'origin/integration']);
const unreadableLanes = path.join(unreadableRoot, 'lanes.json');
fs.writeFileSync(unreadableLanes, JSON.stringify([{ branch: 'lane/readable' }]));
const unreadableRun = spawnSync(
    process.execPath,
    [tool, '--seat', unreadableSeat, '--lanes', unreadableLanes, '--build', `node "${buildStub}"`],
    { encoding: 'utf8' },
);
const unreadableOut = `${unreadableRun.stdout ?? ''}${unreadableRun.stderr ?? ''}`;
const unreadableLine = unreadableOut.split('\n').find((one) => one.startsWith('MERGE_BATCH_RESULT '));
const unreadableResult = unreadableLine ? JSON.parse(unreadableLine.slice('MERGE_BATCH_RESULT '.length)) : null;
check(
    'a lane whose range the checker could not read is skipped, not merged unchecked',
    unreadableResult !== null && unreadableResult.merged.length === 0,
    unreadableOut,
);
const couldNotRead = unreadableResult ? unreadableResult.skipped.find((one) => one.branch === 'lane/readable') : undefined;
check(
    'the skip names the reading that could not be produced',
    couldNotRead !== undefined && couldNotRead.reason.includes('could not read'),
    couldNotRead ? couldNotRead.reason : JSON.stringify(unreadableResult && unreadableResult.skipped),
);
check(
    'the refused lane is not in the tree the batch would push',
    unreadableResult !== null && !git(unreadableSeat, ['ls-tree', '-r', '--name-only', unreadableResult.tip]).split('\n').includes('src/r.cpp'),
    '',
);
void readableLane;

const failed = checks.filter((one) => !one.holds);
for (const one of checks) process.stdout.write(`${one.holds ? 'ok  ' : 'FAIL'} ${one.name}\n`);
if (failed.length) {
    process.stdout.write(`\n${failed.length} check(s) failed:\n`);
    for (const one of failed) process.stdout.write(`  ${one.name}\n    ${one.detail}\n`);
}
process.exit(failed.length ? 1 : 0);