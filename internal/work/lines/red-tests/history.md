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
