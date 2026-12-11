# 一个秩 0 的值落进"类型声明是张量"的端口，算不算合法操作数

一问一答，问的是语言作者（负责人）那一层的判断；下面的读数都在现尖上量过。

## 现象

`tensorMetadataArg`（`src/stdlib/tensor/ops/support.cpp:33`）在 `isTensorType(argType)` 为真、而
`args.arrayValue(index)` 返回 `nullptr` 时抛兜底故障：

```
src/stdlib/tensor/ops/support.cpp:48
  throwRuntimeFault(RuntimeDiag::RuntimeError, "Tensor argument holds a value with no dimension");
```

它自己不取维度，只去要那个 `Array*`；同函数 `:41-47` 的注释把话写死："静态类型承诺一个指针的槽里放
的是元素本身，当这个值没有维度时"（原文：a rank-0 result stays an array only where the type it is
read by says so）。

它今天有 **17 个调用点**（`allowArray=false` 那一支），三个红的入口都走它：

- `test/cases/modules/onnx/cc/backward_collect.cml:50` `array_loss(acc)`（`acc * acc` 再整归约 `sum`，
  归约结果是 `T`、不是张量，回形状靠 `sum_to*` 那一族 `broadcast_like`）；
- `test/cases/modules/autodiff/library_tuple_state_while_write.cml` 的 `float(sum(h))`，反向在运行期
  生成的 `loop25.tape.pb` 里走同一个入口；
- 崩溃族里由信号变成具名诊断的那条 `autodiff.tuple_state_while_write.fvm`，打的也是这一句。

## 两条读数的边界（不要混）

1. **这一句是兜底码**：`RuntimeDiag::RuntimeError` = `runtime/0x000000`
   （`src/kernel/diagnostics/registry.tsv:482`），注释列原文："The runtime has no diagnostic of its
   own for this fault: every fault falls back to this code, so the message is all there is."。
   ⇒ **两处带同一句尾巴，只说明两处都用了兜底码，不构成"同一个故障"的证据**（这一条已经推翻了我
   先前的一处记录）。
2. **判"上游还是这里"**：`support.cpp` 这一支不取维度、只取指针，所以它是**消费者报账**；
   生产者在上游——最可能是 `zeros::<T>(extents)` 在 `extents` 为空时，把秩 0 的值挂到
   `broadcast_like(t, like)` 的第 2 个操作数上（`src/stdlib/tensor.cml:530`，`like` 以
   `tensorMetadataArg(norm, 1)` 读）。

## 要判的那一句

**一个秩 0 的张量值，落在"类型声明是张量"的操作数位置上，是合法操作数（那就该在消费者这里装箱 /
按秩 0 处理），还是不合法的（那就该在上游按"这里需要一个数组"具名报错）？**

- 若判**合法**：改法在消费者一处——`support.cpp:59-68` 已经有一模一样的装箱 idiom，只是它今天只覆盖
  "类型是标量"的那一支；把 `isTensorType && arrayValue == nullptr` 并进同一条路。影响半径 = 一个函数、
  17 个调用点。
- 若判**不合法**：改法在上游，且要一条**新诊断**（"这里需要一个数组，收到的是秩 0 的值"），
  不能继续落兜底码。

## 我的默认（不等回答就这么走）

**按"合法、在消费者装箱"准备**，但**今晚不动 `src/`**：这一改会让 17 个入口的行为一起变，而
`1087`/`1090` 的 place/种子修复正在同一片代码里做（`pullback.cpp`），两边同时改 `std::` 的张量取用
会让"哪一改引起的"说不清。顺序是：先落 place/种子那一处，再单独做这一处。

## 这也顺带记一条

`1089` 的另外两处**不是同一个错**，各自的处置也不同：
② `MemoryExhausted`（`growable.cpp:72/87/99`）的限是 `mm.h:39` 的 `2048 * MB` 默认值，而
`sort_reference` 的 200k 元素 ≈ 1.6 MB/份、`bootstrap_medians` 最坏 ≈ 4.2 MB ⇒ **余量五百倍上下，
不是"限太小"，是分配不回收或按轮复制成了平方级**；它和 `1077` 是**同一个限、两种成因**，修法要分开。
③ `vjp.cml:185` 的 `split has no rule for this function` 是 `refusal_text.cpp:71-79` 的**通用句**，
说明 `buildSplitGraph` 那次 stop 既没有位置也没有原因（`walk_stop.h:31-40` 两个字段都空）；
而 `test/plans/feat/modules/autodiff_library_forward.plan.toml:72-78` **本来就钉着这句文案**是期望的拒绝
⇒ 先判"这条红是期望 exit 0 还是期望这句拒绝"，再谈要不要补位置与原因，**不要先补规则**。