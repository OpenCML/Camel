# 图 3 要的三张图与两句话（尖 `9c2d5f35a7` + F1 修复，`std::gir_regions`）

**结论先写**：三张图都取到了，`std::macro std::nop` 在这枚装上 `EXIT=0`；`!!` 降出的 `BRCH` 条件读的是**值上的错误标签**（`tag_is_error`），不是损失数值；宏之后**两个臂都已是常量**（都成了 `DATA`/`Function(graph=…)` 常量）。**但 `--trace transforms` 打出的 `TRANSPOSE` 行是 4 行，不是 0**（原文见 §4.2）——这条与派工的预期不符，照实写，判词在 §4.3。

## 0. 身份（三件套）

| 项 | 值 |
|---|---|
| 树 | `D:\Projects\Camel-wt\cond-262`，分支 `lane/d1204-208-numeric-readings` |
| 尖 | `a4cc158c02b5afa17533d6e0be71dfee5c644f91`；**基 = `9c2d5f35a7`（`origin/integration`）**，本支在它之上只有 2 个读数页提交，无源码差异 ⇒ 装的内容等于 `9c2d5f35a7` + 读数页 |
| 构建机 | `tangshan88`，`/home/zjwei/camel-work/cond-262/out/latest` |
| 装 | `bin/camel` sha256 前 16 **`3055838cbbb6`**，`camel --version` → `Camel v0.2.50 (Build 5d1b23bfdd2c_archive/bare_integration_20261128_8282_ga4cc158c02)` |
| `build-info.json` | **`"config": "Release"`**、`revision a4cc158c02b5afa17533d6e0be71dfee5c644f91`、`dirty: false`、`builtAt 2026-12-04T15:37:47+08:00` |
| 构建 | `camel-remote.ps1 -Plan test/plans/smoke/core.plan.toml -Tier fast -Build release -Jobs 2 -NoGpuWatch` → `[SUMMARY] total: 3, pass: 3, fail: 0`（外层 exit 1 只因 `check-doc-links`，尖上既有红） |
| 程序 | `benchmarks/cc/paper-data/training-residual-chain.cml`（§5.3 那支 `std::macro -> std::opt -> std::run` 的最小程序，见文件头注释） |
| 数据 | 构建机上 `benchmarks/artifacts/rq2` 原本不存在（`ls`：`No such file or directory`），用 `/opt/anaconda3/bin/python3 benchmarks/rq2/make_data.py` 生成（`[rq2] data: … (seed 20261130)`） |
| 跑通 | `std::macro std::opt std::fvm` → `EXIT=0`，stdout `TRAIN steps=50 last_loss=0.49289071912106147 w1_sum=9.881271 w2_sum=-1.6690388` |

**F1 的判据先验**（`std::macro std::nop` 应为 `EXIT=0`）：两支候选都过了——

```
$CAMEL_HOME/bin/camel benchmarks/cc/paper-data/training-residual-chain.cml std::macro std::nop   → EXIT=0（stdout/stderr 空）
$CAMEL_HOME/bin/camel benchmarks/rq2/mnist/train.cml std::macro std::nop                         → EXIT=0（stderr 一条既有 warning：The tag 'jit' is written, but none of the passes it names (jit::compile) is in the pipeline.）
```

两支都能过，取 **`training-residual-chain.cml`**：它是 §5.3 那条链本身（`loss->opt::cse->with_grad !! with_grad(loss)`），带 `!!`，且没有那条 `jit` 标签的噪声。

## 1. 图 ①：宏之前的 `main`（含 `!!` 降出的 `BRCH`）

命令 `camel benchmarks/cc/paper-data/training-residual-chain.cml std::gir_regions std::nop`，`EXIT=0`，4072 行 / 353 127 B。`train` 里的这段就是 `!!`：

