#!/usr/bin/env python3
# Copyright (c) the OpenCML Organization
# SPDX-License-Identifier: MIT

"""Inventory of generated-side runtime functions and their kernel-side copies.

The generated side is everything under
  src/stdlib/std/cpp/include/camel/standalone
in the pre-S5b tree (a0fc754e9f^).  The kernel side is the public runtime the
generated program includes today:
  src/kernel/include/camel/rt
  src/kernel/include/camel/utils
  src/kernel/include/camel/core/rtdata
  src/kernel/builtin/include/camel/rt.h
  src/kernel/builtin/operators

Only functions that existed on the generated side in the S5b migration files
(format.h, half.h, complex.h, core.h, entry.h, num.h) and now exist on the
kernel side are listed.  A function whose old generated copy was deleted and
whose kernel copy remains is "生成侧删、内核侧留"; a name that still has both a
generated definition and a kernel definition is listed separately with its
current two locations.

This is a source-level inventory: definitions are found by a heuristic C++
scanner (comments/strings/preprocessor stripped; function name followed by a
balanced parameter list and a definition body).  Line counts are physical
lines from the first line of the declaration (template/signature included) to
the closing brace.  Overloads are kept separately in the detail cells.
"""
from __future__ import annotations

import argparse
import json
import re
import subprocess
from collections import Counter, defaultdict
from pathlib import Path

OLD_REV = "a0fc754e9f^"
S5_OLD_GENERATED_FILES = {"format.h", "half.h", "complex.h", "core.h", "entry.h", "num.h"}
GENERATED_ROOT = "src/stdlib/std/cpp/include/camel/standalone"
KERNEL_NOW_ROOTS = [
    "src/kernel/include/camel/rt",
    "src/kernel/include/camel/utils",
    "src/kernel/include/camel/core/rtdata",
    "src/kernel/builtin/include/camel/rt.h",
    "src/kernel/builtin/operators",
]
# Same-name old kernel definitions, the pre-S5b counterparts of the generated
# runtime.  Kept deliberately narrow so generic names from unrelated kernel
# classes do not drown the inventory.
KERNEL_OLD_ROOTS = [
    "src/kernel/builtin/operators",
    "src/kernel/core/rtdata",
    "src/kernel/include/camel/core/rtdata",
    "src/kernel/include/camel/utils",
]
CONTROL = {
    "if", "for", "while", "switch", "catch", "sizeof", "alignof", "decltype",
    "requires", "static_assert", "return", "throw", "new", "delete", "co_await",
    "co_return", "co_yield", "do", "else", "try", "namespace", "struct", "class",
    "union", "enum", "template", "typename", "using", "typedef", "constexpr",
    "consteval", "constinit", "inline", "static", "extern", "const", "volatile",
    "mutable", "friend", "virtual", "explicit", "operator", "this", "true", "false",
    "nullptr", "and", "or", "not", "defined",
}
IDENT = re.compile(r"[A-Za-z_]\w*")


# ---------------------------------------------------------------- extractor
def strip_comments_and_strings(src: str) -> str:
    out = []
    i = 0
    n = len(src)
    while i < n:
        c = src[i]
        if c == "/" and i + 1 < n and src[i + 1] == "/":
            j = src.find("\n", i)
            if j == -1:
                break
            out.append("\n")
            i = j + 1
        elif c == "/" and i + 1 < n and src[i + 1] == "*":
            j = src.find("*/", i + 2)
            if j == -1:
                break
            out.append("\n" * src.count("\n", i, j + 2))
            i = j + 2
        elif c == '"':
            j = i + 1
            while j < n:
                if src[j] == "\\":
                    j += 2
                    continue
                if src[j] == '"':
                    j += 1
                    break
                j += 1
            out.append('""')
            i = j
        elif c == "'":
            j = i + 1
            while j < n:
                if src[j] == "\\":
                    j += 2
                    continue
                if src[j] == "'":
                    j += 1
                    break
                j += 1
            out.append("''")
            i = j
        else:
            out.append(c)
            i += 1
    return "".join(out)


