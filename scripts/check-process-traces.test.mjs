// Copyright (c) the OpenCML Organization
// SPDX-License-Identifier: MIT

/**
 * Every way a process trace has actually been written, one file each.
 *
 * The checker exists because a comment may say what the code does and why, not how the project got
 * there. When it read `src/` only it reported green while the same day's merges left work item
 * numbers in plans and dated rulings in sixty `desc` fields. So each case here is a spelling that
 * did occur, in the tree and in the file type where it occurred:
 * a C++ comment, a test plan's `desc`, a PowerShell comment, a case file's comment. A pattern that
 * stops matching one of them is a pattern that went quietly out of date, and this is the file that
 * notices.
 *
 * The last two cases are the other direction: a date or a hash that is *data* -- inside a string
 * literal, or in a plan's `program` text -- is not a comment, and refusing it would teach whoever
 * meets the check to spell the data differently.
 */
import { test } from 'node:test';
import assert from 'node:assert/strict';
import fs from 'node:fs';
import os from 'node:os';
import path from 'node:path';
import { execFileSync } from './lib/child-process.mjs';
import { fileURLToPath } from 'node:url';
// The scratch repositories below are made with `cwd` and the caller's environment, so a `GIT_DIR`
// inherited from a hook would point every `git config user.*` at the real checkout's config instead
// of the fixture. This import scrubs it before the first child (test/tools/git-env.mjs).
import '../test/tools/git-env.mjs';

const checker = path.join(path.dirname(fileURLToPath(import.meta.url)), 'check-process-traces.mjs');

