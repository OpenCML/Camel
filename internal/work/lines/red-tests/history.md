## 2026-12-23T20:05+08:00 交回 C-1216-493（lane-stream-s3-fuse，只读，未改受控文件/期望）：334 红表 171/171 归类——A 旧 loop 值/旧解构 71、B last_arr 规则缺位 19、C 循环序列导数 19、D ONNX 12、E 图复制/可达性/内联 12、F 类型层 5、G 旧快照/日志 7、H 单点/工具 26；85 行是旧期望/旧用例形状（A 71 + ONNX C-1210-1324 7 + G 7）；C-1210-1079 并入 1074 族；ONNX 7 行是拒绝顺序；ort_library_gradient 是原生 grad 图边不变量（建议从 1076 拆）；C-1210-1151 一处修 9 行回绿。报告 tmp/c493/report.md、final.tsv、classified.json；建议新卡 6 条（待决策者裁）。只读，不关前无守卫改动。
## 2026-12-23T20:12+08:00 关卡 C-1216-485（4cf29715d0）：mixed_loop_answer_gradient nvm/fvm/jit 三后端 PASS（12/12、18/9）；loop_gradient 53/39/14 其余 14 红在 333 表；prl 异因归 C-494；落批 1223-1

## 2026-12-23T23:22+08:00 关卡 C-1216-448（a33cee6cd8）：基上已收：C-364 的 5612325ecd 无条件入口 clone 已由 a33cee6cd8 修；rq3 点名 8/8 全绿，对 335 new=0，对 331 gone=8；零提交、不占合批位

## 2026-12-24T00:15+08:00 更正旧交回 D 类一句、记导出器修复查证（pin d6cc6dcef5，未合待批）：原 D 类说 ort_library_gradient 红不是导出器错、是原生 grad(loss) 类型不匹配——不成立：splitKernel 新 forward 类型正确，exportBound 选中的 newest 是只继承 __g_822__ 的 satellite（newestOwns=0），cloneStaticSlot 按 graph id 把捕获的 forward 换成旧版本，devirt 后 node 8 类型对不上；改为只收 newest->owns(...) 的程序（exporter.cpp +8/−3）后图边不变量消失。该例仍红但已是具名拒绝 ExportUnsupported: std:struct/is_empty_arr has no ONNX lowering at opset 17（mean 反向 extent_product→fold→last_or），归 C-1210-1076 族 B（设计未覆盖、维持具名拒绝）；点名 11 条 9 绿 2 红均在 335 表，new=0 gone=0。

## 2026-12-24T01:12+08:00 关卡 C-1216-497（3084d16294）：C-497：接收后可达性剪枝（C-1210-1151）；生成物冲突取集成侧重生成（unlisted=0）；落 1223-3

## 2026-12-24T01:12+08:00 关卡 C-1216-501（3084d16294）：C-501：linear.jit_framed loops 期望/读数（按规格改用例）；落 1223-3

## 2026-12-24T01:12+08:00 关卡 C-1216-502（3084d16294）：C-502：linear.loops_in_arms.regions 拒绝句/期望（按规格改用例）；落 1223-3

## 2026-12-24T01:16+08:00 关卡 C-1216-499（d296cd4913）：C-499：导出器 exportBound 只认 owns 程序（d6cc6dcef5，exporter.cpp +8/−3）；changed 82 总 2 红在 335 表 new=0；余红为 is_empty_arr ONNX 拒绝归 C-1210-1076；落 1224-1 d296cd4913

## 2026-12-24T01:20+08:00 关卡 C-1216-503（d296cd4913）：C-503：真回归——分支臂两条调用被分成两链、按计划序排在第二条的 setup 前，第二条调用永不 rendezvous；修 plan_regions.cpp 让臂的 setup 链先于调用（e5cdd239f2，+18/−4）；merge_sort_small.prl 8/8 绿；changed 对 337 表 new=0；落 1224-1 d296cd4913

## 2026-12-24T01:52+08:00 关卡 C-1216-500（3e33319374）：基上已成立：3e33319374（C-502 枝、随 1223-3 落）已把 fixture 改 edit d from p，338 基线内；点名条 20261224_014302_55436_r0a1 在 f6789b1f82 上 PASS；无改动、无期望变化

**12-24 02:30 C-493 归类交回（只读；lane-moved-witness）**：338 表 156 行全部有原因/归属（156/156 在 worker.log 匹配；335→338：14 绿、2 新=exit_type→C-511；相对 337 0 新）。**C-506/C-467 各扣 0**（C-506 changed 2086/2012/68：四求导 68 行 45 仍红、transforms 17 未跑且全归 B/C/H；C-467 只动计数模式 loop_element_tangent，不在表）。四求导 68 = A38/B10/C17/H3；类合计 A71/H24/B19/C17/D12/F5/G4/E2/I2；旧期望 84 = C-498 82 + C-511 2。**裁定**：C-506 不补跑 transforms；**C-1184 11 行改挂 C-1455**（+C 类 2 行=13）；C-363/C-151 4 行开 **C-1216-524**；归属修正 ort_library_gradient→C-1076、export_each_if→C-1156；无新增建议卡。**关 C-493**。明细 `D:\Temp\c1216-493\{report338.md,final338.tsv,red-details.json}`。

## 2026-12-24T02:14+08:00 关卡 C-1216-494（4eb47f9c99）：落 1223-2 4eb47f9c99；loop_gradient.mixed_loop_answer_gradient plan 加 prl 后端，338 表无该行（绿），期望 12.0/9.0 在；按 done 关

## 2026-12-24T02:14+08:00 关卡 C-1216-496（b27d6121ec）：落 1223-2 b27d6121ec；rules.action_wait_inherited 在 rules_actions.plan 且不在 338 红表，wait_pair 新例在；按 done 关

## 2026-12-24T02:20+08:00 关卡 C-1216-493（57fecfd299）：只读归类交回：338 表 156 行全有因/归属（明细 D:\Temp\c1216-493\report338.md）；C-506/C-467 各扣 0；C-1184 11 行改挂 C-1455；C-363/C-151 4 行开 C-524；C-506 不补 transforms；无新增建议卡

## 2026-12-24T02:45+08:00 C-1216-523 归类交回（只读，lane-moved-witness）

report：`D:\Temp\c1216-523\report523.md`，逐行 37 条 `classification.tsv`（CI run 51384399531，337 树 `17691a9caa`；树 `keyed-incremental` @ `3da2fa5906`）。

- **37 = 4 条跨平台 + 33 条 Windows-only**。4 条跨平台归 C-1224-2（Linux 5 已复跑 5/5 PASS，见 release history 02:25；其中 `atomic.nested…` 与旧项 C-1216-425（`b0dac64acc` 已落）同区、`selfchecks.lib_args`/`review_tools`/`runner.timeout` 记 CI 环境差）。
- **33 条 Windows-only 归 11 类，逐类开卡（C-1216-526..536，与 lane 的 N1..N11 一一对应）**：
  - C-526 N1 原生栈 15/16 + 32MiB /STACK（8 行；`static_call_recursion`、`recursion_depth_limit.nvm`、`var_chain_200`、`var_chain_448_terms`、`rules.run_cost_is_measurable`、`rules.attribution_records_without_changing_the_counters`、`python_binding.boundary`、`python_shapes.rank_extents`；与旧项 C-1216-300 同区互引）
  - C-527 N2 扩 C-1216-312：child-cpu `spawnSync` stderr 1MiB buffer（3 行；`trans.macro/function_constant`、`recursive_captures`、`para.core/console_file_whole_writes.prl`）
  - C-528 N3 C++ 测试编译参数（3 行；`rc19_seed70_builds_after_specialize`、`debug.format_failure_cpp_agrees`、`install_diag.plain_entry_loads`）
  - C-529 N4 自检工具延迟加载 `0xC06D007E`（4 行；`facts.self_check`、两个 `tools.unitcache.*`、`op_record.cpp_registration_states_panic`）
  - C-530 N5 camel-db `--dap`/`--run-worker` 启动 + `debugger.index_lookup` 超时（1 行）
  - C-531 N6 tiles `run_compiled` `--devices cpu` 下 `DeviceNotSelected`（4 行；Linux 同传绿）
  - C-532 N7 Windows abort 退出码 vs `expect_signal=SIGABRT`（3 行；`dup_protocol` 0xC0000409、两个 `runtime.invariants.*` 退 3）
  - C-533 N8 超越函数 1–3 ULP（4 行；按 D-1127-173；`autodiff.tuple_state_while_write.fvm`、`benchmarks.rq3.rnn_varlen`、`rnn_residual_one_round.fvm`、`math_scalar_gradient_through_the_library.nvm`）
  - C-534 N9 `native_from.mjs` DOT 转义路径（1 行）
  - C-535 N10 扩 C-1216-308：`rules.from_functions` Windows Release +8/+8（1 行）
  - C-536 N11 `camel-staticcheck.map` 只在 Unix 生成（1 行）
- 口径：`review_tools` CI 两腿 23 checks 3 failed 但日志截掉失败名，本机尖 23/0 —— 按 CI 环境/日志缺明细先记，不新开产品卡；`model_run_mlp` 见 report523（CI 环境/输出行数差）。**归完类：33 条全部有卡或并入既有卡，无只记账产品红**；关 C-523（提交见上条 commit）。

- 02:50 C-498 批次 1 交回并排 1224-4（lane/C-1216-498-old-expectations @ bc3daf8eec99；枝留 9 笔原样，读数已在该尖做过 20261224_024101_27312_qopo）：46 行 = A33+D7+G4 + order_edges_regions.interp/.nvm 2；31 红转绿、14 行无依据未改并各标旧卡（C-1210-1057/1059/1074/1076/1186/1190/1324）、1 行转产品阻断 cc_backward_export.ort（旧 loop 值已正，现停 ONNX 对 append 数组降级缺口 xporter.cpp:4861，C-1210-1076/1190 同族不在其 11 行名单）→ 开 C-1216-537；规则 29 逐条 17 项、AST 12 行重录、guards 0、traces 新增 0；明细 D:\Temp\c1216-498\report-batch1.md。order_edges_regions 2 行按 model.cn.md:111 改绿，语义冲突（repetition.cn.md:35-39 vs 33719193d6）已报决策者裁；若裁 repetition 为准则回退这两例并开产品卡。余项四求导计划 A38 等下一批。

## 2026-12-24T02:49+08:00 关卡 C-1216-523（b58c8c9c9f）：只读归类交回：37 = 4 跨平台（归 C-1224-2）+ 33 Windows-only 归 11 类，逐类开 C-1216-526..536（N2→527 引 C-1216-312、N10→535 引 C-1216-308、N1→526 与 C-1216-300 互引）；无只记账产品红；明细 D:\Temp\c1216-523\report523.md

- 03:00 D-1224-15：C-524 的 ref 两行现状=旧期望+产品两点（C-361 9b22bde482 边种迁移漏改测试；order pass 丢 alueModes；同键 std::unique 去重会漏边）；isHandleType(T&) 已 true，D-1224-14 的“修 isHandleType 一族”撤回。期望按 model.cn.md 5.2 边种写死并数全部边种，由 lane-prl-each 在 C-524 枝做；产品修 valueModes + 去重按 esource_semantics.h “合成更宽一种”；GIR 若 dges=[] 属漏边先修并查起笔；state::set 只写记 RMW 的过约束另开低优先卡 C-1216-538，C-524 期望 set→set 只断言先后。

## 2026-12-24T04:06+08:00 dm/C-1216-496-rules-actions-red 存档后删（D-1224-21）：枝上两笔 `655f3b153b`、`19a3006b81`（`fix: give a rule's two sides one result type`，base `1b2203322a`，24 files +402/−50）是同一件事的早一版：同样加 `RuleSidesResultTypeMismatch`（0x000252）诊断、`rules.plan.toml` 增例、`err_rule_sides_result.cml` 在；与 22:58 落地的 `b27d6121ec`（lane 尖 `98af5c9f2c`，同父 `1b2203322a`，44 files +682/−169）同题。两笔不是 integration 祖先、其内容被该落地取代（唯一不在落地里的 `rule_templates.cpp` 改动是早版实现位置，落地改为 `rule_templates.h`/`ruleset_tag.h`）→ 本地存 `archive/C-1216-496-rules-actions-red-19a3006b81`，远端枝已删。

