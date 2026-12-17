# 2026-12-18 凌晨协调者报点（北京时间 02:00 落笔；覆盖 12-17 22:00 之后的这一段）

上一页（`2026-12-17-evening-coordinator.cn.md`）停在 22:00：272 因 2 新崩 + 13 新红被拒，63C 的终值缺陷刚分诊。此后四个小时：**22:18 guard ratchet 停批 → docs 清理批后 173 落；22:32–22:50 63C+165+167+fsh-dev 落 `7a05f04b0a`；23:07 170/171 崩修落 `0a14c7fe72`；23:19 273 被拒（4 新崩 + 89 新红，根因 63C 终值/JOIN 缝）；23:51 p4c+57a 落 `44c554b074`；00:00–00:55 终值/JOIN/内联修、167 拷贝修、161 call-boundary 三枝交回并成批落 `f082546b75d7`（00:57）；01:01 晋级 274 起、01:10 读完被拒（4 新红 + 5 新崩，全在 nvm/prl；三点定位：5 例归 161 归属层、vmap 归 44c554 层，分别派修）**；3b 第 4 次（末次）Release 读在途；日终 CI `50097994449` 读完（同历次 failure）。**裁定**：D-1217-78/79/80、D-1218-1/2/3/4/5（第四节）。

## 一、位置（02:00 落笔时）

```
integration   f082546b75d7（批落，00:57:46；p1 29f706994e7e + p2 e83715f89a03）
              first-parent 44c554b07408 → a5fc2d0a5248（167 拷贝修）→ c49df0a6e5db（终值/JOIN/内联/夹具）
              → 29f706994e7e（161 call-boundary）→ f082546b75d7（seal；docs/diagnostics.md + coverage-table.json +2/−2）
              文档批 f6cf2e836d（= f082 + 本页/backlog/卡表/README/事项 history；只 internal/，01:44 推）
develop       96469866683353fab8b82760369d7f340ff3dd84（271 发布，19:43；274 未发布，仍是它）
271 红表      internal/reports/2026-12-17-promotion-271-reds.tsv（230 行）
274           读数 01:10:25 读完（job 20261217-170105-f082546b，tip f082546b75d7；记录号 2026-12-18-promotion-272）：
              8856 例 / 202 红 / 4 新红 / 5 新崩 / 16 turned-red-under-card → **拒，未发布**（见第二节）
3b            lane/rule-engine-3b-dependent-types：第 4 次（末次）Release 读在途（D-1218-3）；第 3 次读 430/48/4
CI            50097994449（develop 96469866，00:13:30 派，01:0x 读完）：failure（同历次）；见第五节
```

## 二、晋级：273 被拒、批落、274 被拒

- **273（记录号 2026-12-17-promotion-272；job `20261217-150926-0a14c7fe`，tip `0a14c7fe72ee`）被拒**（23:19:30）：total 8852 / pass 8488 / fail 293 / skip 66 / known 5 / signal 4；**new_reds 89、new_crashes 4、vanished 41、unread 0**；转向红且各有卡 15（C-1216-172×11、C-1216-151×3、C-1216-63×1）。判词 `new red and new crash`。两类根因：
  1. **63C 终值缺陷**：`retypeOpenStream` 把节点自己的 terminal 覆盖掉（D-1217-78 判 63C `loop.cpp` 检查正确、病灶在产出处）。lane-misc 建共用收窄入口 `narrowStreamByDeclaration`（`src/kernel/include/camel/core/type/composite/stream.h:121`，D-1218-1）并从六处调用（`Builder::retypeOpenStream`、`resolvePureStreamProducers`、`callExitTypeOf`、`visitFollowedBy`、`visitNRefNode`、`visitCastNode`）＋ inliner `callTypeOf`（`draft_inline.cpp:2427–2436`）；`T..` 调用边界拒绝（`terminalSealedValues_`）保留。
  2. **JOIN 缝**（D-1217-80）：4 新崩 = `ending_rounds_join`×4（旧管放行异质段）；lane-misc 加“接收元素可赋给 JOIN 结果元素（= 第二段答案元素）”的编译期点名拒绝；JOIN 夹具 6 条过（`ending_rounds_join`×4、`loop_terminal_ending`×2）。
