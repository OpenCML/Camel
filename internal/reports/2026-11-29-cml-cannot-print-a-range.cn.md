# `std::cml` 打印不出任何用 `..` 的程序

**现象**（2026-11-29，`lane/editview-block` @ `379aa43a87` 的树，`out/latest`）。用 `std::cml` 打印一个含范围
`1 .. 4` 的程序，打印器拒印，并且拒的对象不是程序写的那个构造：

```
(prelude)/<work>/out/latest/stdlib/prelude.cml:1100:25: [Error]: std::cml cannot print
prelude::to_array: the operator ':op/tag_is_null'. This version prints expressions, `let` and
`var`, branches, loops, closures, `with` and `var` parameters, `sync` blocks, and one `type`
statement for each named struct type the program names. Tags, generic instances and the other
region kinds are refused. (name=SemanticDiag::CmlUnsupportedConstruct, code=0x030001A5)
```

最小程序（打印 `let xs: int[] = 1 .. 4` 就够）：

```cml
func main() sync {
    let xs: int[] = 1 .. 4
    println(len(xs))
}
```

**读数**：`camel <file> std::cml` 退 1、stdout 空、stderr 即上文。拒绝点在范围转数组那条路
（`src/stdlib/prelude.cml:1099` `export func to_array(r: Range) => int[]`）的展开里，`??`/`fail` 一带产生
`:op/tag_is_null`，而 `:op/tag_is_null` 属打印器明确拒印的 "Tags …" 一族。

**要点名的问题（不主张改法）**：**"打印器打不出任何用 `..` 的程序"是不是有意的？** 若 `to_array` 的展开里
固定带 tag 算子，则**所有**范围推导式（`[f(x) for x in 1 .. 4]`）都打不回去，`test/tools/cml-sweep.mjs`
的 `refused` 一列里这一族会一直存在。当前没有文档说明这一族是有意为之。

**不是本条的**：`[e for x in xs]` 本身没有产生式是**设计**（`docs/language/06_expressions.md:27`、`:497`），
打印器写展开后的 `map<…>(xs)`；锁定读数见 `test/plans/feat/trans/cml.plan.toml` 的
`comprehension_prints_as_the_call_it_expands_to`。