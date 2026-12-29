// Copyright (c) the OpenCML Organization
// SPDX-License-Identifier: MIT

/**
 * Every standard library module imported alone, on the cache switched off, cold and warm: the three
 * runs must answer the same.
 *
 * The module list is the install's standard library as the install step lays it out: every `*.cml`
 * at the root of `stdlib/` and every `*.cml` under `stdlib/rulesets/` -- the enumeration the
 * install's precompile reads to write the standard library's records. A `signatures/*.cml` file is
 * the declaration half of a module and not a module; it is not in the list. A ruleset module's name
 * is `rulesets.<stem>`.
 *
 * The exported names of a module are read from its unit's record: the declaration catalogue rows of
 * the record's declared interface (`CAMELCMD`; each row `decl names=... kind=... forms=...`), a name
 * being exported when the `forms` entry written for it says a form other than `none`, `skip` or
 * `unresolved` -- the three forms under which the module exports no entity (a private declaration, a
 * name whose rules are the built-in operator's own, a name whose export form could not be read). The
 * entry for a name is the one whose `name:` prefix it starts with, the way the record reader's
 * `formOf` answers. The list is read from the record the install's precompile wrote beside the
 * module's source, and from the record a cold run of this test writes for the unit; the two must be
 * the same list. Where the precompile kept no record (a unit the cache refuses to write, a module
 * that cannot be imported alone) a discovery run states what happens instead.
 *
 * The probe imports those names from the module: `import { <name>, ... } from <module>` and a
 * `main` that does nothing. Names with a `::` (a declaration in a namespace) and names carrying a
 * `#` (a generic operator overload's export name) cannot be written in an import list, so the probe
 * imports the plain identifiers of the list; the records are compared whole, those names included.
 * A name the module does not export, or that the warm run's declaration from the record does not
 * carry, is a diagnostic in that run.
 *
 * Three runs of that probe: `--no-cache`; cold, under a fresh `--cache-root-only --cache-dir`; and
 * warm on the same root. The exit code, the stdout and the diagnostics (the stderr with the
 * `--time-phases` report removed) must be equal across the three, and all three must exit 0 where
 * the module imports (a module the record states an export list for, or a module a bare import
 * accepts): a probe the compiler refuses is not a cache reading. A unit the cold run wrote a record
 * for the warm run must hit (`cache.hit` in the report's rows for the unit, no `cache.miss` or
 * `cache.keymismatch`) and leave the record's bytes and modification time as the cold run wrote
 * them. A unit whose module cannot be imported alone (the rulesets fixture written to be refused)
 * or that the cache refuses to write (a unit whose graphs the record format cannot carry) has no
 * record to compare; the three runs must still agree, and their exit code is the module's refusal.
 *
 * The case runs under the plan runner (`test/plans/feat/compile/module_cache_stdlib_imports.plan.toml`,
 * its `imports.three_runs` entry of the fast layer), which hands it an install: it needs one (this
 * tree's `out/latest`, or `CAMEL_BIN`). Without one it says so and exits 3, because a machine that
 * never built the tree has measured nothing and a check that answers nothing must not read as a pass.
 */

import { spawnSync } from '../../../../scripts/lib/child-process.mjs'
import crypto from 'node:crypto'
import fs from 'node:fs'
import os from 'node:os'
import path from 'node:path'
import { fileURLToPath } from 'node:url'
import { parseRecord, readContainer } from '../../../tools/unit-cache-record.mjs'

const here = path.dirname(fileURLToPath(import.meta.url))
const repoRoot = path.resolve(here, '../../../..')
const camel =
    process.env.CAMEL_BIN ??
    path.join(repoRoot, 'out', 'latest', 'bin', process.platform === 'win32' ? 'camel.exe' : 'camel')

if (!fs.existsSync(camel)) {
    process.stdout.write(
        `module-cache-stdlib-imports: no camel binary at ${camel}, so nothing was measured and nothing is judged\n`
    )
    process.exit(3)
}
const home = path.dirname(path.dirname(camel))
const stdlib = path.join(home, 'stdlib')
const work = fs.mkdtempSync(path.join(os.tmpdir(), 'module-cache-stdlib-imports-'))

const checks = []
const readings = []
function check(name, holds, detail) {
    checks.push({ name, holds: Boolean(holds), detail: detail ?? '' })
}

