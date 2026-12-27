// Copyright (c) the OpenCML Organization
// SPDX-License-Identifier: MIT

/**
 * `test/tools/backend-differential.mjs` must read a block's program from `case` or from `args`, and a
 * block that names neither must be left out by name instead of ending the run in a crash.
 *
 * The tool reads the plan tree of the repository it sits in (it finds the root by walking up for the
 * standard library), so the fixture is a small tree under `test/results/`: a stub library, a copy of
 * `test/tools/`, one plan with three blocks and three case files, and an empty file standing in for
 * the `camel` binary -- every run of it fails to start, which is a reading of `no-answer`, not a
 * crash, and the point here is that the run gets as far as its report.
 *
 * The three blocks:
 *
 *   - `program-in-args` names its program as the first word of `args`, written from the root
 *     (`benchmarks/cc/figures/fig1/prog.cml`), and no `case` at all -- the spelling the perf plans use;
 *   - `case-entry` names its program with `case`, the spelling that always worked;
 *   - `names-nothing` has neither, so it must appear as one `[EXCLUDED]` line naming the block and
 *     what it lacks, and the run must still exit 0.
 *
 * Read from the result: `--list` prints the selection without running anything and lists both program
 * spellings by their repository-relative path; the real run writes its report, the report names both
 * spellings, and the block without a program is in the run's exclusion counts by name.
 *
 * The three programs are one plan file, so `--sample 2` keeps the first and the third, `--keep`
 * names the second and makes the sample three again, and `--keep` without `--sample` is refused.
 *
 * Exit: 0 when every check holds, 1 when one does not.
 */
import fs from 'node:fs';
import path from 'node:path';
import { spawnSync } from '../../scripts/lib/child-process.mjs';
import { fileURLToPath } from 'node:url';
import { copyWithImports } from './fixture-modules.mjs';

const here = path.dirname(fileURLToPath(import.meta.url));
const REPO_ROOT = path.resolve(here, '..', '..');
const WORK = path.join(REPO_ROOT, 'test', 'results', 'backend-differential-fixture');

const checks = [];
function check(name, holds, detail) {
    checks.push({ name, holds: Boolean(holds), detail: detail ?? '' });
}

function write(rel, text) {
    const full = path.join(WORK, rel);
    fs.mkdirSync(path.dirname(full), { recursive: true });
    fs.writeFileSync(full, text, 'utf8');
}

function run(args) {
    const result = spawnSync(process.execPath, [path.join(WORK, 'test', 'tools', 'backend-differential.mjs'), ...args], {
        cwd: WORK,
        encoding: 'utf8',
        timeout: 300000,
    });
    return { status: result.status ?? -1, out: `${result.stdout ?? ''}${result.stderr ?? ''}` };
}

fs.rmSync(WORK, { recursive: true, force: true });
// The root marker: the tool finds the repository by looking for the standard library above itself.
write('src/stdlib/std.cml', '// the fixture tree\'s library, here so the tool finds this root\n');
// The tool and everything it imports, so that its own root is the fixture and not this repository: a
// copy that dropped one import would fail as a module error, which says nothing about the selection.
copyWithImports(REPO_ROOT, WORK, ['test/tools/backend-differential.mjs']);

write('test/cases/prog.cml', '// the program the block names as its first argument\nfn main() {}\n');
write('test/cases/prog2.cml', '// a program named beside the plan\nfn main() {}\n');
write('test/cases/prog3.cml', '// a program named with `case`\nfn main() {}\n');

write(
    'test/plans/fixture.plan.toml',
    [
        'id = "fixture.backend_differential_programs"',
        '',
        '[[tests]]',
        'name = "program-in-args"',
        'desc = "the program is the first word of args, written from the root, and there is no case"',
        'args = ["test/cases/prog.cml", "std::fvm"]',
        'kind = "behavior"',
        'timeout_ms = 2000',
        '',
        '[[tests]]',
        'name = "program-in-args-beside-the-plan"',
        'desc = "the program is the first word of args, written beside the plan"',
        'args = ["../cases/prog2.cml", "std::nvm"]',
        'kind = "behavior"',
        'timeout_ms = 2000',
        '',
        '[[tests]]',
        'name = "case-entry"',
        'desc = "the program is named by case, the spelling that always worked"',
        'case = "../cases/prog3.cml"',
        'args = ["${case}", "std::fvm"]',
        'kind = "behavior"',
        'timeout_ms = 2000',
        '',
        '[[tests]]',
        'name = "names-nothing"',
        'desc = "neither case nor an argument of it names a program"',
        'args = ["std::fvm"]',
        'kind = "behavior"',
        'timeout_ms = 2000',
        '',
    ].join('\n'),
);

const stubCamel = path.join(WORK, 'install', 'bin', process.platform === 'win32' ? 'camel.exe' : 'camel');
fs.mkdirSync(path.dirname(stubCamel), { recursive: true });
fs.writeFileSync(stubCamel, '');