## 2026-12-24T04:40+08:00 关卡 C-1216-519（D-1224-25③，决策者看过无问题）
C-1216-519（C-503 复查：chainsInRunOrder 顶层也按层级排、去掉按编号的例外）与 C-1216-498（334 红表 85 行旧期望/用例形状）同在 1224-6 落：批尖 `630869a26772`、落点 `147ca170559c06075057aea1c1660e09bc6b96f4`（p1 `01ff8032f331`、p2 `630869a267`）；批内 `7e76d170a0`（p2 `63f22749c2`=C-519 pin）、`61896b1475`（p2 `301945d71b`=C-498-b3 pin）、`557e3786d5`（p2 `fb3d25a111`=C-521 pin）；三 pin is-ancestor rc=0。C-498 早先 b1/b2 已落 1224-4/1224-5。两卡按 done 关。

## 2026-12-24T05:00+08:00 第 340 次晋级：new red 两条 → 开卡 C-1216-543 + 卡表认领
340（job `20261223-203637-147ca170`，tip `147ca17055`，--publish）05:57:18Z 完：9704 例、**121 红、2 new、0 new crash、0/0 超时重跑绿**；`[done] new red` → 未发布（develop 仍 `bdc37b388a`）。339（156 行）→340（121 行）：**消掉 37、新 2**；5 条按已知收下（compositions.grad_of_grad_quartic.fvm/nvm、grad_vmap_f.fvm/nvm、modules.graph view_node_count_builds）。新 2：`tools.debugger debugger.explain`、`debugger.explain_opened`（exit 1、无 signal；stdout 2.4KB/1.8KB、CPU 0.17–0.24 s、无 stderr，不像超时/负载）；339..147ca 内 `src/tools/debugger`、`test/cases/tools/debugger`、debugger plan 无改动 → 候选为编译器/记录侧变或环境。开卡 **C-1216-543**（red-tests）并在 `internal/reports/2026-12-21-promotion-reds-cards.tsv` 补两行认领（C-1216-543），推 docs 后在含认领的尖上复跑晋级。

## 2026-12-24T05:22+08:00 C-530 读数 + C-543 范围扩到 4 条（疑 C-519）
lane-prl-each 在 `b57d003bff`（`61395ed2c9` initialize + index slow/300000，基 88be）跑整份 `tools.debugger`（run `20261224_050815_57160_8jap`）：18 条 **14 pass / 4 fail**，无 signal/无 timeout。`debugger.index_lookup` **pass 589.1 ms**（新 slow 条 300000），其余 dap_* 13 条 pass。**4 fail 全在行号/停点/帧归属，非启动因**：`debugger.explain`（1/21）与 `explain_opened`（1/18）= C-543 两条，唯一失败检查是 `continue` 后同线再停（65:13→65:5 / 67:13→67:5），无 `Program finished`；慢条 `debugger.dap_frames`（18/102）、`debugger.cli_session`（16/57）同族（next 落线错 folded.cml:24:16 / 17:13 代替 18/19/25、arm 名 `big` 不在帧、bt `pick:18:19`）。线索：339 不含而 147ca 含的 **C-519 `73b4d0d27e` Order every region's chains by precedence level**（`src/stdlib/std/exec/plan_regions.cpp`）是这批里唯一改执行链顺序的；C-521 Match 生命期对不上。C-543 范围扩到 4 条（dap_frames/cli_session 340 fast 未跑到、基线需在 147ca 前点绿），换绑 lane-prl-each；C-530 换底 `ad53593185` 复跑后交回（其余 14 条绿 + 4 条归 C-543）。

## 2026-12-24T05:35+08:00 P6 审计裁定（D-1224-29）与归档
- 发现 1（文档冲突）不成立：现尖 `language/04_execution_model.md` §4.8“故障”已写“被放弃的轮不再往下走，正在执行的节点跑完”，与原则一致；审计读旧版。不改。
- 发现 2（覆盖变弱）：开 **C-1216-553** 补回 `fault_stops_rounds_above`/`race_the_lowest_fault_wins` 两断言；口径=只写规则定死的（报出下标最小的故障、下标更小的轮一定开始；更大下标未开始的不再开始仅单线程后端断言、prl 不断言启动轮数）。
- 归档：两张 tsv 原件（`2026-12-24-p6-audit-full.tsv`、`-files.tsv`）已推归档仓库 `Camel-Archive` `main` `cc697ab65c`（`internal/reports/` 同路径），本仓 internal 只留审计页一页；页内已改路径并加补记。`internal/` 文件数不再被三张审计产物占满。

## 2026-12-24T05:45+08:00 D-1224-31②：调试器 4 条不改期望，先答两事实
决策者对 C-543 的定法：**先不改期望**；先答两事实——① 四条各自期望与实际的**停点次序**；② **`chainsInRunOrder`（`plan_regions.cpp:1242`）排出的表 nvm 与调试器读不读**。规则：图留有选择时，单线程执行和单步按计划原有次序（贴着源码），**按层排只为 prl 让第二个调用早些可取**；若 nvm 或调试器读的是按层排的表，修法是把按层排限定给 prl 用（不是改期望）；若四条不是次序问题而是行号/帧归属错，按缺陷修。已转 lane-prl-each。另 D-1224-31①：docs 批按 D-1224-29 改，并把被 340 取代的旧晋级红表与记录归档，internal 降到 295 以下。

## 2026-12-24T05:38+08:00 C-530 交回收下并排 1224-10
lane-prl-each 交回：枝 `lane/C-1216-530-db-initialize`，基 `ad53593185`，HEAD `bf29d11c85`（`08cf647271` main 开头 initialize；`bf29d11c85` index_lookup tier slow/timeout 300000）。现尖复跑 run `20261224_052010_59244_xbbt`：18 条 **14 pass / 4 fail**、无 signal、无 timeout；`debugger.index_lookup` **pass 637.2 ms**；4 fail（explain/explain_opened/dap_frames/cli_session）归 C-543、非启动因。Windows 0xC06D007E/60s 不能具名 → 照 C-529 Linux-only 留环境/CI（卡不关，等 Win 验）。规则 29 无期望改动（只 main 初始化与 plan 的 tier/timeout）；guards/AST/traces 不涉（两文件）。**已交 merge-seat-1 排 1224-10 单枝小车**：编译照跑、推送等 `fsh-dev@a56e4fae9d` 落进 integration（D-1224-32；05:31:11 fast lane 记其 overtaken、未落）。C-543 枝从现尖另起 `lane/C-1216-543-debugger-stop`（已改绑 lane-prl-each→C-1216-543）。

## 2026-12-24T05:47+08:00 C-543 事实②、B 定法与 C-512 单枝优先（D-1224-30/31②/33）
- **事实②**（lane-prl-each）：`chainsInRunOrder`（`plan_regions.cpp:1242`）返回链号次序，唯一调用者 `chainContiguousOrder`（:1299）在 `emitRegion` 逐链发 step，并把节点 `order` 交 `buildExecPlan`（`exec_plan.cpp:4845-4850`）重建 `plan.topo`；nvm `nodevm.cpp:928-933`（及 `1983-1986`）与 fvm（`fastvm.cpp:215/234`、`compile.cpp:112`）读 `graph->execPlan()` 的 topo；调试器不直接读表，`DebugCore::beginRun` 装 `ExecutionObserver`，读到的是 nvm/fvm 按同一 topo 走出来的到达次序（间接读）；无后端键、build 早于 executor。
- **决策者 D-1224-31②**：不改期望；单线程/单步按计划原次序（贴源码），按层排只给 prl。**B 最小形状已确认**（lane-prl-each 已写在 `lane/C-1216-543-debugger-stop`，自 `4b72edcc0f1d`）：4 文件 +70/−9 —— `exec_plan.h` 进程级 `parallelPlanChains` 标志 + `invalidateExecPlan` 声明；`exec_plan_store.cpp` 标志实现与 invalidate；`plan_regions.cpp` 顶层 `byLevel = region.parent >= 0 || parallelPlanChains()`（默认恢复原链号次序）；`prl_sched.cpp` 在 join/keyedEach fallback 判定**之后**置标志、对 `collectReachableGraphs` 每图 invalidate 后按层重建、RAII 清（fallback 仍走原次序 plan）；无存储键、无第二份 plan；prl 之后同进程别的后端不再跑同一图（风险在交回写明）。`rnn_residual`/`63f` 不碰。147ca 前点基线 4 条在车道树 detach `147ca17055` 跑（只作归因）。
- **C-512 内部错误**：ckpt 例 `modules.ckpt/type_directed_map_unzip_and_ordered_fold` 坐实 `UnknownInternalError: typeof(first_leaf(r, s)) has no type`（tree.cml:81:39），决策者 D-1224-30 点名 lane-fmt 在 C-525 里验证修（元组已知位置数时逐位置走、i 绑该轮编译期值；算不出才 kAnyRound）。**D-1224-33：先单独成枝交回、随最近一批落**（`lane/C-1216-525-static-loop-typeof`，基 `4b72edcc0f1d`），C-525 主枝（tags 绑定）随后；撤 C-552（树例归 C-512/C-525）。lane-frontend-typing 基 `1aa2cd416c` tree 例绿（run `20261224_052632_6720_5agv`），枝上红 → 按“基绿枝红”定：不回退 builder 回退，等 C-525 单枝 pin 换底验证；已改绑 C-1216-515 `lane/C-1216-515-checker-operand-record`。
- 另：`fsh-dev@a56e4fae9d` 05:44:57 落 `fbd4703e486d`（`Merge fsh-dev into integration`）；1224-10 推送闸开。

## 2026-12-24T05:57+08:00 C-543 事实①（147ca 原文）与归因
- lane-prl-each 报：147ca 单条（run `20261224_053506_56968_v1xy`）与 bf29（xbbt）原文一致；四条在 147ca（含 C-519 `73b4d`）上**全红**，run `20261224_054904_39036_fysx`（tip 147ca17055，release，tier all，4 条 0 pass/4 fail，无 signal/timeout）。
  - `debugger.explain`：期望 `explain.cml:65` 只停一次、continue 后 `Program finished: completed (exit code 0)`；实际 `Stopped (breakpoint) in show<() => int> (tail call, 3 frames replaced) explain.cml:65:13` → continue → `Stopped ... explain.cml:65:5`（无 Program finished；1/21 fail）。
  - `debugger.explain_opened`：期望 `explain_opened.cml:67` 只停一次→finish；实际 `67:13` → continue → `67:5`，无 Program finished（1/18）。
  - `debugger.dap_frames`（fvm/nvm 同）：期望 stop `15→17→18→19→17→24→25→main:30`；实际 `15→17→24→17→18→19→17→24`（逐条：expected pick:18 actual pick:24；19→17；17→18；24→19；25→17；main:30→24）。到实际 `pick:24` 时 `big` 未求值 `["3","4",null,"<not evaluated>"]`、hover 12 得 undefined——arm 尚未执行的后果，非帧/行归属错。
  - `debugger.cli_session`（fvm/nvm 同）：期望 stop `main:29:13→pick:15:18→pick:17:18→pick:18:19（取 arm）→geo::scale:6:18（函数断点）→finish 回 pick:19→bt #0 pick:19 #1 main:29 #2 __root__`；实际 `main:29:13→pick:15:18→pick:17:18→pick:24:16→pick:17:13→geo::scale:6:18`，finish 仍停 `geo::scale:6:18`，bt `#0 geo::scale:6:18 #1 pick:18:19 #2 main:29:13`，locals 只有 x，`print big` → `'big' is not a name of this frame.`（16/57）。
