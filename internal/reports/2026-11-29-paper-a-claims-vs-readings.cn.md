# 论文 A 的「主张 → 用例 → 读数」表（今天这一枝）

这份表只回答一件事：论文 A 想说的那几句话，**今天**有没有读数撑着。三列：**主张**、**支撑它的用例与读数原文**、**状态**（绿 / 红但有页 / 没读数）。

**读数来源**：两笔同一时点的运行，树 `5d2ce0fd28`，构建 `2026-11-29T09:42:26+08:00`，`[TREE] 0 before, 0 after`。

1. `test/plans/feat/compile/edit_view.plan.toml` + `test/plans/feat/runtime/block_body.plan.toml` + `test/plans/feat/parse/frontend.plan.toml`：**`[SUMMARY] total: 16, pass: 16, fail: 0`**；
2. `test/plans/probe/editview.plan.toml`：**`[SUMMARY] total: 20, pass: 19, fail: 1`**，唯一红 `editview.sec2_log`。

凡标「绿」的行，下面都带着这两笔运行里的 `[PASS]` 原文；没有一条是「应该绿」。

## ① edit / view 的产生式：一条编辑被写成什么、可读成什么

| 主张 | 用例与读数 | 状态 |
| --- | --- | --- |
| `edit d = f { … }` 这一句的值，就是它体里最后一个表达式所命名的那个函数 | `[PASS] compile.edit_view.edit_value_is_the_function.nvm 78.41 ms`（`test/plans/feat/compile/edit_view.plan.toml:7`） | 绿 |
| 同一个构造换一种写法，读到的是同一个值 | `[PASS] compile.edit_view.edit_value_is_the_function_twin.nvm 83.55 ms`（`…plan.toml:19`） | 绿 |
| `view` 读到的是它自己的语句，是一个普通值，不是外层的副本 | `[PASS] compile.edit_view.view_is_its_own_statements 78.00 ms`（`…plan.toml:31`） | 绿 |
| 块头的名字是一个图：对它调用按图检查，并以元数拒绝 | `[PASS] compile.edit_view.view_head_name_is_a_graph 78.51 ms`（`…plan.toml:41`），断言 `exit 1` 且报 `Invalid call to 'd' with argument types` | 绿 |
| 块头只求值一次 | `[PASS] editview.head_evaluated_once.nvm 84.29 ms`（`test/plans/probe/editview.plan.toml`，20 条那次） | 绿（**探针层**，快速层里没有这一条） |
| `edit` 的提交在自己的故障界内：体里抛错时草稿不落地 | `[PASS] editview.body_fault_keeps_function.nvm 85.49 ms` | 绿（**探针层**） |
| 设计页第 2 节例 2 原样可以编译 | `[FAIL] editview.sec2_log 75.39 ms`（20 条里唯一红），`No matching function found for argument types: <> (Node?, (y: float) => float uses var console, Node?)` | 红但有页：`internal/reports/two-signatures-for-one-inline.md`；该条的 `known_fail` 被 `202db467e8` 当「已绿」删掉（假绿） |
| 这条拒绝的原因不是 `uses var` 效应行，而是元数 | 红页 `internal/reports/an-effectful-function-type-does-not-reach-inline.md` 的「更正」一节 | 红但有页 |

## ② 块体作为程序（block body as program）

| 主张 | 用例与读数 | 状态 |
| --- | --- | --- |
| 块体本身就是一个程序：有自己的语句，能被单独读 | `[PASS] runtime.block_body.the_body_is_a_program_of_its_own 300.76 ms`（`test/plans/feat/runtime/block_body.plan.toml:18`） | 绿 |
| 块体不是任何情况下都能降级：作为算子交给 C++ 导出时被拒绝 | `[PASS] runtime.block_body.the_cpp_export_refuses_a_block_operator 107.33 ms`（`…plan.toml:32`） | 绿 |

## ③ print → reparse 的往返

| 主张 | 用例与读数 | 状态 |
| --- | --- | --- |
| 打印再解析得到同一棵 AST：换行与空格不改变意义，注释一条不少不多、位置不动，再打印一次不变 | `[PASS] frontend.format_keeps_ast 2.79 s`（`test/plans/feat/parse/frontend.plan.toml:62`），断言 `changed=0 unstable=0 dropped=0 duplicated=0 unplaced=0` | 绿（**该用例本身写在慢层**；点名 plan 文件才跟着跑，快速层不跑它） |
| 往返对整份语料无损（fuzz 生成的程序同样） | `[PASS] frontend.fuzz_lossless_tree 860.62 ms`（`…frontend.plan.toml:78`） | 绿 |
| 往返的结果逐文件钉住，任何一页变了都要显形 | `[PASS] frontend.ast_snapshot 1.58 s`（`…:35`）、`[PASS] frontend.ast_record 730.56 ms`（`…:20`）、`[PASS] frontend.ast_snapshot_drop_guard 79.37 ms`（`…:50`） | 绿 |

## 今天根本没有用例的那条（不实现，只写要动哪里）

**主张**：含 `edit` / `view` 的程序打印再解析之后，块头仍然是块头、`view` 仍然读作它自己的语句——**产生式对往返封闭**。

今天没有读数。`frontend.format_keeps_ast` 与 `frontend.fuzz_lossless_tree` 是在整份语料上说的，没有一条用例把「含 `edit`/`view` 的程序」单独取出来，先打印、再解析、再比对块头形状；论文里这一句现在只能靠整语料的间接读数。

补一条要动的地方（两处，都不在 `src/`）：

1. `test/cases/probe/editview/` 加一个用例，例如 `edit_view_roundtrip.cml`，内容取 `body_last_expression_42.cml` 与 `view_value_is_a_plain_value.cml` 两者的要点；
2. 在 `test/plans/feat/compile/edit_view.plan.toml` 加一条（**不要只加在 `test/plans/probe/`**：探针层只在 `-Tier all` 跑，等于没有快速层读数），断言复用 `test/tools/parsecheck/check.py` 的 `format` 口径（`changed=0 unstable=0 dropped=0 duplicated=0 unplaced=0`），再加一条 `std::gir` 的块头形状比对。

## 表尾：三个数

- **主张总数：14**
- **有绿读数：11**（其中 **2 条只在探针层**（`head_evaluated_once`、`body_fault_keeps_function`）、**1 条只在慢层**（`format_keeps_ast`）⇒ **快速层里能站住的是 8 条**）
- **只有红或没读数：3**（2 条红但有页：`sec2_log` 与它的效应行更正；1 条没读数：产生式对往返的封闭）

也就是说：论文 A 的 14 句主张里，**今天有绿读数撑着的 11 句，其中能在默认快速门里天天验到的只有 8 句**；剩下 3 句要说，得先补一条往返用例、或者先把 `sec2_log` 那两页的红写成论文里承认的已知项。