- **41 条残红分四类**（00:25–00:40）：内联器同一规则 15 fast + 10 slow（共用入口修）；positions 20 条（按 D-1217-60 / `repetition.cn.md:56` 的声明头状态改旧夹具）；167 拷贝回归 4 条（`append_after_the_copy` 四后端错值；`64f8c0661e` 无条件跳 `loopRef` 的错，lane-on-place 修成未撤回）＋ 2 条 `loop_terminal_lift` 夹具。**172 的 11 条不在其中**：lane-misc 的 12-plan 读没覆盖 `split`/`transforms`/`modules.autodiff_library_reverse`，**终值修没清掉它们，172 未关**（274 仍红，卡在表里按卡带）。
- **274 被拒**（01:10:25；job `20261217-170105-f082546b`，记录号 `2026-12-18-promotion-272`；8856 例）：**202 红 / 4 新红 / 5 新崩 / 16 turned-red-under-card（C-1216-172×11、C-1216-151×3、C-1216-103×2）/ 0 re-run timeout green**；判词 `new red and new crash`。**5 新崩全 SIGSEGV、全在 nvm/prl**：
  - `opt.e9 rc04_seed251.without_the_pass.nvm`、`rc04_seed251.inline.nvm`（同例 fvm/jit/prl PASS；程序是“inline 体里的二元循环”）；
  - `modules.rules_libraries rules.accuracy_scalar_log1p_rule`、`rules.accuracy_scalar_expm1_rule`（`std::nvm`；原挂 C-1216-103 的旧红，**现在变新崩**）；
  - `compile.rulesets vmap_transform_prl_linear`（`std::prl linear=true`）。
  - **4 新红** = 前三条崩 + `tools.debugger debugger.explain`（exit 1，debugger 全在回 “No task selected or target invalid”，14/21 checks fail）。
  - **归因（01:15–01:25，三点定位用各自现有 build 零构建跑这 6 例）**：161 树 `publish-2`（`44c554+161`，无 a5fc/c49）**6 例全红**；`split-branch-ports` 树（`44c554+a5fc`，无 c49/161）**只红 `vmap_transform_prl_linear`，其余 5 例 PASS**（run `20261218_011531_30424_wlge`）。⇒ **5 例（`rc04_seed251`×2 nvm、`rules.accuracy_scalar_{log1p,expm1}_rule` nvm、`debugger.explain`）归 161 的 `29f706994e7e`（调用边界归属：`exec_plan.cpp`/`nodevm.cpp`/`gotovm.cpp`/`taskflow.cpp`）**，`debugger.explain` 是 “Target unreachable (connection failed or timeout)”——被调试的运行进程起不来，同源；**a5fc 排除**；**`vmap_transform_prl_linear` 归 44c554 层**（0a14 绿、44c554 起红；与 161 无关）＝ p4c 3 笔（`e647720a2d`/`aa42f0883f`/`33a73534ea`：jvp/transpose/fill）或 57a 4 笔（`4f9019dbb6`/`5c4600f4d1`/`6183fda08b`/`1dcc9eb344`：range fact、`operator_semantics.h`、`writings_driver.cpp`、`graph.cml`）；该条 desc 写 “a branch merge reads the plan its scheduler holds … the graph's fact slot may release”，崩在 f 的 `REINTERP` 印完、g 的 trace 未出 → 57a 的 `writings_driver.cpp`（规则改写“调用穿过同一函数值”，`xs->map<func … f(x)>` 正是）头号；已派 lane-rule-engine-b 用现有 build 在 57a 树 `1dcc9eb344` 单跑这条（run `20261218_012002_28784_uape`）：**SIGSEGV 复现 → vmap 归 57a**（p4c 3 笔无调用路径进该用例；lane-on-place 零构建核过）。
  - **修的口径（D-1218-5）**：275 **只带定位出的那一枝的修**（单枝单趟）；161 修 `29f706994e7e` 的 5 例；vmap 若是 57a/p4c 的另起单枝、单独落批/换一趟。**修后起 275**。

