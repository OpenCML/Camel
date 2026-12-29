#!/usr/bin/env node
/**
 * The overlap check a body-less declaration gets, and why no case could reach it before this one.
 *
 * Two same-named declarations of one signature that are told apart by their `when` conditions are a
 * pair of overloads (design principles 6.4): each covers the types the other does not, and a type
 * both conditions hold for is refused where the second declaration is written
 * (`SemanticDiag::WhenDeclarationOverlap`). For an ordinary function with a body, `when_arms_overlap.cml`
 * exercises that check. A body-less declaration -- the signature of an operator of a C++ module --
 * cannot be written by the program: the operator has to belong to the module the declaration is
 * written in (`SemanticDiag::NativeDeclarationForeignOperator` otherwise), and that module has to be
 * loaded (`SemanticDiag::NativeDeclarationNotLoaded` otherwise). So the pair can only stand inside
 * the module itself, and `test_support` is the module every case shares: a pair there fails that
 * module's own load, and with it every program that imports the module.
 *
 * This case stands the module up where nothing else reads it. A scratch directory holds a copy of the
 * install's `test_support.cmo` and a `test_support.cml` of this case's own: the module search path
 * reads the importing module's own directory first, so the scratch module is the one the program gets.
 * Three readings of one program:
 *
 *   A. the install's `test_support` compiles: before the pair is written, nothing is refused;
 *   B. the scratch module with two conditions that both hold for `int` is refused with
 *      `WhenDeclarationOverlap`, naming `int` and both declarations, located in the scratch file;
 *   C. the same pair with conditions that exclude each other (`int` and `i32`) is accepted: the red
 *      belongs to the overlap, not to the presence of two declarations.
 *
 * The pair is also asked whether one argument list can fit both parameter lists, since the
 * overlap is asserted of that pair alone: D and E are pairs whose parameter types meet in no
 * type (the bindings would have to make `T` contain itself; a one-dimensional array against a
 * two-dimensional one), and both are accepted even though each condition holds for every type;
 * F is a pair whose parameter types do meet (`T` of the first is the element of the second's
 * array) and is refused.
 *
 * Usage: node when_arms_overlap_module.mjs
 */

import fs from 'fs'
import os from 'os'
import path from 'path'
import url from 'url'
import { spawnSync } from 'child_process'

const HERE = path.dirname(url.fileURLToPath(import.meta.url))
const REPO_ROOT = path.resolve(HERE, '..', '..', '..', '..')
const HOME = process.env.CAMEL_HOME || path.join(REPO_ROOT, 'out', 'latest')
const CAMEL = path.join(HOME, 'bin', process.platform === 'win32' ? 'camel.exe' : 'camel')
const SCRATCH = process.env.CAMEL_TEST_TMPDIR || fs.mkdtempSync(path.join(os.tmpdir(), 'camel-arms-overlap-'))
const env = { ...process.env, CAMEL_HOME: HOME }

let failed = false
const failures = []
function check(label, ok, detail) {
    console.log(`${ok ? 'ok  ' : 'FAIL'} ${label}${ok ? '' : ': ' + detail}`)
    if (!ok) {
        failed = true
        failures.push(`${label}: ${detail}`)
    }
}

/**
 * One run of the same program: the module `test_support` as the case writes it, beside a copy of the
 * install's own binary for that module, and a program that imports it. `moduleText === null` leaves no
 * `test_support.cml` behind, so the install's module is the one that answers.
 */