const REPORT_START = '{"schema":1,'
/** The phase report the run printed at the end of its stderr, or null. */
function reportOf(stderr) {
    const at = stderr.indexOf(REPORT_START)
    if (at < 0) return null
    try {
        return JSON.parse(stderr.slice(at).trim())
    } catch {
        return null
    }
}
/** The stderr with the phase report removed: the diagnostics the run printed. */
function diagnosticsOf(stderr) {
    const at = stderr.indexOf(REPORT_START)
    return (at < 0 ? stderr : stderr.slice(0, at)).trim()
}

let runCount = 0
/** One run of the install's camel in `dir`; a run that is killed at the timeout answers null. */
function run(dir, args) {
    runCount += 1
    return spawnSync(camel, args, {
        cwd: dir,
        encoding: 'utf-8',
        env: { ...process.env, CAMEL_HOME: home },
        timeout: 120000,
    })
}

/** The module name a probe file is written for, and the files a record of it can be in. */
function probeText(moduleName, names) {
    const clause =
        names.length === 0 ? `import ${moduleName}` : `import { ${names.join(', ')} } from ${moduleName}`
    return `${clause}\n\nfunc main() {}\n`
}

/** The declaration catalogue rows of a container's record: one row string per declaration. */
function catalogueRowsOf(containerFile) {
    const record = parseRecord(readContainer(fs.readFileSync(containerFile)).record)
    const bytes = record.declaredInterface
    const at = bytes.indexOf('CAMELCMD')
    if (at < 0) throw new Error(`the record of ${path.basename(containerFile)} holds no declaration catalogue`)
    const count = bytes.readUInt32LE(at + 12)
    const rows = []
    let pos = at + 16
    for (let i = 0; i < count; i += 1) {
        const length = bytes.readUInt32LE(pos)
        pos += 4
        rows.push(bytes.subarray(pos, pos + length).toString('latin1'))
        pos += length
    }
    return rows
}

/** The form words of a row that state the module exports an entity under the name. */
const NOT_EXPORTED_FORMS = new Set(['none', 'skip', 'unresolved'])
/** The names the catalogue rows mark as exported, sorted; a row's `forms` entry says the form. */
function exportedNamesOf(rows) {
    const exported = new Set()
    for (const row of rows) {
        const fields = {}
        for (const piece of row.split(' ')) {
            const equals = piece.indexOf('=')
            if (equals > 0) fields[piece.slice(0, equals)] = piece.slice(equals + 1)
        }
        const names = (fields.names ?? '').split(',').filter(Boolean)
        const forms = (fields.forms ?? '').split(',').filter(Boolean)
        for (const name of names) {
            const form = forms.find((one) => one.startsWith(`${name}:`))
            if (form === undefined || NOT_EXPORTED_FORMS.has(form.slice(name.length + 1))) continue
            exported.add(name)
        }
    }
    return [...exported].sort()
}

/** The names a probe can write in an import list: the plain identifiers. */
function importableNamesOf(names) {
    return names.filter((name) => /^[A-Za-z_][A-Za-z0-9_]*$/.test(name))
}

/**
 * The record a run wrote for `stem` under `cacheDir`: a cache root names it `<stem>-<hash>.cmc`.
 * Returns the paths that match; an empty list is a unit that wrote no record.
 */
function cacheRecordsOf(cacheDir, stem) {
    if (!fs.existsSync(cacheDir)) return []
    return fs
        .readdirSync(cacheDir)
        .filter((file) => file.endsWith('.cmc') && file.startsWith(`${stem}-`))
        .sort()
        .map((file) => path.join(cacheDir, file))
}

/** A record file's identity: its plain bytes and its modification time. */
function snapshotOf(file) {
    const bytes = fs.readFileSync(file)
    return {
        bytes,
        mtimeMs: fs.statSync(file).mtimeMs,
        digest: crypto.createHash('sha256').update(bytes).digest('hex'),
    }
}

/** The cache rows the report holds for one unit, its pending-row reads left out. */
function cacheFateOf(stderr, unit) {
    const report = reportOf(stderr)
    if (report === null) return null
    return (report.phases ?? [])
        .filter((row) => row.detail === unit || (row.detail ?? '').startsWith(`${unit} `))
        .map((row) => row.name)
        .filter((name) => name.startsWith('cache.') && !name.startsWith('cache.pending'))
}

// The install's standard library: the flat module files and the ruleset modules.
const flatFiles = fs.existsSync(stdlib)
    ? fs
          .readdirSync(stdlib)
          .filter((file) => file.endsWith('.cml'))
          .sort()
    : []
