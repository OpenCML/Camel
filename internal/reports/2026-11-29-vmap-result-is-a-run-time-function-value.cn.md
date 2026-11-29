# `vmap` 的产物是一个运行期的函数值

- 时间：2026-11-29
- 缘起：`test/plans/feat/transforms/compositions.plan.toml#compositions.grad_vmap_f.nvm` 与 `.fvm` 两条红，尖 `52f9b43d41` 上复现；两条 stderr **同 sha256 `75ba4168…`、同 779 字节、同句** ⇒ 一个原因
- 对象：`src/stdlib/autodiff/pullback.cpp#evidentFunction`、同文件 `:1118-1126`（覆盖面注释）、`:1127-1132`（本模块认得的宏名单）
- 相关：`internal/questions/2026-11-29-two-entries-and-one-discarded-value.cn.md`（另一件事）

一句话：`grad(vmap(sq)(batch))` 里被调的那个函数值是 `vmap(sq)` 的**运行期产物**，而求导只认 `evidentFunction` 判得出身份的那些函数值 —— **这是今天不支持，不是规则写漏了。**

## ① 诊断原文（两侧逐字相同）

```
(grad_vmap_f)…/grad_vmap_f.cml:24:20: [Error]: An error has occurred: autodiff: cannot
differentiate through this call of a function value: which function it calls is not evident where
it is called: the function is computed at run time. A call of a function value is differentiated
when the function is named, or built by a lambda, in the function being differentiated or in a
function it calls, and gets from there to the call by being bound, captured, passed as an
argument or returned. [the function value is chosen here at 24:16] The runtime has no diagnostic
of its own for this fault: every fault falls back to this code, so the message is all there is.
(name=RuntimeDiag::RuntimeError, code=0x04000000)
```

两条红的读数（`-Jobs 1`，尖 `52f9b43d41`，`[SUMMARY] total: 26, pass: 6, fail: 2, known failures: 18`）：

| 用例 | sha256 | 字节 |
|---|---|---|
| `compositions.grad_vmap_f.nvm` | `75ba4168363d6d0c00628448a25514939094360acd6603594efe565bcd47dc95` | 779 |
| `compositions.grad_vmap_f.fvm` | 同上 | 779 |

用例第 22-25 行：

```camel
with <batch: f32[]>
func over_batch() => f32 {
    return sum(vmap(sq)(batch))
}
```

`:24:20` 是 `vmap(sq)(batch)` 那个调用，`:24:16` 是 `vmap(sq)` —— 诊断自己指出"被调的函数值在这里算出来"。

## ② 覆盖面写在两处，而且是同一件事

**第一处，诊断自己**：可求导的函数值只有六种来路 —— **named / built by a lambda / bound / captured / passed as an argument / returned**，且要在被求导的函数（或它调用的函数）里产生。`vmap(sq)` 不在其中：它是**一次调用的结果**。

**第二处，代码**：`src/stdlib/autodiff/pullback.cpp:1080-1082`

```cpp
/// The function a function value is, where the graph itself says so: a constant function, or a
/// closure built in this graph (a construction over a constant function). Null for anything
/// else (a port, the result of a branch or of a call, an element of a container).
::Function *evidentFunction(gc_node_ref_t node) const {
```

⇒ **"the result of a call" 就在被排除的那一类里**，而 `vmap(sq)` 正是一次调用的结果。
同一文件 `:1118-1126` 是同一件事的第三处表述（"whose callee is evident in the graph"），`:1127-1132` 则列出的本模块认得的宏 —— `grad`、`with_grad` 及其 `has_aux` 形式 —— 并且**特意写明 `vjp` 不在名单里，因为它是用 Camel 写的**。`vmap` 与 `vjp` 是同一类：规则层自己认得的那几个宏之外，没有第二条解析路径。

## ③ 结论：不是缺陷

三条读数是同一句话的三种写法：**求导能处理的函数值，身份必须由图本身给出**（常量函数，或图内构造的闭包）；`vmap` 的产物是运行期算出来的，图本身说不出它是哪个函数，所以在那一刻拒绝 —— **诊断把这一点写明了，并说明运行期没有自己的诊断**。

因此这**不是"规则写漏了"**：把它当缺陷去补，等于要求"求导能在运行期知道被调的是谁"，那是另一种语义（运行期特化）。

## ④ 要支持它需要什么（三选一，都需要作者裁定）

1. **让 `vmap` 成为可解析的宏**：像 `grad` / `with_grad` 那样进 `:1127` 那张名单，于是求导时 `vmap(sq)` 能展开成 `sq` 的图加 batch 轴 —— 代价是 `vmap` 必须有"在求导期可展开"的定义，而不是落到一个运行期值上。
2. **让 `vmap` 的降级产物是图内的常量函数或图内闭包**：这样 `evidentFunction` 不必改，`:1083` 那三行判据就能认出来 —— 代价是 `vmap` 的降级要变，属于遍的语义。
3. **接受运行期解析**：求导在运行期才知道 callee 时也能走 —— 代价最大，等于给 autodiff 增加一种运行期信息来源。

**在裁定之前，这两条红保持红。**