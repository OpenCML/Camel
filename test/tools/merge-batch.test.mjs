// Copyright (c) the OpenCML Organization
// SPDX-License-Identifier: MIT

/**
 * `scripts/merge-batch.mjs` over a throwaway remote with an integration branch and five lanes:
 * two that merge and build, one that could be fast-forwarded, one whose change conflicts with what integration gained after the lane
 * branched, and one that merges cleanly and breaks the (stub) build. The build is a stub command
 * that exits 1 when the file BROKEN exists, so the in-batch search has something to tell apart:
 * the broken lane sits between the two good ones, so dropping the wrong lane, or dropping
 * everything after the first bad prefix, shows up as a different merged set.
 *
 * Read from the result: the lanes that went in and those skipped with their reason, the first
 * parent of every merge (the integration tip it landed on), the trailer on every merge, the
 * remote untouched without --push and advanced to the tool's tip with it, and the build count
 * (the base, the full batch, two prefix probes, the rebuilt result); and, over a base that already
 * carries the breaking file, exit 4 with nothing dropped and nothing pushed.
 *
 * The reading of the touched plans runs over a second remote with a stub selector and a stub plan
 * run: a red that the newest promotion table lists (in either of its row shapes) lets the batch
 * through and leaves `camel-read/<sha>` with `new=0`; a red that it does not list, or that only an
 * older table lists, is printed with its plan, exits 5, pushes nothing and leaves no record. A batch
 * that changes no path the build reads is not read (the first remote's lanes).
 *
 * Exit: 0 when every check holds, 1 when one does not.
 */
import './git-env.mjs';
import fs from 'node:fs';
import os from 'node:os';
import path from 'node:path';
import { execFileSync, spawnSync } from '../../scripts/lib/child-process.mjs';
import { fileURLToPath } from 'node:url';
import { isRedStatus } from './run-tests.mjs';
import { sectionsOf } from './sections.mjs';

const here = path.dirname(fileURLToPath(import.meta.url));
const tool = path.resolve(here, '..', '..', 'scripts', 'merge-batch.mjs');

// This self-test builds its own repositories, its own integration tips and its own base commit, and
// it asks `--changed` about those. A `CAMEL_TEST_BASE` present in the caller's environment -- a gate
// that exported one, a lane mid-rebase -- is inherited by every child process below and makes
// `--changed` answer about a tree these scratch repositories never had, so the run goes red for the
// caller's environment instead of for the tool. Removed once, here, so what the children see is the
// base this file makes.
delete process.env.CAMEL_TEST_BASE;

const want = await sectionsOf('merge-batch', import.meta.url);

const checks = [];

// A run that has to say where its time went: with `CAMEL_SELFCHECK_TRACE=1` each check is printed as
// it is recorded, with the seconds since the previous one, so a run that ends in a timeout names the
// check it stopped inside instead of ending in silence.
const TRACE = process.env.CAMEL_SELFCHECK_TRACE === '1';
let traceTick = Date.now();
function traced(name, holds, detail) {
    if (!TRACE) return;
    const now = Date.now();
    const why = String(detail ?? '').replace(/\n/g, ' / ').slice(0, 400);
    console.log(`[check] ${((now - traceTick) / 1000).toFixed(2)}s ${holds ? 'ok  ' : 'FAIL'} ${name}${holds ? '' : ` [${why}]`}`);
    traceTick = now;
}

function check(name, holds, detail) {
    traced(name, holds, detail);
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
    const file = git(dir, ['rev-parse', '--path-format=absolute', '--git-common-dir']);
    fs.appendFileSync(path.join(file, 'config'), '[user]\n\tname = merge-batch test\n\temail = merge-batch@example.invalid\n[core]\n\tautocrlf = false\n[commit]\n\tgpgsign = false\n');
}

const root = fs.mkdtempSync(path.join(os.tmpdir(), 'merge-batch-'));
const remote = path.join(root, 'remote.git');
const maker = path.join(root, 'maker');
const seat = path.join(root, 'seat');
const buildStub = path.join(root, 'stub-build.mjs');
const buildLog = path.join(root, 'builds.log');

// The stub build: red when BROKEN is in the tree, and it records every call.
fs.writeFileSync(
    buildStub,
    `import fs from 'node:fs';\n` +
        `fs.appendFileSync(${JSON.stringify(buildLog)}, 'build\\n');\n` +
        `process.exit(fs.existsSync('BROKEN') ? 1 : 0);\n`,
);

