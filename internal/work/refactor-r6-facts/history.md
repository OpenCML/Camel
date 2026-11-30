# 重构 R6：事实存储合一

## 2026-11-30T14:07+08:00 决策者：阶段

立项，当前阶段：设计。先出设计页，批过再落码，并确认不撞 CC 车道的文件。

## 2026-11-30T14:39+08:00 决策者：裁定

设计页 `internal/plans/2026-11-30-refactor-r6-facts.cn.md` 批过，六个待定点照子代理的建议定（ReadLog 加 graph()；不在店里的图答没有答案；nodeVersion 由 nodeContentHash 供；足迹缓存跨上下文共享可丢；R6f 删 exportFacts/importFact、task-238 的 facts_export 不做；R6c 等 R5）。截稿前只做 R6a、R6d，改前核对文件近三天是否被 CC 车道在改。

## 2026-11-30T18:13+08:00 决策者：阶段

R6a 已合入 integration 06b816a026（四样旧登记删除、事实在旧版本结束时带过版本并按读记录重验证、instance 读记录补全、标量常量值进节点版本、上游常量变下游重算的端到端用例）。R6d、R6b 截稿后。
