# 让 `drop_print` 跳过锚定节点之后，剩下的那条红不是 `erase`，是**空的 golden**

**类型**：只读测量 + 一份可直接落的补丁（**树是干净的**：`examples/case-study/edits.cml` 已改回原样，
补丁只在正文里；`plan`、`src/`、golden 一律未动）。前页
`2026-11-29-the-three-reds-worth-judging.cn.md` §1（这根红的成因与判定）。

## 0 一句话

(a) 方案（`drop_print` 跳过锚定节点）**按字面实现了、也测了**：四条从
`InvalidArgument of 'graph.erase'` 变成 `snapshot differs from golden` —— 因为被留下的那条锚定 print
是 `println(w.weight)`，程序于是打印 **`[[1.9999925], [-0.99998784]]` 一行**，
而 golden `test/plans/feat/golden/examples/case_study_drop_print.txt` 是 **0 字节**（"什么都不打印"）。
⇒ **在"只动用例程序"的边界内，这四条不可能转绿**：空 stdout 只有"把锚定 print 也删掉"才能得到，
而 `erase` 按契约拒删锚定节点。要绿只有一条路：**golden 加那一行**（记录层，归决策者）。

## 1 改前 / 改后（同树、同族、逐名对）

三次补跑都在我这条车道的树里（`D:\Temp\each-ports-tree`，`examples/case-study/edits.cml` 与该树 HEAD
的 tip 版本**逐字相同**，所以补丁在 tip 上同样适用）：

| 次 | run | 状态 | `[SUMMARY]` |
|---|---|---|---|
| 改前（基线） | `20261129_110953_57708_7l4m` | 树干净 | `total: 124, pass: 119, fail: 4, skip: 1` |
| 改后（(a)：跳过锚定） | `20261129_111132_88324_oicv` | 只脏 `edits.cml` | `total: 124, pass: 119, fail: 4, skip: 1` |
| 附测（把锚定那条 `replace` 成它自己打印的值） | `20261129_111457_68596_1gp1` | 只脏 `edits.cml` | `total: 124, pass: 119, fail: 4, skip: 1` |

`[provenance]`（改后那次，逐字）：
```
[provenance] tip (dirty: 2 files) | binary built 2026-11-29T11:11:40+08:00 | tree /home/zjwei/camel-work/each-ports-tree | tier fast | jobs 8
```

**逐名对照**：改前 123 个具名条目（+1 skip），改后同样 123 个，**每一条状态都不变**（`PASS=119`、`FAIL=4`）；
失败的四条仍是 `examples.case_study.drop_print.{nvm,fvm,jit,prl}` ⇒ 判据②（同族其余条目逐名不变、新增红 0）
**成立**。变的是这四条**为什么红**：

```
改前： [INFO] expected exit 0, got exit 1
       [INFO] output contains '[Error]'
       [stderr] … edits.cml:90:9: [Error]: Invalid argument of 'graph.erase': the node anchors its graph …

改后： [INFO] snapshot differs from golden
       [stdout] [[1.9999925], [-0.99998784]]
       [stderr] (empty)
```

## 2 为什么"跳过锚定"到不了绿：golden 是空的

- `test/plans/feat/golden/examples/case_study_drop_print.txt`：**0 bytes**（`git cat-file -s` 得到 0）。
  对照 `case_study_train.txt` 的三行是 `loss before: 3.7500` / `loss after:  0.0000` /
  `[[1.9999925], [-0.99998784]]` —— 被留下的那条锚定 print 打的就是**第三行**。
- 于是：留一条 print ⇒ stdout 一行 ≠ 空 golden。**锚定 print 不删，空 golden 就永远不成立**；
  而锚定 print 删不掉（`erase` 拒），所以 (a) 的终点是"换了失败原因的红"，不是绿。
- **补充实测（负结果，值得记）**：我也试了"不跳过、改为把锚定 print `replace` 成它自己打印的那个值"，
  想用"节点没了但图交出的值不变"骗过 golden —— **同样是一行**：图交出值之后由 driver 写出，
  stdout 还是 `[[1.9999925], [-0.99998784]]`。⇒ 空 golden 在这条语义下**不可达**，
  不是写法问题，是记录与行为对不上。
  （这条实验里还量到一个坑：先 `erase` 再对同一批 handle 调 `is_anchor` 会报
  `Invalid argument of 'graph.is_anchor': the node is not in its graph` —— 句柄被删后就失效了，
  所以真要按节点逐个处理只能"一次遍历、一个节点只碰一次"。）

## 3 要绿，只有一处必须改：golden 加那一行

**代码部分已经测过、可直接落**（在我树里跑过两次以上，逐名无新增红）。补丁（`git diff`，树已改回干净）：

```diff
diff --git a/examples/case-study/edits.cml b/examples/case-study/edits.cml
--- a/examples/case-study/edits.cml
+++ b/examples/case-study/edits.cml
@@ -7,7 +7,7 @@
 import { flatten } from array
-import { Draft, Graph, Node, abort, commit, erase, graphs, graphs_of, is_constant, nodes, op, op_name, open, replace, type_name, type_of } from graph
+import { Draft, Graph, Node, abort, commit, erase, graphs, graphs_of, is_anchor, is_constant, nodes, op, op_name, open, replace, type_name, type_of } from graph
 import { is_function } from types
@@ -41,6 +41,16 @@ func is_print(n: Node) => bool {
     }
 }
 
+// Whether the node is a printing call the draft may erase: one that does not anchor its graph.
+//
+// `erase` refuses a node that anchors its graph (`InvalidArgument`: the graph's exit, output or
+// return, or the end of a branch arm). In the training program the last printing call is the node
+// the graph hands on, so it is that anchor, and the rewrite leaves it where it is: it erases the
+// printing calls that are only effects, and the call that writes the program's own value stays.
+func droppable_print(n: Node) => bool {
+    return is_print(n) && !is_anchor(n)
+}
+
@@ -113,10 +123,12 @@ export func list::<F>(p: F) => F! sync {
-/// Drops every printing call of the program: a rewrite that loses an effect.
+/// Drops the printing calls of the program that are only effects: a rewrite that loses an effect.
+/// The printing call whose value the program hands on anchors its graph and stays where it is --
+/// `erase` refuses an anchored node -- so the program still prints that one value.
 export func drop_print::<F>(p: F) => F! sync {
     let d = open(p)
-    let prints = draft_nodes(d)->filter<is_print>
+    let prints = draft_nodes(d)->filter<droppable_print>
     return if len(prints) == 0 then declined(d, p) else erased::<F>(d, prints)
 }
```

配套的记录改动（**不在我这条边界内，需要一句授权**）：

- `test/plans/feat/golden/examples/case_study_drop_print.txt`：空 → `[[1.9999925], [-0.99998784]]`；
- `test/plans/feat/examples.plan.toml` 那条 `desc` 里 "the program then prints nothing" 一句随之过期
  （desc 不被验证，只是文档；但"erases every printing call"也得改成"erases the printing calls that
  are only effects"）。**args 不用动**。

改完这处后这四条应当是绿的；要我落的话，回一句"golden 加那一行"，我把补丁 + golden 一起提交、再跑一遍同族给你四条绿 + 逐名对照。

## 4 这一件没改什么

`plan`、`golden`、`src/`、`registry` 一行未动；`examples/case-study/edits.cml` 试完已**改回原样**，
`git status --porcelain -uall` 空（本页是唯一改动）。