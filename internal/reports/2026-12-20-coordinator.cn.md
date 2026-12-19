# 2026-12-20 协调者报点（06:00 落笔；覆盖 00:00 之后：294/295/296 发布、批 11–17、239 收口、222 B、C3/A、P1 R1、FE）

上一页是 21:10 落笔的 `2026-12-19-coordinator.cn.md`。本页覆盖 12-20 00:00 之后到 06:00：三趟发布（294/295/296）、批 11–17（FE-1、FE-2 S1 两片、240、241 A/B、242、243、244、245、C3、A）、297 的判词（2 新红）、239 的末次收口、222 B 两刀、C3/A 落点核对、P1 R1 起手、FE-3 与 FE-2 S1 第三段零构建清单、每日 `check-node-kind-switch` 改工具。读数与判词原样引 history 块（02:30–02:45、02:45–03:30、03:15–03:50、03:50–04:15、04:15–06:00）。

**core 总行数（`node scripts/code-size.mjs`，`f1633111ae` 尖 04:3x）**：core **352.3k** 代码行（目标 120–150k；12-19 20:0x 344.0k ⇒ 今日 +8.3k：FE-1/S1-2、241 A/B、243 未减、C3/A 载体等）。分块：内核/变换骨架/库/其他见脚本输出（libraries 67.1k OVER、transform skeleton 25.9k OVER）。

## 一、位置（06:00）

```
develop        `9f0408a122`（296 落点；297 待发）
integration    `0552cbe88aa7`（批 17 落点；297 判词 04:56 出 `new red` 2 条 → 两卡上卡表后带卡发布；文档批推完）
批 17          `0552cbe88aa7`（04:2x；只 fsh-dev 新工具，无编译）
297            `0552cbe88aa7`，job `20261219-203706-0552cbe8`：04:37:06 起，build 04:37:06→04:49:01，测 04:49:01→04:55:57，verdict `new red`（2 新红），run `20261220_043709_45200_z6lm`
```

## 二、发布：294、295、296

- **294**：晋级 294 对 293 表 `9141 例 / 196 红 / 8 新红 / 0 新崩 / 重跑 9 中 1 绿`，8 新红全 `modules.json_value` 归 `C-1216-244`（读于 `1e5d0da9c9`，0 unowned）；`publish` 的 record 合并被 internal 帽拒（lines 85140/85000、files 300/300）→ record 由 seat-2 手落 `2eca0a5adb`（p1 `4c3373b8ee`、p2 `030b62481b`，records-only，durations 留 record 枝）→ **`develop cf0d2869f956`、tag `promotion/294`**，记录改名 291→294、292/293 同批删（`D-1220-11` 留存改一行：只留最新一次，当日先删旧报点页为权宜、之后不靠清报点页）。下一趟基线 `2026-12-20-promotion-294-reds.tsv`（196 红 + 2 unread）。
- **295**：job `20261219-190601-b8c5d371` 对 `b8c5d3710d`：`9134 例 / 179 红 / 1 新红 / 0 新崩 / 重跑 1/1 绿`；新红 `opt.pass_params/declaration.guard_script` 归 `C-1216-245`（240 给 `test::test_outline_compiled` 加 3 个 C++ 参数而守卫钉 2 个；不静默抬钉），卡表一行随文档笔 `8e3b7f6c31` 进尖后 `publish --job` 成功：**`develop b8c5d3710d`、tag `promotion/295`**，记录 `4d1296e82c` 落 `30e68d6380`。
- **296**：`--publish`，job `20261219-195116-9f0408a1` 对 `9f0408a122`（批 14 + 15bis 落点）：verdict `no new red`；**9147 总 / 8874 pass / 178 红 / 90 skip / known 5**；`new_reds 0`、`new_crashes 0`、`vanished_reds 6`（5 条 rnn unread + `opt.pass_params/declaration.guard_script`）、`unread_reds 2`（gpu、tools）、timeouts 单跑 1 条绿。**`develop 9f0408a122`、tag `promotion/296`→`9f0408a122`、`integration acd1cec658`**（记录合并 p1 `9f0408a122`、p2 `2c72e11fb3`），记录枝 `record/promotion-296-9f0408a1228f`（durations 在其上）。**留存 KEEP=2 生效**：尖上 reports 295+296 两份、294 已删。**收成**：C-1216-243（5 条 rnn 红离表）、C-1216-245（guard 红离表）、C-1216-244（json_value 8 红离表）。
- **297**（`--publish`，job `20261219-203706-0552cbe8` 对 `0552cbe88aa7`，批 17 落点）：04:37:06 起，build 04:37:06→04:49:01（Release 整树），测 04:49:01→04:55:57（`-Tier fast -Backends all`，jobs 8，run `20261220_043709_45200_z6lm`）；**verdict `new red`（未自发布）：9148 总 / 8873 pass / 180 红 / 90 skip / known 5**；`new_reds 2`（`tools.unitcache/body_bytes_survive_a_write_and_a_read` 卡 246；`compile.tags/place.values` 卡 248）、`new_crashes 0`、`vanished_reds 0`、`unread 2`（`gpu.block_residency/adam_three_rounds_cuda`、`tools.facts/inspect_both_libraries`）、timeout 重跑 1/1 绿（`opt.budget_bound/budget_bound.2048`）；红表 182 数据行（180 measured + 2 carried），header `185 failed; 5 known; 182 left; 2 unread`；record `red_table_rows=180`、`next_promotion_compares_against 2026-12-20-promotion-297-reds.tsv`。**两卡（246/248）随文档批上卡表后 seat-1 `publish --job`**（记录/留存 KEEP=2 照旧）；`develop`/tag 待发布。

