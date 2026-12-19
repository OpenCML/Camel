// Copyright (c) the OpenCML Organization
// SPDX-License-Identifier: MIT

/**
 * A byte-level reader of the compiler's `-ast-dump=json` for one thing: the `SwitchStmt` nodes.
 *
 * `scripts/check-node-kind-switch.mjs` needs, from a dump that can run past a gigabyte, only the
 * switches whose condition is the stored-kind enum, the file each one is written in, its first
 * line and column, and how many `case`/`default` statements belong to it. Turning every character
 * of the document into a JS value is what made one unit take tens of seconds on one core, so this
 * scanner does not: it walks the bytes of the chunks as they arrive, steps over strings with
 * `Buffer.indexOf`, keeps a small typed-array stack of the objects that are open, and builds a JS
 * object only for an object whose `kind` is `SwitchStmt`. Everything else is read just far enough
 * to keep the three things the answer depends on:
 *
 *   structure  every object and array that opens has to close, and no string may be left open, so a
 *              dump cut off mid-write is told apart from a whole one (`finish().whole`);
 *   file       clang prints `file` only where the file changes, so the file in force is carried from
 *              node to node and a switch without one of its own inherits it;
 *   kind       the `kind` of every object, because the arms of a switch are the `CaseStmt` and
 *              `DefaultStmt` objects whose nearest enclosing switch it is.
 *
 * The rules of which key means what are the ones the character-by-character reader had, and they
 * were measured on the compiler's output rather than assumed:
 *
 *   - a node's location is `"loc": {...}` when it is in a macro and `"range": {"begin": {...}}`
 *     otherwise, so a `file`, `line` or `col` counts for a node only when it sits directly in an
 *     object introduced by `loc` (the node is the parent) or by `begin`/`end` (the node is the
 *     grandparent); one under `spellingLoc`, `expansionLoc` or `includedFrom` is not the node's;
 *   - the condition's type is the first two `qualType`/`desugaredQualType` strings found in an
 *     object introduced by `type` inside the switch, and exactly two: without the cap a switch over
 *     something else collected a `GCNodeKind` seen anywhere in its body.
 */

const SWITCH_KIND = 1
const CASE_KIND = 2
const DEFAULT_KIND = 3

// What the last key seen asks of the value that follows it (and, for an object, what introduced it).
const KEY_KIND = 1
const KEY_FILE = 2
const KEY_LINE = 3
const KEY_COL = 4
const KEY_QUAL = 5
const KEY_LOC = 6
const KEY_BEGIN = 7
const KEY_END = 8
const KEY_TYPE = 9

const ascii = (text) => Buffer.from(text, 'latin1')
const WORDS = {
    kind: ascii('kind'),
    file: ascii('file'),
    line: ascii('line'),
    col: ascii('col'),
    loc: ascii('loc'),
    begin: ascii('begin'),
    end: ascii('end'),
    type: ascii('type'),
    qualType: ascii('qualType'),
    desugaredQualType: ascii('desugaredQualType'),
    SwitchStmt: ascii('SwitchStmt'),
    CaseStmt: ascii('CaseStmt'),
    DefaultStmt: ascii('DefaultStmt'),
}

/** Whether `buffer[start ..]` holds exactly the bytes of `word`; the caller has checked the length. */
function same(buffer, start, word) {
    for (let at = 0; at < word.length; at += 1) if (buffer[start + at] !== word[at]) return false
    return true
}

function keyCodeOf(buffer, start, length) {
    switch (length) {
        case 3:
            if (same(buffer, start, WORDS.col)) return KEY_COL
            if (same(buffer, start, WORDS.loc)) return KEY_LOC
            if (same(buffer, start, WORDS.end)) return KEY_END
            return 0
        case 4:
            if (same(buffer, start, WORDS.kind)) return KEY_KIND
            if (same(buffer, start, WORDS.file)) return KEY_FILE
            if (same(buffer, start, WORDS.line)) return KEY_LINE
            if (same(buffer, start, WORDS.type)) return KEY_TYPE
            return 0
        case 5:
            return same(buffer, start, WORDS.begin) ? KEY_BEGIN : 0
        case 8:
            return same(buffer, start, WORDS.qualType) ? KEY_QUAL : 0
        case 17:
            return same(buffer, start, WORDS.desugaredQualType) ? KEY_QUAL : 0
        default:
            return 0
    }
}

function nodeKindOf(buffer, start, length) {
    if (length === 10 && same(buffer, start, WORDS.SwitchStmt)) return SWITCH_KIND
    if (length === 8 && same(buffer, start, WORDS.CaseStmt)) return CASE_KIND
    if (length === 11 && same(buffer, start, WORDS.DefaultStmt)) return DEFAULT_KIND
    return 0
}

