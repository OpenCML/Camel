# RQ3-L6：三支案例程序的梯度误差在尖上重跑；残差字节**本版不引**（判词见 §3）

**哪几个数可引（先给结论）**

| 格子 | 可引？ | 数 |
|---|---|---|
| 梯度对中心差分 | **可引** | 最大相对 **3.10e-09**（`rnn_varlen`，三支里最大） |
| 梯度对 JAX | **可引** | 最大相对 **2.50e-14**（同上） |
| 残差块数 | **可引** | **5 块/轮**（44 → 194，n 10 → 40） |
| 残差字节 | **不可引** | 尖上被转置族拒（判词原文见 §3.1）；旧树的 1040→3344 B / 256 B/轮 本版不引 |

**先说四条限制**

1. **量具与三支程序**：`READINGS-LIST` 的 RQ3-L6 条目写的是「the three case programs on the tip ... with check.py」，即 `benchmarks/rq3/autodiff/check.py` 与它点名的三支 `rnn_varlen`、`adaptive_ode`、`early_stop_train`。本页按这条做。派工里另外点名的三支（`lib-compare/redo/{batch_vmap,big_grad_n64,big_grad_n256}.cml`）是**另一批程序**，读数附在 §4，不是这条条目。
2. **Camel 侧全在构建机上跑；JAX 侧在工作站算**：构建机（`tangshan88`）没有 jax（`python3 -c "import jax"` → `ModuleNotFoundError: No module named 'jax'`，numpy 也只有 anaconda 的 2.1.3），所以参考侧在工作站的 `jax 0.12.1`（Python 3.12）上算。**Camel 一次都没在工作站跑**；工作站只做了参考侧的十来秒 CPU 计算。本页不报计时。
3. **判据是量具自己的**：`check.py` 的容差 `ABS_TOL=1e-6`、`REL_TOL=1e-5`（`benchmarks/rq3/autodiff/check.py:37-38`）；本页每个格子都由 `check.py` 自己的 `parse_check`/`compare`/`jax_readings`/`jax_rnn_residual` 算出来，只是 `jax` 与 `camel` 分在两个进程、两台机器上。**量具最后两步在本版跑不完，原因是 `refusals/` 目录不存在**（尖上只有 `known_defects/` 与 `probes/`，`git ls-files benchmarks/rq3/autodiff` 零命中 `refusals/`），`os.listdir` 抛 `FileNotFoundError`——**这是目录不存在，不是读数失败**；本页因此调用它的函数，不改量具。
4. **负载**：跑前后 `31.33 37.58 41.10` / `41.07 39.49 41.70`，两趟都 `> 8` —— 非安静宿主。本页只有数值与计数，没有计时，但仍按 `prelim-not-quiet` 记。

## 1. 身份

| 项 | 值 |
|---|---|
| 树 | `D:\Projects\Camel-wt\cond-262`，分支 `lane/d1204-208-numeric-readings`，尖 `8b789112d87ad5044436d91567f8df5ff3746b07`（工作区干净） |
| 构建机 | `tangshan88`（`/home/zjwei/camel-work/cond-262/out/latest`） |
| 二进制 | `bin/camel`，sha256 前 16 `828c49a93337a68c`，`build-info.json`：`"config": "Release"`、`revision 8b789112d8…`、`dirty: false`、`builtAt 2026-12-04T07:26:08Z`（本地 `2026-12-04T15:26:07+08:00`） |
| 构建 | `camel-remote.ps1 -Plan test/plans/smoke/core.plan.toml -Tier fast -Build release -Jobs 2`：`[SUMMARY] total: 3, pass: 3, fail: 0`（外层 exit 1 只因 `check-doc-links`，见 §5） |
| 参考侧 | 工作站 `jax 0.12.1`、`jax.devices()[0] = cpu:0`、`jax.default_backend() = cpu` |
| 原始输出 | `l6-run-capture.txt`（构建机 stdout/stderr 逐字）；算好的数在 `l6-numeric.json` |

## 2. 梯度误差：三个案例程序 × 两个后端

