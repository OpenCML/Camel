// Copyright (c) the OpenCML Organization
// SPDX-License-Identifier: MIT

// 生成 internal/work/release-0-3-0/v1-assert-table.cn.md：V1 前要改的条目表，按“断言内容”切。
//
// 口径：不看名字，看断言内容——
//   A：期望输出或 verify 里读到“移动 / 晋升 / 年轻代 / 记忆集 / 小回收计数” ⇒ 钉分代行为；
//   B：只是传 `--gc kind=generational` 去跑别的功能 ⇒ 删 flag，断言一字不动；
//   C：用 `nursery_mb=`/`growth_percent=`/`large_budget_mb=` 这类分代参数选/调收集器、断言不读数。
//
// 跑法：node scripts/v1-assert-table.mjs [仓库根]（本脚本在 scripts/ 里，省略参数时仓库根取它的上一级）
//   读 test/plans 整棵树；输出写到标准输出，重定向即成页（见文件末尾）。
//   本脚本不 import 仓库里的任何东西，只用 Node 自带的 fs / path / url。
import fs from 'node:fs'
import path from 'node:path'
import { fileURLToPath } from 'node:url'

const here = path.dirname(fileURLToPath(import.meta.url))
const ROOT = process.argv[2] ? path.resolve(process.argv[2]) : path.resolve(here, '..')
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
const poisonAudit = []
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
    // `--gc-check poison` 的每一条都记下来：V1 保留这个名字、换含义，要逐条核断言读什么。
    if (/poison/.test(all)) {
      const assertText = expects.map(([, v]) => v).join(' | ')
      const MOVES = [
        [/MOVED/, 'MOVED 行'], [/\bmoved\b/, 'moved 读数'], [/\bpromoted\b/, 'promoted 读数'],
        [/youngCopying|young-copying/, '年轻代/拷贝模式'], [/gc\.minor/, '小回收'],
        [/gc\.remembered_set/, '记忆集'], [/gc_promoted_blocks/, '晋升块'], [/gc\.snapshot/, '快照'],
      ]
      const facts = MOVES.filter(([re]) => re.test(assertText)).map(([, w]) => w)
      poisonAudit.push({
        file: path.relative(ROOT, file).replace(/\\/g, '/'),
        name: nm[1], argc: args.replace(/\s+/g, ' '),
        facts, asserts: assertText.replace(/\s+/g, ' '),
        desc: field('desc'),
        pass: (args.match(/"(std::gc::poison|std::gc::remembered_set)"/g) || []).join(', '),
      })
    }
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