/** The text of a string token's content; the rare token with an escape goes through the JSON decoder. */
function textOf(buffer, start, end) {
    let escaped = false
    for (let at = start; at < end; at += 1) {
        if (buffer[at] === 0x5c) {
            escaped = true
            break
        }
    }
    if (!escaped) return buffer.toString('utf8', start, end)
    try {
        return JSON.parse(`"${buffer.toString('utf8', start, end)}"`)
    } catch {
        return buffer.toString('utf8', start, end)
    }
}

/**
 * The index of the quote that closes the string whose content starts at `from`, or -1. A byte loop
 * and not `Buffer.indexOf`: most strings in a dump are a few bytes long, and a call into the runtime
 * costs more than the walk.
 */
function closingQuote(buffer, from, size) {
    for (let at = from; at < size; at += 1) {
        const byte = buffer[at]
        if (byte === 0x22) return at
        if (byte === 0x5c) at += 1
    }
    return -1
}

/**
 * The lines of the reader's stderr that say the parse did not finish. `warning:` is not one of them:
 * a warning is a reading that happened and a complaint about it. The two shapes clang prints are
 * `<file>:<line>:<col>: error: ...` and a bare `fatal error: ...`; both start at a line's own text,
 * so a diagnostic quoted inside a note is not counted twice.
 */