```
N03D2 [label="Function(graph=loss, tupleSlots=0)", type="DATA", … value_type="<m: Net> (x: f32[...], y: f32[...]) => float pure"];
N03D3 [label="opt::cse<<m: Net> (x: f32[...], y: f32[...]) => float pure>", type="FUNC", span="29:15-29:40", srcfile="…/training-residual-chain.cml", value_type="(<m: Net> (x: f32[...], y: f32[...]) => float pure)!"];
N03D4 [label=":op/tag_is_error", type="OPER", span="29:15-29:40", srcfile="…/training-residual-chain.cml", value_type="bool"];
N03D5 [label=":op/tag_error_value", type="OPER", … value_type="<m: Net> (x: f32[...], y: f32[...]) => float pure"];
N03D6 [label="vjp::with_grad<<m: Net> (x: f32[...], y: f32[...]) => float pure>", type="FUNC", span="29:15-29:40", value_type="<__pack_0_0: Net> (__pack_0_0: f32[...], __pack_0_1: f32[...]) => (float, Net)"];
N03D7 [label=":op/enter", type="OPER", … value_type="(<__pack_0_0: Net> (…) => (float, Net))!"];
N03D8 [label=":op/enter", type="OPER", … value_type="(<__pack_0_0: Net> (…) => (float, Net))!"];
N03D9 [label="BRCH", type="BRCH", span="29:15-29:40", srcfile="…/training-residual-chain.cml", value_type="(<__pack_0_0: Net> (…) => (float, Net))!"];
N03DA [label=":op/tag_is_error", type="OPER", span="29:41-29:43", … value_type="bool"];
N03DB [label="Function(graph=loss, tupleSlots=0)", type="DATA", …];
N03DC [label="vjp::with_grad<<m: Net> (x: f32[...], y: f32[...]) => float pure>", type="FUNC", span="29:44-29:59", …];
N03DD [label=":op/tag_error_value", type="OPER", span="29:41-29:43", …];
```

边（`[NORM 端口|槽]` 原文）：

```
N03D2 -> N03D3 [0|0]   N03D3 -> N03D4 [0|0]        // tag_is_error 读 cse 链的结果
N03D3 -> N03D5 [1|0]                                // 错误臂里取回 payload（就是 loss 函数值）
N03CE -> N03D6 [0|0]   N03D5 -> N03D6 [0|0]        // 在 payload 上建梯度
N03D6 -> N03D7 [0|0]   N03D3 -> N03D8 [2|0]        // 两个臂都过 :op/enter
N03D4 -> N03D9 [0|0]                                // 选择子 = tag_is_error 的 bool
N03D8 -> N03D9 [0|1]   N03D7 -> N03D9 [0|2]        // 臂 1 取原值 / 臂 2 取重建的梯度
```

**一个 `!!` 降成两个嵌套 `BRCH`**：`N03D9` 先试 `loss->opt::cse`（`N03D3`），失败就在错误 payload 上建 `with_grad`（`N03D6`）；`N03DE` 再试 `N03D9` 的结果（`N03DA` 读它），失败就落到 `with_grad(loss)`（`N03DC` ← `N03DB`）。所以画图 3 时，"`!!` 对应的那个 `BRCH`" 要按 `N03D9` 画，并注明它后面还套着一个（`N03DE`）。

## 2. 图 ②：宏之后的 `main`，与 `step` 常量自己的图

命令 `camel … std::macro std::gir_regions std::nop`，`EXIT=0`，2579 行 / 199 612 B，740 个节点。逐图列名字与角色：

