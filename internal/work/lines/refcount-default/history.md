
## 2026-12-23T17:17+08:00 关卡 C-1216-466（27606bcfa1）：node_of 两条在计数模式转绿（5/5）；补 5 处 incoming 入口、共用施加行收成两处；默认 457 条 0 新红；105ab 合 27606bcfa1

## 2026-12-23T17:17+08:00 关卡 C-1216-450（322541cf51）：tiles/tensor/nn/onnx 对象按新值表示持有与显存块计数；计数模式该族崩溃为 0（V6c）；105aa 合 322541cf51

## 2026-12-24T02:45+08:00 合过待关 4 张核 done 判据（D-1224-11）

- **C-1216-463** 不关（还差）：done「program_form 在计数模式下通过，消毒构建无报告」；其修并入 C-467（枝 lane/C-1216-521-count-mode-free-list @ eafafa0cff，未落）。**谁做**：lane-reds-448；1224-3 落点后，计数模式 `camel_optimize/camel_optimize.program_form`（`optimize.cml std::nvm`）通过 + 消毒/ASan 无报告读数落档即关。
- **C-1216-285** 不关（还差）：done「计数模式下这一族的崩溃为 0」；缺 V6d 余项（D1/D2/D4/D8）与本族计数模式崩溃为 0 的复跑读数。**谁做**：refcount-default 线（lane-graph-fuse，候 C-518 落点后）。
- **C-1216-317** 不关（还差）：done「消毒构建下 tuple_state 与 box_of_a_round 无报告」；缺消毒构建读数落档（C-467 同族不并）。**谁做**：refcount-default 线（lane-graph-fuse，候 C-518 落点后）。
- **C-1216-464** 不关（还差）：done「方案页先过决策；之后裸指针返回新值的核为 0」；缺方案页过决策者（`D:\Temp\c464\plan.md`，lane-loop-delivery 已写）与核清零。**谁做**：lane-loop-delivery（方案页）→ 决策后另派车道清零。

## 2026-12-24T02:47+08:00 关卡 C-1216-467（b90649ff35）：落 1224-3（落点 08d889480ad9，车道合并 b90649ff35，p2=eafafa0cff）；done 读数：d467 两例 autodiff.loop_element_tangent nvm/fvm pass（run 20261224_020226_21852_utvp 134/152）；ASan 无报告（noleak run 013258/013129，带 LSan 的既有编译期 leak 归 C-505/C-464）；计数核对最终 premature=0（n8f8/47wy，leak 22 既有）；program_form Count 绿（opt.camel_optimize run 013538_43376_g3cq，program_form pass；另 3 条 C-521 专属计数红另卡）

## 2026-12-24T02:47+08:00 关卡 C-1216-463（b90649ff35）：与 C-467 同处同修同落（1224-3 落点 08d889480ad9，车道合并 b90649ff35）；done：计数模式 program_form 通过（run 013538_43376_g3cq）、消毒构建无报告（ASan noleak 013258/013129，既有编译期 leak 归 C-505/C-464）、最终 premature=0（n8f8/47wy）

## 2026-12-24T04:50+08:00 开卡 C-1216-542（D-1224-27 裁定，lane-graph-fuse 做）
D-1224-27：持有规则方案按 **R1**（就是设计页 values-memory 第 6 节"帧槽持有其值，最后一次使用后交还"的实现，不是新语义）。裁定：① 结局记录、流的运行各算持有者；② **形参槽拥有**（不保留借用例外；实参在最后一次用到处移交、否则加一，被调者在形参最后一次使用后交还；捕获与常量仍借来，装进持有者时加一；`slotIsBorrowed` 只剩这两种来源）；③ 状态分量退出：移交并清槽；④ 源还留不留＝"这里是不是最后一次使用"，与普通节点同一答案；`RoundReturn` 整个删掉，不换枚举；⑤ 性能对照在工作站做。补两处：**(a)** 非末次更新不能走"运行时看计数"——由计划直接定为复制；先加用例钉住：旧数组更新后仍被读，四个后端都读到旧值；**(b)** prl 上同读一个值、无全局最后使用，等各链结束才交还（沿用 `valueIsForkShared` 做法）。
顺序：lane-graph-fuse 先把手里 5 例 ASan 归因做完；释放点落在计划行/交接/循环状态表/槽覆盖/帧结束五处的不逐个修、由本次改写一并消掉，落在核或模块里的照常开卡；改写＝新卡 **C-1216-542**，分两步合（先普通节点与形参，再循环与流），每步默认模式无新增红、计数模式红数只减不增；S1（C-1216-518）排在其后。O4 十条改期望同意（规则 29 表）；S1 新弄红、底尖计数模式却绿的 8 例单独归因，不混进 122。方案页 `D:\Temp\c518-refcount-plan.md`（未入库）。

