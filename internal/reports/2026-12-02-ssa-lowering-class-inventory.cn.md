# `--lowering ssa` 全语料按类的拒绝计数（D-1202-045 ①）

**所读树**：`lane/refusal-scope-narrow @ 1b3aaaa2659ecc21b6e7a44f45c73e154aa48f43`（工作树 `D:\Temp\ssa-cmp`，`git status --porcelain -uall` **0 行**）
**二进制**：宿主 `ssa-cmp/out/latest/bin/camel`（Dec 2 10:24 构建，源码即上面这个 tip）
**命令**：`camel <case> --lowering ssa std::nop`（`std::nop` 只让降级与编译发生，不执行程序）
**语料**：`git ls-files 'test/cases/**/*.cml' 'benchmarks/**/*.cml' 'src/stdlib/**/*.cml'` = **4620** 个程序（test 4485 / benchmarks 123 / src 12）；扫描产物 **4620 行**，`DONE` 收尾，无中断。
**量具**：宿主 `/home/zjwei/camel-work/ssa-refusal-count.sh`（8 并行，整轮 **约 50 s**），产物 `ssa-refusal-count.tsv`（列：rc / 路径 / 首个 `SemanticDiag` / 首个 `does not handle …` 整句 / 其中的构造 / 首个 `Unresolved reference`）。宿主起跑时 load **17.49（1m）**。
**口径**：一个程序报多条拒绝只算**一条**，按它**最先**报的那条归类（与 `internal/reports/2026-12-01-ssa-corpus-shapes.cn.md` 同口径，可逐行对比）。

## 一、按类计数

| 类（`LoweringClass`） | 例数 | test / bench | 代表 `文件:行` | 现在判词原文（首句） |
| --- | ---: | --- | --- | --- |
| `VarArgument` | **89** | 82 / 7 | `benchmarks/rq1/fannkuch-redux/model.cml:36:9` | `--lowering ssa does not handle a ``var`` handed to a call that writes it through its ``var`` parameter yet:` |
| `Captured` | **52** | 52 / 0 | `test/cases/compile/decorators/blocks.cml:94:9` | `--lowering ssa does not handle a captured ``var`` yet:` |
| `ArmCrossingValue` | **23** | 14 / 9 | `benchmarks/cc/hot/a3_queens_hotstages.cml`（诊断落点 `out/latest/stdlib/opt.cml:102:9`，报在建出来的地方） | `--lowering ssa does not handle a branch arm that reads a value the other arm built yet:` |
| `Flat` | **21** | 21 / 0 | `test/cases/compile/stream/generators.cml:1:1` | `--lowering ssa does not handle flat (sequence, ``var`` read and written, arithmetic, call) yet:` |
| ├ 其中**只写类型的 `var`** | **19** | 19 / 0 | `test/cases/compile/stream/generators.cml:1:1` | 同上，构造是 `the ``var`` a ``var`` declared with only its type.` |
| ├ 其中其它 flat | 2 | 2 / 0 | `test/cases/linear/match/let_multi_binding.cml:8:9` | 同上，构造是 `the ``var`` c.` / `the ``var`` m.` |
| └ 其中**持计数句柄的 `var`** | **0** | 0 / 0 | — | 语料里一例也没有（该类分支在 `builder_expr.cpp:539-541`，`aHandle = isVar && !typedCell && RefType::is(heldValue)`） |
| `Arm` | **7** | 6 / 1 | `test/cases/compile/stream/generators_early_stop.cml:1:1`（`the ``var`` __gen_pc__.`） | `--lowering ssa does not handle a branch arm yet:` |
| `ArmValueType` | **2** | 1 / 1 | `benchmarks/rq1/matrix/b4_sieve.cml:11:9` | `--lowering ssa does not handle a branch arm whose value does not fit the JOIN's type yet:` |
| `LoopCarried` | **1** | 1 / 0 | `test/cases/compile/stream/generators_yield_in_block.cml:1:1`（`the ``var`` __gen_pc__.`） | `--lowering ssa does not handle a loop-carried ``var`` yet:` |
| `ExportedValue` | **0** | — | — | 见第二节：**不可达 ⇒ 删** |
| `PathWrite` | **0** | — | — | 见第二节：语料不触发，直跑该形状绿 |
| **合计拒绝** | **195** | 177 / 18 | | |