- **归因**：四条都是**停点次序**——`&&` 左式 `n > 1` 所在链（行 24）被顶层按层排到 `pick` 的 arm（18/19）之前；后续行/帧差异是停点错位后果，非行表/帧归属错。B 修法（共享表恢复原链号次序 + prl 运行时按层重建 plan）与 4 条复测在跑。

## 2026-12-24T05:54+08:00 C-537 交回收下（排 1224-12）
lane-moved-witness 交回：枝 `lane/C-1216-537-onnx-append-export`，pin `75228814d38a`，基 `ad53593185`（读数基；现尖 `a32ceaf98c` 未再追，range-diff `c2262eaf16 = 75228814d3`）。产品修复 `src/compile/src/gir/builder_control.cpp` +19/−6：`emptyInitial` 恒 false → `collectLoopAppends` 不认 append 收集；新增隐式状态（`j>=forceStates`）以 append 元素/`with` 输入为 collection（状态数组仍作 loop 后读值、exporter `stateIsTheCollection` 所需）；`wrapped` 改 `stateTypes.size()+collected.size()>1`；`exporter.cpp:4861` 拒绝未改。
- 目标：run `20261224_052309_28444_s9og`，`cc_backward_residuals.nvm` PASS、`cc_backward_export.ort` PASS，2/2。
- changed（run `20261224_053348_31604_x5vh`，基 ad535 对 340 表 121 行）：total 6609/pass 4008/fail 20/skip 2581；**reds=20 全在 340 表，new=0**；首趟 changed 相对 338 的 9 条新红（首版中间提交带入：单隐式状态 loop 值成 tuple 读取错位；非 C-498 旧期望行、不在 340 表）全由同一终 pin 的 `wrapped` 修正消掉（8 条终 changed PASS，`benchmarks.rq1.c0_markov_chain` 在聚焦回归 `20261224_045220_30672_f8d0` 6 计划 150 条 0 red PASS）。
- 规则 29：无任何期望/desc/golden/用例改动；30：collection 判定只在 `collectLoopAppends` appended-shape 分支一处（复用 `isEmptyArrayLiteral`），无第二套 append lowering、未删旧路；guards 0 超线；AST `20261224_054917_17260_utxq` exit 0、doc-links 0；traces 0（1 commit/1 file/10 comment lines）。未推未合；换底时取消自排队 run `17024-20261224050114`（-Cancel，不作读数）。**排 1224-12**（1224-11 = C-542 第一步 + C-525 typeof 单修，先落起晋级）；枝保留。判定补充（lane-moved-witness 核对）：见证行=`cc_backward_export.ort`（companion `cc_backward_residuals.nvm`，338/339 红、340 已绿）；done 的“对 338 表 new=0”亦成立（20/20 同时在 338 与 340 表）；卡面/报告无 `witness` 一词。

## 2026-12-24T06:40+08:00 C-553 故障断言交回（f6f8d87a0e；进 1224-12）
lane-moved-witness 交回 `lane/C-1216-553-fault-assertions` @ **`f6f8d87a0ed070621e906312550dad9bb31e8a82`**（基 `a32ceaf98c`；5 文件 +90/−9，test-only；相对 `fe577b0da5` 仅 `test/plans/feat/parse/golden/ast_hashes.txt` +3/−2（重录 3 个 `.cml` 行，AST 6245 行、+1）与说明多一句）。按 D-1224-29 恢复/补回断言：`fault_stops_rounds_above` 旧 round-60 场景补成新 case `fault_stops_rounds_above_starts.cml`（64 轮、round 60 `StopAt60`、>60 `AboveFault`）；`race_the_lowest_fault_wins` 每轮起跑打印；prl 只断报出最低故障、**不断启动轮数**，启动集合/计数（61）与“更大下标不再开始”只在 nvm 断。**读数**：target run `20261224_063007_60256_350g`（同 plan `-Entry` 5 条，`-Build release -Jobs 8`）5/5 PASS（`race…parallel.prl`、`race…serial.nvm`、`fault_stops…parallel.prl`、`fault_stops…starts_below.nvm`、`fault_stops…starts_below.parallel.prl`）、reds 0；changed run `20261224_063518_34344_nrwk`（`-Changed -Build release -Jobs 8`，5 changed files）：total 357/pass 221/fail 0/skip 136、reds 0，对 340 TSV（120 数据行）**new=0**；AST check `20261224_063858_49884_no4o`：6245 files、0 stale；guards 0 above/0 over/0 unreadable；traces 0、doc-links 0。规则 29 表五条（原→新→依据 D-1224-29；原 `fault_stops…parallel.prl` 加 `"reported: round 0 faults"`、原 `race…parallel.prl` 加 `"round 0 started"`；新增 nvm/prl 三条如 pin 所述；**无放宽**，现有断言只增未删；旧 prl 启动计数按裁定迁单线程）。规则 30 不适用（纯 test）。**进 1224-12**（第 3 条）。

## 2026-12-24T06:37+08:00 C-539 收窄内联计数闸交回（77e4d4e95d；进 1224-12）
lane-rule-engine-b 交回 `lane/C-1216-539-inline-count-gate` @ **`77e4d4e95da8033b1499b3cd221ff82c50f5fbbb`**（基 `ad53593185`；只改 `src/stdlib/std/fvm/compile.cpp` 一处 +15/−6，树干净）：`countRowsMustRun = collectorMode() == CollectorMode::Count || allocatorChecks().checkCounts || allocatorChecks().printForeignResources;` 且 `inline = enableInlineOperators && (!countRowsMustRun || plan.refActionsAt(i).empty())`——只有会读/拥有计数值的 rows 才留闸；inline map 只有标量算术与 `len_arr`，这些位置的 rows 是 give-back，Count 下 zero 即释放，marking 下 count 不拥有生命周期。**三例内联指令数**（规范化 FUNC 地址后逐行比）：fannkuch-redux `--arg n=7` 无闸 44 / 现闸 10（少 34）→ 收窄 default 44、count 10；merge_sort 23 / 0（少 23）→ 23、0；state_in_place 55 / 18（少 37）→ 55、18；合计 122 / 28（少 94）→ 122、28；收窄 default 逐行=无闸、收窄 count 逐行=现闸 count；指纹 无闸 `e3d93e5d77bd`、收窄 `65bbfc3d7dd7`（测的是提交内容）。**读数**：changed run `20261224_061408_4944_qo36`（commit `77e4d4e95d`、dirty=0、fast）：total 1154/pass 618/fail 5/skip 531，**5 红全在 340 表（linear.loops 2、linear.loop_collect 1、trans.cpp 1、runtime.block_scheduler 1），new=0、new crashes=0、timeout=0**；guards 0 above/0 over/0 unreadable；AST `20261224_061303_44112_anvt` exit 0；traces 1 commit/0 trace。规则 29 无期望/描述改动、无放宽；规则 30 无 `src/compile` 记账改动、条件仍只在一处。原候选三例（classic/fannkuch:31、merge_sort_pure:32、macro-reads-config:20）均为 base 上既有类型错，未修未扩卡，已一行一条入 handoff。**进 1224-12**（第 6 条）。

## 2026-12-24T06:53+08:00 C-538 state::set 访问方式交回（4a5a11dd9b；进 1224-13）
lane-p6-audit 交回 `lane/C-1216-538-state-set-rmw` @ **`4a5a11dd9b5d27b6db0dc23c974fcc97da496dcd`**（基 `83119b8dbb`；一条枝干净）。**改**：`src/stdlib/state/module.cpp` `state:set` 的访问 `ReadModifyWrite`→`Write`（结果仍 `Same` 操作数 1；模块头注释改 write；原子操作 RMW 不动）；`src/compile/src/gct/builder.cpp` `resourceSignatureOf` 的句柄形参 `uses var` 由统一 RMW 改 `Write`（非句柄外部/对象资源保持 RMW，注释写明原因；ambient 分支未改）；`ref.plan.toml` 新增 `ref.state_set_is_a_write`（`inspect --ops` 钉 `write handle state:{1,2}Ref` 前缀），`ref.unrelated_order` 说明删旧 RMW 解释、断言未动；`effects_syntax.plan.toml` 的 `source.declared_resources` 期望 `rmw handle`→`write handle`（`consume` 体不读句柄，旧值本身过约束），desc touch→write。**规则 29 表**：`ref.unrelated_order` desc（删过时解释）、`source.declared_resources`（原 `rmw handle` → `write handle`、desc 原文→ write；依据 `docs/design/release/reference/evaluation.cn.md:162`、`docs/design-principles.cn.md:163/168`、`evaluation.cn.md:230` 与 `resources.cn.md:120`；未放宽断言、未改 `known_fail`/`baseline.json`/用例）。**读数**：目标点名 4/4 PASS（run `20261224_053438_34780_r0vu`，中间 pin 92a5d06fa2）；GIR 最终 pin（run `20261224_064700_55048_iqhu`）：`N0C -> N0E ORDER`（两次 set 无多余 SYNC）、`N0E -> N10 SYNC`（set→get 仍同步）、`apart`（N05/N07）无 ORDER/SYNC；changed3（pin 4a5a11dd9b，基 83119）55 fail 对 341 表（对 6215）**new=0**（GIR set→set ORDER、set→get SYNC；effects `source.declared_resources` 已迁 write 并通过）；AST/guards/traces 全过。**换底口径**：`7d5fbaac3b` 自 `83119b8dbb` 只多 `camel-remote.ps1`+自测（工具非编译输入、不动 src/test），**以 83119 交回、不再换底重跑**；进 **1224-13**。

## 2026-12-24T08:22+08:00 C-538 回改一处（D-1224-58；原车道 lane-p6-audit 接）
`state::set` 的算子登记改成只写是对的、**保留**；但 `uses var` 写在句柄形参上不能一律记只写。理由：`uses var c` 在有函数体的函数上照样可以先读再写（`func bump(c: int&) => int uses var c { 读 c、加一、写回 }`），子句只说会写、没说不读；调用者按子句算就得按读加写算。现记只写导致：不写子句→推断读改写、前一次写出故障后 `bump` 不执行（evaluation 第 6.9 节）；写上子句→只剩先后边、前一次写出故障后 `bump` 照样执行——同一函数补一行子句换行为；同文件里外部资源仍记读改写原因正是可能先读，句柄没有不同。**改法**：`src/compile/src/gct/builder.cpp` 里 `var` 子句对两种资源一律记读改写；只写只由算子自己的登记说明；**恢复 `source.declared_resources` 的旧期望**（C-538 那笔的 desc 原 `rmw handle`→`write handle` 回旧）。**新用例**：`bump` 写子句与不写子句两种、前一次写都出故障、两种都不得执行 `bump`；四后端；**先在 `8a7a91d884` 上跑红再改**。进 1224-15。

