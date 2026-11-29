# 读数：`Each` 的 body **在**图里，问题在"它不执行"（推翻上一页的判类）

**类型**：真缺陷（运行时/调度面）。**状态**：只读探针，未改 `src/`、未改 plan。
**本页推翻上一页**（`2026-11-29-dropped-foreach-lambda.cn.md`）的判类"元素函数体没进图"——见下。

## ① body 的构建点（`file:line`）

- `src/compile/src/gir/builder_control.cpp:2942-2945`：
  ```cpp
  bodyPart =
      buildArm(gct->eachBody(), {}, runtime::GCRegionKind::EachBody, [&](ArmBuild &part) {
          declarePorts(part);
      });
  ```
- 节点的落地：`src/compile/src/gir/draft_graph_builder.cpp:288` ——
  `draft().addEachNode(runtime::GCEachBody{.join = join, .spaceForm = spaceForm}, type);`
- 状态收集（append 型 state 那一支）：`builder_control.cpp:4112` 调用 `collectLoopAppends(bodyPart, gct, stateTypes, emptyInitial);`，
  实现 `builder_control.cpp:4839`。

## ② `Each` 的图读数（`std::jgir canonical=true`，只读探针）

- **`:struct/append_arr` 在文档里 —— 在**：探针 `expect_output_contains = [":struct/append_arr"]` **PASS**（整份文档 1300+ 行）。
  ⇒ 元素函数体的那次 append **确实进了图**，body 没有被丢弃。
- **所以上一页"元素函数体没进图"是错的**（当时只有 `out` 打印 `[]` 这一条读数，归错了层）。
  **这一页的读数把"最像的解释"否掉了一次**——记在这里，不悄悄改。

## ③ 探针 2 的解释（把结果绑到 `let r =` 后打印，0 字符、exit 0）

**是"根本没执行"，不是"执行了但参数为空"**：探针程序第一条语句就是 `println('MARK')`，
读数仍是 **空输出（0 字符）** ⇒ **连 `MARK` 都没打出来** ⇒ 流程在**第一次 I/O 之前**就被截断了，
不是 `println` 拿到了空参数。两者的区别正如你所说：**前者说明流程被截断**。

（对照：**不绑定**结果的原文能打出 `[]`——说明 `println(out)` 本身是能执行的；一旦把 `foreach` 的结果绑到名字，
整个程序连第一条 `println` 都不出。这是两次运行之间唯一的结构差异。）

## ④ 判类

三个候选**全部否掉**：

| 候选 | 读数 | 结论 |
|---|---|---|
| `Each` 的 body 在降级时被丢弃 | jgir 文档里有 `:struct/append_arr` | **否** |
| `foreach` 的调用点没把元素函数接上 | 图上 body 与 append 都在（接上了） | **否（在编译期）** |
| `out` 的 `append` 被当成无效果删掉 | append 出现在图里 | **否** |

**改判**：**`Each` 在运行时不执行**——图建对了，运行时/调度没跑它；而且**把结果绑到名字后连 `MARK` 都不打印**，
说明截断发生在比 `Each` 更早的位置（整个程序没开始跑）。**落点从 `gir` 转到运行时/调度一侧**，
下一次取证应查"绑定 `foreach` 结果后 `std::nvm` 的调度起点"（`src/kernel/execute/` 的 pass 起点）而不是 `gir`。

## 边界

不改 `src/`、不改 plan。本页给：body 构建点两处、`Each` 图读数（append 在）、探针 2 的解释（流程截断）、
以及被推翻的那条判类。