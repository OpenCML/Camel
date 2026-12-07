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
 * Three readings, none with a repository to read (the question is only which word is the file): a
 * line with no position argument at all says a `summary.json` is required; a flag's value is not
 * mistaken for one; and an argument the lane record used to take is named as gone instead of being
 * dropped in silence.
 *
 * Usage: node test/tools/own-reading-args.test.mjs
 * Exit: 0 when each reading says what it should, 1 otherwise.
 */
import fs from 'node:fs'
import os from 'node:os'
import path from 'node:path'
import { spawnSync } from '../../scripts/lib/child-process.mjs'
import { fileURLToPath } from 'node:url'

const here = path.dirname(fileURLToPath(import.meta.url))
const tool = path.resolve(here, '..', '..', 'scripts', 'own-reading.mjs')

const checks = []
function check(name, holds, detail) {
    checks.push({ name, holds: Boolean(holds), detail: detail ?? '' })
}

const work = fs.mkdtempSync(path.join(os.tmpdir(), 'own-reading-args-'))
const attributes = path.join(work, 'attributes.tsv')
fs.writeFileSync(attributes, 'parse.frontend/frontend.ast_record_changed\trun\tlane/x\tsrc/a.cpp\n')

function run(args) {
    const result = spawnSync(process.execPath, [tool, ...args], { encoding: 'utf8', cwd: work })
    return { status: result.status ?? -1, text: `${result.stdout ?? ''}${result.stderr ?? ''}` }
}

const withRepo = run(['--repo', '.'])
check(
    'a line whose only words are flags says a summary.json is required',
    withRepo.status === 2 && /a summary\.json is required/.test(withRepo.text) && !/could not be read/.test(withRepo.text),
    `exit=${withRepo.status} text=${withRepo.text.trim()}`,
)

const withTwo = run(['--tip', 'HEAD', '--repo', '.'])
check(
    'the values of --tip and --repo are not read as the summary either',
    withTwo.status === 2 && /a summary\.json is required/.test(withTwo.text),
    `exit=${withTwo.status} text=${withTwo.text.trim()}`,
)

const retired = run(['--attributes', attributes])
check(
    'an argument of the lane record is named as gone, not quietly dropped',
    retired.status === 2 && /lane record, which is gone/.test(retired.text) && /--attributes/.test(retired.text),
    `exit=${retired.status} text=${retired.text.trim()}`,
)

fs.rmSync(work, { recursive: true, force: true })

let failed = 0
for (const one of checks) {
    if (one.holds) {
        console.log(`ok    ${one.name}`);
    } else {
        failed += 1;
        console.log(`FAIL  ${one.name}`);
        if (one.detail) console.log(`      ${one.detail}`);
    }
}
console.log(`own-reading args: ${checks.length - failed} of ${checks.length} reading(s) hold`)
process.exit(failed === 0 ? 0 : 1)