`std::fvm` 与 `std::nvm` **两列逐位相同**（同一个 `LIB` 行、同一个 `FD` 行、同一个 `EFFECT`），下表只列一次。相对误差取逐元素最大 `|a-b|/|b|`、绝对误差取最大 `|a-b|`（`check.py` 的 `compare`，`b` 是参考侧）。

| 程序 | 梯度项数 | 对中心差分 `FD`（最大相对 / 最大绝对） | 对 JAX eager | 对 JAX `lax.scan`（`jax.jit`） | 引擎侧对库侧 | 值对 JAX |
|---|---|---|---|---|---|---|
| `rnn_varlen` | 18 | **3.10e-09** / 1.51e-10 | **2.50e-14** / 8.88e-16 | 1.06e-14 | 0（逐位同） | 6.7e-16 |
| `adaptive_ode` | 3 | 4.42e-10 / 1.31e-09 | 5.29e-16 / 8.88e-16 | 1.41e-15 | 1.23e-15 | 0（逐位同） |
| `early_stop_train` | 3 | 1.46e-09 / 4.95e-10 | 1.47e-15 / 5.00e-16 | 1.47e-15 | 0（逐位同） | 1.4e-17 |

- 全部格子 `ok`（`check.py` 的容差下无一条越界）；`EFFECT library_writes=1 engine_writes=1`，六格相同。
- **论文里的两个数对上了**：对中心差分 **3.1e-9**、对 JAX **2.5e-14**（都出自 `rnn_varlen`，是三个程序里最大的那一个）。这两个数在旧读数里来自 `rq3-autodiff`，本轮在 12-04 尖上重跑，逐位复现。
- `jax.raw` 侧自校：eager 对 `lax.scan` 的最大相对误差 3.56e-14（`rnn_varlen`）、1.94e-15（`adaptive_ode`）、0（`early_stop_train`）——参考侧两条路自己也对得上，所以上面的 2.5e-14 不是拿一条错参考比出来的。

## 3. 每轮残差字节：**本版不引**（两条路都不成立，判词如下；已裁定）

### 3.1 论文那条腿（`res_p3_r{3,6,9,12}.cml`，尖上被拒）

`res_p3_r3.cml` 在尖上 `exit=1`，stdout 空，stderr 原文：

```
error[RuntimeDiag::RuntimeError]: An error has occurred: transforms: transpose has no transpose for this function: a step of `split_of_jvp_of_p3__first_with_as_param_backward` (node 7, operator `:op/access`) is one the transpose family `rulesets.transpose` cannot turn around: the value it answers has no cotangent space, and the family holds no rule for the step.
    --> /home/zjwei/camel-work/cond-262/out/latest/stdlib/vjp.cml:205:19
     |
 205 |     let forward = split_transpose(jvp(first_with_as_param(f)))
     |                   ^^^^^^^^^^^^^^^
```

`r6`、`r9`、`r12` **同一句、同一行、逐字相同**（四支只差 `w[0]` 常量）。前向对照 `resfwd_p3_r12.cml` 正常：`RES rounds=12 fval=1.308121973e+04`。

**为什么现在才拒**：这条读数原来的树是 `da7c07491f8a`（`lib-compare-residual-redo-rev.meta.json` 的 `2. 读数身份`），它是尖的祖先；从它到尖，`with_grad` 的组合被 `d25d4ab3c2 feat(transforms): stage library pullbacks with per-call residuals` 换过：

- 旧（`da7c07491f8a:src/stdlib/vjp.cml`）：`let forward = split(jvp(first_with_as_param(f)))` … `transpose(lin)(seed_of(value))`
- 尖（`HEAD:src/stdlib/vjp.cml:205`）：`let forward = split_transpose(jvp(first_with_as_param(f)))`

新组合在 `split_transpose` 里就要给 split 反向半的每一步一个转置规则；`p3` 的循环里 `w[0]`、`w[1]` 的取值（`:op/access`）答出来的值没有余切空间，`rulesets.transpose` 没有这一步的规则 ⇒ 拒。**这是量具被拒，不是数变了**：所以 1040/1808/2576/3344 B、256 B/轮 这一组在尖上取不到，也没法用旧数顶替。

