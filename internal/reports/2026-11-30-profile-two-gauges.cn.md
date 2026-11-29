# 两个量具：`phases` 三列与算子表六列，什么时候给同一个答案

**抬头。** 读数取在尖 **`09d981484a`**（读时 `origin/integration = 61f5dcf2c1`，`887ea7f867` 已在内；此后 integration 又进了 8 笔，
其中 `src/kernel/runtime/draft.cpp`、`draft_session.cpp` 有改动 ⇒ **这组读数属于 `09d981484a`，不跨尖比**）。工作站 `npm run build` 建的树，
`builtAt 2026-11-30T05:12:25+08:00`。**本机 CPU load 24% → 40%**（Windows `LoadPercentage`，**不是 1 分钟的 load**；**秒数只报不判**，
这里也没有 `[load] WARNING` 那套闸门口径）。`git status --porcelain` 空。
**这一尖上 `phases` 仍是三列**（`src/kernel/profile/profile.cpp:1217`「spans, total, first」），`fix/phases-mean-column @ 48f991f564`
**未落地**；所以本文读的是**现在的形态**，不是加列之后的形态。

**口径。** 这一页**不是论文读数**，是**两个量具的对照**（差异属测量口径，不是性能结论）。论文的 `P1` 一律取 `phases`
新加的 `mean after the first` 列；`spans = 1` 的格**照算子表写 `-`**——本文第四节说"它等于首调"是**解释这一格为什么不能当平均**，
**不是该印在论文里的值**。页末"归类不动，读法才动"正是这层意思：加列之后读法统一了，量具仍只有一个进论文，另一个留作读数记录。

## 一、两个量具各是什么，各自回答什么问题

| | 出在哪 | 列 | 回答的问题 |
|---|---|---|---|
| `phases` 段 | `profile.cpp:1217` | `spans` / `total` / `first`（三列） | 一段**不是算子调用**的运行时工作（`exec:plan`、`fvm:bytecode`）**一共**花了多少、**第一次**多少 |
| 算子表 | `profile.cpp:1187` | `calls` / `total` / `first call` / **`mean after the first`** / 占比 / 分配（六列） | 每个**算子**被调用几次、总和、首调、以及**首次之后的平均** |

两张表**不是同一个量具**：`c054b0f098` 把 `exec:plan`/`fvm:bytecode` 从算子表搬进 `phases`，理由是它们留在算子表里会让"行 + 分组 ≠
算子执行数"；搬走后，**这两行在算子表里不存在**（这一尖上）⇒ 想在算子表里找"字节码编译一行"的读者会找不到，
只能去 `phases` 读 `spans/total/first`，再自己换算。

## 二、三组原文（每程序 3 次，取 run1；括号里是另两次）

```
fib_recursive（test/cases/perf/fib_recursive.cml）
  phases   exec:plan        3      64.1 µs     43.9 µs      (62.8/42.7, 65.5/45.5)
  phases   fvm:bytecode     1     138.8 µs    138.8 µs      (134.8, 147.3)
  operators :io/println     2      35.1 µs     19.4 µs     15.7 µs
  operators :str/format     2      18.7 µs      4.6 µs     14.1 µs

graph_space_grad（test/cases/feat/mm/gc/graph_space_grad.cml）
  phases   exec:plan    12007     113.47 ms     53.5 µs     (108.18/56.0, 108.21/63.8)
  phases   fvm:bytecode  4001     549.62 ms    228.3 µs     (487.48/217.3, 500.10/228.7)
  operators autodiff:grad 4000       1.25 s    245.9 µs    312.8 µs

gc_soak（test/cases/feat/mm/gc/gc_soak.cml --arg rows=20000 --arg reps=200000）
  phases   exec:plan       13     178.4 µs     55.9 µs      (174.7/55.1, 169.6/51.8)
  phases   fvm:bytecode     1     366.5 µs    366.5 µs      (361.0, 353.9)
  operators :op/add_s 29000145       2.66 s      2.5 µs     91 ns
  operators :struct/range 200002  145.61 ms     88.8 µs    727 ns
```

