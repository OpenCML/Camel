# camel-oversight

The collaboration engine between the decision-maker (another machine) and the coordinator (a session in
this DSH process). How the two use it is in `internal/collab/SKILL.md`; this page is about the plugin.

## Three parts

**The channel.** The decision-maker reads state and sends dispatches; the coordinator acknowledges and
speaks back, and both are pushed as they happen.

| Route | Method | Answers |
|---|---|---|
| `/oversee/state` | GET | the claimed session (idle/running, since when), its live lanes (subagents), the lines and cards it can read, open alerts, recent reminders, the latest measurements, every root session, recent turns, unacknowledged dispatches |
| `/oversee/tail?n=50` | GET | the last n session events, one line each |
| `/oversee/say` | POST | `{"id": "D-YYYY-N", "text": "...", "mode": "queue", "about": "C-YYYY-N"}` queues a dispatch prefixed `[decision-maker · D-YYYY-N · C-YYYY-N]`; `about` names the card or line it is filed under and is judged against the pushed lines (a missing or unknown card is refused), and the refusal names it when the pushed line carries no lines; `mode: "steer"` delivers at the nearest step; a repeated id is dropped. The acknowledgement carries `about` |
| `/oversee/bind` | POST | `{"agent": "dm-prl", "card"?: "C-YYYY-N", "lane"?: "dm/x", "worktree"?: "..."}` registers a helper of the decision-maker on a card: slot `dm`, outside the development slots; the card must exist on the pushed line |
| `/oversee/unbind` | POST | `{"agent": "dm-prl"}` removes a `dm` row |
| `/oversee/acks` | GET | acknowledgements and the coordinator's own messages |
| `/oversee/events` | GET | server-sent events: acknowledgements, `oversight_tell`, reminders, the claimed session ending, and a `beat` after each measurement |
| `/oversee/reload` | POST | sync the plugin directory out of the pushed line (`origin/integration`, or `origin/develop` without it) into the live directory, reload this one plugin, and answer with the commit it came from; a tree that fails a check is refused with `file:line` and the live directory is left alone |

Model tools: `oversight_claim`, `oversight_ack`, `oversight_tell`, `oversight_readings`, `oversight_bind`, `oversight_unbind`.

**The slots** (`slots.js`). The coordinator's children are counted by slot, up to 16 at once: `merge` (merge
seats, counted apart), `dev` (the standing development slots, as many as `limits.devSlots` says -- the one
number the band and the `lanes-below` reminder judge "full" against), `misc` (the standing chores lane) and `buffer` (the rest,
not kept full and not counted toward the development slots). The binding table is the one place a lane is
bound to a child: `oversight_bind({ slot, lane?, worktree?, card?, blocks?, force?, agent? })` writes a row (`agent` is the child's id or
name; `lane` is the branch, required for `dev` and `misc`; `card` is the id of the card the lane works on, required for `dev` and `misc` unless the branch is named after it, and it has to exist on the pushed lines; calling it again for the same agent replaces the
row), `oversight_unbind({ agent })` removes it (after a merge). A child with no row counts as `buffer`; a row
whose child no longer exists is listed as `stale`, not dropped. Every call is a log entry and the table is
rebuilt from the log at load. `/oversee/state` carries it as `lanes.slots` (running and total per slot),
`lanes.stale` and, per child, its `slot`, `lane` and `card`. The `dm` rows are the decision-maker's own helpers, registered through `/oversee/bind`: they are not children of the coordinator, so they are never stale and `lanes.external` lists them apart from the slots.

**The lines and cards** (`lines.js`). A line is a row of `internal/work/lines/<line>/line.toml`; its cards
are in `cards.toml` and its readings in `history.md` (the specification is `internal/work/README.md`).
`lines.js` is the one implementation of reading them, of the card states against the pushed branches
and the binding table, and of the gate's refusal texts; `scripts/lines.mjs` is its command line. Every
beat the plugin reads the lines off the pushed line with `git show` (never the working tree), joins
who is on each card from the binding table (a child bound with `card`, or a `dm` row), and carries the
reading in `/oversee/state` as `lines`: `report`, `hands` (who holds which card and what the branch
says it is), `strays` (a running child bound to no card, or to another card than its worktree names),
`halted` (standing lines that are stopped), `trees` and the last `gates`. The queue also names the
cards waiting for a hand. `lines.js` imports only Node built-ins, so the hot-reload copy of it works
alone; `measure.js` is handed the module rather than importing it, for the same reason.

