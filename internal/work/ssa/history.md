# SSA 收尾：默认路径、分支臂里的循环、原地追加、拒绝范围

## 2026-11-30T14:07+08:00 决策者：阶段

（原事项 `ssa-default-path`：SSA 默认路径：嵌套循环的读写、ssa-path 两红、整层 --lowering ssa 比对）

立项，当前阶段：开发。十二小时表第 1 格。fannkuch 根因（keepCell 把下标里的变量标成 cell）已修在 dm/fannkuch-stale，由决策者合。

## 2026-11-30T14:18+08:00 协调者：extract 的两处守卫只挡住部分形状，W8 缩小件仍红

（原事项 `ssa-default-path`：SSA 默认路径：嵌套循环的读写、ssa-path 两红、整层 --lowering ssa 比对）

`eb8cb87fc8` + `ae6d5c0f11` 落码后 `svm` 的流水线输出与直接 `std::fvm` 逐字节相同；但 W8 对齐口径下 `spectral_norm`/`svm` 仍 `PassInternalError`，最小复现 **4 行**（`sync` 里两次 closure 物化）与 **25 行**（函数级 sync + 嵌套 + 张量物化），`cost=rules::default` 也复现。已让 extract 车道把两条钉成 `regress/` 用例，判据是提取后 stdout 与直接 `std::fvm` 逐字节相同；`checkSyncEdges` 不放宽。另：`fannkuch` 在 `--lowering ssa` 下由「具名拒绝」变成 `Unresolved reference`（`:47:1` 声明行），归 `lane-arrangeable` 用最小复现定位是漏绑还是入口该更新。

## 2026-11-30T15:42+08:00 立项（`lane-arrangeable` 的读数，我裁 (C)）

（原事项 `refusal-scope`：循环里写的拒绝范围收窄（297f59bec6 误伤三条））

`297f59bec6`「a write inside a loop whose own value is used keeps its refusal」的判据是"**写**点跨过表达式位置的 `LOOP` 就拒"，**范围过宽**：靠"循环体里写、头顶端口带回"正常工作的形状也被拒。

`--changed` 读数（tip `accd7a299e`，基 `origin/integration`）：
```
[SUMMARY] total: 4959, pass: 4946, fail: 5, skip: 7, known failures: 1
[FAIL] var.loop_carry_nested                                   39.05 ms   ← 新
[FAIL] transpose_loop_escape.two_values_of_two_kinds.nvm      116.13 ms   ← 既有
[FAIL] transpose_loop_escape.int_is_a_zero_tangent_space.nvm  220.62 ms   ← 既有
[FAIL] probe.max_reverse.nvm                                  197.13 ms   ← 新
[FAIL] probe.avg_reverse.nvm                                  195.33 ms   ← 新
```
上一轮（`7141395ac8`，基 `3220b4c92c`）是 `2532 / 3 红`，只有 fannkuch + 两条 transpose ⇒ 这三条是 `297f59bec6` 新引入的。

**裁定 (C)**：不 revert、不再猜一版——把枝 `reset` 到起枝点 `3220b4c92c` 后**只保留 `d8fe710e07` 一笔**（multi-exit 的 `join` 承载主体，判据绿），摘掉 `297f59bec6`（过宽）、`accd7a299e`（紧随的期望更新）、`7141395ac8`（AST 快照——铁律 31 明禁的生成物快照，归车尾记录枝）。fannkuch 四条期望若依赖被摘那笔，退回原样（回到 `Unresolved reference` 已知红）。

**本事项要做**：把条件收窄成"仅当该名字在**外层**还要被读/写"一类更窄的形状；判据见 `item.toml`。

## 2026-11-30T16:02+08:00 立项（决策者 `D-1130-259` ③）

（原事项 `inplace-append-in-arm`：循环 if 臂内的 acc->append 没有原地追加）

格 3（`fvm` 提速）收口：只改 `version_state.h` 的过时注释，事项 `fvm-speed` 转完成；本条另立。

病象：循环里 `if` 臂内 `acc = acc->append<x>`，**旧值在臂里是最后一次使用**（之后没人读）⇒ 按"最后一次使用可原地"的理由应该原地追加，观察到的却不是。

