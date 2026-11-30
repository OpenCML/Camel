# `edit` 块的声明不是函数类型时：提交照常发生，块的值读出来是外来内存的一串整数

读数在 `5d7cb984c0`（当尖），二进制 `out/latest/build-info.json` 戳的就是这个 sha，`out/latest/bin/camel`
的 mtime `2026-12-01T04:44:59+08:00`。

**2026-12-01 补记：这个洞已经堵上了。** 下面记的是洞开口时的读数。堵它的是
`lane/editview-block-type`（一笔）：原判据 `tt::as_ptr<FunctionType>` 在 release 下是 `static_cast`、
对任何类型都非空；改成 `is_instance_of<FunctionType> || containsTypeVar` 之后，`edit` 块位置写的类型
不是函数类型就**在编译期拒**，报 `SemanticDiag::EditBlockTypeNotAFunction`（`0x000224`）并带上期望类型与位置；
`rc=1`、`stdout` 0 字节、四个后端（`.nvm/.fvm/.jit/.prl`）首行诊断相同，新用例
`test/cases/probe/editview/block_type_not_a_function.cml` 钉住。**下面第 1 节那段程序现在编不过**，
读数只作为"洞曾经存在"的记录。
这条是给决策者的**记账**，不是用例：**不钉期望**。理由在第 3 节，一句话是"每次都不一样，钉哪个数都是把缺陷写成标准"。

## 1. 程序原文（最小化）

```cml
func declares_a_plain_value(f: (x: int) => int) => int! {
    return edit d = f { 42 }
}

func inc(x: int) => int {
    return x + 1
}

func main() => int! {
    let g = declares_a_plain_value(inc)
    return g
}
```

要点只有一处：`edit` 块写的位置类型是 **`int!`**，不是任何函数类型；块体是常量 `42`。

这段来自 `test/cases/probe/editview/sec2_log.cml` 一族的负例备料（原稿把返回声明换成 `int!`、别的不动），
当初的意图是撞 `RuntimeDiag::DeclaredSignatureMismatch`。当尖上那条诊断**另有程序在钉、而且是绿的**
（`test/cases/probe/editview/declared_signature_mismatch.cml`，`68b4a5601e` 起，`probe.editview` 计划 PASS）；
这一页说的是它**没有**覆盖的那个形状。

## 2. 五次运行原文

`std::nvm`，五次连跑，同一个二进制、同一个文件：

```
run1  rc=0  stdout=[129480974660160]   stderr 0 字节
run2  rc=0  stdout=[135327461143104]   stderr 0 字节
run3  rc=0  stdout=[134301393875520]   stderr 0 字节
run4  rc=0  stdout=[138842585690688]   stderr 0 字节
run5  rc=0  stdout=[131823269048896]   stderr 0 字节
```

`std::run` 两次作对照，形状相同：

```
run1  rc=0  stdout=[129133055046208]   stderr 0 字节
run2  rc=0  stdout=[130510592406080]   stderr 0 字节
```

七次、七个数，全在 `1.29×10^14 … 1.39×10^14` 这个量级（即 64 位的地址形状），没有一次是 `42`；
`rc` 全是 0，`stderr` 一个字节都没有 —— **没有诊断，也没有拒绝**。

## 3. 为什么它不是可钉的期望

一条用例的 `expect_*` 得是"每次跑都一样的观测"。这里能写出来的只有两种，两种都是把缺陷写成标准：

- `expect_stdout_exact = "<某个数>"`：那个数下一次就不出现，等于钉了七次读数里的一次运行，红绿随机器状态；
- `expect_stdout_matches = "^\d+$"`：把"读出一串看起来像整数的外来内存"写成**应当发生**的行为 ——
  这比不加用例更坏，因为它会给后来的人一个"这是设计"的印象。

它也不是"期望没想好"：**块体是 `42`**，而这个程序读回来的不是 `42`；读数不稳定本身就是证据 ——
稳定地读出 `42`（或稳定地被拒），才是能钉的东西。

## 4. 已证实与未证实

**已证实（本页读数）**

1. `edit` 块声明为 `int!`（不是函数类型）时，**提交照常发生**：`rc=0`、`stderr` 为空、没有任何诊断；
2. 块的值的读数是**外来内存**：同一个程序七次七个值、量级是地址、从不等于块体写的 `42`；
3. 两个后端同形：`std::nvm` 与 `std::run` 都是 `rc=0` + 一串这样的整数。

**未证实（本页不判）**

1. 那个块的值**应该**是什么 —— 两种情况各自都讲得通，取舍属语义设计：
   - 若 `int!` 作块的位置类型不合法 ⇒ 应当在提交时按名拒掉（`DeclaredSignatureMismatch`，即备料原稿的意图），
     而"块的值"根本不该存在；
   - 若 `int!` 合法 ⇒ 块的值应当是块体给的那个 `int`，也就是 `42`。
2. 上面两种之外还有没有第三种（比如块的位置类型必须可调用这一条应当由更早的一层判），本页没有读。

**要修的与期望是什么，归决策者；本页只记：读数在这里、它不稳定、它不是 `42`。**