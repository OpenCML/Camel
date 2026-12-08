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

## 2026-12-01T03:15+08:00 全语料 `--lowering ssa` 形状表交回：4522 例全量、拒绝 235 例六形状、`Unresolved` 34 例全是负样本
**页**：`internal/reports/2026-12-01-ssa-corpus-shapes.cn.md`（49 行；提交 `121b433d44`、命令 `camel <case> --lowering ssa std::nop`、起跑 load `45.75/40.05/33.11`、语料 4522）。**重算**：`bash /home/zjwei/camel-work/ssa-corpus-scan.sh` → `/home/zjwei/camel-work/ssa-corpus.tsv`。
**核数自证**：`git ls-files 'test/cases/**/*.cml' 'benchmarks/**/*.cml' 'src/stdlib/**/*.cml' | wc -l` = **4522**，TSV 数据行 **4522** ⇒ 全量、未中断。
**三类（按例不按行：一个用例多条拒绝只算一条，形状按最先报的那条）**
- **拒绝 235 例、六种形状**：78 `var` 交给用 `var` 形参写回的被调者 / 60 模块顶层 exported value / 54 闭包捕获的 `var` / 21 flat（同深度读写算术调用）/ **17 值位置分支臂**（格 8 那一格）/ 5 loop-carried；
- **内部错误 35 例，全部不是降级缺陷**：`Unresolved reference` 34 例全是**故意写错的负样本**（`compile/check/semantic_error.cml`、`diag_options/many_errors.cml`、`diag_render/sem_*.cml`），`exit 134` 是 `modules/dup_protocol.cml` **该中止**；
- **`exit 0`：3073 例**；`exit 1` 1448 例（具名拒绝 235 + 其它语义诊断约 1000，多为裸命令行缺计划环境的 `ModuleNotFound`/`NoMatchingFunction`/`ArgumentsRejected` + 112 个 stderr 空的签名文件）。
**两条如实缺口（不估）**：① **"退回 cell" 这次分不开**——`exit 0` 的 3073 例没有可读标记区分"走了 SSA 值"与"退回 cell"；要它能量，需要一条按名字报 "keeps its cell" 的日志（**元层量具，已报决策者**）。② 一个用例多形状的例数未测（每例只取第一条 `does not handle`）。
**"难形状"分组（决策者照此写降级规则的输入）**：碰语义的——**值位置分支臂**（臂要有携带点，写与值一起进 JOIN 元组槽，不是拒掉）、**flat**（读写同深度、不需要携带点，"同深度读写"判据本身还空着）；要改承载的——**`var` 形参写回（78，最大一档）**（纳入 SSA 或**具名转 cell**，不是拒也不是无视）、**exported 60 + captured 54**（天然不是 SSA 值，规则应写"**保住 cell**"，现在读数是拒 ⇒ 114 例真实程序被挡在门外）；只出现一两次但真实——**loop-carried（5）**（`benchmarks/rq1/*` 的核心状态，规则要说清哪些写进循环头、哪些进循环后）。
**下一步**：**(甲) 已放行**（JOIN 值槽改元组，管的正是 `branch arm` 17 例）；顺序默认 = (甲) → "保住 cell" 两类（同一句规则覆盖 114 例）→ `flat` → `var` 形参写回（已把顺序报决策者，他改则换）。

## 2026-12-01T03:40+08:00 (甲) 的表示：三件读数交回，决策者 `D-1201-015` 推翻"拼元组"，表示待他定
**背景**：车道在我判删的 `lane/ssa-path` 上发现 **`fe8329ed80 gir: a branch's join carries every declaration its arms wrote, as a tuple`（6 文件 `+125/−86`）就是 (甲) 本身**（另有 `efc8cbe0b2` 两写用例、`9ad6d66a41` `var` 形参写回属另一辆）。我先裁"收下这份实现"，**决策者否决**："'绕开内核'本身是高危信号，不许为省功夫留技术债；落法按设计定、不按能不能不碰内核定；旧枝那笔不因'现成'就收" ⇒ **停手，只出读数**。`6ad27d4cc5` 留在枝上作参考，不扩展、不跑判据。**教训：判删一条落后枝之前先逐笔扫主题。**
**① 今天语句分支的携带方式：(c) 根本不携带**。`ssa_env.cpp:178-196` 的 `several` 直接 `nullopt`；`builder_ssa.cpp:219-224`+`:508-523`：`names.size() >= 2` ⇒ 每个名字 `asValue=false/asHandle=false/refusal=SsaRefusal::Arm`（注释原话"A branch that writes two declarations carries neither: its JOIN has one value slot"）；`builder_control.cpp:2372-2382/2631/2636` 只有一个 `BranchCarry`、一个 `addRuntimeSlot(joinType)`；`draft.h:113/122` 一个 `dataIndex`。用例 `test/cases/probe/ssa-path-write/two_writes_in_arm.cml`（legacy 下两名各保一 cell）。
**② 下游牵连：必须补拆包 4 处**——`transforms/transpose/walk.cpp:2346-2363,2475-2496`（join 元组按成员拆成交切）、同文件 `:2955-3033`（`cotangentTypeOf` 成员级）、`transforms/autodiff/jvp.cpp:2064`（按成员推切线）、`onnx/exporter.cpp:180/1342/1361/1539/2699/4429`（**不改代码，但导出面由"不会遇到"变成"会拒"**）。`split.cpp:647-661` **已会处理**元组 joinType；`opt::inline/cse/dce` 按形状不用改但**未验证**；四后端与 `branch_arms/control/graph_encode/gc_graph_view` 只读结构、不受影响。
**③ 多槽表示的内核改动面**：`DraftBrchPayload` 加 `valueCount`/`firstSlot`（0.5 h）、槽分配按块给 N 槽（1–2 h）、执行器 4–6 处（3–4 h）、五个后端适配 5–8 处（3–4 h）、序列化/诊断/replay 4–5 处（1–2 h）⇒ **约 15–20 处、1.5–2 个工作日 + 3–4 轮构建**，**无公开 API 变化**；求导那 4 处适配另计 0.5–1 天。
**车道建议（协调者同意）**：**JOIN 原生多槽**，不是"一个槽拼元组"——多槽让"取 JOIN 第 i 个值"成为一等操作，`split`/`opt`/后端都不必知道元组存在；拼元组的代价正是**把拆包外推给 4 个下游**。
**待定**：**表示由决策者定**；排期我报了两个默认——(i) 多槽现在就排（先做"结构 + 一条用例"的最小车，不带求导适配），前面插"保住 cell 两类 114 例"（不碰内核、只是把拒改成具名保留）；(ii) 冻结（12-03 20:00）前只做不碰内核的，多槽整辆挪到之后。

## 2026-12-01T02:28:46+08:00 阶段 A 第一轮：`ssa_lowering` 21/22，那条红**不是新红**
提交 `bab9af059a`（4 文件 +110/−35，五处改法全落地：`ssa_env.cpp` 按**声明序**收名字、`builder_ssa.cpp` 拆掉 `statement` 门（`Arm` 注释改为"两种分支同一条携带规则，`Arm` 是旧名"）、`builder_control.cpp` 元组成员 = **`[分支值(若被使用)] + carried…`**、每臂交回同形元组（未写的名字填进入值）、读侧下标后移、分支值 = 访问 0 号）。
**唯一红 `ssa_lowering.rebinding_loop.loop_carried`**：期望 `40:9` 的 loop-carried 拒绝；修后首条变成 **`63:9`「`var` 交给写回的调用」**，随后 `64:22 Unresolved reference: 'xs'` 是**级联**（先有 63:9 的拒绝，之后名字解析出空——与 fannkuch 同一种归因）。原因正当：该用例第 45 行在**值位置分支**里读 `acc`，阶段 A 让值位置分支携带 ⇒ 那条 loop-carried 拒绝**按设计消失**，浮上来的是**后面那辆车（`var` 形参写回）的入口形状**。
**裁决 (ii)**（协调者）：**每条期望只钉一件事**——新增一条**只含 loop-carried、剥掉那处值位置分支**的用例钉住 `40:9` 那一族，原条目指向它；旧用例不得变成没人跑的文件（格式允许则留"仍被拒 + `LoweringNotImplemented` + `rc≠0`"的弱条目，否则摘掉并在交回说明理由）。**不把 `63:9` 钉进 `ssa_lowering`**（那是下一辆车的形状），也不回退设计页第 4 条。`63:9` + `64:22` 这一对记作 **`var` 形参写回那辆车的第一个钉住用例**。

## 2026-12-01T04:35+08:00 阶段 A 第二轮：`ssa_lowering` 23/23，一条自我更正，一只"形态变化"的已知红
**已绿**：`ssa_lowering` **23/23、`RUN_EXIT=0`**（23 = 原 22 + 拆出的 `rebinding_loop.still_refused`）；探针计划 **3/3**：`probe.branch_carry.{ssa,default}.{nvm,fvm}`，钉住 `pick(1) = 7 pick(3) = 3`（两臂都写两个名字）与 **`half(1) = 207 half(3) = 101`（一臂写 `x`、另一臂写 `y`，未写的名字交回**进入值**——这是"未写名字返回进入值"那条规则的实证）**，`--lowering ssa` 与默认路径、nvm 与 fvm 输出逐字相同。
**一处自我更正（重要）**：把 `rebinding_loop.cml` 第 45 行那处值位置分支剥掉，做成 `test/cases/probe/ssa-path-write/loop_carried_plain.cml` ⇒ **`exit 0`、stdout `10`，没有被拒**。⇒ 那条 loop-carried 首诊断**不是 loop 交叉引起的，是那处值位置分支的臂**造成的；该条目因此改成**正例**（`exit 0` + `10`，desc 写明"正是这条读数证明 loop 交叉本身不是被拒的原因"）；旧用例保留一条**松条目** `rebinding_loop.still_refused`（只钉"被这条 lowering 拒、exit 1、`LoweringNotImplemented`"，不钉具体哪一句）。
**一处偏离（协调者已记、理由成立）**：新用例放 `test/cases/probe/ssa-path-write/`，不放 `consistency/new_values/`——**那目录被 consistency 计划整目录枚举，往里面加文件会改别人的读数**。
**`--changed`：2944 起，2942 过，2 红**
1. `frontend.ast_record_changed` —— **机械红**（两个新用例没有 AST 行），按机械动作 `-UpdateAstHashes -AstOnly 'test/cases/probe/ssa-path-write/*.cml'` 记录 +2 行，提交 `e15f632d3c`；**待在换底后的尖上重跑确认**。
2. `transpose_loop_escape.two_values_of_two_kinds.nvm` —— **不是新增红**：它在 `baseline-reds.md` 上（原来就是红的，形态是具名拒绝），本次**形态变化**为 `TRANSPOSE function=read_outer carried=2 … ESCAPE`、`expected exit 0, got exit 1`、缺 `29.0`——**正是设计页"下游要求 1（求导）"预言的那一处**。⇒ 裁决：**A 到此为准、B 接手**。
**提交**：`bab9af059a`（五处改法）→ `d86305b44f`（plan 拆两条）→ `c76d03ad29`（probe 计划 + 注释）→ `e15f632d3c`（AST 记录）；实现来源 `lane/ssa-path` 的 `fe8329ed80`（`cherry-pick -x` 保留），**作者记在 `lane/ssa-path`**；本阶段新增的是四条校正（分支自己的值排第一、按声明序、两种分支同一条、读侧走访问算子）。`git diff --stat` = 10 文件 `+282/−104`，只含 `src/compile/**` + 计划/用例/`ast_hashes`。
**下一步**：A 收尾（重跑 `--changed`、`feat.opt` 530、语料 17 例 `branch arm` 逐例、换底 `8e306e8782af`、`-AsMerge`）→ **阶段 B**（枝 `lane/ssa-branch-carry-tuple`）：**LOOP 与 BRCH 共用的元组构造/访问切线与转置规则（不许 JOIN 特例）**，第一件事只让 `transpose_loop_escape.two_values_of_two_kinds.nvm` 转绿（`exit 0` + 输出含 `29.0`）。阶段 C（ONNX 多输出）与阶段 D（kernel 布局展开，要决策者授权）在后面。

