# 图 5 的被拒草稿：插桩遍把写放进了区域，却没有用 `order` 排先后

**一句话**：一个“给训练循环每步加一行输出”的插桩遍，把写**插在纯节点上**（设计页第 7 节：纯节点只选区域，同资源访问的先后必须由 `order` 给出），而区域里已经有一处进度输出；两处写都在同一个区域里、都是 `console`、彼此没有任何 data / sync / order / GATE 边 ⇒ `graph::commit` 以 `RuntimeDiag::PassEffectOrder` 拒绝整份草稿。**A1 之后这是一次失败的值**（块交出 `{kind: GraphInvalid, …}`，程序照常往下跑，exit 0，见 §6(a)）；A1 之前是当场故障、exit 1（§3 的判词就是那时取的，文字未变）。

**口径（必须照这句写，不能写成“插入输出一定会被拒”）**：**插桩遍把写放进了区域却没有用 `order` 排先后 ⇒ 提交拒绝。** 反例就在同一页的 B 支：同一个块、同一行插桩代码，只把插入点从“纯节点”换成“同步链上的语句”，提交就通过、程序跑出结果。

> 注：`D-174` / 车道 `lane-editview-commit` 的 A1 已落地：**提交被拒现在是块的错误值**（§6(a) 用 A1 之后的读数）。本页 §3 那两条判词取在 **A1 之前**（那时是当场故障、exit 1）——**判词文字未变，变的是它到达的方式**。

## 1. 例子：把“每步打印 loss”的插桩遍加到训练函数上

用到的用例都在 `test/cases/probe/fig5-rejected-commit/`（本枝），最小版是为了把冲突单独暴露出来；它与 §5.3 的 MNIST 程序（`lane/rq2-mnist-program` 尖 `bd83e5f520` 的 `benchmarks/rq2/mnist/train.cml`）同形：训练函数里一个每步的量、一处每 k 步的进度输出。真程序上这一版为什么没做成，见第 7 节。

### 1.1 被插桩的程序（`v4_draft.cml`，全文）

```cml
// The draft the commit refuses, read from inside the block: the function already writes one
// progress line, and the block splices a second write in at a pure node.
import { Node, nodes, op, op_name, inline } from graph

func log_step() => int sync {
    println('step')
    return 0
}

func train(n: int) => int sync {
    let y = n * 3
    println(`progress = ${y}`)
    return y + 1
}

func isMul(n: Node) => bool spelling {
    return match op(n) {
        case null => false
        case o => op_name(o) == ':op/mul_l'
    }
}

func isPrint(n: Node) => bool spelling {
    return match op(n) {
        case null => false
        case o => op_name(o) == ':io/println'
    }
}

func firstWhere(ns: Node[]) => Node {
    return ns[0]
}

export func instrument(f: (n: int) => int uses var console) => ((n: int) => int uses var console)! {
    return edit d = f {
        println(`draft writes to console = ${len(nodes(d)->filter<isPrint>)}`)
        let at = firstWhere(nodes(d)->filter<isMul>)
        let placed = inline(at, log_step)
        println(`draft writes to console after the splice = ${len(nodes(d)->filter<isPrint>)}`)
    }
}

func main() spelling sync {
    let made = instrument(train)
    match made {
        case error e => println(`refused: ${e}`)
        case h => println(`edited = ${h(2)}`)
    }
}
```

### 1.2 插桩遍本身（就是上面 `instrument` 的块体，摘出来）

```cml
export func instrument(f: (n: int) => int uses var console) => ((n: int) => int uses var console)! {
    return edit d = f {
        let at = firstWhere(nodes(d)->filter<isMul>)   // 纯节点：`n * 3` 的 :op/mul_l
        let placed = inline(at, log_step)              // 把 log_step 的体（一处 println）拼进该区域
    }
}
```

三处要点，缺一处就看不到这条判词：

1. **head 必须声明 `uses var console`**（`(n: int) => int uses var console`）。插进来的写要在函数自己的类型里，效应检查才先放过；否则见到的是另一条判词（第 5 节两条原文）。
2. **插入点必须是纯节点**（`filter<isMul>` 找 `n * 3`）。纯节点只选区域，写挂到区域出口的同时**不继承任何排序**，先后必须由 `order` 给出（设计页 `docs/design/graph-editing/README.cn.md` 第 7 节）。块里**没有** `order(...)`。
3. 被插桩的函数里**已经有一处写**（进度行 `println(progress = …)`），否则没有可冲突的第二处写。

### 1.3 施加那一行

```cml
let made = instrument(train)
```

（等价的管道写法是 `let made = train->instrument`，因为 `x->f(a)` 就是 `f(x,a)`，设计原则 4.4。）

## 2. 被拒时块里的读数

运行是 `camel v4_draft.cml std::nvm`（宿主 `tangshan88`，`std::nvm` 才会真的跑块）。块内第一行在**插入之前**数了一次草稿里的写：

```
draft writes to console = 1
```

插入之后再数的那一行**没有打出来**：`inline` 本身就把改过的草稿提交了，拒绝发生在那一行之前。所以草稿里“原有 1 处写 + 插进来 1 处写 = 2 处”，而这 2 处的冲突就是第 3 节的判词点名的 node 5 与 node 11。

## 3. 判词原文（A 支，verbatim）