## 2026-12-24T09:44+08:00 C-543 交回（pin 96fc6a3a9e）
lane-prl-each 交回 `lane/C-1216-543-debugger-stop` @ **`96fc6a3a9e`**（基 `2818bb25a4d2`；两笔 `fb2316dbe7` 规则、`96fc6a3a9e` 镜像事实与结构用例；`plan_regions.cpp` +107/−23、`bcdump.cpp` +162、`fork_mirror.plan.toml` +35；无 `internal/work` diff）。
- **判据 A**：结构用例 `prl.fork_mirror.second_call_at_first_call_head`（mergesort 两次递归调用在 chain2/chain4，只断言 FORK `head=2` 且 `target=4`，不锁总数）；`test/plans/feat/para/fork_mirror.plan.toml` 3/3 PASS（`20261224_092730_60208_c1jm`，574 ms）。
- **D-1224-47① 复核（`test::fork_mirror`）**：旧发 FORK、新不发者 17 条（show 2、`__g_730__` 2、main 9、range_count region0 1、mergesort 2；region4 0→1 不变），全部不含 call/mark/native/loop/each；新发 3 条 = main new2（call `ramp`）、main new8（call `churn`/`blocksAfterCollection`）、`__g_730__` new4（facts 空）；净减 14 与 dropped=fork 一致。未发原因：前驱未完成/被 pending chain 压住（show 旧4、旧10，main 9 条，range_count 旧7，mergesort 旧5/9）与 `__g_730__` 旧2 链边界重切（旧 a32 的 PLAN 无计划链可取，旧两项留 new2/new3 均空 facts）；表 `D:\Temp\c543-lost-chains.md`。lead 按 47① 接受，不改发射器、不退回按层。
- **`MIRROR fork head` 取法修正**：旧 `chainOfItemNode` 走 `regionChains` 与 `plan.topo` 链头对不上、head 偏到后来的链；改按 `plan.topo` 的链头节点映射（test-only `MIRROR forkdebug` 诊断行不进断言）。
- **changed（Release，`-ChangedBase 4b72edcc0f1d`，bcdump 选择面 10 计划）**：`20261224_093554_56888_2irj` = 761 total / 735 pass / 7 fail / 19 skip / skippedByBuild 17；7 红逐名均在 341 表（`linear.loops` 的 `loops.hof_compact_element_view.nvm/.fvm`、`loops.discrete_loop_state`、`linear.loop_collect` 的 `loops.collect.shapes.nvm/.fvm`、`trans.cpp::narrow_argmax`、`runtime.block_scheduler::the_block_answers_through_a_scheduler`），new=0。读数在换底前 `45dbe315a0` 取；换底后三个文件与 `45dbe` 逐字节同（provenance 如实）。
- **自查**：guards 0、traces 0 (exit 0)、doc links 无断链、无 `.cml` 改动（AST 未触及）、无旧期望/旧说明改写（规则 29 只新增条目）。

## 2026-12-24T09:50+08:00 C-532、C-536 交回（lane-fmt）
**C-532** `lane/C-1216-532-abort-signal` @ **`b11d479552`**（基 `67f849be3999`）：`test/tools/run-tests.mjs` 新导出 `signalForExpectation` —— 只在 `expect_signal` 里把 Windows 中止退出码 3（CRT abort）与 0xC0000409（fast-fail）读作 `SIGABRT`；已报告信号优先，超时/未启动无信号，POSIX 退出 3 不映射；新增 `test/tools/abort-signal.test.mjs` 与 `selfchecks.plan.toml:selfchecks.abort_signal`（fast）。target run `20261224_085918_20548_r59r` 4/4 PASS；changed `20261224_092524_52580_m6fd` 26=25/0/1（1 条无关宿主 skip），对 341 表 new=0；AST/plan-fields 0；guards 0；traces 0；规则 29 只新增条目。尾巴：三条 Windows 中止负例在真实 Windows 的接受度与 stderr 仍未实跑。
**C-536** `lane/C-1216-536-link-map-skip` @ **`fb74bb2822`**（基 `2818bb25a4d2`）：新增 `test/tools/have-staticcheck-link-map.mjs` 探针（win32/darwin exit 1 带因、非 Apple UNIX exit 0，可传平台构造）；`static_link.plan.toml:staticmethods.link_readings_have_no_compiler_or_std_objects` 加 `skip_unless`；未动 CMake、不迫 `ld -r/nm/ar`；desc 加跳过说明（未放宽断言）。target `20261224_093357_38824_3tbm` 2/2 PASS（Linux 真跑 link readings 21.88 s）；changed `20261224_093656_56652_jssx` 7/7、new=0；AST/plan-fields 0、guards 0、traces 0、doc-links 0。尾巴：真实 Windows 上 skip 原因未实跑。

## 2026-12-24T10:17+08:00 C-555 交回（pin 84436e9b09；进 1224-16）
lane-stream-s3-fuse 交回 `lane/C-1216-555-attempt-marked-call-slot` @ **`84436e9b09`**（基 `26a801a2d8`；只改 `src/stdlib/std/macro/eval.cpp` +7；树干净、未推）。**根因**：计划排了生产者且它执行了；`n=0` 时除法节点在 `frame.set` 前抛 division-by-zero、`executeNode` 记 fault、该节点值写入被跳过（release 的 `-1` 是 `executeFunction` 把 boundary fault 转成的错误值），`executeGraph` 末尾仍无条件 `readRuntimeGraphReturn`，读未写返回槽 `idx=2`。**修**：`MacroEvaluator::executeGraph` 尾部 `readRuntimeGraphReturn` 前加 `if (frameHasFaults(*frame)) return NullSlot;`（同 NVM `nodevm.cpp:2447`）；不碰 `Frame::get`、无规则 29 行。**引入笔** `8484d5fff1`（12-22）：`8484^`=`2f2c9501ef` PASS（run 20261224_074504_54196_k7uj）、`8484` FAIL（run 20261224_081900_60356_by3j）、`0c681053f4` FAIL（run 20261224_072336_46872_dojo，排除 C-198 S5/C-542）。
- 新基目标 debug：`attempt.macro.marked_call` PASS 458.12 ms（run 20261224_100354_19732_4w20，exit 0）。
- 6faf 基 debug attempt+macro 全跑 run 20261224_094803_59176_kwjd：183 条 pass175/fail6/skip2/signal6；6 fail 全是既有 JIT `retainBorrowedGraphReturn` 读 `choiceSlot`（C-1216-561），macro 0 红。
- 6faf 基 changed Release run 20261224_095342_30824_gpo5：1376 total=1364 pass/8 fail/4 skip；8 红全在 341 表、new=0（`eval.cpp` 6faf→26a801 逐字节同，沿用 provenance）。
- AST run 20261224_095627_33832_z90o PASS；guards 0 above/0 over/0 unreadable；traces 1 commit/0；doc-links 0。

## 2026-12-24T10:17+08:00 C-538 返工交回（pin 2cefd0f1bf；进 1224-16）
lane-p6-audit 交回 `lane/C-1216-538-var-clause-read-write` @ **`2cefd0f1bf602dc8bef848e86557927ba3a95e26`**（基 `8a7a91d884`；4 文件 +59/−10：`src/compile/src/gct/builder.cpp` + 用例/plan/ast_hashes）。**改**：`uses var` 写在句柄形参上先读再写；`state::set` 只写保留。红跑 4/5（期望 `declared 20` 得 `declared 99`），修后 9/9（run 20261224_094600_52544_siqb）；GIR run 20261224_094707_51808_j475（N0C→N0E ORDER、N0E→N10 SYNC）；changed Release run 20261224_094803_44768_i9gh 5308=3375/18/1915，18 红全在 341 表、new=0；AST 6252 read 1 missing→0 stale；guards 0；traces 2/2/0；doc-links 60；规则 29 只恢复 `source.declared_resources` 的 rmw/touch。

## 2026-12-24T10:17+08:00 C-512 收尾交回（pin 0822689889；判可关；进 1224-17）
lane-fmt 交回 `lane/C-1216-512-tags-comment-verify` @ **`0822689889`**（基 `26a801a2d8`；只改 `src/compile/src/gir/builder_generics.cpp` 注释 +2/−3：删 `StaticTags` 已删后残留的 “static `typeof` over field `tags`…”）。`inferTypeOf` 仅余定义 + `pendingGeneric/noMatching` 窄回退；`StaticTags` 全树 0 引用；静态轮次 typeof 只 checker 记、builder 读一处；tags 结构类型只走 C-525 共用函数。
- 6 计划目标 Release run 20261224_100147_56852_e068：280 total=229 pass/0 fail/50 skip/xfail 1（`modules.graph/view_node_count_builds`）；`typeof.static_rounds`、`static_loop_head_tags`、`static_field_tags` 5/5、`compile.tags`、ckpt 例均过。
- changed Release run 20261224_100759_60164_21ai：5159=3254/18/1887；18 红逐名全在 341 表、new=0；AST/plan-fields exit 0；guards 0；traces 1/1/0；doc-links 0。规则 29：无期望改动；规则 30 已核。

## 2026-12-24T11:06+08:00 C-527/528/534 快车道落点 `859aef535a`（pin `d96b78ffe1`）
lane-exec-unify 交回 `lane/C-1216-527-528-534-test-tools` @ **`d96b78ffe1`**（基 `26a801a2d8`；5 笔，只 6 个 `test/` 文件：`test/cases/compile/native/native_from.mjs`、`test/cases/modules/install_diag/plain_entry_loads.mjs`、`test/plans/feat/tools/selfchecks.plan.toml`、`test/tools/child-cpu.mjs`、`test/tools/child-cpu.test.mjs`、`test/tools/cppexec/run.py`）。C-527：`child-cpu.test.mjs` 新用例 12 在有工具环境真跑（12/12、stderr 2097169 bytes、exit 7），缺安装环境整组 12 skip、退出 0——环境防误报、非放宽；`selfchecks.child_cpu` 宿主 12/12。C-528：Windows 链接标志按平台/编译器族、fixture 入口 `_WIN32 __declspec(dllexport)`、`run.py` 的 `-ldl -lpthread` 仅非 Windows；四条 Windows 计划全 PASS。C-534：DOT 双反斜杠路径归一化正/负构造；`native.from_uri_builds_the_same_graph` PASS。宿主六条 run `20261224_105825_46880_r0pf` 27=6/0/21（0 red）；guards 0、AST 0 .cml changed、traces 5/5/0、无期望改动。
落点 `859aef535a`：merge `45624b6dd4`（p1=`b0b20e86a1`、p2=`d96b78ffe1`）→ 生成物 `3694b08c73`/`859aef535a`（`test/selection/coverage-table.json` 1 行，新用例使覆盖表用例数变）；快批无编译、总 214.1 s、self-test exit 0、guards 0/0、moved 9126→9126（0 变）。前一轮 16c 因 `child-cpu.test.mjs` 用例 12 在旧安装上 127≠7 整批原子退回（`D:\Temp\merge-seat-1\batch-1224-16c.log`），故新增无工具 skip 保护。

## 2026-12-24T03:28+08:00 C-511 落点关账（pin `e1e027f3ed`；落 `4976788891`）
lane-frontend-typing 的 `lane/C-1216-511-exit-type-seal-negative` @ **`e1e027f3ed`**（17 文件 +100/−242）随批 `35a9ada3ae0b` 于 03:28 并入 `4976788891`。changed run `20261224_022152_40124_k0a3`：10036=6089/87/3859；87 红对 337 表 87/87 命中、new=0；`runtime.exit_type` 19/19 PASS；预检 `20261224_020325_38760_p3py` 19/19。现 341/342/343 表无 `runtime.exit_type` 行；`ExitTypeMismatch`/`GraphExitTypeMismatch` 引用 0、registry 0x0001AE 标退役不复用；`graph_edges.cpp` 走普通 `report(...)`、`pass.cpp` 特例删、`graph_exit_type.h` 删。改期望（依据 D-1224-8/C-514/`graph-editing` 6.4、7）：`test/plans/feat/runtime/exit_type.plan.toml` 的 `float_declared_array_returned`、`int_declared_float_returned` 由 `negative`/`expect_exit=1`/`expect_diagnostic_name=RuntimeDiag::ExitTypeMismatch`/`expect_output_contains` → `behavior`/`expect_exit=0`/`expect_stdout_contains=["[refused] GraphInvalid: Runtime graph 'target' breaks its edge invariants (1 violation(s)):", "the value the graph 'target' hands on has type 'float[2]', and the graph declares 'float'"]`（int 例同形 `'float'`/`'int'`）；两个 `test/cases/runtime/exit_type/*.cml` 由 `import { rewrite }` 换 `edit` 块 + 读 `GraphInvalid` 错误值（`case error e => println(...)`）；`transforms.plan.toml:151/:797` 与 `opt/commit_checks/port_type.cml:5-8` 只改注释里的旧名、断言未动；AST 两例重录。旧预检枝 `lane/C-1216-511-preflight` @ `75005c4fb6`（01:41）已被取代，按存档后删处理。

