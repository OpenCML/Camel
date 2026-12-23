# 2026-12-23 协调者报点（04:00 落笔；10:00、14:00 续写）

上一页是 12-22 的 `2026-12-22-coordinator.cn.md`（到 105m/105n 发车）。本页覆盖 12-23 04:00 之后到 14:00；04:00–12:15 的逐条细账见 `internal/work/release-0-3-0/history.md` 的 12-23 各条。

## 一、位置（14:10）

```
develop        `ec26b117a0`（333 发布后未再前进；比 integration 落后 158 笔）
integration    `2ac607a7e9`（docs 批 43 落点）
334            未起（等 C-478 进 integration 再起；D-1223-81、D-1223-86 四）
fsh-dev        `1732c6ec30`（比 int 多 7 笔：判断一次工具+无 cmake 工具副本 `027e9edf28`、`c872702159`、`0f046fffe1`、`2b471f862d`、`1732c6ec30` + 两次 merge；fast lane 判 `needs-build` 没落，整枝合交合并批）
105x           `970237e36a`（12:17；480 第一刀 + 482 `overload-select-delete` 第一刀）
docs 批 39–43 `9f94a74a01`、`3445ff107b`、`cc957075d2`、`4de74b9d30`、`2ac607a7e9`
快车道          watcher PID 55404（11:18 起，活着）；docs 39–43 与其间 fsh 落点均由它落
DSH             PID 29584（12-21 起）；**14:01 负责人重启**（D-1223-89，新插件 46a0f28cce 装载；本会话 14:10:39 认领通道）
```

## 二、04:00–10:00 报点

- **合并批**：105n `4260ff8dbe`（04:34）→ 105o–105v 逐批落（落点见 `git log --first-parent origin/integration` 与各批日志）→ **105w `c7028ae638`**（p1 `fa77620925`、p2 `434197a694`；批尖 `27a473e54b` = C-442 `5e3e2ccf52` + C-198 S3 `89a7662d43` + C-476 `81f1d7c455`；合并 3、skipped 0、builds 1 = 1002.0 s、total 1494.7 s；覆盖表冲突在 integration 侧重解 + 重生成；到达不重编）；`merge-base --is-ancestor` 验 27a473e54b、5e3e2ccf52、89a7662d43、81f1d7c455 均 rc=0。seat-1 自检 run 78/0/0、build-floor 7/0、args 175/0、push-retry 22/0、staging 18/0、cleanup 105/0。
- **fsh-dev**：`fa77620925`（`1e6e80095b`）；`9f94a74a01`（`baa47c0eb8` 合并 + `87421d9d46` “Read the branches of a batch merge, and close two cards that landed” + 2 量具 `camel-oversight/lines.js`、`oversight-lines.test.mjs`）。
- **快车道首例**：docs `docs-push-1223-39` 落 `9f94a74a01`（12:00）。
- **决策与回执**：D-1223-78/80 回执；D-1223-81（重启确认，7 车道停车树留着）；D-1223-82（S4 三问裁定）；D-1223-83（S3 抽查记账：`tableForGraph`/`tableForEntry` 归零进 S5/S6 判据、设计页同改、S4 不得新增调用处；C-442 抽查收；S4 count 期望按新前提重推）；C-479 收尾（并行 map 项删、可变对象项列句）；插件同步到 `9f94a74a01`、`46a0f28cce`。

## 三、10:00 报点（10:00–12:15）