```
(v4_draft)/home/zjwei/camel-work/rec-879873f8/test/cases/probe/lane-editview-a/v4_draft.cml:6:5: [Error]: 'graph::commit' committed a graph whose conflicting effects are not ordered: node 5 of graph 'train' (:io/println), in one region of graph 'train', has no order against node 11 of graph 'train' (:io/println), and at least one of the two writes (write console / write console): no data edge, no sync edge, no order edge and no region's GATE input makes one wait for the other, so the commit would publish two effects on one resource that the program leaves free to happen in either order Analysis 4.1 asks a commit for order completeness: within one region, any two accesses to one resource of which at least one writes must have a path between them -- a data, sync or order edge, or a region's GATE input. Every pair of arms is a region of its own, so two accesses in different arms of one branch are never asked to be ordered; an access inside a loop and one outside are ordered through the loop node, which stands for its body. The message names the pair of nodes and the resource they touch. (name=RuntimeDiag::PassEffectOrder, code=0x040001B1)
```

判词里可直接进论文的三点：

- **点名的是两个节点**：`node 5`（原有的进度行）与 `node 11`（插进来的那一行），都是 `:io/println`，都在 `graph 'train'` 的**同一个区域**里；
- **缺什么也说了**：`no data edge, no sync edge, no order edge, no region's GATE input`；
- **判据是 "Analysis 4.1"**：一个区域内对同一资源的两次访问，至少一次写，就必须有路径（data / sync / order 边或区域的 GATE 输入）。同一分支不同臂的访问不算（各臂各是一个区域），循环内外的访问通过循环节点排序 —— 这两句正好说明了为什么“在循环体里插一行”必须显式 `order`。

## 4. 被拒草稿里的那一段图

判词给的是草稿里的节点号；被插桩函数的**静态**图（`std::gir`，同一个函数、同一处进度行）给出节点与边的原样，编号一一对上：静态图里 `N05` 就是判词里的 `node 5`，插进来的那行是 `node 11`，`N08` 是区域出口 `GATE`。

```
graph 'train'（静态图，cluster_F02；`std::gir` 原文）
  N00 n ──┐
          ├─► N02 :op/mul_l ──► N04 :str/format ──► N05 :io/println ──SYNC──► N08 GATE ──► O02 EXIT
  N01 3 ──┘                    N03 "progress = {}" ──┘         (原有的进度行)

草稿（插入之后，判词的点名）
  N05 :io/println ──SYNC──► N08 GATE
  N11 :io/println ──SYNC──► N08 GATE      ← 插进来的 log_step 的体
  ✗ N05 与 N11 之间没有 data / sync / order 边；两条 SYNC 都只连到 GATE，GATE 不构成两者之间的路径
```

静态图原文（`std::gir` DOT，取自 `v4_draft.cml`，只摘 `train` 这一簇，其余 20 簇是模块与块自己的图）：

```dot
subgraph cluster_F02 {
    label="train";
    N00 [label="n", type="PORT", param_name="n", param_kind="normal", param_index="0", value_type="int", origin=24, span="9:11-9:17", srcfile="…/v4_draft.cml"];
    N01 [label="3", type="DATA", origin=10469, span="10:16-10:17", value_type="int"];
    N02 [label=":op/mul_l", type="OPER", origin=10470, span="10:14-10:15", value_type="int"];
    N03 [label="progress = {}", type="DATA", origin=10473, span="11:12-11:29", value_type="string"];
    N04 [label=":str/format", type="OPER", origin=10474, span="11:12-11:29", value_type="string"];
    N05 [label=":io/println", type="OPER", origin=10475, span="11:4-11:11", value_type="string"];
    N06 [label="1", type="DATA", origin=10477, span="12:15-12:16", value_type="int"];
    N07 [label=":op/add_l", type="OPER", origin=10478, span="12:13-12:14", value_type="int"];
    N08 [label="GATE", type="GATE", value_type="int"];
    F02 -> N00 [label="0", type="NORM_PORT"];
    N08 -> O02 [label="0", type="EXIT"];
    N00 -> N02 [label="0|0", type="NORM"];
    N01 -> N02 [label="0|1", type="NORM"];
    N02 -> N04 [label="0|0", type="WITH"];
    N03 -> N04 [label="0|0", type="NORM"];
    N04 -> N05 [label="0|0", type="NORM"];
    N04 -> N05 [label="SYNC", type="SYNC"];
    N02 -> N07 [label="0|0", type="NORM"];
    N06 -> N07 [label="0|1", type="NORM"];
    N07 -> N08 [label="0|0", type="NORM"];
    N05 -> N08 [label="SYNC", type="SYNC"];
}
```

**为什么没有导出“草稿本身”的 DOT**：`std::gir` 打的是**静态程序**，而草稿是运行期由 `inline` 造出来的值；块内 `inline` 一返回就提交，程序在那一刻退出，所以没有可导出的草稿图。判词的 `node 5 / node 11` 与静态图的 `N05 / N11` 对齐，是这一段图最硬的凭据；上面那段 ASCII 是照判词与静态图画出的对照图，**不是导出的 DOT**。

## 5. 效应检查先于顺序检查（两条原文）

同一次实验里，只要 head **不**声明 `uses var console`，同一个插入见到的是另一条判词 —— 效应检查先答，顺序检查轮不到：

**5.1 目标函数自己不写（`v3_pure_target.cml`，`step` 里没有任何输出）**

