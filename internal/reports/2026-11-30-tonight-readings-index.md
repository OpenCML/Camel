# 今晚读数索引：未合 `lane/*` 一条一行

> **这一页同时存在于 `lane/canonical-walk-termination @ 642f09d683`（前 72 行）与本枝（前 72 行原文 + 第四节），
> 落地顺序决定谁为准；若那条枝落在后面，**本枝为准**（本枝是全集：前 72 行原文 + 第四节）；两边前 72 行内容一致。**

> **每行三样可追的东西：枝名、尖（sha）、读数。** 读数只从两个来源进这张表：① 枝与笔数由
> `git rev-list --count origin/integration..<枝>` 现取；② 判据读数转抄协调位本夜回执，行里写明"读数尖"。
> **没给读数的地方写"无读数"，不估、不补。**
>
> 取数时点：本页写入时的 `origin/integration` 尖是 `d807855d11`。

## 一、有未合提交的 26 条

| 枝 | 现尖 | 笔数 | 读数尖 | `[SUMMARY]` | 关键判据读数 | 红表 | 状态 |
|---|---|---|---|---|---|---|---|
| `lane/prl-step3` | `98fa9cdfa0` | 8 | `98fa9cdfa0`（=现尖） | 无读数 | 开关 false 108/108；true 102/108、6 超时 | 无 | 读数已交 |
| `lane/ssa-path` | `8d6ab90029` | 8 | `8d6ab90029`（=现尖） | 无读数 | `ssa_lowering 28/28`、`arr_rmw 2 3` | 无 | 读数已交 |
| `lane/run-is-a-pass` | `b9db69ae36` | 1 | `b9db69ae36`（=现尖） | 无读数 | 三路逐字节同 | 无 | 读数已交 |
| `lane/jit-compile` | `fbb6a0eaa5` | 6 | `fbb6a0eaa5`（=现尖） | 无读数 | `jit_compile 1/1`、`tags 49/49` | 无 | 读数已交 |
| `lane/process-trace-field-domain` | `db0042b96e` | 8 | `200fec68f2`（**≠现尖**） | 无读数 | `each_node 4/4`、`values.cml` 11 EACH+1 LOOP | 无 | **读数尖过期** |
| `lane/cc-forward-backward` | `eca6617352` | 1 | `7a8ec11c24`（**≠现尖**） | 无读数 | `hand_err 1.4e-14`、ORT 差 0.00e+00 | 无 | **读数尖过期** |
| `lane/scheduler-pass-diagnostic` | `0564d32a27` | 4 | `741bf4b7f5`（现尖在其后 1 笔） | 无读数 | `pass_as_value 9/9` | **`diag_json`（已下车）** | **读数尖过期** |
| `lane/canonical-walk-termination` | `02c4666a5e` | 4 | 无读数 | 无读数 | 无读数 | 无 | 读数已交（本班另交，见回执） |
| `lane/knownfail-vmap-call` | `3ae32e3f21` | 2 | 无读数 | 无读数 | 无读数 | 无 | 本班擦痕后新尖 |
| `lane/rename-resnapshot` | `5ad6afc003` | 2 | 无读数 | 无读数 | 无读数 | 无 | 本班擦痕后新尖 |
| `lane/diagnostic-recipe` | `133a9b9d74` | 5 | 无读数 | 无读数 | 无读数 | 无 | 无读数·工作树尚在 |
| `lane/fact-value-not-data` | `aa98172c2e` | 5 | 无读数 | 无读数 | 无读数 | 无 | 无读数·工作树尚在 |
| `lane/gate-without-a-wait` | `fa8229434a` | 3 | 无读数 | 无读数 | 无读数 | 无 | 无读数·工作树尚在 |
| `lane/memory-exhausted-says-reserved` | `f28c7aa37d` | 7 | 无读数 | 无读数 | 无读数 | 无 | 无读数·工作树尚在 |
| `lane/plan-launch-own-root` | `66fb3a1a71` | 1 | 无读数 | 无读数 | 无读数 | 无 | 无读数·工作树尚在 |
| `lane/stale-rows` | `a3e32d1383` | 3 | 无读数 | 无读数 | 无读数 | 无 | 无读数·工作树尚在 |
| `lane/tail-let-position` | `e8ee9da867` | 6 | 无读数 | 无读数 | 无读数 | 无 | 无读数·工作树尚在 |
| `lane/editview-block-b` | `d6c8f9af2f` | 2 | 无读数 | 无读数 | 无读数 | 无 | 无读数·无工作树 |
| `lane/gauge-entry-value` | `7d7ac63660` | 4 | 无读数 | 无读数 | 无读数 | 无 | 无读数·无工作树 |
| `lane/hooks-exec-bit` | `a6846a2707` | 1 | 无读数 | 无读数 | 无读数 | 无 | 已交（模式位修复，判据在回执） |
| `lane/inline-splice-order-edge` | `b566ef3ec7` | 2 | 无读数 | 无读数 | 无读数 | 无 | 无读数·无工作树 |
| `lane/inliner-copy-inherits-waits` | `dbdff52160` | 1 | 无读数 | 无读数 | 无读数 | 无 | 无读数·无工作树 |
| `lane/json-arg-diagnostic` | `9f90ef0f13` | 3 | 无读数 | 无读数 | 无读数 | 无 | 无读数·无工作树 |
| `lane/onnx-run-squashed` | `21faeebcef` | 1 | 无读数 | 无读数 | 无读数 | 无 | 无读数·无工作树 |
| `lane/oper-no-record` | `a2e13ba6d6` | 1 | 无读数 | 无读数 | 无读数 | 无 | 无读数·无工作树 |
| `lane/stdlib-example-reduce-int` | `1a78800162` | 1 | 无读数 | 无读数 | 无读数 | 无 | 无读数·无工作树 |

