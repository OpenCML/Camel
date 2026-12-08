// 生成 internal/work/release-0-3-0/v1-assert-table.cn.md：V1 前要改的条目表，按“断言内容”切。
//
// 口径（决策者的判据，D-1207-369 裁定、D-1207-373 过表）：不看名字，看断言内容——
//   A：期望输出或 verify 里读到“移动 / 晋升 / 年轻代 / 记忆集 / 小回收计数” ⇒ 钉分代行为；
//   B：只是传 `--gc kind=generational` 去跑别的功能 ⇒ 删 flag，断言一字不动；
//   C：用 `nursery_mb=`/`growth_percent=`/`large_budget_mb=` 这类分代参数选/调收集器、断言不读数。
//
// 跑法：node v1-assert-table.mjs [仓库根]（本脚本放在 internal/work/release-0-3-0/ 里时，省略参数即可）
//   读 test/plans 整棵树；输出写到标准输出，重定向即成页（见文件末尾）。
//   本脚本不 import 仓库里的任何东西，只用 Node 自带的 fs / path / url。
import fs from 'node:fs'
import path from 'node:path'
import { fileURLToPath } from 'node:url'

const here = path.dirname(fileURLToPath(import.meta.url))
const ROOT = process.argv[2] ? path.resolve(process.argv[2]) : path.resolve(here, '../../..')
const PLANS = path.join(ROOT, 'test/plans')