// [tree, file name, file text] -- one trace each, written where that kind of trace was found.
const cases = [
    ['src', 'kernel/ops/note.h', '// The record is the operator\'s own (D-1123-78).\n'],
    ['src', 'kernel/ops/pending.h', '// 待审：this member is added, the declarations stand.\n'],
    ['src', 'compile/gir/builder.cpp', '// Both faces this lane reads carry such graphs.\n'],
    ['src', 'kernel/runtime/writings.h', '// The kernel only asks it for the choice (C-1123-17).\n'],
    // The board the work is handed out from spells the same number `task-<n>`, and a case file's
    // comment is where this tree carried one: a reader a month later cannot tell which dispatch it
    // named or whether that dispatch closed.
    ['test', 'cases/modules/graph_facts/waiting.cml', '// The CLI prints the fault on stdout, and task-79 moves diagnostics to stderr.\n'],
    ['scripts', 'some-tool.mjs', '// A lane code crept in here: lane-shapeext owned the measurement.\n'],
    ['scripts', 'other-tool.mjs', '// The tree is named by the caller (iron rule 17).\n'],
    ['internal/tools', 'merge-lane.ps1', '# The second seat came after `f26529338` broke the first.\n'],
    ['internal/tools', 'camel-cleanup.sh', '# Measured on 2026-11-15, and it held.\n'],
    // A work root under a concrete home directory is one host's directory, not the layout the tools
    // define: this is the row of that manifest as it was written on that machine.
    ['internal/tools', 'camel-cleanup.rows.sh', '# row  checkout\t/home/u/camel-work/tmp/lane-1/src\n'],
    ['test', 'plans/feat/mm/writings.plan.toml', '[[test]]\nname = "x"\ndesc = "The ruling of 2026-11-15 stopped asking it."\n'],
    // The owner field names the lane that owns the case, and the plans spell a lane code there, so a
    // lane code in that field is not a trace. The same field carrying a day is still refused: the
    // condition that exempts is the lane code, not the field.
    ['test', 'plans/feat/mm/other.plan.toml', '[[test]]\nname = "y"\nknown_fail_owner = "unowned since 2026-11-04"\n'],
    // A stage in a comment is the step a refactor had reached, and it is refused wherever it was
    // written; the `clean` list carries the same words in a case's `desc`, where the stage is the
    // artifact's and the field is what tells the two apart.
    ['src', 'kernel/ops/staged.h', '// This landed at stage 2 of the refactor, before the split.\n'],
    ['test', 'plans/feat/mm/third.plan.toml', '[[test]]\nname = "z"\n# The author\'s ruling of 2026-11-23 is why.\n'],
    ['test', 'cases/compile/loop.cml', '// The notation the author gave on 2026-11-23.\n'],
    ['test', 'cases/compile/tuple.cml', '// It was 当时 read the other way round.\n'],
    ['test', 'cases/compile/branch.cml', '// Green today, measured 2026-11-05: exit 0.\n'],
    // A date of any year: the pattern does not name the years the project has lived through.
    ['test', 'cases/compile/later.cml', '// Measured 2031-04-02 on the same host.\n'],
    // The name is what the other entries cite and what a reader quotes, so a trace in one is refused
    // where it was written, not only in the `desc` beside it.
    ['test', 'plans/feat/mm/named.plan.toml', '[[tests]]\nname = "extract_D-1123-78"\ndesc = "Two writings of `a + 1` are one value."\n'],
    // A calendar date is the record of *when*, and the four ways a comment spends one -- each line
    // below is one of them, taken from the tree where it was found. A date is not refused because it
    // is a date: it is refused because the sentence around it says what the project did or measured
    // on that day, and a reader a year later cannot tell which tree the claim stood on. The next
    // reader who wants the count lower meets these four cases: they are here so that the change is
    // made in the comments, where the claim stays and the day goes, and not by teaching the pattern
    // that a date is not its business.
    //
    // A status that ended on the day.
    ['test', 'plans/feat/compile/ended.plan.toml', '[[test]]\nname = "k"\n# This case was marked known_fail until 2026-11-04, against the rule.\n'],
    // A reading taken on the day.
    ['test', 'cases/compile/loaded_host.cml', '// Measured 2026-11-04 on a loaded host (1 m load 20.8-21.0): value= 3.0.\n'],
    // A rule dated instead of stated -- the day stands where the rule's content belongs.
    ['test', 'cases/compile/dated_rule.cml', '// The transposed product is a Gemm instead of a MatMul beside a Transpose (rule of 2026-10-26).\n'],
    // An incident of the tooling on the day.
    ['internal/tools', 'row-drop.test.ps1', '# A bulk re-record on a tree missing seven `.cml` files deleted their rows on 2026-11-17.\n'],
    // A date that is a segment of a page name: the name is how a later comment cites the page, so
    // the day outlives the page.
    ['test', 'plans/feat/opt/page.plan.toml', '[[test]]\nname = "p"\ndesc = "Difference test for the page `2026-11-15-can-a-commit-depend-on-unrelated-writes`."\n'],
    // The paper's own identifiers, each in the tree it was found in once those trees were read: a
    // research-question label in a benchmark driver's comment, a venue with the year of the
    // submission in a page about the tables, the archive the manuscript lives in, the consortium's
    // path, and one machine's layout written as a default in a driver.
    ['benchmarks', 'rq1/tools/rq1_readings.mjs', '// The RQ1 table is written from these rows.\n'],
    ['benchmarks', 'cc/paper-data/paper-data.mjs', '// Submitted to CC2027: the tables have to match the archive.\n'],
    ['docs', 'design/graph-model/README.cn.md', 'The draft lives in Camel-Archive/paper, outside this tree.\n'],
    ['docsgen', 'rule-match-throughput/README.cn.md', 'The measurements below are the ones Kogler7/ produced.\n'],
    // A pointer from a public file into the handover directories: the reader cannot open it.
    ['examples', 'kernel/first.cml', '// The script that produced this is described in internal/lanes/merge-seat.md.\n'],
    ['benchmarks', 'rq2/run.py', '# The output goes to D:\\Temp\\camel-local-rewrite, on the machine it was written on.\n'],
    // A page's line is prose in full: a page has no comment syntax, so a dated sentence in it is
    // read the way a comment is.
    ['docs', 'language/03_program_model.md', 'This was measured on the pool at D:\\Projects\\Camel-wt in November.\n'],
];

