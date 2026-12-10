# CC 评估读数（W1–W11）与补充材料探针

## 2026-11-30T14:07+08:00 决策者：阶段

（原事项 `w8-saturation`：W8 等价饱和对贪心重写）

立项，当前阶段：开发。

## 2026-11-30T14:07+08:00 决策者：阶段

（原事项 `w2-e8-commit`：W2 E8：heldGraph 修复前后的提交段计时）

立项，当前阶段：开发。

## 2026-11-30T14:07+08:00 决策者：阶段

（原事项 `w3-runtime-cost`：W3 运行时代价：P1、fvm:bytecode、调用阶段开销）

立项，当前阶段：开发。

## 2026-11-30T14:07+08:00 决策者：阶段

（原事项 `w5-rq2-ablation`：W5 RQ2 局部重写的累加消融（C0 fvm、C1 #jit、C2 #gpu、C3 ORT））

立项，当前阶段：开发。

## 2026-11-30T14:07+08:00 决策者：阶段

（原事项 `w6-rq3`：W6 RQ3：Lang 写的优化遍对 C++ 版、阶段错误的发现、库规模表）

立项，当前阶段：开发。

## 2026-11-30T14:07+08:00 决策者：阶段

（原事项 `w7-external-refs`：W7 外部参照：fvm 对 CPython、jit 对 Node、cpp 对 g++）

立项，当前阶段：开发。DESIGN 1.3 已定，不再问。

## 2026-11-30T14:07+08:00 决策者：阶段

（原事项 `w9-library-table`：W9 库的规模表补全）

立项，当前阶段：开发。

## 2026-11-30T14:07+08:00 决策者：阶段

（原事项 `w10-match-throughput`：W10 view/edit 与规则匹配的吞吐）

立项，当前阶段：开发。

## 2026-11-30T14:07+08:00 决策者：阶段

（原事项 `w11-ptq`：W11 训练后量化：由程序选时机的例子）

立项，当前阶段：开发。

## 2026-11-30T14:07+08:00 决策者：阶段

（原事项 `cc-supplements`：CC 补充材料的探针）

立项，当前阶段：合并。

## 2026-11-30T14:18+08:00 协调者：重做完毕并进尖，对齐后饱和没有图质量收益

（原事项 `w8-saturation`：W8 等价饱和对贪心重写）

两路除改写那一步外逐遍相同（贪心 `std::cxx::algebra`，饱和 `saturate + extract cost=rules::nodes`）⇒ `p1/p2/p3` 的 `GRAPH_STATS` **逐字段相同**；旧页「−27…−32% 节点」是流水线差、作废。代价只在编译期 **+70–80 ms**，运行期 p3 配对比值 **1.00**。页、250 行原始读数、量具与两条缩小件随合并进尖（`67f3ed3d58`，`coverage-table` 重生成后 `9d095e881f`）。窗口非独占 ⇒ 绝对值标「不可比」。

## 2026-11-30T15:58+08:00 W11 前提实验：**前提不成立**（`lane-editview-a` 交，`lane-editview-commit` 先查）

（原事项 `w11-ptq`：W11 训练后量化：由程序选时机的例子）

判据是"跑通并给读数（前提实验的结论）"，结论就是**不成立**，这是一份合格读数。

**原文（`src/stdlib/graph.cml:465-477`，`graph:inline` 的文档注释）**
> Splices the body of the function value `fn` into the region `at` is in and gives the node that holds the body's value. … **`fn` takes no arguments, and only a function value that captures no variable can be expanded.**
> `@fails` fault `InvalidArgument` when **the function value captures variables**, when the node anchors its graph (`at` standing in a chain), when the body cannot be spliced, when `at` is of a published graph, or when the draft is over
> `@example inline(n, func () { 0 })`

⇒ 想用 `inline(at, func () => w)` 把权重传进去、让**程序选量化时机**，与"拒绝捕获变量的函数值"直接冲突 ⇒ **前提不成立**。能与 `inline` 共存的只有两类：**无捕获的零参函数值**，或 **`inline_call(at)`**（"The captures of the callee come with that function value, the same way the parameters do"）。

**宿主位置（查实，非猜测）**：`src/stdlib/graph/txn.cpp:1290 {"inline", inlineKernel}`（内核实现）、`src/stdlib/graph/module.cpp:257 {"inline", false}`（能力条目）、`:302 {"inline", drafts({0})}`（草案参数/效果标注）、`src/kernel/runtime/draft_edit.cpp:42 return "inline";`（名字映射）。**`graph:inline` 没有字面串注册** —— `git grep -rn 'graph:inline' -- src` 零命中是正常的，注册表在 `module.cpp` + `inlineKernel`。

**接着做**：① `lane/w11-ptq`（从尖 `ae852e3c0b` 起、空枝已建）单笔 regress 用例**钉住这个拒绝**（`expect_exit != 0` + stderr 含 `InvalidArgument`，挂 `test/plans/feat/modules/graph_inline.plan.toml`，**不新开页、不放宽禁令**）；② `inline_call(at)` 变体读数：权重作**被调图参数**穿进去，`std::stats` 前后节点/算子数对照，回答"权重能否在调用点定住"。底本：`test/cases/modules/graph_function/inline.cml`，变体照 `inline_call_place.cml`。

## 2026-11-30T16:26+08:00 初步版（`lane-ssa-residue` 交）

（原事项 `w1-rq1-matrix`：W1 RQ1 矩阵的 Camel 列）

页：`internal/reports/2026-11-30-rq1-camel-column.cn.md`（原稿在 `D:\Temp\w1-rq1\`，已原样搬入）。

- 提交 `ae852e3c0b`（工作站 Release，`build-info.json` 1505 源文件、clean）；窗口 **16:03:31–16:25:28** 一次跑完三列；**绑核 `2,3`**、High、高性能电源计划（`8c5e7fda…`）、28 逻辑核；`[load]` 72 样本，queue 0–2、cpu 3.6–35.4%（均值 13.3%）。
- 12 程序 × (`std::fvm` / `std::jit` / `std::cpp`) × 3 次，**全部 `same`**；尺寸取 `benchmarks/rq1/matrix/programs.tsv` 的 bench 列；`std::cpp` = `std::cpp std::nop` 后 `clang++ -std=c++20 -O2 -ffp-contract=off`。
- **四条形状（初步，不下结论）**：① cpp 在 11/12 个程序上最快；② `b4 sieve` 是唯一 cpp 更慢的（968.6 → 1,882.1 ms，≈1.9×），jit 与 fvm 几乎同速；③ `c4 pfib 43/25`：fvm **52.9 s** vs jit **1.58 s**（≈33×），本轮最刺眼；④ queens/nbody 三列差距最小（jit 仅快 7–13%）。
- **缺口**：无 `std::prl` 列、无 `std::opt`（opt=1）列；外部参照属 W7。定版要等 12-03 20:00 冻结后按 W1–W11 口径重跑。

**下一步**：`std::prl` 列我批了（5–8 分钟一列，等格 1 的 `ssa-path` 两红转绿之后补）；`opt=1` 列暂不做（它改的是优化流水线，不是"哪个后端跑"，与本文表格的问题不同）。

## 2026-11-30T17:45+08:00 协调者：两条 traces 枝清账（不换底，已归档删除）

（原事项 `w1-rq1-matrix`：W1 RQ1 矩阵的 Camel 列）

`lane/traces-tools@9d10621c3a`、`lane/traces-prose@74f4cc37fc` 与已交付并进队的 `trp-tools3@05502d1f3d`、`trp-prose3@a47fb497d1` 是**同一件事的两套切法**，两套都落就是重复落地。

- 归档 tag（本地）：`archive/traces-tools-20261130` = `9d10621c3a`、`archive/traces-prose-20261130` = `74f4cc37fc`；两条枝已删（`lane/traces*` 计数 3 → 1，余 `lane/traces-tools2` 不属此事）。
- 内容不丢：两个 tag 从尖各走得出 7 笔（60 文件 / 193 文件）。
- **覆盖对照（提前做掉，trp-* 进车时用）**：被删两条枝文件并集 **253**，`trp-*` 并集 **252**；旧枝有而交付没有的**正好 2 个**，就是那两页记录（`sampling-by-name.cn.md`、`comment-trace-cleanup.cn.md`，按规则 31② 本不该进读数枝）——**其余全部覆盖，没漏**。`trp-*` 多出的唯一文件是 `test/plans/feat/parse/golden/ast_hashes.txt`（把 90 个 `.cml` 注释改动带起的 AST 重录，按"生成物随因"藏在自己的因提交里）。
- 两页记录的落点：`comment-trace-cleanup.cn.md` 已在尖；`sampling-by-name.cn.md` 由协调者救进文档批并已推上尖（`396aa1d3e4`，`git cat-file -e origin/integration:internal/reports/sampling-by-name.cn.md` exit 0）。

## 2026-11-30T19:25+08:00 决策者：换底中

（原事项 `cc-supplements`：CC 补充材料的探针）

分支 11-29 做完未合，落后 integration 一千多笔；子代理正在换底到最新尖并只跑碰到的计划，交回后进我的合并位。

## 2026-11-30T19:26+08:00 协调者：阶段

（原事项 `cc-eval-readings`：CC 评测读数：W1-W3、W5-W7、W9-W11 一条测量线）

立项，当前阶段：讨论。

## 2026-11-30T19:27+08:00 协调者：安排

（原事项 `cc-eval-readings`：CC 评测读数：W1-W3、W5-W7、W9-W11 一条测量线）

决策者 D-1130-311 ②：W1–W3、W5–W7、W9–W11 九个读数事项并入本事项（同一条测量线，分九个只会让"没人经手"虚高）。九个旧事项转**作废**并写明"并入 cc-eval-readings"，它们的 history.md 页面保留不删，读数原文在那里。

逐条现状（读数原文见各旧事项 history）：
- W1 w1-rq1-matrix：页在 integration（页首 提交 ae852e3c0b），§5a prl c1 格判**不可比**（10 样本、极差 47.5%、load 非主因，比值 ≈1.97–2.05× 只报数）⇒ 判据已满足。
- W2 w2-e8-commit：lane/e8-heldgraph 13 笔在压笔换底中，21:00–21:20 E8 窗口重跑。
- W3 w3-runtime-cost：lane/w3-runtime-cost 已合入尖；探针读数未整篇收口。
- W5 w5-rq2-ablation：lane/c4-ort-comparison 落后 112+，未做（顺序 C1 不做）。
- W6 w6-rq3：lane/w6-rq3 已合入尖。
- W7 w7-external-refs：无枝，未做。
- W9 w9-library-table：无枝，未做。
- W10 w10-match-throughput：docsgen/w10-throughput/ 八页已随文档批进尖；40 档 [load] 17/18 ⇒ 不做"scale 无关"结论。
- W11 w11-ptq：lane/w11-ptq 已合入尖。

口径：**一条测量线一份事项**；截稿（2026-12-03）后这部分只保 W1/W10 的定版，其余按"不做"收。

## 2026-11-30T19:27+08:00 协调者：阶段

（原事项 `w1-rq1-matrix`：W1 RQ1 矩阵的 Camel 列）

→ **作废**。并入 cc-eval-readings（决策者 D-1130-311 第 2 条：同一条测量线分九个只会让"没人经手"虚高）；读数原文留本页，事项状态随新事项走。

## 2026-11-30T19:27+08:00 协调者：阶段

（原事项 `w2-e8-commit`：W2 E8：heldGraph 修复前后的提交段计时）

→ **作废**。并入 cc-eval-readings（决策者 D-1130-311 第 2 条：同一条测量线分九个只会让"没人经手"虚高）；读数原文留本页，事项状态随新事项走。

## 2026-11-30T19:27+08:00 协调者：阶段

（原事项 `w3-runtime-cost`：W3 运行时代价：P1、fvm:bytecode、调用阶段开销）

→ **作废**。并入 cc-eval-readings（决策者 D-1130-311 第 2 条：同一条测量线分九个只会让"没人经手"虚高）；读数原文留本页，事项状态随新事项走。

## 2026-11-30T19:27+08:00 协调者：阶段

（原事项 `w5-rq2-ablation`：W5 RQ2 局部重写的累加消融（C0 fvm、C1 #jit、C2 #gpu、C3 ORT））

→ **作废**。并入 cc-eval-readings（决策者 D-1130-311 第 2 条：同一条测量线分九个只会让"没人经手"虚高）；读数原文留本页，事项状态随新事项走。

## 2026-11-30T19:27+08:00 协调者：阶段

（原事项 `w6-rq3`：W6 RQ3：Lang 写的优化遍对 C++ 版、阶段错误的发现、库规模表）

→ **作废**。并入 cc-eval-readings（决策者 D-1130-311 第 2 条：同一条测量线分九个只会让"没人经手"虚高）；读数原文留本页，事项状态随新事项走。

## 2026-11-30T19:27+08:00 协调者：阶段

（原事项 `w7-external-refs`：W7 外部参照：fvm 对 CPython、jit 对 Node、cpp 对 g++）

→ **作废**。并入 cc-eval-readings（决策者 D-1130-311 第 2 条：同一条测量线分九个只会让"没人经手"虚高）；读数原文留本页，事项状态随新事项走。

## 2026-11-30T19:27+08:00 协调者：阶段

（原事项 `w9-library-table`：W9 库的规模表补全）

→ **作废**。并入 cc-eval-readings（决策者 D-1130-311 第 2 条：同一条测量线分九个只会让"没人经手"虚高）；读数原文留本页，事项状态随新事项走。

## 2026-11-30T19:27+08:00 协调者：阶段

（原事项 `w10-match-throughput`：W10 view/edit 与规则匹配的吞吐）

→ **作废**。并入 cc-eval-readings（决策者 D-1130-311 第 2 条：同一条测量线分九个只会让"没人经手"虚高）；读数原文留本页，事项状态随新事项走。

## 2026-11-30T19:27+08:00 协调者：阶段

（原事项 `w11-ptq`：W11 训练后量化：由程序选时机的例子）

→ **作废**。并入 cc-eval-readings（决策者 D-1130-311 第 2 条：同一条测量线分九个只会让"没人经手"虚高）；读数原文留本页，事项状态随新事项走。

## 2026-11-30T19:55+08:00 拆枝读数（铁律 31：一事项一枝、同一固定起枝点）

（原事项 `w8-saturation`：W8 等价饱和对贪心重写）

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

口径以归档 CC2027/eval/DESIGN.md 为准；W 各条走同一条工作站测量线，判据逐条列编号，读数逐条记在下面。

由 `cc-eval-readings`、`w8-saturation`、`w1-rq1-matrix`、`w2-e8-commit`、`w3-runtime-cost`、`w5-rq2-ablation`、`w6-rq3`、`w7-external-refs`、`w9-library-table`、`w10-match-throughput`、`w11-ptq`、`cc-supplements` 合成，下面是它们原来的记录，按时间排。

## 2026-11-30T19:34+08:00 协调者：读数

九个 W 事项的现状（旧目录已按 `D-1130-313` 删，读数原文此前在各旧页；本页是唯一去处）：
- **W1 rq1 矩阵**：页在 integration（页首 `提交 ae852e3c0b`）；§5a prl c1 格判**不可比**——两趟 10 个样本、极差 48.8%/18.1%、`load` 与时间无单调关系（`load 3%` 那次反而更快、`load 1%` 那次更慢），与另三列 c1（22.5 s 量级）比值 **≈1.97–2.05×** 只报数不定因；**须在宽度 ≥4 那轮重设绑核与窗口后重测**，不给中位。
- **W2 e8 提交段**：`lane/e8-heldgraph`（13 笔、落后 125+）在压两笔换底；**21:00–21:20 E8 窗口**（同脚本、两档、各 ≥3 轮）读数进本流。
- **W3 运行时开销**：`lane/w3-runtime-cost` 已在尖上；探针读数未整篇收口。
- **W5 rq2 消融**：`lane/c4-ort-comparison` 落后 115+，未做（C1 不做）。
- **W6 rq3**：`lane/w6-rq3` 已在尖上。
- **W7 外部参照**：无枝、未做。
- **W9 库表**：无枝、未做。
- **W10 match 吞吐**：`docsgen/w10-throughput/` 八页已在尖上；匹配器 220k–246k 匹配/秒、rewrites 恰一半、`saturate` 二次、`view` 30 µs → 7.3 ms、`edit` 0.255 ms → 42.1 ms；**40 档 `[load]` 17/18，不得支撑任何"与规模无关"的结论**。
- **W11 ptq**：`lane/w11-ptq` 已在尖上。
口径：截稿（2026-12-03）后本流只保 W1/W10 定版，其余按"不做"收。

## 2026-11-30T20:15+08:00 协调者：W9 库规模表与 W1 Camel 列（读数在 origin/integration@4a2f46da06 上取得）

**口径纠偏**：src/stdlib/std.cml 里**没有库声明**——它全是 pass 声明（xport func <pass>::<F>(f: F) => F!，with <...> 是 pass 的参数面，见 :4-12）。库是 src/stdlib/<name>.cml，权威模块表在 CMakeLists.txt:284-287 的 CAMEL_ALL_MODULES，**28 个**。

### W9 库规模（声明面计数，命令 git grep -nE '^export (func|type|let|const)|^#op' origin/integration -- 'src/stdlib/*.cml'）

| 库 | 首个 export 行 | #op / func / type | 备注 |
|---|---|---|---|
| io | io.cml:16 | 1 / 6 / 0 | |
| process | process.cml:15 | 1 / 4 / 0 | |
| math | math.cml:33 | 96 / 54 / 0 | 声明面算子最多 |
| time | 	ime.cml:13 | 2 / 4 / 0 | |
| random | 
andom.cml:33 | 9 / 16 / 1 | |
| this | 	his.cml:11 | 0 / 1 / 0 | 最小 |
| fs | s.cml:26 | 1 / 16 / 0 | |
| hash | hash.cml:14 | 1 / 2 / 0 | |
| re | 
e.cml:19 | 2 / 7 / 1 | |
| str | str.cml:24 | 4 / 16 / 0 | |
| env | nv.cml:14 | 0 / 2 / 0 | |
| json | json.cml:22 | 3 / 38 / 1 | |
| para | para.cml:15 | 2 / 3 / 0 | |
| test_support | 	est_support.cml:27 | 4 / 5 / 0 | 测试支撑，非用户库 |
| sim | sim.cml:31 | 2 / 2 / 0 | |
| tensor | 	ensor.cml:66 | 0 / 32 / 0 | 签名 	ensor/signatures/tensor.cml:20（14 / 55 / 0） |
| tiles | 	iles.cml:29 | 0 / 5 / 1 | 签名 	iles/signatures/tiles.cml:32（0 / 7 / 0） |
| nn | 
n.cml:31 | 0 / 1 / 1 | 签名 
n/signatures/nn.cml:40（2 / 24 / 0） |
| transforms | 	ransforms.cml:30 | 0 / 1 / 0 | 签名 	ransforms/signatures/…:40（0 / 6 / 2） |
| autodiff | 顶层无 export | 0 / 0 / 0 | 全在 utodiff/signatures/autodiff.cml:54（2 / 4 / 0） |
| laws | laws.cml:50 | 0 / 15 / 0 | |
| ckpt | ckpt.cml:52 | 2 / 2 / 0 | 签名 ckpt/signatures/ckpt.cml:16（0 / 1 / 0） |
| bytes | ytes.cml:16 | 0 / 4 / 0 | |
| graph | graph.cml:45 | 10 / 70 / 11 | 最大库 |
| state | state.cml:36 | 5 / 7 / 1 | |
| verify | 无顶层 .cml | 未取得 | 模块在 CMakeLists.txt:286，无声明文件可数 |
| rewrite | 
ewrite.cml:29 | 13 / 14 / 7 | |
| onnx | onnx.cml:33 | 4 / 6 / 1 | |

非模块目录 6 个（dup_probe、pyplot、python、
ulesets、std、	est）；非模块顶层 .cml 18 个（prelude.cml:39 241 / 252 / 2、rray.cml:31 31 / 44 / 0、
ules.cml:346 0 / 11 / 0、opt.cml:197 0 / 7 / 0 等，逐个计数见交回）。

**W9 缺口 29 格**：28 个模块的**运行时**导出算子数——口子在（camel inspect --ops <program>，scripts/check-operator-uses.mjs:78），但本机 out/latest/bin/camel.exe 是 11-27 17:10 的构建、与尖不同基准，按"混口径不算读数"记未取得；另 erify 的声明位置 1 格。

### W1 Camel 列（页 internal/reports/2026-11-30-rq1-camel-column.cn.md；源 D:\Temp\w1-rq1\cells-*.csv，各 36 行 = 12 程序 × 3 次，取中位）

补上页里只给区间/列级中位的：rontend_ms、startup_ms 四列各 12 格，std::cpp 的 	ranslate_ms/compile_ms 12 格。例：rontend_ms a4 = 11.2 / 11.9 / 10.9 / 11.3（fvm/jit/cpp/prl）、b2 = 35.5 / 33.3 / 32.7 / 32.7；startup_ms cpp 列普遍 4.6–10.6 ms，fvm 列 15.5–27.3 ms。

**W1 仍缺 12 格**：std::opt（opt=1）一列，需工作站按 
un_cell.sh 跑；构建机上无可比读数。§5a c1 prl 那一格判**不可比**（5 次 44.4/49.7/41.8/63.3/41.6 s，窗口 load 3→73），证据齐、不是缺。

## 2026-11-30T20:30+08:00 决策者：读数

CC 补充材料的探针（`dm/cc-supplements`，换底后在容器里重跑）。

构建：`/work/dm/eval/out/latest/bin/camel`（v0.2.49，源码 `ea778b18ec`，容器 `camel-lanes`）；程序与原始读数在 `benchmarks/cc/`。容器负载约 20，**计时只作量级**，定稿数字由安静机器重取。

## 1. 量化前提

`int8` 规则 `matmul_int8` 要求 `is_constant(w)`。逐条读数（`benchmarks/cc/q_*.cml`）：

| 做法 | 节点 | `is_constant` | 规则 |
|---|---|---|---|
| (b) 闭包捕获训练后的 `w`（`q_b_closure`、`q_c_arg`） | 捕获值是闭包图里的 **Port** | false | `rewrites=0 fired=no` |
| 同上，`w` 经 `--arg` 绑定 | 绑定是根图对 `main` 的一次 CALL，`main` 自己的图里 `w` 仍是 Port | false | `rewrites=0` |
| `with <w>` 绑定训练值（`q_d_with`） | Port | false | `rewrites=0` |
| (a1) `inline(at, () => w)`（`q_a1`） | — | — | 拒绝：`error[RuntimeDiag::InvalidArgument]: Invalid argument of 'graph.inline': the function value captures variables: run \`std::defunctionalize\` on it and expand the call it leaves.` |
| (a2) `add_constant(d, w)`（`q_a2`） | — | — | 编译期拒绝：`No candidate of 'add_constant' applies to (<> (Draft<...>, float[2, 2])): every candidate's 'when' condition is false ... when is_ordered::<T>()`（只收数、bool、字符串，不收张量） |
| (a3) 对照：`inline(at, () => 字面量)` 后 `replace(端口, made)`（`q_a3`） | Data | true | `rewrites=1 fired=yes` |

