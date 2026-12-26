# 六条旧红：第一次变红的晋级趟次、来源提交与关缓存对照

> 用途：C-1216-800（旧红来源）的读数页。六条 = `modules.autodiff_library_reverse autodiff.loop_branch.fvm/.nvm`、`autodiff.two_loops.fvm/.nvm`、`transforms open_shape_loop_round_counts.fvm/.nvm`、`transforms transpose_loop_condition_reads_state`、`modules.onnx ort_library_gradient`、`trans.cpp narrow_argmax`。三条在 361/362 表红、无卡；本条只查来源与关缓存，不改期望、不改源码、不开卡。
> 来源：C-1216-800 车道交回（`lane/C-1216-800-old-reds-source`，基 `41dd430e60`）。关缓存五条的读数与脚本在主机 `/tmp/p798/`（读数树 `cfbca13254`，2026-12-25 读数）；onnx 一条由本车道在同一安装、同一方法上补跑。

## 三个口径

- **变红趟次**：逐张读晋级记录 `internal/reports/<日>-promotion-<N>.record.json` 的 `red_table`（91..362）；更早的表只在旧格式 `*-promotion-<N>-reds.tsv` 里有（2、3、4、8、19、24、25、26、50、66..90）。
- **表里只有类与证据**：新格式的 evidence 是 `exit` 或一条断言，没有失败原文；所以"来源提交"是"那趟范围里最可能的一笔"，不是复现出来的。标注 `留待` 的条目没有从表里能证到的单笔。
- **来源提交**：先找那趟进级的范围 `before..tip`（记录里的 `develop_before` 与 `tip`），再在该范围内按失败机制查 `git log` 的改动文件；同批里改同一机制的提交一并列出。

## 第一次变红与来源（六条）

| 条目 | 第一次红 | 那趟范围 | 那趟里最可能的来源 |
| --- | --- | --- | --- |
| `autodiff.two_loops.fvm/.nvm` | promo 169（红 169–183，184–199 绿） | `5402e5150a14..7a22f1707d8f` | 批 169 的运算符改名系列：`15fa0660c56`（那趟唯一改 `transforms/split*`、`vjp.cml`、`pullback.cpp` 的提交），配 `45c8aac19fd`、`248908d4cd6`、`b5ad46f4b0d` |
| `autodiff.loop_branch.fvm/.nvm` | promo 200（红 200–226，227–260 绿，261 起红） | `ea0c7835408d..624382dfb881` | `4adff03733e`（循环的值 = 各轮状态组成的序列） |
| `transforms.open_shape_loop_round_counts.fvm/.nvm` | promo 200 | `ea0c7835408d..624382dfb881` | `4adff03733e` + `0ac6135ccf6`（`fold` 的读者加 `if len(xs) == 0 then initial else ...->last`），用例同趟改成新读法 `777e9fa09b0` |
| `transforms.transpose_loop_condition_reads_state` | promo 212（212 起连续红） | `d91e8d48addc..dbfda02bbab8` | `9e3904f2e9`（多状态循环每态交一个数组，不再交末态元组） |
| `modules.onnx.ort_library_gradient` | promo 200 | `ea0c7835408d..624382dfb881` | `4adff03733e` + `2f582432da4` / `0ac6135ccf6`（`fold` 的读法进图，见下） |
| `trans.cpp.narrow_argmax` | 旧表 promo 2、3、4、8；19–199 绿；200 起红 | 早期 2–8 之间；现红 200 起 | 早期：`c69a5b322ed` 之前的 `std::cpp` 无 `T..` 拼写（11-26 补上，19 已绿）。现红：`dc58e34b58f`（见下）；200 那一趟的首笔 `留待` |

### two_loops：169 那趟的改名，184 那趟的规则索引

