# Anonymised submission tree

Two scripts, no network code, nothing written inside a checkout.

```
node internal/tools/anon/anon.mjs <commit> [--out <dir>] [--force]
node internal/tools/anon/check.mjs <tree>
```

`anon.mjs` exports one commit with `git archive` (so no `.git` and no history travel),
drops the paths that belong to the project alone, replaces the project's identity and
the build machine's, renames `*.cml` to `*.lang`, and writes a manifest of
`sha256  path` **beside** the tree:

```
<out-dir>\<sha>\                 the tree
<out-dir>\<sha>.manifest.txt     its manifest
```

Two runs of the same commit produce byte-identical manifests: the manifest has no
timestamp and the tree has no generated timestamp of its own.

## What leaves and what stays

| dropped | why |
|---|---|
| `internal/` | the project's own working notes, gates and tooling |
| `agents/`, `AGENTS.md` | the agents' instructions, written in Chinese and about this project |
| `.github/` | workflows and templates that name the organisation |
| `promo/`, `showcase/` | marketing material |
| `benchmarks/<not in the paper's set>` | development benchmarks; the run prints the list it left out |

`third_party/` **stays as it is**: other projects' licences and authors are theirs, and
neither the replacement table nor the header rewrite touches that tree.

## The replacement table

`Camel→Lang`, `camel→lang`, `CAMEL→LANG`, `OpenCML→Orgle`, `.cml→.lang`, plus the
machine's user name, the author, checkout paths, the tailnet host, repository and
package URLs and the container name. Directory and file **names** are renamed as well
(`camel-lanes` → `lang-lanes`, `camel_ast.cpp` → `lang_ast.cpp`), deepest first.

Copyright and `SPDX-FileCopyrightText` lines keep the licence identifier and take
`Lang contributors` as the holder.

Every commit id that survived in the text is replaced by the null id. A short id is
treated as a commit id only when `git rev-list` can resolve it, so ordinary hex
constants in the sources are left alone.

## Compliance, every time

`check.mjs` prints four blocks and exits non-zero unless the first three are zero:

1. **banned words** — `Camel`/`camel`/`CAMEL`, `OpenCML`, the author and machine user,
   checkout paths, the tailnet host; `third_party/` is exempt from this one because
   another project's words are not our identity leaving the tree;
2. **secrets** — a second scan with its own pattern set (private-key blocks, cloud and
   GitHub/Slack token shapes, bearer literals), not the expressions `anon.mjs` rewrites
   with;
3. **commit ids** — no id of this repository resolves anywhere in the tree;
4. **Chinese documents** — the list, which the owner decides about entry by entry;
   this block never decides the exit code.

## Still to be run by the owner

The two checks that need a machine are not part of these scripts:

- a from-zero Release build of the tree and the fast smoke layer on the build host;
- the comparison of the paper programs' output between the original tree and this one,
  byte for byte.

Both read the tree only: they add nothing to it, and neither may be run against a
checkout that has uncommitted work.