// 这 4 条的主题随分代机制一起消失，标 removed，why 写“谁把主题带走”。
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
push('### `gc.remembered_set_minor_copying` 的落点：`removed` 与 `merged` 在检查器里的实测')
push('')
push('`merged` 在这张 map 里的定义是**两条并成一条**（`moved-entries.json` 的 `comment`：“`merged: true` is two entries that ran the same program with the same arguments made one: the old name is gone, the new one holds both entries\' assertions, and only its presence is checked”）；检查器据此按每条 `merged` 减一（`scripts/check-moved-entries.mjs` 第 234 行 `after = before + splits − merges − removeds + addeds`），并要求这条 `old` 前后各恰好一条、`new` 之后恰好一条（第 291-299 行）。所以它是 1→1，**写不出 1→6**。')
push('')
push('实测（一个临时批次：从 `test/plans/stress/mm/gc.plan.toml` 切掉这一条，只改 map，`--before 13575de1f2`）：')
push('')
push('| 写法 | 检查器原文 | 判词 |')
push('|---|---|---|')
push('| `{old, plan, removed: true, why}` | `[moved-entries] 1 map entry (0 split, 0 merged, 1 removed, 0 added), 8189 entries before, 8188 after: the batch holds` | 绿 |')
push('| `{old, new: "stress.mm.gc/gc.config_and_summary", split: false, merged: true, why}` | `[moved-entries] 1 map entry (0 split, 1 merged, 0 removed, 0 added), 8189 entries before, 8188 after: the batch holds` | 绿（但它说的是那一条“持有两条的断言”，而记忆集的断言并没有进到任何一条） |')
push('| 6 条 `merged`，`old` 相同、`new` 各指一条存活条目 | `[moved-entries] entry count: 8189 before, 8188 after; expected 8183 (8189 + 0 split - 6 merged - 0 removed + 0 added)` | 红：每条减一，六条就是减六 |')
push('')
push('`removed` 的那条 case 规则（第 264-286 行的代码）比它上方第 36-40 行的注释窄：注释说“批后没有任何条目还跑它用过的 `case` 文件”，代码实际只把**批后才开始跑**这个 case 的名字算作写者——`gc_fib10.cml` 的另外 6 条在批前就在跑，不算写者，所以这一行走得通（上表第一行就是它）。')
push('')
push('⇒ **落法：记 `removed`**（决策者定；`merged` 那版不用：6 条谁都没接过它的断言，名不副实，写成 6 条又被计数判红）。落点是 V1 那一笔——它要和 plan 里的删除同一个提交，单独落会红（旧名还在，`removed` 却说它批后不留）。行原文：')
push('')
push('```json')
push('{')
push('  "old": "stress.mm.gc/gc.remembered_set_minor_copying",')
push('  "plan": "test/plans/stress/mm/gc.plan.toml",')
push('  "removed": true,')
push('  "why": "its program is still covered by these entries, and the remembered-set topic disappears with the generational mechanism."')
push('}')
push('```')
push('')
push('`why` 只写这句事实，不替“注释比代码严”那条规则辩解（那处不一致归决策者）。')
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
push('## `--gc-check poison`：保留名字，换含义（`D-1207-375` ②）')
push('')
push('新含义：毒化的是**释放的内存**——计数归零释放时把毒值写进那块存储，之后有人读就是用后释放；**加堆校验**；“在安全点上毒化”那一半随安全点一起没了。')
push('')
push('### 现在这三段说明的原文（都被“搬家”钉死）')
push('')
push('```cpp')
push('// poison.h 第 9-21 行')
push('// Safepoint poisoning: the debugging mode that makes a C++ pointer kept across a safepoint')
push('// fail at once (--gc-check poison, docs/technical/36_gc_handle_rules.md).')
push('//')
push('// In this mode every safepoint evacuates the whole young generation, and the collector')
push('// overwrites what the objects left behind with one word, the poison word. The word is the')
push('// address of a page nobody may read, so:')
push('')
push('// gc_debug.cpp 第 26-31 行')
push('    if (config.poisonAtSafepoints) {')
push('        if (!enableYoungGenCopying_) {')
push('            throw std::runtime_error(')
push('                "safepoint poisoning needs the moving collector (--gc-check poison implies "')
push('                "the generational collector)");')
push('        }')
push('')
push('// poison.cpp 第 53-57 行（故障处理器的报告）')
push('        writeAll(')
push('            "[camel] GC poison: a pointer to a Camel object was used after a safepoint moved "')
push('            "the object (a raw pointer was kept across a safepoint; see "')
push('            "docs/technical/36_gc_handle_rules.md)\\n");')
push('```')
push('')
push('### 按新含义改成什么（与 V1 的实现同批落，不单独改）')
push('')
push('```cpp')
push('// poison.h')
push('// Poisoning: the debugging mode that makes a read of freed memory fail at once')
push('// (--gc-check poison). In this mode the free path writes the poison word over the storage a')
push('// value occupied when its last count reaches zero, and heap verification stays on. The word is')
push('// the address of a page nobody may read, so a read of the freed storage faults at once, and a')
push('// reference read out of it faults on its first use. Nothing here depends on an object moving.')
push('')
push('// gc_debug.cpp#configureDebug')
push('    if (config.poisonAtSafepoints) {')
push('        poison::install();   // 不再要求 enableYoungGenCopying_，也不再改 promotionAgeThreshold_')
push('    }')
push('')
push('// poison.cpp 的故障报告')
push('"[camel] GC poison: a value was read out of memory its last count had already released "')
push('"(a pointer kept past the release; see docs/technical/36_gc_handle_rules.md)\\n"')
push('```')
push('')
push(`### ${poisonAudit.length} 条用法逐条核（判据：断言读的是搬家 / 年轻代 / 记忆集 / 晋升 才改）`)
push('')
push('| # | 条目 | 断言里读到的事实 | 结论 | 为什么 |')
push('|---|---|---|---|---|')
poisonAudit.forEach((r, i) => push(`| ${i + 1} | \`${r.name}\` | ${r.facts.length ? r.facts.join('、') : '无'} | ${r.facts.length ? '改' : '照旧'} | ${r.facts.length ? '断言读的就是移动相关的事实' : '断言不读移动相关的事实：含义换了名字没换，条目原样保留'} |`))
push('')
push('核出来的结果：**1 条改**，其余 **照旧**。那 1 条是 `gc.remembered_set_minor_copying`（断言读记忆集），它已在 A 的 `removed` 里。')
push('')
push('44 处 `gc-check", "poison` 里，43 处是条目，第 44 处是**一条 sweep**：`test/plans/feat/mm/gc_poison_sweep.plan.toml` 第 48-50 行把 `--gc-check poison` 注进 smoke/modules/compile/linear/para/trans 与 5 个 consistency plan 的条目里（抽样，fast 层一条/plan，milestone 层全量）。它的 `desc`（第 6-11 行）通篇讲搬家：“every safepoint moves every young object and overwrites where it was, so a C++ pointer kept across a safepoint, a missing root or a stale interior pointer ends the program with a report”。新含义下这段要重写（它保护的是“释放后读”，不再有“安全点搬家”）；它覆盖的条目远比 43 条多，所以 V1 批里**先改这一处 `desc`，再谈条目**。')
push('')
push('另有两条**本体**要跟着改，不在“断言”这一栏：`gc.poison_selftest`（跑 `std::gc::poison`，自检本身是“安全点搬家后旧指针读毒”，`gen.cpp` 第 581-602 行）的 `desc` 与自检一起改成“释放后读”；`poison_prl`（`test/plans/stress/para/handoff_prl_poison.plan.toml`）的 `desc` 同理。按“改写/改名的条目 `desc` 同笔改”，这两处与 V1 那一笔一起落。')
push('')
push('### 正例：**未量**——要代码，按 ④ 与 V1 同批')
push('')
push('“释放后读 → 报用后释放”这条正例今天拿不出来：现在写毒字的只有疏散（`gen.cpp` 第 1067 行附近，`minorGCUnlocked` 覆盖年轻代留下的存储），释放路径（计数归零）里没有写毒；自检 `debugRunPoisonSelfTest`（`gen.cpp:581-602`）测的正是“安全点后旧指针读到毒”。要证明新含义的正例，必须先有释放路径的写毒与改过的自检——两者都是 V1 的实现，按 ④ 不单独改，随 V1 一批落。**本条是未量（unmeasured）**：没有跑过，今天也没有可跑的代码；等 V1 的释放路径写毒与改过的自检落地后才谈得上正例，不用现在的安全点自检冒充。')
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
push('## 附：生成本页的脚本（`scripts/v1-assert-table.mjs`）')
push('')
push('本页由下面这份脚本生成，脚本住在 `scripts/` 里（它是工具，不是页）：`node scripts/v1-assert-table.mjs` 把整页写到标准输出。本附是生成时的源码副本，改脚本要两处一起改。')
push('')
// 四个反引号开栏：脚本自己含三反引号的围栏行，三反引号会被它截断；这一行直接用原文，不过 § 的转换。
push('````js')
page.push(fs.readFileSync(fileURLToPath(import.meta.url), 'utf8').trimEnd())
push('````')
push('')

process.stdout.write(page.join('\n'))

