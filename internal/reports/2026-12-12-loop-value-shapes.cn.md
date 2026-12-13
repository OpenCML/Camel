# `loop` 的值：形状四格，与 204 红表对账

> 读数页。形状来自**只编译不跑**的扫描（每个文件一条 `camel <file> std::nop`，记它的第一条诊断）；
> 对账是把 `test/plans` 里的 `case` 引用、`test/cases/**` 的 52 个红文件、以及
> 204 那次晋级（尖 `fa4f747b88d8`）的红表逐条对起来——那份表已按留存规则退役，内容在提交
> `8dbe38c8b0`（`git show 8dbe38c8b0:internal/reports/2026-12-12-promotion-204-reds.tsv`）。
> 只读，没有构建，没有改动任何用例或计划。2026-12-12。

## 它回答什么

`loop` 的值改成"各轮之后的状态排成的序列"之后，`test/cases/**` 里还有多少函数的**声明类型**与新值对不上
（编译期 `ReturnTypeMismatch`），它们各自被哪个计划条目选中，以及 204 那一层读到时它们是红的、还是根本没被读到。
两页分开没有价值：**形状表要能和"204 红表里有没有"对起来，才判得了要不要现在处理。**

## 一、四格：161 条函数，红 73 / PASS 84 / 未定 4

行是**声明的类型**，列是**迭代的空间**，格内是 `红/PASS`，括号里是未定。

| 声明＼空间 | 无空间（`while`） | 数组 | 区间字面量 | 无界流 | 未定 | 行合计 |
| --- | --- | --- | --- | --- | --- | --- |
| 标量 | 5/0 | 26/2 | 10/0 | 1/12(2) | — | 42/14(2) |
| 序列 | 5/1 | 3/1 | 3/0 | 1/0 | 4/0 | 16/2 |
| 结构体或元组 | 0/47 | 2/19 | 1/0(1) | 0/1 | 0/1(1) | 3/68(2) |
| 其他 | 1/0 | 10/0 | — | — | 1/0 | 12/0 |
| 列合计 | 11/48 | 41/22 | 14/0(1) | 2/13(2) | 5/1(1) | 73/84(4) |

读法：

- **红几乎都在"声明是标量、空间可枚举"这一片**：标量 42 红 / 14 PASS；数组与区间两列 55 红 / 22 PASS。
  值变成序列之后，真正对不上的是"返回一个标量的求和"这一类。
- **结构体或元组那一格 68 PASS / 3 红**，而且它同时盖住"走到了空间"（数组 19 PASS、无界流 1 PASS）与
  "没走到"（无空间 47 PASS）——**走到与不走到都 PASS，这一格是验过的**。
- 表里 161 行，比口头计数 155 多 6 条，差的全在 PASS 一侧（红仍是 73，52 个红文件不变）。

## 二、52 个红文件对 204 红表

| 类 | 文件 | 含义 |
| --- | --- | --- |
| 甲 | 36 | 204 红表里有行；47 个条目命中（逐字 11 / 剥后端后缀 36），`class` 为 `exit` 38 / `assertion` 9 |
| 乙 | 7 | 有计划选中，但 204 表里没有——**全部只被 `tier = "slow"` 的条目选中** |
| 丙 | 9 | 没有任何计划把它当 `case` 引用（下面逐条，8 个仍有 slow 层的驱动用例） |
| 丁 | 0 | join 不成立：52 个 `case` 路径全部解析到了树里 |

甲 举例（3 条，打开用例本体核过）：

- `compile/stream/loop_over_interval.cml:12` → `compile.stream/stream.loop_over_interval_is_counted`，逐字命中，`exit`
- `modules/onnx/loop_collect/for_collect.cml` → `modules.onnx_loop_collect/loop_collect_for_scan_output`，逐字命中，`exit`
- `para/handoff/fault_slow_earliest.cml` → `para.handoff/fault_slow_earliest`，剥 `.fvm` 后命中，`assertion`

乙 逐条（7 个文件、9 个条目，全部 slow）：

