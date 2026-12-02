# 「exit 尚未确定」该不该按 void 读？——同一个助手 15 处调用里，判「丢弃了值」的两处口径不同

**状态**：已答（答复原文见末节；本页已归档到 `internal/questions/reviews/`）

## 问句

`isVoidGraphExitType` 回答「这个结果类型算不算 void」，它的实现比名字宽：

```
src/compile/src/gir/builder_helpers.h:69
inline bool isVoidGraphExitType(Type *type) {
    return type == nullptr || type == Type::Void() || type->code() == TypeCode::Void;
}
```

`type == nullptr` 这一支把**「exit 尚未确定」**也读成 void。`FunctionType::exitType()` 在函数类型**没写**结果类型时返回的正是空指针，于是 `(: int) => <null>`（参数写了、结果还没写）这种形状在这助手眼里等于 `(: int) => void`。

这件事在「结果是什么」的多数调用点无害（还没定就按「没有值」处理）；但在**判「谁丢弃了一个值」**的两处，它决定报不报一条错误，两处的口径现在不一样：

| 判「丢弃了值」的两处 | 位置 | 今天怎么读 exit |
| --- | --- | --- |
| `visitFuncNode`：lambda 站在「位置写了 `void`」的形参上，把它的 body 记进 `droppedByPosition_` | `src/compile/src/gir/builder.cpp:1240-1241` | **已收紧**：`expectedFunc->hasExitType() && isVoidGraphExitType(expectedFunc->exitType())`，只认**写明的** void |
| `rejectValueDroppedByParameter`：调用点的 `with` 形参类型说「传进来的函数交回 void」，就判实参那个函数体末句丢弃了值 | `src/compile/src/gir/builder_call.cpp:336` | **仍松**：只调 `isVoidGraphExitType(...->exitType())`，没问 `hasExitType()` |

全库这个助手共 15 处调用（`git grep -n isVoidGraphExitType -- src/compile/src/gir`，除定义处）；本页只核了「判丢弃」的这两处，其余 13 处**未逐个核**，不在此页结论内。

问题：**判「丢弃了值」时，「形参的函数类型写明了 void」是不是必要条件？** 还是「读出来像 void 就算」？

## 读数

**① 用宽读法（不加 `hasExitType()`）会多报真诊断**。本卡第一版只写 `isVoidGraphExitType(expectedFunc->exitType())`，`feat/compile` 读到：

```
[tier] fast: 115 plan file(s), 2763 declared test entries, 2763 started
[SUMMARY] total: 2763, pass: 2743, fail: 14, known failures: 6
```

比改动前（clean 树）多出的那一条是 `pipe.lambda_takes_receiver_type`，它的 stderr 是三条**真诊断**（不是断言错位）：

```
lambda_takes_receiver_type.cml:18:9: [Error]: The result of '+' is not used, and '+' changes nothing: ...
lambda_takes_receiver_type.cml:24:9: [Error]: The result of '*' is not used, and '*' changes nothing: ...
lambda_takes_receiver_type.cml:27:9: [Error]: The result of '*' is not used, and '*' changes nothing: ...
```

那些 lambda 写的是 `let a = 5->func (y) { y + 1 }`，**结果由 body 定成 `int`**，什么都不丢。探针把位置递下来的类型打出来是：

```
[PROBE] lambda expected=(: int) => <null>
[PROBE] lambda expected=(: R) => <null>
[PROBE] lambda expected=(: int) => <null>
[PROBE] lambda expected=(: int) => <null>
```

即：pipe 在 body 决定结果之前递下来的是「结果没写」的函数类型，`isVoidGraphExitType` 把它读成 void，于是四条正常 lambda 的末句被判成丢弃值。

**② 收紧后回到逐名不变**（同一尖端，构建主机，fast 层）：

```
feat/compile    2763 declared / pass 2744 / fail 13 / known failures 6
```

