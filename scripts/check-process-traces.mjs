#!/usr/bin/env node
// Copyright (c) the OpenCML Organization
// SPDX-License-Identifier: MIT

// Comments say what the code does and why; they do not record how the project got there.
// This check refuses the traces that are unambiguous: a path into the handover pages, a dated
// ruling, a role name, a host name or a local path, a calendar date of any year, the step a refactor
// had reached (a stage or step number), a lane branch name or lane code, a work item number
// (`D-<year>-<n>`, `C-<year>-<n>`) or the task board number the work was handed out under
// (`task-<n>`), a commit hash (in backticks, after the word that names a commit,
// or bare when it resolves as a commit in the repository), a phrase that stands in for who decided
// what, and a narration of a state the code has left. It reads comment text only
// (after `//`, `///`, `#` in CMake/TOML/shell/PowerShell, and inside `/* */`), so a date or a path
// that is data in a string literal is not its business. A test plan's `name`, `desc` and
// `known_fail_*` fields are prose a person reads when they pick the case up -- the name is what the
// other entries cite -- so those count as comments: they are scanned too. Two of the spellings are
// asked of a field with a condition a comment does not need (see `fieldPattern` and `ownerPattern`).
//
// The step a refactor had reached is the trace this check exists for: `refactor stage 2.3` records
// a schedule, and a schedule expires while the code does not, so the page it pointed at is gone six
// months later and the comment reads like a constraint that is not one. What a comment may say is
// what the code does and why; when the code is what a later step of a plan would have made it, the
// comment says that, not the step.
//
// A bare hash is matched only when it is seven or more hex digits holding at least one digit and one
// letter AND `git cat-file` resolves it as a commit of the repository under `--root`. Hex that does
// not name a commit (a mask, a checksum, a colour) is not a trace, and code is never read here: a
// constant written in code is not a comment.
//
// The trees read are `src/`, `scripts/`, `internal/tools/` and `test/` -- the program -- together
// with the trees that carry the record of how it was measured and written up: `benchmarks/`,
// `docs/`, `docsgen/`, `showcase/`, `examples/`, `cmake/` and `agents/`. A check that reads one tree
// cannot say anything about the others, and a green light from it is read as "the tree is clean".
// The pages that exist to record a schedule -- dispatch plans, the principles log, the roadmap and
// the plan guide -- are excluded by path, in one list, because a dated ruling is what such a page
// is for; nothing else under `docs/` is exempt.
//
// A source file's prose is its comments. A markdown page has no comment syntax, so every line of it
// is prose and is read whole; a Python driver's `#` is a comment like a shell's.
// The reading is printed with the verdict, and a whole-tree run that read nothing is red: "0 traces"
// and "0 files scanned" print the same otherwise, and a checker whose pattern stopped matching
// anything would then report green forever. The reading also names the directories it read.
//
// A pattern always catches some of the same word in another domain, and the check has met this
// twice: `/*` in a shell comment is a glob (`out/*/`), not the start of a block, and `lane-1` or
// `<lane>-<time>` in a documented path is a placeholder for some lane, not the name of one. Both
// were fixed by giving the word a semantic condition -- a block only opens in C-like languages, a
// lane code holds at least one letter -- and neither by an allowlist, because an allowlist of
// one-word exceptions grows until nobody reads it while a condition is stated where the pattern is.
// When a hit turns out to be a different domain, ask which condition distinguishes it, and put that
// condition in the pattern.
//
// A commit message is prose of the same kind, and it is where the trace that fell out of a comment
// lands: a message is read by the person who looks up why a line changed, and a dated ruling there
// is the same expired pointer it was in the comment. So the subject and the body
// of every commit the range carries are read, and the reading names the commit and the sentence. It
// is not an option: a checker that has to be asked to read the half of the record that outlives the
// code reads half a record by default.
//
// Two spellings are asked of a message differently, each for a stated reason (see
// `messagePattern` and `mergeSubjectPattern`): a message names the page a reading is recorded on and
// the commit it was measured at, which is what a reader opens the message for, and a merge's subject
// names the lane it merged, which is the object of that sentence. A third is asked of two lines of
// the message only: `Lane-Reading:` and `Owner-Rule-Change:` are the trailers a merge lands with, and
// naming the tree the reading was taken on is what they are for, so a machine path is read there and
// in no other line of a message (see `trailerPattern`). Everything else -- the day, the
// ruling, the role, the host, the step a refactor had reached, the work item number, the
// dispatch number -- is
// refused there exactly as it is in a comment. A message is one record, so a commit is named once,
// on its first offending line. Without `--range` there is no set of commits to read, and the reading
// is the tip commit's own message -- the one a reader of this checkout meets first.
//
// One question, asked of two things. A change is judged on the lines it adds: `--range <a>..<b>`
// scans the files as they stand at `<b>` and keeps the hits that fall on a line the diff from `<a>`
// to `<b>` added, so a push is refused for the traces it writes and not for the ones the tree
// already held. Without `--range` the whole working tree is read. A tree that already carries traces
// has to be read before it can be worked through, so `--list` prints the same report and exits 0: it
// asks for the reading and not for the verdict. It is a flag on this script rather than a second
// script because a listing and a refusal must name the same lines -- two readers of one pattern are
// two patterns the day one of them is edited -- and it says "nothing judged" on its own line,
// because output that reads like a check and exits 0 is the gate that passes everything.
//
// Usage: node scripts/check-process-traces.mjs --root <dir> [--range <a>..<b>] [--list]
//   exit 0 when clean (or listing), 1 with a list of the traces found
//   exit 2 when the tree was not named or the range could not be read: an unreadable range is not
//   an empty one
//
// `--root` is required and has no default: the directory a process was started in is not
// necessarily the tree the reader meant, so the tree is named here by the caller. A range is
// read in the repository that holds `--root`.
import fs from 'node:fs';
import path from 'node:path';
import { execFileSync } from './lib/child-process.mjs';
import { parseOptions } from './lib/args.mjs';
import { readPublished } from './process-traces-published.mjs';
import { printGuardCount } from './lib/guard-count.mjs'

