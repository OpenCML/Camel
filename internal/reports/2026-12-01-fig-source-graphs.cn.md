# 图 3 的源图：`fig_source_graphs.cml` 在当尖构建上的四份输出

决策者 `D-1201-105` 要核"论文第 3 章那张图画的就是编译器建的那张图"。本页是那份程序的四份输出（默认降低 / `--lowering ssa` × `std::gir` / `std::jgir canonical=true`）与一次运行，原文落在 `internal/reports/data/2026-12-01-fig-source-graphs/`。

## 一、环境与命令（四件套）

| 项 | 值 |
|---|---|
| 树 | **`f4eb960813743b8a4ef4ff8a5326d4e1941ef2ff`**（clean，`BUILD_EXIT=0`；`build-info`：`1412 source files, fingerprint a071d95b972d`）——**等于这一轮 fetch 到的当尖**（先前那份跑在 `bacf0efa…` 上、尖为 `10c6195f4f`，两次产物**逐字节相同**） |
| 二进制 | `$CAMEL_HOME/bin/camel` sha256 `17d1be904f1c5a70dd1ae8bff12c647f5897ee8c92f9ef7308ffd84d435094ea`（先前那份 `79e2dddb…`） |
| 机器 | 构建机 `88zjwei`，`/home/zjwei/camel-work/fvm-speed` |
| 程序 | 519 B，sha256 `6e8c8b28141ccf488498889816b390348ff7e2752c58b6ba9decbac9decca968`（**不进仓库**，按 `D-1201-105` 原文逐字写；`step` 与 `show` 的三条语句分行） |

五条命令原文（`CAMEL_HOME=/home/zjwei/camel-work/fvm-speed/out/latest`、`PATH=$CAMEL_HOME/bin:$PATH`）：

```
camel fig_source_graphs.cml std::gir                                    > 1-gir-default.dot
camel fig_source_graphs.cml --lowering ssa std::gir                     > 2-gir-ssa.dot
camel fig_source_graphs.cml 'std::jgir canonical=true'                  > 3-jgir-default.json
camel fig_source_graphs.cml --lowering ssa 'std::jgir canonical=true'   > 4-jgir-ssa.json
camel fig_source_graphs.cml std::nvm                                    > 5-nvm.out
```

五次 `rc = 0`，所有 `.err` 0 字节。

## 二、四份输出的身份（两两逐字节相同）

| 文件 | 大小 | sha256（前 16） | 结论 |
|---|---|---|---|
| `1-gir-default.dot` | 12 841 B / 192 行 | `698a841b642e3c1a` | — |
| `2-gir-ssa.dot` | 12 841 B / 192 行 | `698a841b642e3c1a` | **与 1 逐字节相同**（`cmp` IDENTICAL） |
| `3-jgir-default.json` | 22 819 B / 1 147 行 | `b6470ddab56f5f93` | — |
| `4-jgir-ssa.json` | 22 819 B / 1 147 行 | `b6470ddab56f5f93` | **与 3 逐字节相同**（`cmp` IDENTICAL） |
| `5-nvm.out` | 19 B / 7 行 | `fa5c83b4f4258a96` | — |

**这两处"逐字节相同"已定位：不是开关没生效，是这五个函数在两种降低下本就同形。** 验证方式（原文）：

```
$ camel --help | grep -i lowering   → 0 行      （--help 里完全没有这个开关，这本身是一处缺口）
$ camel --help | grep -i ssa        → 0 行
$ camel test/cases/consistency/entering/arm_cell.cml std::gir
  rc=0, stdout 33789 B（435 行 DOT）
$ camel test/cases/consistency/entering/arm_cell.cml --lowering ssa std::gir
  rc=1, stdout 0 B, stderr:
  error[SemanticDiag::LoweringNotImplemented]: --lowering ssa does not handle a `var` handed to a call
  that writes it through its `var` parameter yet: the `var` x.
    --> test/cases/consistency/entering/arm_cell.cml:40:9
cmp: DIFFER
```

⇒ **开关是活的**：它被 CLI 解析、进入 SSA 降低、并在遇到"`var` 经 `var` 形参写回"时给出专用拒绝诊断。这五个函数没有这种形状、也没有 arm 单元，所以两种降低同形。
两处**元层缺口**单列：① `--help` 不列 `--lowering`（CLI 文档缺）；② `arm_cell.cml` 这个形状今天在 SSA 降低下**只能被拒绝**（`LoweringNotImplemented`），不是图。

