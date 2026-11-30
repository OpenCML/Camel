# 入口值该写出来，还是该丢掉

**状态：已裁（2026-11-26 裁定；实现 `402be4b390`（CLI 侧）+ `276dfdc8fd`（emitter 侧））——尖上 `feat/trans/cpp` 已 `56/56/0`。正文不删，裁定的过程要留痕；"待裁"的前提被取代处见页末 ⑤。**

- 时间：2026-11-29
- 缘起：`test/plans/feat/trans/cpp.plan.toml#agree_with_fvm` 的一条红（`trans.cpp`），在尖 `24ef03a3d8` 上复现；同一条用例里还夹着一条"用例已不是程序"的另一件事（见 ④）
- 对象：`src/stdlib/std/cpp/program_emitter.cpp#ProgramEmitter::entryText`、`src/tools/camel-cli/main.cpp`（`writeEntryResultTo` 的调用处）、`src/tools/camel-cli/config.cpp`（`-o/--output`）
- 相关：`internal/questions/2026-11-29-two-entries-and-one-discarded-value.cn.md`（④ 那件事的页）；`5ffd11ffdf`（"the exit code is only what `exit(code)` gives, never the value `main` returns"）

一句话：同一个程序，**解释器把 `main` 的返回值写到标准输出，生成的 C++ 程序把它丢掉**。两边都不报错、都退出 0，只有那一行输出不同 —— 而"入口值算不算程序的输出"没有一条裁定。

## ① 逐例原文（8 例 `differs`）

`agree_with_fvm` 自己的汇总：`8 4.4% differs` / `1 0.6% not a program`。逐例（`stdout.txt` 原文，未截断）：

```
test/cases/compile/entry_args/scalars.cml --arg n=0b1010 --arg rate=0.5 --arg name=hi --arg loud=true: differs: exit fvm 0, cpp 0; line 2, column 1: fvm '11', cpp '<end>'
test/cases/compile/entry_args/scalars.cml --arg n=0x10 --arg rate=0xFF --arg name=hi --arg loud=true: differs: exit fvm 0, cpp 0; line 2, column 1: fvm '17', cpp '<end>'
test/cases/compile/entry_args/scalars.cml --arg n=3 --arg rate=+0.5 --arg name=hi --arg loud=true: differs: exit fvm 0, cpp 0; line 2, column 1: fvm '4', cpp '<end>'
test/cases/compile/entry_args/scalars.cml --arg n=3 --arg rate=-inf --arg name=hi --arg loud=true: differs: exit fvm 0, cpp 0; line 2, column 1: fvm '4', cpp '<end>'
test/cases/compile/entry_args/scalars.cml --arg n=3 --arg rate=0.5 --arg name=hi --arg loud=true: differs: exit fvm 0, cpp 0; line 2, column 1: fvm '4', cpp '<end>'
test/cases/compile/entry_args/scalars.cml --arg n=3 --arg rate=inf --arg name=hi --arg loud=true: differs: exit fvm 0, cpp 0; line 2, column 1: fvm '4', cpp '<end>'
test/cases/compile/entry_args/scalars.cml --arg n=3 --arg rate=nan --arg name=hi --arg loud=true: differs: exit fvm 0, cpp 0; line 2, column 1: fvm '4', cpp '<end>'
test/cases/consistency/entry/fallible_ok.cml: differs: exit fvm 0, cpp 0; line 2, column 1: fvm '7', cpp '<end>'
```

`--arg` 那几行不是噪声：它们证明**入口值确实存在且随实参变**（`n=0b1010` 得 `11`、`n=0x10` 得 `17`、`n=3` 得 `4`），所以这不是"某一边恰好打印了别的东西"，而是"一边写了入口值、另一边没写"。`cpp '<end>'` 是"这一边在第 2 行什么都没写就到了结尾"。

## ② 两侧的实现原文

**C++ 一侧：入口值按类型分三支，`int`/`i64`/`bool` 明确不写。**
`src/stdlib/std/cpp/program_emitter.cpp:525-533`：

```cpp
    body += value == call ? std::format("    {};\n    return 0;\n", call) : "    return 0;\n";
} else if (
    type->code() == TypeCode::Int32 || type->code() == TypeCode::Int64 ||
    type->code() == TypeCode::Bool) {
    // Status-like values stay off standard output; they are the function's value, not a code.
    body += std::format("    (void)({});\n    return 0;\n", value);
} else {
    body += std::format("    rt::println({});\n    return 0;\n", value);
}
```

⇒ 8 例的分歧全部落在中间那一支：`fvm '4'` 的那个值在 C++ 里是 `(void)(...)`，只求值不输出。

**解释器一侧：入口值写到输出，退出码与它无关。**
`src/tools/camel-cli/main.cpp:928-938`：

```cpp
    // What `main` returns goes to the output: the file given with -o, else
    // standard output for the values that join the program's output. The value
    // is `main`'s own; the exit code comes only from `process::exit(code)`
    // (design principles 9.8), never from the returned value.
    ctx->setEntryResultDeclared(
        entryDeclaresReturnType(parser->ast()).value_or(true));
    camel::execute::writeEntryResultTo(
        ctx,
        Run::outputFile.empty() || Run::outputFile == "stdout" ? std::string()
                                                               : Run::outputFile,
        useJsonFormat);
```

`-o/--output` 的说明同样写着入口值是输出（`src/tools/camel-cli/config.cpp:881-883`）：*"where the value main returns is written (default: stdout): a scalar as text, a tensor as .npy, a struct or tuple as a directory of those"*。

