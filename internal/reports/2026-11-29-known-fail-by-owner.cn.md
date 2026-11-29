# `known_fail` 按 11-24 裁定分类：25 条、2 条无人、0 条缺结束条件

- 状态：**只读普查**（2026-11-29，`tip f62e4719a6`）。不改任何 plan、不给处置建议——处置是决策者的。
- 用途：把 `9c2652ef02` 那句「按今天那次读数逐条决定，不按文件名猜」变成**一张能逐条决定的表**。
  没有这张表，那条裁定只能靠人记得。
- 口径：`test/plans/**/*.plan.toml` 里每个带 `known_fail` 字段的条目算一行（一个标记可覆盖多条后端，
  这里按**标记**计数，不按运行计）；`known_fail_own*` 变体在本仓只有 `known_fail_owner` 一种（25 条全有）。
- 材料：`D:\Temp\known-fail-census.tsv`（25 行 + 表头）、`D:\Temp\census-known-fail.py`（口径写在脚本头注释里）。

## 三个数

| | 数 | 说明 |
|---|---|---|
| ① 总量 | **25** | 分布在 **10** 个 plan 文件里 |
| ② `unowned` 或缺 `known_fail_owner` | **2** | 两条都是 `unowned`；**缺字段的 0 条** |
| ③ 缺 `known_fail_ends_when` | **0** | 25 条都写了"什么会结束它"（`passes` 16 / `prints` 9） |

**④ 标记豁免不了的**：**静态可判 1 条**（快层根本不选它，永不被评估）+ **24 条要一次读数**才知道今天是不是绿。
这次不跑构建，所以那 24 条我**不填数**（见第 4 段）。

## 1 裁定的五类，在本仓长什么样

裁定原文（`9c2652ef02`）：

> `known_fail_owner` 里写车道名或 `unowned` 的，还有人负责就写真车道名或红表编号，没人负责就删掉
> 标记让它照实报红。**按今天那次读数逐条决定，不按文件名猜**。

同一个提交还给"还有人负责"创造了一种新主人——**角色主人**（"角色写成'哪个部件改了就结束这条标记'"），
所以仓里的主人实际分五类，不是四类：

| 类 | 样子 | 本仓条数 | 裁定怎么看 |
|---|---|---|---|
| 红表编号 | `(nested-b)`、`(hold/vjpgrad)` | **9** | 合格，不用动 |
| 车道名 | `lane-grad-form` | **4** | 合格——**前提是那条车道还在**（树里判不了，是队列事实） |
| 角色/部件 | "the batch pass's law for a constant (…)" 这类 | **10** | 11-24 造出来的类，符合裁定 |
| `unowned` | 字面写 `unowned …` | **2** | 按裁定应逐条重判 |
| 缺 `known_fail_owner` | — | **0** | 本仓没有这种 |

## 2 第一条：总量与逐条（25）

fenced 块里是原样，**owner 一个字符没改**（`modules/...` 是标记里的历史文本，不是今天的路径；
这段故意放在代码块里，否则引用检查会把它们当成本仓的坏链接）：

```
plan:line                                             name                                              owner_class  ends    tier
feat/exemplars.plan.toml:121                          08_structured_control_flow                        role         passes  fast
feat/compile/ssa_lowering.plan.toml:112               ssa_lowering.arm_nested.legacy                    role         prints  fast
feat/compile/stated_extents.plan.toml:51              stated_mean_axis_gradient                         role         prints  fast
feat/compile/stated_extents.plan.toml:78              stated_mean_axis_element_gradient                 role         prints  fast
feat/compile/transforms.plan.toml:2152                transforms.with_grad_from_the_library             role         passes  fast
feat/linear/effects_model_edges.plan.toml:55          edges.no_ctrl_edge_kind                           unowned      passes  fast
feat/linear/effects_model_edges.plan.toml:168         edges.gate_has_no_control_input                   unowned      passes  fast
feat/modules/autodiff.plan.toml:465                   second_order_refused_vjp                          item         prints  fast
feat/modules/conv2d_shaped_extent.plan.toml:34        conv2d_shaped.derived_input_states_…              role         prints  fast
feat/modules/conv2d_shaped_extent.plan.toml:51        conv2d_shaped.kernel_builds_what_it_derived       role         prints  fast
feat/modules/onnx.plan.toml:2008                      ort_loop_values_dynamic                           role         prints  fast
feat/modules/onnx.plan.toml:2811                      ort_loop_loaded_weights                           role         prints  slow
feat/transforms/compositions.plan.toml:52             compositions.vmap_grad_f                          role         passes  fast
feat/transforms/compositions.plan.toml:76             compositions.jvp_vjp_f                            lane         passes  fast
feat/transforms/compositions.plan.toml:109            compositions.grad_vjp_g_zero                      item         prints  fast
feat/transforms/compositions.plan.toml:152            compositions.nested_grad_min                      lane         passes  fast
feat/transforms/compositions.plan.toml:168            compositions.nested_grad_through_a_binding        lane         passes  fast
feat/transforms/compositions.plan.toml:184            compositions.hessian_of_a_quadratic               lane         passes  fast
feat/transforms/nested.plan.toml:31                   nested.nest_square                                item         passes  fast
feat/transforms/nested.plan.toml:46                   nested.nest_cube                                  item         passes  fast
feat/transforms/nested.plan.toml:65                   nested.nest_named                                 item         passes  fast
feat/transforms/nested.plan.toml:80                   nested.nest_lambda                                item         passes  fast
feat/transforms/nested.plan.toml:95                   nested.hessian                                    item         passes  fast
feat/transforms/nested.plan.toml:111                  nested.confusion                                  item         passes  fast
feat/transforms/nested.plan.toml:138                  nested.nest_quartic                               item         passes  fast
```