## 三、批 11–17

- **批 11 落 `45f1ed66eb`**（base `580182c407`；smoke `8a946e9cdc` + FE-1 `5d73c2a150` + S1 切片 1 `1fd04de367`；一车一编、build 279.7 s、EXIT=0；guards 292/300·82973/85000、trace 8 笔、moved 0；FE-1 票 5/5、S1 对 S0 0 新红/0 崩）。
- **批 12 落 `611aa3b499`**（base `45f1ed66eb`；240 `b93ba6eedb` + 244 `394be94a3d`；build 256.1 s、EXIT=0；moved 8716→8717 新增 `modules.tiles_content_guard/content_change_drops_region_facts`；fsh-dev 无树差被跳；**239 `0d3fe75c75` 被整枝拒**：换底后只剩纯生成物/记录笔 → 教训“收车以最终读数交回为准，换底完成≠可收”，239 重出）。
- **批 13 落 `b8c5d3710d`**（base `611aa3b499`；241 A `dec3745ce5` + 242 `40b4c2e4fa`；build 142.2 s、EXIT=0；10 文件 +269/−34；trace 11/8/3、moved 0）。241 A = 缓存 record 补 `freelyArranged` + 进缓存键 + 命中种回；242 = `trans.jgir/gir_formats_and_json` slow 断言（`main` 图 vs 根图）。
- **批 14 落 `8fbf5c48b5`**（base `f36cac4b19`；241 B merge `7b7d5d92f1` p2 `fae72f2c1b`、S1-2 `815d801cdb` p2 `cd0ae4aa03`、243 `5a61762c2e` p2 `4ae8186657`；build 144.7 s、EXIT=0、TREE clean；25 文件 +2195/−880；guards 292/300·82906/85000；trace 8/4/4/0；moved 8717→8722 +5；fsh-dev 无树差被跳）。**241 B 落地**（`ExpressionNestedTooDeep` 改嵌套深度计数，448 过/449 拒、5 进程恒位）；**243 落地**：`-Tier fast` smoke 30/30、294 五红 vanish + 3 host-fate 绿。
- **批 15 没落成**：fsh-dev 枝史带旧纯记录笔 `9eaa8cfaf3`/`03b2bed3c9` 被整枝拒（`a lane does not commit`）→ **D-1220-19**：以后合 fsh-dev 用 `merge-batch --records-branch fsh-dev`，之后正常；不在 fsh-dev 上做纯记录笔，internal 删除交文档批。**批 15bis** = 重出枝 `lane/release-0-3-0-guard-pin-retention` @ `6d1c82e571`（cherry-pick 两笔工具提交；3 文件 +32/−31、无构建输入）→ 落 `dedcf299d9`；其文档笔 `9f0408a122`（retention README + 记录 + `KEEP=2`）即 296 测得树。
- **批 16 落 `aba2b4be551d`**（base `acd1cec658`；**C3 merge `d2defc7fe5`** p1 `acd1cec658`、p2 `10d4fc62f4`；**A merge `e0f00ef7b5`** p1 `d2defc7fe5`、p2 `552911d93f`；tip = 批末 generated p1 `e0f00ef7b5`、p2 `71dd40c53e`；fsh-dev 树==尖 skip；build 822.6 s、EXIT=0；28 文件 +2512/−768；C3 15 文件 +1553/−56、A 合并实测 12 文件 +302/−55；guards 294/300·83689/85000；trace 11/8/3、0 traces；**moved 8722→8723 +1** `modules.module_cache_unit_root/import_two_top_level_values`；TREE clean 两段）。`D-1220-18`：A 单独落、整层归晋级；`D-1220-22`：批 16 紧跟 296 发布。
- **文档批落 `f1633111ae`**（p1 `aba2b4be55`、p2 `1bc5f261f2`；净差只 `history.md` +11/−1；**同推带 fsh-dev 整枝**：merge `a1f31c3112` p1 `aba2b4be55`、p2 `1fe7e3cbfb`——fsh-dev 树==尖，merge-batch 按 D-1220-21 必 skip，故用文档推的合并把它接成祖先，净差零代码；`origin/integration..tmp` 的提交含 fsh-dev 6 笔 + docs 1 笔，净 diff 只 history）。
- **批 17 落 `0552cbe88aa7`**（base `f1633111ae`；**只 fsh-dev `c9b7680ddf`**，`--records-branch fsh-dev`；fsh-dev merge `b68e0c3881ee` p1 `f1633111ae`、p2 `c9b7680ddf`；tip = 批末 generated `0552cbe88aa7` p1 `b68e0c3881ee`、p2 `c7fb6467afa1`；`merged 1, builds 0, 0.0 s, total 125.5 s, EXIT=0`；`no compile`；6 文件 +668/−258 = 新工具 5 文件 +663/−254 + `test/selection/coverage-table.json` 9 行重生成；guards 294/300·83699/85000；trace 6/2/4、0 traces；moved 8723→8723 0/0/0；座位 clean @ `0552cbe88aa7`）。**297 晋级 04:37 起**（job `20261219-203706-0552cbe8`，测 `0552cbe88aa7`）。

