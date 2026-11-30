# 分支臂交出的值不是 JOIN 的类型：SSA 路径上建出坏图，然后自己说"没有程序能到达这里"

当尖 `53490d21e9`。这一页记的是 `ssa` 事项里 `inplace-append-in-arm` 这一步顺带撞到的缺陷：
**在 `--lowering ssa` 上，一个"循环里 `if` 臂内 `acc = acc->append<x>`、旧 `acc` 在臂里最后一次使用"
的程序会得到编译期内部错误，而且那行错误里的一句判断与事实相反。**

## 1. 最小复现（`test/cases/probe/inplace_append/arm_last_use.cml`，12 行）

```cml
func main() sync {
    var acc: int[] = []
    loop i = 0 while i < 4 do {
        if i % 2 == 0 then {
            acc = acc->append<i>
        } else {
            i + 1
        }
        i + 1
    }
    println(acc)
}
```

三件事同时成立：循环、`if` 臂、臂内 `acc = acc->append<i>` 且旧 `acc` 在该臂里**最后一次使用**。

## 2. 两条路径的读数

默认 lowering（`std::nvm`）：`stdout: [0, 2]`，`exit 0` —— 程序本身没问题。

`--lowering ssa`：

```
camel: internal error: Runtime graph 'main' breaks its edge invariants (1 violation(s)):
graph 'main' node 12 (7): arm 1 yields a int, the JOIN is a int[]
This is a defect of the compiler, not an error of the program. No shape the program can write
reaches it.
exit: 非 0
```

**最后那句不是一句安慰话，它是一个断言**：编译器声称"没有任何程序能写出到达这里的形状"。
**`arm_last_use.cml` 就是这样一个程序**，所以这句话是错的，而它错的方式很危险——它把一个
可达的内部错误说成不可达，读的人会据此把它降级为"理论上的不一致"。

## 3. 图里发生了什么

默认 lowering 下同一段程序（`std::gir`）：

```
N0C [label=":struct/append_arr", span="4:29-4:32"];      // 分配新序列再追加
N0D [label=":var/get"];                                   // 读旧 acc
N0E [label=":op/assn", span="4:16-4:17"];                 // 写回 acc
N16 -> N0C;  N0D -> N0C;  N02 -> N0D;                     // append 的输入
N0C -> N0E;  N02 -> N0E;                                  // append 结果与旧值都进 assn
N0C -> N0A [type="WITH"];                                 // append 结果进 JOIN
```

臂的 JOIN 声明 `value_type="int[]"`，而臂里交出去的是 `append` 之后被 `assn` 包住的那条路径上的
`int`。**默认 lowering 能把这两个类型对上（`assn` 的值就是被写对象），SSA lowering 不能**，
于是它建出一张自己都不认的图，边界不变量检查在运行时把它拦下。

**该拒的地方在造图，不在运行时**：`src/compile/src/gir/builder_control.cpp` 的
`buildBranch`/`buildArm`（臂结果写 `output/value/type` 的那一段）与
`src/compile/src/gir/builder_ssa.cpp` 的 `scanBodyForSsa`——后者对这条形状**应当像
`LoweringClass::LoopInArm` 那样具名拒绝**（`ssa` 事项里已有那个具名拒绝的先例），
而不是让它走到建图之后由运行时的边界检查来"发现编译器错了"。

## 4. 顺带的一句：这条 append 没有原地

同一份程序里那个 `acc = acc->append<i>`，**默认 lowering 下也没有原地**：

- 图里 **0 个 `:op/assn_owned`**（就地写）、**1 个 `:struct/append_arr`**（分配新序列）；
- `GRAPH_STATS {"graphs":2,"nodes":26,"edges":33,"opers":11,"branches":1,"loops":1,"bytes":1068}`。

**判原地用算子名，不用节点数**：节点数会随 lowering 变化，而"有没有 `:op/assn_owned`"是这件事
本身。原地要落在 `:struct/append_arr` 的 lowering：当 append 的唯一读者就是"写回同一个 `var`"
的那次赋值、且旧值在臂内没有别的读时，把"分配+拷贝+追加"折成 `:op/assn_owned`（就地增长）。

## 5. 处置

- **第一层（本页记的缺陷）**：让这条形状**具名拒绝**，`runtime graph breaks its edge invariants`
  这种输出必须消失。它是"建出坏图"，比"没优化"严重。
- **第二层（原地）**：等形状能建之后再谈，属能力，不是缺陷。
- 两层都动 SSA/lowering 的契约，**冻结（12-03 20:00）前不动**；第一层进冻结后待办，
  判据是"这条形状必须像 `LoopInArm` 一样按名拒绝"。
- 探针与计划的现值：`probe/inplace-append-in-arm @ b1aedaf691`，`-Tier all` 2/2，
  `--changed` 新增红 0。

## 6. 这一页不钉期望的原因

运行时那条边界检查的**文本会变**（节点号、臂号都跟着图走），钉死它等于把缺陷写成标准。
钉住的是"这条形状走 SSA 时不该出现内部错误"这件事，等到第一层落地时由具名拒绝的用例来钉。