## 2026-12-24T11:36+08:00 C-537 换底重交落 1224-17（pin `9ae04036dc`；落 `b4f58db449e4`）
lane-moved-witness 交回 `lane/C-1216-537-export-from-graph` @ **`9ae04036dc`**（基 `e9661a3ed69a`；4 笔 `965d36d37d` 导出从图认 appended outer var、`79f2334c70` guards、`8927f17362` AST、`9ae04036dc`；builder_control.cpp revert 后由 exporter 从图识别：`throughGatesOf`/`appendedArrayState`/`SyntheticCollection`，`collectionScansAsTensors` 只在全部 collection 可扫时为真）。目标 run `20261224_100906_56100_je8f`：18 选中 13/5/9（5 红在 `onnx_loop_collect`、表内既有）；changed run `20261224_102810_35004_imr0`：5446=3511/21/1914，21 红对 341、342 两表 new=0；规则 29：新增 5 条 guards + 2 行 AST（6255 行），无旧期望改动；guards 0、traces 5/0、doc-links 0。枝尖曾多 1 笔 `88f71f9f81` 写 `internal/work/lines/red-tests/history.md`（+3）——车道不改 `internal/work/`，已令复位到产品 pin `9ae04036dc`（那 3 行原文取入本案记录）。**落**：`a6b8a24d02` → `b4f58db449e4`；moved +5（`compile.var/var.append_collection_*`）。

## 2026-12-24T11:36+08:00 C-543 四处收拾落 1224-17（pin `b612937a3d`；D-1224-69 ①–④）
lane-prl-each 交回 `lane/C-1216-543-stop-order-cleanup` @ **`b612937a3d`**（基 `df2e8cdd10`；1 笔、2 文件 +61/−80：`bcdump.cpp` 57/77、`plan_regions.cpp` 4/3）。① `static_cast<int>(node->kind)==15/16` → `GCNodeKind::Loop/Each`；② 删无调用者且缺 `itemBegin` 的 `chainOfItemNode`，`printForkFacts` 与 `printChainFacts` 共用 `ChainFacts`/`collectChainFacts`；③ 删 `MIRROR forkdebug` 行（测试不读）；④ `regionMemo` 改在 `chainContiguousOrder` 建一次传入 `chainsInRunOrder`。fork_mirror run `20261224_104850_17212_86y8` 3/3；changed run `20261224_105312_60396_waw4`（基 `df2e8cdd10`）：762=736/7/19，7 红在 342 表内 new=0；guards 0、traces 1/0、doc links 60、无 .cml、规则 29 无。**落**：`a6b8a24d02` → `b4f58db449e4`。

## 2026-12-24T11:36+08:00 1224-17 落点 `b4f58db449e4`（5 条；base..tip 63 文件 +2903/−1382）
`b0b20e86a1` →（到达 1224-16d C-527/528/534：`45624b6dd4`→`3694b08c73`→`859aef535a`）→ `a6b8a24d02`（p1=`859aef535a`、p2=`aa3ea1caf090`；5 条 lane：515 `dbaa9ddfb2`、198 `8dbe803e03`、545 `641f06eab1`、543 收拾 `b612937a3d`、537 `9ae04036dc`；C-512 与 515 同段注释冲突被摘出、判被覆盖）→ `b4f58db449e4`（regen，p2=`ab5fd708ec`）。total 1821.9 s；**builds 1 次 1181.4 s**（槽里旧 build 属别树 `4a0a6071` 被清→从零编）；**regen 未补编**（`-NoBuild` 66.9 s；到达重并后 54.8 s）；**到达自己并上推**（push 被拒→重并到 `859aef535a`，仅 `coverage-table.json` 冲突→重生成）；format 7.5 s（0/56 改写）；guards 全 0 超限；moved 9126→9134（+8）；traces 25 commits/17 read/8 merge not read/0 with traces。
## 2026-12-24T12:40+08:00 C-1216-524 关（12:16 读数已绿，漏关补关）
协调者 12:16 读数：四例（`compile.ref/ref.one_box_two_names_order`、`compile.ref/ref.unrelated_order`、`linear.order_edges_regions.interp`/`.nvm`）在 `6b94e3dfa7` 上全绿、无代码改动；12:40 删卡关（`internal/work/lines/red-tests/cards.toml`）。此前本轮 D-1224-83 把 C-524 又派给 lane-moved-witness 是协调者漏关（D-1224-84 指出），该派工撤回，lane-moved-witness 改派 C-506（defects）。C-493 归类交回见 02:30 节。

## 2026-12-24T12:24+08:00 344 读数 4 新红 → 开卡 C-1216-570 并认领；D-1224-81 三分法
- 344（job `20261224-033754-b4f58db4`，pin `b4f58db449e4`，11:37:55→12:18:07，40m12s，verdict `new red`）：`9745 cases, 116 red, 4 new, 0 new crash, 0/0 re-run timeouts green`，known 5，`[unread]` 1 条 `gpu.block_residency/adam_three_rounds_cuda`（carried）；红表读于 b4f58，卡表 `internal/reports/2026-12-21-promotion-reds-cards.tsv` 190 statements/187 spent（对比 343 红表）。4 新全 `runtime.held_function_values`：`escaped_constant_keeps_program`、`…_count_mode`、`pool_constant_keeps_foreign_program_count_mode.nvm`、`…_mark_sweep.nvm`（class=assertion、exit 0、stdout 118 字节、同一证据缺 `KEEPCONST alive=1 freed=0 graph=test$keepconst$add`；unattributed）。**未发布**：develop 仍 343 `e19b03611b`。
- 处理：卡表加 4 行（全名→`C-1216-570`）+ red-tests 新卡 C-1216-570，docs 推 `e1895f3531`（后语言卡 `5f745a34da`）。派 lane-prl-each（枝 `lane/C-1216-570-held-function-values`，树 prl-each）。
- **D-1224-81 三分法**（先分清再动手，不许只凭输出不同改期望）：检查处打印三样——副本 `graph.program` 是谁（target/holder/别的）、target 是否还在、made 是否还在。① 副本仍指 target 且 target 已回收=悬空指针真缺陷（修收养/追踪）；② 副本已改指 holder、图与环境表都在=行为正确（改用例查常量自己指的图与表，alive 只看图与表；删“target 必须存活”说明，规则 29）；③ made 被回收=真缺陷。候选归属：C-198-s5b `8dbe803e03` 或 C-545 `641f06eab1`（1224-17）；C-545 自己的 changed 曾绿。
## 2026-12-24T13:20+08:00 关卡 C-1216-555（84436e9b09）：落 1224-16（pin 84436e9b09，落点 df2e8cdd10）：MacroEvaluator::executeGraph 加 if (frameHasFaults(*frame)) return NullSlot（不碰 Frame::get）；目标 debug PASS run 20261224_100354_19732_4w20；changed Release run 20261224_095342_30824_gpo5 8 红全在 341 表 new=0；AST/guards/traces 齐。附注：修后全跑两目录未重跑、全跑为修前基 6faf（交回明示）

## 2026-12-24T13:20+08:00 关卡 C-1216-538（2cefd0f1bf）：落 1224-16（pin 2cefd0f1bf）：state::set 只写保留、句柄 uses var 先读再写（规则 29 只恢复 source.declared_resources 的 rmw/touch）；目标 9/9 run 20261224_094600_52544_siqb；GIR N0C→N0E ORDER、N0E→N10 SYNC（run 20261224_094707_51808_j475）；changed run 20261224_094803_44768_i9gh 5308=3375/18/1915 18 红全在 341 表 new=0；AST 6252 0 stale；guards 0；traces 2/2/0

## 2026-12-24T13:20+08:00 关卡 C-1216-539（77e4d4e95d）：落 1224-12（pin 77e4d4e95d，合并 bc37444076）：三例逐例内联指令 default/count 数不变（fannkuch 44/10、merge_sort 23/0、state_in_place 55/18）；changed run 20261224_061408_4944_qo36 5 红全在 340 表 new=0；AST run exit 0；guards/traces 齐

## 2026-12-24T13:20+08:00 关卡 C-1216-553（e1e027f3ed）：落 1224-12（pin f6f8d87a0e，合并 bc37444076）：target 5/5 run 20261224_063007_60256_350g；changed run 20261224_063518_34344_nrwk 357=221/0/136 new=0；AST 6245 0 stale；guards 0、traces 0；prl 只断最低故障与 round 0 started
## 2026-12-24T13:19+08:00 合过待关审计（D-1224-90；lane-fmt 只读；读 origin/integration=dc57d79c37）
- 已合入待关 20 张中**可关 6 张已关**（C-517、C-555、C-538、C-539、C-553、C-479，以 `lines.mjs close` 关）。
- **缺读数 7 张（写明缺哪一项）**：
  - **C-1216-511**：pin `e1e027f3ed` 并 `4976788891`（03:28）；target 19/19、changed run `20261224_022152_40124_k0a3` 10036=6089/87/3859、87 红 337 表 87/87 new=0、引用 0/registry 退役/改期望明细齐。**只缺 guards/AST/traces 三项读数**。
  - **C-1216-527**：缺：Windows 三条（`trans.macro/function_constant`、`recursive_captures`、`para.core/console_file_whole_writes.prl`）全绿读数（未跑）；C-1216-312 记录扩到 child-cpu 的原文。
  - **C-1216-529**：pin `c174723e8e` 并 `59d24e6498`，无交回。缺：Windows 下 `facts.self_check`、两个 `tools.unitcache.*`、`op_record.cpp_registration_states_panic` 输出完整/exit 0/无 0xC06D007E 的 run；Linux 不变读数。
  - **C-1216-530**：pin `bf29d11c85` 落 `a32ceaf98cd0`；宿主 run `20261224_052010_59244_xbbt` 18 条 14 pass/4 fail（4 fail 归 C-543）、`debugger.index_lookup` 637.2 ms。缺：Windows `debugger.index_lookup` 三次会话 exit 0、无 60 s launch 超时、无 0xC06D007E，其余 debugger 用例 Windows 仍绿。
  - **C-1216-532**：缺：三条 Windows 中止负例真机读数（仍验中止与 stderr、不再误报 SIGABRT）。
  - **C-1216-536**：缺：真实 Windows 该行 skip 且原因明确的 run（或带真图读数通过）。
  - **C-1216-543**：pin `96fc6a3a9e` 落 `df2e8cdd10`；只有结构 `prl.fork_mirror.second_call_at_first_call_head` 3/3 与 changed 761=735/7/19 new=0（选面不含 debugger）。缺：四条 debugger（`debugger.explain`、`explain_opened`、`dap_frames`、`cli_session`）修后转绿或归同因的 target run/原文（342/343 表为修复前尖，不能替代）。

