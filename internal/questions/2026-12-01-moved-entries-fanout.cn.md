# 问题：`moved-entries.json` 表达不了"一个条目长出多个后端臂"，谁改、怎么改

状态：**等决策者**（元层，铁律 18：测试运行器与合并工具归决策者；协调者只列改动面与读数）。
提出：2026-12-01 晚。提出人：协调者。相关：`D-1201-115` 的晋级流程、`--accept-missing` 例外。

## 现象

晋级读数报 `4 case(s) of promotion 110's reading are absent from this one`：

```
para.core/bootstrap_medians, para.core/file_chunk_hash, para.core/filter_keeps_all.nvm, para.core/filter_keeps_all.tf
```

**绝不是丢用例**：前两条在 `test/plans/feat/para/core.plan.toml` 里还在，只是加了 `backends = ["nvm","fvm","prl"]` ⇒ 读数名从 1 个变成 `.nvm/.fvm/.prl` 三条；后两条随 `filter_keeps_all.cml` 被有意换成 `keep_keeps_every_round.cml`（`50216c5c00`）。今晚两次晋级只能用 `--accept-missing` 起跑，**每轮都得开一次例外**。

## 为什么现有映射机制表达不了

- `scripts/promote.mjs:733-740` 把表读成 `Map<old,new>`（1→1）：同 `old` 写三行会被**静默覆盖**，不报错。
- `check-moved-entries.mjs:12-23` 的三种标记都要求**条目数变化**：`split` 是 +1（旧名留下、加时界）、`derived` 反向、`merged` 是 −1。而这两组在**计划空间里根本没改名**（`old == new`、条目数 0 变化），没有"0 变化"这种标记。
- 校验器的名字空间是**计划里声明的条目名**（`<plan id>/<entry.name>`），而读数里是**臂名** `bootstrap_medians.nvm`；校验器看不见臂名（`filter_keeps_all` 那次实测：`para.core/keep_keeps_every_round.nvm: 0 entries after`）。
- ⇒ 已交的 18 行计划空间映射**只让手工校验器绿、对晋级无效**（promote 找 `present.has('para.core\tkeep_keeps_every_round')`，读数行是 `keep_keeps_every_round.nvm`）。

## 三条路（改动面已核，数字在树上量过）

### A（默认推荐）promote 侧按"树声明的臂表"判扇出

1. `test/tools/run-tests.mjs` —— `--list-cases` 的行带上条目声明的后端（`caseRows()` 加 `backends`，没有就省略键；一行一条目不变）。**A 唯一碰 runner 的地方。**
2. `scripts/promote.mjs:748-768` `listPlanTree` 留住该字段（`cases.set(row.name, { tier, backends })`），`:1167` 的 `inTree.get(where)` 改成 `.tier`。
3. `scripts/promote.mjs:1136-1153` 缺席判定加第三支，顺序 **整名在场 → 表映射 → 扇出探针**（探针 = 树里声明了 `to` 且其臂含 `b`、读数里有 `to.<b>`；`to` 来自表，表里没有就是名字本身 ⇒ `bootstrap_medians` 类**一行表都不用**）。插入点在 `:1146-1153` 的 `lost.filter`，**不放** `:1133-1135`（那里要留"import runner + 设后端上限"，`unread()` 必须对被上限漏掉的副本先短路，那些算"本次没读"、不能算"扇出"）；`present`/`moved` 在 `:1128/:1145` 已在手，`inTree` 是 `:1157` 才取 ⇒ 探针不许依赖它。
4. 记录加 `grown_cases`（键名待定）、日志加 `M grew back ends`。
5. 文档同一笔：`docs/test-plans.md:72-73`、`SKILL.md:384-388` 补"只是加了 `backends` 不算搬、不需要行"。
6. `promote.test.mjs` 一个例子（fixture 现成、stub `listcases.mjs` 不用改）：`2026-11-24-promotion-4-durations.tsv:79` 加一行 `q\tbootstrap_medians\tpass\t1\t1`、`BASE_ROWS:155-162` 加 `row('q','bootstrap_medians','pass')`；场景 = 读数只给 `.nvm/.fvm/.prl` 三条 + 树声明 `{name:'q/bootstrap_medians', backends:['nvm','fvm','prl']}`；期望 `phase==='done'`、`grown_cases` 恰一条、`accepted_missing_cases` 不存在、日志 `1 grew back ends`。两条反例：①树里不含它 ⇒ 必须 `failed` 点名（放行只能由树声明决定）；②表里 `q/x.nvm`、读数无它、树里 `q/x` 臂只有 `['fvm']` ⇒ 必须仍 `failed` 点名 `q/x.nvm`。

