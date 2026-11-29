# A5 设计：递归的被调函数与数据决定轮数的循环过 `split` 与 `transpose`

- 状态：设计页，待决策者审定。只读调查，不改源码、不构建；行号对 `fsh-dev` 尖 `65d83186a8`（2026-11-29）。
- 上级计划：`internal/plans/2026-11-30-native-autodiff.cn.md` 的 A5。读数来源：`internal/reports/2026-11-30-library-autodiff-coverage.cn.md`（下称"覆盖读数"，R1–R9 沿用它的编号）。
- 依据：`docs/design/program-transforms/README.cn.md`（下称"设计"）4.1–4.4、6；`docs/design-principles.cn.md` 3.1、3.10、9.9；`docs/design/repetition/README.cn.md`。
- 标记：【读码】是读源码得出的；【推断】是没读到直接证据、由读到的东西推出的；不标的是本页的设计决定。

## 0. 结论

1. **数据决定轮数的重复在库里只有一种形态：`LOOP`。** 尾递归在 `jvp` 提升被调函数时先改写成与它等价的 `while` 循环；此后 `split` 只认循环：前向一半跑原来的轮数，`LOOP` 多一个收集槽，每轮收一个残差元组（磁带，长度就是轮数）；线性一半是**遍历磁带的 `for` 循环**，轮数取磁带长度，不再有条件；`transpose` 沿用现成的"倒着走 `range(n-1, -1, -1)`、逐轮 `idx_arr` 取残差"。输出图里没有递归、没有回传闭包串，不新增节点种类。
2. **不照抄引擎。** 引擎让每次调用返回 (值, 回传闭包)，递归调用的回传被外层闭包捕获；导出器再把这串闭包展开成成对的 ONNX `Loop`，逐轮从 `a_0` 重算状态（O(n²)）。库走值磁带：9.9 要求残差是值，闭包串的反向是深度为轮数的非尾递归，转置它要在图里写运行期的 `transforms:transpose`，导出器也降不下去。
3. **现有骨架差六处**：`jvp` 不提升 `while` 的条件区（R4 内部错的根因）；循环切割只认一个状态、`for`、无条件区；循环切割和分支切割的前向一半都不声明 `with` 与捕获端口（R1 的 "a port" 就是它）；半边拷贝遇到不在出口的分支就拒绝；`split` 遇到臂里的递归调用只会说"这个被调的切割还没做"；变换造的图在 `GraphDraftGroup::encode` 里不问提交检查的效应与顺序两问。
4. **非尾的线性递归**（`control_flow_grad.cml` 的 `power`、`walk`）在 A5 主线里按名拒绝（新原因 `recursion`），A5b 再做成"下降循环 + 上升循环"；**树形递归与互递归拒绝**。树形递归是唯一要问负责人的事（§12）：按重复设计，`reduce`、`scan` 就是二分递归。
5. **规模**：主线（第 1–8 项）约 1060–2160 行 C++，高于计划 800–1800 的上沿，多出来的是两处 `with` 端口缺陷和提交检查挂钩；效应进循环体 150–300 行；A5b 300–500 行。全部【推断】。
6. **主例验收依赖 A1–A4**（§7）。A5 自己先用不依赖它们的探针分段验收（§9）。

## 1. 现状

### 1.1 库停在哪里

| 墙 | 抛出处 | 根因 |
|---|---|---|
| R2：结构体权重经 `with` 进递归被调，`jvp` 整句回退、无构造名 | `jvp_operator.cpp:228-234` | A2 的范围：`jvp` 把 `with` 端口的切线当零（`jvp.cpp:1791-1808`）【读码】；结构体这一步为什么连构造名都没有，没追 |
| R4：`while` 的提升图过不了封装检查（"state 0 is a 'float' in the condition and a '(float, float)' in the body"） | 检查在 `loop.cpp:336-346` | 先建端口的预处理只给 `LoopBody` 区域的端口建对子（`jvp.cpp:1671-1716`，判据在 `:1674`），条件区的端口由一般遍历按旧类型拷贝；`:3356-3372` 的"读到对子就拒绝"检查原图的输入，而原图端口的拷贝不是对子，所以既没拒绝也没改型【读码 + 推断：条件区端口落到哪条拷贝分支没跟到底】 |
| R1：递归被调过不了 `split`，"a port" | `split_internal.h:531-535` | 递归函数的出口是分支的 `JOIN`，走 `cutBranchGraph`（`split.cpp:1425`）；它的前向一半只声明普通端口（`:1500` 起），不调 `addWithPorts`/`addCapturePorts`——只有直线层调（`split.cpp:2416-2423`）——于是读 `with` 权重就是"不是图的参数的端口"【读码】。`cutLoopGraph` 同样不声明（`split_loop_cut.cpp:512` 起）【读码】 |
| R1 之后的下一堵 | `split_internal.h:785-799` | 臂里的自调用是"答对子的调用"，分支与循环体的半边没有 `calleeCuts`，按"这个被调的切割在这里没做"拒绝【读码】 |
| 即使给了 `calleeCuts` | — | 线性一半要调递归调用的 `lin`，它只在递归臂里存在；分支切割跨切口的只有全部值参数加条件（`split.cpp:1432-1452`）【读码】 |
| 循环切割 | `split_loop_cut.cpp` | 已有收集槽拒绝（`:120`），条件区拒绝（`:130`），只认一个状态（`:146`），只认两个输入（`:459`），循环只能是出口链下的那一格（`split.cpp:1767-1844`），每个函数一格【读码】 |
| 体内有分支 | `split_internal.h:425-437` | 半边拷贝遇到 `BRCH`/`JOIN` 就拒绝；分支只能在出口【读码】 |