def strip_preprocessor(src: str) -> str:
    out = []
    cont = False
    for line in src.split("\n"):
        if cont or line.lstrip().startswith("#"):
            cont = line.rstrip().endswith("\\")
            out.append("")
        else:
            out.append(line)
    return "\n".join(out)


def match_pair(src: str, pos: int, opening: str, closing: str):
    depth = 0
    i = pos
    n = len(src)
    while i < n:
        if src[i] == opening:
            depth += 1
        elif src[i] == closing:
            depth -= 1
            if depth == 0:
                return i + 1
        i += 1
    return None


def function_defs(src: str, filepath: str):
    clean = strip_preprocessor(strip_comments_and_strings(src))
    n = len(clean)
    defs = []
    for m in IDENT.finditer(clean):
        name = m.group(0)
        if name in CONTROL:
            continue
        before = clean[:m.start()].rstrip()
        if before.endswith(".") or before.endswith("->") or before.endswith("::"):
            continue
        if re.search(r"\boperator\s*$", before):
            continue
        i = m.end()
        while i < n and clean[i].isspace():
            i += 1
        if i >= n or clean[i] != "(":
            continue
        close = match_pair(clean, i, "(", ")")
        if close is None:
            continue
        j = close
        while j < n and clean[j].isspace():
            j += 1
        if j >= n:
            continue
        if not (
            clean.startswith("{", j)
            or clean.startswith("const", j)
            or clean.startswith("noexcept", j)
            or clean.startswith("override", j)
            or clean.startswith("final", j)
            or clean.startswith("->", j)
            or clean.startswith("&", j)
            or clean.startswith("requires", j)
            or clean.startswith("[[", j)
            or clean.startswith(":", j)
        ):
            continue
        body = None
        k = j
        while k < n:
            c = clean[k]
            if c == ";":
                break
            if c == "=" and (k + 1 >= n or clean[k + 1] != "="):
                break
            if c == "{":
                body = k
                break
            if c in "})":
                break
            k += 1
        if body is None:
            continue
        end = match_pair(clean, body, "{", "}")
        if end is None:
            continue
        depth = clean.count("{", 0, body) - clean.count("}", 0, body)
        cut = max(
            clean.rfind(";", 0, m.start()),
            clean.rfind("}", 0, m.start()),
            clean.rfind("{", 0, m.start()),
        )
        start = cut + 1
        while start < m.start() and clean[start].isspace():
            start += 1
        start_line = clean.count("\n", 0, start) + 1
        end_line = clean.count("\n", 0, end - 1) + 1
        defs.append(
            {
                "name": name,
                "file": filepath,
                "start_line": start_line,
                "end_line": end_line,
                "lines": end_line - start_line + 1,
                "depth": depth,
                "signature": clean[start : start + 100].replace("\n", " "),
            }
        )
    return defs


# ---------------------------------------------------------------- repository
def git(repo: Path, *args: str) -> str:
    return subprocess.check_output(["git", *args], cwd=repo, text=True, encoding="utf-8", errors="replace")


def tree_files(repo: Path, rev: str, roots):
    rev = rev or "HEAD"
    files = []
    for root in roots:
        out = git(repo, "ls-tree", "-r", "--name-only", rev, "--", root)
        files += [p for p in out.splitlines() if p.endswith((".h", ".hpp", ".cpp"))]
    return sorted(set(files))


def read_rev(repo: Path, rev: str, path: str) -> str:
    if rev in (None, "", "WORKTREE"):
        return (repo / path).read_text(encoding="utf-8", errors="replace")
    return git(repo, "show", f"{rev}:{path}")


def collect(repo: Path, rev: str, roots):
    by_name = defaultdict(list)
    for path in tree_files(repo, rev, roots):
        text = read_rev(repo, rev, path)
        for fn in function_defs(text, path):
            by_name[fn["name"]].append(fn)
    return by_name


def basename(path: str) -> str:
    return path.rsplit("/", 1)[-1]


