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
| random | andom.cml:33 | 9 / 16 / 1 | |
| this | 	his.cml:11 | 0 / 1 / 0 | 最小 |
| fs | s.cml:26 | 1 / 16 / 0 | |
| hash | hash.cml:14 | 1 / 2 / 0 | |
| re | e.cml:19 | 2 / 7 / 1 | |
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
| rewrite | ewrite.cml:29 | 13 / 14 / 7 | |
| onnx | onnx.cml:33 | 4 / 6 / 1 | |

非模块目录 6 个（dup_probe、pyplot、python、ulesets、std、	est）；非模块顶层 .cml 18 个（prelude.cml:39 241 / 252 / 2、rray.cml:31 31 / 44 / 0、ules.cml:346 0 / 11 / 0、opt.cml:197 0 / 7 / 0 等，逐个计数见交回）。

**W9 缺口 29 格**：28 个模块的**运行时**导出算子数——口子在（camel inspect --ops <program>，scripts/check-operator-uses.mjs:78），但本机 out/latest/bin/camel.exe 是 11-27 17:10 的构建、与尖不同基准，按"混口径不算读数"记未取得；另 erify 的声明位置 1 格。

### W1 Camel 列（页 internal/reports/2026-11-30-rq1-camel-column.cn.md；源 D:\Temp\w1-rq1\cells-*.csv，各 36 行 = 12 程序 × 3 次，取中位）

补上页里只给区间/列级中位的：rontend_ms、startup_ms 四列各 12 格，std::cpp 的 	ranslate_ms/compile_ms 12 格。例：rontend_ms a4 = 11.2 / 11.9 / 10.9 / 11.3（fvm/jit/cpp/prl）、b2 = 35.5 / 33.3 / 32.7 / 32.7；startup_ms cpp 列普遍 4.6–10.6 ms，fvm 列 15.5–27.3 ms。

**W1 仍缺 12 格**：std::opt（opt=1）一列，需工作站按 un_cell.sh 跑；构建机上无可比读数。§5a c1 prl 那一格判**不可比**（5 次 44.4/49.7/41.8/63.3/41.6 s，窗口 load 3→73），证据齐、不是缺。

## 2026-11-30 21:4x 剩余读数缺口清成 13 行（`lane-stdlib-reds` 只读清点）

先标已闭合，免得表被看大：W1 主表 36 格 + §5a prl 12 行、W1 的 frontend/startup/translate/compile 72 格、W6 格数核对（**3300 对，2800 错**）、W9 的 27 个模块运行时算子数、W6「共用机制」一行（`internal/reports/cc-eval-w6/2026-11-30/SUMMARY.cn.md:68` 与 `w6-shared-mechanism.csv`：160 文件 / 76,383 行）。

缺口按"能不能现在量"分六类（每行在原表里带路径与行号）：
- **现在能**：#8 W6 的 16 条 "not attributed" 逐条归因 + 最小复现（只读 + 一次宿主构建，`progen.py diff/reduce`）；#12 W11 的 `inline_call(at)` 变体读数。
- **等今晚窗口**：#4 W2 的 E8 提交段计时（21:00–21:20）。
- **等工作站净场**：#1 W1 的 `std::opt`（opt=1）列、#2 W1 §5a `c1` prl 那一格（5 次 41.6–63.3 s、窗口内 load 3→73 ⇒ 不可比）、#9 W7 外部参照三列、#13 `perf.startup`。
- **等 12-03 冻结**：#3 W1 定版重跑。
- **决策已排除**：#6 `#jit` 增列、#7 `#gpu`/ORT 列、#11 W10 的"scale 无关"结论。
- **不适用**：#10 `verify` 两格——**`verify` 不是语言模块**，只是 `rewrite` 的 C++ 源码目录（`src/stdlib/verify/` 只有 `CMakeLists.txt`/`translate.cpp`/`translate.h`，它自己的注释就写 "It is not a Camel module … not a `.cmo`"）。没有"运行时导出算子数"这一列可填，因为模块不存在；**不写"缺"、不写"不可得"**（决策者 `D-1130-338` ③ 定的口径）。
- **缺的是定稿口径不是数据**：#5 W3 探针读数的整篇收口。

下一件取 #8（W6 十六条归因）——唯一"一次宿主构建即可收口、且直接决定 W6 结论能否落地"的缺口。`E8` 那格归 `lane-oper-shape-guard`（`w2-e8-commit`）。