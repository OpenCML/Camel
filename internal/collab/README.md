
## A new worktree whose `.husky/_` is a 1-byte placeholder has a silent push guard

If `.husky/_` is a one-byte placeholder file rather than the 17 shims, `npx husky` installs nothing and the push guard of `new-worktree.ps1 -Reuse` answers with a placeholder line instead of running the trace check (`the hook answered, but the process-trace check did not`, with a reading like `scanned N files, M comment lines`). The fix is to remove that file and copy `.husky/_/*` -- `h`, `husky.sh` and the rest, 17 files -- from the main checkout into the new worktree's `.husky/_`; `new-worktree.ps1 -VerifyOnly -Path <tree>` then stops reporting STOPPED.
