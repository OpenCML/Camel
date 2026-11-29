# `print_and_recompile` 那多出来的一行：`println` 还在交回它的实参

工作树 `D:\Projects\Camel-wt\bang-suffix`，分支 `lane/println-98-page`，父提交 `3a5ddd3795`
（分支创建时的 `origin/integration`；当晚已前进到 `42f7605f82`，页内行号按新尖端复核过）。这一页只写一条已经读到底的红，**不改代码**：`trans.cml:print_and_recompile`
里 `linear.cml` 打印再编译后多输出一行 `two`。

一句话：**多出来的那一行不是打印器丢的，是"程序结果"那一层加的**——`println` 今天仍交回它的第一个实参
（设计原则 9.8 已裁定它必须交回 `void`），打印器把入口的尾值照实写成 `return`，而 CLI 只在入口**声明了**
返回类型时才显示返回值；打印之后的 `main` 声明了 `=> string`，于是那一行被显示出来。

## ① 最小形状（两行）

**"入口不写 `=>`，且最后一句是返回非 `void` 的调用" ⇒ 打印后再跑，必然多一行。**

```
func main() sync { println("a") }        // 原程序：只输出 a
```

`std::cml` 打印出 `func main() => string sync { return println('a') }`，再跑输出 `a`、`a`。
`linear.cml` 只是这个形状的一个实例，不是它的特例——**这一条必须写在这里，否则下一个人会以为它是该用例独有的**。

## ② 三步逐行对照

原程序 `test/cases/trans/cml/linear.cml`（`:18` `func main() sync {`，`:29` `println(name, px, first, ok, text)`）：

```
bonus = 24
two 23 23 true 24 points
```

打印（`camel linear.cml std::cml std::nop`）出的 28 行里，两行是差异所在：

```
15  func main() => string sync {
26      return println(name, px, first, ok, text)
```

再跑打印结果（`camel /tmp/lin.printed.cml std::nvm`）：

```
bonus = 24
two 23 23 true 24 points
two                     ← 多出来的这一行
```

`diff` 就是 `2a3 > two`。这一行是 `main` 交回的 `"two"`：`println::<T>(x: T, ...rest) => T`
（`src/stdlib/prelude.cml:857`、`:859`）**交回第一个实参**，这里第一个实参是 `name`（`labels[2]`）。

读数：`test/plans/feat/trans/cml.plan.toml`，run `20261129_143322_24092_6nsv`，
`[provenance] tip 3504670bdf8b7289192a2e7ba6f1a8f8c29b7ee0`（车道树；与 `origin/integration` 的差别只在
`docs/`、`test/`），`[SUMMARY] total: 3, pass: 1, fail: 2`，`[TREE] clean: … 0 before, 0 after`；
断言在 `test/cases/trans/cml_contract.py:265`（`assert original_run == printed_run`）。

## ③ 修法已被 9.8 裁定覆盖，本页不改代码

- **打印器没丢东西**：`:265` 之前，`:251` 的 `compare(before_path, after_path)` 已经比较过两棵 canonical 图并
  通过——打印出的图与原图同构，函数类型也一样。打印器按图上的 exit type 写 `=> <T>`
  （`src/stdlib/std/cml/cml.cpp:4875`；守卫在 `:4870`）与尾部的 `return …`（`:2478`），它没有说谎。
- **图里不区分"声明"与"推断"**：`func f() sync { println("a") }` 的值可以直接 `let x: string = f()`（实测编译通过，
  输出 `a` 再 `a`）⇒ 没有 `=>` 的函数，图上 exit type 也是 `string`。"入口没写 `=>`"这个事实**不在图里**，
  所以打印器既不能靠"少写 `=>`"也不能靠"少写 `return`"修：两种写法都能编过，只有"入口不声明返回类型"才不
  显示（`src/tools/camel-cli/main.cpp:129` 的注释、`:132` 的 `entryDeclaresReturnType`、`:933` 的用法）。
- **规范已经定了，代码没跟**：`docs/design-principles.cn.md:122`（9.8，负责人 2026-11-26）——
  "`print`、`println` 写 `console`，交回 `void`；在数据流里看中间值用 `debug::print(x)`，它交回 `x`"。
  今天：`src/stdlib/prelude.cml:857/859` 仍 `=> T`，而 prelude 里**没有** `debug::print`。迁移条目写在
  `internal/plans/2026-11-26-resource-effects.cn.md:28`（"四、程序输出交回 `void`"）与 `:30`
  （"全仓里把它们的返回值接着用的地方…迁移一笔做完"），`:23` 是 `debug::print` 的加法。
- **9.8 落地即自愈**：`println => void` 之后，`main` 的 exit type 是 `void`，打印器不写 `=>`、不写 `return`，
  输出与原程序相同。**本页不改期望、不改打印器、不改脚本、不标 `known_fail`**：期望（打印前后的 stdout 相同）
  是设计属性，它没有过期；缺的是那次迁移。
- 本条**不是** 9.8 造成的：`2026-11-24-the-base-fast-layer-reds.tsv` 里它已经在红。9.8 是**修它的那条路**。

## 【交接】

- 这条登记为"**9.8 迁移的跟随红**"：等迁移（`print`/`println`/`eprintln` 交回 `void`，`debug::print` 落地），
  迁移一笔做完之后 `print_and_recompile` 与最小形状同时转绿。**不要**为它单独改打印器：那需要给图加一位
  "声明/推断"，比等迁移贵，而且会造出第二个真相。
- **同族，不是同一个因**：`trans.cml:print_then_run_agrees_with_the_origin`（`ROUNDTRIP cases=7 identical=2 differs=5`）
  用另一份量具（`test/tools/roundtrip-compare.mjs`）与另一组用例，挂同一条账下，**不在本页分诊**：那条四、五处差异，不能替本条背书。
- 复现命令：`camel test/cases/trans/cml/linear.cml std::cml std::nop > /tmp/x.cml`，先后跑
  `camel test/cases/trans/cml/linear.cml std::nvm` 与 `camel /tmp/x.cml std::nvm`，`diff` 两处 stdout。