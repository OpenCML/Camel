# 图 10 的标量段：分配、两张不一样的图、以及 `jit::compile` 什么都没编译

**这一段是"报实情"的一段，不是"C1 变快了"的证明。** 它回答三件被问到的事：慢在分配上、两种同样语义的写法给出**两张不同的图**、
`jit::compile` 一次也没让图进 JIT。

被读的对象是 MNIST 标量段那支程序（`benchmarks/rq2/mnist/train.cml`，阶段由 `CAMEL_RQ2_STAGE=scalar` 选），
**改写后的真标量循环**：`loop` 状态 `(acc, k)` 每轮产出一个新元组，体内只有三个 f32 标量运算 + 一次 `flat[...]` 读；
对照版把累加器改成三个 `var`（`acc_sum` / `acc_max` / `acc_sumsq`），一遍 `loop` 扫完，**其余字节不动**。
两版 `features_sum` 逐位相同 `(19994.822, 210326.3, 89885.805)`。

## 1. 分配：同语义两种写法差 2.88×，慢的是"每轮一次分配"

装：**Release，rev `11a8f079c5`**，同窗口，各 5 轮。命令：

```
camel <programme> std::macro std::profile gc_stats=1 block_trace=true hints=false report=false std::fvm
```

| | 元组积算式 | 三个 `var` 累加式 |
|---|---|---|
| `features_ms` 中位（5 轮，开统计） | **8238.1** | **2865.1** |
| `features_ms`（关统计，元组式） | 7532.3 | — |
| `alloc_young_mb` | **1202.1** | **4.9** |
| 折算到每轮 | 31.36 M 轮 ⇒ **≈38 B/轮** | **≈0.16 B/轮** |
| `gc: major` | 1 | 0 |

**三个 f32 只有 12 B，却花了 ≈38 B/轮**：多出来的 26 B 是"每轮造一个新元组"的壳。**2.88× 的差、1202 MB 对 4.9 MB、
`major=1` 对 `major=0`，都指向同一件事——不是算术慢，是每轮都新造一个值。**

## 2. 两张不一样的图：`GRAPH_STATS`

| | 元组积算式 | 三个 `var` 累加式 |
|---|---|---|
| `nodes` | **908** | **898** |
| `edges` | **1038** | **1024** |
| `opers` | **425** | **418** |
| 图数 / 循环数 | 41 / 2 | 41 / 2 |

**同一件事、两张图**：同样的 41 张图、同样 2 个循环，元组式多 **+10 个节点、+7 个算子、+14 条边**。
两条写法做的是同一件算术，编译器却给出两种结构 —— 这是**缺陷**，不是风格差；修复方向是**标量元组状态不装箱**（已派）。

## 3. `jit::compile` 在这条臂上什么都没编译

**先把两件事分开**（它们此前被写成一件事，那样是错的）：
- **`std::fvm` 这条臂本来就没有 JIT**：`std::fvm` 是字节码解释器，`#jit` 在它上面即使被改写也没有可用的编译后端 ⇒ **`fvm_jit_entries=0` 本身不是缺陷**，它只是这条臂的定义；
- **要问的是**：`jit::compile` 的改写发生了（`#jit` 调用点变成 `jit:exec` 算子），那这个算子在 `std::fvm` 臂上**有没有把它指向的函数图交给 on-demand 编译**。

**改写确实发生了**（静态图，`std::macro jit::compile std::gir std::nop`）：

```
N15 [label="jit:exec", type="OPER", value_type="int"]
```
被调函数图里的算子带 `attrs="jit"`。**所以链的"进"这一半是通的**；旧装 `0fdf7459b9` 的日志里也确实出现过
`JIT executed code for graph 'sample_features' (575 bytes, pc 2657 length 38)`，说明"改写 → 执行机器码"这条路**本身存在**。

**但在这条臂上没走通**。两个探针，两枚装（旧 `f555af72e1` 与本页这枚尖上 Release）结果一致：

