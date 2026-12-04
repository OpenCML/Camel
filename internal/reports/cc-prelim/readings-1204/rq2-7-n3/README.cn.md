# `RQ2-7`（`115-7`）· N3：同一遍、两处读（初读，构建机）

**N3 是"同一遍、两处读"**：命令行对**整个程序**施加一遍，程序内对**它的一个函数**施加**同一个实现**，两处读出来的图**逐函数**比同构，另比程序的输出。这与"两套实现比一比"（`std::cxx::*` 对 `opt::*`）是**两个问题**，后者已改挂 `../rq3-o3/`；两页互指、不拼一张表。

**一句话**：`test/cases/opt` 下走到 **275** 个 `.cml`，其中 **237** 个产生了行（另 38 个没有可施加的顶层函数，只记在 notes 里），共 **1374** 格（函数 × 遍）。量到两侧都有图的 **1072** 格里 **1072** 格同构（**100%**），**不同构 0 格**；**173/237** 个程序"量到的每一格都同构"；**302** 格没量到（原因见下，**不能拿 1374 当分母**）。

## 计数

| 遍（两侧同一个实现） | 量到的格 | 同构 | 不同构 |
|---|---|---|---|
| `opt::fold` | 360 | 360 | 0 |
| `opt::cse` | 330 | 330 | 0 |
| `opt::dce` | 382 | 382 | 0 |
| **合计** | **1072** | **1072** | 0 |

- 输出一致：**1329/1374** 格（`same_output`，与同构分列）。
- 逐格明细在 `n3-opt-cases.csv`，未量到的程序逐条在 `n3-opt-cases.notes.txt`。

## 不同意的 45 格，分成三类（照格数落，不记成"不同构"）

| 原因 | 格数 | 证据 |
|---|---|---|
| 程序内那条路自己没跑通（`exit_wrap != 0`，`detail` 写 `the programme does not exit 0`） | **39** | 就是上面 `pure` 标注对不上那一类，**与"两处读出什么"无关** |
| 命令行侧没有这个函数自己的那层图（`graph not found (cli=missing, in-program=ok)`） | **2** | 全部是 `test/cases/opt/inline/rule_tag_kept.cml` 的 `scale_rule`（`opt::fold`、`opt::cse` 各一格） |
| 两侧图**同构**但 stdout 不同 | **4** | 同一支程序的 `scale`、`use`（两遍各两格） |
| 合计 | **45** | |

**后两类共 6 格是同一件事**：`opt::fold` / `opt::cse` 把 `#vjp(scale_rule)` 声明的那个规则函数连同它的图一起丢掉——规则函数只被声明引用、不被调用边引用，所以"遍之后的程序"里没有它。于是：

```
$ camel test/cases/opt/inline/rule_tag_kept.cml std::fvm
rule_tag_kept value=6.0 grad=5.0 tags=vjp
$ camel test/cases/opt/inline/rule_tag_kept.cml opt::fold std::fvm
error[RuntimeDiag::RuntimeError]: An error has occurred: autodiff: the 'vjp' rule of 'scale' is not part
  of the program being differentiated; the rule must be a function the program keeps.
   --> test/cases/opt/inline/rule_tag_kept.cml:32:12
 32 |     return scale(x) + 1.0
```
（`opt::cse` 同一句、同一行。）

这条与"两处读同构"不矛盾：驱动比较的是 **`main` / `use` 这一层**的图，两个遍在这两层上确实没改形状（所以 4 格判同构），丢的是**第三张图**（规则函数自己那张）。**判据没放宽，漏的是比较范围**。

**可直接写进论文的一句**：同一遍在两处读，1374 格里 1329 格输出一致；余 45 格中 39 格是"程序内施加"那条路自身跑不通（`internal error`），6 格全部来自 `inline/rule_tag_kept.cml` 一支、原因同一条——`opt::fold` / `opt::cse` 把只被 `#vjp` 声明引用的规则函数连同它的图一起丢掉，遍那侧于是报 `autodiff: the 'vjp' rule of 'scale' is not part of the program being differentiated`；**没有一格是"两处读出两张不同的图"**。

## 一条口径更正：`dump` 的层级不同，不是遍的行为不同