## 三、落批（22:00 之后）

| 批/落点 | 合进来的是什么 | 读数 |
| --- | --- | --- |
| 173 · `186a655811` · 22:20 | `facts.fact_kinds.txt` +1 行 `core.sequenceUse`（lane-prl-each 枝 `lane/release-0-3-0-facts-kind-names @ f63ff58009`）；p1 `77acedcbcc`（docs 清理批：按留存清 5 份无引用旧报告，internal 303/300→296/300） | 8/8 fast、12/12 all、0 新红/0 崩；builds 0 |
| 63C+165+167+fsh · `7a05f04b0a` · 22:50 | 63C `33719193d6`（终值三处）、165 `2d732412fd`（融合循环消费者）、167 `425370b352`（loopRef/rounds）、fsh-dev pin `25c9d7afac`；33 文件 +1761/−743；builds 1/85.2 s；guards 14；moved 8550→8556 | 各枝读数见 22:00 页；273 后来读出 63C 终值缺陷 |
| 170/171 崩修 · `0a14c7fe72` · 23:09 | `lane/release-0-3-0-nested-loop-cut-crashes @ 5434d36fd2`（2 文件 +9/−6：`gotovm.cpp` −6、`split_loop_cut.cpp` +9）；builds 1/91.4 s；total 332.9 s | 273 读数两崩消；**273 自它起** |
| p4c+57a · `44c554b074` · 23:51 | p4c `lane/release-0-3-0-nested-loop-cut-p4c`、57a `lane/rule-engine-57-range-facts @ 1dcc9eb344`；fsh-dev inTip 跳过 | 见 161 读数与 274 基 |
| **`f082546b75d7`** · 00:57:46 | merge-seat-1：`a5fc2d0a5248`（loop-copy@`18fb720555f2`，只 `storage_reuse.cpp` +49/−48）→ `c49df0a6e5db`（loop-terminal-fix@`feaa9afcefaa`，19 文件 +204/−79；63C `loop.cpp` 未动）→ `29f706994e7e`（call-boundary@`3150380337a9`，16 文件 +1231/−239）→ seal；base→tip **37 文件 +1485/−367**；builds 1/203.4 s、total 686 s；**guards 14 全过**（internal 298/300、84527/85000）；moved 8560→8560；porcelain 0；覆盖重生成 82.4 s、diagnostics 7.1 s、host regen 85.8 s；三枝 `merge-base --is-ancestor` rc=0、第二父==枝尖 | 各枝：167 拷贝 122=114/8/0；lane-misc 673=646/27/0；161 Final A 667=595/67/4 崩/5 skip、Final B 147/147；**274 整层拒**（见第二节） |

## 四、裁定（D-1217-78/79/80、D-1218-1/2/3/4/5）