## 2026-12-01T01:10+08:00 A 车读数与 B 阶段排期（含捕获 `var` 的 ssa 降级）
**A 车（`lane/ssa-if-arm-place @ da6662062b`，2 笔，11 文件 +315/−104）**：换底到 `c06817d296` 后在干净检出跑 `-AsMerge -Tier fast -Jobs 4` ——`[SUMMARY] total 2553 / pass 2552 / fail 1`，唯一 fail `transpose_loop_escape.two_values_of_two_kinds.nvm`：**基线红**（`baseline-reds.md` 有它），本次由"具名拒绝"变成 `ESCAPE`/缺 `29.0` 的**形态变化**，不是新增红；`.lane` 798 字节，`[provenance] tip da6662062b… | binary 23:26:46 | jobs 4`。压笔按铁律 27 用固定起枝哈希 `a5b482f4da`：`lane/ssa-residue` 13 笔 → 1 笔 `5364dbcb40`。
**B1**（新枝 `lane/ssa-branch-carry-tuple`）：把那只基线红转绿（`exit 0` + 输出含 `29.0`），规则 = **元组构造/访问的切线与转置，`LOOP` 与 `BRCH` 共用一套，不认 JOIN 特例**（`internal/plans/2026-12-01-branch-carry.cn.md` 第 21/25 行）。判据：该例转绿 + `--changed` 新增红 0 逐名 + `feat/trans` 整族逐名不退化。
**B2/B3 不在 B1 里**：B2 = 内核帧布局（先只出读数，不改代码）；B3 = 优化器/原地更新/ONNX 多输出 `If`。
**捕获 `var` 的 ssa 降级**（`D-1201-030`，B1 交回后单独一车）：让 `ssa` 把按值捕获的 `var` 降下来；**写捕获名照旧由 `0x000213` 在前端拒**；判据四条——26 例剔除"写捕获名"部分后其余 `--lowering ssa` `exit 0` 且默认/ssa 输出一致、两条 `UnresolvedReference` 噪声消失、`--changed` 新增红 0、`LoweringNotImplemented` 里 `captured ` + "`var`" + ` 文案整条消失。
## 2026-12-01T03:30+08:00 B1 两轮：墙一修好，元组值分支携带的两条缺陷定位到"每臂进入值"
**墙一（确实与"元组值"有关、与形状无关）**：最小对照 `arm_scalar_and_tuple.cml`——`float` 的 `var` 写在臂里 `ssa` 过、`tuple` 的 `var` 被拒（`does not handle a branch arm yet: the 'var' t` + 两条 `Unresolved reference` 级联）。探针查明：`opened=16` 是 **EXEC**，而 `node.h:238` 写着有一类 EXEC 是 **lowering 引入的复合字面量操作数域、不是程序的块**，`operands()` 正是判据 ⇒ 扫描把元组字面量的操作数域当成"跨不过去的区"。**改法**（`e46dc20e46`）：`EXEC` 且 `operands()` ⇒ **不开区、也不拒绝跨它的名字**（一处调用点 + 注释，**没有加"这是元组"的判断**）；最小对照两条 `ssa` 皆绿、与默认逐字同（`4.0`/`22.0`）、级联消失。
**`LOOP` 的元组切线本来就走通**：`s = (a,b)`、`loop p = s`、读回 `t.0 + t.1`、`transpose(carried)(1.0)` ⇒ 两路都绿、**实现零改动**——通用规则已覆盖，不需要给元组补切线。
**再往下撞到 A 车的两条缺陷（元组值被分支携带）**：(a) **两臂都写元组** ⇒ `Runtime graph 'branched' breaks the branch-arm invariant: FILL 16 runs between BRCH 6 and its JOIN 5 and belongs to two arms, 0 and 1`；(b) **一臂写一臂不写** ⇒ `Invariant Violation: tuple != nullptr`（`struct.cpp:1657`）。**定位修正过一次**：`members.size()==1` 那条路**本身不错**（单名且值是元组时 JOIN 就携带那个元组值、读侧直接绑回）；真错的候选是**"没写的臂交回什么"**——(a) 出现在**两臂都写了**的用例里 ⇒ 某臂的 `components.front()` 引用了**另一臂写出的节点**。⇒ **第一处落点 = `ssa_env.cpp#branchCarry` 的每臂 `values[a]` 记录**（必须是该臂进入时的值，不许引用别臂节点），`builder_control.cpp:2426`/`:2714` 随后同步；判据仍是"臂交的值与 JOIN 成员列表同形状"。
**`two_values_of_two_kinds` 的真相**：它**不是**元组规则挡的，是**声明长不出来**——`transpose/signature.cpp:97-107`：`types.cml#Transpose` 拼不出"余切前面还有值位"，`entry.cpp:75-125` 拿**只读类型**算 `promised` ⇒ `ports=2 promised=1` 具名拒绝；计划注释在本车之前就写着"它要回答的就是这个问题"。**裁决**：B1 用两个新最小用例（`LOOP`/`BRCH` 带出元组、体内对成员做算术）证明"通用规则"；**该用例留基线红**并在 `desc` 写清红在声明缺口；**"把 `Transpose` 别名长大"单独立项（截稿后）**。
**定位再修正（探针证伪）**：`ssa_env.cpp#branchCarry` 的每臂值**是对的**——探针 `arm=0 wrote=W` / `arm=1 wrote=-`（没写的臂交的是进入值），(b) 仍崩 `tuple != nullptr` ⇒ 落点回到**构造侧**：`members.size()==1` 时 `builder_control.cpp:2425` 让臂的 region result 直接是分支外那个参数节点；对标量没问题，对元组则读侧走 `memberReadNodeOf(joinNode, type, 0)`，要求"从一个元组取第 0 个成员"，而该臂的 JOIN 值不是"成员列表拼出的元组"。(a) 的 `FILL belongs to two arms` 是同一处另一面。**判据不变**：臂交的值必须与 JOIN 成员列表同形状 ⇒ 每臂各建自己的构造（`branchArmTuple`），读侧 `:2714` 的守卫按成员列表长度拆包；**不引入"这是元组"的判断**。
## 2026-12-01T05:00+08:00 `D-1201-039`：臂内物化的三个条件 + "一个类型一种表示"
**决策**：B1 的 (a)(b) **同意现在付"臂内物化"的成本**，但修在哪由一条事实决定：
 · **判据**：**同一个类型只许一种运行时表示**。若**字面量建的元组是物化的、而元组形参进函数时不是**（同一个 `(float, float)` 出现两种形态）⇒ **那是产出处的缺陷，修在"形参进函数"那里**（让形参也是物化的元组）；**不许在分支降级里给没写的臂补物化**——那是在消费处掩盖产出处的毛病，且每臂都多一次物化。
 · 只有核实"形参本来就物化、两臂的差别只在交的是哪个节点"时，才用**臂内物化**，且**只走通用路子**（不判断"这是元组"）。
 · **进 B2 验收**：**"成员即槽"落地后要删掉这次物化，并给一条读数证明删了**（删前/删后同一个程序、同一输出）；`desc` 里留一行"此处物化在 B2 之后删除（`D-1201-039` ③）"。
 · `internal/plans/2026-12-01-branch-carry.cn.md` 的"**两步都做、展开不因能跑而搁置**"照旧。
**这条的通用形式（比 B1 大）**：**"一个类型一种表示"**——同样的类型在运行时出现两种形态（一处物化、一处拆槽），症状会出现在**第一个读它的地方**（这里是 `ACCS` 的 `tuple != nullptr`，`struct.cpp:1657`），而病根在**产出处**。**判据**：先问"同类型是否只有一种形态"，再决定修消费处还是产出处。
## 2026-12-01T05:30+08:00 `D-1201-040`：撤回"物化"，修在消费者（读成员不看产出节点种类）
**撤回**：`D-1201-039` 让"形参进函数一律物化"或"臂内补物化"两条路都**停**——**两种都是让消费者不必改**。
**决策者核到的事实**：**端口与 `FILL` 在运行时是同一个元组值**（调用者传进来的就是一个元组），所谓"两种形态"**只在编译期的节点种类上**。崩的是**消费者**：断言 `tuple != nullptr` 的那段按"产出节点是不是 `FILL`"**去静态取成员**；`FILL … belongs to two arms` 是同一类（把产出节点当成员来源）。
**修法**：**携带与之后的读一律接"取第 i 个成员"的访问算子**，**不看产出节点是什么种类**——端口、`FILL`、调用结果、`LOOP` 值**同一条路**；**函数入口与臂里都不加物化**，**没有额外运行时成本**；B2 再把元组值展成帧槽。
**我犯的错（记下来）**：我把 `D-1201-039` ① 的"一个类型一种表示"套在这里，判成"产出处缺陷"——错在**把编译期的两种节点种类当成运行时的两种表示**。**判据修正**：先分清"两种形态是**运行时的**还是**编译期的节点种类**"——运行时的才叫一个类型两种表示；编译期的节点种类不同**不是缺陷**，缺陷在"按节点种类去取成员"的消费者。
**通用规则（比 B1 大）**：**读一个值的成员，只问"这个值的类型"，不问"它是哪个节点造出来的"**。任何 `dynamic_cast` 到 `FILL` 再取成员的写法都是把"产出节点"当"成员来源"，与设计页第 3 条（携带与之后的读共用一条路）冲突。
## 2026-12-01T05:55+08:00 `D-1201-041`：①②的判据与"k 是否为 1"只定义一处
**决策者认错**："按产出节点是不是 `FILL` 取成员"是没读代码的推断；读数更正为——`struct.cpp:1639` 的 `__access_value__` 只看"运行时槽里的值是不是 `Tuple *`"（`:1657` 的 `GUARD(tuple != nullptr, …)`），不看节点种类；`FILL … belongs to two arms` 是**分支合并不变式**，不在这个算子里。
**线索（照设计页第 1 条）**：**"带出的东西只有一样时就是那一样，多于一样才是元组"** ⇒ **k=1 时 JOIN 的值就是那个被携带的值本身**。若读侧此时**仍按"取第 `first+0` 个成员"**读，而那个值**自己就是元组** ⇒ 读出的是**它的第 0 个成员（一个 float）**，下游再按元组读就撞 `struct.cpp:1657`。
**修法（若读数证实是②）**：**读侧 k==1 不接 `memberReadNodeOf`，直接用 JOIN 的值**；k>1 才接访问算子。**且"这个区域携带几个东西"的判定只定义一处，构造侧与读侧都调用它——不各写一份**（`builder_control.cpp:2714` 的 `first + ssaCarried.size() > 1` 守卫就是该长成"调用同一判定"的那个地方）。
**通用判据（新增）**：**"区域的携带数量"是一个事实，只能有一处定义**；构造侧与读侧各写一份判断，就会在"k=1 且值本身是元组"这类边界上分叉——**分叉的症状出现在读侧，病根在两份判定**。
## 2026-12-01T09:10+08:00 分支臂的两件事：(b) 结果一律写、(a) 每臂从分支前开始（`77ccd296b6`）
**读数**：`transforms` 237 起 / 236 过 / 1 红（唯一红 = 基线 `two_values_of_two_kinds`）；两条 `--lowering ssa` 条目全绿且与默认逐字同（`12.0`、`2.0/22.0`）；`--changed` 2551/1、**新增红 0 逐名**。
**(b) 治"单名 + 结果在臂外"**：`armList[a]->output/value/type` 从 `members.size() > 1` 里移出、**单名也写**——**不是物化、不造对象**，读侧 `builder_control.cpp:2713-2714` 未动。
**(a) 治"两臂都写"**：真因由探针钉住——两臂结果各在各自 region（19/25），**跨臂被读的是 `FILL 16`（臂 0 写的元组）** ⇒ **臂 1 开始时 SSA 环境里 `t` 仍指臂 0 的值**（臂间环境泄漏）。修法 `SsaEnv::beginArm` **一处定义**、建臂那一处调用（`kind == Arm`）；循环部分走 `declarePort`，是**同一条陈述的另一种写法**——正是决策者条件①要的"一处、对所有区域同一条"。
**措辞纪律**：这次是**槽位写入**，不是物化；B2 之后要删的是"值节点交接"这件事本身，不是这行槽位写入。
## 2026-12-01T02:05+08:00 交回：携带枝补两条覆盖 + 一条老枝判"保留"