**两侧的措辞不一样，代码因此不一样**：解释器这一侧说"main 返回的值**是输出**"，C++ 那一侧说"状态类值是函数的值、**不是输出**"（`program_emitter.cpp:529` 的注释原文）。

## ③ 问题：入口值该写 stdout，还是该丢

**选择一：写。** 删掉 `program_emitter.cpp:526-531` 那一支，让 `int`/`i64`/`bool` 也走 `rt::println`。
代价：生成程序的标准输出与解释器一致；改变的是"状态类返回值不出现在 stdout"这条既有行为，凡是拿生成程序当工具用（把 `int` 返回值当退出状态传下去、而输出要保持干净）的地方都要跟着改；`test/tools/cppexec/expect.txt` 那 174 个程序的期望输出里凡是这类值都要重钉。

**选择二：丢。** 让解释器不写入口值（`writeEntryResultTo` 只写非状态类值，或 `-o` 之外不写）。
代价：`main.cpp:928-931` 那段注释与 `-o` 的帮助文字都要改；更重的是**今天依赖"程序的输出里有一行入口值"的用例全部要重钉**（`entry_args/scalars.cml`、`consistency/entry/fallible_ok.cml` 这两族就是用那一行做判据的），并且那会把"程序跑出了什么"从 `main` 的返回里拿走 —— 与 `5ffd11ffdf` 把退出码从返回值里拿走是**同一个方向的第二次**。

**两个选择都要动别处**：写要重钉 C++ 侧的期望输出，丢要重钉解释器侧的一批用例。所以这不是"改一处"的红。

## ④ 另一件事：`fn_result_dropped.cml:14:9` 不是程序了

同一条用例里还有 `1 0.6% not a program`：

```
test/cases/trans/cpp/fn_result_dropped.cml: not a program: (fn_result_dropped)…/fn_result_dropped.cml:14:9: [Error]: The result of '*' is …
```

用例第 13-15 行是一个 lambda 体里以 `x * 10` 作语句（值被丢弃），今天这条写法被前端拒绝。**与 C++ 发射器无关**，另有页面在写：`internal/questions/2026-11-29-two-entries-and-one-discarded-value.cn.md`。这里只作指针，不重复。

## 答复（决策者，2026-11-29）

答案是"写出"，现行文档已定：`main` 的返回值不论什么类型都是同一个意思，写出是驱动接在 `main` 后面的一次输出效应（设计原则 9.8，负责人 2026-11-26）；docs/cli 写明"数字就是数字"；独立 C++ 的设计要求四个后端的 stdout 逐字节相同。本页引的三分支代码已经改成只有一支打印。

要做的是改两处过时文档：docs/design/cpp-standalone/README.cn.md 里"整数不打印"那句和"程序的结果"的旧说法。验收：`agree_with_fvm` 的差异从 8 降到 0。

## ⑤ 裁决与取代（2026-11-29 追记）

**已裁，不再是待裁。** 11-26 的 owner ruling 是：`main` 是普通函数、它的值就是函数的值，**声明过就由 driver 写出来**（`276dfdc8fd` 的提交正文原话：*design principles 9.8, owner ruling 2026-11-26*）。两侧都已实现：

- **CLI 侧 `402be4b390`（2026-11-28）**「main: a declared return type is the ask to write the value, whatever the type」：按类型分档的抑制删掉了，`main` 返回 3 就印 3、退出 0；`docs/cli.md`、`docs/technical/06`、`docs/technical/27` 同步，四条用例重钉。
- **emitter 侧 `276dfdc8fd`（2026-11-29 16:27）**「cpp: a number and a bool that `main` returns are printed as any other value」：`(void)(…)` 那一支换成 `rt::println(value)`，并写明 *No case, no expectation and no harness changed*（`expect.txt`/`run.py` 比的是 `std::fvm`，它一直是对的）。

**本页"待裁"的前提已被尖上的读数取代。** `origin/integration @ 65e5af6fc4` 上整份 `test/plans/feat/trans/cpp.plan.toml`：`[SUMMARY] total: 56, pass: 56, fail: 0`（run `20261129_182947_27044_63d1`，`binary built 2026-11-29T18:29:56`）⇒ §① 的 8 例 `differs` 在该尖上不复现。

**那句注释的出处**：`git log -S 'Status-like values stay off'` 只命中两笔——`5ffd11ffdf`（2026-11-27）**加上**它，`276dfdc8fd`（2026-11-29）**删掉**它。**那句注释有出处——出处是一笔正在推翻自己的提交（`5ffd11ffdf` 加、`276dfdc8fd` 删）。所以这里没有谁在违反记录，是记录比实现早两天，而实现今天 16:27 补上了。**

**`std::nvm` 与"不声明"的对照（本页此前缺的两格）**：`func main() => int sync { println('body'); return 7 }` 在 `std::fvm`、`std::nvm` 与生成程序上分别是 `body`/`7`、`body`/`7`、`body`（第 2 行 `<end>`），三者 exit 0；不声明返回类型的 `func main() sync` 三边都只有 `body`、exit 0 ⇒ 分叉只在"声明过"这一格。

**"故障句子逐字比"与入口值的关系**：`run.py --faults` 比的是**故障句子逐字相同**；入口值在尖上两侧一致（都不多写），所以 `test/tools/cppexec/fault_words.txt` **保持空表即对**（它登记的是"该不同而不同"，不是入口值）。
