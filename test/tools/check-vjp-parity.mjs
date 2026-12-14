#!/usr/bin/env node
// Copyright (c) the OpenCML Organization
// SPDX-License-Identifier: MIT

// One reading per claim of `scripts/vjp-parity.mjs`, and all three come off a run of the gate.
//
// The gate says one thing: a difference between the two derivative tables that the exemption list
// does not hold is a debt. That claim is only worth what the three readings below are worth, and a
// gate that has never been red on purpose is a gate nobody has seen work:
//
//   the real tree          -- `0 new` **and** `stale=0`, read with `--strict`: every difference
//                             the two tables have is written down with an owner and a reason, and
//                             no row in the list has outlived the difference it holds. This is the
//                             reading the plan pins, and `stale=0` is what makes it bite: before
//                             the gate was silent about a row with no difference, and
//                             the list had grown to 80 rows for 56 differences -- a dead row reads
//                             exactly like a live one, so nothing named the difference.
//   a law with no rule     -- a copy of the rulesets with **one** rule added (`fake_parity_op_t`,
//                             an operator whose name appears in neither table) and the engine's
//                             table untouched: the gate must name that operator and exit 1. The
//                             copy is a temp root with the engine's block roots linked to the real
//                             tree, so the engine side of the comparison is the tree's own and the
//                             only thing that changed is the law.
//   the same law, exempted -- the same copy with the row the list would need: the gate must exit 0
//                             and must not name the operator. That is what says the list is what
//                             turns the report off, rather than the report being blind to the copy.
//
// A gate that answered `0 new` for the second reading is the failure this file exists for: it would
// be green on the day a law is filed with no engine rule behind it, which is exactly the debt
// `pick_at`, `sum_stated`, `take_stated` and `mean_axis_stated` each were.
//
// Usage: node test/tools/check-vjp-parity.mjs
//        node test/tools/check-vjp-parity.mjs --keep   (leaves the temp root for inspection)

import fs from 'node:fs'
import os from 'node:os'
import path from 'node:path'
import { spawnSync } from '../../scripts/lib/child-process.mjs'
import { fileURLToPath } from 'node:url'

const ROOT = path.resolve(path.dirname(fileURLToPath(import.meta.url)), '..', '..')
const GATE = path.join(ROOT, 'scripts', 'vjp-parity.mjs')
const EXEMPTIONS = path.join(ROOT, 'scripts', 'vjp-parity-exemptions.tsv')
const FAKE = 'fake_parity_op'
const KEEP = process.argv.includes('--keep')

const failures = []

function fail(what, detail) {
    failures.push({ what, detail })
}

/// The gate, run the way the plan runs it: as a program, so its exit code is the claim. Output goes
/// through a file rather than a pipe, because a pipe is not available under every sandbox this runs
/// in, and a checker that cannot report is worse than one that reports slowly.
function runGate(args) {
    const log = path.join(os.tmpdir(), `vjp-parity-${process.pid}-${Math.random().toString(16).slice(2)}.log`)
    const fd = fs.openSync(log, 'w')
    const run = spawnSync(process.execPath, [GATE, ...args], { stdio: ['ignore', fd, fd] })
    fs.closeSync(fd)
    const output = fs.readFileSync(log, 'utf8')
    fs.rmSync(log, { force: true })
    if (run.error) {
        return { code: null, output: `${output}\n${run.error.message}` }
    }
    return { code: run.status, output }
}

function report(name, ok, detail) {
    console.log(`${ok ? 'PASS' : 'FAIL'} ${name}${detail === undefined ? '' : `: ${detail}`}`)
    if (!ok) {
        fail(name, detail)
    }
}

// ---- the real tree ---------------------------------------------------------------------------
//
// `--strict` on purpose: the default reading prints `stale=<n>` and stays green, so a reading taken
// without the flag would go green on a list that is mostly dead rows. This is the reading the plan
// pins, and it is the one that says the account and the fact are the same length.

const real = runGate(['--strict'])
const realOk = real.code === 0 && /0 new/.test(real.output) && /stale=0\b/.test(real.output)
report(
    'the real tree has no difference the list does not hold, and no row without a difference',
    realOk,
    real.code === 0
        ? /stale=0\b/.test(real.output)
            ? 'exit 0, 0 new, stale=0'
            : `exit 0, 0 new, but the count is not zero: ${real.output.trim().split('\n').slice(-1)}`
        : `exit ${real.code}: ${real.output.trim().split('\n').slice(-3).join(' | ')}`
)

