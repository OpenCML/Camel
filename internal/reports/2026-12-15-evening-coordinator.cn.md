# 2026-12-15 晚间协调者报点（北京时间 22:55 落笔；覆盖 10:00 之后的这一段）

上午那一页记到 10:00，本页接在后面记 10:00 到落笔这一刻：三趟晋级与它们的比较结论、合并队列的八次到达、`1454` 那条诊断被读数推翻并改判的方向、P3 两刀的落点、以及 `S1b-2 ④` 中途暴露的一个真缺陷。**页内时刻一律为北京时间**；尖以各段写下的 `ls-remote` 为准，落笔时是 `704b7b6c45c99`。

## 一、位置

```
integration 尖  704b7b6c45c998a6012d0a2457772410373da18b（22:47:18 我的文档批推上去的）
develop         db0d881fda（251 晋级之后未再前进）
```

## 二、三趟晋级：只读 `record.comparison`，不做减法

| 晋级 | 结论（`comparison` 字面值） | 读数规模 |
|---|---|---|
| 249 | `new_reds 0`、`new_crashes 0` | 见当日 record |
| 250 | 同上 | 同上 |
| 251 | `new_reds 0`、`new_crashes 0`、`vanished_reds 1`、`unread_reds 0`、`red_table_rows 220` | `total 8432 / pass 8142 / fail 220 / skip 65 / known 5` |

**记一条口径**（今晚以前踩过）：把两张红表相减得到的数**不是"消失"**——只读了某后端的那一趟，带 `.nvm/.jit/.prl` 后缀的副本会整批进 `unread_reds`，看着像"修好了 79 条"，实际一条都没消失。报"消失/新增"一律引 `comparison` 的字面值，连 `unread_note` 原话一起引。

`251` 落 `develop`：`1a153b79f8 → db0d881fda`。至此今天三趟晋级都干净，**发布闸没有被新崩溃挡住过**。

## 三、合并队列：八次到达

```
1451 ✅ 1a153b79f8 → H′ ✅ ab054b1b60 → 文档 ✅ db0d881fda → 251 发布
→ 文档 ✅ 161a640d0e → J ✅ a3b3255263（builds 1, 207.6 s，生成物提交 e895574122）
→ 文档 ✅ a3d42ef190 → 文档 ✅ f77b20e79f
→ fsh-dev ✅ 924a3aa765（22:44:50，merged 1，builds 0，纯文档）
→ 文档 ✅ 704b7b6c45c99（22:47:18，只有 history 4 行）
→ P3 第一刀+第二刀 一条枝（22:49:58 起，见第五节）
```

`fsh-dev` 那一批的形状值得记：**`tip 形状 = 合并提交`**（合并提交 == `tip`，既没有生成物提交、也没有守卫基线提交），`moved-entries 8280 → 8280`、`ast_hashes` 不动。**"该不动的东西确实没动"就是这类批的正面读数**，不是"没有读数"。它合进来的实质内容是一句规则：**组内的链总是连续排布**——这条规则从此在规格页与代码两侧写着同一句话。

## 四、`1454`：两处 `ok=no` 的诊断被读数钉住，方向改判

第三类（链与链之间的先后）在 `tip a3d42ef190` 上用一份计划量了一遍，**2 处，不是 0**：

```
prelude::range_count  forks=0  → the node 8 (origin 8522) waits for 6 (origin 8518), which the order puts at 10 after it at 9
prelude::range_nth    forks=0  → the node 7 (origin 8603) waits for 6 (origin 8602), which the order puts at 6 after it at 5
__root__              ok=no why=the chains already run in the order the plan has
main / show / even    ok=yes
```

两处都在 **`forks=0`** 的图上。**`forks=0` 还出现"节点排在它等的节点之前"，说明错的不是切法，是链与链之间的先后（串联那一层）**——排的方向定为：先查链序是不是只按链号排、没按链间的边排。