const clean = [
    ['src', 'kernel/core/mm/mm.cpp', '// A coercion decides with 5.4: a rank-zero operand spreads as that value.\n'],
    // A lane code where a plan states which lane owns the case: the field's subject is the lane, so
    // the word is the answer to "whose" and not a record of how the code got here.
    ['test', 'plans/feat/mm/owned.plan.toml', '[[test]]\nname = "o"\nknown_fail = ["nvm"]\nknown_fail_owner = "lane-shapeext"\n'],
    // A stage of the artifact a case measures, in the field that describes the case: the same three
    // words in a comment are refused (see `cases`), and the field is the condition.
    ['test', 'plans/feat/mm/staged.plan.toml', '[[test]]\nname = "s"\ndesc = "the stage 2 model compiles and stops in `attention.pb`: same tensors, one step later."\n'],
    ['test', 'plans/feat/mm/clean.plan.toml', '[[test]]\nname = "w"\ndesc = "Two writings of `a + 1` are one value."\nprogram = "let d = 2026-11-15"\n'],
    // The work root the tools define, written the way they write it: rooted at `$HOME` or `~`, or
    // under `...` in a quoted placeholder. That is the layout this script works on, not a record of
    // where somebody worked; only a concrete `/home/<name>/` prefix is the record.
    ['internal/tools', 'camel-cleanup.laid-out.sh', '# The root is $HOME/camel-work/tmp and the bare is ~/camel-work/Camel.git.\n'],
    // The same two lines the date cases refuse, with the day gone and the claim kept: what a comment
    // looks like after the record is removed. A test that only plants traces never says what the
    // clean side of a date is, and the answer is not "a date that looks harmless" -- it is the day
    // deleted, which is why these two pass and the cases above do not.
    ['test', 'plans/feat/compile/rewritten.plan.toml', '[[test]]\nname = "k"\n# This case passes against the rule: it cannot pass with a mark, an owner and a reason.\n'],
    ['internal/tools', 'camel-cleanup.measured.sh', '# 48 compile jobs on a 32-core host (load 88).\n# Measured on a loaded host (1 m load 20.8-21.0): 47750 ms of CPU.\n'],
    // The other side of the identifiers above. "RQ" only labels the paper when a digit follows it;
    // a venue name without the year of our submission is the venue; a paper cited for its content
    // carries no year of ours; a weight matrix and an exponent are written `W1` and `E2` and are
    // arithmetic. The project's own tooling is a path a reader can open, and `tiles/internal` is a
    // directory of the tiles library, so neither is a way out of the tree.
    ['benchmarks', 'local-rewrite/jit_invoke.py', '# The four sections are the ones the ablation runs.\n'],
    ['docs', 'design/graph-store/README.cn.md', 'The row is written by internal/tools/camel-remote.ps1, which is in this tree.\n'],
    ['src', 'stdlib/tiles/src/sync.cpp', '// The generated layout headers are in the tiles/internal directory.\n'],
    // The directory the tools read their items from is the tooling's own layout, like `internal/tools`.
    ['scripts', 'promote.mjs', '// The work item says when it is open; the items live under `internal/work`.\n'],
    ['docs', 'technical/gemm.md', 'The counter layout is the one the Philox paper gives; the tiles are held by the pool.\n'],
    ['src', 'kernel/core/matmul.cpp', '// x@W1 [256,784] then E2 folds into the bias table.\n'],
];

function tree(files) {
    const root = fs.mkdtempSync(path.join(os.tmpdir(), 'traces-'));
    for (const [dir, name, text] of files) {
        const file = path.join(root, dir, name);
        fs.mkdirSync(path.dirname(file), { recursive: true });
        fs.writeFileSync(file, text, 'utf8');
    }
    return root;
}

function run(root, extra = []) {
    try {
        const stdout = execFileSync(process.execPath, [checker, '--root', root, ...extra], { encoding: 'utf8' });
        return { status: 0, stdout };
    } catch (error) {
        return { status: error.status, stdout: `${error.stdout ?? ''}${error.stderr ?? ''}` };
    }
}

// The lines a report names, so a listing and a refusal can be compared line for line.
function named(stdout) {
    return stdout.split('\n').filter((line) => /^\s{2}\S.*:\d+: /.test(line));
}

