# `RQ3-O3` 整图层：141 个不同构的格子按三类归因，以及 inline 那一行

**一句话**：在撤掉 A4 的尖 `f5e634f4f60c` 上（本支尖 `e3055fce9df5`，差异全在读数页），`test/cases/opt` 的 275 支程序里 `fold` 与 `cse` 两侧**不同构的 141 个格子全部跑得起来**，逐个归因：**51 个是"一侧缺一个算子"**、**22 个是"同一套算子但次数不同"**（两者合起来 73 个，即规格的"一侧缺一条规则"）、**68 个是"比较按节点签名数脚手架、本不该数"**（规格的"比较看不见的差异"）、**rule order 这一格是 0**。`inline` 那一行：268 格里 **199 同构（74.3%）**、64 缺规则（42 缺算子 + 22 次数不同）、4 脚手架、1 只一侧跑不起来。

## 0. 身份

| 项 | 值 |
|---|---|
| 树/分支 | `D:\Projects\Camel-wt\cond-262`，`lane/d1204-208-numeric-readings` |
| 尖 | `e3055fce9df5`，**基 = `f5e634f4f60c`（A4 撤回那一笔）**；本支在它之上只有读数页提交，**无源码差异** ⇒ 装的内容 = `f5e634f4f60c` |
| 构建机/装 | `tangshan88`，`out/latest`；sha256 前 16 **`9d18fda7d3e2`**；`build-info.json`：**`"config": "Release"`**、`builtAt 2026-12-04T15:59:34+08:00`；`camel --version` → `Camel v0.2.50 (Build ebe66916b529_archive/bare_integration_20261128_8303_ge3055fce9d)` |
| 构建 | `-Plan test/plans/smoke/core.plan.toml -Tier fast -Build release -Jobs 2` → `total: 3, pass: 3, fail: 0` |
| 量具 | 仓里自己的 `test/tools/gir-dot.mjs#compareGirDotIsomorphic`（判"同构/不同构"，与旧计数同一函数）+ 本页的 `classify-cells.mjs`（只做归因，不改量具） |
| 输入 | `readings-1204/rq3-o3/o3-opt-cases.csv` 里数到 `no` 的 141 格 + `exit_ok=yes` 的 268 支程序各一格 `inline` |

**与上一版的差别（重要）**：本页第一版在 A4 落地的尖（`9c2d5f35a7`）上量，141 格里有 20 格两侧都被 `PassEffectContainment` 挡掉、`inline` 还有 13 格被挡。**A4 在 `f5e634f4f60c` 撤回后，那 33 格全部恢复**（恢复后只有 1 格仍跑不起来，原因不同，见 §4）。所以本页的数是**撤 A4 之后**的数，可归因格数 **141/141**。

## 1. 三类的判法（先写口径，数才可核）

每格跑两次：`camel <prog> std::cxx::<rule> std::gir std::nop` 与 `camel <prog> <rule>::opt std::gir std::nop`，两份 DOT 先交给仓里那个比较器，判不同构之后**再归因**：

| 类 | 判据（`classify-cells.mjs`） |
|---|---|
| **a rule one side lacks** | **算子清单不同**（节点类型 `OPER`/`FUNC`/`CALL` 的标签多重集）。再分两小类：`missing-operator` = 某个算子只在一侧有；`count-differing` = 两侧算子集相同、只是**条数**不同（同一条规则在一侧多施加了几次） |
| **rule order** | 算子清单多重集相同、**且**脚手架条数也相同 ⇒ 只差连法/次序（本尖 **0** 个） |
| **a normalisation the comparison misses** | 算子清单相同、差的只有常量/算子名的写法（逐条能配成拼写变体）——本尖 0 个；**加上**下一行那种"比较按节点签名数脚手架、本不该数"的 |
| **scaffolding（第四类，不在规格三类里）** | 算子清单**逐条相同**，但 `ARGS`/`EXIT`/`GATE`/`PORT`/`BRCH`/`DATA` 条数不同 ⇒ 两侧建图脚手架不一样，**改写本身没有差别** |
| **not-run** | 两侧任一 `exit != 0` |