// The command line, read by the one parser every check shares: a token this script did not declare is
// refused by name with this script's usage line, and the run ends before anything is scanned. A walk
// that silently read a different window would answer about it in green.
const cli = parseOptions(process.argv.slice(2), {
  label: 'check-process-traces',
  usage: 'node scripts/check-process-traces.mjs --root <dir> [--range <a>..<b>] [--ledger <path>] [--exempt-message <sha>] [--lines-only | --messages-only] [--list]',
  options: [
    { name: '--root', value: true },
    { name: '--range', value: true },
    { name: '--ledger', value: true },
    { name: '--exempt-message', value: true },
    { name: '--lines-only' },
    { name: '--messages-only' },
    { name: '--list' },
  ],
});
// The two halves this script judges, in one call or one at a time. A caller that asks half of the
// question gets the verdict on that half and nothing else: the comment half is the lines a range
// adds, and the message half is the messages of the commits it carries, and a caller reading a
// segment in layers (`scripts/lib/process-traces.mjs`) asks for one half per call so each is judged
// once, at the size it belongs to.
const linesOnly = cli.has('--lines-only');
const messagesOnly = cli.has('--messages-only');
if (linesOnly && messagesOnly) {
  console.log('check-process-traces: --lines-only and --messages-only name the two halves, not one reading, and neither is both.');
  process.exit(2);
}
// A listing is not a verdict, so the flag is read before anything is scanned and never changes what
// is scanned.
const listOnly = cli.has('--list');
// The name its count line carries, in the one shape the gate and `scripts/guards.mjs` parse.
const NAME = 'check-process-traces';
// A message that is already published is read by the person who looks up why a line changed, and an
// edit to it is a forced push, which this repository does not do. So a caller may name commits whose
// MESSAGE is exempt -- and only their message: the lines such a commit added are read exactly like any
// other commit's, and the count of what was waived is printed rather than left to the summary. The flag
// repeats; the ledger that feeds it lives beside the walk (see check-process-traces-commits.mjs).
const exemptMessages = new Set();
for (const value of cli.values('--exempt-message')) exemptMessages.add(value.trim());
// The ledger beside this walk is read by default. The push hook calls this script and can pass no flag,
// so a commit whose message is already published has to be exempt on the way in, not on a caller's
// memory: the ledger is the one record of that, and reading it here is what makes the exemption real.
// `--ledger` names another file (the cases do), and `--exempt-message` stays for a caller holding one
// commit. The ledger reader is `process-traces-published.mjs`, shared with the range tool.
const ledgerAt = cli.value(
  '--ledger',
  path.join(path.dirname(new URL(import.meta.url).pathname.replace(/^\/([A-Za-z]:)/, '')), 'process-traces-published.txt'),
);
for (const sha of readPublished(ledgerAt, 'check-process-traces').keys()) exemptMessages.add(sha);
const root = cli.value('--root');
if (!root) {
  console.log(
    'check-process-traces: --root <dir> is required. The directory a tool was started in is not ' +
      'necessarily the tree to read, so the tree is named by the caller and never inherited.',
  );
  process.exit(2);
}
const rangeArg = cli.value('--range');
let rangeBase = '';
let rangeHead = '';
if (cli.has('--range')) {
  const parts = (rangeArg ?? '').split('..');
  if (parts.length !== 2 || !parts[0] || !parts[1] || parts[1].startsWith('.')) {
    console.log(`check-process-traces: --range wants <a>..<b>, and got '${rangeArg ?? ''}'.`);
    process.exit(2);
  }
  [rangeBase, rangeHead] = parts;
}
const ranged = cli.has('--range');

function git(...gitArgs) {
  return execFileSync('git', ['-C', root, '-c', 'core.quotepath=false', ...gitArgs], {
    encoding: 'utf8',
    maxBuffer: 1 << 28,
    stdio: ['ignore', 'pipe', 'pipe'],
  });
}

// The text of each `<rev>:<path>` in `names`, read by one `cat-file --batch`: one process answers
// for every file, where a process per file made a long range slow and gave each start its own chance
// to fail. A name git has no blob for is absent from the answer.
function blobTexts(names) {
  const texts = new Map();
  if (names.length === 0) return texts;
  const out = execFileSync('git', ['-C', root, 'cat-file', '--batch'], {
    input: names.join('\n') + '\n',
    maxBuffer: 1 << 30,
    stdio: ['pipe', 'pipe', 'pipe'],
  });
  let at = 0;
  for (const name of names) {
    const end = out.indexOf(10, at);
    if (end < 0) break;
    const head = out.toString('utf8', at, end);
    at = end + 1;
    const blob = head.match(/^[0-9a-f]{40,64} (\w+) (\d+)$/);
    if (!blob) continue;
    const size = Number(blob[2]);
    if (blob[1] === 'blob') texts.set(name, out.toString('utf8', at, at + size));
    at += size + 1;
  }
  return texts;
}

const dirs = [
  'src', 'scripts', 'internal/tools', 'test',
  // The trees that carry the measurements and the write-ups beside the program.
  'benchmarks', 'docs', 'docsgen', 'showcase', 'examples', 'cmake', 'agents',
];
const exts = new Set([
  '.cpp', '.h', '.hpp', '.cc', '.c', '.inc', '.def', '.cml', '.cmake',
  // The tool trees that grew traces while only `src/` was read, and -- once the benchmark and the
  // documentation trees were read -- their page, driver and table files.
  '.mjs', '.js', '.ps1', '.sh', '.toml', '.txt', '.md', '.py',
]);

