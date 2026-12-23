# 测试用例整体筛查：六类清单（命令式写法、钉实现细节、钉已取代语义、不可能红、desc 不符、重复）

## 2026-12-16T16:00+08:00 协调者：阶段

立项，当前阶段：讨论。

## 2026-12-16T16:17+08:00 协调者：安排

- `D-1216-29`：负责人同意测试用例整体筛查（作为 0.3.0 清遗留的一项）。**先只读、零构建，先交清单给决策者审，审过再分批改**。范围：`test/cases`（4904 个 `.cml`）、`benchmarks`（239）、`src/stdlib` 与 `docs` 里的示例。
- 六类各一份清单（数量、清单、5 个代表例子的 文件:行、建议处置）：① 命令式写法（计数器+`while` 走有限空间、按下标走数组、循环体里改外面的 `var`；处置 = 改成真实空间上的 `for`/`fold`/`each`）；② 钉实现细节不钉语义（常量序号、GIR 节点个数、`origin`、计划顺序、调度轮次一类）；③ 钉已取代的语义（循环值是末态、旧 thunk、`yield`、旧步进协议、旧 `find`/`race` 写法）；④ 不可能红的（判据在设计上恒成立，或接受集合含它声称要拒的值）；⑤ `desc` 与实际检查不符；⑥ 重复或几乎重复的程序。
- 与 `loop-stream-delivery`（1412）分工：值被丢弃的 152 处 `while` 归 1412，本筛查不碰、只在清单里标“归 1412”。`benchmarks/cc/paper-data` 照样筛，清单里标“CC 读数来源”。交回只要清单与总数，不改文件。
- 派 `lane-misc`（`task-36`，树 `base-1438`，枝 `docsgen/test-corpus-audit`，基 = 当前 integration 尖，**零构建**）；清单报告落 `internal/reports/2026-12-16-test-corpus-audit.cn.md`（后归档至 `Camel-Archive` `internal/reports/2026-12-16-test-corpus-audit.cn.md`），随文档批进 integration 给决策者审。审过后的修改另派、分批。

## 2026-12-16T17:10+08:00 协调者：安排

- **审计报告已过审**（`D-1216-35`），按五批改，每批一条车道、点名受影响计划跑、交回附前后读数：
  - **批 A（先做，③ 语义）**：旧 `find/race` 57 处代码（30 文件）+ 43 条计划条目（comprehension 41、compile/atomic 1、format/core 1）改现行写法（`->first`、`each arrived for …` 等，以 `docs/design/release/reference` 为准）；旧 loop/step 10 条待核逐条判；docs 冲突 5 处走文档批。**已开**：`lane-misc`，槽 `lane-cmc-readback`，枝 `lane/test-corpus-audit-a-find-race` @ `e61f9a43f8`，task-43。
  - **批 B（先做，⑤/④）**：desc 不符 10 条——desc 对就改断言、断言对就改 desc；Release 条件跳过的 desc 写明跳过；④ 那 32 条 Release 跳过统计断言并进本批判。**已开**：`lane-oper-guard`，槽 `libcamel-s2`，枝 `lane/test-corpus-audit-b-desc` @ `e61f9a43f8`，task-44。
  - **批 C（② 实现细节 102）**、**批 D（⑥ 重复）**：待派（A/B 落定后或空位）。
  - **批 E（① 316 处有限且值被用的 while）**：排 `loop-stream-delivery` 批 1–3 之后做；改成真实空间上的 `for`/`fold`/`each`；被测对象就是 loop 形状的豁免，收敛加上限的留 `while`。
  - **CC `paper-data` 下的照改**，改了的在读数记录里注明“源已改、旧读数不可直接比”。

## 2026-12-16T17:25+08:00 协调者：批 A 只读交回（等 S3）