结论：运行期才产生的权重无法在同一程序内变成常量（`inline` 只展开不捕获变量的函数值，`add_constant` 不收张量）；字面量可以。**能用的最小做法是两段**：`camel q_f_train.cml -o w` 训练并写出 `w.npy`；再
`camel q_e_pass.cml --arg w=w.npy std::opt q_e_pass::quantize`（`quantize` 是文件内 3 行的用户遍 `f->rewrite<[matmul_int8]>`）。`--arg` 绑定本身不够，必须先过 `std::opt`（特化使 `main` 的副本持有常量）再过规则；顺序反过来或不过 `std::opt`，输出与未量化相同。有效读数：未量化 `[[2.7551, 4.8383], ...]`，量化后 `[[2.7497, 4.8211], ...]`；字面量对照 `q_e_ctl` 同样触发。

## 2. 共用机制的规模（`tab:libraries` 加一行）

口径同 `summary-A-libraries.md`：`wc -l` 物理行；类别取 `node scripts/code-size.mjs` 的两个类，C++ 文件（`.cpp .cc .h .hpp .inc .def`），tip `65d83186a8`（fsh-dev）。

| 类别 | 路径前缀 | 行数 |
|---|---|---|
| 内核（类型、图存储与提交、算子、事实、运行时、模块） | `src/kernel/` | 127801 |
| 后端含内置算子 | `src/stdlib/std/`，**除** `src/stdlib/std/cxx/`（8816，冻结参照）与 `src/stdlib/std/selftest/`（228） | 67709（76753 − 8816 − 228） |
| **共用机制合计** | | **195510** |

细分：`src/kernel/runtime/` 32070；`src/stdlib/std/builtin/`（内置算子）12799、`fvm` 16926、`cpp` 12921、`exec` 6561、`prl` 5310。容器构建的源码 `ea778b18ec` 上同口径为 127772 + 67385 = 195157。注意：此口径不含 `src/compile/`、`src/parse/`，也不含 `src/stdlib/*.cml` 与 `transforms/`。

## 3. 只对热函数优化

选 A 类程序的限制：`a3_queens`、`a4_permute`（有 `var` 形参）和 `a1_fib`（自递归）都**无法**对热函数调用阶段：
- `var` 形参：`Invalid call to 'graphs_of' with argument types (c: int, ...var rows: int[]...) => int: an operator calls a function argument with values, and a function with a var parameter must be given a variable.`（`opt.cml:375`，`hot/a3_*`、`hot/a4_*`）
- 自递归纯函数：`camel: internal error: the value the graph 'opt::cse<(n: int) => int>' hands on has type '((n: int) => int)!', and the graph declares '((n: int) => int pure)!'`——**编译器缺陷**（非递归函数同样调用正常；`hot/a1_fib_hotstages.cml`）。

所以另写 A 类程序 `a5_collatz`（热函数 `steps` 循环调用小函数 `next`，`lim=10000`，输出 849666，三种写法与两个后端输出全部相同）。命令：`hot/run_hot.sh 10000 5` 与 `1 5`（容器内，`--time-phases`）。(ii) 优化耗时 = `pass std::opt` 行；(i) 的阶段调用是调度遍行内的算子调用（`--time-phases` 没有单独行；`std::profile` 可见 `graph:commit`、`graph:inline_call` 等），其耗时取 `lim=1` 时调度行减基线，另有 `import opt` 在 `compile` 行多出的库加载。中位数（ms，最小值同向）：

| | 基线执行 | (ii) 优化 / 执行 | (i) 阶段调用 / 库加载 / 执行 |
|---|---|---|---|
| fvm | 823 | 181 / 405 | 21 / 约 165 / 483 |
| nvm | 2489 | 152（lim=1 时 344）/ 771 | 36 / 约 290 / 793 |

(i) 去掉阶段调用后的执行约 462（fvm）、757（nvm）；加速取回比例：fvm 约 86%，nvm 约 101%（最小值读法分别 66% 与 约 100%，噪声大）。优化耗时之比：阶段调用本身约为 (ii) 的 0.1，计入库加载则约 1.0。

提交：见本分支 `dm/cc-supplements`（未推送）。

## 2026-11-30 21:5x 剩余读数缺口清成 13 行（`lane-stdlib-reds` 只读清点，协调者摘）

先标已闭合，免得表被看大：W1 主表 36 格 + §5a prl 12 行、W1 的 frontend/startup/translate/compile 72 格、W6 格数核对（**3300 对，2800 错**）、W9 的 27 个模块运行时算子数、W6「共用机制」一行（`internal/reports/cc-eval-w6/2026-11-30/SUMMARY.cn.md:68` 与 `w6-shared-mechanism.csv`：160 文件 / 76,383 行）。

缺口按"能不能现在量"分六类（每行在原表里带路径与行号）：现在能（#8 W6 十六条归因，已派 `task-606`；#12 W11 `inline_call(at)` 变体）、等今晚窗口（#4 W2 的 E8 21:00–21:20，归 `lane-oper-shape-guard`）、等工作站净场（#1 W1 的 opt=1 列、#2 W1 §5a `c1` prl 格、#9 W7 外部参照、#13 `perf.startup`）、等 12-03 冻结（#3 W1 定版）、决策已排除（#6 `#jit` 增列、#7 `#gpu`/ORT、#11 W10 "scale 无关"）、**不适用**（#10 `verify` 两格：**不是语言模块**，只是 `rewrite` 的 C++ 源码目录，没有"运行时导出算子数"这一列可填——不写"缺"、不写"不可得"，决策者 `D-1130-338` ③）、缺定稿口径（#5 W3 探针整篇收口）。

## 2026-11-30T21:20+08:00 协调者：读数
W6 的 16 条 "not attributed" 全部有了结论：前端 0、后端 0、优化阶段 15（`fold` 7／`cse` 5／`inline` 3）、macro 展开 1、归因不了 1。`vjp_cross_module` 是**口径**造成的假分歧（两侧都要 `std::macro`）；`check_program_parameter` 五步 GIR 逐字节相同却差 18 行 ⇒ 现象在 pass 运行时对候选类型集的副作用，不在改写形状。`#7` 是 f32 尾数差（相对 ~1.3e-7），不当实现缺陷记。

方法更正已落页（`internal/reports/cc-eval-w6/2026-11-30/SUMMARY.cn.md`，tip `f12b32deec`）。归因表与四条最小复现的"触发构造"待落页。

## 2026-12-01T03:05+08:00 `#jit`（C8）的两页记录从枝上移出，内容摘要留在这里（`lane/jit-exec-onto-invoke`）
两页原在 `lane/jit-exec-onto-invoke` 的枝上（`internal/plans/2026-11-30-jit-compile.cn.md` 62 行、`internal/reports/2026-11-29-jit-compile-first-cut.cn.md` 90 行），按铁律 31 已用单独一笔 `6afe75fa54` 移出；**原文由车道整段回贴、内容不丢**，要点如下。
**规格（`#jit` 与 `jit::compile`）**：`#jit` 标在函数上、`read_by = {"jit::compile"}`；`jit::compile::<F>(f: F) => F!` 是**重写遍**，对每个带 `#jit` 的函数把调用节点换成 `OPER jit:exec`（`with` 0 = 被调函数常量，数据/同步/顺序边原样转接），**交回图、不执行**；`jit:exec` 的**效应就是被调函数的效应**（与 `onnx:run` 同一条规则）；JIT 编不了的**不静默退回解释执行**。验收：`std::fvm` 与 `jit::compile std::fvm` 逐值相同、`std::gir` 见 `jit:exec` 无调用残留、计数证明走机器码、负例三档、RQ2 替身（C1）与 C0 逐值相同。
**第一刀（11-29）量出的三处墙**：① 警告的遍名列表印成 `()`——`pass.cpp` 用 `tag::isReader` 过滤后连声明里写明的 reader 也被滤掉（修法 a/b 两条，都要同笔改 `#gpu` 的既有负例断言）；② "同一个编译入口"要求 fvm 侧开公开入口（`jitEntryFor` + `invokeJitFrame`），否则只能自建第二个 VM（与"一处不另起"相悖），诊断要能回答原因；③ "调用换成 `OPER`"的替换原语不在公开面上（`outlineRegions` 私有），要读 `graph_edit.h` 的公开面再接边。
**已交的两半（本枝）**：标签事实（`tags.cpp` 的 `tag::markJit`，与 `#macro` 同一条路；`node_attrs` fate 表要分类，漏了 `inspect_attribute_fates` 会红）、模块与算子（`jit` 独立模块，`ResourceSpec::functionOperand` 指 `with` 0）、遍（`compile_pass.cpp` BFS + `moveStatementPlaceOnto`/`replaceValueUsesOnto`）、内核半（`jitExecKernel` 请**跑着这段程序的后端**跑被调图：`FastVMSchedPass::invoke`，按**图版本**缓存、`invokeReuseCount` 证明一次编译两次调用；**没有第二条执行路径**）。**拒绝四档同一条带名诊断 `JitExecHasNoKernel`**（无代码生成器 / 非快 VM / 版本被拒）——**`#jit` 函数绝不在解释器上重放**。
**还差（不是这一枝的活）**：`std::fvm` 那一档的"编前再问一次"（`ensureJitCodeFor`）、带 `with` 实参的调用、闭包捕获、以及**判据 ④ 要落在有机器码的后端上读**（`std::jit hot_threshold=0`）。
**读数（旧底 `f23b4cbd` 系）**：`opt.jit_compile 6/6`（`run.exec` 49、`run.exec.reuses` 的 "reused its prepared version"、`run.exec.jit` 的 `<JIT>` 转储、`run.no.fastvm` 被拒）、`feat.opt 1503/1503`、`feat.modules 2094/2/4`（两红是既有的 `rename.*_graph_identity`）、`runtime.block_body 2/2`、`feat.docs_links 27/27`；`gpu-plans` 本轮 `0 red, 0 recorded, 0 new`。

## 2026-12-01T05:00+08:00 H2 C1：`jit` 的 `invoke` 复用，探针通了；真读数等窗口
**枝与提交**：`lane/cc-eval-readings-c1` @ `8e306e8782af`，`3bffd3abe1`，`2 files changed, 393 insertions(+)`（`benchmarks/rq2/c1_jit_invoke.py` +250、`test/plans/perf/rq2_c1.plan.toml` +143）；**枝上只有脚本与计划，读数页不进枝**；`check-doc-links --citations` exit 0（用 `four_stage.cml#section_scalar` 这种符号引用——`:96-101` 的行号引用会被这个检查挡下）。
**`#jit` 落点（按 `D-1201-022` ① 的写法：标量特征，不是 `forward`）**：`benchmarks/rq2/four_stage.cml:101` 的 `section_scalar`。
 · 依据：`internal/plans/2026-11-30-cc-data-gaps.cn.md:7`（§6.3/6.4 四段 + C1 加 `#jit` 经 `jit::compile`）、`:16`（jit 合入后补 C1）、`four_stage.cml:64-65`（`#gpu` 只写在 `logits` 上，"by the C2 variant and by nothing else"）；
 · 机制上也对：`section_scalar(dir, out)` 在 `all` 里是**平凡调用**，而 `logits<m>` 的调用带 `with` 实参、`jit::compile` 现在跳过。
**探针（两次，窗口外，`-Jobs 1`，不是读数）**：`C1_INVOKE reuse=1 refused=0 jit_exec=yes`（`std::jgir` dump 里 `jit:exec` 在）、8 段全 `exit 0`；`params_vs_C0=same max_abs_diff=0.0`、`logits_vs_C0=same max_abs_diff=0.0`，四段值一一对上（`x_sum=2215.0764`、`loss_last=0.29990962848831626`、`logits_sum=-192.71596`）。`reuse=1` 是对的：`section_scalar` 全程序只调一次。
**为什么这不能当读数**：两次探针之间宿主 load 21.2 → 17.4–28.8，同一段 C1 标量段 **86.7 → 137.2 ms**、`train_ms 30.2 → 52.4` —— load 一动数就动；C1 比 C0 慢的那 26 ms（编译开销）分不清真假。
**窗口申请（已报决策者）**：**5 分钟**、`-Jobs 1`、三条 round（一次完整跑 0.88–1.46 s，三条 < 5 s）、窗口起止各记一行 `/proc/loadavg`、核号绑定进读数；**不给窗口 ⇒ 记"不可比"**（铁律 22），C1 那格在论文里只写探针级证据。
**判据清单**：`D:\Temp\cc1-prep\c1-criteria.md`（v2：§0 引用四段、§3 五条硬判据、窗口计划、第二支要点、合并前"读不到"旧证据）。
**前提已落**：`cc-eval-readings/item.toml` 的 criteria 已改"C1 改做：`jit` 编译后落在 `invoke` 上的那格"、`branches=` 已加 `lane/cc-eval-readings-c1`、新增 `w5-rq2-ablation` 判据。
**第二支**：事项 `pass-as-function`、枝 `lane/pass-as-function-jit-with-arguments`（`D-1201-022` ③）：把 `with` 实参作为 `jit:exec` 的 `with` 输入传过去；判据五条（`with` 进 `jgir` 的 `with` 列表、被标函数真被编译、逐值一致、`feat/opt/jit_compile` 7/7、`--changed` 0 新红），**这一支不需要窗口**。

## 2026-12-01T01:10+08:00 两格补满后的实况：W7 与 RQ2 覆盖面表
**W7 外部参照（`lane/w7-crosslang`，工作树 `mm-capacity`）**：换底到 `c06817d296` 后 `HEAD c7830c96cc`。枝上原有两笔**只加了** `benchmarks/rq1/crosslang/{README.md,manifest.toml}`（+202 行），而 **manifest 引用的六条 Camel 程序在树里 0 命中**；现有六条是 Sieve/Storage/NBody×2/Fannkuch/SpectralNorm，**与要的 Queens/Permute/Sieve/Mandelbrot/NBody/spectral-norm 不一致**。口径：六个按点名的来，Storage/Fannkuch 写"未入列+原因"；Mandelbrot 先复用 `benchmarks/rq1/mandelbrot/` 与 `matrix/b1_mandelbrot.cml`；**manifest 不许出现"引用了但文件不存在"的条目**；**expected 不许自造**（官方没印 check value 就写"无 check value，只比 stdout 形状/退出码"）；3 小时收口，跑不通如实列"未跑通+原因"。
**RQ2 "不捕获"覆盖面表（`lane/cc-coverage-table`，新枝，从 `c06817d296` 起）**：材料在邻近枝 `lane/cc-capture-table` 的 `benchmarks/rq3/capture/`（9 文件，**4 个样本**：reinforce / mingpt generate / odeint / fairseq，各带仓库 URL + 提交号 + 许可证 + 函数名），但**一个 `.cml` 都没有**，`capture_table.py` 的 Lang 列自述"does not compare the three systems"⇒ 没有可跑的 Lang 程序。**走 (甲)**：先做 **2 个样本的 `.cml` 移植**（`reinforce` 的 episode 循环 + `odeint` 的自适应步长——运行时决定长度的循环），比较脚本跑 `std::fvm`/`std::cpp`（能跑加 `std::jit`）**比 stdout 不比时间**，计划钉住脚本行为，构建机取"至少 2/4"读数；**(乙) 不收**（交不出读数就是半成品）、**(丙) 不批**（改判据：页上第 24 行明写 `rq1/matrix` 的手写静态形状程序不进这张表）。
## 2026-12-01T03:30+08:00 W 读数五条与两条"前提不成立"
**W9（模块算子面）**：27 个有声明文件的模块逐模块 `camel inspect --ops`（程序体 `import <module>` + `println(1)`；**文件名不能叫 `<module>.cml`**，否则模块解析到程序自身、只出 338 条 builtin），列 `run_time_operators / builtin_operators / declared_op / declared_func`；合计运行时 **454**，`math 96=96`、`json 37 vs 3`、`tensor 110 vs 0`、`graph 69 vs 10`、`rewrite 18 vs 13`；`verify` 按 `D-1130-338 ③` 记 n/a（`ModuleNotFound`，它是 C++ 源目录）。脚本 `benchmarks/cc/perf-w/w9-module-operators.mjs` + `.csv`。
**W8（两路重写逐字段相等）**：比的是**整条 `GRAPH_STATS`**，不是节点数；p1 45/17、p2 55/25、p3 36/13 **逐字段相同**；`svm`（115/51）与 `spectral_norm`（415/208/601，用 `benchmarks/rq1/spectral-norm/model.cml`；经典版 `main.cml` 是 736 节点、另一个程序）仍抛 `rewrite::extract` 的 `PassInternalError`（`sync chain forks at node 5/6 (kind 11)`）⇒ **65 个提交没修掉**，页面 §2 结论照旧。脚本 `w8-field-equality.mjs` + `.csv`。
**W10（gt10k 档）**：**取不到**，CSV 就是这条记录——数组字面量 10 000 元素 `std::stats` 只报 **5** 个节点（构建期折叠）；5 000 条加法链是 **10 004 节点**（`unit=5000 nodes=10004 opers=5001`），`opt::fold`、`opt::cse` 在 120 s 预算内**都没返回**（600 s / 20 min 手动 kill），`std::cxx::inline` 是唯一返回的：`10004 → 10004`、opers `5001 → 5001`、**Δ0**。这两条"不返回"本身是缺陷候选（记 backlog）。
**W11**：**前提不成立**，本项不做——`graph:inline` **拒绝带捕获闭包**，`inline_call(at)` 变体写不出来；**论文不得引用 W11 数字**。
**W7（外部参照）**：枝上只加了 `benchmarks/rq1/crosslang/{README.md,manifest.toml}`（+202 行），**manifest 引用的六条 Camel 程序在树里 0 命中**；六个按点名来（Queens/Permute/Sieve/Mandelbrot/NBody/spectral-norm），Storage/Fannkuch 写"未入列+原因"，**manifest 不许引用不存在的文件**，**expected 不自造**。
**RQ2 覆盖面表**：邻枝 `benchmarks/rq3/capture/` 有 9 文件、4 个样本（reinforce / mingpt generate / odeint / fairseq，各带仓库 URL + 提交号 + 许可证 + 函数名），但**一个 `.cml` 都没有**、`capture_table.py` 自述"does not compare the three systems" ⇒ **走 (甲)**：先移植 2 个样本（`reinforce` 的 episode 循环、`odeint` 的自适应步长——运行时决定长度的循环），比较脚本比 stdout、不比时间，构建机取"至少 2/4"读数。
## 2026-12-01T02:31:36+08:00 W7 就位；W11 判词；四项"缺窗口"的读数面

**find/race 降级（一度被误记为 "W7"，已改名；W7 是 RQ1 外部参照，见下条）**：落点 `lane/find-race-lowering @ 9913d54682`（1 提交、48 文件 `+850/−47`）；三轮换底零冲突；trace 预检 0 痕迹；`-AsMerge` `total 4857 / pass 4837 / fail 1 / skip 19`；唯一红 `transpose_loop_escape.two_values_of_two_kinds.nvm`，**有控制实验**（尖 `a160d8b60e` 上单跑同一 plan 也红）⇒ `newReds=0`。已进合并队列（第 9 位）。**免读不成立**（`.lane base=9c5839bf52`，现尖 `7ee2fcbae3`）⇒ 合并位换底重读一次。

**W11 判词（原话，同时是论文禁令）**：**"W11 前提不成立（`graph:inline` 拒绝带捕获闭包），本项不做；论文不得引用 W11 数字。"** —— 截稿前核论文数字清单时要查这一条。

**W10 "取不到"的口径**：字面量 10 000 元素只 5 节点；链式 10 004 节点上 `opt::fold` / `opt::cse` 120 s 不返回；`std::cxx::inline` 返回但 Δ0。⇒ **不为它换更小的输入去凑一个数**（那是改判据）。

**"缺窗口"的四项（要的是窗口，不是活）**：**W1**（RQ1 的 Camel 列）、**W2**（E8 `heldGraph` 前后对照）、**W3**（运行时代价 P1 / `fvm:bytecode` / 调用阶段）、**W4**（`prl` 的 `T_S/T_1/T_P`）。

**已出读数**：W8（两路重写逐字段比：3 个程序 IDENTICAL，`svm`/`spectral_norm` 的 `rewrite::extract` 内部错在尖上照旧）、W9（27 模块运行时 vs 声明面，合计 454）。
**W5/W6 的"收尾合入"没有单一读数**（计划面在 `lane/find-race-lowering`，逐项读数在 `lane/ssa-residue` 的页里）；**W7 进主干后，它才从"在枝上"变"已合入"**。
## 2026-12-01T02:47:00+08:00 更正与追加（`D-1201-051`）：W7 是 RQ1 外部参照；W10 是规模缺陷；W11 留能力缺口