按 plan 分布：`nested` 7、`compositions` 6、`stated_extents` 2、`effects_model_edges` 2、`conv2d_shaped_extent` 2、
`onnx` 2、`ssa_lowering` 1、`compile/transforms` 1、`exemplars` 1、`modules/autodiff` 1。

## 3 第二条：`unowned` 或没有主人（2 条，都要逐条重判）

两条都在 `test/plans/feat/linear/effects_model_edges.plan.toml`，**同一个主人、同一句话**：

```
test/plans/feat/linear/effects_model_edges.plan.toml:55   edges.no_ctrl_edge_kind
test/plans/feat/linear/effects_model_edges.plan.toml:168  edges.gate_has_no_control_input

owner = "unowned batch item 9 (P0-2): the construction half of the control-edge rewrite -- the
builder still writes a CTRL edge where the model puts a sync or an order edge; whoever takes the
item owns both marks"
```

三件事值得记：

1. **`9c2652ef02` 自己就点到过这一对**：它的提交消息最后一行写"同形但不在那 12 条里的：
   `feat/linear/effects_model_edges` 的两条标记写的是 `unowned batch item 9 (P0-2)`——另一种拼法的
   同一种病，留给下一批"。**这一批就是"下一批"**，而今天已经是同一批的第二天。
2. 它写的是 `unowned batch item 9`，**不是单独一个 `unowned` 词**：所以按字面扫描也能抓到，但按
   "主人是车道名"的规则会漏——这也是裁定为什么要"逐条决定"而不是按字段格式筛。
3. 两条绑在一起（"whoever takes the item owns both marks"）：**要么都不动，要么一起交出去**，
   单独删一条会让另一条的主人悬空。

## 4 第三条：缺 `known_fail_ends_when`（0 条）

25 条都写了结束条件：`{ passes = … }` 16 条、`{ prints = … }` 9 条，**没有一条是空的**。

这个 0 不是自然的，是有门在守：`test/tools/check-plan-fields.mjs` 的 `mark-without-end-trigger`
（"a `known_fail` mark with no `known_fail_ends_when`"）在加载期就拒；另一个同文件的门
`end-trigger-names-nowhere` 还会拒**`passes` 指向一个不存在的 case** 的标记（"the mark waits on
a verdict nothing produces, so it can never end"）。所以"0 条缺失"的意思是**这条门今天还立着**，
不是没人写过。

## 5 第四条：标记豁免不了的（静态 1 条 + 待读数 24 条）

这一条要两半，**不能混着报**：

**静态可判的一半（1 条）**：标记所在的层，合并门根本不选——所以它**从来没有被评估过**，
"该不该删"在快层读数里永远不出现。

```
test/plans/feat/modules/onnx.plan.toml:2811   ort_loop_loaded_weights   tier = slow
```

这正是 `9c2652ef02` 点名过的那一类（`pass_export_equals_export_model` 是 milestone 层、
`perf/showcase_c2::implementations` 是 perf 层，两条都已在那笔里删掉）。**今天同类的存活者只剩这 1 条**，
而且它慢层仍然会跑、只是快层/合并门看不到。

**要读数的一半（24 条）**：标记"豁免不了"的本义是**该测试今天是绿的**——那只能靠跑一次，
而这次按派工**不跑构建**。判法是逐 plan 跑一次 `-Jobs 1`，看该条打印的是 `[XFAIL]`（真红，标记正
在守）还是 `marked known_fail … but passes`（XPASS：标记成了"给绿的红封条"，最该删）：

```
pwsh -NoProfile -File internal/tools/camel-remote.ps1 -Path <树> `
  -Plan 'test/plans/feat/transforms/nested.plan.toml' -Jobs 1 -NoGpuWatch -QueueOnTreeLock
```

一句话说清这半边的状态：**24 条今天是否还是红，我这一页不给数**——给了就是猜。
本页给的是"要判哪 24 条"（第 2 段的表，`tier = fast` 的那些），以及判它们的那条命令。

## 6 材料与复核

| 东西 | 在哪 |
|---|---|
| 逐条表（25 行，含 owner 原文全角不截断） | `D:\Temp\known-fail-census.tsv` |
| 汇总（三个数 + 未选中的 1 条） | `D:\Temp\known-fail-census.totals.txt` |
| 脚本（口径、五类判定、为什么不用 TOML 库） | `D:\Temp\census-known-fail.py` |
| 裁定原文 | 提交 `9c2652ef02`（2026-11-24 18:44:05）的提交消息 |
| 结束条件的门 | `test/tools/check-plan-fields.mjs`（`mark-without-end-trigger`、`end-trigger-names-nowhere`） |
| 层的选择规则 | `test/tools/run-tests.mjs#testTier`（`test.tier ?? plan tier ?? 'fast'`） |

复核方式：`python D:\Temp\census-known-fail.py <树>` 重跑，两次输出应逐字节相同；
`Select-String -Path test/plans/**/*.plan.toml -Pattern '^\s*known_fail\s*='` 的行数应与第 1 段的
**25** 相同（本页写作时两者一致）。