// Pages whose subject is a record, and the table of them. Two kinds belong here.
//
// A page that records a schedule: a dispatch plan carries dated rulings by name, the principles log
// is the log of the rulings, the roadmap is the order of the work and the plan guide is how a plan
// is written. A date, a role and a host are what those pages are for.
//
// A page that records a reading: the benchmark trees keep the runs they measured and the data those
// runs produced, and a technical page may be the record of one measurement -- the date, the machine
// and the build are what its numbers are bounded by, so the numbers mean nothing without them. The
// distinction is the subject of the page, not its extension: a `.md` that describes a mechanism is
// still read, and every file the record pages do not name is judged as before, code or prose.
//
// Each is excluded by path, so a new page that wants the exemption has to be added here on purpose
// rather than by widening a pattern.
const logPages = [
  /^docs\/design\/.*\/plan[^/]*\.cn\.md$/,
  /^docs\/design-principles-log\.cn\.md$/,
  /^docs\/roadmap\.cn\.md$/,
  /^docs\/test-plans\.md$/,
  // The benchmark trees' review records and the data files the runs produced. `paper-data` holds
  // data and, beside it, the driver that writes it: only the data is a record, so the pattern names
  // the file types a reading lives in and leaves every program to be judged as before.
  /^benchmarks\/.*README[^/]*\.md$/,
  /^benchmarks\/.*\/paper-data\/.*\.(csv|json|txt|md)$/,
  // A technical page that is the record of one measurement of the JIT back end.
  /^docs\/technical\/07_jit_architecture\.md$/,
];
const isLogPage = (name) => logPages.some((one) => one.test(name));
// A test plan's prose fields: what a person reads when deciding whether the case is the one they
// need, so the same rule applies to them as to a comment. A test's `name` belongs to that set for a
// stronger reason: it is what other entries cite (`compare_to = "writings.extract"`), so a trace in
// a name outlives the step it recorded -- renaming it breaks the references and keeping it publishes
// the step -- while the name is also the one string a reader quotes when they say which case is red.
const proseKeys = ['name', 'desc', 'known_fail_owner', 'known_fail_reason', 'note', 'title'];

// Two of these alternatives name a different domain when they are read in a test plan's field than
// when they are read in a comment, so they are held apart and the pattern is built from the answer
// the field gives. Neither is an allowlist: the condition below says which field is about something
// else, and every other spelling is still asked of it (see the note above `fieldPattern`).
const laneAlternatives = [
  '\\blane/[a-z0-9][a-z0-9-]*',
  // A name of that shape is a code, but the same shape also spells ordinary words: an adjective that
  // says where a thing lives reads exactly like a code. The words in the condition below are those
  // ordinary ones, listed rather than guessed at by length, so a new one is a line in this list.
  '\\blane-(?!(?:local|global|scope|aware|level|wide|side)\\b)[a-z0-9]*[a-z][a-z0-9]*(?:-[a-z0-9]+)*\\b',
];
const stageAlternative = '\\bstage\\s+\\d+(?:\\.\\d+)?\\b';
// A pointer from the public tree into the handover directories: the reader of a public file cannot
// open it, so the sentence it backs has nothing behind it. `internal/tools/` is the project's own
// tooling -- a path inside this tree a reader can open -- and `tiles/internal` is a C++ directory of
// the tiles library, so both are read as the code's own layout rather than as a way out of the tree.
// `internal/work/` goes with the tooling for the same reason: it is where the tools keep the items
// they read and write, so a comment that says the tool reads them from there describes the layout.
// It is named here because a commit message is where the evidence page is supposed to be named (see
// `messagePattern`), and that is the one place this spelling is dropped.
const internalPointerAlternative = '(?<!tiles/)internal/(?!tools\\b|work\\b|include\\b)';
// One machine's layout: a work root under a drive letter, or the pool the worktrees are cut into.
// Named here because a message is the record of where a reading was taken (the `Lane-Reading:` line
// of a merge names the tree it was measured at), so these are dropped there and refused in a
// comment, exactly like the page a reading is recorded on.
const machinePathAlternatives = ['\\b[A-Z]:\\\\(?:Temp|Projects)\\\\', '\\bCamel-wt\\b'];

// Two of the spellings are a commit message's own subject matter, and they are held apart so the
// message pattern can drop them (see `messagePattern`): the page a reading is recorded on, and the
// commit a message names.
const handoverAlternative = 'internal/(questions|plans|reports|reviews|archive)/|internal/(inbox|lanes|backlog)\\.md';
const namedCommitAlternatives = ['\\bcommit\\s+[0-9a-f]{6,40}\\b', '`(?=[0-9a-f]*[a-f])[0-9a-f]{7,40}`'];

// The past-tense clause with a verb that is not `be`, named here because the commit messages drop it
// (see `messagePattern`) and a comment keeps it: a message says what changed, so the state a line has
// left is its subject matter, while a comment describing that state points at something the reader of
// the code cannot see.
//
// The word in front of `used` decides the sentence: a form of `be` or `get` there makes it the passive
// of `use` -- what a thing is for, a fact about the code today -- and one word between the two leaves
// the same sentence (the be-form, an adverb such as `only`, then the verb). That word is allowed
// whatever it is, not a list of adverbs: the adverbs cannot be enumerated, and the be-form in front of
// it is the condition that decides. The adverb is not required for that reading, either -- a `be` form
// directly in front is the same passive. The `be` idiom below has no such allowance: there the verb
// itself is `be`, and the clause names a past state whatever stands in front of it.
const pastClauseAlternative =
    '(?<!\\b(?:is|are|was|were|am|be|been|being|get|gets|getting)(?:\\s+[A-Za-z]+)?\\s)\\bused to [A-Za-z]';

