# `std::cml` 把「值没人读的 `if` 语句」整条丢掉：`users == 0` 那张区域种类表少了 `Join`

**2026-11-29。换底到 `origin/integration` 的 `a8d6a30629` 之后重做：`d7ee202518`（修复，注释同一笔）、`6557c904d1`（用例与 golden 行）、本页。**
口径：读数都在 88zjwei 上构建后取得；命令、run 名与原文逐节给出。本页**不抄**上一版在 `0ab03c0d` 上量的数字（见 §5）。

## 0. 一句话

`processNode` 的 `users == 0` 分支只把 `Loop` 和 `Brch` 当成「要打的区域」，而一条 `if` 语句到达这一行时是 `JOIN`；于是它落到表后那句 `return;`（`src/stdlib/std/cml/cml.cpp:3104`），**连 arm 区域一起消失**。打印件照样编译、照样运行，只有 canonical 图比较看得见。

## 1. 改的是哪一条条件

```cpp
// src/stdlib/std/cml/cml.cpp:3062
} else if (users == 0) {
    ...
    const camel::runtime::GCNodeKind region = node->kind;   // :3071
    if (region == camel::runtime::GCNodeKind::Loop ||       // :3079
        region == camel::runtime::GCNodeKind::Brch ||
        region == camel::runtime::GCNodeKind::Join) {       // :3081  补的就是这一行
        ...
        return;
    }
    return;                                                 // :3104  以前从这里出去，什么都没写
}
```

- **为什么是 `Join`**：`processNode` 在函数开头对 BRCH 直接返回，分支的正文由 `expression(join)` 写；语句 `if` 的 merge 点就是 JOIN，所以到达 `:3071` 时 `node->kind` 是 `Join`。
- **为什么它会走到 `users == 0`**：`nodeEffect` 的 JOIN 分支（`cml.cpp:1432`）在「没有 arm」时直接 `return false`（`cml.cpp:1438`），否则只看 arm 有没有副作用（`cml.cpp:1443`）。arms 全纯 ⇒ 它不是 effect；于是既不在 `effect` 那一支（`:2943`），也没有读者，落进 `users == 0`，表里又没有它的名字。
- **上一版注释说的是反的**：`A JOIN is not written here -- it is the branch's merge point and expression of the BRCH already writes it`。BRCH 根本不进这个函数，`expression(join)` 才是写 `if ... then ...` 的地方。注释和表是同一个错误前提的两面，**同一笔里一起改**（`cml.cpp:3091`）。

## 2. 读数一：新用例 A/B（同一份用例、同一个 corpus，只差那一行）

语料：把 `test/cases/trans/cml_contract.py` 的 `CORPUS` 暂时收窄到只有 `trans/cml/unused_if.cml`（**提交里是整表**，收窄只用于这次读数）。

| | 树 | run | 结果 |
| --- | --- | --- | --- |
| 改前 | `a8d6a30629` + 用例（无这一行） | `20261129_153619_84412_whrn` | `[FAIL] print_and_recompile`：`DIFFERENT: the two canonical documents are not equivalent`（`unused_if.before.json` 对 `unused_if.after.json`） |
| 改后 | `6557c904d1` | `20261129_153732_22204_37zt` | `[PASS] print_and_recompile` |

`[SUMMARY]` 分别是 `total: 4, pass: 2, fail: 2` 与 `total: 4, pass: 3, fail: 1`：多出来的那条 pass 就是它。用例的形状是**无副作用、值没人读的语句 `if`**（`if n > 1 then 42`），断言在 `cml_contract.py` 的 MARKERS 里——打印文本必须含 `if ` 与 `then `——因为等价检查看不见「图和文本一起少了一个区域」。

## 3. 读数二：计划级逐名 A/B，新增红为空

整表 `test/plans/feat/trans/cml.plan.toml`：

- 改前（`a8d6a30629` + 用例，run `20261129_153543_56248_otel`）：`4 / pass 2 / fail 2`，红名 `print_and_recompile`、`print_then_run_agrees_with_the_origin`。
- 改后（run `20261129_153655_83880_4ivx`）：`4 / pass 2 / fail 2`，红名**逐名相同**。

这两条红与本笔无关，尖上本来就有（原文）：

- `print_and_recompile`：`AssertionError: ('linear.cml', 'the printed program does not run like the original', ('bonus = 24\ntwo 23 23 true 24 points\n', 0), ('bonus = 24\ntwo 23 23 true 24 points\ntwo\n', 0))` ——打印件的 `main` 多打了一行。
- `print_then_run_agrees_with_the_origin`：`ROUNDTRIP cases=7 identical=2 differs=5`（逐例的差异是同一种形状：`line 4 before: ""` 对 `the other side: "6"`，打印件把值打了出来）。

**这两条的形状（打印件比原件多一行、多打一个值）指向 entry value／语句值的回显**，记在「入口值是否可见」那一族（页 `2026-11-29-is-the-entry-value-visible.cn.md`；本笔在树上时该页还没有落地，本页只按族点一次名）。

⇒ `feat/trans` 在尖上**不是绿的**，所以这张卡不能拿它当「绿」的证据。能拿的是两条：**新增红为空**（上面逐名相同），以及 §2 的用例级 red→green。

## 4. 这一笔没收的

- **`main` 打印件多回显一行**（§3 第一条）：`main` 的体以「值」结尾时，打印机把它写成 `=> int { return ... }`，运行会把 main 的值打出来（原件是 `sync`、无值）。它与 JOIN 这一支无关，未动；`trans/cml/unused_if.cml` 因此让 `main` 自己写 `return 0`，两侧同形。
- **`print_then_run_agrees_with_the_origin` 的 5/7 differs**：另一条线，未动。
- 上一版页里说的「`:op/enter` 被打成 `as`」「`var` 声明丢了」「lambda 作模板实参少逗号」：都**没有**在这一笔里处理，也**没有**在新尖上复量，本页不再引它们的读数。

## 5. 复量口径，以及本页不写什么

- `cml.corpus_sweep` 在枝上是 PASS（run `20261129_152447_88428_mfu7`，`[PASS] cml.corpus_sweep` 65.6 s；复跑 `20261129_152632_56936_6g7c` 84.9 s）。它打印的三个数（`SWEEP` / `REFUSALS` / `ROUNDTRIP`）没有落到运行日志里，**本页不抄**。
- 上一版的 `54/888`、`779/87/29`、`52→12` 等数字全部量在 `0ab03c0d`（落后 341 笔），**没有在新尖上复量**，因此本页不作数、不复制。
- 这一笔的影响面**只有 §2 的那一条用例级读数**；语料级的「多少例不再少节点」要等有人在新尖上用同一套量具重测。