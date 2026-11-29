# 两条 fault 用例少一行输出，与一条「自称 3.9 却查不到」的注释

**状态**：待裁（两处判定都要语言作者或决策者一句话；**裁定前两处都保持红、表一个字节不改**）。

写这页的直接原因：`trans.cpp` 的两条 slow 层红（`every_fault_program_says_what_fvm_says` 的 `2 extra`、`every_expect_program_links_no_runtime` 的 `1 extra`）都不是"记录件过期"——第二问甚至牵出一条更重的东西：**有一条 case 的头注释引用了一条原则里不存在的句子**。读数全部只读取来，未改任何表、未改任何 case。

## 1. #5 的现象：同一件事，两侧说法不同

跑法 `camel-remote … -Plan test/plans/feat/trans -Tier slow`（尖 `42f7605f82`，run `20261129_143913_81252_xadn`），`run.py --faults` 的原文：

```
fault programs: 52   compiler: /home/zjwei/camel-work/bin/clang++
    48   92.3%  same
     2    3.8%  differs
     2    3.8%  not translated
test/cases/compile/chain/fault_call_first.cml: differs: exit fvm 0, cpp 0; line 2: fvm '50', cpp '<end>'
test/cases/compile/chain/fault_call_second.cml: differs: exit fvm 0, cpp 0; line 2: fvm '50', cpp '<end>'
  differs and is not in the baseline: test/cases/compile/chain/fault_call_first.cml
  differs and is not in the baseline: test/cases/compile/chain/fault_call_second.cml
FAIL: the faults that differ are not the ones the baseline names (2 extra, 0 gone)
```

`fault_words.txt` 的设计是**空表**（文件头自述：48/50 逐字相同、2 条未翻译、**0 条不同**；表只登记"该不同而不同的"，`GAP` 是"这个后端没有的故障"）。所以 `2 extra` 的含义是：**两条老 case 现在真的不同了**。两条 case 最近改动 `eb20efab7b`（2026-11-23，只改返回类型记法）——**case 没变，产物变了**。

### 定位到的那一笔：`5ffd11ffdf`（2026-11-27）

`git show 5ffd11ffdf -- src/stdlib/std/cpp/program_emitter.cpp` 的注释改造（原文）：

```
-    // Only a `main` that declares its return type gives the program a result (design
-    // principles 9.8): an integer or a bool is the exit code, any other value is printed. A
-    // declared `T!` that failed is an error nobody handled: reported on standard error, exit
-    // code 1 (src/execute/entry_args.cpp, writeEntryResultTo).
+    // The value of `main` is the value of an ordinary function, not a result of the program
```

同一提交的说明（原文）：

```
The driver read the value `main` returned as the process exit code: … Design principles 9.8 says
`main` is an ordinary function and the program itself has no result, so the derivation is gone …
The C++ standalone emitter follows the same rule: a declared status-like entry type is discarded
and the generated function returns 0.
… a status-like value is still not printed on standard output -- that is the command line's choice
of what to print, not a consequence of the exit code.
```

⇒ 分叉点写在那里：**解释器/CLI 侧仍把入口值写出来（`50`），独立程序侧按新规则丢弃（不写）**。该提交的测试清单带了 `consistency/entry`、`modules/rules`、ONNX 那条，**没有带 `compile/chain/fault_call_first|second`** ⇒ 这两条成了跟随红。

## 2. 问题句

**入口值在"命令行跑解释器"与"编译出来的独立程序"两侧，该不该显示成一致的东西？**

- 若**该一致**：哪一侧是 9.8 之后的正解？是 CLI 不该再把入口值打印到 stdout（那么这两条 case 的期望要改，`fault_words.txt` 仍保持空），还是独立程序该跟 CLI 一样把它写出来（那么改的是 emitter，与 `5ffd11ffdf` 的意图冲突，需要作者重述 9.8）？
- 若**不该一致**：那这两条 case 为什么把"两侧逐字相同"当作期望？`run.py --faults` 的判据是"故障句子逐字相同"，而这里不同的**不是故障句子，是入口值那一行**——于是要么 `run.py` 的比较范围该收窄（只比故障行），要么这两条 case 该注明例外（`EXCEPTION` 已在 `fault_words.txt` 里有先例）。

