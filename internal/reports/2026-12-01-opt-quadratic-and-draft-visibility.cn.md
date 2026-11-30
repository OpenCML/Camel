# Lang 优化器的规模缺陷：平方级的骨架，与"同一 draft 里读不到自己刚写的值"

**结论一句**：`opt::fold` 与 `opt::cse` 在加法链上呈平方级增长，缺陷在**骨架**（每轮全图重扫 + 每轮一次提交）而不在语言；
"一轮内跑到不动点"这个最小改法**不成立**，因为同一 draft 上连续替换之后，`replaced()`/`foldable()`/`evaluated`/`constant_bytes` 读到的是**旧值**；
修法要改成"按源图拓扑序 + pass 自己记 `folded`"，属重设计，冻结后做。

## 1 读数：同一条链的前缀

同一条加法链（`let v0 = 1`，随后 `let vN = v(N-1) + 1`，节点数 ≈ 2N+4）的四个前缀。
**构建机只判"返回/不返回"，这些秒数是构建机读数，不是计时基线**，只用来判断"有没有卡死"与"规模翻倍时代价翻了几倍"。

| 档位（N / 节点数≈） | `opt::fold` | `opt::cse` |
|---|---|---|
| 1k / ~2004 | 返回（CPU 8597 ms） | 60 s 未返回 |
| 2k / ~4004 | 60 s 未返回（CPU 已达 35601 ms） | 60 s 未返回 |
| 4k / ~8004 | 60 s 未返回 | 60 s 未返回 |
| 8k / ~16004 | 60 s 未返回 | 60 s 未返回 |

- 1k 的 `fold` 在计划里被判 FAIL，原因是运行器的"4× 余量"规则，**不是不返回**；这条区别在读表时不要混。
- `fold` 在 **1k→2k（规模 ×2）上 CPU 由 8.6 s 涨到 ≥35.6 s（×4.1）** ⇒ 至少 **Θ(n²)**；
- `cse` 在 1k 就压线不过，**比 `fold` 更差**。

另：10 004 节点的 5 000 条链上，`opt::fold` 与 `opt::cse` 在 120 s 预算内都不返回（手动到 600 s / 20 min 仍未返回），而 `std::cxx::inline` 是唯一返回的（`10004 → 10004`、`opers 5001 → 5001`、Δ0）。

## 2 超线性的那一步

### 2.1 Camel 侧

- `src/stdlib/opt.cml:369-373` `fold_rounds`
  ```
  let d = open(f)
  let changed = fold_round(all_nodes(graphs(d))->filter<evaluated>, budget)
  return if changed then committed(d)->fold_rounds(budget) else abandoned(d, f)
  ```
  每轮**把整个函数图重扫一遍**找可折节点，然后**递归**下一轮。加法链每轮只折得动最里面一层 ⇒ **轮数 Θ(n)**；
  每轮 Θ(n) 扫描，且每轮 `committed(d)`（`:356-358`）**提交一次、把整个程序重编一份** ⇒ 总 **Θ(n²)**。
- `src/stdlib/opt.cml:197-199` `cse`
  ```
  return if graphs_of(f)->any<graph_has_hit> then merge_hits(f)->cse else f
  ```
  同一形状且更贵：先用 `graphs_of(f)->any<graph_has_hit>` **整图扫一遍**只为问"有没有 hit"，再 `merge_hits(f)->cse` 递归，每轮同样全扫 + 每轮一次提交。

### 2.2 C++ 对照

`src/stdlib/std/cxx/opt/generic/generic.cpp#foldDraft`（该节自 `:109` 起，循环骨架 `:161 while (budget)`，`:195` 起按 `withInputsOf(id)` 逐节点）——
**同一个"一轮一遍、一轮一提交"的骨架**。所以这不是 Camel 独有的问题：两份实现是等价对照，**缺陷在骨架**。

## 3 同一 draft 里读不到自己刚写的值（探针结论）

**探针**：临时把 `fold_rounds` 改成"**同一个 draft 里连跑 4 轮**，然后只提交一次"，用例：

```cml
func main() sync {
    let a = 1 + 2
    let b = a + 3
    println(b)
}
```

跑 `opt::fold` 后读 `std::stats`：

```
GRAPH_STATS {"graphs":2,"nodes":7,"edges":4,"opers":1,"direct_calls":0,"indirect_calls":1,"closures":0,"branches":0,"loops":0,"eaches":0,"bytes":236,"specializations":0,"cycle_dropped_sessions":0,"graph_names":["__root__","main"],"macro":[f…
```

**判读**：若同一 draft 内的替换对后续轮次可见，`a` 在第 1 轮折掉之后 `b` 第 2 轮就该折掉，4 轮足够 ⇒ `opers` 应为 `0`。
实测 **`opers: 1`**（正是 `b` 的那个 `+`）⇒ **第一轮折掉一层之后，后面三轮读到的仍是旧值**。

⇒ `replaced()` / `foldable()` / `evaluated` / `constant_bytes` 在连续替换之后读到的是**旧值，不是本轮当前草稿**。

**这条事实的意义**：它否掉了最省事的那种修法。"一轮内跑到不动点"（循环体不变、只把递归换成循环）**不成立**；
要一轮内折多层，就得**不依赖 draft 可见性**。

## 4 两条候选与代价

- **（乙）按源图的拓扑序折，pass 自己记 `folded`**：初值不再用 `filter<evaluated>`，而是对 `all_nodes(graphs_of(f))`（冻结的源图）做**一次拓扑序**，
  只折"其操作数在这一轮的折叠计划里都已成已知常量"的节点，轮末一次提交；`put_value` 仍按逐值预算判定。
  这样**不需要读到本轮草稿**（要读的是本轮折叠结果，由 pass 自己记账）。
  代价：`src/stdlib/opt.cml` **60–90 行**，`src/stdlib/std/cxx/opt/generic/generic.cpp` **80–120 行**（两份必须逐字段相等）；
  真正的工作量是**拓扑序与 `regions` 对齐**——分支臂、循环体里的节点不能跨区域折。
- **（丙）不做**：本页的诊断（增长阶、骨架定位、逐值预算、draft 可见性）已足够回答"用 Lang 写变换要付出的代价"这一问；修法留给后续。

**决定：不做（丙）。冻结前改两份等价实现、重述可见性假设，风险大于收益。**

## 5 `budget` 是逐值阈值，不是累计记账

`src/stdlib/opt.cml:325-326`：

```cml
func put_value(n: Node, value: Node, budget: int) => bool sync {
    return if foldable(n) && constant_bytes(value) < budget then replaced(n, value) else false
}
```

`budget` 判的是"**被物化出来的那个常量值有多大**"，文档 `:378-381` 也是逐值说的（"这个 pass 允许物化多少字节的常量……超过它的值就留成构造它的表达式"）。
⇒ 一轮里折 100 个值、每个 100 B，与分 100 轮各折 1 个，**判定完全相同**；改不动点循环**不需要**任何"按轮累计"的记账。

## 6 判词

**缺陷在骨架不在语言；修法已定位但需重设计，冻结后做。**