- **105x**：r1（`--push`，base `c7028ae638`）build 198.5 s 成功，宿主生成物步被 stale-tool 拒（到达含量具，**零推送**；新机制“跑一半拿此刻集成的工具比”缺陷，D-1223-84 认，DM 改开批判一次）；seat-2 从 `46a0f28cce` 重起 r2（480/482），12:17 落 **`970237e36a`**（p1 `cc957075d2`、p2 `64b1f6b3435f`；merged 2 = `480@20b8fe4816`、`482@c5e990d2d4`；skipped 0；build 100.3 s、total 578.7 s；6 笔 docs 到达未重编）；r2 推时尖已到 `cc957`，工具自动重并后落。
- **docs 批**：40 删并行 map 项 `3445ff107b`；41 删可变对象项（CN+EN）`cc957075d2`；42 `release-0-3-0` branches 补三条 `4de74b9d30`；43 history 12:15 追记 `2ac607a7e9`。
- **C-463 真计划**（`20261223_115149_39060_7m6n`，`-NoBuild`，dirty 6）：11/12 PASS；唯一 FAIL `mixed_loop` 输出 `(12.0,0.0)`/`(18.0,0.0)` 是旧基/T_u 同值、332/333 红表已有的语义红；counts premature=0；余 7 处 open/stated = kind=3 ArrayData @ `elementwise.cpp:704 createTensor` → C-450/C-464。
- **重启**：7 车道停车（D-1223-81）；12:02 报“就绪”（插件同步 `9f94a74a01`，后按尖再同步 `46a0f28cce`）；12:02 时负责人未重启；**14:01 负责人重启 DSH**（D-1223-89；新插件 `46a0f28cce` 含绑定与派工检查，试运行只提示不拒绝）。
- **工具缓存 bug**（报 DM）：`camel-tools/<hash>` 副本缺 `cmake/components.json` → `scripts/common.js` ENOENT `could not read BUILD_INFO_ROOTS`；l车间手补两份缓存；D-1223-86 修。
- **12:27 许**：各车道会话/后台子代理成批失败（`Background subagent … failed before it finished` 多条），本地 waiter 全断；远端 run 继续；13:00–14:00 协调者会话停滞；14:00 恢复。

## 四、14:00 报点（12:15–14:00）

- **恢复**：14:00 落笔时 DSH 仍未重启（PID 29584；14:01 重启见第五节），fast-lane watcher 活着；fsh-dev 7 笔未合（fast lane 判 `needs-build`）→ **整枝交 seat-2 编译批**（同批带 `lane/C-1216-450-v6c-tiles-memory` @ `ca88f2074c`，已等 12 h 的合并滞后；含 `camel-remote`/槽位改动按规则 10 推前跑一次最小运行）；`lane/C-1216-479-ref-sections` @ `ca6ed9afb8` 交 seat-1 文档/工具批（0 builds）。
- **车道恢复**（先报 status/原日志，不重做）：lane-fmt（C-483 @ `536ac757b7`；D-1223-85：清单 7.4 各形最小错误程序对照 + 让检查器捕获检查走到、不恢复旧报点，全对才进批）；lane-kernel-tidy（C-482 第二刀：`c50bb50109` resolver 完整 Resolution 已提交；builder 改读/删旧判定在写）；lane-stream-s3-fuse（base count：base 156 pass/52 fail/1 skip、crash 40、timeout 2；本枝 157/51/1、crash 39；新测试两边同 SIGABRT、`comprehension.values` 两边同红；3 名本枝红/base 绿、4 名反向 → 判 count 线易变，批准 3 名定向重跑；C-478 换底 `d03dc7d144`，补 changed/AST 后交回）；lane-nvm-residual（runFix3 `20261223_115317_51560_1xjp`：pass 887/fail 41/skip 615/crash 0；新红 5 全 S2 的锅：A 3 个 tiles 图编码 null-ref、B `modules.resources core` 夹具无 program、C `mm.writings rules.from_functions` 期望 800→920（规则 29）；修后 19 计划 + changed 复跑）；lane-graph-fuse（ASan run `20261223_121232_12712_s6co`：0 个 ASan ERROR，UAF 消；②(a) `7b73904e38` 换底 `8035e4523d`；changed 在跑；②(b) 单列）；lane-frontend-typing（C-462(b) `bc6471ceba` 仍旧基 → 换底 `2ac607a7e9` + changed 重跑；`4ush` 未跑起来）；lane-prl-each（S4 prep 按 D-1223-87 改：常量池起沿现有引用走、减内部引用、剩者外部；三用例；等 S2）；lane-moved-witness（479(b) 交回 `ca6ed9afb8`）。
- **卡**：开 **C-1216-485**（mixed_loop 梯度读错值：最小程序 `test/cases/compile/transforms/mixed_loop_answer_gradient.cml`，该 `(12.0,12.0)`/`(18.0,9.0)`，现 `(12.0,0.0)`/`(18.0,0.0)`；D-1223-86 二），卡表补两行 `loop_gradient.mixed_loop_answer_gradient.fvm/.nvm → C-1216-485`。
- **internal**：tracked 300（到顶；D-1223-86 三：新枝不加 internal 文件）。**追记**：本页加后 301，快车道批 docs-44 被 `check-internal-files 301, over the cap 300 by 1` 拒（原子整批未落、零推送）；按“要加先删一个过时的”删已归档的 `internal/reports/2026-12-22-v7-989-reconcile.cn.md`（Camel-Archive 同路径已有）补回 300，重生成索引。
- **回执**：D-1223-85、D-1223-86、D-1223-87 已 taken（文本迟到、14:0x 补）；通道另显示 D-1223-88 未回执，正文尚未收到。