上一版驱动把函数那一块**整块**（连里面嵌套的簇一起）拿去比，于是有 **34 格**被判成不同构。逐节点看下来，差的是**画的层级**：程序内的那侧把函数画成**独立图**，一个函数值节点带着**自己的嵌套簇**（那个被调者/闭包的图）；命令行那侧把同一张图**画在顶层**当成另一个簇。**两侧的算子是同一批**，多出来的只是"独立图"这一侧把嵌套簇的节点算进了外层块里。

**现在驱动只取该函数自己那一层**（块的缩进层，嵌套簇不算），并把图引用编号 `__g_NNN__` 按出现顺序重编号（编号是文档内部的），然后**仍然交给仓里的 `compareGirDotIsomorphic`、签名判据一个字没放宽**。**这 34 格重测后全部同构（34 → 0）**；本页上面的 `不同构 0` 就是这个口径下的数。

## 没量到的 302 格，按原因分（照实列，不记成"不同构"）

| 原因 | 格数 |
|---|---|
| the wrapper programme did not compile or run | 186 |
| the function's own level was not in one of the two dumps | 77 |
| the case itself does not exit 0 | 39 |

**最大那一类要单独说**：包装程序把一遍施加到"函数值"上时，这一版构建里**类型对不上**（`pure` 标注不一致）——

```
cli exit 0, wrapper exit 1: camel: internal error: the value the graph 'opt::cse<(n: int) => int>' hands on has type '((n: int) => int)!', and the graph declares '((n: int) => int pure)!'; 
```

这是**程序内施加一遍**这条路自身的失败（`internal error`），不是"两处读出来不一样"。它影响 186 格，**另一条车道正在修纯度推导**；修好后用同一个驱动全量重跑，数会变。本页不绕过、不改包装写法。

## 怎么量的

驱动 `internal/reports/cc-prelim/tools/rq2-7-n3.mjs`（带 `--help`，在本仓）：

1. 每个用例程序先按原样跑一次（`std::fvm`），**只把 `exit 0` 的算进来**；
2. 解析顶层函数；对每个函数、每个遍，生成**包装程序**：用例源码原样保留，把 `main` 改名 `main_set_aside`，新写一个 `main` 用 `match f->opt::fold { … }` 施加同一遍，再用 `gir` / `jgir<canonical: true>` 打出来；
3. 命令行一侧：`camel <用例> opt::fold std::gir std::nop` 与 `… std::jgir canonical=true`；
4. 两侧都**只取该函数自己那一层**的节点与边（嵌套簇不算），图引用重编号，交 `test/tools/gir-dot.mjs#compareGirDotIsomorphic`；
5. 另比输出：`camel <用例> opt::fold std::fvm` 对 `camel <用例> std::fvm`。

```
node internal/reports/cc-prelim/tools/rq2-7-n3.mjs --bin $INSTALL/bin/camel --out ~/camel-work/rq27-n3-f555a-c --jobs 14
```

读数装：`install-Release-f555a`（`f555af72e1`、`bin/camel` sha256 `fce4ff09…`、Release、`dirty=false`）；宿主 `tangshan88`；`--jobs 14`；**构建机，只判对错、不计时**（墙上 950 s 只是"跑了多久"）。

## 两个标尺

- **图（判据）**：`compareGirDotIsomorphic`，每侧取该函数自己的那一层。
- **规范文档（只记录）**：两次 `jgir canonical=true` 的字节，本表 **1072 格全 `false`**——两侧是两个不同程序（包装多了 `main_set_aside` 与 `import opt`），文档里的 `id` 与 `signature` 类型表下标都是文档内部的。**拿字节当判据会把每一格判成不同构**，所以列里留着、判据用图。

## 与旧表的关系

本页替换了上一版（旧表在 `superseded-crossinstall/`）。旧表**跨了两枚安装**（`23a9ca7c9c` → `354ac98119`，10:32:59 被重建），且用的是"整块比"的旧口径；它的数是 1062 量到 / 1028 同构 / 34 不同构 / 192 包装失败。本表一枚装、一个驱动。

## 口径与限制

- 初读：构建机、**不计时**、每格一次；读数装见上。
- 一个包装只处理**一个函数**；`main` 无法改名、包装编译不过、或函数层在一侧不存在，都记"未计"并给原因。
- 本页不说哪一侧对；`同构` 只回答"两处读出的是不是同一张图"。
- 与 `../rq3-o3/` 的关系：那页是**两套实现**在命令行上的计数，两页**不可相加**。
