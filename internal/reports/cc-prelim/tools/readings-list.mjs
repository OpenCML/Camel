#!/usr/bin/env node
// Copyright (c) the OpenCML Organization
// SPDX-License-Identifier: MIT

/**
 * The paper's reading list, built from three inputs and nothing typed by hand into the output:
 *
 *   READINGS-SPEC.md     one entry per reading the paper needs: `### <ID> <title>`, then the claim,
 *                        the command that takes it and the output it is written to.
 *   readings-map.json    for each entry: the files under this directory that answer it, a status
 *                        (final | prelim | pending | void), a one-line note, and optionally the
 *                        meta the files share when it is not named after them.
 *   the files' metas     each reading's meta, from which the tree, whether it was clean, the machine
 *                        and the binary are read.
 *
 *   node internal/reports/cc-prelim/tools/readings-list.mjs [--check]
 *
 * It writes READINGS-LIST.md beside the spec. A listed file that does not exist, a meta that names
 * no tree, a dirty tree, a reading timed on the build host, a spec entry the map leaves out, a reading
 * not taken yet that names nobody and no time (`owner`, `eta` in the map), a reading to be taken again
 * (`rework` in the map: why and after what) that names nobody and no time, or anything waiting for
 * a measurement window is printed under "problems" for that entry; --check exits 1 when any entry has one, so the list is
 * never silently wrong about its own provenance.
 */
import fs from 'node:fs'
import path from 'node:path'
import { fileURLToPath } from 'node:url'

const here = path.dirname(fileURLToPath(import.meta.url))
const root = path.resolve(here, '..')
const checkOnly = process.argv.includes('--check')

const spec = fs.readFileSync(path.join(root, 'READINGS-SPEC.md'), 'utf8')
const map = JSON.parse(fs.readFileSync(path.join(root, 'readings-map.json'), 'utf8'))

