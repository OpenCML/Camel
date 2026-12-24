# release 线历史

## 2026-12-24T02:45+08:00 合过待关核 done 判据（D-1224-11）

- **C-1216-479** 不关（还差）：done「逐项写全、部分或没有，依据是文件行号或用例名；缺的各有卡」；已合部分只到 68 项重核的表，缺收尾小笔 + 「缺的各有卡」对账。**谁做**：lane-moved-witness（12-23 10:05 已派；C-523 之后补交，或另派只读车道）。

## 2026-12-24T13:20+08:00 关卡 C-1216-479（7274e84408）：落文档枝（7274e84408 并 e28d01f702 等）：68 项表 48/15/4/1/0；无卡缺口 10 项已列（#11/#23/#34/#35/#45/#49/#53/#54/#60/#68），按 D-1223-65/76 无卡缺口列出先不开卡（卡面旧句“缺的各有卡”按 D-1223-65/76 解释）；guards 0、doc-links 1251/1251、traces 0

### 2026-12-24T21:50 349 → promotion 347 发布；350 用 --jobs 16（D-149 三）
- 349（run 20261224-132007-177ab30b，21:20→21:48，28m15s，pin 177ab30b5a2e）：9813 cases、115 red、0 new、0 new crash、0/0 re-run timeouts green；develop=177ab30b5a2e、tag promotion/347、记录落 integration 1434c9364685；新表 2026-12-24-promotion-347-reds.tsv 115 red 与 346 逐行相同（例名变 2 对：删 compile.ssa_lowering/ip.ssa_arm_hands_out_the_value_it_carries、compile.var/var.append_in_body_copies_verdict_is_the_state；增 tools.selfchecks/selfchecks.camel_auto_cleanup、…camel_log_archive；modules.graph/view_node_count_builds xfail→pass）。三数：SPLIT build 45.4 s / test 1058.0 s / total 1103.4 s；CPU 9724/9813 (1963.8 s)；waited 1474 s（load 69.57）；gpu-plans NOT RECORDED（load 96.93/32）。
- 350：等 1224-27 落点后起，--jobs 16、--publish、pin 新尖、基线 347；报三数与 349 并列；好则定默认（决策者改）。车道读数仍 8。
- D-148：s3-fuse 未动 C-567 → 改接 C-609；C-603 给下一条交回车道（graph-fuse after C-544）；开发槽满额 14；D-149：C-630 快层瘦身先于 C-609、C-631 C-627 补（300 次 MALLOC_CHECK）、C-627 结论=没有复现、C-554 26 条逐条归属。

### 2026-12-24T21:58 已合 develop 枝清理（提醒 28→上限 20）
- 删了 74 条已合 origin/develop 的本地 docs-*/lane-* 枝（fsh-dev 保留、在用树上的枝保留）；lane/C-1216-482-operator-select-delete 已删，release-0-3-0 item.toml branches 不再列名（内容在 develop 177ab30b5a）。C-533/C-608 已合 integration 但未入 develop（349 钉在 177ab30b5a），下趟发布后再删。

## 2026-12-25T00:44+08:00 关卡 C-1216-658（1949e243cd）：快车道落 1949e243cd（C-650/630/658 同批）：DEFAULT_LAYER 加 -Jobs {jobs}；--jobs 16 随层命令；doc 一致；自测过