### 3.2 另一条路（`rnn_residual.cml`，能跑，但字节腿打出负数）

`benchmarks/rq3/autodiff/rnn_residual.cml`（check.py 的残差腿）在尖上 `exit=0`，逐字输出：

```
RESIDUAL n=10 live_blocks=44 bytes=-25573376
RESIDUAL pullback_read value=-9.083038976388512e-05 cotangent_wo0=-7.733194694225559e-05
RESIDUAL forward_only live_blocks=-9 bytes=-28800000
RESIDUAL n=40 live_blocks=194 bytes=-25496576
RESIDUAL pullback_read value=0.002641421431880728 cotangent_wo0=0.0020687530978793917
RESIDUAL forward_only live_blocks=-9 bytes=-28800000
```

- **块数腿可引**：44 → 194，`n` 从 10 到 40（+30 轮）涨 150 块 ⇒ **5 块/轮**。
- **字节腿不可引，原因写清**：`bytes` 是两次 `std::mem::blocks()` 的差（程序里 `kept.bytes - base.bytes`），尖上打出**负数**（-25 573 376 / -25 496 576），控制组也是 `live_blocks=-9 bytes=-28 800 000`。负数的来源是**基线取在 `churn(30)` 那 30 个 400000 元临时量还没还给分配器的时候**：`base` 记下的是"含那批垃圾"的存活字节，`kept` 记下的是"垃圾已经回收之后"的，两者相减得到的**主要是回收量**，不是残差量。**所以这一腿不能报字节数，只能报块数**（块数腿同样被 churn 影响——控制组是负 9 块而不是 0，就是同一个口径问题的痕迹；但它与轮数严格线性，所以 5 块/轮 可引）。
- 参考侧（`jax.vjp` 的 pullback 叶子）能算：`n=10` → `leaves=34`、`bytes=44624`、**只算前向做出来的** `leaves_made=32`、`bytes_made=11344`；`n=40` → `leaves=124`、`bytes=75584`、`leaves_made=122`、`bytes_made=42304`。两点差分：+30 轮涨 90 个叶子、30 960 B ≈ **1032 B/轮**（f64 的 64 维隐状态 512 B/轮的两倍，叶子口径与 Camel 的块口径不是一把尺，见 §3.3）。

### 3.3 判词（已裁定：**本版不引残差字节**）

**旧树 `da7c07491f8a` 上这一组是 1040/1808/2576/3344 B、256 B/轮（块 6/9/12/15，前向对照四个轮数全 0；见 `lib-compare-residual-redo-rev.meta.json` 的 `ladder_profile`）；尖上该路线被转置族拒绝（判词原文见 §3.1），本版不引这两个数。** 两条"修法"都不在今晚做：

1. 让 `split_transpose` 的转置族补上 `p3` 里 `:op/access` 这一步的规则（`src/stdlib/rulesets/transpose` 或 `vjp.cml` 的组合方式）——**属语义/库改动，定版后按缺陷立卡**；
2. 把 `res_p3_r*.cml` 改回 `split(jvp(...))` + `transpose(lin)` 的旧写法——**那是改量具程序，改完数就与 `da7c07491f8a` 那份不同源**，不能与论文旧数并列，所以不做。

`rnn_residual.cml` 的字节腿同样需要人看：`std::mem::blocks()` 的差在这里不成立（负数 + 控制组负数，机制见 §3.2），要么量具改成按块大小类取样（`block_trace=true` 的 `blocks-at-peak`），要么把 `churn` 的回收排除在取样之外。

## 4. 派工点名的三支（另一批程序，附读数，不成页）

`benchmarks/cc/readings/lib-compare/redo/` 下三支，构建机同一安装 `828c49a93337a68c`，`std::nvm`：