## 四、C3（#46）与 A（`552911d93f`）

- **C3**（`lane-stream-s3-fuse`，枝 `lane/release-0-3-0-module-cache-c3` @ `10d4fc62f4`，6 笔、15 文件 +1553/−56）：模块编译期 `topGraph`/缓存、`draft_clone` 唯一 kernel 点、每单位 P1 清单硬要求；R1 读数 `c6a3913ae6`（15 计划/165 fast 全过 0 红 0 崩；3 条 SIGSEGV 回归修好）；`10d4fc62f4` 复读 `module_cache_unit_root` 4 + `module_cache_readback` 5 = 9/9、`module_cache_numbers` 2 + `module_cache_ownership` 3 = 5/5。落点 `d2defc7fe5`（批 16）。
- **A**（`lane/release-0-3-0-tangent-tuple` @ `552911d93f`，12 文件）：类型层名义标签 `Jvp<F>`/`JvpTangent<F,T>`、`23` 个 `operand u: tangent` 节点删→`20`、`with` mask、`trans` 三套读数 0 新红。落点 `e0f00ef7b5`（批 16），单独成 merges 按 `D-1220-18`。
- **落点核对**（`lane-moved-witness`，只读）：落点树 `021def3a`；两枝子树对预计算树**字面不等**——C3 1 处纯 clang-format（`program.cpp`）+ `ast_hashes.txt` 一行 `types.cml` 3a2038fc→13591b05（host 生成物按 A 的 `types.cml` 重算，属预期）；A 7 处纯格式（41+/47−）；**无内容/语义差**。裁：格式+生成物差接受，记录在案。

## 五、239（`lane-kernel-tidy`）收口

- #9（`eccec9539c`）：31 红 = 28 条 295 表旧红 + 3 目标红（`static_map_closure` SIGSEGV 新崩、`rules_static_array`、`rules_static_array_refused`）；`static_spread`/`static_accumulate`/effect 绿。**D-1220-20** 准 #10（最后一次）：GC trace 两处 + `rules_static_array_gc` 用例 + refused 施加期检查。
- #10（`87d0eccd97` → 编译红 `const_eval.cpp` 缺 `typed_tree.h` include → D-1220-23 准重试；重试仍红）：31 红 = 28 旧 + 3 新案红：`static_map_closure` `FoldCallNotEvaluable`（`range` 找不到声明）、`rules_static_array` `PassInternalError`（`adoptProgram` 的图不属于 pass）、`rules_static_array_gc` 测试写法错（直接 `keep(...)` 而非函数值调用）→ 绿：`rules_static_array_refused`、`rules_static_effect_in_a_right_side_is_a_rule_error`、`static_spread`、`static_accumulate`。
- **D-1220-25 #11（末次、不再有；仍红即存档+开卡+用已落地的收口）**：① range/map 路由（求值器对“纯原生函数+已知实参”直调内核；`range` 按函数身份非名字查找；`map` 走 `evaluateMapClosure`）；② 图归属（不 `adoptProgram`，pass 边界把 pass 参数可达图算作 given）；③ GC 用例改函数值调用。**#11 读数**（run `20261220_042610_18028_o1t3`，build 174.0 s + plan 20.8 s，ticket 11/11）：**30 红 = 28 条 296 表旧红（逐名未变）+ 2 新案红**：`static_map_closure`（仍 `expected exit 0, got exit 1`；`last_axis_first`/`inverse` 调 `range` 仍 `no function of that name is declared here`，`shifted` 报 `FoldCallResultNotConstant`）、`rules_static_array_gc`（`expect_stdout differs: expected 19 chars, got 21 chars`——测试字面量 `'first '`/`'second '` 自带尾空格 + `println` 参数间补空格；数值 20/34 正确）；**`rules_static_array`、`rules_static_effect_in_a_right_side_is_a_rule_error` 已绿**；0 新崩、0 超时。→ **按 D-1220-25 收口**：WIP `wip/release-0-3-0-const-array-11` @`d7ed45ef4a`（4 文件 +111/−15；父 `9a048400fa`；已推远端，不强推）；**尖上无 239 提交**（`e9b4711d97`、`3458f56ebb`、`c768bc799d` 等都在枝/WIP 上；`concreteElem` 等在尖 `const_eval.h` 0 处；批 12 排过 `9bd45a0389` 被整枝拒；此前“1–3 已落”是把“枝上已提交”写成“已落”，错在记录，已报决策者更正）；余案（全卡未落 + 2 红 + 7 个新 `.cml` 用例 AST 缺 7 行）开 **C-1216-247**，**239 关**、默认不派（等决策者定救回或搁置）。