if (want('batch')) {
execFileSync('git', ['init', '--quiet', '--bare', '--initial-branch=integration', remote]);
// The host staging: the bare every host checkout reads `integration` through. `integration`'s truth is
// the remote above; the tool moves this mirror in the same step as its push, because a mirror left
// behind is a bench that measures a tree the repository does not have.
const staging = path.join(root, 'staging.git');
execFileSync('git', ['init', '--quiet', '--bare', '--initial-branch=integration', staging]);
// The staging carries the guard every host staging carries (`internal/tools/host-bare-guard/pre-receive.sh`):
// a push at `refs/heads/integration` or `refs/heads/develop` is refused there, and every other ref is let
// through, because the mirror moves by carrying the commit in under a scratch ref and then moving the
// branch inside the bare with `update-ref`. The guard's own file is copied, never restated: a test with
// its own version of the rule would test that version, not the one the host runs.
const guardSource = path.resolve(here, '..', '..', 'internal', 'tools', 'host-bare-guard', 'pre-receive.sh');
fs.mkdirSync(path.join(staging, 'hooks'), { recursive: true });
fs.copyFileSync(guardSource, path.join(staging, 'hooks', 'pre-receive'));
// A push run from a repository of its own: the seat carries the repository's pre-push hook, and a
// refusal by the client would say nothing about the staging's guard.
const probe = path.join(root, 'guard-probe');
execFileSync('git', ['init', '--quiet', '--initial-branch=integration', probe]);
identity(probe);
const pushFromProbe = (ref, sha) => spawnSync('git', ['-C', probe, 'push', staging, `${sha}:${ref}`], { encoding: 'utf8' });
execFileSync('git', ['init', '--quiet', '--initial-branch=integration', maker]);
identity(maker);
git(maker, ['remote', 'add', 'origin', remote]);
// The push hook's work-panel check runs the seat's own reader; the fixture has no item tree, and a
// stub that says nothing is wrong answers it without inventing one.
write(maker, 'scripts/work.mjs', 'process.exit(0);\n');
write(maker, 'src/shared.txt', 'line one\nline two\n');
const root0 = commit(maker, 'the integration tip lanes branched from');

function lane(name, files, note) {
    git(maker, ['checkout', '--quiet', '-b', name, root0]);
    for (const [rel, text] of Object.entries(files)) write(maker, rel, text);
    const sha = commit(maker, note);
    git(maker, ['push', '--quiet', 'origin', name]);
    return sha;
}

lane('lane/clean-a', { 'src/a.txt': 'a\n' }, 'add a');
lane('lane/conflict', { 'src/shared.txt': 'line one\nline two, lane edit\n' }, 'edit line two on the lane');
lane('lane/breaks', { 'BROKEN': 'x\n', 'src/b.txt': 'b\n' }, 'add b and break the build');
lane('lane/clean-b', { 'src/c.txt': 'c\n' }, 'add c');

// Integration moves on after the lanes branched: the same line the conflicting lane edited.
git(maker, ['checkout', '--quiet', 'integration']);
write(maker, 'src/shared.txt', 'line one\nline two, integration edit\n');
const tipBefore = commit(maker, 'integration edits line two');
git(maker, ['push', '--quiet', 'origin', 'integration']);

// A lane branched from the current tip could be fast-forwarded; it must still arrive as a merge.
git(maker, ['checkout', '--quiet', '-b', 'lane/ff', tipBefore]);
write(maker, 'src/d.txt', 'd\n');
commit(maker, 'add d on the current tip');
git(maker, ['push', '--quiet', 'origin', 'lane/ff']);

execFileSync('git', ['clone', '--quiet', '-c', 'core.autocrlf=false', remote, seat]);
identity(seat);
for (const name of ['lane/clean-a', 'lane/conflict', 'lane/breaks', 'lane/clean-b', 'lane/ff']) {
    git(seat, ['fetch', '--quiet', 'origin', `${name}:${name}`]);
}

const lanes = [
    { branch: 'lane/clean-a' },
    { branch: 'lane/conflict' },
    { branch: 'lane/breaks' },
    { branch: 'lane/clean-b' },
    { branch: 'lane/ff' },
];
const lanesFile = path.join(root, 'lanes.json');
fs.writeFileSync(lanesFile, JSON.stringify(lanes));

function run(extra) {
    fs.rmSync(buildLog, { force: true });
    const result = spawnSync(
        process.execPath,
        [tool, '--seat', seat, '--lanes', lanesFile, '--build', `node "${buildStub}"`, ...extra],
        { encoding: 'utf8' },
    );
    const out = `${result.stdout ?? ''}${result.stderr ?? ''}`;
    const line = out.split('\n').find((one) => one.startsWith('MERGE_BATCH_RESULT '));
    return {
        status: result.status ?? -1,
        out,
        result: line ? JSON.parse(line.slice('MERGE_BATCH_RESULT '.length)) : null,
        builds: fs.existsSync(buildLog) ? fs.readFileSync(buildLog, 'utf8').split('\n').filter(Boolean).length : 0,
    };
}

// --- without --push: the build and the search, and nothing leaves the seat -----
const first = run([]);
const names = (list) => list.map((one) => one.branch).join(',');
check('the batch finishes with exit 0', first.status === 0 && first.result, first.out);
if (first.result) {
    check(
        'the clean lanes are merged and the build-breaking one is not, in lane order',
        names(first.result.merged) === 'lane/clean-a,lane/clean-b,lane/ff',
        names(first.result.merged),
    );
    const conflict = first.result.skipped.find((one) => one.branch === 'lane/conflict');
    check(
        'the conflicting lane is skipped for a textual conflict naming the file',
        conflict && conflict.reason.includes('textual conflict') && conflict.reason.includes('shared.txt'),
        JSON.stringify(first.result.skipped),
    );
    const breaker = first.result.skipped.find((one) => one.branch === 'lane/breaks');
    check(
        'the build-breaking lane is skipped for the build, not for a conflict',
        breaker && breaker.reason.includes('build'),
        JSON.stringify(first.result.skipped),
    );
    check(
        'the build ran for the base, the full batch, two prefix probes and the rebuilt result (5 builds)',
        first.builds === 5 && first.result.builds === 5,
        `${first.builds} builds`,
    );

    const chain = git(seat, ['rev-list', '--first-parent', '--reverse', `${tipBefore}..${first.result.tip}`]).split('\n');
    check('the result is three merge commits above the tip', chain.length === 3, chain.join(','));
    let parentOk = true;
    let expectedFirst = tipBefore;
    for (const sha of chain) {
        const parents = git(seat, ['rev-list', '--parents', '-n', '1', sha]).split(' ').slice(1);
        if (parents.length !== 2 || parents[0] !== expectedFirst) parentOk = false;
        expectedFirst = sha;
    }
    check('every merge has the integration tip it landed on as its first parent', parentOk, chain.join(','));
    const readings = chain.map((sha) => git(seat, ['log', '-n', '1', '--format=%(trailers:key=Lane-Reading,valueonly)', sha]).trim());
    check(
        'no merge carries a Lane-Reading trailer: the push asks for a build record, not a reading',
        readings.every((one) => one === ''),
        readings.join(' | '),
    );
    const body = git(seat, ['log', '-n', '1', '--format=%B', chain[0]]);
    check('the merge message lists the lane commit titles', body.includes('add a'), body);
    check('the tree has the clean lanes and not the broken one', fs.existsSync(path.join(seat, 'src', 'c.txt')) && !fs.existsSync(path.join(seat, 'BROKEN')), '');
}
check(
    'without --push the remote integration is where it was',
    git(remote, ['rev-parse', 'integration']) === tipBefore,
    git(remote, ['rev-parse', 'integration']),
);

// --- a lane pinned to the commit its reading was taken on --------------------------
// The lane goes on committing after it was queued; the pin merges the commit that was read, and a
// pin that is not on the branch is no lane to merge.
git(seat, ['checkout', '--quiet', '-B', 'lane/pinned', 'origin/integration']);
write(seat, 'p1.txt', 'read\n');
const pinRead = commit(seat, 'the commit the reading was taken on');
write(seat, 'p2.txt', 'after the reading\n');
commit(seat, 'a commit nobody read');
git(seat, ['checkout', '--quiet', '--detach', 'origin/integration']);
const pinFile = path.join(root, 'pinned.lanes.json');
fs.writeFileSync(pinFile, JSON.stringify([
    { branch: 'lane/pinned', commit: pinRead },
    { branch: 'lane/ff', commit: pinRead },
]));
const pinned = spawnSync(process.execPath, [tool, '--seat', seat, '--lanes', pinFile, '--build', `node "${buildStub}"`, '--no-fetch'], { encoding: 'utf8' });
const pinnedOut = `${pinned.stdout ?? ''}${pinned.stderr ?? ''}`;
const pinnedLine = pinnedOut.split('\n').find((one) => one.startsWith('MERGE_BATCH_RESULT '));
const pinnedResult = pinnedLine ? JSON.parse(pinnedLine.slice('MERGE_BATCH_RESULT '.length)) : null;
check(
    'a pinned lane is merged at the commit that was read, and its later commit does not come with it',
    pinnedResult !== null &&
        pinnedResult.merged.length === 1 &&
        pinnedResult.merged[0].branch === 'lane/pinned' &&
        git(seat, ['rev-parse', `${pinnedResult.merged[0].sha}^2`]) === pinRead &&
        pinnedOut.includes('lane/pinned is merged at') &&
        git(seat, ['ls-tree', '--name-only', pinnedResult.tip]).split('\n').includes('p1.txt') &&
        !git(seat, ['ls-tree', '--name-only', pinnedResult.tip]).split('\n').includes('p2.txt'),
    pinnedOut,
);
check(
    'a pin that is not on its branch is skipped and says so',
    pinnedResult !== null && pinnedResult.skipped.some((one) => one.branch === 'lane/ff' && /is not on \S*lane\/ff/.test(one.reason)),
    JSON.stringify(pinnedResult && pinnedResult.skipped),
);

// A lane named by its bare branch name is the branch as the remote has it. The seat's local branch of
// that name is stale (it stops before the pinned commit); the remote's has the commit, so the pin is
// on the branch and the lane merges.
git(seat, ['checkout', '--quiet', '-B', 'lane/stale', 'origin/integration']);
write(seat, 's1.txt', 'pushed from elsewhere\n');
const stalePin = commit(seat, 'a commit the remote branch has');
git(seat, ['push', '--quiet', 'origin', 'lane/stale:refs/heads/lane/stale']);
git(seat, ['checkout', '--quiet', '--detach', 'origin/integration']);
git(seat, ['branch', '--quiet', '-f', 'lane/stale', 'origin/integration']);
git(seat, ['fetch', '--quiet', 'origin']);
const staleFile = path.join(root, 'stale.lanes.json');
fs.writeFileSync(staleFile, JSON.stringify([{ branch: 'lane/stale', commit: stalePin }]));
const stale = spawnSync(process.execPath, [tool, '--seat', seat, '--lanes', staleFile, '--build', `node "${buildStub}"`, '--no-fetch'], { encoding: 'utf8' });
const staleOut = `${stale.stdout ?? ''}${stale.stderr ?? ''}`;
const staleLine = staleOut.split('\n').find((one) => one.startsWith('MERGE_BATCH_RESULT '));
const staleResult = staleLine ? JSON.parse(staleLine.slice('MERGE_BATCH_RESULT '.length)) : null;
check(
    'a lane named by its branch is read from the remote-tracking branch, not a stale local branch of that name',
    staleResult !== null && staleResult.merged.length === 1 && staleResult.merged[0].branch === 'lane/stale' &&
        git(seat, ['rev-parse', `${staleResult.merged[0].sha}^2`]) === stalePin,
    staleOut,
);

// --- with --push: the remote moves to the tool's tip ---------------------------
// The seat carries the real pre-push hook, so a batch of three merges is pushed through the shape
// and trailer rules the repository enforces, not past them.
const hooksDir = path.resolve(seat, git(seat, ['rev-parse', '--git-path', 'hooks']));
fs.mkdirSync(hooksDir, { recursive: true });
fs.copyFileSync(path.resolve(here, '..', '..', 'scripts', 'hooks', 'pre-push'), path.join(hooksDir, 'pre-push'));
// --- with --push (continued) ---------------------------
// The seat's settings name the host staging; here `CAMEL_STAGING_REMOTE` names it the same way (a
// scratch bare is a staging too), so the push has a mirror to move and this can read it.
process.env.CAMEL_STAGING_REMOTE = staging;
const second = run(['--push']);
delete process.env.CAMEL_STAGING_REMOTE;
check(
    'with --push the remote integration is the tool\'s tip',
    second.status === 0 && second.result && git(remote, ['rev-parse', 'integration']) === second.result.tip,
    second.out,
);
// Only a push that landed has a mirror to move: when the batch never reached the remote, the check
// above owns that failure and this one says so rather than failing twice for one cause.
const mirrored = spawnSync('git', ['-C', staging, 'rev-parse', 'integration'], { encoding: 'utf8' });
const landed = second.result && second.result.pushed ? second.result.tip : '';
check(
    'with --push the host staging carries the same tip (the mirror the bench reads the tip through)',
    !landed || (mirrored.status === 0 && mirrored.stdout.trim() === landed),
    landed
        ? `${(mirrored.stdout || mirrored.stderr || '').trim()} vs ${landed}\n${second.out}`
        : `nothing was pushed, so there is no mirror to check (the check above owns that): ${(mirrored.stdout || mirrored.stderr || '').trim() || 'the staging has no integration'}`,
);

// --- the guard on the staging: the mirror step moves, a push at the name does not -----
// The check above ran with the guard installed: a mirror step that the guard refused would have failed
// it. What the guard is held to here is the other half -- a push straight at `integration` or `develop`
// is refused in words that say where to push instead, and a ref that is not one of those two is let
// through. Both halves matter together: a guard that stops the mirror breaks every batch, and one that
// lets a straight push by is not a guard. If the scratch-ref shape and the guard's rule ever drift
// apart, these are the checks that go red.
const stagingTip = () => (spawnSync('git', ['-C', staging, 'rev-parse', 'integration'], { encoding: 'utf8' }).stdout || '').trim();
const tipBeforeProbe = stagingTip();
execFileSync('git', ['-C', probe, 'fetch', '--quiet', staging, 'integration'], { encoding: 'utf8' });
git(probe, ['reset', '--quiet', '--hard', 'FETCH_HEAD']);
write(probe, 'straight-in.txt', 'a commit pushed at the name itself\n');
const straightIn = commit(probe, 'a commit pushed straight at the staging');
const atIntegration = pushFromProbe('refs/heads/integration', straightIn);
const integrationSaid = `${atIntegration.stderr ?? ''}${atIntegration.stdout ?? ''}`;
check(
    "a push at the staging's integration is refused, in the words that say where to push instead, and it does not land",
    atIntegration.status !== 0 &&
        integrationSaid.includes('this is the staging mirror: integration and develop follow GitHub, push to origin') &&
        stagingTip() === tipBeforeProbe,
    integrationSaid,
);
const atDevelop = pushFromProbe('refs/heads/develop', straightIn);
const developSaid = `${atDevelop.stderr ?? ''}${atDevelop.stdout ?? ''}`;
check(
    "a push at the staging's develop is refused by the same rule, and it does not land",
    atDevelop.status !== 0 &&
        developSaid.includes('this is the staging mirror: integration and develop follow GitHub, push to origin') &&
        spawnSync('git', ['-C', staging, 'rev-parse', '--verify', '--quiet', 'refs/heads/develop'], { encoding: 'utf8' }).status !== 0,
    developSaid,
);
const atScratch = pushFromProbe('refs/camel-mirror/probe', straightIn);
const scratchTip = (spawnSync('git', ['-C', staging, 'rev-parse', 'refs/camel-mirror/probe'], { encoding: 'utf8' }).stdout || '').trim();
check(
    'a ref that is not one of the two names is let through: the mirror carries the commit in under a scratch ref',
    atScratch.status === 0 && scratchTip === straightIn,
    `${atScratch.stderr ?? ''}${atScratch.stdout ?? ''}`,
);
// The other ref the tools push through, and the same shape of check: `camel-remote` carries a checkout in
// under `refs/camel-scratch/<run>` for every run. A guard narrowed to the wrong names -- or widened to
// "everything but branches is a push I should stop" -- breaks every run while the two checks above stay
// green. This is the one that goes red for that.
const atToolScratch = pushFromProbe('refs/camel-scratch/probe', straightIn);
const toolScratchTip = (spawnSync('git', ['-C', staging, 'rev-parse', 'refs/camel-scratch/probe'], { encoding: 'utf8' }).stdout || '').trim();
check(
    'a push at the ref a tool carries a checkout in under (refs/camel-scratch/*) is let through',
    atToolScratch.status === 0 && toolScratchTip === straightIn,
    `${atToolScratch.stderr ?? ''}${atToolScratch.stdout ?? ''}`,
);
spawnSync('git', ['-C', staging, 'update-ref', '-d', 'refs/camel-mirror/probe'], { encoding: 'utf8' });
spawnSync('git', ['-C', staging, 'update-ref', '-d', 'refs/camel-scratch/probe'], { encoding: 'utf8' });

// --- a build that did not run is not a verdict on a lane ----------------------
fs.writeFileSync(path.join(root, 'infra.lanes.json'), JSON.stringify([{ branch: 'lane/breaks' }]));
const infra = spawnSync(
    process.execPath,
    [tool, '--seat', seat, '--lanes', path.join(root, 'infra.lanes.json'), '--build', 'node -e "process.exit(5)"', '--base', 'origin/integration'],
    { encoding: 'utf8' },
);
check(
    'a build that exits with something other than the red code stops the tool (2) and drops no lane',
    infra.status === 2 && !`${infra.stdout}`.includes('dropping'),
    `${infra.stdout}${infra.stderr}`,
);

// --- a build that hangs is ended at its limit and is no verdict on a lane --------
// The stub records its own pid and then sleeps for ten minutes; the tool has to end it (the whole
// tree, the shell that started it included) and report that the build gave no verdict.
const hangStub = path.join(root, 'stub-hang.mjs');
const hangPid = path.join(root, 'hang.pid');
fs.writeFileSync(
    hangStub,
    `import fs from 'node:fs';\n` +
        `fs.writeFileSync(${JSON.stringify(hangPid)}, String(process.pid));\n` +
        `setTimeout(() => {}, 600000);\n`,
);
const remoteAtHang = git(remote, ['rev-parse', 'integration']);
const hung = spawnSync(
    process.execPath,
    [tool, '--seat', seat, '--lanes', lanesFile, '--build', `node "${hangStub}"`, '--build-timeout', '3', '--push', '--base', 'origin/integration'],
    { encoding: 'utf8', timeout: 60000 },
);
const hungOut = `${hung.stdout}${hung.stderr}`;
check(
    'a build that stops finishing steps for --build-timeout seconds stops the tool with exit 2 and says it gave no verdict',
    hung.status === 2 && hungOut.includes('did not run to a verdict') && hungOut.includes('no step finishing') && hungOut.includes('timed out after 3'),
    hungOut,
);
check(
    'a hung build drops no lane and pushes nothing',
    !hungOut.includes('dropping') && git(remote, ['rev-parse', 'integration']) === remoteAtHang && !hungOut.includes('MERGE_BATCH_RESULT'),
    hungOut,
);
const hangingPid = fs.existsSync(hangPid) ? Number(fs.readFileSync(hangPid, 'utf8')) : 0;
const stillThere = (() => {
    if (!hangingPid) return true;
    try {
        process.kill(hangingPid, 0);
        return true;
    } catch {
        return false;
    }
})();
check('the hung build\'s process is gone when the tool returns', hangingPid > 0 && !stillThere, `pid ${hangingPid}`);

// --- an integration tip that does not build is no lane's fault ----------------
// A base that already carries BROKEN makes every prefix of the batch red; the search must not
// blame the first lane, it must say the tip itself is red and stop.
git(maker, ['checkout', '--quiet', '-b', 'red-base', tipBefore]);
write(maker, 'BROKEN', 'x');
commit(maker, 'a tip that does not build');
git(maker, ['push', '--quiet', 'origin', 'red-base']);
const remoteBefore = git(remote, ['rev-parse', 'integration']);
const redBase = run(['--push', '--base', 'origin/red-base']);
check(
    'a base that does not build stops the tool with its own exit code (7)',
    redBase.status === 7,
    redBase.out,
);
check(
    'a red base drops no lane and says the integration tip itself does not build',
    !redBase.out.includes('dropping') && redBase.out.includes('integration tip itself does not build'),
    redBase.out,
);
check(
    'a red base pushes nothing',
    git(remote, ['rev-parse', 'integration']) === remoteBefore && redBase.result === null,
    redBase.out,
);
check('a red base costs the batch build and one build of the base (2 builds)', redBase.builds === 2, `${redBase.builds} builds`);

}

