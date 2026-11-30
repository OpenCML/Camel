# 2026-11-30 C2 第 4 步·后半：驱动程序按词分派（作业单）

这一页不落代码，只把"第 4 步的后半"要改哪几处、判据怎么取、依赖谁、退到哪儿写死，好在
`lane/c2-pass-call`（cap-probe 的枝）合进 `origin/integration` 之后照单落码。基线数值与
`internal/plans/2026-11-30-c2-step4-dispatch-baseline.cn.md`（同一枝上的作业单）同源，这里不重写它的三列表。

## 一、为什么不是"改一处"

第 4 步要的是"驱动程序对每个词解析出**函数值**，把它作用于当前的根函数值，与程序里那次调用走同一个入口"
（`internal/plans/2026-11-26-pass-as-function.cn.md` 第 4 条）。今天驱动侧交出去的是**整个程序加一串词**：
`applyPassesDetailed(program, words, ctx, os)`（`src/kernel/execute/pass.cpp`）。所以"按词分派"不是把
`main.cpp` 一处换掉，而是把驱动侧从"交一串词"改成"逐词解析、作用、拿回根函数值"。

## 二、依赖与顺序

**依赖**（都在 cap-probe 的枝上，本页不重复做）：

- "这个词解析成什么"的公开查询：`src/kernel/include/camel/execute/pass/detail/resolve.h` 的
  `ResolvedPass{factory, known, paramProblem, problem, missingPass}` 与它的
  `resolvePassWithModule`。今天的查询只在 `pass.cpp` 内可见，**公开化是那一枝的"声明搬迁"**；驱动侧
  唯一要问的问题就是它。
- Camel 函数的参考执行器：`src/stdlib/std/builtin/executors/camel_pass_reference.cpp`（Camel 遍不再经
  `camel_pass.cpp` 那层转接之后，它作用于一个函数值的那条路）。
- kernel 侧的分派点改造：`pass.cpp` 里的 `resolvePass` / `findDescriptor` / `resolvePassOperator`。

**顺序**：

1. `lane/c2-pass-call` 合入 `origin/integration`（信号：`git merge-base --is-ancestor lane/c2-pass-call origin/integration`
   返回 0，或协调者说它在合并队里排上了）。
2. 本枝 rebase 到那上面，然后照第三节改**驱动侧 8 处**、按第四节补两条用例。
3. 读数全绿后交回：`[SUMMARY]`、三后端两路逐字节的原文、枝面读数。

**在它合进来之前**：不动 `src/tools/camel-cli/**`、`src/debugger/**` 之外的任何东西，也不动那一枝动过的
`src/kernel/execute/{pass.cpp,camel_pass.cpp,graph_caller.h,pass_declarations.h,pass_spec.h}`、
`src/kernel/include/camel/execute/pass/{base.h,params.h,detail/*}`、`src/stdlib/std/exec/executor.cpp`、
`src/stdlib/std/builtin/executors/camel_pass_reference.cpp`。

**退路（执行入口替换）**：若 12-02 20:00 前做不到第二步，就只把分派点换成"词 → 遍 → 执行"、**保留旧转接**
（Camel 遍仍走 `camel_pass.cpp`），把"为什么退"和"退到了哪"写进交回；判据不变（三后端两路逐字节同、
`feat/opt` 与 `feat/compile` 全绿）。

## 三、驱动侧的 8 处调用点（3 个工具，一处都不能漏）

| 位置 | 用途 |
|---|---|
| `src/tools/camel-cli/main.cpp` | 用户写的词表（`Run::resolvedPassList`） |
| `src/tools/camel-cli/main.cpp` | 没人消费时的回退词表（`Run::fallbackPasses`，即 `std::run`） |
| `src/tools/camel-cli/timeit.cpp` | 计时前的词（`prefixPasses`） |
| `src/tools/camel-cli/timeit.cpp` | 被计时的那一个词（`Run::timeitPass`，单独一次） |
| `src/tools/camel-cli/timeit.cpp` | 计时后的词（`suffixPasses`） |
| `src/tools/camel-cli/timeit.cpp` | 回退词表 |
| `src/debugger/src/run.cpp` | 调试器的词表 |
| `src/debugger/src/run.cpp` | 调试器的回退词表 |

两处之间还有两支读的是**结果**、不是词：`result.errored()`（错误值 → `reportPassErrorValue`）与
`result.consumed()`（决定要不要跑回退词表）。**分派换掉之后这两支照旧**：错误值照旧报，`consumed` 照旧决定
回退，措辞一字不动。

## 四、判据与要补的两条用例

判据三列，都在同一尖上取：

1. **两路逐字节相同**：同一个词，命令行上点名与程序里调用，`std::cxx::cse` 的两路读出的 40 字节相同，
   `nvm`/`fvm`/`jit` 三个后端各一份。已钉五条在 `test/plans/feat/modules/pass_as_value.plan.toml`
   （cli × nvm、program × nvm/fvm/jit）；**缺 cli × fvm 与 cli × jit 两条**，本页的活儿里补上。
   40 字节原文：`subject\n\n\n:op/add_l\n:op/mul_l\n:op/add_l\n`。
2. **遍名解析用例**：`feat/opt` 与 `feat/compile` 全绿（转接层删掉后，词仍解析得到、带 `with` 参数仍绑定、
   解析不到的词仍报那条原文）。
3. **枝面读数**：`node scripts/test.js --changed --list`（基 `merge-base`）给出本枝要跑的用例数，照它跑。

## 五、不动的东西

`known_fail` / `examples.tsv` / `runner-output.mjs` / `perf-gate.mjs` 不动；断言不改。cap-probe 枝上已动的
文件一行不改（合入后按它的形状读）。