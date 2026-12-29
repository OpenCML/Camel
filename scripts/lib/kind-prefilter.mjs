// Copyright (c) the OpenCML Organization
// SPDX-License-Identifier: MIT

/**
 * The prefilter that decides whether a unit has to be dumped at all: a unit whose own text, or the
 * text of a repository header it includes, names no kind cannot hold a switch over the stored kind --
 * the arms of a switch need the enumerators, so the compiler has to have read a file that names them
 * -- and the dump of such a unit is a minute of the compiler's time for a reading of nothing.
 *
 * The saving is only as good as its two halves:
 *
 *   the token list   one place, `KIND_TOKENS`. A file that holds none of the spellings names none of
 *                    the enumerators, however a switch writes the case labels. Every spelling added
 *                    makes the prefilter read more units and never fewer, so the list is a saving and
 *                    not a judgement: a spelling somebody forgets here can only cost time.
 *
 *   the closure      every repository header the unit includes, transitively, resolved with the
 *                    unit's own include flags. A directive that cannot be resolved -- a macro, a
 *                    computed name, a header that is not where the flags say -- makes the closure
 *                    *unknown*, and an unknown closure keeps the unit. That is the conservative
 *                    half: a prefilter that skipped a unit because it could not read the include
 *                    graph would be the quiet guard, and its output would look exactly like a
 *                    reading that found less.
 *
 * A path outside the tree is where the search stops: the standard library and the compiler's own
 * headers cannot declare this enum, so nothing beyond them can name it.
 */
import fs from 'node:fs'
import path from 'node:path'

/**
 * The spellings that put a kind's name into a file's text: the enum's own name and the header that
 * declares it.
 */
export const KIND_TOKENS = ['GCNodeKind', 'node_kind']

/**
 * The directories an include is looked up in: a quoted include is looked for beside the including
 * file and then in `-iquote`/`-I`, an angled one only in `-I`/`-isystem`.
 */
export function includeDirsOf(flags) {
    const quotes = []
    const angles = []
    for (let index = 0; index < flags.length; index += 1) {
        const word = flags[index]
        if (word === '-I' || word === '-iquote' || word === '-isystem') {
            const value = flags[index + 1]
            if (value !== undefined) {
                quotes.push(value)
                if (word !== '-iquote') angles.push(value)
            }
            index += 1
            continue
        }
        if (word.startsWith('-I') && word.length > 2) {
            quotes.push(word.slice(2))
            angles.push(word.slice(2))
        }
    }
    return { quotes, angles }
}

/** Whether a file's own text names a kind. A file that cannot be read is kept, not skipped. */
export function textNamesKind(file) {
    let text
    try {
        text = fs.readFileSync(file, 'utf8')
    } catch {
        return true
    }
    return KIND_TOKENS.some((token) => text.includes(token))
}

/**
 * The include graph of one tree, read once: thousands of units include the same few hundred headers,
 * so a file's directives are taken from its text once, and what they name is looked up once for each
 * set of include directories. A reader holds what it read, so it answers for the tree as it stood; a
 * caller that changes files makes another one.
 */
