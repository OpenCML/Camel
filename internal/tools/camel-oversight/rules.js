// Copyright (c) the OpenCML Organization
// SPDX-License-Identifier: MIT

// The watch rules: what is checked, when it is news, and how loudly it is said.
//
// A rule reads the measured state and answers null (nothing to say) or an alert. The engine in
// index.js decides delivery from the alert's level:
//   quiet  -- context for the coordinator's next step (`agent.inject`); never wakes it;
//   wake   -- the same while it is running; a new turn when it is idle (`agent.followup`);
//   urgent -- the nearest step (`agent.steer`), whatever it is doing.
// `hold` is how long a condition must last before it is news (a branch that is behind for a minute
// is not a reminder); `cooldown` is how long the same alert stays quiet after it was delivered,
// unless what it says changed.
//
// A number under its limit is not news, so a healthy hour delivers nothing at all: every reminder
// costs the coordinator context, and context is what it runs out of.

const readable = (value) => value && !value.unreadable && !value.unconfigured

// Every text made from a reading says when the reading was taken, in UTC, through these three
// functions: a count or an age ("262 分钟没前进") is a fact of that moment, and whoever reads it later
// has to be able to tell how old it is. A text delivered or shown more than staleAfterMs after its
// reading (twice the beat interval) starts with 旧读数：.
export const readingClock = (at) => new Date(at).toISOString().slice(11, 16)
export const stampReading = (text, at) => `${text}（读于 ${readingClock(at)} UTC）`
export const staleAfterMs = (watchSeconds) => 2 * Math.max(60, watchSeconds) * 1000
export const ageReading = (text, at, now, staleMs) => (now - at > staleMs ? `旧读数：${text}` : text)

// A merge-stage row past its limit whose branches have landed in the integration line: every branch
// found is in it, and at least one was found or has its merge message in the line (a branch deleted
// after it landed). A branch nobody here can find says nothing: a decision maker's `dm/` branches stay
// on its own machine, so "not found" is not "landed".
const landedInMergeStage = (row) => {
    if (row.stage !== '合并' || row.overrun.length === 0) return false
    const branches = row.branches || []
    return branches.every((branch) => !branch.found || branch.inIntegration === true) && branches.some((branch) => branch.found || branch.mergedByMessage)
}

// Which development slots are not at work: the ones with no child bound at all, and the bound ones
// whose child is idle.
export const emptyAndIdle = (lanes, limits) => {
    const devs = (lanes.lanes || []).filter((member) => member.slot === 'dev')
    const empty = Math.max(0, limits.devSlots - devs.length)
    const idle = devs.filter((member) => member.activity !== 'running').map((member) => member.lane || member.name || member.id)
    return `空槽 ${empty} 个${idle.length ? `，闲着的：${idle.join('、')}` : ''}。`
}

// The work a lane could start on and none has: the lines' cards, or, in a tree that has no lines, the items
// in design or development without a hand. Null when neither could be read.
const waitingWork = (lines, items) => {
    if (lines && lines.memo) return { what: '没人做的卡', unit: '张', ids: Object.values(lines.memo).flatMap((one) => one.waiting ?? []) }
    if (!readable(items)) return null
    const rows = items.rows.filter((row) => (row.stage === '设计' || row.stage === '开发') && !(row.hands && row.hands.length > 0))
    return { what: '没人经手的设计、开发事项', unit: '件', ids: rows.map((row) => row.id) }
}
const nameSome = (ids) => `${ids.slice(0, 12).join('、')}${ids.length > 12 ? ' 等' : ''}`

// The share of the host's heap limit in use, or null when the host did not say.
const heapShare = (memory) =>
    memory && memory.heapLimit > 0 && typeof memory.heapUsed === 'number' ? memory.heapUsed / memory.heapLimit : null
const heapLine = (memory, share) => {
    const gb = (n) => (n / 2 ** 30).toFixed(1)
    const top = (memory.sessions || []).map((one) => `${String(one.id).slice(-8)}（${one.events} 个事件）`).join('、')
    return `DSH 的 JS 堆已用 ${gb(memory.heapUsed)}/${gb(memory.heapLimit)} GB（${Math.round(share * 100)}%），事件最多的会话：${top || '无'}；插件自己只占 ${memory.plugin ? `${memory.plugin.tailEntries} 条尾巴、${memory.plugin.streams} 条推送流` : '读不到'}。`
}