// A work item number as people say it, without its month and day. A comment keeps none of it; a
// message may name one, as published messages do (see `messagePattern`).
const shortItemAlternative = '(?<![A-Za-z0-9-])[DC]-\\d{3,4}(?![\\w-])';

const alternatives = [
    handoverAlternative,
    '\\bruling of 20\\d\\d',
    "\\bauthor'?s (ruling|answer|call|spec)",
    '\\(author[,)]',
    '\\bdecision-maker\\b',
    '\\bcoordinator\\b',
    // `owner` alone is a noun the code needs -- a region's owner, a slot's owner, a lock's owner --
    // and refusing it would refuse the vocabulary the model is written in. What is a record is the
    // sentence in which somebody decides something and the word is the subject of that verb. So the
    // word is refused in that shape only, and the shape is the list below rather than a guess.
    '\\bthe owner (?:ruled|said|asked|decided|chose|wrote|rejected|approved|named|wanted|directed)\\b',
    '负责人|决策者|协调者',
    '88zjwei',
    '/home/zjwei',
    // The work root is not a trace by itself: the tools define it, and they name it `$HOME/camel-work`,
    // `~/camel-work`, `.../camel-work`, so a comment that says where a temp directory goes is
    // describing the layout the code implements. What is a trace is one host's directory, which is
    // written with a concrete home in front: a manifest row reads `<home>/<user>/camel-work/tmp/...`
    // and those rows were written on one machine. The condition is the prefix, not the word.
    '(?<=/home/[a-z0-9_-]+/)camel-work',
    '\\b20\\d\\d-[01]\\d-[0-3]\\d\\b',
    // The step a refactor had reached, in the spellings it has been written in.
    '\\brefactor\\s+(?:stage|plan|step)\\b',
    stageAlternative,
    '\\bstep\\s+\\d+\\.\\d+\\b',
    '\\bthe ruling\\b',
    // A lane branch name, and a commit named in a comment.
    ...laneAlternatives,
    ...namedCommitAlternatives,
    // Who decided it, and which work item it was: neither belongs in the code. The left side is
    // "not a letter or a digit" rather than a word boundary because a test's name is written as one
    // token: a name that ends in an underscore and then a work item number has no boundary between
    // the two, and a name is where such a number is most likely to be glued on.
    '(?<![A-Za-z0-9])[DC]-\\d{4}-\\d+(?!\\d)',
    shortItemAlternative,
    // The same number, on the board the work is handed out from, is spelled `task-<n>`. A comment
    // that names one points at a dispatch, not at a fact about the code, and a run of digits after
    // `task-` is never anything else the reader meant.
    '\\btask-\\d+\\b',
    '待审',
    '\\bthis lane\\b',
    '\\biron rule \\d+\\b',
    // A state the code has left, in the words that narration uses. The English half is the same trace:
    // the phrase that names a past state points at something the reader cannot see.
    '曾经|原本|暂时|当时',
    '\\bused to be\\b',
    // The same idiom with a past-tense verb that is not `be`: a clause about what a piece of the
    // program did while it loaded names a state the code has left, just as the idiom above does. The
    // passive is a different sentence -- an answer that is what refuses a module says what the answer
    // is for today -- so a form of `be` or `get` in front of the phrase takes it out of this shape.
    // The `be` form above stays refused whatever stands in front of it: that is the idiom itself, not
    // a passive of `use`.
    pastClauseAlternative,
    // A schedule in the words the handover pages use for one: a list still open, a date that has not
    // arrived, a document's section named as a constraint.
    '未定清单|到那时',
    '\\b[a-z][a-z-]*-(?:spec|note|plan)\\s+\\d+(?:\\.\\d+)?\\b',
    // The label a decision of a design document carries without its year: it is a ruling, not a fact
    // about the code, and it has no year to make it look like a work item. The condition is the
    // citation around it -- inside a parenthesis or a list -- so a table row that starts with one is
    // that document's own subject and stays readable.
    '(?<=[(,]\\s?)D[1-9][0-9]?(?=[,)\\s])',
    // Whose pen a change is inside: a division of labour, not a boundary of the code.
    "\\boutside this change'?s (?:pen|scope)\\b",
    // The paper's own identifiers. `RQ` immediately followed by a digit is a research-question
    // label; no domain word has that shape, so it needs no noun around it. A venue with the year of
    // the submission, and the archive the manuscript is kept in, name the study a number was
    // measured for rather than a fact about the code. "the paper" alone is not refused: a published
    // paper is cited in comments for its content, and only these spellings say which manuscript.
    '\\bRQ[0-9]\\b',
    '\\b(?:CC|ECOOP|ICPC|MLSys)[ -]?20[0-9]{2}\\b',
    '\\bCamel-Archive\\b',
    '\\bKogler7/',
    // A pointer from the public tree into the handover directories. The handover spellings refused
    // above still hold; this one is the general case they were the first examples of (see
    // `internalPointerAlternative`).
    internalPointerAlternative,
    // One machine's layout written as a default: a work root under a drive letter, or the pool the
    // worktrees are cut into. The work root defined by the tools is not a trace (see above); a drive
    // letter in front of it is.
    ...machinePathAlternatives,
];

const build = (drop) => new RegExp(alternatives.filter((one) => !drop.includes(one)).join('|'));

// A comment is where all of it is refused.
const pattern = build([]);
// The collaboration layer names these as the things it works with: the channel's two ends,
// `owner` and a `lane/*` branch are nouns there, and a page that describes the channel says them as
// nouns. Only those words are let through, and only on these paths: a date, a dispatch number and a
// narration of what was done are refused there as everywhere else. The list is here, by path, so a
// reader can see what is exempt and argue with it; it is not folded into the pattern.
// A path that is not scanned keeps no exemption: an exemption means something only for a path the scan reaches.
const roleExemptDirs = ['internal/tools/camel-oversight/', 'agents/'];
const roleAlternatives = [
  '\\bdecision-maker\\b',
  '\\bcoordinator\\b',
  '\\bthe owner (?:ruled|said|asked|decided|chose|wrote|rejected|approved|named|wanted|directed)\\b',
  '负责人|决策者|协调者',
  ...laneAlternatives,
];
const noRolePattern = build(roleAlternatives);
const isRoleExempt = (key) => roleExemptDirs.some((dir) => key.split(path.sep).join('/').includes(dir));