```
(v3_pure_target)/home/zjwei/camel-work/rec-879873f8/test/cases/probe/lane-editview-a/v3_pure_target.cml:5:5: [Error]: 'graph::commit' committed a graph that reaches past the effect its own type declares: node 5 of graph 'step' (:io/println), in a graph whose type declares nothing, makes an access the type does not cover (write console): the commit would publish a body that reaches past its own declared effect [the edit that made this node was made here at 20:14] A commit owes the program it publishes the effect its target function declares: what the body reaches, resolved bottom-up from the operators the nodes name, must stay inside that clause. A pass can leave a body under a type that no longer covers it, and the graph module can be handed a body the type there was never widened for. The message names the node that makes the access and the resource the declaration does not cover, because the type is the promise a caller relies on. (name=RuntimeDiag::PassEffectBeyondType, code=0x040001B0)
```

**5.2 块没有 head 类型、声明取自被打开的函数（`v3_no_declared_effect.cml`）**

```
(v3_no_declared_effect)/home/zjwei/camel-work/rec-879873f8/test/cases/probe/lane-editview-a/v3_no_declared_effect.cml:5:5: [Error]: 'graph::commit' committed a graph that reaches past the effect its own type declares: node 5 of graph 'step' (:io/println), in a graph whose type declares nothing, makes an access the type does not cover (write console): the commit would publish a body that reaches past its own declared effect [the edit that made this node was made here at 20:14] A commit owes the program it publishes the effect its target function declares: what the body reaches, resolved bottom-up from the operators the nodes name, must stay inside that clause. A pass can leave a body under a type that no longer covers it, and the graph module can be handed a body the type there was never widened for. The message names the node that makes the access and the resource the declaration does not cover, because the type is the promise a caller relies on. (name=RuntimeDiag::PassEffectBeyondType, code=0x040001B0)
```

⇒ **“真冲突”的例子必须让 head 声明 `uses var console`**，否则读者看到的是“越过自己类型声明的效应”，不是图 5 要说的“两处写没排先后”。

## 6. 核实三样

**(a) 任何失败（含提交被拒）都是块的错误值，程序照常往下跑（A1 之后）。**

A1（`lane-editview-commit`，`-Build release`、`std::nvm`、EXIT=0）落地后，提交被拒不再是当场故障，而是块交出的值；`match … case error e` 接得到：

```
[refused] GraphInvalid: 'graph::commit' committed a graph whose conflicting effects are not ordered: node 1 of graph 'target' (:io/println), in one region of graph 'target', has no order against node 9 of graph 'target' (:io/println), and at least one of the two writes (write console / write console): no data edge, no sync edge, no order edge and no region's GATE input makes one wait for the other, so the commit would publish two effects on one resource that the program leaves free to happen in either order
[unchanged] before=4 after=4
[after] the program goes on
```

效应判据那一支（既有用例 `commit_effect.cml`）同样是值：

```
[type] the value the call runs: <w: float> (x: float) => float pure
[commit] refused: 'graph::commit' committed a graph that reaches past the effect its own type declares: node 10 of graph 'step' (:io/println), in a graph whose type declares nothing, makes an access the type does not cover (write console): the commit would publish a body that reaches past its own declared effect
```

要点：`{kind: GraphInvalid, message}`，**message 与 pass 路径记录的那段判词逐字相同**；块被放弃、原函数的图不变（4 节点 → 4 节点）、程序照常往下跑、exit 0；**块内算子的失败仍走 `{kind: IndexOutOfRange, …}`**（不变）。⇒ 判据分类：**提交被拒与块内失败都是块的值**，只是 `kind` 不同（`GraphInvalid` / `IndexOutOfRange`）。

本页 §3 的两条判词取在 **A1 之前**的装上（`tip 3f213971…`）：那时提交被拒是**当场故障**（exit 1、`match … case error e` 接不到）。A1 之后同一条判词作为**块的错误值**回来 —— **判词文字未变，变的是它到达的方式**。

**(b) 原函数的图不变、原函数照常可用。**
同一个块换成链上语句锚（B 支）后程序跑通，`main` 里在用完插桩结果之后**再调用一次原函数**：

```
step                      ← 插进来的 log_step 执行了
progress = 6              ← 原有的进度行照旧
edited = 7; original = 7  ← 插桩后的结果 7 与原函数的 7 相等
```

即：`edit` 交出的是一个新函数值，`train` 本身没有被改（写时复制，设计原则 9.1），且插桩没有改变结果（7 = 2*3+1）。被拒的那一支（A 支）里，拒绝发生在提交处、进程立即结束，**同一进程里取不到“之后的 `train`”**（本页这处读数取在 A1 之前）；A1 之后块交出错误值、程序往下跑，**原函数的图不变**另由 A1 那支的 `[unchanged] before=4 after=4` 直接作证（§6(a)）。B 支的上述读数照旧。

**(c) 程序其余部分照常运行。**
A 支（A1 之前）：块内插入之前的那一行打印正常出现（`draft writes to console = 1`），说明拒绝之前的程序是正常执行的；拒绝之后没有任何语句再跑（exit 1）。A1 之后这一支改成“块交出 `{kind: GraphInvalid, …}`、程序往下跑”（§6(a)）。
B 支：整份程序跑完，`edited = 7; original = 7`，三个 `println` 都在。

**(d) “插进去的写没执行”：块提交通过、却没把它接进区域出口 `GATE`，是 `inline` 的契约缺陷（`D-1204-184`）。**

两种读数要分开：

