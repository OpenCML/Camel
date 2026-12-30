# 从调用答案读出的函数成员

这篇记录一个读法：一个函数值先由一次调用交出，再读它的成员，再调用该成员。它说明 `split`
原来在哪个位置把代码读丢了、为什么"只补一个代码"仍不够、为什么线性成员由值半调用，以及
公共读取器现在只写一份。实现上，成员调用点沿答案调用穿过两层，读到成员 lifted code 的
`Bind` 及其所在的图；值半调用这个代码切口的 forward half，传入调用的值参数与捕获的值，
后向半调用 linear half，传入调用的切线参数与捕获的方向。值半不读切线。提升先在函数的工作
副本上把实参为已知函数值的调用特化一次（静态函数常量、捕获闭包、已知元组成员；原函数与
调用者不变），再构造 `split_transpose` 的升图时，把构造时就读得到代码的 source 当场切成
forward 并再提升，交出以 `Bind` 指向该 lifted forward code 的答案；切口沿这张 `Bind` 读
成员代码，不在后向重造答案。运行期才由数据决定代码的函数值在 `lift_split_transpose` 处
按名拒绝，不再落到运行期 `Oper` 回答 0.0。

## 1. 无 `std::macro` 的测试路径

测试计划 `test/plans/feat/transforms/compositions.plan.toml` 只把用例和运行后端交给 `camel`，
没有 `std::macro`。`grad`/`with_grad` 的说明写明它们要靠 `std::macro` 先把被求导的调用展开
（见 `src/stdlib/autodiff.cml` 的模块说明），所以在这个流水线里 `grad(f)` 是运行期的调用，内层 `vjp(g)`
也是运行期调用；外层 `jvp` 看到的是 `f` 体内一个目标已知的 `vjp` 调用，于是把它连同它交出的闭包
一起提升。这不是 macro 轮内的求值次序问题。

`grad(f)` 外层提升的记录形状是：

- `f` 的提升图是 588；`f` 体内节点 7 的答案是 `vjp(g)(w)`，`.1` 是它交出的回传函数，调用点是
  `...1(1.0).0`。
- 外层提升进入 `vjp::vjp` 的图 589（lineage 492），出口 7；它的闭包体是图 590，lineage 494；
  `g` 是图 592。`vjp` 的 `forward` 由 `src/stdlib/vjp.cml#vjp` 的
  `split_transpose(jvp(f))` 交出。

显式加 `std::macro` 时会先把 `vjp(g)` 展开，外层提升就不再见到 `vjp` 调用；两种入口的调用链
不同，不能把 macro 的复读当作原因。

## 2. 两层调用与共享读取器

`readFunctionAnswer` 从答案的成员节点读提升闭包的代码、原代码和捕获；`liftedMemberCallSiteOf`
从被调成员读提升代码。两者都调用 `split.cpp` 里的同一组读取函数：

- `functionLiftOperandOf` 按类型认出 `jvp` 的输入：一个一元算子的结果类型等于输入函数值的
  `liftedValueTypeOf`，它就是一次函数提升；不看 `transforms:jvp` 这个名字。
- `resolveFunctionValue` 沿函数值经过的 `Bind`、提升、成员读和调用向前找；遇到调用就进入被调图
  的出口，遇到答案成员就在被调图的出口元组里取成员；到 `Bind` 停下，返回闭包的 target（代码）、
  `bound` 捕获和捕获所在的图。闭包端口按类型能读出代码但读不到捕获时，返回 code 而不返回
  `bound`。
- `resolveMemberFunction` 是成员读的那一段：先解出答案调用，再进它的被调图出口取成员。
- 读不到时返回 `stopNode`/`stopWhy`。`readFunctionAnswer` 把它们记进 `ExitHalves::FunctionAnswer`，
  不再在来源不是 `Bind` 时静默 `return true`；代码未知和运行期才定都留下停点。

成员链不是一层。外层调用的 callee 是 `vjp(g)` 这次调用，不是 `Bind`；进入 `vjp` 的提升图的
出口，才得到 Vjp 闭包的代码。Vjp 闭包代码的出口是 `(y, lin_t)`；它的 `.1` 是一次 `forward(...)`
调用的答案成员，而 `forward` 在该图里是 **闭包端口**，其代码是另一张图
（`split_of_jvp_of_g_forward`），它的出口 `.1` 才是回传闭包的 `Bind`。所以读代码会穿过一次调用
答案和一次成员读；最终的 `Bind` 在 `forward` 代码那张图里，不在 Vjp 闭包代码里。

