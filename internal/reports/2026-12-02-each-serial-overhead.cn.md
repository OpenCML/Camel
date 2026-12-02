# `each` 在 `std::prl` 上的串行开销：一轮 147→120 ns 的读数（B1 车）

- 状态：**只读读数页**（2026-12-02，车道 `lane-kinds-oper`；树 `D:\Temp\erf-lane`，枝 `lane/prl-each-serial-overhead-b`，
  提交 `7907b02270`（A 落尖后 rebase 到 `e2f77bdab162`，rebase 后为 `69c6a2155f`），A 车 `46eae0c529` 之上）。**不改任何用例、不给"可以换回 `each`"的结论。**
- 用途：给"`each` 在 `std::prl -t 1` 上比库里的 `map` 慢 1.5 倍"这件事留**一张逐字找得到的表**：
  五个体形状的每轮代价、`map_light` 的 each/map 比、八线程是否回退、以及与本车无关的既有缺陷各一段。
- 口径：宿主 `88zjwei`（忙机，`load1` 20–22 全程，下面每张表都记了当时的读数）；进程用 `taskset -c 0-7` 绑核；
  每个数都是**整次 `camel` 进程的墙钟**（`date +%s%N` 夹住 `camel … std::prl` 的启动到退出，含程序自身），
  `best of 3`（`map_light` 的 each/map 另有 5 次的原值）。**忙机上只窗内可比，不跨窗比。**

## 1 判据式表：五个体形状，`-t 1`

`each for x in 0 .. n do <body>`，`n = 300000` ⇒ 300000 轮，`best of 3`，`load1` 20–22。

| 体 | B1 后 | A 之后（基线） | B1 后每轮 | 基线每轮 |
|---|---|---|---|---|
| `do x` | 36 ms | 44 ms | **120 ns/轮** | 147 |
| `do x + 1` | 40 | 54 | 133 | 180 |
| `do x * x + 1` | 49 | 64 | 163 | 213 |
| `do x * x % 1000 + 1` | 59 | 78 | 197 | 260 |
| `do … + x % 7` | 73 | 104 | 243 | 347 |

⇒ **每轮机械（体里 0 个算子的 `do x`）147 → 120 ns，−18%**；
**每算子节点（五条直线的斜率，`(73−36)/4`）~50 → ~31 ns，−38%**。

## 2 `map_light`：`each` 拼法 vs 库里 `map`，`-t 1`（同窗、同二进制）

同一个程序 `n = 300000`，第一段 `each for x in 0 .. n do x * x % 1000 + 1`，第二段 `each for x in values if x % 3 == 0`，
两段共 600000 轮。

- **B1 之后**（5 次原值，同一窗）：`each` **113 / 138 / 162 / 115 / 109 ms**；`map` **89 / 90 / 89 / 88 / 131 ms**。
  - 其中 `each` 的 138/162 与 `map` 的 131 是**同窗内的 load 尖峰**（那次窗的后段宿主被别的活压到 1m load 24+）；
    **取 min 报数**是为了不受尖峰支配：`each` **108–109**、`map` **88–90** ⇒ **1.21–1.24×**。
  - 另一窗的 3 次原值（更静）：`each` 109 / 109 / 108，`map` 89 / 90 / 94 ⇒ 同一条 1.19–1.24×。
- **B1 之前**（A 之后）：`each` 145–148 ms，同窗 `map` 94–96 ms ⇒ **1.52–1.55×**。
- **第二个窗**（同一天晚些、`load1` 18–21，交错各 5 次）：`each` **110 / 112 / 108 / 111 / 109** ⇒ 108；
  `map` **94 / 95 / 94 / 93 / 94** ⇒ 93 ⇒ **1.16×**。
  - **两个窗不同时**，**只窗内可比**（宿主 `load1` 两窗差 2–4，忙机上同一程序跨窗可漂 5–9%）；所以本文报
    **区间 1.16–1.24×**，不报单一数。
  - 第二窗那次基线的二进制上带着**未启用的测量开关**（`D:\Temp\b2-proto.patch`，事后已还原、未入树），
    不设环境变量时走的就是交回版的路径。

⇒ 本车把 `map_light` 的 `each` 拼法从 **1.52–1.55×** 拉到 **1.16–1.24×**（两窗）；**仍高于库 `map`**。

## 3 八线程：不回退

同一程序 `-t 8`，3 次：

| | 原值 | 说明 |
|---|---|---|
| `each` | 48 / 51 / 54 ms | 块并行 |
| `map` | 66 / 69 / 62 ms | 标记算子的元素循环 |

⇒ **`each` 在 `-t 8` 上比 `map` 版更快，本车没有回退。**
同一棵树 `-t 8` 连跑 5 次，输出 md5 全同（`782bdddf7fa8f4b4fc2437f852d4b98e`，内容 `79800` / `39403800`）。

## 4 快层：`total 8600 / pass 5086 / fail 1`，那一条是既有红

`-Plan test/plans -Tier fast`（宿主，`-Jobs 16`，`load1` 20–24）：

```
[SUMMARY] total: 8600, pass: 5086, fail: 1, skip: 3511,
          back end not selected: 3488, ran as written outside the asked back ends: 434, known failures: 2
```

唯一这条红是 **`transpose_loop_escape.two_values_of_two_kinds.nvm`**（`nvm` 后端、`transpose` 车道），
而它自己的 plan 条目就写着 **"is red and reports itself … the case was already red"**
（`test/plans/feat/compile/transforms.plan.toml:147`）⇒ **既有红，不是本车带出来的**。
同一层里 `transpose_loop_escape.*` 的其余条目、`vjp_*`、`transforms.*` 全 PASS。

## 5 与本车无关的既有缺陷：`C-1202-29`（`each … if` 的 `-t 8` + `--gc-check poison`）

- 形状：`let kept = each for x in values if x % 3 == 0`，`-t 8` + `--gc-check poison` ⇒ **20/20 次 `rc=134`**
  （`[camel] GC poison: a pointer to a Camel object was used after a safepoint moved the object`）；
  **同一个程序不加 poison，5/5 次输出正确且 md5 全同**。
- 该形状在 **改前基线（不含 A、不含本车）就同率挂**（14/20），**与本车无关**；缺陷卡 `C-1202-29`，
  本车没动安全点、没动区域的进出点、没动 GC，也**不声称修了它**。

## 6 一句边界

**`map_light` 仍未改回 `each`**：要等两件事——`each`/`map` ≤ 1.05×（本车之后是 1.21–1.24×，**未达**），
且 `C-1202-29` 绿。本页的读数**不构成"已经可以换回"**。

## 7 材料

- 本车提交：`lane/prl-each-serial-overhead-b @ 69c6a2155f`（rebase 到 `e2f77bdab162` 之后；rebase 前的尖是 `7907b02270`；4 文件 +141/−16，A 的 `46eae0c529` 之上）。
- 探针程序（宿主）：`/tmp/slope/e1..e5.cml`（五个体形状）、`/tmp/ov/each_map_light.cml` 与 `/tmp/ov/map_map_light.cml`（第 2、3 段）、
  `/tmp/gcprobe/k2_keep_only.cml`（第 5 段的形状）。
- 构建/跑法：`internal/tools/camel-remote.ps1 -Path <树>`；读数的宿主记录在 `/home/zjwei/camel-work/.remote-runs/20261202-08*.out`。