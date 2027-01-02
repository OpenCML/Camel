> 2026-12-31 留存清理（internal 过行帽）：本文件 2026-12-30 前的条目正文已归档到 `Camel-Archive/internal/work/lines/tools/history.md`（sha256 `6db11b20478625a6023ef504284084adf03eecf3bde8f248ca40c13c7db36df9`），逐字内容在提交 `7c3b5de1cb09a941be12c94ac9408416d5cf0a40` 及更早；本文件只保留 2026-12-30 起的条目，并在下面留下归档部分各关卡的标题行（`lines` 由标题行识别已关的卡），此后只追加。

## 2026-12-24T21:12+08:00 关卡 C-1216-604（f4a3a30606）：快车道落 integration 70985250a4（21:09）；自测 5 项+最小 host 运行 exit 0；-CleanupOnly host 实测 244s；guards 0；C-605-tmp 同批
## 2026-12-24T21:19+08:00 关卡 C-1216-611（078a7c015e）：1224-26 批落 177ab30b5a；读数为 [NEW] 0
## 2026-12-24T23:28+08:00 关卡 C-1216-634（b3d41a7dae）：根因: commit-graph 旧(12/03)+C-603 三条孤儿 du 扫 D:；for-each-ref 80.17s->1.78s、fetch 25/22/22.7->17s(网络)；commit-graph write --reachable 106s、multi-pack-index write 2.3s
## 2026-12-24T23:28+08:00 关卡 C-1216-603（368d984725）：D 35.47->65.53GB、host / 69.5->94.7GB（/tmp 38->27G）；删 41.7G（第2类四条+名单先存）；第(3)类只列；三条 du/Robocopy 已清
## 2026-12-25T00:13+08:00 关卡 C-1216-660（e3d1af842a）：不用做：决策者已在 fsh-dev 改宽度（只 -Kind promote 到 16；合并位/车道仍 8；GPU 观测段最多 8），随 fsh-dev 快车道；本卡取消
## 2026-12-25T00:57+08:00 关卡 C-1216-662（82ab8f72f1）：快车道落 82ab8f72f1（f1210f2390）：camel-remote 注释与 cdbe861dd9 行为一致；无行为改动；最小运行 host 收尾 exit 0；guards 0 above；自测过
## 2026-12-25T00:57+08:00 关卡 C-1216-663（82ab8f72f1）：快车道落 82ab8f72f1（5f0641838c）：cpu_ms*4<=child_ms（原 *10）；规则 29 旧/新/依据在交回；waiting 例点名 PASS、busy 例为 345 既有环境红；guards/AST 0
## 2026-12-25T01:03+08:00 关卡 C-1216-650（1949e243cd）：快车道落 1949e243cd；主仓实跑（干净 develop 177ab30b5a2e，dry-run/--no-host）：commitGraph ok 3695ms；packs 81→MIDX ok 274ms；forEachRef 353→345ms（独立量 532→449ms，1764 refs）；无 gc/repack/prune，主仓干净
## 2026-12-25T01:16+08:00 关卡 C-1216-659（422dcda0d2）：1224-29 落 422dcda0d2：lane/C-1216-659-build-info-test-sources @07627a03be 把编进 install 的 test/cases 源纳入 BUILD_INFO_ROOTS 指纹；test-only 改动触发重建、其余 test 不纳；自测过
## 2026-12-25T02:42+08:00 关卡 C-1216-605（cf8dcb2587）：12 check tools switched to tempDir with failure-path self-tests; 10 selfchecks added; remaining list 186 files; -Changed NEW=0; guards/AST/traces 0; rule 30 single source
## 2026-12-25T02:53+08:00 关卡 C-1216-656（b58d65021d）：host-only: four-class table; 4 old .tmp FE2 install snapshots (1.10GB) deleted under four checks; retained libs and caches untouched; evidence in D:\Temp\C-656-handback.md
## 2026-12-25T03:21+08:00 关卡 C-1216-684（a525953e8a）：34 of 35 merged branches deleted after checks (content on origin/develop, no worktree using them); 1 kept in outline-id-free (C-633 active, dirty); list D:\Temp\C-684-delete-list.txt; no remote or archive touched
## 2026-12-25T03:58+08:00 关卡 C-1216-654（清理：host /tmp 与 D:\Temp；lane-fmt）
## 2026-12-25T03:46+08:00 关卡 C-1216-654（14fdf215fb）：groups 5/7/8/9 cleaned after owner/age/process/archive checks: g5 3128MB, g7 2085MB, g9 942MB, g8 113 of 115 items (65 reading logs archived first); kept aa2ff-out, 6ed4-out, c470, c366-base-size, an other-owner directory (别的用户); c603-after 4 listed; no unique readings lost
## 2026-12-25T04:49+08:00 关卡 C-1216-655（bebc381588）：一处**别的用户**的目录：birth 2026-12-17 17:25:52, 136 files/0.84GiB (124 npz Real3D-AD 5 classes, 6 png, 5 py, stats, pycache), no .git/README/remote, not Camel; 另一目标目录 absent (same as C-654); not deleted; 别的用户 to confirm
## 2026-12-25T05:39+08:00 关卡 C-1216-681（b8ce953d08）：handback 5ad9f03a34: rejects plan/check/record/bypass runs on the fast-lane watcher checkout (seat from camel-fast-lane.json); merge/promote -Reserved exempt for -Build release -RunCamel and -NoBuild -Check host-slots (both exit 0); rejection names the user's own worktree; args test 181/0; no compile; rule 29 no expectation change
## 2026-12-25T07:09+08:00 关卡 C-1216-707（f917c2b26b）：handback 5e24346432 landed af375c2ba4 (fast lane with C-625 batch1; 5 tool files; no compile; rule10 minimal run on merge tree 20261225_065408_54556_jrsc rc=0): run-registry 19/0, args 181/0, old-run end and dead-row abandoned proven in real lane
## 2026-12-25T08:27+08:00 关卡 C-1216-708（f6e799a109）：旧事项机制清掉：work.mjs/items.js、backlog 与专属代码文档删净（53 文件 +395/−9045），README 只讲线与卡；引用清点/guards/traces/AST 绿；快车道落 f6e799a109（Owner-Rule-Change 重写）。
## 2026-12-25T10:23+08:00 关卡 C-1216-722（a592ae46f3）：快车道落 a592ae46f3：无空闲卡时列占卡进程（gpu_uuid/pid/process_name/used_memory + ps 用户/启动/命令，截 160）；只读、门槛 1024 未动；自测 24/0；AST 6303/0；guards 0；traces 1/0；runner.plan 整条 400s 超时属负载环境
## 2026-12-25T15:54+08:00 关卡 C-1216-743（9f1e9a05f7）：C-743 落 66（合并提交 9f1e9a05f7，尖 06b4c055fe 之后）：6 文件全 internal/tools/（camel-remote.ps1、host-slots.sh、camel-remote-cleanup.test.ps1、camel-oversight/{client,index,measure}.js，+918/−60）；快车道 --no-build + 工具自测 + host-slots 18/0（宿主机 bash 原样）+ camel-remote 不带计划最小运行 exit 0；.ps1 两壳 124/0；记录落目录内 .camel-size（D-152）、旧相邻 .size 不再读；落点后立刻 install 新宿主工具、第一趟 usage/enforce 到上限内（不手工删）。
## 2026-12-25T17:55+08:00 关卡 C-1216-735（f2fc07bf7b）：69b 落 f2fc07bf7b（C-735@7ae62bc8e75 入尖）；同批 C-571/C-739；moved-entries 9069→9088 加 19
## 2026-12-25T18:24+08:00 关卡 C-1216-725（bee400ef91）：只读清单交回（无提交、树净；记录在 tools/history 18:12）：worktree 31（主检出+25 注册+gate 3+G 2）、Camel-wt 105 目录/19.1 GiB、host 22 checkout/29.0 GiB、租约 119 条全过期、5 merged 闲置树、frontend-typing detached 1,637 MiB、host 旧镜像 2,738 MiB、nopub2.git 39 MiB、gate bisect 54.8 MiB；清理另开 C-1216-755
## 2026-12-25T18:44+08:00 关卡 C-1216-755（a43f8512a2）：清理完成：根 5,292 文件+79 目录存档后删、5 树 3 移 2 空目录留、frontend-typing 留、host 两镜像 -Clean、refcount-base 误删记明不补、lease 119→15；存档未删、按类型页已报 DM
## 2026-12-25T19:27+08:00 关卡 C-1216-709（84fa2f70e4）：fsh-dev 827a7ef83a + 0e841f8ffe（redeliver 检查先换 home 再载插件）走快车道落 84fa2f70e4（19:27）；重启后未送达派工自动补发（10 条全绿）。
## 2026-12-26T16:20+08:00 关卡 C-1216-728（27b0fd488c）：装配锁枝已合入（27b0fd488c2，批 da6fdbeb548a 里的 lane/C-1216-728-build-install-lock）；归决策者做，卡随 D-1226-26 收尾关闭
## 2026-12-26T17:55+08:00 关卡 C-1216-774（b6cfbb5e2e）：6h 保护落 b6cfbb5e2e：最后写入在 CAMEL_READINGS_YOUNG_MIN=360 分钟内的一趟不进 cap 两规则、超 cap 照报并留下次；自带测试 12+ 行；量测 6h 内 139 趟均未动
## 2026-12-27T00:19+08:00 关卡 C-1216-804（acf51f7fed）：批 96 落 acf51f7fed；snapshot(update=True) 加格式往返门（CHANGED 拒绝写）；自测三例；-Changed 2/2 NEW=0；-UpdateAstHashes 走新门
## 2026-12-27T05:17+08:00 关卡 C-1216-785（95c0f3c8ca）：785 被 D-1227-47⑤ 取代（改为删已有结论旧记录、留论文/发布）：打包枝 3 笔（469d36d265 等）存档 tag wip/C-1216-785-readings-archive 后删 lane 枝；卡关，无提交。
## 2026-12-27T06:38+08:00 关卡 C-1216-846（4543dba136）：只读量完：17 GB 是构建期临时占用 06:06–06:14 还回 ~9 GB，窗口净增 ~1 GB；报告列 camel-work 83.4 GB/slots 30.9/retained 19.5//tmp 31.9/ccache 30.8 GB；留存项 test/results 16.8 GB、/tmp 遗留 tar 10.4 GB 无规则管；host tangshan88。
## 2026-12-27T09:17+08:00 关卡 C-1216-851（ae5f64dffa）：851 随快车道落 ae5f64dffadc（08:20:39；p1=c2ea9c0c、p2=e8a2f789c7；3 文件 +178/−15：SKILL.md、camel-remote-cleanup.test.ps1、camel-remote.ps1；no compile；合并树自测全过（cleanup 142/0 等）、camel-remote 不带计划最小运行 exit 0）
## 2026-12-27T11:40+08:00 关卡 C-1216-871（89a82a0c3f）：871：构建机 tangshan88/88zjwei 无持续 20G/h，是构建尖峰涨落（free 146–154G）；增长=自家构建：.slots 32G（26.6G 是 debug/sanitize 安装）、git pack 8.6G、ccache 34G、.readings 19G、/tmp 49.6G；别人/docker 静态；删 709M、其余留。
## 2026-12-27T12:50+08:00 关卡 C-1216-874（bda5f17c2f）：874 完：自己 >1 天旧探针清 2.11 GB（255 探针目录+1225 散文件归档 308 MB+7695 工具临时目录）、清单留档；未动 docker/日志/他人；9 检出 205 MB×9 无共用已点名、按指示不改。
## 2026-12-27T17:25+08:00 关卡 C-1216-892（e96d78f134）：oversight 插件绑定/重绑设会话工作目录为绑定行 worktree、解绑留在原树；子代理单测过、node --check 过；落 e96d78f13437；moved 9100→9105；traces 0。
## 2026-12-28T00:36+08:00 关卡 C-1216-723（2c0bd37967）：落 e8b9921f14（merge，p1 88504e3df69f + p2 b985f9c5b8d9；fb21d8148e is-ancestor rc=0；2 文件 +40/−16；builds 0）；合并树无计划 camel-remote 最小运行 REMOTE_EXIT=0（run 20261228_003346_45996_ez8p；restored build/camel-module-links-* 等 9 条新行为生效、RUN_EXIT=0、TREE_STATE=clean）。
## 2026-12-28T01:22+08:00 关卡 C-1216-867（5b24e331a9）：落 5b24e331a9b（批 d667eab4e41）：parsecheck 重记快照（窄/整批）对新增与变动行跑 format 往返，changed/unstable/dropped/duplicated/unplaced 任一非 0 拒写并点名；自测（坏文件拒、好文件照写、旧格式器上 820a3f09a3 两例被拒）；快慢层条目未改；规则 29/30；guards/AST/traces；树净。
## 2026-12-28T01:22+08:00 关卡 C-1216-929（d2cddf83d6）：落 d2cddf83d63（批 d667eab4e41）：参考页列算子声明（scripts/stdlib-reference.mjs 不再跳过 func operator 声明）；--verify-ops 过；规则 29/30；guards/AST/doc-links；树净。
## 2026-12-28T17:17+08:00 关卡 C-1216-1054（7a7c1171c4）：快车道落 7a7c1171c48f；自测 68 项过、最小运行 exit 0；10 趟新脚本编译 113–887 目标/32–441 s（旧 1087/2011.5）、exit 0、无未定义符号。
## 2026-12-28T18:12+08:00 关卡 C-1216-1055（dd3719e762）：快车道落 dd3719e7629b（2 文件 +9/−3）；自测 34/0；规则 10 最小运行 exit 0；1055 后 1013 树编译 slot tree: 41 of 11515（旧 24546）。
## 2026-12-28T19:30+08:00 关卡 C-1216-1057（d3eeecd952）：摘 fsh-dev abf 快车道落 d3eeecd952；工具自测过；验证 run 20261228_183444_63504_iozi 有 build slot returned 行（ast-hashes exit 0、process-traces report-only）；1048 ad 快车道 33cd2f6f0a 带同脚本。
## 2026-12-28T20:03+08:00 关卡 C-1216-1061（8ec4148d2b）：快车道落 8ec4148d2b11；自测 20 个全 exit 0（含 check-tail 67/0、壳差异更正）；合后第一趟真运行：合并树 host run -RunCamel test/cases/modules/graph_pass/typed_target.cml exit 0、正常收尾（builds 0、不带计划）；无回归。
## 2026-12-28T20:03+08:00 关卡 C-1216-1061（8ec4148d2b11）：快车道落；1061 关；合后第一趟真运行读数补上
## 2026-12-28T20:45+08:00 不做 C-1216-1065：D-1228-174：不开；fsh-dev 剩余几笔全在 1052 里，决策者把 integration 合进 fsh-dev 后自然无差
## 2026-12-28T22:46+08:00 关卡 C-1216-1069（8c60021806）：cleanup audit: list, classify, copies; the rule: only a hard-coded list, item by item; three residual dirs untouched
## 2026-12-29T00:01+08:00 关卡 C-1216-1075（3578495cac）：落 3578495cace（scripts/host-cleanup-list.sh 与用法说明；自测 88 checks 0 failed；快车道、不编译）。
## 2026-12-29T00:59+08:00 关卡 C-1216-1060（f0eaa4b5dd）：落 f0eaa4b5dd：gate-static 12/13（只 document snippets 19/935 红→1080）；-Changed 2516 项、21 红全既有；26 文件 +189/−153（call_func.cpp 一枚 include 尖已有、blob==合并前 1dd0a3be）；Generate/guards/traces 过。
## 2026-12-29T02:32+08:00 关卡 C-1216-1092（df9f332de0）：两个 selftest 在构建机各 exit 0（run.mjs: runner self-test ok，含一条 timeout-margin SKIP 如实记；gpu-lock: two runners did not overlap）；首趟仅因临时树无 Release 安装 exit 1，非用例红；读数见 tools/history。
## 2026-12-29T19:15+08:00 关卡 C-1216-878（93baa30a91）：快车道落 93baa30a91f0（lane/C-1216-878-daily-slow-auto @b6dddd07e043，no compile，第二父 78db72a1ba）
## 2026-12-29T23:32+08:00 关卡 C-1216-1136（22c86bd8cb）：快车道落 22c86bd8cb（与 1147，no compile）：camel-remote guard/取消/早退清 out/latest 残留符号链接（只 unlink 链接、不动 target/retained）；自测 51 检 2 失败皆既有计时用例；合并树最小运行 RUN_EXIT=0/TREE_STATE clean、out/ 无 latest、安装仍在、无 -NoBuild refused；19 条 camel-remote 自检 exit 0。

## 2026-12-30T03:23+08:00 关卡 C-1216-1173（3ad13035d1）：ccache 报告两行点名缓存目录（版本行 cache $CCACHE_DIR、build 后行 (cache …)）+ 注释，无中间档、阈值不动；自测 22/23 .ps1+2 .mjs（1 条既有 pwsh 7.7 Int64 失败）、最小运行 CAMEL_REMOTE_EXIT=0；快车道落 3ad13035d192。

## 2026-12-30T03:28+08:00 关卡 C-1216-1173（快车道落 3ad13035d192）
- 两处 print 点名 ccache 目录：版本行 `ccache: …, cache $CCACHE_DIR, bound $CCACHE_MAXSIZE`；build 后行 `ccache after build (cache ${CCACHE_DIR:-}): …`；+6/−3 一文件，无中间档、阈值不动。自测 22/23 .ps1 + 2 .mjs（1 条既有 pwsh 7.7 `ConvertFrom-Json` Int64 失败，5.1 下 68/0）；最小运行 `CAMEL_REMOTE_EXIT=0`、`[camel-remote] ccache: ccache version 4.5.1, cache /home/zjwei/.cache/ccache-camel, bound 20G`；自测/最小运行在合并树上重跑全绿（`check-tail 68 s`）；快车道 `3ad13035d192`。真实缓存 91.12%（裸 `ccache -s` 读默认缓存 3.55% 是量错）。