| 图名（`label=`） | 角色 |
|---|---|
| `main` | 程序入口（`__root__` 调它），创建 `Net`、加载 6 个 `.npy`、调 `train` |
| `train` | `step` 的宿主：`let step = … !! …` 与 `loop while l > 0.05 && i < 50` 都在这一张里 |
| `loss` | `softmax_cross_entropy(mlp(x), int(y))`，被 `opt::cse` 与 `with_grad` 各引用一次 |
| `__g_753__` | **`step` 常量自己的图**（没有名字，只有匿名 id）：`w: Net`、`xs_0`、`xs_1` → 调捕获的 `forward`（`N1B CALL`）→ 取第 0/1 分量（`N1D`/`N1F` `:op/access`）→ `vjp::seed_of<float>`（`N20`）→ 再调一次（`N21`）→ 取回 `Net`（`N23`）→ `:op/fill` 成 `(float, Net)`（`N25`）。即 `vjp.cml:205-209` 那个 `with_grad` 包裹体 |
| `vjp::seed_of<float>`（`__g_753__` 里嵌套） | 种子图：`value` → 常量 `1.0`（`N16 [label="1.0", type="DATA", span="129:22-129:25"]`） |
| `split_of_jvp_of_loss__first_with_as_param_forward` | **前向半**（`loss` 的 jvp 前半，`forward` 捕获的就是它），父级 `train` |
| `split_of_jvp_of_mlp_backward` | `mlp` 的**反向半**（尚未转置），嵌套在前向半里 |
| `transpose_of_split_of_jvp_of_loss__first_with_as_param_backward` | **转置图**（`loss` 反向半的转置），`train` 下 |
| `transpose_of_split_of_jvp_of_mlp_backward` | **转置图**（`mlp` 反向半的转置），`train` 下 |
| `arm 1` / `arm 0`（`train` 下） | `!!` 两个臂的节点区 |

**关键事实：宏之后两臂都已是常量**（这就是 (b) 的答案，见 §5）。`train` 里原来喂 `BRCH` 的三个输入全换成了 `DATA`：

```
N0290 [label="<m: Net> (x: f32[...], y: f32[...]) => float pure", type="DATA", value_type="(<m: Net> (x: f32[...], y: f32[...]) => float pure)!"];
N0291 [label="Function(graph=__g_753__, tupleSlots=1)", type="DATA", value_type="<__pack_0_0: Net> (__pack_0_0: f32[...], __pack_0_1: f32[...]) => (float, Net)"];
N0292 [label="Function(graph=__g_753__, tupleSlots=1)", type="DATA", …];

N0290 -> N0273 [0|0]    // 选择子 tag_is_error 读的是常量函数值
N0290 -> N0274 [1|0]    N0292 -> N0275 [0|0]    N0290 -> N0276 [2|0]
N0273 -> N0277 [0|0]    N0276 -> N0277 [0|1]    N0275 -> N0277 [0|2]   // BRCH ①
N0277 -> N0278 [0|0]    N0277 -> N027A [1|0]
N0278 -> N027B [0|0]    N0291 -> N027B [0|1]    N027A -> N027B [0|2]   // BRCH ②
N027B -> N0284 [0|0]    // 循环体里的 CALL 直接吃这个 BRCH
```

**两臂是同一张图的两次实例**：`N0291`/`N0292` 都指 `Function(graph=__g_753__)` —— 宏把两个 `with_grad` 都真的建了出来，且都落到了同一个 `step` 图（宏评估的结果就是这一张），所以**两个臂在结构上相等**。这也解释了为什么后面 `--trace transforms` 打 4 行：每个臂各 staged 一遍（见 §4）。

## 3. 图 ③：`std::opt` 之后，`step` 内联进循环体

命令 `camel … std::macro std::opt std::gir_regions std::nop`，`EXIT=0`，17 820 行 / 770 638 B，818 个节点（宏之后是 740）。结构变化：

```
subgraph cluster_F00_r1 { label="inlined main$lift0";         // main 被内联进 $lift0
subgraph cluster_F00_r2 { label="inlined train";              // train 被内联
subgraph cluster_F00_r10 { label="loop body";                 // 循环体
subgraph cluster_F00_r11 { label="inlined __g_753__$closure0"; // step 的图被内联进循环体
        N49 [label="0", type="DATA", span="206:8-206:53", srcfile="…/out/latest/stdlib/vjp.cml", value_type="int"];
```