export function parseErrorsIn(stderrText) {
    return String(stderrText ?? '')
        // A diagnostic's `error:` is not at the start of a line when the compiler coloured it, and a
        // colour code in front of the word made this miss exactly the diagostics it exists to find:
        // measured, `\u001b[0m\u001b[0;1;31mfatal error: ...` matched nothing at all.
        .split('\n')
        .map((line) => line.replace(/\u001b\[[0-9;]*m/g, '').trimEnd())
        .filter((line) => /^(?:.*?:\d+:\d+: )?(?:fatal )?error:/.test(line))
        .slice(0, 3)
}

export class DumpScanner {
    /** @param {RegExp} storedKind matches a condition type that names the enum the census is about */
    constructor(storedKind) {
        this.storedKind = storedKind
        this.carry = null
        this.depth = 0
        this.capacity = 1024
        this.owner = new Uint8Array(this.capacity)
        this.kind = new Uint8Array(this.capacity)
        this.inherited = new Int32Array(this.capacity)
        this.frames = new Array(this.capacity).fill(null)
        this.switches = []
        this.arrays = 0
        this.pending = 0
        this.files = [null]
        this.fileIds = new Map()
        this.currentFile = 0
        this.sawObject = false
        this.unopened = false
        this.records = []
        this.ordinal = 0
    }

    grow() {
        const bigger = this.capacity * 2
        const widen = (Type, old) => {
            const next = new Type(bigger)
            next.set(old)
            return next
        }
        this.owner = widen(Uint8Array, this.owner)
        this.kind = widen(Uint8Array, this.kind)
        this.inherited = widen(Int32Array, this.inherited)
        const frames = new Array(bigger).fill(null)
        for (let at = 0; at < this.capacity; at += 1) frames[at] = this.frames[at]
        this.frames = frames
        this.capacity = bigger
    }

    /** The open switch an object `depth` frames down belongs to: its frame object, or null. */
    nodeFrame(top) {
        const owner = this.owner[top]
        const node = owner === KEY_LOC ? top - 1 : owner === KEY_BEGIN || owner === KEY_END ? top - 2 : -1
        return node
    }

    /** Takes the next piece of the document. Bytes of a token cut by the chunk wait for the next one. */
    write(chunk) {
        if (this.unopened) return
        let buffer = chunk
        if (this.carry !== null) {
            buffer = Buffer.concat([this.carry, chunk])
            this.carry = null
        }
        const size = buffer.length
        // The hot state is held in locals and written back where a method or the caller can see it.
        let depth = this.depth
        let pending = this.pending
        let owner = this.owner
        let kind = this.kind
        let at = 0
        while (at < size) {
            const byte = buffer[at]
            // Indentation is most of a pretty-printed dump, so a run of spaces is stepped over in one go.
            if (byte === 0x20) {
                at += 1
                while (at < size && buffer[at] === 0x20) at += 1
                continue
            }
            if (byte === 0x0a || byte === 0x0d || byte === 0x09) {
                at += 1
                continue
            }
            if (byte === 0x22) {
                const start = at + 1
                const end = closingQuote(buffer, start, size)
                if (end === -1) {
                    this.carry = buffer.subarray(at)
                    break
                }
                let after = end + 1
                let next = after < size ? buffer[after] : 0
                if (next === 0x20 || next === 0x0a || next === 0x0d || next === 0x09) {
                    do {
                        after += 1
                        next = after < size ? buffer[after] : 0
                    } while (next === 0x20 || next === 0x0a || next === 0x0d || next === 0x09)
                }
                if (after >= size) {
                    this.carry = buffer.subarray(at)
                    break
                }
                if (next === 0x3a) {
                    pending = keyCodeOf(buffer, start, end - start)
                    at = after + 1
                    continue
                }
                const key = pending
                pending = 0
                at = end + 1
                if (key === 0 || depth === 0) continue
                if (key === KEY_KIND) {
                    const found = nodeKindOf(buffer, start, end - start)
                    kind[depth - 1] = found
                    if (found === SWITCH_KIND) {
                        this.depth = depth
                        this.openSwitch(depth - 1)
                    }
                } else {
                    this.depth = depth
                    this.takeString(key, buffer, start, end)
                }
                continue
            }
            if (byte === 0x7b) {
                if (depth === this.capacity) {
                    this.grow()
                    owner = this.owner
                    kind = this.kind
                }
                owner[depth] = pending
                kind[depth] = 0
                this.inherited[depth] = this.currentFile
                this.frames[depth] = null
                depth += 1
                pending = 0
                this.sawObject = true
                at += 1
                continue
            }
            if (byte === 0x7d) {
                pending = 0
                at += 1
                if (depth === 0) {
                    this.unopened = true
                    break
                }
                depth -= 1
                const closed = kind[depth]
                if (closed === 0) continue
                if (closed === SWITCH_KIND) {
                    this.closeSwitch(this.frames[depth])
                    this.frames[depth] = null
                } else if (this.switches.length > 0) {
                    const enclosing = this.switches[this.switches.length - 1]
                    if (closed === CASE_KIND) enclosing.arms += 1
                    else enclosing.hasDefault = true
                }
                continue
            }
            if (byte === 0x2c) {
                pending = 0
                at += 1
                continue
            }
            if (byte === 0x5b) {
                this.arrays += 1
                pending = 0
                at += 1
                continue
            }
            if (byte === 0x5d) {
                this.arrays -= 1
                pending = 0
                at += 1
                if (this.arrays < 0) {
                    this.unopened = true
                    break
                }
                continue
            }
            if (byte >= 0x30 && byte <= 0x39 && (pending === KEY_LINE || pending === KEY_COL)) {
                let stop = at
                while (stop < size && buffer[stop] >= 0x30 && buffer[stop] <= 0x39) stop += 1
                if (stop >= size) {
                    this.carry = buffer.subarray(at)
                    break
                }
                this.depth = depth
                this.takeNumber(pending, Number(buffer.toString('latin1', at, stop)))
                pending = 0
                at = stop
                continue
            }
            at += 1
        }
        this.depth = depth
        this.pending = pending
    }

    openSwitch(top) {
        if (this.frames[top] !== null) return
        const frame = {
            where: null,
            line: null,
            column: null,
            inherited: this.inherited[top],
            condition: [],
            arms: 0,
            hasDefault: false,
        }
        this.frames[top] = frame
        this.switches.push(frame)
    }

    takeString(key, buffer, start, end) {
        const top = this.depth - 1
        if (key === KEY_FILE) {
            const node = this.nodeFrame(top)
            if (node < 0) return
            const name = textOf(buffer, start, end)
            let id = this.fileIds.get(name)
            if (id === undefined) {
                id = this.files.length
                this.files.push(name)
                this.fileIds.set(name, id)
            }
            this.currentFile = id
            const frame = this.frames[node]
            if (frame !== null) frame.where = name
            return
        }
        if (key === KEY_QUAL) {
            if (this.owner[top] !== KEY_TYPE || this.switches.length === 0) return
            const enclosing = this.switches[this.switches.length - 1]
            if (enclosing.condition.length < 2) enclosing.condition.push(textOf(buffer, start, end))
        }
    }

    takeNumber(key, value) {
        if (this.depth === 0) return
        const node = this.nodeFrame(this.depth - 1)
        if (node < 0) return
        const frame = this.frames[node]
        if (frame === null) return
        if (key === KEY_LINE) {
            if (frame.line === null) frame.line = value
        } else if (frame.column === null) frame.column = value
    }

    closeSwitch(frame) {
        this.switches.pop()
        if (!frame.condition.some((name) => this.storedKind.test(name))) return
        this.records.push({
            where: frame.where,
            inherited: this.files[frame.inherited],
            line: frame.line,
            column: frame.column,
            arms: frame.arms,
            hasDefault: frame.hasDefault,
            ordinal: this.ordinal,
        })
        this.ordinal += 1
    }

    /**
     * What the document came to. `whole` is the structural half of "it parses": something was opened,
     * everything that opened has closed, and no token was left cut in the middle.
     */
    finish() {
        const whole = this.sawObject && this.depth === 0 && this.arrays === 0 && this.carry === null && !this.unopened
        return { whole, unopened: this.unopened, records: this.records }
    }
}
