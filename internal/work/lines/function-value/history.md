
## 2026-12-23T17:17+08:00 关卡 C-1216-480（970237e36a）：模块缓存载入四条判据（次序无关摘要/单元段字节/显式起始号/无嵌套）各有用例；合 970237e36a

## 2026-12-24T01:12+08:00 关卡 C-1216-508（3084d16294）：C-508：unit_body_load operatorsFromBody 空表含义分开；落 1223-3

## 2026-12-24T01:22+08:00 关卡 C-1216-504（d296cd4913）：C-504：graph_space::library_gradients_do_not_pile_up 期望 <400→<=700（放宽，D-1223-146；300 轮固定 557 版本/62 程序）；命名 slow PASS 3.48s；直跑 rounds=300 total=1725 programs 62/62 versions 557/557；100/300/1000 皆 62/557 固定；holder final entry=1/277 provisional=0/0 held=58/237 external=95/900；未归属 1 = CSE transpose ruleset module-root（225 graphs，堆标记，holder 报告口径缺口）非泄漏，provisional __root__ 终局清零；counter-proof 1379 红已撤；落 1224-1 d296cd4913

## 2026-12-24T05:18+08:00 S2 已落地核实、线序更新（S3/S4 亦已落；S5 进行中）
lane-nvm-residual 只读核 `0c681053f4`：§6.2 S2 判据逐条成立（`GraphId *refs_`/`span<const GraphId> refs` 0；`refs_` 已是 `GCGraph**`、`refs()` 返图值；规则/读/事务三处 `program->graph(` 0、`Handle` 建时解析存 `publishedGraph()`；`graph.h` 26 处 `GraphId` 全属编译/诊断/契约/身份名；`envtable` 的 `1b.rebind_direct_call` 原样绿 + `1c.value_rewrite_two_graphs` 在，340 表无 `tools.envtable` 红）——**S2 已于 12-23 17:11 落**（`19e281349e`，两笔 `6e6eb7bcd4`+`6ec6a889bc`；340 尖 `147ca17055` 已含），`line.toml next` 曾陈旧。顺手核：S3 已落（`envTableOfGraph`/`rebindCommittedEnvTables` 0；`tableForGraph`/`tableForEntry` 为过渡名、S6 归零）；S4 已落（`markHeldPrograms`/`holdsTarget_`/`rootEscapedConstantFunctions`/`takeGraphHold` 0）。**S5 进行中**：1224-8 落 `lane/C-1216-198-s5-function-base`（`fa4bc13dbe`，落 `ad53593185`）；现尖余 `function->program()` 34 处（16 文件）、`adoptProgram` 16、`producedHold_` 2、`collectGivenProgram` 3、`rebindProgramFunctionValues` 8。`line.toml next` 改为 S5 续。残留：`graph.h:28-29` 头注释仍写 refs “by GraphId”（说明债务，小笔改）；设计页 §6.2 的“现在”段为 S2 落地前描述，docs 侧待更新。