## 2026-12-25T01:55+08:00 348 起跑（pin 186c7246de76）；C-651 拆发布与 revert-restore
- 落点：53fa0df1134（01:36:45；批 = revert 567 @3fba7bcad3 + C-651 @c4719cd2a4；build 77.6s）—— revert 被 C-651 枝带的 C-567 副本 823523a59a 盖掉（src holdClosure( 7 处）；186c7246de（01:49:57；restore 枝 @2aeca1ae58：12 文件从 30b4d995dd 取回，非 3fba——后者丢 C-544 的 CAST/COPY/LEN 三段；落尖 holdClosure(=0、gotovm diff 0、build 75.5s）；c1d3c096cf（01:40:12 快车道 C-665）。
- 348：01:50:28 起 job 20261224-175028-186c7246（--publish --jobs 16，无 --layer；config.jobs=16、HOST_JOBS=16、16 of 16；第一组 16 vs 8 可比数）。预期被拒：落尖 31 条新 SIGABRT（C-651 rebind 无表 guard；nvm-residual 四后端 91 红/对 347 NEW=40），D-1225-26：b7f 落尖即停 348、留红表、从新尖起下一趟；1224-31 可编不可先落。
- b7f：nvm-residual 把 program.cpp 的 rebindFunctionValuesInSlot/rebindProgramFunctionValues 取回 3fba 样子（在 restore 已落之上）；进批前必须同组四后端读数 SIGABRT=0（D-1225-26）。
- C-651：c4719cd2a4 随 53fa0df 落尖，rebind 余项回卡；C-675 从新尖起（N vs 10N 计数）。C-665 已关（c1d3c096cf）。开 C-675/C-676/C-677/C-678/C-679/C-680；卡表 7 行 = C-672 1 + C-674 6。
- 清理：C-600 探针枝存档标签后删；C-461 保留（还做）。
**1224-31 落 `825288adcb`（02:49:21，seat-2，rc=0，build 80.8 s，基 `ca8cb1f33681`）**：parents `d50accd3d6` + `2fcd022846`；合 `lane/C-1216-640-adam-model-fetch`、`lane/C-1216-645-async-illegal-address`、`lane/C-1216-554-static-key-fold`（链 2439fdf98a → 51aa959620 → 2fcd022846）；`merge-base --is-ancestor` 三枝尖全 yes；生成物在宿主重生成 39.6 s exit 0；guards 全 0 above；moved-entries 0/0/0。**C-640/C-645（red-tests）、C-554（frontend-dedup）三卡已关**。**C-678 手工快车道批被 1224-31 到达挡回**（exit 3：尖动 + 新提交进编，未推，座位复位 d50accd3d6）；锁已由该批删掉，watcher 可跑。**b7f 落尖 `7c0e306920`（02:30:10）**：合 `C-651` 枝（4cb9 root-table fallback 恢复 + 7b29 vmap direct target），62 条 rebind 族 SIGABRT 修；另一趟 **348 已重启**：`20261224-183046-7c0e3069` pin `7c0e306920a8`，**02:30:43** 起，`--publish --jobs 16`（16 生效、load 16.59）；上一趟 348（pin 186c7246de）拒：9830 例、217 红、97 新、75 新崩（62 rebind 族 + 13 nodevm，b7f 两笔均修）。C-605 快车道落 `cf8dcb2587`（02:41:47，no compile 16 文件）；C-605 已关。
**348 已发布（2026-12-25 02:54，seat-1 报终态）**：job `20261224-183046-7c0e3069`（pin `7c0e306920a8`，02:30:43→02:54:18，16 宽、load 16.59）。原文：`[records] 2026-12-25-promotion-348: 9830 cases, 130 red, 0 new, 0 new crash, 0/0 re-run timeouts green`；`[done] no new red`；`[publish] origin/develop is 7c0e306920a8…`；记录枝 `aa2507767327` 落 integration `2fd7639d63`；tag `promotion/348`=7c0e306920a8。**develop 177ab30b5a → 7c0e306920**（落后清零）。旧 348（186c7246de）97 条崩的红无一留到新表；17 条 known_by_card 全为 C-672×4 + C-674×13；vanished 2（C-617/C-590 修复保持）。三数：build 30.2 s / test 274.6 s / total 304.8 s；CPU 9741/9830 带耗时（1767.6 s）；wait 1103 s；load 16.59→20.68。GPU 段 8：187 例 122 过 14 红 51 跳 7 拒，7 红无旧记录（不阻断发布）；async_native_submissions 因 CUDA_ERROR_ILLEGAL_ADDRESS 拒资源（C-645 的修在 1224-31 已落）。**计时口径疑点（seat-1 报，不挡发布）**：tree exit plan 970.7 s vs `[SPLIT] test` 274.6 s，差 ~660 s，未追；记此一行。
**1224-32 候车**：C-672@`338c263610`（-Changed 5538/26 fail、NEW=0、target 2/2、规则 29 三条、30 一处）、C-673@`f874cf15eb`（-Changed NEW=0）、C-653@`3dc3b18152`（-Changed 6885/60 fail、NEW=0、规则 29 放宽一条：八 MiB 显示串，依据 test-plans.md:1830）；C-664/C-666 后补。**C-653 报 docs/cli.md:585 与 margin 段仍写旧栈数（1 MiB 主线程留 128 KiB 底 / 31 MiB 以下保 ≥2 MiB 可用），已被实测推翻，归决策者改。**
**C-674 loop_residual 定位**：348 红表把 `modules.autodiff` 的 `loop_residual_grad.macro.nvm`/`.runtime.nvm` 作为 347 旧红带着（非 C-557 回归）；lane-nvm-residual 定位根因在 `ForwardRewrite::rewriteLoop`（loop 值 `(states..., collections...)` 后被重定向到 state，消费 loop 序列的 `last` 宏实参也被改成 state 元组）；资源后缀仅为实例显示名。**定**：仍归 C-674（不另开卡）、C-674 不关；13 条先交，随后修 rewriteLoop（先报方案），不改期望；C-682 交由 lane-moved-witness 在 C-594 交回后接。
**C-666 中期**（lane-exec-unify，尖 `a6d70bd4c5`，基 30b4）：target 12/12（conv2d_shaped_extent+nn_laws，两 known_fail 转绿）、conv2d_both_legs 4/4、compile/rulesets 95 + benchmarks.smoke 30 + parse.frontend 12 = 137/137、doc-links 过；-Changed 在跑。
**C-633 中期**（lane-loop-delivery）：blockForRead 修后 Array::viewAt 旧族 0，但 Release 600 仍 33/600 rc=134（~ProgramState free 堆破坏）；TSan 指向 `Object::count_` plain 读 vs atomic 写（T1 Tuple::set vs main giveBackTracedCount 同一地址）；已定在 C-633 内做窄修：count_ 读写统一成原子（base.h 定义处一处、relaxed、语义不变），再跑 600/TSan；lane-graph-fuse 核过其 C-518/C-548 不碰 count_。
## 2026-12-25T03:12+08:00 1224-32 落点（5d1dfa82fe，seat-2）
- base 2084521ea5；parents 9c90319b77 + 3d3c7a9a485f；lanes 672@338c263610、673@f874cf15eb、653@3dc3b18152；`total 592.0 s`、`pushed yes`；首推被拒（docs `9c90319b77` 移尖），自动重合并后落；`--atomic` 未拆批。
## 2026-12-25T03:20+08:00 Profile 9 计划点名读数（D-1225-12 二；seat-1，尖 89823fe355，不 publish）
- run `20261225_025838_51808_2tqa`：`[SUMMARY] total: 328, pass: 305, fail: 7, skip: 16, skipped by build: 16`；build 226.7 s/test 37.9 s/total 264.6 s；load 33.68→40.62；与 348 红表无交集。7 红立卡：C-686（consumer_compiled.jit declined main）、C-687（consumer_own_path.fvm region opens 2）、C-688（para.handoff appended=4）、C-689（para.wait fallback_other=2）、C-690（greedy 库 profile 下 does not compile）、C-691（cost_probes 两条 jit::compile 拒 several writings）→ architecture 4 / prl 2。16 build-skip：para.wait 13×release、handoff/writings/commit_checks 各 1×debug。证据 `D:\Projects\Camel-wt\merge-seat-1\test\results\fetched\20261225_025838_51808_2tqa\`。
## 2026-12-25T03:34+08:00 1224-33 落点（81cf60f0f3，seat-2，C-594 单独批）
- `Merge the batch built at 50293685f64f: lane/C-1216-594-compile-leaks`；落点 `81cf60f0f3`（base `0b277d42fe`）。C-674@`8c5e0d1181` 与 C-653 文档 `9255116105` 随后排（C-653 只文档走快车道）。
## 2026-12-25T03:44+08:00 1224-34 落点（ba66c1d068，seat-2，C-580 单独批）
- `Merge the batch built at 78107ad8889c: lane/C-1216-580-prl-jit`；基 `dd80bfb09b`；C-580 关。C-652@9d68ef11fd 与 C-674 随后排 1224-35。
## 2026-12-25T03:47+08:00 1224-35 落点（abafa0cda5，seat-2，C-652 单独批）
- `Merge the batch built at f5b51c0362f5: lane/C-1216-652-defun-mentions`；基 `05cf12ff3a`；C-652 关。C-671/C-674 随后 1224-36。
## 2026-12-25T03:57+08:00 1224-36 落点（e4267c048b，seat-2，C-671 单独批）
- `Merge the batch built at 5486fb78c81e: lane/C-1216-671-open-callback-external`；基 `efca69be05`；C-671 关（目标 29/26/0/3；rulesets 95/49/0/46；smoke 30/24/0/6；-Changed 5380/3409/18/1953 NEW=0 对 348；AST 0 stale；规则 29 零既有期望改动、+1 新用例与 AST 行；规则 30 三点）。1224-37 = C-674@22c264f71e。
## 2026-12-25T03:58+08:00 fsh-dev 落点（ef7e24e404，快车道）
- `Merge the batch built at 1af0eb92022d: fsh-dev`：camel-oversight `lines.js`/`measure.js` + 两份测试 + `internal/work/lines/frontend-dedup/cards.toml`（C-657 after C-624）；即第 45 条派工里的前件（C-657 等 C-624、按分支认车道、评分读交回枝分类按 import 找文件）。`-Cancel -CancelRun` 工具尚未在此落点，合入后再通知各车道。
## 2026-12-25T04:14+08:00 D-1225-49（tools）：C-681 归属、C-461 两趟、抽查 C-671/C-652/C-580
- C-654 关后 tools 线 0 条，C-681、C-655 还在：**C-609 或 C-607 谁先交回，谁接 C-681**（feat/para keep_keeps_every_round.fvm 自带超时没被收走、占构建机；查超时为什么不生效并修、写明谁在这检出上起的）。
- C-461 又挂两趟（排 9–22 分钟）：`-CancelRun` 随 `782d49d43a`（camel-remote: end one run of a checkout by its id）或下一次 fsh-dev 合投入位后一律用它；当前 integration `bb4683cead` 尚无。
- 抽查三笔：C-671 直接访问与回调分开记对；C-652 按函数型一族替换对；**C-580 两点 → prl 小卡 C-697（不挡晋级）**：①`hosted.cpp` build/appendGraph 写字节码范围进版本状态并清旧机器码、`std::fvm` apply 同段还有一份→收成一个函数；②appendGraph 别线程在跑时 `codeLease.reset()` 与 `jitEntry` 置零，同图版机器码正被另一解释器执行会被释放——说清谁保证没人跑，说不出就补保证，加 jit=true 运行中追加图用例。
## 2026-12-25T04:05+08:00 349 判词：拒（1 新红、0 新崩）→ 未发布；开 C-698
- job `20261224-195019-6aa7d37a`，pin `6aa7d37a3f`（含 1224-32/33/34 与 C-652；不含 C-674）；沿 03:50:19→04:01:32；develop 仍 `7c0e306920a8`，tag 348 不变。拒绝原文 `[number] promotion 349: develop's tags 348…`、`[unattributed] modules.graph node_kinds_match_the_graph`、`[records] 2026-12-25-promotion-349: 9860 cases, 129 red, 1 new, 0 new crash, 0/0 re-run timeouts green`、`[done] new red`；对照 348：new=1 newcrash=0 vanished=2 unread=0 attributed=0 unattributed=1 known_by_card=0；129 行红表 `internal/reports/2026-12-25-promotion-349-reds.tsv`（头 `# 133 failed in this layer; 4 taken in as known; 129 left in this table`）。
- 唯一新红 `modules.graph node_kinds_match_the_graph`（assert，`verification exited 1`）：kind 名闭包实参 `(item: T) => U` 丢、只剩 `pure`；疑因 C-672 `fc231e12586`（isResourceBinding 并 Function、`builder_generics.cpp` typeText 对 Function 绑定只拼 clause）→ **C-698**（function-value，lane-nvm-residual 先做）。vanished 2：`gpu.block_residency adam_three_rounds_cuda`、`modules.tiles gpu_scope.macro_of_a_function_the_run_chooses`（后者为 C-672 的 gpu_scope 转绿）。
- GPU 段（不决定判词）：7 red、记录 1、新 1（`c2_training_cpu_cuda`）、`adam_three_rounds_cuda` 转不红、5 条未跑（GpuScopeUnsupported）；待 GPU 空闲单独重跑 c2，红则开卡。三数：`[SPLIT] 30.2/318.5/348.7 s`、`[CPU] 9771/9860 (1779.5 s)`、`waited 576 s`；load 30.67→51.82；`[SUMMARY] total 9860, pass 9642, fail 129`；9860 例（348 的 9830+30）。
- 350：待 C-674（22c264f71e）与 C-698 修复都入 integration 后在最新尖起，基线 349 表。
## 2026-12-25T04:24+08:00 D-1225-51（tools）：死登记不清；C-461/C-698/C-687 收；C-686 按现状+R 另开 C-699
- 一、15 条死登记**不用清、也不影响排队**：`run-registry.jsonl` 只是读数（never a gate），槽由构建机锁管、进程没了锁就放；面板把 20 分钟没更新的行按“已弃”算；排队长是真有这么多趟。**更正**：`-CancelRun` 只处理进程还活着的那一趟（pid 不在就跳过），别拿它清死行、也别手改；`782d49d43a` 已在 integration（已核 rc=0）。
- 二、**C-461 收**：写实测 1.17、1.19 并注明当时机器有别的负载、不可比；17 个受影响计划与 TSan 过了再关。
- 三、**C-698 收**：实例键仍用整个绑定类型，只改显示名，不会混掉实例；期望只改 kind 名这三处。
- 四、**C-687 收为旧期望**：806dc649f3 后 main 里 loop 本身交出流、再由 collect 消费 → 开 2 个区域；**拉取 5 次 = 内层 2 次 + 外层 3 次（末次得知结束）**；用计数核对这个拆法，对得上就改，对不上回他。
- 五、**C-686 期望可改但不能只改数**（该用例守“消费流的循环能编成机器码”；现只剩 collect 被编、main 因造流整幅拒编、里面普通计算也回解释执行）：1) 本例按现状写——拒编 main 与 count、编成的是 collect，描述同步改（编成的消费者是 collect，其循环确实走“取序列下一元素”运行时辅助）；2) **另开 C-699（prl 线，排 C-548、C-633 之后）**：图里造流的节点交运行时辅助，图的其余部分照常编，不因一个流节点拒整幅图；判据：本例 main 能编成、拒编只剩交出流的图自身。
## 2026-12-25T04:27+08:00 D-1225-52（tools）：install 锁修在 fsh-dev 1d116db063；slot 0 是保留槽
- 一、install 锁已修（fsh-dev `1d116db063`）：留存产物时不再等读者——旧的被读就原样留、新的放同一钥匙下一位置（`.2/.3…`）并打印实际位置；合并位不再为别人排队占构建槽。**自检需真 flock**：seat-2 从 `1d116db063` 取 `internal/tools/host-slots.sh`，在构建机自己临时目录跑 `bash host-slots.sh self-test`，**12 项全过才合、有红发 DM 先不合**；**排 1224-37 之后第一**。
- 二、**test slot 0 空着是设计**：只给合并位与晋级用；普通车道只排 1、2，不算有槽没派；负载已超核数，再放开只会更慢。
- 三、seat-1 撤 `53676` 正确；撤完仍不走，43240 可自行结束 retain 那一个子进程（只这一个），脚本打印“没能留存”后继续。
- 四、`57380` 的登记行不见了，DM 在查压缩规则，不手改。
## 2026-12-25T04:31+08:00 1224-37 落点（41a217b9d8）：C-674 关，红表 13 行删；fsh-dev 8aef037b72 合入
- `41a217b9d8` = `Merge the batch built at 5bd13fa1e1e3: lane/C-1216-674-function-value-refusals`；C-674（`22c264f71e`）已入尖并关（--commit 41a217b9d8）：13 target 13/13；plan 618/580/37/1；graph_facts rerun 15/15；compile/rulesets 95/0；smoke 30/0；guards/traces 绿；规则 29 两处 graph_facts 期望更新（依据同 rewrite_inline）；规则 30 三处。`internal/reports/2026-12-25-promotion-reds-cards.tsv` 删 C-674 13 行（余 C-682×2、C-685×1）。
- `8aef037b72` = `Merge fsh-dev into integration`（父 0917afec + `1d116db063`）：**install 锁修复（1d116db063）与 `-CancelRun`（782d49d43a）均已在尖**（已核 merge-base rc=0）。seat-2 仍补 host-slots self-test（12 项；有红发 DM）。
- 350：只等 C-698；C-674 已赶上（可一起进 350 基线）。
## 2026-12-25T04:34+08:00 1224-38 落点（cf5cd5e1ea）：C-666 关
- `cf5cd5e1ea` = parents `6a52d8d25b` + `e3b665b137`（`Merge lane/C-1216-666-conv2d-shaped into integration`）；`build (1 merge(s)) exit 0 in 53.7 s`、regen 38.3 s、guards 0 above（internal 297/300 files、82616/85000 lines）、moved-entries 9027→9027；无到达重合并（新 host-slots 生效，retain 未再等锁；整批 3 min 出头）。C-666 关（--commit cf5cd5e1ea）：两目标转绿、known_fail 摘除；组合 149/149；both_legs 4/4；-Changed NEW=0（仅 C-698 漂移）；rulesets 95/0；smoke 30/0；AST 0 stale；guards/traces/doc-links 0；规则 29 三处；规则 30 一处。
- 1224-39 待 C-698（`lane/C-1216-698-kind-name`）交回即起（小批单枝）；**350 只等 C-698 落点**（C-666 已落）。
## 2026-12-25T04:42+08:00 交回/归因：C-686/687、C-548 收下；c2 归 C-701；C-609 NEW=1 为 C-698 漂移；1224-39/40/41
- **C-686/687 交回**：`lane/C-1216-686-stream-consumer`@`d992b3e9b2`（base 0bea3e62a2；只改 `stream.plan.toml` +8/−8、无源码；profile 定点 2 PASS、`-Changed` 162/128/0/34 **NEW=0**、点名组 125/73/0/52、guards/AST/traces/doc-links 0；C-687 5=内层2+外层3 末次得知结束；规则 29 逐条含 fastvm“交付流 LOOP 不编译”行、规则 30 无实现变更）→ **1224-39**（test-only、`--no-build`）。C-681 按“下一条交回”给 lane-rule-engine-b（随后 C-655，C-699 留后）。
- **C-548 正式交回**：`lane/C-1216-548-string-return-ownership`@`2f44d4b05a5`（6 文件 +34/−82、无测试文件、基 5fecb7d348）；Counts 27/27（`025602_57924_p33q`，nonzero 146 vs 旧基 340）、Release 27/27（`031448_5720_xlh8`）、ASan 27/27（`033240_47676_dkr5`）、`-Changed -Backends all` 7438/7307/93/38 **NEW=0**、补读 smoke+rulesets 123/71/0/52（含 b2_nbody PASS）、guards/doc-links/traces 绿；规则 29 无改动，规则 30 一处（`exec_plan.cpp` 删 `programRootValuesKept`/根标记/`isStaticHold`，grep 0）→ **1224-41**（C-698 的 1224-40 之后）。
- **c2_training_cpu_cuda**：348 二进制绿 / 349+ 红 → 这批带进来的；348 为 3×Mlp+(Mlp,Mlp)，现 downloads 5=1×Mlp+2×f32[...]+2×float，CPU 路径断言失败；**疑因 C-640 `ca95bf37fd2`**（resident_flow.cpp：循环序列携带设备叶，C-640 分支尖，1224-31 批）→ **C-701**（red-tests，lane-fact-layer 排 C-639 之后）；不 gate 350。
- **C-609 `-Changed`**：1354/1032/15/305，**NEW=1 = `modules.graph node_kinds_match_the_graph`**（C-698 基漂移；C-609 枝基 dd80；单跑复现）；裁 (a)：不改期望，交回注明 NEW=1=C-698、C-698 落点后清。
- 1224-39 = C-686/687（已起）、1224-40 = C-698（等交回）、1224-41 = C-548；350 只等 C-698。
## 2026-12-25T04:44+08:00 1224-39 落点（6ffa2cc867）：C-686/C-687 关
- `6ffa2cc867` = parents `64a435a9de` + `d992b3e9b2`（`Merge lane/C-1216-686-stream-consumer into integration`）；基 `64a435a9deec`；只改 `stream.plan.toml`（`no compile: none of the batch's 1 file(s) is a path the build reads`）；moved-entries 9027→9027；guards 0 above；落点在 origin 已核（`d992b3e9b2` 为尖祖先）。
- C-686 关（--commit 6ffa2cc867）：main 拒编、编成 collect（runtime helper），FVM region_opens=2；profile 定点 2/2 PASS；`-Changed` NEW=0；规则 29 改 stream.plan.toml 期望与说明（写明 compiled consumer 是 collect、count 被拒），规则 30 无实现变更。C-687 关：pulls 5=内层2+外层3（末次得知结束）、region_opens 2；读数同上。
- C-681 已派 lane-rule-engine-b（下一条交回）；1224-40 = C-698（等交回），1224-41 = C-548；350 只等 C-698。
## 2026-12-25T04:52+08:00 C-609 交回（排 1224-42）；C-655 改派 lane-stream-s3-fuse；C-693 第二轮打点
- **C-609 交回**：`lane/C-1216-609-...`@`e02385db96`（base dd80，42 文件 +137/−25，6 笔 range-diff 等价）；点名 136/136 PASS（395/136/0/259；3 条首趟超时重跑过按原样记）；`-Changed -Tier fast` 1354/1032/15/305 = **14 旧红（全在 348 表）+ NEW=1 `node_kinds_match_the_graph`（C-698 基漂移，非本枝；单跑 `043613_28572_0c90` 复现，未改期望）**；compile/rulesets+smoke 125/73/0/52；guards/traces/doc-links/citations/AST 0；known_fail 3→2（余 2 条 C-664 ONNX）；126 断言 TSV 未改 → **排 1224-42（C-698 落点后换底到含 C-698 的尖，NEW=1 自清）**。
- **C-655 改派 lane-stream-s3-fuse**（C-609 交回后空出；只读查 host `/tmp/duckview` 与 `/tmp/pointcore` 来历；不打开个人内容、不删；结论发 DM+协调者）；C-681 在 lane-rule-engine-b。
- **C-693 第一轮打点**（facts.cpp 临时）：stress 30 条 21 PASS/9 SIGSEGV（扰动少一半）；C693_STALE 从不打印 → 不是 Store `alive_`/`graphEnds` 能认出的图；9 条 6 在 `Store::closureVersionsLocked`、3 在 `Store::obtainValue→buildExecPlan→programOf`；第二轮加 `GCGraphManager::programOf` 的 `graphSpace().isAllocated` 检查（打印 `C693_PROGRAMOF_GRAPH_FREED`/`PROGRAM_FREED`）并保留 facts 探针；最终提交不得留打点。
- 队列：1224-40 C-698（等交回）→ 1224-41 C-548 → 1224-42 C-609；350 只等 C-698。
## 2026-12-25T04:58+08:00 C-698 交回（排 1224-40）；350 只等它
- 枝 `lane/C-1216-698-kind-name`@`8005e24492`（基 cf5cd5e1ea；`9fcbb75ab9` 期望、`8005e24492` argNames；未推、树净）。根因两层：① C-672 `fc231e12586` 有意把 Function 资源绑定 kind 名改成只拼 clause（`run<uses var console>` 两处已改，modules.graph 漏改）；② clause 拼 `toString(resources)` 未传回调 argNames → `item` 退成 `#0`。修：保留 clause-only，`builder_generics.cpp` 子句打印传 argNames；`bindingsText` 不动。
- 规则 29（`test/plans/feat/modules/graph.plan.toml:node_kinds_match_the_graph` 及命名注释）：`prelude::map<int, int, (item: T) => U pure>`→`prelude::map<int, int, pure>`；`prelude::fold<int[], int, (acc: U, item: match …) => U pure>`→`prelude::fold<int[], int, pure>`；`prelude::map<NodeKind, Node, (item: T) => U uses [item, graph::graph]>`→`prelude::map<NodeKind, Node, uses [item, graph::graph]>`。依据 `design-principles.cn.md:411`（5.2 实例键=模板+类型实参+常量实参；资源是类型的一部分）、`graph-model/model.cn.md:27`（实例名=模块+限定名+签名+类型实参+常量实参）；不是放宽（kind 列表仍逐项精确相等；回调形参与结果由模板+类型实参固定；第三处保留源形参名）。
- 读数：单测 green `042703_45988_pq8z`；换底后 `-Changed` `043358_18168_xrtq`：node_kinds PASS 97.12 ms、`total 5241 pass 3304 fail 18 skip 1919`，**NEW=0**（18 红均在 348 表）；guards 0 above、traces 0、AST 0 changed/0 stale。规则 30：一处（builder_generics.cpp clause 文本，旧无 argNames 的 toString(resources) 对 Function 已被带 argNames 的 SignatureText 取代；无旧路/无第二处诊断）。
- 排 **1224-40**；350 只等它（C-674/C-666 已在尖）；落点后关 C-698；1224-41 C-548、1224-42 C-609。C-681 在 lane-rule-engine-b；lane-nvm-residual 续 C-685（先）→ C-701（后）。
## 2026-12-25T04:52+08:00 1224-40 落点（5c5429ad13）：C-698 关；350 起
- `5c5429ad13` = parents `60bb005ebc` + `44b4edb737`（`Merge the batch built at 44b4edb73769: lane/C-1216-698-kind-name`）；`8005e24492` 是尖祖先（已核）；基 `78213ed4237d`；1 of 2 files reach build（builder_generics.cpp）；regen 52.7 s；guards 0 above；moved-entries 9027→9027；到达重合并后推成。
- C-698 关（--commit 5c5429ad13）：clause-only kind 名保留、传 argNames 使 `uses [item, graph::graph]`；node_kinds_match_the_graph green（`042703_45988_pq8z`）；`-Changed` `043358_18168_xrtq` NEW=0（18 红全在 348 表）；规则 29 三处带依据（5.2、graph-model 2.2）；规则 30 一处。**350 现在起**（seat-1：最新尖、`--publish --jobs 16`、基线 349 表）；1224-41 C-548、1224-42 C-609 在后。
## 2026-12-25T05:22+08:00 C-690 交回（排 1224-43）：greedy profile 夹具旧写法
- `lane/C-1216-690-greedy-fusion`@`b6430b66f8`（base eba3e57748；1 文件 +1/−1 仅 `test/cases/opt/writings/greedy_fuse.cml.in:49`，无产品代码）；根因夹具旧 `edit d = p` → parser 只读 `edit d from s`（parser_expr.cpp:87-96、2027-2057）；非 profile 特有（Release 同错），该条 tier=slow 故 Release fast 不跑。修=改夹具为 `edit d from p`。
- 读数：profile 点名 `042658_656_kxeq` 1/1 PASS（同 binary ffd49b480a5e）；`-Changed`（base eba3）8/8 NEW=0（`043339_13888_kmba`，未选到 modules.graph）；rulesets+smoke `044146_50048_x90z` 125/125；guards 0/traces 0/doc-links 0；规则 29 无期望改动（only `.cml.in` fixture；old_edit_spelling.cml 否定例保留）、规则 30 未动。
- 排 **1224-43**（C-609 之后，测试小批）；lane-exec-unify 接 C-691。
## 2026-12-25T05:28+08:00 1224-41 落点（d29874bfcb）：C-548 关；1224-42 C-609 起
- `d29874bfcb` parents `f2c2c02295`（到达尖）+ `5079920d04`（`Merge the batch built at 5079920d046e: lane/C-1216-548-string-return-ownership`）；`2f44d4b05a` 是尖祖先 yes；基 `409805d7d15d`；6/6 文件进编；build ~4 min；regen 49.9 s；guards 0 above；moved-entries 9027→9027；到达 4 笔 0 build input 重合并后推成。
- C-548 关（--commit d29874bfcb）：string-return ownership；Count/Release/ASan 27/27；`-Changed` 7438/7307/93/38 **NEW=0**；smoke+rulesets 123/71/0/52；MarkSweep 62/556 PASS；library_gradients 5039→C-700；规则 29 无期望改动；根保留在 `exec_plan.cpp` 一处移除。
- seat-2：C-609 与现尖 preview 干净（C-698 的 builder_generics/graph 改动不冲突）→ **1224-42 C-609@e02385db96 起**；之后 1224-43 C-690。C-548 落后：lane-graph-fuse 换底 C-694 重验；lane-reds-448 换底 C-700（可删 C-548 枝）。
## 2026-12-25T05:32+08:00 C-681 交回（否掉卡前提；改 camel-remote 拒绝 fast-lane 检出的 plan 运行）
- 枝 `lane/C-1216-681-timeout-collection`@`3046b818c1`（基 f2c2c02295；+58/−0 两文件；未推、树净）。**超时器与用例没挂**：run 58560 日志 `stream.out` 第 6004–6005 行 `keep_keeps_every_round.fvm killed ... after 60190 ms cpu 58358 ms (97%)`，紧接 `[PASS] ... timed out on the first pass, passed in 67.33 s on re-run`；整趟是 21 个 plan 的 `-Changed`、12 条 `[TIMEOUT]`+双倍界重跑、load 26.9–43.1，取消时在 `[PLAN] feat.modules.json_value`、无 `[SUMMARY]`；24–27 min 是整趟占座。**谁起**：C-569 车道这一趟（history 首记 lane-p6-audit；02:22 发起者自认 **lane-kernel-tidy**），在 `D:\Projects\Camel-wt\fast-lane` 用 `-Changed -ChangedBase origin/integration -Jobs 8 -QueueOnTreeLock` 起跑；camel-remote 按检出叶名记成 lane `fast-lane`，看似无主。
- **修**：`internal/tools/camel-remote.ps1` 在 trace/transfer/build 前按 `scripts/fast-lane.mjs#writeState` 写的 `camel-fast-lane.json` seat 拒 plan/check/record 运行；`-Reserved -Kind merge/promote` 的快车道自身 host check 豁免；不硬编码路径。不改 timeout、计划、用例。规则 29 无期望改动；规则 30 n/a（未动 src/compile）。
- **读数**：`args.test.ps1` 177/0；`run-tests-gate.test.mjs` 40/40（含 silent.killed）；真实 `fast-lane -Plan smoke -Build release` **exit 2** 报“fast-lane watcher's checkout…recorded as lane 'fast-lane'”；guards 0、traces 0、doclinks 0；主树泄漏 0。详情 `out/handback-681.md`、`out/rule29-681.md`、`out/rule30-681.md`。
- 排最前（规则 10 工具/闸门修复；只动 internal/tools → 快车道单独成批；推前须在合并树经 camel-remote 真跑一次不带计划的最小运行）；lane-rule-engine-b 接 C-699。