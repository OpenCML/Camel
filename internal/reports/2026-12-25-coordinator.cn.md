# 2026-12-25 协调者报点（13:55 落笔；覆盖 12:50–13:55）

> 12:50 之前的今日读数见各线 `history.md` 与 `2026-12-24-coordinator.cn.md`；本页从 356 发布起记。读数口径：尖 `c506b0560c`（13:52 推 docs 后）。

## 一、落点、文档批与 63

- **356 发布**（pin `acadb6a35e52`，job `20261225-043334-acadb6a3`，12:33:34→12:52:50，`--publish --jobs 16`）：`total 9848, pass 9691, fail 100, skip 53`，对 354 全表 **NEW=0**；红表 `internal/reports/2026-12-25-promotion-356-reds.tsv`（2 行头 + 100 行）。**无 357**：D-1225-140 裁等 C-745 那批先落；`develop` 仍 `acadb6a35e`。
- **62 落** `b0142c02af956a34d896b24017e9b1566828f420`（seat-2；父 `3b6d07ef1d`+`79f958898de6`，规则 15 rc=0；12 文件 +879/−140；`moved-entries 9045→9052: 7 added`）；**C-1216-669 关**（`b0142c02af95`）。62 后 integration 只有文档提交，尖代码 == 62 代码。
- **决策者合 fsh-dev** `ca2e16738f`（父 `6e0af95328`+`412437b0a0`）：`412437b0a0 tests: a change to automatic differentiation reads all five of its plans`（`test/plan-selection.json`、`test/selection/coverage-table.json`）+ oversight 插件四处 + `decision-maker.md`；只动选面与工具，不动源码。
- **文档批**：`24780a75d8`（父 `e9e634a7bc`；C-744/C-745 新卡、C-743 首删/62 回归/C-675 慢红历史；`moved-entries 9052→9052`）；`c506b0560c`（父 `ca2e16738f`；defects/function-value 历史与卡 + **C-1216-737 duplicate-concepts 报告与 reports/README**）。
- **63 起**（merge-seat-1）：13:43 首趟 7 枝（起尖 `ca2e16738f`）→ C-727 读数未齐，推前 kill（但本地 kill 没停 host run `45544-20261225134528`，仍持 `merge-seat-1` checkout）→ 6 枝 13:50 重起 **exit 4** `checkout is held by another run` → 13:55:01 `-Cancel -CancelCheckout 'merge-seat-1'` 取消孤儿 run（exit 10，无落点）→ **attempt 3 13:55:xx 起**（基 then-tip `c506b0560c`；6 枝：C-675 `b84cdeded0`、C-717 `1e47b17f22`、C-572-2 `ceca58ae3e`、C-624 `ce90ea6344`、C-571 `f62e6e6035`、C-667 `b568a8520d`；json `lanes-1224-63b.json`；日志 `merge-1224-63c.log`）。**落点判据**：`git ls-remote` 尖为该 6 枝合批提交、第二父=最后一条；出来按规则 15 验（ancestor/第二父）后关 C-717、C-675 并报车道换底。C-727 不进 63，等 lane-loop-delivery 交回（TSan 60 + `-Changed` 终读数）进 64。

## 二、卡片台账

- **关**：C-1216-669（`b0142c02af95`）；C-1216-729、C-1216-623（`646763d6c9`）；**C-1216-737**（`c506b0560c`，报告落）。
- **开**：C-1216-744（C-675 枝 JIT-only 慢红 `transforms::vjp_loop_state_unread_answers_zero.jit`）；C-1216-745（62 带进 2 条快层新红 `value_with.fold_initial`、`export_collect_reverse_refused_by_name`）；C-1216-746（function-value S6 前段：tiles 分析层/facts/资源按图键）。
- **改面**：C-566 卡面改前半（`ruleOf` 值闭包、`split_recursion.cpp` 旧路；余归 C-1216-746）；C-1216-743 增四类上限与 D-1225-142 的旁记大小实现限制。

## 三、回执与裁定