**为什么要有第四类**：规格的三类按"哪一侧的规则不同"分，但读数显示**大多数 `cse` 差异根本不在规则层**——算子清单逐条相同，差的是脚手架条数。塞进"rule order"会把"同一套改写、不同回数"说成"改写次序不同"，那是错的。

## 2. `fold` 与 `cse`：141 格归因

| 规则 | 不同构 | ① 缺算子 | ① 次数不同 | ② 脚手架 | ③ rule order | ④ 写法归一 | not-run |
|---|---|---|---|---|---|---|---|
| `fold`（`std::cxx::fold` vs `opt::fold`） | 89 | **47** | **17** | **25** | **0** | 0 | **0** |
| `cse`（`std::cxx::cse` vs `opt::cse`） | 52 | **4** | **5** | **43** | **0** | 0 | **0** |
| 合计 | **141** | **51** | **22** | **68** | **0** | **0** | **0** |

- **`rule order` = 0 是结论**：141 格里没有一个能做到"算子清单与脚手架都相同、只差连法"。
- **两个规则方向相反**：`fold` 主要是**真缺规则**（47 缺算子 + 17 次数不同 = 64/89 = 72%），`cse` 几乎全是**脚手架**（43/52 = 83%：算子清单一样，只是两侧建出的 `null`/`DATA`/`false` 条数不同）。**"89 / 52"不能并排当同一件事写。**

### 2.1 `fold` 缺算子的具体项（`only_right` = 只有 Lang 侧还留着 ⇒ C++ 侧折掉了）

| 算子 | 格子数 | 读法 |
|---|---|---|
| `:str/format` | **9** | C++ 侧 `fold` 把 format 链折掉，Lang 侧留着 |
| `tensor:reshape` | **8** | 同上 |
| `:op/fill` | **4** | `fill` 后接常量的链未被 Lang 侧折 |
| `:op/enter` | **4** | 错误/空值两臂的 `:op/enter` 留在 Lang 侧 |
| `:op/tag_is_null` + `:op/tag_null_value` | 3 + 3 | `??` 那族：C++ 侧折掉空值分支 |
| `:op/cast`、`:op/add_l`、`:op/idx_arr`、`:op/lt_l` | 各 2 | 整数算术/索引的常量折叠 |

**次数不同**的典型：`analysis/hot_functions.cml` 的 `:op/tag_is_null 22->23`、`camel_optimize/optimize.cml` 的 `:op/tag_is_null 19->20` —— 同一套规则，一侧多折了一处。

### 2.2 `cse` 缺算子只有 4 个，全是张量算子

```
analysis/hot_profile_file.cml   only_right = tensor:add, tensor:divide, tensor:exp, tensor:log
camel_optimize/word.cml         only_right = tensor:add, tensor:divide, tensor:exp, tensor:log
e9/rc00_seed74.cml              only_left  = :op/le_l
progen/findings/opt_rootless_callee_arm_tail.cml  only_left = FUNC:r18 x2, FUNC:f1 x1, :op/fill x1
```

### 2.3 `cse` 的脚手架差异长什么样（43 个里的大头）

```
const_diff  null 1->2 / 8->12      // 空值常量在 Lang 侧被复制（null 出现在 16 个格子里）
const_diff  DATA 2->7              // 无名 DATA 条数不同
const_diff  1.0 1->2 / 1.5 1->8    // 同一常量被复制
const_diff  false 0->1
const_diff  step 1->2 / RangeWithoutEnd 1->2   // 端口名/循环边界常量
```

即**同一套 cse 改写，Lang 侧复制常量、C++ 侧共享**。比较器按 `type|shape|style|in|out` 数节点，就把这些复制数成"不同构"。

## 3. `inline` 那一行（同口径）

| 结果 | 格数 | 占比 |
|---|---|---|
| 同构 | **199** | 74.3% |
| 缺算子 | **42** | 15.7% |
| 次数不同 | **22** | 8.2% |
| 脚手架 | **4** | 1.5% |
| not-run | **1** | 0.4% |

