# 每日代码审查（integration 过去 24 小时，尖 `da7742ef95`）

范围：340 个非合并提交，按领域三路只读审查（内核与编译器 37、`std` 执行器 22、各库与工具约 100）。标准：第二份真相、按名字的特例、后端各自推导语义、内核加字段、为让检查变绿改语义、短视与绕过、错误值与故障混淆、过程痕迹。

每条标"已核"（读到了所列代码行）或"车道先核"（审查给的是线索，车道修之前先确认）。资源效应系统三处文件在重建期间单写者，凡落在那里的，并进重建对应的步骤，不单独修。

## 一、行为与结构

1. **已核：用户可见的诊断仍叫用户调用已拆掉的入口。** `semantic.cpp:2060` 与 `registry.tsv:725` 的 `RuntimeNotInstalled` 写着 `camel::runtime::install()`；该入口已拆成 `camel::boot()`、`camel_install_kernel()`、`camel_install_std()`。`executor.h:83` 的注释同样。文案改成现在的入口；这条文案在 `registry.tsv` 与 `semantic.cpp` 各存一份，确认后者是由前者生成的，不是手抄。
2. **已核：内核头文件声明了 `std` 的入口。** `src/kernel/include/camel/runtime/install.h:39` 声明 `camel_install_std()`、`:57` 声明 `installStdModuleFactories()`，同一头的注释却说内核不点名 `std`。按拆库设计，这两个声明进 `std` 的公开头，内核的头只留内核自己的入口。
3. **已核：节点种类的名字表仍不止一张。** `src/kernel/graph/include/camel/graph/nodekind.cpp:17` 的 `kNodeKinds` 与 `src/kernel/graph/node_kind_table.h:244` 的 `kStoredKinds` 是两张表；审查还指出 `stored_kind_name.h:34` 有第三张，车道核。另外两张由 `kStoredKinds` 派生，新增种类只改一处。另外，一个 `.cpp` 放在 `include/` 目录下，顺手挪到源文件目录。
4. **已核：构建范围判定在读不到时偏向"不用构建"。** `scripts/lib/build-scope.mjs:83` 读文件失败 `catch { continue }`，`:136` 解析生成物清单失败时 `list = []`。读不到就当没有依赖，会把本该构建的批判成不构建，这是危险的方向。读不到要明说并按"需要构建"处理。
5. **已核：并行调度器仍直接读存储的节点种类。** `src/stdlib/std/prl/taskflow.cpp` 第 974、1152、2671、3131、3143、3209、3227、3484、3591 行读 `->kind ==`，没有改问图视图；其中 2671 行是这一天新写的。对照节点种类 switch 的普查，把这些归到视图读者迁移里。
6. **已核：`exclusive` 的判定范围在一处被收窄。** `src/kernel/runtime/resources.cpp:2940-2969` 的 `eachFamilyPlacement` 遇到臂或循环体就停（`break`），`nodeInEachFamilyBody` 共用它，`:3280` 的 `exclusiveUse` 拿它当判据，于是 `each` 体里 `if` 臂或嵌套循环中对 `exclusive` 资源的访问不再被查。`exclusive` 随资源重建 R3 整体删除，这里不单独修，在 R3 的删除清单里点名。
7. **已核：核心的属性表点名了一个库的专有键。** `src/kernel/core/node_attrs.cpp:540-556` 为 `tangent.pairs`（`transforms` 的键）写了一行，四列都填 `carried`，注释自承"这两条守卫今天都走不到"。属性的去留按"拥有它的模块登记自己那一行"做成一个机制，内核表不点名库的键；注释里的"today"去掉。
8. **车道先核：一条保留规则落在两处。** `98248c09c3`：`program.h` 的 `holders()` 与 `draft_session.cpp:512` 的 `collectDraftSubGraphs(keepDeclarations)` 各自表达"声明是模块根的保留根"，`draftGraphBytes` 的 `keepDeclarations` 默认 `false`，而头文件说预算与发布列表必须同一个值。去掉默认值，由草稿自己回答"我是模块根"。这一笔的标题讲的是 `para` 的两种拼法，混入了无关改动。
9. **车道先核：重写的两个驱动各维护一份候选表。** `writings_driver.cpp` 里贪心驱动的 `candidates` 与饱和驱动的 `byOper` 各自维护跨轮候选，正确性只靠注释里的不变量。由草稿维护一份，两个驱动共用。
10. **车道先核：`nondeterministic` 被拷进两个内核字段。** 已经由模块的 `declarationPermissions` 回答，又拷进 `ImplKernel`、`ImplTemplateKernel` 两个字段并在三处各自计算。不存字段，直接问模块。
11. **车道先核：`#leaf` 改成标签后，泛型绑定被忽略。** `builder_tags.cpp:338` 的 `caseTagAnswer` 里 `(void)bindings;`；静态求值用进程级全局 `typeCaseTagEvaluator()` 加作用域对象。标签模式是负责人定的语义，不动；求值器改成显式传参，绑定要用上。
12. **车道先核：晋级记录的注释前后矛盾。** `c5eb3e77df` 的 `scripts/promote.mjs` 文件头一处说"被信号结束的用例是红、挡发布"，另一处讲超时重跑免责；发布闸是"新增崩溃为 0、新红都有卡"，已有卡的旧崩溃随卡带着发。注释照这一句改，免得读的人以为任何崩溃都挡发布。
13. **车道先核：一个守卫按正则判断 `case` 体里"出现过"某几个调用。** `scripts/check-prl-item-disposition.mjs`：注释里的同样字样或走不到的分支都算"已回答"。改成读结构，或至少剥掉注释再判。
14. **车道先核：自动求导两个变体的名字在同一文件里手写五遍。** `src/stdlib/autodiff/operators.cpp:45、258-335`：`grad_noaux`、`with_grad_noaux` 在算子组、内核表、`declare`、特性循环、资源声明里各写一遍。这一处随 `has_aux` 第三块（一条声明、由编译期值选执行器）一起收掉，`stdlib-reference.mjs` 里为它加的四条免责同时删除。
15. **车道先核：导出器先读存储列再问视图。** `src/stdlib/onnx/exporter.cpp:890-896` 用存储列判"十种存活种类"，再用视图分派，注释还硬写了不存活的编号。改成只问视图。

