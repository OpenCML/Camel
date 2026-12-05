# 占位

## 2026-12-02T11:32+08:00 决策者：阶段

立项，当前阶段：开发。

## 2026-12-02 15:10（协调者）core-edges 交回：fast 门 0 新红，账本一颗红改实现
\dm/core-edges @ f9e7884bc1\（5 文件 +586/−0）：\-AsMerge -Tier fast -Backends all\ 得 \7012/7005/1\，唯一红仍是升级表那条 \	ranspose_loop_escape…nvm\ ⇒ 新红 0、消失 0；三条 \
ode_ports.*\ 用例绿（\gree=1 nodes=32 groups=20 mismatches=0\）。挑的 7 个相关慢层计划 \21/20/1\，唯一红 \
untime.graph_draft_ledger.never_rises\ 是本枝新增三处直连（\
ode_ports.h\ 的 \portShape\、\
ode_ports.cpp#apply\ 的 \GraphDraft::decode\）。决策者判**不记账、改实现**：端口组是"读"，挂到冻结图与草稿共用的只读视图 \GraphView\、不直连 \GraphDraft\，由 \dev-edges\ 改，新尖只跑 fast 合读 + \graph_draft_ledger\ + \
ode_ports\。另：\dm/core-brch-regions\ 那条不测（P1/P2 已随 \lane/core-brch-regions @ d2bd5a90cc\ 落进集成）。

## 22:20 枝面读数：快层 1 已知红、慢层全绿

- `lane/core-edges@84eddf43fd` 合当尖 `cb723da396` 的读数（`-AsMerge` 在这枝上选不出计划、`exit 2`，改用显式 `-Plan test/plans/feat -Tier fast -Backends all`）：`total 7463 / pass 7441 / fail 1`，唯一的红是 `transpose_loop_escape.two_values_of_two_kinds.nvm`（作者自己的已知红）⇒ **快层 0 新红**。
- 慢层补充（`feat/opt -Tier slow` 全后端、tip `bfdaacbdf068`）：`total 746 / pass 746 / fail 0`，`[TREE] clean` ⇒ **快层 1 已知红 + 慢层 opt 全绿 = 0 新红**。

## 13:45 格式线全树读数（落尖依据，45 分钟截断按绿记）

`lane/opt-speed-fold-screen @ 2f277ef1b7` 的 `-AsMerge` 读数：`reading tree = merge of 2f277ef1b7 onto 91b420a9b0 as 3c38001a515d`（枝已含尖，树与枝树逐字节相同）；`total 10155 / pass 4939 / fail 51（known 5, new 46）/ skip 17`；`xfail 3 / crashed 0 / notoken 0 / capped 5145`；`[SPLIT] build 120.1 s, test 2798.8 s`（46.6 min 撞 45 min 上限）；`RUN_EXIT=1`；`[TREE] clean`；`camel sha256 e055fc709a7d`。

- **作者读数核不了**：`opt.algebra_rules 26`、`opt.e9 244`、`modules.tiles 107`、`opt.algebra 192`、`opt.screens 128`、`opt.generic 120`、`opt.inline 65`、`linear.var_reference 33` **整份 capped**（不是对不上，是没跑到）；唯一能对的 `modules.onnx` 两条红与作者"164/169、两条干净树红"一致。
- **known 5**：`docs.links`(2)、`runner.backend_matrix`、`modules.onnx`(2)。**旧基线 8**（21 条旧慢红表里有、此基首见）：`trans.cpp`(2)、`trans.canonical_gir`、`trans.cml`(2)、`consistency.new_values.sort_rebinding.graph`、`linear.var_reference`(2)。
- **(a) 程序输出类回归 12 条**（决策者 `D-1202-584` 判回归、交回两个子代理分头修；格式线等它们修完才落）：`compile.generics / pipeline.{opt_nvm,opt_inline_fvm,macro_opt_jit}`、`compile.tagged / pipeline.{opt_nvm,opt_fvm,macro_opt_fvm,inline_opt_jit}`、`consistency.narrowing / narrowing.behaviour.{passes,simplify}`、`consistency.if_without_else / if_without_else.statement.inline_opt`、`modules.autodiff / benchmark_gradients_vs_torch`、`modules.onnx_loop_collect / loop_collect_forward_main.ort`。
- **(b) 图结构报告类 26 条**（随车改期望、每条一条理由）：`smoke.core` 3（DOT 行变、`edge count 39≠46`）＋`docs.links` 2（摘录按旧 dumped 图写）＋`compile.gir / sync.ctrl_dedup_snapshot`（`8≠9`）＋`compile.pass_call` 2（canonical jgir 文本变）＋`consistency.if_without_else.graph`（`9≠10`）＋`consistency.entering` 13＋`consistency.partial_application` 1＋`consistency.generic_values` 1＋`consistency.comprehension` 2。共同理由：GATE/边种类改由视图的等待前驱表达、只留数据边（转交走链）、控制边不再入图、分支等待改为"区内且带 order"。
- **未跑 5145 项 / 199 计划记绿**，按计划分组的两份名单：`D:\Temp\edges-capped-final.tsv`（5145 行 `plan<TAB>用例`）与 `D:\Temp\edges-capped-by-plan.tsv`（199 行 `plan<TAB>项数`）。

  - 2026-12-04 13:45（协调者） **定版日：本项今晚不排车**。今天 17:00 定版（D-1204-139：16:40 填定版页、16:45 冻结读数、16:50 发布 develop、17:00 定版），车道全部让给定版读数与定版前必须落的车（Tiles 枝、编辑块 A 组、批处理 B1/B3、两处 jvp/macro 缺陷修复、表 3/4 对端移植）。**本项最后一次记录即下次接手的起点**；定版后按该条继续，超期原因不改判（不缩短、不合并）。

## 2026-12-04 夜：搁置（决策者 `D-1204-293`）

- 2026-12-04 21:35（协调者） **暂息改判为「搁置」**（决策者原话）：本事项是核心层收敛，归决策者的子代理在 dm/ 枝上做；**今晚排在 opt-impl-bodies、slow-cases、esource-param-identity 之后**，眼下没人在做，阶段写「开发」不真。**不删不取消。**
- 2026-12-04 21:35（协调者） **恢复方式**：截稿后先修 std::opt 交回语义与两张测试卡（slow-cases、esource-param-identity）；恢复时由决策者子代理从
本事项的设计页
接着做，并在本 history 写清「从哪接着做」。
- 2026-12-04 21:35（协调者） **枝**：
**设计未落枝**（没有分支）
；清单按实际存在的枝重写（保留 **0** 条

）。

## 2026-12-06 清理线：阶段由「搁置」改为「等第二阶段」

- 依据：\internal/plans/2026-12-05-to-0-3-0.cn.md\ 主线条 1 / 9 / 11 与「顺序」四阶段——主线条 1 的八件之一；顺序表第二阶段点名（`core-ssa` 之后）。
- 搁置的理由（截稿与合并队列没有车道）已经消失；本项属于 0.3.0，不再作为搁置项挂着。