**为什么不能"按词法剥 `.<后端词>`"**：`test/plans/**` 有 **736** 个声明条目名以某后端词结尾，其中 **31** 个"去掉最后一段"还是**同文件另一条真条目**（例：`map_basic` 声明 `backends=["nvm","fvm","jit","prl"]`，旁边就有真条目 `map_basic.inline_fvm`；`attempt.compiled` 旁边有 `attempt.compiled.inline_jit`）。剥后缀 = 31 次把真条目折进别人的臂 + 705 条没发生过的改名。上面的探针**不剥任何名字**：它只问"树声明的臂表里有没有 `b`"、"读数里有没有 `t.<b>`"，且"整名在场"排最前 ⇒ 读数里还有的用例永远走不到探针；31 个碰撞文件里 `x.inline_fvm` 在 `x` 的臂表（`nvm/fvm/jit/prl`）里查不到 `inline_fvm`，照样判真缺席。

**A 不覆盖**：臂被**撤掉**（`x.nvm` → `x`）仍需一行 `x.nvm → x`；要不要镜像探针（A2）由决策者定。
**A 的残余**：同计划既声明 `x`（带臂）又手写同名臂 `x.<b>` 的，读数里两条同名会合流、探针分不开——那种计划本身已重名，该由 `plan-fields` 拒，不该由映射兜（今晚两组都没这形状）。

### B 表侧扩格式（`"arms": [...]`）

`moved-entries.json:2` schema 加 `arms`（`old` 不走、`new` 与 `old` 同、条目数不变）；`promote.mjs:733-740` 改存 `Map<old,{new,arms}>`、`:1146-1153` 只对带 `arms` 的行做臂探针（不依赖树 listing）；`check-moved-entries.mjs` 三处（`:101-105` 计数 arms 行 +0、`:112-114` 允许旧名留下、`:115-119` 只查在场并要求条目声明的 `backends` 恰好等于 `arms`）；文档三处。
**隐藏成本**：`check-moved-entries.mjs` 今天**没有测试文件** ⇒ B 必须新加 `scripts/check-moved-entries.test.mjs`。**形状问题**：`filter_keeps_all` 是"3 旧名 → 1 个带臂条目"（扇入接扇出），一行 `arms` 表达不了，得 `merged + arms` 组合，否则 B 对已落的三行是倒退；且每加一次 `backends` 都要手写一行——今晚这个缺口就是这么回来的。

### C 写成读数空间的行（零代码）

晋级能过，但手工校验器对每个"臂名作 new"的行都会红（`0 entries after`）⇒ 把缺口从晋级挪到手工校验。

## 协调者的默认做法（决策者不回就照此推进）

1. 22:05 那批**照原样带**已备好的 18 行计划空间映射（治手工校验器、且对 `filter_keeps_all` 正确）；
2. 晋级继续用 `--accept-missing`，但**每轮把四个名字原文记账**并写明"名字变化、判据未放宽"，不允许它变成第二次长期例外；
3. **不动** `promote.mjs` / `run-tests.mjs` / `check-moved-entries.mjs`（元层）；
4. 若决策者选 A，改动面已在本页 1–6 条列全，可直接派给元层或授权协调者派车道。