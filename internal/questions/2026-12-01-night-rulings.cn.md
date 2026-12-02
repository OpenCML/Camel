# 2026-12-01 夜：五个等裁的口子（决策者离线，我按默认继续）

写这页的原因：通道 64 分钟没有连上（可能掉线或重启）。按规矩我不等——**每个口子都写了问句、让它成为问题的读数、我的默认做法**；他回来只需对"要我改的"说一句，我按默认已经开工的那部分只回退依赖那一层。

---

## ① `#7` fold 的 O(N²) 修法要不要提到 12-03 冻结前？

**问句**：要不要我在冻结前开一枝，做"一轮 fold 内缓存 `is_written_slot` 的答案"？

**让它成为问题的读数**（构建机，标"不可比、只作相对形状"，树 `2571f508f1`）：
- `pass opt::fold`：**397.45 ms（N=1001）→ 204.94 s（N=20001）**，规模只 ×19.96。
- `graph:is_written_slot` 单次 **52.6 µs → 1.55 ms（×29.5）**、调用次数 ×19.97 ⇒ 单次近似线性于图规模 × N 个节点 ⇒ **O(N²)**。
- `:mark/map_arr` 占比 51.5% → 50.2%（**没升**，它是容器，行里装的就是 `is_written_slot` 的时间）。
- `graph:replace` 只占 2.6% → 3.7% ⇒ **旧口径"墙在逐次 `replace`"作废**（那是单独的微基准，不能与真实 fold 分布互引）。

**我的默认：不提**。理由：① 它是性能项不是正确性项；② `#7` 的子判据本来就是"半达"；③ 修法动的是**优化流水线的缓存失效语义**（哪个版本内答案有效、草稿改动后如何失效），属设计改动，赶工容易让"加速不低于改写前"这条判据失真；④ 冻结前还压着更硬的事。
**若你要做**：判据会写成"同一份 `opt::fold` 输出**逐字节不变** + `20001` 档 `pass opt::fold` 时间下降 ≥5× + `feat/opt` 零新红"，估 2–3 小时。

---

## ② `call` 档（`D-1201-120 ①`）的前提不成立，按"不做"收，还是你要换判据？

**问句**：这一格是记"前提驳回、无需改动"，还是把判据从"时间 2.32×"换成"diag 一行 + 逐值一致"？

**读数**：
1. 问题页那句 `graph 'one' is evaluated node by node: it has a loop` **在尖上 0 命中**；实际 `graph 'one' / 'arm' is one sequential run: runs as bytecode (it has a loop and nothing to fork)` ⇒ 它在 `50ede6dca2`（11-29）就修掉了，而问题页读数的树是 `333096c058`（在其后）⇒ **问题页读数与诊断对不上今天的树**。
2. 机制计数（host 无关）：`offered=320000 taken=0 inlined=320000`、`bytecode: calls=17`、`fork: calls=320000 taken=0` ⇒ 320000 次调用**全在镜像内**，改 `handoff.cpp:542-641` 不会有任何变化。
3. **判据 1 在构建机上量不出来**：同批 `t1 129.31 / t2 221.28 / t4 321.31 / t8 128.95 ms`（t8 比 t4 快 2.5×）、`load 14.77…27.11`、工具自报 `not comparable`。
4. **0.55× 的真构成**：`prl -t 1 / std::fvm` = **1.05–1.08×**（`T_1/T_S ≤ 1.1` 已过，每次调用只多 5–8%）；`std::fvm` 自己为"带 1 轮循环的被调图"多付 **2.7×**（128.6 vs 47.0 ms）；`prl -t 8` **0.29–0.33 s，比 `fvm -t 1`（128 ms）还慢 2.3–2.6 倍** ⇒ 症结是**执行层循环激活成本 + 8 线程争用**。

