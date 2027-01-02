// Copyright (c) the OpenCML Organization
// SPDX-License-Identifier: MIT

/**
 * The module cache's invalidation table: for each change to a library, what the cache entry of a
 * unit that depends on it must do, read off a real run's `--time-phases` report.
 *
 * One row is one program of three (or four) units, compiled cold, then warm so the library and the
 * unit in between are both read back, then the library is changed and the program is compiled once
 * more. A row that must not invalidate expects the unit in between to hit; a row that must
 * invalidate expects it to miss (`cache.keymismatch`) and compile from source. Every row prints the
 * same answer before and after unless the change is a function body whose value the program prints.
 *
 * The table is the one `docs/design/modules/cache.cn.md` asks for: a change to a function
 * body that leaves the interface alone does not invalidate the importer; a comment added elsewhere
 * does not; a change to the interface does; and a change to the arrangement facts of a declared
 * function -- whether a call of it may be arranged freely -- does, since the arrangement facts are
 * part of the interface and its fingerprint (units.cn.md 4.1, 4.2). The arrangement row reads the
 * library's `interface` and its per-function `freelyArranged` flag out of the containers the run
 * wrote: both move, and the dependent unit's own interface moves with them because the arrangement
 * fact of the function that calls the changed one moves too.
 *
 * One more row covers the import closure: a unit that imports a unit which imports another must be
 * invalidated when the interface of the module two imports away moves, even though its own source
 * and the interface of the unit it names did not. The key of a unit names the interfaces of its
 * whole import closure, not just the imports written on its own first line.
 *
 * The value rows are programs whose library and middle unit each hold a top-level value. A cached
 * unit's body holds its function graphs and not its values: a hit builds the values from their
 * declarations and hands the captures the body recorded to the cached graphs. An exported value
 * names its type in the library's interface; when its initializer is a compile-time constant a
 * caller folds in, the interface also counts the whole declaration text, so changing that constant
 * moves the library's interface and the middle unit recompiles. The first value row is that case:
 * the middle unit reads the constant itself, and the change both invalidates it and moves the
 * answer it prints. The other value row has the library keep its constant unexported and the
 * middle unit call a library function that reads it: the value has no row in the interface, the
 * middle unit's entry stays, and the cached caller hands the new value to the callee as a With
 * argument.
 *
 * The template rows are the same rule for a declaration that is not a graph. A generic function of
 * the library is a template: its body is what an importer builds its instances from, so a change
 * to the body is a change to the library's interface even when the signature stands still. The
 * template's body is read as a name-resolved declaration: a comment or spacing in it is not part of
 * that digest, an unexported function it names contributes its interface (signature, resources,
 * captures) and not its body, and an unexported template it names contributes its own digest. Its
 * catalogue row is the exception: a template's row is hashed by the raw source text of its
 * declaration, because the positions an instance reports are relative to that declaration and a
 * blank line or a comment added to it moves those positions (units.cn.md 4.3). So the body itself
 * and a comment in it both invalidate, the helper's body does not while its signature and the
 * inner template's body do. One row has the middle unit build an instance of the library's generic
 * function: the instance graph is in the middle unit's body, under the template's key, and the
 * change to the template's body must refuse that body and print the answer the new template body
 * gives. A separate case has the template fault at run time: a blank line added to its body
 * invalidates the library and the unit that built the instance, and the fault is reported at the
 * line the shifted source has, the one a run with the cache off reports. A constant the body holds
 * reaches the declaration by its value and not its printed text: a double or a float whose digits
 * a printed form would cut short is two declarations. An unexported type the declaration names, in
 * its body or only in its signature, reaches by its declaration and so do the types that
 * declaration names in turn. A type a namespace holds is reached by the last part of its name. The
 * program of those rows prints what the template computes, and the unit in between only calls a
 * function of the library: a warm run before the change reads the unit in between back.
 *
 * The last row holds a string constant in a library body: an object in the graph's static area,
 * carried by the block and rebuilt by its reader. The change moves the library's own source key
 * and no interface, so the unit in between hits and prints the new text through its cached body.
 *
 * One last check is not an invalidation row: a unit that declares no function graph (a module of a
 * type alias and a top-level value) is cached like any other unit. Its body carries no graph, the
 * record says it holds none, and a warm run reads it back and builds the value from its declaration.
 *
 * A library function that writes a lambda is an ordinary row: the function graph holds a nested
 * graph, which the unit body carries with the graph that writes it, so the library is written and
 * read back like any other. A change to a constant inside the lambda moves the library's source
 * key: its entry is refused (the source time moved, so the row is `cache.keymismatch`) and the
 * library is written again, while the unit in between keeps its entry because the library's
 * interface stands still and the answer follows the new source.
 *
 * A touch of the library's source -- its time moved and its bytes not -- is the check of what the
 * source key's digest is for: the containers name the sha256 of their source's bytes, and after a
 * touch the library and the unit in between both hit and rewrite neither container. Rewriting the
 * body under the same size is the miss the digest reports as the content's move, not the time's.
 *
 * Two checks hold what a record does with tags. A module that declares an exported tag and a
 * function beside it round-trips: the cold run misses the module, the warm run takes its body back
 * as a hit, the record carries the tag declaration, and both print the same answer. A module whose
 * declarations are tags alone has no body and no function to read: its record carries the tag
 * declarations, and the warm run declares the module from the record alone, with no source row
 * opened for it, resolves the parameterized tag as the cold run did, and prints the same answer.
 *
 * The last checks read the ambient prelude's record. Its declaration rows state their facts: the
 * operators with the built-in URI they name, their signature and their call form, and the types,
 * tags, resources and the value; the rows that state none -- generics, the functions of a record
 * without bodies, operators without complete facts -- are read from their text when a name they
 * hold is first asked for. The prelude declares itself from the facts and reads with its
 * declaration the pending rows whose names its fact rows share (`__idx__` 11 rows, `bf16` 71,
 * `merge` 1, `print` 1), so its hit row says 475 + 84 of 563; a program's own lookups read further
 * groups. The operator facts' signatures are decoded once each when the declarations are checked,
 * so both programs decode the same count from the record; the counts are computed from the record
 * the run wrote.
 *
 * Run with `node test/tools/module-cache-invalidation.test.mjs`. It needs an install (this tree's
 * `out/latest`, or `CAMEL_BIN`); without one it says so and exits 3, because a machine that never
 * built the tree has measured nothing and a check that answers nothing must not read as a pass.
 */

import { spawnSync } from '../../scripts/lib/child-process.mjs'
import crypto from 'node:crypto'
import fs from 'node:fs'
import os from 'node:os'
import path from 'node:path'
import { fileURLToPath } from 'node:url'
import { parseRecord, readContainer } from './unit-cache-record.mjs'

const repoRoot = path.dirname(path.dirname(path.dirname(fileURLToPath(import.meta.url))))
const camel =
    process.env.CAMEL_BIN ??
    path.join(repoRoot, 'out', 'latest', 'bin', process.platform === 'win32' ? 'camel.exe' : 'camel')

if (!fs.existsSync(camel)) {
    process.stdout.write(
        `module-cache-invalidation: no camel binary at ${camel}, so nothing was measured and nothing is judged\n`
    )
    process.exit(3)
}
const home = path.dirname(path.dirname(camel))

const checks = []
function check(name, holds, detail) {
    checks.push({ name, holds: Boolean(holds), detail: detail ?? '' })
}

const work = fs.mkdtempSync(path.join(os.tmpdir(), 'module-cache-invalidation-'))

function writeFiles(dir, files) {
    fs.mkdirSync(dir, { recursive: true })
    for (const [name, text] of Object.entries(files)) {
        // A source is named by its module name plus the module suffix: `lib` is `lib.cml`.
        fs.writeFileSync(path.join(dir, name.endsWith('.cml') ? name : `${name}.cml`), text)
    }
}

/** One run, with the phase report on standard error when asked. */
function runIn(dir, extraArgs = [], entry = 'main.cml') {
    return spawnSync(camel, [...extraArgs, path.join(dir, entry), 'std::nvm'], {
        cwd: dir,
        encoding: 'utf-8',
        env: { ...process.env, CAMEL_HOME: home },
        timeout: 120000,
    })
}

function phaseRows(stderr) {
    const rows = []
    const pattern = /"name":"([^"]+)","detail":"([^"]*)"/g
    let found
    while ((found = pattern.exec(stderr)) !== null) {
        rows.push({ name: found[1], detail: found[2] })
    }
    return rows
}

function cacheRows(stderr) {
    return phaseRows(stderr).filter((row) => row.name.startsWith('cache.'))
}

/** The cache rows recorded for one unit, in the order the report holds them. */
function rowsOf(stderr, unit) {
    return cacheRows(stderr).filter((row) => row.detail === unit || row.detail.startsWith(`${unit} `))
}

/**
 * The unit's cache fate: the row that says what the cache answered (`cache.hit`, `cache.miss`,
 * `cache.keymismatch`, ...). A hit whose record leaves rows pending reads them on the first
 * lookup that asks for one of their names, and records that read as `cache.pending` and
 * `cache.pending.parse` phases of the same unit (`modules-units.cn.md`, "待解析的行"), ahead of
 * the hit row. Those reads are not the answer, so the fate is the unit's first row that is not
 * one of them.
 */
function fateOf(stderr, unit) {
    const rows = rowsOf(stderr, unit).filter((row) => !row.name.startsWith('cache.pending'))
    return rows.length === 0 ? null : rows[0].name
}

function describe(rows) {
    return rows.length === 0
        ? 'no cache row at all'
        : rows.map((row) => `${row.name}(${row.detail})`).join(', ')
}

/**
 * What the module log says a run did with a unit's record: took it, declined it and why, or
 * failed to build the unit. A run with `-vv` prints these; a run without one has none.
 */
function recordNotes(stderr) {
    const lines =
        stderr.match(
            /Module '[^'\n]+' (?:is not read from its declaration record[^\n]*|keeps its record's declaration[^\n]*|is not declared from its record[^\n]*|failed to build GIR[^\n]*|fact declarations were not accepted[^\n]*)/g
        ) ?? []
    return lines.slice(-8).join(' | ')
}

/**
 * The compiler's own error lines from a failed run: the diagnostics and the refusal texts it
 * prints before the phase report. The report itself is one JSON line and is left out.
 */
function failureText(stderr) {
    const lines = stderr
        .split(/\r?\n/)
        .filter((line) => !line.trimStart().startsWith('{'))
        .filter((line) => /error|fail|evaluated at build time|refus|not a constant|not a function/i.test(line))
    return lines
        .slice(-8)
        .map((line) => line.trim().slice(0, 400))
        .join(' | ')
}

/** The container a run wrote, as the reader parses it: header fields, record and body. */
function containerOf(text) {
    return readContainer(text)
}

/** The record's fields and arrays of the container, read the way the reader reads them. */
function recordOf(text) {
    const container = readContainer(text)
    return { fields: container.fields, record: parseRecord(container.record) }
}

function cacheFileOf(dir, unit) {
    return path.join(dir, '__cmc__', `${unit}.cmc`)
}

function cacheText(dir, unit) {
    return fs.readFileSync(cacheFileOf(dir, unit), 'latin1')
}

const LIB = `export func libv(x: int) => int {
    return x + 1
}
`
const LIB_BODY_CHANGED = `export func libv(x: int) => int {
    return x + 2
}
`
const LIB_COMMENTED = `// a comment added elsewhere in the library, one line
// and a second one, after the cache was written
${LIB}`
const LIB_MORE_EXPORTS = `${LIB}
export func extra(x: int) => int {
    return x
}
`
// The same exported signature and the same declared resources, but a body a pass no longer
// arranges freely (design principles 3.4): libv calls a private function that calls itself. The
// recursion is the only thing the two versions differ in that the call graph reads: the count
// helper below would not be free either, and it is not exported, so the library's interface
// stands still while its arrangement fact moves.
const LIB_RECURSIVE = `export func libv(x: int) => int {
    return helper(x) + 1
}

func helper(x: int) => int {
    return if x <= 0 then 0 else helper(x - 1) + 1
}
`
const MID = `import { libv } from lib

export func midv(x: int) => int {
    return libv(x) + 10
}
`
const MAIN = `import { midv } from mid

func main() sync {
    println(midv(1))
}
`

const Z = `export func zv(x: int) => int {
    return x + 1
}
`
const Z_MORE_EXPORTS = `${Z}
export func zw(x: int) => int {
    return x
}
`
const Y = `import { zv } from z

export func yv(x: int) => int {
    return zv(x) + 10
}
`
const X = `import { yv } from y

export func xv(x: int) => int {
    return yv(x) + 100
}
`
const MAIN_INDIRECT = `import { xv } from x

func main() sync {
    println(xv(1))
}
`

