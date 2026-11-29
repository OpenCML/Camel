# `trans.cpp` 两条 × `opt.effects_kept` 一条：**判性质，不修**

**只读诊断**（跑在 `42f7605f82` 的宿主上，探针在进程外跑同一批命令，跑完即删）。三件活各一句结论：**#4 与 #5 都是"产物真的变了"，不是"表该重记"；#9 根本不是语料变了，是 `camel` 被信号杀掉。**

## #4 `every_expect_program_links_no_runtime`：**内容红**

```
  links the runtime and is not in the baseline: test/cases/trans/cpp/fn_result_dropped.cml
FAIL: the programs that link the runtime are not the ones the baseline names (1 extra, 0 gone)
```
同一次 run 里，这个 case 自身就演了原因：
```
  FAIL: std::cpp did not write a program
  (fn_result_dropped)test/cases/trans/cpp/fn_result_dropped.cml:14:9: [Error]: The result of '*' is not used, and '*' changes nothing: it returns a new value; use the result ('let ys = ...')
```
- **产出点**：诊断 `semantic.UnusedPureResult`（`src/kernel/diagnostics/registry.tsv:137`，文案在 `src/kernel/core/error/diagnostics/messages/semantic.cpp:492`）。
- **触发处**：`test/cases/trans/cpp/fn_result_dropped.cml:14`（`x * 10`）——该文件由 `ee550f53dc`（2026-11-28「main: the entry declares no value…」）加入，其**头注释写明这是"值在 void 函数类型处被丢弃"的故意形状**（设计原则 3.9）。
- **判**：**不是表该重记**。`bridged.txt` 记的仍是那 1 个"链接运行期"的程序，`expect.txt` 的 165 条没变；多出来的第 5 个是**翻译失败后被算进 `extra`**。所以"表 vs 产物"这一问的答案是**产物**：一个新诊断把一个故意丢值的 lambda 判成了错。**未修**（按派工：内容红只写读数）。

## #5 `every_fault_program_says_what_fvm_says`：**内容红**

```
fault programs: 52   compiler: /home/zjwei/camel-work/bin/clang++
    48   92.3%  same
     2    3.8%  differs
     2    3.8%  not translated
test/cases/compile/chain/fault_call_first.cml: differs: exit fvm 0, cpp 0; line 2: fvm '50', cpp '<end>'
test/cases/compile/chain/fault_call_second.cml: differs: exit fvm 0, cpp 0; line 2: fvm '50', cpp '<end>'
  differs and is not in the baseline: test/cases/compile/chain/fault_call_first.cml
  differs and is not in the baseline: test/cases/compile/chain/fault_call_second.cml
FAIL: the faults that differ are not the ones the baseline names (2 extra, 0 gone)
```
- **`fault_words.txt` 的设计是"空表"**（文件头写明：48/50 逐字相同、2 条未翻译、**0 条不同**；表只记"该不同而不同的"）。所以 `2 extra` = **两条老 case 现在真的不同了**，不是表过期。
- **两条 case 都很老**：最近改动 `eb20efab7b`（2026-11-23「notation: the corpus writes a return type after …」）；**同一条 case 在 fvm 与 cpp 上的第二行输出不同（`'50'` vs `<end>`）** ⇒ cpp 侧少了那次输出。
- **候选产出点（未 bisect，按改动时刻列）**：`7cdbdcbae9`（11-27「cpp standalone: a fault's report goes to standard error」）、`402be4b390`（11-28「main: a declared return type is the ask to write the value」）。
- **判**：**内容红，未修**；要定到哪一笔需要 bisect（本轮未做）。

## #9 `opt.effects_kept/pass_written.inventory.nvm`：**不是语料变了，是进程被杀**

脚本单跑（`node test/cases/opt/pass_written/check.mjs`）**stdout 空**、`rc: 1`，异常原文：
```
Error: camel /home/zjwei/camel-work/stdlib-reds/test/cases/opt/defun/stream_pull.cml std::opt std::jgir std::nop exited null:
```
- **`exited null`** 是 `spawnSync` **没拿到退出码**（被信号终止），且 `run.stderr` **为空**；抛出点在 `test/cases/opt/pass_written/check.mjs:117`（`histogram`），调用链 `:136 → :141`。
- 因此**连一个 `[FAMILY]` 头都没打出来**——按判据，"连头都没有" ⇒ **脚本没跑到打印处**，要查的是它前面退在哪一步：**退在 `test/cases/opt/defun/stream_pull.cml` 的这一次 `camel` 调用上**。
- **判**：**内容红（进程被杀）**，与"`[FAMILY] :enum/*` 表该重记"无关；`check.mjs:58` 的表当前**没有被证伪**——证伪它需要先让这条 case 跑通。

## 未做 / 边界

- **没有**重生成任何 baseline（`bridged.txt`、`fault_words.txt` 一字未动）：两问的答案都是"产物变了"。
- **没有**碰 `trans.cpp/agree_with_fvm`（#3，归另一张卡）。
- 逐名 A/B 未另跑：本枝只有这一页（无代码、无计划改动），`feat/trans` 与 `feat/opt` 的条目集合与父提交相同。
- `[FAIL]` 首句只取到断言原文与差分行；`-FetchFile` 取不到已清掉的 run 目录，故用探针在进程内重取（本次全部这样取）。