- 批 169 是 `:op/...` → `std:op/...` 的改名系列（上面四笔 + `bbd0a39f56c`）。该趟 `5402e5150a14..7a22f1707d8f` 里只有这几笔碰到反向/变换机制，其中 `15fa0660c56` 改了 `split.cpp`、`split_loop_cut.cpp`、`vjp.cml`、`pullback.cpp`、`reverse_loop.h`；在 7a22f1707d8f 的 `src/stdlib`、`src/kernel`、`src/compile` 里已查不到 `":op/` 之类的旧拼写（改名本身是完整的）。
- 184 那趟只有两笔：`158f8b59437`（规则索引改按运算符 URI 归档：`rule index: file a law under the operators its head names`）与 `223a43b93b9`（读该索引的用例）。两张表之间的红只在 169–183，184 一转绿，指向"169 之后规则索引还按书写 token 归档、改名后的 URI 查不到法"这一机制。
- 200 起（表上 200–244、246–253、255–259、261–319、321–362；245、254、260、320 无记录）是另一个因：`4adff03733e` 让循环的值成为序列，同趟 `b5565fa4b39` 把用例改成"循环值读最后一轮"，`squares` 里第二个循环的读者成了 `if len(rounds_sum) == 0 then 0.0 else rounds_sum->last`；现在的失败是 `split` 的 backward 在 "a branch" 上 `the cut carries no enum for this branch`（`jvp_of_squares__first_with_as_param`）。

### loop_branch：200 起、227 补、261 再红

- 200 起红与 `4adff03733e` 同趟；227 绿对应的补救是 `50db683dfa4`（`gir: a loop that ends in a branch hands the sequence of its states`）与 `ee3afcc5720`（`fix: run a repetition that pulls its space the linear way`），即"以分支收尾的循环交它的状态序列"。
- 261 起再红：`dc58e34b58f`（`fix: deliver a while-only repetition as a stream wherever it stands`）让只有 while 形态的重复处都交流；用例的 `let r = loop s = x while s < 40.0 do (...)` 于是成为流值，`r->last` 落到 `prelude::last`，转置现在报 `TRANSPOSE function=halve skip=call-no-transpose ... callee=prelude::last`（`cause: arm` 的拒绝仍在，但落在 last 读上）。

### transpose_loop_condition_reads_state：212 那趟的多状态交法

- 用例在 212 时还是 `let (s, t, u) = loop s = x, t = 0.0, u = 0.0 while s > 1.0 do (...)`，计划条目要的是 `TRANSPOSE function=halve skip=state ... origin=0 why=this-version-does-not-yet-recompute-the-rounds-of-a-loop-whose-condition-reads-a-state`。
- `9e3904f2e9` 把多状态循环的值改成"每个声明状态一个数组（经 collection slot 读）"，那条 `skip=state` 的拒绝路径不再被这条用例触发；227 时用例改读 `(lv->last)`（`51f5940717f`），现在拒绝落在 `prelude::last` 的 `call-no-transpose`（`skip=signature`）上，所以输出里没有 `skip=state`。

### ort_library_gradient：图里的 `std:struct/*` 读法

- 导出 `gfn = grad(mean(y*y))`；`mean` 的转置法是 `rulesets/transpose.cml` 的 `mean_stated_t`，它的 `extent_product(extents)` 走 `extents->fold`。200 那趟把 `fold` 的读法从"循环直接给末态"改成读循环交出的序列（`2f582432da4`：`(loop ...)->last`；`0ac6135ccf6`：`if len(xs) == 0` 里的 `len`；现在 `fold` 的读者是 `last_or` → `is_empty()`，即今天报的 `prelude.cml:1645:19`）。
- ONNX 降低表里没有 `std:struct/*` 任何一条（`src/stdlib/onnx` 全目录查 `struct/last_arr`、`struct/is_empty_arr`、`struct/len_arr` 均无），所以图的读者一进导出就报 `operator 'std:struct/is_empty_arr' has no ONNX lowering at opset 17 but receives a value that depends on the model input`。拒绝文案本身是旧的（`20a5116cf25` 起就有）；变的是图。
- 这条的"首笔"落在 200 那趟的读法迁移上（`4adff03733e` 让值成为序列，`2f582432da4`/`0ac6135ccf6` 改读者）；单笔不再细分。

### narrow_argmax：2–8 的旧红与 200 起的现红