- **D-1217-78**：63C `loop.cpp` 的检查**正确、不放松/不删**；错在产出处（类型标注透明度把 `T..` 写成 LOOP 节点类型）。
- **D-1217-79**：3b 加 1 次 Release；夹具改动须引出设计原句；条件只拒写（第一处写是 `println`）；“仍红就停手交回、带卡”；不靠改期望通过。
- **D-1217-80**：JOIN 缝——接收元素须可赋给 JOIN 结果元素（= 第二段答案元素），否则编译期点名拒绝；不做异质段；夹具按 63C 规则（positions 只含声明头状态，`repetition.cn.md:56`）；期望不动；同 lane-misc 事项 `loop-stream-delivery`。
- **D-1218-1**：终值覆盖是第三处同错，**不按点补**；建共用收窄入口（六处 + inliner 调用）；grep 流类型上的 `setNodeDataType`/`setNodeType`；`T..` 调用边界拒绝须成立；167 拷贝回归正确值与 `COPIES` 回 `in-place 0 copied 1`（修成未撤回，不撤回 `64f8c0661e`/`425370b352`）；`path_assigned` 30 分配另开卡。
- **D-1218-2**：3b 的 `generic_dependent` 夹具改动认；`condition_that_rewrites_is_refused` 期望改 15:13 后**更名**为它现在测的事（条件的写被拒、读改写算依赖）并**加正条 `condition_rewrite_allowed`（条件调 rewrite 允许）**；cost/key 的 `pick.*` 修认。
- **D-1218-3**：3b **第 4 次 Release 批**——返回类型 `Match<rules>` 实例化是 D-1217-11 的另一半（形参与结果同一实例化点，不另开结果专用路）；`result` 夹具（`result_target.cml` 无 waits）认；**Help 旧文本（`EffectInRuleCondition` 说 “a commit or a rewrite … acts”）记卡、排在 3b 落后第一个文档批**（需小构建枝，registry 牵生成物）；`src/kernel/diagnostics/registry.tsv:305` 等四处。
- **D-1218-4**：3b 落不落的口径——优化器/内联那 3 条（`opt.camel_optimize.pass_word`×2、`camel_inline.two_level_call.by_camel`）在 271 是绿的，3b 改写规则后不触发＝让已能用功能失效，**不能带卡落**；第 4 次（末次）仍照原口径（同一实例化入口；优化的三条若同源一并修；每趟先零构建钉死再建）；**读完仍有这 3 条红 → 3b 留枝不落、停手交回根因，等决策者看了根因再批下一趟**（预算不是理由）；generic 4 条即使单独绿也**不拆开先落**——3b 是一件，回归不清不进尖。
- **D-1218-5**：274 三点定位的做法认；**161（调用边界的计数移交，四后端运行期语义）与终值修、拷贝修同批同趟晋级，违了 D-1216-56/D-1217-16“语义级的批单独一趟”**——今天第三次因合读要二分。以后**计数/所有权、循环交付、类型收窄这类改动各自单独一批、单独一趟晋级**，哪怕多等一趟；**275 只带这次定位出的那一枝的修**。

## 五、读数与在办