// A library that exports a top-level constant, and a unit in between that holds a value of its
// own and reads the library's: the constant's whole text is part of the library's interface
// (a caller may fold it in), so the change moves the interface and the middle unit recompiles.
const VALUE_LIB = `export let factor: int = 5

export func addf(x: int) => int {
    return x + factor
}
`
const VALUE_LIB_FACTOR_CHANGED = `export let factor: int = 6

export func addf(x: int) => int {
    return x + factor
}
`
const VALUE_MID = `import { factor } from lib

let offset: int = 10

export func midv(x: int) => int {
    return x + factor + offset
}
`
const VALUE_MAIN = `import { midv } from mid

func main() sync {
    println(midv(1))
}
`

// A library whose exported function captures a top-level value of its own, and a unit in between
// that calls that function directly: the middle unit's cached call passes the captured value to
// the callee as a With argument, and the change rewrites the library's value while its interface
// and the function's graph stay as they were.
const CALLEE_LIB = `let factor: int = 5

export func addf(x: int) => int {
    return x + factor
}
`
const CALLEE_LIB_FACTOR_CHANGED = `let factor: int = 6

export func addf(x: int) => int {
    return x + factor
}
`
const CALLEE_MID = `import { addf } from lib

let offset: int = 10

export func midv(x: int) => int {
    return addf(x) + offset
}
`
const CALLEE_MAIN = `import { midv } from mid

func main() sync {
    println(midv(1))
}
`

// A generic function is a declaration, not a graph: its instances are built by the units that call
// it, so the declaration -- body included -- is part of the library's interface. These rows hold
// the signature still and move what the template's body is made of: the body itself, a comment in
// it, the body or the signature of an unexported function it calls, and the body of an unexported
// template it calls. A template's row is hashed by its raw source text (units.cn.md 4.2), because the
// positions its instances report are relative to its declaration, so a comment or a blank line
// added to the body is a change to the interface even though the digested declaration reads the
// same.
const TPL_LIB = `export func libv(x: int) => int {
    return x + 1
}

export func pick::<T>(a: T, b: T) => T {
    return a
}
`
const TPL_LIB_BODY = `export func libv(x: int) => int {
    return x + 1
}

export func pick::<T>(a: T, b: T) => T {
    return b
}
`
const TPL_LIB_COMMENTED = `export func libv(x: int) => int {
    return x + 1
}

export func pick::<T>(a: T, b: T) => T {
    // a comment inside the declaration: no part of its digest, part of its raw text
    return a
}
`
const TPL_HELPER_LIB = `func helper(n: int) => int {
    return n * 2
}

export func libv(x: int) => int {
    return helper(x) + 1
}

export func scaled::<T>(x: T, n: int) => int {
    return helper(n)
}
`
const TPL_HELPER_LIB_BODY = `func helper(n: int) => int {
    return n * 3
}

export func libv(x: int) => int {
    return helper(x) + 1
}

export func scaled::<T>(x: T, n: int) => int {
    return helper(n)
}
`
const TPL_HELPER_LIB_SIGNATURE = `func helper(n: int, k: int) => int {
    return n * k
}

export func libv(x: int) => int {
    return helper(x, 2) + 1
}

export func scaled::<T>(x: T, n: int) => int {
    return helper(n, 3)
}
`
const TPL_INNER_LIB = `func inner::<T>(a: T) => T {
    return a
}

export func libv(x: int) => int {
    return x + 2
}

export func outer::<T>(a: T) => T {
    return inner(a)
}
`
const TPL_INNER_LIB_BODY = `func inner::<T>(a: T) => T {
    let b = a
    return b
}

export func libv(x: int) => int {
    return x + 2
}

export func outer::<T>(a: T) => T {
    return inner(a)
}
`

// A unit in between that builds an instance of the library's generic function: the instance graph
// is inside its body, under the template's key, so the template's body is part of what the body was
// built from. The change moves the library and the dependent's entry must be refused, and the
// answer must be the one the new template body gives.
const TPL_MID = `import { pick } from lib

export func midv(x: int) => int {
    return pick(x, x + 1) * 10
}
`

// Two constants whose printed forms are the same: a double's six fixed decimals make `1e-8` and
// `1e-9` both `0.000000`, and a float's three make `0.12345` and `0.12346` both `0.123`. The
// program prints what the template multiplies the constant by, so the new answer is read back too.
const TPL_DOUBLE_LIB = `export func libv(x: int) => int {
    return x + 1
}

export func scaled::<T>(x: T) => f64 {
    let k: f64 = 1e-8
    return k * 1000000000000.0
}
`
const TPL_DOUBLE_LIB_CHANGED = `export func libv(x: int) => int {
    return x + 1
}

export func scaled::<T>(x: T) => f64 {
    let k: f64 = 1e-9
    return k * 1000000000000.0
}
`
const TPL_FLOAT_LIB = `export func libv(x: int) => int {
    return x + 1
}

export func scaled::<T>(x: T) => f32 {
    let k: f32 = 0.12345
    return k * 1000000.0
}
`
const TPL_FLOAT_LIB_CHANGED = `export func libv(x: int) => int {
    return x + 1
}

export func scaled::<T>(x: T) => f32 {
    let k: f32 = 0.12346
    return k * 1000000.0
}
`
// A composite constant inside a generic body: the tuple prints the same to six decimals for both
// values, and what it is made of is part of the declaration the interface's digest carries. The
// answer the template multiplies the constant by is read back too.
const TPL_COMPOSITE_LIB = `export func libv(x: int) => int {
    return x + 1
}

export func scaled::<T>(x: T) => f64 {
    let k: (f64, f64) = (0.00000001, 0.0)
    return k.0 * 1000000000000.0
}
`
const TPL_COMPOSITE_LIB_CHANGED = `export func libv(x: int) => int {
    return x + 1
}

export func scaled::<T>(x: T) => f64 {
    let k: (f64, f64) = (0.00000002, 0.0)
    return k.0 * 1000000000000.0
}
`
const TPL_CONSTANT_MAIN = `import { scaled } from lib
import { midv } from mid

func main() sync {
    println(scaled(1))
    println(midv(1))
}
`

// An unexported type of the library, reachable only through the declaration of a second
// unexported type that the template names: `wrap` names `Outer` (the signature alone does) and
// only `Outer`'s own declaration names `Inner`. The template's body does not move; the type does.
const TPL_TYPE_LIB = `type Inner = { a: int }
type Outer = { inner: Inner, b: int }

export func libv(x: int) => int {
    return x + 1
}

export func wrap::<T>(x: T, o: Outer) => Outer {
    return o
}
`
const TPL_TYPE_LIB_CHANGED = `type Inner = { a: int, c: int }
type Outer = { inner: Inner, b: int }

export func libv(x: int) => int {
    return x + 2
}

export func wrap::<T>(x: T, o: Outer) => Outer {
    return o
}
`

// A namespaced type of the library that the template names with its namespace: the declaration's
// name in the module is `geo::Shape` and the template writes `geo::Shape`, and the type's fields
// are reached by the last part of the name as a type outside a namespace is. The template's body
// does not move; the namespace's type does.
const TPL_NS_TYPE_LIB = `namespace geo {
    type Shape = { a: int }
}

export func libv(x: int) => int {
    return x + 1
}

export func wrap::<T>(x: T, s: geo::Shape) => geo::Shape {
    return s
}
`
const TPL_NS_TYPE_LIB_CHANGED = `namespace geo {
    type Shape = { a: int, c: int }
}

export func libv(x: int) => int {
    return x + 2
}

export func wrap::<T>(x: T, s: geo::Shape) => geo::Shape {
    return s
}
`

// A string constant is an object in a graph's static area: the block carries it by type and its
// reader rebuilds it. A library whose body changes only which text that constant holds moves its
// own source key; the interface it shows does not name the text, so the unit that imports it keeps
// its cache entry and prints the new text through the cached body it already has.
const TEXT_LIB = `export func libv(x: int) => int {
    return x + 1
}

export func text() => string {
    return 'first'
}
`
const TEXT_LIB_CHANGED = `export func libv(x: int) => int {
    return x + 1
}

export func text() => string {
    return 'second'
}
`
const TEXT_MID = `import { text } from lib

export func midv() => string {
    return text() + ' mid'
}
`
const TEXT_MAIN = `import { midv } from mid

func main() sync {
    println(midv())
}
`

// Each row: the sources a cold run is given, the one source the change replaces, the unit whose
// cache entry the change is judged by, and whether the change must invalidate that entry. A change
// that moves only the library's body (or adds a comment) prints the new answer through the cached
// body of the unit in between, since the body names its callee by module and name.
const ROWS = [
    {
        key: 'body',
        name: '改库函数体（接口与排布事实不变）：不失效',
        files: { lib: LIB, mid: MID, main: MAIN },
        change: { lib: LIB_BODY_CHANGED },
        target: 'mid',
        units: ['lib', 'mid'],
        invalidates: false,
        before: '12\n',
        after: '13\n',
        interface: 'unchanged',
    },
    {
        key: 'comment',
        name: '在库里别处加注释（接口不变）：不失效',
        files: { lib: LIB, mid: MID, main: MAIN },
        change: { lib: LIB_COMMENTED },
        target: 'mid',
        units: ['lib', 'mid'],
        invalidates: false,
        before: '12\n',
        after: '12\n',
        interface: 'unchanged',
    },
    {
        key: 'signature',
        name: '改库的接口（加一个导出）：失效',
        files: { lib: LIB, mid: MID, main: MAIN },
        change: { lib: LIB_MORE_EXPORTS },
        target: 'mid',
        units: ['lib', 'mid'],
        invalidates: true,
        before: '12\n',
        after: '12\n',
        interface: 'changed',
    },
    {
        key: 'arrangement',
        name: '排布事实变了（接口指纹随之变）：失效',
        files: { lib: LIB, mid: MID, main: MAIN },
        change: { lib: LIB_RECURSIVE },
        target: 'mid',
        units: ['lib', 'mid'],
        invalidates: true,
        before: '12\n',
        after: '12\n',
        interface: 'changed',
        arrangement: 'changed',
    },
    {
        key: 'indirect',
        name: '改间接导入的接口（同样经 y 读 z，x 的 key 含 z）：失效',
        files: { z: Z, y: Y, x: X, main: MAIN_INDIRECT },
        change: { z: Z_MORE_EXPORTS },
        target: 'x',
        units: ['z', 'y', 'x'],
        invalidates: true,
        before: '112\n',
        after: '112\n',
        interface: 'changed',
        indirect: true,
    },
    {
        key: 'value',
        name: '改库里的顶层值（编译期常量的整段文本进指纹）：失效',
        files: { lib: VALUE_LIB, mid: VALUE_MID, main: VALUE_MAIN },
        change: { lib: VALUE_LIB_FACTOR_CHANGED },
        target: 'mid',
        units: ['lib', 'mid'],
        invalidates: true,
        before: '16\n',
        after: '17\n',
        interface: 'changed',
    },
    {
        key: 'value_callee',
        name: '改库函数捕获的顶层值（直呼该函数）：不失效，命中体直呼的闭包形 callee 读到新值',
        files: { lib: CALLEE_LIB, mid: CALLEE_MID, main: CALLEE_MAIN },
        change: { lib: CALLEE_LIB_FACTOR_CHANGED },
        target: 'mid',
        units: ['lib', 'mid'],
        invalidates: false,
        before: '16\n',
        after: '17\n',
        interface: 'unchanged',
    },
    {
        key: 'template_body',
        name: '改库泛型函数的体（签名不变）：失效',
        files: { lib: TPL_LIB, mid: MID, main: MAIN },
        change: { lib: TPL_LIB_BODY },
        target: 'mid',
        units: ['lib', 'mid'],
        invalidates: true,
        before: '12\n',
        after: '12\n',
        interface: 'changed',
    },
    {
        key: 'template_comment',
        name: '在库泛型函数的体里加注释（模板按原文字散列）：失效',
        files: { lib: TPL_LIB, mid: MID, main: MAIN },
        change: { lib: TPL_LIB_COMMENTED },
        target: 'mid',
        units: ['lib', 'mid'],
        invalidates: true,
        before: '12\n',
        after: '12\n',
        interface: 'changed',
    },
    {
        key: 'template_helper_body',
        name: '改泛型体够到的未导出函数的体（签名、捕获不变）：不失效，命中体读到新值',
        files: { lib: TPL_HELPER_LIB, mid: MID, main: MAIN },
        change: { lib: TPL_HELPER_LIB_BODY },
        target: 'mid',
        units: ['lib', 'mid'],
        invalidates: false,
        before: '13\n',
        after: '14\n',
        interface: 'unchanged',
    },
    {
        key: 'template_helper_signature',
        name: '改泛型体够到的未导出函数的签名：失效',
        files: { lib: TPL_HELPER_LIB, mid: MID, main: MAIN },
        change: { lib: TPL_HELPER_LIB_SIGNATURE },
        target: 'mid',
        units: ['lib', 'mid'],
        invalidates: true,
        before: '13\n',
        after: '13\n',
        interface: 'changed',
    },
    {
        key: 'template_inner_body',
        name: '改泛型体够到的未导出泛型模板的体（签名不变）：失效',
        files: { lib: TPL_INNER_LIB, mid: MID, main: MAIN },
        change: { lib: TPL_INNER_LIB_BODY },
        target: 'mid',
        units: ['lib', 'mid'],
        invalidates: true,
        before: '13\n',
        after: '13\n',
        interface: 'changed',
    },
    {
        key: 'template_instance_body',
        name: '改库泛型函数的体（依赖方的体里建着它的实例）：失效，答案跟着新模板体变',
        files: { lib: TPL_LIB, mid: TPL_MID, main: MAIN },
        change: { lib: TPL_LIB_BODY },
        target: 'mid',
        units: ['lib', 'mid'],
        invalidates: true,
        before: '10\n',
        after: '20\n',
        interface: 'changed',
    },
    {
        key: 'template_double_constant',
        name: '改泛型体里的 double 常量（打印文本相同，值不同）：失效',
        files: { lib: TPL_DOUBLE_LIB, mid: MID, main: TPL_CONSTANT_MAIN },
        change: { lib: TPL_DOUBLE_LIB_CHANGED },
        target: 'mid',
        units: ['lib', 'mid'],
        invalidates: true,
        before: '10000.0\n12\n',
        after: '1000.0000000000001\n12\n',
        interface: 'changed',
    },
    {
        key: 'template_composite_constant',
        name: '改泛型体里的 tuple 常量（打印 6 位小数看不出差别，值不同）：失效',
        files: { lib: TPL_COMPOSITE_LIB, mid: MID, main: TPL_CONSTANT_MAIN },
        change: { lib: TPL_COMPOSITE_LIB_CHANGED },
        target: 'mid',
        units: ['lib', 'mid'],
        invalidates: true,
        before: '10000.0\n12\n',
        after: '20000.0\n12\n',
        interface: 'changed',
    },
    {
        key: 'template_float_constant',
        name: '改泛型体里的 float 常量（只差第 5 位小数）：失效',
        files: { lib: TPL_FLOAT_LIB, mid: MID, main: TPL_CONSTANT_MAIN },
        change: { lib: TPL_FLOAT_LIB_CHANGED },
        target: 'mid',
        units: ['lib', 'mid'],
        invalidates: true,
        before: '123450.0\n12\n',
        after: '123460.0\n12\n',
        interface: 'changed',
    },
    {
        key: 'template_reached_type_field',
        name: '改泛型签名够到的未导出类型经另一个类型够到的类型字段：失效',
        files: { lib: TPL_TYPE_LIB, mid: MID, main: MAIN },
        change: { lib: TPL_TYPE_LIB_CHANGED },
        target: 'mid',
        units: ['lib', 'mid'],
        invalidates: true,
        before: '12\n',
        after: '13\n',
        interface: 'changed',
    },
    {
        key: 'template_namespaced_type_field',
        name: '改泛型签名够到的命名空间内未导出类型的字段：失效',
        files: { lib: TPL_NS_TYPE_LIB, mid: MID, main: MAIN },
        change: { lib: TPL_NS_TYPE_LIB_CHANGED },
        target: 'mid',
        units: ['lib', 'mid'],
        invalidates: true,
        before: '12\n',
        after: '13\n',
        interface: 'changed',
    },
    {
        key: 'string_constant',
        name: '改库函数体里的字符串常量（接口与排布事实不变）：不失效',
        files: { lib: TEXT_LIB, mid: TEXT_MID, main: TEXT_MAIN },
        change: { lib: TEXT_LIB_CHANGED },
        target: 'mid',
        units: ['lib', 'mid'],
        invalidates: false,
        before: 'first mid\n',
        after: 'second mid\n',
        interface: 'unchanged',
    },
]