// A test plan's field value is prose too, but two of the alternatives name something else there:
//
// - A case's `desc`, `name` and `known_fail_*` text numbers the stage of the artifact the case
//   measures -- a stage of a model or a pipeline, the thing the case is about -- where a comment's
//   number is the step a refactor had reached. The condition is the field, and it is the only one
//   that tells the two apart: a sentence about a model compiling and a sentence about a refactor
//   share their words once the nouns around the number are dropped, so the field has to decide.
// - `known_fail_owner` states which lane owns the case, and the plans spell a lane code there
//   (`docs/test-plans.md`, "known_fail_owner") -- the field names a lane the way a `known_fail` line
//   names a backend. The rest of `pattern` is asked of it unchanged: a date, a ruling, a hash or a
//   work item number in that field is still refused.
const fieldPattern = build([stageAlternative]);
const ownerPattern = build([stageAlternative, ...laneAlternatives]);

// A commit message is prose of the same kind, and one half of its vocabulary is what a message is
// for: the page a reading is recorded on and the commit a claim was measured at are how a reader
// gets from "why did this line change" to the evidence, and this check's own refusal prints "The
// history is the commit message." So those two spellings are dropped here and refused in a comment
// only. The general handover pointer goes with them: a message names the page, and the page itself
// is read as a file.
//
// The past-tense clause goes with them for the same reason: "the loader registered on the first ask,
// it did this while the library loaded before" is what a message is for -- the change and the state it
// left -- where the same sentence in a comment is read by someone looking for the code as it is now.
// It is dropped from the message pattern alone: a comment and a test plan's field value still refuse
// it, because those are written about the present.
const messagePattern = build([handoverAlternative, internalPointerAlternative, ...namedCommitAlternatives, shortItemAlternative, pastClauseAlternative]);

// A merge lands with a trailer line that states where the lane was read: `Lane-Reading:` names the
// tree, the build and the host, and `Owner-Rule-Change:` names the rule the branch was cut for.
// Naming the tree is what those lines are for -- the reading is the tree it was taken on -- so the
// machine-path spellings are dropped on those two lines and nowhere else: the same path in the body
// of the message records one machine where the reason belongs, and it is refused there as it is in
// a comment.
const trailerLines = /^(?:Lane-Reading|Owner-Rule-Change)\s*:/;
const trailerPattern = build([
  handoverAlternative,
  internalPointerAlternative,
  ...machinePathAlternatives,
  ...namedCommitAlternatives,
  shortItemAlternative,
]);

// A merge's subject names what was merged, and both spellings of that name are a lane and the one
// case where a lane name is the object of the sentence rather than a record of who did the work:
// the subject a merge writes under this project's branching rules is the branch it merged.
// So the subject of a merge is read without the lane spellings; every other line of it is read with
// the message pattern unchanged.
const mergeSubjectPattern = build([
  handoverAlternative,
  internalPointerAlternative,
  ...namedCommitAlternatives,
  shortItemAlternative,
  ...laneAlternatives,
  '\\bthis lane\\b',
]);