## 2026-12-24T13:42+08:00 C-1216-570 交回（lane-prl-each；D-1224-81 三读齐）
枝 `lane/C-1216-570-held-function-values` @ `d303b703e4`（基 `5f745a34da`；两笔 `6806d28e16`+`d303b703e4`，5 files +125/−102）。修前 `20261224_123612_55896_cd6v`：after-hold `table=none`、final `alive=0 freed=1 table=none read=0`；表绑定修后 `20261224_125035_19140_13sq`：`table=1`、final `table=1 read=1`，修后落 case 2 形态（`KEEPCONST alive=1 freed=0 graph=test$keepconst$add slot=2 table=1 read=1`）。引入笔：s5b `eb2b3f462f` 把 `adoptProgram(Program)` 改为 `Function`、只记源程序表 → 副本改指 holder 时 `cloneStaticSlot`/`rebindFunctionValuesInSlot` 传 null（C-545 `641f06eab1` 与 s5b merge-base `7d5fbaac3b5a`，互不为祖先，C-545 不触 adopt/clone/rebind/table、单独绿）。修：`draft_session.cpp::cloneStaticSlot` 取 `program->tableForGraph(cloneGraph)`（无则保源表）；`program.cpp::rebindFunctionValuesInSlot` 取 `tableForGraph(version)`（无则按 moduleKey 取 `envTables()`）；`keepconst.cpp` 查副本图与表、期望串不改；plan 说明去掉“target 必须活”。规则 29：旧“旧 target/made 必须活”→新 S4（`docs/design/module-cache/environment-table.cn.md:150-151`）副本 graph/table 活（freed=二者均不活）；旧 `table=none read=0` 是 D7 缺边缺陷。补 `test/plan-selection.json` 4 条规则（`held_function_values.plan.toml` 之前漏选；C-545 文件选 18 计划、s5b 选 23 均不含它，补后两边均选中）。读数：整份 `20261224_125705_47500_c4c4` 16/10/0/6 全绿；changed `20261224_125945_47784_er8r`（基 6b94、Release、fast）7402/7285/80/36，80 红 79 在 343 表、new=1 为基 `5f745a34da` 的 `modules.graph node_kinds_match_the_graph`（归 C-556 `72852f69b3` effect 变化）。**已开 C-1216-590（defects）并进卡表**。guards 0、traces 0、AST/plan-fields/doc-links 过。后续：lane-prl-each 换底当前尖重跑 changed 后进合并批。
## 2026-12-24T14:48+08:00 C-1216-592 开卡（345/344 未发布的新红之四）
晋级 345（工具报 promotion=344 复用号；pin `ead41a3a25`，13:02:14–13:43:34，verdict `new red`、未发布、develop 仍 `e19b03611b`）读数：9781/124 红/8 new/0 new crash，已知 5、unread 1；带卡放行 4 条（`runtime.held_function_values` 4 条全 C-1216-570）。**8 条新红**：`compile.var` 4 条（本卡，源在 `e19b..ead` 之间，seat-2 二分中）；`mm.graph_space` 2 条 count_mode（C-1216-578 已修、待落）；`mm.writings rules.from_functions`（C-1216-390 行在 ead 表但已 spent——新写一行卡表行；C-578 修后应绿）；`modules.graph node_kinds_match_the_graph`（C-1216-590；卡表行已在新尖）。卡表加 4 行 C-1216-592 + `mm.writings rules.from_functions → C-1216-390`。
## 2026-12-24T14:41+08:00 关卡 C-1216-511（4976788891）：C-1216-511 已落：lane-frontend-typing e1e027f3ed 随批 35a9ada3ae0b 并于 4976788891；runtime.exit_type 19/19 PASS；ExitTypeMismatch/GraphExitTypeMismatch 引用 0（仅 registry 退役注释）；对 337 表 changed 87/87 表内、new=0；2026-12-24 14:40 核对已落补关账（14:35 曾误派 lane-p6-audit，查实即停）

## 2026-12-24T14:40+08:00 C-1216-511 补关账
C-1216-511 已随批 35a9ada3ae0b 并于 4976788891（03:28；lane-frontend-typing 的 e1e027f3ed，17 文件 +100/−242），卡一直开着未关。14:35 误派 lane-p6-audit 起枝核对到“已在集成分支落过、树就是 done 态”（`exit_type.plan.toml` 两例已改 `behavior`+块错误值；两 `.cml` 已用 `edit` 块；`ExitTypeMismatch`/`GraphExitTypeMismatch` 符号引用 0；`graph_edges.cpp:352-371` 普通违规路径）→ 即停、未起构建未提交；14:40 用同 sha 补 `lines.mjs close`。
## 2026-12-24T14:57+08:00 关卡 C-1216-543（fb2316dbe7）：C-1216-543 定因在基内已修：fb2316dbe7（Order ready chains by plan number, moving only a second call's preparation，src/stdlib/std/exec/plan_regions.cpp +107/−23，随 73b4d0d27e 后的收尾 b612937a3d，现尖含）；目标 4 条 4/4（run 20261224_145121_26096_cjd2）、tools.debugger 18/18 reds 0（run 20261224_144037_33584_bhph）；对 340 表 debugger 2 行 fixed=2/new=0；0 笔枝、无源码/期望改动

## 2026-12-24T14:52+08:00 C-1216-543 关账（定因基内已修）
lane-stream-s3-fuse 交回：枝 `lane/C-1216-543-debugger-four-reds` @ `a5a57d0ed3`（= 当时集成尖，**0 笔**，树净）。定因：C-519 `73b4d0d27e` 把顶层 region 执行链按层级排，`explain` 的 `&&` 左式链（行 24）被排到 `pick` arm（18/19）前；修复 **`fb2316dbe7`**（`plan_regions.cpp` +107/−23，只把第二次调用的准备链前移，按计划链号），收尾 `b612937a3d`，均在 `a5a57d0ed3` 内。读数：target 4/4 PASS（`20261224_145121_26096_cjd2`，fresh build `b9e79e68acab`）、`tools.debugger` 18/18 PASS reds 0（`20261224_144037_33584_bhph`）；对 340 表（`4156fd6f5f`，121 行）debugger 2 行 fixed=2/new=0；`ast-hashes` 0、guards 0/0/0/0、traces 0、doc-links 0；无 `.cml`/期望改动（规则 29 无）、规则 30 不涉；0 笔枝已删。**四红是已修待读数（同 C-511/C-516 形态）**。
## 2026-12-24T16:27+08:00 关卡 C-1216-592（0c3687ec92）：4 条在基 0c3687ec92 全绿（C-559 63118d3275 行为 + 期望 b3a195ad75 同枝落基）；目标 run 20261224_161037_55112_6d2y 4/4、反例 2/2、AST 0 stale、guards/traces 0；0 笔枝。

## 2026-12-24T16:38+08:00 关卡 C-1216-570（34fa7f5307）：34fa7f5307；changed 20261224_135619_58392_7d7d 101 红对 343 表无主 new=0，8 新名全有卡；表绑定修后 table=1 read=1；4 条 held_function_values 随 345 放行/绿

## 2026-12-24T17:36+08:00 Windows 五卡读数（C-527/529/530/532/536；lane-reds-448，树 fn-values-r2 @ c6114859dd clean，本机 Release）
- C-527 绿：trans.macro/function_constant 3.74 s、recursive_captures 2.02 s、para.core/console_file_whole_writes.prl 4.31 s（win1224-c527）；selfchecks.child_cpu 4.54 s（win1224-527b）；child-cpu.test 10 pass/2 skip(linux-only)/0 fail，>1MiB 用例绿。backlog C-1216-312 已补 child-cpu 句。
- C-529 3/4：facts.self_check、tools.unitcache.body_bytes_survive_a_write_and_a_read、op_record PASS；record_survives FAIL 是 unitcache 自检消息 Windows 实参求值顺序（main.cpp:1673-1677 同一 check 调用先拼消息后填 why，冒号后空），非 0xC06D007E；新卡 C-1216-611（tools 线一行修），修后只重跑这 4 例。
- C-530 绿 18/18（index_lookup 1.50 s、dap_stepping 9.84 s 等）；C-532 绿 4/4；C-536 Windows SKIP 带因（link map 只在 non-Apple UNIX 生成；Linux 宿主 20261224_093357_38824_3tbm 2/2 PASS 21.88 s）。
- 同窗 TSan 基 e11 归因 run 20261224_172350_57896_jmz9 在跑。

## 2026-12-24T17:37+08:00 关卡 C-1216-527（45624b6dd4）：Windows 三条 PASS：function_constant 3.74s、recursive_captures 2.02s、console_file_whole_writes.prl 4.31s（win1224-c527）；selfchecks.child_cpu 4.54s（win1224-527b）；child-cpu.test 10 pass/2 skip(linux-only)/0 fail，>1MiB 用例绿；backlog C-1216-312 已补 child-cpu 句

## 2026-12-24T17:37+08:00 关卡 C-1216-530（9da78db980）：Windows debugger 18/18 PASS（index_lookup 1.50s、dap_stepping 9.84s、dap_protocol 5.98s 等）；无 60s launch 超时、无 0xC06D007E（win1224-c530）

## 2026-12-24T17:37+08:00 关卡 C-1216-532（702dc2a645）：Windows 4/4 PASS：dup_protocol_is_refused 358ms、node_body_of_a_node_without_one_is_refused 842ms、no_value_return_is_not_zero 843ms、selfchecks.abort_signal 223ms；不再误报 SIGABRT（win1224-c532）

## 2026-12-24T17:38+08:00 关卡 C-1216-536（80114c42ce）：Windows SKIP 带因：static-check link map 只在 non-Apple UNIX 生成（win32 无 build/camel-staticcheck.map，探针同句）；Linux 宿主 20261224_093357_38824_3tbm 2/2 PASS 21.88s（win1224-c536）

### 2026-12-24T20:46 D-141：空槽补 red-tests（2 条）
- 12:26 空槽 3（非 5）；按次序：loop-delivery 留 C-1216-589（prl）；**frontend-typing→C-1216-526**（Windows 栈保留/栈大小）；**p6-audit→C-1216-533**（exp/tanh/erfc ULP）；C-594/C-597 收回 backlog。工作树池 0 空（20 of 20 busy）→ 第 3 条 red-tests 与 architecture C-569 待下一空槽（交回车道顶上）。每张先读最新红表与失败原文定病因；在飞枝覆盖的写明哪条枝并收卡。

### 2026-12-24T21:06 C-526/C-533 进展
- frontend-typing C-526 定因：Windows `/STACK` 32MiB 被 15/16 保留吃剩约 2MiB（`recursion_depth_limit.nvm` 490 层栈满、`nativeStackNearlyExhausted` 提前报 448）；Python 两红在 1MiB 主线程（15/16 剩 64KiB）→ 计划 `/STACK` 32→192MiB、Windows 上 <16MiB 栈至少留 1MiB 可用（1MiB 宿主留 128KiB）、Linux 分支完全不动；**Windows 读数走本机 Windows Release**（win1224-c526，照 reds-448 先例），只跑目标小集合。
- p6-audit C-533 改 4 条（`4a3c86b851`，基 f966；verify_script+ulp；边界 desc 推导 tuple 16、rnn_varlen 64、residual 16、erf/erfc 4；tanh 声明上界 4）→ host 四点名在等 slot；C-523 的 Windows 实际串已过。

### 2026-12-24T21:18 C-533 收下；C-608 读数
- C-533 交回收下（lane/C-1216-533-red-ulp @026370269e，基 34192a3a46；verify_script+ulp、声明值原样保留；定向 4/4、全后端 8/8、-Changed 439/408/31 [NEW] 0 全在 346；边界 desc 推导 tuple 16/varlen 64/residual 16/erf/erfc 4；Windows 实际串 verify 通过；guards/AST/plan-fields/traces/doc-links 齐）→ 1224-27。C-526 收下，host -Changed 不必跑（仅 WIN32 改动）；枝 7252f0f8dc 留本地、树交 prl-each。

## 2026-12-24T21:30+08:00 关卡 C-1216-533（f5f7a3b1ba）：快车道落 integration f5f7a3b1ba（21:35；merge C-533 枝 026370269e）；test-only 3 计划；不编整树

### 2026-12-24T21:36 C-533 快车道落 f5f7a3b1ba（21:35；merge 026370269e）；卡已关；C-527? 无。C-608 快车道在其后（seat-2）。

### 2026-12-24T23:05 C-632 GPU 红归因交回（exec-unify，纯报告无提交）；开 C-635..C-647