**三条要按现尖重取**（读数尖已被改写，读数不能平移）：

- `lane/process-trace-field-domain`：读数尖 `200fec68f2`、现尖 `db0042b96e`，前者**不在现尖历史里**——同 subject、不同 sha（`test: the EACH test's third phase pins that a callee's write is refused too`），是 rebase 后的另一份；两树差 39 个文件。
- `lane/cc-forward-backward`：读数尖 `7a8ec11c24`、现尖 `eca6617352`，同样不在现尖历史里，同 subject 的 rebase 副本；两树差 41 个文件。
- `lane/scheduler-pass-diagnostic`：读数尖 `741bf4b7f5` 是现尖 `0564d32a27` 的祖先，但现尖在它之后多了 1 笔（动到 `ast_hashes.txt`、`coverage-table.json` 等 3 个文件），`pass_as_value 9/9` 是那一笔之前的读数。

## 二、已无未合提交的 19 条（`rev-list --count origin/integration..<枝>` = 0）

`lane/arrangeable-flushes-before-exit`、`lane/cc-eval-gen`、`lane/check-doc-snippets-measured`、
`lane/cpp-after-opt`、`lane/cpp-agree`、`lane/dap-entry-value`、`lane/dap-fusion`、
`lane/frame-plan-keepalive`、`lane/grad-fn-value`、`lane/mean-axis-tangent`、`lane/opt-effect-order`、
`lane/printer-never-page`、`lane/region-roots`、`lane/rq1-repro`、`lane/slow-layer-records`、
`lane/soak-two-steps`、`lane/tree-guard-prose`、`lane/variant-abort`、`lane/waits-handed-over`。

> 协调位另给了一条 `backend-speed`：`gc_soak ×2.84`（**改前读数**）。该工作树（`D:/Projects/Camel-wt/backend-speed`）在
> `lane/frame-plan-keepalive @ ea81e14852`，`ahead=0` ⇒ 没有未合提交可挂这个数，它不属于本表任何一行；按"改前"
> 原样记账，等该枝交回后读数再挂尖。

## 三、今晚修好的三件 / 仍在做的两件

**修好（读数见上表对应行）**

1. **prl 三态** —— `lane/prl-step3 @ 98fa9cdfa0`：`prl` 开关 false 108/108、true 102/108（6 超时）。
2. **SSA tuple form** —— `lane/ssa-path @ 8d6ab90029`：`ssa_lowering 28/28`、`arr_rmw 2 3`。
3. **EACH 护栏** —— 读数出自 `lane/process-trace-field-domain @ 200fec68f2`（`each_node 4/4`、`values.cml` 11 EACH+1 LOOP）；
   该枝现尖已到 `db0042b96e`，合前按现尖重取。

