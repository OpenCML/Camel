# 每一条 known red 该不该带"什么结束它"——这 13 条一条也没有

**性质**：问题页（不裁决，带默认）。未改计划、未改 `internal/tools/gpu-plans.exceptions.txt`、未改 `src/`。

## 卡在哪

```
⇒ ① `test/plans/gpu/` 下 `grep -n 'known_fail'` = 0 命中
   ⇒ 13 条 known red 既没有 `known_fail_msg`，也没有 `known_fail_ends_when`
⇒ ② 它们唯一的记录是 `internal/tools/gpu-plans.exceptions.txt:134-146` 的 `:: reason` 列
⇒ ③ 而 `:: reason` 说的是"它为什么红"，不是"什么出现时它不再红"
   —— 那两件事在这份文件里从来没被分开写过（文件自己也在 `:75-79` 写 "THESE REASONS ARE NOT APPROVALS"）
⇒ ④ 所以这 13 条说不出等到什么；一条说不出等到什么的 red，就是掩埋
```

同一件事在别处有现成写法：`test/plans/feat/compile/stated_extents.plan.toml:55` 用 `prints`，`test/plans/feat/compile/transforms.plan.toml:2207` 用 `passes`。两种形都在，`gpu/` 一条也没用。

## 这条字段是什么

`docs/test-plans.md:1138-1163` 定义得很硬：

- **只有两种形**：`known_fail_ends_when = { prints = "<这一条自己的输出里会出现的那一行>" }`、`known_fail_ends_when = { passes = "<另一个用例，它通过即表示这条结束>" }`。
- `prints` **只在用例自己的输出里找**，不在 runner 的文本里找；`docs/test-plans.md:1146-1152` 给出了原因：一条同时用 `expect_output_contains` 钉住该行的用例，失败消息会**引用**它（`output does not contain '<line>'`），在 runner 文本里搜就会把"没满足"读成"已结束"。
- 到达即**严格 xfail**：`known failure has ended: this entry already prints "<line>" -- delete the mark`，并且**记一次失败**（`docs/test-plans.md:1159-1163`）——它的存在就是为了逼人删掉 mark。

⇒ 这不是"再多一个注释字段"，是**一个每次跑都会被求值的判据**。这也正是这 13 条缺的那一半。

## 两个选项

**(i) 逐条补 `ends_when`（默认）**
12 条"outlined 计数"的结束条件其实同一个：用例自己打出 `TILES-OUTLINED 10`（无论是机制改成 10，还是期望改成 12/5 之后通过）。`resident_graph_transfers` 同理，它的用例断言就在 `test/cases/modules/tiles/resident_graph.py:22`。写法形如：

```toml
known_fail_ends_when = { prints = "TILES-OUTLINED 10" }
```

- 好处：判据每次跑都会被求值；一旦到达，run 会自己喊"删掉这条"。
- 代价：12 条写同一行，重复；且**写这行等于承认"10 是对的那一边"**——见下一节，这是作者的决定。

**(ii) 只在 `exceptions.txt` 里补一列"结束条件"**
- 好处：不动计划、不改方言。
- 代价：`internal/tools/gpu-plans.exceptions.txt` 的读者是 **gate 脚本**（`internal/tools/camel-remote.ps1` 的 `gpu-plans` 观察），它今天只按名字和理由做比对，不做"条件求值"；加一列文字仍然是**只给人看**的记录，与今天没有区别。**这就是不选它的理由**：它看起来像判据，实际上还是理由。

## 默认 (i) 的理由

1. **它是唯一会被机器求值的形**：今晚要的正是"跳过/掩埋不是绿"，而只有 `ends_when` 会让一次跑主动说"这条该删了"。
2. **先例在**：`feat/compile` 与 `feat/exemplars` 已经在用，字段和 strict xfail 的语义都落地了（`docs/test-plans.md:1159-1163`），`gpu/` 只是没跟上。
3. **它把"裁决"从人挪到读数**：`prints = "TILES-OUTLINED 10"` 不预设 10 与 12/5 谁对——它只说"当它打出 10 时这条就结束了"。写不出这句，说明我们其实不知道在等什么。

## 不在这页解决的事

- **`TILES-OUTLINED 10` 到底对不对**：`tiles_regions.plan.toml:124-133` 自己说 10 不是任何一种配置的数（设备 12、resident 5）。改期望或改机制都是作者的决定；本页只指出"结束条件"这个字段缺了。
- **改计划属元层**：本页写给作者/决策者，不由实现车道动手。
- **那 8 条真需要卡的用例**：结束条件与设备无关，同样适用本页（它们的红是计数，不是卡）。

## 先例页

- `internal/reports/2026-11-02-the-known-fail-mark-that-did-nothing.cn.md`
- `internal/reports/2026-11-03-seven-marks-none-of-them-pins-a-reason.cn.md`

## 来源

- `internal/tools/gpu-plans.exceptions.txt:56-64`（理由列的规则）、`:75-79`（"这些理由不是批准"）、`:134-146`（13 条）。
- `docs/test-plans.md:1138-1163`（`known_fail_ends_when` 的两种形与 strict xfail）。
- `test/plans/feat/compile/stated_extents.plan.toml:55`、`test/plans/feat/compile/transforms.plan.toml:2207`（现成的两种形）。
- 读数：`internal/reports/2026-11-29-the-thirteen-known-reds-nobody-read.cn.md`。