## 2026-12-24T04:52+08:00 C-521 一并修掉 17 例（lane-graph-fuse 重跑，暂记本线 history）
S1+C-521 树 `79525d2190`（S1 `89b9c81a27` + C-521 `b254d64beb`+`fb3d25a111`；不含 `bf596f4ec8`；release fast 138 名 run `20261224_043304_14932_rajo`）：**C-521 修掉 17 例**——base 红 12（pass_word、default_inlines、pass_word_rules_empty、var_param.hot_stages_timed_permute、ordered_operators_inline.prl、figure1_pipeline.inline、stream_fuse.through_call.graph、camel_inline.two_level_call.by_camel、camel_inline.order_edge.runs、camel_inline.order_edge.edge、inline_in_a_macro_body.fvm、loop_collect_copy.fvm_and_full_pipeline）＋base 绿 5（camel_optimize.rounds.one_round_is_not_enough、rounds.max_rounds、cxx_isolation.inline_figure1.by_camel、cxx_isolation.paper_figure1.by_camel、stream_diff.unfold.base）。卡面不追写（短卡），归 C-521 归属；不另开卡。仍在红 121 = base 红 110 + base 绿 11（其中 S1 新红 5：trans.macro branch_head_captured_array.fvm、comprehension each.atomic_round_finishes_region.parallel.prl、each.nested_each_marks_from_every_round.prl、compile.ref ref.closure_in_container_control.fvm、compile.stream stream.unfold_sequence；base 排除未注入 6：take_rows_reference、range_function_value.element、each.arrived_completion_order.prl、first.arrived_array.parallel.prl、value.deep_nested_enum.fvm、stream_diff.unfold.opt）。排除 9 = 8 绿 + 1 红（stream_diff.chunks_shapes.opt）。**该 scratch 不含 147ca 的 C-519/C-498 等（tests 仍是 1224-6 之前）**，S1 交回前须换底到含 147ca 的尖重跑 138 定「只记仍红」。

## 2026-12-24T04:57+08:00 关卡 C-1216-449（废：基线 43/43 全 PASS，不改源码；lane-prl-each 报）
基线 run `20261224_044555_58608_mqz3`：树 `147ca17055`、Release、Count、fast、7 计划、`-Backends all`；V7 归 C-449 的 33 条目展开 43 条**全 PASS（0 signal、0 fail）**；9 条 V7 signal 逐名全绿（mixed_loop_answer_gradient.fvm、tail_recursion_branch.fvm、grad_through_stream.refused_by_name、loop_output_times_weight.fvm、open_shape_loop_gradient.fvm、stated_shape_loop_gradient.fvm、with_grad_library_matches_engine.fvm、rules.accuracy_scalar_expm1_rule、rules.accuracy_scalar_log1p_rule）——因 C-467 的 `eafafa0cff` 与 C-521 已在 147ca；不是图持有缺口。按「33 条已无 signal 即停手」：不改源码，枝在 147ca 干净无提交；v6b 撤因（旧 `takeGraphHold` 已删、无可测改善）见 lane 记录。卡按废关；45 条非 C-449 行（40 既有 330 红 + 5 既有无卡红）同条件补读数另报。

## 2026-12-24T05:22+08:00 C-471 关（已由 C-463 修掉、无代码）
lane-rule-engine-b 交回：旧崩 free 栈 `giveBackTracedCount←applyRefEntriesAtPosition←…←invokeFunction←tiles.cmo`，当时已并入 C-463 第 12 条实例，修复 `eafafa0cff`「fix: return a loop round's result and tape entry once」已在基上；当前基无残因，枝 `lane/C-1216-471-gpu-scope-static-agg` @ `147ca17055` 0 笔无 diff。读数：同二进制 Release `c4a497c38bed`，`-Entry gpu_scope.static_aggregate_arguments -GcMode count`（每趟 injected=1），**20 趟独立干净运行全 exit 0**（首 `20261224_045622_36768_3q0l`、末 `20261224_051150_36768_utgm`，每趟 total 31/pass 1/fail 0/skip 30、crashed 0、commit=147ca dirty=0；逐趟 `D:\Temp\c471-20runs.txt`；带建首跑 `20261224_043623_5808_a7az` 亦 pass）；guards 0/0、远端 ast-hashes 6238/0 stale、program-holders 69/35/34、doc-links pass；traces report-only（1989=1988 comments+1 base tip 说明，decides=false）。**关卡**：不新开回归 guard（规则 22/24），不换底重跑（无 diff、无新红）。