// --- the spec's entries ------------------------------------------------------------------------
const entries = []
let section = ''
for (const block of spec.split(/\n(?=#{2,3} )/)) {
    const head = block.match(/^(#{2,3}) (.*)/)
    if (!head) continue
    if (head[1] === '##') {
        section = head[2].trim()
        continue
    }
    const id = head[2].trim().split(/\s+/)[0]
    const title = head[2].trim().slice(id.length).trim()
    const field = (name) => {
        const m = block.match(new RegExp(`\\*\\*${name}:\\*\\*\\s*([\\s\\S]*?)(?=\\n- \\*\\*|\\n\\n|$)`))
        return m ? m[1].replace(/\s+/g, ' ').trim() : ''
    }
    entries.push({ id, title, section, claim: field('Claim'), command: field('Command'), output: field('Output') })
}

// --- provenance read from a meta ---------------------------------------------------------------
const metaOf = (file) => {
    const base = file.replace(/\.(csv|json|md|tsv|jsonl)$/, '')
    for (const candidate of [`${base}.meta.json`, `${base}.meta`, `${base}.meta.txt`, file]) {
        const p = path.join(root, candidate)
        if (candidate !== file && fs.existsSync(p)) return { name: candidate, text: fs.readFileSync(p, 'utf8') }
    }
    const dirMeta = ['meta.json', 'meta'].map((m) => path.join(path.dirname(path.join(root, file)), m)).find((p) => fs.existsSync(p))
    return dirMeta ? { name: path.relative(root, dirMeta).replace(/\\/g, '/'), text: fs.readFileSync(dirMeta, 'utf8') } : null
}
const provenance = (text) => {
    const tree =
        (text.match(/"tree"\s*:\s*\{\s*"sha"\s*:\s*"([0-9a-f]{10,40})"/i) ||
            text.match(/(?:树\s*sha|tree[_ ]?sha|"tree"|tree=|rev(?:ision)?)[^0-9a-f]{0,12}([0-9a-f]{10,40})/i) ||
            [])[1] || ''
    const dirtyMatch = text.match(/(?:dirty|工作区干净)[^A-Za-z0-9]{0,6}(true|false|yes|no|0|1|clean)/i)
    let clean = ''
    if (dirtyMatch) {
        const v = dirtyMatch[1].toLowerCase()
        const saysClean = /工作区干净/.test(dirtyMatch[0]) ? ['yes', 'true', '1'].includes(v) : ['false', 'no', '0', 'clean'].includes(v)
        clean = saysClean ? 'clean' : 'DIRTY'
    }
    const binary =
        (text.match(/camel\.exe[\s\S]{0,60}?([0-9a-f]{64})/i) ||
            text.match(/binary_sha256[^0-9a-f]{0,8}([0-9a-f]{16,64})/i) ||
            [])[1] || ''
    // A meta that says where it ran in a field of its own (`"machine"`, `"host"`) is read by that field:
    // a note elsewhere that compares with the other machine must not decide it.
    const stated = [...text.matchAll(/"(?:machine|host)"\s*:\s*"([^"]*)"/gi)].map((m) => m[1]).join(' ')
    const said = stated || text
    const workstation = /(workstation|工作站|KOGLER)/i.test(said)
    const host = !workstation && /(build host|构建宿主|宿主上|88zjwei|tangshan|EPYC)/i.test(said)
    return { tree: tree.slice(0, 10), clean, binary: binary.slice(0, 12), machine: workstation ? 'workstation' : host ? 'HOST' : '' }
}

// --- the list ----------------------------------------------------------------------------------
const lines = []
const allProblems = []
lines.push('# CC 2027: the reading list')
lines.push('')
lines.push('Generated by `internal/reports/cc-prelim/tools/readings-list.mjs` from `READINGS-SPEC.md`, `readings-map.json`')
lines.push('and each reading\'s meta. Do not edit by hand: change the map or the readings and run the script again.')
lines.push('Status: **final** (frozen tip, clean, workstation) · **prelim** (usable, provenance below) · **pending** (not')
lines.push('measured yet) · **void** (measured something else, or under a defect; do not cite).')
lines.push('')
lines.push('| ID | Status | Files | Tree | Clean | Machine | Binary | Problems |')
lines.push('|---|---|---|---|---|---|---|---|')
const detail = []
const open = []
for (const e of entries) {
    const m = map[e.id]
    const problems = []
    if (!m) problems.push('not in readings-map.json')
    const files = m?.files ?? []
    const provs = []
    for (const f of files) {
        if (!fs.existsSync(path.join(root, f))) {
            problems.push(`missing file ${f}`)
            continue
        }
        // An entry may name the meta its files share (`meta` in the map) when it is not named after them.
        const meta = m.meta && fs.existsSync(path.join(root, m.meta)) ? { name: m.meta, text: fs.readFileSync(path.join(root, m.meta), 'utf8') } : metaOf(f)
        if (!meta) {
            problems.push(`no meta for ${f}`)
            continue
        }
        const p = provenance(meta.text)
        provs.push(p)
        if (m.status === 'final' || m.status === 'prelim') {
            // A meta that states the tree was never recorded (`"tree_recorded": false`) is honest about
            // the gap; the entry shows it, and it is not counted as a meta that forgot to name its tree.
            const statedAbsent = /"tree_recorded"\s*:\s*false/.test(meta.text)
            if (!p.tree && !statedAbsent) problems.push(`${meta.name}: names no tree`)
            if (!p.tree && statedAbsent) p.tree = 'not recorded'
            if (p.clean === 'DIRTY') problems.push(`${meta.name}: dirty tree`)
            // Whole words only: "programs" or "transforms" must not read as a time in milliseconds. An
            // entry whose words only sound like time ("7 to 9 times" is a count) says `"timing": false`.
            const timed = m.timing ?? /\b(timing|times?|timed|ms|ns|seconds?|faster|slower)\b/i.test(e.claim + e.title)
            // A preliminary timing taken on the build host because nothing else was free is usable when
            // the map says why it stands (`host_timing`: e.g. a ratio of two sides timed in one run);
            // the reason is printed with the entry, and the reading is re-read on the workstation.
            if (p.machine === 'HOST' && timed && !(m.status === 'prelim' && m.host_timing)) problems.push(`${meta.name}: timed on the build host`)
        }
    }
    // A meta may carry `citation_notes`: the caveats a citation of this reading has to keep, in the
    // page's own words. They are printed with the entry, so the list carries them wherever it goes.
    const notes = []
    for (const f of files) {
        const metaPath = m?.meta ?? metaOf(f)?.name
        if (!metaPath || !metaPath.endsWith('.json') || !fs.existsSync(path.join(root, metaPath))) continue
        try {
            const cn = JSON.parse(fs.readFileSync(path.join(root, metaPath), 'utf8')).citation_notes
            for (const n of Array.isArray(cn) ? cn : cn ? [cn] : []) {
                const quotes = typeof n === 'string' ? [n] : (n.quotes ?? [])
                for (const q of quotes) if (!notes.includes(q)) notes.push(q)
            }
        } catch {
            // a meta that is not JSON carries no notes
        }
    }
    const first = provs[0] ?? { tree: '', clean: '', machine: '', binary: '' }
    const status = m?.status ?? 'pending'
    // A reading the paper needs and does not have is someone's job with a time on it. Nothing waits for
    // a window: a preliminary reading is taken now, on whatever machine is free, and the window only
    // re-reads it. So an entry, or a cell in one of its files, that says it waits for one is a problem.
    if ((status === 'pending' || status === 'void') && !(m?.owner && m?.eta)) problems.push('not measured yet, and the map names no owner and ETA')
    if (m?.rework && !(m?.owner && m?.eta)) problems.push('to be read again, and the map names no owner and ETA')
    if (status === 'pending' || status === 'void' || m?.rework) open.push({ id: e.id, title: e.title, status, what: m?.rework ?? m?.note ?? '', owner: m?.owner ?? '—', eta: m?.eta ?? '—' })
    const waiting = /(待静窗|等静窗|等窗口|等净窗|待净窗|official window|quiet window|wait\w* for (?:a |the )?(?:quiet |clean |official )?window)/i
    if (waiting.test(`${m?.note ?? ''} ${m?.eta ?? ''}`)) problems.push('waits for a window: take a preliminary reading now; the window only re-reads it')
    for (const f of files) {
        const p = path.join(root, f)
        if (/\.(csv|tsv)$/.test(f) && fs.existsSync(p) && waiting.test(fs.readFileSync(p, 'utf8'))) problems.push(`${f} has cells waiting for a window`)
    }
    lines.push(`| ${e.id} | ${status} | ${files.map((f) => `\`${f}\``).join('<br>') || '—'} | ${first.tree || '—'} | ${first.clean || '—'} | ${first.machine || '—'} | ${first.binary || '—'} | ${problems.join('; ') || '—'} |`)
    if (problems.length > 0) allProblems.push(`${e.id}: ${problems.join('; ')}`)
    detail.push(`### ${e.id} ${e.title}`, '', `- **Status:** ${status}${m?.note ? ` — ${m.note}` : ''}`, ...(m?.rework ? [`- **To be read again:** ${m.rework}`] : []), ...(m?.owner || m?.eta ? [`- **Taken by:** ${m.owner ?? '—'}, due ${m.eta ?? '—'}`] : []), `- **Claim:** ${e.claim || '—'}`, `- **Reproduce:** ${e.command || '—'}`, `- **Output named by the spec:** ${e.output || '—'}`)
    if (m?.host_timing) notes.unshift(`Timed on the build host (preliminary): ${m.host_timing}`)
    if (notes.length > 0) detail.push('- **When citing:**', ...notes.map((q) => `  - ${q.replace(/\s+/g, ' ')}`))
    detail.push('')
}
for (const id of Object.keys(map)) {
    if (!entries.some((e) => e.id === id) && !id.startsWith('_')) allProblems.push(`${id}: in the map but not in the spec`)
}
// What is still owed: readings not taken, and readings to be taken again, by due time. The paper cites a
// preliminary reading until its re-read lands; this table is what to chase.
open.sort((a, b) => String(a.eta).localeCompare(String(b.eta)))
lines.push('', '## Still owed (not taken, or to be read again), by due time', '', '| Due | ID | Now | What | Taken by |', '|---|---|---|---|---|')
for (const o of open) lines.push(`| ${o.eta} | ${o.id} | ${o.status} | ${String(o.what).replace(/\|/g, '/').replace(/\s+/g, ' ')} | ${o.owner} |`)
lines.push('', '## Entries', '', ...detail)
if (allProblems.length > 0) lines.push('## Problems', '', ...allProblems.map((p) => `- ${p}`), '')

if (!checkOnly) fs.writeFileSync(path.join(root, 'READINGS-LIST.md'), lines.join('\n'))
const counts = {}
for (const e of entries) {
    const s = map[e.id]?.status ?? 'pending'
    counts[s] = (counts[s] ?? 0) + 1
}
console.log(`readings-list: ${entries.length} entries — ${Object.entries(counts).map(([k, v]) => `${k} ${v}`).join(', ')}; ${open.length} still owed; ${allProblems.length} with problems`)
process.exit(checkOnly && allProblems.length > 0 ? 1 : 0)
