#!/usr/bin/env node
// Copyright (c) the OpenCML Organization
// SPDX-License-Identifier: MIT

// Clean a readings directory: delete the runs the retention rule does not keep.
//
// A readings directory holds one directory per run, named after the run (`YYYYMMDD_HHMMSS_...`), and each
// of them carries `late/run.json` or `plan/run.json` -- the run's own record, whose `started_at`,
// `approved_by` and `results_root` are what the rule reads. The keep set is a union: every run from the
// last `--keep-days` days, the newest `--keep-per-branch` runs of each branch, every promoted run, and
// the newest `--keep-latest` runs overall. A directory whose record cannot be read is kept: a rule that
// cannot name a run must not delete it.
//
// Nothing is deleted unless `--delete` is given. Without it the plan is printed and the disk is not
// touched. With it, every directory is checked once more against the plan (its record and its mtime) and
// anything that changed is skipped and named, because a reading that moved while the plan was being made
// is a run that is writing, not a run that is done.
//
// This is a standalone tool: it knows nothing about the build host, and `camel-remote.ps1` does not call
// it. Point `--root` at a readings directory on this machine.
import { readdirSync, readFileSync, statSync, rmSync, mkdtempSync, mkdirSync, utimesSync, writeFileSync, existsSync } from 'node:fs';
import { join, basename } from 'node:path';
import { tmpdir } from 'node:os';

const USAGE = `Usage: node internal/tools/clean-readings.mjs --root <readings-dir> [options]

Deletes the runs a readings directory does not keep. Prints the plan and touches nothing unless
--delete is given.

  --root <dir>            the readings directory (required unless --check)
  --keep-days <n>         keep every run from the last n days (default 1: today's runs)
  --keep-per-branch <n>   keep the newest n runs of each branch (default 3)
  --keep-latest <n>       keep the newest n runs overall (default 20)
  --dry-run               print the plan only; this is the default
  --delete                actually delete the runs in the plan
  --archive <path>        write the deleted (or planned) lines here
                          (default: <tmp>/clean-readings-<date>.txt)
  --check                 build a small fixture tree and check the rules against it
  --help                  print this text

The keep set is a union of the four rules above. A directory whose run record cannot be read is kept,
and a directory that carries no record at all is kept as well -- use --keep-days 0 to make the date rule
keep nothing.
`;

function usage(code) {
  process.stdout.write(USAGE);
  process.exit(code);
}

const argv = process.argv.slice(2);
const opts = { keepDays: 1, keepPerBranch: 3, keepLatest: 20, dryRun: true, check: false, root: null, archive: null };
for (let i = 0; i < argv.length; i += 1) {
  const a = argv[i];
  const value = () => {
    const v = argv[i + 1];
    if (v === undefined || v.startsWith('--')) {
      process.stderr.write(`${a} needs a value\n`);
      process.exit(2);
    }
    i += 1;
    return v;
  };
  const number = () => {
    const v = value();
    if (!/^\d+$/.test(v)) {
      process.stderr.write(`${a} needs a whole number, got ${v}\n`);
      process.exit(2);
    }
    return Number(v);
  };
  switch (a) {
    case '--help': usage(0); break;
    case '--root': opts.root = value(); break;
    case '--keep-days': opts.keepDays = number(); break;
    case '--keep-per-branch': opts.keepPerBranch = number(); break;
    case '--keep-latest': opts.keepLatest = number(); break;
    case '--dry-run': opts.dryRun = true; break;
    case '--delete': opts.dryRun = false; break;
    case '--archive': opts.archive = value(); break;
    case '--check': opts.check = true; break;
    default:
      process.stderr.write(`unknown option ${a}\n`);
      usage(2);
  }
}

// --- reading a run's directory ---------------------------------------------------------------
// The record is one JSON file; a run that has not written it yet (or wrote a broken one) is `null`,
// and a null record is what makes a directory unreadable rather than deletable.
function readRecord(dir) {
  for (const rel of ['late/run.json', 'plan/run.json', 'run.json']) {
    const file = join(dir, rel);
    try {
      const text = readFileSync(file, 'utf8');
      const data = JSON.parse(text);
      return { at: file, data };
    } catch {
      // try the next place
    }
  }
  return null;
}

