# JIT 字节码到机器码翻译注解

本文档以 `fib.cml` 在 `std::cxx::inline std::fvm::jit_asm` / `std::cxx::inline std::fvm::linked_bytecode` / `std::cxx::inline std::fvm::jit_rmir` 下的输出为参照，说明**字节码经 MIR（V* 虚拟寄存器）→ 寄存器分配 → 编码**生成 x64 机器码的流程。适用于理解 backend、MIR 层与调试汇编。

---

## 1. 约定与前置知识

### 1.1 标准槽模型

- 每个 **slot** 为一字（8 字节），`slot_t = uint64_t`。
- 布尔、32 位整数、64 位整数、双精度、对象指针均占**一槽**，JIT 对所有槽的访问均为 **64 位**（`mov r64, [rdi+disp]` 或 `movsd xmm0, [rdi+disp]`）。
- 动态区基址由 **rdi** 传入；槽索引 `idx` 对应字节偏移 `disp = idx * 8`，即 `[rdi + idx*8]`。

### 1.2 字节码布局（简要）

- **Header**（8 字节）：`opcode`、`opsize`（以 8 字节为单位）、`result`、`fastop[0]`、`fastop[1]`。
- **变长指令**（BRCH、JOIN、FUNC、OPER 等）：紧跟 header 为 `operands[]`，`nargs() = operands[0..normCnt-1]`，`wargs() = operands[normCnt..normCnt+withCnt-1]`，其中 `normCnt = fastop[0]`，`withCnt = fastop[1]`。
- **data_idx_t**：正数 = 动态区 slot 索引；负数 = 静态区索引的相反数（访问时用 `staticBase[-idx]`）。

### 1.3 调用约定（Win64 / SysV）

- **入口**：Win64 下 **rcx** = `slot_t* slots`，**rdx** = `void* ctx`；SysV 下 **rdi** = slots，**rsi** = ctx。
- **Prologue**（Win64）：将参数复制到 **rdi** / **rsi**，便于与 SysV 一致：`mov rdi, rcx`；`mov rsi, rdx`。
- **之后**：所有槽访问均为 `[rdi + disp]`，disp 为 8 的倍数。
- **ABI 注意**：`rdi`、`rsi` 均为 **caller-saved**；`call` 只会压返回地址，**不会**自动保存/恢复任何寄存器。OPER/CAST 一类字节码走 `CallHelper`（`MirOp::CallHelper`，helper 的签名见 `trampoline.h#jitHelperOper` 的 `slot_t helper(slot_t *slots, void *ctx, size_t pc)`）；helper 会覆盖 rdi，故编码器在调用前后 `push rdi`/`pop rdi` 保存 slot 基址（`x64_encoder.h#Encoder::pushRdi`）。自尾调用不发 `call`，见 2.1。详见 [07_jit_architecture.md](../07_jit_architecture.md) 2.1.1。

### 1.4 寄存器用途（JIT 内）

- **rax**：通用临时、算术结果、返回值、`CallHelper` 的目标地址（`mov rax, <helper>; call rax`）。
- **rbx**：临时（如静态区地址、JOIN 的 wargs[0]）。
- **rcx**：参数/临时；JOIN 时存 wargs[1]，再与 rbx 做 cmove。
- **rdi**：frame 基址（slots）。
- **rsi**：ctx。
- **r8–r11**：regalloc 可用；FUNC/OPER 调用时用于传参（如 r8d=pc，r9=graph）。

### 1.5 编译流水线（MIR + V* + 寄存器分配）

当前 x64 JIT 的流程为：

1. **字节码 → MIR**：`X64Backend::compileBytecode` 中按 opcode 生成 **MIR 指令**（见 `jit/mir/mir.h`）。除控制流与 ABI 外，算术/比较/加载存储均使用 **V* 虚拟寄存器**（如 `VLoadFromFrame`、`VAdd`、`VSub`、`VCmpSetLE`、`VXmmSub`、`VXmm32Add` 等），操作数由 `nextVReg` 分配 v0, v1, …。
2. **MIR 优化**：对 MIR buffer 做 `optimizeMirBuffer`（如 Win64 下删除 prologue 后冗余的 mov rcx,rdi / mov rdx,rsi）。
3. **pcToOffset**：按 MIR 序列计算每条指令编码长度，得到 pc → 机器码偏移。
4. **寄存器分配**：`linearScanVReg` 对 MIR 中的 V* 指令做 def/use 收集（`collectVRegDefUse`），线性扫描得到 **vreg → preg**（0–7 对应 rax..r11）；溢出时写回 slot。
5. **编码**：`encodeMirBuffer` 根据 vregAlloc 将每条 MIR 编码为 x64 字节（如 `VAdd` → mov rax, left; add rax, right; mov dst, rax，其中 left/right/dst 为 preg）。