`transpose` 这边不缺：遍历数组的 `LOOP` 倒着走（`walk.cpp:2957` 起，倒序 `range` 在约 `:3015-3075`），读到循环外的线性输入走"逃逸"通道、成为反向循环的额外状态（`:3438-3660`），结构体余切逐成员相加（`walkmachinery.cpp:235-280`）【读码】。它对 `while` 是"重跑控制数轮数、条件读状态就拒绝"（约 `:3100-3150`）【读码】，本设计之后用不到。

### 1.2 引擎怎么做

- **递归**：`ForwardRewrite::followFunctionValues`（`pullback.cpp:1633`）遇到已在环上的函数就记下递归、把递归调用留作调用（`:1655-1662`）；每个可微调用返回 (值, 回传)，递归调用的回传被外层闭包捕获，所以尾递归 `iterate` 的前向是"返回 (值, 回传闭包) 的线性递归"【读码 + `ort_grad_loop.cml` 头注】。
- **循环**：`rewriteLoop`（`:2552`）给 `LOOP` 加收集槽，**一个残差一槽**；体的回传不读残差时收常数 1 计轮；反向是普通 `LOOP`，状态首位是轮次下标，倒序读各槽（`:2108-2320`，`LoopBodyPlan` 在 `:871-922`）【读码】。
- **导出**：`exporter.cpp:2382-2422` 把线性递归 `f(a) = E(a, if c(a) then E'(a, f(step(a))) else B(a))` 展开成三段——一个 `Loop` 找出 `a_n` 与 `n`，算 `V_n`，再一个 `Loop` 倒序应用 `E`，每轮的 `a_i` 由内层计数 `Loop` 从 `a_0` 重算（原注释："no tape: the cost is quadratic in n"）；结果里的回传闭包作为导出期的值展开【读码】。尾递归另有一条路（`:1084-2380`）。
- 所以 `ort_grad_loop.cml` 头注说的 "unrolls it into paired Loops" 是导出器对引擎闭包串做的事，引擎的求导图里本来没有 `Loop`。

### 1.3 为什么不走闭包串

库也能走：分支切割改成每臂各造一个 `lin`，递归调用的 `lin` 作为臂内残差，`transpose` 遇到调用闭包端口时写 `transforms:transpose(v)`（`walk.cpp:4163-4250` 已有）。不取，理由：

- 9.9 说循环的残差"是值，不是闭包"，`vjp` 的"输出图里没有回传闭包"；
- 反向是非尾递归，深度等于轮数，受 `--max-recursion-depth` 限；
- 每层一次运行期转置调用，导出器没有它的降级；
- 只有每臂各造 `lin` 才成立，等于给分支层又引入一套闭包形态。

循环形态是 O(n) 的值磁带，反向本身是循环，ONNX 上就是 `Loop` 的 scan 输出加一个反向 `Loop`。

## 2. 总体形状：用主例走一遍

`iterate`（`ort_grad_loop.cml`）：

```camel
with <m: P>
func iterate(i: int, n: int, v: f32[...]) => f32[...] {
    return if i >= n then v else iterate<m>(i + 1, n, tanh(v @ m.w) + v * 0.5)
}
```

**一、`jvp` 提升前改写成循环**（§3.2；内部图 `loop_of_iterate`，签名不变）：自调用里原样传回的形参（`n`、`m`）是不变量，其余（`i`、`v`）是状态。

```camel
let (i1, v1) = loop i1 = i, v1 = v while !(i1 >= n) do (i1 + 1, tanh(v1 @ m.w) + v1 * 0.5)
return v1
```

**二、`jvp` 照常提升这个循环**：`v` 的状态成为对子 `(f32[...], f32[...])`，`i` 无切空间不配对；条件区读 `i`、`n`（§3.1 修好之后读到对子也只经值投影）。

**三、`split` 切成两半**（§4.1）：

```camel
// 前向一半（with <m>）：同样的轮数，状态只有值，多一个收集槽
let w = m.w                                      // 只依赖不变量，外提到循环前
let (i1, v1, tape) = loop i1 = i, v1 = v while !(i1 >= n)
    do ((i1 + 1, tanh(z) + v1 * 0.5), (v1, z, shape(v1), ...))   where z = v1 @ w
return (v1, lin)                                 // lin 的闭包：w、shape(w)、tape
// 线性一半 lin(dv, dm)：遍历磁带，轮数 = len(tape)
let dv1 = loop d = dv for r in tape do jvp_tanh(r.z, dz) + d * 0.5
          where dz = matmul_stated(d, w, r.sv, sw) + matmul_stated(r.v, dm.w, r.sv, sw)
return dv1
```

（三、四两段是示意，`where`、`let … in` 不是 Camel 写法。磁带成员是线性一半实际读到的本轮值，确切名单由 `jvp.cml` 的规则决定。`dm` 在签名里的位置由 A2 定。）

**四、`transpose(lin)`**（§5）：

```camel
let (c, acc_dm) = loop c = ct, a = zero(dm) for k in range(len(tape) - 1, -1, -1)
    do let r = tape[k] in (本轮体的转置：c 与 a 的更新)
return (..., c, acc_dm)                          // dm 的余切是逃逸通道累加出来的
```

`loss_a` 本身是直线加一个调用：它的前向一半调 `split_of_jvp_of_iterate_forward`，`lin` 调 `lin_iterate`；转置后对 `lin_iterate` 写 `transforms:transpose(v)`（现状，不是 A5 引入，见 §10 第 9 条）。`loss_b` 只多一件事：循环体里有分支（§4.2）。

## 3. `jvp`

### 3.1 `while`/`for … while` 的条件区（第 2 项，修 R4）

- `jvp.cpp:1671-1716` 的预处理同样处理 `LoopCond` 区域：条件区的每个状态端口按状态的提升类型建端口（对子或原值），对子端口在条件区里建 `TupleIndex 0/1` 两个投影，登记进 `valueOf`/`tangentOf`——与体区端口同一段代码，判据 `:1674` 改为两种区域都收。
- 删掉 `:3356-3372` 的 `readsAPair` 拒绝：读状态都经值投影，条件区永远只读值。条件区的端口就是这些拷贝（`:3340-3352` 已按拷贝建端口表）。
- 条件的结果是 `bool`，没有切线；轮数只由值决定，提升不改变轮数。
- 读数：`REINTERP jvp` 行对带条件的循环加 `cond=lifted`。

