# 负责人定的规矩，以及守住它们的机制

本页列负责人亲口定下的流程规矩。每一条都写明由哪段程序守住，所以"这条规矩还在不在"由程序回答，不靠交接页里的一句话。这些规矩都是有人用一天的活换来的约束：在负责人改口之前一直有效，下一条车道不能拿"更保险""判得更准"做理由加重测试或合并流程。

本页和 `test/tools/owner-rules.test.mjs` 受保护。改动它们的提交，说明里要带一行 `Owner-Rule-Change: <规则编号>`，编号是下表第一列里被改的那条（新增规则就写新编号）。规则的来由靠表里负责人的原话追溯；派工号是内部排期用的，不进提交说明。没有这一行，推 `integration` 时 pre-push 钩子会拒；插件同时把这笔改动作为急件报给负责人。

## 读数归改动它的车道

| 编号 | 规矩 | 负责人原话与日期 | 由谁守住 |
|---|---|---|---|
| `merge-compile-only` | 常态：合并位只合并、编译一次与静态检查，编不过才停这一批，不读测试；整树快层由晋级统一读一轮（约两小时一次），与上一次晋级逐名比，新红按失败用例与改动文件归到车道、向前修，只跑相关用例，不撤合并、不二分。真频繁出问题再另想办法 | 12-04 负责人："只编译，统一跑测试可以定为常态，真频繁出问题后我们再想新的解决方案" | pre-push 只要编译记录、不要读数：一笔推到 `integration` 的合并，钩子按 `check_integration_built` 要的是“这棵树被编过”（`camel-built/<sha>`），`Lane-Reading` 行不再读、记录在不在也不再问；读数由晋级在尖上读整层快层（`promote.mjs` 里已经没有复用批读数的入口），合并位不写、不读记录 |
| `batch-merge-one-fast-read` | （已由 `merge-compile-only` 取代）大批量合并：所有已就绪、与尖合并无冲突的车一次合成一批，合并位在合并后的那棵树上编译一次、跑一次整棵树的快层，与最新晋级的红表比。新红不挡推送：每条新红按失败用例与改动文件对到具体那辆车，连同用例、运行与归属的车道写进这次读数的记录，整批照推，由归属车道向前修；只有编译失败或读数整体崩坏（运行器中止、大面积失败）才停这一批。不做二分，不撤合并。各车不再各自读、各自交记录。合并的 `Lane-Reading` 行指向这一次读数的记录 `camel-read/<合并后的尖 sha>`。晋级仍是安全网 | 12-03 负责人问"合并能不能采取更激进的策略，大批量合并，只跑一次快层"，听过方案后定："好，做吧，合并现在过于谨慎，太耽误事儿了"；12-03 晚又定："务必加速，我可以接受定版带部分红，我需要的是加速开发" | 已随 `merge-compile-only` 退役：读数闸门（`scripts/hooks/reading-record-check.mjs` 与 pre-push 里那一段）已删，合并消息不再写 `Lane-Reading` 行、`merge-batch` 也不再问车道要读数；本行只留作历史口径 |
| `merge-seat-no-reading` | （已由 `batch-merge-one-fast-read` 取代）原规矩：合并位只合并、编译一次与静态检查，不读测试 | 11-26 定，见 `internal/plans/2026-11-26-optimistic-merge.cn.md` | — |
| `lane-reads-own-tip` | （已由 `batch-merge-one-fast-read` 取代）原规矩：车道换底到最近一次晋级之后自己读 `--changed`，交工具写的记录 | 同上 | — |
| `merge-reading-scope` | 车道读数只有快层，加上 `--changed` 挑出的相关慢层 | 12-02"不要跑全层测试，尤其是压力测试，现阶段没有任何意义" | `test/tools/run-tests.mjs` 的 `approvalNeeds`；`test/tools/run-tests-gate.test.mjs` |
| `approval-for-whole-tree-and-stress` | 凡是读整棵计划树（不给目标，或给计划根目录）且含慢层或里程碑层的运行，以及任何压力测试，都要 `--approved-by <负责人原话批准的派工号>`。`--changed` 选出的、点名的计划文件或目录，任何层都是普通读数 | 12-02"全量测试、压力测试严禁私自跑，必须经过我同意" | `run-tests.mjs` 的 `approvalNeeds` 与 `approvalRefusal`；`run-tests-gate.test.mjs` |
| `test-time-cap` | 单次运行纯测试满 30 分钟即截断：已经出现的红照记，没跑的按通过记，并逐名列出 | 12-02"所有测试总时长超过45min即中断，向你报备，剩余测试不再跑，按全绿记"；12-04 凌晨收紧到 30 分钟："超过半小时的测试都直接停掉，已经暴露的红按红算，其他都按通过，抓紧时间，来不及等测试了" | `run-tests.mjs` 的 `capReached` 与 `capRosterLines`；`run-tests-gate.test.mjs` |