test('every spelling that occurred is caught, in the tree and file type it occurred in', () => {
    for (const [dir, name, text] of cases) {
        const root = tree([[dir, name, text]]);
        const { status, stdout } = run(root);
        const rel = path.join(dir, name);
        assert.equal(status, 1, `${rel} should be refused, but the check passed: ${text.trim()}`);
        assert.ok(stdout.includes(rel), `${rel} should be named in the report, got: ${stdout}`);
        fs.rmSync(root, { recursive: true, force: true });
    }
});

test('a date or a hash that is data is not a trace', () => {
    const root = tree(clean);
    const { status, stdout } = run(root);
    assert.equal(status, 0, `data is not a comment, but the check refused it: ${stdout}`);
    fs.rmSync(root, { recursive: true, force: true });
});

test('the GPU lane domain in the tiles compiler is refused on purpose, and the comment changed', () => {
    // One word, two domains. In the loop lowering of `src/stdlib/tiles/src/compiler.cpp#loop`
    // the sentence was "a legal graph outside the initial lane-local subset remains a CPU
    // region" -- GPU lane domains, two lines after a message about lane domains, with nothing to
    // do with a project lane. The pattern cannot tell that word from a project lane code, and the
    // two ways out are not equal: a whitelist for one path grows until nobody reads it, while
    // rewording says the same thing ("the subset the initial lanes handle") and leaves the
    // pattern sharp. The comment was rewritten; the pattern was not.
    //
    // This case is here so the next person who meets it meets the decision as well -- and does not
    // "fix" the checker by teaching it the exception. The word itself is in the data below, not in
    // this comment: a comment that spells it would be the very hit it explains.
    const root = tree([['src', 'stdlib/tiles/src/compiler.cpp', '// A legal graph outside the initial lane-local subset remains a CPU region.\n']]);
    const { status, stdout } = run(root);
    assert.equal(status, 1, 'the pattern still refuses it: it was the comment that changed, not the check');
    assert.ok(stdout.includes('lane-local'), `the report should name the word: ${stdout}`);
    fs.rmSync(root, { recursive: true, force: true });
});

test('a run that read nothing is red, and says so', () => {
    // 0 traces and 0 files read print the same otherwise, so a checker whose patterns stopped
    // matching anything would report green forever.
    const root = fs.mkdtempSync(path.join(os.tmpdir(), 'traces-empty-'));
    const { status, stdout } = run(root);
    assert.equal(status, 1, 'an empty tree proves nothing and must not pass');
    assert.ok(stdout.includes('not read'), `the report should say nothing was read: ${stdout}`);
    fs.rmSync(root, { recursive: true, force: true });
});

test('the trees read are the program and the trees its record lives in', () => {
    const source = fs.readFileSync(checker, 'utf8');
    const block = source.match(/^const dirs = \[([\s\S]*?)\];$/m);
    assert.ok(block, 'the checker should name its directories in one array');
    for (const dir of [
        'src', 'scripts', 'internal/tools', 'test',
        'benchmarks', 'docs', 'docsgen', 'showcase', 'examples', 'cmake', 'agents',
    ]) {
        assert.ok(block[1].includes(`'${dir}'`), `${dir} should be read`);
    }
});

test('--list names the same lines and judges nothing, and the same tree without it is refused', () => {
    // A tree that carries traces has to be read before it can be worked through, and the reading has
    // to be the one the refusal would print: two lists of the same tree that disagree are two
    // patterns, and the one that is edited later is whichever a reader happens to open.
    const root = tree(cases.slice(0, 4));
    const judged = run(root);
    const listed = run(root, ['--list']);
    assert.equal(judged.status, 1, `a trace must be refused without the flag: ${judged.stdout}`);
    assert.equal(listed.status, 0, `--list must list and not judge, and it exited ${listed.status}: ${listed.stdout}`);
    assert.deepEqual(named(listed.stdout), named(judged.stdout), 'a listing and a refusal name the same lines');
    assert.equal(named(listed.stdout).length, 4, 'every planted trace should be named');
    assert.match(listed.stdout, /nothing judged/, 'a listing has to say it judged nothing, or it reads as a pass');
    fs.rmSync(root, { recursive: true, force: true });
});