const rulesetDir = path.join(stdlib, 'rulesets')
const rulesetFiles = fs.existsSync(rulesetDir)
    ? fs
          .readdirSync(rulesetDir)
          .filter((file) => file.endsWith('.cml'))
          .sort()
    : []
const modules = [
    ...flatFiles.map((file) => {
        const stem = file.slice(0, -'.cml'.length)
        return {
            name: stem,
            stem,
            source: path.join(stdlib, file),
            installRecord: path.join(stdlib, '__cmc__', `${stem}.cmc`),
        }
    }),
    ...rulesetFiles.map((file) => {
        const stem = file.slice(0, -'.cml'.length)
        return {
            name: `rulesets.${stem}`,
            stem,
            source: path.join(rulesetDir, file),
            installRecord: path.join(rulesetDir, '__cmc__', `${stem}.cmc`),
        }
    }),
]

check(
    `the module list is the install's standard library: its root holds ${flatFiles.length} module file(s) and its rulesets ${rulesetFiles.length}`,
    flatFiles.length > 0 && rulesetFiles.length > 0 && modules.every((one) => fs.existsSync(one.source)),
    `stdlib ${stdlib}, flat ${JSON.stringify(flatFiles)}, rulesets ${JSON.stringify(rulesetFiles)}`
)

const cached = []
const uncached = []
const refused = []
const readErrors = []

for (const mod of modules) {
    const dir = path.join(work, mod.name.replace(/\./g, '_'))
    fs.mkdirSync(dir, { recursive: true })
    const probe = path.join(dir, 'probe.cml')

    // The export list the install's own precompile wrote beside the module's source, or the list a
    // discovery run writes when it kept none.
    let expected = null
    let discoveryNote = ''
    let importsBare = false
    if (fs.existsSync(mod.installRecord)) {
        importsBare = true
        try {
            expected = exportedNamesOf(catalogueRowsOf(mod.installRecord))
        } catch (error) {
            readErrors.push(`${mod.name}: the install record does not read back (${error.message})`)
        }
    }
    if (expected === null) {
        const discoveryDir = path.join(dir, 'discovery')
        fs.mkdirSync(discoveryDir, { recursive: true })
        const discoveryProbe = path.join(discoveryDir, 'probe.cml')
        fs.writeFileSync(discoveryProbe, probeText(mod.name, []))
        const discovery = run(discoveryDir, [
            '-vv',
            '--cache-root-only',
            '--cache-dir',
            path.join(discoveryDir, 'cache'),
            '--time-phases',
            discoveryProbe,
            'std::nop',
        ])
        if (discovery.status !== 0) {
            refused.push(mod.name)
            discoveryNote = `the module is refused at import (exit ${discovery.status})`
        } else {
            importsBare = true
            const found = cacheRecordsOf(path.join(discoveryDir, 'cache'), mod.stem)
            if (found.length === 1) {
                try {
                    expected = exportedNamesOf(catalogueRowsOf(found[0]))
                    discoveryNote = 'the export list is read from the record the discovery run wrote'
                } catch (error) {
                    readErrors.push(`${mod.name}: the discovery record does not read back (${error.message})`)
                    discoveryNote = `the discovery record does not read back (${error.message})`
                }
            } else {
                const why = /Module '[^']+' is not cached: ([^\r\n]*)/.exec(discovery.stderr)?.[1] ?? ''
                discoveryNote = `the unit is not cached (${why || 'no reason printed'})`
            }
        }
        if (expected === null && !refused.includes(mod.name)) uncached.push(mod.name)
    }

    const names = expected === null ? [] : importableNamesOf(expected)
    fs.writeFileSync(probe, probeText(mod.name, names))

    const cacheDir = path.join(dir, 'cache')
    const off = run(dir, ['--no-cache', '--time-phases', probe, 'std::nop'])
    const cold = run(dir, ['--cache-root-only', '--cache-dir', cacheDir, '--time-phases', probe, 'std::nop'])
    const coldRecords = cacheRecordsOf(cacheDir, mod.stem)
    const coldRecord = coldRecords.length === 1 ? snapshotOf(coldRecords[0]) : null
    const hot = run(dir, ['--cache-root-only', '--cache-dir', cacheDir, '--time-phases', probe, 'std::nop'])
    const hotRecord = coldRecords.length === 1 ? snapshotOf(coldRecords[0]) : null

    const exits = [off.status, cold.status, hot.status]
    const diagnostics = [off.stderr, cold.stderr, hot.stderr].map(diagnosticsOf)
    const outputs = [off.stdout, cold.stdout, hot.stdout]
    const agree =
        exits[0] === exits[1] &&
        exits[1] === exits[2] &&
        diagnostics[0] === diagnostics[1] &&
        diagnostics[1] === diagnostics[2] &&
        outputs[0] === outputs[1] &&
        outputs[1] === outputs[2]
    check(
        importsBare
            ? `${mod.name}: the cache off, cold and warm runs exit 0 and agree on the diagnostics and the output`
            : `${mod.name}: the cache off, cold and warm runs agree on the exit code, the diagnostics and the output`,
        agree && (!importsBare || exits.every((one) => one === 0)),
        `exit ${exits.join('/')}, diagnostics ${JSON.stringify(diagnostics)}, output ${JSON.stringify(outputs)}`
    )

    const recordInCache = coldRecord !== null
    let recordReading = ''
    let listHolds = null
    let hit = null
    let kept = null
    if (expected !== null) {
        let coldList = null
        let coldReads = ''
        if (recordInCache) {
            try {
                coldList = exportedNamesOf(catalogueRowsOf(coldRecords[0]))
            } catch (error) {
                coldReads = `the cold record does not read back (${error.message})`
            }
        }
        listHolds = coldList !== null && JSON.stringify(coldList) === JSON.stringify(expected)
        const fate = cacheFateOf(hot.stderr, mod.name) ?? []
        hit = fate.includes('cache.hit') && !fate.includes('cache.miss') && !fate.includes('cache.keymismatch')
        kept =
            coldRecord !== null &&
            hotRecord !== null &&
            coldRecord.digest === hotRecord.digest &&
            coldRecord.mtimeMs === hotRecord.mtimeMs
        if (recordInCache) cached.push(mod.name)
        check(
            `${mod.name}: the exported names the probe imports (${names.length} of ${expected.length}) are the cold record's list, and the warm run hits the unit without rewriting its record`,
            recordInCache && listHolds && hit && kept,
            `cold record ${recordInCache ? coldRecords[0] : 'none'} (${coldReads}), expected ${expected.length} name(s), ` +
                `cold list ${coldList === null ? 'unread' : coldList.length}, fate ${JSON.stringify(fate)}, ` +
                `record ${kept ? 'kept' : 'moved'} (${coldRecord?.digest ?? 'none'} ${hotRecord?.digest ?? 'none'})`
        )
        recordReading =
            ` exports=${expected.length} probe=${names.length}` +
            (recordInCache
                ? ` cold-exports=${listHolds ? 'same' : 'DIFFERENT'} hot=${hit ? 'hit' : 'MISS'} record=${kept ? 'kept' : 'REWRITTEN'}`
                : ' record=none')
    } else {
        recordReading = ` exports=none (${discoveryNote})`
    }
    readings.push(
        `${mod.name}: off=${off.status} cold=${cold.status} hot=${hot.status}${recordReading}`
    )
}

