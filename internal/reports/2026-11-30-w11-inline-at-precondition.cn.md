# W11 前提：`inline(at, () => w)` 能不能由程序自己选时机（2026-11-30）

**要答的一问**：训练后量化的前提是"程序自己选时机"——`inline(at, () => w)`（`at` 指定时机，闭包 `() => w` 是那时要做的事）能不能在尖上一次编译里跑通，把运行期才有的权重变成规则看得见的常量。

**答案**：**机制成立，前提对量化不成立**。程序确实能自己选位置并把展开结果当常量接进图（§3 的对照读数）；但只要闭包**捕获任何变量**（训练出的 `w` 只能以捕获方式进入），`graph.inline` 就拒绝，而它点名的那条修复路径（`std::defunctionalize`）对同一族**同样拒绝**——两条路互相挡。所以"同一次编译里由程序选时机完成量化"这条前提**不成立**，能用的仍是两段（训练写文件 → `--arg` + `std::opt` + 规则）。

构建：`/home/zjwei/camel-work/grad-fn-value/out/latest/bin/camel`，源码 `38ac791c52`（integration 尖）。**只判对错，不量时间**；容器负载见 `[load]`（约 60）。

## 1 已有的那一半（`09a4710b56`，`internal/reports/2026-11-30-cc-supplements.cn.md` §1）

那一轮已经把量化的前提逐条量过，本页**不重做**：

| 做法 | 读数 |
|---|---|
| `int8` 规则 `matmul_int8` 的要求 | `is_constant(w)` |
| (b) 闭包捕获训练后的 `w`（`q_b_closure`、`q_c_arg`） | 捕获值是闭包图里的 **Port**，`is_constant` 为 false，`rewrites=0 fired=no` |
| `w` 经 `--arg` 绑定 | 绑定是根图对 `main` 的一次 CALL，`main` 图里 `w` 仍是 Port，`rewrites=0` |
| `with <w>` 绑定训练值（`q_d_with`） | Port，`rewrites=0` |
| **(a1) `inline(at, () => w)`（`q_a1`）** | 拒绝：`error[RuntimeDiag::InvalidArgument]: Invalid argument of 'graph.inline': the function value captures variables: run \`std::defunctionalize\` on it and expand the call it leaves.` |
| (a2) `add_constant(d, w)`（`q_a2`） | 编译期拒绝：`No candidate of 'add_constant' applies ... every candidate's 'when' condition is false ... when is_ordered::<T>()`（不收张量） |
| (a3) 对照：`inline(at, () => 字面量)` 后 `replace(端口, made)` | Data，`is_constant` true，`rewrites=1 fired=yes` |

**缺的那一半**：那条拒绝里点名的修复路径（"先跑 `std::defunctionalize`，再展开它留下的调用"）**到底走不走得通**，以及门槛是"值只有运行期才有"还是"闭包捕获了东西"。本页补这两条。

## 2 补的读数（尖 `38ac791c52`，程序在 `/tmp`，与 `benchmarks/cc/q_a1_inline_capture.cml` 同形）

**E1 复现**：原样跑，尖上仍是同一条拒绝，原文与 §1 一致：

```
error[RuntimeDiag::InvalidArgument]: Invalid argument of 'graph.inline': the function value captures variables: run `std::defunctionalize` on it and expand the call it leaves.
   --> /tmp/q_a1b.cml:29:16
    |
 29 |     let made = inline(at[0], func () => float[2, 2] { return w })
    |                ^^^^^^
```

**E2 按它点名的路径先跑 `std::defunctionalize`**——**这条路径是循环的**：

```
DEFUNCTIONALIZE types=0 values=0 calls=0 refused=3
DEFUNCTIONALIZE refused='(x: float[2, 2]) => float[2, 2]' reason='the value is read by a node that is not a call'
DEFUNCTIONALIZE refused='() => float[2, 2] pure' reason='the value is read by a node that is not a call'
DEFUNCTIONALIZE refused='(n: Node) => bool uses n' reason='the value is read by a node that is not a call'
warning[RuntimeDiag::DefunctionalizationIncomplete]: Defunctionalization left ... as written.
...
error[RuntimeDiag::InvalidArgument]: Invalid argument of 'graph.inline': the function value captures variables: ...
```

