# 两条读数：`fusion_group.profile.none` 与 `rename_identity`（本树上都还红）

**性质**：只读读数（构建机两次 run，`Jobs 1`），未改任何文件；临时计划已删。

## 1. `fusion_group.profile.none`：**本树还红**，红在"报告的记录值"这一行

- **plan**：`test/plans/feat/modules/fusion_group.plan.toml:237`，`tool = "python"`、`args = ["${case}", "none", "--camel", "${camel}"]`、
  `expect_exit = 0`、`expect_stdout_contains = ["fusion group profile: PASS"]`、`expect_output_not_contains = ["FAIL"]`。
- **实得（探针原文）**：
  ```
  [FAIL] lane.fusion_none                              421.75 ms
  [INFO] expected exit 0, got exit 1
  [INFO] stdout does not contain 'fusion group profile: PASS'
  [INFO] output contains 'FAIL'
  [stdout] ok: exit code 0 (got 0)
  [stdout] FAIL: the report is the recorded report, byte for byte apart from the measured numbers
  [stdout] ok: the JSON has no fusion group
  ```
- **判类**：**记录红**（记录的报告与本次报告不一致）——同一份输出里 `ok: exit code 0`、`ok: the JSON has no fusion group` 都过，
  唯一失败的是**"报告 vs 记录"**那一条断言；不是真缺陷（程序行为的两项都 ok）、不是量具（421 ms，无余量提示）。
- **在 develop 上也成立吗**：**未量**。
- **会不会自己消失**：**要等某笔合入**——`lane-enter-shape` 已重录过这一条，但**那笔不在本树上**（本树仍红）。

## 2. `rename_identity`：两条都红，红在 `identity.mjs:44` —— **但 `:44` 不是消息，是 throw 行**

- **plan**：`test/plans/feat/modules/rename_identity.plan.toml`（`[defaults] verify_script_path = "../../../cases/modules/rename/identity.mjs"`），
  两条：`:20` `rename.env_graph_identity`、`:26` `rename.process_graph_identity`。
- **实得**：两条都 `[FAIL] … 70.40 ms / 68.13 ms`、`[INFO] verification exited 1`、`[INFO] verification output: …/test/cases/modules/rename/identity.mjs:44`。
- **判类**：**记录红（记录的 digest 过期）**。理由：两条同时失败、失败点同为同一个 helper，而
  `identity.mjs:43-45` 是
  ```js
  const assert = (condition, message) => {
      if (!condition) throw new Error(message)
  }
  ```
  ⇒ **`:44` 是 `throw` 行，消息文本由调用处的 `assert(cond, msg)` 传入**；红的内容是 `CASES.{env,process}.expected` 的**摘要比对**没中。
- **在 develop 上也成立吗**：**未量**。
- **会不会自己消失**：**不会**——要么重录 digest，要么产品改了图结构。

### 顺带：上一轮挂在合并位的那件"`message` 原文"其实问错了位置

你原本要"`identity.mjs:44` 的 `message` 文本是否一字不差"。**`:44` 是 throw 行，没有消息字面量**；
要比对的是**调用处**传给 `assert` 的第 2 个实参。**下一层取证**（若要把这条从"记录红"钉死到具体差在哪）：
取 `verification output` 的**完整**几行（现在只截到了文件路径），那里才是 message 正文——
即"env: the graph's digest …"之类的句子。**本页不猜它的正文。**