# `cml-sweep` 报 `families=1`：量具与诊断渲染脱节

**读数**（2026-11-29，`lane/editview-block` @ `4b0ea9e7d2` 的树 + 本页的修法，`out/latest`）。
这一页只回答一件事：**我们自己那把“语料扫面”的量具坏了，坏在哪，修了之后读数变成什么。**
覆盖缺口本身有多大，是 `2026-11-29-cml-printer-coverage-shapes-vs-operators.cn.md` 那一页的账——
两页别混：混在一起，下次读的人会以为缺口变小了。

## ① 病灶：同一句诊断，两种写法，量具只认一种

跑 `test/plans/feat/trans/cml_sweep.plan.toml`（slow 层，4255 个用例）得到：

```
SWEEP files=4255 printed=895 refused=2224 frontend=1136 timeout=0
REFUSALS families=1
REFUSAL 2224 unclassified
ROUNDTRIP checked=867 equivalent=779 not_equivalent=88 over_budget=0 unfaithful=28
```

`families=1` 不是“语料里只有一种拒绝”，而是 `test/tools/cml-sweep.mjs` 的 `reasonOf` **只认一种渲染**：

```js
const match = text.match(/error\[[^\]]*(CmlUnsupportedConstruct|CmlBigConstant)\]:\s*(.+)/)
if (match === null) return 'unclassified'
```

而程序今天看到的拒绝是这样写的（原文）：

```
(prelude)/<work>/out/latest/stdlib/prelude.cml:1100:25: [Error]: std::cml cannot print
prelude::to_array: the operator ':op/tag_is_null'. … (name=SemanticDiag::CmlUnsupportedConstruct, code=0x030001A5)
```

⇒ `error[...]:` 与 `[Error]: … (name=SemanticDiag::…)` 两种写法，正则只覆盖第一种 ⇒ **2224 条全部落
`unclassified`**。设计文档里“131 类理由 / 463 条算子没有源码形式”这套数，**用这把量具复现不出来**：
不是数变了，是**量具与渲染脱节**。

## ② 修法（只加不改，`test/tools/cml-sweep.mjs#reasonOf`）

在原来那条正则**旁边**加一条兼容分支：`[Error]: <第一行> (name=SemanticDiag::CmlUnsupportedConstruct|CmlBigConstant`。
原来的分支保持不动，所以**本来能分类的家族一个不变**；新分支只把“第二种写法”读进来。取的是**第一行**
（诊断随后那段 “This version prints expressions…” 是每条拒绝共有的句子，进了家族名只会让家族变长）。

## ③ 修后的读数（同一棵树、同一条命令）

```
SWEEP files=4255 printed=895 refused=2224 frontend=1136 timeout=0
REFUSALS families=59            ← 从 1 变成 59
（没有 REFUSAL … unclassified 行）  ← unclassified = 0
ROUNDTRIP checked=867 equivalent=779 not_equivalent=88 over_budget=0 unfaithful=28
```

前几大家族（家族名是掩码后的原文，名字与数字都被换成 `<name>`/`<n>` 是**设计如此**）：

| 家族 | 例数 |
| --- | --- |
| `the graph name '<name>' is not a source identifier` | 596 |
| `the operator '<name>'` | **454** |
| `a call whose configuration is not a format string` | 172 |
| `the return type is a tagged or a cell tuple` | 145 |
| `a parameter has the type '<name>'` | 140 |
| `the return type has the type '<name>'` | 90 |
| `a call of a function whose graph has no source name (a lambda)` | 75 |
| `an indirect call without one function value` | 65 |
| `it has node attributes or tags` | 59 |
| `it captures '<name>' from an enclosing function (a closure)` | 58 |

**454 与文档的 463 对得上**（语料规模不同：这里 4255 个文件，`plan-roundtrip.cn.md` 记的是 2387 个），
即“算子没有源码形式”仍是第一大打印器缺口，**归打印器**；596 那条是“图名不是源码标识符”，
属另一半（图名）。

## ④ 掩码的代价：家族名到不了“哪个形状”

掩码把引号里的名字换成 `<name>`，于是 `:op/tag_is_null`、`tensor:sum`、`:enum/tag` **同属一个家族
`the operator '<name>'`**。要按形状（`??`/`match null` vs `enum` vs `append`）计数，家族名不够用。

本次用一个**临时探针**（`probe/tmp_shape_*.plan.toml`，跑完即删，未入仓）补了这一格：对源码里出现
某构造的每个用例跑 `std::cml std::nop`，断言拒绝原因**点名那个 URI**：

| 形状 | 探针断言 | 源码含该构造的用例 | **拒绝中点名的** |
| --- | --- | --- | --- |
| `??`（`tag_is_null` + `tag_null_value`） | `':op/tag_is_null'` | 242 | **50** |
| `!!`（同族 error 分支） | `':op/tag_is_error'` | 146 | **0（不成立）** |
| `->append` | `':struct/append_arr_in_place'` | 72 | **0（不成立）** |

- `!!` 与 `->append` 的 0 **不是“没有缺口”**：那两批探针失败的原因是**前端错**（样本原文如
  `[Error]: Cannot insert data of type 'Json'`），说明这两批命中里绝大多数根本走不到打印器；
  也可能是 URI 名不对。**要读数就得先筛出“编译得过”的那部分，本次未做。**
- `enum`（46 个文件）未探。**命中节点数：未取**。

## ⑤ 结论

1. **量具的问题是一行级的**（两种渲染都要认），修好后 `families` 从 1 到 59、`unclassified` 0；
2. **家族级计数够用作“缺口有多大”的账**（454 / 596 / 172 / 145 / 140…）；
3. **形状级计数家族名给不了**（掩码所致），要它就得用“断言点名 URI”的探针法——本次已给出
   `??` 这一格的数（**50 个用例被 `:op/tag_is_null` 点名**），其余两格须先筛“能编译”的样本；
4. 按命中例数排序，**第一条该做的形状仍是 `??`/`match null`**：50 个直接命中 + `prelude::to_array`
   一处拖住所有用 `..` 的程序。

## 附：本次跑法与 load

```
树：D:\Projects\Camel-wt\compile-view（HEAD=4b0ea9e7d2）
camel-remote.ps1 -Plan 'test/plans/feat/trans/cml_sweep.plan.toml' -Tier slow -Jobs 1
  -QueueOnTreeLock -NoGpuWatch -AllowStale -NoBuild -SlotWaitSeconds 3600
修前 run 27924-20261129105841（load before 18.93 / after 39.33）
修后 run 20261129_111030_35588_4scn（load before 23.35 / after 28.76；1m>8，读数不可比于静机）
```
两次都在合并位整层运行的窗口里，`[load]` 都带 “not comparable to quiet-host readings” 警告——
**这只影响时间，不影响“哪条被拒、拒的什么理由”这一类计数**。