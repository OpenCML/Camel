# 负责人定的规矩，以及守住它们的机制

本页列负责人亲口定下的流程规矩。每一条都写明由哪段程序守住，所以"这条规矩还在不在"由程序回答，不靠交接页里的一句话。这些规矩都是有人用一天的活换来的约束：在负责人改口之前一直有效，下一条车道不能拿"更保险""判得更准"做理由加重测试或合并流程。

本页和 `test/tools/owner-rules.test.mjs` 受保护。改动它们的提交，说明里要带一行 `Owner-Rule-Change: <规则编号>`，编号是下表第一列里被改的那条（新增规则就写新编号）。规则的来由靠表里负责人的原话追溯；派工号是内部排期用的，不进提交说明。没有这一行，推 `integration` 时 pre-push 钩子会拒；插件同时把这笔改动作为急件报给负责人。

## 读数归改动它的车道

| 编号 | 规矩 | 负责人原话与日期 | 由谁守住 |
|---|---|---|---|
| `merge-seat-no-reading` | 合并是乐观成批合并：合并位只做合并、编译一次、守卫棘轮与静态检查，重生成本批留下的生成物，然后推送。不跑计划，不读红表，不读合并后的尖。合并会发现的红，由之后的晋级发现，`scripts/bisect-merge.mjs` 指出是哪一笔 | 11-26 定，见 `internal/plans/2026-11-26-optimistic-merge.cn.md` | `scripts/merge-batch.mjs` 里根本没有读数路径；`owner-rules.test.mjs` 第 1 节用假的 `camel-remote` 记录调用，只许一次构建、没有计划运行 |
| `lane-reads-own-tip` | 车道先换底到最近一次晋级之后的尖，自己读 `--changed`，再把工具写的记录交上来。合并的 `Lane-Reading` 行指向 `camel-read/<车道尖 sha>`；记录写明跑数、读数基，以及 `new=`（最新晋级红表里没有的红有几条）。一批合多辆车时，各车的记录用逗号分隔列出，逐个核对 | 同上 | pre-push 钩子与 `scripts/hooks/reading-record-check.mjs`：行里没有记录、记录不是 `new=0`、读数基不是最新晋级的尖或它的后代，都拒；`owner-rules.test.mjs` 第 2、3 节 |
| `merge-reading-scope` | 车道读数只有快层，加上 `--changed` 挑出的相关慢层 | 12-02"不要跑全层测试，尤其是压力测试，现阶段没有任何意义" | `test/tools/run-tests.mjs` 的 `approvalNeeds`；`test/tools/run-tests-gate.test.mjs` |
| `approval-for-whole-tree-and-stress` | 凡是读整棵计划树（不给目标，或给计划根目录）且含慢层或里程碑层的运行，以及任何压力测试，都要 `--approved-by <负责人原话批准的派工号>`。`--changed` 选出的、点名的计划文件或目录，任何层都是普通读数 | 12-02"全量测试、压力测试严禁私自跑，必须经过我同意" | `run-tests.mjs` 的 `approvalNeeds` 与 `approvalRefusal`；`run-tests-gate.test.mjs` |
| `test-time-cap` | 单次运行纯测试满 45 分钟即截断，没跑的按绿记，并逐名列出 | 12-02"所有测试总时长超过45min即中断，向你报备，剩余测试不再跑，按全绿记" | `run-tests.mjs` 的 `capReached` 与 `capRosterLines`；`run-tests-gate.test.mjs` |

## 线要一直往前走，红不等人

| 编号 | 规矩 | 负责人原话与日期 | 由谁守住 |
|---|---|---|---|
| `promotion-fast-only` | 晋级约两小时一次，只读整棵树的快层，与上一次晋级逐名比对；给它别的层同样要负责人批准。落后 120 分钟就提醒，不是 180 分钟 | 11-26；12-02"还是能不跑就不跑" | `scripts/promote.mjs`；插件的 `promotion-due` 规则及其时限（`internal/tools/camel-oversight/rules.js`）；`owner-rules.test.mjs` 第 4 节 |
| `promotion-reads-release` | 晋级只读 Release 构建。它的红表是每条车道比对的基准，而 profile 构建（RelWithDebInfo）会把一些 Release 下是红的用例报成绿。晋级自己指定 `-Build release`；树上已有别的配置的构建，就在读数开始前拒绝，并在拒绝里写出那个配置 | 随晋级规则（11-26）；profile 与 Release 读数不同是 12-03 实测出来的 | `scripts/lib/promotion-build.mjs`；`owner-rules.test.mjs` 第 5 节 |
| `red-fixed-in-two-hours` | 晋级发现的红，两小时内要么修好、要么撤掉那笔合并。在此之前，线上别的东西都没有干净的红表可比。到两小时，插件发急件，写明是哪些红、哪次晋级、从何时算起，并要求二分到那笔合并、报出 sha，或者撤掉它。缺读数不等于没事：规则会说它读不到，并要求补读数 | 11-26（晋级是安全网：二分后由所属车道修，或撤掉合并） | 插件的 `unfixed-new-red` 规则；`owner-rules.test.mjs` 第 4 节 |

## 还没有机制守住的

| 编号 | 规矩 | 负责人原话与日期 | 由谁守住 |
|---|---|---|---|
| `no-force-push` | 不强推 | 长期 | 暂无。待补：pre-push 拒绝对 `integration`、`develop` 与各车道交接枝的非快进推送 |
| `profile-only-diagnostics` | 附加的诊断开销只在 profile 构建里存在，同类需求只用 `CAMEL_PROFILE` 一个开关 | 12-01 | 暂无。待补 |
| `owner-rules-registry` | 本页与 `owner-rules.test.mjs` 的改动都要带 `Owner-Rule-Change: <规则编号>` 行，编号必须是本页登记过的 | 随本页 | pre-push 的 `check_owner_rule_change`；插件的 `owner-rule-change` |

车道跑不了这些检查时，在交接里写明跑不了，不要去改检查。
