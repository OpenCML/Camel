// Copyright (c) the OpenCML Organization
// SPDX-License-Identifier: MIT

/**
 * `scripts/merge-batch.mjs` must say when landing a lane would revert a file, and must not call that
 * "changes nothing".
 *
 * The two states are easy to confuse and must read differently. A lane whose change is already in the
 * tree it is merged onto adds nothing: `changes nothing`, a plain skip. A lane whose version of a file
 * is *behind* that tree -- the tree carries the lane's edit plus a later change of its own, so a true
 * merge keeps the tree's whole newer version -- is not the same statement: resolving that file toward
 * the lane would undo the later change, so the result must name the file and a human must decide.
 *
 * The fixture is one bare remote, a maker and a seat. Both lanes change `internal/work/` records only,
 * so the batch needs neither a build nor a plan run (a stub build is passed all the same, and must not
 * be reached). The first two lanes branched from the same base:
 *
 * The behind lane: its version of the page is then superseded on the tip -- the tip takes the lane's line
 *   *and* changes the page's footer, so the tip's version contains the lane's and a true merge keeps the
 *   tip's whole version -- and it adds a record of its own, a real contribution of its own. Its page is
 *   behind, so the lane "needs a human": skipped by default, merged only with `--allow-revert`, and
 *   always printed as a `would revert:` line naming the page.
 * The same-content lane: it adds an entry record with exactly the text the tip already has, so
 *   its content is already in the tip: `changes nothing`, and no `would revert:` line.
 *
 * Read from the result: the `would revert:` line names the file and says why; the default run merges
 * neither lane, leaves the seat where it was and pushes nothing; the behind lane's skip reason names
 * its file and `--allow-revert`, while the same-content lane still says "changes nothing"; and with
 * `--allow-revert` the behind lane lands (a merge commit whose second parent is the lane's commit, its
 * extra record present) while its page keeps the tip's newer version and the warning line is still
 * printed.
 *
 * Exit: 0 when every check holds, 1 when one does not.
 */
import './git-env.mjs';
import fs from 'node:fs';
import os from 'node:os';
import path from 'node:path';
import { execFileSync, spawnSync } from '../../scripts/lib/child-process.mjs';
import { fileURLToPath } from 'node:url';

const here = path.dirname(fileURLToPath(import.meta.url));
const tool = path.resolve(here, '..', '..', 'scripts', 'merge-batch.mjs');

// The scratch repositories are the whole world of this file: a base in the caller's environment would
// make `--changed` answer about a tree they never had.
delete process.env.CAMEL_TEST_BASE;

const checks = [];
function check(name, holds, detail) {
    checks.push({ name, holds: Boolean(holds), detail: detail ?? '' });
}

function git(dir, args) {
    return execFileSync('git', ['-C', dir, ...args], { encoding: 'utf8' }).replace(/\n+$/, '');
}

function showed(dir, args) {
    const run = spawnSync('git', ['-C', dir, ...args], { encoding: 'utf8' });
    return { ok: run.status === 0, out: run.stdout ?? '', err: run.stderr ?? '' };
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
    git(dir, ['config', 'user.name', 'merge-batch revert test']);
    git(dir, ['config', 'user.email', 'merge-batch-revert@example.invalid']);
    git(dir, ['config', 'core.autocrlf', 'false']);
    git(dir, ['config', 'commit.gpgsign', 'false']);
}

const root = fs.mkdtempSync(path.join(os.tmpdir(), 'merge-batch-revert-'));
const remote = path.join(root, 'remote.git');
const maker = path.join(root, 'maker');
const seat = path.join(root, 'seat');
const buildStub = path.join(root, 'stub-build.mjs');
const buildLog = path.join(root, 'builds.log');

fs.writeFileSync(
    buildStub,
    `import fs from 'node:fs';\n` +
        `fs.appendFileSync(${JSON.stringify(buildLog)}, 'build\\n');\n` +
        `process.exit(0);\n`,
);

const page = (head, foot) => `${head}\nmiddle\nmiddle\nmiddle\n${foot}\n`;

execFileSync('git', ['init', '--quiet', '--bare', '--initial-branch=integration', remote]);
execFileSync('git', ['init', '--quiet', '--initial-branch=integration', maker]);
identity(maker);
git(maker, ['remote', 'add', 'origin', remote]);
write(maker, 'internal/work/page.md', page('old', 'footer'));
write(maker, 'internal/work/wide.md', page('wide', 'footer'));
const root0 = commit(maker, 'the integration tip the lanes branched from');
git(maker, ['push', '--quiet', 'origin', 'integration']);