def fmt_defs(defs, max_items=40):
    """Compact location cells; keep all overloads for the moved functions."""
    items = []
    for f in defs[:max_items]:
        items.append(f"`{basename(f['file'])}:{f['start_line']}-{f['end_line']}` ({f['lines']})")
    if len(defs) > max_items:
        items.append(f"... +{len(defs) - max_items} defs")
    return "<br>".join(items)


def total_lines(defs):
    return sum(f["lines"] for f in defs)


def build(repo: Path):
    old_gen = collect(repo, OLD_REV, [GENERATED_ROOT])
    new_gen = collect(repo, None, [GENERATED_ROOT])
    old_kern = collect(repo, OLD_REV, KERNEL_OLD_ROOTS)
    new_kern = collect(repo, None, KERNEL_NOW_ROOTS)

    old_s5_names = {
        name
        for name, defs in old_gen.items()
        if any(basename(f["file"]) in S5_OLD_GENERATED_FILES for f in defs)
    }
    common = sorted(old_s5_names & set(new_kern))
    moved = [name for name in common if name not in new_gen]
    both = [name for name in common if name in new_gen]
    generated_only = sorted(old_s5_names - set(common))

    rows = []
    for name in common:
        rows.append(
            {
                "name": name,
                "old_generated": old_gen[name],
                "new_generated": new_gen.get(name, []),
                "new_kernel": new_kern[name],
                "old_kernel_same_name": old_kern.get(name, []),
                "status": "生成侧删；内核侧留" if name not in new_gen else "生成侧留；内核侧留",
            }
        )
    rows.sort(key=lambda r: (basename(r["old_generated"][0]["file"]), r["name"]))
    return {
        "old_gen": old_gen,
        "new_gen": new_gen,
        "old_kern": old_kern,
        "new_kern": new_kern,
        "old_s5_names": old_s5_names,
        "common": common,
        "moved": moved,
        "both": both,
        "generated_only": generated_only,
        "rows": rows,
    }


# ---------------------------------------------------------------- notes
BOTH_NOTES = {
    "appendText": "生成侧保留堆值重载；标量/半精度/复数重载在内核 `rt/format.h`、`rt/complex.h`。同名但按类型分工，不是重复实现。",
    "call": "生成侧 `standalone/bridge.h` 的桥接调用与内核 `rt/core.h` 的深度调用，同名不同物。",
    "codePoints": "生成侧 `standalone/text.h` 返回码点数组；内核 `rt/format.h` 数码点数，同名不同物。",
    "format": "生成侧保留堆值格式化入口；内核 `builtin/operators/*_format.h` 是 fmt formatter 的 `format` 成员，同名不同物。",
    "formatArg": "生成侧只保留数组重载；标量/半精度/复数重载在内核 `rt/format.h`。同名但按类型分工，不是重复实现。",
    "parseNumber": "生成侧 `standalone/parse.h` 解析文本；内核 `rt/format.h` 与词法/标记代码按位置解析，同名不同物。",
    "print": "生成侧保留 `print/println` 入口；内核各文件是打印/格式化辅助，同名不同物。",
    "text": "生成侧是 `Fn`/`Foreign` 的成员；内核是入口参数表的成员，同名不同物。",
}
RENAMED = [
    ("wrapAdd", "wrappedAdd", "wrapAdd"),
    ("wrapSub", "wrappedSub", "wrapSub"),
    ("wrapMul", "wrappedMul", "wrapMul"),
    ("wrapNeg", "wrappedNeg", "wrapNeg"),
]


