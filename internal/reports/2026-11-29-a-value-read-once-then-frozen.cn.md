# 一个值被读一次就固化：pass 构造函数里写全局，还剩 0 处

工作树 `D:\Temp\each-fannkuch`，分支 `lane/each-fannkuch-payload`，父提交 `927e159e0b`
（`origin/integration` = `ff9271069d`，本枝 8 笔未合）。这一页只读：把今晚遇到的那一个时辰顺序错
（`op_stats` 的表整块不出现）铺到全树，问一句——**还有谁的构造函数，在写一个被读过就固化的量**。
`src/` 零改动，页末的判据与命令可以重跑。

**一句话结论**：**写得晚不成罪，成罪的是「读过一次就固化」。** 按这一句扫 `src/` 里所有 pass 构造函数，
**还剩 0 处**：唯一一处是 `op_stats` 的 `gKernelTiming`（`src/stdlib/std/profile/profile.cpp:110`），
已由本枝 `927e159e0b` 修（读点前移到 `src/tools/camel-cli/main.cpp:463-464`，第一个模块解析之前）。

## 1 判据：不是“写得晚”，是“读一次就固化”

同一个进程里，两处写在 pass 里的设置，一处坏一处好，差别不在早晚：

| | 有罪：`op_stats` 的 kernel timing | 无罪：`effect_trace` 的 trace file |
| --- | --- | --- |
| 写在哪 | `ProfilePass` 的**构造函数**（`src/stdlib/std/profile/profile.cpp:110`） | `ProfilePass::apply`（`:133`）——**比构造函数更晚** |
| 谁读它 | `OpRegistry::kernelMap` 读一次并**固化进 map**（`src/stdlib/tensor/ops/registry.cpp:431` → `opStatsEnabled()`） | `ExecutorManager::find` **每次查找都再读**（`src/stdlib/std/exec/executor.cpp:87` → `effect_trace::enabled()`，`src/kernel/core/effect_trace.cpp:300`） |
| 读发生在 | **编译期**：map 由 `src/stdlib/tensor/module.cpp:170` 的工厂建，工厂在 `src/compile/src/gir/builder_modules.cpp:517` 的 `findWithoutImport` 里被触发 | **运行期**：每交付一个算子读一次 |
| 结果 | 写来得晚，map 里已是“无计时”的算子，`std::atexit(report)` 没注册 ⇒ 表**整块不出现** | 写来得更晚，运行期那次 `find` 照样看得见 ⇒ 追踪有效 |

所以判据是三句话，缺一不可：**①** 写点在某个构造函数（或更早的初始化路径）里；**②** 写的是一个进程级
的量（全局、单例、注册表）；**③** 这个量被某处**读一次就固化**（进 map、进表、进缓存），且那次读发生在
写**之前**。三条同时成立才是同族缺陷；只满足 ①② 的，多数只是“构造时登记一下”，无害。

## 2 扫描口径：先说覆盖，再说没有

“没扫到”和“没有”在报告里长得一样，所以把扫法写出来。三条 `git grep` 把 `src/` 里 pass 类的构造函数
列全（每条都可以重跑）：

```powershell
git grep -nE '[A-Za-z_]+Pass::[A-Za-z_]+Pass\(' -- src              # 离体定义
git grep -nE '^[[:space:]]*(explicit[[:space:]]+)?[A-Za-z_][A-Za-z0-9_]*Pass\([^;]*\)[[:space:]]*(:[^;]*)?\{' -- src   # 行内单行
git grep -nE '^[[:space:]]*(explicit[[:space:]]+)?[A-Za-z_][A-Za-z0-9_]*Pass\($' -- src                # 行内多行签名
```

- **离体定义 5 个文件、6 个定义**：`src/stdlib/std/gir/dot/graphviz.cpp:943`、`:946`（同一个类两个构造函数）、
  `src/stdlib/std/nvm/nodevm.cpp:273`、`src/stdlib/std/prl/handoff.cpp:250`、
  `src/stdlib/std/profile/profile.cpp:95`、`src/stdlib/std/tns/topo_node_seq.cpp:35`。