### 3.2 尾递归在提升时改写成循环（第 5 项）

新文件 `src/stdlib/transforms/tail_loop.{h,cpp}`，一个原始图上的辅助：`tailLoopOf(graph, program)`，认出来就造一张同签名的 `loop_of_<f>`，否则什么都不做。在 `liftGraph`（`jvp.cpp:565`）开头调用：认出来就提升改写后的图，名字、`source`（以及读数里的 `liftedFrom`）仍是原函数的；被调函数（`:1569-1588`）与入口两条路都经过 `liftGraph`，所以一处挂钩。

**认定**（都满足才改写）：

1. 出口（去掉只转发的 `GATE`，`valueBehindGates`）是一个 `JOIN`，它的 `BRCH` 两条臂、选择子是 `bool`（`if`）。臂是区域形态，即 `jvp` 读的形态（`jvp.cpp:1460-1482`）【读码】。
2. 图里恰有一个 `FUNC` 节点以本图为被调，在臂 R 里，且 R 的结果（去 `GATE`）就是这个调用——尾位置；另一臂 B 里没有自调用。
3. 没有效应骨架：没有节点带控制、顺序、同步输入，`GATE` 都不等语句（第 10 项之后放开，见 §5.3）。
4. 普通形参与 `with` 形参逐个看自调用的实参：实参就是该形参自己的端口 → 不变量；否则 → 状态，按形参顺序排。

不满足任何一条就不改写，照现状提升为递归（`state.callees` 先登记再提升，自调用接到正在建的提升图上，`jvp.cpp:1569-1588`【读码】），由 `split` 在 §4.3 按名拒绝。读数：`REINTERP jvp function=<f> tail=loop states=<k> invariants=<m>`；没改写时 `tail=no why=<第几条不满足>`。

**构造**（建在一个以 `state.program` 为底的 `GraphDraftGroup` 里，`LiftState` 持有它的程序到提升结束）：

- 端口同原图（普通、`with`、捕获）。
- 区域 0：只读不变量、不读任何状态形参的节点抄一次。
- `LOOP`：`While`，普通输入是各状态形参的端口（初值），k 个状态。
  - 条件区：端口 `s_0 … s_{k-1}`；抄 `BRCH` 选择子的计算（状态形参映到端口，不变量映到区域 0 的拷贝）；R 是 `then` 臂时结果就是选择子，是 `else` 臂时取反（布尔取反的算子编号按前端给 `!` 写的那个，【推断】有）。
  - 体区：端口同上；抄自调用里**改变了的**实参的计算；k = 1 时结果是那个值，否则是 k 元组。
  - `with` 输入：体结果、条件结果、轮次端口。布局以 `LoopView` 的读法为准（`loop.h` 头注："the results of its regions (the body's, the condition's) and the round port"）【读码】。
- 循环之后：k > 1 时每个状态一个 `TupleIndex`；抄 B 臂的结果计算（状态形参映到这些投影），它就是新图的出口。
- 区域 0 里同时被条件、体、B 读的纯节点在各处各抄一份（第 3 条保证纯）。
- 节点的 origin 照抄源节点，诊断仍指回用户写的行。

**为什么放在 `jvp`，不放在 `split`**：放在 `split` 有两种做法，都比这个差。在 `split` 里改写已提升的图，要自己造成对的循环状态，重复 `jvp` 的循环提升；从原图重新提升，则两条提升路径必须一致——A2 改了被调函数的提升方式之后很容易分叉。放在提升入口，提升只有一处，改写在原始图上，形态简单，以后导出器的尾递归识别（`exporter.cpp:1084-2380`）也可以改用它。代价是设计 4.1 的"其余结构原样保留"要补一句（§11 D1）；单独用 `jvp` 时也得到循环，数不变。

## 4. `split`

### 4.1 循环切割的一般形（第 3 项）

`LoopCut`（`split_internal.h:1051-1096`）改为按状态记：

```text
LoopCut
  loop, body(GCLoopBody), bodyRegion, condRegion(0 = 无), condResult
  elementPort(无 = While)
  states[j]: bodyPort, condPort, paired,
             valueType, tangentType,
             valueProj / tangentProj（体区里 jvp 建的两个投影；不配对时只有端口本身）,
             condValueProj（条件区里的值投影）,
             initialValue / initialTangent（LOOP 普通输入 j 是 jvp 造的对子 Fill，取它两半）,
             nextValueRoot / nextTangentRoot（体结果第 j 个成员的两半）
  tape: 线性一半从本轮读到的值，按节点序
  outside: 不变量（含外提的体内节点）、循环后取的值（afterLoop）
  exit: 两级投影（状态 j，分量 0/1）及出口链两根
```

体结果第 j 个成员的两半怎么读，以 `liftedLoopBodyResult`（`jvp.cpp:1302` 起）写出的形态为准，不按形状猜。

**读**（`readLoopCut`，`split_loop_cut.cpp:99`）：

