#!/usr/bin/env node
// Copyright (c) the OpenCML Organization
// SPDX-License-Identifier: MIT

/**
 * How many translation units a header pulls in, and how often the header changed lately.
 *
 * A header is expensive in proportion to two things: the number of translation units that include
 * it (change it and they all rebuild) and the number of commits that touched it (how often that
 * price was actually paid). The acceptance criterion for splitting headers back by role ranks the
 * headers of `src/kernel/include` and `src/compile` by the product of the two, and asks the first
 * ten to either lose half their translation units or say why not.
 *
 * The fan-out comes from the dependency record a build already wrote: `ninja -t deps` prints, for
 * every object file, the paths its compilation read. Reading it costs milliseconds and compiles
 * nothing. The change count comes from `git log --since=<window> --name-only`.
 *
 * Two things disturb that count and are named in the reading rather than left to be discovered: a
 * shallow clone's boundary commits have no parent here, so each lists the whole tree and adds one
 * change to every header (forty-three of them put a floor under the ranking and made a header
 * edited fifty-one times read as fifteen), and a merge writes nothing of its own while a merge of
 * two sides that share no history lists the whole tree as well. Both are left out; `--base`
 * defaults to the tree the dependency record was built from, so the fan-out and the count describe
 * the same sources.
 *
 * Usage:
 *   node scripts/header-fanout.mjs --build build
 *   node scripts/header-fanout.mjs --build build --config RelWithDebInfo --top 20
 *   node scripts/header-fanout.mjs --build build --format tsv --out <file>
 *   node scripts/header-fanout.mjs --build build --compare <baseline.tsv>
 *
 * Options:
 *   --build <dir>     a directory a build already ran in (repeatable; one row set per directory)
 *   --config <name>   read `build-<name>.ninja` instead of guessing which manifest the record fits
 *   --since <spec>    the change window, as `git log` reads it (default `14.days`)
 *   --base <rev>      the commits the window counts (default `HEAD`)
 *   --roots <a,b>     the header roots to report (default `src/kernel/include,src/compile`)
 *   --top <n>         how many rows the ranking prints (default 10; `0` prints every header)
 *   --format <form>   `markdown` (default) or `tsv`
 *   --out <file>      write the table there as well as to stdout
 *   --compare <file>  read a table this tool wrote earlier and say, header by header, whether the
 *                     fan-out halved -- the criterion, applied to two readings of the same tree
 *   --json            print the reading as JSON instead of a table
 *   --verbose         list the manifests that were tried and how many blocks each answered with
 *
 * A multi-config build directory keeps one manifest per configuration and one dependency record
 * shared by all of them. Which configuration the record belongs to is not written down anywhere, so
 * `-t deps` answers with no lines at all when the manifest does not carry the outputs the record
 * names, and it exits 0 while doing it: a wrong manifest looks exactly like an empty record. Every
 * `build-*.ninja` is therefore tried, and the ones that answer are reported: two configurations are
 * two readings, never one row averaged over both. A build directory whose manifests all answer with
 * nothing is refused, with the record's size, rather than reported as "no header is included
 * anywhere".
 *
 * The change count is taken from one walk of the commits in the window, reading each commit's own
 * name list -- not from `git log -- <header>`. A path-limited log simplifies history away: it stops
 * following a side branch whose merge came out matching the other side, so commits that did edit
 * the header go unlisted -- `src/kernel/include/camel/runtime/graph.h` is edited fifty-one times in
 * the window and reads as twenty-six, `src/compile/src/gir/builder.h` a hundred and thirty-eight
 * times and reads as twenty-six -- and asking for `--full-history` to undo that walks the whole
 * history instead, where `--since` stops limiting anything (the same two headers then read as
 * fifty-eight and eighty-two, all-time counts). A walk with no path limit has neither failure:
 * every commit in the window is visited and its own list is read.
 */

import fs from "node:fs";
import path from "node:path";
import { execFileSync } from "./lib/child-process.mjs";
import { fileURLToPath } from "node:url";