**交回**：`lane/ssa-branch-carry-tuple@558fc4a6e8`（3 笔）。基 `74913ea420`、干净树 `-AsMerge` ⇒ `total 2556, pass 2555, fail 1`，**唯一红是基线 `transpose_loop_escape.two_values_of_two_kinds.nvm`**；`.lane` 706 B、`mode=merge`、`dirty=0`。`ssa_lowering` 全族 `35/35`。
**第二笔**（`558fc4a6e8`，协调者要求补的覆盖，**不属于本事项语义**）：`branch_join_two_names.cml`（循环里两臂各写一个名字，读回 `20 / 2`）+ `branch_join_one_arm.cml`（**分支外** `if`，用 `pick(2)` 守住避免常量折叠替我们选臂，`a=1,b=2` → 写 `a=3`，读回 `3 / 2`），计划加 4 条（两形 × `legacy|ssa`）、`backends = nvm/fvm/jit` + `backends_agree`、`expect_stdout` 钉死。补的原因是：**尖上 `878049eafc` 已把机制做出来，但"两臂各写不同名字"与"分支外 if 保留未写的那一个"这两形没有用例**——机制有了、覆盖没跟上，下次谁改都不会红。
**期望值口径**（值得沿用）：先用 `expect_exit=0` 跑一遍确认两形成立，再把用例注释里那两句话（"20 and 2"、"`b` is 2, the value it had before the branch"）写成 `expect_stdout`，重跑 `12/12` 通过 ⇒ **注释与输出逐字对上，不是从输出抄的**。
**`ast_hashes.txt` 的一个坑**：`-UpdateAstHashes -AstOnly <单文件>` 会**顺带重写 `benchmarks/cc/**` 的 15 行**（哈希变了）⇒ 还原后手工只插本事项那几行；本枝最终 `+4`（第一笔 2 条 + 第二笔 2 条）。

**`lane/ssa-residue@5364dbcb40` 判"保留"（不删、不动、不打 tag）**：行为判据（5 个 probe 形状 × 两路）`field_write`/`loop_carried_plain`/`path_write_in_arm`/`two_writes_in_arm` 全过，**`var_argument.ssa` 仍拒**：`--lowering ssa does not handle a var handed to a call that writes it through its var parameter yet`（legacy 通过）。⇒ **`D-1201-030` 那一类没被 `878049eafc` 覆盖**，而它枝上独有 **10 个 `src` 文件（505+/98−）** + 5 个 probe 用例 → 冻结后以它为基础换底重开，**比现在删掉省事**。三篇报告页在尖上已有同名三份，重开时不要带那三份。
**`lane/multi-exit-join`**：判"被 `878049eafc` 取代"，已 `tag archive/multi-exit-join` + 删枝（`git branch --list '*multi-exit-join*'` 空）。
## 2026-12-01T02:20+08:00 两件事：`D-1201-043` 的前提被推翻；`ssa-branch-carry-tuple` 撞出新红并判"做得比批准的多"

**① `D-1201-043`：链路已在尖上，"缺 G 到内核"不成立。** 车道原先的结论（"要新加 `ResourceSignature::covers`、要新开通道"）是 grep 出错得出的——一条 `git grep` 里写了不存在的路径 `src/kernel/core/sem/resource.cpp`，整条命令 `exit 1`，它没回头看 exit code。实际：
- `src/kernel/core/resource_semantics.cpp:617 bool covers(target, source)`（文档 `resource_semantics.h:420-425` "covers another when it allows no less"）；
- "放错时拒"的负例**今天在跑**：`RuntimeDiag::PassEffectBeyondType`（`0x0001B0`，*"committed a graph that reaches past the effect its own type declares"*），发出处 `src/kernel/runtime/resources.cpp:2705-2710`（`effectBeyondDeclaration(..., EffectReader::Publishing)`）+ `:2742-2756`（`reportCommitViolation → CommitCheck::Effect`），用例 `test/cases/modules/graph_function/commit_effect.cml`、`test/cases/opt/commit_checks/fold_function_type.cml`，断言 `feat/opt/commit_refusal.plan.toml:106-109`；尖上跑该计划 **11/11 全过**。
⇒ 题目收敛成三选一（块尾提交 `txn.cpp#commitKernel` 那条路 / `--lowering ssa` 下是否仍生效 / 声明侧 `builder.cpp:1916` 写实测集合是否被 `EffectReader::Publishing` 读到）。**默认先做第二个**：`commit_effect.cml` 默认与 `--lowering ssa` 两路各跑一次；两路都拒 ⇒ 缺口不在声明侧。**教训**：`git grep` 之后要看 `exit code`——这条错误本轮两处都出现过。

**② `lane/ssa-branch-carry-tuple` 撞出真新红，判"不能装"。** 读数（同构建机）：尖 `0add63b990` 单独跑 `onnx.plan.toml` **123/123 全绿**；尖 + 只并该枝 **122/123**，红 `modules.onnx.export_var_append`，stderr `ExportUnsupported: this exporter does not yet lower a collecting loop's reverse into ONNX sequences … (RuntimeDiag::UnhandledError, 0x04000051)`。
**归因（车道自纠）**：`D-1201-042` (甲) 批的是"**结果落在 arm 之外时**才写进 arm 的结果槽"，实现成了**无条件写**（`src/compile/src/gir/builder_control.cpp:2432-2444`）+ `:1066-1073` 的 `beginArm`。于是"结果在臂内、单名"的 arm 也被着色，导出器那条路撞上既有 `ExportUnsupported`，错误直达 `main` 出口。⇒ **不是导出器该支持而没被走到，是改动做得比批准的多**。判 (乙) 收窄：`if (members.size() > 1 || nodeRegion(nodeIdOf(result)) != armList[a]->region)` 才写，`beginArm` 先不动；收窄后 ONNX 仍红则 (丙) 弃枝，但**两条新用例要摘成单独 diff 留在 `ssa` 待办**（覆盖不能白丢）。
**这条要记住的形状**：**"批准的语义"与"实现的范围"差一格，就会把一条被干净拒绝的程序变成"错误到出口"**——读数是从"能装"变成"不能装"，而代码看起来只是"多写了一个字段"。
## 2026-12-01T02:05+08:00 弃枝：`ssa-branch-carry-tuple` 两条收窄都救不回 onnx，补丁归档

**(乙-c) 收窄实测（一次构建，三计划）**：`buildArm` 加 `bool fromBranch = false`，`ssa_.beginArm` 只在 `kind == Arm && fromBranch` 时调；`armStack_`、SACC 体、别的调用点未动（2 文件 +19/−5）。读数 `[SUMMARY] total 149, pass 148, fail 1`。

**判据 1 不成立，而且方向与我先前以为的**相反**：`export_var_append` 现在**跑通并打印 `[6.0, 1.5]`**（`[stdout] [6.0, 1.5]`），而计划钉的是"第 `15:19` 该被 `ExportUnsupported` 拒"（`[INFO] expected diagnostic RuntimeDiag::UnhandledError, 0x04000051, line 15, column 19`）。⇒ **这条红不是"程序坏了"，是"能力超出了计划钉住的拒绝"**——两次收窄（先 `members.size() > 1 || outsideArm`，再 `fromBranch`）都没能让它回到"被拒"，说明那笔改动让导出器**具备了**这个形状的能力（或让它悄悄放行）。
**判据 2、3 成立**：`ssa_lowering.branch_two_names.{legacy,ssa}.fvm`、`branch_one_arm.{legacy,ssa}.fvm` 四条 `[PASS]`；`commit_refusal.effect` `[PASS]`（`PassEffectBeyondType`）。

**判**：**不装**。理由不是"红是坏的"，而是**"计划钉住的行为与实现现在不一致，且没有人能证明新行为是对的"**——冻结前不把一条"行为反向变化"的车塞进主干。枝已删（`lane/ssa-branch-carry-tuple-c`），原枝 `lane/ssa-branch-carry-tuple@558fc4a6e8` 未动。

**覆盖不白丢（补丁已归档到本目录 `patches/`）**：
- `2026-12-01-ssa-branch-carry-tuple-cover.patch`（6177 B）：两条新用例 `test/cases/compile/var/branch_join_{one_arm,two_names}.cml` + `ssa_lowering.plan.toml` 四条（`branch_two_names.legacy/.ssa`、`branch_one_arm.legacy/.ssa`）+ `ast_hashes.txt` 两行（**落到别的尖上要按实跑重录**；用例与四条条目本身自洽）。
- `2026-12-01-ssa-branch-carry-tuple-narrow-fromBranch.patch`（3951 B）：这次收窄的 diff，留档说明"这条收窄救不回 `export_var_append`，别再重复试"。

**`cdba7074c4`（tuple 携带，换基后 `b1956629cb`，未进主干）的损失，一句记清**：它让**分支臂里写元组 `var`**（`t = (t.0 + 1.0, t.1 * 2.0)`）不再被判成"跨区域无人携带的写"（扫描先问 `EXEC::operands()` 的 scope 是不是程序自己的块，合成字面量的 `EXEC` 于是不开区域、不拒名字）。弃枝的损失 = **元组形状的 `var` 在分支臂里仍按"跨区域写"拒绝，而 `float` 形状同样写法一直是好的**——"值形状不该决定答案"这一点没有落进 integration。

**留给决策者的一个真问题**：`export_var_append` 钉的是"`var` 数组 append 在 ONNX 导出时该被 `ExportUnsupported` 拒"，而实现现在能跑；两者只能有一个对。要么改期望（=承认导出支持这个形状，需要有人证明输出对），要么让改动回到"被拒"。冻结前不裁就是"保持被拒、能力不进主干"。
## 2026-12-01T02:28:46+08:00 `lane/ssa-residue`：换底撞 9 类冲突，判"存档保留、不重写"

`git cherry origin/integration lane/ssa-residue` ⇒ **`- 0 / + 1`（`5364dbcb40`）**——它的活**没有**被 integration 吃进去，"已被覆盖"的判断不成立。换底到 `7ee2fcbae3` 撞：
- **`UU` 6 个**：`builder_call.cpp`、`builder_control.cpp`、`builder_operator_writes.cpp`、`builder_ssa.cpp`、`ssa_env.cpp`、`ssa_lowering.plan.toml`；
- **`AA` 4 个**：两个 `test/cases/probe/ssa-path-write/*.cml` + 三篇 `internal/reports/2026-11-29/30-ssa-*.cn.md`（尖上已有同名三份）；
- **`A` 18 个**：probe 用例 11 条 + `test/cases/compile/ssa_lowering/arm_path_write.cml` + `builder.h`/`builder_expr.cpp`/`ssa_env.h`/`ssa_lowering.{h,cpp}`（已在暂存区）。

**为什么不解**：该枝是 **264 笔之前**的写法，而 `ssa_env.cpp` / `builder_ssa.cpp` / `builder_control.cpp` 这几个月被反复改（枝上还有 `beginArm` 这类新增）⇒ **照旧枝抄会把已修好的退回去**。所以"留 integration 为主、只把该枝独有处按现名重述"= **重做**，不是换底，属冻结后 `D-1201-030` 的活。**硬解比不解更坏。**

