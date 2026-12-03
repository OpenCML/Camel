// Copyright (c) the OpenCML Organization
// SPDX-License-Identifier: MIT

/**
 * `count-library-lines.mjs`, judged on a tree made to have every awkward case at once.
 *
 * A table of lines per library looks right long before it is right: a counter that skips
 * `signatures/*.cml`, misses the C++ that lives under `std/cxx/<lib>`, counts `#op(...)` as a comment,
 * or silently drops a library it never matched, all print plausible numbers. So the tree here has one
 * of each: a Lang library with no directory, one with a nested `signatures/` tree, `#op` directives, a
 * C++ side beside the library and one under `std/cxx/`, a build file to exclude by name, and a
 * library that is all comment and must be named as counting 0 lines rather than dropped.
 *
 * Six readings:
 *   1. the columns are the five the spec names, and nothing else;
 *   2. the one counter holds on a file whose answer is known by hand (blank, `//`, block comment);
 *   3. a `#op(...)` line is code, not a comment;
 *   4. a C++ side beside the library and one under `std/cxx/<lib>` are both counted;
 *   5. counted + excluded equals the tree's file count, and the meta names every counted file;
 *   6. a library that counts 0 is named in `zero_line_libraries`, not dropped.
 *
 * Usage: node test/tools/count-library-lines.test.mjs
 * Exit: 0 when every reading holds, 1 otherwise.
 */
import fs from 'node:fs'
import os from 'node:os'
import path from 'node:path'
import { spawnSync } from 'node:child_process'
import { fileURLToPath } from 'node:url';

const here = path.dirname(fileURLToPath(import.meta.url));
const root = path.resolve(here, '..', '..');
const tool = path.join(root, 'benchmarks', 'cc', 'paper-data', 'count-library-lines.mjs');

const checks = [];
function check(name, holds, detail) {
    checks.push({ name, holds: Boolean(holds), detail: detail ?? '' });
}

const work = fs.mkdtempSync(path.join(os.tmpdir(), 'count-library-lines-'));
const tree = path.join(work, 'tree');
function write(rel, text) {
    const file = path.join(tree, ...rel.split('/'));
    fs.mkdirSync(path.dirname(file), { recursive: true });
    fs.writeFileSync(file, text);
}

try {
    // A Lang library with no directory of its own: two lines, one of code, one comment, one blank.
    write('src/stdlib/solo.cml', 'func a() { return 1 }\n\n// a comment\n');
    // A library with Lang, a nested signature tree of its own, directives, and a C++ side beside it.
    write('src/stdlib/full/full.cml', '#op(full)\nfunc b() { return 2 }\n');
    write('src/stdlib/full/signatures/full.cml', '// signature only\nfunc c() { return 3 }\n');
    write('src/stdlib/full/native.cpp', '#include <cstdio>\n// counted\nint main() { return 0; }\n');
    write('src/stdlib/full/native.h', '#pragma once\n\n/* nothing */\n');
    // The C++ that lives apart from its library.
    write('src/stdlib/std/cxx/opt/opt.cpp', 'int x = 1;\n// no code here\n');
    // A library that is all comment: it must be named, not dropped.
    write('src/stdlib/hollow/hollow.cml', '// a library with no line of code yet\n/* and this too */\n');
    // Excluded shapes: a build file and a note.
    write('src/stdlib/full/CMakeLists.txt', 'add_library(full)\n');
    write('src/stdlib/full/README.md', '# full\n');

    // The tree is committed so `ls-tree` and `status` see what the reading sees.
    const git = (...args) => spawnSync('git', ['-C', tree, ...args], { encoding: 'utf8' });
    git('init', '--quiet', '-b', 'develop');
    git('config', 'user.email', 'lines@example.invalid');
    git('config', 'user.name', 'lines test');
    git('add', '-A');
    git('commit', '--quiet', '-m', 'a tree with every shape of library');

    const out = path.join(work, 'out');
    const run = spawnSync(process.execPath, [tool, '--out', out, '--tree', tree, '--repo', tree], { encoding: 'utf8' });
    const csvPath = path.join(out, 'count-library-lines.csv');
    const metaPath = path.join(out, 'count-library-lines.meta.json');
    check('the counter runs on a clean tree', run.status === 0 && fs.existsSync(csvPath) && fs.existsSync(metaPath),
        `exit=${run.status} ${run.stderr ?? ''}`);

    const csv = fs.existsSync(csvPath) ? fs.readFileSync(csvPath, 'utf8').trim().split('\n') : [];
    const header = csv.length > 0 ? csv[0].split(',') : [];
    const rows = new Map();
    for (const line of csv.slice(1)) {
        const cells = line.split(',');
        rows.set(cells[0], cells);
    }
    const meta = fs.existsSync(metaPath) ? JSON.parse(fs.readFileSync(metaPath, 'utf8')) : {};

    check(
        'the columns are exactly the five the spec names',
        header.join(',') === 'library,lang_files,lang_lines,cpp_files,cpp_lines',
        header.join(','),
    );
    check(
        'the one counter holds on a file whose answer is known by hand: 4 lines, 1 of code',
        rows.get('solo')?.[1] === '1' && rows.get('solo')?.[2] === '1',
        `solo: ${(rows.get('solo') ?? []).join(',')}`,
    );
    check(
        'a #op(...) line is code, and a nested signatures/ tree counts to its library',
        rows.get('full')?.[1] === '2' && rows.get('full')?.[2] === '3',
        `full: ${(rows.get('full') ?? []).join(',')}`,
    );
    check(
        'C++ beside the library and C++ under std/cxx are both counted',
        rows.get('full')?.[3] === '2' && rows.get('full')?.[4] === '3' &&
            rows.get('opt')?.[3] === '1' && rows.get('opt')?.[4] === '1',
        `full: ${(rows.get('full') ?? []).join(',')} opt: ${(rows.get('opt') ?? []).join(',')}`,
    );
    check(
        'every file of the tree is counted or named, and the meta lists every counted file',
        meta.files?.listed_under_src_stdlib === 9 &&
            meta.files.counted + meta.files.excluded === meta.files.listed_under_src_stdlib &&
            Array.isArray(meta.assignments) && meta.assignments.length === meta.files.counted &&
            meta.assignments.every((one) => one.library && one.side && Number.isInteger(one.lines)),
        JSON.stringify(meta.files ?? {}),
    );
    check(
        'a library that counts 0 is named, not dropped',
        Array.isArray(meta.zero_line_libraries) && meta.zero_line_libraries.join(',') === 'hollow',
        `zero: ${JSON.stringify(meta.zero_line_libraries)}`,
    );
    check(
        'the meta says where the counter came from and that the archive is not here',
        /a line counts when, after removing comments/.test(meta.counter ?? '') &&
            meta.archive?.present_on_this_machine === false && /not byte-comparable/.test(meta.archive?.note ?? ''),
        `counter=${String(meta.counter).slice(0, 60)}`,
    );
} catch (error) {
    check('the counter ran', false, String(error && error.message ? error.message : error));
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
        if (one.detail) console.log(`      ${one.detail}`);
    }
}
console.log(`count-library-lines: ${checks.length - failed} of ${checks.length} reading(s) hold`);
process.exit(failed === 0 ? 0 : 1);