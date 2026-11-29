# 三点对照：流程没截断，`Each` 没执行（并订正上一页的一句话）

**类型**：真缺陷（执行侧）。**状态**：只读探针，未改 `src/`、未改 plan。

## ① 探针程序与三次运行的完整输出

三次都跑 `args = ["${case}", "std::nvm"]`，三份程序的第一条语句都是 `println('MARK')`：

| 程序 | 结构 | 完整 stdout | 长度 |
|---|---|---|---|
| **A** | `println('MARK')` 一行 | `MARK\n` | 5 |
| **B** | `MARK` + `var out: int[] = []` + `let r = (0 .. 3)->foreach<func (i: int) sync { out->append<i> }>` + `println(out)` | `MARK\n[]\n` | 8 |
| **C** | 同 B，但 `foreach` 的结果**不绑定** | `MARK\n[]\n` | 8 |

**原文（B）**：
```camel
func main() sync {
    println('MARK')
    var out: int[] = []
    let r = (0 .. 3)->foreach<func (i: int) sync { out->append<i> }>
    println(out)
}
```

## ② "截断点在程序开始之前"能不能再收紧一格：**不能——这句话是错的，订正**

上一页（`2026-11-29-each-body-in-graph.cn.md`）写"绑定结果后连 `MARK` 都不打 ⇒ 流程被截断"。
本次三点对照里 **B 打出了 `MARK\n[]\n`**（8 字符）——**`MARK` 打出来了**。
⇒ **流程没有截断**；上一页那条"0 字符"读数来自**另一个探针形式**（多行 lambda 体），与本次三点对照不一致，
**以本次三点对照为准**，并且那条 0 字符读数单独记作"待解释的孤立读数"，不再作为判据。

## ③ 调度一侧的读数

- `src/kernel/execute/` 里**没有 `Each` 的执行分支**（`git grep 'GCNodeKind::Each' src/kernel/execute` 只命中注释文字）；
- 运行时的 `Each` 只在这几处被当节点看待：`src/kernel/include/camel/runtime/graph.h:574`
  （`return kind == GCNodeKind::Brch || kind == GCNodeKind::Loop || kind == GCNodeKind::Each;`——**region 节点**这一族）、
  `src/kernel/runtime/branch_arms.cpp:364`（`if (graph->node(ref)->kind == GCNodeKind::Each) {`，运行时唯一按 `Each` 分叉的地方）、
  `src/kernel/runtime/draft_inline.cpp:1804`（`kind == GCNodeKind::Each`）。

## ④ 下一层的判类

三选一里选**第一个**，但要按读数收紧成一句：

> **调度把 `Each` 节点当"无效果"跳过（既不执行 body，也不提前结束整个程序）。**

**为什么是这一类的读数**：A/B/C 三次都打出了 `MARK`（流程在跑），但 B 与 C 的 `out` **都是 `[]`**（`Each` 的 body 一次没跑），
且**绑定与不绑定结果毫无差别** ⇒ 不是"结果被丢弃导致后续不可达"（若那样，绑定与否应产生差别），
也不是"`bind` 生成了第二张图而执行的是空图"（那样连 `println` 后的输出也会断，而实际 `[]` 照出）。

## 边界

不改 `src/`、不改 plan。本页还订正了上一页一句话（"连 `MARK` 都不打"），旧句保留在上一页，
本页写明读数与订正理由。
**已修、在本枝之外**：本缺口已由 `lane/rq1-repro` 的 **`66f6f5e2b0`** 修好（`[PASS] new_values.dropped_foreach_lambda 105.18 ms`；把该枝 gir 三文件退回 `66f6f5e2b0^` 即复现本页读数），**未合入 integration** ⇒ 尖上仍红，但**别再修一遍**。