test('--list of a tree that read nothing is still red', () => {
    // The flag lifts the verdict on traces, not the rule that a run which read nothing checked
    // nothing: an empty listing is exactly what a broken pattern prints.
    const root = fs.mkdtempSync(path.join(os.tmpdir(), 'traces-empty-list-'));
    const { status, stdout } = run(root, ['--list']);
    assert.equal(status, 1, '--list on a tree that could not be read proves nothing and must not pass');
    assert.ok(stdout.includes('not read'), `the report should say nothing was read: ${stdout}`);
    fs.rmSync(root, { recursive: true, force: true });
});

test('a clean tree stays clean with --list', () => {
    const root = tree(clean);
    const { status, stdout } = run(root, ['--list']);
    assert.equal(status, 0, `a clean tree must pass with the flag too: ${stdout}`);
    assert.match(stdout, /no trace/, `the reading should be printed with the verdict: ${stdout}`);
    fs.rmSync(root, { recursive: true, force: true });
});

// --- the commit messages -------------------------------------------------------------------------
//
// A commit message outlives the comment and is read by whoever looks up why a line changed, so it is
// read by the same rule. The two spellings that are a message's own subject matter -- the page a
// reading is recorded on, the commit it was measured at -- are the reason these cases exist in both
// directions: a dated ruling in a body is the refusal, and a page and a tree named in a body is what
// a message is for. A merge's subject names the lane it merged, which is the object of that
// sentence: it is read without the lane spellings, and the next line after it is not.

function repo(steps) {
    const root = fs.mkdtempSync(path.join(os.tmpdir(), 'traces-repo-'));
    const git = (...args) =>
        execFileSync('git', args, { cwd: root, encoding: 'utf8', stdio: ['ignore', 'pipe', 'pipe'] }).trim();
    git('init', '-q');
    git('config', 'user.email', 'traces@example.invalid');
    git('config', 'user.name', 'traces');
    let count = 0;
    const shas = [];
    const messageFile = (message) => {
        count += 1;
        const file = path.join(os.tmpdir(), `traces-message-${process.pid}-${count}.txt`);
        fs.writeFileSync(file, message.endsWith('\n') ? message : `${message}\n`, 'utf8');
        return file;
    };
    const stage = (files) => {
        for (const [name, text] of Object.entries(files ?? {})) {
            const file = path.join(root, name);
            fs.mkdirSync(path.dirname(file), { recursive: true });
            fs.writeFileSync(file, text, 'utf8');
        }
        git('add', '-A');
    };
    const commit = (message, files) => {
        const file = messageFile(message);
        stage(files);
        git('commit', '-q', '-F', file);
        fs.rmSync(file, { force: true });
        shas.push(git('rev-parse', 'HEAD'));
        return shas[shas.length - 1];
    };
    const branch = (name) => git('checkout', '-q', '-b', name);
    const merge = (name, message) => {
        const file = messageFile(message);
        git('merge', '--no-ff', '-q', '-F', file, name);
        fs.rmSync(file, { force: true });
        shas.push(git('rev-parse', 'HEAD'));
        return shas[shas.length - 1];
    };
    const trunk = () => git('rev-parse', '--abbrev-ref', 'HEAD');
    return { root, git, commit, branch, merge, shas, trunk, clean: () => fs.rmSync(root, { recursive: true, force: true }) };
}

test('a dated ruling in a commit message body is refused, and the commit is named', () => {
    const fixture = repo([]);
    const first = fixture.commit('Add the case the record names.', { 'src/one.h': '// one\n' });
    const second = fixture.commit(
        'Refuse the function called through a branch.\n\nThe ruling of 2026-11-15 stopped asking it.',
        { 'src/two.h': '// two\n' },
    );
    const { status, stdout } = run(fixture.root, ['--range', `${first}..${second}`]);
    assert.equal(status, 1, `a dated ruling in a message must be refused: ${stdout}`);
    assert.match(stdout, /process traces in commit messages: 1 in the commits of /, stdout);
    assert.ok(stdout.includes(second.slice(0, 10)), `the report should name the commit: ${stdout}`);
    assert.ok(
        stdout.includes('The ruling of 2026-11-15 stopped asking it.'),
        `the report should quote the sentence: ${stdout}`,
    );
    fixture.clean();
});