缺算子头部：`prelude::to_array` 5、`prelude::range_upto` 5、`prelude::__iter__` 5、`counted` 4、`opt::constant_operands` 3、`opt::copy_cost` 3、`array::find_index<Node>` 3、`k21` 3 —— 一侧把 `for`/迭代器展开成 `range_upto`/`__iter__`，另一侧留着 `counted`/`to_array`。

## 4. 唯一一格跑不起来：`std::cxx::inline` 一侧丢了一条环境资源

```
$ camel test/cases/opt/algebra_rules/measure.cml std::cxx::inline std::gir std::nop
error[RuntimeDiag::PassBoundaryResources]: Pass 'std::cxx::inline' changed the ambient resources the program touches: before console (write), after nothing.
help: This invocation selected a pass boundary check requiring equal standard ambient resource/access-mode support. The before and after programs differ under that check. …
EXIT=1
```

同一程序 `opt::inline` → `EXIT=0`（DOT 5 行）。**这是两侧不对称**：C++ 侧的内联把 `console (write)` 这条环境资源弄丢了，Lang 侧没有。**不是 A4 那一族**（A4 是过近似误报，已撤回），是一条真不对称，**只报现象，不改遍**。

## 5. 与规格三类的对应

| 规格的类 | 本页的桶 | 数（141 格里） |
|---|---|---|
| rule order | （空） | **0** |
| a rule one side lacks | `missing-operator` 51 + `count-differing` 22 | **73** |
| a normalisation the comparison misses | `scaffolding` 68 + 写法归一 0 | **68** |
| —— | not-run | **0** |

**判词**：规格问"which of three it is"，读数给的是**两类 + 一个空类**。`fold` 的不同构主要是真缺规则（64/89），`cse` 的不同构其实是"算子相同、脚手架不同"（43/52），**没有一个格子是严格的 rule order**。所以论文若写"89 个程序 fold 不同、52 个 cse 不同"，**必须同时说 cse 那 52 个里 43 个不是改写差异**，否则读者会把两列当同一件事。

## 6. 与旧读数的关系

- 旧页（`readings-1204/rq3-o3/o3-opt-cases.csv`，树 `23a9ca7c9c`，比本尖落后若干笔）给的是 **275 支 / 268 支全 exit 0 / fold 179÷89 / cse 216÷52 / dce 268÷0**。本页**不重算那三行**，只取它数到 `no` 的 141 格去归因。
- 本尖上 **141 格全部跑得起来**（撤 A4 后），所以可归因格数就是 141，与旧读数的 141 同源。
- 本尖 `dce` 未重算（旧页 268÷0），本页只跑 `fold`/`cse`/`inline`。

## 7. 文件与复现

| 文件 | 内容 |
|---|---|
| `o3-cells-classified.csv` | 409 行 × 12 列（每格一行：verdict、sub、比较器原话、两侧节点/算子数、`only_left`/`only_right`/`op_diff`/`const_diff`、note） |
| `rows-after-a4-withdrawal.jsonl` | 撤 A4 后分类器的逐格原始输出（与 CSV 同源） |
| `rows.jsonl` | **撤 A4 之前**（A4 在的那枚装上）的逐格输出，留作对照；其中 33 格为 not-run |
| `cells.tsv` / `cells-after-a4-withdrawal.tsv` | 送进去的 409 格 / 被 A4 挡掉的那 33 格 |
| `classify-cells.mjs` | 归因脚本（本页自带，只读 DOT、不改量具；判法见 §1） |

```
# 构建机，树根为 cwd，装 out/latest
node classify-cells.mjs cells.tsv > rows-after-a4-withdrawal.jsonl      # 409 格，约 92 s
```

## 8. 限制

1. 归因按**算子清单 + 脚手架条数**判，**不判哪一侧对**（要判对错得逐节点 diff，本页没做）。
2. `rule order` 与"写法归一"两桶为 0：这是读数结论，也可能是判法太严（要求脚手架条数也相同才叫 rule order）；判法全在 `classify-cells.mjs` 里，可复核。
3. §4 那 1 格是**一侧**失败（C++ 侧），所以它连"两侧一致"都不成立，单列。
4. 全部在构建机上跑（非安静宿主），不计时。