## 三、`std::nvm` 的输出（原文 7 行）

```
18
3
16
14
5
25
25
```

决策者的期望清单是 `9、3、16、14、25` 与 `show` 的两行。**第一行 `18` 是对的**：`app(f, 2)` = `f(2) + f(2)` = `9 + 9`。`show(5)` 内部打印 `5` 与 `25`，`main` 再打印它的返回值 `25` ⇒ 7 行齐、与程序语义一致。**期望清单里的 `9` 应为笔误。**

## 四、决策者要读的五点（按 DOT 原文判）

### 1. `abs` 里有没有 `JOIN`；两条臂各自的出口是哪个节点

**有。** `abs` 的图里有两个分支节点：

- `N0D`，`type="JOIN"`，`value_type="int"`，`span="2:33-2:59"`；
- `N0E`，`type="BRCH"`，`value_type="int"`。

两条臂：

- **真臂**（`0 - x`）：节点 `N10`（`:op/sub_l`），它以 `N10 -> N0D [0|0, WITH]` 进 JOIN，并且 `N0E -> N10 [0|0, CTRL]` —— 真臂的节点自己带 `CTRL`；
- **else 臂**（值是外面的 `x`）：**没有自己的节点**。参数端口 `N0A` 直接以 `N0A -> N0D [0|1, WITH]` 接进 JOIN 的第 1 输入 ⇒ **else 臂的"臂尾"就是参数端口 `N0A` 本身**，图上不会出现一个"else 臂的值节点"。

函数出口 `O04` 由 `N0D` 供值（`N0D -> O04 [0, EXIT]`）。

### 2. `pow2` 两个区域的状态端口与出口

`pow2` 里**只有一个区域节点**：`N16`（`LOOP while`，`span="3:27-3:58"`）。**DOT 里没有第二个区域节点**（本页第二节的 192 行原文里 `type="LOOP"` 只出现一次）。

它的输入与出口：

- `N15 -> N16 [0|0, WITH]` —— 循环体结果（`:op/mul_l`）；
- `N13 -> N16 [0|1, WITH]` —— 继续条件（`:op/lt_l`）；
- `N19 -> N16 [0|2, WITH]` —— **状态端口**；
- `N12 -> N16 [0|0, NORM]` —— 初值 `1`；
- 出口：`N16 -> O05 [0, EXIT]`。

**状态端口 `N17` / `N18` / `N19` 在这份 DOT 里被三条边引用，却没有节点定义行**：

- `N17 -> N13 [0|0, NORM]`（`:op/lt_l` 的第 0 输入）；
- `N18 -> N15 [0|0, NORM]`（`:op/mul_l` 的第 0 输入）；
- `N19 -> N16 [0|2, WITH]`。

全文搜 `N17 [`、`N18 [`、`N19 [` 均无命中 ⇒ **画出来的图引用了三个不存在的节点**。这就是"状态端口在图上看不见"的直接原因，属于**绘图/导出侧的缺陷**，已单列（见第六节）。

### 3. `step` 在默认降低下有没有变量单元的节点

**没有变量单元节点。** `step` 的全部节点：`N1A`（参数 `x`）、`N1B`（常量 `1`）、`N1C`（`:op/copy`）、`N1D`（`:op/add_l`）、`N1E`（常量 `2`）、`N1F`（`:op/mul_l`）、`N20`（`:op/add_l`）、`O06`（出口）。

- `var y = x + 1` 落成 `N1C`（`:op/copy`，输入是常量 `1`）与 `N1D`（`:op/add_l`，输入 `x` 与 `N1C`）；
- `y = y * 2` **没有第二处 `copy`**：`N1F`（`:op/mul_l`）的结果直接进 `N20`（`:op/add_l`，另一输入是 `x`）。

⇒ 默认降低里"变量"这件事没有独立节点，只有**一处** `:op/copy`；第二次赋值不留痕。

另：`N1B`（常量 `1`）**没有 `origin`/`span`/`srcfile` 属性**（其余数据节点都有），是导出侧的一处不一致。

### 4. `show` 里两个 `println` 之间是什么边；出口是不是 `GATE`、`GATE` 的 `Ctrl` 输入接了哪几个节点

