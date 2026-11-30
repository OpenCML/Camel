# 两个待裁：尖上一条不属于任何车的红；`opt.cml` 里那三个数字的归属

决策者 2026-12-01 要求把这两条压成一页（此前长消息在通道 30 秒处被截断）。两条都给了默认做法，推翻只需一句。

## 一、`coverage-table.json` 在 integration 尖上不可重生成

**读数**（在尖上，非本车）：

```
coverage-table: benchmarks/classic/binary_trees/main.cml is selected
  (every-file rule -> feat/parse/frontend.plan.toml) but its reason names no rule path
```

同一命令在更旧基线的主检出上成功 ⇒ **是尖上"Smoke plan for the benchmark programs"一类改动（`6eb559c101` 一带）引入的**：某个文件被 every-file 规则选进了计划，而选择理由里没有点名规则路径。

**影响**：任何要重生成 `test/selection/coverage-table.json` 的车道，在尖上都会红；`stdlib-reds` 已经撞上（它按"谁引入谁修"记录一行、不抢修）。

**默认做法**：车道不抢修（那会把别人的缺陷写进它的车），由你那边修；若要现在就修，我派 `misc` 那条工具车顺手做（一小时内的工具活，不开新枝）。

## 二、`opt.cml:529` 的 `4096`：引擎安全界，还是程序可写的遍参数？

**读数**（只读，未改代码）：

- `opt.cml:529` 是 `func expandable(g, n, remaining)`（L526–531）**判定表达式里的字面量**：`len(nodes(g)) + copy_cost(c) <= 4096`——不是 `with` 默认，也不是传参。
- `kMaxInlineOwnerNodes` 只有一层读者：`config.h:49` 当 `InlineRewriteConfig::maxOwnerNodes` 的默认值；实读在 `engine.cpp:1170`（超限即 `InlineDecline::OwnerSize`）与 `engine.cpp:1637`（进报告）；`onnx/exporter.cpp:5418` 把它设成 `max()` 是唯一例外。**没有任何遍参数能改它**。
- 同形的不止这一处：`8`（`smallSubgraphMaxComputeNodes`，`engine.cpp:185`）、`256`（`duplicationBudgetNodes`，`engine.cpp:1184`）与 `4096` 是**同一判据两份实现各写一个数**，`expandable`/`duplication_fits` 把 `InlineRewriteConfig` 的三个数各复写了一遍 ⇒ **只收一个会留两条同类的腿**。

**分叉**：

- **(甲) 不该变成程序可写的遍参数**：`maxOwnerNodes` 的注释说用途是"让被重写的图小到可分析"，是引擎/分析的安全界；程序能关掉它，最坏情况就没有上界（编译时间爆炸）。`onnx` 导出正靠 `max()` 开这个口，说明它本来不是给程序用的。
- **(乙) 造出处**：三个 `with <…: int = …>` 由两个 inline 声明写、两边读 args（`int` 标量能表达）——那就是把安全界变成旋钮，且声明面正挨着 `edit/view` 那笔的热区（`opt.cml:579-585`）。

**默认做法（甲）**：这一处**不动代码**，记为已知缺陷——"同一判据两份实现各写一个数（`8`/`256`/`4096` 三处同形），Camel 侧无声明可读"。**理由**：这道漂移有哨兵——`feat/opt` 逐例比对 `opt.cml` 与 `std::cxx::opt` 的 canonical 输出，两边上限不同会让结果分叉、被抓出来。真要接受程序调参，是截稿后的事，且必须**三个数一起收**。
## 决策者的答案（`D-1201-044`，原文）

> 一、coverage-table 不可重生成：现在就修，派 misc——覆盖面表是 CC 要的数，不能等。根因在产出处：plan-selection.json 里"每个文件都选某计划"这类统一规则（我在 dm/bench-smoke 加的 alsoEverywhere），给出的选择理由没有写出规则路径；修法是让这类规则的理由同样带上规则路径（与按路径命中的规则同一种理由格式），不是让覆盖面脚本放宽检查。配一条自测：改一个 `.cml`，选择结果里 frontend 计划的理由带规则路径。
>
> 二、opt.cml 的 8/256/4096：同意截稿前不动代码。但不记成"已知缺陷"了事：它们是内联这个阶段的旋钮，归属与已有的 growth_budget 一样——截稿后改成 opt::inline 的 with 参数、默认值在 Lang 里写一次；C++ 参照实现的默认值保持相等，由 feat/opt 的逐例比对守住。记进 perf 的"常量预算单一来源"那条，三处一起收。

**落实**：一已派 `misc`（急活）；二已记进 `internal/work/perf/history.md` 的"常量预算单一来源"，与 `growth_budget`/`constant_budget` 同一族，三处一起收。