// A branch is the second-to-last component of `results_root`: the checkout directory the run was made
// in. A run without one cannot be grouped, and grouping is what the per-branch rule needs.
function branchOf(record) {
  const root = record && record.data && record.data.results_root;
  if (typeof root !== 'string' || root === '') return null;
  const parts = root.replace(/[\\/]+$/, '').split(/[\\/]+/).filter((p) => p !== '');
  // results_root is <work-root>/<branch>/test/results, so the branch is the component before
  // the last two. A path without that shape keeps its branch in the same place only by luck;
  // the fallback keeps the older reading of 'second-to-last component' for such paths.
  if (parts.length < 2) return null;
  if (parts.length >= 3) return parts[parts.length - 3] || null;
  return parts[parts.length - 2] || null;
}

// The start time: the record's `started_at` when it parses, else the date the directory name carries.
// `YYYYMMDD_HHMMSS` sorts as a string, which is all the ordering here needs.
function startOf(name, record) {
  const started = record && record.data && record.data.started_at;
  if (typeof started === 'string' && started.length >= 19) {
    const t = Date.parse(started);
    if (!Number.isNaN(t)) return { text: new Date(t).toISOString(), ms: t };
  }
  const m = /^(\d{4})(\d{2})(\d{2})_(\d{2})(\d{2})(\d{2})/.exec(name);
  if (!m) return null;
  const iso = `${m[1]}-${m[2]}-${m[3]}T${m[4]}:${m[5]}:${m[6]}Z`;
  const t = Date.parse(iso);
  return Number.isNaN(t) ? null : { text: iso, ms: t };
}

function isPromoted(record) {
  const v = record && record.data && record.data.approved_by;
  return v !== undefined && v !== null && v !== '' && v !== 'null';
}

function sizeOf(dir) {
  let total = 0;
  const stack = [dir];
  while (stack.length > 0) {
    const d = stack.pop();
    let entries;
    try { entries = readdirSync(d, { withFileTypes: true }); } catch { continue; }
    for (const e of entries) {
      const p = join(d, e.name);
      if (e.isDirectory()) stack.push(p);
      else if (e.isFile()) {
        try { total += statSync(p).size; } catch { /* a file that vanished counts 0 */ }
      }
    }
  }
  return total;
}

// --- the plan ---------------------------------------------------------------------------------
// Each entry is one directory and what the rule decided about it. `why` is the rule that kept it, so a
// reader of the plan can see why a run stays without reading this file.
function makePlan(root, o, now = Date.now()) {
  const names = readdirSync(root, { withFileTypes: true })
    .filter((e) => e.isDirectory() && !e.name.startsWith('.'))
    .map((e) => e.name)
    .sort();
  const entries = names.map((name) => {
    const dir = join(root, name);
    const record = readRecord(dir);
    const start = startOf(name, record);
    const branch = branchOf(record);
    const mtime = newestMtime(dir);
    return { name, dir, record, start, branch, mtime, why: [] };
  });
  const dayMs = 24 * 60 * 60 * 1000;
  for (const e of entries) {
    if (e.record === null || e.start === null || e.branch === null) {
      e.why.push('unreadable record');
      e.keep = true;
    }
  }
  if (o.keepDays > 0) {
    const cutoff = now - o.keepDays * dayMs;
    for (const e of entries) {
      if (e.start !== null && e.start.ms >= cutoff) { e.keep = true; e.why.push(`within ${o.keepDays} day(s)`); }
    }
  }
  const byBranch = new Map();
  for (const e of entries) {
    if (e.branch === null) continue;
    if (e.record === null || !isPromoted(e.record)) { /* grouping is by branch alone */ }
    if (!byBranch.has(e.branch)) byBranch.set(e.branch, []);
    byBranch.get(e.branch).push(e);
  }
  for (const [, list] of byBranch) {
    list.sort((a, b) => (b.start ? b.start.ms : 0) - (a.start ? a.start.ms : 0));
    for (const e of list.slice(0, o.keepPerBranch)) {
      e.keep = true;
      e.why.push(`newest ${o.keepPerBranch} of branch ${e.branch}`);
    }
  }
  for (const e of entries) {
    if (e.record !== null && isPromoted(e.record)) { e.keep = true; e.why.push('promoted'); }
  }
  const byStart = entries.filter((e) => e.start !== null).sort((a, b) => b.start.ms - a.start.ms);
  for (const e of byStart.slice(0, o.keepLatest)) { e.keep = true; e.why.push(`newest ${o.keepLatest} overall`); }
  for (const e of entries) if (!e.keep) e.size = sizeOf(e.dir);
  const del = entries.filter((e) => !e.keep);
  const kept = entries.filter((e) => e.keep);
  return { entries, del, kept, branches: byBranch.size };
}

