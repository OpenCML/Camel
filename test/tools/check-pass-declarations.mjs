#!/usr/bin/env node
// Copyright (c) the OpenCML Organization
// SPDX-License-Identifier: MIT

/**
 * A pass is a function of the standard library (design principles 9.3): its name,
 * documentation and parameters are one body-less declaration in the module's `.cml` file, and
 * the pipeline resolves it by module and name. This guard is what keeps the second declaration
 * from coming back:
 *
 *   * no `declarePassParams`, `initPassScope`, `PassScope`, `registerPass(`, `corePasses(`,
 *     `findCorePass` or `modulePasses(` in the sources: those are the C++ pass registry and its
 *     parameter strings;
 *   * no parameter declaration written as a string literal
 *     (`"safe_fp: bool = false, ..."`) outside the library, where the declaration belongs;
 *   * every pass declared in `src/stdlib/std.cml` has exactly one kernel registered with
 *     `PassKernel`, and every kernel is declared: a bijection, stated as such rather than
 *     as a count. A count moves with every pass the language gains while the property it was
 *      meant to guard does not, which is why the rule that wrote the declarations down asks for
 *     the relation and not the number; what the two sets must not be is empty, and that lower
 *     bound is asserted so a run that examined nothing fails here instead of passing.
 *   * every pass a module contributes is a pass-shaped declaration in the module's own
 *     `.cml` file (`src/stdlib/<module>.cml`, `when is_function::<F>()`), and every
 *     declaration has a registration — the same relation
 *     one level up, over the modules themselves, with each side asserted non-empty for the same
 *     reason: a module that contributes no pass (`ckpt` registers operators and resources only)
 *     declares none, and that is the bijection's empty case, not a module to skip;
 *   * every alias resolves: a core alias names a declared pass, and resolution tries the written
 *     name first, so an alias never shadows a declaration;
 *   * every C++ parameter list left is a test-only pass or the Camel pass whose declaration is
 *     its own `with` list; the list is pinned, so a new one cannot appear quietly.
 *
 *   node test/tools/check-pass-declarations.mjs           check the declarations and kernels
 *   node test/tools/check-pass-declarations.mjs --names   print the declared pass names, one per
 *                                                         line, and decide nothing
 */
import fs from 'node:fs'
import path from 'node:path'
import url from 'node:url'
import { scanDirs, ENGINE_PARTS } from '../../scripts/lib/source-roots.mjs'
import { declarationFile } from '../../scripts/stdlib-declarations.mjs'

const HERE = path.dirname(url.fileURLToPath(import.meta.url))
const SELF = url.fileURLToPath(import.meta.url)
const REPO_ROOT = path.resolve(HERE, '..', '..')

// The block directories the layout map files the product's sources under
// (`docs/design/architecture/layout-map.cn.md`): `src/`, `include/` and `modules/` before the
// layout move, `src/kernel/`, `src/parse/`, `src/compile/` and `src/stdlib/` after it, and all of
// them under `src/` since the move. The names of the earlier layouts stay in the list, so
// a checkout of one is read the same way.
// The C++ roots are scripts/lib/source-roots.mjs, one list for every scanning script.
const SOURCE_ROOTS = scanDirs(ENGINE_PARTS, REPO_ROOT)
const ROOTS = [...SOURCE_ROOTS, ...scanDirs(['tools'], REPO_ROOT), 'scripts', 'examples']
const LIBRARY = path.join(REPO_ROOT, 'src', 'stdlib')
// The core's own declarations: one file, `src/stdlib/std.cml` -- the same spelling since the layout
// move, when the flat library became one directory per module and this file kept its name.
const CORE_DECLARATIONS = 'src/stdlib/std.cml'
const SKIP_DIRS = new Set(['.git', 'out', 'node_modules', 'third_party', 'build', 'sdks'])
const SOURCE_EXTENSIONS = new Set(['.cml', '.cpp', '.cc', '.c', '.h', '.hpp', '.mjs', '.js'])

const problems = []

