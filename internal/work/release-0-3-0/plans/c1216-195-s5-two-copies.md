# S5b 两份变一份：生成侧 → 内核侧逐函数清单

口径：生成侧 = `src/stdlib/std/cpp/include/camel/standalone`（S5b 迁移文件 `format.h`、`half.h`、`complex.h`、`core.h`、`entry.h`、`num.h`，旧树 `a0fc754e9f^`）；内核侧 = 今天生成程序包含的 `camel/rt`、`camel/utils`、`camel/core/rtdata`、`camel/builtin/include/camel/rt.h`、`camel/builtin/operators`。

只列旧生成侧（上述迁移文件）有定义、今天内核侧仍有同名定义的函数。行数 = 定义首行（含模板/签名）到闭括号的物理行数；重载保留为多个位置。

- 旧生成侧迁移文件名：98 个；与今天内核侧同名：86 个。
- **生成侧已删、内核侧留：78 个名字。**
- **两侧仍有同名定义：8 个名字（见第二节，均为重载扩展或同名不同物）。**
- 其余 12 个旧名 today 内核侧无同名定义，仍留在生成侧：`appendArrayUnder`、`appendShapedText`、`debugPrint`、`debugPrintFormatted`、`formatted`、`joined`、`parseFloat`、`parseInt`、`printFormatted`、`println`、`printlnFormatted`、`toText`。
- 旧生成侧文件分布（按被删名字的旧定义计数）：complex.h=14, core.h=13, entry.h=13, format.h=10, half.h=9, num.h=42

## 1. 生成侧已删、内核侧留（一份）