def build_renamed(repo: Path, data):
    """The five ops.cpp helpers removed from the kernel are matched by rename.

    old generated `wrapAdd` and old kernel `wrappedAdd` both became
    `camel::utils::wrapAdd`; integerPower kept its name and is already in the
    same-name table.  The generated copy is gone in all five cases.
    """
    old_gen, new_gen, new_kern = data["old_gen"], data["new_gen"], data["new_kern"]
    old_kern = collect(repo, OLD_REV, ["src/kernel/builtin/operators", "src/kernel/core/rtdata"])
    out = []
    for gen_name, kern_old_name, kern_new_name in RENAMED:
        # old generated copy: num.h
        out.append(
            {
                "merged": kern_new_name,
                "old_generated": old_gen.get(gen_name, []),
                "old_kernel": old_kern.get(kern_old_name, []),
                "new_kernel": new_kern.get(kern_new_name, []),
                "new_generated": new_gen.get(kern_new_name, []),
                "old_kernel_name": kern_old_name,
            }
        )
    # integerPower: same name on both old sides; show it in this table too.
    out.append(
        {
            "merged": "integerPower",
            "old_generated": old_gen.get("integerPower", []),
            "old_kernel": old_kern.get("integerPower", []),
            "new_kernel": new_kern.get("integerPower", []),
            "new_generated": new_gen.get("integerPower", []),
            "old_kernel_name": "integerPower",
        }
    )
    return out