- **161（lane-loop-delivery）**：交回认（`3150380337a9`，2 笔基 `44c554b07408`；窄 4 plan 231=229/0/2；Final A 667=595/67/4 崩/5 skip；Final B 147/147；目标 20/20；7 个 `jvp_loop` 崩消；67 红 = 271 表 25 + 273 新红 34 + 273 新崩 4 + `join_order`×4 有卡）。**274 判词定位**：5 例（`rc04_seed251`×2 nvm、`rules.accuracy_scalar_{log1p,expm1}_rule` nvm、`debugger.explain`）归它的 `29f706994e7e`（`exec_plan.cpp` 866 行、`nodevm.cpp` 115、`gotovm.cpp` 65、`taskflow.cpp` 63；fvm/jit 同例过、nvm/prl 崩）；这是 161 与终值/拷贝修同批同趟的代价（D-1218-5）。修枝 `lane/release-0-3-0-call-boundary-nvm-crash`（基 `f082546b75d7`）在改。
- **3b（lane-fmt）**：第 3 次读 `20261218_005717_13340_4mah`（11 plans，430 pass/48 fail/4 crash，预算 4）：己红 7 = `compile.match.generic_dependent_types_per_instance`×4 + `opt.camel_optimize.pass_word`×2 + `camel_inline.two_level_call.by_camel`×1；已清 cost/key 8、`result` 4、conditions 1。后三条是 3b `127a8cb30c` 改写 `opt::optimize`/`opt::inline` 规则后不触发（271/273 皆绿，非旧红）。**建前零构建（01:30）**：返回类型根因在 `typevar.cpp` `substituteTypeVars`——`$value:` 查表嵌在 `asTypeApplication` 分支内而被 `paramCount()>0` 挡住，提到其前即同时服务形参与返回类型；`c`（`read_match` 取 `Match` 在 `view` 块外）→ `HandleOutsideBlock`（`final.cn.md:490`“句柄出不了 view 块”），包进 `view` 即可（仍是 outside rewrite）；`d`（`read_metric<rs>` 变量规则集）with 形参函数类型留未定 `Match<rules>` → 运行期“Every type on a committed graph is determined”拒——**设计问**，第 4 次不碰；**优化器 3 条不同源**：`pass_word*` = `opt::algebra → rules::simplify → native rewrite` 改了 `main` 可达的 `subject` 图；`two_level_call.by_camel` = `opt::inline` 新 unfold 规则一趟只展一层、两趟才成。第 4 次（末次）带 `typevar.cpp` + `c` 夹具最小改；**读完仍红即停手、留枝不落、交回根因；不做第 5 次**（D-1218-4）。
- **日终 CI `50097994449`**（develop `96469866`，`workflow_dispatch`，00:13:30 派）：**conclusion failure**（历次皆 failure；上次 12-13 `49129294698` 也 failure）。Source headers success（12-13 失败）。linux-x64 `Build (Release)` 失败：`CMakeLists.txt:622 (find_program)` `Could not find CAMEL_EXPORTS_NM … llvm-nm`（要求自 10-21 `97ae8c4b68`，runner 镜像缺 `llvm-nm`；12-13 同样失败）——CI 基础设施，非代码。mac `Test (smoke + feat)`：total 9782 / pass 5475 / **fail 192** / skip 4112（back end not selected 3863）；win：total 9782 / pass 5697 / **fail 178** / skip 3904；较 12-13（mac 194 / win 180）：mac +30/−32、win +31/−33；新增以 271 表/卡表已知红为主（63C/fannkuch/join 族，`f082546b75d7` 已修）；不在 271 表也不在卡表的 mac 40 / win 22（`selfchecks.lib_args`、`runner.timeout_records_the_cpu_of_a_*`、`facts.self_check` 等）——平台/CI 专有，无 CI 基线可比。**卡 C-1216-176**（CI 基线 + runner 补 `llvm-nm`，归决策者/工具）。
- **新卡**：C-1216-174（Help 旧文本，小构建枝，3b 落后第一批）、C-1216-175（slow 残 4 条，不在 12-11 基线；slow 不入 fast 闸）、C-1216-176（CI 读数/基线，归决策者/工具）、**C-1216-177**（274 的 4 新红/5 新崩：161 与 57a 各修一枝；新崩不入表，卡表只放 `tools.debugger debugger.explain` 一行，修绿即删）。**172** 的 11 条仍按卡带，lane-misc 在做零构建诊断。
- **在办**：lane-loop-delivery 修 161 的 5 例（`publish-2`，新枝 `lane/release-0-3-0-call-boundary-nvm-crash`，基 `f082546b75d7`）；lane-rule-engine-b 修 57a 的 vmap（`lane/rule-engine-57-vmap-crash`，基同）；lane-fmt 第 4 次（末次）读 → 按 D-1218-4 交回；lane-misc 零构建诊断 C-1216-172；02:00 文档批已推 `f6cf2e836d`。

## 六、下一步

- **274 修**：两枝**各单批单趟**（D-1218-5）：**275 只带 161 的修**（`lane/release-0-3-0-call-boundary-nvm-crash` 落批 → `promote.mjs start --publish` 起 275；vmap 新崩仍在，若拒属预期——逐条报、不重跑）；275 读完后落 57a 的 vmap 修枝，再起 276（0 新崩 + 新红有卡才过）。落 develop 后清理（先树后枝、归档标签、事项 `branches` 更新）。
- **3b**：第 4 次读回 → 按 D-1218-4 留枝不落、交回根因（`d` 设计问 + 优化器两条）；等决策者看根因再批下一趟；Help 小构建枝等 3b 定。
- **02:00 文档批**：已推 `f6cf2e836d`；归因确认、D-1218-4/5、3b 建前零构建与 C-1216-177 的补充随本页同一批追加一笔文档提交。
- **下一条回报**：06:00 报点（或 275 判词 / 3b 交回出来当轮报决策者）。