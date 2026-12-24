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
