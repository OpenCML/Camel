// Copyright (c) the OpenCML Organization
// SPDX-License-Identifier: MIT

// Lines and cards: reading them, checking them, computing the state of a card, and deciding which
// binding and which dispatch is refused. `internal/work/lines-spec.cn.md` is the specification.
//
// Everything here is a pure function over text and plain data; git and the binding table are read by the
// callers. The file imports nothing outside this directory, because the plugin runs from a copy of it.

export const KINDS = ['standing', 'defect', 'normal']
export const LIMITS = { next: 120, do: 200, done: 200 }
export const MINUTE = 60000
export const HOUR = 60 * MINUTE
export const STALL = { hands: 30 * MINUTE, commit: 3 * HOUR, result: 24 * HOUR }

const LINE_KEYS = { title: 'string', kind: 'string', seats: 'number', rank: 'number', done: 'list', next: 'string', pause: 'string' }
const CARD_KEYS = { id: 'string', do: 'string', done: 'string', after: 'list', hold: 'string', page: 'string' }
const CARD_ID = /^[A-Z]-\d+-\d+(?:-\d+)?$/

// ---- the files ----------------------------------------------------------------------------------

/// One value: a string, a whole number, or a list of strings, with an optional comment after it.
function readValue(text) {
    const string = /^"((?:[^"\\]|\\["\\nt])*)"/
    const unquote = (body) => body.replace(/\\(.)/g, (_, c) => ({ n: '\n', t: '\t' })[c] ?? c)
    const ends = (rest) => /^\s*(#.*)?$/.test(rest)
    let m = string.exec(text)
    if (m && ends(text.slice(m[0].length))) return unquote(m[1])
    m = /^\d+/.exec(text)
    if (m && ends(text.slice(m[0].length))) return Number(m[0])
    if (text[0] === '[') {
        const list = []
        let rest = text.slice(1).trimStart()
        while (rest[0] !== ']') {
            m = string.exec(rest)
            if (!m) throw new Error('a list holds strings only, on one line')
            list.push(unquote(m[1]))
            rest = rest.slice(m[0].length).trimStart()
            if (rest[0] === ',') rest = rest.slice(1).trimStart()
            else if (rest[0] !== ']') throw new Error('a list needs a comma or its closing bracket')
        }
        if (ends(rest.slice(1))) return list
    }
    throw new Error('not a string, a whole number or a list of strings')
}

/// `{ top, cards }`: the keys before the first `[[card]]`, and one object per `[[card]]`.
/// A row it cannot read throws with the row's number: a misread file is never an empty one.
export function parseToml(text, name = 'toml') {
    const top = {}
    const cards = []
    let into = top
    text.split(/\r?\n/).forEach((raw, index) => {
        const row = raw.trim()
        if (!row || row.startsWith('#')) return
        const fail = (why) => {
            throw new Error(`${name}:${index + 1}: ${why}: ${row.slice(0, 80)}`)
        }
        if (row === '[[card]]') {
            into = {}
            cards.push(into)
            return
        }
        const m = /^([a-z]+)\s*=\s*(.+)$/.exec(row)
        if (!m) fail('unsupported row')
        if (Object.hasOwn(into, m[1])) fail(`'${m[1]}' is given twice`)
        try {
            into[m[1]] = readValue(m[2])
        } catch (error) {
            fail(error.message)
        }
    })
    return { top, cards }
}

const quote = (s) => `"${s.replace(/["\\]/g, '\\$&').replace(/\n/g, '\\n').replace(/\t/g, '\\t')}"`

/// The text of a cards.toml; optional fields that say nothing are left out.
export function writeCards(cards) {
    return cards
        .map((card) => {
            const rows = ['[[card]]', `id = ${quote(card.id)}`, `do = ${quote(card.do)}`, `done = ${quote(card.done)}`]
            if (card.after?.length) rows.push(`after = [${card.after.map(quote).join(', ')}]`)
            if (card.hold) rows.push(`hold = ${quote(card.hold)}`)
            if (card.page) rows.push(`page = ${quote(card.page)}`)
            return `${rows.join('\n')}\n`
        })
        .join('\n')
}

/// A line from its two files. `id` is the directory's name.
export function readLine(id, lineText, cardsText) {
    const { top, cards: stray } = parseToml(lineText, `${id}/line.toml`)
    if (stray.length) throw new Error(`${id}/line.toml: cards belong in cards.toml`)
    const { top: loose, cards } = parseToml(cardsText ?? '', `${id}/cards.toml`)
    if (Object.keys(loose).length) throw new Error(`${id}/cards.toml: '${Object.keys(loose)[0]}' stands outside a [[card]]`)
    return { ...top, id, pause: top.pause ?? '', cards: cards.map((c) => ({ ...c, after: c.after ?? [], hold: c.hold ?? '', page: c.page ?? '' })) }
}

// ---- what is refused when it is written ---------------------------------------------------------

const typeOf = (v) => (Array.isArray(v) ? 'list' : typeof v)

function fieldProblems(where, data, keys, required) {
    const found = []
    for (const key of required) if (data[key] === undefined || data[key].length === 0) found.push(`${where}: 缺 ${key}`)
    for (const [key, value] of Object.entries(data)) {
        if (key === 'cards' || (key === 'id' && !keys.id)) continue
        if (!keys[key]) found.push(`${where}: 不认识的字段 ${key}`)
        else if (typeOf(value) !== keys[key]) found.push(`${where}: ${key} 的类型不对`)
    }
    return found
}

const tooLong = (where, key, value) => {
    const length = typeof value === 'string' ? [...value].length : 0
    return length > LIMITS[key] ? [`${where}: ${key} 有 ${length} 字，上限 ${LIMITS[key]}；过程与读数写进 log.md`] : []
}

/// Everything wrong with the lines as written, as texts; empty when they may be pushed. `closed` holds
/// the ids already closed, which a card may name in `after` and no open card may use again.
export function problems(lines, closed = new Set()) {
    const found = []
    const owner = new Map()
    for (const line of lines) {
        const where = `线 ${line.id}`
        found.push(...fieldProblems(where, line, LINE_KEYS, ['title', 'kind', 'done', 'next']))
        if (line.kind !== undefined && !KINDS.includes(line.kind)) found.push(`${where}: kind 只能是 ${KINDS.join('、')}`)
        if (line.kind === 'normal' && line.seats !== undefined) found.push(`${where}: 一般线不写 seats`)
        if ((line.kind === 'standing' || line.kind === 'defect') && !(line.seats >= 1)) found.push(`${where}: 要写 seats，至少 1`)
        found.push(...tooLong(where, 'next', line.next))
        for (const card of line.cards) {
            const at = `${line.id} 的卡 ${card.id ?? '（没有编号）'}`
            found.push(...fieldProblems(at, card, CARD_KEYS, ['id', 'do', 'done']))
            found.push(...tooLong(at, 'do', card.do), ...tooLong(at, 'done', card.done))
            if (typeof card.id !== 'string') continue
            if (!CARD_ID.test(card.id)) found.push(`${at}: 编号写法不对`)
            if (owner.has(card.id)) found.push(`${at}: 编号重复，${owner.get(card.id)} 里已有`)
            if (closed.has(card.id)) found.push(`${at}: 这个编号已经关掉`)
            owner.set(card.id, line.id)
        }
    }
    const waits = new Map(lines.flatMap((line) => line.cards.map((card) => [card.id, card.after])))
    for (const [id, after] of waits) {
        for (const other of after) if (!waits.has(other) && !closed.has(other)) found.push(`卡 ${id}: after 指向不存在的卡 ${other}`)
    }
    for (const id of waits.keys()) {
        const seen = new Set()
        const queue = [...waits.get(id)]
        while (queue.length) {
            const next = queue.pop()
            if (next === id) {
                found.push(`卡 ${id}: after 绕回自己`)
                break
            }
            if (!seen.has(next)) {
                seen.add(next)
                queue.push(...(waits.get(next) ?? []))
            }
        }
    }
    return found
}

// ---- the log ------------------------------------------------------------------------------------

/// The cards a log.md closes: `## <time> 关卡 <id>（<commit>）：<result>` or `## <time> 不做 <id>：<why>`.
export function closings(log) {
    const found = []
    for (const row of log.split(/\r?\n/)) {
        const m = /^##\s+(\S+)\s+(关卡|不做)\s+([A-Z]-[\d-]+)(?:（([0-9a-f]+)）)?：(.+)$/.exec(row)
        if (m && !Number.isNaN(Date.parse(m[1]))) found.push({ at: Date.parse(m[1]), dropped: m[2] === '不做', id: m[3], commit: m[4] ?? null, text: m[5].trim() })
    }
    return found
}

/// The last commit handed back for each branch: rows `- 交回：<branch>@<commit> …`. A branch counts as
/// handed back only while its tip is that commit.
export function handbacks(log) {
    const last = new Map()
    for (const m of log.matchAll(/^- 交回：(\S+)@([0-9a-f]{7,40})(?![0-9a-f])/gm)) last.set(m[1], m[2])
    return last
}

// ---- cards, branches and states -----------------------------------------------------------------

export function findCard(lines, id) {
    for (const line of lines) {
        const card = line.cards.find((c) => c.id === id)
        if (card) return { line, card }
    }
    return null
}

/// The card a branch belongs to: `lane/<id>` or `lane/<id>-<words>`. The longest id wins, so
/// a card never takes a branch of another whose number starts with its own.
export function cardOfBranch(ids, branch) {
    const m = /^(?:lane|dm)\/(.+)$/.exec(branch)
    if (!m) return null
    let best = null
    for (const id of ids) if ((m[1] === id || m[1].startsWith(`${id}-`)) && (!best || id.length > best.length)) best = id
    return best
}

/// The state of one card. `facts` is what git and the binding table say about it:
/// `{ hands, open: [{ handedBack }], landed }`: how many children are bound to it, its branches not on
/// integration yet, and whether one of its branches is. `isOpen(id)` says whether another card is open.
export function cardState(card, facts, isOpen) {
    if (card.hold) return '搁置'
    if (card.after.some(isOpen)) return '等前面的'
    if (facts.landed && facts.open.length === 0) return '已合入'
    if (facts.open.some((branch) => branch.handedBack)) return '已交回'
    if (facts.hands > 0) return '在做'
    return '没人做'
}

// ---- seats --------------------------------------------------------------------------------------

/// How many children are bound to each line. `rows` is the binding table: `[{ agent, card }]`; a row
/// whose card is closed holds no seat.
export function handsByLine(lines, rows) {
    const count = new Map(lines.map((line) => [line.id, 0]))
    for (const row of rows) {
        const at = findCard(lines, row.card)
        if (at) count.set(at.line.id, count.get(at.line.id) + 1)
    }
    return count
}

/// Why binding `agent` to `card` is refused, or null. `card` null asks about releasing the agent.
/// `blocks` names what a defect card holds up: it may pass the defect line's seats, but it takes its
/// hand from a normal line, so it never lifts the refusal that protects a standing line.
export function bindProblem(lines, rows, { agent, card, blocks = '' }) {
    const to = card === null ? null : findCard(lines, card)
    if (card !== null && !to) return `没有这张卡：${card ?? '（没写卡号）'}`
    const others = rows.filter((row) => row.agent !== agent)
    const held = rows.find((row) => row.agent === agent)
    const from = held ? findCard(lines, held.card)?.line : null
    const left = handsByLine(lines, others)
    if (from && from.id !== to?.line.id && from.kind === 'standing' && !from.pause && left.get(from.id) < from.seats) {
        return `${agent} 占着常驻线 ${from.id} 的名额（${from.seats} 条，它走后剩 ${left.get(from.id)}）：先绑另一条车道顶上`
    }
    if (to?.line.kind === 'defect' && from?.id !== to.line.id && left.get(to.line.id) >= to.line.seats && !blocks) {
        return `缺陷线 ${to.line.id} 的 ${to.line.seats} 个名额已满：排队；挡住发布或合并的写明挡住什么`
    }
    return null
}

// ---- standing lines that stand still ------------------------------------------------------------

/// Why a standing line counts as stopped, or null. `seen` is `{ hands, shortSince, movedAt, busy }`: the
/// children bound to it, since when they are fewer than its seats, the last commit on a branch of its
/// cards (or the binding, whichever is later), and whether a build or a test of one of them is running.
export function stopped(line, seen, now) {
    if (line.kind !== 'standing' || line.pause) return null
    if (seen.hands < line.seats && seen.shortSince !== null && now - seen.shortSince >= STALL.hands) {
        return `${line.id}：该有 ${line.seats} 条车道，只有 ${seen.hands} 条，已 ${span(now - seen.shortSince)}`
    }
    if (seen.hands > 0 && !seen.busy && seen.movedAt !== null && now - seen.movedAt >= STALL.commit) {
        return `${line.id}：${span(now - seen.movedAt)} 没有新提交，也没有构建或测试在跑`
    }
    return null
}

export function span(ms) {
    const minutes = Math.max(0, Math.round(ms / MINUTE))
    return minutes < 60 ? `${minutes} 分钟` : `${Math.floor(minutes / 60)} 小时${minutes % 60 ? ` ${minutes % 60} 分` : ''}`
}

/// Why a dispatch is refused, or null. `about` is a card or a line; `reply` the message it answers;
/// `blocks` what an urgent one is holding up; `halted` the texts of the standing lines that are stopped,
/// by line id.
export function sayProblem(lines, halted, { about, reply = '', blocks = '' }) {
    if (reply) return null
    const line = lines.find((l) => l.id === about) ?? findCard(lines, about)?.line
    if (!line) return `派工要写卡号或线名，没有这一个：${about || '（空）'}`
    if (halted.size === 0 || line.kind === 'standing' || blocks) return null
    return `常驻线停着，先让它动起来：${[...halted.values()].join('；')}`
}

// ---- the report ---------------------------------------------------------------------------------

/// One row a line, standing lines first, then the defect line, then the normal ones by rank.
/// `view(line)` gives `{ states, stopped, result: { at, text } | null, forced }`.
export function report(lines, view, now) {
    const order = (line) => [KINDS.indexOf(line.kind), line.rank ?? 99, line.id]
    const sorted = [...lines].sort((a, b) => {
        const [x, y] = [order(a), order(b)]
        return x[0] - y[0] || x[1] - y[1] || (x[2] < y[2] ? -1 : 1)
    })
    return sorted.map((line) => {
        const seen = view(line)
        const count = (state) => seen.states.filter((s) => s === state).length
        const parts = [`在做 ${count('在做')}`, `交回 ${count('已交回')}`, `没人做 ${count('没人做')}`]
        if (line.pause) parts.push(`暂停：${line.pause}`)
        else if (seen.stopped) parts.push(`停着：${seen.stopped}`)
        const late = line.kind === 'standing' && !line.pause && (!seen.result || now - seen.result.at >= STALL.result)
        parts.push(seen.result ? `上次结果 ${span(now - seen.result.at)}前：${seen.result.text}` : '还没有结果')
        if (late) parts.push('24 小时没有结果')
        if (seen.forced) parts.push(`强行通过 ${seen.forced} 次`)
        return `${line.id}｜${parts.join('｜')}`
    })
}