因此，下文「按字节码逐条翻译」中的**汇编片段**是**编码阶段**在给定 preg 分配下产生的等价输出；同一字节码在不同分配下可能对应不同寄存器，但语义一致。

---

## 2. 按字节码逐条翻译

以下顺序与 `std::cxx::inline std::fvm::linked_bytecode` 中 fib 相关图的字节码一致；汇编片段取自 `std::cxx::inline std::fvm::jit_asm` 的典型输出（偏移以十六进制给出）。

---

### 2.1 TAIL (尾调用)

**字节码示例**：`[ 0] TAIL (3) [ 1] | [ 0,  4] | () -> 4 | main<FRl>`

- **语义**：尾调用，不返回；调用的图入口写入 `fastop[1]`（此处为 main 的 pc 4）。
- **机器码要点**：**自尾调用不是一次调用**——把实参槽写回形参槽，然后跳到入口，不发 `call`、不开新帧（`x64_backend.cpp#X64Backend::compileBytecodeWith`，注释原文 "rewrite the parameter slots and jump to the entry, on every ABI: no call instruction, no new frame"）；结构上就是 2.4 的实参搬运，末尾以跳到目标入口收尾。尾调用**别的图**时这一段交给驱动：`emitExitToDriver(pc, JitExitKind::Tail)`，由驱动换帧（同一函数里的 `viaDriver` 分支）。

**对应 MIR/编码（形状，非某个偏移的快照）**：

```
<实参槽写回形参槽>            ; 同 2.4 的自调用搬运
jmp <目标入口>                ; 自尾调用：不压返回地址、不开帧
```

**说明**：编码器对自尾调用只搬槽并跳转，对跨图尾调用交给驱动；编译出的代码里没有指向 `trampoline` 的 `call`（`x64_backend.cpp#X64Backend::compileBytecodeWith`，`trampolineFunc/Tail/Oper/Cast` 在 `trampoline.cpp` 里仍有定义，见 [07_jit_architecture.md](../07_jit_architecture.md) 第 8 节）。

---

### 2.2 RETN (返回)

**字节码**：`RETN (1) [ 0] | [ 1,  0]` 或 `RETN (1) [ 0] | [ 4,  0]`

- **语义**：从 `fastop[0]` 槽读取返回值，放入 rax 并 **ret**。
- **MIR**：`VLoadFromFrame`(v, disp) 或 `VLoadFromMemAt`(v, addr)；`VRet`(v)。编码时 v 对应 preg，若为 rax 则无需 mov，否则 `mov rax, preg` 后 ret。

**示例（从动态区返回）**：

```asm
[23]  mov rax, [rdi+8]   ; result 在 slot 1 → disp=8（或 mov rax, rX 若 v 分配在 rX）
[24]  ret
```

（静态区时 MIR 为 VLoadFromMemAt，编码为 `mov rbx, imm64; mov rax, [rbx]; ret`。）

---

### 2.3 OPER (算子调用)

**字节码**：如 `OPER (3) [ 1] | [ 1,  1] | (-2) <-1> | :str/format`

- **语义**：调用内置算子；norm 参数由 operands 指定，result 写入 `bc.result` 槽。
- **机器码**：`emitCallHelper(pc, helperOper)`（`x64_backend.cpp#X64Backend::compileBytecodeWith`；`helperOper` = `jitHelperOper`，`trampoline.cpp#jitHelperOper`）——下标读/写、`int→float`、`sqrt` 各有自己的 helper（`trampoline.h#jitHelperIndexRead` 一类，同一函数按字节码选一个）。`MirOp::CallHelper` 在 Win64 上编码为 `mov rcx, rdi; mov rdx, rsi; mov r8d, pc; mov rax, <helper>; call rax`，返回后把 **rax** 写回 `[rdi + result_disp]`（`mir_encode.cpp#encodeMirBuffer`）；helper 从 `slots[0]` 取当前 `Frame*`（`trampoline.h#jitHelperOper`），不接受 `r9=graph`。

**对应汇编（形状；`mov rax` 的常量是 helper 地址）**：