- **纯节点锚 + 区域里原有写**：提交被拒（§3），**根本走不到执行**，所以不构成“不执行”的证据；
- **区域里原本没有写、只往纯节点插一条**：块能提交，但那条写**不会执行** —— `lane-editview-commit` 那支的读数：静态数出 `prints=1`，运行期只打了 `[call] 9.0` 与 `[untouched] 9.0`，`result = 9.0` 没出现。

第二支要分开两件：**写到底该不该执行**（该，见下）与**责任在谁**（在块，见文末）。

- **`console` 是外部资源**，前端在建图时**必定**让被执行的区域里的写被用到：设计原则 §3.1「对外部资源与句柄的写由所在区域用到……一个区域运行时，区域里对外部资源的写都被用到」，兑现方式是区域出口那个 `GATE`——「其余输入是区域里按效应推断会写外部资源或句柄的节点……**不论它们的值有没有人读**」；同一节还写明「非同步函数体里的裸语句 `println(x)` 照样执行」。
- **但这份承诺由前端在建图时兑现一次，之后归改图的遍自己**：§3.1 同一段接着写「此后图上没有关于区域与写的规则：执行、清理与各后端只沿边走，不推导“哪些必须执行”；**遍改图时区域可能被拆开或重组，改得对不对归遍自己（9.5）**，图层面不搜索别的根，**提交也不重连**」。插桩遍把一个写放进已有区域、却没把它接到 `GATE` 或同步链上，它就不在可达的节点里 —— **这是插桩写法的事**。
- **顺序边不兼任“用到”**：§3.1「顺序不决定是否执行（形式化 F2）……图上表示顺序的关系只排序，不传递“被用到”」，所以“排在别人后面”不会让它执行。

> 引文位置：`docs/design-principles.cn.md` **§3.1:117–119**（外部资源与句柄的写由所在区域用到、`GATE`、裸语句 `println(x)` 照样执行）。这条也正是 **§14 第 1 条（`:937`）**列出的已发生误读：「把按依赖求值读成“没被用到的效应可以悄悄不执行”。——外部访问与对句柄的写由所在区域用到；按需执行的是纯计算与对名字的赋值」。

**要它执行就接上同步链**：锚在链上语句即可执行 —— 本页 B 支（`sync_inputs(exit(d))[0]`）的读数是插进来的 `step` 打了、原有的 `progress = 6` 照旧；`lane-editview-commit` 那支锚在被替换的那条语句本身，插进来的写**接过那条语句的位置**（被接管的 `square 9.0` 不再打，改打 `result = 9.0`）。

**按接上链的写法仍不执行，才是缺陷**（现状：接上链即执行）。

⇒ **按设计页第 7 节的契约，这一支是缺陷**：`inline` 那一行写得很明白——「`at` 是纯节点时只选区域，展开的写由区域出口 `GATE` 用到……**这个“用到”是 `inline` 自己挂上去的，体带写时它把那些写加进所选区域出口 `GATE` 的等待里，哪怕该区域此前一个写也没有**（2026-11-20）」。体里的写没执行，就是这条承诺没兑现；**不是“写法必须自己接同步链”**（接链是另一条已验的路：锚在链上语句，见 B 支）。

这与 §3.1 不冲突：§3.1 说「一个区域运行时，区域里对外部资源的写都被用到」，兑现的抓手就是区域出口那个 `GATE`；第 7 节第 125 行说的正是 `inline` 要替它把新写挂上去。**要看的是 `at` 所属区域出口 `GATE` 的输入表**，不是内联体自己那个区域——设计页第 127 行说「内联体这类只是分组的区域被看穿，其中的 `GATE` 不执行任何东西」。

⇒ 缺陷记账（**已修，A5**）：**`inline` 把体里的写放进所选区域后，没有把它加进该区域出口 `GATE` 的等待**，于是提交通过、写不执行。修好之后这一支打印了（§8 第 7 条的判据 (i)）。

**修的方向（决策者 `D-1204-185`，A 组第二批 A5，**已修**）**：编辑块插入一个**写外部资源**的节点时，**由编辑 API 在提交前把它接进所在区域出口的 `GATE`**（与编译时建图同一条规则，**不靠插桩者手接**）。接进 `GATE` 之后，它与该区域里已有的输出之间**没有先后**；**缺先后时提交按顺序检查拒绝** —— 这正是图 5 要的那条读数。判据两条：**(i)** 提交成功时插入的 `println` **每次执行**；**(ii)** 缺先后时**提交被拒**。

> 附：**唯一“按设计可以不执行”的写是 `debug::print`** —— 它写 `debug::channel`，资源修饰词是 `observed`（§3.3：「只有写，且在语义里等于什么都没做：不进函数的资源集、不排序，但遍不能删除或合并它」）。`println` 写 `console`，**不受这条保护**：别把“插进去的写不执行”读成 `println` 按需执行。
## 7. 真 MNIST 程序（§5.3，`bd83e5f520`）那次：做了什么、为什么没做出

**做了什么。** 取 `lane/rq2-mnist-program` 尖 `bd83e5f520` 的 `benchmarks/rq2/mnist/train.cml`（302 行，只读，没碰那个枝），复制到 `test/cases/probe/fig5-rejected-commit/mnist_train_instrumented.cml`，做四处**非语义**改动：给 `train_loop` 加一处每 10 步的进度输出（原程序里没有，任务允许“程序里没有就加一处”；进度行是图 5 故事里的“已有输出”）、加上第 1.2 节那颗插桩遍、在 `main` 第一句施加它、把 `main` 默认的 stage 从 `all` 改成 `stop`（读到块的结果就 `return 0`，于是这一条用例不依赖数据集在宿主上；`CAMEL_RQ2_STAGE` 取任何原值时行为与真程序一致）。