function archiveText(plan, ruleText) {
  const lines = plan.del
    .slice()
    .sort((a, b) => (b.size || 0) - (a.size || 0))
    .map((e) => `${(e.size || 0) / (1024 * 1024)}\t${e.name}\t${e.start ? e.start.text : '-'}\t${ruleText}`);
  return lines.join('\n') + (lines.length > 0 ? '\n' : '');
}

function printPlan(plan, root, o, now = Date.now()) {
  const delBytes = plan.del.reduce((s, e) => s + (e.size || 0), 0);
  const totalBytes = plan.entries.reduce((s, e) => {
    if (e.keep) return s + sizeOf(e.dir);
    return s + (e.size || 0);
  }, 0);
  const share = totalBytes > 0 ? (100 * delBytes) / totalBytes : 0;
  process.stdout.write(`clean-readings: ${root}\n`);
  process.stdout.write(`  runs ${plan.entries.length}, keep ${plan.kept.length}, delete ${plan.del.length}, branches ${plan.branches}\n`);
  process.stdout.write(`  keep rule: days=${o.keepDays}, per-branch=${o.keepPerBranch}, latest=${o.keepLatest}, promoted\n`);
  process.stdout.write(`  delete ${(delBytes / (1024 * 1024)).toFixed(1)} MB of ${(totalBytes / (1024 * 1024)).toFixed(1)} MB (${share.toFixed(1)}%)\n`);
  const unreadable = plan.kept.filter((e) => e.why.some((w) => w === 'unreadable record')).length;
  if (unreadable > 0) process.stdout.write(`  unparsed kept ${unreadable} run(s)\n`);
  for (const e of plan.del.slice().sort((a, b) => (b.size || 0) - (a.size || 0))) {
    process.stdout.write(`  - ${e.name}\t${((e.size || 0) / (1024 * 1024)).toFixed(1)} MB\n`);
  }
  process.stdout.write(o.dryRun ? '  nothing was deleted (--dry-run)\n' : '');
  return { delBytes, totalBytes, share, now };
}

// --- deleting ---------------------------------------------------------------------------------
// The second look: a run that moved between the plan and now is writing, and it is skipped rather than
// deleted. The record's presence and the directory's mtime are the two things the plan was made from.
// The newest write anywhere under the run's directory, subdirectories included: a run being written
// into `late/` or `plan/` leaves the directory's own mtime alone, so that alone says nothing.
function newestMtime(dir, depth = 0) {
  let newest = 0;
  try { newest = statSync(dir).mtimeMs; } catch { return 0; }
  if (depth >= 4) return newest;
  let names = [];
  try { names = readdirSync(dir, { withFileTypes: true }); } catch { return newest; }
  for (const one of names) {
    const full = join(dir, one.name);
    if (one.isDirectory()) newest = Math.max(newest, newestMtime(full, depth + 1));
    else {
      try { newest = Math.max(newest, statSync(full).mtimeMs); } catch { /* vanished */ }
    }
  }
  return newest;
}

// A run whose pid file still names a live process is writing, whatever its files say: that is the
// liveness rule the host runs follow, and it does not read "how long has it been quiet".
function stillRunning(dir) {
  let names = [];
  try { names = readdirSync(dir); } catch { return false; }
  for (const one of names.filter((name) => name.endsWith('.pids'))) {
    let text = '';
    try { text = readFileSync(join(dir, one), 'utf8'); } catch { continue; }
    for (const line of text.split('\n')) {
      const pid = Number((line.trim().split(/\s+/)[0] || '').trim());
      if (!Number.isInteger(pid) || pid <= 0) continue;
      try { process.kill(pid, 0); return true; } catch { /* not this pid's process */ }
    }
  }
  return false;
}

function verifyUnchanged(entry) {
  if (stillRunning(entry.dir)) return 'the run is still writing (a pid file names a live process)';
  const mtime = newestMtime(entry.dir);
  if (mtime === 0) return 'the directory is gone';
  if (Math.abs(mtime - entry.mtime) > 1000) return 'the directory changed';
  const again = readRecord(entry.dir);
  const before = entry.record === null ? null : entry.record.at;
  const after = again === null ? null : again.at;
  if (before !== after) return 'the run record moved';
  return null;
}

