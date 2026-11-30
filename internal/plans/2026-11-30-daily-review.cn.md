# 11-30 每日代码审查：核实成立的问题

范围：develop 过去 24 小时合入的改动（`9ac769731d..ae852e3c0b`），行号都在 `ae852e3c0b` 上。三个只读子代理分别审了编译与内核、标准库、工具三块，每条结论都由决策者对照原文逐条核实，下面只列核实成立的。

## 交协调者（代码）

| 编号 | 类别 | 位置 | 问题 | 改法 | 事项 |
|---|---|---|---|---|---|
| R1 | 第二份真相、死代码 | `src/kernel/runtime/resources.cpp:2473` 的 `roundsConflict`；`src/compile/src/gir/builder_resources.cpp:1310` 的 `Builder::eachRoundsConflict`；`resources.cpp:2351` 的 `eachBodyWrite` | "EACH 的各轮是否冲突"判了三处。`roundsConflict` 除声明与定义外没有调用点，注释里说"编译器问它"也不成立。三处口径已经不同，内核那份会走进被调函数的足迹 | 合成一个判定，返回冲突原因（writes、unnamed、unplaced）。编译器和提交检查都问它，删掉多余的两份 | `find-race-lowering` |
| R2 | 同一判定两种口径 | `src/compile/src/gir/builder_call.cpp:2148` 与 `:2589` | "这个算子会不会调用传入的函数"：一处看整组规则里有没有任意一条，一处只看选中的那条。混合重载时两处结果不同 | 抽一个辅助函数，定一个口径，两处都调它 | `pass-as-function` |
| R3 | 后端各推一份语义（潜在静默错数） | `src/stdlib/std/nvm/nodevm.cpp:122`、`:134`（还有 `:181`、`:187`、`:1012`、`:1019`）对照 `src/stdlib/std/fvm/fastvm.cpp` 的 `narrowSlotByType` 各处 | fvm 在直接调用、间接调用、闭包、JIT 跳板几处都按声明类型收窄后写形参槽，nvm 只在闭包一处收窄。同一个 `int32` 实参，两个后端写进槽里的编码可能不同，而 `base.h:163` 写的是"一个值一种编码" | 收成一个"按声明类型写形参槽"的函数，所有入口都走它。补一条 nvm、fvm、jit 对负数 `int32` 实参结果一致的用例 | 新立 `slot-encoding-one-rule` |
| R4 | 注释里的过程痕迹 | `src/kernel/include/camel/core/operator_table.h:986`（"until 3b deletes the field"）；`src/kernel/include/camel/runtime/graph.h:407-410`（"until the owner settles"、"汇合方式"）；`src/stdlib/std/exec/executor.cpp:27`、`:202`，`executor.h:47`（"the fourth step"、"step 4"）；`src/kernel/core/context/frame.cpp:28-29`、`src/kernel/include/camel/utils/assert.h:34-38`（一次性的重编单元数）；`src/kernel/runtime/block_form.cpp:22`（函数名写成了 `lockFormHashWork`） | 计划代号、角色、一次性测量写进了注释，还有一处名字写错 | 只写做什么、为什么："这份拷贝只供列表用，协议表接管后删"；"reduce 目前是 LOOP"；"定义放在 .cpp，免得每个包含者重编"。executor 那三处随遍即函数第 4 步删转接层时一并改 | `misc`；executor 三处归 `pass-as-function` |
| R5 | 缺用例的行为改动 | `src/stdlib/onnx/emitter.cpp` 的 `foldZeroChain` / `stateAfterAdd` | 导出时会删掉"结果与某个操作数逐位相同"的 `Add`，但 `-0.0 + +0.0` 得 `+0.0`，这种情况不能折叠。没有用例钉住符号位的边界 | 补三条导出用例：`-0.0 + +0.0` 不折叠，`+0.0 + +0.0` 折叠，`x + -0.0` 折叠（对任何 x 都逐位相同） | `misc` |
| R6 | 按名字的特例 | `src/kernel/core/forward.cpp:47` 的 `kRuleKeyExceptions`（15 项） | 算子到规则键的对应，靠按 URI 和名字登记的例外表，有的条目理由是在迁就前端 builder 的写法；同文件的 `ruleKeyOf` 又加了一条按写法名查表的回退路径。同一件事走两条路 | 让算子在声明处给出规则键，例外表退役 | 记进 `refactor-r7`（算子签名只写一份），截稿后做 |

另有一条核实成立、暂不派：`src/kernel/runtime/fact_persist.cpp:49` 对 GC 对象（非枚举）按指针位做哈希，每次运行结果都不同。这块会随 R6f 删掉导入导出一起删除，记在 `refactor-r6-facts`。

## 决策者自己修（元层，`dm/review-tools`）

| 编号 | 位置 | 问题 |
|---|---|---|
| T1 | `scripts/generated-files.json` 对照 `scripts/check-generated.mjs:88-100` | 生成物登记了两张表，而且已经不一致：`docs/reference/camel-for-ai*.md` 三个文件只在旧表里，合并工具会把它们当成普通文件 |
| T2 | `scripts/promote.mjs:738` | 写死了后端名单 `['nvm','fvm','jit','prl','gir','rgir']`，又按 `_` 拆分用例名来判断"没读到是因为后端没选上"。运行器的 `backendListed` 和选择文件已经各有一份 |
| T3 | `scripts/lib/autodiff-cases.mjs:129`、`scripts/diagnostics-catalog.mjs` | `${backend}` 等测试变量各自展开一份，口径已经分歧（一处展开成 `std::nvm`，一处展开成 `std::fvm`）。应改用运行器的 `loadPlanEntries` 加 `expandArgs` |
| T4 | `internal/tools/gpu-plans.exceptions.txt:18-47`；`scripts/check-process-traces.mjs:105` | 例外表的注释里有日期、车道分支名、提交哈希、运行号；痕迹检查不扫 `.txt`，所以没拦下。读数移到 `internal/reports`，检查加上 `.txt` |
| T5 | `scripts/negative-tests-without-a-diagnostic.mjs:49-54` | 计划读不进就 `continue`，计数悄悄变小。应改为列出读不进的文件，并以非零退出 |
| T6 | `scripts/selection-cases.mjs:100` | 改动基写死成 `origin/develop`，应改用 `scripts/lib/changed-base.mjs`（与 `dm/ast-base` 同一件事） |
| T7 | `scripts/merge-batch.mjs:540-564`、`scripts/promote.mjs:215` | 两处各自解析 `--list-backends` 的输出，出错时一个失败退出、一个悄悄退到 all。收成一个函数，出错策略统一 |
| T8 | `internal/tools/camel-oversight/items.js:112-131` | 读不到事项就当成"没有事项"，提醒全部静音。应改为报"读不到" |
