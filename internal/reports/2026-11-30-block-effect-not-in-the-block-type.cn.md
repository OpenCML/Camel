# 2026-11-30 块的值类型不带效果位：`sec2_log` 的真因（`D-1130-049` 的 ①）

本页回答一个问题：`edit`/`view` 块的**值类型**从哪儿来，为什么它比声明少的正是效果那一位
（`uses var console`）。结论先行：

> **`edit` 块的值类型就是块头那个函数的类型 `F` 外加一个 `!`（`commit_of::<F>(d, f) => F!`），
> 而体测出来的效果写在了块闭包这个图上，从没写到 `F` 上。** 所以"块的值类型 == 声明返回类型"
> 这条判定**按定义就不成立**，不是某处漏了一次比较。

这不是任务 539 的 `exit(d)` 那一条：本页的读数在 `3703e2d2cf`（`exit` 还是 `Node?`）上就能复现，
与 `exit` 收成 `Node` 与否无关 —— 两条红是两个独立的缺口，`exit` 修好之后 `sec2_log` 露出的正是这一条。

## 一、两条类型串（原文）

最小程序（探针，未提交）：

```cml
func log_result(f: (x: float) => float) => ((x: float) => float uses var console)! {
    return edit d = f {
        println(`a line`)
        f
    }
}
```

```
(edit_block_with_an_effectful_result)/…/test/cases/probe/block_effect/edit_block_with_an_effectful_result.cml:4:5:
[Error]: Return type '((x: float) => float)!' does not match the function's declared return type
'((x: float) => float uses var console)!'. Ensure that the value returned from the function matches the type
specified in the function signature: (f: (x: float) => float) => ((x: float) => float uses var console)!.
No implicit conversion is applied: convert explicitly, for example float(x) for a number or 'x as T' for a
module type. (name=SemanticDiag::ReturnTypeMismatch, code=0x03000011)
```

- **推断出的（块的值）**：`((x: float) => float)!`
- **声明期望的**：`((x: float) => float uses var console)!`

差的就是 `uses var console` 这一位 —— 体里 `println` 写 `console`，闭包图是量到的，值类型上没有。

（同一支探针里 `view` 形态的声明写法不同，那不是本页的题；`view` 的值是体自己的值，不经过 `F!`。）

## 二、值类型从哪来（三处原文，一条链）

1. **块降级把提交写成 `commit_of`**：`src/compile/src/gct/builder_expr.cpp:282-284`
   ```cpp
   node_ptr_t commit = tree_->makeLink(3);
   *commit << tree_->makeDRef("graph::commit_of") << tree_->makeDRef(headRoot)
           << tree_->makeDRef(overName);
   ```
2. **`commit_of` 的结果类型就是 `F!`**：`src/stdlib/graph.cml:559`
   ```cml
   export func commit_of::<F>(d: Draft<F>, f: F) => F! when is_function::<F>() {
   ```
   其中 `f` 是块头那个值，即 `F` = **块头函数的类型**（`(x: float) => float`，写它的时候没有
   `uses` 从句）。⇒ 块的值类型 `F!` 里根本没有地方放效果。
3. **闭包图的签名是另一件东西**：`src/compile/src/gir/builder.cpp:1891-1915` 把量出来的足迹
   **写到闭包图自己的签名上**：
   ```cpp
   inferredSignatures_.insert(graph.get());
   if (const auto measured = footprintOf(graph.get()); measured.has_value() && measured->anyOf.empty()) {
       camel::core::sem::ResourceSignature published = *measured;
       published.spelling                            = false;
       graph->setResources(published);
   }
   ```
   写的是 `graph->funcType()`（块闭包这个图），**不是**块头那个 `F`，也不是块的值类型 `F!`。

⇒ 效果并没有"在半路丢了"：它**从来没被放到值类型这条线上**。量它的人（gir）量的是块闭包图，
用它的地方（返回类型检查）看的是 `F!`。

## 三、为什么闭包自己的类型也帮不上：合成类型的签名是 Generic