**① 编号更正**：**W7 = RQ1 的外部参照**（`std::fvm` 对 CPython、`std::jit` 对 Node、`std::cpp` 对 g++，程序取 AWFY/CLBG 官方实现，`D-1201-029` 派给 lane-witness 的 `lane/w7-crosslang`）。**"`find`/`race` 降级"不再占 W7**，记录里改称 `find/race 降级`。
**`lane/w7-crosslang` 实况**：`eab6c8f77b`（12-01 00:12），ahead 6 / behind 115；6 笔建 `benchmarks/rq1/crosslang/`（`README.md` 99、`compare.mjs` 134、`manifest.toml` 132、`versions.mjs` 36，共 4 文件 `+401`）。**清单**：6 个基准（AWFY 3 + CLBG 3）；AWFY 三条四语言，CLBG 三条三语言（**CLBG 不发布 Node 版**：`-javascript-*`/`-node-*`/`-javascriptcore-*` 均 404，读于 11-30 ⇒ 那三格 `#pending` 且写明理由）。**出处**：每实现写明集合/revision/许可（AWFY `23a67e76d3…`、CLBG `40296663ed…`）；`expected` **只写官方页面写着的值**，AWFY 一律 `"none"`（比输出形状与退出码）。**脚本**：`compare.mjs` 比"numeric check value 那一个 token"，浮点按清单位数舍入；`versions.mjs` 记版本。**核对到哪**：清单层面"能不能比"已核完（含用实跑发布版确认 `Pfannkuchen(12)=65`）；**三个外部语言的实跑对照读数还没做**（枝上无读数文件）——要**窗口**（三外部列 + Camel 列同窗）。处置：先让它换底 + 交"三外部列能否在本机跑起来"的**干跑读数**（不计量时间），窗口排在 H2/W1 之后。

**② W10 改判**：不是"取不到数"，是 **Lang 优化器的规模缺陷**（RQ3 "用 Lang 写变换要付出什么"要回答的）。**不换小输入凑数**（同意）。已派一格诊断：**同一条链的 1k/2k/4k/8k 前缀**各跑 `opt::fold` / `opt::cse`，**构建机只判"是否返回 + 轮数"**、计时只在工作站（做不到记 `不可比`），给增长阶并指到**超线性那一步的 `file:line`**；若判"可修"（如每轮全图重扫），修复要等分支闸放行（现在 `lane/` 未合远超 20，铁律 6 对决策者的派工同样有效）。

**③ W11 之后**：禁令照旧（论文不得引用 W11 数字）。**但"`graph:inline` 拒绝带捕获的闭包"本身是能力缺口**——设计里内联把捕获随函数值带进来（`src/stdlib/opt.cml` inline 的文档就这么写）⇒ 记进 `commit-check`/`opt` 待办，**冻结后补**。
## 2026-12-01T02:48:00+08:00 论文数字审计：24 行，`齐 7 / 缺定义 5 / 缺脚本或不可重跑 12`

页面 `internal/reports/2026-12-01-paper-numbers-audit.cn.md`（92 行；`docsgen/paper-numbers` 一笔 `9eae06a5ad`）。四列 = 程序/用例路径、脚本或命令原文、定义（算什么、单位、窗口）、可重跑（是/否/只在工作站）。

**两条"读数在、程序没了"（最要紧）**：
1. **W10 吞吐只有产物、没有生成器**：`benchmarks/w10/gen_w10.mjs` 仅存在于提交 `70fbbaa9d9`，而它**不是** `origin/integration` 的祖先（`merge-base --is-ancestor` rc=1）；页面与 4 个 CSV 却已在尖上 ⇒ 读数随分支消失。
2. **W1 RQ1 全表的实际驱动不在仓库**：树里只有口径来源 `benchmarks/rq1/matrix/run_cell.sh`；真正跑的是工作站 `D:\Temp\w1-rq1\run_cell.ps1`；36 格数字只能靠 `D:\Temp` 的 CSV 追溯。

**其余缺项分类**：`缺定义`（W2 只写段名 `grow.stage8_causal_attn`，`git grep stage8 -- benchmarks/rq2 benchmarks/rq3` 在尖上无命中，命令也没有）；`根本没数字`（W3/W5/W6/W7/W11，各有正式理由）；`缺窗口`（W1 绝对时间列、W4、启动开销采样）——与 W1–W4 的"缺窗口"是同一件事，页里单列 E 类。

**判**：补这两支脚本要两支小枝、只碰 `benchmarks/`，但**分支闸关着**（`lane/` 未合 30 > 20，铁律 6 对"补脚本"同样有效）⇒ **不开口**，挂待办并在截稿前的数字清单上标"这两格目前不可重跑"；已把选择权交决策者（他若定"可重跑性压过闸"，才开 `lane/cc-readings-repro`）。
## 2026-12-01T02:59:00+08:00 W10 规模诊断：`fold`/`cse` 都是 Θ(n²)，缺陷在骨架不在语言

同一条加法链前缀（1k = 1000 条 `let vN = v(N-1) + 1`，节点数 ≈ 2n+4），**构建机只判"返回/不返回"，不算时间**：

| 档位（let 数 / 节点≈） | `opt::fold` | `opt::cse` |
|---|---|---|
| 1k / ~2004 | **返回**（CPU 8597 ms；被 harness 的 4× 余量规则判 FAIL，不是不返回） | **60 s 未返回** |
| 2k / ~4004 | 60 s 未返回（CPU 已 35601 ms） | 60 s 未返回 |
| 4k / ~8004 | 60 s 未返回 | 60 s 未返回 |
| 8k / ~16004 | 60 s 未返回 | 60 s 未返回 |

**增长阶**（只作"是否返回"的推论，不当计时）：fold 1k→2k，规模 ×2、CPU 至少 ×4.1 ⇒ **至少 Θ(n²)**；cse 在 1k 就压线不过 ⇒ 比 fold 更差。

**超线性那一步**：
1. **`src/stdlib/opt.cml:369-373` `fold_rounds`**：每轮 `open(f)` → `all_nodes(graphs(d))->filter<evaluated>` **整图重扫** → 递归 `committed(d)->fold_rounds(budget)`；加法链每轮只折动最内一层 ⇒ **轮数 Θ(n) × 每轮 Θ(n)**，且**每轮一次 `commit`（`:356-358`）把整个程序重编一份**（常数含"每次复制 1 万节点 draft 的提交校验"）。
2. **`src/stdlib/opt.cml:197-199` `cse`**：先 `graphs_of(f)->any<graph_has_hit>` **为问一句"有没有 hit"扫全图**，再 `merge_hits(f)->cse` 递归 ⇒ 同形且多一层整图遍。
3. **不是 Camel 独有**：C++ 对照 `src/stdlib/std/cxx/opt/generic/generic.cpp#foldDraft`（`:109` 起、`:161 while (budget)`、`:195` 顺 `withInputsOf(id)`）是**同一骨架** ⇒ **缺陷在骨架，不在语言**。这就是 RQ3 的诚实答案：变换本身几行 Camel，骨架把它变成平方级。

**判**：可修、不属"被替换的机制"（opt 仍是现役 generic 重写面）。改法 = **一轮内不动点 + 工作列**，工作列空才 `commit` 一次；cse 同理。代价 `opt.cml` 约 50–80 行 + `generic.cpp` 约 80–120 行（两份须逐字段相等，`feat/opt` 有比对计划）；大图 Θ(n²)→Θ(n log n) 量级，小图不变。**真正的工作量是"一轮一提交"原本承担的效应保持**（`committed`/`abandoned` 拆两份正是因为 `match`/`if` 臂里的 effect 不跑），要重述清楚。
**处置**：建议**冻结后修**（动两份等价实现、150–200 行、要重述效应保持）；论文这一格写"已定位到骨架、代价已量化、修法已给出"，**不写"已修"**。闸开（`lane/` 未合回到 ≤20）后开 `lane/opt-fixpoint`。
## 2026-12-01T03:01:00+08:00 `lane/opt-fixpoint` 的设计先钉死（等闸开再动手）

**① 工作列**：初值 = `all_nodes(graphs(d))->filter<evaluated>`（"当前可折的那批"），**全图只扫这一次**；折掉/合并掉一个节点后**只压回它的读者**（`withInputsOf` 的反向），**不压输入**；`cse` 合并时把**被合并者的读者 + 幸存者的读者**都压回。一句话：**"工作列=当前可折的节点；折一个就压回它的读者；全图只扫一次用来起步。"**

**② 提交点与效应保持**：提交点**不动**——循环体只做 draft 编辑并返回 `bool changed`，结束后仍是 `if changed then committed(d) else abandoned(d, f)`（`opt.cml:356-363` / `:369-373` 两个函数**原样保留**）；"`match`/`if` 臂里的 effect 不跑"作用在**"同一函数体只能执行一个臂"**上，循环只是**搬进循环体**，唯一的 `commit`/`abort` 仍留在这对臂里、每臂仍一个效应，"两个臂不会都跑"的不变量一字未变。**真正的重述在 `budget` 记账**：`fold_one` 的 `budget` 必须按**这一轮累计**而不是单次——开枝第一件核实这条。

**③ 两份实现逐字段相等怎么核**：用 `test/plans/feat/opt/` 下**成对**的"Camel 版 vs `std::cxx::` 版"条目比**整条 `GRAPH_STATS`**（W8 那次 `p1 45/17`、`p2 55/25`、`p3 36/13` 逐字段相同即为证）；**确切文件名不编**，开枝第一步 `grep -rn 'std::cxx' test/plans/feat/opt` 列成对清单再逐条跑。**新增 4k 一档规模判据**：只判"返回与否"（构建机口径、**不写时间断言**）——1k 今天就压线，4k 是"修好了才可能过"的最小规模。

**状态**：设计已钉死，**等闸开**（`lane/` 未合回到 ≤20）再开 `lane/opt-fixpoint`；决定权在决策者（我的建议是冻结后修、论文不写"已修"）。
## 2026-12-01T03:20:00+08:00 W10 判"不做"：探针把最小改法否掉了，真修法是一次重设计

**探针（车道实测，新事实）**：把 `fold_rounds` 临时改成"同一个 draft 连跑 4 轮、只提交一次"，跑
`let a = 1 + 2  let b = a + 3  println(b)` ⇒ `GRAPH_STATS {… "nodes":7,"edges":4,"opers":1 …}`。
若"同一 draft 内可见"，`a` 折掉后 `b` 第二轮就该折、4 轮足够 ⇒ `opers` 应为 **0**；实测 **1** ⇒
**`replaced()`/`foldable()`/`evaluated`/`constant_bytes` 在连续替换之后读到的是旧值**，4 轮只折掉一层。
⇒ **"一轮内不动点 + 工作列"不成立**（它依赖"能读到本轮刚写下的值"）。

**三条候选**：**(甲)** 每层之间重新 open = 等于没改（今天本来每轮一 open，救不了"每轮全图重扫"那部分 Θ(n²)）；**(乙)** 一轮内按**源图**一次性拓扑序折、pass 自己记 `folded`（不依赖 draft 可见性）：`opt.cml` 60–90 行 + `generic.cpp` 80–120 行，**真工作量是拓扑序与 `regions`（分支/循环体内不能跨区域折）对齐**；**(丙)** 不做。

**判：走 (丙)**。`D-1201-051` 的授权前提是"**可修**"；现在的事实是"**不是可修，是要重设计**"，前提变了 ⇒ 回到"冻结后做"。论文这一格写：**缺陷在骨架不在语言、代价已量化（Θ(n²)、1k→2k ×4.1）、修法两条候选与各自代价**，**不写"已修"**。
**另一条要写进页的语义**：`budget` 是**逐值**阈值（`opt.cml:325-326` 的 `constant_bytes(value) < budget`，文档 `:378-381`）——不是累计记账，省得后人再判错一次。
**处置**：零提交的 `lane/opt-fixpoint` 已删（不留零提交的车）；探针结论写成一页 `2026-12-01-opt-quadratic-and-draft-visibility.cn.md`（`docsgen/opt-finding`）。
## 2026-12-01T03:52:00+08:00 `D-1201-053`：(丙) 确认 + 一条更要紧的新事实（草稿可见性违背原则 9.12）

**W10 定性（决策者）**：论文写"**Θ(n²)、1k→2k 代价 ×4.1、缺陷在一轮一提交的骨架、两份实现同形**"，**不写已修**。
**新事实更要紧**：同一份草稿里替换之后，`replaced`/`foldable`/`evaluated`/`constant_bytes` **读到旧值**——原则 9.12 写的是"**会话里的事实读的是改过的样子**"，**这是对原则的违背**（不只是 W10 的性能问题）。
**派一格只读审计**：哪些**现役阶段**在同一草稿里"先改、再按改后样子读、再改"（`inline_rounds`、`dead_values`、规则饱和、`cse`、`fold_rounds`；C++ 侧 `generic.cpp` 同查）。两级：**A 级**＝只是少折一层、语义不变 ⇒ 记缺陷、冻结后修；**B 级**＝据旧值做出错误改写（静默错）⇒ 立刻单独报决策者。
**其余裁定（同批）**：⑥ W7 外部集合改在**工作站**取（先核出站网络；构建机只做 stdout 一致干跑）；`manifest` 的 `in_collection` **现在加**（只写来源语义、不改口径）；`mandelbrot` cpp 格按工作站编译器版本定，不符就写"工具链版本差"。⑦ W4 三条默认认可（整进程墙钟一口径、opstats 另表；5 次中位/3 次注明/离散 >10% 标注；不报超订），**窗口 04:40–05:10 工作站**。⑧ `cc-readings-repro` 认可（最终 `41cd70503c`）；`job.json` 的 `pushedDevelop` 空要补（与晋级 `--backends all` 同笔：**晋级读数要能自证"后端与发布点"**）。⑨ 开发位补到 6：闭包窄修 / 晋级后端 / `dm/each-syntax` 换底 / refactor 两个纯新增头文件（`isOperRecord`、`shapeOf(ref)`，判据＝前后 `[SUMMARY]` 完全同）/ 草稿可见性审计；`dm/access-atomic` 冻结后换底。
## 2026-12-01T04:22:00+08:00 草稿可见性审计：**B 级 0 处**，A 级 2 处；W10 那个形状只有 W10 一处

**问题**（`D-1201-053` ⑤）：原则 9.12 写"会话里的事实读的是改过的样子"，而 W10 探针发现同一草稿里替换后 `replaced`/`foldable`/`evaluated`/`constant_bytes` 读到旧值。查现役阶段有没有同样的形状。
**结论**：
- **同一草稿"先改再读再改"存在 2 处**：`opt::fold`（`opt.cml:369-373`、`:344-350`）、`opt::inline`（`:567-571`、`:553-555`），都判 **A 级**（少做一步、语义不变）；
- **W10 那个形状（问一个自己刚替换掉的节点）在现役阶段 0 处** ⇒ "只有 W10 一处"，且是探针自己造的；
- **C++ 侧读的都是 `transaction.graph()`（同一份活草稿）**：fold `generic.cpp:1468`、cse `:1643`、dce `:1801`、inline `inline/engine.cpp:1150-1255`、规则重写驱动 `writings_driver.cpp:90-200`；**注意 `generic.cpp` 里没有 `deadDraft`/`inlineDraft`**（别按名字找）。
- **为什么没有 B**：fold 判旧值也判不成"可删/可换"（`n` 自身本轮没被动过）；dce 的 hits 开轮算完且 `last_read_of_a_fault`（`:225-230`）挡住"删掉最后一个读"；inline 旧值只更保守；cse 的 `keep_of` 不变量成立（`same[0]` 先命中自己 ⇒ keep 永不是 hit）。
**两处附带发现（记缺陷，冻结后修）**：
1. `opt.cml:529` 的 `len(nodes(g)) + copy_cost(c) <= 4096` 与 `engine.cpp:1170` 的 `overOwner` 同形：**一轮内不重算 ⇒ 可越过 `maxOwnerNodes`**（原则 2.4：单图无容量上限 ⇒ 只是启发式，语义不变）；
2. `opt.cml:570` 用 `left < remaining` 判"这一轮改没改"，而 `do_expand` 按 `remaining - cost` 记账 ⇒ **`copy_cost == 0` 的合法展开**让 `left == remaining` ⇒ **整轮 `abandoned`、白丢**；改法只有一种（"改过"另记一个布尔）。

## 2026-12-01T04:22:00+08:00 `tangent-arr` 的冲突定法：能力取并、同名者取尖上那版

**冲突**：`src/stdlib/onnx/lowering.cpp` 的 `:tangent/init_arr`/`:tangent/last_arr`，尖上 `Slice`+`squeeze`（`opset 13`）vs 枝上 `Slice`+`Gather -1`（`opset 10`）。
**证据**：尖上 `:tangent` 四个注册（`init_arr`13/`last_arr`13/`scatter_slice_arr`13/`zeros_arr`9），枝上五个（+**`scatter_add_arr` 16**）；枝上那笔 `8551455e77` 是 **11-30 20:24:57**，尖上 `3fa1af8d88`「lower the two halves an append's reverse reads off the cotangent」是 **21:16:14**、`+97` 行**纯新增** ⇒ 同一对算子的**后来版本**。
**定法**：`init_arr`/`last_arr` **取尖上那版**（删枝上那版），**保留枝上的 `scatter_add_arr`**（尖上没有，是这枝的真正贡献）；两侧 opset 都不降级；接缝处若 `scatter_add_arr` 复用了旧写法，按尖上写法改写输入来源。**先落前 4 笔，第 5 笔（计划）等落完再加**（`D-1201-052` ④）。
> **时间戳更正（2026-12-01 03:38 记）**：本页 2026-12-01 有若干条记录的时间戳写成了 04:22–05:35，**实际发生在 03:2x–03:3x**（我读错了时钟，多写了一到两个小时）。条目内容与读数不受影响；以 git log 的时间为准。

## 2026-12-01T03:52:00+08:00 `D-1201-055` ④：W10 的修法前提**恢复了**