// --- the files a lane adds must reach the merged result -----------------------------
// Each scenario is its own remote. Reverting a lane's merge on integration and merging the lane's
// newer tip leaves the files the first merge added deleted; the tool must stop and name them, and
// must let a deletion by a later lane of the same batch through, naming that lane.
function addedScenario(tag, prepare, baseFiles = { 'base.txt': 'base\n' }, extraArgs = [], buildCommand = `node ${buildStub}`, viaWorktree = false) {
    const dir = path.join(root, `added-${tag}`);
    const bare = path.join(dir, 'remote.git');
    const work = path.join(dir, 'maker');
    const seatDir = path.join(dir, 'seat');
    execFileSync('git', ['init', '--quiet', '--bare', '--initial-branch=integration', bare]);
    execFileSync('git', ['init', '--quiet', '--initial-branch=integration', work]);
    identity(work);
    git(work, ['remote', 'add', 'origin', bare]);
    for (const [rel, text] of Object.entries(baseFiles)) write(work, rel, text);
    commit(work, 'integration tip');
    const branches = prepare(work);
    git(work, ['push', '--quiet', 'origin', '--all']);
    execFileSync('git', ['clone', '--quiet', '-c', 'core.autocrlf=false', bare, seatDir]);
    identity(seatDir);
    for (const name of branches) git(seatDir, ['fetch', '--quiet', 'origin', `${name}:${name}`]);
    let runIn = seatDir;
    if (viaWorktree) {
        runIn = path.join(dir, 'linked');
        git(seatDir, ['worktree', 'add', '--quiet', '--detach', runIn, 'integration']);
        identity(runIn);
    }
    fs.rmSync(buildLog, { force: true });
    const laneArgs = branches.flatMap((name) => ['--lane', name]);
    const result = spawnSync(process.execPath, [tool, '--seat', runIn, ...laneArgs, '--build', buildCommand, ...extraArgs], { encoding: 'utf8' });
    return {
        status: result.status ?? -1,
        out: `${result.stdout ?? ''}${result.stderr ?? ''}`,
        built: fs.existsSync(buildLog),
        seatDir: runIn,
    };
}
function laneOn(work, name, from, files, note) {
    git(work, ['checkout', '--quiet', '-b', name, from]);
    for (const [rel, text] of Object.entries(files)) write(work, rel, text);
    return commit(work, note);
}