export function includeReader(root) {
    const directives = new Map()
    const present = new Map()
    const named = new Map()
    const exists = (file) => {
        let answer = present.get(file)
        if (answer === undefined) present.set(file, (answer = fs.existsSync(file)))
        return answer
    }
    /** What a file's text includes: `{ quoted, name }` each, `null` for a computed one; a file that
     *  cannot be read has none to give. */
    const directivesOf = (file) => {
        let answer = directives.get(file)
        if (answer !== undefined) return answer
        try {
            answer = [...fs.readFileSync(file, 'utf8').matchAll(/^[ \t]*#[ \t]*include\b(.*)$/gm)].map((line) => {
                const directive = line[1].match(/^\s*([<"])([^>"]*)[>"]/)
                return directive === null ? null : { quoted: directive[1] === '"', name: directive[2] }
            })
        } catch {
            answer = null
        }
        directives.set(file, answer)
        return answer
    }
    const lookUp = (within, name) => {
        for (const dir of within) {
            const candidate = path.resolve(root, dir, name)
            if (exists(candidate)) return candidate
        }
        return null
    }
    /** The repository headers a file includes itself, and whether one of its directives is unknown. */
    const direct = (file, dirs, known) => {
        const already = known.get(file)
        if (already !== undefined) return already
        const answer = { files: [], unknown: false }
        const written = directivesOf(file)
        if (written === null) answer.unknown = true
        for (const one of written ?? []) {
            // `#include SOMETHING_COMPUTED`: which header this names is not in the text. A header not
            // found is a standard-library one if the include path says so, and the same not-found is
            // what a repository header outside the flags looks like: the two cannot be told apart
            // here, so the closure is unknown and the unit is read.
            const beside = one?.quoted ? path.resolve(path.dirname(file), one.name) : null
            const found =
                one === null ? null : beside !== null && exists(beside) ? beside : dirs.found(one.quoted, one.name)
            if (found === null) {
                answer.unknown = true
                continue
            }
            const rel = path.relative(root, found)
            if (!rel.startsWith('..') && !path.isAbsolute(rel)) answer.files.push(found)
        }
        known.set(file, answer)
        return answer
    }
    return {
        /** The repository headers `file` includes, transitively, and whether the closure is unknown. */
        closure(file, dirs) {
            const key = JSON.stringify([dirs.quotes, dirs.angles])
            let known = named.get(key)
            if (known === undefined) {
                const answers = new Map()
                const found = (quoted, name) => {
                    const asked = `${quoted ? '"' : '<'}${name}`
                    let answer = answers.get(asked)
                    if (answer === undefined) answers.set(asked, (answer = lookUp(quoted ? dirs.quotes : dirs.angles, name)))
                    return answer
                }
                named.set(key, (known = { edges: new Map(), dirs: { found } }))
            }
            const files = new Set()
            let unknown = false
            const waiting = [file]
            while (waiting.length > 0) {
                const step = direct(waiting.pop(), known.dirs, known.edges)
                if (step.unknown) unknown = true
                for (const one of step.files) {
                    if (one === file || files.has(one)) continue
                    files.add(one)
                    waiting.push(one)
                }
            }
            return { files, unknown }
        },
    }
}

/** The closure of one file, for a caller that asks about one. */
export function repoIncludes(root, file, dirs, reader = includeReader(root)) {
    return reader.closure(file, dirs)
}

/**
 * Whether the reader has to dump this unit: its own text names a kind, or a repository header it
 * includes does; and any doubt about the closure is a reason to read, not to skip. The second half is
 * what keeps a unit whose own text says only `switch (k)` -- through an alias, a macro, or a
 * `using enum` in a header -- inside the reading.
 */
export function mayHoldSwitch(root, file, flags, reader = includeReader(root)) {
    if (textNamesKind(file)) return true
    const closure = reader.closure(file, includeDirsOf(flags))
    if (closure.unknown) return true
    for (const one of closure.files) if (textNamesKind(one)) return true
    return false
}
/**
 * The files a change can reach through an include: a source or a header, in the spellings a
 * repository header takes. A changed page, plan or script is not named by any `#include`, so a
 * change made only of those touches no unit and the closure of no unit has to be walked for it.
 */
const INCLUDABLE = /\.(?:c|cc|cpp|cxx|h|hh|hpp|hxx|inc|inl|ipp|tpp|def)$/i

/** Whether a file's own text writes a `switch`. A file that cannot be read writes none. */
function writesSwitch(file) {
    try {
        return /\bswitch\b/.test(fs.readFileSync(file, 'utf8'))
    } catch {
        return false
    }
}

/**
 * The units to read for a change. A change can only have written a switch in a file it touches, so
 * the question is about the changed files whose text holds a `switch`, and one unit that compiles
 * such a file answers it: the other units that include a changed header would print the same
 * switches again. A source is its own unit. A header takes a unit already chosen when that one
 * includes it, and otherwise the unit with the smallest include closure that does.
 *
 * `units` are `{ file, flags }`; `changed` is the set of changed paths relative to the tree, with
 * `/` separators. The answer is the chosen units, the changed files that hold a `switch`, and those
 * of them that no unit compiles.
 */
export function unitsForChange(root, units, changed, reader = includeReader(root)) {
    const relOf = (one) => path.relative(root, one).split(path.sep).join('/')
    const asked = [...changed].filter((rel) => INCLUDABLE.test(rel) && writesSwitch(path.resolve(root, rel))).sort()
    if (asked.length === 0) return { chosen: [], asked, uncovered: [] }
    const reached = units.map((unit) => {
        const files = new Set([relOf(unit.file)])
        for (const one of reader.closure(unit.file, includeDirsOf(unit.flags)).files) files.add(relOf(one))
        return { unit, own: relOf(unit.file), files }
    })
    const chosen = new Set(reached.filter((one) => asked.includes(one.own)))
    const uncovered = []
    for (const rel of asked) {
        if ([...chosen].some((one) => one.files.has(rel))) continue
        const holders = reached.filter((one) => one.files.has(rel))
        if (holders.length === 0) uncovered.push(rel)
        else chosen.add(holders.reduce((best, one) => (one.files.size < best.files.size ? one : best)))
    }
    return { chosen: [...chosen].map((one) => one.unit), asked, uncovered }
}