- 两个 `println`：`N22`（`span="10:4-10:11"`）与 `N24`（`span="12:4-12:11"`）；
- **它们之间是一条 `ORDER` 边**：`N22 -> N24 [label="ORDER", type="ORDER"]`；
- **出口是 `GATE`**：`N25`，`type="GATE"`，`N25 -> O07 [0, EXIT]`；
- **`GATE` 的三个输入全是 `NORM`，没有 `CTRL` 边**：
  - `N23 -> N25 [1|0, NORM]` —— 值（`:op/mul_l`）
  - `N22 -> N25 [0|1, NORM]` —— 第一个 `println`
  - `N24 -> N25 [0|2, NORM]` —— 第二个 `println`

**对照 `main` 里的 `GATE`（`N36`）**：`N35 -> N36 [0|0, NORM]` **与** `N35 -> N36 [0|0, CTRL]` 两条都有。⇒ **同一个节点类型在两处形状不同**（一处有 `CTRL`、一处没有），这一点请决策者看一眼：若 `GATE` 的 `CTRL` 是可选的"值/效应合并"表达，两处形状不同需要有人说明；若它是必需的，`show` 这处就是缺边。

## 五、其余观察（供画图时避开）

- `main` 里每个 `println` 与调用之间都有 `ORDER` + `SYNC` + `CTRL` 三类边，`show` 里则只有 `ORDER`（`N22 -> N24`）——**两处效应排序的表达不同形**；
- `app` 的 `g(x)` 走 `CALL`（`N07`）与 `N05 -> N07 [0|0, WITH]`，`f(x)` 走 `FUNC`（`N08`）；两者在图上不是同一类节点，画图时别画成对称的两半。

## 六、单列：三处导出/绘图侧问题（不是这次要的那张图的内容缺陷）

1. **`pow2` 的三个状态端口（`N17`/`N18`/`N19`）被引用但没有节点定义行** ⇒ 图上引用了不存在的节点；
2. **`show` 的 `GATE` 没有 `CTRL` 边**，而 `main` 的 `GATE` 有 ⇒ 同类型两处形状不同；
3. **`step` 的常量节点 `N1B` 缺 `origin`/`span`/`srcfile`** ⇒ 同一张图里数据节点属性不一致；
4. **同一份图在两种渲染上不一致**：`std::gir` 的 DOT 里 `N17`/`N18`/`N19` 被三条边引用而没有定义行（上文第 2 点），而 `std::jgir` 的 JSON 里**这三个 id 一个都没有**（每个图的 id 形如 `"id": "n0"`，该图最大只到 `n16`），**那三条边在 JSON 里也不存在** ⇒ 不是"端口被省略显示"，是**两条导出路径对同一张图给出了不同的节点/边集合**。

## 七、`std::gir` 原文（默认降低，192 行）