## 六、222 B（`lane-rule-engine-b`）

- **A**（`552911d93f`）随批 16 落；**B 刀 1**（`559cfbb10e`，1 次 Release 579 s）：`call_arity` 2/2（16 参、17 参都过、`CallTooManyArguments` 已删）、a 组 5 条修复、`loop_gradient` 8 红逐名同 295 表、`split` fast 30 条全过；d2 两条仍红（17 参报错消、现 FVM effect commit：thin 图的非移动 capture 经 Bind、split 只认移动 capture）→ **D-1220-24**：e 组修折进刀 1、取消刀 3（票 4/6）；慢层新红 `compositions.jvp_vjp_f.fvm` 先钉基归属（基 `9f0408a122` 上绿 → 这一刀）。
- **刀 1 第 2 次**（`f484dbc8c6`，折叠 e/d2 + `jvp_vjp_f` 类型层判据；票 2/6，增量 build 54.6 s）：`jvpKernel` 删 lineage+结构判“已提升”，改读 `Jvp<F>`/`JvpTangent<F,T>`、按 `jvpSignature(F)` 找/建公开平 thin（`buildJvpThinForLifted`）；e/d2 的 closure shape 加 moving、non-moving held 全 captures。**读数（`20261220_042658_63972_a87w`，4 计划 `-Tier all`）**：130 例 11 红 = 8 条 `loop_gradient` fvm 旧红（逐名同 296 表）+ **3 新红**：`split.split_branch_with_capture.fvm`、`split.split_capture_of_a_tensor.nvm`（thin 被 split 以“value half reads the tangent of parameter 0”拒；第 1 次曾绿 → 折叠回归）、`compositions.jvp_vjp_f.fvm` **SIGABRT**（FastVM closure-arity：target `jvp_body_of_transpose_of_split_of_jvp_body_of_sq_backward` expected 2 / caller 4；nvm 未选）；`call_arity` 2/2。**不绿、不交回、不进批**；lane 定位：split 生成的 `jvp_body_of_loss__first_with_as_param__closure_params` 参数布局 [values, captures, tangents, directions]，而 `valuePortsOf`/`parameterOfPort` 仍 half/half 读。
- **D-1220-29**：刀 1 按现法出读数可以（不多花构建）；**lineage 判“是否移动捕获”不落 integration**——落树前改成看闭包节点自己的捕获端口（这次 BIND 交进的是值还是被移走的槽），不看图来历；换法写进下一刀，该刀读数前 222 B 不进批。**刀 2（票 3/6）**：端口判据 + closure-params 布局由端口读 + 修 3 红 + e 组（`autodiff_library_reverse` 的 `autodiff.effect_runs_once`/`effect_runs_once_with_a_loop`/`effect_in_callee_of_looped_body`）+ `jvp_vjp_f` 两后端都读。

## 七、P1（#47）R1

