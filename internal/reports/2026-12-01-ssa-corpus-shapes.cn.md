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

1. **"退回 cell"分不出来**。`exit 0` 的 3073 例里，哪些走的是 SSA 值、哪些退回 cell 路径，这次没有标记可读（没有打印"降级到 cell"的诊断或日志开关）。要分开，需要一条可读的读数（例如一条 `-v` 级日志按名字报"keeps its cell"），否则任何"退回 cell N 例"都是估的。
2. **一个用例多形状的例数没有测**。本次每例只取了**第一条** `does not handle …`；"同一用例报两个形状"需要第二轮按用例收集全部片段（脚本已备，只需把 `-m1` 去掉）。