## 五、14:01–14:30 追记（重启后）

- **回执**：D-1223-88 done；D-1223-89、D-1223-90、D-1223-91 taken。14:10:39 认领通道，14:10:39 起生效（session `session-b8244b2f-ca85-4ed5-be6e-676e7c1b69a0`）。
- **绑定 11 条**（原文已汇一条报 DM）：seat-1 `bound 1090f779… to merge (lane/C-1216-479-ref-sections)`；seat-2 `bound 54fde7d4… to merge (merge-seat-2)`；dev：frontend-typing→C-1216-462（原绑 C-470，照实改绑）、moved-witness→C-1216-479、lane-fmt→C-1216-321（原绑 C-484，被插件点出后改绑）、kernel-tidy→C-1216-482、graph-fuse→C-1216-463、stream-s3-fuse→C-1216-478、nvm-residual→C-1216-198、prl-each→C-1216-198（S4 枝未开时首绑被拒原文 `a dev slot needs the lane (its branch)`；建 `lane/C-1216-198-s4-graph-refs` 后绑上，未填旧枝名）。
- **105y 落 `03cf998b58`**（14:14；p1 `21ec3da2b3` = `2ac607a7e9` + pin `ca6ed9afb8`，p2 `48486ad155` regen；`is-ancestor ca6ed9afb8` rc=0；10 文件 +11/−11：枝 8 文件 + `ast_hashes` 1 行重录（`whole_extrema_tie_grad` `fc6850555e23e978`→`11fc5c7118ede231`）+ `coverage-table` 1 行；`camel-pass-scan.test.mjs` 19/19；`-NoBuild` 守卫多编一趟 build-0 `43800-20261223140858` 197.8 s，工具按 DM 不改）。
- **fsh-dev 批**：r1 `bf6a44bd44`（p1 `2ac607a7e9`、p2 `1732c6ec30`）build 过 107.2 s，宿主生成物步被 stale-tool 拒（到达 `03cf` 含 `scripts/camel-pass-scan.mjs` 与 `.cml`，零推送）；r2 14:16 从 `03cf998b58` 起，落定待报。**C-450** 四问后 skipped（`tensor.cpp` 真源冲突 + 卡面 06:59 不验收不进批；C-471/C-464 归 lane-loop-delivery 待做；要回来须换底重跑）。
- **S2**：存档 `87d7a166a7`（dirty 4）；**+120 归属**：不是多写，是预留大小 `planGraphArenaLayout` 按同一 ref 表长 R 计费，按值项 8 B（`GCGraph*`）对旧 4 B（`GraphId`），`rules_int.cml` 30 个顶层 func 在 declared 口径进表、R=30 → 30×4=120（publishes 552 不变）；改 `writings.plan.toml` `rules.from_functions` 800→920、`.debug` 816→936 与两条 desc 的 R 推导（旧 0/26→1/30），规则 29 单列；默认已报 DM。
- **C-478 count 归因**：三名定向重跑仍红（`fault_stops_rounds_above` SEGV、`race.over_map` SEGV、`find_around_a_round_that_repeats` timeout）；两边同 SIGABRT 的是新测试 `each.atomic_round_finishes_region`；断行 `free_list.h(100) FreeListAllocator::alloc`（`Unaligned free block`），栈 `alloc ← String::fromAt ← makeErrorInfoAt ← makeErrorAt ← faultToExitError ← faultToExitResult ← runFaultBoundaryNested ← callBorrowed ← callHosted ← PrlSchedPass::apply`；根因在更早计数回收 → 归既有卡 **C-1216-463**（C-471 已并卡先例），不另开、不在 C-478 修；C-478 按 default 读数进批、落地直起 334。
- **S4（D-1223-91）**：候选＝常量池可达值 ∪ 堆里所有活函数值；内部引用仍只从池可达值与池本身减；活值枚举抽 `reportCountMismatchesUnlocked` 已有走法两处共用（先核 count 下走全：elder+large 覆盖静态值与大对象）；`keepfn` 期望不变，另加“函数值在数组、数组只由外面拿着→图与表要在”一例（count 主例用非根裸计数持有）；Program 两张索引由 Program 追踪（与 `byId_` 同性质，S5 末一起删），Function 追自己的表、补 EnvTable/EnvTableSet 遍历。prep 成 `D:\Temp\c198-s4-prep.md`（297 行），等 S2 clean 后换底开写。
- **车道**：kernel-tidy 存档 `bc03bd5cc4`、换底 `1281d516a4`（重拍 03cf before）；frontend-typing 换底 `823119c387`（17 文件 +291/−18）changed 在跑；graph-fuse changed 在跑；lane-fmt 换底 `8d828ce28f`、五形对照开始（5f0g 在 3445 上 full pass 9378/171/85，capture_forms 14/14）；moved-witness 待补两处缩写行号；nvm runFix4 等槽。