- `lane-misc` 完成 task-43 只读部分（0 修改、未构建）：全文 `D:\Temp\corpus-audit\task-43-a-readonly-handback.md`。57 处/30 文件映射（当前实际行号）；43 条目/3 计划仍对得上；旧 loop 3 条确认、2 处 `static_loop` 待语言 owner、step 3 改 2 撤回；docs 5 处旧代码块 + 漏项（`release/evaluation/concurrency.cn.md:89`、`release/principles.cn.md:70,193-195`、`release/repetition/*`、`release/internals/prl.cn.md:67`、`release/graph-model/model.cn.md:112`、`release/principles.cn.md:68,174,175,218` 等；语言 `02`/`08` 由 `check-grammar` 生成不能手改）；R1 `race_non_null_arm_wins` 无 1:1 等价（退役重写或最小条件改+改名，待裁）；R2 `race_reports_the_fault_before_the_winner_not_the_lowest_round` 需 S3 实测 840 轮/块结构；本批不改名（无 moved-entries 新增）；歧义句 `loops.effects` 归批 B；`showcase/s1-stream-fib/fib.cml:18` yield 未动点名。
- **阻塞**：`each arrived`/`->first`/`first`/`first_of`/`EachJoin::Arrived` 属 S3 未落（`D-1216-36` ②，`lane-stream-s3-fuse`，先清单）；批 A 迁移等 S3 落尖后另派（落时保留 loop-stream-delivery 批 2 的 len/loop 迁移；它先落）。`lane-misc` 转 ⑤。

## 2026-12-16T17:50+08:00 协调者：批 B 落地、批 C/D 与批 A 现状

- **批 B（task-44）落地**：`94a03e8cd0` → `e27c8db28d`（lane merge `070aca5438` 第二父 `9dbf91e1c7` → 生成提交 `8b99c1d1cc` → tip merge `e27c8db28d`）；纯测试批（12 个 `test/plans/**`），`builds 0`、未跑测试；生成步重算 coverage-table（`inputs.plans` 哈希）与 reports README 索引；`lane/test-corpus-audit-b-desc` 已合可清。
- **批 A**：只读部分已交（task-43，57 处/30 文件映射）；迁移等 S3 (`each arrived`/`->first`/`first` 等) 落尖后另派。
- **批 C（② 实现细节 102 条/39 计划）**：待人工裁（报告 §3）；未开。
- **批 D（⑥ 重复）**：报告 §7 A 6 组/13 文件（含 benchmarks 的 gru/lenet/mlp 族、transformer 族、`autodiff.cml`==`para.cml`、comprehension 一对）；**等 1412 批 3（benchmarks 63 处迁移）落尖**再派，避免同文件撞；C/D 顺序与是否现在开已报决策者。
- **报告修正**：§5 ④/⑤ 重叠数 6 条 → 5 条（审计车道核数；本批改）。

## 2026-12-16T18:07+08:00 协调者：批 C 由车道按规则判、批 D 等 1412 批 3

- **`D-1216-43` 第 3 条**：批 C（② 102 条实现细节 pin / 39 计划）**不等决策者逐条裁**：按 `D-1216-35` 规则由车道判——钉语义性质的保留；被测对象就是打印器/统计遍/调度诊断的标"快照"（不钉精确数值/文本，改钉性质或标快照）；判不准的逐条列交决策者；不改产品语义、不删测试、不改期望绕红。**task-69** 归 `lane-prl-each`（task-63 清单交回后），树 `stream-value`，枝 `lane/test-corpus-audit-c-pins`；第一份交回 = 102 条逐条分类表 + 不确定清单 + 改动面/笔数/构建账，我回照做后按波次改。
- **批 D**（⑥ 重复 6 组/13 文件）：等 1412 批 3（benchmarks 63）落尖，认；`lane-prl-each` task-63 先交只读清单（d-prep 枝）。
- **`C-1210-1074`** 20 行/12 族并进 loop-stream-delivery 批 2（不重开旧卡），不归批 D。

## 2026-12-16T21:35+08:00 协调者：task-87 完成、task-73 交回处理

- task-87（批 E，`lane-moved-witness`）完成：A=185、B=42（test 40 + src 2，34 文件）、C=0、D=62、E=27、A+B=227；交回件抄归档仓库 `D:\Projects\Camel-Archive` 同路径 `internal/reports/task87/`（`task87-by-file.tsv`/`task87-classification.tsv`/`task87-1412-overlap-files.tsv`/`task87-handback.md`）；B 段迁移另批（`C-1216-60`）。
- task-73：rebase 到落点 `ec3faa1eef` 时源冲突（G6 删的重复用例被 1412 改过；coverage-table）——裁“照此解”：`git rm` 重复用例（1412 的 `last`→`last_or` 已落在 canonical 与 `direct_arms`，不丢内容）→ 继续；coverage 按合并树重算并入 benchmark 提交。交回 `0560169c10`：2453 rows/9996 files/8487 cases/578 planFiles，`--check` `d62e94aa…` 过；`moved-entries 8325→8325` 0 变；AST `-NoBuild` 拒（exit 4）→ 批 1 次 Release（记我账）重录 AST + 跑 `comprehension`/`parse.frontend`；进批 69。