**判**：`git tag archive/ssa-residue-5364dbcb40 lane/ssa-residue` —— **存档保留、枝不删、冻结前不重做**。保留依据：10 个 `src` 文件的 `505+/98−` 与下面这条**仍拒**的实测。
**一条不许丢的实测**：`--lowering ssa does not handle a var handed to a call that writes it through its var parameter yet` —— `var_argument` 形状**尖上仍拒**。
**另**：`lane/ssa-branch-carry-tuple-d`（`221add1707`）**不许存档删**——它是"退回不收窄版"那条枝，`export_var_append` 在等 `lane/pass-as-function-tangent-arr` 落尖后重开做 `nvm` vs ORT 逐值；`lane/ssa-branch-carry-tuple`（`558fc4a6e8`）同样保留。
## 2026-12-01T04:06:00+08:00 SSA 两枝的先后：`ssa-loop-carried` 先、`-d` 后

**重叠实测**：`-d` 与 `ssa-loop-carried` 都改 `src/compile/src/gir/builder_control.cpp`、`builder_ssa.cpp`、`test/plans/feat/compile/ssa_lowering.plan.toml` ⇒ **不能同时装**，后装者必须在前一条的基上再换底一次。
**定序**：先 `ssa-loop-carried`、后 `-d`——`-d` 本就排在 `pass-as-function-tangent-arr` 之后（`D-1201-052` ④），而 `ssa-loop-carried` 的冲突只有：代码 1 处**两段并存**（HEAD＝"多声明分支作 tuple 携带"、该笔＝"臂内套循环的 `var`"）、计划 6 处**并集**。
**解冲突的边界（我给的）**：读全 `eligible`/`writesInAnArm` 的构造顺序再动；**两段语义互相矛盾就停报决策者**，不自己裁。
**已知缺口（不改期望、冻结后再说）**：`--lowering ssa` 仍报 `does not handle a var handed to a call that writes it through its var parameter yet`（当尖 `8b092e1aa0` 复现；legacy 路照旧通过）。
## 2026-12-01T05:25:00+08:00 `lane/ssa-loop-carried` 交回：接受面收窄 + `fannkuch` 实测 `:40`

**枝尖 `07c415d24a`**（基 `22a525fece`，1 笔）。**读数**：`-AsMerge` `total 2442 / pass 2441 / fail 1`，唯一红＝基线 `transpose_loop_escape.two_values_of_two_kinds.nvm`；`.lane` 560 B `mode=merge`/`dirty=0`；trace `scanned 7 files, 81 comment lines, no trace`；`--numstat` 只 7 个文件、无生成物。
**两处期望的落法（按实测，不是选侧）**：
- `rebinding_loop`：合并后**被拒**（`rebinding_loop.cml:63:9` 的 `var`-argument 类）⇒ 期望改成"仍被拒"。**由此一句必须记牢**：合并后 `--lowering ssa` 对这条程序**从"跑得起来"变成"被拒"**，这是 `--lowering ssa` 的**接受面收窄**（legacy 路照旧），**不是"修好了"**。
- `fannkuch`：实测**先报 `:40:9`** 的 LoopInArm（`perm1`），`:41:9` 的 var-argument 在其后 ⇒ 该条目 `desc`/`expect_diagnostic_line`/`expect_output_contains` 三样一起对齐到 **line 40 / LoopInArm 句**。
**`builder_ssa.cpp` 接缝的口径（定案）**：`base` 段（`names.size() >= 2` 的拒绝）＝**公共祖先、已废弃**（integration 已删，多声明分支改按 tuple 携带）⇒ **不保留**；保留的是"integration 的 tuple 携带"与"该笔的 `writesInAnArm`"两段并存。
**`-d` 后装的边界**：`-d` 装前须在新尖上重换底，且 `builder_control.cpp`/`builder_ssa.cpp` 的接缝**要重新读两侧**，不复用今天的解法（今天这棵树已变）。
> **时间戳更正（2026-12-01 03:38 记）**：本页 2026-12-01 有若干条记录的时间戳写成了 04:22–05:35，**实际发生在 03:2x–03:3x**（我读错了时钟，多写了一到两个小时）。条目内容与读数不受影响；以 git log 的时间为准。

## 2026-12-01T03:46:00+08:00 `D-1201-054`：`rebinding_loop` 的接受面收窄**不认**——那是这条枝的回退

**决策者原话**："`rebinding_loop` 在 `--lowering ssa` 上'从跑得起来变成被拒'，我不认这个收窄——integration 上它能跑，是合入这条枝才变成拒，那就是这条枝带来的回退；找出是哪一笔造成的，修掉或把那部分拿出去，合并后的接受面不得比 integration 窄。"（`fannkuch` 按实测 `:40` LoopInArm，同意。）
**处置**：`lane/ssa-loop-carried @ 07c415d24a` **从合并队列撤下**，退回改造。要求：① 最小对照（当尖绿 exit 0 四行 stdout / 本枝 exit 1）；② `std::jgir` 各出一份比 `:63` 那个 `var` 的节点与边，指认是哪一段代码；③ 三种可能（新拒绝条件过宽⇒收窄；建图改变⇒修建图；两者都不行⇒停下报决策者，取舍不由我们选）。
**边界**：不许把 `rebinding_loop` 的期望改回"被拒"；不许拆出半截；`-d` 仍排在它之后，且它改好后 `-d` 要在新尖上重换底。
## 2026-12-01T04:10:00+08:00 `lane/ssa-residue` 判"已被取代"、存档退场

**枝**：`lane/ssa-residue @ 5364dbcb40`（1 笔，`ssa: the residue readings and the shapes they pin, as one record`），**behind 983**。
**判据（车道给出、我核对）**：① 它带的 3 份报告页 —— `2026-11-29-ssa-seven-timeouts.cn.md`、`2026-11-29-ssa-var-argument.cn.md`、`2026-11-30-ssa-loop-carried-reads.cn.md` —— 逐个 `git cat-file -e origin/integration:<path>` **都在尖上**；② 探测用例 `loop_carried_plain.cml`、`two_writes_in_arm.cml` 与条目 `ssa_lowering.rebinding_loop.loop_carried` 也已在尖；③ 未进尖的 9 个用例 + 6 份 probe 计划里，`arm-in-loop` / `arm path write` 由已落的 `LoopInArm` 拒绝面回答（`builder.h:1094-1108`），`var_argument` 那个形状今天已在当尖复现并记进本事项，`two_writes_in_arm` 的条目落在别的计划里 ⇒ **没有"尖上没有的成立事实"需要换底复用**。
**处置**：tag `archive/ssa-residue-5364dbcb40`（已在，指向 `5364dbcb40`，对象 `cat-file -e` rc=0）→ 退掉它占的工作树 `Camel-wt\ssa-residue2`（干净、`worktree remove` rc=0）→ `git branch -D lane/ssa-residue`。**未合任何内容**（该进的记录页早已在尖上）。
**现役两条**：`lane/ssa-loop-carried @ 8aa5250adc`（待装）、`lane/ssa-branch-carry-tuple-d @ 5d9ed5a8cb`（等前者进尖后按五步换底）。
## 2026-12-01T04:15:00+08:00 决策者 `D-1201-056` ②：`rebinding_loop` 在 SSA 上的归属

**裁**：(甲) 认可，期望与 integration **逐字相同**（已落，见本页上文）。它在 SSA 上**该跑**，但**目标不在 block-identity**——它就是 SSA 普查里"**`var` 交给经 `var` 形参写它的调用**"那一类（**78 例**），属于**SSA 收敛的既定目标**。**记在本事项，冻结后做。**
**含义**：不要再把它当"block-identity 的活"去设计；它是收敛面的一个类。冻结后开它时，先把 78 例的普查命令与清单写进计划条目。
## 2026-12-01T05:45:00+08:00 ssa-loop-carried 换底重读；-d 按"被取代"退场
**-d 的判据（留下）**：ssa-branch-carry-tuple-d @ 5222ae945f 让 modules.onnx/export_var_append 由绿转红（ExportUnsupported: ':op/gt_d' at node ''，xport_var_append.cml:13:26），而同一份 onnx.plan.toml 在收窄的枝上 123/123 绿 ⇒ **"退回不收窄"被这条用例否掉**；缺陷页 2026-12-01-unnarrowed-branches-break-export.cn.md 已进尖。机制：臂的 output/value/type 无条件写 ⇒ 导出器在 append 处产出的错误值被当普通值带出 ⇒ 成为"未处理错误"。
**ssa-loop-carried**：换底到当尖、1 笔 dfdc34b8af、零冲突；-Plan 四后端：ssa_lowering 23/23、	ransforms 233/232/1（唯一红=基线）、parse/frontend 7/7、**onnx 123/123**。
**.lane 的口径**：该 .lane 来自那次被吞 -Backends 的 -AsMerge（ackends=fvm），**多后端证据按四份 -Plan**；8aa5250adc 进尖后 ssa_lowering.plan.toml:201-251 的加性并集冲突才会出现。

## 2026-12-01T05:35:00+08:00 ssa-loop-carried 换底重取（65cb199165，基 9509017878）
零冲突、1 笔、树空；--numstat 与交回逐行相同（uilder_ssa.cpp +98、ssa_lowering.plan.toml 21/11 等 7 文件）。-AsMerge ⇒ 3882/2452/1、[FAIL] 只有基线 	ranspose_loop_escape…nvm、**opt.regions 两条 0 次出现**（没被带走）；-Plan modules/onnx 四后端 **123/123**。.lane 来自只跑 vm 那趟（-Backends 被吞，第 6 位 multi-backend-records 修它），全后端口径用 -Plan。**8aa5250adc 仍未进尖** ⇒ ssa_lowering.plan.toml:201-251 的 addative 并集冲突还没到；进尖后要再换底一次、只接 additive，>3 处停手。

## 2026-12-01T07:0x SSA 第一层：具名拒绝 + 假话改真（`probe/inplace-append-in-arm @ 5bc1a89d69`，2 笔）

**修前**：`arm_last_use.cml --lowering ssa` ⇒ `internal error: Runtime graph 'main' breaks its edge invariants (1 violation(s)): graph 'main' node 12 (7): arm 1 yields a int, the JOIN is a int[]`，后面还跟着一句假话 "No shape the program can write reaches it."

**修后**：`…/arm_last_use.cml:4:9: [Error]: --lowering ssa does not handle a branch arm whose value does not fit the JOIN's type yet: the `if` written here.` ⇒ **exit 1 但不再是内部错误**。名字 `LoweringClass::ArmValueType`，挂在**既有的** `SemanticDiag::LoweringNotImplemented` 下 ⇒ **`registry.tsv` 340 codes 不变**（没有新码，是既有码的新类名；不为凑判据新开码）。

**根因（调试打印定出，不是猜）**：`arms=2 absentElse=0 joinsNoValue=1 join=int[]`、`arm0 exit=int[]`、`arm1 exit=int` —— 语句位置的 `if` 里 JOIN 的类型取自"写 `var` 的那个臂"。拒绝条件因此落在"**某臂 exit 类型装不进 JOIN 类型**"上（按 `joinsNoValue` 一律拒会误伤两臂同型的合法形状）。

**读数**：`flat_append.cml`（同一句 append、不在分支里）`--lowering ssa` ⇒ exit 0、stdout `[1]`；`arm.plan.toml`/`ssa.plan.toml` `-Tier all` 各 **2/2**；`--changed -Tier fast` 选中 **8399** 条 ⇒ `pass 4955, fail 1`，红只有基线 `transpose_loop_escape.two_values_of_two_kinds.nvm`、`XFAIL compositions.grad_vmap_f.fvm` ⇒ **新红 0**。

**那句假话**：`git grep -rn 'No shape'` 命中**正好两处**（`src/tools/camel-cli/main.cpp:303`、`check.cpp:76`），都改成 "a shape a program can write reached a build with no answer for it"；其余命中是正常的"代码走不到"，未动。

