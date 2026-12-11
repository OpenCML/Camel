# release-0-3-0 协调者报点（188 落定后，09:00）

基线：`integration 03743e4c01`（188 的记录页已进）、`develop 642d6051fc`。报点用北京时间。

## 〇、188 晋级：发布闸三项全过

- `job 20261210-235355-642d6051`，起跑 `07:53:53`，起跑尖 `642d6051fc10`，`elapsed 6m04s`，末行 `[done] no new red`。
- 读数：`total 8290 / pass 8157 / fail 53 / skip 75 / known 5`，红表标题 `# 58 failed in this layer; 5 taken in as known; 53 left in this table`；`backends: all`（全开十种）。
- **新红 0、未归属红 0、崩溃 0**；`vanished_reds 2`（旧红不再红，是好转）；`timeouts_rerun.count = 0`（没有超时重跑）。53 条留在表里的是 187 红表里的旧红（`consistency.entering 4`、`consistency.entry 4`、`opt.camel_optimize 4`…）。
- `develop` `a13b40da61 → 642d6051fc`，`tag promotion/188` 指同一 sha；记录页 `03743e4c01` 进 integration。
- 范围一句话：`a13b40da61..642d6051fc`，含 `557/867/871/833`、`850`、`619`、座位 2 的五条计划/测试、`776`、`864`（四卡）、`internal-numbers`、`882`。

## 一、这一段的尖

- **`642d6051fc`**（座位 1 的 C5d）：`base 976e322e13` ⇒ `merged 4 / skipped 0 / builds 1 / 245.6 s`，四条 lane 是 `776`（40bf0fc6b2）、`864`（6ff4345d43）、`internal-numbers`（b1514fee60）、`882`（8d60901162）。
  - **`882` 这趟真编过了**：它删的两个 API 是 `850` 在 `exec_plan.cpp:2247` 新加的调用点，文本不冲突、编译才暴露——"删 API 的枝要真编一次才算交回"这条兑现。
  - `moved-entries 8133 → 8134`：`consistency.comprehension/each.linear_way_on_one_worker`，是 `864` 卡面新增的条目，不是抖动。
- **我自己的两笔文档批**（`59580f8dde` 报点页 + `a2a18fec2a` 索引行）都被 `arrivalClass` 判为"不碰构建输入"⇒ 批自己重合、未重编。**但第一笔漏跑了 `reports-index`，把尖弄红过一次**（见第五节）。

## 二、交回与判定

| 卡 | 枝/提交 | 判定 |
|---|---|---|
| `878` 执行器工厂装进内核登记表 | `78bf216d11`（父 `a2a18fec2a`，1 笔） | **完成**。`--kernel-only` 下 `protocol ""` 与 `protocol array` 都 found、`protocol std: missing` 作对照；`12/12` 改前改后一致；`registerExecutorFactory` 在 `src` 0 命中；换底后第 3 次真编（926 步）绿。**关键读数：`""` 是新增登记、不是把 context 上的登记挪位置。** |
| `748` 写字判断收成一个函数 | `68e2c2c288`（基 `642d6051fc`，2 笔，`5 files +193/−57`） | **完成**。GCT 侧 `writtenNameOf` 只剩一处定义 + 两处调用；遮蔽最小例改前**不是误报而是七条 `SIGSEGV`**、改后三后端绿；真"体外写"仍报；计划 `160/159/0/1`；`moved-entries +2`。 |
| `854` 退掉 `attempt` 那层变换 | `96b44bd620`（换底到 `642d6051fc`） | **完成**。一处文档冲突按"以尖为准"解掉（保留尖的 `kFaultIsolationUri`/`__isolate__` 术语 + 它的事实"`attempt` 不再命名任何东西"），冲突标记 0；`6 files +21/−97`；文档侧旧术语 0 命中。 |
| `644` 833 第三笔（按组归档） | 未提交、`D:\Temp\833-third-wip.diff` | **停在决策点**。A 对照：带"读 body"三趟 `pass 8 / fail 31 / 29 SIGSEGV`，关掉它 `pass 36 / fail 3 / crashed 0`；根因是泛型律头在归档这一刻没有 body。决策者 `D-1207-815` 改按"单态头键=算子 URI、泛型头键=重载组+元数、按名字解析 `x[i]` 落到 `__idx__`"重做。 |
| `479` 边界体超声明（`PassEffectBeyondType`） | 只读方案 | **尖上已认领红**。决策者 `D-1207-819` 否掉我"不覆盖就不展开"的默认，改为先答事实（`time::timed<int, Net>` 被几个调用点共用、回调是否同一个），再分"共用/专门生成"两条修法；读侧盲点另开 `C-1210-897`；`verify_script` 补断言随修法同一笔。 |

