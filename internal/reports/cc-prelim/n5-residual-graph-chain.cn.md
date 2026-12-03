# N5 残余图链：`std::macro → std::opt → std::run`，命令行与程序内两种调法

**prelim —— 不计时、不判性能。** 本页只回答“这条链的每一步是否各自做了实事、残余图是否可提交、两种调法是否一致”。

- 读数：`[SUMMARY] total: 5, pass: 5, fail: 0`；`RUN_EXIT=0`；`[TREE] clean`
- 文件：本目录 `n5-cli.cml`（命令行半）、`n5-inproc.cml`（程序内半）、`n5.plan.toml`（5 条验收）

## 被测函数

```camel
#macro
func bump(x: int) => int sync { println('macro effect once'); return x + 2 }

func work(x: int) => int sync {
    let a = x * 3 + 1 + 1        // 子计算 1，带可折叠常量
    let b = (2 + 3) * x - 2      // 子计算 2，带可折叠常量
    let c = bump(41)             // 由 std::macro 在宏那一步展开并执行其效应
    println('effect once')       // 其余部分的效应
    return a + b + c
}
```

`x = 7` 时 `a=23`、`b=33`、`c=43`，值 **99**。两个子计算互不依赖；`bump` 是唯一的宏调用；效应两条。

## 六条验收

| # | 判据 | 读数 | 证据 |
|---|------|------|------|
| ① | 每一步都做了实事 | **成立** | `std::nop` 输出**空**（什么都没跑）；`std::macro std::nop` 只输出 `macro effect once`（宏在那一步展开并执行了它的效应，程序没跑）；`std::stats`：base `nodes30 edges30 direct_calls2` → after macro `edges28 direct_calls1`（`bump` 调用被消掉）→ after macro+opt `direct_calls0 opers12`（`work` 被内联）；`std::run` 打印 99 |
| ② | 残余图非空且能提交 | **成立** | 程序内 `m(work) !! work`、`o(afterMacro) !! afterMacro` 两步都提交成功；`nodes(graph_of(...))` 读取到非空图；`residual nonempty: true` |
| ③ | `std::opt` 确实改写了残余图 | **成立** | 程序内 `opt changed it: true`，`sizes: 18 -> 13`（这一对数字量自候选二进制；计划只断言“变小”这一事实与 `sizes: <n> -> <m>` 的形状，不断言具体数字）；命令行侧 `direct_calls1 → 0`、`opers11 → 12` |
| ④ | 宏那步效应恰好一次、其余效应恰好一次 | **成立** | 命令行链 stdout 精确等于 `macro effect once` / `effect once` / `99`（`expect_stdout_exact`，整段 stdout 逐字符比较 ⇒ 任何一条效应多打一行即红）；`std::macro std::nop` 只有 `macro effect once` 一行 ⇒ 宏效应在展开那一步恰好一次 |
| ⑤ | 原函数值完好、没有旧版本被覆盖 | **成立** | 链跑完 stdout 是 99；程序内先提交残余图、再调用**原** `work(7)`，仍得 99（这一次调用会再打一次 `macro effect once`——原函数的宏调用还在，这正是“原版本没被覆盖”的可观察面） |
| ⑥ | 全在一个进程里、不落文件 | **成立** | 程序内半整条链由一次 `camel n5-inproc.cml std::fvm` 进程完成（pass 以值的形式在程序内调用）；`[TREE] clean: … 0 before, 0 after`（运行前后 checkout 里的未提交路径数都是 3，且都是本目录这三个源文件本身） |
| 附加 | 命令行与程序内两种调法一致 | **成立** | 两条路的效应行相同（`macro effect once`、`effect once`），值同为 **99** |

## 计划逐条 PASS 行

```
[PASS] cli.macro_step_alone      121.71 ms   ① ④
[PASS] cli.chain                 157.89 ms   ① ④ ⑤
[PASS] cli.stats_after_macro      57.43 ms   ③（direct_calls 2 -> 1，且残余图非空）
[PASS] cli.stats_after_opt       163.92 ms   ③（direct_calls -> 0，且残余图非空）
[PASS] inproc.chain              185.71 ms   ② ③ ④ ⑤ ⑥ + 两种调法一致
```

## 没有拿到 / 没有断言的

- **具体图尺寸只在候选二进制上量过**（`18 -> 13`）：计划里用 `^sizes: [0-9]+ -> [0-9]+$` 只断言形状，具体数字**没有落字**（runner 只存失败用例的 stdout）。要落字需要一次故意失败的探针，本页不做（重复取证）。
- 本页**不**主张 `std::opt` 的收益、也不主张残余图链比整图运行快或慢：没有计时，也不该有。