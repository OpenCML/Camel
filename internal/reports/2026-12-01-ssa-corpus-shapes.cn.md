# 全语料 `--lowering ssa` 形状计数表

**所读提交**：`121b433d44`（= `origin/integration`，`lane/ssa-if-arm-place` 的起点，`git status --porcelain` 空）
**确切命令**：`<tree>/out/latest/bin/camel <case> --lowering ssa std::nop`（`std::nop` 只让降级与编译发生，不执行程序：这张表读的是**降级行为**，不是输出对不对）
**宿主 load（起跑时）**：`45.75 40.05 33.11`
**语料总数**：`git ls-files 'test/cases/**/*.cml' 'benchmarks/**/*.cml' 'src/stdlib/**/*.cml' | wc -l` = **4522**；扫描产物 **4522 行**数据（另两行 `TOTAL=`/`DONE`）⇒ 未中断，全量。
**重算**：脚本 `/home/zjwei/camel-work/ssa-corpus-scan.sh`（宿主，`bash /home/zjwei/camel-work/ssa-corpus-scan.sh`），产物 `/home/zjwei/camel-work/ssa-corpus.tsv`（列：`rc` / 路径 / 首个 `SemanticDiag` 类 / 首个 `does not handle …` 片段 / 首个 `Unresolved reference` 行）。

## 一、三类计数（按"例"，不按"行"）

一个用例报多条拒绝时只算一条，形状按它**最先**报的那条归类（下面第二节按此口径）。

| 类 | 例数 | 说明 |
| --- | --- | --- |
| **拒绝（具名降级形状）** | **235** | `SemanticDiag::LoweringNotImplemented`，六种 `does not handle …` 片段 |
| **内部错误** | **35** | `Unresolved reference` 34 例 + 进程 abort（`exit 134`）1 例 |
| **跑通** | **3073** | `exit 0`。**其中"完全 SSA 降级"与"退回 cell 路径"这次分不开**（见第四节） |
| 其它非零退出、stderr 空 | 112 | 多为签名文件（`src/stdlib/*/signatures/*.cml`，无入口），见第四节 |
| 其它语义诊断（与降级无关） | 剩下约 1000 | `ModuleNotFound` 215、`NoMatchingFunction` 148、`ArgumentsRejected` 49 …，见第四节 |

## 二、拒绝：六个具名形状（按例）

| 形状（`does not handle …` 的后半句） | 例数 | 代表用例（≤3） |
| --- | ---: | --- |
| a `` `var` `` handed to a call that writes it through its `` `var` `` parameter | **78** | `benchmarks/rq1/matrix/a3_queens.cml`、`benchmarks/rq1/matrix/a4_permute.cml`、`benchmarks/rq1/nbody/model.cml` |
| an exported value (a `` `var` `` at the top level of a module) | **60** | `benchmarks/parallel/cases/merge_sort_pure.cml`、`benchmarks/rq3/autodiff/adaptive_ode.cml`、`benchmarks/rq3/autodiff/early_stop_train.cml` |
| a captured `` `var` `` | **54** | `test/cases/compile/array_shape/rank_zero_slot_var.cml`、`test/cases/compile/array_shape/rank_zero_var_slot.cml`、`test/cases/compile/decorators/blocks.cml` |
| flat (sequence, `` `var` `` read and written, arithmetic, call) | **21** | `test/cases/compile/stream/generators.cml`、`…/generators_body_fault.cml`、`…/generators_cell_retype.cml` |
| a branch arm | **17** | `benchmarks/parallel/cases/mandelbrot_rows.cml`、`benchmarks/rq1/fannkuch-redux/model.cml`、`test/cases/compile/stream/probe_var_null.cml` |
| a loop-carried `` `var` `` | **5** | `benchmarks/rq1/matrix/b4_sieve.cml`、`test/cases/compile/stream/generators_yield_in_block.cml`、`test/cases/compile/var/loop_state_starts_from_the_last_write.cml` |

合计 235 例，**六种形状**。

## 三、"难的形状"单列（决策者写降级规则的输入）

### 3.1 碰语义的：`branch arm`（17 例）

形状：`var` 声明在分支外，**在臂里被写**，分支后读；分支处在**值位置**（`x = if c then … else …`）时臂不是语句位置，写点归属落不到携带点。
降级规则该管什么：**值位置分支的臂要有携带点**（臂的写与分支的值一起进 JOIN 的元组槽），而不是把它当"臂不支持"拒掉；这条不先定，"if 表达式"这个形状在真实程序里随处撞上。