命令一律 `camel <case> 'std::profile top=0 hints=false' std::fvm`（`gc_soak` 先给两个 `--arg`）。挑这三个程序是为了盖住两种形态：
`fib_recursive` 的 spans 极小、首调占大头；`graph_space_grad` 有 4000 个运行时版本、spans 上万；`gc_soak` 是同一版本复用的中间态。

## 三、一致性表：`total/spans` 与 `mean after the first` 不是一回事

| 行（程序） | spans | `total/spans`（三列能推的） | `mean after the first`（算子表那列） | 差 |
|---|---|---|---|---|
| `exec:plan`（fib） | 3 | 21.4 µs | **10.1 µs** | **2.1×**（三跑 2.12 / 2.08 / 2.18） |
| `exec:plan`（gc_soak） | 13 | 13.7 µs | **10.2 µs** | **1.34×**（1.34 / 1.35 / 1.33） |
| `exec:plan`（graph_space_grad） | 12007 | 9.45 µs | 9.44 µs | **1.00×**（≤0.6%） |
| `fvm:bytecode`（graph_space_grad） | 4001 | 137.4 µs | 137.4 µs | **1.00×** |
| `fvm:bytecode`（fib） | 1 | 138.8 µs | **`-`（未定义）** | 不可比 |
| `fvm:bytecode`（gc_soak） | 1 | 366.5 µs | **`-`（未定义）** | 不可比 |

- **spans 大时两个量给同一个答案**（12007 / 4001 那两行，≤0.6%），因为首调被上万的调用摊薄。
- **spans 小、首调贵时 `total/spans` 高估"典型代价"**（fib 2.1×、gc_soak 1.34×）——它把贵的首调摊进了平均。
- **方向会反**：算子表 `:str/format`（2 次，首调 **4.6 µs 小于**其后 **14.1 µs**）⇒ `total/spans` 的 9.35 µs **低于** 14.1 µs（**0.66×**）
  ——**首调便宜时 all-in 低估**。

## 四、`spans = 1` 那一格：看着像数，其实是首调

这一格是本文唯一要教给人的事：

- 算子表在 `calls = 1` 时把那一列打成 **`-`**（未定义），这是诚实的；
- `phases` 只给 `total` 与 `first`，读者自己除得 `total/spans`——当 `spans = 1`，**这个商就等于首调**，
  但它长得和"平均"一模一样：`fib` 的 `fvm:bytecode` **138.8 µs**、`gc_soak` 的 **366.5 µs**，都是"**唯一一次编译**"，
  **不是典型编译的代价**（在 `graph_space_grad` 上，同一行有 4001 次，换算出来 121–137 µs 才是"多次"的读法）。
- ⇒ **换算子表之后这一格要这样写才算诚实：要么打 `-`（说"未定义"），要么写"唯一一次（=首调）"**；
  写成"平均 138.8 µs / 366.5 µs"就是把首调冒充成均值。

## 收尾

**归类不动，读法才动。** 给 `phases` 加一列 `mean after the first`（`fix/phases-mean-column`）**不会改变任何一行的归类**——
`exec:plan`/`fvm:bytecode` 仍是 `phases` 的行，算子表里仍没有它们；变的只是**同一行怎么被读**：读者不必再自己去除，
也不会再把 `spans = 1` 的商当平均。本文只把两张表放在一起、把差量与差向写清，**不改哪个量具**（那是决策者的判断）。

**来源与边界。** 读数、`[provenance]`（尖 `09d981484a`、`builtAt 05:12:25`）、负载 24%→40% 都在上；命令与参数在第二节；
本页**没有跑计划、没有改代码、没有改计划**；三个程序的 3 次读数都取自同一尖、同一天线内；**秒数只报不判**，且在非净场里取。