function run(name, moduleText) {
    const dir = path.join(SCRATCH, name)
    // The scratch root can be kept between runs (`CAMEL_TEST_TMPDIR`), and a `test_support.cml` left
    // behind in this directory would shadow the install's module in the reading that wants it.
    fs.rmSync(dir, { recursive: true, force: true })
    fs.mkdirSync(dir, { recursive: true })
    fs.writeFileSync(
        path.join(dir, 'main.cml'),
        `import test_support

func main() => int sync {
    return 0
}
`,
    )
    if (moduleText !== null) {
        fs.writeFileSync(path.join(dir, 'test_support.cml'), moduleText)
        fs.copyFileSync(path.join(HOME, 'stdlib', 'test_support.cmo'), path.join(dir, 'test_support.cmo'))
    }
    const proc = spawnSync(CAMEL, ['--diag-format', 'json', path.join(dir, 'main.cml')], {
        env,
        encoding: 'utf8',
        cwd: dir,
        timeout: 120000,
    })
    let diagnostics = []
    const text = proc.stderr.trim()
    if (text.length > 0 && text.startsWith('[')) {
        try {
            diagnostics = JSON.parse(text)
        } catch {
            check(`${name}: the run prints a diagnostics array`, false, `${proc.stdout} ${proc.stderr}`)
        }
    }
    const names = diagnostics.map((d) => d.data && d.data.name)
    console.log(`--- ${name}: exit ${proc.status}, diagnostics ${JSON.stringify(names)}`)
    return { dir, status: proc.status, diagnostics, names, stdout: proc.stdout, stderr: proc.stderr }
}

/** The two predicates the pair is told apart by; `is_arm_int` alone is `int`. */
const PREDICATES = `/// Covers \`int\` and \`i32\`: with \`is_arm_int\` below, the two conditions meet on \`int\`.
func is_arm_int_or_i32::<T>() => bool {
    return match type T {
        case int | i32 => true
        case _ => false
    }
}

func is_arm_int::<T>() => bool {
    return match type T {
        case int => true
        case _ => false
    }
}

func is_arm_i32::<T>() => bool {
    return match type T {
        case i32 => true
        case _ => false
    }
}
`

/**
 * Two same-named body-less declarations of one signature, each an arm of the module's own operator
 * (`test_support:op/when_arms_disjoint_sub_i` and `_add_l` are registered by the module's binary, so
 * no operator is named that no module implements). `second` is the condition the second one writes.
 */
const pair = (second) => `func when_arms_overlap_kernel::<T>(a: T, b: T) => T when is_arm_int::<T>() from 'test_support:op/when_arms_disjoint_sub_i'

func when_arms_overlap_kernel::<T>(a: T, b: T) => T when ${second} from 'test_support:op/when_arms_disjoint_add_l'
`

// ---- A: the install's module, with no pair of one name written anywhere ----
const a = run('install_module', null)
check('A. the install`s `test_support` compiles', a.status === 0, `${a.status}: ${a.stdout}${a.stderr}`)
check('A. it reports no diagnostic', a.diagnostics.length === 0, JSON.stringify(a.names))

// ---- B: a pair of conditions that both hold for `int` ----
const b = run('overlapping_pair', PREDICATES + '\n' + pair('is_arm_int_or_i32::<T>()'))
check('B. refused', b.status === 1, String(b.status))
const overlap = b.diagnostics.find((d) => d.data && d.data.name === 'SemanticDiag::WhenDeclarationOverlap')
check('B. the refusal is the overlap check', Boolean(overlap), JSON.stringify(b.names))
if (overlap) {
    check('B. the code is the catalog code', overlap.code === '0x030001E0', String(overlap.code))
    check(
        'B. the message names the type both conditions hold for',
        String(overlap.message).includes("both apply to the type 'int'"),
        String(overlap.message),
    )
    check(
        'B. the message names the first declaration with its condition',
        String(overlap.message).includes('(a: T, b: T) => T — when is_arm_int::<T>()'),
        String(overlap.message),
    )
    check(
        'B. the message names the second declaration with its condition',
        String(overlap.message).includes('(a: T, b: T) => T — when is_arm_int_or_i32::<T>()'),
        String(overlap.message),
    )
    // The pair is written in the scratch file alone, so a report that exists is a report the scratch
    // module produced: the install's module has no such pair. The location says so again.
    const located = String((overlap.data && overlap.data.modulePath) || '')
    const scratchModule = path.resolve(path.join(b.dir, 'test_support.cml'))
    const locatedPath = located === '' ? '' : path.isAbsolute(located) ? path.resolve(located) : path.resolve(b.dir, located)
    check(
        'B. located in the scratch module, not in the install`s',
        locatedPath.toLowerCase() === scratchModule.toLowerCase(),
        located,
    )
}

