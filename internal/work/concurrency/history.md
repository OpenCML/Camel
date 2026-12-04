# 并发写法：each 家族的 find/race 与原子块

## 2026-11-30T14:07+08:00 决策者：阶段

（原事项 `find-race-lowering`：each 家族：find/race 降级与写法）

立项，当前阶段：合并。十二小时表第 5 格。dm/each-syntax 是写法与建图那一半，由决策者合。

## 2026-11-30T14:07+08:00 决策者：阶段

（原事项 `atomic-block`：原子块与整体写）

立项，当前阶段：合并。

## 2026-11-30T17:46+08:00 协调者：R1（EACH 各轮冲突三处判定合一）并入本事项

（原事项 `find-race-lowering`：each 家族：find/race 降级与写法）

决策者每日审查 R1：**EACH 各轮冲突的三处判定要合一**（
oundsConflict 当前**无调用点**）（出处 `internal/plans/2026-11-30-daily-review.cn.md`，`fsh-dev b5343dac3c`；位置与改法在那一页）。这条与 lane/each-family 同源——那条枝等 lane/find-race-lowering-1 落尖才能建，所以 R1 并进**同一笔交接**，不单独开枝。

## 2026-11-30T19:25+08:00 决策者：换底中

（原事项 `atomic-block`：原子块与整体写）

分支 11-29 做完未合，落后 integration 一千多笔；子代理正在换底到最新尖并只跑碰到的计划，交回后进我的合并位。

## 2026-11-30T19:55+08:00 拆枝读数（铁律 31：一事项一枝、同一固定起枝点）

（原事项 `find-race-lowering`：each 家族：find/race 降级与写法）

四条枝全部起自 **`06efcd24d7`**（同一固定点，只用 cherry-pick、不改历史），`status` 各 0 行、未推、无 `--no-verify`、**无 `record:` 提交**、**无生成面文件**（`internal/reports/**`、`coverage-table.json`、`ast_hashes.txt` 一条没进）、**`dm/each-syntax` 七笔 0 笔**（按 subject + author 双查）。旧枝 `lane/ssa-residue@637a5eb30c` 原样保留作读数基准。
```
lane/w8-saturation        143436910a   3 笔  4 文件 145+/2-
lane/opt-budget           36a6e92322   2 笔  2 文件
lane/find-race-lowering-1 44c0cff935   4 笔  7 文件 106+/12-
lane/ssa-default-path     04ca874834  11 笔 24 文件
```
`--changed -ChangedBase 06efcd24d7`（每枝各一次，`BUILD_EXIT=0`）：
```
w8-saturation        1020/1016/1(skip 3)  ← 唯一红 frontend.ast_record_changed
opt-budget            152/151/0 (known 1) ← 零红
find-race-lowering-1 4841/4831/2 (skip 7) ← 只有 pg96 两条 transpose
ssa-default-path     2451/2448/3          ← pg96 两条 + ast_record_changed
```
**裁定 ①（我）：`frontend.ast_record_changed` 按"合并时统一重生成"记账，不算新红、不进红表、不加 `known_fail`、不许每枝单独带快照重录。** 理由：铁律 31 明写生成物在合并时统一重生成，合并位车尾有一条 AST 记录枝（`-UpdateAstHashes -Check ast-hashes`），枝条上带快照正是 31 要禁的那一类。装车时若记录枝也拒绝（曾出现过），停下报。
**裁定 ②（我）：保留 `lane/find-race-lowering-1` 不改名。** 旧 `lane/find-race-lowering@bcf0906fb8`（witness 的拒绝见证两笔，只改两个 plan 文件）不是同一条交付，它测今天的拒绝，单独装车、落地后打 `archive/` 标签归档。
**放不下的提交**：`fd38296f7d`、`5fc5e9fa48`、`cd9904f8f4`、`faf3a4ca1a`、`8a06445d97`、`3ba114afa8`、`273e21e5ef`、`858f6df7eb`、`3a89cf585e`、`637a5eb30c` 均**只有记录页**，按 31 丢弃；**`a6836edee1`** 经核**没有代码/用例半**（只有 `internal/reports/2026-11-30-ssa-residue-what-was-counted-and-why-there-is-none.cn.md` 一页）⇒ 无处可放，不硬塞。

## 2026-11-30T19:55+08:00 决策者：合并

each 家族的降级与写法，原子块与控制台、文件的整条写出。

由 `find-race-lowering`、`atomic-block` 合成，下面是它们原来的记录，按时间排。

## 2026-11-30T19:34+08:00 协调者：裁定