// The behind lane: its version of the page, and one record of its own.
git(maker, ['checkout', '--quiet', '-b', 'lane/behind', root0]);
write(maker, 'internal/work/page.md', page('old lane', 'footer'));
write(maker, 'internal/work/extra.md', 'extra\n');
const behindSha = commit(maker, 'records: say the lane line and add the extra record');
git(maker, ['push', '--quiet', 'origin', 'lane/behind']);

// The tip moves on with the lane's line *and* a decision of its own on the same page, so the tip's
// version of that file contains the lane's and adds a later change elsewhere in it.
git(maker, ['checkout', '--quiet', 'integration']);
write(maker, 'internal/work/page.md', page('old lane', 'footer with the decision'));
write(maker, 'internal/work/entry.md', 'entry\n');
commit(maker, 'records: the lane line and the decision; a new entry');
git(maker, ['push', '--quiet', 'origin', 'integration']);

// The same-content lane: the same entry the tip already carries, from the same base.
git(maker, ['checkout', '--quiet', '-b', 'lane/same', root0]);
write(maker, 'internal/work/entry.md', 'entry\n');
commit(maker, 'records: add the entry');
git(maker, ['push', '--quiet', 'origin', 'lane/same']);

// The crossed lane: it merged the wide branch into the tip on its own, and so did the tip, which then
// changed the wide branch's page again. The two have two common ancestors, and the page the lane holds
// is the wide branch's, not a writing of the lane.
git(maker, ['checkout', '--quiet', '-b', 'wide', root0]);
write(maker, 'internal/work/wide.md', page('wide, rewritten', 'footer'));
// Older than the other common ancestor, so a reading that takes one ancestor alone takes the other.
process.env.GIT_COMMITTER_DATE = '2020-01-01T00:00:00Z';
commit(maker, 'records: rewrite the wide page');
delete process.env.GIT_COMMITTER_DATE;
git(maker, ['checkout', '--quiet', '-b', 'lane/crossed', 'integration']);
git(maker, ['merge', '--quiet', '--no-ff', '-m', 'the wide branch, merged by the lane', 'wide']);
write(maker, 'internal/work/crossed.md', 'crossed\n');
commit(maker, 'records: add the crossed record');
git(maker, ['push', '--quiet', 'origin', 'lane/crossed']);
git(maker, ['checkout', '--quiet', 'integration']);
git(maker, ['merge', '--quiet', '--no-ff', '-m', 'the wide branch, merged by the tip', 'wide']);
write(maker, 'internal/work/wide.md', page('wide, rewritten', 'footer changed later'));
commit(maker, 'records: change the wide page again');
git(maker, ['push', '--quiet', 'origin', 'integration']);

execFileSync('git', ['clone', '--quiet', '-c', 'core.autocrlf=false', remote, seat]);
identity(seat);
for (const name of ['lane/behind', 'lane/same', 'lane/crossed']) git(seat, ['fetch', '--quiet', 'origin', `${name}:${name}`]);

const lanesFile = path.join(root, 'lanes.json');
fs.writeFileSync(
    lanesFile,
    JSON.stringify([
        { branch: 'lane/behind' },
        { branch: 'lane/same' },
    ]),
);

function run(extra) {
    fs.rmSync(buildLog, { force: true });
    const result = spawnSync(process.execPath, [tool, '--seat', seat, '--lanes', lanesFile, '--build', `node "${buildStub}"`, ...extra], {
        encoding: 'utf8',
    });
    const out = `${result.stdout ?? ''}${result.stderr ?? ''}`;
    const line = out.split('\n').find((one) => one.startsWith('MERGE_BATCH_RESULT '));
    return {
        status: result.status ?? -1,
        out,
        result: line ? JSON.parse(line.slice('MERGE_BATCH_RESULT '.length)) : null,
        builds: fs.existsSync(buildLog) ? fs.readFileSync(buildLog, 'utf8').split('\n').filter(Boolean).length : 0,
    };
}

const remoteTip = () => git(remote, ['rev-parse', 'integration']);
const tipBefore = remoteTip();
const before = git(seat, ['rev-parse', 'HEAD']);

// --- the default: the behind lane is refused with its file named, and nothing is merged -----------
const refused = run([]);
check('the run finishes without error even though a lane was refused (exit 0)', refused.status === 0, refused.out.slice(0, 4000));
check(
    'the result names the file the merge would revert',
    refused.result?.skipped?.some((one) => one.branch === 'lane/behind' && one.revert?.includes('internal/work/page.md')),
    JSON.stringify(refused.result?.skipped ?? null),
);
const wouldRevertLine = refused.out
    .split('\n')
    .find((one) => one.startsWith('merge-batch: would revert: internal/work/page.md'));