```
$ camel -vv --log-include JIT <probe> std::macro jit::compile std::fvm
[INFO] <JIT> Entry graph '__root__' not in JIT cache, falling back to interpreter
```

- **没有 `OnDemand: compiled & cached graph '<被 #jit 标的函数>'`**（`src/stdlib/std/fvm/fastvm.cpp:2131` 就是这条日志）；
- **没有 `JIT executed code for graph`**（同文件 2067）；
- 探针 `#jit func sq(x: int) => int { x * x }` 在 `main` 里被调 200000 次，静态图上有 `jit:exec`、日志里只有上面那一行。

⇒ **判据写成这一条**：`jit::exec` 是算子，改写对；但它在 `std::fvm` 臂上**没有**把目标图交给 on-demand 编译 ——
既没有 `compiled & cached`，也没有 `executed code`。`fvm_jit_entries=0` 是这条的**表征**，不是独立缺陷。
**C1 `7791.7` 对 C0 `7532.3` 高 3.4%**：这 3.4% 是**多走一个改写遍的代价**，收益为零。

## 4. 两条定版后才修的事

- **(F1) MNIST 四段程序在尖上过不了 `std::macro`**：`benchmarks/rq2/mnist/train.cml` 与 `train_gpu.cml` 都停在
  ```
  error[RuntimeDiag::PassEffectContainment]: Pass 'std::macro' returned a program whose call site reaches past the type it declares:
    node 14 of graph 'train_loop' (a call of 'prelude…')      # :mark/map_arr
  ```
  ⇒ **图 10 的数只能来自旧树**（本页引的那批即如此）；**定版后修**。尖上能跑的是 `benchmarks/rq2/four_stage.cml`
  （`std::macro std::fvm` exit 0，`train steps=200 loss_first=1.2039867487 loss_last=0.2999096285`），C2 那一档改读它。
- **(F2) `jit::compile` 不再改写 `sync` 被调者**：尖上 `git grep -n sync -- src/stdlib/jit/src/compile_pass.cpp src/stdlib/jit/src/jit_exec.h` 零命中（旧装上是 2 处）⇒ **定版后修**。

## 5. 两处要一起说的事

- **`#jit` 的 `TagHasNoReader` 是两件事叠加**：默认管线里不含 `jit::compile`（`tags.h:308` 的 `read_by` 读不到读者），
  以及"遍与 VM JIT 项之间没有通路"——上一节那条（`jit:exec` 没有 `compiled & cached`）。两件都在，告警才会在 plain `std::fvm` 下出现；
  **只加 `jit::compile` 到管线只解决前一件**，后一件仍在，C1 因此没有收益。
- **最自然的写法会掉进性能悬崖**：`xs[sample, j]` 这种两下标读在 open-rank 上退化成"每次先取整行"，
  40 000 个样本要 **>20 分钟**；换成先 `reshape<[-1]>` 的扁平视图 `flat[sample * features + j]` 是 **7.5 s**。
  同一段算术，写法不同差三个数量级 —— 这段读数本身可以用来说明"形状信息不足会把逐值访问变成逐行访问"。

## 6. 它不说的事

- **不说 C1 变快**：C1 比 C0 高 3.4%，这一段只是把"为什么"说清楚。
- **不说 `var` 式是推荐写法**：它只说明"元组的壳"值多少（2.88×、1202 MB 对 4.9 MB）；真正该修的是编译器不让元组状态装箱。
- **不说分配是全部原因**：`var` 式仍有 2865 ms，那部分与分配无关（是逐值循环本身），本页没拆。

## 7. 复跑

```
# 分配与图
camel <programme> std::macro std::profile gc_stats=1 block_trace=true hints=false report=false std::fvm
camel <programme> std::macro std::stats std::nop
# JIT 证据
camel -vv --log-include JIT <programme> std::macro jit::compile std::fvm
```

`<programme>` 是 `CAMEL_RQ2_STAGE=scalar` 那一阶段要跑的程序；两版的差别只在 `sample_features` 的函数体，
其余（数据路径、`add_features`、`section_scalar`）逐字节相同。