- 删掉"条件区"（`:130`）、"只认一个状态"（`:146`）两处拒绝；"已有收集槽"（`:120`）保留——程序自己的收集与磁带合槽不在本步。
- 值侧闭包：各 `nextValueRoot` 加条件结果的闭包。切线侧闭包：各 `nextTangentRoot` 的闭包。区域闭包 `regionClosure`（`:50`）要进入体内嵌套的臂区域（§4.2），不能只认 `regionOf == bodyRegion`。
- **磁带**：切线侧读到、且是本轮值的节点（元素端口、状态值投影、不配对的状态端口、本轮算出的值、体内分支的条件），**但只依赖不变量的节点不上磁带**，外提为不变量：前向一半在循环前抄一次，作为闭包残差交给线性一半。否则 `m.w` 这样的权重每轮存一份，导出成 scan 输出就是 n 份矩阵。
- **不变量**：切线侧从循环外读到的值（参数的值、`with` 端口、捕获、区域 0 的值）照现有规则（`:236-330`）；参数切线端口是线性一半自己的端口，不是残差（现有规则）。
- 出口链：`loopBehindExit`/`exitShapeOf`（`split.cpp:1705`、`:1767`）把"读 `LOOP` 的 `TupleIndex` 只能是 0/1"放宽为两级：`LOOP` 值是 k 元组时先 `TupleIndex j`，配对状态再 `TupleIndex 0/1`；k = 1 且配对时与今天相同。

**前向一半**（`cutLoopGraph`，`:399`）：

- 端口：值参数；**`addWithPorts`、`addCapturePorts`**（与直线层 `split.cpp:2416-2423` 同三行，抽成一个三个层共用的"声明前向端口"帮手）。
- 区域 0：先抄不变量与外提节点。
- `LOOP`：`kind` 与可迭代形式照源（`While`、`For`、`ForWhile`；`Array`、`Interval`），`collectionCount = 1`，值类型 `Tuple(T_0, …, T_{k-1}, Array<TapeElem>)`（`loop.h` 的布局：先状态，后各槽数组）。
  - 条件区（有就建）：端口是值类型的状态；种子：`condValueProj_j` 与不配对端口映到端口；抄条件结果。
  - 体区：端口 `[元素] + 值状态`；种子同上；抄各 `nextValueRoot`；磁带元素 `Fill(Tuple, 磁带成员的拷贝)`（全空时收常数 1，现有）；结果 `Tuple(next_0, …, next_{k-1}, tapeElem)`。
  - 普通输入：`[可迭代的拷贝] + 各状态初值的值半`（`:459` 的"两个输入"改为按形态数）。
  - `with` 输入：体结果、条件结果（有才有）、轮次端口。
- 循环之后：每个状态 `TupleIndex j`、磁带 `TupleIndex k`；出口链与 `afterLoop` 残差照现有做法（`:600-668`），种子按两级投影。
- `lin` 闭包：不变量、`afterLoop` 值、磁带（顺序同今天）。

**线性一半**：

- `LOOP`：**永远是 `For`、`Array` 形式，遍历磁带**（`:750` 现在只改可迭代形式，`kind` 也要显式设成 `For`，否则 `While` 源会造出没有条件区的 `While`），`collectionCount = 0`；状态是配对状态的切线（k_t 个；k_t = 1 时值就是那个切线，否则是元组）。
- 体区：端口 `[tapeElem] + 切线状态`；磁带成员种子为 `TupleIndex i (tapeElem)`；`tangentProj_j` 种子为切线状态端口；抄各配对状态的 `nextTangentRoot`。
- 普通输入：`[磁带端口] + 各配对状态初值的切线半`。
- 循环之后：种子 `(j, 1)` 投影为 `LOOP` 值（或其分量），抄出口链的切线根。
- 条件不进线性一半：轮数就是磁带长度，所以 `transpose` 永远不会见到这一侧的 `while`。

**读数**：`REINTERP split … loop=1` 行加 `kind=<while|for|for-while> states=<k> tangents=<k_t> hoisted=<n>`，其余字段不变。

### 4.2 体内与非出口处的分支（第 6 项）

主例 B 的循环体里有 `if sum(v) > 0.0 then … else …`。规则：**半边的遍历遇到被提升的 `JOIN`，就在当前区域里就地切这个分支**，与出口处的分支切割是同一件事：

- `jvp` 给 `JOIN` 的是对子类型【读码：`split.cpp:2068-2075` 的注释】，不在出口的 `JOIN` 由读者经 `TupleIndex 0/1` 取两半【推断：与循环值的读法同形，没读到 `jvp` 写这一步的代码】。`Half::makeCopy`（`split_internal.h:425-437` 现在拒绝）改为：
  - 值半遇到 `TupleIndex 0 (J)`：抄 `J` 的条件（值侧），用 `buildHalfBranch`（`split.cpp:1390`，从分支层挪到共用处）在当前区域建分支，各臂 `cutArm(tangentSide = false)`；种子 `TupleIndex 0 (J)` 为新 `JOIN`。
  - 切线半遇到 `TupleIndex 1 (J)`：条件取跨切口的那份（循环体里是磁带成员，循环外是闭包残差），各臂 `cutArm(tangentSide = true)`；种子 `TupleIndex 1 (J)` 为新 `JOIN`。
  - 每个 `JOIN` 每半只切一次（`copyOf` 记住）。
- 跨切口的东西：`J` 的条件，加上各臂切线侧从臂外读到的值（循环体里上磁带，循环外进闭包）。**臂内算出的原始值在线性一半的臂里重算**——分支层今天就是这样：跨切口的只有值参数与条件（`split.cpp:1432-1452`），臂内值由反向的遍历重新抄出【读码】。见 §11 D4。
- 重算只限纯节点：臂内的值若来自效应节点，按名拒绝（重算会把效应再执行一次）。
- 分支层（`cutBranchGraph`）的前向一半同样要声明 `with`、捕获端口，后向一半读到的 `with` 值要进残差（直线层的做法，`split.cpp:2570-2590`）。
- 收尾：出口处的分支改走这条就地切割，删去 `cutBranchGraph` 的专门路径，前提是现有分支用例的读数不变；做不到就记下两条规则的差别（跨切口的是全部值参数还是只有臂读到的），不能两条长期并存。

### 4.3 不能切的递归：按名拒绝（第 8 项）

`split_internal.h:785-799` 的通用拒绝之前，先问被调是不是本次切割的图，或者在切割栈上：

