# release-0-3-0 协调者报点（10:00）

本页只记**读数与判定**，不记过程叙述。尖与 sha 一律是可 `git` 复核的字面值。

## 一、尖

- `integration`：`61a3c1fecb` → `4e2c8f0bba` → `2429f86b5f` → **`976e322e13`**（四次推进，全是合并提交）。
- `develop`：**`a13b40da61`**（`187` 晋级，今天未再动；`187` 的 55 条红全有卡，`new_reds 0`、新崩溃 0）。
- 两席并行：座位 1 走编译批，座位 2 走计划/测试批。今天两席各推 2 批，**没有互相抢尖**。

## 二、合并批账

| 批 | 推出的尖 | 合入 | 读数要点 |
|---|---|---|---|
| C4f | `61a3c1fecb` | `557` `867` `871` `833` | `merged 4 / builds 1, 43.7 s`；`moved-entries 8126→8128`（两条新增各有归属）；期间我推的文档批 `af81c12161` 按 `arrivalClass` 自己重合、未重编 |
| C4g | `4e2c8f0bba` | `850` | `builds 1, 106.3 s`；`callAcrossFaultBoundary` 枝上 6 = 合并树 6（定义 1 + 真调用 3 + 注释 2）；`isFaultBoundaryGraph` 仍在 `:50`/`:517`（归 `884`）；`prl`/`macro` 三名 11 处是 `883` 保留原样 |
| C5a | `2429f86b5f` | `619` | `builds 1, 68.6 s`；生成物步骤末行 `the tree that is pushed carries every generated file current`；`moved-entries 8128→8129`（`619` 新增的"只装内核"用例） |
| C4h | `976e322e13` | `778` `761` `716` `784` `two-names` | `merged 5 / builds 0`（纯计划与测试）；`784` 四后端 `total 53/pass 53/fail 0`、无 `differs from …` |
| 失败一次 | — | `882` 的批 | **编译失败、未推、座位已复位**：`850` 刚落尖在 `exec_plan.cpp:2247` 新增 `normUsersOf`/`withUsersOf` 调用点，而 `882` 删这两个 API 时那行还不存在。已重放交回 `07cafea830` |

守卫基线（每批末行原文）：`check-operator-uri-literals **373/373**`、`check-internal-lines **82669/85000**`、`check-internal-files 281/300`，其余 0/0 或 49/49。

## 三、交回与判定（按卡）

| 卡/枝 | sha | 判定 | 读数要点 |
|---|---|---|---|
| `C-1210-833`（`idx_arr` 例外行） | 只读，未提交 | **删不掉**（不是没做） | 删行后 `ruleKeyOf` 七条路径全不命中（尾词 `idx_arr` 也问不到元数）⇒ `nullopt`；实测 `rulesets` `pass 39 / fail 0` → `pass 37 / fail 2`，其中 `vmap_batches_the_element_of_a_row.fvm` 是**行为红**（`REINTERP … asked=1 found=0 missing=1`，落点 `vmap_row_element.cml:28`）；把律头改 3 元也不通（归档到 `…/3` 而节点问 2 元） |
| `C-1210-833` 第三笔 | 进行中（`cmc-readback`） | 机制步 | 决策者 `D-1207-813`：律头在 GIR 就绪后解析一次、键钉进 `RuleObject`；归档按键、`ruleKeyOf` 按 URI 直查、删尾词兜底、例外表 2→1 |
| `C-1210-871` | `f749331378` | **式子留一处** | 唯一算式 `frame.h:755-757`；`GCGraph::frameSize()`（`runtime/graph.cpp:3042`）与 `GraphDraft::frameSize()`（`runtime/draft.h:547`）各一行调它；删 `adopt` 互校 GUARD；`para/handoff` fast 改前/改后均 `total 32 / pass 11 / fail 0` |
| `C-1210-884` | `c70b7119c6` | **删死否决** | `compile.cpp` 8/13；改前/改后 opcode 逐行 IDENTICAL（`forms.cml` 186 行、`compiled.cml` 109 行）；"不可达"三步链（`FaultsBecomeErrors` 只在 `builder.cpp:1287`、try 体一律经间接调用、故 `isFaultBoundaryGraph(callee)` 恒 false） |
| `C-1210-886` | `5de6321c41` | **导出侧可 import/可调用** | `multiply(x, w)` 与 `x * w` 各印 `32.0`；不 import 时首错 `Unresolved reference: 'multiply'`（`9:17`）；判据③**只到编译解析**，不算"律被找到"；判据④改前就红 21 条、改后逐条相同（`delta 0`） |
| `C-1210-864`（+`855/856/857`） | `c103f115aa` | 四卡杂活同枝 | 计划层 `total 153 / pass 73 / fail 0`、`reds 0`；新条目 `each.linear_way_on_one_worker.prl` PASS |
| `C-1210-497` | 只读 | **4 条产品已修、1 条期望过期、0 条产品缺陷** | 四条 PASS（修它的是 `b4cc06730a`）；`defun.stream.pull_lowered` 的红是类型的**资源子句**（`pure`）现在该印出来，改期望不改产品 |
| `C-1210-882` | `07cafea830`（重放） | 可编 | `exec_plan.cpp:2247` 用 `graph.view().users(ref, PortGroup::Normal/Context)` 覆盖 `norm`/`with` 两路；`para.exec_pred` `total 31 / pass 28 / fail 3`，三条红是**尖上既有**（卡 `C-1210-828`） |
| `C-1210-878` | 进行中 | 前置已解除 | `619` 落尖后开工；判据含 `installcheck --kernel-only` 下 `""` 与 `array` 都可用 |
| `C-1210-748` | `d1e8431d58`（换底中） | 漏排已纠正 | 我漏排 12.7 小时；已让它换底、`ast_hashes.txt` 取整合侧由批重录 |