check(
    'the printed line starts exactly `merge-batch: would revert: <file>` and says why',
    wouldRevertLine && wouldRevertLine.includes('behind the tree it is merged onto'),
    wouldRevertLine ?? refused.out.slice(0, 4000),
);
const behindSkip = refused.result?.skipped?.find((one) => one.branch === 'lane/behind');
check(
    'the behind lane is skipped as one that needs a human, naming its file and --allow-revert',
    behindSkip &&
        behindSkip.reason.includes('would revert 1 file(s): internal/work/page.md') &&
        behindSkip.reason.includes('needs a human') &&
        behindSkip.reason.includes('--allow-revert'),
    JSON.stringify(behindSkip ?? null),
);
const sameSkip = refused.result?.skipped?.find((one) => one.branch === 'lane/same');
check(
    'the lane whose content is already in the tip still says `changes nothing`, not `would revert`',
    sameSkip && sameSkip.reason.includes('the merge changes nothing') && (sameSkip.revert ?? []).length === 0,
    JSON.stringify(sameSkip ?? null),
);
check(
    'no `would revert:` line is printed for the lane whose content is the tip\'s',
    !refused.out.split('\n').some((one) => one.startsWith('merge-batch: would revert: internal/work/entry.md')),
    refused.out.slice(0, 4000),
);
check('the default run merges nothing', (refused.result?.merged ?? []).length === 0, JSON.stringify(refused.result?.merged ?? null));
check('the seat is left where it was', git(seat, ['rev-parse', 'HEAD']) === before, git(seat, ['rev-parse', 'HEAD']));
check('the remote is untouched without --push', remoteTip() === tipBefore, `${tipBefore} -> ${remoteTip()}`);
check('no build was run: the batch changes no path the build reads', refused.builds === 0, `${refused.builds} builds`);

// --- with --allow-revert: the behind lane lands, and the warning is still printed ------------------
const allowed = run(['--allow-revert']);
check('the run with --allow-revert finishes (exit 0)', allowed.status === 0, allowed.out.slice(0, 4000));
check(
    'with --allow-revert the behind lane is merged at its own commit',
    allowed.result?.merged?.some((one) => one.branch === 'lane/behind'),
    JSON.stringify(allowed.result?.merged ?? null),
);
const landedTip = allowed.result?.tip ?? '';
const mergeShas = git(seat, ['rev-list', '--merges', '--first-parent', `${before}..${landedTip}`])
    .split('\n')
    .filter(Boolean);
check(
    'the merge commit takes the lane\'s commit as its second parent',
    mergeShas.some((sha) => git(seat, ['rev-parse', `${sha}^2`]) === behindSha),
    mergeShas.join(','),
);
check(
    'the lane\'s own record is in the landed tree',
    showed(seat, ['cat-file', '-e', `${landedTip}:internal/work/extra.md`]).ok,
    landedTip,
);
check(
    'the behind page keeps the tip\'s newer version, so the decision is not undone',
    showed(seat, ['show', `${landedTip}:internal/work/page.md`]).out === page('old lane', 'footer with the decision'),
    showed(seat, ['show', `${landedTip}:internal/work/page.md`]).out,
);
check(
    'the warning line is printed even when the lane is allowed through',
    allowed.out.split('\n').some((one) => one.startsWith('merge-batch: would revert: internal/work/page.md')),
    allowed.out.slice(0, 4000),
);
fs.writeFileSync(lanesFile, JSON.stringify([{ branch: 'lane/crossed' }]));
const crossed = run([]);
check('the crossed lane has two common ancestors with the tip', git(seat, ['merge-base', '--all', 'origin/integration', 'lane/crossed']).split('\n').length === 2);
check(
    'a page both sides took from the same branch is not a revert, and the lane lands with the tip\'s later version',
    (crossed.result?.merged ?? []).length === 1 && !crossed.out.includes('would revert:') && git(seat, ['show', 'HEAD:internal/work/wide.md']).includes('footer changed later'),
    crossed.out.slice(0, 4000),
);
check('the allowed run still pushes nothing without --push', remoteTip() === tipBefore, `${tipBefore} -> ${remoteTip()}`);

if (!process.env.KEEP_TMP) fs.rmSync(root, { recursive: true, force: true });

const failed = checks.filter((one) => !one.holds);
for (const one of failed) {
    console.log(`FAIL  ${one.name}`);
    console.log(`      ${one.detail.split('\n').filter(Boolean).slice(0, 8).join('\n      ')}`);
}
console.log(`merge-batch revert: ${checks.length} checks, ${failed.length} failed`);
process.exit(failed.length === 0 ? 0 : 1);