**我的默认**：记"前提驳回、无需改动"；`__g_63__` 那条闭包标"可选小清理、无窗口读数不做"；**执行层/争用两项只记录、不查**（P0 附近，冻结前两天不动）。两条臂已在 `D:\Temp\prl-arms\`（`call 臂.cml`、`call_loopfree 臂.cml`），明天窗口四腿量。

---

## ③ `CAMEL_PROFILE` 那两处 CMake 修正能不能留在枝上？

**问句**：`RelWithDebInfo` 里去掉 **`-fno-PIE`**、`-O2` 统一成 **`-O3`**，留还是撤？

**为什么它出现了**：`-fno-PIE` 让目标文件非 PIC，Linux 上链 `libcamel.so` 与 python 扩展直接 `relocation R_X86_64_32 … recompile with -fPIC` 失败 ⇒ **没有这两处就没有 profile 读数**。`-O3` 的理由一句话：profile 必须是"Release 的优化 + 符号"，否则读数不能当 Release 读数用。`internal/backlog.md:1073` 已把"构建配置缺陷（Linux）"记成"要走决策者"。

**我的默认：留在枝上、但整车不落**（`lane/prl-profile-switch @ a236cbc91a`），等你的话。证据已齐：`nm` 五根诊断名 Release **0** / profile `noteForkCall` **3**；`camel::profile::counters` **0 → 7**；`count/stat` **608（−4）→ 616（+4）**；`nm` 总行 **29,264（−6）**；构建耗时 **Release 301.11 s vs profile 297.15 s（+1.3%）**；5 个 TU × 两配置 `-Werror warnings=0`。

---

## ④ 33 条"读诊断行"的用例期望怎么改？

**问句**：这些断言改成"Release 下接受 `not recorded` 行"，还是"只在 profile 层跑"？

**读数**：`-AsMerge` = `total 5098 / pass 5046 / **fail 33** / skip 19`，**33 条全是读诊断行的用例**（`no offered= line`、`the profile names neither path`、`ENOENT … inplace_write_then_read` 等），**没有一条是语义红**——Release 现在**正确地**打"counts not recorded: … kept only by a profile build"（三条点名诊断原文都在，不是静默 0）。

**我的默认**：**不擅改期望**；这辆车**不能单独落**（落下去冻结前把 fast 层打红），要与测试面同批进出。已让车道把 33 条按"读的是什么"分类、并用**已有的 profile 构建实测代表几条**，证明"33 条红是构建配置而非语义"。

---

## ⑤ `perf-e-size` 那格：配方缺失，要不要在冻结前造？

**问句**：E 类行到底是哪个程序、尺寸轴是什么？（清单自己写着 `"status": "needs-driver"`、`gaps.mapping` 原话要求"must be confirmed by the paper side"。）

**读数**：`benchmarks/cc/paper-data/size-sweep.ps1` **不存在**；清单给的 PyTorch 命令**参数是错的**（清单写 `--model/--sizes`，`benchmarks/run.py` 实际只有 `--models`）；`benchmarks/rq1/matrix/run_cell.ps1` 的 `-Size` **只认 `bench|check`**、不能传任意 n；现成 `benchmarks/mlp/model.cml` **写死 `x[64,784]`、没有 `n` 参数** ⇒ "按 n 扫 32…2048"**在现有程序上没有入口**。

**我的默认：不硬造**——这一格记"配方缺失、待你定程序"。若要造，最小配方是**新写一个带 `n` 参数的 MLP 程序 + 一个 ~40 行的 `size-sweep.ps1`**（照 `run_cell.ps1` 的既有约定与 12 列输出，不新造口径），**计时只能在工作站窗口**；且清单自己提醒 **n=2048 单次约 900 s**，要单独占一段窗口。

---

## 附：两条已自解、不需要裁的

- **`arm_crossing.ssa` 的期望**：`ssa-lowering-hang` 落地后 `ssa_lowering` **27/27**、`arm_crossing.ssa` **PASS 29.90 ms** ⇒ 争议自解。
- **`libraries.operators` 引哪个数**：不是裁量，是方法——**引 D2（运行期算子表 own 列，456）**，不引 `OperatorGroup::create` 的 153（六条理由见报点）；规则集那几列建议先空着。
## 22:15 追加两问（都是"整绿但扣在手上"的车，一句话即可放行）

### ⑦ `jit-array-inline`：执行层（新 `OpCode::LEN`）要不要在冻结前落？
- **读数**：8 文件 `+105/−21`；**五条腿（`std::nvm`/`fvm`/`jit`/`prl`/`prl bytecode=false`）输出 26 字节完全相同**；`-AsMerge` `848/549/0`、四后端 `695/693/0/2`、**0 新红**；旧路径没删（两个开关任一关就回原操作符调用，`sort` 不动）。枝尖 `b25e0fdfa1`。
- **我扣住的原因**：今晚窗口的所有读数都取在 `db6b366e65` 那个二进制上；再落一辆动字节码的车，论文的数出自哪个二进制又变一次。
- **默认**：**冻到 12-03 20:00 之后**，作为"冻结后第一批"。要落说"落二"。
- 旁注（车道自述、未量）：性能收益是**假设不是读数**——省的是"查表 + 参数搬运 + 调用/返回"，不是算术；预期只在 `len` 密集的循环里可见；还有一处未量风险：regalloc 多认一条指令，别的形状上可能反而变慢。

### ⑧ `prl-parallel-nested-subflow`：调度语义放宽要不要在冻结前落？
- **读数**：`taskflow.cpp +12/−1`；`-AsMerge` **`695/693/0`**、`[TREE] clean`、`--citations` rc=0；枝尖 `5378bc320ec4`，`HEAD^` 就是 `db6b366e65`（换底零冲突）。**同底整层红表**（promotion 111，底就是 `db6b366e65`）：整层 4 红 / 3 条按 known 收编 / 表里剩 1 条 `transforms transpose_loop_escape.two_values_of_two_kinds.nvm`。
- **它做了什么**：把 `takeTaskGraphBudget()` 从"**由调用打开的 scope**"上摘掉 ⇒ **程序级 task graph 上限对这类 scope 不再生效**，只剩 `forkDepthCeiling_` 深度天花板。**并行度跟工作量走、不再跟机器走。**
- **我扣住的原因**：**这是调度语义的放宽**，`fail=0` 不能替代语义裁定；而论文的 `prl` 读数就建立在这套语义上。
- **默认**：**冻到 12-03 20:00 之后**。要落说"落一"。
- **我的建议**：**牌二（执行层）比牌一（调度语义）安全得多**——它输出逐字节相同、只改实现；牌一无论如何建议冻后。

**尖已前进到 `e1886afacb`**（两笔，只碰 `internal/reports/`）。两张牌要落时都需一次 **record-only 换底 + 一次重读**（`build ~30 s + plan ~17 s`），不是重做。