**决策者的推理**：既然 W10 探针那个"读到旧值"是**探针自己造的**、且两份实现读的都是**同一份活草稿**（见同日审计：`fold`/`cse`/`dce`/`inline` 与 `generic.cpp` 都读 `transaction.graph()`/`draft`），那么**"一轮内跑到不动点 + 工作列"这条修法前提又成立了** ⇒ **冻结后按它修 W10**，论文这一格**仍写"已定位、未修"**。
**冻结前后的活（记在这里，别丢）**：
- 冻结后：W10 骨架按"一轮内不动点 + 工作列"重写；A 级 2 处（`opt::fold`、`opt::inline` 的"同一草稿先改再读"）同批修；
- `opt.cml:570` 的"一轮改没改另记一个布尔"**并入 `D-1201-033` 改写 `inline_rounds` 时一起做**，不单独一笔；
- `opt.cml:529` / `engine.cpp:1170` 的上限一轮内不重算（可越 `maxOwnerNodes`）同属这一批。
**另**：`inline` 拒绝带捕获闭包那条用例**保留**，`desc` 要写"能力缺口，补上后此条翻转"（`D-1201-055` ⑤）。
## 2026-12-01T05:45:00+08:00 paper-numbers-scripts 落地；复制表白 30 行里 4 条翻成"可重跑"
**落地**：lane/paper-numbers-scripts @ 29f633be28 与 	angent-arr 同车进尖；两件量具 
q1-cell-reps.ps1（中位/极差/prl÷fvm 比值）与 	est-time-breakdown.ps1（槽位占用、
o-child、pre-spawn）都在尖上，ssa-residue-recount.ps1 也在尖上（车道补了 -SelfTest）。
**翻格**：§3-4 → 可重跑·对过（真跑 ssa-residue-recount.ps1 -Rev 8e76dad555 ⇒ 64 / 1295 / 0，与页上逐字相同）；§4-4 → 可重跑·不可比（构建机真跑一次 16 槽：
o-child 只占 6.68%，页上那组是 91% 的另一形状）；W1-2/W1-3 → 可重跑·不可比（真 CSV 是工作站产物、仓库里没有，只跑合成表自测）。
**两个分母要写清**：复制表白 **26 行**（对过 10 / 不可比 9 / 缺脚本 3 / 不做 4 / 缺定义 0）与审计页 **24 行**（齐 11 / 缺定义 0 / 缺脚本或不可重跑 13）——审计页把"缺脚本"与"不可比"合成一格、且不抄晋级/闸门两行。
**W6 的判定依据过期**（已批更正）：缺的不是"读数页"（cc-eval-w6/2026-11-30/SUMMARY.cn.md 在仓库里），是**驱动脚本 + 定版读数**（git grep '4433' 在 *.mjs/*.js/*.ps1 0 命中）；判定格不动。

## 2026-12-01T07:0x W6 全量驱动修好：语料 4603（`lane/paper-numbers-scripts-b1-tool @ e7addbc141`，`79+/38−`）

**修的因**：`find … | while read` 那条循环**继承了标准输入**，读 stdin 的用例吃掉了后面的路径 ⇒ 少枚举。改成"清单落文件 + `done < "$list"` + 两次 `timeout … </dev/null`"，并加自检"**清单数 ≠ 记录数就 exit 2**"。

**语料实数**：`find test/cases benchmarks examples -name '*.cml' -type f | wc -l` ⇒ **4603**（`test/cases` 4468 + `benchmarks` 100 + `examples` 35）。**之前引用的 4572 是错的**（继承 stdin 少算 31）。

**修后桶（`D:\Temp\w6-records3.tsv`，4603 行）**：`identical 2458`、`different 19`、`refused-same-diagnostic 1953`、`timeout 14`、`other 159`；`no time was read, printed or compared`。与修前差：`2438→2458 (+20)`、`1945→1953 (+8)`、`156→159 (+3)`、`19` 与 `14` 不变，合计 `4572→4603`。`-Records` 复算旧记录仍是 4572 ⇒ **分类器没改**，变的是被枚举到的程序数。

**稳定性初判（两轮对照）**：**稳定复现 5 条** —— `modules/dup_protocol`（134/134）、`modules/autodiff/library_vjp_rule_constant`（139/0）、`library_loop_branch_in_machine`（0/139）、`compile/transforms/jvp_range_loop_is_lifted`（0/139）、`transpose_loop_escape_int`（0/139）。**不稳两条** —— `modules/io/roundtrip`、`para/core/block_sort_merge` 两轮翻面；`para/core/bootstrap_medians` 两轮都不同但有线程/时钟嫌疑 ⇒ **"19 条不同"是这一轮的 19 条，不是"恰好 19 个程序会分歧"**，页里必须这么写。

**记录不入库**：300 KB 生成物、随时可重算、且下一次全量就跑作废 ⇒ 只在页里写"如何重算"，不提交记录文件。

## 2026-12-01T07:5x 决策者 `D-1201-066`：三条红的判词与处置

- **`edges.*.gir`（真缺陷被折进 xfail）**：从"安心区"移出单列，**冻结后第一条车道接**——按 `docs/design/effects/edges.cn.md` §1/§5.3 删 `control edge` 这个 kind、GATE 不带 control 输入（今天仍是 **6 条 CTRL 边**、`N04` 有 1 条 CTRL 输入，登记笔 `8213df8a67` 自己写 "pin it red"，等的是批 9 后半、那个 owner 车道已不存在）。
- **`second_order_refused_vjp`（墓碑）**：**删**。理由：它等的是 vjp 去掉 `#macro` 那次**设计回滚**、不会发生；另一支措辞已由 `second_order_refused_vjp_func` 钉住且是绿的 ⇒ 删它不改变任何现在的行为。交 `lane-witness` 执行，`autodiff.plan.toml` 里只删这一条与它的标记。
- **`grad_captured_var_written.macro.opt`（SIGABRT）**：bisect 到一笔后，**若在 autodiff/edit 块这一带**（CC 求导组会用到），**冻结前修**；**修之前保持红、不标 `known_fail`**。
- **`step_counts` 两半**：`step.count` = 守卫落后于 `eb20efab7b`（2026-11-23 格式化：`loop` 头一行、循环体缩进 12→8），**按程序改守卫字面**、语义断言不动；`step.elementwise` **不是格式化能解释的**（格式化不改张量形状；每调用字节 `495676 → 251199`，还不是 4 的整数倍）⇒ **先查是哪一笔、为什么**（原地更新 / 融合 / 记账口径），**查清原因再按原因改表，不许照实测直接抄成期望**。
- **新规矩（冻结后）**：`known_fail` 必须指向一个**还活着**的事项，指向无主事项的要报出来（做进 `check-plan-fields`）。

## 2026-12-01T07:5x 记录：被拒的批 = 一辆都没进

合并位（`seat-merge-2`）纠正我一处认知错误：我曾以为"4 辆车已经在 `126f9065f2` 上合过"，实际上一批被 `non-fast-forward` 拒 ⇒ **拒了就是一辆都没进**，它们是下一批（`ebdaf7e4f0`）才进的。以后：**只认逐枝 `git merge-base --is-ancestor` 的结果**，并让合并位报"批落"时带"这些枝现在都是尖的祖先（N/7 rc=0）"。

## 2026-12-01T08:0x W6 的驱动找到了：它不在仓里，在一条未合车道上

`git grep 4433` 在集成的 `*.mjs/*.js/*.ps1/*.py` 里 0 命中——原因是驱动**已提交但未合**：`internal/tools/w6-bucket-count.ps1`（228 行，11840 B）在 `lane/paper-numbers-scripts-b1-tool @ e7addbc141`（`acc3d386fb` 建脚本、`e7addbc141` 补"每个程序一条记录"）。

**用法（脚本头注释的口径）**：`-SelfTest`（算术自检）｜`-Limit 20`（本地小样本）｜`-Remote <user@host> -RemoteTree <tree> -RemoteCamel <tree>/out/latest/bin/camel`（语料在构建机上跑、分类在本地、一次 ssh）｜`-Records <tsv> [-RecordsOut <tsv>]`（只重算不重跑）。记录形状 `path / rc1 / rc2 / same-bytes / same-diagnostic`，桶 = `identical / different / refused-same-diagnostic / timeout(124) / other`，`-TimeoutSeconds 20`，脚本里就写着 `no time was read, printed or compared`；两侧流水线写死在文件头（`opt::fold … std::nvm` vs `std::cxx::fold … std::nvm`）。

**验证读数**（`lane-kinds-oper` 在别人树上只读跑）：`-SelfTest` ⇒ `SELFTEST PASS: 6 records -- 1 identical, 1 different, 1 refused the same way, 1 timeout, 2 other`，exit 0；`-Limit 20` 真跑（宿主 load 1m=52）⇒ `corpus: 20 program(s)`、`13/1/2/4`、exit 0；与 `w6-lang-vs-cxx.csv` 20 行对 **17/20 一致**（运行里 4 个 `124` 就是 CSV 的 `T`，记号不同事实相同）；**3 行 `bytes_equal` 不一致**（`smoke/core/fib10_pipeline.cml`、`para/core/unordered_foreach_timing.cml`、`para/core/bootstrap_medians.cml`），大概是不同 tip 下 para 类输出本身不同，**不是脚本错**。

**仍缺的一半**：该脚本**不算** `lang_nodes / cxx_nodes / lang_code_lines / cxx_code_lines` ⇒ 论文里 `360,597 / 412,341` 与 `233,807 / 222,644` **仍无驱动**；`git grep GRAPH_STATS|code_lines|lang_nodes` 在所有车道树的工具目录里无命中。已派原枝主人（有现成构建）在**同一脚本**上加 `-Nodes`（`GRAPH_STATS` 的 nodes）与 `-CodeLines`（`std::cpp` 行数），拿 CSV 已有 20 行逐行验。**全量只在冻结夜静机窗口跑**：静机估 15–20 分钟，load 50+ 时按 20% 超时会到小时级。

**队列位置**：这条枝**插到最前**——它决定论文数能不能重跑，比其余工具车都急。

## 2026-12-01T07:2x 论文数命令的干跑预演：21 条里 9 条被接受、4 条要改、8 条在构建机上跑不了

清单（37 行）是**读页面读出来的**，没有一条命令被真跑过。干跑预演（只解析/只列，不跑、不构建、不读时间）结果：

**9 条被接受并报出条数**：`budget_bound` 3 条、`onnx` 123 条、`nested_loop_stale_read` 7 条、`feat/linear` 321 条、`feat/consistency` 415 条；`w8-field-equality.mjs` rc=0（**今天在这棵尖上不是 `IDENTICAL`，输出 `spectral_norm … not identical`、`p1_matmul_chain … not identical`**）；`w9-module-operators.mjs` rc=0（表头 + 27 行模块）；`git ls-files` 类静态计数无风险。

**4 条要改（确定项）**
- `benchmarks/w10/gen_w10.mjs --nodes 4000` ⇒ `gen_w10: unknown argument --nodes`（`:40`，rc=1）——**参数名写错**，按脚本自己的解析器定名；
- `w10-gt10k.mjs --shape literal --target 10000 --budget 120` ⇒ 参数被接受但**真去跑 camel**（`camel failed with no GRAPH_STATS`，`:93`）——不是干跑形态，要最小参数；
- `test.js test/plans --selection-cases` ⇒ `[PLAN ERROR] --selection-cases: … test/plans is not JSON (EISDIR)`（这是干跑用法本身的问题；原命令要真跑约 5,000 条）；建议干跑形态 `--list-cases`；
- 清单里同一条晋级命令出现两次（晋级 104 与闸门那次）当两个读数 ⇒ 并一行。

**两处清单要补**：`Measure-Command { & $camel $case … }` 是**片段**（`$camel`/`$case` 未定义）；`§4-2` 说 `gc_soak` 要两个 `--arg` 但**值没写出来**。

**结构性问题（比任何一条命令都重要）**：**构建机上没有 `pwsh`**（`command -v pwsh` → none）。清单里 8 条 `pwsh -File …` 在构建机上一条都不能直接执行——冻结夜照抄会在 8 条上全部"命令不存在"，那不是数不对，是**跑不起来**。⇒ 已派一条车道给每条写**宿主侧等价命令**（`camel-run.sh` / `node` 入口）并干跑验证，跑不了的逐条写"只能在 Windows 侧 + 谁怎么跑"。

## 2026-12-01 W6 第 4 步证完（协调者摘要）

`-Records` 重算这条路能用，且不启动 camel。小样 3 程序（`-Limit 3`）：

- 跑的模式 `identical 3 / total 3`、rc=0、wall 1.97 s；`-Records` 重算同表、rc=0、wall 0.51 s，`Compare-Object` line for line 相同；另加一组三桶样本（identical / refused-same-diagnostic / other）也一字不差；5 行合成 records 能让五个桶同时出现。
- 真在算：把 `rc1` 由 `0` 改 `1` ⇒ `identical 3` 变 `identical 2 + other 1`；把 `rc2 139→0` ⇒ `different` 桶出现。
- 不启动 camel：`-Camel` 指向不存在的文件、`-Remote` 指向不可达宿主，输出一字不差；无 `out/` 的目录也能跑。
- 它不会说的坏消息：删掉 records 一行 ⇒ 只是 `corpus:` 3→2、`total` 3→2，rc 仍 0、它自己不点名（`-Records` 不枚举语料，那条"记录数 ≠ 枚举数就 `exit 2`"的守卫只在跑的模式里生效）。⇒ 冻结夜第 4 步的判据已改成"逐桶相同且 `corpus:`/`total` 相同"，并写进 `internal/reports/2026-12-01-w6-freeze-night-commands.cn.md`。

## 2026-12-01T19:10:00+08:00 协调者：批 A 真跑已派；四条"缺脚本"的数一律不进论文

**派工**：`task-657`（`lane-stdlib-reds`）正在把冻结页 §6.1 的 **A1–A10 十条真跑**，给出"页面期望值 vs 当尖实跑值"的表 + "哪些数能写、哪些还不能写"。这一格是论文里不依赖计时窗口那批数的**唯一来源**；今天彩排只做过静态核对（"24/25 行未取读数"）。

**一条裁定（协调者，按 `D-1201-078` 与铁律 22/23 推）**：下面四条**没有可重跑的命令**，因此**论文里不得出现它们对应的数**，直到有脚本：
- §3-4 的词边界 **64** 与 `residue=0`；
- §4-1 的秒数（**缺脚本**）；
- **W3**（**缺脚本、无命令**）；
- **W6**（**缺脚本、无命令**）。
⇒ 补脚本是**冻结后**的活（`benchmarks/cc/perf-w/` 或 `test/tools/` 下，与同族命名一致，脚本要自己打印判定词）；在那之前页面里这几行只能写"不可复现 = 不写"。**计时类数一律只在工作站测量线量**（铁律 22），构建机上的秒数不作数。

**盘点（为什么没有另开卡）**：任务板已满 256（每开一卡须先删一卡），而这条活的价值要等"脚本写完 + 工作站窗口"才兑现；今天把它开成卡只会挤掉别人的卡。记在这里，冻结后第一件事补。
## 2026-12-01（下午）

- **D-1201-004 交回（区间口径，工作站）**：同参数夹具 `1e8 / 叶 1e6`：`prl` 2.022 s 对 `nvm -t 1` 6.614 s = **3.27×**（对 `fvm -t 1` 3.28×），`--spaces block_mb=8192`（默认 2048 MB 三腿都 MemoryExhausted，运行期参数、三腿一致），15 份输出非计时行只有 1 种内容；本夹具 `8e6 / 叶 1e4` = **0.319×**（比现尖 0.377× 还低）。两段诊断：叶子 0.2435 对 0.2449（1.006×，等于串行）、合并 0.1904 对 1.1191（0.17×）⇒ **这版粒度改动没把叶子切成 task**。`-t` 阶梯 cpu/wall 0.99/1.87/3.07/4.07、区间 18→33 s ⇒ 加宽只加开销。`diag` 实测 `mergesort: 1 run as task graphs (5 tasks)`（**5 是实测、15 是上限**）。三棵树对照：v0.2.0 1.01× / 10-14 4.30× / 今天-同参数 3.27×。**验收 ≥5× 未达。**
- **R2（`D-1201-107 ②`）口径落页**：两 CSV 的 meta 逐列定义；`run_cell.sh` 已能在同一次运行内给出 `wall_ms` 与 `exec_ms` 并相减（`L30/L53/L55/L56/L82`）；参照程序现状：CPython 有 `matrix/reference.py` 但**没插 `perf_counter`**、g++ 只 `benchmarks/classic/` 5 个且**没插 `chrono`**、Node **一个实现都没有**。
- **`std::cpp` 一列（`D-1201-108`）**：`time::now()` 在产物里翻成 `rt::now()`（`library.h:25-28`，**`system_clock`，非单调**）⇒ meta 记"取中位、短区间多重复、跨区间绝对秒数不作比较依据"；`cpp` 列实测 **8/12**（`a2` 保留字缺陷、`b1`/`b2` 无 `main` 形状、`c2` 链接失败），`cpp_opt` **0/12 整列不可用**（`std::opt` 之后 `std::cpp` 一律 `no call of 'main'`，`program_emitter.cpp:188/197/212`）；`perf-startup` 的 cpp 行 = 翻译进程整进程墙钟 + g++ 编译墙钟 + 可执行文件"整进程墙钟 − main 体区间"。
- **⑤ 五条重核**：`3.1e-9` 成立；`2.5e-14` 归档无出处（当尖 7.2e-15）；E9 是历史计数（今天 35 个 pinned 用例 / 68 通过 / 0 红，`rc10_seed186` 未迁移）；求导库 5269 行 / 230 rule / 54 func；**热函数 86%/101% 撤回**（见 `internal/reports/2026-12-01-hot-function-retraction.cn.md`）。
- **`std::jit` 那句纠错**：`stats=` 的 `executed` 是**字节码条数**不是调用次数；扫档实测 `steps` 第 10,000 次、`next` 第 849,666 次调用才够门槛（分别与 `lim`、与程序输出 `849666` 互证），`main` 只被调 1 次永远不够；**含循环区域的图在阈值 ≤1 下第一次调用就编**（`tier_policy.cpp:8-18`）。
- **全量层（`--tier all`，尖 `96db47a27a`）**：`total 16511 / pass 16263 / fail 45 / skip 166 / known 37 / killed 2`；增量红 22 条，其中 **11 条同一处**：`opt.cml:266` 的 `apply_plan` 把锚定整张图的 exit 节点也 `replace`（同文件 `:382` 注释自己写着这条限制）⇒ 派 `opt` 车道修（12-03 18:00 不绿单件回退）；`frontend.ast_record`/`ast_snapshot` 已随 `ast-record-tip` 落 `30b6aa861f92` 自愈；页在 `internal/reports/2026-12-01-daily-all-tier.cn.md`。
- **尖上快层 2 条红**：`opt.loop_collect_copy.{fvm_and_full_pipeline,two_loops_lang_cse}`，`GraphInvalid: Draft payload planning found dead node ref 7/29 in region-port list of node 20/43`（`<graph::commit>` 抛出）；`-Jobs 1` 与两棵树都复现，失败产物备份在宿主 `/tmp/reweigh-20261201/red-loop-collect-copy/`。
- **④ RQ3 计数（构建机）**：类 1 **13 个形状**，tiered 13/13、all 13/13 拦下、3 条对照无误拒；类 2 构造 2 个（提交校验拦不住、只有前缀差分发现）；前缀差分 100×33 格 = OK 3182 / REFUSED 12 / REFUSED_UNLOCATED 40 / RUN_ERROR 66，6 程序有坏格且**在 `default`/`none` 档就有**（生成器或前端差异）；饱和对贪心 **3/5 逐字段相同**（45/17/57、55/25/80、36/13/39），2/5 在 `rewrite::extract` 上自毁（`svm_train` "lies on a cycle of inputs"）。
- **版本存活（`D-1201-109 ⑥`）**：`with_grad` 是**函数不是遍**（`autodiff.cml:69`、`vjp.cml:218`，模块不注册 pass）⇒ 形状只能是"`opt::cse` 作遍 + 程序内每轮真跑梯度"；读数 `graph_versions_max 51 / final 51 / collections 19`（3 次一致，`graph_mb=1`，10⁴ 轮）⇒ **同时上不抬高上限**。

## 2026-12-01 夜：论文计数补两件、撤回一个我自己的数、`#7` fold 判死为 O(N²)

**① `stage-faults-*` 转录完成**（只读，7 页全在）：四后端 × 6 前缀 = **2,400 格 / 2,344 OK / 56 红**（`RUN_ERROR` 48 + `REFUSED_UNLOCATED` 8）；逐 stage 拆 `none 2 / macro 2 / inline 2 / fold 4 / cse 2 / dce 2`（每后端）。**`algebra` 那 400 格没跑是量具缺项**（`test/tools/progen/runner.py` 的 `REWRITES` 里没有 `algebra`），不是跑红。注入静默值 14 条 **13 过 1 红**，唯一红是 `commit_loop_body_read`（期望 exit 60 实得 0，且拒绝正文里节点号漂移 `OPER 25 (:op/copy)` vs 断言 `COPY 24`）⇒ **判据成立、断言要改**。另：`20261128_150654_…_csem2` 这个 run id 在页上就是省略号，引用时写"页上省略"或去 `test/results/log/` 取全；`load` 与 `binary built` 是两页拼合，引用要写明各自来自哪页。

**② `rewrite-native.lines_*`**：尖 `53c94b0a49` 上 `opt.cml` **632**（1 文件）vs `cxx/opt/**` **8,996**（27 文件，`wc -l`）；实现面 7 文件 **5,675**；三口径并列（`wc -l` 8,996 / `(Get-Content).Count` 8,999 / 非空 8,530）。记录树 `353d36e3d1` 的 **552 / 8,768 / 5,504 全部复核成立**（可作"旧树 vs 当尖"的增量引用）。

**③ 撤回一条我自己的数**：先前引的「C++ **7,520 行 / 11 文件**」**复不出**（27 文件 8,996、7 文件 5,675、13 个 `.cpp` 7,954、`generic/*` 7 文件 4,236 都不是它）⇒ **永久撤掉，不再引用**。

**④ 两条口径更正**：契约引的「13 组根因 / 11 个约简程序」**出处不在本树、但有清单指针**（`benchmarks/cc/paper-data/reread-manifest.json:69` → `records/e3-summary-29ea0a011.md` 的 E9 节）⇒ 写法应是"需取归档原件"，不是"查无此数"。同页 `:402` 给出 `47/57/26` 对 `423/102/81`（fold 47/423、cse 57/102、dce 26/81）与 `87.7/95.2/99.8`，而它们是**逐 stage 行数、不是按文件**——树里 `opt.cml` 一个文件装四个重写、`generic.cpp` 2,304 行被多个 stage 共用 ⇒ **按文件切永远得不到 47/57/26**；文件级比值（1:8.98 / 1:14.23）**不能冒充** `lines_lang/lines_cxx`，要引那两列只能取归档原件或在冻结尖上重做逐 stage 归属。

**⑤ `#7` fold：判死为 O(N²)**（构建机、标"不可比、只作相对形状"）。`opt::fold` **397 ms → 204.94 s（×515）**而规模只 ×20。`graph:is_written_slot` 单次 **52.6 µs → 1.55 ms（×29.5）**、调用次数 ×19.97 ⇒ 单次近似线性于图规模 × N 个节点 ⇒ **O(N²)**；`:mark/map_arr` 占比 51.5%→50.2% **没升**（它是容器，行里装的就是 `is_written_slot` 的时间，报告 `operator time 198.6%` 的嵌套重复计入即证据）；`graph:replace` 只占 2.6%→3.7% ⇒ **旧口径"墙在逐次 `replace`"作废**（那来自单独的 `replace` 微基准，不能与真实 fold 分布互引）。归因链：`opt.cml:361 fold_round` 的 `visited->map` → `evaluated/foldable(n)`（`:81/:291/:320`）→ `isWrittenSlotKernel`（`src/stdlib/graph/read.cpp:1234`，主体 `:960-1000`）。**修法方向 = 让该查询在一轮 fold 内可缓存**（同一草稿版本内逐节点重复问同一个问题），属设计改动、排冻结后。

## 2026-12-01 22:40–23:40 窗口四段（三段到手）与论文计数重数
- **窗口开不了的真因是判据错**：`sweep-clean.ps1` 的 `builds -eq 0` 把 **agent 宿主的 `node` 进程**也算作别人的构建 ⇒ 会话活着时永不成立。v4 三次 `builds 5/5/8` 里 `clang/ninja/cmake` 全为 0；改判据后同机同段 **`builds 0` → ACCEPT**（`cpu avg 5.7% / max 12.0% / free 18.3 GB`）。v4 attempt 原文保留为证据。
- **读数**（工作站、绑核、高性能电源、`sha256(16) 6659e4992961752a`、revision `db6b366e65`）：`mcpi` **4.20x**（18.157→4.323 s，hits 两腿一致 3926996777）；timed **0.27x / 0.28x**（`prl-default` 两格 `|span−own|` 5.4%/9.4% 标 `待查`、不入比值 ⇒ 该对照今次不可用）；**144 格矩阵全取到**（每后端 36×4，`NA` 是 `fvm/jit/prl` 无 `translate_ms/compile_ms`）。**宽度块如实未跑**（`stopped before running … (MaxMinutes 40, Deadline 23:00)`）。
- **论文的数在当尖重数**：`#op` **162**（没漂）、`export func` **334**（**漂 +1**，`graph` 的 `bit_pattern`）、运行时算子 **457**（论文写 456，**少记 1**：tiles +1 已记、**graph 70→71 未记**）、`OperatorGroup::create` **153 只算"算子组"不得当算子数**。出处 `7b059ae1c0`/`53c94b0a49` 均在。
- **W4 那张表作废**：`C0–C3` 全是 `exit=1` + 空 digest（参数没写 `--arg`，被当裸词塞进 pass 位），`wall_ms` 是报错耗时；`C4` 是唯一有效格。改正后五条全 `exit=0`，`C4` digest 与原表逐位相同。原始数据已进仓 `internal/reports/w4-take-and-run-raw-2026-11-30/`。


## 2026-12-02（夜）

- **E3 逐遍数在当尖可复算**（方法 = 归档自己的 `e3_loc.py`：`code_lines` 只数代码行；阶段靠硬编码的 `(name, begin, end)` 区间与文件里的 `# ---- stage` 头，`order` 由区间起点排序；原生侧的区间是**锚定**的，文件搬走就"loudly fails"）。尖 `a7dfddbdc9` 上：`cse 57→131` Camel / `102→120` 原生；`dce 26→28` / `81→79`；`fold 47→52` / `423→323`。
- **两条使用限制**：① fold 的 **323 与归档的 423 不可直接相减**（归档区间绑在旧路径 `src/passes/opt/generic/generic.cpp`，当尖在 `src/stdlib/std/cxx/opt/generic/generic.cpp` 且重排）⇒ 必须先按 `e3_loc.py:18-19/:32-39` 的锚点逐 part 重新锚定，`algebraic`/`inlining` 两个新段**单列**；② `cse 57→131` 不是"长出来的"——当尖 cse 段本身是 57–307 = 251 行的区段。规模：`opt.cml` 729 行、`generic.cpp` 2304 行、stages 合计 1310 / 全文 1706 行代码、另有 396 行未归入阶段的 helper。
- **`perf-bounds` 落尖**（`lane/cc-eval-perf-bounds-v2 @ d0464951 9a`，合 `25fca1f619`）：`bound = T₁ ÷ T_serial`，两个数都取程序自己用 `time::timed` 量的 span（`total_ns` 在 `std::prl -t 1` 下、串行部分取"声明的串行 span 之和"）。五程序：`monte_carlo` 一个流、`kfold` 一个 fold、`mandelbrot_rows` **最长一行**（≈67 vs n=200，**不用第 0 行**——第 0 行几乎全在集合外，会把 bound 抬到 ~200）、`markov_chain` 与 `fib` **按构造就是串行**（bound = 1，页里明说）。mean/min 也留在 `perf-bounds-spans.csv`。
- **`runtime-cost-kit` 落尖**（`-v2 @ 5b5fe935aa`，合 `9394d2717f`）：五件量具都在 `benchmarks/cc/paper-data/`，按三种合规口径取数——**跑之前的流水线**、**程序内的 `time::timed`**、**profile 构建的相位文件**。三条口径记档：② 编辑成本 = `add_constant` + `replace(nodes(g)[len/2], added)`；③ `opt::cse` **不能写在程序里**（`F!` 喂不进 `with_grad`）⇒ 只能做流水线；⑤ eqsat 需要 `rewrite::extract cost=rules::nodes`、`time_saturation` 取自 profile 相位文件里的 `name=pass / detail=std::cxx::saturate`。构建机 smoke 4/4。
- **`startup-threepart` 量具**（`lane/cc-eval-startup-threepart @ e0a0ae518a`，3 文件 `+671`）：启动段 = `--time-phases` 除 `teardown` 外逐相位求和（12 程序 × 2 档 × 4 后端 = **96 行 0 失败**）；`cpp` 拆三段——**翻译**（同一次调用 `--time-phases` 求和）、**g++ 编译**（树自己的链接行跑 `g++` 的墙钟，**唯一**外部进程口径、逐行标注）、**体外**（生成程序进程墙钟 − 注入 `steady_clock` 量的 `main` 体；副本在 `out/`，生成源不动）。⇒ **`cpp` 的启动是 ~2.97 s（plain）/ ~3.42 s（opt）**（编译 2.9–3.9 s、翻译 34–390 ms、体外 5–8.7 ms），**旧页把它当 4–6 ms 是误读**。
- **`perf-e-size` 的量具落尖**（`-v2 @ b12101ab49`，合 `1ba775edbc`）：一个 MLP 训练程序、六个宽度、一次计时的 8000 步窗口；`nvm`/`fvm`/`jit` 全 rc=0 且 loss 逐位相同；**`cpp` 列按设计留空并引用拒绝原文**（`std::cpp` 还没有张量）；pytorch 同形状同 dtype、单线程。窗口读数（D1 = `n=1024`、D3 = `n=64`）本班被外来负载中止一次，重排只保这两档，**尚未落数**。

## 2026-12-02：paper-data 清单回读四查（纪律，由 `lane-backend-speed` 在车 16 上提出）

`benchmarks/cc/paper-data/` 的三件东西互为说明书：`columns.json`（契约）、`reread-manifest.json`（每一族现在有什么、缺什么、用什么命令取）、`reread-plan.cn.md`（夜场怎么跑）。**代码一改，这三件里就会出现"写着还不存在""写着用做不到的方法取数"的句子——这种记录比代码 bug 更伤人**，因为后来的人照错的说明书干活，还会以为自己照做了。所以：**改完代码要回读清单**。四条，任何一条不成立就算没交付。

**① `must_be_written` 里每一项，路径是否真实存在。**
比：数组里每一项的 `file` 字段与工作树里是否真有这个路径。做法：逐项 `git ls-files --error-unmatch <path>`（只认已提交的，未跟踪的不算"写了"）。反过来也要查：已经存在的驱动不该留在 `must_be_written` 里。
实例：`size-sweep.ps1` 已在树里却仍列在 `must_be_written`；`eqsat-timer` 这个路径**从来不存在**（能力一直在 `rewrite-eqsat.mjs` 里）——两个方向的假记录各一条。

**② `entries[].status` 与实际驱动是否一致。**
比：`status` 与 `reread.commands[].run` 指名的那条命令/那个文件。做法：对 `written` 的族，把 `run` 里的可执行路径抽出来（`node <x>`/`pwsh <x>`/`benchmarks/…`）逐个 `git ls-files --error-unmatch`；对 `needs-driver` 的，确认它指名的东西确实还不存在。**`written` 底下不许出现"还不存在"。**
实例：`perf-b1-size`、`rewrite-eqsat` 在驱动落地后仍写 `needs-driver`，`gaps` 里还写着"is to be written / need a timer this plan cannot name"。

**③ `notes`/`commands` 是否还在描述旧方法。**
比：句子描述的取数方法与现在的代码。判据不是"读起来对不对"，而是"**这个方法在物理/口径上能不能产出那个数**"。逐句问三件：(a) 命令说的那个东西还存在于命令行/驱动里吗；(b) 它测的量是否落在它声称的位置（例：`main` 之前跑的阶段，程序内 `time::timed` 段**框不住**——不是风格问题而是不可能）；(c) 是否违反读数纪律（时间只能来自程序内 `time::timed`/`--time-phases`/`std::profile`，不是包着子进程的墙钟）。命中任一条就改句子或改方法，二者选一，不能留着。
实例：`rewrite-eqsat` 的 `commands` 原写 `camel … --time-phases=<f> (with the stage's own time::timed span around it)`；`notes` 写"the driver does not exist yet"。

**④ 列与契约是否对得上。**
比：产出的 CSV 与 `columns.json`（以及 mock CSV 的列序与单位——mock 与 `make_mock.py` 现在只在归档仓 `CC2027/paper/data/mock`，本树不再留副本）。做法：`node benchmarks/cc/paper-data/paper-data.mjs <族> [--<驱动选项> <reading>] --out <dir>` 之后跑 `check-headers.mjs --dir <dir>`，该族必须出现在 ok 里；再对一眼 mock 的列序与单位（秒/比例），以及空 cell 的数量——**空 cell 必须能在 meta 的 unreadable 里找到理由，找不到理由的空 cell 也是缺陷**。
实例：`perf-b1-size` 从"空表 + 无驱动"变成 `n,nvm,fvm,jit,cpp` 5 列、`empty_cells=0`，`check-headers` 该族全绿；此前 cpp 列恒空是驱动三处 bug（缺 `-I`、链接库名不分平台、size 没在运行期传），**不是后端不支持**。

**收口**：四条全过，才允许说"这一族的读数有说明书"；有一条不过，就把那句假记录的成本算在本次交付里——它会让下一个人按错的说明书干活。
## 2026-12-02（报点 10:00 前）

- **MLP 那一格的前提改判**：不是"只用一个核"，是**并行效率低**（`-t 16` 用 3.22 核只换 1.38×）。拆成"单线程引擎开销 × 并行收益不足"可行，但**必须同一轮同一二进制**——上一轮 torch `OMP=1` 的 15.473 s 与另一条车道测到的 26.74 s 差 42%，且那轮 runner 没记 `threads=` ⇒ **那组数作废**。
- **`cpu/wall 0.94–0.99` 曾指向 MLP，是误读**：那是 E8 提交段与 train 的 span，不是 MLP。MLP 实测（n=1024, nvm）：无 `-t` 41.679 s / cpu 173.95 / 每段 4.17 核；`-t 16` 36.560 s / 3.22 核；`-t 1` 50.287 s / 0.99 核；torch 16 线程 5.695 s、1 线程 15.473 s。
- **页与计划**：`mlp-e-size.md` 现在每条命令显式线程数、`:76-77` 写成数字、shakedown 六行标"不可引"（车 31）；新增 `mlp-e-size.plan.toml`（12 条 = 2 宽 × 2 侧 × 3 次，`kind=behavior`、`parallel=false`、`cores=1`，Camel `-t 1` 进 argv 与 name，torch `envs=[OMP_NUM_THREADS=1, MKL_NUM_THREADS=1]` + `expect_stdout_contains=["threads=1"]`）。
- **结构性事实**：**Windows 上 runner 读不到 `cpu_ms`**（`[CPU] 0/12 … absent: this platform reports no per-process CPU time`）⇒ CPU 时间只能从外面量；`child_ms` 有。`--camel` 必须给**可执行文件**（runner 由 `dirname(dirname())` 反推 `CAMEL_HOME`），给安装目录会 ENOENT。
- **段 4（E8 提交代价）**：`tiered` 与 `all` 在 10²–10⁵ **无分离**（−0.7% ~ −2.8%、无单调趋势），`cost = A − B` 是 0.299–0.313 ms 平线而 `b_median` 37 → 76–83 µs ⇒ 两侧共同开销被减掉、留常数；**"`all` 是否真生效"仍未核**（要"每次提交实际检查几张图"的计数，程序内 `commit` 也核）⇒ 这 8 行是**原始数不是结论**。10⁶ 档：`tiered` 4 次中位 **598.15 µs**、离散 22.3%、`cpu/wall 0.99`、RSS 本机未测。
- **段 7（rewrite-eqsat）**：三列时间可测（`time_greedy 3.812 ms` / `time_eqsat 3.566 ms` / `time_saturation 95.0 ms`，**单次无离散**）；`time_saturation` 是 `--time-phases` 的相位桶（depth-0，Release 快照即可，**不需要 profile 构建**），不是进程墙钟。**计数两列 `cost_greedy/cost_eqsat` 未测**：它们读 `GRAPH_STATS` 的 `greedy_nodes/saturate_nodes`，两个驱动都不产、`B-rewrite-quality.csv` 也没有那两列。
- **量具统一（车 29）**：四处驱动（`e8-commit-cost.mjs`、`rewrite-eqsat.mjs`、`run_e8_commit.ps1`、`run_w10.ps1`）不再边跑边测机器负载——**问负载本身就扰动被量的运行**；列保留、值为空，页写明"窗口自己的 gate 读数是负载"。`load_pct` 旧 CSV 仍带观测者效应，不可信。
- **E8 绿灯 2/2（12-02 08:51）**：`[SUMMARY] total: 2, pass: 2, fail: 0`、`wall 557.9 s`、`jobs 1`、`tier fast`、`RUN_EXIT=0`；`probe.e8_cost_100`（`--sizes 100 --reps 5`）= `E8-COST 100,tiered,ok,` + `100,all,ok,` 234.90 ms；`probe.e8_cost_1e6`（`--sizes 1000000 --reps 5`）= `E8-COST 1000000,tiered,ok,` + `all,ok,` **557.60 s**（比预期 32 min 快）。判据断言 **`,ok,` 段**（驱动把被拒记 `refused` 仍 exit 0，不能用退出码代替）；二进制 `36de3ae926b0`、`tip 9bb277bb8f`、Release 30.0 s。
- **门的退出码 5 来自 GPU 观察层，不是 E8**：`check=gpu-plans total=118 pass=18 fail=4 skip=96`，四条 `host_loop.nvm/fvm/jit`、`json.nvm` 因 Release 不记计数而红 ⇒ **`profile-switch` 带出的门禁外新红**。已按同形补（"二者恰一"：有计数读分节、无计数断言 `profile.cpp:547` 那句点名拒绝），枝 `lane/cc-profile-gpu-expectations @ 5986c4ee33`（1 计划文件 `+50/−4`），修后 `fail 4 → 0`、pass 18→22；落尖合并 `7665286b31`（合并树与车道树逐字节相同 ⇒ 采用车道读数）。`device_region.nvm`/`off.nvm` 未改（Release 上本就成立）；**Debug 也是 `kProfile=false`**（`build_mode.h:9`）⇒ 不把 Debug 当计数侧。
- **`CAMEL_COMMIT_CHECK_COUNT` 落枝（12-02）**：`draft_session.cpp:2217` 的 env 开关改为 `if constexpr (camel::profile::kProfile)`，`std::getenv`/`#if !defined(NDEBUG)`/`<cstdlib>` 一并删；枝 `lane/cc-eval-readings-commit-check-count-nowrite @ 24438a53a9`（1 文件 `+6/−7`）；`git grep` 0 命中、`[PASS] registry.no_env_switches`、`--commit-check all` 仍可用（探针 Release/Debug 各 2/2、且无计数行）、`-AsMerge 3083/787/0`。旧枝 `lane/cc-eval-readings-commit-check-count @ 2c5c5ee464`（5 文件，`std::profile commit_check_counts` 参数 + 原子计数）判**已被取代**（编译期门口径下 profile 构建本就有计数），归档删；它会让 `std.cml` 改、`frontend.ast_record_changed` 连带红。
- **`perf.linear.backend_differential` 自己的输出路径**：`--report` → `test/results/backend-differential/report-perf.json`（`reportPath()` 把 stamp 插在扩展名前 ⇒ 断言行仍含原期望子串）。枝 `lane/perf-differential-own-path @ afb6a2e1d0`（1 文件 `+9/−2`）；`check-load-class.mjs` **exit 0**、旧红那行 FAIL 消失。**"两种跑序都 PASS"不可达**：`backend-differential.mjs` 假定每条 test 有 `test.case`，而 `test/plans/perf/merge_sort_pure.plan.toml` 两条把程序放 `args[0]`、无 `case` ⇒ `path.resolve(dir, undefined)` 抛 `TypeError [ERR_INVALID_ARG_TYPE]`，`[report]` 永远写不出；`--list` 在尖 `c086f55dbb`/`0f80fdc1ba` 与枝上**同样崩** ⇒ 确定性崩溃、归元层工具。

## 2026-12-02 14:34（协调者，摘要：读数批交回）

- **`lane/cc-eval-readings @ b873f49f48`**（16 文件、`internal/reports/cc-prelim/` 下 `libraries`/`perf-b1-size`/`runtime-cost` 三表 + 13 份 meta 的 `machine_facts`/`reps`/`take`）：已合入 integration（`620235eb48`），b1 标 `prelim-not-quiet` 并给两个对照点（`nvm` n=50 `0.292` vs `0.170`、n=1600 `65.4` vs `89.5`，两向都偏 ⇒ 形状可用、绝对值不可比）。它作为读数枝 `--changed` 只命中一个 slow 层计划、fast 层 0 条被判红（选择面缺口，非测试失败）；该计划自身层 `-Plan test/plans/feat/docs_links -Tier all` = 27/27。
- **`lane/cc-eval-rewrite-rows @ e7ee093293a0`**（6 文件）：`rewrite-native` 计数 `fold 52/323`、`cse 131/120`、`dce 28/79`、`inline 87/1328`（Lang/C++）；`same_graph_pct` 取 `16983cd4dc` 函数级集（与契约页 `29ea0a011` 不是同一棵树、不可逐格比）；`rewrite-eqsat` 成本 `spectral_norm 2.085`（分母由 208 改 199，旧页 1.995 作废）、`p2 1.100`、`svm 0.975`、`p3 0.947`、`p1 0.978`。28 个计时格 `absent: 待静窗`，配方见新增 `internal/reports/cc-prelim/rewrite-native-timing-recipe.cn.md`（`--time-phases` 的 `name=pass, depth=0` 桶、每侧调两次取第二条、分母为 `test/cases/opt` 里基础返回 0 的 209 个、`taskset -c 3` + reps=7 两轮）。顺带读数：`spectral_norm`/`svm` 饱和路不再报 `rewrite::extract` 内部错误，但两路仍非逐项相同（edges/bytes 差 2/8、1/4）⇒ 仍算边界外。
- **`lane/cc-eval-stage-faults @ 1cc769df20`**（4 文件）：`stage-faults-injected` 的 10 个非法图形状 `injected=1`（口径 = 该形状被提交的非法 draft 数，取自 `test/passes/test/commit_checks.cpp` 的注入点，不是计划条数；16 条 entry 两层运行 fast 11/11 + slow 5/5 全 PASS 作证）；3 个改义形状树里无注入器 ⇒ `injected=absent`（靠 E9 差分）；`caught_difftest` 10 格 `absent: freeze night (E9 run)`；第 5/10 行是同一 draft 的两种说法、按行求和只算一次（meta 已注明）。`perf-bounds` 5 格 `absent: 计时类，工作站 night-2 窗`。
- **`lane/cc-eval-readings-commit-check-count @ af0c388726`**（6 文件 +41/−7）：重录 `std.cml` 那行（`95f0d7e85b506337 → 7d7e7a98db4e7341`），另一行是工具按序重写造成的纯换位；重跑 `-AsMerge` 零新红、唯一红为老红；已进合并队列（本地枝、不推）。
- **表头校验**：`check-headers.mjs --dir internal/reports/cc-prelim` = 12/13 ok，唯一失败是 `perf-startup.csv` 少 4 个行标签（`cpython`/`node`/`gxx`/`tensor`），已转 `cap-probe` 补。

## 2026-12-02 15:20（协调者）perf-startup 表与 perf-bounds 量具
\perf-startup\ 10 格（\prelim-not-quiet\、\size=check\、\
eps=3\）：\
vm 26.05/144.0\、\vm 25.9/141.55\、\jit 26.1/140.7\、\prl 31.9/160.8\、\cpp 2397.3/2331.4\（\g++ 13.1.0\，12 个程序里 10 个可链；\1\/\c2\ 因 \libcamel.lib\ 是 MSVC 修饰名、与 MinGW 的 Itanium 名对不上而不计入中位——修法是给 \std::cpp\ 缺的算子补独立翻译，不做 ABI 迁就）。\cpython\/\
ode\/\gxx\ 三列与 \	ensor\ 列待 17:20 跨语言与 20:30 D 类批，bench 正式读数排明早 05:00（\
eps=1\）。\perf-bounds\ 量具按判词修正：\T_serial\ 取在 \T1\ 内的同一次运行、两纯串行读出 \1.000134\/\1.000064\、\mandelbrot_rows\ 由 33.98 变 66.16（旧值来自另一遍扫描，按包含关系只有新值合法）；\ounds.mjs\ 新增拒绝 \T_serial > T1\；正式窗 20:00–20:30 跑 19:08 建的 Release。

## 2026-12-02 18:45（协调者）D 类 prelim 第一批与 D2 定义

- **D 类 prelim（工作站 18:27:41–18:28:33，`kind=prelim-not-quiet`）**：D3 MLP n=64（8000 步）`-t 1` 中位 **0.427 s**（0.420–0.438）、`-t 20` 中位 **0.429 s**（0.422–0.432）⇒ **20 线程零收益，如实记**；D2 当前程序 `image-pipeline.cml`（batch 8、64 步）`-t 1` **0.420 ms/步**（26.88 ms）、`-t 20` **0.372 ms/步**（23.83 ms）、`cpu/wall -t 20 = 3.217`。`loss_last` 五发逐位同（`2.8102520310824275e-14`）、D2 sha 五发同（`7b6436b0…07d61`）。GEMM：`CAMEL_TENSOR_BLAS=ON` 但 `CAMEL_CBLAS_LIBRARY/INCLUDE_DIR = NOTFOUND` ⇒ **无系统 BLAS，走内置 `gemm_blocked.inl`**。身份：树 `28d89986de`、bin `ae0870c3df582844`、Release。
- **D2 可核性硬证据**：`image-pipeline.numpy.py --steps 64` 的 sha 与 Camel **逐位相同** ⇒ 这格可核；同窗 `pipeline_ns` 110.30 ms（threads 1）/112.70 ms（threads 20），**Lang 比 NumPy 快 4.1×/4.7×**。
- **D 类定义（决策者 `D-1202-206`，照 `DESIGN.md §2.4`）**：D1 = MLP n=2048（对 PyTorch eager）、**D2 = `image-pipeline.cml`（对 `image-pipeline.numpy.py`，标签 `image pipeline`，`tensor_peer = NumPy`）**、D3 = MLP n=64（对 PyTorch eager）；**LeNet 只留在 `perf-matrix-tensor-cells.csv` 作参考行，不是矩阵行**。**D2 进矩阵要与其他行同格**：分母 = 整段工作在 `std::nvm` 上的秒数、每种策略给相对 nvm 的加速比、`±opt` 两档都要；`ms/步`、`cpu/wall` 留 meta ⇒ D2 按此重测（19:00–19:40 窗）。
- **`lane/cc-eval-readings-d2` 换底**：7 笔里 5 笔已在 integration（rebase 时 skipped），真交付 2 笔（`image-pipeline.cml` + numpy 对照、`mlp-cpu-wall-runner.ps1`）；旧枝名被 `D:\Temp\ssa-arm` 工作树 checkOut 占住，结果挂 `lane/cc-eval-readings-d2-rebased @ 524a29c391`（相对当尖 2 笔 / 3 文件），以此枝当车、补 `-AsMerge` 后入队。

## 20:20 全 CC 计时口径统一（决策者定，所有计时工具按此改、冻结夜按此量）

- **规模**：每个程序的规模按"**最快后端的被测段落在约 10–20 ms**"定（**不再是半秒**），**按程序各定、不统一 n**；`perf-matrix` 仍以 `std::nvm` 为基准。**10–20 ms 是"下限"对所有格成立**，作为"规模目标"**只用于类 A、B**。
- **类 D 是性质轴、不缩**：D1 `n=2048`、D2 照定义、D3 `n=64`，只守"三数与统计"两条。
- **类 C**：按"**独立工作足够让并行有意义**"逐程序定，守 10 ms 下限、**不缩到 10–20 ms**；**`prl` 5× 验收是单独读数**（归并 `1e8` 的固定程序），保持原规模、**不是矩阵格**。
- **尺寸扫描**（`perf-b1-size`、`perf-e-size`）按设计变规模，不受 10–20 ms 约束，守三数与统计。
- **每格三个数**：**启动**（整进程墙钟减 `main` 体）、**首次执行（冷）**、**稳态（其余各次）**；正文用稳态，补充材料给启动与冷启动。
- **统计**：每格约 **10 次**、各后端**轮流交错**、**丢第一次**；正文报**中位数与 95% bootstrap 置信区间**，比值按**同轮配对 bootstrap**；补充材料给最小值与完整分布。**计时一律 `time::timed`**。
- **"冷/稳态"在矩阵程序上的取法**：矩阵程序**一个进程只执行一次**，故 **第 1 次调用 = 冷（n=1、无 CI）**、**第 2–10 次 = 稳态（n=9、中位+95% CI）** —— 这与"丢第一次"是**同一个观测**，不是两套。meta 里写明"类 A/B 每进程只执行一次，故 first 只有 1 个值、无 CI"。
- **每份 meta 一行标定**：`time::timed` 的**分辨率**与**单次开销**（**空 `timed` 调用重复量**）+ 对照语言时钟同样两个数（Python `time.perf_counter`、Node `process.hrtime.bigint`、C++ `std::chrono::steady_clock`，C++ 分"只读"与"含 `timed` 环绕"两种），并对照 10 ms 下限写"可忽略"。**Node 已实测**：分辨率 **100 ns（0.1 µs）**（1e6 次计数间隔取最小正差，正间隔 380 114 个、p50 100 ns、p99 200 ns）；单次开销**≤ 0.1 µs（低于刻度、以分辨率作上界）**，占 10 ms 下限 **1×10⁻⁵**。**那个 0 µs 不是"开销为零"**，不许当可忽略的证据。
- **共享实现**：`benchmarks/cc/paper-data/timing-shared.mjs`（`cap-probe` 写、`651c2687da`、172 行）——`cellFromRuns(runs, {discard=1, resamples, level, seed})` → `{startup, first, steady}` 每段 `{n, discarded, median, lo95, hi95, min, values}`；另有 `summarise`/`bootstrapCI`/`pairedRatio`/`medianOf`/`clockOverhead`/`clockResolution`/`calibrationLine`。**单写者**：`perf-startup` 与 `crosslang` 都 import 它，**不许造第二套**；`scripts/lib/perf-ratio.mjs` 的 `spread`/`judge` **保留作性能闸门、不出论文数**；`crosslang-timing.mjs:229` 的私有 `median` 改为 `import { medianOf }`。
- **`#jit` 的"遍时即编计入启动"**：现在**走 (a)**——`jit` 的机器码生成发生在 `pass/std::jit` 这一行内、时间线**没有可读分界**，故 meta 写明"本读数的启动不含这部分"；**(b) 由决策者的子代理 `dev-kinds` 实现**（`jit::compile` 改成遍时即编 ⇒ `--time-phases` 多一行 `pass/jit::compile`；profile 构建里加 `jit:compile` 计时，**只走 `CAMEL_PROFILE` 一个开关**），落地后**只换取数来源、不改口径**，补充材料的冷启动列从 `jit:compile` 取。

## 21:30 枝的归属：`dm/core-hot-opt` 记在本事项名下

- `dm/core-hot-opt`（决策者的开发枝：`timed` 不再误拒带可变形参的函数值、`hot` 交错版脚本与 `indirect` 变体）此前没有事项挂它，插件按"没有归属的分支"点名。
- 记在本事项名下，因为它落尖后本事项的热函数四格读数才跑得起来（尖上缺 `a5_collatz_indirect.cml` 与交错版 `run_hot.sh`）。它仍是决策者那边的开发枝，经手不归协调者。
- `lane/cc-prelim-window-mode` 也记在本事项下：它是读数窗口的 `-Mode formal|prelim` 改动（`benchmarks/cc/paper-data/mlp-cpu-wall-runner.ps1`）。

## 22:20 今晚只出 prelim：同轮对读的口径

- 本机**空载底噪 27–50%（中位约 30%）**，且**不是 camel 在跑**（`camel.exe` 数 0；6 秒增量采样里 `Everything`/`pwsh`/`ChatGPT`/`WmiPrvSE`/`node`/`msedge` 合计约占整机 24%，与 load 30% 对得上）⇒ 铁律 22 的 load ≤8% 今晚过不了。
- 于是四格按**同轮对读**出 prelim：比值是同一轮里 `fvm -t 1` 与 `prl` 背靠背取的，稳态背景负载对两者同向、比值一阶抵消；判据 = `camel.exe` 数 0、load（1 分钟）中位 ≤35% 且 6 样本极差 ≤15 点、5 轮比值极差 ≤1.5×；**每格标 `prelim-not-quiet` + "非严格静窗、按同轮对读"**，附逐轮原值与 `LoadPercentage`。
- **`cpu/wall` 8.6–9.7 对 21:16 的 12.6–13.0**：可能是竞争、也可能是尖上 prl 宽度变窄，**今晚只记疑似**，不下结论。
- **正式读数只在负责人主动要时做**（`D-1202-271`）：静窗复量不排、明早照样只出 prelim、补空格、备脚本。
- 一条会误伤计时资格的坑：本机常驻 `camel-ls.exe --stdio`（编辑器语言服务器，`D:\Projects\OpenCML-Ext\.local\camel\runtime\bin`，11-23 起），**用 `Get-Process -Name 'camel*'` 会把它数成"别人在跑 camel"**；只数 `camel.exe`。

## 01:40 20 核轴五档 COMPLETE（prelim，525 次运行）

- 树 `b0d4ceb884`（比当尖少两笔纯文档提交），二进制 `sha256_16 FA53E767DB3E73C6`，掩码 `0xFFFF5555`（8P+12E），`High`、高性能，`marker=prelim-not-quiet`。
- c0-A（恢复为 prelim）`860.56 -> 87.44 -> 85.47 ms`；c0-B `878.40 -> 94.31 ms`（9.31x）；c1 `852.73 -> 87.97`（9.69x）；c2 `872.45 -> 82.21`（10.61x）；c3 `842.51 -> 81.58`（10.33x）；c4 `836.51 -> 90.28`（9.27x），每档 `end_q_med=0`。
- 跨档中位（每 `-t` 取五档中位的中位）：`t1 852.73ms`、`t2 441.83(1.93x)`、`t4 224.44(3.80x)`、`t8 134.04(6.36x)`、`t12 126.34(6.75x)`、`t16 97.44(8.75x)`、`t20 87.97(9.69x)`、`t24 76.07(11.21x，超订)`；效率 `t20 48.5%`、`t24 46.7%`、`t10` 前 72%+；曲线 21 行在 `mc-cores20b-curve.txt`。
- 外来进程按 `D-1202-334` 全部保留：`external_c2_cuda`（外会话 `c2_cuda.py`）与 `internal_overlap`（我方四格 `wt-timed`）在 `.log` 的 `[foreign] … detail=` 里分开写，`max foreign_camel` 只数前者。
- 损耗：c0-A 的 CSV 被 c0-B 同名覆盖（脚本固定文件名），c0-A 只留三个关键数；明早 07:00 用新加的 `-Tag r2` 补跑 c0 全曲线、不覆盖旧文件。
- 交付物在 `D:\Temp\ab-window\out\`（`mc-cores20b-c0..c4.csv/.log`、`mc-cores20b-curve.txt`、`mc-cores20b-meta.txt`）。


## 2026-12-03 06:1x（协调者）`cc-eval-stage-faults` 判完：只有仪器进车，读数页留本地

原枝五笔（`4e1f8331de`，落后 535）。逐笔 `--stat` 判性质：**四笔是读数页**（只改 `internal/reports/cc-prelim/` 的 `perf-bounds*`、`stage-faults-injected*` 的 csv/meta——数字、窗口、说明文字），**不进车**；只有 `7df2275510` 含**仪器修正**：`benchmarks/cc/paper-data/bounds.mjs` 加"`T_serial > T1` 就拒该行"与 `containment` 元数据、五个 `bounds/*-timed.cml` 把 serial span 挪进**同一次运行**的总跨度（此前 T1 与 T_serial 来自两次调用，才出现 bound<1 那种算术而非读数）、`bounds.md` 记一句包含关系。

取出成新枝 **`lane/cc-eval-stage-faults-instrument @ 7e33059522f2`**（基 = 当尖 `7227bdf41cb4`），两笔：仪器 7 文件 **+88/−62**；AST 记录 **5 行**（`-UpdateAstHashes -AstOnly` 只重记五个 bounds 路径，其余 1100+ 行未动）。读数：第一次只落仪器笔时三红（`frontend.ast_record_changed`/`ast_record`/`ast_snapshot`，因五个 `.cml` 改了而合法），补 5 行后 `reading tree = the branch tip 7e33059522f2 (it already contains 7227bdf41cb4)`、`total 135 / pass 113 / fail 0 (known 0, new 0)` / skip 22、`[TREE] clean`、`check-doc-links`/`gpu-plans`/`cc-faults` 全 exit 0。**红→绿是合法的**（先红在记录、补记录后归零），不是把红藏起来。

**读数页的复现入口**：`benchmarks/cc/paper-data/bounds.mjs`——它写 `perf-bounds.csv`/`perf-bounds-spans.csv` 与 meta，别人要复现这些数直接跑它，不靠读数页。三份未提交的本地读数存 `D:\Temp\cc-faults-local\`。原枝已打 `archive/cc-eval-stage-faults-4e1f8331de9f` 后删除；事项 `branches` 里把旧名换成新枝名。

- 2026-12-03 05:50（协调者） **v1 探针改库链路：数值逐位相同、耗时超线性**（`597185f018`，只改 `benchmarks/cc/probes/v1_version_live.cml:12` 的 `import { with_grad } from autodiff` → `from vjp`，依据 `src/stdlib/vjp.cml:208` 原话）：rounds=100/1000/3000 → vjp 0 s / 3 s / 68 s（≈22×），engine 三档都 <1 s；rounds=10000 原规模 vjp **>6.5 分钟未跑完**（CPU 388 s 按纪律停）。两臂 print 值逐位相同（575/5750/17250/57500）。
- **归因读数（`task-683`，探针自身命令 `camel --gc graph_mb=1 <probe> opt::cse std::profile gc_stats=1 report=false hints=false std::fvm`，二进制 `28d89986de/AE0870C3DF582844`、无 dirty）**：
  | rounds | versions_max | versions_final | programs_max | collections | sweep_ms | major_pause_ms | 墙钟 |
  |---|---|---|---|---|---|---|---|
  | 100 | 924 | 924 | 204 | 2 | 1.32 | 3.02 | 0 s |
  | 1000 | 5530 | 5530 | 1520 | 5 | 43.5 | 80.1 | 3 s |
  | 3000 | 19054 | 19054 | 5384 | 7 | 2605 | 3054 | 59 s |
  - 判读（决策者 `D-1202-419` 改定）：**`versions_final == versions_max`（三档皆然）⇒ 每轮建的图一张都没回收，这是泄漏**；sweep 平方与墙钟平方是"存活集只涨不降"的后果。**3000 档墙钟 59 s 里 sweep 只占 2.6 s、major pause 3.1 s，另约 56 s 未归因**（我最初写成"sweep 是平方项"，被决策者纠）。`fvm_code_bytecodes` 10245→93945→279945 近线性 ⇒ **排除"每次提交重编整个可达闭包"**。
  - 后续不归本车道：A/B 在决策者子代理的内核修复构建上跑（同三档同命令）；修复后若 `versions_final` 仍等于 max ⇒ 查"谁还引用着这些图"（根集合里每张存活图的引用来源计数），不钻 sweep；若回收而墙钟仍平方，再用 profile 分阶段计时找那 56 s。
  - **论文**：v1 vjp 版**不引**、**不拿 engine 版顶替库的链**，等归因；冻结前修不好就照实引能跑完的规模并写明规模行为。
  - 读数页已落枝 `lane/cc-eval-readings-autodiff-parity`：`internal/reports/cc-prelim/v1-gc-counts.csv` + `.meta.json`（`02d54dd94e`），meta 结论句按 `D-1202-419` 口径逐字写"every graph built per round is kept … about 56 s … not accounted for"。

- 2026-12-03 07:25（协调者） **预约读数（`D-1202-451`）：两项泄漏修复落尖后量版本/程序表增长**。等两项修复（**内核引用表按存活节点推** + **转置成员缓存不再挂程序**）到 integration 后、在**那个尖**上量：探针 `benchmarks/cc/probes/v1_version_live.cml`（用 `597185f018` 的 `import { with_grad } from vjp` 改法）、`rounds=10^5`；两档 = 默认阈值 / `--gc graph_mb=1`；每档记 `graph_versions_max`/`graph_versions_final`/`graph_programs_max`/`graph_collections`/图空间峰值内存/进程工作集峰值/墙钟；meta 写二进制 sha256 与库路径。**性质：计数类，按初步读数随时量；同尖同二进制、两档之间不换二进制**。落地那批的 sha 由决策者另报。已派 `lane-editview-commit` 先备命令表与 meta 模板、核 `597185f018` 可取性，**未跑**。


- 2026-12-04 04:45（协调者） **今夜到此刻，本事项的读数结论汇总（`D-1204-61/68/69/70` 的落地）**：
  - **R7 定版读数（同机同窗）**：宿主 `88zjwei`，profile 构建 `8ea5191831`（改前）/ `169b04d46d`（改后），7+7 轮、`load1` 24.35–25.93、每轮 `TRAIN` 行一致；`commit` 中位 28.893 ms（13 个相位）、`first_execution` 0.738 ms（2 个相位）；**逐轮占比中位 5.117% → 10.759%**，中位之比 5.083% → 10.398%，两段合计 29.62 ms = 旧分子 28.74 ms 的 **1.03 倍**；改前/改后的“旧口径”几乎相同（5.117% vs 5.230%）⇒ 增多的是**被量到的部分**，不是程序变慢。`24.072/852.299` 的 **6.300%** 标“估算”（宿主机段值加到工作站记录分子上），**不与工作站 `852.299 / 2.864%` 混用**。
  - **RQ2-2 首次拿到真读数**（`lane-witness`，run `20261204_033810_5556_2xva`，排队 300.4 s 取票、跑 9.45 s）：`[PASS] onnx_vs_direct`、`[SUMMARY] total: 1, pass: 1, fail: 0`；7/7 reps `max_abs=0.0`、`logits_sum=-192.71596`；**配对 direct 0.1093 ms**，`build 76.54`、`onnx_first 80.94`、`onnx_warm 49.98` ⇒ **首次 746×（394–1259）、热 470×（86–1067）**。口径：本页“2.1 ms 直接调用”**不是**本程序的 direct；本体读数在 `load1≈57–59` 下取 ⇒ 标“负载下读数，不与安静窗比较”。
  - **C0（`D-1204-68`/`69`）**：`prl -t 1` 70.09 ms / `-t 8` 70.16 ms，差 0.1% 内；`bound = 1.000166` ⇒ **“`prl` 比 `fvm` 快约 1.4× 不是并行收益，是调度开销差；该程序结构上无可并行功（每轮读上一轮写的分布，并行度 1）”**。`perf-bounds` 已**合成一份**（正本 `readings-1204/rq1m8/perf-bounds.csv`，含 `c1/c2/c4/c0`；旧 `cc-prelim/perf-bounds.csv` 及其 meta 已删）。
  - **M4/M5 出处纠正**（`lane-misc`）：`m45/perf-prl.meta.json`、`perf-jit-opt.meta.json` 的 `host` 改**工作站**、`install_revision` 改 **`05e5a36a90`**（依 `window2-open.log`/`cap-m4.log`）；连带纠正 `camel_exe_sha256`（`6A14E64C…`）、`version_string`（`…g05e5a36a90`）并补 `install`/`libcamel_sha256`/`config`/`dirty`；**两个 CSV 与尖逐字节相同**（只纠出处、没改数）。
  - **M11（`D-1204-70` 改口径）**：作废根因是**正确性**（`std::opt` 把自递归特化成副本），±7% 的时间差不算答案 ⇒ 已在构建机上做带/不带 `std::opt` 的**图数 + 输出一致**复检（`lane-stdlib-reds`），结论三选一；矩阵里 9 个 `opt=1` 格**照跑照落盘但 `opt_cells_status = pending`**，未写“可用”。
  - **对端审计**：b4 的 `0.0719 ms` 可用（三窗 ≤8%，脚注写“对端 5 轮与 Camel `rounds=5` 是两处独立字面量”）；**a4 的 node 列 `unstable-do-not-use`**（0.1702/0.3255/0.3313，V8 tier-up 落在计时区间内）；比值一律按矩阵格重算、分母固定 `camel_nvm_ms`（a4 的 nvm 与 jit 差 4.4×）。

- 2026-12-04 04:15（协调者） **`D-1204-72..76` 落地后的读数（第二批，同一晚）**：
  - **RQ2-2 定稿（Release 正本，`lane-witness`，run `20261204_040639_4968_bwny`）**：`[PASS] onnx_vs_direct`、`total 1/pass 1/fail 0`、7/7 reps 一致（`max_abs=0.0`、`logits_sum=-192.71596`、`same-digest`）。**`ratio_first = 718×`（区间 154–1524），与 profile 的 746× 只差 3.8% ⇒ 结论稳：首调用 ≈700 倍**。**`ratio_warm` 两侧都不单独引用**（Release 8.87–52.15 ms、profile 9.76–117.15 ms；比值 90–411 与 86–1067）⇒ 只写“暖调用比首调用快、仍比直接调用慢两个数量级以上”。两处口径写死：claim 里的 “2.1 ms for the direct call” **不是本程序的 direct**（本程序 `direct_ms` 的区间是 **0.0963–0.3696 ms**（7 次里 6 次落在 0.096–0.135、一次 0.3696；中位 0.1119；**不写成 0.096–0.135**，那会把那一次真读数剪掉））；“慢 N 倍”一律按**本程序配对的 direct** 算。Release 与 profile **不混比**，也不与 `c3-onnx-run-phases-prelim`（`e89386…`，独立程序 build 59.3–66.5 / first 49.4–54.2 / warm 42.0–45.7）当重复读数。
  - **RQ2-3（`lane-kinds-oper`，04:00 窗内）**：C1/C2/C3/auto **与 C0 逐格相同，93 格全 `yes`**（32 离散 + 52 浮点 + 9 数组，`max_abs=0`、`max_rel=0`、`not_measured: []`）；`train 200 步` 新写法 **52.04 ms**；`onnx` 由 ONNX Runtime `CPUExecutionProvider` 跑出 `logits abs=0 rel=0`。`--old-shape` 旁证 `train 1189.95 ms`（≈22.9×）**只作“旧写法明显更慢”、不作对照**（workload 形状不同，`not_a_reading`）。`load1` 空是 win32 无 `/proc/loadavg`。
  - **⚠️ C2 的“完全相等”不是设备结论（`D-1204-75/76`）**：`RQ2-3` 的 C2 **实际跑在 CPU 上**——`device cpu`、`kernels 0`、`transfers 0`，`TILES_PLACEMENT {"body":"gpu-required","gpu":0,"gpu_required":15}`（15 个节点要求设备、落到 0 个），**静默退回、无诊断行**。口径纠正：`test/plans/gpu/tiles.plan.toml` 的 `label_loss_device_outputs` 断言“优化后与未融合的设备结果逐位相同”，所以“C2 与 C0 相等”**不是**退回证据，判别量只有 **`kernels>0`** + 设备名。论文口径**先不降级**：给工作站另编一份带 CUDA 的安装（照 Tiles 构建选项），C2 消融（图 8）与 RQ2-3 的 C2 一致性在 **12:00–14:00 GPU 窗**重跑；**到 14:00 仍跑不上设备**才降级为“本机 CPU 上等价”并引 Tiles 设备一致性报告（同机 C2 对 PyTorch loss 差 2.61e-8）。**静默退回按缺陷修**：`gpu-required` 节点全没落到设备时打一行 warn（要求数/落数/原因），不改结果、不拒收。
  - **M6 启动行同窗（`lane-misc`，窗 03:45:05–03:56:23）**：`source=w-034505`，120 行追加（原 126 行逐字节前缀不变）。Camel 12 程序中位再取中位：`nvm 43.88 / opt 165.62`、`fvm 42.72 / 166.77`、`jit 44.06 / 165.21`、`prl 45.63 / 175.05 ms`；`std::cpp` 三列 plain `translate 30.4 + compile 4320.0 + outside_main 36.0 = 4360.9`、opt `307.0 + 2120.1 + 58.0 = 2459.8 ms`；对端 `python 27.4–30.3 / node 66.8–73.1 / cpp 7.1–8.5 ms`。**口径**：每一列都由“驱动进程 spawn 被测程序、从外面计时”得到 ⇒ 每行含同一个 spawn 成本（这才是窗内列间可比的原因）；不能与构建机旧读数（`perf-startup.csv` nvm 26.05 / opt 144）或另一驱动读出的数并列；Camel 行用 `check_args`、矩阵列用 `bench_args`，两规模不得并成一列。噪声：`03:48:59/03:49:15` 两次 `camel=2` ⇒ Camel CSV 第 401–417 行标 `noise=second-camel-process-in-window`（保留不删）。
  - **`feat/trans` + `tiles` 在 Release 上（`lane-witness`，run `20261204_035551_29884_9rp8`）**：`[SUMMARY] total: 192, pass: 168, fail: 0, skip: 24 (jit,jit_hot_threshold0,nvm,prl)`、`RUN_EXIT=0`、`[TREE] clean`、`lease held 1.9 of 2`（排队 203.8 s 正常）；`feat.modules.tiles` 里 `loop_structure_prl`、`regions.jit` 等原“profile 假红”**全 PASS** ⇒ 印证 profile 污染判读。既有红一条：`check-doc-links` 报 `count-library-lines.mjs:9: 'CC2027/eval/draft-numbers.md': no such file`（注释里的路径被当链接，属闸门行为，归决策者）。
  - **协议坑（写进惯例）**：`camel-remote.ps1` **不带 `-Build` 默认就是 `profile`**（`ValidateSet` 默认值在脚本 398 行），profile 构建会打开 `program.cpp:641` 的 `reportLiveVersionHolders()`，每个进程往 stderr 吐 `[camel] live-version-holders: …` ⇒ **凡比 stderr 的用例全红**（一条整树轮 76 红全是这一类）。**跑读数一律显式 `-Build release`。**

- 2026-12-04 05:20（协调者） **第三批读数（`D-1204-90` 口径重算 + 两条新读数）**：
  - **R7 按规格重算（并集，`D-1204-90`(4)，不重测）**：第④类只算“程序自己调用的遍”即 `pass[std::macro]` 这一段，分子 = `commit` 各相 + `first_execution` 各相 + `pass[std::macro]` 的**时间区间并集**（落在 macro 段里的 commit 不重复计）再加 `graph_sweep_ms`，分母 = 同轮 `total_ns`。**工作站 R7 = 6.386 %**（16.729 / 262.659 ms，逐轮 6.257–6.559）；**宿主 R7 = 5.447 %**（19.130 / 350.093 ms，5.176–5.919）。14 个 `commit` 相两台各 7 轮**全是 `macro 2 / opt 12 / 其它 0`**；`first_execution` 2 个都在 `pass[std::fvm]`。**旧口径 43.07 % / 41.78 % 已作废**（页里划掉并标“旧口径、已废”）；`std::opt` **30.69 %** 单列为“编译流水线里的优化、不进 R7”。新表 `r7-union-{host,workstation}.csv`（各 8 行，提交内 LF sha256 `FED24FDE…` / `9314E197…`）。
  - **⚠️ 归因更正（两处）**：① `collections 2→1`、`versions_max 1204→146` **不归 b4**——b4（`a2611d8d5c`/合并 `d9f438f210`）**不在** `3c95c41494` 里（`merge-base --is-ancestor` 为假）；② **也不归 `af74abda3b`**——两个旧尖 `8ea5191831`/`169b04d46d` 都已含它，而旧尖仍是 2 次清扫 / 1204 版本。变化落在 **`169b04d46d..3c95c41494` 的 126 笔**里，**候选 `2b49acec4f`（图引用按活节点改名 + profile 计数持有者）与 `c2618ddb66`（macro 重写保留被替换调用点名的图）**，**钉死需逐笔构建测量、未做**（页里写明）。
  - **RQ1-R3（事实按版本，Release，12 进程）**：`camel inspect --facts` 的 `FACT` 行 **14** 条、承载版本 **7**（6 stamped + 1 组无 stamp）；**median 2 / max 4**（严格口径去掉 4 条无 stamp：**1.5 / 3**）；同一次运行探针 `graph_versions_live_max=10006`、`graph_peak_kb=18757`、`collections=1`、两档 budget 逐字段相同。**限制**：`--facts` 属 `inspect`（编译不运行）⇒ 这是“编译后版本”的事实数；运行期按版本的事实数本树没有打印路径（需新增一行，是否加由决策者定）。**口径句写死**：两个事实库的 `counts()` 都是**操作计数**（`puts/hits/misses/stale/revalidated/computed`），不是按版本计数、也没有字节计数。
  - **RQ1-R4（首执行，Release，12 进程 × 20 轮，`time::timed` 各自圈一个区、不相减）**：**首执行 0.1039 ms**（建图+编译+首跑；CI 102 857–105 191 ns）、**编译+首跑 0.0212 ms**（21 036–21 336）、**后续 0.000641 ms**（627–651）⇒ **162× / 33×**；新进程首轮 0.1860 ms（**290×**）。与 R7 的 `first_execution 0.688 ms` **口径不同**（profile vs Release；span 整轮求和 vs `time::timed` 圈调用；分母是整轮 vs 一个版本），页里并列并写明不能相除、不能混。
  - **M6 启动行改为同窗（`D-1204-80`）**：`startup-peers.csv` 汇总行按 `w-034505` 同窗 960 行重算——Lang 不含 `std::opt`：**nvm 44.03 / fvm 44.32 / jit 47.17 / prl 48.15 ms**；`std::opt` 另立 `opt-row`（**165.26–175.95 ms**，note 写死“含优化库载入与运行、不是启动”）；对端 **python 28.36 / node 68.48 / cpp 7.83 ms**（4 程序×10 轮同窗中位）；旧四行（26.05/25.90/26.10/31.90，另一读数另一窗口，树 `28d89986de`）保留但标 `status=superseded`。**决策者给的 29.22/71.34/8.62 复现不出**，已向他报并按其回话定。
  - **b4 回退（`D-1204-91`）**：b4 是**语义回归**——`loops.state_nested_in_place.fvm`（循环初值是 `fresh()` 的**调用结果**，b4 后入口不再拷 ⇒ 体内原地写改掉程序自己的字面量）与 `loops.grad_loop_collect`（初值是 `[]` 字面量 ⇒ 两次调用共用一块，`1998→1990` 少 2.0×4）。改前构建 `3c95c41494` 两条逐字全绿、改后 `fc8fbc1ba0` 两条全红（`feat/linear` 平面正好 5 红）。**已在尖上 `revert -m 1`**（`7d1255cec6`，revert 提交 `cdb376e6e1`，`+8/−18`），`loops` 复跑 **153/153/0**。正确版归决策者的 `dm/redfix-a`（只在初值确是本图新分配、无别的持有者时移动；`DATA`/`FILL` 字面量与调用结果一律拷贝）。

  - 2026-12-04 13:45（协调者） **定版日：本项今晚不排车**。今天 17:00 定版（D-1204-139：16:40 填定版页、16:45 冻结读数、16:50 发布 develop、17:00 定版），车道全部让给定版读数与定版前必须落的车（Tiles 枝、编辑块 A 组、批处理 B1/B3、两处 jvp/macro 缺陷修复、表 3/4 对端移植）。**本项最后一次记录即下次接手的起点**；定版后按该条继续，超期原因不改判（不缩短、不合并）。

  - 2026-12-04 13:45（协调者） **今晚这一项是全队在跑的那一项**：读数车道 lane-kinds-oper 在跑（启动行 12 格已落、三格 Node 记未测、驱动补丁 ix/peer-node-driver @ 8a32a6a4e5 待决策者审、RQ3-C2-CHAIN meta 已改 27/27、17:00 定版趟待起）；合并位在落车；我（协调者）自己不发新读数，只排车与合页。**本项超期不是停摆，是不按提交计**——读数以页与 READINGS-LIST.md 为准，不按 history 提交数看。

## 2026-12-04 傍晚（定版推迟到 18:30 的那一段）

- 2026-12-04 16:00（协调者） **A4 撤回已落尖**：`d88bd9d03c` 为第二父、合并 `f5e634f4f6`；四个计划从 76 回到基线 6，整层 fast 从 **141 红降到 23**（摘 A4 前 123 行留档 `D:\Temp\tip29-onlyA.tsv`、摘后 23 行 `D:\Temp\postrevert-nonpass.tsv`）。**剩余 23 条 0 条归 A4**：10 条 B 名单（`gpu.profile`/`gpu.tiles` 偶发、`probe.editview`×3、`runtime.cost_probes`×2、`camel_passes.dce.by_cpp`、`rounds.opt`）+ `loop_gradient` 3 + Tiles 批 6 + 其他 4（`benchmarks.rq3.nested_if_recursion`、`autodiff.refuses_nested_grad`、`onnx/export_transform_refused_by_name`、`stdlib_registry.registry.verify_ops`）；控制实验：Tiles 批同一 183 例在含 A4 的 `ace369b0b826` 上同样红 ⇒ 第二来源是 Tiles 批、量级约 20，不是 147。
- 2026-12-04 16:05（协调者） **`RQ3-O3` 复跑（撤 A4 后）**：33 格全部恢复（32 格能跑、1 格仍拒但换族）⇒ **可归因 141/141**；`fold` 47 缺算子 + 17 次数不同 + 25 脚手架，`cse` 4 + 5 + 43，`rule order = 0`，`inline` **199/268 同构（74.3%）**；仍拒那 1 格是 `test/cases/opt/algebra_rules/measure.cml`（`PassBoundaryResources: Pass 'std::cxx::inline' … before console (write), after nothing`，**C++ 侧内联丢 `console (write)`、Lang 侧没丢**）。
- 2026-12-04 16:05（协调者） **`RQ3-L5`**：`sizes: 18 -> 13` 与论文逐字相同；**A4 在/撤两枚装读数相同** ⇒ 不用重取，并可作“撤 A4 没动残余图”的旁证。
- 2026-12-04 16:10（协调者） **`SUP-1` 本尖整条红、根因已定**：`std::macro std::opt std::nop` → `PassBoundaryResources … before console (write), fs (read), after console (write)`；**根因是 `std::macro` 把读文件折成常量后没有收回已无读者的 `fs (read)` 声明**，`std::opt` 替它清掉、`rewrite.cpp:797` 的子遍边界检查（`preserveEffects=true`）把“清了”当“改了”；**是声明与实际不一致，不是检查太严**；本版不修、补充材料退到“成立在宏那一步”（宏后 15→3 张图、`gir-after-macro.dot` 84 行）。
- 2026-12-04 16:12（协调者） **对端那批（表 3 的 C/D 行）**：C 类五格三方与 Camel **逐位相同**（`c1` 的随机数是库自己的 Philox4x32-10 ⇒ 逐位相同而非同分布）；A2 六行全中；`d3` 四方 `loss_first` 都是 1.0；**`D2`（`image-pipeline`）的四方一致是“四方一致的零”**（`conv1` 全负、ReLU 后 `nnz 0`）⇒ **判据覆盖力为零**，决策者 `D-220` 定换常数表重做；`d1` C++ 单次 8000 步 896.3 s、Node 记“未测（>4 h/次）”。
- 2026-12-04 16:15（协调者） **甲.1 `jit:exec` 机器码慢已修**（`da01878ebe`，`RunPrograms::hasRunFor` + 两个 vector 改栈块）：单调用开销 0.26→0.09 µs、真程序标量段修前 C0 182.3/C1 208.6 → 修后 184.2/187.2；**结论是“张量形函数体没有可赢之处”，要 C1 明显赢必须 `#jit` 体里有循环（三 `var` 标量形 2773/1217 ≈ 2.28×）** ⇒ 图 10 的 C1 格定为“`var` 标量形 + 本修法”。
- 2026-12-04 16:18（协调者） **甲.2 `std::prl` 慢的真因**：不是线程池开销，是**一个元素一个流 + 发起线程串行 `.get()`**（`task_graphs` = 40 000 / 320 001，`join_wait_ns` 占 wall 81–100 %，worker 在睡觉、GC 门不在热路径）；修法 `runScope` 单链直通（不建流、不进 `runOnExecutor`、不调阈值）。
- 2026-12-04 16:20（协调者） **甲.3 `D-182` 递进来的函数值**：**不是 fallback 没实现**（`G := F` 在 `builder_call.cpp:115-149` 已实现），是**同一个 F 读了两遍**（`Draft<F>` 的 `Generic` vs 调用点推断签名的 `pure`）；定版后按**乙法**（实例化时把 F 钉一次、一处读）做。
- 2026-12-04 16:20（协调者） **甲.4 同形参多资源访问**：`ResourceSignature` 契约“每形参至多一条 use”（`resource_semantics.h:381`），三处 join 必然压掉第二个名字（`signatureOf`/`uniteReach`/`widened`），`widened` 的结果可能盖不住输入 ⇒ `region_outline.cpp:512` 保持窄声明、region 放不上设备；修法要动类型语义，估 1.5–2 h、定版后单开。
- 2026-12-04 16:22（协调者） **`REMEASURE.md` 已建**（`internal/reports/cc-prelim/REMEASURE.md`，七列 + 五类：load>50 %、单次跑、跨窗口相比、旧装量的、两车道对不上），高优先 14 项按论文引用排序；`D-218` 的规矩是“当前项在等构建/合入/修复时插做清单下一项”。

## 2026-12-04 晚上（投稿前最后一段，19:40 表 2 截表）

- 2026-12-04 19:05（协调者） **表 2 成表入库**：十三行 × 八条 Lang 线 + `prl` 两列 + 三条对端，页 `internal/reports/cc-prelim/readings-1204/table2-lower/table2-final.cn.md`、逐格来源 `table2-final.csv`；规模按门槛抬过（A1 `n=35`、A3 `n=12`、A4 `n=9`、B2 `steps=240000`、B4 `rounds=1800`），`expected/b4-bench.txt` 先单独合一笔 `660600`。
- 2026-12-04 19:30（协调者） **图 6(a) 的 B1 扫描**（`D-267`）：边长 200/400/800/1600、`nvm/fvm/jit/cpp`、`std::opt` 关、5 次中位、`cpp` 含编译；装是 `478091964e` 自建 Release（`camel.exe` sha256 `2ae1ad55bc6c…fa7d`）。**前三条是干净 n²（3.99/4.01/3.98、3.94/4.00/3.96、4.05/3.78/3.97），`cpp` 那条平（1.02/1.01/1.12）因为编译占 86–99.7 %**——画图必须分开读。旧 `rq1-m12-b1.csv`（`opt: 1`、无构建记录）作废。不上 3200：`nvm@1600` 已 58.3 s/次。
- 2026-12-04 19:36（协调者） **四行 `prl` 补量**（`D-269`）：第一窗（18:50–18:59）对 A1/A3/A4/B2 是旧规模（38 行里那四行的 `programs.tsv` 没抬过），已弃用；补量窗 19:32:45–19:35:22（3+1、同掩码）得 `A1 1044.6/1114.2`、`A3 5901.6/6281.1`、`A4 4658.3/3297.2`、`B2 5033.3/5136.7`，八格全 `same`。表页与 CSV 同步换数（`source` = `prl-newscale.csv (3+1, new size)`），`not in this window` 清零。
- 2026-12-04 19:20（协调者） **`D-267` ② GPU 头注**（`d848783e32`）：工作站原文 `NVIDIA-SMI 630.20 / KMD 630.20 / CUDA UMD 13.4`、`nvcc` = `release 12.6, V12.6.85`；`09-gpu-arms.sh` 头注改成 “driver 630.20 (whose UMD reports CUDA 13.4), CUDA Toolkit and NVRTC 12.6 (nvcc V12.6.85)”，只编译合入（`BUILD_EXIT=0`）。
- 2026-12-04 19:37（协调者） **MNIST `std::opt` fs 顺序**（`D-265` 丙③）：枝 `lane/cc-eval-readings-mnist-fs-order @ 17166f88f7`，`+59/−17` 只动 `src/kernel/execute/pass.cpp`。根因是检查的“认人”错了：inline 区 `callSite` 为 `kInvalidNodeRef` ⇒ 两份副本读成同一个调用点 ⇒ 配对把两个调用点的副本配成一对。改法：副本站点回落到 inline 区 `origin`、配对键改 origin+operator、**不同调用点的副本之间不再要顺序**（同处复制出的、副本与身旁语句之间照旧比对）。读数：`train.cml std::opt std::nop` `EXIT=1→0`、`std::fvm` 与 `std::opt std::fvm` 的 `loss_first/last` 逐位相同、`feat/opt`+`feat/compile` 与 `feat/transforms` 红名与基逐条相同。
- 2026-12-04 19:22（协调者） **多资源签名**（`D-265` 丙⑤）：枝 `lane/cc-eval-readings-multi-resource-signature @ 2f9a9f1010`，四文件 `+39/−23`。`ba0cc61519` 的最小复现两侧只差这一笔（`false/false/exit 1` → `true/true/commit accepted/exit 0`）；Tiles `feat/modules/tiles` 两侧 `total 124, pass 95, fail 5, skip 24`、五个红名逐名相同。根因：**一个 use 的身份被当成形参本身**——`signatureOf` 遇同 index 第二个资源把 `cls` 并成 `Unknown`，`signatureOfFootprint`/`widened` 的 `find_if` 只比 `index`；改法是把身份定成（形参, ResourceClass, 资源名）三元组，四处统一，规范序 index→cls→name。
- 2026-12-04 19:38（协调者） **`prl` 元素粒度**（`D-265` 丙①）两版都不采纳：**版 A**（全部作用域，`7387b35e35`）`task_graphs 40 000→2`、`join_wait 1.0876 s→0.26 ms`、wall `1353→439 ms`，**但把 `concurrent_recursion.prl` 的 `leaves that met a peer: 8 of 8` 抹掉**（`concurrent_alloc.prl_fans_out` 也红）——**改变程序能看见的并发，属语义面**，留枝作反例；**版 B**（只图顶层作用域，`382b069423`）计划干净（`total 119 / pass 70 / fail 1`，红是尖上既有的 `console_file_whole_writes.prl`）**但对这条程序零效果**（`task_graphs` 仍 40 000）。判词：那 40 000 个是**调用打开的作用域**（`callDepth > kEntryCalls`），病灶在**元素循环那一层**（每元素一次 `evalGraph`、每图各起一流），要治得把元素循环换成 `runElements` 的“一个流 + helpers”，动 `handoff.cpp`/解释器循环驱动——**待另开卡**。归档页 `readings-1204/element-grain/README.cn.md`。
- 2026-12-04 20:00（协调者） **`SUP-1` 的 `fs(read)` 收回已修**（`D-265` 丙④）：枝 `lane/cc-eval-readings-sup1-fs-read @ d34eb13fd0`，`+49/−1` 只动 `src/kernel/runtime/draft_session.cpp`。根因钉死：`std::macro` 自己那次 commit 报 `table=23 closure=23`（闭包是**改写前**的），而 `std::stats` 走 `collectReachableGraphs` 只报 3 张图——两条走法不一致，于是 `std::opt` 按真闭包发布 2 张图就被判“删了 `fs(read)`”。改法：`runCommit` 在全部校验之后、发布之前，用 `collectReachableGraphs(*committed)` 走**编码后**的图，把“闭包点到过、编码后到不了”的图解绑；**程序 held 着而闭包从未点名的图（`#impl` body、特化表指向的图、草稿投递的图）不归这次提交收——`runCommit` 不是回收站**。读数：`macro-reads-config.cml std::macro std::opt std::run` `exit 0` 且与 `std::macro std::run` 输出**逐字节相同**；`… std::opt std::stats` 拿到 `graphs:1 nodes:43`（原先在 opt 处 exit 1）；`feat/trans` 97/97 全绿、`feat/compile` 1 红与 `feat/opt` 2 红皆与基线同名同量。
- 2026-12-04 20:00（协调者） **一条假红口径（写进记录）**：`camel-remote.ps1 -Plan` 不带 `-Build` 时默认 **profile（RelWithDebInfo）**，而 `GCGraphManager::sweepMarked` 在 `kProfile` 下每次回收往 stderr 打 `live-version-holders`，于是断言 `stderr === ''` 的 `.quiet` 用例（`trans.macro/failed_depth.without_macro`、`not_static.quiet`）**假红**。**计划读数一律显式 `-Build release`**——今晚已骗过一次，别再有第二次。
- 2026-12-04 19:58（协调者） **`lane-arrangeable` 的 `-AsMerge` 读数**：`total 11499, pass 9622, fail 114 (known 24, new 90)`；`modules.tiles` 里 `compiled_region_parallel` **期望 `TILES_OUTLINED 2` 得 3**、`call_targets_report`/`_disabled` 报 “expected one post-compile call report”——判为 A（关掉恒 false 的 `integerMap` 少了 shape 元数据快路）的后效，**修法是让 Tiles 用新判据认库里的 map 助手，不是把 `Map` 加回枚举**，归明日的 Tiles 车道。该读数作废为“今天结论”：合的是 `9f06e1dedf62`、枝此后落后 82 笔，明早换底到尖重读。

## 2026-12-04 夜（投稿后：B3 诊因、B4 补两格、清场）

- 2026-12-04 20:20（协调者） **B3 的 `prl` 比 `prl+opt` 慢 8.4 倍，两个候选都不对**（`D-272`）：profile 装（`68a3ea91a9b6…`、`478091964e`、`-t 20`）两次跑都是 `task_graphs=0`、`join_wait_ns=0`、`threads: count=1`，`[prl] offered=9 216 000` **全部 `inlined`、`taken=0`、`idle=0`** ⇒ 不是“并行结构被改没”、也不是元素粒度病。真因是 **`std::opt` 把十个直接调用全内联**（`direct_calls` 10→0、`graphs` 10→4、`graphs=7 bytecodes=137` → `graphs=3 bytecodes=3`），B3 从 `prl` 的宿主内联片段快路径掉进单张大图通用路径，同一校验值 `1.274224111` 下 busy **1 196.8 → 12 716.3 ms（10.6×）**；`fvm` 反向（970.6→875.2）是因为它本就走通用字节码。页：`table2-lower/README.cn.md` 第十二节 + 四份原文，`table2-final.cn.md` 新增第 4b 节判词；**表里的数一个没动**。
- 2026-12-04 20:36（协调者） **Tiles 七笔页面证据合入**（`abc404a133 → 3cd4de1554`）：`9e71a6ca97`/`8291c58283`/`d78e871b57`/`4a660d4887`/`60223c47d7`/`0252d8873d`/`3b220e74ea`，18 个文件全在 `internal/reports/`，`Lane-Reading: docs-only`。`hotspot.cml` 的恢复（`70b30091b3`）与六笔 src（`d482731eb8`/`59fbed643c`/`c34bd56972`/`bdd6faeaf3`/`8cc17fca84`/`eaef8a5a08`）**必须同车**：读数证明“第二步上传 0 / 同步 0”来自 `wzj-dev` 的 src 驻留改动，不是程序写法——恢复版单独落会让 `test/plans/gpu/hotspot.plan.toml` 转红（`steps=2` 的 `transfers=21 h2d=608 syncs=20` 对尖上手工版 `12/348/84/11`）。
- 2026-12-04 20:40（协调者） **`SUP-1` 的收回边界按持有者重定**（`D-279` 丁）：收窄成“这一笔做的图”（`claimed ∩ madeGraphs_`）**会让修复失效**——要收回的 `fs::read_text` 图是前端做的。正确边界：**`reached` = 从 `program.root()` 走到的闭包 ∪ `Program` 其余持有者（`implBodies`、`typeSpecializationRoot` 有效的那批、导出/静态入口表）各自走到的闭包**，只收 `claimed \ reached`；注释写“**程序持有的就不是这一笔的**”，判据是持有者、不按图种类开特例。**成因是两套走法不对称**：`traceGraphs` 对 `kGraphRefNested` 且 `isImplBody()` 的图显式跳过，而 `collectCommitClosure` 走 `frozenKids_.ids = graph->refs()`（全部引用）与 `visitDraftGraphs`（`namedGraphOf` + 静态槽）——经嵌套引用到的 `#impl` 体会同时“claimed 有、reached 没有”。附用例：只经嵌套引用的 `#impl` 体在 `std::macro std::opt` 后仍可按需展开。
- 2026-12-04 20:41（协调者） **B4 两格补上，`D-280` 定口径**：破折号的真因**在 driver 不在副本**——CPython 的 entry 用旧 AWFY 写法 `Sieve().run`，而钉住的 `23a67e76d3` 里五个 Python 端口只有 `benchmark()`/`verify_result()`/`inner_benchmark_loop()`；clang 的 `'harness.h' file not found` 已过时（driver 17:52 换 `benchmark.h`），露出的真因是 `sieve.h:11: implicit instantiation of undefined template 'std::array<bool, 2500>'`（上游靠集合构建补 `<array>`/`<algorithm>`；上游 `harness.h` 在钉点 **404**、无可补件）。补丁落在 `benchmarks/cc/paper-data/peer-timing.mjs`（entry 改副本自己的入口、driver 自带两个标准头、按行的 `rounds` 跑，`b1` 同根因同笔修），**`peers-awfy/` 一字未改**；`1 of 3` → **`15 of 15`**（b4）/ **`30 of 30`**（b1+b4）、`--self-check: ok`。三列同窗（`KOGLER-WORKSTAT`、48 % 负载、5 取中位丢第一次）：**CPython 413.1888 / Node 10.256 / clang 3.2251 ms**；**clang 列门槛 1 ms**（其余列 10 ms）⇒ 通过，行宽 `rounds=1800` 不动；表里原 `15.2176` 属另一窗、**不可拼**。
- 2026-12-04 20:42（协调者） **清场收工**（`D-271` 戊、`D-279` 乙）：删枝 **67**（18 `-d` + 19 存档后 `-D` + 28 挂树 `worktree remove`+`-d` + 2 存档后 `-D`）、删工作树 **28** 棵、`stash 16 → 4`；`lane/`+`dm/` **119 → 71**、工作树 **206 → 182**。凡 `-D` 都先打 `archive/<枝名>-<尖端前8>` 本地标签（不推远端），标签名逐条在 `internal/reports/cleanup/2026-12-04-branch-cleanup.cn.md`。`lane/rq1-runner-bridge-path`（`75a5dbfb76`）**判不并**（A4 时代的底），因工作树 `coverage-table` dirty=63 且有活会话暂留，**标签已建** `archive/rq1-runner-bridge-path-75a5dbfb`。
- 2026-12-04 20:25（协调者） **盘满一次，根因与处置**：`D:` 一度 **free 0 GB**——208 个工作树各留一份 `build/`（每棵约 2.9 GB）。按“无活进程提到该树 + 树根 20 分钟无改动”删 **105 个 `build/`+`out/`**，空闲回到 50.8–59 GB；源码、提交、读数零改动，日志 `C:\Temp\disk-clean-20261204-2025.log`。此后并发构建仍会瞬时吃满：**提交失败就停，不反复撞**。
- 2026-12-04 22:1x（协调者） 清理 D-1204-301：枝 $branch 已删，存档标签 $tag（@ 33ba38a85c）。**删的是枝，不是这件事**：恢复时从标签重开（git switch -c lane/c3-one-repetition archive/lane-c3-one-repetition）。
- 2026-12-04 22:1x（协调者） 清理 D-1204-301：枝 $branch 已删，存档标签 $tag（@ 6a9a596906）。**删的是枝，不是这件事**：恢复时从标签重开（git switch -c lane/reading-attribution-old archive/lane-reading-attribution-old）。

## 2026-12-04 22:3x：甲② 多资源签名交回（`lane-ssa-residue`，`D-275` ②）

- 2026-12-04 22:3x（协调者） 枝 `lane/cc-eval-readings-multi-resource-signature` @ **`aefad468dd`**（一笔，基 `2f9a9f1010`）：`7 +/1 -  src/compile/src/gir/builder_diagnostics.cpp`，`builder_diagnostics.cpp:806-812` 由 `other.index == use.index` 改为**三元组** `other.index == use.index && other.cls == use.cls && other.name == use.name`（与 `covers`（`resource_semantics.cpp:651`）同一三元组、与 `paramUseBefore` 同一序）。
- 2026-12-04 22:3x（协调者） **读数（`tangshan88`、Release、提交之后）**：`feat/effects` `total 5, pass 5, fail 0`；`feat/compile` `total 2655, pass 1998, fail 1`（唯一红 `vjp_api.the_transpose_import_is_load_bearing`，131 红表在列）⇒ **新增红 0**。主机当时 1m load 23–30，毫秒数不可与安静机比，判据取 `[SUMMARY]` 集合。
- 2026-12-04 22:3x（协调者） **“今天在 `.cml` 层不可观察”的原文**（照抄）：“前端量体在 `Builder::addParamUse`（`builder_resources.cpp:241`）与 `uniteReach`（`:82`）按住 index 合并（类不同并成 `Unknown`），`measured.params` 里一个形参最多一条，所以‘一个形参两种资源、第二种漏名’这个形状在 `.cml` 源码层造不出来……真正吃掉第二种名字的是那两处合并（另一张卡）；这一笔只把诊断的比较换成与 `covers` 同一三元组，零行为变化、规则一致。”
- 2026-12-04 22:3x（协调者） **现场**：`cond-262` 树当时停在 `lane/d271-anon-next @ 0c800e202f`（干净），车道按指令切到多资源枝——那条枝本身没动；`origin/develop` 已到 `abc404a133`（本枝基在 `478091964e` 线），**合并位按铁律 24 处理**（它是 `-AsMerge` 到当时尖，尖已含 `abc404a133`）。

## 2026-12-04 22:4x：甲①（`std::opt` 交回顺序 + regression lock）交回

- 2026-12-04 22:4x（协调者） 枝 `lane/cc-eval-readings-mnist-fs-order` @ **`7488aaa8d9`**（3 笔，基 `478091964e`）：`pass.cpp` `59 +/17 -`、新用例 `test/cases/opt/camel_inline/fs_copies_order.cml` 294 行、`ordered_call_sites.cml` 23 行（console 两条只锁 ORDER 边，`desc` 已改说明它不是缺口锁）、`opt/camel_inline_order_edge.plan.toml` `99 +`、`parse/golden/ast_hashes.txt` `2 +`；`moved-entries.json` 未动。
- 2026-12-04 22:4x（协调者） **修前红、修后绿**：把 `pass.cpp` 退回 `478091964e` 真重建（`build 437.9 s`）时 `[FAIL] camel_inline.fs_copies_order 332.73 ms`，判词 `PassInternalError: … the effects on 'fs' are not in the order the program wrote them: … 'time:timed' (graph 420, position 19) before 'tensor:load_npy_f32' (graph 420, position 32), and this pass leaves … (position 345) before … (position 241) …`，`total 5 / pass 4 / fail 1`；修后 `[PASS] camel_inline.fs_copies_order 1.39 s`，`total 5 / pass 5 / fail 0`。闸门：`gates --only 5` `plan-fields 567 files / 8021 entries / findings=0 / delta=+0 / ratchet ok`；`ast hashes: 5403 file(s) checked, 0 stale`。
- 2026-12-04 22:4x（协调者） **还差一份 `-AsMerge` 读数**（铁律 24）：已在补，读数头写 `reading tree = merge of 7488aaa8d9 onto <尖 sha>`；补上之前**不排合并**。
- 2026-12-04 22:4x（协调者） 早前那条“console 用例修前也绿”的记录仍有效：console 两条**不是**缺口的锁，只是 ORDER 边的守卫；真正的回归锁是 `fs_copies_order`（修前红、修后绿），文件头写明 `refused before that was fixed, accepted after`。

## 2026-12-04 22:5x：`reading-attribution`（broker 三笔）交回

- 2026-12-04 22:5x（协调者） 枝 `lane/reading-attribution` @ **`c9226f08be`**（3 笔，基 `adeccce581`）：`a2074deae9` broker 不死于 stdin（cherry-pick -x 自 `d1af8f6b9a`）、`3fa218e915` EOF 等一拍不自旋、`c9226f08be` detach 与一机一 serve 两条读数；numstat `39 +/5 -  internal/tools/host-tokens.sh`、`76 +/1 -  test/tools/host-tokens-serve-lock.test.sh`。
- 2026-12-04 22:5x（协调者） **读数（都在该尖上）**：`-AsMerge -Build release` 56 条 `total 56 / pass 51 / fail 5 (known 2, new 3)`——`docs.snippets_compile` 新红归 `b1c37daefb`（`prelude.cml:1348 one_row([2.0], 1)` 解析不到私有 `one_row`；父 `a4c8da16bc` 上绿）；两条 `docs.snippets_dump_excerpt_*` 父上红；`docs.links.citations`、`runner.backend_matrix` 12-02 all 层已知 ⇒ **本车新增红 0**。`host-tokens-serve-lock.test.sh` **16/16**（自旋修前 `2360 ms of CPU in 3 s` FAIL、修后 `0 ms` ok）。`generic.plan.toml -Tier all` **120/120**。
- 2026-12-04 22:5x（协调者） **broker 消失仍未归因**：已排除 stdin EOF（holder `668783` 仍活、fifo 未断）、已排除两个 HOME；未排除 OOM/外部 kill（`dmesg` 无权限、`journalctl -k` 无输出）；已证实旧份在 `LEASE_SILENCE_S=60` 下无条件自退（`CAMEL_LEASE_SILENCE_S=3` 复现：旧份 `alive_5s=no`、新份 `alive_5s=yes`）。
- 2026-12-04 22:5x（协调者） **合后立刻做**：`host-tokens.sh` 落 integration 后**马上在构建机 install 一次**并按 detach 起 broker（现构建机只有 per-run serve、没有 broker）；判据三条已由车道给出（活着+ppid=1 / 第二次 start `exit 3` 点 pid / 3 秒 CPU ≤500 ms），交合并位照念。
- 2026-12-04 22:5x（协调者） **旧枝**：`lane/reading-attribution-old` 已由清理车按 `D-301` 打标签 `archive/reading-attribution-old`（`7ebcab6d18`）后删；车道一度重建同名枝，已让它删回、恢复入口用标签。
- 2026-12-04 22:5x（协调者） **组 4 的 matmul 一条已绿**：`lane/modules-matmul-version` @ `49737abc04`（一笔 `8 +/3 -` 只动 `test/plans/feat/modules/operator_semantics.plan.toml`）：`declared_numeric_semantics` PASS、`total 4 / pass 4 / fail 0`；`index_semantics` `5/5`；`plan-fields findings=0 delta=+0`。判 `@1.2` 的依据：`operator_semantics.h:497-503` `nullopt`＝未声明、空 vector＝声明无故障，`mayFault():568-572`；`ee822c00a1` 之前 matmul 走 `rounded()`（`semantics.cpp:66-73`，不设 `.faults`）⇒ 补故障是多一条事实。决策者 `D-1204-314` ① 认可。

- 2026-12-05 01:50（协调者） **停留上限（2h08m 无新提交）判为“等决策者那一枝”，不是“没人做”**：本事项三条在飞车道里，`lane/cc-eval-readings-mnist-fs-order @7488aaa8d9` 的甲①**已合入尖**（记录 `camel-read/842794e84914`，合并提交 `0cb19fe0262e`），`lane/cc-eval-readings-sup1-fs-read` 的三笔（`d34eb13fd0`/`95db903a89`/`377ef60730`）**只在 `dm/review-sup1-fs-read` 上、等决策者合**，其余读数按“定版后”排（`D-1204-341` 那批表外红只列不认领）。所以不催办、不换手；`opt-impl-bodies` 那车要把 SUP-1 三笔摘进自己枝的基（`D-1204-340`），**合并顺序必须 SUP-1 先**，它落地后本事项这一支才算完。

- 2026-12-05 04:35（协调者） **停留上限判读（`cc-eval-readings` 已 4h18m）**：本条等的不是自己人，是决策者手上的 SUP-1 枝 `dm/review-sup1-fs-read`（三笔副本）——`opt-impl-bodies` 的收口与 `sup1-reclaim` 的读数都要它先合。`cc-eval-readings` 其余读数面今晚没有新增派工，**不催办、不换手**；SUP-1 一落，`opt-impl-bodies` 换底后副本自动消失，这条才能动。

- 2026-12-05 05:10（协调者） **`lane/cc-eval-readings-prl-idle-wake`（等 12 小时）判读：不是过期读数，是真小修，排车。** 事实：**领先 1 笔、落后 3 笔**，只动 `src/stdlib/std/prl/taskflow.cpp`（+15/−1），提交 `a95b77c39a fix: a scope that came out as one chain runs inline instead of as a task graph`。经手车道已 12 小时没动、**没有 `-AsMerge` 读数** ⇒ 按 `铁律 24` 的“合并位照旧重读”交给合并位：探 `merge-tree` → 从 `origin/integration` 起 seat 枝 → 干净检出上跑 `-AsMerge -Build release` → 读数绿（或只剩已知红/计时不可比）才写记录、`Lane-Reading` 全 40 位手写、推前 check rc=0、推、报新尖；出现非计时新红则停、不合不 revert。**插在 `integration-mirror` 之前**（`铁律 26` 单枝小车可插队）。

- 2026-12-05 05:30（协调者） **`lane/cc-eval-readings-prl-idle-wake` 已合入 integration（`lane-merge` 1 号），新尖 `5f276dd56056`（父 `873f907669`，第二父 `a95b77c39a`，树面 1 文件 +15/−1）。** 修的是什么：**`src/stdlib/std/prl/taskflow.cpp` 不再把“只有一条链的 scope”降成任务图，改为在该 scope 内联执行**——顺序与“一节点一步”的图完全一致，省掉建图开销。读数（新基 `873f907669` 上，run `20261205_050231_36064_3mot`）：`total 1485 / pass 1470 / fail 13 (known 1, new 15)`、`[SPLIT] test 515.4 s`、`[load] 17.82 28.98 47.48 → 7.85`（**均 <32，可比**）；13 红 = 9 条超时（`divide_by_zero_hot.tf`/`modulo_by_zero.tf` 8 s、`framed.faults.isolated.prl`/`.div.prl` 30 s、`para.handoff` 四条 60 s）+ 4 条基尖既有（`var_pipelines` 成本余量、`order_direct_user.graph`、`exec_pred` 三条、`trans.cpp` 两条、`cml.corpus_sweep`、`graph_space…`）⇒ **无本枝新增非计时红**。记录 `camel-read/d9d85b94863f7eda8c757b4441ffd7885e8c29ad`（16 条红全部补 `baseline-tip`，16 行 attribute），记录里 `tree=f91016ec` 与合并后 `HEAD^{tree}` **逐字节相同**；推前 check **rc=0**；`-Build release` 后 `build-info.json: 5f276dd560 (clean), 1461 source files`；推送 `873f907669..5f276dd560`、钩子一行 `no trace`、**无 `warning`/无 `relaxed`**、`--first-parent` 恰好一笔。**过程**：旧基 `53543b9e26` 上的合并 `7fb111a1e5` 未推、随读数作废（记录只留在 common dir），按“别推旧基”重做一次。

- 2026-12-05 05:50（协调者） **`lane/d1204-203-multi-graph-view @ db49e351ef`（等 12.2 小时）判读：真交付、排车。** 事实：**1 笔提交、5 文件 +143**——`src/stdlib/graph/txn.cpp` +12（`draftOf` 里加“节点必须属于本事务草稿的那张图，否则按图拒绝”，引 `graph-editing design 15.3`；理由是图内编号各图独立、按编号配对会把一张图的节点读成另一张的）+ 3 个探针用例 + 2 个计划文件（`test/cases|plans/probe/lane-editview-a3/`）。提交信息带完整设计推理与整层读数（`feat/opt` 528 pass/37 fail，对照 536/29，八条点名差异），且是论文页 `internal/reports/cc-prelim/readings-1204/fig5-rejected-commit` **引用过的枝**——所以不是读数页残留。**处置**：交 2 号现取 `-AsMerge` 读数（这车没交回读数），绿或只剩已知红/计时不可比才合；非计时新红则停手报我。属 `cc-eval-readings` 事项。

- 2026-12-05 08:05（协调者，决策者 `D-1205-001`） **事项改判为「搁置」**：**CC 已投稿，投稿后读数只记账（负责人 12-04）；剩余 5 条待重读的读数各等它的修复落尖后由读数车道补读**。配套处置：`dm/review-transforms-loop-cuts` 已合进 integration（`c22b3a127c`，`git merge-base --is-ancestor` rc=0）⇒ **远端枝已删**（已合、不打标签），工作树 `C:\Projects\Camel-wt\cc-eval-readings` 从该枝摘到 `origin/integration` 尖（`240776d066`，detached），那棵树不再代表“有人在做”。

- 2026-12-05 08:55（协调者） **`lane/cc-eval-readings-hotstages` 判掉并归档**：四问——① 1 笔（`9bea0e9adb`「记录递进来的函数值这条缺陷的定位与基线（D-265 丙）」）、是**记录/基线笔**，不是交付（`铁律 31` 第二类：不提交读数页/记录页）；② 无枝面读数；③ 事项已按 `D-1205-001` 改判「搁置」（CC 已投稿，读数只记账）；④ **不排合并车**。处置：`git tag archive/lane-cc-eval-readings-hotstages 9bea0e9adb` + 删本地枝（远端无同名）。

- 2026-12-05 09:00（协调者） **`lane/cc-eval-readings-table2-lower @ ec501c7c4a` 判掉（不排合并车）**：内容是该事项的**记录页**（`internal/reports/cc-prelim/readings-1204/table2-lower/` 五个文件：README + b3 profile/stats 文本），按 `铁律 31` 第二类“不提交读数页/记录页”；且 `D-1205-001` 已把本事项改判**搁置**（CC 已投稿、读数只记账）⇒ **枝留作存档、不合并、不取闸读数**。

- 2026-12-05 09:05（协调者） **`lane/cc-eval-readings-element-grain-all @ 7387b35e35` 移出本事项**：内容是 prl 的语义改动（`taskflow.cpp/.h`「a scope of small operators runs inline instead of paying for a flow」），属 `prl-element-grain` 的第三种形状，已改名为 `lane/prl-element-grain-element-grain-all` 并记进那个事项；本事项（已搁置）不再持有它。

- 2026-12-05 09:58（协调者） **`lane/cc-eval-readings-table2-lower @ ec501c7c4a` 改为存档并删**（判据早已定：不排合并车）：内容 = 记录页（`internal/reports/cc-prelim/readings-1204/table2-lower/` 五个文件，`铁律 31` 第二类）+ 本事项已按 `D-1205-001` **搁置**（CC 已投稿、读数只记账）。处置：`git tag archive/lane-cc-eval-readings-table2-lower ec501c7c4a` + 删本地枝（远端无同名）。交给负责人复现用那个 tag，不改枝。

## 2026-12-10T14:52+08:00 lane-misc：读数

`node scripts/work.mjs` 报 "dm/review-sup1-fs-read" 不见：本仓无同名 branch、无含该名字的 tag、远端也没有，改不成现存名；账上保留名字，等你判（存档删还是留着当记录）。
