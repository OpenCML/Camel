// The graph identity of a module rename: `std::jgir` of a sample program is compared, field by
// field, with a golden document of the same graph, after the module name is replaced in every
// string of both documents, so the graph may differ from the recorded one in that name and in
// nothing else.
//
// **What this check is, and why it is not one sha256 any more.** It used to compare one `sha256` of
// the whole normalized document against a constant in this file. A digest of the whole document is
// a snapshot: every change the graph builder makes by design moved it -- an operator's resources,
// a node's source name, the order edges that order two effects on one resource, a statement's
// derived chain place, the canonical numbering of a graph's nodes -- and it was re-recorded for
// each of those, five times. The sixth move is `8ee0b4d78d`: the document went from version 1 to
// version 3 and every node gained `accesses` (`src/stdlib/std/gir/json/gir.cpp:257`, and `:251-254`
// "A document without `accesses` on the nodes is version 1"). That commit did not touch
// `test/cases/modules/rename/*`, so the constants here became stale without anything being wrong
// with the rename, and the failure could say only "the graph changed beyond the module name".
//
// The decision of 2026-11-27
// (`internal/questions/2026-11-27-should-a-module-renames-graph-identity-be-one-digest.cn.md:47`,
// `:62`) is that the identity is asserted by name, not by a digest of the tree: the new spelling is
// in the graph and the old spelling is not (the two assertions at the end), and the rest of the
// document is compared against a golden, so a red names the field that differs instead of one
// number. The ruling also asks for "the two same-name sibling samples compared field by field": it
// says `env_old.cml`/`env_new.cml` are that pair, and they are not -- `env_old.cml` is a negative
// sample (`import { get_env } from sys`: the old spelling is not a module, so it does not compile)
// and `env_new.cml` prints two booleans where the identity sample prints two values. The golden is
// the pair the tree can give: a recorded document of this graph.
//
// The golden is written by the run that records it (`--update-golden`), never by hand. It is the
// `std::jgir` document the build printed after the plan's normalizers replaced the checkout path
// and the build-internal `origin` ids, so it does not name the checkout or the build it came from.
//
// The sample programs hold literals only and `std::jgir` is a translation pass: no environment
// read, hash or machine query is executed, so the graph is the same on every machine. A sweep copy
// of this test (`poison:modules.rename_identity:…`) reads the same golden: the poison mode moves
// objects and overwrites their old place, and the graph a translation pass prints must not notice.
//
// A `verify_script_path` is a stand-alone Node program: it reads the test's JSON payload from its
// first argument and exits non-zero when an assertion fails.

import fs from 'node:fs'
import path from 'node:path'

const input = JSON.parse(fs.readFileSync(process.argv[2], 'utf8'))
const assert = (condition, message) => {
    if (!condition) throw new Error(message)
}

const CASES = {
    // test name -> the old spelling, the spelling now, the case's file name, and the golden
    // document it is compared with (beside the plan, under its `golden/`).
    env: {
        old: 'sys',
        now: 'env',
        file: 'env_identity.cml',
        golden: 'rename_identity.env.jgir.json',
    },
    process: {
        old: 'os',
        now: 'process',
        file: 'process_identity.cml',
        golden: 'rename_identity.process.jgir.json',
    },
}

// A sweep copy is named `<sweep>:<source plan>:<test name>`, so the last dot-segment is
// the test name whether this runs from its own plan (`rename.env_graph_identity`) or from a copy
// of it (`poison:modules.rename_identity:rename.env_graph_identity`).
const key = input.test_name.split('.').pop().split('_')[0]
const kase = CASES[key]
if (!kase) throw new Error(`no identity case for test ${input.test_name}`)

let document
try {
    document = JSON.parse(input.normalized.stdout)
} catch (error) {
    throw new Error(`std::jgir did not print JSON: ${error.message}`)
}

// The golden sits beside the plan that runs this check: `test/plans/feat/modules/golden/`.
const goldenPath = new URL(`../../../plans/feat/modules/golden/${kase.golden}`, import.meta.url)
if (!fs.existsSync(goldenPath)) {
    throw new Error(
        `no golden is recorded for ${input.test_name}: ${kase.golden} is missing; record it with ` +
            '`--update-golden` (a golden written by hand is not a recording)',
    )
}
const golden = JSON.parse(fs.readFileSync(goldenPath, 'utf8'))

const marker = 'MODULE'
const caseMarker = 'CASE'
const caseFile = kase.file