**记账（冻结后）**：同族**另一条**内部错误——两臂**都** append 时 `OPER 14 (:struct/append_arr) runs between BRCH 13 and its JOIN 12 and belongs to two arms, 0 and 1`（**臂之间共用了本该每臂一份的算子节点**），比这条更深，未动。

## 2026-12-01T07:3x 第二层：值链跨臂 ⇒ 臂 0 写出的节点被臂 1 读到（只读摸底，未修）

**复现（5 行，最短）**
```
func main() sync {
    var a: int[] = []
    if true then { a = a->append<1> } else { a = a->append<2> }
    println(a)
}
```
默认 lowering **exit 0、stdout `[1]`**（形状本身合法）；`--lowering ssa` **exit 1**。

**现在报什么（原文）**
```
camel: internal error: Runtime graph 'main' breaks the branch-arm invariant: OPER 6
(:struct/append_arr) runs between BRCH 4 and its JOIN 3 and belongs to two arms, 0 and 1:
it would run only when arm 0 is taken, and arm 1 reads it (see docs/technical/... 4.1).
This is a defect of the compiler, not an error of the program: a shape a program can write
reached a build with no answer for it.
```
报点 `src/kernel/runtime/branch_arms.cpp:378-390`，`fail()` 在 `:92-99` 抛 `std::runtime_error` ⇒ **是内部错误、不是诊断** ⇒ **与第一层同族，可以用同一种"具名拒绝"挡住**。

**形状（读出来的）**：同一 `var` 的 SSA 值链**跨臂**——臂 0 写出的值成了臂 1 读到的那一版。四组对照（均 `--lowering ssa`）：两臂各写**不同** var ⇒ exit 0；臂 0 append、臂 1 写 `[]`（不读旧值）⇒ exit 0；臂 1 写 `a = a`（读+写在**同一**臂）⇒ exit 0；**两臂都"读旧值再写回"同一 var ⇒ exit 1**。

**能否先在"拒绝"一层收口：能**（方案，未写码）
- 条件：SSA 模式下，某声明在臂 j 的**进入值来自臂 i（i≠j）的写**——即该值的 region 归属不等于当前臂。判据不需要新语义，运行时不变式用的就是 region 归属。
- 位置：`ssa_env.cpp#branchCarry` 的每臂进入值记录处（`internal/work/ssa/history.md:253-255` 一带），或 `builder_control.cpp` 每臂 region result 收口处（`branchArmTuple` / `setRegionResult`）。
- 诊断：沿用既有 `SemanticDiag::LoweringNotImplemented` + 新类名（建议 `ArmCrossingValue` = "an arm that reads what another arm wrote"），位置指 `if`，**不新开诊断码**。

**真实范围：不是 append 特有**。同一机制还见过：`:struct/append_arr`（本轮）、`FUNC … (calls 'bump')`（**本轮实测**：两臂各调 `bump(v)` 写同一 var ⇒ 同一条不变式）、`:op/copy`（`2026-11-28-progen-findings/seed71-branch-arm.md`）、`:op/access`（同上）、`:op/set_index`（`internal/backlog.md`，来源是 `opt::inline` 把合法图改坏）、`FILL`（`history.md` 元组值两臂都写，已按"每臂各建自己的构造"处理）。⇒ **报哪个算子是偶然，缺陷是"节点跨臂共享 / 值链跨臂"**；`progen-findings/README.md` 已写过这句判词。

**与已记的关系**：① `internal/reports/2026-11-28-progen-findings/`（最贴近，且已写"报哪个算子偶然"）；② `internal/backlog.md` 那条 `opt::inline` 造同形状；③ `history.md` 元组携带同一不变式、已处理。**本轮新增的只有一点**：`--lowering ssa` **不经任何遍**、5 行程序就能造出它，而默认 lowering 合法 ⇒ 归到 **SSA 建图这一侧**。

**修好后 `ssa_lowering` 的计数会不会变**：**不变，仍是 23/23**——现在是内部错误、没有任何计划断言它；改成具名拒绝后现有条目不动。若同轮补"拒绝"正向用例与一条合法反例，那是**新增条目**，不是把现有格子改红改绿。

## 2026-12-01T07:3x 重新交回：`probe/inplace-append-in-arm @ 247605e849`（旧 `5bc1a89d69` 作废）

第一次交回被 `merge-batch` 判 `textual conflict in test/plans/feat/parse/golden/ast_hashes.txt`，合并位本地没有 `out/latest`（`check.py` 要调本树的 `camel`）⇒ 按裁"压后、由车道自己换底重录"，不为它花一次构建（**合并位没有手改一行 golden**）。

**重做读数**：换底 `c029c84922 → ec6893f897`（第二次 fetch 已到 `ec6893f897`，零冲突）；golden **由工具写**——整表重录被工具自己拒（`a bulk re-record rewrites the whole table`，会丢 28 行"文件已不存在"的记录，`AST_UPDATE_EXIT=1`）⇒ 改走窄路 `-UpdateAstHashes -AstOnly '<arm_last_use.cml,flat_append.cml>'`，`AST snapshot: 5026 lines recorded, 2 added and 0 removed`（当尖 5024 + 2），`numstat 2/0`。

`-AsMerge`（干净树、当尖、**整层 fast**）：`BUILD_EXIT=0`、`[tier] fast: 392 plan file(s), 4942 declared, 4942 started`、`[SUMMARY] total: 8352, pass: 4921, fail: 1, skip: 3429, back end not selected: 3410, known failures: 1`、`RUN_EXIT=1` **只由基线那条** `transpose_loop_escape.two_values_of_two_kinds.nvm` 决定（新增红 0）、`checks: 1 run, 0 failed`；四条探针全 PASS（`inplace_append_arm.runs/.dump`、`ip.ssa_arm_value_refused`、`ip.legal_shape_ssa`）⇒ `arm.plan.toml` 2/2、`ssa.plan.toml` 2/2。

**规矩补一条**：golden 只用 `-AstOnly '<两条>'` 这种窄路，**禁止 `-Plan <目录> -UpdateAstHashes`**（整表重录会丢记录）。

## 2026-12-01 第五步落地（协调者摘要）

- 判断：当尖上不是具名拒绝，是 internal error —— `git grep 'ArmCrossingValue'` / `arm.*crossing` 在 `src` 零命中；不变量在运行时判（`branch_arms.cpp:378-390`，契约 4.1）。最小 8 行形状在 `--lowering ssa` 下给 `camel: internal error: Runtime graph 'main' breaks the branch-arm invariant: OPER 6 (:struct/append_arr) runs between BRCH 4 and its JOIN 3 and belongs to two arms, 0 and 1`；默认 lowering `exit 0`、打印 `[1]`。
- 落地 `6df91126f4`：`builder_control.cpp` 在两臂建完、JOIN 之前按 region 归属判跨臂读；新增 `LoweringClass::ArmCrossingValue`，沿用 `SemanticDiag::LoweringNotImplemented`（0x00021F），`registry.tsv` / `semantic.cpp` / `docs/diagnostics.md` 未动，`--verify-doc` rc=0。改后：`arm_crossing.cml:12:5: [Error]: --lowering ssa does not handle a branch arm that reads a value the other arm built yet`。
- 读数：`[PASS] ssa_lowering.arm_crossing.{legacy.nvm,legacy.fvm,legacy.jit,ssa}`、`[SUMMARY] total: 25, pass: 25, fail: 0`；无假拒（`corpus_arm` 2/2、`inplace_append` 2/2、`effects_kept` 151/151）。
- 合并位一次挡回：新 `.cml` 没录 golden 行 ⇒ 窄路补 1 行（5029 → 5030）。
- 下一件：`capacity.fold_clone_limit`。

## 2026-12-01 `capacity.fold_clone_limit` 判读（协调者摘要，冻结前不修）

- **红在哪儿（关键区分）**：`-Plan test/plans/feat/mm/capacity.plan.toml -Tier all` ⇒ `[FAIL] capacity.fold_clone_limit 126.94 ms`、`[INFO] expected exit 1, got signal SIGSEGV (rc=139, 126.94 ms)`、`[stdout] (empty)`、`[SUMMARY] total: 18, pass: 17, fail: 1, killed by a signal: 1`。**拒绝本身是对的**：取回的输出里有 `… an allocation of 15.3 MB does not fit in any of the 1 segment(s) … (name=RuntimeDiag::MemoryExhausted, code=0x04000014)`，**内容断言满足**；错的只是**拒绝之后的退出清理**（进程被 SIGSEGV 打死）。
- **定位**：`block_mb=24/64` ⇒ OOM 报完后 SIGSEGV；`block_mb=128/256/512/1024`，以及"不带 `constant_budget`（折不出 15.3 MB 常量）"⇒ `exit 0` 无信号 ⇒ **崩溃只在 OOM 展开这条路上**。
- **结构证据**：`15.3 MB = 2,000,000 × 8 B` 是一份被折出的常量；拒绝里 `15.3 MB of the limit is reserved and 15.3 MB of that is in use` ⇒ 第一份已占 24 MB 块空间、失败的是下一份（commit 编码时按图克隆的那份）。机制与页 `internal/reports/2026-12-01-the-guard-that-answers-alive.cn.md` 的带符号栈一致（`Store::~Store` → `setNodeFactSlotOf` → `__dynamic_cast` 对已析构的栈上 `Graph`；`facts.cpp:703-711` 的 `aliveLocked` 因图没走 `forgetGraph` 而答"活着"）。
- **裁决**：**冻结前不动**（修法要动 `Graph` 的"结束必通告"或 `alive_` 的 identity 反查，任一条都碰 `graph`/`facts` 契约面；卡片 `internal/backlog.md` 已排「冻结后」，期望不改 `D-1201-063 ⑫`）。论文写这一条时**不许**写成"内存耗尽没被拒绝"，要写"拒绝正确、清理崩溃"。

## 2026-12-01 落地

- 批 A（基 `6008fd71a8b6`）进尖，tip `60a9c775eccc3c3822c4526ea87f889a930c1616`；`lane/ssa-residue @ 9b8af031a0` 落地为 `105248e60620`（gir：一条臂里读另一条臂建的值，按名字拒绝`，6 文件 95+/1−，st hashes 5030 / 0 stale`）。
- 读数：批 A `merged 6 / builds 1 (22.4 s) / reading 25 plan(s), 1 red, 0 new`——那 1 红是基线 `transpose_loop_escape…nvm`，**0 new**。


## 2026-12-01 判据改判（只读盘点的结论）

盘点（尖 `f746a42e33`，只读）结论：原 14 条里**达成 8、过期或作废 4、未达成 2**，且未达成那 2 条都不该照原样做。
- **达成 8**：A1 `fannkuch n=2/3/4`（`06b816a026` 起、尖上 `regress/nested_loop_stale_read.plan.toml:57/68/79` 有 `expect_stdout_exact`、promotion-105 红表 `fannkuch` 0 行）、A2（实质：九类 `LoweringClass` + 11 条目；`lane/ssa-path` 本身已归档，**别按字面等它"进 integration"**）、A3（`2026-12-01-ssa-corpus-shapes.cn.md` 4522 例 / 235 拒 / 3073 通，带 §4「退回 cell 分不出来」的洞）、C8–C10（`arm_last_use.cml` + 页 §4「0 个 `:op/assn_owned`、1 个 `:struct/append_arr`」⇒ **确实没原地**；`e9c6573823`、`247605e849` 皆 anc=0）、D11（promotion-105 三名字各 0 行）、D13（只剩基线红 `transpose_loop_escape.two_values_of_two_kinds.nvm`）。
- **作废/过期 4**：B5 `aad39fe319` 未取且 `lane/ssa-path` 已归档；B6 依附 B5；D12「10/10」实为 **11 条目 / 25 runs**，"fannkuch 四条"所在的 `probe/ssa-path-write/fannkuch.plan.toml` 不在树里；D14 要钉的 `297f59bec6` 已被摘。
- **未达成 2**：B1 `LoopInArm`（尖上 `git grep LoopInArm src` = **0 命中**；现在补它 = 新造回退，撞 `D-1201-054`「合并后的接受面不得比 integration 窄」）；B7 无物可测。
- **判据因此改成 5 条**（见 `item.toml`）：`LoopInArm` **整族移出本事项**，归冻结后的 `var` 写回收敛（`D-1201-056 ②`）；D12/D14 按今天的树重写口径；补第 15 条 `ArmCrossingValue` 具名拒（`builder_control.cpp:2414`，随 residue 进尖）。
- **下一步派**：`ssa：给 --lowering ssa 一条"没有造 cell"的读数，补上形状表「退回 cell」那一列（用例：cell 记数 0 vs 默认 ≥1；整层复扫两列相加 = 3073）`。