- **D-1225-140**（taken）：C-745 修在读者事实侧、**不按名字认**、补推导、两期望不改；357 等 C-745 落点。C-744 先分静默错数/明确报错——枝上 stdout 无 pullback、stderr 明确 `IndexOutOfRange`（`the loop delivered no value`），基 `acadb` PASS、枝 FAIL → **明确报错诊断** → C-675 照进 63 带卡 C-744。磁盘首删照准，继续装上限。
- **D-1225-141**（taken）：C-675 带卡进 63；C-745 先做、C-739 收尾后移不回退（读者问题在 loop 所在的图即 draft 上问）；计时口径改：不在工作站装/建，主读数用构建机 `perf stat -e instructions:u` 前后两版交替各 5 次取中位，ms 同时记并标"构建机、仅供参考"；`perf` 不可用才用默认（构建机前后交替 5 次中位）。已转 lane-fact-layer 用于 C-739 热命中读数。
- **D-1225-142**（taken）：给 C-743 加实现限制——算总量不许每次写入 `du` 整目录（`.readings` 几千项/62 GiB）；每份安装或运行写完时量自己记旁文件；淘汰只加这些数；无记录旧项首次补量一次；晋级后四类用量也读记录；交回报一次淘汰检查秒数。已转 lane-exec-unify。
- **D-1225-143**（taken）：**撤回** C-724 的 `prelude.range_stream` 包 `stream(...)` 批准——规格 `docs/design/release/reference/repetition.cn.md` §5：重复交出什么取所在位置的期望类型（返回类型算在内），期望流就交出流；prelude 没错，包一层丢惰性；修在实现把返回类型期望穿过 `if` 送到 loop；若一处修起来大则该例留红、单立卡（卡由我开），不改库绕过。不批 loop_collect 按用途两形；期望只能依 §5 同一句改并写明是哪一句。已转 lane-frontend-typing。
- **其他裁定（无 D 号）**：C-745 由 lane-fact-layer 单独枝先做（`lane/C-1216-745-reader-question-on-draft` 自 `24780a75d8`）；根因=draft 新 loop（`sourceRefOf(loop)==kInvalidNodeRef`）被 C-669 读者检查按 draft 下标在调用者冻结图上走错 → 读者问题在 **draft** 上问（`terminal_readers.h` 泛化图类型 + `calleeGraphOf`；facts scope 仍从 base 图起）；C-721 的 48 条自引 `setEnvTables` 读已发布程序过发布 → 改为发布后的程序只允许一次首次装表（已并 runtime `dd6f332742`）；C-724 `loop_collect` 走 A（shapes 期望改 6 个数组，依 §5，规则 29 写句+放宽点名+补偿覆盖）。

## 四、交回、进度与派工