Before anything reads a reference, each beat fetches `origin` into the checkout it watches once (`git fetch --no-tags --prune`, 45 s limit; references only, never the working tree) and tells `measure.js` it did (`refsRefreshed`), which then does not fetch again; a host that does not say so gets the measurement's own fetch. A fetch still running makes the next beat skip, and a failed or timed-out one keeps the old references and shows as `refsStale` in the reading, so the cards' merged column, the behind counts and the hot-reloaded files are never silently a beat old. **The watch.** Every `watchSeconds` (300) the plugin measures the repository (develop's age, fsh-dev not
yet merged, the main checkout, lane branches ahead and behind, merged branches not deleted), the lines
and cards, the lanes and the build host (`measure.js`), and runs the rules (`rules.js`). Three of the
rules read the lines and the binding table: `lines` (a standing line stopped, the lines unreadable, or a
stray binding), `lanes-below` (the development slots are not full *and* a card is waiting for a hand;
it names those cards, and says nothing when the slots are full or every waiting card has one) and
`coordinator-idle` (the coordinator is idle while a card is waiting for a hand). `branch-noisy` is quiet and reads the branches: a `lane/` or `dm/` branch that touches code (the build, cases or tools, by `arrivalClass`) and has `maxAhead` (8) or more commits of its own beyond integration is named with its count, to be tidied before it is handed back; what it merged in from others is not counted. A rule that finds nothing
says nothing, so a healthy hour costs the coordinator no context. A finding becomes a reminder once it has
held for the rule's `hold` and was not delivered within its `cooldown`; all reminders due in one beat go
out as one message prefixed `[oversight · 提醒]`, at the loudest level among them:

| Level | Delivery |
|---|---|
| quiet | `agent.inject`: context at the coordinator's next step; never wakes it |
| wake | the same while it runs; `agent.followup` (a new turn) when it is idle |
| urgent | `agent.steer`: the nearest step |

