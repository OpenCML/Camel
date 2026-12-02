# 审计：设计原则 + 架构 + op-semantics / generic-structure / indexed-computation / arrays-memory

只读审计。代码固定在 audit-tree（integration 91b8cfe146），按七片并行核对，各片原文表见下，路径与行号都是读到的。凡没读到代码的写"未核"。文中"论文"指 CC2027/paper 与 ECOOP2027 的 grep 判断。

## 现状条数（按各片自己的表统计，合并行已算一行）

| 片 | 已实现 | 部分实现 | 未实现 | 与规定相反 | 有两套 | 未核 |
|---|---|---|---|---|---|---|
| 设计原则 1–3.5 | 73 | 24 | 3 | 3 | 5 | 2 |
| 设计原则 3.6–5.11 | 70 | 23 | 4 | 5 | 1 | 25 |
| 设计原则 6–9 | 71 | 32 | 5 | 2 | 2 | 11 |
| 设计原则 10–14 | 36 | 20 | 9 | 2 | 1 | 9 |
| architecture 六份 | 43 | 46 | 31 | 13 | 8 | 20 |
| op-semantics + generic-structure | 54 | 14 | 8 | 0 | 3 | 13 |
| indexed-computation + arrays-memory | 37 | 44 | 21 | 3 | 0 | 15 |
| 合计 | 384 | 203 | 81 | 28 | 20 | 95 |

（自动按表格第三列首词统计，各片尾注另有细分，略有出入；"其他"类约 15 行是带括号说明的混合状态，未并入。）

## 最要紧的差距（论文陈述了、实现与规定相反/有两套/未实现；按严重度）

1. **`var` 默认仍建 `cell`（有两套）。** `src/tools/camel-cli/config.h:24` 默认 `SsaLowering::Legacy`；SSA 只是 `--lowering ssa`，对 9 类写法点名拒绝（`ssa_lowering.cpp:7-27`），拒绝文本是"等以后"式的（`semantic.cpp:1956`）。CC `03-design.tex:28` 写"编译器化成 SSA"，`05-evaluation.tex:83` 自己承认主要性能降级不是目标 SSA 设计。决策者表已列。
2. **`reinterp` 不是 `jvp`/`vmap` 的底座（未实现）。** `transforms.cml:31` 的 `reinterp` 只是打印原语数的演示遍；`jvp` 是 5363 行的独立走图（`transforms/jvp.cpp`），`vmap` 又一套（`vmap.cpp` 854 行，且点名拒绝分支/调用/循环，`vmap.cpp:728-732`）。CC `05-libraries.tex:25-36`、`fig-arch.tex:54`、`fig-vjp.tex:73` 陈述 `jvp(f)=reinterp<jvp>(f)`。规则集也不是显式交给变换，而是按算子名查族（`core/forward.h:136` `vmapRuleOf`）。
3. **自动微分有两套并存。** C++ 引擎 `src/stdlib/autodiff/`（`pullback.cpp` 5791 行）与 Camel 库 `vjp.cml` 同名导出 `grad`/`with_grad`；用例中 `from autodiff` 475 行、`from vjp` 274 行；`Gradient<F>` 签名也有两份（`types.cml:225-248` 与 `autodiff/operators.cpp:142`）。设计 9.9 要求都在库里。
4. **`Program`/`GraphId`/环境表（与规定相反）。** 函数值是 `{Program*, GraphId, 闭包}`（`core/rtdata/func.h:21-51`），`GraphId` 全仓 675 处/102 文件，环境表只在 `graph_view.h:67,288` 的声明里；CC 图注 `fig-source-graphs.tex:4` 写"FUNC 经环境表按名字调用"。
5. **节点存储仍是十四种，不是九种（有两套）。** `GCNodeKind` 含 Join/Fill/Accs/Dref，用 144/61/42/59 处；控制边组仍在（决策者表已列，本片 architecture 复核一致）。草稿整张解码（`draft.h:452`），无"基版本+覆盖层"。
6. **层次不由构建强制（与规定相反）。** `cmake/layout-blocks.cmake:22` 的 `CAMEL_LAYOUT_TRANSITIONAL` 默认 ON；守护脚本只报告（`scripts/gates.mjs:136`）；实测 64 条向上引用/41 文件；基线记 67/431、实测 72/440。`camel/kernel/` 接口目录不存在，`src/stdlib` 里 68 个文件直接包 `camel/runtime/…`。"只有语义层列举边种类"（`orderPredsOf`/`syncPredsOf` 在语义层外 72 处）与"算子 URI 字面量只在定义处"（440 处/51 文件）两条也是反的。
7. **库里的重复仍是内置回调算子，不是 `EACH`/`LOOP`（与规定相反）。** `map/filter/reduce/foreach` 是 `#op(':mark/*_arr')`（`prelude.cml:1336-1355`），七处后端各一份执行；无 `fold`、数组 `scan`、`first_of`；`reduce` 是从左到右折叠而非二分树（`prelude.cml:1347`）；`unordered_foreach/unordered_reduce` 仍在（`para.cml:17-37`，全仓 158 处引用）；`map/filter` 不要求 `pure`（`array.cml:17-18`）。CC 有 EACH 节点的陈述（`03-design.tex:19`）；"并行来自声明的性质"是 3.6 的主张。
8. **推导式有两套降级。** 默认降成 `filter`+`map` 两次调用（`core/context/context.h:82-107`），`EACH` 只在 `--comprehension each` 下走（`camel-cli/main.cpp:354-356`）；6 个计划用该开关。
9. **并发工具缺口（未实现）。** `atomic` 块、`exclusive`/`cancellable` 修饰词、`first_of` 均无（`resource_modifiers.h:19-25` 只有五个修饰词）。CC `03-design.tex:39` 仅说 Ref 原子读改写是一次访问。
10. **`println` 交回实参而非 `void`；`debug::print`/`debug::channel` 不存在（与规定相反）。** `prelude.cml:844-861`；语料里依赖返回值的写法约 123 处。`observed` 修饰词无使用者。
11. **`std::opt` 无 `rules` 参数；规则的"删除保护开关"还在（与规定相反）。** `std.cml:190-208`；`rewrite.cml:112,130,162` 的 `protect_order/protect_faults/strict/ordered`，8 文件 17 处。
12. **各后端无 `safe_fp` 同名参数**（`std.cml:186,262,279,335`）；Tiles 自留一份放宽许可掩码（`tiles/src/cuda.cpp:112`）。
13. **泛型按结构展开未完成。** `ckpt:save_tree` 内核仍在运行时读静态类型（`ckpt/src/checkpoint.cpp:319`，违反 5.5）；`tree_leaves` 仍是 C++ 建图期内建（`compile/src/gir/tree.cpp`）；Tiles 算子分派仍按名字字符串（`compiler.cpp:1353-1354`，`n.op == "…"` 125 处）。
14. **前端没分阶段、模块无纯 C 接口**：`builder.h` 4609 行、约 175 个数据成员；`camel_module_abi.cpp` 只有版本号；建图期求值器仍有两份（`builder_when.cpp:203` 与 `literal.cpp`）；求导状态仍存图里（`liftedFrom` 21 处、`tangentArgs` 25 处、`*_stated` 576 处引用）。
15. **论文未陈述但影响面大**：`each` 体写外部 `var` 无编译错误（疑，`builder_expr.cpp:1831-1838` 不检查）；`panic` 约束只做一半；递归类型点名拒绝（`TypeAliasRecursionUnrepresented`，`builder.cpp:1670-1700`）；原地更新保证只覆盖 sort/append/set_index；稀疏/量化、indexed-computation 整套（Domain/IndexMap/tabulate 等）不存在（文档自述 proposed）。

注：设计原则 §1 说文档不写裁定日期，被审的原则文本自身仍有约 40 行含 `2026-`（第 1 片统计），文档与自己的规定相悖，也列此。

---


---

# 审计第 1 片：docs/design-principles.cn.md 第 1–3.5 节（第 11–215 行）

只读审计，代码固定在 audit-tree。证据写法：`文件:行` 为我读到的代码行；"grep N 处"为我实际跑过的计数；读不到的写"未核"。论文列：CC = Camel-Archive/CC2027/paper/sections，ECOOP = Camel-Archive/ECOOP2027/paper/sections（只 grep）。var/SSA 与节点种类已由决策者查过，本页只核对并引用。

## 本组最要紧的差距（按严重度）

1. **与规定相反：`println`/`print` 交回第一个实参而不是 `void`，`debug::print`、`debug::channel` 不存在**（3.1）。规定是 `print`/`println` 写 `console`、交回 `void`，数据流里看中间值用 `debug::print(x)`。现状：`src/stdlib/prelude.cml:844-861` 全部声明 `=> T`（注释写"gives back the first one"）；`debug::print`、`resource debug::channel` 在 src 与 test 中无定义（grep `debug::print|debug::channel` 只命中 docs）。`observed` 修饰词因此没有任何使用者。语料里把 `println` 的值接着用的写法：`println(...)->` 约 89 处，`let x = println(...)` 约 34 处。语言参考 `docs/language/07_statements.md:129` 已按新规定写。论文：CC 未写这条；ECOOP 演算示例（`s-proofs.tex:355`）的 `println(x); x` 不依赖返回值。
2. **有两套 + 论文陈述了：`var` 的默认降级仍是带 `cell` 的 Legacy，SSA 只是 `--lowering ssa` 选项**（2.1、3.1、3.5）。`src/tools/camel-cli/config.h:24` 默认 `SsaLowering::Legacy`；`src/compile/src/gir/builder.h:1174`、`lowering_mode.h`、`program.cpp:233` 同；cell 机制 `newVariable` 仍在 `builder.cpp:688`、`builder_call.cpp:3236`、`builder_expr.cpp:427,567`、`builder_generator.cpp:248` 走；`:var/new` 在 src 中 60 处；SSA 路径对 9 类写法点名拒绝（`ssa_lowering.cpp:7-27` 的 `LoweringClass`），拒绝文本"`--lowering ssa does not handle … yet`"（`semantic.cpp:1956`，违反"编译器里没有等以后的拒绝"）。36 个计划文件用到 `lowering`。CC `03-design.tex:28` 写"var 命名一串值、编译器化成 SSA"；CC `05-evaluation.tex:83` 自己承认"主要性能降级不是目标 SSA 设计"。
3. **未实现：并发工具里的 `atomic` 块、`exclusive` 修饰词、`cancellable`、`first_of`**（3.3，负责人 2026-11-29）。解析器无 `atomic` 块（grep 无）；资源修饰词只有五个 `unordered idempotent overwriting readonly observed`（`src/parse/include/camel/parse/ast/resource_modifiers.h:19-25`、`kernel/include/camel/core/resource_semantics.h:146-151`），无 `exclusive`、`cancellable`；`first_of` 在 `src/stdlib` 无定义。只有"只收值的原子操作"一档已实现（`src/stdlib/state.cml:62-80` 的 `fetch_add`、`set_if_null`、`compare_and_set`）。论文：CC 仅在 `03-design.tex:39` 说"Ref 上的原子读改写是一次访问"，未陈述 `atomic` 块、`exclusive`、取消。
4. **与规定相反：函数值是 `{Program*, GraphId, 闭包}`，没有环境表；图有数值编号身份**（2.3 "没有单独的程序层……图没有另设的编号身份"）。`src/kernel/include/camel/core/rtdata/func.h:21-51`：`Function::create(program, GraphId, tupleType)`、`graphId()`、`program()`；`kernel/include/camel/runtime/graph_id.h:22` `enum class GraphId : uint32_t`；`runtime/program.h:5-8` 图表按 `GraphId` 查。环境表只出现在 `src/kernel/graph/graph_view.h:67,288-303` 的视图声明里，没有存储与实现。属图模型组，决策者核；这里记为本节规定的实现差距。
5. **部分实现：Camel 写的遍读写节点属性**（2.3）。`src/stdlib/graph.cml` 只有读文本的 `tags(n)`（:353）、`attributes_merge`（:304）、`merge_attributes`（:540）；没有通用的节点属性读写函数。
6. **部分实现：红线 3 的"分析满足合并律与单调性"没有枚举真实注册的分析**（1）。规则一半已兑现：`rewrite::check` 与 `test/plans/feat/modules/rules.plan.toml:1406` `rules.every_exported_rule_enters_the_check`；分析一半只有 `test/tools/facts/main.cpp:192-` 的 `--self-check`，用合成 kind（`check.node_tag` 等）；`Kind::merge`、`monotone` 在 `kernel/facts/include/camel/facts/facts.h:38-45` 声明、`kernel/facts/facts.cpp:1744-1760` 设定（`core.arrangeable`），测试没有遍历已注册 kind 检验（grep `monotone` 在 test/ 只命中合成 kind 与 `test/passes/test/fact_slots_check.cpp:74` 的 false）。
7. **部分实现（两个入口并存）：原生算子的效应写在 C++ 注册里，不在 Camel 签名里**（3.3 "原生算子在签名中写 `uses`"）。`src/stdlib` 中 `#op(` 共 482 处，其中 `prelude.cml` 241 处、`uses` 子句 0 处；全 stdlib 带 `uses` 的约 25 处；效应由 `src/stdlib/{io,fs,env,process,random,nn,onnx,pyplot,ckpt}/…` 的 `externalAmbient(...)` 与 `declareBuiltinOperatorSemantics` 写入记录（例 `src/stdlib/io/module.cpp:47-68`）。另有 `/// @pure` 注释 155 处（`scripts/stdlib-reference.mjs:29,65` 把它与算子记录对照），规定是"标准库不用 `/// @pure` 一类注释表达纯度"。
8. **未实现：模块顶层不能有外部写**（3.5）。语义诊断表里只有 `TopLevelVarMutable`（`kernel/core/error/diagnostics/messages/semantic.cpp:1985`），没有顶层外部写的诊断，也没有用例（顶层 `let x = println(...)` 在 test/cases 无）；实际行为未核。
9. **库里的重复与规定相反/部分**（2.1 `fold/foreach/find/race/reduce/scan`，3.6 另一片也会审到）：`map/filter/reduce/foreach` 是内置标记算子 `:mark/map_arr` 等（`prelude.cml:1337-1355`），执行端 `std/builtin/executors/builtin.cpp:383-388`、nvm（`nodevm.cpp:1075,1146`）、fvm（`fastvm.cpp:1117,1213`）、cpp（`cpp/include/camel/standalone/hof.h:54`）各一份；`reduce` 是从左到右（`prelude.cml:1347` 注释）而非二分树；库中无 `fold`、无数组 `scan`、无 `first_of`；`find/any/all` 用 `loop` 写的 `find_index`（`array.cml:97-134`），不是 `find for`。语法层 `each/find/race` 与 `EACH` 已实现。另：`para.cml:35` 的 `#op(':mark/unordered_reduce_arr')` 与 3.6 "没有 `unordered_` 一类的名字"相反。
10. **未实现：导出函数推出的资源变化时给警告；编辑器悬停显示推出的资源**（3.3）。语义诊断表无对应项；`src/tools/lang-server`、`compile/semantic/queries.cpp` 中 grep 无资源显示（悬停：未核，找不到实现）。
11. **文档自相矛盾**：第 1 节说"文档不写……裁定日期"，本片 11–215 行内含 `2026-` 的行有 40 行；代码注释中 `2026-1x-xx` 为 0 处（grep），代码侧做到了。

## 一、第 1 节 根本定位（11–37 行）

| 规定 | 现状 | 证据 | 差距 | 论文 | 规模 |
|---|---|---|---|---|---|
| 1 图是原生的，不是产物；ZEN 八条（:13-14） | 已实现 | `ZEN` 26 行共 8 条，与文本一致 | 无 | CC 03-design 全章 | — |
| 2 图变换与图优化用 Camel 写，C++ 只留小图内核；不新增 C++ 遍；现有 C++ 逐个改写成 Camel；C++ 版留作对照（`std::cxx::`）（:17） | 部分实现（进行中） | Camel 版 `opt::fold/cse/dce/inline` 在 `src/stdlib/opt.cml`（729 行），C++ 版在 `std/cxx/opt/` 并用 `std::cxx::` 前缀（`std.cml:361-435`）；求导、批处理仍是 C++：`src/stdlib/transforms/*.cpp` 共 17346 行、`autodiff/pullback.cpp`，无对应 Camel 版；是否新增过 C++ 遍：未核（树内无历史） | 变换骨架（9.9）仍是 C++ 主实现 | CC 04-implementation:43；05-evaluation:83 自述 N1 梯度用 C++ 引擎 | 大：transforms/autodiff/vmap 全组 |
| 3 遍可以改语义；提交只保证良构、确定、承诺成立（:25） | 已实现 | 提交校验 `kernel/runtime/draft_session.cpp:2230-2340`、`resources.h:427-436` | 无 | ECOOP 提交条件（a-proofs.tex，commit 212 处） | — |
| 4 红线 1：Camel 程序造不出结构坏的图；提交校验，按编辑种类分档，只在碰过的区域及其祖先里查（:28） | 已实现（结构四项每次提交全图查，比规定严；分档只作用于效应与顺序两项） | 封印 `draft_session.cpp:2095-2111`（`validateRuntimeGraphPayload/Calls/PortTypes`），环检查 `resources.h:415-417`"every build"；`EditTier` `runtime/draft.h:394-401`、`draft_edit.cpp:159`、`draft_session.cpp:2275`；Debug 构建问全部六项（:2287-2294） | 方向偏严，不是缺陷 | CC 04-implementation:43 | — |
| 5 红线 2：后端只看到可执行状态的图；后端与导出遍入口检查（:29） | 已实现 | `kernel/execute/pass.cpp:2995-3003`：多写法的图交给不 `acceptsWritings()` 的遍时报 `PassNeedsExtraction`；`execute/pass/base.h:55` 默认 false | 无 | 未逐句核 | — |
| 6 红线 3：规则入库前随机检验；分析满足合并律与单调性；测试工具枚举 rule、fact 声明（:30） | 部分实现 | 规则：`rewrite::check`（`stdlib/rewrite/module.cpp:4842`）、`rules.plan.toml:1406`；分析：`test/tools/facts/main.cpp:192-` 只测合成 kind | 未遍历真实注册的 fact kind | 否 | 小：一个枚举测试 |
| 7 红线 4：结果确定；提交校验冲突访问有先后；并行组合子固定提交顺序；饱和与提取按规范编号；预算只计轮数与节点数；重复运行比对（:31） | 部分实现 | 提交校验 `CommitCheck::Order`（`resources.h:427-430`）；预算只计 `rounds`（`rewrite/module.cpp:1751-1752`），墙钟只用于报告（:1171-1190）；"重复运行比对"：`test/tools/diff-compare.mjs:274` 有 `(again)` 同侧配置，不在快层 | 没有常开的重复运行比对；固定提交顺序、规范编号未逐项核 | ECOOP 提交条件；CC 03-design:41 | 小到中 |
| 8 红线 5：同一设备数值可复现（未授予 `nondeterministic` 时）；重复运行逐位比对（:32） | 部分实现 | `nondeterministic` 标签存在（`kernel/core/tags.cpp:107`），stdlib `.cml` 无使用；`diff-compare.mjs:13,294` 数值按声明误差界比，不是逐位 | 没有同设备重复运行的逐位比对 | CC 03-design:41 | 小 |
| 9 红线 6：承诺（`pure`、`uses`）不被违反；编译器检查，提交再校验一次（:33） | 已实现 | `UsesPromiseViolated`（`gir/builder_diagnostics.cpp:1111`、`semantic.cpp:1713`）；提交端 `CommitCheck::Effect/DeclaredEffect`（`resources.h:428,435`）；用例 `test/cases/effects/err_pure_*.cml`、`err_promise_*` | 无 | CC 03-design:37 | — |
| 10 写成"必须"的规则要有检查机制与开销分档；原理上查不了的写成契约（:34） | 已实现（原则，不逐条核） | — | — | 否 | — |
| 11 内测不考虑兼容：旧写法直接删除，不留别名、过渡层、指向新写法的诊断（:35） | 部分实现 | 过渡层仍在：`LoweringMode::Legacy` 默认（最要紧 2）；`legacy` 字样 src 中 48 处，多为 python 绑定与 dlpack（与本规则无关的占多数）；是否另有指向新写法的诊断：未核 | 过渡层 = SSA 双路径 | 否 | 见最要紧 2 |
| 12 不留过渡；诊断、注释、文档不写任务编号、裁定日期；编译器里没有"等以后"的拒绝（:36） | 部分实现 | 代码注释 `2026-1x-xx` 0 处；"等以后"的拒绝：`gir/ssa_lowering.cpp:40` 与 `semantic.cpp:1956`，另 `stdlib/tiles/src/compiler.cpp` 1 处 "not supported yet"；本文档自身 40 行带 `2026-` | SSA 拒绝文本；文档自身带日期 | 否 | SSA 见最要紧 2 |
| 13 自己的库尽量用 Camel 写（:37） | 部分实现 | 见第 2 行与最要紧 9 | 同上 | CC 05-libraries | 大 |
| 14 只建模计算意图；规则系统不改变程序即图；语言元素与图直接对应；不限于 AI；只有一门语言；简写语义只有一套（:15-24） | 已实现（原则性条目，不逐项核） | 类型函数 `builder_generics.cpp:2976-3018`；装饰器 `builder_decorators.cpp`（429 行，是否带自己的规则：未核） | — | CC 03 | — |

## 二、第 2.1 节 语言元素与图的对应表（逐行，45–79 行）

| 规定（行） | 现状 | 证据 | 差距 | 论文 | 规模 |
|---|---|---|---|---|---|
| 表达式、算子调用 = 节点与数据边；无人依赖的节点不执行 | 已实现 | 区域写入 GATE `builder_diagnostics.cpp:496-`；执行规则沿数据/同步边 | 无 | CC 03-design:41 | — |
| `sync` 块 = 相邻语句间的同步边 | 已实现 | 同步链只连 `isChainStatement` 的语句（`kernel/runtime/graph.cpp:1960-`）；`builder_control.cpp:1068`、`builder.cpp:2293-2312` | 无 | CC 03-design:39；ECOOP a-proofs:1104,1334 | — |
| 同一资源的效应 = 同一函数体内的顺序边 | 已实现 | `builder_resources.cpp:139-160,1416-1627`；用例 `test/cases/resources/conflict_per_resource.cml`、`test/cases/effects/` | 无 | CC 03-design:39 | — |
| 函数 = 子图，调用只是把子图节点放进更大的图 | 已实现（未专测） | `captures.cpp`、函数调用建 Func 节点 | 无 | CC 03-design | — |
| `var x = v`、读、赋值：不建节点，化成 SSA | 有两套（默认走旧路） | 见最要紧 2（决策者已查）：默认 Legacy `config.h:24`；旧路 5 处 `newVariable` 调用点；SSA 路径拒绝 9 类 | 默认仍建 cell | CC 03-design:28 陈述为 SSA | 大：`gir/builder_ssa/variables/control/expr/call/generator` 六七个文件；后端无格式变化 |
| lambda、函数作为值 = 函数常量，有捕获时再加装捕获值的节点；函数值 = 图 + 捕获 + 环境表 | 部分实现 | 捕获端口 `captures.cpp:1-15`、`builder.h:679`；`Function` 对象 `{Program*, GraphId, closure}`（`rtdata/func.h:21-51`），无环境表 | 环境表未实现；函数值带 `GraphId` 与 `Program*` | ECOOP 演算有 environment（13 处）；CC 否 | 中到大：图模型迁移，动 `rtdata/func.h`、`program.h`、5 个后端读 `graphId` |
| `f<w>` 部分应用 = 捕获了 `w` 的函数值，与 lambda 同结构 | 部分实现（未核） | `PartialApplicationRefused` 诊断（`semantic.cpp:425`）；`Bind` 节点"reserved: nothing creates one"（`runtime/node_kind.h:52`）；部分应用如何成图：未核 | 未核 | 否 | 未核 |
| `macro` 函数（`#macro`）= 可提前求值并物化为常量的子图 | 已实现 | `test/cases/compile/collections/macro_constants*.cml`、`test/cases/macro/` | 无 | 否 | — |
| `if`、`match` = 一个分支，每臂一张子图 | 已实现 | `buildBranch`（`builder_control.cpp`）、区域 `Arm` | 无 | CC 03-design:19 | — |
| `a ?? b`、`a !! b` = 一个分支 | 已实现 | `builder_control.cpp:1093-1190`（两臂 + `TagIsNull/TagIsError`） | 无 | CC 03-design:23 | — |
| `x -> f`，`x` 是 `T?`/`T!` 而 `f` 只收 `T` = 一个分支 | 已实现 | `peelPipeReceiver` `builder_control.cpp:1287-1330` | 无 | CC 03-design:23 | — |
| `x!` = 一个分支，为空/出错的臂是故障节点 | 已实现 | `visitUnwrapBrchNode` `builder_control.cpp:1191-` | 无 | CC 03-design:23 | — |
| `a && b`、`a \|\| b` = 一个分支；`&`、`\|` 是普通算子 | 已实现 | `builder_control.cpp:1499,1664,1780,1843` | 无 | 否 | — |
| `if x != null` 与对 `x` 的 `match` 同一张图（收窄） | 已实现 | `builder_control.cpp:1685-1740`、`isNarrowedName` :1628 | 无 | 否 | — |
| 值进入 `T?`、`T!`：每层一个装入节点 | 已实现 | 算子 `:op/enter`（`stdlib/autodiff/pullback.cpp:4401` 注释；builder 插入） | 无 | 否 | — |
| `enum` 构造与 `match`；`T?`/`T!` 可看作内建两个 enum | 已实现（后半句非规范） | `builder_enum.cpp`（618 行）；`T?`/`T!` 是 `TupleType::nullable/fallible`（`builder_control.cpp:1301-1304`），不是 enum 类型 | "可以看作"不算差距 | 否 | — |
| `fail('Kind', message)` = 产生故障的算子节点，类型 `never` | 已实现 | `prelude.cml:1370-1374` `#op(':op/fail') … => never panic` | 无 | CC 03-design:23 | — |
| 故障隔离 `attempt` = 对子图的带标记调用 | 已实现 | `prelude.cml:1387` `#op(':mark/attempt')`；`builder_call.cpp:2711-2715` | 无 | CC 03-design:23 | — |
| `each for x in xs if c do e`、推导式 = `EACH`；冲突时是按下标收集的 `LOOP` | 已实现 | 文法 `parse/src/syntax/parser_expr.cpp` 的 `eachExpr`（builder_rule.cpp 注释 :1596）；`GCNodeKind::Each` `node_kind.h:59-80`；退回 LOOP 诊断 `EachFallbackToOrderedLoop`（`builder_control.cpp:3171`） | 无 | CC 03-design:19；ECOOP each 478 处 | — |
| `fold`、`foreach` = 用 `loop` 写成的库函数 | `fold` 未实现；`foreach` 与规定相反 | grep `export func fold` 在 array/prelude 无；`foreach` 是 `#op(':mark/foreach_arr')`（`prelude.cml:1355`） | 内置标记算子而非 Camel 写成 | 否 | 中：5 个后端的 `evalMarkedOperator_*` |
| `find`、`race`（`find/any/all/first_of` 用它们写）= `EACH`，汇合方式取首 | 部分实现 | 语法与 `RepetitionForm::Race`（`core/repetition_form.h:12,26`、用例 `test/cases/consistency/comprehension/race_*.cml`）；库 `find/any/all` 是 `find_index` 的 `loop`（`array.cml:97-134`）；`first_of` 无 | 库没改用 `find for`；`first_of` 缺 | 否（CC 无；ECOOP race 130 处是演算内部） | 小到中 |
| `reduce`、`scan` = 二分递归写成的库函数，合并树由定义给出 | 与规定相反 | `reduce` 是 `#op(':mark/reduce_arr')`、注释"combined from left to right"（`prelude.cml:1347`）；数组 `scan` 不存在（`stream.cml:126` 有流的 `scan`） | 内置、左折叠、无树 | 否 | 中：浮点逐位一致（3.6）依赖这棵树 |
| 泛型函数 = 子图模板，每组具体类型一张子图 | 已实现 | `builder_generics.cpp`（3117 行）；特化键含类型与资源（`core/type/composite/func.cpp:211-238`、`runtime/specializations.h:92-98`） | 无 | CC 03 | — |
| 类型函数 = 建图时求值，图上不留节点 | 已实现 | `builder_generics.cpp:2976-3018` | 无 | 否 | — |
| 标签 `#` = 声明或节点上的编译期事实，不产生节点 | 已实现 | `builder_tags.cpp`（938 行）、`kernel/core/tags.cpp` | 无 | 否 | — |
| `loop` 表达式 = 一个 `LOOP` 节点，带条件区域、体区域、状态边 | 已实现 | `node_kind.h:59-68`、`kernel/runtime/loop.cpp` | 无 | CC 03-design:19 | — |
| 模块顶层的 `let` = 公共 root 图上的一个节点 | 已实现 | `captures.cpp:5-8`、`gir/program.cpp` `rootGraph_` | 无 | 否 | — |
| 函数用到顶层值 = 捕获端口，绑定到"模块 + 名字"；不出现跨图的节点引用 | 部分实现 | 捕获端口绑定到起源**节点**（`captures.cpp:5-8`、`builder.h:679 captureOriginOf_`），不是"模块 + 名字"；冻结图里端口是否带跨图节点引用：未核 | 绑定对象是节点不是名字 | 否 | 未核 |
| `import { f } from m` 不建任何节点；导入泛型函数每组类型一个实例，属声明它的模块 | 已实现（实例归属未逐项核） | `builder_modules.cpp` | 归属未核 | 否 | — |
| `namespace`、`using namespace`、`m::f` 图上无痕迹 | 已实现 | `compile/src/gct/builder.cpp:671,1985` | 无 | 否 | — |
| 遍 = 把一张图变成另一张图的程序；开放流水线 | 已实现 | `kernel/execute/pass.cpp` | 无 | CC 04-implementation:21 | — |

## 三、第 2.2–2.5 节（81–105 行）

| 规定 | 现状 | 证据 | 差距 | 论文 | 规模 |
|---|---|---|---|---|---|
| 2.2 不应出现跨图的节点引用；图与图之间只有"图引用图" | 部分实现 | 调用节点指向被调图（`funcTarget`）；捕获起源见上；其余未核 | 未核 | ECOOP environment | — |
| 2.2 对外节点种类九种 | 与规定不一致（决策者已查，仅引用） | 视图 `NodeKind` 十种含 `Each`（`kernel/graph/graph_view.h:150-161`）；冻结图 `GCNodeKind` 仍有 `Fill Accs Join Dref`（`node_kind.h:40-68`），`Bind` 保留 | 见决策者节点种类核查 | 否 | 大，图模型迁移 |
| 2.2 结构节点拥有区域；臂只有区域一种形态；输入按端口组读 | 区域已实现；端口组"按组名取"未核 | `RegionKind::Arm/LoopCond/LoopBody`（`runtime/region_roots.cpp:20-30`）、Each 区域（`node_kind.h:70-80`） | 端口组未核 | CC 03-design:19 | — |
| 2.3 图的数据模型只收通用概念；节点属性对 Camel 写的遍可读写 | 部分实现 | 见最要紧 5 | 写缺 | 否 | 小到中 |
| 2.3 图与程序是不可变值，无单独的程序层；函数值 = 图 + 捕获 + 环境表；图无数值身份 | 与规定相反 | 见最要紧 4 | `Program`、`GraphId` 仍是核心 | ECOOP environment（演算）；CC 否 | 大 |
| 2.4 单张图没有容量上限；编号 32 位 | 已实现 | `gc_node_ref_t = uint32_t`（`node_kind.h:22`、`core/tags.h:56`）、`GraphId : uint32_t` | 无 | 否 | — |
| 2.4 图、类型、元数据三块空间总上限各 256 MB | 部分实现 | `kernel/include/camel/core/mm.h:25-27`：graph、perm、meta 各 256 MB；"类型"对应哪块：未核 | 名称对应未核 | 否 | — |
| 2.5 图不要求都能写回源码；`std::cml` 尽力导出，写不出的如实报位置与原因 | 已实现 | `stdlib/std/cml/cml.cpp:2069-` 的 obstacle 报告 | 无 | 否 | — |
| 2.5 标签跟着所贴的声明走，`std::cml` 都写回 | 已实现（未逐项核） | `cml.cpp` | 未核 | 否 | — |
| 2.5 大的常量放在旁边的数据文件中由源码引用 | 未实现（未见） | `cml.cpp` 中 grep `data file/sidecar/ofstream` 无 | 数组按字面量内联 | 否 | 小到中 |

## 四、第 3.1 节 按依赖求值（111–129 行）

| 规定 | 现状 | 证据 | 差距 | 论文 | 规模 |
|---|---|---|---|---|---|
| 给 `var` 赋值不是效应；没人读的赋值不计算；`var` 形参最终值由调用处写回 | 有两套（默认 Legacy 建 cell） | 最要紧 2；`UnusedAssignedValue`（`semantic.cpp:2113`、`builder_diagnostics.cpp:1360-1420`） | Legacy 下赋值是对 cell 的写 | CC 03-design:28 | 同最要紧 2 |
| 外部资源与句柄的写由所在区域用到：每个区域出口放一个 `GATE`，第一输入是区域值，其余输入是写节点，写之间不加边；图上无另外的"必须执行"规则；提交不重连 | 已实现 | `Builder::layRegionWriteEdges` `builder_diagnostics.cpp:496-`，`program.cpp:1188` 调用；`writesForRegionOf` :384-；`region_roots.cpp` 头注释 | 例外：无结果、无人读的区域不放 GATE（:520-540 注释） | CC 03-design:39（"exit gate…writes are additional data inputs"） | — |
| 不设"没人用的效应"的编译错误；非同步体里的裸 `println(x)` 照样执行 | 已实现 | 同上 GATE | 无 | 否 | — |
| 一个节点执行当且仅当它所在区域里一个要执行的节点用到它；分支/循环整体用到各臂体从外面读的值 | 已实现 | 执行规则沿数据/同步边；`region_roots.cpp:44-` 决定区域；自由安排的计算可下沉（`core.arrangeable`） | 无 | CC 03-design:41 | — |
| 顺序不决定是否执行：顺序边只排序 | 已实现 | `EdgeKind::Order` 注释"carries no used"（`graph_view.h:184-188`）；`pass.cpp` 每个遍前后比对效应顺序 | 无 | CC 03-design:39 | — |
| 程序输出与调试观察分开：`print/println` 交回 `void`；`debug::print(x)` 交回 `x`；`debug::channel` 是 `observed` | 与规定相反 | 最要紧 1 | 返回值错；`debug::*` 缺 | 否 | 中：prelude 声明与 `:io/print` 系算子、约 89+34 处语料用法 |
| 边只有数据、同步、顺序三种；数据边只一种，端口带角色 | 有两套 | 视图 `EdgeKind` 有 `Data/Sync/Order/Wait`（`graph_view.h:174-199`），`Wait` 是两种存放形式合并：同步边（侧数组）与第三段控制输入（`ctrlInputsOf` 251 处 grep、`syncInputsOf` 207 处、`orderInputsOf` 78 处）；`node_kind.h:61` "Ctrl inputs ordering" | 等待有两种存放形式并存，靠视图合并 | CC 03-design:39 写"三种" | 大：`runtime/graph.cpp`、`draft*.cpp`、`std/exec/*` 读控制输入，动冻结块格式 |
| 执行规则：从结果出发沿数据/同步边可达的节点执行，顺序边不参与；三种边都遵守 | 已实现 | 同上 | 无 | CC 03-design:41 | — |

## 五、第 3.2 节（130–148 行）

| 规定 | 现状 | 证据 | 差距 | 论文 | 规模 |
|---|---|---|---|---|---|
| 函数编译成自己的子图，外部调用不改变其结构；`main` 的 sync 不延伸进被调函数 | 已实现（未逐例核） | `builder_resources.cpp`、`builder_control.cpp`；`test/cases/effects/` | 无 | CC 03-design | — |
| 纯计算是确定的；会变的操作要么是效应（`now()`）要么声明不确定（`first_of`、按到达顺序的 `merge`） | 部分实现 | `now()` 读时钟（`time.cml:10-13`）；`nondeterministic` 标签存在但 stdlib 无使用；`first_of` 无；流的 `merge` 在 `stream.cml` grep 无 | 两个例子库函数不存在 | CC 03-design:41 | 小 |

## 六、第 3.3 节 资源、`uses` 与 `pure`（150–178 行）

| 规定 | 现状 | 证据 | 差距 | 论文 | 规模 |
|---|---|---|---|---|---|
| 读是依赖；读资源也是一次访问并记在类型里；只读资源（`graph`、`spelling`）从不排序 | 已实现 | `stdlib/graph.cml:65-72`；`readonly` 修饰词；用例 `err_write_readonly_resource.cml`、`readonly_resource_read.cml` | 无 | CC 03-design:37 | — |
| 效应就是写；`uses R` 列出碰到的外部资源，`pure` 表示无写入 | 已实现 | `UsesPromiseViolated`；`test/cases/effects/err_pure_*.cml` 一组 | 无 | CC 03-design:37 | — |
| 资源分内部/外部：句柄；外部资源由库用 `resource` 声明，可分组；`console/fs/clock/env` 默认可见 | 已实现 | `standardResourceNames()` `kernel/core/resource_semantics.cpp:760`；`export resource` 在 `graph.cml:69`、`process.cml:20`、`random.cml:30`；用例 `err_group_cycle.cml`、`exported_resource_*.cml`、`err_resource_not_imported.cml` | 无 | CC 03-design:37 | — |
| 资源声明不带 `var`；运行期间不变的外部东西是值 | 已实现（未专核诊断） | — | 未核 | 否 | — |
| 怎样划分资源：`console` 三条通道一个资源，运行时写 stderr、读 stdin 前先刷 stdout | 部分实现 | `console` 一个资源（`resource_semantics.cpp:760`）；"先刷出 stdout"：未核 | 刷新规则未核 | 否 | 小 |
| 握着什么类型就提到什么：闭包类型提到捕获物里握着的全部句柄 | 已实现 | `ResourceSignature::captures` 进类型键（`func.cpp:221-224`）；用例 `callback_captured_handle_opt.cml`、`err_closure_capture_pure.cml` | 无 | 否 | — |
| 资源是函数类型的一部分：`uses` 逗号列表不加括号；原生算子在签名中写 `uses`；没写视为写"全局" | 部分实现 | 类型打印 `core/type/text.cpp:273-326`、`resource_semantics.cpp:815`；"没写视为全局"`operator_semantics.cpp:332`、`operator_table.cpp:460`；`:` URI 的标准库算子没声明报 `OperatorAccessesUndeclared`（`operator_semantics.cpp:325-329`）；多数标准库算子在 C++ 注册里声明 | 见最要紧 7 | 否 | 中：把 `externalAmbient(...)` 搬进 `.cml` 签名 |
| `uses` 只列外部资源与句柄形参，`var` 表示写，`var` 不写进 `uses` | 已实现 | `VariableInUses` `semantic.cpp:1137`；用例 `err_variable_in_clause.cml` | 无 | CC 03-design:37 | — |
| Camel 函数的资源由编译器推出（递归取不动点）；显式 `uses` 是承诺；导出函数推出的资源变化时给警告；悬停显示 | 部分实现 | 不动点 `builder_resources.cpp:974-1016,1285`；`UsesPromiseViolated`；警告与悬停 grep 无（最要紧 10） | 警告、悬停缺 | CC 03-design:37 | 小 |
| 推断只看函数体、自下而上，按调用图强连通分量求最小不动点 | 已实现 | `builder_resources.cpp:974-1016,1285`；用例 `err_inferred_invariant_position.cml`、`ok_recursive_pure.cml`、`inferred_recursive_is_empty.cml` | 无 | 否 | — |
| 效应以资源声明为准；签名里的 `var` 由资源声明检查 | 已实现 | `ReadonlyWriteModifier`、`err_write_readonly_resource.cml` | 无 | 否 | — |
| `pure` 承诺无写入，读什么都行；标准库不用 `/// @pure` 注释表达纯度 | 部分实现 | `pure` 与用例 `pure_reads_a_ref.cml`、`pure_writes_an_external_resource_is_refused.cml`；`/// @pure` 注释 155 处（bytes 4、json 12、tensor 23+54、nn 22、prelude 18、optim 10…） | 注释仍在（`scripts/stdlib-reference.mjs:29,65` 与记录对照） | CC 03-design:37 | 小：删注释并改检查器 |
| 一个函数的资源集在类型里只有一种读法；显式 `uses` 是上界；超出报 `UsesPromiseViolated` 并点出第一个超出点 | 已实现 | `func.cpp:211-238`、`UsesPromiseViolated` | 无 | 否 | — |
| 没写资源子句的函数类型对资源泛型；资源分量进特化键；实参资源集须包含于形参要求的；值的类型打印推断出的子句 | 已实现 | 类型键含资源 `func.cpp:211-238`；打印 `text.cpp:273-326`；用例 `generic_parameter_takes_instantiation.cml`、`pure_parameter_takes_lambda.cml` | 无 | 否 | — |
| 冲突的访问自动有序：读用到之前最近的写（数据边），之后的写等这次读完成（顺序边）；调用是一次访问 | 已实现（"读接最近写"未单独核） | `orderEffectsOnOneResource`；用例 `two_calls_through_values_keep_both_writes.cml`、`two_references_write_one_object.cml` | 数据边一半未核 | CC 03-design:39；ECOOP | — |
| 算子的纯度必须声明；没声明按有效应；仓库内标准库逐个声明，第三方漏了给提示 | 已实现 | `operator_semantics.cpp:320-332`（`:` 开头 URI 未声明报 `OperatorAccessesUndeclared`，模块算子保守读） | 无 | 否 | — |
| 算子是否可能故障由声明说出（`panic`）；标准库由检查核对有故障路径的算子都写了 `panic` | 部分实现 | `test/tools/oprecord/main.cpp`；`test/plans/feat/modules/operator_faults.plan.toml` 只核标量内置算子的 `faults` | 非全标准库 | CC 03-design:37 | 小到中 |
| 资源修饰词 `unordered idempotent overwriting readonly observed`；可叠加，矛盾组合在声明处报错 | 已实现（`observed` 无使用者） | `resource_modifiers.h:19-25`、`conflictOf`（`resource_semantics.h:165-183`）；诊断 `UnorderedOverwritingResource/ReadonlyWriteModifier/ObservedReadonlyResource`；用例 `err_resource_*` | 规定的 `debug::channel` 不存在 | 否 | 见最要紧 1 |
| 句柄类型：`#resource` 类型的每个值是独立资源；`uses 形参名`；同类型句柄名按书写顺序 | 已实现 | `HandleTypeNotNominal` `semantic.cpp:1113`、`handleOrderKeyOf` `builder_resources.cpp:139-160,746-775`；用例 `two_references_write_one_object*.cml`、`err_handle_not_nominal.cml` | 无 | CC 03-design:37 | — |
| 并发不需要 `async/await`；运行时在效应等待时执行其他就绪节点 | 未核 | `std::prl`；未核 | 未核 | 否 | — |
| 竞争只出现在程序声明的地方：每次访问原子；`unordered` 资源；只收值的原子操作；`atomic` 块；`exclusive` 修饰词；没有锁对象 | 部分实现 | `unordered` 在；`fetch_add/set_if_null/compare_and_set` 在 `state.cml:62-80`（对 struct 的 `compare_and_set` 拒绝：`test/cases/compile/ref/err_compare_and_set_struct.cml`）；`atomic` 块、`exclusive` 缺 | 缺 `atomic` 块与 `exclusive` | 否 | 中到大：文法、修饰词、建图、`prl` 调度 |
| 取消：`cancellable` 资源/算子；`first_of(a, b, …)` 取先成功者并取消其余 | 未实现 | grep `cancellable`、`first_of` 在 src 无（仅无关的 `find_first_of`） | 全缺 | 否 | 中 |
| 不同资源互不影响；要顺序就写同步块 | 已实现 | `conflict_per_resource.cml`；`builder_diagnostics.cpp:496-` 注释 | 无 | CC 03-design:39 | — |
| 要执行的效应之间按书写顺序；遍去掉可能出故障计算的最后一个用处又要保留时，交给一个 `GATE`；写回源码是 `sync` 块 | 已实现（GATE 机制）；写回未核 | `builder.cpp:2293-2312`、`builder_call.cpp:3630,3662`、`facts/arrangeable.h:1-50` | 写回 `sync { … }` 未核 | 否 | — |
| 计时用 `time::timed(f, x)`；重复测量用 `bench::timeit` | 部分实现 | `stdlib/time.cml:45` `timed`；`timeit` 在 `stdlib/perf.cml:40`，模块名 `perf` 而非 `bench` | 模块名不符 | 否 | 小 |

## 七、第 3.4 节 `sync` 块（180–191 行）

| 规定 | 现状 | 证据 | 差距 | 论文 | 规模 |
|---|---|---|---|---|---|
| 块执行时，其直接语句里的效应一定发生并按书写顺序；纯计算可自由安排；故障可观察 | 已实现 | `isChainStatement` `kernel/runtime/graph.cpp:1960-2012`；`builder_diagnostics.cpp:322,411` | 无 | CC 03-design:39；ECOOP a-proofs:1104 | — |
| "可自由安排的计算"是一个谓词，处处同用 | 已实现（读法略有分叉） | `facts::nodeIsFreelyArrangeable` 被 `graph.cpp:1121,2466`、`graph_edges.cpp:1205`、`draft_inline.cpp:1922`、`tiles/src/region_outline.cpp:167` 共用；另 `Builder::calleeIsFreelyArranged`/`bodyHoldsNoChainStatement`（`builder_diagnostics.cpp:340-380`）在编译期自走一遍被调函数体 | 调用一项由编译期另走一遍而非查 fact；含义一致（递归不可自由安排、循环一律不可），记为第二条读路 | CC 03-design:41 | 小 |
| 同步块是只在块内存在的时间线；链尾连到块的值，非独有时经 `GATE` | 已实现 | `builder_control.cpp:425-499,841,1068-1087`、`builder.cpp:2293-2312`、`graph.cpp:2014-2030` | 无 | CC 03-design:39 | — |
| 块里按求值顺序排成一条线（含同一语句里不同资源上的两个效应） | 已实现（未逐例核） | `builder_control.cpp:4980-4994` | 未核 | 否 | — |
| 同步链的拼接；含效应或故障的分支是链上一条语句；没有占位节点 | 已实现 | `draft_inline.cpp:2574`、`draft.cpp:1615,1709,1757,2602`；`GCNodeKind::Sync` 已删（`node_kind.h:55-57`） | 无 | 否 | — |
| 计时用 `time::timed`，保证不被提前算掉、不被挪走或合并，并在设备上等计算完成 | 部分实现 | `time.cml:36-48` `#op('time:timed')`；"设备上等计算完成"未核 | 设备同步未核 | 否 | 小 |
| 同步块不向内继承 | 已实现 | `builder_control.cpp`；`test/cases/effects/`、`test/cases/compile/block_identity` | 无 | 否 | — |
| 同步块可当值；块里点名 `a;` 算用到 | 已实现（未逐例核） | `builder_control.cpp:1086-1087 behindSyncGate` | 未核 | 否 | — |

## 八、第 3.5 节 引用、`var` 与 `let`（192–215 行）

var/SSA 整体状态已由决策者查过，这里只列各条规定的代码状态。

| 规定 | 现状 | 证据 | 差距 | 论文 | 规模 |
|---|---|---|---|---|---|
| `var` 是会被重新绑定的名字，值本身不可变；语言里没有可变单元 | 有两套 | 最要紧 2 | 默认 Legacy 建 cell | CC 03-design:28 | 大 |
| `let` 不能重新绑定；把 `let` 传给 `var` 形参是编译错误 | 已实现 | `ImmutablePassedToVarParam` `semantic.cpp:209`、`AssignmentTargetNotVariable` :217 | 无 | 否 | — |
| 可变性在声明处写明；非 `var` 形参被赋值是编译错误 | 已实现（未单独核赋值错误项） | `AssignmentTargetNotVariable` | 未核 | 否 | — |
| `var` 形参是"传入值、传回新值"；实参必须是 `var` 名字或以它开头的路径；同一次调用两个 `var` 实参同根是编译错误 | 已实现；SSA 路径点名拒绝 | `VarArgumentSameRoot` `semantic.cpp:1977`、`VarArgumentTypeMismatch` :257；SSA 拒绝类 `LoweringClass::VarArgument` | SSA 路径拒绝此类 | CC 03-design:28 | 同最要紧 2 |
| `var` 上下文参数同样传入传回；不能部分应用 | 已实现 | `VarContextParameterCannotBeBound` `semantic.cpp:1889`、`PartialApplicationRefused` :425 | 无 | 否 | — |
| 微分与变量：被求导函数里可用 `var`；梯度经过 `Ref` 读写时直接拒绝并给明确诊断 | 部分实现 | 用例 `test/cases/modules/autodiff/grad_refuse_var.cml`、`library_refuses_variable_read.cml`、`library_refuses_write_in_loop.cml`；`differentiationRefusal`（`autodiff/operators.cpp:89-92`）里未见 `Ref`，专门诊断未核 | 未核 | 否 | 小 |
| 状态作为值流动是首选写法 | 已实现（写法） | `docs/design/state/README.cn.md` 第 4 节；`state.cml` | 无 | CC 03-design:28 | — |
| 闭包捕获的是值；闭包不能给外面的名字赋值 | 已实现 | `ClosureAssignsCapturedName` `semantic.cpp:1865` | 无 | 否 | — |
| 闭包提到的 `var` 从创建到最后一次被用到不得再赋值 | 已实现 | `CapturedVarWrittenAfterTheClosure` :1873、`CapturedVarHandedToVarParameter` :1881、`CaptureAfterRecursiveCall` :465 | 无 | 否 | — |
| 模块顶层只有声明，顶层 `var` 编译错误 | 已实现 | `TopLevelVarMutable` `semantic.cpp:1985` | 无 | 否 | — |
| 模块顶层不能有外部写 | 未实现（未见） | 最要紧 8 | 无诊断 | 否 | 小 |
| 共享可变状态用 `Ref<T>`；句柄本身不可变；`Ref` 内容里不能再有 `Ref` | 已实现 | `state.cml:41-90`；`RefContentHoldsRef` `semantic.cpp:1849` | 无 | CC 03-design:37 | — |
| 可以给以 `var` 开头的路径赋值；越界是故障；无人共享时原地改 | 已实现；SSA 路径点名拒绝 | SSA 拒绝类 `PathWrite`（`ssa_lowering.cpp`）；Legacy 支持 | 同最要紧 2 | 否 | 同最要紧 2 |
| 读 `var` 读到最近一次绑定；没人读的绑定不计算；赋值当值用时是写进去的值节点；`x op= e` 即 `x = x op e`；`return e` 与 `e` 同图 | 已实现（Legacy 与 SSA 各自）；`return` 同图有用例 | `test/cases/compile/block_identity`；`UnusedAssignedValue` `semantic.cpp:2113` | 无 | 否 | — |
| `var` 一律化成 SSA：分支里赋值是分支的一个结果；循环体里赋值自动成为循环携带的状态；没有保留单元的情形 | 有两套 | 最要紧 2；SSA 对 `Arm`、`LoopCarried`、`Captured` 等 9 类点名拒绝 | 默认旧路径 | CC 03-design:28 | 大 |
| `var` 的类型标注是上界；调用时按当前绑定值的类型算 | 未核 | 未专门核；Legacy 下 `typedCell`（`builder_expr.cpp:563`） | 未核 | 否 | 未核 |

## 仍未决的规定

- 第 1 节："内核里放什么不靠一条固定判据，逐个具体讨论"（:17）——设计层面开放，不是实现差距。
- 第 2.1 节："`T?`/`T!` 可以看作内建的两个 `enum`"（:63）——"可以看作"的说法，不是规则。
- 第 3.3 节：约定"外部资源在两次程序自己的写之间视为不变"（:156、:34）——文档自己标明是约定不是保证。
- 第 3.5 节"已知的不足"（:209）——效应追踪的已知缺陷，待研究。
- 第 3.3 节"资源修饰词……这些等式是声明它的库作出的承诺"（:171）——属契约，无法检查。

## 我没有核到的（诚实清单）

部分应用 `f<w>` 的成图方式；捕获端口在冻结图中是否带跨图节点引用；导入泛型实例归属；`var` 类型标注上界的实现；梯度经过 `Ref` 的专门诊断；`console` 先刷出 stdout 的规则；hover 显示推出资源；`timed` 在设备上等计算完成；读接最近一次写的数据边；"不新增 C++ 遍"（树内无提交历史）；并发运行时（`std::prl`）。

---

# 审计第 2 片：design-principles.cn.md 第 3.6–5.11 节（第 216–524 行）

方法：只读。代码取 audit-tree（`src/` 下路径省略 `audit-tree/`）；没有运行 camel 构建，凡标"（读码）"的是读了源码或测试语料，没有跑出读数。"未核"= 没读到代码或只读到名字，不猜。论文：CC = `Camel-Archive/CC2027/paper/sections/`，ECOOP = `Camel-Archive/ECOOP2027/paper/`，只用 grep 判断。

## 本组最要紧的差距（按严重度）

1. **库里的重复仍是内置算子，不是 `EACH`/`LOOP`（与规定相反）**：3.6 "库里的重复全部用 Camel 写……没有内置的重复算子"，实现里 `map/filter/reduce/foreach` 都是 `#op(':mark/*_arr')`（`src/stdlib/prelude.cml:1336-1355`），由回调后端的 C++ 算子执行，散在 nvm、fvm、prl、cml 宏求值、C++ 独立导出等七处后端；`fold`、数组 `scan` 不存在，`find/any/all` 用手写 `loop` 写（`src/stdlib/array.cml:100-136`），没有 `first_of`。
2. **推导式有两套降级（有两套）**：设计说推导式是糖、降成 `EACH`（冲突时降成 `LOOP`）；实现默认降成内置算子 `filter`+`map` 两次调用（`src/kernel/include/camel/core/context/context.h:82-107` 默认 `Calls`），`EACH` 只有 `--comprehension each` 才走（`src/tools/camel-cli/main.cpp:354-356`，`src/compile/src/gct/builder_data.cpp:419`）。读码看，有 6 个测试计划用这个开关。
3. **`map`、`filter` 不要求元素函数 `pure`（与规定相反）**：声明是 `with <f: (item: T) => U>`（`prelude.cml:1336-1343`），`array.cml:17-18` 明写"None of them asks for a pure function"；诊断注册表里没有对应诊断（`src/kernel/diagnostics/registry.tsv`）。论文 CC 没陈述，但 3.6 把"并行来自声明的性质"当作主张。
4. **`unordered_foreach`、`unordered_reduce` 仍在（与规定相反）**：设计说"库里没有 `unordered_` 一类的名字"，`src/stdlib/para.cml:17-37` 仍导出，外加 `:mark/unordered_*_arr` 算子；全仓引用 158 处（含 src 的 `builtin.cpp`、`builtin_semantics.cpp`、`cml.cpp`、`taskflow.cpp/.h`、`index_semantics.h`，及 test 17 个文件、docs 十余处）。repetition 设计（`docs/design/repetition/README.cn.md:53`）要求它和 `:mark/*_arr` 一起删。
5. **`reduce` 不是二分递归、不是逐位确定的树（与规定相反）**：设计是 `reduce(xs, op, unit)` 平衡二叉树，所有后端逐位相同；实现是 `with <f, initial>` 的从左到右折叠（`prelude.cml:1347-1349`，注释 "combined from left to right"），数组上没有 `scan`（只有 `stream.cml:126` 的流）。
6. **`each` 体里给外面 `var` 赋值应是编译错误——找不到这条检查（疑未实现）**：诊断注册表无对应项；`visitRepetitionRegion`（`src/compile/src/gct/builder_expr.cpp:1831-1838`）不检查；`test/cases/consistency/comprehension/` 24 个文件里没有"each 写 var"的负例。（读码，未运行。）
7. **`panic` 的约束只做了一半（部分实现）**：`panic` 能写、能解析（`parser.cpp:1018`、`ast/builder.cpp:798`），但设计要求的"有函数体的函数写 `panic` 是编译错误"没有诊断（`clause->panic()` 在编译器里只被 `gct/builder.cpp:1213` 读一次）；"`panic` 不进函数类型"也与 `src/parse/src/ast/type.cpp:102,130` 把 `panic` 并入函数类型文本不一致（未核是否参与同一性）；"会不会故障"的事实对 `Loop`、经函数值的调用一律记 `mayFault=true`（`src/kernel/runtime/effects.cpp:88-97`），与"故障只从故障源产生、互相调用求最小不动点"不是一回事。
8. **`Gradient<F>` 等函数类型有两份（有两套）**：设计 5.6 要求"由标准库声明，不由 C++ 另算一份"。`src/stdlib/types.cml:225-248` 已声明 `Gradient/ValueAndGradient/Vjp/Jvp`，但自动微分仍用 C++ `gradientSignature` 另算（`src/stdlib/autodiff/operators.cpp:142,147`，`pullback.cpp:5321,5689`）；`autodiff/signatures/autodiff.cml:5-20` 的头注释还说"`grad` has no declaration"，与同文件 54 行的声明矛盾。
9. **递归类型被"点名拒绝"（部分实现）**：5.2 说经数组、映射、集合、`enum` 的递归都允许；实现只放行"结构体经数组"，结构体经映射/集合、别名经数组都报 `TypeAliasRecursionUnrepresented`（`src/compile/src/gct/builder.cpp:1670-1700`；用例 `test/plans/feat/compile/surface.plan.toml:243-262` 两条）。
10. **`Range` 值只落地一半（部分实现，设计文字已自承）**：`range(a,b,s)` 仍返回 `int[]`（`prelude.cml:1066`）；`map/filter/foreach/find/reduce/is_empty` 作用在 `Range` 上都是 `to_array(r)->…`（`prelude.cml:1099-1169`），即先建数组，与"在任何位置都不建数组"相反；库内 `range(` 26 处、`to_array(` 13 处。
11. 其余较小：9 条诊断消息仍写旧的包写法 `..xs`（语言已是 `...xs`，`messages/semantic.cpp:988-997` 等）；`LOOP` 的"每轮收集输出"只有 ONNX 导出器用（`src/stdlib/onnx/exporter.cpp:231-408`），内核与源码侧未见；`--diag-format json` 的诊断走标准输出（`camel-cli/main.cpp:225`，`docs/cli.md` 已写明例外）；设计文档自身 4.2（推导式 = `filter`+`map`）与 3.6（推导式 = `EACH`/`LOOP`）互相矛盾，5.4 又写缺终点的范围"一直数下去"而 4.2 说区间只有有终点的形式。

---

## 3.6 高阶算子与并行

| # | 规定 | 现状 | 证据 | 差距 | 论文 | 规模 |
|---|---|---|---|---|---|---|
| 1 | `map`、`filter` 要求元素函数是 `pure`，传入带效应的函数是编译错误并点出写了什么（3.6） | 与规定相反 | `prelude.cml:1336-1343` 签名无 `pure`；`array.cml:17-18`；注册表 715 行里无相应诊断（grep Pure 只得 `UnusedPureResult`、`PureAndUses`） | 声明改 `pure`、加诊断 | 否（CC 03-design 无；ECOOP `s-defs.tex:27` 只定义纯函数） | 改 `prelude.cml`、compile 一处检查、诊断一条；不动后端；用到 `map/filter` 的库与语料可能要补 `pure` |
| 2 | 重复两种，图上各一种节点（`LOOP`/`EACH`），语言里各一个表达式（3.6） | 已实现 | 解析 `parse/src/syntax/parser_expr.cpp:97`；GIR `builder_control.cpp:2983-2995`；区域 `kernel/graph/graph_view.h:229-231` | — | CC `03-design.tex:19`（EACH 节点）；ECOOP 否 | — |
| 3 | `EACH` = 迭代空间+体区域+汇合方式；顺序后端按下标、字节码降成循环、并行切块（3.6） | 已实现（读码） | `context.h:82-85` 注释"每个后端都已能跑 EACH"；`std/exec/include/camel/execute/loop_frame.h:228-240`；`prl/taskflow.cpp:2228-2238` | 未运行验证 | CC `03-design.tex:19` 仅提节点 | — |
| 4 | `each` 体里给外面的 `var` 赋值仍是编译错误（3.6） | 未实现（疑，读码） | 注册表无此诊断；`gct/builder_expr.cpp:1831-1838` 无检查；24 个 `consistency/comprehension/*.cml` 无此负例 | 补检查与负例；先实测确认 | 否 | compile 一处，诊断一条 |
| 5 | `find`、`race` 与 `each` 同头，值为 `T?`，图上都是 `EACH` 只差汇合方式（3.6） | 已实现 | `ast/builder_expr.cpp:1605-1606`；`builder_control.cpp:2990-2995`（`First`/`Fastest`）；用例 `find_for_one_or_none.cml`、`race_*.cml` | — | 否 | — |
| 6 | `find` 取下标最小命中及其之前的故障；`race` 取最先成功、出错的轮不算赢（3.6） | 已实现（读码） | `prl/taskflow.cpp:2228-2238, 2454, 2493` 注释与实现 | 未运行 | 否 | — |
| 7 | 推导式是糖，各轮不冲突降成 `EACH`，否则降成按下标收集的 `LOOP`（3.6） | **有两套** | 默认 `Calls`：`context.h:86,107`；开关：`camel-cli/main.cpp:354-356`；`gct/builder_data.cpp:419` 仅在开关为 each 时建 `COMPREHENSION`；回落到有序 `LOOP`：`builder_control.cpp:3150-3180`（只在 Each 路径里）；用开关的计划 6 个（`feat/compile/literal_context`、`region_effects_each`、`static_expansion`、`feat/consistency/comprehension*`、`feat/opt/operator_records`）；stdlib 里推导式 7 处 | 默认走旧路（filter+map 内置算子），谁还走旧路：所有不写开关的程序 | 否（CC 只提 EACH 节点） | gct 一处、`context.h`/CLI 开关、6 个计划与金标；动三个后端（Calls 路径的算子） |
| 8 | 遍可把互不冲突的 `LOOP` 改写成 `EACH`，但不能替程序声明不定先后（3.6） | 未核 | — | — | 否 | — |
| 9 | 名字说结果不说调度，没有 `unordered_` 一类的名字（3.6） | 与规定相反 | `stdlib/para.cml:17,28,37`；`:mark/unordered_foreach_arr`、`:mark/unordered_reduce_arr`；全仓 `unordered_foreach|unordered_reduce` 158 处，涉及 src 7 文件、test 17 文件、docs 十余文件；`repetition/README.cn.md:53` 要求删 | 删，`each` 取代 | CC 03/04 的 "unordered" 指资源修饰词（未见 `unordered_foreach`） | para.cml、builtin/cml/taskflow 三处后端、17 个用例 |
| 10 | 库里重复全部用 Camel 写（`each`/推导式→`EACH`，`loop`→`LOOP`，递归），没有内置重复算子（3.6） | 与规定相反 | `prelude.cml:1128-1143, 1336-1355` 全是 `#op(':mark/..._arr')`；引用 `map_arr|filter_arr|reduce_arr|foreach_arr` 的文件：`builtin.cpp`(12)、`builtin_semantics.cpp`(13)、`higher_order.cpp/.h`(8)、`nodevm.cpp/.h`(16)、`fastvm.cpp/.h`(12)、`taskflow.cpp/.h`(18)、`cml.cpp`(2)、`cpp/.../hof.h`(4)、`frame.h`、`jvp.cpp`、`reduce_loop.cpp/.h` | 全部换成 Camel 写，删算子与四处后端分支 | 否 | 动全部执行后端（nvm、fvm、prl、cml 宏、C++ 独立导出）与 `reduce_loop`、`jvp` 变换 |
| 11 | `map(xs,f)`=`[f(x) for x in xs]`，`filter` 同理（3.6） | 与规定相反 | 同 #10 | 同上 | 否 | 同 #10 |
| 12 | `fold(xs,init,f)` 是 `loop acc = init for x in xs do f(acc,x)`；`foreach(xs,f)` 是 `loop for x in xs do f(x)`（3.6） | 未实现 | 全库 `func fold` 只有 `opt.cml`、`random.cml`、`rules.cml` 里与此无关的同名函数；`foreach` 是 `prelude.cml:1355` 内置算子 | 加 `fold`；`foreach` 改 Camel | 否 | prelude 两处 |
| 13 | `find`、`any`、`all` 用 `find for` 写；`first_of` 是 `race`（3.6） | 未实现 | `array.cml:100-136` 用 `loop`；`grep first_of src` 无命中 | 改写；补 `first_of` | 否 | array.cml、新增 `first_of` |
| 14 | `reduce(xs,op,unit)` 是二分递归平衡树，各后端逐位相同；`scan` 用同样的树（3.6） | 与规定相反 | `prelude.cml:1347-1349` `with <f, initial>`，注释"from left to right"；`prelude.cml:1169` 的 Range 版同；数组 `scan` 不存在（只有 `stream.cml:126`） | 重写 `reduce`，加 `scan` | 否 | prelude + 用 `reduce` 的库与语料（签名变了：参数顺序、`unit`） |
| 15 | 高阶函数的并行来自声明的性质，用户函数声明同样性质也可并行（3.6） | 未实现（随 #1） | 同 #1：无 `pure` 声明，并行是算子本身的属性 | 随 #1 | 否 | 随 #1 |
| 16 | 并行粒度不要细到原子级别（3.6） | 未核 | — | — | 否 | — |
| 17 | 并行 `map` 的故障：已开始的跑完，下标更大的不再开始，报下标最小的故障（3.6） | 已实现（读码） | `prl/taskflow.cpp:3731-3735` | 未运行 | 否 | — |

## 3.7 分支与 `match`

| # | 规定 | 现状 | 证据 | 差距 | 论文 | 规模 |
|---|---|---|---|---|---|---|
| 18 | 没有 `else` 的 `if` 没有值；`let x = if c then 1` 是编译错误（3.7） | 已实现 | `IfWithoutElseAsValue`：`gct/builder_expr.cpp:1645` | — | 否 | — |
| 19 | 一臂 `void`、另一臂 `T` 时分支是 `T?`（3.7） | 未核 | — | — | 否 | — |
| 20 | `match` 必须有 `case _`；`bool` 列全、`enum` 列全、`T?`/`T!` 固定模式除外（3.7） | 已实现 | `MatchWithoutDefault`：`builder_control.cpp:1943-1967`；枚举 `EnumMatchNotExhaustive`（`builder_enum.cpp`） | — | 否 | — |
| 21 | `match` 守卫：假则试下一个、守卫可读绑定名、带守卫不计穷尽、`T?/T!` 两侧各一条无守卫 case（3.7） | 已实现（读码） | `builder_control.cpp:1349-1394`（开口 case）、`1943-1950`（守卫不计穷尽） | `|` 备选只能用公共名未核 | 否 | — |
| 22 | 同侧开口之后的 case 永远走不到，是警告（3.7） | 已实现 | `MatchCaseAfterWildcard`、`MatchWildcardRedundant`：`builder_enum.cpp:503` | — | 否 | — |

## 3.8 可空

| # | 规定 | 现状 | 证据 | 差距 | 论文 | 规模 |
|---|---|---|---|---|---|---|
| 23 | `T?`/`T!` 两个专用内建形式，只能用 `??`、`!!`、`->`、后缀 `!`、`match` 拆开（3.8） | 已实现 | `gct/builder_type.cpp:160-174`；关键字表无通用联合 | — | CC `03-design.tex:23`（T! 部分） | — |
| 24 | `a ?? b` 右边可空，右结合（3.8） | 已实现（读码） | `builder_control.cpp:1118`；解析 `parser_expr.cpp:7-30` 表（`??` 右结合） | — | 否 | — |
| 25 | 值进入 `T?`/`T!` 位置自动装入；装入不是转换，不能靠可能失败的转换对上类型（3.8） | 已实现 | 诊断 `ConversionNeededWhereTheCompilerWouldInsertOne`：`messages/semantic.cpp:2005-2010` | 装入用单独操作未核 | 否 | — |
| 26 | `x == null` 可写；函数值不可比较但可与 `null` 比（3.8） | 未核 | — | — | 否 | — |
| 27 | `if x != null` 非空臂里 `x` 是 `T`（`let`/参数、直接写法、`&&`、仅臂内、`||` 的 else 不收窄）（3.8） | 部分核 | 收窄相关诊断 `KnownNotNull`、`NullTestNeverNull`：`builder_control.cpp:1613-1652`；各条边界（`var` 不收窄、`||`）未核 | 逐条边界未核 | 否 | — |
| 28 | 对已非空的名字写 `??`/`match` 给警告"已确定非空"，判空同样警告（3.8） | 已实现 | `KnownNotNull`、`NullTestNeverNull`（注册表 0x1000xx 警告） | — | 否 | — |

## 3.9 错误与故障

| # | 规定 | 现状 | 证据 | 差距 | 论文 | 规模 |
|---|---|---|---|---|---|---|
| 29 | 错误值是固定内建结构（种类、消息、位置），`error('Kind','msg')` 构造（3.9） | 已实现（签名读到，字段未核） | `prelude.cml:833` `error(kind, message='') => Error` | 字段与位置填充未核 | 否 | — |
| 30 | `T?!` 允许，`T??`、`T!!` 不允许；标记从最内层写起（3.9） | 已实现 | `gct/builder_type.cpp:165-174` | — | 否 | — |
| 31 | 后缀 `x!`：`T!` 的错误原样变故障，`T?` 的 `null` 变 `NullValue`（3.9） | 已实现 | `builder_control.cpp:1188-1230` | — | CC `03-design.tex:23` | — |
| 32 | `->` 自动传递空值与错误，先按包着的值找重载再拆开（3.9） | 部分核 | `builder_control.cpp:1138, 1305, 1449, 1477` 用 `TagNullValue/TagErrorValue`；"先找包着的重载"一条未核 | 细则未核 | CC `03-design.tex:23` | — |
| 33 | 没有 `throw`/`try`/`catch`/`finally`/`raise`，都不是保留字（3.9） | 已实现 | 关键字表 `token_kinds.def` 无这些词；仅 `parser_expr.cpp:9` 注释里残留 "try" 字样 | 注释清理 | 否 | 一行注释 |
| 34 | `fail('Kind', msg)` 产生故障，类型 `never`，消息可省（3.9） | 已实现 | `prelude.cml:1374` `fail(...) => never panic`；`StatementAfterFail`、`NeverArgumentCall` 诊断 | — | 否 | — |
| 35 | 错误与故障是两回事：只有声明可能失败的操作才返回错误值（3.9） | 未核 | — | — | CC `03-design.tex:23` 陈述了"fault is not a value" | — |
| 36 | 故障沿依赖传播，不依赖它的计算（含外部访问）照常执行；报规范顺序里的第一个（3.9） | 未核（运行行为） | `kernel/runtime/effects.cpp` 只读到效应摘要 | — | CC `03-design.tex:23, 41`（陈述） | — |
| 37 | `attempt(f)` 是函数变换，边界必须是函数调用；流逐次隔离；效应不回滚（3.9） | 已实现（签名；流逐次未核） | `prelude.cml:1387` `attempt::<F>(f: F) => F!`；`test/cases/consistency/attempt/` | 流逐次隔离未核 | CC `03-design.tex:23` | — |
| 38 | `panic` 声明原生算子可能故障，写在无函数体的声明上；有函数体的函数写 `panic` 是编译错误；C++ 登记与 Camel 声明必须一致（3.9） | 部分实现 | 解析 `parser.cpp:1018`；`ast/builder.cpp:798`；`prelude.cml` 里 `/` 等 35 处使用；C++ 侧 `kernel/ops/operator_registry.cpp:320`；"有函数体写 panic 报错"无诊断，`clause->panic()` 只在 `gct/builder.cpp:1213` 被读；两边一致性检查未核（`ImplSignatureMismatch` 是否覆盖未核） | 补"体里写 panic"诊断与一致性检查 | 否 | gct 一处、诊断一条 |
| 39 | `panic` 不进函数类型（3.9） | 部分实现（疑） | `parse/src/ast/type.cpp:102,130` 把 `panic` 并入函数类型文本 | 未核是否参与类型同一性 | 否 | — |
| 40 | "会不会故障"从图推出，最小不动点，随编辑失效重算，不存进图或类型（3.9） | 部分实现 | `kernel/runtime/effects.cpp:88-97`：`Loop` 与经函数值的 `Call` 一律 `mayFault=true`；`core_facts.cpp`、`facts.cpp:1339` 有 `mayFault`；最小不动点、失效重算未核 | `Loop` 记 mayFault 与"故障只从故障源产生"不一致 | CC `03-design.tex:41`（提"cannot fault"） | facts 层 |
| 41 | 未处理的错误值到 `main` 出口：打印到标准错误、退出码非零（3.9） | 未核 | — | — | 否 | — |
| 42 | 诊断一律写标准错误，每条只写一次（3.9） | 部分实现 | `camel-cli/main.cpp:225`：`--diag-format json` 走标准输出（`docs/cli.md` 已写为例外） | JSON 例外与设计"一律"冲突，需裁定 | 否 | CLI 一处 |
| 43 | 同步块、无 else 的 `if`、`let r=` 里未使用的 `T!` 是警告，`let _ =` 丢弃（3.9） | 已实现 | `UnusedFallibleValue`（注册表 0x1000C0），`UnusedAssignedValue` | 三处位置各自覆盖未核 | 否 | — |
| 44 | 必然故障的常量表达式：折叠遍不折叠、给带位置警告（3.9） | 未核 | — | — | 否 | — |
| 45 | 越界：编译期能知长度时是编译期错误；运行期 `slice` 越界是故障；`xs[2..1]` 得空（3.9） | 已实现（编译期部分） | `IndexAxisOutOfRange`、`SliceStepZero`、`RangeStepZero`（注册表） | 运行期行为未核 | 否 | — |
| 46 | 递归深度上限可配置，默认各调度器统一 1000，并行同样计数（3.9） | 已实现（默认值） | `kernel/include/camel/execute/limits.h:23,42` | prl 是否同样计数未核 | 否 | — |
| 47 | 超时是调用的配置，返回 `T!` 不是故障（3.9） | 未核 | — | — | 否 | — |

## 3.10 循环

| # | 规定 | 现状 | 证据 | 差距 | 论文 | 规模 |
|---|---|---|---|---|---|---|
| 48 | 引入 `LOOP` 节点，条件与体是同一图的两个控制区域（3.10） | 已实现 | `graph_view.h:229-252`；`loop_frame.h` | — | CC `03-design.tex:19` | — |
| 49 | 循环头 `do` 式，状态可省，多状态逗号分开得元组（3.10） | 已实现（读码） | `parser_expr.cpp:1718` 附近；诊断 `LoopStateWithoutType`、`LoopBodyNeedsNextState`；`test/cases/loops/` | — | 否 | — |
| 50 | 不加 `break`/`continue`（3.10） | 已实现 | 关键字表无这两词（`token_kinds.def`） | — | 否 | — |
| 51 | `for` 遍历数组、字符串、映射、流，命名类型的 `__iter__` 同一条路；标量不可遍历（3.10） | 已实现 | `builder_control.cpp:3630-3730`；`LoopSequenceNotIterable`；`prelude.cml:1188` `__iter__` | — | 否 | — |
| 52 | `LOOP` 可收集每轮的输出；源码中追加到状态数组被认作收集输出（3.10） | 部分实现 | 只在 ONNX 导出器里有 scan 输出：`stdlib/onnx/exporter.cpp:231-236, 400-408`；`kernel` 内无对应概念（grep 未命中）；"追加即收集"的识别未核 | 内核无"收集输出" | 否 | 内核 LOOP、导出器 |

## 4.1 词法与语句

| # | 规定 | 现状 | 证据 | 差距 | 论文 | 规模 |
|---|---|---|---|---|---|---|
| 53 | 尖括号紧贴；`i<n` 是错误并指出原因（4.1） | 已实现 | `ComparisonNeedsSpace`、`AngleCloseAfterSpace`（注册表 0x00000D 等） | — | 否 | — |
| 54 | 换行结束语句；行首 `@`、`+`、`-` 取开始新东西的身份（4.1） | 已实现 | `LineStartsWithOperator`；`parser_expr.cpp:41-49` | — | 否 | — |
| 55 | 紧贴的绑得比留空格的紧；格式化器按此排空格（4.1） | 部分核 | 优先级表 `parser_expr.cpp:7-30`（`->`、`.`、一元负号紧于二元）；格式化器未核 | 格式化器未核 | 否 | — |
| 56 | 手写词法/解析器，不再依赖 ANTLR（4.1） | 已实现（有残留） | `src/parse/src/syntax/`；残留：`CMakeLists.txt:63-67`、`cmake/layout-blocks.cmake:330-376`（7 条排除正则）、`parse/ast/builder.h:11` 等 3 处注释；`grep antlr` 在 src 仅注释 | 清理遗留排除规则与注释 | 否 | 构建脚本 2 文件 |
| 57 | 注释只用 `//` `/* */`，`#` 不是注释，首行 `#!` 被忽略（4.1） | 已实现 | `lexer.cpp:846-855` | — | 否 | — |
| 58 | 文档注释 `///` 是语言约定，悬停只取 `///`（4.1） | 未核 | — | — | 否 | — |

## 4.2 运算符

| # | 规定 | 现状 | 证据 | 差距 | 论文 | 规模 |
|---|---|---|---|---|---|---|
| 59 | `^` 比乘除高一级、右结合（4.2） | 已实现 | `parser_expr.cpp:7-30`（powerExpr 右结合） | — | 否 | — |
| 60 | 字符串未知转义是编译错误；原始字符串 `r#"…"#`（4.2） | 已实现 | `InvalidEscapeSequence`；`lexer.cpp:510-533` | — | 否 | — |
| 61 | 一元负号永远是运算符；`-2 ^ 2` 为 -4，`-x->f` 为 `-(x->f)`（4.2） | 已实现（读码） | `parser_expr.cpp:7-30` 的 negExpr 层与注释示例 | — | 否 | — |
| 62 | `&&`、`||` 不可重载、转译为分支；`&`、`|` 两边都求值、可重载（4.2） | 部分核 | 优先级表有四者；`OperatorNotOverloadable`：`gct/builder.cpp:915`；分支转译未核 | — | 否 | — |
| 63 | `==`/`!=` 对数组、元组、结构体按内容比较，元素需可比较（4.2） | 未核 | — | — | 否 | — |
| 64 | `===`、`!==` 逐元素相等；`==` 即形状相同且 `===` 处处真（4.2） | 部分核 | 记号 `token_kinds.def:88-89`；语义未核 | — | 否 | — |
| 65 | `< > <= >=` 在数字数组上逐元素比较（4.2） | 未核 | — | — | 否 | — |
| 66 | 复合赋值 `a op= b` 就是 `a = a op b`（4.2） | 未核 | — | — | 否 | — |
| 67 | 列表推导含义是 `filter` 加 `map`，元素之间没有顺序约定（4.2） | 有两套（文档内部也矛盾） | 3.6 说推导式降成 `EACH`/`LOOP`；4.2 此条说 `filter`+`map`；实现默认就是后者（见 #7） | 先裁定哪句是现行，再改文档或实现 | 否 | 见 #7 |
| 68 | `f <> g` 取代 `f..g` 与 `?..`；`<>` 与区间同级、比 `->` 松（4.2） | 已实现 | 记号 `LtGt`；`parser_expr.cpp:262`；`f..g`、`?..` 在 `src` 无残留（grep 无命中） | — | 否 | — |
| 69 | 区间 `a..b` 左闭右开；区间只有有终点的形式；带步长写 `range(a,b,s)`；`step==0` 是故障/常量时编译期报错（4.2） | 已实现（读码） | `IntervalHasNoOpenForm`：`syntax/report.cpp:724`；`RangeStepZero`、`SliceStepZero` | — | 否 | — |
| 70 | 区间的值是 `Range`（命名类型），不建数组；`range(a,b,s)` 同为 `Range`（5.4 与 4.2） | 部分实现 | `a..b`、`to_range`、`for` 走 `__iter__` 已有（`prelude.cml:1083-1099, 1188`）；`range(...)` 仍 `=> int[]`（`prelude.cml:1066`）；`Range` 上的 `map/filter/foreach/find/reduce/is_empty` 都先 `to_array`（`prelude.cml:1099-1169`）；库内 `range(` 26 处、`to_array(` 13 处；设计文字已自承此状 | `range` 改返回 `Range`、去掉先建数组 | 否 | prelude 与约 30 处库内调用、98 处用例（设计自述） |

## 4.3 运算符重载

| # | 规定 | 现状 | 证据 | 差距 | 论文 | 规模 |
|---|---|---|---|---|---|---|
| 71 | 用户可 `func operator &(a,b)` 重载；索引 `func operator []`；`&&`、`||`、`??`、`!!`、`->` 不可重载（4.3） | 已实现 | `prelude.cml` 有 109 处 `func operator`；`OperatorNotOverloadable`（`gct/builder.cpp:915`）、`OperatorOverloadInvalid/Conflict` | — | 否 | — |
| 72 | 用户重载比内建更具体时优先；重载 `==` 得 `!=`；命名空间里声明的运算符属于模块（4.3） | 未核 | — | — | 否 | — |

## 4.4 函数与参数

| # | 规定 | 现状 | 证据 | 差距 | 论文 | 规模 |
|---|---|---|---|---|---|---|
| 73 | 两种参数：`with`（配置）与普通（数据）；`with` 不是泛型参数（4.4） | 已实现 | 全库贯穿；`WithArgument*` 诊断组 | — | CC `03-design.tex` 未专述 | — |
| 74 | 形参可有默认值、实参可按名字给；默认值是编译期常量；有默认值之后必须有默认值（4.4） | 已实现 | `ParamDefaultNotConstant`、`ParamAfterDefault`、`ParamArgumentPositionalAfterNamed`、`WithDefaultNotConstant`（注册表） | — | 否 | — |
| 75 | lambda 写 `func (参数) { … }`；参数必须有括号，没有 `x => e`（4.4、5.9） | 已实现 | `LambdaParametersNeedParentheses`：`syntax/report.cpp:490` | — | 否 | — |
| 76 | 返回类型一律 `=> 类型`；`=>` 只有"交出类型"与"对应到值"两种意思（4.4） | 已实现（读码） | `FuncTypeNeedsNames`、`AsRightSideIsType` 诊断；`std.cml`/`prelude.cml` 签名全用 `=>` | — | 否 | — |
| 77 | `f<w>` 是部分应用；`let g = f<w>`（4.4） | 部分实现 | 作值的 `f<w>` 在函数不唯一等情形被拒：`PartialApplicationRefused`，`gir/builder_diagnostics.cpp:2588`；用例 `feat/consistency/partial_application.plan.toml` | 拒绝的写法类：未核其全貌 | 否 | — |
| 78 | `when` 适用条件：不成立则此重载不适用；没有适用时列出每个候选未满足的条件；歧义不按书写顺序取舍（4.4） | 已实现（读码） | `WhenConditionUnmet`、`WhenPredicateAmbiguous`、`WhenDeclarationOverlap`、`WhenAfterBody`（注册表） | — | 否 | — |
| 79 | 重载选择把 `with` 形参个数与名字算进去；`xs->sum` 与 `xs->sum<0>` 并存（4.4） | 未核 | — | — | 否 | — |
| 80 | 泛型函数可出现在任何期望函数的位置（4.4、5.5） | 部分实现 | `GenericFunctionAsValue`（类型变量定不下来时报，设计允许此情形报错）；`GenericFunctionUnsupported`：被装饰器装饰的泛型函数不支持（`messages/semantic.cpp:300,324`） | 装饰器作用于泛型函数被拒 | 否 | — |
| 81 | 管道调用可带额外实参 `x->f(a,b)`（4.4） | 已实现 | 用例 `test/cases/compile/callform/pipeline_arguments.cml` | — | 否 | — |

## 5.1 基本类型与数值类型

| # | 规定 | 现状 | 证据 | 差距 | 论文 | 规模 |
|---|---|---|---|---|---|---|
| 82 | 数值类型之间不做隐式转换，只有字面量按上下文取类型（5.1） | 已实现 | `ArgumentNeedsConversion`、`ReturnNeedsConversion`；`DynamicCastForbidden`（`gct/builder_expr.cpp:1525`） | — | 否 | — |
| 83 | 字面量按上下文取类型，放不进目标类型是 `LiteralNotRepresentable`（5.1） | 已实现 | `LiteralNotRepresentable`：`gct/builder_data.cpp`、`gir/builder_diagnostics.cpp`；用例 `test/plans/feat/compile/literal_context.plan.toml` | — | 否 | — |
| 84 | 整数溢出回绕；转换放不进目标类型是故障；`int('12abc')` 故障，安全解析用 `parse_int`→`int!`（5.1） | 部分核 | `prelude.cml:590`（`InvalidNumberText`、`ConversionOutOfRange`）；`prelude.cml:819` `parse_int`；溢出回绕未核 | 回绕未核 | 否 | — |
| 85 | 复数 `c64`/`c128`，虚数字面量 `4i`（5.1） | 已实现 | `lexer.cpp:604, 697`（`Imaginary`）；`core/type/base.h` 有 `c128` | 紧凑存储未核 | 否 | — |
| 86 | 空数组字面量 `[]` 元素类型只取自位置，无位置是编译错误（5.1、5.4） | 已实现 | `EmptyArrayWithoutType`：`gir/builder_expr.cpp:473` | — | 否 | — |
| 87 | 重载选择先精确、后进入；歧义是错误（5.1） | 部分核 | `AmbiguousCall`（注册表 0x0000F4）；两步选择顺序未核 | — | 否 | — |
| 88 | 类型名作用于数组是逐元素转换，没有 `cast`（5.1） | 未核 | — | — | 否 | — |
| 89 | 期望类型沿类型变量传进调用（5.1） | 未核 | — | — | 否 | — |

## 5.2 命名类型与结构类型

| # | 规定 | 现状 | 证据 | 差距 | 论文 | 规模 |
|---|---|---|---|---|---|---|
| 90 | 命名结构体与 `enum` 是命名类型，别名按结构；两个命名类型间须显式转换；字段顺序规范（5.2） | 部分核 | `gct/builder.cpp:1650-1660`（命名结构体声明）；转换与字段顺序未核 | 未核 | 否 | — |
| 91 | 结构类型有限：直接包含自身是错误，递归只能经 `enum`；允许经数组、映射、集合、`enum` 间接递归（5.2） | 部分实现 | 直接自含：`ModuleTypeCycle`；仅结构体经数组放行；结构体经映射/集合、别名经数组：`TypeAliasRecursionUnrepresented`（`gct/builder.cpp:1670-1700`；用例 `feat/compile/surface.plan.toml:243-262`） | 点名拒绝：映射/集合递归、别名递归 | 否 | gct 类型声明一处 |
| 92 | 函数值没有身份，`println` 函数值打出函数类型（5.2） | 未核 | — | — | 否 | — |
| 93 | 效应限定不参与函数类型同一性，是子类型关系（5.2） | 部分核 | `ResourceInferenceConflict` 诊断文字说"资源是类型的一部分"（`messages/semantic.cpp:1860-1864`），与"子类型关系"表述需核 | 需核类型同一性实现 | 否 | — |

## 5.3 `enum`

| # | 规定 | 现状 | 证据 | 差距 | 论文 | 规模 |
|---|---|---|---|---|---|---|
| 94 | 和类型按 Rust 的 `enum`：变体有名、带元组或结构体、可泛型可递归（5.3） | 已实现 | `declareEnumType`：`gct/builder.cpp:1650`；`EnumVariantFieldCount`、`EnumTypeArgumentNotInferred`；`gir/builder_enum.cpp` | — | 否 | — |
| 95 | `match` enum 列全变体不必写 `case _`（5.3） | 已实现 | `EnumMatchNotExhaustive` | — | 否 | — |

## 5.4 多维数组与维度

| # | 规定 | 现状 | 证据 | 差距 | 论文 | 规模 |
|---|---|---|---|---|---|---|
| 96 | 原生多维数组 `T[维度...]`，`?`、`...s`，值语义（5.4） | 已实现（读码） | `ShapeOf`、`ElementOf` 用 `case E[...Dims]`：`types.cml:70-91`；用例 `test/cases/compile/array_shape/` | — | 否 | — |
| 97 | 维度名在形参类型首次出现时自动绑定；只在返回类型出现是错误；只出现一次给警告（5.4） | 已实现 | `DimensionNameNotBound`、`DimensionNameUsedOnce`：`gct/builder_type.cpp:795` | — | 否 | — |
| 98 | 维度可做线性式与整数表达式/纯函数；折出负数是编译错误；值进类型只经 `constas`（5.4） | 已实现（读码） | `InvalidExtentExpression`、`ExtentNotADimension`、`ConstasValueNotConstant` | — | 否 | — |
| 99 | 形状未知的数组进入声明形状的位置不隐式放行，用 `as` 显式转换（5.4） | 未核 | — | — | 否 | — |
| 100 | 下标与切片：由写入值的类型决定语义；不支持负数下标；`last(t)`；越界是故障（5.4） | 部分核 | `prelude.cml:1258` `last`；`IndexAxisOutOfRange`；按类型分派（`__idx__`）读到注释 `prelude.cml:1188` | 负下标故障未核 | 否 | — |
| 101 | 声明写下的形状就是值的类型；字面量长度不符是 `DimensionMismatch`（5.4） | 已实现 | `DimensionMismatch`：`gir/builder_call.cpp:1224` | — | 否 | — |
| 102 | 数组只有一套语义，紧凑存储是实现（5.4） | 未核 | — | — | 否 | — |
| 103 | 流 `T..` 是值、步进函数加状态，没有新节点种类；`for` 遍历流展开成已有的 `while`（5.4） | 已实现（读码） | `builder_control.cpp:3630-3650`（流就是 `while` 循环）；`stream.cml` | — | 否 | — |
| 104 | 一个流只消费一次，第二次使用是编译错误；循环里消费外部流是错误；`tee<n>`，`n<1` 诊断（5.4） | 已实现 | `StreamConsumedTwice`、`StreamConsumedInLoop`、`TeeHintNotPositive`：`gir/builder_call.cpp:3027`；`stream.cml:199-203` 的 `tee` 签名 `with <n: int = 8>` | — | 否 | — |
| 105 | 流不参与合并也不能被捕获；流不能作数组、映射、集合的元素（5.4） | 已实现 | `StreamCaptured`（`gir/builder_linearity.cpp:634`）、`StreamInContainer` | 不参与 CSE/饱和合并未核 | 否 | — |
| 106 | 生成器：函数体里写 `yield` 产生流，在图上是步进函数，只用 `BRCH`、`LOOP`、结构体（5.4） | 已实现（读码） | `YieldRequiresStreamHead`；`gir/builder_generator.cpp`；`test/cases/compile/stream/generators.cml` | — | 否 | — |
| 107 | 两种调度方式一种语义；会打破确定性的算子在声明里写明（5.4） | 未核 | — | — | 否 | — |
| 108 | 范围是值，不建数组（5.4） | 部分实现 | 见 #70 | 见 #70 | 否 | 见 #70 |
| 109 | 秩 0 就是元素本身；开秩数组上写位置结果仍是开秩（5.4） | 未核 | 用例 `test/cases/compile/array_shape/open_rank_reads_its_elements.cml` 存在 | — | 否 | — |

## 5.5 泛型

| # | 规定 | 现状 | 证据 | 差距 | 论文 | 规模 |
|---|---|---|---|---|---|---|
| 110 | 泛型函数是子图模板，按实参类型实例化；类型参数在函数头 `::<T>` 声明；不用 `typeas` | 已实现 | `GenericArgumentsMismatch`、`GenericInstantiationTooDeep`；`typeas` 在 `src` 无命中；`prelude.cml` 大量 `func f::<T>` | — | 否 | — |
| 111 | 规则 `rule` 与事实 `fact` 同样声明类型参数，规则可有 `with` 参数（5.5、9.11） | 已实现（读码） | `RuleWithParameterUnbound`、`RuleConstParamNotMatched`、`FactJoinRequired`（注册表） | — | 否 | — |
| 112 | 泛型函数可省略返回类型，由实例化后的函数体推出（5.5） | 未核 | — | — | 否 | — |
| 113 | 标准库签名用类型变量，不用 `any`（5.5、5.10） | 已实现 | `TypeCode::Any`、`Type::Any()` 在 `src` 0 处；唯一 `: any` 在 `test/cases/compile/any_typing/written_unknown_name.cml:6`（负例） | — | 否 | — |
| 114 | 按类型展开的操作用泛型写在库里，不做编译器内建（5.5） | 已实现 | `tree_map`、`tree_reduce` 在 `stdlib/tree.cml:48,58` | — | 否 | — |
| 115 | 按结构展开：`match type` 九个形状词、`ElementOf` 等类型函数、`static for … in fields T`、`t.[n]`、可变元数（5.5） | 已实现（读码） | `types.cml:39-151`；`StaticMatchNotExhaustive`、`StaticForNotComposite`、`StaticAccess*`、`Rest*`（注册表）；用例 `test/cases/compile/constas/`、`rest_params/` | 九个形状词逐个未核 | 否 | — |
| 116 | 含 `match type`/`static for` 的实例自动内联；展开失败给实例化链；实例化深度可调（5.5） | 部分核 | `GenericInstantiationTooDeep`、`GenericInstantiationCycle`；自动内联与实例化链未核 | — | 否 | — |

## 5.6 类型函数与原语

| # | 规定 | 现状 | 证据 | 差距 | 论文 | 规模 |
|---|---|---|---|---|---|---|
| 117 | 类型函数用 `type F<…> = …` 写，类型位置上尖括号调用，函数体是类型表达式（5.6） | 已实现 | `types.cml:70-291` 全用 `export type X<T> = …`；`TypeFunctionNotApplicable`、`TypeFunctionArguments` | — | 否 | — |
| 118 | 新原语固定数量：`::<T>`、`constas n`、`typeof x`、`fields T`；`keyof` 等写在库里（5.6） | 已实现 | 关键字表有 `constas`、`typeof`；`KeyOf` 在 `types.cml:45` 为库内类型函数 | `fields` 在关键字表之外（上下文词），未核 | 否 | — |
| 119 | 原生声明可带 `constas`（5.6） | 已实现（读码） | `ConstasTypeRequired`、`ConstasArgumentMissing`（注册表） | — | 否 | — |
| 120 | 类型只出现在类型位置；值位置的 `f<…>` 永远是上下文参数（5.6） | 已实现（读码） | `EnumWrittenWhereATypeIsExpected`（注册表）；解析 `parser_type.cpp` | — | 否 | — |
| 121 | 函数类型能拆能拼：`ParamsOf`、`WithOf`、`ResultOf` 是原语，`(...P) => R` 拼回；`FirstOf`/`RestOf` 在库里用 `match type` 拆（5.6） | 已实现 | `types.cml:113-151`（`ParamsOf/WithOf/ResultOf` 无体、`FirstOf/HeadOf/RestOf` 有 `match type`） | — | 否 | — |
| 122 | 由参数算出的函数类型（`Gradient<F>`、`ValueAndGradient<F>` 等）在标准库里声明，不由 C++ 另算一份（5.6） | **有两套** | 声明：`types.cml:225-262`；C++ 另算：`stdlib/autodiff/operators.cpp:142,147`、`autodiff/pullback.cpp:5321,5689`（`gradientSignature`）；`autodiff/signatures/autodiff.cml:5-20` 头注释自相矛盾 | 删 C++ 一份，签名走库声明 | 否 | autodiff 目录 3 个 C++ 文件；动 `grad`/`with_grad` 求导后端 |
| 123 | `Tangent<T>` 等由数组类型算出的类型写在标准库里（5.6 末两条） | 部分实现 | `types.cml:166` `export type Tangent<T>` 无体（原语）；`ShapeOf/ElementOf` 已用 `match type` | `Tangent` 仍由 C++ 求值（无体声明） | 否 | `kernel/core/type/typecall.cpp` |
| 124 | 参数包在普通参数与 `with` 参数上同一条规则（5.6） | 已实现（读码） | 用例 `test/cases/compile/rest_params/with_pack_lambda_is_a_value.cml`、`lambda_rest_annotated.cml` | 诊断文字仍写旧的 `..xs`（见 #126） | 否 | — |
| 125 | `match type` 的臂可带守卫（5.6） | 已实现 | `ShapeOf` 末臂 `case _ when is_numeric::<T>()`：`types.cml:70-74`；`StaticMatchPatternCannotMatch` 等 | — | 否 | — |
| 126 | `...` 只表示包、`..` 表示接续（5.6） | 部分实现 | 记号 `Ellipsis`：`token_kinds.def:67`；但 `RestParameterNotLast`、`RestParameterTypeNotSupported` 等 9 条诊断仍写 `'..{0}'`（`messages/semantic.cpp:988-997`）；`RestParameterTypeNotSupported` 说"rest 参数不能写类型"，而 5.6 说 `(...xs: T)` 可写类型且用例 `lambda_rest_annotated.cml:18` 写了类型 | 诊断旧写法、消息与设计不一致 | 否 | 诊断文本 9 条 |

## 5.7 泛型中的名字查找；5.8 变型；5.9 显式类型实参

| # | 规定 | 现状 | 证据 | 差距 | 论文 | 规模 |
|---|---|---|---|---|---|---|
| 127 | 名字在定义处按词法查找；命名类型的运算符随类型走，经导出的重载查找（5.7） | 部分核 | `prelude.cml:1188, 1242` 注释提到"命名类型的运算符随类型走"；`OperatorAccessesUndeclared` 等；规则本身未逐项核 | — | 否 | — |
| 128 | 泛型类型一律不变，隐式转换只发生在叶子值上（5.8） | 未核 | — | — | 否 | — |
| 129 | 显式类型实参两层：返回类型推出、`f::<T>(x)`、按名字 `f::<T: int>`；与 `f<w>` 并写 `f::<T><w>(x)`（5.9） | 部分核 | `EnumTypeArgumentNotInferred`、`FunctionTypeArgumentNotInferred`；用例 `test/cases/compile/` 下有 `::<`；`::<T: int>` 具名形式未核 | 具名形式未核 | 否 | — |
| 130 | lambda 参数类型可从上下文推出；推不出要求标注（5.9） | 已实现 | `LambdaParameterWithoutType`；用例目录 `test/cases/compile/lambda_inference/` | — | 否 | — |

## 5.10 没有 `any`；5.11 特化与递归

| # | 规定 | 现状 | 证据 | 差距 | 论文 | 规模 |
|---|---|---|---|---|---|---|
| 131 | 没有 `any` 类型；没有运行时判断类型的能力（5.10） | 已实现 | 见 #113：`src` 内无 `TypeCode::Any`；`std.cml` 无 `any` 类型 | — | 否 | — |
| 132 | 声明里未定的 extent 不参与按类型特化；命名维度不产生新实例（5.11） | 未核 | — | — | 否 | — |
| 133 | 递归的不动点：同键复用环上实例；类型实参结构增长立即报专门诊断，不设按计数截断的上限（5.11） | 已实现（读码） | `GenericTypeArgumentGrows`、`GenericInstantiationCycle`；`GenericInstantiationTooDeep` 仍存在作兜底（设计允许） | — | 否 | — |

---

## 仍未决的规定（设计文字自己标为待定、暂定、尚未落地，或前后矛盾）

1. 4.3：运算符重载"索引写作 `func operator []`……写法暂定"。
2. 3.9：带类型错误 `T ! E` 将来加入，目前不存在（设计已说"之后以 `T ! E` 的形式加入"，不是缺口）。
3. 5.4：`Range` 的现状自述为"部分落地"（`range(a,b,s)` 仍 `int[]`、`Range` 上的 `map/...` 与到 `int[]` 的期望类型转换挡在名字解析上，`D-1123-41`）：属已知排期，不是未发现的差距，已记入 #70。
4. 5.4 与 4.2 互相矛盾：4.2 说"区间只有有终点的形式，不提供 `a..`"，5.4 的 `Range = {start: int?, stop: int?, …}` 又写"缺终点就一直数下去"。需要决定是否保留缺终点的 `for` 遍历。
5. 3.6 与 4.2 互相矛盾：推导式的降级（`EACH`/`LOOP` 对 `filter`+`map`，且 4.2 称"元素之间没有顺序约定"），见 #67。
6. 5.5：参数个数可变、各参数类型不同的 Camel 函数"暂不做"；按类型展开的泛型递归"设计另行讨论"。
7. 5.2/5.4 的 `Tangent` 一类由 C++ 求值的类型函数是否最终也改在库里写，设计 5.6 说"由 Camel 声明"，但当前 `Tangent<T>` 无体，见 #123。
8. 3.9：`--diag-format json` 走标准输出与"诊断一律写标准错误"之间的取舍（`docs/cli.md` 已写例外，设计原则文字未收）。

## 统计（本片 133 行，含少量合并行）

- 已实现（含"读码、未运行"）：约 58 行
- 部分实现：约 22 行（含 #27 #32 #38 #39 #40 #42 #52 #70 #77 #80 #91 #93 #116 #123 #126 等）
- 未实现：3 行（#4 疑、#12、#13）
- 与规定相反：5 行（#1 #9 #10/#11 #14）
- 有两套：3 行（#7、#67、#122）
- 未核：约 40 行

---

# 审计第 3 片：design-principles.cn.md 第 6–9 节（第 525–770 行）

只读审计。代码基线 `audit-tree`。证据都是我读到的 `文件:行` 或 grep 计数；没读到的写"未核"。论文简称：CC = `Camel-Archive/CC2027/paper/sections/`，ECOOP = `ECOOP2027/paper`。（ECOOP 目录里大量 artifacts，我只按 `paper/` 下 tex 做关键词判断，见各行。）

## 本组最要紧的差距（按严重度）

1. **自动微分有两套并存（9.9）**：C++ 引擎 `src/stdlib/autodiff/`（`pullback.cpp` 5791 行，`import ... from autodiff`）与 Camel 库 `src/stdlib/vjp.cml`（`split(jvp(f))` + `transpose`，`grad`/`with_grad`/`has_aux` 同名）同时导出同名函数。测试/示例/展示/基准里 `from autodiff` 475 行、`from vjp` 274 行（`grep -rn "from autodiff" test examples showcase benchmarks`；另有 24+19 处 `grad as engine_grad` 对照用法）；`prelude.cml` 里没有 `grad`，用户必须显式选一套。设计说"`grad`、`with_grad` 写在 `vjp` 上，都在库里"，旧引擎还是多数用法的默认走向。
2. **`reinterp<H>(f)` 没有按规则集工作（9.9，论文陈述了）**：`src/stdlib/transforms.cml:31` 的 `reinterp` 只是一个"打印每个函数原语数的遍"（注释："prints what it built, one line per function"）；`jvp`、`vmap` 各是独立的 C++ 算子（`transforms/jvp.cpp` 5363 行、`vmap.cpp` 854 行，`signatures/transforms.cml:48,116`），不是 `reinterp<jvp 规则集>`、`reinterp<vmap 规则集>`。CC `05-libraries.tex:25-36` 写了 `jvp(f) = reinterp<jvp>(f)`、"Batching is reinterp with batching rules"。
3. **规则的"删除保护开关"还在（9.7，与规定相反）**：设计说"规则没有删除保护的开关"，`src/stdlib/rewrite.cml:112,130,162` 的 `rewrite`/`saturate`/`run` 带 `protect_order`、`protect_faults`、`strict`、`ordered` 参数；全仓 8 个文件 17 处引用。
4. **`std::opt` 没有 `rules: Rule[] = []` 参数（9.3 规则集显式交给遍）**：`std.cml:190-208` 的 `opt` 只有 `safe_fp/growth_budget/constant_budget/check_screens/settle_runs`；设计的 `f->std::opt<rules: [negate]>`、`std::opt rules=[law::negate]` 写不出。
5. **`vmap` 点名拒绝调用/分支/循环（9.9）**：`signatures/transforms.cml:108-110` 注释与 `vmap.cpp:728-732` 对 `Brch` 报 `refusedConstruct = "a branch"`；设计说"调用、分支、循环、效应只在三个算子里各处理一次"，vmap 并没走这条路（只覆盖直线体）。
6. **命名空间块上的标签未实现（6.2）**：解析器 `parser.cpp:381-400` 里 `#` 开头只走 `parseAnnotatedStmt`，`parseNamespaceDecl`（685）不读标签；设计 6.2 与 GPU 计划 G1-1 要求命名空间块标签传播。`Position::Module` 位（`tags.h:76`）仍在，设计要求撤掉模块位置。
7. **函数参数上的标签位置只能写在 `on` 里、写不出来（6.2）**：`TagPosition::Param` 可被 `tag ... on param` 接受，但解析器只在声明/语句/字段前读 `#`（`parser.cpp` 的 `Hash` 分支 311/332/399/476），`tags.h:75` 自注"not written yet"。
8. **各后端没有 `safe_fp` 同名参数（7.4）**：设计说"各后端的同名参数"。`std::fvm/jit/prl/nvm` 的 `with` 列表（`std.cml:186,262,279,335`）无 `safe_fp`；只有 `std::opt`、`std::cxx::algebra`（`algebra.cpp:329`）、`tensor::fuse`（`tensor.cml:424`）有。Tiles 用 `explicitOnly()`（`compiler.cpp:821`）。
9. **"标签没有生效，因为函数已在本遍之前被内联"的警告没有（9.4）**：内联器在区域上记了来源（`draft_inline.cpp:2407-2413`），但全仓找不到该诊断（`registry.tsv` 只有 `TagHasNoReader`）。
10. **`main` 返回值输出仍受"是否声明返回类型"门控（9.8）**：`main.cpp:904-909` 的 `setEntryResultDeclared(entryDeclaresReturnType(...))`；`entry_args.cpp:600-612` 注释：未声明返回类型的 `main` 的值"neither printed nor written"。设计 11-26 的裁定是返回值不论什么类型是同一个意思。
11. **核心算子 URI 不是 `std:op/add`（9.3）**：全仓 37 个文件 643 处字面量是 `":op/..."`（空模块名，如 `forward.cpp:48`、`analysis.cml:83` 的 `':op/lt_l'`），`std:op/` 为 0；"登记时检查冒号前的模块就是正在登记的模块"没找到实现；诊断文案还是 `protocol:path (e.g. std:add)`（`registry.tsv:75`）。
12. **`#shard`、`#kernel` 不是标准标签（6.6，指向第 13 节）**：全仓无 `shard` 声明；`kernel` 只在测试 `test/cases/compile/tags/decl.cml` 里声明；`src/stdlib/prelude.cml` 只有 `jvp/transpose/vjp` 三个 `export tag`。

## 6. 标签与装饰器（design-principles 6.1–6.6）

| 规定 | 现状 | 证据 | 差距 | 论文 | 规模 |
|---|---|---|---|---|---|
| 6.1 `@d<a> func f` 即 `let f = d<a>(f₀)`，类型装饰器大写，可装饰块 | 部分实现 | `parser.cpp:763-770` 读 `@name<args>` 的 `parseFuncAnno`；装饰器语义（函数组合、类型装饰器、装饰块）未逐条读 | 未核装饰块与类型装饰器 | 否（CC 03 未见装饰器） | 未核 |
| 6.2 标签源码里只能在声明处写；编译后遍可读、加、改、删 | 部分实现 | 写入在 `builder_tags.cpp` 解析；"遍可读、加、改、删"的图 API 未核 | 未核遍侧增删接口 | 否 | 未核 |
| 6.2 事实有性质与关系；`#[a, b(v)]`，单个可省括号 | 已实现 | `parser.cpp:911-933` `parseTagUse`（`#name`、`#name(args)`、`#[...]`） | 无 | 否 | 无 |
| 6.2 用 `tag` 声明；`on` 列 `func/type/field/参数/nodes`；贴未列位置是编译错误 | 部分实现 | `parser.cpp:830-860` 解析 `tag ... on ...`；`TagNotAtPosition` 在 `registry.tsv:187`；`Param` 位写不出（`tags.h:75`），见最要紧第 7 条 | 参数位置无法书写 | 否 | 解析器 + 参数节点；不动后端 |
| 6.2 `export tag vjp::<F>(rule: F) on func when is_function::<F>()` 这种带函数形参的标签 | 部分实现 | `prelude.cml:64-75` 三个函数标签已用；`TagFunctionArgumentNotReadable`（`registry.tsv:203`）：`static` 头给不出函数值 | 一种写法点名拒绝（static 头里的函数实参） | 否 | 前端 |
| 6.2 模块不是标签的位置 | 部分实现 | `TagPosition` 无模块位（`stmt.h:23-29`），但内核 `tags.h:76` 仍有 `Module = 1u << 5` 且 `builder_tags.cpp:254` 的 `positionsText` 仍迭代它 | 残留位未删 | 否 | `tags.h`、`builder_tags.cpp` 两处 |
| 6.2 别名组 `tag finite_math = [..]` 展开为各条事实 | 已实现 | `parser.cpp:823-829` 解析 `=` 形式；`tags.cpp:115-122` `finite_math` 展开 | 无 | 否 | 无 |
| 6.2 区域上的事实累积，同名带参数以内层为准 | 已实现 | `tags.h:14-18` 说明 `attr::rules::inner`；用例 `test/cases/compile/tags/placement.cml` | 无 | 否 | 无 |
| 6.2 标签属于声明，不能事后给别处声明补贴 | 已实现 | 标签只在声明前写（解析器无"事后贴"语法）；未见反例 | 无 | 否 | 无 |
| 6.2 命名空间块前的标签作用于块里每个可贴声明、内层胜出、一个可贴声明都没有就在标签处报错 | 未实现 | `parser.cpp:685-720`（`namespaceDecl` 不读 `#`）；`gpu/plan.cn.md` G1-1 仍是待办；`tags.h:76` Module 位仍在 | 整条未做 | 否 | 解析 + AST + GCT + 诊断；Tiles 用例 `gpu_scope_module.cml` |
| 6.3 标签有自己一套名字，与函数/类型/值不共用；名字写在值的位置上是 `TagNameAsValue` | 已实现 | `builder_expr.cpp:1564`；`registry.tsv:189`；用例 `test/cases/compile/tags/err_tag_as_value.cml`、`same_name.cml`、`imported_same_name.cml`。但 `tags.h:7`、`builder.cpp:432` 文件注释仍写"in the same namespace as functions and types"（过时注释） | 注释与行为不一致 | 否 | 仅注释 |
| 6.3 `match type T { case #leaf => … }`、`fields T` 同时给出字段标签 | 未核 | `TagFieldNameAmbiguous`（`registry.tsv:201`）暗示 `fields` 的 `tags` 结构已有；`tags.h:19-24` 注释："reading it from Camel code (`match type`, `fields`) comes with the first stage of generics"（可能过时） | 未核 | 否 | 未核 |
| 6.3 是否满足要求类标签由库的遍检查 | 已实现 | `pass.cpp:2870-2905` 对未读取的标签发 `TagHasNoReader` | 无 | 否 | 无 |
| 6.4 关键字只留给改变语义的修饰；没有 `inner/outer/atomic/shared` | 已实现 | 解析器与 `node_kinds.def` 里无这些关键字（grep 无命中，命中均为变量名） | 无 | 否 | 无 |
| 6.4 `macro` 是标准标签 `#macro`，不用导入 | 已实现 | `tags.cpp:174-178` 声明 `macro`，`on = Func` | 无 | CC `04-implementation.tex:27` | 无 |
| 6.5 `match type`/`static for`/类型函数在实例化时完成；`#macro` 的提前求值是 `std::macro` 阶段 | 已实现 | `std.cml:30` `macro`；`MacroEvaluationFailed`（`registry.tsv:505`）；用例 `test/cases/macro/` | 无 | CC `04-implementation.tex:27` | 无 |
| 6.6 数值许可就是标签（`#[reassociate, contract]`），不另设 `numeric` | 已实现 | `tags.cpp:99-125`；`err_numeric_annotation.cml`、`err_old_annotation.cml` 拒绝旧写法（旧 `@name(args)` 保留解析以便报错） | 无 | 否 | 无 |
| 6.6 算子的事实记在算子记录上；两个入口（Camel 声明、C++ 登记）；Camel 函数由函数体推出 | 部分实现 | 数值/资源记录在 `operator_semantics.h`、`resource_semantics.cpp`；"Camel 函数由函数体自动推出数值与下标"未核 | 未核自动推出 | 否 | 未核 |
| 6.6 切分标签 `#shard`、块内核标签 `#kernel` 见第 13 节 | 未实现 | 全仓无 `shard`；`kernel` 只在 `test/cases/compile/tags/decl.cml`、`parse/constructs/tags.cml` 声明 | 两个标准标签没有 | 否 | 标准标签 + 读它们的遍（Tiles、shard 遍） |

## 7. 数值契约（7.1–7.7）

| 规定 | 现状 | 证据 | 差距 | 论文 | 规模 |
|---|---|---|---|---|---|
| 7.1 规范算法：IEEE 正确舍入、按书写顺序、不收缩为 FMA；规范算法时各后端逐位相同 | 部分实现 | 规范算法记录在 `OperatorSemantics.algorithm`（`operator_semantics.h:177`）；跨后端逐位一致靠测试，我没跑 | 未核逐后端 | 否（`reassociate`/bit 关键词在 CC 与 ECOOP 正文均无命中，ECOOP 仅 1 处 bitwise 提及） | 未核 |
| 7.1 矩阵乘规范算法是 k 递增 FMA 链 | 已实现 | `op-semantics/README.cn.md` 开头实施状态（GEMM 是按 k 递增显式 FMA 链）；`tensor.cml` 注释 `safe_fp` 保持规范算法 | 无（未读 GEMM 内核行） | 否 | 无 |
| 7.1 定义图是规范，融合/手写实现与它一致 | 部分实现 | 定义图的登记与展开按 `op-semantics` 第四阶段已实现；"融合实现与定义图一致"靠哪种检验未核 | 未核 | 否 | 未核 |
| 7.1 超越函数承诺 ulp 上界，`exp/log` ≤ 2 ulp | 部分实现 | `ulpBound` 声明（`operator_semantics.h` `RewriteErrorBound` 注释）；逐函数 ≤2 ulp 未核 | 未核 | 否 | 未核 |
| 7.1 NaN 负载位与信号位不属于值 | 已实现 | `minmax.h:10-20` 所有 max/min/relu 输出规范安静 NaN；`number_text.h:614,664,674` NaN 一律 `nan` | 无 | 否 | 无 |
| 7.2 六项许可名字；各项互不蕴含；模块不能扩大许可 | 已实现 | `tags.cpp:99-111`、`node_attrs.cpp:579-589` | 无 | 否 | 无 |
| 7.2 `reduce` 合并树是语义的一部分，改变它属 `reassociate` | 未核 | 未读 `reduce` 的优化代码 | 未核 | 否 | 未核 |
| 7.2 `refine_accuracy` 许可及其误差界检验 | 已实现 | `tags.cpp:111`；`RewriteErrorBound`（`operator_semantics.h:~240-260`）说明 refine_accuracy 与高精度参考比较 | 无 | 否 | 无 |
| 7.2 检验命题；`nondeterministic` 规则采样与"未检验（原因）"分开写 | 已实现 | `RewriteErrorBound.checkable`（`operator_semantics.h`），`check_text`（`rewrite.cml:199`）输出 sampled/… | 无 | 否 | 无 |
| 7.2 epsilon 一律机器 epsilon（bf16 2^-7 等） | 部分实现 | `operator_semantics.h` 的"element epsilon"注释；具体数值未核 | 未核 | 否 | 未核 |
| 7.3 默认：`reassociate`、`contract` 允许，其余不允许 | 已实现 | `NumericPolicy::relaxed()`（`operator_semantics.h:~203`）默认授予 `kReassociate|kContract` | 无 | 否 | 无 |
| 7.3 许可管编译器做的改变，用户写的类型转换不需要许可；`bf16`/`f16` 与 `f32` 同等 | 已实现 | 类型 `bf16`/`f16`/`f32` 在 `array.cml:172` 的 `match type` 与 `minmax.h` 里都是一等；浮点数组归约在 f64 累加（`array.cml:160-175`） | 无 | 否 | 无 |
| 7.3 浮点的零律要 `finite_math` | 未核 | 未读 `rules.cml` 对应规则的 `#requires` | 未核 | 否 | 未核 |
| 7.3 整体归约与沿轴归约同名，`with <axis, keepdims>` 区分 | 已实现 | `array.cml:169-291`（`sum/mean/min/max/argmax/argmin` 的整体与 `with <axis, keepdims>` 两套） | 无 | 否 | 无 |
| 7.4 `#strict` 按规范算法逐位计算、不使用任何许可 | 已实现 | `tags.cpp:129-131`；`node_attrs.cpp:499`；用例 `strict_algebra.cml`、`strict_doubling.cml` | 无 | 否 | 无 |
| 7.4 `std::opt safe_fp=true` 与各后端的同名参数 | 部分实现 | `std.cml:193`（opt 有）；`fvm/jit/prl/nvm`（186/262/279/335）无；只有 `tensor::fuse`（`tensor.cml:424`）、`std::cxx::algebra` 有 | 后端缺 `safe_fp` | 否 | `std.cml` 4 个遍声明 + 各后端实现 |
| 7.4 `std::cxx::algebra` 独立、`std::opt` 默认集成；`safe_fp` 只限制算式阶段 | 已实现 | `algebra.cpp:295-329`、`opt.cpp:68` | 无 | 否 | 无 |
| 7.5 许可只对写的那段代码生效，被调函数不继承；内联时随节点保留；无模块级默认许可；后端入口不接受许可 | 部分实现 | `compiler.cpp:810-821` 注释"Only this operator's lowering inherits its lexical grant"；`std::fvm/jit/prl` 无许可参数；`tags.h:76` 模块位残留 | 模块位残留；内联随节点保留未核 | 否 | 小 |
| 7.6 同设备同配置两次运行逐位相同；不得用结果随调度变化的做法 | 部分实现 | 靠测试保证；`nondeterministic` 默认不允许（`NumericPolicy`）；GPU/多卡我没核 | 未核 GPU 与多卡 | 否 | 未核 |
| 7.7 `max/min` 采 IEEE `maximum/minimum`，`relu = maximum(x,+0)`；NaN 输出规范安静 NaN | 已实现 | `minmax.h:4-20`（所有张量算子共用）；`array.cml:176-205` 走 `math::min/max` | 无 | 否 | 无 |
| 7.7 `argmax/argmin`：有 NaN 返回第一个 NaN，并列取第一个 | 已实现 | `array.cml:209-232`（`argmin` 先找 NaN；`precedes`） | 无 | 否 | 无 |
| 7.7 空数组 `sum`=0；`mean/min/max/argmax/argmin` 为 `InvalidArgument` 故障 | 已实现 | `array.cml:169-232` 的 `@fails fault InvalidArgument` 注释与 `some_elements` | 无 | 否 | 无 |
| 7.7 整数求和回绕；`sum(bool)` 不合法；`mean` 规范形在 f64 累加一次舍入 | 已实现 | `array.cml:169-189`；`reduction_ops.cpp:59-60` 注释"`is_numeric` 挡住 bool" | 无 | 否 | 无 |
| 7.7 浮点转文字只有一种规则（最短可读回）；NaN 文本不带符号 | 已实现 | `number_text.h:614-674` 的 `"nan"`；`format.h:424` 的 `NAN`/`nan` | 无 | 否 | 无 |

## 8. `macro` 与分阶段

| 规定 | 现状 | 证据 | 差距 | 论文 | 规模 |
|---|---|---|---|---|---|
| `macro` 是标准标签，标记的函数可被 `std::macro` 提前求值 | 已实现 | `tags.cpp:174-178`；`std.cml:30` | 无 | CC `04-implementation.tex:27` | 无 |
| 没有 `std::macro` 遍时 macro 函数只是普通函数；`std::macro` 不是编译期 | 已实现 | `tags.cpp:170-173` 注释；默认流水线只有 `std::run` | 无 | CC `01-introduction.tex:21`、`04-implementation.tex:27` | 无 |
| 值要么是编译期常量，要么是 macro 的返回值，才能被 macro 处理 | 部分实现 | `MacroEvaluationFailed`（`registry.tsv:505`）："Every argument of this macro call is a constant" 的判据；对非常量实参怎么处理未读 | 未核 | 否 | 未核 |
| macro 函数体有效应时与普通函数一样 | 未核 | 未读 `std::macro` 实现 | 未核 | 否 | 未核 |
| macro 求值失败按运行时故障处理 | 已实现 | `MacroEvaluationFailed` 在 runtime 类（`registry.tsv:505`） | 无 | 否 | 无 |
| `std::macro` 中循环至多 100 万轮（可调） | 已实现 | `limits.h:54` `kDefaultMaxMacroRounds = 1'000'000`；`config.cpp:829` `--max-macro-rounds` | 无 | 否 | 无 |

## 9.1–9.2 遍、阶段、显式流水线

| 规定 | 现状 | 证据 | 差距 | 论文 | 规模 |
|---|---|---|---|---|---|
| 遍的输入输出都是图；三类（重写/转译/调度）；转译遍把原图交下去；调度遍返回子图或空图；`std::nop` 返回空图 | 已实现 | AGENTS 与 `std.cml:262-335` 调度遍签名；用例 `camel f.cml std::gir std::nop` 为现行写法；`std::nop` 未读实现 | 未核 nop 实现 | CC `04-implementation.tex:60` | 无 |
| 遍是函数变换 `(f: F) => F!`，无另设"消费遍"、无就地修改 | 已实现 | `std.cml:186,262,279,335` 全是 `(f: F) => F! when is_function::<F>()` | 无 | CC `04-implementation.tex` 同 | 无 |
| 没有函数体的声明是遍还是算子，由算子表回答；判据是是否带 `#op` | 已实现 | `std.cml:361,388` `#op('std:cxx::inline')`；`array.cml:309` `#op('array:dim')`；`tags.cpp:148` 声明 `op` | 无 | 否 | 无 |
| 编译期只有源码到图；类型函数/`when`/静态循环界在参考执行器上按强连通分量求值 | 部分实现 | `std::macro` 不是编译期已落实；SCC 逐个推进未核 | 未核 | CC `01-introduction.tex:21`、`02-background` | 未核 |
| 遍只看图：不读语法树，不调用解析器或编译器 | 部分实现 | `src/stdlib/rewrite/module.cpp:28`、`transforms/jvp.cpp:22`、`transforms/module.cpp:37-38`、`transforms/vmap.cpp:15-16`、`transforms/rule_expand.h:6` 都直接包含 `camel/compile/gir/*.h`（泛型规则模板在匹配处由编译侧实例化，`rule_templates.h:9-12`；`draft_graph_builder.h`、`static_function.h`） | 5 个遍模块依赖编译侧头文件 | 否 | 5 个模块；需把模板实例化接口移到内核/图一侧 |
| 流水线由用户显式组合；模块不能在导入时自动加入遍 | 已实现 | AGENTS 条文；`registerModulePass`（13 个文件）为模块登记 | 无 | CC `04-implementation.tex:68` | 无 |
| 写下的遍跑完图未空则交给 `std::run`，默认指向 `std::fvm`，可在 `.opencmlrc` 改 | 部分实现 | AGENTS 条文与 `std.cml` 无 `run` 的实现行；`.opencmlrc` 的 `passes.run` 读取代码我没读到（grep `passes.run` 的命中看上去不相关） | 未核 `std::run` 的解析路径 | CC `04-implementation.tex:60` | 无 |
| `std::` 前缀只给核心自带的遍；模块遍用模块自己名字 | 已实现 | `std.cml:361` 里 `std::cxx::` 等；`tiles::compile` | 无 | 否 | 无 |
| 命令行上写模块遍时自动加载该模块 | 未核 | 未读 CLI 加载路径 | 未核 | 否 | 未核 |
| 库检查自己的前提：遍不在流水线中时给诊断说明加哪个遍 | 已实现 | `TagHasNoReader`（`registry.tsv:455`，`pass.cpp:2890`） | 无 | 否 | 无 |

## 9.3 遍参数与算子记录

| 规定 | 现状 | 证据 | 差距 | 论文 | 规模 |
|---|---|---|---|---|---|
| 遍的设置就是它的 `with` 参数；C++ 与 Camel 遍同一模型 | 已实现 | `std.cml:190-208` 等；`pass_spec.cpp:197` | 无 | 否 | 无 |
| 命令行 `key=value`，归最近的遍，值按声明类型解析 | 已实现 | `pass_spec.cpp:197`；`params.h:11`；AGENTS 条文 | 无 | 否 | 无 |
| 固定的流水线写成 Camel 函数，不另设流水线配置文件 | 已实现 | `std.cml:12` 说明；无配置文件机制 | 无 | 否 | 无 |
| 只属于一个遍的设置是它的参数；全局选项只留进程级事；设置不放环境变量 | 有两套 | 环境变量读取仍在：`CAMEL_ERROR_FORMAT`（`config.cpp:470`、`standalone/core.h:206`）、`CAMEL_TIME_PHASES`、`CAMEL_STARTUP_PROFILE`、`CAMEL_TIME`、`CAMEL_TILES_NVRTC`、`CAMEL_TILES_TEST_*`、`CAMEL_PYTHON_*`（共约 10 个名字）；`CAMEL_ERROR_FORMAT` 同时有命令行选项 | 约 10 个 `CAMEL_*` 设置性环境变量 | 否 | 约 8 个文件；需逐个判"进程级/测试专用/可迁到参数" |
| 规则集显式交给遍：`std::opt` 的 `rules: Rule[] = []` | 未实现 | `std.cml:190-208` 无 `rules` 参数；只有 `rewrite/saturate/run` 带 `rules`（`rewrite.cml:112,130,162`） | `std::opt<rules: [..]>` 写不出 | 否 | `std.cml` + opt 实现读规则集 |
| 一个算子一条记录，两个平等入口；两边都写了必须一致否则加载报错 | 部分实现 | 记录与两入口在 `operator_record.cpp`；"不一致加载时报错"我只见 `operator_record.cpp:284` 一条 `refuseSecondStatement`，其余未核 | 未核一致性检查覆盖面 | 否 | 未核 |
| URI 一种语法 `模块:路径`；核心内建 `std:op/add`；登记时检查冒号前模块就是正在登记的模块；诊断/打印显示 Camel 名 | 与规定相反（核心部分）/部分实现 | 核心内建用 `":op/..."`（37 文件、643 处，如 `forward.cpp:48`）；`std:op/` 0 处；`InvalidOperatorURI` 文案仍是 `protocol:path`（`registry.tsv:75`）；`#op('std:cxx::inline')`（`std.cml:361`）与 `#op('array:dim')` 走 `模块:路径` | 核心 URI 空模块名；未见模块匹配检查 | 否 | 37 个文件字面量 + 登记检查，波及所有后端按 URI 定位处 |

## 9.4 标签的生命周期

| 规定 | 现状 | 证据 | 差距 | 论文 | 规模 |
|---|---|---|---|---|---|
| 标签由读取它的遍处理，用完可不再存在；影响结果的标准标签（数值许可）留在节点上 | 部分实现 | `node_attrs.cpp:579-589` 许可是节点列；"库标签用完即去"的删除接口未核 | 未核 | 否 | 未核 |
| 标签可声明读取它的遍；流水线没有该遍时警告"标签没有效果" | 已实现 | `tag ... read_by`（`parser.cpp:853`）；`TagHasNoReader`（`registry.tsv:455`） | 无 | 否 | 无 |
| 内联保留来源；读标签的遍发现标签只出现在已被内联节点上时给出警告并说明顺序 | 未实现 | 来源已记（`draft_inline.cpp:2407-2413` 的 inline region）；全仓无"已被内联"警告（grep `already inlined` 无命中，`registry.tsv` 无条目） | 缺警告 | 否 | 1 条诊断 + 读标签的遍内判断 |

## 9.5 源码层规则只约束建图；图接口默认看不见拼写

| 规定 | 现状 | 证据 | 差距 | 论文 | 规模 |
|---|---|---|---|---|---|
| 语言核心不限制遍的顺序；"任意遍序列下行为不变"不是性质 | 已实现 | 无此类检验机制；`std.cml` 无顺序约束 | 无 | 否 | 无 |
| 源码层限制只在源码到图一步生效 | 已实现 | 同上（`var`/`sync` 规则在 GIR builder，遍内无复查） | 无 | CC `01-introduction.tex:21` | 无 |
| 默认查询与拼写无关；规范顺序由结构定出；并列取整体最小编号表 | 已实现 | `canonical.cpp:4-6`（"numbering table is smallest, … taken over the whole program"） | 无 | 否 | 无 |
| 读拼写是对只读资源 `spelling` 的访问，要在类型里声明 | 已实现 | `SpellingNotDeclared`（`registry.tsv:664`）；`type/text.cpp:317`、`parse/ast/type.cpp:83` 有 `spelling` 资源；用例未读 | 无 | CC 提及 spelling（2 个文件） | 无 |
| 标准库优化遍不应把程序改错（测试保证） | 已实现 | `test/plans/feat/opt` 比对（AGENTS 表） | 无 | 否 | 无 |

## 9.6 优化与遍的行为

| 规定 | 现状 | 证据 | 差距 | 论文 | 规模 |
|---|---|---|---|---|---|
| "开不开优化行为一样"不是设计原则；遍自行决定删什么 | 已实现 | `OptimizationStoppedShort` 等只是警告；无一致性强制 | 无 | 否 | 无 |
| 优化不改变图上算子身份；融合/换库实现记在节点属性上 | 部分实现 | `node_attrs.cpp:530-560` `tensor.kernel` 属性（library/canonical）记录选择；"新算子只在有语义声明与定义图时才出现"未核 | 未核 | 否 | 未核 |
| 递归上限数图上真存在的调用；拼写不算结构，只改拼写不删调用的遍不该让上限变 | 部分实现 | `limits.cpp` 与 `limits.h` 计数入口存在；`std::cxx::devirtualize` 是否影响上限未核 | 未核 | 否 | 未核 |

## 9.7 图重写与效应

| 规定 | 现状 | 证据 | 差距 | 论文 | 规模 |
|---|---|---|---|---|---|
| 效应是从图推出的事实，每次提交在碰过的区域里重算并按声明校验 | 已实现 | `resources.h:427-436` `CommitCheck`（Effect、Order、DeclaredSignature、DeclaredEffect）；`draft_session.cpp` | 无 | CC `04-implementation.tex:45` | 无 |
| 外部访问与对句柄的写不被隐式删除；删要点名 `erase`；清理只清无用处节点 | 已实现 | `resources.h` 注释 Tier/Cycle；`rewrite.cml:101-104` 注释"the graph that holds them keeps them (design principles 9.7)" | 无 | CC `04-implementation.tex:45` | 无 |
| 规则没有删除保护的开关 | 与规定相反 | `rewrite.cml:112,130,162` 的 `protect_order`、`protect_faults`（默认 true）；全仓 8 个文件 17 处 | 开关还在 | 否 | `rewrite` 模块、`std.cml`、测试；删参数并改语义 |
| 规则可提到访问但不新造/复制/挪动；左侧匹配连续段；锚点；定义处检查效应包含与锚点顺序 | 未核 | 未读规则编译器的块规则检查 | 未核 | 否 | 未核 |
| 流水线准入与保持性检查分开；`graph::check_pass_boundary` 显式选择 | 已实现 | `graph/module.cpp:108-114`；`pass.cpp:2167` | 无 | 否 | 无 |

## 9.8 入口与导出

| 规定 | 现状 | 证据 | 差距 | 论文 | 规模 |
|---|---|---|---|---|---|
| 所有遍共享 `main` 作为入口；导出用遍组合 | 已实现 | `onnx::export_model` 单参重载走算子表；`entry_args.cpp` | 无 | 否 | 无 |
| `main` 可带参数：导出时是输入、运行时由外部给值、缺少时带位置报错 | 已实现 | `main.cpp:896-900` `bindEntryArgumentSpecs`；`unboundEntryParameters`（`entry_args.h:~150`） | 无 | 否 | 无 |
| `main` 是普通函数，返回值不论类型是同一个意思；输出是驱动在边界上接的效应 | 部分实现 | `main.cpp:904-912`；`entry_args.cpp:600-612`：未声明返回类型的 `main` 的值不打印、不写文件；`parse/entry.cpp:44` `entryDeclaresReturnType` | 输出仍按"是否声明返回类型"门控 | 否 | CLI + 两个后端 `program_emitter.cpp:580`、`cml.cpp:4907` 共 4 处 |
| 退出码只来自 `process::exit(code)`，类型 `never`；错误值与故障非零 | 已实现 | `process.cml:26` `exit(code: int) => never uses var process`；`context.cpp:77-87` `deriveProcessExitCode` 只对未处理错误给 1 | 无 | 否 | 无 |
| 导出遍不做太多检查，能翻译就翻译 | 已实现 | `onnx/exporter.cpp:6269` 等对不能翻译处报错 | 无 | 否 | 无 |

## 9.9 自动微分

| 规定 | 现状 | 证据 | 差距 | 论文 | 规模 |
|---|---|---|---|---|---|
| 自动微分是建立在遍机制之上的库，不是语言核心；处理不了的结构带诊断拒绝 | 有两套 | 库版 `vjp.cml`（`grad`/`with_grad`/`has_aux`，`split(jvp(f))`+`transpose`）与 C++ 引擎 `src/stdlib/autodiff/`（`pullback.cpp` 5791 行，`operators.cpp` 281 行，`autodiff.cml` 61 行）同名并存；用户用 `from autodiff` 475 行、`from vjp` 274 行（test/examples/showcase/benchmarks）；`autodiff.cml:46-48` 自述"this module's four transforms are C++" | 默认走旧引擎的是多数 | CC `05-libraries.tex:29-30` 写的是新路 | 约 2 个目录 + 约 750 处引用；不动冻结块 |
| `reinterp<H>(f)` 按数据流方向把每个原语换成规则集 `H` 的含义；`jvp = reinterp<jvp 规则集>`，`vmap = reinterp<vmap 规则集>` | 未实现（名义存在） | `transforms.cml:31` 的 `reinterp` 是"打印原语数"的遍；`jvp`、`vmap` 为独立算子（`signatures/transforms.cml:48,116`，`jvp.cpp` 5363 行、`vmap.cpp` 854 行）；用例 `test/cases/transforms/` 无 `reinterp` 子目录 | 缺通用 `reinterp<H>`；jvp/vmap 不经它 | CC `05-libraries.tex:25-36` 陈述（`jvp(f)=reinterp<jvp>(f)`、Batching is reinterp）；ECOOP 10 个 tex 提及 reinterp | `transforms/` 约 20 个 C++ 文件 + ruleset 模块 |
| `split(f)` 把函数拆成"现在能算的"与"读残差的"两段 | 已实现 | `split.cpp` 3946 行、`split_loop_cut.cpp` 2048 行；用例 `test/cases/transforms/split/` 21 个 | `signatures/transforms.cml:50` 注释仍写 "Implemented for the straight-line tier"（过时） | CC `05-libraries.tex:26` | 仅注释 |
| `transpose(f)` 转置线性函数；转置要读的值有端口 | 已实现 | `transpose_operator.cpp` 714 行；`signatures/transforms.cml:84-98` 描述值端口 | 无 | CC `05-libraries.tex:27` | 无 |
| `vjp = split(reinterp<jvp>(f))` 再转置；`grad`/`with_grad` 写在它上面；输出图里没有回传闭包 | 部分实现 | `vjp.cml:130-135` 是 `split(jvp(f))` 再 `transpose(lin)`（不经 `reinterp`）；闭包形态：`vjp.cml` 注释"the residuals the linear half reads still travel in `lin`'s closure"（`vjp.cml:~118`）——残差仍在闭包里，不是显式值参数 | 回传仍带闭包；不经 `reinterp` | CC `05-libraries.tex:30-34`：残差是值，"Effects remain in the forward half" | `split`/`transpose` 的残差表示；需改签名与调用点 |
| 线性与提升不进类型系统；无 `#linear` 标签 | 已实现 | `prelude.cml:64-75` 只有 jvp/transpose/vjp 三个标签；全仓无 `#linear` 声明（`tags.cpp` 的 `names` 里未见） | 无 | 否 | 无 |
| 带效应的函数照常求导：只改写纯计算部分，骨架原样；原函数效应只执行一次 | 部分实现 | 用例 `split_print.cml` 存在；"嵌套一次执行"、"读外部资源导数为零"未逐条核 | 未核 | CC `05-libraries.tex:34` | 未核 |
| 穿过循环：残差按轮收集为数组，反向倒序循环；总计 O(n) | 已实现 | 用例 `split_loop_taped_rounds.cml`、`split_loop_cut.cpp` | 无 | CC `05-libraries.tex:32` | 无 |
| 穿过分支：残差是和类型，每臂一个变体，反向 `match` 它 | 已实现 | 用例 `split_branch_arms.cml`、`split_branch_author.cml`、`split_branch_author_vjp.cml`；读 `split.cpp:35-88` 的臂与 Brch 处理，和类型细节未逐行核 | 未核和类型形态 | CC `05-libraries.tex:34` | 无 |
| 树形递归不求导，按名拒绝；`reduce`/`scan` 带自己的规则；尾递归先提升成循环 | 已实现（拒绝部分）/部分实现 | `jvp.cpp:950-1003` `refusedConstruct = "a tree recursion"`；`tail_loop.cpp`；`reduce_loop.cpp`；库归约规则覆盖面未核 | 未核 `reduce`/`scan` 规则 | CC `05-libraries.tex:34`："tree recursion is reported as unsupported" | 无 |
| 残差不设上限；`split` 默认全存，重算只经显式的重算标签或普通 `remat` 遍 | 部分实现 | `remat` 是函数变换（`signatures/transforms.cml:133`、`remat_operator.cpp`），不是标签也不是遍；没有"重算标签" | 只有 `remat` 一种写法，设计写"标签或遍" | 否 | 小（定写法后） |
| 数组的切向量是元素切向量的数组；没有切向量的被捕获数组拒绝 | 已实现 | `autodiff.cml:~28-35` 描述；`split_capture_of_a_tensor.cml`、`split_struct_*` 用例 | 无（未逐行核拒绝诊断） | 否 | 无 |
| 切空间按类型逐个定；给用户的梯度与参数同型 | 已实现 | `types.cml` 的 `Tangent<T>`、`Gradient<F>`；`vjp.cml:198-205` | 无 | 否 | 无 |
| 缺规则必须拒绝，不许给错值；每个不能求导的调用各报一条诊断 | 部分实现 | `jvp.cpp:1000` 一类 `refusedConstruct`；`vmap` 同样点名拒绝；"收集全部拒绝/运行期第一处停"未核 | 未核 | CC `05-libraries.tex:34`："reports an error at that operator" | 未核 |
| 循环体/条件里有效应沿用现有规则；对 `with` 参数求导；`grad`/`with_grad` 只对第一个 `with` 求导 | 已实现 | `vjp.cml:198-228` `first_with_as_param`；`autodiff.cml:9-16` | 无 | CC `05-libraries.tex:45` | 无 |
| 带循环梯度的 ONNX 导出另作一项 | 未核 | `onnx/exporter.cpp:6269` 对树形递归拒绝；循环梯度导出是否实现未核 | 未核 | 否 | 未核 |

## 9.10 调度器、后端与发布

| 规定 | 现状 | 证据 | 差距 | 论文 | 规模 |
|---|---|---|---|---|---|
| 并行调度器把无可并行之处的子图交给字节码解释器，按同一规则计数递归上限 | 部分实现 | `std.cml:301-335` `prl` 参数含 `linear`、"bytecode" 相关；AGENTS 提到 `std::prl bytecode=false`；递归上限的一致性未核 | 未核 | 否 | 未核 |
| 后端与导出器按算子编号登记实现；遇到没登记的算子报错拒绝，不静默跳过 | 部分实现 | `NativeDeclarationNotLoaded`（`registry.tsv:345`）；`UnknownOperator` 一类在各后端的覆盖未逐个核 | 未核各后端 | 否 | 各后端 |
| 发布包指令集基线 `x86-64-v3` | 部分实现 | `cmake/Options.cmake:122-140` 默认 `native`；`.github/workflows/build-pypi.yml:125-128,298` 仅 PyPI wheel 固定 `x86-64-v3`；`scripts/collect-out.js` 无 | 其他发布路径默认 `native` | 否 | `Options.cmake` 默认值/发布脚本 |

## 9.11 规则与事实

| 规定 | 现状 | 证据 | 差距 | 论文 | 规模 |
|---|---|---|---|---|---|
| `rule` 声明类型为 `Rule` 的值；规则集是 `Rule[]`；调度是普通函数 | 已实现 | `rewrite.cml:112-163` `rewrite/saturate/run` 带 `rules: Rule[]` | 无 | CC `05-libraries.tex:36` | 无 |
| 规则值只编一次；`rewrite`/`run`、`saturate`/`extract` 与 C++ 遍共用一个重写核心 | 部分实现 | 规则编好的对象与 `rule_templates.h:9-12`（泛型规则按类型元组缓存）；"共用一个核心"我没逐一验证 | 未核共用 | 否 | 未核 |
| 规则/事实形参类型是 `Node<T>`；不带实参的 `Node` 值类型未知 | 已实现 | `graph.cml:51` `export type Node<T>`；`rewrite.cml:145` 的 `Node` | 无 | 否 | 无 |
| 事实的查询实参是节点；普通函数体里传值报说出这条规则的诊断 | 未核 | 未读 | 未核 | 否 | 未核 |
| 规则 `when` 条件不能有效应，定义处检查 | 未核 | 未读 `rules` 编译处 | 未核 | 否 | 未核 |
| 泛型规则在匹配处实例化，以类型元组为键缓存，安静失败 `why_not` 报告 | 已实现 | `rule_templates.h:9-12,115-155`；`rewrite.cml:260` `why_not` | 无 | 否 | 无 |
| 检验：判决只有 `proved/refuted/sampled`；种子由规则身份派生；`refuted` 不得留在库里 | 已实现 | `rewrite.cml:70`（Refuted 左侧）、`175-199` `check`；"`refuted` 不得留库"的强制机制未核 | 未核强制 | 否 | 无 |
| 饱和：预算只计轮数与节点数，不计时间；用完交回已达状态；提取为每个值挑一种写法 | 已实现 | `rewrite.cml:129-131` 参数 `rounds`；`std.cml:407-416` 饱和遍；`extract` 必须带 `cost` | 无 | CC 4 个文件提及 saturation | 无 |
| 提取的代价是显式函数值，由目标库提供；内核不内置按名字的代价模型 | 已实现 | `rewrite.cml:144-146` `extract with <cost: (n: Node, inputs: float[]) => float>`；无按名字模型（未逐个核各库的默认代价） | 无 | 否 | 无 |
| 引擎统一承担的检查（替换出口节点时移交锚点等） | 未核 | 未读 | 未核 | 否 | 未核 |

## 9.12 图操作的三种写法

| 规定 | 现状 | 证据 | 差距 | 论文 | 规模 |
|---|---|---|---|---|---|
| 图操作只写在规则、`view`、`edit` 三处；块头与 `loop` 同形 | 已实现 | `parser_expr.cpp:89-92` 识别 `edit d = f {`、`view d = f {`；用例 `test/cases/probe/editview/*`、`modules/graph_pass/read_edit_read.cml` | 无 | CC `04-implementation.tex:33` | 无 |
| 句柄出不了块（每块一个不可命名的作用域标签） | 已实现 | `test/cases/probe/blockscope/`；`probe/editview/block_bound_only.cml` | 无（未逐例核负例） | ECOOP view/edit 约 30 个 tex 提及 | 无 |
| `edit` 交出新函数，原函数不变；任何一步失败整份放弃；块头可写 `=> 类型` | 已实现 | 同上用例；`DeclaredSignature`/`DeclaredEffect`（`resources.h:~433`） | 无 | CC `04-implementation.tex:33` | 无 |
| 提交六项检查按编辑种类分档、只在碰过的区域及祖先；不设跳过检查的模式 | 部分实现 | `resources.h:407-426` Tier 说明；`context.h:115,352` `commitChecksAll`（命令行 `Run::commitCheck == "all"`，`main.cpp:358`）；"不设跳过模式"：发行构建按已证定理省检查（设计允许），但存在"all"开关；六项里 Cycle/Effect/Order/Declared×2 的枚举是 4 项 + Cycle，**作用域、端口类型、出口在顶层三项我没找到对应的 `CommitCheck` 枚举值** | 未核其余三项在哪 | CC `04-implementation.tex:45` | 未核 |
| 规则的右侧可以是 `edit { … }`（动作规则）；饱和中动作规则在等价写法上的破坏性操作失败并提示先 `extract` | 未核 | 未读 | 未核 | 否 | 未核 |
| 底层原语层自己记下每次编辑种类与碰过区域并通知监听者 | 已实现 | `draft_session.cpp`；`EditNote`（`resources.h:~450`） | 无 | CC `04-implementation.tex:43-45` | 无 |
| 读图是对只读资源 `graph` 的一次访问；`view`/`edit` 带它 | 部分实现 | `GraphDiag`/资源 `graph`：`graph.cml` 存在；类型里带 `graph` 资源的逐条核对未做 | 未核 | 否 | 未核 |

## 仍未决的规定（设计文本自己标为未定或需另行讨论）

- 6.2 调度（把标签事后贴给别处声明）是否例外：另行讨论，见第 15 节。
- 9.2 流水线是否可以写在源码里：尚未决定，见第 15 节。
- GPU 计划问题页第 8 条：命名空间块标签用现成的 `Nodes` 位，还是新增 `Namespace` 位（`docs/design/gpu/plan.cn.md` G1-1「未决点」）。影响本片"命名空间块上的标签"一行的施工方式。

## 附：只读检查的口径

- 没跑构建、没运行 `camel`。凡写"已实现"的，依据是我读到的声明/注释/用例文件名，没有一条是跑出来的；"未核"的行没有读到相关代码。
- 数过的计数：`from autodiff` 475（`grep -rn "from autodiff" test examples showcase benchmarks`）、`from vjp` 274；`":op/"` 在 `src` 下 37 个文件 643 处；`protect_faults|protect_order` 8 个文件 17 处。

---

# 审计 part-4：design-principles.cn.md 第 10–15 节

范围：第 771–968 行（10 模块与库、11 标准库约定、12 工具、13 AI 技术栈、14 容易出现的误读、15 尚未决定）。代码固定在 audit-tree。证据均为 Grep/Read 亲眼所见；没读到的写"未核"。路径均相对 audit-tree。论文列：CC 指 Camel-Archive/CC2027/paper/sections，ECOOP 指 ECOOP2027/paper（grep 过，未发现相关陈述）。

## 本组最要紧的差距

与规定相反：

1. **11.2 Json 访问器的错误层次与规定相反。** 规定 `decode(text)->get<'a'>` 是 `Json?!`（错误在最外层，先 `!!` 再 `??`）；实现 `get(j: Json!) => Json!?`（`src/stdlib/json.cml:76-78,90-92`），按 14 节第 11 条 `T!?` 是 nullable(fallible)，错误在内层。文件内示例 `(…->as_int ?? 0) !! -1` 也是先 `??` 后 `!!`，与 11.2 的说明相反。
2. **10.5 算子契约（7）"算子表加载完成后固定，注册接口此后拒绝"：没有。** 算子表是全局单例 `OperatorTable::instance()`（`src/kernel/include/camel/core/operator_table.h:401`），写入靠读写锁（同文件 46-51 行），没找到"加载完成后拒绝注册"的任何实现；契约（3）"内核接口不提供全局注册表"也与这个单例相反。

未实现且论文相关或影响面大：

3. **10.5 "内核是唯一公开的 C++ 接口、层次单向由构建强制"：未实现。** 没有 `include/camel/kernel/` 目录（`ls src/kernel/include/camel` 只有 common core execute init.h profile runtime utils）；`node scripts/check-layer-includes.mjs` 实测 64 处向上引用、41 个文件（core→kernel 32、stdlib→tools 9、compile→stdlib 5 等），脚本只报告、不进编译（`scripts/guards.mjs:46` 只比对基线）。architecture 稿 3 节同一缺口，范围相同。
4. **10.5 `camel check-module`（契约的测试期检查）：未实现。** 全仓库只有 docs 提到（`grep -rln "check-module" src scripts test docs` 只命中两份设计原则）。第三方算子的契约没有任何机器检查。
5. **13.6 表格 `Frame<行类型>` / `schema_of` / `camel schema` / Arrow 兼容：未实现。** `grep` 在 src 下找不到 `schema_of`、`Frame<`、`"schema"`（CLI）、Arrow 接口。
6. **13.6 `net`、`http` 模块：未实现。** `ls src/stdlib` 没有这两个目录。流类型 `T..` 已有（`src/stdlib/stream.cml`、`src/kernel/core/type/composite/stream.cpp`）。
7. **13.4 分布式 `#shard` 标签与 `shard` 遍：未实现。** `src` 下无 `#shard`、`"shard"`，tags.cpp 没有声明。（Tiles 路线的 `Tile<T,[形状]>` 与 `#kernel` 也没有：`grep "Tile<"` 无结果，tags.cpp 只有 `impl` 的 `kernel` 参数。）
8. **10.7 Python 宿主边界：泛型 `export func` 按实参实例化未实现；执行 Camel 期间释放 GIL 未实现。** 绑定自己写明"只有非泛型导出函数可调用（`libraryFunction` 拒绝泛型）"（`src/bindings/python/module.cpp:41-44`）；该文件无 `PyEval_SaveThread`/`Py_BEGIN_ALLOW_THREADS`（grep 无结果）。
9. **10.3 `.cmc` 模块缓存：未实现（规定本身标注"采用暂缓"）。** `src` 下无 `__cmc__`、`.cmc`。属已知缓办，不算缺陷，但"库的编译只付一次"（10.4）因此只靠特化缓存，缓存失效条件没有对应实现。
10. **12.2 语言服务器悬停显示"推出的资源（3.3）"：未实现。** `src/compile/semantic/*.cpp`、`src/tools/lang-server/*.cpp` 中没有 resource 相关代码；泛型实例类型已有（`src/compile/semantic/queries.cpp:691` 起"Instances"）。

有两套：

11. **10.2 名字优先级"只有一条规则"：值与类型两条链。** 值的名字走 `name_layers.h` + `names.cpp`；类型的名字仍走自己的一份 `lookupType`（`src/compile/src/gct/builder_type.cpp:1598` 起，按"Layer 3/4/5"自带层次），`names.cpp` 头注释自己写"joined to this table in the step after this one"。
12. **10.1 `var` 的降级：`LoweringMode::Legacy`（图里建 cell）仍是默认，SSA 为选项**（`src/compile/src/gir/lowering_mode.h`，`--lowering ssa|legacy`）。顶层 `var` 已被拒绝（`TopLevelVarMutable`，`src/compile/src/gct/builder.cpp:247-253`），但函数内降级的两套并存；此项由决策者核心组审，列此备查。

## 现状条数（第 10–14 节共 77 行；第 15 节不计入）

已实现 36（含"已实现（部分未核）"）；部分实现 20；未实现 9；与规定相反 2（Json 访问器类型层次、算子表全局单例）；有两套 1（名字优先级的值/类型两条链；`var` 的 Legacy/SSA 两套降级记在要紧差距 12，核心组审，不单列行）；未核 9。

## 10 模块与库

### 10.1 模块与图

| 规定 | 现状 | 证据 | 差距 | 论文 | 规模 |
|---|---|---|---|---|---|
| 模块顶层代码不会默认执行，只有声明，顶层不能有外部写、没有可用的 `var`（10.1） | 已实现 | `src/compile/src/gct/builder.cpp:247-253` 顶层 `var` 报 `TopLevelVarMutable` 并给 `let` 修复；`registry.tsv:714` | 无（"顶层不能有外部写"未单独核） | 否 | — |
| 模块是 `__root__` 图，全程序一张，捕获端口按"模块+名字"绑定（10.1） | 已实现 | `src/compile/src/gir/builder.h:19-27`；`builder.cpp:55`；`program.cpp:3-24` | 无 | 否 | — |
| 顶层值在 `main` 前求值，依据沿调用链静态可达的依赖（10.1） | 已实现 | `src/compile/src/gir/reachable.cpp`、`program.cpp:11-18`；测试 `test/plans/feat/compile/module_root.plan.toml`（root.values 等） | 未核"运行时不走的臂不影响"的细节 | 否 | — |
| 顶层 `let` 与书写顺序无关，顶层值成环为编译期错误；局部 `let` 先声明后用（10.1） | 已实现 | `program.cpp:11-18`（按需构建）；`ModuleValueCycle` `registry.tsv:129`、`program.cpp:416` | 无 | 否 | — |
| 模块可互相导入，两阶段加载；导入自己允许无效果；类型跨模块成环报环并列出（10.1） | 已实现 | `program.cpp:5-18`；`context.cpp:1096-1104`（自导入返回 mainModule_）；`ModuleTypeCycle` `gct/builder.cpp:1667,1700`；测试 `module_imports.plan.toml` d3_mutual/d3_ring | 无 | 否 | — |
| 不能导出 `var`，导出读写它的函数；被导入模块里的 `main` 是普通函数（10.1） | 部分实现 | 顶层 `var` 一律被拒（含导出）：`gct/builder.cpp:247`；导入模块 `main` 为普通函数：未核 | "`main` 普通函数"未核 | 否 | 小 |

### 10.2 命名空间与名字

| 规定 | 现状 | 证据 | 差距 | 论文 | 规模 |
|---|---|---|---|---|---|
| 命名空间块里不带前缀用同块与外层名；块里可有值 `Config::limit`；重开同块，前一块的 `using` 不带到后一块（10.2） | 已实现 | 测试 `namespace_rules.plan.toml`：ns.p04/p08/p28/p07/p33（p33 期望 `UnresolvedReference`） | 无 | 否 | — |
| `using namespace` 只在所在块生效；两条带来同名同签名的在使用处报错（10.2） | 已实现 | ns.p24/p29/p13/p14（`AmbiguousName`，`registry.tsv:131`；`names.cpp:202,282`） | 无 | 否 | — |
| 名字优先级只有一条规则：局部>本模块>按名导入>using>内建；同层重载合并，签名相同为错；跨层不合并，运算符各层合并（10.2） | 有两套 | 值：`src/compile/src/name_layers.h`、`gir/names.cpp:1-22`；类型：`gct/builder_type.cpp:1598`（`lookupType` 自带 Layer 3/4/5 一份） | 类型名链还没并入统一表（`names.cpp:12-14` 自述"下一步"） | 否 | 中（`gct/builder_type.cpp` 一处，不动后端） |
| `import a from m` 等价 `import { a } from m`；别名 `import m as x`；可改名 `import { find as str_find } from str`；同名冲突编译期错误；允许 `import {…} from m::N`；不实现 `use` 并退保留字（10.2） | 已实现 | 文法 `parser_rule.cpp:273`（`importDecl : IMPORT (moduleName (AS identDef)? | (importItem|bracedImports) FROM moduleName)`）；`ImportNameConflict` `registry.tsv:89`；token 表无 `use`（`token_kinds.def`）；测试 ns.p09–p12、p27、p31，imports.d5_conflict | 无 | 否 | — |
| `import` 先在自己目录找，再按 `-I` 顺序、标准库；入口与库同一条规则（10.2） | 已实现 | `context.cpp:135-158`（importerDir 在前，再 moduleRoots）；`install_layout.h:250-283`（-I → CAMEL_PACKAGES → stdlib） | 无 | 否 | — |
| 一个文件一个模块，名字即文件名，入口也一样，与路径写法无关；可用自己的名字限定自己；模块在但无此遍报"模块没有提供这个遍"（10.2） | 已实现 | `camel-cli/main.cpp:216`（`moduleNameOfFile`）；ns.p18_self_module；`PassNotProvidedByModule` `registry.tsv:538` | 未核"`./counts.cml` 与 `counts.cml` 遍名前缀相同"的专门测试 | 否 | — |
| 诊断、调试器、语言服务器与图名显示完整名字 `模块::路径::名字`，有歧义时列出限定候选（10.2） | 部分实现 | 图名：ns.p01_graph_names（`lib::Tools::inc`）；歧义候选：`gct/builder_type.cpp:1700,1741`；调试器、语言服务器的完整名字未核 | 调试器与语言服务器未核 | 否 | 小 |

### 10.3 模块缓存

| 规定 | 现状 | 证据 | 差距 | 论文 | 规模 |
|---|---|---|---|---|---|
| 编译好的模块可缓存（`.cmc`），放 `__cmc__/`，默认关闭，失效条件四项；是否采用暂缓（负责人 11-18）（10.3） | 未实现 | `grep -rIl "__cmc__\|\.cmc"` 在 src、scripts 无命中，只有 docs、CHANGELOG 与 internal 提到 | 规定自己写"暂缓"，实现与之一致；只记录，不算缺陷 | 否 | 大（编译器、模块加载、缓存失效，不动后端） |

### 10.4 C++ 原生模块的位置

| 规定 | 现状 | 证据 | 差距 | 论文 | 规模 |
|---|---|---|---|---|---|
| 语义只有两种来源（原子算子或 Camel 定义），执行可有原生内核（10.4） | 已实现 | `#impl` 在 `src/kernel/core/tags.cpp:154-167`；`builder_tags.cpp:900-935`；stdlib 共 46 处 `#impl` | 无 | 否 | — |
| 原子算子只三种情形，原子集合最小且正交，每个原子声明语义事实（10.4） | 未核 | 未逐个核算子表；`operator_table.h` 有语义记录，但"最小且正交"无机检 | 无机检，无法证明最小 | 否 | — |
| 其余一切用 Camel 定义（softmax、规范化、损失、优化器、`tree_*` 等），编译器看得穿（10.4） | 部分实现 | `src/stdlib/tree.cml` 为纯 Camel；`nn.cml`、`optim.cml` 存在；是否仍有 C++ 算子顶着未逐项核 | 未逐项核 | 否 | — |
| `#impl(f)` 默认不展开，按需遍展开；差分测试保证两者一致；`sort(concat(xs, ys))` 一类写法（10.4） | 已实现 | 测试 `test/plans/feat/compile/impl.plan.toml`、`test/cases/compile/native/impl_agreement.cml`；`array.cml:352-365` | 无 | 否 | — |
| 常用数值操作（`sum`、`min`、`max`、`all`、数值数组上的 `map`/`reduce`）一开始就配内核（10.4） | 部分实现 | 有 `#impl`：`array.cml` 的 `sum`/`min`/`max`/`sort`/`merge_sorted`，`math.cml` 全套；没有：`all`、`any`（`array.cml:125,132`）、`prelude.cml:1337-1349` 的 `map`/`reduce` | `all`、`any`、`map`、`reduce` 未配内核 | 否 | 小到中（stdlib + 各一个 C++ 内核） |
| 一个模块 = `.cml` + `.cmo`；`#impl` 可标泛型函数，每元素类型一条内核各带 `when`，臂重叠为错；无执行器则执行函数体；内核不属于别的模块（10.4） | 已实现 | `context.cpp:1056-1090`（`.cml` 与 `.cmo` 合成一个模块）；测试 `array_sum_kernel_overlap.cml`、`array_sort_kernel_overlap.cml`、`impl_cross_module.cml` | 无 | 否 | — |
| `is_plain` 是 `types` 里用 Camel 写的谓词，`to_bytes`、`from_bytes`、DLPack、数据块分配共用它（10.4） | 部分实现 | 谓词存在：`src/stdlib/types.cml:461-472`；`to_bytes` 等在 `array.cml:315` 处理；DLPack/数据块分配是否共用该谓词：未核（`kernel/core/array/dlpack.cpp` 另有自己的类型判断，未逐行核） | 共用关系未核 | 否 | 小 |
| 库的编译只付一次，结果进模块缓存与特化缓存（10.4） | 部分实现 | 特化缓存存在；模块缓存未实现（见 10.3） | 缺模块缓存一半 | 否 | 同 10.3 |
| 实现中暴露的表达问题逐一讨论，公共需求吸纳进语言核心（10.4） | 未核 | 过程性规定，无代码可核 | — | 否 | — |

### 10.5 库边界

| 规定 | 现状 | 证据 | 差距 | 论文 | 规模 |
|---|---|---|---|---|---|
| 标准库边界：必须接触系统/性能敏感的用 C++ 算子，组合逻辑用 Camel 写（10.5） | 部分实现 | 同 10.4"其余一切用 Camel 定义"：未逐项核 | 同上 | 否 | — |
| 内核是唯一公开的 C++ 接口；C++ 写的遍、后端、导出器是某模块里的 Camel 函数；内核接口按版本承诺；层次单向，由构建强制，越层编译不过（10.5） | 未实现 | 无 `include/camel/kernel/`（`ls src/kernel/include/camel`）；`node scripts/check-layer-includes.mjs` 输出 `64 upward include(s), in 41 file(s)`；脚本只报告，`scripts/guards.mjs:46` 只比对基线 | 无内核接口目录；层次由脚本而非构建强制；64 处向上引用 | CC 的"内核"陈述：否 | 大（architecture 路线 4，全 `src` 与 `include/camel`） |
| 算子契约（3）接口上没有口子：内核接口不提供全局注册表，算子只碰得到传入的句柄与值（10.5） | 与规定相反 | `OperatorTable::instance()` 全局单例（`operator_table.h:401`）；`OperatorGroup::publishResolvers` 直接写它（`operator_table.cpp:31-47`） | 现有注册走全局表 | 否 | 大（并入"内核接口"一项） |
| 契约（4）函数值只能经内核接口构造，不夹带 `Ref`（10.5） | 未核 | 未找到专门的构造接口与反例测试 | 未核 | 否（ECOOP 审稿反例未在稿中引用） | — |
| 契约（7）算子表加载完成后固定，注册此后拒绝（10.5） | 未实现 | 在 `operator_table.h/.cpp`、`context.cpp` 中 grep `frozen/seal/after load` 均无命中 | 无"加载后拒绝"机制 | 否 | 小到中 |
| 契约（2）只返回声明类型的值：返回时比类型标识（第三方常开、仓库内调试构建开）（10.5） | 未核 | 未找到返回类型检查点 | 未核 | 否 | — |
| 契约（5）故障表、（1）访问声明完整（调试构建记录算子触碰了什么） （10.5） | 未核 | 同上；故障表 `registry.tsv` 在，访问记录未找到 | 未核 | 否 | — |
| 测试期检查合成 `camel check-module`，仓库内每次合并都跑，第三方发布前自跑（10.5） | 未实现 | `grep -rln "check-module" src scripts test docs` 只命中 `docs/design-principles.cn.md`、`.en.md` | 工具不存在 | 否 | 中（新 CLI 子命令 + 各后端一致性用例） |
| 结果确定（6）：更快的不确定实现声明 `nondeterministic`，只在被授予许可的函数里用；没授予选确定性实现，没有则报错（10.5） | 部分实现 | `nondeterministic` 是标签/许可：`tags.cpp:107`、`operator_semantics.cpp:35`、`registry.tsv:196`；"选确定性实现，没有则报错"的选择逻辑未核 | 选择与报错未核 | 否 | — |
| 内存管理方式不进语义；回收时机不可观察；后端可少回收甚至不回收（10.5） | 已实现 | 值无身份、回收由后端自选：`kernel/core/mm`；未见语言层可观察接口 | 无 | 否 | — |
| 垃圾回收：Camel 原生小对象走分代（可移动），外部指针用 Camel 原生对象管理，模块不得跨调用存裸指针；分代可用后默认开启（10.5） | 已实现 | 默认分代：`src/kernel/core/mm/mm.cpp:199`（"Generational is the default"）；`gen.cpp` 分代实现；外部句柄 `mm/foreign_handle.cpp` | 无（"模块不得存裸指针"无机检） | 否 | — |
| 有身份的东西要列明：`Ref` 盒子、外部库包装对象；对象头不加类型字（10.5） | 未核 | 未核对象头布局 | 未核 | 否 | — |
| 内存三层：编译期规划、数据块（计数、固定地址、不含引用、"不含引用"由类型系统保证）、分代 GC；图空间不移动，标记清除不压缩；数据块 256 字节以下内联；计数 1 时原地是有保证的行为；Perceus 式加一减一；DLPack 兼容（10.5） | 部分实现 | 数据块：`src/kernel/include/camel/core/mm/block.h:44`（`kInlineBlockBytes = 256`）；DLPack：`kernel/core/array/dlpack.cpp`；执行计划里 `Retain`/`GiveBack`、`StorageReuse::Input/ByArrayCount`：`kernel/include/camel/runtime/exec_plan.h:178-190,457-460`；图空间：`graphSpace()`（`gen.cpp:49`）。数据块靠分代堆 owner 的终结器释放（`block.h:23-26`），不是"计数归零立即释放" | 未核"纯数据由类型系统保证"全路径；块是终结器释放而非立即释放；计数 1 原地只在数组层 | 否 | 大（arrays-memory 本组之外，此处列要点） |
| 各后端只守两条：值无可观察身份；旧值最后一次使用处"返回新值"一定原地；虚拟机后端不可变值靠计数回收，计数归零立即释放；`std::cpp` 先静态规划（10.5） | 部分实现 | 原地：`exec_plan.h:178` 起；`camel inspect --copies` 在 `src/kernel/runtime/storage_reuse.cpp`、测试 `inspect_copies.plan.toml`；"不可变值（数组、结构体、闭包、`Ref`）靠计数立即释放"：值仍在分代堆上（条文自己写"核实之前仍留在分代堆"）；`std::cpp` 的静态规划：`std/cpp` 中未逐行核 | 值层面的计数回收未做（条文已承认） | 否 | 大 |

### 10.6 `std::cpp`

| 规定 | 现状 | 证据 | 差距 | 论文 | 规模 |
|---|---|---|---|---|---|
| 生成可脱离运行时独立部署的程序；带源码位置的故障、遵守递归上限、尾调用不使栈增长；故障报告与解释器逐字相同；递归计数精确（10.6） | 部分实现 | `src/stdlib/std/cpp/fault_sites.cpp`、`standalone_bridge.cpp`、`function_emitter.cpp:371-374`（自尾调用写成循环）；`test/tools/cppexec/expect.txt` 共 393 行，每条要求与 `std::fvm` 一致；`bridged.txt` 12 行仍经运行时桥。cpp-standalone 稿 2 节自述 776 个到达转译器的程序中仅 129 个输出一致（该数字取自稿内，未复跑） | 覆盖面不全；互递归尾调用成组循环未核 | CC：`04-implementation.tex:66`、`05-evaluation.tex:29` 陈述 std::cpp 是翻译遍并比较（含 `\mock{?}` 占位） | 大（std::cpp 一目录，不动其他后端） |
| 生成的模块接口用标准 C++ 类型，不暴露运行时内部类型（10.6） | 未核 | `std/cpp/include/camel/standalone/` 有 bridge.h/foreign.h；未核对外接口 | 未核 | 否 | — |
| `println<fmt>`/`print<fmt>` 多出换行是解释器缺陷，修解释器；去掉 `std::cpp::bench`；生成程序里 `map`/`filter` 先串行；`main` 参数 `--arg name=value`（10.6） | 已实现（部分未核） | `std::cpp::bench`：`grep` src、docs/cli.md、scripts、test/plans 无命中（已删）；`--arg`：`camel-cli/config.cpp:889`、测试 `entry_args.plan.toml`；多出换行与 `map` 串行未核 | 后两项未核 | 否 | — |

### 10.7 Python 宿主边界

| 规定 | 现状 | 证据 | 差距 | 论文 | 规模 |
|---|---|---|---|---|---|
| 宿主调用泛型 `export func` 时按实参类型实例化并缓存，只出现在返回类型的类型变量需显式给出（10.7） | 未实现 | `src/bindings/python/module.cpp:41-44`："Only a non-generic exported function is callable (`libraryFunction` refuses a generic one)" | 泛型导出函数完全不可调用 | CC `01-introduction.tex`、`02-background.tex`、`05-evaluation.tex`、`06-related.tex` 提到 Python，但未陈述此条 | 中（bindings + 实例化入口） |
| 数组按元素类型传入不转换（零拷贝）；宿主标量按字面量处理；错误统一成 `FaultError` 加种类名（10.7） | 已实现 | DLPack 导入导出：`module.cpp:20-23,41`；`FaultErrorType`：`module.cpp:27,99,163`；标量字面量处理未核 | 标量按字面量处理未核；只支持数值元素、主机内存、连续一道（`module.cpp:45-47`） | 否 | — |
| 执行 Camel 期间释放 GIL，Camel 回调 Python 时再取得（10.7） | 未实现 | `src/bindings/python/module.cpp` 内 grep `SaveThread/ALLOW_THREADS/gil` 无命中；`src/stdlib/python/embed.h:46-47,376-378` 是嵌入侧（Camel 调 Python）的 GIL 处理，不是宿主侧 | 宿主调用期间持有 GIL | 否 | 小到中 |

## 11 标准库约定

| 规定 | 现状 | 证据 | 差距 | 论文 | 规模 |
|---|---|---|---|---|---|
| `string` 保证合法 UTF-8，下标与长度按码点；字节序列用 `Bytes`；`string` 只表示文本；文件接口分文本与二进制两套；另有按码点读写算子（11.1） | 部分实现 | `Bytes`：`src/stdlib/bytes.cml`；`src/stdlib/str/case.cpp` 用 `camel::utf8`；文件二进制接口 `fs/binary.cpp`；码点下标与"合法 UTF-8 保证"的专门检查未核 | 码点下标、合法性保证未核 | 否 | — |
| 字符串也有 `contains`，写法与数组一致（11.1） | 已实现 | `src/stdlib/prelude.cml:1304` | 无 | 否 | — |
| `json.decode` 返回 `Json`，并提供 `decode_as::<T>`；坏文本返回 `Json!` 错误值不是故障；`get<下标>` 越界给 `null`；`as_float` 接受整数（11.2） | 已实现 | `json.cml:52`（`decode(text) => Json!`）、`json.cml:162-163`（`decode_as::<T>`）、`json.cml:112`（`as_float` 示例 `2 → 2.0`） | 无 | 否 | — |
| `Json` 访问器接受 `Json?` 与 `Json!`，错误原样传下去；`decode(text)->get<'a'>` 的类型是 `Json?!`（错误在最外层），先 `!!` 再 `??`（11.2） | 与规定相反 | `json.cml:76-78,90-92`：`get(j: Json!) => Json!?`；14 节第 11 条定义 `T!?` 为 nullable(fallible)；`json.cml:68` 的示例也是先 `??` 后 `!!` | 返回类型的两层标记顺序与规定反；`as_bool` 等同（`json.cml:100-116`） | 否 | 小（`json.cml` 全部访问器签名 + 示例 + 测试金标） |
| 太深的文档报 `JsonTooDeep`（与"文本不合法"区分），默认深度上限 10000（11.2） | 已实现 | `src/stdlib/json/operators.cpp:47,450-458` | 上限数值未核 | 否 | — |
| 映射与集合是内建类型；不新增字面量，用数组字面量加 `as` 转换；操作返回新值，查找不到为空（11.3） | 已实现 | 测试 `test/plans/feat/compile/collections.plan.toml`；`CollectionKeyNotAllowed`、`DuplicateCollectionKey` `registry.tsv:117-118` | 无 | 否 | — |
| 映射的遍历与打印按键排序；键类型是整数、布尔、字符串及其元组（11.3） | 部分实现 | 键类型限制：`registry.tsv:117`；遍历与打印按键排序未核 | 排序未核 | 否 | — |
| `append` 返回新数组，不改原数组；就地只是实现优化，不设显式就地算子；纯运算结果未使用是编译期错误，提示改写为重新绑定；只有 `sort`（11.3） | 已实现 | `UnusedPureResult` `registry.tsv:138`；`array.cml:352` 只有 `sort`；`exec_plan.h:178-190` 原地为计划决定 | 无 | 否 | — |
| `enum` 可作映射键与集合元素，当所有字段可作键；顺序先变体后逐字段（11.3） | 已实现 | `registry.tsv:117` 条文含 enum；`gct/builder_type.cpp:1234` | 顺序规则未核 | 否 | — |
| 被处理的值是普通参数，其余是 `with` 参数；映射与集合的操作只保留一种写法（11.4） | 部分实现 | `json.cml` 的 `with <key: …>`；`prelude.cml` 集合 `contains` 等；"只保留一种写法"未全核 | 未全核 | 否 | — |
| 程序输出与 `fs` 写出的文本各平台相同字节，Windows 不写 `\r\n`（11.5） | 已实现 | `src/kernel/include/camel/init.h:40-41`（`_setmode(_O_BINARY)` stdout/stderr）；`fs/operators.cpp:242,264` 用 `ios::binary` | 无 | 否 | — |
| 字符串插值用反引号，`${表达式}` 与 `:格式`，格式说明与类型不符编译期报错；`format` 只在格式串是运行时值时用（11.5） | 已实现 | 词法 `lexer.cpp:59`（`` ` `` 为引号）；`EmptyInterpolation` `registry.tsv:22`；编译期规格检查 `gir/builder_call.cpp:2626-2631`、`gct/builder_data.cpp:221` | "`format` 只在运行时值时用"无机检 | 否 | — |
| 数组只有一种打印形式（嵌套方括号），格式说明符逐元素生效；合成来源写 `<pipeline>`（11.5） | 部分实现 | `<pipeline>`：`kernel/execute/pass.cpp:854`；数组打印形式与逐元素格式未核 | 未核 | 否 | — |

## 12 工具

| 规定 | 现状 | 证据 | 差距 | 论文 | 规模 |
|---|---|---|---|---|---|
| 调试器提供源码行与图节点两种视图，单步按行与按节点两种（12.1） | 已实现 | `src/tools/debugger/src/dap/adapter.cpp:793-800`（`granularity: instruction` 或 `stepBy: node` 为节点步） | 无 | 否 | — |
| 分支的臂默认并入所在函数的帧，可切换为显示真实子图；内联进来的代码显示在调用者帧里并标注来自哪个函数、哪次调用（12.1） | 部分实现 | 臂并帧、`subgraphs` 切换：`debugger/src/core/frames.cpp:10-23`；内联标注：`frames.cpp:192-193`（只标"来自哪个函数"，未见"哪次调用"） | "哪次调用"未见 | 否 | 小 |
| 行步进按执行顺序；因无人用其结果而未执行的行给出说明；从分支的臂回汇合处不再停第二次，断点只第一次命中（12.1） | 部分实现 | 未执行说明：`debug_core.cpp:65,70,317,770`（`skipped`）；"不停第二次"未核 | 汇合处不停第二次未核 | 否 | — |
| 语言服务器悬停与文档只取 `///` 注释；悬停显示推出的资源与泛型函数每个调用处推出的类型；命名空间成员按完整名字展示（12.2） | 部分实现 | 泛型实例类型：`src/compile/semantic/queries.cpp:691` 起（"Instances"）；资源：`src/compile/semantic/*.cpp`、`lang-server/*.cpp` 无 resource 相关代码；`///` 仅取文档：`queries.cpp` 的 `decl->doc` | 悬停不显示推出的资源 | 否 | 小到中（语义模型 + 悬停） |

## 13 AI 技术栈

| 规定 | 现状 | 证据 | 差距 | 论文 | 规模 |
|---|---|---|---|---|---|
| 放置写在源码里：`#gpu` 标在函数/块/命名空间块上，由 `tiles::compile` 读取；`#gpu` 范围内设备不支持的算子是编译期错误，不静默退回；没有读取该标签的遍时给警告；设备由 `--devices` 选择（13.1） | 已实现 | `tags.cpp:249` 起（`gpu`/`cpu`）；`src/stdlib/tiles.cml:59`（`GpuScopeUnsupported`）；`TagHasNoReader` `registry.tsv:455`；`camel-cli/config.cpp:866,1525` | "编译期"为遍内报错而非语法期，未核 | CC `04-implementation.tex:68`（`tiles::compile`）、`05-evaluation.tex` | — |
| 允许在源码直接写调度；块级内核 `Tile<T,[形状]>` 与 `#kernel` 把块形状写在源码里（13.1） | 未实现 | `grep "Tile<"` 于 src 的 `.cml`/`.cpp` 无命中；`tags.cpp` 无 `kernel` 标签（`kernel` 仅是 `impl` 的参数名） | 块级内核写法不存在（Tiles 路线第 6 节） | 否 | 大（tiles 目录） |
| 调度粒度到函数为止；自动调优按结构身份记录；语言不提供给某一步起名字的机制；调度也可用 Camel 写（变换函数/装饰器）（13.1） | 部分实现 | `tiles.cml:67`（`compile::<F>(f: F) => F!` 作为值上的变换）；自动调优按结构身份记录未核 | 自动调优未核 | CC `04-implementation.tex:64` 陈述遍替换函数或区域 | — |
| 低层计算也用 Camel 图表达，物理操作是后端库登记的算子，逐级降低是图到图改写，每级可在 CPU 上运行（13.2） | 未核 | `src/stdlib/tiles/` 有 `signatures`、`src`；未逐级核 | 未核 | 否 | — |
| `Device<T>` 对结构体与元组按字段分配，`Device<{a: A}>` 同 `{a: Device<A>}`；搬运是普通有效应操作；异步不进语义（13.3） | 已实现 | `src/kernel/include/camel/core/type/other.h:94`；测试 `test/cases/modules/tiles/device_tree_invalid.cml`、`test/cases/modules/tree_training.cml` | 无 | 否 | — |
| `#gpu` 作用域里的主机效应照常执行，`--devices cpu` 同一支持面由主机执行，`tiles::compile` 不碰没有 `#gpu` 作用域的程序，缺前置遍时点名 `std::macro`（13.3） | 已实现 | `GpuScopeMacroNotExpanded` `registry.tsv:574`；`tiles.cml:67` | 主机效应与 `--devices cpu` 的细节未核 | 否 | — |
| 切分写成标签 `#shard([轴名,…])`；标准库 `shard` 遍推导切分、插入通信，推不下去退为先收集再计算（13.4） | 未实现 | `src` 下无 `#shard`、`"shard"`；`src/stdlib/*.cml` 无 `shard` | 整块不存在 | 否 | 大（新遍与标签） |
| 放置：用户主动声明，不默认上 GPU；不写 `--devices` 首选 0 号卡，没有卡则主机跑并在第一次落到主机时报一条警告；写了 `--devices` 缺了是错误（13.4） | 已实现 | 警告：`src/stdlib/tiles/src/module.cpp:108,594`（`warnHostFallback`）；`DeviceUnavailable` `registry.tsv:543`（"Without --devices a missing device is not an error: the program runs on the host"） | 无 | 否 | — |
| 参数树：`tree_map`/`tree_unzip`/`tree_reduce` 等，叶子深度优先按声明顺序，叶子边界由树实参类型定，编译期展开为逐叶节点；路径 `blocks.0.w`；`save_tree`/`load_tree` 属 `ckpt`，`tree_paths` 属 `tree`（13.5） | 已实现 | `src/stdlib/tree.cml:28,48,58,68`；`ckpt.cml:10-11,47`；检查点名字与 `tree_paths` 逐字一致未核 | 逐字一致未核 | 否 | — |
| 无状态随机数 `key/fold/split/normal/uniform/randint`，纯函数，Philox4x32-10，整数与均匀分布跨设备逐位相同（13.5） | 已实现 | `src/stdlib/random.cml:11,40,52,60,66,91,120,155` | 跨设备逐位相同未核（无 GPU 实现） | 否 | — |
| 部署不另设格式，冻结后程序可导出为 `.cml`；数据管线不需语言新东西（13.6） | 已实现 | `std::cml` 遍：`registry.tsv:295`（`CmlBigConstant`）；`onnx` 导出 | 无 | CC `05-libraries.tex:63` 陈述导出 ONNX | — |
| 网络与流：`net`、`http` 模块；流 `T..` 是核心类型，惰性、背压；窗口、聚合、合并、分批由库提供（13.6） | 部分实现 | 流类型与 `map`/`filter`：`stream.cml:83,103`、`kernel/core/type/composite/stream.cpp`；`net`、`http`：`ls src/stdlib` 无；窗口、聚合等未找到 | `net`、`http`、窗口、聚合、合并、分批 | 否 | 大（新模块） |
| 表格 `Frame<行类型>`：按列存储、兼容 Arrow、`schema_of<'文件'>`、`camel schema`、`Table` 的 `as` 转换、行类型由类型函数推出（13.6） | 未实现 | `grep` src 下 `schema_of`、`Frame<`、CLI `"schema"` 均无命中 | 整块不存在 | 否 | 大（stdlib/README 5.1） |

## 14 容易出现的误读

（均为对照提醒，不是新规定；只核其中"某机制已退役/已删除"与"诊断存在"各条。）

| 规定 | 现状 | 证据 | 差距 | 论文 | 规模 |
|---|---|---|---|---|---|
| 第 2 条：`wait` 与前缀 `sync func` 已被"同一资源自动有序"与推出的 `uses` 取代；函数体后缀 `sync` 保留（14） | 已实现 | token 表无 `wait`（`token_kinds.def`）；`sync` 仍是关键字（保留后缀用法）；`stdlib` 中 `wait` 仅出现在注释与 `process.cml` 的计时文字里 | 前缀 `sync func` 是否已拒绝，未核 | 否 | — |
| 第 4 条：`let` 的不可变是编译期校验，不是运行期保护（14） | 已实现 | 顶层 `var` 拒绝与 `UnusedAssignedValue` 等均为编译期诊断（`registry.tsv:482,714`）；未见运行期内存保护 | 无 | 否 | — |
| 第 6 条：没有 `std::macro` 时 macro 函数是普通函数；第 5 条 macro 函数体里的效应与普通函数一样（14） | 未核 | `GpuScopeMacroNotExpanded` 反映有宏算子；未核两条的行为测试 | 未核 | 否 | — |
| 第 11 条：`T?!` 是 fallible(nullable(T))，`T!?` 是 nullable(fallible(T))，解析器与打印器一致（14） | 已实现（Json 例外见 11.2） | 本条本身只由 11.2 一处用到，该处与之矛盾 | 见 11.2 | 否 | — |

## 15 尚未决定（仍未决的规定，只摘录，不核）

下列问题在文档中被标为未决，不进上面的表：

1. 类型表达式要不要有类型运算（交、差、并）。文法现无类型运算（`grep` `parser_type.cpp`：无交并差）。
2. `typeof` 作用于常量值的含义，及其在泛型里的用法。
3. 类型函数求值失败或不终止时的处理（现有 `TypeFunctionNotApplicable` `registry.tsv:688`，不终止的处理未核）。
4. 能否在声明之外给别处的声明补贴标签（调度是否例外）。
5. 内建算子的实参是否自动装入（`entering-operator-args`）：现状不装入，要写 `5 as int?`；候选是让类型规则能报出"我接受的类型"。
6. 在源码中声明流水线（如 `pipeline std::macro, tiles::compile, std::nvm`）：词法表中无 `pipeline`，未实现，因为未决。

第 15 节里下面两项文本上已标"已裁"，但仍列在"尚未决定"下，属文档整理缺口：

- 同一可变对象在同步块之外被多处通过引用写入时的行为：已裁（22:50），指向 `reviews/questions-2026-10-31-two-references-write-one-object-outside-a-sync-block.md`。
- 并行 `map` 出故障后，下标更小、还没开始的元素是否仍然执行（`parallel-fault-lower-elements`）：已裁（22:50），指向 `reviews/questions-2026-10-31-parallel-map-fault-what-runs-after.md`。**这一条在文件里连续出现了两次**（第 958–960 行与第 961–964 行，后一份带"已裁"句），前一份是重复的未更新副本，应删。

## 其他观察

- 10.4 "原子算子集合最小且正交、每个原子声明语义事实"与 10.5 契约（2）（4）（5）（1）等没有可 grep 的机检落点，都记"未核"，建议在做 `check-module` 时一并落成检查。
- 10.2 名字规则的两条链（值与类型）与 10.1 `var` 的两套降级，是本组里仅有的"有两套"。
- 论文没有陈述本组里的模块、缓存、契约、Python 边界、`Frame`/`net`/`shard`；只在 CC 里陈述了 `std::cpp` 作为翻译遍、`tiles::compile` 与 ONNX 导出（上表已引位置）。因此本组没有"论文陈述了、实现不符"的条目，其中最接近的是 `std::cpp` 覆盖面（`05-evaluation.tex:29` 自己写 `\mock{?}`）。

---

# 审计第 5 片：docs/design/architecture/（6 份文档）

代码根：`audit-tree`（下文路径均相对它）。只读：Grep/Read/ls/wc 与四条已有的守护脚本（`scripts/check-*.mjs`，只读扫描）、`scripts/code-size.mjs`。没有构建、没有跑 camel。

状态词：已实现 / 部分实现 / 未实现 / 与规定相反 / 有两套 / 未核（没读到代码，不猜）。

先说一件影响全片读法的事：**设计文档里的路径与现实目录对不上**。`layout-map`、`layout-ownership`、`refactor-plan` 写的是顶层 `kernel/ parse/ compile/ lib/<模块>/ tools/`，现实是全部在 `src/` 下（`src/kernel`、`src/parse`、`src/compile`、`src/stdlib/<模块>`、`src/tools`、`src/bindings`），与 `abstractions` 第 9 节"同日补：以下各块都放在 `src/` 下"一致。所以下文凡用"文档写的 `lib/<模块>`"，现实读作 `src/stdlib/<模块>`。

---

## 本组最要紧的差距（按严重度）

1. **`reinterp` 骨架没有，论文却写了它是 `jvp`/`vmap` 的底座**（未实现 + 论文陈述）。CC 稿 `sections/05-libraries.tex:25-36` 写 `jvp(f) = reinterp<jvp>(f)`、"Batching is `reinterp` with batching rules"，`figures/fig-arch.tex:54`、`fig-vjp.tex:73` 画了它。代码里 `jvp` 是自己的走图（`src/stdlib/transforms/jvp.cpp` 5363 行，`buildJvpGraph`），`vmap` 又一套（`vmap.cpp` 854 行）；`transforms::reinterp` 只是个演示遍，数一数原语、造个 `__reinterp` 图（`transforms/module.cpp:235`，`transforms.cml:5-15`）。`jvp.h:5` 的注释把 `reinterp<jvp>` 当名字用，实际没有共用骨架。抽象第 6 节原话"今天 `reinterp` 只是占位……这是要纠正的"至今未纠正。
2. **层次不由构建强制，守护只报告，数字还在涨**（与规定相反）。`README` 开头"内核边界由构建强制"是负责人 11-13 审定的四条原则之一；现实 `cmake/layout-blocks.cmake:22` 的 `CAMEL_LAYOUT_TRANSITIONAL` 默认 `ON`，每块拿到全部包含根，越层引用编译得过；`scripts/gates.mjs:136` 把四条守护标为 `(report-only)`；基线 `scripts/guards-baseline.json` 记 67/431，实测 72/440（`check-edge-kind-layer`、`check-operator-uri-literals`），另 `check-layer-includes` 64 条向上引用。
3. **`Program` 与 `GraphId` 仍是核心概念，环境表与"按名字/按值两种引用"没做**（与规定相反）。`README` 2.1/第 1 节明说"`Program` 与 `GraphId` 不保留"；`src/kernel/include/camel/runtime/program.h:39` 的 `class Program` 以 `byId_` 为图表，`graph_id.h:21` 的 `GraphId` 计数分配，全仓 102 个文件 675 处在用。CC 图注（`figures/fig-source-graphs.tex:4`）写"FUNC 经环境表按名字调用"，实现里环境表只在 `graph_view.h:67/288` 的注释和 `facts.h:132` 一句话里出现。
4. **节点仍是 14 种，不是九种；`JOIN`/`FILL`/`ACCS` 都在**（未实现）。`node_kind.h` 的 `GCNodeKind`：Data Port Fill Accs Brch Join Call Bind Func Oper Gate Dref Loop Each。`GCNodeKind::Join` 144 处、`Fill` 61 处、`Accs` 42 处引用。设计 10-24 已定"没有施工"。按节点种类 `switch` 的文件 50 个。
5. **草稿不是"基版本 + 覆盖层"**（未实现）。`GraphDraft::decode`（`runtime/draft.h:452`）整张解码，仓库里"overlay"零处。抽象第 2 节整段落在这上面（增量读草稿、只重编码改过的块）。
6. **"只有语义层列举边种类"与"算子 URI 字面量只在定义处"两条都是反的**（与规定相反）。`orderPredsOf`/`syncPredsOf` 在语义层外 72 处，分布在 `kernel/execute/pass.cpp:1315`、`kernel/runtime/canonical.cpp`、`draft.cpp`、`graph_edges.cpp`、`resources.cpp`、`stdlib/std/cml/cml.cpp`、`stdlib/transforms/jvp.cpp`、`onnx/exporter.cpp` 等；URI 字面量 440 处/51 文件（`std/cpp/operator_rules.cpp` 128、`std/fvm/compile.cpp` 39、`onnx/lowering.cpp` 28、`math/module.cpp` 22 …）。
7. **内核接口目录 `camel/kernel/` 不存在，模块直接引内核内部**（未实现）。`find src -type d -name kernel` 只有 `src/kernel`；`src/stdlib` 里 68 个非 `std` 文件包 `camel/runtime/…`，64 个包 `camel/execute/executor.h`，13 个包 `camel/compile/…`（`rewrite/module.cpp`、`transforms/jvp.cpp`、`vmap.cpp` 在"遍运行时"调编译层的 `rule_templates.h`、`draft_graph_builder.h`，与"遍只能看图"相反）。`module.h:19`、`dynamic.h:8` 仍整页包 `context.h`。
8. **有两套：规则集按名字查族，而不是显式交给变换**（抽象第 6 节"规则集显式交给变换"）。`jvp`/`vmap` 经 `src/kernel/include/camel/core/forward.h:136` 的 `vmapRuleOf(uri)`、`forwardRuleOf` 按算子名取规则（`vmap.cpp:88`）；规则集显式作 `Rule[]` 值的路径只在 `rewrite` 一侧（`rewrite/module.cpp:913` `engineRules`）。
9. **有两套：建图期求值器没合并**。抽象第 3、8 节要"GCT 上按算子名字自己做算术的私有解释器删除"；`compile/src/gir/builder_when.cpp:203` 的 `GctConstantEvaluator` 自己算比较、逻辑与算术（`:197-201`），`compile/src/literal.cpp` 1334 行又有自己的 `BigInt` 算术（`:272`）；仍是各算各的。
10. **有两套：求导/变换状态仍存在图里**。抽象第 1、5 节要删 `liftedFrom`、`asLift`、`tangentArgs` 与 `*_stated` 算子族：`liftedFrom` 21 处/9 文件、`asLift` 6 处、`tangentArgs` 25 处/10 文件（`runtime/graph.h:338`）、`*_stated` 39 个不同名字 576 处引用（`tensor/ops/*`、`rulesets/jvp.cml`、`transpose.cml`）。`Lift<T>` 别名已有（`rulesets/jvp.cml:45`），所以是新旧并存。
11. 前端没分阶段，类型检查阶段不存在（未实现）。`compile/src/gir/builder.h` 4609 行、约 175 个数据成员、48 个 `builder*.cpp` 一类文件（`README` 写 25 个文件）；全仓无 TypeChecker/NameResolver 类。
12. 模块二进制接口只有版本号，没有纯 C 接口层（未实现）：`kernel/abi/camel_module_abi.cpp` 共一行 `camel_module_abi_version`；模块按 C++ 头编译。
13. `layout-map` 自己过期且搬家脚本已不能重生成（与规定相反）：根下实有 38 个条目，表 A 写"50 行 = 50 个条目"；`cmake/layout-blocks.cmake:17-19` 自述 `scripts/layout-move.mjs` 在 `stdlib` 拆出后"stopped working"，文件标"GENERATED, Do not edit"却是手改的。
14. `signatures/` 没有消失，还多了：`src/stdlib/*/signatures/*.cml` 共约 97 条声明（tensor 55、nn 24、tiles 7、transforms 6、autodiff 4、ckpt 1），抽象第 17 节写的是 93 条（nn 20）且要求"写成声明里的普通签名，不另记"。

---

## 一、README.cn.md（目标架构，负责人 2026-11-13 审定）

| 规定 | 现状 | 证据 | 差距 | 论文是否陈述 | 规模 |
|---|---|---|---|---|---|
| §1/2.1 存储只有一种 `GCGraph`，可编辑只有一种 `GraphDraft` | 已实现 | `src/kernel/include/camel/runtime/draft.h:7` 文件头"`GCGraph` is the immutable execution layout. `GraphDraft` is the editable…" | — | CC `figures/fig-arch.tex` 画"a local draft for each call → commit → immutable versions" | — |
| §1 "`Program` 与 `GraphId` 不保留：程序就是函数值，图的身份就是值本身" | 与规定相反 | `runtime/program.h:39` `class Program`（`byId_` 表）；`runtime/graph_id.h:21` `GraphId`；`grep -rl GraphId src` 102 文件 675 处 | 两者仍是核心概念，函数值不带环境表 | CC 图注称"FUNC 按名字经环境表调用"（`fig-source-graphs.tex:4`）；正文否 | `kernel/runtime`、`compile`、`stdlib` 全体；动冻结块格式（图引用表） |
| §1 "旧的 `Graph`/`Node` 层已删，只剩约 30 行兼容壳"；2.1 "删掉兼容壳" | 部分实现 | 旧 `Node` 基类已删（`docs/technical/05_graph_ir.md:188`）；现存 `src/kernel/graph/include/camel/graph/graph.h` 54 行虚基类 `Graph`（文件头自称"等 stage 3c 两种表示合一后由 view 取代"）仍在，被 `GCGraph`/`GraphDraft` 继承 | 壳没删；且它已不是"旧 Node 层的壳"而是新 seam | 否 | `kernel/graph`，影响 `GCGraph`/`GraphDraft` 基类 |
| 2.1 "派生数据只在两处：事实存储与执行计划；`GCUseIndex` 与资源足迹缓存并入事实存储" | 部分实现 | `ExecPlan` 已是事实（`runtime/graph.h:1237` "The plan is a fact of the module … `execPlanOf`"）；但 `GCUseIndex` 还在图上（`graph.h:726`、`:1234 uses()`，12 处）；足迹缓存是静态缓存（`runtime/resources.cpp:139 struct FootprintCache`、`:146 static`） | 使用索引与足迹缓存没并入事实存储 | 否 | `kernel/runtime/graph.*`、`resources.cpp`；不动冻结块格式 |
| 2.1 "更新 `docs/technical` 01、04、05 里已过时的描述" | 部分实现 | `05_graph_ir.md:188` 已写"`Node` 基类……都不在了"；`01_overview.md:49` 仍写"GraphIR 命名空间：Graph、Node 及多种节点类型"；`04_compilation_pipeline.md:56` 仍写"`Graph::addSubGraph`" | 01、04 各一处过时 | — | 2 份文档 |
| 2.2 "每个节点执行前要等哪些前驱……这是全仓库唯一列举边种类的地方"；§7 守护"`orderPredsOf`、`syncPredsOf` 只许在语义层" | 与规定相反 | `node scripts/check-edge-kind-layer.mjs` 输出 `guard-count 72`（21 文件，其中 `test/` 17 行）：`kernel/execute/pass.cpp:1315,1318,1385`、`runtime/canonical.cpp:210…863`、`draft.cpp:862,870`、`graph_edges.cpp:76…526`、`resources.cpp:1023`、`stdlib/std/cml/cml.cpp:1230…`、`transforms/jvp.cpp:1637…4901`、`split_internal.h:102…`、`onnx/exporter.cpp:693,799`；基线 67 | 72 处在语义层外各自列边种类，比基线还多 5 | 否 | 15+ 个非测试文件 |
| 2.2 taskflow 改用共用的前驱函数（顺带修漏顺序边） | 已实现 | `stdlib/std/prl/taskflow.cpp:3535-3545` 调 `camel::execute::executionPredecessorsOf`（声明 `std/exec/include/camel/execute/graph_runtime_support.h:177`）；该函数另被 `exec_plan.cpp`、`graph_runtime_support.cpp`、`tfdump.cpp` 用 | — | 否 | — |
| 2.2 尾调用判定只一份（原三份） | 已实现 | `taskflow.cpp:764-768` "Tail position, by the rule every back end shares (`ExecPlan::tailCalls`)"；`nvm/nodevm.cpp:644` 读 `currPlan->directCallTailEligible` | — | 否 | — |
| 2.2 共用节点语义（类型转换、复制、填充、存取、`map`/`filter`/`reduce`/`foreach`）"只写一份"，后端不另行推导 | 部分实现 | `GCNodeKind::Gate` 分支仍出现在 18 个 `stdlib/std` 文件（`nvm/nodevm.cpp`、`fvm/compile.cpp`、`prl/taskflow.cpp`、`macro/eval.cpp`、`macro/rewrite.cpp`、`cpp/function_emitter.cpp`…）；`case GCNodeKind::` 全仓 50 文件 | 各后端仍各自按节点种类分派；共用的只有前驱/尾调用/执行计划 | 否 | `std/{nvm,fvm,prl,cpp,macro}`；动各执行后端 |
| 2.2 nvm 是参考实现，其他后端对它做差分测试 | 已实现 | `test/tools/backend-differential.mjs`、`test/tools/diff-compare/`、`test/tools/graph-diff/`；`test/plans/feat/linear/fvm_nvm_diff.plan.toml` | — | CC `sections/05-evaluation.tex:37` "Differential testing runs every pipeline prefix on every execution strategy" | — |
| 2.2 宏求值器也是一个后端，用同一套 | 部分实现 | `stdlib/std/macro/eval.cpp`、`macro/rewrite.cpp` 含自己的 `GCNodeKind::Gate` 分支；是否经 `ExecPlan` 取顺序：未核 | 未证明共用 | 否 | `std/macro` |
| 2.3 效应、资源、可能出故障、可自由安排、是不是语句"只在事实层用一套规则算出"；建图器也用它 | 部分实现 | `node scripts/check-effect-facts.mjs` `guard-count 0`（组合判断全在事实层；另 5 处"读一个原子"）；但建图器仍有自己的一份测量：`compile/src/gir/builder_resources.cpp`（文件头"The resources a built body touches: the measurement each body publishes"），它调 `camel/runtime/resources.h`；是否与事实层同一条规则：未核 | 建图器仍有一个"测量"阶段，抽象第 8 节要它移出建图器 | 否 | `compile/src/gir/builder_resources.cpp` |
| 2.3 "遍驱动的边界检查……不再自己组合 `isPure \|\| hasExternalEffect`"；路线二标志"组合只出现在事实层" | 已实现 | `grep -rn "hasExternalEffect" src` 0 处；`grep -rnE "isPure.*\|\|.*hasExternalEffect"` 0 处；`check-effect-facts` 0 | — | 否 | — |
| 2.3 类型兼容"只有一个函数，建图器与提交时的校验共用" | 部分实现 | `runtime/type_agreement.h:30 typesCompatible` 被 `runtime/graph_edges.cpp:784`（提交校验）与 `stdlib/graph/txn.cpp` 用；`compile/src` 里 0 处用它，而自有 `assignable/castSafety` 一类判断 73 处（未逐条核是否等价） | 建图器没接这个函数 | 否 | `compile/src/gir` |
| 2.4 `OperatorTable` 记录扩成完整定义：签名、效应与资源、故障、属性、代价 | 部分实现 | `src/kernel/ops/include/camel/ops/operator_record.h`：`uses`(:325)、`panic`(:336)、`relativeCost`(:348)、`signature`(:355)、`inPlace`、`handsOn`、`byCamel/byCpp`(:141-142)；属性（"原地追加、切片类、区间类"）以 `inPlace`/`handsOn`/`reusesOperand` 局部存在，是否覆盖全部名字特例：未核 | 记录有了；`OperatorTable` 仍有 15 个分散的 `declare*` 入口（`core/operator_table.h:447…896`），抽象第 3 节要它们取代 | 否 | `kernel/ops`、`kernel/core/operator_table.*` |
| 2.4 "纯度与故障只在定义里声明一次。按名字前缀推断纯度的规则删掉，`kNeverFaults` 与 `builtin_semantics` 合成一份" | 部分实现 | `grep -rn kNeverFaults src` 0 处（已删）；声明处现为 `stdlib/std/builtin/executors/builtin_semantics.cpp` 一份；但 `kernel/include/camel/core/operator_names.h:58` 仍有 `isAssignmentUri(uri){return uri.starts_with(":op/assn");}` | 还剩一个按 URI 前缀的判断 | 否 | `kernel/core/operator_names.h` 及其调用者 |
| 2.4 实现挂在定义上；§7"算子 URI 字面量只许出现在定义与实现登记表里" | 与规定相反 | `node scripts/check-operator-uri-literals.mjs` `guard-count 440`，51 文件（基线 431）：`std/cpp/operator_rules.cpp` 128、`std/fvm/compile.cpp` 39、`onnx/lowering.cpp` 28、`math/module.cpp` 22、`tiles/src/compiler.cpp` 21、`transforms/transpose/walk.cpp` 20、`rewrite/module.cpp` 20 …；`kernel/core/forward.cpp` 9 | 各后端/变换仍按 URI 字面量分派 | 否 | 约 30 个文件；动 cpp/fvm/onnx/tiles 后端 |
| 2.4 路线三标志"编译器里没有按算子名字的特例" | 部分实现 | `grep -rnE '":(op\|io\|struct\|range\|math\|test)/' src/compile`：仅 `compile/src/gir/builder_control.cpp:144(":op/enter")`、`:210(":op/cast")` 两处 | 剩 2 处 | 否 | `builder_control.cpp` |
| 2.4 求导的律以 `rulesets` 为准；C++ 引擎与规则表留作对照、不删 | 已实现（按设计并存） | `src/stdlib/rulesets/{jvp,transpose,vmap}.cml`；C++ 表在 `kernel/core/forward.cpp` 与 `stdlib/autodiff/{rules,pullback}.cpp`；`std/cxx/opt/` 留作对照 | 设计允许的两套，删不删待负责人（见"仍未决"） | CC 描述 `with_grad` 为 Lang 库（`figures/fig-arch.tex:46-47`） | — |
| 3 "内核接口：一组小而稳定的头文件（目录如 `include/camel/kernel/`）……模块与 Camel 标准库只能经它访问内核" | 未实现 | `find src -type d -name kernel` 仅 `src/kernel`；`src/kernel/include` 246 个头 4.25 万行全公开；非 `std` 模块文件包 `camel/runtime/` 68 个、`camel/execute/executor.h` 64 个（`grep -rln` 于 `src/stdlib`） | 没有这道门 | 否 | `kernel/include` 重组 + 模块逐个迁；动全部模块 |
| 3 "CI 的引用检查：允许的层间引用列成表，越界直接红" | 部分实现 | 表在 `scripts/check-layer-includes.mjs` 的 `LAYERS`；`scripts/gates.mjs:136` 标 `report-only`；`.github/workflows/ci.yml` 不含 guards；`check-layer-includes` 64 条向上引用（`core→kernel` 32、`stdlib→tools` 9、`facts→kernel` 7、`compile→stdlib` 5、`core→ops` 5、`graph→kernel` 4、`core→facts` 1、`graph→facts` 1） | 有检查无门槛 | 否 | 64 个 include 行/41 文件 |
| 3 "遍、算子实现、后端都经登记表接入，`pass.cpp` 这类驱动不再逐个引用具体实现" | 已实现 | `kernel/execute/pass.cpp:4-53` 的 include 没有任何具体遍；用 `camel/execute/pass/registration.h`；`kernel/execute/registration.cpp`、`camel_pass.cpp` | — | 否 | — |
| 概述/§3 "内核边界由构建强制" | 与规定相反 | `cmake/layout-blocks.cmake:22 option(CAMEL_LAYOUT_TRANSITIONAL … ON)`，`:314-317`、`:496`、`:530` 据它给每块并集包含根；`CMakeLists.txt` 与 `package.json` 没有关掉它 | 越层引用编译得过 | 否 | `cmake/layout-blocks.cmake` + 清完 64 条后翻开关 |
| 4 前端分阶段：名字解析、类型检查、建图、全程序分析各管一件事 | 未实现 | `src/compile/src/{gct,gir}`，无类型检查阶段目录/类（`grep -rniE "typeCheck\|TypeChecker\|NameResolver" src/compile` 0 个文件）；`gir/builder.h` 4609 行 | 阶段没分 | 否 | `compile/` 全部，约 4 万行 |
| 4 "名字的优先级规则只有一份" | 部分实现 | `compile/src/name_layers.h:62 nameRows` 一份，`gir/names.cpp` 用；类型名一条链仍是副本：`gct/builder_type.cpp:1598 Builder::lookupType`，`name_layers.h:11-12` 与 `names.cpp:13` 自述"the copy that is not joined yet" | 类型名链未并入 | 否 | `gct/builder_type.cpp` |
| 4 "`gir::Builder` 拆成有接口的部件" | 未实现 | `compile/src/gir/` 48 个文件、`builder.h` 4609 行、约 175 个数据成员（`grep -c` 成员行）；`README` 写"约 86 成员/25 文件" | 还是一个类，反而更大 | 否 | `compile/src/gir` |
| 4 "每条诊断有唯一归属层；21 个两层都报的逐个定下" | 未核 | 未数 | — | 否 | — |
| 4 "`visitFuncData`（1412 行）这类巨型函数先拆" | 已实现 | `compile/src/gct/builder_func.cpp:62-368`，约 306 行 | — | 否 | — |
| 5 路线一"执行语义"完成标志：只有语义层列举边；四后端与宏求值器不再各自解释节点；差分为绿 | 部分实现 | 见上三行（72 处、Gate 分支 18 文件）；差分工具在 | 标志未达成 | 否 | 同上 |
| 5 路线二"事实"完成标志：判断只出现在事实层；节点级与图级同源 | 部分实现 | `check-effect-facts` 0；建图器仍有 `builder_resources.cpp` | 建图器未并 | 否 | 同上 |
| 5 路线三"算子定义"完成标志：编译器无名字特例；每后端每算子故障行为过一致性测试 | 部分实现 | 编译器 2 处字面量；一致性测试的覆盖：未核 | 同上 | 否 | 同上 |
| 5 路线四"分层与内核接口"完成标志：引用检查为绿且是硬门槛；模块只引内核接口 | 未实现 | 64 条向上引用；report-only；无内核接口 | 全未达 | 否 | 同上 |
| 5 路线五"两套实现"：求导以库为准；C++ 引擎与 C++ 版优化遍并存、命名空间隔开（`cxx::`）；补齐 Camel 版 `fold`/`cse`/`dce` | 已实现 | `src/stdlib/opt.cml:304 cse`、`:376 dce`、`:496 fold`、`:706 inline`；C++ 版 `src/stdlib/std/cxx/opt/`；规则集 `src/stdlib/rulesets/` | — | CC `figures/fig-arch.tex:41` 用 `opt::cse` | — |
| 6 不做的事：不把类型推断改成图上的分析；暂不拆仓库；不重写解析器 | 已实现 | 类型推断仍在 `compile/`（无图上类型分析）；仓库未拆；`src/parse` 13.8k 行 | — | 否 | — |
| 7 守护五行 + "与审计报告第三节七条规矩一起在每次合并时执行" | 部分实现 | 四条脚本在 `scripts/guards.mjs` 的 `GUARDS`；`scripts/gates.mjs:136` 报告态；`scripts/guards-baseline.json` 为 `{67,0,431,64}`，实测 `{72,0,440,64}`：两条已超基线 | 超基线却不拦；"每周架构审查"为流程，未核 | 否 | `scripts/gates.mjs`、基线 |
| 8 规模参照：核心合计 120–150 千行（读数 266.6），各部分区间 | 部分实现（标准是信号不是缺陷） | `node scripts/code-size.mjs`（2026-12-02）：解析 13.8k（8–12）、编译 53.6k（15–20）、内核 91.3k（30–40）、后端 52.9k（30–35）、变换骨架 20.9k（6–8）、库 56.3k（30–35）、核心 289.0k（120–150）；2026-11-26 读数 266.6k，**涨了 22k** | 六块里五块超上限三成以上，核心比上次还大 | 否 | 全仓 |
| 8 `src` 里的测试遍 0（移到测试目录） | 部分实现 | `code-size` "test passes inside src 0.2k"；`test/passes/test/` 已有；剩 `src/stdlib/std/selftest/` | 剩 0.2k | 否 | 1 目录 |
| 9 按角色拆头文件；先拆牵连大的 | 部分实现 | `runtime/` 已拆出 `node_kind.h`、`graph_id.h`、`graph_placement.h`、`graph_edit.h`、`graph_txn.h` 等 48 个头；`graph.h` 仍 1836 行，被 154 个文件直接包含（`grep -rl '#include "camel/runtime/graph.h"' src test`） | 中心头仍大 | 否 | `kernel/include/camel/runtime` |
| 9 "不上 C++20 模块" | 已实现 | `find src -name '*.cppm' -o -name '*.ixx'` 无；CMake 无 `CXX_MODULES` | — | 否 | — |

---

## 二、abstractions.cn.md（核心抽象；第 1、2 节决策者已审，只补他没覆盖的并核对其结论）

| 规定 | 现状 | 证据 | 差距 | 论文是否陈述 | 规模 |
|---|---|---|---|---|---|
| §1 节点收为九种：`DATA PORT OPER FUNC CALL BIND BRCH LOOP GATE`；`CAST/FILL/ACCS` 成算子，`JOIN` 并入 `BRCH` | 未实现（核对决策者结论：同意） | `runtime/node_kind.h` `GCNodeKind`：Data Port Fill Accs Brch Join Call Bind Func Oper Gate Dref Loop Each；`GCNodeKind::Join` 144 处、`Fill` 61、`Accs` 42、`Bind` 12（`grep -rn`）。CAST/COPY 已删（`node_kind.h` 注释），多出 `Each`（设计里无）与 `Dref` | 九种之外还留 Fill/Accs/Join，另有设计未写的 `Each` | 否 | `kernel/runtime` + 各后端 + 变换；动冻结块格式（节点种类字节） |
| §1 区域只有一种形态；"`BRCH`/`JOIN` 负载配对"消失 | 未实现 | `GCJoinBody`（`stdlib/autodiff/pullback.cpp:3161,3162` 读 `GCJoinBody->brch/armCount`）；`Join` 144 处 | 配对仍靠负载 | 否 | 同上 |
| §1 边只有三种（数据/同步/顺序）加区域归属；旧控制边删除 | 部分实现 | 同步/顺序列在（`runtime/graph.h` `GCGraphSyncEdge`/`GCGraphOrderEdge`）；`ctrlInputsOf`/`ctrlOutputsOf` 仍在（`graph.h:1243`），195 处引用 | Ctrl 输入列还在大量使用 | 否 | `kernel/runtime` + 读者 |
| §1 端口按组声明、读者按组名取 | 部分实现 | `kernel/graph/graph_view.h:202 enum class PortGroup`，`inputs(ref, group)`；`GCGraph` 仍有 `normInputsOf/withInputsOf/ctrlInputsOf` 位置式访问器（`graph.h:1243-1244`） | 视图有组，底层仍按位置 | 否 | `kernel/runtime/graph.h` + 读者 |
| §1 "不存能推出的东西：写掩码、切向位置、提升来历、门消解标志都从图里拿掉" | 有两套 | `tangentArgs` 25 处/10 文件（`runtime/graph.h:293,338`、`draft.h`、`draft*.cpp`、`graph.cpp`）；`liftedFrom` 21 处/9 文件（`graph.h:981`；`draft.cpp:975,2913`；`draft_clone.cpp:500`；`draft_session.cpp:610,660`）；`writeMask` 58 处；门消解标志未见 | 提升来历/切向位置仍存在图里 | CC `sections/05-libraries.tex` 写 `Lift` 按类型解读，未提这些字段 | `kernel/runtime`、`stdlib/transforms`；动冻结块格式 |
| §2 冻结图与草稿对外是同一个只读视图（`GraphView`） | 已实现 | `kernel/graph/graph_view.h`、`gc_graph_view.cpp`、`draft_view.cpp` | 谓词是否"每个只写一份"：未核（`graph_view.h` 与 `runtime/graph.h` 并存） | 否 | — |
| §2 草稿 = 基版本 + 编辑记录，读草稿不先整张解码 | 未实现 | `runtime/draft.h:452 static decode(const Program&, const GCGraph*)` 整张解码；`grep -rni overlay src` 0 处；`decode` 14 处调用 | 没有覆盖层 | 否 | `kernel/runtime/draft*.cpp`（约 1 万行）；动提交路径 |
| §2 编辑记录带种类与碰过的区域；监听者通知 | 已实现 | `runtime/draft.h:363 enum class EditKind {Replace,Erase,Eval,Inline,Outline,Order,ParamPort,ExitValue,LowLevel}`；`:404 class EditListener` | — | 否 | — |
| §2 图与程序是不可变的值；"按名字/按值"两种引用；调用解析在链接时做一次；环境表是函数值的一部分 | 未实现（与规定相反） | 现实是 `Program::byId_` 的 `GraphId` 表（`program.h:45-47,89`）；"environment table" 仅在 `graph_view.h:67,288,296` 与 `facts.h:132` 的注释/接口里；是否链接成直接地址：`nvm` 用 `directCallTargetIds`（`nodevm.cpp:639`），字节码/JIT 未核 | 函数值没有环境表 | CC 图注称经环境表；ECOOP 用 `graph` 表示未核 | `kernel/runtime`、`compile`、全体后端 |
| §2 节点编号在同一条版本线稳定，删掉留墓碑，压缩给对照表 | 部分实现 | `runtime/draft.h:564-571` "a draft decoded from a graph keeps its ids … an erased node as a Dead record"；`GCNodeKind::Dead=255`；压缩与新旧编号对照表：未核 | 稳定编号有，压缩与对照未核 | 否 | — |
| §2 事实可以读草稿（会话里的事实读改过的样子） | 部分实现 | `kernel/graph/draft_view.cpp` 引 `camel/facts/facts.h`；`facts::GraphAccess` 抽象；草稿上结果随会话丢弃：未核 | 未证实 | 否 | — |
| §2 图参与 GC 但不移动；按指针记账的图管理器由可达性追踪取代 | 部分实现 | `Program` 是 `rtdata::Object`，注释"the collector traces the graphs of the table"（`program.h:69`）；`GCGraphManager` 61 处仍在（`core/context/context.cpp`、`core/mm/gen.cpp`、`execute/pass.cpp`…） | 图管理器没取代 | 否 | `kernel/core/mm`、`kernel/runtime` |
| §2 `GraphId` 不再是核心概念 | 与规定相反 | 见 README 第 2 行 | — | — | — |
| §3 一条算子记录、两个平等入口，两边都写必须一致 | 已实现 | `ops/include/camel/ops/operator_record.h:141-142 byCamel/byCpp`，`Stated<T>`（`:325…362`） | — | 否 | — |
| §3 各后端、导出器按算子编号登记实现 | 部分实现 | 记录有 `OperId`；但各后端仍按 URI 字面量分派 440 处（见 README） | 编号登记没落到后端 | 否 | 同 README 2.4 |
| §3 规则集是显式交给变换的编译期值，不按名字查族、不读规则头 | 有两套 | rewrite 一侧：`rewrite/module.cpp:913 engineRules` 吃 `Rule[]`；jvp/vmap 一侧：`kernel/include/camel/core/forward.h:136-137 vmapRuleOf(uri)`、`transforms/vmap.cpp:88` 按 URI 取规则，`jvp.cpp` 用 `forwardRuleOf` | 变换仍按名字查族 | 否（CC 称规则集交给变换：`05-libraries.tex:25` 未写显式） | `kernel/core/forward.*`、`stdlib/transforms` |
| §3 建图期求值用同一套内核，不另写算术 | 有两套 | `compile/src/literal.cpp`（1334 行，`BigInt operator+` `:272`）；`compile/src/gir/builder_when.cpp:203 GctConstantEvaluator`，`:197 isBuiltinOperatorName`；后者另在 `:1701` 被 `static` 路径调 | 两个私有求值器未删 | 否 | `compile/src/literal.cpp`、`builder_when.cpp` |
| §3 取代"约 15 个分散的 `declare*` 入口……编译器里按算子名字的特例" | 部分实现 | `core/operator_table.h` 仍 15 个 `declare*`（`:447,595,604,635,651,671,685,697,705,731,796,866,872,880,895`）；编译器特例剩 2 处 | 入口未收拢 | 否 | `kernel/core/operator_table.*` |
| §4 一个事实框架，按（事实种类、图、内容版本）缓存，记依赖 | 已实现（依赖记录未核） | `kernel/facts/facts.cpp`、`core_kinds.cpp`、`Context::facts()`（`context.h:418`）；"每读一次事实都遍历闭包算哈希"是否已改：未核 | 依赖记录未核 | 否 | — |
| §4 效应只有一个读者，"未知访问"只有一种表示 | 部分实现 | 判断组合 0 处（`check-effect-facts`）；"未知"表示数：未核 | — | 否 | — |
| §4 执行计划也是事实 | 已实现 | `runtime/graph.h:1237` `execPlanOf` 经事实存储，"the graph has no field for a plan" | — | CC `03-design.tex:32` 提执行计划复用存储 | — |
| §4 取代五套各自失效的缓存 | 未实现 | `GCUseIndex`（`graph.h:726`）、`FootprintCache`（`resources.cpp:139`）仍独立 | 两套未并 | 否 | 同 README 2.1 |
| §5 线性不进类型系统，无 `#linear` 标签 | 已实现 | `grep -rn '#linear' src` 无 | — | 否 | — |
| §5 提升：`Lift<F>` 是求导库的类型别名，`liftedFrom`/`asLift` 不需要 | 有两套 | `Lift<T>` 别名在 `rulesets/jvp.cml:45`；`liftedFrom` 21 处、`asLift` 6 处仍在（`transforms/lift.cpp:42,56,64`、`lift.h:132,161,170`） | 新旧并存 | CC 称 `Lift` | `stdlib/transforms`、`kernel/runtime` |
| §5 "切向带形状……不再为每个会广播的算子造带形状的孪生算子"；取代 `*_stated` | 未实现 | `grep -rhoE "[a-z_0-9]+_stated"` 39 个不同名字，576 处（`mul_stated` 104、`add_stated` 55…），涉及 `tensor/ops/*`、`nn/tensor_ops.cpp`、`rulesets/jvp.cml`、`rulesets/transpose.cml`、`transforms/transpose/signature.cpp`、`kernel/core/forward.cpp` | 孪生算子族全在 | 否 | tensor/nn/rulesets/transforms，约 15 文件 |
| §5 类型函数用 Camel 写，C++ 只留读类型结构的原语 | 未实现（未核细节） | `kernel/include/camel/core/type/typecall.h`、`compile/src/gct/builder.h` 含类型函数分派；`runtime/draft.h:1832` 仅认名为 `"types"` 的模块 | 仍 C++ 按名分派 | 否 | `core/type`、`compile` |
| §5 "函数类型有唯一的主人"，"开放类型"随前端重构消失 | 未实现 | 无类型检查阶段；"open type" 相关符号 8 处（`grep -rniE "open type\|openType\|isOpen\("`） | — | 否 | `compile` |
| §6 `reinterp<规则集>` 是顺向映射骨架，`jvp`/`vmap` 只写规则 | 未实现（论文陈述） | `transforms.cml:31 reinterp::<F>(f)` 单参数演示遍；`transforms/module.cpp:235 "__reinterp"` 只数原语造图；`jvp.cpp`（5363 行 `buildJvpGraph`）、`vmap.cpp`（854 行）各自走图 | 骨架不存在，jvp/vmap 各一套走图 | **是**：CC `sections/05-libraries.tex:25,29,36`、`figures/fig-arch.tex:54`、`fig-vjp.tex:73` | `stdlib/transforms`（约 1.7 万行） |
| §6 `split`、`transpose` 骨架 | 已实现（C++ 版） | `transforms/split.cpp`（3946 行）、`transforms/transpose/walk.cpp`、`transpose_operator.cpp` | 共有部件是否"只写一次"：三套重映射/三套缓存是否并：未核 | CC `05-libraries.tex:25-30` | — |
| §6 "先用 C++ 做对，放 `lib/transforms/`、只用内核公开 API" | 部分实现 | 位于 `src/stdlib/transforms/`；但 `jvp.cpp`、`vmap.cpp`、`module.cpp`、`rule_expand.h` 引 `camel/compile/gir/{rule_templates,draft_graph_builder,static_function}.h`；`jvp.cpp`/`split_internal.h` 在语义层外读 `syncPredsOf`（`check-edge-kind-layer`） | 越过内核接口、调编译层 | 否 | `stdlib/transforms` |
| §6 规则语言补齐（四项） | 未核 | 属"仍未决"（决策者核实中） | — | — | — |
| §7 一个重写核心，三类用户（贪心、饱和、C++ 优化遍）建在同一核心上 | 有两套 | 引擎在 `stdlib/rewrite/module.cpp`（5077 行）；C++ 优化遍有自己的 `stdlib/std/cxx/opt/generic/rewrite.cpp`；变换有 `transforms/rule_expand.cpp`；`kernel/rewrite` 不存在（`ls src/kernel` 无） | 重写核心没在内核里统一 | 否 | `stdlib/rewrite`、`std/cxx/opt` |
| §7 规则是值，编译一次；引擎不在每次调用重编译 | 已实现 | `rewrite/module.cpp:913-925 engineRules`："the first call … compiles them, and every call after it reads the same rules again"（`sets.find(key)`） | — | 否 | — |
| §7 匹配按根算子索引、只重查脏节点及祖先 | 未核 | 脏通知有（`EditListener`）；引擎是否只重查：未核 | — | 否 | — |
| §7 饱和：写法是紧凑附加条目、半朴素匹配、提取按共享计 | 未核 | `kernel/runtime/writings_{store,match,driver,extract}.cpp`；"semi-naive/delta" 关键词 0 命中 | 半朴素未证实 | 否 | — |
| §7 预算只计轮数与节点数，不计时间 | 已实现（时间截断未核） | `writings_driver.cpp:556 stats.newWritings + roundWritings >= budget.newWritings`；`steady_clock` 在 `:482,538` 用于计时统计，是否参与截断：未核 | — | 否 | — |
| §7 饱和与自由编辑的冲突在编辑原语上解决（破坏性原语当场失败） | 未核 | `EditKind` 在；失败提示"先 `extract`"未核 | — | 否 | — |
| §7 验收：`perf_fib_smoke` 100 层 `concat` 链第二遍 `std::opt` 回归 | 未核 | 仅在 `test/plan-selection.json` 命中；未读读数 | — | 否 | — |
| §8 前端五阶段（解析、名字解析、类型检查、建图、全程序分析） | 未实现 | 见 README §4 | — | 否 | — |
| §8 一条诊断只在一个阶段报；按强连通分量推进 | 未核 | — | — | 否 | — |
| §8 编译期求值用已编译函数图 + 参考执行器；GCT 私有解释器删除 | 有两套 | 见 §3 建图期求值行：`GctConstantEvaluator` + `literal.cpp` 仍在，无"由 nodevm 执行已编译函数图"的证据（`grep -rniE "nodevm\|NodeVM" src/compile` 仅一处注释 `builder.cpp:1768`） | 未改 | 否（CC `03-design.tex:10` 写"evaluates only what determines the graph"） | `compile` |
| §8 迁移靠比对：新旧前端规范形比对，旧前端按阶段删 | 未核 | `test/tools/diff-compare/`、`graph-diff/` 在；前端未分阶段，无新前端 | — | 否 | — |
| §9 仓库布局：`kernel/ parse/ compile/ lib/<模块>/ tools/`，都放 `src/` 下 | 部分实现 | `src/{kernel,parse,compile,stdlib,tools,bindings}`；`lib/<模块>` 现名 `src/stdlib/<模块>`；顶层无 `include/`、`modules/`、`stdlib/`、`diagnostics/` | `lib` 名没用上（文档内部：此节说 `lib/`，布局表细节见下） | 否 | — |
| §9 每一块是独立构建目标，越层引用编译不过 | 与规定相反 | `cmake/layout-blocks.cmake` 有 13 个块（`kernel_utils … tools`）；`CAMEL_LAYOUT_TRANSITIONAL` 默认 ON 给每块并集根（`:22,314`） | 块在，边界没立 | 否 | 同 README |
| §9 遍只能看图：不读语法树、不调解析或编译；规则也一样 | 部分实现 | 解析头不出 `parse/compile/tools`（`grep` 0 处）；`kernel/core/forward.h` 已不含 `rule_head.h`；但 `stdlib` 13 个文件含 `camel/compile/…`（`rewrite/module.cpp`、`transforms/{jvp,vmap,module}.cpp`、`rule_expand.h`、`std/fvm/compile.cpp`、`math/operators.cpp`…）；`static_function.h`、`draft_graph_builder.h` 在遍运行时被调 | 遍仍调编译层 | 否 | `stdlib/{transforms,rewrite}` |
| §9 依赖反转：内核只按名字调用 Camel 函数，模块自行登记；加载源码模块由 `compile/` 实现内核定义的接口 | 已实现 | `core/module/source_loader.h`，`userdef.h` 已不含 `compile/gct.h`/`parse/parse.h`（`userdef.h:6-10`、`userdef.cpp:19-34`）；`kernel/execute/registration.cpp` | — | 否 | — |
| §9 层次单向：只许上层引下层 | 部分实现 | 64 条向上引用（见 README）；`core/context/context.cpp` 含 `camel/execute/executor.h`、`runtime/*` 6 个头；`core/module/module.h:19`、`dynamic.h:8` 整页包 `context.h` | — | 否 | 41 文件 |
| §9 内核接口是小而稳定的公开头；测试专用头移出公开目录 | 未实现 | 见 README §3 | — | 否 | — |
| §9 守护四条检查进合并前快层，不再只报告 | 未实现 | `scripts/gates.mjs:136 (report-only)`；抽象 §9 的第 2 条"节点种类只在种类表里列举"无对应脚本（`ls scripts` 无 kind 类，只有 `check-edge-kind-layer`） | 硬门槛未立；"节点种类"一条无检查 | 否 | `scripts/gates.mjs`、新脚本 |
| §10 性能原则：代价与改动成正比、热路径不按节点分配…… | 未核 | 属读数，非代码规则 | — | 否 | — |
| §12 先后：基础在前、每步完成的标志是守护变绿、第二份实现删除 | 未实现 | 图与存储（第 1 步）未完成（见 §1、§2 行）；守护非绿 | — | 否 | — |
| §13 各后端先满足自己的目标，nvm 是金标准，靠差分而非共用代码保证一致 | 已实现 | 同 README 2.2 差分行 | — | CC `sections/05-evaluation.tex:37` | — |
| §14 槽 64 位、小值直接放槽里、执行计划给指针表 | 已实现 | `kernel/include/camel/core/slot.h:8 using slot_t = uint64_t`；`runtime/frame_layout.h`；`core/context/frame.h:545,643` 以布局 `refCount()` 扫指针槽 | — | CC `03-design.tex:32` 讲值语义下复用存储 | — |
| §14 原地改：静态最后一次使用为主，引用计数兜底（Perceus） | 部分实现 | 静态：`runtime/storage_reuse.h`/`.cpp`、`operator_reuse.cpp`；动态：`core/mm/block.h:91 unique()`（缓冲区计数）；"计数为 1 就原地改"的调用方：未核 | 动态兜底未核 | CC `03-design.tex:32` "Otherwise the runtime preserves value semantics by copying" | — |
| §14 张量是"头 + 共享缓冲区"，写前确认缓冲区未共享 | 未核 | 未读 `tensor/tensor.h` | — | 否 | — |
| §15 模块与内核之间只有一层纯 C 接口；C++ 登记 API 是其上的头文件包装；加载核对版本 | 未实现（版本核对已实现） | 仅 `kernel/abi/camel_module_abi.cpp:6 extern "C" camel_module_abi_version`、`core/module/dynamic.cpp:411-433` 核对版本；`CAMEL_MODULE_ABI_VERSION 3`（`dynamic.h:15`）；模块按 C++ 头编译（`std::string` 等跨界） | 没有函数指针/不透明句柄的 C 层 | 否 | 全部模块与内核登记 API |
| §16 共享的都不可变、可变的都私有；事实"只算一次"、驻留表并发读无锁、GC 安全点 | 未核 | 未读并发实现 | — | 否 | — |
| §17 类型身份只看结构、类型也参与回收 | 未核 | 未读 `core/type/intern.h` 细节 | — | 否 | — |
| §17 签名写在声明里，不另记（93 条是类型函数 Camel 入口的验收清单） | 未实现 | `src/stdlib/{tensor,nn,tiles,transforms,autodiff,ckpt}/signatures/*.cml` 声明数：55/24/7/6/4/1 = 97（比 93 多、nn 由 20 到 24） | 清单没缩，还涨了 | 否 | 6 个文件 |
| §17 "开放类型"随前端重构消失 | 未实现 | 同 §5 行 | — | 否 | — |
| §18 差分对照：参考执行器对各后端、旧前端对新前端、C++ 版遍对 Camel 版遍、带与不带 `std::opt`；比输出、规范形、耗时 | 部分实现 | 后端对后端与 C++/Camel 优化遍：`test/tools/backend-differential.mjs`、`diff-compare/`、`graph-diff/`；旧前端对新前端：无新前端 | 缺迁移期那一对 | CC `05-evaluation.tex:37`；`s4-evaluation.tex:98` | — |
| §19 内核自省接口（只读、带版本号）；执行观察钩子默认关闭零开销 | 部分实现 | `kernel/include/camel/execute/observer.h`、`kernel/execute/observer.cpp`；`core/module/introspect.{h,cpp}`、`kernel/profile/`；版本号、零开销：未核 | 未核 | 否 | — |

---

## 三、layout-map.cn.md（目录对照表，搬家脚本的输入）

| 规定 | 现状 | 证据 | 差距 | 论文是否陈述 | 规模 |
|---|---|---|---|---|---|
| 规矩 1 / 表 A "50 行 = 工作树根的 50 个条目，一个不多一个不少，脚本检查" | 与规定相反 | `ls -A audit-tree` 38 个条目。表 A 里有而根下没有：`bindings/ changes.log diagnostics/ editors/ exemplars/ export_matrix.csv hello.cml include/ logo.png modules/ pypi/ REPRODUCE.md ROADMAP.md stdlib/ tools/`（其中 `exemplars`→`internal/exemplars`，`REPRODUCE/ROADMAP`→`internal/`，`logo.png`→`assets/logo.png`，`hello.cml`→`examples/hello.cml`，`pypi`→`packaging/pypi`，`bindings/tools/diagnostics`→`src/` 下）；根下有而表 A 没有：`CHANGELOG.md docsgen packaging .clang-format-version` | 表没跟上，按它的规矩 1 脚本会退出 1 | 否 | 1 份文档 + 脚本 |
| 搬家脚本 `scripts/layout-move.mjs` 读这张表，产出 `git mv`、include 改写与每块构建目标，可在任何 develop 头上重跑 | 与规定相反 | `cmake/layout-blocks.cmake:17-19` 自述"it stopped working when `src/stdlib/` was carved out of the move table, so there is nothing left to regenerate with"；该文件头写"GENERATED … Do not edit"却是手加前缀（`:17-24`）；`scripts/layout-move.mjs` 仍在（含 `CAMEL_LAYOUT_TRANSITIONAL` 生成代码 `:622-649`） | 表、脚本、生成物三者互相对不上 | 否 | `scripts/layout-move.mjs`、`cmake/layout-blocks.cmake` |
| 表 A/B 的"目标"都是顶层 `kernel/ parse/ compile/ lib/ tools/ bindings/` | 与规定相反（路径） | 现实 `src/kernel src/parse src/compile src/stdlib src/tools src/bindings`；`abstractions.cn.md` §9 写"都放在 `src/` 下"，两份设计文档互相矛盾 | 表未补 `src/` 前缀 | 否 | 文档修订 |
| 表 A：`include/` 拆完顶层不再有 | 已实现 | 根下无 `include/`；公开头在 `src/kernel/include/camel/` | — | 否 | — |
| 表 A/B：`modules/` 与 `stdlib/` 并成 `lib/<模块>/`，`.cml` 声明与 C++ 实现放在一起（`stdlib/<模块>.cml → lib/<模块>/<模块>.cml`，40 个名字） | 部分实现 | 并成 `src/stdlib/`，但 `.cml` 与模块目录并列：45 个 `src/stdlib/*.cml` 与 34 个 `src/stdlib/<m>/` 目录同级（如 `src/stdlib/tensor.cml` 与 `src/stdlib/tensor/`），没有进目录 | 没有 `lib/` 名、`.cml` 没进模块目录 | 否 | 45 个 `.cml` + 加载路径 + `CAMEL_STD_LIB` 约定 |
| 表 B `stdlib/prelude.cml → lib/std/prelude.cml` | 与规定相反（路径） | `src/stdlib/prelude.cml` | 没进 `std/` | 否 | 1 文件 + 引用 |
| 表 B `stdlib/signatures/*.cml` 按模块散到 `lib/<模块>/signatures/`（6 个） | 已实现 | `src/stdlib/{autodiff,ckpt,nn,tensor,tiles,transforms}/signatures/*.cml` | — | 否 | — |
| 表 B `stdlib/rulesets/ → lib/rulesets/`（U14），与 `lib/std/rulesets/`（U7）不合并 | 已实现 | `src/stdlib/rulesets/*.cml`（6 个）与 `src/stdlib/std/rulesets/` 并存 | — | 否 | — |
| 表 B `src/execute/*` 逐文件拆两半（U2）：调用函数/登记表/遍驱动/入口实参/限额/观察钩子 → 内核；执行计划/帧/循环驱动/设备/故障隔离 → `lib/std/exec` | 部分实现 | `src/kernel/execute/` 有 `camel_pass.* entry_args.cpp function_call.cpp limits.cpp observer.cpp pass.cpp pass_declarations.* pass_spec.* registration.cpp` ✓；`src/stdlib/std/exec/` 有 `cpu_isa devices exec_plan fault_isolation fusion_group graph_runtime_support` ✓；**偏差**：`executor.cpp` 在 `kernel/execute/`（表写 `lib/std/exec/executor.cpp`），`executor.h` 在 `kernel/include/camel/execute/`（表写 `lib/std/exec/include/…`）；`kernel/execute/camel_pass_applier.cpp` 表里没有 | 3 个文件位置与表不符 | 否 | 3 文件 |
| 表 B `src/passes/*` → `lib/std/{cxx/opt,nvm,fvm,prl,cml,cpp,stats,gir,profile,tns,gc,nop,selftest,rulesets,macro}`（U3–U7） | 已实现 | `ls src/stdlib/std/`：`builtin cml cpp cxx exec fvm gc gir macro nop nvm prl profile rulesets selftest stats tns`；`fvm/jit/`、`gir/{dot,json}`、`cxx/opt/` 在 | — | CC `tables/tab-backends.tex:33` 的 `std::nvm/fvm/jit/prl` 名字与目录一致 | — |
| 表 B `src/passes/test/ → lib/test/`（U5） | 部分实现（目标变了） | 实际在 `test/passes/test/`（移出 `src/`），`src/stdlib/` 无 `test/`；`README` §8 写"测试遍移到测试目录"，与此一致，表没改 | 表未更新 | 否 | 1 文档 |
| 表 B `src/service/` 拆三份：`compile/semantic/`、`tools/codegen/source/`、`tools/profiler/`（U8） | 已实现 | `src/compile/semantic/`、`src/tools/codegen/source/`、`src/tools/profiler/{core,tracers,analysis,advanced}` | — | 否 | — |
| 表 B `src/profile/ → kernel/profile/`（U9）、`common`/`init.h` 进 `kernel/include`（U10/U11）、`standalone → std/cpp/include`（U13） | 已实现 | `src/kernel/profile/`、`src/kernel/include/camel/{common,profile,init.h}`、`src/stdlib/std/cpp/include/camel/standalone` | — | 否 | — |
| 表 B `modules/camel_module_abi.cpp → kernel/abi/`；`camel_module.cmake → cmake/`（U16） | 已实现 | `src/kernel/abi/camel_module_abi.cpp`；`cmake/camel_module.cmake` | — | 否 | — |
| 表 A `diagnostics/ → kernel/diagnostics/`（U17） | 已实现 | `src/kernel/diagnostics/{registry.tsv,examples.tsv}`；根下无 `diagnostics/` | — | 否 | — |
| 表 A `bindings/` 留顶层（U18）；`tools/` 原地成块 | 与规定相反（路径） | 现实 `src/bindings/python`、`src/tools/*` | 与文档"留顶层"不符，与 abstractions §9 的 `src/` 说法一致 | 否 | 1 文档 |
| 表 B U19 `modules/verify/ → lib/verify/` | 已实现 | `src/stdlib/verify/{translate.cpp,translate.h,CMakeLists.txt}` | — | 否 | — |
| 构建口径六块：`kernel_utils kernel_core kernel_ops kernel_facts kernel_graph kernel_runtime`，其中三块在表里没有行、重新生成会被删 | 已实现（风险仍在） | `cmake/layout-blocks.cmake` 的 `CAMEL_LAYOUT_BLOCKS` 列出六块；头 8-14 行自述"a regeneration would drop them" | 同行 2：脚本已不能重生成 | 否 | — |
| 规矩 3 / 表 C"19 项已定，状态只有搬/留" | 已实现 | 19 项目标在现实中除 U2 三文件、U5、U18 路径偏差外全部落地（见上各行） | — | 否 | — |
| 表 A `export_matrix.csv` 不入库、生成到 `out/` | 已实现 | 根下无 `export_matrix.csv` | — | 否 | — |

---

## 四、layout-ownership.cn.md（目录所有权表）

| 规定 | 现状 | 证据 | 差距 | 论文是否陈述 | 规模 |
|---|---|---|---|---|---|
| 规则 1：一条车道只改自己独占的目录；需要别人的向它提"接口请求" | 未核（流程规定，非代码） | 无机械检查：`scripts/` 无按车道目录校验的脚本（`ls scripts`） | 靠人 | 否 | — |
| 规则 2：公共文件只归合并位；能自动生成的改成自动生成 | 部分实现 | 生成物有校验：`scripts/check-generated.mjs`、`scripts/generated-files.json`；`export_matrix.csv` 已不入库；归属由人把关未核 | — | 否 | — |
| 搬家后八条车道的独占目录（`kernel/graph kernel/core kernel/runtime kernel/utils kernel/profile kernel/ops kernel/facts kernel/abi kernel/rewrite lib/rewrite lib/transforms lib/std/{exec,nvm,fvm,prl,cpp,macro,cxx/opt,rulesets} parse/ compile/ tools/`） | 部分实现 | 除 `kernel/rewrite` 外目录都在（`src/kernel/{graph,core,runtime,utils,profile,ops,facts,abi}`、`src/stdlib/{rewrite,transforms}`、`src/stdlib/std/…`、`src/parse`、`src/compile`、`src/tools`）；**`kernel/rewrite` 不存在**（`ls src/kernel` 无）；差分工具在 `test/tools/{graph-diff,diff-compare}`（表写 `tools/graph-diff`） | 重写核心没有内核目录；路径前缀同 layout-map 第 3 行 | 否 | `kernel/rewrite` 随抽象第 7 节 |
| 合并位独占公共文件：`CMakeLists.txt cmake/** tools/libcamel_tool.cmake`；`test/plans/**/golden/**`；`kernel/diagnostics/registry.tsv`；`docs/stdlib-reference.md` 等 | 已实现（文件在原位） | `cmake/`、`src/tools/libcamel_tool.cmake`（表写 `tools/…`）、`src/kernel/diagnostics/registry.tsv` | 路径前缀 | 否 | — |
| 阶段 0 六条车道（驱动、加载、规则、结构、差分、合并位）及各自成果 | 已实现 | 驱动：`kernel/execute/pass*.cpp`、登记表；加载：`core/module/source_loader.h`；规则：`forward.h` 不含 `rule_head.h`；结构：`internal/plans/2026-11-22-refactor-stage0-layout-violations.cn.md`、`scripts/layout-move.mjs` 在；差分：`test/tools/{graph-diff,diff-compare}` | 规则车道"遍只认编译好的规则值"：jvp/vmap 仍按名字查族（见抽象 §3） | 否 | — |
| "结构车道不产分支以外的路径所有权，只新增四个文件" | 已实现 | `layout-map.cn.md`、`scripts/layout-move.mjs`、`layout-ownership.cn.md`、违例清单四个均存在 | — | 否 | — |
| 两处冲突以 `layout-map` 的块名为准（块是构建边界） | 部分实现 | 块名在 `cmake/layout-blocks.cmake`；块边界默认不强制（`CAMEL_LAYOUT_TRANSITIONAL ON`） | "构建边界比分工边界更硬"没成立 | 否 | 同 README |

---

## 五、plan-layering.cn.md（路线四一页方案：`Context` 与模块加载上移到 `execute`）

注：此页是一份起草时（"本分支看不到 `docs/design/architecture/`"）的方案，里面的"今天"数字是当时的。下面对到现状。

| 规定 | 现状 | 证据 | 差距 | 论文是否陈述 | 规模 |
|---|---|---|---|---|---|
| §3 `Context`（连同 `frame.h`、`module_resolver.h`）整页从 `core` 搬到 `execute`；`camel/core/context/context.h → camel/execute/context/context.h` | 未实现 | `src/kernel/include/camel/core/context/{context.h,frame.h,module_resolver.h}` 仍在；`grep -rln 'camel/core/context/context.h' src test` 163 个，`camel/execute/context/` 0 个 | 没搬；换了分层方案（`kernel` 合成一层）后此条是否仍要：待决策 | 否 | 163 个包含点 |
| §3 `userdef`（模块加载）跟着上去 | 部分实现（换了做法） | `src/kernel/core/module/userdef.cpp` 仍在 `core`，但 `userdef.h` 只含 `module.h`，`userdef.cpp:19-34` 不含 `compile/` 或 `parse/`，经 `core/module/source_loader.h` 反转 | 没上移，但"core 里装着编译器"已解 | 否 | — |
| §3/§4 `graph_id.h` 下到 `core`（`camel/core/graph_id.h`） | 未实现 | 仍是 `src/kernel/include/camel/runtime/graph_id.h`；`core` 5 个头仍包它（`context.h`、`node_attrs.h`、`data/composite/func.h`、`rtdata/func.h`、`source/manager.h`，列于 `check-layer-includes --edges "core -> kernel"`） | 5 条向上边仍在 | 否 | 10 个文件 |
| §3/§4 `entry_args.h` 下到 `runtime`，`Context` 参数改前置声明 | 未实现 | 仍是 `kernel/include/camel/execute/entry_args.h`，33 个包含点，其中 `compile` 18 个；（现分层里 `compile` 在 `kernel` 之上，这些引用不再算向上） | 没移；是否仍要：待决策 | 否 | 33 个包含点 |
| §3/§5 立 `include/camel/kernel/` 门，第一份 `camel/kernel/module.h` | 未实现 | 无此目录 | — | 否 | 见 README §3 |
| §5 "模块目录里从此不该出现 `#include "camel/runtime/**"` 或 `"camel/compile/**"`" | 与规定相反 | `src/stdlib` 非 `std` 68 个文件包 `camel/runtime/`；13 个包 `camel/compile/`（`math/operators.cpp process/operators.cpp pyplot/module.cpp python/module.cpp random/* rewrite/module.cpp time/operators.cpp transforms/{jvp,vmap,module}.cpp rule_expand.h std/fvm/compile.cpp`） | — | 否 | 同 README §3 |
| §6.1 #5/#6 `module.h`、`dynamic.h` 不再整页包 `context.h`（前置声明 + `ModuleOwner`） | 未实现 | `core/module/module.h:19`、`dynamic.h:8` 仍 `#include "camel/core/context/context.h"`；`grep -rn ModuleOwner src` 0 处 | Q2 未做 | 否 | 2 头 + 每个模块 |
| §6.1 #11 / §7 `modules/math` 的两个共享头搬进 `core/math/`，6 个私有头留原地 | 已实现 | `src/kernel/include/camel/core/math/{minmax.h,mean.h}`；`src/stdlib/math/{module,executor,operators,numeric,semantics,half}.h` 在原地 | — | 否 | — |
| §6.2 #1 `core/derivative.h → runtime/graph.h` | 部分实现 | 现含 `camel/runtime/node_kind.h`（`derivative.h:50`，不再是整个 `graph.h`），仍是 core→kernel 向上边 | 剩 node_kind | 否 | 1 头 |
| §6.2 #2 `core` 值层 5 文件 → `runtime/{graph,program,draft}.h` | 未实现 | `core/data/composite/func.cpp`、`core/rtdata/{conv,func}.cpp`、`core/error/runtime.cpp`、`core/tags.cpp` 仍包（`check-layer-includes --edges "core -> kernel"`） | — | 否 | 5 文件 |
| §6.2 #3 `core/mm`、`rtdata` → `profile/*` | 未实现 | `core/mm/{block,gen,growable}.cpp`、`core/rtdata/{array,variant}.cpp` 仍包 `camel/profile/*` | — | 否 | 5 文件 |
| §6.2 #4 `core/forward.h → parse/ast/rule_head.h` | 已实现 | `grep -rln rule_head src/kernel` 0 处 | — | 否 | — |
| §6.2 #5 模块 45/25/21 个文件拿 `executor.h`/`graph.h`/`operator_table.h` | 未实现 | 现为 64 个 `executor.h`；`runtime/` 头 68 个文件 | 数字反而变大 | 否 | 同 README §3 |
| §6.2 #6 模块间直接包含：`tiles→tensor`、`pyplot→python`、`graph/txn.cpp → opt/generic/rewrite.h`、`rewrite/{fact,module}.cpp → nodevm.h` | 未实现 | `src/stdlib/tiles/src/compiler.cpp:25-27` 含 `src/stdlib/tensor/{ops/registry.h,ops/support.h,tensor.h}`；`src/stdlib/graph/txn.cpp:51` 含 `std/cxx/opt/generic/rewrite.h`；`src/stdlib/rewrite/fact.cpp:56`、`module.cpp:63` 含 `std/nvm/nodevm.h` | 全部还在 | 否 | 4 处 |
| §6.2 #7 `compile` → `execute/executor.h`、`fault_isolation.h` | 未实现 | `compile/src/gir/builder_modules.cpp:32` 含 `executor.h`；5 个 compile 文件含 `fault_isolation.h`（现在 `std/exec` 里，已成 compile→stdlib 向上边，`check-layer-includes`） | — | 否 | 6 文件 |
| §8 Q1–Q8 作者待裁（命名空间、`ModuleOwner`、`GraphId` 命名空间、`entry_args` 拆分、内核接口范围、`forward.h`、math 私有头、值层算不算内核接口） | 未核（待决） | 见"仍未决" | — | — | — |

---

## 六、refactor-plan.cn.md（重构总方案）

| 规定 | 现状 | 证据 | 差距 | 论文是否陈述 | 规模 |
|---|---|---|---|---|---|
| §0 总则 1：搬家只做一次、纯机械、在一个窗口里完成 | 已实现 | 目录已是 `src/{kernel,parse,compile,stdlib,tools,bindings}`；`internal/plans/2026-11-22-refactor-stage1-move.cn.md` | 搬家脚本此后失效（见 layout-map 行 2） | 否 | — |
| §0 总则 2：先立接口、再按使用方迁移、最后在接口下换实现 | 部分实现 | 接口：`kernel/graph/graph_view.h`、`kernel/ops/include/camel/ops/operator_record.h`、`kernel/facts/include/camel/facts/facts.h` 立了；"在接口下换实现"（九种节点、草稿覆盖层、不可变值）未做（见抽象 §1、§2 行） | 第二步完成、第三步未完成 | 否 | — |
| §0 总则 3：重构期间冻结新特性；修复按位置分流 | 未核（流程） | 无机械检查 | — | 否 | — |
| §1 阶段 0："CI 四条腿转绿" | 未核 | `.github/workflows/ci.yml`、`ci-leg.yml`；是否转绿未读 | — | 否 | — |
| §1 阶段 0：三处依赖反转（遍驱动按名字调用、源码模块加载由内核定接口、重写核心与变换只认编译好的规则值） | 部分实现 | 前两处已实现（`kernel/execute/registration.cpp`、`core/module/source_loader.h`）；第三处：`forward.h` 不再含规则头，但 jvp/vmap 按名字查族（`forward.h:136`）、变换在遍运行时调 `compile/gir/rule_templates.h` | 第三处未完成 | 否 | `stdlib/transforms`、`kernel/core/forward.*` |
| §1 阶段 0：搬家脚本由对照清单生成，可在任一 develop 头上重跑 | 与规定相反 | 见 layout-map 行 2 | — | 否 | — |
| §1 阶段 0：差分对照工具骨架 | 已实现 | `test/tools/{backend-differential.mjs,diff-compare,graph-diff}` | — | CC `05-evaluation.tex:37` | — |
| §1 阶段 1：搬家只改路径与包含，不改行为；比对搬家前后读数一致 | 未核 | 读数比对记录未读（`internal/plans/…stage1-move.cn.md` 未打开） | — | 否 | — |
| §1 阶段 2：接口先行——图的读接口（统一视图、节点种类表、端口组访问器、区域与三种边的查询） | 部分实现 | `GraphView`/`PortGroup` 有；"节点种类表"（按种类表替代 37 处 switch）：`case GCNodeKind::` 仍 50 文件；底层访问器仍按位置 | 种类表没立 | 否 | — |
| §1 阶段 2：算子记录与事实框架的接口 | 已实现 | `kernel/ops/include/camel/ops/operator_record.h`、`kernel/facts/include/camel/facts/facts.h` | — | 否 | — |
| §1 阶段 3：图车道在接口下面换实现（九种节点、结构节点拥有区域、不可变值与编辑会话、图空间不移动） | 未实现 | 见抽象 §1、§2 行 | — | 否 | 全内核 |
| §1 阶段 3：每块迁完删对旧访问方式的全部使用；没有使用者就删 | 有两套 | 旧方式并存的例子与数量：边种类列举 72 处、URI 字面量 440 处、`GraphId` 675 处、`liftedFrom/asLift/tangentArgs` 52 处、`*_stated` 576 处、`GCUseIndex` 12 处；`Join/Fill/Accs` 247 处 | 并存期没有收尾 | 否 | 见各行 |
| §1 阶段 4：C++ 骨架做干净之后逐个用 Camel 重写，保留 C++ 版作对照 | 部分实现 | `opt.cml` 的 `cse/dce/fold/inline/saturate`（`opt.cml:304…725`）已 Camel 化，C++ 版在 `std/cxx/opt/`；变换骨架（`reinterp`）未做 C++ 版 | 变换未到这一步 | CC `05-libraries.tex:25` | — |
| §2 车道按目录所有权，独占目录 | 未核（流程） | 同 layout-ownership 行 1 | — | 否 | — |
| §3 公共文件只归合并位；分支要短；测试按目录归属 | 未核（流程） | — | — | 否 | — |
| §5 修复分流：新特性冻结；合并闸门用本地测试，Actions 只在每天收工、搬家窗口关窗前、发版前跑 | 已实现 | `scripts/gates.mjs`（本地闸门）；`.github/workflows/ci.yml:18-26` 触发为 `push` 到 `main`/`release/**`/`v*` 标签 + `workflow_dispatch`，不随每次合并触发 | — | 否 | — |
| §6 决定 1：迁移期间新旧访问方式可以短暂并存；最后一个使用者迁走的那次合并里删除 | 有两套 | 同阶段 3 行；本条设计上允许并存但要求"最后一个使用者迁走时删"，现无此类删除记录 | — | 否 | — |
| §6 决定 2：搬家窗口暂停所有车道 | 未核（流程） | — | — | 否 | — |

---

## 仍未决的规定（本组文档自己标为待定/待负责人/待核实的）

- README §5 路线五、§2.4：**C++ 求导引擎、规则表与 C++ 版优化遍删不删**——"各项做得差不多后集中测试优化一轮，由负责人定"（11-18、11-26）；现状为并存。
- README §9：`GCGraph` 按值嵌着的原生载荷挪到类外，"在集中测试优化那一轮再按读数取舍"。
- README §9：C++20 模块——"等工具链成熟、并且拆完头文件仍嫌全量构建慢时再议"。
- README §8：核心规模区间（120–150k）是"信号"，超限三成以上才审抽象，不是硬指标。
- abstractions §6：规则语言补齐的四项（右边能写 `<>`、参数能是并类型、规则库间共享函数、规则对秩多态）——"由决策者逐项核实：是语言缺口的补进，用库或可见性能解决的不改"；§11 第 2 条同。
- abstractions §11 第 3 条：设计原则 2.2 的节点清单改写为图数据模型 3.4.1 的九种，"需要负责人确认按这个改写原则"。
- abstractions §14：`GCGraph` 值嵌载荷的取舍同 README §9。
- abstractions §10 性能原则、§16 并发、§17 类型回收：文档只给方向，没有可核的完成标志。
- plan-layering §8：Q1（命名空间是否跟路径）、Q2（`Module` 与 `Context` 的边）、Q3（`graph_id.h` 下移后的命名空间）、Q4（`entry_args.h` 整页/拆两页）、Q5（内核接口一轮立多少）、Q6（`forward.h` 动不动）、Q7（math 私有头）、Q8（值层算不算内核接口）——全部"默认 + 备选"，没有裁定记录。
- layout-map 本身：表与现实（`src/` 前缀、`lib` 名、`.cml` 并列）不一致，需要决定改文档还是改目录。

---

# 审计第 6 片：op-semantics 与 generic-structure

代码基线：audit-tree（`src/` 下为 `kernel/`、`compile/`、`stdlib/` 等；设计稿里的 `lib/…`、`kernel/include/camel/…` 路径多已迁移，下文证据用现路径）。只读 grep/Read，未构建、未运行。证据列写"未核"者表示我没读到对应代码。论文指 CC2027/paper/sections 与 ECOOP2027 的 grep 结果。

## 本组最要紧的差距（按严重度）

1. **[未实现、违反 5.5] `ckpt:save_tree` 内核仍在运行时读调用的静态类型。** `src/stdlib/ckpt/src/checkpoint.cpp:319` `snapshot(norm.type(0), norm.slot(0), "", files)`。generic-structure 3.1.3 要求内核只认叶子、结构说明由编译期展开写成字符串（`ckpt_put`/`ckpt_open`/`ckpt_commit`），全库 grep 不到这几个名字。设计原则 5.5 "原生内核不在运行时读取静态类型"被违反，`load_tree` 的"一次校验后逐叶读取"也没做。论文未陈述。
2. **[有两套] 树的遍历有两条路径。** `tree_paths/tree_map/tree_reduce/tree_unzip` 已是 Camel 库（`src/stdlib/tree.cml`），但 `tree_leaves` 仍是 C++ 建图期内建（`src/compile/src/gir/tree.cpp` 97 行，`expandTreeCall` 认 `ckpt:tree_leaves`），另有 `ckpt` 的内核遍历（第 1 条）。缺的是"元组值展开"（`( ...ts )`），tree.cml 头注释自己承认。
3. **[有两套] Tiles 的算子分派仍按名字字符串，与按声明并存。** `src/stdlib/tiles/src/compiler.cpp:1353-1354` 与 `schedule.cpp:100` 仍写死 `"|neg|abs|exp|log|sqrt|rsqrt|relu|"` 与二元名单；`src/*.cpp` 里 `n.op == "…"` 形式的字符串比较 125 处；同时 `access.cpp`、`compiler.cpp:165` 已读 `semantics`/`IndexedInstance`。op-semantics 第 13 节前两行（按声明分派、逐元素判定取代名字表）只做了一半。论文未陈述。
4. **[有两套] Tiles 自留一份"放宽许可"掩码。** `src/stdlib/tiles/src/cuda.cpp:112` 本地 `constexpr auto relaxed = kReassociate | kContract | …`；设计 7.4 末句承认"等它改读这里的策略"。核心已有 `sem::NumericPolicy`（`operator_semantics.h:192`）。
5. **[部分实现] 实例化链诊断不是设计的"链 + 静态绑定 n"。** `builder_generics.cpp:2570-2575` 只附"in the instance … instantiated by the call"一层标签；设计 3.1.4 要整条实例链并带 `n = "w"`，`case _ => static error "…"` 全库 grep 无 `static error`；深度上限是写死常量 `kMaxInstantiationDepth = 128`（`builder.h:1735`），不是"可调、与宏循环同一套配置"。
6. **[部分实现] `Device<T>` 的类型层版本没有。** `src/stdlib/tiles/src/device.cpp:79-88` 仍用 C++ `core::type::tree::mapLeaves`，设计 3.5/第 5 节第二期要用 `match type` 在类型位置写。属第二期，但文档写"已定"。
7. **[部分实现] 超越函数的特殊值契约与实现矛盾。** 声明写"NaN、±∞、±0 exact"（`src/stdlib/tensor/ops/semantics.cpp:156-171`），而 `kernels/vmath.h:13-14` 注释"NaN inputs are not propagated faithfully"；`tanh/sigmoid/gelu` 由 exp 导出，注释写绝对误差约 1e-7 而声明写 4 ulp。设计 6.9 第 9 条、Q4（裁定：特殊值一律精确）。是否有性质测试守住 4 ulp 我未核。
8. **[部分实现] `sem::einsum` 不存在。** 设计 5.1 "核心提供 `sem::einsum(spec, extents)`"；全 src grep `einsum` 无命中。仅是简写便利，但是文档写了的接口。
9. **[部分实现] 事实库的 `tx.keep` 与提交时两级校验没做**（设计 10.5；文档第 10 节开头自己承认）。grep `tx.keep|\.keep(` 只命中无关的 `sets.keep`（`stdlib/rewrite/module.cpp:922`）。
10. **[文档与代码不一致，需裁定哪边为准] 许可的源码写法。** 设计 6.5、14.1 写 `@numeric(reassociate)`；`src/parse/src/ast/builder_func.cpp:152` 注释称 `@numeric(...)` 已删除，实际是 `#reassociate` 等标签（`kernel/include/camel/core/tags.h`）。许可位数也不是 4.2 的五位 `uint8_t`，而是 `uint16_t` 十位（多 `kNonDeterministic`、`kRefineAccuracy`，`operator_semantics.h:102-123`）。op-semantics 6.1/6.3/6.5/14.1 文字需改写。

其余条目现状多为"已实现"，见各表。本组没有发现"与规定相反"的实现；"有两套"三处（第 2、3、4 条）。

---

## 表 1：`docs/design/op-semantics/README.cn.md`

规模一栏：核=只动 kernel；Tiles=只动 stdlib/tiles；全后端=nvm/fvm/jit/prl/cpp 都要动；文档=只改设计稿。

### 1.1 算子语义记录与注册（第 3、4 节）

| 规定 | 现状 | 证据 | 差距 | 论文 | 规模 |
|---|---|---|---|---|---|
| 算子表旁加带版本的 `OperatorSemantics`，与五位 traits 并存，各部分可缺省，缺省按保守读法（0 摘要、4.2） | 已实现（形状有出入：traits 位已并入 `OperatorSemantics` 的 `declaredEffect/elementwise/callsGraphs/readsGraphs/macro`） | `kernel/include/camel/core/operator_semantics.h:454-479` | 记录比设计多了字段，设计 4.2 的结构体文字过时 | 否（03-design.tex:17 只说"内建算子只暴露声明的事实"） | 文档 |
| 稳定标识 `protocol:name@主.次`；跨进程按稳定标识加版本绑定，主版本不同即失效，次版本低于记下的也失效（4.1） | 已实现 | `operator_table.h:939` `key(OperId)`、`:944` `bind(key)`、`:948` `declarationEpoch()` | 持久化（`.cmc` 的 `OPRS` 版本字段）没有载体：`.cmc` 在 src 里无任何命中 | 否 | 核；依赖图存储第 9 步 |
| `declareSemantics`、`semantics`、`key`、`bind`、`declarationEpoch` 接口；声明登记后不可变、读者无锁（4.3） | 已实现 | `operator_table.h:866,900,939,944,948`；另有 `declareResources`(:872)、`declareDefinition`(:880) | 无 | 否 | — |
| 登记时 5 条一致性检查，失败即拒绝并指明模块与算子（4.4） | 已实现（条数已扩为 6，含定义检查） | `kernel/core/operator_table.cpp:472,971,1050,1062,1135` 的 `std::invalid_argument`；`operator_table.h:878` 写 "check 6" | 逐条是否覆盖设计 1–5 我只核到入口，未逐条核 | 否 | — |
| 内建 `:op/` 标量算子由核心声明、张量算子经 `OpDef::semantics` 交给算子表（4.3） | 已实现 | `src/stdlib/tensor/ops/semantics.cpp`（`declarations()` 表）；14.1 的已声明清单 | 无 | 否 | — |
| 声明的性质测试：声明求值器与 CPU 内核逐位比较，2500+ 随机调用（12 阶段 2、16.1） | 已实现 | `src/stdlib/tensor/passes/fuse.cpp:287` 注册 `tensor:test_index_eval`；`passes/index_eval.cpp:766` | 测试计划行数未核 | 否 | — |

### 1.2 下标语义（第 5 节）

| 规定 | 现状 | 证据 | 差距 | 论文 | 规模 |
|---|---|---|---|---|---|
| 迭代域 + 每操作数访问映射 + 写映射，准仿射表达式封闭语言（5.1） | 已实现 | `kernel/include/camel/core/index_semantics.h`（`InstanceContext`:468、`instantiate`:501、`splitDims`:536） | 无 | 否 | — |
| 三种维度角色含 Sequential；四种越界策略（5.1） | 已实现 | `index_semantics.h` 头注释；14.2 实例打印 | 逐项枚举未核 | 否 | — |
| 核心提供 `sem::einsum(spec, extents)` 生成实例（5.1） | 未实现 | 全 `src/` grep `einsum` 无命中 | 接口缺失；声明目前手写 | 否 | 核，小 |
| 提供代入 `substitute`/分块（5.2 例 5） | 已实现（名为 `splitDims`） | `index_semantics.h:536` | 设计 5.2 称 `substitute`，实现名不同 | 否 | 文档 |
| 未知秩、维度是否为 1 未知的广播：第一阶段返回"无实例"（Q9 取 A，5.4） | 已实现（14.2 明确列此情形） | 14.2 文字；代码未逐行核 | — | 否 | — |
| gather/scatter 的 `Indirect` 访问：数据结构在，算子的声明在第四阶段（5.6、12 阶段 4） | 部分实现 | `index_semantics.h:255,296` 有 Indirect；`stdlib/tensor` 只在 `layout_ops.cpp` 出现 gather/embedding 字样，无 `scatter_add` 声明 | gather/scatter 算子本身不存在（文档第 9 节开头自认） | 否 | 核 + tensor 加算子 |
| 逻辑映射归核心、存储映射与布局归 Tiles（5.7） | 已实现 | `access.cpp:31` 用核心实例做行主序复合 | 无 | 否 | — |

### 1.3 数值契约与许可（第 6、7 节）

| 规定 | 现状 | 证据 | 差距 | 论文 | 规模 |
|---|---|---|---|---|---|
| 基准是规范算法，逐位相同；放宽为互不蕴含的显式许可；模块不能替调用者扩大（6.1） | 已实现 | `operator_semantics.h:102-123` 十个许可位；`NumericPolicy`:192 | 无 | 否（CC 无"许可"一词） | — |
| 许可位：五项，`uint8_t`；Q1 取 B 拆 (e) 为四子项（4.2、Q1） | 部分实现（与设计字面不同，实现更宽） | `operator_semantics.h:102-112`：`uint16_t`，十位，含 `kNonDeterministic`、`kRefineAccuracy`；`kFiniteMath` 合写 | 设计 4.2 的五位 `uint8_t` 与 6.3 "一个字节"过时；多出两项许可未在本稿裁定 | 否 | 文档 |
| 授予写成函数/块上的标签，如 `@numeric(...)` / `#[reassociate, contract]`；`#strict` 撤销（6.1、6.5、14.1） | 部分实现（写法与文档相反） | `tags.h:116-166` 标准许可标签；`parse/src/ast/builder_func.cpp:152` 注释称 `@numeric(...)` 已删；`fmt.cpp:342` 仍写 "`@numeric(...)`" | 设计稿三处写法互相不一致且都不是实现的写法 | 否 | 文档 |
| 每节点许可列，全 0 时不存（6.3） | 已实现 | `kernel/include/camel/runtime/graph.h:673,689,795` `permissions`/`hasPermissions`/`nodePermissions` | 无 | 否 | — |
| 许可随改写传播：内联各带各的、CSE 取交（或不合并）、融合要求两节点都有（6.4） | 已实现（14.1 声明；CSE 不合并许可不同者） | 14.1 文字；`draft_inline.cpp`、`graph.h:281` `perms` 字段；逐表项我未逐行核 | 逐行核 6.4 表未做 | 否 | — |
| 无模块级默认、无命令行开关、`tiles.run` 不接受许可（Q3 取 A、Q11 取 A） | 已实现（未发现反例） | 14.1；`tiles/module.cpp` grep `permissions` 无命中 | 无 | 否 | — |
| 二元代数律与 `NumericPolicy`；`std::cxx::algebra` 不再有算子 URI 清单（7.4） | 部分实现 | 声明在 `operator_semantics.h:192-205`；但 `src/stdlib/rewrite/module.cpp:2867-2870` 的参考求值器仍按 `":op/add_f"…` URI 串；`rewrite/fact.cpp:308` 提及 `:op/add_l` | 参考求值器里残留 URI 名单（是否属"算子清单"需裁定） | 否 | 核，小 |
| 归约律：`ReductionLaw`、重排判定 `reorderFreedom`（第 7 节） | 已实现 | `index_semantics.h:448`；`core_facts.h` 的 `core.reorder` | 无 | 否 | — |
| `matmul` 规范算法为 k 递增 FMA 链（Q7 取 B），CPU 全单元逐位相同 | 已实现 | `src/stdlib/tensor/CMakeLists.txt:49-53` 注释 GEMM 单元不开收缩、`gemm_blocked.inl` 显式写 FMA；顶层 `CMakeLists.txt:98` `-ffp-contract=off` | 6.9 第 8 条已解决 | 否 | — |
| `max`/`min` 采用 IEEE `maximum`/`minimum`（Q5 取 A）；`relu = maximum(x,+0)`（Q6 取 A） | 已实现 | `tensor/kernels/elementwise.cpp:308` 注释"IEEE 754-2019 maximum"；`unary_loops.inl:41` | 无 | 否 | — |
| 超越函数声明 ulp 上界且特殊值精确（Q4 取 A，6.8、6.9 第 9 条） | 部分实现 | 声明 `ops/semantics.cpp:156-171`（4 ulp、"NaN exact"）对 `kernels/vmath.h:13-14`（"NaN not propagated faithfully"，tanh/sigmoid/gelu 约 1e-7 绝对误差） | 声明与注释互相矛盾；NaN 与 4 ulp 是否真成立未核 | 否 | 核（tensor 内核） |
| 无单元冲刷次正规数；一元单元的收缩开关 | 部分实现（有意） | `tensor/CMakeLists.txt:55-57,76-93` `unary_*` 单元 `-ffp-contract=on`，注释称在声明的上界内 | 与"规范算法不收缩"的例外只限 Bounded 类，可接受；记录以备裁定 | 否 | — |
| Tiles：`matmul` 的 `fmaf` 与 Q7 一致；NVRTC 精度选项写死并进缓存键（6.9 第 1、4 条） | 已实现 | `tiles/src/scalar_expr.cpp:530`、`cuda_backend.cpp:319-322`（`--fmad=false --prec-div=true --prec-sqrt=true --ftz=false`）、`cuda.cpp:717` | 精度选项是否进编译缓存键未核 | 否 | — |
| Tiles：容差测试改逐位比较，容差由 ulp 上界推出（6.9 第 2 条） | 未核 | — | — | 否 | Tiles |
| Tiles `relu` 与 CPU 一致（6.9 第 3 条） | 已实现（Tiles 内 `relu` 经 `Maximum`） | `tiles/src/scalar_expr.cpp:620`（`op == "relu"` 分支）、`:52,92` | 逐位一致由谁测未核 | 否 | — |
| 提高累加精度算 (d)（Q8 取 B） | 已实现 | `operator_semantics.h:106` 注释"lower or raise" | 无 | 否 | — |
| 授予的作用范围：函数与块，词法嵌套的分支臂、循环、lambda 一起（Q2 取 B） | 已实现（14.1 声明） | 14.1 第一条 | lambda 传播未核 | 否 | — |

### 1.4 资源（第 8 节）

| 规定 | 现状 | 证据 | 差距 | 论文 | 规模 |
|---|---|---|---|---|---|
| `ResourceSpec`：读写区域、访问方式、结果别名、外部效应（8.1） | 已实现（比设计多 `Ambient` 类） | `kernel/include/camel/core/resource_semantics.h`；`core_facts.h:30` `core.resources` | 设计 8.1 的 `Binding` 只有三类，实现四类（文档开头已注） | 是：03-design.tex:37（资源与读写、`uses var`） | 文档 |
| 声明是效应的唯一来源，不再靠 `:op/assn` 前缀与固定 `VarGet` id（8.4） | 部分实现 | `operator_table.h:910` `writesOperand`；但 `kernel/include/camel/core/operator_names.h:58` `isAssignmentUri` 仍按 `starts_with(":op/assn")`，使用点 `compile/src/gir/builder_call.cpp:3152`、`kernel/core/operator_table.cpp:127`、`stdlib/onnx/exporter.cpp:611` | 设计称"只在 `storesIntoCell` 一处点名"；实际有 4 处前缀判断，其中 builder 一处是源码到图的规则 | 否 | 核 + compile + onnx，小 |
| 声明检查：`var` 形参必须被声明写，写 Variable/Object 的操作数必须是 `var` 形参（8.4） | 已实现（文档称；代码 `operator_table.cpp:1050-1062` 有 `invalid_argument`） | 同上 | 逐条未核 | 否 | — |
| 异步完成不在核心、`sync`/`wait` 不是 GPU 原语（8.2） | 已实现（无反例） | 未发现核心有事件类型 | — | 否 | — |

### 1.5 定义图（第 9 节）

| 规定 | 现状 | 证据 | 差距 | 论文 | 规模 |
|---|---|---|---|---|---|
| 定义图是普通 Camel 图，由核心管理生命周期、版本、递归检测；`softmax/log_softmax/mean/relu/sigmoid` 先有定义 | 已实现 | `src/stdlib/tensor_definitions.cml:29,42,60,65,70`；`kernel/runtime/definitions.cpp`、`include/camel/runtime/definitions.h` | 路径与设计稿的 `lib/tensor_definitions/…` 不同 | 是：03-design.tex:17"native kernel…其 body 在需要时可展开" | 文档 |
| 定义图是规范，内核是实现，逐位比较（Q10 取 A） | 已实现（文档称 nvm/fvm/jit/prl 逐位一致） | `tensor_definitions.cml:25-28` 注释"e / s，不乘倒数"；测试遍 `test::expand_definitions` 我 grep 不到定义（`stdlib` 里无该名字） | 测试遍是否仍存在未核（只在 `kernel/runtime/draft_session.cpp` 命中 `expandDefinition`） | 否 | 核 |
| 定义图在模块装载时建出（9.2 生命周期行） | 部分实现（有意偏离） | 文档第 9 节开头：第一次被问到时建出 | 设计 9.2 与实施状态相反；已自述 | 否 | 文档 |
| 核心与标准流水线从不自动展开定义图；展开是被选择的改写（9.3） | 已实现 | `expandDefinition`/`definitionOf` 仅出现在 `kernel/runtime/definitions.cpp`、`draft_session.cpp`、头文件，无遍调用 | — | 否 | — |
| 定义图的内容散列计入算子语义版本；改定义图而结果不变是次版本（9.2 版本行） | 已实现（`portableGraphHash`） | 文档第 9 节开头 | 未核代码 | 否 | — |

### 1.6 图事实（第 10 节）

| 规定 | 现状 | 证据 | 差距 | 论文 | 规模 |
|---|---|---|---|---|---|
| 事实挂在快照旁表，带印记（图修订号、算子声明纪元、目标散列），读时逐项比较，发布构建也查（10.2–10.4） | 已实现（过渡形态：用 `lineage/serial` 代替 `GraphId/Revision`） | `kernel/include/camel/runtime/facts.h`、`core_facts.h`；`kernel/facts/core_kinds.cpp`；`fact_persist.cpp` | 印记比设计粗（被调图改，调用者事实也过期），文档已述；等图模型第 5 步 | 否 | 核 |
| 第 (i) 类（许可、定义绑定）是图的内容、不是事实；事实库拒绝存放（10.1） | 已实现 | `core_facts.h:27` `core.permissions` 每次从图读 | 无 | 否 | — |
| 第 (iii) 类与目标相关的事实不进核心，必须带目标散列（10.1、14.3） | 已实现 | 14.3 登记规则 | 无 | 否 | — |
| `Rewrite::commit()` 时 `tx.keep` 重新确立事实，`--verify-graphs` 下重算比对（10.5） | 未实现 | 全 src grep `tx.keep`/`.keep(` 仅命中无关的 `rewrite/module.cpp:922` | 提交不能保留遍维护的事实；只有保守失效 | 否 | 核 |
| `.cmc` 持久化：`OPRS` 加算子版本、`GRPH` 加许可列、可选 `FACT` 节区（10.6、10.7） | 未实现 | src 里无 `.cmc`/`OPRS` 命中；只有 `fact_persist.cpp` 挂钩与往返测试（文档自述） | 依赖图存储第 9 步；设计也写"第一阶段不缓存" | 否 | 核 + graph-store |
| `GraphId`/修订号取代过渡的序号（10.4 第 5 步之后） | 未实现（过渡形态在用） | `GCGraph::lineage()/serial()`（文档自述） | 等图模型第 5 步 | 否 | 核 |

### 1.7 `LOOP` 消费接口（第 11 节）

| 规定 | 现状 | 证据 | 差距 | 论文 | 规模 |
|---|---|---|---|---|---|
| `LoopView` 访问器；命名空间为 `camel::core` | 部分实现（命名空间 `camel::runtime`，文档开头已注） | `kernel/include/camel/runtime/loop.h:63`（`class LoopView`、`collectionCount` :83） | 设计 11.1 的 `core::LoopView`/`GraphView` 写法过时 | 是：03-design.tex:19（循环保持结构化） | 文档 |
| 提交时校验 I18–I20 | 已实现（I20 由构造保证） | `kernel/runtime/loop.cpp:264` `validateRuntimeLoopInterface`；`runtime/graph.cpp:3087-3089`；`include/camel/runtime/loop.h:198` | 无 | 否 | — |
| 循环始终结构化：没有任何遍或后端降级为尾递归；每个后端读同一组区域（11.4） | 已实现（未发现降级路径） | grep `tail.?recurs|lowerLoop` 仅命中 ONNX 导出（把尾递归转 Loop，方向相反）与 `std/cpp` 的 `lowerLoop`（C++ 源码发射，非图改写）；nvm/fvm/macro 用 `execute/loop_frame.h`；prl 在 `prl/taskflow.cpp:736,852` 处理 `GCNodeKind::Loop`；cpp 发射 `function_emitter.cpp:535` | jit 是否独立处理 LOOP 未核（`stdlib/jit` grep `Loop` 无命中，应复用 fvm） | 是：03-design.tex:19 | — |
| 收集槽 `s>0`（11.6）：执行器原地追加；自动微分磁带用它 | 已实现（文档称；`collectionCount` 在 `loop.h`） | `loop.h:83-85` | 导出 ONNX Loop 的 scan output 未做（文档自述"导出本身仍未做"） | 否 | stdlib/onnx |
| `core.loopDomain` 事实（11.3） | 已实现 | `core_facts.h:22,91,111` | 无 | 否 | — |
| 循环源码语法尚未定义如何写收集槽（11.6） | 未实现 | 文档 11.6 自述 | 属自动微分内部用 | 否 | 前端 |

### 1.8 Tiles 迁移与待办（第 13、14 节）

| 规定 | 现状 | 证据 | 差距 | 论文 | 规模 |
|---|---|---|---|---|---|
| Tiles 分派改按 `table.semantics(id)`，不再按 `def->name` 字符串（13 第 1 行） | 有两套 | 新：`tiles/src/compiler.cpp:165-171` 读 `semantics`/版本，`access.cpp:31,79` 读 `IndexedInstance`。旧：`src/*.cpp` 中 `n.op == "…"` 125 处；`codegen.cpp:26-49` 按 `"input"/"loop"/"matmul"` 分派 | 主体仍按名字，声明只用于下标与律 | 否 | Tiles |
| 逐元素判定用实例，不用名字表（13 第 2 行、5.5） | 有两套 | 旧：`compiler.cpp:1353-1354` 的 `"|neg|abs|exp|log|sqrt|rsqrt|relu|"`、`"|add|subtract|multiply|divide|maximum|minimum|"`；`schedule.cpp:100` 的同一名单。新：`access.cpp` 用实例。 | 两份名单（共 3 处）未删 | 否 | Tiles，小 |
| 归约累加类型读律（13 第 5 行）；并行最大值去掉带下标比较（13 第 6 行） | 未核 | — | — | 否 | Tiles |
| Tiles 自己的放宽掩码改读核心策略（7.4 末句） | 有两套 | `tiles/src/cuda.cpp:112` 本地 `relaxed` 掩码；核心 `NumericPolicy` | 同上 | 否 | Tiles，小 |
| 标量除法故障读 `FaultSpec`（13 第 9 行）；空轴 `max` 读 `Empty::Fault`（13 第 10 行） | 未核 | — | — | 否 | Tiles |
| `tiles:*` 事实种类登记、资源声明（14 第 8 条、14.4） | 已实现（资源声明）；事实种类未核 | 14.4 文字（`tiles/module.cpp` 的 `load()`） | — | 否 | — |
| 定义库、`mean` 空张量内核与定义同诊断（14.4 待问 2） | 已实现 | 文档 14.4 已划去 | — | 否 | — |
| 随机数生成器的效应归类（14.4 待问 1） | 仍未决 | 见末尾清单 | — | 否 | — |

### 1.9 Q1–Q11 的裁定逐条

| 规定 | 现状 | 证据 | 差距 | 论文 | 规模 |
|---|---|---|---|---|---|
| Q1 B：(e) 拆四子项并提供合写 `finite_math` | 已实现 | `operator_semantics.h:107-110,122` | 无 | 否 | — |
| Q2 B：函数与块，词法嵌套的 lambda 也算 | 未核（只有 14.1 声明） | — | — | 否 | — |
| Q3 A：无模块级、无命令行许可 | 已实现 | 14.1；未发现命令行开关 | 注意 `safe_fp` 是遍参数（策略），已按 7.4 解释，不与 Q3 冲突 | 否 | — |
| Q4 A：每函数写 ulp 上界、特殊值精确 | 部分实现 | 见 1.3 第 12 行 | NaN 传播矛盾 | 否 | 核 |
| Q5 A、Q6 A | 已实现 | 见 1.3 | — | 否 | — |
| Q7 B | 已实现 | 见 1.3 | — | 否 | — |
| Q8 B | 已实现 | `operator_semantics.h:106` | — | 否 | — |
| Q9 A | 已实现 | 14.2 | — | 否 | — |
| Q10 A | 已实现 | 见 1.5 | — | 否 | — |
| Q11 A | 已实现 | `tiles/module.cpp` 无许可参数 | — | 否 | — |

---

## 表 2：`docs/design/generic-structure/README.cn.md`

该稿自标"历史设计稿"，第 6 节记 2026-10-20 的全部裁定与 G1–G4。下表按那些裁定、需求 R1–R8 与第 7 节约束逐条记。

| 规定 | 现状 | 证据 | 差距 | 论文 | 规模 |
|---|---|---|---|---|---|
| 方案 A：值位置的 `match type`、`static for`、`static loop`、`x.[n]`、推导式、可变元数 `...ts` 与展开调用（第 4、6 节、R1–R2、R4–R6） | 已实现 | `src/stdlib/tree.cml:30-94` 用全部构造；`compile/src/gct/builder_expr.cpp`、`gir/builder_static.cpp`；写法已改为 `T { static for n, _ in fields T do … }` 与 `case struct | tuple` | 设计稿的 `{ static for … do n: e }` 拼写已被 `T {…}` 取代，文档注明"文中旧拼写以 5.5 为准" | 部分：03-design.tex:10 只提"type functions、when、static loop bounds"，未提 `match type`/`static for` | — |
| `tree_paths/tree_map/tree_reduce/tree_unzip` 做成库函数，删 `tree.cpp`（第 4、5 节第 1 期） | 部分实现 | `src/stdlib/tree.cml` 四函数已在；`src/compile/src/gir/tree.cpp`（原 236 行）缩为 97 行，仅留 `ckpt:tree_leaves`（`tree.cpp:36`） | `tree.cpp` 未删净；`tree_leaves` 因缺元组值展开留在 C++ | 否 | compile + ckpt |
| 叶子唯一定义（R3）：`isInternal`/字段遍历/路径只一处，供 `match type`、Tiles、nn 共用（3.5） | 已实现 | `kernel/include/camel/core/type/tree.h`；使用方 `ckpt/src/checkpoint.cpp`、`tiles/src/device.cpp`、`module.cpp`、`tree_transfer.cpp`、`transforms/transpose/*`、`gir/builder_static.cpp`、`builder_when.cpp`、`kernel/core/type/resolver.cpp` 全部引用 | 设计 1 节说的"五处各写一份"已消除；`T?` 内部元组、空结构体、根路径三种不一致是否都归一未逐处核 | 否 | — |
| 路径是运行期字符串、靠常量折叠；实例按类型共享（第 6 节） | 已实现 | `tree.cml:30-40` `here: string` 与 `dotted` | 无 | 否 | — |
| 带静态构造的泛型函数可省略返回类型，由实例化后函数体推出（第 6 节） | 已实现 | `tree.cml:49` `tree_map::<T, F>(t: T, ...ts)` 无返回类型 | 无 | 否 | — |
| 实例缓存键含 `with` 里函数值的身份（3.1.4、第 6 节） | 未核 | `builder_generics.cpp` grep 键名无命中 | 未读到键的构造 | 否 | compile |
| 含静态构造的实例自动内联进调用者（第 6 节、问题 7） | 未核 | `gir/*.cpp` grep 未得到对应判定 | 未读到 | 否 | compile |
| 实例化链诊断，链上 `n` 连成路径；`static error "…"`；深度上限可调且与宏循环同一套配置（3.1.4、第 6 节、7.11） | 部分实现 | 单层标签：`builder_generics.cpp:2570-2575`；全 src grep `static error` 无命中；上限为常量 `kMaxInstantiationDepth = 128`（`builder.h:1735`）与 `kMaxOpenInstancesOfOne`，诊断 `GenericInstantiationTooDeep`（`builder_generics.cpp:2544-2558`） | 缺整链与静态绑定、缺 `static error`、上限不可调 | 否 | compile + diagnostics |
| `save_tree/load_tree` 改逐叶内核：内核只认叶子、结构说明由展开生成、不在运行时读静态类型；`load_tree` 经 `ckpt_open` 一次校验（3.1.3、问题 11、5.5） | 未实现 | `ckpt/src/checkpoint.cpp:319` `snapshot(norm.type(0), …)`；全 src grep `ckpt_put/ckpt_open/ckpt_commit` 无命中；`ckpt.cml` 仅有 `has_ckpt_form`（`:24-40`）与 `save_tree` 声明 `#op('ckpt:save_tree')` | 内核仍遍历类型；设计的五个原生算子不存在；`checkpoint.cpp` 里 `snapshot` 的遍历逻辑未删 | 否 | ckpt（内核 + .cml），不动执行后端 |
| `tree_leaves` 做成库函数（3.1、5 节 `tree_flatten`） | 未实现 | `tree.cml:14-19` 头注释自述；`ckpt/module.cpp:24-47` 仍是类型导向算子 | 缺"元组值展开" | 否 | 前端 + compile |
| 用户自定义叶子：声明标签 `#leaf`（第二期，第 6 节） | 已实现 | `compile/src/gct/builder_expr.cpp:2003,2037`、`builder_type.cpp:972,989`、`gir/builder_static.cpp:587,633`、`gct/tree.cpp:983` 均处理 `#leaf` | `tree_map` 实际尊重 `#leaf` 的测试未核 | 否 | — |
| 类型位置使用同一套构造，`Device<T>` 改为类型函数（第 6 节、3.5、第 5 节第 2 期） | 部分实现 | `builder_type.cpp` 有 `#leaf`/`match type` 的类型位置处理；但 `Device<T>` 仍是 C++：`tiles/src/device.cpp:79-88` `mapLeaves` | `Device<T>` 的规范化未改写成库里的类型函数 | 否 | tiles + 类型系统 |
| 对类型变量的要求写在签名上：`when is_numeric::<T>()`（7.2） | 已实现 | `ckpt.cml:41-44,74` `when has_ckpt_form::<T>()`；`import { is_numeric, ElementOf } from types` | 无 | 是：03-design.tex:10 提到 `when` 条件 | — |
| G1 只有一门语言：类型层不另造 `infer`、条件类型 | 已实现（未发现另造构造） | `tree.cml` 值位置与类型位置同一写法 | — | 否 | — |
| G2（5.7）泛型函数体内重载：定义处词法查找 + 类型声明所在模块，不看调用者导入 | 未核 | — | 未读到查找规则的实现 | 否 | compile |
| G3（5.2）命名类型字段顺序属类型；无名结构体顺序也属类型 | 未核 | 只见 `kernel/core/type/text.cpp:799` `typeEquals` 入口，与 `compile` 中关于"另一字段顺序的拷贝是转换"的注释（`kernel/core/type/composite/struct.cpp:521-575`） | 无名结构体相等是否看顺序未核 | 否 | kernel |
| G4（5.8）泛型类型一律不变，`Array<int>` 不能当 `Array<int?>` | 未核 | — | — | 否 | kernel |
| 7.10 "更具体"必须是可判定全序，判定不了即歧义错误，不按注册顺序取第一个；`match type` 只按形状分支（审查 frontend-5） | 部分实现 | `compile/src/gir/builder_call.cpp:1774,1781` `rejectAmbiguousCall` 存在 | 是否还有"按 C++ 类与注册顺序"的残留路径未核 | 否 | compile |
| 7.8 效应随回调穿过泛型，按叶子顺序发生，回调效应分类进实例键 | 未核 | — | — | 否 | compile |
| 7.9 实例键是稳定标识并能写入 `.cmc`；`camel inspect` 报告实例数量与大小 | 未实现 | `.cmc` 无；inspect 的实例报告未核 | 依赖图存储 | 否 | graph-store + CLI |
| 7.6 编译期值的封闭集合（类型、整数、字符串、布尔、enum 成员、函数、元组） | 未核 | `tree.cml` 用 `constas j: string`（`:90`） | 集合是否封闭未核 | 否 | — |
| 7.12 语言服务器对泛型函数体做不依赖类型变量的检查；悬停显示实例类型；调试器显示静态绑定 | 未核 | — | — | 否 | tools |
| R8 展开后的图只有逐叶普通节点，没有"类型/字段表"值；每叶子按自己类型实例化回调 | 已实现（`tree_map` 展开为访问与 FILL） | `tree.cml:9-12` 头注释；构造 `T {…}` | 无 | 否 | — |
| R7 空树（`{}`、`()`）正常工作 | 未核 | — | — | 否 | — |

---

## 仍未决的规定（两份文档里标为待定/待问的）

op-semantics：
- 14.4 待问 1：随机数生成器算外部效应还是程序内部状态（决定调度器能否让抽样与输出交换次序）。
- 6.9 / 14 第 2 条：Tiles 容差测试改逐位比较的时点（等于上面"未核"一行）。
- 10.5：`tx.keep` 与提交时两级校验，文档自述"没有做"，未标期限。
- 11.6：收集槽的源码语法尚未定义。
- 9.2：定义图"在装载时建出"与"首次被问到时建出"的最终选择（14.4 待问 3）。
- 12 / 第 9 节开头：gather/scatter 算子的声明何时做（数据结构已在）。
- 许可位数目：实现已有 10 位（含 `nondeterministic`、`refine_accuracy`），本稿从未裁定这两项（设计 Q1 只讲五项加子项）。

generic-structure：
- 7.1 之外的 TypeScript 式"两门语言"风险由 G1 已定；`typeof`、`keyof`、`&`、`\`（设计原则第 15 节）仍不在本稿决定。
- 7.12 工具跟上的具体验收标准没有写。
- 枚举变体上的 `fields`（3.5 "将来要对每个变体展开"）与"数组作内部节点（T1）"：只写了方向，未定。
- 将来的 `json::encode`、`decode_as::<T>`、逐字段 `==`/`print`（第 4 节）、`Device<T>` 类型层版本（第 5 节第 3 期）：未排期。

---

# 审计片 7：indexed-computation 与 arrays-memory

范围：`docs/design/indexed-computation/README.md`、`docs/design/arrays-memory/README.cn.md`、`docs/design/arrays-memory/plan.cn.md`。代码树 `audit-tree`（HEAD 91b8cfe146），路径均相对它。设计文档里的 `lib/…`、`modules/…` 现在是 `src/stdlib/…`、`src/kernel/…`，只是路径漂移，下面不逐条记。论文列：`Camel-Archive/CC2027/paper`、`ECOOP2027/paper` 的 grep 结果（DLPack、引用计数、数据块、Domain/IndexMap、schedule/resource graph、tabulate 等在两稿正文都无命中；仅 ECOOP `relatedwork.tex:69` 在讲 Futhark 时提到原地更新，`motivation.tex` 有 `f32[?, ?]` 写法）。

## 本组最要紧的差距

按严重度（与规定相反、未实现且被文档定为"保证"、文档自己与代码/原则矛盾）：

1. **原地更新的"保证"只覆盖 `sort` 家族、`append`、`set_index`**（README 4.3、4.3.1；plan P6）。`extend`、`concat`、`filter`、`unique`、张量逐元素算子都没有原地形式；没有"每个返回数组的算子要么有原地形式要么列例外"的结构测试，也没有分配计数用例。设计原则 10.5 把它写成对所有后端的性能保证。证据：`src/stdlib/std/builtin/executors/builtin.cpp:914-920`（只注册 `set_index`、`append_arr`）、`src/stdlib/std/builtin/operators/array.cpp:431`（sort 家族）；`grep -rn "_in_place\|inPlace" src/stdlib/tensor` 无输出；`extend_in_place|concat_in_place|filter_in_place|unique_in_place` 全仓无命中。
2. **第一维语义（P5）未做**：`map/filter/foreach/reduce` 仍声明在 `T[]` 上，没有 `rowView/rowCopy/appendRow`，没有 `hof_multidim` 用例与计划。README 8.3 说"现有数组算子对多维数组的含义（按第一维）需要核对"。证据：`src/stdlib/prelude.cml:1337-1355`（`map::<T,U>(xs: T[])` 等，注释自称"the rank-n meaning is P5"）；`grep -rn "rowView\|rowCopy\|appendRow" src` 为 0；`test/cases/compile/hof_multidim` 不存在。`argsort` 也只有 rank 1 的各元素类型重载（`src/stdlib/array.cml:333-347`）。
3. **README 与原则、计划、代码三方矛盾：`Tensor` 别名**。README 2.1、8.2 说 `Tensor` 保留为别名、`tensor` 模块不改名；原则 5.4、plan 5.1a 与代码都是"`Tensor` 名字已删除，写它是未知名字"。证据：`test/cases/compile/array_alias/bare_tensor.cml:1-5`、`docs/language/03_data_model.md:31`；`grep -rn "Tensor<" test/cases` 为 0。这是文档过期，代码按原则走；须改 README。
4. **编译期规划第 1 层与 README 描述不是一回事**（README 4、4.1）。README 要求"在执行计划里记录某节点执行后释放哪些数据块、数据块复用"和"峰值内存估计 `camel inspect --memory`"；代码实现的是原则 10.5 的另一种说法：所有计数值靠"最后一次使用处归还引用"（`refGiveBackAt`/`refHoldsAt`），没有数据块复用规划，没有 `--memory`。证据：`src/kernel/include/camel/runtime/exec_plan.h:302-400`；`docs/cli.md:662-680` 的 inspect 选项里只有 `--copies`、`--reuse`，无 `--memory`；`grep -rn "peakMemory" src` 只在 profiler 统计里。
5. **跨函数的"消费/借用"推断未实现**（README 4.3.1 表第一行，参照 Lean 4）。`storage_reuse` 只在单个图内证明，函数边界交给计数（`ByArrayCount`）。证据：`src/kernel/include/camel/runtime/exec_plan.h:178-190`；`src/kernel/runtime/storage_reuse.cpp` 全文无 borrow/consume。
6. **稀疏、量化的标准库样板未实现**（README 3.4 第 4 点、9 第 7 步）。`grep -rniE "Csr|row_ptr|quantiz|zero_point" src/stdlib --include=*.cml` 只命中 `rulesets/int8.cml`，无 CSR 类型。
7. **plan P1 缺口 1、2 未补**：没有"外部释放回调恰好一次""外部块永不原地写"的自检或用例；`block_selftest.cpp`（147 行）不含 `adoptExternal`；`test/cases/feat/mm/` 无 `external_block.cml`、`block_pressure.cml`。第 3 条（大数组循环峰值有界）由 `gc_block_churn.cml` 覆盖。
8. **plan P7 未做**：`test/tools/perfbaseline/baseline.py` 的 `PROGRAMS` 无 `tensor.*`，`test/cases/perf/tensor/` 不存在，`docs/performance/graph-store-baseline.md` 无"改造前后"一节。README 第 7 节"每一步重构后重跑性能基线"的第四条红线因此没有张量程序的读数。
9. **indexed-computation：整套 Domain/IndexMap/tabulate/reindex/scatter_reduce/contract/random_at、数值策略 `source/reproducible/relaxed`、调度图、资源图全部不存在**（文档自述为 proposed）。现有的只是 Tiles 的一个小子集和 `op-semantics` 的 `index_semantics.h`（另一套 Domain 概念）。论文两稿均未陈述，所以不属"论文陈述了、实现不符"。
10. **README 的示例与当前类型集不符**：`u8[h, w, 3]`（2.1）——`u8` 不是类型（`src/stdlib/std/cpp/cpp_types.cpp:423` 注释："the language spells a byte sequence `Bytes` and never `u8[]`"）；对 `T[3]` 追加"是编译错误"（2.1）——未见强制，见表。

## 表 1：docs/design/arrays-memory/README.cn.md

| # | 规定 | 现状 | 证据 | 差距 | 论文 | 规模 |
|---|---|---|---|---|---|---|
| A1 | 2.1 只有一种多维数组类型 `T[维度...]`，`int[]` 与 `int[?]` 相同，`int[][]` 是数组的数组 | 已实现 | `src/kernel/include/camel/core/type/composite/array.h:85-100`（`T[]` 与 `T[?]` 同一对象）；`test/cases/compile/array_shape/nested.cml` | 无 | 否（`motivation.tex` 用 `f32[?, ?]`） | — |
| A2 | 2.1 `Tensor` 保留为别名，长写法 `Tensor<f32,[n,m]>` 去掉 `const` | 与规定相反（README 过期；代码按原则 5.4 删了名字） | `test/cases/compile/array_alias/bare_tensor.cml:1-5`；`docs/language/03_data_model.md:31`；`grep -rn "Tensor<" test/cases` 为 0 | 改 README 2.1、8.2；非代码缺陷 | 否 | 仅文档 |
| A3 | 2.1 值语义：数组不可变，只有一个引用时原地进行 | 部分实现 | 原地仅 `set_index`/`append`/`sort`：`src/stdlib/std/builtin/executors/builtin.cpp:914-920`、`operators/array.cpp:431` | 其余算子不原地（见 A21） | 否 | 见 A21 |
| A4 | 2.1 追加只用于 `T[]`；对 `T[3]` 追加是编译错误 | 部分实现（未见强制） | `append::<T>(xs: T[])`（`src/stdlib/prelude.cml:1320`），`ArrayType::assignableFrom` 对未知维度接受任意大小（`src/kernel/core/type/composite/array.cpp:673-678`）；`grep -rn append test/cases/compile/array_shape` 无用例。只读代码判断，未运行 | 对定长数组 `append` 应报错，现可通过类型检查（运行效果未核） | 否 | 一处检查 + 用例 |
| A5 | 2.1 示例 `u8[h, w, 3]` | 与规定相反（示例不成立） | `u8` 不是核心类型：`src/kernel/core/type/base.cpp:60-145` 无 u8；`src/stdlib/std/cpp/cpp_types.cpp:423` | 改示例（用 `i32[...]`/`Bytes`） | 否 | 仅文档 |
| A6 | 2.2 形参类型里第一次出现且非已有名字的维度名自动绑定（取代 `constas`），已有名字是引用 | 已实现 | `src/compile/src/gct/builder_type.cpp:403-418`、`builder.h:193-200`（`dimBindAllowed_`）；`grep collectDimensionNames` 为 0；`test/cases/compile/array_shape/binding.cml` | 无 | 否 | — |
| A7 | 2.2 只出现一次的维度名给出警告，提示写 `?` | 已实现 | `builder_type.cpp:795`（`DimensionNameUsedOnce`），`messages/semantic.cpp:2073` | 无 | 否 | — |
| A8 | 2.2 只出现在返回类型里的名字是错误 | 已实现 | `builder_type.cpp:1365,1416,1449`（`DimensionNameNotBound`）；`test/cases/compile/array_shape/err_unbound.cml`、`err_return_shape.cml` | 无 | 否 | — |
| A9 | 2.2 `?` 任意大小，调用处运行时检查（与 `as` 同） | 已实现 | `array.h:109`；`test/cases/compile/array_alias/as_shape_check.cml` | 无 | 否 | — |
| A10 | 2.2 `...s` 任意维数，与泛型可变元数同记号；`...` 只能在最后、至多一次 | 已实现（拼写：prelude 用 `T[...]`；类型头注释写 `T[..]`/`..rest`） | `src/stdlib/array.cml:80`（`T[...]`）；`DimensionAfterAnyRank`（`builder_type.cpp:274`）；`err_pack_not_last.cml`、`err_pack_twice.cml` | 注释里 `..rest` 与文档 `...s` 拼写不一致，需核对哪一种是定稿（原则 5.4 写 `...s`） | 否 | 注释 |
| A11 | 2.2 线性运算 `f32[n+1]`、`f32[2*n]` 相等可判定，其余结果为未知 | 已实现且超出（原则 5.4 已扩为整数表达式与纯函数调用折叠） | `builder_type.cpp:1328,1455`；`test/cases/compile/extents/computed_call.cml`、`conv2d_shape.cml` | README 该条比原则 5.4 窄，应同步 | 否 | 仅文档 |
| A12 | 2.2 维度名只活在类型里，不与运行时变量同名；函数体取大小用 `shape(x)[0]` | 部分实现（未核名字冲突的检查） | `test/cases/compile/array_shape/err_dimension_name_nested_body.cml`、`err_dimension_name_other_body.cml` 说明有诊断；同名运行时变量未单独核 | 未核 | 否 | — |
| A13 | 2.2 元素类型可以是类型变量：`T[n, m]` | 已实现 | `src/stdlib/rulesets/jvp.cml:1261`（`xs: T[...]`）、`src/stdlib/array.cml:73` | 无 | 否 | — |
| A14 | 2.3 核心只管类型、形状、下标、切片；逐元素/矩阵乘/归约/卷积是库函数，事实在算子标准标签上（原则 6.6） | 已实现 | `src/stdlib/tensor/ops/*`；`src/kernel/include/camel/core/index_semantics.h:1-30` | 无 | 否 | — |
| A15 | 2.4 数值元素类型含整数、`f32`、`f64`、`f16`、`bf16`、复数；fp8/int4 按需加入 | 已实现（fp8、int4 属"按需"，未加） | `src/kernel/core/type/base.cpp:60-145`（i32/f32/bool/c64/c128/bf16/f16） | 无（按需项不算缺口） | 否 | — |
| A16 | 2.4 结构体/元组仅字段全为纯数据时是纯数据；`T?`、`T!`、变量单元不是 | 已实现 | `src/kernel/include/camel/core/type/pure.h:7-19`；`src/kernel/core/type/pure.cpp:111,201` | 无 | 否 | — |
| A17 | 3.1 纯数据元素用紧凑连续数据块，其他类型用槽位数组；红线：数据块里不放引用 | 已实现 | `array.h:33-36`（`ArrayStorage`、`arrayStorageFor`）；`pure.cpp:201` | 无 | 否 | — |
| A18 | 3.1 结构体数组没有逐元素 `Struct` 对象，按 `pureDataLayout()` 排字段，填充字节写前清零，紧凑比较可 `memcmp` | 已实现（比较是否用 `memcmp` 未核） | `pure.cpp:150`；`grep -rn pureDataLayout src` 34 处 | 填充清零、`memcmp` 路径未核 | 否 | — |
| A19 | 3.2 数据块对象 `mm::Block`：指针、字节长度、设备、所有者、计数、释放方式；不在可移动堆里；<256 字节内联 | 已实现（设备字段未核） | `src/kernel/include/camel/core/mm/block.h:44-48,126`（`kInlineBlockBytes=256`、`refCount_` 原子）；`src/kernel/core/mm/block.cpp` | Block 的"设备"字段未核 | 否 | — |
| A20 | 3.2 DLPack 只导出元素是数值标量的数组，结构体数组留给 Arrow | 已实现（Arrow 一项未做，README 自己说"留给"） | `src/kernel/core/array/dlpack.cpp`；`grep -rniE arrow src` 未查 | Arrow 交换无 | 否 | — |
| A21 | 3.2/4.3 `Bytes` 用数据块；Python `bytes` 以外部块借用缓冲区，不拷贝 | 已实现 | `src/stdlib/python/operators.cpp:110`（"a block that borrows a Python bytes object's buffer"） | 无 | 否 | — |
| A22 | 3.2 布局只到步长为止；分块、对齐、填充、交错由调度/后端决定，不进语义 | 已实现（无反例） | `array.h` 无布局字段；`grep` 未见相反实现 | 无 | 否 | — |
| A23 | 3.3 `Device<T>` 表示值在设备上；设备数组是设备内存中的数据块 | 部分实现（Tiles 内的驻留值，未核是否同一 Block） | `src/stdlib/tiles/signatures/tiles.cml:9-24`（`Device<...>`）；`src/stdlib/tiles/src/cuda.cpp:146-147` 用池化租约，非 `mm::Block` | 设备数据块与 `mm::Block` 的统一未核 | 否 | Tiles |
| A24 | 3.4 稀疏/量化/分布式/表格由库定义为命名类型；标准库先给稀疏与量化样板 | 未实现 | `grep -rniE "Csr\|row_ptr\|quantiz\|zero_point" src/stdlib --include=*.cml` 仅 `rulesets/int8.cml` | 无 CSR/量化样板 | 否 | 新增库两个 |
| A25 | 4 三层内存管理，互不重叠；各层只是实现方式 | 部分实现 | 第 3 层分代 GC、第 2 层数据块计数在；第 1 层见 A26 | 第 1 层与 README 描述不同 | 否 | — |
| A26 | 4.1 第 1 层：执行计划记录"某节点后释放哪些数据块"及数据块复用；峰值内存估计 `camel inspect --memory` | 部分实现（有最后一次使用的归还引用，无数据块复用规划、无 `--memory`） | `src/kernel/include/camel/runtime/exec_plan.h:302-400`；`docs/cli.md:662-680` 无 `--memory`；`grep -rn "peakMemory" src` 仅 profiler | 缺数据块复用与峰值估计；README 与原则 10.5（"靠计数释放"）口径不同，须统一 | 否 | 内存规划遍 + inspect 选项 |
| A27 | 4.1 不含纯数据数组的程序（如 fib）不插入任何释放动作 | 未核 | 未跑 `--gir` 对 fib 核对 `refGiveBackAt` 是否全空 | 未核 | 否 | — |
| A28 | 4.2 只有数据块带计数；并行执行用原子操作；数据块是叶子计数必归零 | 已实现 | `block.h:126`（`std::atomic<size_t> refCount_`）；`src/stdlib/std/prl/taskflow.cpp:2615`（并行路径调 `applyRefEntriesForNode`） | 无 | 否 | — |
| A29 | 4.3 计数为 1 时"返回新值"的数组操作（追加、按下标更新、逐元素写回等）原地进行，是保证 | 部分实现 | 见 A3；`extend/concat/filter/unique/逐元素` 无原地形式（`grep` 见"最要紧"第 1 条） | 保证只对三类成立 | 否（ECOOP `relatedwork.tex:69` 只在对比 Futhark 处提） | 约 7 类算子 + 注册面 |
| A30 | 4.3.1 一条规则：旧值之后无别的观察者就原地；由编译期规划、引用计数二选一证明，都证明不了就拷贝 | 已实现（单图内） | `exec_plan.h:178-190`（`Input/ByArrayCount/Copy`）；`src/kernel/runtime/storage_reuse.cpp` | 无 | 否 | — |
| A31 | 4.3.1 跨函数按参数推断"消费/借用" | 未实现 | `storage_reuse.cpp` 全文无 borrow/consume | 缺 | 否 | 内存规划，涉及调用约定 |
| A32 | 4.3.1 有其他只读使用者时内存规划把它们排在更新之前（加顺序边），排不开就拷贝 | 未核 | 未找到顺序边的加边代码；`storage_reuse.cpp` 只给出三种判决 | 未核是否加边 | 否 | — |
| A33 | 4.3.1 原地与否只在优化之后的内存规划阶段决定，写进执行计划，后端照计划执行 | 已实现 | `exec_plan.h:289-293`；`src/stdlib/std/exec/exec_plan.cpp:2281`（`storageReuseOf`） | 无 | 否 | — |
| A34 | 4.3.1 `std::profile` 报告每处拷贝及原因 | 部分实现（`camel inspect --copies` 打印每个更新节点的判决；`std::profile` 本身未见） | `docs/cli.md:675`；`src/stdlib/std/profile/profile.cpp` 无 copy 相关词 | 在 profile 里没有；原因（哪个观察者）粒度未核 | 否 | 小 |
| A35 | 4.3.1 逐项核对冲突清单（视图共用数据块、prl 读写先后、GC 移动、fvm/jit 槽位复用、GPU 驻留、闭包捕获、`tee`、`#macro` 静态区） | 未核 | 没有逐项的"证明不冲突或给规则"的记录；只见 `canWriteInPlace` 的条件 | 未核每项结论 | 否 | — |
| A36 | 4.4 现有分代 GC 不变；图与快照也由它管 | 已实现 | `src/kernel/core/mm/gen.cpp`；原则 10.5 已改为图空间标记清除不压缩（README 4.4 的"图由它管"措辞已过期） | README 措辞同步 | 否 | 仅文档 |
| A37 | 5 后端：nvm 照执行计划释放；fvm 编译字节码时在最后一次使用处插入释放；jit 同 fvm 且补栈映射；prl 原子计数；macro 同 nvm；cpp `std::move`+引用计数 | 部分实现（nvm/fvm/prl 走同一个 `applyRefEntriesForNode`；jit 经 trampoline；jit 栈映射仍缺；cpp 未核） | `src/stdlib/std/fvm/compile.cpp:761`、`src/stdlib/std/prl/taskflow.cpp:2615`、`src/stdlib/std/fvm/jit/runtime/trampoline.cpp`；`src/stdlib/std/fvm/jit/backend/x64/x64_backend.cpp:403`（"Frameless code has no stack maps"）；`src/stdlib/std/cpp/function_emitter.cpp:105-122`（`std::move`） | jit 栈映射未补；cpp 的数据块引用计数未核 | 否 | jit |
| A38 | 5 Tiles（GPU）显存按计划分配释放，内存池作底层分配器，显存块带计数 | 部分实现 | `src/stdlib/tiles/src/cuda_pool.cpp`、`cuda.cpp:146-147,483`（池化租约、共享） | 与计划对应关系未核 | 否 | Tiles |
| A39 | 6.1 Python 数组经 DLPack 零拷贝进出；外部块计数归零调释放回调 | 已实现 | `src/bindings/python/module.cpp:6,19-22`；`block.cpp`/`dlpack.cpp` 外部块；`test/cases/feat/mm/dlpack_complex.py` | 无 | 否 | — |
| A40 | 6.2 Python 持有的 Camel 值登记为回收根；跨语言环第一期不回收（文档写明） | 未核 | 未读 `bindings/python` 的根登记代码 | 未核 | 否 | — |
| A41 | 6.3 工作线程调 Python 前取 GIL；释放回调统一入队，由持有 GIL 的线程集中执行 | 部分实现（释放进延迟队列、Python 释放回调恢复 GIL；是否"集中由持有 GIL 的线程执行"未核） | `src/kernel/core/mm/deferred.cpp:33`；`src/kernel/core/rtdata/foreign.cpp:70,127,445`；`src/stdlib/python/operators.cpp:111` | 未核队列的执行线程 | 否 | — |
| A42 | 6.4 原生模块不得跨调用保存指向 Camel 对象的裸指针，长期持有要加数据块计数 | 部分实现（原则 10.5 的契约，靠 `check-module` 担保；未核 `check-module` 当前是否覆盖此条） | 原则 10.5 第 3 条；未读 `check-module` 源码 | 未核强制机制 | 否 | — |
| A43 | 7 红线"计数为 1 时原地更新"的强制机制：对每种返回新值的数组操作，用分配计数断言不复制 | 未实现 | `test/cases/feat/mm/` 无 `dyn_in_place`；`grep -rn "mem::blocks" test/cases` 的 11 个文件里只有 `linear/byref/path_assigned_allocs.cml` 这一类，覆盖路径赋值，不是每种算子 | 缺逐算子分配计数测试 | 否 | 与 P6 同批 |
| A44 | 7 红线"小型逻辑计算不因新内存管理变慢"：每步重构后重跑 `graph-store-baseline` 脚本 | 部分实现 | `test/tools/perfbaseline/{ab.py,baseline.py}` 在；`PROGRAMS` 含 `fib.deep` 等；缺张量项、缺改造前后表 | 无张量读数 | 否 | 见 P7 |
| A45 | 8 第 5 点：形状未知（`?`）时第 1 层规划退化为第 2 层，峰值估计给上界或"未知" | 未核（峰值估计本身未做，见 A26） | — | 随 A26 | 否 | — |
| A46 | 8 第 4 点：复数是核心类型 `c64`/`c128`，紧凑存储，虚数字面量后缀 `i` | 已实现（后缀 `i` 的词法仅见文件名，未核语法） | `src/kernel/core/type/base.cpp:86-88`；`src/parse/src/syntax/lexer.cpp`、`parse/src/ast/builder_expr.cpp` 有 imaginary 相关；`test/cases/feat/mm/complex.cml` | 后缀 `i` 未核 | 否 | — |

## 表 2：docs/design/arrays-memory/plan.cn.md

文档状态行写"计划，待协调者批复"。P1–P7 按"计划步骤是否已做"核，其余按文件内规定核。

| # | 规定 | 现状 | 证据 | 差距 | 论文 | 规模 |
|---|---|---|---|---|---|---|
| B1 | 0/P1 块内自检补三条：外部释放回调恰好一次、外部块永不原地写、大数组循环峰值有界 | 部分实现（第 3 条有，1、2 无） | `src/kernel/core/array/block_selftest.cpp`（147 行，无 `adoptExternal`）；`test/cases/feat/mm/gc/gc_block_churn.cml:1-8`；`test/cases/feat/mm/` 无 `external_block.cml`、`block_pressure.cml` | 缺两个证明 | 否 | 测试 + 自检，不改机制 |
| B2 | 1.1 `Block` 字段与行为：256 字节内联、64 字节对齐、原子计数、外部块释放回调、`releaseFromFinalizer` 推迟释放、`std::mem::blocks()` | 已实现 | `block.h:44-48,126`；`block.cpp`；`grep releaseFromFinalizer` 8 处；`test/cases/feat/mm/mem_blocks.cml` | 无 | 否 | — |
| B3 | 1.1 块字节计入 GC 压力（`oldBytesHeldUnlocked` 等） | 未核函数名；行为有测试 | `src/kernel/core/mm/gen.cpp`（未逐名读）；`gc_block_pacing.cml`、`gc_block_churn.cml` | 函数名未核 | 否 | — |
| B4 | P2 `ArrayType` 带维度、驻留键含形状、`T[]` 与 `T[?]` 同一对象、名字不进 `equals`、`unify`/`widened` | 已实现（形态与计划不同：用 `anyRank_` 与 `rankZeroType`，无 `numericUnknown_`） | `array.h:85-232`（`extents_/anyRank_/packName_`）；`src/kernel/core/type/composite/array.cpp:645+`；`src/kernel/include/camel/core/type/intern.h:207`（`internExtents`）；自检 `src/kernel/core/type/array_type_selftest.cpp`、`test/plans/feat/compile/type_array.plan.toml:13` | 计划的数据结构已被"秩 0 即元素"的新规则取代，计划文本过期 | 否 | — |
| B5 | P2 `Type` 上移四个虚函数 `extentForms/packName/withExtentValues/applyArguments` | 已实现 | `src/kernel/include/camel/core/type/base.h:182,334`；`array.h:212-216` | 无 | 否 | — |
| B6 | P3 `T[维度...]` 语法、AST `DimGroup`、绑定、诊断 `DimensionNameUsedOnce`/`DimensionAfterAnyRank`、删 `collectDimensionNames`、形状位置的 `constas` 变语法错误 | 已实现 | `src/parse/include/camel/parse/ast/type.h:139-144`（`dims_` 为 `DimGroup` 向量）；`builder_type.cpp:274,795,1411`；`grep collectDimensionNames` 为 0；`test/cases/compile/array_shape/err_const_shape.cml` | 无 | 否 | — |
| B7 | P3 保留 `ConstAsLoad` 与 `constas` 关键字于非形状位置 | 已实现（符合"留给后续"） | `src/parse/include/camel/parse/ast/data.h:38,577`；`builder_expr.cpp:697`（`ConstasNotAllowed`） | 无 | 否 | — |
| B8 | 4.5 `prelude.cml`：`map/filter/foreach/reduce` 签名改 `T[...]`，`len` 改 `T[...]`；`array.cml` 的 sort 家族改 `T[...]` | 未实现（`map/filter/foreach/reduce` 仍是 `T[]`；`len` 用泛型 `when is_array`） | `src/stdlib/prelude.cml:911,1337-1355`；`src/stdlib/array.cml:333-347`（`argsort(keys: int[])` 等） | 签名未改，rank≥2 实参的行为未定义 | 否 | prelude + array.cml 签名 |
| B9 | P4 删除 `TensorType`、`asTensorType`、`normalizeTensorDType`、`printTensor`、`kUnknownDim`、`numericUnknown`、`registerContentComparableType`、`idx_take` 副本、`tensor:slice`、`tensor_f32_*` 规则族 | 已实现（`idx_take` 在核心保留一份属设计） | `grep` 在 `src/` `test/cases` `test/plans`：`asTensorType`、`normalizeTensorDType`、`printTensor`、`numericUnknown`、`collectDimensionNames`、`registerContentComparableType`、`tensor:slice`、`tensor_f32_`、`tensor_i64_`、`TensorElementTypeRequired` 均 0；`kUnknownDim` 只在 `src/stdlib/tensor/type.h:33` 的注释；`\bTensorType\b` 4 处，其中 3 处是 ONNX 协议字段名，1 处是 `src/stdlib/tiles/src/compiler.cpp:255` 的注释 | 无 | 否 | — |
| B10 | P4/5.4 打印统一：删 `tensor(...)` 打印，全走 `Array::print` | 已实现 | `grep -rn "tensor(" test/plans --include=*.toml` 12 处，均为 `expect_output_not_contains`（如 `test/plans/feat/compile/entry_args.plan.toml:654`） | 无 | 否 | — |
| B11 | P4 `Tensor` 写在签名里是编译错误（未知名字）；标准库用 `func op::<T>(x: T[...]) when …` | 已实现 | `test/cases/compile/array_alias/bare_tensor.cml`；`test/plans/feat/compile/array_alias.plan.toml:18` | 无 | 否 | — |
| B12 | 5.2 元素类型精确（`Tensor<float>` 就是 f64）；conv/bn 等 f32-only 内核在推断处声明只支持 f32、遇 f64 报运行时故障 | 部分实现（精确类型已落；conv/bn 的 f32-only 声明未核） | `src/stdlib/tensor/kernels/conv.cpp`（未逐行核）；`grep normalizeTensorDType` 为 0 | 未核 conv/bn 对 f64 的拒绝 | 否 | 小 |
| B13 | 5.5 入口参数与 `.npy`：加载器注册在 `TypeCode::Array` 上，先判数值数组与秩已知，不是就返回"不接" | 部分实现（未读 `entry_args.cpp` 的谓词） | 测试在：`test/plans/feat/compile/entry_args.plan.toml:648-679`；加载器代码未核 | 未核"能拒接"谓词 | 否 | — |
| B14 | P5 第一维语义表：`map/filter/foreach/reduce/sort/argsort/len` 对 rank≥2 按第一维；`append/extend/concat` 对 rank≥2 类型错误 | 未实现 | `grep -rn "rowView\|rowCopy\|appendRow\|mapRows" src` 为 0；`test/cases/compile/hof_multidim` 不存在；`prelude.cml:1337-1355` 注释"the rank-n meaning is P5" | 整步未做；四个调度器的 `map_arr` 循环未改 | 否 | `array.h/.cpp`、`globals.cpp`、`higher_order.cpp`、三个调度器、`array.cpp`、用例；动 nvm/fvm/jit/prl 全部执行后端 |
| B15 | 6.2 行视图是一等数组值（独立 `Array` + 块引用）；每次 `rowView` 一个小 GC 对象 | 部分实现（已有 `Array::firstDimensionElement` 给 `for` 与 `t[i]` 用） | `src/kernel/core/rtdata/array.cpp:139-148`；`src/stdlib/std/builtin/operators/struct.cpp:695-747` | 高阶算子没用上；名字与计划不同 | 否 | 并入 B14 |
| B16 | P6 判据：编译器证明旧值不可观察（`inPlaceRebindingOf`、`ExecPlan::storageReuseOf` 三态）+ `canWriteInPlace`（紧凑、自有块、计数 1、偏移 0、非视图、外部块永不原地）+ 算子语义允许 | 已实现（机制） | `exec_plan.h:178-190,293-298`；`src/compile/src/gir/builder_call.cpp:1558`；`src/kernel/runtime/operator_reuse.cpp`、`storage_reuse.cpp` | 无 | 否 | — |
| B17 | 7.3 原地算子分类：`extend/concat/filter/unique` 是；张量逐元素一元/二元（结果类型等于操作数 0）是；其余"否"附理由 | 部分实现（`append/sort/set_index` 是；其余"是"项未做） | `builtin.cpp:914-920`；`array.cpp:431`；`grep "_in_place" src/stdlib/tensor` 空；`grep "extend_in_place\|concat_in_place\|filter_in_place\|unique_in_place" src` 空 | 缺 `extend/concat/filter/unique` 与逐元素算子 | 否 | `struct.cpp`、`tensor` 注册循环、`builtin.cpp` |
| B18 | 7.5 分配计数用例 `test/cases/feat/mm/dyn_in_place/*` 与计划 | 未实现 | 目录与 `dyn_in_place.plan.toml` 均不存在；`test/plans/feat/mm/` 只有 `blocks`、`mem_blocks` | 缺 | 否 | 用例十余个 |
| B19 | 7.6 结构测试：算子表里每个返回数组的算子，要么有原地形式要么在例外清单里 | 未实现 | `grep -rniE "exception list\|例外清单" src/kernel src/stdlib/std/builtin/executors` 无；`operator_table_selftest.cpp` 不存在 | 缺 | 否 | `operator_table.cpp` 自检 + 清单 |
| B20 | 5.1a/11.4 "不留半转换"检查清单：`grep TensorType` 空、`asTensorType` 等空、形状位置无 `constas`、`T[]` 打印同今、每个返回数组的算子有原地形式或例外 | 部分实现（前三条成立，最后一条不成立） | 见 B9、B6、B19 | 最后一条依赖 P6 | 否 | — |
| B21 | P7 `tensor.elementwise/matmul/reduce/alloc/hof` 五个基线程序，登记进 `baseline.py` 与 `graph-store-baseline.md` | 未实现 | `test/tools/perfbaseline/baseline.py:79-91`（`PROGRAMS` 仅 `fib.deep/alloc_small/map_chain`…）；`test/cases/perf/tensor/` 不存在；`docs/performance/graph-store-baseline.md` 无"改造前后" | 整步未做 | 否 | 测量 + 文档，不改被测代码 |
| B22 | 8.3/8.4 A/B 交错测量与通过标准（红线程序 B/A ≤ max(1.03, 1+噪声底)、峰值 ≤ ×1.03；P4 后的中间检查） | 未核 | `ab.py` 在；未见"P4 后中间检查"的读数记录 | 无读数 | 否 | — |
| B23 | 10.4 明确不破坏：`T[]` 含义与打印、`int[][]` 嵌套、256 字节内联、`std::cpp` 的多维拒绝、`constas` 非形状位置 | 部分实现（`std::cpp` 多维拒绝未核；其余成立） | `array.h:85-100`；`block.h:44`；`ConstAsLoad` 仍在；未读 `std::cpp` 拒绝多维处 | 未核 `std::cpp` | 否 | — |
| B24 | 12 Q1–Q10 的建议选择（空包折叠、裸 `...` 允许、map 按行、sort 字典序、同秩加宽、Q6 标记、Q8 不支持秩 0 等） | 与规定相反（Q8）；其余部分实现 | 原则 5.4 与代码已定"秩 0 就是元素本身、`T[...]` 含秩 0"（`array.h:142-151`），与 Q8"不支持秩 0"相反；`var` 同秩加宽已落（`test/cases/compile/array_alias/var_widening.cml`）；`map` 按行（Q3）与 sort 字典序（Q4）随 B14 未做 | 计划里的问答已被后来的裁定取代，文档未标 | 否 | 仅文档 |
| B25 | 13 文件清单中"新增"项：`array_shape.plan.toml`、`array_alias.plan.toml`、`hof_multidim.plan.toml`、`dyn_in_place.plan.toml`、`external_block.plan.toml`、`test/cases/perf/tensor/*`、`array_type_selftest.cpp` | 部分实现 | 在：`test/plans/feat/compile/array_shape/`、`array_alias.plan.toml`、`src/kernel/core/type/array_type_selftest.cpp`；不在：`hof_multidim`、`dyn_in_place`、`external_block`、`perf/tensor` | 四项缺 | 否 | 同 B1/B14/B18/B21 |

## 表 3：docs/design/indexed-computation/README.md

文件自述"Status: proposed target architecture, not a semantic rule"，全文是提议。下面只记其中"是什么/必须怎样/不许怎样"的承诺，逐条对到代码；凡文中标"proposed"的 API 拼写不单列。

| # | 规定 | 现状 | 证据 | 差距 | 论文 | 规模 |
|---|---|---|---|---|---|---|
| C1 | 1 三种协作表示：计算图、调度图、资源图，同一编译体系内 | 部分实现（计算图有；调度图只有 Tiles 内的一小段；资源图无） | `src/stdlib/tiles/src/schedule.cpp:4`（"Checked tensor schedules … for one ordered stream"）；无资源图类型（`grep -rn "resource graph" src` 空） | 调度图、资源图未建 | 否 | 新增模块，动 Tiles/新后端 |
| C2 | 2 函数是子图；节点不得直接引用另一图的节点；跨图值走端口与捕获 | 已实现 | `src/kernel/include/camel/runtime/node_kind.h`（`Port`、`Func`、`Call`）；原则第 3 节 | 无 | 否 | — |
| C3 | 2 `with` 参数是上下文参数，不是类型/静态参数；类型计算不是宏执行；命名维度不要求每个形状一个函数实例 | 已实现 | `array.h:94-99`（"命名维度不产生新的实例"在原则 5.4）；`builder_type.cpp:403+` | 无 | 否 | — |
| C4 | 2 `LOOP` 已按状态表达式设计，"当前运行时节点枚举仍缺它"是实现依赖 | 已实现（该句已过期） | `src/kernel/include/camel/runtime/node_kind.h:36-80`（`Loop = 15`） | 删文档里的"仍缺"一句 | 否 | 仅文档 |
| C5 | 2 保持"需求决定执行，未观察的效应不自动入根；`sync`/`wait` 不变成 GPU barrier" | 未核（原则层规定，未读 Tiles 对 `sync` 的处理） | — | 未核 | 否 | — |
| C6 | 2 每图容量限制保留；百万元素域用一个域加一个体图表示，不复制百万节点 | 部分实现（容量限制在；"域加体图"的表示不存在） | `src/kernel/include/camel/runtime/graph.h:1424-1456`（`FactSlotTable` capacity）；无 `tabulate` | 域表示未建 | 否 | 核心表示 |
| C7 | 3.1 引入模块定义的值：`Domain`、`IndexMap`、`Predicate`、`SegmentDomain` | 未实现（仅有 `index_semantics.h` 的另一套 Domain 结构，属 op-semantics） | `grep -rnE "SegmentDomain\|IndexMap" src` 0；`src/kernel/include/camel/core/index_semantics.h:6-30`（`IndexedInstance` 含 Domain/Access/Write/Check） | 作为程序可见的值类型不存在；两份设计的 Domain 概念未统一 | 否 | 新类型 + 标准库 |
| C8 | 3.1 域坐标是检查过的非负有界索引；形状乘积与地址计算不继承回绕整数算术，转换进域时校验范围 | 未核（无域值，故无转换点） | — | 未核；随 C7 | 否 | — |
| C9 | 3.1 区分三张映射：逻辑访问映射、存储映射、执行布局，不早早合并为一个步长向量 | 部分实现（逻辑访问映射有：`Access`；存储映射=步长；执行布局无） | `index_semantics.h:14-22`；`array.h`（布局只到步长，A22） | 执行布局映射无 | 否 | Tiles/调度 |
| C10 | 3.2 集合算子 `tabulate/reindex/gather/fold/reduce/scan/scatter_reduce/construct/contract/random_at` 作为 `OPER` 节点 | 部分实现（`gather` 以索引读存在；`reduce`/`scan`/`fold` 以别的形式存在；`tabulate`、`reindex`、`scatter_reduce`、`construct`、`random_at` 不存在；随机有 `philox` 键控算子） | `grep -rn "tabulate\|scatter_reduce\|random_at" src` 仅 `fastvm_stats.cpp:25` 一处无关；`src/kernel/include/camel/utils/philox.h:5`；`:op/idx_take` 的 gather 读 | 十个里至少五个无 | 否（CC `05-libraries.tex` 讲域编译器作为库，不涉及这些算子名） | 新增算子 + 反向规则 |
| C11 | 3.2 `read_tile`、`tabulate_tiles` 是 `construct` 等的识别形式 | 未实现（两名均无） | `grep -rn "read_tile\|tabulate_tiles" src` 0 | 缺 | 否 | — |
| C12 | 3.2 掩码只抑制访存，不抑制对掩码/索引/填充表达式的求值；`where` 仍是急切选择，不隐藏故障输入 | 未核 | 未读 `where` 的实现与 Tiles 掩码 | 未核 | 否 | — |
| C13 | 3.2 `scatter_reduce` 是值操作，从显式单位元或初值张量开始；无效活动下标故障；重复目的地仅在有合并策略时合法 | 未实现 | `grep -rn scatter_reduce src` 0 | 缺 | 否 | — |
| C14 | 3.3 `construct` 体返回元组或结构体，每个叶有规格；唯一放置要求不相交，完整构造要求覆盖，部分构造要初值；有序覆盖有规定顺序；未序的"最后写者赢"不是纯构造模式 | 未实现 | 同 C10 | 缺 | 否 | — |
| C15 | 3.4 归约器定义含输入/状态/结果类型、单位元、combine 图、可选 finalize、顺序策略；区分有序折叠、有序树、无序归约；结合律不是交换律；浮点加法不严格结合 | 部分实现（`reduce` 有序语义与 `std::opt safe_fp` 开关在，归约器是一等定义不存在） | `grep -rn "safe_fp" src` 存在于 opt 参数；无 reducer 定义类型 | 缺归约器对象；顺序三档未区分 | 否 | 库 + 算子接口 |
| C16 | 3.4 代数律与单位元是条件事实，不由函数名得出；用户律需可检验证书、受限形式或显式信任声明；随机测试不是证明 | 部分实现（规则语言有 `laws`/`rules`，信任声明路径未核） | `src/stdlib/laws.cml`、`src/stdlib/rulesets/*`；未核"证书/信任声明"分档 | 未核 | 否 | — |
| C17 | 4 每个操作落到显式算术契约（存储/计算/累加类型、重结合、置换、FMA、近似指令、非规格化、NaN/无穷/负零、复现范围） | 部分实现（部分规则写在数值契约原则里；每算子的契约表未核） | 原则 7 节；`src/kernel/include/camel/core/operator_table.h`（未查契约字段） | 逐算子契约表未核 | 否 | — |
| C18 | 4 命名策略值 `source/reproducible/relaxed`，不用全局未文档化 fast-math 开关 | 未实现（有 `std::opt safe_fp=true` 一类的遍参数） | `grep -rniE "reproducible" src` 仅 `src/stdlib/rewrite/module.cpp` 一处；`AGENTS.md`（`std::opt safe_fp=true`） | 策略值三档不存在；遍级开关与"算子/子图契约"不同层 | 否 | 契约 + 调度 + 遍 |
| C19 | 4 数值许可属于算子/子图契约，不只是调度提示；调度不得悄悄放松；测试容差不是重结合的许可 | 未核 | — | 未核 | 否 | — |
| C20 | 4 源码故障不能忽略：GPU 实现必须校验访问、生成检查/报错或拒绝代码；保留的标量 `attempt` 边界不得消失；诊断保留源位置与逻辑下标 | 部分实现（Tiles 有 `#gpu` 作用域：不能服务就 `GpuScopeUnsupported`，非 `#gpu` 范围宿主兜底） | `src/stdlib/tiles/README.md`（`#gpu` 一节） | 访问校验与逻辑下标诊断未核 | 否 | Tiles |
| C21 | 4 标准管线区分"删去未用纯计算"与"对原先未执行路径投机执行会故障的操作"；保持惰性，除非证明/允许无故障投机 | 未核 | 未读 `opt` 的 DCE/提升规则 | 未核 | 否 | — |
| C22 | 4 设备遍必须拒绝不支持的可观察故障策略，不得静默发明一种 | 未核 | — | 未核 | 否 | — |
| C23 | 5 调度是变换所选计算图的程序，用 Camel 写在编译模块里，符合不可变 `Program -> Program!` 遍 API；不是每个模型要带的新语法 | 部分实现（遍即函数已是现状；调度程序本身不存在） | 原则 9.1；`src/stdlib/tiles/src/schedule.cpp` 是 C++ | 缺 Camel 写的调度程序 | 否 | 新模块 |
| C24 | 5 变换结果产生新句柄；句柄属修订范围，过期句柄是错误；选择器用算子身份、结构角色、稳定来源元数据，不靠节点号 | 未实现 | `grep -rniE "stale handle\|revision.scoped" src` 无 | 缺 | 否 | 图 API |
| C25 | 5 偏好与必需约束分开；不支持的调度不得悄悄跑无关实现；自动回退须是计划里的显式备选 | 部分实现（`#gpu` 必需约束已有；偏好概念未核） | `tiles/README.md`（`GpuScopeUnsupported`、`#cpu` 显式逃逸） | 偏好项未核 | 否 | — |
| C26 | 5 每个变换记录：结构匹配、依赖/别名/故障/数值条件、目标能力、派生事实与失效分析、证明规则/信任规则/运行时守卫 | 未实现 | 无对应记录结构 | 缺 | 否 | — |
| C27 | 5 分析分层：常量与区间、仿射/Presburger、已注册算子事实、保守未知；超时即未知，不假设独立 | 部分实现（`index_semantics.h` 有 quasi-affine 访问与线性约束；Presburger 求解与超时未核） | `index_semantics.h:14-22` | 求解层与超时未核 | 否 | — |
| C28 | 6 资源级图词汇：缓冲、视图、访问能力（共享读、独占写、兼容原子）、内存版本、完成事件、栅栏、分布式块值、目标指令 | 未实现 | `grep -rn "resource graph\|completion event" src` 空；Tiles 有 `residency.cpp`、`resident_storage.cpp` 但不是此词汇 | 缺 | 否 | 新图层 |
| C29 | 6.1 资源能力是资源图内由验证器强制的实体，不要求普通 Camel 值带线性所有权；不得用不可变令牌绕过 `let` | 未实现 | 同 C28 | 缺 | 否 | — |
| C30 | 6.2–6.3 能力不可伪造/复制/藏进未检闭包；跨分支与循环的路径敏感验证；异步操作返回完成事件；网格级栅栏不得假设全体工作组驻留；持久队列要显式进度假设；完成/失败/取消时先解决借用者再回收 | 未实现 | 同 C28 | 缺 | 否 | — |
| C31 | 6.4 新建资源区域可实现纯张量算子（输入只读、局部输出已初始化、无可变引用逃逸、写入完成、行为满足数值/故障契约）；结果发布时冻结；不因"是存储"就入根；局部分配不等于纯 | 未实现 | 同 C28 | 缺 | 否 | — |
| C32 | 7 保持稳定骨架 `DATA PORT OPER FUNC CALL FILL ACCS BRCH JOIN LOOP GATE SYNC`；转换与复制是 `:op/cast`、`:op/copy` 的 `OPER` 节点 | 部分实现（后半成立；节点集合已变：`SYNC` 已删，多了 `Each`、`Bind`、`Dref`） | `src/kernel/include/camel/runtime/node_kind.h:40-80`（`Cast`、`Copy` 已删、`Sync` 已删、`Loop=15`、`Each`） | 文档里的 `SYNC` 过期；与 `effects/edges.cn.md 5.3` 矛盾 | 否 | 仅文档 |
| C33 | 7 域、布局、输出规格、数值策略是带类型的值或驻留描述符；含体的算子经图引用表引用可调用图 | 未实现（描述符无；图引用表在） | 随 C7 | 缺 | 否 | — |
| C34 | 7 版本化的算子接口（形状/域、下标、效应/资源、代数/数值、分解、微分、调度、目标降低、代价），不让每个遍对 URI 开关 | 部分实现（下标、效应、微分有；分解、调度、降低、代价无统一版本化接口） | `src/kernel/include/camel/core/index_semantics.h`；`src/stdlib/tensor/ops/op_def.h`（VJP）；`src/kernel/runtime/core_facts.cpp`；`op-semantics` 文档组的完成度归 au-graph/其他片 | 三项接口缺 | 否 | 算子表扩展，动核心 |
| C35 | 7 不透明算子合法，只阻断需要缺失事实的变换；高阶算子既有名字也有可选语义分解；分解是被选择的改写 | 部分实现 | 不透明节点与算子名：`operator_table.h`；分解子图未核 | 分解子图无统一入口 | 否 | — |
| C36 | 7 先实现公开 Program/图模式与序列化契约再扩展消费者；后端 IR 可自有存储但保留到语义图的可验证来源 | 未核 | — | 未核 | 否 | — |
| C37 | 7 图提交重新验证结构类型与效应摘要；变换使域/别名/布局/数值/资源事实失效或重建，派生事实不能作为陈旧注解随克隆存活 | 部分实现（Tiles 事实按图修订、声明纪元、降低策略哈希判有效，陈旧即弃） | `src/stdlib/tiles/README.md`（"Graph revision … govern validity. A stale fact is dropped"） | 仅 Tiles 一处；通用的事实失效未核 | 否 | — |
| C38 | 9 后端要事实、特化提供；变体用守卫；缓存键含图/体哈希、捕获代码、静态实参值、算子模式、目标特性、编译器版本、调度、数值策略；权重内容不入键；变体数、编译时间、展开设限 | 部分实现（Tiles 有结构化键、LRU 有界；键字段是否齐全未核） | `src/stdlib/tiles/src/codegen_cache.cpp:4,161-163`（"Exact structural keys … bounded LRU"；键 schema 8，进程内） | 键字段未逐项核；"变体数/编译时间/展开设限"未核 | 否 | — |
| C39 | 9 不支持的目标算子须诊断、经显式回退计划分区、或由显式注册的外部实现执行；检查过的计划里设备循环内禁止静默宿主回退 | 部分实现 | `tiles/README.md`（`#gpu` 内不支持即 `GpuScopeUnsupported`；`#gpu` 之外"left on the host … not a defect to remove"） | `#gpu` 之外的自动宿主回退与本条"禁止静默"并存，边界依 `#gpu` 标记 | 否 | — |
| C40 | 9 自动调优在隔离候选上跑，不重放外部可见副作用；正确性闸门含数值策略、边界、竞态；分别报告编译、热执行、传输、端到端 | 未实现 | `grep -rni autotun src` 只在 `tiles/README.md`（"not yet implemented"一类） | 缺 | 否 | Tiles |
| C41 | 10 默认次序：语义图与宏展开、微分、图级优化、调度、缓冲化/资源降低、设备代码生成；其他次序须显式算子规则 | 部分实现（遍次序开放，默认只有 `std::run`；"微分—优化—调度—降低"作为标准管线未定义） | `AGENTS.md`（"The pipeline is composed explicitly"）；原则 9 | 标准管线未成型 | 否 | — |
| C42 | 10 为 `tabulate`、多输出构造、gather、scatter_reduce、scan、循环写新微分规则；gather 梯度在重复下标累加；padding 不给源存储梯度 | 部分实现（`idx_take` 有 jvp，gather 梯度在重复下标累加未核；其余算子无） | `src/stdlib/rulesets/jvp.cml:1235-1261`（`idx_take` 的前向规则） | 其余五类无 | 否 | autodiff 库 |
| C43 | 10 循环微分用残差或重算，不展开整个图；检查点要求可重算的纯工作；计数器式 RNG 使重放显式；任意原子不自动可微 | 部分实现（计数器式 RNG `philox` 在；循环微分按原则 3.10/autodiff 另审） | `src/kernel/include/camel/utils/philox.h:5-8`；`test/cases/loops/grad_loop_collect.cml` | 检查点/重算的条件未核 | 否 | — |
| C44 | 10 设备感知的外部张量交换须定义所有权、步长、偏移、生产者/消费者同步与失败清理，超出现有 CPU 拷贝的 DLPack 辅助；分布式集合要组身份与匹配次序 | 部分实现（DLPack 仅 CPU/连续/数值，见 A20；设备版未做） | `src/kernel/core/array/dlpack.cpp`；`tiles/src/cuda.cpp:146` | 设备 DLPack、集合通信无 | 否 | Tiles + 绑定 |
| C45 | 11 以 Camel GIR 为语义权威；首选 MLIR 作为下游编译基础设施；评估 Triton/TritonGPU；不把生成的 Python 或某个 Triton 内部 IR 作为唯一 ABI | 未实现（代码里没有 MLIR/Triton 路径；Tiles 自己生成 CUDA 源经 NVRTC） | `grep -rniE "mlir" src` 0；`src/stdlib/tiles/src/codegen.cpp`、`cuda_backend.cpp`；`tiles/CMakeLists.txt` 里有 NVRTC | 选型尚未落实；文档标为"需 spike" | 否（CC `06-related.tex` 提到 Triton/MLIR 仅作近邻对比） | — |
| C46 | 11 库调用、生成内核、专家内核是同等实现，共享同一声明的边界契约 | 部分实现（未核 Tiles 里库调用与生成内核是否同契约） | `src/stdlib/tiles/src/matmul_kernel.cpp`、`mixed_gemm.cpp` | 未核 | 否 | — |
| C47 | 12 验收闸门一至五级（契约与参考求值器、纯单设备路径、优化控制、训练闭环、不规则与协作负载）；负面测试清单 | 部分实现（第二级的一小部分由 Tiles 覆盖；其余无） | `test/plans/feat/modules/`（tiles 相关计划）；`src/stdlib/tiles/IMPLEMENTATION.md` | 第一、三、四、五级无；负面测试清单（重复写能力、过早复用、隐藏别名、缺完成边、分歧栅栏、过期句柄等）无 | 否 | — |
| C48 | 12 遵守仓库规则：新用例先手动运行并看原始行为再加自动断言 | 已实现（流程规则，不属代码状态） | `AGENTS.md` Test Execution | 无 | 否 | — |
| C49 | 13 "加入数值策略、新算子故障行为、资源执行契约前，须先记入相应规范" | 未核 | 未查 SPEC | 未核 | 否 | — |
| C50 | 13 不引入新的通用静态参数关键字或全局所有权系统；不增 GPU 专用语法形式或核心节点种类 | 已实现 | `node_kind.h` 无 GPU 专用节点；`#gpu` 是标签而非语法（`tiles/README.md`） | 无 | 否 | — |
| C51 | 2 引用路径表（`lib/tensor/ops/op_def.h`、`lib/tensor/type.h`、`lib/autodiff/pullback.h`） | 文档过期（路径现为 `src/stdlib/…`） | `ls src/stdlib/tensor/ops/op_def.h src/stdlib/autodiff/pullback.h` 均存在；`lib/` 目录不存在 | 改路径 | 否 | 仅文档 |

## 仍未决的规定（文档自己标为待定/建议/未决，或依赖未定前提）

arrays-memory/README.cn.md：
- 第 8 节标题"细节（2026-10-20 已全部按建议确认）"，五项均已定，无未决。
- 3.2 Arrow 交换"留给 Arrow 一项"：未排期。
- 6.2 跨语言环"第一期不回收，以后再接 Python 回收器"：显式推迟。
- 3.3 设备数据块与 `mm::Block` 统一：文中"同上"未细化，未核定。

arrays-memory/plan.cn.md：
- 第 12 节 Q1–Q10 全部是"给协调者的问题"，文中未记批复；其中 Q8（秩 0）已被原则 5.4 的"秩 0 就是元素本身"取代，Q1、Q2、Q3、Q4、Q6、Q7、Q9 的批复未在文中记录，只能由代码与原则反推（见 B24）。
- 文头"状态：计划，待协调者批复"：状态行已过期，P1–P4 已落地。
- `Tensor<float>`=f64 在文档里"写明"的要求未核。

indexed-computation/README.md：
- 文头"proposed target architecture, not a semantic rule"：全文均是提议，第 13 节"Proposed decisions"同。
- 第 4 节"这些名字是提议"、第 5 节"调度操作列表"、第 8 节"算法/调度记号，不是当前合法 Camel 代码"。
- 第 11 节 MLIR/Triton 选型"需要 spike"；第 4 节"并行 fault 胜出规则遵循最终规则，本设计不解决开放的并行 map 故障问题"。
- 第 13 节"与未解决的无关语言问题留给作者"。
