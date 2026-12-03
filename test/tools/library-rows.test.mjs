// Copyright (c) the OpenCML Organization
// SPDX-License-Identifier: MIT

/**
 * `library-rows.mjs`, judged on a tree made to have every awkward case at once.
 *
 * The reading is a table of lines per library, and the thing a reader cannot check by eye is whether
 * every file of the tree is in it: a counter that quietly skips `signatures/*.cml`, or the C++ that
 * lives under `std/cxx/<lib>`, still prints a plausible table. So the tree here has one of each shape
 * -- a Lang library with and without its own directory, a nested `signatures/` tree, a `.cml` with
 * `#op(...)` directives (they are code, not comments), a C++ side under the library and one under
 * `std/cxx/`, a file of a comment-only body, and a build file that must be excluded by name.
 *
 * Four readings:
 *   1. the rows are the libraries the tree has, with the columns the spec names;
 *   2. the line counters hold on a file whose answer is known by hand (blank, `//`, a block comment, `#op`);
 *   3. counted + excluded equals the tree's file count, and no file is in neither list;
 *   4. the meta carries the tip, the tree, the counter sentence and the command.
 *
 * Usage: node test/tools/library-rows.test.mjs
 * Exit: 0 when every reading holds, 1 otherwise.
 */
import fs from 'node:fs'
import os from 'node:os'
import path from 'node:path'
import { spawnSync } from 'node:child_process'
import { fileURLToPath } from 'node:url';

const here = path.dirname(fileURLToPath(import.meta.url));
const root = path.resolve(here, '..', '..');
const tool = path.join(root, 'benchmarks', 'cc', 'paper-data', 'library-rows.mjs');

const checks = [];
function check(name, holds, detail) {
    checks.push({ name, holds: Boolean(holds), detail: detail ?? '' });
}

const work = fs.mkdtempSync(path.join(os.tmpdir(), 'library-rows-'));
const tree = path.join(work, 'tree');
function write(rel, text) {
    const file = path.join(tree, ...rel.split('/'));
    fs.mkdirSync(path.dirname(file), { recursive: true });
    fs.writeFileSync(file, text);
}

try {
    // A Lang library with no directory of its own: one line of code, one blank, two of comment.
    write('src/stdlib/solo.cml', 'func a() { return 1 }\n\n// a comment\n/* another */\n');
    // A library with Lang, a nested signature tree, directives, and a C++ side beside it.
    write('src/stdlib/full/full.cml', '#op(full)\nfunc b() { return 2 }\n');
    write('src/stdlib/full/signatures/full.cml', '// signature only\nfunc c() { return 3 }\n');
    write('src/stdlib/full/native.cpp', '#include <cstdio>\n// counted\nint main() { return 0; }\n');
    write('src/stdlib/full/native.h', '#pragma once\n\n/* nothing */\n');
    // The C++ that lives apart from its library.
    write('src/stdlib/std/cxx/opt/opt.cpp', 'int x = 1;\n// no code here\n');
    // Excluded shapes: a build file and a note.
    write('src/stdlib/full/CMakeLists.txt', 'add_library(full)\n');
    write('src/stdlib/full/README.md', '# full\n');

    // The tree is committed so `ls-tree` and `status` see what the reading sees.
    const git = (...args) => spawnSync('git', ['-C', tree, ...args], { encoding: 'utf8' });
    git('init', '--quiet', '-b', 'develop');
    git('config', 'user.email', 'rows@example.invalid');
    git('config', 'user.name', 'rows test');
    git('add', '-A');
    git('commit', '--quiet', '-m', 'a tree with every shape of library');

    const out = path.join(work, 'out');
    const run = spawnSync(process.execPath, [tool, '--out', out, '--tree', tree, '--repo', tree], { encoding: 'utf8' });
    const csvPath = path.join(out, 'library-rows.csv');
    const metaPath = path.join(out, 'library-rows.meta.json');
    check('the counter runs on a clean tree', run.status === 0 && fs.existsSync(csvPath) && fs.existsSync(metaPath),
        `exit=${run.status} ${run.stderr ?? ''}`);

    const csv = fs.existsSync(csvPath) ? fs.readFileSync(csvPath, 'utf8').trim().split('\n') : [];
    const header = csv.length > 0 ? csv[0].split(',') : [];
    const rows = new Map();
    for (const line of csv.slice(1, -1)) {
        const cells = line.split(',');
        rows.set(cells[0], cells);
    }
    const totals = csv.length > 1 ? csv[csv.length - 1].split(',') : [];

    check(
        'the columns are the ones the spec names',
        header.join(',') === 'library,lang_lines_total,lang_lines_code,cpp_lines_total,cpp_lines_code,cpp_files,lang_files',
        header.join(','),
    );
    check(
        'a library without a directory, one with a nested tree, and one whose C++ is under std/cxx are all rows',
        ['solo', 'full', 'opt'].every((name) => rows.has(name)) && rows.get('full')?.[6] === '2' && rows.get('full')?.[5] === '2',
        `rows: ${[...rows.keys()].join(', ')}`,
    );
    // Hand count: solo.cml has 4 lines, one holding code. full.cml has 2, both code (#op is a directive).
    check(
        'the two counters hold on a file whose answer is known: total 4, code 1',
        rows.get('solo')?.[1] === '4' && rows.get('solo')?.[2] === '1',
        `solo: ${(rows.get('solo') ?? []).join(',')}`,
    );
    check(
        'a #op(...) line is code, not a comment',
        rows.get('full')?.[1] === '4' && rows.get('full')?.[2] === '3',
        `full: ${(rows.get('full') ?? []).join(',')}`,
    );
    check(
        'a C++ side beside the library and one under std/cxx both count',
        rows.get('full')?.[3] === '6' && rows.get('full')?.[4] === '3' && rows.get('opt')?.[3] === '2' && rows.get('opt')?.[4] === '1',
        `full: ${(rows.get('full') ?? []).join(',')} opt: ${(rows.get('opt') ?? []).join(',')}`,
    );

    const meta = fs.existsSync(metaPath) ? JSON.parse(fs.readFileSync(metaPath, 'utf8')) : {};
    check(
        'every file of the tree is counted or named, and the totals row adds up',
        meta.files?.listed_under_src_stdlib === 8 &&
            meta.files.counted + meta.files.excluded === meta.files.listed_under_src_stdlib &&
            Number(totals[1]) === [...rows.values()].reduce((sum, cells) => sum + Number(cells[1]), 0),
        JSON.stringify(meta.files ?? {}),
    );
    check(
        'the meta carries the tip, the tree, the counter sentence and the command',
        /^[0-9a-f]{40}$/.test(meta.tip ?? '') && /^[0-9a-f]{40}$/.test(meta.tree ?? '') &&
            /total = the lines the file has/.test(meta.counter ?? '') && /library-rows\.mjs/.test(meta.command ?? ''),
        `tip=${meta.tip} tree=${meta.tree}`,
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
console.log(`library rows: ${checks.length - failed} of ${checks.length} reading(s) hold`);
process.exit(failed === 0 ? 0 : 1);