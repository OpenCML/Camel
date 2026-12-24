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