`readFunctionAnswer` 是通用的答案搬运：它只接受当前图里的 `Bind` 捕获，遇到另一张图的 `Bind`
只记录停点。成员调用点不受这条限制：它把答案调用的成员交给 `resolveFunctionValue`，若最终的
`Bind` 在另一张图，就把那张图作为 `site.lifted`（捕获所在的图），把 `Bind` 的 target 作为
`site.code`。于是 `memberCallCaptures` 和 `memberCallCaptureArgument` 读到的捕获与代码属于同一张
图，捕获可以在值半或后向半里重算，不需要把另一张图的节点搬进调用图。

成员代码的类型是 lifted 签名本身，不是具名的 `Jvp<F>` 应用。成员调用点按代码的函数类型接受它，
不以 `Jvp` 名字作门；它是不是一份可切的 lifted 闭包，由 `exitHalvesOf` 的形状和捕获读取再判。

提升前，`specializeKnownFunctionCallsBeforeLift` 在 `function` 的工作副本上把实参为已知函数值的
`Func` 调用特化一次：静态函数常量、捕获闭包和已知元组成员沿值边找到后物化为静态 carrier，由
`specializeDirectFuncInDraft`（或 `specializeBoundFuncCallInDraft`）读同一份 function-values-only
入口；已经封闭绑定的闭包走 `specializeClosureBoundGraphInDraft`。按设计原则 11.3，原函数和它的
调用者不改，改的是提升走过的副本；特化图的新 id 由 lift 的 `(calleeId, moving)` 缓存分开。
`transforms::jvp` 的 wrapper 调用留在原处，它的实参由 lift 自己读，不求值 wrapper。

`split_transpose` 的升图是 code 的交接点。构造时 source operand 的代码能沿 `Bind` 或 `Func` 读到
（闭包的 `Bind`、直接引用代码的 `Func`，或 `jvp(g)` 中 `g` 的 `Bind`/`Func`），提升就在当场把
source code 切出 forward、再提升 forward，节点改成 `Bind`，target 是这段 lifted forward 代码，
捕获是 lifted operand 的值与方向；下游读答案成员时沿这个 `Bind` 进入 forward 的出口取成员代码。
只有 source 代码在构造时还读不出（函数值来自闭包端口，代码由运行期的捕获决定）才保留
`lift_split_transpose`；运行期才定代码的函数值随后由 lift 按名拒绝（见第 4 节）。

## 3. 捕获与方向

读到 `Bind` 后，捕获就是它的 `captures`：值捕获在前，方向捕获在后，`closureCodeAsParams` 把两半
分成切口的两组参数。回传闭包的 lifted code 的捕获是 forward lift 代码的端口：

- 在这个形状里，捕获值和方向是 forward 代码的 norm ports（普通参数的值与切线）；答案调用
  `vjp(g)(w)` 的普通实参也正是这些值。Vjp 闭包与 forward 的 lifted code 有相同的 lifted 签名
  （都取 Vjp 闭包的值与切线参数，答 `(Result, Pullback)`），所以按位置映射成立：值捕获对答案
  调用的值实参，方向捕获对它的切线实参。
- 捕获是 with 端口时，按答案调用的 with 实参映射（`liftedWith`）。
- 提升体内算出的捕获，`memberCallCaptureLeaves` 追到它读的答案实参，`memberCallCaptureArgument`
  给位置，值半或后向半据此重算。
- 答案调用是约简闭包调用（callee 是当前图的 `Bind`）时，映射仍按 `closureCallShapeOf` 的
  `values`/`captures` 排 closure ports；callee 是计算值时按 lifted code 的 norm ports 排普通实参。
  计算 callee 的值里若有闭包端口上的捕获，它不是答案调用的实参，这一路径不搬运它。

`copyMemberPairCall` 定位实参时不依赖 `nested.forwardId` 的图是否已在当前 `program` 的图表里：
切口可能还只在自己的 program 中，那个查法会得到空图，把调用误当只值参数。`expected` 直接取
`params = closureCodeAsParams(site.code)` 的声明参数签名的普通参数数的一半；`site.code` 的闭包
给出 `valueCaptures` 且 `expected > valueCaptures` 时，调用实参只取前 `expected - valueCaptures`
个值实参（参数值），其余值由 `site.memberBind` 的 `Bind` captures 读。这样调用自己的切线不会
被当成捕获（2 个实参对 3 个参数的 arity 墙就是这一条）；不满足这个形状时才仍按值端口和答案
调用实参的旧分支排。

