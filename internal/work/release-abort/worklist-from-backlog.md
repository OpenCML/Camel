# 从 backlog 移入的工作清单

`internal/backlog.md` 里日期早于 2026-12-07、状态不是完成且判为「真还没做」的卡，移入Release 里也会炸的不变量。
每张保留原卡号、原日期、原车道、来源、内容与判据；进来后的状态是 `待做`。原行里的后续备注一并保留。

## C-1204-106

- 原日期：2026-12-05
- 原状态：``todo（已并入 `resource-param-identity` 作第二步，`D-1204-332`）``
- 原车道：`backend`
- 现状态：`待做`

**来源**

**`Ref` 作 `var` 形参传递后再读，触发 `RefBox::boxOf` 的 `!handle->disposed()`**

**内容与判据**

`lane-kinds-oper` 探针：把 `Ref` 当 `var` 形参传再读它，`state/module.cpp(106)` 抛 `a Ref box that is still read has been released: the plan's release point is misplaced (exec_plan.cpp, the LOOP slot and applyRefEntriesForLoopExit)`；8 条探针 entry 里 **5 条被 signal 杀掉**（崩前 stdout 已出）。**与既有的释放点问题同族**（`exec_plan.cpp` 的 LOOP slot 与 `applyRefEntriesForLoopExit`），但这里的触发面是“`var` 形参传递”这条冷路径。**已查清（2026-12-05，`lane-arrangeable` 只读 + 本机实跑）**：**与 loop 无关**——单函数、`var` 形参、调完再读就崩，`std::nvm/fvm/jit/prl` 四条后端全崩 ⇒ 是执行计划那一行。机制：`main` 在 `state::ref(3)` 处 take 一份 hold，`hr(x)` 被当作 `x` 的**末次使用** ⇒ `GiveBack` 落在**调用处**；**调用之后那次 `state::get(x)` 没进 `usesAt`**（进了的话 hold 要多一份）⇒ `1−1=0`，调用一返回盒子就 `dispose()`（`ForeignResourceControlBlock::dispose()`，`src/kernel/core/rtdata/foreign.cpp:169-191` 是唯一置真点；`releaseCountNow():128-142` 在 holder 归零时调它），下一行撞 `module.cpp:103` 的 `!handle->disposed()`（发布构建里也活着、`fail_invariant`、主机 `SIGABRT rc=134`）。**触发条件就一条：形参写成 `var`**（改非 `var` ⇒ exit 0；先读后调用 ⇒ exit 0；`var y = x` 另持一份 hold ⇒ exit 0；形参只读 ⇒ 仍崩）。`var` 形参传的是**调用者的槽**不是副本（`builder_calls.cpp:1503-1670` 只绑名字/位置；设计原则 `docs/design-principles.cn.md:823`）。**同源第二处**是 `builder_resources.cpp:434-442` 的 `walk.ports.find(operand)` 落空（即 `C-1204-105`）：值在 `var` 交接处被当成新版本。**修法方向（不是释放点：`GiveBack` 的“末次使用”是设计原则 10.5 的定版语义）**：把“把变量交给 `var` 形参”记成该值的一次使用、并让 `var` 交接不改变变量身份；第一处看 `exec_plan.cpp:1415 planRefRows` 与喂它的 `ValueUses`（`usesAt` 为何少了调用之后那次 `state::get`）。**最小复现**：`D:\Temp\refbox-probe\min_var.cml`（204 B，`hr(var c: Ref<int>){ return state::get(c) }`，`main` 里 `println(hr(x))` 之后 `println(state::get(x))`），判据 = 该程序 **exit 0 且打印 `3` 与 `3`**，`feat/` 相关计划不新增红。

**原备注**

原状态记已并入 `resource-param-identity`，该事项不在树中；按同一 `module.cpp(106)` `boxOf` 断言归本事项。
