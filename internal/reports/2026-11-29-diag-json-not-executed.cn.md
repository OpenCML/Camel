# `diag_json` 说"未执行"而程序其实执行了：量出来是**用例的读数过期**，不是引擎的判定错

真缺陷账里这条一直是「未定性」。这一页把它量清楚了：**要的东西都在这**（复现、原文、根因到字段、归属一句话），
`src/` 与 plan **一行未改**。

树：`lane/oper-no-record`，tip `8137cc1300`（`git status` 只有一个未跟踪的 `internal/` 页）。

## 一、一句话归属

**错的是读数，不是被读的东西。**"程序不执行"这句话**不出自任何产品字段**：`--diag-format json` 在这条管线上
**一个诊断都不发**（`stderr` 0 字节），这是对的；而程序被执行是 `docs/cli.md`「Pass pipelines」明写的行为——
"a translation pass (`std::gir`, `std::rgir`, `std::cpp`, …) prints or exports and **hands the graph on, so what
follows it still runs**"。说"未执行"的只有**用例自己的 `desc` 与 `verify_script`**。

⇒ 这条的归属是**用例期望（以及账里照着它写的那行）过期**，不是引擎缺陷。修法见 §六。

## 二、复现（①）

最小复现就是该 plan 自己那一条，没有更小的：

- 用例：`test/cases/linear/byref/order_direct_user.cml`（没动）
- 管线：`--diag-format json <case> std::rgir std::nvm`
- plan 条目：`test/plans/feat/compile/diag_json.plan.toml` 的 `passes_never_run_json`
- 跑法（远端构建机，与本页读数同一棵树）：`test/plans/probe/diag_json_notexec.plan.toml`（**临时探针，未提交，已删**，
  它的 args 与上面逐字相同、无断言，只为把 `stdout.txt` / `stderr.txt` 原样取回）
  ```
  pwsh -NoProfile -File internal/tools/camel-remote.ps1 -Path <tree> `
    -Plan test/plans/probe/diag_json_notexec.plan.toml -Tier fast -Jobs 1 -NoGpuWatch `
    -FetchFile 'pass/probe.diag_json_notexec/rgir_then_nvm/stdout.txt' -FromThisRun
  ```
- 两次取回：run `20261129_103755_600_bgwz`（`stdout.txt`，10134 字节）、run `20261129_103717_69592_5tgu`
  （`stderr.txt`，**0 字节**）。
- 真 plan 的现状（`diag_json.plan.toml` 全跑，`-NoBuild` 同一棵树）：`[SUMMARY] total: 24, pass: 23, fail: 1`，
  唯一红是 `passes_never_run_json`，失败断言原文 `Error: the program is not executed`（`verification exited 1`）。
  同族的文本变体 `passes_never_run_text` **PASS**。

## 三、读到的原文（②）

`stdout.txt`（graph dump 之后就是程序输出，这就是"它其实执行了"的全部证据）：

```
digraph GraphIR {
    graph [rankdir=LR, fontsize=18];
    node [fixedsize=true, width=1, height=1, fontsize=18];
    ...
    N1B -> O00 [label="0", type="EXIT", style=solid];
    N1A -> N1B [label="0|0", type="WITH", style=dashed];
}
2
2011
```

`stderr.txt`：**空**（0 字节）。即：**没有 JSON 数组，也没有任何一行 Warn。**

对照（同族文本变体 `std::nvm std::cxx::inline std::fvm`，它 PASS）：`stderr` 恰有一行
`[Warn]: Pass 'std::nvm' answered with an empty graph, so 'std::cxx::inline', 'std::fvm' written after it will
not run. (name=RuntimeDiag::PassesNeverRun, code=0x0410000F)` —— 机制本身是好的。

## 四、根因到字段/列（③）

`--diag-format json` 那条数组的每个字段分别来自哪里，逐个指到"那一列/那个判断"：

| JSON 里的东西 | 来自哪一处判断 |
|---|---|
| `severity: "Warn"` | `src/kernel/diagnostics/registry.tsv` 第 576 行、第 4 列 `warn`（`RuntimeDiag::PassesNeverRun`，经 `src/kernel/core/error/diagnostics/messages/runtime.cpp:369` 的登记） |
| `data.name` / `code` | 同 registry 行：`runtime  PassesNeverRun  0x10000F` |
| `data.stage: "pass:<名字>"` | `src/kernel/execute/pass.cpp:2493`：`warning.stage = "pass:" + specName(passes[*consumer])`，`consumer` = `firstConsumingPass` 的返回值 |
| `data.stage` 里的那个 `<名字>` 是谁 | `src/kernel/execute/pass.cpp:2450-2463`，判据是 **`dynamic_cast<GraphSchedulePass *>(pass.get()) != nullptr`** —— 只有"调度遍"算"消费图" |
| `message` | registry 行的模板：`Pass '{0}' answered with an empty graph, so {1} written after it will not run.`（注意：**没有**"consumes the graph" 这种说法，plan 里期望的那句是旧文案） |
| **整段数组有没有** | `src/kernel/execute/pass.cpp:2484`：`if (!consumer.has_value() \|\| *consumer + 1 >= passes.size()) return std::nullopt;` —— 消费遍是最后一位 ⇒ 什么都不发 |

