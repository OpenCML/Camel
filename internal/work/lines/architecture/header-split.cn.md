# 四个头文件的拆法（基准 d627057，2026-12-30；只读分析，未编译）

单元数＝按真实路径解析包含关系、能读到该头文件的 .cpp 数（共 905）。两条已派出的边对这四个数没有影响。
【脚本】＝hc.mjs 删边/加边后算出；【推测】＝靠符号匹配判断"谁用了什么"，没有编译验证。
所有"拆后"数字都是【脚本＋推测】：删哪些边由符号匹配决定。漏判会让实际值偏高。
改动次数按 git log --first-parent，12-24 起。

## 总结

- context.h：471 → 195（达标）。
- program.h：376 → 179（刚达标）；另做若干步可到 173、96。
- graph.h：407 → 407（单元数减不到一半）。可把占改动 9/20 的管理器部分移到只有 2 个单元读的头；按历史提交回放，平均每次重编 407 → 约 265。
- builder.h：44 → 44（减不到一半）。回放平均 44 → 约 36。

## 一、program.h（376；26 次提交）

内容与行号：
- 1–100 注释、include、前向声明、GraphEdgeKind/GraphEdge、graphEdges 声明、表纪元
- 102–163 构造、赋值、Object 接口（内联）
- 165–315 查表与按名解析（graph、holdsId、enclosingTable、calleeOf…）
- 317–650 派生视图与遍历（dependencies、ruleGraphs、reachableFrom、holders…，全内联）
- 650–823 装载/修改接口（bind*、setRoot、setEnvTables…）
- 824–905 私有成员
- 907–1028 模板 enclosingTableBy、graphEdges
- 1030–1084 自由函数（closureProgramFor、makeProgram、attachModuleTable…）

改动集中（一次提交可计多类）：Program 内联体 16、Program 声明 11、自由函数及其内联体 8+8、仅注释/include 4+3。

拆法：
- program.h 只留 Program 类声明和热的小查询：graph、holdsId、versionOf、contains。
- 回 program.cpp：operator=、rootTable、envTables、setEnvTables、bind*、holders、reachableFrom、dependencies、staticGraphRefs、ruleGraphs、graphs、implBodies。
- calleeOf/calleeOfName/declaredTable 回 .cpp 前要量 std::fvm（取调用目标，可能在派发路径上）。
- program_edges.h（新）：GraphEdge、graphEdges、traceGraphs（改自由模板）、enclosingTableBy；包含 program.h。脚本值 19。
- program_free.h（新）：自由函数与表纪元；只需前向声明。脚本值 21。
- 可选 program_query.h（新）：graphOf/rootOf/graphsOf/containsGraph 自由函数（声明在此，定义在 program.cpp），给只读表的单元。脚本值 77，program.h 降到 96。要改这些单元的调用写法；是否热要量。

模拟的边：删全部 X→program.h；用到类成员的文件直接连 program.h；用到自由函数的连 program_free.h；用到边遍历的连 program_edges.h→program.h。
结果【脚本】：
- 只把"只用类型名/没用到"的换成前向声明：194
- 再拆 free＋edges：190
- 再把 graph_runtime_support.h 的 RunPrograms::of（第 103 行用 main_->contains）移出头：179
- 所有头文件内联体里的用法都移出：173
- 再加 program_query.h：96
下限原因：约 170 个 .cpp 自己就在用 Program 成员。