- **D-1220-4 六裁** / **D-1220-6 清单**：键 = 模块+限定名+重载签名（泛型实例再加类型/常量实参，model §2.1）；env 行不落盘（装载后含 cache hit 从 C3 每单位清单内存建表）、不升 body/`UnitBody`；R1 一次装载内每模块一张、程序内共享（跨程序留 P2/S2）；`CommittedGraphs` 全量认；函数值表身份进 `equals`；顶层 `let` 不进表；Anchors A→B→C 最小用例；240 carry 口径；R1–R6 + 旧树红 1 + 预留 1 = 8。
- **D-1220-28**：C3 落（批 16）即起 P1 R1。**R1 起**（`lane-loop-delivery`，树 `fe-snapshot`——旧 FE 树已不在池，新建于 `D:\Projects\Camel-wt\fe-snapshot`；枝 `lane/release-0-3-0-p1-r1`，基 `f1633111ae`；从 docs 补被忽略的 `camel-gate.local.json`，`-VerifyOnly` guarded）：R1 只做 **1a**（表/读入口/探针/plan），Anchors/equal/钩子/`execPlanOf`/`FrameLayout` 按 R2–R6；第一件=只读核 C3 cache-hit 清单（缺字段停报）；无缺字段即报零构建摘要起编（1 次 Release，条件放行）。**读数**：C3 cache-hit 清单核对缺字段（§七）→ R1 等 C3 补字段落批 18；期间只落准备笔 `d7338c007d`（`env_table.h/.cpp` + `Program::envTables()/setEnvTables()`；不继承/清零/不 trace/不 root；`clang++ -fsyntax-only` 过，非读数）；未起编。
- **C3 清单核对（R1 的“缺字段即停报”）→ 有硬缺，R1 未起编**（`lane-loop-delivery`，只读 0 构建，`D:\Temp\p1-c3-manifest-check.md`）：① `UnitManifest::InstanceRow` 无 `templateSignature`、无模板限定名/命名空间；`row.key` 按实例 qualifiedName+实例签名+args 拼，不是 §2.1/units §7/清单 §2.4-3 的“模板身份+类型/常量实参”；② `Manifest.imports` 只 importSites + 捕获根 `bindingModule`，缺按名函数/模板实例/重导出/中转的实际目标模块（§2.4-7）；③ `programManifest.moduleTables` 把实例放进请求单位表、只在表内按 key 合并，与 `InstanceRow.module`（模板声明模块）注释矛盾；无按模板模块的表/全程序合并表，`requesters` 只留首个请求者（§2.4-4/5）；④ 时序：清单在 encode/根拼装后才齐，cache-hit 行拿不到——需裁“R1 在 cache-hit 装载后建表”还是 C3 前移清单。已核非缺：顶层函数全含、源单位 let 行、图归属、清单 `Builder::of(context).unitManifests()`、不落盘/不升 body。
- **默认裁**：C3 补清单（`lane-stream-s3-fuse` 起 `lane/release-0-3-0-c3-manifest`，基 `0552cbe88aa7`，1 Release，按 §2.1/§7/§2.4 补 ①②③ + 清单断言；④ 裁“R1 在 cache-hit 装载后建表、只用清单行、不反推根”，C3 不前移清单；**297 新红 C-1216-248（C3 顶值图回归）并进同一车，票 ≤2 Release**）；R1 等 C3 补丁落批 18 后起编（票 8 不变；期间只读设计探针/plan；已落准备笔 `d7338c007d`：`env_table.h/.cpp` + `Program::envTables()/setEnvTables()`）；已报决策者待其改裁。另：296 TSV 实为 1 header + 180 数据行（178 measured + 2 unread），与 record 178 一致。

## 八、FE（C-1216-218）

- **FE-2 S1 切片 2**（`lane-fmt`，`cd0ae4aa03`，6 源文件 +1062/−69）落批 14（merge `815d801cdb`）：底 cut 票 6/5 + R5 票 5/5（`20261220_025224_33344_xa9a`，489/485/4，对 294 逐名 489/489 全等）；片后 cut 0 票，2 例差（`var_chain_5000` 位置漂移、`by_name` graph）认 241 A/B 类。
- **D-1220-28**：批 16 落前补一条车道。**FE-3（规格第 3 步建图）零构建清单** → `lane-prl-each`（0 构建、只读、`D:\Temp\fe3-zero-build-plan.md`）；**FE-2 S1 第三段（表达式/期望类型）零构建清单** → `lane-fmt`（census 收尾后，`D:\Temp\fe2-s1-slice3-scope.md`）。**读数**：两清单已交（`D:\Temp\fe3-zero-build-plan.md`、`D:\Temp\fe2-s1-slice3-scope.md`）；FE-2 S1-3 已裁 Q1–Q8 并起枝 `lane/release-0-3-0-fe-s1-3`（基 `0552`，树 `ref-rows`），1 Release；FE-3 清单待按 `0552` 刷新（`lane-prl-each`）。
- **FE-3 零构建清单交回**（`lane-prl-each`，读 `f1633111ae`）：① 清单可先起、实施待 FE-2 ①②③ 全落（旁表现缺局部声明身份/var/写回/转换计划/循环布局/捕获集；现在删会连删 42 语义 + 2 语法诊断与循环/返回/重载类型决定）；② 面：`builder_control.cpp` 6,465 行/4,691 code/54 函数，推类型/诊断/查名字总量约 2,000–2,250 code（FE-2 ① D7 带走约 1,000–1,300，FE-3 净删约 800–1,100 → 目标 4,400–5,000 行）；`builder_ssa.cpp` 411→190–220；`captures.cpp` −50–65；`builder.h` −150–250；8 消费面 −100–250；③ **code-size**：compile 65.8k code/19.2k comment、core 352.3k；FE-3 净预计 **−1.3–1.9k code → compile 63.9–64.5k、core 350.4–351.0k**；④ 3 片（builder_ssa → builder_control → captures+消费面），2 次 Release 读数；判据 fe-snapshot compare 0 different、grep 清零、fast 0 新红、code-size。
- **D-1220-31**（FE-3 六点按 lane 建议）：D1 等 FE-2 ①②③ 全落再起；D2 循环/模式/var-SSA 的状态、元素、解包、布局、窄化进旁表并删旧推类型，作 FE-2 ① 验收；D3 StreamCaptured/ClosureAssignsCapturedName 由类型检查记录后报、CaptureAfterRecursiveCall 留建图内部不变量；D4 “一诊断一层”清单由 FE-2 落点交回一张表（每条、报它的层、删的层，22/24 差逐条说清）；D5 旁表补局部声明身份进 FE-2 ①；D6 用 `scripts/fe-snapshot.mjs`、在 FE-2 落点重拍基线。已转两车道。**FE-2 S1 第三段清单（`lane-fmt`，`D:\Temp\fe2-s1-slice3-scope.md`）在写**：D2→S3 记录 + S4 删旧（① 落点验收）；D3→S3 检查器报 + S4 删 `captures.cpp` 两诊断；D5→本片记“声明身份+种类+可写”、捕获随 S3；D4→① 落点交表；D6→本片起用 `scripts/fe-snapshot.mjs`、① 落点重拍基线；`literalDataInType`/`compositeEntersIn`/`elementEntersIn`（`builder_literal.cpp` L55–338，可挪 `gct` 共用）、`entersImplicitly`（kernel `tuple.h:223`）、`walkPick` tagged 缺 PICK 自身 expected、binding 现只有 `values: name→Type*` + `vars` 集合（无声明身份/种类/可写/捕获）。

