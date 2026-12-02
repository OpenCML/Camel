# 占位

## 2026-12-02T11:32+08:00 决策者：阶段

立项，当前阶段：开发。

## 23:05 355d 当轮读数

- 读数头：`reading tree = merge of 355d6e8b88 onto 13f458962c as 5082b4e74d`，四段 `TREE clean`，load 93/100/103（计时不引用）。
- `smoke -Tier all` 10/10；`feat/trans -Tier all` 124/124（**C 类两条打印器已绿**）；`feat/parse` 135/135（**E 类 `ast_hashes` 两行已重录、`frontend.ast_*` 全绿**）；`feat/para` 135/135；**A 类（JOIN→BRCH 金标 + poison 派生）已重录全绿**。
- `feat -Tier fast -Backends all`：7463 / 7439 / 3（`benchmarks.rq1.b4_sieve`、`node_ports.branch_and_gate`、已知的 `transpose_loop_escape.two_values_of_two_kinds.nvm`）；`feat/opt -Tier slow`：746 / 744 / 2（`branch.graph`、`second_pass.concat_chain`）。
- **不落**（决策者 `D-1202-304`），三条都算本枝、交作者 `dev-brch`：
  1. `b4_sieve` 的编译器内部错误（`Runtime graph 'sieve' breaks the branch-arm invariant: arm 0 of BRCH 17 has the result 27 and the branch reads 7 for it`）——**本枝区域化后的映射缺陷、最高优先**，修并钉最小用例；
  2. `node_ports.branch_and_gate`——**`node_kind_table` 里 BRCH 的端口声明还是旧形状**，在那张表里改；
  3. `branch.graph` 的断言仍要求 `JOIN` 节点（`feat/opt/gate_value.plan.toml:288`）——**按一节点分支改写**。
- `second_pass.concat_chain` 记**抖动、不判红**：旧尖 ratio 14.02（#1 272.9 ms → #2 3825.2）、355d 18.98（#1 199.9 → #2 3794.3）——分子几乎不变、分母变动，同一算式两个分母，不是算术回归。
- 作者推新尖后当轮重读。

## 00:58 新尖 `9d827a3fe7`：守卫增量修回 67（`D-1202-332`）

- 上一尖 `78874dce01` 被守卫增量挡：`check-edge-kind-layer` 67→68，唯一新增 `src/stdlib/std/exec/graph_runtime_support.cpp:460 orderPredsOf -- read outside the semantic layer`（枝 8 处、当尖 7 处）。
- 作者修法：`std/exec/graph_runtime_support.cpp` 里 **BRCH 与 LOOP 两处**"区域外的活的顺序前驱排在拥有者之前"合成**一个共用小函数**（同一条规则：区域拥有者承接进来的顺序等待），语义不变；守卫回到 67。
- 作者自报：smoke、`feat/trans`、`feat/consistency` 默认后端 524 过 0 红。
- 读法：`backends: default`，改动碰执行顺序排布 ⇒ **相关计划全后端**；`-AsMerge` 到当前尖、`[TREE] clean`；**过了当轮落、排最前**。