### 3.2 碰语义的：`flat`（21 例）

形状：顺序语句里的 `var` 读、写、算术与调用混在一起（`stream/generators*` 一族最典型）。
降级规则该管什么：这一类的读与写都在**同一深度**，不需要携带点，理论上是最该先答的一类；它今天被拒说明"同深度读写"这条判据本身还空着。

### 3.3 要改承载的：`var` handed to a call through its `var` parameter（78 例，最大一档）

形状：名字作为实参交给一个用 `var` 形参写回的被调者（`f(a)` 里 `f` 的形参是 `var`）。写回必须落在共享位置，值不是这样的位置。
降级规则该管什么：**要么**把被调者的写回纳入 SSA（写回变成一次显式赋值并进当前值），**要么**这一类**具名转 cell**（不是拒、也不是无视）——语料里 78 例说明它在真实程序里是常态。

### 3.4 要改承载的：exported value（60 例）与 captured `var`（54 例）

形状：模块顶层 `var` 是模块资源，本模块函数与导入它的模块都读写它；闭包捕获的 `var` 要被闭包体与外部共享。
降级规则该管什么：这两类**天然不是 SSA 值**，规则应当明确写成"**保住 cell**"（即 `legacy` 路径的一部分按名保留），而不是"降级不支持"。现在的读数是**拒**，等于把 114 例真实程序挡在 `--lowering ssa` 之外。

### 3.5 语料里只出现一两次但程序真实的：`loop-carried`（5 例）

形状：跨轮携带的 `var`（`nperm`、筛法状态那类）。数字小，但每一例都是**基准程序的核心状态**（`benchmarks/rq1/*`）。
降级规则该管什么：循环头的携带位与"轮末的值"是一件事，规则要说清**哪些写进循环头、哪些进循环后**；说清了，这一类的成本主要落在承载而不是判据。

### 3.6 不是形状，是量具与语料

- **`Unresolved reference` 34 例：全部是负样本用例本身**（`test/cases/compile/check/semantic_error.cml`、`diag_options/many_errors.cml`、`diag_render/sem_*.cml`）。它们**故意写错**，用来读诊断渲染；不是降级的内部错误。⇒ 本次扫描**没有一例**真正的 `Unresolved reference` 内部错误。
- **`exit 134`（abort）1 例**：`test/cases/modules/dup_protocol.cml`——重复协议声明是**该中止**的用例，不是崩溃。
- **`ModuleNotFound` 215 / `NoMatchingFunction` 148 等**：裸命令行缺计划条目给的环境变量与模块搜索根（`CAMEL_PACKAGES` 等），与降级无关。
- **112 例 `exit != 0` 且 stderr 空**：签名文件（`src/stdlib/*/signatures/*.cml` 一族）没有入口，命令行跑不了它们。

## 四、这张表量不到的两件事（照实写）

1. ~~**"退回 cell"分不出来**~~ —— **这一列已经补上读数，见第五节**（`task-645`）：`exit 0` 的用例在今天的树上**没有一例**退回 cell。
2. **一个用例多形状的例数没有测**。本次每例只取了**第一条** `does not handle …`；"同一用例报两个形状"需要第二轮按用例收集全部片段（脚本已备，只需把 `-m1` 去掉）。

## 五、补上那一列：谁真的没造 cell（`task-645`）

**读法**：cell（`var` 的共享位置）在图上就是**一个节点**——造它的是 `builder.h` 的 `newVariable`，
算子是 `:var/new`（`src/stdlib/std/builtin/executors/builtin.cpp` 的 `{"var/new", __builtin__var_new__}`）。
所以"这一例到底退没退回 cell"不要日志也能读：`std::gir` 打出的图里数 `:var/new` 这个**算子名**——
数 0 = 全程按值降级，数 > 0 = 保住了 cell。**按算子名判、不按节点总数判**：节点数随任何降级改动变，
"有没有 `:var/new`"就是这件事本身（同一条规矩见 `2026-12-01-arm-into-a-join-of-another-type.cn.md` §4）。

**命令**：在第一节那条命令之后，对 `exit 0` 的用例再跑一遍
`<tree>/out/latest/bin/camel --lowering ssa <case> std::gir std::nop`（`std::gir` 打图、`std::nop` 丢图，不执行）。
**对照组**：把同一批用例换成 `--lowering legacy` 再数一遍——看这些程序在 cell 降级上**是不是真的有 cell**，
证明这个数法看得见 cell。