先做**最小复现 + 是否原地的计数证据**（分配数或 `std::stats` 节点/算子数，**按功能判、不计时**），确认后定修法。经手：`lane-parked-rebase`（先复现，不改引擎）。

## 2026-11-30T16:55+08:00 读数：两条缩小型钉住，`extract` 在枝上已不坏

（原事项 `ssa-default-path`：SSA 默认路径：嵌套循环的读写、ssa-path 两红、整层 --lowering ssa 比对）

`lane/ssa-residue@ae6d5c0f11` + 一笔用例：`test/cases/probe/ssa-residue/extract_sync_fork_{map,nested}.cml` 与 `test/plans/feat/probe/ssa-residue/extract_sync_fork.plan.toml`（id `regress.extract_sync_fork`），5/5 PASS，nested 三路 stdout 同为 `895DCB97…F8F167`（与 plain `std::fvm` 逐字节相同），`cost=rules::default` 同结论。**更正**：原先"`extract` 还坏着"的读数是守卫之前 `04bb6db2cc` 的二进制。`--changed` 对尖 7 红中 `probe.max/avg_reverse` 两条是换底偏差（`pools.plan.toml` 的 `248d0595a9` 不在其祖先里）；对 merge-base `fc7fec05d7` 是 5 红 / 新增 0。已批准换底到现尖，换底后重算 coverage 与 AST 并单独一笔。

## 2026-11-30T17:05+08:00 立项（从旧枝 `lane/ssa-path` 里捞出来的唯一代码类独有物）

（原事项 `ssa-loop-in-arm`：分支臂里的循环：携带状态可读 + 写同一个 var 的具名拒绝）

`lane-ssa-residue` 用 `git cherry lane/ssa-default-path lane/ssa-path origin/integration` 逐笔看过旧枝 `lane/ssa-path`：12 笔里 8 笔在 `lane/ssa-default-path` 上无等价补丁，其中**只有 1 笔是代码**——`aad39fe319` 加了 `LoweringClass::LoopInArm`，把"一个写在分支臂里的循环、又写同一个 `var`"这个形状**从内部错误变成具名拒绝**。我枝 `LoopInArm` 出现 0 次（`VarArgument` 23 次、`LoopCarried` 8 次都在）。

它与 `ssa-default-path` 修的那条是**兄弟面**：那条修的是"循环体是流机器自己的工作臂"能跑通（`stream_loop_carried.cml`，`0940361adb`）；这一笔记的是"臂里还有循环、又写同一个 `var`"仍必须被拒，只是要拒得**有名有字**。

**为什么不并进 `lane/ssa-default-path`**：一条分支是一个事项的一份干净交付（r31）；这两件事的验收读数不同（一个是"跑出 3"，一个是"报出哪个拒绝"）。

**落地**：闸降到 40 以下后开 `lane/ssa-loop-in-arm`，从 `aad39fe319` cherry-pick，配一条最小用例（臂里的循环写同一个 var ⇒ 具名拒绝原文），`--changed` 新增红 0。

**旧枝 `lane/ssa-path` 的处置因此改口**：原判"被取代、落地后删"，现在**捞完 `aad39fe319` 再删**——它还有 2 个探针用例（`cut_f_only.cml`、`cut_inc_array_arm.cml`）与 2 个探针计划（`arm_join_region.plan.toml`、`fannkuch.plan.toml`）值得随这一笔一起搬。

## 2026-11-30T17:26+08:00 换底交回（车道读数，原样记）

（原事项 `ssa-default-path`：SSA 默认路径：嵌套循环的读写、ssa-path 两红、整层 --lowering ssa 比对）