## 四、决策者派工回执（`D-1207-807` … `D-1207-813`）

- `807`：`883` = `runAcrossBoundary(exitType, run)` + 每后端激活；`850` 落尖后做。
- `808`：`833` 三笔 + `886` 范围 + "最后一行随表走、`RULEKEY-EXCEPTION` 输出一起退"。
- `809`：`860` 不算结；四处回答"同一个问题还是不同"；一个函数按类型与值回答。
- `810`：`187` 派工（taken，结果已报）。
- `811`：两处不算结——① `833` 的 `idx_arr` 行（**已回读数：删不掉**）；② `871` 的"式子留一处"（**已落地 `f749331378`**）。
- `812`：`891` **不开**——"对边界图的调用不作尾调用"不管边界体**内**的尾调用；要证据而不是推理。证据已取：`pick(1)` 那一臂 `risky(0)` 除零，`std::nvm` 与 `std::fvm` 各跑一次，输出**逐字相同** `-99 / 100 / still running`（`RUN_EXIT=0`、`TREE_STATE=clean stage=after-plan`）⇒ **错误值，不是终止**，按判据收工。
- `813`：`833` 第三笔的机制（"一次解析、存结果、两处用同一把键"）已派。

## 五、队列与在飞

- 座位 1：`776`+`864`+`internal-numbers`（重合中）→ `882 @07cafea830` → `757` → `863` → `775` → `886` → `854` → `853` → `871` → `644` → `889`。
- 座位 2：第六条 `macro-constant-judged-by-nature @e424fcf579`（探窗中）。
- 在飞：`cmc-readback`（`644`）、`libcamel-s2`（`878`）、`each-strings`（`479` → `497` 改期望）、`misc`（过时卡清账）、`prl-each`（`748` 换底复核）、`slimming`（等 `882` 落尖做 `890`）、`oper-shape-guard`（`884` 已交，等 `887`/`883` 点名）、`witness`（`871` 已交）。
- 闲（受分支闸约束）：`enter-shape`、`streams`、`ssa-tail`、`editview`、`prl-each-race`、`rules-engine`（`889` 待门）。未合 `lane/` 枝 **19 条**（闸是 20）。

## 六、今天新定的读数口径（要写进 `internal/collab/`）

1. **删 API 的枝与"新增调用点"的枝之间没有文本冲突，只有编译冲突。** `merge-tree rc=0` 对它们不构成证据；换底之后必须**真编一次**才算交回。实例：`882` 删 `normUsersOf`/`withUsersOf`，`850` 落尖时新增了 `exec_plan.cpp:2247` 的调用点。
2. **"式子留一处"之后，互比式判据按构造抓不住算式本身。** 注入 `+1` 时三个读数一起偏、两两相等恒成立（`871` 的 `checked=38 agree=yes` 全绿）。要抓算式错一位，只能靠**绝对读数**（`size == 40 + 8 * slots`）。这条推翻"留一处就更安全"的直觉：**留下的那一处必须有绝对钉子，不是相对钉子**。
3. **`node-kind-switch` 今天不可用**：整层 `2456 s` 与窄段 `2477 s` 两趟都 `exit 124`、checker 无输出 ⇒ 记"**未测量**（量具时限 `2400 s` < 改动面）"，**不是红、不是 0**，今天不再跑第三次。
4. **`check-doc-links` 的汇总行会把"本次运行退出码"当成检查器退出码**：同一趟内层两次 `--- check-doc-links: exit 0 ---`、`checks: 1 run, 0 failed`，汇总却写 `check-doc-links exit 1`。**汇总行的检查结论不可信，看内层那几行**（工具债，归元层）。
5. **"0 命中"先问"这个路径下有没有东西可命中"。** `test/cases/opt/progen/*.py` 不存在 ⇒ 那条 grep 的 0 是空读数；真证据是 `test/tools/progen/` 的 5 处 `README` 全为注释、且无一处以文件方式读它。
6. **slow 层的红要查 slow 红表，别拿快层 `187` 表对账。** `para.exec_pred` 的三条 `predecessors` 红有卡（`C-1210-828`），今天有人在快层表里找不到就以为无卡。
7. **"期望过期"改期望要给两条证据**：设计页原文（依据）+ 反向注入（证明这条钉钉的是新性质）。`497` 第 4 条的 `pure` 资源子句即此。
8. **决策者要 hostname 时只能给 ssh 别名**：`camel-remote` 的日志里没有 `uname -n`，`-RunCamel` 也做不到 ⇒ 报 `88zjwei`（构建树 `/home/zjwei/camel-work/.slots/build-2`、用户 `zjwei`）并明写"机器名未取到"。