- 顶层还剩三张 staged 图 `__g_682__` / `__g_681__` / `__g_680__`（各 8–9 个节点，都带 `arm 0`/`arm 1` 区），是宏留下的两个臂的残余；
- `main`/`train` 的名字都变成 `inlined …`，`step`（`__g_753__`）不再作为被引用的函数常量存在：整份文件里 `Function(graph=` **0 次**（宏之后是 4 次，全是 `__g_753__`/`loss`）；
- 循环体里能直接看到 `nn:sgd`（`N3B`，`span="32:9-32:12"`）、`:op/access`、`:op/add_l`、`LOOP while`（`N3F`）——梯度计算已经在循环体里，不再是一次 `CALL`。

## 4. 与 `--trace transforms` 的对照

### 4.1 命令与结果

```
camel benchmarks/cc/paper-data/training-residual-chain.cml std::macro std::opt std::fvm --trace transforms
EXIT=0    stdout: TRAIN steps=50 last_loss=0.49289071912106147 w1_sum=9.881271 w2_sum=-1.6690388
stderr: 7984 B，4 行 TRANSPOSE
```

### 4.2 四行 `TRANSPOSE` 原文（stderr 第 20、27、48、55 行）

```
TRANSPOSE function=split_of_jvp_of_loss__first_with_as_param_backward graph=809 type=(float) => (Net, f32[...], f32[...]) nodes=18 arms=0 rhs=dtod_t,sum_stated_t,mul_stated_t
TRANSPOSE function=split_of_jvp_of_mlp_backward graph=847 type=(f32[...]) => (f32[...], Net) nodes=63 arms=0 rhs=add_stated_t,matmul_stated_t,mul_stated_t
TRANSPOSE function=split_of_jvp_of_loss__first_with_as_param_backward graph=882 type=(float) => (Net, f32[...], f32[...]) nodes=18 arms=0 rhs=dtod_t,sum_stated_t,mul_stated_t
TRANSPOSE function=split_of_jvp_of_mlp_backward graph=884 type=(f32[...]) => (f32[...], Net) nodes=63 arms=0 rhs=add_stated_t,matmul_stated_t,mul_stated_t
```

两两同形、只差 `graph=`：`809`/`882` 是两次 `loss` 反向半的转置（`nodes=18`），`847`/`884` 是两次 `mlp` 反向半的转置（`nodes=63`）。每次转置前还有 6 行 `LAW_APPLIED {"transform":"transpose",…}` 记下用了哪条规则（`dtod_t`/`sum_stated_t`/`mul_stated_t`，以及 `add_stated_t`/`matmul_stated_t`/`mul_stated_t`），即 `rhs=` 那一列。

### 4.3 判词：4 ≠ 0，且这 4 行都不是"运行期"的

- **4 行的来处**：`!!` 两个臂各 staged 一次 `with_grad`，每次都要转置两张图（`loss` 的反向半、`mlp` 的反向半）⇒ 2 臂 × 2 图 = 4 行。与 §2 的图结构一一对上：`train` 下确实各存在一份 `transpose_of_split_of_jvp_of_loss__first_with_as_param_backward` 与 `transpose_of_split_of_jvp_of_mlp_backward`（每臂一份，共 4 张）。
- **它们发生在宏求值那一刻，不是循环里**：4 行都在 `REINTERP split function=jvp_of_… forward=… backward=…` 之后、程序第一次打印之前打出；`stdout` 里除了那行 `TRAIN …` 没有任何别的输出，stderr 的 `LAW_APPLIED`/`TRANSPOSE` 全是 staging 记录。**所以"运行期 0 次转置"这个意思成立，但"trace 里 0 行 TRANSPOSE"不成立** —— 要证明"运行期不转置"，得看的是这 4 行都落在 staging 段（宏求值 + `split`/`transpose` 阶段），而不是数总行数。
- **更该被记下的是另一件事**：`!!` 的**弃用臂也被完整 staged 了**（4 行里有一半属于 `with_grad(loss)` 这一臂）。若 `std::opt` 之后弃用臂被 DCE，那 2 行本可以没有；现在 `__g_682__/__g_681__/__g_680__` 三张残余图也说明它们没被删净。这条按"读数"记，不改宏。