`find-race-lowering` 的 28 笔不是一件事：**18 笔**是 each/find/race（本流）、**10 笔**是 SSA lowering（属 `ssa` 流，其中 9 笔在 `lane/ssa-path` 上已有等价补丁、走 `git cherry` 全 `-`）。裁定：**只交付 18 笔压成 1 笔**（`each, find and race: the forms are one EACH, joined by First and Fastest`）；3 笔纯记录页不进行；A/C 两段摘掉前先打 `backup/lane-find-race-lowering-bcf0906fb8` 保留可取；换底到当尖后判据 = B 段新增 8 个用例在 **nvm/fvm** 上跑通 + `feat.consistency.comprehension`/`feat.format.core`/`feat.opt.each_node` 相关 plan。
另：`item.toml` 里写的 `dm/each-syntax` 本地与远端都不存在 ⇒ 交回里记一行"疑已合/未推"。

## 2026-12-01T00:05+08:00 决策者：读数

`dm/atomic-block` 与 `dm/access-atomic` 在我的代码车里读出 4 条新红（与 startup-2、each-syntax、cc-supplements 同车），子代理在逐条定位，修好后推给合并位；`find-race-lowering` 在协调者的队列里。

## 2026-11-30T22:40+08:00 协调者：停留超两小时的原因（不是没人做，是队列被闸门冻住）
本事项的车**已交回**、读数齐全，但今晚 21:5x–22:0x 合并队列被一道**尖自身**的闸门红整段冻住：`merge-batch` 跑 `check-plan-fields`，尖上 `prl_stats.plan.toml` 两条缺 `kind` ⇒ `baseline=0 delta=+2 ratchet=grown` ⇒ **任何车都 `exit=2`、`nothing was read or pushed`**（决策者 `D-1130-365` ① 已认这是他接闸门时的判法缺陷：应按"这一批相对它的基新增几条"判，不是对基线文件的绝对增量）。
- 闸门前置车 `lane/prl-stats-kind@867064c280` 已落尖 **`bc280453fe04`**（`delta=+0 ratchet=ok`）；
- 之后的顺序：`onnx` → `docs` → `rq2` → 重构四条 → `prl` 两车 → `opt-inline-rule-tag` → `test-throughput-2`；本事项的车在队列里、有明确位次，**不属于"没人做"**。
- 处置：**不换经手人、不重做、不撤车**；合并位按顺序推，落车即在本事项 `history.md` 记一笔。

## 2026-12-01T02:35+08:00 提醒"合并交回后超两小时"：这个事项的出口只剩一条枝，已派换底重读

**核过的事实**（`git rev-list`/`git cherry` 原文）：`lane/find-race-lowering : ahead=1 behind=5 unapplied=1 last=11-30 19:26`；事项里另外两条 `dm/access-atomic`、`dm/each-syntax` **已不存在**（本地无此枝）⇒ **这个事项还有未进主干的活，只有这一条枝**。
**为什么停了**：它一夜没动，不是没人做，是**没进合并队列**（落后 5 笔、交回时的读数已经过期）。按"交回的活两小时内进合并队列，没进按卡住处理"，这是**卡住**，不是"没方案"。
**派工**：换底到当尖 → 干净树 `-AsMerge` 重读 → 对 `2026-12-01-promotion-102-reds.tsv` 逐名比 → 先跑 trace 预检 0 痕迹 → 交回。解冲突不许猜语义，解不动报"哪几处 + 判断"。
**判**：不改判"没人做"，也不立新事项——**出口就这一辆**，它进队列这个事项就能收口。
## 2026-12-01T04:12:00+08:00 事项状态刷新（插件点名超停留上限 4h01m）

**已完成**：`lane/find-race-lowering @ 7c9626f78b` 已进 integration（随四辆车那批，尖 `97873c1a73` 前后）；事项里"each 家族的 find/race"那部分因此落地。
**仍在办**：`dm/access-atomic`（`dm/` 枝**只做换底与重生成、不合其内容**，且按规矩**冻结前不碰**）；`lane/atomic-block` 系工作等冻结后。
**判**：事项**不撤、不改判**；`since` 刷新到本行时间，免得插件按旧时间继续点它的名。**没有可派的空格**——它的下一步依赖冻结后对 `dm/access-atomic` 的处理。
## 2026-12-01T04:18:00+08:00 stage 改「等冻结」（插件仍点名 4h11m）

**为什么改**：`lane/find-race-lowering` 已进 integration；剩下的只有 `dm/access-atomic`——**`dm/` 枝按规矩只换底与重生成、不合其内容**，且**冻结前不碰**。事项里**没有可派的活**，`开发/合并` 两个 stage 都不再描述它 ⇒ 改 `stage = "等冻结"`，与 `refactor` 同处理。
**冻结后第一件**：`dm/access-atomic` 换底到当尖、重生成、按"只读检查 → 重生成 → 只读检查"过一遍；原子块的语义面再看是否需要单独一枝。
## 2026-12-01T10:55:00+08:00 `dm/each-syntax` 换名为 `dm/each-syntax-2`（决策者 `D-1201-075 ④` 授权）