```dot
digraph GraphIR {
    subgraph cluster_F01 {
        label="main";
        subgraph cluster_F02 {
            label="f";
            F02 [label="ARGS", type="ARGS"];
            O02 [label="EXIT", type="EXIT"];
            N00 [label="x", type="PORT", param_name="x", param_kind="normal", param_index="0", value_type="int", origin=5, span="0:7-0:13", srcfile="fig_source_graphs.cml"];
            N01 [label="1", type="DATA", origin=8719, span="0:36-0:37", srcfile="fig_source_graphs.cml", value_type="int"];
            N02 [label=":op/add_l", type="OPER", origin=8720, span="0:34-0:35", srcfile="fig_source_graphs.cml", value_type="int"];
            N03 [label="3", type="DATA", origin=8721, span="0:41-0:42", srcfile="fig_source_graphs.cml", value_type="int"];
            N04 [label=":op/mul_l", type="OPER", origin=8722, span="0:39-0:40", srcfile="fig_source_graphs.cml", value_type="int"];
            F02 -> N00 [label="0", type="NORM_PORT"];
            N04 -> O02 [label="0", type="EXIT"];
            N00 -> N02 [label="0|0", type="NORM"];
            N01 -> N02 [label="0|1", type="NORM"];
            N02 -> N04 [label="0|0", type="NORM"];
            N03 -> N04 [label="0|1", type="NORM"];
        }
        subgraph cluster_F03 {
            label="app";
            F03 [label="ARGS", type="ARGS"];
            O03 [label="EXIT", type="EXIT"];
            N05 [label="g", type="PORT", param_name="g", param_kind="normal", param_index="0", value_type="(v: int) => int", origin=26, span="1:9-1:27", srcfile="fig_source_graphs.cml"];
            N06 [label="x", type="PORT", param_name="x", param_kind="normal", param_index="1", value_type="int", origin=35, span="1:29-1:35", srcfile="fig_source_graphs.cml"];
            N07 [label="CALL", type="CALL", origin=8725, span="1:53-1:57", srcfile="fig_source_graphs.cml", value_type="int"];
            N08 [label="f", type="FUNC", origin=8727, span="1:60-1:64", srcfile="fig_source_graphs.cml", value_type="int"];
            N09 [label=":op/add_l", type="OPER", origin=8728, span="1:58-1:59", srcfile="fig_source_graphs.cml", value_type="int"];
            F03 -> N05 [label="0", type="NORM_PORT"];
            F03 -> N06 [label="1", type="NORM_PORT"];
            N09 -> O03 [label="0", type="EXIT"];
            N05 -> N07 [label="0|0", type="WITH"];
            N06 -> N07 [label="0|0", type="NORM"];
            N06 -> N08 [label="1|0", type="NORM"];
            N07 -> N09 [label="0|0", type="NORM"];
            N08 -> N09 [label="0|1", type="NORM"];
        }
        subgraph cluster_F04 {
            label="abs";
            F04 [label="ARGS", type="ARGS"];
            O04 [label="EXIT", type="EXIT"];
            N0A [label="x", type="PORT", param_name="x", param_kind="normal", param_index="0", value_type="int", origin=63, span="2:9-2:15", srcfile="fig_source_graphs.cml"];
            N0B [label="0", type="DATA", origin=8731, span="2:40-2:41", srcfile="fig_source_graphs.cml", value_type="int"];
            N0C [label=":op/lt_l", type="OPER", origin=8732, span="2:38-2:39", srcfile="fig_source_graphs.cml", value_type="bool"];
            N0D [label="JOIN", type="JOIN", origin=8734, span="2:33-2:59", srcfile="fig_source_graphs.cml", value_type="int"];
            N0E [label="BRCH", type="BRCH", origin=8733, span="2:33-2:59", srcfile="fig_source_graphs.cml", value_type="int"];
            N0F [label="0", type="DATA", origin=8737, span="2:47-2:48", srcfile="fig_source_graphs.cml", value_type="int"];
            N10 [label=":op/sub_l", type="OPER", origin=8738, span="2:49-2:50", srcfile="fig_source_graphs.cml", value_type="int"];
            F04 -> N0A [label="0", type="NORM_PORT"];
            N0D -> O04 [label="0", type="EXIT"];
            N0A -> N0C [label="0|0", type="NORM"];
            N0B -> N0C [label="0|1", type="NORM"];
            N10 -> N0D [label="0|0", type="WITH"];
            N0A -> N0D [label="0|1", type="WITH"];
            N0E -> N0D [label="0|0", type="NORM"];
            N0C -> N0E [label="0|0", type="NORM"];
            N0F -> N10 [label="0|0", type="NORM"];
            N0A -> N10 [label="1|1", type="NORM"];
            N0E -> N10 [label="0|0", type="CTRL"];
        }
        subgraph cluster_F05 {
            label="pow2";
            F05 [label="ARGS", type="ARGS"];
            O05 [label="EXIT", type="EXIT"];
            N11 [label="n", type="PORT", param_name="n", param_kind="normal", param_index="0", value_type="int", origin=97, span="3:10-3:16", srcfile="fig_source_graphs.cml"];
            N12 [label="1", type="DATA", origin=8741, span="3:36-3:37", srcfile="fig_source_graphs.cml", value_type="int"];
            N13 [label=":op/lt_l", type="OPER", origin=8744, span="3:46-3:47", srcfile="fig_source_graphs.cml", value_type="bool"];
            N14 [label="2", type="DATA", origin=8747, span="3:57-3:58", srcfile="fig_source_graphs.cml", value_type="int"];
            N15 [label=":op/mul_l", type="OPER", origin=8748, span="3:55-3:56", srcfile="fig_source_graphs.cml", value_type="int"];
            N16 [label="LOOP while", type="LOOP", origin=8749, span="3:27-3:58", srcfile="fig_source_graphs.cml", value_type="int"];
            F05 -> N11 [label="0", type="NORM_PORT"];
            N16 -> O05 [label="0", type="EXIT"];
            N17 -> N13 [label="0|0", type="NORM"];
            N11 -> N13 [label="0|1", type="NORM"];
            N18 -> N15 [label="0|0", type="NORM"];
            N14 -> N15 [label="0|1", type="NORM"];
            N15 -> N16 [label="0|0", type="WITH"];
            N13 -> N16 [label="0|1", type="WITH"];
            N19 -> N16 [label="0|2", type="WITH"];
            N12 -> N16 [label="0|0", type="NORM"];
        }
        subgraph cluster_F06 {
            label="step";
            F06 [label="ARGS", type="ARGS"];
            O06 [label="EXIT", type="EXIT"];
            N1A [label="x", type="PORT", param_name="x", param_kind="normal", param_index="0", value_type="int", origin=125, span="4:10-4:16", srcfile="fig_source_graphs.cml"];
            N1B [label="1", type="DATA", value_type="int"];
            N1C [label=":op/copy", type="OPER", origin=8752, span="5:16-5:17", srcfile="fig_source_graphs.cml", value_type="int"];
            N1D [label=":op/add_l", type="OPER", origin=8753, span="5:14-5:15", srcfile="fig_source_graphs.cml", value_type="int"];
            N1E [label="2", type="DATA", origin=8755, span="6:12-6:13", srcfile="fig_source_graphs.cml", value_type="int"];
            N1F [label=":op/mul_l", type="OPER", origin=8756, span="6:10-6:11", srcfile="fig_source_graphs.cml", value_type="int"];
            N20 [label=":op/add_l", type="OPER", origin=8758, span="7:13-7:14", srcfile="fig_source_graphs.cml", value_type="int"];
            F06 -> N1A [label="0", type="NORM_PORT"];
            N20 -> O06 [label="0", type="EXIT"];
            N1B -> N1C [label="0|0", type="NORM"];
            N1A -> N1D [label="0|0", type="NORM"];
            N1C -> N1D [label="0|1", type="NORM"];
            N1D -> N1F [label="0|0", type="NORM"];
            N1E -> N1F [label="0|1", type="NORM"];
            N1F -> N20 [label="0|0", type="NORM"];
            N1A -> N20 [label="1|1", type="NORM"];
        }
        subgraph cluster_F07 {
            label="show";
            F07 [label="ARGS", type="ARGS"];
            O07 [label="EXIT", type="EXIT"];
            N21 [label="x", type="PORT", param_name="x", param_kind="normal", param_index="0", value_type="int", origin=159, span="9:10-9:16", srcfile="fig_source_graphs.cml"];
            N22 [label=":io/println", type="OPER", origin=8761, span="10:4-10:11", srcfile="fig_source_graphs.cml", value_type="int"];
            N23 [label=":op/mul_l", type="OPER", origin=8763, span="11:14-11:15", srcfile="fig_source_graphs.cml", value_type="int"];
            N24 [label=":io/println", type="OPER", origin=8765, span="12:4-12:11", srcfile="fig_source_graphs.cml", value_type="int"];
            N25 [label="GATE", type="GATE", value_type="int"];
            F07 -> N21 [label="0", type="NORM_PORT"];
            N25 -> O07 [label="0", type="EXIT"];
            N21 -> N22 [label="0|0", type="NORM"];
            N21 -> N23 [label="1|0", type="NORM"];
            N21 -> N23 [label="1|1", type="NORM"];
            N23 -> N24 [label="0|0", type="NORM"];
            N22 -> N24 [label="ORDER", type="ORDER"];
            N23 -> N25 [label="1|0", type="NORM"];
            N22 -> N25 [label="0|1", type="NORM"];
            N24 -> N25 [label="0|2", type="NORM"];
        }
        O01 [label="EXIT", type="EXIT"];
        N26 [label="Function(graph=f, tupleSlots=0)", type="DATA", origin=8716, span="0:0-0:44", srcfile="fig_source_graphs.cml", value_type="(x: int) => int pure"];
        N27 [label="2", type="DATA", origin=8770, span="15:34-15:35", srcfile="fig_source_graphs.cml", value_type="int"];
        N28 [label="app", type="FUNC", origin=8771, span="15:27-15:36", srcfile="fig_source_graphs.cml", value_type="int"];
        N29 [label=":io/println", type="OPER", origin=8772, span="15:19-15:26", srcfile="fig_source_graphs.cml", value_type="int"];
        N2A [label="-3", type="DATA", origin=8775, span="15:52-15:54", srcfile="fig_source_graphs.cml", value_type="int"];
        N2B [label="abs", type="FUNC", origin=8776, span="15:48-15:55", srcfile="fig_source_graphs.cml", value_type="int"];
        N2C [label=":io/println", type="OPER", origin=8777, span="15:40-15:47", srcfile="fig_source_graphs.cml", value_type="int"];
        N2D [label="10", type="DATA", origin=8780, span="15:72-15:74", srcfile="fig_source_graphs.cml", value_type="int"];
        N2E [label="pow2", type="FUNC", origin=8781, span="15:67-15:75", srcfile="fig_source_graphs.cml", value_type="int"];
        N2F [label=":io/println", type="OPER", origin=8782, span="15:59-15:66", srcfile="fig_source_graphs.cml", value_type="int"];
        N30 [label="4", type="DATA", origin=8785, span="15:92-15:93", srcfile="fig_source_graphs.cml", value_type="int"];
        N31 [label="step", type="FUNC", origin=8786, span="15:87-15:94", srcfile="fig_source_graphs.cml", value_type="int"];
        N32 [label=":io/println", type="OPER", origin=8787, span="15:79-15:86", srcfile="fig_source_graphs.cml", value_type="int"];
        N33 [label="5", type="DATA", origin=8790, span="15:111-15:112", srcfile="fig_source_graphs.cml", value_type="int"];
        N34 [label="show", type="FUNC", origin=8791, span="15:106-15:113", srcfile="fig_source_graphs.cml", value_type="int"];
        N35 [label=":io/println", type="OPER", origin=8792, span="15:98-15:105", srcfile="fig_source_graphs.cml", value_type="int"];
        N36 [label="GATE", type="GATE", value_type="int"];
        N36 -> O01 [label="0", type="EXIT"];
        N26 -> N28 [label="0|0", type="NORM"];
        N27 -> N28 [label="0|1", type="NORM"];
        N28 -> N29 [label="0|0", type="NORM"];
        N28 -> N29 [label="0|0", type="CTRL"];
        N28 -> N29 [label="SYNC", type="SYNC"];
        N2A -> N2B [label="0|0", type="NORM"];
        N2B -> N2C [label="0|0", type="NORM"];
        N29 -> N2C [label="0|0", type="CTRL"];
        N28 -> N2C [label="ORDER", type="ORDER"];
        N29 -> N2C [label="ORDER", type="ORDER"];
        N29 -> N2C [label="SYNC", type="SYNC"];
        N2D -> N2E [label="0|0", type="NORM"];
        N2C -> N2E [label="0|0", type="CTRL"];
        N2C -> N2E [label="SYNC", type="SYNC"];
        N2E -> N2F [label="0|0", type="NORM"];
        N2E -> N2F [label="0|0", type="CTRL"];
        N28 -> N2F [label="ORDER", type="ORDER"];
        N2C -> N2F [label="ORDER", type="ORDER"];
        N2E -> N2F [label="SYNC", type="SYNC"];
        N30 -> N31 [label="0|0", type="NORM"];
        N31 -> N32 [label="0|0", type="NORM"];
        N2F -> N32 [label="0|0", type="CTRL"];
        N28 -> N32 [label="ORDER", type="ORDER"];
        N2F -> N32 [label="ORDER", type="ORDER"];
        N2F -> N32 [label="SYNC", type="SYNC"];
        N33 -> N34 [label="0|0", type="NORM"];
        N32 -> N34 [label="0|0", type="CTRL"];
        N28 -> N34 [label="ORDER", type="ORDER"];
        N32 -> N34 [label="ORDER", type="ORDER"];
        N32 -> N34 [label="SYNC", type="SYNC"];
        N34 -> N35 [label="0|0", type="NORM"];
        N34 -> N35 [label="0|0", type="CTRL"];
        N28 -> N35 [label="ORDER", type="ORDER"];
        N34 -> N35 [label="SYNC", type="SYNC"];
        N35 -> N36 [label="0|0", type="NORM"];
        N35 -> N36 [label="0|0", type="CTRL"];
        N35 -> N36 [label="SYNC", type="SYNC"];
    }
    O00 [label="EXIT", type="EXIT"];
    N37 [label="Function(graph=main, tupleSlots=0)", type="DATA", origin=8766, span="15:0-15:116", srcfile="fig_source_graphs.cml", value_type="() => int"];
    N38 [label="CALL", type="CALL", value_type="int"];
    N38 -> O00 [label="0", type="EXIT"];
    N37 -> N38 [label="0|0", type="WITH"];
}
18
3
16
14
5
25
25
```

`--lowering ssa` 的那份与上面逐字节相同（见第二节），不再重贴；`std::jgir canonical=true` 的 JSON 两份在 `data/` 目录下同名文件里（各 1 147 行），本页不重贴正文——原文以文件为准。