| 程序 | 输出原文 | 参考 / 用法 |
|---|---|---|
| `batch_vmap.cml` | `CONSISTENCY max_abs_diff=0.000000000e+00`；`CONSISTENCY batch_sum=4.178604736e+02 loop_sum=4.178605652e+02` | 两条腿的和差 9.2e-5，而逐元素最大差印的是 0：两行不是同一把尺（和是 f32 累加顺序，元素差是同一位置的逐位比较），报数时别把「max_abs_diff=0」当成「两条腿相等」 |
| `big_grad_n64.cml` | `BIG n=64 fval=0.25 gsum=32.000004` | JAX（`jax_grad_ref.py 64`）：`fval=0.25`、`gsum_w1=32.000003814697266` ⇒ 差 1.9e-07（f32 打印位数与真值差） |
| `big_grad_n256.cml` | `BIG n=256 fval=0.25 gsum=32.000004` | JAX（`jax_grad_ref.py 256`）：同上，`gsum_w1=32.000003814697266` ⇒ 差 1.9e-07 |

两支 `big_grad` 的数与 `n` 无关是**结构使然**：权重取 `1/64`、`1/n`，输入 0.5，所以 `x @ w1` 与 `h1 @ w2` 都恒为 0.5，`fval = mean((0.5-0)^2 over 32×10) = 0.25`，`gsum` 也与 `n` 无关。这不是两支程序跑成同一支。

## 5. 复现

```
# 构建（构建机）
pwsh -NoProfile -File internal/tools/camel-remote.ps1 -Path <树> -Plan test/plans/smoke/core.plan.toml -Tier fast -Build release -Jobs 2 -NoGpuWatch
# Camel 侧（构建机，安装 /home/zjwei/camel-work/cond-262/out/latest）
cd benchmarks/rq3/autodiff
camel rnn_varlen.cml std::fvm --arg mode=0 --arg reps=0        # 同样跑 std::nvm，两列逐位相同
camel adaptive_ode.cml std::fvm --arg mode=0 --arg reps=0
camel early_stop_train.cml std::fvm --arg mode=0 --arg reps=0
camel rnn_residual.cml std::fvm --arg n=10                     # 与 --arg n=40
camel <树>/internal/reports/cc-prelim/lib-compare/redo/res_p3_r3.cml std::fvm   # 拒
# 参考侧（有 jax 的机器）
python3 -c "import sys; sys.path.insert(0,'benchmarks/rq3/autodiff'); import check; print(check.jax_readings('rnn_varlen'))"
python3 -c "import sys; sys.path.insert(0,'benchmarks/rq3/autodiff'); import check; print(check.jax_rnn_residual(40))"
python3 benchmarks/cc/paper-data/… # 不适用；大 MLP 那支的参考是 internal/reports/cc-prelim/lib-compare/redo/jax_grad_ref.py 64|256
```

`check-doc-links` 那一步在本次远程运行里仍是 `exit 1`，4 条引用都不在本页涉及的文件里（`benchmarks/cc/paper-data/count-library-lines.mjs:9`、`test/plans/feat/linear/var_reference.plan.toml:2483,2485,2487`），是尖上的既有红。

## 6. 文件

| 文件 | 内容 |
|---|---|
| `l6-run-capture.txt` | 构建机上 6 次 Camel 运行的逐字 stdout/stderr（含 `HOST=`、`TIP=`、`CAMSHA=`、`LOAD_*` 行） |
| `l6-numeric.json` | `check.py` 自己的函数算出的六个格子（`lib_vs_fd`、`lib_vs_jax_eager`、`lib_vs_jax_scan`、`engine_vs_lib`、`jax_eager_vs_scan`、`value_vs_jax`）+ `jax_rnn_residual(10/40)` |
| `rq3-l6-numeric.meta.json` | 本页的元数据（身份、口径、判词、限制） |

**与别的页的关系**：`readings-1204/rq3-l6-probes/` 量的是「库侧与引擎侧在同一个程序上答不答同一个数」（同/拒/错），本页量的是「与参考（中心差分、JAX）的误差」与残差占用；两条不是同一条读数（`rq3-l6-probes/README.cn.md` 的第 4 条限制也这么写）。