- **C-675 交回**（lane-p6-audit，`b84cdeded0`，基 `acadb6a35e52`；25 文件 +535/−227）：`-Changed` 对 356 表 run `20261225_124844_63280_5280` 7406/7305/66 红、66/66 逐名在表 NEW=0；四后端补充 run `20261225_131301_18096_n3bt` 573/547/23 红，表外唯一 `transforms::vjp_loop_state_unread_answers_zero.jit`（C-744）；`mm.graph_space` 21 例 18 过 3 skip；profile 10k 1/1 PASS；规则 29 四条 TSV `D:\Temp\c1216_675_rule29.tsv`；ast 0、doc-links 0、traces 0、guards 0。**进 63**。
- **C-717 交回**（lane-reds-448，`1e47b17f22`，基 `f45a014d37`；4 文件 +61/−36）：根因=comprehension round 建两遍、`buildCollectedLoop` 删节点把图 capture port 一起删；修=删循环跳过 `isCapturePortOf`；`-Changed` run `20261225_131111_61552_spwn` 4143/4122/15/6，对 356 表 NEW=0（15 红逐名在表）；ast 0、doc-links 0、traces 1 report-only、guards 0。**进 63**。
- **C-737 报告交回**（lane-prl-each，docsgen `5643971c10`，只两文件）：仍有两份实现的概念前十；三处增行实测 +4,195 / +4,135 / +3,592（占 `src` 净增 24,043 的 49.6%）；`->program()` 仍 59 处/19 文件；`reports-index --check` 过、guards 0、`diff --check` 干净。**已并入文档批 `c506b0560c`，卡关**。
- **C-743 首删**（lane-exec-unify）：删前逐项复核 `/proc/locks`、`lsof`、`ps`，**跳过 0**；删 20 个 >1 天 retained Debug/sanitize 安装 + 对应 `.buildtree` 56,104 MB，加 `.slots/build-2/out/fe-snapshot-baselines` 8 MB 重复，共 21 项 56,112 MB；`latest` 一个未动。删后实测 `df` free **110.59 GiB**（used 94%）、retained 总 **82,426 MB**（latest 31,519 / debug 31,231 / asan 12,550 / tsan 2,830 / promotion 644 MB）。名单 `D:\Temp\C-743-first-delete-list.md`，日志 `D:\Temp\C-743-first-delete-run.log`。**机制（40/20 GiB、1 天、sidecar 记账）在装**。
- **C-745**（lane-fact-layer，D-1225-140/141）：单独枝先做，C-739 收尾后移；两期望不改、不按名字认、补推导；`-Changed` 对 356 表 NEW=0 才交回；**357 等它落地**；绑定行已由 C-736 改 C-745。
- **C-744**（lane-p6-audit）：已自 `b84cdeded0` 开 `lane/C-1216-744-closure-cache-jit` 做探针；高嫌疑点=`FastVMSchedPass::invokeCallOrJit` 用 `graphEntryPc(target, closure)` 后又 `fastVmSelectEntryAtPc(graph, pc)` 按 pc 区间反选 entry，同一图版本 owner+闭包两个 entry 可能选错（基线只有 owner entry 不暴露）；落点后换底重跑。
- **C-724**（lane-frontend-typing）：`literal_context.fromWhile` 已绿；`fromFold` 两处（typechecker 状态类型、builder `literalAtPosition` k==1 用循环位 f32）；`discrete_loop_state` 头类型后能编能跑但求导 `prelude::last<(float,int[]),pure>` 收带梯度元组 stream 仍 exit 1（照前裁不修梯度、留成可核一条）；`hof_compact` 查 `collectionReaders` 的 `core.sequenceUse`；其余 11 条本轮修。
- **C-685**（lane-nvm-residual）：已停 C-745、撤净 `terminal_readers.h` 试验改动、删空枝 `lane/C-1216-745-fold-reader-graph`；尖上 guards/headers/traces/doc-links 0；`compile/rulesets`+`benchmarks.smoke` 点读 73 pass 0 红；7 条正换底重跑；**不进 63、不交回直到 C-745 落点后换底**。五后端点名定 `nvm/fvm/jit/prl/macro`（仓库无 tape 后端；macro=`std::macro` 路）4 个新用例 + 五计划（`modules.autodiff`、`modules.autodiff_value_with`、`modules.onnx`、`compile.transforms`、`linear.loop_collect`）。
- **C-721**（lane-moved-witness）：`-Changed` run `20261225_131453_16676_i261` 对 356 表 NEW=55；48/55 自引 `setEnvTables` 读已发布程序过发布，已并 runtime `dd6f332742`；另 7 条全名已转 seat-2 在 62 基上带编点跑（62 的 install 被 C-736 枝 13:33 build `dd29cec8cc` 顶掉，`-NoBuild` 不可用，改在 `b0142c02af` 树上带编 5 plan × `-Entry` `-Tier fast -Build release`，等 build 槽；读数未回）。
- **派工/绑定**：空闲 lane-prl-each 接 **C-583**（prl P8c；task-27；新枝 `lane/C-1216-583-stream-shared` 自 `c506b0560c`）；`720bbdff` 行由 C-675 改 C-744；lane-fact-layer 行由 C-736 改 C-745；D-1225-141/142/143 均已转对应车道。

## 五、清理

- C-743 首删 21 项 56,112 MB，free 110.59 GiB；删前复核与名单存档（`D:\Temp\C-743-first-delete-list.md`、`-run.log`）。
- 空枝 `lane/C-1216-745-fold-reader-graph` 已删（lane-fact-layer 自报，撤掉 C-669 试验后删）；`docsgen/C-1216-737-duplicate-concepts` 已并入文档批，待工作树清后删。

## 六、下一段候选与 pin 队列

- **63 落点** → 规则 15 验 → 关 **C-717、C-675**（及该批中按卡面该关的）→ 报 lane-reds-448 回 C-566 余 3 点、报 lane-p6-audit 的 C-744 换底 → 关 C-667 后释放 defects 名额 → 推下一份文档批（C-737 关行 + red-tests C-724 截定节已在树里等推）。
- **64 候选**：C-745（lane-fact-layer，**357 等它**）、C-727（lane-loop-delivery，TSan 60 + `-Changed` 终读数）、C-743 机制、C-566 a+d、C-721、C-583（lane-prl-each）、C-724、C-744（lane-p6-audit）。
- **pin 队列**：357 在 C-745 落点后按 356 红表起；356→357 之间无发布；`develop` 仍 `acadb6a35e`（81 分钟前，13:51 读）。