与 clean 树两次跑的失败名单 `Compare-Object` 结果 `same set: True`，13 条全在 `internal/collab/references/baseline-reds.md` 的 `feat/compile` 名单里。

**③ 第二处（仍松的那处）今天为什么还没爆**：走它的都是**声明里写明的** `with <f: (item: int) => void>`（`foreach` / `unordered_foreach` / `foreach_arr` 一类），exit 确实写了 void；「结果没写」的函数类型主要从 pipe 这类**位置**递下来，而位置上的 lambda 不走调用点判定（走 `visitFuncNode` 那条）。所以它现在是**潜在**误报点，不是现行误报。

## 为什么这一问要负责人定

宽读法不是笔误，它有立场：「没有结果」与「结果是 void」在多数地方等价，助手就是照这个立场写的。要不要在**判错**的两处改口径，等于回答「这条规则判的是『这个值的类型是 void』还是『这个位置说了它不要值』」——后者要求**写明的 void**，前者允许**推断的 void**。两种读法都能自圆其说，但会影响将来 `with <f: (item: T) => U>`（U 由别处定）这种声明上写正常返回值的元素函数会不会被误报。

## 默认（不等回答也照这个开工）

**判「写明的 void 才算」**：`rejectValueDroppedByParameter` 也改成 `signature->withTypeAt(i)` 是函数类型且 `hasExitType() && isVoidGraphExitType(exitType())`；或者把助手拆成两个名字（`isVoidGraphExitType` 保留原义，另加 `isWrittenVoidExitType`），让「判丢弃」的两处只调后者。

**理由**：规则报的是一条错误，前提必须是被调用者**声明**了它不要这个值；「还没定结果」不是「不要值」，把它读成 void 会把合法程序判红（上面 ① 就是四行合法 lambda 被判红）。这与 2026-11-27 那页的裁定一致——判定「看形参的类型」，而形参类型要**说出口**才作数。

**判据**（按默认开工时用）：`feat/compile` 2763 条逐名不变（今天 13 红）、`feat/consistency` 1201 条逐名不变（今天 0 红）；并补一条今天没有的用例：形参写成 `with <f: (item: T) => U>`（U 由别处定）、元素函数写正常返回值，必须保持绿。**这条用例是这一问能不能落地的唯一证据**，没有它就只能读代码。

**可被这两条推翻**：① 负责人说「『尚未确定』按 void 读是对的，报出来也要报」；② 设计页里能找到「判丢弃时认推断的 void」的原句（给 `file:line`）。

## 影响面

- 潜在误报点 1 处：`src/compile/src/gir/builder_call.cpp:336`（`rejectValueDroppedByParameter`）。今天没有用例踩到，故不红。
- 已收紧 1 处（本卡新判断）：`src/compile/src/gir/builder.cpp:1240-1241`，见提交 `0fc0e3756d`（`gir: a lambda at a parameter that hands back nothing drops its last value`）；同一提交的正文写了这一句：「`isVoidGraphExitType` 把『尚未确定』读成 void 会把不丢值的 lambda 判成丢值；本次只在新判断里收紧，既有调用未动。」
- 无关但相邻的一处：`src/compile/src/gir/builder.cpp:1878`（`declared : void` 的那条规则）虽然也只用 `isVoidGraphExitType`，但它前面有 `!inferredExitGraphs_.contains(...)`——没写结果类型的 body 会被登记进那个集合、根本不进这条判断，所以它不含本页这个口子。

## 答复（决策者，2026-11-29）

本页默认是对的。11-27 的答复已定：判"丢弃了值"看形参的类型——形参**声明**的函数类型交回 `void`。出口尚未写定的函数类型没有声明 `void`，不算。

修法：抽出一个判定（"声明了 void 出口"），让两处判断都调它，不在两处各写一遍；另外 13 处调用这次不动。验收：`feat/compile`、`feat/consistency` 失败名单逐名不变，并新增一条 `(item: T) => U` 形参的用例，保持绿。