## 2026-12-30T03:42+08:00 1171 交回（删 -AsMerge 与合并选测试读法）→ 快车道
- 枝 `lane/C-1216-1171-remove-as-merge` @ `5d94bcc44dc`，底 `308f20a622`，17 文件 +119/−1082（净 −963）；树净；merge-tree 对 `a5016fb1a7` rc=0（树 `062deb6dd1`，只差 `internal/work/lines/defects/cards.toml`）。
- 删：`camel-remote.ps1` 的 `-AsMerge` 开关/帮助、base+reading-tree 块、`Get-CamelAsMergeBase/Layer/SelectionVerdict/CheckoutDrift/Restore-CamelCheckout/AsMergeArgRefusal` 及 `Get-CamelLayerKey`、只服务它的 `-Entry/-GcMode` 拒绝与 push refspec/注释；`camel-remote-args.ps1` 上列 helper；`scripts/lib/merge-selection.mjs`；`test/tools/as-merge-args.test.mjs`；`runner.mjs` 的 `--as-merge` 解析与选择分支、`asMergeBackends`、`asMerge` 选项、`--relevance-order` 条件。留：`-Changed` 基与快层、`-Plan/-Entry`、`--changed --list`、`--list-backends`、`CAMEL_READING_MODE=merge` 记录机制；`-Kind` 缺省 lane、`-Kind merge` 显式仍可。
- 拒绝：camel-remote `-AsMerge` → 参数绑定「找不到与参数名称 'AsMerge' 匹配的参数」exit 1；runner `--as-merge --list` → stderr「--as-merge was the merge-selection reading, which is gone; …」exit 2、stdout 空（在 --list 短路之前拒）。
- 读数：PS 自测全绿（`camel-remote-args` 154/0、`internal/tools/camel-remote-*.test.ps1` 23 个 + new-worktree + 其余 12 个 internal/tools/*.test.ps1、check-tail 68/0；`hook-integration.test.ps1` 12/4 是尖上既有、相关文件不在本枝 diff）；merge-batch 自测 18/18（61 checks）；node multi-backend-records 6/0、selection-ast-scope 7/0；宿主 selfchecks run `20261230_031340_9012_nonz`：`total 36, pass 35, fail 0, skip 1`；最小运行 run `20261230_030716_50000_h5vn` exit 0；guards/plan-fields/plan-dir-markers/doc-links/traces 全 0；规则 29 逐条列出、30 n/a。
- 处置：工具/测试批 → 快车道（含 `camel-remote.ps1`，合并树上跑一次不带计划的最小运行再推）。

## 2026-12-30T03:59+08:00 关卡 C-1216-1171（3e7a572763）：删 -AsMerge 开关/选读法/merge-selection.mjs 与自测；-Changed/-Plan/-Entry 照常，--as-merge 按名拒（runner exit 2）；自测全绿、合并树最小运行 exit 0；快车道落 3e7a572763。

## 2026-12-30T04:04+08:00 1171 落 3e7a572763（快车道）；fsh-dev（D-1230-27）落 16daa4b565；卡关
- **1171**（merge-seat-2，快车道，`--no-build --atomic --push`）：落 **`3e7a572763`**（base `83b140845a`；推中尖移到 `16daa4b565`，`the tip moved … 12 new commit(s) touch no build input`；merged 1：`lane/C-1216-1171-remove-as-merge` 17c3e2cbaccf；builds 0、0.0 s、total 514.4 s、pushed yes；`is-ancestor 5d94bcc44dc` rc=0；树净）。moved-entries 9058→9057：−`tools.selfchecks/selfchecks.as_merge_args`（随删的 as-merge-args 用例）；traces 0。自测全绿（camel-remote-args 86 s、run-tests-gate 77 s、camel-remote-install-and-crash 36 s、run-tests-diagnostic-file 80 s…）。**最小运行原文**：`merge-batch: host run on the merged tree: exit 0, the program ended with 0`、`RUN_EXIT=0`、`__CAMEL_REMOTE_EXIT__=0`。**卡 C-1216-1171 关**。注：头两趟没成（03:38 推前被拒→原子复位；03:49 `this tool is stale` 因 merge-batch 自身在 `5646cf3e245b` → detach 到钉的 `83b140845a` 才成）。
- **fsh-dev**（D-1230-27）：**`16daa4b565`**（`Merge the batch built at 2e8caa5f3891: fsh-dev`），含 `f60de03b4e`/`e27ce96821`（`-Changed` 名单按后端算），is-ancestor rc=0；由 fast-lane watcher 落。

## 2026-12-30T10:00+08:00 1174 交回（974ce38eb0）；排批 47 打头
- 枝 `lane/C-1216-1174-build-check` @ `974ce38eb0`（合并 `8b911acc15` 进枝；13 文件；merge-tree vs 8b911 rc0）。`-CompileCheck` 走 `-O0 -DNDEBUG`、工具去 `-O3 -g3`：冷编 59736 exit 0（2118 s，hits 0/misses 990，装 1.2G，990 条 RelWithDebInfo 全 -O0）；402 同层 debug-info 编译 29504 为 1558 s（hits 660/misses 74，装 3.6G）；**热缓存 55448：BUILD_SECONDS=153.5、hits 990/misses 0、装 1.2G**；编译错 26712 exit 1（1055.8 s）；链错 71588 exit 1（1870.6 s）。自测（合并树）：promote 46/0、217/0；args 170/0（25/24 失配原为旧枝缺 `040def3bf9` 的 4 个工具测试文件）。规则 29/30 齐。**批 47 起批前已复跑两份自测在合并树上：promote 46/0、217/0；args 170/0**；并跑 no-plan 最小运行核 `CAMEL_COMPILE_CHECK_ONLY`/stamp/profile。403 将用它并报 `[compile]` 秒数与命中数（DM D-1230-46）。

## 2026-12-30T10:30+08:00 关卡 C-1216-1174（4c0b0e7399）：批 47 落 4c0b0e739915（含 1174 合并 5af9e305c748）；is-ancestor 974ce38eb0 rc=0；-CompileCheck 入 promote，热缓存 153.5 s/1.2G；自测与起批前置全绿。

## 2026-12-30T13:20+08:00 D-1230-67（tools）：开 1215 编译检查改 Release 参数；tools 席位恢复（747 已关，pause 清空）
- 决策者稿：发布测试里的编译检查（-CompileCheck）用 -O0，与别的构建对不上缓存；RelWithDebInfo 改用与 Release 完全相同的编译参数（-O3 -DNDEBUG、无调试信息、模块与工具目标同），只差 CAMEL_PROFILE_BUILD；CMakeLists.txt 75–79/351、libcamel_tool.cmake、camel_module.cmake 与配置名目录/依赖头路径一并量；检查排主体构建之后；判据：同提交先 Release 再检查，报 BUILD_CCACHE hits/misses 与秒数（目标未命中 ~50、三分钟内）；自测钉参同改；测量用 profile 不改；走工具快车道赶 405。1215 开卡，交 lane-tools（工作树 rules-actions，枝 lane/C-1216-1215-compile-check-release-params）。

## 2026-12-30T13:57+08:00 报点（06:00 UTC）
- **1215**（编译检查参数 Release 化）仍未开工：团队 16 人满、常驻线优先（1217 排最前，1215 次之，均在 1206/1211 前）；计划 lane-loop-delivery 在 1199 交回后接（枝 `lane/C-1216-1215-compile-check-release-params`，树 `tidy-775`）。tools 线现 0/1 条车道（插件提醒）。
- **D-1230-69** 只读统计进行中：本机 `run-registry.jsonl` 只保留最近 300 条（今天 06:59 起，`KeepRuns=300`）；12-26..29 需从 `D:\Temp` 下各运行日志重建（合并位日志完整 01:53 起；车道日志散落）；host 负载用只读快照（13:47:37：load 1m 78.18，全体 12348 线程/63 R/1 D/2341% CPU；我方 zjwei 335 线程/22 R/643% CPU，其他用户 41 R/1698% CPU；不写账号名）。

## 2026-12-30T18:00+08:00 报点（10:00 UTC）
- **1215**（lane-loop-delivery）：run `42500` exit 0、BUILD_CCACHE **0 hits/991 misses**、BUILD_SECONDS 2262.3；**根因**：`-DCMAKE_INTDIR=\"Release\"`/`\"RelWithDebInfo\"` 触发 `-Winvalid-pp-token` 警告文本 + `-MT`/`-o` 配置目录都进 ccache key → **Release 与 RelWithDebInfo 永不共享条目**（405 的 384 hits 是 check-vs-check 旧条目）；**D-1230-109 认 B**：检查改 Release 配置 + `CAMEL_PROFILE_BUILD=1`，**前提**：检查用自己的构建目录（或跑完作废槽里 Release 对象）、自测钉「检查后接普通 Release，装的二进制无 profile 宏」、检查产物不安装不留存、测量 profile 不动；改 `scripts/profile.js`/`CMakeLists.txt`/`collect-out`/自测，同 `d938` 底 amend 重跑。

## 2026-12-30T19:08+08:00 关卡 C-1216-1215（69e4bef49a）：批 59 落点 69e4bef49a03（pin e82a05dcefd0）

## 2026-12-30T19:20+08:00 清理：已落/被替代的车道枝删除（批 57/58/59 落定后；删前核对已合入 origin/integration 或无树占用）
- 删：lane/C-1216-1155-clock-donor（23be5ac6d3，旧枝、被 resource-rules 替代；120 分钟提醒对象）、1155-resource-rules（de2a85c5ea）、1159-call-choice（3c1413cf5b）、1204-math-jvp-rules（cb6000c00d）、1210-loop-stream-count-leaks（e6de5f2378）、1215-compile-check-release-params（e82a05dcef）、1223-opt-switch（26d21b37ae）、1232-graph-names（e506f15e55）。
- 未动：1217-probe-*（待 1217 交回后清）、1227-benchmarks（未落）、1228、850、1219 等未合枝。


## 2026-12-30T19:55+08:00 补位（1236）
- **C-1216-1236（tools）预派**：lane-nvm-residual 交 1213 后接、或 lane-fact-layer 交 1217 第二段后接（谁先空谁接）；新枝 `lane/C-1216-1236-…` 从届时尖；卡面：四处测试自起 camel 缓存目录→源旁 `__cmc__`、默认指 `CAMEL_TEST_TMPDIR`、LSP 无缓存参数另查。
- 常驻线 tools 0/1 已空 1 小时 30 分；补位次序 1221（已派 kernel-tidy）→1236→1227→1220。

## 2026-12-30T20:08+08:00 1236 开工
- **1236（tools）交 lane-nvm-residual**（1213 交回后）：新枝 `lane/C-1216-1236-…` 从 `e7530d49a2`、自绑 C-1216-1236；分段打算：A 读四处与 `CAMEL_TEST_TMPDIR` 定义处（cppexec/run.py 六个启动、debugger/client.mjs 三个 start、lsp/client.mjs、transformer_training_step.py 空 cache_root；确认带显式缓存参数的不动、run-tests 如何注入默认 tmpdir）；B 改四处默认指到 `CAMEL_TEST_TMPDIR`（派生每用例独立子目录、不落源旁 `__cmc__`；`dap_cache_origins` 显式说明源旁缓存处；LSP 无缓存参数→查清另报、不顺手改语义）；C 验证：-Changed（四处涉及计划）后 `test/` 下 `__cmc__` 计数 0；树净/底/尖/merge-tree、规则 29/30。

## 2026-12-30T20:30+08:00 1236 与 1243
- **1236** 计划收下（lane-nvm-residual）：A cppexec/run.py 七处（`default_cache_args`，env 非空才加，插入 `[CAMEL]` 后；已有 `--cache-dir`/`--no-cache` 原样）；B debugger client 三处 `cacheArgs` + `dap_cache_origins` 显式 `cache:'source'`；C 只报不动（LSP 无开关→**C-1216-1243**）；D transformer_training_step.py 基上已合规（env 未设保持旧行为）。验证：`-Changed` 四处 7 计划 + `test/**/__cmc__` 计数口径。构建排 1230 step4 后。

## 2026-12-30T20:35+08:00 1236 整建（工具装被回收）
- **1236**（lane-nvm-residual）改完提交：`lane/C-1216-1236-test-cache-dirs` 新尖 `04298a6aaf4`（父 e7530d49a2，3 文件 +66/−15，树净）：A `cache_arguments` + cppexec 7 处 `[CAMEL]`；B `cacheArguments` + debugger client 三处 start（模式词后、`options.args` 前）、`dap_cache_origins` 显式 `cache:'source'`；D 不动；C 归 1243。`-NoBuild` 没跑成：`tools-buildcheck` 的 `out/latest/bin/camel` 被回收（`RUN_EXIT=2`，不算红）→ **准它整建**（409 已收场、1219 未到构建）；**② 的 slow 点名 `-Entry` 读已准**（规则 27 允许的点名口径）。

## 2026-12-30T21:10+08:00 1236 交回
- **1236 交回**（lane-nvm-residual；枝 `lane/C-1216-1236-test-cache-dirs` @ `04298a6aaf4`，底 `e7530d49a2`，3 文件 +66/−15，树净；merge-tree 对 `bf3571e0ef` `f76b871283f9…` rc=0）：`-Changed` fast 四后端 `18/18`、`[NEW] 0`；点名 slow 10 条 8 过 2 红（`every_fault_program_says_what_fvm_says` 旧慢红；`agree_with_fvm` 基上新慢红 → C-1216-1247）；③ `http_gateway` 1/1；`__cmc__` 0；C 归 1243；D 未动。**pin `04298a6aaf4`，merge-batch 判 no compile 则快车道，否则批 61**。

## 2026-12-30T20:58+08:00 关卡 C-1216-1236（6b68bcafbb）：测试工具缓存目录：run.py/client.mjs 三处 cache-dir 可配；-Changed 18/18、__cmc__ 0

## 2026-12-30T21:55+08:00 C-1216-1243 派 lane-moved-witness（camel-ls 缓存根/开关）
- 1243（`do`：camel-ls 分析用户源时把 `__cmc__/<stem>.cmc` 写源旁、无 `--cache-dir`/`--no-cache`；给最小开关）派给刚交回 1247 的空闲 lane-moved-witness：枝 `lane/C-1216-1243-lsp-cache-dir`；先只读方案（字段/开关名/默认值——默认不写源旁、既有 lsp 用例不改期望；调用点；用例与点名计划；camel-ls 自身读数），我过一眼再动。

## 2026-12-30T22:36+08:00 重启前交接快照（tools）
- **1243** `lane-moved-witness`：`lane/C-1216-1243-lsp-cache @ 5a87dccba0`（底 84e3；`cmake/components.json` lang-server uses += camel-cli，guard 0 findings，amend 后尖）；重编+`lsp.plan -Tier all`+点名 `compile.diag_options`/`lsp.code_and_related`+`-Changed`（会选 smoke/linear/para/modules）中；docs `docsgen/1243-lsp-cache @ fe4126cc73`（`docs/editor-support.{cn,en}.md`）已交，等落点合。
- **内存/重启空当**：DSH 堆 22.6/31.4 GB（72%）；410 判词已出（22:35 发布）、批 62 在编（22:31 起）——**批 62 落点后、批 63 起前为重启空当**。

## 2026-12-30T23:38+08:00 收工前记录（tools）
- **1243 交回并 pin 批 63**（lane-moved-witness；`lane/C-1216-1243-lsp-cache-dir @ ebdaa284fd`，底 `d42ea3eb5f`，8 文件 +231/−15）：`-Changed -ChangedBase d42ea3eb5f` 3667/2115/16/1536、NEW 0（16 红全 410 表内）、RUN_EXIT=1；点名 `compile.diag_options/lsp.code_and_related` 1/1 PASS、`__cmc__` 检查、tree clean；`--cache-dir` 默认开、`--no-cache` 优先、`--cache-root-only` 例外，server 子进程同开关；client.mjs 默认 cache-dir、cache.test 20 检查；docs `docsgen/1243-lsp-cache @ fe4126cc73` 已由我 `6fe9bdfb99` 并入 `a526bc7391`。merge-tree 对 a526 `7ec49b2fa1bc`。
- **D-159 归因**（merge-seat-1 只读，23:05–23:09）：槽位排队，不是 ssh/GPU/算量——车道测试槽只有 2（test-1/2），test-0 留给 `-Reserved`（merge/promotion/bisect）；22:36–23:05 被 daily-all 慢层整树（30 min）与 1249 `--Changed`（29 min）占满；其余 run 编完在 `queue-test-lane` 等（0% CPU）；23:04 排 9 张→23:07 4→23:08 3；宿主 32 核 load 19.8–47.2；我们只有 3 个 camel ~100%（tree 慢层 --jobs 16 均 4.75 核，`gc_pacing.churn_prl` 522.84 s）。**D-1230-160：车道槽 2→4 + 1 保留**（DM 走快车道改 `camel-remote`/`host-slots`；fsh-dev 枝 `1dfc7c1f8c`：`last_slot_of()` test→4、其它→3，`held()` 用 `seq 0 $(last_slot_of k)`）。
- **收工 CI**：`gh workflow run ci.yml --ref develop` on develop@`84e3abcefc` → **run 52782055380**（23:35+08；https://github.com/OpenCML/Camel/actions/runs/52782055380）；merge-seat-2 只读盯到出数，结论与红名报我、红逐条进红表或开卡。
- **fsh-dev 快车道红（D-1230-162/163）**：候选 `camel-sha-3ca195453fad`（fsh-dev@e35e22ca2e 合到 a526bc7391）的 checks 里 `host-slots` 自测 20 项 1 红 `FAIL the waiting line names the run, its plan and its age`（`check=host-slots-tail exit=1 lines=21`；其余 19 ok；check-doc-links 绿；run `20261230_232132_31784_y6f8`，宿主日志 `~/camel-work/.remote-runs/20261230-232148-1551104.out`）；DM 定：自测本身等 2 秒太短，已改读到为止（≤30 秒、读不到打实际说的话）并推 fsh-dev 新尖，快车道自愈；再红贴 "the writer said" 行。

## 2026-12-30T23:51+08:00 关卡 C-1216-1243（ebdaa284fd）：落批 63（T=67fc5a6af9，枝尖 ebdaa284fd）：LSP --cache-dir 默认开（--cache-root-only 例外）、server 子进程同开关、cache.test 20 检查；-Changed 3667/2115/16/1536 NEW 0（16 红全 410 表内）；规则 29 无改、30 一处。

## 2026-12-31T00:03+08:00 重启前交接快照（tools；批 63 已落）
- **当前**：批 63 T=`67fc5a6af9`（1243 落、卡已关）；文档批 `7aa359a68b`（关 1243/1253/1128/1177/1239）；**tools 线现 0 张卡、无绑定车道**（1243 的 lane-moved-witness 已改绑 architecture 1257）。批 64 **按住等负责人重启 DSH，00:40 未重启照常起**（D-1230-167）；各车道长跑命令在宿主，重启后 `-Attach` 接回、不重跑；DSH 堆 26.1/31.4 GB（83%，23:58），负责人找空当重启。
- **daily-all（归决策者修）**：410 后 22:36 自动起，slow-1 整树 slow 层 58 红 → `scripts/daily-all.mjs` L326-333 要求 exit 0 而抛错、写表/建 record 前 exit 2，记录没落；**保留 run `20261230_223609_30912_6e17` 的 summary.json 与红表别清**，决策者修好后直接拿它补今天的记录、不重跑（D-1230-167）；原件 `D:\Temp\merge-seat-2\forensic-report-1230.md`。
- **host-slots（D-166 取证，merge-seat-2）**：`writer-e.err` 非空 124 B `(holder not named)`；日志无 "the writer said" 是 `st_check` 吞了整条检查输出（L787-796）；根因=旧 `install_reader_owners` 根为外层 run 壳，`6b56669fb3` 修；修正版自测 20/20 绿（17.9 s）、候选 `88e17305bc` 1 红；23:42:50 run（尖 aee13a9a07）已绿。**宿主已按 `7aa359a68b` install：host-slots `7115210eb209`、camel-run `d404b9f5c9eb`（未变）**；`host-slots status` 新布局 test-0 保留 + test-1..4 四槽。
- **CI run 52782055380**（develop@84e3，23:35 起）：merge-seat-2 只读盯；23:57 时 3 leg Build and test 运行中，ASan/UBSan、linux-x64-nojit queued；出数进报告/卡。


## 2026-12-31T00:15+08:00 关卡 C-1216-1258（6c83187402）：记录落 integration 6c831874021d（2026-12-30-daily-all-84e3abcefc.record.json + -reds.tsv 58 行 = reds.txt 58/58；较 12-29 新增 8、转绿 10）；先 --no-land 核表再正式落；原件未动；树净。

## 2026-12-31 00:32 协调者（重启交接更新；接 00:04 快照，若重启照此续）
- **411 已发布**：develop=`7aa359a68b`、tag `promotion/411`、record 枝 `record/promotion-411-7aa359a68bc6`（record `d2a2fca168c4` + durations `38cad6f4c9c6`）、records 落 integration `b4cf26cafeb5`；3 条 new red 由 12-30 卡表认领（`autodiff.int_array_state_last.{nvm,fvm}`→C-1216-1260、`registry.no_env_switches`→C-1216-1259）；发布后 daily-all 记 `not due`（记录 1.2 h < 20 h，没白跑）。
- **12-30 daily-all 记录**：`2026-12-30-daily-all-84e3abcefc`（reds 58 行 = reds.txt 58/58；较 12-29 的 60 行新增 8、转绿 10；落 `6c831874021d`）；C-1216-1258 已关；8 条新慢红复核卡 C-1216-1264（tools，lane-rule-engine-b：安静宿主点名复跑，分 load 噪声/真红、核已有卡）。
- **现尖（docs 批后）**：`cd62cd5d47` = `b4cf26cafe` + 1262/1263/1265/1266 四卡（**没有 12-31 promotion-reds-cards.tsv**；411 起算用 `promotion/411` 与 12-30 卡表）。
- **新卡与派工**：C-1216-1261→lane-loop-delivery（T 上 4 页文档片段编译 Invariant Violation；**根因=1248-P1 `0221fcacd8`**，`builder_support.h(236) linkNodes`；等 kernel-tidy 核 P2a 是否已修，不混 1260）；C-1216-1260→lane-moved-witness（1177 `4a57b807ae`/`b49e86a7ac` 后 autodiff 两条 new red；先判期望更新/回归）；C-1216-1259→lane-exec-unify（去 `test/passes/test/plan_refs.cpp` 的 `CAMEL_PLAN_ROWS` env 读，不动 LEDGER）；**C-1216-1262 / C-1216-1263→lane-p6-audit**（D-1231-2：先一类一笔 1262，再四 1263，排 C-1216-1218 前；先收尾 1233 交回；只动 `slot_rows.cpp`/`slot_check.cpp`，fuse 写后端不重文件）；C-1216-1265（module-cache）/C-1216-1266（defects）排队等空位；C-1216-1264→lane-rule-engine-b。
- **批 64 待起**（等重启或 00:40）：pin = C-1216-1257 `351970ad53`（lane/C-1216-1257-stdlib-example）、C-1216-1252 `f775dd6835`（lane/C-1216-1252-subscript-element-type）、C-1216-1241 `07ad971f3a`（lane/C-1216-1241-opt-reds）、C-1216-1248-P2a `9149a3bd7a`（lane/C-1216-1248-compile-path-p2a）、C-1216-1214 `bed5985d88`（lane/C-1216-1214-with-args-enter）、C-1216-1249 `772aa04d30`（lane/C-1216-1249-header-stage3，已换底到 `6c83`，待交回确认）、C-1216-1220 `e902bc4612`（lane/C-1216-1220-cache-loaders，待交回）。P3 `c7e7a3d99d` 等 P2a 落点再换底；1154 仍 WIP1 `0f748e1288`（已催继续 iii）。
- 进行中：1233（p6）、850-② step2（graph-fuse，已催继续、边做边提交）、1250（prl-each）、1251（call-record）、1255（fmt）、1225（stream-s3-fuse）、1249/1220 交回在途。
- 本地已合 develop 的枝清掉 30 条（merged 9 ≤ 20）；CI run 52782055380 linux-x64、win-x64 两腿红，红名归属待 merge-seat-2 抓。

## 2026-12-31T02:00+08:00 1271 裁 B（不等 1262）；卡面 done 改
- 1262 未进批 65（1233 交互待修 + 重读）→ 1271 不等它：落点 `429e51cddd` 后换底，取 `-Changed` 对 412 表、plan_refs 4/4 + TREE clean、**`-Check plan-slots` 真读数**（修后 regex 真覆盖 spread 列；旧表债 12 条应现形，不是 1271 缺陷；silent 0；1262 落点后同检查 +62→1263）；交回 pin 批 66。卡面 done 由「0 failed/silent」改为「有真检查、failed 逐类列出、silent 0；既有 12 条→1263 表债」。
## 2026-12-31T03:34+08:00 关卡 C-1216-1271（5cb76974b5）：批 66 落（merge 5cb76974b5）：checker-cache-dir；0 new 对 412；check-plan-slots 适配 plan_refs spread 列。

## 2026-12-31T03:36+08:00 关卡 C-1216-1270（8a3a3ac39b）：单条小车落（merge 8a3a3ac39b，基 c30d5bf817）：slow/milestone 期望与 runner pin、verifyOps 计数、规则 29 单列；-Changed 对 412 表 0 new；merge-tree 无冲突；builds 0（只改 test，5 文件 +40/−31）。

## 2026-12-31T04:02+08:00 不做 C-1216-1264：复核已于 01:00 交回：12-30 daily-all 8 条新慢红逐条点名复跑并分清，开 1270、1272 两卡且均已合入；卡未删，现关卡（不需要代码落点）。

## 2026-12-31T04:35+08:00 DSH 堆观测（C-1216-1290）：停步/结束会话后回落；04:12–04:35 一轮与 02:12 对照
- **04:12–04:35 一轮**：DSH JS 堆 28.0/31.4 GB（04:22，89%）→ 26.0（04:27，83%）→ **25.5（04:32，81%）**；node ws 26.51 → 25.44 → 25.5 GB；期间车道停手/Idle、宿主 0 unfinished / panel 0 running、load 21 → 11。
- **02:12–02:13 对照**（卡面所记）：WIP 提交并停步的会话结束后 JS 堆 94%（29.5/31.4）→ 73%（23.0/31.4 GB）、node ws 29.5 → 23.9 GB。
- **判据**：结束/停步会话后 heap 回落 → 说明结束闲置会话能放内存，供是否定期结束闲置会话参考。
- 只记观测；不改 DSH/工具；无代码。卡未删（仍开）。

## 2026-12-31T04:50+08:00 关卡 C-1216-1290（f2768e0446）：落快车道（合并 f2768e0446be，integration cbe189d7276b）；tools/history.md 记 04:12–04:35 DSH 堆 28.0→26.0→25.5 观测

## 2026-12-31T05:34+08:00 C-1216-1302 会话结束与 DSH 堆观察（D-1231-43/44/45/46）
- 交回/停步车道结束旧会话、解绑（实际有行 3 条：exec-unify 1298 / stream-s3-fuse 1273 / fact-layer 1300）；WIP 留本地 lane 枝（曾按 D-1231-43 推 7 条 `wip/C-1216-*`，收到 D-1231-44 更正后删，D-1231-46 核过接受；本地 7 条提交在）。
- 堆：插件 05:12 27.8 → 05:17 26.3 → 05:22 **26.4/31.4（84%）**；node 工作集 05:22:57 26.29 → 05:23:14 26.38 GB。**结束会话能放内存**（1288 会话结束 27.8→26.3）；**解绑只改记账不放内存**（3 条解绑前后 ws 只噪声）。
- **Team 名册上限 16 已满**：`dsh-experimental-agent-team` DEFAULT_MAX_MEMBERS=16、member 账不可移除、无移除工具 → `spawn_teammate` 拒 `Team member limit 16 reached`；不改 maxMembers、不催重启，下一张卡用旧会话、优先历史最短（压缩分量：merge-seat-1 37→merge-seat-2 43；车道 1286 107、1154 115、1269 115、1303/tools 117、1288 125、1276/1300 126、1298 127、1275 129、850 131、1295 132、1263 136、1273 140；最长的 1273/1263/1295/850/1275/1298 不再给新卡）。
- 远端 `wip/release-0-3-0-*` 两条是负责人自己的（Zhenjie Wei，提交 12-06 / 12-20），不是今晚车道推的，不动。

## 2026-12-31T05:52+08:00 关卡 C-1216-1302（ca0ff209db）：结束交回且不复用的会话能放内存（27.8→26.3）；解绑只改记账不放内存；读数与判据进 tools/history

## 2026-12-31T05:52+08:00 关卡 C-1216-1303（ca0ff209db）：只读清单交回：33 树/29 lane 枝/15 wip 枝/408 标签/1 孤儿已退；可回收清单与风险进 tools/history

## 2026-12-31T05:52+08:00 1303/1302 交回（只读清单与堆观察）
- 清单 `D:\Temp\lane-tools-clean\inventory.md`（216 行）+ `heap-observation.md`（23 行）+ raw/脚本；33 树全净 62.7 GB（主检出 22.6；lane 12 树 29.9；detached 14 树 7.9 其中 tidy-775 1.3G、debug-assertions 2.6G、fn-values 0.9G；gate 3 树 2.0；G: 2 树 0.2）；lane/* 29 条：已合 4、空枝 1（1289 账实不一致）、本卡 1、在跑 2（1263/850）、交回待批 4（1154/1275/1286/1288）、停步 WIP 5（1269/1273/1295/1298/1300）、无树卡开 4（1193 最老 6h+/1225/1265/1279）、旧尝试 2、卡关 6；wip/* 15 全未合无树（最老 12-20、最新 wip/850-B）；标签 408（promotion 281、v* 98、archive 18、parked 6、wip 3、其他 2）。
- 进程（05:34 快照）：cmdline 含 Camel-wt 13（node 7+pwsh 6）；孤儿仅 PID 41128（tangent-tuple 活 run，06:05 已自退，未杀）；fast-lane watcher PID 40320（15.4h 活守卫，不杀）；无要杀遗留。
- 占用：构建机 / 95%（余 97G）：retained 23G/29 项、camel-work 114G（readings 34–35G/2907 项、29 检出 ~25G、Camel.git 833M）、.cache 25G（ccache 7.6G）；D:\Temp 34529 项（camel-* 2700、TCD 391、camel-gate-state 3.3G）；本机 D 余 50G、C 余 151G、G 余 514G；`D:\Temp\c1250` 80M（本车道 1250 旧探针，可清）。
- 可回收时序：A 构建机（陈旧 readings→retained→ccache）→ B 本机 detached 空闲池树（先池工具释放，别 rm）→ C 占树停者（属各 lane，未动）→ D 枝（已合 4 可删；wip/旧尝试/卡关先 archive-tag 再删；交回/停步不动）→ E 标签 → F `D:\Temp\c1250`、camel-tools → G 主检出 ff；风险：先清树再删枝、未合枝会丢提交、树可能被借、孤儿≠可杀。
- 1302：结束已交回且不复用会话放内存（1288 后 27.8→26.3，05:12→05:17；05:22 26.4）；解绑只改记账不放内存（26.29→26.38）；判据进 heap-observation.md。

## 2026-12-31T06:25+08:00 关卡 C-1216-1308（66a90b5029）：只读：上限 20 GiB 在 camel-remote.ps1::readings_cap L6027（每 run 跑），压不回因受保护内容自身 >20 GiB：被 tracked 引用的失败读数 448 个/23.4 GB 整目录保留（主因），6h 内年轻 546 个/10.5 GB；清单见 D:\Temp\lane-tools-clean\readings-cap.md；未删

## 2026-12-31T06:26+08:00 C-1216-1308 交回（只读报告 `D:\Temp\lane-tools-clean\readings-cap.md`；未删；关卡）
- 上限在 `internal/tools/camel-remote.ps1::readings_cap()` L6027，默认 20480 MB（`CAMEL_READINGS_CAP_MB`），**每次 run 结尾都跑**（L8501），不是没跑；`-CleanupOnly` 与半日自动清理不调它（只有 2 天规则的 `reclaim_readings`）。
- 压不回 20 GiB 的原因：**受保护内容本身 >20 GiB**（06:02–06:09：.readings 34.3–35.1 GB）：
  - **被 tracked 文件引用的失败读数 448 个 / 23.4 GB，整目录保留**（地图 1,478 名，比 12-29 的 ~719 翻倍；445 个 >6h = 22.76 GB）——主因，单这一项 >20 GiB；
  - 6h 内年轻未引用 546 个 / 10.5 GB（到龄后每次 cap 会收；夜跑高峰必然超限）；
  - 被引用成功 206 个 / 0.38 GB（已 trim）；`.keep` 86 个 / 0.35 GB（`.size` newest=2100 年→永不“到龄”；785 遗留）；`.tar.gz` 86 个 / 0.09 GB（不计数）；未引用已到龄 8 个 / 0.59 GB（下次 cap 收）；检出 `test/results/log` ~0.84 GB。
- 半日自动清理 policy `apply:false`（report-only，host sweep 记 `skipped: report-only`）；state 12-30 23:32 一跑，host 101 GB / local 51.7 GB 都没到 40 GB 告警线。
- 其他：host `/` 95% 满余 94–95 GB；`~/camel-work` 118.1 GB（`.slots` 49.0、`.readings` 34.3、`.tmp` 17.1、31 检出 ~16.5、Camel.git 0.55、tree 0.60）；`~/retained` 23.9 GB/32；`~/.cache` 25.4 GB（ccache-camel 8.0 GB）；`/tmp` 33.3 GB。
- 地板：只靠现有规则 ≈24.5 GB，**到不了 20 GiB**；要到只能改规则/人工点名（调小 `CAMEL_READINGS_YOUNG_MIN`、把引用失败读数点名移出/归档 ~5 GB、或改「失败整目录保留」）。**不删，转决策者。**
- 另记异常（未动）：86 个 `.keep`+86 个 `.tar.gz` 为 785 旧趟遗留；cleanup.log 06:02:00/06:02:07 同目录各删一次（两个 run 并发跑 cap，rm 幂等）。
- **C-1216-1307（接着做）**：安全档清理清单 `D:\Temp\lane-tools-clean\cleanup-plan.md`：四条条件=dead-and-live-trees 判据①–④（①闲置>6h ②不在 panel.running ③host /proc cwd 与本地 cmdline 无进程 ④不在不动名单）；点名清单脚本 `scripts/host-cleanup-list.sh` 只管 /tmp 与 tmp（本卡四项不在其根下）；动作：`D:\Temp\c1250` 80.1 MB 精确删；ccache `-c`（8.46→≤5.00 GB，不清空）；池树 8 棵**只还位不删**（compile-path-s4、dailyall-1230、debug-assertions、fold-split、fsh-dailyall、lang-cache-dir、base-54b0835336、fn-values）；本地枝 6 条（1250/1275/1290/1294/1296/1303）已合+树空+卡关；1289 不删；不动 tags/readings/retained 等。执行中。

## 2026-12-31T06:32+08:00 关卡 C-1216-1307（3551db8dcd）：照四条条件与点名清单：c1250 80.12 MB 删；构建机 ccache -c 8.46→5.00 GB（不清空）；池树还位 8 棵（free 8→10，未删）；本地枝删 6 条（1250/1275/1290/1294/1296/1303；837→831）；1289 不删；tags/readings/retained 未动

## 2026-12-31T06:40+08:00 C-1216-1307 交回（安全档清理；报告 `D:\Temp\lane-tools-clean\cleanup-report.md`，清单/四条条件 `cleanup-plan.md`；关卡）
- 四条条件=dead-and-live-trees 判据①–④（①闲置>6h ②不在 panel.running ③host /proc cwd 与本地 cmdline 无进程 ④不在不动名单）。
- 动作与前后：本机 D: 余 49.72→49.77 GB；**`D:\Temp\c1250` 80.12 MB 已删**（4,419 文件/526 目录；删前清单 `raw/c1250-manifest.tsv`）。构建机 `/` 余 94→96 GB（06:22→06:30）；**ccache `-c`：8,089→4,787 MB（−3,302 MB）**，统计 8.46→5.00 GB/5.00 GB（99.95%），cleanups 825→841；未 `-C`、未 `-M`。**池：还位 8 棵、一棵未删**（free 8 of 25→10 of 25；池树 4,534.4→4,540.2 MB，+5.8 MB 是 tracked 更新；build/ 保留）：compile-path-s4(73e555ba8e)、dailyall-1230(6c83187402)、debug-assertions(8d35c9fa16)、fold-split(d0cecfcc81)、fsh-dailyall(9992b2ae49)、lang-cache-dir(ebdaa284fd)、base-54b0835336、fn-values（租约过期清了）；现 HEAD 均 `1ccdb18e40`，原 HEAD 已记，`-Reuse -Detach` 可回。**枝：删 6 条**（`camel-remote-cleanup.ps1` 先 plan 再 `-Apply`）：1250@71cb2ae79d、1275@fbce734d13、1290@f400ee7383、1294@74a76878db、1296@a2d95d7189、1303@4c422172a5；本地枝 837→831、staging refs 2,571→2,571；逐条 `show-ref` 确认已无。
- 未动：tags（409，零 tag 命令）、readings（1,266 目录/35.2 GB、`.keep` 86、`.tar.gz` 86 不变）、retained（23,896 MB/32）、`.slots`/`.tmp`/`/tmp`、主检出、G:。
- 未删清单：1289（已合树空但卡开）；1263/1288/1306/1308（有 worktree）；develop/docs-local/docsmerge/seat/merge-2/wip 15 条/其余未合旧枝；header-stage3（4.1h<6h）、tidy-775（1.9h）；merge-seat-1/2、fast-lane/publish；14 棵 busy/leased。tmp-1300-before/after 06:08→06:29 被别人收走（非本卡）。
- 点名脚本 `scripts/host-cleanup-list.sh` 未调用（四项都不在 /tmp、camel-work/tmp 根下）；异常记着未动：`.keep`/`.tar.gz` 785 遗留（349+91 MB）、06:02 并发 cap 重复 rm 账。
- 剩项：1289 卡关后可删；header-stage3 约 08:07、tidy-775 约 10:19 到龄可还位；还位 8 棵≈6 GB 仍在盘上（真删要 free>16 或你/负责人点头）；ccache 更多用 `-C`/`-M`；readings 回不到 20 GiB（地板≈24.5 GB）。**接着做 1318（readings 压缩试压/实现）**。

## 2026-12-31T07:11+08:00 C-1216-1318 第 2 步交回（枝 `lane/C-1216-1318-readings-compress` @ `e6d36ecda8`，底 `11eec5cd2d`；1 笔 6 文件 +649/−44，树净；**等决策者看 diff 后合**）
- 改：`camel-remote.ps1`（cap 打包/侧车/reclaim/usage/读包）、`camel-remote-fetch.ps1`（同名 run 拒绝、读包、清理）、`host-slots.sh`（usage 计包）、`clean-readings.mjs` 未改（注明）；自检三份 `camel-remote-cleanup.test.ps1`（181 checks 0 failed，原 143）、`-fetch`（81 PASS，原 66）、`clean-readings`（43 PASS，原 34）、`host-slots.sh` self-test 21/0（原 20）。
- 规则：先原清理仍超限才打包；只打「被引用+非成功+最后写入>1天」整目录；按 `.size` 大→小、一个一打到 ≤cap 停；`tar -czf <root>/<run>.tar.gz -C <root> <run>`；校验条目/文件数/字节和/链接对 `tar -tzf(v)` 不等/失败 ⇒ 删包、原件不删、打印一行；同名包已存在不动；包写 `<run>.tar.gz.size`=`<du -k>\\t<原目录 newest>`（cap/usage 按侧车计，旧包首次量一次并写侧车）；移除清单先写再 rm；日志 kind=readings-cap-pack；汇总加 `packed N`。
- 读处：`-FetchFile` 先 `<run>/{plan,late,root}` 再 `<run>.tar.gz`（解到 `<workroot>/.tmp/camel-reading-fetch/<run>/`，调用方 scp 后清）；红字先目录、无则只解 `<run>/plan` 到临时选红字再清；`host-slots.sh usage` 加扫顶层 `*.tar.gz`；`reclaim_readings` 只删「未引用+过 2 天」的包、被引用包永不删、`*.keep` 显式跳过；trim 只对目录。
- 同名 run 再出现：**拒绝保存 + exit 2**（不覆盖）；`-Clean` 先扫包、checkout 有同名目录报 `refusing to save the checkout as well` exit 2；普通 run 查 `READINGS/<run>.tar.gz` 再目录（含 post-stage）命中 exit 2、不 mkdir。
- 旧 86 包/`.keep`：旧包同形可直接读、首次量一次计 cap/usage；cap 不再打包/不删包；reclaim 下 65 被引用保留、21 已过 2 天未引用可删；`.keep` 原样（按原 `.size` 计）；旧目录读法不变。
- 交回材料：`D:\Temp\lane-tools-clean\packing-report.md` + 逐文件 diff（`packing-diff-*.diff`）；探针临时目录 `/home/zjwei/camel-work/.tmp/C-1216-1318/`（5 文件 26 MB）卡关时删。
- **合并要求（提醒合并位）**：① `camel-remote.ps1` 有改 → 并入前经 `camel-remote` 在宿主跑一次 `-NoBuild` 最小无 plan run；② `host-slots.sh` 需 `camel-run.sh install` 部署（装上前宿主 usage 不计包、oversight 哈希可能报不一致，预期）。

## 2026-12-31T07:31+08:00 1318 第 2 步：决策者口径（D-1231-58）与要改两处
- 同意：同名 run 再出现拒绝保存 exit 2；`.keep` 不动。
- 要改：① 打包后**读回整个包**（解出到临时目录与原目录比条目/文件数/字节和/链接，全等才删原目录；现版仅 `tar -tzf(v)` 列清单不合格）；② **旧包默认不动**：新包带标记（侧车第三列 `packed=1`），reclaim 只删「带标记+未引用+>2 天」；旧 86 包不写侧车不删、cap/usage 现量；列出未被引用的 21 个旧包（run 名、大小、最后写入时间）给决策者看；「旧包首次量一次并写侧车」撤掉。
- 决策者看不到 D 盘：交回需把 updated diff 的打包段/reclaim 段原文 + 21 名单文本贴进回信；看过 diff 放行后发合并位（合前宿主 `-NoBuild` 最小无 plan run；装后 `camel-run.sh install`）。

## 2026-12-31T08:16+08:00 1318 第三笔交回（D-1231-60 三处）与 D-1231-62 两处
- `288a38aebd`（第 3 笔，2 文件 +226/−106；底 `11eec5cd2d`；树净；对 `c8aa46f20d5d` merge-tree `8289301607` rc=0）：删目录后包永不删；.partial 先写再 mv、flock 判活写者；	ar --compare 逐字节 + 条目数闸；旧清单三项/解包/四项全删；构建槽仍在本 run 时不打包；自检 cleanup 213/0、fetch 81、clean-readings 43、host-slots 21/0、host-slots.test 6/0。答复「何时跑、占不占名额」：run 收尾/低盘守卫/半日清理三处，均不占构建/测试槽（残留槽情形已闸），只占本车道 checkout 锁；首次 20–25 min；策略 apply:false 未动。
- D-1231-62 再改两处（改完只贴收尾段与删目录几行，当轮批）：①先写带 packed=1 的 .size 再 .partial→最终名；删目录先整改名同级 .removing-<run> 再 rm；收尾只做「清 .removing-*（有标记包）」+「有标记包旁完整目录改名再删」；无标记包旁有目录两样不动只报名字；计量/存档判断/读取不认 .removing-*。②每次调用 2 分钟额度，过了不再开始压下一个、报还剩几个；策略 apply 不改、不挪每日清理。自检改/补三例。

## 2026-12-31T08:00+08:00 1318 第 5 笔（纯整理）与快车道起批
- 第 5 笔 `042b6339e52a`（父 `5c57693684`；底 `11eec5cd2d`；树净；对 `6917e291db` merge-tree `5ffbca991e` rc=0）：把收尾 A/B 与打包后「取锁/改名/删/写两处日志」收成一个函数三处调用，行为不变；自检 cleanup 230/0、fetch 82/0、clean-readings 43/0、host-slots 21/0、host-slots.test 6/0。D-1231-64 批合（C 留）；已向 merge-seat-2 起「1318 快车道」（合前宿主 `-NoBuild` 最小无 plan run → 快车道推 → 推后 `camel-run.sh install`）。合后第一次真压（输出行：压了几个/前后/还剩几个）与已压读数取回核对等堆回落后由 lane-prl-each 做；卡关删宿主 `/home/zjwei/camel-work/.tmp/C-1216-1318/`。
- 同时：1246 第一笔（`ed6727b94a`，去 Context 槽改显式传参、29 处调用点、21 文件 +566/−404）12 计划+4 检查读数出（252/216/3/33；3 红全是既有 `runtime.block_body` 行；checks 4/0；只差 `-Changed`）；1301 到 `28df654561`（trans/cpp 67/0/3、linear/loops 71/0、`loops.grad_struct_array_name_types` PASS）；1254 修法在树待验证；1320 第一笔 `0133f90248` + 基线 896 TU；1316 设计/探针落 notes。

## 2026-12-31T08:18+08:00 关卡 C-1216-1318（5338573cf0）：打包在配置上限以上时按 2 分钟额度封包：先标 packed=1 再改名、目录原子改名后删、下次 cap 清 .removing-* 与孤儿记录、失败留包；合前宿主 -NoBuild 无 plan run 过，合后 install host-slots，自检 230/82/43/21/6 过

## 2026-12-31T08:18+08:00 1318 落 integration 并关；host-slots 已 install
- 落点 **`5338573cf0`**（快车道：`no compile`；`merged 1`；`moved-entries 9221`；parents `d3d6e3b8ff` + `49a4772e7f`〔1318 第六笔〕，树 `cdbbab337543`）；`is-ancestor` pin 与起批尖均 rc=0。
- 两次痕迹检查被拒：第一次两笔提交消息（`D-1231-58/60 on C-1216-1318…`）→ 改写消息（新 pin `c93194a306`，树逐字节同 `042b6339a`）；第二次 5 行注释含 `C-1216-785`（`camel-remote.ps1` 6020/6160/6182/6594/6595）→ 改注释（新 pin `49a4772e7f`，第六笔，检查器 rc=0、自检 230/82/43/21/6 全过）。**教训**：痕迹检查也扫注释里的旧卡号。
- 合前（新合并树 `cdbbab337543`）宿主 `-NoBuild` 无 plan run：`RUN_EXIT=0`、`TREE_STATE=clean`（host run `20261231_081246_32412_idyj`，总 172 s）。推后 `camel-run.sh install`：`installed 5338573cf`（host-slots `272b6f60`，旧 `8cea3400`），self-test 5/0。
- 卡 **C-1216-1318 关**（result：封包规则 + 自检）。合后第一次真压（输出行：压了几个/前后/还剩几个）与已压读数取回核对由 lane-prl-each 做；宿主 `.tmp/C-1216-1318/` 交回后删。
- 同轮：**421 已发布**（job `20261230-234504-6917e291`，verdict `no new red`，层=仅 fvm〔规矩，不另起全读〕，develop `6917e291dbde`、tag `promotion/421`、records 落 `5a12ad405cf5`；details 在 release history）；**1246** 第一笔 `a7c3d65a92`（去空白与已量 `ed6727b94a` 同）+ 12 计划读数（252/216/3/33，3 红全既有 `runtime.block_body`；checks 4/0），待重跑与 `-Changed`；**1301** `28df654561`；**1320** 两笔 `0133f90248`+`eb18bfb5d4`（基线 896 TU），待换底；**1321** 扩围（D-1231-65）开工；**850** 交接 lane-reds-448（D-1231-66）；**1269** 两层 WIP `7aaf9990d3`。

## 2026-12-31T08:30+08:00 1318 合后真压与取回核对（正常）
- 触发均为 run 收尾自然 cap（未另起 run、未手删旧包）。**合后第一次真压** run `20261231_081246_32412_idyj`（预合试合树 `ecaabe4b6b`，readings guard 与落点 `5338573cf0` 逐字同）：`packing stopped after 30 pack(s) in 121 s (the time budget is 120 s per cap); 384 referenced failure run(s) still to pack`；`readings cap 20480 MB (was 31406 MB): released 3 whole director(ies) (3 MB) … packed 30 referenced failure run(s) into .tar.gz (151 MB)`；`readings cap: 26608 MB remains over 20480 MB` → **30 个 / 31406→26608 MB / 还剩 384**。首次 `20261231_075551_45764_sis3`（预合试合树 `4fd897d179`）：14 个 / 34722→31405 MB / 剩 414；`20261231_082151`（wait-fallback）：20 / 26172→23772 / 剩 343；`20261231_082305`（prl-584b）：21 / 26107→23571 / 剩 344（并发）。08:26:54：packs=171（旧未标记 86 + 新标记 85）、marks=85、total 20707 MB、keeps=86、removing=0、partials=0。
- 异常 0：`could not remove|could not be renamed|has no packed=1` 0；40 行 `not packing … already exists` 全是新标记包且同名目录已不在（并发 cap 竞态，`unmarked_among_not_packing=0`、`with_dir=0`）；pack 旁同名目录 0。
- 取回：包 `20261229_035827_67848_3jwk`（dir 不在、包 6,788,785 B、mark `packed=1`）经同一 `New-CamelReadingFileCommand` 取回 `plan/summary.json` 18,331,054 B、scp rc=0；临时目录已删。
- 旧 86/21 包不动：86 未标记合计 95,400,790 B 不变、old_modified_today=0、sidecar=0、旧包名在 `readings-cap-pack` 记录 0 次；21 未引用旧包 21/21 在、mtime 12-26 未变。宿主 `/home/zjwei/camel-work/.tmp/C-1216-1318/` 已删（`PROBE_DIR_DELETED`）。数据卷 `D:\Temp\lane-tools-clean\post-merge-real-cap-1318.md`。

## 2026-12-31T09:44+08:00 DSH 堆停手读数（27.5→25.7 GB）
- 09:37 读 27.5/31.4 GB（87%）：令 8 条开发车道把手上一步提交到本枝后停、seat-1 读完 422 publish 后停；09:42 读 **25.7/31.4 GB（82%）**（回收约 1.8 GB）：**结束已交回、不再复用的会话（850 会话、seat-1 会话等）能放内存**；仍 >80% 暂不放行，继续等到 <80% 再隔 2 分钟放一条。开 **C-1216-1325**（tools）把「≥85% 先停手+结束已停并交回的会话、隔 ~5 分钟复读、仍不降请负责人重启」写成可照做的做法。

## 2026-12-31T10:00+08:00 报点（02:00 UTC）
- **堆**：09:37 27.5/31.4（87%）→ 停手+结束已交回会话 → 25.7（82%，回收 1.8 GB）→ 放 7 条干活 5 分钟回 26.7（85%）：停手只买到一次回收；**C-1216-1325** 记「≥85% 先停+结束已交回会话、隔 ~5 分钟复读、仍不降请负责人重启（上限不调小）」；6 空槽不补（D-1231-69 ≥26 不加）。
- 主检出快进 develop `d0978ea746`；活跃会话绑定要用会话 id（用名字在「不在活」时只留旧行）。

## 2026-12-31T09:56+08:00 堆复读 25.7（82%）+ 补 1282/1218 两条
- 09:47 26.7（85%）→ **09:52 25.7/31.4（82%）**（8 条在跑时常在 25.7↔26.7 起伏；停手只买到一次性回收约 1.8 GB）。按 D-1231-82 在 **<26** 时补位：`lane-loop-delivery` → **C-1216-1282**（树 compile-path-s4，枝 `lane/C-1216-1282-loop-empty-last` @ `1a7b19f6c1`，底 `6917e291db`，换底 `ae04ab8efa`）；`lane-graph-fuse` → **C-1216-1218**（树 free-recorded，枝 `lane/C-1216-1218-construction-scratch` 无本卡提交，从 `ae04ab8efa` 新开）。现 10/14 在跑；1286 仍等负责人两文件答复不派；**10:00 报点时 8+2=10**。
- 09:52 读数：main 检出干净在 develop `d0978ea746`（behind 0）；build 队列 4 条在跑（1320 构建、1154 checks、1301 构建、1269 starting）；strays 0（绑定已对）。

## 2026-12-31T09:56+08:00 不做 C-1216-1325：决策者令撤卡：不占车道；堆停手做法记 release 线 history

## 2026-12-31T10:02+08:00 1325 撤卡（做法记 release 线）
- 决策者令：1325 不占车道、撤卡；「堆停手做法」记到 `release/history.md`（见 10:02 条），要改插件提醒文字由决策者改。

## 2026-12-31T09:58+08:00 D-1231-83 执行与提醒冲突
- 已令 1320/1154/1301/1282/1218 停（1301、1282 已回执；1320/1154/1218 收尾中），留 1326/1324/1269/850/1246。**插件 09:57 提醒「8/14 在跑、空槽 6 个、按线序派」与 D-1231-83「4 空位重启前不补」相反** → 按 D-1231-83 留空并报决策者。`origin/integration`=`5b0221f576`（1325 撤卡 + 堆做法进 release history + 10:00 报点）。

## 2026-12-31T10:05+08:00 插件 02:02 UTC 提醒（空槽 10、按线序派）与 D-1231-83 相反
- 提醒仍催派空槽（开发槽在跑 4/14）；**按 D-1231-83 第 1 条：4 空位重启前不补**，以停手线为准（决策者已明示「插件催补空位的提醒与 27 停手线相反，以停手线为准」）。

## 2026-12-31T10:07+08:00 1324 落点+423 起；堆 25.46（81%）
- `origin/integration`=`538e21dc31`（1324 编译批 1 条落）；`origin/develop`=`d0978ea746`；**423** `20261231-020556-538e21dc` 钉 `538e21dc31`、基准 422、层 all、known 预期 52；起于 D-1231-83 第 4 条（1324 合入+尖上有编译器改动）。
- 10:06 进程 WS 25.46/31.4（81%），4 车道+席位 1 在跑；空位仍留空。

## 2026-12-31T10:10+08:00 内树撞行帽（85001/85000）→ 按留存清 12-29 认领表
- pre-push 拒：`check-internal-lines: 85001 lines under internal/ OVER THE CAP 85000 by 1`（文件 298/300）；按 `internal/README.md`「留存」：认领卡表只留当日一份、往日份拷进 `Camel-Archive/internal/reports/` 再删。已拷 `2026-12-29-promotion-reds-cards.tsv`（134 行）进归档并删；该表 6 条独有认领（C-1216-1158 的 `opt.screens`/`modules.nn`/`modules.tensor.shape_inference`）不在 422 红表里、12-30 表未列，删之无损。12-30 表暂留（423 在读）。清后 ≈ 84867 行。

## 2026-12-31T10:14+08:00 堆 22.7（72%）；放 1218、p6 复核；850 阶段④ 中途
- 面板 10:12：堆 22.7/31.4（72%），停手+结束已交回会话回落 ~3 GB；4 车道+席位 1 在跑；`origin/integration`=`9a0ac7b364`。按 D-1231-86 放 1218（lane-graph-fuse，绑 dev），p6 复核以 buffer 位起（只读，不占 dev 位）；1282 等下一次心跳确认 <26 稳住再放。空位 4 个仍留空（D-1231-83）。
- 850 阶段④：修 `e17784af4f`（filter 漏条件 SIGSEGV）；新 SIGSEGV c1（counted k=2 delivering hasCond）归 850 修；d1/f1（k>1 plain delivering）归 850 阶段④、等 p6 P5/P8 结论；P1–P8 转 p6。

## 2026-12-31T10:17+08:00 D-1231-88 执行：放 1282；10:18/10:20/10:22 依次放 1320/1154/1301
- 绑 lane-loop-delivery→1282（compile-path-s4）；排三个检查（每次先读堆、<26 才放）；规则：最多 9 条开发车道、≥26 不加、≥27 减回 5、空位 4 个留 14:00。
- 1269 进度：split 侧通，transpose 侧连修 3 层（`tangentArgumentsOf` 用 `callValueSignatureOf`、`linearHalfTypeOf(...)->exitType()`、深层 staged 同错位）。423 measure 中；850 阶段④ 待 p6。

## 2026-12-31T10:20+08:00 423 发布 no new red；解绑 1324 会话；放 1320
- 423：`no new red`、对 420 表（层 all、422 只读 fvm）、tag `promotion/423`=`538e21dc31`、develop=`538e21dc31`、record 枝落 `48137c2859`（integration 尖）。10:17 面板堆 **24.5/31.4（78%）**。
- 解绑 `2f6bdfe2`（1324 车道，已合入 `538e21dc31`、卡已关；会话仍活，待决策者/负责人结束）；放 1320（lane-moved-witness→agree-red `42d080f078`），换底到 `48137c2859`、`-Changed` 对 423 表。10:20:40 检查点放 1154、10:22:40 放 1301（各先读堆）。

## 2026-12-31T10:23+08:00 D-1231-89 更正：堆降 3 GB 原因未定；插件提醒改动下次 DSH 重启生效
- 我**没有**发过关闭/结束会话请求（无此工具）：09:58–10:04 停手是各车道自己结束回合，**没有会话被结束**（1218 10:16 仍能唤醒；1324 会话 2f6bdfe2 10:17 仍在跑）；10:12 的 22.7 与停手/结束会话无法建立因果，10:17 又回到 24.5 → **原因未定**，不写进做法（上一条 tools 记录里「停手+结束已交回会话回落 ~3 GB」作废，见 release history 更正）。
- 决策者：两端都没有结束会话的工具（coord.sh/插件只能派话、绑定、解绑）；1324 会话 2f6bdfe2 先解绑留着，下一张求导或缺陷类卡就给它接，不另开新会话。插件提醒已改（堆 ≥83% 起不催补空位、「记进一条卡」删），**下次 DSH 重启时生效，不为它重启**；当前提醒仍按旧文字、按 D-1231-88 执行。

## 2026-12-31T10:25+08:00 堆 24.5（78%，10:17 读数）→ 放 1154
- 放 lane-frontend-typing→C-1216-1154（fn-values-r2，`003603ae2f`，基 `6e279c412a`）：换底到 `48137c2859`（含 1324/423 记录）；H2/H3/H4 探针最小修（设计判断按 D-1231-41 报决策者）、A/D 6 条旧底归因、AST 规则 29、整理 1–2 笔、`-Changed` 对 423 表、四后端、规则 29/30。
- 下个检查点 10:22:40（1301）：先读堆，<26 才放；之后 dev 达 9 条（1246/1269/1326/850/1218/1282/1320/1154/1301）。

## 2026-12-31T10:23+08:00 放 1301；dev 达 9 条上限
- 堆：最近插件读数 24.5/31.4（78%）@10:17；10:22:50 进程 WS 25.5（<26）。放 lane-fmt→C-1216-1301（compile-path-s3，`3481636385`，基 `6756115f81`）：换底到 `48137c2859`，余 8 条续做，`-Changed` 对 423 表，四后端，规则 29/30。
- 现 dev 9 条（1246/1269/1326/850/1218/1282/1320/1154/1301）+ 席位 1 待命 + p6 buffer；**4 空位仍留到 14:00**；堆 ≥26 不再加、≥27 减回 5 条（D-1231-88）。排 10:28 堆/交回检查。

## 2026-12-31T10:30+08:00 堆 25.8（82%）@10:22；9/9 开发位满；主检出 ff 到 develop=538e21dc31；fsh-dev 快车道合
- 10:22 读数：堆 **25.8/31.4（82%）**（24.5@10:17 → 25.8，3 条新车道起来后）；<26、未到 27；dev 9 条满（1246/1269/1326/850/1218/1282/1320/1154/1301）+ 席位空闲 + p6 buffer；空位 4 个留 14:00。≥26 不加（已无位）、≥27 减回 5 条照 D-1231-88。
- 主检出 `D:\Projects\Camel` dirty 0、在 develop、落后 22 → `merge --ff-only origin/develop` 到 `538e21dc31`（干净）。
- **fsh-dev** 1 笔（`4de394f50`，插件提醒文字）→ 交 merge-seat-1 走快车道（不编译、不跑计划），落点判据 `ls-remote` 尖 == 合并提交 sha、第二父 == `4de394f50`；不起晋级。
- daily-all-new-red 提醒的 8 条 12-30 新慢红：已有卡（exemplars/08、gpu.tiles_transfer、modules.stdlib_registry×2、smoke.core gir/rgir、trans.cpp/agree_with_fvm 等，早先已开），非新事。

## 2026-12-31T10:31+08:00 fsh-dev 已由决策者侧并完（10:22/10:26），尖 `3cb14ce5a9`
- merge-seat-1 核：`origin/integration`=`3cb14ce5a96f`（`Merge fsh-dev into integration`，p1 `30ff71d6b5`、p2 `17fb5f28ab`）；`30ff71d6b5` = p1 `48137c2859` + p2 `4de394f50f`；fsh-dev 又长出 `bd5d5454ba`（`oversight: the memory reminders claim only what was measured`）并入 `3cb14ce5a9`；全部 `internal/tools/camel-oversight/`、无编译输入；`is-ancestor origin/fsh-dev origin/integration` rc=0、`integration..fsh-dev=0`、`fsh-dev..integration=2`（这两笔并合），merge-base `17fb5f28ab`。seat 未跑 merge-batch、未起晋级、树净待命。**无待合**。
- 以后派快车道前先 `git ls-remote`/`is-ancestor` 看是不是已被并（这次 10:28 派时人家 10:22/10:26 已并完）。

## 2026-12-31T10:38+08:00 10:38 检查：堆 25.1（80%）@10:32；1282 落；1246 第二笔 `28632ab42c`
- 读数（10:32）：堆 **25.1/31.4（80%）**（25.8@10:22 → 25.1；<26）；dev 9/9 满（1246/1269/1326/850/1218/1282→已交回/1320/1154/1301）+ p6 buffer 已结束；`origin/integration`=`ed26f6fe68`（1282 落）、`develop`=`538e21dc31`、主检出干净在 develop 落后 0；fsh-dev `17fb5f28a` 已并（`notLanded 0`）。
- 1282：落 `ed26f6fe68`（p1 `593d2de89f`、p2 `603c87a139`、builds 0、no compile、moved 9227→9227）、卡关、解绑 lane-loop-delivery（会话 `8dd95a96` 请决策者结束）。
- 1246：第二笔 **`28632ab42c`** 在枝 `lane/C-1216-1246-one-builder`（树净），run `7508-…` 10:31:34 构建中；1218 `-Changed` run `26688-…` 10:30:19 plan 中；1326 run `46656-…` 10:32:50 starting；1154 run `45816-…` 10:32:43；1301 run `15316-…` 10:32:33；850 读 c1（D-1231-90）中。
- 排 10:50 检查（堆/850 读数/1246 第二笔/1218 `-Changed`/1326 交回）。

## 2026-12-31T10:45+08:00 补 2 条到 9 条上限：1256（p6-audit）、1314（exec-unify）；堆 25.4（81%）
- 10:42 提醒：dev 7/14（1218/1282 交回后）、堆 25.4/31.4（81%）、空槽 7。按 D-1231-88「最多 9 条 dev、≥26 不再加」补 2 条到 9：**lane-p6-audit→C-1216-1256**（count-mode 树，新枝 `lane/C-1216-1256-label-block-body`）、**lane-exec-unify→C-1216-1314**（prl-each 树，新枝 `lane/C-1216-1314-agree-with-fvm`）；均起自 `ed26f6fe68`。**4 个原空位逻辑不变（≤9 条，不追到 14）**。
- architecture 第 4 条暂无就绪卡：1297 要安静宿主（现负载 30、不可定论）、1316 等 1326 的 stack 首笔落、1317 在 1316 后、1286 停着等决策者答复；tools 线 `cards.toml` 0 张开卡（所以「tools 该有 1 条」无卡可派）。等 1326 首笔落 → 1326 落定即派 1316。
- 在跑 9 条：1246/1269/1326/850/1320/1154/1301/1256/1314 + 1218 编译批（merge-seat-1）+ 席位待命。

## 2026-12-31T10:50+08:00 D-1231-91：architecture 先 3 条；tools 暂不开卡
- 决策者：architecture 先 3 条，1326 首笔合入就派 1316；**tools 线现在不开卡**（堆只容 9 条时名额先给编译器的活；恢复 14 条后他把工具侧待办放进任务池再补）；1256、1314 接得对。

## 2026-12-31T10:50+08:00 文档批前留存清理：internal 85017→84668
- 检查 `check-internal-size`：85017 lines **超帽 17**（1201 早先清到 84942，后续条目涨上来）→ 按 `internal/README.md`「留存」清理：① `internal/reports/2026-12-30-promotion-reds-cards.tsv`（153 行；423 已发布、发布时已读卡表）复制到 `D:\Projects\Camel-Archive\internal\reports\` 后删；② `2026-12-29-daily-all-935fe06ca0-{compare-vs-12-27.txt,reds.tsv,record.json}`（186 行；12-29 旧日，archive 已有同件、record 以树内版覆盖）归档后删。清后 **84668**（297 文件），余 332 行。
- 文档批（histories 6 文件）随即合并推到 `90a0e58d6f` 上。

## 2026-12-31T10:50+08:00 1218 落 `90a0e58d6f`；文档批推 `e23ee690ea3`；1269 请裁
- 1218：M=`90a0e58d6f`（p1 `ed26f6fe68`、p2 `d583676dba`、builds 1 24.8 s、MERGE_EXIT=0、moved 9227→9227、guards 0/0、traces 0）；卡关（55 open/782 closed）、解绑 `33ca92cd` 请决策者结束会话。详见 refcount-default history。
- **文档批**：一次自己失误记下来——`docs` 树在 `tmp-docspush` 上提交（1d0090888d）后又 `checkout -B tmp-docspush origin/integration` 把提交顶掉（`git reflog` 找回、未丢）；改为按既有配方 `docsmerge=1d0090888d → tmp-docspush=origin/integration → merge --no-ff → check（lines 55 open/782 closed、内部 84676/85000、traces 0）→ push`：`90a0e58d6f..e23ee690ea3`。docs 树现停 `docsmerge` 于 `e23ee690ea3` 干净。教训：提交在 `docsmerge` 上做，`tmp-docspush` 只在推时从 origin/integration 重建。
- 1269：请裁 → 分两段（code-known 三例先落；余三形开 **C-1216-1327**「追值到码」），已令 lane-kernel-tidy 照裁做；决策者可推翻默认。

## 2026-12-31T10:52+08:00 10:47 读数与绑定修正（1314→af1ded8c）
- 10:47（02:47 UTC）：堆 **25.4/31.4（81%）**（<26、<83%）；dev **9/9**（1246/1269/1326/850/1320/1154/1301/1256/1314）；宿主 load 29.13/32/35.45，5 个 run 在跑：`agree-red` 1320 `tmp-1320-nbase4`（run 29408 10:46:36 building 65 s）、`compile-path-s3` 1301（run 13160 10:47:00 building）、`prl-each` 1314（run 26796 10:47:25 plan）、`refcount-base` 1326（run 35820 10:47:36 starting）、`fn-values-r2` 1154（run 19100 10:47:38 starting）；主检出干净在 develop 落后 0；`origin/integration`=`e23ee690ea3`（docs 批）、`develop`=`538e21dc31`。
- **绑定修正**：`lane-exec-unify` 的会话 id 是 **`af1ded8c`**，其旧行还挂在已撤的 1254 上（所以按名 bind 出的是 stale 行、`defects 在做` 少算一条）→ 用会话 id 重绑 **1314**（worktree prl-each），row 到位。
- **frontend-dedup 1/2 的原因**：1154 是 language 线（不在 frontend-dedup）；frontend-dedup 只有 1301；另两张 1235 等 one-builder S5（未开卡）、1279 等 1301 落定 → **没有就绪卡**，等 1301 落定再补 1279（或 S5 开卡后补 1235）。9/9 已满，不再加。

## 2026-12-31T11:00+08:00 卡片批推 `248e1738676`（1327/1328 开卡）；1269 交回未落地
- 文档批（cards 1327/1328 + histories）推：`e23ee690ea3..248e1738676`；lines 57 open/782 closed；internal 84709/85000；traces 0。docs 树停 docsmerge@`248e1738676` 干净。
- 1269 交回：三例 code-known 未修动，枝 12 红不进批；改交 lane-rule-engine-b 同枝接（等槽）。1328 已派（lane-graph-fuse）。dev 现 8 活 + 1328=9。

## 2026-12-31T10:56+08:00 堆 26.2（83%）@10:52；10 条在跑（1269 结束行未落）；不加车道；1269 续修暂缓
- 02:52 UTC 读数：堆 **26.2/31.4（83%）**（10:47 25.4 → 26.2；事件最多 5b64a862 29964、fff4f0eb 8035、2c36b3fd 2425）；dev 列表显示 **10 running**（aa676bf0 1269 交回后仍在跑着收尾+33ca92cd 1328 新起）；主检出干净在 develop 落后 0；5 个 run：1246 checks（30252）、1314 plan（8552 on 84e3 旧底）、1326 starting（40364）、1154 building（30792）、1301 checks（17564）、1256 starting（40488）。
- **按规则：≥83% 不再加车道**（≤26 不加、≥27 停回 5 条留 1326/1269/850/1246/1218）。**1269 续修（lane-rule-engine-b）暂缓**——现 10 条在跑且堆 26.2；等 1320/1154/1301/1328/1326/1246 交回使活数降、堆回落 <26/<83% 再派。11:00 检查点按读数判（不满足就只报读数）。
- 1301 未落前 frontend-dedup 无就绪卡（1279 等 1301；1235 等 S5）；architecture 第 4 条等 1326 首笔落（1316）。

## 2026-12-31T11:03+08:00 关 1314；1269 续修改绑 lane-exec-unify（af1ded8c）
- 1314 关（转绿；卡 1314 on defects，--commit 90a0e58d6f；枝 0 提交，无合入需要），解绑 af1ded8c 后立刻把 **1269 续修**绑给 af1ded8c（树 wait-fallback、枝 `lane/C-1216-1269-nested-capture-tangent` @ 024cab6ac3）——**槽复用，dev 不增**（仍 9：1246/1326/850/1320/1154/1301/1256/1328/1269）。
- 堆 26.2（83%）@10:52 后没再加新车道；1327 等槽（lane-rule-engine-b 或 lane-fact-layer）；frontend-dedup 等 1301 落定补 1279；architecture 等 1326 首笔落补 1316。

## 2026-12-31T11:05+08:00 堆 27.1/31.4（86%）urgent：全部 9 条车道暂停令（做完手上这步、提交、停 ~10 分钟等回收）
- 02:57 UTC 读数：堆 **27.1/31.4（86%）**（10:52 26.2 → 27.1；5b64a862 30062、fff4f0eb 8260、2c36b3fd 2649、36677ad1 1839、402139a1 1062）；宿主 load 39.4/35.2/35.6、32 核；在跑 3 run（1301 plan、1320 building、1154 building）、build 槽 holder fn-values-r2；dev 9/9（1246/1326/850/1320/1154/1301/1256/1328/1269）。
- **按插件 86% 令**（「全部车道做完手上这一步就提交到自己的枝上，停约 10 分钟等回收，降到八成以下再隔两分钟放一条；停了还不降就请负责人重启 DSH，堆上限照旧」）：给 9 条车道都发了暂停令（含 D-1231-88 原 keep 名单 1326/1269/850/1246）——当前 run 能一两分钟收尾就等它，否则中止；提交已完成；报 HEAD/树净/停点；停 ~10 分钟，等我逐条放行。
- 下一步：~11:07 读堆；<80% → 每 2 分钟放一条（顺序：850 c1 修 → 1328 → 1246 → 1326 → 1269 → 1320 → 1154 → 1301 → 1256；按读数/交回调整）；仍 ≥83%/86% → 报决策者请负责人重启 DSH（堆上限 31.4 不调小）。

## 2026-12-31T11:02+08:00 暂停回执汇总（9 条中 7 条已报；挂起中：1256、1301）
- 1246 lane-nvm-residual：`c3345dd555`（第二笔即最后一笔）树净；trip7 254/139/82/33，残红根因＝共享单位图 outer 停在旧根（详见 architecture）。
- 1269 lane-exec-unify：`024cab6ac3` 树净，基线 run 46932 在跑（~2 分钟）→ 跑完报原文停。
- 850 lane-reds-448：`ecc2ecc531`（仅 slot_exec.cpp +45/−17）树净；c1dt/c1m count 修好、mv13/mv6 干净；stress 下余 loop-owned base 一处（详见 refcount-default）。
- 1320 lane-moved-witness：`92cad7dba4`（4 笔待折 2）树净；`-Changed -ChangedBase 48137c2859`（423 表）**`[NEW] 0`**，total 10397/pass 10265/fail 34/skip 46/known 52；四检查 4 run/0 failed/1 report-only；before 计数 func 587/rtdata 563/handle 54/resource_semantics 742/resource_types 0/units 896 failed 0；新底 clean before 计时构建在 283/922 中止（CancelRun 18532，checkout 已释放）→ 无干净计时；`tmp-1320-nbase4` 留 `09b580490c`。
- 1154 lane-frontend-typing：`4f1d79cfd9`（48137c2859 + 6 commits：rebase 后 5 + 1 fix）树净；12-plan p2 集 `-Backends all` 1351 total/1350 pass/1 fail（loop_grad_zero_rounds 旧已知）；两条新红已清；H2 提前把 call 的 readers 重定向到 bodyExits 的那行删（4f1d79cfd9）；待：折 2 笔、A/D 6 条旧底归属、新尖全量 `-Changed` 对 423 NEW 0、AST 29/30、guards、交回。
- 1326 lane-stream-s3-fuse：`f57b71fe13`（WIP：`stack` 算子+`StackOf`+jvp/transpose/vmap 三条规则；构建成功 32 s）跟踪净、`?? probe1326/` 待删；probe 全过（jvp 数值/结构体/元组、transpose、vjp、vmap）；待：`test/cases/modules/array_stack/` 计划与用例、fvm/jit/prl、stdlib-core array 表加行+生成、rulesets 195→196/675→676、vmap golden、ast_hashes、`-Changed`、交回。
- 1328 lane-graph-fuse：`248e173867` 未改码、树净；改前两例不撞槽（详见 refcount-default）。
- 未回报：1256（lane-p6-audit，run 40488）、1301（lane-fmt，run 20924 plan）——它们手上 run 收尾即报。
- 堆仍 27.1/31.4（86%）@10:57；~11:07-11:10 再读（schedule c4aaf359）。<83% 才考虑放；<80% 每 2 分钟一条。

## 2026-12-31T11:12+08:00 D-1231-93 回执；放行顺序：1269 最前
- D-1231-93（850 改法 moveSlot）已 ack；改法原文在 refcount-default history；放行 850 时把这版原文作为派工转给 lane-reds-448（其暂停前提交 `ecc2ecc531` 是旧方向 += −+ 的改法，要按 moveSlot 重做）。
- 放行次序（DM 令）：**1269 续修第一**（已绑 af1ded8c、暂停中）；其后 850→1328→1246→1326→1320→1154→1301→1256。

## 2026-12-31T11:21+08:00 D-1231-94：堆 24.3 放行；常跑最多 6 条（850/1269/1246/1326/1154/1301，隔 2 分钟一条）；阈值 26/27/28
- 决策者：插件读到堆 **24.3** 可放；「9 条每次撑不到一小时就全停，不划算，重启前改成**最多 6 条常跑**：**850、1269、1246、1326、1154、1301**，隔两分钟一条」；**1320 只等读数，读数回来由它收尾交回**；**1328、1256 等空位**；**到 26 不加；到 27 先停 1301、1154 两条、不全停；到 28 才全停**；插件旧提醒与此冲突以本条为准。
- **1328**：不必再找能撞槽的形，**两例留作回归**，次序改好、`rootSlot` 删掉就交回，说明里照实写「**现有布局下不触发**」。
- **新卡 C-1216-1329（defects）**：空数组取 `last` 段错误（1328 顺带碰到，nvm/fvm 都崩）——合法程序不该崩；最小程序用**普通空数组**和 **void 元素**各试一次，四后端；应为**按名的运行期报错**（照现有「空数组取最后一项」说法）；**先核 423 上普通空数组是否也崩**，若崩**排在 1256 前做**并立刻报决策者。1328 那条枝不再改码。
- 放行次序与时间：850（含 D-1231-93 `moveSlot` 改法）现在；1269 +2 min；1246 +4；1326 +6；1154 +8；1301 +10；1320 同时放去取 after 读数后交回。每步先读堆：≥27 则 1301/1154 不发，≥28 全停并报。

## 2026-12-31T11:30+08:00 1329 派 lane-rule-engine-b（树 prl-each）；1301 让位停；1320 交回排合并位 1；1154 已放
- D-1231-95：1329 提到最前（致 1301 让位）。**派 lane-rule-engine-b → C-1216-1329**（树 `prl-each`、新枝 `lane/C-1216-1329-void-loop-last` 起自现尖；开工先自查绑定、报 status/log；按 repetition.cn.md §2 三判据 + 另查 println(xs)/for/返回值/两个外层 var/while；用例进 `loop_value_states`/`loop_value_stateless` 或 loops 计划；修在产出错的一处、不加 last/len 判断）。1301 改「停手让位」：提交本地 `overload_resolver.cpp` 收窄改动后等我再放（其 11:14 放行 schedule 已删）。
- 1154 已按 11:12 放行（换底到届时尖 + A/D + 全量 `-Changed`）。现常跑：850/1269/1246/1326/1154/1329（+1301 收尾让位、1320 已交回）。
- **1320 交回 → 发 merge-seat-1 单枝编译批**（枝 0858706ea3；落点判据见上）。落定后关 1320 卡、解绑 83b8e0dd；随后空位/次序：1328（等位）→ 1256（等位）。

## 2026-12-31T11:38+08:00 1320 落 `559236fcc3`；关 1320 卡、解绑 83b8e0dd；常跑 6 条未变
- 1320 落定（M=`559236fcc3`，真编译 203.3 s，无到达冲突）；卡已关，lane-moved-witness 解绑。现常跑 6 条：850/1269/1246/1326/1154/1329；1301 让位候放（1329 落定后回位）；1328、1256 等「常跑」完成空出的位（1328 先）。各在跑枝换底目标现在是 `559236fcc3`。

## 2026-12-31T11:50+08:00 插件报 1193 旧枝等 12.1 h：按四问判（不排批/不删枝/不换底，挂起等换底重读）；见 language history
- 1193 结判（①交付齐 ②尖上不取代、merge-tree 干净 `0ea9d52f29` 但落后 441 笔 ③卡仍要 ④只有旧 410 表读数）→ 挂起等换底重读；排位在 1328、1256 之后（默认）。已告知决策者。docs 批已推（含 1320 关、1329 改卡面、各 history）。

## 2026-12-31T12:05+08:00 D-1231-96：1193 → merge-seat-2（换底+一次 -Changed，NEW 0 单枝合入；不改码）；已交回未合清单只 1193
- merge-seat-2 派工（读堆 ≥26 等回落；rebase 不冲突；`-Changed -ChangedBase 48137c2859` 对 423 表；NEW 0 单枝 `merge-batch --atomic --push`，落点判据二父=换底后枝尖；有新红退回 defects 线）。以后交回未进批的枝隔一轮发布就没合 → 同法（merge 位换底重读，不占开发名额）。
- 清单（现尖 `07aee892fd` 逐条核 24 条 `lane/*`，1286 除外）：已交回未合＝1193 只此一条；在跑/让位 7（850/1269/1326/1256/1154/1301/1246）；重做已合旧枝 4（1248-P2a/P3→a2591540cd、1220-pre64→c59f8175af、1288→ca0ff209db）；WIP/探针 8（1279×2、1265、1281、1225、1316、1248 三探针）。已告决策者。

## 2026-12-31T12:25+08:00 850 ④第一项（moveSlot）报告已判：继续 ④，c1 家族每步重读；plain Move 无行种（Word 行）；同字守卫已转报；给 423 装补基上 counts
- 阶段交回（非完整交回）：HEAD `07dc28ffae`、c1 默认+计数对、mv13 `([2,3,4],1)`、counted Move 探针 0/0；未绿：c1b 非 stress count leak=6、stress+counts c1dt/c1m premature=1/leak=1、c1t 垃圾+premature=2/leak=1（残差在 6 个手写交接）。判：继续 stage ④，⑤ 后仍不 0/0 即停下；不新增行种；423 装路径 `retained/tree-2724191469/latest`（538e21dc31）给车道补 base counts。已告知决策者（含 plain Move、同字守卫两点）。

## 2026-12-31T12:35+08:00 D-1231-97：同字守卫只临时、交回前删；形参改由行写（有行的不预填、没行的进 Word 行），删预填+守卫，d1/f1 前；已转 850

## 2026-12-31T12:45+08:00 1326：唯一新红 verify_ops 是读者缺口（when 守卫/嵌套类型函数）；问决策者 A 扩读者 vs B 改声明（默认 A）；要求 -Changed 对 423 表、首笔只含 stack 源码

## 2026-12-31T12:55+08:00 D-1231-98：1326 (A) 扩读者（只许更准、不松；守卫逐字、展开逐 case、读不了仍红；4 探针含 2 应红）；197/677 可；首笔单独对 423，registry 红在首笔就两笔一起合

## 2026-12-31T13:05+08:00 850 423 基 c1 counts 补量：c1b leak=6/3/9 基上既有（非守卫所致）；本枝 stress premature=1/2 是新引入过释放类；c1b 旧 leak 仍在 850 清（已问决策者是否另卡）

## 2026-12-31T13:20+08:00 1329 根因定死（builder 按 declaredStates）；发现块尾赋值规格/实现冲突 → 开 C-1216-1330（language，next 卡号 1331）；③ stream 体值≠状态（得 3 应 30）判归 1329 按产生处修、先报 scope

## 2026-12-31T13:35+08:00 D-1231-99：1330 按规格改实现（块尾赋值→void，五处块同规则，诊断加提示）；排 1329 后同车道；先报旧用法处数；1329 用例不含 `{n=n+1}` 有值体

## 2026-12-31T14:00+08:00 1193 关（落 c88795f9dd）；424 暂缓等 1328；删 3 条已由重做合入的旧枝（patch-id 相同）
- lines close：docs 树 gh/integration 原停在旧点 → `git fetch origin integration:refs/remotes/gh/integration` 更新到 `c88795f9dd` 后关卡成功（C-1216-1193，language）。
- 插件 12h 提醒（`lane/C-1216-1248-compile-path-p2a` 等 12 h）：四问已判＝已被同卡重做合入。**patch-id 实证**：P2a `9149a3bd7a`=`18a9c5198e`（在 a2591540cd）、P3 `c7e7a3d99d`=`ffc0a5b876`、1220-pre64 `e902bc4612`=`dc2b082df7`（在 c59f8175af）→ 删这三条本地旧枝；其余 WIP/探针枝（1248×3、1225、1265、1281、1279×2、1288、1316、1286×2）仍留待各自卡。
- 1301（lane-fmt）已换底到 `a05ff84843`（5 笔，base `c88795f9dd`，树净），仍候放；放行后 `-Changed -ChangedBase 48137c2859 -Backends all` 对 423 表。

## 2026-12-31T14:10+08:00 D-1231-100：合成状态退回；开 C-1216-1331（LOOP 每轮分交出/带去下一轮两部分，等 850 后做）；1329 流改按名报错；1193 RangeRounds 迭代器/越界断言下次动到时清

## 2026-12-31T14:20+08:00 D-1231-101：424 现在起（钉现尖 c88795f9dd、423 表、all 层、--publish）；1328 不再挡 424；已令 merge-seat-1

## 2026-12-31T14:30+08:00 1326 用 tmp 枝 `lane/tmp-1326-first` 被插件报“不是任何卡”；已令改 `lane/C-1216-1326-first`、换底 c88795f9dd 再读、首笔绿先合/registry 红就两笔一起合

## 2026-12-31T14:05+08:00 1301 压成 1 笔 `1b0696053a`（树净、未构建）；仍候放；1329 在 1329 位

## 2026-12-31T14:15+08:00 1301 候放 55 min：报决策者问是否提前起第 7 条（默认守 6 条上限）；1329 未交回

## 2026-12-31T14:20+08:00 D-1231-102：常跑上限 6→8；放 1301（先 165 定向→-Changed→余红归类）、1328（≥2 分钟后起读数）；1256 等下一空位；堆 26 不加/27 先停 1328、1301；424 job `20261231-035500-c88795f9` 已回

## 2026-12-31T12:12+08:00 424 落定（develop `c88795f9dd`、integration `6a0d853799d0`）；本地已合 develop 的旧枝清 23 条；主检出快进到 `c88795f9dd`
- 清枝（先核工作树在占的枝不删）：按 `git branch --merged origin/develop` ∩ 非工作树枝，删 23 条：`docs-local`、`lane/C-1216-1193`、`1218-construction-scratch`、`1254`、`1263`、`1273`、`1288`、`1289`、`1295`、`1298`、`1300`、`1304`、`1306`、`1308`、`1309`、`1314`、`1315`、`1318`、`1319`、`1321`、`revert/row-wise-each-lift`、`seat/merge-2`、`tmp-docspush`。工作树在占的 `1282/1320/1324/1328/1329` 不动。注意 `git branch -d` 只对照本地 develop（还停在 538e21dc）会误拒 1193/1218/1314/seat/merge-2 这 4 条 → 用 `merge-base --is-ancestor … origin/develop` 核过后 `-D` 删。
- 主检出 `D:\Projects\Camel`：干净停在 develop `538e21dc31` → `git merge --ff-only origin/develop` 快进到 `c88795f9dd`（dirty=0）。

## 2026-12-31T14:35+08:00 424 后基线统一换 424 表（36 行）；已广播在跑 8 条车道（850/1269/1246/1326/1154/1329/1301/1328）：交回对 424 表、换底当前尖 `6a0d853799`、已跑读数对 423 表的只补核 4 行 loop_gradient 与 423 有而 424 无的行、不重跑整层
- 1154 环修折进 commit-1，two_call_sites 绿；余 4 新红（budget_bound×2、两超时）。

## 2026-12-31T14:40+08:00 1301 165 定向已起（run `20261231_121445_37260_47sw`，底 c88795f9dd，163?/165 条=8 旧红+157 新红，不含 loop_gradient 4 行）；后换底 6a0d853799 再全量 -Changed 对 424 表

## 2026-12-31T12:25+08:00 1301 165 定向 195/10（同因：with pack void 位被回填），已修换底 `5d417fa4be` 重跑；850 ④(a) 交回步（`621c00ee1c`）：c1dt/c1t/c1m count 0/0、c1b leak=6 同 423 base→开 C-1216-1332，stress premature + counted capture/两跳新回归留 850 定位

## 2026-12-31T12:40+08:00 1225 WIP 枝改名存档 `wip/C-1216-1225-nested-capture-tangent`（3 笔 CAMEL_CUT_DUMP 诊断，主件随 1177 `4a57b807ae` 落、余步在 1269 枝）；卡 1225 留开待决策者

## 2026-12-31T12:50+08:00 1328 交回（`e7331a31`，1 笔 7 文件 +52/−12，对 424 表 NEW 0、merge-tree 净）→ 令 merge-seat-1 单枝编译批；424 已落（develop `c88795f9dd`、integration `6a0d853799`）

## 2026-12-31T12:55+08:00 1256 放（lane-p6-audit，count-mode，8 条常跑满：850/1269/1246/1326/1154/1329/1301/1256）；读：堆 25.1/31.4（80%）、develop c88795f9dd（39 min）、integration 6a0d853799、本地已合而未删枝 3、未合 21；build 队列 holder tools-buildcheck（1246），test 队列 holder refcount-base（1326），1154/1329 在编

## 2026-12-31T13:05+08:00 1328 落 `947a94816889`（integration 尖；build 26.1 s 源已构复用、regen 66.2 s 无变化、guards 0/0、moved +2）；C-1216-1328 关；1256 换底基确认为 `947a94816889`

## 2026-12-31T13:10+08:00 1154 换会话接手已派（lane-graph-fuse；树 fn-values-r2，枝 `lane/C-1216-1154-read-dependency` @ `f8fcb6ba9f`，不增车道）；原车主 lane-frontend-typing 已令段内交回停手（不换底 424）；并入 4 新红根因（DCE 不收敛、setSyncInputs 换手）

## 2026-12-31T13:25+08:00 堆 26.7/31.4（85%，插件提醒）；不加第 9 条；1248 三条探针枝存档 `wip/`；1154 绑定按全 id force 到 language（refcount-default 剩 lane-reds-448 1 条，1332 等空位补）
- 堆 26.7/31.4（85%）：按决策者 26 不加、27 先停 1301（1328 已收工）执行，不加新车道；1301 全量在跑不主动打断，到 27 再停；已报决策者（插件建议“全部车道停 10 分钟/不降请负责人重启 DSH”，默认按 27 规则，是否全停/重启由他定）。
- 1248 三探针枝（12h 提醒 `lane/C-1216-1248-probe-2`）：`lane/C-1216-1248-probe-2`（`f694ebf8ee`，probe-1261/ 4 文件 +8）、`lane/C-1216-1248-attrib-find`（`e6b573c3cd`）、`lane/C-1216-1248-compile-path-s3-redo-probe`（`9d61375d1b`）——均诊断/重构旧底（P2a 已重做合入 `a2591540cd`；`docs_page_snippets` 用例含 `streams_take.cml` 已在 integration；卡 1248 已不在任何线）→ 全部改名存档 `wip/C-1216-1248-*`，不合并。无工作树占用。
- 绑定：1154 交 lane-graph-fuse 后其 `oversight_bind` 被拒（会话 `33ca92cd` 还占 refcount-default 2 名额之 1，走后剩 1）；我用全 id `33ca92cd-9d5d-4dd8-8af1-fcd4a528a6d0` + `force` 绑到 dev/language/1154/fn-values-r2（理由：常跑 8 满、堆 85% 不加第 9 条；refcount-default 暂剩 lane-reds-448，C-1216-1332 等空位补）；顺手清掉我早先用短 id 误建/误改的 2 行（`33ca92cd`、`2f6bdfe2`）。教训：`oversight_bind` 的 `agent` 要全 id（短 id 只建 stale 行）。

## 2026-12-31T13:30+08:00 D-1231-103：不全停；到 27 先停的两条改为 **1256 与 1154**（刚起步损失最小）；**1301 整层不停**；绑定 force 获认可
- 已通知 1256（lane-p6-audit）/1154（lane-graph-fuse）：每步提交到枝上、随时可停；现在继续。阈值口径：26 不加（已满 8 条）、27 停 1256+1154（不再停 1301）。

## 2026-12-31T13:35+08:00 1301 整层（10935 started）：46 红=32 表内+14 NEW（rules_picking with 回填 8、autodiff.loop_collect 4、si_* 2）；已收窄回填仅 function-typed 位，定向 14+4 中，绿后再跑整层对 424 表

## 2026-12-31T13:40+08:00 D-1231-104（1301）：窄化只作验证；位置类型/实参类型两格分开记（检查器写）；先查谁盖住实参自身类型（建图器 vs 检查器），定向绿后整层一次

## 2026-12-31T13:45+08:00 堆回落到 25.9/31.4（82%，前读 26.7/85%）；未加车道（8 条满）；按 D-1231-103 到 27 停 1256+1154；未向决策者报（回落了）

## 2026-12-31T13:55+08:00 1326 交回 → merge-seat-1 单枝编译批（三笔一起，D-1231-98）；1316 放（同车道）；850 ④(b) 根因报决策者（返回协议两种形状，默认先验证最小改法）

## 2026-12-31T14:00+08:00 D-1231-105：850 返回改跨帧搬动 `returnInto`（否决“被调还+调用者取”）；验收加返回一次计数 0、fib/alloc_small 计数≤423；c1b leak→1332 切默认前修完（已写 1332 卡面）

## 2026-12-31T14:05+08:00 插件提醒：850 枝 20 笔 → 已告 lane-reds-448：读数前按 camel-lane 第6节把中间态合成 1–2 笔，整理后重建并在最终尖重读（旧尖读数只作过程证据）；读数已做过的枝原样进批。8/14 槽在跑（常跑 8 满、堆 82%）→ 不加车道，38 张没人做的卡排队。

## 2026-12-31T14:10+08:00 1326 落 `419305c76c0e`（三提交一起合，build 75.3 s 真编译、regen 42.1 s 无变化、guards 0/0、moved 9233→9241 +8）；C-1216-1326 关；1316 放（换底 M）；integration 现 `419305c76c0e`

## 2026-12-31T14:15+08:00 插件三读数：常驻线欠员（architecture 2/4 5h15、tools 0/1 4h35）→ 默认不破 8 上限、空位优先补 architecture/tools；lane-stream-s3-fuse 绑定改 1316（全 id、树 refcount-base）；"1193 卡还开着" 是因 docs 批未推、插件读 develop 旧态（1193/1326/1328 的关都在待批枝，14:00 推后 425 快进即清）

## 2026-12-31T14:20+08:00 常驻线欠员再提醒（architecture 2/4 5h20、tools 0/1 4h40）：`line.toml` 席位 architecture seats=4、tools seats=1、refcount-default seats=2；占用的是 lane-nvm-residual(1246)+lane-stream-s3-fuse(1316) 两条，其余 5 条架构类车道（lane-kernel-tidy/lane-fact-layer/lane-loop-delivery/lane-prl-each/lane-moved-witness）此刻空闲未绑；**按决策者常跑 8 上限 + 堆 82%（8/14 在跑）不加**；已两次报决策者（默认维持 8、空位优先补 architecture/tools；放宽到 11 由他定）。空位优先序：architecture 2 条（四席里 ③一个单位一个建图器、④求导/std::opt 切 Camel 版等清单）/tools 1 条。

## 2026-12-31T14:25+08:00 1269 交回未完成（1/3）：令继续（同车道修两红+4 卡外 NEW）；洞入 1327 卡面；插件 8/14、37 无人卡：按 8 上限不加；绑定漂移：1329 名字行 stale、活 id 行 e679c6d8 挂 1279/call-record → 令 lane-rule-engine-b 自绑 1329 并报原文

## 2026-12-31T14:30+08:00 绑定：e679c6d8（lane-rule-engine-b）实做 1329，行误挂 1279/call-record；自绑被 frontend-dedup 名额拒 → force 改绑 dev/C-1216-1329/prl-each，清名字旧行；1279 回没人做队列；frontend-dedup 现 1/2。850 形状报备（D-1231-105 前提不成立：站点在被调帧释放后）→ 先验同账搬动，已报决策者（含尾调用/常量 Copy 补读数）

## 2026-12-31T14:35+08:00 D-1231-106（1269）：卡外 4 新红+guard_capture_closure 必须修（同根）；guard_vjp_pullback 一次定位拿不下则留按名拒+known_fail+移 1327，1269 先合；绑定跟值走（源头记、读端查）

## 2026-12-31T14:40+08:00 D-1231-107（850）：takeSlot 形状通过；补三条（交回字自带一份引用·五种去向/宿主列入口、takeSlot→写入间不分配不回收+断言、出错还字用例）入 call_result.h 与 history；850 卡 198 字不动

## 2026-12-31T14:45+08:00 D-1231-108：425 起（钉 `419305c76c0e`、基准 424 表、不等 1329）；merge-seat-1 晋级位、merge-seat-2 留作 1329 交回后的优先合并；424 表在 integration（`internal/reports/2026-12-31-promotion-424-reds.tsv`）不在 develop

## 2026-12-31T14:50+08:00 槽位提醒（8/14、空 6、37 无人卡，05:02 UTC）：仍按决策者常跑 8 上限 + 堆 80–82% 不加（8 条在跑：850/1269/1301/1256/1316/1154/1246/1329）；空位出现时优先 architecture 2 + tools 1；425 晋级在跑

## 2026-12-31T14:55+08:00 425 起：job `20261231-050256-419305c7`、钉 `419305c76c0e`、层 all、measure 约 14–15 分、记录枝 `record/promotion-425-419305c76c0e`

## 2026-12-31T14:55+08:00 插件：integration 28 分未动（`419305c76`）+ 8 车道在跑 → 问合并位在等什么。答：**当前没有交回在排**（1326 已落 12:43、1328 已落 12:29；850/1269/1301/1256/1316/1154/1246/1329 都在做/读数，未交回）；integration 停是因为 **425 晋升级（merge-seat-1，钉 `419305c76c0e`、measure 中）**，不是合并位闲着——merge-seat-2 空闲待 1329 交回即合。常驻线：architecture 2/4、refcount-default 1/2（lane-graph-fuse 改绑 language/1154 后剩 lane-reds-448）、tools 0/1；常跑 8 满、堆 80–82% → 仍不加（已问决策者是否放宽到 11，默认不加）。

## 2026-12-31T15:00+08:00 D-1231-109：重启前不放宽、守 8；空位补员次序 **1332 → 1330 → 1279 → architecture → tools**；常驻线欠员提醒重启前不逐次报
- 已告知：lane-reds-448（850 交回/落地后同车道接 1332，现在不开）；lane-rule-engine-b（1329 交回/落地后同车道接 1330，现在不开）；lane-fmt（1301 交回/落地后若无别的令，同车道接 1279——第一空位优先级）。1332/1330/1279 均为同线接续，不增常跑数；architecture 2 + tools 1 排在其后。

## 2026-12-31T15:30+08:00 **425 发布**：判词 `no new red`（10980 cases/32 red/0 new/0 new crash，红表 424→425 逐行同 36 行）；develop=`419305c76c0e`（tag `promotion/425`）、integration=`a10218cdc596`（records 落）；新基准表 `2026-12-31-promotion-425-reds.tsv`；主检出快进到 develop；插件"1193/1328 卡还开着"＝docs 批未推（14:00 推 integration，下次晋级 develop 快进即清）

## 2026-12-31T15:45+08:00 850：④b 尾调用类修好（rd-tail-split/inv-all 全 0/0×4）；loop 家族 c1dt/c1m stress rc=139、c1t/c1b leak 是相对 423 base 回归 → 判 (a) 850 内定位修 ③ loop-row give-back、不叠 P2+、不交回带 stress 回归；1332 只收 c1b count leak=6

## 2026-12-31T15:50+08:00 D-1231-110（850）：走 (a)；循环状态交接只由行表做、删手写 loopEnd/bindLoopState（只限循环一族，余留阶段⑤）；最小形逐行加减表随读数交；最小形收用例；c1t 中途 leak=1 也算未过；尾/返回先单独提交一笔

## 2026-12-31T13:52+08:00 1256 交回（NEW 0）→ merge-seat-2 单枝编译批（尖判据：第二父==`644767dbf2`）；lane-p6-audit 解绑空闲；1279 派给 lane-kernel-tidy（自绑 dev/call-record；前端去重 2/2 恢复，补员次序第一张 1279 到位）；下一空位→architecture（1286/1297 待选）→tools

## 2026-12-31T14:00+08:00 D-1231-111：下个空位 1332/1330（1330 在 1329 落点后）→ architecture 1248 余项；**1286 不派不合（等答复：往检查名单加两文件）；1297 现不派（要安静机器）**；lane-p6-audit 空闲备用不派这两张

## 2026-12-31T13:58+08:00 1269：4 卡外新红修（nvm 单跑绿，fvm 待全层）；guard_capture_closure 根因在 jvp lift `emitForwardBind`/flatten 布局——判允许动（D-1231-106 产生处记捕获绑定；1269 卡面点名 jvp lift），范围限定、既有面不回归

## 2026-12-31T14:00+08:00 1256 批推前报：落点 `8159fab714f67f0a431316ed026f5612b981ad16`（tree `9c74caf896`=merge-tree；p1 `a10218cdc596`、p2 `644767dbf2`；is-ancestor pin rc=0）；merge-seat-2 13:49:45 起、已 pushed camel-sha-8159fab714f6、进生成物/检查

## 2026-12-31T14:05+08:00 文档批前留存清理：internal 85284→84641（归档 test-tidy 已结线 history）
- pre-push 拒：`check-internal-lines: 85284 lines under internal/, OVER THE CAP 85000 by 284`（文件 293/300）→ 按「留存」与守卫判词（已结线的 history 归档到归档仓库、树里留指针）：`internal/work/lines/test-tidy/history.md`（644 行；线已结线 2026-12-29 D-1229-52）全文复制到 `D:\Projects\Camel-Archive\internal\work\lines\test-tidy\history.md`（sha256 一致 `3E794F9ECE0A…8EA1`），树里改留一行指针；逐字内容在提交 `8159fab714f6` 及更早（blob `2e8627e2a781`）。
- 本批首次推被拒两次原因记下：commit message 带 `D-1231-…` 编号（process-traces 拒）；卡 1327 do 写到 225 字（lines check 拒）→ 缩到 190 字；均不需改上限。文档批（11 线文件 + test-tidy 指针）随即合并推到 `8159fab714f6` 上。

## 2026-12-31T14:00+08:00 文档批推 `4f5f7dbf1bd1`（p1 `8159fab714f6`、docs 提交 `938fb0ad15`）：425 发布、1256 落点、1329/1279 派工、850/1269/1329 进展、D-1231-100..111 裁定、绑定与留存放宽记录；同批归档已结线 test-tidy history（644 行 → 指针）
- 推前两次被拒并修正：① commit message 带 `D-1231-…`（process-traces 拒）→ 改写成不含裁定编号的说明；② 卡 1327 do 225 字 >200（lines check 拒）→ 缩到 190 字。③ 改后 pre-push 又拒 `check-internal-lines 85284/85000 超 284` → 按留存把 `test-tidy/history.md` 全文归档到 `D:\Projects\Camel-Archive`（sha256 一致）后树里留指针 → 84646。
- checks：lines 12 线 55 open/741 closed；internal 293 文件 84646/85000；traces 2 commits 0 traces；moved 9247→9247（docs 无 moved-entries 变化）；push 落 `4f5f7dbf1bd1`。docs 树 docsmerge 已 reset 到 `4f5f7dbf1bd1` 干净。

## 2026-12-31T14:08+08:00 1329 交回（NEW 0 对 425 表）→ merge-seat-2 优先单枝编译批（枝 `dabb86ec7c31`，落点判据：尖==合并提交 sha 且第二父==`dabb86ec7c31`）；落点后关 1329 卡 → merge-seat-1 钉 426 → lane-rule-engine-b 接 1330（换底新尖、新枝 `lane/C-1216-1330-*`、prl-each 树）

## 2026-12-31T14:10+08:00 1329 批推前报：落点 `a61c8d2efea43ff2ef9b63b83a25b7fc9e50af2e`（tree `ce2e4656d806`=merge-tree；p1 `4f5f7dbf1bd1`、p2 `dabb86ec7c31`；is-ancestor pin/底座 rc=0）；merge-seat-2 14:09:22 起、已 pushed camel-sha-a61c8d2efea4，堆 25.3/31.4（80%）

## 2026-12-31T14:15+08:00 1329 落 `e7f53b8bd2`（merge `a61c8d2efe`，rangen `81ea297897` regen 只改 camel-for-ai 诊断参考）；1329 卡关；**426 令 merge-seat-1 起**（先重 ls-remote 钉当时尖，基准 425 表、层 all、`promote.mjs start --publish`，报 job/pin/基准/层）；1330 开工（lane-rule-engine-b，`lane/C-1216-1330-void-tail`、`prl-each` 树）。dev 8/8、heap 81%。

## 2026-12-31T14:15+08:00 426 起：job `20261231-061420-e7f53b8b`、钉 `e7f53b8bd2`、基准 425 表、层 all；记录枝 `record/promotion-426-e7f53b8bd210`；起时堆 25.0/31.4（79%）、dev 8/14、merge 1/1（seat-2 在跑）、host load 35.68/32、disk free 105 GB

## 2026-12-31T14:20+08:00 1279 裁：不恢复“记录不符回旧绑定”守卫；(b) 本枝修检查器记录产生处（泛型调用 bindings 按实参实际实例化类型；lift 函数值资源承诺按实际）；各一次定位、属别卡/别子系统就停下报证据；#3 已确认在底（`6196e28fa8`）

## 2026-12-31T14:25+08:00 D-1231-113：1286 可派；1286 卡面改写；派 lane-p6-audit→1286（count-mode 树、枝 `lane/C-1216-1286-ledger-never-rises` @ `ba6bc465d7` 换底 `e7f53b8bd2`；旧枝 `-graph-draft-ledger` @ `657d7b9d13` 看有无可取 hunk）；删 never_rises 检查（check.mjs/baseline/plan 条）、留 handle_and_region_invariants；枝上留/退逐条列；对 425 表 NEW 0。口径：新卡不默认带扫源码检查。

## 2026-12-31T14:38+08:00 **堆 26.6/31.4（84%）**（06:17 83%、06:12 79%）；不加车道，常跑 9；默认到 27 停 1154（1256 已落）、28 停全部（已报决策者）；**尖 `65251e9381`** = `Merge fsh-dev into integration`（14:32:31；内容 `ba4988cf17` “test: one reading per property, and the unread coverage table is gone”：删 `test/selection/coverage-table.json` 2589 行、`test/tools/check-no-algo.mjs`、`scripts/check-*.mjs` 各减 8、plan-inventory +3、selfchecks 118 行、stdlib_registry 57 行等，21 文件 +33/−3103）；**426** phase 仍 measure（14:34:50 plan `feat.modules.autodiff_library_reverse`，14:36 起 gpu-plans 等宿主 60/120 s 无新行，compile 97 s 已过）；已告 1301/1246/1154/1286 换底新尖重读，1279 视需要。

## 2026-12-31T14:42+08:00 **D-1231-114 已转**：27 GB 停车次序＝**先 1286、再 1330**（刚起步；停时先本地提交、枝和树留着），**不停 1154**（它在最终整层读数里）；28 GB 全停照旧；**426 发布后 DM 会请人重启 DSH，重启前各车道把未提交改动先提交在本地**。已发 1286、1330、1154、850、1269、1301、1316、1246、1279。现堆 84%（26.6/31.4）；426 phase measure（gpu-plans 等宿主）；尖 `65251e9381`。

## 2026-12-31T15:10+08:00 **D-1231-116 各车道就绪（9/9）＋两合并位，已回决策者可重启**：850 `cb92cd82e5`、1269 `a472845d49`、1279 `56b954957b`、1301 `4a4f2b6142`、1316 `c74a58e3fb`、1330 `2513710e49`、1286 `e704926ad7`、1246 `554bdee2a7`（换底 `e2494d6933a5`，merge-tree rc=0）、1154 `7b3759f65a`；全部本地提交、树净、未推；构建机读数照跑；merge-seat-1 seat `e2494d6933a5` 净、merge-seat-2 seat `e7f53b8bd2` 净，无批无 job。重启后先报 status/log 原文，按恢复次序（合并位→挡人车道→其余）。

## 2026-12-31T15:30+08:00 **C-1216-1336 开卡（tools）**：两台机器系统清理——先盘点归属（本地与构建机 `/tmp`、`camel-work`、`retained`、`readings`、旧工作树/旧分支），只删自己的并留清单，再把定期清理做成工具/定时任务；等空位派一条 tools 车道。
- 15:26 插件提醒 fast-lane watcher 已 10 分钟未跑；已按提示以 `--seat D:\Projects\Camel-wt\fast-lane --watch` 起后台（当前无 Fast-Lane 枝）。

## 2026-12-31T15:37+08:00 **D-1231-120：C-1216-1336 立刻收窄为只读盘点，本卡不删任何东西**；卡源=tools 线 `next` 原话“两台机器系统清理：先盘点归属，再删自己的，最后把定期清理做成工具”（协调者 15:30 据此开卡）。
- 规则：构建机 `/tmp` 一概不清，只走 `scripts/host-cleanup-list.sh` 点名清单、先列后等确认，不用模式/通配；`camel-work` 与安装存放处之外不碰；四条全满足才算可删（我方建、无活进程/会话/读者、树净且非唯一副本、可再生或卡已关），其余只列；负责人的主检出、个人文件、别的项目/账号、读数/论文唯一副本、refcount-base、在用树/安装、Camel.git 永远只列。不装定时任务、不改系统设置；别的账号只写合计。盘点交回决策者逐条点。
- 已通知 `lane-tools-cleanup`；它回复：至今未删任何东西、未装定时任务、未改系统设置，已停掉对 `D:\Temp` 顶层的递归体积只读扫描；构建机 `tangshan88` 连通（`/` 余 104.9 GiB）。`line.toml` 的 `next` 已改为“两台机器归属盘点，只列不删”。

## 2026-12-31T16:02+08:00 **C-1216-1336 只读盘点交回（零删除）**：lane-tools-cleanup 交回，task-13 completed。报告 `D:\Temp\lane-tools-clean\inventory-1336.md`，候选 ready 33 / pending-confirm 91 / hold 2。本地 33 树 61.87 GiB（主检出 22.15）；ready 33＝11 条已合无树旧枝、8 棵空闲树 5.68 GiB、14 个本地暂存；构建机 `/tmp` 35.12 GiB（zjwei 29.20，>1 天 21.39，本卡不清）、`~/camel-work` 102.29 GiB（`.readings` 19.06 cap 生效、`.tmp` 16.71 其中 91 个卡关探针 16.4 GiB 不在 `host-cleanup-list` 根内、`retained` 21.45）。缺口：本地 `%TEMP%\camel-remote-*` 无 sweep、`.tmp` 点名门盖不到、auto-cleanup `apply:false`；工具半部按 D-1231-120 未做，另开卡。**`header-stage3` 已是 P170 活树，从 ready 剔除**；tools 槽空出，按 D-1231-124 留给 850 落地后的 1331；`line.next` 已更新。未删/未移/未改系统/未起整层。
## 2026-12-31T16:03+08:00 关卡 C-1216-1336（15579c037b）：只读盘点交回（零删除）；ready 32 与 .tmp/本机暂存清单留待构建机低 50 GB 时逐条点；不另开清理工具卡

## 2026-12-31T20:40+08:00 清理：已合 origin/develop 的本地枝删 33 条（19 条 -d + 14 条核过 origin/develop 已合后 -D）；余 5 条被工作树占
- 提醒读数 35 条已合 develop 未删（上限 20）；核 `git branch --merged origin/develop`（fetch 后 = `9da9f85ca2`）后共 39（除 develop/integration），其中 33 条无工作树占用：`-d` 19 条直接删；另 14 条因主检出 HEAD 仍停旧 `15579c037b`（本地 develop 未快进）`-d` 拒，逐条已确认在 `origin/develop` 上后 `-D` 删。均先核主检出 clean（porcelain 0）、无工作树占着；**主检出未动**（仍 `15579c037b`，归负责人）。剩 5 条被工作树占着（不动）。已删含 lane/1356-stdlib-sync-waits、lane/1348-nested-grad-regression、lane/1338-condition-enums、probe/revert-1279、seat/merge-2、tmp-docspush 等。

## 2026-12-31T20:50+08:00 1291 交回 @76165dd724（T 基 1 笔，-Changed NEW 0；41=38/0/3）→ 批十三；无需再换底
- lane-tools-cleanup：枝 `lane/C-1216-1291-cache-read-verdict` @ **`76165dd724`**（T `9da9f85ca2` 上 1 笔“Judge a unit cache record once, when it is read”；`5655b38fbd` 换底、range-diff `=`）；3 文件 `builder.h +25`、`builder_cache.cpp +809/−429`、`module-cache-declared-facts.test.mjs +139/−1`；树净未推；merge-tree vs T `d7d60eaebb`、vs `9a31304a87` `b32515061b`（rc 0）。**不用再换底**（T→9a31304a87 只 records 一笔；合并按尖 merge-tree 走）。
- 做了什么：`Builder::ProgramState::recordProblem`（经 `recordVerdict` 按 module 缓存）一处判读（行↔类型表、imports closure+importsKey、声明接口与指纹、graphs/effects/body 段对齐）；`declareUnitBeforeParse`/`declareUnitFromCatalogueFacts`/`readDeclarationRecord`/`readUnitFromTheCache` 只读结论；facts/body 旧自检与 `prepareCachedGraphEffects` 的 `(moduleKey, iface)` 删；坏≠过期（键/指纹不匹配不进 verdict）；两处附带修（kernel 规则检查只对 `implrun=1` 行要求规则行；`decodeEntry` 文案加 `type table entry N:`）；每模块读进判一次（`cache.record.reads` 不随命中增长）。
- 读数：26 计划 run `20261231_200833_43632_pw1u` **41=38/0/3 skip**（container_readback 13.38s、imports.three_runs 40.97s、unitcache 2/2）；`-Changed` run `20261231_202302_48536_j4wa` **6464=6446/5/12、`[NEW] 0`** vs 427（5 红全 427 旧已知且逐名在 430 表 → 对 430 亦 NEW 0；非 1356 族）；`-Check` run `20261231_203226_8092_zogj` exit 0（ast 6764/0、doc-links 0、process-traces exit 1 report-only 1083 既有）；guards 0 above baseline（294/300、84612/85000）；热命中 RUNS=7 交错：clean 墙钟基→尖 64.5→64.1 / 264.9→264.8 / 164.6→164.3 / 64.1→65.0 / 114.3→114.3（±1ms 不升），hot CPU +3.7~+8.8ms（读进一次判读），off 持平。
- 规则 29（无放宽）：`cache.miss.facts.declined >= 1` → `cache.miss.facts.record >= 1`（依据 cache.cn.md:59、modules-units.cn.md:62）；新增 4 check（坏记录两路一次未命中→下一跑 hit；bad signature 同上；value row 类型不匹配两路 refuse once + 重写后 hit；helpers `cacheRowsOf`/`refusedRun`/`healedRun` 加严），依据 cache.cn.md:59、modules-units.cn.md:68。规则 30：判读从多处收进 `recordProblem` 一处、旧路删净、产出不变（26 计划与 -Changed 对照无 golden 变化）。D-145 无 -Cancel/截断。
- 残余：导入前不可判类型（Other/Native 钩子）跳过该行类型判断；body 路独有失败（trial load/exitType/操作数）仍自愈不进 verdict。**入批十三（seat-1 起）**；`D:\Projects\Camel-wt\cache-verdict-base` 临时检出留着（不删目录，按规则回收）。

## 2027-01-01T23:55+08:00 1449（P193）转 tools-cleanup
- P193（删无人调用代码）从 exec-unify 转 tools-cleanup（1427 交回后接）；exec-unify 交回 1371 后接 1450（body/where）。
## 2027-01-02T01:45+08:00 1427 交回（`e9247338b7`，批二十二候选）；顺带发现泛型规则 nested rewrite 崩溃→1459
- `lane/C-1216-1427-when-vm-pool`@`e9247338b7`（1 笔，树净；底 `35b545f06d`；与上游 `ead0552bbf` 在 `module.cpp` 冲突手解，保留 `WhenCall` = `HeldRule`+`WhenPool`；现尖仅多 docs，merge-tree 干净）。
- 例一证伪/例二不成立如实回（互等死锁/同套自可达无合法写法，环检查先拒；泛型动作规则被 `RuleActionUnsupported` 拒；泛型条件嵌套 rewrite SIGSEGV=另开卡 1459）；旧代码真实存在的是同套条件/动作共用一台 VM 排队——本枝去掉的正是它。
- 落地：`WhenPool`（空闲 ≤8，`take` 锁下取/锁外新造，`put` 锁下放回/满锁外销毁，等池锁 `BlockingWaitScope`）+ `WhenLease`；删 `WhenVM::mutex`/`lockWhenVM`；`WhenCall::vm`→`pool` 五处；池锁不跨用户代码；`compiledRuleSetsOf` static `making`→`Context::libraryTable<CompiledRuleSets>`；`call.graph` 不写图值（`execPlanAtVersion` 自有 `static filling` 锁，已改 1395 注释）。新测 3 例+3 计划条目+3 行 AST（四后端 30s）；R29 0 条；`src/compile` 0 行。
- 读数：换底后四后端定向 18/18（run `20270101_230013_45756_uu11`）；ast-hashes 0 stale；doc-links 0；`-Changed -ChangedBase 35b545f06d` 8445=4751/6/3688，**NEW 1 = `defun::defun.wrap_order`**——底 `35b545f06d` 单跑同红（`FAIL warm…`、`types (decls=0/47)`+pending），属 module-cache 预热期望、**1455 已改（`8dbcd017ff`）**，非本枝；换底前对照 NEW 0；stress 64 轮三套并发 `std::prl` exit 0；guards 0、citations 980/980、traces-commits 0；树净、探针删。→ **批二十二候选**；到点时 base 已变（多 1455 等），按规则 16 rebase 到当时尖重取点名/-Changed。
- 接着接 **1449**（P193，tools 线）：先扫清单交协调者再删。
## 2027-01-02T01:50+08:00 D-0101-80 四：构建机核 host-slots self-test；46ada 安装 retain-promotion
- `8e694e886d` 起已发布版本安装不再被后来未发布的晋级挤掉；待 seat-1：经 camel-remote 在构建机跑 `host-slots.sh self-test` 回一行通过数；46ada71aec 重建安装用 `retain-promotion` 收下留作 develop 对照。
## 2027-01-02T02:08+08:00 D-0101-81/82：快车道没停；exit 11 = DM 新自测写错（共用目录）被正确拦下，`4a79da8955` 修；1427 两例因由（文件:行号）
- D-0101-81：`fsh-dev@8e694e886d`（保留已发布版本安装）23:07 推，快车道 23:19:10 尝试合（run `20270101_231910_11312_b6st`）在 host 段 exit 11、无 plan summary、未推。**D-0101-82 改口**：快车道没停，是 DM 那条新自测写错（与前一条共用目录）被正确拦下；`4a79da8955` 已修，快车道自己重接；合进去那趟自带 host-slots 自测（22 项，多"the published revision's install outlives promotions that published nothing"），过即不必另跑。已撤 seat-2 的 exit 11 排查、告 seat-1 21 项是旧脚本。
- **1427 两例因由（底 `35b545f06d`）**：例一（两 worker 各持一套、A 等 B）——拦住的是**建图值环检查** `src/compile/src/gir/program.cpp:980` 报 `ModuleValueCycle`（`b_rule -> b_rule__rhs -> helper_a -> a_rule -> a_rule__rhs -> helper_b -> b_rule`），动作/条件互指、泛型辅助追到实例都被拒；泛型模板可绕环检查但动作规则不能带类型/`with` 参数（`RuleActionUnsupported`），泛型条件嵌套 rewrite 本 SIGSEGV（1459）。旧锁是 `src/stdlib/rewrite/module.cpp` `WhenVM::mutex`（`std::recursive_mutex` :331）/`lockWhenVM`（:401-402），用于 `callWhen`（:657）/`callAction`（:772）——只把同一套的条件/动作串行化；互等需两套各持一台等对方，合法程序到不了。例二（动作块里 `each` 再应用同套）——同套自可达也被 `program.cpp:980` 拒（`self_rule__rhs -> reads_x -> self_rule -> self_rule__rhs`）；合法近似（`each` 再应用另一套）旧代码不卡：`each` 轮次由 node VM 顺序执行（`src/stdlib/std/nvm/nodevm.cpp:1563 onEach`），旧锁 `recursive_mutex` 同线程可重入。旧代码真实缺陷是同套共用一台 VM 排队（1427 已去）。
## 2027-01-02T02:40+08:00 插件 `tool-version-skew`（D-1202-579）：树里 host-slots.sh 96b5d6c88c7c ≠ 宿主已装 272b6f60a0d8 → 令 seat-1 按尖 install
- 已发工具改动（`8e694e886d`/`4a79da8955` + host-slots 新规则）未装到宿主；已令 seat-1 在 HEAD==`origin/integration` 的席树（现尖 `f54c03620e` 或批二十一落点）跑 `bash internal/tools/host/camel-run.sh install`（WSL 带两环境变量，见 merge-seat.md），再 `camel-run status` + `host-slots.sh self-test`，回一行通过数（应 22 项）报我+DM；时机选批二十一编译前/两批之间。
## 2027-01-02T02:48+08:00 宿主工具已按尖重装：`selftest: 22 checks, 0 failed`（含新条目）
- seat-1 在构建机 tangshan88 的席树 host 检出 `/home/zjwei/camel-work/merge-seat-1`（`HEAD == origin/integration` = `f54c03620e`）跑 `bash internal/tools/host/camel-run.sh install`：`installed f54c03620 (camel-run d404b9f5…, host-slots 96b5d6c8…) at 2027-01-01T15:41:29Z (1 file(s) replaced)`；`camel-run status`：`CAMEL_RUN d404b9f5c9eb`、`installedFrom: f54c03620`；`host-slots.sh self-test`：**`selftest: 22 checks, 0 failed`**，含 `ok the published revision's install outlives promotions that published nothing`。时点 23:41（批二十一 23:40 起编，rename 原子替换、camel-run 字节未变，不撞编的批）。
- 批二十二预检 seat-1 在做（1411+1440 同批模拟；批二十一一落再对落点复检）。
## 2027-01-02T01:53+08:00 D-0102-14 构建机磁盘只读查：camel-work 121G、.slots 66–71G；保留安装 20→2.2G 是 build_room=60 的 make-room 反复删的；promotion 7b6d 仍在
- **只读查（hostname 只报 DM，不落库）**：`~/camel-work` **121G**（`.slots` 4 槽 66–71G：build-0 4.7G/build-1 20G/build-2 24G/build-3 23G；`.readings` 20G/3061 趟；`.tmp` 19G 旧暂存；42 棵检出 ~10G；Camel.git 805M）；`~/.cache` 35G（`ccache-camel` 18G/上限 20G、`huggingface` 16G 非 camel）；`~/retained` 18G。空闲：01:30 最低 56G→01:37 62G→01:43 70G→01:48 69G→01:51 66G（1.8T 盘 97%）。最近 70 分钟写入：**`.slots` 34.7G**、**`retained` 16.2G**（profile 副本 free-recorded 3.7G、merge-seat-1 3.7G、wait-fallback 6.2G）、`ccache-camel` 3.1G、`.readings` 0.9G → 半小时掉 15G 是**我们自己构建涨的**（槽重建+profile 副本+ccache），非别的账号（别的账号总量 646G；01:00 以来仅一处小改动，无 >100M 写入）。01:38 空闲 59→72G 回弹日志无我们删树/回收，不归我们。
- **保留安装 20→2.2G**：`camel-remote.ps1` 构建前守卫 `build_room_gib=${CAMEL_BUILD_FREE_GIB:-60}`；空闲 <60 GiB 执行 `bash "$room_tool" make-room "$HOME" "$((build_room_gib * 1048576))"`（即 `host-slots.sh make-room /home/zjwei 62914560`）；`host-slots.sh make-room` 按"最后被读"从旧到新删**非 promotion** 保留副本、跳过读数持有者、**不碰 promotion**。触发趟：**01:18:28**（批二十四 merge-seat-2：59→60）、**01:30:17**（56→56 `WARNING: under 60 GB free even after letting go` → 旧保留删空）、01:31:58、01:33:21、01:36:00、01:36:09（59→60）、01:37:49/50（59→59）。`try_drop_kept` 不逐条打印→被删者不能点名（当时最久未读的非 promotion 副本）。`retained-clean`（7 天）非本次原因。
- **436 发布安装 `7b6d9a78aa` 仍在**：`~/retained/promotion/7b6d9a78aa0694a58c1100b359204cb20bbbb341`（359M）；同目录 46ada71aec…、8dbcd017ff…；不用补。
- **未 <50G**（最低 56G）；候选清单已报 DM：`.tmp` 19G 旧暂存、`.readings` 20G、`ccache-camel` 18G（清空失命中不建议）、车道检出 ~10G、构建槽 66G（-Clean 一槽 17–24G）、同账号非 camel `huggingface` 16G。**建议（元层，等 DM 裁）**：build_room=60 在只空 66–72G 的盘上等于每趟删保留安装；降到 20–25G、或只在临近 refuse 才动保留副本、或只留最近 N 个；不裁前不动构建机。
- 同期关掉已落地的卡：C-1216-1371/1427/1436（批二十三 `ffcc47ca7b`）、C-1216-1451/1453（批二十四 `cfb035b1f5`）。
## 2027-01-02T02:05+08:00 D-0102-15：阈值 45G + 逐个打印名（fsh-dev `b64429b9b6`）；.tmp 只走 scripts/host-cleanup-list.sh 先列后 -Apply
- **一**：DM 已改 `camel-remote.ps1`+`host-slots.sh`：构建前腾空间线 **60→45 GB**、删哪份安装逐个打印名字（`b64429b9b6` 在 `fsh-dev`；现尖 `4c4117b6f9` 未含）；落 integration 后由合并位/席树装宿主（HEAD==integration 跑 host 工具 install）并确认 45G 生效；装前空闲 ~66–70G，旧 60G 线仍可能删保留副本（promotion 不动）。
- **二**：`.tmp` 旧暂存只走 `scripts/host-cleanup-list.sh`：先列清单发 DM（每项大小、最后修改、所属卡是否已关、里面有没有只此一份的读数），四条都满足（我们的、一天以上没动、卡已关或枝已合、不是唯一一份）且 DM 点头后才 `--apply`；`.readings`、ccache、构建槽、`huggingface` 不动。**发现**：该脚本 cleanup root 为 `/tmp` 与 `$HOME/camel-work/tmp`，而宿主暂存实际在 `$HOME/camel-work/.tmp`（122 项 19G）→ 现脚本对 `.tmp` 一项也清不了；清单已列，等 DM 裁是否改脚本（元层）。
- **三**：工作站为 1465 编一次 Windows 版：等负责人答复，未批不编。
- **四**：1441 修法方向（已转 grad-slow）：实例名带效应实参；名字只由检查器记录身份产出、建图器不拼；查不到被调者效应摘要当场内部错误，不许退成"什么都可能写"；锁到提交后先报 DM+协调者。
- 另：本机 D-0102-14 已复 DM（hostname 只通道）；`.tmp` 候选清单（大小/时间/卡/唯一读数）同轮补报。
## 2027-01-02T02:12+08:00 D-0102-15 二：`.tmp` 只读清单已发 DM（122 项 18.7G；四条全满足 71 项 12.45G）；脚本两个 root 盖不到 `.tmp`，等 DM 裁
- 清单（02:05–02:15 只读，零删除）：`~/camel-work/.tmp` **122 项 18.7G**。四条件（我方、>24h、卡已关或枝已合、无只此一份读数）全满足：**71 项 12.45G**（top：`C-1216-913` 6.05G、`C-1216-1339` 1.07G、`C-1216-759` 702M、`938` 660M、`C-1216-1153` 627M、`C-1216-1128` 550M、`C-1216-959` 420M、`C-1216-968` 392M、`C-1216-1112` 386M、`C-1216-810` 385M、`C-1216-1193` 351M…）。
- 不合格：卡开 8 项 287M（`850`/`518`/`850-exec`/`C-1216-1225`/`1456`/`1459`/`1234`/`1447`）；**唯一读数 4 项 2.1G 不删**（`C-1216-1130` 1/1、`C-1216-1116` 6/6、`C-1216-1455` 24/23、`C-1216-1092` 23/23）；未满一天 12 项；**非卡名 31 项 3.85G**（`c948` 1.66G、`fe2-snap` 671M、`s1-3-syntax` 395M、`node-kind-outside-261` 356M、`c977` 333M、`nks-*`、`fe2-*` 快照、`b17-*` 等）默认不进候选。
- **卡点**：`scripts/host-cleanup-list.sh` 两个 cleanup root 为 `/tmp` 与 `$HOME/camel-work/tmp`（L26-27、L68）；宿主 `.tmp` 不在其中 → 现脚本对每个 `.tmp` 项都拒；**"只走此脚本"目前清不了任何 .tmp 项**，已报 DM 等裁（改脚本认 `.tmp` 或别的走法）。脚本未改前宿主不删任何东西；`.readings`/ccache/槽/`huggingface` 不动。旧盘点（12-31，1336，零删除）`.tmp` 93 项 16.5G 归 pending-confirm。
## 2027-01-02T02:22+08:00 D-0102-19：`--self-test` 88/0；71 项清单已发 DM（`--list` rc0、未 apply）；4 项唯一读数补进 `.readings`
- 宿主自测：`scripts/host-cleanup-list.sh --self-test`（脚本取 `origin/fsh-dev` `5d1b5d48e1` 版，认 `.tmp` run root）：**88 checks, 0 failed**，rc=0。
- 清单：`/home/zjwei/camel-work/cleanup-lists/tmp-71.txt`（71 行 LF）；默认 `--list` rc=0：`71 paths, 12749896 KB; nothing removed`，record 将为 `tmp-71.txt.removed.tsv`；**未跑 `--apply`**（等 DM 与负责人点头）。列前复核：无进程打开/占用（lsof、/proc cwd 均无）；无外部软链指入；71 项内有 4 条软链（`C-1216-1115/install -> /home/zjwei/retained/fn-values-2328760571/latest`、`C-1216-1164/timing-{old,final,new}/blocked/checkpoint -> ../untouched`）；71 项内无 summary.json（无读数）。全表已发 DM。
- **唯一读数归档**（按 run 的 save-point 形态 `mkdir -p .readings/<id>/late; cp -a -n <run log>/. .readings/<id>/late/`，同 `New-CamelSaveReadingsCommand`）：`C-1216-1455` 23 个 run id（第 24 个 `20270101_224212_45624_3nn2` 已在归档）、`C-1216-1092` 23 个、`C-1216-1116` 6 个 `strace-*` 探针目录、`C-1216-1130` 的 `out2`；逐项核大小与文件数相等；宿主余量 66→65G。1130/1116 非 run-log 目录（无 run id），按原名归档；如 DM 要 tar.gz 等形态再改。
- 脚本修正 `5d1b5d48e1` 尚未进 integration（seat-2 等构建槽，本地合 `350479ef844c`）；`b64429b9b6`（45G）已在 `225af3a1c4`。
## 2027-01-02T02:24+08:00 `5d1b5d48e1` 落 integration（`5a40f5a626`）；宿主 02:23 安装 `installedFrom: 5a40f5a62`，45G 生效
- `5d1b5d48e1`（`.tmp` run root 修正）经合并批落 `5a40f5a626`（p1 `68ab256020` + p2 `5d1b5d48e1`；另有 fsh-dev 合批 `8de69581e5`）；`b64429b9b6`（45G）已在链上。
- seat-1 02:23:24 在宿主从 `5a40f5a62` 装：`installed 5a40f5a62 (camel-run d404b9f5c9eb…, host-slots 020ba14f5c3d…（旧 96b5d6c8…）)`；`camel-run status` → `installedFrom: 5a40f5a62`；`host-slots.sh self-test` 22/0；installed host-slots 含 4 处 "let go of" 逐名打印；`camel-remote.ps1` 两处 `CAMEL_BUILD_FREE_GIB:-45`；宿主余量 ~65.6G（>45G）。**45G 阈值与 `.tmp` 根同时生效**。
- `--list` 用的 `.tmp` 版脚本即 `5d1b5d48e1`；`--apply` 未跑。
## 2027-01-02T02:46+08:00 1447 交回（tools-cleanup）；1449（P193）清单已出、批 1–3 默认开删
- **1447 交回**：枝 `lane/C-1216-1447-audit-seven` @ `64eadecbf5`（4 笔：4134c52340 修七项、98525251f5 AST、ad7f048278 ② 四后端、64eadecbf5 重录 vjp.cml AST 行）；27 文件 +495/−73，src 17 文件 +307/−70（净 +237）；树净未推。`-Changed -ChangedBase 4c4117b6f9 -Backends all` run `20270102_022405_47656_40f1`：total 10849 / pass 10790 / fail 9（全 436 红表旧红）/ NEW 0 对 436；第一次 run 唯一 NEW 是 `frontend.ast_record_changed`（vjp.cml 录值过期）→ 只重录该行，第二次 ast-hashes exit 0。新例四后端读数、口径（③ 无红绿/④⑤ 无红例）、⑦ 缓存 grep 两行、红读数在旧底 09f30dd498 的 WIP 树（rebase 后未重测红）、guards 0/traces 0/doc-links 0、merge-tree vs 2eff `1e2a2ecb` rc=0、R29 无既有期望改动、R30 残余、日志在 `D:\Temp\lane-tools-clean\`。进批二十六。
- **1449（P193）清单**：`D:\Temp\lane-tools-clean\list-C-1216-1449.md`（263 行）：全跟踪文本扫得 390 个"只有定义/无调用"，排除 33、待核 4 → 353 函数 + 5 个 JS/测试辅助。批 1 `.cpp` 私有死 helper 6（~89 行）；批 2 头文件未用 inline/访问器 53（~213 行）；批 3 声明+定义 0 调用 112（~776 行，含 3.1 15 个未进注册表的旧算子实现）；批 4 JIT 未用指令 helper：x64_encoder.h 148 + mir_builder.h 34（1274 行）；批 5 JS/测试辅助 5。另"参数"、"死分支/空桩/待核"只报未删。**默认**：开删批 1–3（各一笔提交、各带 build/点名/guards/AST/traces 与 src 净行数）；批 4/5/参数/待核等 DM 裁。已报 DM。## 2027-01-02T06:20+08:00 D-0102-50：C-1216-1484 建卡；misc 槽新建被 16 人上限拒，默认 lane-tools-cleanup 接（1476→437 验证→1484→1483）
- 见 release/history 06:20 节。tools 线 pause 待决策者是否解除（构建机留存 1h 8→26 GB、可用 73→52 GB）。

## 2027-01-02T06:20+08:00 D-0102-50：C-1216-1484 建卡（构建机留存）；misc 槽新建被 16 人上限拒，默认 lane-tools-cleanup 接（1476→437 验证→1484→1483）
- 1484 do：①经 camel-remote 列构建机留存每份安装属哪个尖/哪张卡/谁在用，按四条规矩清旧（同枝旧份、已合/已关枝且无进程/会话在读；留 develop 437、批二十八在用、各车道当前尖；拿不准只列不删）②查一小时 8→26 GB 原因、指出留存脚本哪步没清旧（脚本只读、决策者改）；hostname 只写 ssh 别名、只报总量；.tmp 71 项不动。tools next 置顶 1484。

## 2027-01-02T06:15+08:00 1484 交回（构建机留存 20.24→15.31 GB；增长归因：每活工作树一份 Release + 3 大件）；1483 开工
- **1484（tools-cleanup；只读审计+宿主清理，无提交、树净）**：host `88zjwei`；**retained 20.24 GB → 15.31 GB（−4,929,713,590 B ≈ 4.93 GB）**；键目录 25→24（promotion 3 份）、安装 24→21；根盘可用 58→61 GB（同期 3 个别人构建在写，df 增量含其写入）；`.tmp` 未动（19.08 GB；369 项=123 目录+196 .size，前后字节一致；早先"71 项"为旧列表数）。**删 3 份**：call-record/debug 4.22G（Debug，旧修订 775d5101b6；枝 HEAD 7d4d4fe722 已有新 Release 05:54）、header-stage3/latest 0.42G（1439 旧修订 2974c2acb7；枝 HEAD 83af094b57；run158 用槽标签 installed/header-stage3 不是这份）、wait-fallback/latest.new.1436441 0.30G（12-27 中断 retain 遗留，新 tag 名被两处清理跳过）；均 flock 拿到后删。
- **增长归因（非"同枝每次留一份"：retain 整份替换、每键每 tag 只一份）**：一小时涨 ~18G = **13 份 Release × ~0.42G（每棵活 worktree 各留一份；14 车道+6 基线槽；做完/合入的 worktree 仍在，checkout-gone 不命中）** + **3 份大件 ≈11.8G**（call-record/debug 4.22G、base-0b7acfe158/latest 3.66G、refcount-base/latest 3.95G——后两份是 **RelWithDebInfo 挂在 latest 名下**）。**留存脚本哪步没清旧（只读、未改）**：① `retained-clean` 7 = 7 天 age，不看同 worktree 旧修订；② `instrumented-age` 只认 tag 名 `debug|sanitize-address|sanitize-thread` 且 >1 天 → RelWithDebInfo-under-latest 连 tag 都不匹配；③ 总 cap 默认 40 GiB（21G 未触顶）；④ `*.new.*` 永久跳过（12-27 中断遗留 0.30G 因此留下）。
- **未删待批（~8.6G，拿不准只列不删）**：base-0b7acfe158/latest 3.66G（RelWithDebInfo @ acadb6a35e，detached `camel-sha-acadb6a35e52`，05:17 建、05:38 读；旧 promotion 710 合并基线；已问 grad-slow 是否还要）；prl-584b/latest 0.38G（与 1471 当前尖 a1c66f373f 同树 detached 快照）；fast-lane/latest 0.38G @ 225af3a1c4（旧 fsh-dev 基线）；fn-values-r2/latest 0.38G @ f978ed5fe9（05:55 新提交 detached，1410 在用的树）；4 个空键 + c880-e5ae（<0.2MB）。**必留已留**：promotion 437（2effb42f）+ 旧 2 份 promotion（共 1.12G）、tree @2effb42f、merge-seat-2 @e595a51cbd（=批二十八 Merge 1438 在用）、refcount-base 3.95G（1471 当前尖）及各开卡车道当前尖 12 份（1443/1480/1392/1367/1473/1474/1470/1431/1471/1409/1463 + 1476 尖）。**已合/已关且无读的留存：无**。
- **卡 C-1216-1484 收**（只读审计卡，按现尖收）；tools 线 next 改 1483、去掉暂停行（工具线复工）；**1483 开工**（先修底线：读不回按源码正常编译不报错，含进程内二轮；再查为何读不回；两缺陷 (a)(b) 最小例；形状随记录走、Context 持有）。
## 2027-01-02T06:10+08:00 关卡 C-1216-1484（da402f8fbc）：只读审计+清理：retained 20.24→15.31GB（−4.93GB）、安装 24→21、df 58→61GB、.tmp 未动；增长=每活工作树一份 Release+3 大件（Debug 旧修订/RelWithDebInfo 挂 latest）；脚本：retained-clean 7 天 age、instrumented-age 只认 debug|sanitize-* 且 1 天、40GiB cap 未触顶、*.new.* 永跳过；待批 8.6G 列而不删；详见 tools history 06:15

## 2027-01-02T11:28+08:00 P97 开卡 1513
- P97（D-0102-98 三）→ **1513**（tools）：测试不往安装目录标准库旁写缓存；1493 落点后由 tools-cleanup 接（bind 改 dev/1513/lane/C-1216-1513-test-cache-dir）；判据：整趟快层前后安装目录 __cmc__ 逐字节不变、跑测工具收尾报改动文件名。1449 由 c1b 做（bind 改 1449）。


## 2027-01-02T11:56+08:00 D-0102-105 四件已办：1515/1516 新卡、1465 改面、旧 C++ 求导引擎保留
- **71 项临时**（原清单 `/home/zjwei/camel-work/cleanup-lists/tmp-71.txt`，71 路径 12,749,896 KB）→ **1515**（tools）；**构建机磁盘只读一页** → **1516**（tools，今天交 DM；先不搬）；**1465 编 435（8dbcd017ff）Release 一次** → stream 接；**旧 C++ 求导引擎保留不删、冻结不迁移**。
- 派法：1515/1516 → tools-cleanup（1493 交回后 ① 71 项删 ② 磁盘页 ③ 1513）；`scripts/host-cleanup-list.sh` 归 DM，车道不动；宿主路径与名字不进提交；1515 删前复核无进程在用、项数仍 71，变化项跳过并报，交 `tmp-71.txt.removed.tsv` 与腾出量。

## 2027-01-02T12:16+08:00 D-0102-106 六条与 1515 清单异动
- **后端**：-Plan 点名不写 -Backends 只读 default_backend（fvm）——已核各交回：1493 两跑显式 -Backends nvm,fvm,jit,prl；④-1/④链/1468/1469/1449 均全后端，无补跑。DM 在改 camel-remote（点名无 -Backends 一律四后端），合入前各线显式写 all。
- **1515 异动**：第一步 --list 被 host-cleanup-list.sh 拒——宿主上 /home/zjwei/camel-work/cleanup-lists/tmp-71.txt 与 cleanup-lists 目录都不存在（02:22 那趟确有过 71 路径/12,749,896 KB）；tools-cleanup 扫 \C:\Users\Zhenjie//tmp 找原件与 02:22 run 记录，未删任何东西、不拿别的清单顶替；已报 DM，默认=若记录能逐行还原 71 条则先发 DM 确认再 --apply，否则 DM 重放原清单。**1516** 不受影响，同门口（临时 namedOnly 行+未跟踪 helper、不提交不推、用完还原）。
- **清理口径**（D-0102-106 六）：只删已并进 develop 且无工作树在用的本地枝；1470/1485-closure-precompile/1490/1495 等有工作树的留树留枝；删/跳过清单留档交 DM。

## 2027-01-02T13:01+08:00 关卡 C-1216-1449（b826493f6c）：批三十七之 b 落（b826493f6c）：枝 7220837966（22 文件 +8/−230）删 43 个无人调用的头内访问器/辅助（第 2 批）；-Changed 8839=8757/7/55 NEW 0（7 红皆 440/442 旧表）；guards/AST/traces 绿；moved 0；build 919.2 s（含 ④链 83 文件头搬家）

## 2027-01-02T13:20+08:00 D-0102-117：1515 收尾、1516 补三样、误删两目录结案
- **1515 收尾**：工具/helper 已还原（porcelain 空），清单与 removed 记录留宿主点目录 `.cleanup-1515`（`tmp-71.txt` 2774 B sha 8f62f645…；`tmp-71.txt.removed.tsv` sha 9e47f9bc…；一次 `--apply` 71/71、腾 12,749,896 KB = 13.06 GB）。
- **误删三目录**：`c887-prelude-poison`（12-27 的 895 坏 prelude 缓存证据）工作站 `D:\Temp\c887-prelude-poison\` 本地副本仍在（`outline-prelude.cmc` 441226 B、`merge-seat-2-prelude.cmc` 459977 B，与 module-cache history 尺寸相符）→ 无唯一丢失；`tmp-1361` 是 camel-remote 移除的宿主机 checkout（工作树已不在，1/1 16:39；卡 1361 已落已关，读数在本地日志与 host `.readings`）→ 无唯一丢失、不重跑；`cleanup-lists`（8 K）无读数。
- **1516 补三样（只读）**：① `.slots` 73 GB 十项逐项（构建/测试位、大小、上次用、树/build/out/旧备份各多少、余六项是什么谁在用）；② 本账号非 Camel 家目录 95 GB 与 `.cache` 18 GB 一级目录大小/最近读写/30 天未动——只写 `D:\Temp` 消息直发决策者，不进仓库/卡/提交，不打开、不列文件名；③ `.readings` 17 GB 368 万小文件写完超两天占比+抽五目录试包估量（点目录、量完删）；`.tmp` 三天未动占比。
- **搬迁方向（决策者定）**：只搬不删；先搬写完读数（打包）与三天未动 `.tmp` 到机械盘自有目录；构建位/ccache/Camel.git/检出留固态；正式入口由决策者写进 camel-remote，写好前不搬；公开卡/记录不写宿主账号名、家目录路径、各账号用量。

## 2027-01-02T13:36+08:00 D-0102-126：1513 不跑整趟快层
- **1513 不跑整趟快层**：用**点名计划和子集**定位写者，整层留给晋级（规则 27）。guard 按卡：跑测工具收尾扫安装目录 `__cmc__`、报改动文件名并判红（先空跑再拦截）。

## 2027-01-02T15:48+08:00 D-0102-183：1513 收一收——留两处缓存根（~50 行），删约 700 行多余检查（开 1553，tools-cleanup 1527 后快车道）
- **真正的修法**：backend-differential.mjs、cml-sweep.mjs 两处**给每个程序自己的缓存根**（约 50 行），留着。
- **删**（约 700 行，不换别的检查）：install-cache-guard.mjs、它的两份自测、计划、un-tests.mjs 里前后各读一遍安装目录的那段、docs/test-plans.md 的说明。
- **理由**：缓存键已含源码、导入、格式与编译器指纹，旁边多写一份是对的内容；当初写坏那次是编译器缺陷、已修；已知写入者改掉就够，不值得每次运行多读两遍并养一份检查。
- **往后工具类交回前先问一句**：改接口或改调用处能不能解决；能就不加检查。
- 落地：**C-1216-1553（tools，after 1527）**，tools-cleanup 做完 1527 顺手交，**走快车道**。
## 2027-01-02T16:51+08:00 关卡 C-1216-1513（476ae83404）：1513 已落（476ae83404）；余下删旧路（install-cache-guard 等）归 1553

## 2027-01-02T16:51+08:00 1513 关（476ae83404）；余下删旧路归 1553；合并枝清理 31 条、主检出快进 develop=f2657281e8
- **1513 关**：已落 476ae83404；余下按 1513 收一收（删 install-cache-guard.mjs 及两自测/计划/run-tests.mjs 前后读、docs/test-plans.md 说明；留 backend-differential.mjs/cml-sweep.mjs 每程序缓存根）→ **1553**（tools；tools-cleanup 1527 交回后接，绑 dev/C-1216-1553）。
- **清理**：origin/develop=f2657281e8 后，主检出 D:\Projects\Camel 干净停在 develop → merge --ff-only 到 f2657281e8（3aab→f265）；删已合入 develop 且无工作树占用的本地枝 31 条（23 条首次 + 8 条随快进后再删）；剩余"已合进 develop 却未删"= 0。工作树占用中的枝不动。
- **tools 常驻线**：tools-cleanup 在 1527（defects）收尾（换底、绿跑、-Changed -Backends all、交回），交回即接 1553；期间 tools 线 0/1 是已知的跨线占用。
## 2027-01-02T18:20+08:00 关卡 C-1216-1553（97f420285a）：快车道落 97f420285a：no compile、builds 0；删 install-cache-guard 一族（8 文件 +3/−736，只 test/docs）；moved 9451→9449；-Changed 47=46/0/1、NEW 0；自测既存红 runner.backend_matrix 属元层钉表不归 1553

## 2027-01-02T18:20+08:00 1553 交回并落（`97f420285a`，18:17 快车道 no compile；删 install-cache-guard 一族，8 文件 +3/−736）
- 交回（tools-cleanup）：枝 `7f161f9e58`（单笔，基 `387ac547ea`），8 文件 **+3/−736**，只 `test/`+`docs/` 不进构建；mt 对 `f87b4d7b20` rc0 `7b7c26bb23`；`-Changed` 47 例 46 pass/0 fail/1 skip（`-AllowStaleTool` 因改 `run-tests.mjs`）、NEW 0；checks 9 run/0 failed；guards exit 0；R29 逐条（2 计划条目/2 自测/3 文件 + docs 三处删句旧→新，无放宽）；R30：缓存根只留产出侧（runner `--cache-dir` + 两 sweep 临时根），事后重读的第二处已删、旧路无、逐例无编译/诊断变化；保留 `backend-differential.mjs`/`cml-sweep.mjs` 每程序缓存根 0 改动。
- 落：**`97f420285a`**（18:17；`no compile`、builds 0；p1 `f87b4d7b20` + p2 `7f161f9e58`；祖先 7f161f9e58/f87b4d7b20/8e91f493c7 rc0；diff 8 文件 +3/−736 只 test/+docs/；**moved 9451→9449 −2**：`feat.tools.install_cache_guard/runner.install_cache_verdict_names_the_file`、`tools.selfchecks/selfchecks.install_cache_guard`；total 233.9 s；卡 1553 关）。
- 点名工具自测 18=17/1：`consistency.runner/runner.backend_matrix` **既存红**（`check-cuda-visibility.mjs` examined 58 vs pinned 54；多出 `showcase_c1/c6/d5` small + `onnx_loop_collect.terminal_read`；基 `387ac547ea` 即红、不在 445/446 fast 表、无卡）→ 元层钉表、不归 1553，已报决策者。
## 2027-01-02T18:26+08:00 D-0102-190 ④：`backend_matrix` 不开卡，钉死条数已删（fsh-dev `f14956139e`，快车道）；检查保留
- 决策者：`consistency.runner/runner.backend_matrix` 那条**不开卡**——钉死的条数没有用处，他已删（fsh-dev `f14956139e`，走快车道）；`check-cuda-visibility` 检查本身保留。1553 落点 `97f420285a` 不动。
- 同轮 D-0102-190：850 ③ 先查清"谁多持有一份（哪个槽、哪条路没释放）"再改、不许收尾处统一补释放；`setSlotSlow` 存 view 单独查（写错所有权、不是漏释放）；`-Changed` 阈值 2/3 照做；1519 `fold_keeps_recursion_arm_effect.opt` 的 prl 次序互换**不是抖动**（缺先后边；exec-unify 查哪条边/哪遍丢；主线若有另开 defects 卡优先修、1519 不等；若 1519 带来则先不合）→ architecture history 旧记已改。
## 2027-01-02T18:42+08:00 D-0102-192：开卡 1563（冷数据搬机械盘工具与试跑）派 tools-cleanup；1313 绑 defects 满→排队不 force
- 决策者 D-0102-192：构建机冷数据搬机械盘先做工具+试跑+候选清单，正式搬等他回话；范围 ① `.readings` 已打包、三天以上没动过的读数包 ② `.tmp` 三天以上没动过、属于我们的项；不动构建名额/ccache/`Camel.git`/各检出/在用安装；别的账号与 `camel-work` 以外不碰。做法=扩 `scripts/host-cleanup-list.sh` 加搬动作（或共用校验的姊妹脚本，取代码少的；显式清单不收通配；复制→核散列与项数→换符号链接→删原件；可续跑；逐项记录）；目标在机器本地配置不在仓库、不在/不可写整体拒；`camel-remote` 入口默认只列、显式参数才搬；先核 `.readings`/`.tmp` 读方对符号链接安全；`.tmp` 补"运行结束满三天进清单、清单人确认"；自测 4 项（空清单/目标不可写/散列不符/中断续跑）；最小旧读数包真搬一次、搬后取回+上限清理照常；候选清单只总数与大小、提交不带主机路径/主机名/账号名。
- **1563（tools）开卡**派 tools-cleanup（1553/1527 收口、空闲）；**1313 绑 defects 被 3 名额拒→不 force、排队**（1407/1562 同排队等空位/别的车道空出）；卡在文档枝、批 47 落点后随 docs 批推（`364313836b`；1562 `275b668946`）。
## 2027-01-02T18:46+08:00 D-0102-194：1563 路径与符号链接口径
- 授权车道在 host `/mnt/data3` 下建**一个**我们自己的目录：先看有无我们账号能写的位置（已有我们账号名下目录就在其内建，没有则顶层建、名字带 `camel-work`）；不用 sudo、不改别人权限与属主；写不进停下报决策者。**绝对路径只写机器本地配置（`camel-gate.local.json` 新键），交回/提交/历史不写**。
- 符号链接：**取回要能跟随链接**；**上限计数把搬走的包单列一项**（机械盘占用也要有数，不能看不见）；**会沿链接删目标内容的取回清理（如 `.tmp/camel-reading-fetch` 的 `rm -rf`）先改对再搬**。
- 1313/1407/1562 排队同意，不抢名额；1563 先做工具+自测+候选清单+最小包真搬，**正式搬等决策者回话**；提交不带主机路径/主机名/账号名。
## 2027-01-02T19:28+08:00 1563 交回（tools-cleanup）：冷数据搬盘工具就绪；候选 170 项（~5.64 GiB）、最小包真搬 397 B；正式批量搬等决策者
- 枝 `lane/C-1216-1563-cold-move` @ `742f66450f`（4 笔，基 `88f7d8af06`；未推）。
- 工具：`scripts/host-cleanup-list.sh` `--move --target DIR LIST`（copy→verify sha256+条目数清单→link→remove，copy/mv/link 可续，逐项 `LIST.moved.tsv`；仅显式清单、拒通配/空清单/重叠/大小记录/读数目录/共享 fetch 暂存；目标须绝对、我方、非符号链、可写、在清理/工作根外）；`--candidates [--days N] [--out FILE]`（到龄读数包+到龄未用运行临时项；`--out` 只写清单、打印合计）；`camel-remote.ps1` 加 `-HostCleanupList`（只列）/`-HostCleanupMove`/`-HostCleanupCandidates`，目标取本机 `coldMoveTarget`（示例配置更新，本机有、不入库）；动作独立、与 `-Build/-Plan/-Kind` 同用被拒。
- 读者/清理：fetch 跟链读搬迁包；解包/暂存清理拒符号链 `.tmp`/`camel-reading-fetch`；上限计数把搬迁包单列（不再早返回）、不裁/不打包/不删它们与目标；保留遍历 `-type f/-type d`；sidecar 留链旁；`host-slots.sh` 计入 `cold_MB`（不计读数/临时）；oversight 可选 `cold_MB`、面板"冷存"。
- 自测：`host-cleanup-list --self-test` 174（空清单/不可写目标/散列不符/中断续做 copy·mv·link）；`host-slots.sh self-test` 22；`camel-remote-cleanup.test.ps1 -BashHost` 259；`camel-remote-fetch.test.ps1` 91；`camel-remote-args.test.ps1` 204；全 0 失败；无计划（工具卡）。
- host 实跑：默认只列候选 **170 项**=86 个读数包（~93,207 KB）+84 个到龄运行临时项（~5,824,564 KB），合计 **5,917,683 KB（~5.64 GiB）**；未搬；显式清单写 host cleanup-lists 目录供决策者看；最小旧读数包真搬（397 B、4 条目）：1/1 moved、0 failed、0 残留；源变符号链、sha256 同、`.moved.tsv` MOVED；经 shipped reader fetch `where.txt` 74 B 相同、暂存清、链/目标完整。上限 dry-run：默认 cap 20653 MB→释放 0 目录/0 文件+4 checkout 测试结果（190 MB），另列"1 packed reading, 1 MB 机械盘、不计入上限"；`host-slots usage` `cold_MB=1`、`tmp_MB=3510`、readings 不含它。
- 目标：机械盘既有账户目录下一个 `camel-work` 名目录（无 sudo、权限/属主未动）；绝对路径只在本机配置。合并后在 host `camel-run.sh install` 让 `host-slots.sh` 拾取 `cold_MB`；oversight `measure.js`/`client.js` 由 oversight 侧部署。**正式批量搬等决策者**；探针目录已清；1313/1407/1562 未动。
## 2027-01-02T19:41+08:00 1563 落 `2c3e7657fefd`（快车道，272.1 s）：落点/自测/宿主最小运行/install 全过
- 落点 `2c3e7657fefd` = merge(p1 `68c1761763c5`, p2 `742f66450fde2e`)；4 笔 `cbe22db71c`/`dfb6c29a9b`/`edacd47409`/`742f66450f` 祖先 rc0；diff `68c1..2c3e` = 13 文件 +1347/−54，集合与 `88f7..742f` 一致（无越界）。
- `merge-batch --no-build --atomic --push`（seat-2 树）：`no compile: none of the batch's 13 file(s) is a path the build reads or a script the build runs`；**23 个 self-test 全 exit 0**；traces 5 commits/4 read/1 merge not read/0 with traces；moved-entries 9453→9453；builds 0、pushed yes。
- 宿主最小运行（改 camel-remote/host-slots 必做）：`host run on the merged tree: exit 0, the program ended with 0`（`-Build release -RunCamel test/cases/modules/graph_pass/typed_target.cml`）；`the slot script's own checks on the host: exit 0`（`-NoBuild -Check host-slots`）。
- 宿主 install（19:40）：来源 HEAD=`2c3e7657fefd` clean → `installed 2c3e7657f`（camel-run `d404b9f5…`、host-slots `f8928cb6…`）；`host-slots.sh` 73858→76987 B、`cold_MB` 5 行 ✓；`camel-run status` `installedFrom: 2c3e7657f`（build 0 merge-seat-1 / 1 fn-values-r2 / 2 fn-values；test 1 call-record；loadAtStart 38.94/31.69/35.25）；`camel-run self-test` 5 checks/0 failed（4 ok+1 skip）。
- 卡 1563 关（`2c3e7657fefd`）；正式批量搬等决策者（汇总页 + 单列"仍被某份报告引用的读数包"由车道交）。tools 线改绑 1516（磁盘页）。**profile `profileCasesOf` 修在决策者侧、随 fsh-dev 快车道，不归车道**。
## 2027-01-02T19:42+08:00 关卡 C-1216-1563（2c3e7657fe）：Landed 2c3e7657fefd (fast lane); host install done, cold_MB visible; formal bulk move awaits DM.

## 2027-01-02T20:23+08:00 1563 落点后核对 + 1516 磁盘页 + 1563 汇总页/引用清单（tools-cleanup 交，只读未搬未删）
- **落点后核对（20:22）**：主机已装 `2c3e7657f`（`camel-run status` installedFrom=2c3e7657f）；`host-slots.sh usage`：`retained_MB=23307 readings_MB=20251 slots_old_MB=0 tmp_MB=3510 free_MB=84160 cold_MB=1` —— **`cold_MB=1` 在、readings 不含该包（冷存单列）、`slots_old_MB=0`**；试搬链接/目标 (397 B) 完好。面板 `/oversee/state`：`reading.host.disk` 已含 `"cold":1`（readings 20,249）、`hotLoaded.measure`=`6ced41730e76`、live 目录已同步 `3d09df74e5…`；但 `plugin.pending=true`、`loaded` 仍旧 `2a8d7b9f…` → **“冷存”行要等 oversight 侧重启插件（再刷新页面）才出现；测量侧已就位**（已转决策者）。
- **1563 汇总页** `D:\Temp\lane-tools-clean\C-1216-1563-cold-candidates-summary.md`（主机 `cleanup-lists` 三份清单为准：原扫描 170、受引用 58、可搬 112）：**A 受引用 58 项/63,724 KB（62.2 MiB）单列不搬**；**B 未引用包 28/29,483 KB（28.8 MiB）**；**C 到龄临时项 84/5,824,476 KB（5.55 GiB）**；**可搬 B+C=112/5,853,959 KB（5.58 GiB）**；候选合计 170/5,917,683 KB（5.64 GiB）；可搬清单入口只列核对 `112 paths, 5853959 KB; nothing moved`；试搬 1 包属 A（58 项内），可搬清单不含它。引用口径（盘点时点 `f53c895b11`、1,006 名+归档 2）：86 包命中 58；流水/历史 42 项/45,089 KB（33 项只在流水）、报告 18 项/24,858 KB（9 项只在报告）、协作 3/计划 2/测试·工具自测 2（7 项/6,725 KB）、`docs/` 0 项。**若决策者只把"报告"算引用 → 18 项/24,858 KB，其余 40 项请明示；默认按 58 项不动**。`--candidates` 扫描只按年龄不读引用表（引用过滤落在清单/页；入口看无删除路径、脚本里 `--apply` 仍在）。**正式批量搬等决策者**；建议先搬 84 临时项（5.55 GiB）拿几乎全部空间。**引用过滤做进扫描是后续卡**。
- **71 vs 84 与 `--apply`**：`--apply` **仍存在**（脚本保留的旧显式删除动作，usage+自测 2c 在；1563 未删；`camel-remote` 入口只暴露 list/move/candidates）；**1515 的 71 项 13:20 已用 `--apply` 删完（71/71；腾 12,749,896 KB=13.06 GB；旧清单 sha `8f62f645…`；现主机 0 个存在）**；**当前 84 项与旧 71 交集 0**（19:18 新扫独立集合，不是"71 扩成 84"）；84 项走 `--move`（只搬不删）与 `--apply` 并存。1515 卡文字对历史批次仍准确；是否退掉 `--apply`/改卡等决策者。
- **1516 磁盘一页** `D:\Temp\lane-tools-clean\disk-1516.md`（20:20 重写；只读 `df`/`du`/`find`/`fstab`/`/proc`/`test -w`）：`/`（含 home、/tmp，SSD）1.888 TB/已用 1.697 TB/可用 94.6 GB（95%，20:17；20:22 回落 88.3 GB）；`/mnt/data3`（HDD）11.904/10.183/1.121 TB（91%）；data3 开机按 fstab 挂（非 automount、未设 nofail）；`/home` 与 `/` 同盘；home、`/tmp`、data3 根（777）均可写。归属：根盘我方 home 255.5 + `/tmp` 46.2 = **301.7 GB**，其余账号+系统 ≈1.396 TB（只总数）；data3 我方 7 项 392.9 GB，其余 ≈9.790 TB。**更正上页**：`/tmp` 本账号不是 0.54 GB（上页 400 条截断），实际 **46.2 GB/36,991 条（7 天内 43.8 GB）** —— 最大漏项。其余：`.slots` 73.3→49.7、checkouts 25.1→19.8、`.tmp` 19.1→7.2（1515 删 71 项后）、retained 18.6→24.4、ccache 17.8→18.9、readings 17.0→21.0、home 279.0→255.5 GB。7 天新写 home 内 123.4 GB/3.28M 文件（`.slots` 45.7、retained 24.4、ccache 18.7、checkouts 17.1、readings 9.3、`.tmp` 5.4、其他 1.8、git 1.0）+ `/tmp` 43.8 GB + data3 84.4 GB（12-27/12-30 两范围实验目录，stage2 82.7 GB）。**上限为何没拦住**：`.slots` 49.7 与 `/tmp` 46.2 没有上限（合计 95.9 GB）；readings 20,243/20,480 MiB=**98.8%** 即将触发；ccache 上限随空闲自动升到 40G（现 18.97/40；空闲跌破 80 GiB 回 20G）；retained 全部 <7 天且空闲 >45 GiB → `retained-clean 7` 与 `make-room` 都不触发；`.tmp` 无规则；checkouts 只清死树；旧 home 93.5 GB 多为 10–11 月后未写。建议（未执行）：1563 一批 6.0 GB（等 DM）；`/tmp` 另列清单最多 ~46 GB；旧 home 最多 ~80 GB；已关车道旧 worktree 估 10–15 GB；`.slots`/ccache/retained/活跃 checkouts 留 SSD；data3 留（机械盘还有 1.12 TB 空）。**`/tmp`、旧 home、旧 worktree 不在 1563 扫描/搬运规则内，要动需新卡/新清单；先列清单再等 DM** → 开 **1572**（只读列三份清单）给 tools-cleanup。
- **卡**：1515 关（71/71 已于 13:20 删完）；1516 关（页 20:22 交）；1563 已于落点关。**1572 开**（tools，after 1516；只读清单，不搬不删）。

## 2027-01-02T20:25+08:00 关卡 C-1216-1515（0b3fc7e1df）：71/71 old temp items deleted 13:20 (13.06 GB); current 84-item set is independent; --apply still exists.

## 2027-01-02T20:25+08:00 关卡 C-1216-1516（0b3fc7e1df）：Read-only host disk page delivered 20:22 (disk-1516.md); nothing moved.

## 2027-01-02T20:28+08:00 决策者 D-0102-201（答 1563/1516）：正式搬批准 B+C 112 项 5.58 GiB → 开 1573；1572 扩为 /tmp 先列+来源查因
- **正式搬（1573，开卡）**：批准 **B+C 共 112 项/5.58 GiB**（清单=汇总页核对过的那份）；**先搬 C 的 10 项逐项核对，再搬其余**；执行前每项重查"仍满三天未动、无进程占用"，变了就跳过；**只复制、核对、再撤原件，不直接删**；**A 的 58 项一律不动**（"只算报告"口径不采用：流水里引用的也是出处）。搬完报：实搬项数/字节、跳过项及原因、home 所在盘前后可用空间、从新位置取回一个包是否正常。
- **1572（已开，卡面已改）**：同意、只读。**`/tmp` 是大头（46.2 GB），先列它**：只列我方、满一天、无进程占用的；按一级名字归类，给每类条数/字节/最老最新时间/是什么产生/能不能重新生成；另列"可能是唯一一份读数"的。旧 home 与旧 worktree 随后列。三份都不搬不删，等回话。**止住源头**：查清 46 GB 是哪几个工具留在 `/tmp`、各自为什么没收尾，报上来（清一次不算解决）。
- **`--apply` 保留**（入口不暴露即可，1515 不改）；**插件重启不急**（等下次负责人自己重启时带上）。页里只写总数与我方路径类别，**别写其他账号和主机名**。
- 执行车道：tools-cleanup（同车道顺序：1573 正式搬先，1572 只读清单/来源查因随后；如 /tmp 扫描已开始则先交该段再搬）。

## 2027-01-02T20:55+08:00 1573 中途（C 第一批 10 项 8 成 2 FAIL）：`hc_manifest` 目录比 `%s` → 开 1577；`.size` 旁车少报 → 开 1578；不手工绕过
- **C 第一批 10 项**（4,482,452 KB）：**8 成**（b17-tools、C-1216-1116、c948、D-1229-174、fe2-s3-snap-after、fe2-s3-snap-before、fe2-snap、fe2-t1-snap-before，合计 2,987,008 KB）；**2 FAIL**：`C-1216-1130`（1,090,896 KB）、`s1-3-syntax`（404,548 KB），原因都是 `the copy does not match the source (hash or entry count differs)`；**原件都在原位**（工具删掉不匹配副本、未撤原件）。
- **根因（已定位）**：`hc_manifest` 把目录的 `%s`（目录 inode 大小）也算进"内容清单"，而目录大小在新副本上不可复现（C-1216-1130 `out` 20480→24576、`samp` 40960→49152；s1-3-syntax `test/tools` 16384→12288；其余逐行相同）→ **任何目录只要目录大小源/副本不同，`--move` 就判 FAIL**；单文件读数包不受影响；1563 试搬是单文件、自测未覆盖。
- **裁定（默认，已报 DM）**：不手工绕过/不按"仅文件清单"手核搬；**开 1577**（tools，after 1573）：`hc_manifest` 目录只比类型/名字（不比 `%s`）、文件比大小+散列 + 补目录搬移自测；**1573 继续**搬其余 74 C + 28 B；2 个目录 FAIL 留原件、逐项记原因，**1577 落了再用修好的工具重搬这些目录**（1573 保持开到那时）。**开 1578**（tools，after 1573）：冷存记账——`cold_MB`/`tmp_MB` 信 `.size` 旁车，`.tmp` 项带旧旁车（C-1216-1116 旁车 1,044 KB 实 559,112 KB；c948 8 KB 实 1.70 GB）→ 面板少报：`cold_MB=701`/`tmp_MB=2810`（原 3510）而实搬 8 项约 **2.99 GB（2,916 MiB）**；修=搬时刷新旁车或按实际大小计；核对 usage/面板与 du 一致 + 自测。
- 盘（中途）：`/` 20:32 可用 92.21 GB → 20:53 95.61 GB（C-10 后，构建同时在写）；data3 可用 1,119.63 → 1,111.38 GB（其他账号也在写）。**最终报完整前后数**。
- 执行车道 tools-cleanup：继续 74 C + 28 B → 报实搬/跳过/FAIL 清单与字节 → 1572（/tmp 来源）→ 1577/1578（fast lane，等搬完）。**排序**：1573（搬完）→ 1572（只读 /tmp + 来源）→ 1577（修目录比对）→ 重搬目录 → 1578（记账）。

## 2027-01-02T21:07+08:00 D-0102-203（tools，已回执 taken）：1577 先落；落前含目录项不搬、只搬单文件；1578 批；examples.tsv 选计划顺序 DM 已改 fsh-dev
- ① **1577 先落**（fast lane；只改 host-cleanup 工具脚本+自测，不动构建输入；底 `587961d169`）；**1577 落之前，含目录的项先不搬，只搬单文件包**（免得再记失败）；两个 FAIL 目录 `C-1216-1130`、`s1-3-syntax` 等 1577 落再搬；**不手工绕过**；1573 卡 done 已加注"含目录项待 1577 落再搬"。
- ② **1578 同意**（`.size` 旁车记账：搬时刷新/按实际大小计；du 对 usage/面板）。
- ③ `examples.tsv`/`registry.tsv` 的选计划规则 DM 已改顺序并推 fsh-dev（快车道带进），以后只选 `diag_catalog`、`docs_links`；**1562 那趟整层按参考处理、不追究**；上限仍是"选到 ≥2/3 先停改点名"（"以后不用 `-Changed`"不写进规矩）。
- ④ 顺序：1573 单文件搬完（C 余 74 + B 28 中单文件）→ **1577（先落）** → 重搬 2 FAIL + 其余含目录项 → 1572（只读 /tmp + 来源）→ 1578。
- ⑤ 1565 在 language 线：继续切，切到单个合并报"哪笔、改了什么、每算子多出的时间花在哪"；早期崩溃已修不再追。451 判词/52 落点照常报。

## 2027-01-02T21:15+08:00 1573 中途：单文件 70/70 成；98/112 已软链、14 含目录待 1577；1577 已起（底 `ae00e3d66a15`）
- **1573**：单文件批 **70/70 搬成、0 FAIL**（B 28 包全成 + C 单文件 42）；此前消息到达前已启动的 crest 批搬了 **20 项（13 目录 + 7 单文件）0 FAIL** 后停住（无 `.partial`/`.moving` 残留、未再动含目录项）；C-10 仍 8 成 + 2 FAIL（`C-1216-1130`、`s1-3-syntax`）。现 112 项：**98 已软链、14 含目录待 1577**（两 FAIL + fe2-s3-loop-snap-before、fe2-t1/t2/t3-snap-after、nks-1084、nks-1103、nks-cache-1084、nks-cache-1103、nks-tip、node-kind-outside-261、node-kind-outside-261-evidence、s1-3-files；清单 `cleanup-lists/dirs-wait.all.txt`）。A 58：1 软链 + 57 原件、0 缺失。盘：`/` 20:32 92.21 → 21:13 **94.93 GB**；data3 1119.63 → 1105.73 GB（其他账号也在写）。`host-slots usage` 现 cold_MB=1300 / tmp_MB=2240（旁车账，1578 修；最终按实际 du 报）。
- **1577 已起**：`lane/C-1216-1577-manifest-dir`，底 `ae00e3d66a15`（已 fetch 确认），已 `oversight_bind`（dev/1577）；改 `hc_manifest`（目录比类型/名字、文件比大小+散列）+ 自测；用 `C-1216-1130`、`s1-3-syntax` 实测 `--move`；**落点到达后通知重搬 14 目录 → 1572 → 1578**（1572 扫描段可并行）。

## 2027-01-02T21:40+08:00 关卡 C-1216-1577（628ec9cf99）：落快车道 628ec9cf99（builds 0、total 149.6 s；规则 10 最小运行：--self-test 185/0 + camel-remote 宿主入口 exit 0；diff 2 文件 +70/−16）。

## 2027-01-02T21:40+08:00 1577 落快车道 `628ec9cf99`（21:39）；1573 重搬 14 含目录项；1572 只读扫描
- **1577 落点** `628ec9cf99fa21a1314d75d0de5d18da9bd95cb7` = merge(p1 `98cf5fe3b1` docs, p2 `c53828246397` = 1577 枝 `2cac7780c9`)；**快车道 builds 0、total 149.6 s**；ancestor 全 rc0；diff `98cf5fe3b1..628ec9cf99` = 2 文件 +70/−16（`scripts/host-cleanup-list.sh` +59/−10、`internal/tools/README.md` +7/−4）；moved 9474→9474；guards 全 0；seat 净。**规则 10 最小运行（两半都真跑，合并树 `038c1ddff2`）**：① 合并树版脚本到宿主跑 `bash host-cleanup-list.sh --self-test` → **185 checks, 0 failed, RC=0**；② `camel-remote.ps1 -Path <seat> -HostCleanupCandidates /tmp/…` → `host cold-data entry exit 0`、`candidates: 71 path(s) (57 reading pack(s), 14 run temp item(s)); 2305615 KB; nothing moved; list: written`、`70 item(s) left out`；临时 list/脚本已从宿主删。**1577 关卡**（commit=`628ec9cf99`）。
- **1573 余项**：tools-cleanup 收到落点即用 `dirs-wait.all.txt` 重搬 **14 个目录**（C-1216-1130、s1-3-syntax + 12 个；含两 FAIL）→ 报实搬/字节/跳过/FAIL/前后盘/fetch；**1572** 只读扫描继续（/tmp 清单+来源+老 home+关闭工作树；不搬不删；页只 totals+我们类别；`--apply` 保留）；**1578** 待 1573 完。

## 2027-01-02T22:06+08:00 1573 搬 14 目录进行中（5/14）；1577 落点 hc_manifest 目录内文件不散列 → 开 1585
- **1573**：14 目录已 MOVED 5/14、无 FAIL（4 个各约 12.5k 条目；落点脚本逐文件 sha；预计再 20–30 分钟）；**搬前清单是坏算法生成的**（未散列），已改用 Python 真散列清单做**搬后**内容/条目数/大小核对（cp -a、无 FAIL）；**不宣称按散列校验了搬前/搬后一致**。
- **1577 落点 hc_manifest 缺陷**：`cd "$parent"` 后 `sha256sum -- "$f"` 找不到文件（`$f` 是相对 `$name` 的 `%P`）、stderr 被吞 → `F\t<rel>\t<size>\t` 后 SHA 为空、行粘连；同大小异内容不发觉。宿主同 md5 脚本复现：探针 `F\tg\t6\tF\tsub/f\t6\t`（两 F 粘一行、无 64 位散列）；自测 185 未覆盖"目录内同大小内容不同"；23a–f 只测 inode/名字复用/异内容包。**不是 1577 新引入（base 也有），但 1577 的 done"文件比大小+散列"未满足** → **开卡 C-1216-1585（tools）**：修 `sha256sum -- "$name/$f"`（或 F 循环 `cd "$name"`）+ 两自测（64 位散列在清单；同大小异内容 `hc_signature` 不同、`--move` 应判 FAIL）；改了 `scripts/host-cleanup-list.sh`（host-*）→ 自测后按规则 10 在合并树上经 camel-remote 真跑一次不带计划的最小运行（`-HostCleanupCandidates`）→ 快车道。**排序：1573 搬完（别停、别边跑边改脚本）再开 `lane/C-1216-1585-hc-manifest-hash`**。

## 2027-01-02T22:13+08:00 D-0102-222 六：a5_collatz_plain 基准写错 → 开 C-1216-1588（last_or(初值)）
- **C-1216-1588（tools，do 76/done 44）**：`a5_collatz_plain` 基准写错——`steps(1)` 0 轮 `->last` 空流报错（空流 last 是现行为、不改）；改用 `last_or(初值)`（0 轮给 `(n, 0)` → `steps(1)=0`；`lim=30000` 跑通）。单开快车道小枝（`lane/C-1216-1588-a5-bench`，底 R 或最新），不混 1580 语义；交回报输出与耗时。pack-params 做。**1580 ① 只做 `last`/`last_or`、流上不加 `len`/`is_empty`**。

## 2027-01-02T22:22+08:00 关卡 C-1216-1573（28ce4e02f7）：14 目录搬完：112 项全落位（98 单文件+14 目录）、MOVED=14/FAIL=0/SKIP=0、59,408 条目、2,241,892 KB；搬后真散列 md5 ee1a1b2db1b170da60981e0cdf094f53；A 58 包 1 link+57 regular；cold 112=112 link；fetch 取回正常、探针已清；1577 缺陷注明（搬前清单空散列、不作搬前核对）。

## 2027-01-02T22:22+08:00 关卡 C-1216-1572（28ce4e02f7）：只读三清单页交 DM（/tmp 46.28 GB、旧 home 84.1 GB、worktrees 25.47 GB、仅存一份读数 17 MB、测试泄漏 31.77 GB 中 7 处无 rmSync）；只读、不搬不删；页 D:\Temp\lane-tools-clean\1572-tmp-home-worktrees.md。

## 2027-01-02T22:31+08:00 1585 交回（快车道）；1578 起；1572/1573 已关
- **1585**（tools-cleanup）：枝 `lane/C-1216-1585-hc-manifest-hash` @ `eaeb026c59`（底 R；只 `scripts/host-cleanup-list.sh` +41/−5）：`hc_manifest` 目录 F 循环 `sha256sum -- ""`→`"/"`（cwd 在 parent）；自测 24a–f（目录内 64 hex、同大小异内容 `hc_signature` 不同、`HOST_CLEANUP_LIST_TEST_CORRUPT_SAME_SIZE=1` 下 `--move` rc=1 且不留最终副本）；宿主自测 191/0；规则 10 最小运行 exit 0（host cold-data entry，`57 paths…nothing moved`）；merge-tree rc0。**走快车道、不捆 54**（seat-1 合，落点后关）。
- **1578** 起（`lane/C-1216-1578-size-sidecar`，基 1585 落点）。
- 1572/1573 已以 R `28ce4e02f7` 关；`/tmp`、旧 home、旧工作树**先都不动**（决策者看过只读页，等他问）。

## 2027-01-02T23:00+08:00 关卡 C-1216-1585（59607e6a85）：1585 快车道落 59607e6a85（builds 0；host-cleanup-list.sh 1 文件；规则10 最小运行 57/63723/nothing moved）；1578 已起

## 2027-01-02T23:00+08:00 1585 落 59607e6a85；1578 交回 3a788a685a（等快车道）
- **1585 落**：`59607e6a85` = merge(p1 `ac9b8f2a3a74`, p2 `eaeb026c59`)；builds **0**；total 372.5 s；diff（ac9b8f2a3a..59607e6a85）= 1 文件 +41/−5（`scripts/host-cleanup-list.sh`）；moved 9466→9466；guards 0；规则 10 最小运行在落点树：自测 191 checks/0 failed；`-HostCleanupCandidates` exit 0（57 path(s)/63723 KB/nothing moved/list written/84 left out）；首推因 D: 满（`index.lock` Out of diskspace）失败、未绕钩，D: 回升后重起即过。卡 C-1216-1585 关（commit 59607e6a85）。
- **1578 交回**：`lane/C-1216-1578-size-sidecar` @ **`3a788a685a`**（基 1585 落点 59607e6a85；2 文件 +56/−20：`internal/tools/host-slots.sh`、`internal/tools/README.md`；树净）；`usage` 对 `.readings` 冷存链接、`.tmp` 冷存链接与未搬项一律 du 实测、不读旧 `.size` 旁车；旧 `tmp_MB=1512 cold_MB=2424` vs 新 **`1231 / 5983`**，与 du 完全一致（旧 tmp 多报 281 MiB、cold 少报 3,559 MiB）；`bash host-slots.sh self-test` **23/0**；规则 10 最小运行 exit 0（57 paths/63723 KB/nothing moved/84 left out）；merge-tree rc0 ff（树 9446cfd780）；host install 待落点后由 tools-cleanup 做并核 panel `冷存` 对 du。
- **D-0102-235（tools 两件，等 1578 落点/install 后做）**：① /tmp、旧 home、旧工作树三样各按类别（类别/几项/GB/最近改动/能否再生/谁产生）一条消息，只总数；唯一 17 MB 读数单列先归档读数仓库，其余不动；② 留 /tmp 前五个工具及各自代码行号。
- **D-0102-236/237（盘）**：工作站本地编译全停；清理由本车道统删：批1 `D:\Temp\518\installs` 13,007 MB + 空闲四树 build/out 9,519 MB（prl-584b/tools-buildcheck/closure-cache/agree-red；保留三树 test/results 待定），D: 6.56→28.60 GB；续做 1565、dumps（先存栈文本再删）、旧日志与 7 天前 gate 任务打包、scratch。过 40 GB 报协调者放开本地编译。

## 2027-01-02T23:03+08:00 关卡 C-1216-1578（33e8dd3a75）：1578 快车道落 33e8dd3a75（builds 0；host-slots.sh+README 2 文件 +56/−20；self-test 23/0；规则10 最小运行 57/63723/nothing moved）；host install 由 tools-cleanup 接着做

## 2027-01-02T23:03+08:00 1578 快车道落 33e8dd3a75；453 起（pin R，--publish）
- **1578 落**：`33e8dd3a75e0bb0e63304940f70c9f0fbeccec29`（23:02:37）= merge(p1 `b529122c4394` docs, p2 `d06efa9ad632` = lane/C-1216-1578-size-sidecar @ `3a788a685a`)；builds **0**；total 152.7 s；diff `b529..33e8` = 2 文件 +56/−20（`internal/tools/README.md`、`internal/tools/host-slots.sh`）；moved 9466→9466；guards 0；首推被 docs 新尖拒一次后由工具 re-merge 不重编；规则 10 最小运行在合并树（=9446cfd780）：`host-slots.sh self-test` 宿主 **23 checks/0 failed/RC=0**，`camel-remote -HostCleanupCandidates` exit 0（57 paths/57 packs/0 tmp/63723 KB/nothing moved/84 left out）；卡 C-1216-1578 关（commit 33e8dd3a75）；**host install 由 tools-cleanup 做并核面板 `冷存` 对 du**。
- **453（D-0102-238）**：不等 c1b 测速，seat-2 以 **R `28ce4e02f7`** 起 `promote.mjs start --publish`（基表 451，落点判据 `merge-base --is-ancestor 28ce4e02f7 origin/integration`，发布说明写 **850 已撤出**）；1578 改了工具文件而 pin R 缺它们，按 452b 先例显式 `--allow-stale-tool`（工具版本=R 自身=被测提交的工具，非绕守卫，记录写明）。c1b 仍先量 R 的 L' 三档 + probe-e5 六项再回 850 枝；L' 不平行或任一项比 `71dabcb1dc` 慢 >5% → 立刻令停 453 并报决策者；若已发布照实报、下一批修。
- **D-0102-237 清理**：批 1 已 `518\installs` 13,007 MB + 空闲四树 build/out 9,519 MB → D: 6.56→28.60 GB；续 1565（留报告/数字/命令，删 xperf 原始与二分安装）/dumps（先存栈文本）/旧日志与 7 天前 gate 打包/scratch；D: 现 **35.1 GB**，过 40 GB 报决策者并放开本地编译。`D:\Temp\1565` 归属待 pack-params 确认（p6 不是他的）。

## 2027-01-02T23:09+08:00 D-236/237 清理到 42.25 GB（>40 解禁）；1578 host install 与 self-test 账
- **1578 host install 已做**（23:04:52Z）：从 `33e8dd3a75` 临时净检出（HEAD==origin/integration，dirty 0，装完删临时树）跑 `internal/tools/host/camel-run.sh install` → `installed 33e8dd3a7 (camel-run d404b9f5…, host-slots d9bd194c…)` RC=0；装后 `~/camel-work/bin/host-slots.sh` md5 006d684a2a…；`camel-run status` 正常列槽；`camel-run self-test` **5 checks 0 failed**；`host-slots.sh self-test` **23 checks**，4 跑里 **2 次 0 failed、2 次 1 failed**——唯一失败项 `a writer waits while a reader holds the install, says so, and goes on when the reader ends`（load ~80、多 run 并发时；1578 只改 usage 的 du 测量、未动锁路径）；待低负载连跑 3 次定性：全绿记负载时序 flake、仍红开 tools 卡。
- **`usage` 对 `du`（装后同刻）**：tmp_MB=1231 ↔ du 1,259,948 KB=1,231 MiB（.tmp 非链接项 34）；cold_MB=5983 ↔ du 6,125,784 KB=5,983 MiB；host retained 22923 / readings 20173 / free 91588 MB。旧装 1512/2424 口径偏差已消。
- **D-236/237 清理账**：22:53 6.59 → **42.25 GB**（批1 `518\installs` 12.70 GiB + 空闲四树 build/out 9.3 GiB→28.60；批2 1565 的 xperf/x.csv/tip-*/bisect-* 6,667 MB→35.12；批3 **dumps 7,436 MB**：36/36 `.dmp` 先存崩溃栈（`cdb -z … ".ecxr; kb; q"`，36 份文本 0.26 MB 含异常 c0000005，存 `D:\Temp\dumps-stacks-20270102\`）再删转储→42.25）。未做：旧顶层日志 7.9 GB + 7 天前 gate 任务就地打包（核全后删原件；promotion\tree/在跑任务不动）、scratch 1.74 GB、`mlp-prof\xperf` 查归属、1565 余 110 MB；**D-235 随后**。过 40 GB 已报决策者并广播放开本地编译（照旧：一站最多一棵带编译产物的树、交回清自己 out/build；lane 须知已写）。

## 2027-01-02T23:11+08:00 C-1216-1595 开卡（D-236/237 清理剩余 + D-235）；1578 install 记录见同日上条
- 卡 C-1216-1595（tools）收：D-236/237 剩余清理（旧顶层日志 7.9 GB + 7 天前 gate 任务就地打包核全后删原件；scratch；`mlp-prof\xperf` 归属；1565 余 110 MB）+ D-235 两件（/tmp、旧 home、旧工作树分类总数一条；/tmp 前五工具+行号；17 MB 唯一读数先归档读数仓库）。tools-cleanup 绑定。

## 2027-01-02T23:24+08:00 清理 ⑤⑥ 完成数字（D: 48.44 GB）；C-1216-1595 绑定；D-235 开始
- ⑤旧顶层日志：`D:\Temp` 顶层 mtime < 01-02 00:00 的 27,722 文件 = 8,153,287,900 B（7,775.4 MiB）→ 就地 `D:\Temp\old-top-files-20270102.tar.gz` **992.5 MB**（列出 27,722/27,722 条、字节相等、名字集相等）→ 删原件 27,719 个（3 个仍被占留原件、20 个不可读留原件）；现顶层旧文件剩 23 个/7.32 MB。
- ⑤ gate 7 天前任务 5 个（`20261224-153228-7c814f66`、`20261224-155251-d9dcc65e`、`20261226-081802-44f3e2c5`、`20261226-100828-7b2af036`、`20261226-104810-46b9269a`）逐个就地 tar.gz，文件数 4/8/10/8/10、字节 1,501,381/21,357,851/22,039,981/21,769,520/22,139,768 逐项相等后删原件（压后 ~4.8 MB）；`promotion\tree`、7 天内 451/452 与在跑未动。
- ⑥ scratch：删 2,828 个/1,757.2 MB（本地启动进程已无+宿主无同名 run+>10 分钟），留 21 活 pid+13 新+1 竞态 = 36 个/33.9 MB；1565 `x.etl`+`pub-*.txt` 110.3 MB 删、`v0215-release` 47 MB 留；`D:\Temp\mlp-prof\xperf` 空（0 B）；D: 48.44 GB（22:53 6.59 → 48.44）。
- C-1216-1595 已绑（dev/lane/C-1216-1595-cleanup，树 agree-red）；下一步 D-235（/tmp、旧 home、旧工作树三表分类总数一条；17 MB 唯一读数先归档读数仓库；/tmp 前五工具+行号）；`dumps-stacks-20270102`、`old-top-files-20270102.tar.gz` 保留；host-slots 锁项待低负载 3 连跑。

## 2027-01-02T23:30+08:00 453 发布后记录（develop=28ce4e02f7）
- 453 发布、c1b 无停止线、54 首试被守卫挡后改 3 枝起、1571 转 nvm-residual 等见 release/module-cache/defects history；此处只记 tools 侧：D: 46.27 GB（23:29，清理+54 编译中）。

## 2027-01-02T23:35+08:00 D-235 报告已报（三表+前五工具+3 包归档）；D-242：/tmp 未删任何一类；7 测试收尾由决策者工具改
- **D-235 三表**：`/tmp` 21:21 = 37,082 项/46.28 GB（43.10 GiB）；23:36 复量 = 41,530 项/**52.93 GB（49.30 GiB）**（2 小时 +6.20 GiB）；旧 home = 416 顶层项/84.10 GB（78.4 GiB，35–92 天前）；已关车道工作树 = 4 棵/3.93 GB（今日 09:17–18:13，可重建）。唯一读数 3 包 17,064 KB（16.66 MiB）已先归档读数仓库（`.readings/<run>/late/` 展开、逐包核名字/数/字节一致；原件仍在 /tmp）。
- **前五工具（23:36 du；行号 integration 4c58b10906）**：① `module-cache-graph-compare-*` 906 目录/20.27 GiB `test/tools/module-cache-graph-compare.test.mjs:291` 无 `rmSync`；② `camel-static-link-*` 6/3.20 GiB `test/cases/modules/static_link/link_map_readings.mjs:343` 清理只在 `process.on('exit')`；③ `module-cache-rule-instances-*` 897/2.83 GiB `:45`；④ `module-cache-rule-declarations-*` 859/1.36 GiB `:54`；⑤ `module-cache-capture-shape-*` 880/1.32 GiB `:51`；7 个 module-cache 测试共约 28.4 GiB（另 definition-expansion/output-closure/rule-identifiers）；`camel-phases-*` 4.25 MB `compiler_load_is_timed_once.mjs:42`；`camel-doc-lib-*` 84 MB `stdlib-reference.mjs:1880`。
- **D-242**：`/tmp` 删除全停；**已删 = 0 类/0 目录/0 GB**（只写本地脚本 `D:\Temp\lane-tools-clean\work-236\host_clean_tmp_leaks.py`，未执行；主机复量七类 906/897/859/880/853/872/562、static-link 6、phases 403、doc-lib 3 与删前一致；无 `.cleanup-1595`）；**7 个测试收尾卡不开、不做**（决策者工具里改 TMPDIR/整清，改好推上后装一次）；旧 home 不动；4 棵已关树中 `agree-red` 是 1595 工作树不算已关 → 核其余 3 棵 + `f94b-build` 保留；D: 已批名单继续。先前删的 2,828 个/1,757 MB 是工作站 `D:\Temp\camel-remote-*` scratch（D-236/237 ④），非主机 `/tmp`。
- **D: 49.13 GB**（23:36）；`dumps-stacks-20270102`、`old-top-files-20270102.tar.gz` 保留；`host-slots` 自测锁项待低负载 3 连跑。

## 2027-01-03T00:22+08:00 D-243 以 fsh-dev ace3f6f057 跑；/tmp 0 删；2 棵已关树核净后删；1588 快车道待落

- **D-243**：`c07cc9f852` 里没有 `test_temp_dir`（合的是 fsh 批 `9e2d0f82bf3f`），新规则与 `selfchecks.test_temp_dir` 仍在 **fsh-dev `ace3f6f057`**；D-243 的 selfchecks/7 module-cache/static-link 用 fsh-dev 尖跑（`-Clean` 状态）：`selfchecks.test_temp_dir` PASS 6.12 s (1/1)、static-link PASS 20.45 s；跑前 8 类计数 907/898/860/881/854/873/563/7 → selfchecks 后 6（第 7 个是别的运行瞬时目录，已消失）；最终跑后计数与 7 例各自红/绿待交回。**`/tmp` 0 删除**（D-242 冻结，全部类）；名单 4,760 目录/25.699 GiB 只报数；`0966` 待决策者日后合进 integration 再补一趟。
- **已关树清理**：核净后删 `base-0b7acfe158`（1449）与 `free-recorded`（1470）两棵（先树后枝，清单记录）；**`closure-cache` 已被 1580 重新占用（`e0196a9039`）、`agree-red` 保留，不删**。
- **1588 快车道**：`35c5c3845a`（2 文件 2/2 + AST 1/1；R 本地 Release 三次 4.74/4.696/4.655 s、stdout 2864311），seat-1 落 54 后即合（tests-only、不编）；落点 sha 出来再告 pack-params 换底。

## 2027-01-03T00:42+08:00 D-243 完；D: 保持；fsh-dev 快车道（0966）换尖重试

- **D-243 完**：7 module-cache 全 PASS（`definition_expansion` 首红仅因临时检出缺 `build/test-modules`，补后 PASS 540 ms，测试未改）、static-link PASS 19.49 s；批前 907/898/860/881/854/873/563/7 → 批后 908/899/861/882/855/874/564/6（+1 每类由另一条 `call-record --changed` 旧 runner 并发所致，不属这 8 跑）；**`/tmp` 0 删除**；两棵已关树删（`base-0b7acfe158` 912 MiB、D 下 `free-recorded` 831 MiB）；名单 4,760/25.699 GiB 只报数；host-slots 23/0 ×3；`D:\Projects\Camel-wt\free-recorded` 7.46 GB 与 PID 11460/34052 按 DM 指示留着不动。
- **D-243 与 0966**：D-243 验的 `fsh-dev ace3f6f057` 内容与将并入的 `0966` 相同（running on Windows 空操作）；DM 已说运行器收尾算验过，**不再为落点重跑**。`/tmp` 仍 0 删。
- **fsh-dev 快车道**：DM 宽 cap 自测到 6 s（`5a941bcd99`）后重跑；与 1588/454 记录落点让尖中；落成后告知 seat-1（55 底=1588 落点，不必含它）。