for (const row of ROWS) {
    const dir = path.join(work, row.key)
    writeFiles(dir, row.files)

    const cold = runIn(dir, ['--time-phases'])
    check(
        `${row.name}: cold run prints ${JSON.stringify(row.before)} and misses every unit`,
        cold.status === 0 &&
            cold.stdout === row.before &&
            row.units.every((unit) => fateOf(cold.stderr, unit) === 'cache.miss'),
        `exit ${cold.status}, stdout ${JSON.stringify(cold.stdout)}, stderr ${JSON.stringify(cold.stderr)}, rows ${describe(cacheRows(cold.stderr))}`
    )

    const warm = runIn(dir, ['--time-phases'])
    check(
        `${row.name}: warm run reads every unit back`,
        warm.status === 0 &&
            warm.stdout === row.before &&
            row.units.every((unit) => fateOf(warm.stderr, unit) === 'cache.hit'),
        `exit ${warm.status}, stdout ${JSON.stringify(warm.stdout)}, rows ${describe(cacheRows(warm.stderr))}`
    )

    // A run that never wrote the containers has nothing for the rest of the row to read, so the
    // row stops here and the warm run's own words say why.
    const expectedContainers = [...row.units, row.target]
    const missing = [...new Set(expectedContainers)].filter(
        (unit) => !fs.existsSync(cacheFileOf(dir, unit))
    )
    if (missing.length > 0) {
        check(
            `${row.name}: the cold and warm runs write a container beside every unit`,
            false,
            `no container for ${missing.join(', ')}; cold: ${JSON.stringify(cold.stderr).slice(-600)} warm: ${JSON.stringify(warm.stderr).slice(-600)}`
        )
        continue
    }

    const beforeLib = cacheText(dir, row.indirect ? 'z' : 'lib')
    const targetBefore = cacheText(dir, row.target)
    const beforeRecord = recordOf(beforeLib)
    const targetBeforeRecord = recordOf(targetBefore)
    const middleBefore = row.indirect ? cacheText(dir, 'y') : null

    const libraryUnit = row.indirect ? 'z' : 'lib'
    const librarySource = path.join(dir, `${libraryUnit}.cml`)
    const statBefore = fs.statSync(librarySource)
    writeFiles(dir, row.change)
    // A source that is written again keeps its size when the edit is inside a body; its time is
    // what moves. A filesystem with a coarse clock could hand the same tick back for a write a
    // moment after the first, so the changed source is stamped ahead: the change is real either
    // way, and the row is about what the cache does with a moved source, not about the clock.
    const stamp = new Date(Math.max(Date.now(), statBefore.mtimeMs) + 2000)
    fs.utimesSync(librarySource, stamp, stamp)

    const changed = runIn(dir, ['--time-phases'])
    const targetFate = fateOf(changed.stderr, row.target)
    check(
        `${row.name}: the changed library is compiled again`,
        changed.status === 0 &&
            changed.stdout === row.after &&
            fateOf(changed.stderr, row.indirect ? 'z' : 'lib') !== 'cache.hit',
        `exit ${changed.status}, stdout ${JSON.stringify(changed.stdout)}, rows ${describe(cacheRows(changed.stderr))}, stderr ${JSON.stringify(changed.stderr).slice(0, 500)}`
    )
    check(
        `${row.name}: the dependent's cache entry ${row.invalidates ? 'is refused' : 'is still taken'}`,
        changed.status === 0 &&
            (row.invalidates
                ? targetFate === 'cache.keymismatch'
                : targetFate === 'cache.hit'),
        `target row ${targetFate}, rows ${describe(cacheRows(changed.stderr))}`
    )

    // The changed run may have failed before it wrote anything back; the checks below say what
    // happened then instead of crashing on a file that is not there.
    const afterLib = fs.existsSync(cacheFileOf(dir, libraryUnit))
        ? cacheText(dir, libraryUnit)
        : null
    const targetAfter = fs.existsSync(cacheFileOf(dir, row.target))
        ? cacheText(dir, row.target)
        : null
    if (afterLib === null || targetAfter === null) {
        check(
            `${row.name}: the changed run leaves both containers in place`,
            false,
            `stderr ${JSON.stringify(changed.stderr).slice(-1200)}, rows ${describe(cacheRows(changed.stderr))}`
        )
        continue
    }
    const afterRecord = recordOf(afterLib)
    const targetAfterRecord = recordOf(targetAfter)
    // The changed library is written again under a different source key: its size, its time or
    // its content digest moved. Otherwise a run would be reading a container of the old text.
    const beforeSource = beforeRecord.fields
    const afterSource = afterRecord.fields
    check(
        `${row.name}: the library's source key moved in the container it was written with`,
        beforeSource.size !== afterSource.size ||
            beforeSource.mtime !== afterSource.mtime ||
            beforeSource.digest !== afterSource.digest,
        `before size ${beforeSource.size} mtime ${beforeSource.mtime} digest ${beforeSource.digest}; after size ${afterSource.size} mtime ${afterSource.mtime} digest ${afterSource.digest}`
    )
    check(
        `${row.name}: the library's interface fingerprint is ${row.interface === 'changed' ? 'changed' : 'the same'}`,
        row.interface === 'changed'
            ? beforeRecord.record.interfaceFingerprint !== afterRecord.record.interfaceFingerprint
            : beforeRecord.record.interfaceFingerprint === afterRecord.record.interfaceFingerprint,
        `before ${beforeRecord.record.interfaceFingerprint}, after ${afterRecord.record.interfaceFingerprint}`
    )
    // The arrangement of the changed function is part of the dependent's interface too: the
    // function that calls it is no longer freely arrangeable, so the dependent's own interface
    // moves on the arrangement row and only there.
    const dependentInterfaceSame =
        targetBeforeRecord.record.interfaceFingerprint === targetAfterRecord.record.interfaceFingerprint
    check(
        `${row.name}: the dependent's own interface fingerprint is ${row.arrangement === 'changed' ? 'changed' : 'unchanged'}`,
        row.arrangement === 'changed' ? !dependentInterfaceSame : dependentInterfaceSame,
        `before ${targetBeforeRecord.record.interfaceFingerprint}, after ${targetAfterRecord.record.interfaceFingerprint}`
    )
    check(
        `${row.name}: the dependent's imports key is ${row.invalidates ? 'changed' : 'the same'}`,
        row.invalidates
            ? containerOf(targetBefore).fields.imports !== containerOf(targetAfter).fields.imports
            : containerOf(targetBefore).fields.imports === containerOf(targetAfter).fields.imports,
        `before ${containerOf(targetBefore).fields.imports}, after ${containerOf(targetAfter).fields.imports}`
    )
    if (row.arrangement === 'changed') {
        const beforeFlags = beforeRecord.record.effects.map((effect) => effect.freelyArranged).join(',')
        const afterFlags = afterRecord.record.effects.map((effect) => effect.freelyArranged).join(',')
        check(
            `${row.name}: the library's arrangement facts move with its interface`,
            beforeFlags === 'true' &&
                afterFlags !== beforeFlags &&
                afterFlags.split(',').every((flag) => flag === 'false'),
            `before ${beforeFlags}, after ${afterFlags}`
        )
    }
    if (row.indirect) {
        // The unit in the middle is itself imported by the unit under test: its interface did not
        // move, so the only thing the key of x can have seen is the interface of z, two imports
        // away. Its own imports key did move, since it imports z directly.
        const middleBeforeText = middleBefore
        const middleAfterText = cacheText(dir, 'y')
        check(
            `${row.name}: the unit in the middle keeps its interface while its imports key moves`,
            recordOf(middleBeforeText).record.interfaceFingerprint ===
                recordOf(middleAfterText).record.interfaceFingerprint &&
                containerOf(middleBeforeText).fields.imports !==
                    containerOf(middleAfterText).fields.imports,
            `interface ${recordOf(middleBeforeText).record.interfaceFingerprint} -> ${recordOf(middleAfterText).record.interfaceFingerprint}, imports ${containerOf(middleBeforeText).fields.imports} -> ${containerOf(middleAfterText).fields.imports}`
        )
    }

    const again = runIn(dir, ['--time-phases'])
    check(
        `${row.name}: the next run reads the post-change entries back and prints the same answer`,
        again.status === 0 &&
            again.stdout === row.after &&
            row.units.every((unit) => fateOf(again.stderr, unit) === 'cache.hit'),
        `exit ${again.status}, stdout ${JSON.stringify(again.stdout)}, rows ${describe(cacheRows(again.stderr))}`
    )
}