诊断已经落到卡上且写清了根：`regionChainEdge*`（`src/stdlib/std/exec/plan_regions.cpp:491`，它自己的注释）**只收两端同在一个最内层区域里的边** ⇒ **跨链的边从来没被读过**。修法：改完之后把那个 `return false` 转成守卫、并在**同一笔**里重写 `exec_plan.h` 的注释。

## 五、P3：两刀一起进队列，第二刀我零构建核了四点

- **第一刀 `73126592cc`**（4 文件 `+31/−52`）：镜像 dump 在抹掉 `0x…` 地址后**逐字节相同**（`C9EE9257…3ED920`），`feat/para` 两趟都是 `total 116 / pass 63 / fail 0 / skip 53`、状态零变化。
- **第二刀 `b69603d951`**（`fvm: the chain instructions exist and fall through in P = 1`）：`FORK/JOINCHAIN/ENDCHAIN` 三个枚举**追加在 `LEN` 之后**、`static_assert` 钉住 `LEN+1/+2/+3`；分派表 59/60/61 三个处理器**只 `NEXT()`**；`emitForkPoints` 是编译策略上的一个字段，只有并行调度器的宿主镜像把它置真。读数：镜像 336 行逐行相同（抹地址后同串）、`feat/para` 快层 65 条状态不变。

**我在批之前零构建核了四点**，因为"加枚举值"最容易动到别人：① 老指令编号一个没动；② 老编号上的处理器没被换；③ **`opCounts_` 按 `pc` 索引、不按 opcode** ⇒ 枚举多三个值不会撑破任何按 opcode 开的数组；④ 新增 89 行里引号内 `std:` 命中 0（守卫该仍 133）。

## 六、`S1b-2 ④`：删掉对象前置头，暴露一个真缺陷

`ObjectHeader` 在 `src/` 已是 **0 处**（`payloadOf`/`headerOf`/`objUsed`/`sizesFromHeaders` 也 0），Debug 编得过（944 目标、754.3 s、exit 0），`feat/probe/refleak` 基线 `32 / 7 / 1 / 24`，唯一红是**计划自己写明的已知红**。

**缺陷**：删头之后**零载荷块长只有 8 字节**（`alignOf`），而 free-list 合块要装得下 `sizeof(FreeBlock)` = 16 ⇒ **8/8 条 probe abort**（`free_list.h:678`）。处置是给 free-list **自己一层**下限（`max(totalFor(p), 2*sizeof(slot_t))`，一处供分配、两个释放、两条走法共用，加三条 `static_assert`），**`totalFor` 一个字不改**——"值载荷的占位"与"空块要装得下 free-list 的结"是两层约束。

## 七、我自己这一段的错

1. **`moved-entries` 预判错过一次**：派 J 那批时写"该不动"，实读 `8279 → 8280: 1 added`。账记在派批的人头上。
2. **`ast_hashes` 记错过一次**：我先写成"重录了一行"，座位交回证明生成步跑了、内容 diff 0 行；已在本事项历史里明写"我先前那句写错了"。
3. **同一个文件两个写者**：`internal/backlog.md` 上我与一条车道同时动手，改成只让车道给行、我落笔。
4. **派工里的 `compile: N of M` 报错一次**：P3 第一刀的 4 文件 diff 我写成 `0 of M`，真值是 `4 of 4`（`src/**` 的 `.cpp/.h` 是构建输入）。
5. **批 2 起跑后停在第二行**（`queue taken … by layer-includes`），没有 `exit=` 行、真批进程 0 条 ⇒ **被终止**。按"有没有 exit 行"这条判别式它不算失败也不算拒，是没跑；已要座位换日志名重起，并核起法是否能活过一次工具调用。

## 八、落笔时在飞

`1454` 的两处排法、`S1b-2 ④` 收口（还差注入可红、release 构建、`camel --version`/`inspect --ops` 各一条真跑、11 份 `feat/mm`）、`each` 与 `map` 的 `EACH`、`libcamel` 的 S2、`.cmc` 回读、周一的瘦身。**P3 的 (b) 冻着**——`1454` 落地之前不在 `compile.cpp` 里写"链连续"的断言。