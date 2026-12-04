# `RQ3-O3` 整图层：141 个不同构的格子按三类归因，以及 inline 那一行

**一句话**：在尖 `9c2d5f35a7` 上，`test/cases/opt` 的 275 支程序里，`fold` 与 `cse` 两侧不同构的 **141 个格子**（89 + 52）逐个归因：**62 个是"一侧缺一条规则"**（另一侧多出一个算子/函数、这一侧没有）、**59 个是"比较看不见的脚手架差异"**（算子清单逐条相同，差在 `ARGS`/`EXIT`/`GATE`/`BRCH`/`DATA` 这些脚手架与常量条数上）、**rule order 这一格是 0**；另有 **20 格在本尖上两侧都跑不起来**（`PassEffectContainment`/`PassInternalError`，两侧一致）。`inline` 那一行：268 格里 **195 同构（72.8%）**、56 缺规则、4 脚手架、13 跑不起来。

## 0. 身份

| 项 | 值 |
|---|---|
| 树/分支 | `D:\Projects\Camel-wt\cond-262`，`lane/d1204-208-numeric-readings` |
| 尖 | `6e1627ddb9`（基 = `9c2d5f35a7` = `origin/integration`，含 B 与 F1；本支差异全是读数页） |
| 构建机/装 | `tangshan88`，`out/latest`；sha256 前 16 **`3055838cbbb6`**；`build-info.json`：**`"config": "Release"`**、`revision a4cc158c02…`（本支尖，源码 = `9c2d5f35a7`）、`builtAt 2026-12-04T15:37:47+08:00` |
| 量具 | 仓里自己的 `test/tools/gir-dot.mjs#compareGirDotIsomorphic`（判"同构/不同构"，与旧计数同一函数）+ 本页的 `classify-cells.mjs`（只做归因，不改量具） |
| 输入 | `readings-1204/rq3-o3/o3-opt-cases.csv` 里数到 `no` 的 141 格 + `exit_ok=yes` 的 268 支程序各一格 `inline` |

## 1. 三类的判法（先写口径，数才可核）

每个格子跑两次：`camel <prog> std::cxx::<rule> std::gir std::nop` 与 `camel <prog> <rule>::opt std::gir std::nop`（`opt::fold`/`opt::cse`/`opt::inline`），两份 DOT 先交给仓里那个比较器，判不同构之后**再归因**：

| 类 | 判据（`classify-cells.mjs`） |
|---|---|
| **a rule one side lacks** | **算子清单不同**：节点类型为 `OPER`/`FUNC`/`CALL` 的标签多重集一边有、另一边没有（`only_left`/`only_right` 两列记名字与条数） |
| **rule order** | 算子清单多重集**完全相同**、且脚手架条数也相同 ⇒ 只差连法/次序（本尖上 0 个） |
| **a normalisation the comparison misses** | 算子清单相同，差的只有常量/算子名的**写法**（逐条能配成拼写变体）——本尖上 0 个；**加上**下一行那种"比较按节点签名数脚手架、本不该数"的（见 §3） |
| **scaffolding（第四类，不在规格的三类里）** | 算子清单**逐条相同**，但 `ARGS`/`EXIT`/`GATE`/`PORT`/`BRCH`/`DATA` 的条数不同 ⇒ 两种实现建图时脚手架不一样，**改写本身没有差别** |
| **not-run** | 两侧任一 `exit != 0` |

**为什么要有第四类**：规格的三类是按"哪一侧的规则不同"分的，但读数显示**大多数 `cse` 差异根本不在规则层**——算子清单逐条相同，差的是脚手架条数。把它硬塞进"rule order"会把"同一套改写、不同回数"说成"改写次序不同"，那是错的；所以单列，并在 §5 的对照表里说明它对应规格第 3 类（"比较看不见的差异"）。

## 2. `fold` 与 `cse`：141 格归因

| 规则 | 不同构格数 | 缺规则（kind 2） | 脚手架（kind 3） | rule order（kind 1） | 写法归一 | not-run |
|---|---|---|---|---|---|---|
| `fold`（`std::cxx::fold` vs `opt::fold`） | 89 | **55** | **24** | **0** | 0 | **10** |
| `cse`（`std::cxx::cse` vs `opt::cse`） | 52 | **7** | **35** | **0** | 0 | **10** |
| 合计 | **141** | **62** | **59** | **0** | **0** | **20** |

- **`rule order` = 0 是一个结论，不是没问**：141 个格子里，没有一个能做到"算子清单逐条相同、脚手架也相同、只差连法"。差异要么在算子层（62），要么在脚手架条数（59）。
- **两个规则的方向相反**：`fold` 主要是**缺规则**（55/89 = 62%：`fold` 一侧把某个算子折掉了、另一侧留着），`cse` 几乎全是**脚手架**（35/52 = 67%：算子清单一样，只是两侧建出的 `DATA`/`null`/`false` 条数不同）。**这直接回答"fold 与 cse 的 89/52 是同一类东西吗"——不是。**

### 2.1 `fold` 缺规则的具体算子（`only_right` = 只有 Lang 侧还留着）

| 算子/函数 | 格子数 | 读法 |
|---|---|---|
| `tensor:reshape` | **8** | C++ 侧 `fold` 把 reshape 折掉了，Lang 侧留着 |
| `:str/format` | **8** | 同上（`fill` 后的 format 链） |
| `:op/tag_is_null` + `:op/tag_null_value` | 3 + 3 | `??` 那族：C++ 侧折掉了空值分支，Lang 侧留着 |
| `:op/fill` | 3 | 同上 |
| `:op/enter` | 2 | 错误/空值两臂的 `:op/enter` 保留在 Lang 侧 |
| `:op/sub_l`、`:op/add_l` | 2 + 2 | 整数算术的常量折叠没发生 |

