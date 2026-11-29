# `load_class` 的检查器看得见什么、看不见什么

`test/tools/check-load-class.mjs` 是那个"两个测试写同一个地方就判红"的量具。2026-11-30 这一夜它自己红了一次：
`load_class.tree` 报 `expected exit 0, got exit 1`，而红的原因不在被测用例里——它的分类器把**输入**读成了**写目标**。

这一笔（`test/tools/check-load-class.mjs`，`lane/load-class-classifier`）改的正是那两处分类，不是被判的用例。
读数（本机，同一棵树，改前/改后）：

| | WARN | FAIL | exit | 尾部 |
| --- | --- | --- | --- | --- |
| 改前 | 18 | 1（+合计行，共 2 行 FAIL） | 1 | `FAIL tools.grammar:… (12 例) both name editors\vscode\scripts\tokenize.mjs as an output` |
| 改后 | 14 | 0 | 0 | `PASS every test writes under its own scratch directory and asks for a free port (116 declared path(s) checked against .; 14 single fixed path(s) reported above)` |

构建机上那条计划（`test/plans/feat/tools/load_class.plan.toml`，`-Tier fast`）：
`[PASS] load_class.shared_place` / `[PASS] load_class.tree 820.89 ms` / `[PASS] load_class.explain_under_load`，
`[SUMMARY] total: 3, pass: 3, fail: 0`，`misc exit 0`。

## 一、改的两处：都是"把输入当成了产物"

分类器对每个计划、每条用例，把 `args` 和 `envs` 里的词逐个过 `pathInWord`（`test/tools/check-load-class.mjs:79`），
凡是"像路径、又在仓库/计划目录/用例目录里都不存在"的词，就算**这个测试要创建的固定位置**；两个测试算到同一个位置就 FAIL，
一个就算 WARN。这套判据有两个口子：

- **A：`tool = node|python` 的 `args[0]` 是被执行的脚本，不是产物**（`:161` 的 `runsScript`，`:176` 跳过错 `at === 0`）。
  `test/plans/feat/tools/grammar.plan.toml` 的 12 条 `grammar.scopes.*` 把 `editors/vscode/scripts/tokenize.mjs` 写在 `args[0]`
  ——那是 `node <脚本> <用例>` 的脚本。这棵树不带 `editors/vscode`（该计划 `:7` 的注释自己写着），12 条都靠
  `skip_unless = ["node", "test/tools/have-editors-tree.mjs"]` 跳过；但分类器不跳，12 个词就成了"12 个测试写同一个文件"，
  那条 FAIL 就是这么来的。**判据没动**：脚本之后的词照旧逐词判，两个测试若真写同一个文件仍然是 FAIL。
- **B：`--root <dir>` 之后的路径词在该根下**（`:168` 收集 `roots`，`:187` 多探一次）。
  `test/plans/feat/docs_ai_reference.plan.toml` 的 4 条用例用
  `--root test/plans/feat/docs_ai_reference/fixture --document docs/reference/cases/stale.md` **读**一份已提交的 fixture；
  `docs/reference/cases/stale.md` 在仓库根下不存在，在 `--root` 下存在。原先三处探针（仓库、计划目录、用例目录）都不看
  `--root`，于是"读 fixture"被读成了"往固定位置写文件"。

反证（改后仍响，没有把量具的口哑掉）：

- 内置自检 `test/tools/selftest/load-class/run.mjs` 的 `bad/` fixture（两条用例共用 `tmp/selftest-shared.out`）仍然判红；
- 手造的一条 fixture：两个 `node` 用例 **同一脚本**、**各自写同一个固定文件** ⇒ 仍
  `FAIL … both name tmp/counter-shared.out as an output`、exit 1；同一脚本、各自写**不同**文件 ⇒ exit 0，只剩单写 WARN。

## 二、8 条假阳：`pathInWord` 认什么、漏什么