const root = path.resolve(path.dirname(fileURLToPath(import.meta.url)), "..")
const argv = process.argv.slice(2)

const option = (name, fallback) => {
    const at = argv.indexOf(name)
    return at >= 0 && at + 1 < argv.length ? argv[at + 1] : fallback
}
const every = (name) => {
    const found = []
    for (let at = 0; at < argv.length - 1; at += 1) if (argv[at] === name) found.push(argv[at + 1])
    return found
}
const flag = (name) => argv.includes(name)

const since = option("--since", "14.days")
const askedBase = option("--base", null)
const top = Number(option("--top", "10"))
const format = option("--format", "markdown")
const out = option("--out", null)
const compare = option("--compare", null)
const wantedConfig = option("--config", null)
const roots = option("--roots", "src/kernel/include,src/compile")
    .split(",")
    .map((one) => one.trim().replace(/\\/g, "/").replace(/\/+$/, ""))
    .filter(Boolean)
const buildDirs = every("--build")

const die = (message) => {
    process.stderr.write(`header-fanout: ${message}\n`)
    process.exit(2)
}

if (buildDirs.length === 0) {
    die(
        "no build directory: pass --build <dir> for a directory a build already ran in " +
            "(its .ninja_deps is what is read; nothing is compiled)",
    )
}
if (!["markdown", "tsv"].includes(format)) die(`--format ${format}: only markdown and tsv are written`)
if (!Number.isInteger(top) || top < 0) die(`--top ${option("--top", "")}: a whole number, or 0 for every header`)

const ninja = process.env.NINJA ?? "ninja"

/// The dependency record a build writes. Empty or missing means no build ran here, which is a
/// different answer from "every header is cheap": refuse instead of printing an empty table.
const depsRecord = (dir) => path.join(dir, ".ninja_deps")

/// The manifests a build directory holds. A single-config directory has `build.ninja` and no
/// `build-<name>.ninja`; a multi-config one has both, and `build.ninja` is the default
/// configuration -- trying it is harmless, it simply answers with nothing when the record belongs
/// elsewhere.
const manifestsOf = (dir) => {
    const names = fs.readdirSync(dir).filter((name) => /^build(-[A-Za-z0-9_]+)?\.ninja$/.test(name))
    const ordered = names.filter((name) => name !== "build.ninja").sort()
    if (names.includes("build.ninja")) ordered.push("build.ninja")
    return ordered
}

/// `ninja -t deps` for one manifest, as `[output, dependency]` pairs. It exits 0 and prints nothing
/// when the manifest does not carry the outputs the record names, so an empty answer is not proof
/// that the record is empty.
const readManifest = (dir, manifest) => {
    let text
    try {
        text = execFileSync(ninja, ["-C", dir, "-f", manifest, "-t", "deps"], {
            encoding: "utf8",
            maxBuffer: 256 * 1024 * 1024,
            stdio: ["ignore", "pipe", "pipe"],
        })
    } catch (error) {
        return { manifest, pairs: [], error: error.message.split("\n")[0] }
    }
    const pairs = []
    let output = null
    let count = 0
    for (const line of text.split("\n")) {
        if (!line) continue
        if (!/^\s/.test(line)) {
            const colon = line.indexOf(": #deps ")
            output = colon > 0 ? line.slice(0, colon) : null
            if (output) count += 1
            continue
        }
        if (output === null) continue
        pairs.push([output, line.trim()])
    }
    return { manifest, pairs, blocks: count }
}

/// A path as the record spells it is absolute (the tree that built it), so the part from the first
/// watched root onward is the part this reading is about. That keeps a reading taken in one
/// checkout usable beside a later one taken in another.
const repoPath = (absolute) => {
    const normal = absolute.replace(/\\/g, "/")
    for (const one of roots) {
        const at = normal.indexOf(`/${one}/`)
        if (at >= 0) return normal.slice(at + 1)
        if (normal.startsWith(`${one}/`)) return normal
    }
    return null
}