if (want('added')) {
const addedPlain = addedScenario('plain', (work) => {
    laneOn(work, 'lane/adds', 'integration', { 'new.txt': 'new\n' }, 'add new.txt');
    git(work, ['checkout', '--quiet', 'integration']);
    return ['lane/adds'];
});
check('a lane that adds a file merges and passes the added-files check', addedPlain.status === 0 && addedPlain.out.includes('merged    1'), addedPlain.out);

const addedReverted = addedScenario('reverted', (work) => {
    const v1 = laneOn(work, 'lane/adds', 'integration', { 'new.txt': 'new\n' }, 'add new.txt');
    git(work, ['checkout', '--quiet', 'integration']);
    git(work, ['merge', '--quiet', '--no-ff', '-m', 'merge the lane', v1]);
    git(work, ['revert', '--quiet', '--no-edit', '-m', '1', 'HEAD']);
    git(work, ['checkout', '--quiet', 'lane/adds']);
    write(work, 'newer.txt', 'newer\n');
    commit(work, 'the lane goes on');
    git(work, ['checkout', '--quiet', 'integration']);
    return ['lane/adds'];
});
check(
    'a lane merged again after its merge was reverted stops the tool before the build, naming the lane and the vanished file',
    addedReverted.status === 2 &&
        !addedReverted.built &&
        addedReverted.out.includes('lane/adds: new.txt') &&
        addedReverted.out.includes('reverted') &&
        addedReverted.out.includes('nothing was built or pushed'),
    addedReverted.out,
);

const addedDeleted = addedScenario('deleted', (work) => {
    const a = laneOn(work, 'lane/adds', 'integration', { 'gone.txt': 'gone\n' }, 'add gone.txt');
    git(work, ['checkout', '--quiet', '-b', 'lane/removes', a]);
    git(work, ['rm', '--quiet', 'gone.txt']);
    git(work, ['commit', '--quiet', '-m', 'delete gone.txt']);
    git(work, ['checkout', '--quiet', 'integration']);
    return ['lane/adds', 'lane/removes'];
});
check(
    'a file a later lane of the batch deletes on purpose passes, and the report names that lane',
    addedDeleted.status === 0 && addedDeleted.out.includes('gone.txt, added by lane/adds, is deleted on purpose by lane/removes'),
    addedDeleted.out,
);

}