**结论：真程序上没做出拒绝，原因是块在它打开的那张图里选不到那个乘法节点**（`firstWhere` 拿到空数组，所以块交出的是取证失手的错误值；不是选择器写错，也不是区域看不见 —— 机制与两句探针见 7.1）。

**7.1 锚点选不到：那个乘不在被打开函数的这张图里。**
按 `:op/mul_l` 选 `let start = i * size`，块交出的是一个**错误值**：

```
[stdout] { kind: IndexOutOfRange, message: Index 0 is out of range for an array of length 0., location: mnist_train_instrumented.cml:183:14 }
```

把选择器放宽成 `op_name(o)->contains<'mul'>` 仍是同一个空数组 ⇒ `nodes(d)` 在这份程序上返回的节点里没有任何乘法节点。

**机制不是“区域里的节点够不到”。** 区域是节点上的属性（`DraftNodeHeader::region`），**不是另一张图**：`nodes(d)` 给的是**被打开函数这张图的全部区域**。两句探针在定版尖前的同一份树上实测（`-Build release`、`std::nvm`；探针在本页之外那条车道枝 `lane/d1204-203-multi-graph-view` 的 `db49e351ef` 上，两例都 PASS）：

| 探针 | 乘写在哪 | 读数 |
| --- | --- | --- |
| **A** `region_in_one_graph.cml` | 函数自己 `sync { }` 块里 | `graphs 1`、`nodes(d) 10`、`muls 1`、`prints 1` ⇒ **区域里的节点本来就在 `nodes(d)` 里** |
| **B** `region_nodes.cml` | 一个 lambda 体里 | `graphs 2`、`nodes(d) 3`、`all 10`、`bodies 7`、`muls 1` ⇒ **lambda 体另是一张图**（`kGraphRefNested`） |

⇒ 真程序上 `nodes=9 muls=0` 说明那个乘**写在被打开函数这张图之外**：在它调用的函数里，或在它写出来的另一个图里。**读法是 `graphs(d)` + 各图自己的 `nodes`** —— 标准库的遍正是这么读的（`src/stdlib/opt.cml:55` 的 `all_nodes(gs) = flatten(gs->map<nodes>)`），B 支的读数也证明这条路够用：`all 10` 里含那个乘，`inline` 打在体的 `println` 上，提交后新函数打印 `x 9.0`、`[edited] 9.0`，原函数仍 `inner 9.0`、`[untouched] 9.0`。

**不是把 `nodes(d)` 的范围改大**（A3 裁定，2026-12-04）：`merge_plan`（`opt.cml:203`）用 `nodes(g)` 的下标造表、`merge_round`（`:273`）用 `nodes_before_edits(gs[gi])` 的同一下标去读，两者必须同表；`all_nodes` 又会把已经含体的 `nodes` 再数一遍。按“`nodes(d)` 含全部区域体”改过一版，`feat/opt` 上实测新生 8 条红（`camel_optimize.pass_word`、`camel_optimize.growth_budget_reaches_the_inliner`、`simplify_growth_budget.table_is_not_an_owner`、`camel_passes.cse_written_variable.by_camel`、`camel_passes.cse_keeps_the_exit_node`、`commit_checks.camel_pass_is_asked_when_the_build_asks`、`loop_collect_copy.fvm_and_full_pipeline`、`loop_collect_copy.two_loops_lang_cse`），全层 536/29 → 528/37，所以范围不改。

**这两层不要并成一件**：A5 已修的「写接到区域出口 `GATE`」是“写进去了但不执行”，7.1 这条是“读的图不对/读法不对”——一个是提交前对区域的接线，一个是读的范围与对象。

**7.2 让 `train_loop` 声明 `uses var console`：声明这一关过了（A4），整支仍被拒，原因挪到了别处。**

把进度行放进 `sync { }` 之后，A4（`lane-editview-commit`）之前，被推断出的 `train_loop` 类型不含 console（块头不写效应时 `instrument` 与 `train_loop` 签名对不上：`No matching function found for argument types: <> ((m: Net, …) => Net)`，可用重载要求 `… => Net uses var console`）；显式写上 `=> Net uses var console` 又被判没守住承诺。**A4 之后这一关过了。**

声明被接受（最小 8 行复现，`-Build release`、`std::nvm`）：

```
ids 0
[answer] 0
```

`EXIT=0`。（A4 之前同一支是：`error[SemanticDiag::UsesPromiseViolated]: '(y: int) => int uses var console' does not keep its resource promise: any ambient, any foreign, any handle, any object, any variable.`）

**承诺照旧被量**：同一支声明成 `pure` 仍然拒，而且判词现在**精确到 `console`**（A4 之前是“任何五类”）：

```
error[SemanticDiag::UsesPromiseViolated]: '(n: int) => int pure' does not keep its resource promise: console.
  --> .../declared_pure_still_refuses_a_callback_write.cml:8:1
```

`EXIT=1`。

**图 5 那一支**（真程序 `train_loop` 加 `uses var console`）：**声明这一关过了**，不再报 `UsesPromiseViolated`；**但整支仍然拒**，现在拒在**提交处**，是块的错误值：

