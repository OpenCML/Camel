// Copyright (c) the OpenCML Organization
// SPDX-License-Identifier: MIT

/**
 * `scripts/lib/fetched.mjs#hostNameOfLog` names the build host from what the host said and nothing
 * else: the `HOST_NAME=` line the host prints at the start of a run, or the host the closing
 * `[camel-remote] result:` line repeats -- the one line a `> file` redirect keeps. A result line that
 * says the host was not reported names no host, and a log with neither line answers null.
 *
 * Exit: 0 when every check holds, 1 when one does not.
 */
import { hostNameOfLog } from '../../scripts/lib/fetched.mjs';

const checks = [];
function check(name, holds, detail) {
    checks.push({ name, holds: Boolean(holds), detail: detail ?? '' });
}

const said = 'HOST_NAME=build-a\n[camel-remote] building\n';
check('the host line names the host', hostNameOfLog(said) === 'build-a', String(hostNameOfLog(said)));

const resultOnly =
    "[camel-remote] result: run 20261214_125424_8320_xfpj exit 0; host build-a; reds: none; the console above is Write-Host text, captured by '*> file' and not by '> file' or '| Out-File'\n";
check('the result line alone names the host', hostNameOfLog(resultOnly) === 'build-a', String(hostNameOfLog(resultOnly)));

const unreported = '[camel-remote] result: run r exit 3; host not reported; reds: not listed (no plan summary came back); the console\n';
check('a result line without a host names none', hostNameOfLog(unreported) === null, String(hostNameOfLog(unreported)));

const both = 'HOST_NAME=build-a\n[camel-remote] result: run r exit 0; host build-a; reds: none; the console\n';
check('both lines agree on one name', hostNameOfLog(both) === 'build-a', String(hostNameOfLog(both)));

check('a log with neither line names none', hostNameOfLog('[camel-remote] building\n') === null);

const failed = checks.filter((one) => !one.holds);
for (const one of failed) {
    console.log(`FAIL  ${one.name}`);
    console.log(`      ${one.detail}`);
}
console.log(`fetched host name: ${checks.length} checks, ${failed.length} failed`);
process.exit(failed.length === 0 ? 0 : 1);