if (want('pace')) {
// --- the build is watched for working, not bounded on its total -------------------
// Working is two facts: a step finished (the `[k/n]` line the generator prints) or the tree's compilers
// spending CPU. The first stub prints step lines and waits between them; the second prints nothing at all
// while every core is inside one long compile, which is the case a step-only bound killed. The third
// prints one step and then stops working. `--build-timeout` is the seconds allowed with neither, set to a
// second here so the checks are quick.
const paceLog = path.join(root, 'pace.log');
const paceScript =
    `import fs from 'node:fs';\n` +
    `const total = 6;\n` +
    `for (let i = 1; i <= total; i += 1) {\n` +
    `  process.stdout.write('[' + i + '/' + total + '] step\\n');\n` +
    `  fs.appendFileSync(${JSON.stringify(paceLog)}, i + '\\n');\n` +
    `  Atomics.wait(new Int32Array(new SharedArrayBuffer(4)), 0, 0, 400);\n` +
    `}\n`;
// No step line at all: the stub does arithmetic for longer than the limit, so only its CPU says it works.
const busyScript =
    `const until = Date.now() + 8000;\n` +
    `let spin = 0;\n` +
    `while (Date.now() < until) { spin += Math.sqrt(spin + 1); }\n` +
    `if (spin < 0) process.stdout.write('unreachable\\n');\n`;
const stall = (tag, source, seconds = '3') => {
    const file = path.join(root, `${tag}-build.mjs`);
    fs.writeFileSync(file, source);
    return addedScenario(
        tag,
        (work) => {
            laneOn(work, 'lane/a', 'integration', { 'src/a.txt': 'a\n' }, 'lane/a adds a file');
            git(work, ['checkout', '--quiet', 'integration']);
            return ['lane/a'];
        },
        { 'base.txt': 'base\n' },
        ['--build-timeout', seconds],
        `node "${file}"`,
    );
};
fs.rmSync(paceLog, { force: true });
const paced = stall('build-paced', paceScript);
// The build takes over two seconds in all and never stops finishing steps, so it is not ended.
const pacedSteps = fs.existsSync(paceLog) ? fs.readFileSync(paceLog, 'utf8').split('\n').filter(Boolean) : [];
check(
    'a build that keeps finishing steps is not timed out, however long it takes',
    pacedSteps.length === 6 && !paced.out.includes('timed out'),
    `steps ${JSON.stringify(pacedSteps)}\n${paced.out}`,
);
const busy = stall('build-busy', busyScript, '6');
check(
    'a build with no finished step but a busy tree is not timed out',
    !busy.out.includes('timed out') && busy.out.includes('build (1 merge(s)) exit'),
    busy.out,
);
const stuck = stall('build-stuck', `process.stdout.write('[1/2] working\\n');\nAtomics.wait(new Int32Array(new SharedArrayBuffer(4)), 0, 0, 4000);\n`);
check(
    'a build that stops finishing steps is ended, and both facts are in the message',
    stuck.status !== 0 &&
        stuck.out.includes('timed out after') &&
        stuck.out.includes('no plan run') &&
        stuck.out.includes('last progress [1/2]'),
    stuck.out,
);

}

if (want('format')) {
// --- formatting: the batch formats its own paths, before the build and in the landing commit ---
// The formatter here is a stand-in with the same interface (`--files-from <NUL list>`, and `--base <commit>`,
// without which a committed tree has no changed line to format): it rewrites every
// `*.fmt` path it is handed, and logs the list outside the tree so the run can be checked. A tree that
// carries no formatter is left alone by the tool, so this scenario is the only one that has one.
const fmtLog = path.join(root, 'format.log');
const fmtScript =
    `import fs from 'node:fs';\n` +
    `const i = process.argv.indexOf('--files-from');\n` +
    `if (!/^[0-9a-f]{40}$/.test(process.argv[process.argv.indexOf('--base') + 1] ?? '')) process.exit(0);\n` +
    `const names = fs.readFileSync(process.argv[i + 1], 'utf8').split('\\0').filter(Boolean).sort();\n` +
    `fs.appendFileSync(${JSON.stringify(fmtLog)}, names.join(',') + '\\n');\n` +
    `for (const file of names) if (file.endsWith('.fmt')) fs.writeFileSync(file, 'formatted\\n');\n`;
fs.rmSync(fmtLog, { force: true });
const fmtOne = addedScenario(
    'format',
    (work) => {
        laneOn(work, 'lane/a', 'integration', { 'a.fmt': 'unformatted\n' }, 'lane/a adds an unformatted file');
        git(work, ['checkout', '--quiet', 'integration']);
        return ['lane/a'];
    },
    { 'base.txt': 'base\n', 'scripts/format.js': fmtScript },
);
const fmtCalls = fs.existsSync(fmtLog) ? fs.readFileSync(fmtLog, 'utf8').split('\n').filter(Boolean) : [];
check(
    'the batch hands the formatter its own paths, not the whole tree',
    fmtOne.status === 0 && fmtCalls.length === 1 && fmtCalls[0].includes('a.fmt') && !fmtCalls[0].includes('base.txt'),
    `status ${fmtOne.status}\ncalls: ${JSON.stringify(fmtCalls)}\n${fmtOne.out}`,
);
check(
    'the landing commit carries the formatted file, so the pushed tree is the formatted one',
    fmtOne.status === 0 && fs.readFileSync(path.join(fmtOne.seatDir, 'a.fmt'), 'utf8') === 'formatted\n',
    fmtOne.out,
);
// The same batch in a linked worktree: `<seat>/.git` there is a file pointing at the checkout that owns
// the worktree, so a path built from it is not a directory. The formatting step has to ask git where its
// git directory is, or the list it writes lands nowhere.
const fmtLinked = addedScenario(
    'format-linked',
    (work) => {
        laneOn(work, 'lane/a', 'integration', { 'c.fmt': 'unformatted\n' }, 'lane/a adds another unformatted file');
        git(work, ['checkout', '--quiet', 'integration']);
        return ['lane/a'];
    },
    { 'base.txt': 'base\n', 'scripts/format.js': fmtScript },
    [],
    `node "${buildStub}"`,
    true,
);
check(
    'the formatting step also runs in a linked worktree, where <seat>/.git is a file',
    fmtLinked.status === 0 && fs.readFileSync(path.join(fmtLinked.seatDir, 'c.fmt'), 'utf8') === 'formatted\n',
    `${fmtLinked.out}\nformat.js in the seat: ${fs.existsSync(path.join(fmtLinked.seatDir, 'scripts', 'format.js'))}`,
);
const fmtClean = addedScenario(
    'format-clean',
    (work) => {
        laneOn(work, 'lane/a', 'integration', { 'b.txt': 'already fine\n' }, 'lane/a adds a plain file');
        git(work, ['checkout', '--quiet', 'integration']);
        return ['lane/a'];
    },
    { 'base.txt': 'base\n', 'scripts/format.js': fmtScript },
);
check(
    'a batch the formatter does not change lands on the merge itself, with no extra commit',
    fmtClean.status === 0 && !/formatted/.test(git(fmtClean.seatDir, ['log', '-1', '--format=%s'])),
    git(fmtClean.seatDir, ['log', '-1', '--format=%s']),
);

// --- a lane dropped for a red must not leave its own added file in the staged paths ---
// The formatting step runs before the build, on the batch as it stands then; a lane dropped after it
// takes its own new file out of the tree, and the list the landing commit stages still named that path
// (`git add -A -- <list>` then dies on the pathspec and the batch never reaches its push). Read: the
// batch still lands, the pushed tree is the remaining lane's, and the dropped lane's file is in no tree.
const fmtDrop = addedScenario(
    'format-drop',
    (work) => {
        laneOn(work, 'lane/good', 'integration', { 'src/good.txt': 'good\n' }, 'lane/good adds a file');
        git(work, ['checkout', '--quiet', 'integration']);
        laneOn(
            work,
            'lane/broken',
            'integration',
            { BROKEN: '', 'src/broken.cpp': 'int broken;\n' },
            'lane/broken breaks the build and adds a file of its own',
        );
        git(work, ['checkout', '--quiet', 'integration']);
        return ['lane/good', 'lane/broken'];
    },
    { 'base.txt': 'base\n', 'scripts/format.js': fmtScript },
);
const fmtDropTree = fs.existsSync(fmtDrop.seatDir) ? git(fmtDrop.seatDir, ['ls-tree', '-r', '--name-only', 'HEAD']).split('\n').filter(Boolean) : [];
check(
    'a lane dropped for a red leaves no path of its own in the staged list: the batch still lands',
    fmtDrop.status === 0 && !fmtDrop.out.includes('did not match any files') && fmtDrop.out.includes('dropping lane/broken'),
    fmtDrop.out,
);
check(
    'the pushed tree is the remaining lanes, without the dropped lane’s added file',
    fmtDropTree.includes('src/good.txt') && !fmtDropTree.includes('src/broken.cpp') && !fmtDropTree.includes('BROKEN'),
    `tree: ${JSON.stringify(fmtDropTree)}`,
);

}