```asm
mov rcx, rdi
mov rdx, rsi
mov r8d, <pc>           ; 当前 pc
mov rax, 0x...          ; jitHelperOper
call rax
mov [rdi+disp], rax     ; result 槽
```

---

### 2.4 FUNC (普通函数调用)

**字节码**：`FUNC (4) [ 4] | [ 1, 26] | (-1) -> 26 | fib<FN1lRl>`

- **语义**：以当前 slots/ctx 调用目标图（如 fib）；norm 参数在 operands 中，返回值写入 `result` 槽；`fastop[1]` 在链接后为目标图入口 pc（如 26）。
- **机器码**：实参全是标量、且被调图不是本图、且它的 `exitBehavior` 不是 `FaultsBecomeErrors` 时，编码器发 `emitCallHelper(pc, helperDirectCall)`（`x64_backend.cpp#X64Backend::compileBytecodeWith`；`helperDirectCall` = `jitHelperDirectCall`，`trampoline.cpp#jitHelperDirectCall`），并在返回后 `test rax, rax` / `jne` 跳过出口；其余情形交给驱动：`emitExitToDriver(pc, JitExitKind::Call)`，由驱动换帧调用（`x64_backend.cpp#X64Backend::compileBytecodeWith`）。frameless 代码里的调用（被调图即本图，`collectRuntimeConstructs`）编码成原生命令帧：callee 的帧开在机器栈上、直接进入函数体（`x64_backend.cpp#X64Backend::compileBytecodeWith`）。

**对应汇编（形状；`mov rax` 的常量是 helper 地址）**：

```asm
mov rcx, rdi
mov rdx, rsi
mov r8d, <pc>           ; 当前 pc
mov rax, 0x...          ; jitHelperDirectCall
call rax
mov [rdi+disp], rax     ; result 槽
```

---

### 2.5 DSUB (双精度减)

**字节码**：`DSUB (1) [ 6] | [ 5,  3]`

- **语义**：`result = fastop[0] - fastop[1]`（双精度），每槽 8 字节。
- **MIR**：`VLoadFromFrame`/`VLoadFromMemAt` 将左右操作数装入 v0, v1；`VXmmSub`(vr, v0, v1)；`VStoreToFrame`(dr, vr)。编码时 vreg 已分配 preg，左/右/结果在 GPR 中存 double 位模式：`movq xmm0, left_preg`；`subsd xmm0, right_preg`；`movq result_preg, xmm0`。

**对应汇编（等价）**：

```asm
[dd]  movq xmm0, rX          ; 左操作数 v0 → preg rX
[e2]  movq xmm1, rY          ; 右操作数 v1 → preg rY
     subsd xmm0, xmm1
[e7]  movq rZ, xmm0          ; 结果 vr → preg rZ，再 vstore 写回 [rdi+48]
```

---

### 2.6 LLE (64 位小于等于，结果为 0/1)

**字节码**：`LLE (1) [ 2] | [ 1, -1]`

- **语义**：`result = (left <= right) ? 1 : 0`，left/right 来自 slot 或静态区；用于 fib 中 `n <= 1` 判断。
- **MIR**：左右加载到 v0, v1（`VLoadFromFrame` / `VLoadFromMemAt`）；`VCmpSetLE`(vr, v0, v1)；`VStoreToFrame`(dr, vr)。编码：左→rax，`cmp rax, right_preg`，`setle al`，`movzx rax, al`，结果写回 dst preg 再 store。

**对应汇编（等价）**：

```asm
[13c] mov rax, [rdi+8]   ; 或 mov rax, rX（左 v0 的 preg）
[140] cmp rax, rY        ; 右 v1 的 preg（或 frame/静态区）
[143] setle al
[147] movzx rax, al
[14b] mov [rdi+16], rax  ; 或 mov rZ, rax 再 mov [rdi+16], rZ
```

---

### 2.7 BRCH (条件分支，简单 if-else)

**字节码**：`BRCH (2) [ 3] | [ 1,  0] | (2) <>`

- **语义**：`withCnt()==0` 表示 bool 分支；读 `nargs()[0]`（条件槽），若为 true 跳 then，否则跳 else；并将分支索引 0/1 写入 `result` 槽（供 JOIN 使用）。
- **MIR**：`VLoadFromFrame`(vCond, dc)；`VLoadImm32`(vZero, 0)、`VLoadImm32`(vOne, 1)；`VCopy`(vRes, vZero)；`VTest`(vCond)；`VCmovnz`(vRes, vOne)；`VStoreToFrame`(dr, vRes)；`JzRel32`(elsePc)；`JmpRel32`(thenPc)。

