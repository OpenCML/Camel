# `inline(at, fn, args…)`：引擎不用动，代价要量

卡：`task-503`。枝：`lane/inline-variadic`（从 `integration` 尖 `f1869a7bc1` 起）。
起因：`probe.editview/editview.sec2_log` 是快层真红，`test/cases/probe/editview/sec2_log.cml#log_result`
逐字抄 `docs/design/graph-editing/README.cn.md` 第 2 节 example 2，而库里 `inline` 只收两个参数。
裁决在 `internal/questions/2026-11-29-is-inline-three-parameters-or-two.md`：**选 (A)，`inline` 收 `args…`**；
本页按决策者 2026-11-30 的第二条裁定实现，**认「错误位置在块尾提交」这个折衷，并把代价量出来**。

## 1. 判词

三件事分开说：

- **绑定本身不用动引擎**：草稿层已经有「把一个值变成草稿节点」的公开面，被调函数的形参绑定走的是
  `inlineKernel` 今天就在走的那条链（造一个 FUNC 节点、把实参挂成它的输入、交给 `inlineCallableInDraft`）。
- **要改的是三处库面**：签名（`src/stdlib/graph.cml#inline`）、内核（`src/stdlib/graph/txn.cpp#inlineKernel` 里
  那条「没有实参就拒绝」的分支）、薄包装（`src/stdlib/graph/txn.cpp#inlineCallKernel` 改成
  `inline(at, callee(at), 实参…)` 的转发）。
- **折衷是类型检查**：设计第 8 节要「实参类型与 `fn` 的形参相符、当场失败并指出这一步的源码位置」，
  今天的 `when` 谓词表达不出「第 i 个实参的类型 = `G` 的第 i 个形参类型」，只能落到块尾提交的
  「签名与声明一致」检查。这条折衷用一条**负例**量：`inline(at, fn, 错类型的值)` 必须**失败**，
  且报的是提交检查那条诊断。

## 2. 设计页要什么

- 算子表：`| \`inline(at, fn, args...)\` | 把函数值 \`fn\` 的体以 \`args\` 为实参拼进 \`at\` 所在的区域，交出结果节点 |`。
- 第 2 节 example 2：`inline(out, func (y: float) sync { … }, out)` —— 三个实参，第三个绑到 `y`。
- 第 8 节两条检查：`inline` 一步要「实参类型与 `fn` 的形参相符；实参在 `at` 的区域里看得见」。
- 第 15.3 与 §16.1 的例：`inline(c, g, x)`，实参按位置对应 `g` 的形参。
- 第 11 节迁移：`add_constant` 删掉，它是 `inline(at, () => v)` 的特例 —— 即「把一个值放进图里」
  这条路走闭包捕获，不走造节点。

## 3. 引擎侧读数（只读核对，未改一行）

**把一个值变成草稿节点，现成三件：**

| 公开面 | 位置 | 作用 |
|---|---|---|
| `appendStaticSlot(slot_t, Type *)` | `src/kernel/include/camel/runtime/draft.h` | 把值放进草稿的静态区，交出槽号 |
| `materializeStaticValue(slot_t, Type *, uint8_t)` | 同文件 | `appendStaticSlot` + `addNode(Data, dataIndex = -槽号, kGCNodeFlagConstant)`，**交出节点** |
| `relocateStaticValues(...)` | 同文件 | 静态槽里的 GC 对象按槽的类型重定位，放进去的指针值不会漏 |

**绑定走今天已有的那条链**（`src/stdlib/graph/txn.cpp#inlineKernel`）：

1. `draft.addFuncNode(calleeGraph->id(), valueType)` 造一个 FUNC 节点；
2. 每个实参 `draft.appendInput(DraftEdgeKind::Data, call, 实参节点)`；
3. `camel::runtime::inlineCallableInDraft(...)`（`src/kernel/include/camel/runtime/draft_inline.h`）
   把调用节点的输入绑到被调函数的形参、把体拼进区域、交出 `valueExit`。

今天这条链的前面被一行拒绝挡住：`!calleeGraph->normPorts().empty()` ⇒ 「函数值要实参，就到一个它的调用处去展开」。
`args…` 就是把那一行换成循环。

