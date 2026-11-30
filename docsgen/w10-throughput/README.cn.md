# W10 —— `view`/`edit` 与规则匹配器编译成原子算子后的匹配/改写计数

这一页只放**计数侧**。时间列一律留空，注"工作站静窗口（W4）"：按 `D-1130-200`，构建机不量时间。

## 列与档位

```
rule_set,size_band,case,nodes,matches,rewrites,elapsed_ms,matches_per_s,rewrites_per_s
```
- `size_band`：`lt100` | `100_1k` | `1k_10k` | `gt10k`
- `rule_set`：仓库现有名字，照抄（`opt::fold`、`opt::cse`、`std::cxx::inline`）
- `elapsed_ms`、`matches_per_s`、`rewrites_per_s`：**空**，工作站静窗口补

## 为什么 `matches`/`rewrites` 两列现在是空的（不是漏填）

`git grep -nE 'rewrites|matches|folded|hit' -- src/stdlib/opt.cml src/stdlib/std/cxx src/stdlib/std/rulesets`
命中的**全是注释与文档**，没有一处是计数出口。`std::stats` 的出口是
`GRAPH_STATS {"graphs","nodes","edges","opers","direct_calls",…}`（`src/stdlib/std/stats/stats.h:7`），
也**没有**"匹配/改写次数"。⇒ 按约定：**两列留空并注"无现成出口"**，不为此加计数器（那是另一格）。

## 可观测代理（诚实下限）

`matches`/`rewrites` 缺失时，用同一用例**前后两次 `GRAPH_STATS`** 的差作为"改写了多少"的下限：

```
rewrites_proxy ≈ nodes_before − nodes_after      （节点的减少量）
opers_proxy   ≈ opers_before − opers_after       （算子的减少量）
```
口径：`camel <case> std::stats <pass> std::stats std::nop` 之类，同一跑里读两行 `GRAPH_STATS`；
这不算"匹配次数"（匹配了但没改写的规则不会出现在差里），所以只作**下限**，摘要页会这么写。

## 覆盖与仍缺的

- 规则集：`opt::fold`、`opt::cse`、`std::cxx::inline`（三个现有名字）
- 规模档：四档齐全；`case` 与 `nodes` **待填**——每档要挑 `test/cases/` 里节点数落在该档的最长用例，
  这需要一次按档计数（构建机、只读）；**若某档（尤其 `gt10k`）没有现成用例，就照实写"该档无现成用例"**，
  不造用例。
- 仓库现有用例 4363 个（`test/cases/**/*.cml`），足够挑 `lt100`/`100_1k`/`1k_10k` 三档的可能性很大；
  `gt10k` 待确认。

## 不写的东西

不写吞吐结论、不写快慢、不写跨档比较；这一页只回答"数对不对、覆盖到哪"。