## 二、过程痕迹（都已核到行，同一笔清掉）

- `src/stdlib/std/prl/taskflow.cpp:2105`："`Call` was the one kind that neither left nor polled"。
- `src/stdlib/std/install.cpp:7`、`src/kernel/include/camel/runtime/install.h:6-7`："S2 of the split design"：施工步骤编号。注释写这个入口装什么、按什么顺序，不写它属于哪一步。
- `scripts/merge-batch.mjs:680、1349、1701`、`test/tools/run-tests.mjs:92、108` 等处的 "used to"；工具审查还列了 `internal/tools/camel-remote.ps1:3644、4792、5192`、`src/stdlib/para.cml:5、14、17`、`src/stdlib/para/module.cpp:5、9、11`、`src/stdlib/onnx/exporter.cpp:2095`、`test/tools/e9diff/e9diff.py`、`scripts/check-e9-full.mjs:22`、`test/tools/selftest/selection-cases.mjs:578`，以及 "iron rule 17" 出现在 `camel-remote.ps1` 与 `check-source-artifacts.mjs` 的注释里。
- 内核侧：`stored_kind_name.h` 与 `oper_shape.h` 的历史叙述、`draft_inline.cpp:2058` 的 "(EACH did)" 与 `:1962` 悬空的注释、`core_facts.cpp:322`、`builder_call.cpp:1604`、`draft_session.cpp:478` 与 `program.h:256` 写入用例名并叙述缺陷经过、`init.h` 约 74 行的测量叙述。
- 注释残骸：`builder_tags.cpp:867`、`tags.h:108/167/211`（`read_by` 已删，说明还在），`context.h:443` 的空分节标题。
- `test/plan-selection.json` 第 2 行的日期与 "It used to widen"。

这么多 "used to" 进了树而过程痕迹检查没拦，说明检查的词表或扫描范围有缺口：查清是哪一条让它们通过，补上，配一例。

## 三、不算缺陷

- `fastvm_stats.cpp:231` 写统计文件失败只在 stderr 打一行、程序退出码不变：这是定好的做法，统计文件不是程序的结果。
- `ExecLoop::bodyPortsOffset` 在执行计划里算一次并存成具名字段：这是四种布局之一，不是第二份真相。
- `declareStdPassCallTraits()` 留在 `globals.cpp`：设计页 S1-7 已写明原因。
- 删掉"没有遍读的标签给警告"：与"不设 `#reads`、遍不声明自己读的标签"的裁定一致。
- `#leaf` 从形状词变成标签：负责人定的语义。

## 四、两样每日读数

- **认领红合成一处：** 成立。卡表 `internal/reports/2026-12-06-promotion-reds-cards.tsv` 是唯一登记处，由 `scripts/lib/known-reds.mjs` 读；晋级命令的 `--reds` 参数已取消，`test/tools/promote.test.mjs:569-572` 断言它被拒。
- **节点种类 switch 的棘轮：** 守卫基线里那一行已删，普查只在构建机上跑。请协调者在当前尖上跑一次，和前一次读数比；涨了按涨的那几处派。第一节第 5 条的 `taskflow.cpp` 读法就在这个普查的范围里。