- 基底 `ef32a7981e` → 枝尖 **`6534569377`**；**13 笔全部无冲突重放**（`ast_hashes.txt` 按 +10 行干净落下，**没有**走"取尖版重录"那一步）；`git diff ef32a7981e..HEAD --shortstat` = `26 files changed, 853 insertions(+), 116 deletions(-)`（`src/compile/src/gir` 9 个文件、用例 10、计划 5、`internal/probes/fannkuch-default-n7/fannkuch.plan.toml` 1）。
- AST（新基底上跑、未重录即绿）：`[PASS] frontend.ast_record_changed 411.96 ms`、`[PASS] frontend.ast_record 3.77 s`；`ast_hashes.txt` 相对基底只有 +10 行，不丢行、不改旧行。
- `--changed -ChangedBase origin/integration`（实际基底 `ef32a7981e`）：`discovered plans: 169`、`[SUMMARY] total: 2552, pass: 2550, fail: 2`；逐名红只有 `transpose_loop_escape.two_values_of_two_kinds.nvm` 与 `.int_is_a_zero_tangent_space.nvm`（pg96 既有）⇒ **新增红 0**。上一轮同选择集 3612 条；这次 2552 条是基底前进后 `test/plan-selection.json` 选择面变了，不是少测。
- 单独再验两页：`feat/linear` = `total 310, pass 308, fail 0, skip 2`（`var_read_before_region.default 207.60 ms`、`.nvm 110.65 ms` —— 原来那两条红已绿）；`ssa_lowering` 在 `--changed` 选择集里逐名全绿。
- 两次 remote run 的 `EXIT=1` 都不是测试红：是尖上既有的 `check-doc-links` 失效引用（`docs/design/graph-store/plan-roundtrip.cn.md:751` 引 `operator_table.h#passKernelOf`）。**协调者 17:20 已修**（改为 `pass.cpp#passKernelOf`，复验 `no broken links in 62 document(s)`，提交 `7d0e4641d2`）。
- 构建机当时 `[load] 1m 32→90`、多个车道在跑 ⇒ 本轮**只取对错、无计时读数**进页。
- 状态：`lane/ssa-default-path@6534569377`、`status` 0 行、未推、无 `--no-verify`、未加 `known_fail`。**进车前再 fetch + rebase 到当时的尖**（`ast_hashes.txt` 会再撞一次）。

## 2026-11-30T17:30+08:00 读数：两条 fannkuch 探针改成断言今天的拒绝（`bcf0906fb8`）

（原事项 `ssa-default-path`：SSA 默认路径：嵌套循环的读写、ssa-path 两红、整层 --lowering ssa 比对）

`lane/find-race-lowering@bcf0906fb8`（只含两个计划文件，19+/9−，无代码）：两条探针 `expect_exit=1` + **从宿主 `fail/` 原文抄下的子串**——`fannkuch_v1_original.cml:53:9: [Error]: --lowering ssa does not handle a loop-carried \`var\` yet: the \`var\` nperm.`、`:54:9: … the \`var\` flips.`；**只断言这一句**（后面的 `checksum` 与三行 `Unresolved reference` 故意不入断言），所以降低法只修一半时这条不会继续绿。三条注释齐：这是缺陷／条目待登记／修好后改回 `expect_exit=0` + 参考输出两行。
单跑 `-Plan test/plans/probe/ssa-path-write`：两条 `[PASS]`（40.26 / 40.80 ms），`17 / 16 / 1(timed out)`，`TREE_STATE=clean` 两段，`wall 369.2 s`。**那 1 条红是 `ssa_path_write.fannkuch_n7.legacy` 在 `1m load 46` 下 240 s 超时**（`both empty`），推断负载而非行为变化，需在 `load ≤ 8` 时重跑该条坐实。缺陷条目已登记为 backlog `C-1130-247`。

## 2026-11-30T17:45+08:00 读数：换底到 `06efcd24d7` 收口，进合并队列

（原事项 `ssa-default-path`：SSA 默认路径：嵌套循环的读写、ssa-path 两红、整层 --lowering ssa 比对）

`lane/ssa-residue@637a5eb30c`（38 笔）。换底冲突只出现在生成面（`internal/reports/README.md`、`test/selection/coverage-table.json` 各三次），一律取基底版本在尖上重算，没有手工合并任何生成文件；`range-diff fc7fec05d7..ce2de47ef7` vs `06efcd24d7..HEAD` **`!` 条目 0、正文 ± 行 0**。
生成面**单独一笔** `637a5eb30c`：reports index 553 页（414 `.cn.md`：411 索引 + 3 格式段；139 其它）、coverage 2182 行（728 dir / 965 file / 489 none，9381 文件、7604 用例）、AST 106/106、4944 行、0 added / 0 removed。
判据：① 两条 repro `5/5`，stdout 22 字节、sha256 `895DCB97…F8F167`（与换底前逐字节相同，`cost=rules::default` 同结论）；② `regress.extract_sync_fork` 5/5；③ `--changed -ChangedBase origin/integration`（365 计划、5064 条）只有 pg96 那五条（`var_read_before_region`×2、poison 记号、`transpose_loop_escape`×2）⇒ **新增红 0**，且 `probe.max/avg_reverse` 换底后消失（证实是换底偏差）；④ 91 文件全是本枝自己的、生成面只有那三个；⑤ `status` 0、`_tmp*` 0、未推、无 `--no-verify`、`checkSyncEdges` 未动。
⇒ **已进 1 号位队列**（排在 `graph-inline-args` 之后、`docs-examples` 之前）。