```
compile/generics/dependent_names.cml       compile.generics/dependent_names
linear/loops/native_callback.cml           linear.loops/loops.native_callback / .scheduler
linear/loops/native_callback_fault.cml     linear.loops/loops.native_callback.fault / .scheduler
mm/mem_blocks.cml                          mm.mem_blocks/blocks.mem_blocks.not_available_in_cpp
modules/nn/checkpoint_roundtrip.cml        opt.screens/nn.checkpoint_roundtrip
modules/tiles/loop_nested_state.cml        gpu.tiles/nested_loop_state
trans/jgir_loop_state_port.cml             trans.jgir/loop_state_ports_canonical_document / .canonical_form
```

丙 逐条（9 个文件）——**"没有计划把它当 `case`"不等于没人跑它**：

```
modules/onnx/export_loop_node.cml          modules.onnx/export_loop_for 与 export_loop_cond（ort_loop_node.py，slow）
modules/onnx/loop_collect/ort_collect.cml  modules.onnx_loop_collect/loop_collect_ort（ort_loop_collect.py，slow）
modules/tiles/loop_benchmark.cml           gpu.tiles/loop_boundaries_faults_permissions（loop_checks.py，slow）
modules/tiles/loop_benchmark_fault.cml     同上
modules/tiles/loop_fault.cml               同上
modules/tiles/loop_device.cml              gpu.tiles/static_loop_device（loop_device.py，slow）
trans/cpp/loop_state_in_place.cml          trans.cpp/agree_with_fvm（test/tools/cppexec/expect.txt，slow）
trans/cpp/loop_state_in_place_multi.cml    同上
trans/cml/loop.cml                         **无**：除 AST 摘要记录外没有任何引用 —— 死用例
```

**"204 的 `notrun` 只有 9 条"不是缺口。** 那 9 条是**被 import 的支撑库**编不过：输出里有
`its library '<X>' does not compile`，运行器只在看到这一句时才记 `notrun`（`test/tools/run-tests.mjs` 的
`LIBRARY_REFUSAL`）。这 52 个红文件是**用例自身的函数**编不过，落进表里是普通的 `exit` 红
（证据列原样 `expected exit 0, got exit 1`）。两拨，别混。

### 路径解析（join 的唯一依据）

计划里的 `case = "..."` 按**计划文件自己所在的目录**解析：
`path.resolve(path.dirname(plan.__planPath), test.case)`（`test/tools/run-tests.mjs` 的两处）。
所以 `test/plans/feat/opt/algebra_rules.plan.toml` 里的 `../../../cases/.../measure.cml` 落到
`test/cases/opt/algebra_rules/measure.cml`。计划的 id 优先用文件里声明的 `id = "..."`，没有声明的按文件名
（`doc.id || basename`）。

## 三、边界四条

1. **每文件最多一条诊断**（builder 第一条就 abort）⇒ **73 是下限**；52 个文件是文件级、是准的，函数级会少报。
2. **未定不是安全**：4 条未定是"文件红在别的诊断上"或"诊断不在本函数体内"。
3. **PASS 对泛型仍不等于安全**：`dependent_names` 那条自己写
   `[in the instance 'any_above<int>' … instantiated by the call at 75:22]`——没有实例化的泛型函数不查；
   但**结构体或元组那一格已经验过"走到与不走到都 PASS"**（见第一节）。
4. **77 → 73 撤了 4 条错归因**：`trans/cml/loop.cml:7 count_to`、
   `trans/cpp/loop_state_in_place_multi.cml:5 threeTyped` 与 `:9 growMixed`、
   `modules/onnx/export_loop_node.cml:24 sweep`——它们的诊断落在别的行、别的签名上，不算本函数。

## 四、机制一句

**空间 = 无（`while`）/ 可枚举有限（数组、区间字面量）/ 无界流 ⇒ 交 末态 / 序列 / 末态。**

它解释两件看起来相反的事：两状态的 `while`（`multi_reached`）为什么 PASS——它交的是末态；
`0 .. 3` 为什么红——它交的是序列，而声明的类型是标量。

## 五、怎么复现（不重扫）

形状：对每个文件跑一条 `camel <file> std::nop`（只编译不跑），记它的第一条诊断。
对账：把 `test/plans` 全部 `case` 按上节规则解析成树内路径，与这 52 个文件相交；命中的条目先按原名、
再剥 `.fvm`/`.nvm`/`.jit`/`.prl` 后缀去 204 红表里查。**这一步不需要重扫。**