// The source key's third field, the content digest: the writer takes it while it writes, so that a
// source whose bytes stood still keeps its unit when only its time moved. The rows above move the
// bytes themselves; this block moves nothing but the time, then moves the bytes under the same
// size, so the two halves of section 4's first rule are told apart: a touch is a hit, a changed
// byte is a miss the digest reports as the content's move.
{
    const dir = path.join(work, 'touch')
    writeFiles(dir, { lib: LIB, mid: MID, main: MAIN })
    const libSource = path.join(dir, 'lib.cml')
    const midSource = path.join(dir, 'mid.cml')
    const sha256Of = (file) =>
        crypto.createHash('sha256').update(fs.readFileSync(file)).digest('hex')
    const cold = runIn(dir, ['--time-phases'])
    check(
        '源文件摘要：冷运行写下的容器带源文件内容的散列',
        cold.status === 0 &&
            cold.stdout === '12\n' &&
            containerOf(cacheText(dir, 'lib')).fields.digest === sha256Of(libSource) &&
            containerOf(cacheText(dir, 'mid')).fields.digest === sha256Of(midSource),
        `exit ${cold.status}, stdout ${JSON.stringify(cold.stdout)}, lib fields ${JSON.stringify(containerOf(cacheText(dir, 'lib')).fields)}`
    )

    const warm = runIn(dir, ['--time-phases'])
    check(
        '源文件摘要：热运行读回两单位',
        warm.status === 0 &&
            warm.stdout === '12\n' &&
            fateOf(warm.stderr, 'lib') === 'cache.hit' &&
            fateOf(warm.stderr, 'mid') === 'cache.hit',
        `exit ${warm.status}, stdout ${JSON.stringify(warm.stdout)}, rows ${describe(cacheRows(warm.stderr))}`
    )

    const beforeLib = cacheText(dir, 'lib')
    const beforeMid = cacheText(dir, 'mid')
    const statBefore = fs.statSync(libSource)
    const touched = new Date(Math.max(Date.now(), statBefore.mtimeMs) + 2000)
    fs.utimesSync(libSource, touched, touched)
    const touchedRun = runIn(dir, ['--time-phases'])
    check(
        '源文件摘要：只改时间戳（内容不变）：库与中间单位都命中，答案不变',
        touchedRun.status === 0 &&
            touchedRun.stdout === '12\n' &&
            fateOf(touchedRun.stderr, 'lib') === 'cache.hit' &&
            fateOf(touchedRun.stderr, 'mid') === 'cache.hit',
        `exit ${touchedRun.status}, stdout ${JSON.stringify(touchedRun.stdout)}, rows ${describe(cacheRows(touchedRun.stderr))}`
    )
    check(
        '源文件摘要：只改时间戳（内容不变）：两容器都不重写',
        cacheText(dir, 'lib') === beforeLib && cacheText(dir, 'mid') === beforeMid,
        `lib ${cacheText(dir, 'lib') === beforeLib}, mid ${cacheText(dir, 'mid') === beforeMid}`
    )

    const statTouched = fs.statSync(libSource)
    writeFiles(dir, { lib: LIB_BODY_CHANGED })
    const moved = new Date(Math.max(Date.now(), statTouched.mtimeMs) + 2000)
    fs.utimesSync(libSource, moved, moved)
    const changedRun = runIn(dir, ['--time-phases'])
    check(
        '源文件摘要：内容改了（大小不变）：库按内容不命中并重编，中间单位仍命中',
        changedRun.status === 0 &&
            changedRun.stdout === '13\n' &&
            rowsOf(changedRun.stderr, 'lib').some(
                (row) =>
                    row.name === 'cache.keymismatch' &&
                    row.detail.includes('the source content moved')
            ) &&
            fateOf(changedRun.stderr, 'mid') === 'cache.hit',
        `exit ${changedRun.status}, stdout ${JSON.stringify(changedRun.stdout)}, rows ${describe(cacheRows(changedRun.stderr))}`
    )
}

// A template's instance reports its positions relative to the template's declaration (units.cn.md
// 4.3), so its row is hashed by its raw source text (units.cn.md 4.2): a blank line added inside the
// body moves every line an instance reports. The library's template indexes out of range at run
// time, so both the library and the unit that built the instance are compiled and cached; a warm
// run reads both back and reports the fault at the same line. After the blank line is added, the
// library and the unit in between must both be compiled again, and the fault must be reported at
// the new line, the one a run with the cache off reports.
{
    const dir = path.join(work, 'template_position')
    const faultLib = `export func get::<T>(a: T[]) => T {
    return a[2]
}
`
    const shiftedLib = `export func get::<T>(a: T[]) => T {

    return a[2]
}
`
    const mid = `import { get } from lib

export func midv() => int {
    return get([1, 2])
}
`
    const main = `import { midv } from mid

func main() sync {
    println(midv())
}
`
    writeFiles(dir, { lib: faultLib, mid, main })
    const cold = runIn(dir, ['--time-phases'])
    check(
        '模板的实例在运行期故障：冷运行写出库与中间单位，位置在 lib.cml:2:13',
        cold.status !== 0 &&
            cold.stderr.includes('lib.cml:2:13') &&
            fateOf(cold.stderr, 'lib') === 'cache.miss' &&
            fateOf(cold.stderr, 'mid') === 'cache.miss',
        `exit ${cold.status}, stderr ${JSON.stringify(cold.stderr).slice(0, 600)}, rows ${describe(cacheRows(cold.stderr))}`
    )
    const warm = runIn(dir, ['--time-phases'])
    check(
        '模板的实例从缓存读回：库与中间单位都命中，故障位置仍正确',
        warm.status !== 0 &&
            warm.stderr.includes('lib.cml:2:13') &&
            fateOf(warm.stderr, 'lib') === 'cache.hit' &&
            fateOf(warm.stderr, 'mid') === 'cache.hit',
        `exit ${warm.status}, stderr ${JSON.stringify(warm.stderr).slice(0, 600)}, rows ${describe(cacheRows(warm.stderr))}`
    )

    const libSource = path.join(dir, 'lib.cml')
    const statBefore = fs.statSync(libSource)
    writeFiles(dir, { lib: shiftedLib })
    const stamp = new Date(Math.max(Date.now(), statBefore.mtimeMs) + 2000)
    fs.utimesSync(libSource, stamp, stamp)

    const shifted = runIn(dir, ['--time-phases'])
    check(
        '模板体里加一个空行：库与建过实例的单位都不再命中',
        shifted.status !== 0 &&
            fateOf(shifted.stderr, 'lib') !== 'cache.hit' &&
            fateOf(shifted.stderr, 'mid') === 'cache.keymismatch',
        `exit ${shifted.status}, rows ${describe(cacheRows(shifted.stderr))}`
    )
    check(
        '模板体里加一个空行后：导入方报告故障在新的一行 lib.cml:3:13',
        shifted.status !== 0 && shifted.stderr.includes('lib.cml:3:13'),
        `exit ${shifted.status}, stderr ${JSON.stringify(shifted.stderr).slice(0, 600)}`
    )
    const fresh = runIn(dir, ['--no-cache'])
    check(
        '模板体里加一个空行后：关缓存的同一运行报告同一位置',
        fresh.status !== 0 && fresh.stderr.includes('lib.cml:3:13'),
        `exit ${fresh.status}, stderr ${JSON.stringify(fresh.stderr).slice(0, 600)}`
    )
}

// A unit whose compile produced a warning is cached like any other, and the warning is part of what
// its container holds: the cold run prints the warning and writes the diagnostic's document into
// the record, a warm run that reads the unit back prints the very same text again (the stderr of a
// run with the cache off, byte for byte), and a run that removes the warning from the library
// refuses the old entry and prints none. So the warning a run shows never tells a cached run from a
// fresh compile.
{
    const dir = path.join(work, 'warning')
    const warnLib = `export func libv(x: int) => int {
    var y = x
    let kept = y
    y = x + 1
    return kept
}
`
    const quietLib = `export func libv(x: int) => int {
    return x + 1
}
`
    writeFiles(dir, { lib: warnLib, mid: MID, main: MAIN })

    const cold = runIn(dir)
    check(
        '带警告的单位写缓存：冷运行报出那条警告，结果照常',
        cold.status === 0 && cold.stdout === '11\n' && cold.stderr.includes('warning['),
        `exit ${cold.status}, stdout ${JSON.stringify(cold.stdout)}, stderr ${JSON.stringify(cold.stderr)}`
    )
    const libRecord = fs.existsSync(cacheFileOf(dir, 'lib'))
        ? recordOf(cacheText(dir, 'lib')).record
        : null
    check(
        '带警告的单位写缓存：记录里存着那条警告的文档，不是容器之外的一句字',
        libRecord !== null &&
            Array.isArray(libRecord.warnings) &&
            libRecord.warnings.length > 0 &&
            libRecord.warnings[0].startsWith('{') &&
            libRecord.warnings[0].includes('UnusedAssignedValue'),
        `record ${JSON.stringify(libRecord).slice(0, 400)}`
    )

    const warm = runIn(dir)
    check(
        '带警告的单位热命中：重放的警告与冷编译逐字相同',
        warm.status === 0 && warm.stdout === cold.stdout && warm.stderr === cold.stderr,
        `exit ${warm.status}, stdout ${JSON.stringify(warm.stdout)}, stderr ${JSON.stringify(warm.stderr)}`
    )
    const phrased = runIn(dir, ['--time-phases'])
    check(
        '带警告的单位热命中：lib 与 mid 都读回缓存',
        phrased.status === 0 &&
            fateOf(phrased.stderr, 'lib') === 'cache.hit' &&
            fateOf(phrased.stderr, 'mid') === 'cache.hit',
        `rows ${describe(cacheRows(phrased.stderr))}`
    )
    const uncached = runIn(dir, ['--no-cache'])
    check(
        '带警告的单位关缓存：与命中重放的诊断一字不差',
        uncached.status === 0 &&
            uncached.stdout === cold.stdout &&
            uncached.stderr === cold.stderr,
        `exit ${uncached.status}, stdout ${JSON.stringify(uncached.stdout)}, stderr ${JSON.stringify(uncached.stderr)}`
    )

    const libSource = path.join(dir, 'lib.cml')
    const statBefore = fs.statSync(libSource)
    writeFiles(dir, { lib: quietLib })
    const stamp = new Date(Math.max(Date.now(), statBefore.mtimeMs) + 2000)
    fs.utimesSync(libSource, stamp, stamp)

    const changed = runIn(dir, ['--time-phases'])
    check(
        '改掉警告：库重新编译，警告不再出现，中间单位的缓存仍被读回',
        changed.status === 0 &&
            changed.stdout === '12\n' &&
            fateOf(changed.stderr, 'lib') !== 'cache.hit' &&
            fateOf(changed.stderr, 'mid') === 'cache.hit' &&
            !changed.stderr.includes('warning['),
        `exit ${changed.status}, stdout ${JSON.stringify(changed.stdout)}, rows ${describe(cacheRows(changed.stderr))}`
    )
    const again = runIn(dir)
    check(
        '改掉警告后的下一次运行：旧警告不再重放，结果与新体一致',
        again.status === 0 && again.stdout === '12\n' && again.stderr === '',
        `exit ${again.status}, stdout ${JSON.stringify(again.stdout)}, stderr ${JSON.stringify(again.stderr)}`
    )
    const settled = runIn(dir, ['--time-phases'])
    check(
        '改掉警告后的缓存条目被下一次运行读回，记录里不再有警告',
        settled.status === 0 &&
            fateOf(settled.stderr, 'lib') === 'cache.hit' &&
            !settled.stderr.includes('warning[') &&
            recordOf(cacheText(dir, 'lib')).record.warnings.length === 0,
        `rows ${describe(cacheRows(settled.stderr))}, record ${JSON.stringify(recordOf(cacheText(dir, 'lib')).record).slice(0, 300)}`
    )
}

// The other side of the result-alias rule: an array carries an identity, so where a body's array
// result comes from is a fact of the library's interface -- the parameter the body handed back,
// or a new array it made. A library function returning its parameter is changed to one returning
// a new array (same signature, same `pure`): the library is rebuilt from its source, and the middle
// unit's entry, which read the old arrangement facts, is refused (`cache.keymismatch`) and rebuilt
// rather than read back, so the answer follows the new body. A scalar return would answer fresh
// both ways (`ResultAlias::Fresh`: a value without identity) and leave the middle unit's entry in
// place; an array does not.
{
    const dir = path.join(work, 'alias_array')
    const keepLib = `export func libv(xs: int[]) => int[] pure {
    return xs
}
`
    const newLib = `export func libv(xs: int[]) => int[] pure {
    return [1, 2]
}
`
    const ARR_MID = `import { libv } from lib

export func midv(xs: int[]) => int[] pure {
    return libv(xs)
}
`
    const ARR_MAIN = `import { midv } from mid

func main() sync {
    let ys = midv([7, 8])
    println(ys[0])
    println(ys[1])
}
`
    writeFiles(dir, { lib: keepLib, mid: ARR_MID, main: ARR_MAIN })
    const cold = runIn(dir)
    check(
        '数组返回值：冷运行写出库与中间单位，答案跟着传入的数组',
        cold.status === 0 && cold.stdout === '7\n8\n',
        `exit ${cold.status}, stdout ${JSON.stringify(cold.stdout)}, stderr ${JSON.stringify(cold.stderr.split('\n').slice(-3))}`
    )
    const warm = runIn(dir, ['--time-phases'])
    check(
        '数组返回值：冷后的热运行 lib 与 mid 都命中',
        warm.status === 0 &&
            warm.stdout === '7\n8\n' &&
            fateOf(warm.stderr, 'lib') === 'cache.hit' &&
            fateOf(warm.stderr, 'mid') === 'cache.hit',
        `exit ${warm.status}, stdout ${JSON.stringify(warm.stdout)}, rows ${describe(cacheRows(warm.stderr))}`
    )

    const libSource = path.join(dir, 'lib.cml')
    const statBefore = fs.statSync(libSource)
    writeFiles(dir, { lib: newLib })
    const stamp = new Date(Math.max(Date.now(), statBefore.mtimeMs) + 2000)
    fs.utimesSync(libSource, stamp, stamp)

    const changed = runIn(dir, ['--time-phases'])
    check(
        '返回数组的函数改成返回新数组：lib 重编，mid 的条目按排布事实被拒（cache.keymismatch），答案随新体',
        changed.status === 0 &&
            changed.stdout === '1\n2\n' &&
            fateOf(changed.stderr, 'lib') !== 'cache.hit' &&
            fateOf(changed.stderr, 'mid') === 'cache.keymismatch',
        `exit ${changed.status}, stdout ${JSON.stringify(changed.stdout)}, rows ${describe(cacheRows(changed.stderr))}`
    )
}