| 形态 | 原因 | 构造 | 用户看到的句子（`split_operator.cpp:125-145` 出口；不写"yet"） |
|---|---|---|---|
| 非尾的线性递归（自调用的结果在返回后还要用） | `recursion` | `a recursive call that is not the last thing its arm does` | `transforms: split cannot cut a recursion whose call is not in tail position: '<f>' uses the result of '<f>(…)' after it returns; write the recursive call as the last thing its arm does` |
| 一条路径上自调用两次以上（树形） | `recursion` | `a tree of recursive calls` | `transforms: split cannot cut '<f>': it calls itself more than once on one path`（§12 定之前） |
| 互递归 | `recursion` | `mutually recursive calls` | `transforms: split cannot cut '<f>': it and '<g>' call each other` |
| 循环体里调用答对子的函数 | `loop`（现有） | 现有句子 | 磁带要装闭包才行，9.9 不许；以后由"`split` 显式交出残差元组"解决（`vjp.cml` 注释里记的下一步），不在 A5 |
| 流形式的 `for`（R3 那类） | `loop` | 现有句子 | 不在 A5 |

- `refusal_readings.h:49-109` 加 `RefusalCause::Recursion`，拼写 `recursion`；`test/tools/reading_refusal/check.py` 认新词。
- 拒绝落在自调用节点的 origin 上（`refuseAt`），所以诊断指向用户写递归调用的那一行。
- `jvp` 一侧对应的读数是 §3.2 的 `tail=no why=…`，两行放在一起就能看出为什么没改写。

### 4.4 A5b：非尾的线性递归（第 11 项，主例之后）

`f(a) = if c(a) then E(a, f(step(a))) else B(a)`，自调用一次、不在尾位置。改写同样放在 `tail_loop`（成为"递归的循环形态"），前向两个循环：

```camel
let (a_n, down) = loop a = a0 while c(a) do (step(a), a)        // 下降：收集每层的 a_i
let v = B(a_n)
let v0 = loop v = v for k in range(len(down) - 1, -1, -1) do E(down[k], v)   // 上升：倒序应用 E
```

提升与切割都是已有的循环（上升循环遍历一个倒序的下标数组，用 `idx_arr` 读 `down`，与 `transpose` 造反向循环用的是同一套算子）；线性一半是两个遍历磁带的 `for`，转置各自倒走。与导出器的三段展开同形，但用磁带，O(n) 而不是 O(n²)。验收：`control_flow_grad.cml` 的 `power`、`walk` 与引擎、有限差分一致。

## 5. `transpose`，以及效应

### 5.1 反向循环（第 4 项）

`lin` 里的循环永远是遍历磁带的 `For`，正是 `walk.cpp:2957` 起的现有情形：轮数取 `len(tape)`，倒序 `range(n-1, -1, -1)`，`idx_arr(tape, r)` 取本轮元素，再按位置取成员；切线状态是元组时逐分量播种（`transpose_loop_escape_two_states.cml` 一类）；`dm` 这样在体内读到的循环外线性输入走逃逸通道，成为反向循环的累加状态，结构体逐成员相加。磁带成员与外提的不变量都是已知值，原样转发进转置图。第 4 项只做核对：多状态、元组元素的磁带、结构体逃逸三种组合各一个用例；预计不用改码（0–100 行）。

### 5.2 反向循环体里的分支（第 7 项）

`loss_b` 的 `lin` 循环体里有分支，条件是磁带成员。转置的臂遍历（`armCotangentOf`、`runSeeded`）对分支和循环体是同一套【读码：`walk.h:113-137` 的说明】，但"循环体里套分支"没有任何库用例【读码：`compile/transforms` 下的循环用例体里都没有 `if`】，所以这一项先写用例，红了再修（0–250 行，上限来自这里）。条件、臂内重算的值都是已知值，转发即可，余切只沿线性的边走。

### 5.3 效应：只在前向一半，按原顺序

- 递归与循环体里的效应只在前向执行，反向是纯的（9.9）。`split` 把效应骨架整体划进前向一半：前向 `LOOP` 的体区（与条件区）原样带着效应节点、区域内的控制/顺序/同步边与区域出口 `GATE` 的等待，所以每轮的访问次序不变，各轮之间由 `LOOP` 的先后串行保证。线性一半从不拷贝效应节点：效应节点产出的值被切线侧读到时**一律上磁带**，不在反向重算。
- `lin` 与转置成员里没有资源访问，提交检查的"顺序"一问对它们没有可问的；"效应"一问要求它们的足迹为空，与签名相符。
- 尾递归改写带效应时（第 10 项放开 §3.2 第 3 条）：区域 0 的语句每次调用执行一次，共 n+1 次，所以进条件区（条件区也是区域，出口放 `GATE`）；R 臂的语句进体区（n 次）；B 臂的语句进循环之后（1 次）。执行次序与递归相同：条件(0) 体(0) 条件(1) … 条件(n) 之后 B。
- 第 1–9 项期间保持现状：半边遇到效应边或带等待的 `GATE` 按名拒绝（`split_internal.h:405-418`、`:668-678`），尾递归带效应则不改写。
- **提交检查**（第 1 项）：`GraphDraftGroup::encode`（`draft_session.cpp:2283-2321`）今天只跑封装检查（出口、成环、`LOOP` 接口 `loop.cpp:264` 起）与调用检查，不问 `commitViolation` 的效应与顺序两问【读码】；会话的 `commit` 在调试构建里两问都问（`:2120-2155`）。同一类事同一条规则：`encode` 在调试构建里对每个成员也问两问（`made` 取全部节点），违例抛 `GraphCommitRefused`。参数怎么对应【推断】，以 `resources.h:370-430` 的说明为准。

## 6. 图上的数据结构与导出

没有新节点种类，没有第二种表示：