function* files(dir) {
    let entries
    try {
        entries = fs.readdirSync(dir, { withFileTypes: true })
    } catch {
        return
    }
    for (const entry of entries) {
        const full = path.join(dir, entry.name)
        if (entry.isDirectory()) {
            if (!SKIP_DIRS.has(entry.name)) {
                yield* files(full)
            }
        } else if (
            entry.isFile() &&
            full !== SELF &&
            SOURCE_EXTENSIONS.has(path.extname(entry.name))
        ) {
            yield full
        }
    }
}

// (1) The registry and its parameter strings are gone.
const FORBIDDEN = [
    { name: 'the C++ pass registry', pattern: /\bdeclarePassParams\s*\(/ },
    { name: 'the pass scope initializer', pattern: /\binitPassScope\b/ },
    { name: 'the pass scope type', pattern: /\bPassScope\b/ },
    { name: 'the old registration entry point', pattern: /\bregisterPass\s*\(/ },
    { name: 'the core pass table', pattern: /\bcorePasses\s*\(/ },
    { name: 'the core pass lookup', pattern: /\bfindCorePass\b/ },
    { name: 'the module pass table', pattern: /\bmodulePasses\s*\(/ },
]
// (2) A parameter declaration is written in the library, never in a C++ string literal.
const PARAMETER_STRING = /"[A-Za-z_][A-Za-z0-9_]*\s*:\s*(bool|int|float|string)\s*=/

for (const root of ROOTS) {
    for (const file of files(path.join(REPO_ROOT, root))) {
        const relative = path.relative(REPO_ROOT, file).replaceAll(path.sep, '/')
        if (relative === CORE_DECLARATIONS) {
            continue
        }
        const text = fs.readFileSync(file, 'utf8')
        text.split(/\r?\n/).forEach((line, index) => {
            for (const { name, pattern } of FORBIDDEN) {
                if (pattern.test(line)) {
                    problems.push(`${relative}:${index + 1}: ${name}: ${line.trim()}`)
                }
            }
            if (PARAMETER_STRING.test(line)) {
                problems.push(
                    `${relative}:${index + 1}: a pass parameter declared in a C++ string ` +
                        `(the declaration belongs in the library): ${line.trim()}`
                )
            }
        })
    }
}

// (3) Every declaration has exactly one kernel and every kernel a declaration.
const declarations = []
/// The URI a declaration writes in `#op('module:name')`, by the declaration's name: a pass has a
/// source name (`cxx::cse`, what a pipeline writes as `std::cxx::cse`) and an operator URI
/// (`std:cxx::cse`), and the declaration is where the two meet. A kernel may be registered under
/// either, and this check follows the connection the declaration makes instead of spelling one
/// from the other.
const operatorUriOwners = new Map()
{
    const file = path.join(REPO_ROOT, 'src', 'stdlib', 'std.cml')
    let namespace = []
    let declaredUri
    for (const line of fs.readFileSync(file, 'utf8').split(/\r?\n/)) {
        const opened = line.trim().match(/^namespace\s+([A-Za-z_][A-Za-z0-9_]*)\s*\{$/)
        if (opened) {
            namespace.push(opened[1])
            continue
        }
        if (line.trim() === '}') {
            namespace.pop()
            continue
        }
        const op = line.trim().match(/^#op\('([^']*)'\)$/)
        if (op) {
            declaredUri = op[1]
            continue
        }
        const func = line.trim().match(/^export\s+(?:native\s+)?func\s+([A-Za-z_][A-Za-z0-9_]*)::<F>/)
        if (func) {
            const name = [...namespace, func[1]].join('::')
            declarations.push(name)
            // A declaration that names its operator in the clause at the end of its signature
            // writes the same URI the tag writes: the two spellings are one fact.
            const clause = line.trim().match(/\bfrom\s+'([^']*)'\s*$/)
            const uri = clause ? clause[1] : declaredUri
            if (uri !== undefined) {
                operatorUriOwners.set(uri, name)
                declaredUri = undefined
            }
        }
    }
}
/// The pass names the tree keeps in a constant instead of writing them at the registration: the
/// identifiers a registration may read, mapped to the string they stand for. Two spellings exist
/// and both are read here:
///   - a class's own name (`NopPass::kName`, `sched.h`), because the registration and the question
///     "does this pipeline end without executing" must not be two copies of the string;
///   - a file-scope constant (`kBoundsFlipTestPass`, the test family's header), whose names live
///     outside `std::` and are therefore not part of the set this check compares.
/// A registration that reads one of these is a registration; before this, the scan read literals
/// only, so `std::nop`'s kernel was invisible and its declaration reported as implemented by
/// nothing. That is the failure this check exists to prevent, stated backwards.
function passNameConstants() {
    const constants = new Map()
    for (const root of SOURCE_ROOTS) {
        for (const file of files(path.join(REPO_ROOT, root))) {
            const extension = path.extname(file)
            if (extension !== '.h' && extension !== '.hpp') {
                continue
            }
            let owner
            for (const line of fs.readFileSync(file, 'utf8').split(/\r?\n/)) {
                const declared = line.match(/^(?:class|struct)\s+([A-Za-z_][A-Za-z0-9_]*)/)
                if (declared) {
                    owner = declared[1]
                    continue
                }
                // `const char *` in any of its const/constexpr/inline spellings: the value is what
                // a registration reads, and how the constant is declared is not this check's
                // subject.
                const named = line.match(
                    /(?:\b(?:inline|static|constexpr|const)\b[\s*]*)*\bchar\s*\*\s*(?:const\s*)?([A-Za-z_][A-Za-z0-9_]*)\s*=\s*"([^"]*)"/,
                )
                if (!named) {
                    continue
                }
                // The bare name is what a registration writes from outside the class's scope; the
                // qualified one is what it writes from inside another file. Both are the same
                // constant, so both keys are the same value.
                constants.set(named[1], named[2])
                if (owner !== undefined) {
                    constants.set(`${owner}::${named[1]}`, named[2])
                }
            }
        }
    }
    return constants
}

const implementations = []
{
    // Every kernel is registered by the file that implements the pass, and the registration holds
    // the Camel function's path (camel/execute/pass/registration.h), so the scan is the sources
    // rather than one file: the pipeline reads the registry, and what it reads there is this set.
    //
    // A kernel is written in one of two spellings. The core's and the standard module's are macro
    // invocations, `CAMEL_PASS_KERNEL(name, uri, ...)`: the object a `const PassKernel` used to be
    // is gone from `src/` because it registered while the library loaded, and the macro hands the
    // same (name, URI) pair to a table instead (design, "the table is called by whoever loads
    // it"). A source that is a module of its own still writes the object
    // (`const PassKernel name("module:pass", ...)`, the test module's passes in `test/passes`),
    // and it registers the same pair. Both are read, so the population below is the one it always
    // was and the bijection is over every kernel in the tree.
    const REGISTRATIONS = [
        /CAMEL_PASS_KERNEL\(\s*[A-Za-z_][A-Za-z0-9_]*\s*,\s*([^,()]+?)\s*[,)]/g,
        /\bPassKernel\s+[A-Za-z_][A-Za-z0-9_]*\(\s*([^,()]+?)\s*[,)]/g,
    ]
    //
    // Most registrations write the name as a literal, and one does not: `std::nop` is named by
    // `NopPass::kName`, because the registration and the question "does this pipeline end without
    // executing" (design principles 9) must not be two copies of the string that can disagree
    // (`sched.h`). A scan that only read literals therefore reported `std.cml declares 'nop' and
    // no kernel implements it` -- a declaration with no kernel, when the truth was a kernel this
    // scan did not see. That is the failure this check exists to prevent, stated backwards, so it
    // resolves a constant to the value the tree gives it, and a registration it can read in
    // neither spelling is reported as exactly that: not as a pass without a declaration.
    const constants = passNameConstants()
    for (const root of SOURCE_ROOTS) {
        for (const file of files(path.join(REPO_ROOT, root))) {
            if (!file.endsWith('.cpp')) {
                continue
            }
            const text = fs.readFileSync(file, 'utf8')
            const relative = path.relative(REPO_ROOT, file).replace(/\\/g, '/')
            const lines = text.split(/\r?\n/)
            // Over the whole text, not line by line: a registration may wrap its arguments onto a
            // second line (the macro's name and URI are on different lines in several files, and
            // every test module registration wraps its constructor), and a scan that read lines
            // would stop finding those kernels -- which is the same silence, in the population
            // that has no problem.
            const found = REGISTRATIONS.flatMap((pattern) => [...text.matchAll(pattern)]).sort(
                (left, right) => left.index - right.index
            )
            for (const match of found) {
                const index = text.slice(0, match.index).split('\n').length - 1
                const trimmed = (lines[index] ?? '').trim()
                if (trimmed.startsWith('//') || trimmed.startsWith('*')) {
                    continue
                }
                const written = match[1].trim()
                const literal = written.match(/^"([^"]*)"/)
                const value = literal
                    ? literal[1]
                    : constants.get(written) ?? constants.get(written.replace(/^.*::/, ''))
                if (value === undefined) {
                    problems.push(
                        `${relative}:${index + 1}: a kernel is registered under a name this ` +
                            `check cannot read (${written}): a registration nothing counted ` +
                            `is not a pass without a declaration: ${trimmed}`
                    )
                    continue
                }
                // A registration writes the operator's URI (`std:opt`, `std:cxx::cse`), and a
                // declaration names the pass (`opt`, `cxx::cse`). The two spellings differ by the
                // module separator, which is the first `::` of a name and the first `:` of a URI
                // (`pass.cpp`'s `operatorUriOf`); this check reads both relations, so it folds the
                // registration into the declaration's spelling once, here, and compares like with
                // like. Nothing is relaxed: a URI whose declaration does not name it is still a
                // kernel with no declaration, and the `#op`'s own URI is still read below.
                const folded = value.replace(/^([^:]*):(?!:)/, '$1::')
                // `test::...` registrations are the test family's, not the core's: they were
                // never in this population, and counting them now would report a kernel with
                // no declaration in `std.cml` for each one.
                const core = folded.match(/^std::([a-z_][a-z0-9_:]*)$/)
                if (core) {
                    implementations.push(core[1])
                    continue
                }
                // A kernel may be registered under the operator URI its declaration writes in
                // `#op` (`std:cxx::cse`), which is not the source name the declaration has
                // (`cxx::cse`). The declaration connects the two, so this check reads that
                // connection; a URI no declaration writes is still a kernel with no declaration.
                const owner = operatorUriOwners.get(value)
                if (owner !== undefined) {
                    implementations.push(owner)
                    continue
                }
                if (value.startsWith('std:')) {
                    problems.push(
                        `${relative}:${index + 1}: a kernel is registered under the URI '${value}' ` +
                            `and no declaration writes that URI in an #op: ${trimmed}`
                    )
                }
            }
        }
    }
}
// The property is the bijection below: every declaration has one kernel and every kernel one
// declaration. Two counts could only restate it, and a count of how many passes the language has
// moves whenever a pass is added while the relation does not. What must not happen is a set that
// came out empty — a parse that stopped matching would satisfy "every X is a Y" and a bijection
// between two empty sets — so the populations are asserted non-empty here, and the run that
// examined zero passes fails instead of reporting a pass.
if (declarations.length === 0 || implementations.length === 0) {
    problems.push(
        `the bijection was checked over ${declarations.length} declaration(s) and ` +
            `${implementations.length} kernel(s): one side is empty, so nothing was compared`
    )
}
for (const name of declarations) {
    if (implementations.filter((kernel) => kernel === name).length !== 1) {
        const found = implementations.filter((kernel) => kernel === name).length
        problems.push(
            found === 0
                ? `${CORE_DECLARATIONS} declares '${name}' and no kernel implements it`
                : `${CORE_DECLARATIONS} declares '${name}' and ${found} kernels implement it`
        )
    }
}
for (const name of implementations) {
    if (declarations.filter((declared) => declared === name).length !== 1) {
        const found = declarations.filter((declared) => declared === name).length
        problems.push(
            found === 0
                ? `a kernel implements '${name}' and no declaration names it`
                : `a kernel implements '${name}' ${found} times`
        )
    }
}

// The declared names, as the pipeline writes them (`std::`, and the declaration's namespaces
// below it), for a check that compares a listing of the pipeline against them rather than against
// a number: `--names` prints the set and decides nothing. A broken declaration set still fails
// the mode, so the names a check reads are never a guess.
if (process.argv.includes('--names')) {
    if (problems.length > 0) {
        for (const problem of problems) console.log(`FAIL ${problem}`)
        console.log(`FAIL the declarations are not settled: ${problems.length} problem(s)`)
        process.exit(1)
    }
    console.log(declarations.map((name) => `std::${name}`).sort().join('\n'))
    process.exit(0)
}

// (4) A module's pass is a declaration in the module's `.cml` file, and every registration has
// one. A declaration is pass-shaped when its condition is the pipeline's (`is_function::<T>()`).
// The number of ordinary parameters a declaration line writes: the commas at the top level of its
// first parenthesised list, plus one. A pass takes one (the function it is applied to); a
// declaration with the same condition and more is an operator that wants a function.
function ordinaryParameterCount(line) {
    const open = line.indexOf('(')
    if (open < 0) {
        return -1
    }
    let depth = 0
    let count = 0
    let seen = false
    for (let i = open + 1; i < line.length; i++) {
        const c = line[i]
        if ('([<{'.includes(c)) {
            depth++
        } else if (')]>}'.includes(c)) {
            if (depth === 0) {
                break
            }
            depth--
        } else if (c === ',' && depth === 0) {
            count++
        } else if (!/\s/.test(c)) {
            seen = true
        }
    }
    return seen ? count + 1 : 0
}

// The names a module's declaration can have are the module files at the library root; where each
// file sits in this layout is `declarationFile`'s answer, not a spelling here. The names are not the
// modules a program imports: a pass vocabulary is wider than any import list. `opt`, `rules`, `vjp`,
// `hot` and `analysis` declare passes and `registry_all.cml` imports none of them, so reading that
// list here would drop those declarations and report the relation red over a library that is
// correct. `std` and `prelude` are the core's own declarations (read above); `src/stdlib/rulesets/`
// is the dotted rulesets.
const moduleDeclarations = new Set()
for (const entry of fs.readdirSync(LIBRARY)) {
    if (!entry.endsWith('.cml')) {
        continue
    }
    const name = entry.slice(0, -'.cml'.length)
    if (name === 'std' || name === 'prelude') {
        continue
    }
    const file = declarationFile(name)
    const text = fs.readFileSync(file, 'utf8')
    for (const match of text.matchAll(
        /^\s*export\s+func\s+([A-Za-z_][A-Za-z0-9_]*)\s*::\s*<[^>]+>\s*\(/gm
    )) {
        const lineEnd = text.indexOf('\n', match.index)
        const line = text.slice(match.index, lineEnd < 0 ? undefined : lineEnd)
        const compact = line.replace(/\s+/g, '')
        if (!compact.includes('whenis_function::<')) {
            continue
        }
        // A pass is a function transform, `(f: F) => F!` (design principles 9.1): one parameter of
        // the type variable, the result the same variable, postfix `!`. A declaration of another
        // shape declares an operator of a function value, and one with a body is a pass written in
        // Camel: neither has a registration in C++.
        //
        // The result type is written after `=>`: the corpus was rewritten to that spelling, and this
        // reader kept the `): F!` spelling it was written against. It then matched
        // no declaration at all, so a module that contributes a pass was reported as one whose
        // declaration had not been read, and the run said the relation held over zero modules. The
        // shape below is the one the corpus writes; a declaration left in the retired spelling is
        // not silently accepted, it falls through to the reverse relation ("a pass is registered and
        // its module's .cml declares no function for it"), which names the module and the pass.
        const shaped = compact.match(
            /\(([A-Za-z_][A-Za-z0-9_]*):([A-Za-z_][A-Za-z0-9_]*)\)=>([A-Za-z_][A-Za-z0-9_]*)!/
        )
        if (!shaped || shaped[2] !== shaped[3] || compact.endsWith('{')) {
            continue
        }
        moduleDeclarations.add(`${name}::${match[1]}`)
    }
}

// Every alias resolves, and every registration is declared.
const registrations = new Set()
for (const root of SOURCE_ROOTS) {
    for (const file of files(path.join(REPO_ROOT, root))) {
        if (!file.endsWith('.cpp')) {
            continue
        }
        const relative = path.relative(REPO_ROOT, file).replaceAll(path.sep, '/')
        const text = fs.readFileSync(file, 'utf8')
        const constants = new Map()
        for (const match of text.matchAll(
            /constexpr\s+const\s+char\s+\*\s*([A-Za-z_][A-Za-z0-9_]*)\s*=\s*"([^"]+)"/g
        )) {
            constants.set(match[1], match[2])
        }
        for (const match of text.matchAll(
            /registerModulePass\(\s*([A-Za-z_][A-Za-z0-9_]*|"[^"]+")/g
        )) {
            let value = match[1]
            if (value.startsWith('"')) {
                value = value.slice(1, -1)
            } else if (constants.has(value)) {
                value = constants.get(value)
            } else {
                continue // `module + "::" + function`: a Camel pass, resolved at run time
            }
            // A registration writes the operator's URI (`tiles:compile`), and a module's `.cml`
            // declares the function under its name (`compile`); the relations below are between a
            // registration and a declaration, so the registration is folded into the declaration's
            // spelling here, once, where it is read -- the same fold as the core's, and for the
            // same reason: the two spellings differ by the module separator and by nothing else.
            registrations.add(value.replace(/^([^:]*):(?!:)/, '$1::'))
        }
    }
}
let aliasCount = 0
const corePaths = new Set(implementations.map((name) => `std::${name}`))
// The core has no alias table: a pass has one name, the one its declaration writes, and
// resolution answers the written name or nothing (`pass.cpp`, `findDescriptor`). An alias
// table that came back would be a second name for a pass, so the guard refuses one.
{
    const file = path.join(REPO_ROOT, 'src', 'kernel', 'execute', 'pass.cpp')
    const text = fs.readFileSync(file, 'utf8')
    if (text.includes('passAliases')) {
        problems.push(
            'src/kernel/execute/pass.cpp: a pass alias table is back; a pass has one name'
        )
    }
}
// Test-only passes are registered by the module but declared nowhere: they exist to be named by
// a test's pipeline and are not part of a module's language surface. A test pass's name need not
// begin with `test_` -- `tensor::echo` is the parameter echo of the pipeline tests -- so the ones
// whose name does not say so are named here once, where the guard asks.
const TEST_ONLY_PASSES = new Set(['tensor::echo'])
const isTestOnly = (path) => {
    if (TEST_ONLY_PASSES.has(path)) {
        return true
    }
    const separator = path.indexOf('::')
    const funcName = path.slice(separator + 2)
    return path.slice(0, separator) === 'test' || funcName.startsWith('test_')
}
// The module-level bijection, stated once as the relation the rule asks for and not as a count:
// every registered pass is a pass-shaped declaration of its module's `.cml` and every such
// declaration is registered. What must not happen is a side that came out empty — a walk that
// stopped matching would satisfy "every X is a Y" and a bijection between two empty sets, and the
// diagnostic that says what a module provides would then read a declaration file nothing read
// here. So the two modules sets are asserted non-empty, and the run that examined zero modules
// fails instead of reporting a pass.
const registeredModules = new Set(
    [...registrations]
        .filter((path) => !path.startsWith('std::') && !isTestOnly(path))
        .map((path) => path.slice(0, path.indexOf('::')))
)
const declaringModules = new Set(
    [...moduleDeclarations].map((path) => path.slice(0, path.indexOf('::')))
)
// The file a module's declaration is read from, named in the failure below: a module that
// contributes a pass and whose declaration was not read is a defect in the library, and the path is
// what tells a reader where the declaration belongs -- asked of `declarationFile`, so the failure
// names the file the layout has rather than a spelling this file kept.
if (declaringModules.size === 0 || registeredModules.size === 0) {
    problems.push(
        `the module-level bijection was checked over ${declaringModules.size} declaring module(s) ` +
            `and ${registeredModules.size} module(s) contributing a pass: one side is empty, so ` +
            `nothing was compared`
    )
}
for (const module of registeredModules) {
    if (!declaringModules.has(module)) {
        problems.push(
            `the module '${module}' contributes a pass and no declaration of it was read ` +
                `(${path.relative(REPO_ROOT, declarationFile(module)).replaceAll(path.sep, '/')})`
        )
    }
}
// A pass is told by its type, whatever implements it. A function transform a module implements
// as an operator of its own (an engine of `rewrite`, called as `f->rewrite<rules>`) has a kernel
// table entry of the same name in the module's C++ instead of a pass registration: that entry is
// its implementation.
const operatorNames = (module) => {
    const names = new Set()
    for (const file of files(path.join(LIBRARY, module))) {
        if (!file.endsWith('.cpp')) {
            continue
        }
        for (const match of fs.readFileSync(file, 'utf8').matchAll(/\{\s*"([a-z_0-9]+)"\s*,/g)) {
            names.add(match[1])
        }
    }
    return names
}
for (const declared of [...moduleDeclarations]) {
    const module = declared.slice(0, declared.indexOf('::'))
    const name = declared.slice(declared.indexOf('::') + 2)
    if (!registrations.has(declared) && operatorNames(module).has(name)) {
        moduleDeclarations.delete(declared)
    }
}
const declaringModulesNow = new Set(
    [...moduleDeclarations].map((path) => path.slice(0, path.indexOf('::')))
)
for (const module of [...declaringModules]) {
    if (!declaringModulesNow.has(module)) {
        declaringModules.delete(module)
    }
}
for (const module of declaringModules) {
    if (!registeredModules.has(module)) {
        problems.push(`the module '${module}' declares a pass and no registration implements it`)
    }
}
for (const path of registrations) {
    if (path.startsWith('std::') || isTestOnly(path)) {
        continue
    }
    if (!moduleDeclarations.has(path)) {
        problems.push(
            `a pass is registered and its module's .cml declares no function for it: ${path}`
        )
    }
}
for (const path of moduleDeclarations) {
    if (!registrations.has(path)) {
        problems.push(`a module declares the pass '${path}' and no registration implements it`)
    }
}

// (5) What is left in C++ is the known gap, pinned so it cannot grow quietly: the test-only
// passes, and the Camel pass whose declaration is its own `with` list. A built-in pass's
// parameters are its module's `.cml` declaration.
const CPP_PARAMETERS = new Map([
    ['src/stdlib/tensor/passes/fuse.cpp', 4], // tensor::echo, test-only
    ['test/passes/test/params.cpp', 5], // test::params, test-only
    ['test/passes/test/tiles_region_test_pass.cpp', 3], // test::test_outline_compiled, test-only (reasons, declarations, content_guard)
    // Not a second declaration: built from the Camel function's `with` list, which is the
    // pass's declaration.
    ['src/kernel/execute/camel_pass.cpp', 1],
])
for (const root of SOURCE_ROOTS) {
    for (const file of files(path.join(REPO_ROOT, root))) {
        if (!/\.(cpp|h)$/.test(file)) {
            continue
        }
        const relative = path.relative(REPO_ROOT, file).replaceAll(path.sep, '/')
        const text = fs.readFileSync(file, 'utf8')
        const named = (text.match(/PassParam\{/g) || []).length
        const aggregate =
            relative === 'test/passes/test/params.cpp'
                ? (text.match(/\{\s*"[a-z_]+"\s*,\s*PassParamType::/g) || []).length
                : 0
        const count = named + aggregate
        if (count === 0) {
            continue
        }
        if (!CPP_PARAMETERS.has(relative)) {
            problems.push(
                `${relative}: a pass parameter list in C++; a built-in pass declares its ` +
                    `parameters in the standard library`
            )
        } else if (CPP_PARAMETERS.get(relative) !== count) {
            problems.push(
                `${relative}: ${count} pass parameter entries, the guard knows ` +
                    `${CPP_PARAMETERS.get(relative)}; a module pass's parameters must not grow ` +
                    `in C++`
            )
        }
    }
}

if (problems.length > 0) {
    for (const problem of problems) {
        console.log(`FAIL ${problem}`)
    }
    console.log(`FAIL the passes are not declarations: ${problems.length} problem(s)`)
    process.exit(1)
}
console.log(
    `PASS passes are declarations: ${declarations.length} core declaration(s) and ` +
        `${implementations.length} kernel(s), a bijection (each declared pass exactly one kernel ` +
        `and each kernel exactly one declaration), ${moduleDeclarations.size} declaration(s) ` +
        `contributed by modules, checked over ${declaringModules.size} declaring module(s) ` +
        `(${[...declaringModules].sort().join(', ')}) against the ` +
        `${registeredModules.size} module(s) that register a pass ` +
        `(${[...registeredModules].sort().join(', ')}), ${aliasCount} aliases resolved, ` +
        `no C++ pass registry and no parameter string`
)