// A unit that declares no function graph -- a module of declarations only, here a type alias and a
// top-level value -- is an ordinary unit: its body carries no graph and the hit builds nothing of it,
// but its declarations are what the cache holds and the next run reads it back. The record says the
// unit holds no function graph, and the value it exports is built from the declaration on the hit.
{
    const dir = path.join(work, 'declarations_only')
    writeFiles(dir, {
        lib: 'export type Mark = int\n\nexport let base: int = 7\n',
        main: 'import { base } from lib\n\nfunc main() sync {\n    println(base + 1)\n}\n',
    })
    const cold = runIn(dir, ['--time-phases'])
    const coldRecord = fs.existsSync(cacheFileOf(dir, 'lib'))
        ? recordOf(cacheText(dir, 'lib')).record
        : null
    check(
        '没有函数图的单位（只有声明）也写缓存：容器写出，记录说它没有函数图',
        cold.status === 0 &&
            cold.stdout === '8\n' &&
            coldRecord !== null &&
            coldRecord.functionGraphs === 0,
        `exit ${cold.status}, stdout ${JSON.stringify(cold.stdout)}, record ${JSON.stringify(coldRecord)}, rows ${describe(cacheRows(cold.stderr))}`
    )
    const warm = runIn(dir, ['--time-phases'])
    check(
        '没有函数图的单位：热运行命中，输出不变',
        warm.status === 0 && warm.stdout === '8\n' && fateOf(warm.stderr, 'lib') === 'cache.hit',
        `exit ${warm.status}, stdout ${JSON.stringify(warm.stdout)}, rows ${describe(cacheRows(warm.stderr))}`
    )
}

// ---- A library function that writes a lambda: the unit is cached with its nested graph ----
//
// The library function holds a nested graph -- the lambda it writes, which captures nothing and so
// the unit body carries it with the graph that writes it. The cold run compiles the library from
// source and writes its container; the warm run reads the body back and prints the answer from the
// cached graphs. A change to a constant inside the lambda moves the library's source key: the
// library misses and is written again, while the unit in between keeps its entry and the answer
// follows the new source.

const NESTED_LIB = `export func add_shift(x: int, k: int) => int {
    let f = func (v: int) => int { v * 2 }
    return f(x) + k
}
`
const NESTED_LIB_CHANGED = `export func add_shift(x: int, k: int) => int {
    let f = func (v: int) => int { v * 3 }
    return f(x) + k
}
`
const NESTED_MID = `import { add_shift } from lib

export func twice(x: int) => int {
    return add_shift(x, 1) + add_shift(x, 2)
}
`
const NESTED_MAIN = `import { twice } from mid

func main() sync {
    println(twice(10))
}
`

{
    const dir = path.join(work, 'nested')
    writeFiles(dir, { lib: NESTED_LIB, mid: NESTED_MID, main: NESTED_MAIN })
    const cold = runIn(dir, ['--time-phases'])
    check(
        '库里函数写 lambda（嵌套图）：冷运行从源编、答案对，lib 与 mid 都 miss 并写出各自的容器',
        cold.status === 0 &&
            cold.stdout === '43\n' &&
            fateOf(cold.stderr, 'lib') === 'cache.miss' &&
            fateOf(cold.stderr, 'mid') === 'cache.miss' &&
            fs.existsSync(cacheFileOf(dir, 'lib')) &&
            fs.existsSync(cacheFileOf(dir, 'mid')),
        `exit ${cold.status}, stdout ${JSON.stringify(cold.stdout)}, rows ${describe(rowsOf(cold.stderr, 'lib'))}`
    )
    const warm = runIn(dir, ['--time-phases'])
    check(
        '嵌套图单位的热运行：lib 与 mid 都命中，lib 不再开 gir 行，答案不变',
        warm.status === 0 &&
            warm.stdout === '43\n' &&
            fateOf(warm.stderr, 'lib') === 'cache.hit' &&
            fateOf(warm.stderr, 'mid') === 'cache.hit' &&
            !phaseRows(warm.stderr).some((row) => row.name === 'gir' && row.detail === 'lib'),
        `exit ${warm.status}, stdout ${JSON.stringify(warm.stdout)}, rows ${describe(cacheRows(warm.stderr))}`
    )
    const off = runIn(dir, ['--no-cache'])
    check(
        '嵌套图单位关缓存：输出 43、无诊断',
        off.status === 0 && off.stdout === '43\n' && off.stderr === '',
        `exit ${off.status}, stdout ${JSON.stringify(off.stdout)}, stderr ${JSON.stringify(off.stderr)}`
    )

    // Change a constant inside the lambda: the library's declared function signature and its
    // arrangement facts stand still, so the middle unit's entry is kept; the library's own entry
    // is refused because its source time moved (the container exists, so the row is
    // `cache.keymismatch`), the library is written from the new source, and the answer moves.
    const libSource = path.join(dir, 'lib.cml')
    const statBefore = fs.statSync(libSource)
    writeFiles(dir, { lib: NESTED_LIB_CHANGED })
    const stamp = new Date(Math.max(Date.now(), statBefore.mtimeMs) + 2000)
    fs.utimesSync(libSource, stamp, stamp)
    const changed = runIn(dir, ['--time-phases'])
    check(
        '改 lambda 体里的常量：mid 仍命中（接口没动），lib 旧条目按源时间被拒（keymismatch）并重写容器、回答新源（63）',
        changed.status === 0 &&
            changed.stdout === '63\n' &&
            fateOf(changed.stderr, 'mid') === 'cache.hit' &&
            fateOf(changed.stderr, 'lib') === 'cache.keymismatch' &&
            fs.existsSync(cacheFileOf(dir, 'lib')),
        `exit ${changed.status}, stdout ${JSON.stringify(changed.stdout)}, rows ${describe(cacheRows(changed.stderr))}`
    )
    const offChanged = runIn(dir, ['--no-cache'])
    check(
        '改进 lambda 体后关缓存：输出逐字同（63），无诊断',
        offChanged.status === 0 && offChanged.stdout === '63\n' && offChanged.stderr === '',
        `exit ${offChanged.status}, stdout ${JSON.stringify(offChanged.stdout)}, stderr ${JSON.stringify(offChanged.stderr)}`
    )
}

// ---- The units that declare rules: the record carries their rules by identity and a hit holds their entries ----
//
// A rule is written down by the module that declares it and the name declared in that module, its
// operand count and the operator head URIs its declaration resolved to -- never by the entry of the
// rule table of the program that registered it, since another program numbers its rules otherwise.
// The cold run compiles the rule-declaring units from source and writes a record that lists their
// rules; the warm run reads those records back, and the declarations register each unit's rules,
// with their heads, in the rule table of the run without building a body. A unit whose graph
// holds a nested graph is written with the graphs it writes inside it, and one whose static area
// holds a function-typed constant is written with that constant in its block;
// `rulesets.probe_missing` holds both and hits. `rulesets.transpose` and `rulesets.vmap` hold a
// function value of `prelude::range_count`, a graph of another unit, and the value is written by
// its environment-table key and made again in the warm run, so they hit too. `opt` hits as well:
// the anonymous lambda templates of its `Graph[]` literals hold empty Graph slots, written as tag
// 0 before the slot's type is read (units.cn.md section 3.1). `rulesets.probe_batch` is the
// fixture that writes a wrong rule on purpose: its unit is in error, is never cached, and is not
// a defect.

const RULES_MAIN = `import opt
import rules
import rulesets.int8
import rulesets.jvp
import rulesets.probe_missing
import rulesets.transpose
import rulesets.vmap

func main() sync {
    println(1)
}
`
const RULE_UNITS = [
    'opt',
    'rules',
    'rulesets.int8',
    'rulesets.jvp',
    'rulesets.probe_missing',
    'rulesets.transpose',
    'rulesets.vmap',
]
// The rule-declaring units imported here whose body the cache carries: the cold run writes its
// container and the warm run reads it back. `rulesets.transpose` and `rulesets.vmap` are among
// them now: a function value naming `prelude::range_count` is written by its environment-table
// key and made again in the warm run. `opt` is among them too: its `Graph[]` literal templates
// hold empty Graph slots, written as tag 0 before the slot's type is read.
const HIT_RULE_UNITS = [
    'opt',
    'rules',
    'rulesets.int8',
    'rulesets.jvp',
    'rulesets.probe_missing',
    'rulesets.transpose',
    'rulesets.vmap',
]

const rulesDir = path.join(work, 'rules-units')
const rulesCache = path.join(work, 'rules-units-cache')
const rulesEntry = path.join(rulesDir, 'main.cml')
const CACHED_ARGS = ['--cache-dir', rulesCache, '--cache-root-only']
writeFiles(rulesDir, { main: RULES_MAIN })

/**
 * The cache answer a run recorded for one unit; its detail is the bare name or the name with a
 * reason. A pending row read is a phase of the same unit recorded ahead of the hit row and is not
 * the answer (see `fateOf`).
 */
function rowOfUnit(stderr, unit) {
    return cacheRows(stderr).find(
        (one) =>
            !one.name.startsWith('cache.pending') &&
            (one.detail === unit || one.detail.startsWith(`${unit} (`))
    )
}

function fateLine(stderr) {
    return RULE_UNITS.map((unit) => {
        const row = rowOfUnit(stderr, unit)
        return row === undefined ? `${unit}=no row` : `${unit}=${row.name}(${row.detail})`
    }).join(', ')
}

/** The containers a run wrote for one unit under the cache root; a unit's file is named by its module stem. */
function containersOf(cacheDir, unit) {
    if (!fs.existsSync(cacheDir)) return []
    const stem = unit.slice(unit.lastIndexOf('.') + 1)
    return fs
        .readdirSync(cacheDir)
        .filter((name) => name.startsWith(`${stem}-`) && name.endsWith('.cmc'))
}

/** The rule rows of a unit's record, read the way the reader reads them. */
function ruleRowsOfRecord(cacheDir, unit) {
    const names = containersOf(cacheDir, unit)
    if (names.length !== 1) return []
    return parseRecord(readContainer(fs.readFileSync(path.join(cacheDir, names[0]))).record).rules
}