| 图 | 形态 |
|---|---|
| `loop_of_<f>`（内部） | 原签名；区域 0 有不变量；一个 `LOOP While`，`LoopCond` 区（端口 = 状态）与 `LoopBody` 区（端口 = 状态）；循环后是 B 臂 |
| `jvp_of_<f>` | 同形，配对状态的端口是对子，两个区域里各有值/切线投影 |
| `split_of_…_forward` | `LOOP`（源的 kind 与可迭代形式），`collectionCount = 1`，值 `Tuple(状态…, Array<TapeElem>)`，`TapeElem` 是本轮残差的元组（全空时 `Tuple(int64)`）；`with` 输入：体结果、条件结果、轮次端口；出口 `(值, lin)`，`lin` 是 `FunctionClosure` 填充，闭包为（不变量、循环后值、磁带） |
| `split_of_…_backward`（`lin` 的图） | 闭包端口 + 切线参数；`LOOP For/Array` 遍历磁带端口，状态是切线 |
| 转置成员 | `LOOP For/Array` 遍历 `:struct/range(len(tape)-1, -1, -1)`，体里 `:op/idx_arr(tape, r)` 再按位取成员；状态是余切 + 逃逸累加器 |

**磁带是一个收集槽、每轮一个元组**，沿用现有循环切割，不改成引擎的"一残差一槽"：线性一半遍历一个数组就不需要轮次下标；重复设计说元组数组"在内存里按几个并列的数组存放是实现的自由"。

**反向 `Loop` 的导出**（另一格）要做的事，本表示都允许：

1. 图里的 `transforms:jvp/split/transpose` 节点在导出期求值。前两个的实参在宏展开后是常量（导出器已跑 `MacroRewritePass` 加化简，`exporter.cpp:5442-5452`【读码】）；`transpose(lin)` 的实参只在运行期出现，但转置成员只取决于 `lin` 的图（`TransposeMember` 以图为键，`transpose_operator.cpp:430-470`【读码】），所以一条静态改写就够：内联前向一半之后，`transpose(FunctionClosure(G, cs))` 改写为 `FunctionClosure(T(G), cs)`，与 `transposeMemberValue`（`:476-489`）做的同一件事。这条改写对运行性能也有好处（不再每次调用建函数值）。
2. 收集槽的元素是元组时，按叶子拆成多个 scan 输出（状态已经按叶子拆，`emitLoopScanning` 的注释）；`idx_arr` 读元组数组按叶子 `Gather`。
3. `While` 加收集槽已有导出（`loop_collect/ort_while_collect.cml`）【读码】；轮数随数据变，scan 输出的第一维是动态轴（`evalLoopNode` 有条件区时清掉 `tripExtent`）【读码】。
4. 反向 `Loop`：`:struct/range`、`:struct/len_arr`、`:op/idx_arr` 的降级（`Range`、`Shape`+`Gather`、`Gather`）；逃逸累加器是携带的张量或结构体叶子。转置一侧也可以把倒序 `range` 改成区间形式 `for t in 0..n`、下标取 `n-1-t`，导出时省一个数组——属于导出那一格，不在 A5。
5. 引擎那条 O(n²) 的线性递归展开（`exporter.cpp:2382` 起）对库的图用不到。

## 7. 结构体权重与开放形状；A5 要 A1–A4 给什么

**结构体权重 `m: P`**：递归调用原样传 `m` → 改写后是不变量，从循环外读；`m.w` 只依赖不变量 → 外提，残差里是一份，不上磁带；`dm` 是 `lin` 的切线参数，在体内被读 → 转置时走逃逸通道，累加器是 `P` 的余切类型，逐成员相加【读码：`walkmachinery.cpp:274`】。结构体作为**状态**（递归每轮更新一个结构体）时磁带装结构体，允许；导出按叶子拆。没有探针，见 §10 第 10 条。

**开放形状 `f32[...]`**：磁带元素类型如 `(f32[...], f32[...], int[], …)`，Camel 侧没有问题。各轮形状不同（参差）时 ONNX 的 scan 输出放不下，要序列类型，导出器今天拒绝（"a value the body grows would take a sequence"）；主例的 `v` 每轮形状不变。

**A5 要 A1–A4 给的**：

- **A1**：向量左乘的右操作数余切（`transpose.cml:655-662`、`:762-767`，覆盖读数 §3.3）——主例 `v @ m.w` 的 `v` 是 `f32[3]` 时就是这个形状；`matmul_stated_t` 在左操作数带切线时的拒绝（R7）——循环体里的 `dv @ w` 正是它。
- **A2**：改写后的被调函数里，权重的值与切线是循环外的输入，递归调用原样传递。A2 的提升作用在 `loop_of_<f>` 上要与作用在原函数上完全相同——改写保留 `with` 表与自调用的 `with` 实参，所以只要 A2 的判定按签名与调用写，不按"图里有没有自调用"写，就成立。R2（结构体权重进递归被调，`jvp` 无构造名）要过。
- **A3**：库层 `with_grad` 与 `ValueAndGradient<F>`，主例的调用写法要它。
- **A4**：**形状只作为普通的值操作数**（`jvp.cml` 的规则今天就这么写，如 `jvp_matmul` 的 `shape(a)`、`shape(b)`，`jvp.cml:239-244`【读码】），这样在循环里它自动是磁带成员或外提的不变量，不需要专门的形状通道。`*_stated_t` 一族要能在操作数类型是 `T[...]` 时读这些值操作数在运行期分派（秩取 `len(shape)`）。主例里 `float(sum(iterate(…)))` 的 `sum` 转置要 `shape(v1)`，它来自前向一半，是残差，不能报 `TransposeNeedsParameterShape`（R8）。**A4 若做成"只为顶层参数补形状"，在循环里用不上。**

## 8. 工作项（按顺序）

行数是新增加修改的 C++/Camel，不含测试与文档，全部【推断】。