- 12 未录红/6 被拒源流：344/345 是跳趟（`tiles.plan.toml` `cuda_free_device=true` 无闲卡全 skip，只 3 条不靠闲卡的 FAIL：`nofallback.loop_is_a_segment`、`resident_loop_declares_its_blocks`、`shape_index_out_of_range`）；346 `c4e56652` 第一次有卡整批 23 FAIL。**首次变红不晚于 327/328**（该两次 15 红=3 recorded+12 new、unread 6 与之逐项吻合）；320 仅 9 new；**不是 345→346 回归**，C-509/C-582 在 327/328 之后不能列为首次红因。
- 11 未录红（c2 除外）：位置期望过期 3（shape_index_out_of_range 13:45、rank_guard_fault_at_source 10:10、shape_metadata_list_division_by_zero 8:46；c81e726adb 加 #on 两行后未跟）；`scalar_zero_control.fvm` 未使用除法被 DCE；`loop_boundaries_faults_permissions` `conditional` 仍 `f32(n)`；`nofallback.loop_is_a_segment` loop 未成 segment（unsupported_loop_form/unsupported_operator）；`private_pullback_host_observation` captures 空/GIR 无 download_block→BIND 边；`adam_three_rounds_cuda` 每轮 Model 下载/(Model,Model)；`tiles:inspect/source` 拒纯 loop 3 条（compiler.cpp:1061-1070 `regions.body.pure()`）。
- 6 被拒：`GpuScopeUnsupported` 5 条**不是我们收窄判据**（327/328 已有 unread 6）：plan-only range/helper 2（std:struct/range、sub_l）、loop-result struct 算子 2（append_arr/is_empty_arr/last_arr）、optional/tag 1（tag_is_null/tag_null_value/stol）；`async_native_submissions` `load PTX: CUDA_ERROR_ILLEGAL_ADDRESS` 内存错 **单独优先卡 C-645**。
- 占卡：17 target 无占卡证据（used 17–278 MiB，失败为编译拒绝/断言/verify/退出码）→ **不往例外表加条目**；现有 3 recorded（softmax/gelu/layer_norm）例外表“卡被别的用户占”原因当前不成立（used 31/47/17 MiB 仍失败，缺 `tiles:run_preferred_resident`、TILES_PLACEMENT 根 host）→ C-646 核 marker/placement，红修、绿删 3 行。c2_training_cpu_cuda：c4e/177ab 红为 `TimeoutExpired`(125–134 s)、848/2e7bc/l6is PASS 67.68 s → C-647 间歇超时。
- 开卡：C-635（位置期望 3 条）、C-636（scalar_zero_control）、C-637（loop_boundaries）、C-638（nofallback segment）、C-639（private pullback mirror）、C-640（adam residency）、C-641（inspect/source 纯 loop 3）、C-642（plan-only range/helper 2）、C-643（loop-result struct 算子 2）、C-644（optional/tag 1）、C-645（async_native_submissions 优先）、C-646（3 recorded 例外表）、C-647（c2 超时）。C-632 卡关。
## 2026-12-24T23:28+08:00 关卡 C-1216-632（b3d41a7dae）：GPU 12 未录红+6 被拒归因交回；12 未录红=11 红+c2 超时；344/345 skip、首次红<=327/328；GpuScope 5 非收窄；开 C-635..647；3 recorded 例外原因不成立；无占卡条目

## 2026-12-24T23:28+08:00 关卡 C-1216-642（b3d41a7dae）：并入 C-649（设备范围主机侧运算判据，D-1224-159 四）

## 2026-12-24T23:28+08:00 关卡 C-1216-643（b3d41a7dae）：并入 C-649（D-1224-159 四）

## 2026-12-24T23:28+08:00 关卡 C-1216-644（b3d41a7dae）：并入 C-649（D-1224-159 四）

### 2026-12-24T23:30 D-1224-159：13 张 GPU 卡的裁决与派工；C-642/643/644 并入 C-649

- C-636：**未被用到的除法可以删**（原则 3.1 用到才执行，没人用的结果不算、错也不报）→ 改用例让 q 真被用到再查报错。C-635、C-637 改期望可以，规则 29 单列；C-637 用 `last`、不恢复旧写法。
- C-640：“只有最后一次把模型取回主机”是这用例存在的理由，**不准放宽成每轮一次**；C-638、C-639 同：先答“上次绿那趟到现在哪笔提交改的”，是回退就修、不准直接改期望；从未绿写明。
- C-642、C-643、C-644 并一张 **C-649**：设备范围里只服务形状/计划/控制的主机侧运算被要求设备程序——先交半页判据（哪些值留主机、按值流向判，不按算子名列白名单），批复再写码；不许只给 CPU 放行、不许拆用例。C-642/643/644 卡已关（并入 649）。
- C-641：纯 loop 上 `regions.body.pure()` 为什么假，写出哪个节点带什么效应再修。
- 次序：C-645 → C-649 → C-641 → C-640 → C-639 → C-638；五小卡 C-635/636/637/646/647 一条车道一枝连做；只占两+一条车道、不为它们加线；C-633 在前；不挡 1224-27/350。
- 派工：C-645→exec-unify（后接 C-649、C-641）；C-640→C-639→C-638 → fact-layer；五小卡 → prl-each；新卡 C-648（Debug stdlib 断言回归，另线 defects）→ p6-audit。
- C-632 卡已关（--commit b3d41a7dae）。
## 2026-12-25T00:57+08:00 关卡 C-1216-635（82ab8f72f1）：快车道落 82ab8f72f1（fc21c71b7f）：三处位置期望 13/10/8 行；三例 PASS；-Changed 296/175/9 对 347 NEW=0；guards/AST/traces 0；规则 29 单列

## 2026-12-25T00:57+08:00 关卡 C-1216-636（82ab8f72f1）：快车道落 82ab8f72f1：`q` 改为真被用（x*f32(q)）+AST golden；改前必红（基 3417 原 expect exit1+division by zero、实际 exit0/stdout []，DCE 删了未用除法）；300/600 按 D-1225-9 二免；-Changed NEW=0

## 2026-12-25T00:57+08:00 关卡 C-1216-646（82ab8f72f1）：快车道落 82ab8f72f1：gelu/layer_norm 两行例外删；softmax 行改真实原因 GpuScopeNoDeviceProgram；marker 改 tiles:exec_block（规则 29 5 条）；C-646 gate 由 seat-2 在落尖做 promote 形单计划读数

## 2026-12-25T00:57+08:00 关卡 C-1216-647（82ab8f72f1）：快车道落 82ab8f72f1：c2 子进程超时 90→180s、两 entry 180000→360000ms（预算非期望）；8 宽 PASS 119.47s、单跑 91.50s；300 次按 D-166 免；16 宽留下一趟晋级

## 2026-12-25T01:08+08:00 关卡 C-1216-661（bcd9bc5b7d）：快车道落 bcd9bc5b7d（01:07，test-only 1 文件）：gpu_scope.host_effect_synchronises 补 build=[profile]+desc；Release 点名读数为 [SKIP] build 理由 build=[profile]、RUN_EXIT=0；规则 29 两条依据（profile.cpp:538-560、test-plans.md 415-451/457-498）；gates 3/4/11 绿、AST 0 .cml

## 2026-12-25T01:16+08:00 关卡 C-1216-602（422dcda0d2）：1224-29 落 422dcda0d2：lane/C-1216-602-map-matching @17c87b6725（数组字面量位置与集合转换归类；fuzz 计数随 gc 矩阵）；perf.mm.gc_collections 6 + perf.collections_fuzz 4 目标正绿；交回读数 new=0

## 2026-12-25T02:51+08:00 关卡 C-1216-640（825288adcb）：adam_three_rounds_cuda: model fetched once at the end, no per-round Model/int[1] residency; -Changed NEW=0; rule 29/30; guards/AST/traces

## 2026-12-25T02:51+08:00 关卡 C-1216-645（825288adcb）：async_native_submissions: CUDA illegal address root cause fixed, case green and stable on repeats; -Changed NEW=0; rule 30; guards/AST/traces

## 2026-12-25T02:59+08:00 关卡 C-1216-678（89823fe355）：5 reds fixed test-only with ->last / model: Mlp (rule 29: principles log 966/968 + language ref 6.8.6); target 12/12 profile; -Changed fast 120 pass/0 fail/NEW=0; AST 4 lines; guards/traces 0; rule 30 n/a