`pathInWord` 现在的判据（`test/tools/check-load-class.mjs:79`）：空词、`-` 开头的 flag、含 `${…}` 或 `%` 的模板、含空白的命令行、
pass 名（`std::fvm`、`std::nvm/10`）、纯数字——都不是路径；其余取 `=` 右边；**没有 `/` 或 `\` 的也跳过**。
也就是说它只认"写了分隔符的词"。漏的两类都在下面。

### 2.1 不是路径（4 条）

| 计划:行 | 那个词 | 为什么不是路径 |
| --- | --- | --- |
| `test/plans/feat/compile/rulesets.plan.toml:123` | `query=:op/itod;:op/dtol;:var/get` | `rulesets` 的 `query=` 是**键列表**：`;` 分条目、`\|` 分函数与元数、`:`/`/` 是算子名的一部分（`:op/itod`）。没有目录，也没有文件。 |
| `test/plans/feat/compile/rulesets.plan.toml:137` | `query=rulesets.probe_missing\|+\|2;…` | 同上。用例的 `expect_stdout_contains` 是 `LOOKUP … +/2 -> add_ok`，读的是查询结果，不是文件。 |
| `test/plans/feat/compile/rulesets.plan.toml:150` | `query=rulesets.vmap\|+\|2;…` | 同上。 |
| `test/plans/feat/trans/cml.plan.toml:46` | `--negative consistency/fail_never/statement_after_fail` | 负例的**名字**（`roundtrip-compare.mjs` 的 `--negative` 取一个用例 id）。真实文件是 `test/cases/consistency/fail_never/statement_after_fail.cml`，去掉后缀的那个词不是文件。 |

### 2.2 "必须是坏的输入"（4 条）

| 计划:行 | 那个词 | 为什么不是它要写的位置 |
| --- | --- | --- |
| `test/plans/feat/compile/entry_args.plan.toml:704` | `x=test/cases/compile/entry_args/absent.npy` | 用例断言"名字没有文件就拒绝"（`expect_diagnostic_name = "RuntimeDiag::EntryArgumentInvalid"`）：这份文件**必须不存在**。 |
| `test/plans/feat/compile/entry_args.plan.toml:716` | `b=test/cases/compile/entry_args/b` | 是**存在的** fixture（`test/cases/compile/entry_args/b.npy`），只是按设计省了 `.npy` 后缀——`src/stdlib/tensor/module.cpp:203` 写着“the extension may be left out”。存在性探针不会替它补后缀，于是把一份真输入报成"要创建的位置"。 |
| `test/plans/feat/compile/module_imports.plan.toml:304` | `-I ../roots/missing` | 用例断言 `path does not exist`：这个 include 根**必须不存在**。 |
| `test/plans/feat/modules/onnx.plan.toml:1170` | `out=package.json/refusal_path.onnx` | 用例断言 `cannot open 'package.json/refusal_path.onnx' for writing`：把已存在的 `package.json` 当目录用，这个位置**写不进去**，不是它要创建的地方。 |

这 8 条的修法是**第三条判据**（知道 `query=`/`--negative` 不是路径、知道 `.npy` 后缀可省），属于元层的新判据，
本笔**没有做**，等决策者点头；这一页只留判别材料，`file:line` 都能顺着回原文。

## 三、剩 14 条里的 6 条真·单写：余地就在这里

| 计划:行 | 固定位置 | 是什么 |
| --- | --- | --- |
| `test/plans/feat/compile/capture_order.plan.toml:44` | `test/results/capture_order.reading.txt` | `--reading` 写自己的读数（`test/results/` 见 `test/.gitignore:1`）。 |
| `test/plans/feat/linear/backend_differential.plan.toml:46` | `test/results/backend-differential/report.json` | `--report` 写自检报告（同上目录）。 |
| `test/plans/feat/modules/onnx.plan.toml:1132` | `tmp/test/onnx/refusal_target.onnx` | `onnx::export_model out=…` 的产物（`tmp/` 见 `.gitignore:30`）。 |
| `test/plans/feat/modules/onnx.plan.toml:1154` | `tmp/test/onnx/refusal_output.onnx` | 同上。 |
| `test/plans/feat/modules/onnx.plan.toml:2851` | `tmp/test/onnx/refusal_unended_unrolling.onnx` | 同上。 |
| `test/plans/feat/modules/onnx.plan.toml:2874` | `tmp/test/onnx/refusal_function_branch.onnx` | 同上。 |

判词：**单写固定路径今天是没问题的，但它依赖"只有一个测试写它"——这正是量具要留的余地。**
它们都在忽略目录里（`tmp/`、`test/results/`），所以不脏树；但"同一台机器上的同一个位置"这件事没有变，
一个早先运行留下的文件仍然可以替这一次作答——WARN 说的就是这句话，它不该被升级成 FAIL，也不该被删掉。

## 四、边界

- 这页记录的是读数与判别材料，不是修法；`check-load-class.mjs` 属元层，A/B 两处的合并在决策者点头之后，他不同意就 revert 那一笔。
- 判据没有被放松的两条证据：内置 `bad/` fixture 仍红、手造"同脚本 + 同输出" fixture 仍 exit 1。
- 读数取法：本机 `node test/tools/check-load-class.mjs`（改前/改后同一棵树），构建机
  `internal/tools/camel-remote.ps1 -Plan test/plans/feat/tools/load_class.plan.toml -Tier fast`（`misc exit 0`，`[TREE] clean`）。