check(
    `every module of the install was run in the three modes: ${modules.length} module(s), ${modules.length * 3} compared run(s) of ${runCount}`,
    modules.length > 0 && readings.length === modules.length && runCount >= modules.length * 3,
    `modules ${modules.length}, readings ${readings.length}, runs ${runCount}`
)
check(
    'every record this test read back states a declaration catalogue: 0 unreadable of the records it opened',
    readErrors.length === 0,
    readErrors.join('; ')
)
check(
    `each module's export list is read from a record or its absence is explained: ${cached.length} cached, ` +
        `${uncached.length} not cached, ${refused.length} refused at import`,
    cached.length + uncached.length + refused.length === modules.length &&
        (cached.length > 0 || modules.length === 0),
    `cached ${JSON.stringify(cached)}, not cached ${JSON.stringify(uncached)}, refused ${JSON.stringify(refused)}`
)

fs.rmSync(work, { recursive: true, force: true })

for (const line of readings) process.stdout.write(`      ${line}\n`)
let failed = 0
for (const one of checks) {
    if (!one.holds) failed += 1
    process.stdout.write(`${one.holds ? 'ok  ' : 'FAIL'}  ${one.name}${one.holds ? '' : `\n      ${one.detail}`}\n`)
}
process.stdout.write(`module-cache-stdlib-imports: ${checks.length} checks, ${failed} failed\n`)
process.stdout.write(
    failed === 0 ? 'module-cache-stdlib-imports: ok\n' : 'module-cache-stdlib-imports: failed\n'
)
process.exit(failed === 0 ? 0 : 1)
