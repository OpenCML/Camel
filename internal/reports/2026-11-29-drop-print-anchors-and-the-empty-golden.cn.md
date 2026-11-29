# 让 `drop_print` 跳过锚定节点之后，剩下的那条红不是 `erase`，是**空的 golden**

**类型**：只读测量 + 一份可直接落的补丁（**树是干净的**：`examples/case-study/edits.cml` 已改回原样，
补丁只在正文里；`plan`、`src/`、golden 一律未动）。前页
`2026-11-29-the-three-reds-worth-judging.cn.md` §1（这根红的成因与判定）。

## 0 一句话

(a) 方案（`drop_print` 跳过锚定节点）**按字面实现了、也测了**：四条从
`InvalidArgument of 'graph.erase'` 变成 `snapshot differs from golden` —— 因为被留下的那条锚定 print
是 `println(w.weight)`，程序于是打印 **`[[1.9999925], [-0.99998784]]` 一行**，
而 golden `test/plans/feat/golden/examples/case_study_drop_print.txt` 原来 **0 字节**（"什么都不打印"）。
⇒ 在"只动用例程序"的边界内这四条不可能绿：空 stdout 只有"把锚定 print 也删掉"才能得到，
而 `erase` 按契约拒删锚定节点。**记录层随之对齐之后（golden 换成那一行 + `desc` 改成本意）**，
四条转绿：`[SUMMARY] total: 124, pass: 123, fail: 0, skip: 1`（§3）。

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

配套的记录改动（**决策者授权后已落地**，与上段补丁同一个提交，理由是"记录与契约对齐"、
不是"为了让红变绿"：`erase` 按契约拒删锚定节点 ⇒ "什么都不打印"只有把锚定 print 也删掉才成立、
而那不可达 ⇒ 空 golden 记的是一个**不可达的行为**）：

- `test/plans/feat/golden/examples/case_study_drop_print.txt`：0 字节 → `[[1.9999925], [-0.99998784]]`
  （29 字节，带行尾换行，与同目录 `case_study_train.txt` 的写法一致；实测 stdout 那一行逐字）；
- `test/plans/feat/examples.plan.toml` 那条 `desc`：`"…erases every printing call … the program then
  prints nothing: …"` → `"…erases the printing calls which are only effects … the call that is the graph's
  exit anchors its graph and stays, so the program then prints only that one value. …"`；
  **`args`、`expect_exit`、其余断言一律未动**。

**落地后的读数**（run `20261129_111942_53908_30zs`，`[provenance] tip (dirty: 4 files) | binary built
2026-11-29T11:19:54+08:00 | tree /home/zjwei/camel-work/each-ports-tree | tier fast | jobs 8`）：

```
[SUMMARY] total: 124, pass: 123, fail: 0, skip: 1
[PASS] examples.case_study.drop_print.nvm   679.85 ms
[PASS] examples.case_study.drop_print.fvm   736.91 ms
[PASS] examples.case_study.drop_print.jit   761.56 ms
[PASS] examples.case_study.drop_print.prl   830.35 ms
```

与改前基线（`20261129_110953_57708_7l4m`）**逐名对照**：123 个具名条目，只有这四条
`FAIL → PASS`，**其余全部不变、新增红 0**。（这次运行的 shell 退出码是 1，但 `RUN_EXIT=0` —— 非零来自
同一轮自动跑的 `check-doc-links --citations`：`benchmarks/rq1/mandelbrot/README.cn.md:22/23`
那两条引用红，早于这件事存在、归决策者，不是这次改动带出来的。）

★ **给下一个人的坑（一行）**：`erase` 之后不要再用同一批 `Node` 句柄调 `is_anchor` 等读节点的问题 ——
句柄已失效，会报 `Invalid argument of 'graph.is_anchor': the node is not in its graph`；
要按节点分别处理，就一次遍历、一个节点只碰一次。

### 3.1 "提交 ≡ 读数"（这句必须留）

- **`d95a519316`（用例 + golden + `desc`）的文件内容 ≡ 上面那次 `(dirty: 4 files)` 读数所测的内容**：
  从跑完到提交之间没有再改过这三个文件，且**提交后 `git status --porcelain -uall` 空**。
- 第 4 件只改注释（`54f7b92f92`，`test/plans/feat/examples.plan.toml:268-272` 的 `#` 文字，不动断言/args）。
  改完又在**本机干净的树上**重跑了一次，run `20261129_112222_18060_kpru`：

```
[provenance] tip (dirty: 1 files) | binary built 2026-11-29T11:22:30+08:00 | tree /home/zjwei/camel-work/each-ports-tree | tier fast | jobs 8
[SUMMARY] total: 124, pass: 123, fail: 0, skip: 1
RUN_EXIT=0
[TREE] clean: the run left nothing under the checkout (git status --porcelain -u normal: 1 before, 1 after, 975 directories watched)
[TREE] 1 path were already uncommitted when this run started, not this run's: .camel-build-ccache.log
```

  那个 `(dirty: 1 files)` **不是我的改动**：本机 `git status --porcelain -uall` 空、HEAD = `54f7b92f92`，
  主机 checkout 里唯一的未提交项是 build 自己写在那儿的 `.camel-build-ccache.log`（`[TREE] … not this run's`，
  跑前跑后各 1）。⇒ **记录下来的状态（`54f7b92f92`）本身就是绿的状态**，不是脏树上的读数。
- shell 退出码仍是 1，但 **`RUN_EXIT=0`**；非零来自同一轮自动跑的 `check-doc-links --citations`
  （`benchmarks/rq1/mandelbrot/README.cn.md:22/23`，既有的、归决策者，别动它）。

## 4 这一件改了什么

`examples/case-study/edits.cml`（`is_anchor` 导入 + `droppable_print` + `drop_print` 的过滤器与文档）、
`test/plans/feat/golden/examples/case_study_drop_print.txt`、`test/plans/feat/examples.plan.toml` 的
`desc` 一行（这三个是 `d95a519316`），以及同一文件 `:268-272` 的注释文字（`54f7b92f92`，只改注释）。
`src/`、`registry`、`args`/`expect_exit`/其余断言、别的 golden 一行未动。