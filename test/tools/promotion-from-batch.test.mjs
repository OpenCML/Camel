// Copyright (c) the OpenCML Organization
// SPDX-License-Identifier: MIT

/**
 * `promote.mjs start --from-batch` on its real path: a whole-layer reading the merge seat took stands
 * in for the layer, the comparison follows, and the `records` phase writes the report.
 *
 * The bug this pins was one identifier in that phase (`batchReading` instead of `config.batchReading`):
 * the reading is picked inside one function, and the phase that counts the reds a lane owns reads the
 * one the run put on `config`. The whole `--from-batch` promotion died at `[phase] records` with
 * `[error] batchReading is not defined`, after the measurement and the comparison had already been
 * spent. Unit-testing `findBatchReading` cannot see it: the unit is fine, the phase is what crashed.
 *
 * The reading here is a scratch repository built from this tree, so the test exercises the script as
 * the promotion runs it, with a state directory of its own and no publish. Three readings:
 *
 *   1. the log says the merge batch's whole-layer reading was reused;
 *   2. the log never says `batchReading is not defined`;
 *   3. the phase reaches `records` and the reds are counted there (`[attributed] ... name a lane`).
 *
 * Usage: node test/tools/promotion-from-batch.test.mjs
 * Exit: 0 when every reading holds, 1 otherwise.
 */
import fs from 'node:fs'
import os from 'node:os'
import path from 'node:path'
import { execFileSync, spawnSync } from 'node:child_process'
import { fileURLToPath } from 'node:url';

const here = path.dirname(fileURLToPath(import.meta.url));
const root = path.resolve(here, '..', '..');

const checks = [];
function check(name, holds, detail) {
    checks.push({ name, holds: Boolean(holds), detail: detail ?? '' });
}

const work = fs.mkdtempSync(path.join(os.tmpdir(), 'promotion-from-batch-'));
const tree = path.join(work, 'tree');
fs.mkdirSync(tree, { recursive: true });

function git(dir, args) {
    return execFileSync('git', ['-C', dir, ...args], { encoding: 'utf8' }).trim();
}

let log = '';
let status = -1;
try {
    // The tree under test is this commit: the promotion refuses to measure a tip its own scripts do not
    // match, and the point here is the phase after the measurement, not the refusal before it.
    const tar = path.join(work, 'tree.tar');
    execFileSync('git', ['-C', root, 'archive', '--format=tar', '-o', tar, 'HEAD']);
    const untar = spawnSync('tar', ['-xf', tar, '-C', tree], { encoding: 'utf8' });
    if (untar.status !== 0) throw new Error(`tar could not unpack the tree: ${untar.stderr}`);

    git(tree, ['init', '--quiet', '-b', 'develop']);
    git(tree, ['config', 'user.email', 'promotion@example.invalid']);
    git(tree, ['config', 'user.name', 'promotion test']);
    git(tree, ['add', '-A']);
    git(tree, ['commit', '--quiet', '-m', 'the tip the batch reading covers']);
    const tip = git(tree, ['rev-parse', 'HEAD']);
    const treeSha = git(tree, ['rev-parse', 'HEAD^{tree}']);

    // What the merge seat leaves: the whole layer, one new red, and the lane that owns it.
    const record = path.join(tree, '.git', 'camel-read', `${tip}.lane`);
    fs.mkdirSync(path.dirname(record), { recursive: true });
    fs.writeFileSync(
        record,
        [
            `commit=${tip}`,
            `tree=${treeSha}`,
            'mode=named',
            'dirty=0',
            'cases=whole',
            'plans=test/plans',
            'tier=fast',
            'total=9000',
            'pass=8999',
            'fail=1',
            'new=1',
            'red=runtime.cost_probes\tcost_probes.commit_counts\ttest/plans/smoke/runtime.plan.toml\t',
            'attribute=runtime.cost_probes/cost_probes.commit_counts\trun-lane\tlane/fixture\t',
            '',
        ].join('\n'),
    );

    const state = path.join(work, 'state');
    const started = spawnSync(
        process.execPath,
        [path.join(tree, 'scripts', 'promote.mjs'), 'start', '--from-batch', '--tip', tip, '--repo', tree, '--state-dir', state],
        { encoding: 'utf8' },
    );
    status = started.status ?? -1;

    // The worker runs detached; its log is the only place the phases say anything.
    const deadline = Date.now() + 180_000;
    let file = '';
    while (Date.now() < deadline) {
        const found = [];
        const walk = (dir) => {
            for (const one of fs.existsSync(dir) ? fs.readdirSync(dir, { withFileTypes: true }) : []) {
                const full = path.join(dir, one.name);
                if (one.isDirectory()) walk(full);
                else if (one.name === 'worker.log') found.push(full);
            }
        };
        walk(path.join(state, 'promotion'));
        if (found.length > 0) {
            file = found[0];
            log = fs.readFileSync(file, 'utf8');
            if (/\[phase\] records/.test(log) || /\[error\]/.test(log)) break;
        }
        Atomics.wait(new Int32Array(new SharedArrayBuffer(4)), 0, 0, 500);
    }

    check(
        'the log says the merge batch whole-layer reading was reused',
        /\[layer\] reused the merge batch's whole-layer reading/.test(log),
        `log:\n${log.trim() || '(no worker.log)'}`,
    );
    check(
        'the log never says batchReading is not defined',
        log.length > 0 && !/batchReading is not defined/.test(log),
        `log:\n${log.trim() || '(no worker.log)'}`,
    );
    check(
        'the records phase is reached and counts the attributed red',
        /\[phase\] records/.test(log) && /\[attributed\] 1 of 1 new red\(s\) name a lane/.test(log),
        `log:\n${log.trim() || '(no worker.log)'}`,
    );
    check('start itself accepted the reading (exit 0)', status === 0, `exit=${status}`);
} catch (error) {
    check('the from-batch promotion ran', false, String(error && error.message ? error.message : error));
} finally {
    fs.rmSync(work, { recursive: true, force: true });
}

let failed = 0;
for (const one of checks) {
    if (one.holds) {
        console.log(`ok    ${one.name}`);
    } else {
        failed += 1;
        console.log(`FAIL  ${one.name}`);
        if (one.detail) console.log(String(one.detail).split('\n').map((line) => `      ${line}`).join('\n'));
    }
}
console.log(`promotion from batch: ${checks.length - failed} of ${checks.length} reading(s) hold`);
process.exit(failed === 0 ? 0 : 1);