# 导出的退出码与产物：三类读数的分界

`onnx::export_model` 把模型写进文件，退出码由**诊断**决定，不由写盘结果决定。这一页把三类
情形分开量，并说明改的是哪一类。

## 一、退出码在哪一行定

- 写盘：`src/stdlib/onnx/proto/onnx_writer.cpp:476` `writeModelFile`。先 `serialize`，再开目标
  文件写、flush、检查，失败时抛 `std::runtime_error`。
- 拒绝：`src/stdlib/onnx/passes/export.cpp:842-857`。`Refusal` 被 `catch` 后**提交一条
  `RuntimeDiag::TranslationRefused` 诊断**，随后 `return program` 让流水线继续（"翻译/导出不是
  跳过运行的理由"，`:858`）。
- 退出码：`src/kernel/execute/pass.cpp:2855` `if (ctx->rtmDiags()->hasErrors())` → 这一遍失败 →
  整个运行非 0。

所以"写了文件却返回失败码"不是导出自己判的，是**后面那次 `hasErrors()` 读到前一次请求留下的
诊断**。多请求时，先写的文件留在盘上，退出码说的是后一个请求的拒绝。

## 二、三类读数（构建 `out/latest`，Release，宿主 load 1m ≈ 35–60）

### ② 成功但退出码错：**未复现**

单请求、路径可写时一律 `exit 0`，并且文件完整：

```
$ camel export_minimal.cml std::macro std::opt "onnx::export_model out=$d/ok.onnx" std::nop
exit=0
-rw-rw-r-- 1 zjwei zjwei 158 ... ok.onnx
md5 440c76255bbe9c8ed434a59b1a2124d5
onnx::export_model: wrote $d/ok.onnx
```

同一个命令写进一个**不存在的目录**也成功（`writeModelFile` 会 `create_directories`）：目录被
创建、文件写出、`exit 0`。**没有任何一条"文件完整、可读、退出码非 0"的路径。** 卡片假设的
②在现有代码上不成立，所以**没有为它改退出码映射**——改它会把真实失败说成成功。

### ① 真失败（应非 0）：退出码对，但多请求会留下先前写好的文件

程序里两个 `export_model`，第二个 `out` 指向一个目录：

```
$ camel two_exports.cml std::macro std::opt onnx::export_model std::nvm
exit=1
stdout: onnx::export_model: wrote /tmp/probe_ok.onnx
stderr: error[RuntimeDiag::TranslationRefused]: Translation pass 'onnx::export_model' refused the
        graph: onnx: cannot open '/tmp' for writing.
        --> two_exports.cml:18:5
文件: -rw-rw-r-- 1 zjwei zjwei 133 ... /tmp/probe_ok.onnx     ← 第一个请求的产物，完整
```

- 失败的那个请求**没有留下文件**，诊断带名字与位置 ✓；
- 但**前一个请求的文件留在盘上**，退出码 1。下游"看退出码判有没有导出"就会把这份完整产物
  当成没导出。这是卡片标题描述的现象，归**①**（真失败），不是退出码错。

这是设计页已经写下的一条，不是这一格新定的：**"已经执行的外部效应不在可撤回的范围里：事务
管的是图。"**（`docs/design/graph-editing/README.cn.md`，第 2 节后）。写文件是**外部效应**，
一次运行里**每个导出请求各自成败**：前面写成的文件留下、后面失败照报，与那句一致。所以这里
**不写"整次运行应当原子"**——那与设计页冲突——只把读数留在这里。

### ③ 部分写：目标名下留下一个打不开的文件

`ulimit -f 0` 让写盘在 flush 时被判失败（进程收到 `SIGXFSZ`）：

```
$ bash -c 'ulimit -f 0; camel export_minimal.cml ... "onnx::export_model out=$d/part.onnx" std::nop'
exit=153
ls: cannot access '$d/part.onnx'                     ← 改前：`-rw-rw-r-- ... 0 ... part.onnx`（0 字节）
```

改前目标名下留一个 **0 字节**的文件：工具读它会把"空文件"当成"小模型"，读不出错误来。

## 三、改了什么（只改 ③）

`writeModelFile` 现在写到 `<目标>.partial`，成功才 `rename` 到目标名；写失败删掉那个临时名，
`rename` 失败也删。串行化失败（`serialize` 抛错）仍然发生在任何文件被打开之前。

- 目标名只会出现在**内容已经完整**之后：读的人不会读到半个模型；
- 进程被杀（文件大小限制、写满的盘把运行结束）时，目标名**不存在**，只留下 `.partial` 名，
  下一个读者能一眼看出这是没写完的字节。

**没有**"最后再 `stat` 一次文件补出成功"这类判断：退出码仍然是诊断的，写盘失败仍然是错误。

## 四、前后读数（同一台机、同一命令）

| 项 | 改前 | 改后 |
|---|---|---|
| 单请求成功 | `exit 0`，158 字节，md5 `440c76255bbe9c8ed434a59b1a2124d5` | 同左（字节与 md5 相同） |
| 目录不存在 | `exit 0`，目录被创建、文件写出 | 同左 |
| 多请求、后一个写目录 | `exit 1`，先写的 133 字节文件留在盘上，诊断带位置 | 同左（未改这一路） |
| 写盘被大小限制打断 | `exit 153`，目标名下一个 **0 字节**文件 | `exit 153`，**目标名不存在**，只有 `part.onnx.partial` |
| 打不开目标（父路径是文件） | `cannot open '...' for writing` | 同左（临时名同样打不开，消息不变） |