## 5. 另附两句（带证据）

### (a) `!!` 降成的 `BRCH` 条件读的是什么——是"链的结果是不是错误值"吗？

**读的是"值上的错误标签"，不是数值结果，也不是"这次求值失败"。** 节点与边（图 ①）：

- `N03D3` 是 `opt::cse<loss>` 这个 **FUNC**，类型 `(<m: Net> (x: f32[...], y: f32[...]) => float pure)!` —— 一个**带错误标签的函数值**（`T!`），不是损失数；
- `N03D3 -> N03D4 [NORM 0|0]` 喂给 `N03D4 :op/tag_is_error`（`value_type="bool"`）；
- `N03D4 -> N03D9 [NORM 0|0]` 就是 `BRCH` 的选择子。

算子实现（`src/stdlib/std/builtin/operators/tagged.cpp:61-63`）：

```cpp
slot_t __is_error__(ArgsView &with, ArgsView &norm, Context &ctx) {
    return toSlot<Bool>(isErrorValue(norm.slot(0)));
}
```

即 `tag_is_error` **只读第 0 个值的 tag**（`isErrorValue`），答一个 `bool`；不读 payload、不比较数值。图模型文档同口径（`docs/design/graph-model/README.cn.md:701`）："`a ?? b`、`a !! b`、`x -> f` | 以标记为选择子的分支：`OPER :op/tag_is_null`（或 `tag_is_error`）→ `BRCH`；臂 0 是替代，臂 1 取出原值"。

**所以"链的结果是不是错误值"这句话要改成**："`!!` 先问'macro 求值这一串得到的那个值，它的 tag 是不是 error'；是则走替代臂，否则走原值臂。" 宏之后这条问句的问对象已经是**常量**（`N0290`，见 §2），也就是一个编译期就答得出的问题。

### (b) 宏之后 `BRCH` 两臂是不是都已是常量

**是，两臂与选择子都是常量**，逐臂贴原文（图 ②）：

| 位置 | 原文 | 说明 |
|---|---|---|
| 选择子输入 | `N0290 [label="<m: Net> (x: f32[...], y: f32[...]) => float pure", type="DATA", value_type="(… )!"]` | 常量：被求值的 `loss` 函数值，带 `!` 标签 |
| 臂 1（`0|1`） | `N0276 [:op/enter]` ← `N0290 -> N0276 [2|0]` | 常量（同一个 `N0290`） |
| 臂 2（`0|2`） | `N0275 [:op/enter]` ← `N0292 [label="Function(graph=__g_753__, tupleSlots=1)", type="DATA"]` | 常量：函数常量，指 `step` 图 `__g_753__` |
| 第二个 `BRCH` 的臂 | `N027B [0|1]` ← `N0291 Function(graph=__g_753__)`，另一臂 `N027A [:op/tag_error_value]` ← `N0277` | 同样都是常量/常量派生的纯算子 |

**两臂都成了常量，但 `BRCH` 没被折掉**：`N0277`/`N027B` 仍在 `train` 里，`N027B -> N0284 [0|0]` 还喂着循环体里的 `CALL`。这与"宏只负责求值、不负责折叠"一致——折叠留给 `std::opt`（图 ③ 里 `BRCH` 已被内联进循环体，顶层只剩三张残余图）。

## 6. 复现

