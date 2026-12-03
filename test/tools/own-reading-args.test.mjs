// Copyright (c) the OpenCML Organization
// SPDX-License-Identifier: MIT

/**
 * How `scripts/own-reading.mjs` reads its command line: the position argument is the `summary.json`,
 * and a flag's value is never it.
 *
 * The bug this holds shut: the summary was chosen by skipping `--repo`'s value only, and with no
 * `--repo` the skip index was `-1 + 1 = 0` -- the first position argument. So `own-reading.mjs
 * --attributes a.tsv` read `a.tsv`'s first line as a summary and reported `… could not be read:
 * Unexpected token 'p'`, instead of saying no summary was given.
 *
 * Two readings, both without a repository to read (the question is only which word is the file):
 * a line with no position argument at all says a `summary.json` is required, and the value of each
 * flag is not mistaken for one.
 *
 * Usage: node test/tools/own-reading-args.test.mjs
 * Exit: 0 when the sentence is "a summary.json is required" both times, 1 otherwise.
 */
import './git-env.mjs';
import fs from 'node:fs';
import os from 'node:os';
import path from 'node:path';
import { spawnSync } from 'node:child_process';
import { fileURLToPath } from 'node:url';

const here = path.dirname(fileURLToPath(import.meta.url));
const tool = path.resolve(here, '..', '..', 'scripts', 'own-reading.mjs');

const checks = [];
function check(name, holds, detail) {
    checks.push({ name, holds: Boolean(holds), detail: detail ?? '' });
}

const work = fs.mkdtempSync(path.join(os.tmpdir(), 'own-reading-args-'));
const attributes = path.join(work, 'attributes.tsv');
fs.writeFileSync(attributes, 'parse.frontend/frontend.ast_record_changed\trun\tlane/x\tsrc/a.cpp\n');

function run(args) {
    const result = spawnSync(process.execPath, [tool, ...args], { encoding: 'utf8', cwd: work });
    return { status: result.status ?? -1, text: `${result.stdout ?? ''}${result.stderr ?? ''}` };
}

const withFile = run(['--attributes', attributes]);
check(
    'a line whose only word is --attributes file says a summary.json is required, not that the file is bad JSON',
    withFile.status === 2 && /a summary\.json is required/.test(withFile.text) && !/could not be read/.test(withFile.text),
    `exit=${withFile.status} text=${withFile.text.trim()}`,
);

const withOne = run(['--attribute', 'parse.frontend/frontend.ast_record_changed,lane=lane/x']);
check(
    'the value of --attribute is not read as the summary either',
    withOne.status === 2 && /a summary\.json is required/.test(withOne.text),
    `exit=${withOne.status} text=${withOne.text.trim()}`,
);

const withRepo = run(['--attributes', attributes, '--repo', '.']);
check(
    'a --repo value is skipped whether it comes before or after the flags',
    withRepo.status !== 0 && /a summary\.json is required/.test(withRepo.text),
    `exit=${withRepo.status} text=${withRepo.text.trim()}`,
);

fs.rmSync(work, { recursive: true, force: true });

let failed = 0;
for (const one of checks) {
    if (one.holds) {
        console.log(`ok    ${one.name}`);
    } else {
        failed += 1;
        console.log(`FAIL  ${one.name}`);
        if (one.detail) console.log(`      ${one.detail}`);
    }
}
console.log(`own-reading args: ${checks.length - failed} of ${checks.length} reading(s) hold`);
process.exit(failed === 0 ? 0 : 1);