// --- --list: the selection, with both program spellings and the block that has none -------------
const listed = run(['--list']);
check('--list finishes (exit 0)', listed.status === 0, listed.out.slice(0, 4000));
check(
    '--list names its tree on the first line',
    listed.out.split('\n')[0].startsWith('[differential] tree ') && listed.out.split('\n')[0].includes('plan(s)'),
    listed.out.split('\n')[0] ?? '',
);
check(
    'a program named as the first word of args is listed by its path from the root',
    listed.out.split('\n').some((one) => one.startsWith('test/cases/prog.cml')),
    listed.out.slice(0, 4000),
);
check(
    'a program named beside the plan is listed too',
    listed.out.split('\n').some((one) => one.startsWith('test/cases/prog2.cml')),
    listed.out.slice(0, 4000),
);
check(
    'a program named by case is still listed',
    listed.out.split('\n').some((one) => one.startsWith('test/cases/prog3.cml')),
    listed.out.slice(0, 4000),
);
check(
    'the block that names no program is left out by name, with what it lacks',
    listed.out.split('\n').some(
        (one) =>
            one.startsWith('[EXCLUDED] n=1 the block names no program') &&
            one.includes('test/plans/fixture.plan.toml#names-nothing'),
    ),
    listed.out.slice(0, 4000),
);
check(
    '--list counts three programs',
    listed.out.split('\n').some((one) => one.startsWith('[LISTED] 3 program(s)')),
    listed.out.split('\n').filter((one) => one.startsWith('[LISTED]')).join(' | '),
)

// --- --sample and --keep: a plan file keeps its first program and every K-th after it -------------
const sampled = run(['--list', '--sample', '2'])
const sampledLines = sampled.out.split('\n')
check('--sample finishes (exit 0)', sampled.status === 0, sampled.out.slice(0, 4000))
check(
    '--sample 2 of one plan file keeps the first program and the one after the second',
    sampledLines.some((one) => one.startsWith('[LISTED] 2 program(s)')) &&
        sampledLines.some((one) => one.startsWith('test/cases/prog.cml')) &&
        sampledLines.some((one) => one.startsWith('test/cases/prog3.cml')) &&
        !sampledLines.some((one) => one.startsWith('test/cases/prog2.cml')),
    sampled.out.slice(0, 4000),
)
check(
    '--sample reports how many of how many were kept and that no keep list was read',
    sampledLines.some((one) => one.startsWith('[sample] --sample 2: 2 of 3 program(s) kept')) &&
        sampledLines.some((one) => one.includes('0 named by the keep list')),
    sampled.out.slice(0, 4000),
)
const keepFile = path.join(WORK, 'keep.txt')
fs.writeFileSync(keepFile, '# the one program the sample would drop\ntest/cases/prog2.cml\n', 'utf8')
const kept = run(['--list', '--sample', '2', '--keep', 'keep.txt'])
check(
    '--keep names a program the sample drops and the program is kept',
    kept.status === 0 &&
        kept.out.split('\n').some((one) => one.startsWith('[LISTED] 3 program(s)')) &&
        kept.out.split('\n').some((one) => one.includes('1 named by --keep keep.txt')),
    kept.out.slice(0, 4000),
)
const unpaired = run(['--list', '--keep', 'keep.txt'])
check(
    '--keep without --sample is refused: a keep list names what a sample must keep',
    unpaired.status === 2 && unpaired.out.includes('--keep names the programs a sample must keep'),
    unpaired.out.slice(0, 1000),
);

// --- the real run: the report is written, and it names both spellings ---------------------------

const ran = run(['--camel', stubCamel, '--jobs', '1', '--report', path.join(WORK, 'fixture-report.json')]);
check('the run finishes without a crash (exit 0)', ran.status === 0, ran.out.slice(0, 4000));
check(
    'the block that names no program is in the run\'s exclusions, by name',
    ran.out
        .split('\n')
        .some((one) => one.includes('the block names no program') && one.includes('fixture.plan.toml#names-nothing')),
    ran.out.slice(0, 4000),
);
const reportLine = ran.out.split('\n').find((one) => one.startsWith('[report] '));
check(
    'the report line names the file it wrote with the run\'s stamp before the extension',
    reportLine && /\[report\] \S*fixture-report-\d{8}_\d{6}\.json \(/.test(reportLine),
    reportLine ?? ran.out.slice(0, 4000),
);
let report = null;
if (reportLine) {
    const shown = /\[report\] (\S+) \(/.exec(reportLine);
    const file = path.join(WORK, shown[1]);
    try {
        report = JSON.parse(fs.readFileSync(file, 'utf8'));
    } catch (error) {
        report = null;
    }
    check('the report file parses', report !== null, reportLine);
}
if (report) {
    check(
        'the report\'s summary is the run\'s [DIFFERENTIAL] line',
        typeof report.summary === 'string' && report.summary.startsWith('[DIFFERENTIAL] '),
        report.summary,
    );
    const cases = report.programs.map((program) => program.case);
    check(
        'the report names the program that was given as an argument',
        cases.includes('test/cases/prog.cml'),
        cases.join(', '),
    );
    check(
        'the report names the program that was given as a case',
        cases.includes('test/cases/prog3.cml'),
        cases.join(', '),
    );
    check(
        'the report counts the block without a program as excluded',
        Object.keys(report.excluded).some((reason) => reason.startsWith('the block names no program')),
        JSON.stringify(report.excluded),
    );
    check(
        'the stub binary answered nothing on both sides, and that is a reading, not a crash',
        report.programs.some((program) => ['no-answer', 'refused', 'unstable'].includes(program.verdict)),
        report.programs.map((program) => `${program.case}:${program.verdict}`).join(', '),
    );
}

fs.rmSync(WORK, { recursive: true, force: true });

const failed = checks.filter((one) => !one.holds);
for (const one of failed) {
    console.log(`FAIL  ${one.name}`);
    console.log(`      ${one.detail.split('\n').filter(Boolean).slice(0, 8).join('\n      ')}`);
}
console.log(`backend-differential selection: ${checks.length} checks, ${failed.length} failed`);
process.exit(failed.length === 0 ? 0 : 1);