```
# 构建（构建机，落在一枚含 F1 修复的尖上）
pwsh -NoProfile -File internal/tools/camel-remote.ps1 -Path <树> -Plan test/plans/smoke/core.plan.toml -Tier fast -Build release -Jobs 2 -NoGpuWatch
# 数据（构建机；仓库里不带这 6 个 .npy）
/opt/anaconda3/bin/python3 benchmarks/rq2/make_data.py
# 前置判据
camel benchmarks/cc/paper-data/training-residual-chain.cml std::macro std::nop     # EXIT=0
# 三张图
camel benchmarks/cc/paper-data/training-residual-chain.cml std::gir_regions std::nop
camel benchmarks/cc/paper-data/training-residual-chain.cml std::macro std::gir_regions std::nop
camel benchmarks/cc/paper-data/training-residual-chain.cml std::macro std::opt std::gir_regions std::nop
# 转置计数
camel benchmarks/cc/paper-data/training-residual-chain.cml std::macro std::opt std::fvm --trace transforms
```

## 7. 文件与限制

| 文件 | 内容 |
|---|---|
| `graphs/1-before-macro.gir_regions.dot` | 图 ① 原文（4072 行） |
| `graphs/2-after-macro.gir_regions.dot` | 图 ② 原文（2579 行） |
| `graphs/3-after-opt.gir_regions.dot` | 图 ③ 原文（17 820 行） |
| `graphs/4-after-opt-run.trace-transforms.stderr.txt` | `--trace transforms` 的 stderr 全文（7984 B，含 4 行 `TRANSPOSE`） |
| `graphs/4-after-opt-run.trace-transforms.stdout.txt` | 同一次运行的 stdout（只有 `TRAIN …` 一行） |

限制：① 所有命令在构建机 `tangshan88` 上跑，非安静宿主，本页不报计时；② `training-residual-chain.cml` 读的 6 个 `.npy` 是构建机上现生成的（`seed 20261130`），仓库里没有；③ 图 ① 的 `.dot` 里 `std::gir_regions` 输出的是整棵 `main` 树（含 stdlib 的 `rulesets.jvp`、`opt` 等 187 个 cluster），图 3 只该画 `main`/`train`/`step` 那几层，其余是宏展开带进来的库图；④ `TRANSPOSE` 行数**不是 0**，见 §4.3，定版页若写"运行期 0 次转置"必须带上这 4 行的来处，不能写成"trace 里 0 行"。
## 8. A4 撤回后复跑：五件证据逐字节相同（本页不重取）

A4（那一笔回调读数）在 `f5e634f4f60c` 撤回。撤后在尖 `e3055fce9df5`（装 sha 前 16 `9d18fda7d3e2`，`config: Release`，`builtAt 2026-12-04T15:59:35+08:00`）把本页五件证据全部重跑一遍，与提交里的文件**逐字节相同**（md5 与 LF 归一后一致）：

| 件 | md5 | 行数 |
|---|---|---|
| `graphs/1-before-macro.gir_regions.dot` | `c4de53091794c0bf1747864b81e5de78` | 4072 |
| `graphs/2-after-macro.gir_regions.dot` | `299ad3605d20a946834d2a60c0167fd6` | 2579 |
| `graphs/3-after-opt.gir_regions.dot` | `4ee79b1e8e41bdf48f38308385fa0689` | 17 820 |
| `graphs/4-after-opt-run.trace-transforms.stdout.txt` | `60fec48ecfb85739da7139287a8fb52d` | 1 |
| `graphs/4-after-opt-run.trace-transforms.stderr.txt` | `65bade3bf6a19fc85275f7ce9c4bdd7d` | 56（`TRANSPOSE` **4** 行，第 20/27/48/55 行，`graph=809/847/882/884`） |

`--trace transforms` 那一次仍 `EXIT=0`，stdout 仍是 `TRAIN steps=50 last_loss=0.49289071912106147 w1_sum=9.881271 w2_sum=-1.6690388`。

**判词**：A4 的进退**没有改动这条宏链**（三张图逐字节相同就是证据），所以本页的图与那 4 行 `TRANSPOSE` **撤 A4 后不必重取**；`RQ3-L5` 那一页的 `sizes: 18 -> 13` 在两枚装上也相同，两处互证。