- 2026-12-16 21:45（协调者）**task-73 读数交回（`5aac022ce8`，基 `ec3faa1eef`）**：Release 1 次成功（run `20261216_212553_38544_k02k`，build 256.4 s，stamp `0560169c10` clean，1772 source files，fingerprint `acf0fd2c2c81`，slot build-1）；AST 重录 `-NoBuild -UpdateAstHashes -AstOnly 2 -AstDrop 5` 成功，+2/−7（`benchmarks/transformer/model.cml`、`race_with_direct_arms_answers_every_call.cml` 重录；删 4 个 `_big/model.cml` + 重复用例 5 行），提交 `5aac022ce8`；moved-entries 8325→8325（0/0/0）；coverage 2453 rows / 9996 files / 8487 cases / 578 planFiles（`d62e94aa…`）；guards 0 above baseline / 0 over cap，edge 49/49，trace 0，doc-links 0，porcelain 0，`is-ancestor` rc 0。**`-NoBuild -Check ast-hashes` 被拒**（build-1 被别的构建覆盖，build-info revision `bf11841f02` `promotion/145_7237_gbf11841f02` 21:29:40）⇒ 第 2 次（最后）Release 已批：`comprehension`+`parse.frontend`+`-Check ast-hashes` 同趟。`internal/work` 未碰。

- 2026-12-16 22:52（协调者）**审计 B（`C-1216-60`）零构建交回**：`lane/test-corpus-audit-b-while-migration @ e969093ecf`（底 `f7a25c39c0`，树 `corpus-audit-b`），32 文件 +83/−89，porcelain 0；42 行 = 39 改 + 3 已 target-shaped（`gc_block_adopted.cml:11/:20`、`adam_update_bits.cml:40`）；32 文件 = 30 test + 2 src（`re.cml find_all`、`str.cml cut`，库 owner 复核）；逐条去向 `D:\Temp\task95-b-disposition.md`。裁定：`each_over_stream` 保流语义写 `loop for n in stream::from_array([1,2,3])` 认可；`fusion_group_none/step` profile golden 留待 262 落点后 **+1 profile build** 重录（记协调者账）；AST 记录落点后 `-UpdateAstHashes -AstOnly` 重录并入同一笔；等 262 落点 sha → rebase、查与 1412 批 3 的 146 文件无撞面、1 Release 点名 20 计划 + `frontend.ast_record_changed`、对 260 红表逐名比。

- 2026-12-17 01:05（协调者）**C5/C6a 交回、C6b 等 task-111、批 D 卡**：C5 `d2947cf770`（`lane/test-corpus-audit-b-while-migration`）：B 趟 `20261217_003139_20400_pei2` 31 条 11 红（全在 daily-all）0 新红/0 新崩、`mm.mem_blocks` 7 绿、`showcase_s2` 10 绿；C6a `2eb6a2f55a`（`lane/test-corpus-audit-b-c6a`，父 C5；只 `each_over_stream.cml` 回退无状态 `let counting: int.. = loop for n in stream::from_array([1, 2, 3]) do n` + AST 行 `e6eab19a1ca613ac`→`12295ee61e12f232`；test-only、fingerprint 不变、无新 Release；C6a 树 == C3 树 `f1a9f94824`，25 红 = C5 趟 21 旧 + 4 条 `each.over_a_stream_one_round_a_pull.*`＝C-1216-81）。**C5/C6a 与 task-111 同批进尖**（4 条新红不在 262 红表）；C6b（`re.cml:59`/`str.cml:108` → `for … if … do` + 合并树 AST）等 task-111 绿。批 D dedup 枝 `lane/test-corpus-audit-d-dedup @ 5aac022ce8`（源 `0560169c10`）→ **`C-1216-83`**，派 lane-misc 零构建核重开/作废（与 1412 批 3 `e2f8d70a35` 的 benchmarks 面是否重叠）。`showcase-migration @ 7ba93b0581` 判为被 C5 覆盖、不补。
- 2026-12-17 04:30（协调者）**停留上限处理**：本事项自 12-16 16:15 起、跨夜；C5 `d2947cf770`/C6a `2eb6a2f55a` 等 task-111 落点后同批进尖（批 75 候选；C6a 的 4 条 `each.over_a_stream_one_round_a_pull.*` 属 C-1216-81 族、不与 task-111 同批会成新红）；C6b 等 task-111；D 已落 `2fa346ae0a`（task-114）。stage 改 `搁置（等 task-111 落点后 C5/C6a 随批；C6b 等 task-111）`，报决策者。