**读数（`7bf6b63968`，全量 4563 例，`jobs=4`，宿主 load 34.54/34.01/36.46，wall 132.8 s）**：

| 项 | 例数 |
| --- | ---: |
| 语料总数（与第一节同一条 `git ls-files`） | 4563 |
| 拒绝（具名形状） | 174 |
| 内部错误 | 56 |
| `exit 0` | 3168 |
| 其它语义诊断（stderr 非空） | 1165 |
| 其它非零退出且 stderr 空 | 0 |
| — `exit 0` 里图打出来且通过交回检查 | 3156 |
| — `exit 0` 里图打出来但交回检查拒收（见下） | 12 |
| — 图里 `:var/new` = 0（**全程按值**） | **3168**（3156 + 被拒收那 12 例逐例数过，也都是 0） |
| — 图里 `:var/new` > 0（**退回 cell**） | **0** |
| **两列相加** | **3168 + 0 = 3168** = 本树的 `exit 0` 数 |

**结论**：`exit 0` 的用例**没有一例退回 cell**——"退回 cell"这一列是空的，`--lowering ssa` 在能跑通的程序上完全按值降级。
**这条读数不是空转**：同一批 3156 例换 `--lowering legacy` 再数，**33 例**图上确实有 `:var/new`（1~4 个），
例如 `test/cases/probe/ssa-path-write/two_writes_in_arm.cml` = **4**、`test/cases/compile/var/append_in_arm.cml` = **1**、
`test/cases/consistency/new_values/container_held.cml` = **1**、`test/cases/modules/optim/agreement.cml` = **1**。
其中 `two_writes_in_arm.cml` 的那两个数已经钉进计划：`test/plans/feat/compile/ssa_lowering.plan.toml` 的
`ssa_lowering.cell_count.legacy`（只要 4 个 `:var/new`）与 `ssa_lowering.cell_count.ssa`（只要 0 个），
而同一份程序两条路径的答案由 `test/plans/probe/ssa-path-write/branch_carry.plan.toml` 钉着四个值。

**顺带量到的一件别的事（不是 cell 问题，另立）**：那 12 例（`modules/std/python/*`、`modules/onnx/*`、
`consistency/cleanup/python_output_*`、`consistency/attempt/resource_release.cml`、
`effects/pure_reads_an_external_resource.cml`）在 `std::nop` 上是 `exit 0`，但 `std::gir` 把图交回去时被
**交回检查**拒收：`Pass 'std::gir' returned a program whose call site reaches past the type it declares`
（`RuntimeDiag::PassEffectContainment`，`0x0001AF`，`src/kernel/core/error/diagnostics/messages/runtime.cpp:124`）——
即 SSA 路径给这几例建出的图里，**调用点标着 `pure`、体里却有访问**，效果包含不成立。它们的图**已经打出来了**
（`modules/std/python/main.cml` 45 KB DOT），图里 `:var/new` 是 0；但这 12 例的 SSA 图违反契约，是一条**独立的缺陷线索**，
记在这里供派工，本页不判它。

**和第一节那张表的差额（本页不改老数，只报差额与原因）**：本页的读数是 `121b433d44`，
复扫是 `7bf6b63968`。差额逐项：

| 项 | 本页（`121b433d44`） | 复扫（`7bf6b63968`） | 差 | 原因 |
| --- | ---: | ---: | ---: | --- |
| 语料总数 | 4522 | 4563 | **+41** | 两棵树之间 `.cml` 有增有删（`git diff --name-status 121b433d44..7bf6b63968 -- '*.cml'`：新增 75、删除 33） |
| 拒绝 | 235 | 174 | **−61** | 逐类见下表：exported value 一类**不再拒**（60 → 0），值位置分支臂 17 → 2，同时本事项这一批新具名拒进来（臂读另一臂建的值 6 例），`var` 形参写回 78 → 87 |
| 内部错误 | 35 | 56 | **+21** | 负样本用例（故意写错、读诊断渲染的那一族）随语料增加，不是新的真实内部错误 |
| `exit 0` | 3073 | 3168 | **+95** | 主要来源是 exported value（60）与值位置分支臂（15）两族转绿 |
| 其它非零退出、stderr 空 | 112 | 0 | **−112** | **口径差，不是行为变化**：那 112 例是签名文件，今天它们的 stderr 里有诊断原文（如 `src/stdlib/nn/signatures/nn.cml:73:76: Expected ':' before '?'`），按本页自己的规则该归"其它语义诊断" ⇒ 归到下面那一列 |
| 其它语义诊断 | 约 1000 | 1165 | **+约 165** | 同上（含那 112 例）与新增语料 |

