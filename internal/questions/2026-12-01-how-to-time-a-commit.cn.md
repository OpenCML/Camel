# 问：在 Camel 程序里，怎样把一次 `commit` 计时？

**背景**：论文 ① 运行时代价的两格（`e8-commit` 三档节点数）要测"每次提交的代价"。夹具 `benchmarks/e8-commit/gen_e8_commit.mjs` 的模板在 `timed(...)` 里调 `commit(d)`，当前尖上**编不过**：

```
error[SemanticDiag::NoMatchingFunction]: No matching function found for argument types: <> (Draft<(x: int) => int pure>).
    --> e8_commit.cml:124:19
124 |     let f = commit(d) !! target
    |                   ^^^
help: Available overloads: <graph:commit>: (d: Draft<F>) => G! uses var d
```

**四种形状，报错逐字相同**（位置随图大小线性移动，始终在 `commit(d)` 这一行）：

1. 纯闭包捕获：`timed(func (u: int) => void { let f = commit(d) })`，`d` 在外层 `let d = open(target)`；
2. 闭包内局部 `var`：`timed(func (u: int) => void { var d = open(target); … commit(d) })`；
3. 顶层 `sync` 函数 + 局部 `var`：`func do_commit(index: int) => void sync { var d = open(target); … commit(d) }`，再用 `timed(do_commit, index)`；
4. 在 3 的基础上加 `!!`：`let f = commit(d) !! target`（照 `benchmarks/cc/q_a3_inline_literal.cml:32` 的 `commit(d) !! model` 形状）。

**已有的线索**：
- `timed` 第一个形参**接受 `sync` 函数值**（第 3 种形状不再报 effects 不符，错误只剩 `commit(d)` 这一处）；
- 报错里的 `argument types: <> (Draft<(x: int) => int pure>)` 与 overload 的 `(d: Draft<F>) => G! uses var d` 差在返回类型 `G!` 与 `uses var d`，**不是** `Draft` 那一层；
- 仓内 `commit(` 的命中都是**顶层调用**（`benchmarks/cc/q_a3_inline_literal.cml:32`、`test/cases/probe/editview_b/*`），**没有"在被计时/被闭包包住的体里 commit"的先例**。

**要问的**：
1. `commit` 的正确调用形状是什么（`G!` 是否要求调用体本身是可失败的，例如 `sync!` 或需要 `!!` 之外的标记）？`!!` 在这里的语义是什么（"试着应用"还是别的）？
2. 若要在一个程序里**反复测量"一次提交"的代价**，官方允许的写法是哪种：① 每次重复 `open` 一个新 draft 再 `commit`；② 一个 draft 内多次 `commit`；③ 由外部 runner 计时、程序只做 `reps` 次提交（差分法）？
3. `timed` 的计时区间是否包含**写效果**的副作用（它用读钟算子建依赖，写效果会不会被排到区间外）？这决定 ③ 的数字能不能当"提交代价"。

**我们的默认做法（不阻塞）**：今晚把这两格记为 **"量法不可得"**，不用任何替代量顶替（尤其不拿"整进程墙钟减执行"冒名）；论文里写清该格缺、缺在哪一步。