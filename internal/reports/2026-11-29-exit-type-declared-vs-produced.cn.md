# 图声明了 `float`，交出来的却是 `float[...]`

**类型**：只读定性（不改 `src/`、不改 plan、不改用例）。树 `lane/order-bearing-terms @ 53c10e9e96`，
构建与实跑都在宿主，命令与 run id 见各节。**结论**：这是一个**真缺陷**——`split` 造出的后半图
（`..._backward`）**自己声明 `float`、自己交出 `float[...]`**，两条都在同一段库代码里；而
**"具体化那一步没做"这个最自然的假设是错的**：`float[...]` 是**秩未知**，不是**少了轴**。

## ① 判据在哪

诊断全文（宿主直接复现，命令见 ④）：

```
error[RuntimeDiag::ExitTypeMismatch]: The value the graph 'split_of_jvp_of_through_library_backward'
hands on has type 'float[...]', and the graph declares 'float'; the value is node 7.
```

- **判据与发声**：`src/kernel/runtime/graph_edges.cpp:331-368`，`EdgeChecker::checkReturnValueType`。
  三档判定，原文：
  - `:343` `if (declared == nullptr || actual == nullptr || declared->equals(actual)) { return; }`
  - `:348-350` `void` 与 undecided（`Ref`/`TypeVar`）放过：`if (declared->code() == TypeCode::Void || isUndecidedType(declared) || isUndecidedType(actual)) { return; }`
  - `:352` `if (declared->assignableFrom(actual)) { return; }` —— 不走这两档才发诊断（`:362-367`）。
- **异常与消息**：`camel::runtime::GraphExitTypeMismatch`，`src/kernel/include/camel/runtime/graph_exit_type.h:26-40`；
  `actual->toString()` / `declared->toString()` 就是消息里的两个类型（`graph_edges.cpp:365-366`）。
- **注册**：`src/kernel/diagnostics/registry.tsv:492`
  `runtime	ExitTypeMismatch	0x0001AE	error	The value the graph '{0}' hands on has type '{1}', and the graph declares '{2}'; the value is {3}.`
  `--diag-format json` 里读到的 `"code":"0x040001AE"`、`"stage":"pass:std::run"`。

## ② `float[...]` 是什么：**秩未知**，不是"少了轴"

`float[...]` 不是某处特判造出来的字符串，是 `ArrayType::shapeText()` 在 `anyRank_ = true` 时的打印，
`src/kernel/core/type/composite/array.cpp:302-325`，原文（`:313-321`）：

```
    if (anyRank_) {
        if (!extents_.empty()) {
            text += ", ";
        }
        // The trailing dimension pack of an open rank is written `...` (design principles 5.4):
        // the text a type prints is a spelling a program can write, so it carries the pack's
        // spelling and not the mark the stream type uses.
        text += "...";
        text += packName();
    }
```

同一处 `:303-307` 还写着 `T[?]` 打印成 `T[]`（"the unknown single dimension is spelled with empty
brackets"）——所以本页两张类型在文档里的写法是：**`float[]` = 一个未知 extent 的秩 1 数组**，
**`float[...]` = 开秩（秩未知）数组**，两者**不是同一种"未知"**。

⇒ **"具体化（concretize）没做"这个假设被否**：`assignableFrom` 判的那三档全在"秩可比"里
（`graph_edges.cpp:296-299` 自己列的：`float[3]` 对 `float[]`、`float[]` 对 `float[..]`），而
`float` 是秩 0、`float[...]` 是**秩未知**：**填 extent 只能把未知换成已知的秩，补不出"这本来是标量"**。
没有任何 concretize 步骤能把 open rank 变成 `float` ⇒ 错误不在"某一步没跑"。

## ③ 声明 vs 产出：同一段库代码说的不是一件事

`std::gir std::nop` 的 dump 里，`stdlib/vjp.cml` 自己那张图给了**声明侧原文**（dump 第 1897-1906 行）：

```
label="vjp::vjp<(x: float[]) => float pure>";
N01F8 [label="xs_0", type="PORT", param_kind="normal", param_index="0", value_type="float[]", span="131:17-131:22", srcfile="…/out/latest/stdlib/vjp.cml"];
N01FA [label="CALL", type="CALL", value_type="(float, (float[]) => float pure)", span="132:30-132:44", srcfile="…/out/latest/stdlib/vjp.cml"];
N01FC [label=":op/access", type="OPER", value_type="float", span="132:8-132:44", srcfile="…/out/latest/stdlib/vjp.cml"];
```

