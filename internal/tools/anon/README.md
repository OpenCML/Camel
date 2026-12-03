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

The names follow the filter the package already ships (`scrub.pl`), so the copy and the
filter agree: `Camel→Lang`, `camel→lang`, `CAMEL→LANG`, `CAMEL_→LANG_`, and the
organisation is the project's own name (`OpenCML→Lang`, `opencml→lang`) rather than a
second name. `CML→LANG_SRC`, `cml_→lang_src_`, `cml→lang_src` keep the source-tree
shorthand out of the tree. `opencmlrc→langrc` (so `.opencmlrc` becomes `.langrc` and
`loadOpenCmlRc` becomes `loadLangRc`), `.cml→.lang`, `workstation→reference machine`,
`build host`/`build machine`→`reference machine`. Directory and file **names** are
renamed from the same table, deepest first, and the table carries the config-file name
first: the first build of this tree asked for `langrc.cpp` while the file on disk was
still `orglerc.cpp`, and CMake said so.

The machine: the user name, the author, the checkout paths, the tailnet host, the
repository and package URLs, the container, the branch word, the archive directory.
Absolute paths are rewritten for **every** drive letter and every directory -- the rule
that only knew `[a-z]:\` left the temporary directory and the toolkit drive in the tree -- and conversation links
join repository links on the list, because the session is the author's too. The
project's own item numbers become one placeholder.

The process words, as `scrub.pl` spells them: the person becomes the reader in comments
(and an identifier keeps its name), `CLASSIFIER-RULES.md` becomes the rules document, the
roles become the maintainer, and the label families are replaced by rule -- `E8-*` to
`COMMIT-*`, `E8P-` to `COMMIT-PROGRAM-`, the rest of the `E` series to `LABEL-*`, `H365`
to `TASK-365`, the reading labels to `READING-*` (`READING-2-1` for the first of them),
`FAULT`/`SUP`/`TILES` to one code each.

Copyright and `SPDX-FileCopyrightText` lines keep the licence identifier and take
`Lang contributors` as the holder.

Every commit id that survived in the text is replaced by the null id. A short id is
treated as a commit id only when `git rev-list` can resolve it, so ordinary hex
constants in the sources are left alone.

**Third-party links stay, and are written down.** The paper keeps the repositories it
cites so a reader can check the artefact, and its own check greps every `github.com/`
link. The generator therefore writes `<tree>.anon-known-hits.json` with the file, line
and column of every `github.com/` link that is not the project's own rewritten name, and
the check reads it back: a hit still fails the check, but every one of them has an owner
and a reason beside the tree.

## What is not text but still arrives as text

**Glyphs.** Outside CJK, and outside `test/` (a fixture that contains a non-ASCII
character is testing that character), typography is folded to ASCII: dashes, quotes,
arrows, box drawing, superscripts and subscripts, Greek letters, operator notation,
currency, emoji, and CJK punctuation. A glyph with no spelling this table knows is left
where it is and counted, so the run says how many there are instead of a check passing
over a tree that still has them.

**Chinese.** In a code comment it is replaced where it stands, so the line keeps its
place. Outside a comment -- a string literal, a message a test compares -- it is
reported in `<tree>.chinese.txt` and never rewritten: that would change what the
program does.

Whether a line is a comment is read once per file, into an index per line, because two
builds were refused by the compiler for deciding it line by line: a `;` inside a
diagnostic message became a comment start (`semantic.cpp` stopped matching
`registry.tsv`), and a line beginning with `*` -- a dereference in C++ -- was taken for a
block-comment continuation, so `*owner << list;` became `*reader << list;` while its
parameter kept its name. A character inside a string is not a comment, `/*` opens a block
comment that stays open until `*/`, and neither a leading `*` nor a leading `;` marks a
comment.

**Where the non-ASCII bytes are.** `<tree>.anon-nonascii.json` splits them: the project's
own documents (not shipped with the package) from strings and data in the sources (a
message the program prints, reported and not rewritten). The paper's check fails on any
non-ASCII byte, so this list is what a reader has to weigh, file by file.

**The registry.** `<tree>.anon-registry.csv` is the three lists above in one table, one row
per thing this run left in place on purpose: `kind,path,line,column,subject,handled,reason,owner`.
The kinds are `third_party_link` (54 rows, kept, `owner` none), `own_link` (38 rows, the
repository name this run rewrote, kept), `nonascii_document` (236 rows, the project's own,
not translated, the owner's decision) and `nonascii_text` (524 rows, a message or data, the
owner's decision). 852 rows; `check.mjs` counts them and says which of its hits the table
answers.

**The build.** The generated `CMakeLists.txt` gains prefix maps after `project()`, so the
compiler writes `.` in place of the source directory in `__FILE__` and `build` in place
of the build directory in the debug information; MSVC does the same with `/pathmap:`.
The binary is never rewritten afterwards.

## Packing the tree

One command makes the tree, from a commit and nothing else:

```
node internal/tools/anon/anon.mjs <commit> --out <parent directory> [--force]
```

It writes `<parent>/<commit>/<commit>cc/` and the sidecars beside it, and the same commit
makes the same bytes twice (every file's sha256 is in the manifest; run it twice and diff
the sidecars).

**The version string is the packager's, not this tool's.** `--version` prints
`Build <footprint>`, and `scripts/common.js` builds the footprint from the first 12 hex
digits of the source key plus `_gitVersion` when `git describe` answers -- which in a
checkout is the repository's own ref, and in a worktree of one is a commit id as well.

The generator therefore injects one thing into the copy's build configuration: after the
`if(NOT DEFINED BUILD_FOOTPRINT)` defaults at the top of `CMakeLists.txt` it sets

```cmake
set(BUILD_FOOTPRINT "anonymous" CACHE STRING "build name this copy prints" FORCE)
set(BUILD_FOOTPRINT_FOR_CLI "anonymous" CACHE STRING "build name the CLI compiles in" FORCE)
```

so the copy prints `Lang v<version> (Build anonymous)` whatever the machine's repository
says. It is a `CACHE ... FORCE` set, so it replaces the `-DBUILD_FOOTPRINT` the build
script hands configure. Nothing outside the generated tree changes, the rule in
`scripts/common.js` is untouched, and a checkout that is not run through this tool keeps
its own footprint -- the readings that name a binary by `_g<sha>` depend on that.

A packager who wants a different name edits that one line (`-DBUILD_FOOTPRINT=<value>`),
or builds an export with no repository at all, where `git describe` answers nothing and the
string is the 12 hex digits alone. This tool does not rewrite the version string, and
neither should a later pass: the string is how a reading names the binary that produced it.

## Compliance, every time

`check.mjs` prints its blocks and exits non-zero unless the banned words, the third-party
link accounting, the secrets and the commit ids are clean (and the binary block, when it
is asked for):

1. **banned words** -- the generator's own table, imported from `anon.mjs`: the
   project's name in any case, the organisation, the author and machine user, the
   checkout paths, the tailnet host and absolute paths; `third_party/` is exempt because
   another project's words are not our identity leaving the tree. There is no second
   copy of the list: a gate with its own list drifts, and a drifted gate starts passing
   trees the generator never cleaned;
2. **third-party links** -- how many `github.com/` links the sidecar answers, which files
   are not in it, and how many point at the rewritten repository name (those are ours);
3. **secrets** -- a second scan with its own pattern set (private-key blocks, cloud and
   GitHub/Slack token shapes, bearer literals), not the expressions `anon.mjs` rewrites
   with;
4. **commit ids** -- no id of this repository resolves anywhere in the tree;
5. **non-ASCII** -- the list of documents and of other text, with the accounting the
   generator wrote; this block does not decide the exit code, because the documents are
   the owner's to decide and the strings are the program's to print;
6. **the tree's binary**, when `--binary` names one: `--version`, the first run of a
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