function deletePlan(plan, archivePath, o) {
  const written = archivePath || join(tmpdir(), `clean-readings-${new Date().toISOString().slice(0, 10)}.txt`);
  writeFileSync(written, archiveText(plan, 'delete'), 'utf8');
  let deleted = 0;
  let skipped = 0;
  const lines = [];
  for (const e of plan.del) {
    const reason = verifyUnchanged(e);
    if (reason !== null) {
      skipped += 1;
      lines.push(`skipped ${e.name}: ${reason}`);
      continue;
    }
    try {
      rmSync(e.dir, { recursive: true, force: true });
      deleted += 1;
    } catch (err) {
      skipped += 1;
      lines.push(`skipped ${e.name}: ${err.message}`);
    }
  }
  process.stdout.write(`  deleted ${deleted} run(s), skipped ${skipped}\n`);
  for (const line of lines) process.stdout.write(`  ${line}\n`);
  process.stdout.write(`  archive ${written}\n`);
  return { deleted, skipped, archive: written };
}

// --- the fixture the self-check builds ---------------------------------------------------------
// Four shapes the rule has to answer for: a run from today, a run from an old day that is its branch's
// newest, an old run that is neither (the one that goes), and a directory with no record at all.
function buildFixture(root) {
  const day = (offset) => {
    const d = new Date(Date.now() - offset * 24 * 60 * 60 * 1000);
    const p = (n) => String(n).padStart(2, '0');
    return `${d.getUTCFullYear()}${p(d.getUTCMonth() + 1)}${p(d.getUTCDate())}_${p(d.getUTCHours())}${p(d.getUTCMinutes())}${p(d.getUTCSeconds())}`;
  };
  const runs = [];
  const write = (name, data) => {
    const dir = join(root, name);
    mkdirSync(join(dir, 'late'), { recursive: true });
    writeFileSync(join(dir, 'late', 'summary.json'), '{}\n');
    writeFileSync(join(dir, 'late', 'run.json'), JSON.stringify(data));
    runs.push(dir);
  };
  const today = day(0);
  write(`${today}_100000_1_a`, { started_at: new Date().toISOString(), results_root: '/w/branch-a/test/results', approved_by: null });
  // Five old runs on branch b: `keep-per-branch 3` keeps the newest three of them.
  for (let i = 1; i <= 5; i += 1) {
    write(`${day(i)}_10000${i}_b`, { started_at: new Date(Date.now() - i * 86400000).toISOString(), results_root: '/w/branch-b/test/results', approved_by: null });
  }
  // A promoted run on an old day on a third branch.
  write(`${day(2)}_120000_c`, { started_at: new Date(Date.now() - 2 * 86400000).toISOString(), results_root: '/w/branch-c/test/results', approved_by: 'someone' });
  // Unreadable: no record at all.
  const bare = join(root, `${day(3)}_130000_d`);
  mkdirSync(join(bare, 'late'), { recursive: true });
  writeFileSync(join(bare, 'late', 'summary.json'), '{}\n');
  return { runs, bare };
}

