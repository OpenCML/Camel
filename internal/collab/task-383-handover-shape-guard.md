# task-383 交接：收集循环的梯度导出被拒，谁该接管 append

接手方要点：树 `lane/onnx-run` @ `8f9d665643`，工作树干净（探针与借来的 `pullback.cpp` 都已还原）。

## 观测对象（A 程序）
`D:\Projects\Camel-scratch\t383-shapeA-real.cml`（树外）。命令行：

```
camel <A>.cml std::macro 'onnx::export_model out="<tmp>/t207_a.onnx"' std::nop
```

前置：需要 `616f65b436`（`argNameAt hasNames_`），否则更早崩在 `func.cpp` 的 invariant 上。
跑探针时用 `git cherry-pick -n 616f65b436` 借入、跑完 `git restore --staged --worktree src/stdlib/autodiff/pullback.cpp` 还原。

## 读数（原文，均来自 `build_exit=0` 的同一次构建+运行）
```
[t383] at=4 before-emit scans=8
[t383] at=1 entry scans=8 carried=2
error[RuntimeDiag::TranslationRefused]: Translation pass 'onnx::export_model' refused the graph:
  operator ':struct/append_arr' has no ONNX lowering at opset 17 but receives a value that depends on
  the model input  --> t383-shapeA-real.cml:18:21   (acc->append<l>, ...)
run_exit = 1
```
分量表（整数读数，未解引用）：
```
[t383s] count=11 slots_n=11 slots= 0 1 2 3 4 5 6 7 8 9 10
[t383s] with_n=11 with= 48 50 51 105 45 105 48 47 51 107 100
[t383s] comps_n=11: 48 50 51 105 45 105 48 47 51 107 100
```
⇒ 槽唯一、11 个引用全有效；`105`/`48`/`51` 各出现两次是同一节点被两个分量使用，合法。

## 已排除的两种改法
1. **恒等/直通 lowering**：给 `:struct/append_arr` 一条直通降级可以消掉拒绝，但它丢掉收集语义
   （scan 输出会变成"最后一轮的值"而不是"逐轮收集"）⇒ 改语义凑绿，红线。
2. **"分量表有非法槽"**：整数读数否掉了（见上）；先前那次 `0xC0000005` 是探针在非 Oper 节点上
   调 `normInputsOf`/`withInputsOf`（A6 的崩因），不是产品崩溃。

## 下一步该看哪一行
`src/stdlib/onnx/exporter.cpp`
- `stateIsTheCollection`（约 2615-2649）：入口条件 `body->oper == Append || AppendOwned`，
  且 `norm.front() == loop.bodyStateParam(j)`、`with.front() == components[loop.stateCount() + c]`。
  它的注释写明"the Loop does not carry it: the scan output is its value" —— 即**识别出来之后，
  append 不该被普通降级，而应被 collection 路径消费掉**。
- `evalLoopNode`（约 2701-2975）：`fromScan` 只从 states 里认领（`scans=8` 但有 3 个 state ⇒
  最多认领 3 路，实测认领 1 路）。8 路 scan 输出里**没有 state 认领的那几路由谁产出**，是待答问题：
  它们在 `components[states+c]` 里各有自己的引用（见上表），要判定这些引用"本应由 collection 路径接管"
  还是"本就该留在 body 求值"。
- 拒绝发生在 `body(...)` 求值内部（`at=1` 打了、`at=2` 没打），所以**先看 body 求值如何对待
  `components[j]` 那个 append 节点**，再谈 lowering。

## 判法建议（未下结论）
若 `components[j]`（j < states）是 append 且被 `stateIsTheCollection` 认领 ⇒ 该 append 不进降级；
若未被认领（8 路里的多数）⇒ 要么认领条件太窄（`start.shape == [0]` 只认空数组初值），
要么那些路本就该留在 body ⇒ 需要一条"可判定的读数"把两者分开。

## 时间盒内的状态
判法尚未落定即到点；本卡只交读数、排除项与下一行，不改代码。

> **核于 `ddb4fb24db`（2026-11-29，只读）：判法已落定并已落地** —— `src/stdlib/onnx/exporter.cpp:2762-2772` 按 `stateIsTheCollection` 认领，`:2773-2783` 让被认领的 state 不进 carried 列表，注释原文：「such a state is not carried, and the scan output is the value it has after the loop」。⇒ 这页"判法尚未落定"今天不成立。