**仍在做**

1. **`std::cxx::inline` 区域重建** —— 本表内无对应读数（无读数）。
2. **fvm 帧持有** —— 本表内无对应读数（无读数）。

> 第三节的两项按协调位措辞转写；与具体枝的对应，除第 1–3 条已由上表读数对齐外，**未提供**，不猜。

## 四、今夜其余读数（不挂 `lane/*` 行）

取数时点：本节读数取于 `origin/integration = 6d5150dac1`（2026-11-30 02:38 CST 前后）。
每行仍守顶上的规矩：**尖、层、谁量**三样缺一不写；谁量写"协调位回执"的，就是转抄回执，本枝没有复算。

| 读数 | 尖 | 层 | 谁量 | 落在哪 |
|---|---|---|---|---|
| **pg91 基线的 4 个名字**（原样，供逐名比） | `9cde503bab`（`pushed_develop_sha` 原文 `9cde503babbf297897917d0b9d6e1bf46e626386`） | `fast` | promotion 91 的那次整层读 | `internal/reports/2026-11-30-promotion-91-reds.tsv`、`internal/reports/2026-11-30-promotion-91.record.json` |
| **batch107 整层读** | `6d5150dac1`（= integration；读数 carried-from `178b8a3a1bdc`） | `fast`，`scope=selected` | 协调位回执 | `camel-read/6d5150dac1`（七行） |
| **batch108（`fsh-dev`）整层读** | `0c803c268a`（Merge seat/batch108，02:32；**未落地**） | `fast`，整层 `plans=test/plans` | batch 整层读 | `camel-read/0c803c268a73…` |
| **fast/slow 层判据** | 判据行，无读数尖 | `fast` 才是基线层 | 读代码（本枝） | `scripts/merge-batch.mjs` |
| **`load_class` 的检查器** | `a15c03e4bb`（说明页 `5de0ef262a`） | 检查器本身；`load_class.plan.toml` 走 `-Tier fast` | 本枝 + 构建机（`camel-remote.ps1`） | `internal/reports/2026-11-30-load-class-what-the-classifier-can-and-cannot-see.cn.md` |
| **`selfchecks.red_table_context` 间歇** | PASS `ce79c8d7e9`（690.73 ms）／FAIL `6d5150dac1` | `slow`（计划级） | 协调位回执（`internal/backlog.md` C-1130-123） | `test/plans/feat/tools/selfchecks.plan.toml` |
| **SSA 残余结案** | `8e76dad555`（枝 `lane/ssa-residue`） | 源码计数，不是层 | 该枝 | 见下（页不在本枝） |
| **`dm/access-atomic` 撕裂对照** | `6a69a1856a`（`origin/dm/access-atomic`） | 该枝用例 | 决策者通道回执（`internal/backlog.md` C-1130-133） | 该枝用例 |

**1. pg91 的四个名字（原样）。** 读数本身是 `plans=test/plans / reds=4 / baseline=2026-11-28-promotion-90-reds.tsv / tier=fast / new=0`
——它以 pg90 为基线读、`new=0` 说明四条都已在 pg90 那个 129 名上界里；`record.json` 记 `red_table_rows: 4`，
`next_promotion_compares_against` 指向本表。四条是：

```text
probe.editview	editview.sec2_log
stated_extents	stated_mean_axis_answered_by_the_engine.nvm
transforms	transpose_loop_escape.int_is_a_zero_tangent_space.nvm
transforms	transpose_loop_escape.two_values_of_two_kinds.nvm
```

**2. batch107。** 回执：`[SUMMARY] 5080/5036/8/34`（total/pass/fail/skip）、`3 red, 0 new against pg91`、
`generated-files.json` rc 0、`check-doc-links` exit 0。本枝能复核的是 `camel-read/6d5150dac1` 七行原文：