**这一句不裁，谁来都只能猜。** 现读数下：两侧都在红里，`fault_words.txt` 保持空表是对的（它记的是故障句子，不是入口值）。

## 3. #4 的现象：一条 case 头注释引了不存在的条款

`run.py --standalone` 的原文：

```
  links the runtime and is not in the baseline: test/cases/trans/cpp/fn_result_dropped.cml
FAIL: the programs that link the runtime are not the ones the baseline names (1 extra, 0 gone)
  FAIL: std::cpp did not write a program
  (fn_result_dropped)test/cases/trans/cpp/fn_result_dropped.cml:14:9: [Error]: The result of '*' is not used, and '*' changes nothing: it returns a new value; use the result ('let ys = ...')
```

- **产出点**：`semantic.UnusedPureResult`（`src/kernel/diagnostics/registry.tsv:137`；文案 `src/kernel/core/error/diagnostics/messages/semantic.cpp:492`）。
- **触发处**：`test/cases/trans/cpp/fn_result_dropped.cml:14`（`x * 10`），该文件由 `ee550f53dc`（2026-11-28）加入。
- **`bridged.txt` 只有 1 条、`expect.txt` 165 条都没变** ⇒ 多出来的第 5 个不是"表过期"，是**翻译失败后被算进 `extra`**。

### 更重的一条：那条注释的依据查不到

该 case 的头注释写：

```
// A function that gives a value where a `void` function type is wanted: the function value is
// made at the position's type and the result is dropped there (design principles 3.9), which is
// what the interpreter does.
```

而 `docs/design-principles.cn.md` 的 **3.9 全节是第 245–262 行**，逐行读下来没有这句话：

- `:247` 错误值是一个固定的内建结构（种类名、消息、位置）；
- `:248` 可能出错的值只写 `T!`；
- `:253` **`return` 给出的是它所在的块的值**；
- `:255` 错误与故障是两回事；
- `:256` 故障沿依赖传播；
- `:257-260` `attempt` 在函数边界把故障变成错误值（含"结果在边界内算完/流逐次隔离/效应不回滚"）；
- `:279`（3.9 之后的段落）"同步块里一个 `T!` 的值没有被使用，是编译期警告……故意丢弃写 `let _ = ...`"。

**"值在 void 函数类型处被丢弃"这句话，3.9 里没有。** ⇒ 这是**注释引了一条不存在的条款**，本身是缺陷（注释也是树的一部分）；它同时也是这条 case 拒绝改成合法形状时唯一的挡箭牌——挡箭牌一撤，"故意丢值"就没有依据了。

## 4. 两种归法与依据

- **甲：归"fault 家族"，用 `fault_words.txt` 登记一条。**
  依据：该表的角色就是"某后端在一条 case 上给不出与解释器相同的答案"，`GAP` 的定义是"这个后端没有的故障"。
  **不成立的理由**：`GAP` 描述**故障句子不同/缺失**，不描述**翻译被拒**；`run.py` 的 `extra` 集合若装进"翻译失败"，以后每个失败都要靠特例解释。
- **乙：把这条 case 写成能翻译的形状（或显式 `let _ = x * 10`）。**
  依据：既然注释引的 3.9 里没有那句话，"不写 `let` 就是对的"没有条款支撑；而 3.9 里确有 `:279`"故意丢弃写 `let _ = ...`"——**这一句恰好指向相反方向**。

**裁定前：两处都保持红，`fault_words.txt`、`expect.txt`、`bridged.txt`、`fn_result_dropped.cml` 一个字节都不动。**

## 答复（决策者，2026-11-29）

两问都由现行规则定。#5 与 is-the-entry-value-visible 一页同一件事：入口值写出，代码已改；`fault_words.txt` 保持空表。#4 选乙：11-27 已定，在声明交回 `void` 的形参处传一个以非 `void` 纯值结尾的函数，报 `UnusedPureResult`，所以前端拒绝是对的；设计原则 3.9 里没有那条注释引的句子，故意丢弃要写 `let _ =`。

修法：把这条 case 改成负向用例，点名 `UnusedPureResult` 并钉位置，移出可翻译集合；若还需要"函数值按位置类型写出"的见证，另写一条结尾是带效应、非 void 值的用例。验收：`fault_call_first`、`fault_call_second` 恢复相同，独立 C++ 0 extra。