值半只取捕获的前一半，并只拿答案调用的值实参；方向那一半只由后向半取，后向半有调用的切线与
答案调用的切线实参。值半因此不读任何切线。

## 4. 值半调用切口，后向半只调线性半

后向半原来有一条重造分支：代码读不出时，在后向用答案调用的值参数和切线参数重造 lifted 答案，
取成员 `.1`，`split` 它在值参数上调用一次，取 `.1` 作为 `linV`，再在调用的切线上调用。这条分支
现在整段删掉，相应的"重造需要把答案 callee 和值参数当残差带过去"的 crosses 分支也删除；否则
`linV` 仍是后向图里算出的 `OPER`，transpose 仍会以 `call-value-computed-by-the-body` 拒绝，
线性例的 `PassEffectOrder` 也仍会出现。

现在成员调用点读到 `site.code` 后，落入 `copyMemberPairCall`：

1. `closureCodeAsParams` 把成员的 lifted code 切成 forward half 与 linear half，捕获（值和方向）
   成为两组额外参数。
2. 值半调用 forward half，实参是调用的值参数，再加答案调用给值捕获的实参；它交出的答案仍是
   `(result, lin)`，`lin` 作为残差投影到后向半。
3. 后向半只在调用的切线上调用 `lin`，并在切线参数之后补上方向捕获（`copyMemberCapture`）。
4. 值半不读切线；捕获方向只在后向半出现。`not-a-data-node` 和 `parameter-value-not-promised`
   不再出现，因为线性函数已经是切口的一等成员，不再由后向重算。

成员代码到运行期才由数据决定时，构造时读不到 code，节点保留 `lift_split_transpose`；`split`
的读取器只留下停点，不重造答案，也不按类型或名字猜代码。随后 lift 在 `liftOper` 的
`transforms:lift_split_transpose` 分支按名拒绝：`construct` 是
`a call through a function value whose code is chosen at run time`，`why` 说明 lift 需要函数
代码而边没有给出（函数值是运行期的分支、数组下标或字段），切口无法恢复成员，拒绝比交给
运行期算子回答 0.0 更诚实。`split` 不在类型层面统一拒绝这类函数值，否则可读的端口成员
（如 cube 的 `__g_494__`）也会被误杀。`grad_vjp_g_cube_scalar` 与 `grad_vjp_g_linear` 的
`jvp(g)` 在构造时能读到 `g` 的代码，走 `Bind`，不落这条支。

## 5. 公共读取器

`split.cpp` 里只有一份读取函数值位置的实现。`readFunctionAnswer` 和 `liftedMemberCallSiteOf`
都调用它；`memberCallCaptureLeaves` 和 `layerMemberOf` 也改用 `functionLiftOperandOf` 按类型识别
提升，不再检查 `transforms:jvp` 的算子名。函数值到运行期才由数据决定时 split 只记 `stopWhy`；
按名拒绝发生在 jvp 的 lift 的 `transforms:lift_split_transpose`，不是 split 的类型级拒绝，
也不是运行期 `Oper`。读取与转置的代码不新增按名字的例外。

## 6. 验证落点

- `grad_vjp_g_cube_scalar` 四后端给出 12.0 和 -6.0；`grad_vjp_g_linear` 的梯度是
  [2, 2, 2, 2]。`PassEffectOrder`、`not-a-data-node`、`parameter-value-not-promised`
  不再出现在这两个用例里。
- 线性的转置图读到 open-rank 数组时经过 `tensor:pick_at`；jvp 规则按读的 rank 找到它的 forward
  规则。本页的切割不按算子名加例外。
- `jvp(jvp(f))` 与 `g` 捕获外层值的同形例，结果和手算一致。
- `jvp_recursive_self_pass` 的递归自传终止：`recursion value=-2.0 tangent=4.0`。
- 运行期数据决定函数的负例由 lift 在 `transforms:lift_split_transpose` 按名拒绝（非零退出、
  空 stdout），不再输出 0.0；缺陷线决定计算还是保留拒绝。
- 含闭包元组的 pair 与 `nested.confusion_two_captures` 仍失败：前者在 lift 的捕获闭包递归里
  栈溢出，后者命中同一条运行期拒绝；二者留给捕获闭包的后续工作，不在本页已落修复内。
- 新期望按规则 29 单列；读取与转置的代码不新增按名字的例外。