const coldRules = spawnSync(camel, [...CACHED_ARGS, '--time-phases', rulesEntry, 'std::nvm'], {
    cwd: rulesDir,
    encoding: 'utf-8',
    env: { ...process.env, CAMEL_HOME: home },
    timeout: 180000,
})
check(
    'a cold run of a program that imports the units declaring rules compiles and answers',
    coldRules.status === 0 && coldRules.stdout.trim() === '1',
    `exit ${coldRules.status}, stdout ${JSON.stringify(coldRules.stdout)}, stderr ${JSON.stringify(coldRules.stderr).slice(-1500)}`
)
check(
    'a cold run records a miss for every unit declaring rules and no rule reason for any of them',
    RULE_UNITS.every((unit) => {
        const cold = rowOfUnit(coldRules.stderr, unit)
        return (
            cold !== undefined &&
            cold.name === 'cache.miss' &&
            cold.detail.includes('no cache file')
        )
    }),
    fateLine(coldRules.stderr)
)
check(
    'a cold run writes the container of every rule-declaring unit whose body the cache carries, the unit that holds a nested graph and a function-typed constant and the unit whose Graph[] literal templates hold empty Graph slots included',
    HIT_RULE_UNITS.every((unit) => containersOf(rulesCache, unit).length === 1),
    HIT_RULE_UNITS.map((unit) => `${unit}=${containersOf(rulesCache, unit).length}`).join(', ')
)
const warmRules = spawnSync(camel, [...CACHED_ARGS, '--time-phases', rulesEntry, 'std::nvm'], {
    cwd: rulesDir,
    encoding: 'utf-8',
    env: { ...process.env, CAMEL_HOME: home },
    timeout: 180000,
})
check(
    'the warm run takes the rule-declaring units whose bodies it wrote back as hits and builds no body of theirs',
    warmRules.status === 0 &&
        warmRules.stdout.trim() === '1' &&
        HIT_RULE_UNITS.every((unit) => {
            const warm = rowOfUnit(warmRules.stderr, unit)
            const built = phaseRows(warmRules.stderr).some(
                (row) => row.name === 'gir' && row.detail === unit
            )
            return warm !== undefined && warm.name === 'cache.hit' && !built
        }),
    `exit ${warmRules.status}, stdout ${JSON.stringify(warmRules.stdout)}, warm ${fateLine(warmRules.stderr)}`
)
// `rulesets.probe_missing` is the unit whose static area holds function-typed constants and whose
// graphs write lambdas: it is written and hit now, not compiled from source. `rulesets.transpose`
// and `rulesets.vmap` hold a function value of another unit's graph and hit too. `opt` hits as
// well: its anonymous lambda templates hold empty Graph slots, written as tag 0 before the slot's
// type is read.
check(
    'rulesets.probe_missing：静态函数型常量与嵌套图都不再拦住写入，冷写容器、热运行命中；rulesets.transpose、rulesets.vmap：跨单位函数值按名写读，也命中；opt：Graph[] 字面量模板里的空 Graph 槽先于类型读、也命中',
    ['rulesets.probe_missing', 'opt', 'rulesets.transpose', 'rulesets.vmap'].every((unit) => {
        const cold = rowOfUnit(coldRules.stderr, unit)
        const warm = rowOfUnit(warmRules.stderr, unit)
        return (
            cold !== undefined &&
            cold.name === 'cache.miss' &&
            containersOf(rulesCache, unit).length === 1 &&
            warm !== undefined &&
            warm.name === 'cache.hit'
        )
    }),
    ['rulesets.probe_missing', 'opt', 'rulesets.transpose', 'rulesets.vmap']
        .map((unit) => {
            const rows = rowsOf(warmRules.stderr, unit)
            return `${unit}: cold ${rowOfUnit(coldRules.stderr, unit)?.name ?? 'no row'}, warm ${describe(rows)}, containers ${containersOf(rulesCache, unit).length}`
        })
        .join('; ')
)
check(
    'no unit declaring rules misses for a rule reason in the warm run',
    RULE_UNITS.every((unit) => {
        const rows = rowsOf(warmRules.stderr, unit)
        return (
            rows.length > 0 &&
            rows.every(
                (row) =>
                    !/declares the rule|registers the rule|rule identifier|rule set/.test(row.detail)
            )
        )
    }),
    `warm ${fateLine(warmRules.stderr)}`
)
const int8RuleRows = ruleRowsOfRecord(rulesCache, 'rulesets.int8')
const rulesUnitRows = ruleRowsOfRecord(rulesCache, 'rules')
check(
    'the records of rules and rulesets.int8 list their rules by the module and the name each module declares, with the operand count and the operator head URIs',
    int8RuleRows.length === 1 &&
        int8RuleRows[0].name === 'matmul_int8' &&
        rulesUnitRows.length > 1 &&
        rulesUnitRows.some((row) => row.name === 'mul_one') &&
        [...int8RuleRows, ...rulesUnitRows].every(
            (row) =>
                row.module.length > 0 &&
                row.name.length > 0 &&
                typeof row.operatorHead === 'boolean' &&
                Number.isInteger(row.arity) &&
                row.operatorUris.length >= 1 &&
                row.operatorUris.every((uri) => uri.length > 0)
        ),
    `int8 rows ${JSON.stringify(int8RuleRows)}, rules rows ${JSON.stringify(rulesUnitRows)}`
)

// What the index holds is asked through the pass a reader lists it with: a cold run and the run
// after it answer the same listing, item for item -- the rule-declaring units are built on the cold
// run, read back as hits on the warm run with their rules registered again from the same
// declarations, and the other units come from the cache.
function listingRun() {
    return spawnSync(camel, [...CACHED_ARGS, '--time-phases', rulesEntry, 'std::rulesets', 'std::nvm'], {
        cwd: rulesDir,
        encoding: 'utf-8',
        env: { ...process.env, CAMEL_HOME: home },
        timeout: 180000,
    })
}
fs.rmSync(rulesCache, { recursive: true, force: true })
const listingCold = listingRun()
const listingWarm = listingRun()
function firstDifference(left, right) {
    if (left === right) return 'identical'
    const a = left.split('\n')
    const b = right.split('\n')
    let at = 0
    while (at < a.length && at < b.length && a[at] === b[at]) at += 1
    // The listing is a list of entries: a reader wants the entries that moved, not only the byte.
    const shown = []
    for (let line = at; line < Math.min(at + 8, Math.max(a.length, b.length)); line += 1) {
        shown.push(`line ${line + 1}: ${JSON.stringify(a[line] ?? null)} vs ${JSON.stringify(b[line] ?? null)}`)
    }
    return `lines ${a.length}/${b.length}, first differ at line ${at + 1}: ${shown.join(' | ')}`
}
check(
    'a cold run and a warm run answer the rulesets listing with the same text',
    listingCold.status === 0 &&
        listingWarm.status === 0 &&
        listingCold.stdout.length > 0 &&
        listingCold.stdout === listingWarm.stdout,
    `exit ${listingCold.status}/${listingWarm.status}, stdout lengths ${listingCold.stdout.length}/${listingWarm.stdout.length}, ${firstDifference(listingCold.stdout, listingWarm.stdout)}, rows ${fateLine(listingWarm.stderr)}`
)
const listingRules = rowOfUnit(listingWarm.stderr, 'rules')
check(
    'the warm run that answers the rulesets listing takes the unit rules back as a hit and builds no body of it',
    listingWarm.status === 0 &&
        listingRules !== undefined &&
        listingRules.name === 'cache.hit' &&
        !phaseRows(listingWarm.stderr).some((row) => row.name === 'gir' && row.detail === 'rules'),
    fateLine(listingWarm.stderr)
)

// A unit with no declarations is a record like any other: its catalogue is empty and its body holds
// no graph. The reader declares it from its record before its source is read (units.cn.md 4.3), so
// a warm run opens no parse, construction-tree or declaration row for it and prints what a run with
// the cache off prints.
{
    const dir = path.join(work, 'empty-unit')
    writeFiles(dir, {
        lib: '// a library with no declaration\n',
        main: 'import lib\n\nfunc main() sync {\n    println(7)\n}\n',
    })
    const cold = runIn(dir, ['--time-phases'])
    const coldLib = phaseRows(cold.stderr).filter((row) => row.detail === 'lib')
    check(
        '空单位：冷运行读其源并写出记录',
        cold.status === 0 &&
            cold.stdout === '7\n' &&
            fateOf(cold.stderr, 'lib') === 'cache.miss' &&
            coldLib.some((row) => row.name === 'parse'),
        `exit ${cold.status}, stdout ${JSON.stringify(cold.stdout)}, rows ${describe(coldLib)}`
    )
    const warm = runIn(dir, ['--time-phases'])
    const warmLib = phaseRows(warm.stderr).filter((row) => row.detail === 'lib')
    check(
        '空单位：热运行从记录声明，不开 parse/gct/declare 行，命中且输出相同',
        warm.status === 0 &&
            warm.stdout === cold.stdout &&
            fateOf(warm.stderr, 'lib') === 'cache.hit' &&
            !warmLib.some((row) => row.name === 'parse' || row.name === 'gct' || row.name === 'declare'),
        `exit ${warm.status}, stdout ${JSON.stringify(warm.stdout)}, rows ${describe(warmLib)}`
    )
    const uncached = runIn(dir, ['--no-cache'])
    check(
        '空单位：关缓存的运行与命中输出、退出码相同',
        uncached.status === warm.status && uncached.stdout === warm.stdout,
        `exit ${uncached.status}, stdout ${JSON.stringify(uncached.stdout)}`
    )
}

// The fixture that writes a wrong rule on purpose: its unit is in error, so it is never cached and
// never answered from a cache; it opens no card.
const batchDir = path.join(work, 'probe-batch')
const batchCache = path.join(work, 'probe-batch-cache')
writeFiles(batchDir, { main: 'import rulesets.probe_batch\n\nfunc main() sync {\n    println(1)\n}\n' })
function batchRun() {
    return spawnSync(
        camel,
        ['--cache-dir', batchCache, '--cache-root-only', '--time-phases', path.join(batchDir, 'main.cml'), 'std::nvm'],
        {
            cwd: batchDir,
            encoding: 'utf-8',
            env: { ...process.env, CAMEL_HOME: home },
            timeout: 120000,
        }
    )
}
const batchCold = batchRun()
const batchWarm = batchRun()
const batchRows = (stderr) =>
    cacheRows(stderr)
        .filter((one) => one.detail === 'rulesets.probe_batch' || one.detail.startsWith('rulesets.probe_batch ('))
        .map((one) => `${one.name}(${one.detail})`)
        .join(', ')
check(
    'a unit that writes a wrong rule is in error and is not cached in either run',
    batchCold.status !== 0 &&
        batchWarm.status !== 0 &&
        cacheRows(batchCold.stderr).some((one) => one.name === 'cache.miss') &&
        cacheRows(batchWarm.stderr).some((one) => one.name === 'cache.miss') &&
        !cacheRows(batchCold.stderr).some((one) => one.name === 'cache.hit' && one.detail === 'rulesets.probe_batch') &&
        !cacheRows(batchWarm.stderr).some((one) => one.name === 'cache.hit' && one.detail === 'rulesets.probe_batch'),
    `exit ${batchCold.status}/${batchWarm.status}, cold ${batchRows(batchCold.stderr)}, warm ${batchRows(batchWarm.stderr)}`
)

// A module that declares a tag and a function beside it, and a program that imports the module
// and uses both: the cold run compiles the module and misses it, the warm run reads its body back
// as a hit and still resolves the tag and calls the function. The record carries the tag
// declaration, and the warm run declares the tag from the source it reads for the function's
// declaration: the body comes from the record, the declaration from the source.
const TAG_MODULE = `export tag marked on func

export func markedv(x: int) => int {
    return x + 1
}
`
const TAG_MAIN = `import marked

#marked::marked
func tagged(x: int) => int {
    return x + 1
}

func main() sync {
    println(marked::markedv(41))
    println(tagged(1))
}
`
const tagDir = path.join(work, 'tag_and_function')
writeFiles(tagDir, { marked: TAG_MODULE, main: TAG_MAIN })
const tagCold = runIn(tagDir, ['--time-phases'])
check(
    'a module declaring a tag and a function: cold run prints 42 and 2 and misses the module',
    tagCold.status === 0 &&
        tagCold.stdout === '42\n2\n' &&
        fateOf(tagCold.stderr, 'marked') === 'cache.miss' &&
        !tagCold.stderr.includes('TagUndeclared'),
    `exit ${tagCold.status}, stdout ${JSON.stringify(tagCold.stdout)}, rows ${describe(cacheRows(tagCold.stderr))}, stderr ${JSON.stringify(tagCold.stderr).slice(-600)}`
)
const tagWarm = runIn(tagDir, ['--time-phases'])
check(
    'a module declaring a tag and a function: warm run reads the module back and still prints 42 and 2',
    tagWarm.status === 0 &&
        tagWarm.stdout === '42\n2\n' &&
        fateOf(tagWarm.stderr, 'marked') === 'cache.hit' &&
        !tagWarm.stderr.includes('TagUndeclared'),
    `exit ${tagWarm.status}, stdout ${JSON.stringify(tagWarm.stdout)}, rows ${describe(cacheRows(tagWarm.stderr))}, stderr ${JSON.stringify(tagWarm.stderr).slice(-600)}`
)
const tagRecord =
    fs.existsSync(cacheFileOf(tagDir, 'marked')) ? recordOf(cacheText(tagDir, 'marked')) : null
check(
    'a module declaring a tag and a function writes a record that carries its bodies',
    tagRecord !== null && tagRecord.record.hasBody === true,
    `record ${JSON.stringify(tagRecord?.record?.hasBody)}`
)
const tagRecordRows =
    tagRecord === null ? [] : parseRecord(readContainer(cacheText(tagDir, 'marked')).record).tags
check(
    'a module declaring a tag and a function writes the tag declaration into its record',
    tagRecordRows.length === 1,
    `tag rows ${JSON.stringify(tagRecordRows)}`
)