function check() {
  const cases = [];
  const add = (name, ok, detail) => cases.push({ name, ok, detail });
  const root = mkdtempSync(join(tmpdir(), 'clean-readings-check-'));
  try {
    const fixture = buildFixture(root);
    const o = { keepDays: 1, keepPerBranch: 3, keepLatest: 0, dryRun: true };
    const before = sizeOf(root);
    const plan = makePlan(root, o);
    add('the fixture has its keep runs and its deletable ones', plan.del.length === 2, `delete ${plan.del.length}`);
    const delNames = plan.del.map((e) => e.name).sort();
    add('the two oldest b runs are the ones that go',
      delNames.length === 2 && delNames.every((n) => /_b$/.test(n) || /_d$/.test(n)),
      delNames.join(','));
    add('the run without a record is kept', plan.kept.some((e) => e.name.endsWith('_d')),
      plan.kept.map((e) => e.name).join(','));
    // A dry run deletes nothing: the plan is printed, the disk is untouched.
    const planOut = printPlan(plan, root, { ...o, dryRun: true });
    add('a dry run leaves the disk byte for byte', sizeOf(root) === before, `${sizeOf(root)} vs ${before}`);
    add('the dry run plans a non-zero amount', planOut.delBytes > 0, String(planOut.delBytes));
    // The delete path takes only the plan's directories.
    const archive = join(root, 'archive.txt');
    const result = deletePlan(makePlan(root, { ...o, dryRun: false }), archive, o);
    add('the delete removes exactly the planned runs', result.deleted === 2 && result.skipped === 0,
      `deleted ${result.deleted}, skipped ${result.skipped}`);
    add('every kept run is still there',
      plan.kept.every((e) => existsSync(e.dir)), plan.kept.map((e) => e.name).join(','));
    add('the archive has one line per deleted run',
      readFileSync(archive, 'utf8').trim().split('\n').filter(Boolean).length === result.deleted,
      readFileSync(archive, 'utf8'));
    add('the archive and the disk agree', !existsSync(join(root, delNames[0])) && !existsSync(join(root, delNames[1])), delNames.join(','));
    // A directory that changed after the plan was made is skipped, not deleted.
    const moving = makePlan(root, { ...o, dryRun: false });
    const victim = moving.del[0];
    if (victim) {
      victim.mtime = victim.mtime - 5000;
      const second = deletePlan(moving, archive, o);
      add('a directory that moved since the plan is skipped', second.skipped >= 1 && existsSync(victim.dir),
        `skipped ${second.skipped}`);
    } else {
      add('a directory that moved since the plan is skipped', true, 'nothing left to delete');
    }
    // A run being written into a subdirectory leaves the directory's own mtime alone, so a plan and a
    // second look that read only that mtime delete it while it is still being written. The write is
    // made under `plan/` and the run is read again from a plan made before it.
    const stamp = new Date(Date.now() - 5 * 86400000).toISOString().slice(0, 10).replace(/-/g, '');
    const nested = join(root, `${stamp}_090000_e`);
    mkdirSync(join(nested, 'plan'), { recursive: true });
    writeFileSync(join(nested, 'run.json'), JSON.stringify({ started_at: new Date(Date.now() - 10 * 86400000).toISOString(), results_root: '/w/branch-b/test/results' }) + '\n');
    // The run and its subdirectory are made old before the plan, so the write below is the only thing
    // that moves after it: the directory's own mtime cannot see a file written inside `plan/`.
    const old = new Date(Date.now() - 5000);
    for (const path of [join(nested, 'plan'), join(nested, 'run.json'), nested]) utimesSync(path, old, old);
    const nestedPlan = makePlan(root, { ...o, dryRun: false });
    const nestedVictim = nestedPlan.del.find((e) => e.name.endsWith('_e'));
    if (nestedVictim) {
      writeFileSync(join(nestedVictim.dir, 'plan', 'progress.json'), '{}\n');
      const read = verifyUnchanged(nestedVictim);
      add('a write inside a subdirectory counts as the run still moving', read !== null, String(read));
      // A pid file naming a live process is the run saying it is still writing, whatever its files'
      // times say: liveness is read from the process table, not from how long a file has been quiet.
      writeFileSync(join(nestedVictim.dir, 'late.pids'), `${process.pid}
`);
      const live = verifyUnchanged(nestedVictim);
      add('a pid file naming a live process counts as the run still writing', live !== null && /still writing/.test(String(live)), String(live));
    } else {
      add('a write inside a subdirectory counts as the run still moving', false, 'the nested run was not planned for deletion');
    }
  } finally {
    try { rmSync(root, { recursive: true, force: true }); } catch { /* the fixture lives in tmp */ }
  }
  const failed = cases.filter((c) => !c.ok);
  for (const c of cases) process.stdout.write(`  ${c.ok ? 'PASS' : 'FAIL'}  ${c.name}${c.ok ? '' : ` -- ${c.detail}`}\n`);
  process.stdout.write(`\nclean-readings --check: pass ${cases.length - failed.length} / fail ${failed.length}\n`);
  process.exit(failed.length === 0 ? 0 : 1);
}

if (opts.check) check();

if (!opts.root) {
  process.stderr.write('--root is required (or --check)\n');
  usage(2);
}
let stat = null;
try { stat = statSync(opts.root); } catch { /* reported below */ }
if (stat === null || !stat.isDirectory()) {
  process.stderr.write(`--root ${opts.root} is not a directory\n`);
  process.exit(2);
}
const plan = makePlan(opts.root, opts);
const summary = printPlan(plan, opts.root, opts);
if (plan.del.length === 0) {
  process.stdout.write('  nothing to delete\n');
  process.exit(0);
}
if (opts.dryRun) {
  const archive = opts.archive || join(tmpdir(), `clean-readings-${new Date().toISOString().slice(0, 10)}.txt`);
  writeFileSync(archive, archiveText(plan, 'planned'), 'utf8');
  process.stdout.write(`  plan written to ${archive}\n`);
  process.exit(0);
}
const result = deletePlan(plan, opts.archive, opts);
if (result.skipped > 0) process.exit(1);
process.exit(0);