**六种形状逐类（按例，`7bf6b63968`）**：`var` 形参写回 **87** / 闭包捕获 **54** / flat **21** /
值位置分支臂 **2** / **臂读另一臂建的值（本事项新类）6** / loop-carried **3**，合计 **173**；
另有 **1** 例拒绝句与本表六种都对不上（原文在扫描产物里），六类合计 174 = 拒绝总数。

**重算**：这一节的脚本是一次性的 `tool = "node"` 计划条目（不进仓库），核心就是下面这些行——
`git ls-files` 同第一节取语料；每例先跑 `--lowering ssa <case> std::nop` 分桶；`exit 0` 的再跑
`std::gir std::nop` 数 `:var/new`；`cells` 为 0 的再跑 `--lowering legacy` 数一遍（对照组）。

```js
const run = (args) => new Promise((done) => {
  const child = spawn(CAMEL, args, { cwd: ROOT, env: { ...process.env, CAMEL_HOME } })
  let cells = 0, tail = '', stderr = ''
  child.stdout.on('data', (chunk) => {
    if (args.includes('std::gir')) {           // count the operator's name, streamed
      const text = tail + chunk
      for (let at = text.indexOf(':var/new'); at !== -1; at = text.indexOf(':var/new', at + 1)) cells += 1
      tail = text.slice(-8)
    }
  })
  child.stderr.on('data', (chunk) => { stderr += chunk })
  child.on('close', (code, signal) => done({ code, signal, stderr, cells }))
})
const first = await run(['--lowering', 'ssa', file, 'std::nop'])   // bucket: refused / internal / ok / other
const ssa = await run(['--lowering', 'ssa', file, 'std::gir', 'std::nop'])        // the cell column
const legacy = ssa.cells === 0 ? await run(['--lowering', 'legacy', file, 'std::gir', 'std::nop']) : null  // control
```
## 口径对账（2026-12-01 晚，`D-1201-080 ⑥` 一件事一页：本节改在原页，不另起）

**结论：`4522` / `3073` / `4562` / `4563` / `3299` 都对，但它们量的是三个不同的量（两棵树 + 两种降级）。论文写当尖那一行。**

| 读数 | 树 sha | 全语料 | 完全 SSA | 退回 cell | ssa 跑通 | 默认 ok | graphOk | containment |
|---|---:|---:|---:|---:|---:|---:|---:|---:|
| 本节 §1 | `121b433d44` | **4522** | 未分 | 未分 | **3073** | — | — | — |
| 本节 §5（署名处印 4563） | `7bf6b63968` | **4562** | 3168 | 0 | 3168 | — | — | — |
| `task-658` 扫描 | `bd77167c0d` | **4562** | 3168 | 0 | 3168 | 3299 | 3287 | 12 |
| **当尖** | `ea062afec2` | **4564** | **3170** | **0** | **3170** | **3301** | **3289** | **12** |

**七列在当尖闭合**：`4564 = 3170(ssa 跑通) + 173(具名拒绝) + 55(内部) + 1166(其它)`；`完全 SSA + 退回 cell = ssa 跑通`；`4564 = 3301 + 1263`，`3301 = 3289 + 12`。

**分母已变（12-02 10:15 补记）**：本页所有以 **4564** 为分母的数**量于 `ea062afec2`、当时 4564**，引用时按这一句写；当尖（`527b925161`）同一命令数到 **4669** 例：

```
git ls-files 'test/cases/**/*.cml' 'benchmarks/**/*.cml' 'src/stdlib/**/*.cml' | wc -l   # 4669
```

`3168 / 3170` 这两个数**当尖未重跑**（同一批 `.cml` 上 `bd77167c0d` 与 `7bf6b63968` 都读到 3168，说明这不是时期差），所以引用时写"3168（量于 ea062afec2）"而不是"3168/4669"。

**命令（每格都能在该行 sha 上重算，宿主 `88zjwei`，cwd = 被测树根）**
```
git ls-files 'test/cases/**/*.cml' 'benchmarks/**/*.cml' 'src/stdlib/**/*.cml'   # 语料
out/latest/bin/camel <case> std::nop                                            # 默认降级能不能编译
out/latest/bin/camel <case> std::gir std::nop                                   # 默认降级交回的图
out/latest/bin/camel --lowering ssa <case> std::nop                             # ssa 能不能跑通
out/latest/bin/camel --lowering ssa <case> std::gir std::nop                    # 数 stdout 里 ':var/new' ⇒ 退回 cell
```
`jobs=4`、当尖 `wall = 164.8 s`；脚本不在仓库（`D:\Temp\ssa-census.mjs`）。