**变参声明有先例**：`src/stdlib/prelude.cml#print` / `#println` 就是 `export func print::<T>(x: T, ...rest) => T panic`。
**内核拿得到变参尾巴**：`src/kernel/include/camel/core/operator.h#ArgsView` 有 `size()`、`slot(i)`、`type(i)`。

⇒ **不需要新增引擎 API。** 这句是决策者裁 (a) 的依据，记在这里。

## 4. 要改的三处与绑定顺序

1. `src/stdlib/graph.cml#inline`：`inline::<G>(at: Node, fn: G, ...args) => Node when is_function::<G>()`。
   零实参是这个签名的一个特例（现有两参调用照旧成立：`inline(n, func () { 0 })`）。
2. `src/stdlib/graph/txn.cpp#inlineKernel`：第 2 位之后的每个实参，按**位置顺序**挂成 FUNC 节点的输入；
   `Node` 句柄实参直接用它的节点，其它值用 `materializeStaticValue` 变成常量节点。
   被调函数若有捕获，仍按今天的规矩拒绝（捕获是值，拼进另一张图就名不副实）；
   `at` 的三条位置规则（`at` 是同一函数的调用 / 是链上的语句 / 是纯节点）一个字不改。
3. `src/stdlib/graph/txn.cpp#inlineCallKernel`：保留 `inline_call`，改成「读 `callee(at)`，然后走
   `inline(at, 那个函数值, 实参…)`」的薄包装，展开机制只有一份；旧名不删。

**绑定顺序**：按实参书写顺序对形参位置（第 1 个实参 → 第 1 个形参），捕获不上，`args` 尾部不补齐 ——
个数不符由提交的签名检查报。

## 5. 折衷 (a) 与它的量具

**认的折衷**：类型不匹配时，报错位置在**块尾提交**的「签名与声明一致」，不在 `inline(...)` 这一步；
`args` 在 `at` 区域的**可见性**同样由提交的区域检查兜底。

**量具（本卡的负例）**：一条 `inline(at, fn, 错类型的值)` 的用例，判据是
① 退出非 0；② 诊断是提交检查那一条（贴原文）；③ **不是**静默通过。
若它今天静默通过（没有诊断），折衷不能接受，回到 (b) 先补前端谓词 —— 这条判据写在这里，不靠记忆。

**记账**：`internal/backlog.md` 记一张设计缺口卡（有主人、不写 mark）：缺的是「`when` 谓词里表达
『第 i 个实参类型 = 函数值的第 i 个形参类型』」的能力，补的时候把本卡的负例升成「当场失败」。

## 6. 验收

1. `test/plans/probe/editview.plan.toml` 的 `editview.sec2_log` **PASS**（贴 stdout 原文与 `exit 0`）；
2. `test/plans/feat/modules` 逐名 **0 新红**（两份 `std::jgir` 金样已在 `lane/funcvalue-text` 重录，
   本卡不动它们）；
3. `git grep -n 'inline(' -- docs src/stdlib` 每处调用点仍成立；
4. 负例：类型不匹配必须失败。**判定落在哪一步由读数决定，不由判词决定**：实参类型对不上时，
   `graph.inline` 当场拒（第 4 节 (C′)，原文：
   `Invalid argument of 'graph.inline': argument 1 of the argument list has type string, the function
   value's parameter is float`）；提交侧那一半量下来没有答案源（第 8 节），因此这一条按「`inline`
   拒绝」验收，并把提交侧的边界写进第 8 节，不写成已修；
5. 本页写清新签名、`args…` 的绑定顺序、薄包装在哪一处。

## 7. 不在本卡里

- `println(func)` 的输出策略（`internal/questions/2026-11-29-what-is-the-text-of-a-function-value.cn.md`
  第 ② 节，等裁定）。
- `when` 谓词本身（记为设计缺口，不在本卡补）。
- A3（`lane/a3-opt-order`）—— 另一条枝、另一件事。
## 8. 提交侧的类型检查：问题没有答案源（2026-11-30 深夜里量的）