/// Which checkout the build in <dir> was configured from, and what that checkout was at: a
/// dependency record describes the sources of the tree that wrote it, which is not necessarily the
/// tree this script runs in.
const builtTreeOf = (dir) => {
    let checkout = null
    try {
        const cache = fs.readFileSync(path.join(dir, "CMakeCache.txt"), "utf8")
        const found = cache.match(/^CMAKE_HOME_DIRECTORY:INTERNAL=(.+)$/m)
        if (found) checkout = found[1].trim().replace(/\\/g, path.sep)
    } catch {
        return null
    }
    let at = null
    try {
        at = execFileSync("git", ["-C", checkout, "rev-parse", "--short=10", "HEAD"], { encoding: "utf8" }).trim()
    } catch {
        at = null
    }
    return { checkout, at }
}

/// The tree the reading describes: the one the dependency record was built from, so that the
/// fan-out and the change count describe the same sources. A build directory with no readable
/// checkout, or a commit this repository does not know, falls back to this tree's `HEAD`.
const builtCache = new Map()
const builtTree = (dir) => {
    const resolved = path.resolve(dir)
    if (!builtCache.has(resolved)) builtCache.set(resolved, builtTreeOf(resolved))
    return builtCache.get(resolved)
}
const knownRev = (rev) => {
    try {
        execFileSync("git", ["-C", root, "cat-file", "-e", `${rev}^{commit}`], { stdio: "ignore" })
        return true
    } catch {
        return false
    }
}
const base = (() => {
    if (askedBase !== null) return askedBase
    for (const dir of buildDirs) {
        const built = builtTree(dir)
        if (built && built.at && knownRev(built.at)) return built.at
    }
    return "HEAD"
})()

/// One reading: for every configuration the dependency record answers for, the headers under the
/// watched roots and the set of translation units that include each.
const readBuildDir = (dir) => {
    const record = depsRecord(dir)
    if (!fs.existsSync(record)) die(`${dir} has no .ninja_deps: no build ran there, so there is no record to read`)
    const size = fs.statSync(record).size
    if (size === 0) die(`${dir}/.ninja_deps is empty: the build wrote no dependency record`)
    const built = builtTreeOf(dir)

    const wanted = wantedConfig === null ? manifestsOf(dir) : [wantedConfig]
    const readings = []
    for (const one of wanted) {
        const manifest = one.endsWith(".ninja") ? one : `build-${one}.ninja`
        if (!fs.existsSync(path.join(dir, manifest))) {
            if (wantedConfig !== null) die(`${dir} has no ${manifest}`)
            continue
        }
        const answered = readManifest(dir, manifest)
        const config = manifest.replace(/^build-?/, "").replace(/\.ninja$/, "") || "default"
        if (flag("--verbose")) {
            process.stderr.write(
                `header-fanout: ${dir} ${manifest} answered ${answered.blocks ?? 0} block(s)` +
                    `${answered.error ? ` (${answered.error})` : ""}\n`,
            )
        }
        if (!answered.pairs.length) continue
        /// A header's fan-out is the number of translation units that include it, so the unit is
        /// the object file: the same dependency listed twice for one output counts once.
        const units = new Map()
        for (const [output, dependency] of answered.pairs) {
            const relative = repoPath(dependency)
            if (relative === null) continue
            if (!/\.(h|hpp)$/.test(relative)) continue
            if (!units.has(relative)) units.set(relative, new Set())
            units.get(relative).add(output)
        }
        readings.push({ dir, manifest, config, units, built })
    }
    if (readings.length === 0) {
        die(
            `${dir}/.ninja_deps (${size} bytes) answered with no dependencies for any manifest ` +
                `(${wanted.join(", ")}). Pass --config <name> for the configuration the record belongs to`,
        )
    }
    return readings
}