- 旧表 2、3、4、8 红 `trans.cpp narrow_argmax`（旧格式表只有 plan 与 test，没有证据原文）。`c69a5b322ed`（11-26，`cpp: the C++ type of T.. is the value of its step signature`）给了 `type()` 一个 `TypeCode::Stream` 的拼写；它在 promo 8 的钉 `73aebe80b3` 之后、promo 19 的钉 `6d7d0e422c` 之前，19 起该条已不在红表里（19–199 绿）。
- 现红（200 起）：在主机用探针安装跑 `narrow_argmax.cml std::gir std::nop`，图里有 `N50 [label="LOOP while" ... srcfile=".../array.cml" span="106:12-106:65" value_type="int.. pure"]`——那是 `find_index` 的 while 循环（`array::argmin` 的路径）；`std::cpp` 遇到流类型的值就拒绝（`cpp_types.cpp` 的 `a stream type (a recipe, T..) is a value this pass has no source for`，12-15 的 `f1a15588776` 才**按名**拒绝；200..260 间流值还按步函数拼写，所以当时的拒绝原文不是这一句）。让 while-only 循环处处交流的是 `dc58e34b58f`（261 那趟）。
- 200 那一趟里"哪一笔先把这条 cpp 翻译弄红"：表里只有 `expected exit 0, got exit 1`，200–260 间的拒绝原文取不到，**留待**；候选带与其它几条相同（`4adff03733e` + 读者迁移 `2f582432da4`/`0ac6135ccf6`）。

## 关缓存对照（六条都仍红，输出逐字节一致）

方法（lane-fact-layer 留下的脚本 `/tmp/p798/run.sh`，安装 `/tmp/f741probe/c/install`，源码 `cfbca13254`，基 `afa1470075`，不含 `41dd430e60` 的 788 改动）：直接 ssh 到 `88zjwei`，`CAMEL_HOME=<安装> <安装>/bin/camel --no-cache <case>.cml std::nvm`（narrow 是 `std::cpp std::nop`）；cold = 先删 `$H/stdlib/*/__cmc__` 与 `$H/stdlib/__cmc__` 再跑；warm = 紧接着再跑。三档 stdout/stderr/退出码用 `cmp` 对。

| 条目 | 三档 | 结果 |
| --- | --- | --- |
| `open_shape_loop_round_counts`（fvm/nvm） | `--no-cache` = 冷 = 热 | 逐字节同，仍红（`split` / `jvp_of_prelude::fold` / `a linear half`） |
| `transpose_loop_condition_reads_state` | 同上 | 逐字节同，仍红（`prelude::last` / `call-no-transpose`） |
| `autodiff.loop_branch`（fvm/nvm） | 同上 | 逐字节同，仍红（`cause: arm`） |
| `autodiff.two_loops`（fvm/nvm） | 同上 | 逐字节同，仍红（`no enum for this branch`） |
| `narrow_argmax` | 同上 | 逐字节同，仍红（`std::cpp` 拒流类型） |
| `ort_library_gradient`（本车道补跑；探针程序 `export_library_gradient.cml`） | `--no-cache` = 冷 = 热 | 三档 rc=0、stdout 265 字节、md5 `685af60eac0e81bb88bda7e1c46a08af` 相同、stderr 空；内容 `lang_gradient 3.25` + `export_refused: { kind: ExportUnsupported, message: operator 'std:struct/is_empty_arr' ... prelude.cml:1645:19 }` + `refused`；三档都没写 onnx 文件 |

结论：六条在关缓存、冷缓存与热缓存下读数是同一份；模块缓存不是它们的因。六条的红都在"库/编译图的形状"上（split/transpose 的切法、cpp 的流类型、ONNX 的 `std:struct/*` 降低），与缓存无关。

## 边界

- 没有改任何测试期望或说明（规则 29 无条目）；没有改源码（规则 30 不涉及，无编译记账）。
- 没有重跑整批测试；表读数和关缓存读数是本页的全部依据。本页不主张"修哪一笔"，也不给"按题名开卡"的建议——那是协调者的事。