## 2026-11-30T17:55+08:00 协调者：`lane/ssa-residue` 38 笔的处置（裁 a 执行结果，本事项记这条枝）

（原事项 `ssa-default-path`：SSA 默认路径：嵌套循环的读写、ssa-path 两红、整层 --lowering ssa 比对）

`lane/ssa-residue`（基 `06efcd24d7`、尖 `637a5eb30c`）38 笔 = 21 笔代码/用例 + 17 笔记录/生成物（含 3 笔同一"rebase 后重生成"的反复重写）。处置：

**① `lane/rewrite-extract` 取消**：`rewrite::extract` 三笔与 `lane/w8-saturation` 里三笔是同一份改动——`06180ba36d`≡`50ce584cb7`（patch-id `92a9754191…`）、`11d68d4336`≡`a704f7746c`（`805c9d722c…`）、`ec21cd2185` 与 `143436910a` 正文三个文件 blob 全同（`4fb56988`/`1a76db6c`/`c133ff29`），patch-id 不同只因多带两行 `ast_hashes.txt`。⇒ 要落 extract 就落 `lane/w8-saturation@143436910a`。

**② `lane/each-family` 等 `lane/find-race-lowering-1` 落尖再建**：11 笔里 4 笔与该枝 patch-id 相同（`c31704d451`≡`cae47bbf3a`、`f0cf32e4ae`≡`2caee6d365`、`48d5f0bb7a`≡`44c0cff935`、`92dc36c798`≡`22cf01c933`），且 `3215397e62` 的父上下文带着它们引入的 `const runtime::EachJoin join = gct->eachKeeps() ? …`；实测 pick 到 `06efcd24d7` 在 `builder_control.cpp` **1 处冲突**就是那行。**没有编中间代码绕过**。⇒ `find-race-lowering-1` 提为进车候选；落尖后建 `lane/each-family`，6 笔压 2 笔（解析+语义 `3215397e62`+`f4e83b8bcd`；用例与 goldens `d82591e9e7`+`3f612201fc`+`7e1be65372`+`448b24bc98`），docs 那笔归文档批，生成物合并时重生成。

**③ 结论**：这条枝本身不再落地；真正还欠的只有 each-family 6 笔。

## 2026-11-30T18:13+08:00 决策者：阶段

（原事项 `ssa-default-path`：SSA 默认路径：嵌套循环的读写、ssa-path 两红、整层 --lowering ssa 比对）

dm/fannkuch-stale（keepCell 只标路径起点变量）已合入 integration 06b816a026。

## 2026-11-30T18:18+08:00 协调者：`aad39fe319` 的移植时机 = 等 `ssa-default-path` 落尖（`lane/ssa-path` 四笔分流）

（原事项 `ssa-default-path`：SSA 默认路径：嵌套循环的读写、ssa-path 两红、整层 --lowering ssa 比对）

`lane/ssa-path`（13 笔，落后 442）里只有一笔是真实现，其余是记录页与 2 行注释：

| 笔 | 内容 | 去向 |
|---|---|---|
| `036ca59cfb` | 只新增 `internal/reports/2026-11-30-ssa-loop-carried-reads.cn.md`（+108） | 记录页；**已救进文档批** |
| `aad39fe319` | 唯一真实现（11 files +396/−30，剥掉夹带报告页 +182 后）：`builder.h`+15、`builder_control.cpp`+59、`builder_expr.cpp`+3、`builder_ssa.cpp`+98、`ssa_lowering.cpp`+2、`ssa_lowering.h`+8、两个新 probe 用例、三个 plan | **等 `ssa-default-path` 落尖后，从尖建 `lane/ssa-readonly-carry`，一次干净 pick** |
| `fb124cdcc5` | 只改同一份记录页 | 记录页；**已救进文档批**（同页最终版 292 行） |
| `2d4ef5e38f` | 纯注释 2 行（`builder.h`、`builder_ssa.cpp`） | 丢（`archive/ssa-path-20261130` 里留着） |

