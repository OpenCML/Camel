# Anonymised submission tree

Two scripts, no network code, nothing written inside a checkout.

```
node internal/tools/anon/anon.mjs <commit> [--out <dir>] [--force]
node internal/tools/anon/check.mjs <tree> [--binary <path>] [--program <file.lang>]
```

`anon.mjs` exports one commit with `git archive` (so no `.git` and no history travel),
drops the paths that belong to the project alone, replaces the project's identity and
the build machine's, renames `*.cml` to `*.lang`, and writes a manifest of
`sha256  path` **beside** the tree:

```
<out-dir>\<sha>\                 the tree
<out-dir>\<sha>.manifest.txt     its manifest
<out-dir>\<sha>.chinese.txt      the Chinese the run found in the sources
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
neither the replacement table nor the header rewrite touches that tree. It is exempt
from the word check for the same reason: another project's name is not our identity
leaving the tree.

## The replacement table

The names: `Camel→Lang`, `camel→lang`, `CAMEL→LANG`, `CAMEL_→LANG_`, `OpenCML→Orgle`,
`opencml→orgle`, `opencmlrc→langrc` (so `.opencmlrc` becomes `.langrc` and
`loadOpenCmlRc` becomes `loadLangRc`), `.cml→.lang`, `workstation→reference machine`.
Directory and file **names** are renamed from the same table (`camel-lanes` →
`lang-lanes`, `camel_ast.cpp` → `lang_ast.cpp`, `opencmlrc.cpp` → `langrc.cpp`),
deepest first.

The machine: the user name, the author, the checkout paths, the tailnet host, the
repository and package URLs, the container name and the archive directory. Absolute
paths are rewritten for **every** drive letter and every directory -- the rule that
only knew `[a-z]:\` left `the temporary directory` and `G:\` in the tree -- and conversation links join
repository links on the list, because the session is the author's too. The project's own
item numbers become one placeholder.

Copyright and `SPDX-FileCopyrightText` lines keep the licence identifier and take
`Lang contributors` as the holder.

Every commit id that survived in the text is replaced by the null id. A short id is
treated as a commit id only when `git rev-list` can resolve it, so ordinary hex
constants in the sources are left alone.

## What is not text but still arrives as text

**Glyphs.** Outside CJK, and outside `test/` (a fixture that contains a non-ASCII
character is testing that character), typography is folded to ASCII: dashes, quotes,
arrows, box drawing, superscripts and subscripts, Greek letters, operator notation,
currency, emoji. A glyph with no spelling this table knows is left where it is and
counted, so the run says how many there are instead of a check passing over a tree that
still has them.

**Chinese.** In a code comment it is replaced where it stands, so the line keeps its
place. Outside a comment -- a string literal, a message a test compares -- it is
reported in `<tree>.chinese.txt` and never rewritten: that would change what the
program does. Chinese documents are listed by the check and decided entry by entry.

**The build.** The generated `CMakeLists.txt` gains prefix maps after `project()`, so the
compiler writes `.` in place of the source directory in `__FILE__` and `build` in place
of the build directory in the debug information; MSVC does the same with `/pathmap:`.
The binary is never rewritten afterwards.

## Compliance, every time

`check.mjs` prints five blocks and exits non-zero unless the first three are zero (and
the fifth, when it is asked for):

1. **banned words** -- the generator's own table, imported from `anon.mjs`: the
   project's name in any case, the organisation, the author and machine user, the
   checkout paths, the tailnet host and absolute paths; `third_party/` is exempt because
   another project's words are not our identity leaving the tree. There is no second
   copy of the list: a gate with its own list drifts, and a drifted gate starts passing
   trees the generator never cleaned;
2. **secrets** -- a second scan with its own pattern set (private-key blocks, cloud and
   GitHub/Slack token shapes, bearer literals), not the expressions `anon.mjs` rewrites
   with;
3. **commit ids** -- no id of this repository resolves anywhere in the tree;
4. **Chinese documents** -- the list, which the owner decides about entry by entry;
   this block never decides the exit code;
5. **the tree's binary**, when `--binary` names one: `--version`, the first run of a
   program and one deliberate error, each scanned for the same words and for build
   paths, printing the line, the column and the word of every hit. The paths the check
   itself created are masked -- a diagnostic naming the user's file is naming the user's
   file, not the build's.

## Still to be run by the owner

The two checks that need a machine are not part of these scripts:

- a from-zero Release build of the tree and the fast smoke layer on the build host;
- the comparison of the paper programs' output between the original tree and this one,
  byte for byte.

Both read the tree only: they add nothing to it, and neither may be run against a
checkout that has uncommitted work.