function commentText(line, state, lang) {
  // Returns [text inside comments on this line, still-in-block-comment].
  let text = '';
  let i = 0;
  let inBlock = state;
  let inString = null;
  while (i < line.length) {
    if (inBlock) {
      const end = line.indexOf('*/', i);
      if (end < 0) { text += line.slice(i); return [text, true]; }
      text += line.slice(i, end); i = end + 2; inBlock = false; continue;
    }
    const c = line[i];
    if (inString) {
      if (c === '\\') { i += 2; continue; }
      if (c === inString) inString = null;
      i++; continue;
    }
    if (c === '"' || c === "'") { inString = c; i++; continue; }
    if (lang === 'hash' && c === '#') { text += line.slice(i + 1); break; }
    // A regex literal starts where a value may start, and its body may hold `//` or `/*` without
    // either being a comment: `/\binternal\//` carries an escaped slash, and `[#/*]` a character
    // class. Read as comment syntax, the first of those turns the rest of the line into prose and
    // the second opens a block that never closes, which turns every following line of the file into
    // prose -- code becomes a hit and the check refuses lines nobody wrote as prose.
    if (c === '/' && line[i + 1] !== '/' && line[i + 1] !== '*') {
      const before = line.slice(0, i).replace(/\s+$/, '');
      const atValue = before === '' || /[([{,;:=!&|?+\-*%<>~^]$/.test(before) || /\breturn$/.test(before);
      if (atValue) {
        let j = i + 1;
        let inClass = false;
        while (j < line.length) {
          const d = line[j];
          if (d === '\\') { j += 2; continue; }
          if (d === '[') inClass = true;
          else if (d === ']') inClass = false;
          else if (d === '/' && !inClass) { j += 1; break; }
          j += 1;
        }
        i = j;
        continue;
      }
    }
    if (c === '/' && line[i + 1] === '/') { text += line.slice(i + 2); break; }
    // `/* */` is C's. In a shell or PowerShell file a `/*` is a glob (`out/*/`) or a path, and
    // opening a block on it never closes: everything after it reads as a comment, which turns code
    // into hits and makes the check refuse lines nobody wrote as prose.
    if (lang !== 'hash' && c === '/' && line[i + 1] === '*') { inBlock = true; i += 2; continue; }
    i++;
  }
  return [text, inBlock];
}

// A TOML line's prose: its `#` comment, and the value of a `desc` / `known_fail_*` style key. The
// value is read as text, not as data: it is the sentence a reader takes the case by.
function tomlProse(line, inBlockString) {
  const stripped = line.replace(/\s+$/, '');
  const trimmed = stripped.trimStart();
  if (inBlockString) {
    const end = stripped.indexOf('"""');
    return [end < 0 ? stripped : stripped.slice(0, end), end < 0, null];
  }
  const open = trimmed.match(new RegExp(`^(?:(${proseKeys.join('|')}))\\s*=\\s*(.*)$`));
  if (open) {
    const key = open[1];
    const value = open[2];
    if (value.startsWith('"""')) {
      const rest = value.slice(3);
      const end = rest.indexOf('"""');
      return [end < 0 ? rest : rest.slice(0, end), end < 0, key];
    }
    const quoted = value.match(/^"((?:[^"\\]|\\.)*)"/);
    return [quoted ? quoted[1] : value, false, key];
  }
  const hash = stripped.indexOf('#');
  if (hash >= 0) {
    // A `#` inside a string is data, not a comment: only take it when the quotes before it balance.
    const before = stripped.slice(0, hash);
    const quotes = (before.match(/"/g) || []).length;
    if (quotes % 2 === 0) return [stripped.slice(hash + 1), false, null];
  }
  return ['', false, null];
}

function* walk(dir) {
  if (!fs.existsSync(dir)) return;
  for (const entry of fs.readdirSync(dir, { withFileTypes: true })) {
    const p = path.join(dir, entry.name);
    if (entry.isDirectory()) yield* walk(p);
    else if (exts.has(path.extname(entry.name)) || entry.name === 'CMakeLists.txt') yield p;
  }
}

const hits = [];
// The commit-message hits of the same range, kept apart from the comment hits so the report can say
// which of the two it found: a reader fixing one has to know whether the sentence is in a file or in
// the history.
const messageHits = [];
const messageExempted = [];
// Lines whose comment text holds a token that may be a bare commit hash; they are judged once the
// repository has said which tokens name a commit.
const candidates = [];

let filesRead = 0;
let commentLines = 0;
let commitsRead = 0;
const unreadable = [];

// Seven or more hex digits with at least one digit and one letter, standing alone: a word made of
// the letters a-f ("defaced") and a plain number are not hashes, and `0x1f2e3d4` is a constant.
const hashToken = /(?<![0-9A-Za-z_])(?=[0-9a-f]*\d)(?=[0-9a-f]*[a-f])[0-9a-f]{7,40}(?![0-9A-Za-z_])/g;

// Reads one file's text. `only` is the set of 1-based line numbers whose comments are judged, or
// null for all of them. The comment state (an open block, a TOML string) is advanced on every line,
// judged or not, because a line that was not added can still open the block an added line sits in.
function scanText(key, rel, text, only) {
  const ext = path.extname(key);
  const toml = ext === '.toml';
  const lang = toml || ext === '.cmake' || ext === '.ps1' || ext === '.sh' || ext === '.txt' || ext === '.py'
    ? 'hash'
    : 'c';
  // A page has no comment syntax, so a page's line is prose in full; reading it as C would find no
  // comment on any line and report green over the whole documentation tree.
  const wholeLine = ext === '.md';
  let inBlock = false;
  let inTomlString = false;
  // A page's fenced block is a sample a reader copies: a date or a name inside it is the sample's,
  // not a record of what the project did, so the block is skipped whole.
  let inFence = false;
  text.split('\n').forEach((line, k) => {
    let prose;
    let keyed = null;
    if (toml) {
      const [value, still, key] = tomlProse(line, inTomlString);
      inTomlString = still;
      prose = value;
      keyed = key;
      // A `#` comment on the same line as a prose key is still a comment, and may carry a trace.
      const [comment] = commentText(line, false, 'hash');
      if (comment.trim()) prose += ' ' + comment;
    } else if (wholeLine) {
      if (/^``/.test(line.trim())) { inFence = !inFence; return; }
      prose = inFence ? '' : line;
    } else {
      const [value, still] = commentText(line, inBlock, lang);
      inBlock = still;
      prose = value;
    }
    if (!prose.trim()) return;
    if (only && !only.has(k + 1)) return;
    commentLines += 1;
    const entry = { file: key, n: k + 1, text: `${key}:${k + 1}: ${line.trim().slice(0, 160)}` };
    // Which domain a plan's field value is read in: `known_fail_owner` names a lane, the other prose
    // fields of a case number the stage of what the case measures, and a comment is read whole.
    const asked = keyed === 'known_fail_owner' ? ownerPattern : keyed ? fieldPattern : (isRoleExempt(key) ? noRolePattern : pattern);
    if (asked.test(prose)) {
      hits.push(entry);
    } else {
      const tokens = prose.match(hashToken);
      if (tokens) candidates.push({ entry, tokens });
    }
  });
}

function isScanned(name) {
  if (isLogPage(name)) return false;
  return exts.has(path.extname(name)) || name === 'CMakeLists.txt' || name.endsWith('/CMakeLists.txt');
}

// Reads one commit's message: the subject is its first line and the body the rest, and both are
// prose. A message is one record, so the first offending line names the commit and the rest of it is
// not printed again -- what the reader has to change is the message, not three of its lines. `merge`
// says the commit has two parents, which is what makes its subject the name of what was merged.
function scanMessage(sha, message, merge) {
  commitsRead += 1;
  if (exemptMessages.has(sha)) {
    messageExempted.push(sha);
    return;
  }
  const lines = message.split('\n');
  for (const [index, raw] of lines.entries()) {
    const line = raw.replace(/\s+$/, '');
    if (!line.trim()) continue;
    // A trailer line is the one place the tree a reading was taken on is named, so it is asked the
    // trailer pattern first; a merge's subject is asked without the lane spellings; every other line
    // is an ordinary sentence of the message.
    const asked = trailerLines.test(line)
      ? trailerPattern
      : merge && index === 0 ? mergeSubjectPattern : messagePattern;
    if (asked.test(line)) {
      messageHits.push({ sha, n: index + 1, text: `commit ${sha.slice(0, 10)}: ${line.trim().slice(0, 160)}` });
      return;
    }
  }
}

if (!ranged) {
  if (!messagesOnly) {
    for (const d of dirs) {
      for (const file of walk(path.join(root, d))) {
        let text;
        try {
          text = fs.readFileSync(file, 'utf8');
        } catch (error) {
          unreadable.push(`${path.relative(root, file)}: ${error.message}`);
          continue;
        }
        filesRead += 1;
        const rel = path.relative(root, file);
        const key = rel.split(path.sep).join('/');
        // A log page is read by nothing here: it is the page a dated ruling is written on, so reading
        // it would refuse the page for being what it is.
        if (isLogPage(key)) continue;
        scanText(key, rel, text, null);
      }
    }
  }
  // The tip commit's message, because a whole-tree read has no range to take a set of messages
  // from. A tree that is not a repository has no commit and none is invented for it.
  if (!linesOnly) {
    try {
      const head = git('rev-parse', 'HEAD').trim();
      const raw = git('log', '-1', '--no-color', '--format=%H%x1f%P%x1f%B', head, '--');
      const sep = raw.indexOf('\x1f');
      const headSep = raw.slice(sep + 1).indexOf('\x1f');
      const parents = raw.slice(sep + 1, sep + 1 + headSep).trim();
      scanMessage(head, raw.slice(sep + 1 + headSep + 1), parents.split(/\s+/).filter(Boolean).length > 1);
    } catch {
      // Not a repository: the message half of the record does not exist here.
    }
  }
} else {
  if (!messagesOnly) {
  // The lines the diff from the base to the head adds, per file. A header's `+++` line is only read
  // between `diff --git` and the first hunk: inside a hunk a line that begins with `++` is content.
  //
  // Rename detection is on, and it is what "the lines a person wrote" means: a move writes no line.
  // Read with `--no-renames`, every line of a moved file counts as written again, so an old comment
  // in a file that only changed directory refuses a push that touched none of it. `-M` collapses a
  // pure move to `similarity index 100%` and no hunk at all, and a move that also edited a line to
  // that one line. `R` stays in the filter: a renamed file whose content changed keeps its hunks
  // under the rename entry, and `A` alone would drop them. The push hook's header check reads the
  // same range with `--no-renames`, for the opposite reason: it asks where a file lands, not which
  // lines somebody wrote.
  let diff;
  try {
    // The empty tree is the base of a history that has no earlier commit; git knows its name but
    // only reads it once the object exists, and `mktree` writes that one object and nothing else.
    if (rangeBase === '4b825dc642cb6eb9a060e54bf8d69288fbee4904') execFileSync('git', ['-C', root, 'mktree'], { input: '', stdio: ['pipe', 'ignore', 'ignore'] });
    diff = git('diff', '--no-color', '--no-ext-diff', '-M', '-U0', '--diff-filter=AMR', rangeBase, rangeHead, '--', ...dirs);
  } catch (error) {
    const why = `${error.stderr ?? error.message}`.trim().split('\n')[0];
    console.log(`check-process-traces: the range ${rangeArg} could not be read: ${why}`);
    console.log('An unreadable range is not an empty one, so nothing is passed on it.');
    process.exit(2);
  }
  const added = new Map();
  let current = null;
  let inHeader = false;
  for (const line of diff.split('\n')) {
    if (line.startsWith('diff --git ')) {
      inHeader = true;
      current = null;
    } else if (inHeader && line.startsWith('+++ ')) {
      const name = line.slice(4).replace(/\t.*$/, '');
      current = name === '/dev/null' ? null : name.replace(/^b\//, '');
      if (current && !added.has(current)) added.set(current, new Set());
    } else if (line.startsWith('@@ ')) {
      inHeader = false;
      const hunk = line.match(/^@@ -\S+ \+(\d+)(?:,(\d+))? @@/);
      if (hunk && current) {
        const from = Number(hunk[1]);
        const count = hunk[2] === undefined ? 1 : Number(hunk[2]);
        for (let n = from; n < from + count; n++) added.get(current).add(n);
      }
    }
  }
  const read = [...added]
    .filter(([key, lineSet]) => isScanned(key) && lineSet.size > 0)
    .sort((a, b) => (a[0] < b[0] ? -1 : 1));
  let texts;
  try {
    texts = blobTexts(read.map(([key]) => `${rangeHead}:${key}`));
  } catch (error) {
    const why = `${error.stderr ?? error.message}`.trim().split('\n')[0];
    console.log(`check-process-traces: the files of ${rangeArg} could not be read: ${why}`);
    console.log('An unreadable range is not an empty one, so nothing is passed on it.');
    process.exit(2);
  }
  for (const [key, lineSet] of read) {
    const text = texts.get(`${rangeHead}:${key}`);
    if (text === undefined) {
      unreadable.push(`${key}: git holds no such file at ${rangeHead}`);
      continue;
    }
    filesRead += 1;
    scanText(key, key.split('/').join(path.sep), text, lineSet);
  }
  }
  if (!linesOnly) {
  // Every commit the range carries, oldest last: `git log` walks the commits that are in `<b>` and
  // not in `<a>`, which is the same set whose added lines were read above. A range that moved but
  // carries no commit (an amended tree at the same sha) reads none, and the reading says 0.
  let log;
  try {
    log = git('log', '--no-color', '--format=%H%x1f%P%x1f%B%x1e', `${rangeBase}..${rangeHead}`, '--');
  } catch (error) {
    const why = `${error.stderr ?? error.message}`.trim().split('\n')[0];
    console.log(`check-process-traces: the commit messages of ${rangeArg} could not be read: ${why}`);
    console.log('An unreadable range is not an empty one, so nothing is passed on it.');
    process.exit(2);
  }
  for (const record of log.split('\x1e')) {
    const chunk = record.replace(/^\n+/, '');
    if (!chunk.trim()) continue;
    const sep = chunk.indexOf('\x1f');
    if (sep < 0) continue;
    const rest = chunk.slice(sep + 1);
    const next = rest.indexOf('\x1f');
    if (next < 0) continue;
    const parents = rest.slice(0, next).trim();
    scanMessage(chunk.slice(0, sep).trim(), rest.slice(next + 1), parents.split(/\s+/).filter(Boolean).length > 1);
  }
  }
}

// Which candidate tokens are commits of this repository. `cat-file --batch-check` answers one line
// per input line, in order: `<oid> commit <size>` when the name resolves, `<name> missing` or
// `<name> ambiguous` when it does not.
function commitsAmong(tokens) {
  const names = [...new Set(tokens)];
  const resolved = new Set();
  if (names.length === 0) return resolved;
  let out = '';
  try {
    out = execFileSync('git', ['-C', root, 'cat-file', '--batch-check'], {
      encoding: 'utf8',
      input: names.map((name) => `${name}^{commit}`).join('\n') + '\n',
      maxBuffer: 1 << 26,
      stdio: ['pipe', 'pipe', 'ignore'],
    });
  } catch (error) {
    return resolved;
  }
  out.split('\n').forEach((answer, index) => {
    if (/^[0-9a-f]{40,64} commit \d+$/.test(answer)) resolved.add(names[index]);
  });
  return resolved;
}
const commits = commitsAmong(candidates.flatMap((one) => one.tokens));
for (const { entry, tokens } of candidates) {
  if (tokens.some((token) => commits.has(token))) hits.push(entry);
}

hits.sort((a, b) => (a.file === b.file ? a.n - b.n : a.file < b.file ? -1 : 1));
messageHits.sort((a, b) => a.n - b.n || (a.sha < b.sha ? -1 : 1));

// A file that could not be read is a trace that was not looked for.
if (unreadable.length) {
  console.log(`process traces in comments: not read -- ${unreadable.length} file(s) failed to read`);
  for (const u of unreadable) console.log('  ' + u);
  process.exit(ranged ? 2 : 1);
}

// The same for a whole-tree run that read nothing: it proves nothing, so it does not pass. A range
// that added nothing in these trees is a different thing -- there was nothing to read.
if (!ranged && !messagesOnly && (filesRead === 0 || commentLines === 0)) {
  console.log(
    `process traces in comments: not read -- ${filesRead} file(s) and ${commentLines} comment line(s) under ${dirs.join(', ')}`,
  );
  console.log('Nothing was scanned, so nothing was checked. Look at --root and the extension list.');
  process.exit(1);
}

const scope = ranged ? ` in the lines added by ${rangeArg}` : '';
const messageScope = ranged ? ` in the commits of ${rangeArg}` : ' in the tip commit';
const counts = `scanned ${filesRead} files, ${commentLines} comment lines`;
const messageCounts = `scanned ${commitsRead} commit message(s)`;
if (messageExempted.length) {
  console.log(
    `process traces in commit messages: ${messageExempted.length} message(s) exempt as published (their added lines were still read)`,
  );
}
if (hits.length || messageHits.length) {
  if (listOnly) {
    // The same lines a refusal prints, and the line that says which of the two this is: a reader who
    // pipes this into a gate has to meet the word "nothing judged" and not mistake a listing for a
    // pass.
    if (hits.length) {
      console.log(`process traces in comments: ${hits.length} listed${scope}, nothing judged (--list; ${counts})`);
      for (const hit of hits) console.log('  ' + hit.text);
    }
    if (messageHits.length) {
      console.log(
        `process traces in commit messages: ${messageHits.length} listed${messageScope}, nothing judged (--list; ${messageCounts})`,
      );
      for (const hit of messageHits) console.log('  ' + hit.text);
    }
    process.exit(0);
  }
  if (hits.length) {
    console.log(`process traces in comments: ${hits.length}${scope} (${counts})`);
    for (const hit of hits) console.log('  ' + hit.text);
    console.log('A comment says what the code does and why; drop the dated ruling, the handover path, the role,');
    console.log('the host, the refactor step, the lane name, the work item number and the commit hash.');
    console.log('The history is the commit message.');
  }
  if (messageHits.length) {
    console.log(`process traces in commit messages: ${messageHits.length}${messageScope} (${messageCounts})`);
    for (const hit of messageHits) console.log('  ' + hit.text);
    console.log('A commit message says what changed and why; it is read by whoever looks up why a line');
    console.log('changed, so the day, who ruled it, the role, the host, the refactor step, the work item');
    console.log('number and the dispatch number do not belong in it. The page a reading is recorded on and');
    console.log('the tree it was measured at do: naming them is what a message is for.');
  }
  // The two lists are one debt -- a comment and a message that record how the project got there --
  // and this is the number a caller reads: the sentence states it, and the line below carries it in
  // the shape the gate and `scripts/guards.mjs` parse.
  const total = hits.length + messageHits.length;
  console.log(
    `process traces: ${total} trace(s) in the tree's own text (${hits.length} in comments, ${messageHits.length} in commit messages${scope})`,
  );
  printGuardCount(NAME, total);
  process.exit(1);
}
const reading = `${counts}, ${messageCounts}, no trace${scope}`;
console.log(listOnly ? `${reading} (--list, nothing judged)` : reading);
if (!listOnly) printGuardCount(NAME, 0);