**为什么不现在移植**：`git cherry-pick -n aad39fe319` 到当尖（`af910d3912`）有 4 个冲突文件，其中 `builder_ssa.cpp` 是**语义冲突**——冲突基段逐字就是 `6534569377:builder_ssa.cpp:470-472`（"分支臂写多个声明，join 当元组带过去"），而集成尖同一处是**具名拒绝**（`SsaRefusal::Arm`）。**同一处 `ssa_lowering.plan.toml` 上还留着四代期望句**（集成尖 `arm: perm1` / `036ca59cfb` `loop-carried: nperm` / `aad39fe319` `loop-in-arm: perm1` / `6534569377:190` `arm: nperm`）⇒ 这条语义**还在动**，现在移植等于替作者裁决两棵树的语义。等 `ssa-default-path@6534569377` 落尖，基段与它逐字相同，pick 应零冲突。

机械冲突的解（那时用，先记）：`path_write_check.plan.toml` 与 `arm_join_region.plan.toml` 的 `DU` 取**本笔版本**（尖上没有这两个文件）；报告页那段整段丢；`builder_ssa.cpp` 与 `ssa_lowering.plan.toml` 的语义冲突**不手解**。

## 2026-11-30T19:26+08:00 协调者：阶段

（原事项 `inplace-append-in-arm`：循环 if 臂内的 acc->append 没有原地追加）

开发 → **完成**。`lane/inplace-append-in-arm@e9c6573823` 已合入 integration（免读采用那辆车），读数在当日合并批里。

## 2026-11-30T19:55+08:00 拆枝读数（铁律 31：一事项一枝、同一固定起枝点）

（原事项 `ssa-default-path`：SSA 默认路径：嵌套循环的读写、ssa-path 两红、整层 --lowering ssa 比对）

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

名字与 SSA 两套表示收成一套：默认路径整层绿，分支臂与循环里的写法都能降级，误伤的拒绝收窄。

由 `ssa-default-path`、`ssa-loop-in-arm`、`inplace-append-in-arm`、`refusal-scope` 合成，下面是它们原来的记录，按时间排。

## 2026-11-30T20:24+08:00 协调者：多名字承载这一族收尾（不修不交），附干净尖对照

**判定**：lane/multi-exit-join（多名字承载：把循环头携带的多个名字当元组承载）**不可行**。两趟实验（k==1 也走元组 / k==1 保持原路径）**同形**：	est/plans/feat/compile/ssa_lowering.plan.toml → 	otal 22 / pass 21 / fail 1，ssa_lowering.fannkuch.not_lowered 红，annkuch_v1_original.cml 的 --lowering ssa 给出 :58:13、:62:29、:39:1 三条 Unresolved reference；两趟 provenance 均为 	ip (dirty: 4 files)。

**干净尖对照（同一计划，无改动）**：5b8852b73 上 → **	otal 10 / pass 10 / fail 0**，ssa_lowering.fannkuch.not_lowered **PASS**，钉的是 SemanticDiag::LoweringNotImplemented @ annkuch_v1_original.cml:40:9、句子 `--lowering ssa does not handle a branch arm yet: the ar perm1`。⇒ **尖本身没坏**，连锁来自那 4 个承载改动与尖上 4a47a2859b（"只站在索引里的名字不是写值进去的单元"）、95e2fdb8ba（"新 lowering 不处理的形状是诊断、不是内部错误"）的交互。

