// Copyright (c) the OpenCML Organization
// SPDX-License-Identifier: MIT

import './git-env.mjs';
import fs from 'fs'
import path from 'path'
import os from 'os'
import crypto from 'crypto'
import { performance } from 'perf_hooks'
import { spawn, spawnSync } from '../../scripts/lib/child-process.mjs'
import { fileURLToPath } from 'url'
import { killProcessTree } from './kill-tree.mjs'
import { crashBacktraceAsked, crashBacktraceFromStderr, crashSignalOf, readCrashBacktrace, withCoresEnabled } from './crash-backtrace.mjs'
import { excludedFromWholeTree, planKindOf } from './plan-kinds.mjs'
import { Slots } from './slots.mjs'
import { CorePool, narrowMaskReason, parseCpuList, pinnableCores, pinnedLaunch, readAllowedCores, readOnlineCores } from './core-mask.mjs'
import { parseTomlFile } from './toml-lite.mjs'
// The table of which kind of entry reads which field, read from the checker that audits this file
// rather than copied here: one table, one place to correct.
import { ALWAYS_EVALUATED as KIND_ALWAYS, GATED as KIND_GATED } from './check-plan-fields.mjs'
import { compareGirDotIsomorphic } from './gir-dot.mjs'
import { applyNormalizers } from './normalizers.mjs'
import {
    CUDA_HIDDEN,
    CUDA_VISIBLE_DEVICES,
    declaredVisibility,
    hidesCudaDevices,
    pythonEntryPoints
} from './cuda-visibility.mjs'
import { CUDA_DEVICE_ORDER, PCI_BUS_ID, chooseFreeDevice, freeMemoryLimitMib, remainingMiB } from './free-device.mjs'
import { acquireGpuCaseLock } from './gpu-case-lock.mjs'
import { RUN_DIRS_KEPT, SCRATCH_DIR, caseTextFiles, formatRetention, pruneRunnerOutput, runnerOutputPath } from './runner-output.mjs'
import { judgeTree, markChildrenNested, readTreeState, readTreeStateAsync, startTreeWatch, treeGuardRole } from './tree-guard.mjs'
import { judgeInstallCache, readInstallCache } from './install-cache-guard.mjs'
import { argProblems } from './cli-arg-domains.mjs'
import {
    GC_MODES,
    GC_REASONS,
    INFORMATION_SUBCOMMANDS,
    classifyGcTest,
    formatGcAttribution,
    gcModeBuildRefusal,
    gcModeRefusal,
    gcModeSummaryLine,
    parseGcCountsReports,
    rewriteGcArgs,
} from './gc-mode.mjs'
import { tierAccountingLine, tierAccountingProblems } from './tier-accounting.mjs'
import { cardsByCase, cardTableOn, knownByCardOf, standingCards } from '../../scripts/lib/promotion-cards.mjs'
import { buildReadRecord, measuredAtOf, writeReadRecord } from '../../scripts/lib/read-record.mjs'
import { defaultBackend } from '../../scripts/lib/plan-scope.mjs'
import { cardsTable, environmentWindowsAt, newestPromotionTable, parseRedTable, planIdsOf, slowRedTable, verdictOf } from '../../scripts/lib/known-reds.mjs'
import { formatIsoTime, provenanceLine, staleAllowedMark, treeRestoredMark } from './provenance.mjs'
import { normalizeReading, READING_NORMAL_VERSION } from './reading-normal.mjs'
import { describeRefusals, formatRefusalSpec, matchesRefusal, parseRefusalSpec, refusals } from './reading-refusal.mjs'
import { judgeTranscript, openTranscript, transcriptRefusal } from './transcript.mjs'
import { loadClassOf, readLoadInputs } from './load-comparable.mjs'

const __filename = fileURLToPath(import.meta.url)
const TOOLS_ROOT = path.dirname(__filename)
const TEST_ROOT = path.dirname(TOOLS_ROOT)
const PLANS_ROOT = path.join(TEST_ROOT, 'plans')
const VARS_PATH = path.join(TEST_ROOT, 'vars.toml')
// The wrapper a test runs under where the kernel reports CPU time: it reaps exactly that test's
// process tree and reports the CPU time the kernel charged it on file descriptor 3 (its header
// has the why; the rule it implements is quoted where the reading is judged, in runOneTest).
const CHILD_CPU_TOOL = path.join(TOOLS_ROOT, 'child-cpu.mjs')
// The program that makes the reading the wrapper forwards: a job object's accounting on Windows, the
// delta of `getrusage(RUSAGE_CHILDREN)` on Linux and macOS (test/tools/child-cpu/main.cpp). It is
// built with the rest of the tree and collected into the install's `bin`, like the other tools the
// tests start.
const CHILD_CPU_READER = path.join(
    process.env.CAMEL_HOME || path.join(path.dirname(TEST_ROOT), 'out', 'latest'),
    'bin',
    process.platform === 'win32' ? 'camel-child-cpu.exe' : 'camel-child-cpu'
)
// Which run owns the `[TREE]` verdict, read once at load so that marking the children below cannot
// be mistaken for this run's own role (test/tools/tree-guard.mjs#treeGuardRole): the outermost run
// judges, and a run started inside it defers.
const TREE_ROLE = treeGuardRole(process.env)
// Whether this host can report the CPU time of a process tree at all, asked of the one program that
// makes the reading (`--self-check`, one JSON line: `readable`, `reason`, `accounting`). Where it
// says yes the wrapper runs for every test and the margin rule is judged on CPU time; where it says
// no -- no such program, or a mechanism the host refuses -- the wrapper cannot report a figure
// either, so it is not started for the tests that do not ask for one and the margin rule is skipped
// with the program's own reason, never read off the wall clock, which on a shared host measures the
// host's load as much as the test's work. The run says so, once, and again with its count at the
// end. What no platform loses is the timeout itself: runProcess kills a child at its `timeout_ms`
// whatever this rule can read.
const CHILD_CPU_PROBE = probeChildCpu()
const CAN_READ_CHILD_CPU = CHILD_CPU_PROBE.readable
const CHILD_CPU_ABSENT_REASON = CHILD_CPU_PROBE.reason

/**
 * Asks `camel-child-cpu --self-check` whether a child tree's CPU time can be read here. A missing
 * program, one that cannot run, and one that answers `readable: false` are the same answer with
 * different words: the words are the program's `reason`, which the run repeats rather than writing
 * a sentence of its own about a mechanism it did not ask.
 */
function probeChildCpu() {
    let answer
    try {
        answer = spawnSync(CHILD_CPU_READER, ['--self-check'], { encoding: 'utf8', timeout: 60_000 })
    } catch (error) {
        return { readable: false, reason: `cannot run ${CHILD_CPU_READER}: ${error.message}` }
    }
    if (answer.error) {
        return { readable: false, reason: `cannot run ${CHILD_CPU_READER}: ${answer.error.message}` }
    }
    const line = String(answer.stdout || '')
        .split('\n')
        .map((entry) => entry.trim())
        .filter(Boolean)
        .pop()
    if (!line) {
        return {
            readable: false,
            reason: `${CHILD_CPU_READER} --self-check printed nothing (exit ${answer.status}): ${(
                answer.stderr || ''
            ).trim()}`,
        }
    }
    try {
        const parsed = JSON.parse(line)
        if (parsed.readable === true) return { readable: true, reason: null }
        return { readable: false, reason: parsed.reason || `${line}` }
    } catch (error) {
        return { readable: false, reason: `${line} is not JSON (${error.message})` }
    }
}
// Where a run's record goes. `test/results` unless CAMEL_TEST_RESULTS_ROOT names another tree: a
// check that has to assert what the retention kept drives two real runs into a scratch tree
// (test/cases/repo/tools/retention/retention.mjs), and the tree it prunes is the one it writes.
const RESULTS_ROOT = process.env.CAMEL_TEST_RESULTS_ROOT
    ? path.resolve(process.env.CAMEL_TEST_RESULTS_ROOT)
    : path.join(TEST_ROOT, 'results')
const LOG_ROOT = path.join(RESULTS_ROOT, 'log')
const REPO_ROOT = path.dirname(TEST_ROOT)
const IS_WINDOWS = process.platform === 'win32'

// A plan of one of our trees on the build host runs only inside a slot (`camel-remote` takes it). The
// guard decides for itself whether it has anything to say -- it judges only trees under
// `~/camel-work`, so a developer machine and another user's work are left alone -- and this call is
// the whole of the runner's part: a refusal is the guard's own sentence, with its exit 3.
if (!IS_WINDOWS) {
    const guard = spawnSync('bash', [path.join(REPO_ROOT, 'scripts', 'host-slots-guard.sh'), 'test', '--quiet'], {
        encoding: 'utf8',
    })
    if (guard.status === 3) {
        process.stderr.write(guard.stderr || '')
        process.exit(3)
    }
}

// How many cases run at once is `--jobs`, and nothing queues this run in front of another: the host token
// pool -- one lease for a whole run, its width handed out a case at a time -- is gone. What bounds how many
// runs are on the host is a file lock `camel-remote` takes for its length (`internal/tools/host-slots.sh`),
// so a runner given a slot has that whole share and one that was not is answered by the guard, not a pool.

// Kept at null: the cases and the summary ask whether a run is under a lease, and the answer is now always
// no. The numbers it used to carry (width granted, wait, peak) are the slot's reading now.
let leaseOfRun = null

// The build a run addresses. A Release build lands in out/latest; a Debug build has its own tree
// at out/debug (scripts/collect-out.js), so `--build debug` cannot silently read a Release binary
// and the two configurations can be tested without rebuilding one over the other.
const BUILDS = {
    release: { dir: 'latest', label: 'Release' },
    debug: { dir: 'debug', label: 'Debug' },
    // A Profile build lands in out/profile (scripts/collect-out.js). Only the cases that declare
    // build = ["profile"] -- those that print instrumented output -- are worth running on it.
    profile: { dir: 'profile', label: 'Profile' },
}

/**
 * The fields a plan file may contain. A key that is not here is an error, not a comment: a test
 * that wrote `expect_stdout_exact` under a misspelled name used to pass while asserting nothing.
 * `desc` is human-readable documentation, and `perf_budget_platform` is the provenance of a
 * benchmark budget; both are accepted, and neither turns into an assertion.
 */
const PLAN_FIELDS = new Set([
    'id', 'desc', 'order', 'tier', 'parallel', 'tags', 'defaults', 'tests', 'sweeps',
    // The builds a file's entries are worth running on (`build = ["release"]`). The same word on an
    // entry, or in `[defaults]`, overrides it for that entry (`buildAnswer`).
    'build',
])
const TEST_FIELDS = new Set([
    'name', 'desc', 'kind', 'case', 'args', 'envs', 'tool', 'timeout_ms', 'verify_timeout_ms',
    'skip_unless', 'skip_unless_timeout_ms', 'require_artifacts', 'parallel', 'tier', 'sweep', 'cuda_devices',
    'cuda_free_device',
    'cores',
    // The threads a `camel` entry's process may keep busy. Absent means the share the run's width
    // gives it (the runner writes `-t`); `"machine"` means the entry is asking about the default
    // itself and runs with no `-t`, so its program reads the machine's count.
    'threads',
    'known_fail', 'known_fail_owner', 'known_fail_reason', 'known_fail_note', 'known_fail_msg',
    'known_fail_ends_when',
    'failure_note',
    'silenced_warnings',
    'backends', 'backends_agree', 'compare_to', 'compare_fields',
    'golden', 'snapshot_stream', 'snapshot_compare', 'normalizers',
    'expect_exit', 'expect_signal', 'expect_stdout_contains', 'expect_stdout_exact', 'expect_stdout',
    'expect_stdout_matches',
    'expect_stdout_starts_with', 'expect_stdout_not_contains', 'expect_stderr_contains',
    'expect_output_contains', 'expect_output_not_contains',
    'expect_diagnostic_name', 'expect_diagnostic_code',
    'expect_diagnostic_line', 'expect_diagnostic_column', 'expect_diagnostic_file', 'expect_no_diagnostics',
    // A name to find anywhere in the cause chain under a diagnostic (not the top-level diagnostic
    // itself; `expect_diagnostic_name` stays the top-level pin).
    'expect_cause_name',
    'expect_refusal',
    'perf_budget_mean_ms', 'perf_budget_tolerance_pct', 'perf_budget_platform',
    'verify_script', 'verify_script_path', 'verify_js',
    // Which builds this entry is worth running on (see `buildAnswer`); a plan-level `build` is the
    // same declaration for every entry of the file that does not write its own.
    'build',
])
const SWEEP_FIELDS = new Set([
    'name', 'plans', 'exclude', 'envs', 'args', 'skip_env_prefix', 'skip_args_prefix', 'timeout_scale',
    'sample', 'risk_tags', 'risk_sample', 'sample_tier',
])

/** A plan file that contradicts the schema; it fails the plan, not the run. */
class PlanSchemaError extends Error {
    constructor(message) {
        super(message)
        this.name = 'PlanSchemaError'
    }
}

function planLabel(planPath) {
    const relative = path.relative(REPO_ROOT, planPath)
    if (relative && !relative.startsWith('..') && !path.isAbsolute(relative)) {
        return relative.split(path.sep).join('/')
    }
    return planPath
}

/** Levenshtein distance, for "did you mean": a one-letter typo must name the field it meant. */
export function editDistance(lhs, rhs) {
    let previous = Array.from({ length: rhs.length + 1 }, (_, index) => index)
    for (let i = 1; i <= lhs.length; i++) {
        const current = [i]
        for (let j = 1; j <= rhs.length; j++) {
            const substitute = previous[j - 1] + (lhs[i - 1] === rhs[j - 1] ? 0 : 1)
            current[j] = Math.min(previous[j] + 1, current[j - 1] + 1, substitute)
        }
        previous = current
    }
    return previous[rhs.length]
}

function closestField(key, allowed) {
    let best = null
    let bestDistance = 3
    for (const field of allowed) {
        const distance = editDistance(key, field)
        if (distance < bestDistance) {
            best = field
            bestDistance = distance
        }
    }
    return best
}

/**
 * The few names a mistyped one is most likely to have meant, nearest first.
 *
 * A wrong `--entry` or target name is a typo of a name that exists, so the useful answer is the few
 * names a hand could have produced, not the three least-bad names in a tree of four thousand. The
 * bound is a third of the word's length with a floor of two edits: `parra` is two edits from `para`
 * and is kept, while a name that is nothing like any entry suggests nothing -- and a suggestion that
 * is nothing like what was meant is worse than none, because it invites a second wrong name.
 *
 * Both spellings of a name are compared, because both are names a caller may type: `plan/name` and
 * the bare `name` for an entry, and a path and its own last segment for a target.
 */
export function closestNames(word, candidates, limit = 3) {
    const best = new Map()
    const bound = Math.max(2, Math.ceil(String(word).length / 3))
    for (const candidate of candidates) {
        if (!candidate) continue
        const spelling = String(candidate)
        const bare = spelling.slice(spelling.lastIndexOf('/') + 1)
        const distance = Math.min(editDistance(String(word), spelling), editDistance(String(word), bare))
        if (distance > bound) continue
        const earlier = best.get(spelling)
        if (!earlier || distance < earlier.distance) best.set(spelling, { name: spelling, distance })
    }
    return [...best.values()]
        .sort((lhs, rhs) => lhs.distance - rhs.distance || lhs.name.localeCompare(rhs.name))
        .slice(0, limit)
}

/** ` Did you mean 'a', 'b'?` -- the half of a refusal that names what exists, or nothing. */
export function suggestNames(word, candidates, limit = 3) {
    // A candidate spelled exactly like the word is the word itself -- the directory that holds no
    // plan is in the candidate list as a directory, and suggesting it back would be no suggestion.
    const rows = closestNames(word, candidates, limit).filter((row) => row.name !== String(word))
    if (rows.length === 0) return ''
    return ` Did you mean ${rows.map((row) => `'${row.name}'`).join(', ')}?`
}

/**
 * The names a plan target could have been: every plan file the tree holds, by the path a caller
 * would type and by the plan's own id, plus the directories that hold plans. A caller writes
 * `test/plans/feat/opt/e9.plan.toml` (or the plan's own id, or the directory that holds it), and a
 * suggestion that is none of those is not a suggestion.
 */
export function planTargetNames() {
    const names = []
    for (const planPath of walkPlans(PLANS_ROOT)) {
        names.push(relPath(planPath))
        names.push(relPath(planPath).replace(/\.plan\.toml$/, ''))
        names.push(path.basename(planPath, '.plan.toml'))
    }
    const walkDirectories = (directory) => {
        for (const name of fs.readdirSync(directory)) {
            const entry = path.join(directory, name)
            if (!fs.statSync(entry).isDirectory()) continue
            if (entry.includes(`${path.sep}golden`) || entry.includes(`${path.sep}goldens`)) continue
            names.push(relPath(entry))
            names.push(name)
            walkDirectories(entry)
        }
    }
    walkDirectories(PLANS_ROOT)
    return names
}

function checkFields(planPath, entry, allowed, where) {
    for (const key of Object.keys(entry)) {
        if (allowed.has(key)) continue
        const suggestion = closestField(key, allowed)
        const hint = suggestion ? `; did you mean '${suggestion}'?` : ''
        throw new PlanSchemaError(`${planLabel(planPath)}: ${where}: unknown key '${key}'${hint}`)
    }
}

function checkFieldType(planPath, entry, field, where, type) {
    const value = entry[field]
    if (value === undefined) return
    const ok = type === 'string'
        ? typeof value === 'string'
        : type === 'number'
            ? typeof value === 'number' && Number.isFinite(value)
            : type === 'boolean'
                ? typeof value === 'boolean'
                : type === 'strings'
                    ? Array.isArray(value) && value.every((one) => typeof one === 'string')
                    : false
    if (ok) return
    const shown = type === 'number' || type === 'boolean' ? String(value) : JSON.stringify(value)
    throw new PlanSchemaError(`${planLabel(planPath)}: ${where}: ${field} must be a ${type}, got ${shown}`)
}

// The fields the runner walks one item at a time. A string written where a list belongs is not a
// shorter list: `for (const needle of "will not run")` visits eleven single characters, and one-letter
// needles are satisfied by output that says something else entirely. Measured on
// `feat/trans/hand_on.plan.toml#after_nop_never_run`, whose `expect_stderr_contains = "will not run"`
// passed for `"… will  not run"` (two spaces: the sentence is gone) and for
// `"unknown pipeline option: --gir"` (another sentence that happens to hold all eleven letters). A
// green like that is worse than no reading, because a green is counted and nobody re-reads it, so the
// shape is refused where the plan is read: the run then reports a plan it cannot read, which is a
// state a reader can tell from a red and from a green.
const LIST_FIELDS = [
    'args', 'envs', 'normalizers', 'compare_fields', 'backends_agree',
    'expect_output_contains', 'expect_output_not_contains',
    'expect_stdout_contains', 'expect_stdout_not_contains', 'expect_stderr_contains',
]
const SWEEP_LIST_FIELDS = ['plans', 'exclude', 'envs', 'args', 'risk_tags']

function checkListFields(planPath, entry, where, fields) {
    for (const field of fields) {
        const value = entry[field]
        if (value === undefined) continue
        if (Array.isArray(value) && value.every((one) => typeof one === 'string')) continue
        const letters = typeof value === 'string' ? [...value] : null
        throw new PlanSchemaError(
            `${planLabel(planPath)}: ${where}: ${field} must be a list of strings, got ${JSON.stringify(value)}` +
                (letters === null
                    ? ''
                    : `: a string is read one character at a time, so this asserts ${letters.length} single ` +
                      `characters (${letters.map((one) => JSON.stringify(one)).join(' ')}) instead of the ` +
                      `sentence it wrote`),
        )
    }
}

/**
 * `build = ["release"]` -- the builds an entry (or a whole plan file) is worth running on.
 *
 * The list is read against the build this run measures, and an entry whose list does not hold it is
 * skipped with the reason (`buildAnswer`), never started and never reported red: an assertion that
 * compares a whole stream reads a difference in the build as a difference in the program. A name
 * outside `BUILDS` is refused here rather than silently matching nothing, for the reason the plan
 * schema refuses a misspelled key at all: a declaration that answers no build would skip nothing and
 * hide that it did nothing.
 */
function checkBuildField(planPath, entry, where) {
    const value = entry.build
    if (value === undefined) return
    if (!Array.isArray(value) || value.length === 0) {
        throw new PlanSchemaError(
            `${planLabel(planPath)}: ${where}: build must be a non-empty list of ${Object.keys(BUILDS).join(', ')}, ` +
                `got ${JSON.stringify(value)}`,
        )
    }
    for (const one of value) {
        if (typeof one === 'string' && Object.hasOwn(BUILDS, one)) continue
        throw new PlanSchemaError(
            `${planLabel(planPath)}: ${where}: build holds ${JSON.stringify(one)}, which is not a build this runner knows ` +
                `(${Object.keys(BUILDS).join(', ')})`,
        )
    }
}

// `expect_diagnostic_file` names the file a diagnostic was reported *in*, and it is one path, not a
// list. A diagnostic has exactly one file, and a list holding several would let any of them satisfy
// the pin -- which is the hole the field exists to close: a pin on a name, a line and a column alone
// says "this sentence appears somewhere in this program", and a sentence of another file satisfies
// it whenever the two files happen to agree on the line number (`operator_overloads.conflict_import`
// pinned line 4 while the conflict was reported in `plus_c.cml` and the entry's own file carried a
// different diagnostic at 4:1). So the shape is a string and nothing else, refused here, where the
// plan, the entry and the key are named, in the same posture as `checkListFields`: an array, a
// number, a boolean or an empty string is a plan the runner cannot read, not a plan that asserts
// something smaller.
function checkDiagnosticFileField(planPath, entry, where) {
    const value = entry.expect_diagnostic_file
    if (typeof value === 'string' && value.trim().length > 0) return
    const shown = Array.isArray(value)
        ? `${JSON.stringify(value)}: a list would let any of several files satisfy the pin, and the ` +
          `field exists because one file is the claim`
        : typeof value === 'string'
            ? `${JSON.stringify(value)}: an empty string names no file`
            : JSON.stringify(value)
    throw new PlanSchemaError(
        `${planLabel(planPath)}: ${where}: expect_diagnostic_file must be a string naming one file, got ${shown}`,
    )
}

// The three things the rule asked a `known_fail` entry to carry: the
// mark, who is responsible for making the case green, and why it cannot pass today. The mark alone
// says "we accept this red"; it says nothing about who ends it or where the case is stuck, and until
// this check existed the other two lived in the prose of a note that a review had to remember to
// read. A ruling kept by memory is kept until the next writer, so the owner and the reason are
// fields, and a plan that leaves either one out fails when the plan is loaded -- with the plan, the
// case and the missing one named. There is deliberately no default for either: a default turns the
// gate into decoration.
//
// A field that only the gate reads is not read at all in practice, so `known_fail_owner` is also
// printed on the `[XFAIL]` line of every run (`printResult`). That is the difference between a
// promise in a file and a promise in front of the person reading the gate.
const OWNER_PLACEHOLDERS = new Set([
    '-', '--', '?', 'n/a', 'na', 'nil', 'none', 'null', 'nobody', 'anyone', 'somebody',
    'tbd', 'todo', 'unknown', 'unassigned', '待定', '待修', '暂无', '未知', '无人',
])
// A reason that is one of these says the case is red without saying what stands in the way; the
// next reader cannot act on it and cannot tell it from a stale one.
const REASON_PLACEHOLDERS = new Set([
    '-', '--', '?', 'n/a', 'na', 'nil', 'none', 'null',
    'tbd', 'todo', 'fixme', 'known issue', 'not supported yet', 'see above',
    '待定', '待修', '待补', '待查', '暂无', '暂不支持', '未实现',
])
// What "stuck" looks like on paper, in the three shapes this tree already writes it in: the
// refusal or the law quoted from the compiler (`` `skip=rule uri=tensor:sum reason=unbound` ``),
// the file and optionally the symbol in it (`test/tools/run-tests.mjs#loadPlanTests`), or the page
// that decides the question. A reason that names none of them is a mood, not a wall.
const WALL_SPELLINGS = [
    /`[^`]+`/,
    /[A-Za-z0-9_./-]+\.(?:cml|cpp|cc|h|hpp|py|mjs|js|toml|md)(?:#[A-Za-z0-9_:]+)?/,
    /[A-Za-z0-9_./-]+#[A-Za-z0-9_:]+/,
]

function knownFailIsMarked(mark) {
    return mark === true || (Array.isArray(mark) && mark.length > 0)
}

/**
 * The two shapes `known_fail_ends_when` may hold, read into one comparable thing. `null` means the
 * value is not one of them -- which the loader refuses and the checker reports, so nothing past the
 * load has to guess what a third shape would mean.
 *
 * `prints` is the line this entry prints when the wall moves, and it is found in the entry's own
 * output. `passes` names another case: when that case passes in the same run, this mark has ended.
 * Both are readings of a run, which is the whole point of the rule -- the field used to hold a
 * sentence, and a sentence is not something a run can disagree with.
 */
function knownFailEndCondition(value) {
    if (!value || typeof value !== 'object' || Array.isArray(value)) return null
    const keys = Object.keys(value)
    if (keys.length !== 1 || (keys[0] !== 'prints' && keys[0] !== 'passes')) return null
    const text = value[keys[0]]
    if (typeof text !== 'string' || text.trim().length === 0) return null
    return { kind: keys[0], text: text.trim() }
}

/** How a condition reads on a line: the `[KNOWN]` roster and the strict-xfail message share it. */
function describeEndCondition(condition) {
    if (!condition) return null
    return condition.kind === 'prints'
        ? `prints "${condition.text}"`
        : `passes "${condition.text}"`
}

/**
 * What a `prints` condition is read against: the bytes the case's own process wrote, normalized the
 * way the case's own assertions read them, and nothing the runner wrote *about* the case.
 *
 * It was read from `failures + stdout + stderr`, which made every condition that
 * also appears in an `expect_output_contains` true by construction: a failure line quotes the line
 * it did not find (`output does not contain 'stated mean value=2.5 dL/dx=[0.25, 0.25, 0.25, 0.25]'`),
 * so the condition was satisfied by the sentence saying it was not, and three legitimate marks read
 * as `known failure has ended` in the merge rehearsal (`modules.onnx/ort_loop_values_dynamic` and the
 * two `stated_mean_axis_*` gradients). A condition that can be matched by the sentence explaining
 * that it is unmet is not a condition, it is decoration -- the same family as an assertion that stays
 * green when nothing can match it.
 *
 * The other shape, `passes`, is a reading of another case's verdict and is taken from `completed`
 * (`settlePassesConditions`), a field of its own. No condition states a thing about the text of a
 * verdict, so nothing here needs one; `verdictText` below is where the runner's own failure lines
 * live, and it is never the haystack for a condition.
 */
function observedOutput(result) {
    // The normalized text, and not the raw streams: the condition usually mirrors an
    // `expect_output_contains`, which is read against `normalized.output`, so both have to compare
    // with one run through the same normalizers (CRLF, ANSI) or a normalizer would move one and not
    // the other.
    return `${result.normalized.stdout}\n${result.normalized.stderr}`
}

/**
 * Whether a `prints` condition has arrived: the line the mark says this entry prints when the wall
 * moves is in `output` -- the case's own output, from `observedOutput`, which is the only thing a
 * condition may be read against.
 */
function endConditionHasArrived(test, output) {
    const condition = test.__knownFailEndsWhen
    if (!condition || condition.kind !== 'prints') return false
    return output.includes(condition.text)
}

/**
 * Writes a case's final verdict onto the row `test_timings[]` already holds for it.
 *
 * A row is written when the case settles, with the verdict it reached then (`slotTiming`, in
 * `runOneTest`'s `finally`). Two verdicts are decided after that, and both are re-filings of the same
 * case rather than second attempts at it: `fail -> notrun` when the case's own output names a library
 * the preflight read as not compiling (`printResult`), and `xfail -> fail` when a mark's ending has arrived
 * (`settlePassesConditions`). Leaving the row on the old verdict made one line and one roster say
 * two different things about one case -- a run of 4,136 cases read `fail: 88` with 89 rows saying
 * `fail`, and the missing one was `not run: 1` -- while `total` still added up, which is how a
 * two-record defect stays invisible to an arithmetic check.
 */
function refileTimingRow(entry, status) {
    if (!entry || !entry.timing) return
    entry.timing.status = status
    entry.timing.red = isRedStatus(status)
    // A row that is not red has no reason and no failure to give: what the case carried belongs to the
    // library, which the run counts as its own red (`summary.libraryReds`, and the exit code) and
    // names on the line under the case.
    if (!entry.timing.red) {
        entry.timing.red_reason = null
        entry.timing.first_failure = null
    }
}

/**
 * The `passes` shape, taken once every case has settled: it is a reading of another case's verdict,
 * and the case a mark waits on may be the last one to finish, so it cannot be taken where the mark
 * fires. A mark whose ending has arrived moves out of the excused reds and into the failing ones --
 * strict xfail -- and the block printed here is what re-reads the `[XFAIL]` line it printed above.
 */
function settlePassesConditions(entries, completed, summary) {
    const ended = []
    for (const entry of entries) {
        const condition = entry.test.__knownFailEndsWhen
        if (!entry.test.__knownFail || !condition || condition.kind !== 'passes') continue
        if (!entry.outcome || entry.outcome.status !== 'xfail') continue
        const other = completed.get(condition.text)
        if (!other || other.status !== 'pass') continue
        const line =
            `known failure has ended: this entry waits on \`${condition.text}\`, which passed` +
            ' -- delete the mark'
        entry.outcome.status = 'fail'
        if (entry.outcome.result) entry.outcome.result.status = 'fail'
        entry.outcome.failures = [...(entry.outcome.failures || []), line]
        // The row was written as `xfail` when the case settled; this run counts it as a red, so the
        // row says `fail` too (`refileTimingRow`).
        refileTimingRow(entry, 'fail')
        summary.xfail--
        summary.fail++
        summary.knownRows = summary.knownRows.filter((row) => row.name !== listedName(entry.plan, entry.test))
        ended.push(`${COLORS.cyan}[KNOWN]${COLORS.reset} ${line}`)
    }
    for (const line of ended) console.log(line)
    return ended
}

/**
 * A marked case must say who owns it and where it is stuck. The mark, the owner and the reason may
 * all be inherited from `[defaults]`: a plan whose default marks one back end and names the owner
 * does not have to repeat itself on each entry that changes only which back end fails.
 */
function checkKnownFailMark(planPath, entry, inherited, where) {
    const mark = entry.known_fail !== undefined ? entry.known_fail : inherited && inherited.known_fail
    if (!knownFailIsMarked(mark)) return
    const owner = entry.known_fail_owner !== undefined ? entry.known_fail_owner : inherited && inherited.known_fail_owner
    const reason = entry.known_fail_reason !== undefined ? entry.known_fail_reason : inherited && inherited.known_fail_reason
    if (typeof owner !== 'string' || owner.trim().length === 0) {
        throw new PlanSchemaError(
            `${planLabel(planPath)}: ${where}: known_fail needs known_fail_owner: the mark says this ` +
                `case is red, and only an owner says who ends that -- name the lane or the person`,
        )
    }
    if (OWNER_PLACEHOLDERS.has(owner.trim().toLowerCase())) {
        throw new PlanSchemaError(
            `${planLabel(planPath)}: ${where}: known_fail_owner is ${JSON.stringify(owner)}, which names ` +
                `nobody: name the lane or the person who makes this case green`,
        )
    }
    if (typeof reason !== 'string' || reason.trim().length === 0) {
        throw new PlanSchemaError(
            `${planLabel(planPath)}: ${where}: known_fail needs known_fail_reason: one sentence saying ` +
                `where the case is stuck -- the refusal in backticks, the file#Symbol that refuses, or ` +
                `the page that decides it`,
        )
    }
    const stated = reason.trim()
    if (REASON_PLACEHOLDERS.has(stated.toLowerCase()) || /^(tbd|todo|fixme|待修|待定|待补|暂不支持)\b/i.test(stated)) {
        throw new PlanSchemaError(
            `${planLabel(planPath)}: ${where}: known_fail_reason is ${JSON.stringify(reason)}, which says ` +
                `nothing about the wall: name what refuses, not that the case is red`,
        )
    }
    if (!WALL_SPELLINGS.some((pattern) => pattern.test(stated))) {
        throw new PlanSchemaError(
            `${planLabel(planPath)}: ${where}: known_fail_reason names no wall: quote the refusal in ` +
                `backticks, name the file#Symbol that refuses, or name the page that decides it`,
        )
    }
    // The sentence the case is expected to print today, quoted from a run. Without it there is
    // nothing to compare a failure against, so `executePlans` takes every failure as the expected
    // one: a different defect can wear the mark's name and no reader can tell (a page
    // measured two entries printing `exported`, exiting 0 and writing nothing while their marks
    // reported a known failure). It is read off the entry itself -- `executePlans` compares against
    // `test.known_fail_msg` and never against a `[defaults]` value -- so a plan cannot supply it
    // once for the whole file.
    //
    // The mark may instead state the reading that ends it, and the rule chose
    // that shape for a case whose target is a number and whose wall is being built: a sentence
    // quoted from a refused run follows the implementation, so a pin on it has to be re-typed every
    // time the wall moves -- which records the wall's progress as the case's debt and reads, in the
    // plan, as "this case fails for this reason" long after that reason moved.
    //
    // What that field may hold is now exactly two things, because a promise nobody evaluates is a
    // mark nobody re-reads:
    //
    //   known_fail_ends_when = { prints = "the line this entry prints when the wall moves" }
    //   known_fail_ends_when = { passes = "another case, whose passing means this one is over" }
    //
    // `prints` is read off the entry's own output on every run; `passes` off another case's verdict
    // in the same run. Either way the run *evaluates* it: a mark whose ending has arrived fails the
    // run and says to delete the mark (strict xfail). Prose -- a sentence with no key -- is refused
    // here and by test/tools/check-plan-fields.mjs, because it cannot be evaluated.
    const expected = entry.known_fail_msg
    const ends = knownFailEndCondition(entry.known_fail_ends_when)
    if (entry.known_fail_ends_when !== undefined && ends === null) {
        throw new PlanSchemaError(
            `${planLabel(planPath)}: ${where}: known_fail_ends_when must be exactly one of ` +
                `{ prints = "..." } or { passes = "..." }: the condition has to be something a run ` +
                `can evaluate -- the line this entry prints when the wall moves, or a case whose ` +
                `passing means this one is over -- because a sentence nothing reads is a mark ` +
                `nobody re-reads`,
        )
    }
    if (typeof expected !== 'string' || expected.trim().length === 0) {
        if (ends === null) {
            throw new PlanSchemaError(
                `${planLabel(planPath)}: ${where}: known_fail needs known_fail_msg or known_fail_ends_when: ` +
                    `quote either the sentence this case prints today, or the reading that ends the mark -- a ` +
                    `mark that names neither takes any failure as the expected one, so another defect wears this ` +
                    `mark's name and nothing ever re-reads it`,
            )
        }
    }
}

/**
 * Refuse a plan the runner does not fully understand before any of its tests run. Every key of
 * the plan, of `[defaults]`, of a `[[tests]]` entry and of a `[[sweeps]]` entry is checked, so a
 * misspelled assertion cannot silently assert nothing. There is deliberately no way to turn
 * this off from a plan file (or from the environment): a plan that the runner only partly
 * understands is not evidence.
 */
/**
 * The fields a plan may write, per kind: a field that some kind reads and this entry's kind does not
 * is refused where the plan is read. The gate is `KIND_GATED` -- the same table
 * `check-plan-fields.mjs` audits the runner against -- so a plan that writes an assertion in the
 * wrong block is red before anything runs, with the file and the entry named.
 */
function checkKindFields(planPath, test, doc, where) {
    // The kind an entry runs as is its own, else the `[defaults]` table, else `behavior` -- the order
    // `loadPlanEntries` merges in, so an entry that inherits `kind` is judged as that kind.
    const declared = typeof test.kind === 'string' && test.kind.length > 0 ? test.kind : doc.defaults && doc.defaults.kind
    const kind = typeof declared === 'string' && declared.length > 0 ? declared : 'behavior'
    const gatedForKind = new Set(KIND_GATED[kind] || [])
    // Only the kind-gated fields are in question here: a field every kind reads belongs to the schema.
    const gatedAnywhere = new Set(Object.values(KIND_GATED).flat())
    const misplaced = []
    for (const field of Object.keys(test)) {
        if (field === 'kind' || !gatedAnywhere.has(field) || gatedForKind.has(field)) {
            continue
        }
        const owners = Object.keys(KIND_GATED).filter((other) => KIND_GATED[other].includes(field))
        misplaced.push(`${field} (read by kind ${owners.map((owner) => `'${owner}'`).join(' or ')})`)
    }
    if (misplaced.length === 0) {
        return
    }
    const reads = [...gatedForKind]
    throw new PlanSchemaError(
        `${planLabel(planPath)}: ${where}: kind '${kind}' does not read ${misplaced.join(', ')}; ` +
            `that kind reads [${reads.join(', ')}] and every kind reads [${KIND_ALWAYS.join(', ')}]`,
    )
}

function validatePlanSchema(doc, planPath) {
    checkFields(planPath, doc, PLAN_FIELDS, 'plan')
    // The plan's own `tags` are read by a sweep (`sourceDoc.tags`), so they are a list for the same
    // reason the assertion lists below are.
    checkListFields(planPath, doc, 'plan', ['tags'])
    if (doc.defaults !== undefined) {
        if (doc.defaults === null || typeof doc.defaults !== 'object' || Array.isArray(doc.defaults)) {
            throw new PlanSchemaError(`${planLabel(planPath)}: [defaults] must be a table`)
        }
        checkFields(planPath, doc.defaults, TEST_FIELDS, '[defaults]')
        checkBuildField(planPath, doc.defaults, '[defaults]')
    }
    // The plan's own declaration, read before the entries: an entry that writes its own list
    // overrides it, and one that writes none runs where the file says it does.
    checkBuildField(planPath, doc, 'plan')
    for (const [index, test] of (doc.tests || []).entries()) {
        if (test === null || typeof test !== 'object' || Array.isArray(test)) {
            throw new PlanSchemaError(`${planLabel(planPath)}: test #${index + 1} is not a table`)
        }
        const where = typeof test.name === 'string' && test.name.length > 0
            ? `test '${test.name}'`
            : `test #${index + 1}`
        checkFields(planPath, test, TEST_FIELDS, where)
        checkBuildField(planPath, test, where)
        // A field another kind reads is a field this one does not, and the runner's own validation
        // never looks at it: `kind = "behavior"` beside `golden = "…"` would be an entry whose
        // assertion is silently nothing. The sentence names the file, the entry, the field, and the
        // kinds that do read it.
        checkKindFields(planPath, test, doc, where)
    }
    for (const [index, sweep] of (doc.sweeps || []).entries()) {
        if (sweep === null || typeof sweep !== 'object' || Array.isArray(sweep)) {
            throw new PlanSchemaError(`${planLabel(planPath)}: [[sweeps]] entry #${index + 1} is not a table`)
        }
        const where = typeof sweep.name === 'string' && sweep.name.length > 0
            ? `[[sweeps]] entry '${sweep.name}'`
            : `[[sweeps]] entry #${index + 1}`
        checkFields(planPath, sweep, SWEEP_FIELDS, where)
        checkListFields(planPath, sweep, where, SWEEP_LIST_FIELDS)
        if (sweep.sample_tier !== undefined && sweep.sample_tier !== 'fast' && sweep.sample_tier !== 'slow') {
            throw new PlanSchemaError(`${planLabel(planPath)}: ${where}: sample_tier must be 'fast' or 'slow', got ${JSON.stringify(sweep.sample_tier)}`)
        }
    }
    // The fields this change implemented get a type check too: a plan that sets one of them to a
    // number must fail here, where the file and the test are named, not later inside an assertion.
    const entries = [
        ['[defaults]', doc.defaults],
        ...(doc.tests || []).map((test, index) => [
            typeof test.name === 'string' && test.name.length > 0 ? `test '${test.name}'` : `test #${index + 1}`,
            test,
        ]),
    ]
    for (const [where, entry] of entries) {
        if (!entry) continue
        // The list-shaped fields first: a wrong shape here changes what every other assertion in the
        // entry means, so it is named before the assertions are read at all.
        checkListFields(planPath, entry, where, LIST_FIELDS)
        // The one diagnostic pin that is not a scalar by accident of history but by the shape of the
        // claim: the file a diagnostic was reported in. A value that names no file is refused here,
        // and so is the entry that pairs it with `expect_no_diagnostics` -- the absence of every
        // diagnostic and the presence of one in a named file are two answers to one question, and the
        // flag would swallow the pin rather than defeat it.
        if (entry.expect_diagnostic_file !== undefined) {
            checkDiagnosticFileField(planPath, entry, where)
        }
        if (entry.expect_no_diagnostics === true && entry.expect_diagnostic_file !== undefined) {
            throw new PlanSchemaError(
                `${planLabel(planPath)}: ${where}: expect_no_diagnostics with expect_diagnostic_file: ` +
                    `an entry cannot both require a diagnostic in a named file and require no diagnostic at all`,
            )
        }
        // A marked case has to carry its owner and its wall, and this is the only place that can
        // refuse it: the runner reads a plan once, here, and a promise checked later than this is
        // a promise kept by whoever remembered to look.
        checkKnownFailMark(planPath, entry, where === '[defaults]' ? null : doc.defaults, where)
        // Same place and the same reason: a field that makes a failure not count has to be readable
        // where the plan is read, or the run counts reds by a promise nobody validated.
        checkFieldType(planPath, entry, 'expect_stdout_exact', where, 'string')
        checkFieldType(planPath, entry, 'expect_stdout', where, 'string')
        checkFieldType(planPath, entry, 'expect_cause_name', where, 'string')
        // A pattern, or a list of them, every one of which has to find a line. The shape is typed
        // here; whether the pattern compiles and whether it contradicts another stdout assertion is
        // the load-time plan check (`assertionProblems`), which names `plan:line`.
        if (entry.expect_stdout_matches !== undefined) {
            const value = entry.expect_stdout_matches
            const list = Array.isArray(value) ? value : [value]
            if (typeof value !== 'string' && !Array.isArray(value)) {
                throw new PlanSchemaError(
                    `${planLabel(planPath)}: ${where}: expect_stdout_matches must be a string or a list of strings, got ${JSON.stringify(value)}`
                )
            }
            const bad = list.find((item) => typeof item !== 'string')
            if (bad !== undefined) {
                throw new PlanSchemaError(
                    `${planLabel(planPath)}: ${where}: expect_stdout_matches holds ${JSON.stringify(bad)}, which is not a string`
                )
            }
        }
        checkFieldType(planPath, entry, 'silenced_warnings', where, 'strings')
        // A refusal is a value, and a plan names it field by field: the cause the transform's table
        // spells and the place the refusal names, never the sentence the line prints
        // (`test/tools/reading-refusal.mjs`). The fields are checked here, with the plan and the
        // test named, so a misspelled field cannot compare nothing and pass.
        if (entry.expect_refusal !== undefined) {
            checkFieldType(planPath, entry, 'expect_refusal', where, 'strings')
            for (const spec of entry.expect_refusal) {
                try {
                    parseRefusalSpec(spec)
                } catch (error) {
                    throw new PlanSchemaError(`${planLabel(planPath)}: ${where}: ${error.message}`)
                }
            }
        }
        checkFieldType(planPath, entry, 'perf_budget_platform', where, 'string')
        checkFieldType(planPath, entry, 'cuda_devices', where, 'boolean')
        checkFieldType(planPath, entry, 'cuda_free_device', where, 'boolean')
        // How many cores the case keeps busy at once -- the threads of a parallel scheduler, the
        // programs a driver starts together: the case holds that many of the run's slots, so `--jobs`
        // and the host's tokens count cores, not cases. `${cores}` in its args is the number it holds,
        // for a case that sizes its own pool to it (`--threads ${cores}`).
        if (entry.cores !== undefined && !(Number.isInteger(entry.cores) && entry.cores >= 1)) {
            throw new PlanSchemaError(
                `${planLabel(planPath)}: ${where}: cores must be a whole number of at least 1, the cores the case keeps busy at once`
            )
        }
        // The one value `threads` accepts is the one that means "the default itself"; the budget is
        // the absence of the field, so a second value here would be a second way to say what the
        // runner already says with the share of the run's width.
        if (entry.threads !== undefined && entry.threads !== 'machine') {
            throw new PlanSchemaError(
                `${planLabel(planPath)}: ${where}: threads must be "machine" (the entry asks about the machine's own count, so the runner writes no -t); a budget is written by leaving the field out`
            )
        }
        // `expect_signal` names the signal that must have killed the test's process. The shape is
        // checked here -- a name, or a number this platform knows, and nothing else -- so a plan that
        // writes `true` ("it dies somehow") fails with its file, its test and its key named instead
        // of passing while asserting nothing. It and `expect_exit` are one question with one answer,
        // so a table that writes both is a contradiction and not a preference.
        if (entry.expect_signal !== undefined) {
            expectedSignalNumber(entry.expect_signal, `${planLabel(planPath)}: ${where}: `)
            if (entry.expect_exit !== undefined) {
                throw new PlanSchemaError(
                    `${planLabel(planPath)}: ${where}: expect_signal with expect_exit: a process ` +
                        `ends one way, and a killed one has no exit code to compare`
                )
            }
        }
        // The exit code is expected in one of three writings, and the third exists because a
        // `verify_script` may already own the question: its payload carries `exit_code` and
        // `signal`, and an entry that states both a number here and an assertion there says one
        // thing twice with two chances to disagree -- which is how twelve cases asserting "exit 1 or
        // exit 0, never a signal" read as red the day the number here started being enforced.
        // `"script"` says the script decides. No other word is a second form: a range, an "either",
        // a "whatever" is a script's to say, not a field's to spell.
        if (typeof entry.expect_exit === 'string' && entry.expect_exit !== 'script') {
            throw new PlanSchemaError(
                `${planLabel(planPath)}: ${where}: expect_exit: the only word it takes is "script" ` +
                    `(then the verify script judges the exit code and the signal); an expected ` +
                    `number is written as one`
            )
        }
        if (entry.expect_exit === 'script' && !(typeof entry.verify_script === 'string' && entry.verify_script.length > 0)) {
            throw new PlanSchemaError(
                `${planLabel(planPath)}: ${where}: expect_exit = "script" without verify_script: ` +
                    `that asks a script to judge a code it never sees`
            )
        }
    }
}

function camelHome(build) {
    return path.join(REPO_ROOT, 'out', BUILDS[build].dir)
}

// The install a run measures: `--camel <path>` names it, else `out/<build>`. One install for the
// whole run -- `${camel}`, what `preflightBuild` checks, and the root every test child reads as
// `CAMEL_HOME` are all this -- and the environment never chooses it: `CAMEL_HOME` is the install
// location's convention for the binary and the SDK, not a switch over what a run measures.
function camelBinary(options) {
    return options.camel || toolExecutable('camel', options.build)
}

function camelInstall(options) {
    return path.dirname(path.dirname(camelBinary(options)))
}

// The library a case's passes come from, in the words the compiler refused it with: `its library
// 'opt' does not compile: <the first diagnostic>`. The runner does not work out which library a pass
// belongs to -- `std::opt`'s is `opt`, and that map lives in the compiler
// (`DefinitionStore::library`) -- it reads the name out of the refusal the case's own output already
// carries, which is the same truth one step later and needs no second table to keep in step.
const LIBRARY_REFUSAL = /its library '([^']+)' does not compile(?:: ([^\n]*))?/

/**
 * The library a case's output names as not compiling, with the first diagnostic beside it, or null.
 *
 * Read from the whole output and from the failures the verdict was given: a case whose assertions are
 * about its own graph prints the refusal on its way out, and a case whose first assertion failed on
 * that refusal carries it in its failure line. Both are the same sentence, so both are asked.
 */
function libraryRefusalOf(outcome) {
    if (!outcome || !outcome.result) return null
    const result = outcome.result
    const text = [
        result.stdout || '',
        result.stderr || '',
        Array.isArray(outcome.failures) ? outcome.failures.join('\n') : '',
    ].join('\n')
    const match = LIBRARY_REFUSAL.exec(text)
    if (!match) return null
    const diagnostic = (match[2] || '').trim()
    // The compiler's sentence for the refusal can run on into the error-value's advice; the line under
    // the case is a reading of it, not a copy of the whole transcript, so it is cut the way every other
    // diagnostic line here is (`firstDiagnosticLine`).
    const first = diagnostic.length > 300 ? `${diagnostic.slice(0, 300)}...` : diagnostic
    return { library: match[1], diagnostic: first || null }
}

/**
 * The library this run already read as not compiling, when a failed case's own diagnostics name its
 * file, or null.
 *
 * A refusal can arrive without the compiler's sentence about a library: a module that fails to parse
 * is reported as `Failed to parse module file: <install>/stdlib/opt.cml`, and the case that imported
 * it reads red for the same cause. The rule here is narrow on purpose -- the diagnostic has to name a
 * `stdlib/<X>.cml` file that the pre-compile pass already read as red for this install. A case that
 * deliberately tests a broken module of its own names a path under `test/`, and a path under `stdlib/`
 * cannot be a legitimate green in a run whose pre-compile already refused that library. Every other
 * red stays a case red.
 */
function libraryNamedByDiagnostics(outcome, options) {
    const reds = Array.isArray(options.libraryReds) ? options.libraryReds : []
    if (reds.length === 0) return null
    const known = new Map(reds.map((red) => [red.library, red]))
    const diagnostics = outcome && outcome.result && Array.isArray(outcome.result.diagnostics)
        ? outcome.result.diagnostics
        : []
    for (const diagnostic of diagnostics) {
        const named = /stdlib[\\/]([^\\/\s:]+)\.cml/.exec((diagnostic && diagnostic.path) || '')
        if (named && known.has(named[1])) return known.get(named[1])
    }
    return null
}

/**
 * The refusal that files a failed case under `not run`, or null: the case's output names a library
 * and that library is one the preflight read as not compiling for this install
 * (`options.libraryReds`), or its diagnostics name such a library's file.
 *
 * A refusal naming any other library -- one the case ships in its own directory, or one the preflight
 * read as green -- is the case's own failure and stays `fail` with its reason: the run's exit code
 * covers the preflight's reds, so `not run` never hides a failure that nothing else reports.
 */
export function libraryRefusalFiling(outcome, options) {
    const reds = Array.isArray(options.libraryReds) ? options.libraryReds : []
    const refusal = libraryRefusalOf(outcome)
    if (refusal && reds.some((red) => red.library === refusal.library)) return refusal
    return libraryNamedByDiagnostics(outcome, options)
}

/** The first line of a compiler's refusal that names what is wrong, else its first non-empty line. */
function firstDiagnosticLine(text) {
    const lines = String(text)
        .split(/\r?\n/)
        .map((line) => line.trim())
        .filter((line) => line !== '')
    const named = lines.find((line) => /(^|\])error\b|^error\[|^\[ERROR\]/.test(line))
    const line = named || lines[0] || ''
    return line.length > 300 ? `${line.slice(0, 300)}...` : line
}

/**
 * Compile the libraries of this run's own install once, before any case starts.
 *
 * The names are the files of `<install>/stdlib/*.cml`, which is the one authoritative list -- it is
 * what the compiler loads. Each is asked for the way a case asks: a one-line program that imports the
 * module and runs nothing (`std::nop`), because a module file compiled *as a program* is a different
 * question -- its native half is registered by the C++ module when it is imported, so the file on its
 * own reports declarations no module implements (measured on a healthy install: 32 of 45 files red
 * that way, and one of them, `hot.cml`, is not even valid as a standalone program).
 *
 * The red is attributed to the file the diagnostic names, not to the module the probe imported: a
 * library that fails takes its importers with it (`hot`'s probe names `opt.cml`), and the criterion is
 * one red per broken library, named by the library that is broken.
 *
 * A library that does not compile is a red of this run, not of a case: the case lines below it can only
 * say they were not asked. The install is the one the cases read (`camelInstall`, the same
 * `CAMEL_HOME`), because a library compiled from another copy would be a green about a file the cases
 * do not run.
 *
 * One call, replaceable on its own: `camel check-module <library>` (the tool the design names for
 * this question) answers it in one process per library, and when that tool exists this function reads
 * its output instead of probing -- the reds it returns, and everything below that consumes them, do not
 * change.
 */
// The library preflight asks whether a library compiles; it is not a leak check. These three
// libraries compile, but compiling them leaves the wide module/graph ownership cycles a sanitizer
// reports (filed separately): a preflight probe for them runs with leak detection off, while every
// real entry of the run keeps the run's own sanitizer environment. A probe's question is only
// whether the library compiles.
const PREFLIGHT_LIBRARIES_WITHOUT_LEAK_CHECK = new Set(['analysis', 'hot', 'opt'])

/// `ASAN_OPTIONS` with leak detection off, keeping the other options the caller set.
function withoutLeakCheck(asanOptions) {
    const parts = String(asanOptions || '')
        .split(':')
        .filter((part) => part !== '' && !part.startsWith('detect_leaks='))
    parts.push('detect_leaks=0')
    return parts.join(':')
}

function preflightLibraries(options) {
    const stdlibRoot = path.join(camelInstall(options), 'stdlib')
    let names = []
    try {
        names = fs.readdirSync(stdlibRoot)
            .filter((name) => name.endsWith('.cml'))
            .map((name) => name.slice(0, -'.cml'.length))
            .sort()
    } catch (error) {
        // No stdlib beside the binary: `preflightBuild` is what reports a missing install, and a
        // second refusal here would name the same tree twice.
        return { reds: [], files: 0, ms: 0, root: stdlibRoot }
    }
    const started = performance.now()
    const probeRoot = fs.mkdtempSync(path.join(os.tmpdir(), 'camel-libprecheck-'))
    // The probes write their module cache here: the install stays as it was built, so what a case
    // reads beside the standard library does not depend on the runs before it.
    const cacheRoot = path.join(probeRoot, 'cache')
    const reds = new Map()
    try {
        for (const library of names) {
            const probeFile = path.join(probeRoot, `import-${library}.cml`)
            fs.writeFileSync(probeFile, `import ${library}\n\nfunc main() => int {\n    return 0\n}\n`)
            const probe = spawnSync(camelBinary(options), ['--cache-dir', cacheRoot, probeFile, 'std::nop'], {
                cwd: REPO_ROOT,
                env: {
                    ...process.env,
                    CAMEL_HOME: camelInstall(options),
                    ...(PREFLIGHT_LIBRARIES_WITHOUT_LEAK_CHECK.has(library)
                        ? { ASAN_OPTIONS: withoutLeakCheck(process.env.ASAN_OPTIONS) }
                        : {}),
                },
                encoding: 'utf8',
                timeout: 180000,
                windowsHide: true,
            })
            if (probe.status === 0) continue
            const text = `${probe.stdout || ''}${probe.stderr || ''}`
            // The file the diagnostic names decides which library the red belongs to; a probe that
            // fails without naming one is attributed to the module it asked for, so nothing is lost.
            const named = new RegExp(`stdlib[\\\\/]([^\\\\/\\s:]+)\\.cml`).exec(text)
            const owner = named ? named[1] : library
            if (reds.has(owner)) continue
            reds.set(owner, {
                library: owner,
                file: path.join(stdlibRoot, `${owner}.cml`),
                diagnostic: probe.error ? `${probe.error.message}` : firstDiagnosticLine(text),
            })
        }
    } finally {
        fs.rmSync(probeRoot, { recursive: true, force: true })
    }
    return {
        reds: [...reds.values()].sort((one, two) => one.library.localeCompare(two.library)),
        files: names.length,
        ms: performance.now() - started,
        root: stdlibRoot,
    }
}

// Whether this build's `std::jit` compiles a function to native code.
//
// The JIT has one code generator, for x86-64 (`cmake/Options.cmake`: ENABLE_FASTVM_JIT is on for
// that processor alone), so every other build -- arm64 on any platform, and a build that switched
// the JIT off by hand -- runs `std::jit` on the bytecode interpreter of `std::fvm` and says so on
// every run of a pipeline that names the pass (`RuntimeDiag::JitWithoutCodeGenerator`, one warning
// line on stderr and one diagnostic in the report). That is a fact about the build, not about the
// program a test runs, and 240 entries compare a `.jit` entry against its `.nvm` twin on stderr and
// diagnostics while others assert that a run says nothing. The notice is therefore silenced for
// every entry by default (`silenced_warnings`, see runOneTest) and the entries that test the notice
// keep it.
//
// The reading is the one `test/tools/have-native-jit.mjs` takes, so a test and a runner cannot
// disagree about which build they are in. `CAMEL_TEST_NO_JIT=1|0` answers for the harness, which is
// how the no-JIT behaviour is exercised on a build that does have a code generator.
let noCodeGeneratorCache = null

function buildHasNoCodeGenerator(options) {
    if (noCodeGeneratorCache !== null) return noCodeGeneratorCache
    const forced = process.env.CAMEL_TEST_NO_JIT
    if (forced !== undefined && forced !== '') {
        noCodeGeneratorCache = forced !== '0'
        return noCodeGeneratorCache
    }
    const probe = spawnSync(camelBinary(options), ['--no-cache', '-v', path.join(REPO_ROOT, 'hello.cml'), 'std::jit'], {
        cwd: REPO_ROOT,
        env: { ...process.env, CAMEL_HOME: camelInstall(options) },
        encoding: 'utf8',
        timeout: 60000,
    })
    const text = `${probe.stdout || ''}${probe.stderr || ''}`
    noCodeGeneratorCache = text.includes('no native code generator')
    return noCodeGeneratorCache
}

function toolExecutable(tool, build) {
    const ext = IS_WINDOWS ? '.exe' : ''
    if (tool === 'node') return process.execPath
    return path.join(camelHome(build), 'bin', `${tool}${ext}`)
}
const COLORS = {
    green: '\x1b[32m',
    red: '\x1b[31m',
    cyan: '\x1b[36m',
    yellow: '\x1b[33m',
    reset: '\x1b[0m',
}

// Test scratch. Every run gets its own root, tmp/test/run-<pid>, and every test gets a
// directory under it (`<run>/<plan>/<test>`), exposed as `${test_tmp}` and as
// CAMEL_TEST_TMPDIR in the child environment. A test that writes a file writes there, so a
// file left by another test, or by an earlier run, cannot be read as this run's output (the
// failure that motivated this: a stale model at the path a refused export names made "a
// refused export must not write a model" fail). A program that still names its own output path
// takes it from CAMEL_TEST_TMPDIR, so the file lands under the per-test directory; only a path
// that a refusal test names without ever writing it stays literal, and the pass's `out`
// parameter isolates the one refusal case that does write.
//
// The per-test directory is removed after the test. The run removes its own root when the run
// succeeded and keeps it (and prints the path) when a test failed, so the files are there to
// read. It never removes another run's root: two runners can run at the same time.
const TEST_SCRATCH_ROOT = runnerOutputPath(SCRATCH_DIR, REPO_ROOT)
const TEST_SCRATCH_RUN = path.join(TEST_SCRATCH_ROOT, `run-${process.pid}`)

function timestamp() {
    const now = new Date()
    const pad = (n) => String(n).padStart(2, '0')
    return `${now.getFullYear()}${pad(now.getMonth() + 1)}${pad(now.getDate())}_${pad(now.getHours())}${pad(now.getMinutes())}${pad(now.getSeconds())}`
}

function ensureDir(dir) {
    fs.mkdirSync(dir, { recursive: true })
}

// The rule for a run directory's name given in CAMEL_TEST_RUN_NAME: a plain name, so it can only be a
// direct child of the log directory. `tools/camel-remote-fetch.ps1` applies the same rule.
const RUN_NAME_PATTERN = /^[A-Za-z0-9][A-Za-z0-9._-]*$/

// CAMEL_TEST_RUN_DIRS_KEEP=<n> lowers the retention bound for one run. The default and its reason
// live beside the policy (test/tools/runner-output.mjs); this is the one number a check sets small
// to watch the bound hold across two real runs (docs/test-plans.md, "Runner output").
function resultsKeep() {
    const raw = process.env.CAMEL_TEST_RUN_DIRS_KEEP
    if (raw === undefined || raw === '') return RUN_DIRS_KEPT
    const parsed = Number(raw)
    if (!Number.isInteger(parsed) || parsed < 0) {
        throw new Error(`CAMEL_TEST_RUN_DIRS_KEEP needs a non-negative integer, got '${raw}'`)
    }
    return parsed
}

/** One git command's trimmed stdout, or null when git is unavailable or refuses. */
function gitOutput(args) {
    const proc = spawnSync('git', args, { cwd: REPO_ROOT, encoding: 'utf8', windowsHide: true, timeout: 30000 })
    if (proc.error || proc.status !== 0) return null
    return proc.stdout.trim()
}

/**
 * What this run was, written before its first test: the revision, the build and tier, and every
 * plan it selected. This is the manifest that replaces the copy of each plan and of each case the
 * runner used to write into every test's status directory -- a copy nothing ever read back, made
 * once per test, so a 5,667-test gate rewrote the same plan file 5,667 times (see writeLogFiles).
 * With it, a run directory says which plan, at which revision, produced it without carrying a copy
 * of the checkout's own files.
 */
function writeRunManifest(logDir, options, plans) {
    const revision = gitOutput(['rev-parse', 'HEAD'])
    const status = gitOutput(['status', '--porcelain', '--untracked-files=no'])
    fs.writeFileSync(
        path.join(logDir, 'run.json'),
        JSON.stringify(
            {
                started_at: new Date().toISOString(),
                pid: process.pid,
                build: options.build,
                tier: options.tier,
                jobs: options.jobs,
                approved_by: options.approvedBy,
                update_golden: options.updateGolden,
                results_root: RESULTS_ROOT,
                // null, not false: git unavailable means the provenance is unknown, and a manifest
                // that claimed the tree was clean would be worse than one that shrugs.
                revision,
                dirty: status === null ? null : status.length > 0,
                targets: options.targets.map((target) => planLabel(target)),
                plans: plans.map((plan) => planLabel(plan.__planPath)),
            },
            null,
            2
        )
    )
}

// CAMEL_TEST_TIMEOUT_SCALE=<n> multiplies every test and verification timeout. For running
// the plans under a diagnostic mode that slows every program down (collection stress,
// safepoint poisoning, a sanitizer build), where the timeouts would otherwise decide.
const TIMEOUT_SCALE = (() => {
    const scale = Number(process.env.CAMEL_TEST_TIMEOUT_SCALE)
    return Number.isFinite(scale) && scale > 0 ? scale : 1
})()

// A Debug build runs the same program through unoptimised C++: a loop of a million rounds takes
// tens of seconds where the Release build takes under one. A Debug build run multiplies a test's
// own timeout by this, so a plan's budget still means "this is slow", not "this is Debug".
const DEBUG_BUILD_TIMEOUT_SCALE = 4

// How much room a test must leave under its `timeout_ms` to count as a real bound: the run fails
// when a passing test used more than a quarter of it **of its own CPU time**. The quantity is the
// work's, not the host's, and deliberately so: judged on the wall clock, this rule failed
// the plan runner's own self-test at random on the shared host -- 1 of 12 runs at a 60 s bound,
// and twice in two agents' gates -- while every run inside it was green,
// because a passing test's wall clock on a busy host is the neighbours' scheduling. Four machines'
// worth of headroom is what keeps a bound a bound. A test that needs more time states it in a
// comment next to the number (docs/test-plans.md).
const TIMEOUT_MARGIN = 4

// What a timed-out case's second attempt is given: twice the bound the first attempt had. The
// factor is on the *bound* and not on the case, so the double is a statement about the number that
// decided the first verdict -- a floor would be a second bound the plan never wrote, and an
// absolute minimum would make the same plan read differently on a fast host and a slow one.
const RERUN_TIMEOUT_FACTOR = 2
// How many second attempts run at once: few enough that a case starved by the layer is not starved
// again by its neighbours, and enough that a loaded host's timeouts are all answered inside the cap.
const RERUN_JOBS = 4

// Where a second attempt's record goes, under the run's own directory: the first attempt's logs
// stay the first attempt's (`rerun/first/`), and a case that ends green on the second attempt is
// not a case whose timed-out output was overwritten. Both are under `rerun/`, so a reader of a run
// directory can tell the two attempts apart from the ordinary `pass/` and `fail/` trees.
const RERUN_FIRST_DIR = 'rerun/first'
const RERUN_SECOND_DIR = 'rerun/second'

// What the run says where that margin cannot be read at all, and the reason a test's record carries
// in that case. It is a sentence about the host, not about the test, so it never fails one: a host
// with no CPU figure is asked for no margin rather than for a wall-clock one, which would make the
// bound a property of whoever else is running. The test's timeout is untouched by this: runProcess
// kills the child at it either way, so a test that really runs too long still fails.
export const NO_CPU_TIME_SKIP = 'skipped: this host reports no CPU time'

// The verdicts that are not red: a pass, a skip, an expected failure, a case the test-time cap cut
// short, one whose reading the host's load made incomparable and one a library the preflight read as
// red did not let start. A case that failed to start is not
// in this list: it is a failure, not a verdict of its own. Every other verdict is red, including any the runner adds later. The
// summary row states the answer (`red`) so that a reader of the summary does not keep its own list.
//
// `capped` is the case the test-time cap (`TEST_CAP_MINUTES`) kept from starting or cut short: it
// measured nothing, so it is neither red nor a pass; the run lists it apart and decides from the cases
// that did run.
//
// `notcomparable` is the case the host's own scheduling made unreadable: its CPU time left less than
// the `TIMEOUT_MARGIN` room under its timeout while the host was carrying more work than it has cores
// (`loadClassOf`). The figure states the scheduling the case got, not the work it did, so
// it is not red -- nothing was seen going wrong -- and it is not a pass either: nothing was seen going
// right. Its own summary field, its own roster, and the next quiet reading judges the case.
//
// `notrun` is the case a library the preflight read as red refused: the red belongs to the library,
// which has its own line, its own summary entry and the exit code, so the case adds none of its own.
const NOT_RED_STATUSES = new Set(['pass', 'skip', 'xfail', 'capped', 'notcomparable', 'notrun'])

// The most pure test time one run may use. The clock starts when the first case holds a slot -- the
// build, the merge and the queue before it do not count -- and at the cap the runner starts no new
// case, ends the running ones and prints what it did not run. The cap is the runner's own so that it
// holds with no wrapper around it. `CAMEL_RUNNER_TEST_CAP_MS_FOR_SELFTEST` shortens it for the
// runner's self-test and is not a user option.
export const TEST_CAP_MINUTES = 30
export function testCapMs(env = process.env) {
    const override = Number(env.CAMEL_RUNNER_TEST_CAP_MS_FOR_SELFTEST)
    return Number.isFinite(override) && override > 0 ? override : TEST_CAP_MINUTES * 60_000
}
/** Whether the cap has been reached: a run whose first case has not started has used no test time. */
export function capReached(startedAt, now, limitMs) {
    return startedAt !== null && now - startedAt >= limitMs
}
/** The cap as a short phrase: minutes when it is a whole number of them, milliseconds otherwise. */
export function capLabel(limitMs) {
    return limitMs % 60_000 === 0 ? `${limitMs / 60_000} min` : `${limitMs} ms`
}
// The test processes this runner has started and not yet reaped, so the cap can end them.
const LIVE_CHILDREN = new Set()

export function isRedStatus(status) {
    return !NOT_RED_STATUSES.has(status)
}

// What a case's record says about the CPU time it cost. A record carries a figure or a sentence
// saying why there is none; it never carries 0, which a reader would take as "this case is free"
// while the truth is "nobody measured it". The figure comes from the wrapper the runner already
// starts for the test (`test/tools/child-cpu.mjs`, fd 3): the kernel's `cutime` + `cstime` for
// exactly this test's process tree, so the wrapper's own time is not in it. No second process is
// started to read it, on any platform: where the kernel reports no such figure the record says so
// and the runner does nothing else about it.
export const CPU_READING_WRAPPED =
    'process-tree CPU time (user + system) the kernel charged this test, read by test/tools/child-cpu.mjs'
export const CPU_READING_ABSENT =
    'absent: this host cannot report a process tree\'s CPU time (see the run\'s own note and ' +
    'test/tools/child-cpu/main.cpp), and the runner judged no margin on the wall clock instead'

/**
 * One case's CPU cost, as its record carries it. Three shapes, kept apart so that a later reader
 * can tell "this case was cheap" from "this platform cannot say" from "this case did not run":
 *
 *   * a figure -- the case's own CPU time, with where it came from;
 *   * no figure although the host could report one -- the wrapper said nothing, and the reason it
 *     gave is quoted (`cpuReason`); on this shape the timeout-margin rule fails the case, so the
 *     record and the verdict agree;
 *   * no figure and no way to get one -- `CPU_READING_ABSENT`, which names the platform's gap
 *     rather than the case's cost.
 */
export function cpuReadingRecord({ cpuMs, cpuReason, canReadCpu }) {
    if (Number.isFinite(cpuMs)) return { cpuMs, cpuReading: CPU_READING_WRAPPED }
    if (!canReadCpu) return { cpuMs: null, cpuReading: CPU_READING_ABSENT }
    return { cpuMs: null, cpuReading: `absent: ${cpuReason || 'the wrapper reported nothing'}` }
}

// How many tests this run left unjudged that way, for the line it prints at the end.
let marginSkippedTests = 0

/**
 * The timeout-margin rule's verdict for one test that passed everything else. `canReadCpu` is
 * whether this host reports a process tree's CPU time at all (CAN_READ_CHILD_CPU), and `load` is
 * the host's figures at the moment the reading is judged (`readLoadInputs`), or null where the
 * caller has none.
 *
 *   * a figure to read: **recorded, not judged**. The figure, the line it is read against
 *     (`timeout_ms / TIMEOUT_MARGIN`) and the room left under it are written into the case's
 *     record (`cpu_ms`, `cpu_limit_ms`, `cpu_margin_x`); a figure over the line is reported as the
 *     reading it is (`overLine`) and the case stays green. This layer says whether a program
 *     answered right, not how long it took: the build host carries other lanes' work, and a bound
 *     a parallel case is charged for its threads' time can be crossed by a scheduler that hands the
 *     work out differently without the program changing what it says (铁律 22 -- the build host
 *     judges right or wrong, not time). A case that needs a time bound is a performance reading and
 *     is measured on the performance line (`scripts/perf-run.mjs`);
 *   * no figure although the host can report one (the wrapper said nothing): the test fails --
 *     a reading nobody can take is not a reading, and it is not a pass either;
 *   * a host that can report no figure: the margin is skipped, with NO_CPU_TIME_SKIP as its
 *     reason, and this rule decides nothing.
 *
 * It never decides whether a test ran too long; that is the runner's own kill at `timeout_ms`,
 * whose verdict is a timeout on any platform, and `timeoutKillVerdict` beside this one, which reads
 * a kill against the host it was taken on.
 */
export function timeoutMarginVerdict({
    cpuMs,
    cpuReason,
    wallMs,
    timeoutMs,
    canReadCpu,
    endedUnreported = false,
    load = null,
}) {
    const loadClass = loadClassOf(load || {})
    const recorded = { notComparable: null, load: loadClass }
    if (cpuMs !== null) {
        if (cpuMs * TIMEOUT_MARGIN > timeoutMs) {
            // Over the line: the reading is kept and said, and the row stays green.
            return {
                failure: null,
                skipped: null,
                ...recorded,
                overLine:
                    `used ${cpuMs.toFixed(0)} ms of CPU against a ${timeoutMs.toFixed(0)} ms timeout, ` +
                    `below the ${TIMEOUT_MARGIN}x line: recorded, not judged -- this layer decides ` +
                    `whether the program answered right, and a time bound is a performance reading. ` +
                    `The wall clock read ${wallMs.toFixed(0)} ms, which on a shared host is the neighbours'`,
            }
        }
        return { failure: null, skipped: null, ...recorded }
    }
    if (!canReadCpu) return { failure: null, skipped: NO_CPU_TIME_SKIP, ...recorded }
    // A program that reports its own CPU time writes nothing when it dies on a signal or leaves
    // without running its exit handlers: there is no figure, and the margin is not judged.
    if (endedUnreported)
        return {
            failure: null,
            skipped: 'the program ended without reporting its CPU time (a signal or a hard exit)',
            ...recorded,
        }
    return {
        failure:
            `no CPU reading to judge the margin of its ${timeoutMs.toFixed(0)} ms timeout by: ` +
            `${cpuReason || 'the wrapper reported nothing'}. A bound whose margin nobody ` +
            `can read is not a bound, and it is not a pass either`,
        skipped: null,
        ...recorded,
    }
}

/**
 * The verdict for a test its own bound ended, once the kill is a fact and the question is what it
 * says. The bound stays a safety net and still ends the child on every platform; what this rule
 * decides is what the kill is read as.
 *
 * A kill says the case did not finish inside `timeout_ms` of wall clock. On a host shared with other
 * work, part of that wall clock was not the case's: `loadClassOf` answers whether the host was
 * carrying more work than it has cores, and when it was, and the case's own CPU time is under the
 * bound, the kill states the scheduling the case got rather than work over the line. That reading is
 * kept, stated and counted apart (`notcomparable`), neither red nor pass.
 *
 * The kill stays a red when
 *   * the host was below its core count: the wall clock was the case's own, so the overrun is real;
 *   * the case's own CPU time reached the bound: the work is over the line whatever the host carried;
 *   * this host reports no CPU time for a child: nothing says the case was under its bound, and a
 *     reading that is missing is not a reading under the line -- the kill is red as it was before
 *     this rule existed.
 */
export function timeoutKillVerdict({ cpuMs, cpuReason, timeoutMs, canReadCpu, load = null, progress = null }) {
    const loadClass = loadClassOf(load || {})
    const recorded = { notComparable: null, load: loadClass, reason: null }
    // What the case had already put on its two output pipes when the bound ended it. A wall clock and
    // a CPU figure name neither "it never got going" nor "it was still working when the bound took
    // it", and the two want different readers: the first is a case that hung before it printed
    // anything, the second one a case whose work was longer than its bound.
    const bytes = progress ? (progress.stdoutBytes || 0) + (progress.stderrBytes || 0) : null
    const printed =
        bytes === null
            ? ''
            : bytes > 0
              ? `; it had printed ${bytes} byte${bytes === 1 ? '' : 's'} before the bound (in flight, did not finish)`
              : '; it had printed nothing before the bound (no progress)'
    if (!canReadCpu) return { ...recorded, progress: printed, reason: NO_CPU_TIME_SKIP }
    if (cpuMs === null || cpuMs === undefined) {
        return { ...recorded, progress: printed, reason: cpuReason || 'the wrapper reported no CPU figure' }
    }
    if (cpuMs >= timeoutMs) return { ...recorded, progress: printed }
    if (loadClass.comparable) return { ...recorded, progress: printed }
    const used = `${cpuMs.toFixed(0)} ms of CPU against a ${timeoutMs.toFixed(0)} ms wall clock`
    return {
        ...recorded,
        progress: printed,
        notComparable:
            `the wall clock ended it at its bound after ${used}, ` +
            `and ${loadClass.sentence}: the kill states the scheduling the case got, not work past its bound` +
            printed,
    }
}

/**
 * The three numbers that answer "how far from the line did this test run": the CPU time the kernel
 * charged its own process tree, the line its cost verdict was read against, and how many times that
 * reading fits under that line. They are recorded for **every** test, not only for the ones that
 * declare a bound: the timeout-margin rule above is judged on this same figure, and a passing test
 * used to be recorded as `cpu_ms: null` -- "ran, did not go red, and nobody can say by how much",
 * which is the third shape of a green nobody looked at (beside the green of a test that never ran
 * and the green of an assertion that asserted nothing). The reading itself costs nothing more than
 * it already did: the wrapper runs for every test on a host whose kernel reports CPU time, and the
 * figure was computed and then discarded.
 *
 * The line is **not decided here**. It is the number the verdicts below were made from, and this
 * function records it; a record that moved it to make a margin read bigger would erase the very
 * measurement it exists for.
 *
 *   * `timeout_ms / TIMEOUT_MARGIN`: the figure `timeoutMarginVerdict` compares the
 *     reading against, since that rule fails a test whose own CPU time used more than a quarter of
 *     its timeout.
 *
 * `marginX` is `line / reading`: 1.0 is the line itself, 39 is a reading with thirty-nine times the
 * room it needs, and 0.99 is one percent from red. It is null when there is no reading (a host
 * without `/proc/self/stat`, or a wrapper that reported nothing) and when the reading is 0 ms --
 * below the kernel's 10 ms tick, so the ratio is not a number. The line and the reading are
 * recorded in both cases, so the room is still there to be read even when it cannot be divided.
 */
function costRecord({ cpuMs, timeoutMs }) {
    const basis = 'timeout_margin'
    const lineMs = timeoutMs / TIMEOUT_MARGIN
    const marginX = Number.isFinite(cpuMs) && cpuMs > 0
        ? Math.round((lineMs / cpuMs) * 1000) / 1000
        : null
    return { cpuLimitMs: Math.round(lineMs * 1000) / 1000, cpuMarginX: marginX, cpuMarginBasis: basis }
}

/**
 * A test is run alone (`parallel = false`, on the test or on its plan) when it shares something
 * outside its own scratch directory: a fixed path another test writes, a compiler cache, the
 * wall clock. A benchmark is run alone as well unless it says otherwise: its numbers mean
 * nothing next to a machine busy with other tests. A test may say `parallel = true` to opt in.
 */
function isSerial(plan, test) {
    if (test.parallel === true) return false
    if (test.parallel === false || plan.parallel === false) return true
    return test.kind === 'benchmark'
}

/**
 * The threads a case declares it keeps busy: `cores` when the plan says it, else the count in the
 * case's own arguments (`-t N` / `--threads N`, the compiler's flag for the same thing), else one.
 * A plan that writes `-t 8` and no `cores` still asks the machine for eight threads; reading only
 * `cores` handed it one permit and let it run eight threads inside that one, which is a share of a
 * run's lease that is not the share the case declared. The caller cuts the number at the run's
 * width, so this one is the declaration and not the answer.
 */
function declaredThreads(test) {
    if (Number.isInteger(test.cores) && test.cores >= 1) return test.cores
    const args = Array.isArray(test.args) ? test.args : []
    for (let i = 0; i < args.length; i++) {
        const arg = String(args[i])
        if (arg === '-t' || arg === '--threads') {
            const next = Number(args[i + 1])
            if (Number.isInteger(next) && next >= 1) return next
        }
        const joined = arg.match(/^(?:-t|--threads)=(\d+)$/)
        if (joined) return Number(joined[1])
    }
    return 1
}

/**
 * Run one child process and collect its output, as `spawnSync` did, but without blocking the
 * runner: the other tests run while this one waits. The timeout kills the whole process tree
 * (a test may have started a compiler or an interpreter of its own).
 *
 * `cpuReport` opens a fourth pipe, on which test/tools/child-cpu.mjs writes the CPU time the
 * kernel charged the command's process tree. The runner cannot read that itself: the one reading
 * Node has of a child's CPU is the `cutime` + `cstime` delta of /proc/self/stat, which sums every
 * child this process reaped, and the runner reaps every test's child from one process.
 */
// How long a killed child's output pipes get to drain before its result is delivered anyway.
const REAP_GRACE_MS = 2000

// How long a case that reports its own CPU time gets to hear SIGTERM and put its line on the fourth
// pipe before its tree is killed the way every other child's is. The handler is
// src/tools/camel-cli/cpu_report.cpp's: it writes one line and then ends the process, so the wait is
// for a process that is already on its way out, and a case that ignores the signal loses nothing that
// was there before this grace -- its tree is ended at the end of it either way.
const SIGTERM_GRACE_MS = 1000

function runProcess(command, args, { cwd, env, timeoutMs, marks, cpuReport = false, selfReported = false, nice = 0 }) {
    return new Promise((resolve) => {
        const started = performance.now()
        // When the case's clock started: the spawn, or the readiness byte when there is one to wait for.
        let clockStart = started
        let ready = false
        // A test must not write into the tree it is testing. A Python harness that imports a module
        // beside it (`test/cases/tools/perf/reduce_layout.py` imports `step_budget.py`) leaves a
        // `__pycache__` behind, and one left in a checkout makes the case ledger's answer depend on
        // which test ran first -- the ledger reads the filesystem, so it sees a cache written this
        // run. The interpreter is told not to write bytecode; a test that needs its own value sets
        // `PYTHONDONTWRITEBYTECODE` in its `envs`, and that wins because those are already in `env`.
        const childEnv = { ...(env || process.env) }
        if (!('PYTHONDONTWRITEBYTECODE' in childEnv)) childEnv.PYTHONDONTWRITEBYTECODE = '1'
        delete childEnv.CAMEL_CASE_READY_FD
        // Whether this run takes a stack for a case that crashes (see crash-backtrace.mjs).
        const backtraceAsked = crashBacktraceAsked()
        const startedMs = Date.now()
        let stdout = ''
        let stderr = ''
        // The bytes the child had put on its two output pipes when the runner last looked: the row's
        // account of how far it got, for a case the bound ended. A case that printed nothing and one
        // that was still working when the bound took it are different readings, and the CPU figure
        // alone does not tell them apart (a case that printed its first line and then waited on
        // something has CPU for the printing and nothing after it).
        let stdoutBytes = 0
        let stderrBytes = 0
        let cpuReportText = ''
        let timedOut = false
        // The pid this runner ended at the timeout, kept so the row can say which process it killed.
        // Only the pid this runner started is killed: no name, no pattern (rule 11).
        let killedPid = null
        let settled = false
        let timer = null
        let reapTimer = null
        let child = null
        const finish = (status, signal, error) => {
            if (settled) return
            settled = true
            // The child is gone at this point (on error, never existed). `spawnedAt` and
            // `exitedAt` are what lets the scheduler separate "a child is running" from "the
            // slot is held while the runner does its own work".
            if (marks) marks.exitedAt = performance.now()
            if (timer) clearTimeout(timer)
            if (reapTimer) clearTimeout(reapTimer)
            if (child) LIVE_CHILDREN.delete(child)
            const result = {
                status: typeof status === 'number' ? status : null,
                signal: signal ?? null,
                error: error || null,
                timedOut,
            killedPid,
                wallMs: performance.now() - clockStart,
                ready,
                readyAfterMs: ready ? clockStart - started : null,
                stdout,
                stderr,
                stdoutBytes,
                stderrBytes,
                cpuReport: cpuReportText,
            }
            // A case that crashed already carries the stack its own handler wrote, when it wrote one;
            // the block is in the case's stderr. Only when no such block is there does the runner fall
            // back to the machine's core and gdb and append that text to stderr. The case is over, so
            // this adds a reading and changes no verdict.
            if (backtraceAsked && !timedOut && !error && crashSignalOf(result.status, result.signal)) {
                if (crashBacktraceFromStderr(result.stderr)) {
                    resolve(result)
                    return
                }
                readCrashBacktrace({ command, cwd, startedMs, pid: child && child.pid }).then((text) => {
                    const gap = result.stderr && !result.stderr.endsWith('\n') ? '\n' : ''
                    if (text) result.stderr += gap + text
                    resolve(result)
                })
                return
            }
            resolve(result)
        }
        try {
            const launch = backtraceAsked ? withCoresEnabled(command, args) : { command, args }
            child = spawn(launch.command, launch.args, {
                cwd,
                env: childEnv,
                stdio: cpuReport ? ['ignore', 'pipe', 'pipe', 'pipe'] : ['ignore', 'pipe', 'pipe'],
                windowsHide: true,
                // On POSIX a process group lets the timeout take the whole tree down; on Windows
                // `taskkill /T` does that.
                detached: !IS_WINDOWS,
            })
            // The priority the pool's class asks for is set on the child after it exists and is inherited
            // by what it starts. Starting it under `nice` instead costs a second exec for every case.
            if (nice > 0 && child.pid) {
                try {
                    os.setPriority(child.pid, nice)
                } catch {
                    // A priority that cannot be set is a case that runs at the runner's own.
                }
            }
            // `spawn` returns only after the operating system created the child (fork/exec or
            // CreateProcess), so the interval before this mark is runner work, not test work.
            if (marks) {
                marks.spawnedAt = performance.now()
                marks.spawnMs = marks.spawnedAt - started
            }
            LIVE_CHILDREN.add(child)
        } catch (error) {
            finish(null, null, error)
            return
        }
        child.stdout.setEncoding('utf8')
        child.stderr.setEncoding('utf8')
        child.stdout.on('data', (chunk) => {
            stdoutBytes += Buffer.byteLength(chunk, 'utf8')
            stdout += chunk
        })
        child.stderr.on('data', (chunk) => {
            stderrBytes += Buffer.byteLength(chunk, 'utf8')
            stderr += chunk
        })
        if (cpuReport) {
            const report = child.stdio[3]
            report.setEncoding('utf8')
            report.on('data', (chunk) => {
                cpuReportText += chunk
            })
        }
        child.on('error', (error) => finish(null, null, error))
        child.on('close', (status, signal) => finish(status, signal, null))
        const armTimer = () => {
            if (settled || timer || !(timeoutMs > 0)) return
            timer = setTimeout(() => {
                timedOut = true
                killedPid = child.pid || null
                // A case that reports its own CPU time keeps that reading in a SIGTERM handler, and
                // `exit` does not run when a signal ends a process: asking that case to end first is
                // what puts the figure the timeout verdict is judged on into the record. Every other
                // child is killed outright.
                let asked = false
                if (selfReported && !IS_WINDOWS) {
                    try {
                        asked = child.kill('SIGTERM')
                    } catch {
                        asked = false
                    }
                }
                const kill = () => {
                    killProcessTree(child)
                    // `close` waits for every holder of the child's output pipes, so a process the
                    // child left behind can keep it from ever coming. The bound is a promise to the
                    // caller: once the tree has been killed the result is delivered after a short
                    // grace, whether or not the pipes have drained.
                    reapTimer = setTimeout(() => finish(null, 'SIGKILL', null), REAP_GRACE_MS)
                }
                if (asked) reapTimer = setTimeout(kill, SIGTERM_GRACE_MS)
                else kill()
            }, timeoutMs)
        }
        armTimer()
    })
}

/**
 * The plans a target reaches. A target that is the plans root is "the whole tree", and the whole
 * tree is every plan but the performance and stress ones (`WHOLE_TREE_EXCLUDED_KINDS`): asking a
 * host for everything must start neither a timing verdict nor a soak, and the one definition lives in
 * plan-kinds.mjs. A target that names `perf/` or `stress/`, or a plan under one, is read: that is
 * how the workstation's measurement line and a developer working on the module ask.
 *
 * A target that is not there reaches no plan and does not throw. `walkPlans` stats its way in, and a
 * mistyped name used to leave here as an `ENOENT` stack trace: exit 1, no sentence about the name,
 * and every consumer read that as "the selection could not be read". It is the same answer as a
 * directory that holds no plan -- the run would start nothing -- and it gets the sentence with the
 * name in it, which is what a caller can act on.
 */
function plansOfTarget(target) {
    if (!fs.existsSync(target)) return []
    const found = walkPlans(target)
    if (path.resolve(target) !== path.resolve(PLANS_ROOT)) return found
    return found.filter((planPath) => !excludedFromWholeTree(planPath, PLANS_ROOT))
}

function walkPlans(entryPath, files = []) {
    const stats = fs.statSync(entryPath)
    if (stats.isFile()) {
        if (entryPath.endsWith('.plan.toml')) files.push(entryPath)
        return files
    }
    for (const name of fs.readdirSync(entryPath)) {
        walkPlans(path.join(entryPath, name), files)
    }
    return files
}

const DEFAULT_JOBS = (() => {
    const count = typeof os.availableParallelism === 'function' ? os.availableParallelism() : os.cpus().length
    return Math.max(1, count || 1)
})()

// The layers are `fast`, `slow`, `milestone` and `all`: one name per destination, so "the slow
// layer" is only ever the release gate's slow layer (every plan that holds a slow test, read at `--tier slow`)
// and never the unsampled copies of a sweep. `milestone` is what only runs at a milestone: the
// unsampled copies of a sweep and the plans the policy holds back (benchmarks, soaks, fuzzing,
// PyTorch comparisons, progen). `all` is every plan in the tree.
//
// There is no `debug` layer. An entry that is only meaningful with assertions compiled in says
// which builds it is worth running on -- `build = ["debug"]` -- and is selected by the layer it
// lives in, where a Release run skips it with that reason. The build an entry needs is a property
// of the entry, not a second way to walk the plan tree.
const TIERS = new Set(['fast', 'slow', 'milestone', 'all'])

// The layers a single `--tier` value may name, alone or as a comma-separated list (`fast,slow` is
// what a merge reads: the fast entries against the promotion's table, the slow ones against the
// all-layer table). `all` is a selection of its own and does not combine with a list.
const LAYER_NAMES = ['fast', 'slow', 'milestone']

// The id an approval is named by: `D-`, the four-digit date, `-`, a sequence number.
const APPROVED_BY_PATTERN = /^D-\d{4}-\d+$/

/**
 * What in a run needs the owner's approval, as one sentence each: a slow or milestone layer read over
 * the whole plan tree (no target, or the plans root itself), and any stress plan among the plans the run
 * selected. The layers are the point and not the target: slow and milestone are cheap on the plans a
 * change selected (`--changed`), and they are hours of a shared host when they read the whole tree, so a
 * whole-tree run needs the owner's dispatch id for them whether the tier says `all`, `slow` or
 * `fast,slow`. A named plan file, a named directory and a `--changed` selection are ordinary readings and
 * need none at any layer; the test-time cap still bounds them, and a run that needs none returns an empty
 * list. The runner itself refuses the ones that do without a dispatch id (`--approved-by`); a caller that
 * forgot the flag cannot start one by accident, and a plugin or wrapper is not what enforces it.
 */
export function approvalNeeds(options, plans = []) {
    const needs = []
    const layers = tierLayers(options.tier)
    const targets = options.targets || []
    const wholeSuite =
        targets.length === 0
            ? options.selectionEmpty !== true && !options.selectionCases
            : targets.some((target) => path.resolve(target) === path.resolve(PLANS_ROOT))
    const broad = ['slow', 'milestone'].filter((one) => layers.has(one))
    if (wholeSuite && broad.length > 0) needs.push(`全量测试（整棵计划树，含 ${broad.join('/')} 层）`)
    const stress = plans.filter((plan) => planKindOf(plan.__planPath || '', PLANS_ROOT) === 'stress')
    if (stress.length > 0) needs.push(`压力测试计划（${stress.length} 个，如 ${path.basename(stress[0].__planPath)}）`)
    return needs
}

/** The one-line refusal for a run that needs approval and has none, or null. */
export function approvalRefusal(options, plans = []) {
    const needs = approvalNeeds(options, plans)
    if (needs.length === 0 || options.approvedBy) return null
    return `${needs.join('、')}需要负责人批准：--approved-by 只填转达负责人这一次批准的那条派工号；没有负责人的批准，决策者或协调者自己的派工号不能顶`
}

/**
 * The layers a `--tier` value names, as a Set: `fast` -> {fast}, `all` -> every layer,
 * `fast,slow` -> {fast, slow}. A name that is not a layer, or a list that mixes a selection of its
 * own with a layer, is an error.
 */
function tierLayers(tier) {
    if (tier === 'all') return new Set(LAYER_NAMES)
    const layers = String(tier).split(',').map((one) => one.trim()).filter(Boolean)
    for (const layer of layers) {
        if (!LAYER_NAMES.includes(layer)) throw new Error(`--tier must be one of ${[...TIERS].join(', ')}, or a comma-separated list of ${LAYER_NAMES.join('/')}, got '${tier}'`)
    }
    return new Set(layers)
}

/**
 * The same value, written one way: layers in the order above, a selection of its own as it is.
 *
 * Exported because a caller that compares two `--tier` spellings decides by *this* rule: a second
 * copy of "which layers `all` means, and in which order" is a copy that drifts from `--tier`.
 */
export function canonicalTier(tier) {
    if (tier === 'all') return tier
    const layers = tierLayers(tier)
    return LAYER_NAMES.filter((layer) => layers.has(layer)).join(',')
}

function positiveInteger(value, what) {
    const parsed = Number(value)
    if (!Number.isInteger(parsed) || parsed < 1) {
        throw new Error(`${what} needs a positive integer, got '${value}'`)
    }
    return parsed
}

/**
 * Every option this parser accepts, in one list, because the refusal for an unknown one names it.
 *
 * The parser below is the truth and this is its index: a word added there belongs here in the same
 * commit. The list exists because "I do not know that word" is only half an answer -- the reader
 * still has to open this file to learn what the tree *does* know, and the gap between those two
 * readings is exactly "the caller is newer than the checkout it was pointed at", which is the one
 * thing the run cannot guess. `targets` is listed because it is the argv position that is not an
 * option: a plan file, a plan directory, or a short name (`smoke`, `feat`, `para`), and it is the
 * only word that may omit the leading dashes (see the refusal below).
 */
const KNOWN_ARGV = [
'targets (a plan file, a plan directory, or a short name such as smoke; a target that reaches no plan file refuses the run, with the plans nearest to the name)',
    '--tier fast|slow|milestone|all',
    '--build release|debug|profile',
    '--camel <install>',
    '--jobs <n>',
    '--backends <list>|all  (comma-separated; unset reads the tree\'s default back end, `default_backend` of test/vars.toml: of the cases that expand over back ends, only these back ends run, and `all` runs every one; a back end is also kept when one of the `_`-separated words of its name is listed)',
    '--keep-output  (a passing case keeps its stdout/stderr/output in the run directory, as a failing one does; for readings that count how often a case fails and need the passing runs too)',
    '--update-golden  (rewrites the snapshot of every entry the run starts: with no --entry that is every entry of the named plans)',
    '--entry <name or plan/name, * wildcard>  (repeatable; only these entries run, so only their goldens are written; a pattern that names no entry refuses the run with the entries nearest to it, and one that names an entry of another layer refuses with the layer and the --tier that reads it)',
    '--compile-only',
    '--gc-mode counts|count  (whole-layer GC setting: `counts` adds --gc-check counts and needs the Debug build; `count` sets the collector to Count; there is no combined mode)',
    '--list-known',
    '--list-cases',
    '--print-time-sensitive',
    '--selection-cases[=<file>]',
    '--selection-empty',
    '--relevance-order  (start plans in the order the targets are given: the plans a change names first; the test-time cap then cuts the least relevant)',
    '--approved-by <dispatch id>  (the dispatch that relays the owner approval of this run -- a dispatch id without that approval does not stand in for it; required for any layer that includes slow or milestone when the run reads the whole plan tree (no target, or test/plans), and for any stress plan; --changed, a named plan file and a named directory need none at any layer, and the run says so in its header)',
]

/**
 * A refusal about argv rather than about a run, marked so `main` prints it as the one line it is.
 *
 * An argv error is the caller's sentence, not a crash: it arrives before anything is measured, it
 * has one cause, and a stack trace buries the only fact worth reading.
 */
function argvRefusal(message) {
    return Object.assign(new Error(message), { argvRefusal: true })
}

function parseArgs(argv) {
    const envBuild = process.env.CAMEL_TEST_BUILD
    if (envBuild !== undefined && !Object.hasOwn(BUILDS, envBuild)) {
        throw new Error(`CAMEL_TEST_BUILD must be one of ${Object.keys(BUILDS).join(', ')}, got '${envBuild}'`)
    }
    const options = {
        updateGolden: false,
        keepOutput: false,
        // `fast` is the default layer: the full test set is opt-in (`--tier all`, `npm run test:all`).
        tier: 'fast',
        // Whether `--tier` was typed, as opposed to the default layer.
        tierExplicit: false,
        // Which build the tests run against. `release` is out/latest; `debug` is out/debug.
        build: envBuild || 'release',
        buildExplicit: envBuild !== undefined,
        // The install this run measures, named by `--camel <path>`. With none the build above
        // decides (`out/<build>`); with one, it is this binary, its root is every child's
        // `CAMEL_HOME`, and `--build` only still selects the layer the run addresses.
        camel: null,
        // `--gc-mode counts|count`: one whole-layer GC setting for every ordinary case the selection
        // can rewrite. There is no combined mode: the collector's Count mode returns before the
        // mismatch report, so a run asking for both would print no report and read as clean.
        gcMode: null,
        // `--jobs` defaults to the processor count: one test per core, no more. `--jobs 1` gives
        // exactly the historical serial execution, which is how the runner's own self-test
        // compares parallel output with serial output.
        jobs: DEFAULT_JOBS,
        // `--backends <list>` names the back ends an expanded case keeps; `all` keeps every one
        // (null). A case with no `backends` list is not expanded and is not affected, and neither is
        // one of whose back ends none is listed (see `expandBackends`). Left `undefined` here because
        // the default is not a word this file owns: it is `default_backend` of test/vars.toml (the back
        // end `std::run` takes when no pass is written), resolved in `main` so that a tree naming none
        // is refused there, naming the file that should name it.
        backends: undefined,
        backendsAsked: false,
        targets: [],
        // `--changed` measured an empty selection: no target travels with the run because there is
        // no plan to run, and an absent target list must not become the whole plan tree here -- that
        // widening is what let `changed: 0 target(s)` run 336 plan files and print a green summary.
        // Only `test/runner.mjs` passes this flag, and it is refused beside a target.
        selectionEmpty: false,
        // `--list-known` answers one question in one line per test, `{name, verdict, reading}`: which
        // named case came out which way. The question "is the known set the same set" was answered
        // only by the `[XFAIL]` lines, so a before/after comparison had to be picked out of a full
        // transcript by hand -- and two runs whose known *counts* agreed were read as "nothing
        // moved" while one case had changed the way it fails. It is additive: the run prints
        // everything it prints without the flag, and the rows come last. The wrapper that carries
        // them back (`internal/tools/camel-remote.ps1 -ListKnown`) brackets them with two markers,
        // which is what removes the need for a mode that suppresses the narration.
        // `options.listKnownRows` is where `printResult` collects the verdicts while it prints them.
        listKnown: false,
        // `--list-cases` answers "which cases would this selection run" without starting one: the
        // same plan loading, `[[sweeps]]` expansion and tier filter a run uses, printed as one JSON
        // row per case, and no install is consulted because nothing is executed. It is the reading
        // `--changed` hands to `scripts/selection-cases.mjs` and the one a selection record is
        // compared against; a second implementation of "which cases are in this selection" would
        // agree on the day it was written and disagree the first time a plan learned a sweep.
        listCases: false,
    printTimeSensitive: false,
        // `--selection-cases <file>` runs exactly the cases a recorded selection names
        // (`{"cases": ["<plan id>/<case name>", ...]}`), instead of every case of the selected
        // plans. A case list computed from the change is only meaningful if the run executes that
        // list: handing the plans over and letting the tier expand them again is how a case got
        // selected because its whole plan was.
        selectionCases: null,
        // `--entry <pattern>` runs only the entries it names: `<plan id>/<name>` or the bare name, `*`
        // standing for any run of characters. Empty means every entry of the targets. It is what
        // keeps `--update-golden` from rewriting the snapshot of an entry nobody selected. A pattern
        // that names no entry refuses the run before its first case (exit 2), with the entries
        // nearest to it: a narrowing that selects nothing is never widened into a run of the rest.
        entries: [],
        // The dispatch id that approved a run the owner has to approve (see `approvalNeeds`).
        approvedBy: null,
        // `--relevance-order`: plans start in the order the targets are given, not by their `order`
        // field. A selection made from changed files lists the plans those files name first, so the
        // plans the change touches run before the test-time cap can cut anything.
        relevanceOrder: false,
    }
    for (let i = 0; i < argv.length; i++) {
        const arg = argv[i]
        if (arg === '--gc-mode' || arg.startsWith('--gc-mode=')) {
            const raw = arg === '--gc-mode' ? argv[++i] : arg.slice('--gc-mode='.length)
            if (!GC_MODES.includes(raw)) {
                throw argvRefusal(`--gc-mode must be counts or count, got '${raw ?? ''}' (there is no both: Count mode returns before the counts report)`)
            }
            options.gcMode = raw
        } else if (arg === '--relevance-order') {
            options.relevanceOrder = true
        } else if (arg === '--approved-by' || arg.startsWith('--approved-by=')) {
            const raw = arg === '--approved-by' ? argv[++i] : arg.slice('--approved-by='.length)
            if (!APPROVED_BY_PATTERN.test(String(raw ?? ''))) {
                throw argvRefusal(`--approved-by needs a dispatch id such as D-1202-340, got '${raw ?? ''}'`)
            }
            options.approvedBy = raw
        } else if (arg === '--keep-output') {
            options.keepOutput = true
        } else if (arg === '--update-golden') {
            options.updateGolden = true
        } else if (arg === '--entry' && i + 1 < argv.length) {
            options.entries.push(argv[++i])
        } else if (arg.startsWith('--entry=')) {
            options.entries.push(arg.slice('--entry='.length))
        } else if (arg === '--backends' || arg.startsWith('--backends=')) {
            const raw = arg === '--backends' ? argv[++i] : arg.slice('--backends='.length)
            const list = String(raw ?? '').split(',').map((word) => word.trim()).filter(Boolean)
            if (list.length === 0) throw argvRefusal('--backends needs a comma-separated list of back ends, e.g. nvm,fvm')
            options.backendsAsked = true
            options.backends = list.includes('all') ? null : list
        } else if (arg === '--selection-empty') {
            options.selectionEmpty = true
        } else if (arg === '--print-time-sensitive') {
        options.printTimeSensitive = true
    } else if (arg === '--list-cases') {
            options.listCases = true
        } else if (arg === '--selection-cases' && i + 1 < argv.length) {
            options.selectionCases = path.resolve(process.cwd(), argv[++i])
        } else if (arg.startsWith('--selection-cases=')) {
            options.selectionCases = path.resolve(process.cwd(), arg.slice('--selection-cases='.length))
        } else if (arg === '--list-known') {
            options.listKnown = true
        } else if (arg === '--tier' && i + 1 < argv.length) {
            const tier = argv[++i]
            if (!TIERS.has(tier) && !tier.includes(',')) throw new Error(`--tier must be one of ${[...TIERS].join(', ')}, or a comma-separated list of ${LAYER_NAMES.join('/')}, got '${tier}'`)
            options.tier = canonicalTier(tier)
            options.tierExplicit = true
        } else if (arg.startsWith('--tier=')) {
            const tier = arg.slice('--tier='.length)
            if (!TIERS.has(tier) && !tier.includes(',')) throw new Error(`--tier must be one of ${[...TIERS].join(', ')}, or a comma-separated list of ${LAYER_NAMES.join('/')}, got '${tier}'`)
            options.tier = canonicalTier(tier)
            options.tierExplicit = true
        } else if (arg === '--build' && i + 1 < argv.length) {
            const build = argv[++i]
            if (!Object.hasOwn(BUILDS, build)) throw new Error(`--build must be one of ${Object.keys(BUILDS).join(', ')}, got '${build}'`)
            options.build = build
            options.buildExplicit = true
        } else if (arg.startsWith('--build=')) {
            const build = arg.slice('--build='.length)
            if (!Object.hasOwn(BUILDS, build)) throw new Error(`--build must be one of ${Object.keys(BUILDS).join(', ')}, got '${build}'`)
            options.build = build
            options.buildExplicit = true
        } else if (arg === '--camel') {
            if (i + 1 >= argv.length) throw new Error('--camel needs the path of the install to measure')
            options.camel = path.resolve(process.cwd(), argv[++i])
        } else if (arg.startsWith('--camel=')) {
            const install = arg.slice('--camel='.length)
            if (install === '') throw new Error('--camel needs the path of the install to measure')
            options.camel = path.resolve(process.cwd(), install)
        } else if (arg === '--compile-only') {
            // Answers one question: which programs in the entries the fast layer does not run fail
            // to compile. It does not answer whether those tests pass -- their own criteria are
            // comparisons and budgets that judge nothing without a run -- so it reports two columns,
            // the compilation failures and the entries whose question is not this one, and it is not
            // part of the gate.
            options.compileOnly = true        } else if (arg === '--jobs' && i + 1 < argv.length) {
            options.jobs = positiveInteger(argv[++i], '--jobs')
        } else if (arg.startsWith('--jobs=')) {
            options.jobs = positiveInteger(arg.slice('--jobs='.length), '--jobs')
        } else if (arg.startsWith('-')) {
            // A word that starts with `-` is never a target. Reaching this point means the caller
            // named an option this checkout does not have -- normally because the caller is newer
            // than the tree it was pointed at -- and pushing it as a target made `walkPlans` stat
            // `.../--list-cases` and throw ENOENT, which every consumer reads as "this selection
            // could not be read". Measured: a tree cut before this one
            // had `--list-cases`, answered the host's `[RUNNER, ...targets, '--list-cases',
            // '--tier', fast]` with a stack trace and exit 1, and `scripts/selection-cases.mjs`
            // reported `the plan loader refused this selection (exit 1)` -- a version mismatch
            // wearing the words of an empty selection.
            throw argvRefusal(
                `unknown option '${arg}': this runner does not know it (the caller is newer than this tree)`,
            )
        } else {
            options.targets.push(path.resolve(process.cwd(), arg))
        }
    }
    // `--selection-empty` says this run's selection is a measured zero, so a target beside it is a
    // contradiction: the flag means nothing was selected and the target means something was.
    if (options.selectionEmpty && options.targets.length > 0) {
        throw new Error(
            `--selection-empty means no plan was selected, so it cannot travel with a target (${options.targets[0]})`
        )
    }
    return options
}

/**
 * The install this run measures, and whether it is there: `--camel <path>` names it, else
 * `out/<build>`, and `CAMEL_TEST_BUILD` or the Release default names the build -- one rule, read
 * once. It is returned rather than printed and exited on so that a caller can ask the question
 * before it walks into the refusal: the runner's own self-test asks it once, because reporting the
 * same missing binary once per check turned one absent install into a page of reds that said
 * nothing about the code (test/tools/selftest/run.mjs).
 *
 * `present` is the whole answer; `buildCommand` is the helper that would build this install, so a
 * refusal and the self-test's one line cannot disagree about how to fix it.
 */
export function measuredInstall(options = {}) {
    const envBuild = process.env.CAMEL_TEST_BUILD
    const build = options.build
        || (envBuild !== undefined && Object.hasOwn(BUILDS, envBuild) ? envBuild : 'release')
    const exe = camelBinary({ ...options, build })
    return {
        build,
        label: BUILDS[build].label,
        exe,
        present: fs.existsSync(exe),
        buildCommand:
            `pwsh -NoProfile -File ${path.join(path.dirname(REPO_ROOT), 'camel-build.ps1')} -Path ` +
            `${REPO_ROOT} -Config ${BUILDS[build].label}`,
    }
}

/**
 * Refuse to run when the install this run measures is not built. `--camel <path>` names it; with
 * none it is `out/<build>`, written by `collect-out.js <build>`. A Debug build run additionally
 * refuses anything but a Debug binary: a binary left there by another configuration is caught by
 * its own --version line, which names the build.
 */
function preflightBuild(options) {
    const install = measuredInstall(options)
    if (!install.present) {
        console.error(
            `${COLORS.red}[FAIL]${COLORS.reset} no ${install.label} binary at ${install.exe}`
        )
        if (options.camel) {
            console.error('    --camel names the install this run measures; it must be a built install\'s bin/camel.')
        } else {
            console.error(`    Build it with the shared helper: ${install.buildCommand}`)
            console.error(`    The ${install.label} tier never falls back to out/latest.`)
        }
        process.exit(2)
    }
    if (options.build !== 'debug') return
    const home = camelInstall(options)
    const pathKey = IS_WINDOWS ? Object.keys(process.env).find((key) => key.toUpperCase() === 'PATH') || 'PATH' : 'PATH'
    const probe = spawnSync(install.exe, ['--version'], {
        cwd: REPO_ROOT,
        encoding: 'utf8',
        timeout: 30000,
        env: {
            ...process.env,
            CAMEL_HOME: home,
            [pathKey]: `${path.join(home, 'bin')}${path.delimiter}${process.env[pathKey] || ''}`,
        },
    })
    const text = `${probe.stdout || ''}${probe.stderr || ''}`
    if (probe.error || !/\(Debug\b/.test(text)) {
        console.error(`${COLORS.red}[FAIL]${COLORS.reset} ${install.exe} is not a Debug build: ${text.trim() || probe.error || 'no version'}`)
        console.error('    Rebuild it with: npm run debug (through the shared helper, -Config Debug).')
        process.exit(2)
    }
}

/**
 * The Python interpreter for test preconditions and `tool = "python"` tests: the active virtual
 * environment's, else the benchmark environment's (benchmarks/.venv), else PATH's.
 */
function pythonExecutable() {
    const venvPython = (venv) =>
        IS_WINDOWS ? path.join(venv, 'Scripts', 'python.exe') : path.join(venv, 'bin', 'python')
    for (const venv of [process.env.VIRTUAL_ENV, path.join(REPO_ROOT, 'benchmarks', '.venv')]) {
        if (venv && fs.existsSync(venvPython(venv))) return venvPython(venv)
    }
    return IS_WINDOWS ? 'python' : 'python3'
}

function loadVars(options) {
    // Built-in variables; test/vars.toml may override them. `${camel}` is the compiler of the run,
    // the same path the runner prints as `[INFO] camel executable` and records as `camel_exe` in
    // summary.json: a plan that runs a program which starts a compiler names the install with
    // `--camel ${camel}`, a command-line argument and never an environment switch.
    const builtins = {
        python: pythonExecutable(),
        camel: camelBinary(options),
    }
    if (!fs.existsSync(VARS_PATH)) return builtins
    return { ...builtins, ...parseTomlFile(VARS_PATH) }
}

/**
 * One `caused by:` line from the short form, or null when the line is not one. The line is
 * `<indent>caused by: <name>: <message> (<file>:<line>:<col>)`; the block is already stripped of
 * ANSI and has had its trailing spaces trimmed. The location is read from the right, because a
 * file name may contain a colon of its own, and the name ends at the first `: ` (the `::` of a
 * diagnostic name has no space after it).
 */
function parseCauseLine(line) {
    const match = /^([ \t]*)caused by: (.*)$/.exec(line)
    if (!match) return null
    const indent = match[1].length
    const body = match[2]
    const nameEnd = body.indexOf(': ')
    if (nameEnd <= 0) return null
    const name = body.slice(0, nameEnd).trim()
    if (!name) return null
    let message = body.slice(nameEnd + 2)
    let path
    let lineNumber
    let column
    if (message.endsWith(')')) {
        const locStart = message.lastIndexOf(' (')
        if (locStart >= 0) {
            const loc = message.slice(locStart + 2, -1)
            const c2 = loc.lastIndexOf(':')
            const c1 = c2 > 0 ? loc.lastIndexOf(':', c2 - 1) : -1
            if (c1 > 0) {
                const lineText = loc.slice(c1 + 1, c2)
                const columnText = loc.slice(c2 + 1)
                if (/^(?:\d+|\?)$/.test(lineText) && /^(?:\d+|\?)$/.test(columnText)) {
                    path = loc.slice(0, c1)
                    lineNumber = lineText === '?' ? undefined : Number.parseInt(lineText, 10)
                    column = columnText === '?' ? undefined : Number.parseInt(columnText, 10)
                    message = message.slice(0, locStart)
                }
            }
        }
    }
    return { indent, name, message, path, line: lineNumber, column }
}

/** The cause chain under one top-level diagnostic, as nested records. */
function parseCauses(block) {
    const roots = []
    const stack = []
    for (const line of block.split('\n')) {
        const cause = parseCauseLine(line)
        if (cause === null) continue
        while (stack.length > 0 && stack[stack.length - 1].indent >= cause.indent) {
            stack.pop()
        }
        if (stack.length > 0) {
            stack[stack.length - 1].cause.cause = cause
        } else {
            roots.push(cause)
        }
        stack.push({ indent: cause.indent, cause })
    }
    return roots
}

/** The names in a diagnostic's cause chain, outermost cause first. */
export function diagnosticCauseNames(diagnostic) {
    const names = []
    for (let cause = diagnostic && diagnostic.cause; cause; cause = cause.cause) {
        if (cause.name) names.push(cause.name)
    }
    return names
}

/** Whether a diagnostic's cause chain, at any depth, contains `name`; the top-level name is not one. */
export function diagnosticHasCauseName(diagnostic, name) {
    return Boolean(name) && diagnosticCauseNames(diagnostic).includes(name)
}

export function parseDiagnostics(text) {
    const diagnostics = []
    const clean = applyNormalizers(text || '', ['strip_ansi', 'normalize_newlines', 'trim_trailing_space'])
    // A diagnostic that belongs to the run's configuration rather than to a line of the
    // program (a device named by --devices, for one) has no source position; the short format
    // writes `?` there. It is still a diagnostic: name and code can be asserted, and line and
    // column stay absent.
    //
    // The message of one diagnostic may run onto further lines, and the short format closes the
    // last of them with `(name=..., code=...)`: `SemanticDiag::NoMatchingFunction` writes the
    // overload list of a call to a function of the program that way. So it is the header that
    // starts a diagnostic and the block runs to the next header, where the suffix is read. A
    // message read this way is read whole; the suffix of a wrapped message can no longer be
    // taken for another diagnostic's, and one whose message stays on the header line reads
    // exactly as before.
    //
    // A top-level block may carry the cause chain as indented `caused by:` lines after its
    // suffix; they are read into nested `cause` records. Indentation gives the depth, and each
    // line starts with whitespace so it is not itself a top-level header.
    const header = /^(?:\([^)]+\))?(.*?):(\d+|\?):(\d+|\?): \[[^\]]+\]: /gm
    const starts = []
    let match
    while ((match = header.exec(clean)) !== null) {
        starts.push({
            path: match[1],
            line: match[2],
            column: match[3],
            begin: match.index,
            after: header.lastIndex,
        })
    }
    const suffix = /\(name=([^,]+), code=(0x[0-9A-Fa-f]+)\)/
    for (let i = 0; i < starts.length; ++i) {
        const end = i + 1 < starts.length ? starts[i + 1].begin : clean.length
        const block = clean.slice(starts[i].after, end)
        const closed = suffix.exec(block)
        if (closed === null) continue // a message with no name to assert (--diag-format text)
        const diagnostic = {
            path: starts[i].path,
            line: starts[i].line === '?' ? undefined : Number.parseInt(starts[i].line, 10),
            column: starts[i].column === '?' ? undefined : Number.parseInt(starts[i].column, 10),
            name: closed[1],
            code: closed[2],
        }
        const causes = parseCauses(block)
        if (causes.length > 0) {
            diagnostic.cause = causes[0]
        }
        diagnostics.push(diagnostic)
    }
    return diagnostics
}

function expandArgToken(token, scope) {
    const exact = String(token).match(/^\$\{([A-Za-z0-9_.-]+)\}$/)
    if (exact) {
        const value = scope[exact[1]]
        if (Array.isArray(value)) return value.flatMap((item) => expandArgToken(item, scope))
        if (value === undefined) throw new Error(`unknown variable ${exact[1]}`)
        return [String(value)]
    }
    return [String(token).replace(/\$\{([A-Za-z0-9_.-]+)\}/g, (_, name) => {
        if (!(name in scope)) throw new Error(`unknown variable ${name}`)
        const value = scope[name]
        if (Array.isArray(value)) throw new Error(`array variable ${name} must be used as a full token`)
        return String(value)
    })]
}

// Exported because the layer report (`scripts/tier-report.mjs`) has to know what a copy actually
// launches: two entries whose argument lists read the same can still resolve to different
// commands (`${backend}` is a pass list from `test/vars.toml`), and a report that compared the
// written words would call 3293 distinct runs 2233. One expansion, one answer.
export function expandArgs(args, scope) {
    const expanded = []
    for (const token of args || []) {
        expanded.push(...expandArgToken(token, scope))
    }
    return expanded
}

/**
 * Substitute `${name}` in an assertion string (the `expect_*` fields), so an expectation about a
 * path a program prints can name this test's scratch directory. Unknown names are errors, as in
 * `args`.
 */
export function expandTextTokens(text, scope) {
    return String(text).replace(/\$\{([A-Za-z0-9_.-]+)\}/g, (_, name) => {
        if (!(name in scope)) throw new Error(`unknown variable ${name}`)
        const value = scope[name]
        if (Array.isArray(value)) throw new Error(`array variable ${name} cannot be used in text`)
        return String(value)
    })
}

function formatDurationMs(valueMs, digits = 2) {
    if (Math.abs(valueMs) >= 1000) {
        return `${(valueMs / 1000).toFixed(digits)} s`
    }
    return `${valueMs.toFixed(digits)} ms`
}

function benchmarkSampleCount(benchmark) {
    if (Array.isArray(benchmark.samples_ms)) {
        return benchmark.samples_ms.length
    }
    if (Number.isInteger(benchmark.iterations) && benchmark.iterations >= 0) {
        return benchmark.iterations
    }
    return null
}

/**
 * The CPU reading of a test: the last JSON line its producer wrote on file descriptor 3 -- camel
 * itself where it reports its own time (src/tools/camel-cli/cpu_report.cpp), test/tools/child-cpu.mjs
 * where the runner wraps the command. A missing or unreadable reading is a reason the caller turns
 * into a failed margin -- a margin the runner cannot read has examined nothing -- and the reason
 * names the producer that was asked, so "no report" says which one stayed silent.
 */
function readCpuReport(text, producer) {
    const line = String(text || '')
        .split('\n')
        .map((entry) => entry.trim())
        .filter(Boolean)
        .pop()
    if (!line) {
        return { cpuMs: null, reason: `the runner got no CPU report from ${producer}` }
    }
    let report
    try {
        report = JSON.parse(line)
    } catch (error) {
        return { cpuMs: null, reason: `the CPU report is not JSON (${error.message})` }
    }
    if (!Number.isFinite(report.cpu_ms)) {
        return { cpuMs: null, reason: report.reading || 'the child reported no CPU figure' }
    }
    return { cpuMs: report.cpu_ms, reason: null }
}

/**
 * How a run ended, in words that are not `null`.
 *
 * `exitCode` is `null` when there is no exit code to report: the child was killed by the timeout,
 * a signal took it down, or it never started. Printing `got null` for all three reads as one thing
 * ("something odd"), and it was read as a timeout for two rounds while the process was in fact
 * dying of SIGSEGV in 0.03 s -- a crash looked at as a hang, in both directions of the diagnosis.
 * So the three shapes are named and kept apart:
 *
 *   got exit 1
 *   got signal SIGSEGV (rc=139, 0.03 s)      -- the shell's convention, 128 + the signal number
 *   got timeout after 30000 ms               -- only a real timeout says this
 *   could not start: <message>               -- the spawn failed; the process never existed
 */
function describeExit(result) {
    const where = result.errorMessage ? ` could not start: ${result.errorMessage}` : null
    if (where) return where.trim()
    if (result.timedOut) {
        const bound = typeof result.timeoutMs === 'number' ? ` after ${result.timeoutMs} ms` : ''
        return `timeout${bound}`
    }
    if (result.signal) {
        const number = os.constants && os.constants.signals ? os.constants.signals[result.signal] : undefined
        const rc = typeof number === 'number' ? `rc=${128 + number}, ` : ''
        return `signal ${result.signal} (${rc}${formatDurationMs(result.wallMs)})`
    }
    return `exit ${result.exitCode}`
}

/**
 * What an entry that says nothing about the exit code owes a child that did not end ordinarily, or
 * null when it did. A plan that writes `expect_exit` asks its own question and never reaches this;
 * an entry that writes nothing is asserting the ordinary end (`expect_exit = 0`), which is the
 * default the schema documents and `expectedSignalNumber` states in one sentence.
 *
 * The bound belongs to that question: a child the runner ended at its `timeout_ms` leaves no exit
 * code, and an exit code compared with nothing reads as the ordinary end. So the row would say the
 * case passed while the bound is what ended it -- a green no red can correct, because the margin
 * rule that asks about the bound runs only when nothing failed. The verdict names the end it was
 * (`describeExit` prints `timeout after N ms`), so the row carries the bound and its number.
 */
export function unsaidExitVerdict(result) {
    if (!result.timedOut && result.exitCode === 0) return null
    return (
        `exited ${describeExit(result)}, and this entry says nothing about the exit code: an entry ` +
        'expects the ordinary end of a process unless it writes `expect_exit`'
    )
}

/** The number a signal name stands for, as this platform numbers it; undefined for no signal. */
function signalNumberOf(name) {
    const signals = (os.constants && os.constants.signals) || {}
    if (typeof name !== 'string' || name.length === 0) return undefined
    return Object.prototype.hasOwnProperty.call(signals, name) ? signals[name] : undefined
}

// On Windows an abort can end the process with an exit status instead of a signal: the CRT's
// `abort()` exits 3, and a fast-fail stack-buffer-overrun abort exits 0xC0000409. A plan expecting
// SIGABRT therefore has to read these two statuses as the signal they stand for; an ordinary
// process exit 3 is still an exit on a POSIX host, where `windows` is false by default.
const WINDOWS_ABORT_EXIT_STATUSES = new Map([
    [3, 'SIGABRT'],
    [0xC0000409, 'SIGABRT'],
])

/**
 * The signal a result ended by, for the `expect_signal` assertion. A signal the host reported is
 * returned unchanged; when there is none and `windows` is true, the two abort exit statuses are
 * read as SIGABRT. A timeout or a process that never started has no signal to report.
 */
export function signalForExpectation(result, windows = IS_WINDOWS) {
    if (result.signal) return result.signal
    if (!windows || result.timedOut || result.errorMessage) return null
    return WINDOWS_ABORT_EXIT_STATUSES.get(result.exitCode) ?? null
}

/**
 * The signal a plan expects, as the number this platform numbers it by: `expect_signal = "ABRT"`,
 * `"SIGABRT"` and `6` are one expectation written three ways on POSIX. A number is this platform's
 * number and no other's -- Windows numbers SIGABRT 22, so `6` is refused there -- which is why the
 * name is the spelling a plan uses when it means one particular signal.
 *
 * There is no default and no boolean form. `expect_exit = 0` is the ordinary end of a process, so an
 * entry that says nothing is asserting it; a process that dies of a signal is not ordinary, and an
 * entry that expects one has to name it -- otherwise the entry says nothing a reader could check,
 * and a death by a *different* signal would pass it.
 */
function expectedSignalNumber(value, prefix = '') {
    const signals = (os.constants && os.constants.signals) || {}
    if (typeof value === 'number') {
        if (!Object.values(signals).includes(value)) {
            throw new PlanSchemaError(
                `${prefix}expect_signal: ${value} is not a signal number on this platform`
            )
        }
        return value
    }
    if (typeof value !== 'string' || value.trim().length === 0) {
        throw new PlanSchemaError(
            `${prefix}expect_signal must name a signal ("ABRT", "SIGABRT") or give the number this ` +
                `platform numbers it by, got ${JSON.stringify(value)}: a plan that expects a crash has ` +
                `to say which signal killed it`
        )
    }
    const written = value.trim().toUpperCase()
    const name = written.startsWith('SIG') ? written : `SIG${written}`
    const number = signalNumberOf(name)
    if (number === undefined) {
        throw new PlanSchemaError(
            `${prefix}expect_signal: '${value}' is not a signal this platform knows`
        )
    }
    return number
}

function formatMetric(result) {
    // A failed `--timeit` iteration reports the diagnosis, not a mean: the failure is the
    // test's result, so the status line carries no number.
    if (result.benchmark && Number.isFinite(result.benchmark.mean_ms)) {
        const samples = benchmarkSampleCount(result.benchmark)
        const sampleSuffix = samples === null ? '' : ` (n=${samples})`
        if (samples !== null && samples < 2) {
            return `${formatDurationMs(result.benchmark.mean_ms)}${sampleSuffix}`
        }
        return `${formatDurationMs(result.benchmark.mean_ms)} +/- ${formatDurationMs(result.benchmark.ci95_ms)}${sampleSuffix}`
    }
    if (typeof result.wallMs === 'number') {
        return formatDurationMs(result.wallMs)
    }
    return ''
}

/**
 * Whether this entry's line waits for a second attempt: it failed because its own bound took it.
 *
 * `timedOut` is `runProcess`'s own reading -- the child was killed at its `timeout_ms` -- and it is
 * the only shape a starved case produces, which is why it is the whole condition. A failure with an
 * exit code has already answered its question; a verification script's timeout is that script's
 * bound (it fails the case through `verifyFailureLines`), not the case's, and is left alone.
 *
 * A case whose only failures are "differs from its reference" is re-run when that reference timed
 * out: it was compared with what a killed process had written, and the reference is about to be read
 * again. It waits with the reference and runs after it, against the reading that decides.
 *
 * A marked known failure is not re-run: its red is already excused, and a second attempt would
 * answer a different question ("has the mark healed?") whose rule is `known_fail_ends_when`.
 */
function rerunCandidate(entry, options) {
    return timedOutOnce(entry, options) || comparedWithTimeout(entry, options)
}

function comparedWithTimeout(entry, options) {
    if (options.compileOnly || entry.test.__knownFail) return false
    const outcome = entry.outcome
    if (!outcome || outcome.status !== 'fail' || !outcome.result) return false
    if (outcome.result.comparisonOnly !== true) return false
    return entry.dependencies.some((reference) => timedOutOnce(reference, options))
}

function timedOutOnce(entry, options) {
    if (options.compileOnly) return false
    const outcome = entry.outcome
    if (!outcome || outcome.status !== 'fail' || !outcome.result) return false
    if (entry.test.__knownFail) return false
    // A marked known failure keeps its own rule (`known_fail_ends_when`) and is not re-run.
    return outcome.result.timedOut === true
}

/**
 * The host's load average in the shape `internal/tools/camel-remote.ps1` prints it, or null where
 * this host has no reading.
 *
 * A second attempt is a timing, and a timing means nothing without the load it was taken under: on
 * this project's build host the 1-minute load is 22-31 most of the day, and the same case has been
 * measured at 12.3 s CPU and at 80.6 s for the same work. So the line that reports the second
 * attempt states the load beside it, and where there is no reading it says so instead of printing
 * zeros -- `os.loadavg()` answers [0, 0, 0] on Windows, which is a reading of nothing dressed as a
 * reading of no load.
 */
function hostLoadReading() {
    try {
        const fields = fs.readFileSync('/proc/loadavg', 'utf8').trim().split(/\s+/).slice(0, 3).map(Number)
        if (fields.length === 3 && fields.every(Number.isFinite)) return fields
    } catch {
        // No /proc/loadavg on this host: the caller prints `load unreadable here`.
    }
    return null
}

function formatLoad(load) {
    if (load === null) return 'load unreadable here'
    return `load ${load.map((value) => value.toFixed(2)).join(' ')} (1m/5m/15m)`
}

/**
 * What a re-run case's one line says beyond its verdict: how the first attempt failed, and what the
 * second attempt did with twice the bound. Both facts stay on the line, because the point of
 * the mechanism is that a green reached this way is not the same reading as a green reached first
 * time -- and a failure reached this way is not the same as one that never got a second look.
 *
 * The first attempt's shape is read off the result rather than assumed to be a timeout: the bound
 * taking the child is not the only way a first attempt fails, and a line that called every first
 * attempt a timeout would be the one reading this runner must never produce.
 */
function rerunNote(status, result, load, first) {
    const opening = !first || first.timedOut === true
        ? 'timed out on the first pass'
        : first.comparisonOnly === true
          ? 'its reference timed out on the first pass'
          : 'failed on the first pass'
    if (status === 'pass') {
        return `${opening}, passed in ${formatDurationMs(result.wallMs)} on re-run (${formatLoad(load)})`
    }
    // The second attempt can end otherwise than by its bound, and each shape is said: a crash on
    // the second attempt is a failure like any other, and a line that called it a timeout would be
    // the one reading this runner must never produce.
    if (result.timedOut) return `${opening} and again on re-run (${formatLoad(load)})`
    if (result.signal) {
        return `${opening}, killed by ${result.signal} on re-run (${formatLoad(load)})`
    }
    return `${opening}, failed again on re-run (${formatLoad(load)})`
}

function printPlanHeader(plan) {
    const relativePath = path.relative(PLANS_ROOT, plan.__planPath).replace(/\\/g, '/')
    const showPath = relativePath.split('.')[0].replace(/\//g, '.')
    const planLabel = plan.desc || plan.id || '.'
    console.log('')
    console.log(`${COLORS.cyan}[PLAN]${COLORS.reset} ${showPath}: ${planLabel}${staleAllowedMark()}`)
}

/**
 * One verdict, printed, and handed back as the exact text that was printed. The return value is
 * what the transcript records (`test/tools/transcript.mjs`), so the console line and the recorded
 * line are one string and cannot drift; it comes back with the colours stripped, because a
 * transcript that carries escape sequences is a file only a terminal can count.
 */
function printStatusLine(status, name, metric = '') {
    const label = status === 'pass'
        ? `${COLORS.green}[PASS]${COLORS.reset}`
        : status === 'skip'
            ? `${COLORS.yellow}[SKIP]${COLORS.reset}`
            : status === 'xfail'
                ? `${COLORS.yellow}[XFAIL]${COLORS.reset}`
                : status === 'capped'
                        ? `${COLORS.yellow}[CAPPED]${COLORS.reset}`
                    : status === 'notcomparable'
                        // Yellow, with a tag of its own: the case was neither seen going wrong nor
                        // seen going right, and a reader who greps `[PASS]` must not find it -- nor
                        // one who greps `[FAIL]`. The sentence under the line says what was read and
                        // under what load (`printDetailLines`), and the tag is in `transcript.mjs`'s
                        // `CASE_LINE` so the transcript's own count holds it.
                        ? `${COLORS.yellow}[NOTCOMPARABLE]${COLORS.reset}`
                        // The case the compiler never let start, for the same reason and with the same
                        // shape: neither green nor red, a tag of its own so no grep reads it as either,
                        // and the library named on the line and in the sentence under it.
                        : status === 'notrun'
                            ? `${COLORS.yellow}[NOTRUN]${COLORS.reset}`
                            : `${COLORS.red}[FAIL]${COLORS.reset}`
    const left = `${label} ${name}`
    if (!metric) {
        console.log(left)
        return plainStatusLine(left)
    }
    const width = 78
    const spaces = ' '.repeat(Math.max(1, width - left.length - metric.length))
    const line = `${left}${spaces}${metric}`
    console.log(line)
    return plainStatusLine(line)
}

/** The console text without its colour, which is all a transcript holds. */
function plainStatusLine(line) {
    return line.replace(/\x1b\[[0-9;]*m/g, '')
}

/**
 * The plan file a `[[sweeps]]` copy's case was written in, as one detail line, or null for a test
 * the plan declares itself.
 *
 * A copy belongs to the plan that runs it -- `meta.json`'s `plan_path`, the log directory and the
 * cost reading are the sweeper's, and they are right to be: the sweeper is what started the run.
 * Its name carries the source plan too (`<sweep>:<source plan id>:<test>`), and that is where the
 * reader was left: the verdict line and the `[PLAN]` header above it name the sweeper, which holds
 * no such test. So a person who takes a red out of this run and opens the file it names finds
 * nothing to fix, and the file to open is the one that wrote the case. The plan file is the one
 * thing a name cannot carry -- the id is not the path, and a plan with no `id` gives a basename
 * that several plans share -- so it is printed here, under the verdict, in the shape the runner
 * already uses when a plan's *own* file is what is wrong (`[INFO] runner error: <plan file>: ...`).
 * Both readings then answer "which file does this red belong to", and they answer with different
 * files.
 *
 * Not printed for a passing copy: a green case sends nobody anywhere, and the fast layer's
 * sampled copies would each grow a second line for a puzzle no one is solving.
 */
function sweepSourceLine(test) {
    const source = test.__sweepSource
    if (!source) return null
    return `source plan: ${planLabel(source.plan_path)}`
}

function printDetailLines(lines) {
    for (const line of lines) {
        const shortKv = line.match(/^([^:]{1,24}):\s+(.+)$/)
        if (shortKv && shortKv[2].length <= 60) {
            console.log(`    ${COLORS.cyan}[INFO]${COLORS.reset} ${shortKv[1].padEnd(28)} ${shortKv[2]}`)
        } else {
            console.log(`    ${COLORS.cyan}[INFO]${COLORS.reset} ${line}`)
        }
    }
}

/**
 * A regular expression that matched nothing says so with the two things a reader needs to fix it or
 * to know it is a real defect: the pattern as it was written, and the head of the output it was
 * matched against. The head, not the tail: a shape assertion is about how the output opens, and the
 * tail is what `printFailedOutput` already shows. Twelve lines, the same bound that function uses.
 */
function printMatchDiagnostics(diagnostics) {
    const maxLines = 12
    const maxWidth = 240
    for (const entry of diagnostics || []) {
        const lines = String(entry.stdout).replace(/\n$/, '').split('\n')
        const shown = lines.slice(0, maxLines)
        console.log(`    ${COLORS.cyan}[match]${COLORS.reset} pattern /${entry.pattern}/ -- a legal regular expression that matched no line`)
        if (shown.length === 0 || (shown.length === 1 && shown[0] === '')) {
            console.log(`    ${COLORS.cyan}[stdout head]${COLORS.reset} (empty)`)
            continue
        }
        console.log(
            `    ${COLORS.cyan}[stdout head]${COLORS.reset} ${shown.length} of ${lines.length} line(s)` +
                (lines.length > shown.length ? ', the rest is in the output file above' : ''),
        )
        for (const line of shown) {
            const text = line.length > maxWidth ? `${line.slice(0, maxWidth)}...` : line
            console.log(`      ${text}`)
        }
    }
}

/**
 * The end of what a failed test wrote, for a log that is all there is to read (continuous
 * integration, where the files of test/results are not at hand): with CI or
 * CAMEL_TEST_SHOW_OUTPUT set, the last lines of standard output and standard error follow the
 * failure, line ends and control characters made visible.
 *
 * When the tail is shorter than what the test wrote, the line that cuts it says how much it cut
 * **and where the uncut text is** (`pointer`, the same line the caller printed above the tail). A
 * printer that cuts evidence in silence is worse than one that prints nothing: the second sends the
 * reader to the log, and the first lets them believe they have already read it. Measured on
 * `runner.backend_matrix` was red because the two lines naming the defect were 75 lines
 * above a tail that looked complete, and the elision line said `... 75 line(s) before` -- a count
 * with no destination.
 */
const SHOW_FAILED_OUTPUT = Boolean(process.env.CAMEL_TEST_SHOW_OUTPUT || process.env.CI)

function printFailedOutput(result, pointer) {
    if (!SHOW_FAILED_OUTPUT) return
    const maxLines = 12
    const maxWidth = 240
    // Two `(empty)` lines say the same thing twice, and a reader skimming them sees the shape of a
    // printer that lost its input rather than a run that said nothing. One sentence names the fact
    // the two lines only implied, and it keeps the pointer, which is where the uncut text is.
    if (!result.stdout && !result.stderr) {
        const where = pointer ? ` -- ${pointer}` : ''
        console.log(
            `    ${COLORS.cyan}[output]${COLORS.reset} both empty: the run produced no explanation${where}`,
        )
        return
    }
    for (const [name, text] of [['stdout', result.stdout], ['stderr', result.stderr]]) {
        if (!text) {
            console.log(`    ${COLORS.cyan}[${name}]${COLORS.reset} (empty)`)
            continue
        }
        const lines = text.replace(/\n$/, '').split('\n')
        const shown = lines.slice(-maxLines)
        if (lines.length > shown.length) {
            const where = pointer ? ` -- ${pointer}` : ''
            console.log(
                `    ${COLORS.cyan}[${name}]${COLORS.reset} omitted ${lines.length - shown.length} line(s) above${where}`,
            )
        }
        for (const line of shown) {
            const visible = line
                .replace(/\r/g, '\\r')
                .replace(/\x1b/g, '\\e')
                .replace(/[\x00-\x08\x0b-\x1f]/g, (c) => `\\x${c.charCodeAt(0).toString(16).padStart(2, '0')}`)
            const clipped = visible.length > maxWidth ? `${visible.slice(0, maxWidth)}...` : visible
            console.log(`    ${COLORS.cyan}[${name}]${COLORS.reset} ${clipped}`)
        }
    }
}

/**
 * Where a failed test's whole output is. The log keeps twelve lines of it (`printFailedOutput`,
 * and only under CI), which is enough to see the shape of a failure and not enough to read the
 * cause: twice a conclusion was drawn from a truncated fragment whose first line --
 * the one that said what happened -- was above the cut. The runner already writes every test's
 * stdout, stderr, merged output and meta.json into its run directory; this line is the pointer to
 * it, relative to the checkout so it reads the same on a build machine as here.
 */
function fullOutputLine(statusDir) {
    const relative = path.relative(REPO_ROOT, statusDir).split(path.sep).join('/')
    return `full output: ${relative}/ (stdout.txt, stderr.txt, output.txt, meta.json)`
}

/**
 * The commit, the binary and the tree a run's numbers belong to, on one line before them.
 *
 * Four rewrites in one night came from a correct number attributed to the wrong artifact: a stale
 * `refs/remotes` ("those commits are on no branch"), `build.ninja` read as `build-Release.ninja`, a
 * lane's readings filed as `develop`'s, and a `-NoBuild` run's hollow exit code read as a failure.
 * The numbers were right and their owner was not, so the run states its owner:
 *
 *   [provenance] tip <sha> | binary built <ISO> | tree <abs> | tier fast | jobs 8
 *
 * `tip` is `git rev-parse HEAD` **of this checkout** -- never a branch ref, which names another tree's
 * commit. A dirty tree prints `(dirty: N files)` and no sha: the sha names a commit, and what ran was
 * that commit plus edits nobody recorded. `binary built` is the executable's mtime, not the build
 * log's: "the build ran" is not "the binary is new" (a failed link, a stale out/latest and another
 * tree's artifacts all leave the log looking right).
 *
 * Cost is two `git` calls and one `stat` per run, paid once, at the summary where the numbers are.
 */
function readProvenance(options) {
    const sha = gitOutput(['rev-parse', 'HEAD'])
    // Untracked files are counted as dirty on purpose: a new case file or a new plan that the commit
    // does not carry is part of what ran, and `run.json`'s narrower count (tracked only) answers a
    // different question.
    const porcelain = gitOutput(['status', '--porcelain'])
    const dirty = porcelain === null ? 0 : porcelain.split('\n').filter((line) => line.trim() !== '').length
    let binaryBuilt = 'unknown'
    let binaryArtefact = null
    try {
        const binary = camelBinary(options)
        binaryBuilt = formatIsoTime(fs.statSync(binary).mtime)
        // The artefact itself, beside the time it was made: a stamp and an mtime can both agree with
        // this tree while the file is another build's (two runs share one checkout), and the hash is
        // what a reader can compare between two lines without trusting either.
        binaryArtefact = {
            name: path.basename(binary),
            mtime: binaryBuilt,
            hash: crypto.createHash('sha256').update(fs.readFileSync(binary)).digest('hex').slice(0, 12)
        }
    } catch {
        // A run that never started a camel program may have no binary (a plan of `tool = "node"`
        // cases, a tree that was never built): the field says `unknown` rather than inventing one.
    }
    return provenanceLine({
        sha: sha || null,
        dirty,
        binaryBuilt,
        binaryArtefact,
        tree: REPO_ROOT,
        tier: options.tier,
        jobs: options.jobs,
    })
}

/**
 * Which tree this run read, as the fields the record of a reading is made from
 * (`scripts/lib/read-record.mjs`), written to the git common directory so a merge of this very tree
 * need not read it again. A dirty checkout has no tree to
 * name and `--update-golden`, `--compile-only` and an empty selection judge nothing, so they write
 * none; `--entry` or a recorded case list (`--changed`) ran only some cases of the plans, which the
 * record states as `cases=narrowed`. Returns the record's fields, or null.
 */
function laneReadingRecord(options, outcome, start) {
    if (options.updateGolden || options.compileOnly || options.selectionEmpty) return null
    const { commit, tree, dirty } = start
    if (!commit || !tree || dirty === null) return null
    const changed = options.selectionCases !== null
    const planRoot = path.relative(REPO_ROOT, PLANS_ROOT)
    const targets = options.targets.length > 0 ? options.targets.map((one) => path.relative(REPO_ROOT, one)) : [planRoot]
    // Every red the run found, of every layer it read: a record that kept only the fast ones would
    // hide the slow reds the merge is about to compare (`scripts/merge-batch.mjs` splits the record's
    // rows by their `tier` and compares each with its own table). A row whose tier says nothing is
    // kept, because a red that cannot be placed must not be dropped.
    const redLayers = tierLayers(options.tier)
    const reds = outcome.timings
        .filter((row) => row.red !== false && (row.tier === undefined || redLayers.has(row.tier)))
        .map((row) => ({ plan: row.plan, test: row.test, plan_path: row.plan_path }))
    const summary = outcome.summary
    return {
        commit,
        tree,
        mode: process.env.CAMEL_READING_MODE === 'merge' ? 'merge' : changed ? 'changed' : 'named',
        base: changed || process.env.CAMEL_READING_MODE === 'merge' ? process.env.CAMEL_READING_BASE ?? '' : '',
        cases: changed || options.entries.length > 0 ? 'narrowed' : 'whole',
        plans: targets,
        backends: options.backends,
          // The sentence the reading prints as its header, `default (<name>)` / `all (because <path>
          // changed)` / `<list> (asked on the command line)`: in the record as well as on the line, so
          // `summary.json` says which back ends a reading named and why without the transcript.
          backendsWhy: backendsHeaderLine(options),
          // The names that actually ran, and how many: `backends=` above keeps its old meaning (absent =
          // every back end) and these two say the same thing in a form a reader can count, so a reading
          // that covered every declared copy and one the limit shortened do not read alike.
          backendsRead: summary.backendsRead ?? null,
          backendsCovered: summary.backendsCovered ?? null,
          // Which declared copies this reading did not read, and how many: `backends=` above names the
          // back ends that ran, and without these two a reader cannot tell a reading that covered every
          // declared copy from one that covered the ones the limit chose.
          backEndsNotSelected: summary.notSelected ?? 0,
          backEndsNotSelectedNames: summary.notSelectedNames ?? [],
        tier: options.tier,
        dirty,
        // The patch the run carried, when the checkout was not clean: what was measured is `commit` plus
        // this change, and the hash is what names the change. `camel-remote.ps1` sets it -- that side builds
        // the patch -- and it is absent for a run of a clean checkout, which is every run that has a tree.
        patch: process.env.CAMEL_PATCH_SHA256 || null,
        total: summary.pass + summary.fail + summary.skip + summary.xfail,
        pass: summary.pass,
        fail: summary.fail,
        reds
    }
}

/**
 * The commit, its tree and the number of uncommitted paths of the checkout, read when the run begins:
 * a run on a host patches the checkout and leaves untracked files as it goes, so what the tree was
 * is only known at the start. A start that is not clean is recorded as dirty and no reader uses it.
 */
function laneStartState() {
    const porcelain = gitOutput(['status', '--porcelain'])
    return {
        commit: gitOutput(['rev-parse', 'HEAD']),
        tree: gitOutput(['rev-parse', 'HEAD^{tree}']),
        dirty: porcelain === null ? null : porcelain.split(String.fromCharCode(10)).filter((line) => line.trim() !== '').length,
    }
}

function printProvenance(options) {
    console.log(`${COLORS.cyan}[provenance]${COLORS.reset} ${readProvenance(options)}${treeRestoredMark()}${staleAllowedMark()}`)
}

/**
 * The reading's header line for back ends: which copies this run names and why, in a vocabulary a
 * machine can check rather than in a sentence a reader has to interpret.
 *
 *   - `default (<name>)` -- no `--backends` was given and the selection named no widening: the run
 *     reads `default_backend` of test/vars.toml, the back end `std::run` takes when no pass is
 *     written;
 *   - `all (because <path> (<back end>) changed)` -- the selection of a change found a path
 *     that implements a back end, so its plan run reads every one. The sentence is the selection's
 *     own (`CAMEL_TEST_BACKENDS_WHY`, set by `test/runner.mjs`), not recomputed here from
 *     a different base: the run says what the selection said;
 *   - `<names> (asked on the command line)` -- the caller named them, and a caller's word is what the
 *     run reads.
 *
 * The third form the rule needs -- a plan declaring its own back ends, read as declared -- cannot be
 * known before the plans are loaded, so it is printed after the run (beside `[SUMMARY]`) from the
 * copies that actually ran; this line says what the run was told, that one says what it found.
 */
function backendsHeaderLine(options) {
    const fromSelection = process.env.CAMEL_TEST_BACKENDS_WHY
    const names = options.backends === null ? 'all' : Array.isArray(options.backends) ? options.backends.join(',') : String(options.backends ?? '')
    // The selection's sentence first: it is the one that names the change, and a run told its list by
    // the selection would otherwise be described as "asked on the command line", a sentence about
    // nobody.
    if (fromSelection) return fromSelection
    if (options.backendsAsked) return `${names} (asked on the command line)`
    return `default (${names})`
}

/**
 * What the run left in the checkout, on the line after `[SUMMARY]` and for the same reason the line
 * above it exists: a reading belongs to a tree, and a tree that this run just made dirty is the one
 * thing that makes the next `[provenance]` untrue. The heading is the whole check -- a run that
 * leaves a path behind fails, and the exit code says so -- and the detail under it names the path
 * and the test.
 *
 * Three lines and no fourth: `clean`, `FAIL`, and what was already there before the run started.
 * `not judged` is said out loud for the one run that cannot answer (`--update-golden` rewrites
 * tracked files on purpose), because a check that quietly turns itself off is the defect it exists
 * to catch. Everything the verdict rests on is in test/tools/tree-guard.mjs.
 */
function printTreeVerdict(verdict) {
    if (verdict.deferred) {
        // A nested run that printed nothing here would look like a run whose check had been removed;
        // it prints where the verdict went instead, because the reader of a nested run's output is
        // usually looking for the line and not finding it is how a deferral turns into a suspicion.
        console.log(
            `${COLORS.cyan}[TREE]${COLORS.reset} ${verdict.reason} (this run's window is inside ` +
                `that run's, so it is not a second reading of the same tree)`
        )
        return
    }
    if (!verdict.judged) {
        // `not judged` is said out loud for the one run that cannot answer (`--update-golden`
        // rewrites tracked files on purpose), because a check that quietly turns itself off is the
        // defect it exists to catch. A reading that failed -- `git` not there, a status that
        // returned non-zero -- is that defect, and it is red.
        const line = `[TREE] not judged: ${verdict.reason}`
        if (verdict.failed) console.error(`${COLORS.red}[FAIL]${COLORS.reset} ${line}`)
        else console.log(`${COLORS.yellow}[TREE]${COLORS.reset} ${line}`)
        return
    }
    const plural = (count, word) => `${count} ${word}${count === 1 ? '' : 's'}`
    const who = (item) => {
        if (item.at === null) return 'the watcher did not see it appear (attribution unavailable)'
        const at = `first seen ${(item.at / 1000).toFixed(1)} s into the run`
        if (item.running.length === 0) return `${at}, while no test was running`
        // Five names and a count: at `-Jobs 8` a handful is a reading, and the first version of this
        // line printed all of them -- one path written while 7,270 entries were "running" made a
        // 65 KB line that the terminal cut in half, so the diagnosis was unreadable exactly when it
        // was needed.
        const names = item.running.slice(0, 5).map(
            (run) => `${run.plan ? `${run.plan}/` : ''}${run.name}${run.case ? ` (${run.case})` : ''}`
        )
        const more = item.running.length > names.length ? `, and ${item.running.length - names.length} more` : ''
        return `${at}, while ${item.running.length === 1 ? 'this test was' : `${item.running.length} tests were`} running: ${names.join(', ')}${more}`
    }
    const listed = (item) => `${item.status.padEnd(2)} ${item.path}`
    // A path that appeared and went again has no status to print: `git status` does not list it, and
    // the only thing known about it is what it was when the watcher saw it.
    const goneAgain = (item) => `${item.path} -- ${who(item)}`
    if (verdict.failed) {
        console.error(
            `${COLORS.red}[FAIL]${COLORS.reset} [TREE] ${plural(verdict.appeared.length, 'path')} appeared under the ` +
                'checkout during this run: the run wrote outside test/results and tmp/test'
        )
        for (const item of verdict.appeared) {
            console.error(`    ${COLORS.red}[TREE]${COLORS.reset} ${listed(item)} -- ${who(item)}`)
        }
    } else {
        // "left nothing" and not "nothing appeared": a path that appeared and went again is said on
        // its own line below, and a green line that contradicted it would be the wrong reading.
        console.log(
            `${COLORS.cyan}[TREE]${COLORS.reset} clean: the run left nothing under the checkout ` +
                `(git status --porcelain --untracked-files=normal: ${verdict.beforeCount} before, ${verdict.afterCount} after, ` +
                `${verdict.watched} director${verdict.watched === 1 ? 'y' : 'ies'} watched)`
        )
    }
    if (verdict.preexisting.length > 0) {
        // Printed whatever the verdict: the paths a run before this one left are not this run's, but
        // they are somebody's, and dropping them from the report is how they become permanent.
        const shown = verdict.preexisting.slice(0, 12).join(', ')
        const more = verdict.preexisting.length > 12 ? `, and ${verdict.preexisting.length - 12} more` : ''
        console.log(
            `${COLORS.cyan}[TREE]${COLORS.reset} ${plural(verdict.preexisting.length, 'path')} were already ` +
                `uncommitted when this run started, not this run's: ${shown}${more}`
        )
    }
    if (verdict.transient.length > 0) {
        // Gone by the end of the run, so it is not a failure -- but a test that writes into the
        // checkout and removes it again is one cleanup call away from leaving it.
        const shown = verdict.transient.slice(0, 12).map(goneAgain).join(', ')
        const more = verdict.transient.length > 12 ? `, and ${verdict.transient.length - 12} more` : ''
        console.log(
            `${COLORS.yellow}[TREE]${COLORS.reset} ${plural(verdict.transient.length, 'path')} appeared in the ` +
                `checkout and were gone again by the end of the run: ${shown}${more}`
        )
    }
    if (verdict.failure || verdict.watched === 0) {
        // The watcher is the attribution and never the verdict, so a broken watcher costs the names
        // above and nothing else. Said out loud so that a report with no name in it says why --
        // `0 directories watched` is not a tree with nothing in it, it is a watcher that did not
        // start, and a line that printed it without comment would read as a clean run.
        const why = verdict.failure || 'the walk watched no directory at all'
        console.log(`${COLORS.yellow}[TREE]${COLORS.reset} the path watcher is incomplete (${why})`)
    }
}

/**
 * The `[CACHE]` line, in the same shape as the `[TREE]` one: what the run left in the install's
 * standard-library caches, with every changed file named.
 *
 * `nested` puts the line where the verdict went, and `not judged` says out loud why the guard
 * could not read an install (no stdlib beside a stand-in install) or failed to read one; a failed
 * reading is red. Everything the verdict rests on is in test/tools/install-cache-guard.mjs.
 */
function printCacheVerdict(verdict) {
    if (verdict.deferred) {
        console.log(`${COLORS.cyan}[CACHE]${COLORS.reset} ${verdict.reason}`)
        return
    }
    if (!verdict.judged) {
        const text = `not judged: ${verdict.reason}`
        if (verdict.failed) console.error(`${COLORS.red}[FAIL]${COLORS.reset} [CACHE] ${text}`)
        else console.log(`${COLORS.yellow}[CACHE]${COLORS.reset} ${text}`)
        return
    }
    const plural = (count, word, many = `${word}s`) => `${count} ${count === 1 ? word : many}`
    const clock = (ms) => new Date(ms).toTimeString().slice(0, 8)
    const short = (hash) => `${hash}`.slice(0, 12)
    if (verdict.failed) {
        console.error(
            `${COLORS.red}[FAIL]${COLORS.reset} [CACHE] the run wrote into the install's standard-library ` +
                `caches: ${plural(verdict.appeared.length, 'file')} appeared, ${verdict.changed.length} changed, ` +
                `${verdict.removed.length} removed, ${verdict.rewritten.length} rewritten with the same bytes, ` +
                `${plural(verdict.appearedDirs.length + verdict.removedDirs.length, '__cmc__ directory', '__cmc__ directories')} ` +
                `appeared or went (a test that starts camel itself must pass it its own --cache-dir)`
        )
        for (const item of verdict.appeared) {
            console.error(
                `    ${COLORS.red}[CACHE]${COLORS.reset} + ${item.path} (${plural(item.size, 'byte')}, written ${clock(item.mtimeMs)})`
            )
        }
        for (const item of verdict.changed) {
            console.error(
                `    ${COLORS.red}[CACHE]${COLORS.reset} ~ ${item.path} (${item.beforeSize} -> ${item.afterSize} bytes, ` +
                    `${short(item.beforeSha256)} -> ${short(item.afterSha256)}, written ${clock(item.mtimeMs)})`
            )
        }
        for (const item of verdict.removed) {
            console.error(`    ${COLORS.red}[CACHE]${COLORS.reset} - ${item.path} (${plural(item.size, 'byte')})`)
        }
        for (const item of verdict.rewritten) {
            console.error(
                `    ${COLORS.red}[CACHE]${COLORS.reset} = ${item.path} (same ${plural(item.size, 'byte')}, rewritten ${clock(item.mtimeMs)})`
            )
        }
        for (const rel of verdict.appearedDirs) {
            console.error(`    ${COLORS.red}[CACHE]${COLORS.reset} + ${rel}/ (directory appeared)`)
        }
        for (const rel of verdict.removedDirs) {
            console.error(`    ${COLORS.red}[CACHE]${COLORS.reset} - ${rel}/ (directory went)`)
        }
        return
    }
    console.log(
        `${COLORS.cyan}[CACHE]${COLORS.reset} clean: the install's standard-library caches are byte for byte ` +
            `what they were before the run (${plural(verdict.beforeCount, 'file')} under ` +
            `${plural(verdict.dirs.length, '__cmc__ directory', '__cmc__ directories')}, 0 changed)`
    )
}

/**
 * The name `--list-known` prints for one test: its plan id in front of the case name. A case name is
 * unique inside its plan and nowhere else -- `backends` appends the back end, a `[[sweeps]]` entry
 * copies another plan's names wholesale -- so the plan travels in the name. It is the same
 * `<plan id>/<name>` pair the runner already keys dependency results by (`byPlanName`), and the part
 * after the last `/` is exactly the name the `[XFAIL]` line prints.
 */
function listedName(plan, test) {
    const planId = test.__planId || plan.id || path.basename(plan.__planPath, '.plan.toml')
    return `${planId}/${test.name}`
}

/**
 * The verdicts, added: the number `[SUMMARY] total:` prints, and the number the transcript
 * has to hold. One function so the line a reader reads and the number the check compares cannot be
 * two different sums.
 */
function summaryTotal(summary) {
    return (
        summary.pass +
        summary.fail +
        summary.skip +
        summary.xfail +
        (summary.capped || 0) +
        (summary.notcomparable || 0) +
        // The cases a broken library left unasked: a verdict with a line of its own in the transcript,
        // so the count the summary is checked against holds them like every other case line.
        (summary.notrun || 0)
    )
}

/**
 * Wait until everything already written to `stream` has left the process.
 *
 * `process.stdout` is a pipe on a host run, and there the write is asynchronous: `process.exit`
 * ends the process with whatever is still queued, and the tail of the run's own output goes with
 * it. Measured over three runs of one base: every one of them printed `total: 9159` and
 * every one of them printed its 9159 case lines over the minutes it ran, while the `--list-known`
 * block -- the only thing printed in one tight loop, immediately before the exit -- arrived with
 * 9159 rows, 5265 rows and 1239 rows, the fewest from the slowest run. One empty write whose
 * callback fires when the queue is empty is the whole fix; it costs a tick and no output.
 */
function flushStream(stream) {
    return new Promise((resolve) => {
        try {
            stream.write('', () => resolve())
        } catch {
            resolve()
        }
    })
}

async function flushOutput() {
    await Promise.all([flushStream(process.stdout), flushStream(process.stderr)])
}

/**
 * How many of a merge reading's reds the tables that measure their layer list, and how many they do
 * not: `fail: 10 (known: 10, new: 0)`. A merge reads two layers, and the number `fail:` folds
 * together is two facts: a known red of the slow layer was there before the branch and is not this
 * branch's, and a red outside the table is new. The criterion is `new: 0`, and the tables are named
 * beside the counts, because "known" is only as good as the table it was read from.
 *
 * A red of a table that lists it for an environment entry is known only when the reading that table
 * came from was measured inside that entry's window: outside it the claim has come off and the red is
 * new. The claim and the window are rows of the newest cards table and the instant is the baseline
 * record's `measured_at` -- the two readers `read-record` uses, because a count judged by one reader
 * and a record by another would disagree about the same red. A claim that cannot be judged is not
 * known: the count says `refused` and the red is new.
 *
 * Only a merge reading (`CAMEL_READING_MODE=merge`, set by whoever reads a merge's two layers)
 * prints it: a single-layer run's summary keeps exactly the shape it had.
 */
export function mergeReadingKnownCounts(options, outcome) {
    if (process.env.CAMEL_READING_MODE !== 'merge') return null
    // The tree whose tables are read: this checkout, or the tree the caller names (`options.root`), so
    // the judgement can be asked about a small tree instead of this one.
    const root = options.root ?? REPO_ROOT
    const reds = outcome.timings.filter((row) => row.red !== false)
    const promotion = newestPromotionTable(root)
    const fastKnown = promotion ? parseRedTable(promotion.text) : new Set()
    const plans = options.targets.map((one) => path.relative(root, path.resolve(REPO_ROOT, one)))
    const table = slowRedTable(root, { planIds: planIdsOf(root, plans) })
    const slowKnown = table.keys ?? new Set()
    const cards = cardsTable(root)
    // The claims are the cards table's; the windows are the selection data's own file, read with
    // the same reader the hook's record uses, so a count and a record cannot disagree about a red.
    const windowed = cards.claims.size > 0 ? environmentWindowsAt(root, cards) : { windows: new Map(), problems: [] }
    let environment = null
    let refused = [...cards.problems, ...windowed.problems].join('; ')
    if (!refused && cards.claims.size > 0 && promotion) {
        try {
            const record = JSON.parse(fs.readFileSync(path.join(root, 'internal', 'reports', promotion.record), 'utf8'))
            environment = { windows: windowed.windows, claims: cards.claims, measuredAt: measuredAtOf(record) }
        } catch (error) {
            refused = error.message
        }
    }
    let known = 0
    let fresh = 0
    let detached = 0
    for (const row of reds) {
        let state = 'unknown'
        try {
            state = verdictOf(row, { known: row.tier === 'slow' ? slowKnown : fastKnown, environment }).state
        } catch (error) {
            refused = refused || error.message
        }
        if (state === 'known') known += 1
        else fresh += 1
        if (state === 'detached') detached += 1
    }
    return {
        known,
        new: fresh,
        detached,
        refused: refused || null,
        fast: promotion ? promotion.name : null,
        slow: table.name ?? null,
        slowMissing: table.missing ?? null,
    }
}

/**
 * The reds of a narrowed reading (`--changed`) that a promotion would call new, one line each: no
 * published table lists them and no card statement still answers for them. The judgement is the
 * promotion's own (`knownByCardOf`, `standingCards`), because a branch that reads its reds by another
 * rule lands them as known and the promotion then refuses the tree. A statement the baseline has used
 * up is named beside its red: the row is still in the table, and a reader who finds it there would
 * take the red for owned. A red the table lists as standing on integration already (`# blocks`) is
 * said apart, with its card: the promotion refuses it too, but this branch did not bring it.
 *
 * Only the layer a promotion reads is judged, so a slow red is left out. `runGit` reads the card table
 * as it stood at the baseline; a checkout that does not hold that commit cannot tell a used-up
 * statement from a standing one, and the closing line says so.
 */
export function newRedLines(reds, { root = REPO_ROOT, runGit = null, isBackEnd = isBackEndName } = {}) {
    const git = runGit ?? ((args) => {
        const done = spawnSync('git', args, { cwd: root, encoding: 'utf8', maxBuffer: 64 * 1024 * 1024 })
        return done.status === 0 ? done.stdout : null
    })
    const promotion = newestPromotionTable(root)
    if (!promotion) return ['[NEW] not judged: this tree holds no published promotion table']
    const names = parseRedTable(promotion.text)
    const unlisted = reds
        .filter((row) => row.tier !== 'slow')
        .map((row) => `${row.plan}\t${row.test}`)
        .filter((key) => !names.has(key))
        .sort()
    const reports = 'internal/reports'
    const now = cardTableOn(git, 'HEAD', reports)
    const rows = now.status === 'ok' ? now.rows : []
    let tip = null
    try {
        tip = JSON.parse(fs.readFileSync(path.join(root, reports, promotion.record), 'utf8')).tip ?? null
    } catch {
        tip = null
    }
    const before = tip ? cardTableOn(git, tip, reports) : null
    const { standing, spent } = standingCards(rows, {
        baselineReds: names,
        rowsAtBaseline: before?.status === 'ok' ? before.rows : null,
        isBackEnd,
    })
    const { newReds, knownByCard } = knownByCardOf(unlisted, cardsByCase(standing, isBackEnd), isBackEnd)
    const { newReds: brought, knownByCard: held } = knownByCardOf(newReds, cardsByCase(now.status === 'ok' ? now.blocks : [], isBackEnd), isBackEnd)
    const usedUp = new Map(knownByCardOf(newReds, cardsByCase(spent, isBackEnd), isBackEnd).knownByCard.map((row) => [row.case, row.card]))
    const lines = held.map((row) => `[HELD] ${row.case} (on integration already, ${row.card})`)
    for (const key of brought) {
        const name = key.replace('\t', ' ')
        const card = usedUp.get(name)
        lines.push(`[NEW] ${name}${card ? ` (the statement of ${card} is used up: the baseline read this case green)` : ''}`)
    }
    lines.push(
        `[NEW] ${brought.length} new red(s) against promotion ${promotion.n}, ${knownByCard.length} more owned by a standing card${held.length > 0 ? `, ${held.length} more on integration already` : ''}: ` +
            'a promotion refuses each new one until the code or the expectation is fixed, or the card table names it' +
            (now.status === 'ok' && before?.status !== 'ok' ? '; the card table at the baseline could not be read, so used-up statements were taken as standing' : '') +
            (now.status === 'ok' ? '' : `; no card table was read (${now.status})`),
    )
    return lines
}

function printRunSummary(summary, transcript, knownCounts = null) {
    const total = summaryTotal(summary)
    const skipped = summary.skip > 0 ? `, skip: ${summary.skip}` : ''
    // A library that did not compile before the run started, and the cases it left unasked: two numbers
    // beside `fail` and not inside it, because a broken library is one red and N cases that never
    // measured anything. Printed only when one happened, so a run whose libraries all compile keeps the
    // shape it had -- the same rule every other optional field on this line follows.
    const libraryReds = Array.isArray(summary.libraryReds) ? summary.libraryReds : []
    const libraries =
        libraryReds.length > 0
            ? `, library: ${libraryReds.length} not compiling (${libraryReds.map((row) => row.library).join(', ')})`
            : ''
    const notRun = (summary.notrun || 0) > 0 ? `, not run: ${summary.notrun}` : ''
    // The part of `skip` that is the build's: an entry that declares which builds it is worth running
    // on (`build = [...]`) is skipped on any other build, with its reason. Printed beside `skip` and
    // only when there are some, so a green run's summary keeps the shape it had. It is a breakdown of
    // `skip`, not a fourth verdict, and `total` counts each of those cases once.
    const skippedByBuild = (summary.skippedByBuild || 0) > 0 ? `, skipped by build: ${summary.skippedByBuild}` : ''
    // The cases the test-time cap (`TEST_CAP_MINUTES`) stopped: they measured nothing, so they are
    // neither red nor a pass, and a truncated reading without this number has the same shape -- and
    // nearly the same `total` -- as a complete one. Its own field on the summary line, where a reader
    // and a merge seat look first, rather than a block below it that they have to notice.
    const capped = summary.capReached === true ? `, capped: ${summary.capped} not run` : ''
    // The back end copies this run did not read because the limit did not choose them: their own
    // number, beside `skip` and never inside `pass`. `skip` counts cases that ran and were skipped;
    // these never ran at all, and a reader who saw neither number would take a short reading for a
    // complete one.
    const notSelected =
        summary.notSelected > 0
            ? `, back end not selected: ${summary.notSelected}${summary.notSelectedNames?.length ? ` (${summary.notSelectedNames.join(',')})` : ''}`
            : ''
    // Cases that never started for want of a token. Printed only when there are some, and never inside
    // `pass` or `fail`: the reading of these cases is absent, and the run exits 2 for it.
    // The entries that declare back ends and were asked for a set that names none of them: they ran
    // as written (`expandBackends`), so they are neither a pass of the asked-for back end nor a
    // `back end not selected`. Its own number, printed only when there are some, so a green run's
    // summary keeps exactly the shape it had.
    const ranAsWritten =
        summary.ranAsWrittenOutsideAsked > 0
            ? `, ran as written, outside the back ends asked for: ${summary.ranAsWrittenOutsideAsked}${summary.ranAsWrittenOutsideAskedNames?.length ? ` (${summary.ranAsWrittenOutsideAskedNames.join(',')})` : ''}`
            : ''
    const known = summary.xfail > 0 ? `, known failures: ${summary.xfail}` : ''
    // The third answer, and its own field: a case whose reading the host's scheduling made unreadable
    // (a margin below four times the work while the host carried more work than it has cores,
    // `loadClassOf`). Printed only when there are some, so a green run's summary keeps its shape --
    // and never inside `pass` or `fail`: this case was neither seen going right nor seen going wrong.
    // Its names are a roster under the summary (`printNotComparableRoster`), not part of this line.
    const notComparable = summary.notcomparable > 0 ? `, not comparable: ${summary.notcomparable}` : ''
    // The two ways a failing run ends without an exit code, counted apart. They are printed only
    // when one happened, so a green run's summary keeps its shape -- and a red one says which of
    // the two it was without the reader having to look at the individual failures.
    //
    // `timed out` is the cases that were still red on a timeout when the runner stopped asking: it is
    // a part of `fail`, and its own count never includes a case the second attempt answered another
    // way. The batch it is a part of is the one given a second attempt (`re-run`, three fields to the
    // right), so the number says which batch it is out of -- two numbers about timeouts on one line,
    // four characters apart, and a reader with nothing saying how they relate reads them as a
    // disagreement.
    const timedOut =
        summary.timedOut > 0
            ? `, timed out: ${summary.timedOut}${summary.rerunTimedOut > 0 ? ` (of ${summary.rerunTimedOut} first-pass timeouts)` : ''}`
            : ''
    const crashed = summary.crashed > 0 ? `, killed by a signal: ${summary.crashed}` : ''
    // The states a second attempt was given, as its own two fields and never inside `pass`:
    // `pass` answers "how many cases are green", and a case that passed on its second attempt IS
    // green -- the gate compares a case by its name, and that name is green -- so it is counted
    // there once, not twice. `re-run` answers "how many cases were given a second attempt" and
    // `re-run passed` how many of those came back green. Merging the pair into `pass` would hide
    // first-attempt timeouts behind a clean number; merging them into `timed out` would give that
    // field two meanings (today it counts the failures whose exit code the bound took), which is
    // exactly the two-facts-one-number shape this runner keeps out of its records.
    const rerun = summary.rerun > 0
        ? `, re-run: ${summary.rerun}, re-run passed: ${summary.rerunPassed}`
        : ''
    console.log('')
    // A merge reading says which of its reds are known, and against which tables: the criterion is
    // `new: 0`, not `fail: 0` (a known red of a layer this branch never touched is not this branch's).
    // A red that came off an environment entry's window is a new red and is counted on its own line,
    // because "the table lists it" and "the table denies it" are different readings of the same row.
    const against = knownCounts
        ? ` (known: ${knownCounts.known}, new: ${knownCounts.new}` +
          (knownCounts.detached > 0 ? `, off an environment entry: ${knownCounts.detached}` : '') +
          (knownCounts.refused ? `, refused: ${knownCounts.refused}` : '') +
          `; tables: ${knownCounts.fast ?? 'no promotion table'} + ${knownCounts.slow ?? `no all-layer table (${knownCounts.slowMissing})`})`
        : ''
    const line =
        `${COLORS.cyan}[SUMMARY]${COLORS.reset} total: ${total}, pass: ${summary.pass}, fail: ${summary.fail}${against}` +
        `${skipped}${skippedByBuild}${capped}${notSelected}${ranAsWritten}${known}${notComparable}${timedOut}${crashed}${rerun}${libraries}${notRun}${staleAllowedMark()}`
    console.log(line)
    // The same line, without its colour, closes the transcript: the file then states the total its
    // own lines were counted under, so a reader of the file alone -- `transcript.mjs --check` -- can
    // check it without being told the number by whoever fetched it, and a file cut before this line
    // is refused for saying no total rather than read as a run of whatever it still holds.
    if (transcript) transcript.summaryLine(plainStatusLine(line))
}

/**
 * What ends each red the gate accepted, one line per known failure, printed after the tree verdict.
 *
 * A known failure is a red the run lets through, and `known failures: 41` says how many there are
 * and nothing about any of them: which case, and what would end it. `known_fail_ends_when` is the
 * field that answers the second question, and until this printed it the only reader was the person
 * who opened the plan file -- the same shape this project already called worse than no mark at all
 * (the owner had it, and printing it is why the `[XFAIL]` line carries `known_fail_owner`).
 *
 * `(no end condition)` in red is the reading this exists to expose: a red nobody has said how to
 * end. The closing count is the metric -- how many of the run's known failures are of that kind --
 * so a run whose marks are all pinned reads `0 of 41`, and a run that adds a mark without an end
 * sentence moves that number instead of hiding inside a total.
 *
 * Position: after `printTreeVerdict`, because `[provenance]` then `[SUMMARY]` then what the run left
 * in the checkout are three lines whose order is pinned (test/cases/repo/tools/provenance.mjs), and a
 * block inserted between them would be a fourth reading of the same run claiming a place in it.
 */
function printKnownRoster(summary) {
    const rows = summary.knownRows || []
    if (rows.length === 0) return
    const missing = rows.filter((row) => !row.endsWhen).length
    for (const row of rows) {
        const ends = row.endsWhen ? describeEndCondition(row.endsWhen) : `${COLORS.red}(no end condition)${COLORS.reset}`
        console.log(`${COLORS.cyan}[KNOWN]${COLORS.reset} ${row.name}: ${ends}`)
    }
    console.log(
        `${COLORS.cyan}[KNOWN]${COLORS.reset} ${missing} of ${rows.length} known failure(s) ` +
            'carry no known_fail_ends_when'
    )
}

/**
 * What the test-time cap kept from running, under its own heading: counts per plan, then every case
 * name. These cases are listed apart and never counted as passed; the run's verdict comes from the
 * cases that ran.
 */
export function capRosterLines(summary) {
    if (!summary.capReached && !(summary.capped > 0)) return []
    const rows = summary.cappedRows || []
    const lines = [`[CAP] ${capLabel(summary.capLimitMs)}: not run (${rows.length} case(s))`]
    const byPlan = new Map()
    for (const row of rows) byPlan.set(row.plan, [...(byPlan.get(row.plan) || []), row.name])
    for (const [plan, names] of byPlan) {
        lines.push(`  ${plan}: ${names.length} not run`)
        for (const name of names) lines.push(`    ${name}`)
    }
    return lines
}

function printCapRoster(summary) {
    for (const line of capRosterLines(summary)) console.log(line)
}

/**
 * The names the host's scheduling left unread, one line each, with the figures that decided it.
 *
 * `not comparable: 3` in the summary says three cases were neither green nor red and nothing about
 * which: the next quiet reading has to know which names to judge, and a count alone would send it
 * over the whole layer. `[INFO]` and not a status tag, for the same reason the rosters beside this
 * one use it -- the case's own verdict line above the summary carries the tag, and a second line starting
 * with one would be a second verdict for one case to every `^\[(PASS|FAIL|...)\]` reader.
 */
function printNotComparableRoster(summary) {
    for (const row of summary.notComparableRows || []) {
        const window =
            row.load1 === null || row.nproc === null
                ? 'the host reported no load figure or no core count'
                : `load ${Number(row.load1).toFixed(2)} of ${row.nproc} cores` +
                  (row.availableCores === null ? '' : `, ${row.availableCores} available to this run`)
        console.log(`${COLORS.cyan}[INFO]${COLORS.reset} not comparable: ${row.name} (${window}) -- not a pass, not a red`)
    }
}

/**
 * The cases whose own CPU time crossed the margin line, one line each, with the figure and the line
 * it was read against. They are passes: this layer decides whether a program answered right, and the
 * reading is recorded so a run still says how far from the line each case was (`cpu_ms`,
 * `cpu_limit_ms`, `cpu_margin_x` in `summary.json`, `timeoutMarginVerdict`). `[INFO]` for the reason
 * the roster above uses it -- a second line with a status tag would be a second verdict for one case.
 */
function printMarginOverLineRoster(summary) {
    for (const row of summary.marginOverLineRows || []) {
        console.log(`${COLORS.cyan}[INFO]${COLORS.reset} over the margin line: ${row.name} -- ${row.sentence}`)
    }
}

/**
 * The gate's three numbers, one line. A run that names the build it just paid for (the remote
 * helper exports CAMEL_GATE_BUILD_SECONDS) prints build + test = total; a run that built nothing
 * (a local plan run, or the -NoBuild path, which exports 0) prints build 0.0 s. The format is
 * pinned by test/tools/selftest/run.mjs, so a regression in the split is red, not a missing line.
 */
function gateSplit(testWallMs) {
    const raw = Number(process.env.CAMEL_GATE_BUILD_SECONDS || 0)
    const buildSeconds = Number.isFinite(raw) && raw > 0 ? raw : 0
    const testSeconds = testWallMs / 1000
    return { buildSeconds, testSeconds, totalSeconds: buildSeconds + testSeconds }
}

function formatGateSplit(split) {
    return `${COLORS.cyan}[SPLIT]${COLORS.reset} build ${split.buildSeconds.toFixed(1)} s, test ${split.testSeconds.toFixed(1)} s, total ${split.totalSeconds.toFixed(1)} s`
}

/**
 * Hide the machine's CUDA devices from a Python child that did not ask for them. Called before a
 * test's own `envs` are applied, so a value the test writes itself still wins; the rule and the
 * evidence behind it are in test/tools/cuda-visibility.mjs.
 */
function hideCudaDevicesFrom(env, test) {
    if (hidesCudaDevices(test)) env[CUDA_VISIBLE_DEVICES] = CUDA_HIDDEN
    return env
}

/**
 * Give a child the one card this test was chosen to run on. Called before a test's own `envs`, so a
 * test that names the variable itself keeps its value, and after `hideCudaDevicesFrom`, so a test
 * that asked for a card is not left with an empty list. `CUDA_DEVICE_ORDER` travels with it because
 * the ordinal is `nvidia-smi`'s: CUDA orders devices fastest-first by default, which is not the
 * order the number came from on a host whose cards differ.
 */
function applyCudaDevice(env, test) {
    if (!test.__cudaDevice) return env
    env[CUDA_DEVICE_ORDER] = PCI_BUS_ID
    env[CUDA_VISIBLE_DEVICES] = String(test.__cudaDevice.ordinal)
    return env
}

function reportGpuLockWait(holder) {
    const who = holder
        ? `${holder.case} (runner pid ${holder.pid})`
        : 'its holder did not leave a name'
    console.error(`${COLORS.yellow}[GPU]${COLORS.reset} waiting for the machine's GPU case lock: ${who}`)
}

/** A test the runner knows uses a card: one it chooses for, or one whose precondition asks the host. */
function usesGpuCaseLock(test) {
    if (test.cuda_free_device === true || test.cuda_devices === true) return true
    return (
        Array.isArray(test.skip_unless) &&
        test.skip_unless.some((word) => typeof word === 'string' && word.includes('have-cuda-device'))
    )
}

/**
 * Whether a driver out-of-memory on this test may be retried once on another card. Only a card the
 * runner chose can be changed: a test that names its own `CUDA_VISIBLE_DEVICES` has made the
 * decision, and its failure is its own, as it always was.
 */
function mayRetryGpuOom(test) {
    return test.cuda_free_device === true && declaredVisibility(test) === null
}

function rememberCudaDevice(test, chosen) {
    test.__cudaDevice = {
        ordinal: chosen.ordinal,
        uuid: chosen.uuid,
        usedMib: chosen.usedMiB,
        totalMib: chosen.totalMiB
    }
}

/**
 * The driver's out-of-memory, not every out-of-memory in the test's output. These are the words the
 * CUDA runtime and the Python bindings use when a card refuses a context or an allocation; a VM or
 * compiler running out of host memory (`FastVM compile ran out of memory`) is a host failure and
 * stays red. Only the test's own streams are read, before any verification script: a verifier that
 * quotes an expected message is not the case's card running dry.
 */
const GPU_DRIVER_OOM_PATTERNS = [
    /CUDA_ERROR_OUT_OF_MEMORY/i,
    /CUDA out of memory/i,
    /CUDA error:\s*out of memory/i,
    /cudaErrorMemoryAllocation/i,
    /CUDA device \d+ has no free memory for a context/i,
    /out of memory allocating device memory/i
]

function driverOutOfMemoryOf(result) {
    if (!result || result.status !== 'fail' || result.timedOut === true || result.signal) return false
    const text = `${result.stdout || ''}\n${result.stderr || ''}`
    return GPU_DRIVER_OOM_PATTERNS.some((pattern) => pattern.test(text))
}

const GPU_OOM_WAIT_MS = 2000

function gpuOomWaitMs(env = process.env) {
    const asked = env.CAMEL_TEST_GPU_OOM_WAIT_MS
    if (asked !== undefined && asked !== '') {
        const value = Number(asked)
        if (Number.isFinite(value) && value >= 0) return Math.floor(value)
    }
    return GPU_OOM_WAIT_MS
}

function waitGpuOomMs(ms) {
    return new Promise((resolve) => setTimeout(resolve, ms))
}

/**
 * Pick the card a `cuda_free_device = true` test runs on, once, before anything of its test starts.
 * Returns the reason to skip, or null when the test may run -- with a card, or with no card to give
 * it. A test that writes `CUDA_VISIBLE_DEVICES` itself has made the decision and is left alone,
 * by the same rule that keeps the runner from overruling a `cuda_devices` test's environment.
 *
 * The three answers of the host are kept apart on purpose (`test/tools/free-device.mjs`): cards
 * that are all occupied skip the test with their numbers named, a card that is idle is handed to
 * the child, and a host that lists no card at all leaves the test to run as it always did. Only
 * the middle-of-those-negative case is a skip. A driver out-of-memory after a chosen card is not a
 * skip either: the case gets one retry on the card with the most room left except the one that
 * refused it, and only when no other card has room is it reported as not run.
 */
async function selectCudaDeviceFor(test, { excludeOrdinal = null } = {}) {
    if (test.cuda_free_device !== true || test.__cudaDevice) return null
    if (declaredVisibility(test) !== null) return null
    const chosen = await chooseFreeDevice({ excludeOrdinal })
    if (chosen.kind === 'device') {
        rememberCudaDevice(test, chosen)
        return null
    }
    if (chosen.kind === 'busy') return chosen.reason
    return null
}

/**
 * A test's precondition: `skip_unless` is a command (same variable expansion as `args`) run from
 * the repository root before the test. A non-zero exit skips the test, reporting the command's
 * output as the reason; the test is then neither passed nor failed. Use it only for conditions
 * outside the code under test, such as network access for a dataset download.
 *
 * The probe is a static question about the host. It takes no card from the device selection (that
 * happens after it, for a test that passed it) and it has a time limit of its own,
 * `skip_unless_timeout_ms`. Returns null when the test may run, `{ skip }` with the reason when the
 * probe answered no, and `{ fail }` with the message when the probe did not answer within its
 * limit: a probe that never returns is a defect of the entry, not a fact about the host.
 */
/**
 * The environment a `skip_unless` probe starts with: the runner's own, the test's scratch directory, and
 * `CAMEL_HOME` set to the install this run measures. A probe that asks about the build (does this
 * `std::jit` generate native code) must ask about the build the cases will run on, so it is given the
 * place of that build instead of the default one (`out/latest` of the tree), which `--camel` can
 * make a different build.
 */
export function preconditionEnv(options, scratch, base = process.env) {
    return { ...base, CAMEL_TEST_TMPDIR: scratch, CAMEL_HOME: camelInstall(options) }
}

/**
 * Whether an entry takes a place at the front of the slot queue: a test that waits for another test's
 * result, and a test whose probe has just come back. The cases without a probe are all queued when the run
 * starts; a case that came back from its probe behind them would wait for every one of them and hold up the
 * in-order printer, which looks like a run that hung. A case that takes the machine's GPU case lock holds
 * it by the time it asks for a slot, so queueing in order would keep the GPU cases of every other run on
 * the host waiting for this run's whole queue.
 */
export function slotPriority(entry) {
    const wantsProbe = Array.isArray(entry.test.skip_unless) && entry.test.skip_unless.length > 0
    return entry.dependencies.length > 0 || wantsProbe || usesGpuCaseLock(entry.test)
}

/**
 * The word a binary names its build by in `--version`: `(Build …)`, `(Debug …)` or `(Profile …)`,
 * `null` when the line names none. The word is the compile-time switch that decides whether the
 * build carries the run-time diagnostics (`src/kernel/include/camel/core/build_mode.h`), so it is
 * the binary's own answer about what it can print. A probe that gets no answer is not an answer.
 */
export function buildWordOfVersion(text) {
    const found = /\((Build|Debug|Profile) /.exec(String(text))
    return found ? found[1] : null
}

// The runner's own name for each word: a Release build says `Build` in its version line.
const BUILD_WORD_LABELS = { Build: 'Release', Debug: 'Debug', Profile: 'Profile' }

// The word each binary answered, read once per binary: the question is about the build the cases run
// on, not about the case, and a run starts one binary for all of them.
const BUILD_WORDS = new Map()

/**
 * The word the binary this run measures names itself by. It is read from that binary, because what a
 * build can answer is a property of the binary: the install directory does not say it (`out/latest`
 * holds the ordinary build and the instrumented one, and `camel-remote` collects a Profile build
 * there without passing `--build`), and neither does the configuration a caller asked for.
 *
 * `options.buildWord` names the word instead of spawning a binary; the runner's own self-test uses
 * it, and a run never sets it.
 */
export function buildWordOf(options) {
    if (options.buildWord !== undefined) return options.buildWord
    const binary = camelBinary(options)
    const answered = BUILD_WORDS.get(binary)
    if (answered !== undefined) return answered
    const probe = spawnSync(binary, ['--version'], {
        encoding: 'utf8',
        env: { ...process.env, CAMEL_HOME: camelInstall(options) },
        timeout: 60000,
    })
    const word = buildWordOfVersion(`${probe.stdout || ''}${probe.stderr || ''}`)
    BUILD_WORDS.set(binary, word)
    return word
}

// The name a field's `build` list uses for each word the binary answers. A Release build says
// `Build` in its version line and `release` in a plan, because the plan is read by people who name
// the configuration the way CMake does.
const BUILD_NAMES = { Build: 'release', Debug: 'debug', Profile: 'profile' }

/**
 * What an entry that declares `build = [...]` answers about the build this run measures: the builds
 * in the list are the ones the entry's assertion is meaningful on, and any other build skips it with
 * the reason rather than starting it and reporting a difference in the build as a difference in the
 * program. `null` when the entry may run (it declares nothing, or this build is one of its builds).
 *
 * The list exists because an assertion can compare a whole stream: a Profile build prints its
 * readings on stderr (`[camel] live-version-holders`, `[prl-join]`, `[prl] threads`, the exit
 * report's `[camel] spaces:` / `blocks-at-peak:` lines), and an entry that says "stderr is empty" is
 * then red for a line the build printed, not for anything the program did. Such an entry is marked
 * `build = ["release"]`: its reading is meaningful only where the readings are not printed.
 */
export function buildAnswer(test, options) {
    const wanted = test.__build
    if (!Array.isArray(wanted) || wanted.length === 0) return null
    const word = buildWordOf(options)
    const name = word === null ? null : BUILD_NAMES[word] ?? null
    if (name !== null && wanted.includes(name)) return null
    const label = word === null ? 'a build whose version line names no kind of build' : BUILD_WORD_LABELS[word] ?? word
    const from = test.__buildFrom === 'plan' ? 'the plan' : test.__buildFrom === 'defaults' ? "the plan's [defaults]" : 'this entry'
    return {
        skip: `build: ${from} declares build = [${wanted.join(', ')}]; this build is ${label}`,
        build: true,
    }
}

async function checkPrecondition(test, sharedVars, scratch, scratchRelative, options) {
    // The build comes before a precondition: an entry that says which builds it is worth running on
    // is skipped with that reason whether or not the precondition would also have held.
    const declared = buildAnswer(test, options)
    if (declared) return declared
    if (!test.skip_unless || test.skip_unless.length === 0) {
        return null
    }
    const casePath = entryCasePath(test)
    const scope = { ...sharedVars, case: casePath, test_tmp: scratchRelative }
    const [cmd, ...args] = expandArgs(test.skip_unless, scope)
    // The precondition is a Python child of the runner too, and it gets the same visibility as
    // the test it guards: a precondition that fails on a busy card would skip the test, and a
    // skip is a silent loss of coverage, not a red (docs/test-plans.md, "CUDA visibility").
    const env = preconditionEnv(options, scratch)
    if (pythonEntryPoints(test).precondition) hideCudaDevicesFrom(env, test)
    const limitMs = test.skip_unless_timeout_ms || PRECONDITION_TIMEOUT_MS
    const proc = await runProcess(cmd, args, {
        cwd: REPO_ROOT,
        // The precondition writes where the test would: a dataset downloaded for it lands in
        // its own scratch directory, so two tests (or two runs) cannot corrupt one cache.
        env,
        timeoutMs: limitMs,
    })
    if (proc.timedOut) {
        return { fail: `precondition probe did not return within ${limitMs} ms (${test.skip_unless.join(' ')})` }
    }
    if (proc.status === 0) {
        return null
    }
    const detail = `${proc.stdout || ''}${proc.stderr || ''}`.trim() || proc.error?.message || `exit ${proc.status}`
    return { skip: `precondition not met (${test.skip_unless.join(' ')}): ${detail}` }
}

// The limit of a `skip_unless` probe that names none.
const PRECONDITION_TIMEOUT_MS = 120000

/**
 * The outcome a precondition answer gives the entry: a skip for "not met", a failure with a runner
 * message for a probe that did not return.
 */
function preconditionOutcome(test, answer) {
    if (answer.skip !== undefined) {
        // A skip about the build is counted apart from the rest (`skipped by build`), so a reader of a
        // profile run can tell the cases it did not read from the cases the host could not prepare.
        return { status: 'skip', reason: answer.skip, build: answer.build === true }
    }
    const result = runnerErrorResult(entryCasePath(test), answer.fail)
    return { status: 'fail', result, metric: '', failures: result.failures }
}

/**
 * The artifacts one test reads out of this build: `require_artifacts` is a list of paths, expanded
 * like `args` and resolved from the repository root, where a leading `<install>` is the install this
 * run measures (`out/latest`, `out/debug`, or the root `--camel` named) and a last segment may carry
 * `*`. Returns the paths that are not there, empty when every one of them is.
 *
 * A missing one fails this test and never skips it:
 *
 *   产物的缺失是一个读数(读不到),不是一个结论(不用测)。
 *   A missing product is a reading -- "nothing could be read" -- and not a conclusion -- "nothing to
 *   test".
 *
 * The difference is the whole subject: a skip and a pass are the same number in a run's summary, so
 * an entry whose product stopped being produced keeps its place in the green count while the check
 * body inside it never starts. That is not hypothetical -- three launchers spelled a build directory
 * the layout had moved, and two probes asked for an extension module before the test that imports
 * it, and neither shape could be told apart from a test that held.
 *
 * `skip_unless` stays for the other question: a host's device, its compiler, an optional package --
 * conditions outside the code under test. This field is for the code's own products.
 */
function missingArtifacts(test, sharedVars, scratchRelative, options) {
    if (!Array.isArray(test.require_artifacts) || test.require_artifacts.length === 0) return []
    const casePath = entryCasePath(test)
    const scope = { ...sharedVars, case: casePath, test_tmp: scratchRelative }
    const install = camelInstall(options)
    const missing = []
    for (const entry of expandArgs(test.require_artifacts, scope)) {
        const named = String(entry)
        const fromInstall = named.startsWith('<install>')
        const target = fromInstall
            ? path.join(install, named.slice('<install>'.length).replace(/^[\\/]/, ''))
            : path.resolve(REPO_ROOT, named)
        if (!artifactIsThere(target)) missing.push(named.includes('<install>') ? `${named} (${target})` : target)
    }
    return missing
}

/** Whether `target` is a file, or matches when its last segment carries a `*`. */
function artifactIsThere(target) {
    if (!target.includes('*')) return fs.existsSync(target)
    const directory = path.dirname(target)
    const pattern = path.basename(target)
    const source = pattern.replace(/[.+^${}()|[\]\\]/g, '\\$&').replace(/\*/g, '.*')
    let entries
    try {
        entries = fs.readdirSync(directory)
    } catch {
        return false
    }
    const shape = new RegExp(`^${source}$`)
    return entries.some((name) => shape.test(name))
}

/** The failure a test whose artifact is missing reports: the paths first, then what it means. */
// The file an entry is reported against: its case, or the plan file when the entry names none (an
// entry that runs a tool with inline arguments has no case, and `path.resolve(dir, undefined)` throws).
function entryCasePath(test) {
    if (typeof test.case === 'string' && test.case.length > 0) {
        return path.resolve(path.dirname(test.__planPath), test.case)
    }
    return test.__planPath
}

// The static expansion the GC selection reads. It uses the same `expandArgs` and the same words
// `runOneTest` puts in the scope; the scratch path is a placeholder because no case has run yet and
// the GC setting lives before the case, not inside a scratch URL.
function gcSelectionScope(test, sharedVars, casePath) {
    const scope = {
        ...sharedVars,
        case: casePath,
        test_tmp: 'tmp/test/run-gc-mode',
        cores: String(test.cores ?? 1),
    }
    if (test.__backend) {
        const passes = sharedVars[`run_${test.__backend}`]
        if (passes !== undefined) scope.backend = passes
    }
    return scope
}

// Marks every selected entry the GC switch may rewrite and reports why the rest were left out. Build
// skips keep their own count even when another reason also names the entry: the reading's coverage
// needs to say how many selected build=[...] entries this build never started.
function prepareGcMode(plans, options, sharedVars) {
    const stats = {
        selected: 0,
        injected: 0,
        excluded: 0,
        buildSkipped: 0,
        byReason: Object.fromEntries(GC_REASONS.map((reason) => [reason, 0])),
    }
    for (const plan of plans) {
        for (const test of plan.tests) {
            stats.selected += 1
            const casePath = entryCasePath(test)
            let reason = null
            let expanded
            let buildSkipped = false
            try {
                expanded = expandArgs(test.args || [], gcSelectionScope(test, sharedVars, casePath))
            } catch {
                reason = 'unparsed'
            }
            try {
                buildSkipped = buildAnswer(test, options) !== null
            } catch {
                // The build answer is the run's own later question; a failure to ask it here leaves
                // the entry to the build-skip path rather than turning the header into a crash.
                buildSkipped = false
            }
            if (buildSkipped) stats.buildSkipped += 1
            if (reason === null) {
                const problems = argProblems(test.args || [])
                const gcRefusal = problems.some((problem) => problem.option === '--gc' || problem.option === '--gc-check')
                reason = classifyGcTest({
                    mode: options.gcMode,
                    tool: test.tool,
                    kind: test.kind,
                    knownFail: Boolean(test.__knownFail),
                    sweep: test.sweep,
                    buildSkipped,
                    gcRefusal,
                    args: expanded,
                    casePath,
                })
            }
            const apply = reason === null
            test.__gcModeApply = apply
            if (apply) {
                stats.injected += 1
            } else {
                stats.excluded += 1
                stats.byReason[reason] += 1
            }
        }
    }
    return stats
}

function missingArtifactResult(casePath, missing) {
    return runnerErrorResult(
        casePath,
        [
            'the artifact this test reads was not built:',
            ...missing.map((entry) => `  ${entry}`),
            'a missing product is a reading (nothing could be read), not a conclusion (nothing to ' +
                'test): the entry fails here instead of skipping, because a skip and a pass are the ' +
                'same number in the summary',
        ].join('\n'),
    )
}

function sanitizeSegment(value) {
    return String(value).replace(/[<>:"/\\|?*]+/g, '_')
}

/**
 * The fresh scratch directory of one test; it is removed when the test is done. The plan's id is
 * part of the path so that two tests of different plans with the same name (a sweep copies a
 * test under a prefix, but a future plan may not) cannot share a directory, which in a parallel
 * run would mean one test reading what another wrote.
 */
function createTestScratchDir(test) {
    const base = sanitizeSegment(test.name) || 'test'
    const planBase = sanitizeSegment(test.__planId || 'plan') || 'plan'
    let dir = path.join(TEST_SCRATCH_RUN, planBase, base)
    for (let suffix = 2; fs.existsSync(dir); suffix++) {
        dir = path.join(TEST_SCRATCH_RUN, planBase, `${base}-${suffix}`)
    }
    ensureDir(dir)
    return dir
}

function snapshotCompare(actual, expected, mode) {
    if (mode === 'gir_dot_isomorphic') {
        return compareGirDotIsomorphic(actual, expected)
    }
    return actual === expected ? { ok: true } : { ok: false, message: 'snapshot differs from golden' }
}

function benchmarkFromJson(rawStdout) {
    const payload = JSON.parse(rawStdout)
    if (payload.kind !== 'timeit') {
        throw new Error(`unexpected benchmark kind: ${payload.kind}`)
    }
    return payload
}

function inlineVerifyModuleSource(source) {
    const encodedSource = JSON.stringify(source)
    return `
import fs from 'fs'

const input = JSON.parse(fs.readFileSync(process.argv[2], 'utf8'))
const assert = (condition, message = 'assertion failed') => {
    if (!condition) throw new Error(message)
}
const fail = (message = 'verification failed') => {
    throw new Error(message)
}
const approx = (actual, expected, tolerance = 1e-9) =>
    Math.abs(Number(actual) - Number(expected)) <= tolerance
// ---- the declared error bound, in ulps ----
//
// A transcendental function is not promised to answer the same bits on every device: design
// principles 8.1 promises a written error bound instead, in ulps, declared one function at a time
// (\`stdlib/math.cml\`: "an error of at most 2 ulp ... not the same bits on every device"). An
// assertion on such a number therefore has to be an assertion about that bound -- a bit comparison
// asserts something the language never promised, and registering it as a known failure would hide
// the real errors that come later.
//
// The unit is the last place of the **declared** value, not of the measured one: a 2-ulp promise is
// about the result's own grid, and reading it off the measurement would let a wrong answer move its
// own tolerance. \`bits\` is the precision the answer is declared at -- 53 for a \`float\` (f64), 24
// for an f32 -- because the promise is "of the type's own precision".
const ulpStep = (value, bits = 53) => {
    const magnitude = Math.abs(Number(value))
    if (!Number.isFinite(magnitude) || magnitude === 0) {
        // Not reached for a zero declared value: \`ulp\` compares that exactly, because 7.1 promises
        // zeros (and their signs) exactly. The grid at zero is the subnormal one, whose step is the
        // smallest representable value at this precision.
        return bits >= 53 ? Number.MIN_VALUE : Math.pow(2, -149 + (53 - bits))
    }
    const exponent = Math.floor(Math.log2(magnitude))
    return Math.pow(2, exponent - (bits - 1))
}
const ulpDistance = (actual, expected, bits = 53) => {
    const a = Number(actual)
    const e = Number(expected)
    if (Number.isNaN(a) || Number.isNaN(e)) return Number.NaN
    if (a === e) return 0
    if (!Number.isFinite(a) || !Number.isFinite(e)) return Number.POSITIVE_INFINITY
    return Math.abs(a - e) / ulpStep(e, bits)
}
// \`ulp(measured, declared, bound)\`: true when the two are within \`bound\` units in the last place of
// the declared value. Special values are exact, because 7.1 promises them: a NaN answers a NaN (its
// payload and signalling bit are not part of the value), and +-inf and the two zeros match as they
// are, the sign of a zero included.
const ulp = (actual, expected, bound = 2, bits = 53) => {
    const a = Number(actual)
    const e = Number(expected)
    if (Number.isNaN(e)) return Number.isNaN(a)
    if (!Number.isFinite(e) || e === 0) return Object.is(a, e)
    return ulpDistance(a, e, bits) <= bound
}
const match = (pattern, text = input.normalized.output) => {
    const regex = pattern instanceof RegExp ? pattern : new RegExp(pattern)
    const found = regex.exec(text)
    if (!found) throw new Error(\`pattern not found: \${regex}\`)
    return found
}
const helpers = { input, assert, fail, approx, match, ulp, ulpDistance }
const inlineSource = ${encodedSource}

try {
    const trimmed = inlineSource.trim()
    if (
        trimmed.startsWith('(')
        || trimmed.startsWith('function')
        || trimmed.startsWith('async ')
    ) {
        const verify = (0, eval)(\`(\${inlineSource})\`)
        if (typeof verify !== 'function') {
            throw new Error('verify_script expression did not evaluate to a function')
        }
        await verify(helpers)
    } else {
        await (async () => {
${source}
        })()
    }
} catch (error) {
    console.error(error && error.stack ? error.stack : String(error))
    process.exit(1)
}
`
}

function verificationConfigOf(test) {
    const hasInline = typeof test.verify_script === 'string' && test.verify_script.trim().length > 0
    const hasPath = typeof test.verify_script_path === 'string' && test.verify_script_path.trim().length > 0
    const hasLegacyInline = typeof test.verify_js === 'string' && test.verify_js.trim().length > 0

    if (hasLegacyInline && hasInline) {
        return {
            error: 'verify_js and verify_script cannot both be set',
        }
    }
    if (hasPath && (hasInline || hasLegacyInline)) {
        return {
            error: 'verify_script_path cannot be combined with verify_script or verify_js',
        }
    }
    if (hasInline) {
        return {
            mode: 'inline',
            source: test.verify_script,
        }
    }
    if (hasPath) {
        return {
            mode: 'path',
            source: test.verify_script_path,
        }
    }
    if (hasLegacyInline) {
        return {
            mode: 'inline',
            source: test.verify_js,
        }
    }
    return null
}

async function runVerification(test, result) {
    const config = verificationConfigOf(test)
    if (!config) return null
    // The whole verification is slot-held time: the temporary directory, the payload, the
    // interpreter's startup and its removal. `childMs` is the part a process was actually
    // running in; the rest is the runner's own work.
    const verifyStarted = performance.now()
    const marks = {}
    if (config.error) {
        return {
            ok: false,
            sourceKind: 'config',
            scriptPath: '',
            command: '',
            exitCode: null,
            signal: null,
            timedOut: false,
            errorMessage: config.error,
            stdout: '',
            stderr: '',
            wallMs: performance.now() - verifyStarted,
            childMs: 0,
        }
    }

    const tempDir = fs.mkdtempSync(path.join(os.tmpdir(), 'camel-test-verify-'))
    const setupMs = performance.now() - verifyStarted
    let scriptPath = ''
    let sourceKind = ''
    if (config.mode === 'path') {
        scriptPath = path.resolve(path.dirname(test.__planPath), config.source)
        sourceKind = 'script'
        if (!fs.existsSync(scriptPath)) {
            fs.rmSync(tempDir, { recursive: true, force: true })
            return {
                ok: false,
                sourceKind,
                scriptPath,
                command: '',
                exitCode: null,
                signal: null,
                timedOut: false,
                errorMessage: `verify script does not exist: ${scriptPath}`,
                stdout: '',
                stderr: '',
                wallMs: performance.now() - verifyStarted,
                childMs: 0,
            }
        }
    } else {
        scriptPath = path.join(tempDir, 'verify-inline.mjs')
        sourceKind = 'inline'
        fs.writeFileSync(scriptPath, inlineVerifyModuleSource(config.source))
    }

    const payloadPath = path.join(tempDir, 'input.json')
    // The documented payload fields are listed in docs/test-plans.md; every one of them must be
    // present, and a missing key is silently dropped by `JSON.stringify` (`case_path` was
    // assembled from a result that did not carry it yet, so a script normalizing the absolute
    // source path out of its output could not, and its digest varied with the checkout).
    const payload = {
        repo_root: REPO_ROOT,
        test_root: TEST_ROOT,
        plan_path: test.__planPath,
        test_name: test.name,
        case_path: result.casePath,
        command: result.command,
        exit_code: result.exitCode,
        signal: result.signal,
        timed_out: result.timedOut,
        killed: result.timedOut ? result.killedPid || null : null,
        // wall_ms is how long it ran before it was ended, not how long the runner waited.
        error_message: result.errorMessage,
        wall_ms: result.wallMs,
        stdout: result.stdout,
        stderr: result.stderr,
        output: result.output,
        normalized: result.normalized,
        diagnostics: result.diagnostics,
        benchmark: result.benchmark,
        // The CPU cost reading, for every test: the figure the test's own process tree was charged,
        // the line its cost verdict was read against, and the room left under that line. The three
        // fields after `cpu_ms` are the same ones meta.json records (see `costRecord`).
        cpu_ms: result.cpuMs ?? null,
        // The sentence that goes with `cpu_ms`: where the figure was read, or why this platform
        // cannot supply one. A script that reports a case's cost reads this before it divides.
        cpu_reading: result.cpuReading ?? null,
        cpu_limit_ms: result.cpuLimitMs ?? null,
        cpu_margin_x: result.cpuMarginX ?? null,
        cpu_margin_basis: result.cpuMarginBasis ?? null,
        test_tmp: result.testTmp,
        test_tmp_relative: result.testTmpRelative,
    }
    fs.writeFileSync(payloadPath, JSON.stringify(payload, null, 2))

    const proc = await runProcess(process.execPath, [scriptPath, payloadPath], {
        cwd: REPO_ROOT,
        env: process.env,
        timeoutMs: (test.verify_timeout_ms || 5000) * TIMEOUT_SCALE,
        marks,
    })
    fs.rmSync(tempDir, { recursive: true, force: true })
    const verifyFinished = performance.now()

    const timedOut = proc.timedOut
    return {
        ok: !timedOut && proc.status === 0,
        sourceKind,
        scriptPath,
        command: `${process.execPath} ${scriptPath} ${payloadPath}`,
        exitCode: typeof proc.status === 'number' ? proc.status : null,
        signal: proc.signal ?? null,
        timedOut,
        errorMessage: proc.error ? proc.error.message : null,
        stdout: proc.stdout || '',
        stderr: proc.stderr || '',
        wallMs: verifyFinished - verifyStarted,
        setupMs,
        spawnMs: marks.spawnMs ?? 0,
        childMs: marks.spawnedAt === undefined ? 0 : (marks.exitedAt ?? verifyFinished) - marks.spawnedAt,
        cleanupMs: verifyFinished - (marks.exitedAt ?? verifyFinished),
    }
}

function verifyFailureLines(verification) {
    const lines = []
    if (!verification) return lines
    if (verification.errorMessage) lines.push(`verification error: ${verification.errorMessage}`)
    if (verification.timedOut) lines.push('verification timed out')
    if (verification.exitCode !== 0) {
        lines.push(`verification exited ${verification.exitCode}`)
    }
    const detail = `${verification.stdout}${verification.stderr}`.trim()
    if (detail) {
        const clipped = detail.length > 2000 ? `${detail.slice(0, 2000)}...` : detail
        lines.push(`verification output: ${clipped}`)
    }
    if (lines.length === 0) {
        lines.push('verification failed')
    }
    return lines
}

/**
 * Where two strings first differ, with the text around the difference. An exact comparison that
 * only said "differs" would send the reader to the log for a trailing space; this names the
 * offset and shows both sides.
 */
function describeTextDifference(expected, actual) {
    const shared = Math.min(expected.length, actual.length)
    let index = 0
    while (index < shared && expected[index] === actual[index]) index++
    const window = (text) => {
        const start = Math.max(0, index - 30)
        const end = Math.min(text.length, index + 70)
        return `${start > 0 ? '...' : ''}${text.slice(start, end)}${end < text.length ? '...' : ''}`
    }
    // A short output is shown whole: the reader should not have to open the log to see the
    // trailing space or the extra line that made the comparison fail.
    const whole = expected.length + actual.length <= 400
    return `first difference at offset ${index} (expected ${expected.length} chars, got ${actual.length} chars): `
        + `expected ${JSON.stringify(whole ? expected : window(expected))}, `
        + `got ${JSON.stringify(whole ? actual : window(actual))}`
}

function compareField(field, actual, baseline) {
    if (field === 'exit_code') return actual.exitCode === baseline.exitCode
    if (field === 'stdout_normalized') return actual.normalized.stdout === baseline.normalized.stdout
    if (field === 'stderr_normalized') return actual.normalized.stderr === baseline.normalized.stderr
    if (field === 'output_normalized') return actual.normalized.output === baseline.normalized.output
    if (field === 'diagnostics') {
        // Name, code and source position of every diagnostic, in the order printed.
        const key = (result) => JSON.stringify(
            result.diagnostics.map((d) => [d.name, d.code, d.line, d.column])
        )
        return key(actual) === key(baseline)
    }
    throw new Error(`unsupported differential field: ${field}`)
}

/**
 * The result a test compares against. Test names are not unique across plans (`shapes.nvm` exists
 * in both `compile.enum` and `para.handoff`), so the plan's own test wins; `compare_to` that names
 * a test of another plan falls back to the name. A serial run's map was overwritten as tests
 * finished, which only gave the right answer because the reference of a plan always ran just
 * before its dependents; a parallel run must not depend on that.
 */
function lookupCompleted(context, name) {
    const scoped = context.planId ? context.completed.get(`${context.planId}/${name}`) : undefined
    return scoped ?? context.completed.get(name)
}

/**
 * The patterns of `expect_stdout_matches`: a string, or a list of them, every one of which has to
 * find a line. The field takes a list for the same reason `expect_stdout_contains` does.
 */
function stdoutMatchPatterns(test) {
    const raw = test.expect_stdout_matches
    if (raw === undefined || raw === null) return []
    if (Array.isArray(raw)) return raw.map((entry) => String(entry))
    return [String(raw)]
}

/**
 * Line by line, because that is what the assertion says: "some line of the output looks like this".
 * Not the whole output at once (then `^` and `$` would anchor the file, not a line, and a plan
 * cannot say "a line that starts with ..."), and not every line (`no test wants that, and one extra
 * printed line would turn it red -- that is a different assertion`).
 */
function matchesAnyLine(regex, text) {
    const lines = String(text).split('\n')
    if (lines.length > 0 && lines[lines.length - 1] === '') lines.pop()
    return lines.some((line) => regex.test(line))
}

/**
 * What a plan gets wrong about its stdout assertions *before* any test runs: a regular expression
 * that does not compile, an empty pattern (it matches everything and would be green forever), and
 * two assertions on the same stdout (`expect_stdout_matches` with `expect_stdout_contains` or
 * `expect_stdout_exact`) -- the last combination has no meaning a reader could guess, so it is
 * refused rather than ordered. These are plan errors, not failing tests: the runner refuses to
 * start, and the message names `plan:line`.
 */
function assertionProblems(test) {
    const problems = []
    const patterns = stdoutMatchPatterns(test)
    if (patterns.length === 0) return problems
    for (const field of ['expect_stdout_contains', 'expect_stdout_exact', 'expect_stdout']) {
        const value = test[field]
        if (value === undefined || value === null) continue
        if (Array.isArray(value) && value.length === 0) continue
        problems.push({
            word: `expect_stdout_matches with ${field}`,
            needle: field,
            reason: 'both assert the same stdout, and which of them wins is not written anywhere: keep one',
        })
        break
    }
    for (const pattern of patterns) {
        if (pattern === '') {
            problems.push({
                word: 'expect_stdout_matches: ""',
                needle: 'expect_stdout_matches',
                reason: 'an empty pattern matches every line, so the assertion would be green forever: write the line you mean',
            })
            continue
        }
        try {
            new RegExp(pattern)
        } catch (error) {
            problems.push({
                word: `expect_stdout_matches: /${pattern}/`,
                needle: pattern,
                reason: `is not a regular expression (${error.message}); it is one pattern a single line must match, not a glob`,
            })
        }
    }
    return problems
}

/**
 * The file `expect_diagnostic_file` names, as the absolute path the comparison below needs.
 *
 * A relative value is read from the directory of the entry's own program -- the place its `import`s
 * resolve from, which is where a module of the case lives -- so a plan writes
 * `expect_diagnostic_file = "plus_c.cml"` next to `case = ".../mods/conflict_import.cml"` and means
 * the `plus_c.cml` that case actually loads. An absolute value is taken as it is, and `${...}` tokens
 * are expanded the way the other assertion strings are (`${test_tmp}` names this test's scratch
 * directory). An entry with no `case` (a `tool` entry) resolves it from the repository root.
 */
// The value a relative `expect_diagnostic_file` wrote is carried beside the path it resolved to: a
// value that names a file in another part of the tree -- the standard library, whose `fail` sites
// move whenever the prose above them grows -- is compared against the one path a diagnostic printed,
// and `sameDiagnosticFile` needs the value itself for that. It is this entry's own value: the pair
// is made here and handed on, so two entries in one run each read their own, and nothing outlives
// the assertion that asked. An absolute value is taken literally and carries no suffix.
function namedDiagnosticFile(test, scope) {
    const text = expandTextTokens(test.expect_diagnostic_file, scope)
    const anchor = typeof test.case === 'string' && test.case.length > 0
        ? path.dirname(entryCasePath(test))
        : REPO_ROOT
    const resolved = path.resolve(anchor, text)
    const suffix = path.isAbsolute(text) ? null : text.split(path.sep).join('/')
    return { resolved, suffix }
}

/**
 * Whether a diagnostic the run reported came from the file the entry requires.
 *
 * The compiler prints the path it was handed; the runner hands it an absolute case path, so the
 * reported path is normally absolute already, and a relative one is resolved from the child's
 * working directory (the repository root). Separators are folded by `path.resolve` and the letter
 * case is folded on Windows, where they name the same file.
 */
function sameDiagnosticFile(reported, wanted) {
    if (typeof reported !== 'string' || reported.length === 0) return false
    const fold = (one) => (IS_WINDOWS ? one.toLowerCase() : one)
    const resolved = path.resolve(REPO_ROOT, reported)
    // The strict reading first, so a plan that pins a path of its own is not widened by the fallback.
    if (fold(resolved) === fold(wanted.resolved)) return true
    // A relative value may name a file the program loads from elsewhere in the tree, and the run
    // reports it through the install's copy of that file. The comparison is then against the one path
    // the diagnostic printed, on a path boundary: `stdlib/math.cml` matches
    // `out/latest/stdlib/math.cml` and does not match `mystdlib/math.cml`. Nothing is searched: there
    // is one path to compare, not a set of candidates.
    if (wanted.suffix === null) return false
    const suffix = wanted.suffix
    const reportedAt = resolved.split(path.sep).join('/')
    return fold(reportedAt) === fold(suffix) || fold(reportedAt).endsWith(fold(`/${suffix}`))
}

/**
 * Whether a comparison target left nothing to compare with: it was skipped, the host's load made its
 * kill unreadable, or its card refused it. What a killed process had written is not a reading.
 */
function hasNoReading(base) {
    return base.status === 'skip' || base.status === 'notcomparable' || base.status === 'notrun'
}

/**
 * The reason a comparing test is skipped when the test it compares to has no reading in this run: a
 * condition of the host that kept the target from being read says nothing about the comparison.
 */
function compareTargetSkipReason(targetName, target) {
    if (target.status === 'notcomparable') {
        return `the test it compares to (${targetName}) could not be read: ${target.notComparable}`
    }
    if (target.status === 'notrun') return `the test it compares to (${targetName}) was not run: ${target.notRunReason}`
    return `the test it compares to (${targetName}) was skipped: ${target.reason}`
}

async function validateTest(test, result, context) {
    const failures = []
    // Set when a comparison cannot be made because its target was skipped; `runOneTest` turns it
    // into a skip when nothing else failed.
    let skipReason = null
    const scope = context.scope || {}
    // Which kind of check said no, for the row's `red_reason`: the three below are about how the
    // process ended (`exit` -- the code or the signal the entry expected), and the checks after them
    // are about what it said (`assertion` -- a golden, a substring, a diagnostic, a verify script).
    // The first failure is the one that decides, and it is also the one the row quotes, so the word
    // is set by whichever check pushes first and left alone after that.
    let kind = 'assertion'
    // A process ends one of two ways, and a plan says which it expects: an exit code, or a signal
    // that killed it. `expect_signal` is the second and it stands in place of the exit assertion
    // rather than joining it, because a killed process has no exit code at all (`exitCode` is null):
    // checking both would fail one crash twice, once for the signal that was expected and once for
    // the exit code that cannot exist. This is the one place a signal decides a verdict, so a plan
    // that expects a crash no longer has to be marked `known_fail` -- a mark that says the run is
    // wrong today, which reads as "the crash is the defect" and turns the entry green again the day
    // the process stops crashing.
    if (test.expect_signal !== undefined) {
        if (
            signalNumberOf(signalForExpectation(result)) !==
            expectedSignalNumber(test.expect_signal)
        ) {
            failures.push(`expected signal ${String(test.expect_signal)}, got ${describeExit(result)}`)
            kind = 'exit'
        }
    } else if (typeof test.expect_exit === 'number' && result.exitCode !== test.expect_exit) {
        failures.push(`expected exit ${test.expect_exit}, got ${describeExit(result)}`)
        kind = 'exit'
    } else if (typeof test.expect_exit !== 'number' && test.expect_exit !== 'script') {
        // The default the schema documents -- `expectedSignalNumber` above says it in one sentence,
        // "an entry that says nothing is asserting it" -- was not the default this check applied: it
        // ran only when a plan wrote `expect_exit`, so an entry that forgot the field judged nothing
        // about a crash. Measured before this line existed, on a plan whose case called
        // `process.exit(1)`: `[PASS]`, `total: 1, pass: 1`, run exit 0. A green a crash cannot turn
        // red is worse than a red the machine caused, so an absent field now means zero rather than
        // "no question asked". The bound is read here rather than beside it: a child the runner ended
        // at its `timeout_ms` did not end the way the absent field asserts either.
        const unsaid = unsaidExitVerdict(result)
        if (unsaid) {
            failures.push(unsaid)
            kind = 'exit'
        }
    }
    for (const rawNeedle of test.expect_stdout_contains || []) {
        const needle = expandTextTokens(rawNeedle, scope)
        if (!result.normalized.stdout.includes(needle)) {
            failures.push(`stdout does not contain '${needle}'`)
        }
    }
    // A regular expression is the assertion for a line whose shape is what matters and whose values
    // are not pinned (`^shape \d+ x \d+$`). It reads the output the way `expect_stdout_contains`
    // does -- is there a line like this? -- and it is checked line by line, so `^` and `$` anchor a
    // line and an unanchored pattern is a substring of a line (docs/test-plans.md has both
    // examples). The pattern was compiled at load (a bad one is a plan error, see
    // `assertionProblems`); the failure names the pattern, says the regex is legal, and prints the
    // head of the output, because "did not match" without either is not a reading.
    for (const rawPattern of stdoutMatchPatterns(test)) {
        const pattern = expandTextTokens(rawPattern, scope)
        let regex
        try {
            regex = new RegExp(pattern)
        } catch (error) {
            failures.push(`expect_stdout_matches: /${pattern}/ is not a regular expression (${error.message})`)
            continue
        }
        if (!matchesAnyLine(regex, result.normalized.stdout)) {
            failures.push(`expect_stdout_matches: /${pattern}/ (a legal regular expression) matches no line of the normalized stdout`)
            result.matchDiagnostics = result.matchDiagnostics || []
            result.matchDiagnostics.push({ pattern, stdout: result.normalized.stdout })
        }
    }
    // `expect_stdout` is the legacy name of the same byte-exact comparison: a plan written
    // before `expect_stdout_exact` existed meant the whole output, and the values it holds are
    // whole outputs. Both compare the normalized stdout, as the other expectations do.
    for (const field of ['expect_stdout_exact', 'expect_stdout']) {
        if (typeof test[field] !== 'string') continue
        const expected = expandTextTokens(test[field], scope)
        if (result.normalized.stdout !== expected) {
            failures.push(`${field} differs: ${describeTextDifference(expected, result.normalized.stdout)}`)
        }
    }
    if (typeof test.expect_stdout_starts_with === 'string') {
        const expectedStart = expandTextTokens(test.expect_stdout_starts_with, scope)
        if (!result.normalized.stdout.startsWith(expectedStart)) {
            failures.push(`stdout does not start with ${JSON.stringify(expectedStart)}`)
        }
    }
    // The other direction: a plan that asserts a run says nothing about something (the profiler
    // off is silent, a diagnostic is not printed for a program that has no fault) needs a
    // negative assertion, and a missing one is not the same as a passing one.
    for (const rawNeedle of test.expect_stdout_not_contains || []) {
        const needle = expandTextTokens(rawNeedle, scope)
        if (result.normalized.stdout.includes(needle)) {
            failures.push(`stdout contains '${needle}'`)
        }
    }
    for (const rawNeedle of test.expect_stderr_contains || []) {
        const needle = expandTextTokens(rawNeedle, scope)
        if (!result.normalized.stderr.includes(needle)) {
            failures.push(`stderr does not contain '${needle}'`)
        }
    }
    for (const rawNeedle of test.expect_output_contains || []) {
        const needle = expandTextTokens(rawNeedle, scope)
        if (!result.normalized.output.includes(needle)) {
            failures.push(`output does not contain '${needle}'`)
        }
    }
    for (const rawNeedle of test.expect_output_not_contains || []) {
        const needle = expandTextTokens(rawNeedle, scope)
        if (result.normalized.output.includes(needle)) {
            failures.push(`output contains '${needle}'`)
        }
    }
    // The refusal, as the value the site recorded rather than the sentence it printed: each entry
    // names fields of one `READING_REFUSAL` record, and a record has to answer all of them. Nothing
    // here reads the `REINTERP` line -- a rename of that wording is not a change of the transform,
    // and a plan that pinned the wording was red for the rename.
    if (Array.isArray(test.expect_refusal) && test.expect_refusal.length > 0) {
        let records = []
        try {
            records = refusals(result.normalized.stderr)
        } catch (error) {
            failures.push(error.message)
        }
        for (const rawSpec of test.expect_refusal) {
            const spec = parseRefusalSpec(rawSpec)
            if (!records.some((record) => matchesRefusal(record, spec))) {
                failures.push(
                    `no refusal record says '${formatRefusalSpec(spec)}': ` +
                        `the run recorded ${describeRefusals(records)}`
                )
            }
        }
    }
    // "The run records no diagnostic at all" is a claim of its own, and until this field existed a
    // plan had no way to make it: `expect_diagnostic_name = ""` only cancels the name `[defaults]`
    // gave the entry (the block below is gated on truthiness) and asserts nothing. The flag is the
    // stronger claim, so it stands in place of the per-diagnostic expectations rather than joining
    // them -- an entry cannot both require a diagnostic and require none -- and an entry that does
    // not name the field keeps exactly the meaning it had.
    if (test.expect_no_diagnostics === true) {
        if (result.diagnostics.length > 0) {
            const seen = result.diagnostics
                .map((diagnostic) => diagnostic.name || diagnostic.code || diagnostic.message)
                .join('; ')
            failures.push(`expected no diagnostics, got ${result.diagnostics.length}: ${seen}`)
        }
    } else if (
        test.expect_diagnostic_name
        || test.expect_cause_name
        || test.expect_diagnostic_code
        || typeof test.expect_diagnostic_line === 'number'
        || typeof test.expect_diagnostic_column === 'number'
        || typeof test.expect_diagnostic_file === 'string'
    ) {
        // The file the entry requires, when it names one. An entry that does not keeps exactly the
        // meaning it had -- the pin is a name, a code, a line and a column, and any diagnostic the
        // run reported may satisfy it -- because a field that quietly narrowed every existing
        // assertion would turn the plan tree red for writing what it wrote.
        const wantedFile = typeof test.expect_diagnostic_file === 'string'
            ? namedDiagnosticFile(test, scope)
            : null
        const pinsOtherFields = (diagnostic) => {
            if (test.expect_diagnostic_name && diagnostic.name !== test.expect_diagnostic_name) return false
            if (test.expect_cause_name && !diagnosticHasCauseName(diagnostic, test.expect_cause_name)) return false
            if (test.expect_diagnostic_code && diagnostic.code !== test.expect_diagnostic_code) return false
            if (typeof test.expect_diagnostic_line === 'number' && diagnostic.line !== test.expect_diagnostic_line) return false
            if (typeof test.expect_diagnostic_column === 'number' && diagnostic.column !== test.expect_diagnostic_column) return false
            return true
        }
        const matched = result.diagnostics.find(
            (diagnostic) => pinsOtherFields(diagnostic)
                && (wantedFile === null || sameDiagnosticFile(diagnostic.path, wantedFile))
        )
        if (!matched) {
            // What was asked, in the order a reader weighs it: what the diagnostic says, then the
            // file it must come from. An entry that named no file produces the message it always
            // did, character for character.
            const asked = [
                test.expect_diagnostic_name || null,
                test.expect_cause_name ? `cause ${test.expect_cause_name}` : null,
                test.expect_diagnostic_code || null,
                typeof test.expect_diagnostic_line === 'number' ? `line ${test.expect_diagnostic_line}` : null,
                typeof test.expect_diagnostic_column === 'number' ? `column ${test.expect_diagnostic_column}` : null,
            ].filter(Boolean).join(', ')
            const askedIn = wantedFile === null ? '' : ` in ${planLabel(wantedFile.resolved)}`
            // The reading that makes a wrong file worth a sentence of its own: the same diagnostic, in
            // the file the run did print it in. Without it the reader sees "no such diagnostic" and
            // has to open the log to learn that it is there, one file over -- which is the reading
            // that cost an evening on `operator_overloads.conflict_import`.
            const reportedElsewhere = wantedFile === null
                ? []
                : result.diagnostics.filter(pinsOtherFields).map((diagnostic) => diagnostic.path)
            const where = reportedElsewhere.length === 0
                ? ''
                : `: that diagnostic is reported in ${[
                    ...new Set(reportedElsewhere.map((one) => planLabel(one))),
                ].join(', ')}, not in the file the entry requires`
            failures.push(`expected diagnostic ${asked}${askedIn}${where}`)
        }
    }
    if (test.kind === 'snapshot') {
        const stream = test.snapshot_stream || 'stdout'
        const actualText = stream === 'stderr' ? result.normalized.stderr : result.normalized.stdout
        const goldenPath = path.resolve(path.dirname(test.__planPath), test.golden)
        if (context.options.updateGolden) {
            ensureDir(path.dirname(goldenPath))
            fs.writeFileSync(goldenPath, actualText)
        }
        if (!fs.existsSync(goldenPath)) {
            failures.push(`golden file does not exist: ${goldenPath}`)
        } else {
            // A golden file is text with LF line ends, also in a checkout that has CRLF (git's
            // core.autocrlf); what the program printed is compared as it is.
            const expected = fs.readFileSync(goldenPath, 'utf8').replace(/\r\n/g, '\n')
            // The recorded side takes the same install root as the read side above (runOneTest):
            // one rule for both halves, so `normalize_paths` cannot normalize one and not the other.
            const expectedText = applyNormalizers(expected, test.normalizers, {
                installRoot: camelInstall(context.options),
            })
            const cmp = snapshotCompare(actualText, expectedText, test.snapshot_compare || 'text_exact')
            if (!cmp.ok) failures.push(cmp.message)
        }
    }
    // How many of the failures below say only that this case and its reference read differently: when
    // they are all of them, the verdict is as good as the reference's own reading (`rerunCandidate`).
    let comparisonFailures = 0
    if (test.kind === 'differential') {
        const base = lookupCompleted(context, test.compare_to)
        if (base && hasNoReading(base)) {
            skipReason = compareTargetSkipReason(test.compare_to, base)
        } else if (!base) {
            failures.push(`compare_to target not found: ${test.compare_to}`)
        } else {
            for (const field of test.compare_fields || []) {
                if (!compareField(field, result, base)) {
                    comparisonFailures++
                    failures.push(`differential field mismatch: ${field}`)
                }
            }
        }
    }
    if (test.__backendReference) {
        // A test with `backends`: every back end after the first must agree with the first on
        // the listed fields.
        const base = lookupCompleted(context, test.__backendReference)
        if (base && hasNoReading(base)) {
            skipReason = skipReason ?? compareTargetSkipReason(test.__backendReference, base)
        } else if (!base) {
            failures.push(`reference back end did not run: ${test.__backendReference}`)
        } else {
            for (const field of test.backends_agree || []) {
                if (!compareField(field, result, base)) {
                    comparisonFailures++
                    failures.push(`differs from ${test.__backendReference}: ${field}`)
                }
            }
        }
    }
    if (test.kind === 'benchmark') {
        if (!result.benchmark) {
            failures.push('missing benchmark payload')
        } else if (result.benchmark.failed) {
            // `--timeit` reports the iteration that failed, its diagnostics and no mean.
            // That is the test's result; it is reported here instead of the runner throwing on
            // the missing metric.
            const reasons = (result.benchmark.diagnostics || []).map(
                (diagnostic) =>
                    `${diagnostic.data?.name || diagnostic.code || 'diagnostic'}: ${diagnostic.message}`
            )
            const reason =
                reasons.length > 0
                    ? reasons.join('; ')
                    : result.benchmark.failure || 'no reason given'
            failures.push(
                `the timed pass failed in iteration ${result.benchmark.iteration ?? '?'}: ${reason}`
            )
        } else if (!Number.isFinite(result.benchmark.mean_ms)) {
            failures.push('benchmark payload has no mean_ms')
        } else if (typeof test.perf_budget_mean_ms === 'number') {
            const tolerance = Number(test.perf_budget_tolerance_pct || 0)
            const ceiling = test.perf_budget_mean_ms * (1 + tolerance / 100)
            if (result.benchmark.mean_ms > ceiling) {
                failures.push(
                    `benchmark mean ${result.benchmark.mean_ms.toFixed(2)} ms exceeds budget ${test.perf_budget_mean_ms.toFixed(2)} ms (+${tolerance}%)`
                )
            }
        }
    }
    // The test's own process is gone and the slot went back with it. What is left to check is the
    // verification script: a process of its own, so it takes a permit from the verification width
    // instead of a test slot, and the runner never has more than `jobs` of them alive next to the
    // `jobs` tests.
    // Only a test that has a verification script takes a permit: the other 3,747 tests must not
    // queue behind one.
    const verifying = verificationConfigOf(test) !== null
    if (context.clock) context.clock.validationAt = performance.now()
    if (verifying && context.verifications) await context.verifications.acquire(1)
    // Waiting for a permit is the runner's own queue, not the verification: it is measured apart
    // from the script's own time, because a queue that grows here is slot capacity nobody uses.
    if (context.clock) context.clock.verifyPermitAt = performance.now()
    try {
        result.verification = await runVerification(test, result)
    } finally {
        if (verifying && context.verifications) context.verifications.release(1)
    }
    if (context.clock) context.clock.verifyDoneAt = performance.now()
    if (result.verification && !result.verification.ok) {
        failures.push(...verifyFailureLines(result.verification))
    }
    failures.kind = failures.length > 0 ? kind : null
    failures.skipReason = skipReason
    failures.comparisonOnly = failures.length > 0 && comparisonFailures === failures.length
    return failures
}

// The cores a case that declares `cores` is pinned from: the runner's own allowed cores, on a host that
// has `taskset`; null elsewhere.
let RUNNER_CORE_POOL
function runnerCorePool() {
    if (RUNNER_CORE_POOL === undefined) {
        const allowed = IS_WINDOWS ? null : readAllowedCores()
        const hasTaskset = allowed !== null && spawnSync('taskset', ['-V'], { stdio: 'ignore' }).status === 0
        // The runner's mask follows the width the run was started at (`-Jobs 1` is one core), and a
        // case that declares more is pinned beyond it, to the cores the host lets this run be pinned to:
        // the mask a probe process really gets is the answer, not the list asked for.
        const effectiveMaskOf = (cores) => {
            const probe = spawnSync('taskset', ['-c', cores.join(','), 'grep', 'Cpus_allowed_list', '/proc/self/status'], { encoding: 'utf8' })
            const line = probe.status === 0 ? String(probe.stdout).match(/Cpus_allowed_list:\s*(\S+)/) : null
            return line ? parseCpuList(line[1]) : null
        }
        RUNNER_CORE_POOL = hasTaskset ? new CorePool(pinnableCores(allowed, readOnlineCores(), effectiveMaskOf)) : null
    }
    return RUNNER_CORE_POOL
}

// The cores a case says its process could use: `[prl] grain: ... mask=<n>`, printed by the
// parallel scheduler that built the pool, from the mask it read (`sched_getaffinity`). That is the
// one reading of "how many cores this child had" that is the child's own: the cores this runner
// pinned it to are what it asked for, and a host that gave fewer is exactly what the record has to
// be able to see. A case that prints no such line (a tool that is not the scheduler, a build that
// keeps no counts) reports null, and the record says `mask=unknown` rather than substituting the
// request.
const CASE_MASK = /\[prl\] grain: [^\n]*\bmask=(\d+)/
function caseMaskCores(output) {
    const found = CASE_MASK.exec(String(output ?? ''))
    return found ? Number(found[1]) : null
}

async function runOneTest(test, sharedVars, logContext, scratch, scratchRelative, marks) {
    const casePath = entryCasePath(test)
    if (test.__planError) {
        return runnerErrorResult(casePath, test.__planError)
    }
    const toolName = test.tool || 'camel'
    const toolExe = toolName === 'python'
        ? pythonExecutable()
        : toolName === 'camel'
            ? camelBinary(logContext.options)
            : toolExecutable(toolName, logContext.options.build)
    if (!toolExe) {
        throw new Error(`unknown test tool: ${toolName}`)
    }
    // The scratch directory is created (and removed) by executePlans, before the precondition
    // runs: the precondition writes into it too. `${test_tmp}` in args, env values and
    // expectations is its repository-relative path; CAMEL_TEST_TMPDIR is the absolute one.
    // The threads this case may use: the number it declared. The run's width decides how many cases
    // run at once, not how many cores each of them may keep busy -- a case whose process is pinned to
    // eight cores and told `--threads 1` runs at the runner's width and not at its own, which is the
    // reading it asked for. A case that declared nothing keeps the tokens it holds: one, or every
    // slot where it runs alone. Everything that sizes a pool to the machine reads this below: the
    // case's environment (`OMP_NUM_THREADS`, `MKL_NUM_THREADS`, `OPENBLAS_NUM_THREADS`) and the
    // compiler's own `-t` argument, so the pool and the mask say the same number.
    const caseThreads = String(test.cores ?? logContext.clock?.tokens ?? Math.min(logContext.options.jobs, test.cores ?? 1))
    const scope = {
        ...sharedVars,
        case: casePath,
        test_tmp: scratchRelative,
        // The slots this case holds (`cores`, or every slot for a case that runs alone), for a case
        // that gives its program a pool of that size: `--threads ${cores}`.
        cores: caseThreads,
    }
    if (test.__backend) {
        const passes = sharedVars[`run_${test.__backend}`]
        if (passes === undefined) {
            throw new Error(`unknown back end '${test.__backend}' for ${test.name}: no run_${test.__backend} in test/vars.toml`)
        }
        scope.backend = passes
    }
    let args = expandArgs(test.args || [], scope)
    // The whole-layer GC switch is written into the expanded line where the case is, not into the
    // plan: this is the same command line the entry would have run, with its GC words merged and
    // the mode word last. A case left out by the selection is never marked for this.
    if (test.__gcModeApply) {
        const rewritten = rewriteGcArgs(args, casePath, logContext.options.gcMode)
        if (!rewritten) {
            throw new Error(`--gc-mode could not place its setting for ${test.name}: the GC words were not before the case`)
        }
        args = rewritten
    }
    // The build's own notice about `std::jit` (see buildHasNoCodeGenerator) is silenced here unless
    // the entry names it in `silenced_warnings`: an entry that compares back ends or asserts that a
    // run says nothing is asking about the program, and the entry that tests the notice itself is
    // the one that writes `silenced_warnings = []`. `-Wno-...` is scanned out of the whole argv by
    // the command line (`takeWarningArguments`), so its position does not matter.
    const silencedWarnings = test.silenced_warnings ?? ['jit-without-code-generator']
    // Only an entry that runs the compiler takes the flag: a `tool` entry hands its arguments to
    // another program (a script of this repository, the language server, the debugger), which knows
    // nothing of `-Wno-...` and would read it as its own.
    if (
        toolName === 'camel' &&
        silencedWarnings.includes('jit-without-code-generator') &&
        buildHasNoCodeGenerator(logContext.options)
    ) {
        args.unshift('-Wno-jit-without-code-generator')
    }
    // `--compile-only`: the same entry, the same case, the same environment and the same arguments
    // that are not passes -- but the pipeline stops once the program is built. Every word that
    // names a pass is dropped and one compile pass is appended (`std::gir` builds the program and
    // returns an empty graph), so nothing the entry would have executed is executed. This is what
    // makes a case outside the fast tier visible without paying for its run.
    // Only an entry that hands the compiler a case and a pipeline is judged: a tool entry, one that
    // drives the CLI (`--timeit`, `--diag-format`), or one whose first word is a flag is asking
    // something else, and a compile of it would answer a question nobody asked.
    const judgedByCompile =
        logContext.options.compileOnly &&
        !test.tool &&
        args.length > 0 &&
        !String(args[0]).startsWith('--') &&
        !args.some((word) => String(word).startsWith('--timeit'))
    if (logContext.options.compileOnly && !judgedByCompile) {
        test.__notJudged = true
        // The second column, said out loud: this entry asks something other than whether a program
        // compiles, so the sweep does not count it either way.
        console.log(`[NOT-JUDGED] ${test.name} (${test.case || test.tool}) -- not a compilation question`)
    }
    if (judgedByCompile) {
        const firstPass = args.findIndex((word) => /^[A-Za-z_][\w:-]*::/.test(word))
        if (firstPass >= 0) args.length = firstPass
        const timeit = args.findIndex((word) => word === '--timeit' || word === '--diag-format')
        if (timeit >= 0) args.length = Math.min(args.length, timeit)
        args.push('std::gir')
    }
    // Assertions on diagnostics (name, code, line, column) read the one-line text format, so a
    // `camel` entry is asked for it on the command line. It is a switch and not an environment
    // variable because the format changes what a run prints and such a setting does not come from
    // the environment (design principles 10.3;
    // docs/design/tooling/cli.cn.md 4): the same command line gives the same
    // result on every machine. An entry that asks for a format itself (`--diag-format text`, `-E
    // short`) keeps its own word, and a `tool` entry hands its arguments to another program, which
    // knows nothing of this option. Inserted after the compile-only trim above, so a compile-only
    // run keeps the option and loses only the pass words.
    const asksForFormat = args.some((word) =>
        word === '--diag-format' || String(word).startsWith('--diag-format='))
    // The word is written where the file is: immediately before the case the entry names, so a
    // subcommand keeps the first place on the line (`check`, `inspect`), and an entry that names no
    // file (`explain`, `--version`) is left alone, as those take no setting of a run.
    if (toolName === 'camel' && !asksForFormat) {
        const at = args.indexOf(casePath)
        if (at >= 0) args.splice(at, 0, '--diag-format', 'short')
    }
    // The threads this process may keep busy. `Context::threadLimit()` answers the machine's count
    // when the run names none, so a run of `--jobs N` cases has N times the machine's threads asking
    // for the processor at once: the load of every case is then charged to the case, and a case that
    // sizes a pool to the machine works for N cases. The budget is the share this process holds --
    // `cores` when the entry declares the threads it keeps busy, else the machine's count divided by
    // the run's width, rounded down and never below one, so the processes together ask for no more
    // than the machine has; at `--jobs 1` the share is the whole machine, which is the default.
    //
    // It is the compiler's own `-t` and not a second setting: the flag already reaches every pool
    // through `EntryConfig::maxThreads` (the tensor module, the scheduler), and a variable read
    // beside it would be the second source of truth for one number (design principles 10.3;
    // docs/design/tooling/cli.cn.md 4). Written where the file is, so the file
    // and the pass words after it keep their order. An entry that names its own thread count keeps
    // it, and one that says `threads = "machine"` is asking about the default itself: it runs with
    // no `-t` at all, and its program reads the machine's count.
    //
    // The information subcommands take no setting of a run, so an entry that is one gets no
    // budget: `camel check --diag-format short -t 4 <file>` answers `Error: unknown option '-t'.`
    // and `camel -t 4 check <file>` answers `Error: the subcommand 'check' is written first`, and
    // what such a command answers -- a diagnosis, a token stream -- has no pool in it.
    const namesThreads = test.threads === 'machine'
        || args.some((word) => word === '-t' || word === '--threads' || /^(?:-t|--threads)=?\d+$/.test(String(word)))
    const runsAProgram = args.length > 0 && !INFORMATION_SUBCOMMANDS.has(String(args[0]))
    if (toolName === 'camel' && !namesThreads && runsAProgram) {
        const at = args.indexOf(casePath)
        if (at >= 0) {
            const budget = test.cores ?? Math.max(1, Math.floor(DEFAULT_JOBS / Math.max(1, logContext.options.jobs)))
            args.splice(at, 0, '-t', String(budget))
        }
    }
    // The module cache writes beside each source by default; a compiler case points it at the
    // scratch directory the case already owns under `tmp/test`, so a plan leaves no `__cmc__` in
    // the checkout and two runs of the same case start from the same cold cache. Written where the
    // file is, like the two settings above, so a subcommand keeps its first place on the line; a
    // case that names a cache root of its own keeps it.
    const namesCacheDir = args.some((word) =>
        word === '--cache-dir' || String(word).startsWith('--cache-dir='))
    if (toolName === 'camel' && runsAProgram && !namesCacheDir && casePath) {
        const at = args.indexOf(casePath)
        if (at >= 0) args.splice(at, 0, '--cache-dir', scratch)
    }
    const env = { ...process.env }
    env.CAMEL_TEST_TMPDIR = scratch
    // Before the test's own `envs`: a value the test writes for itself wins over the default.
    if (pythonEntryPoints(test).tool) hideCudaDevicesFrom(env, test)
    // The card this test was chosen to run on, when it did not name one: before its own `envs`, so
    // a test that writes `CUDA_VISIBLE_DEVICES` itself still wins.
    applyCudaDevice(env, test)
    // A pool that sizes itself to the machine is told the size the case holds a token for: a Python
    // case holding one token otherwise starts numpy's OpenMP pool on every core, and the load it
    // makes belongs to no token. Not for a `camel` case: its width
    // is `-t` and nothing else -- `pools.*` in modules/threads pins that a library pool reading one
    // of these keys would put the thread count above the budget, and setting it for every tool
    // turns some of those cases red. Before the test's own `envs`, so a plan that
    // writes one of these keys itself still wins.
    if (toolName !== 'camel') {
        env.OMP_NUM_THREADS = caseThreads
        env.MKL_NUM_THREADS = caseThreads
        env.OPENBLAS_NUM_THREADS = caseThreads
    }
    for (const entry of test.envs || []) {
        const text = expandTextTokens(entry, scope)
        const eq = text.indexOf('=')
        if (eq <= 0) {
            throw new Error(`invalid env entry for ${test.name}: ${text}`)
        }
        env[text.slice(0, eq)] = text.slice(eq + 1)
    }
    // The module root of the test-side modules: a module built for the plans (a `TEST_ONLY` target,
    // cmake/camel_module.cmake) is not installed, so its `.cmo` and the `.cml` beside it stay in the
    // build tree, and one module root naming that directory is what a run needs to import it. After
    // the test's own `envs`, for the reason the defaults above are written before them: a test that
    // names `CAMEL_PACKAGES` itself still wins.
    const testModuleRoots = path.join(REPO_ROOT, 'build', 'test-modules')
    env.CAMEL_PACKAGES = [env.CAMEL_PACKAGES, testModuleRoots].filter(Boolean).join(path.delimiter)
    // Every test child reads the standard library and the runtime library of the install this run
    // measures: `CAMEL_HOME` is set to that install's root here, whichever way the install was
    // named. The same root is what `normalize_paths` reads below: it is the directory whose
    // `stdlib/...` a diagnostic prints, and it need not be inside this checkout (a worktree that
    // measures another tree's install, `--camel <other>/out/latest/bin/camel`).
    const installRoot = camelInstall(logContext.options)
    env.CAMEL_HOME = installRoot
    // Windows commonly inherits `Path`; a second `PATH` key would hide the compiler paths.
    const pathKey = IS_WINDOWS ? Object.keys(env).find((key) => key.toUpperCase() === 'PATH') || 'PATH' : 'PATH'
    env[pathKey] = `${path.join(env.CAMEL_HOME, 'bin')}${path.delimiter}${env[pathKey] || ''}`

    // A second attempt of a case whose first attempt its own bound took gets twice that bound, and
    // nothing else about the attempt differs: same entry, same case, same environment, same
    // assertions. Doubling only -- no floor and no absolute minimum, because a second rule for the
    // same number is a second truth about what the plan asked for. The plan's `timeout_ms` is
    // multiplied, so the Debug factor and `CAMEL_TEST_TIMEOUT_SCALE` apply to both attempts in the
    // same proportion and the second bound is the first one doubled whatever they say.
    const attemptTimeoutMs =
        (test.timeout_ms || 10000) * TIMEOUT_SCALE *
        (logContext.options.build === 'debug' ? DEBUG_BUILD_TIMEOUT_SCALE : 1)
    const timeoutMs = logContext.rerun ? attemptTimeoutMs * RERUN_TIMEOUT_FACTOR : attemptTimeoutMs
    // Every test on a host whose kernel reports CPU time runs under the wrapper that reports its
    // own: the command and its environment are unchanged, the wrapper reaps this test's tree and
    // puts the kernel's figure on a fourth pipe (test/tools/child-cpu.mjs). The cost of the
    // wrapper for the whole fast layer, measured on the host at -Jobs 8: 2.80 min for smoke + feat
    // against 2.60 min for the same 5,890 tests unwrapped.
    // A `camel` case reports its own CPU time on the fourth pipe (`CAMEL_CPU_REPORT_FD`, see
    // src/tools/camel-cli/cpu_report.cpp), so it starts directly instead of under a second node process,
    // which cost about as much as the small cases themselves. A program that ends on a signal reports
    // nothing; such a case has no CPU figure and its timeout margin is not judged.
    const reportsItself = CAN_READ_CHILD_CPU && toolName === 'camel' && !IS_WINDOWS
    const wrapForCpu = CAN_READ_CHILD_CPU && !reportsItself
    if (reportsItself) env.CAMEL_CPU_REPORT_FD = '3'
    // The wrapper is told which program to ask, rather than looked up beside the install under test:
    // the reading is a property of this host, and a case may name an install that holds no reader at
    // all -- a self-check's fixture install does exactly that (`golden-scope.test.mjs` names an empty
    // `camel` stand-in), and a wrapper that looked beside it would find no tool and report no figure.
    // `CAMEL_CHILD_CPU_TOOL` is the wrapper's own override (test/tools/child-cpu.mjs#toolPath).
    if (wrapForCpu) env.CAMEL_CHILD_CPU_TOOL = CHILD_CPU_READER
    // The compiler's thread count is a command-line option, not an environment variable
    // (`src/tools/camel-cli/config.cpp`: `-t/--threads`, `Run::maxThreads`), so a plan that wants
    // more than one core writes it there, at `${cores}`. The runner does not insert it: `camel
    // check`/`inspect` refuse a setting written before their name, and `count.*` reads the pool's
    // own size from it, and inserting it turns cases of check_command/threads red.
    const launch = wrapForCpu
        ? { command: process.execPath, args: [CHILD_CPU_TOOL, '--', toolExe, ...args] }
        : { command: toolExe, args }
    // The case's slot is one of the run's own permits, taken before it starts and given back when its
    // process has ended; nothing of the case's takes a permit of its own.
    let niceValue = 0
    // A case that declares `cores = N` starts with an affinity mask of N cores held from the runner's
    // own cores, so the program's `hardwareThreadCount()` is N and its pool is N wide; the cores are
    // held until its process has ended. A case that declares nothing keeps the runner's mask. Where
    // the host has no `taskset` (or no affinity record) the case is not pinned and its record says so.
    const declaredCores = Number.isInteger(test.cores) && test.cores >= 1 ? test.cores : null
    const corePool = declaredCores !== null ? runnerCorePool() : null
    const pinnedCores = corePool ? await corePool.acquire(declaredCores) : null
    const spawned = pinnedCores ? pinnedLaunch(launch.command, launch.args, pinnedCores) : launch
    const proc = await runProcess(spawned.command, spawned.args, {
        // The checkout root, and not the test's scratch directory, because `${test_tmp}` is a
        // *repository-relative* path (docs/test-plans.md, "Test Scratch"): a plan writes
        // `ONNX_OUT=${test_tmp}/m.onnx`, and a program started anywhere but here resolves that one
        // level deeper, under its own cwd. Measured with `cwd: scratch` here: 98
        // failures in `feat/modules` against 3 on the base and every one of the 95 new ones
        // `ENOENT ... /tmp/test/run-<pid>/<plan>/<test>/<file>`, because the model had been written
        // to `<scratch>/tmp/test/...` while the verification script looked for the absolute path.
        // A program that writes a *bare* relative path therefore still writes into the checkout, and
        // the thing that answers for it is the `[TREE]` line at the end of the run
        // (test/tools/tree-guard.mjs): it names the path and the test that was running when it
        // appeared. The one test that did this -- the sweep that runs a compiler over every case in
        // the tree -- starts each of those programs in its own directory instead
        // (scripts/check-plan-refs.mjs).
        cwd: REPO_ROOT,
        env,
        timeoutMs,
        marks,
        cpuReport: wrapForCpu || reportsItself,
        // Only this half of the CPU-reporting cases is asked to end with SIGTERM first: the wrapper's
        // child is a node process whose own exit is not where the figure is written.
        selfReported: reportsItself,
        nice: niceValue,
    }).finally(() => {
        if (pinnedCores) corePool.release(pinnedCores)
    })
    // The test program is gone, so the slot has done its job. Everything left -- resuming from the
    // child's `close` event, normalizing and asserting on what it printed, the verification script,
    // removing the scratch directory -- is the runner's own work. Measured over eight runs of the
    // smoke + feat fast layer at -Jobs 8: 255-532 s of all held slot time had no child in it (a
    // median of 280 s, 28% of the run's slots), and 213-488 s of that was the verification script
    // (1,920 scripts booting node, 88-145 ms each) and the `skip_unless` probes; the runner's own
    // steps in the slot were 2.9-4.4 s together.
    // A `parallel = false` test passes no hook and keeps its slot to the end (see executePlans).
    if (typeof logContext.releaseSlot === 'function') logContext.releaseSlot()
    const cpuReading = wrapForCpu || reportsItself
        ? readCpuReport(
              proc.cpuReport,
              reportsItself ? 'camel itself (src/tools/camel-cli/cpu_report.cpp)' : 'test/tools/child-cpu.mjs',
          )
        // Nothing was wrapped, because this host has no reading to take: the reason is still
        // recorded, so that `cpu_ms: null` never has to be read as `0` by whoever opens the record
        // later.
        : { cpuMs: null, reason: `no reading was taken: ${NO_CPU_TIME_SKIP}` }
    const raw = {
        command: `${toolExe} ${args.join(' ')}`.trim(),
        coresDeclared: declaredCores,
        // The mask the case itself reported, where it reported one: the scheduler prints it in the
        // same line as its grain counts, from the mask it read (`sched_getaffinity`). A case that
        // reports none (a tool that is not the scheduler, a build that keeps no counts) records
        // null -- the cores this runner pinned it to are the request, not the reading, and the two
        // are not the same number when the host had fewer to give.
        maskCores: caseMaskCores(`${proc.stdout}${proc.stderr}`),
        // The width this runner asked for: the cores it pinned the case to, or the cores the run
        // had. It is a request and not a reading -- the host may give fewer, and only the case can
        // say what it got -- so it is recorded beside the case's own number, not in place of it.
        pinnedCores: pinnedCores ? pinnedCores.length : null,
        exitCode: proc.status,
        signal: proc.signal,
        timedOut: proc.timedOut,
        killedPid: proc.killedPid || null,
        errorMessage: proc.error ? proc.error.message : null,
        wallMs: proc.wallMs,
        stdout: proc.stdout,
        stderr: proc.stderr,
        // How far the child got before the runner last looked: the two pipes counted apart, in bytes,
        // so a case the bound ended can be told as "nothing had come out" or "it was still printing".
        stdoutBytes: proc.stdoutBytes,
        stderrBytes: proc.stderrBytes,
    }
    raw.output = `${raw.stdout}${raw.stderr}`

    const normalized = {
        stdout: applyNormalizers(raw.stdout, test.normalizers, { installRoot }),
        stderr: applyNormalizers(raw.stderr, test.normalizers, { installRoot }),
        output: applyNormalizers(raw.output, test.normalizers, { installRoot }),
    }

    const costFields = costRecord({ cpuMs: cpuReading.cpuMs, timeoutMs })

    const result = {
        ...raw,
        normalized,
        wallMs: raw.wallMs,
        timeoutMs,
        benchmark: null,
        diagnostics: parseDiagnostics(raw.output),
        testTmp: scratch,
        testTmpRelative: scratchRelative,
        // Set before validation: the verify script payload carries this as `case_path`, and the
        // script that normalizes a source path out of its output needs it.
        casePath,
        // The CPU cost reading, for every test: the figure the wrapper reported (null where this
        // host reports none), the line the cost verdict was read against and the room left under it
        // (see `costRecord`). meta.json and the verify payload carry all of it, so "how far from
        // red" is in the record and not only inferable from a bound somebody has to know to divide
        // by four.
        // `cpuMs` and the sentence that goes with it: the figure the wrapper reported, or the
        // reason this platform has none (`cpuReadingRecord`). meta.json, the verify payload and the
        // per-case timing record all carry the pair, so a null figure always travels with its why.
        ...cpuReadingRecord({
            cpuMs: cpuReading.cpuMs,
            cpuReason: cpuReading.reason,
            canReadCpu: CAN_READ_CHILD_CPU,
        }),
        cpuReason: cpuReading.reason,
        ...costFields,
        // The card the runner chose for this test, if it chose one: which card a GPU test ran on
        // is what makes its result readable later, and it is not derivable from the output.
        cudaDevice: test.__cudaDevice || null,
    }

    if (test.kind === 'benchmark' && raw.stdout) {
        result.benchmark = benchmarkFromJson(raw.stdout)
    }
    // Everything above is the runner turning the child's bytes into a result: resuming from the
    // `close` event, normalizing the two streams, parsing the diagnostics. It all happens on the
    // runner's thread, after the child is gone, while the slot is still held.
    if (logContext.clock) logContext.clock.normalizedAt = performance.now()

    // The verification reads this test's output: executePlans removes the scratch directory
    // only after this returns.
    // A compile-only run has no output to hold the entry's assertions to: what it asks is whether
    // the program builds, and the entry's own expectations -- stdout, exit code, diagnostics -- are
    // the name of a run that did not happen. So the verdict is the compiler's alone, and it names
    // the case that failed to build.
    const expectsRefusal = typeof test.expect_exit === 'number' && test.expect_exit !== 0
    if (test.__notJudged) result.notJudged = true
    // The sweep answers one question, so it has two columns and no third: a program that does not
    // compile is the question, and everything the entry would have judged besides compiling is
    // "not this question" -- never a failure, and never silently dropped either, because a red
    // nobody explains gets read as a defect.
    let failures = logContext.options.compileOnly
        ? test.__notJudged || result.exitCode === 0 || expectsRefusal
            ? []
            : [
                  `does not compile (${test.case}): ` +
                      ((result.output.match(/^error\[[^\n]*/m) || [''])[0] ||
                          describeExit(result)),
              ]
        : await validateTest(test, result, { ...logContext, scope })
    if (failures.length === 0 && failures.skipReason) {
        // The target of the comparison was skipped, so there is nothing to compare with: this test is
        // skipped for the same host condition, not failed for a missing target.
        return { ...result, failures: [], status: 'skip', reason: failures.skipReason, notComparable: null }
    }
    // A timeout is a pass condition, so it is only a real bound when the test finishes with room to
    // spare. The room is measured in the work's own currency -- the CPU time the kernel charged this
    // test's process tree -- and not in the wall clock, which on a shared host belongs to whoever
        // else is running. This is the reading the margin rule is judged on, and the reason the wrapper
    // runs for every test.
    //
    // What the rule cannot read it does not guess, and it does not borrow the wall clock: on a host
    // with no /proc/self/stat there is no CPU figure for any test, so the margin is skipped there
    // with that reason (NO_CPU_TIME_SKIP, said once at the start and counted at the end) instead of
    // being read off a clock that measures the neighbours. Where the figure is available and a
    // test's reading did not arrive, the test fails rather than passing on a bound whose room
    // nothing examined: a margin that cannot be read is not a margin. A test whose own CPU exceeds
    // its wall clock is multi-threaded work: the reading sums its threads, so this rule reads the
    // work, not the schedule. Measured over the whole fast layer: 21 of 5,873 tests
    // used more CPU than their wall clock (all ONNX-runtime, dlpack and fuzz cases), and every test
    // in the layer had at least four times its own CPU time of room under its timeout, so no bound
    // in the layer is read differently in a green run than it was before this rule.
    let notComparable = null
    // The host figures are read where the reading is judged, and recorded with it: a verdict
    // quoted months later without the load it was taken under is a number without its window
    // (`loadClassOf`, `readLoadInputs`).
    const load = readLoadInputs()
    const loadRecord = loadClassOf(load)
    if (failures.length === 0) {
        const margin = timeoutMarginVerdict({
            cpuMs: cpuReading.cpuMs,
            cpuReason: cpuReading.reason,
            wallMs: result.wallMs,
            timeoutMs,
            canReadCpu: CAN_READ_CHILD_CPU,
            endedUnreported: reportsItself && (raw.signal !== null || raw.timedOut || raw.exitCode !== 0),
            load,
        })
        // ailure is the absent-reading shape only: a reading over the line is a reading
        // (	imeoutMarginVerdict), so nothing here turns it into a red.
        if (margin.failure) {
            failures.push(margin.failure)
        }
        if (margin.overLine) {
            // A reading over the line, kept and said, and not a verdict: the row stays green
            // (`timeoutMarginVerdict`). Recorded so the run's own output names which cases crossed
            // it and by how much, and so a later reader of `summary.json` is not left to guess
            // whether the figure was read at all.
            result.marginOverLine = margin.overLine
        }
        if (margin.notComparable) notComparable = margin.notComparable
        if (margin.skipped) {
            // Recorded on the test, so a reader of this run's records sees that its bound was never
            // judged rather than that it passed a judgement.
            result.marginSkipped = margin.skipped
            marginSkippedTests++
        }
    }
    // The bound is a safety net: it ends the child whatever this rule can read, and that is unchanged.
    // What the kill is read as is the question here, and it is asked only of a case the bound is the
    // whole of: one failure, and it is the exit shape the bound produced. A case that also failed an
    // assertion, or whose verification said no, is red whatever the host was carrying -- the kill did
    // not make that reading, and dropping it here would be laundering a red into the third state. The
    // rule itself is `timeoutKillVerdict`; this is where its answer is applied.
    let killedNotComparable = null
    if (result.timedOut === true && failures.length === 1 && failures.kind === 'exit') {
        const kill = timeoutKillVerdict({
            cpuMs: cpuReading.cpuMs,
            cpuReason: cpuReading.reason,
            timeoutMs,
            canReadCpu: CAN_READ_CHILD_CPU,
            load,
            // How far the case got before the bound ended it, in bytes on each pipe: the row records
            // it, and the sentence below carries it so "no progress" and "in flight" are told apart
            // where the verdict is read.
            progress: { stdoutBytes: raw.stdoutBytes, stderrBytes: raw.stderrBytes },
        })
        if (kill.progress) result.timeoutProgress = kill.progress
        if (kill.notComparable) {
            killedNotComparable = kill.notComparable
            // The failure was the kill's, and the kill is now a reading of the host: the row is the
            // third answer, so the failure it carried is not a red any more and the sentence below
            // is what says why.
            failures = []
        }
    }
    if (killedNotComparable && !notComparable) notComparable = killedNotComparable
    // A case that declared more cores than its process was allowed ran narrower than it asked: what
    // it read is not what the entry measures, so the case is not passed -- the reading is not taken.
    const narrowMask = narrowMaskReason(result.coresDeclared, result.maskCores)
    if (!notComparable && narrowMask) notComparable = `cores=${result.coresDeclared} mask=${result.maskCores}: ${narrowMask}; the reading is not taken`
    // `notcomparable` is a third answer, not a shade of `pass`: the case went neither wrong nor
    // right, its own field counts it, and `isRedStatus` does not. A real failure still wins -- the
    // margin verdict only reaches here when nothing else failed, and the kill rule only when the
    // bound was the whole of the failure.
    const status = failures.length === 0 ? (notComparable ? 'notcomparable' : 'pass') : 'fail'
    // Why this case is red, in one word, decided here and nowhere else, because this is where each
    // fact is still a fact: the bound's (`timedOut` -- the runner ended the child, whatever the
    // platform reports for that kill), the signal's (the child died of one), and otherwise the kind
    // of check that said no, which `validateTest` puts on the failures (`exit` for how the process
    // ended, `assertion` for what it said). A timed-out child is often reported as signalled too, so
    // the bound is read first: saying "signal" there would name the kill the runner itself sent.
    // `cpu-margin` is a reason only a record written before the margin became a reading carries;
    // this runner writes no such row.
    let redReason = null
    if (failures.length > 0) {
        if (result.timedOut === true) redReason = 'timeout'
        else if (result.signal !== null && result.signal !== undefined) redReason = 'signal'
        else if (logContext.options.compileOnly) redReason = 'exit'
        else redReason = failures.kind === 'exit' ? 'exit' : 'assertion'
    }
    const comparisonOnly = failures.comparisonOnly === true
    return { ...result, failures, status, notComparable, load: loadRecord, redReason, comparisonOnly }
}

/**
 * One test's record. The plan and the case are deliberately not copied in: they used to be, once
 * per test, and nothing read either copy back. `run.json` at the run root carries the revision and
 * the list of plans this run selected, and this test's own `meta.json` carries `plan_path` and
 * `case_path`, so what produced this output is recorded by name rather than by a duplicate of a
 * file the checkout still holds. The copies were also the bulk of a run directory: the same plan
 * file was rewritten once for every test in it. See test/tools/runner-output.mjs, and
 * docs/test-plans.md, "Runner Output".
 */
/** The directory one test's log files go into: `<run>/<attempt>/<status>/<plan>/<test>/`. */
function logPathOf(plan, test, status, logDir, attempt = '') {
    return path.join(logDir, attempt, status, sanitizeSegment(plan.id), sanitizeSegment(test.name))
}

function writeLogFiles(plan, test, result, status, logDir, attempt = '', keepOutput = false) {
    const statusDir = logPathOf(plan, test, status, logDir, attempt)
    ensureDir(statusDir)
    // A green case keeps its verdict and its timing and not the text it printed; a red one, a crash and
    // a reading keep everything. The list is `caseTextFiles`'s, so the rule lives in one place.
    if (caseTextFiles(status, result, { keepOutput }).length) {
        fs.writeFileSync(path.join(statusDir, 'stdout.txt'), result.stdout)
        fs.writeFileSync(path.join(statusDir, 'stderr.txt'), result.stderr)
        fs.writeFileSync(path.join(statusDir, 'output.txt'), result.output)
        if (result.verification) {
            fs.writeFileSync(path.join(statusDir, 'verify_stdout.txt'), result.verification.stdout)
            fs.writeFileSync(path.join(statusDir, 'verify_stderr.txt'), result.verification.stderr)
        }
    }
    fs.writeFileSync(
        path.join(statusDir, 'meta.json'),
        JSON.stringify(
            {
                plan_id: plan.id,
                test: test.name,
                case_path: result.casePath,
                status,
                failure_note: test.failure_note || null,
                failures: result.failures,
                diagnostics: result.diagnostics,
                perf_budget_platform: test.perf_budget_platform || null,
                metrics: result.benchmark
                    ? {
                        mean_ms: result.benchmark.mean_ms,
                        ci95_ms: result.benchmark.ci95_ms,
                    }
                    : { wall_ms: result.wallMs },
                command: result.command,
                cores_declared: result.coresDeclared ?? null,
                mask_cores: result.maskCores ?? null,
                // The width the runner asked for, beside the width the case read: `pinned_cores`
                // is the request and `mask_cores` is the reading, so a record that says
                // `pinned_cores: 8, mask_cores: null` says the case did not report and the request
                // was eight.
                pinned_cores: result.pinnedCores ?? null,
                exit_code: result.exitCode,
                signal: result.signal,
                timed_out: result.timedOut,
                killed: result.timedOut ? result.killedPid || null : null,
                // wall_ms is how long it ran before it was ended, not how long the runner waited.
                error_message: result.errorMessage,
                verification: result.verification
                    ? {
                        source_kind: result.verification.sourceKind,
                        script_path: result.verification.scriptPath,
                        command: result.verification.command,
                        ok: result.verification.ok,
                        exit_code: result.verification.exitCode,
                        signal: result.verification.signal,
                        timed_out: result.verification.timedOut,
                        error_message: result.verification.errorMessage,
                    }
                    : null,
                wall_ms: result.wallMs,
                timeout_ms: result.timeoutMs ?? null,
                // The second attempt of a case whose first attempt timed out, as its own record:
                // which attempt this is, the load it was taken under, and the first attempt's own
                // facts. Nested rather than merged into the fields above, because `timed_out: true`
                // beside this one would otherwise have to mean either "this attempt" or "the case",
                // and a field with two meanings is not a record.
                rerun: result.rerun ?? null,
                // The CPU reading every test records: the figure the kernel charged its own process
                // tree. The wall clock above is provenance, not the bound.
                cpu_ms: result.cpuMs ?? null,
                // Where that figure came from, or the sentence saying why this platform has none.
                // Beside `cpu_ms` so that a null is never read as "this case cost nothing": the
                // record answers "nobody can measure it here" in words.
                cpu_reading: result.cpuReading ?? null,
                // The same reading every test now records, with the line it was judged against and
                // how many times it fits under that line: `cpu_limit_ms` is `timeout_ms / 4` (the
                // timeout margin's line), `cpu_margin_basis` names that rule, and `cpu_margin_x`
                // is `cpu_limit_ms / cpu_ms` (1.0 is the line, null where there is no reading or the
                // reading is 0 ms). Read together they answer "how far from red" for a green test,
                // which is what the record could not answer before.
                cpu_limit_ms: result.cpuLimitMs ?? null,
                cpu_margin_x: result.cpuMarginX ?? null,
                cpu_margin_basis: result.cpuMarginBasis ?? null,
                // Set where this host reports no CPU time: the test's timeout margin was not judged
                // at all, and this says why (NO_CPU_TIME_SKIP) instead of leaving a pass that looks
                // like a judged one.
                margin_skipped: result.marginSkipped ?? null,
                // Why there is no CPU figure, when there is none. `cpu_ms: null` on its own reads as
                // "used no CPU", which on a host with no /proc/self/stat is exactly backwards, so the
                // reason is written next to the null instead of being left to a console line.
                cpu_reason: result.cpuReason ?? null,
                // The card this test was given when it did not name one (`cuda_free_device`):
                // ordinal, uuid and the memory reading the choice came from.
                cuda_device: result.cudaDevice ?? null,
                // A driver out-of-memory retry, when there was one: the card that refused, the card
                // tried after the wait, the wait, and how many attempts the case took. Null when the
                // case was not retried.
                gpu_oom: result.gpuOom ?? null,
                // This test's plan, the plan that ran it. For a `[[sweeps]]` copy these are the
                // sweep's own, and `source_plan` / `source_test` name what was copied.
                plan_path: test.__planPath,
                sweep: test.__sweep ?? null,
                source_plan: test.__sweepSource ? test.__sweepSource.plan_path : null,
                source_plan_id: test.__sweepSource ? test.__sweepSource.plan_id : null,
                source_test: test.__sweepSource ? test.__sweepSource.test : null,
                test_tmp: result.testTmpRelative || null,
            },
            null,
            2
        )
    )
    // The log files are written while no test's slot is held, on the one thread every test shares:
    // `printResult` times the call and records the window, because the cost is paid by whichever
    // slots the write blocked, not by the test whose log it is.
}

/**
/**
 * A test with `backends = ["nvm", "fvm", ...]` is one test per back end, named
 * `<name>.<backend>`, in that order. `${backend}` in its `args` is the pass list `run_<backend>`
 * of test/vars.toml. Every assertion of the entry holds for each of them; in addition, each back
 * end after the first must equal the first on the fields listed in `backends_agree`. A back end
 * listed in `known_fail` is expected to fail (see main).
 *
 * A test with no `backends` list is one run, and its mark is `known_fail = true`. The mark used to
 * be read *after* the early return for that shape, so `known_fail` on such a test did nothing at
 * all: the case failed, the run went red, and the mark was never mentioned. The defect was found
 * and fixed the one case where it showed -- by giving that case a `fvm` back end so the mark
 * applied -- which fixed the symptom; the author's 01:50 ruling asked for the mechanism. Now the
 * shape decides how the mark is written, and a mark written in the other shape's words is refused
 * by name instead of being ignored.
 */
function expandBackends(test) {
    const expanded = expandAllBackends(test)
    if (backendFilter === null) {
        // No limit: every copy this case declared runs, so every name it carries is a back end read.
        for (const one of expanded) if (one.__backend) backEndsRead.add(one.__backend)
        return expanded
    }
    // Keep the listed back ends, in the entry's own order. The first one kept is the reference the
    // others agree with, so a list that leaves out the entry's first back end moves the reference
    // to the first one that stays. An entry that was not expanded carries no `__backend` and stays.
    // An entry none of whose back ends is listed (a case written for one back end the list does not
    // name) runs as written: the list chooses among copies, and does not delete a case.
    const chosen = expanded.filter((one) => !one.__backend || backendListed(one.__backend))
    const kept = chosen.length > 0 ? chosen : expanded
    // The copies this limit leaves out do not run at all. They are recorded here, by plan and name,
    // so the run can say how many there were and which back ends they were: a total that quietly
    // leaves them out reads like a complete one, and "the case is green" and "the case never ran" are
    // the two readings this runner must never let look alike.
    if (chosen.length > 0) {
        for (const one of expanded) {
            if (one.__backend && !backendListed(one.__backend)) backEndsNotSelected.set(`${one.__planId}/${one.name}`, one)
        }
    } else {
        // Nothing the list names is declared here, so the entry runs as written (`kept` above). The
        // summary still owes the reader this: `back end not selected` stays 0, and a line that said
        // only that would read as "the back end that was asked for carried this case".
        for (const one of expanded) {
            if (one.__backend && Array.isArray(one.backends) && one.backends.length > 0) {
                backEndsRanAsWritten.set(`${one.__planId}/${one.name}`, one)
            }
        }
    }
    const [first] = kept
    if (first?.__backend && first.__backendReference) first.__backendReference = null
    for (const one of kept.slice(1)) {
        if (one.__backend && first.__backend) one.__backendReference = first.name
    }
    // The copies that stay are the back ends this run reads: named here, at the one place that decides.
    for (const one of kept) if (one.__backend) backEndsRead.add(one.__backend)
    return kept
}

let backendFilter = null

/**
 * The back end copies `limitBackends` left out of this run, by `<plan id>/<case name>`. They are not
 * run, and they are not silently dropped either: the summary counts them as skipped and names the back
 * ends, and the reading's record is made from this summary, so a reader can tell a short
 * reading from a complete one. Filled by `expandBackends`, which is the one place that decides.
 */
const backEndsNotSelected = new Map()

/**
 * The back ends this run actually read, by name, in the form the cases carried them (`fvm`, `inline_jit`
 * and so on). Filled by `expandBackends`, which is the one place that decides what runs, and recorded in
 * the summary as `backendsRead` / `backendsCovered`: `--backends all` is not a name a reader can count,
 * so the record says the names instead, and a limit that chose two of four says two.
 */
const backEndsRead = new Set()

/**
 * The copies that declare back ends and were asked for a set that names none of them: the limit
 * leaves every copy out, and `expandBackends` runs the entry as written. Recorded apart from
 * `backEndsNotSelected`, because the two readings differ: one is a copy the list chose away from,
 * the other is a case the list never reached. Folding them together would let "ran as written on
 * nvm" read as "the asked-for fvm carried this case".
 */
const backEndsRanAsWritten = new Map()

/** A back end is listed by its own name or by one of the `_`-separated words of it (`inline_jit` by `jit`). */
function backendListed(name) {
    return backendFilter.has(name) || name.split('_').some((word) => backendFilter.has(word))
}

/**
 * Limit the back ends of every entry loaded after this call to the listed ones; null lifts the
 * limit. Exported for the callers that count or list cases under the same limit a run has.
 */
export function limitBackends(list) {
    backendFilter = list === null || list === undefined ? null : new Set(list)
}

/**
 * Whether `name` is a back end: one of the `run_<name>` keys of test/vars.toml, which is what
 * `expandAllBackends` appends to an entry's name. Exported for the callers that split a measured case
 * name into the plan and entry the moved-entries table keeps: the suffix is read out of this
 * vocabulary, not guessed at the last dot of the name.
 */
export function isBackEndName(name) {
    if (typeof name !== 'string' || name.length === 0) return false
    const vars = fs.existsSync(VARS_PATH) ? parseTomlFile(VARS_PATH) : {}
    return vars[`run_${name}`] !== undefined
}

/**
 * Whether `name` is a back end copy (`run_<name>` is in test/vars.toml) that the limit set by
 * `limitBackends` leaves out. A name that is no back end, or no limit set, is not left out. Exported
 * for the callers that compare one reading with another and have to tell a copy the limit did not
 * choose from a case that is gone.
 */
export function backendCopyLeftOut(name) {
    if (backendFilter === null) return false
    return isBackEndName(name) && !backendListed(name)
}

function expandAllBackends(test) {
    const marked = test.known_fail ?? false
    if (!Array.isArray(test.backends)) {
        if (marked === false || (Array.isArray(marked) && marked.length === 0)) return [test]
        if (marked !== true) {
            throw new Error(
                `known_fail on ${test.name} names back ends (${JSON.stringify(marked)}), but the test has no ` +
                    `backends list, so no back end of that name runs here: write known_fail = true`,
            )
        }
        // The single-run shape pins its fragment the same way the back-end shape below does: this
        // one returned the entry before reading the field, so an entry with `known_fail = true`,
        // no `known_fail_msg` and no `backends` was reported as `known failure changed its mind:
        // expected "undefined"` -- a correct known failure turned into a hard failure by a pin
        // nobody wrote. `docs/test-plans.md` says the field is legal to omit, and this is the line
        // that makes that true for both shapes.
        return [{
            ...test,
            __knownFail: true,
            __knownFailMsg: typeof test.known_fail_msg === 'string' ? test.known_fail_msg : null,
            // The sentence that ends the red, carried out of the plan file so the run's closing
            // roster can print it beside the name. Absent unless the plan writes one, like
            // `__knownFailMsg`: the mechanism grew by pinning cases one at a time, and a mark
            // written before the field existed stays legal and reads as `(no end condition)`.
            __knownFailEndsWhen: knownFailEndCondition(test.known_fail_ends_when),
        }]
    }
    if (marked === true) {
        throw new Error(
            `known_fail on ${test.name} is true, but the test has backends: name the back ends that fail`,
        )
    }
    if (marked !== false && !Array.isArray(marked)) {
        throw new Error(`known_fail on ${test.name} must be true or a list of back ends; it is ${JSON.stringify(marked)}`)
    }
    const knownFail = new Set(marked === false ? [] : marked)
    for (const backend of knownFail) {
        if (!test.backends.includes(backend)) {
            throw new Error(`known_fail names '${backend}', which is not in backends of ${test.name}`)
        }
    }
    return test.backends.map((backend, index) => ({
        ...test,
        name: `${test.name}.${backend}`,
        __backend: backend,
        __backendReference: index === 0 ? null : `${test.name}.${test.backends[0]}`,
        __knownFail: knownFail.has(backend),
        // Absent unless the plan pins one, so every mark written before this field existed stays
        // legal: the mechanism grows by pinning cases one at a time, never by a migration.
        __knownFailMsg: typeof test.known_fail_msg === 'string' ? test.known_fail_msg : null,
        __knownFailEndsWhen: knownFailEndCondition(test.known_fail_ends_when),
    }))
}

/**
 * An entry that runs over more than one back end must put `${backend}` in its final `args`
 * (after `[defaults]` is applied). An entry that writes its own `args` replaces the default, and
 * without the variable every copy runs the same command with no back end pass: the plan is green
 * while the case never ran on most of the back ends.
 */
function requireBackendArg(test, planPath) {
    if (!Array.isArray(test.backends) || test.backends.length < 2) return test
    const args = Array.isArray(test.args) ? test.args : []
    if (args.some((arg) => String(arg).includes('${backend}'))) return test
    throw new Error(
        `${planLabel(planPath)}: test '${test.name}' runs over back ends [${test.backends.join(', ')}] ` +
            `but its args do not contain '\${backend}', so every back end runs the same command`,
    )
}

/**
 * The entries of one plan file as written, `[defaults]` merged into each, before any back-end
 * expansion or sweep. Exported for scripts that count or classify entries: with `testTier` and
 * `planLayer` this is the one reading of what an entry's kind, pins and layer are, so a script
 * does not parse a plan file a second way and miss the inheritance.
 */
export function loadPlanEntries(planPath) {
    const doc = parseTomlFile(planPath)
    validatePlanSchema(doc, planPath)
    const planId = doc.id || path.basename(planPath, '.plan.toml')
    const defaultsBuild = doc.defaults ? doc.defaults.build : undefined
    const entries = (doc.tests || [])
        .map((test) => ({
            ...(doc.defaults || {}),
            ...test,
            __planPath: planPath,
            __planId: planId,
            // The entry's own list wins over `[defaults]`'s, which wins over the file's: a plan that runs
            // as a whole on one build except for two entries says so once and twice, and `[defaults]` is
            // an entry's list too — a `build` written there must be the one the entry gets, not a line the
            // schema accepts and then ignores.
            __build: test.build !== undefined ? test.build : defaultsBuild ?? doc.build,
            __buildFrom: test.build !== undefined ? 'entry' : defaultsBuild !== undefined ? 'defaults' : 'plan',
        }))
    return { doc, entries }
}

/**
 * The tests of one plan file, own and backend-expanded. Exported because the plan inventory
 * (`scripts/plan-inventory.mjs`) must see the same tests this runner selects: two readings of a
 * plan file drift, one of them silently.
 */
export function loadPlanTests(planPath) {
    const { doc, entries } = loadPlanEntries(planPath)
    const tests = entries
        .map((test) => requireBackendArg(test, planPath))
        .flatMap(expandBackends)
    return { doc, tests }
}

/**
 * A plan the schema rejected. It becomes one failing test of that plan, so the rest of the run
 * still runs and reports; the failure names the plan file, the test and the key. Silently
 * dropping the plan would hide exactly the defect this exists to expose.
 */
function invalidPlan(planPath, error) {
    const id = path.basename(planPath, '.plan.toml')
    return {
        id,
        __planPath: planPath,
        __error: error.message,
        tests: [{
            name: '<invalid plan>',
            kind: 'behavior',
            case: path.basename(planPath),
            args: [],
            __planPath: planPath,
            __planId: id,
            __planError: error.message,
        }],
    }
}

/**
 * A `[[sweeps]]` entry of a plan runs the tests of other plans again under an extra
 * environment, with all their assertions:
 *
 *   [[sweeps]]
 *   name = "verify"                     # named "<name>:<source plan id>:<original name>"
 *   plans = ["../modules", "../linear"] # plan files or directories, relative to this plan
 *   exclude = ["modules/onnx"]          # substrings of plan paths that are left out
 *   args = ["--gc-check", "verify=both"]
 *   skip_args_prefix = "--gc-"           # leave out tests that already name such an option
 *   timeout_scale = 20
 *
 * No plan in the tree files one today: the one that did swept with `--gc-check poison`, and that
 * mode went with the moving heap (V1 of internal/work/release-0-3-0/value-repr.cn.md). The
 * format is still read, and it is how a property that every program must keep is checked against
 * whatever the other plans exercise
 * later: every test of the `camel` tool is copied, whatever it expects -- a program that runs to
 * completion, a stored picture, or a diagnostic, a refusal or a fault it expects to see. A
 * benchmark (it carries a budget, not a property) and a differential test (it compares two runs to
 * each other, not one run to its assertions) are left out, and so is a test that sets
 * `sweep = false`.
 */
const SWEPT_KINDS = new Set(['behavior', 'snapshot', 'negative'])

/**
 * The plan files one `[[sweeps]]` entry reads: its `plans` entries, minus `exclude`, minus the plan
 * that lists the sweep, one copy each -- a plan named twice (a directory target and a file inside
 * it, say) is one source, because two expansions of it would be two copies with the same name and
 * the same work.
 */
export function sweepSources(sweep, planPath) {
    const exclude = (sweep.exclude || []).map((item) => String(item))
    return [...new Set(sweep.plans
        .flatMap((entry) => walkPlans(path.resolve(path.dirname(planPath), entry)))
        .filter((source) => source !== planPath)
        .filter((source) => !exclude.some((item) => source.split(path.sep).join('/').includes(item))))]
        .sort()
}

/**
 * Why this sweep leaves a source test out, or null when it copies the test. One function for the
 * question, so that the count of what a sweep covers (`negativeSweepAccounting`) cannot answer it
 * differently from what the sweep runs.
 */
function sweepExclusion(sweep, test) {
    if (!SWEPT_KINDS.has(test.kind)) return `kind ${test.kind}`
    if (test.sweep === false) return 'sweep = false'
    if (test.__knownFail) return 'known_fail'
    if ((test.tool || 'camel') !== 'camel') return 'not the camel tool'
    // A sweep that sets its own options skips a source test that already names one of them: the
    // copy would otherwise say --gc-check verify=both ... --gc-check verify=both and the parser
    // would see the option twice.
    const own = (test.envs || []).map((entry) => String(entry))
    if (sweep.skip_env_prefix && own.some((entry) => entry.startsWith(sweep.skip_env_prefix))) {
        return 'names the sweep\'s variable'
    }
    const ownArgs = (test.args || []).map((entry) => String(entry))
    if (sweep.skip_args_prefix && ownArgs.some((entry) => entry.startsWith(sweep.skip_args_prefix))) {
        return 'names the sweep\'s option'
    }
    // Options are read by a run: the words go in front of its entry file. A test that asks the
    // compiler (`check`, `inspect`, `--version`) has no run to put them in front of, and they would
    // land on the wrong parser.
    const RUNDRIVING = new Set(["${case}", "--timeit", "--diag-format"])
    if ((sweep.args || []).length > 0 && !RUNDRIVING.has(ownArgs[0])) return 'does not drive a run'
    return null
}

export function expandSweeps(doc, planPath) {
    const out = []
    for (const sweep of doc.sweeps || []) {
        if (!sweep.name || !Array.isArray(sweep.plans)) {
            throw new Error(`a [[sweeps]] entry of ${planPath} needs a name and plans`)
        }
        const scale = Number.isFinite(sweep.timeout_scale) ? sweep.timeout_scale : 1
        // `sample = N` keeps N tests per source plan in the `sample_tier` layer (default fast) and puts the rest in
        // the milestone layer: the default developer run still checks the property against every
        // plan, and the full sweep (every eligible test) is `--tier milestone` away. The
        // sample prefers a test that runs the program to completion, since that is the one that
        // exercises the most of the collector; a plan of negative tests still contributes one.
        //
        // The sample is risk-based: a source plan whose `tags` contain one of `risk_tags` keeps
        // `risk_sample` tests (collections, closures and iterators move objects across
        // safepoints in more ways, so one sample is thin there), the rest keep `sample`.
        const fastSample = Number.isInteger(sweep.sample) && sweep.sample > 0 ? sweep.sample : 0
        const riskTags = new Set((sweep.risk_tags || []).map((tag) => String(tag)))
        // The layer the sampled copies land in (default `fast`); the copies the sample did not take are
        // `milestone` either way.
        const sampleTier = sweep.sample_tier === 'slow' ? 'slow' : 'fast'
        const riskSample = Number.isInteger(sweep.risk_sample) && sweep.risk_sample > 0 ? sweep.risk_sample : 0
        for (const source of sweepSources(sweep, planPath)) {
            const { doc: sourceDoc, tests: sourceTests } = loadPlanTests(source)
            const sourceDir = path.dirname(source)
            const sweepId = doc.id || path.basename(planPath, '.plan.toml')
            // A copy is named after the sweep, its source plan and the source test. The source
            // plan is part of the name because two plans may both have a test called `shapes`
            // without it the copies collide, and a back end waits for, and compares
            // against, whichever copy of its reference ran last. `id` is the plan's stable
            // identifier, unique across the run; the fallback matches loadPlanTests.
            const sourceId = sourceDoc.id || path.basename(source, '.plan.toml')
            const rename = (name) => `${sweep.name}:${sourceId}:${name}`
            const risky = (sourceDoc.tags || []).some((tag) => riskTags.has(String(tag)))
            const sampleCount = fastSample > 0 && risky && riskSample > fastSample ? riskSample : fastSample
            const eligible = []
            for (const test of sourceTests) {
                if (sweepExclusion(sweep, test) === null) eligible.push(test)
            }
            const sampled = new Set()
            if (sampleCount > 0) {
                const preferred = eligible.filter(
                    (test) => (test.expect_exit === undefined || test.expect_exit === 0) &&
                        test.expect_signal === undefined &&
                        test.tier !== 'slow' && test.tier !== 'milestone'
                )
                for (const test of [...preferred, ...eligible]) {
                    if (sampled.size >= sampleCount) break
                    sampled.add(test)
                }
            }
            for (const test of eligible) {
                const own = (test.envs || []).map((entry) => String(entry))
                out.push({
                    ...test,
                    name: rename(test.name),
                    envs: [...own, ...(sweep.envs || [])],
                    args: [...(sweep.args || []), ...(test.args || [])],
                    timeout_ms: (test.timeout_ms || 10000) * scale,
                    verify_timeout_ms: (test.verify_timeout_ms || 5000) * scale,
                    __backendReference: test.__backendReference ? rename(test.__backendReference) : null,
                    __sweep: sweep.name,
                    // A copy belongs to the plan that runs it, not to the plan it was copied from.
                    // Before this, a copy's `meta.json` named two different plans: `plan_id` was the
                    // sweep's (from the plan the entry lives under) and `plan_path` was the source's
                    // (`...test` carried the source's `__planPath` through), and every reader that
                    // aggregated cost by `plan_path` charged the copy to the source plan. Nothing is
                    // lost by owning it: the source stays in the copy's name
                    // (`<sweep>:<source plan id>:<source test>`) and in `__sweepSource`.
                    __planPath: planPath,
                    __planId: sweepId,
                    __sweepSource: { plan_path: source, plan_id: sourceId, test: test.name },
                    // A path in an entry is relative to the plan file that declares it, so the
                    // copied one is resolved here, against the source plan, while that is still
                    // known. An absolute path resolves to itself, which is why every other reader
                    // can keep resolving `case` against `__planPath`.
                    ...(typeof test.case === 'string' ? { case: path.resolve(sourceDir, test.case) } : {}),
                    ...(typeof test.golden === 'string' ? { golden: path.resolve(sourceDir, test.golden) } : {}),
                    ...(typeof test.verify_script_path === 'string'
                        ? { verify_script_path: path.resolve(sourceDir, test.verify_script_path) }
                        : {}),
                    ...(sampleCount > 0 ? { tier: sampled.has(test) ? sampleTier : 'milestone' } : {}),
                })
            }
        }
    }
    return out
}

/**
 * What the tree's `[[sweeps]]` entries cover and what they leave out, counted through the same two
 * functions the expansion uses (`sweepSources`, `sweepExclusion`): `declared` `negative` entries in
 * the source plans of a sweep, `swept` copies of them, `excluded` the rest, and the reason each
 * excluded one fell out. `reason` says which reading the code implements -- `a` when a `negative`
 * entry is copied like any other test, `b` when its kind is left out -- so that the coverage a
 * comment claims and the coverage the code has cannot move apart without this line moving.
 *
 * The line is a reading and not a decision: the runner prints it from its self-test and asserts
 * nothing about the numbers, only that they are printed. It exists because the two did move apart
 * once: `expandSweeps` left `negative` out from the sweep's first commit while its comment named
 * only benchmarks and differential tests as left out, so 1258 entries of the sweep's source plans
 * were declared `negative` and never copied, and no count, summary or gate line said so -- the
 * missing copies were green because they had not run.
 */
export function negativeSweepAccounting(planPaths) {
    const counts = {
        declared: 0,
        swept: 0,
        reasons: new Map(),
        reason: SWEPT_KINDS.has('negative') ? 'a' : 'b',
    }
    for (const planPath of planPaths) {
        const doc = loadPlanTests(planPath).doc
        for (const sweep of doc.sweeps || []) {
            if (!sweep.name || !Array.isArray(sweep.plans)) continue
            for (const source of sweepSources(sweep, planPath)) {
                for (const test of loadPlanTests(source).tests) {
                    if (test.kind !== 'negative') continue
                    counts.declared += 1
                    const why = sweepExclusion(sweep, test)
                    if (why === null) counts.swept += 1
                    else counts.reasons.set(why, (counts.reasons.get(why) || 0) + 1)
                }
            }
        }
    }
    return counts
}

/** The reading as one line, then the reasons the rest of them are not swept, one per kind. */
export function negativeSweepLine(counts) {
    const line = `negative-sweeps declared=${counts.declared} swept=${counts.swept} `
        + `excluded=${counts.declared - counts.swept} reason=${counts.reason}`
    const reasons = [...counts.reasons.entries()].sort()
    if (reasons.length === 0) return line
    return `${line}\n  negative-sweeps: not swept -- ${reasons.map(([why, n]) => `${n} ${why}`).join(', ')}`
}

/**
 * The layer a plan's tests land in when the test says nothing: the plan's own `tier` when it names
 * one of the three, `fast` otherwise (`docs/test-plans.md`: "any `tier` other than `slow` or
 * `milestone` is the fast layer" -- the old `smoke`/`feat`/`benchmark` labels included, so a plan
 * written before the split still runs by default).
 *
 * One function, because selection and the per-plan accounting ask the same question and a second
 * answer drifts from the first. The normalisation is `testTier`'s; a raw `plan.tier ?? 'fast'`
 * files a plan labelled `feat` under a layer no run covers (`coveredTiers` never returns it) and
 * excuses its emptiness as "another layer's plan" instead of reporting that this layer started
 * nothing in it. Six plans in this tree carry `tier = "feat"`; their 96 tests run in the fast layer,
 * and this answer is what makes the accounting say so.
 * `scripts/tier-report.mjs` prints how many entries reached a layer by which of these answers, so
 * "fast" no longer hides whether it was decided or defaulted.
 *
 * Exported because the plan inventory (`scripts/plan-inventory.mjs`) and the layer report ask the
 * same question: a second copy of this rule would drift from it.
 */
export function planLayer(plan) {
    const tier = plan.tier
    if (tier === 'fast' || tier === 'slow' || tier === 'milestone') return tier
    // Reached by a plan with no `tier` and by one whose value is not a layer name. Both are the fast
    // layer by rule; neither is a fact anyone can read off the file, which is why the report counts
    // them apart.
    return 'fast'
}

/**
 * A test's layer: `tier` on the test first, then its plan (`planLayer`). `milestone` is the layer
 * that only runs at a milestone, either because the plan file says so or because a sweep left the
 * copy unsampled. A test that aborts when an assertion fires, or that is only meaningful with
 * assertions compiled in, is a test like any other here: it says `build = ["debug"]` and a run on
 * another build skips it with that reason (`buildAnswer`).
 *
 * A test's `tier` is strict: a value that is not one of the three is an error here, not a silent
 * `fast`, because the test said which layer it wants and the runner cannot honour it.
 */
export function testTier(plan, test) {
    const tier = test.tier !== undefined ? test.tier : planLayer(plan)
    if (tier !== 'fast' && tier !== 'slow' && tier !== 'milestone') {
        throw new Error(`test '${test.name}' of ${plan.id || plan.__planPath}: tier must be 'fast', 'slow' or 'milestone'`)
    }
    return tier
}

/**
 * Select the tests of a layer. A differential test or a back end that compares against an earlier
 * test needs that test's result, so the earlier test is kept even when its own layer is the other
 * one: a fast run must not fail because it left out the reference a selected test compares
 * against.
 *
 * The build is not part of the selection. An entry that is only meaningful on one build -- the
 * abort a Debug build gives, the instrumented output a Profile build prints -- is selected by its
 * layer like any other and skipped by `buildAnswer` with the reason when this run measures another
 * build. `all` reaches every entry in the tree, so a Debug build run of `--tier all` starts them.
 */
// The layers a run of `tier` claims to cover: a plan of one of them that starts nothing in this run
// is a failure, and a plan of another layer is expected to be empty here. `compileOnly` covers the
// non-fast entries wherever they live, so no plan is "expected empty" in that mode.
function coveredTiers(tier, compileOnly = false) {
    if (compileOnly) return new Set(LAYER_NAMES)
    return tierLayers(tier)
}

// A plan path as a reader names it: relative to the repository root, forward slashes.
function relPath(abs) {
    return path.relative(path.resolve(TEST_ROOT, '..'), abs).split(path.sep).join('/')
}
function selectTier(plans, tier, compileOnly = false, keep = null) {
    const order = []
    const layers = tierLayers(tier)
    for (const plan of plans) {
        for (const test of plan.tests) order.push({ plan, test })
    }
    // `keep` is a recorded case selection (`--selection-cases`): a test outside it is not selected
    // by anything, whatever layer it belongs to. It is applied beside the layer rule instead of
    // after it, so the accounting below counts what this run starts: a narrowed plan whose entries
    // were all left out is not a plan that "began no test of its own layer" -- it was not selected.
    const keptBySelection = (plan, test) => keep === null || keep(listedName(plan, test))
    const wants = (plan, test) => {
        // A plan the schema rejected fails in every layer: its tests never ran, so no layer can
        // honestly say the plan is clean.
        if (test.__planError) return true
        // A compile-only run asks only about the entries the fast layer does not run: whatever the
        // fast layer runs is compiled there already, and compiling it a second time is paying twice
        // for the same answer. What this sweep buys is the part nobody looks at.
        if (compileOnly) return testTier(plan, test) !== 'fast'
        return layers.has(testTier(plan, test))
    }
    const indexOfName = new Map()
    const indexOfPlanName = new Map()
    order.forEach((entry, index) => {
        if (!indexOfName.has(entry.test.name)) indexOfName.set(entry.test.name, index)
        indexOfPlanName.set(`${entry.plan.id}/${entry.test.name}`, index)
    })
    const selected = new Set()
    // The entries a `--entry` pattern or a recorded case list named that the layer left out. They
    // are the answer to "why did this select nothing" when the name was right: the selection rule
    // is the layer first and the name second, so a named entry of another layer is nowhere in
    // `selected`, and a run that reported only its own zero would send the caller hunting a name
    // that is spelled correctly in a file this run never opened. The layer rule is not changed here
    // -- only what the run can say about it.
    const namedButFiltered = []
    const declaredTiers = new Map()
    order.forEach((entry, index) => {
        const own = entry.test.__planError ? 'failing' : testTier(entry.plan, entry.test)
        if (!declaredTiers.has(own)) declaredTiers.set(own, 0)
        declaredTiers.set(own, declaredTiers.get(own) + 1)
        // `--tier` selects entries the same way whatever named the plan: a directory, a plan file on
        // the command line, or a change that edited the file. To read every entry of a plan, ask for
        // `--tier all`.
        const wanted = wants(entry.plan, entry.test)
        if (keep === null) {
            if (wanted) selected.add(index)
            return
        }
        const kept = keep(listedName(entry.plan, entry.test))
        if (kept && wanted) selected.add(index)
        else if (kept && !wanted) namedButFiltered.push({ name: listedName(entry.plan, entry.test), tier: own })
    })
    const pending = [...selected]
    while (pending.length > 0) {
        const entry = order[pending.pop()]
        const test = entry.test
        const references = []
        if (test.kind === 'differential' && test.compare_to) references.push(test.compare_to)
        if (test.__backendReference) references.push(test.__backendReference)
        for (const reference of references) {
            const index = indexOfPlanName.get(`${entry.plan.id}/${reference}`) ?? indexOfName.get(reference)
            if (index !== undefined && !selected.has(index)) {
                selected.add(index)
                pending.push(index)
            }
        }
    }
    const kept = new Set(selected)
    const selectedPlans = []
    // Declared against started, per plan, for the layer this run covers. Both are counted from the
    // loaded plans -- `declared` the entries whose own tier is this layer's, `started` the ones the
    // run launches (companions included). Never computed from `backends.length`: a swept copy
    // carries the source's list, and the multiplication reads 7339 for a layer that starts 3404.
    const tierAccounting = []
    // A plan the run reaches but starts nothing in is not a pass: nothing about it was read. Two
    // shapes must not be confused, and the author's 01:30 ruling asks for the difference to be a
    // rule rather than a habit: a plan whose own tier is another layer is *expected* to contribute
    // nothing here (the milestone layer under a fast run), and is counted so the zero is explained
    // instead of silent; a plan whose own tier is the layer this run covers and starts nothing is a
    // failure, because a plan of this layer that gives this layer no test is in the run by name
    // only. A plan that declares no test at all is a failure in every layer.
    const covered = coveredTiers(tier, compileOnly)
    const emptyByLayer = []
    const unproven = []
    let cursor = 0
    for (const plan of plans) {
        const tests = []
        for (const test of plan.tests) {
            if (kept.has(cursor)) tests.push(test)
            cursor++
        }
        if (tests.length > 0) {
            selectedPlans.push({ ...plan, tests })
            let declaredHere = 0
            for (const test of plan.tests) if (wants(plan, test) && keptBySelection(plan, test)) declaredHere++
            tierAccounting.push({
                plan: relPath(plan.__planPath),
                declared: declaredHere,
                started: tests.length,
            })
            continue
        }
        const key = relPath(plan.__planPath)
        const declared = plan.tests.length
        // Through the same rule selection uses. Read raw, a plan labelled `feat` was filed under a
        // layer `covered` never holds, so the plan's own emptiness was reported as "another layer's
        // plan" -- an explanation that is always available and therefore checks nothing.
        const own = plan.__planError ? 'failing' : planLayer(plan)
        if (plan.__planError) {
            // A schema error already fails this plan; it is counted here as read, not as unproven.
            emptyByLayer.push(plan.__planPath)
        } else if (declared === 0) {
            unproven.push(`${key}: the plan declares no test at all, so this run proves nothing about it`)
        } else if (keep !== null) {
            // A plan this recorded selection names no case of is not a plan that started nothing:
            // the selection left its entries out on purpose, and the count of what the change does
            // touch is the reading, not a zero to explain.
            emptyByLayer.push(plan.__planPath)
        } else if (covered.has(own)) {
            unproven.push(
                `${key}: its own tier is '${own}', the layer this run covers, and it declares ` +
                    `${declared} test(s) none of which this run selects -- a plan that starts no test ` +
                    'proves nothing',
            )
        } else {
            emptyByLayer.push(plan.__planPath)
        }
    }
    // The options a plan writes are the CLI's words, and a value the CLI does not take is a *plan*
    // error, not a red test: the CLI refuses it while parsing, so the test would fail with an exit
    // code that says nothing about the program. Six entries of `jit_framed` were read that way for
    // a night (`--gc-check verify=1`, diagnosed as a GC defect). The domains live in
    // `cli-arg-domains.mjs`, which checks itself against `src/tools/camel-cli/config.cpp`.
    //
    // The same shape, one field over: a regex that does not compile, an empty pattern, and two
    // assertions on one stdout are plan errors too (`assertionProblems`), found here so a run
    // refuses instead of starting a test whose verdict is already meaningless.
    const argProblemsOfPlans = []
    const reportedArgs = new Set()
    // A negative entry whose expected stderr names the option it misuses is testing the CLI's refusal
    // of that word: the word is its subject, not its mistake, so the domain check leaves it to the CLI.
    // Every other entry -- a negative test of a program included -- is checked as before.
    const refusalIsTheSubject = (test, problem) =>
        test.kind === 'negative' &&
        []
            .concat(test.expect_stderr_contains || [])
            .some((needle) => String(needle).includes(problem.option))
    for (const plan of selectedPlans) {
        for (const test of plan.tests) {
            const found = [
                ...argProblems(test.args).filter((problem) => !refusalIsTheSubject(test, problem)),
                ...assertionProblems(test),
            ]
            for (const problem of found) {
                const line = planLineOf(plan.__planPath, problem.needle ?? problem.word) ?? planLineOf(plan.__planPath, problem.option)
                const word = problem.option ? `${problem.option} ${problem.word}` : problem.word
                const key = `${plan.__planPath}|${line}|${word}`
                if (reportedArgs.has(key)) continue
                reportedArgs.add(key)
                argProblemsOfPlans.push({ planPath: plan.__planPath, line, testName: test.name, word, reason: problem.reason })
            }
        }
    }
    return {
        plans: selectedPlans,
        emptyByLayer,
        unproven,
        argProblems: argProblemsOfPlans,
        tierAccounting,
        tier,
        // What this run starts, counted where the selection is made, and the named entries the layer
        // left out (with their own tiers): a zero selection has to say which zero it is, and a name
        // that was spelled correctly in another layer is a different zero from a name that is
        // nowhere. Both are counted here, never inferred later from a message.
        startedEntries: selected.size,
        declaredEntries: order.length,
        declaredTiers: [...declaredTiers.entries()].sort((lhs, rhs) => lhs[0].localeCompare(rhs[0])),
        namedButFiltered,
    }
}

/**
 * The line of a plan file where a word is written, so a plan error can be reported as
 * `plan:line`. The word came from the file, so it is in there; a word assembled by the runner
 * (an expanded `${case}`, say) is not, and then the caller falls back to the option's line.
 */
const PLAN_TEXT = new Map()
export function planLineOf(planPath, needle) {
    if (!needle) return null
    let lines = PLAN_TEXT.get(planPath)
    if (!lines) {
        try {
            lines = fs.readFileSync(planPath, 'utf8').split(/\r?\n/)
        } catch {
            return null
        }
        PLAN_TEXT.set(planPath, lines)
    }
    const index = lines.findIndex((line) => line.includes(needle))
    return index === -1 ? null : index + 1
}

/**
 * Where a plan stands among the targets of a selection: the index of the first target that is the
 * plan or a directory holding it. A `--changed` run lists the plans the changed files name before
 * the plans a directory rule adds, so reading plans in this order starts the most relevant first --
 * which is what the test-time cap cuts last. A plan no target holds ranks last.
 */
function relevanceRank(planPath, targets) {
    const plan = path.resolve(planPath)
    const index = targets.findIndex((target) => {
        const root = path.resolve(target)
        return plan === root || plan.startsWith(root + path.sep)
    })
    return index < 0 ? Number.MAX_SAFE_INTEGER : index
}

/**
 * The plans a selection resolves to, with every test the layer keeps from them. Exported because
 * the coverage table (`scripts/coverage-table.mjs`) must count the cases a selection selects
 * through this loader: a second definition of "which cases are in this plan" -- entries only, no
 * `[[sweeps]]` copies, no back-end expansion, no companion closure -- would agree with a run today
 * and disagree the first time a plan learned a sweep.
 */
export function loadPlans(targets, tier, compileOnly = false, emptySelection = false, keep = null, relevanceOrder = false) {
    const discovered = []
    // A target that reaches no plan file named nothing: it is neither a layer question nor a plan
    // with a schema error. Kept apart so the callers can refuse with that sentence -- the layer
    // one below (`none of their entries is in this layer`) would be a wrong answer for a path that
    // holds no plan at all, and it is the answer a fixture directory gets: `test/plans/repo/docs_links`
    // is the directory beside `docs_links.plan.toml`, not a plan directory.
    const reachedNothing = []
    for (const target of targets) {
        const found = plansOfTarget(target)
        if (found.length === 0) reachedNothing.push(target)
        discovered.push(...found)
    }
    // No target is the whole plan tree -- that is what `node scripts/test.js` with no argument means,
    // and what `npm run test` relies on. The one caller that means the opposite says so;
    // `emptySelection` is a selection that was measured empty (0 changed files), so widening it here
    // is exactly the defect this flag exists to stop: 0 changed files used to start 336 plan files.
    if (targets.length === 0 && !emptySelection) discovered.push(...plansOfTarget(PLANS_ROOT))
    // `--all` names the plans root and a plan may also be named explicitly; the same plan must
    // not run twice.
    const planPaths = [...new Set(discovered.map((planPath) => path.resolve(planPath)))]
    const plans = planPaths
        .map((planPath) => {
            try {
                const { doc, tests: ownTests } = loadPlanTests(planPath)
                const tests = [...ownTests, ...expandSweeps(doc, planPath)]
                // The name a plan is recorded under, with the same fallback `loadPlanTests` gives its
                // tests. Fourteen plan files declare no `id`, and every record that read
                // `plan: entry.plan.id` then lost the key entirely (`JSON.stringify` drops an
                // undefined value), so 303 tests of those plans sat in summary.json belonging to no
                // plan, and their log directory was literally `undefined/`. A plan with no declared
                // id is now named after its file, which is what every other reader already assumed.
                const planId = doc.id || path.basename(planPath, '.plan.toml')
                return { ...doc, id: planId, __planPath: planPath, tests }
            } catch (error) {
                // A schema error is a property of this plan file: fail this plan and go on. Any
                // other error is a defect of the runner or of a sweep target, and stays fatal.
                if (!(error instanceof PlanSchemaError)) throw error
                return invalidPlan(planPath, error)
            }
        })
        .sort((lhs, rhs) => {
            if (relevanceOrder) {
                const byTarget = relevanceRank(lhs.__planPath, targets) - relevanceRank(rhs.__planPath, targets)
                if (byTarget !== 0) return byTarget
            }
            const lhsOrder = Number.isFinite(lhs.order) ? lhs.order : Number.MAX_SAFE_INTEGER
            const rhsOrder = Number.isFinite(rhs.order) ? rhs.order : Number.MAX_SAFE_INTEGER
            if (lhsOrder !== rhsOrder) return lhsOrder - rhsOrder
            return lhs.__planPath.localeCompare(rhs.__planPath)
        })
    // `reachedButFiltered` is how many plan files this selection read, before the layer kept
    // anything from them. A run that starts nothing has to say which of the two zeros it is -- no
    // plan file at all (refused above, target by target) or plan files whose entries belong to
    // another layer -- and the count that separates them is the one before the filter, not after
    // it: `plans` is the post-filter list and reads 0 in that message's own case.
    return {
        ...selectTier(plans, tier, compileOnly === true, keep),
        reachedNothing,
        reachedButFiltered: plans.length,
    }
}

/**
 * One row per case a selection would run: `{name, plan, case, tier, refs}`. `name` is the
 * `<plan id>/<name>` pair `--list-known` prints, so a listed case can be compared with a recorded
 * one without a translation table. `case` is the entry's input path (repository-relative) when it
 * has one -- the thing a case-level selection matches a changed file against; `refs` are the
 * companions the run pulls in for a differential or back-end entry, so a narrower selection can
 * keep its closure without a second copy of that rule.
 */
function caseRows(selected) {
    const rows = new Map()
    for (const plan of selected.plans) {
        for (const test of plan.tests) {
            const planId = test.__planId || plan.id || path.basename(plan.__planPath, '.plan.toml')
            const name = listedName(plan, test)
            if (rows.has(name)) continue
            const refs = []
            if (test.kind === 'differential' && test.compare_to) refs.push(`${planId}/${test.compare_to}`)
            if (test.__backendReference) refs.push(`${planId}/${test.__backendReference}`)
            const input = test.case ? path.resolve(path.dirname(plan.__planPath), test.case) : null
            rows.set(name, {
                name,
                plan: relPath(plan.__planPath),
                case: input ? relPath(input) : null,
                tier: testTier(plan, test),
                refs: [...new Set(refs)],
            })
        }
    }
    return [...rows.values()].sort((lhs, rhs) => lhs.name.localeCompare(rhs.name))
}

/**
 * One entry of a record's `cases`: the case's name.
 *
 * `scripts/selection-cases.mjs` writes `{ name, cause }` per case -- the cause is what says why the
 * change selected it, and it is the reading the record exists for. Reading such an entry as a name
 * (`String(entry)`) makes every one of them the single string `[object Object]`, which the set then
 * de-duplicates into exactly one name: the run is told it must start a case called [object Object],
 * refuses with `[PLAN ERROR] ... names 1 case(s) this run would not start`, and starts nothing. Every
 * merge that handed its record to `--selection-cases` read exit 2 and 0 rows that way, and the
 * message blamed "a stale record or another tree".
 *
 * So an entry is its name, or an object that carries one; anything else is refused **by its shape**
 * rather than coerced, because a record whose entries this run cannot read is a record it cannot
 * execute, and a coerced name is a silent one.
 */
function selectionCaseName(entry) {
    if (typeof entry === 'string' && entry.length > 0) return entry
    if (
        entry !== null &&
        typeof entry === 'object' &&
        !Array.isArray(entry) &&
        typeof entry.name === 'string' &&
        entry.name.length > 0
    ) {
        return entry.name
    }
    const shape = entry === null
        ? 'null'
        : Array.isArray(entry)
          ? 'an array'
          : typeof entry === 'object'
            ? `an object whose keys are [${Object.keys(entry).join(', ')}]`
            : `a ${typeof entry}`
    throw new Error(
        `--selection-cases: a case entry in the record is ${shape}, and this run cannot read a name ` +
            `out of it. A case is its name, or an object that carries one -- a selection record writes ` +
            `{"name": ..., "cause": ...}. Coercing the entry instead is how every recorded case became ` +
            `the one name "[object Object]".`
    )
}

/**
 * A refusal that is a plan error, not a crash: `main` prints one `[PLAN ERROR]` line and exits 2.
 * A selection this run cannot read is not measured -- nothing starts -- and 2 is the code this
 * runner already gives "not measured" (a missing install, an unreadable base). A throw would exit 1,
 * which says a test failed: the wrong answer, because no test ran.
 */
function selectionRefusal(message) {
    const error = new Error(message)
    error.planRefusal = true
    return error
}

/**
 * `--selection-cases`: the names a run must execute. An empty or unreadable list is refused rather
 * than read as "no narrowing": the two mean opposite things, and only one of them is a selection.
 *
 * "Empty" has two causes that must not read the same: a selection that names nothing (refused -- it
 * must not become a plan expansion), and a record that kept a count and a digest instead of its rows
 * because the list was too long to store. The second one cannot narrow a run at all, so it is named
 * as the digest it is rather than reported as "names no case".
 *
 * The record's own `plans` travel with the names: they are the targets the engine computed the list
 * for (`scripts/selection-cases.mjs --targets`), and they are what says whether the record describes
 * this run or another one (`refuseRecordThatNarrowsLayer`).
 */
function readCaseSelection(file) {
    if (!fs.existsSync(file)) throw selectionRefusal(`--selection-cases: ${file} does not exist`)
    let doc
    try {
        doc = JSON.parse(fs.readFileSync(file, 'utf8'))
    } catch (error) {
        throw selectionRefusal(`--selection-cases: ${file} is not JSON (${error.message})`)
    }
    const names = Array.isArray(doc) ? doc : doc && doc.cases
    if (!Array.isArray(names)) {
        throw selectionRefusal(
            `--selection-cases: ${file} carries no 'cases' array; a selection record writes one ` +
                '(scripts/selection-cases.mjs --names writes the rows a run executes)'
        )
    }
    if (names.length === 0) {
        if (doc && doc.cases_recorded === false) {
            throw selectionRefusal(
                `--selection-cases: ${file} keeps ${doc.case_count} case(s) as ${doc.case_digest} and ` +
                    `not as rows, so it cannot name what a run must start. Write the run's list with ` +
                    'scripts/selection-cases.mjs --names, or replay this record with --verify.'
            )
        }
        throw selectionRefusal(
            `--selection-cases: ${file} names no case; an empty selection must not become a plan expansion`
        )
    }
    return {
        names: new Set(names.map(selectionCaseName)),
        doc: doc && !Array.isArray(doc) ? doc : {},
        file,
    }
}

/**
 * The names a recorded selection carries that this run would not start: a stale record, a record
 * taken at another tier, or a case another lane removed. Empty means the run is exactly the list.
 */
function missingCaseNames(plans, wantedNames) {
    if (wantedNames === null) return []
    const started = new Set()
    for (const plan of plans) for (const test of plan.tests) started.add(listedName(plan, test))
    return [...wantedNames].filter((name) => !started.has(name))
}

/** The targets a record was computed for, in the form `scripts/selection-cases.mjs` writes them. */
function recordedTargets(record) {
    const plans = record && Array.isArray(record.plans) ? record.plans : []
    const seen = new Set()
    for (const plan of plans) {
        const text = String(plan).replace(/\\/g, '/').replace(/\/+$/, '')
        if (text) seen.add(path.posix.normalize(text))
    }
    return [...seen].sort()
}

/** The targets this run names, in the same form. No target is the whole plan tree. */
function runTargets(options) {
    const named = options.targets.length > 0 ? options.targets : [PLANS_ROOT]
    const seen = new Set()
    for (const target of named) seen.add(relPath(path.resolve(target)).replace(/\/+$/, ''))
    return [...seen].sort()
}

/** Whether this run names the whole plan tree and nothing else: what `--all` and `-Plan all` name. */
function namesWholePlanTree(options) {
    const targets = runTargets(options)
    return targets.length === 1 && targets[0] === relPath(PLANS_ROOT)
}

/** How many cases a loaded selection starts. */
function countSelectedCases(selected) {
    return selected.plans.reduce((total, plan) => total + plan.tests.length, 0)
}

/**
 * A record may narrow a run only when it describes that run.
 *
 * `scripts/selection-cases.mjs --targets` writes the targets it computed the list for into `plans`,
 * and `--changed` hands over the record it computed for exactly the targets it starts -- there the
 * narrowing is the whole point, and this function leaves it alone. A record whose `plans` name
 * another set was computed for another run: a change selection handed to a layer run. Using it as
 * `keep` makes the layer run start a subset of the layer while still printing the layer's name, and
 * every reading a gate takes (exit 0, a `[SUMMARY]` with no failure, a `tests:` count nobody
 * compares with the layer's) reads the same as a complete layer. Nothing in the run's output says
 * which of the two it was, which is why the refusal is a number and not a warning.
 *
 * A whole-tree run is the floor under that rule: a record that covers fewer of its cases than the
 * layer holds is a change's list whatever its `plans` say, because no change selection names the
 * plan tree as its target. The denominator is this layer's own list, read through the same
 * `loadPlans` a run of it uses, so it is the number `scripts/tier-report.mjs` reports for this tree.
 */
function refuseRecordThatNarrowsLayer(options, selection, selected) {
    // A record that names no target makes no claim: the synthetic probes of the self-test write
    // `plans: []`, and their refusal is about the case names they carry.
    const described = recordedTargets(selection.doc)
    if (described.length === 0) return
    const started = runTargets(options)
    const describesThisRun =
        described.length === started.length && described.every((target, index) => target === started[index])
    if (describesThisRun && !namesWholePlanTree(options)) return
    const layer = loadPlans(
        options.targets,
        options.tier,
        options.compileOnly === true,
        options.selectionEmpty === true,
        null
    )
    const covered = countSelectedCases(selected)
    const layerCases = countSelectedCases(layer)
    if (covered >= layerCases) return
    const shown = (list) => {
        const head = list.slice(0, 3).join(', ')
        return list.length > 3 ? `${head}, ...` : head
    }
    const where = describesThisRun
        ? `The record names this run's target(s) -- ${shown(started)} -- and covers ${covered} of ` +
          `their ${layerCases} cases: its case list is a change's, not this layer's.`
        : `The record was computed for ${described.length} target(s) (${shown(described)}) and this ` +
          `run names ${started.length} (${shown(started)}).`
    throw selectionRefusal(
        `the selection covers ${covered} of ${layerCases} cases in this layer; a layer run cannot ` +
            `sign for the layer if the record narrows it. ${selection.file}: ${where} A record ` +
            'narrows the run it describes: run the targets the record names, or compute the record ' +
            "for this run with scripts/selection-cases.mjs --targets."
    )
}

/**
 * `--print-time-sensitive`: one row per plan file named as a target, `<path>` TAB `<token>`, where
 * the token is what *this* reader made of the plan's top-level `time_sensitive`:
 *
 *   true        the field is the boolean true: this plan asks for the host to itself
 *   false       the field is the boolean false
 *   absent      there is no top-level `time_sensitive`
 *   invalid     the field is there and is not a boolean; `validatePlanSchema` refuses such a plan
 *   unreadable  the file could not be read or parsed (exit 2, with the reason on stderr)
 *
 * The gate that takes the host reads this and nothing else. Before the flag existed it answered the
 * question with two regular expressions of its own over the plan's lines, so the field had two
 * readers -- and a field that decides whether a run owns the machine cannot be read two ways: the
 * reading that matters is the one the runner will act on, so the gate asks instead of deciding.
 *
 * `invalid` and `unreadable` are readings, not failures of this command: the plan they describe is
 * one the runner will refuse. Only `unreadable` sets the exit code, because a file this program
 * cannot open is a caller that asked about the wrong tree.
 */
function printTimeSensitive(options) {
    let status = 0
    for (const target of options.targets) {
        const shown = relPath(target)
        let doc
        try {
            doc = parseTomlFile(target)
        } catch (error) {
            console.log(`${shown}\tunreadable`)
            console.error(
                `${COLORS.red}[PLAN ERROR]${COLORS.reset} ${shown}: ${String(error && error.message).split('\n')[0]}`
            )
            status = 2
            continue
        }
        const value = doc.time_sensitive
        const token = value === undefined ? 'absent' : typeof value === 'boolean' ? String(value) : 'invalid'
        console.log(`${shown}\t${token}`)
    }
    return status
}

/**
 * The one rule for "which entries does this run start" beyond the layer: a recorded selection
 * (`--selection-cases`) and the `--entry` patterns, both of which must hold. `keep` is null when
 * neither is given. `unmatched()` lists the `--entry` patterns that named no entry, which is a
 * selection error and never a smaller run; `seen()` is every `<plan id>/<name>` the rule was asked
 * about, which is what a refusal suggests in place of a pattern that names nothing.
 *
 * A pattern's hits are a *set of names*, not a count, because the layer asks this rule twice: once
 * for the entries it starts and once (in `selectTier`) for an entry whose own tier another layer
 * holds. A name that exists in this tree but is filtered out is a hit -- the pattern named it and
 * the layer left it out -- and that is a different answer from "this name exists nowhere", so the
 * two must not be told apart by asking the same question twice.
 */
function caseKeeper(options, selection) {
    const matchers = options.entries.map((pattern) => ({
        pattern,
        regex: new RegExp('^' + pattern.split('*').map((part) => part.replace(/[.+?^${}()|[\]\\]/g, '\\$&')).join('.*') + '$'),
        hits: new Set(),
    }))
    const seen = []
    const entryKept = (name) => {
        if (!seen.includes(name)) seen.push(name)
        const bare = name.slice(name.indexOf('/') + 1)
        let kept = false
        for (const matcher of matchers) {
            if (matcher.regex.test(name) || matcher.regex.test(bare)) {
                matcher.hits.add(name)
                kept = true
            }
        }
        return kept
    }
    const keep = selection === null && matchers.length === 0
        ? null
        : (name) => (selection === null || selection.names.has(name)) && (matchers.length === 0 || entryKept(name))
    return {
        keep,
        unmatched: () => matchers.filter((matcher) => matcher.hits.size === 0).map((matcher) => matcher.pattern),
        // The names each pattern did name, whatever the layer did with them: what a refusal says
        // when the answer to "why did this select nothing" is "you named an entry of another layer".
        named: () => matchers.map((matcher) => ({ pattern: matcher.pattern, names: [...matcher.hits] })),
        seen: () => seen,
    }
}

/** `'name' is layer 'slow'` for the entries a pattern named and the layer left out, or nothing. */
function layerLeftOutLine(named, filtered, layer) {
    const leftOut = []
    for (const { pattern, names } of named) {
        for (const name of names) {
            const row = filtered.find((entry) => entry.name === name)
            if (row && !leftOut.some((entry) => entry.name === name)) leftOut.push({ ...row, pattern })
        }
    }
    if (leftOut.length === 0) return ''
    const shown = leftOut
        .slice(0, 5)
        .map((entry) => `'${entry.name}' is layer '${entry.tier}' (named by --entry '${entry.pattern}')`)
        .join(', ')
    const rest = leftOut.length > 5 ? ` and ${leftOut.length - 5} more` : ''
    return `--entry named ${leftOut.length} entr${leftOut.length === 1 ? 'y' : 'ies'} not in the '${layer}' layer: ${shown}${rest}`
}

/**
 * The sentence for `--entry` patterns that name a copy of an entry on a back end this run does not
 * select, or '' when none does. Such a name exists: the run's back ends (`--backends`, one by
 * default) choose which copies are entries of this run, so "matched no entry" alone would read as a
 * name that is wrong. The sentence names the copies and the flag that reads them.
 */
function backEndLeftOutLine(patterns) {
    const regexes = patterns.map(
        (pattern) => new RegExp('^' + pattern.split('*').map((part) => part.replace(/[.+?^${}()|[\]\\]/g, '\\$&')).join('.*') + '$'),
    )
    const hits = []
    for (const [full, one] of backEndsNotSelected) {
        const bare = full.slice(full.indexOf('/') + 1)
        if (regexes.some((regex) => regex.test(full) || regex.test(bare))) hits.push({ name: bare, backend: one.__backend })
    }
    if (hits.length === 0) return ''
    const backends = [...new Set(hits.map((hit) => hit.backend))].sort()
    const shown = hits.slice(0, 5).map((hit) => `'${hit.name}'`).join(', ')
    const rest = hits.length > 5 ? ` and ${hits.length - 5} more` : ''
    return `${shown}${rest} ${hits.length === 1 ? 'is a copy' : 'are copies'} on back end ${backends.join('/')}, which this run does not select: --backends with ${backends.join(',')} in the list reads ${hits.length === 1 ? 'it' : 'them'}. `
}

/**
 * The sentence a `--entry` pattern that named nothing gets, and never a smaller run.
 *
 * The pattern is quoted as typed, and beside it the entries this run would have started that are
 * nearest to it: a wrong name is almost always a typo of a right one, and "matched no entry" alone
 * leaves the caller to guess which. `*` is dropped from the pattern before the distance is taken --
 * it is a wildcard, so it is not part of the name the caller had in mind, and keeping it would make
 * every pattern with one look further from every entry than it is.
 */
function entryRefusalLine(patterns, seen) {
    const parts = patterns.map((pattern) => {
        const rows = closestNames(pattern.replace(/\*/g, ''), seen)
        if (rows.length === 0) return `'${pattern}'`
        return `'${pattern}' (closest: ${rows.map((row) => `'${row.name}'`).join(', ')})`
    })
    return `--entry matched no entry: ${parts.join(', ')}`
}

/**
 * The sentence a target that named no plan gets, with the names nearest to what the caller typed.
 * Two cases share its shape and differ in the fact: a path that is not there names nothing at all,
 * and a directory that is there but holds no plan is the fixture-directory case --
 * `test/plans/repo/docs_links` beside `docs_links.plan.toml` -- so it names the plan file beside it.
 * A run that would start nothing is refused before its first case, and the refusal names the target
 * as the caller wrote it: a sentence that summed several up would leave the reader to work out which
 * one is wrong. Exported because `test/runner.mjs` refuses the same target for `--list`, and the two
 * entry points must not describe one mistake in two ways.
 */
export function planTargetRefusalLine(target) {
    const names = planTargetNames()
    const full = path.resolve(target)
    const shown = relPath(full)
    const suggestions = suggestNames(shown, names)
    if (!fs.existsSync(full)) {
        return (
            `${shown} names nothing in this tree: no such file or directory.${suggestions} ` +
            'A target is a *.plan.toml or a directory that contains one, so this run would start nothing.'
        )
    }
    const beside = `${full}.plan.toml`
    const hint = fs.existsSync(beside) ? `; the plan file beside it is ${relPath(beside)}` : ''
    return (
        `${shown} holds no *.plan.toml, so this run would start nothing${hint}.${suggestions} ` +
        'A target is a *.plan.toml or a directory that contains one.'
    )
}

/** One line per target this run reached and that named no plan; see `planTargetRefusalLine`. */
function targetRefusalLines(targets) {
    return targets.map(planTargetRefusalLine)
}

/**
 * The line the reading opens with: what this run actually selected, in the things that decide it --
 * the plans (or the recorded selection, or the whole tree), the entries it starts, the named entries
 * the layer left out, the layer and the build. It is printed before the `[tier]` accounting and
 * before any case starts, and before the refusals above it in this file, because it answers the
 * question a reader has when the numbers come (or when they do not come): what was this a reading
 * *of*, and why did it select nothing.
 */
function selectionLine(options, selected) {
    const named = options.targets.map((target) => relPath(target))
    const parts = []
    if (options.selectionEmpty) parts.push('selection: a measured-empty change selection (no plan)')
    else if (options.selectionCases !== null) {
        const recorded = path.resolve(options.selectionCases)
        parts.push(`selection: the recorded case selection ${relPath(recorded)}`)
    } else if (named.length === 0) parts.push('selection: the whole plan tree (every plan but the perf and stress ones)')
    else {
        parts.push(`selection: ${named.length} named target(s) (${named.join(', ')}) -- those plans and nothing else`)
    }
    parts.push(`layer: ${selected.tier}${options.tierExplicit ? '' : ' (the runner default)'}`)
    parts.push(`build: ${options.build}${options.camel ? ` from ${relPath(options.camel)}` : ''}`)
    const started = loadedStartCount(options, selected)
    const patterns = options.entries.length === 0 ? '(no --entry: every entry of that selection)' : `(${options.entries.length} --entry pattern(s): ${options.entries.map((one) => `'${one}'`).join(', ')})`
    parts.push(`entries: ${started} started ${patterns}`)
    // The named entries the layer left out are the whole answer to a run that selected nothing while
    // the names were right: printed here, on the line a reader reads first, so the zero cannot be
    // mistaken for a selection that was asked for nothing.
    const filtered = selected.namedButFiltered || []
    if (filtered.length > 0) {
        const shown = filtered.slice(0, 5).map((entry) => `'${entry.name}' (layer ${entry.tier})`).join(', ')
        const rest = filtered.length > 5 ? ` and ${filtered.length - 5} more` : ''
        parts.push(`left out by layer '${selected.tier}': ${filtered.length} named entr${filtered.length === 1 ? 'y' : 'ies'} ${shown}${rest}`)
    }
    // A plan *file* on the command line is read at the layer too: the entries of its other layers do
    // not start. The line is the one the reader needs and used to be printed later, only when the run
    // went on to start something -- which is exactly when it was least needed: a named plan file whose
    // entries are all in another layer started nothing and said nothing about why. It is part of this
    // first line now, so every run with a named plan file prints it, including a run that refuses.
    const fileTargets = options.targets.filter((target) => {
        try {
            return fs.statSync(target).isFile()
        } catch {
            return false
        }
    })
    if (fileTargets.length > 0 && selected.tier !== 'all') {
        const named = new Set(fileTargets.map((target) => path.resolve(target)))
        const startedOfNamed = selected.plans
            .filter((plan) => named.has(path.resolve(plan.__planPath)))
            .reduce((total, plan) => total + plan.tests.length, 0)
        parts.push(
            `named plan target(s) read at --tier ${selected.tier}: ${startedOfNamed} ` +
                `entr${startedOfNamed === 1 ? 'y' : 'ies'} of ${fileTargets.length} plan file(s) started; ` +
                'the entries of the other layers need --tier all',
        )
    }
    return parts.join('; ')
}

/** The entries this selection starts, or the count before the closure when a caller has no plane to report. */
function loadedStartCount(options, selected) {
    if (typeof selected.startedEntries === 'number') return selected.startedEntries
    let total = 0
    for (const plan of selected.plans) total += plan.tests.length
    return total
}

/** ` (declared: 3 in 'slow')` -- where a selection's entries live when the layer it reads holds none. */
function declaredTiersLine(selected) {
    const tiers = selected.declaredTiers || []
    if (tiers.length === 0) return ''
    return ` (declared: ${tiers.map(([tier, count]) => `${count} in '${tier}'`).join(', ')})`
}

/**
 * `--list-cases`: the cases this selection would run, printed as JSON rows, nothing started and no
 * install consulted. It reads the plan tree through `loadPlans`, so the `[[sweeps]]` copies, the
 * layer filter and the companion closure are the run's own; a listing that agreed with the run only
 * by construction would be a second definition of the same selection.
 */
function listSelectedCases(options) {
    const selection = options.selectionCases === null ? null : readCaseSelection(options.selectionCases)
    const { keep, unmatched, named, seen } = caseKeeper(options, selection)
    const selected = loadPlans(
        options.targets,
        options.tier,
        options.compileOnly === true,
        false,
        keep
    )
    if (selection !== null) refuseRecordThatNarrowsLayer(options, selection, selected)
    if (unmatched().length > 0) {
        console.error(`${COLORS.red}[PLAN ERROR]${COLORS.reset} ${entryRefusalLine(unmatched(), seen())}`)
        return 2
    }
    if (selected.reachedNothing.length > 0) {
        for (const line of targetRefusalLines(selected.reachedNothing)) {
            console.error(`${COLORS.red}[PLAN ERROR]${COLORS.reset} ${line}`)
        }
        return 2
    }
    // A listing of nothing is a selection error too, and the same one the run refuses: a list that
    // printed `cases: 0` and exited 0 would answer "this is what would run" with nothing, and the
    // reason -- a named entry of another layer -- would be nowhere in the answer.
    const namedButFiltered = selected.namedButFiltered || []
    if (selected.startedEntries === 0 && namedButFiltered.length > 0) {
        const tiers = [...new Set(namedButFiltered.map((entry) => entry.tier))].sort()
        console.error(
            `${COLORS.red}[PLAN ERROR]${COLORS.reset} ${layerLeftOutLine(named(), namedButFiltered, selected.tier)}. ` +
                `This selection reads the '${selected.tier}' layer and holds 0 entries: --tier ${tiers.join('/')} ` +
                '(or --tier all) lists them.',
        )
        return 2
    }
    // The same zero without a pattern: plan files were read and this layer holds none of their
    // entries. `cases: 0` with exit 0 would be a listing of a selection that does not exist, so the
    // listing refuses and says which layers the entries are in.
    if (selected.startedEntries === 0 && options.targets.length > 0 && !options.selectionEmpty && selection === null) {
        const declared = declaredTiersLine(selected)
        console.error(
            `${COLORS.red}[PLAN ERROR]${COLORS.reset} this selection holds 0 entries: ` +
                `${selected.reachedButFiltered} plan file(s) were read and none of their entries is in the ` +
                `'${selected.tier}' layer${declared}. --tier all lists every layer.`,
        )
        return 2
    }
    const missing = missingCaseNames(selected.plans, selection === null ? null : selection.names)
    if (missing.length > 0) {
        const shown = missing.slice(0, 5).join(', ')
        const rest = missing.length > 5 ? ` and ${missing.length - 5} more` : ''
        console.error(
            `${COLORS.red}[PLAN ERROR]${COLORS.reset} --selection-cases names ${missing.length} case(s) ` +
                `this selection would not start: ${shown}${rest}`
        )
        return 2
    }
    const rows = caseRows(selected)
    for (const row of rows) console.log(JSON.stringify(row))
    console.log(`cases: ${rows.length}`)
    return 0
}

/** The result of a test the runner itself could not run: its failure is reported like any other. */
function runnerErrorResult(casePath, message) {
    return {
        command: '',
        exitCode: null,
        signal: null,
        timedOut: false,
        errorMessage: message,
        wallMs: 0,
        stdout: '',
        stderr: '',
        output: '',
        normalized: { stdout: '', stderr: '', output: '' },
        diagnostics: [],
        benchmark: null,
        testTmp: null,
        testTmpRelative: null,
        verification: null,
        cpuMs: null,
        cpuReason: null,
        // Nothing ran, so there is no reading and no line to read it against; the keys are present
        // rather than absent, for the reason the verify payload keeps its null fields.
        cpuLimitMs: null,
        cpuMarginX: null,
        cpuMarginBasis: null,
        failures: [`runner error: ${message}`],
        status: 'fail',
        // The case never started: a precondition probe, a product this build does not have, a plan
        // that would not parse, or the runner's own error. Its reason is the runner's, not the
        // case's, and a red table that called it an assertion would send a reader to the case.
        redReason: 'runner',
        casePath,
    }
}

/**
 * Slot accounting. "The child is slow" and "the runner is busy" are different findings, and a
 * plan wall alone cannot tell them apart: both show up as time the plan took. Every test records
 * when it took a slot, when its child process came into being, when that child was gone, and when
 * the slot went back. The two intervals that answer the question are `pre_spawn_ms` (slot acquired
 * -> child created) and `post_exit_ms` (child gone -> slot released); `no_child_ms` is their sum,
 * which is the slot held while no test process was running.
 *
 * A total is not a finding, so each of the two is cut at the marks that name a mechanism:
 *
 *   pre_spawn_ms = scratch + probe + prep + spawn
 *                  the per-test directory's `mkdir`, the `skip_unless` probe, the runner's own
 *                  argument and environment expansion, and the `spawn` call itself.
 *   post_exit_ms = settle + validate + verify + cleanup + tail
 *                  resuming from the child's `close` event and normalizing what it printed, the
 *                  assertions on that output (a golden is a synchronous read), the verification
 *                  script, removing the scratch directory, and the last hair before the semaphore
 *                  goes back.
 *
 * Neither `probe_ms` nor `verify_ms` is the test program: a `skip_unless` probe is a check of the
 * host, and a verification script reads the result after the child is gone. Each is recorded whole
 * as well as in its in-slot part, so a version that moves one out of the slot can be compared with
 * one that does not.
 */
function roundMs(value) {
    return Math.round(value * 10) / 10
}

/** Milliseconds of the absolute interval `[start, end]` that fall inside any of `windows`. */
function coveredMs(windows, start, end) {
    let total = 0
    for (const window of windows) {
        total += Math.max(0, Math.min(end, window.end) - Math.max(start, window.start))
    }
    return total
}

function slotTiming(entry, clock, marks, windows) {
    if (clock.acquiredAt === undefined && clock.probeAt === undefined) return null
    const base = clock.runStart
    const at = (value) => (value === undefined ? null : Math.round(value - base))
    const hasSlot = clock.acquiredAt !== undefined
    const acquiredAt = clock.acquiredAt ?? base
    const releasedAt = clock.releasedAt ?? performance.now()
    const spawnedAt = marks.spawnedAt
    const exitedAt = marks.exitedAt
    const clamp = (value) => Math.max(0, value)
    // The whole cost of a step, whether or not it ran while the slot was held: every step is
    // reported both ways, because a step that moved out of the slot still costs the plan its time.
    const probeMs = clock.probeAt === undefined ? 0 : (clock.preconditionAt ?? releasedAt) - clock.probeAt
    const settleMs = clock.normalizedAt === undefined ? 0 : clock.normalizedAt - (exitedAt ?? clock.normalizedAt)
    const validateMs =
        clock.validationAt === undefined || clock.normalizedAt === undefined
            ? 0
            : clock.validationAt - clock.normalizedAt
    const cleanupMs = clock.removeMs ?? 0
    // The permit queue ahead of the verification script: runner work, but not the script's.
    const verifyWaitMs =
        clock.validationAt === undefined || clock.verifyPermitAt === undefined
            ? 0
            : clock.verifyPermitAt - clock.validationAt
    // Everything this entry still owed after it let the slot go, including the printing its result
    // waited behind. Summed over the entries and divided by the width, this is the part of the run
    // that no slot can cover.
    const postReleaseMs = clock.settledAt === undefined ? 0 : clock.settledAt - releasedAt
    const childMs = spawnedAt !== undefined && exitedAt !== undefined ? exitedAt - spawnedAt : 0
    // A test the precondition skipped never took a slot: its whole cost is the probe.
    const preSpawnMs = hasSlot ? (spawnedAt ?? releasedAt) - acquiredAt : 0
    const postExitMs = hasSlot ? releasedAt - (exitedAt ?? releasedAt) : 0
    // Walk the marks in order and take what each one added since the previous one, bounded by the
    // slot's release: a mark that is absent, or that lies outside the slot, contributes nothing.
    // That makes each family a partition of its interval whether or not a step happened, and it
    // stays correct when a step moves out of the slot.
    const walk = (from) => {
        let cursor = from
        return (mark) => {
            if (mark === undefined) return 0
            const bounded = Math.min(mark, releasedAt)
            if (bounded < cursor) return 0
            const span = bounded - cursor
            cursor = bounded
            return span
        }
    }
    const beforeSlot = walk(acquiredAt)
    const scratchMs = hasSlot ? beforeSlot(clock.scratchAt) : 0
    const probeInSlotMs = hasSlot ? beforeSlot(clock.preconditionAt) : 0
    const spawnMs = marks.spawnMs ?? 0
    const prepMs = hasSlot ? clamp(preSpawnMs - scratchMs - probeInSlotMs - spawnMs) : 0
    const afterExit = walk(exitedAt ?? releasedAt)
    const settleInSlotMs = hasSlot ? afterExit(clock.normalizedAt) : 0
    const validateInSlotMs = hasSlot ? afterExit(clock.validationAt) : 0
    const verifyInSlotMs = hasSlot ? afterExit(clock.verifyDoneAt) : 0
    const cleanupInSlotMs = hasSlot ? afterExit(clock.removeAt) : 0
    const tailMs = hasSlot
        ? clamp(postExitMs - settleInSlotMs - validateInSlotMs - verifyInSlotMs - cleanupInSlotMs)
        : 0
    const result = entry.outcome ? entry.outcome.result : null
    const verification = result ? result.verification : null
    const verifyMs = verification && verification.wallMs ? verification.wallMs : 0
    // The one figure in this record that is the case's own work rather than its share of the
    // host's: its CPU time, on the record of every case, beside the intervals above. `cpu_reading`
    // says where the figure came from, or why this platform has none; a skipped case did not run,
    // so its record says that instead of quoting a cost of zero.
    const skipped = entry.outcome ? entry.outcome.status === 'skip' : false
    const reading = cpuReadingRecord({
        cpuMs: result ? result.cpuMs : null,
        cpuReason: result ? result.cpuReason : null,
        canReadCpu: CAN_READ_CHILD_CPU,
    })
    return {
        plan: entry.plan.id,
        plan_path: entry.plan.__planPath,
        test: entry.test.name,
        // The layer the case belongs to, so a reader that compares reds across runs can compare
        // like with like: a plan file named as a target runs in full, whatever the tier asked for.
        tier: testTier(entry.plan, entry.test),
        status: entry.outcome ? entry.outcome.status : 'fail',
        red: isRedStatus(entry.outcome ? entry.outcome.status : 'fail'),
        // Why the case is red, in one word, and the first line its failure carried, verbatim: the
        // run's own account of the verdict, written where the verdict was made. The enum is the whole
        // set of ways this runner says no -- `assertion` (a check about what the case said: a golden,
        // a substring, a diagnostic, a verify script), `timeout` (the bound ended it), `signal` (a signal
        // ended it: the summary's "killed by a signal"), `exit` (a check about how the process ended:
        // its code or the signal the entry
        // expected, and a compile-only sweep's compiler among them) and `runner` (the case never
        // started: a precondition, a missing product, a plan that would not parse). Null on a case
        // that is not red, because a green one has no reason to give. A reader of a red table takes
        // both from here rather than dividing a CPU figure by a timeout and calling the answer a
        // diagnosis.
        red_reason: result && typeof result.redReason === 'string' ? result.redReason : null,
        first_failure:
            entry.outcome && Array.isArray(entry.outcome.failures) && entry.outcome.failures.length > 0
                ? entry.outcome.failures[0]
                : null,
        // How long the case waited for a permit before it started, apart from its duration: `child_ms` and
        // the timeout start when the case had its slot. The wait is the run's own semaphore -- a case that
        // declares more threads than the run's width waits for that many permits -- and nothing waits for
        // a ticket from outside the run.
        token_wait_ms: hasSlot
            ? roundMs(acquiredAt - (clock.dependenciesDoneAt ?? clock.enqueuedAt ?? acquiredAt))
            : null,
        // The child was ended at its limit: what separates a case that is slow from one that is wrong.
        timed_out: result ? result.timedOut === true : false,
        // The signal that ended the child, named the way this host names it, where one did. The
        // summary says how many deaths of this kind the run had (`killed by a signal: <n>`), and a
        // total is not a list: a reader that has to act on one of these cases by name -- the
        // promotion re-runs them one at a time, so the load that killed them is not there -- finds
        // the name here instead of counting the summary and going looking. Null where the case
        // ended with an exit code, and where it never ran.
        signal: result ? result.signal ?? null : null,
        serial: clock.serial === true,
        // This test's own CPU time (user + system, the whole process tree), the figure the timeout
        // margin is judged against -- and `cpu_reason` where this host reported none, so a null here
        // is a stated absence and not a zero. `cpu_reading` says the same to a reader of
        // `meta.json`, and a case that was skipped says it did not run instead of quoting a cost of
        // zero.
        cpu_ms: skipped ? null : reading.cpuMs,
        cpu_reading: skipped
            ? 'not run: the case was skipped, so this run charged it no CPU'
            : reading.cpuReading,
        cpu_reason: result ? result.cpuReason ?? null : null,
        // The bound this case ran under, and the same margin `meta.json` carries: `cpu_limit_ms` is
        // the timeout margin's line (`timeout_ms / 4`) and `cpu_margin_x` is how many times the
        // case's own CPU fits under it. Written on the row because the promotion has to tell a case
        // that hung (wall long, CPU almost none) from one the host slowed down (wall long, CPU
        // there) and it reads the rows, not the per-case `meta.json` files a thousand at a time.
        timeout_ms: result ? result.timeoutMs ?? null : null,
        cpu_limit_ms: result ? result.cpuLimitMs ?? null : null,
        cpu_margin_x: result ? result.cpuMarginX ?? null : null,
        cpu_margin_basis: result ? result.cpuMarginBasis ?? null : null,
        // How far the child got before the runner last looked, and the sentence the timeout verdict
        // built from it: a case the bound ended says whether it had printed anything ("in flight")
        // or nothing at all ("no progress"), which the CPU figure and the wall clock cannot tell
        // apart. Null where the case was skipped, or where nothing was printed.
        stdout_bytes: result ? result.stdoutBytes ?? null : null,
        stderr_bytes: result ? result.stderrBytes ?? null : null,
        timeout_progress: result ? result.timeoutProgress ?? null : null,
        // How many of the run's slot permits this test held: a `parallel = false` test and a
        // benchmark ask for all of them, so it is the one case where a held slot is not one
        // eighth of the run's capacity.
        tokens: hasSlot ? clock.tokens ?? 1 : 0,
        slot_ms: hasSlot ? roundMs(releasedAt - acquiredAt) : 0,
        child_ms: roundMs(childMs),
        pre_spawn_ms: roundMs(preSpawnMs),
        post_exit_ms: roundMs(postExitMs),
        no_child_ms: roundMs(preSpawnMs + postExitMs),
        // Slot time that is neither a child nor a probe of the host: the runner's own work, which
        // is the part a scheduler change can move or make cheap.
        idle_ms: roundMs(clamp(preSpawnMs + postExitMs - probeInSlotMs)),
        queue_ms: hasSlot
            ? roundMs(acquiredAt - (clock.dependenciesDoneAt ?? clock.enqueuedAt ?? acquiredAt))
            : 0,
        // `_ms` is the step whole wherever it ran; `_in_slot_ms` is the part of it that held a slot.
        probe_ms: roundMs(probeMs),
        probe_in_slot_ms: roundMs(probeInSlotMs),
        settle_ms: roundMs(settleMs),
        validate_ms: roundMs(validateMs),
        verify_ms: roundMs(verifyMs),
        verify_in_slot_ms: roundMs(verifyInSlotMs),
        verify_child_ms: roundMs(verification && verification.childMs ? verification.childMs : 0),
        verify_wait_ms: roundMs(verifyWaitMs),
        post_release_ms: roundMs(postReleaseMs),
        cleanup_ms: roundMs(cleanupMs),
        cleanup_in_slot_ms: roundMs(cleanupInSlotMs),
        components_ms: {
            scratch: roundMs(scratchMs),
            probe: roundMs(probeInSlotMs),
            prep: roundMs(prepMs),
            spawn: roundMs(spawnMs),
            settle: roundMs(settleInSlotMs),
            validate: roundMs(validateInSlotMs),
            verify: roundMs(verifyInSlotMs),
            cleanup: roundMs(cleanupInSlotMs),
            tail: roundMs(tailMs),
        },
        log_write_ms: 0,
        // How much of this test's post-exit window was the runner writing log files for *other*
        // tests: log writing is synchronous on the runner's only thread, so it blocks the event
        // loop for everyone and shows up here rather than in the writer's own record.
        log_block_ms: hasSlot ? roundMs(coveredMs(windows, exitedAt ?? acquiredAt, releasedAt)) : 0,
        // When this test held a slot, relative to the start of the run: the occupancy timeline
        // the empty-slot question needs. A slot is held from `acquired` to `released`; a test
        // child runs from `spawned` to `exited`.
        at: {
            enqueued: at(clock.enqueuedAt),
            acquired: at(clock.acquiredAt),
            spawned: at(spawnedAt),
            exited: at(exitedAt),
            released: at(hasSlot ? clock.releasedAt : clock.preconditionAt),
            settled: at(clock.settledAt),
        },
    }
}

function percentile(sorted, fraction) {
    if (sorted.length === 0) return 0
    const index = Math.min(sorted.length - 1, Math.max(0, Math.ceil(fraction * sorted.length) - 1))
    return sorted[index]
}

function distribution(values) {
    const sorted = [...values].sort((lhs, rhs) => lhs - rhs)
    const total = sorted.reduce((sum, value) => sum + value, 0)
    return {
        median: roundMs(percentile(sorted, 0.5)),
        p90: roundMs(percentile(sorted, 0.9)),
        p99: roundMs(percentile(sorted, 0.99)),
        max: roundMs(sorted.length > 0 ? sorted[sorted.length - 1] : 0),
        total: Math.round(total),
    }
}

function topContributors(records, field, count = 20) {
    return [...records]
        .sort((lhs, rhs) => rhs[field] - lhs[field])
        .slice(0, count)
        .map((record) => ({
            plan: record.plan,
            test: record.test,
            status: record.status,
            tokens: record.tokens,
            ms: roundMs(record[field]),
            child_ms: record.child_ms,
            slot_ms: record.slot_ms,
            pre_spawn_ms: record.pre_spawn_ms,
            post_exit_ms: record.post_exit_ms,
            probe_ms: record.probe_ms,
            verify_ms: record.verify_ms,
            verify_wait_ms: record.verify_wait_ms,
            cleanup_ms: record.cleanup_ms,
            log_block_ms: record.log_block_ms,
            components_ms: record.components_ms,
        }))
}

/**
 * Occupancy over the run, one bucket per second: how many slots were held, and in how many of
 * them a test child was running. An empty slot (held - children) is work the scheduler never
 * handed out, and a held slot with no child is runner work. Both are in the same picture, which
 * is the only way to tell them apart after the fact.
 */
function buildTimeline(records, planWallMs, jobs, bucketMs = 1000) {
    const buckets = Math.max(1, Math.ceil(planWallMs / bucketMs))
    const held = new Array(buckets).fill(0)
    const children = new Array(buckets).fill(0)
    const overlap = (start, end, bucket) => {
        const bucketStart = bucket * bucketMs
        return Math.max(0, Math.min(end, bucketStart + bucketMs) - Math.max(start, bucketStart)) / bucketMs
    }
    for (const record of records) {
        const { acquired, released, spawned, exited } = record.at
        if (acquired === null || released === null) continue
        for (let bucket = Math.floor(acquired / bucketMs); bucket < buckets && bucket * bucketMs < released; bucket++) {
            held[bucket] += overlap(acquired, released, bucket)
        }
        if (spawned !== null && exited !== null) {
            for (let bucket = Math.floor(spawned / bucketMs); bucket < buckets && bucket * bucketMs < exited; bucket++) {
                children[bucket] += overlap(spawned, exited, bucket)
            }
        }
    }
    const round = (value) => Math.round(value * 100) / 100
    return {
        bucket_ms: bucketMs,
        slots_held: held.map(round),
        children: children.map(round),
    }
}

/**
 * Event-loop lag. The runner has one JavaScript thread, and every synchronous thing it does around
 * a test happens there: creating a scratch directory, reading a golden, writing the log files. A
 * synchronous section blocks *every* slot at once, and it hides from the per-test intervals: a
 * child that finished while the runner was writing another test's log is not seen to have finished
 * until the write returns, so the wait is charged to that child's `child_ms` and its own
 * `post_exit_ms` stays small. The one measurement that cannot hide it is a timer that reports how
 * late it fired: `gap - period` is time the loop could not service.
 */
const LOOP_SAMPLE_MS = 25

function startLoopMonitor() {
    const stalls = []
    let last = performance.now()
    const timer = setInterval(() => {
        const now = performance.now()
        const gap = now - last
        last = now
        if (gap >= LOOP_SAMPLE_MS * 2) {
            stalls.push({ start: now - gap, end: now, ms: gap })
        }
    }, LOOP_SAMPLE_MS)
    if (typeof timer.unref === 'function') timer.unref()
    return () => {
        clearInterval(timer)
        return stalls
    }
}

/**
 * What this run could and could not read about CPU, for `summary.json`. A `cpu_ms: null` on every
 * test is not "every test used no CPU": on this host class it is "the kernel offered no figure", and
 * a record read a week later has to be able to tell that apart from a runner that stopped measuring.
 * So the run states it once, with the reasons it recorded per test and how many tests declared a
 * budget, instead of leaving the absence to be inferred from 8,000 nulls.
 */
function summarizeCpuReadings(records) {
    const reasons = new Map()
    let withReading = 0
    for (const record of records) {
        if (Number.isFinite(record.cpu_ms)) withReading += 1
        else {
            const reason = record.cpu_reason || NO_CPU_TIME_SKIP
            reasons.set(reason, (reasons.get(reason) || 0) + 1)
        }
    }
    return {
        available: withReading > 0,
        platform: process.platform,
        tests: records.length,
        with_reading: withReading,
        without_reading: records.length - withReading,
        reasons: [...reasons.entries()]
            .sort((lhs, rhs) => rhs[1] - lhs[1] || lhs[0].localeCompare(rhs[0]))
            .map(([reason, count]) => ({ reason, count })),
    }
}

/**
 * The whole run's slot accounting, for `summary.json`. A total without names is how the wrong
 * thing gets optimized, so every total that has a distribution also names its top contributors.
 */
function summarizeSlotTimings(records, planWallMs, jobs, stalls, logWindows, runStartMs) {
    const sum = (field) => records.reduce((total, record) => total + (record[field] || 0), 0)
    const childTotal = sum('child_ms')
    const componentNames = ['scratch', 'probe', 'prep', 'spawn', 'settle', 'validate', 'verify', 'cleanup', 'tail']
    const componentTotals = {}
    for (const name of componentNames) {
        componentTotals[name] = Math.round(
            records.reduce((total, record) => total + (record.components_ms[name] || 0), 0)
        )
    }
    const sortedStalls = [...stalls].sort((lhs, rhs) => rhs.ms - lhs.ms)
    const stallTotal = stalls.reduce((total, stall) => total + stall.ms, 0)
    // A stall is the runner's own thread being unavailable. Naming which of its known synchronous
    // sections the stall overlapped is what turns "the loop was busy" into "the loop was writing
    // logs": the log windows are exact, so the overlap is not a guess.
    const stallCovered = stalls.reduce(
        (total, stall) => total + coveredMs(logWindows, stall.start, stall.end),
        0
    )
    // A `parallel = false` test and a benchmark hold every permit, so `jobs * wall` minus the
    // one-permit sum is not the idle capacity: `slot_ms` counts their slot once. Both quantities
    // are reported, because "the run never handed out this slot" and "this test locked the others
    // out on purpose" are different answers to why the ratio is below `jobs`.
    const capacityMs = records.reduce((total, record) => total + (record.tokens || 1) * record.slot_ms, 0)
    const serialExclusiveMs = records.reduce(
        (total, record) => total + ((record.tokens || 1) - 1) * record.slot_ms,
        0
    )
    // The cases that carry a CPU figure, and the sentences of the ones that do not: the run states
    // which half of its own record answers "what did this cost", so a reading of 0 cases is a fact
    // about the host and never an empty total that reads as a cheap layer.
    const cpuRecords = records.filter((record) => Number.isFinite(record.cpu_ms))
    const absentReadings = [...new Set(
        records.filter((record) => !Number.isFinite(record.cpu_ms)).map((record) => record.cpu_reading)
    )].sort()
    return {
        tests: records.length,
        plan_wall_ms: Math.round(planWallMs),
        cpu: {
            read: cpuRecords.length,
            absent: records.length - cpuRecords.length,
            cpu_ms_total: Math.round(cpuRecords.reduce((total, record) => total + record.cpu_ms, 0)),
            cpu_ms: distribution(cpuRecords.map((record) => record.cpu_ms)),
            top_cpu_ms: topContributors(cpuRecords, 'cpu_ms'),
            absent_reading: absentReadings,
        },
        // Inside a slot: the test child, and the runner work that still happens while the slot is
        // held (creating the child).
        child_ms_total: Math.round(childTotal),
        slot_ms_total: Math.round(sum('slot_ms')),
        no_child_ms_total: Math.round(sum('no_child_ms')),
        idle_ms_total: Math.round(sum('idle_ms')),
        // Each step whole, wherever it ran, and the part of it that held a slot. The runner's own
        // work is the sum of these; moving one out of the slot changes `_in_slot_ms`, not `_ms`.
        scratch_ms_total: Math.round(componentTotals.scratch),
        prep_ms_total: Math.round(componentTotals.prep),
        // How many cases each phase of the line `[PHASES]` counts: the ones that took a slot, that
        // validated, that ran a probe.
        slot_cases: records.filter((record) => record.slot_ms > 0).length,
        validated_cases: records.filter((record) => record.validate_ms > 0).length,
        probed_cases: records.filter((record) => record.probe_ms > 0).length,
        spawn_ms_total: Math.round(componentTotals.spawn),
        settle_ms_total: Math.round(sum('settle_ms')),
        settle_in_slot_ms_total: Math.round(componentTotals.settle),
        validate_ms_total: Math.round(sum('validate_ms')),
        validate_in_slot_ms_total: Math.round(componentTotals.validate),
        cleanup_ms_total: Math.round(sum('cleanup_ms')),
        cleanup_in_slot_ms_total: Math.round(sum('cleanup_in_slot_ms')),
        probe_ms_total: Math.round(sum('probe_ms')),
        probe_in_slot_ms_total: Math.round(sum('probe_in_slot_ms')),
        verify_ms_total: Math.round(sum('verify_ms')),
        verify_in_slot_ms_total: Math.round(sum('verify_in_slot_ms')),
        verify_child_ms_total: Math.round(
            records.reduce((total, record) => total + (record.verify_child_ms || 0), 0)
        ),
        // The queue in front of the verification width, and what each entry still owed after it
        // released its slot. `post_release_ms_total / jobs` is the part of the wall no slot covers,
        // so it is the number that says whether the run is still slot-bound or not.
        verify_wait_ms_total: Math.round(sum('verify_wait_ms')),
        post_release_ms_total: Math.round(sum('post_release_ms')),
        post_release_per_slot_ms: Math.round(sum('post_release_ms') / jobs),
        last_release_ms: Math.round(
            records.reduce((total, record) => Math.max(total, record.at.released || 0), 0)
        ),
        last_settled_ms: Math.round(
            records.reduce((total, record) => Math.max(total, record.at.settled || 0), 0)
        ),
        log_write_ms_total: Math.round(sum('log_write_ms')),
        // The same writing, charged to the tests whose slot it blocked instead of to the writer.
        log_block_ms_total: Math.round(sum('log_block_ms')),
        log_writes: records.filter((record) => record.log_write_ms > 0).length,
        probes: records.filter((record) => record.probe_ms > 0).length,
        verifications: records.filter((record) => record.verify_ms > 0).length,
        // The reported ratio: how many tests' children ran at once, on average, over the plan.
        avg_concurrency: planWallMs > 0 ? Math.round((childTotal / planWallMs) * 100) / 100 : 0,
        // What the slots were actually doing: every held slot, whether or not a child ran in it.
        avg_slots_held: planWallMs > 0 ? Math.round((sum('slot_ms') / planWallMs) * 100) / 100 : 0,
        // Capacity, counted in permits: `jobs * wall` is what the run had, minus what the tests
        // held (a serial test counts `jobs` times) is what nobody used.
        capacity_slot_ms_total: Math.round(planWallMs * jobs),
        serial_tests: records.filter((record) => (record.tokens || 1) > 1).length,
        serial_exclusive_ms_total: Math.round(serialExclusiveMs),
        empty_slot_ms_total: Math.max(0, Math.round(planWallMs * jobs - capacityMs)),
        no_child_ms: distribution(records.map((record) => record.no_child_ms)),
        pre_spawn_ms: distribution(records.map((record) => record.pre_spawn_ms)),
        post_exit_ms: distribution(records.map((record) => record.post_exit_ms)),
        idle_ms: distribution(records.map((record) => record.idle_ms)),
        queue_ms: distribution(records.map((record) => record.queue_ms)),
        child_ms: distribution(records.map((record) => record.child_ms)),
        probe_ms: distribution(records.map((record) => record.probe_ms)),
        verify_ms: distribution(records.map((record) => record.verify_ms)),
        verify_wait_ms: distribution(records.map((record) => record.verify_wait_ms)),
        post_release_ms: distribution(records.map((record) => record.post_release_ms)),
        cleanup_ms: distribution(records.map((record) => record.cleanup_ms)),
        log_block_ms: distribution(records.map((record) => record.log_block_ms)),
        // The runner's own thread, measured instead of inferred.
        loop_lag: {
            sample_ms: LOOP_SAMPLE_MS,
            threshold_ms: LOOP_SAMPLE_MS * 2,
            stall_count: stalls.length,
            stall_ms_total: Math.round(stallTotal),
            stall_ms_covered_by_log_write: Math.round(stallCovered),
            max_stall_ms: roundMs(sortedStalls.length > 0 ? sortedStalls[0].ms : 0),
            top_stalls: sortedStalls.slice(0, 20).map((stall) => ({
                at_ms: Math.round(stall.start - runStartMs),
                ms: roundMs(stall.ms),
            })),
        },
        // `scratch`, `probe`, `prep`, `spawn`, `settle`, `validate`, `verify`, `cleanup` and `tail`
        // are the partition of every held slot's not-child time, so they sum to `no_child_ms_total`;
        // the `_ms_total` fields above are the same steps whole, wherever they ran.
        components_ms: componentTotals,
        timeline: buildTimeline(records, planWallMs, jobs),
        top_no_child_ms: topContributors(records, 'no_child_ms'),
        top_pre_spawn_ms: topContributors(records, 'pre_spawn_ms'),
        top_post_exit_ms: topContributors(records, 'post_exit_ms'),
        top_idle_ms: topContributors(records, 'idle_ms'),
        top_child_ms: topContributors(records, 'child_ms'),
        top_probe_ms: topContributors(records, 'probe_ms'),
        top_verify_ms: topContributors(records, 'verify_ms'),
        top_verify_wait_ms: topContributors(records, 'verify_wait_ms'),
        top_post_release_ms: topContributors(records, 'post_release_ms'),
        top_cleanup_ms: topContributors(records, 'cleanup_ms'),
        top_log_block_ms: topContributors(records, 'log_block_ms'),
    }
}

/**
 * The tests whose own work is in progress right now -- from before their precondition to after
 * their verification script -- by the name a reader knows them by.
 *
 * One consumer: the tree watcher (`[TREE]`, test/tools/tree-guard.mjs). When a path appears under
 * the checkout while a test is running, the set is what it was while it appeared, so the line that
 * reports a file the run left behind names the tests that could have written it instead of asking
 * the next person to bisect a 9,465-test layer. It is a diagnosis only: the verdict is `git status`
 * read before and after the run, and a path nobody was running when it appeared is still a failure.
 */
const inFlight = new Map()
let inFlightNext = 1

function enterInFlight(test) {
    const id = inFlightNext++
    // The case as the plan writes it is relative to the plan file (`../../../cases/...`), which is
    // not a path a reader can open: the absolute one, made relative to the checkout, is.
    const fromRoot = test.case && test.__planPath
        ? path.relative(REPO_ROOT, entryCasePath(test)).split(path.sep).join('/')
        : test.case || ''
    inFlight.set(id, { plan: test.__planId || '', name: test.name, case: fromRoot })
    return id
}

function leaveInFlight(id) {
    inFlight.delete(id)
}

/**
 * What a run that is ended from outside was doing: a line per case that had started and not settled,
 * with the last step it passed and how long ago that was. The results are printed in plan order, so
 * one case that never comes back leaves every later result unprinted, and the log alone cannot say
 * which case it was or whether it stood at the card's lock, at its probe or in its own process.
 */
export function unsettledCaseLines(entries, now) {
    const lines = []
    for (const { entry, clock, holdsGpuLock } of entries) {
        if (entry.settled || clock.dependenciesDoneAt === undefined) continue
        const steps = [
            ['checking the result', clock.releasedAt],
            ['running', clock.acquiredAt],
            ['waiting for a slot', clock.preconditionAt],
            ['at its probe', clock.probeAt],
            ['waiting to start', clock.dependenciesDoneAt]
        ]
        const [step, since] = steps.find(([, at]) => at !== undefined)
        if (step === 'waiting to start' && !holdsGpuLock) continue
        lines.push(
            `[ENDED] ${listedName(entry.plan, entry.test)}: ${step} for ${((now - since) / 1000).toFixed(1)} s` +
                `${holdsGpuLock ? ', holding the GPU case lock' : ''}`
        )
    }
    return lines
}

/**
 * The run's order: plan and test order, with the cases that run alone (`isSerial`), and the cases that
 * read the result of one, after all the others. A case that runs alone waits until every slot is back and
 * holds the queue behind it, so in the middle of a run it leaves the whole width idle; at the end it
 * keeps nobody waiting, and a run that reaches its time cap has read the cases that share the machine.
 */
export function aloneLast(entries) {
    const last = new Set(entries.filter((entry) => isSerial(entry.plan, entry.test)))
    for (let size = -1; size !== last.size; ) {
        size = last.size
        for (const entry of entries) {
            if (entry.dependencies.some((dependency) => last.has(dependency))) last.add(entry)
        }
    }
    return [...entries.filter((entry) => !last.has(entry)), ...entries.filter((entry) => last.has(entry))]
}

/**
 * Run every selected test, at most `options.jobs` a time, and print the results in the run's order
 * (`aloneLast`): a status line, its failure details and its log files are the same as a serial run's,
 * in the same place, whichever test finishes first. A test that compares against an earlier one
 * waits for it; a test marked serial (`isSerial`) holds every slot while it runs.
 */
async function executePlans(plans, options, sharedVars, logDir) {
    const written = []
    for (const plan of plans) {
        for (const test of plan.tests) {
            written.push({ plan, test, index: written.length, dependencies: [], settled: false, outcome: null })
        }
    }
    const byName = new Map()
    const byPlanName = new Map()
    for (const entry of written) {
        if (!byName.has(entry.test.name)) byName.set(entry.test.name, entry)
        byPlanName.set(`${entry.plan.id}/${entry.test.name}`, entry)
    }
    for (const entry of written) {
        const references = []
        if (entry.test.kind === 'differential' && entry.test.compare_to) references.push(entry.test.compare_to)
        if (entry.test.__backendReference) references.push(entry.test.__backendReference)
        entry.dependencies = references
            .map((name) => byPlanName.get(`${entry.plan.id}/${name}`) || byName.get(name))
            .filter((dependency) => dependency && dependency !== entry)
    }
    const entries = aloneLast(written)

    // With a pool the slots are the tokens the run holds, and start empty: the lease fills them. Without
    // one they are `--jobs`.
    const slots = new Slots(options.jobs)
    // Two things around a test are processes of their own but are not the test program, and neither
    // needs the test slot: a `skip_unless` precondition is the runner asking the host a question,
    // and a verification script reads the result after the child is gone. Each gets its own width,
    // so a probe that hangs for its whole timeout cannot own one of the run's slots.
    // Measured: 1,920 verification scripts booting node inside their slot were 168-265 s, and 75-83
    // probes inside theirs 44-304 s, of the 255-532 s this plan spent holding slots with no test
    // process in them.
    // One width for both, `--jobs`: a probe may hang for its whole `skip_unless_timeout_ms`, and a
    // one-wide lane turns one hung probe into a stall of every probe behind it. Measured with a
    // one-wide probe lane: two 120 s MNIST preconditions left 42 probe tests queued and the run's
    // last 150 s with no slot held at all. `jobs`-wide, the same timeouts cost one lane each.
    const probes = new Slots(options.jobs)
    const verifications = new Slots(options.jobs)
    const summary = {
        pass: 0, fail: 0, skip: 0, xfail: 0, timedOut: 0, crashed: 0,
        // The cases the compiler never let start: the library their passes come from did not compile,
        // and the case's own output named it (`libraryRefusalOf`). Neither green nor red, counted in
        // the total like every other verdict, and printed as its own field -- folding them into `fail`
        // would make one broken library look like N broken cases, and into `skip` would say the plan
        // chose not to run them.
        notrun: 0,
        // The libraries of this run's install that did not compile before it started, one row each
        // (`preflightLibraries`): the run is red on these even when every case it could still ask
        // passed. Empty on a run whose libraries all compile, which is why the summary line prints
        // nothing about them then.
        libraryReds: [],
        // How many of the skips are the build's, not the host's: an entry that declares
        // `build = [...]` and is read on another build is skipped with its reason and counted here as
        // well, so the number is a part of `skip` and is printed beside it (`skipped by build: N`).
        skippedByBuild: 0,
        // The cases the test-time cap did not run or cut short, one row per case: neither a pass nor a red.
        capped: 0, cappedRows: [], capReached: false, capLimitMs: testCapMs(),
        // How many cases were given a second attempt because their first attempt timed out, and
        // how many of those came back green. The green one is already in `pass`; these two say that
        // it was not green first time (see `printRunSummary`). `rerunTimedOut` is the part of
        // `rerun` whose own bound took it; the rest were compared with one of those.
        rerun: 0, rerunPassed: 0, rerunTimedOut: 0,
        // One row per known failure this run accepted: the name the `[XFAIL]` line printed and the
        // sentence the plan wrote for what would end it. Collected where the verdict is counted,
        // because that is the one place that knows the mark fired -- a roster read off the plan tree
        // instead would list marks that did not run here (a back end this host skipped, a tier the
        // run did not select) as if they had.
        knownRows: [],
        // The cases the host's own scheduling left unreadable, and with each one the figures that
        // decided it (`loadClassOf`): neither `pass` nor `fail`, its own count and its own roster
        // (`printNotComparableRoster`), and the next quiet reading judges the case. The figures travel
        // with the name so the roster can state the window a reader would otherwise have to ask for.
        notcomparable: 0, notComparableRows: [],
        // The cases whose own CPU time crossed the quarter-of-timeout line: recorded, not judged, so
        // they are passes with a figure to read, and the roster names them and quotes the sentence.
        marginOverLineRows: [],
    }
    // Results by test name, as a serial run had them: a differential test and a back end after
    // the first read the result of the test they compare against.
    const completed = new Map()
    // The collector's count reports, read from the raw stderr of each injected case after it ends.
    // A case that ran twice (the timeout retry) contributes both reports; a case that never printed
    // one is absent here and stays in the injected total, not in a zero.
    const gcReports = []
    const recordGcReports = (entry, result) => {
        if (options.gcMode !== 'counts' || !entry.test.__gcModeApply || !result) return
        const reports = parseGcCountsReports(result.stderr)
        if (reports.length === 0) return
        gcReports.push({ test: `${entry.plan.id}/${entry.test.name}`, reports })
    }
    const startedAt = performance.now()
    // The test-time cap (`TEST_CAP_MINUTES`): the clock is the first slot taken, so that the build, the
    // queue and the wait for tokens are not test time. `active` is the cases holding a slot now.
    const cap = { startedAt: null, tripped: false, limitMs: testCapMs() }
    const active = new Set()
    const tripCap = () => {
        cap.tripped = true
        summary.capReached = true
        console.log(`${COLORS.yellow}[CAP]${COLORS.reset} ${capLabel(cap.limitMs)} of test time reached: no new case starts, running cases are ended`)
        for (const entry of active) entry.capCut = true
        for (const child of [...LIVE_CHILDREN]) killProcessTree(child)
    }
    const capTimer = setInterval(() => {
        if (!cap.tripped && capReached(cap.startedAt, performance.now(), cap.limitMs)) tripCap()
    }, Math.max(20, Math.min(1000, Math.floor(cap.limitMs / 10))))
    capTimer.unref()
    const cappedOutcome = () => ({ status: 'capped', reason: 'not run: the test-time cap was reached' })
    // Windows in which the runner was synchronously writing a test's log files: the one section it
    // can point at when a slot's post-exit time turns out to be someone else's work.
    const logWindows = []
    const stopLoopMonitor = startLoopMonitor()
    let printed = 0
    let printedPlan = null
    // The record of the case lines this run prints, written beside the printer that prints them
    // (test/tools/transcript.mjs). `main` reads it back at the end and refuses the run when the
    // file does not hold what the summary counted: a line printed and a line counted are one act
    // here, so a transcript that is short is output that did not arrive, and a run whose record is
    // short measured nothing a gate can use.
    const transcript = openTranscript(logDir)

    const printResult = (entry) => {
        const { plan, test, outcome } = entry
        entry.logWriteMs = 0
        // A case its own bound took is not printed here: it gets a second attempt at the end of the
        // run (`executePlans`), and its one line then carries both attempts. Printing the timeout
        // now would print the case's verdict twice -- once red, once whatever the second attempt
        // decided -- and a reader counting lines would count two verdicts for one case. The first
        // attempt's logs are written now, under `rerun/first/`, so the timeout's own output and the
        // bound that produced it are kept instead of being overwritten by the second attempt.
        if (rerunCandidate(entry, options)) {
            entry.rerunPending = true
            const writeStarted = performance.now()
            writeLogFiles(plan, test, outcome.result, outcome.status, logDir, RERUN_FIRST_DIR, options.keepOutput)
            entry.logWriteMs = performance.now() - writeStarted
            return
        }
        // The one output `--list-known` has, recorded in the order the results are printed -- plan
        // and test order, whichever test finished first -- and before the skip below returns, since
        // a skipped case is one of the four verdicts this list exists to tell apart. `xfail` is
        // printed as `known`: the run's own word for it is the plan's mark, and the list is a
        // reading of the marks, not a second vocabulary.
        if (options.listKnownRows) {
            // `reading` is the comparable form of this verdict's first line, and it is present for
            // every verdict rather than for failures only: `known -> fail` is one of the moves a
            // merge gate has to see, and a field that exists only once something is red cannot see
            // it. A `skip` carries its reason, a pass carries nothing, and both say so instead of
            // being absent -- an absent key and a null one read the same to a careless comparison,
            // and only one of them means "this run had nothing to say".
            const first = outcome.status === 'skip'
                ? outcome.reason
                : Array.isArray(outcome.failures) && outcome.failures.length > 0 ? outcome.failures[0] : null
            options.listKnownRows.push({
                name: listedName(plan, test),
                verdict: outcome.status === 'xfail' ? 'known' : outcome.status,
                reading: normalizeReading(first),
                reading_version: READING_NORMAL_VERSION,
            })
        }
        if (plan !== printedPlan) {
            printPlanHeader(plan)
            printedPlan = plan
        }
        if (outcome.status === 'capped') {
            summary.capped++
            summary.cappedRows.push({ plan: plan.id, name: listedName(plan, test) })
            transcript.caseLine(printStatusLine('capped', test.name))
            return
        }
        if (outcome.status === 'skip') {
            summary.skip++
            if (outcome.build === true) summary.skippedByBuild++
            // The word on the line is where a reader looking at a screen of skips finds the ones the
            // build caused; the detail line below says which list and which build.
            transcript.caseLine(printStatusLine('skip', test.name, outcome.build === true ? 'build' : ''))
            // Where the case came from, before why it did not run: a skip count is read per plan,
            // and for a copy the plan a reader would open is the sweeper's.
            const source = sweepSourceLine(test)
            if (source) printDetailLines([source])
            printDetailLines([outcome.reason])
            return
        }
        // A case whose own card refused it with a driver out-of-memory, after the one allowed retry
        // (or when no other card had the room to retry), is not a red of the case and not a green: it
        // is not run, with the cards named. `summary.notrun` already exists for the library refusal
        // below; the verdict is the same "neither green nor red" and is counted apart from both.
        if (outcome.status === 'notrun') {
            summary.notrun++
            refileTimingRow(entry, 'notrun')
            transcript.caseLine(printStatusLine('notrun', test.name, 'driver OOM'))
            const source = sweepSourceLine(test)
            if (source) printDetailLines([source])
            printDetailLines([outcome.notRunReason || 'not run: driver out of memory'])
            return
        }
        // A case the compiler refused because a library its passes come from does not compile never
        // asked its own question: the verdict belongs to the library, and the case is "not run" -- not
        // a red of its own (one broken library is not N broken cases; the library's red and the exit
        // code carry it) and not a skip (the plan did not choose to leave it out). The library is named
        // from the case's own refusal (`libraryRefusalOf`), so `std::opt`'s red is filed under `opt`
        // without this runner owning a table of which pass lives in which library -- but only when the
        // preflight read that library as red (`libraryRefusalFiling`). A refusal naming another
        // library stays a failure of the case.
        if (outcome.status === 'fail') {
            const refusal = libraryRefusalFiling(outcome, options)
            if (refusal) {
                outcome.status = 'notrun'
                outcome.library = refusal.library
                summary.notrun++
                // The row was written when the case settled, with the verdict it had then (`fail`).
                // This run files the case under `not run`, so the row is brought to that verdict
                // here: one case, one status, whoever reads it (`refileTimingRow`).
                refileTimingRow(entry, 'notrun')
                const sentence =
                    `未跑：库 ${refusal.library} 编不过` +
                    (refusal.diagnostic ? `（第一条诊断：${refusal.diagnostic}）` : '')
                transcript.caseLine(printStatusLine('notrun', test.name, `库 ${refusal.library} 编不过`))
                const source = sweepSourceLine(test)
                if (source) printDetailLines([source])
                printDetailLines([sentence])
                return
            }
        }
        summary[outcome.status]++
        // The third answer's own row, with the figures that decided it: the count says how many
        // cases the host left unread, and the roster has to say which, in which window.
        if (outcome.status === 'notcomparable') {
            summary.notComparableRows.push({
                name: listedName(plan, test),
                sentence: outcome.notComparable,
                load1: outcome.load ? outcome.load.load1 : null,
                nproc: outcome.load ? outcome.load.nproc : null,
                availableCores: outcome.load ? outcome.load.availableCores : null,
            })
        }
        // A green row whose reading crossed the margin line: a pass with a figure, rostered so the
        // figure is in the run's output and not only in `summary.json` (`printMarginOverLineRoster`).
        if (outcome.marginOverLine) {
            summary.marginOverLineRows.push({ name: listedName(plan, test), sentence: outcome.marginOverLine })
        }
        // The known failure's own row for the closing roster: the name the red printed, and the
        // sentence the plan says would end it. Pushed here rather than derived from the plan tree
        // afterwards, so the roster is a reading of the run -- exactly the marks that fired in it.
        if (outcome.status === 'xfail') {
            summary.knownRows.push({ name: listedName(plan, test), endsWhen: test.__knownFailEndsWhen || null })
        }
        // A failing run that ended without an exit code is one of two things, and the summary says
        // which: the timeout took it, or a signal did. (A marked failure is counted as `xfail`
        // above and is not classified here -- the mark's own note says what it is.)
        if (outcome.status === 'fail' && outcome.result) {
            if (outcome.result.timedOut) summary.timedOut++
            else if (outcome.result.signal) summary.crashed++
        }
        transcript.caseLine(printStatusLine(outcome.status, test.name, outcome.metric))
        // The cores a case declared and the cores its own report says it could use, so a reader sees
        // whether the case ran as wide as it asked; a mask below the declaration is a warning, and
        // `unknown` means the case reported none -- the cores it was pinned to are not evidence of
        // the ones it got.
        if (outcome.result && outcome.result.coresDeclared) {
            const declared = outcome.result.coresDeclared
            const mask = outcome.result.maskCores
            printDetailLines([`cores=${declared} mask=${mask ?? 'unknown'}`])
            if (mask !== null && mask !== undefined && mask < declared) {
                console.log(`    ${COLORS.yellow}[WARN]${COLORS.reset} ${test.name}: mask has ${mask} core(s), fewer than the ${declared} declared`)
            }
        }
        // The third answer's sentence, under its line: the case was neither seen going wrong nor
        // seen going right, and the two figures that decided it are the reason the reading was
        // withheld -- a reader who sees only the tag would have to go looking for the window.
        if (outcome.status === 'notcomparable' && outcome.notComparable) {
            printDetailLines([outcome.notComparable])
        }
        // The file this red belongs to, printed beside the red: the verdict line and the header
        // above it name the sweeper that ran the copy, and a reader who opens the sweeper finds
        // no such test. See `sweepSourceLine`.
        if (outcome.status !== 'pass') {
            const source = sweepSourceLine(test)
            if (source) printDetailLines([source])
        }
        // Who ends this red, printed beside the red. An owner that exists only in the plan file is a
        // promise the person reading the gate never sees, and the field would then be read by
        // nothing but the load-time check -- which is the shape this project already called worse
        // than no mark at all.
        if (test.__knownFail && typeof test.known_fail_owner === 'string') {
            printDetailLines([`known_fail_owner: ${test.known_fail_owner}`])
        }
        if (outcome.failures.length > 0) {
            const note = test.__knownFail ? test.known_fail_note || test.failure_note : test.failure_note
            if (note) {
                printDetailLines([`note: ${note}`])
            }
            // The pointer to the whole output, computed once: it is printed before the twelve-line
            // tail, and again on the line that cuts the tail, so a reader who stops at the tail has
            // been told twice where the rest is.
            const pointer = outcome.status === 'fail'
                ? fullOutputLine(logPathOf(plan, test, outcome.status, logDir))
                : ''
            if (outcome.status === 'fail') {
                printDetailLines([pointer])
            }
            printDetailLines(outcome.failures)
            // A regex that matched nothing prints its pattern and the head of what it read, before
            // the tail: the two ends of the output are two different readings.
            if (outcome.status === 'fail') printMatchDiagnostics(outcome.result && outcome.result.matchDiagnostics)
            if (outcome.status === 'fail') printFailedOutput(outcome.result, pointer)
        }
        const writeStarted = performance.now()
        writeLogFiles(plan, test, outcome.result, outcome.status, logDir, '', options.keepOutput)
        entry.logWriteMs = performance.now() - writeStarted
        logWindows.push({ start: writeStarted, end: performance.now() })
    }

    // Results are printed strictly in the run's order: whichever test finishes first, the
    // output is the serial run's output. A result waits until every earlier one is out.
    const drain = () => {
        while (printed < entries.length && entries[printed].settled) {
            printResult(entries[printed])
            printed++
        }
    }

    // The permits the cases that have not finished still need: the lease sizes itself to this, so a run
    // whose tail has fewer cases than tokens gives the rest back. The number a case asks for is the
    // threads it declares, never more than the run's width (a case that declares eight in a run of four
    // waits inside the lease for four, and does not take eight from the pool beside it).
    const permitsOf = (entry) => (isSerial(entry.plan, entry.test) ? options.jobs : Math.min(options.jobs, declaredThreads(entry.test)))
    let remainingPermits = 0
    for (const entry of entries) remainingPermits += permitsOf(entry)

    const progress = []
    const onEnded = () => {
        for (const line of unsettledCaseLines(progress, performance.now())) fs.writeSync(2, `${line}\n`)
        process.exit(143)
    }
    process.once('SIGTERM', onEnded)

    for (const entry of entries) {
        // When the slot was taken, when the child existed and when the slot went back: the
        // scheduler's own accounting, recorded for every test whether it passes, fails or skips.
        const clock = {}
        const marks = {}
        const shown = { entry, clock, holdsGpuLock: false }
        progress.push(shown)
        clock.runStart = startedAt
        entry.promise = (async () => {
            clock.enqueuedAt = performance.now()
            if (entry.dependencies.length > 0) {
                await Promise.all(entry.dependencies.map((dependency) => dependency.promise))
            }
            clock.dependenciesDoneAt = performance.now()
            const serial = isSerial(entry.plan, entry.test)
            // A serial case holds every slot; one that declares how many threads it runs holds that
            // many, never more than the run has.
            const tokens = serial ? options.jobs : Math.min(options.jobs, declaredThreads(entry.test))
            clock.serial = serial
            clock.tokens = tokens
            let taken = 0
            const wantsProbe = Array.isArray(entry.test.skip_unless) && entry.test.skip_unless.length > 0
            // A test that needs another test's result queues at the front: it starts right after
            // its reference instead of behind every test of the run, which would also delay the
            // in-order printer until the end.
            const priority = slotPriority(entry)
            let scratch = null
            let probeHeld = false
            let slotAcquired = false
            let slotReleased = false
            let gpuLock = null
            // The test's own work starts when it holds a slot: before that it is a promise waiting
            // in the queue, and every entry in the run has one of those from the moment the plan is
            // expanded -- `enterInFlight` at the top of this function put 7,270 of them on the
            // `[TREE]` line at once. `runOneTest` releases the slot the moment the test's own
            // process is gone, which is the other end of the same window.
            let flight = null
            // Idempotent: `runOneTest` releases the slot the moment the test's own process is gone,
            // and the finally block releases it for a test that never got that far (a skip, a
            // runner error).
            const releaseSlot = () => {
                if (slotReleased) return
                slotReleased = true
                remainingPermits -= permitsOf(entry)
                if (slotAcquired) slots.release(taken, serial)
                clock.releasedAt = performance.now()
            }
            try {
                if (cap.tripped) {
                    entry.outcome = cappedOutcome()
                    return
                }
                if (usesGpuCaseLock(entry.test)) {
                    // Held across the precondition probe, the card choice, the case and its
                    // verification: a second case of ours on the same host waits here until this
                    // one is gone. A case of another lane is not ours to stop or to name; the lock
                    // is only between the runner's own GPU cases.
                    gpuLock = await acquireGpuCaseLock({
                        label: listedName(entry.plan, entry.test),
                        onWait: reportGpuLockWait
                    })
                    shown.holdsGpuLock = true
                    if (cap.tripped) {
                        entry.outcome = cappedOutcome()
                        return
                    }
                }
                if (wantsProbe && !serial) {
                    // The probe runs before the slot is taken: it checks the host, it does not run
                    // the test, and the two MNIST probes plus five device probes on a host that
                    // cannot download held slots for 4-17 s each. A serial test keeps everything
                    // inside its slot: nothing may run next to it at all, probe included.
                    await probes.acquire(1)
                    probeHeld = true
                    scratch = createTestScratchDir(entry.test)
                    clock.scratchAt = performance.now()
                    const scratchRelative = path.relative(REPO_ROOT, scratch).split(path.sep).join('/')
                    // Before the probe, and before the card: "is my product there" is a question
                    // about this build and not about the host, and its answer fails the test.
                    const absent = missingArtifacts(entry.test, sharedVars, scratchRelative, options)
                    if (absent.length > 0) {
                        const casePath = entryCasePath(entry.test)
                        const result = missingArtifactResult(casePath, absent)
                        entry.outcome = { status: 'fail', result, metric: '', failures: result.failures }
                        return
                    }
                    // The host checks begin here: the `skip_unless` probe and the card selection
                    // are both questions about the machine, and they are counted as such. The
                    // probe goes first and holds no card: a test that cannot run on this host
                    // never takes one.
                    clock.probeAt = performance.now()
                    const answer = await checkPrecondition(entry.test, sharedVars, scratch, scratchRelative, options)
                    const deviceSkip = answer ? null : await selectCudaDeviceFor(entry.test)
                    clock.preconditionAt = performance.now()
                    probes.release(1)
                    probeHeld = false
                    if (answer) {
                        entry.outcome = preconditionOutcome(entry.test, answer)
                        return
                    }
                    if (deviceSkip) {
                        entry.outcome = { status: 'skip', reason: deviceSkip }
                        return
                    }
                }
                // The permits taken are the tokens the case holds: what it asked for, or what the run is
                // allowed when that is less (a serial case holds every permit the run has).
                taken = await slots.acquire(tokens, priority, serial)
                clock.tokens = taken
                slotAcquired = true
                clock.acquiredAt = performance.now()
                if (cap.tripped) {
                    entry.outcome = cappedOutcome()
                    return
                }
                if (cap.startedAt === null) cap.startedAt = clock.acquiredAt
                active.add(entry)
                // Here, and not at the top: from this line to the `finally` below, anything that
                // appears under the checkout is this test's doing (the `[TREE]` line says so by
                // name). A `skip_unless` probe runs before this point and is not covered -- it asks
                // the host a question, and the two things it may start answer on stdout.
                flight = enterInFlight(entry.test)
                if (!wantsProbe || serial) {
                    scratch = createTestScratchDir(entry.test)
                    clock.scratchAt = performance.now()
                    const scratchRelative = path.relative(REPO_ROOT, scratch).split(path.sep).join('/')
                    // The same question the probe branch asks first, and for the same reason: a
                    // product this test reads is this build's, not the host's, and its absence fails.
                    const absent = missingArtifacts(entry.test, sharedVars, scratchRelative, options)
                    if (absent.length > 0) {
                        const casePath = entryCasePath(entry.test)
                        const result = missingArtifactResult(casePath, absent)
                        entry.outcome = { status: 'fail', result, metric: '', failures: result.failures }
                        return
                    }
                    // The mark is only taken for a test that has a precondition: `performance.now()`
                    // around a call that returns at once is a rounding artefact (0.1 ms) on
                    // thousands of tests, not a probe, and it would be counted as one.
                    if (wantsProbe) clock.probeAt = performance.now()
                    const answer = await checkPrecondition(entry.test, sharedVars, scratch, scratchRelative, options)
                    if (wantsProbe) clock.preconditionAt = performance.now()
                    if (answer) {
                        entry.outcome = preconditionOutcome(entry.test, answer)
                        return
                    }
                    // A serial test (or one with no probe) picks its card inside its own slot:
                    // nothing may run next to a serial test, and the selection is a child process.
                    const deviceSkip = await selectCudaDeviceFor(entry.test)
                    if (deviceSkip) {
                        entry.outcome = { status: 'skip', reason: deviceSkip }
                        return
                    }
                }
                const scratchRelative = path.relative(REPO_ROOT, scratch).split(path.sep).join('/')
                // A test that may be retried after a driver out-of-memory keeps its slot until the
                // retry decision: the second attempt is part of the same case, not a new one that
                // could run beside the other tests while it waits for a card. Every other case
                // still gives the slot back the moment its process is gone.
                const releaseFirstAttempt =
                    serial ? null : mayRetryGpuOom(entry.test) ? () => {} : releaseSlot
                let result
                try {
                    result = await runOneTest(
                        entry.test,
                        sharedVars,
                        // A serial test passes no hook and keeps its slot to the end: it was marked
                        // because it shares something outside its own scratch directory, and its
                        // verification script may read that same thing.
                        { options, completed, planId: entry.plan.id, clock, verifications, releaseSlot: releaseFirstAttempt },
                        scratch,
                        scratchRelative,
                        marks
                    )
                } catch (error) {
                    const casePath = entryCasePath(entry.test)
                    result = runnerErrorResult(casePath, error && error.message ? error.message : String(error))
                }
                clock.validatedAt = performance.now()
                if (entry.capCut) {
                    // The cap ended this case, so its result is the kill's, not the case's.
                    entry.outcome = cappedOutcome()
                    return
                }
                if (result.status === 'skip') {
                    entry.outcome = { status: 'skip', reason: result.reason }
                    return
                }
                if (
                    driverOutOfMemoryOf(result) &&
                    mayRetryGpuOom(entry.test) &&
                    entry.test.__cudaDevice
                ) {
                    // A driver out-of-memory on the card the runner chose is the host's refusal, not
                    // a verdict the case reached: wait a little for a busy card to drain, then try
                    // once more on the card with the most room left except the one that refused.
                    // The failed card is excluded even if its reader has since gone; retrying the
                    // card that just refused would not be a second attempt. The card and the wait
                    // are recorded on the result; the reason a waiter prints is our own holder's
                    // label and pid, never another account's process.
                    const firstCard = entry.test.__cudaDevice
                    const waitMs = gpuOomWaitMs()
                    await waitGpuOomMs(waitMs)
                    if (entry.capCut) {
                        entry.outcome = cappedOutcome()
                        return
                    }
                    let next = null
                    try {
                        next = await chooseFreeDevice({ excludeOrdinal: firstCard.ordinal })
                    } catch (error) {
                        next = { kind: 'absent', reason: error && error.message ? error.message : String(error) }
                    }
                    if (next.kind === 'device') {
                        console.error(
                            `${COLORS.yellow}[GPU]${COLORS.reset} ${listedName(entry.plan, entry.test)}: ` +
                                `driver out of memory on card ${firstCard.ordinal}; waiting ${waitMs} ms, ` +
                                `then retrying once on card ${next.ordinal}, which has the most remaining memory`
                        )
                        rememberCudaDevice(entry.test, next)
                        // The retry is a fresh attempt: the failed attempt's scratch directory is not
                        // its state. The first attempt's output is replaced below by the second's;
                        // the OOM line in the run's output and this record name what was tried.
                        if (scratch) {
                            fs.rmSync(scratch, { recursive: true, force: true })
                        }
                        scratch = createTestScratchDir(entry.test)
                        clock.scratchAt = performance.now()
                        const retryScratchRelative = path.relative(REPO_ROOT, scratch).split(path.sep).join('/')
                        let retryResult
                        try {
                            retryResult = await runOneTest(
                                entry.test,
                                sharedVars,
                                {
                                    options,
                                    completed,
                                    planId: entry.plan.id,
                                    clock,
                                    verifications,
                                    releaseSlot: serial ? null : releaseSlot
                                },
                                scratch,
                                retryScratchRelative,
                                marks
                            )
                        } catch (error) {
                            retryResult = runnerErrorResult(
                                entryCasePath(entry.test),
                                error && error.message ? error.message : String(error)
                            )
                        }
                        retryResult.gpuOom = {
                            first_card: firstCard.ordinal,
                            retry_card: next.ordinal,
                            wait_ms: waitMs,
                            attempts: 2
                        }
                        result = retryResult
                        clock.validatedAt = performance.now()
                        if (entry.capCut) {
                            entry.outcome = cappedOutcome()
                            return
                        }
                        if (driverOutOfMemoryOf(result)) {
                            result.status = 'notrun'
                            result.notRunReason =
                                `not run: driver out of memory on card ${firstCard.ordinal}, ` +
                                `then again on card ${next.ordinal} after one retry`
                        }
                    } else {
                        console.error(
                            `${COLORS.yellow}[GPU]${COLORS.reset} ${listedName(entry.plan, entry.test)}: ` +
                                `driver out of memory on card ${firstCard.ordinal}; after ${waitMs} ms ` +
                                `no other card is eligible; not run`
                        )
                        const whyNoCard =
                            next && next.kind === 'busy'
                                ? `no other card has at least ${freeMemoryLimitMib(process.env)} MiB free: ` +
                                  (next.cards || [])
                                      .map(
                                          (card) =>
                                              `card ${card.ordinal} ${card.usedMiB}/${card.totalMiB} MiB ` +
                                              `(${remainingMiB(card)} MiB free)`
                                      )
                                      .join(', ')
                                : next && typeof next.reason === 'string'
                                  ? next.reason
                                  : 'no other card has enough free memory'
                        result.status = 'notrun'
                        result.notRunReason =
                            `not run: driver out of memory on card ${firstCard.ordinal}; ${whyNoCard}`
                        result.gpuOom = {
                            first_card: firstCard.ordinal,
                            retry_card: null,
                            wait_ms: waitMs,
                            attempts: 1
                        }
                    }
                    if (result.status === 'skip') {
                        entry.outcome = { status: 'skip', reason: result.reason }
                        return
                    }
                }
                recordGcReports(entry, result)
                completed.set(`${entry.plan.id}/${entry.test.name}`, result)
                completed.set(entry.test.name, result)
                if (entry.test.__knownFail && result.status !== 'notrun') {
                    // A known failure that fails is reported and counted apart, and does not fail
                    // the run. One that passes fails the run: the mark is out of date.
                    if (result.status === 'fail') {
                        // A mark says "this case fails", not "this case fails for this reason". A
                        // case that starts failing differently is a new defect wearing an old name,
                        // so a plan may pin a fragment of the message it expects: one that no
                        // longer appears turns the run red, the same way a mark that starts
                        // passing does. Unset is legal and pins nothing.
                        const pinned = entry.test.__knownFailMsg
                        // This column IS the verdict and NOT the case's output: the failure lines
                        // the runner assembled about the case, then what the case printed. Only
                        // `known_fail_msg` reads it, and it has to read the first part: an entry with
                        // a verification script is judged by two programs, and `verifyFailureLines`
                        // carries the second one's text here (`verification output: ...`). Measured
                        // on the gate host, by narrowing this column to the case's own
                        // output and running every plan that carries a pin: the two pins of
                        // `feat.linear.effects_model_edges` stopped matching (`CTRL edge(s)`,
                        // `CTRL input(s)` -- both are lines their verifiers print), and every other
                        // pin in the tree still matched, so the runner's own text is read by those
                        // two verifiers and by no pin that names the case's output.
                        //
                        // A `prints` condition must never be matched against this column: a failure
                        // line quotes the line a run did not find (`output does not contain '<line>'`),
                        // so the condition would be satisfied by the sentence saying it was not (see
                        // `observedOutput`).
                        const verdictText = `${(result.failures || []).join('\n')}\n${result.stdout || ''}\n${result.stderr || ''}`
                        if (pinned !== null && !verdictText.includes(pinned)) {
                            const first = `${(result.failures || [])[0] || result.stderr || result.stdout || '(no output)'}`
                                .split('\n')[0]
                            result.status = 'fail'
                            result.failures.push(
                                `known failure changed its mind: expected "${pinned}", got "${first.trim()}"`,
                            )
                        } else if (endConditionHasArrived(entry.test, observedOutput(result))) {
                            // Strict xfail: a mark whose ending has arrived stops being an excuse the
                            // moment the run reads it. Left as an XFAIL it would be a green nobody has
                            // to look at again -- the debt the STALE snippet entries carried, where
                            // the thing to do is delete the entry and the reading exists to make
                            // somebody do it.
                            result.status = 'fail'
                            result.failures.push(
                                `known failure has ended: this entry already ${describeEndCondition(entry.test.__knownFailEndsWhen)}` +
                                    ' -- delete the mark',
                            )
                        } else {
                            result.status = 'xfail'
                        }
                    } else {
                        result.status = 'fail'
                        result.failures.push(
                            `marked known_fail` +
                                (entry.test.__backend
                                    ? ` on '${entry.test.__backend}' but passes: remove the mark`
                                    : ' but passes, so the mark is out of date and must be removed'),
                        )
                    }
                }
                entry.outcome = {
                    status: result.status,
                    result,
                    metric: formatMetric(result),
                    failures: result.failures,
                    // Why a driver out-of-memory retry left this case not run; null for every other
                    // verdict. The summary and the `[NOTRUN]` detail read this, not the raw result.
                    notRunReason: result.notRunReason || null,
                    // The third answer's own two fields: the sentence a reader is shown in place of a
                    // verdict, and the window it was withheld for. Carried on the outcome because the
                    // roster under the summary is printed from the outcomes, not from the run's
                    // figures -- a roster that re-read the host there would state a load the case did
                    // not see (the run may be hours long, and the case's window is its own).
                    notComparable: result.notComparable || null,
                    load: result.load || null,
                    // The margin reading a green row carries when it crossed the line: printed in the
                    // roster under the summary, so the figure is in the run's output and not only in
                    // summary.json.
                    marginOverLine: result.marginOverLine || null,
                }
            } finally {
                try {
                    active.delete(entry)
                    if (flight !== null) leaveInFlight(flight)
                    if (probeHeld) probes.release(1)
                    // The test's own directory is not this run's evidence: it goes whether the
                    // test passed or failed. The run root stays on failure (main prints it).
                    const removeStarted = performance.now()
                    if (scratch) {
                        fs.rmSync(scratch, { recursive: true, force: true })
                    }
                    clock.removeAt = performance.now()
                    clock.removeMs = clock.removeAt - removeStarted
                    releaseSlot()
                } finally {
                    if (gpuLock) {
                        const held = gpuLock
                        gpuLock = null
                        await held.release()
                        shown.holdsGpuLock = false
                    }
                }
            }
        })()
            .catch((error) => {
                // A failure of the runner itself (a precondition helper, a verification script the
                // scheduler lost) must not lose the output of the tests around it: it becomes the
                // result of this test and the run continues to its summary.
                const casePath = entryCasePath(entry.test)
                const result = runnerErrorResult(casePath, error && error.message ? error.message : String(error))
                entry.outcome = { status: 'fail', result, metric: '', failures: result.failures }
            })
            .finally(() => {
                clock.settledAt = performance.now()
                // A skipped test is recorded where a later comparison looks for it (`lookupCompleted`),
                // with its status and reason, so a test that compares to it is skipped too. Its status
                // is `skip`, which no reader of `completed` takes for a pass.
                if (entry.outcome && entry.outcome.status === 'skip') {
                    const record = { status: 'skip', reason: entry.outcome.reason }
                    completed.set(`${entry.plan.id}/${entry.test.name}`, record)
                    completed.set(entry.test.name, record)
                }
                entry.timing = slotTiming(entry, clock, marks, logWindows)
                entry.settled = true
                drain()
            })
    }

    await Promise.all(entries.map((entry) => entry.promise))
    drain()
    // A timeout is the one verdict a loaded host can hand a case that did nothing wrong: the child
    // is killed at its bound, and a starved case and a slow one read the same in that kill. So every
    // case whose bound took it gets one more attempt -- at the end of the run, a few at a time
    // (`RERUN_JOBS`), with twice the bound (`runOneTest` doubles it from `logContext.rerun`).
    //
    // Every other failure -- an exit code, a diagnostic, a verification failure -- has answered its
    // question with its own output and is not re-run.
    //
    // After every other case, because a timeout that came from being starved must not be re-tested
    // beside the same crowd it was starved by. A case that runs alone in the layer runs alone here.
    //
    // The second attempt is judged by `runOneTest` -- the same assertions, the same normalizers, the
    // same CPU-budget and timeout-margin rules -- so the re-run decides exactly what the first
    // attempt would have decided given room. It is a run, not an excuse: a case that fails again
    // stays red, and one that dies by a signal on the second attempt is a failure too.
    clearInterval(capTimer)
    // A case comes in a wave after every reference of it that is run again, whether or not its own bound
    // took it too: each reads its reference's second attempt, never what the killed one had written.
    const rerunPending = entries.filter((entry) => entry.rerunPending === true)
    const waveOf = (entry) =>
        Math.max(0, ...entry.dependencies.filter((reference) => reference.rerunPending === true).map((reference) => waveOf(reference) + 1))
    const rerunWaves = []
    for (const entry of rerunPending) (rerunWaves[waveOf(entry)] ??= []).push(entry)
    // A plan header for a case whose plan's block is already above: the line is printed where the
    // second attempt ended, and a bare case name at the end of a multi-plan run would not say which
    // plan it belongs to. Printed only when the plan changes.
    const rerunHeader = (plan) => {
        if (plan === printedPlan) return
        printPlanHeader(plan)
        printedPlan = plan
    }
    const rerunOne = async (entry) => {
        const { plan, test } = entry
        // The re-runs are test time as well: the clock is read here because the timer is off by now.
        if (cap.tripped || capReached(cap.startedAt, performance.now(), cap.limitMs)) {
            // No new attempt after the cap: the case that timed out stays red on its first attempt.
            summary.fail += 1
            if (entry.outcome.result.timedOut) summary.timedOut += 1
            else if (entry.outcome.result.signal) summary.crashed += 1
            rerunHeader(plan)
            transcript.caseLine(printStatusLine('fail', test.name))
            return
        }
        const first = entry.outcome.result
        const load = hostLoadReading()
        // A second attempt at a GPU case is still one of our GPU cases on the machine: it waits for
        // the same lock as a first attempt. The lock is taken before the fresh scratch directory, and
        // released when this attempt's process and verification are gone.
        let rerunLock = null
        if (usesGpuCaseLock(test)) {
            rerunLock = await acquireGpuCaseLock({
                label: `${listedName(plan, test)} (re-run)`,
                onWait: reportGpuLockWait
            })
        }
        const scratch = createTestScratchDir(test)
        const scratchRelative = path.relative(REPO_ROOT, scratch).split(path.sep).join('/')
        const flight = enterInFlight(test)
        let result
        try {
            result = await runOneTest(
                test,
                sharedVars,
                {
                    options,
                    completed,
                    planId: plan.id,
                    // Not `slotTiming`'s: a second attempt is not a slot of the layer's schedule,
                    // and pretending it were would move the `[SLOT]` line's intervals by a number
                    // the layer never paid. Its duration is on its line and in its `meta.json`.
                    clock: null,
                    verifications,
                    releaseSlot: null,
                    rerun: { attempt: 2 },
                },
                scratch,
                scratchRelative,
                {}
            )
        } catch (error) {
            result = runnerErrorResult(
                entryCasePath(test),
                error && error.message ? error.message : String(error)
            )
        } finally {
            leaveInFlight(flight)
            if (rerunLock) await rerunLock.release()
        }
        recordGcReports(entry, result)
        // Both attempts on the case's record: the first attempt's bound and duration, the load the
        // second was taken under. `first_pass` is named as an attempt, so nothing here reads as a
        // field of the case that has two meanings.
        result.rerun = {
            attempt: 2,
            load,
            first_pass: {
                wall_ms: first.wallMs,
                timeout_ms: first.timeoutMs,
                timed_out: first.timedOut === true,
                signal: first.signal ?? null,
            },
        }
        const status = result.status
        const outcome = {
            status,
            result,
            metric: formatMetric(result),
            failures: result.failures,
            notRunReason: result.notRunReason || null
        }
        // The row of this case in `test_timings[]` is written when its first attempt settles; the
        // verdict that decides the case is the second one, so the row is brought up to it. A reader of
        // the summary (the promotion) then finds one final status per case and does not re-run it.
        if (entry.timing) {
            entry.timing.status = outcome.status
            entry.timing.timed_out = result.timedOut === true
            // The verdict's own signal, for the same reason the row carries one at all: a re-run
            // that ended on a signal names it, and the attempt it replaced keeps the one it had, so
            // "killed at the bound, killed by a signal, or passed the second time" is read off the
            // row rather than off the console of a run minutes gone.
            entry.timing.signal = result.signal ?? null
            // Everything that says why the case is what it is comes from the attempt that decided
            // it: a row whose reason and output sizes were the first attempt's and whose flags were
            // the second's read as "red: timeout, timed_out false", and a second attempt that ran to
            // the end and failed an assertion was filed as a timeout. The slot fields (when the case
            // held its slot, how long) stay the first attempt's: that is the schedule the layer paid.
            // The first attempt's own reason and failure are kept beside it under `rerun`.
            const firstReason = entry.timing.red_reason ?? null
            const firstFailure = entry.timing.first_failure ?? null
            entry.timing.red = isRedStatus(outcome.status)
            entry.timing.red_reason =
                entry.timing.red && typeof result.redReason === 'string' ? result.redReason : null
            entry.timing.first_failure =
                entry.timing.red && Array.isArray(outcome.failures) && outcome.failures.length > 0
                    ? outcome.failures[0]
                    : null
            entry.timing.stdout_bytes = result.stdoutBytes ?? null
            entry.timing.stderr_bytes = result.stderrBytes ?? null
            entry.timing.timeout_progress = result.timeoutProgress ?? null
            entry.timing.cpu_reason = result.cpuReason ?? null
            entry.timing.rerun = {
                first_timed_out: first.timedOut === true,
                first_signal: first.signal ?? null,
                first_red_reason: firstReason,
                first_failure: firstFailure,
                status: outcome.status,
            }
            // The summary is where a timeout is read back, so it says which process the runner ended
            // for it: a timeout reported without the pid is what made a process that kept growing look
            // like nobody had ended it. `none` where the pid was already gone before the tree was ended.
            // The first attempt is where a timeout usually starts: its pid is the one the run ended, and
            // the second attempt's pid is the answer only when the first one did not end in a timeout.
            const timed = first.timedOut === true ? first : result.timedOut === true ? result : null
            entry.timing.killed = timed ? timed.killedPid || null : null
            if (timed) {
                // The line a reader has while the run is going, so it carries the same two figures
                // the row will: how much CPU the case used against the wall it ran, which is how a
                // bound that took a case mid-work is told from a case that hung and did nothing.
                // Only printed where this host read a CPU figure; on a host that reports none the
                // line says that instead of a zero it did not measure.
                const cpu = timed.cpuMs
                const share =
                    typeof cpu === 'number' && timed.wallMs > 0
                        ? ` cpu ${Math.round(cpu)} ms of ${Math.round(timed.wallMs)} ms (${Math.round((100 * cpu) / timed.wallMs)}%)`
                        : ` cpu ${cpu ? Math.round(cpu) + ' ms' : 'not read'}`
                console.error(
                    `${COLORS.red}[TIMEOUT]${COLORS.reset} ${entry.timing.plan_path || '?'} ${entry.test.name} ` +
                        `killed: ${timed.killedPid || 'none'} after ${Math.round(timed.wallMs)} ms${share}`,
                )
            }

        }
        // One case, one verdict, one line: the summary counts the case once (`total` does not move
        // with an attempt), `rerun` counts the attempt, and the verdict it reached counts once.
        summary.rerun += 1
        if (first.timedOut === true) summary.rerunTimedOut += 1
        if (status === 'pass') {
            summary.pass += 1
            summary.rerunPassed += 1
        } else if (status !== 'fail') {
            // Neither green nor red: the reference it is compared with could not be read, or the
            // host's load decided the second kill as well. Counted under its own word.
            summary[status] += 1
            if (status === 'notcomparable') {
                summary.notComparableRows.push({
                    name: listedName(plan, test),
                    sentence: result.notComparable,
                    load1: result.load ? result.load.load1 : null,
                    nproc: result.load ? result.load.nproc : null,
                    availableCores: result.load ? result.load.availableCores : null,
                })
            }
        } else {
            summary.fail += 1
            if (result.timedOut) summary.timedOut += 1
            else if (result.signal) summary.crashed += 1
        }
        rerunHeader(plan)
        transcript.caseLine(printStatusLine(status, test.name, rerunNote(status, result, load, first)))
        if (options.listKnownRows) {
            const firstFailure = Array.isArray(outcome.failures) && outcome.failures.length > 0
                ? outcome.failures[0]
                : null
            options.listKnownRows.push({
                name: listedName(plan, test),
                verdict: outcome.status,
                reading: normalizeReading(firstFailure),
                reading_version: READING_NORMAL_VERSION,
            })
        }
        if (outcome.status !== 'pass') {
            const pointer = fullOutputLine(logPathOf(plan, test, outcome.status, logDir, RERUN_SECOND_DIR))
            printDetailLines([pointer])
            printDetailLines(outcome.failures)
            printMatchDiagnostics(result.matchDiagnostics)
            printFailedOutput(result, pointer)
        }
        writeLogFiles(plan, test, result, outcome.status, logDir, RERUN_SECOND_DIR, options.keepOutput)
        // What a later case reads: a `passes` condition that waits on this case's verdict sees the
        // attempt that decided it, not the one that timed out.
        completed.set(`${plan.id}/${test.name}`, result)
        completed.set(test.name, result)
        fs.rmSync(scratch, { recursive: true, force: true })
    }
    for (const wave of rerunWaves) {
        const beside = wave.filter((entry) => !isSerial(entry.plan, entry.test))
        const take = async () => {
            while (beside.length > 0) await rerunOne(beside.shift())
        }
        await Promise.all(Array.from({ length: Math.min(RERUN_JOBS, options.jobs) }, take))
        for (const entry of wave.filter((one) => isSerial(one.plan, one.test))) await rerunOne(entry)
    }
    // The back end copies the limit left out: cases this reading did not run, so each gets its own
    // `[SKIP]` line here with the reason in the line's own words, and is counted in `skip`. It has to
    // be a case line in this record rather than a note beside the summary: `judgeTranscript` compares
    // the file's case lines with the summary's total, so a count the record does not carry makes the
    // run unreadable (exit 2) -- which is what folding these into `skip` without a line here did.
    for (const one of backEndsNotSelected.values()) {
        transcript.caseLine(printStatusLine('skip', one.name, `back end not selected (${one.__backend})`))
        summary.skip += 1
    }
    // The other reading, and not a skip: these cases ran. One line each, so the number in the
    // summary can be followed to the case that produced it.
    for (const one of backEndsRanAsWritten.values()) {
        console.log(`    ${COLORS.cyan}[INFO]${COLORS.reset} ${one.name} ran as written, outside the back ends asked for (${one.__backend})`)
    }
    settlePassesConditions(entries, completed, summary)
    const stalls = stopLoopMonitor()
    const timings = []
    for (const entry of entries) {
        if (!entry.timing) continue
        entry.timing.log_write_ms = roundMs(entry.logWriteMs || 0)
        timings.push(entry.timing)
    }
    return { summary, wallMs: performance.now() - startedAt, timings, stalls, logWindows, startedAt, transcript, gcReports }
}

async function main() {
    let options
    try {
        options = parseArgs(process.argv.slice(2))
    } catch (error) {
        if (!error || !error.argvRefusal) throw error
        // One line for the cause, then this tree's own argv and commit: those two are what a caller
        // comparing versions needs, and they are printed here because the run never starts -- there
        // is no summary, no provenance line and no log directory to look in.
        console.error(`${COLORS.red}[ERROR]${COLORS.reset} ${error.message}`)
        console.error(`[ARGV] this runner knows: ${KNOWN_ARGV.join('  ')}`)
        const sha = gitOutput(['rev-parse', 'HEAD']) || 'unknown'
        const when = gitOutput(['log', '-1', '--format=%cI']) || 'unknown'
        console.error(`[ARGV] this tree is ${sha} (committed ${when}); a word this list lacks is newer than it`)
        process.exit(1)
    }
    if (options.gcMode) {
        // A GC reading runs the selected cases and reads their output. A question that answers
        // without running them, or a mode that writes the tree instead of running it, has nothing
        // for this setting to change; it is refused rather than accepted and ignored.
        const refusal = gcModeRefusal({
            compileOnly: options.compileOnly,
            updateGolden: options.updateGolden,
            listKnown: options.listKnown,
            listCases: options.listCases,
            printTimeSensitive: options.printTimeSensitive,
            selectionCases: options.selectionCases !== null,
            selectionEmpty: options.selectionEmpty,
            changedNarrowing: Boolean(process.env.CAMEL_READING_BASE),
        })
        if (refusal) {
            console.error(`${COLORS.red}[拒绝]${COLORS.reset} ${refusal}`)
            process.exitCode = 2
            return 2
        }
    }
    // No `--backends` means the default back end -- `default_backend` of test/vars.toml, the one `std::run`
      // takes when no pass is written -- and not a word written here: the reading says which back ends it
      // read because the tree's own configuration named them, not because a runner remembered `fvm`.
      if (options.backends === undefined) {
          try {
              options.backends = [defaultBackend()]
          } catch (error) {
              console.error(`${COLORS.red}[ERROR]${COLORS.reset} ${error.message}`)
              process.exit(1)
          }
      }
      limitBackends(options.backends)
    const laneStart = laneStartState()
    if (options.printTimeSensitive) {
        // A question about plan files, not a run: nothing executes and no lock is taken, which is
        // what lets the gate ask it before it decides to take the host.
        const status = printTimeSensitive(options)
        process.exitCode = status
        return status
    }
    if (options.listCases) {
        // A question about the plan tree, not a run: nothing executes, so no install is consulted.
        const status = listSelectedCases(options)
        process.exitCode = status
        return status
    }
    // An empty selection starts no plan, so no binary is consulted: refusing here for a missing
    // install would turn "nothing to run" into a red about a build, which is a different question.
    // The full tier needs the owner's approval before anything is built or loaded; the stress plans
    // are known only once the selection is loaded, and are judged again below.
    const tierRefusal = approvalRefusal(options)
    if (tierRefusal) {
        console.error(`${COLORS.red}[拒绝]${COLORS.reset} ${tierRefusal}`)
        process.exitCode = 2
        return 2
    }
    if (!options.selectionEmpty) preflightBuild(options)
    if (options.gcMode === 'counts' && !options.selectionEmpty) {
        // Allocation sites are recorded only in the Debug build. The answer is the binary's own,
        // not the `--build` label: a Release install named through --camel is refused here before
        // any case starts, because a counts reading without sites would look clean while covering
        // nothing.
        const refusal = gcModeBuildRefusal(options.gcMode, buildWordOf(options))
        if (refusal) {
            console.error(`${COLORS.red}[拒绝]${COLORS.reset} ${refusal}`)
            process.exitCode = 2
            return 2
        }
    }
    // Writing golden files from several tests at once would make the content depend on which
    // test finished last; update-golden is a deliberate, serial maintenance run.
    if (options.updateGolden && options.jobs !== 1) {
        console.log(`${COLORS.cyan}[INFO]${COLORS.reset} --update-golden writes golden files: running serially (--jobs 1)`)
        options.jobs = 1
    }
    const sharedVars = loadVars(options)
    // A recorded case selection (`--changed` hands one over) runs exactly those cases. It is a
    // narrowing of the same load, not a second one: the plans are still the selection's targets, and
    // `keep` decides which of their entries the change touched.
    const selection = options.selectionCases === null ? null : readCaseSelection(options.selectionCases)
    const { keep, unmatched, named, seen } = caseKeeper(options, selection)
    const selected = loadPlans(
        options.targets,
        options.tier,
        options.compileOnly === true,
        options.selectionEmpty === true,
        keep,
        options.relevanceOrder === true
    )
    const plans = selected.plans
    // The reading's first line, printed before every refusal below it: a run that starts nothing
    // still selected something, and "0 entries, and here is the name the layer left out" is the
    // answer a reader needs before the refusal it explains. The `[tier]` accounting further down
    // says how many cases the layer kept, after this line has said what was asked for.
    console.log(`${COLORS.cyan}[reading]${COLORS.reset} ${selectionLine(options, selected)}`)
    const stressRefusal = approvalRefusal(options, plans)
    if (stressRefusal) {
        console.error(`${COLORS.red}[拒绝]${COLORS.reset} ${stressRefusal}`)
        process.exitCode = 2
        return 2
    }
    // A target that reached no plan file refuses the run before anything starts: nothing would run,
    // so no [SUMMARY] could say anything true about it. It gets a sentence of its own -- the layer
    // sentence further down answers "these plans belong to another tier", a different question and
    // the wrong answer for a path that holds no plan -- and it names the plan file beside the
    // directory when there is one, because that is the mistake this refusal exists for:
    // `test/plans/repo/docs_links` is the fixture directory beside `docs_links.plan.toml`. It is
    // asked before the `--entry` question: a pattern that names no entry *of a target that names no
    // plan* is the plan's name being wrong, and answering with the pattern would send the caller to
    // fix the half that was right.
    // Written to stdout on purpose: the helper that runs this on the host loses the run's stderr,
    // so a refusal written there would be a red with no reason (the old
    // `[FAIL] this run selected no test at all` line never reached the operator from a host run).
    if (selected.reachedNothing.length > 0) {
        for (const line of targetRefusalLines(selected.reachedNothing)) {
            console.log(`${COLORS.red}[PLAN ERROR]${COLORS.reset} ${line}`)
        }
        console.log(
            `${COLORS.red}[PLAN ERROR]${COLORS.reset} ${selected.reachedNothing.length} target(s) named no plan, ` +
                'so nothing was started: a selection error, not a run of zero tests.',
        )
        process.exitCode = 2
        return 2
    }
    // An entry pattern that names nothing is a selection error: running the rest, or an update that
    // records nothing, would read as a success. The line carries the nearest entries, because the
    // caller's mistake is a name, and the answer they need is the name they meant.
    const unmatchedPatterns = unmatched()
    if (unmatchedPatterns.length > 0) {
        console.log(
            `${COLORS.red}[PLAN ERROR]${COLORS.reset} ${entryRefusalLine(unmatchedPatterns, seen())}. ` +
                `${backEndLeftOutLine(unmatchedPatterns)}Nothing was started.`,
        )
        process.exitCode = 2
        return 2
    }
    // The other zero: every name in the selection exists, and the layer this run reads holds none of
    // them. `--tier` filters before the names are matched, so a correctly spelled slow entry named on
    // a fast run is nowhere in the selection -- and a run that said only "no [SUMMARY]" would send
    // the caller to look for a plan stage that never had anything to start. The refusal names the
    // entry, its own layer and the flag that reads it, and starts nothing.
    const namedButFiltered = selected.namedButFiltered || []
    if (selected.startedEntries === 0 && namedButFiltered.length > 0) {
        const sentence = layerLeftOutLine(named(), namedButFiltered, selected.tier) || entryRefusalLine(unmatchedPatterns, seen())
        const tiers = [...new Set(namedButFiltered.map((entry) => entry.tier))].sort()
        console.log(
            `${COLORS.red}[PLAN ERROR]${COLORS.reset} ${sentence}. This run reads the '${selected.tier}' ` +
                `layer and selected 0 entries, so nothing was started: --tier ${tiers.join('/')} ` +
                `(or --tier all) reads them.`,
        )
        process.exitCode = 2
        return 2
    }
    if (selection !== null) refuseRecordThatNarrowsLayer(options, selection, selected)
    // A name the recorded selection carries that this run would not start is a stale or wrong
    // record, and running the rest of it would be a run that silently proves less than the record
    // says. It is refused with the base the record names, never dropped.
    if (selection !== null) {
        const missing = missingCaseNames(plans, selection.names)
        if (missing.length > 0) {
            const shown = missing.slice(0, 5).join(', ')
            const rest = missing.length > 5 ? ` and ${missing.length - 5} more` : ''
            console.error(
                `${COLORS.red}[PLAN ERROR]${COLORS.reset} --selection-cases names ${missing.length} case(s) ` +
                    `this run would not start: ${shown}${rest}. The record is stale or was taken against ` +
                    'another tree, so nothing is started.'
            )
            process.exitCode = 2
            return 2
        }
    }
    // A plan that names an option value the CLI does not take is a plan error, and the run refuses
    // instead of starting it: the CLI would exit 1 while parsing, and that exit code is not a
    // reading about the program under test. `plan:line` and the legal values are in the message so
    // the fix is at the file, not in a GC investigation.
    if (selected.argProblems.length > 0) {
        for (const problem of selected.argProblems) {
            const where = problem.line ? `${relPath(problem.planPath)}:${problem.line}` : relPath(problem.planPath)
            console.error(
                `${COLORS.red}[PLAN ERROR]${COLORS.reset} ${where}: test '${problem.testName}': ` +
                    `${problem.word} -- ${problem.reason}; the plan cannot say that`,
            )
        }
        console.error(
            `${COLORS.red}[PLAN ERROR]${COLORS.reset} ${selected.argProblems.length} problem(s) in ` +
                'the plans this run selected make their verdict meaningless, so nothing was started: this ' +
                'is a plan error, not a failing test. Option values are listed in ' +
                'test/tools/cli-arg-domains.mjs (checked against src/tools/camel-cli/config.cpp); the stdout ' +
                'assertions are described in docs/test-plans.md.',
        )
        process.exitCode = 2
        return 2
    }
    // A plan this run reaches and starts nothing in is not a silent zero. The ones whose own tier
    // is another layer are counted and named on one line -- the milestone layer under a fast run is
    // the usual case -- and the ones whose own tier is this layer are failures: the run would print
    // a [SUMMARY] that says nothing about them.
    if (selected.unproven.length > 0) {
        for (const problem of selected.unproven) console.error(`${COLORS.red}[FAIL]${COLORS.reset} ${problem}`)
        console.error(
            `${COLORS.red}[FAIL]${COLORS.reset} ${selected.unproven.length} plan file(s) started no test ` +
                'in this run and their own tier is the layer it covers; the run proves nothing about them',
        )
        process.exitCode = 1
        return 1
    }
    // `--list-known` adds a list from here on: one line per test, `{name, verdict, reading}`, after
    // the run's own output. The narration is kept, and that is a change of contract with a reason:
    // the list used to replace the narration because its only reader was a person filtering a whole
    // transcript, and a status line among the rows would have been one more thing to filter. The
    // job that reads it now (`internal/tools/camel-remote.ps1 -ListKnown`) brackets the rows between two markers on the way back, so
    // nothing has to be filtered and the run that records rows is still a run whose console a
    // person can watch. Nothing else changes: the same tests in the same order, the same log files
    // and summary.json, the same exit code.
    if (options.listKnown) options.listKnownRows = []
    // What the layer declares against what this run starts. The two numbers differ for a reason
    // that is not a defect -- `backends` expands one entry into several tests, `compare_to` pulls a
    // companion in -- and for a whole night the layer's size was quoted as one of them while a run
    // of it was the other (`3330 declared / 3404 started`). Printing both is the cure; the check is
    // the direction that is a defect: an entry declared for this layer that neither ran nor was
    // skipped appears in no summary, so a plan would prove less than its file says while looking
    // green. The started count is counted, never computed: `backends.length` times the entries reads
    // 7339 for a layer that starts 3404.
    // The reading's first line was printed where the selection was made, before the refusals; this is
    // the layer's accounting of what it kept.
    {
        const rows = selected.tierAccounting || []
        console.log(`${COLORS.cyan}[tier]${COLORS.reset} ${tierAccountingLine(selected.tier, rows)}`)
        const dropped = tierAccountingProblems(rows)
        if (dropped.length > 0) {
            for (const problem of dropped) console.error(`${COLORS.red}[FAIL]${COLORS.reset} ${problem}`)
            console.error(
                `${COLORS.red}[FAIL]${COLORS.reset} ${dropped.length} plan file(s) declare more tests of ` +
                    `the '${selected.tier}' layer than this run started; a declared entry that neither runs ` +
                    'nor is skipped is a defect in the selection, not a plan that proves nothing',
            )
            process.exitCode = 1
            return 1
        }
    }
    // The caller may name the run directory (CAMEL_TEST_RUN_NAME), so that it can read that one
    // directory back whatever other runner invocations appear in the same results tree. Without a
    // name the directory is the clock and the pid, which keeps two runs started in the same second
    // (the self-test does this) out of one directory, whose logs and summary.json would otherwise
    // overwrite each other.
    const givenRunName = process.env.CAMEL_TEST_RUN_NAME
    // The name is this run's alone. A case that starts a runner of its own (the runner's self-tests
    // do) would otherwise inherit it, and that nested run would be refused for naming this one.
    delete process.env.CAMEL_TEST_RUN_NAME
    if (givenRunName !== undefined && givenRunName !== '') {
        if (!RUN_NAME_PATTERN.test(givenRunName)) {
            console.error(
                `${COLORS.red}[FAIL]${COLORS.reset} CAMEL_TEST_RUN_NAME must be a plain name ` +
                    `(letters, digits, '.', '_' and '-', starting with a letter or digit), got '${givenRunName}'`,
            )
            process.exitCode = 2
            return 2
        }
        if (fs.existsSync(path.join(LOG_ROOT, givenRunName))) {
            console.error(
                `${COLORS.red}[FAIL]${COLORS.reset} CAMEL_TEST_RUN_NAME '${givenRunName}' already names a run ` +
                    'directory; a run does not replace the record of another run',
            )
            process.exitCode = 2
            return 2
        }
    }
    const logDir = path.join(LOG_ROOT, givenRunName || `${timestamp()}_${process.pid}`)
    // Retention before the record. The tree this run is about to add a directory to is the one that
    // grew without bound (test/tools/runner-output.mjs has the policy and the evidence): it keeps
    // the newest RUN_DIRS_KEPT run directories, never one a live run owns, and never one this
    // runner did not write. The current run's directory is named here, before it exists, so the
    // policy protects it by identity as well.
    const retention = pruneRunnerOutput({
        resultsRoot: RESULTS_ROOT,
        keep: resultsKeep(),
        currentRunDir: logDir,
        currentScratchRoot: TEST_SCRATCH_RUN,
    })
    ensureDir(LOG_ROOT)
    // A directory left by an earlier process whose pid this run reused is not this run's log, the
    // same rule the scratch root follows below: its files must not be read as this run's.
    fs.rmSync(logDir, { recursive: true, force: true })
    ensureDir(logDir)
    // An approval id counts only for a run that needed one; on any other run it is unused.
    if (options.approvedBy && approvalNeeds(options, plans).length === 0) {
        console.log(`${COLORS.cyan}[INFO]${COLORS.reset} approval id ${options.approvedBy} not used: this run needs no approval`)
        options.approvedBy = null
    }
    writeRunManifest(logDir, options, plans)
    const testCount = plans.reduce((count, plan) => count + plan.tests.length, 0)
    let gcRun = null
    if (options.gcMode) {
        gcRun = prepareGcMode(plans, options, sharedVars)
        console.log(
            gcModeSummaryLine({
                mode: options.gcMode,
                selected: gcRun.selected,
                injected: gcRun.injected,
                excluded: gcRun.excluded,
                byReason: gcRun.byReason,
                buildWord: options.selectionEmpty ? null : buildWordOf(options),
            })
        )
    }

    console.log(`${COLORS.cyan}[INFO]${COLORS.reset} camel executable (${options.build}): ${camelBinary(options)}`)
    console.log(`${COLORS.cyan}[INFO]${COLORS.reset} discovered plans: ${plans.length}`)
    console.log(
        `${COLORS.cyan}[INFO]${COLORS.reset} tier: ${options.tier}, tests: ${testCount}, jobs: ${options.jobs}`
    )
    if (options.approvedBy) {
        const needs = approvalNeeds(options, plans)
        // The line the wrapper reads to raise the alert: a run that needed approval is never silent.
        console.log(`${COLORS.yellow}[APPROVED]${COLORS.reset} approved: ${options.approvedBy} (${needs.join('、')})`)
    }
    if (testCount === 0 && options.targets.length > 0) {
        // A run that starts nothing is not a pass: every claim it could make is about tests it did
        // not run. (No target at all is not that zero: `loadPlans` reads it as the whole plan tree.
        // That widening is why the `--changed` caller never lets a measured empty selection arrive
        // here -- `test/runner.mjs#announceEmptySelection` prints `changed: 0 target(s)` and starts
        // no plan, so the zero is a reading and not a run of the layer.) A target that reached no
        // plan file at all was already refused above: this is the other zero -- the plan files were
        // read and none of their entries belongs to this layer -- so the number is the count before
        // the filter (`plans` is the post-filter list and reads 0 here) and the flag that lifts it
        // is named. Both are counted, never inferred from each other.
        console.error(
            `${COLORS.red}[FAIL]${COLORS.reset} this run selected no test at all: ` +
                `${selected.reachedButFiltered} plan file(s) were read and none of their entries is in the ` +
                `'${options.tier}' layer${declaredTiersLine(selected)} (--tier all runs every layer)`,
        )
        process.exitCode = 1
        return 1
    }
    if (selected.emptyByLayer.length > 0) {
        // Named, so that a zero is a reading and not an absence: these plan files were reached and
        // started nothing because their own tier says they belong to another layer.
        console.log(
            `${COLORS.cyan}[INFO]${COLORS.reset} plans of another layer, started nothing here: ` +
                `${selected.emptyByLayer.length} (their own tier selects them: --tier slow, --tier milestone)`
        )
    }
    if (!CAN_READ_CHILD_CPU) {
        // Said once, and only where it changes what the run means: on this host no test's timeout
        // margin is judged, because the program that makes the reading says it cannot and the wall
        // clock is not a reading of the test's work. Its own words are quoted rather than a sentence
        // about a mechanism the runner did not ask. The timeout itself is still the child's own
        // bound.
        console.log(
            `${COLORS.yellow}[WARN]${COLORS.reset} ${CHILD_CPU_ABSENT_REASON}: a test's timeout margin is ` +
                `${NO_CPU_TIME_SKIP} on this host (the shared host judges it on CPU time); a test that ` +
                `runs past its timeout still fails, and this rule only asks whether a passing test left room`
        )
    }
    console.log(`${COLORS.cyan}[RETAIN]${COLORS.reset} ${formatRetention(retention)}`)
    // The "named plan file read at this layer" sentence is part of the `[reading]` line printed where
    // the selection was made: it is said for every run that names a plan file, including the ones that
    // refuse, and once.
    if (options.selectionEmpty) {
        // The zero below is the answer, not a layer that failed to fill: the selection was measured
        // empty before this process started. It says which zero it is, because the summary of a run
        // that starts nothing is the same three numbers as the summary of a green one.
        console.log(
            `${COLORS.cyan}[INFO]${COLORS.reset} --selection-empty: ${plans.length} plan file(s) selected, ` +
                '0 started. The plan tree was not widened to fill the selection; name a plan or --all ' +
                'to run a layer'
        )
    } else if (testCount === 0 && options.tier !== 'all') {
        console.log(
            `${COLORS.cyan}[INFO]${COLORS.reset} this selection has no ${options.tier} tests: --tier all runs both layers`
        )
    }

    // The run owns tmp/test/run-<pid>: a root left by an earlier process with this pid (the pid
    // was reused) must not be read as this run's files.
    fs.rmSync(TEST_SCRATCH_RUN, { recursive: true, force: true })
    // What the tree was before the first test, and a watcher that records when a path appears
    // beside the tests that were running at that moment. Both are read here and judged after the
    // last test: the question is what *this run* left, so the reading has to bracket it
    // (test/tools/tree-guard.mjs). **One phenomenon, one verdict**: a nested run's window lies
    // inside this one's, so a nested run reads no tree and starts no watcher -- a file a sibling
    // test wrote inside that window and removed again is an annotation here and was a leak there.
    // Everything this run starts is inside its window, so every child inherits `nested` and any
    // runner among them defers; marking the environment once is what keeps a fourth spawn site from
    // quietly becoming a second judge.
    const treeNested = TREE_ROLE === 'nested'
    markChildrenNested(process.env)
    // The pre-test window is two readings that do not depend on one another: the tree's `git status`
    // and the watcher over it. Both are taken before the first test -- the walk is the coverage and
    // cannot be skipped or deferred (test/tools/tree-guard.mjs#readTreeStateAsync records what was
    // measured and rejected) -- but they are started together, so the run pays the longer of the two
    // instead of their sum. `treeSeenAt` is the window's start for the same reason: the timestamps
    // the attribution prints are measured from before both readings, not from between them.
    const treeSeenAt = performance.now()
    const treeBeforeReading = treeNested ? null : readTreeStateAsync(REPO_ROOT)
    const treeSeen = new Map()
    let treeWatch = null
    if (!treeNested) {
        treeWatch = startTreeWatch(REPO_ROOT, {
            onPath: (relative) => {
                // The first moment it appeared: a file written in one burst would otherwise move its own
                // timestamp on every event, and the answer is which tests were running when it was made.
                if (treeSeen.has(relative)) return
                treeSeen.set(relative, { at: performance.now() - treeSeenAt, running: [...inFlight.values()] })
            }
        })
    }
    const treeBefore = treeNested ? null : await treeBeforeReading
    // The other tree a run must leave as it found it is the install's standard-library caches:
    // pre-generated containers beside the installed sources, read by every case and written by any
    // `camel` started without a cache root (test/tools/install-cache-guard.mjs). Read before the
    // first test -- ahead of the library pre-compile below, so a write from the runner's own
    // pre-flight is the run's too -- and judged after the last one, in the same window as the tree.
    const cacheBefore = treeNested ? null : readInstallCache(camelInstall(options))
    // The libraries of the install this run measures, compiled once before the first case starts
    // (`preflightLibraries`). A library that does not compile is a red of the run, said here with its
    // first diagnostic and carried into the summary below; the cases it reaches then say `未跑` under
    // their own lines instead of failing one by one, so one broken library reads as one red. A nested
    // scratch run started by a case (`CAMEL_TEST_SKIP_LIBRARY_PREFLIGHT=1`) has already had the same
    // install preflighted by the run around it, and imports nothing that the probes would catch.
    const skipLibraryPreflight = process.env.CAMEL_TEST_SKIP_LIBRARY_PREFLIGHT === '1'
    const libraryPreflight =
        options.selectionEmpty || skipLibraryPreflight ? { reds: [], files: 0, ms: 0 } : preflightLibraries(options)
    // The runner's self-test has no broken library to read, so it names the libraries the preflight
    // reads as red. A named library files failures under `not run`, so the names are taken only when
    // every target is one of the self-test's own plans: on any other run they would hide a failure.
    const selftestRoot = path.join(REPO_ROOT, 'test', 'tools', 'selftest') + path.sep
    const onlySelftestPlans =
        options.targets.length > 0 && options.targets.every((target) => path.resolve(target).startsWith(selftestRoot))
    const selftestReds = onlySelftestPlans ? process.env.CAMEL_RUNNER_LIBRARY_REDS_FOR_SELFTEST || '' : ''
    for (const library of selftestReds.split(',').filter(Boolean)) {
        libraryPreflight.reds.push({
            library,
            file: path.join(camelInstall(options), 'stdlib', `${library}.cml`),
            diagnostic: 'named by the runner self-test',
        })
    }
    // The verdicts the run will write need the reds before the run starts: a case whose diagnostics
    // name a library the pre-compile already refused is `未跑`, and that decision is made as the case's
    // line is printed (`libraryNamedByDiagnostics`), not after every line is out.
    options.libraryReds = libraryPreflight.reds
    for (const red of libraryPreflight.reds) {
        console.log(
            `${COLORS.red}[LIBRARY]${COLORS.reset} ${red.library} does not compile: ${red.diagnostic}` +
                ` (${relPath(red.file)})`,
        )
    }
    const outcome = await executePlans(plans, options, sharedVars, logDir)
    // Read as soon as the last test is in, before the summaries below can take time: what the
    // install's caches held when the run finished. A nested run defers without reading, for the
    // reason the tree guard states -- one phenomenon, one owning verdict.
    const cacheVerdict = treeNested
        ? judgeInstallCache({ role: TREE_ROLE })
        : judgeInstallCache({
              before: cacheBefore,
              after: readInstallCache(camelInstall(options)),
              role: TREE_ROLE
          })
    if (libraryPreflight.reds.length > 0) {
        outcome.summary.libraryReds = libraryPreflight.reds
        // The compile is part of what this run cost, and it is not a case's time: the figures travel
        // in the record, not on the `[SUMMARY]` line (which counts verdicts).
        outcome.summary.libraryPreflight = {
            files: libraryPreflight.files,
            ms: Math.round(libraryPreflight.ms),
        }
    }
    // Both readings before `stop()`: it closes the watchers and forgets how many there were, and
    // the number is what says the walk found the tree instead of watching nothing.
    const treeWatched = treeWatch ? treeWatch.watched() : 0
    const treeWatchFailure = treeWatch ? treeWatch.failure() : null
    if (treeWatch) treeWatch.stop()
    let treeVerdict
    if (treeNested) {
        treeVerdict = judgeTree({ role: TREE_ROLE })
    } else {
        treeVerdict = judgeTree({
            before: treeBefore,
            after: readTreeState(REPO_ROOT),
            firstSeen: treeSeen,
            updateGolden: options.updateGolden,
            failure: treeWatchFailure,
            watched: treeWatched,
            role: TREE_ROLE
        })
    }
    const testRootKept = outcome.summary.fail > 0
    if (testRootKept) {
        // The per-test directories are gone, but what a program wrote outside them (and the
        // root itself) is evidence: say where it is instead of removing it.
        console.log(`${COLORS.cyan}[INFO]${COLORS.reset} test scratch kept: ${TEST_SCRATCH_RUN}`)
    } else {
        fs.rmSync(TEST_SCRATCH_RUN, { recursive: true, force: true })
    }

    // The back end copies this run was told to leave out. They are already cases in this run: each got a
      // `[SKIP]` line in the transcript and is counted in `skip` where it was printed, so nothing here
      // adds to a count. What is kept is the number by back end, for the summary line and the record.
      // The entries that ran as written because the asked-for set named none of their back ends
      // (`expandBackends`). Kept with their names for the summary line and the record, and never
      // added to `skip` -- they ran.
      const ranAsWritten = [...backEndsRanAsWritten.values()]
      if (ranAsWritten.length > 0) {
          outcome.summary.ranAsWrittenOutsideAsked = ranAsWritten.length
          outcome.summary.ranAsWrittenOutsideAskedNames = [...new Set(ranAsWritten.map((one) => one.__backend))].sort()
          outcome.summary.ranAsWrittenOutsideAskedRows = ranAsWritten.map((one) => ({ plan: one.__planId, test: one.name, backend: one.__backend }))
      }
      const notSelected = [...backEndsNotSelected.values()]
      if (notSelected.length > 0) {
          outcome.summary.notSelected = notSelected.length
          outcome.summary.notSelectedNames = [...new Set(notSelected.map((one) => one.__backend))].sort()
          outcome.summary.notSelectedRows = notSelected.map((one) => ({ plan: one.__planId, test: one.name, backend: one.__backend }))
      }
      // The back ends this run actually read, by name, and how many. The record keeps them as
      // `backends_read=` / `backends_covered=`: `--backends all` says nothing a reader can count, and a
      // run that expanded no case over back ends says nothing at all rather than an empty list.
      const readNames = [...backEndsRead].sort()
      if (readNames.length > 0) {
          outcome.summary.backendsRead = readNames
          outcome.summary.backendsCovered = readNames.length
      }

      const readingRecord = laneReadingRecord(options, outcome, laneStart)
    const split = gateSplit(outcome.wallMs)
    const cpuReadings = summarizeCpuReadings(outcome.timings)
    const slotTiming = summarizeSlotTimings(
        outcome.timings,
        outcome.wallMs,
        options.jobs,
        outcome.stalls,
        outcome.logWindows,
        outcome.startedAt
    )
    fs.writeFileSync(
        path.join(logDir, 'summary.json'),
        JSON.stringify(
            {
                generated_at: new Date().toISOString(),
                camel_exe: camelBinary(options),
                build: options.build,
                update_golden: options.updateGolden,
                tier: options.tier,
                jobs: options.jobs,
                approved_by: options.approvedBy,
                // Whether the test-time cap ended this run early, and how many cases it left unrun.
                capped: outcome.summary.capReached === true,
                capped_unrun: outcome.summary.capped || 0,
                wall_ms: outcome.wallMs,
                build_seconds: split.buildSeconds,
                test_seconds: split.testSeconds,
                total_seconds: split.totalSeconds,
                test_root: TEST_SCRATCH_RUN,
                test_root_kept: testRootKept,
                summary: outcome.summary,
                // Where the slots went, for every test: the slot held before a child existed and
                // after it was gone, plus the aggregates and the tests that own most of it.
                slot_timing: slotTiming,
                // Whether this host's CPU figures exist at all, and why not where they do not: the
                // same statement the `[WARN]` line makes, in the record, so that `cpu_ms: null` in a
                // `test_timings[]` row has a reason attached to the run it belongs to.
                cpu_readings: cpuReadings,
                test_timings: outcome.timings,
                // What the run left in the checkout, in the same record as everything else it
                // measured: the paths, the tests that were running when each appeared, and the two
                // readings the verdict is the difference of (test/tools/tree-guard.mjs).
                tree: treeVerdict,
                // What the run left in the install's standard-library caches: the files that
                // changed, with both readings, and the two snapshots the verdict is the difference
                // of (test/tools/install-cache-guard.mjs).
                install_cache: cacheVerdict,
                // The tree this run read, when it read one whole: a merge of that tree reads it again
                // only when this does not cover what the merge reads. The same fields are written
                // to `<git common dir>/camel-read/<sha>` by the runner at the end of the run.
                reading_record: readingRecord,
                // The host the readings above were taken on, at the moment this record was closed:
                // the 1-minute load average, the core count, and the width the invoice step handed
                // this run. `comparable` is `loadClassOf`'s own verdict on
                // those two figures, so a reader of this file and a reader of the `[SUMMARY]` line are
                // reading the same judgement, and a ratio taken in an incomparable window can be
                // refused by name instead of by inspection.
                load: loadClassOf(readLoadInputs()),
            },
            null,
            2
        )
    )
    // The record of what this run read, made where the plans ran: the same text
    // `scripts/read-record.mjs` makes from the copy `camel-remote` fetches back, because both call
    // one producer (`scripts/lib/read-record.mjs`). A reading the record cannot stand for -- a
    // narrowed run, a red the newest promotion does not list, a run outside the run directories
    // `camel-remote` names -- writes nothing here, and the run is not made red by it: the record is
    // a statement about the run, and the console already says what the run did.
    if (readingRecord) {
        const common = gitOutput(['rev-parse', '--git-common-dir'])
        const summaryFile = path.join(logDir, 'summary.json')
        if (common) {
            try {
                const built = buildReadRecord({ root: REPO_ROOT, summaryFile, tip: readingRecord.commit })
                if (built.ok) writeReadRecord(path.resolve(REPO_ROOT, common), built, summaryFile)
            } catch (error) {
                process.stderr.write(`[WARN] the record of this reading could not be written: ${error.message}\n`)
            }
        }
    }

    // A run that starts no test measures nothing, and the code says which kind of nothing: 2 is
    // "not measured" -- the same code a missing install and an unreadable selection get -- while 0
    // would read as a green run (a zero-row `[SUMMARY]` is the same three numbers a green one
    // prints) and 1 would blame a test that never ran. `--selection-empty` is the way a gate reaches
    // this on purpose: a change whose plans hold no case in this layer. Refusing to call that a pass
    // is the point -- a run that proves nothing is not a run that found nothing wrong.
    //
    // The count is the summary's own six fields, the same sum `printRunSummary` prints as `total`:
    // the summary has no `total` field, and reading one would have made this condition always false
    // -- the run would have exited 0 while these words said 2.
    // `notcomparable` is one of them: a case that started and whose verdict was withheld is not a
    // run that measured nothing, and exit 2 would say it was -- a run whose every case the host's
    // scheduling left unread then reports `not comparable: N` (the gate's own reading) and exit 0.
    // A run the test-time cap ended before any case completed started cases and measured what it
    // could: its unrun cases count as green, so it is never the exit-2 "nothing measured" (2 stays
    // for refusals and argument errors).
    const nothingStarted =
        outcome.summary.capReached !== true &&
        outcome.summary.pass + outcome.summary.fail + outcome.summary.skip + outcome.summary.xfail +
            outcome.summary.notcomparable === 0
    if (nothingStarted) {
        // Before the `[provenance]` line, which has to stay right before `[SUMMARY]`
        // (test/cases/repo/tools/provenance.mjs pins the pair): the sentence explains the numbers that
        // follow, so it goes on the near side of them.
        console.log(
            `${COLORS.cyan}[INFO]${COLORS.reset} nothing was started, so nothing was measured: ` +
                'exit 2, which is not a green run and not a red one'
        )
    }
    // The head of the reading, immediately above the two lines it belongs to: `[provenance]` says which
    // tree and commit, `[SUMMARY]` says what it found, and this one says which back ends it read and
    // why. It goes above `[provenance]` because that line sits immediately before `[SUMMARY]` by its own
    // rule (`test/cases/repo/tools/provenance.mjs` pins it).
    console.log(`backends: ${backendsHeaderLine(options)}`)
    printProvenance(options)
    printRunSummary(outcome.summary, outcome.transcript, mergeReadingKnownCounts(options, outcome))
    if (options.gcMode === 'counts' && gcRun) {
        // The attribution block goes beside the reading's numbers: a counts run whose reports were
        // never printed is a reading with no attribution, and the block says so rather than printing
        // zero directories. Count mode has no counts report and therefore no attribution block.
        for (const line of formatGcAttribution({
            mode: options.gcMode,
            selected: gcRun.selected,
            injected: gcRun.injected,
            buildSkipped: gcRun.buildSkipped,
            records: outcome.gcReports || [],
        })) {
            console.log(line)
        }
    }
    // The third form of the same header, printable only now: a plan that declares its own back ends
    // runs them as declared, whatever the default is, and those copies are in `backendsRead` while the
    // line above names only what the run was told. Printed only when the run was not told (an asked-for
    // list is what ran, by definition) and only when something outside it ran.
    if (!options.backendsAsked && !process.env.CAMEL_TEST_BACKENDS_WHY) {
        const asked = options.backends === null ? null : options.backends ?? []
        const declared = (outcome.summary.backendsRead ?? []).filter(
            (name) => asked === null || !asked.some((word) => name === word || name.split('_').includes(word)),
        )
        if (declared.length > 0) console.log(`backends: ${declared.join(',')} (declared by the plan)`)
    }
    // After the numbers, and not between them and the line that states what they belong to: a
    // `[provenance]` line sits immediately before `[SUMMARY]` by its own rule
    // (test/cases/repo/tools/provenance.mjs pins it), and this is the one line that says whether the
    // tree that line named is still the tree that ran.
    printTreeVerdict(treeVerdict)
    // The install's caches are not the checkout -- the tree guard cannot see them -- and a run
    // that wrote there changed what the next case of any run reads (test/tools/install-cache-guard.mjs).
    printCacheVerdict(cacheVerdict)
    if (options.selectionCases !== null) {
        for (const line of newRedLines(outcome.timings.filter((row) => row.red !== false))) console.log(line)
    }
    printKnownRoster(outcome.summary)
    printNotComparableRoster(outcome.summary)
    printMarginOverLineRoster(outcome.summary)
    printCapRoster(outcome.summary)
    if (marginSkippedTests > 0) {
        // The rule's own reading, so a run on a host without a CPU figure says what it did not judge
        // and how often, instead of leaving 105 bounds looking judged.
        console.log(
            `${COLORS.cyan}[INFO]${COLORS.reset} timeout margin ${NO_CPU_TIME_SKIP} on ` +
                `${marginSkippedTests} test(s): this host's wall clock is not a reading of a test's work`
        )
    }
    // One line for the flow, with the whole accounting behind it in summary.json: the ratio the
    // task is about, and the intervals that decide whether the ratio is the host's or the runner's.
    console.log(
        `${COLORS.cyan}[SLOT]${COLORS.reset} concurrency ${slotTiming.avg_concurrency}/${options.jobs}`
        + `, slots held ${slotTiming.avg_slots_held}/${options.jobs}`
        + `, children ${(slotTiming.child_ms_total / 1000).toFixed(1)} s`
        + `, no-child ${(slotTiming.no_child_ms_total / 1000).toFixed(1)} s`
        + ` (pre-spawn ${(slotTiming.pre_spawn_ms.total / 1000).toFixed(1)} s,`
        + ` post-exit ${(slotTiming.post_exit_ms.total / 1000).toFixed(1)} s)`
        + `, probes ${(slotTiming.probe_ms_total / 1000).toFixed(1)} s`
        + ` (in slot ${(slotTiming.probe_in_slot_ms_total / 1000).toFixed(1)} s)`
        + `, verifications ${(slotTiming.verify_ms_total / 1000).toFixed(1)} s`
        + ` (in slot ${(slotTiming.verify_in_slot_ms_total / 1000).toFixed(1)} s)`
        + `, log writes ${(slotTiming.log_write_ms_total / 1000).toFixed(1)} s`
        + ` (blocking ${(slotTiming.log_block_ms_total / 1000).toFixed(1)} s of slots)`
        + `, serial ${slotTiming.serial_tests} tests locking ${(slotTiming.serial_exclusive_ms_total / 1000).toFixed(1)} s`
        + `, empty capacity ${(slotTiming.empty_slot_ms_total / 1000).toFixed(1)} s`
        + `, after the last release ${((slotTiming.plan_wall_ms - slotTiming.last_release_ms) / 1000).toFixed(1)} s`
        + ` (${(slotTiming.post_release_per_slot_ms / 1000).toFixed(1)} s of it per slot)`
        + `, loop stalls ${(slotTiming.loop_lag.stall_ms_total / 1000).toFixed(1)} s`
    )
    // The same slot time, one phase to a figure and the cases it counts, for whoever asks where the time
    // before a child went: the part of the pre-spawn window spent on the scratch directory, the runner's own
    // preparation and the spawn; then the validation, the probes and the serial cases. A case takes no permit
    // of its own (the run's semaphore hands them out), so no phase of the line is a case's wait for one.
    {
        console.log(
            `${COLORS.cyan}[PHASES]${COLORS.reset} pre-spawn ${(slotTiming.pre_spawn_ms.total / 1000).toFixed(1)} s over ${slotTiming.slot_cases}`
            + ` (scratch ${(slotTiming.scratch_ms_total / 1000).toFixed(1)} s, prep ${(slotTiming.prep_ms_total / 1000).toFixed(1)} s, spawn ${(slotTiming.spawn_ms_total / 1000).toFixed(1)} s)`
            + `, token take 0 per case`
            + `, validation ${(slotTiming.validate_ms_total / 1000).toFixed(1)} s over ${slotTiming.validated_cases}`
            + `, probes ${(slotTiming.probe_ms_total / 1000).toFixed(1)} s over ${slotTiming.probed_cases}`
            + `, serial ${slotTiming.serial_tests} tests locking ${(slotTiming.serial_exclusive_ms_total / 1000).toFixed(1)} s`
        )
    }
    // The per-case CPU record, in one line: how many cases carry a figure of their own and what
    // the rest say. A run where the second number is everything is not a run whose costs are
    // unknown by accident -- it is a run on a host that cannot report them, and the line quotes
    // the sentence its cases carry rather than leaving the column empty.
    console.log(
        `${COLORS.cyan}[CPU]${COLORS.reset} ${slotTiming.cpu.read}/${slotTiming.tests} case(s) carry`
        + ` the CPU time they cost (${(slotTiming.cpu.cpu_ms_total / 1000).toFixed(1)} s)`
        + (slotTiming.cpu.absent > 0
            ? `, ${slotTiming.cpu.absent} say why not: ${slotTiming.cpu.absent_reading.join(' | ')}`
            : '')
    )
    console.log(
        `${COLORS.cyan}[INFO]${COLORS.reset} wall: ${(outcome.wallMs / 1000).toFixed(1)} s, jobs: ${options.jobs}, tier: ${options.tier}`
    )
    console.log(formatGateSplit(split))

    // Two ways to fail, and both are red: a test that failed, and a run that left a path behind in
    // the checkout it was measuring. The second is not cosmetic -- it is what makes the next
    // `[provenance]` line unable to name the tree the reading belongs to, and what the wrapper
    // carries to the host on the next run. A tree that could not be read at all counts as the
    // second: `could not ask` is not `there is nothing` (test/tools/tree-guard.mjs#judgeTree).
    // `nothingStarted` keeps the 2 it always had, and the transcript verdict below can only raise
    // this to 2: neither is 1, because neither is a measurement that came out wrong.
    //
    // A library that did not compile is a red of the run like a failed case: the cases it reached
    // measured nothing, and a run whose libraries are broken is not a reading of the tree whatever its
    // remaining cases say. `fail` does not count them (they are `not run`), so the red is asked for
    // here by name.
    const libraryRed = (outcome.summary.libraryReds || []).length > 0
    let exitCode = nothingStarted
        ? 2
        : outcome.summary.fail > 0 || libraryRed || treeVerdict.failed === true || cacheVerdict.failed === true
          ? 1
          : 0
    // A case that got no token is a reading that is missing, and a gate that reads exit 0 or 1 as
    // "the run finished" must not take it for either: the run is incomplete, exit 2, whatever else it
    // found (the cases that did run keep their own verdicts above).
    // A third answer, and not a variant of the two above: whether this run's record holds the
    // cases it counted. The count is the summary's own total and is not adjusted; the transcript is
    // the file the run wrote, read back from disk (test/tools/transcript.mjs). A run whose record
    // and count disagree did not measure a set of cases, so it is refused with exit 2 -- the code
    // this runner already gives a run that could not be read (`preflightBuild`, the `--changed`
    // refusal): 1 means "measured, and not right", and this is neither.
    const transcriptVerdict = judgeTranscript(outcome.transcript, summaryTotal(outcome.summary))
    if (!transcriptVerdict.ok) {
        console.log('')
        console.log(`${COLORS.red}[PLAN ERROR]${COLORS.reset} ${transcriptRefusal(transcriptVerdict)}`)
        console.log(
            `    ${relPath(transcriptVerdict.file)} is the record this run wrote: ${transcriptVerdict.lines} ` +
                `case line(s) read back from it, ${transcriptVerdict.total} counted by the summary above. ` +
                'The count was not changed to match the transcript, and the truncation was not switched ' +
                'off: a run whose record is short of its count is not a red reading, it is one that cannot ' +
                'be read at all (exit 2).'
        )
        exitCode = 2
    }
    // The whole of `--list-known`'s output, emitted last: one `{name, verdict, reading}` per test.
    // Last because the reader is a program that takes the lines after this point, and every line
    // before it is the run a person reads -- the summary, the tree verdict, the roster, the
    // timings are all already printed, through their own functions, exactly as they are in a run
    // without the flag.
    if (options.listKnown) {
        for (const row of options.listKnownRows) console.log(JSON.stringify(row))
    }
    // This block is the reason the flush exists: it is the one output printed as one burst at the
    // very end, and on a host run the exit used to end the process with part of it still queued.
    await flushOutput()
    process.exit(exitCode)
}

// Only a command that names this file as its entry point starts a run: the plan inventory imports
// `loadPlanTests` and `expandSweeps` from here, and importing a module must not run the tests.
if (process.argv[1] && path.resolve(process.argv[1]) === __filename) {
    main().catch((error) => {
        if (error && error.planRefusal === true) {
            // A recorded selection this run cannot read: one line and exit 2, no stack. The stack a
            // throw prints says which line of this file refused, which is not the question a reader
            // of a gate log has; and exit 1 would say a test failed when nothing was started.
            console.error(`${COLORS.red}[PLAN ERROR]${COLORS.reset} ${error.message}`)
            console.error(
                `${COLORS.cyan}[INFO]${COLORS.reset} nothing was started, so nothing was measured: exit 2`
            )
            process.exit(2)
        }
        console.error(error && error.stack ? error.stack : String(error))
        if (fs.existsSync(TEST_SCRATCH_RUN)) {
            console.error(`${COLORS.cyan}[INFO]${COLORS.reset} test scratch kept: ${TEST_SCRATCH_RUN}`)
        }
        process.exit(1)
    })
}