## 七、债务与我的失误

- **`748` 漏排 12.7 小时**（交回后没进队列，插件点名）。已纠正，记在我名下。
- **写给 `rules-engine` 的 cwd 写错**（`Camel-wt\rules-engine`，实际是 `Camel-wt\fault-850`）；它按手册停手报我，没写主检出。
- **`864` 派工时没在板上立行**，事后补立 `task-643` 并结账。
- **构建预算**：`884` 5 次（第 5 次预算外，决策者认账）、`871` 3 次、`misc` 3 次（第三次是"改回 ⇒ 绿"必需的独立二进制）、`633`/`641` 2 次、`882` 3 次调用（1 全量 + 2 增量）。
- 未完成：`890`（等 `882` 落尖）、`889`（等 `644` + `886`）、`863`（45 文件最大批未合）、`test/` 内部编号第二类（等 `863` 的机制）、`748`（换底复核中）。

## 八、10:00–14:00 的方向

1. 先把 `882` 重放的批落尖（它挡着 `890`），再让 `890` 起。
2. `863` 那批（45 文件）单独排一个干净窗口，批后带"生成物步骤跑过 + 末行原文"。
3. `644` 与 `886` 落尖后立刻派 `889`（最后一行随表走）。
4. `node-kind-switch` 今天不跑；报"未测量"。
5. 合并批继续按"档位不同分席"走，纯计划/测试的批不编整树。
## 九、过时卡清账（只读清单，行改动在下一个报点一次落）

`lane-misc` 按只读方式核了 18 条，判据一律是可复核的命令。分组与建议如下，**本页只记清单，backlog 的行改写攒到 14:00 一次落**（避免与在飞的合并批抢同一份文件的写入窗口）。

- **A 组 7 条（最堵）**：行里的枝已经合进尖、行仍写"待合/在做"。判据 `git merge-base --is-ancestor <枝> origin/integration` 全部 `rc=0`：`C-1210-784`（正文那句 `rc=1 ⇒ 未进尖` 今天错）、`C-1210-810`、`C-1210-813`（第二笔 `035ab858dd` 也已进）、`C-1210-843`、`C-1210-871`（状态栏填的是日期不是状态词）、`C-1210-805`（状态栏不可解析）、`C-1210-795`（枝是 `657` 的，**保留**）。
- **B 组 6 条（工具面已成立、行仍写"在做"）**：`C-1204-144`（`from-batch`/`batch-reading`/`recordStands` 在 `scripts` 与 `test/tools` 各 **0 行 0 文件**）、`C-1204-167`（按 run id 取 `summary.json`，本趟 run 上有原文）、`C-1204-169`（每次 run 自己的 `.out`）、`C-1204-168`/`C-1204-183`（载体在树里，**各需跑一次**，未跑）、`C-1204-47`（只有 `6d8595e1f6` 落尖，broker 那半的载体不在树里）。
- **C 组 2 条（计划页小残留）**：`release-0-3-0-plan.cn.md:78` 的三项今日逐条核过（`collect()` 有活调用链 ⇒ 不成立；`test/` 剩 46 处已立卡；`std::macro` 已按性质 + 两例钉住），`2026-12-04.cn.md:79` 只改其中两项，另三项（头文件牵连、Device 切向量、原子块）**没核、不许一并划掉**。
- **D 组 3 条（保留）**：`C-1202-17`（故意冻结、只改更新时间）、`C-1204-184`（`host-tokens.sh` 不在树里，读数只能从宿主取）、`C-1210-797`（昨天开卡）。