**对应汇编**：

```asm
[14f] mov rax, [rdi+16]   ; 条件槽（或 vCond 的 preg）
[152] test rax, rax
[158] jz .+7
[15d] jmp .+91
[161] ...
```

---

### 2.8 JUMP (无条件跳转)

**字节码**：`JUMP (1) [ 0] | [41,  0]`

- **语义**：`fastop[0]` 为链接后的目标 pc（如 41 = JOIN 所在位置）。
- **机器码**：**jmp rel32**，rel32 由第一遍计算的 `pcToOffset` 得到。

```asm
[15d] jmp .+91   ; 跳到 JOIN 对应机器码
```

---

### 2.9 LSUB (64 位整数减)

**字节码**：`LSUB (1) [ 5] | [ 1, -2]`

- **语义**：`result = fastop[0] - fastop[1]`；右操作数可为静态区（如 -2）。
- **MIR**：`VLoadFromFrame`/`VLoadFromMemAt`(v0, v1)；`VSub`(vr, v0, v1)；`VStoreToFrame`(dr, vr)。编码：mov rax, left；sub rax, right；mov dst, rax（left/right/dst 为 preg）。

**对应汇编（等价）**：

```asm
[161] mov rax, [rdi+8]       ; 或 mov rax, rX（左 v0）
[16b] sub rax, rY            ; 或 mov rbx, addr; sub rax, [rbx]（右 v1 在静态区）
[172] mov [rdi+40], rax      ; 或 mov rZ, rax 再 store
```

---

### 2.10 LADD (64 位整数加)

**字节码**：`LADD (1) [ 9] | [ 6,  8]`

- **语义**：`result = fastop[0] + fastop[1]`（如 fib(n-1) + fib(n-2)）。
- **MIR**：左右加载到 v0, v1；`VAdd`(vr, v0, v1)；`VStoreToFrame`(dr, vr)。编码：mov rax, left；add rax, right；mov dst, rax。

**对应汇编（等价）**：

```asm
[1c3] mov rax, rX         ; 左 v0 的 preg
[1c7] add rax, rY         ; 右 v1 的 preg
       mov rZ, rax        ; 结果 vr，再 vstore [rdi+72], rZ
```

（LADD 结果在 slot 9，供后续 JOIN 的 wargs[1] 使用。）

---

### 2.11 JOIN (两路合并，if-else 选值)

**字节码**：`JOIN (2) [ 4] | [ 1,  2] | (3) <1, 9>`

- **语义**：`nargs()[0]` = 分支索引槽（0 或 1）；`wargs() = (1, 9)` 为两路的值槽；`result = wargs[branchIndex]`。即 `result = (branchIndex==0) ? slot1 : slot9`。
- **机器码**：  
  - 将 **wargs[0]**（slot 1）装入 **rbx**，**wargs[1]**（slot 9）装入 **rcx**（当 regalloc 将某路分到 rax 时，为避免 rax 被前一步占用，强制从 slot 再加载）。  
  - 将 **nargs[0]**（slot 3）装入 **rax**；**test rax, rax**；**cmove rcx, rbx**（若 rax==0 则 rcx=rbx）；**mov rax, rcx**；写回 result 槽。

**对应汇编**：

```asm
[1cb] mov rax, [rdi+8]    ; wargs[0] = slot 1 → rax
[1ce] mov rbx, rax        ; rbx = 分支 0 的值
[1d2] mov rax, [rdi+72]   ; wargs[1] = slot 9 → rax（disp=9*8）
[1d5] mov rcx, rax        ; rcx = 分支 1 的值
[1d9] mov rax, [rdi+24]   ; 分支索引 slot 3 → rax
[1dc] test rax, rax
[1e0] cmove rcx, rbx      ; 若 index==0 则 rcx=rbx
[1e3] mov rax, rcx        ; 选中值 → rax
[1e7] mov [rdi+32], rax   ; result 写入 slot 4
[1eb] mov rax, [rdi+32]
[1ec] ret
```

---

## 3. fib 图整体流程（与汇编对应）

以 **fib<FN1lRl>** 为例，字节码与机器码对应关系概括如下：