直接包含它的头文件：
- camel/execute/entry_args.h (44)：只用类型名（前向声明） 104:Program
- camel/execute/pass/base.h (166)：只用类型名（前向声明） 39:Program
- camel/execute/pass/detail/graph_caller.h (8)：只用类型名（前向声明） 36:Program
- camel/runtime/block_form.h (2)：只用类型名（前向声明） 87:Program
- camel/runtime/canonical.h (20)：只用类型名（前向声明） 125:Program
- camel/runtime/draft.h (294)：只用类型名（前向声明） 444:Program
- camel/runtime/draft_session.h (105)：只用类型名（前向声明） 134:Program
- camel/runtime/effects.h (100)：未见使用（冗余）
- camel/runtime/loop.h (99)：只用类型名（前向声明） 282:Program
- camel/runtime/reachable.h (71)：只用类型名（前向声明） 23:Program
- camel/runtime/rules.h (5)：未见使用（冗余）
- camel/runtime/terminal_readers.h (5)：用到成员 66:program->root(、67:program->root(、132:program->calleeOf(
- camel/runtime/writings.h (24)：只用类型名（前向声明） 242:Program
- stdlib/autodiff/rules.h (2)：只用类型名（前向声明） 48:Program
- stdlib/graph/resolve.h (2)：未见使用（冗余）
- stdlib/rewrite/proof.h (3)：只用类型名（前向声明） 58:Program
- camel/passes/trans/cml/cml.h (1)：只用类型名（前向声明） 29:Program
- stdlib/std/cpp/function_emitter.h (5)：只用类型名（前向声明） 62:Program
- camel/execute/fault_propagation.h (14)：只用类型名（前向声明） 329:Program
- camel/execute/graph_runtime_support.h (41)：用到成员 103:main_->contains(
- camel/execute/shaped_operators.h (21)：只用类型名（前向声明） 88:Program
- camel/execute/stream_recipe.h (7)：只用类型名（前向声明） 94:Program
- camel/fvm/schedule.h (1)：只用类型名（前向声明） 68:Program
- camel/passes/trans/gir_metadata.h (6)：只用类型名（前向声明） 30:Program
- camel/passes/trans/json/gir.h (7)：只用类型名（前向声明） 28:Program
- stdlib/std/rulesets/rulesets.h (1)：只用类型名（前向声明） 50:Program
- stdlib/std/stats/stats.h (2)：只用类型名（前向声明） 78:Program
- tiles/internal/terminal_lift.h (2)：只用类型名（前向声明） 19:Program
- stdlib/transforms/closure_table.h (3)：用到成员 36:program->envTables(、37:program->envTables(
- tools/debugger/src/core/graph_pair.h (3)：用到成员 51:program->graphs(、62:program.graphs(
（draft.h 785/789 行、graph.h 1022/1027 行的 staticGraphRefs/ruleGraphs 是它们自己类的同名成员，不是 Program 的。）
直接包含的 .cpp 中可删的：handle.cpp、draft_outline.cpp、node_roles.cpp、graph/module.cpp、pass_call_operator.cpp、compiled_scope.cpp、transforms/module.cpp、arrival_table.cpp、test_allocation.cpp、test_module_values.cpp、test_handles.cpp、test_region.cpp。其余直接包含的 .cpp 用到了成员，保留。
另有约 119 个 .cpp 靠传递包含在用 Program 成员【推测】，删边时要给它们补直接 include，以编译报错为准。

## 二、graph.h（407；20 次提交）

内容与行号：
- 1–106 include、前向声明
- 107–330 枚举、标志、自由查询函数声明
- 331–730 POD 记录（GCNode、各种节点体、GCRegion、GCNodeChunk、payload、GCUseIndex）
- 740–768 静态函数应答
- 769–1505 GCGraph（查询、NodeIterator、私有、fact 槽）
- 1508–1571 内联模板助手
- 1573–1609 FreedGraphWatch
- 1610–1933 GCGraphManager
- 1934–1985 ProgramHold、ProgramRunScope
- 2004–2063 内联模板助手

改动集中：GCGraphManager 9、GCGraph 5＋内联体 2、仅注释 4、其余各 1。

拆法：
- graph_manager.h（新）：GCGraphManager；包含 graph.h、freed_graph_watch.h。脚本值 2（program.cpp、context.cpp）。前提：program.h 里调用 manager_-> 的内联体先回 .cpp，否则是 376。
- freed_graph_watch.h（新）：FreedGraphWatch。脚本值 19。
- program_hold.h（新）：ProgramHold、ProgramRunScope。脚本值 119。
- graph.h 留记录和 GCGraph。记录单独拆成 graph_records.h 不划算：约 403 个单元要记录或枚举（脚本值 407）。
- 取帧、取指相关内联体（node、各输入区间、frameLayout、fact 槽）不动。

单元数减不到一半的原因：约 209 个 .cpp 直接调用 GCGraph 成员【推测】，只算它们就有 211 个单元 > 203。
加上 draft.h 的内联体（2242 行起用 valueBehindGates/forwardedInputOf）是 331；graph_txn.h（49 行 graph().id）单独是 298。
要过线得让消费方改走 GraphView 之类的只读接口，属于接口改造，本方案不含。

直接包含它的头文件（"只用记录/枚举"指没发现 GCGraph 成员调用）：
- camel/compile/gir/types.h (86)：只用记录类型/枚举
- compile/src/gir/builder_helpers.h (33)：只用记录类型/枚举
- camel/graph/gc_graph_view.h (25)：只用记录类型/枚举
- camel/execute/entry_args.h (44)：用到 GCGraph 成员 169:graph->funcType(、172:graph->funcType(
- camel/execute/function_call.h (17)：只用记录类型/枚举
- camel/execute/observer.h (30)：只用记录类型/枚举
- camel/execute/pass/base.h (166)：只用记录类型/枚举
- camel/execute/pass/detail/graph_caller.h (8)：只用记录类型/枚举
- camel/execute/pass/snapshot.h (4)：只用记录类型/枚举
- camel/runtime/atomic_region.h (12)：只用记录类型/枚举
- camel/runtime/block_form.h (2)：只用记录类型/枚举
- camel/runtime/call_handoff.h (10)：用到 GCGraph 成员 31:callerGraph.withInputsOf(、46:graph.frameLayout(、49:graph.funcType(
- camel/runtime/canonical.h (20)：只用记录类型/枚举
- camel/runtime/control_regions.h (36)：只用记录类型/枚举
- camel/runtime/definitions.h (10)：只用记录类型/枚举
- camel/runtime/draft.h (294)：用到 GCGraph 成员 2242:valueBehindGates、2246:forwardedInputOf、2247:forwardedInputOf
- camel/runtime/effect_liveness.h (15)：只用记录类型/枚举
- camel/runtime/effects.h (100)：只用类型名（可前向声明） 73:GCGraph
- camel/runtime/env_table.h (377)：只用记录类型/枚举
- camel/runtime/exec_plan.h (70)：只用记录类型/枚举
- camel/runtime/graph_block.h (50)：只用记录类型/枚举
- camel/runtime/graph_edit.h (5)：只用记录类型/枚举
- camel/runtime/graph_ref_check.h (3)：只用记录类型/枚举
- camel/runtime/graph_walk.h (11)：用到 GCGraph 成员 104:graph.view(、105:graph.execPlan(、107:graph.node(
- camel/runtime/loop.h (99)：只用记录类型/枚举
- camel/runtime/node_operator.h (93)：用到 GCGraph 成员 33:graph.nodeCount(、71:graph.node(、72:graph.node(
- camel/runtime/node_ref.h (305)：只用记录类型/枚举
- camel/runtime/operator_instance.h (25)：只用记录类型/枚举
- camel/runtime/program.h (376)：用到 GCGraph 成员 183:graph.id(、186:graph.id(、212:dynamic_cast<const GCGraph
- camel/runtime/reachable.h (71)：只用记录类型/枚举
- camel/runtime/resources.h (234)：只用记录类型/枚举
- camel/runtime/stream_constructs.h (7)：用到 GCGraph 成员 68:graph.nodeCount(、69:graph.node(、87:graph.nodeCount(
- camel/runtime/terminal_readers.h (5)：用到 GCGraph 成员 94:graph.node(、98:graph.normInputsOf(、102:graph.withInputsOf(
- camel/runtime/writings.h (24)：只用记录类型/枚举
- kernel/runtime/fnv.h (2)：只用记录类型/枚举
- kernel/runtime/graph_build.h (18)：用到 GCGraph 成员 327:graph->staticArea(、328:graph->staticDataType(、331:graph->staticArea(
- kernel/runtime/resource_resolution.h (2)：用到 GCGraph 成员 21:valueBehindGates、44:valueBehindGates
- stdlib/autodiff/pullback.h (2)：只用记录类型/枚举
- stdlib/autodiff/rules.h (2)：只用记录类型/枚举
- stdlib/graph/regionkind.h (3)：只用记录类型/枚举
- stdlib/graph/resolve.h (2)：用到 GCGraph 成员 70:graph.containsNodeRef(
- stdlib/rewrite/verify/translate.h (2)：只用记录类型/枚举
- stdlib/std/cpp/fault_sites.h (7)：只用记录类型/枚举
- stdlib/std/cpp/function_emitter.h (5)：只用记录类型/枚举
- stdlib/std/cpp/program_emitter.h (2)：只用记录类型/枚举
- stdlib/std/cxx/opt/generic/rewrite.h (10)：用到 GCGraph 成员 45:graph.view(、60:graph.view(、65:graph.node(
- camel/passes/opt/rewrite.h (11)：只用记录类型/枚举
- camel/execute/fault_propagation.h (14)：用到 GCGraph 成员 83:graph.node(、125:graph.containsNodeRef(、135:graph.node(
- camel/execute/fusion_group.h (3)：用到 GCGraph 成员 79:graph_->nodeAttrs(、87:graph_->node(、93:graph_->normInputsOf(
- camel/execute/graph_runtime_support.h (41)：用到 GCGraph 成员 343:target->node(、358:target->withPorts(、361:target->closureNodes(
- camel/execute/loop_driver.h (14)：用到 GCGraph 成员 139:target->normPorts(、142:target->node(、145:target->node(
- camel/execute/node_dispatch.h (6)：用到 GCGraph 成员 75:graph.view(
- camel/execute/shaped_operators.h (21)：只用记录类型/枚举
- camel/execute/stream_recipe.h (7)：只用记录类型/枚举
- stdlib/std/fvm/compile.h (19)：只用记录类型/枚举
- stdlib/std/fvm/fastvm.h (15)：用到 GCGraph 成员 1046:graph->frameLayout(、1104:graph->frameLayout(、1113:graph->frameLayout(
- camel/fvm/schedule.h (1)：只用记录类型/枚举
- camel/passes/trans/dot/graphviz.h (6)：只用管理器/持有者 44:ProgramHold
- camel/passes/trans/gir_metadata.h (6)：只用记录类型/枚举
- stdlib/std/macro/runtime.h (4)：只用管理器/持有者 116:ProgramHold
- stdlib/std/nvm/nodevm.h (7)：只用记录类型/枚举
- stdlib/std/stats/stats.h (2)：只用记录类型/枚举
- tiles/internal/closure_targets.h (8)：只用记录类型/枚举
- tiles/internal/host_side.h (4)：只用记录类型/枚举
- tiles/internal/placement.h (19)：只用记录类型/枚举
- tiles/internal/residency.h (15)：只用记录类型/枚举
- tiles/internal/resident_flow.h (5)：只用记录类型/枚举
- tiles/internal/shape_metadata.h (2)：只用记录类型/枚举
- stdlib/transforms/branch_walk.h (1)：用到 GCGraph 成员 64:source.regionCount(、71:source.regionCount(、72:source.region(
- stdlib/transforms/fold_loop.h (3)：只用管理器/持有者 28:ProgramHold
- stdlib/transforms/jvp.h (24)：只用管理器/持有者 62:ProgramHold
- stdlib/transforms/node_order.h (16)：只用记录类型/枚举
- stdlib/transforms/reinterp_walk.h (3)：用到 GCGraph 成员 177:function.nodeCount(、186:forwardedInputOf、187:function.normInputsOf(
- stdlib/transforms/reverse_loop.h (13)：只用记录类型/枚举
- stdlib/transforms/rule_expand.h (20)：只用记录类型/枚举
- stdlib/transforms/split.h (25)：只用管理器/持有者 201:ProgramHold、216:ProgramHold、234:ProgramHold
- stdlib/transforms/split_internal.h (7)：用到 GCGraph 成员 59:gateWaitsOf、60:valueBehindGates、194:graph.view(
- stdlib/transforms/tail_loop.h (2)：只用管理器/持有者 28:ProgramHold
- stdlib/transforms/transpose.h (21)：只用管理器/持有者 331:ProgramHold
- stdlib/transforms/transpose/cotangent.h (17)：只用记录类型/枚举
- stdlib/transforms/transpose/rules.h (14)：只用记录类型/枚举
- stdlib/transforms/transpose/signature.h (17)：只用记录类型/枚举
- stdlib/transforms/transpose/walk.h (16)：只用记录类型/枚举
- stdlib/transforms/transpose/walk_member.h (12)：只用记录类型/枚举
- stdlib/transforms/vmap.h (3)：只用管理器/持有者 72:ProgramHold
- tools/debugger/src/core/program_index.h (10)：只用记录类型/枚举
直接包含的 .cpp：75 个用到 GCGraph 成员，42 个只用记录/枚举，没有完全冗余的。

## 三、context.h（471；14 次提交）

内容与行号：
- 1–84 include、前向声明、context_ptr_t/module_ptr_t、两个自由函数
- 86–115 EntryConfig
- 117–约 300 私有状态与模块装载私有接口
- 约 300–634 公开接口（多为单行内联取值器）
- 635–660 LoadingModuleScope
- 约 660–780 库状态槽与装载接口

改动集中：Context 类本身 13/14。

拆法：
- context_fwd.h（新）：class Context、class Module 前向声明、context_ptr_t、module_ptr_t。脚本值 471（几乎不改，无妨）。
- executor.h 157 行的 ExecutorManager 构造函数回 executor.cpp（冷路径）。
- executor.h 114 行在宏 CAMEL_EXECUTOR_FACTORY 里用 ctx->loadingModuleName()：改成 context_fwd.h 声明、context.cpp 定义的自由函数。不改的话，用宏的 37 个文件要包含 context.h，结果是 226 而不是 195。
- scripts/gen-registrations.mjs 第 79 行改为生成 context_fwd.h（不手改 .gen.h）。registrations.kernel.executors.generated.h 的生成器同样处理。
- EntryConfig 单拆没有收益，不拆。

模拟的边：删全部 X→context.h；用到成员的连 context.h；只用类型名/指针别名的连 context_fwd.h。
结果【脚本】：头文件不动只换前向声明 249；加 executor.h 195；再动 builder_helpers.h、fault_propagation.h 只多降约 1（带宏时 226→225）。全部头内用法都移出是 166。

直接包含它的头文件：
- camel/compile/gir/ruleset_tag.h (4)：未见使用（冗余）
- compile/src/gct/builder.h (8)：用到成员 43:Context::handleOf
- compile/src/gir/builder_types.h (44)：只用 context_ptr_t/module_ptr_t（改 context_fwd.h） 167:module_ptr_t
- compile/src/typecheck/instance_request.h (1)：用到成员 101:context()->moduleIdentity(
- kernel/execute/camel_pass.h (4)：只用 context_ptr_t/module_ptr_t（改 context_fwd.h） 38:context_ptr_t
- camel/core/module/dynamic.h (7)：只用 context_ptr_t/module_ptr_t（改 context_fwd.h） 49:module_ptr_t
- camel/core/module/module.h (153)：只用 context_ptr_t/module_ptr_t（改 context_fwd.h） 136:context_ptr_t
- camel/execute/entry_args.h (44)：用到成员 166:context.entryResultDeclared(
- camel/execute/executor.h (92)：用到成员 114:ctx->loadingModuleName(、157:ctx->handle(
- camel/execute/pass/base.h (166)：只用 context_ptr_t/module_ptr_t（改 context_fwd.h） 23:context_ptr_t
- camel/execute/pass/detail/camel_pass_tools.h (5)：只用 context_ptr_t/module_ptr_t（改 context_fwd.h） 33:context_ptr_t
- camel/execute/pass/detail/graph_caller.h (8)：只用 context_ptr_t/module_ptr_t（改 context_fwd.h） 36:context_ptr_t
- camel/execute/pass/detail/pass_declarations.h (10)：只用 context_ptr_t/module_ptr_t（改 context_fwd.h） 101:context_ptr_t
- camel/execute/pass/detail/resolve.h (1)：只用 context_ptr_t/module_ptr_t（改 context_fwd.h） 54:context_ptr_t
- camel/execute/pass/warnings.h (8)：只用类型名 30:Context
- camel/registrations.kernel.executors.generated.h (1)：只用 context_ptr_t/module_ptr_t（改 context_fwd.h） 22:context_ptr_t
- camel/runtime/draft_session.h (105)：只用 context_ptr_t/module_ptr_t（改 context_fwd.h） 134:context_ptr_t
- stdlib/autodiff/pullback.h (2)：只用 context_ptr_t/module_ptr_t（改 context_fwd.h） 88:context_ptr_t
- stdlib/env/executor.h (2)：只用 context_ptr_t/module_ptr_t（改 context_fwd.h） 8:context_ptr_t
- stdlib/fs/executor.h (2)：只用 context_ptr_t/module_ptr_t（改 context_fwd.h） 8:context_ptr_t
- stdlib/jit/src/compile_pass.h (2)：只用 context_ptr_t/module_ptr_t（改 context_fwd.h） 19:context_ptr_t
- stdlib/jit/src/jit_exec.h (2)：只用类型名 18:Context
- stdlib/json/executor.h (2)：只用 context_ptr_t/module_ptr_t（改 context_fwd.h） 8:context_ptr_t
- stdlib/nn/executor.h (2)：只用 context_ptr_t/module_ptr_t（改 context_fwd.h） 16:context_ptr_t
- stdlib/onnx/exporter.h (3)：只用类型名 80:Context
- stdlib/python/embed.h (2)：用到成员 397:ctx.entryDir(
- stdlib/python/ensure.h (2)：只用类型名 15:Context
- stdlib/re/executor.h (2)：只用 context_ptr_t/module_ptr_t（改 context_fwd.h） 8:context_ptr_t
- stdlib/std/cpp/fault_sites.h (7)：只用 context_ptr_t/module_ptr_t（改 context_fwd.h） 51:context_ptr_t
- stdlib/std/cpp/program_emitter.h (2)：只用 context_ptr_t/module_ptr_t（改 context_fwd.h） 34:context_ptr_t
- stdlib/std/cxx/opt/generic/rewrite.h (10)：只用 context_ptr_t/module_ptr_t（改 context_fwd.h） 412:context_ptr_t
- camel/passes/opt/inline.h (3)：未见使用（冗余）
- camel/execute/fault_propagation.h (14)：用到成员 312:context->sourceContext(
- camel/execute/pass_call.h (2)：只用类型名 29:Context
- stdlib/std/fvm/compile.h (19)：只用 context_ptr_t/module_ptr_t（改 context_fwd.h） 92:context_ptr_t
- camel/fvm/schedule.h (1)：只用 context_ptr_t/module_ptr_t（改 context_fwd.h） 68:context_ptr_t
- stdlib/std/nvm/region_opener.h (2)：未见使用（冗余）
- stdlib/str/executor.h (2)：只用 context_ptr_t/module_ptr_t（改 context_fwd.h） 8:context_ptr_t
- stdlib/this/executor.h (2)：只用 context_ptr_t/module_ptr_t（改 context_fwd.h） 8:context_ptr_t
- tiles/internal/terminal_lift.h (2)：只用类型名 20:Context
- stdlib/transforms/fold_loop.h (3)：只用 context_ptr_t/module_ptr_t（改 context_fwd.h） 39:context_ptr_t
- stdlib/transforms/jvp.h (24)：只用 context_ptr_t/module_ptr_t（改 context_fwd.h） 108:context_ptr_t
- stdlib/transforms/reinterp_walk.h (3)：只用 context_ptr_t/module_ptr_t（改 context_fwd.h） 82:context_ptr_t
- stdlib/transforms/split.h (25)：只用 context_ptr_t/module_ptr_t（改 context_fwd.h） 242:context_ptr_t
- stdlib/transforms/tail_loop.h (2)：只用 context_ptr_t/module_ptr_t（改 context_fwd.h） 43:context_ptr_t
- stdlib/transforms/transpose.h (21)：只用 context_ptr_t/module_ptr_t（改 context_fwd.h） 403:context_ptr_t
- stdlib/transforms/transpose/rules.h (14)：只用类型名 36:Context
- stdlib/transforms/transpose/walk.h (16)：只用 context_ptr_t/module_ptr_t（改 context_fwd.h） 95:context_ptr_t
- stdlib/transforms/vmap.h (3)：只用 context_ptr_t/module_ptr_t（改 context_fwd.h） 121:context_ptr_t
- tools/camel-cli/diag_limit.h (2)：只用 context_ptr_t/module_ptr_t（改 context_fwd.h） 86:module_ptr_t
- tools/camel-cli/module_failures.h (3)：只用 context_ptr_t/module_ptr_t（改 context_fwd.h） 46:module_ptr_t
- tools/debugger/src/core/graph_pair.h (3)：用到成员 50:ctx->entryProgram(、58:ctx->forEachRuntimeProgram(
- tools/debugger/src/core/program_index.h (10)：只用 context_ptr_t/module_ptr_t（改 context_fwd.h） 232:context_ptr_t
- tools/debugger/src/state.h (12)：只用 context_ptr_t/module_ptr_t（改 context_fwd.h） 31:context_ptr_t
直接包含的 .cpp：kernel/builtin/operators 下大部分和各 stdlib 模块的 module.cpp/operators.cpp 没有调用任何成员（改前向声明或删掉）；用到成员的约 164 个 .cpp。
脚本估计：要替换的直接 include 151 处（其中生成文件 34），要补直接 include 的文件 91 个【推测】。

## 四、builder.h（44；78 次提交）

内容与行号：
- 1–95 include、异常类型
- 96–980 类开头：公开接口、按单元的数字与归属结构
- 983–1170 单元清单类型（UnitManifest、ProgramManifest）
- 1171–1450 ModuleUnit、UnitState、各种 Impl 记录
- 1458–1870 名字解析与各种作用域守卫
- 1889–6140 按主题排列的方法声明与局部类型（约 636 个方法）
- 6145–6342 EffectAnalysis
- 6350–6867 ProgramState
- 6869–6968 67 个指向 ProgramState 成员的引用别名

改动集中（按提交里出现的条目）：方法声明最多，其次嵌套类型（ProgramState、EffectAnalysis、CacheUnit）和成员。

为什么减不到一半：读它的 44 个单元全是直接包含的 .cpp，其中 src 里的 43 个几乎都在定义或使用 Builder 的成员（只有 rule_templates.cpp 里没有 Builder:: 字样），需要完整类定义。
直接包含者：src/compile/src/gir/*.cpp、name_resolver.cpp、name_table.cpp（实现 Builder 方法）；module_source.cpp（使用 Builder）；test/tools/unitcache/main.cpp（第 100 行）。没有可改前向声明的头文件。

能做的（回放 75 次有实质改动的提交，平均重编单元数）【脚本＋推测】：
- 现状 44.0
- effect_analysis.h（EffectAnalysis，ProgramState 改持指针；1 个单元）＋unit_manifest.h（清单与归属类型；3 个单元）：41.7
- 再把只有 1–3 个 .cpp 用的嵌套类型移进那些 .cpp（类内只留前向声明）：41.2
- 再把 ProgramState＋67 个别名移到 builder_program_state.h（仍有约 36 个单元要它）：40.6。收益小、改动大，不建议单做。
- 再把只有 1–2 个 .cpp 用的方法收进每个部分自己的嵌套类（Builder::ControlPart 之类，定义在那个 .cpp）：36.0。636 个方法里 223 个只在 1 个文件出现。函数体要加对象前缀，不是机械改动。
要真正减半，得把 Builder 拆成几个独立的类（各自的头，持有共享状态）。这是类设计，不是头文件整理。

## 施工定案

规格是 docs/internals/architecture.cn.md 第 6 节。每步单独一枝，做完就交就合。

1. program.h 的装载、修改、遍历类函数体回 program.cpp。graph、holdsId、versionOf、contains、calleeOf、calleeOfName、declaredTable 留在头里不动。
2. 从 graph.h 拆出 graph_manager.h、freed_graph_watch.h、program_hold.h。
3. context_fwd.h：只放前向声明与两个指针别名。executor.h 的构造函数回 .cpp，宏里改调自由函数；生成文件从生成器改。
4. program.h 换前向声明，各 .cpp 补自己用到的包含。graph_runtime_support.h 的 RunPrograms::of 若在每次调用的路径上就留着不动，单元数停在 190 左右也收。
5. builder.h 拆出 effect_analysis.h 与 unit_manifest.h，单文件用的嵌套类型移进那个 .cpp。

第 3、4 步改的文件多：从最新集成尖起枝，用脚本换包含，当天做完当天合，冲突时重跑脚本而不是手工合。
graph.h 与 builder.h 的单元数减不到一半，理由见各自一节，按"改得最勤的部分移走"验收：管理器一处改动只重编个位数单元。program_query.h、把 Builder 拆成几个独立的类，都不在这件里。

## 各步的规模与收益

1. program.h 的内联体回 program.cpp（先做调 manager_-> 的和遍历类；热查询不动）。改 2–3 个文件。单元数不变；只改函数体的提交从 376 变 1（26 次里纯函数体 6 次，另有多次夹带）。
2. 拆出 graph_manager.h、freed_graph_watch.h、program_hold.h。改 graph.h、program.h、program.cpp、context.cpp，外加用 ProgramHold/Watch 的文件（全树出现这几个名字的有 38 个）。管理器改动 407 → 2。依赖第 1 步。
3. context_fwd.h＋executor.h 两处处理＋生成器。约 240 个文件，机械改动。471 → 195。
4. program.h 换前向声明＋RunPrograms::of 回 .cpp。约 43 处替换、约 119 个文件补 include。376 → 179。
5. builder.h：effect_analysis.h、unit_manifest.h、单文件嵌套类型下放。改 builder.h 加 5–10 个 .cpp。回放均值 44 → 约 41。
6. （可选）program_edges.h、program_free.h，再往后 program_query.h：179 → 173 → 96。
7. （可选）builder.h 方法按部分收进嵌套类：→ 约 36。

第 3、4 步碰的文件多，容易与在飞的分支冲突，宜单独快速合。

## 拿不准的

- 没有编译。删边清单来自"接收者声明类型＋成员名"的匹配，宏、auto、链式调用会漏；漏判使实际单元数偏高。program.h 的 179 离 188 只差 9，余量小。
- 热路径没有量：RunPrograms::of、calleeOf/calleeOfName、program_query 的 graphOf。
- 回放把"改了哪个声明"按花括号层次归类，只是近似；纯注释提交按现头文件重编数计。
- 改动次数与任务给的略有出入（program.h 这里 26、context.h 14、graph.h 20），口径是 first-parent。