```text
scope=selected
plans=test/plans/smoke,test/plans/feat/docs_links.plan.toml,…,test/plans/feat/parse/frontend.plan.toml
backends=fvm
reds=3
baseline=2026-11-30-promotion-91-reds.tsv
tier=fast
new=0
carried-from=178b8a3a1bdcfca70a603ffb90c5e9ba7299fa78
```

即 `reds=3`、`new=0`、基线已是 pg91 —— 与回执的"3 red, 0 new"一致；`5080/5036/8/34` 那四个数是回执的，**本枝未复算**。

**3. batch108（`fsh-dev`）。** **已落地 `aaec45a58b`**（11-30 02:43，`Merge seat2/batch108 into integration`）——
座 2 用 `fsh-dev @ 7fcc573cd5` 重做后合的，`7fcc573cd5` 是它的祖先。
**合并前**的读数：`7387 / 7358 / 4 / 22`，`4 red, 0 not in 2026-11-30-promotion-91-reds.tsv` ——
**座 1 的回执数、本枝未复算**；座 2 的 pg92 整层读数还在跑，落地后的整层数由它报，**本页不编 `[SUMMARY]`**。
座 1 那版候选 `0c803c268a` 的推送被 `non-fast-forward` 拒（107 先落地），那个尖至今不属于任何 ref
（`git branch -a --contains` 为空）——**它只是被拒的候选，不是 108 的尖**。

**4. fast/slow 层判据。** `scripts/merge-batch.mjs:126` 写死 `const BASELINE_TIER = 'fast'`；`:672` 的过滤是
`rows.filter((row) => row.red !== false && (row.tier === undefined || row.tier === BASELINE_TIER))`。
（行号属于尖：上面这两个行号是 `6d5150dac1` / `aaec45a58b` 上的；`3316cae254` 上它们是 `:102` 与 `:472`，
本页首版按后者写、写错了尖，已改正。）
所以**条目级 `slow`** 的 `parse.frontend.ast_record` / `parse.frontend.ast_snapshot`，与**计划级 `slow`** 的
`consistency.runner.backend_matrix` / `tools.load_class.tree` / `tools.selfchecks.red_table_context`——
它们**跑了，但不计入**这层的逐名比较；跨尖、跨层都不许按 `total` 比。

**5. `load_class` 检查器。** 本机 `node test/tools/check-load-class.mjs`：改前 **18 WARN / 2 行 FAIL / exit 1**，
改后 **14 WARN / 0 FAIL / exit 0**；构建机 `load_class.plan.toml -Tier fast`：`[SUMMARY] total: 3, pass: 3, fail: 0`、
`[TREE] clean … 988 directories watched`。两句判词原样：

> 单写固定路径今天是没问题的，但它依赖"只有一个测试写它"——这正是量具要留的余地。

> 分类器把被执行的脚本当成写目标（A）、不认 `--root`（B）；两者都是**判断输入**的错，不是被测用例的错。

**6. `selfchecks.red_table_context` 的间歇。** `ce79c8d7e9` 上 PASS 690.73 ms（ENOENT 消失），`6d5150dac1` 上 FAIL。
根因在扫描与保留清理之间：`internal/tools/red-table.mjs:235-236` 先 `readdirSync(root)` 再 `statSync(join(root, id))`，
而 `[RETAIN]` 那一步（`test/tools/run-tests.mjs:6118`）会在两次之间删掉 run 目录 ⇒ ENOENT。
**根因已由 `fsh-dev @ 7fcc573cd5` 修掉**（`red-table: a run directory removed while it is read is skipped, not raised`：
`readdirSync` 带 `withFileTypes`、`ENOENT` 即跳过、自检 20/20）⇒ **不再标 `flaky`**；若 pg92 里它红了，那是真红。
计划文件不动（`test/plans/feat/tools/selfchecks.plan.toml:137` 仍只有 `tier = "slow"`）。

**7. SSA 残余结案。** 词边界数 **64 行**、不带词边界 `git grep -ci 'ssa' -- src` = **1295 行**（差 1231 行全是
`passa*`/`neces*` 的误命中）、residue **0**。读数为该枝 `8e76dad555`、页在 `lane/ssa-residue` 上（不在本枝）：