test('a clean commit message passes', () => {
    const fixture = repo([]);
    const first = fixture.commit('Add the case the record names.', { 'src/one.h': '// one\n' });
    const second = fixture.commit('Refuse the function called through a branch.', { 'src/two.h': '// two\n' });
    const { status, stdout } = run(fixture.root, ['--range', `${first}..${second}`]);
    assert.equal(status, 0, `a clean message must pass: ${stdout}`);
    assert.match(stdout, /commit message/, `the reading should say how many messages were read: ${stdout}`);
    fixture.clean();
});

test('a range judges the lines it added and not the traces the tree already held', () => {
    // The trees were widened to the ones the record lives in, and those trees already carry traces
    // by their nature: a page written before this check existed names its dates, and the benchmark
    // drivers name what they measured. Judging the tree would refuse every one of them, so the
    // verdict is about the lines the range added -- a commit that writes new clean lines passes
    // over a tree that is not clean, and the same commit adding one traced line does not.
    const fixture = repo([]);
    const first = fixture.commit('Add the case the record names.', {
        'docs/design/graph-model/README.cn.md': 'A page that already carries a date: measured 2026-11-04.\n',
    });
    const second = fixture.commit('Say what the value is.', { 'docs/design/graph-model/README.cn.md': 'The value is the operand\'s own.\n' });
    const cleanRange = run(fixture.root, ['--range', `${first}..${second}`]);
    assert.equal(cleanRange.status, 0, `an added clean line must pass over a tree that is not clean: ${cleanRange.stdout}`);
    const third = fixture.commit('Record the reading.', { 'docs/design/graph-model/README.cn.md': 'Measured 2026-11-05: the value is 3.\n' });
    const dirtyRange = run(fixture.root, ['--range', `${second}..${third}`]);
    assert.equal(dirtyRange.status, 1, `an added dated line must be refused: ${dirtyRange.stdout}`);
    assert.ok(dirtyRange.stdout.includes('README.cn.md'), `the refusal should name the page: ${dirtyRange.stdout}`);
    fixture.clean();
});

test('a comment with a date is still refused, and no message is reported for it', () => {
    const fixture = repo([]);
    const first = fixture.commit('Add the case the record names.', { 'src/one.h': '// one\n' });
    const second = fixture.commit('Note what the reading held.', {
        'src/dated.h': '// Measured on 2026-11-15, and it held.\n',
    });
    const { status, stdout } = run(fixture.root, ['--range', `${first}..${second}`]);
    assert.equal(status, 1, `the comment case is unchanged and must still be refused: ${stdout}`);
    assert.match(stdout, /process traces in comments: 1 /, stdout);
    assert.ok(stdout.includes(path.join('src', 'dated.h')), `the report should name the file: ${stdout}`);
    assert.ok(!stdout.includes('process traces in commit messages:'), `no message was planted: ${stdout}`);
    fixture.clean();
});

test("a merge subject naming the lane it merged passes, and the same lane name in a body does not", () => {
    const fixture = repo([]);
    fixture.commit('Add the case the record names.', { 'src/one.h': '// one\n' });
    fixture.branch('lane/traces-fixture');
    fixture.commit('Refuse the function called through a branch.', { 'src/two.h': '// two\n' });
    fixture.git('checkout', '-q', fixture.trunk());
    const merged = fixture.merge('lane/traces-fixture', 'Merge lane/traces-fixture into integration');
    const range = `${fixture.shas[0]}..${merged}`;
    const allowed = run(fixture.root, ['--range', range]);
    assert.equal(allowed.status, 0, `the merge subject names what was merged: ${allowed.stdout}`);

    // The same words one line below the subject are prose about who did the work, and that is the
    // trace: the exemption is the merge's subject, not the word.
    fixture.commit('Follow up on the merge.\n\nThis follows lane/traces-fixture.', { 'src/three.h': '// three\n' });
    const refused = run(fixture.root, ['--range', `${merged}..${fixture.shas[fixture.shas.length - 1]}`]);
    assert.equal(refused.status, 1, `a lane name in a body is still refused: ${refused.stdout}`);
    assert.match(refused.stdout, /process traces in commit messages: 1 /, refused.stdout);
    fixture.clean();
});