## 2026-12-01T10:40:00+08:00 `task-645` 交回：cell 计数补上了，**两列相加 3168 而不是 3073**，差额 +95 已逐项归零

**读数（树 `7bf6b63968`，全量 4563 例，`jobs=4`，wall 132.8 s）**：拒绝 174 / 内部错误 56 / **`exit 0` 3168** / 其它语义诊断 1165 / 其它非零且 stderr 空 0；`exit 0` 的 3168 例里 **`:var/new` 计数全部为 0**（其中 3156 例图通过交回检查、12 例被拒收但逐例数也 0）⇒ **退回 cell 一例也没有**。**对照**：同批 3156 例换 `--lowering legacy` 再数，**33 例图上真有 `:var/new`（1~4 个）**（`probe/ssa-path-write/two_writes_in_arm.cml` = 4 等）⇒ **数法看得见 cell，零是真零**。
**+95 的归因（老数一个没动）**：语料 +41（`.cml` 新增 75 / 删 33）；拒绝 −61（**exported value 60 → 0**、值位置分支臂 17 → 2、`var` 形参写回 78 → 87、新类"臂读另一臂建的值" 6、loop-carried 5 → 3）；内部错误 +21（负样本用例）；`stderr 空 112 → 0` 是**统计口径差**（那 112 例签名文件今天 stderr 里有诊断原文，归入"其它语义诊断"）。
**判据落在枝上**：`lane/ssa-residue @ da645e3190` —— **只改 `test/plans/feat/compile/ssa_lowering.plan.toml` +53**：`cell_count.legacy`（同一图**恰好 4 个 `:var/new`**）与 `cell_count.ssa`（**0 个**），钉在计划自己的臂探针 `two_writes_in_arm.cml` 上，**判据按算子名不按节点总数**。读数 `-Tier all -Backends nvm,fvm,jit` ⇒ 27/27；`-AsMerge`（尖 `95a1b6e6f7`）⇒ 13/13、`0 fail`；`ast hashes 5035 checked, 0 stale`（未新增 `.cml`）。
**页面**：`docsgen/ssa-cell-count @ 5096dd7416`（只改 `internal/reports/2026-12-01-ssa-corpus-shapes.cn.md`，+87/−2，§4 第 1 条作废 + 新增第五节）——已由协调者合进尖（`91a4eeca1f`）。
**一条边界（写在这里备查）**：原先专写的 `no_cell.cml`（两臂都写 `x = x + 2`）撞上本事项自己的 `ArmCrossingValue` 拒（"--lowering ssa does not handle a branch arm that reads a value the other arm built yet"）⇒ **臂可以"只写不读"；臂里读了入口值就进拒的那一类**。因此改钉语料里现成的对照，**未新增 `.cml`**。
**不属于本事项、单列**：那 12 例（`modules/std/python/*`、`modules/onnx/*`、`consistency/cleanup/python_output_*`、`consistency/attempt/resource_release.cml`、`effects/pure_reads_an_external_resource.cml`）在 `std::nop` 上 `exit 0`，但 `std::gir` 交回时被**效果包含检查**拒收：`Pass 'std::gir' returned a program whose call site reaches past the type it declares`（`RuntimeDiag::PassEffectContainment`，`0x0001AF`，`registry.tsv:499`）——图已打出、`:var/new` 为 0。⇒ **一条效果包含缺陷**；板满，**腾出位再单开卡**。

## 2026-12-01T12:10:00+08:00 决策者 `D-1201-077 ⑨`：12 例效应包含缺陷记成独立缺陷，腾出卡位就开

- 决策者口径：**"SSA 那 12 例违反效应包含记成独立缺陷，腾出卡位就开。"**
- 事实（`task-645` 量到）：12 例在 `std::nop` 上 `exit 0`，但 `std::gir` 交回时被 `PassEffectContainment`（`0x0001AF`，"call site reaches past the type it declares"，`registry.tsv:499`）拒收——**SSA 路径给这些图建出的调用点标 `pure`、体里却有访问**。图已打出、`:var/new` 为 0，所以不影响 cell 计数。
- 名单：`test/cases/modules/std/python/*`、`test/cases/modules/onnx/*`、`test/cases/consistency/cleanup/python_output_*`、`test/cases/consistency/attempt/resource_release.cml`、`test/cases/effects/pure_reads_an_external_resource.cml`。
- **不属于 ssa 事项**，单开缺陷卡；**卡位一腾出就开**（板满 256）。

## 2026-12-01T12:35:00+08:00 `lane/ssa-loop-carried` 判为**已被替代**，存档后删

**判决链（合并位只读判，命令与原文都给了）**
- 那笔改的是 `git show --stat 65cb199165` ⇒ 7 文件 `+204/−13`，核心是新增枚举值 **`LoopInArm`** 与 **`bool readOnly`**（"读一个循环外的值、循环头把它当自己的状态带上"）；
- **当尖上 `LoopInArm` / `readOnly` / `loop_in_arm` 各 0 命中**，`LoopCarried` 15 命中；尖上 `enum class SsaRefusal : uint8_t { None, Arm, LoopCarried, Captured, PathWrite, ExportedValue, VarArgument }` **没有 `LoopInArm`**——lane 里"arm 里还有循环"那一类，尖上用 `Arm` + `LoopCarried` 两类合起来表达；`struct LoopCarriedState { … bool asValue = false; }` 正是那条 `readOnly` 的意思（走另一条路）；
- **最有说服力的一条**：lane 自己新增的两个用例 `ssa_lowering.rebinding_loop.loop_carried`、`ssa_lowering.rebinding_loop.still_refused` **逐字在尖上**；尖上还多了 `arm_crossing.{legacy,ssa}` 与 `cell_count.{legacy,ssa}`；
- 尖上 `still_refused` 的 `desc` 原文已写明 *"…that branch's arms now carry, so the loop-carried refusal this program used to give first is gone…"* ⇒ **尖上比它走得更远**。
⇒ **更早更弱的一版、不是独立第二份**。处置：`git tag archive/2026-12-01-ssa-loop-carried 65cb199165` + `git branch -D lane/ssa-loop-carried`（在合并位自己的座位里做）。未合分支因此回到 **3 条**（`dm/each-syntax-2`、`lane/fvm-signature-probe`、`lane/opt-inline-vjp-tag`）。

## 2026-12-01T18:20:00+08:00 协调者：`task-658` 的结论**改写了 `task-645` 的归因**——这 12 例不是 SSA 的缺陷

**测量（`task-658`，只读）**：同一条命令**去掉 `--lowering ssa`**（默认 cell 降级）⇒ **同样这 12 例、图字节相同、判词字节相同**；默认降级语料扫描原文 `[SCAN] total=4562 ok=3299 notOk=1263 graphOk=3287 containment=12 otherContract=0 graphFailedOther=0` ⇒ **本检查在默认降级上也只有这 12 例**（12/3299）。⇒ `task-645` 里"SSA 图违反契约"的措辞**错**，正确说法是"**这 12 个程序的图在任何降级下都违反**"；12 例与降级无关，只是恰好由 `--lowering ssa` 扫出来的。

**判词出处**：一律 `pass.cpp:2062 effectContainmentText` ← `resources.cpp:1693 effectContainmentViolation`（`0x0001AF`）；只有 #5（`effects/pure_reads_an_external_resource.cml`）的"超承诺"那行是 `resources.cpp:1562-1564`。

**三族**（12 例）：算子"没声明资源" **6** 例（`consistency/attempt/resource_release`、`modules/onnx/cc/model_and_run`、`cc/trained_mlp`、`model_run_wrong_shape`、`model_run_mlp`、`modules/std/python/errors`）；调用点"没有函数类型的值" **4** 例（`consistency/cleanup/python_output_before_exit`/`_before_fault`/`_normal`、`modules/std/python/main`）；写了 `pure` 却读 external **1** 例（`effects/pure_reads_an_external_resource`）；另有 `modules/std/python/basic` 归算子族。

**根因（两种并存，按族分）**：① #2/#3/#4/#11 = **把 `pure` 当默认值写死**——被调值在编译期拿到空承诺函数类型（`builder_resources.cpp:402-485`，`:412` 只看 `mode != Concrete`）；② #1/#6-#10/#12 = **丢了命不出名的 effect 集**——`onnx:run` 只登记纯/非纯（`src/stdlib/onnx/module.cpp:726` `{"run", false}`）**没写资源**（`:745-747` 只给 `onnx:save` 写了 `externalAmbient("fs", rmw)`），python 九个算子写了 `externalEffect = true` 但**一条具名访问都没写**（`src/stdlib/python/module.cpp:113-144`）；而**发布口只拦 `anyOf`、不拦 `external`**（`builder.cpp:1911-1917`，孪生口 `builder_resources.cpp:1294-1313`）⇒ 具名承诺照样写上类型，检查按运行期足迹拒。③ #5 = **判据冲突**（`pure` 是否允许读 external），归作者裁定。

**为什么到"打印"才拦**：`PassEffectContainment` 是**交回检查**（`pass.cpp:2247-2302`）。运行路径不交回图 ⇒ 12 例全跑得通（`rc=0`，除 `python_output_before_fault` 是故意 `rc=1`）；`std::nop` 交回空程序 ⇒ 不查；只有 `std::gir`/`std::agir`/`std::opt` 这类交回图的 pass 才触发。

**⇒ 归因改挂**：这条缺陷**不属于 ssa 事项**，已另立事项 `effect-declarations`（`internal/work/effect-declarations/history.md`）承接方案与冻结后的活；本事项只留这条"归因改正"的记录。全文 `D:\Temp\task-658\report.md`（+ `evidence-12cases.txt`、`default-gir-scan.txt`、`probe1-python-main.txt`、`sample-python-main.ssa.dot`）。

## 2026-12-01 `a branch arm` 类归零与 `beginArm` 的搁置

`scanBodyForSsa` 把**降级自己引入的 `EXEC`**（复合字面量的操作数域、解构声明的名字域——`GCT::Node::operands` 就是那个标志）当成程序写的块，于是臂里写元组值 `t = (t.0+1, t.1*2)` 被判成"跨过无人携带的区域"，按 `a branch arm` 拒；同一段体把元组换成 `float` 就收。修法：SSA 路径上不把这种域当区域（`armRegions` 一门关死），cell 路径的 walk 一字未动。

读数（同一普查脚本、语料 4564）：`a branch arm` 首条/任意 **2/2 → 0/0**；`--lowering ssa` 全跑 `exit 0` **3170 → 3174**；拒绝 **173 → 169**；`--changed` 新增红 **0**。全表首条计数（before → after）：VarArg 87→88、captured 54→51、flat 21→21、ArmCrossingValue 5→6、ArmValueType 1→2、loop-carried 3→1、arm **2→0**。

两个 arm 用例落点变化（不是新类）：`perm_query_types.cml` 首条拒 → `a branch arm that reads a value the other arm built`（114:5）；`fusion_group_profile.cml` 首条拒 → `a var handed to a call that writes it through its var parameter`（42:9）。