决策者要求「提交的类型检查要覆盖编辑新加或改接的边」，负例是「绕过 `inline`、用 `replace`/`connect`
接一条错类型的边，提交必须拒」。逐条量下来，这一条**今晚落不了**，原因不是判定写得不够狠，而是
**运行时没有「这个算子接受哪些实参」的答案源**。

**先说清楚洞在哪**（这一条是确定的）：`EdgeChecker::checkNode`（`src/kernel/runtime/graph_edges.cpp`）
的 `switch` 只为 `Gate`/`Join`/`Accs`/`Func` 四个种类做了判断，`GCNodeKind::Oper` 落进 `default: break`
——**算子节点的入边从来没有任何检查比过**。读数（`replace(a, add_constant(d,'text'))`，`subject` 是
`let a = 1 + 1; return a * 3`）：

```
before: mul kind=Oper op=:op/mul_l type=int   arg0 type=int
        new arg0 type=string
after:  mul kind=Oper op=:op/mul_l type=int   arg0 type=string
commit ok
```

**三种补法各自被一条读数否掉**（都在同一棵树上量的）：

1. **拿算子声明里的签名**（`OperatorTable::recordOf(id)->signature`）：内核算子根本没陈述签名。
   读数：`':op/mul_l' sigStated 0 sig 0 resolverStated 0 resolver 0 traits 1`（`:io/println`、
   `:str/format` 同）。⇒ 补上去是个空检查。
2. **类型无关的重载查询**（`operatorOverloadType`，`draft_types.cpp` 的 `operResultType` 用的那支）：
   对**合法**调用也答 `none`。读数：`':io/println' args(1) overload=none`，而那支程序里
   `println('start')` 是合法的（它的规则读常量格式串）。第一次照这个写出来的检查，报的就是
   `graph 'subject' node 1 (11): is called with ordinary arguments of type (string), and ':io/println'
   takes no such arguments` —— 把一个合法调用判成缺陷。
3. **带常量的 `resolveWith`**（`reinferDraftTypes` 的真路子）：`(int,int)` 的 `:op/mul_l` 答对，
   `(string,int)` 答 `none`；但 `:io/println` 带常量**仍答 `none`**，`:op/access_key` 同。
   ⇒ 运行时里「这个算子拒这些实参」和「这条规则要的是编译器手里的东西」**是同一个答案**。

**再量一层**：把「算子按实参给出的结果类型 ≠ 节点带着的类型」当作唯一可判的一支，遍历一处提交里的
每个 `Oper` 节点，量的是——**凡是规则给出了类型的，给的就是节点带着的类型**：

```
':op/idx_arr'       yielded=Node      declared=Node      same=1
':str/format'       yielded=string    declared=string    same=1
'graph:commit'      yielded=(() => int uses var console)!  declared=(() => int)!   same=1
':op/tag_is_error'  yielded=bool      declared=bool      same=1
':op/tag_error_info' yielded={ kind: string, … }  declared={ kind: string, … }  same=1
':op/mul_l' (int,int) yielded=int     declared=int       same=1
':io/println'       yielded=none      declared=string    （none 不可读作拒绝）
':op/access_key'    yielded=none      declared=string    （同上）
':op/mul_l' (float,int) yielded=none  declared=int       （同上）
```

也就是说：**这一支在实践中是空的**——算子调用本来就由它自己的规则定型，规则答得出类型时两者必然相同；
答不出时 `none` 又不能读作拒绝。于是「提交侧拒绝错类型的算子边」**没有可判的情形**，只有一个需要
答案源的缺口。

**闭合它要动的是编码面，不是判定面**（记为缺陷卡，今晚不做）：把算子**解析出的签名**在编码时随节点
存下（或让 `Context` 提供编译器那条 typing 入口），提交才能问出「这个算子接受不接受这些实参」。
在那之前，`inline` 这一步的拒绝（本卡第 4 节，(C′)）是唯一能给出可读诊断的地方；`replace`/`connect`
绕过它接错边，提交仍然答 `ok`——这是本卡的已知边界，不是已修项。