// --- generated files: the integration side on conflict, regenerated once at the end ---
// The fake generator writes generated.txt as "files: <names of inputs/*>"; every lane regenerates it from
// its own tree, so two lanes that both add a source conflict on it. The generator logs each call
// outside the tree, and fails when a file named FAIL is in the tree.
const genLog = path.join(root, 'gen.log');
const genScript =
    `import fs from 'node:fs';\n` +
    `const mode = process.argv[2];\n` +
    `fs.appendFileSync(${JSON.stringify(genLog)}, mode + '\\n');\n` +
    `if (fs.existsSync('FAIL')) process.exit(3);\n` +
    `const names = fs.existsSync('inputs') ? fs.readdirSync('inputs').sort().map((n) => n.replace('.txt', '')) : [];\n` +
    `const text = 'files: ' + names.join(' ') + '\\n';\n` +
    `if (mode === 'write') fs.writeFileSync('generated.txt', text);\n` +
    `else process.exit(fs.readFileSync('generated.txt', 'utf8') === text ? 0 : 1);\n`;
const generatedBase = {
    'gen.mjs': genScript,
    'generated.txt': 'files: \n',
    'other.txt': 'other\n',
    'scripts/generated-files.json': JSON.stringify({
        generated: [{ file: 'generated.txt', regenerate: 'node gen.mjs write', check: 'node gen.mjs check' }],
    }),
};
function generatedLane(work, name, extra = {}) {
    const short = name.replace('lane/', '');
    return laneOn(work, name, 'integration', { [`inputs/${short}.txt`]: 'x\n', 'generated.txt': `files: ${short}\n`, ...extra }, `${name} adds a source`);
}
function generatedScenario(tag, prepare) {
    fs.rmSync(genLog, { force: true });
    const outcome = addedScenario(tag, prepare, generatedBase);
    const calls = fs.existsSync(genLog) ? fs.readFileSync(genLog, 'utf8').split('\n').filter(Boolean) : [];
    return { ...outcome, calls, seatDir: path.join(root, `added-${tag}`, 'seat') };
}

if (want('generated')) {
const genTwo = generatedScenario('gen-two', (work) => {
    generatedLane(work, 'lane/a');
    git(work, ['checkout', '--quiet', 'integration']);
    generatedLane(work, 'lane/b');
    git(work, ['checkout', '--quiet', 'integration']);
    return ['lane/a', 'lane/b'];
});
check('two lanes that both changed a generated file are both merged', genTwo.status === 0 && genTwo.out.includes('merged    2') && genTwo.out.includes('skipped   0'), genTwo.out);
check('the file is checked, regenerated once for the batch, checked again after the regeneration, and checked once more on the tree that is pushed', genTwo.calls.join(',') === 'check,write,check,check', genTwo.calls.join(','));

// Two listed files that one command writes and checks: the command reads the whole tree, so it runs once
// for both files and a current file is not rewritten; the gate before the push runs it once more on the
// tree it sends.
const genSharedBase = {
    ...generatedBase,
    'generated2.txt': 'second\n',
    'scripts/generated-files.json': JSON.stringify({
        generated: [
            { file: 'generated.txt', regenerate: 'node gen.mjs write', check: 'node gen.mjs check' },
            { file: 'generated2.txt', regenerate: 'node gen.mjs write', check: 'node gen.mjs check' },
        ],
    }),
};
fs.rmSync(genLog, { force: true });
const genShared = addedScenario(
    'gen-shared',
    (work) => {
        laneOn(work, 'lane/a', 'integration', { 'inputs/a.txt': 'x\n', 'generated.txt': 'files: a\n', 'generated2.txt': 'second, a\n' }, 'lane/a adds a source');
        git(work, ['checkout', '--quiet', 'integration']);
        return ['lane/a'];
    },
    genSharedBase,
);
const sharedCalls = fs.existsSync(genLog) ? fs.readFileSync(genLog, 'utf8').split('\n').filter(Boolean) : [];
check('files that share one command are checked by it once per tree, and neither is rewritten', genShared.status === 0 && sharedCalls.join(',') === 'check,check', `${genShared.out}\n${sharedCalls.join(',')}`);
const genTip = git(genTwo.seatDir, ['rev-parse', 'HEAD']);
check(
    'the tree holds the regenerated file, with both lanes sources',
    fs.readFileSync(path.join(genTwo.seatDir, 'generated.txt'), 'utf8') === 'files: a b\n',
    fs.readFileSync(path.join(genTwo.seatDir, 'generated.txt'), 'utf8'),
);
check(
    'the regeneration is one merge commit with no Lane-Reading trailer',
    git(genTwo.seatDir, ['rev-list', '--parents', '-n', '1', genTip]).split(' ').length === 3 &&
        git(genTwo.seatDir, ['log', '-n', '1', '--format=%s', genTip]) === 'generated files checked and regenerated on the merged tree' &&
        git(genTwo.seatDir, ['log', '-n', '1', '--format=%(trailers:key=Lane-Reading,valueonly)', genTip]).trim() === '',
    git(genTwo.seatDir, ['log', '-n', '1', '--format=%B', genTip]),
);

const genMixed = generatedScenario('gen-mixed', (work) => {
    generatedLane(work, 'lane/x', { 'other.txt': 'other, lane edit\n' });
    git(work, ['checkout', '--quiet', 'integration']);
    write(work, 'other.txt', 'other, integration edit\n');
    write(work, 'generated.txt', 'files: integration\n');
    commit(work, 'integration edits both files');
    return ['lane/x'];
});
check(
    'a lane that conflicts in a listed file and in an unlisted one is skipped, naming both files',
    genMixed.status === 0 &&
        genMixed.out.includes('merged    0') &&
        genMixed.out.includes('textual conflict in generated.txt, other.txt') &&
        genMixed.calls.length === 0,
    genMixed.out,
);

const genFail = generatedScenario('gen-fail', (work) => {
    generatedLane(work, 'lane/a', { FAIL: 'x\n' });
    git(work, ['checkout', '--quiet', 'integration']);
    generatedLane(work, 'lane/b');
    git(work, ['checkout', '--quiet', 'integration']);
    return ['lane/a', 'lane/b'];
});
check(
    'a failing regeneration stops the tool, names the file and the command, and pushes nothing',
    genFail.status === 2 &&
        genFail.out.includes('regenerate of generated.txt failed') &&
        genFail.out.includes('node gen.mjs write') &&
        !genFail.out.includes('merge-batch summary'),
    genFail.out,
);

// A regenerate that exits 0 and leaves the file as it was does not make it current: the check run after it
// is red, so the batch stops, names the file and the check, and pushes nothing.
const stuckScript =
    `import fs from 'node:fs';\n` +
    `if (process.argv[2] === 'write') process.exit(0);\n` +
    `process.exit(fs.existsSync('STUCK') ? 1 : 0);\n`;
const genStuck = addedScenario(
    'gen-stuck',
    (work) => {
        laneOn(work, 'lane/a', 'integration', { STUCK: 'x\n', 'inputs/a.txt': 'x\n' }, 'lane/a makes the check red');
        git(work, ['checkout', '--quiet', 'integration']);
        return ['lane/a'];
    },
    { ...generatedBase, 'gen.mjs': stuckScript },
);
const stuckMerges = git(path.join(root, 'added-gen-stuck', 'remote.git'), ['rev-list', '--merges', '--count', 'integration']);
check(
    'a regenerate that exits 0 without making the file current stops the tool and pushes nothing',
    genStuck.status === 2 &&
        genStuck.out.includes('generated.txt regenerated and still not current') &&
        genStuck.out.includes('node gen.mjs check') &&
        !genStuck.out.includes('merge-batch summary') &&
        stuckMerges === '0',
    `${genStuck.out}\nmerges on the remote: ${stuckMerges}`,
);

}

