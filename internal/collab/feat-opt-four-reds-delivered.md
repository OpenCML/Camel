# 交付：`feat/opt` 的四条红——**三种不同的"旧"**，加一处新的登记

一句话：四条红**没有一条是代码坏了**。三条是用例停在一个已经不存在的前提上（库搬了家、语法换了写法、
钉子停在旧行号），一条是判据从"看节点"变成"问事实"之后**负例必须先把图登记进事实存储**。

读数：`feat/opt` 由 `1501/1497/4` 变为 **`1501/1501/0`**（同一 1501 个名字，零新增、零转新红）；
`feat/compile -Tier fast` 保持 **`2763/2744/13`**（13 条逐名相同）。

## 一、四条红分三类，改法各不相同

| 用例 | 改前读数（原文） | 旧在哪一类 | 改法 | 改后 |
|---|---|---|---|---|
| `opt.writings.greedy_fusion_reads_no_writing` | `[stderr] no stdlib/std.cml or lib/std/std.cml above …/test/cases/opt/writings`，`stdout` 为空 | **从来没跑起来**：`repository_root` 的标记停在库搬进 `src/stdlib` 之前 | 标记加 `src/stdlib/std.cml`；随后又露出三层：`.in` 的签名写法、`std::jgir` 之后缺 `std::nop`、读数被入口函数的值污染 | 2/2 |
| `opt.writings.two_effects_wall_clock` | 同上（同一处 `repository_root`） | 同上 | 同上；`print`→`println`、读数取程序第一行 | 2/2 |
| `fold_cast.failing_fails_at_run_time` | `[INFO] expected diagnostic RuntimeDiag::RuntimeError, line 13, column 13`；实际 `fold_cast_fails.cml:15:13: [Error]: … conversion to 'f32[3, 2]' failed: the array has shape [2, 3]` | **旧期望从未成立**：pin 设于转换还在第 13 行时，`weights()` 拆成三行后转换落到 15 行，pin 没跟 | `expect_diagnostic_line` 13→15，用例注释 "(line 14)"→"(line 15)" | 121/121 |
| `order_edge_on_a_pure_node_is_refused` | `EDGES accepted`（期望 `EDGES refused` + `is on a pure node`） | **判据变成事实**：`nodeTakesNoOrder` 问的是 `facts::nodeIsFreelyArrangeable`，而事实只对有 store 的图作答；负例的图是现焊的、没告诉过任何 store ⇒ 检查从沉默里读出"这节点要顺序" | 把 `bad` 图按改写的登记方式登记一次，再交给封存检查 | 19/19 |

前三条是"旧"：旧布局、旧写法、旧行号——旧期望**从来没有在新树上成立过**，所以它们既不是回归，也不该按
"它以前绿过"去找那一笔。第四条不同：**断言一个字都不用改**，它要的事实是真的（`nodeIsFreelyArrangeable`
对纯节点为真），缺的是把被检查的图**放进能回答这张图的那一层**。

## 二、第四条的机制（为什么"登记"是修法，不是绕检查）

- 判据在 `src/kernel/runtime/graph_edges.cpp#checkOrderEdges`：`nodeTakesNoOrder(graph_, edge.user)` 为真即拒。
- `nodeTakesNoOrder` 读的是事实：`src/kernel/runtime/graph_edges.cpp#nodeTakesNoOrder` 调
  `camel::facts::nodeIsFreelyArrangeable`。
- 事实只对有 store 的图作答：`src/kernel/facts/facts.cpp#storeHolding`，冻结图不在任何 store 里时就 `nullptr`，
  于是 `nodeIsFreelyArrangeable` 一律答 false（"不可自由安排"⇒"它要顺序"）。
- 冻结图永远拿不到"草稿式"的 store：`graphIsDraft` 是 `dynamic_cast<GraphDraft>` 判的
  （`src/kernel/runtime/graph.cpp#graphIsDraft`），一张 `GCGraph` 不可能被认成草稿。
- 改写的编码图**绑进程序之前**就是这么登记的（`src/kernel/runtime/draft_session.cpp` 里对
  `Context::noteUnboundRuntimeGraph` 的调用），理由与这里相同：后面的读图者会问它的事实。
  负例的图走同一个入口，一行：`src/stdlib/test/edges.cpp#EdgesOrderPureTestPass` 里
  `context_->noteUnboundRuntimeGraph(bad);`。