- **行内单行 25 处**：基类与工具 pass 的大多数（`src/kernel/include/camel/execute/pass/base.h:22`、
  `pass/opt.h:10`、`pass/sched.h:10`、`pass/sched.h:46`、`pass/trans.h:10`、`src/stdlib/std/gc/gc_passes.cpp` 13 处、
  `src/stdlib/std/selftest/selftest_passes.cpp` 两处等），体几乎全是 `: Base(ctx) {}`。
- **行内多行签名 18 处**：`src/kernel/execute/camel_pass.cpp:200`、`src/stdlib/onnx/passes/export.h:45`、
  `src/stdlib/std/cml/include/camel/passes/trans/cml/cml.h:26`、`src/stdlib/std/cpp/cpp_export.h:11`、
  `src/stdlib/std/cxx/opt/defun/defunctionalize.h:19`、`devirtualize/devirtualize.h:11`、
  `opt/include/camel/passes/opt/generic.h:46`、`:72`、`:85`、`opt/inline/inline.h:11`、`opt/opt/opt.h:11`、`:38`、
  `opt/specialize/specialize.h:11`、`src/stdlib/std/fvm/fastvm.h:487`、
  `src/stdlib/std/gir/json/include/camel/passes/trans/json/gir.h:41`、`src/stdlib/std/rulesets/rulesets.h:45`、
  `src/stdlib/std/selftest/params_test_passes.cpp:62`、`:120`、`src/stdlib/tiles/src/region_test_pass.cpp:267`、
  `src/stdlib/tiles/src/region_pass.cpp:21`、`src/stdlib/rewrite/module.cpp:1881`、
  `src/stdlib/std/macro/include/camel/passes/macro/macro.h:15`、`src/stdlib/std/gc/gc_passes.cpp:183`。

**49 个构造函数逐个读了体**，不是只 grep `set[A-Z]`：漏网只可能来自“写全局但既不叫 `set*`、也不在初始化
列表里”的写法，所以读的是整段构造函数。三条命令的原始命中分别是 6、35、25 行，其中 14 行不是构造函数
（`firstConsumingPass`、`printPass`、`registerModulePass` / `registerRegionPass` 的 lambda 等），其余按
“头声明与 `.cpp` 定义算一处”并成上表。

## 3 落点：写全局的只有三笔

构造函数里真正写到进程级量的，全树只有这些（其余 45 处只写成员：`config_.settleStreak = &settleStreak_`
`src/stdlib/std/cxx/opt/opt/opt.h:17`、`maxRecursionDepth_`、`framePool_`、`bytecodes_`、`jitConfig_` 等）：

| 写点 | 构造函数 | 被写的进程级量 | 读它的地方 |
| --- | --- | --- | --- |
| `src/stdlib/std/profile/profile.cpp:110` | `ProfilePass::ProfilePass`（`:95-112`） | `camel::profile::gKernelTiming`（经 `kernelTiming()` 读，`src/kernel/profile/profile.cpp:757`） | 读一次固化：`src/stdlib/tensor/ops/registry.cpp:431` 建 kernel map，map **编译期**建（`builder_modules.cpp:517`）并缓存（`executor.cpp:119-122`） |
| `src/stdlib/std/nvm/nodevm.cpp:277` | `NodeVMSchedPass::NodeVMSchedPass`（`:273-278`） | `mm::autoSpace()` 的 `externalRootTracers_` 登记表（经 `framePool_.registerGcTracer()`，`src/kernel/include/camel/core/context/frame.h:447-458`） | 每次 GC 收集时遍历（`src/kernel/core/mm/gen.cpp:272`），**运行期** |
| `src/stdlib/std/fvm/fastvm.h:517` | `FastVMSchedPass::FastVMSchedPass`（`:487-518`） | 同上 | 同上 |
| `src/stdlib/std/macro/eval.cpp:224-230` | `MacroEvaluator::MacroEvaluator`（不是 pass，但同一写法的兄弟） | 同上，另加它自己的 `MacroEvaluator.valueRoots` | 同上 |

