// Copyright (c) the OpenCML Organization
// SPDX-License-Identifier: MIT

// The five kinds of plan, and the one place that says what each is for.
//
//   feat     what the program does is right: outputs, refusals, diagnostics
//   regress  a fixed defect has not come back
//   perf     time, CPU, memory and scaling; the only kind whose verdict depends on how busy the
//            machine is
//   stress   a long, heavy run that presses on one module (the collector, the allocator); judged
//            like a functional plan but too costly for any automatic reading
//   repo     a check of this repository's own processes -- its plans, its tools, its documents --
//            not of the language: it is read only when a target names `test/plans/repo`
//
// Functional and regression plans judge correctness, which is the same on any machine, so a build
// host reads them. A performance reading is only meaningful on a machine nobody else is using, so
// the build host never reads `perf/`; a stress plan is read by nobody automatically, only when
// someone names it; a repo plan is outside the language suite, so the whole tree and the release
// gate leave it out and a run names `test/plans/repo` when it wants it. Everything that needs to
// know which directory is which, or what "the whole tree" means on a shared host, imports it from
// here instead of spelling it again. The design is docs/design/testing/README.cn.md; the
// conventions are docs/test-plans.md, "Five Kinds Of Plan".

import fs from 'node:fs'
import path from 'node:path'
import { fileURLToPath } from 'node:url'

const REPO_ROOT = path.resolve(path.dirname(fileURLToPath(import.meta.url)), '..', '..')

/** Plan directories under test/plans, by kind. */
export const PLAN_KINDS = ['feat', 'regress', 'perf', 'stress', 'repo']

/**
 * The kinds whose directory layout is the feature tree's: `regress/<path>/<stem>` is the regression
 * plan of `feat/<path>/<stem>`. A source path that mirrors into `feat/` mirrors into each of these.
 */
export const MIRRORED_KINDS = ['feat', 'regress']

/**
 * The kinds "the whole plan tree" leaves out -- no target, `all`, `test/plans` -- so that asking for
 * everything starts none of them. A kind is read only when a target names it (`test/plans/perf`,
 * `test/plans/stress`, `test/plans/repo`, `--perf`). `perf` is left out because its verdict depends on
 * how busy the machine is; `stress` because a soak costs hours of a shared host, and an automatic
 * reading of it is the one that would have to be paid for with an approval it never asked for; `repo`
 * because it checks the repository's own processes and not the language, so it is not part of the
 * language suite the whole tree runs. All three are read when a target names them, and a stress plan
 * read that way still needs the owner's approval (run-tests.mjs#approvalNeeds).
 */
export const WHOLE_TREE_EXCLUDED_KINDS = ['perf', 'stress', 'repo']

/** The id prefix a plan of a kind carries; feature and repo plans keep their `<dir>.<stem>` ids unprefixed. */
export const ID_PREFIX = { feat: '', regress: 'regress.', perf: 'perf.', stress: 'stress.', repo: '' }

/** The kind of a plan path (absolute, or relative to the repository), or null outside the kinds. */
export function planKindOf(planPath, plansRoot = path.join(REPO_ROOT, 'test', 'plans')) {
    const relative = path.relative(plansRoot, path.resolve(REPO_ROOT, planPath)).split(path.sep)
    if (relative[0] === '..' || path.isAbsolute(relative[0])) return null
    return PLAN_KINDS.includes(relative[0]) ? relative[0] : null
}

/** Whether a whole-tree reading leaves this plan out. */
export function excludedFromWholeTree(planPath, plansRoot) {
    const kind = planKindOf(planPath, plansRoot)
    return kind !== null && WHOLE_TREE_EXCLUDED_KINDS.includes(kind)
}

function walk(directory, out = []) {
    if (!fs.existsSync(directory)) return out
    for (const entry of fs.readdirSync(directory, { withFileTypes: true })) {
        const full = path.join(directory, entry.name)
        if (entry.isDirectory()) walk(full, out)
        else if (entry.name.endsWith('.plan.toml')) out.push(full)
    }
    return out
}

function declaredId(planPath) {
    const top = fs.readFileSync(planPath, 'utf8').split(/^\[/m)[0]
    const match = top.match(/^id[ \t]*=[ \t]*"([^"]*)"/m)
    return match ? match[1] : null
}

/** The fields of a plan file that make a verdict depend on time, outside comments and strings. */
function timeVerdictFields(planPath) {
    const found = new Set()
    for (const line of fs.readFileSync(planPath, 'utf8').split('\n')) {
        if (/^perf_budget_[a-z_]+\s*=/.test(line)) found.add('perf_budget_*')
        if (/^kind\s*=\s*["']benchmark["']/.test(line)) found.add('kind = "benchmark"')
    }
    return found
}

/**
 * The problems with how plans are filed by kind, as sentences:
 *
 *   * `regress/` mirrors `feat/`: the directory of a regression plan exists under `feat/`;
 *   * a regression, performance or repo plan declares its id: a regress or perf id starts with its
 *     kind (`regress.`, `perf.`), so a test's full name `<id>/<test>` cannot collide with the same
 *     stem's plan in another kind, while a repo plan keeps the unprefixed id it had before it moved
 *     out of the language suite (its test names do not change with the move);
 *   * a plan id is declared once in the tree;
 *   * a functional, regression or repo plan states no time verdict: no benchmark
 *     entry, no `perf_budget_*` field (a hang guard, `timeout_ms`, is allowed).
 */
export function planKindProblems(repoRoot = REPO_ROOT) {
    const plansRoot = path.join(repoRoot, 'test', 'plans')
    const problems = []
    const seen = new Map()
    for (const kind of PLAN_KINDS) {
        for (const planPath of walk(path.join(plansRoot, kind))) {
            const relative = path.relative(plansRoot, planPath).split(path.sep).join('/')
            const id = declaredId(planPath)
            if (kind !== 'feat') {
                if (id === null) {
                    problems.push(`${relative}: a ${kind} plan declares its id (\`${ID_PREFIX[kind]}<path>.<stem>\`)`)
                } else if (!id.startsWith(ID_PREFIX[kind])) {
                    problems.push(`${relative}: id '${id}' of a ${kind} plan starts with '${ID_PREFIX[kind]}'`)
                }
            }
            if (kind === 'regress' || kind === 'stress') {
                // regress/ mirrors feat/; stress/ mirrors the tree the plan came from, feat/ or one beside it (gpu/).
                const directory = path.dirname(path.relative(path.join(plansRoot, kind), planPath))
                const homes = kind === 'regress' ? ['feat'] : ['feat', '.']
                if (!homes.some((home) => fs.existsSync(path.join(plansRoot, home, directory)))) {
                    problems.push(`${relative}: ${kind}/ mirrors ${kind === 'regress' ? 'feat/' : 'feat/ or a tree beside it (gpu/)'}, and ${directory} is in neither`)
                }
            }
            if (kind !== 'perf') {
                for (const field of timeVerdictFields(planPath)) {
                    problems.push(`${relative}: ${field} is a time verdict, and a ${kind} plan states none (move the entry to perf/)`)
                }
            }
            if (id !== null) {
                if (seen.has(id)) problems.push(`${relative}: id '${id}' is also declared by ${seen.get(id)}`)
                else seen.set(id, relative)
            }
        }
    }
    return problems
}

if (process.argv[1] && path.resolve(process.argv[1]) === fileURLToPath(import.meta.url)) {
    const problems = planKindProblems()
    for (const problem of problems) console.log(`[plan-kinds] ${problem}`)
    console.log(`[plan-kinds] ${problems.length} problem(s)`)
    process.exit(problems.length === 0 ? 0 : 1)
}
