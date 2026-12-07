// Copyright (c) the OpenCML Organization
// SPDX-License-Identifier: MIT

/**
 * The two endings `run-limited.mjs` has to keep apart when a run is queued for a token of the host's
 * pool. A run prints its queue line while it waits (`HOST_TOKENS mine=0 inuse=3 size=24`, then
 * `host-tokens: waiting for a token`); that wait is not work, and a stall timer that counts it ends a
 * run that is only waiting its turn. So the timer restarts on the wait, and the wait itself has one
 * limit, with a code (125) and a sentence that say "the token wait ran out" -- never "stalled", never
 * "timed out", because nothing ran.
 *
 * Four readings, each a real child process:
 *
 *   1. only queue lines and no token ever -> exit 125, `tokenTimedOut`, the wait sentence;
 *   2. a token, then no `[k/n]` past the stall limit -> exit 124, `stalled`, the stall sentence;
 *   3. a token and `[k/n]` lines -> the command's own exit 0, `tokenObtained` true, no ending;
 *   4. the two sentences differ (asserted on their words, not only on the code).
 *
 * Usage: node test/tools/run-limited-token-wait.test.mjs
 * Exit: 0 when every reading holds, 1 when one does not.
 */
import './git-env.mjs';
import fs from 'node:fs';
import os from 'node:os';
import path from 'node:path';
import { spawnSync } from '../../scripts/lib/child-process.mjs';
import { fileURLToPath } from 'node:url';

const here = path.dirname(fileURLToPath(import.meta.url));
const root = path.resolve(here, '..', '..');
const runner = path.join(root, 'scripts', 'lib', 'run-limited.mjs');

const checks = [];
function check(name, holds, detail) {
    checks.push({ name, holds: Boolean(holds), detail: detail ?? '' });
}

const work = fs.mkdtempSync(path.join(os.tmpdir(), 'token-wait-'));

/** A command that says `lines` one per tick and then ends: run with `node`, so it needs no shell. */
function speaker(name, lines, tickMs) {
    const file = path.join(work, name);
    const body = lines.map((line) => `  await say(${JSON.stringify(line)})\n  await pause(${tickMs})`).join('\n');
    fs.writeFileSync(
        file,
        "const say = (line) => { process.stdout.write(line + '\\n') }\n" +
            'const pause = (ms) => new Promise((done) => setTimeout(done, ms))\n' +
            `await (async () => {\n${body}\n})()\n`,
    );
    return file;
}

/** The same, but it never ends: what a run waiting for a token or a stalled run looks like. */
function forever(name, lines, tickMs) {
    const once = fs.readFileSync(speaker(name, lines, tickMs), 'utf8');
    fs.writeFileSync(path.join(work, name), once.replace(/^await \(async \(\) => \{\n/m, 'while (true) {\n').replace(/\}\)\(\)\n$/, '}\n'));
    return path.join(work, name);
}

function run(name, { stallMs = 2000, tokenWaitMs = 0, command }) {
    const resultFile = path.join(work, `${name}.json`);
    const args = [runner, '--stall-ms', String(stallMs), '--result', resultFile]
    if (tokenWaitMs > 0) args.push('--token-wait-ms', String(tokenWaitMs))
    args.push('--', `${process.execPath} ${command}`)
    const run = spawnSync(process.execPath, args, { encoding: 'utf8', timeout: 120000 })
    const text = `${run.stdout ?? ''}${run.stderr ?? ''}`
    let result = null
    try {
        result = JSON.parse(fs.readFileSync(resultFile, 'utf8'))
    } catch {
        /* the runner wrote no result: the reading below says so */
    }
    return { status: run.status ?? -1, result, text };
}

// 1. Only queue lines, forever: the wait runs out, and the run says why.
const queued = forever('queued.mjs', ['HOST_TOKENS mine=0 inuse=3 size=24', 'host-tokens: waiting for a token'], 500);
const onlyWaiting = run('only-waiting', { stallMs: 60000, tokenWaitMs: 2500, command: queued });
check(
    'a run that only waits for a token ends with the token-wait code and says the wait ran out',
    onlyWaiting.status === 125 && onlyWaiting.result?.tokenTimedOut === true && /token wait timed out/.test(onlyWaiting.text),
    `exit=${onlyWaiting.status} result=${JSON.stringify(onlyWaiting.result)} text=${onlyWaiting.text.trim()}`,
);
check(
    'a run ended by the token wait is not reported as stalled or timed out',
    onlyWaiting.result?.stalled === false && onlyWaiting.result?.timedOut === false && /not a stall/.test(onlyWaiting.text),
    `result=${JSON.stringify(onlyWaiting.result)}`,
);

// 2. A token, then silence: still a stall, and the old code.
const silent = forever('silent.mjs', ['HOST_TOKENS mine=1 inuse=3 size=24', '[1/9] one'], 200);
const stalled = run('stalled', { stallMs: 2500, tokenWaitMs: 60000, command: silent });
check(
    'a run that got a token and then printed no [k/n] is still ended as stalled',
    stalled.status === 124 && stalled.result?.stalled === true && stalled.result?.tokenTimedOut === false && stalled.result?.tokenObtained === true,
    `exit=${stalled.status} result=${JSON.stringify(stalled.result)} text=${stalled.text.trim()}`,
);

// 3. A token and progress: it runs to its own end.
const working = speaker('working.mjs', ['HOST_TOKENS mine=1 inuse=3 size=24', '[1/2] one', '[2/2] two'], 200);
const fine = run('fine', { stallMs: 60000, tokenWaitMs: 60000, command: working });
const fineBrief = fine.result ? { ...fine.result } : null;
check(
    'a run that got a token and kept printing [k/n] ends on its own exit code',
    fine.status === 0 && fineBrief?.tokenObtained === true && fineBrief?.stalled === false && fineBrief?.tokenTimedOut === false,
    `exit=${fine.status} result=${JSON.stringify(fine.result)}`,
);

// 4. The two endings do not share a sentence.
check(
    'the token-wait ending and the stall ending are different sentences',
    /token wait timed out/.test(onlyWaiting.text) && !/token wait timed out/.test(stalled.text),
    `only-waiting: ${onlyWaiting.text.trim()} | stalled: ${stalled.text.trim()}`,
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
console.log(`run-limited token wait: ${checks.length - failed} of ${checks.length} reading(s) hold`);
process.exit(failed === 0 ? 0 : 1);