| 字节码索引 | Opcode | 作用           | 汇编要点 |
|------------|--------|----------------|----------|
| 26         | LLE    | n<=1 → slot2   | mov/cmp/setle/movzx，写 slot2 |
| 27         | BRCH   | 按 slot2 分支  | test rax,rax; jz/jmp 到 then/else |
| 29         | JUMP   | then→JOIN      | jmp 到 JOIN |
| 30         | LSUB   | n-1→slot5      | rax=[slot1]; sub [静态]; 写 slot5 |
| 31         | FUNC   | fib(slot5)→slot6 | frameless 时原生命令帧与直接进入（`x64_backend.cpp#X64Backend::compileBytecodeWith`）；标量跨图时 `CallHelper(jitHelperDirectCall)`；否则交驱动。两条路都是 `mov [slot6],rax` |
| 35         | LSUB   | n-2→slot7      | 同上，写 slot7 |
| 36         | FUNC   | fib(slot7)→slot8 | call; mov [slot8],rax |
| 40         | LADD   | slot6+slot8→slot9 | mov rax,[48]; add [64]; (slot9 供 JOIN 读) |
| 41         | JOIN   | slot3? slot1 : slot9 → slot4 | rbx=slot1, rcx=slot9, test slot3, cmove, 写 slot4 |
| 43         | RETN   | slot4 → 返回   | mov rax,[rdi+32]; ret |

---

## 4. MIR V* 指令一览（与字节码对应）

| 字节码类型 | MIR V* 指令 |
|------------|-------------|
| LADD/LSUB/LMUL/LDIV | VLoadFromFrame / VLoadFromMemAt → VAdd / VSub / VMul / VIdiv → VStoreToFrame |
| LLE/LLT/LGT/LEQ/LNE/LGE | 同上 → VCmpSetLE / VCmpSetL / VCmpSetG / VCmpSetE / VCmpSetNE / VCmpSetGE → VStoreToFrame |
| DADD/DSUB/DMUL/DDIV | 同上（8 字节 double）→ VXmmAdd / VXmmSub / VXmmMul / VXmmDiv → VStoreToFrame |
| DLT/DGT/DEQ/DNE/DLE/DGE | 同上 → VXmmCmpSetB/A/E/NZ/BE/AE → VStoreToFrame |
| IADD/ISUB/IMUL/IDIV | 同上（低 32 位）→ VAdd32 / VSub32 / VMul32 / VIdiv32 → VStoreToFrame |
| ILT/IGT/IEQ/INE/ILE/IGE | 同上 → VCmpSetL32/…/NE32 → VStoreToFrame |
| FADD/FSUB/FMUL/FDIV | VXmm32LoadFromFrame / VXmm32LoadFromMemAt → VXmm32Add/Sub/Mul/Div → VXmm32StoreToFrame |
| FLT/FGT/FEQ/FNE/FLE/FGE | 同上 → VXmm32CmpSetB/A/E/NZ/BE/AE → VStoreToFrame（结果 0/1） |
| RETN | VLoadFromFrame / VLoadFromMemAt → VRet |
| BRCH | VLoadFromFrame, VLoadImm32(0/1), VCopy, VTest, VCmovnz, VStoreToFrame, JzRel32, JmpRel32 |
| JOIN | VLoadFromFrame（两路值 + 分支索引）→ VCopy, VTest, VCmovnz → VStoreToFrame |
| IMOD/LMOD | 不映射到 V* 指令：整个字节码由 helper（`jitHelperBytecode`）执行，`collectRuntimeConstructs` 因此把含 `%` 的图按 framed 代码编译 |

寄存器分配（`linearScanVReg`）对所有 V* 指令的 vreg 做 def/use 分析，得到 vreg→preg（0–7）；编码时用 preg 生成 mov/add/cmp/setcc 等。

---

## 5. 参考命令与文件

- 查看链接后字节码：  
  `camel <path>/fib.cml std::cxx::inline std::fvm::linked_bytecode`
- 查看 JIT MIR（带 pc/槽注释）：  
  `camel <path>/fib.cml std::cxx::inline std::fvm::jit_rmir`
- 查看 JIT 汇编：  
  `camel <path>/fib.cml std::cxx::inline std::fvm::jit_asm`
- 实现位置：  
  - 字节码→MIR：`x64_backend.cpp` 中 `compileBytecode` 的 `switch (bc.opcode)`，`mir_builder.h`。  
  - MIR 优化：`mir_optimize.cpp`。  
  - 寄存器分配：`regalloc.cpp`（`collectVRegDefUse`、`linearScanVReg`）。  
  - MIR→机器码：`mir_encode.cpp`，编码细节在 `x64_encoder.h`。

本文档与上述命令输出一致；若后端或字节码格式有变更，以源码与最新 asm/rmir/lbc 输出为准。