## 六、下一段

- fsh-dev r2 落定（p1/p2/`is-ancestor 1732c6ec30`/sha）→ 构建机 `camel-run.sh install` → `host-slots.sh self-test`，报 hostname；docs 45 快车道收。
- C-478 读数齐 → 进批 → 落 → **起 334**（`promote.mjs start --publish`，先验 C-478 pin）。
- S2 修 A/B/C → runFix4 → 19 计划 + changed → 交回 → S4 换底开写。
- C-463 ②(a) changed 逐名 → 交回；②(b) 与引用计数线续。
- C-482 第二刀读数；C-462(b)；C-321/C-483 五形；C-479(b) 两处行号。
- 文档批 45（归并本页修正、删已归档的 V7 989 页、history 14:30 追记）：已推 docs-push-1223-45。
## 七、15:50 追记（105z、334、下一批候选）

- **105z 落** `a891a4851e74485ab3d0091026bc18079424fdbc`：C-478 `d03dc7d144` + C-462(b) `823119c387` + C-463 `30221714ba`；build 885.1 s、total 1246.2 s、无车道拿掉；26 files +1400/−883；AST 9043→9050；guards 300/300、83243/85000 基线；三 pin `is-ancestor` rc=0（已复核）。**334 晋级 15:49:02 起**（seat-1，job `20261223-074902-a891a485`，尖 `a891a4851e`，对 333 红表，`--publish`）。
- **C-448 已收**；**C-486 已收**；**C-463 只收 ②(a)、卡不关**（②(b) NVM tail 与 C-478 4 名 + C-450 8 名 exit→signal 仍余）；**C-478 关掉**（三名底上红归 C-463）。
- **下一批候选**：C-450 `322541cf51` + C-321/C-483 `30264cead9`（均已判进批）+ C-449（换底 `a891a4851e` 重跑四计划判 110 行去留）+ C-482（四处改在写，changed 重跑）+ S2（修好两模式绿+changed 无新红即进）。
- **C-468** 形状 A 裁定（D-1223-98/101）：pure 17/console 23/exec 6/gc 11/onnx 1；删两处默认；`uses f` 走 `evaluation.cn.md:175`（`functionOperand` 留 C++、两边比较；声明唯一来源只给遍入口）；`uses var f`/`uses f,g` 写要报诊断；类型层精确化读点进新卡 C-1216-487；开工。
- **S2**：本枝引入（尖两模式绿）；实测无人对未建图问事实——bind 时未建副本以 identity 进 Store line、收尾 successor 交给未建块；修法按其边界（修入册点，不跳 teardown；加未建块问事实检查，跑 opt/trans 报数）。
- **C-321**：`capture_forms` 22/22 + `parse.frontend` 8/8；五形 8 例全报对；死体核查=无死体；整层 fast 误起一趟只记一笔。**C-484** 开枝绑 lane-fmt；**C-466/C-467** 定位中；**C-449** 换底重跑中。

### 下一段

- 334 读数（对 333 红表）/ 闸门 / 发布（develop 尖、tag、record）。
- 下一批起（C-450 + C-321/C-483 + 视读数 C-449/C-482/S2）。
- C-468 写声明/builder（两处默认删净、记录/类型一处出、`uses f`）；C-482 四处改交回；C-484 带 `with` 例；C-466/467 定位；S2 修（两模式+changed）。