这条管线上为什么 `consumer` 不是 `std::rgir`：`std::rgir` 是
`GraphVizDumpPass : public RuntimeGraphTranslatePass`（`src/stdlib/std/gir/dot/include/camel/passes/trans/dot/graphviz.h:27`），
**翻译遍**，`dynamic_cast<GraphSchedulePass*>` 为假 ⇒ `firstConsumingPass` 跳过它，返回 `std::nvm` 的下标 1；
`1 + 1 >= 2` ⇒ `nullopt` ⇒ **不发警告**（与实读的 0 字节一致）。

而"未执行"那句话的**唯一出处**是产品之外的用例文本：

- `test/plans/feat/compile/diag_json.plan.toml` 该条的 `desc`："… stdout is the translation's output and **the
  program is not executed**."
- 同条 `verify_script`：`assert(!input.stdout.includes('2011\n'), 'the program is not executed')` —— 这次红的
  正是这一句。

**产品侧没有任何字段、列或取值承载这句话。** 账里"`diag_json` 说 not executed"这个转述是错的：说的是用例，
不是 `diag_json`。

## 五、为什么不是"引擎该执行却没按约定停"

- `docs/cli.md`「Pass pipelines」把四种调度遍（`std::nvm`/`std::fvm`/`std::jit`/`std::prl`）与翻译遍
  （`std::gir`/`std::rgir`/`std::cpp`/`onnx::export_model`/字节码与 JIT dump）分开写，后者**把图交下去**，
  "so what follows it still runs"；`std::nop` 才是"调度遍且答空图"的那个。
- 于是 `std::rgir std::nvm` 跑程序**是文档规定的**；不发 `PassesNeverRun` 也是规定：没有"写在消费遍之后"的遍。
- 结论：这条用例的前提（"翻译遍消费图"）与文档相反，属于**期望过期**；不是"引擎偷偷执行了"。

## 六、归属与修法建议（本轮不实施）

| 归属 | 依据 | 建议 |
|---|---|---|
| **读数过期（用例）** | §四 末段、§五 | 若要保留"未执行"的语义，换成真有消费遍的管线：`std::nop std::nvm`（`std::nop` 是调度遍且答空图，`passes_never_run_text` 已证明这条路的警告与文案都对），或 `std::nvm std::rgir`；并把 `desc`/`verify_script` 改成与新管线一致的读数 |
| **不改产品语义** | §五 | 若确实要让"翻译遍之后不执行"，那是 `docs/cli.md` 的规则变更（语言侧），要走作者——**本页不建议** |

一句话给决策者：**这条不是待修的引擎缺陷，是一条写着旧前提的用例 + 账里一句转述；修它改的是用例（或走作者改规则），
不改 `pass.cpp` 的判定。**

## 七、本轮没做

- **不改 `src/`、不改 plan**（按派工只查、只出页）；探针计划 `test/plans/probe/diag_json_notexec.plan.toml` 未提交并已删除。
- 没有造"最小用例"之外的任何输入：该 plan 的条目本身就是最小复现，照它跑即可。
- 未量其它 `--diag-format` 通道（`diag_render`）那一条红：那是同一根因的文本形态，另有一条账行，未在本轮范围内。

## 八、后续（已落地）

决策者按 §六 的**第一行**（读数过期，换真有消费遍的管线）做了最小修，提交 `cba6a827be`：
`passes_never_run_json` 的 args 改为 `std::nop std::nvm`、`desc` 把"翻译遍之后不执行"改成"一个答空图的调度遍之后不执行"、
该条 assert 改成"stdout 为空 + 消息是 registry 模板（`answered with an empty graph`）、stage `pass:std::nop`"。
读数：`diag_json.plan.toml` **24/24/0**（run `20261129_104102_15232_gvm6`），文本变体仍 PASS，JSON 数组 744 字节，
含 `"severity":"Warn"`、`"code":"0x0410000F"`、`"data":{"stage":"pass:std::nop","name":"RuntimeDiag::PassesNeverRun"…}`。
`pass.cpp`、registry、其它 case 一个字未动。