## 三、派工

- `D-1207-816`：起 **188**（座位 1 起、已发布）；buffer 转开发六项各有去处：`883`→witness、`833` 第三笔→cmc-readback、S2→libcamel-s2、`892`→editview、`893`→slimming、`809` 切片界限→oper-shape-guard 的 `887`；`811②` 帧字节式子留一处已交（`871`，在队列里）。
- `D-1207-817`：设计页 `docs/design/release/internals/provenance.cn.md`（`fsh-dev`）⇒ 两张卡 `894`（编辑接口记改写，enter-shape）、`895`（调试器按链读回，blocked_by 892+893）。
- `D-1207-819`：`479` 的修法按其两分法走，读侧盲点开 `897`（已派 `prl-each`）。
- `883` 交回把 `macro` 单列 ⇒ 另立 `896`（`blocked_by` 883），并把"883 收 prl/macro"拆成两笔的理由报决策者。
- `748` 的 `task-558` 已被删，另立 `task-653` 承接交回与队列。

## 四、队列

188 已落定 ⇒ `757 @435151c8ba` → `775 @5879dc269d` → `886 @5de6321c41` → `871 @f749331378` → `878 @78bf216d11` → `854 @96b44bd62083` → `853 @a3b7ed96c6` → `748 @68e2c2c288`；`863` 换底中（与 `784` 在 `cpp.plan.toml` 文件尾撞车）；`644`/`889` 停在决策点。

## 五、债务与我的失误

- **我自己把尖弄红了一次**：给 `internal/reports/` 加页没跑 `node scripts/reports-index.mjs`，尖过不了合并批的 cheap check，把座位 2 的第六条挡在门外。处置：补推 `a2a18fec2a`、在合并树上 `--check` = `rc 0`；"加页必须同批跑生成器"定为纪律。
- **`lane/` 未合枝一度到 20 条（闸线）**：`892` 开枝后其余三条先做只读备料，`C5d` 落尖后回到 16 条再陆续放行。
- **派工撞车（一棵树两个写者）**：`854` 我先后发给了 `streams` 与 `slimming`，实际经手是 `rules-engine`，`ruleset-param` 那棵树一度两个写者（一读一写，未损坏）。**纪律：派换底前先用 `git worktree list` 对"枝→树→人"三列，不按枝名猜人。**
- **预算方法债**：`644` 第 3 次是编译错（`optional<shared_ptr<…>>` 解引用）、`878` 第 1 次漏 `passKernelOf` 最后一处。
- **工具债**：`reports-index.mjs:15` 注释说"没有门调用它"而实际有门（`D-1207-818` 已改，`-Check` 表也加了它）；`check-moved-entries.mjs` 恒 `return 0`（不加门，走车道纪律）。

## 六、新读数口径（已进 `internal/collab/reading-discipline.md` 第 7–14 条）

删 API 与新增调用 = 编译冲突而非文本冲突 / 折成一处式子要绝对钉子 / 零命中要有非空目标 / 先读层再读条目 / 过期期望要设计原句 + 为什么注入打不红 / 超时两次记未测量 / 卡面的"现状"是待核断言 / 绿时不吭声不算覆盖。

## 七、下一段方向

1. 批跑起来：`757`→`775`→`886`→`871`，第一批发顺带合 `fsh-dev` 的尖 `b8b89afe33`。
2. `863` 换底回来立刻补批；`854` 已就位，`853` 可以跟。
3. `883` 落四后端 + `fault_isolation.h`（`macro` 走 `896`）；`897` 修读侧盲点；`479` 等事实答案。
4. `894`/`895` 按前置排：`895` 在 `892`+`893` 之后。