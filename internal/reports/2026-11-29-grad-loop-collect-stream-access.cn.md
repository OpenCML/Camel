# 把在点判据接进 stream 路径：两条接入路线与探针读数

**类型**：只读判断（**不改 `src/`、不改用例、不改 plan**）。前两页：
`2026-11-29-grad-loop-collect-alloc.cn.md`（`bcc94c11a6`，分配数随轮数线性）、
`2026-11-29-grad-loop-collect-ir.cn.md`（`03cac6914b`/`bbac2e082c`，落点是每条 state 上一次复制 append）。
A（`8000c58038`）已量出**对本用例无效**：判据根本没接上区间 `for` 的路径。这一页只答"能不能接、接哪条路"。

## ① 两条接入路线（各自要动哪几处、动的是接入点还是收集语义）

**路线 (a)：在 `buildStreamLoop` 里也调一次 `markLoopStateInPlace`。**
`buildStreamLoop`（`builder_control.cpp:4225-4557`）内部**确实建了 body arm**（`:4405-4556` 的
`bodyPart = buildArm(...)`），机器的口固定为 `$stream`、`$done`、`state_0…`（`:4330`、`:4358-4362`），
所以"再调一次"在结构上有落点。但判据现在假设**只有一个额外口**：
`markLoopStateInPlaceOne` 取 `portAt = index + (loopHasIterable(loop->loopKind()) ? 1 : 0)`（`:5052`），
而 stream 机器有两个额外口（stream、done）⇒ 这个下标会落在 `$done` 上（探针读数见 ②），
判据会在"state 是数组"那一步（`:5048-5051`）**静默返回**；同时 body 的值是机器 tuple
FILL（`stream'、done'、states…`，`:4306 machineStateOf`、`:4511-4513`），逐状态解包也要加同样的偏移
（对照 `:5000-5030` 已有的 k>1 解包）。
**要动**：一处新调用（`buildStreamLoop` 内、`:4557` 之后）+ 判据的两个索引假设（port 基准 2、component 槽基准 2）。
**动的是判据的接入点与其索引假设；不动收集语义。**

**路线 (b)：把收集/原地两条机制提前到 `:4226` 之前。**
`visitLoopNode` 在 `:3519` / `:3526` 就 `return buildStreamLoop(...)`，而程序写的那个 round body
是在 `buildStreamLoop` 内部 `:4405` 才建的（`bodyPart` 在 stream 路上**不存在**）。"提前"因此等于
**先建一遍 body**（或在 `:4226` 前重构出 arm 再传进去）；并且 `collectLoopAppends`（`:4839-4957`）
会改 body 的 output/type 与 loop 的值类型（收集槽语义，`:4114-4120`、`:4124`），
而 stream 机器的 tuple 布局与 driver 的 `collectionCount` 读法都要跟着改。
**要动**：`visitLoopNode` 的早返回分支 + `buildStreamLoop` 的 body 构造（重复构建或接受预建 arm）
+ 收集槽语义一致性。
**动的是收集语义与构建顺序，不是接入点。**

## ② 探针读数（区间 `for` 的形状，打点在 `buildStreamLoop` 里）

临时编译期打点（`buildStreamLoop` 内、建完 body 之后；**跑完已从树里删掉**）：

```
[probe-stream] k=1 stateCount=1 ports=3 iterable=1 portAt=1
[probe-stream] port[0] users=2 data=0 fill=0 oper=0 port=1     // $stream
[probe-stream] port[1] users=0 data=0 fill=0 oper=0 port=1     // $done  ← 判据现在的 portAt 落在这里
[probe-stream] port[2] users=2 data=0 fill=0 oper=0 port=1     // acc（program 的 state）
[probe-stream] value fill=0 oper=0 join=1; arms=2              // body 的值是 JOIN，2 个 arm
```

- state 口 **用户数 = 2**，body 是 **2 个 arm 的 JOIN** ⇒ 与"A 判据要求用者数 ≤ 臂数"对齐（2 ≤ 2）。
- 判据现在算出来的 `portAt = 1` 指向 `$done`（bool，用户 0）⇒ 接不对下标就什么都读不到，且**没有诊断**
  （`markLoopStateInPlaceOne` 一路 `return;`，`:5046-5058`）。
- 对照读数（上一页）：数组迭代形状进判据时 `nexts=1 portUsers=1`，判据通过、append 变
  `:struct/append_arr_owned`，1000 轮分配 **2**。

## ③ "只要把 `:5105` 那条判据接上，1000 会不会变 2"

- **实测**：数组迭代形状接上后 **1000 → 2**（上一页的读数，`1998.0 / 2`）。
- **推断（标明是推断）**：区间形状若按路线 (a) 接对 `portAt` 与 component 槽基准，
  state 口 2 个用户对 2 个臂，"用者数 ≤ 臂数"会成立 ⇒ append 同样变 `_owned` ⇒
  **大概率也是 2 量级**（进入时一次 `copy_arr`，`:5176-5190`；之后按 `capacity_*3/2+1` 增长，
  `src/kernel/core/rtdata/array.cpp:1014-1015`）。**这条是推断，没有量**：量它必须改代码（本轮只读）。
- 推断成立的两个前提也写在这里：① 判据解包机器 tuple 时按 `2 + j` 取分量；② 收集槽与 in-place
  不冲突（在 stream 路上，`collectLoopAppends` 目前在早返回之后、根本不会跑）。

## ④ 值不值得做（一句，判断不是结论）

**值得做，且比 B 小**：路线 (a) 只动"判据的接入点 + 两处索引基准"，不碰收集槽语义、不碰 driver，
也不碰 autodiff 的取值索引；但它**到不了 `expected = 1`**（到 2 量级），要 1 仍然得走收集槽那条路。
两条路我都不选、都不改。

## 边界与 provenance

- 只读：`src/` **一字未改**（探针跑完用 `git checkout` 还原，见下）；用例与 plan 未改；前两页未改。
- 探针读数命令：宿主 `out/latest`（树 `lane/order-bearing-terms @ bbac2e082c` + 临时打点，重建后运行）
  `camel test/cases/loops/grad_loop_collect.cml std::macro`；打点在 `buildStreamLoop` 建完 body 之后，
  输出走 stderr，读数见 ②。**打点已删**，`git status --porcelain -uall` 为空。
- 分配数读数（1000 / 10 / 2 轮）见两张前页；本页没有新增分配数读数。