**处置**：那两条 dfd02449f 基上的具名拒绝（:49:9 VarArgument，:53/54/55:9 loop-carried）是基准形态；本族不再往下做。枝停在 lane/multi-exit-join@1629d06aba（status 空、未推），备份标签 rchive/multi-exit-pre-squeeze-20261130 → 297f59bec6。**读数口径**：通过用例的 stderr 跑批器不打印，判定依据是"PASS + 计划钉住的名字/句子/位置"与程序实际输出逐字相符，不取原始字节。
## 2026-11-30T23:05+08:00 协调者：
列表跨调用被改写：缺陷在 fold，不在克隆、不在内联
- 逐 pass 前缀（`back_e.cml`，Lang 与 C++ 各跑一份、输出同一张表）：stage0 无 pass 两侧都对（108.0/3 项）；**stage1 加 `opt::fold` 两侧同时错**（216.0/9 项）；stage2/3 同错；stage4 加 inline 才回到 108.0。
- GIR 计数佐证（`std::jgir canonical=true`）：`:struct/copy_arr` **1 → 0**、`DATA` **19 → 20** ⇒ **`fold` 把"循环起点的私有副本"折成了常量本身**，之后 `append_arr_owned` 就写在那个共享常量上。`draft_clone.cpp:405-414` 的 `.runtimeFlags = sourceNode->flags` 证明克隆**带了** `kGCNodeFlagConstant`，`Array::writableInPlace()`（`array.cpp:1082-1103`）对空数组无条件答"独占"且看不到节点标志。
- 决策者裁 (1)：`copy_arr` 的契约是"给一份新的、归你独有的副本"，折成常量就把独有变成共享。落法不许在两个 fold 里各写一句"遇到 `:struct/copy_arr` 跳过"（按名字的特例、两处各一份），改为**在算子声明处加属性**（`allocates`/`fresh` 一类，没有就新增），**所有产出新独有对象的算子都标上**，Lang 的 `opt.cml` 与 `std::cxx::fold` 读同一属性。
- 先前的 8 行"内联里改用复制追加"已 revert（枝净 0 行），改用同一枝做 fold 修法（`task-625`）。

## 2026-12-01T00:30+08:00 **恢复**（决策者 `D-1201-002`）
昨晚"与 CC 无关的不开新"把 `ssa` 误停了。决策者改口：**恢复一格、不停**。两条理由：
1. 负责人早定过"**论文优先，但 SSA 收尾等收敛工作并行不停**"；我把它读成停，是误读。
2. **它其实连着 CC**：覆盖面表（`CC2027/eval/DESIGN.md` §3 RQ3 / §6.5）要证明"Lang 不用改写"，而 `lane-arrangeable` 撞上的那个形状——**循环里 `seen = if … then seen->append(acc) else seen`，if 表达式的臂不算语句分支、穿过它的写被判 `Other` 而拒**——在真实程序里很常见；移植公开代码时撞上就得改写，**表里 Lang 那一列就不干净了**。所以这一格是"读数能不能干净"的前置，不是与 CC 无关的活。

**派工**：用 W9 交完空出的**格 8**，`lane-arrangeable` 从停下的地方接着做，判据 = **`rebinding_loop` 10/10、`--changed` 新增红 0**；之后按覆盖面表移植时撞到的拒绝排先后。

## 2026-12-01T01:10+08:00 格 8 的实现路线：**先做 ③（不触红线），(甲) 等红线确认**
`lane-ssa-residue` 读透后给出现状与两档改法（原文行号可核）：
- **现状**：`builder_ssa.cpp:286-289` 的 `statementBranch = statement && (arm || (armRegions && BRCH))` ⇒ 只有**语句位置**的分支才开 `SsaRegion::Arm`；`seen = if c then … else …` 里的 `if` 处在**值位置**（`statement == false`），`:303-308` 落 `Other`，`:182-195` 于是清 `carried`、拒因落 `refusedAcross`/`Other`。承载侧 `ssa_env.h:98 BranchCarry{name,type,values}` 只有一个值槽、`ssa_env.cpp:178-196` 遇 `several` 直接 `nullopt`；`builder_control.cpp:2372-2382` 用它设 `joinType`。
- **(甲) 值槽改元组**要动 6 处：`ssa_env.h:98` 多载 `BranchCarry`、`ssa_env.cpp:175` 去掉 `several` 拒绝、`builder_control.cpp:2357-2383` 每臂建元组并 `setRegionResult`、`ssaCarried` 读侧多名字投影、`builder_ssa.cpp:219-224` 记账允许多名字、`:277-308` 把**值位置**的 `BRCH` 也算 `statementBranch`（**这一处就是红线入口**）。`k==1` 不会破原有语句分支，但"`k==1` 走原路径"必须加条件：**值位置分支即使 `k==1` 也要走元组**。
- **(乙) 更小的改法 = ③**：当"臂里写的 decl 与分支结果落到的 decl 是同一个、且是写回（`seen->append(acc)`）"时，**JOIN 的值本来就是它** ⇒ 不把这—笔记成跨臂写、`answer.asValue` 不因此翻 false。**只碰写点普查、不动值槽、不触红线**；覆盖面 = 决策者要的那个常见形状。边界：臂里写别的 `var`、或两臂各写不同名字时仍然值槽不够 ⇒ 仍要 (甲)。
**协调者裁决**：**先做 ③**（"先绕，别先改判据"），落在干净当尖的 `lane/ssa-if-arm-place` 一笔上，**不 cherry-pick 承载层 `1629d06aba`**；**(甲) 先不做**，等决策者确认"红线（JOIN 只有一个值槽）的改动权"，点头后另起 `lane/ssa-arm-carry`，与 ③ 分开。
**③ 的判据**：`rebinding_loop.loop_carried` 10/10；最小程序修前拒/修后跑通；**两条负对照**（臂里写另一个 `var` ⇒ 仍拒且拒因具名；两臂各写不同名字 ⇒ 仍拒）；`--changed` 新增红 0。**若负对照变成"写被无视后静默算错"，③ 判错，立即停手。**