/// A shallow clone records where its history was cut. Those boundary commits have no parent in the
/// object store, so git shows the entire tree as "added" by each of them: a count that took them in
/// would add one change to every header in the repository -- and, worse, would rank the headers by
/// that constant instead of by what was edited. They are left out and reported.
const shallowBoundary = () => {
    let at
    try {
        at = execFileSync("git", ["-C", root, "rev-parse", "--git-path", "shallow"], { encoding: "utf8" }).trim()
    } catch {
        return new Set()
    }
    const file = path.isAbsolute(at) ? at : path.join(root, at)
    try {
        return new Set(
            fs
                .readFileSync(file, "utf8")
                .split("\n")
                .map((one) => one.trim())
                .filter(Boolean),
        )
    } catch {
        return new Set()
    }
}
const boundary = shallowBoundary()

/// How many commits in the window wrote each path. A commit that touched a header twice (a rename
/// inside one commit, say) counts once: the question is how often the header moved, not how many
/// lines moved with it. Merges are left out on purpose: a merge writes nothing of its own, and a
/// merge whose sides do not share history answers with its whole tree, which would count every
/// header in the repository once per such merge and hide the headers that were actually edited.
const changeCounts = () => {
    let text
    try {
        text = execFileSync(
            "git",
            [
                "-C",
                root,
                "log",
                `--since=${since}`,
                "--no-merges",
                "--name-only",
                "--pretty=format:%x00%H",
                base,
                "--",
            ],
            { encoding: "utf8", maxBuffer: 256 * 1024 * 1024 },
        )
    } catch (error) {
        die(`git log failed in ${root}: ${error.message.split("\n")[0]}`)
    }
    const counted = new Map()
    for (const chunk of text.split("\0")) {
        const lines = chunk.split("\n")
        const sha = lines[0].trim()
        if (boundary.has(sha)) continue
        const paths = new Set(lines.slice(1).map((one) => one.trim()).filter(Boolean))
        for (const one of paths) counted.set(one, (counted.get(one) ?? 0) + 1)
    }
    return counted
}

const head = () => {
    try {
        return execFileSync("git", ["-C", root, "rev-parse", "--short=10", "HEAD"], { encoding: "utf8" }).trim()
    } catch {
        return "unknown"
    }
}

const changes = changeCounts()
const readings = buildDirs.flatMap((dir) => readBuildDir(path.resolve(dir)))

/// One row per (configuration, header). The score is the product the criterion ranks by; a header
/// that nobody changed lately has a score of 0 whatever its fan-out, which is the honest answer --
/// the price of its fan-out has not been paid in the window.
const rowsOf = (reading) =>
    [...reading.units.entries()]
        .map(([header, units]) => {
            const touched = changes.get(header) ?? 0
            return { config: reading.config, header, fanout: units.size, touched, score: units.size * touched }
        })
        .sort((left, right) => right.score - left.score || right.fanout - left.fanout || left.header.localeCompare(right.header))

const rank = (rows) => (top === 0 ? rows : rows.slice(0, top))

const provenance = [
    `tree ${head()}`,
    `change window --since=${since} over ${base}`,
    `roots ${roots.join(", ")}`,
    `deps read from ${buildDirs.map((dir) => path.resolve(dir)).join(", ")}`,
    ...readings
        .filter((reading, index, all) => all.findIndex((one) => one.dir === reading.dir) === index)
        .map((reading) =>
            reading.built && reading.built.at
                ? `deps built in ${reading.built.checkout} at ${reading.built.at}`
                : `deps built in ${reading.built?.checkout ?? "an unknown checkout"}`,
        ),
    boundary.size > 0
        ? `history is shallow: ${boundary.size} boundary commit(s) left out of the change count`
        : "history is complete",
].join("; ")