| 函数 | 生成侧旧（a0fc754e9f^）位置:行数 | 生成侧今 | 内核侧今位置:行数 | 旧内核侧同名（若有） | 去留 |
|---|---|---|---|---|---|
| `complexAbs` | `complex.h:126-128` (3)<br>`complex.h:129-131` (3) | 已删 | `complex.h:124-126` (3)<br>`complex.h:127-129` (3) | — | 生成侧删；内核侧留 |
| `complexDiv` | `complex.h:48-50` (3) | 已删 | `complex.h:45-47` (3) | — | 生成侧删；内核侧留 |
| `complexFromComplex` | `complex.h:113-116` (4) | 已删 | `complex.h:111-114` (4) | — | 生成侧删；内核侧留 |
| `complexFromReal` | `complex.h:108-110` (3) | 已删 | `complex.h:106-108` (3) | — | 生成侧删；内核侧留 |
| `complexImag` | `complex.h:121-121` (1)<br>`complex.h:122-122` (1) | 已删 | `complex.h:119-119` (1)<br>`complex.h:120-120` (1) | — | 生成侧删；内核侧留 |
| `complexReal` | `complex.h:119-119` (1)<br>`complex.h:120-120` (1) | 已删 | `complex.h:117-117` (1)<br>`complex.h:118-118` (1) | — | 生成侧删；内核侧留 |
| `integerPower` | `complex.h:55-74` (20) | 已删 | `complex.h:52-72` (21) | `ops.cpp:157-177` (21) | 生成侧删；内核侧留 |
| `pow` | `complex.h:80-88` (9)<br>`complex.h:89-97` (9)<br>`complex.h:100-102` (3)<br>`complex.h:103-105` (3)<br>`num.h:138-140` (3)<br>`num.h:141-141` (1)<br>`num.h:142-144` (3)<br>`num.h:145-147` (3)<br>`num.h:150-152` (3) | 已删 | `complex.h:78-86` (9)<br>`complex.h:87-95` (9)<br>`complex.h:98-100` (3)<br>`complex.h:101-103` (3)<br>`num.h:112-114` (3)<br>`num.h:115-115` (1)<br>`num.h:116-118` (3)<br>`num.h:119-121` (3)<br>`num.h:124-126` (3) | — | 生成侧删；内核侧留 |
| `exit` | `core.h:152-152` (1) | 已删 | `core.h:157-157` (1) | — | 生成侧删；内核侧留 |
| `fail` | `core.h:169-171` (3) | 已删 | `core.h:174-176` (3) | `collection_tree.cpp:241-247` (7) | 生成侧删；内核侧留 |
| `fault` | `core.h:120-144` (25) | 已删 | `core.h:120-149` (30) | — | 生成侧删；内核侧留 |
| `kind` | `core.h:110-110` (1) | 已删 | `base.h:138-138` (1)<br>`foreign.h:102-102` (1)<br>`core.h:110-110` (1) | `base.h:138-138` (1)<br>`foreign.h:102-102` (1) | 生成侧删；内核侧留 |
| `location` | `core.h:112-112` (1) | 已删 | `core.h:112-112` (1)<br>`assert.h:32-32` (1) | `assert.h:32-32` (1) | 生成侧删；内核侧留 |
| `message` | `core.h:111-111` (1) | 已删 | `core.h:111-111` (1) | — | 生成侧删；内核侧留 |
| `report` | `core.h:109-109` (1) | 已删 | `core.h:109-109` (1)<br>`memperf.h:20-20` (1)<br>`memperf.h:70-70` (1) | `memperf.h:20-20` (1)<br>`memperf.h:70-70` (1) | 生成侧删；内核侧留 |
| `run` | `core.h:231-272` (42) | 已删 | `core.h:236-277` (42)<br>`big_stack_thread.h:133-138` (6) | `big_stack_thread.h:133-138` (6) | 生成侧删；内核侧留 |
| `stackBytesFor` | `core.h:211-216` (6) | 已删 | `core.h:216-221` (6) | — | 生成侧删；内核侧留 |
| `texts_` | `core.h:106-106` (1) | 已删 | `core.h:106-106` (1) | — | 生成侧删；内核侧留 |
| `withValues` | `core.h:77-92` (16) | 已删 | `core.h:77-92` (16) | — | 生成侧删；内核侧留 |
| `write` | `core.h:199-199` (1) | 已删 | `core.h:204-204` (1) | — | 生成侧删；内核侧留 |
| `writeErr` | `core.h:203-203` (1) | 已删 | `core.h:208-208` (1) | — | 生成侧删；内核侧留 |
| `bind` | `entry.h:272-355` (84) | 已删 | `entry.h:270-353` (84) | — | 生成侧删；内核侧留 |
| `boolean` | `entry.h:142-142` (1) | 已删 | `entry.h:140-140` (1) | — | 生成侧删；内核侧留 |
| `c128` | `entry.h:141-141` (1) | 已删 | `entry.h:139-139` (1) | — | 生成侧删；内核侧留 |
| `c64` | `entry.h:140-140` (1) | 已删 | `entry.h:138-138` (1) | — | 生成侧删；内核侧留 |
| `given_` | `entry.h:86-133` (48) | 已删 | `entry.h:85-131` (47) | — | 生成侧删；内核侧留 |
| `integer` | `entry.h:136-136` (1) | 已删 | `entry.h:134-134` (1) | — | 生成侧删；内核侧留 |
| `integer32` | `entry.h:137-137` (1) | 已删 | `entry.h:135-135` (1) | — | 生成侧删；内核侧留 |
| `number` | `entry.h:138-138` (1) | 已删 | `entry.h:136-136` (1) | — | 生成侧删；内核侧留 |
| `number32` | `entry.h:139-139` (1) | 已删 | `entry.h:137-137` (1) | — | 生成侧删；内核侧留 |
| `readComplex` | `entry.h:211-234` (24) | 已删 | `entry.h:209-232` (24) | — | 生成侧删；内核侧留 |
| `readInteger` | `entry.h:172-182` (11) | 已删 | `entry.h:170-180` (11) | — | 生成侧删；内核侧留 |
| `readNumber` | `entry.h:191-204` (14) | 已删 | `entry.h:189-202` (14) | — | 生成侧删；内核侧留 |
| `refusal` | `entry.h:239-270` (32) | 已删 | `entry.h:237-268` (32) | — | 生成侧删；内核侧留 |
| `formatComplex` | `format.h:573-598` (26) | 已删 | `format.h:388-413` (26) | — | 生成侧删；内核侧留 |
| `formatFloat` | `format.h:426-482` (57) | 已删 | `format.h:241-297` (57) | — | 生成侧删；内核侧留 |
| `formatInteger` | `format.h:365-412` (48) | 已删 | `format.h:180-227` (48) | — | 生成侧删；内核侧留 |
| `formatOne` | `format.h:600-637` (38) | 已删 | `format.h:415-452` (38) | — | 生成侧删；内核侧留 |
| `formatText` | `format.h:484-505` (22) | 已删 | `format.h:299-320` (22) | — | 生成侧删；内核侧留 |
| `numeric` | `format.h:351-363` (13) | 已删 | `format.h:166-178` (13) | — | 生成侧删；内核侧留 |
| `padded` | `format.h:324-346` (23) | 已删 | `format.h:139-161` (23) | — | 生成侧删；内核侧留 |
| `parseSpec` | `format.h:516-567` (52) | 已删 | `format.h:331-382` (52) | — | 生成侧删；内核侧留 |
| `shortestFloat` | `format.h:416-424` (9) | 已删 | `format.h:231-239` (9) | — | 生成侧删；内核侧留 |
| `vformat` | `format.h:691-751` (61) | 已删 | `format.h:455-515` (61) | — | 生成侧删；内核侧留 |
| `bits` | `half.h:170-171` (2) | 已删 | `half.h:162-163` (2)<br>`half.h:207-208` (2) | `half.h:162-163` (2)<br>`half.h:207-208` (2) | 生成侧删；内核侧留 |
| `fromBits` | `half.h:173-177` (5) | 已删 | `half.h:165-169` (5)<br>`half.h:210-214` (5) | `half.h:165-169` (5)<br>`half.h:210-214` (5) | 生成侧删；内核侧留 |
| `halfAbs` | `half.h:259-261` (3) | 已删 | `half.h:55-57` (3) | — | 生成侧删；内核侧留 |
| `halfCompareOf` | `half.h:234-245` (12) | 已删 | `half.h:30-40` (11) | — | 生成侧删；内核侧留 |
| `halfMax` | `half.h:253-255` (3) | 已删 | `half.h:48-50` (3) | — | 生成侧删；内核侧留 |
| `halfMin` | `half.h:248-250` (3) | 已删 | `half.h:43-45` (3) | — | 生成侧删；内核侧留 |
| `halfOverflows` | `half.h:204-209` (6) | 已删 | `half.h:299-304` (6) | `half.h:299-304` (6) | 生成侧删；内核侧留 |
| `halfText` | `half.h:216-224` (9) | 已删 | `half.h:322-330` (9)<br>`number_text.h:610-644` (35) | `half.h:322-330` (9)<br>`number_text.h:610-644` (35) | 生成侧删；内核侧留 |
| `toFloat` | `half.h:178-178` (1) | 已删 | `half.h:170-170` (1)<br>`half.h:215-215` (1) | `half.h:170-170` (1)<br>`half.h:215-215` (1) | 生成侧删；内核侧留 |
| `absOf` | `num.h:108-108` (1)<br>`num.h:109-111` (3) | 已删 | `num.h:86-86` (1)<br>`num.h:87-89` (3) | — | 生成侧删；内核侧留 |
| `add` | `num.h:94-94` (1)<br>`num.h:98-98` (1) | 已删 | `num.h:72-72` (1)<br>`num.h:76-76` (1) | `collection_ops.cpp:346-348` (3) | 生成侧删；内核侧留 |
| `div` | `num.h:115-115` (1)<br>`num.h:116-118` (3)<br>`num.h:121-121` (1)<br>`num.h:122-122` (1)<br>`num.h:125-127` (3) | 已删 | `num.h:93-93` (1)<br>`num.h:94-96` (3)<br>`num.h:99-99` (1)<br>`num.h:100-100` (1)<br>`num.h:103-103` (1) | — | 生成侧删；内核侧留 |
| `divide` | `num.h:73-78` (6)<br>`num.h:82-82` (1) | 已删 | `num.h:51-56` (6)<br>`num.h:60-60` (1) | — | 生成侧删；内核侧留 |
| `floatFromText` | `num.h:292-303` (12) | 已删 | `num.h:262-273` (12) | — | 生成侧删；内核侧留 |
| `halfFromText` | `num.h:316-337` (22) | 已删 | `num.h:286-304` (19) | — | 生成侧删；内核侧留 |
| `ieeeMax` | `num.h:170-178` (9) | 已删 | `num.h:144-152` (9) | — | 生成侧删；内核侧留 |
| `ieeeMin` | `num.h:159-167` (9) | 已删 | `num.h:133-141` (9) | — | 生成侧删；内核侧留 |
| `intMax` | `num.h:189-191` (3) | 已删 | `num.h:161-161` (1) | — | 生成侧删；内核侧留 |
| `intMin` | `num.h:185-187` (3) | 已删 | `num.h:159-159` (1) | — | 生成侧删；内核侧留 |
| `intShl` | `num.h:210-217` (8) | 已删 | `num.h:180-187` (8) | — | 生成侧删；内核侧留 |
| `intShr` | `num.h:219-225` (7) | 已删 | `num.h:189-195` (7) | — | 生成侧删；内核侧留 |
| `integerFromText` | `num.h:278-289` (12) | 已删 | `num.h:248-259` (12) | — | 生成侧删；内核侧留 |
| `mod` | `num.h:130-132` (3)<br>`num.h:133-135` (3) | 已删 | `num.h:106-106` (1)<br>`num.h:107-109` (3) | — | 生成侧删；内核侧留 |
| `mul` | `num.h:96-96` (1)<br>`num.h:100-100` (1) | 已删 | `num.h:74-74` (1)<br>`num.h:78-78` (1) | — | 生成侧删；内核侧留 |
| `narrow` | `num.h:241-248` (8) | 已删 | `num.h:211-218` (8) | — | 生成侧删；内核侧留 |
| `neg` | `num.h:97-97` (1)<br>`num.h:101-101` (1) | 已删 | `num.h:75-75` (1)<br>`num.h:79-79` (1) | — | 生成侧删；内核侧留 |
| `rangeText` | `num.h:231-235` (5) | 已删 | `num.h:201-205` (5) | — | 生成侧删；内核侧留 |
| `remainder` | `num.h:84-89` (6) | 已删 | `num.h:62-67` (6)<br>`int_div.h:48-50` (3) | `int_div.h:27-29` (3) | 生成侧删；内核侧留 |
| `sub` | `num.h:95-95` (1)<br>`num.h:99-99` (1) | 已删 | `num.h:73-73` (1)<br>`num.h:77-77` (1) | — | 生成侧删；内核侧留 |
| `truncate` | `num.h:252-263` (12)<br>`num.h:268-271` (4) | 已删 | `num.h:222-233` (12)<br>`num.h:238-241` (4) | — | 生成侧删；内核侧留 |
| `wrapAdd` | `num.h:52-55` (4) | 已删 | `int_div.h:15-18` (4) | — | 生成侧删；内核侧留 |
| `wrapMul` | `num.h:62-65` (4) | 已删 | `int_div.h:23-26` (4) | — | 生成侧删；内核侧留 |
| `wrapNeg` | `num.h:67-70` (4) | 已删 | `int_div.h:27-30` (4) | — | 生成侧删；内核侧留 |
| `wrapSub` | `num.h:57-60` (4) | 已删 | `int_div.h:19-22` (4) | — | 生成侧删；内核侧留 |