`types=0 values=0 calls=0`：这条遍**一个函数族都没能改写**——三族都被"the value is read by a node that is not a call"拒掉，其中就包括那个闭包 `() => float[2, 2] pure`；而读它的那个"不是调用的节点"正是 **`graph.inline` 算子自身**。随后同一条 `InvalidArgument` 再次出现。所以拒绝里给的修复路径与拒绝本身**指向同一件事**：`graph.inline` 把函数值当参数读，去函数化不肯改写被算子读的值（设计如此，见 `DefunctionalizationIncomplete` 的 help：猜一个会改变哪些效应真的跑），于是绕不出去。

**E4 换一个"编译期就有"的捕获**——`let w = [[1.3, 2.7], [3.1, 4.9]] as float[2, 2]`（不训练，字面量），其余同形：

```
error[RuntimeDiag::InvalidArgument]: Invalid argument of 'graph.inline': the function value captures variables: ...
```

⇒ **门槛不是"值只有运行期才有"，而是"闭包捕获了变量"**。`let` 绑定的东西（哪怕是编译期字面量）都从端口进闭包，于是 `() => w` 一律被拒。

**E5 对照：闭包不捕获**（字面量写在闭包体里，`benchmarks/cc/q_a3_inline_literal.cml` 同形）——机制本身是通的：

```
made is_constant=true
rewrites=1 fired=yes
```

程序自己挑了位置（`at[0]` 是 `model` 图里的第一个算子节点），展开的结果是 **常量**（`is_constant=true`），再 `replace(ports[1], made)` 把权重端口接到它上面，`matmul_int8` 就**触发**（`rewrites=1`）。这条与 §1 的 (a3) 一致，**在尖上仍是这个读数**。

## 3 结论

- **成立的部分**："程序自己选时机"这个机制在——位置由程序给（`at` 是草稿图里的节点），展开把值变成图里的常量，规则看得见，输出与原程序一致（§1 的有效读数：未量化 `[[2.7551, 4.8383], ...]` vs 量化后 `[[2.7497, 4.8211], ...]`，字面量对照 `q_e_ctl` 同样触发）。
- **不成立的部分**：要"由程序选时机"把**训练出来的 `w`** 内联进去，就必须让闭包捕获 `w`，而 `src/stdlib/graph/txn.cpp:905` 对捕获一律拒绝（文档化的五种拒绝情形之一是"the function value captures variables"，见 `:473`）；点名的修复路径 `std::defunctionalize` 对"被非调用节点读取的函数值"明确不动（`src/stdlib/std/…` 的去函数化遍），而 `graph.inline` 正是那个非调用节点 ⇒ **两条路互挡，不是先后顺序问题**。
- **因此**：W11"在一次编译里由程序自己选时机完成量化"的**前提不成立**，挡它的是"闭包捕获变量"这一条（`RuntimeDiag::InvalidArgument`，`src/stdlib/graph/txn.cpp:905`），而不是"值是不是运行期产生的"（E4）。可用的仍是两段：`camel q_f_train.cml -o w` 写出权重文件，再 `camel q_e_pass.cml --arg w=w.npy std::opt q_e_pass::quantize`（§1 末）。
- **若要它成立，缺的是语义决定而不是实现**：要么 `graph.inline` 接受捕获值并把捕获的槽在 `at` 处落成常量（这是"内联即常量折叠"，要定捕获值何时可当常量），要么去函数化改写"被算子读的函数值"（设计已明确拒绝猜这一条）。本页只给读数，不改量化实现。

## 4 复现

```sh
# E1/E2：把 benchmarks/cc/q_a1_inline_capture.cml（在 09a4710b56）取出来
camel /tmp/q_a1.cml std::nvm                                   # E1：同一条 InvalidArgument
camel /tmp/q_a1.cml std::defunctionalize std::nvm              # E2：types=0 values=0 calls=0 refused=3
# E4：把第 23 行的 train(...) 换成字面量
camel /tmp/q_a1_literal.cml std::nvm                           # E4：仍被拒
# E5：benchmarks/cc/q_a3_inline_literal.cml（无捕获）
camel /tmp/q_a3.cml std::nvm                                   # made is_constant=true / rewrites=1 fired=yes
```