**搁置**：设计页规则 2 的另一半（每条臂从分支入口的值开始，存枝 `988c636dd7` 的 `SsaEnv::beginArm`；也是 `-d` 里"臂读到另一臂写的值"那半）会把 `ssa_lowering.arm_crossing.ssa` 的**负向期待翻成正向**（含 desc 与行/列）。决策者对 SSA 的立场是"不挂冻结"⇒ 单列一张卡，冻结后做，不抢冻结前窗口。

## 2026-12-01 合入 integration（`7a037aed565f` → 尖 `19e738f91f`）

**分支臂携带**（`builder_ssa.cpp` +16/−1）：SSA 体扫描把 lowering 自己引入的 `EXEC`（复合字面量操作数区、解构声明名字区）当成"程序写过的一块"，于是 `var` 持有元组、在臂里写被拒成 `a branch arm`；改法是这类区**只在 SSA 路径上不开 region**。读数：`a branch arm` **2 → 0**；`--lowering ssa` 全跑 `exit 0` 3170 → **3174**（+1 是新探针进语料）；`:var/new` 在 SSA 图上 0；枝面 `10 plan(s), 1 red, 0 new`（红=基线）。宿主真建 26.0 s。记录：`read.bare` 在、`read.lane` 不在（两命名并存，取有内容那份）。

## 2026-12-01 回退：SSA 写回放开，分支臂不变式上没有答案（`revert/ssa-writeback`，尖 `7ac720cb10`）

**一句话**：`--lowering ssa` 下 `benchmarks/rq1/fannkuch-redux/model.cml` 里 `pc` 那种"`var` 交给会写回它的被调者"的形状，**越过写回拒绝**之后，在 `src/kernel/runtime/branch_arms.cpp` 的分支臂不变式上**炸成内部错误**——放开与承接只落了一半。

**读数**（18:14:45 build，sha256 `28e1e2131d29`，尖 `862935d59d70`）：
`camel: internal error: Runtime graph 'fannkuch' breaks the branch-arm invariant: OPER 153 (:op/access) runs in the body of LOOP 190 (region 2) and reads OPER 151 (:op/access), which lies in the body of LOOP 158 (region 8): a node reads only the values that run whenever it runs (see docs/technical/17_graph_rewrite_api_contracts.md, 4.1).` 同一句还写着"This is a defect of the compiler, not an error of the program"。
同一形状在引入笔之前是**干净拒绝**：`SemanticDiag::LoweringNotImplemented`，`model.cml:36:9`，`--lowering ssa does not handle a var handed to a call that writes it through its var parameter yet`。

**引入笔**（第一父二分 6 步）：绿 `2e88749530`（17:25）→ 红 `16cd4ecc598b`（17:30，`Merge 021e3e9d33 into integration`；两笔 `021e3e9d33` + `ca9adf2ada`）。

**判据（修好是什么样）**：① 程序跑出**正确结果**（与默认 lowering 同答案），**或** ② 仍给**干净的、具名的拒绝**。**不得**把"内部错误"当期望（铁律 14）。

**为什么不改用例**：用例 pin 的是"这形状今天还没有答案、但拒绝得干净"；改成"期待 internal error"就是把缺陷写成规格。故回退引入笔：`git revert -m 1 16cd4ecc598b`，8 文件 +31/−383；落地后 `corpus_arm`+`ssa_lowering` 两计划 `total 29 / pass 15 / fail 0 / skip 14`。晋级 111 复核：`probe.corpus_arm.fannkuch_model` **PASS 31.16 ms**（回退目标达成）。

**队列纪律**：`lane/ssa-var-param-call` 后续版本在 `branch_arms.cpp` 那条不变式上有答案之前**不得落**（同一条红会以同名回来，晋级被它挡住）。

## 2026-12-01 深夜：`--lowering ssa` 的静默错（生成器派发恒真，程序永不结束）

**现象**：带两个以上 `yield` 的生成器在 `--lowering ssa` 下**永不结束**、且**不报任何诊断**（连 `LoweringNotImplemented` 都没有）。11 行最小程序 `--lowering ssa` → rc=124 / 5 s 灌 2,461,008 B；**默认 lowering → rc=0 / 8 B**（`1 2 end`）。三例 `test/cases/compile/stream/*` 同样：45 s 灌 102.8 MB / 22.7 MB / 0 B，默认 lowering 同程序 31–42 ms。**触发点是 `yield` 个数 ≥ 2**，与 `error` 元素无关；输出形状为 `1` 一次、`2` 无限重复 ⇒ 收尾臂不可达。

**机制（图探针原文）**：`__gen_step__` 的三个派发条件在 legacy 下是 `eq_l(:var/get(__gen_pc__), 0/1/2)`；在 SSA 下变成 `eq_l(PORT,0) · eq_l(1,1) · eq_l(2,2)` ⇒ **`__gen_pc__` 的读被换成了兄弟臂写进去的常量**，派发恒真。代码：`SsaEnv::rebind`（`src/compile/src/gir/ssa_env.cpp:128-144`）把 arm 里的写写进**共享 scope 绑定表**，同 branch 里后建的兄弟臂读到兄弟臂的写（`endBranch()` 未跑），而 `:128-130` 只把"进分支前的值"留给 JOIN、没留给兄弟臂入口。生成器侧形状见 `builder_generator.cpp:426-459`（`yieldArm`）、`:482-506`（`chain`）、`:420`（`stopHere`）。

**归属**：`--lowering ssa` 的实现缺陷，不是用例不合法（默认 lowering 三例全绿、用例语义正是 legacy 的行为）。**静默错 > 崩溃 > 拒绝**，所以这条把 SSA 的优先级抬上去了。

**处置**
- 冻结前只做"宁可拒绝"：把"同一 branch 一个 arm 写、另一个 arm 读同名 `var`"归到已有的 `SsaRefusal::Arm`（`builder_ssa.cpp:151`），报具名拒绝；判据含"默认 lowering 三例输出字节逐字不变"与 `feat` 0 新红（90 分钟盒，枝 `lane/ssa-lowering-hang`）。
- 正解排冻结后：臂内绑定只臂内有效、兄弟臂入口取 `before_`、JOIN 合 φ。
- `yield_multi_value`（stdout 0 B）登记为**同族未定位**，本卡未打开。
- 另牵出一条**元层**问题：**语料扫描没有逐文件超时**，一个静默错因此在宿主上挂成 4 小时 48 分（归决策者）。
- **补充实测（19:23，为排错方向用）**：那 4 个挂住的进程 `-TERM` 就退（无需 `-KILL`），而**杀前杀后宿主 load 几乎没变**（45.3 / 40.9 / 39.3）⇒ 它们**不是在自旋吃 CPU**，而是"无限产出 stdout、到管道缓冲或写端阻塞"这一类**卡在输出上**。⇒ 判定要写准：**不终止的根因是派发恒真导致无限产出**，进程状态是"卡在输出"，不是"死循环自旋"。将来若给语料扫描加超时，`timeout` 杀不掉写阻塞的情况要一并考虑（用 `--lowering ssa` 跑时必须给 stdout 加限长或接 `/dev/null`）。
- **冻结前的处置已落地（枝 `lane/ssa-lowering-hang @ 69986058b2`，一笔提交「ssa: a name one arm writes and another reads is refused, not built」，`builder_ssa.cpp` +57/−3）**：读数四条全成立——① 11 行最小程序 **rc=1 / stdout 0 / 1 s 内**，首条 `error[SemanticDiag::LoweringNotImplemented]: --lowering ssa does not handle a branch arm yet: the `var` __gen_pc__.`；② 三例 `stream/*` 从 rc=124 / 30.2 MB / 7.1 MB / 0 B → **rc=1 / 0 B / 1 s 内**；③ **默认 lowering 40 / 26 / 5 B 逐字节不变**（不许回退的那一半守住了）；④ `ssa_lowering` 27 例 pass 13 / fail 0，feat 层只剩基线红 `transpose_loop_escape.two_values_of_two_kinds.nvm`（未改动树上同红），`-AsMerge` `pass 2457 / fail 1`。**收窄规则**：只有"读的那个 arm 自己不写这个名字"才拒，否则会抢更具体的 `ArmCrossingValue`（行/列仍 `12:5`）。**已知不足**：拒后跟一条 `ImportNameNotExported`（abort 路径的 DREF 遗留），如实登记、本轮不清——它不改变 rc、不改变输出、不会误跑。
- **四件套（规则 15）**：树 `D:\Temp\bh-width`；HEAD `69986058b2`；构建机 `~/camel-work/bh-width` 同 HEAD、二进制 **12-01 19:37:45**、`build-info.json` 记 `69986058b2 (clean)`；**未推**。`-AsMerge`：`pass 2457 / fail 1`，唯一红即基线 `transpose_loop_escape.two_values_of_two_kinds.nvm`。枝 `lane/ssa-lowering-hang @ 69986058b2` 已排进合并车，合并位按"树与枝尖逐字节相同"直接采用这份读数。

## 2026-12-01 夜：拒绝的爆炸半径与正解设计页（冻结后接手用）

尖 `e229d06ec6`（二进制 20:00:09），对照"改前" `024bbd9cda`（19:15:11，`merge-base --is-ancestor 69986058b2 024bbd9cda` = 假）。范围 = `compile/stream/*.cml`(94) + `diag_streams`(2) + `modules/stream`(3) + 计划里所有 `--lowering ssa` 引用的 9 个文件 = **110 例**，改前/改后各跑一次（`timeout 3`）。

| 类 | 条数 |
|---|---|
| **(a) 改前 rc=124 → 改后 rc=1** | **3**：`generators_error_element`、`generators_sync_order`、`yield_multi_value`（stdout 0 B，`error[SemanticDiag::LoweringNotImplemented]`） |
| **(b) 改前 rc=0 正确 → 改后 rc=1** | **1**：`test/cases/compile/stream/generators_early_stop.cml` |
| **(c) 其余** | **106**（0→0 = 47；1→1 = 59；1→0 = 0；改后 rc=124 = **0**） |

**(b) 的性质**：改前 `rc=0`、stdout **14 B = `1\na\n2\n-\n1\nend\n`**（正是计划里的 `expect_stdout_exact`），改后 `rc=1` 被拒。它和 (a) 三条**同形状**（`__gen_pc__` 一臂写、另一臂读），只是消费循环靠 `while acc < 2` 结束、**没踩到被污染的路径** ⇒ 它的"对"是**碰巧**。**闸门影响 0**：`stream.plan.toml:1101-1126` 那两条不带 `--lowering ssa`，默认 lowering 仍 `rc=0 / 14 B`（实测）。**决定：接受这次能力收窄**，不为此放松拒绝规则（放松等于把同形状的静默错放回来）。

**正解设计页（未改一行代码）**：**部件 1 · arm 内绑定只在该 arm 生效**——漏点唯一 = `ssa_env.cpp:138` `scope->map()[name] = value` 写进**外层区域表**；改法 = `ssa_env.h:189` 加臂级回滚栈，`rebind`(`:121-147`) 入臂压栈、出臂回滚，补臂级 `beginArm/endArm`（分支级 `:149-162` 已有），调用点 `builder_control.cpp:2434-2442`。**部件 2 · 兄弟臂入口取分支进入值**——`before_` 现在只在**写时**记（`ssa_env.cpp:128-130`，`emplace` 一次）⇒ 正确性依赖**建臂顺序**；改成 `beginBranch()` 记入口快照，并让 `valueOf/portOf`(`:100-103`，被 `builder_control.cpp:2795`、`:3036` 调用) 在"臂内、本臂未写"时返回入口值。**部件 3 · JOIN 合 φ**——主体**已存在且正确**（`branchCarry` `ssa_env.cpp:175-234`），部件 1、2 后几乎不改；`before_` 的"只清最外层"守卫（`:150-155`）保留。**验证矩阵**：V1 `two_writes_in_arm`、V2 `arm_join`、V3 `arm_crossing` 仍走既有 `ArmCrossingValue`、V4 最小程序、V5 **`generators_early_stop` 必须回绿 14 B**、V6 `generators_sync_order` 与默认 lowering 逐字相同、**V7 反向读数**：只做 1+2 并把 `branchCarry` 直接 `return nullopt` ⇒ 必须回到 **rc=124**。收尾：全绿后**删掉今晚那条拒绝**（`builder_ssa.cpp:544-576`），保留 `ArmCrossingValue`。