export const RULES = [
    {
        id: 'branch-gate',
        level: 'quiet',
        hold: 0,
        cooldown: 60,
        check: ({ m, limits }) => {
            const b = readable(m.branches) && m.branches
            // A reading, not a stop: how many lanes wait to be merged, against the count past which
            // merging them is mostly conflict resolution. Opening a branch is not held back by it --
            // the backlog is worked off by merging, and a slow queue is reported by merge-stalled.
            if (!b || b.unmerged <= limits.unmerged) return null
            return {
                // The news is that the count is past the line, not each count while it stays there.
                key: 'crossed',
                text: `未合车道分支 ${b.unmerged}（线 ${limits.unmerged}）：积压靠合并消化，照常开枝。`,
            }
        },
    },
    {
        id: 'merge-stalled',
        level: 'urgent',
        hold: 0,
        cooldown: 60,
        check: ({ m, limits }) => {
            const b = readable(m.branches) && m.branches
            if (!b || !b.oldest || b.oldest.hours <= limits.maxWaitHours) return null
            return {
                key: b.oldest.branch,
                text: `合并跟不上：车道枝 ${b.oldest.branch} 交回后已等 ${b.oldest.hours.toFixed(1)} 小时（上限 ${limits.maxWaitHours}）。合并位先读、合它，或按四问判了它；不停派新车道。`,
            }
        },
    },
    {
        id: 'branch-stale',
        level: 'quiet',
        hold: 0,
        cooldown: 60,
        check: ({ m, limits }) => {
            const b = readable(m.branches) && m.branches
            if (!b || !Array.isArray(b.rows)) return null
            const stale = b.rows.filter((row) => row.behind !== null && row.behind > limits.maxBehind)
            if (stale.length === 0) return null
            const names = stale.map((row) => `${row.branch}（落后 ${row.behind}）`).join('、')
            return {
                key: stale.map((row) => row.branch).sort().join(','),
                text: `落后 integration 超过 ${limits.maxBehind} 笔的车道分支：${names}。还在做的换底到尖端；没人做的按存档后删的规矩判。不挡新车道。`,
            }
        },
    },
    {
        // A lane's delivery is one item's clean history (rule 31): many commits of its own are the
        // intermediate states of the work, which the owner folds before handing back. Only the
        // branch's own commits count (`ahead` is measured against integration and develop, by patch,
        // without merges), so what it merged in from others does not.
        id: 'branch-noisy',
        level: 'quiet',
        hold: 0,
        cooldown: 120,
        check: ({ m, limits }) => {
            const b = readable(m.branches) && m.branches
            if (!b || !Array.isArray(b.deliveries)) return null
            // Only branches that touch code are judged: a branch of pages, reports and records is
            // delivered as it is.
            const noisy = b.deliveries.filter((row) => row.code && row.ahead >= limits.maxAhead)
            if (noisy.length === 0) return null
            const names = noisy.map((row) => `${row.branch}（${row.ahead} 笔）`).join('、')
            return {
                key: noisy.map((row) => row.branch).sort().join(','),
                text: `比 integration 多出 ${limits.maxAhead} 笔以上自己提交的车道分支：${names}。整理（camel-lane 第 6 节，同一件事的中间态合成一两笔）在读数之前做；读数已经做过的分支原样进批，不为笔数压枝。不挡新车道。`,
            }
        },
    },
    {
        // The standing slots are not full while an item that is being designed or built has nobody on
        // it. Judged by the items, not by a head count: a full set of lanes on the wrong things, or an
        // empty slot with nothing to start, is not what this says. Full slots, or no unattended item,
        // say nothing.
        id: 'lanes-below',
        level: 'wake',
        // A lane hands back and its slot should be refilled in the same turn; ten minutes of grace and a
        // half-hour silence let a whole lane-load drain away between reminders.
        hold: 2,
        cooldown: 10,
        check: ({ m, lanes, lines, items, limits }) => {
            const work = waitingWork(lines, items)
            if (!readable(lanes) || !lanes.slots || !work) return null
            const dev = lanes.slots.dev
            if (dev.running >= limits.devSlots) return null
            const b = readable(m.branches) && m.branches
            if (b && b.unmerged > limits.unmerged) return null
            const ids = work.ids
            if (ids.length === 0) return null
            return {
                key: ids.slice().sort().join(','),
                text: `开发槽在跑 ${dev.running}/${limits.devSlots}（缓冲车道不计入）。${emptyAndIdle(lanes, limits)}${work.what} ${ids.length} ${work.unit}：${nameSome(ids)}。当轮按线的次序派车道，用 oversight_bind 绑上并写明 card。`,
            }
        },
    },
    {
        // A child that runs but fills no slot, because no binding row names it (the row's holder is gone,
        // or it was never written): the development count then reads lower than what is running, and
        // the panel looks idle. Only a lasting state is said, once in a while.
        id: 'lanes-unbound',
        level: 'quiet',
        hold: 10,
        cooldown: 60,
        check: ({ lanes }) => {
            if (!readable(lanes) || !Array.isArray(lanes.lanes)) return null
            const loose = lanes.lanes.filter((member) => member.bound === false && member.activity === 'running')
            if (loose.length === 0) return null
            const names = loose.map((member) => member.name || member.id)
            return {
                key: names.slice().sort().join(','),
                text: `在跑未绑 ${loose.length} 个：${names.slice(0, 8).join('、')}${names.length > 8 ? ' 等' : ''}。它们不计入任何槽，开发槽的数会偏低；用 oversight_bind 补上 slot、lane 与 item。`,
            }
        },
    },
    {
        // An item in the merge stage past its limit whose branches are all in the integration line (or
        // gone, because the branch was deleted after landing) is not stuck on the merge: the stage was
        // never moved on. That is read from git, so it is not asked of anyone to record twice.
        id: 'item-landed',
        level: 'quiet',
        hold: 0,
        cooldown: 120,
        check: ({ items }) => {
            if (!readable(items)) return null
            const landed = items.rows.filter(landedInMergeStage)
            if (landed.length === 0) return null
            const ids = landed.map((row) => row.id).sort()
            return {
                key: ids.join(','),
                text: `已合入、阶段没转 ${landed.length} 件：${ids.join('、')}。写验收读数后转验收或完成。`,
            }
        },
    },
    {
        id: 'item-overrun',
        level: 'wake',
        hold: 0,
        cooldown: 120,
        check: ({ items }) => {
            if (!readable(items)) return null
            const late = items.rows.filter((row) => row.overrun.length > 0 && !landedInMergeStage(row))
            if (late.length === 0) return null
            const ids = late.map((row) => row.id).sort()
            return {
                // The set of overdue items is the news; the same set stays quiet for the cooldown.
                key: ids.join(','),
                text: `事项超过停留上限 ${late.length} 件：${late.map((row) => `${row.id}（${row.stage}：${row.overrun.join('；')}）`).join('、')}。逐件催办或改判：交回了就推合并，没人做就派人，方案变了写进 history.md。`,
            }
        },
    },
    {
        // An item in development that the binding table says nobody holds: the lane was never bound (the
        // row is missing, stale, or has no item), or it finished without patching the item, and either way
        // the table reads as work in flight with no hand on it. The item table is the only place this is
        // visible, so it is said here rather than left to whoever reads the panel.
        id: 'item-unattended',
        level: 'wake',
        hold: 0,
        cooldown: 120,
        check: ({ items }) => {
            if (!readable(items)) return null
            const loose = items.rows.filter((row) => row.stage === '开发' && Array.isArray(row.hands) && row.hands.length === 0)
            if (loose.length === 0) return null
            const ids = loose.map((row) => row.id).sort()
            return {
                key: ids.join(','),
                text: `开发中无人经手 ${loose.length} 件：${ids.join('、')}。绑定表里没有车道认领它们（或那一行已过期）：用 oversight_bind 补上 slot、lane 与 item，或把阶段改到实际的样子；没人做的说一句。`,
            }
        },
    },
    {
        // A branch named lane/ or dm/ that no card and no item accounts for is work nobody can find from
        // the lines: either its card was never opened, or the name does not start with the card's number.
        id: 'branch-orphan',
        level: 'quiet',
        hold: 10,
        cooldown: 240,
        check: ({ items }) => {
            if (!readable(items) || !Array.isArray(items.orphans) || items.orphans.length === 0) return null
            const shown = items.orphans.slice(0, 8).join('、')
            return {
                key: items.orphans.join(','),
                text: `没有归属的 lane/、dm/ 分支 ${items.orphans.length} 条：${shown}${items.orphans.length > 8 ? ' 等' : ''}。为它开卡（node scripts/lines.mjs add），或改名到以卡号开头；没人要的按存档后删的规矩判。`,
            }
        },
    },
    {
        // A dispatch waits in the queue until the coordinator's turn ends. A turn kept open by long
        // waits on background jobs holds every dispatch behind it, however urgent; a single call that
        // blocks is caught elsewhere, a chain of shorter waits is caught here.
        id: 'dispatch-stuck',
        level: 'urgent',
        hold: 0,
        cooldown: 20,
        // A message's own age is not the whole wait: a reorganize replaces the unread messages with
        // a new one, so the queue can be young while the turn holding it has run for an hour. The
        // turn's age counts as well, whenever anything is queued behind it.
        check: ({ stuck, limits, target, now }) => {
            const queued = stuck || []
            if (queued.length === 0) return null
            const turnMinutes =
                target && target.status === 'running' && typeof target.since === 'number' ? Math.floor((now - target.since) / 60_000) : 0
            const oldest = Math.max(...queued.map((entry) => entry.minutes))
            if (oldest < limits.stuckMinutes && turnMinutes < limits.stuckMinutes) return null
            return {
                key: 'stuck',
                text: `${queued.length} 条派工排在你这一轮之后没送到（${queued.map((e) => `${e.id} ${e.minutes} 分钟`).join('、')}${turnMinutes >= limits.stuckMinutes ? `；这一轮已跑 ${turnMinutes} 分钟` : ''}）。后台任务留着跑，结束这一轮；读数好了推送会叫醒你（铁律：你只做判断，不在会话里久等）。`,
            }
        },
    },
    {
        // A turn that ends on a promise or on waiting for someone's nod: the session goes idle and the
        // promised work waits for a message that may never come (the author: it says it will do
        // something, ends the turn, and moves on to the next message instead).
        id: 'promise-at-turn-end',
        level: 'wake',
        hold: 2,
        cooldown: 20,
        check: ({ lastTurn, target, now }) => {
            if (!lastTurn || lastTurn.aborted || !target || target.status === 'running') return null
            if (now - lastTurn.at > 60 * 60_000) return null
            const tail = lastTurn.text.trim().slice(-600)
            const PROMISE = /(我会|我将|我这就|我马上|接下来我|下一步我|随后|稍后|落地后|跑完后|合完后|推完后|之后再|再推|再合|等[^。\n]{0,24}(后|再|完)|待[^。\n]{0,16}再|你说一声|不说我就|等你|你点头)/
            const m = PROMISE.exec(tail)
            if (!m) return null
            const sentence = tail.slice(Math.max(0, tail.lastIndexOf('。', m.index) + 1), Math.min(tail.length, m.index + 60)).replace(/\s+/g, ' ').trim()
            return {
                key: String(lastTurn.at),
                text: `你上一轮结束在一句承诺或等待上：「${sentence}」。不要以"我会…/等…再…"结束一轮：能做的这一轮就做；要等读数就起后台任务，写明在等什么、完成时由谁叫醒你；做不了的记进 backlog 一行。不等负责人点头（铁律：不问、不等）。`,
            }
        },
    },
    {
        id: 'unacked',
        level: 'wake',
        hold: 0,
        cooldown: 30,
        check: ({ unacked }) => {
            if (unacked.length === 0) return null
            return {
                key: unacked.join(','),
                text: `决策者的派工超过 20 分钟没有回执：${unacked.join('、')}。用 oversight_ack 回执（taken / declined 写理由 / done 写提交）。`,
            }
        },
    },
    {
        id: 'develop-stalled',
        level: 'quiet',
        hold: 0,
        cooldown: 30,
        check: ({ m, lanes, limits }) => {
            // With an integration branch, lanes land there and develop follows on promotion: the branch
            // that stalls when the merge seats stall is integration; develop is late by design.
            const i = readable(m.integration) && !m.integration.absent && m.integration
            const d = i || (readable(m.develop) && m.develop)
            const name = i ? 'integration' : 'develop'
            if (!d || d.ageMinutes <= limits.developStallMinutes) return null
            if (!readable(lanes) || !lanes.slots || lanes.slots.dev.running === 0) return null
            return {
                key: d.head,
                text: `${name} ${d.ageMinutes} 分钟没有前进（${d.head}），而有 ${lanes.slots.dev.running} 条开发车道在跑。问合并位在等什么；交回的车道排进合并队列，排着的多就多开合并位。`,
            }
        },
    },
    {
        // Promotion: develop is advanced from integration after a full fast-layer run. Late by design,
        // but not without end.
        id: 'promotion-due',
        level: 'quiet',
        hold: 0,
        cooldown: 60,
        check: ({ m, limits }) => {
            const i = readable(m.integration) && !m.integration.absent && m.integration
            const d = readable(m.develop) && m.develop
            if (!i || !d || i.developBehind === 0 || d.ageMinutes <= limits.promotionMinutes) return null
            return {
                key: i.head,
                text: `develop 落后 integration ${i.developBehind} 笔、上次前进在 ${d.ageMinutes} 分钟前：若上一趟晋级没被拒，在 integration 尖端起一趟（promote 自己比读数、按闸门决定发不发）；若上一趟因新增崩溃被拒，先修那条崩溃，不为发布重跑碰运气。`,
            }
        },
    },
    {
        // A red the newest promotion added: fixed, or the merge that brought it reverted. Until one of
        // the two happens nothing else on the line is judged against a clean table, so the clock is
        // the point of the reminder -- and two hours of it is the emergency, not a nudge.
        id: 'unfixed-new-red',
        level: 'urgent',
        hold: 0,
        cooldown: 60,
        check: ({ m, limits }) => {
            const read = m.newReds
            if (!read) return null
            if (read.unreadable) {
                return {
                    key: 'unreadable',
                    text: `晋级新红读不出来（${read.unreadable}）：要么补读数，要么查清为什么 integration 上没有两张可比的晋级表。`,
                }
            }
            // Which line was read and which table answered: the numbers above are only as good as the
            // table they came from, and a reader that fetched nothing would look the same.
            const from = read.read ? `（读 ${(read.tables || [])[0] || 'the red table'} @ ${read.read}）` : ''
            if (!read.reds || read.reds.length === 0) return null
            if (read.sinceMinutes === null) {
                return {
                    key: `p${read.promotion}`,
                    text: `晋级 ${read.promotion} 新增红 ${read.reds.length} 条${from}，但那张表落进 integration 的时刻读不出来：查一下它是什么时候落的。`,
                }
            }
            if (read.sinceMinutes <= limits.unfixedRedMinutes) return null
            const names = read.reds
                .slice(0, 5)
                .map((row) => `${row[0]}\t${row[1]}`)
                .join('；')
            return {
                key: `p${read.promotion}-${read.reds.length}`,
                text:
                    `晋级 ${read.promotion} 出的新红已经站了 ${read.sinceMinutes} 分钟（起算：那张表落进 integration 的时刻），` +
                    `${read.reds.length} 条：${names}。两小时内既没修好也没撤回，就报决策者：` +
                    `用 scripts/bisect-merge.mjs 在那 ${read.mergesSince} 笔合并里二分出那一笔，报它的 sha、红名和起算时刻；` +
                    '修不动就 revert -m 1 那一笔。',
            }
        },
    },
    {
        // The owner's rules change when the owner says so, and the commit that changes them names the rule
        // it changes (an id registered in owner-rules.md). A change without the line is a lane editing the
        // constraints on itself, which nobody ordered; one that only moves an import changes no rule.
        id: 'owner-rule-change',
        level: 'urgent',
        hold: 0,
        cooldown: 60,
        check: ({ m, limits }) => {
            const read = readable(m.ownerRuleChange) && m.ownerRuleChange
            if (!read || read.none) return null
            if (read.unreadable) {
                return { key: 'unreadable', text: `owner-rules 的最新改动读不出来（${read.unreadable}）：补一次读数。` }
            }
            if (read.marked || read.importsOnly) return null
            if (read.ageMinutes === null || read.ageMinutes > limits.ownerRuleMinutes) return null
            return {
                key: read.sha,
                text:
                    `integration 上 ${read.sha.slice(0, 12)}（${read.ageMinutes} 分钟前，${read.subject}）改了 owner-rules，` +
                    '提交里却没有 "Owner-Rule-Change: <规则编号>" 行：这是负责人的规矩，改它要在提交里写明改的是 owner-rules.md 登记的哪一条（派工号不算）。',
            }
        },
    },
    {
        id: 'fsh-dev-ahead',
        level: 'quiet',
        hold: 30,
        cooldown: 60,
        check: ({ m }) => {
            const f = readable(m.fshDev) && m.fshDev
            if (!f || !f.notLanded) return null
            return {
                key: f.head,
                text: `fsh-dev 有 ${f.notLanded} 笔还没合进 integration（${f.head}）：决策者的原则、计划或答复还没进施工树。整枝合 fsh-dev。`,
            }
        },
    },
    {
        // A standing line that stands still, a lane working on something its binding does not say, and
        // line files that do not read. What stopped means is lines.js's.
        id: 'lines',
        level: 'wake',
        hold: 0,
        cooldown: 60,
        check: ({ lines }) => {
            if (!lines) return null
            const found = [...(lines.halted || [])].map(([id, why]) => ({ key: `halted:${id}:${JSON.stringify(lines.memo[id])}`, text: `常驻线停着：${why}` }))
            if (lines.error) found.push({ key: `error:${lines.error}`, text: `线与卡的文件读不通，沿用上一次读到的：${lines.error}` })
            const loose = (lines.strays || []).map((one) => one.text)
            if (found.length === 0 && loose.length === 0) return null
            const key = [...found.map((one) => one.key), ...(lines.strays || []).map((one) => one.key)].join(' ')
            return { key, text: [...found.map((one) => one.text), ...loose].join('\n'), tells: found }
        },
    },
    {
        // Changes a build never reads land by themselves (scripts/fast-lane.mjs). This speaks up when
        // the passes stop, when a pass cannot work, and when a branch does not get through.
        id: 'fast-lane',
        level: 'wake',
        hold: 0,
        cooldown: 60,
        check: ({ m, now }) => {
            const lane = readable(m.fastLane) && m.fastLane
            if (!lane) return null
            const found = []
            const quiet = Math.floor((now - lane.at) / 60_000)
            if (lane.landing && quiet >= 60) found.push({ key: `long:${lane.at}`, text: `快车道合 ${lane.landing} 已 ${quiet} 分钟没有结果：看它的日志，多半在等构建机的槽位。` })
            if (!lane.landing && quiet >= 10) found.push({ key: `down:${lane.at}`, text: `快车道已 ${quiet} 分钟没有跑过一趟：重新起 \`node scripts/fast-lane.mjs --seat ${lane.seat} --watch\`。` })
            if (lane.error) found.push({ key: `error:${lane.error}`, text: `快车道跑不动：${lane.error}` })
            for (const [name, row] of Object.entries(lane.branches || {})) {
                if (row.outcome === 'needs-build') found.push({ key: `build:${name}@${row.sha}`, text: `${name}@${row.sha.slice(0, 10)} 改了构建要用的文件，快车道不收：放进合并位的下一批。` })
                if (row.outcome === 'failed') found.push({ key: `${name}@${row.sha}`, text: `快车道合不进 ${name}@${row.sha.slice(0, 10)}：${row.why}` })
            }
            if (found.length === 0) return null
            return { key: found.map((one) => one.key).join(' '), text: found.map((one) => one.text).join('\n'), tells: found }
        },
    },
    {
        id: 'backlog-stale',
        level: 'quiet',
        hold: 0,
        // The list is long when the backlog is behind, and repeating it hourly says nothing new: the
        // reminder names the count and the oldest few, and comes back when the count grows or after four
        // hours.
        cooldown: 240,
        check: ({ m, now, limits }) => {
            if (!readable(m.backlog)) return null
            // A row recorded under its own id and again under the item it belongs to is named once,
            // by the id written in the table.
            const seen = new Set()
            const stale = [...m.backlog.entries()]
                .filter(([, row]) => row.doing && row.updated !== null && now - row.updated > limits.staleMinutes * 60_000)
                .filter(([, row]) => !seen.has(row) && seen.add(row))
                .sort((a, b) => a[1].updated - b[1].updated)
            if (stale.length === 0) return null
            const shown = stale.slice(0, limits.staleShown).map(([id, row]) => `${id}（${Math.round((now - row.updated) / 3_600_000)} 小时）`)
            const more = stale.length > shown.length ? `等` : ``
            return {
                // A bucket of five: a few rows coming and going does not make it news again.
                key: String(Math.ceil(stale.length / 5)),
                text: `backlog 里「在做」超过 ${limits.staleMinutes / 60} 小时没更新的有 ${stale.length} 条，最久的是 ${shown.join('、')}${more}。逐条处理：卡住的标卡住并写原因，做完或作废的收掉，还在做的更新时间——backlog 只放手上真有的活。`,
            }
        },
    },
    {
        // The main checkout belongs to the owner. A branch the tools make (a lane's, a seat's, a trial
        // revert) standing there, or a file written there, is a lane that resolved a path against the
        // wrong directory; the owner names neither his branches nor his edits this way, so the first is
        // news at once, and changes on develop are news when they outlast a short hold.
        id: 'main-checkout-touched',
        level: 'wake',
        hold: 5,
        cooldown: 30,
        check: ({ m, mentioning }) => {
            const c = readable(m.checkout) && m.checkout
            if (!c) return null
            if (/^(lane|seat|trial|b|meta)\//.test(c.head)) {
                return {
                    key: `branch:${c.head}`,
                    text: `主检出 ${c.path} 被切到了工作分支 ${c.head}：是哪条车道（看主检出的 reflog），让它切回 develop、实验一律放进自己的工作树。主检出是负责人的，只在干净地停在 develop 上时被快进。`,
                }
            }
            if (c.head === 'develop' && c.dirty > 0) {
                const paths = (c.paths || []).join('、')
                const suspects = typeof mentioning === 'function' ? mentioning(c.paths || []) : []
                const named = suspects.length > 0
                    ? `最近一小时的工具调用里提到这些文件的会话：${suspects.map((one) => `${one.who}（${one.line}）`).join('；')}。`
                    : ''
                return {
                    key: `dirty:${paths}`,
                    text: `主检出 ${c.path} 在 develop 上有 ${c.dirty} 处未提交改动${paths ? `（${paths}）` : ''}：${named}按路径找到写进来的车道复原（git -C <绝对路径> checkout -- <路径>），写文件一律用绝对路径。若是负责人自己的改动，不动。`,
                }
            }
            return null
        },
    },
    {
        id: 'checkout',
        level: 'quiet',
        hold: 15,
        cooldown: 60,
        // The main checkout is the author's own workspace: nothing is merged, built or tested in it.
        // The only thing asked of the coordinator is to keep it in step with origin/develop while it
        // stands on develop with nothing uncommitted; on another branch, or with changes, it is his.
        check: ({ m }) => {
            const c = readable(m.checkout) && m.checkout
            if (!c || c.head !== 'develop' || c.dirty !== 0 || c.behind === 0) return null
            return {
                key: String(c.behind),
                text: `主检出在 develop 上、没有改动，落后 origin/develop ${c.behind} 笔：fast-forward 合上（只做 git merge --ff-only，不做别的）。`,
            }
        },
    },
    {
        id: 'merged-leftover',
        level: 'quiet',
        hold: 0,
        cooldown: 120,
        check: ({ m, limits }) => {
            const g = readable(m.merged) && m.merged
            if (!g || g.mergedLocal.length <= limits.mergedLocal) return null
            // The repository half of the reading is taken on its own beat, so the count can be older
            // than the panel it sits on; the sentence says how old, and a reader who just cleaned up
            // can tell a count from before the clean-up apart from one after it.
            const age = Number.isFinite(m.at) ? Math.max(0, Math.round((Date.now() - m.at) / 1000)) : null
            const taken = age === null ? '' : `，这一读在 ${age} 秒前`
            return {
                key: String(g.mergedLocal.length),
                text: `已合进 develop 却没删的本地分支 ${g.mergedLocal.length} 条（上限 ${limits.mergedLocal}${taken}），清掉（按清理那条铁律：先确认工作树干净、没有活会话在里面）。`,
            }
        },
    },
    {
        id: 'slot-wait',
        level: 'quiet',
        hold: 0,
        cooldown: 60,
        check: ({ m, limits }) => {
            const p = readable(m.panel) && m.panel
            if (!p || !p.running) return null
            const waiting = p.running.filter((run) => run.queueSeconds !== null && run.queueSeconds > limits.slotWaitMinutes * 60)
            if (waiting.length === 0) return null
            return {
                key: waiting.map((run) => run.worktree).join(','),
                text: `主机上有运行等槽超过 ${limits.slotWaitMinutes} 分钟：${waiting.map((run) => `${run.worktree}（${Math.round(run.queueSeconds / 60)} 分钟）`).join('、')}。看是谁占着槽、是不是该排到后面。`,
            }
        },
    },
    {
        // Pure test time only: the build, the merge and the queue are not counted, only the seconds since
        // the plan began (the runner's own test phase). Each run is also written once to the tell
        // stream, keyed by its run id (see `tells`).
        //
        // The `plan` phase is the limit's unit: the cap the runner enforces (test/tools/run-tests.mjs,
        // TEST_CAP_MINUTES) is a cap on the *layer's* test time, and it stops starting cases when that
        // is used up. The phases after it -- `checks`, the tree probe, the scratch removal -- belong to
        // the run, not to the layer, so a run that is in them is not over any limit. Reading the
        // seconds since `planStartedAt` while the run stood in a later phase reports a layer as
        // minutes over a cap when it took well under it and the run itself finished inside the cap:
        // the whole-run elapsed is then read as the layer's time. So: only the `plan` phase is
        // judged; the run's own elapsed is shown beside it as context and decides nothing, and a run
        // that has left `plan` is not reported by this rule at all.
        id: 'test-time-over',
        level: 'urgent',
        hold: 0,
        cooldown: 24 * 60,
        check: ({ m, limits }) => {
            const p = readable(m.panel) && m.panel
            if (!p || !p.running) return null
            const limitOf = { merge: limits.mergeTestMinutes, promote: limits.promoteTestMinutes }
            const kindName = { merge: '合并', promote: '晋级' }
            const over = p.running.filter(
                (run) =>
                    limitOf[run.kind] &&
                    // The layer's own phase. `checks` and the tail are part of the run and not of the
                    // layer, so standing in them is not standing over this limit.
                    run.phase === 'plan' &&
                    run.testSeconds !== null &&
                    run.testSeconds > limitOf[run.kind] * 60,
            )
            if (over.length === 0) return null
            const line = (run) => {
                const context = [
                    run.buildSeconds !== null && run.buildSeconds !== undefined ? `构建 ${run.buildSeconds} 秒` : null,
                    run.queueSeconds !== null && run.queueSeconds !== undefined ? `排队 ${run.queueSeconds} 秒` : null,
                    // Beside the layer's time, never in it: the run's clock from its start.
                    run.runSeconds !== null && run.runSeconds !== undefined ? `整趟 ${Math.round(run.runSeconds / 60)} 分钟` : null,
                ].filter(Boolean)
                const name = [run.worktree, run.branch].filter(Boolean).join(' / ') || run.runId
                const minutes = (seconds) => (Math.round((seconds / 60) * 10) / 10).toFixed(1).replace(/\.0$/, '')
                return `${kindName[run.kind]}读数的层测试 ${name} 已跑 ${minutes(run.testSeconds)} 分钟，超过 ${limitOf[run.kind]} 分钟的上限${context.length ? `（供参考、都不计入层测试：${context.join('，')}）` : ''}`
            }
            return {
                key: over.map((run) => run.runId || run.worktree).sort().join(','),
                text: `${over.map(line).join('；')}。看它卡在哪个计划、是不是该截断或另行安排。`,
                tells: over.map((run) => ({ key: run.runId || run.worktree, text: `${line(run)}。` })),
            }
        },
    },
    {
        // The runner ended a run at its test-time cap, or a full-tier or stress run was started on
        // approval: either way it is written to the tell stream, once per run.
        id: 'run-flagged',
        level: 'urgent',
        hold: 0,
        cooldown: 24 * 60,
        check: ({ m, limits }) => {
            const p = readable(m.panel) && m.panel
            if (!p || !Array.isArray(p.flagged) || p.flagged.length === 0) return null
            const tells = []
            for (const run of p.flagged) {
                const name = [run.worktree, run.branch].filter(Boolean).join(' / ') || run.runId
                if (run.capped) {
                    tells.push({ key: `${run.runId}:capped`, text: `测试运行超过 ${limits.testCapMinutes} 分钟已截断：${name}，未跑 ${run.cappedUnrun} 项` })
                }
                if (run.approvedBy) {
                    tells.push({ key: `${run.runId}:approved`, text: `经批准的全量层或压力测试运行已开始：${name}（${run.approvedBy}）` })
                }
            }
            if (tells.length === 0) return null
            return { key: tells.map((t) => t.key).sort().join(','), text: tells.map((t) => t.text).join('；') + '。', tells }
        },
    },
    {
        id: 'index-lock',
        level: 'wake',
        hold: 0,
        cooldown: 15,
        check: ({ m }) => {
            const lock = m.indexLock
            if (!lock || lock.unreadable || lock.ageSeconds <= 120) return null
            return {
                key: String(Math.floor(lock.ageSeconds / 600)),
                text: `主检出的 .git/index.lock 已存在 ${Math.round(lock.ageSeconds / 60)} 分钟：合并都会失败。用 scripts/check-index-lock.mjs 看是谁持有——先找那个只读的后台程序（git 面板补丁是否被更新覆盖：internal/tools/patches/），别怪合并；确认没有 git 进程在用再删锁文件。`,
            }
        },
    },
    {
        id: 'fetch-failed',
        level: 'quiet',
        hold: 10,
        cooldown: 60,
        check: ({ m }) => {
            if (!m.fetched || !m.fetched.unreadable) return null
            return { key: m.fetched.unreadable, text: `git fetch 失败（${m.fetched.unreadable}）：本轮所有读数都建在没刷新的引用上，读不到不等于没变化。` }
        },
    },
    {
        // A coordinator idle while its lanes run is waiting on their reports, which is its job. Idle with
        // no lane running and work open -- after a restart, or when the last lane has just finished --
        // nothing moves at all, and nothing else will start it. Only that is woken: after a few
        // minutes, and again every ten while it lasts, with the items it can start on named. Too few
        // lanes while some run is the lanes-below rule's business, not this one's.
        id: 'coordinator-idle',
        level: 'wake',
        hold: 3,
        cooldown: 10,
        // The work it is pointed at is the lines' cards (internal/work/lines), the one unit of work: the backlog's
        // rows are cards in tables of several shapes, and a count read from them named cards closed weeks
        // ago as open.
        check: ({ target, now, lanes, lines, items, limits }) => {
            const work = waitingWork(lines, items)
            if (!target || target.status !== 'idle' || !work) return null
            if (readable(lanes) && lanes.slots && lanes.slots.dev.running > 0) return null
            const ids = work.ids
            if (ids.length === 0) return null
            const minutes = target.since ? Math.round((now - target.since) / 60_000) : null
            return {
                key: 'idle',
                text: `协调者会话空闲${minutes !== null ? ` ${minutes} 分钟` : ''}，没有车道在跑，${work.what} ${ids.length} ${work.unit}：${nameSome(ids)}。按线的次序补派车道（开发槽 ${limits.devSlots} 条）；催合并、跑闸门。不等人。`,
            }
        },
    },
    {
        // The host keeps every session's history in its own heap, and reaching the heap limit stops
        // the host with every session in it. Two thresholds: at the first the coordinator learns what
        // frees memory and what does not; at the second the owner chooses a moment to restart.
        id: 'host-memory',
        level: 'wake',
        hold: 0,
        cooldown: 60,
        check: ({ memory }) => {
            const share = heapShare(memory)
            if (share === null || share < 0.7 || share >= 0.85) return null
            return {
                key: 'rising',
                text: `${heapLine(memory, share)}到顶整个 DSH 连同所有会话一起崩。结束已经交回、不再复用的会话，看下一次心跳这个数回不回落：回落就说明结束会话能放内存，记进 backlog；不回落就 oversight_tell 决策者，由负责人找空当重启 DSH。`,
            }
        },
    },
    {
        // Urgent so the owner sees it: an urgent reminder is a toast that stays until it is clicked.
        id: 'host-memory-high',
        level: 'urgent',
        hold: 0,
        cooldown: 30,
        check: ({ memory }) => {
            const share = heapShare(memory)
            if (share === null || share < 0.85) return null
            return {
                key: 'high',
                text: `${heapLine(memory, share)}快到顶了：车道把手上的改动提交到自己的枝上，负责人找空当重启 DSH（启动时加大上限：$env:NODE_OPTIONS = "--max-old-space-size=16384"），不要等它自己崩。`,
            }
        },
    },
    {
        id: 'decision-maker-offline',
        // Urgent so the owner sees it: an urgent reminder is a toast that stays until it is clicked.
        level: 'urgent',
        hold: 0,
        cooldown: 120,
        check: ({ dmLastSeen, now, limits }) => {
            if (!dmLastSeen || now - dmLastSeen < limits.dmOfflineMinutes * 60_000) return null
            const minutes = Math.round((now - dmLastSeen) / 60_000)
            return {
                key: 'offline',
                text: `决策者 ${minutes} 分钟没有连上通道（可能掉线或在重启）。照 backlog 与铁律继续，不等他：回执与 oversight_tell 都记在日志里，他回来会补读；原则问题照写问题页、按默认建议开工。`,
            }
        },
    },
    {
        id: 'day-end',
        level: 'wake',
        hold: 0,
        cooldown: 20 * 60,
        check: ({ now, limits }) => {
            const d = new Date(now)
            const minutes = d.getHours() * 60 + d.getMinutes()
            if (minutes < limits.dayEndMinutes) return null
            return {
                key: d.toDateString(),
                text: '收工：在合并后的 develop 上跑一轮 GitHub Actions，读数写进车道的合并说明（论文读数归档到 Camel-Archive；`internal/reports/` 自 2026-12-05 起只存晋级记录）；红的逐条进 backlog。',
            }
        },
    },
    {
        id: 'tool-version-skew',
        level: 'wake',
        hold: 0,
        cooldown: 300,
        check: ({ m }) => {
            const v = readable(m.toolVersion) && m.toolVersion
            if (!v || !v.tree || !v.installed || v.tree === v.installed) return null
            return {
                key: String(v.tree).slice(0, 12),
                text: `树里的 ${v.file || 'host-slots.sh'} 与已装版本不同：树 ${String(v.tree).slice(0, 12)}、已装 ${String(v.installed).slice(0, 12)}（\`D-1202-579\`）。run 会照样用已装那份并打一行说明；让合并位按尖 install，或让车道合到安装那一尖。`,
            }
        },
    },
]

export const DEFAULT_LIMITS = {
    // A session has at most sixteen teammates, and two of them are the merge seats.
    devSlots: 14,
    unmerged: 40,
    maxWaitHours: 12,
    maxBehind: 100,
    maxAhead: 8,
    mergedLocal: 20,
    developStallMinutes: 25,
    staleMinutes: 120,
    promotionMinutes: 120,
    // How long a red the newest promotion found may stay unfixed before it is an emergency: two hours.
    unfixedRedMinutes: 120,
    // How long a change to the owner's rules without the order line is still worth an emergency: a
    // change older than half a day is history, and the reminder would be about nothing anybody can fix.
    ownerRuleMinutes: 720,
    staleShown: 5,
    slotWaitMinutes: 30,
    // Pure test-phase minutes a merge reading and a promotion reading may run before the alert, and
    // the cap the runner itself enforces (test/tools/run-tests.mjs, TEST_CAP_MINUTES).
    mergeTestMinutes: 15,
    promoteTestMinutes: 30,
    testCapMinutes: 30,
    dmOfflineMinutes: 60,
    stuckMinutes: 15,
    dayEndMinutes: 23 * 60 + 30,
}

export const LEVELS = { quiet: 0, wake: 1, urgent: 2 }