if (want('records')) {
// A lane's own commit that changes only generated files is carried: the batch regenerates those files
// on the merged tree anyway. One that changes only records in the reports or work-item directories
// stops the lane before the build, with the commit's hash and title.
const noiseGenerated = generatedScenario('noise-gen', (work) => {
    git(work, ['checkout', '--quiet', '-b', 'lane/noisy', 'integration']);
    write(work, 'src/real.cpp', 'int real() {}\n');
    commit(work, 'the real change');
    write(work, 'generated.txt', 'files: regenerated by the lane\n');
    commit(work, 'regenerate the table on the lane');
    git(work, ['checkout', '--quiet', 'integration']);
    return ['lane/noisy'];
});
const noiseGenSha = git(noiseGenerated.seatDir, ['log', '-1', '--format=%h', 'lane/noisy']);
check(
    'a lane with a commit that changes only a generated file is merged, not skipped',
    noiseGenerated.status === 0 && noiseGenerated.out.includes('merged    1') && !noiseGenerated.out.includes(noiseGenSha),
    noiseGenerated.out,
);
const noiseRecords = addedScenario('noise-records', (work) => {
    git(work, ['checkout', '--quiet', '-b', 'lane/records', 'integration']);
    write(work, 'src/real.cpp', 'int real() {}\n');
    commit(work, 'the real change');
    write(work, 'internal/reports/reading.md', 'a reading\n');
    write(work, 'internal/work/x/history.md', 'a record\n');
    commit(work, 'write the reading page');
    git(work, ['checkout', '--quiet', 'integration']);
    return ['lane/records'];
});
check(
    'a lane with a commit that changes only files under internal/reports/ and internal/work/ is skipped, naming the commit and its title',
    noiseRecords.status === 0 && noiseRecords.out.includes('merged    0') && !noiseRecords.built && noiseRecords.out.includes('write the reading page'),
    noiseRecords.out,
);
// A branch named by --records-branch delivers pages and records as its content: the same commits
// merge, and only that one check is relaxed for it.
const recordsBranch = addedScenario('records-branch', (work) => {
    git(work, ['checkout', '--quiet', '-b', 'lane/records', 'integration']);
    write(work, 'src/real.cpp', 'int real() {}\n');
    commit(work, 'the real change');
    write(work, 'internal/work/x/history.md', 'a record\n');
    commit(work, 'write the item record');
    git(work, ['checkout', '--quiet', 'integration']);
    return ['lane/records'];
}, { 'base.txt': 'base\n' }, ['--records-branch', 'lane/records']);
check(
    'a branch named by --records-branch merges with its record-only commits',
    recordsBranch.status === 0 && recordsBranch.out.includes('merged    1') && !recordsBranch.out.includes('change only generated files or records'),
    recordsBranch.out,
);
// A page written under internal/work/ (a design, a plan) is not a record: a commit of only that page
// merges without --records-branch.
const designPage = addedScenario('design-page', (work) => {
    git(work, ['checkout', '--quiet', '-b', 'lane/design', 'integration']);
    write(work, 'src/real.cpp', 'int real() {}\n');
    commit(work, 'the real change');
    write(work, 'internal/work/x/design.cn.md', 'a design page\n');
    commit(work, 'write the design page');
    git(work, ['checkout', '--quiet', 'integration']);
    return ['lane/design'];
});
check(
    'a lane whose own commit only writes a design page under internal/work/ merges: a page is not a record',
    designPage.status === 0 && designPage.out.includes('merged    1') && !designPage.out.includes('change only generated files or records'),
    designPage.out,
);
// A commit that mixes such files with code is not noise: the lane merges. Another lane's commit that
// came in by a merge, and is only a record, is not the lane's own commit.
const noiseMixed = generatedScenario('noise-mixed', (work) => {
    git(work, ['checkout', '--quiet', '-b', 'lane/mixed', 'integration']);
    write(work, 'src/real.cpp', 'int real() {}\n');
    write(work, 'generated.txt', 'files: mixed\n');
    write(work, 'internal/reports/note.md', 'a note\n');
    commit(work, 'code beside a generated file and a record');
    git(work, ['checkout', '--quiet', '-b', 'side', 'integration']);
    write(work, 'internal/reports/other.md', 'a record of someone else\n');
    commit(work, 'someone else records a reading');
    git(work, ['checkout', '--quiet', 'lane/mixed']);
    write(work, 'more.txt', 'more\n');
    commit(work, 'more code');
    git(work, ['merge', '--quiet', '--no-ff', '-m', 'merge side into the lane', 'side']);
    git(work, ['checkout', '--quiet', 'integration']);
    return ['lane/mixed'];
});
check(
    'a mixed commit does not stop the lane, and a record that came in by a merge is not read as the lane\'s own',
    noiseMixed.out.includes('build (1 merge(s))') && !noiseMixed.out.includes('change only generated files'),
    noiseMixed.out,
);

// A lane that touches no code (pages, reports, records) is delivered as it is, however its commits are
// cut: the check judges only a lane that reaches the build, the cases or the tools.
const noiseDocs = addedScenario('noise-docs', (work) => {
    git(work, ['checkout', '--quiet', '-b', 'lane/report', 'integration']);
    write(work, 'internal/reports/page.md', 'a page\n');
    commit(work, 'reports: the page');
    write(work, 'internal/work/x/history.md', 'a record\n');
    commit(work, 'work: the record of the page');
    git(work, ['checkout', '--quiet', 'integration']);
    return ['lane/report'];
});
check(
    'a lane of only reports and records, with record-only commits, is merged as it is',
    noiseDocs.status === 0 && noiseDocs.out.includes('merged    1') && !noiseDocs.out.includes('change only generated files'),
    noiseDocs.out,
);

}