- **旧枝**：`dm/each-syntax @ 33b0372a85`，末笔是"**只改生成页**"的提交（`docs: the catalogue page of the diagnostics, written by the generator after the rebase`）⇒ `merge-batch` 按 `noiseCommits` **整枝跳过**（今天实测原文："it carries commits that change only generated files or records …, which a lane does not commit"）。
- **处置（协调者执行，授权来自 `D-1201-075 ④`）**：`git branch dm/each-syntax-2 93010af014`（**退掉那笔生成页提交**）、`git tag archive/2026-12-01-dm-each-syntax 33b0372a85`、`git branch -D dm/each-syntax`。生成页交批里的 `-Generate` 重出。
- **卡点**：`dm/each-syntax-2` 与当尖 **11 个文件真文本冲突**（`gct/builder_expr.cpp`、`gct/tree.cpp`、`gir/builder.h`、`gir/builder_control.cpp`、`semantic.cpp`、`registry.tsv`、`semantic.h`、`repetition_form.h`、`parse/src/ast/data.cpp`、`comprehension.plan.toml`、`docs/diagnostics.md`），`behind 508`（`merge-base 5bd6160004`、45 文件里 43 个被上游改过）⇒ **只能枝主换底**；协调者不替决策者解源码/期望冲突。远端另有 `origin/dm/each-syntax @ e76313c8`（更老，`behind 792`），未动、不据它起批。

## 2026-12-01 并行调度的两条 P0 读数（正确性 + 性能各一条）

**正确性**：`std::prl` 在 `--gc-check poison` 下**算错值**。原程序在树里：`test/cases/stress/handoff_prl_poison.cml`（`main` 一句 `println(drive(0, 6, 1))`），计划 `test/plans/stress/para/handoff_prl_poison.plan.toml`。冻结干净产物（`revision 5c4aba744d`、`dirty:false`）、每次新进程、3 组 × 20 次：`poison` + 默认宽度（32 线程）**7/20 错**（含 2 次 `rc=139` SIGSEGV）、`poison` + `-t 8` 2/20、`poison` + `-t 1` **0/20**、无 poison + `-t 8` 0/20、`std::nvm` + poison 0/10 ⇒ 合计 **10/60 = 16.7%**。两种形态：静默错值（`105313 / 784730 / 786407 / 88413 / 698085 / 783707 / 732681`，正确 `786497`）与 poison 断言中止（`a pointer to a Camel object was used after a safepoint moved the object`）。**缺陷随线程宽度上升**；**不开 poison 的"全等"不能否定它**。

**性能**：`merge_sort_pure`（当尖，`--arg n=1000000 --arg block=16`，清窗）：`fvm -t 1` 8.452 s / `prl -t 8` **29.244 s**、cpu/wall **2.96**、**`offered=0 taken=0`** ⇒ 递归重调用没被 fork，并行路径**烧 3 个核还慢 3.46 倍**（不是安静退回串行）。修法目标（决策者 `D-1201-088 (b)`）：两个彼此没路径的递归调用必须同时跑，不可分叉形状上不得比串行慢。

## 00:48 送测 `dm/core-each-concurrency@ab4bfe8372`（`D-1202-331`）

- 内容：each 并发编译侧——轮间重叠的判定不再存进图（`GCEachRef`/`GCEachBody` 的 overlap 字节删除、`reserved1` 归还），改为 `runtime::roundsOverlap(program, graph, owner)` 在用处按 `sem::accessesConflict`（带修饰词）推出，与 `roundsConflict` 共用一个读者；含 node-kinds。
- 读法：默认后端 + 按改动选计划；改动碰 `GCEachRef` 布局与执行计划 ⇒ 按后端所属路径表对相关计划全后端。
- 作者自报：`comprehension`、`comprehension_fallback_reason`、`each_node`、`region_effects_each`、`feat/effects` 全过——读数要复现或否证。
- 队列位置：`core-no-publish-2` 之后、批 B 之前。
- **未完结**：只收值原子操作（`fetch_add`、`set_if_null`、`compare_and_set`）不算冲突那一笔作者在同枝接着做，到时再送一次。

- 2026-12-04 22:1x（协调者） 清理 D-1204-301：枝 $branch 已删，存档标签 $tag（@ 7724fe608e）。**删的是枝，不是这件事**：恢复时从标签重开（git switch -c dm/core-ref-giveback-c archive/dm-core-ref-giveback-c）。