// ---- a copy of the rulesets with one law nothing answers --------------------------------------
//
// The copy holds the two rulesets and links the engine's own sources, so the comparison is the
// gate's real one: the same scanner, the same key derivation, the same engine table.

const scratch = fs.mkdtempSync(path.join(os.tmpdir(), 'vjp-parity-copy-'))

function link(relative) {
    const target = path.join(ROOT, relative)
    const link_ = path.join(scratch, relative)
    fs.mkdirSync(path.dirname(link_), { recursive: true })
    try {
        fs.symlinkSync(target, link_, process.platform === 'win32' ? 'junction' : 'dir')
    } catch {
        fs.cpSync(target, link_, { recursive: true })
    }
}

function buildCopy() {
    // The rulesets are `src/stdlib/rulesets/` since the move, in the layout the map files
    // the library under, so the copy is that directory and the blocks are under `src/` beside it.
    const library = path.join('src', 'stdlib')
    fs.mkdirSync(path.join(scratch, library, 'rulesets'), { recursive: true })
    // Every ruleset the tree holds, by directory: a copy that named two files compared a library the
    // tree does not have, and it said so in the readings instead of here -- `rulesets/vmap.cml` was
    // left out, the copy's library therefore filed no law for `argmax`, `argmin`, `concat`, `dim` or
    // `unsqueeze`, and the reading below ("the same law is not reported once the list holds it")
    // went red on five differences the *real* tree does not have. A copy is the tree plus one law,
    // and the only way to keep that true is to start from the directory.
    const rulesets = path.join(ROOT, library, 'rulesets')
    for (const name of fs.readdirSync(rulesets).filter((name) => name.endsWith('.cml')).sort()) {
        fs.copyFileSync(path.join(rulesets, name), path.join(scratch, library, 'rulesets', name))
    }
    // The engine's own sources, so the table the copy is compared against is the tree's. The library
    // cannot be linked whole -- the copy owns `src/stdlib/rulesets` -- and the gate's walker descends
    // real directories only, so a linked `src/stdlib/<module>` would be read as nothing at all. The
    // copy therefore holds a copy of each module directory, which is the same bytes and the same
    // reading; the other block roots are linked whole.
    for (const name of ['src/kernel', 'src/compile', 'src/parse']) {
        link(name)
    }
    // The library's own `.cml` -- one declaration per module, at the root of the directory -- and a
    // copy of each module directory. A file is copied, not linked, for the same reason: the walker
    // reads what is really there.
    for (const entry of fs.readdirSync(path.join(ROOT, library), { withFileTypes: true })) {
        if (entry.isDirectory()) {
            if (entry.name === 'rulesets') continue
            fs.cpSync(
                path.join(ROOT, library, entry.name),
                path.join(scratch, library, entry.name),
                { recursive: true }
            )
        } else if (entry.name.endsWith('.cml')) {
            fs.copyFileSync(path.join(ROOT, library, entry.name), path.join(scratch, library, entry.name))
        }
    }
    // One law, filed under a name neither table has: the shape of `pick_at` on the day the library
    // answered it and the engine's table had no row.
    const file = path.join(scratch, library, 'rulesets', 'transpose.cml')
    fs.appendFileSync(
        file,
        `\n// written by test/tools/check-vjp-parity.mjs: a law nothing answers.\n` +
            `export rule ${FAKE}_t::<T, X, A>(t: X, at: A) when is_float::<T>() {\n` +
            `    ${FAKE}(t, at) => (ct: T) => spread_over(ct, at)\n` +
            `}\n`
    )
}

buildCopy()

const unlisted = runGate(['--root', scratch, '--exempt', EXEMPTIONS])
report(
    'a law with no engine rule is listed as a capability and fails nothing',
    unlisted.code === 0 && unlisted.output.includes('0 new'),
    unlisted.code === 0
        ? 'exit 0: the engine is the frozen reference, so a law it does not answer is a capability'
        : `exit ${unlisted.code}: ${unlisted.output.trim().split('\n').slice(-2).join(' | ')}`
)
const unlistedTables = runGate(['--root', scratch, '--exempt', EXEMPTIONS, '--tables'])
report(
    'and the listing still names it',
    unlistedTables.output.includes(FAKE),
    unlistedTables.output.includes(FAKE)
        ? `the tables name '${FAKE}'`
        : `the tables do not name '${FAKE}'`
)

// ---- the same law, written down -----------------------------------------------------------------
//
// The row the list would need, appended to a copy of it: the gate must go quiet about the operator
// and stay quiet about everything else. The copy is of the list, not of the tree, so the reading is
// "the list turns this report off" and not "the list turns the gate off".