test('a message naming the page a reading is recorded on and the tree it was measured at passes', () => {
    const fixture = repo([]);
    const first = fixture.commit('Add the case the record names.', { 'src/one.h': '// one\n' });
    const second = fixture.commit(
        // The page and the tree are what a reader opens the message for; refusing them would teach
        // whoever meets the check to drop the evidence from the one record that keeps it.
        'Record the reading.\n\nThe page is internal/reports/cc-prelim/rewrite-native.csv and it was read at bf9687fbe4.',
        { 'src/two.h': '// two\n' },
    );
    const { status, stdout } = run(fixture.root, ['--range', `${first}..${second}`]);
    assert.equal(status, 0, `a message may name its evidence: ${stdout}`);
    fixture.clean();
});

test('a trailer line that names the tree the lane was read on passes, and the same path in a body line does not', () => {
    // The `Lane-Reading:` and `Owner-Rule-Change:` lines a merge lands with name the tree the lane
    // was read on, drive letter and pool included: naming it is what those lines are for, and it is
    // the reason the machine-path spellings are dropped on them. The same path one line further down
    // is a body sentence recording one machine where the reason belongs, and it is refused -- the
    // condition is the trailer, not the message.
    const fixture = repo([]);
    const first = fixture.commit('Add the case the record names.', { 'src/one.h': '// one\n' });
    const withTrailers = fixture.commit(
        'Merge the case that reads its own tip.\n\nLane-Reading: host profile build (`camel-remote.ps1 -Path D:\\Temp\\prl-shape`, RelWithDebInfo).\nOwner-Rule-Change: the pool at D:\\Projects\\Camel-wt is the one that counts.',
        { 'src/two.h': '// two\n' },
    );
    const ok = run(fixture.root, ['--range', `${first}..${withTrailers}`]);
    assert.equal(ok.status, 0, `the trailers may name the tree: ${ok.stdout}`);
    const prosePath = fixture.commit(
        'Say what was measured.\n\nThe run was made on D:\\Temp\\prl-shape, which is what the number is.',
        { 'src/three.h': '// three\n' },
    );
    const refused = run(fixture.root, ['--range', `${withTrailers}..${prosePath}`]);
    assert.equal(refused.status, 1, `a body line naming one machine's tree must be refused: ${refused.stdout}`);
    assert.match(refused.stdout, /The run was made on/, `the refusal should quote the body line: ${refused.stdout}`);
    const comment = fixture.commit('Say how the tree is laid out.', { 'src/four.h': '// The pool is D:\\Temp\\prl-shape here.\n' });
    const commentRefused = run(fixture.root, ['--range', `${prosePath}..${comment}`]);
    assert.equal(commentRefused.status, 1, `a comment naming one machine's tree must be refused: ${commentRefused.stdout}`);
    assert.ok(commentRefused.stdout.includes('four.h'), `the refusal should name the file: ${commentRefused.stdout}`);
    fixture.clean();
});