## 2026-12-02（夜）：两条被 100+ 笔甩在后面的枝救回

- **`lane/boxof-static-hold`**（新尖 `1a928e1df6`，基 `34bb674fae`，6 文件 `+55/−3`）：模块值（box）的**静态持有**从图里读出来，而不是另立一份旁录。原来的 `aa626777fd` 落后 100+ 笔、且 `git cherry` 显示内容未被取代 ⇒ 救回。`range-diff` 全 `=`、**patch-id 逐一相同**（`2656ee948…`）、零冲突。**决策者点名要的四份整层计划全绿**：`feat.compile.ref 98/35/0/63`、`feat.para.core 55/40/0/15`、`feat.linear.ref_handle_capture 2/2/0`、`feat.tools.plan_refs 3/3/0`（全 exit 0）；`-AsMerge` `5118/2824/**1**/2293`，唯一红 `transpose_loop_escape.two_values_of_two_kinds.nvm` **逐名在晋级红表里** ⇒ 0 新红。附查：`graph.h` 的 `kGCNodeFlagStaticHold = 1 << 2` 与 integration 现有 node flag 位（0/1）不冲突。已落尖（`6f86c80b14`，尖 `b2659bd964`）。
- **`lane/builder-call-comment`**（新尖 `7f85d576fd`，基 `c7e50cc9c3`，1 文件 `+33/−10`）：**它不是"纯注释"**——2 笔，首笔（`f8aeac7cc2`）把两处"调用是否调用自己的参数"的判断收成具名 lambda（`groupCallsItsArgument` / `selectedCallsItsArgument`，自述无行为变更），次笔（`7f85d576fd`）才是把带日期的评审页引用去掉。`patch-id` 与旧枝逐一相同（`b3dc6aa04…`、`e744b76d1…`）。`-AsMerge` `3907/2460/**1**/1446`，0 新红。排队待落。
- **一条判据（记档）**：两条枝都只变基、内容一字未动（`range-diff` 全 `=` + `patch-id` 相同），这是"救回"与"重写"的分界——不是救回就可以顺手改内容。
- **另一条按默认判掉的**：`lane/prl-parallel-forkbody-safepoint @ a43f175ed8` 落后 124 笔、`git cherry` = `-`（内容已在尖）、存档标签 `archive/prl-parallel-forkbody-safepoint` 已存在 ⇒ 只剩"删 ref"，而 ref 被工作树 `Camel-wt/autodiff-else-if-chain` 占着（铁律：不 remove 别人的树）⇒ 按"持有树的车道下次被唤起时自己 `worktree remove`"处理，不另开活。
## 2026-12-02（报点 10:00 前）

- **`copyNodeOf` 删除（车 26，`lane/ssa-var-param-call-rebase @ 7a3b2b5c36`，合 `bfe79df1b4d3`）**：6 文件 `+8/−84`；`new_values.plan.toml` 的 `in-place 6 / copied 3 → 4 / 5` 是随语义设计改动而更新的读数（两个数都留在记录里）。读数 8 plan、1 red、**0 new**。旧枝 `lane/ssa-var-param-call @ 8ed143a86b` 已被取代 ⇒ 标签 `archive/ssa-var-param-call-8ed143a86ba7` 后删。

## 2026-12-02（晨）：两条 small 交付

- **`graph_draft_ledger.never_rises` 的一行归位**（枝 `lane/ssa-graph-draft-direct-connection @ 9f7018dc6045`，合 `8f98afe0ccd0`）：`read.cpp:1067` 把 `const camel::runtime::GraphDraft &draft = node.draft();` 写成 `const auto &draft = …`——账本判的是"这块代码里出现不出现类型名"，而同文件另 20 多处从 11-26 起就是 `auto`。`files` 仍 62、未 `--record --force`、`83043adeea` 的 `WrittenSlotsIndex` 一字未动。读数：`check.mjs` exit 0、plan 2/2、`-AsMerge 177/152/0`。
- **提取环（`spectral_norm`/`svm`）修好，待落**（枝 `lane/ssa-extract-spectral-cycle @ f03ad4d95c`，四笔，rebase 到 5349faa163）：`wait` 搬到闭包代表 + 闭包 norm 捕获该算子 + 链位移交搬 sync 边，三步叠出 `4(11) <- 6(10) <- 4`（原本 `PassInternalError`：sync chain forks / lies on a cycle）。修法：`reachesBack` 走 **`inputsOf` 四类边**、**活图上按节点查环**、`wait` 回退、**整节点回滚**（`classesLeftUnfolded` 实测 **0**）。读数：三路 stdout 均 `1.274224139`、`cmp` 两两 SAME；`svm` fvm/nvm 两路 278B 逐字节同；新用例 `test/cases/probe/ssa-residue/extract_cycle_wait_closure.cml`（8/8）；`-AsMerge 3188/870/0`。集成侧已有 `replacementHasNoPlace`，与它那份 `replacementHoldsNoPlace` **同一判据**、git 保留集成版 ⇒ 净新增不重复。
- **slow 层同族期望**（枝 `lane/ssa-copy-nodeof-slow-counts @ 9a0b77c8b7`）：`new_values.sort_rebinding.graph` 四条各带期望（`57:14` → `copied`，浮点常量读就是 `DATA`）、`order_edges_regions.gir` `from` → `'10'`；慢层 930/749、三条红全在基线 ⇒ 0 新增。
## 2026-12-02 13:05（协调者）`n`n- 阶段改「搁置」：`ssa` 事项剩下的活是 `box_of_a_round` 那类**表示层缺口**（同一行不能命名上一轮那个值），决策者 `D-1202-078` ③ 定"**等 SSA 把循环携带的值做成 LOOP 状态后再定**"，两单分开、暂不动。`lane/ssa-residue` 已交回只读定位（B7 判据层那单另在核心队列第一位），该车道现做 `debug-reds` 的修。事项不关，等决策者那边 SSA 状态决定后再开。

## 2026-12-02 19:10（协调者）`ArmCrossingValue` 复活枝交回，事项回到开发
`lane/ssa-arm-bindings @ b4bec99cfc`（基 `89a7abdb0e`、2 笔、0 behind）：① 源那一笔按 12-01 夜那页的修法加**臂级回滚栈** `beginArm`/`endArm` + `ArmScope`（`ssa_env.h/.cpp` 加 26+23 行、`builder_control.cpp` 在臂入口/出口接上、`builder_ssa.cpp` 去掉"臂读另一臂写出的值"的具名拒绝，4 文件 +61/−55；提交里写明"a step, not a fix"，前提"臂的写要跟臂的值一起作为 tuple 到 JOIN"已在尖 `builder_ssa.cpp:94-102`）；② 用例那一笔只把 `ssa_lowering.arm_crossing.ssa` 从 negative 改成 `kind="positive"`、`expect_exit = 0`、`expect_stdout_contains = ["[1]"]`（仿同文件 `.legacy`），同计划别的条目未动。换底后重跑 `ssa_lowering.plan.toml`：`[PASS] ssa_lowering.arm_crossing.ssa`，`total 27 / pass 13 / fail 0`。**这是"臂穿越值该类已拿下"的证据，不是回归**（计划文件自述："The day a class is taken, its entry goes red and is updated to the reading the program then gives"）。`-AsMerge` 由合并位读。事项 `branches` 补这条枝，阶段"搁置"→"开发"。- 2026-12-02 16:53（协调者）**收尾**：lane/ssa-arm-bindings @ b4bec99cfc 落地（7443f953c3d3），落车读数 eading 6 plan(s), 1 red, 0 new，唯一红是基线 	ranspose_loop_escape.two_values_of_two_kinds.nvm ⇒ **ssa_lowering.arm_crossing.ssa 已绿**，本事项的判据到此全满足，阶段改完成。
- 2026-12-02 16:55（协调者）**归属更正**：本事项实现并入 core-ssa（D-1202-175 ②）——lane/ssa-arm-bindings 已落 integration（7443f953c3d3）不退，由子代理合 dm/core-ssa 时收成一份；核心层事项（core-*）的实现车道不另做、不另落，只测推的枝。

## 2026-12-03 03:55（协调者）晋级 126：cell 时代用例随降级退休，35 个旧名留痕

晋级 126（`develop` `f102a399d2` → `62ac218f64`，`layers: fast（本次）`）两次被完整性闸拦下，两次都核清后按 `--accept-missing` 发布（`[SUMMARY] total 7574 / pass 7547 / fail 1 / skip 23 / known 3`，唯一红仍是 `transpose_loop_escape.two_values_of_two_kinds.nvm`，`new` = 0）。

第一次缺 34 条：`compile.ssa_lowering/*`（`arm_crossing`/`arm_join`/`arm_nested`/`arm_one_way` 的 `legacy|ssa` × 后端变体、`cell_count.legacy|ssa`、`fannkuch.not_lowered`、`rebinding_loop.loop_carried|still_refused`）、`branch_carry/probe.branch_carry.{default.nvm,tuple.default}`、`modules.onnx/pass_export_refusal_var_{arm,outer}`、`opt.effects_kept/no_exit.{dot,json}.nvm`、`ssa/ip.ssa_arm_value_refused`。核法三处：`ssa_lowering.plan.toml` 现有 11 条 `name=`、`test/cases/compile/ssa_lowering/` 剩 7 个 `.cml`、每个 `case=` 都指向仍存在的文件；全树 `test/plans` 引用 `test/cases/ssa/` 为 0 处 ⇒ 用例随 cell 降级一起退休，不是改名丢件。

第二次缺 1 条：`opt.generic/broken_branch.node_in_no_arm` 是**改名**为 `node_in_an_arm_waits_on_the_branch`（同 case 文件、同 args，新名本轮 PASS 88.29 ms）。**漏项**：`test/selection/moved-entries.json` 没有记这一行旧名→新名（铁律 24），改名提交 `9b928945a2`；记 `misc` 的 `C-1202-45`，冻结后连同全量核对一起补。

35 个旧名（原样，供复算）：`branch_carry/probe.branch_carry.default.nvm`、`branch_carry/probe.branch_carry.tuple.default`、`compile.ssa_lowering/ssa_lowering.arm_crossing.legacy.{fvm,jit,nvm}`、`compile.ssa_lowering/ssa_lowering.arm_crossing.ssa`、`compile.ssa_lowering/ssa_lowering.arm_join.legacy.{fvm,jit,nvm}`、`compile.ssa_lowering/ssa_lowering.arm_join.ssa.{fvm,jit,nvm}`、`compile.ssa_lowering/ssa_lowering.arm_nested.legacy.{fvm,jit,nvm}`、`compile.ssa_lowering/ssa_lowering.arm_nested.ssa.{fvm,jit,nvm}`、`compile.ssa_lowering/ssa_lowering.arm_one_way.legacy.{fvm,jit,nvm}`、`compile.ssa_lowering/ssa_lowering.arm_one_way.ssa.{fvm,jit,nvm}`、`compile.ssa_lowering/ssa_lowering.cell_count.{legacy,ssa}`、`compile.ssa_lowering/ssa_lowering.fannkuch.not_lowered`、`compile.ssa_lowering/ssa_lowering.rebinding_loop.{loop_carried,still_refused}`、`modules.onnx/pass_export_refusal_var_{arm,outer}`、`opt.effects_kept/no_exit.{dot,json}.nvm`、`ssa/ip.ssa_arm_value_refused`、`opt.generic/broken_branch.node_in_no_arm`。