**三个数为什么不同（逐条出处）**
1. `4522 → 4562 = 语料真长了 +40`：`git diff --name-status 121b433d44 7bf6b63968 -- '*.cml'` = A75/D33，其中 2 个新增落在三条 glob 之外（`src/stdlib/jit.cml`、`test/plans/feat/format/golden/each_family.cml`）⇒ `+73−33 = +40`。
2. `3073 → 3168`：同一问题、更长语料（`7bf6b63968` 与 `bd77167c0d` 的 `.cml` 完全相同，同一条命令两边都读到 3168）。
3. **`3168 vs 3299 = 两种降级，不是两个时期**：同一棵树逐例 2×2 ⇒ 默认 ok ∩ ssa ok = 3167；默认 ok ∩ ssa 具名拒绝 = 132；默认 notOk ∩ ssa ok = 1 ⇒ `3299 = 3167+132`，`3168 = 3167+1`。**`3299` 是"默认降级能编译"，`3073/3168` 是"ssa 能跑通"，从来不是同一个量。**
4. **`4563` 不许写进论文**：它只出现在 `68b4a5601e`、`b4c5d6433b` 两个提交上；在 §5 署名的 `7bf6b63968` 上按同一条命令数到 **4562**。
5. `4562 → 4564（当尖）`：新增 `take_tiles_census.cml`（`0088fc3af0`）、`handoff_prl_poison.cml`（`785fc264b6`），两例都是 `默认 ok / ssa 跑通 / cells=0` ⇒ `3168→3170`、`3299→3301` 各 +2。

**论文写哪一组**：写**当尖那一行**（冻结夜按冻结尖重跑同一组五条命令），**不要写 4563**。

**本表仍缺的四条（照实，别当已量）**
1. 六个具名形状没在当尖重数（只在 `121b433d44` 上数过：235 例分六档）；当尖的 173 例拒绝只数了总数。
2. "一例多形状"没测（每例只取第一条 `does not handle`）。
3. **`退回 cell = 0` 是空列**，必须配 §5 的 legacy 对照一起写（3156 例里 33 例图上确有 `:var/new`，1~4 个），否则会被读成"没量"。
4. **12 例 containment 是独立缺陷线**（ssa 图违反交回契约），别混进形状表当失败。

### 具名拒绝 173 例的形状（当尖 `ed86f29a6357`，本节 §口径对账 的补充）

**命令**：每例一跑 `camel --lowering ssa <case> std::nop`，取 stderr 里**每一条** `error[SemanticDiag::LoweringNotImplemented]: … does not handle <档> yet: <位置>`；`jobs=4`、语料 4564、`wall=45.2 s`。读数 `D:\Temp\shapes-tip.tsv`、页 §七。

| 档（`loweringClassName` 原文） | 按首条归类 | 任意出现 |
|---|---:|---:|
| `` a `var` handed to a call that writes it through its `var` parameter `` | **87** | 93 |
| `` a captured `var` `` | **54** | 55 |
| `` flat (sequence, `var` read and written, arithmetic, call) `` | **21** | 21 |
| `` a loop-carried `var` `` | **3** | 14 |
| `` a branch arm `` | **2** | 2 |
| `` an exported value (a `var` at the top level of a module) `` | **0** | 0 |
| **六档合计** | **167** | |
| `` a branch arm that reads a value the other arm built ``（`ssa_lowering.h:56`） | **5** | 7 |
| `` a branch arm whose value does not fit the JOIN's type ``（`ssa_lowering.h:49`） | **1** | 1 |
| **总计** | **173** | = `ssaRefused` ✓ |

**两条必须写进论文的更正**
1. **"六档"已不是全集**：差 6 的来处是两档**后加**的形状（`ArmCrossingValue` 5、JOIN 类型不合 1，见 `src/compile/src/gir/ssa_lowering.h:44-56`），加上 `exported value` 从 60 降到 0 ⇒ 当尖是**七档 + 一档归零**。引"六档"会算不平。
2. **粒度上限（写清楚，别当成"一例一形状"）**：拒绝在 `builder_expr.cpp:554-557` 提交诊断后 `throw BuildAbortException()`，而 `gct/builder.cpp:343-352` 是**逐条顶层语句** `try/catch` ⇒ 能拿到"每条顶层语句的第一条拒绝"，**同一条语句里的第二个形状拿不到**。例证：`benchmarks/rq1/matrix/a3_queens.cml` 三个顶层 `var` 各一条 = 3 条。

**一例多形状（同一份读数）**：173 例共 **237 条**拒绝；1 条 130 例、2 条 33 例、3 条 5 例、4 条 2 例、5 条 2 例、8 条 1 例。**≥2 种档的 19 例（11%）**，只有 4 种组合：`Flat+LoopCarried` **10**、`Captured+VarArgument` **7**、`ArmCrossingValue+Flat` 1、`ArmCrossingValue+Flat+LoopCarried` 1；另有 **24 例"同档多条"**。

**`退回 cell = 0` 的含义（补：这一列不是空的）**

`--lowering ssa` 的"退回 cell"读数为 0，含义是全语料 **4564 例里没有一例**的 ssa 图上出现 `:var/new`（没有一个 `var` 保住共享位置）。**这个 0 是同一条判据在同一棵树上量出来的，不是空列**：同一批程序换 `--lowering legacy` 再数，**148 例**的图里共有 **270 个** `:var/new`（每例 1~15 个）——计数法看得见 cell；其中 ssa 也能跑通的 **33 例**（每例 1~4 个）在同一二进制下 ssa 侧**逐个为 0**，另 115 例 ssa 直接拒绝、进不了这一列。⇒ 这 33 例是 **legacy 的对照读数**，不是 ssa 的退回。读数：`D:\Temp\ssa-cells\cells-tip.tsv`，判据 `camel --lowering legacy|ssa <case> std::gir std::nop` 数 stdout 的 `:var/new`，树 `73060ab4a3`，`jobs=3`。

### 冻结夜彩排（2026-12-01，冻结尖 `bad2e432fc`）

**三条恒等式都成立**，但其中一条的**组合变了**：
```
4564 = 3170 + 173 + 55 + 1166            （逐项 0 差）
3301 = 3290 + 11                          ← 论文写的是 3289 + 12，冻结尖上是 3290 + 11
173  = 167 + 5 + 1                        （六档 167 = VarArg 87 + Captured 54 + Flat 21 + LoopCarried 3 + Arm 2 + ExportedValue 0）
```
| 读数 | 论文（`ea062afec2`） | 冻结尖（`bad2e432fc`） | 类别 |
|---|---:|---:|---|
| 语料 / ssa 跑通 / 拒绝 / 内部 / 其它 | 4564 / 3170 / 173 / 55 / 1166 | 同左 | 可复现 |
| 默认 ok | 3301 | 3301 | 可复现 |
| **graphOk** | 3289 | **3290** | **已漂 +1** |
| **containment** | 12 | **11** | **已漂 −1** |
| 六档 / arm-crossing / JOIN-type | 167 / 5 / 1 | 同左 | 可复现 |
| 旁证：ssa value-only / gir 拒收 | 3158 / 12 | 3159 / 0 | 随上两格漂 |
| 旁证：legacy 对照 | 148 例 / 270 个（ssa 0） | 同左 | 可复现 |

**漂移的唯一原因是一例真变化**：`test/cases/effects/pure_reads_an_external_resource.cml` —— `graph: containment → graphOk`，`ssaGraph: ssaGirFailedValueOnly → ssaValueOnly`。区间里落了 `87c7350191 work: pure reads of an external resource are no longer an over-promise`（另有 `08806945eb` 的 containment 判据）⇒ 这一例的图现在**通过交回检查**。**不是语料变（`git diff --name-status ea062afec2 bad2e432fc -- '*.cml'` 无输出，两边 4564），不是读法变（同脚本、桶定义未改）。**

**⇒ 论文要改两处数**：`graphOk 3289 → 3290`、`containment 12 → 11`，式子写成 `3301 = 3290 + 11`。`12` 在 `ea062afec2` 上是真值，不是错值。

**冻结夜的两个操作前提（不写会卡住）**：① 宿主**没有任何产物的 `revision` 在冻结尖上**（merge-seat-1 `73060ab4a3`、merge-seat-2 `9927c40069`、publish `ea062afec2`），且宿主裸库**最初没有该尖的对象**——需先把冻结尖推到宿主裸库再 `detach + npm run build`（增量约 1 分钟）；② `npm run build` 的 `LD_LIBRARY_PATH` 必须带 `~/camel-eval/conda/envs/clang/lib`，否则 `--version` 报 `GLIBCXX_3.4.32` 找不到。