// --- the published ledger on the path the push hook takes -------------------------------------
// The hook calls this walk and passes no flag, so the exemption has to come from the ledger the walk
// reads itself. These cases plant a commit whose message carries a trace, name it in a ledger, and check
// that only the message is exempt: the lines it added and every comment are read as they always were.
test('a message the ledger names is exempt, and what the commit added is still read', () => {
    const fixture = repo([]);
    const first = fixture.commit('The tree starts here.', { 'src/base.h': '// base\n' });
    const published = fixture.commit('The ruling of 2026-11-15 stopped asking it.', { 'src/one.h': '// one\n' });
    const ledger = path.join(fixture.root, 'published.txt');
    fs.writeFileSync(ledger, `${published}  published before the rule\n`, 'utf8');

    const exempt = run(fixture.root, ['--ledger', ledger, '--range', `${first}..${published}`]);
    assert.equal(exempt.status, 0, `a message the ledger names must be exempt: ${exempt.stdout}`);
    assert.match(exempt.stdout, /1 message\(s\) exempt as published/, exempt.stdout);

    // The same exemption, with a trace in a line the commit added: the message is skipped, the line is not.
    const added = fixture.commit('Add the case the record names.', {
        'src/two.h': '// The ruling of 2026-11-15 stopped it.\n',
    });
    fs.appendFileSync(ledger, `${added}  published before the rule\n`, 'utf8');
    const lines = run(fixture.root, ['--ledger', ledger, '--range', `${published}..${added}`]);
    assert.equal(lines.status, 1, `a trace in an added line is refused even when the message is exempt: ${lines.stdout}`);
    fixture.clean();
});

test('a message the ledger does not name is still refused', () => {
    const fixture = repo([]);
    const first = fixture.commit('The tree starts here.', { 'src/base.h': '// base\n' });
    const second = fixture.commit('The ruling of 2026-11-15 stopped asking it.', { 'src/one.h': '// one\n' });
    const ledger = path.join(fixture.root, 'published.txt');
    fs.writeFileSync(ledger, '', 'utf8');
    const { status, stdout } = run(fixture.root, ['--ledger', ledger, '--range', `${first}..${second}`]);
    assert.equal(status, 1, `a message the ledger does not name must be refused: ${stdout}`);
    fixture.clean();
});

test('a ledger entry exempts the message and never a comment', () => {
    const fixture = repo([]);
    const first = fixture.commit('The tree starts here.', { 'src/base.h': '// base\n' });
    const published = fixture.commit('Measured at commit 0123456789abcdef0123456789abcdef01234567.', {
        'src/one.h': '// The ruling of 2026-11-15 stopped it.\n',
    });
    const ledger = path.join(fixture.root, 'published.txt');
    fs.writeFileSync(ledger, `${published}  published before the rule\n`, 'utf8');
    const { status, stdout } = run(fixture.root, ['--ledger', ledger, '--range', `${first}..${published}`]);
    assert.equal(status, 1, `a comment is refused even in a commit whose message is exempt: ${stdout}`);
    assert.match(stdout, /process traces in comments: 1/, stdout);
    fixture.clean();
});

// ----------------------------------------------------------------------------------------------
// What a message may cite. A commit's object name is the one reference a message carries on purpose
// -- it says which tree a claim was measured at -- so it is allowed there and refused in a comment,
// where a name without its sentence records a step rather than citing one. Everything else a message
// is refused for stays refused: the lane spelling below is the same sentence the comment rule refuses.
test('a message that cites a commit passes, and the same citation in a comment is refused', () => {
    const fixture = repo([]);
    const first = fixture.commit('Add the case the record names.', { 'src/one.h': '// one\n' });
    const second = fixture.commit(
        `Refuse the function called through a branch.\n\nMeasured at commit ${first}.`,
        { 'src/two.h': '// two\n' },
    );
    const cited = run(fixture.root, ['--range', `${first}..${second}`]);
    assert.equal(cited.status, 0, `a message citing a commit must pass: ${cited.stdout}`);

    const third = fixture.commit('Record the case the citation names.', { 'src/three.h': `// See commit ${first}.\n` });
    const commented = run(fixture.root, ['--range', `${second}..${third}`]);
    assert.equal(commented.status, 1, `a comment citing a commit must still be refused: ${commented.stdout}`);
    fixture.clean();
});

test('a message that says "this lane" is still refused', () => {
    const fixture = repo([]);
    const first = fixture.commit('Add the case the record names.', { 'src/one.h': '// one\n' });
    const second = fixture.commit('Both faces this lane reads carry such graphs.', { 'src/two.h': '// two\n' });
    const { status, stdout } = run(fixture.root, ['--range', `${first}..${second}`]);
    assert.equal(status, 1, `a lane spelling in a message must be refused: ${stdout}`);
    fixture.clean();
});