// ---- C: the same two declarations, told apart by conditions that exclude each other ----
const c = run('disjoint_pair', PREDICATES + '\n' + pair('is_arm_i32::<T>()'))
check('C. the pair that excludes itself is accepted', c.status === 0, `${c.status}: ${c.stdout}${c.stderr}`)
check('C. it reports no diagnostic', c.diagnostics.length === 0, JSON.stringify(c.names))

/**
 * A condition every type satisfies: for a pair whose parameters are the question, not the
 * conditions. Two declarations whose conditions both always hold are refused unless no argument
 * list can fit both parameter types.
 */
const ANY = `func is_arm_any::<T>() => bool {
    return match type T {
        case _ => true
    }
}
`

/** Two arms of one kernel name, by the parameter lists they write, each with a `when`. */
const shapes = (name, first, second) =>
    `func ${name}::<T>(${first}) => T[] when is_arm_any::<T>() from 'test_support:op/when_arms_disjoint_sub_i'

func ${name}::<T>(${second}) => T[] when is_arm_any::<T>() from 'test_support:op/when_arms_disjoint_add_l'
`

// ---- D: two forms no type satisfies together: the first parameter is the second's element type
// in one declaration and its array in the other, so the bindings would have to make `T` contain
// itself. No argument list fits both, and the always-true conditions do not matter.
const d = run(
    'disjoint_occurs',
    PREDICATES + '\n' + ANY + '\n' + shapes('when_arms_occurs_kernel', 'a: T, b: T[]', 'a: T[], b: T'),
)
check('D. the pair no type fits both is accepted', d.status === 0, `${d.status}: ${d.stdout}${d.stderr}`)
check('D. it reports no diagnostic', d.diagnostics.length === 0, JSON.stringify(d.names))

// ---- E: one array rank against another: no array has both ranks, and the element types are one.
const e = run(
    'disjoint_rank',
    PREDICATES + '\n' + ANY + '\n' + shapes('when_arms_rank_kernel', 'a: T[2]', 'a: T[2, 2]'),
)
check('E. the pair of ranks one apart is accepted', e.status === 0, `${e.status}: ${e.stdout}${e.stderr}`)
check('E. it reports no diagnostic', e.diagnostics.length === 0, JSON.stringify(e.names))

// ---- F: the forms do meet: `T` of the first declaration is the element of the second's array,
// so a call can fit both. Both conditions hold for it: refused, naming both.
const f = run(
    'meeting_shapes',
    PREDICATES + '\n' + ANY + '\n' + shapes('when_arms_meeting_kernel', 'a: T, b: T', 'a: T[], b: T[]'),
)
check('F. the pair that meets is refused', f.status === 1, `${f.status}: ${f.stdout}${f.stderr}`)
const meeting = f.diagnostics.find((d) => d.data && d.data.name === 'SemanticDiag::WhenDeclarationOverlap')
check('F. the refusal is the overlap check', Boolean(meeting), JSON.stringify(f.names))
if (meeting) {
    check(
        'F. the message names the first declaration',
        String(meeting.message).includes('(a: T, b: T) => T[] — when is_arm_any::<T>()'),
        String(meeting.message),
    )
    check(
        'F. the message names the second declaration',
        String(meeting.message).includes('(a: T[], b: T[]) => T[] — when is_arm_any::<T>()'),
        String(meeting.message),
    )
}

console.log(failed ? `FAILURES: ${JSON.stringify(failures)}` : 'FAILURES: none')
console.log(failed ? 'FAIL' : 'PASS')
process.exit(failed ? 1 : 0)