if (want('seat')) {
// --- the seat is read as a committed tree, or the batch does not start ------
// A batch names a commit and reads that commit: a path no commit holds is read by the build and the
// plan run while the push carries only the commits. The readings below are the guard's contract -- a
// dirty seat stops it before the build and the list names every path, whatever kind of path it is; a
// clean seat starts as before; and ignored build output is not a dirty seat.
function guardScenario(tag, prepare) {
    const dir = path.join(root, `guard-${tag}`);
    const bare = path.join(dir, 'remote.git');
    const work = path.join(dir, 'maker');
    const seatDir = path.join(dir, 'seat');
    execFileSync('git', ['init', '--quiet', '--bare', '--initial-branch=integration', bare]);
    execFileSync('git', ['init', '--quiet', '--initial-branch=integration', work]);
    identity(work);
    git(work, ['remote', 'add', 'origin', bare]);
    write(work, 'base.txt', 'base\n');
    // The repository's own arrangement: the build and the test output are ignored, and they exist in
    // the seat after a build whether or not anyone committed anything.
    write(work, '.gitignore', 'out/\ntest/results/\n');
    commit(work, 'integration tip');
    const branches = prepare(work);
    git(work, ['push', '--quiet', 'origin', '--all']);
    execFileSync('git', ['clone', '--quiet', '-c', 'core.autocrlf=false', bare, seatDir]);
    identity(seatDir);
    for (const name of branches) git(seatDir, ['fetch', '--quiet', 'origin', `${name}:${name}`]);
    const laneArgs = branches.flatMap((name) => ['--lane', name]);
    return {
        seat: seatDir,
        run: (extra = [], env = process.env) => {
            fs.rmSync(buildLog, { force: true });
            const result = spawnSync(process.execPath, [tool, '--seat', seatDir, ...laneArgs, '--build', `node "${buildStub}"`, ...extra], {
                encoding: 'utf8',
                env,
            });
            return {
                status: result.status ?? -1,
                out: `${result.stdout ?? ''}${result.stderr ?? ''}`,
                builds: fs.existsSync(buildLog) ? fs.readFileSync(buildLog, 'utf8').split('\n').filter(Boolean).length : 0,
            };
        },
    };
}

const guarded = guardScenario('seat', (work) => {
    laneOn(work, 'lane/adds', 'integration', { 'new.txt': 'new\n' }, 'add new.txt');
    git(work, ['checkout', '--quiet', 'integration']);
    return ['lane/adds'];
});

write(guarded.seat, 'uncommitted-note.txt', 'a note nobody committed\n');
const dirtyUntracked = guarded.run();
check(
    'an untracked file stops the batch before the build, and the diagnosis names the file',
    dirtyUntracked.status === 2 &&
        dirtyUntracked.builds === 0 &&
        dirtyUntracked.out.includes('reads only committed trees') &&
        dirtyUntracked.out.includes('uncommitted-note.txt') &&
        !dirtyUntracked.out.includes('merged    1'),
    dirtyUntracked.out,
);

fs.rmSync(path.join(guarded.seat, 'uncommitted-note.txt'));
fs.appendFileSync(path.join(guarded.seat, 'base.txt'), 'edited in the seat\n');
const dirtyTracked = guarded.run();
check(
    'an edit to a tracked file stops it as well, with the file in the list and the reason stated',
    dirtyTracked.status === 2 &&
        dirtyTracked.builds === 0 &&
        dirtyTracked.out.includes('reads only committed trees') &&
        dirtyTracked.out.includes('base.txt'),
    dirtyTracked.out,
);
git(guarded.seat, ['checkout', '--', 'base.txt']);

// A record a seat holds but has not committed is the same kind of path: the batch reads the commit,
// so the records a seat writes before a batch are committed first.
write(guarded.seat, 'internal/work/item/history.md', 'a record written in the seat\n');
const dirtyRecord = guarded.run();
check(
    'a record the seat has not committed stops it too, so the seat commits its records before a batch',
    dirtyRecord.status === 2 &&
        dirtyRecord.builds === 0 &&
        dirtyRecord.out.includes('reads only committed trees') &&
        dirtyRecord.out.includes('internal/work/item/history.md'),
    dirtyRecord.out,
);
fs.rmSync(path.join(guarded.seat, 'internal'), { recursive: true, force: true });

// The build's own output is not work: it exists after every build and the seat is still clean.
write(guarded.seat, 'out/latest/build-info.json', '{}\n');
write(guarded.seat, 'test/results/run/summary.json', '{}\n');
const ignoredOnly = guarded.run();
check(
    'ignored build output is not a dirty seat: the batch starts and merges the lane',
    ignoredOnly.status === 0 && ignoredOnly.out.includes('merged    1') && !ignoredOnly.out.includes('reads only committed trees'),
    ignoredOnly.out,
);

const afterClean = guarded.run();
check(
    'with every path committed or gone, the seat reads as before',
    afterClean.status === 0 && !afterClean.out.includes('reads only committed trees'),
    afterClean.out,
);

// A push is checked by the seat's own hook -- `core.hooksPath` is relative, so it resolves to the
// seat's `.husky/_`, and a seat made by `git worktree add` has none. Git reads a hooks directory
// that is not there as "there are no hooks": the push runs, and the arrival rule, the develop lock,
// the merge record and the trace check are all skipped with nothing said.
const unhooked = guardScenario('unhooked', (work) => {
    laneOn(work, 'lane/adds', 'integration', { 'new.txt': 'new\n' }, 'add new.txt');
    return ['lane/adds'];
});
git(unhooked.seat, ['config', 'core.hooksPath', '.husky/_']);
const noHook = unhooked.run(['--push']);
check(
    'a seat that would push with no hook is refused before the build, and the message names the tree and the count',
    noHook.status === 2 &&
        noHook.builds === 0 &&
        noHook.out.includes('has no push hook') &&
        noHook.out.includes('files in it') &&
        noHook.out.includes(unhooked.seat) &&
        noHook.out.includes('CAMEL_ALLOW_NO_HOOKS=1'),
    noHook.out,
);

// The escape is explicit and says what it costs: the batch runs and its push is unchecked.
const noHookAllowed = unhooked.run(['--push'], { ...process.env, CAMEL_ALLOW_NO_HOOKS: '1' });
check(
    'the switch is the only way past it, and it says the push it makes is unchecked',
    noHookAllowed.out.includes('CAMEL_ALLOW_NO_HOOKS=1') && noHookAllowed.out.includes('nothing this batch pushes will be checked'),
    noHookAllowed.out,
);

}

if (!process.env.KEEP_TMP) fs.rmSync(root, { recursive: true, force: true });

const failed = checks.filter((one) => !one.holds);
for (const one of failed) {
    console.log(`FAIL  ${one.name}`);
    console.log(`      ${one.detail.split('\n').filter(Boolean).slice(0, 8).join('\n      ')}`);
}
console.log(`merge-batch: ${checks.length} checks, ${failed.length} failed`);
process.exit(failed.length === 0 ? 0 : 1);