## 2. 两侧仍有同名定义（扩展/同名不同物，不是同一份实现）

| 函数 | 生成侧旧 | 生成侧今 | 内核侧今 | 去留/说明 |
|---|---|---|---|---|
| `call` | `bridge.h:191-236` (46)<br>`core.h:189-194` (6) | `bridge.h:193-238` (46) | `core.h:194-199` (6) | 生成侧留；内核侧留。生成侧 `standalone/bridge.h` 的桥接调用与内核 `rt/core.h` 的深度调用，同名不同物。 |
| `appendText` | `complex.h:39-41` (3)<br>`complex.h:42-44` (3)<br>`foreign.h:71-71` (1)<br>`format.h:66-74` (9)<br>`format.h:78-82` (5)<br>`format.h:84-84` (1)<br>`format.h:85-85` (1)<br>`format.h:86-86` (1)<br>`format.h:90-90` (1)<br>`format.h:125-137` (13)<br>`format.h:150-167` (18)<br>`format.h:170-176` (7)<br>`format.h:179-188` (10)<br>`format.h:191-199` (9)<br>`format.h:205-205` (1) | `foreign.h:75-75` (1)<br>`format.h:35-35` (1)<br>`format.h:36-36` (1)<br>`format.h:70-82` (13)<br>`format.h:95-112` (18)<br>`format.h:115-121` (7)<br>`format.h:124-133` (10)<br>`format.h:136-144` (9)<br>`format.h:150-150` (1) | `complex.h:36-38` (3)<br>`complex.h:39-41` (3)<br>`format.h:47-55` (9)<br>`format.h:59-63` (5)<br>`format.h:65-65` (1)<br>`format.h:68-70` (3) | 生成侧留；内核侧留。生成侧保留堆值重载；标量/半精度/复数重载在内核 `rt/format.h`、`rt/complex.h`。同名但按类型分工，不是重复实现。 |
| `text` | `entry.h:143-143` (1)<br>`fn.h:134-134` (1)<br>`foreign.h:60-60` (1) | `fn.h:136-136` (1)<br>`foreign.h:64-64` (1) | `entry.h:141-141` (1)<br>`log_format.h:240-240` (1) | 生成侧留；内核侧留。生成侧是 `Fn`/`Foreign` 的成员；内核是入口参数表的成员，同名不同物。 |
| `codePoints` | `format.h:316-322` (7)<br>`text.h:32-42` (11) | `text.h:36-46` (11) | `format.h:131-137` (7) | 生成侧留；内核侧留。生成侧 `standalone/text.h` 返回码点数组；内核 `rt/format.h` 数码点数，同名不同物。 |
| `format` | `format.h:765-767` (3) | `format.h:279-281` (3) | `complex_format.h:93-98` (6)<br>`float_format.h:72-79` (8)<br>`text_format.h:77-96` (20) | 生成侧留；内核侧留。生成侧保留堆值格式化入口；内核 `builtin/operators/*_format.h` 是 fmt formatter 的 `format` 成员，同名不同物。 |
| `formatArg` | `format.h:275-275` (1)<br>`format.h:276-276` (1)<br>`format.h:277-277` (1)<br>`format.h:278-278` (1)<br>`format.h:282-286` (5)<br>`format.h:287-289` (3)<br>`format.h:290-292` (3)<br>`format.h:293-297` (5)<br>`format.h:677-688` (12) | `format.h:246-257` (12) | `format.h:88-88` (1)<br>`format.h:89-89` (1)<br>`format.h:90-90` (1)<br>`format.h:91-91` (1)<br>`format.h:95-99` (5)<br>`format.h:100-102` (3)<br>`format.h:103-105` (3)<br>`format.h:106-112` (7) | 生成侧留；内核侧留。生成侧只保留数组重载；标量/半精度/复数重载在内核 `rt/format.h`。同名但按类型分工，不是重复实现。 |
| `parseNumber` | `format.h:507-514` (8)<br>`num.h:343-364` (22) | `parse.h:29-51` (23) | `tagged.cpp:130-149` (20)<br>`format.h:322-329` (8)<br>`token.h:228-346` (119) | 生成侧留；内核侧留。生成侧 `standalone/parse.h` 解析文本；内核 `rt/format.h` 与词法/标记代码按位置解析，同名不同物。 |
| `print` | `format.h:244-246` (3)<br>`format.h:247-247` (1) | `format.h:188-190` (3)<br>`format.h:191-191` (1) | `array.h:215-232` (18)<br>`complex.h:84-91` (8)<br>`string.h:185-187` (3)<br>`struct.h:366-393` (28)<br>`tuple.h:390-419` (30) | 生成侧留；内核侧留。生成侧保留 `print/println` 入口；内核各文件是打印/格式化辅助，同名不同物。 |