| # | 内容 | 改在哪里 | 行数 | 本项验收 |
|---|---|---|---|---|
| 0 | 探针与基线：P1–P6（§9）写成用例，先按现在的拒绝原文钉成已知失败；确认 A1–A4 的进度 | `test/cases/compile/transforms/`、`test/cases/modules/autodiff/` | 0 | 每个探针的现有拒绝句与 `READING_REFUSAL` 行原文钉住 |
| 1 | 提交检查挂到 `GraphDraftGroup::encode`（调试构建，效应与顺序两问）；先只打印跑一遍全部变换用例，再改成拒绝 | `src/kernel/runtime/draft_session.cpp:2283-2321` | 30–60，另加它揪出的问题 | 现有变换用例零违例（或逐条记下并修） |
| 2 | `jvp`：`while`/`for … while` 条件区提升（R4） | `jvp.cpp:1671-1716`（判据 `:1674`）、`:3329-3393`（删 `:3356-3372`） | 40–100 | R4 探针 `jvp` 与有限差分一致；`loop.cpp:336-346` 不再报错；`jvp_loop*` 读数不变 |
| 3 | `split`：循环切割一般化——多状态、`While`/`ForWhile`、区间、不变量外提、`with`/捕获端口、两级投影 | `split_internal.h:1051-1096`；`split_loop_cut.cpp:50-96`（区域闭包）、`:99-397`（读）、`:399-864`（建）；`split.cpp:1694-1844`（出口形状）；三个层共用的"声明前向端口"帮手放在 `split.cpp:1889` 一带 | 400–650 | P1–P3 的 `vjp` 与引擎、有限差分一致（nvm、fvm）；现有循环用例读数只多 `kind=… states=…` 两列 |
| 4 | `transpose`：多状态、元组磁带、结构体逃逸的核对 | `transpose/walk.cpp:2957-3700` | 0–100 | 三个组合用例转绿 |
| 5 | `jvp`：尾递归在提升时改写成循环 | 新 `src/stdlib/transforms/tail_loop.{h,cpp}`；挂钩 `jvp.cpp:565`（`liftGraph` 开头）；`LiftState`（`:476-488`）持有改写图的程序；`src/stdlib/transforms/CMakeLists.txt` | 300–450 | P4、P5 与引擎、有限差分一致；`jvp` 对递归的现有数值不变；读数 `tail=loop` |
| 6 | `split`：体内与非出口处的分支（就地切），分支层补 `with`/捕获端口与 `with` 残差；收尾时出口分支并入同一条路 | `split_internal.h:425-437`、`:844` 起（`Accs` 读 `JOIN`）；`split.cpp:1366-1421`（挪成共用）、`:1425-1640`、`:514-1040`（`residualsOf` 认条件） | 250–450 | P6 一致；`loop s = x for e in xs do if s > 0.0 then s * e else s + e` 一致；现有分支用例读数不变 |
| 7 | `transpose`：反向循环体里的分支 | `transpose/walk.cpp` 循环一格与臂遍历 | 0–250 | P6 的转置成员建得出，数对 |
| 8 | `split`：递归按名拒绝（`recursion`） | `refusal_readings.h:49-109`；`split_internal.h:785-799`；`split.cpp:2354-2405`（切割栈）；`split_operator.cpp:125-145`；`test/tools/reading_refusal/check.py` | 40–100 | `power`、`walk`、树形与互递归探针按 §4.3 的句子拒绝，没有一条答出数 |
| 9 | 主例验收（A1–A4 合入后） | 只有测试 | 0 | §9 的 P7 全过 |
| 10 | 效应进循环体与尾递归（前向一半带骨架，效应产出的值上磁带） | `split_internal.h:405-418`、`:668-678`（前向一半按区域拷贝效应边与 `GATE` 等待）；`split_loop_cut.cpp` 体区拷贝；`tail_loop.cpp` 放开 §3.2 第 3 条 | 150–300 | 体里 `debug::print(s)` 的探针：原函数打印 n 次，求导一次也打印 n 次；第 1 项零违例 |
| 11 | A5b：非尾线性递归 → 下降循环 + 上升循环 | `tail_loop.cpp`；第 8 项的非尾拒绝随之撤掉 | 300–500 | `control_flow_grad.cml` 的 `power`、`walk` 与引擎、有限差分一致 |

第 1–8 项合计约 1060–2160 行。第 1 项放最前面，是为了让后面每一步造出的图都过一遍提交检查。

## 9. 验收读数（判据不放松）

**探针**（P1–P6 不依赖 A1–A4；权重是普通参数、形状写明）：

| 名 | 程序 | 引擎答案 |
|---|---|---|
| P1 | `with <x: float> func f() = loop s = x while s > 1.0 do s / 2.0 + 0.01 * x`，x = 16 | (0.81, 0.050625)（覆盖读数 R4） |
| P2 | 两状态 `while`，各轮映射不可交换，如 `loop i = 1, s = x while i <= 3 do (i + 1, s * s * 0.5 + x * float(i))` | 跑引擎取 |
| P3 | `for … while`：`loop s = x for e in [1.0, 2.0, 3.0, 4.0] while s < 50.0 do s * e + x` | 跑引擎取 |
| P4 | 标量尾递归 `go(i, n, v)`（覆盖读数 R1 那个），x = 3 | (33.5, 30.5) |
| P5 | `iterate(i: int, n: int, v: f32[2, 3], w: f32[3, 3])`，主例体，对 `w` 求梯度 | 跑引擎取 |
| P6 | P5 换成主例 B 的体（体内分支） | 跑引擎取 |
| P7 | `ort_grad_loop.cml` 原文，只把 `with_grad` 换成库的（A3） | 引擎原文 |

**对照**：