```
{ kind: GraphInvalid, message: 'graph::commit' committed a graph that reaches past the effect its own type declares: node 14 of graph 'train_loop' (a call of 'prelude::map<int>'), in a graph whose type declares uses var console, makes an access no clause can name (write unknown): the body of 'prelude::map<int>' it runs reaches a resource no clause there names, and this call carries that reading up with it -- the commit would publish a body that reaches past its own declared effect, location: <graph::commit> }
```

原因已定位到两处（回调形参那一处随 A4 修好了）：**(a)** `numel::<T>(xs: T[...]) => int`（`src/stdlib/array.cml:304`）——只有声明、没有体、也没写资源子句，于是按保守读法算“任何资源”；**(b)** `step(...)` 那条调用链（把 `step` 换成常量，这一支就能过声明、只剩 (a)）。归 A6 还是补标准库声明，等决策者定。

**别把这一段读成“图 5 现在能声明并通过”**：能声明了，但整支还拒，拒的理由换成了上面两处保守读法。

**为什么就停在这里（不硬凑）。** 第 1.2 节的三处要点里，第 2 点（纯节点锚）与第 3 点（目标区域里已有写）都要先够到循环体里的那个乘，而 7.1 说明真程序那一支的乘**不在被打开函数这张图里**（读法是 `graphs(d)` + 各图自己的 `nodes`；`nodes` 的范围不改）；7.2 说明“让函数声明它写 console”已经能写（A4），但整支还因两处保守读法拒在提交处。⇒ 按任务许的退路：**图 5 用最小版**（第 1–6 节，它就是要进论文的那份读数），真程序这次以本节两条为证记“未做出 + 原因”。**这不是“图 5 做不成”**：最小版已经做出并复现；要把它搬到真 MNIST 程序上，需要下面三件，缺了就只有最小版。

要让真程序上复现，需要三件：**(i)** 块能锚到那个乘（它写在这张图之外：用 `graphs(d)` 挑到它所在的那张图，再在该图的 `nodes` 里选；真程序 `nodes=9 muls=0` 就是读的范围问题，不是区域看不见，见 7.1）；**(ii)** 插入的写由编辑 API 接进所在区域出口 `GATE`（**A5 已修**，§8 第 7 条）；**(iii)** 把 (a)(b) 两处保守读法处理掉（A6 或补标准库声明）。

## 8. 发现的缺陷与待办（本页不修，交决策者/协调者）

1. **设计页第 2 节的 `log_result` 例子跑不起来。** `docs/design/graph-editing/README.cn.md` 第 2 节把 `exit(d)` 的节点当实参传给参数类型是 `float` 的函数体，`check` 能过、`run` 就报：

   ```
   refused: { kind: InvalidArgument, message: Invalid argument of 'graph.inline': argument 1 of the argument list has type Node, the function value's parameter is float., location: fig5_collision.cml:13:17 }
   ```

   对应测试 `test/cases/probe/editview/sec2_log.cml` **只被 `check` 过，从没被 run 过**（`test/plans/probe/editview.plan.toml` 里它是 `args = ["check", "${case}"]`）。⇒ 文档例子与运行期 API 不一致：**插桩遍无法把被插函数里的“值”交给插入体**，只能插不带参的体（打印常量/标记），或用 `order` 显式排序。这条直接决定图 5 的例子怎么写。

   上面这条原文里的 `fig5_collision.cml` 是当时那个探针（它只用来暴露这一条类型错误），已被 `v4_draft.cml` 取代；原文一字未动。
2. **（改写：不是缺陷，2026-12-04 实测）`nodes(d)` 给的是被打开函数这张图的全部区域**（第 7.1 节）——区域是节点上的属性，不是另一张图。真程序上够不到锚点，是因为那个乘写在这张图**之外**（被调函数里，或另写出来的图里，`kGraphRefNested`）。读法是 `graphs(d)` + 各图自己的 `nodes`；`nodes` 的范围不改（A3 裁定：改大在 `feat/opt` 上新生 8 条红，见 7.1）。
3. **（已修，A1）提交被拒此前是当场故障、不是值**（旧的第 6(a) 节）⇒ 决策者原话“施加结果是错误值”当时要对半改：现在是 `{kind: GraphInvalid, …}` 的值（§6(a) 的读数，exit 0）。本页 §3 的判词取在 A1 之前，文字未变。
4. **（已修，A4）含 `sync { }` 的函数无法如实声明 `uses var console`** —— A4 之后可以声明（第 7.2 节的读数：`ids 0` / `[answer] 0`，`EXIT=0`）；承诺照旧被量：同一支声明成 `pure` 仍拒，判词精确到 `console`。
5. **草稿图不可导出**：`std::gir` 只打静态程序，运行期造出的草稿在提交处即被拒、进程退出，没有可导出的对象（第 4 节）。
6. **（待核 API，不是缺陷）`replace(out, w)` 不该放宽**：`w` 由 `out` 算出时，直接替换会成环，所以拒绝是对的。想要的是**“把 `out` 的其他使用者改接到 `w`”**这个另一个操作（改使用者、不动 `w` 自己的输入）。**定版后按设计页核现行 API 有没有**；没有就提出来立项，**不放宽 `replace`**。