// The runner passes the resolved case path as `case_path` (docs/test-plans.md); it is the exact
// string `std::jgir` writes into every node's `source.file`. The file name is enough to find the
// path in a payload that lacks the key, because an absolute path that ends with this file name
// has only the checkout as its prefix. Both sides of the comparison take this reading; the plan's
// `normalize_paths` has already replaced the checkout, so a path that arrives here is a marker.
const casePath =
    typeof input.case_path === 'string' && path.isAbsolute(input.case_path) ? input.case_path : null
const casePathMarker = `${caseMarker}/${caseFile}`
const escapeRegExp = (text) => text.replace(/[.*+?^${}()|[\]\\]/g, '\\$&')
// An absolute root (POSIX or Windows) followed by this case's file name, with any character that
// can sit before it in a document string. The prefix is the checkout and is replaced; the file
// name is kept, so a node that moved to another source file still changes the comparison.
const checkoutPrefix = new RegExp(
    `(^|[^A-Za-z0-9._\\\\/-])(?:[A-Za-z]:[\\\\/]|/)[^"']*?[\\\\/]${escapeRegExp(caseFile)}`,
    'g',
)

const normalizeSourcePath = (text) => {
    const exact = casePath ? text.split(casePath).join(casePathMarker) : text
    return exact.replace(checkoutPrefix, (_match, before) => `${before}${casePathMarker}`)
}

const rewrite = (value) => {
    if (typeof value === 'string') {
        const normalized = normalizeSourcePath(value)
        // The comparison must not depend on where the checkout sits. A path that survived
        // normalization means the payload had no usable `case_path` and the fallback did not
        // recognize the source path: fail loudly instead of comparing a checkout-dependent
        // document.
        if (path.isAbsolute(normalized)) {
            throw new Error(
                `the payload has no usable case_path and ${JSON.stringify(normalized)} does not ` +
                    `end with ${caseFile}; refusing to compare a checkout-dependent document`,
            )
        }
        return normalized.replace(new RegExp(`\\b${kase.now}:`, 'g'), `${marker}:`)
    }
    if (Array.isArray(value)) return value.map(rewrite)
    if (value && typeof value === 'object') {
        // origin is an opaque per-build identifier for a source position, not part of the graph:
        // it is renumbered whenever any other source file changes, which would make this check a
        // snapshot of the whole tree instead of a check on the rename. (The plan's normalizers
        // replace it too; dropping the key here keeps the comparison structural either way.)
        return Object.fromEntries(
            Object.entries(value)
                .filter(([k]) => k !== 'origin')
                .map(([k, v]) => [k, rewrite(v)]),
        )
    }
    return value
}

const isScalar = (value) => value === null || typeof value !== 'object'

// The first place two rewritten documents differ, as a path a reader can open the golden at.
// `wanted` is the golden's side (the recorded graph), `found` is what this run printed.
const firstDifference = (wanted, found, at) => {
    if (isScalar(wanted) || isScalar(found)) {
        return wanted === found ? null : { at, wanted, found }
    }
    if (Array.isArray(wanted) !== Array.isArray(found)) return { at, wanted, found }
    if (Array.isArray(wanted)) {
        if (wanted.length !== found.length) {
            return { at: `${at}.length`, wanted: wanted.length, found: found.length }
        }
        for (let index = 0; index < wanted.length; index++) {
            const difference = firstDifference(wanted[index], found[index], `${at}[${index}]`)
            if (difference) return difference
        }
        return null
    }
    const wantedKeys = Object.keys(wanted)
    const foundKeys = Object.keys(found)
    if (wantedKeys.join('\u0000') !== foundKeys.join('\u0000')) {
        return { at: `${at} (keys)`, wanted: wantedKeys, found: foundKeys }
    }
    for (const name of wantedKeys) {
        const difference = firstDifference(wanted[name], found[name], `${at}.${name}`)
        if (difference) return difference
    }
    return null
}

const difference = firstDifference(rewrite(golden), rewrite(document), 'document')
assert(
    difference === null,
    `the graph changed beyond the module name at ${difference && difference.at}: ` +
        `${kase.golden} records ${JSON.stringify(difference && difference.wanted)}, this run printed ` +
        `${JSON.stringify(difference && difference.found)} (the golden is re-recorded with ` +
        '`--update-golden`, and the diff that changes is what a reader checks)',
)
assert(
    input.normalized.stdout.includes(`${kase.now}:`),
    `the graph has no ${kase.now}: operator, so it does not exercise the renamed module`,
)
assert(
    !input.normalized.stdout.includes(`${kase.old}:`),
    `the graph still has ${kase.old}: operator URIs`,
)