// Copyright (c) the OpenCML Organization
// SPDX-License-Identifier: MIT

/**
 * The AST record's scope is defined twice, on purpose, once as code and once as data: `inAstScope`
 * (scripts/lib/reading-scope.mjs, what scripts/check-ast-hashes.mjs counts with) and the `alsoEverywhere`
 * rule of test/plan-selection.json (what `--changed` selects the record's plan by). Two definitions
 * drift, so this test holds them to one set: every tracked `.cml` and a list of edge paths are put to
 * both, and a file one takes and the other leaves is a failure.
 *
 * It also reads the three routes a change takes to a selection -- the runner's `--changed`, its
 * `--as-merge`, and the merge seat's `selectedPlans` -- for a `.cml` added under benchmarks/ (the smoke plan
 * and the AST record's plan both) and for one under internal/ (neither).
 *
 * Exit: 0 when every check holds, 1 when one does not.
 */
import './git-env.mjs';
import fs from 'node:fs';
import os from 'node:os';
import path from 'node:path';
import { execFileSync, spawnSync } from '../../scripts/lib/child-process.mjs';
import { fileURLToPath } from 'node:url';
import { everywherePlans, plansForChanges } from '../runner.mjs';
import { inAstScope } from '../../scripts/lib/reading-scope.mjs';
import { selectedPlans } from '../../scripts/lib/merge-selection.mjs';
import { WHOLE_TREE_EXCLUDED_KINDS } from './plan-kinds.mjs';

const repo = path.resolve(path.dirname(fileURLToPath(import.meta.url)), '..', '..');
const FRONTEND = 'feat/parse/frontend.plan.toml';
const SMOKE = 'feat/benchmarks/smoke.plan.toml';

const checks = [];
const check = (name, holds, detail = '') => checks.push({ name, holds: Boolean(holds), detail });

const tracked = execFileSync('git', ['-C', repo, 'ls-files', '-z', '--', '*.cml'], { encoding: 'utf8', maxBuffer: 64 << 20 }).split('\0').filter(Boolean);
const edge = [
    'benchmarks/rq2/x.cml', 'internal/x.cml', 'internal/notes/x.cml', 'out/x.cml', 'a/out/x.cml', 'a/out_lr1/x.cml', 'a/out_lrx.cml/y.cml',
    'third_party/x.cml', 'src/node_modules/x.cml', 'x/build/y.cml', 'tmp/x.cml', 'results/x.cml', 'a/tmp_q/x.cml', 'dist/x.cml',
    'vendor/x.cml', '.cache/x.cml', '__pycache__/x.cml', 'benchmarks/x.txt', 'internal.cml', 'a.cml', 'src/stdlib/std.cml',
];
// A case of a kind the whole-tree reading leaves out is one the two definitions are allowed to
// disagree about: the AST record has a line for every `.cml`, and a change to a perf case selects the
// measurement plans a caller names, never the record's -- which is why the rule leaves those paths out
// by name. The set of such kinds is read from the same list the whole-tree reading itself uses.
const kindLeftOut = (file) => WHOLE_TREE_EXCLUDED_KINDS.some((kind) => file.startsWith(`test/cases/${kind}/`));
const disagree = [...tracked, ...edge].filter((file) => !kindLeftOut(file) && inAstScope(file) !== everywherePlans(file).includes(FRONTEND));
check(
    `the rule in plan-selection.json and inAstScope take the same files, outside the kinds a whole-tree reading leaves out (${tracked.length} tracked .cml and ${edge.length} edge paths)`,
    disagree.length === 0 && tracked.length > 100,
    disagree.slice(0, 8).join('\n'),
);

const named = (files) => {
    const found = plansForChanges(files);
    return found ? found.names : null;
};
const rq2 = named(['benchmarks/rq2/x.cml']);
check('a .cml added under benchmarks/rq2 selects the smoke plan and the AST record\'s plan', rq2 && rq2.includes(SMOKE) && rq2.includes(FRONTEND), JSON.stringify(rq2));
const txt = named(['benchmarks/rq2/x.txt']);
check('a text file under benchmarks/rq2 selects the smoke plan and not the AST record', txt && txt.includes(SMOKE) && !txt.includes(FRONTEND), JSON.stringify(txt));
check('a .cml under internal/ selects nothing', plansForChanges(['internal/x.cml']) === null);

// The three routes, each with a changed-file list: the runner's --changed and --as-merge, and the merge seat.
const root = fs.mkdtempSync(path.join(os.tmpdir(), 'selection-ast-'));
try {
    const list = (name, lines) => {
        const file = path.join(root, name);
        fs.writeFileSync(file, `${lines.join('\n')}\n`);
        return file;
    };
    const run = (flags, file) =>
        spawnSync(process.execPath, [path.join(repo, 'scripts', 'test.js'), ...flags, '--changed-files', file], {
            cwd: repo,
            env: { ...process.env, CAMEL_TEST_BASE: 'HEAD' },
            encoding: 'utf8',
        });
    const bench = list('bench.txt', ['benchmarks/rq2/x.cml']);
    const inner = list('inner.txt', ['internal/x.cml']);
    const has = (out, plan) => out.split(/\r?\n/).some((line) => line.trim().replace(/\\/g, '/').endsWith(`test/plans/${plan}`));
    const changed = run(['--changed', '--list'], bench);
    check('the runner\'s --changed selects both for benchmarks/rq2/x.cml', changed.status === 0 && has(changed.stdout, SMOKE) && has(changed.stdout, FRONTEND), `${changed.stdout}${changed.stderr}`);
    const asMerge = run(['--as-merge', '--list'], bench);
    check('the runner\'s --as-merge selects both for benchmarks/rq2/x.cml', asMerge.status === 0 && has(asMerge.stdout, SMOKE) && has(asMerge.stdout, FRONTEND), `${asMerge.stdout}${asMerge.stderr}`);
    const seat = selectedPlans(repo, 'HEAD', bench);
    check('the merge seat\'s selection selects both for benchmarks/rq2/x.cml', seat.includes(`test/plans/${SMOKE}`) && seat.includes(`test/plans/${FRONTEND}`), JSON.stringify(seat));
    const innerChanged = run(['--changed', '--list'], inner);
    check('the runner\'s --changed selects nothing for internal/x.cml: exit 2 with no plan', innerChanged.status === 2 && !has(innerChanged.stdout, FRONTEND) && !has(innerChanged.stdout, SMOKE), `${innerChanged.status} ${innerChanged.stdout}${innerChanged.stderr}`);
    const innerMerge = run(['--as-merge', '--list'], inner);
    check('the runner\'s --as-merge selects nothing for internal/x.cml', innerMerge.status === 2 && !has(innerMerge.stdout, FRONTEND), `${innerMerge.status} ${innerMerge.stdout}${innerMerge.stderr}`);
    let seatInner = null;
    try {
        seatInner = selectedPlans(repo, 'HEAD', inner);
    } catch {
        seatInner = [];
    }
    check('the merge seat\'s selection selects nothing for internal/x.cml', seatInner.length === 0, JSON.stringify(seatInner));
} finally {
    fs.rmSync(root, { recursive: true, force: true });
}

const failed = checks.filter((one) => !one.holds);
for (const one of checks) console.log(`${one.holds ? 'ok  ' : 'FAIL'} ${one.name}`);
for (const one of failed) console.log(`      ${one.detail.split('\n').filter(Boolean).slice(0, 8).join('\n      ')}`);
console.log(`selection-ast-scope: ${checks.length} checks, ${failed.length} failed`);
process.exit(failed.length === 0 ? 0 : 1);