## 三、它现在**真的在拒**（复核，不是重复贴上一次的结论）

1. **发射点唯一**：`is on a pure node, which nothing orders` 在 `src/`、`test/` 里只有一处——封存检查那一句
   （`src/kernel/runtime/graph_edges.cpp#checkOrderEdges`）。计划里的同名串是判据本体，不是第二处发射。
2. **逐字读数**（`tip ca6762f283`，干净树，`binary built 2026-11-29T08:23:55+08:00`）：
   ```
   ORDER wrote=1
   ORDER frozen_edges=0
   EDGES refused: Runtime graph 'test$order_pure' breaks its edge invariants (1 violation(s)):
     graph 'test$order_pure': order edge 1 -> 0 is on a pure node, which nothing orders
   ```
   `1 -> 0` 是 `pred=1, user=0`：被排的是那个常量的 `Data` 节点，正是规则要拒的那一端。
3. **去掉那一行就变回接受**（同一棵树、同一颗二进制口径下的改前读数）：`ab3e4ee260` 上同一用例打印
   `EDGES accepted`。这条配对是"检查真的被走通了"的证明——不是断言放宽，也不是消息凑巧出现。
4. **`ORDER wrote=1` / `ORDER frozen_edges=0` 一个字没改**：编码器仍然丢掉这条边，负例的另一半还钉着。

## 四、台账：一张卡关闭

**"`feat/opt` 无活读数"关闭。** 原先记的是：这条负例是唯一一条证明"封存检查会拒纯节点上的顺序边"的读数，
它哑了 ⇒ 该规则没有活读数。现在它以 `EDGES refused … is on a pure node` 活着，`edges.plan.toml` 19/19。
往后比这条规则时，按"它有没有打印这句拒绝"比，不按"计划整体绿不绿"比。

## 五、边界

- **内核零改动**：`graph_edges.cpp`、`facts.cpp`、`graph.cpp` 一行未动。唯一落在 `src/` 下的是测试支撑 pass
  `src/stdlib/test/edges.cpp#EdgesOrderPureTestPass`（`test::` 名字空间的遍，编进 stdlib 模块）。
- 这类边界按**是否改内核语义**判，不按目录判；交回里点名文件与函数，并写明内核零改动。
- 用例侧没有放宽任何一条断言：三处改期望都带语义迁移依据（布局迁移、`=>` 写法迁移、pin 的过期行号），
  第四处连期望都没动。

## 六、提交与读数

```
01c02c51cb  test(opt): the two writings cases run again, on the tree as it is laid out today
8772a76dd0  test(opt): the failing conversion's pin follows the conversion to line 15
ca6762f283  test(opt): the pure-node case announces its bad graph, and the seal check refuses it again
```

```
feat/opt                    total 1501, pass 1501, fail 0        （改前 1501/1497/4）
feat/compile -Tier fast     total 2763, pass 2744, fail 13       （与基线逐名相同，含 6 条 known）
edges.plan.toml 19/19    generic.plan.toml 121/121    writings.plan.toml 2/2
```

`feat/opt` 那一格是在四笔改动全部落地后的尖端上量的（`731dba61c4`；本页的提交在它之后，只增删这一页，不碰测试与源码）：

```
[provenance] tip 731dba61c49455c0b57eb0f509206a92853114cd | binary built 2026-11-29T08:25:50+08:00
             | tree /home/zjwei/camel-work/effect-facts-cut-2 | tier fast | jobs 16
[TREE] clean: the run left nothing under the checkout (git status --porcelain -u normal: 0 before, 0 after)
```

同一命令末尾自动追加的 `check-doc-links` 在本树上是**既存红**：`benchmarks/rq1/mandelbrot/README.cn.md`
的两条引用把行号当引用（`fs.cml` 与 `prelude.cml` 各一条），这两笔检查与这四笔无关——四笔在 `benchmarks/`
下零改动，这一页也没有引入任何行号引用。读到 `exit 1` 时按"计划 `RUN_EXIT=0` + checks 里那一条"分开看。