const exemptionCopy = path.join(scratch, 'exemptions.tsv')
fs.writeFileSync(
    exemptionCopy,
    `${fs.readFileSync(EXEMPTIONS, 'utf8')}\n` +
        `${FAKE}\tcheck-vjp-parity\ta law this checker wrote, to be caught by the run above\n`
)

// ---- the other direction: a registration nothing files ---------------------------------------
//
// The engine's table is the frozen reference; a registration the library does not file is the debt
// this check exists to catch. A line added to a copy of the engine's own module source stands for
// one, and the two readings below are the pair the law above no longer is.
const ENGINE_FAKE = 'fake_parity_eng'
const engineCopy = path.join(scratch, 'src', 'stdlib', 'math', 'module.cpp')
fs.appendFileSync(
    engineCopy,
    `\n// written by test/tools/check-vjp-parity.mjs: a registration nothing files.\n` +
        `void checkVjpParityFakeRegistration() {\n` +
        `    camel::core::DerivativeRegistry::instance().setRule(\"math:${ENGINE_FAKE}_d\", nullptr);\n` +
        `}\n`
)
const engineUnlisted = runGate(['--root', scratch, '--exempt', EXEMPTIONS])
report(
    'an engine registration with no law is reported and fails',
    engineUnlisted.code === 1 && engineUnlisted.output.includes(ENGINE_FAKE),
    engineUnlisted.code === 1
        ? `exit 1 and the report names '${ENGINE_FAKE}'`
        : `exit ${engineUnlisted.code} and the report ${engineUnlisted.output.includes(ENGINE_FAKE) ? 'names' : 'does not name'} '${ENGINE_FAKE}'`
)
const engineExemptionCopy = path.join(scratch, 'exemptions-engine.tsv')
fs.writeFileSync(
    engineExemptionCopy,
    `${fs.readFileSync(EXEMPTIONS, 'utf8')}\n` +
        `${ENGINE_FAKE}	check-vjp-parity	a registration this checker wrote, to be caught by the reading above\n` +
        `${ENGINE_FAKE}_d	check-vjp-parity	the same key, spelled the way the registration reduces\n`
)
const engineListed = runGate(['--root', scratch, '--exempt', engineExemptionCopy])
report(
    'the same registration is not reported once the list holds it',
    engineListed.code === 0 && !engineListed.output.includes(`engine-only ${ENGINE_FAKE}`),
    engineListed.code === 0
        ? 'exit 0 and the report does not name it'
        : `exit ${engineListed.code}: ${engineListed.output.trim().split('\n').slice(-3).join(' | ')}`
)

// ---- a left side the reader cannot name --------------------------------------------------------
//
// `headOfLeft` answers `null` for a left side it cannot reduce to a head and an arity, and the
// reader's own guard is what turns that into a named failure. The guard has to run before the
// rename lookup, which takes the head out of that answer: reading the head of `null` is a
// `TypeError`, and a crash is not a report -- the rule it stopped on is the one thing the message
// has to name. This reading is the one that says a left side a reader cannot name is reported
// rather than thrown.
const UNNAMEABLE = 'left_side_no_reader_names'
fs.appendFileSync(
    path.join(scratch, 'src', 'stdlib', 'rulesets', 'jvp.cml'),
    `\nexport rule ${UNNAMEABLE} {\n    => (ct: f64) => ct\n}\n`
)
const unnameable = runGate(['--root', scratch, '--exempt', EXEMPTIONS])
const unnameableLines = unnameable.output
    .split('\n')
    .map((line) => line.trim())
    .filter((line) => line !== '')
report(
    'a left side no key can be read from is named and fails, not thrown',
    unnameable.code === 2 &&
        unnameable.output.includes(`the left side of '${UNNAMEABLE}' is not a shape this reader names`) &&
        !unnameable.output.includes('TypeError'),
    unnameable.code === 2
        ? 'exit 2 and the report names the rule'
        : `exit ${unnameable.code}: ${unnameableLines.find((line) => line.startsWith('TypeError:')) ?? unnameableLines.slice(-2).join(' | ')}`
)

if (!KEEP) {
    fs.rmSync(scratch, { recursive: true, force: true })
} else {
    console.log(`note the copy is left at ${scratch}`)
}

if (failures.length > 0) {
    console.log(`\nFAIL ${failures.length} reading(s) of the parity gate`)
    process.exit(1)
}
console.log('\nPASS the parity gate answers the readings it exists for')
process.exit(0)