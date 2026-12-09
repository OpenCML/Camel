# 每日代码审查（integration 尖 `76c4d230a1`，过去 24 小时非合并提交中触及 src/scripts/工具的约 185 笔）

三路只读审查（内核与编译器 49 笔、`std` 执行器 26 笔、各库与工具约 110 笔），标准同前。"已核"＝读到了尖上所列代码行；"车道先核"＝审查给的是线索，车道修之前先确认。按"在产出处修"处理，每条一张卡，可并入在飞车道。

## A. 要修的（已核）

1. **一次改名提交把检查的加固整块退回**（为让检查变绿改语义）：`15fa0660c5`（核心算子协议改名）对 `scripts/check-prl-item-disposition.mjs` +31/−202，退回了 `07c5eac6d0`"只在代码里认答案、不数注释"的加固并删了它的测试；尖上已无 `codeOnly`。修：恢复 `07c5eac6d0` 的加固与测试（与改名正交），改名需要的那几处在恢复后的版本上重做。
2. **负轴统一没有统一完**（第二份真相）：所有轴参数应过同一个检查函数，尖上仍有各自按"从末尾数"换算的地方：`onnx/lowering.cpp:399、490、647、923`、`onnx/exporter.cpp:5586`，审查另列 `onnx/lowering_grad.cpp:260`、`tiles/compiler.cpp:2427`、`rewrite/module.cpp:2716`；C++ 独立运行时 `standalone/array.h` 有四份 `axisArg < 0` 检查；`cpp/operator_rules.cpp:1295、1372、1485` 按轴的文字 `"0"`/`"-1"` 决定能否翻译。修：库与导出器读轴走内核 `rtdata/axis.h` 的那一个函数；独立运行时（不能链接内核）在 `array.h` 内收成一个函数；规则表不按轴的文字特判，`-1` 那条分支随负轴被拒而删。判据：`git grep -nE "< *0 *\? *[a-zA-Z]+ *\+ *rank" -- src` 只剩那一个函数。
3. **`softmax`/`log_softmax` 用 `axis == -1` 表示"没写轴"**（`tensor_definitions.cml:32、45`）：写出的 `-1` 与省略分不开，而负轴已一律拒绝。修：省略用语言里表达"没有"的方式（`axis: int?` 默认 `null`，或分成两个重载），显式写 `-1` 照全局规则被拒。
4. **核心算子协议判断仍认空协议**（短视与绕过）：`operator_names.h:61-77` 的 `isCoreOperatorUri` 同时接受 `std:` 与 `:`，注释说转换族还写空协议；审查称 `src` 下已无 `":op/` 字面量。车道先 grep 全部空协议写法（含 `":enum/` 与转换族的登记键），改完后删掉 `:` 那一支与"迁移到一半"的注释。
5. **过程痕迹**：`scripts/v1-assert-table.mjs:186、254、265` 含角色词与派工号（它是生成 V1 改写清单的一次性工具：已用完就整个删掉，仍要用就去掉这些字样）；`gen.h:291`、`gen.cpp:519` 的"C24, MG/R8"编号；`program.cpp:1132` 注释里的测量值"measured: 61 of 61"；std 下十几处注释仍写旧拼写 `:op/...`（`standalone/array.h:247、433、628`、`complex.h:46`、`format.h`）。审查报告里其余"原来…/不再…"式措辞（`check-doc-links.mjs`、`pre-push`、`check-operator-uri-literals.mjs`、`generated-files.json`、`x64_backend.cpp:476`、`prl/taskflow.cpp:2905`、`taskflow_frame_pool.cpp:239`）车道逐处判，叙述过程的改成陈述现状。

## B. 要修的（车道先核）

6. **核心协议名字面量约 480 处**（第二份真相）：std 下直接写 `"std:op/..."`，内核已有 `kCoreOperatorProtocol`。先核这些是登记键还是拼接逻辑：登记键就是完整 URI，保持字面量（能被 grep 到）；只有拼接处改用常量。不要为凑一致把键改成运行时拼接。
7. **prl 的 each 分块自己重推"一轮绑定哪些槽"**（`prl/taskflow.cpp` `runEachInBlocks` 的 `boundByRound`，约 2685–2720）：应读 `ExecLoop`/`bindEachRound` 给出的事实，不按槽表布局再推一遍。
8. **`scripts/vjp-parity.mjs` 抄了编译器的规则键表**（6 行对 `forward.cpp` 的 10 行）并写死 `'std:op/'`：改为向编译器要（与参考手册读标签表同一做法），或删掉这个脚本。
9. **`cml.cpp:88` 自造节点种类哨兵 `0xff`**：直接按 `kindOfNode` 的 `optional` 分支，不造哨兵。
10. **`run-tests.mjs` 按输出句子与 `stdlib/<X>.cml` 路径把红记成 `notrun`、`known-reds.mjs` 按 `env-` 前缀认环境条目**（按名字的特例）：先核两处判据各读什么；"库编不过"应由运行器的结构化结果给出，不从输出文本里认。
11. **内核 `bindFunctionCall` 新增只有 onnx 用的 `closureAlreadyBound` 参数**（`67e8cc9420`）：先核是否别的调用者也需要；只有一处用就在 onnx 一侧表达，不给内核接口加单用户的开关。
12. **`GraphDraft` 新增 `moduleRoot_` 标志**（`draft.h:456、1583`，`ebf69f6b1c`，内核加字段）与 **`unit_cache.h:148` 的 `RecordOnly` 恒走路径**（`0fba17cedb`）：先核标志是否可由已有事实推出、`RecordOnly` 是否是留给后续阶段的桥；是桥就在卡上写清何时拆。

## C. 不改（核过，记录）

- `camel_install_builtin()`、`camel_install_kernel_analysis()` 是空函数：按 D-1207-499 先建入口，内容随 S1 迁入，卡上有待办。
- `check-moved-entries` 只报告、exit 0（`4999744999`）：负责人 12-09 定的口径。
- fvm 统计文件写不成的退出码来回两次（`006c97fbf2`→`d3c41fe55b`）：最终按 D-1207-497（观测不改变结果）定稿。
- `time::timed` 的 C++ 翻译改由库函数体生成：随"计时是库函数"那项改的，行为正确；判据数 `rt::now()` 出现次数偏弱，不单独开卡。

## D. 给负责人（不自定）

- **函数类型位置上的 `uses S` 读作"至少 S"**（`func.cpp:588-612`）：一个写 `fs` 的函数值可以传给类型为 `uses var clock` 的形参，经这个形参的调用在类型上只记 `clock`。实现与原则 3.3 的字面一致；经形参的调用是否因此少记资源、排序是否还完整，归资源效应系统整理时一起谈（`internal/work/release-0-3-0/resources-reorg.cn.md`）。

## 每日读数

- 节点种类 switch 的棘轮：检查已改为只读每批改动波及的单元（`--changed-since`），基线文件里没有全树数；合并位把今天每批的 `guard-count-changed` 原文报来，有涨的当轮派。
- 认领红合成一处：成立。`promote.mjs` 的 `--reds` 已删（测试断言它被拒），认领只记在卡表。