`src/compile/src/gct/builder_expr.cpp:308-313` 造块闭包的类型：

```cpp
FunctionTypeFactory factory; // a view's root is a parameter; the result is the block's value
const bool hasRootParam = !isEdit && rootType != nullptr && !headRoot.empty();
if (hasRootParam) {
    factory.addNormArg(headRoot, rootType, false);
}
FunctionType *type  = factory.buildOpen();
```

**没有一次 `setResources(...)`**。而"写出来的类型"那一侧是这样的：
`src/compile/src/gct/builder_type.cpp:800-813`

```cpp
// The clause the type writes (design effects plan 3.1): what a call through a value of this
// type touches. A type without one stays Generic, which promises nothing...
const sem::ResourceSignature resources = resourceSignatureOf(ast, built);
```

而 `resourceSignatureOf`（`src/compile/src/gct/builder.cpp:1189-1200`）第一件事就是**去 AST 上找
从句节点**，找不到就返回空签名（Generic）：

```cpp
sem::ResourceSignature
Builder::resourceSignatureOf(const AST::node_ptr_t &funcTypeAst, const FunctionType *built) {
    sem::ResourceSignature signature;
    const AST::ResourceClauseLoad *clause = nullptr;
    ...
    if (clause == nullptr || built == nullptr) {
        // No clause: a type that promises nothing about resources (Generic).
        return signature;
    }
```

⇒ **合成类型（块闭包）永远是 Generic**，因为程序里没有一个从句可读；这是设计使然，不是疏漏。

## 四、判断：这不是"一处能补"

要让它成立，值类型 `F!` 必须变成"`F` 的效果位 = 体量出来的集合"。可选的做法都在**类型面的语义**上，
不属于补一处代码：

| 可能的做法 | 代价 / 为什么不是一处补 |
|---|---|
| 把量出来的足迹写到块头函数的类型上（`F` 就地改） | 块头那个函数值可以被别处读（`overName` 绑的就是它），改它等于把**这个块体**的效果发布成一个类型别的读者也在用的承诺 |
| 让 `commit_of` 的结果类型由一个"按块头类型 + 体效果"合成的新类型给出 | 这要求一个**新类型构造**（带效果的 `F`），目前没有：`commit_of` 的签名是 `F!`，它在 stdlib 里 |
| 把"块的值类型 == 声明返回类型"降级成一条**专门的检查**（按块的语义判，而不是按类型相等判） | 这是一条新判定，属于设计口径（`D-1130-049` 推迟 ① 说的就是它"按定义成立≠查出来成立"），不是补丁 |

三条都不是"在一处把丢掉的位补回来"：效果集合在 gir 才量到，而值类型在 gct 就已定型（`F!`），
中间的桥（带效果的 `F`）今天不存在。**结论：不能一处补，本页只交读数与判断。**

## 五、"少一位效果，就是少一条检查"

这条缺口的影响不只是 `sec2_log` 一条红：

- 块的值类型永远比声明**少效果位** ⇒ 任何"返回值类型必须等于声明返回类型"的检查，在块上**必然失败**，
  只要声明写了 `uses`；
- 反过来说，声明写 `pure`、体却写 `console` 的那一类**也不会被这条检查挡住**（值类型上的集合是空的，
  与 `pure` 相等），所以这不是"太严"，是**这一位根本不参与比较**。

## 六、边界与后续

- 本页只读：未改 `src/`、未改计划、未加 `known_fail`、未碰 `src/stdlib/graph.cml`（`task-539`/`task-374` 持有）、
  未动 `inline`/`replace` 签名、未放宽 `checkOperator`。
- 读数树：`3703e2d2cfa1ad132e6eb14bc0e890b172a0083f`（只读 detach），探针跑完即删。
- 后续若要做，问题要别人回答：**块的值类型该由哪一层给出**（`commit_of` 的类型、块降级合成的新类型、
  还是把这条判定从"类型相等"改成"块的语义检查"）。本页不主张其中一条。