def markdown(data, renamed) -> str:
    moved_rows = [r for r in data["rows"] if r["status"].startswith("生成侧删")]
    both_rows = [r for r in data["rows"] if r["status"].startswith("生成侧留")]
    counts = Counter(basename(f["file"]) for r in moved_rows for f in r["old_generated"])
    lines = []
    lines.append("# S5b 两份变一份：生成侧 → 内核侧逐函数清单")
    lines.append("")
    lines.append(
        "口径：生成侧 = `src/stdlib/std/cpp/include/camel/standalone`（S5b 迁移文件 "
        "`format.h`、`half.h`、`complex.h`、`core.h`、`entry.h`、`num.h`，旧树 `a0fc754e9f^`）；"
        "内核侧 = 今天生成程序包含的 `camel/rt`、`camel/utils`、`camel/core/rtdata`、"
        "`camel/builtin/include/camel/rt.h`、`camel/builtin/operators`。"
    )
    lines.append("")
    lines.append(
        "只列旧生成侧（上述迁移文件）有定义、今天内核侧仍有同名定义的函数。"
        "行数 = 定义首行（含模板/签名）到闭括号的物理行数；重载保留为多个位置。"
    )
    lines.append("")
    lines.append(
        f"- 旧生成侧迁移文件名：{len(data['old_s5_names'])} 个；与今天内核侧同名：{len(data['common'])} 个。"
    )
    lines.append(f"- **生成侧已删、内核侧留：{len(moved_rows)} 个名字。**")
    lines.append(f"- **两侧仍有同名定义：{len(both_rows)} 个名字（见第二节，均为重载扩展或同名不同物）。**")
    lines.append(
        f"- 其余 {len(data['generated_only'])} 个旧名 today 内核侧无同名定义，仍留在生成侧："
        + "、".join(f"`{n}`" for n in data["generated_only"])
        + "。"
    )
    lines.append(f"- 旧生成侧文件分布（按被删名字的旧定义计数）：{', '.join(f'{k}={v}' for k, v in sorted(counts.items()))}")
    lines.append("")
    lines.append("## 1. 生成侧已删、内核侧留（一份）")
    lines.append("")
    lines.append("| 函数 | 生成侧旧（a0fc754e9f^）位置:行数 | 生成侧今 | 内核侧今位置:行数 | 旧内核侧同名（若有） | 去留 |")
    lines.append("|---|---|---|---|---|---|")
    for r in moved_rows:
        old_k = fmt_defs(r["old_kernel_same_name"]) if r["old_kernel_same_name"] else "—"
        lines.append(
            f"| `{r['name']}` | {fmt_defs(r['old_generated'])} | 已删 | {fmt_defs(r['new_kernel'])} | "
            f"{old_k} | 生成侧删；内核侧留 |"
        )
    lines.append("")
    lines.append("## 2. 两侧仍有同名定义（扩展/同名不同物，不是同一份实现）")
    lines.append("")
    lines.append("| 函数 | 生成侧旧 | 生成侧今 | 内核侧今 | 去留/说明 |")
    lines.append("|---|---|---|---|---|")
    for r in both_rows:
        note = BOTH_NOTES.get(r["name"], "同名不同物或按类型分工。")
        lines.append(
            f"| `{r['name']}` | {fmt_defs(r['old_generated'])} | {fmt_defs(r['new_generated'])} | "
            f"{fmt_defs(r['new_kernel'])} | 生成侧留；内核侧留。{note} |"
        )
    lines.append("")
    lines.append("## 3. 改名合并（旧生成侧名字 / 旧内核侧名字 → 今天内核侧名字）")
    lines.append("")
    lines.append("| 合并后 | 生成侧旧 | 内核侧旧 | 生成侧今 | 内核侧今 | 去留 |")
    lines.append("|---|---|---|---|---|---|")
    for r in renamed:
        old_k_label = f"`{r['old_kernel_name']}`：" if r["old_kernel_name"] != r["merged"] else ""
        lines.append(
            f"| `{r['merged']}` | {fmt_defs(r['old_generated'])} | {old_k_label}{fmt_defs(r['old_kernel'])} | "
            f"{'已删' if not r['new_generated'] else fmt_defs(r['new_generated'])} | "
            f"{fmt_defs(r['new_kernel'])} | 生成侧删；内核侧留 |"
        )
    lines.append("")
    lines.append("## 4. 方法")
    lines.append("")
    lines.append(
        "脚本：`s5-two-copies-inventory.py`（本文件同目录），只用标准库；"
        "`git show a0fc754e9f^:<path>` 取旧树，工作树取今天。"
        "函数定义为启发式扫描：剥注释/字符串/预处理行，找 `名字(` 的平衡参数表，"
        "其后允许 `const/noexcept/->/requires` 等并走到 `{...}` 体；"
        "排除调用、成员访问、`operator`、控制关键字。"
        "旧内核侧同名扫描只包含 ops/rtdata/utils 的对应目录，避免同名类方法混入；"
        "改名合并在第 3 节单列（`wrappedAdd` 等旧内核名与 `wrapAdd` 等旧生成名合并为 `utils::wrap*`）。"
    )
    lines.append("")
    lines.append("重跑：`python s5-two-copies-inventory.py --repo <worktree> --out <file.md> --json <file.json>`")
    lines.append("")
    return "\n".join(lines)


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("--repo", default=".")
    ap.add_argument("--out", default="")
    ap.add_argument("--json", default="")
    args = ap.parse_args()
    repo = Path(args.repo).resolve()
    data = build(repo)
    renamed = build_renamed(repo, data)
    md = markdown(data, renamed)
    if args.out:
        Path(args.out).write_text(md, encoding="utf-8")
    else:
        print(md)
    if args.json:
        serial = {
            "old_rev": OLD_REV,
            "generated_root": GENERATED_ROOT,
            "kernel_now_roots": KERNEL_NOW_ROOTS,
            "kernel_old_roots": KERNEL_OLD_ROOTS,
            "moved_count": len(data["moved"]),
            "both_count": len(data["both"]),
            "generated_only": data["generated_only"],
            "moved": [
                {
                    "name": r["name"],
                    "old_generated": r["old_generated"],
                    "new_kernel": r["new_kernel"],
                    "old_kernel_same_name": r["old_kernel_same_name"],
                }
                for r in data["rows"]
                if r["status"].startswith("生成侧删")
            ],
            "both": [
                {
                    "name": r["name"],
                    "old_generated": r["old_generated"],
                    "new_generated": r["new_generated"],
                    "new_kernel": r["new_kernel"],
                }
                for r in data["rows"]
                if r["status"].startswith("生成侧留")
            ],
            "renamed": renamed,
        }
        Path(args.json).write_text(json.dumps(serial, ensure_ascii=False, indent=2), encoding="utf-8")
    print(
        f"old_s5_names={len(data['old_s5_names'])} common={len(data['common'])} "
        f"moved={len(data['moved'])} both={len(data['both'])}"
    )


if __name__ == "__main__":
    main()