// A module whose declarations are tags alone: the tag of a function declaration and a
// parameterized tag of nodes. Its record carries both tag declarations and no function graph. The
// warm run declares the module from its rows: the two slices are parsed and declared (parse, gct
// and declare rows name the unit's slices), every declaration the record lists comes from the rows
// (`decls=2/2`), and its source is not read as a whole. The tags resolve as the cold run resolved
// them, and the parameterized tag's argument is checked against the type the record carried. A
// module that lost either tag would read as a declaration with no tag (the tag would be undeclared
// at its use), so the printed answer and the rows are the check.
const TAG_ONLY_MODULE = `export tag marked on func
export tag stepped(n: int) on nodes
`
const TAG_ONLY_MAIN = `import tagsonly

#tagsonly::marked
func picked(x: int) => int {
    return x + 1
}

func main() sync {
    var acc = 0
    #tagsonly::stepped(3)
    {
        acc = acc + 1
    }
    println(picked(41))
    println(acc)
}
`
const onlyDir = path.join(work, 'tag_only')
writeFiles(onlyDir, { tagsonly: TAG_ONLY_MODULE, main: TAG_ONLY_MAIN })
const onlyWarmRows = (stderr) =>
    phaseRows(stderr).filter(
        (row) => row.detail === 'tagsonly' || row.detail.startsWith('tagsonly ')
    )
const onlyTagRows = (dir) => {
    if (!fs.existsSync(cacheFileOf(dir, 'tagsonly'))) return []
    return parseRecord(readContainer(cacheText(dir, 'tagsonly')).record).tags
}
const onlyCold = runIn(onlyDir, ['--time-phases'])
const onlyColdRecord = fs.existsSync(cacheFileOf(onlyDir, 'tagsonly'))
    ? recordOf(cacheText(onlyDir, 'tagsonly'))
    : null
check(
    'a module declaring tags alone: cold run writes the record with both tag rows and no function graph',
    onlyCold.status === 0 &&
        onlyCold.stdout === '42\n1\n' &&
        onlyColdRecord !== null &&
        onlyColdRecord.record.functionGraphs === 0 &&
        onlyTagRows(onlyDir).length === 2,
    `exit ${onlyCold.status}, stdout ${JSON.stringify(onlyCold.stdout)}, record ${JSON.stringify(onlyColdRecord?.record)}, tag rows ${JSON.stringify(onlyTagRows(onlyDir))}, rows ${describe(cacheRows(onlyCold.stderr))}, stderr ${JSON.stringify(onlyCold.stderr).slice(-600)}`
)
const onlyWarm = runIn(onlyDir, ['--time-phases'])
check(
    'a module declaring tags alone: warm run declares it from its rows and resolves both tags again',
    onlyWarm.status === 0 &&
        onlyWarm.stdout === '42\n1\n' &&
        fateOf(onlyWarm.stderr, 'tagsonly') === 'cache.hit' &&
        onlyWarmRows(onlyWarm.stderr).some(
            (row) => row.name === 'cache.hit' && row.detail === 'tagsonly (decls=2/2)'
        ) &&
        !onlyWarm.stderr.includes('TagUndeclared'),
    `exit ${onlyWarm.status}, stdout ${JSON.stringify(onlyWarm.stdout)}, rows ${describe(onlyWarmRows(onlyWarm.stderr))}, stderr ${JSON.stringify(onlyWarm.stderr).slice(-600)}`
)

// The ambient prelude's operator declarations that state their facts -- the built-in operator
// they name, the signature with its resources and the call form -- are read back as facts:
// nothing of them is parsed or lowered, their rules are made from the facts, and the rows the
// interface lists are the rows the record wrote. The rows the read parses and the rows the
// record lists are the hit row's `decls=K/M`: M the rows stating a name, F the single-name skip
// operator rows that state their facts (the rows the reader takes as facts), K = M - F. A row's
// signature is decoded the first time a rule made from it is asked its signature, once per row.
// The prelude's own declarations are type-checked on every read -- its `when` conditions and
// parameter defaults are resolved then -- cold against the declarations parsed from its source
// and warm against the record's rows; the sites of that check take their candidates from the
// declarations, and in the warm run from the facts that stand for them. A warm run therefore
// decodes the facts the prelude's declarations name, the same set of candidates the cold run
// reads from its declarations (the two runs' `typecheck.overload.candidates` agree), and a
// program's own call adds no candidate beyond the prelude's declaration check: a program whose
// only operator is `+` decodes no more than a program calling none, `+`'s sixteen rules being
// among the facts the prelude's declarations read (103 of the 412 rows of this prelude, the
// operator groups its conditions and defaults name). The number of decodes is the report's
// `cache.claims.decoded` counter.
const factDir = path.join(work, 'prelude_facts')
const EMPTY_MAIN = `func main() sync {
}
`
const ADD_MAIN = `func main() sync {
    var x = 1 + 2
}
`
const reportOf = (stderr) => {
    const at = stderr.indexOf('{"schema":1,')
    if (at < 0) return null
    try {
        return JSON.parse(stderr.slice(at))
    } catch {
        return null
    }
}
const decodedCount = (stderr) => (reportOf(stderr)?.counters ?? {})['cache.claims.decoded'] ?? 0
/** The candidates the checker fitted, the reading the cold and warm runs must agree on. */
const overloadCandidates = (stderr) =>
    (reportOf(stderr)?.counters ?? {})['typecheck.overload.candidates'] ?? 0
/** The prelude's record rows as the run wrote them: all rows, the rows it states as facts, and those of `+`. */
const preludeRows = (dir) => {
    // The prelude is the install's own module: with no cache root its record is written beside
    // its source, and with one it is written under that root by the same name of a hash.
    const beside = path.join(home, 'stdlib', '__cmc__')
    const under = path.join(dir, '__cmc__')
    const cacheDir = [under, beside].find(
        (one) =>
            fs.existsSync(one) &&
            fs.readdirSync(one).some((name) => name.startsWith('prelude') && name.endsWith('.cmc'))
    )
    if (cacheDir === undefined) return null
    const file = fs.readdirSync(cacheDir).find((name) => name.startsWith('prelude') && name.endsWith('.cmc'))
    if (file === undefined) return null
    const record = recordOf(fs.readFileSync(path.join(cacheDir, file), 'latin1')).record
    const rowsText = record.declaredInterface
    if (rowsText.length === 0) return null
    const rows = rowsText.toString('utf8').split('decl names=').slice(1)
    // A fact row is one the reader declares from the record: an operator row that states its
    // rule's facts (uri, sig, arity, with) and has no condition; a type row naming one shape
    // (struct, enum, native or alias); a value row with its type and its data or init; a tag or
    // resource row that states its declaration's facts; and a function row only when the record
    // carries the unit's bodies. Every other row -- a generic, a function of a record without
    // bodies, a type with parameters, an operator without its rule's facts -- is read from its
    // text when a name it holds is first asked for.
    const bodies = record.bodies
    const isFact = (row) => {
        const head = /^([^ ]+) kind=(\S+) /.exec(row)
        if (head === null) return false
        if (head[2] === 'operator') {
            return (
                / uri=[^ ]+ sig=\d+ (?:sigctx=1 )?arity=\d+ with=\d+/.test(row) &&
                !/ when=/.test(row)
            )
        }
        if (head[2] === 'type') {
            return (
                ['struct', 'enum', 'native', 'alias'].filter((shape) => row.includes(` ${shape}=`))
                    .length === 1
            )
        }
        if (head[2] === 'value') {
            return / value=\d+ type=\d+ /.test(row) && row.includes(' data=') !== row.includes(' init=')
        }
        if (head[2] === 'tag') {
            return / on=\S+ params=\S+ typeparams=\S+ fparams=\S+ aliases=\S+/.test(row)
        }
        if (head[2] === 'resource') {
            return / mods=\S+ members=\S+/.test(row)
        }
        if (head[2] === 'function') {
            return bodies && / sig=\d+/.test(row)
        }
        return false
    }
    return {
        total: rows.length,
        facts: rows.filter(isFact).length,
        operators: rows.filter((row) => isFact(row) && / kind=operator /.test(row)).length,
        add: rows.filter((row) => row.startsWith('__add__ kind=operator') && isFact(row)).length,
        deps: rows.filter((row) => / deps=/.test(row)).length,
        compactArray: rows.find((row) => row.startsWith('is_compact_array kind=generic ')) ?? '',
        namingCompact: rows.filter(
            (row) =>
                !row.startsWith('is_compact_array ') &&
                / deps=[^ ]*is_compact_array/.test(row)
        ).length,
    }
}
// The pending rows the prelude's declaration reads itself: the names its fact rows and pending
// rows share (`__idx__` 11 rows, `bf16` 71, `merge` 1, `print` 1). The rest of the pending rows
// stay pending and are read when a name they hold is first asked for.
const factEager = 84
const factEmptyDir = path.join(work, 'prelude_facts_empty')
writeFiles(factEmptyDir, { main: EMPTY_MAIN })
const factEmptyCold = runIn(factEmptyDir, ['--time-phases'])
const factRows = factEmptyCold.status === 0 ? preludeRows(factEmptyDir) : null
check(
    'prelude facts: the cold run writes a prelude record whose operator rows state their facts',
    factRows !== null && factRows.facts > 0 && factRows.total > factRows.facts && factRows.add > 0,
    `exit ${factEmptyCold.status}, rows ${JSON.stringify(factRows)}, stderr ${JSON.stringify(factEmptyCold.stderr).slice(-600)}`
)
const factEmptyWarm = runIn(factEmptyDir, ['--time-phases', '-vv'])
// A pending row states the names its text writes that are rows of the same unit: the generic
// `is_compact_array` states its own name, and the operator rows whose condition asks for it state
// it beside their own names. The `is_numeric` and `is_same` it calls are declarations of the
// imported `types` module, not rows of this unit, so no row names them. The first lookup of a
// held name reads the group from the row's `deps` fields without scanning any declaration text.
check(
    'prelude facts: the rows state the declaration names their text writes, so pending lookups read relations from the rows',
    factRows !== null &&
        factRows.deps > 0 &&
        factRows.compactArray.includes(' deps=is_compact_array') &&
        factRows.namingCompact > 0,
    `deps ${factRows?.deps}, naming ${factRows?.namingCompact}, compact ${JSON.stringify(factRows?.compactArray)}`
)
check(
    'prelude facts: a program calling no operator declares the prelude from its rows and decodes the operator facts its rules name',
    factRows !== null &&
        factEmptyWarm.status === 0 &&
        factEmptyWarm.stdout === '' &&
        factEmptyWarm.stderr.includes(`prelude (decls=${factRows.facts + factEager}/${factRows.total})`) &&
        overloadCandidates(factEmptyWarm.stderr) === overloadCandidates(factEmptyCold.stderr) &&
        decodedCount(factEmptyWarm.stderr) === factRows.operators,
    `exit ${factEmptyWarm.status}, decoded ${decodedCount(factEmptyWarm.stderr)}, candidates ${overloadCandidates(factEmptyCold.stderr)}/${overloadCandidates(factEmptyWarm.stderr)}, rows ${JSON.stringify(factRows)}, prelude row ${(factEmptyWarm.stderr.match(/prelude \(decls=[^)]*\)/) ?? ['none'])[0]}, cache rows ${describe(cacheRows(factEmptyWarm.stderr))}, notes ${recordNotes(factEmptyWarm.stderr)}, stderr ${JSON.stringify(factEmptyWarm.stderr).slice(-600)}`
)
const factAddDir = path.join(work, 'prelude_facts_add')
writeFiles(factAddDir, { main: ADD_MAIN })
const factAddCold = runIn(factAddDir, ['--time-phases'])
const factAddWarm = runIn(factAddDir, ['--time-phases', '-vv'])
const factAddRows = factAddCold.status === 0 ? preludeRows(factAddDir) : null
check(
    'prelude facts: a program whose only operator is `+` decodes the prelude\'s operator facts and no more',
    factAddRows !== null &&
        factAddWarm.status === 0 &&
        factAddWarm.stdout === factAddCold.stdout &&
        factAddWarm.stderr.includes(`prelude (decls=${factAddRows.facts + factEager}/${factAddRows.total})`) &&
        factAddRows.add > 0 &&
        overloadCandidates(factAddWarm.stderr) === overloadCandidates(factAddCold.stderr) &&
        decodedCount(factAddWarm.stderr) === factAddRows.operators,
    `exit ${factAddWarm.status}, stdouts ${JSON.stringify(factAddCold.stdout)}/${JSON.stringify(factAddWarm.stdout)}, decoded ${decodedCount(factAddWarm.stderr)}, rows ${JSON.stringify(factAddRows)}, prelude row ${(factAddWarm.stderr.match(/prelude \(decls=[^)]*\)/) ?? ['none'])[0]}, notes ${recordNotes(factAddWarm.stderr)}, stderr ${JSON.stringify(factAddWarm.stderr).slice(-600)}`
)