## 2026-12-01T01:20+08:00 插件点名 `lane/ssa-path`（落后 206 笔）：**已打存档标签，枝暂留、待 ssa 经手人一句判**
```
lane/ssa-path tip=2d4ef5e38f  ahead=13  behind=669（插件报 206 是上一次读数）
tag: archive/lane-ssa-path → 2d4ef5e38f
worktree: D:/Projects/Camel-wt/ssa-residue2  2d4ef5e38f [lane/ssa-path]   ← 树还在占用
最近 4 笔：
  2d4ef5e38f comments: a comment says what the code does, not when it was decided or where it was read
  fb124cdcc5 report: say why the thirteen cells prove the refusal hits only that shape
  aad39fe319 gir: the head carries the value its body only reads, and an arm's loop refuses its `var`
  036ca59cfb reports: the loop-carried read allowance is one green and one internal error
```
**处置**：13 笔里有"臂的 loop 拒绝它的 `var`"这类**与本格直接相关**的旧实验，且 `ssa-residue2` 那棵树还占着这条枝 ⇒ **不按"存档后删"立即删**：先打存档标签（可回看），**枝条留给 `ssa` 的经手人（`lane-ssa-residue`）一句话判**——只有两种答复："换底到尖端继续"或"无独有内容、删"。**没答复就保持现状**（标签在，不丢东西）。

## 2026-12-01T01:35+08:00 决策者 `D-1201-008`：**SSA 提到与 H2 同档（保格第二位）**；红线走 **(甲)**
1. **今晚先出全语料形状计数表**：语料 = `test/cases/**/*.cml` + `benchmarks/**/*.cml` + 标准库 `src/stdlib/**/*.cml`（`internal/` 除外）；`--lowering ssa` 跑全语料，把**拒绝**（按 `SsaRefusal` 具名形状）、**内部错误**（`Unresolved reference`、断言、崩溃）、**退回 cell** 三类按**形状**归类计数成表，落 `internal/reports/`。**难的形状由决策者写降级规则、车道照做，每形状单独一车，默认路径最后切。**
2. **红线走 (甲)**——决策者的定性：**它是降级的实现取舍，不是语言规则**（设计原则里**没有**"值被使用的 `if` 臂里不许写 `var`"）⇒ JOIN 值槽改成**元组**（分支值 + 各臂写的名字），与语句分支**同一条承载规则**；**注释换成新理由**，提交正文写"**实现取舍，决策者批**"。**先钉 fannkuch 的 `Unresolved reference` 连锁归属，再动 (甲)。**
3. 协调者前一轮批的"③ 小改法（同名写回不记跨臂写）"**作废**：决策者已选 (甲)，两者并存就是两个真相。
**顺序**：① 形状表 → ② 钉 `Unresolved reference` → ③ (甲)（按 6 处清单：`ssa_env.h:98`、`ssa_env.cpp:175` 去 `several` 拒绝、`builder_control.cpp:2357-2383`、`ssaCarried` 读侧多名字投影、`builder_ssa.cpp:219-224`、`:277-308`）。