三档：

- **同族缺陷 1 处**：`profile.cpp:110`。三条判据全中——写在构造函数里（`main.cpp:976` 的
  `applyPassesDetailed` 之后）、写的是进程级量、而读它的 map 在编译期就读完并缓存了。**已由 `927e159e0b`
  修**：读点前移到 `src/tools/camel-cli/main.cpp:463-464`（`pipelineAsksKernelTiming`，声明在
  `src/kernel/include/camel/execute/pass/base.h:191`，实现在 `src/kernel/execute/pass.cpp:2489`）。
- **安全 3 处**：`nodevm.cpp:277`、`fastvm.h:517`、`eval.cpp:224`。判据第 ③ 条不成立——登记表只在 **GC 收集期
  （运行期）**被遍历，而登记发生在编译之后、运行之前。若哪天有人在编译期去数这张表（比如“已登记的帧池
  数量”进了某次静态检查），它们会一起变成同族缺陷：**这是这三处的成立条件**。
- **说不清 0 处**。

## 4 反例的读数，与那两条红的修前修后

- **反例有效**：`test/plans/feat/trans/effect_trace.plan.toml`（run `20261129_112036_62120_qatd`，tip
  `927e159e0b`）：`[SUMMARY] total: 4, pass: 4, fail: 0`——`effect_order_across_backends`、
  `macro_body_effect_stage`、`effect_payload_text`、`variable_reads_not_traced` 全 PASS。它的设置写在
  `apply()` 里，比构造函数更晚，照样生效，因为读者每次 `find` 再读。
- **有罪的那一处的修前修后**：`test/plans/feat/modules/tensor.plan.toml`
  - 修前（run `20261129_110630_59584_dfoq`）：`total: 121, pass: 119, fail: 2`；`op_stats.table.nvm` / `.fvm`
    的 stdout 是 `8.0`、**stderr 0 字节**（`(empty)`），断言要的 `tensor op stats:` 整块不在。
  - 修后（run `20261129_111304_77640_qakq`）：`total: 121, pass: 121, fail: 0`；两条 `op_stats.table.*` 转绿，
    `op_stats.off_by_default.*` 仍 PASS。
  - 整层：`feat/modules` 2101 tests，14 red → 12 red（run `20261129_111045_64952_bpk3` →
    `20261129_111511_34652_pr6x`），逐名差**只少了那两条，新增红 0**。

## 5 结论：还剩 0 处，以及这份“没有”是怎么来的

**还剩 0 处**：唯一一处同族缺陷是 `op_stats` 的 `gKernelTiming`，本枝 `927e159e0b` 已修（读点在编译前，
`main.cpp:463-464`）；`op_stats.table.{nvm,fvm}` 与 `off_by_default.{nvm,fvm}` 同 run 转绿就是它的读数。

这份“没有”和“没查到”的区别，在于它给出了**能被证伪的三样东西**：

1. **口径**：三条 grep 与 49 个构造，谁都能重跑；
2. **反例**：同一形态里有一处写得**更晚**却有效（`setTraceFile` 在 `apply()`），所以结论不是“凡是写在
   构造函数里都危险”这种模糊话；
3. **否定条件**：第 ③ 条判据（读一次就固化）**什么时候会重新成立**——`externalRootTracers_` 一旦被编译期
   去数、`effect_trace::enabled()` 一旦被缓存成一次性的布尔、任何 `set*` 的读者一旦从“每次再读”改成
   “建表时读一次”，那三处安全的就会同时变成缺陷。

还有一条给下一个人的提醒：`op_stats` 这类开关**只有被一条 plan 钉住时才必然红**（这里是
`test/plans/feat/modules/tensor.plan.toml` 的两个条目）。**没有被 plan 钉住的开关，这种时辰错会静默**——
所以真正该扫的名单不是“所有 `set*`”，而是“所有**只被读一次**的进程级开关，以及它们各自有没有一条
会打开它的 plan”。

**一句话**：这一页写的不是“没有缺陷”，是“这类缺陷的判据可以被说死，所以‘没有’是一个结论”。