## 3. 改名合并（旧生成侧名字 / 旧内核侧名字 → 今天内核侧名字）

| 合并后 | 生成侧旧 | 内核侧旧 | 生成侧今 | 内核侧今 | 去留 |
|---|---|---|---|---|---|
| `wrapAdd` | `num.h:52-55` (4) | `wrappedAdd`：`ops.cpp:42-45` (4) | 已删 | `int_div.h:15-18` (4) | 生成侧删；内核侧留 |
| `wrapSub` | `num.h:57-60` (4) | `wrappedSub`：`ops.cpp:47-50` (4) | 已删 | `int_div.h:19-22` (4) | 生成侧删；内核侧留 |
| `wrapMul` | `num.h:62-65` (4) | `wrappedMul`：`ops.cpp:52-55` (4) | 已删 | `int_div.h:23-26` (4) | 生成侧删；内核侧留 |
| `wrapNeg` | `num.h:67-70` (4) | `wrappedNeg`：`ops.cpp:57-60` (4) | 已删 | `int_div.h:27-30` (4) | 生成侧删；内核侧留 |
| `integerPower` | `complex.h:55-74` (20) | `ops.cpp:157-177` (21) | 已删 | `complex.h:52-72` (21) | 生成侧删；内核侧留 |

## 4. 方法

脚本：`s5-two-copies-inventory.py`（本文件同目录），只用标准库；`git show a0fc754e9f^:<path>` 取旧树，工作树取今天。函数定义为启发式扫描：剥注释/字符串/预处理行，找 `名字(` 的平衡参数表，其后允许 `const/noexcept/->/requires` 等并走到 `{...}` 体；排除调用、成员访问、`operator`、控制关键字。旧内核侧同名扫描只包含 ops/rtdata/utils 的对应目录，避免同名类方法混入；改名合并在第 3 节单列（`wrappedAdd` 等旧内核名与 `wrapAdd` 等旧生成名合并为 `utils::wrap*`）。

重跑：`python s5-two-copies-inventory.py --repo <worktree> --out <file.md> --json <file.json>`