反向（`only_left`，只有 C++ 侧还留着）也有：`FUNC:u19 x2, :op/enter x1` 等（`e9/rc01_seed47.cml`）。

### 2.2 `cse` 的脚手架差异长什么样

`35` 个 `cse` 格子里，算子清单完全相同，差的是：

```
const_diff  DATA 2->7 ; false 0->1            // 无名 DATA 与 false 常量两侧条数不同
const_diff  null 1->2                          // 空值常量重复
const_diff  1.5 1->8                           // 同一个常量被复制了 8 份
const_diff  1.0 1->2
```

即**同一套 cse 改写，Lang 侧复制常量、C++ 侧共享**。比较器按 `type|shape|style|in|out` 数节点，所以把这些复制数成"不同构"。

## 3. `inline` 那一行（同一口径）

`std::cxx::inline` vs `opt::inline`，268 支程序：

| 结果 | 格数 | 占比 |
|---|---|---|
| 同构 | **195** | 72.8% |
| 缺规则（kind 2） | **56** | 20.9% |
| 脚手架（kind 3） | **4** | 1.5% |
| not-run | **13** | 4.9% |

缺规则的具体项（`only_left`/`only_right` 的头部）：`prelude::range_upto` 5、`prelude::__iter__` 5、`counted` 4、`prelude::to_array` 3、`k21` 3 —— **一侧把 `for`/迭代器展开成 `range_upto`/`__iter__`，另一侧留着 `counted`/`to_array`**；`x2 ` 的 `prelude::range_upto 2->0` 那类就是"Lang 侧内联后 range 展开、C++ 侧不展开"。

## 4. 20 格跑不起来：不是诊断用例，是两侧都被拒

10 个 `fold`/`cse` 格 + 13 个 `inline` 格在本尖上 `exit 1`，**两侧一致**。原文（`test/cases/opt/analysis/hot_functions.cml`，两侧同一条）：

```
error[RuntimeDiag::PassEffectContainment]: Pass 'std::cxx::fold' returned a program whose call site reaches past the type it declares: node 3 of graph 'opt::last_read_of_a_fault' (a call of 'array::any<Node>') declares uses var #0; the graph it runs touches any unknown; …
help: A call site carries the type of the function value it calls, and a pass can leave a body under a type that no longer covers it …
```

`test/cases/opt/defun/effect_place_after_inline.cml` 更重，`std::cxx::fold` 直接 `PassInternalError`。**这不是"程序本身是诊断用例"**（旧页那 7 个是），是**本尖上这两遍在这些程序上会吐出越界/内部错**——与 SUP-1 里 `macro-reads-config.cml` 被 `PassEffectContainment` 挡住是同一族。按要求只报现象，不改遍。

## 5. 与规格三类的对应

| 规格的类 | 本页的桶 | 数 |
|---|---|---|
| rule order | （空） | **0** |
| a rule one side lacks | `rule-lacks` | **62** |
| a normalisation the comparison misses | `scaffolding`（59）+ 写法归一（0） | **59** |
| —— | not-run | 20 |

**判词**：规格写"which of three it is"，读数给的答案是**两类 + 一个空类**：`fold` 的不同构主要是真缺规则（62 里有 55），`cse` 的不同构其实是"算子相同、脚手架不同"（59 里有 35），**没有一个格子是严格的 rule order**。所以论文若写"89 个程序 fold 不同、52 个 cse 不同"，**必须同时说 cse 那 52 个里 35 个不是改写差异**，否则读者会把两列当同一件事。

## 6. 与旧读数的关系

- 旧页（`readings-1204/rq3-o3/o3-opt-cases.csv`，树 `23a9ca7c9c`，比尖落后 56 笔）给的是 **275 支 / 268 支全 exit 0 / fold 179÷89 / cse 216÷52 / dce 268÷0**。
- 本页**不重算那三行**，只取它数到 `no` 的 141 格去归因；但**本尖上这 141 格里有 20 格两侧都跑不起来**（§4），所以本页的 121 个"可归因格"与原 141 格**不是同一批**——引用时要么写"141 格里 121 可归因"，要么写"本尖上 20 格被拒"。
- 本尖 `dce` 未重算（旧页 268÷0），本页只跑 `fold`/`cse`/`inline`。

## 7. 文件与复现

| 文件 | 内容 |
|---|---|
| `o3-cells-classified.csv` | 409 行 × 11 列（每格一行：verdict、比较器原话、两侧节点/算子数、`only_left`/`only_right`/`const_diff`、note） |
| `rows.jsonl` | 分类器的逐格原始输出（与 CSV 同源） |
| `cells.tsv` | 送进去的 409 个格子（141 个 `fold`/`cse` 不同构格 + 268 个 `inline` 格） |
| `classify-cells.mjs` | 归因脚本（本页自带，只读 DOT、不改量具；判法见 §1） |

```
# 构建机，树根为 cwd，装 out/latest
node classify-cells.mjs cells.tsv > rows.jsonl      # 409 格，约 75 s
```

## 8. 限制

1. 归因是**按算子清单 + 脚手架条数**判的，**不判哪一侧对**（要判对错得逐节点 diff，本页没做）。
2. 20 格 not-run（§4）使本页与旧 141 格不同源，引用时必须带上。
3. `rule order` 与"写法归一"两个桶为 0：这是读数结论，也可能是判法太严（要求脚手架条数也相同才叫 rule order）；判法全部写在 `classify-cells.mjs` 里，可复核。
4. 全部在构建机上跑（非安静宿主），不计时。