## 九、守卫、工具、每日读数

- **`D-1220-26`**：`check-node-kind-switch` 全树 census 成本不可行（单进程 ~11–14 h；16 片实测 ~34 核·时、load 72 下 16 片+128 clang 只拿 ~13/32 核；04:11:30 起、04:17:51 杀时 60/2460、~11 单元/min，90 min 帽未到按令停）。决定：停 census、16 片清场；工具重写（worker 线程字节级扫描、只为 `SwitchStmt` 建对象、`--jobs` 线程并行、三条保证不变 + 数组平衡、`SCRIPT_VERSION` 变）随 fsh-dev `8f3c6e085d`（后 `c9b7680ddf`）进批 17，落点后构建机上跑自测 6 条 + 全树 census + 与旧工具留存日志对账（**D-1220-30**）。
- **今天 `check-node-kind-switch` 的 gate 读数**：旧工具全树/分片**未取得**（成本账与清场见 `D:\Temp\kind-switch-census-20261220\` 与 host manifest/cost）；**没有任何 changed-since 读数**（批日志/registry/camel-remote 流水/晋级记录/抓取 0 命中；pitfalls 卅八：批本身不产这个数）。批 17 落点后由新工具出一趟全树读数，作为今天的读数。**D-1220-30 落点前只读核对**（`lane-fmt`）：工具笔 `8f3c6e085d` 只在 fsh-dev（integration `f1633111ae` 不含它）；对 integration diff 恰 5 文件 +663/−254（`check-node-kind-switch.mjs` 重写 828 行、`check-node-kind-switch.test.mjs` +27→219 行/9 条、新 `scripts/lib/kind-dump-scan.mjs` 415、新 `scripts/lib/kind-dump-worker.mjs` 89、`test/fixtures/census-fake-dump.js` 32）；merge-tree 对 `f1633111ae` `29ae545d46e4` rc=0。新工具面核过：每 lane 一 worker 线程自起 clang 并扫管道、`--jobs` 默认满核、`SCRIPT_VERSION` 哈希含新两文件（旧缓存失效）、参数/输出/changed-since 行/三条判据不变+数组平衡、unreadable/absent 时 `guard-count:` 不出且 exit 2；两条继承（`--enforce`+incomplete 时 exitCode 被盖、`--sample` 裸 clang）非新引入；两条慢层计划（`selfchecks.node_kind_spellings` 10 条、`node_kind_switch_gate` 9 条）。
- **④ 旧-新对照的缺口与裁**：旧单跑日志只有 stderr 进度、无逐单元结果（stdout 读完才印、杀时 0 字节；旧缓存随拷贝删）→ 逐单元对旧日志做不到。裁：**(a) 两条测试计划 + changed-since 对全树重叠逐行一致；(b) 旧（`f1633111ae` 版）vs 新同树同单元小对拍 8–12 个（避开 nlohmann 单元，串行 5–8 min）**；任何不一致停用报决策者。
- **批 16 后 guards**：`internal-files 294/300`、`internal-lines 83689/85000`；edge-kind 49/49、layer 31/31、operator-uri 143/143、ruleset 1/1。
- **文档批后**：files 294/300、lines 83699/85000（历史段 +11 行）；头寸 6 文件 / 1301 行。

## 十、卡与收口（`internal/backlog.md` 本轮改动随本批）

- **关闭（本批）**：C-1216-239（收口：尖上无提交、WIP `-10`/`-11` 已推远端、余案 C-1216-247）、C-1216-240（批 12 落，296 三目标 + 新例绿；余 8 条 tiles 旧红非目标）、C-1216-241（A 批 13、B 批 14；296 无相关行）、C-1216-242（**已修已合批 13** `40b4c2e4fa`→`b8c5d3710d`；空枝删；慢条目读数待 297 后用 build-0 槽 0 构建试，不行 1 Release）、C-1216-243（批 14；rnn 5 行离表、smoke 30/30）、C-1216-244（批 12；8 行离表）、C-1216-245（15bis；guard 红离表）、C-1210-1445/1448（296 表 rnn 0 行）。
- **在办**：C-1216-218（FE；S1 三 + FE-3 清单/实施）、C-1216-222（222 B；A 落批 16，B 刀 2 票 3/6）、C-1216-247（239 余案，默认不派）。
- **新开**：C-1216-246（297 新红 `tools.unitcache/body_bytes_survive_a_write_and_a_read`；A 的 `kBodyVersion` 3→4 vs plan expected v3；已改码 `f62fdfcc75` 待验证；297 带卡发、修落批 18、298 复核）；**C-1216-248**（297 新红 `compile.tags/place.values`：读 prelude 顶值 `host.kind` 时 FastVM `PassInternalError`（ACCS 读 slot 1 的 struct 无值）；最可能来源批 16 C3 `10d4fc62f4` 顶值图/重映射（加了值库用例 `module_cache_unit_root/use_two_value_libs`）；297 带卡发；`lane-moved-witness` 0 构建复跑钉归属，修并入 `lane-stream-s3-fuse` 的 `c3-manifest` 车 ≤2 Release）；C-1216-247（239 余案：全卡未落 + `static_map_closure`/`rules_static_array_gc` 两红 + 7 个新用例 AST 缺 7 行）。
- **卡表**：`internal/reports/2026-12-19-promotion-reds-cards.tsv` 追加 297 段（measured tip `0552cbe88aa7`；`tools.unitcache  body_bytes_survive_a_write_and_a_read  C-1216-246`）；旧行（294/295/240/244/245）保留，同 294/295 例；台账 297 带卡发布。
- **`internal/work/release-0-3-0/item.toml`**：`branches` 清掉已合/无树旧枝，加入本批在树/在跑的；`history.md` 补 04:15–06:00 段；`reports-index` 重生成。
- **余案/非本批**：239 全卡未落（WIP 枝）；222 B B 刀 2 未交回；P1 R1 等 C3 补清单；`static_map_closure`/`rules_static_array_gc` 属 247；296 以外的慢层红未量。

## 十一、抽查

- **`lane-moved-witness`**：批 16 落点/两枝子树/第二父/日志核对（见 §四）；**批 17 落点核对过**（fsh-dev 第二父 `b68e0c3881ee`、生成物 `c7fb6467afa1`、coverage-table 9 行、`casesInLayer` 9148、moved 0、TREE clean）；**C3 11 计划 0 构建补读**（run `20261220_043237_28824_e0c6`，尖 `f1633111ae`，`-NoBuild -Build profile -StackTrace`，批 16 安装 `e0f00ef7b5`）：231 例 / 157 pass / 1 fail / 73 skip；1 新红 `tools.unitcache/body_bytes_survive_a_write_and_a_read`（期望 v3 a525、实际 v4 50bf；plan 仍 v3）；0 崩 0 超时；**297 预期修正**：entries 8723 / readings 9148 / pass 8874 / fail 179 / skip 90 / known 5 / 红表 181 行 / header 184·5·181·2 / new_reds 1（unitcache）/ new_crashes 0 / vanished 0 / unread 2；297 读数出后即对账。
- **`lane-fmt`**：census 收尾（终稿 `D:\Temp\c1216-218-s2-handback.md` §7：单跑 + 16 片 node pids 与 clang 子进程全杀、`NODE_LEFT=0 CLANG_LEFT=0`；host 拷贝树 `rm -rf`、留 manifest/cost/日志；工作站 `D:\Temp\kind-switch-census-20261220\` 35 文件；成本账 2460 readSet、~34 核·时、缓存 38 新 + 20 seeded；今天旧工具全树与 changed-since 均记“未取得”）；**S1-2 落树抽查**、**243 smoke 落树复读**（`-NoBuild` profile 30/30、TREE clean、5 红 vanish + 3 host-fate 绿、8 例 2.07–4.07 s）；**D-1220-30 四件准备**：`aba2b4be55` 编译树已不在 host（槽为 build-0=`0552cbe88a` 297 在用、build-1=`9a048400fa`、build-2=`f484dbc8c6`），裁“297 发布后 `cp -a` build-0 槽到 `~/camel-work/.tmp/kind-switch-b17/`”跑四件（`CML_CLANG`、`--jobs 32` 默认、changed-since base `1fa97f84654f`、旧-新 8–12 单元对拍）；四命令已备；S1 三清单（`D:\Temp\fe2-s1-slice3-scope.md`）在写（含 D-1220-31 D2/D3/D4/D5/D6 归片）。
- **`lane-prl-each`**：239 复核完整交回（#9 归属、pattern GC 常量、refused 文案、map_closure 栈、1445/1448 表行）；**242 复核**（已修已合批 13；12-16 根图不含 main 体、`graph_entry_graph` fast 证据、for-loop `(int, int[])`、source 可 `prelude.cml`；`-NoBuild` 296 安装 guard 检索不到 → exit 4 非读数，0 票；FE-3 清单对 `0552` 刷新在做）。
- **`lane-loop-delivery`**：P1 R1 起手前 C3 清单只读核对（§七，4 硬缺 + ④ 时序）；`lane/release-0-3-0-p1-r1` ff 到 `0552cbe88aa7`（干净、0 提交）；等批 18。
- **`lane-kernel-tidy`**：239 #11 交回（30 红 = 28 旧 + 2 新案红）、WIP 推远端；C-1216-246 改码 `f62fdfcc75`（2 test 文件 +4/−4；grep 旧 hash 0；`--list-cases`、guards、trace 过；merge-tree 对 `0552` rc=0），待 297 后验证。
- **`lane-rule-engine-b`**：222 B 刀 1 第 2 次读数（11 红 = 8 旧 + 3 新；不绿不交回）；刀 2 根因定位（closure-params 参数布局 vs split half/half）。
- **`lane-stream-s3-fuse`**：C3 清单补字段工作单已下（`lane/release-0-3-0-c3-manifest`，1 Release，C3 15 计划 + 清单断言）。

## 十二、决策者派工（02:30 之后；回执见通道）

- **D-1220-24**：222 B e 组修折进刀 1（同根 d2）、取消刀 3、慢层新红 `jvp_vjp_f.fvm` 先在基上钉归属。
- **D-1220-25**：239 #11 末次（仍红：WIP 存档 + 开卡 + 用已落地收口）——已按实况更正为“尖上无提交、全卡 WIP”。
- **D-1220-26**：census 停；`check-node-kind-switch` 重写随 fsh-dev `8f3c6e085d` 进批 17。
- **D-1220-27**：222 B “already lifted” 走 A 的 `Jvp<F>`/`JvpTangent` 名义标签。
- **D-1220-28**：census 停、lanes=5；批 16 落即起 P1 R1；可加一车道 FE-2 S1 三/FE-3 清单。
- **D-1220-29**：222 B 刀 1 读数可做（不多花构建）；**lineage 判移动不落 integration**，下一刀换闭包端口判据。
- **D-1220-30**：新 `check-node-kind-switch` 进批 17；落点后在构建机上跑两测试、全树 census（报总时与 `--jobs`）、与今天读数比；不一致停用报。
- **D-1220-31**：FE-3 六点（D1 等 FE-2 ①②③；D2 旁表+删旧推类型；D3 两诊断归类型检查、CaptureAfterRecursiveCall 留内部不变量；D4 “一诊断一层”表；D5 旁表加声明身份；D6 fe-snapshot 重拍）。

## 十三、下一步

- **297 收尾**：判词 `new red`（**2 新红**：unitcache + `compile.tags/place.values`）→ 文档批（卡表 246/248 两行 + 本页 + backlog 卡 + `history.md` 04:15–06:00 + `item.toml` + `reports-index`）推 integration → `publish --job 20261219-203706-0552cbe8` 带卡发 → 核 `develop`/tag `promotion/297`/record/红表 182 数据行/留存 KEEP=2；298 待批 18 落点。
- **C-1216-248**（297 新红 `compile.tags/place.values`，最可能来源 C3 顶值图）：`lane-moved-witness` 0 构建复跑钉稳定/归属；修并入 `lane-stream-s3-fuse` 的 `c3-manifest` 车（≤2 Release；读 `place_value` 的顶值进帧 + 值库例仍绿）；落批 18/19；298 复核。
- **批 18**：C-1216-246（test-only，0 构建；已改码）+ C3 清单补字段（src，1 Release）+ fsh-dev 若动；落点后 seat-1 起 298（Release fast 整层）。
- **P1 R1**：C3 补清单落批 18 后换底起编（票 8；R1 先只做 1a）。
- **222 B 刀 2**（票 3/6）：端口判据 + closure-params 布局由端口读 + 3 红 + e 组 + jvp_vjp_f 两后端；0 新红才交回、才进批。
- **FE**：`lane-fmt` 297 后四件（两测试、全树 census、changed-since、旧-新对拍）→ S1 三清单；`lane-prl-each` FE-3 清单对 `0552` 刷新；FE-2 ① 起手（D-1220-31 六点在各自片内落）。
- **242 慢条目读数**：297 后 build-0 槽 `-NoBuild -Build release -Tier slow -Entry trans.jgir/gir_formats_and_json`；不行 1 Release。
- **收工**：GitHub Actions on develop；读数进 merge description；新红进 backlog；新工具日检；面板核对；工作树/已合枝/本地枝清场。