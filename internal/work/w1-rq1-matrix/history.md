# w1-rq1-matrix

## 2026-11-30T16:26+08:00 初步版（`lane-ssa-residue` 交）

页：`internal/reports/2026-11-30-rq1-camel-column.cn.md`（原稿在 `D:\Temp\w1-rq1\`，已原样搬入）。

- 提交 `ae852e3c0b`（工作站 Release，`build-info.json` 1505 源文件、clean）；窗口 **16:03:31–16:25:28** 一次跑完三列；**绑核 `2,3`**、High、高性能电源计划（`8c5e7fda…`）、28 逻辑核；`[load]` 72 样本，queue 0–2、cpu 3.6–35.4%（均值 13.3%）。
- 12 程序 × (`std::fvm` / `std::jit` / `std::cpp`) × 3 次，**全部 `same`**；尺寸取 `benchmarks/rq1/matrix/programs.tsv` 的 bench 列；`std::cpp` = `std::cpp std::nop` 后 `clang++ -std=c++20 -O2 -ffp-contract=off`。
- **四条形状（初步，不下结论）**：① cpp 在 11/12 个程序上最快；② `b4 sieve` 是唯一 cpp 更慢的（968.6 → 1,882.1 ms，≈1.9×），jit 与 fvm 几乎同速；③ `c4 pfib 43/25`：fvm **52.9 s** vs jit **1.58 s**（≈33×），本轮最刺眼；④ queens/nbody 三列差距最小（jit 仅快 7–13%）。
- **缺口**：无 `std::prl` 列、无 `std::opt`（opt=1）列；外部参照属 W7。定版要等 12-03 20:00 冻结后按 W1–W11 口径重跑。

**下一步**：`std::prl` 列我批了（5–8 分钟一列，等格 1 的 `ssa-path` 两红转绿之后补）；`opt=1` 列暂不做（它改的是优化流水线，不是"哪个后端跑"，与本文表格的问题不同）。

## 2026-11-30T17:45+08:00 协调者：两条 traces 枝清账（不换底，已归档删除）

`lane/traces-tools@9d10621c3a`、`lane/traces-prose@74f4cc37fc` 与已交付并进队的 `trp-tools3@05502d1f3d`、`trp-prose3@a47fb497d1` 是**同一件事的两套切法**，两套都落就是重复落地。

- 归档 tag（本地）：`archive/traces-tools-20261130` = `9d10621c3a`、`archive/traces-prose-20261130` = `74f4cc37fc`；两条枝已删（`lane/traces*` 计数 3 → 1，余 `lane/traces-tools2` 不属此事）。
- 内容不丢：两个 tag 从尖各走得出 7 笔（60 文件 / 193 文件）。
- **覆盖对照（提前做掉，trp-* 进车时用）**：被删两条枝文件并集 **253**，`trp-*` 并集 **252**；旧枝有而交付没有的**正好 2 个**，就是那两页记录（`sampling-by-name.cn.md`、`comment-trace-cleanup.cn.md`，按规则 31② 本不该进读数枝）——**其余全部覆盖，没漏**。`trp-*` 多出的唯一文件是 `test/plans/feat/parse/golden/ast_hashes.txt`（把 90 个 `.cml` 注释改动带起的 AST 重录，按"生成物随因"藏在自己的因提交里）。
- 两页记录的落点：`comment-trace-cleanup.cn.md` 已在尖；`sampling-by-name.cn.md` 由协调者救进文档批并已推上尖（`396aa1d3e4`，`git cat-file -e origin/integration:internal/reports/sampling-by-name.cn.md` exit 0）。

## 2026-11-30T19:27+08:00 协调者：阶段

→ **作废**。并入 cc-eval-readings（决策者 D-1130-311 第 2 条：同一条测量线分九个只会让"没人经手"虚高）；读数原文留本页，事项状态随新事项走。