## 2026-12-25T04:20+08:00 D-1225-50 C-639 收窄：按值，不按整图；program.cpp:376 归 C-682
- 依据 `docs/design/release/targets/gpu/values.cn.md` 第 4 节：搬运“一个值一次”——设备值被主机读只下载一次（不论几个读者），段与段之间的值留在设备上；判断逐值做。因一个捕获让整图拒绝 block flow 会拖累别的值，**方向不对，收窄**（`178651c75a` 整图拒绝撤销）。
- 改法：**只处理那一个值**——前向已为主机下载过它、且私有回传闭包只在主机上读它 → 闭包直接捕获前向那次下载的结果（host_mirror 要的 1 条 download_block→BIND 边）；闭包也在设备上读它则仍捕获设备块。条件 =“这个闭包的调用全部看得见、只有一次、其间无写”，不是“同图有主机读”。**先查这条共享规则原来写在哪、为什么不再触发，优先修它，不新加规则**。两例都不改期望：host_mirror 1、host_mirror_fork/write 0、returned_loss_pullback 仍由回传图自己下载。
- `program.cpp:376` 的“函数值所指图无任何表可达”单独算真缺陷，与 C-682 同源：触发图/命令交 C-682，由造出该值的变换给表，不在 rebind 兜底；C-639 收窄后即使不再触发，C-682 也留一条最小用例。C-682 done 已加 ④。
- 350 只等 C-698；C-674 赶得上一起、赶不上不等。c2_training_cpu_cuda 单独重跑后红绿都回一句；仍红则用 348 二进制对照一次。
## 2026-12-25T04:48+08:00 C-701 由 red-tests 移往 function-value（D-1225-56 三）
- c2_training_cpu_cuda 归因（348 绿 / 349 红、downloads 5=1×Mlp+2×f32+2×float、疑 C-640 ca95bf37fd2）；卡 C-701 已移 function-value 线（本线不留）；不挡 350。
## 2026-12-25T05:20+08:00 C-639 定因（改向）：共享规则生效；红在 GIR 读者不进闭包捕获的函数值 → 新卡 C-702
- 读数在 base 逻辑（7410cb3752，与 base 59b32f3805 diff 空）：`shareHostCaptureReads` **触发成功**（`TILES_CAP closure graph=852(split_of_jvp_of_loss__first_with_as_param_forward) a=20 b=6`，无 skip，`TILES_CAP end ... b=1`，`setWithInputs(closure,next)` + `session.commit()` 返回新 program）；但 `std::jgir` 只打 9 图（无 forward 图）→ host_mirror.py:28 `captures=[]`；同 program `TILES_PLACEMENT` 报 54 图名、collectReachableRuntimeGraphs=36（含 852）→ 图在 program 里，jgir 遍历看不到。
- 绿→红定位（retained 旧二进制 + 同 h0.cml 命令）：12-23 20:20 `c496-base`(e8da85767ab5) 18 图/dl 4/captures 1 绿（49fd406ad1b5 同）；12-24 03:49 `graph-504`(89b9c81a274f) 9 图/dl 2/captures 0 红。期间动 walk/printer：合并 69a48c5a2d3（lane/C-1216-497-post-commit-reachability）唯一提交 **06bba0bfa97** "Read the graph closure a live CALL node uses, not declarations" 把 jgir 从 `walk::reachableGraphs` 换成 `walk::runGraphs`；`forEachRunTarget`（graph_walk.h:49-65）跟不进闭包捕获里的函数值（`closureOfValue` 对函数常量只给 body 图、captures 空）→ with_grad(loss) 在 step 体内、派生图只挂 `__g_819__` 闭包捕获时，forward/transpose/jvp/region 掉出 GIR（writeCallTargets 同用 runGraphs）。
- 归属：读者（kernel walk），不是 tiles 的 resident_flow/resident_capture；与 497、function-value-closure 重做同族、与 C-682 的 program.cpp:376 同源方向。**裁：走 (A) 不退回 reachableGraphs；不在 C-639 枝上，另开 C-702（red-tests，owner lane-fact-layer）**：C-639 码部分完结（无代码可合），C-702 落、host_mirror 1 绿后 C-639 关；C-702 若 >3 文件或输出期望大面积翻动先报。C-702 do/done 已建（do 194）。
## 2026-12-25T05:28+08:00 D-1225-60（C-639/C-702）：同意 (A)、另开 C-702、归 lane-fact-layer
- 一、**runGraphs 的定义就是“入口图，加上活节点调用的、或作为函数值拿着的每一张图”**；闭包捕获里的函数值也是被拿着的，跟不进去是漏、不是口径变化；**不回退 reachableGraphs**；没人用的内层声明仍不出现（06bba0bfa9 的用例不许变红）。
- 二、**不另写一套跟捕获的走法**：取函数值可达图已有 `collectReachableGraphs`（program 侧），`graph_walk.h` 与它**共用同一段“一个值里有哪些函数值”**（含元组、数组、闭包套闭包）；各写一份以后还会再漏。
- 三、期望翻动判：新出现的图确实被某个活节点拿着 → 规则 29 更新并写明是谁拿着；出现没人拿的图 → 走过头、改代码。**3 个源文件限不死守（期望文件不算）；动到 >3 个源文件停下报**。
- C-639 的 host_mirror 期望不改，C-702 落后转绿即关。C-702 done 已改。
## 2026-12-25T07:45+08:00 C-692 的 NEW=1 归因 → 开 C-706（869→870 断言过期）；C-607 换底读数齐走快车道；lane-fmt 接 C-657
- **C-692 重跑 `15632-20261225052347` 失败归因**：枝 `8059ca96b5d9`（基 `6db54ec1af`，换底自 c8f1245ac2/基 35c90df；rebase 无冲突、树净，9aebb304ad 已在尖）。`-Changed` 7110/4748/60/2302（`reading_record.dirty=0`、`[TREE] clean 0/0`、doc-links 0；`__cmc__` 红已消失）；60 红 = 59 在 349 表 + **NEW=1 `modules.stdlib_registry :: registry.verify_ops`**（实际 `the declarations agree with the 870 registered operator overloads`、期望 869）。**归因：C-609（1224-42）在 820f 基写 869（当时对）；C-666 `e3b665b137` 新增 1 个注册算子（nn.cml conv2d shaped 声明等）后实际 870；349 pin 上 C-609 还没落（C-609 是 pin 后 1224-42）故 349 无此断言未报，换底后才露**——不是 C-692、不是 C-666 待改。点名补跑 `054222_46044_kawz`：`camel_home_that_names_nothing_is_an_error` PASS + 四 `entry_capture_heap_array_survives_gc_*` 全 PASS（--gc-stress safepoint=1，stdout 精确 24/3/42），5/5，树净。**开 C-706**（red-tests，p6-audit）：单独枝改 `stdlib_registry.plan.toml` 869→870（规则 29：实际输出 + C-666 e3b、精确值非放宽），纯测试 1 行走快车道；落点后 C-692 换底重跑 `-Changed`（应 NEW=0）再排 1224-47。C-675 已 rebase 到 `300fd90e24` → `4366759650`（未动源码）待续。
- **C-607 换底补读数**（lane-fmt，`3ea9bfc20567`，基 `9d56c3a19f`，32 files +4819/−3187；树净）：`-Changed` 对 349 表 `052544_11192_is0r` 3504/1169/7/2328，`[NEW] 0 new red(s) against promotion 349`，7 红全在 349 表内仍红、vanished 0（loops.hof_compact_element_view.fvm、loops.discrete_loop_state、loops.collect.shapes.fvm、entry.error_json.fvm、runtime.graph_draft_ledger.never_rises、runtime.block_scheduler.the_block_answers_through_a_scheduler、runtime.block_identity.a_body_names_its_content）；para/core 110 pass/2 skip；faults 478/478 PASS；AST exit 0/doc-links 0；guards 0；plan-fields 0；moved-entries 9026→9013（0 added/7 removed/121 moved）。**已交 seat-1 走快车道**（纯测试批，与 1224-46 C-685 编译批并行）。
- **lane-fmt 下一张 C-1216-657**（frontend-dedup，`after C-1216-624`）：先读 C-554 交回与三处求键位置、定清单，C-624 落点后换底开工。
## 2026-12-25T07:50+08:00 D-1225-69（red-tests/C-706）：不写 870，改非零模式；同笔过 C-609 新断言里写死的存量数
- **C-706 改法（D-1225-69）**：不写 870（“现在有几个算子”，谁加一个算子都会红，与用例守的事——声明与登记逐个对得上、脚本比了 0 个就报错——无关）。改 `expect_stdout_matches`：`"the declarations agree with the [1-9][0-9]* registered operator overloads"`，后两句 `0 problem(s)`、`guard-count 0` 照留；**不是放宽：对不上的条数仍要求 0**。**同一笔里把 C-609 新写的断言过一遍**（`1c8ccf5409` `test: assert the outputs of the exit-only feature entries` 及后续）：凡把“仓库里现在有多少个”（算子数、文件数、声明数、用例数）写死的同样改非零；**程序自己算出来的结果、次数保持精确值**；逐条列（文件:条目、原文、新文、依据）。C-706 卡 do/done 已改（do 174 字）。C-682、C-692、C-685 照排法走。
## 2026-12-25T05:56+08:00 关卡 C-1216-526（9904bbe339）：done met on base: 57b423b38ae merged at 9904bbe339 (Windows /STACK 192MiB, stackReserve 180MiB reserved/12MiB usable); Windows Release win1224-c526-tool2 8/8 + python2 2/2 PASS; Linux 9/9 run 055240_57200_tcsa (1000/448 unchanged); no new code

## 2026-12-25T08:30+08:00 C-526 按已落证据关；C-572 双席（lane-fmt 段一 / exec-unify 段二三）；C-607 已落 `2214891ffb` 关；C-706 等 build 槽
- **C-526 关**（旧卡，done 在基上已满足）：`57b423b38ae`（`9904bbe339` 合入）已把 Windows `/STACK` 改 192MiB（`libcamel_tool.cmake:71` `CAMEL_STACK_SIZE_BYTES 201326592`），`limits.cpp#stackReserve` 192MiB→保留 180MiB/可用 12MiB（1000 open calls、128 层、448 层表达式、SEH 余量）；`3dc3b18152` 只改 <32MiB 小栈。**Windows Release 实测**（`D:\Temp\win1224-c526-tool2.log` tip `57b423`，binary 12-24 21:06:41 sha `56f75a9ea355`）：8/8 PASS（static_call_recursion、recursion_depth_limit.nvm、rules 两条、var_chain_200/448 等）+ `win1224-c526-python2.log` 2/2 PASS；本轮 Linux 9/9（run `055240_57200_tcsa`，1000/448 未变）。构建机 `88zjwei` 是 Ubuntu 22.04、无 wine，本轮不能复跑 Windows。零提交枝 `lane/C-1216-526-stack-reserve`@`c75fa74d11` 待清。
- **C-572 双席**：lane-fmt 段一（四类视图输入）；exec-unify 段二/段三（删 `reachOfFunc` 等 4–9；删 `footprintOf`/`settleInferredResources`/`buildCallGraph` 与 R3 桥；各一枝，从段一枝起/等交回）；exec-unify 原要派的 C-667 因 defects 线 2 名额满未派（C-667/668/669 的 nested 6+4+4 条仍是 known_fail，非过期卡）。
- C-706 的 run `19060-20261225054816` 在等 build 槽（3 槽被 outline-id-free/refcount-count/rules-actions 占，test 槽空）；不催、不让路，等槽。
## 2026-12-25T06:05+08:00 C-706 交回 `7f13255bf5`（纯测试快车道）；06:00 报点已推
- **C-706**（p6-audit，枝 `lane/C-1216-706-registry-count`@`7f13255bf5`，基 10988deea1）：改 `test/plans/feat/modules/stdlib_registry.plan.toml:513` `registry.verify_ops` 一条：`expect_stdout_contains`（869 写死）→ `expect_stdout_matches`（`the declarations agree with the [1-9][0-9]* registered operator overloads`、`stdlib-reference: 0 problem\(s\) in all`、`guard-count: stdlib-reference 0`；plan 不允许两种 expect 同现故并进同一 matches）；规则 29 依据：869 是 C-609 `1c8ccf5409` 在 820f 基的当时真值、C-666 `e3b665b137` 新算子后为 870，该条守的是登记与声明逐个对上、不匹配条数为 0，写死“现存算子数”非被守事实；后两句精确保留，非放宽。**C-609 新断言审计**：`1c8ccf5409`（92 条）+`30ab4d3aa09`（21 条）逐条过 113 条，只 `registry.verify_ops` 一处写死仓库当前数量；其余皆为程序自算结果、perf `iterations` 配置或工具自算结果，未动。读数 run `055945_36784_oq5y`：PASS 1/1、`RUN_EXIT=0`、`[TREE] clean: 0 before, 0 after`；AST/doc-links/guards/traces 0。交回 seat-1 快车道；落点后 C-692 换底重跑 `-Changed` 对 349 表（应 NEW=0）→ 1224-47；C-675 随后。
- **06:00 报点**已写 `2026-12-23-coordinator.cn.md` 第十五节 + release history（docs 批 `3391d695d3` 已推；本批 `3391d695d3` 到达尖）。
## 2026-12-25T06:07+08:00 关卡 C-1216-706（048ea56b75）：handback 7f13255bf5 landed 048ea56b7587: registry.verify_ops 869->[1-9][0-9]* matches (C-609 assertion sweep 113 checked, only this hardcoded); PASS 1/1 run 055945_36784_oq5y; AST/doc-links/guards/traces 0

## 2026-12-25T06:30+08:00 D-1225-72：tools 三卡 707/708/709（甲同车道一趟、乙清事项机制、丙重启未送达）；C-625 归 test-tidy 空车道；C-705 并入 C-693
- **tools 线（常驻线空）开三卡**：**C-707**（甲）构建机同车道只留一趟运行：`camel-remote` 起新一趟时同工作树、同分支、进程还活着旧一趟先 `-CancelRun` 收掉再排并打印收了哪趟；两趟并行须显式参数；登记里进程已不在的行不再列成“起步中”（现撤回的挂 20 分钟）。验收：自检两条用例、真实车道各试一次。**C-708**（乙）清旧事项机制：删 `scripts/work.mjs`、插件 `items.js` 及只被它们用的代码与文档；`internal/work/README.md` 改写成只讲线与卡；`internal/backlog.md` 先列尚未转成卡的未完成条目交决策者看、点头后再删；删前逐个查引用。**C-709**（丙）DSH 重启时未送达的派工正文：重启后补投或状态里标未送达。按序甲→乙→丙，同一条车道连做。
- **派工**：C-707 → 空闲的 lane-exec-unify（`lane/C-1216-707-one-run-per-lane`，从 048ea56b7587 起）；C-625（test-tidy，整段文字断言改验语义，分批交、一批一合、纯测试快车道）→ 接下来空出的一条车道，**普通线往后排**；C-572 段二先挂起（等 lane-fmt 段一落点/接口名）。C-705 卡面写“并入 C-693（同枝）”；lane-frontend-typing 绑定已改 C-693。C-685 第一段与 C-607 决策者抽查通过、收（C-607 已关；C-685 两段一卡留开）。
- **C-706 已落** `048ea56b7587`（merge `08ab5b366a34`，parents `3391d695d3`+`7f13255bf5`，no compile 1 file +2/−1；读数 run `055945_36784_oq5y` PASS 1/1）→ 关；C-692 换底到现尖重跑 `-Changed` 对 349 表 → 1224-48；C-682 → 1224-49；C-569 → 1224-50；C-702 换底后 → 1224-51。
- **C-702 交回**（lane-fact-layer，`lane/C-1216-702-run-closure-captures`@`9c21a4947da`，1 文件 `graph_walk.h` +10/−0：`forEachRunTarget` 跟 `graph.staticGraphRefs()`，即 `Program::traceGraphs` 读的同一张 `kGraphRefStatic` 表；未回退 `reachableGraphs`、未动 `resources.cpp`/`resident_capture.cpp`；`-Changed` run `055748_42220_z6lz` 2220/869/7/1344，7 红全 349 表内 NEW=0；host_mirror 单点 1/1、`host mirror captures verified`；06bba0bfa9 三例 3/3；直测得 h0 9 图/2 dl/0 captures → 18/4/1；`-Check all` 28 跑 25 绿，3 决定位红（conformance/model-generators/gate-static）与 walk 无关，model-generators/gate-static 在基 f2c2c02295 同红同文；规则 29 未改、规则 30 同一张表）。已令换底 048ea 重跑 -Changed → 1224-51；C-702 落点后关 C-639。