1. 库对引擎：f32 上逐元素 `|Δ| ≤ 1e-6 · max(1, |g|)`（覆盖读数用的容差）。
2. 库对有限差分：在程序的 f64 副本上做中心差分，h = 1e-6，逐元素 `|Δ| ≤ 1e-6 · max(1, |g|)`。输入选在轮数与分支选择在 ±h 内都不变的地方（`n = int(0.5·Σx²)` 离整数远，B 的每轮 `|Σv|` 大于 1e-3），并在用例注释里写明。
3. **不均匀的种子**：P5、P6 对向量值的 `iterate` 做 `vjp`，余切取 `[[0.3, -1.7, 2.1], [1.1, 0.0, -0.4]]`，与沿一个不均匀方向 `E` 的有限差分方向导数比 `⟨ct, J·E⟩`；形状用非方阵批 `[2, 3]` 加方阵权重 `[3, 3]`（状态 `v @ w` 要保形，权重只能是方阵），另加 `v: f32[3]` 的向量形（A1 修的那个形状）。
4. P7：`ort_grad_loop.py` 的五组 2×2 输入，加 `x = [1.7, 1.5, -1.3]`（n = 3）与使 n = 0、1、5 的输入；A、B 各一遍；B 两条臂都要被走到。
5. 后端：nvm、fvm 各跑一遍，两者在容差内一致（覆盖读数里两者逐位相同，若仍逐位相同就照实写）。
6. 提交检查：第 1 项开着，`loop_of_*`、`jvp_of_*`、`split_of_*_forward/_backward`、转置成员零违例。
7. 拒绝：第 8 项的探针各给一条 `READING_REFUSAL … cause=recursion` 与 §4.3 的句子，指在自调用那一行。
8. 不回退：现有库侧用例（`compile/transforms`、`transforms/split`、`transpose`、`nested`、`compositions`、`modules/autodiff` 里用 `vjp` 的）读数只多新增列；`jvp` 对递归的数值不变。

## 10. 风险

1. **依赖链**：A1–A4 没合入，P7 不能验收。A2 的做法若不是"权重作为被调的输入、递归调用原样传递"，§3.2 的不变量判定要随之改。
2. **`jvp` 的图形态变了**：前向单独用时尾递归变循环，读 `jvp` 图结构的读数（节点数、`REINTERP` 行）会变，数值不变。
3. **臂内重算**：B 的反向每轮多算一次 `v @ w` 与 `tanh`，循环体分支的反向成本约为前向的两倍。与设计 4.2 的"不重算"相抵（§11 D4）。
4. **转置"循环体套分支"没有先例**（第 7 项）。
5. **提交检查一挂上可能揪出现有变换的违例**，拖慢第 1 项。对策：先只打印，跑全部变换用例，再改成拒绝。
6. **尾递归识别有两份**：导出器一份（`exporter.cpp:1084-2380`），`tail_loop` 一份。导出那一格应改用后者，否则两边对"尾位置"的认定会分叉（架构"一个事实一处"）。
7. **磁带内存 O(n·残差)**，不设上限（9.9）。张量状态每轮一份，n 大时显著；检查点（O(√n)）不在本步，表示不排斥它。
8. **fvm 上"`while` + 收集槽 + 元组元素"**：【推断】支持（`while_collect` 一族在跑），没在 fvm 上核对过元组元素的形态。
9. **调用层的闭包**：`loss_a` 的 `lin` 调 `lin_iterate`，转置后是运行期的 `transforms:transpose(v)`。这是直线层今天的形态，不是 A5 引入，但它说明"输出图里没有回传闭包"对调用还没有做到；§6 第 1 条的静态改写能消掉它。
10. **递归每轮改变 `with` 实参**（`iterate<update(m)>`）：成为结构体状态、上磁带；没有探针，第 5 项补一个。

## 11. 我做的取舍（决策者可推翻）

- **D1 尾递归在 `jvp` 提升时改写**，不在 `split` 里改写（理由见 §3.2 末）。代价：设计 4.1 开头的"把 `f` 的图里每个原语换成规则集 `H` 给它的含义，其余结构原样保留"要补一句"尾递归按与它等价的 `while` 循环提升"。
- **D2 磁带是一个槽、每轮一个元组**，不改成一残差一槽（§6）。
- **D3 线性一半的循环永远遍历磁带**，条件只留在前向一半；`transpose` 不再需要处理 `while`。
- **D4 臂内的原始值在反向重算**，沿用分支层现状，不给每条臂开可空的磁带槽。设计 4.2 有一句"读到该值的后一半不重算它……重算只在没有残差位可用时才发生，而那不是设计允许的形状"，标为"作者，2026-11-01"。分支层今天已经与它不符，A5 只是沿用。**这句若是负责人的裁定，就要他点头**：要么认可"臂内的值反向重算"作为例外，要么要求每臂的残差也上磁带（要可空的磁带成员，导出时对应 ONNX `Optional`，约多 200–400 行【推断】）。这不改变任何数，所以不列进 §12。
- **D5 非尾线性递归先拒绝，A5b 做成两个循环**，不走闭包串（§1.3）。
- **D6 只依赖不变量的体内值外提**，不上磁带。
- **D7 提交检查在调试构建的 `GraphDraftGroup::encode` 上也问效应与顺序**，与会话 `commit` 同一条规则。

## 12. 要问负责人的（只列语义）

**树形递归能不能求导。** 一次调用里自调用两次以上的函数——按重复设计，`reduce`、`scan` 就是这种二分递归——引擎靠回传闭包串能求导，库的磁带形态装不下一棵调用树。四个选择：

- (a) 一律拒绝；
- (b) 树形递归允许以回传闭包作残差，与 9.9"残差是值、输出图里没有回传闭包"相抵；
- (c) 做树形的值磁带，是一件更大的设计；
- (d) 给 `reduce`、`scan` 写 `#transpose`/`#vjp` 规则（如 `+` 归约的转置就是广播），用户自写的树形递归按名拒绝。

我推荐 (d)：库里的归约有规则，其余树形递归在 A5 里按 §4.3 拒绝。影响 A7：引擎用例里若有树形递归，要么改写，要么留在引擎侧对照。