function* planFiles(dir) {
  for (const e of fs.readdirSync(dir, { withFileTypes: true })) {
    const p = path.join(dir, e.name)
    if (e.isDirectory()) yield* planFiles(p)
    else if (e.name.endsWith('.plan.toml')) yield p
  }
}
function blocks(text) {
  const out = []
  let cur = { lines: [], isDefault: true }
  for (const line of text.split(/\r?\n/)) {
    if (/^\s*\[\[tests\]\]\s*$/.test(line)) { out.push(cur); cur = { lines: [], isDefault: false }; continue }
    if (/^\s*\[[^\[]/.test(line)) { out.push(cur); cur = { lines: [], isDefault: true }; continue }
    cur.lines.push(line)
  }
  out.push(cur)
  return out
}

const MARK = {
  move: /MOVED |gc-check",\s*"moves"/,
  minor: /gc\.minor/,
  young: /youngCopying|young-copying/,
  remembered: /gc\.remembered_set/,
  promoted: /gc_promoted_blocks/,
  flag: /kind=generational/,
  knobs: /nursery_mb|growth_percent|large_budget_mb/,
}

const rows = []
for (const file of planFiles(PLANS)) {
  const bs = blocks(fs.readFileSync(file, 'utf8'))
  const defText = bs.filter((b) => b.isDefault).map((b) => b.lines.join('\n')).join('\n')
  const defArgs = (defText.match(/^\s*args\s*=\s*(.+)$/m) || [])[1] || ''
  for (const b of bs) {
    if (b.isDefault) continue
    const t = b.lines.join('\n')
    const nm = t.match(/^\s*name\s*=\s*"([^"]*)"/m)
    if (!nm) continue
    const field = (f) => { const m = t.match(new RegExp('^\\s*' + f + '\\s*=\\s*(.+)$', 'm')); return m ? m[1].trim() : '' }
    const ownArgs = field('args')
    const args = ownArgs || defArgs
    const expects = ['expect_exit', 'expect_stdout_contains', 'expect_stdout_starts_with', 'expect_output_contains', 'expect_stderr_contains', 'expect_output_not_contains', 'expect_stdout_exact']
      .map((f) => [f, field(f)]).filter(([, v]) => v)
    const all = args + '\n' + expects.map(([, v]) => v).join('\n')
    const hit = (k) => MARK[k].test(all)
    const reads = ['move', 'minor', 'young', 'remembered', 'promoted'].filter(hit)
    const verdict = reads.length ? 'A' : hit('flag') ? 'B' : hit('knobs') ? 'C' : null
    if (!verdict) continue
    rows.push({
      file: path.relative(ROOT, file).replace(/\\/g, '/'),
      name: nm[1],
      args: args.replace(/\s+/g, ' '),
      reads,
      verdict,
      evidence: (all.split('\n').find((l) => reads.some((k) => MARK[k].test(l)))
        || all.split('\n').find((l) => MARK.flag.test(l))
        || all.split('\n').find((l) => MARK.knobs.test(l)) || '').trim(),
      expect: expects.map(([f, v]) => f + ' = ' + v).join(' | '),
      ownArgs: ownArgs !== '',
      compound: (all.match(/"kind=generational,([^"]*)"/) || [])[1] || '',
      knobs: [...new Set((all.match(/(nursery_mb|growth_percent|large_budget_mb)=[0-9.]+/g) || []))],
    })
  }
}

const SEG = /^(generational|promoted|young|minor|copying|remembered|moving)$/i
const planId = (file) => file.replace('test/plans/', '').replace(/\.plan\.toml$/, '').replace(/\//g, '.')

// 决策者 D-1207-373 ①：这 4 条的主题随分代机制一起消失，标 removed，why 写“谁把主题带走”。
const REMOVED = {
  'gc.remembered_set_minor_copying': 'the remembered set goes with the write barrier; after V1 a value is never copied between spaces, so an old object holding a young child is not a case that can exist',
  'gc_pacing.promoted_fvm': 'there are no promotions to pace: a value is not copied from a young space to an old one, so a promoted-block budget bounds nothing',
  'gc_pacing.promoted_steps': 'the same window at 600 steps measures the same gone thing: no promotion, no promoted-block budget to keep at its floor',
  'gc_pacing.promoted_floor': 'large_budget_mb is the floor of a promoted-block budget, and V1 has no promotions for it to floor',
}

function nameDecision(r) {
  const stale = [...new Set(r.name.split(/[._]/).filter((w) => SEG.test(w)))]
  if (!stale.length || REMOVED[r.name]) return { stale, newName: '', why: '' }
  const n = r.name
  if (n === 'mm.moves.generational_moves') return { stale, newName: 'mm.moves.nothing_moves', why: '现在测：一次运行结束时没有任何对象被搬动' }
  if (/gc_generational/.test(n)) return { stale, newName: n.replace('gc_generational', 'gc'), why: '现在测：同一用例在一次强制收集下（收集器只剩一个，不必再点名）' }
  if (/forced_minor/.test(n)) return { stale, newName: n.replace('forced_minor', 'forced'), why: '现在测：构造这些值时强制一次收集' }
  if (/numeric_permissions_moving_gc/.test(n)) return { stale, newName: n.replace('moving_gc', 'gc'), why: '现在测：权限判定与一次收集的组合' }
  if (/moving/.test(n) && /framed|loops/.test(n)) return { stale, newName: n.replace(/moving/g, 'poison'), why: '现在测：safepoint 毒化下编译代码跨过安全点不留过期引用' }
  if (/^(gc_soak|gc_live_large|gc_prl_blocked_worker|gc_heap_limit)\./.test(n)) return { stale, newName: '', why: '同 plan 里有 mark_sweep 孪生条目；V1 后两半的差别消失，先要判合并' }
  if (/gc_collections/.test(r.file) && /young|minor|both|major/.test(n)) return { stale, newName: '', why: '--gc-stress kind= 是另一张卡；V1 后 both/major/minor 与 young/stable 的区分不存在，先要判合并' }
  if (/young_copying/.test(n)) return { stale, newName: '', why: '现在测：年轻代拷贝下的堆存活；V1 后没有年轻代，条目本身要重设' }
  return { stale, newName: '', why: '待定（需要 V1 后读一次断言）' }
}

function afterV1(r) {
  const t = []
  if (r.reads.includes('move')) t.push(/"MOVED moved="/.test(r.expect)
    ? '"MOVED moved=" → "MOVED moved=0 promoted=0"，not-contains 那句删'
    : '不变：已经断 MOVED moved=0 promoted=0，V1 让这句话继续真')
  if (r.reads.includes('young')) t.push('两个 needle 换成 V1 打印的 mode 词（或删掉这两个 needle），allocInterval/GC summary/regions 留')
  if (r.reads.includes('remembered')) t.push('记忆集 pass 随写屏障一起删，条目失去主题')
  if (r.reads.includes('promoted')) t.push('晋升计数 V1 没有，条目的主题是分代节奏')
  if (r.reads.includes('minor')) t.push('"kind":"gc.minor" needle 与 std::gc::minor 词删')
  return t.join('；')
}

function conclusion(r) {
  if (r.verdict === 'A') {
    if (REMOVED[r.name]) return '§removed§：§moved-entries§ 行 §{old, plan, removed: true, why}§，不带 §new§'
    if (r.name === 'gc.config_and_summary') return '删 §"youngCopying": true§ 与 §mode: young-copying§ 两个 needle，其余 needle 不动'
    if (r.name === 'mm.moves.mark_sweep_moves_nothing') return '不动（它已经断 MOVED moved=0 promoted=0，V1 让这句话继续真）'
    if (r.name === 'mm.moves.generational_moves') return '§"MOVED moved="§ → §"MOVED moved=0 promoted=0"§，not-contains 那句删；改名见名字一节'
    return '改写断言'
  }
  if (r.verdict === 'C') return '删参数 ' + r.knobs.map((k) => '§' + k + '§').join(' ') + '，断言不动'
  return r.compound
    ? '删 §kind=generational,§ 一词，§' + r.compound + '§ 留；断言不动'
    : '删 §"--gc", "kind=generational"§，断言不动'
}

const BQ = (s) => s.replace(/§/g, '`')
const page = []
const push = (s) => page.push(BQ(s))
// 名字的二次判定：去词后只剩一个词的、或与同 plan 另一条去词后同名的，都退回“待定”。
const decisions = new Map()
for (const r of rows) decisions.set(r, nameDecision(r))
const taken = new Map()
for (const r of rows) {
  const d = decisions.get(r)
  if (!d.newName) continue
  if (d.newName.split(/[._]/).filter(Boolean).length < 2) { d.newName = ''; d.why = '去词后只剩一个词，名字要另起'; continue }
  const key = r.file + '::' + d.newName
  taken.set(key, (taken.get(key) || 0) + 1)
}
for (const r of rows) {
  const d = decisions.get(r)
  if (d.newName && taken.get(r.file + '::' + d.newName) > 1) { d.newName = ''; d.why = '与同 plan 的条目去词后同名，名字要另起' }
}
const fmt = (v) => (v === '' ? '—' : v.replace(/\|/g, '\\|').replace(/\n/g, ' '))
const by = (v) => rows.filter((r) => r.verdict === v)
const A = by('A'), B = by('B'), C = by('C')
const named = rows.filter((r) => decisions.get(r).newName !== '')
const pending = rows.filter((r) => { const d = decisions.get(r); return d.stale.length && d.newName === '' && !REMOVED[r.name] })
const noStale = rows.filter((r) => decisions.get(r).stale.length === 0)
const staleCount = rows.filter((r) => decisions.get(r).stale.length).length

push(`# V1 前要改的条目：按断言内容切`)
push('')
push('本页是 V1 那一笔的改写清单，写给决策者先看、协调者据此放行。口径是决策者的判据（`D-1207-369` 裁定、`D-1207-373` 过表）：**不看名字，看断言内容**。')
push('')
push('- **A**：期望输出或 `verify` 里读到“移动 / 晋升 / 年轻代 / 记忆集 / 小回收计数” ⇒ 钉分代行为，改写成 V1 下成立的读数；主题随分代机制一起消失的标 `removed`。')
push('- **B**：只是传 `--gc kind=generational` 去跑别的功能 ⇒ 删 flag，断言一字不动。')
push('- **C**：用 `nursery_mb=` / `growth_percent=` / `large_budget_mb=` 这类分代参数选/调收集器，断言不读任何计数 ⇒ 参数删掉，断言不动。')
push('')
push('读自集成树（`std::gc::minor` 删除那一笔之后）。在未含那一笔的树上重跑本节末的脚本会多出 `gc.manual_collect_passes` 一条 A —— 它那时还带着 `"kind":"gc.minor"` needle，于是 A 8 / B 193，总数仍是 214。')
push('')
push('## 条数怎么数出来的')
push('')
push('```')
push("git grep -c 'kind=generational' -- test/plans          199 处 / 22 个文件")
push('  − 2 处  feat/opt/e9.plan.toml 的注释行')
push('  − 1 处  feat/tools/cli_removed_options.plan.toml 的 desc（讲的正是这个选项被拒）')
push('  = 196 条条目真的在 args 里传了这个 flag')
push('      其中 2 条同时读分代事实（gc.config_and_summary、gc.remembered_set_minor_copying）→ A')
push('      → B = 194')
push('  + 5 条 不传 flag、但断言读分代事实 → A')
push('  + 13 条 用分代参数、不传 flag、断言不读数 → C')
push('  = 214 条 / 24 个 plan 文件')
push('```')
push('')
push('没有一条的 flag 写在 plan 的 `[defaults] args` 里：196 条都是自己 `args` 里的那一处，所以 B 是逐条一处的删除。')
push(`本页共 **${rows.length}** 条：**A ${A.length}** / **B ${B.length}** / **C ${C.length}**。`)
push('')
push('## 参数解析的读数（C 为什么是“删参数”而不是“连条目一起去”）')
push('')
push('`--gc` 的键在 `src/tools/camel-cli/config.cpp#applyMachineSpecs` 的 `gcKeys` 表里（第 667-676 行：`kind`、`nursery_mb`、`promotion_age`、`large_threshold_kb`、`large_budget_mb`、`growth_percent`、`heap_limit_mb`、`graph_mb`）。表里没有的键在同一个函数的 `take` 里被拒（第 694-701 行走 `explainCommaSpace`），函数上方的注释把这条写死了：“a key neither knows is refused here rather than silently ignored”（第 630-631 行）。')
push('')
push('⇒ V1 把 `nursery_mb`/`growth_percent`/`large_budget_mb` 从 `gcKeys` 里去掉之后，传进来是**报错退出**，不是被忽略；所以 C 的 13 条必须删参数，否则红。')
push('')
push('## 删 flag 之后还要多删的一个词：`--gc promotion_age=`')
push('')
push('表里 6 条在 `--gc kind=generational` 旁边还带着 `--gc promotion_age=1`。这个词的唯一消费者是晋升年龄（`src/kernel/core/mm/gen.cpp` 第 74、89-91 行设阈值，第 495、545 行的自检按它循环），V1 没有晋升 ⇒ 它也要一起删，否则同样被 `--gc` 的键表拒掉。')
push('')
push('同一批里还出现的 `--gc large_threshold_kb=`（3 条）与 `--gc heap_limit_mb=`（3 条）**留**：前者的消费者是大对象分类（`src/kernel/core/mm/mm.cpp` 第 277 行、`src/kernel/include/camel/core/mm.h` 第 124 行“what counts as a large object”），后者是整个堆的上限，都不是“分代”这件事。')
push('')
push(`## A —— 钉分代行为的 ${A.length} 条`)
push('')
push('| # | `plan :: entry` | 判它的那一行原文 | 今天 | V1 后 | 名字里过时的词 | 结论 |')
push('|---|---|---|---|---|---|---|')
A.forEach((r, i) => {
  const d = decisions.get(r)
  push(`| ${i + 1} | \`${r.file.replace('test/plans/', '')}\` :: \`${r.name}\` | ${fmt(r.evidence)} | ${fmt(r.expect)} | ${fmt(afterV1(r))} | ${d.stale.length ? d.stale.map((w) => '`' + w + '`').join(', ') : '—'} | ${conclusion(r)} |`)
})
push('')
push('### `removed` 的四条与它们的 `why`')
push('')
push('形状：`{ "old": "<plan id>/<name>", "plan": "<path>", "removed": true, "why": "<一句>" }`，**不带 `new`**（带 `new` 是矛盾）。')
push('')
push('| 条目 | `why` |')
push('|---|---|')
for (const [n, why] of Object.entries(REMOVED)) push(`| \`${n}\` | ${fmt(why)} |`)
push('')
push('**检查器还有一条要求，第四条满足不了，要决策者定。** `test/selection/moved-entries.json` 的 `removed` 行要求“批后没有任何条目还跑它用过的 `case` 文件”（`scripts/check-moved-entries.mjs` 第 36-40 行）。读数是：`gc_promoted_blocks.cml` 只有这 3 条在跑 ⇒ 三条一起删满足；`gc_fib10.cml` 还有 6 条存活条目在跑（`gc.verify_stress_nvm`、`gc.verify_stress_fvm`、`gc.snapshot_json`、`gc.config_and_summary`、`gc.foreign_resource_lifetime`、`gc.poison_selftest`）⇒ `gc.remembered_set_minor_copying` 的 `removed` 行会被检查器拒。二选一：换 `merged` 行，或放开这条检查（都超出车道，报给决策者）。')
push('')
push(`## B —— 只传 flag 的 ${B.length} 条`)
push('')
push('| # | `plan :: entry` | 那一处 flag 的原文 | 结论 | 名字里过时的词 | 按现在测什么起的名字 |')
push('|---|---|---|---|---|---|')
B.forEach((r, i) => {
  const d = decisions.get(r)
  const newCol = d.newName ? '`' + d.newName + '`（' + d.why + '）' : (d.stale.length ? d.why : '名字不动')
  push(`| ${i + 1} | \`${r.file.replace('test/plans/', '')}\` :: \`${r.name}\` | ${fmt(r.evidence)} | ${conclusion(r)} | ${d.stale.length ? d.stale.map((w) => '`' + w + '`').join(', ') : '—'} | ${fmt(newCol)} |`)
})
push('')
push(`## C —— 分代参数、不读数、不传 flag 的 ${C.length} 条`)
push('')
push('| # | `plan :: entry` | 参数原文 | 结论 |')
push('|---|---|---|---|')
C.forEach((r, i) => push(`| ${i + 1} | \`${r.file.replace('test/plans/', '')}\` :: \`${r.name}\` | ${fmt(r.args)} | ${conclusion(r)} |`))
push('')
push('## 交叉读数：`--gc-check poison` 的条目')
push('')
push('毒化只在“对象会搬家”时有内容：`src/kernel/core/mm/gc_debug.cpp#GenerationalAllocatorWithGC::configureDebug` 第 26-31 行，`poisonAtSafepoints` 且没有年轻代拷贝时直接抛 `safepoint poisoning needs the moving collector (--gc-check poison implies the generational collector)`。所以 V1 之后，凡是要 poison 的条目**启动即抛错**，与它们读不读计数无关。')
push('')
const poisonRows = rows.filter((r) => /poison/.test(r.args))
push(`本表 214 条里有 **${poisonRows.length}** 条要 poison：${poisonRows.map((r) => '`' + r.name + '`').join('、')}。它们分布在 A/B 里，不另立一栏；V1 那一笔必须先决定 poison 这个 check 是删掉、还是换成一个分代机制不存在也能读的检查，否则这 ${poisonRows.length} 条会以“抛错”而不是“断言不符”红。`)
push('')
push('## 名字：说得出“现在测什么”的与说不出的')
push('')
push(`名字里带过时词的有 **${staleCount}** 条：能一句话说清现在测什么、给出新名的 **${named.length}** 条，待定 **${pending.length}** 条，名字不含过时词 **${noStale.length}** 条（含 4 条 \`removed\`，不需要新名）。改名是 V1 的第二笔，每改一条要一条 \`moved-entries\` 行：\`{"old": "<plan id>/<name>", "new": "<plan id>/<new>", "plan": "<path>", "split": false}\`。`)
push('')
push('| 条目 | 新名 | 现在测什么 |')
push('|---|---|---|')
for (const r of named) { const d = decisions.get(r); push(`| \`${r.name}\` | \`${d.newName}\` | ${fmt(d.why)} |`) }
push('')
push('**待定的按家族列一句为什么**（不硬编名字）：')
push('')
const fams = new Map()
for (const r of pending) { const d = decisions.get(r); if (!fams.has(d.why)) fams.set(d.why, []); fams.get(d.why).push(r.name) }
for (const [why, names] of fams) push(`- ${why} —— ${names.length} 条：${names.map((n) => '`' + n + '`').join('、')}`)
push('')
push('## 附：生成本页的脚本')
push('')
// 四个反引号开栏：脚本自己含三反引号的围栏行，三反引号会被它截断；这一行直接用原文，不过 § 的转换。
push('````js')
page.push(fs.readFileSync(fileURLToPath(import.meta.url), 'utf8').trimEnd())
push('````')
push('')

process.stdout.write(page.join('\n'))

