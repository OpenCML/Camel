
## 2026-12-23T17:16+08:00 关卡 C-1216-458（1c3a4615b0）：slow 外提次数对上（5 条慢层归因）；合 1c3a4615b0

## 2026-12-23T17:17+08:00 关卡 C-1216-478（d03dc7d144）：do atomic 一轮做完再停；四引擎用例；三名底上红归 C-463；105z 落 a891a4851e

## 2026-12-23T17:17+08:00 关卡 C-1216-470（0e56d1db7f）：局部模板按声明节点定身份（checker/GIR/manifest 同算一键）；探针 11 通过；合 0c5a0598b4

## 2026-12-23T18:33+08:00 关卡 C-1216-489（3b169d6711）：d72098f132 已落 105ad 3b169d6711；新尖 20× 全 PASS（RUN1 20261223_180021_40868_cmam、RUN2–20 共 20 次，0 red；standalone 20/20；C-478 532 ms）；changed 435 例 9 红同 333 new=0；修 wakeThread 一处（exchange(0,seq_cst)+notify_one）。压力旧代码未复现、gdb 修前复现如实记。

## 2026-12-23T18:53+08:00 不做 C-1216-473：已修并合入：222df23356 exec: let hosted workers borrow the initiator's run（merge 98fa749a07，07:19）；不另开卡