```text
internal/reports/2026-11-30-ssa-residue-what-was-counted-and-why-there-is-none.cn.md
```

**8. `dm/access-atomic @ 6a69a1856a` 的撕裂对照。** 原用例去锁后五次都不红（每行本来就是一次写，判据抓不到）；
改成 400 路并行各把同一文件整体换成 40 万字节单字母文本再读回、读到混合内容算撕裂之后：
**去锁每次 200–285 次撕裂、带锁三次全绿**。先说清旧判据抓不到，再补一条能抓的。

## 五、读数属于尖：夜里的两个实例

> **读数属于尖，不属于意图；报行号必须带命令与尖。**

### 1. 行号：`:102` 与 `:126` 是同一个文件、同一段构造、两棵树

`scripts/merge-batch.mjs` 里的 `BASELINE_TIER` 与"只比该层"的过滤。两条命令、两段原文：

```text
$ git grep -n 'BASELINE_TIER' 3316cae254 -- scripts/merge-batch.mjs
scripts/merge-batch.mjs:102:const BASELINE_TIER = 'fast'
scripts/merge-batch.mjs:472:    const reds = rows.filter((row) => row.red !== false && (row.tier === undefined || row.tier === BASELINE_TIER))
scripts/merge-batch.mjs:498:            `tier=${BASELINE_TIER}`,

$ git grep -n 'BASELINE_TIER' 6d5150dac1 -- scripts/merge-batch.mjs
scripts/merge-batch.mjs:126:const BASELINE_TIER = 'fast'
scripts/merge-batch.mjs:672:    const reds = rows.filter((row) => row.red !== false && (row.tier === undefined || row.tier === BASELINE_TIER))
scripts/merge-batch.mjs:700:            `tier=${BASELINE_TIER}`,
```

两棵树差 24 行，这不是行号"走了"，是**两个尖**。第四节写着"读数取于 `6d5150dac1`"，行号却是我在自己
工作树（`3316cae254` 的副本）里读的 —— **读数挂在 `6d5150dac1`，行号来自 `3316cae254`**，一句话里混了两个尖。

同一个坑还有一层：`:669-671` 与 `:672` 说的是同一件事的两半 —— `:669-671` 是注释
（"A plan file named as a target runs every case in it, whatever the tier asked for…"），`:672` 才是过滤那一行。
转抄的人写注释行、读代码的人写代码行，各自都不算错，但**只有说清"引的是注释还是代码、在哪个尖上"**，这两组数字才是证词。

### 2. 基线：pg90 的表不能替一个要按 pg91 比的读数说话

`scripts/merge-batch.mjs:548-553` 的注释就是这条规矩的原文：一张红表只有和"写明了它推去的 develop sha"的
同号 `record.json` 摆在一起时才算数，否则比较会把那张表自己的新红当成已知；`:554` 的 `newestRedTable()` 按这条找表，
`:634` 取 `baseline`。

今晚的实例：promotion 91 的记录枝没进 integration、`record.json` 里没有 `pushed_develop_sha`
（两次 publish 失败）⇒ **工具退回 pg90 那张表**（`internal/backlog.md` 的 C-1130-124 段）。
照 pg90 比出来的"0 新增"是**拿错基线换来的安静**，不是树的性质；`9cde503bab` 落地后基线换成 pg91，
同一批数据的判词就换了义。
`lane-editview-a` 的实例，**账见 `internal/backlog.md` 的 C-1130-151**（补卡在 `docs/notes6 @ b3fea1179a`；
本枝的 backlog 副本尚无该行，随协调位那笔落）：它 02:3x 交回时判据 4 用的是
`internal/reports/2026-11-28-promotion-90-reds.tsv`，派工要求改对 **pg91 的 4 条**；**它用 pg91 重做的逐名比
尚未交回**。所以这里记的是"基线已换、读数未回"，**不替它编比对数字**——也正因如此，这一句能指回一张卡，
而不是停在一句"找不到"。

两件事同一个病：**读数挂在哪个尖上、跟哪张表比，和读数本身一样重要**——把前一棵树的行号、前一张表的名字
安到这一次的读数上，数字还是那些数字，意思已经不是那个意思了。