⇒ `split(jvp(f))` 交出的那一对是 **`(float, (float[]) => float pure)`**：后半（也就是
`split_of_jvp_of_through_library_backward`）**声明 `float[] → float`**，与诊断的 `declares 'float'` 一致。

两处落点：

- **声明侧** `src/stdlib/transforms/split.cpp:1314`：
  `halves.backward = FunctionType::create(param_vec_t(), tangentParams, tangent)->withResources(function->resources());`
  —— 后半的**声明出口**取 `tangent`（`:1150-1215` 从 lift 的出口对 `Lift<R> = (R, Tangent<R>)` 里读出的
  `Tangent<exit>`）。
- **产出侧** `src/stdlib/transforms/split.cpp:1668-1670`：
  `draft.setExitNode(join); draft.setReturnNode(join, rt::GCReturnKind::Self);`
  —— 体交出的就是臂的 `join`，而它的类型在这次运行里是 `float[...]`。

⇒ **真缺陷**：同一段代码既声明了后半的答案类型，又造出了它的体，两者不符。落点最可能是
**`jvp` 对 `mean`（`keepdims = false`）的切向腿**——用例自己的注释就写着这条缝
（`test/cases/compile/transforms/stated_mean_axis_answered_by_the_engine.cml:27-30`：
"`mean<0, false>(x)` answers the element itself (design principles 5.4) because its result is
computed rather than declared"），即**"算出来的形状"与声明的接缝**：声明说标量，切向体留成了开秩数组。

**两个对照（否掉"这个签名形状本来就不行"）**，宿主 `out/latest`，探针 `/tmp/vj_a.cml`、`/tmp/vj_b.cml`：

```
vjp(x => x[0])   (float[] -> float) ⇒ value=1.0 d=[1.0, 0.0, 0.0, 0.0]  exit=0
vjp(x => x*2.0)  (float -> float)   ⇒ value=6.0 d=2.0                  exit=0
```

⇒ 不是"数组进、标量出"的通病；差异由 `mean<0,false>` 那条 law 的切空间（开秩）带进来。

## ④ 取证限制：node 7 的图**永远没有 dump 可看**

三条 pass 都同一句诊断、`exit=1`（`std::gir`、`std::jgir canonical=true`、`std::nvm`；`std::gir` 那次
stdout **158348 字节 / 2005 行**，在 `pass:std::run` 处才炸）。原因与"有没有加 `std::nop`"无关：

```
camel test/cases/compile/transforms/stated_mean_axis_answered_by_the_engine.cml std::gir std::nop
exit=0   stdout=158348 bytes   grep -c "split_of_jvp_of_through_library" = 0   grep -c "backward" = 0
```

⇒ 那张图是**运行期由库造出来的**（`std::nop` 只让程序不跑，于是图**根本没被造**，不是"炸了"）。
想让它提前到编译期看：`std::macro std::gir std::nop` ⇒
`error[RuntimeDiag::MacroEvaluationFailed]: 'vjp::vjp<(x: float[]) => float pure>' could not be
evaluated by std::macro: the value the graph '…_backward' hands on has type 'float[...]', and the
graph declares 'float'.` —— **同样在 dump 之前拒绝**。`git grep 'CAMEL_DUMP'` 在
`src/kernel|compile|execute` 下 0 命中，没有开关可开。

**所以**：node 7 的图没有 pass dump 可取，唯一的手柄是诊断给出的节点号与它所在图的声明；本页 ③
的声明侧原文来自同一份 dump 里 `stdlib/vjp.cml` 的那张图。**下一个人不必再花时间找 dump。**

## 边界与 provenance

- 只读：`src/`、plan、用例**零改动**；本页只新增报告页 + 索引重生成。
- 实跑：宿主 `out/latest/bin/camel`（命令原文见 ②③④）；此前的红是 `lane-ssa-residue` 从
  after run `20261129_105035_91628_bmj0` 的 `fail/*/meta.json` 取的，我这一轮在宿主**直接复现了同一句诊断**。
- 探针：宿主 `/tmp/vj_a.cml`、`/tmp/vj_b.cml`、`/tmp/sm3.txt`（dump）；本地副本 `D:\Temp\rq2\vj_a.cml`、`vj_b.cml`。
- 本树 `git status --porcelain=v1 -uall` = **0 行**（提交本页前），HEAD `53c10e9e96`。