7. **`inline` 块的插入契约：插入的 `println` 不被执行时应当接线或拒绝**（`D-1204-185`；**已修，A5**）。设计页 `§7:125` 把“挂 `GATE`”派给 `inline` 自己（「这个“用到”是 `inline` 自己挂上去的……哪怕该区域此前一个写也没有」，2026-11-20）；**修法**：`inline` 挂写前先确认所选区域有没有出口 `GATE`，没有就按前端 `Builder::layRegionWriteEdges` 同一份机制（`runtime::layRegionGate`）补一个——区域的值仍是第一个普通输入、写挂在它的 `Sync` 等待里、写与写之间不加边，补完把这一批写挂上去（`src/stdlib/graph/txn.cpp:782-838`；没有出口 `GATE` 时原来直接 `return 0`，所以“区域本来没有写”是唯一漏掉的一格）。

   **判据 (i)**（提交成功时每次执行；用例 `test/cases/modules/graph_function/inline_lays_the_region_exit_gate_it_was_missing.cml`，`std::nvm`，`EXIT=0`，`stdout_exact` 逐字）：

   ```
   result = 9.0
   [call] 9.0
   [untouched] 9.0
   ```

   形状：`square` 声明 `uses var console` 但一个写也没有 ⇒ 前端没给它铺出口 `GATE`；在纯 `mul` 节点上 `inline` 一段带 `println` 的体 ⇒ **A5 之前提交成功却一行都不打**，现在 `result = 9.0` 每次执行；被改的函数答 9.0，原函数不动、不打印、答同样的 9.0。

   **判据 (ii)**（缺先后时提交被拒；用例 `.../inline_leaves_the_writes_unordered_and_the_commit_refuses.cml`，`EXIT=0`，拒绝是块的错误值、程序继续）：

   ```
   [refused] GraphInvalid: 'graph::commit' committed a graph whose conflicting effects are not ordered: node 4 of graph 'square' (:io/println), in one region of graph 'square', has no order against node 10 of graph 'square' (:io/println), and at least one of the two writes (write console / write console): no data edge, no sync edge, no order edge and no region's GATE input makes one wait for the other, so the commit would publish two effects on one resource that the program leaves free to happen in either order
   square 9.0
   [untouched] 9.0
   ```

   形状：`square` 自己就 `println`（区域里已有出口 `GATE`、并在等那句），在纯 `mul` 节点再 `inline` 一段 `println` ⇒ 两个 `console` 写、无一先后 ⇒ **`order` 自己的判词拒绝**（不是为这次 splice 新造的规则）——**这正是图 5 要的那条读数**。

   **“写”的选取不是白名单**：沿用 `facts::nodeIsFreelyArrangeable`（模型自己的“自己排不出先后”谓词）加 `regionWithin`、排除 `GATE` / 分支值 / 区域属主 / `Dead` ⇒ **按效应推断选，`println` 只是形态**；`:fs/write`、句柄写、会 fault 的计算一样会被带上去。
8. **标准库 `numel::<T>` 只有声明、没有体、也没写资源子句**（`src/stdlib/array.cml:304`）⇒ 按保守读法算“任何资源”，于是把声明了 `uses var console` 的 `train_loop` 整支拒在提交处（第 7.2 节的 `GraphInvalid` 读数）。同类的还有 `step(...)` 那条调用链。**归 A6 还是补标准库声明，等决策者定。**

## 9. 读数与出处

- 宿主 `tangshan88`（Linux，8 卡，CUDA 12.3）。`[provenance]` 行原样（各次运行；装是同一棵树上的增量构建，`BUILD_EXIT=0`）：
  - A 支拒绝那次：`[provenance] tip 3f213971863b4829c3b1f96bc45391d538a02016 | binary built 2026-12-04T12:58:17+08:00 | artefact camel mtime 2026-12-04T12:58:17+08:00 sha256 df6014022de9 | tree /home/zjwei/camel-work/rec-879873f8 | tier fast | jobs 1`
  - B 支对照：`[provenance] tip 84c04ae86c57d3e296daed8545b248b3855effbe | binary built 2026-12-04T13:05:31+08:00 | artefact camel mtime 2026-12-04T13:05:31+08:00 sha256 b6b6ba0fc582 | tree /home/zjwei/camel-work/rec-879873f8 | tier fast | jobs 1`
  - 静态图 DOT：`[provenance] tip fc1fd3b372bdcc544e1f40987029b7af6c0445fd | binary built 2026-12-04T13:01:10+08:00 | artefact camel mtime 2026-12-04T13:01:10+08:00 sha256 2c6b22e468f3 | tree /home/zjwei/camel-work/rec-879873f8 | tier fast | jobs 1`
  - 效应检查两条：`[provenance] tip 8529dca0bfa8a28ea4c50c34cfcff117a9bba036 | binary built 2026-12-04T13:06:34+08:00 | artefact camel mtime 2026-12-04T13:06:34+08:00 sha256 330c46380534 | tree /home/zjwei/camel-work/rec-879873f8 | tier fast | jobs 1`
  - 前提那次（本页第 3、6 节的最早读数）：`[provenance] tip 1a9db8671dd2cbcb8910ed919409da13e8aa92eb | binary built 2026-12-04T12:48:20+08:00 | artefact camel mtime 2026-12-04T12:48:20+08:00 sha256 c8beb8cee1ee | tree /home/zjwei/camel-work/rec-879873f8 | tier fast | jobs 1`