同一次扫描的其余读数（同一 tree、同一命令）：
- `exit 0`（跑通）**3205 / 4620 = 69.4%**
- 其它非零退出、**没有**降级拒绝 1214 例：`ModuleNotFound` 212、`NoMatchingFunction` 153、`(stderr 无 SemanticDiag)` 110、`ArgumentsRejected` 49、`LiteralNotRepresentable` 39、`UnresolvedReference` 34、其余见 tsv
- `rc=134`（abort）**1** 例：`test/cases/modules/dup_protocol.cml`
- 首个诊断是 `SemanticDiag::UnresolvedReference` 的 **34** 例（与 12-01 那张表的 34 一致）

**与 `2026-12-01-ssa-corpus-shapes.cn.md`（`121b433d44`、4522 例、235 拒）的差**：`VarArgument` 78→**89**、`ExportedValue` 60→**0**、`Captured` 54→**52**、`Flat` 21→**21**、原「a branch arm」17 → 现在拆成 `Arm` **7** + `ArmValueType` **2** + `ArmCrossingValue` **23** = 32、`LoopCarried` 5→**1**。

## 二、两个 0：一个不可达，一个不触发（都附证据）

### 2.1 `ExportedValue` —— 不可达 ⇒ 删

顶层 `var` 现在**是编译错误**，探针（`/tmp/ssa-probe/topvar.cml`）：

```
var counter = 0
func main() sync { counter = counter + 1; println(counter) }
```
```
error[SemanticDiag::TopLevelVarMutable]: A `var` at the top level of a module has nothing to rebind: write `let`.
  --> /tmp/ssa-probe/topvar.cml:1:1
```
语料里也有钉住这条的用例：`test/cases/compile/module_root/top_level_var_refused.cml`。全语料 4620 例里 `does not handle an exported value …` **0 例** ⇒ `ssaDeclarationRefusal` 里 `currGraph_ == rootGraph_` 那一支（`builder_ssa.cpp:861-865`）**不可达**，这一类**删掉、不实现**。

### 2.2 `PathWrite` —— 语料不触发，且直跑绿

探针（都在 `--lowering ssa std::nvm` 下）：`var a = [0,0,0]; a[1] = 5;` → `rc=0` 输出 `5`；`var a: int[] = 0..3` 循环内 `a[i] = i` → `rc=0` 输出 `1`。全语料 `does not handle a ``var`` written through a path …` **0 例**。⇒ 这一类今天**不产生任何拒绝**；删不删要裁定（不在本派工范围）。

## 三、已有定案（可引原文）

1. **`VarArgument` = 方案 A（写回 = 一次显式赋值）** —— `internal/reports/2026-12-02-overnight-0000.cn.md:52-59`：「`var` 形参写回（方案 A）：判"已在当尖、按新口径实现"」，主证是实现不是用例：`builder_call.cpp:3216-3220` 登记 `pathWriteBacks`、`:3516-3517` 执行写回、`builder_calls.cpp:1084-1095` `writeBackPath`、`builder_resources.cpp:1060-1085` `addVarParameters`，引入提交 `3695ad8cc2`。
   **但 89 例仍拒**：同页 `:351-352` 记「**未开工**」且放开写回那一批 `16cd4ecc598b` 已 `revert -m 1`（8 文件 +31/−383），原因是「放开之后 `branch_arms` 的不变式上没有答案（`fannkuch` 内部错误）」，「`lane/ssa-var-param-call` 在不变式有答案前**不得落**」。⇒ **设计已定，出口被分支臂不变式堵着**。
2. **`ArmCrossingValue` = 复活 `lane/ssa-arm-bindings @ 296481a481`（现存为 tag `archive/ssa-arm-bindings`）** —— `internal/questions/2026-12-02-copynodeof-and-cse-order.cn.md`（当尖版本，随 `cd589e3e41` 改）已**推翻**原"存档待修、不并"的判断：`ssa_lowering.arm_crossing.ssa` 期望的是 `LoweringNotImplemented`，即"还没给出答案"，不是"程序被拒"；同一程序在默认降级下答 `[1]`，所以那条枝让它 `exit 0` **正是补上了答案**。复活判据（页里原话三步）：换底到当尖；`--lowering ssa` 下三后端都答 `[1]`、与 legacy 逐行一致（`backends_agree` 照 legacy 那条）⇒ 把 `.ssa` 那条改成**正例**、期望与 legacy 相同；`feat/compile/var` 与 `ssa_lowering` 全绿、`-AsMerge` 0 新红。**若答的不是 `[1]`，停下报原文。**