Two urgent rules judge **pure test-running time** (the seconds since the registry row's `planStartedAt`; the build, the merge and the queue never count, and appear in the text only as context). A row's `kind` (`merge`, `promote` or `lane`, written by `camel-remote.ps1 -Kind`; `merge-batch.mjs` and `promote.mjs` pass theirs, and `-AsMerge` defaults to `merge`) picks the limit:

- `test-time-over`: a merge reading whose test phase has run past `mergeTestMinutes` (15), or a promotion past `promoteTestMinutes` (30). The text names the worktree and branch, the kind (合并 / 晋级), the test minutes and the limit, with build and queue seconds beside them.
- `run-flagged`: a run the runner's own test-time cap (`testCapMinutes`, 30, the same number as `TEST_CAP_MINUTES` in `test/tools/run-tests.mjs`, which enforces it) ended (`测试运行超过 30 分钟已截断：<run>，未跑 N 项`), and each run that needed approval (the whole suite at every layer, or a stress plan) and named one: the runner announces only an approval it used, and the row takes the id from that announcement.

An alert that carries `tells` is also sent to the decision-maker: `index.js` makes the same entry `oversight_tell` makes (`kind: 'tell'`, `urgent: true`, `rule`, `tellKey`), so it arrives on the stream the decision-maker already filters for `tell` and `urgent`, once per run (`tellKey` is `<rule>:<run id>`, kept across restarts through the log), whether or not a coordinator is claimed.

Once an hour, while the coordinator is at work, the watch also re-states the standing rules from
`internal/collab/rules.md` (read fresh each time), so a long context does not drift from them. This
replaces the coordinator's scheduled prompts; the thresholds live in `rules.js` and nowhere else.

**The panel** (`client.js`). Above the composer of the claimed session, a band: the coordinator idle or
running, development slots running/limit (`开发 x/8`) beside the merge, misc and buffer counts, develop's age, unacknowledged dispatches, the build host's load, open alerts,
the plugin's version, and a **reload button** (see below). Click the band for each alert, the recent
reminders and each child with its slot and lane. Toasts at the top right for every reminder, acknowledgement and coordinator
message; an urgent reminder stays until clicked.

## Setup on the machine that runs DSH

1. Install as a bundle (the profile's `bundles` list and a `link:` dependency), mounted in one place.
2. Machine-local values in `%USERPROFILE%\.camel-oversight\config.json`:
   `{"repo": "D:\\Projects\\Camel", "buildHost": "<ssh target>"}`; `repo` turns the watch on, `buildHost`
   (key-based ssh) adds the build host's load. Optional: `logFile`, `stateDir`, `watchSeconds`, `limits`,
   `liveDir`; `syncScript` and `syncRef` only to test a change to the sync script (left unset, both come from the pushed line the plugin reads, never from a checkout's working tree).
3. Keep the web server on loopback and publish it on the tailnet with `tailscale serve --bg <port>`. The
   routes are outside the GUI's login; the tailnet is the gate.
4. What needs a DSH restart and what does not: `rules.js` (the rules, their texts and default limits) and `measure.js` (the readings) are reloaded at the next beat after they change on `origin/integration` (or `origin/develop` where there is no integration branch: the pushed, gated content -- never the working tree, which holds a merge in progress), and a file that fails to load leaves the version in use in place (reported as a `hot-reload` event and under `hotLoaded` in `/oversee/state`); the limits in `~/.camel-oversight/config.json` and `internal/collab/rules.md` (also read from that line) are read afresh too. `client.js` (the band) is a browser module and needs a page refresh, and a session sees new tools only once it starts afresh; `index.js` (routes, tools, the session wiring) is replaced by the reload route below.
5. Point the plugin's `link:` dependency at the live directory, not at the repository (next section). That
   is the one change that needs a DSH restart, and the only one.

## Reloading it without restarting DSH

Restarting DSH to change a plugin stops every agent at work, so the plugin is rebuilt by a button (
a button). The plugin is loaded from a directory that holds
only pushed content -- `D:\Projects\camel-oversight-live\` by default -- because the main checkout holds
merges in flight and lane half-work, and DSH's replacement does not fall back to the code it replaced.

**The button.** The band's `重载插件` calls `POST /oversee/reload`, which:

1. runs `internal/tools/sync-oversight-live.mjs`: it reads the plugin directory out of the pushed line the plugin reads (`origin/integration`, or `origin/develop` without it)
   (`git ls-tree` + `git cat-file`, no worktree, no `stash`), writes it to a temporary directory beside the
   live one, and gates every `.js` with `node --check`, then imports the staged `index.js` and `client.js` in
   a child process. A file that fails stops everything: the temporary directory is removed, the live
   directory is not touched, and the answer carries `file` and `line`;
2. does not restart the plugin: reconciling it in place (`ctx.hmr.reconcileProfile`) took the whole DSH process
   down, every session and subagent with it. The answer says the files are published and asks for a restart
   in the plugin manager (or of DSH), made on purpose;
3. answers with the commit sha the directory came from, which the band shows.

Content decides, not timestamps: when the live directory already holds that commit's bytes, the route
answers `changed: false` and reloads nothing, so a merge that does not touch the plugin never hiccups a
running coordinator.

**What it cannot promise.** DSH's replacement is stop-then-start, and a plugin whose replacement fails to
start does not keep running: its previous code is gone and the route that would report the failure is
inside it. Both gates exist to make that unreachable rather than to report it -- a tree that does not
parse, or whose `index.js` throws while it is evaluated, is refused before the live directory moves. What
is left is `apply()` itself throwing against a real context; when that happens the plugin is down until
DSH restarts, the log line `reload-failed` records why, and `D:\Projects\camel-oversight-live.previous\`
holds the tree that was running before, for a manual restore. The answer is written before the restart
starts, so the wire always carries the commit that was being tried.

**`client.js` still needs a page refresh.** It is a browser module, built and served separately from the
host half: reloading the plugin replaces `index.js` and its routes, not the module the page already holds.
A change to the band -- including this button -- appears after the owner refreshes the page, and a session
sees changed model tools only once it starts afresh.

DSH conventions this plugin depends on: a tool's `render(args, value)` returns content blocks
(`[{ type: 'text', text }]`); `agent.inject` / `followup` / `steer` take a user message
(`{ id, role: 'user', source: { kind: 'user' }, content }`); client components register into slots with
`ctx.slots.inject(name, () => ctx.slots.register({ name, id }, Component))`.

## Keeping the coordinator from drifting

A long session forgets its skill. Three layers keep the standing rules (`internal/collab/rules.md`) in
front of it, each measurable: the rules are part of the claimed session's prompt context at every step
(`promptReach` in `/oversee/state` counts whom the prompt was assembled for); they are injected every
`rulesRefreshMinutes` (60) and right after a claim (what travels is the page up to its first level-2
heading and a line naming where the rest is; past `rulesMaxBytes`, 32 KiB, only a line saying the rules
need cutting travels, because this text is paid on every step); and on sight -- a call to a question tool, or a turn
that ends by asking the owner, is answered with a reminder at once; a tool call that blocks the claimed
session is reported at `blockWarnMinutes` (10) and its turn cancelled at `blockCancelMinutes` (30), queued
messages kept (`blockExempt` lists tool names that may run long).

## When a side drops

Every acknowledgement, message and reminder is kept (and rebuilt from the log at load), so a reader that
lost the stream reconnects with `/oversee/events?since=<ms>` and receives what it missed. The decision-maker's
client adds `client=dm` to its requests; the band shows how long ago the last one came. After `dmOfflineMinutes`
(60) without one, the coordinator is told to carry on without waiting, as an urgent reminder, so the owner also
gets a toast that stays until clicked. With no claim, a session working in the repository is told in its prompt that
the coordinator claims first. The full contingency table is in `internal/collab/SKILL.md`.

## Back-pressure

A backlog worked through in order makes anything newer or more urgent wait behind stale messages, so each
direction has a limit and past it the sender reorganizes. `/oversee/say` refuses a dispatch with `429` once
`queueLimit` (3) unread dispatches sit in the coordinator's queue; a dispatch with `"supersedes": [ids]`
takes those still unread out of the queue (`agent.inbox.remove`) before it is delivered, and reports which
it withdrew and which were already read. `/oversee/state` lists `queuedDispatches`. The plugin's own
messages replace their unread predecessor of the same kind. A reader back after more than five missed
events gets one `missed` summary instead of a replay.

## Self-checks

The plugin's own checks live beside it and are run by hand when the plugin changes, not by the language's test plans: `node internal/tools/camel-oversight/self-check.mjs` runs every `*.test.mjs` beside the plugin in its own process and reports which failed. The checks cover the dispatch rules and their limits, the binding and line reads, the live reload and pushed-reference refresh, the promotion reader and the test-time caps. A single check can still be run on its own, for example `node internal/tools/camel-oversight/stuck.test.mjs`.
