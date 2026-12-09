# Reading scope: every number in a criterion carries a predicate

A number is a reading only once you can say **what it counted, by whose rule, and
on which tree**. Ask those three before you ask whether the number is small enough.

## 1. The predicate comes before the count

"Hit count is zero" is a count over a predicate. Measure the predicate first: if it
names the wrong thing, the count can be exact and the criterion still wrong.
Tonight "13 files, 102 size calls" was **12 files**; 102 was the occurrences of the
word `ObjectHeader`, and the points that consume a size were **28 plus 1
definition** -- of the 102, **21** were `sizeof(ObjectHeader)`, which say how big
the header is and are not the thing to change.

## 2. The same name is not the same thing

`size()` is a header's size or a container's size. Decide by the **receiver's
type**, not by the function's name. Tonight `git grep 'size()'` returned **1989**
hits -- every container call in the tree; the set that matters is "the receiver is
an `ObjectHeader*`", so "hits to zero" can never be met: the 79 calls in
`src/kernel/runtime/draft.cpp` are not in it.

## 3. Keep the instrument and its scope apart

A plugin's reading, a `git` reading and a compiler reading are three scopes. When
they disagree, suspect the scope before you suspect the other party. Tonight "33
merged branches never deleted" against `git branch --merged origin/develop` =
**44**: the plugin counts only `lane/` and `b/` and drops a protected list, while
`git` also lists `docs*` and branches a worktree holds -- and git refuses to delete
those. Both exact, of different sets.

## 4. Two readings are one reading

What you observed and what the criterion says will turn red are two readings;
without both, nothing has been checked. Tonight a deleted plan was still named in
`docs/test-plans.md`, so the string was there -- and `check-doc-links` exited 0,
because that line is inside a fence and the checker blanks fences before it looks
at links.

## 5. A zero needs its reverse term

Write "X changed" together with "Y must still be there"; a criterion that only
counts down can be satisfied by deleting the thing it measures. Tonight **28**
sites move to `payloadSize`, **30** container calls stay, and **21**
`sizeof(ObjectHeader)` stay one for one -- without the last two the change cannot
be told from a sweep that removed the question.

## 6. A negative result is worth writing down

A static screen produced **41** candidates, all false positives: `map`, `e` and
`rewrite` are both exported and shadowed, so the screen cannot tell an export from
a use. A clue is not a verdict; "I screened, they were false positives, because
..." saves the next reader the same screen.

**Before quoting a number: what did it count, by whose rule, on which tree?**