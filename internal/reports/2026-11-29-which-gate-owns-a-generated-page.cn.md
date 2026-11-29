# 一张生成页的门在哪一层：三张页、三种口径

> 只读判断，2026-11-29，车道 `lane/each-region-live` 尖 `b1d0a7eca3`。不改脚本、不加门：结论给决策者，实施归元层。
> 全表在 `2026-11-29-every-generated-artifact-and-its-gate.cn.md`（树里 11 类生成产物各挂在哪一层）；本页是诊断页那一条的细节。
> 起因：`docs/diagnostics.md` 在 `8f4f068885` 上写着 332 个码，而 `registry.tsv` 已是 333（缺 `LoweringNotImplemented`），合并门没响。

## 结论：三张页一行一张

| 页 | 生成脚本 | 比「页 vs 生成物」的只读 flag | 挂在哪些门 | 缺口 |
| --- | --- | --- | --- | --- |
| `docs/diagnostics.md` | `scripts/diagnostics-catalog.mjs` | `--verify-doc`（`scripts/diagnostics-catalog.mjs:1616-1624`） | 计划测试 `catalog.doc_is_generated`，**tier slow**（`test/plans/feat/compile/diag_catalog.plan.toml:33-52`）；release gate 慢层（`scripts/plan-inventory.mjs:75` 的 `SLOW_PLANS` 里有这个计划）；`--check` 三处（`scripts/release-gate.mjs:116`、`internal/tools/camel-remote.ps1:663`、`CMakeLists.txt:128`）**都不比页**（`scripts/diagnostics-catalog.mjs:1570-1581` 只比生成的头与消息表） | **有**：fast/合并门与静态层都没有页比对 |
| `docs/stdlib-reference.md` | `scripts/stdlib-reference.mjs` | `--verify-doc`（`scripts/stdlib-reference.mjs:3961-3979`，用法 `:7`） | 计划测试 `registry.reference_is_generated`，**tier 继承计划的 fast**（`test/plans/feat/modules/stdlib_registry.plan.toml:425-435`，计划头 `:3`）；release gate 静态层（`scripts/release-gate.mjs:115`）；另被 `camel-for-ai --check` 的发问间接钉住（`scripts/camel-for-ai.mjs:534-557`） | 无 |
| `docs/reference/camel-for-ai.md`、`-diagnostics.md`、`-stdlib-signatures.md` | `scripts/camel-for-ai.mjs` | `--check`（用法 `scripts/camel-for-ai.mjs:8-10`） | 计划测试 `docs.ai_reference.current`，**tier fast**（`test/plans/feat/docs_ai_reference.plan.toml:37-47`，计划头 `:3`）；`internal/tools/camel-remote.ps1:664` 的 `$checkers` 里有它，但只在 `-Check all` 或点名时跑——默认 `-Check` 是空的，每次 run 只额外带 `check-doc-links`（`internal/tools/camel-remote.ps1:922-925`） | 无（fast 层已覆盖） |
| `internal/reports/README.md` | `scripts/reports-index.mjs` | `--check`（`scripts/reports-index.mjs:20`） | **哪里都没有**：`git grep reports-index` 只命中脚本自身、本页自述与 `internal/backlog.md:1149` | 有，且比诊断页更彻底（连 slow 层都没有）——今晚实测它在 HEAD 上**已经红了**，见下 |

一句话：**同一件事（生成页落后了）在三张页上有三种层级**——stdlib 页在 fast 层 + release 静态层，AI 页在 fast 层（加 `-Check` 名单），诊断页只在 slow 层。诊断页是唯一一个「生成物落后能过合并门」的；`internal/reports/README.md` 更彻底，一处门都没有，而且它**今天就是落后的**。

## 为什么层级不同：成本，不是随手放的

- 诊断页的检查要**读整棵树**：`--verify-doc` 重算整页，页里的例子是从所有计划与用例收提及选出来的，宿主满载 7–15 s、并行门里 16.6 s（`diag_catalog.plan.toml:43-52` 的注释就是为此把它放进 slow；本机空载 1.48 s）。
- 另外两张的比对只读生成物：`ops_featall.log`（整棵 `feat` 在 `--tier fast`）里 `[PASS] registry.reference_is_generated 153.16 ms`、`[PASS] docs.ai_reference.current 181.90 ms`，fast 层 2 s 的单测预算装得下。
- 所以「层级不同」有成本上的理由；但就「生成物落后」这个病而言，效果是诊断页没有合并门。

## 证据

- 漂移真实：把 base `8f4f068885` 导出到 `D:\Temp`（已删）实测——`registry.tsv` 333 行数据，`docs/diagnostics.md` 头行写 `332 diagnostics: 310 errors, 22 warnings...`，全文 `LoweringNotImplemented` 出现 0 次；同一棵树上 `--check` exit 0（"…and the emitted headers agree"）、`--verify-doc` exit 1（"docs/diagnostics.md is not what src/kernel/diagnostics/registry.tsv produces"）。
- 门会响、今天不响：当前尖 `--verify-doc` exit 0（本机 1482 ms）。
- fast 层实跑：`ops_featall.log` 里有上面两条 PASS；同一 run 里没有 `catalog.doc_is_generated`（它在 slow）。
- stdlib 页有两个钉子：`camel-for-ai --check` 先问它的生成器（`scripts/camel-for-ai.mjs:534-557` 跑 `stdlib-reference.mjs --verify-doc`），答不出「页是当前的」就是红而不是注（`scripts/camel-for-ai.mjs:526`）。
- 第四张页已经落后过一次：HEAD `b1d0a7eca3` 上 `node scripts/reports-index.mjs --check` **exit 1**（`internal/reports/README.md: the page is not what the generator writes`）——索引写 253 页，目录里有 256 个 `.cn.md`，缺的是另一条车道的 `2026-11-29-ssa-residue.cn.md`；补跑生成器后 253→254。这个孤儿 `--check` 今天本该红，而没有人看见。

## 提案（未实施，元层决定）

1. 诊断页：在静态检查表加一行 `diagnostics-catalog.mjs --verify-doc`——`scripts/release-gate.mjs:113-117` 的 `STATIC_CHECKS` 与 `internal/tools/camel-remote.ps1:662-666` 的 `$checkers` 各一处。不能与 `--check` 合成一次调用（`scripts/diagnostics-catalog.mjs:952` 只取 `flags[0]`）。先例就在旁边：`scripts/release-gate.mjs:114-115` 已经这样放了 stdlib 页的 `--verify-doc`，`:111-112` 的注释还专门写了「`--verify-doc` 只读树、不需要 install」。
2. `internal/reports/README.md`：给 `scripts/reports-index.mjs --check` 找个门（它现在是孤儿模式，`README.md` 自己的头注也写着「`--check` 只比较、不写，用来发现有人手改过这一页」——没人跑）。
3. 根上的规则（前两条是它的实例）：**凡页面由脚本生成，它的只读比对必须在 fast 层或静态层占一处；slow 层只能当补充。** 现在这条规则对三张页各执行了一半——唯一执行完整的只有 stdlib 页。

## 复现

```powershell
node scripts/diagnostics-catalog.mjs --verify-doc
node scripts/stdlib-reference.mjs --verify-doc
node scripts/camel-for-ai.mjs --check
node scripts/reports-index.mjs --check
node scripts/test.js test\plans\feat\compile\diag_catalog.plan.toml   # 计划文件点名＝整份跑，含 slow
```