const markdown = () => {
    const parts = []
    for (const reading of readings) {
        const units = new Set()
        for (const included of reading.units.values()) for (const one of included) units.add(one)
        parts.push(`### ${reading.config} — ${reading.dir} (${reading.manifest})\n`)
        parts.push(
            `${units.size} translation units read, ${reading.units.size} headers under the roots: ` +
                `each header's units are the object files whose compilation read it.\n`,
        )
        parts.push("| # | header | units | commits | units × commits |")
        parts.push("| ---: | --- | ---: | ---: | ---: |")
        rank(rowsOf(reading)).forEach((row, index) => {
            parts.push(`| ${index + 1} | \`${row.header}\` | ${row.fanout} | ${row.touched} | ${row.score} |`)
        })
        parts.push("")
    }
    parts.push(`Reading: ${provenance}.`)
    parts.push(HOW_TO_JUDGE)
    return parts.join("\n") + "\n"
}

/// The table. `limit` is how many rows to print; a file written with `--out` holds every row, so
/// that a later reading can be compared header by header against it -- a baseline of only the first
/// ten could not say whether the eleventh header halved.
const tsv = (limit) => {
    const lines = ["rank\tconfig\theader\tunits\tcommits\tunits_x_commits\tmanifest"]
    for (const reading of readings) {
        const rows = rowsOf(reading)
        const shown = limit === 0 ? rows : rows.slice(0, limit)
        shown.forEach((row, index) => {
            lines.push(
                [index + 1, row.config, row.header, row.fanout, row.touched, row.score, reading.manifest].join("\t"),
            )
        })
    }
    lines.push(`# ${provenance}`)
    lines.push(`# ${HOW_TO_JUDGE}`)
    return lines.join("\n") + "\n"
}

/// The comparison the criterion needs, as a reading rather than a sentence: the same header in the
/// same configuration, before and after, and whether the fan-out came to half or less.
const compareTable = (file) => {
    const before = new Map()
    for (const line of fs.readFileSync(file, "utf8").split("\n")) {
        if (!line || line.startsWith("#") || line.startsWith("rank\t")) continue
        const fields = line.split("\t")
        if (fields.length < 6) continue
        before.set(`${fields[1]}|${fields[2]}`, Number(fields[3]))
    }
    const lines = ["# baseline units now ratio halved?"]
    const after = new Map()
    for (const reading of readings) {
        for (const [header, units] of reading.units) after.set(`${reading.config}|${header}`, units.size)
    }
    const keys = [...new Set([...before.keys(), ...after.keys()])].sort()
    for (const key of keys) {
        const [config, header] = key.split("|")
        const was = before.get(key)
        const now = after.get(key)
        if (was === undefined) {
            lines.push(`- ${config} ${header} — new in this reading, no baseline row`)
            continue
        }
        if (now === undefined) {
            lines.push(`- ${config} ${header} — ${was} -> gone from this reading (moved out of the roots?)`)
            continue
        }
        const ratio = now / was
        lines.push(`${was} ${now} ${ratio.toFixed(2)} ${ratio <= 0.5 ? "halved" : "not halved"} ${config}|${header}`)
    }
    return lines.join("\n") + "\n"
}

const HOW_TO_JUDGE =
    "A header meets the criterion when its unit count here is at most half its baseline count for " +
    "the same configuration (ratio <= 0.50); a header whose baseline row is missing, or whose " +
    "configuration is missing on one side, has no comparison and needs a reason instead."

const text = flag("--json")
    ? JSON.stringify(
          {
              provenance: { tree: head(), since, base, roots, builds: buildDirs.map((dir) => path.resolve(dir)) },
              readings: readings.map((reading) => ({
                  config: reading.config,
                  manifest: reading.manifest,
                  build: reading.dir,
                  rows: rank(rowsOf(reading)),
              })),
          },
          null,
          4,
      ) + "\n"
    : compare
      ? compareTable(compare)
      : format === "tsv"
        ? tsv(top)
        : markdown()

process.stdout.write(text)
if (out) {
    fs.mkdirSync(path.dirname(path.resolve(out)), { recursive: true })
    /// A file is a baseline: every row goes in it, so a later reading can be compared row by row
    /// against the same set of headers.
    fs.writeFileSync(path.resolve(out), format === "tsv" && !compare && !flag("--json") ? tsv(0) : text)
    process.stderr.write(`header-fanout: wrote ${path.resolve(out)}\n`)
}