- 运行装置：`internal/tools/camel-remote.ps1 -Path D:\Temp\rec-879873f8 -Plan test/plans/probe/fig5-rejected-commit/commit_rejects.plan.toml -Jobs 1 -NoGpuWatch`（`-FetchFile … -FromThisRun` 取原文）。每次 `BUILD_EXIT=0`；构建是增量（`BUILD_SECONDS≈15–35`），没有为图 5 另起 release 构建。
- `[load]` 读数（1m/5m/15m，各次运行前后）：`149.93/149.8/123.33 → 113.58/140.8/121.17`、`120.9/139.92/121.37`、`105.33/130.12/120.08`、`114.53/122.91/118.28 → 101.84/105.52/113.5`、`155.11/132.17/121.77`。**宿主全天在 100–155，读数只当“拒/不拒”的定性凭据，不当时间读数。**
- 程序与计划（本枝）：`test/cases/probe/fig5-rejected-commit/v4_draft.cml`、`v5_chain.cml`、`v3_pure_target.cml`、`v3_no_declared_effect.cml`、`v3_pure_anchor.cml`、`mnist_train_instrumented.cml`、`mnist_train_plain.cml`；`test/plans/probe/fig5-rejected-commit/commit_rejects.plan.toml`。
- **确认跑（改名之后，六条用例全绿，锁住本页六处读数）**：
  ```
  [INFO] tier: fast, tests: 6, jobs: 1
  [PASS] fig5_rejected_commit.pure_anchor_refused              35.28 ms
  [PASS] fig5_rejected_commit.chain_anchor_passes              43.98 ms
  [PASS] fig5_rejected_commit.effect_answered_first            36.09 ms
  [PASS] fig5_rejected_commit.no_head_type                     50.36 ms
  [PASS] fig5_rejected_commit.static_graph                     42.19 ms
  [PASS] fig5_rejected_commit.mnist_anchor_unreachable        347.77 ms
  [provenance] tip d43c16a60e272d5ca2bba2c24dcb90a4355ab362 | binary built 2026-12-04T13:14:54+08:00 | artefact camel mtime 2026-12-04T13:14:54+08:00 sha256 caa149029394 | tree /home/zjwei/camel-work/rec-879873f8 | tier fast | jobs 1
  [SUMMARY] total: 6, pass: 6, fail: 0
  [TREE] clean: the run left nothing under the checkout (git status --porcelain -u normal: 0 before, 0 after, 1235 directories watched)
  TREE_STATE=clean stage=after-plan
  RUN_EXIT=0
  [load] 72.99 70.94 91.06 before -> 87.33 74.39 91.67 after
  ```
  六条用例各自 `expect_exit` / `expect_stdout_contains` / `expect_stderr_contains` 把上文的判词与读数锁住（拒的两条期望 `PassEffectOrder` / `PassEffectBeyondType`，通过的两条期望 `edited = 7; original = 7` 与 `IndexOutOfRange`）。
- `lane-editview-commit` 的读数（§6(a) 的两条判词、§6(d) 的链上锚与“插进纯节点不执行”那支；`-Build release`、`std::nvm`、EXIT=0）：由该车道在其枝上取，本页**照抄原文、一字未改**；本页其余读数都取在 `docsgen/fig5-rejected-commit` 树上、**A1 之前**。
- 原文与日志：`raw/`（本页目录）与 `D:\Temp\aa-fig5-*.log`。
- 判词原文里的 `test/cases/probe/lane-editview-a/…` 是**改名前**的路径（用例现位于 `test/cases/probe/fig5-rejected-commit/`，计划为 `test/plans/probe/fig5-rejected-commit/commit_rejects.plan.toml`）；**原文一字未动**，`raw/README.txt` 也写了这条对照。
- **`camel-remote` 的退出码不是计划的红**：每次运行的最后都有一条 checker 失败，唯一失败的是 `check-doc-links`（本枝既有、与图 5 无关）：
  ```
  [camel-remote] --- check check-doc-links: node scripts/check-doc-links.mjs --citations ---
  benchmarks/cc/paper-data/count-library-lines.mjs:9: 'CC2027/eval/draft-numbers.md': no such file
  test/plans/feat/linear/var_reference.plan.toml:2483/2485/2487: names a line; cite '…cpp#Symbol' instead
  4 unverified citation(s)
  [camel-remote] --- check-doc-links: exit 1 ---
  __CAMEL_REMOTE_CHECKS_FAILED__
  ```
  计划本身在早先那次运行里是 `[SUMMARY] total: 1, pass: 0, fail: 1`（这一条**就是**被拒的读数），`[TREE] clean`、`TREE_STATE=clean`、`[TOKEN]`/`[SLOT]` 正常。
  **`RUN_EXIT` 是计划的退出码，checker 的失败另计**（`__CAMEL_REMOTE_CHECKS_FAILED__`）：改名后的确认跑六条全绿时 `RUN_EXIT=0`，同一次仍然有上面那条 `check-doc-links: exit 1`。所以本枝的“退出码 1”不要读成图 5 的红。


- **两条工具口径（今晚还会绊别人）**：`expect_stdout_contains` / `expect_stderr_contains` / `expect_stdout_not_contains` 必须写成**列表**（写成字符串会被逐字符断言，runner 直接判 `<invalid plan>`）；Camel **拒绝不可达语句**（`This statement cannot run: the 'return' written before it gives the value of this block`），想让探针读到结果就收尾，要改分支条件（本页的 MNIST 副本改的是 `main` 默认的 stage），不要在 `main` 里早 `return`。