## 五、计划读数

**本节读数取自基座 `55347980e7`；合并座落地时如换到新基座、层数有变，以晋级读数与该次
`[SUMMARY]` 为准，本页的数不追改。**

- 换底后（`lane/export-exit-code` 换到 `origin/integration` `55347980e7`，构建 `04:48`）
  `feat/modules` + `probe/onnx_model_run.plan.toml`，jobs 4：
  `[SUMMARY] total: 1192, pass: 1187, fail: 0, skip: 4, known failures: 1` —— **0 新红**；
  已知失败逐名：`modules.onnx/ort_loop_values_dynamic`。
- 换底前同一对计划（更早的树）：`total: 2108, pass: 2100, fail: 0, skip: 4, known failures: 4`
  —— 已知失败是 `modules.autodiff/second_order_refused_vjp`、`modules.onnx/ort_loop_values_dynamic`、
  `conv2d_shaped_extent/conv2d_shaped.derived_input_states_the_input_extents.nvm`、
  `conv2d_shaped_extent/conv2d_shaped.kernel_builds_what_it_derived.nvm`。
- `probe.onnx_model_run` 两次都 4/4：`ort_library_in_build`、`model_run_mlp`、`ort_absent_refuses`、
  `model_run_wrong_shape` 全 PASS。

### 少了 916 条：逐条归属

**这句话与上面的数要并排看**：换底后快层 **1192 条里 0 新红**；相对旧基座 **2108 条有 916 条
不再被选中**（320 换 slow / 575 后端变体不展开 / 21 退役改名），**没有一条是漏跑**。

两次运行**同一条命令**，只差构建（都没有 `-Tier`，都是默认 fast）：

```
camel-remote -Plan 'test/plans/feat/modules','test/plans/probe/onnx_model_run.plan.toml' -Jobs 4 -QueueOnTreeLock [-NoBuild]
```

所以少的那些来自**基座与 runner 的选择规则**，不是参数不同。用 runner 自己的 `--list-cases` 在
宿主上数（旧基座用 `git archive 26f1136d5b` 解到临时目录跑同一份 lister）：

```
old fast 选中的用例数 = 2104
new fast 选中的用例数 = 1188
new --tier all        = 1570
2104 − 1188 = 916        （运行里的 total 各 +4 条 probe 与 1 条计行 ⇒ 2108 / 1192）
```

旧 fast 独有的 **916 个名字**，逐个判归属：

| 归属 | 条数 | 证据 |
|---|---|---|
| a) 仍在、但现在是 `slow`（换层） | **320** | 这 320 个名字**全都在 `new --tier all` 名单里**（`comm -12` 命中 320） |
| b) 后端变体不再默认展开（选择规则变了） | **575** | `.nvm` 233 / `.jit` 178 / `.prl` 166 / `.inline_jit` 6，其 `.fvm` 兄弟在 `new_all` 里**全部存在**（575 命中） |
| c) 退役/改名（计划条目删除） | **21** | 见下，对应计划里删除的 13 个 `name`、新增 0 个 |

**b 的机制**：旧 runner **没有 `--backends` 这个选项**，所以 `backends = ["nvm","fvm","jit","prl"]`
的条目**每个后端各跑一遍**；新 runner 默认 `--backends fvm`（`test/tools/run-tests.mjs:1344`
`backends: ['fvm']`，由 `95054b67a7 tests: a run reads fvm, ...` 引入）⇒ 同一族里只留 `.fvm`。
计划里 `backends` 声明本身只从 207 条减到 204 条，变的是**选择默认值**——这是"默认覆盖面变小"，
不是用例消失。（runner 默认值属元层，只记录，不在这一格里改。）

**c 的 13 个删除的 name**：

```
grad_unexpanded_specialize.simplify.nvm、grad_specialized_callee.simplify.nvm、
program_txn_does_not_republish_current、rewrite_does_not_republish_current、
discarded_rewrite_does_not_become_current、
the_help_of_a_module_that_cannot_be_loaded_is_about_the_module、
rules.check_finds_rules_that_do_not_hold、rules.the_table_reads_column_by_column、
rules.an_integer_rule_is_translated_to_a_proposition、
rules.a_rule_outside_the_fragment_is_refused_with_its_reason、
rules.a_library_law_says_no_premise_yet_and_a_tensor_law_is_out_of_coverage、
dead_write.direct.same_output、fuse_bits.default_again
```

归属四笔 integration 提交：

```
19c65dd11e test: move the heavy and the variant cases from the fast layer to the slow layer
a09aa5a196 test: delete duplicate cases, merge same-run cases, drop four probe plans
b289cb2f5f test: a plan whose every case is slow is itself in the slow layer
11ff3132ed rename_identity: the citation names the file, not a line in it
```

计划条目总数：`[[tests]]` **1583 → 1570 = −13**，与上面 13 个删除的 name 一一对应。

## 六、没有做的，和为什么

- **退出码映射没有改**：② 未复现，改它会让真实失败变成 `exit 0`。卡片说"只有 ② 是退出码错"，
  而 ② 在现有代码上不存在。
- **多请求"先写的文件留下"没有改**：设计页写着"已经执行的外部效应不在可撤回的范围里：事务管
  的是图"，写文件是外部效应，每个请求各自成败；本页只把读数摆出来，不另开卡。
- `onnx::save`（`src/stdlib/onnx/module.cpp:128`）与导出走同一个 `writeModelFile`，因此 ③ 的
  修复对它同样生效；这一路我没有另写用例，只有导出侧的两组读数。