- 2026-12-17 05:02（协调者）**task-111 已落 L74（`5b2f44e78942`）**：C6a 的 4 条 `each.over_a_stream_one_round_a_pull.*` 在 L74 已绿；C5 `d2947cf770` / C6a `2eb6a2f55a` 可随下一批同批进尖（等 seat 预检）；C6b 随同；stage 仍 `搁置`，是否转回在办待裁。
- 2026-12-17 06:20（协调者）**重开在办**：task-111 落 L74 → C5'/C6a' 换底（基 e45c）：C5' `48e3f9c0e2`（`lane/test-corpus-audit-b-c5-263`，4 条 `each.over_a_stream_one_round_a_pull.*` 绕写按文档形回退，树=`af23c103153a`）、C6a' `c8d78b1f3b`（`lane/test-corpus-audit-b-c6a-263`，2 笔）；冲突 4 文件口径：`race_with_a_function_value_arm_answers_every_call.cml` 不复活、`each_over_stream.cml` 保 `->collect`+文档形；AST 2 行（each_over_stream、race_with_direct_arms）+ C6b re/str 2 行待重录；**授权 2 次 Release**（C5'/C6a' 共 1 + C6b 1，记协调者账）；C6b 读数在 e45c 基、C5'/C6a' 换底 L75 进批 77；**批 A 迁移（task-98）执行改派 lane-streams**（S3b 前置）；stage 改回在办。
- 2026-12-17 09:12（协调者）**node-kinds golden 交回**：`lane/release-0-3-0-node-kinds-golden @ ff177539c3`（基 M78，1 文件 `test/plans/feat/modules/graph.plan.toml` +7/−7）；读数 `085553_33156_749q`（42/41/0/1 known；ast-hashes 0 stale；porcelain 空）；归因 = 批 77 `ed65f5019f` fold→`last_or` 的形状；**随批 79**。
- 2026-12-17 09:12（协调者）**C5'/C6a'/C6b 交回在手**：C5' `2936d25d61`、C6a' `93b2c947e7`、C6b' `d7f5fac844`，三条平行换底；**只合 C6b'（内容超集）**；批 81 或随测试/文档批。**task-82 showcase 迁移（lane-prl-each，`31c7c89087`）**：5 计划读数 `090351_36692_wnrt`（32/6/0/1）；`gpu.c2` `#gpu`→`#on(tiles::gpu(0))` 迁移照做；`showcase_d4` `search.*.prl` 4 条 + `showcase_i2` `diffusion_step.gpu.denoise` 是 slow 层（不进晋级表），基上核后再定 C-1216-129/130。
- 2026-12-17 09:40（协调者）**task-82 showcase 迁移交回**：`lane/release-0-3-0-showcase-migration @ ac9defb904`（4 笔；c2 `#gpu`→`#on(tiles::gpu(0))` + `import tiles`、c2 test 按 A 只改 download 断言（`Mlp` 1→3、`(Mlp,Mlp)` 0→1）+ 边界/`last_or` 注释、AST）；终读 `093502_42068_eqym` 5 计划 39 行 = pass 33/fail 5/skip 1/crash 0；**16 条表全绿 16/16**；红 = d4 `search.{win,block,fork,empty}.prl`（`PassInternalError 0x0400000C`）+ i2 `diffusion_step.gpu.denoise`（`gap=9.299583e-11`）；基测 `092839_61232_fvyw`（`showcase-base @ M78`，d4+i2）25/25 红——基上 `.prl` 是旧形状编译错（`TypeNotIndexable`/`ReturnTypeMismatch`），迁移后才 0x0400000C，基测只证基上 `.prl` 已红；C-1216-129/130/131 立卡；**进批 81**（79 落点后换底 + `-NoBuild` 复核 + AST 对齐）；`showcase-base` 留到 132 后复核。`showcase_d4`/`showcase_i2` 是 `tier=slow`（不进 264/265 表）。
- 2026-12-17 09:40–10:07（协调者）**task-82 换底 M79 中**（lane-prl-each，树 `showcase-mig`，枝 `lane/release-0-3-0-showcase-migration`）；交回后批 81。