## 四、要裁定的类：可选做法与代价

**`Captured`（52 例，最大且唯一没有定案的类）**
- (A) **捕获的 `var` 永久按 cell 保留**（不拒、不算 SSA 值）：一句话规则"闭包捕获 = cell"，52 例立刻出图。代价：SSA 里保留一类 cell，"图里 cell 节点为 0"的终局目标要为它单开一个例外，或后续再收敛。
- (B) **捕获也进 SSA**（闭包体按参数化传值，捕获面加 φ）：终局干净。代价：改闭包调用协议 + 捕获面承载，是这批里最贵的一类（54 例量级、跨 `decorators`/`array_shape`/`stream` 三族）。
- (C) 现状拒。代价：52 例真实程序留在 `--lowering ssa` 之外，与"SSA 唯一降级"直接冲突。

**`Flat` 里的「只写类型的 `var`」（19 例，`var x: int[]`）**
- (A) **把"只写类型"实现成"未初始化值"**（声明后第一写之前无值，第一写即定义）：19 例全覆盖，`stream/generators*` 一族直接过。代价：要定义"未初始化值"这一语义，且要回答"读在写之前"的诊断。
- (B) **只写类型的 `var` 永久按 cell 保留**（不拒）：改动最小。代价：同 Captured (A)，cell 例外多一条。
- (C) 现状拒。代价：19 例，其中 19 例全在 test 语料（生成器一族）。

**`Arm` 7 + `ArmValueType` 2 + `LoopCarried` 1（生成器 `__gen_pc__` 派发同族）**
- (A) **值位置分支臂的写与分支的值一起进 JOIN 的元组槽**（设计页已成型，主体 `d8fe710e07` 已落）⇒ 收尾后这三类一起消失。代价：要落 `beginBranch()` 入口快照与臂级回滚栈（正解设计页 V1–V7），是中等的承载活。
- (B) 现状拒。代价：10 例，全是生成器/`__gen_pc__` 派发，且它们是"一臂写、另一臂读"那类**静默错值**的近邻，放松有风险。

**`VarArgument` 89（设计已定，出口堵着）**
- (A) **先修 `branch_arms` 不变式（正解设计页）再放开写回**：与上面 Arm 那一族同一笔或前后脚。代价：89 例是最大一档，值得先做；依赖不变式有答案。
- (B) **现在就把写回按 cell 保留**（不拒，`var` 形参调用两侧共享 cell）：立刻多 89 例出图，但与方案 A 的"显式赋值"相反，等于留第二份真相，日后要再收一遍。

## 五、一句话结论

**9 个类里 2 个是 0（`ExportedValue` 不可达 ⇒ 删；`PathWrite` 语料不触发 ⇒ 待裁）**；**2 个已有定案但出口未通**（`VarArgument` 89 例：方案 A 已定、被分支臂不变式堵着；`ArmCrossingValue` 23 例：定案是复活 `lane/ssa-arm-bindings`，判据三步已写在问题页上）；**其余 5 类要设计裁定**：`Captured` 52（最大、无定案）、`Flat` 里的只写类型 19、`Arm`+`ArmValueType`+`LoopCarried` 10（同一族，随值位置分支臂收尾）、计数句柄 0。
195 例拒绝里 **177 例在 `test/cases/`**、18 例在 `benchmarks/`、`src/stdlib` **0** 例 —— 拒绝面主要压在测试语料上，基准程序只有 18 例受影响。

**provenance 一处要说明**：本表读于 `1b3aaaa265`；当尖 `origin/integration` 已到 `a559eacd9b`（**76 笔之后**），但 `1b3aaaa265..origin/integration` 对 `src/compile/src/gir` **零改动**，`src/compile`+`src/stdlib` 只动了 `src/stdlib/jit.cml` 一行与 `taskflow.cpp`，而 `src/stdlib` 那 12 例**零拒绝** ⇒ 本表对当尖成立。需要当尖逐字重扫的话，重新构建 + 再跑一遍约 3 分钟（12:10 后构建机空出来即可）。