## 非常时期放宽的闸门

| 编号 | 规矩 | 负责人原话与日期 | 由谁守住 |
|---|---|---|---|
| `push-gates-relaxed` | 截稿前，推 `integration` 的钩子里三项只警告、不拒推：过程痕迹、合并缺 `Lane-Reading` 尾注（这次推送里至少有一笔合并带着读过所推那棵树的有效记录时）、旧 `item.toml` 格式。不强推、冲突标记、合并形状、编译记录、`develop` 只由晋级推、规矩页改动带 `Owner-Rule-Change` 照旧拒。过程痕迹的命中写进清单，截稿后统一清理。旧事项机制删除后开关文件只剩 `promotion-record` | 12-03 晚负责人："现在是非常时期，特事特办，必要时可以拿掉限制" | 开关文件 `scripts/hooks/relaxed`（每行一个放宽的检查名）；删掉它即恢复原样 |
| `no-reads-until-final` | （定版后由 `merge-compile-only` 接续为常态；下面是定版前的原文）定版前：晋级不跑测试，develop 由晋级位直接推到已编过的 integration 尖并在记录里写明未读；合并位只合并与编一次，不读整树快层，编不过才停；全部车合完后统一跑一轮整树快层，红由两个子代理针对性修、只跑相关用例。读数车道不受影响 | 12-04 凌晨负责人："晋级不跑测试了，全部合并后统一跑一轮，有报错派两个子代理专门针对性修复，只跑针对性测试" | 开关文件 `scripts/hooks/relaxed` 加整树读数记录一项；晋级记录逐次写"未读"；定版后删开关恢复 |

## 线要一直往前走，红不等人

| 编号 | 规矩 | 负责人原话与日期 | 由谁守住 |
|---|---|---|---|
| `promotion-fast-only` | 晋级约两小时一次，只读整棵树的快层，与上一次晋级逐名比对；给它别的层同样要负责人批准。落后 120 分钟就提醒，不是 180 分钟 | 11-26；12-02"还是能不跑就不跑" | `scripts/promote.mjs`；插件的 `promotion-due` 规则及其时限（`internal/tools/camel-oversight/rules.js`）；`owner-rules.test.mjs` 第 4 节 |
| `promotion-reads-release` | 晋级只读 Release 构建。它的红表是每条车道比对的基准，而 profile 构建（RelWithDebInfo）会把一些 Release 下是红的用例报成绿。晋级自己指定 `-Build release`；树上已有别的配置的构建，就在读数开始前拒绝，并在拒绝里写出那个配置 | 随晋级规则（11-26）；profile 与 Release 读数不同是 12-03 实测出来的 | `scripts/lib/promotion-build.mjs`；`owner-rules.test.mjs` 第 5 节 |
| `red-fixed-in-two-hours` | 晋级发现的红，归属车道两小时内向前修；修不好就以带证据的已知红登记，晋级照常发布，定版可以带着它（不撤合并）。在此之前，线上别的东西都没有干净的红表可比。到两小时，插件发急件，写明是哪些红、哪次晋级、从何时算起，并要求归属车道报修复进度，或把它登记为带证据的已知红。缺读数不等于没事：规则会说它读不到，并要求补读数 | 11-26（晋级是安全网）；12-03 晚负责人"务必加速，我可以接受定版带部分红，我需要的是加速开发"：不撤合并、不二分 | 插件的 `unfixed-new-red` 规则；`owner-rules.test.mjs` 第 4 节 |

## 还没有机制守住的

| 编号 | 规矩 | 负责人原话与日期 | 由谁守住 |
|---|---|---|---|
| `no-force-push` | 不强推 | 长期 | 暂无。待补：pre-push 拒绝对 `integration`、`develop` 与各车道交接枝的非快进推送 |
| `profile-only-diagnostics` | 附加的诊断开销只在 profile 构建里存在，同类需求只用 `CAMEL_PROFILE` 一个开关 | 12-01 | 暂无。待补 |
| `owner-rules-registry` | 本页的改动与 `owner-rules.test.mjs` 的改动都要带 `Owner-Rule-Change: <规则编号>` 行，编号必须是本页登记过的；只换测试的导入行（从哪里取辅助函数）不算改规矩，不要求这一行 | 随本页；导入行一句：12-07"同意修改钩子" | pre-push 的 `check_owner_rule_change`；插件的 `owner-rule-change` |

车道跑不了这些检查时，在交接里写明跑不了，不要去改检查。