// The install carries pre-generated containers beside the standard library it describes. A copy
// of the install at another directory is the same library under another root: every container it
// carries still answers, because the record names the standard library's root and the path inside
// it, not the absolute path a build slot happened to sit at. A user tree moved whole is the same
// tree under another directory for the same reason: the record names the modules relative to the
// unit's source file. Both are measured from the containers the run itself wrote or the install
// delivered, with the same `cache.hit` row every other check reads.
{
    const stdlib = path.join(home, 'stdlib')
    const stdlibRulesets = path.join(stdlib, 'rulesets')
    const flatNames = fs.existsSync(stdlib)
        ? fs
              .readdirSync(stdlib, { withFileTypes: true })
              .filter((entry) => entry.isFile() && entry.name.endsWith('.cml'))
              .map((entry) => entry.name.slice(0, -'.cml'.length))
        : []
    const rulesetNames = fs.existsSync(stdlibRulesets)
        ? fs
              .readdirSync(stdlibRulesets, { withFileTypes: true })
              .filter((entry) => entry.isFile() && entry.name.endsWith('.cml'))
              .map((entry) => `rulesets.${entry.name.slice(0, -'.cml'.length)}`)
        : []
    const containersOf = (dir) => {
        const beside = path.join(dir, '__cmc__')
        return fs.existsSync(beside)
            ? fs.readdirSync(beside).filter((name) => name.endsWith('.cmc')).length
            : 0
    }
    const flatContainers = containersOf(stdlib)
    const rulesetContainers = containersOf(stdlibRulesets)

    // The modules a program imports are the ones a copy of the install can answer: the install's
    // pre-generation leaves a module it cannot import without a container, so the copy's program
    // drops that module the way the pre-generation does and counts the rest.
    const copiedStdlib = path.join(work, 'install_copy', 'stdlib')
    fs.mkdirSync(path.dirname(copiedStdlib), { recursive: true })
    if (fs.existsSync(stdlib)) {
        fs.cpSync(stdlib, copiedStdlib, { recursive: true })
    }
    const copyProgramDir = path.join(work, 'install_copy_program')
    fs.mkdirSync(copyProgramDir, { recursive: true })
    const copyProgram = path.join(copyProgramDir, 'precompile.cml')
    const moduleNames = [...flatNames, ...rulesetNames]
    const dropped = new Set()
    let copyRun = null
    for (let attempt = 0; attempt < 8; ++attempt) {
        const imports = moduleNames.filter((name) => !dropped.has(name))
        if (imports.length === 0) break
        fs.writeFileSync(
            copyProgram,
            imports.map((name) => `import ${name}\n`).join('') + '\nfunc main() {}\n'
        )
        copyRun = spawnSync(camel, ['--time-phases', copyProgram, 'std::nop'], {
            cwd: copyProgramDir,
            encoding: 'utf-8',
            env: { ...process.env, CAMEL_HOME: home, CAMEL_STD_LIB: copiedStdlib },
            timeout: 300000,
            maxBuffer: 64 * 1024 * 1024
        })
        if (copyRun.status === 0) break
        const refused = new Set()
        for (const match of String(copyRun.stderr ?? '').matchAll(/Cannot import module '([^']+)'/g)) {
            if (moduleNames.includes(match[1]) && !dropped.has(match[1])) refused.add(match[1])
        }
        if (refused.size === 0) break
        for (const name of refused) dropped.add(name)
    }
    const expected = moduleNames.filter((name) => !dropped.has(name))
    const importableFlat = expected.filter((name) => flatNames.includes(name)).length
    const importableRulesets = expected.filter((name) => rulesetNames.includes(name)).length
    check(
        `预生成缓存：安装为每个可导入的标准库模块带着容器（顶层 ${flatContainers}/${importableFlat}、rulesets ${rulesetContainers}/${importableRulesets}；不可导入 ${[...dropped].join(',') || '无'}）`,
        flatContainers > 0 &&
            flatContainers === importableFlat &&
            rulesetContainers === importableRulesets,
        `flat ${flatContainers}/${importableFlat}（文件 ${flatNames.length}）, rulesets ${rulesetContainers}/${importableRulesets}（文件 ${rulesetNames.length}）, dropped ${[...dropped].join(',') || 'none'}`
    )
    const hit = expected.filter((name) => fateOf(copyRun?.stderr ?? '', name) === 'cache.hit')
    const missed = expected.filter((name) => fateOf(copyRun?.stderr ?? '', name) !== 'cache.hit')
    check(
        `安装复制到别处：预生成容器命中 ${hit.length}/${expected.length}（顶层 ${importableFlat}、rulesets ${importableRulesets}）`,
        copyRun !== null && copyRun.status === 0 && hit.length === expected.length,
        `exit ${copyRun?.status}, dropped ${[...dropped].join(',') || 'none'}, missed ${missed
            .slice(0, 8)
            .map((name) => `${name}=${fateOf(copyRun?.stderr ?? '', name)}`)
            .join(', ')}${missed.length > 8 ? ', ...' : ''}, mismatch rows ${describe(cacheRows(copyRun?.stderr ?? '').filter((row) => row.name.startsWith('cache.keymismatch')).slice(0, 3))}, stderr ${JSON.stringify(copyRun?.stderr ?? '').slice(-800)}`
    )
    const copyWarm = spawnSync(camel, ['--time-phases', copyProgram, 'std::nop'], {
        cwd: copyProgramDir,
        encoding: 'utf-8',
        env: { ...process.env, CAMEL_HOME: home, CAMEL_STD_LIB: copiedStdlib },
        timeout: 300000,
        maxBuffer: 64 * 1024 * 1024
    })
    check(
        '安装复制到别处：第二次运行仍从同一批容器读回，标准输出与第一次相同',
        copyWarm.status === 0 &&
            copyWarm.stdout === copyRun?.stdout &&
            expected.every((name) => fateOf(copyWarm.stderr, name) === 'cache.hit'),
        `exit ${copyWarm.status}, stdout ${JSON.stringify(copyWarm.stdout)}, cache rows ${describe(cacheRows(copyWarm.stderr).slice(0, 12))}`
    )

    const beforeRename = path.join(work, 'renamed_tree')
    writeFiles(beforeRename, { lib: LIB, mid: MID, main: MAIN })
    const coldRenamed = runIn(beforeRename, ['--time-phases'])
    const afterRename = path.join(work, 'renamed_tree_after')
    fs.renameSync(beforeRename, afterRename)
    const warmRenamed = runIn(afterRename, ['--time-phases'])
    check(
        '用户目录整棵改名后：未改的模块仍命中原容器，输出与改名前的运行一致',
        coldRenamed.status === 0 &&
            warmRenamed.status === 0 &&
            warmRenamed.stdout === coldRenamed.stdout &&
            fateOf(warmRenamed.stderr, 'lib') === 'cache.hit' &&
            fateOf(warmRenamed.stderr, 'mid') === 'cache.hit',
        `exit ${coldRenamed.status}/${warmRenamed.status}, stdout ${JSON.stringify(coldRenamed.stdout)}/${JSON.stringify(warmRenamed.stdout)}, lib ${fateOf(warmRenamed.stderr, 'lib')}, mid ${fateOf(warmRenamed.stderr, 'mid')}, rows ${describe(cacheRows(warmRenamed.stderr))}`
    )
}

// A unit whose functions are all facts hands a caller no body. The evaluator reads a body when a
// folded position needs it: a `static` call, a tag argument and a `when` condition each need the
// function in a hit unit to answer. The unit of plain functions is read only on demand, one
// declaration at a time; the unit with a `constas` function and a generic predicate is read from
// its rows on demand the same way. The program prints one number, the same cold and warm, on the
// four scheduling backends.
{
    const PLAIN_LIB = `export let K: int = 7

export func shift(x: int) => int {
    return x + K
}

export func place(i: int) => Place {
    return { kind: 'libf.gpu', index: i }
}
`
    const TEMPLATE_LIB = `export func scaled(constas k: int, x: int) => int {
    return x * k
}

export func always::<T>() => bool {
    return 1 == 1
}
`
    const FACE_MAIN = `import { shift, place } from libf
import libf
import { scaled, always } from libt

#on(libf::place(0))
func tagged(x: int) => int {
    return x + 1
}

func guarded::<T>(x: T) => T when always::<T>() {
    return x
}

func main() sync {
    let a = static shift(2)
    let b = scaled(3, 4)
    let c = guarded(5)
    println(tagged(a + b + c))
}
`
    const FACE_EXPECTED = '27\n'
    const faceDir = path.join(work, 'face_cold_warm')
    writeFiles(faceDir, { libf: PLAIN_LIB, libt: TEMPLATE_LIB, main: FACE_MAIN })
    const cold = runIn(faceDir, ['--time-phases', '-vv'])
    const warm = runIn(faceDir, ['--time-phases', '-vv'])
    check(
        '按需读体：static 调用命中模块的函数按源读回并读本模块常量，tag 参数与 constas 调用照常，when 条件命中模块的泛型谓词照常',
        cold.status === 0 &&
            warm.status === 0 &&
            cold.stdout === FACE_EXPECTED &&
            warm.stdout === FACE_EXPECTED &&
            fateOf(warm.stderr, 'libf') === 'cache.hit' &&
            fateOf(warm.stderr, 'libt') === 'cache.hit',
        `exit ${cold.status}/${warm.status}, stdout ${JSON.stringify(cold.stdout)}/${JSON.stringify(warm.stdout)}, libf ${fateOf(warm.stderr, 'libf')}, libt ${fateOf(warm.stderr, 'libt')}, rows ${describe(cacheRows(warm.stderr))}, notes ${recordNotes(cold.stderr)} / ${recordNotes(warm.stderr)}, fail ${failureText(warm.stderr)}`
    )
    const backendResults = []
    for (const backend of ['std::nvm', 'std::fvm', 'std::jit', 'std::prl']) {
        const dir = path.join(work, `face_${backend.replace('::', '_')}`)
        writeFiles(dir, { libf: PLAIN_LIB, libt: TEMPLATE_LIB, main: FACE_MAIN })
        const runCold = spawnSync(camel, ['--time-phases', path.join(dir, 'main.cml'), backend], {
            cwd: dir,
            encoding: 'utf-8',
            env: { ...process.env, CAMEL_HOME: home },
            timeout: 120000,
        })
        const runWarm = spawnSync(camel, ['--time-phases', path.join(dir, 'main.cml'), backend], {
            cwd: dir,
            encoding: 'utf-8',
            env: { ...process.env, CAMEL_HOME: home },
            timeout: 120000,
        })
        backendResults.push({ backend, runCold, runWarm })
    }
    check(
        '四个后端：同一计划冷跑与暖跑输出逐字节相同，暖跑命中 libf 与 libt',
        backendResults.every(
            ({ runCold, runWarm }) =>
                runCold.status === 0 &&
                runWarm.status === 0 &&
                runCold.stdout === FACE_EXPECTED &&
                runWarm.stdout === FACE_EXPECTED &&
                fateOf(runWarm.stderr, 'libf') === 'cache.hit' &&
                fateOf(runWarm.stderr, 'libt') === 'cache.hit'
        ),
        backendResults
            .map(
                ({ backend, runCold, runWarm }) =>
                    `${backend}: exit ${runCold.status}/${runWarm.status}, stdout ${JSON.stringify(runCold.stdout)}/${JSON.stringify(runWarm.stdout)}, libf ${fateOf(runWarm.stderr, 'libf')}, libt ${fateOf(runWarm.stderr, 'libt')}`
            )
            .join('; ')
    )

    for (const [name, source] of [
        ['placement', path.join(repoRoot, 'test/cases/compile/tags/placement.cml')],
        ['supported', path.join(repoRoot, 'test/cases/gpu/nofallback/supported.cml')],
    ]) {
        const dir = path.join(work, `tag_${name}`)
        fs.mkdirSync(dir, { recursive: true })
        const caseFile = path.join(dir, `${name}.cml`)
        fs.copyFileSync(source, caseFile)
        const compileOnce = () =>
            spawnSync(camel, ['--time-phases', '-vv', caseFile, 'std::nop'], {
                cwd: dir,
                encoding: 'utf-8',
                env: { ...process.env, CAMEL_HOME: home },
                timeout: 180000,
            })
        const first = compileOnce()
        const second = compileOnce()
        check(
            `${name}.cml：两次编译都通过，第二次命中 tiles，标准输出相同`,
            first.status === 0 &&
                second.status === 0 &&
                first.stdout === second.stdout &&
                fateOf(second.stderr, 'tiles') === 'cache.hit',
            `exit ${first.status}/${second.status}, stdout ${JSON.stringify(first.stdout)}/${JSON.stringify(second.stdout)}, tiles ${fateOf(second.stderr, 'tiles')}, rows ${describe(cacheRows(second.stderr))}, notes ${recordNotes(first.stderr)} / ${recordNotes(second.stderr)}, fail ${failureText(first.stderr)}`
        )
    }
}

fs.rmSync(work, { recursive: true, force: true })

let failed = 0
for (const one of checks) {
    if (!one.holds) failed += 1
    process.stdout.write(
        `${one.holds ? 'ok  ' : 'FAIL'}  ${one.name}${one.holds ? '' : `\n      ${one.detail}`}\n`
    )
}
process.stdout.write(`module-cache-invalidation: ${checks.length} checks, ${failed} failed\n`)
process.exit(failed === 0 ? 0 : 1)