// Copyright (c) the OpenCML Organization
// SPDX-License-Identifier: MIT

// The acts around the program of film.js: why a recording is not enough, and what follows when the program is the graph.
// They share one grammar with it: a value is a cell, the area of its mark is its size, a hollow mark is negative, and
// light goes where the computation goes.

// ---- drawing ----

const look = (x, y, across, yaw = 0, pitch = 0, mid = 470) => (view = { x, y, d: across * 1.5, k: 1920 * 1.5, cy: Math.cos(yaw), sy: Math.sin(yaw), cp: Math.cos(pitch), sp: Math.sin(pitch), mid });
// the value among [time, value...] keys at t, each key reached d seconds after its time
const keyed = (t, d, keys) => keys.reduce((at, [k, ...to]) => (at ? at.map((v, i) => mix(v, to[i], inout(ramp(t, k, k + d)))) : to), null);
function ruled() {
    for (let i = -10; i <= 26; i++) stroke((u) => [i * 10, mix(-90, 130, u)], 0, 1, '#1b1b1c', 1);
    for (let i = -9; i <= 13; i++) stroke((u) => [mix(-100, 260, u), i * 10], 0, 1, '#1b1b1c', 1);
}
const both = (fn) => { for (const g of [c, glow]) fn(g); };
function frame(x0, y0, x1, y1, color, width = 4, z = 0, e = 1) {
    for (const [a, b, p, q] of [[x0, y0, x1, y0], [x1, y0, x1, y1], [x1, y1, x0, y1], [x0, y1, x0, y0]]) stroke((u) => [mix(a, p, u), mix(b, q, u), z], 0, e, color, width);
}
// a link between two points, leaving and arriving level
function link([ax, ay], [bx, by], z = 0) {
    const way = Math.sign(bx - ax) || 1, bend = Math.max(1.5, Math.abs(bx - ax) * 0.5) * way;
    return (u) => {
        const n = 1 - u, k0 = n * n * n, k1 = 3 * n * n * u, k2 = 3 * n * u * u, k3 = u * u * u;
        return [k0 * ax + k1 * (ax + bend) + k2 * (bx - bend) + k3 * bx, (k0 + k1) * ay + (k2 + k3) * by, z];
    };
}
const beam = (path, head, tail = 0.35) => { if (head > 0 && head < 1) both((g) => stroke(path, Math.max(0, head - tail), head, AMBER, g === c ? 7 : 9, g)); };
// one value: a cell, its mark, its name above and its number below
const CELL = 6;
function one(x, y, { z = 0, value = null, fresh = 0, name = '', number = null, shown = 1, hot = 0, scale = 7, quiet = false } = {}) {
    const h = (CELL / 2) * shown;
    if (h <= 0) return;
    quad(x - h, y - h, x + h, y + h, quiet ? '#19191a' : '#262524', z);
    if (value !== null) {
        const m = h * 0.86 * Math.sqrt(clamp(Math.abs(value) / scale, 0.02, 1)), color = fresh > 0 ? blend(BONE, AMBER, fresh) : BONE;
        quad(x - m, y - m, x + m, y + m, color, z);
        if (value < 0) quad(x - m * 0.62, y - m * 0.62, x + m * 0.62, y + m * 0.62, INK, z);
        if (fresh > 0.6) quad(x - m, y - m, x + m, y + m, AMBER, z, glow);
    }
    if (hot > 0) frame(x - h - 0.7, y - h - 0.7, x + h + 0.7, y + h + 0.7, rgba(AMBER, hot), 4, z);
    if (shown < 1) return;
    if (name) lay(name, x - 3, y - 4.4, 2.7, quiet ? '#5b5751' : hot > 0 ? AMBER : BONE, 'mono', z);
    if (number !== null) lay(number, x - 3, y + 5.8, 1.9, DIM, 'mono', z);
}
const figure = (v) => (Number.isInteger(+v.toFixed(3)) ? String(Math.round(v)) : String(+v.toFixed(3))).replace('-', '−');
// a line of code that is typed or fades, centred at the top
function header(s, t, at, px = 54, y = 130) {
    const e = out(ramp(t, at, at + 0.4)), w = s.length * ADV * px;
    c.globalAlpha = e;
    code(s, 960 - w / 2, y, px, () => BONE);
    c.globalAlpha = 1;
}

// ---- 2: why what waits for what matters ----

// the shape of attention alone; the last one feeds nothing
const SHAPE = { x: [0, 0, 0], q: [22, -16, 1], k: [22, 0, 1], v: [22, 16, 1], t: [42, 0, 2], d: [60, -10, 3], s: [78, -10, 4], m: [96, -10, 5], o: [114, 4, 6], u: [96, 20, 4.4] };
const JOINS = ['xq', 'xk', 'xv', 'kt', 'qd', 'td', 'ds', 'sm', 'mo', 'vo', 'vu'];
function needs(t) {
    ground(INK);
    look(57, 2, 140, 0, 0);
    ruled();
    const AT = { on: 27.9, back: 30.3, drop: 32.9 }, dropped = inout(ramp(t, AT.drop + 0.1, AT.drop + 0.8));
    const drawn = (n) => out(ramp(t, 24.9 + SHAPE[n][2] * 0.14, 25.5 + SHAPE[n][2] * 0.14)), slip = (n) => (n === 'u' ? dropped : 0);
    for (const [a, b] of JOINS) {
        const [ax, ay, sa] = SHAPE[a], [bx, by, sb] = SHAPE[b], path = link([ax + 3.7, ay], [bx - 3.7, by]), k = 1 - slip(b);
        stroke(path, 0, Math.min(drawn(b), k), '#8d887e', 3);
        const go = ramp(t, AT.on + sa * 0.27, AT.on + sb * 0.27), home = ramp(t, AT.back + (6 - sb) * 0.24, AT.back + (6 - sa) * 0.24);
        beam(path, go);
        if (b !== 'u') beam((u) => path(1 - u), home);
    }
    for (const [n, [x, y, s]] of Object.entries(SHAPE)) {
        const near = (at) => Math.max(0, 1 - Math.abs(t - at - 0.12) / 0.32), hot = Math.max(near(AT.on + s * 0.27), n === 'u' ? 0 : near(AT.back + (6 - s) * 0.24));
        c.globalAlpha = 1 - slip(n);
        one(x, y + slip(n) * 14, { shown: drawn(n), hot, value: t > AT.on + s * 0.27 ? 3 : null, fresh: hot });
        c.globalAlpha = 1;
    }
}

// ---- 3: the recording ----

const LOSS_PY = ['def loss(w, x, y):', '    e = w * x - y', '    if abs(e) < 1:', '        return 0.5 * e * e', '    return abs(e) - 0.5'];
const TAPE = [['w * x', 1], ['- y', 1], ['abs', 2], ['- 0.5', 4]];
const played = (w) => { const m = w * 3, e = m - 6; return [m, e, Math.abs(e), Math.abs(e) - 0.5]; };
function recording(t) {
    ground(INK);
    const AT = { go: 39.3, taken: 42.7, unseen: 45.4, fresh: 48.3, wrong: 49.75 }, px = 58, y0 = 330, pitch = 96, first = played(0), second = played(2.1);
    const steps = [[39.3, 0], [39.8, 1], [40.4, 2], [41.0, 4]], open = out(ramp(t, 34.3, 34.9)), missed = inout(ramp(t, AT.unseen, AT.unseen + 0.7)), taken = inout(ramp(t, AT.taken, AT.taken + 0.5));
    const now = steps.filter(([at]) => t >= at).length - 1;
    if (now >= 0 && t < 42) {
        const [at, l] = steps[now], from = steps[Math.max(0, now - 1)][1];
        c.fillStyle = rgba(AMBER, 1 - ramp(t, 41.6, 42));
        c.fillRect(0, y0 + pitch * mix(from, l, out(ramp(t, at, at + 0.25))) - 62, 1130, 90);
    }
    LOSS_PY.forEach((s, l) => {
        const on = now >= 0 && t < 41.7 && steps[now][1] === l;
        c.globalAlpha = open;
        code(s, 120, y0 + l * pitch, px, () => (on ? INK : l === 3 ? blend(BONE, '#3a3836', Math.max(missed, taken * 0.7)) : taken ? blend(BONE, AMBER, 0.0) : BONE));
        c.globalAlpha = 1;
    });
    // the road never seen: its place on the tape stays an empty outline
    c.lineWidth = 3;
    c.strokeStyle = '#2b2a29';
    const x = 1220, w = 560, top = 210, h = 112, retry = t >= AT.fresh, values = retry ? second : first;
    const tape = out(ramp(t, 38.4, 39));
    c.globalAlpha = tape;
    text(`w = ${retry ? '2.1' : '0'}   x = 3   y = 6`, x, top - 50, 34, retry && t < AT.fresh + 0.7 ? AMBER : DIM);
    c.globalAlpha = 1;
    TAPE.forEach(([op], i) => {
        const at = steps[i][0] + 0.1, again = AT.fresh + 0.35 + i * 0.2, e = out(ramp(t, at, at + 0.3)), y = top + i * h;
        if (e <= 0) return;
        const hot = Math.max(1 - ramp(t, at + 0.15, at + 0.8), retry && t > again ? 1 - ramp(t, again, again + 0.6) : 0, t > AT.taken ? taken * (1 - ramp(t, 44.6, 45.1)) : 0);
        c.fillStyle = blend('#262524', AMBER, hot);
        c.fillRect(x, y, w * e, h - 14);
        if (e < 0.6) return;
        const ink = hot > 0.5 ? INK : BONE, v = retry && t < again ? first[i] : values[i];
        text(op, x + 28, y + 63, 40, ink);
        text(figure(v), x + w - 28, y + 63, 40, ink, 'mono-bold', 'right');
    });
    // the untaken road pointed at: an empty place beside the tape
    if (missed > 0 && t < AT.fresh + 0.2) {
        const a = missed * (1 - ramp(t, AT.fresh - 0.1, AT.fresh + 0.2));
        both((g) => { g.globalAlpha = a * (g === c ? 1 : 0.5); g.strokeStyle = AMBER; g.lineWidth = 4; g.setLineDash([14, 12]); g.strokeRect(120 + 8 * ADV * px - 22, y0 + 3 * pitch - 60, 18 * ADV * px + 44, 88); g.setLineDash([]); g.globalAlpha = 1; });
    }
    // what the program says, against what the recording says
    if (t > AT.wrong - 0.2) {
        const e = out(ramp(t, AT.wrong - 0.2, AT.wrong + 0.2)), y = top + 4 * h + 74, bad = out(ramp(t, AT.wrong + 0.25, AT.wrong + 0.6));
        c.globalAlpha = e;
        text('the recording', x, y, 32, DIM);
        text('−0.2', x + w - 28, y, 54, AMBER, 'mono-bold', 'right');
        text('the program', x, y + 78, 32, DIM);
        text('0.045', x + w - 28, y + 78, 54, BONE, 'mono-bold', 'right');
        c.globalAlpha = 1;
        both((g) => line(x + w - 180, y - 18, x + w - 180 + 170 * bad, y - 18, AMBER, 7, g));
    }
    if (t > 51.35) { c.fillStyle = rgba(INK, ramp(t, 51.35, 51.75)); c.fillRect(0, 0, 1920, 1080); }
}

// ---- 4: the same program, in Camel ----

const TOKEN = /\S+?(?=[.:(){}<>,\s]|$)|[.:(){}<>,]/g;
// the words the two texts share, line by line, in order: each keeps its identity and moves
const SHARED = SOURCE.map((s, l) => {
    const to = [...s.matchAll(TOKEN)], from = [...PYTHON[l].matchAll(TOKEN)], n = from.length, m = to.length;
    const best = Array.from({ length: n + 1 }, () => new Array(m + 1).fill(0));
    for (let i = n - 1; i >= 0; i--) for (let j = m - 1; j >= 0; j--) best[i][j] = from[i][0] === to[j][0] ? 1 + best[i + 1][j + 1] : Math.max(best[i + 1][j], best[i][j + 1]);
    const pairs = [], gone = new Set(from.keys()), born = new Set(to.keys());
    for (let i = 0, j = 0; i < n && j < m; ) if (from[i][0] === to[j][0]) { pairs.push([from[i], to[j]]); gone.delete(i); born.delete(j); i++; j++; } else if (best[i + 1][j] >= best[i][j + 1]) i++; else j++;
    return { pairs, gone: [...gone].map((i) => from[i]), born: [...born].map((j) => to[j]) };
});
function turn(t) {
    ground(INK);
    if (t < 54.45) {
        // nothing but a point of light, waiting
        const e = inout(ramp(t, 52, 52.8)) * (1 - ramp(t, 54.2, 54.45));
        both((g) => { g.fillStyle = rgba(AMBER, e); g.beginPath(); g.arc(960, 470, (9 + 2 * Math.cos((t - 52) * 6)) * (1 + 2 * ramp(t, 53.9, 54.45)), 0, 7); g.fill(); });
        return;
    }
    if (t < 56.1) {
        const e = out(ramp(t, 54.45, 55.3)), w = 900 * mix(1.08, 1, e), h = (w * logo.height) / logo.width;
        c.globalAlpha = e * (1 - ramp(t, 55.85, 56.1));
        c.drawImage(logo, 960 - w / 2, 470 - h / 2, w, h);
        c.globalAlpha = 1;
        return;
    }
    const seen = out(ramp(t, 56.1, 56.4));
    SHARED.forEach(({ pairs, gone, born }, l) => {
        const e = inout(ramp(t, 56.75 + l * 0.05, 57.35 + l * 0.05)), font = (w) => (KEYWORD.test(w) ? 'mono-bold' : 'mono');
        text(String(l + 1), 96, cell(l, 0)[1], 26, rgba('#5b5751', seen * (PYTHON[l] ? 1 : e)), 'mono', 'right');
        for (const w of gone) text(w[0], ...cell(l, w.index), PAGE.px, rgba(BONE, seen * (1 - ramp(e, 0, 0.45))), font(w[0]));
        for (const w of born) text(w[0], ...cell(l, w.index), PAGE.px, blend(AMBER, BONE, ramp(t, 57.4, 57.95)).replace('rgb', 'rgba').replace(')', `,${ramp(e, 0.55, 1)})`), font(w[0]));
        for (const [a, b] of pairs) text(a[0], ...cell(l, mix(a.index, b.index, e)), PAGE.px, rgba(BONE, seen), font(a[0]));
    });
}

// ---- 5: a branch ----

const LOSS = ['with <w: float>', 'func loss(x: float, y: float) => float {', '    let e = w * x - y', '    let a = abs(e)', '    return if a < 1.0 then 0.5 * e * e else a - 0.5', '}'];
// place, step, name, and the word of the program it is
const NET = {
    w: [0, -14, 0, 'w', [0, 6, 1]], x: [0, 3, 0, 'x', [1, 10, 1]], y: [15, 14, 0, 'y', [1, 20, 1]], m: [17, -5, 1, '*', [2, 14, 1]], e: [34, 1, 2, '-', [2, 18, 1]],
    a: [50, 9, 3, 'abs', [3, 12, 3]], c: [66, 1, 4, '<', [4, 16, 1]], h: [86, -14, 5.2, '*', [4, 31, 1]], s: [99, -14, 6, '*', [4, 35, 1]], l: [92.5, 16, 5.6, '-', [4, 46, 1]], out: [120, 1, 7, 'loss', [1, 5, 4]],
};
const WAYS = [['w', 'm'], ['x', 'm'], ['m', 'e'], ['y', 'e'], ['e', 'a'], ['a', 'c'], ['e', 'h', 'then'], ['h', 's', 'then'], ['e', 's', 'then'], ['a', 'l', 'else'], ['s', 'out', 'then'], ['l', 'out', 'else']];
// the derivative by w: each road back, and the product with x
const BACK = { p: [92.5, 37, 8.4, 'e'], n: [92.5, 56, 8.4, 'sign'], g: [66, 46, 9.4, ''], r: [34, 46, 10.4, '*'], dw: [8, 46, 11.4, 'dw'] };
const HOMEWARD = [['out', 'p', 'then'], ['out', 'n', 'else'], ['p', 'g', 'then'], ['n', 'g', 'else'], ['g', 'r'], ['x', 'r'], ['r', 'dw']];
const ROADS = { then: [80, -23, 105, -5], else: [80, 7, 105, 25] }, RETURNS = { then: [80, 29, 105, 44], else: [80, 48, 105, 63] };
function solve(w, x, y) {
    const m = w * x, e = m - y, a = Math.abs(e), then = a < 1, p = then ? e : Math.sign(e);
    return { road: then ? 'then' : 'else', w, x, y, m, e, a, c: then ? 7 : 0, h: 0.5 * e, s: 0.5 * e * e, l: a - 0.5, out: then ? 0.5 * e * e : a - 0.5, p: e, n: Math.sign(e), g: p, r: p * x, dw: p * x };
}
const FAR = solve(0, 3, 6), NEAR = solve(2.1, 3, 6);
// the graph with the latest of runs [begins, seconds a step, values] in it; more is how far the derivative has been drawn
function net(t, runs, { z = 0, more = 0, grown = 1, names = true, faint = 1, only = () => true } = {}) {
    const run = runs.findLast(([at]) => t >= at), nodes = more > 0 ? { ...NET, ...BACK } : NET, ways = more > 0 ? [...WAYS, ...HOMEWARD] : WAYS, at = (n) => run[0] + nodes[n][2] * run[1];
    const off = (road) => run && road && run[2].road !== road, born = (n) => (n in BACK ? out(ramp(more, (BACK[n][2] - 8.4) / 6, (BACK[n][2] - 8.4) / 6 + 0.45)) : grown);
    for (const [group, e] of more > 0 ? [[ROADS, grown], [RETURNS, born('p')]] : [[ROADS, grown]]) for (const [road, box] of Object.entries(group)) {
        const when = run ? run[0] + (group === ROADS ? 4.6 : 8) * run[1] : 0, on = run && !off(road) ? out(ramp(t, when, when + 0.2)) : 0;
        if (e > 0) frame(...box, blend('#3a3836', AMBER, on * faint), on ? 5 : 3, z, e);
        if (names && e >= 1) lay(road, box[0] + 0.6, box[1] - 1, 2.2, on ? AMBER : '#7d786f', 'mono', z);
        // the choice itself waits for the comparison
        if (group === ROADS && e >= 1) { const path = link([NET.c[0] + 3.7, NET.c[1]], [box[0], (box[1] + box[3]) / 2], z); stroke(path, 0, 1, on ? '#b8955f' : '#4a4743', 3); if (on) beam(path, ramp(t, when - 0.1, when + 0.25)); }
    }
    for (const [a, b, road] of ways) {
        const p = nodes[a], q = nodes[b], left = q[0] < p[0], bottom = a === 'out', side = left && !bottom ? -3.7 : 3.7, path = link([p[0] + side, p[1]], [q[0] + (left ? 3.7 : -3.7), q[1]], z), e = Math.min(born(a), born(b));
        const dead = off(road);
        stroke(path, 0, e, dead ? '#33312f' : run && t > at(b) ? '#b8955f' : '#8d887e', 3);
        if (run && !dead) beam(path, inout(ramp(t, Math.max(at(a) + 0.4 * run[1], at(b) - 1.4 * run[1]), at(b))));
    }
    for (const [n, [x, y, , name]] of Object.entries(nodes)) {
        if (!only(n)) continue;
        const road = { h: 'then', s: 'then', p: 'then', l: 'else', n: 'else' }[n], dead = off(road), done = run && !dead && t >= at(n), age = done ? t - at(n) : 9;
        one(x, y, { z, shown: born(n), name: names ? name : '', value: done ? run[2][n] : null, fresh: faint * (1 - ramp(age, 0.15, 0.9)), hot: done ? 1 - ramp(age, 0.25, 0.5) : 0, number: names && done && n !== 'c' ? figure(run[2][n]) : null, quiet: dead });
    }
}
function branch(t) {
    ground(INK);
    const lift = 86.75, px = 54, at = (l, col) => [150 + col * ADV * px, 230 + l * 96], [x, y, across] = keyed(t, 0.7, [[0, 60, 2, 150], [88.95, 62, 2, 142]]);
    look(x, y, across, 0, 0);
    const e = ramp(t, lift, lift + 0.9);
    if (e > 0) { c.globalAlpha = e; ruled(); c.globalAlpha = 1; }
    if (e > 0) net(t, [[89.0, 0.21, FAR], [91.9, 0.21, NEAR]], { grown: out(ramp(t, lift + 0.25, lift + 1)), names: t > lift + 1 });
    if (t < lift + 0.5) {
        const names = Object.values(NET).map((n) => n[4]), seen = out(ramp(t, 84.5, 84.9)) * (1 - ramp(t, lift, lift + 0.35)), hot = inout(ramp(t, 85.5, 85.8));
        LOSS.forEach((s, l) => code(s, ...at(l, 0), px, (w, col) => (t >= lift && names.some((p) => p[0] === l && p[1] === col) ? null : rgba(/^(if|then|else)$/.test(w) && hot ? '#ffb300' : BONE, seen))));
        if (hot > 0) for (const col of [11, 22, 41]) { glow.globalAlpha = hot * seen * 0.6; text(LOSS[4].slice(col).match(/^\w+/)[0], ...at(4, col), px, AMBER, 'mono-bold', 'left', glow); glow.globalAlpha = 1; }
    }
    if (t >= lift && t <= lift + 1) for (const [nx, ny, step, name, from] of Object.values(NET)) {
        const k = inout(ramp(t, lift + step * 0.03, lift + 0.75 + step * 0.03)), [x0, y0] = at(from[0], from[1]), [x1, y1, s] = project(nx - 3, ny - 4.4);
        text(name, mix(x0, x1, k), mix(y0, y1, k) - 60 * Math.sin(Math.PI * k), mix(px, 2.7 * s, k), blend(BONE, AMBER, Math.sin(Math.PI * k)));
    }
}

// ---- 6: a graph is a value ----

const BATCH = (() => { let seed = 5; const u = () => (seed = (seed * 16807) % 2147483647) / 2147483647; return Array.from({ length: 9 }, (_, i) => { const x = i ? 0.6 + 3.2 * u() : 3; return solve(2.1, x, i ? 2.1 * x + 2 * (u() - 0.5) * (i % 2 ? 1.6 : 6) : 6); }); })();
function handed(t) {
    ground(INK);
    const [x, y, across, yaw, pitch] = keyed(t, 0.9, [[0, 62, 2, 142, 0, 0], [95.9, 60, 2, 190, 0, 0], [101.0, 58, 20, 222, 0, 0], [106.7, 62, 6, 285, 0.5, 0.3], [111.3, 60, 6, 292, 0.32, 0.36]]);
    look(x, y, across, yaw + 0.015 * Math.sin(t) * ramp(t, 107.6, 109), pitch, 530);
    ruled();
    const more = ramp(t, 101.2, 102.3), depth = inout(ramp(t, 107.1, 108.6)), runs = [[90, 0.01, NEAR], [102.1, 0.1, NEAR], [103.45, 0.09, FAR], [104.55, 0.09, NEAR]];
    if (depth > 0) for (let i = BATCH.length - 1; i > 0; i--) net(t, [[100, 0.01, BATCH[i]], [109.4 + i * 0.05, 0.14, BATCH[i]], [112 + i * 0.05, 0.14, BATCH[i]]], { z: -13 * i * depth, more: 1, names: false, faint: 0.75, only: (n) => n !== 'w' });
    net(t, depth > 0 ? [[100, 0.01, NEAR], [109.4, 0.14, NEAR], [112, 0.14, NEAR]] : runs, { more });
    // held as one thing
    const held = out(ramp(t, 96.1, 96.6)) * (1 - ramp(t, 100.6, 101));
    if (held > 0) both((g) => { g.globalAlpha = held * (g === c ? 1 : 0.35); g.lineWidth = 6; g.strokeStyle = AMBER; const [x0, y0] = project(-8, -30), [x1, y1] = project(128, 31); g.strokeRect(x0, y0, x1 - x0, y1 - y0); g.globalAlpha = 1; });
    // the expression says the same: each function closes around the last
    const px = 62, words = [['loss', 96.2], ['grad', 99.4], ['vmap', 105.75]], mid = 960, a = inout(ramp(t, 99.3, 99.7)), b = inout(ramp(t, 105.65, 106.05)), em = ADV * px;
    const x0 = mid - (em * (4 + 6 * a + 6 * b)) / 2, put = (s, col, at) => { const e = out(ramp(t, at, at + 0.35)); if (e > 0) text(s, x0 + col * em, 120, px, blend(BONE, AMBER, 1 - ramp(t, at + 0.6, at + 1.4)).replace('rgb', 'rgba').replace(')', `,${e})`)); };
    put('loss', 5 * a + 5 * b, 96.2);
    put('grad(', 5 * b, 99.5);
    put(')', 5 * b + 9, 99.5);
    put('vmap(', 0, 105.85);
    put(')', 15, 105.85);
}

// ---- 7: faster ----

// a larger program: layers of operations, with pairs of transposes that undo each other on some of the links
const FIELD = (() => {
    let seed = 77;
    const u = () => (seed = (seed * 16807) % 2147483647) / 2147483647, W = 15, H = 9, at = [], ways = [];
    for (let i = 0; i < W; i++) for (let j = 0; j < H; j++) if (u() < 0.8 || (i === 0 && j % 2 === 0)) at.push({ i, j, x: i * 16 + (u() - 0.5) * 4, y: (j - 4) * 10 + (u() - 0.5) * 3, cost: 0.6 + 1.5 * u() ** 2, v: 1 + 6 * u(), after: [] });
    for (const n of at) if (n.i) {
        const before = at.filter((m) => m.i === n.i - 1).sort((a, b) => Math.abs(a.j - n.j) - Math.abs(b.j - n.j));
        for (const m of before.slice(0, u() < 0.45 ? 2 : 1)) { n.after.push(m); ways.push({ a: m, b: n, pair: u() < 0.24 }); }
    }
    // eight workers: whichever is free takes the operation that has been ready longest
    const free = new Array(8).fill(0), left = new Set(at);
    while (left.size) {
        let next = null;
        for (const n of left) if (n.after.every((m) => m.end !== undefined)) { const ready = Math.max(0, ...n.after.map((m) => m.end)); if (!next || ready < next.ready) next = { n, ready }; }
        const { n, ready } = next, lane = free.map((f, l) => [Math.max(f, ready), Math.max(0, ready - f), l]).sort((a, b) => a[0] - b[0] || a[1] - b[1])[0];
        Object.assign(n, { lane: lane[2], from: lane[0], end: lane[0] + n.cost });
        free[lane[2]] = n.end;
        left.delete(n);
    }
    return { at, ways, span: Math.max(...free), W };
})();
const RULE = 'rule untwist(m: Tensor) { transpose(transpose(m)) => m }';
function faster(t) {
    ground(INK);
    const pull = inout(ramp(t, 119.75, 120.6)), lanes = inout(ramp(t, 122.9, 124.3)), wide = 240 * (1 - 0.17 * pull), k = 1 - 0.17 * pull;
    look(112 * k, 0, mix(268, 236, Math.max(pull, lanes)), 0, 0, 500);
    if (lanes < 1) ruled();
    const place = (n) => [n.x * k, n.y], opened = (i) => out(ramp(t, 114.8 + i * 0.05, 115.3 + i * 0.05)), lit = inout(ramp(t, 118.3, 118.7)), run = ramp(t, 124.75, 127.9) * FIELD.span * 1.02;
    const L = (n) => { const x = -2, w = (wide * 0.93) / FIELD.span; return [x + n.from * w, x + n.end * w, (n.lane - 3.5) * 10.4]; };
    if (lanes < 1) {
        c.globalAlpha = 1 - lanes;
        for (const { a, b, pair } of FIELD.ways) {
            const p = place(a), q = place(b), path = link([p[0] + 2.4, p[1]], [q[0] - 2.4, q[1]]), sweep = ramp(t, 115.6 + a.i * 0.1, 115.6 + b.i * 0.1);
            stroke(path, 0, opened(b.i), '#6f6a61', 2);
            beam(path, sweep, 0.6);
            // the two that undo each other meet and are gone
            if (pair && pull < 1) for (const at of [mix(0.36, 0.5, pull), mix(0.64, 0.5, pull)]) {
                const [x, y] = path(at), h = 1.25 * opened(b.i) * (1 - ramp(pull, 0.7, 1));
                quad(x - h, y - h, x + h, y + h, blend('#8d887e', AMBER, lit));
                if (lit > 0) quad(x - h, y - h, x + h, y + h, rgba(AMBER, lit), 0, glow);
            }
        }
        c.globalAlpha = 1;
    } else for (let l = 0; l < 8; l++) stroke((u) => [mix(-3, wide * 0.95, u), (l - 3.5) * 10.4 + 5.2], 0, 1, '#1f1e1e', 2);
    for (const n of FIELD.at) {
        const [x, y] = place(n), [x0, x1, ly] = L(n), h = 2.1 * opened(n.i), e = inout(clamp(lanes * 1.6 - (n.i / FIELD.W) * 0.6));
        const box = [mix(x - h, x0 + 0.25, e), mix(y - h, ly - 3.6, e), mix(x + h, x1 - 0.25, e), mix(y + h, ly + 3.6, e)];
        quad(...box, '#2b2a29');
        if (lanes < 1) { const m = h * 0.86 * Math.sqrt(n.v / 7) * (1 - e); quad(x - m, y - m, x + m, y + m, BONE); }
        const did = clamp((run - n.from) / n.cost);
        if (did > 0) { const color = blend(AMBER, BONE, ramp(run, n.end, n.end + 1.2)), to = mix(box[0], box[2], did); quad(box[0], box[1], to, box[3], color); if (did < 1) quad(box[0], box[1], to, box[3], AMBER, 0, glow); }
    }
    if (t < 117.6) header('model->rewrite<[untwist]>', t, 115.1, 54, 110);
    else if (t < 122.2) { c.globalAlpha = 1 - ramp(t, 121.8, 122.2); header(RULE, t, 117.7, 48, 110); c.globalAlpha = 1; }
    else header('model->rewrite<[untwist]>->std::prl', t, 122.2, 54, 110);
}

// ---- 8: where order matters ----

function order(t) {
    ground(INK);
    look(56, 0, 150, 0, 0);
    ruled();
    const A = [20, -14], B = [92, -14], P = [20, 16], w = 21, h = 5, seen = (at) => out(ramp(t, at, at + 0.5)), AT = { write: 133.0, read: 135.0, print: 137.0 };
    const box = ([x, y], s, at, from, to) => {
        const e = seen(at), did = ramp(t, from, to), hot = did > 0 && did < 1;
        if (e <= 0) return;
        quad(x - w * e, y - h, x + w * e, y + h, '#262524');
        if (did > 0) quad(x - w, y - h, x - w + 2 * w * did, y + h, blend(AMBER, BONE, ramp(t, to, to + 0.8)));
        if (hot) quad(x - w, y - h, x - w + 2 * w * did, y + h, AMBER, 0, glow);
        c.globalAlpha = e;
        lay(s, x - w, y - h - 1.8, 3, hot ? AMBER : BONE);
        c.globalAlpha = 1;
    };
    const path = link([A[0] + w + 0.8, A[1]], [B[0] - w - 0.8, B[1]]), linked = inout(ramp(t, 130.0, 130.7));
    stroke(path, 0, linked, t > AT.read ? '#b8955f' : AMBER, 6);
    if (linked > 0 && linked < 1) beam(path, linked);
    // the read stands at the door until the write is done
    beam(path, inout(ramp(t, AT.read - 0.45, AT.read)), 0.4);
    if (t > AT.write && t < AT.read - 0.1) { const p = project(B[0] - w - 1.6, B[1]); both((g) => { g.fillStyle = AMBER; g.beginPath(); g.arc(p[0], p[1], 9 + 3 * Math.cos(t * 12), 0, 7); g.fill(); }); }
    box(A, "write_text<'notes.txt'>", 128.7, AT.write, AT.read - 0.45);
    box(B, "'notes.txt'->read_text", 129.0, AT.read, 136.0);
    box(P, "println('saved')", 129.3, AT.write, AT.write + 0.5);
    if (t > AT.print - 0.4 && t < 138.8) { const e = Math.sin(Math.PI * ramp(t, AT.print - 0.4, 138.2)); both((g) => { g.globalAlpha = e; frame2(g, P, w, h); g.globalAlpha = 1; }); }
}
function frame2(g, [x, y], w, h) {
    const [x0, y0] = project(x - w - 2, y - h - 6.5), [x1, y1] = project(x + w + 2, y + h + 2);
    g.strokeStyle = AMBER;
    g.lineWidth = 4;
    g.strokeRect(x0, y0, x1 - x0, y1 - y0);
}

// ---- 9: put together ----

// a line through the origin, fitted to nine points by the derivative above, one round after another
const FIT = (() => {
    const xs = BATCH.map((b) => b.x).sort((p, q) => p - q), ys = xs.map((x, i) => 2 * x + [0.4, -0.5, 0.3, -0.3, 0.5, -0.4, 0.2, -0.5, 0.35][i]), rounds = [];
    for (let i = 0, w = 0; i < 30; i++) { const rows = xs.map((x, j) => solve(w, x, ys[j])), mean = rows.reduce((s, r) => s + r.dw, 0) / 9; rounds.push({ w, rows, mean, next: w - 0.08 * mean }); w = rounds[i].next; }
    return { xs, ys, rounds };
})();
// when each round's light is at w, the predictions, the losses, the derivatives, the mean, and w again
const ROUNDS = FIT.rounds.map((_, i) => {
    if (i === 3) return [150.45, 150.7, 151.55, 152.65, 153.65, 154.5];
    const [at, d] = i < 3 ? [[142.6, 1.8], [144.6, 1.8], [147.3, 2.2]][i] : [155.05 + 2.3 * (1 - Math.pow(1 - (i - 4) / 26, 0.6)), 0.12];
    return [0, 1, 2, 3, 4, 5].map((k) => at + (d * k) / 5);
});
function train(t) {
    ground(INK);
    const i = ROUNDS.findLastIndex((r) => t >= r[0]), r = FIT.rounds[Math.max(0, i)], when = ROUNDS[Math.max(0, i)], done = i >= 0 ? when.filter((k) => t >= k).length - 1 : -1, whole = inout(ramp(t, 158.0, 158.9)), open = out(ramp(t, 138.8, 139.6));
    look(mix(22, 58, whole), 0, mix(198, 192, whole), 0, 0, 530);
    ruled();
    // the line and the points it is fitted to
    const w = i < 0 ? 0 : done >= 5 ? r.next : mix(r.w, r.next, inout(ramp(t, when[4], when[5]))), X = (x) => 110 + x * 158, Y = (y) => 800 - y * 66, seen = open * (1 - whole);
    if (seen > 0) {
        c.globalAlpha = seen;
        line(110, 800, 760, 800, '#4a4743', 3);
        line(110, 800, 110, 230, '#4a4743', 3);
        FIT.xs.forEach((x, j) => {
            const y = FIT.ys[j];
            line(X(x), Y(y), X(x), Y(w * x), rgba(AMBER, 0.55), 3);
            c.fillStyle = BONE;
            c.fillRect(X(x) - 9, Y(y) - 9, 18, 18);
        });
        both((g) => { g.globalAlpha = seen; line(X(0), Y(0), X(4.1), Y(4.1 * w), AMBER, 7, g); g.globalAlpha = 1; });
        text('w = ' + w.toFixed(2), 170, 280, 44, BONE, 'mono-bold');
        c.globalAlpha = 1;
    }
    // the round: one weight, nine rows that wait for nothing between them, one mean, and back
    const COLS = [36, 60, 84], names = ['predict', 'loss', 'grad'], row = (j) => (j - 4) * 7.4, W = [14, 0], MEAN = [104, 0], say = [ramp(t, 159.6, 160.3), ramp(t, 160.25, 160.9), ramp(t, 160.95, 161.6), ramp(t, 161.6, 162.4)];
    const light = (a, b) => (i < 0 ? 0 : inout(ramp(t, when[a], when[b])));
    c.globalAlpha = open;
    for (let j = 0; j < 9; j++) {
        const y = row(j), hops = [link([W[0] + 3.7, 0], [COLS[0] - 2.4, y]), link([COLS[0] + 2.4, y], [COLS[1] - 2.4, y]), link([COLS[1] + 2.4, y], [COLS[2] - 2.4, y]), link([COLS[2] + 2.4, y], [MEAN[0] - 3.7, 0])];
        hops.forEach((p, k) => { stroke(p, 0, 1, '#8d887e', 2); beam(p, light(k, k + 1)); if (say[3] > 0 && say[3] < 1) beam(p, ramp(say[3], k * 0.2, k * 0.2 + 0.25)); });
    }
    const turnback = (u) => { const v = clamp(u, 0, 1), x0 = MEAN[0], x1 = W[0]; return v < 0.15 ? [x0 + 10 * Math.sin((v / 0.15) * Math.PI) * 0.6 + 3.7 * (1 - v / 0.15), 38 * (0.5 - 0.5 * Math.cos((v / 0.15) * Math.PI))] : v > 0.85 ? [x1 - 6 * Math.sin(((1 - v) / 0.15) * Math.PI) - 3.7 * (1 - (1 - v) / 0.15), 38 * (0.5 - 0.5 * Math.cos(((1 - v) / 0.15) * Math.PI))] : [mix(x0, x1, (v - 0.15) / 0.7), 38]; };
    const curve = (from, to, color, width, g = c) => { g.beginPath(); for (let k = 0; k <= 80; k++) { const p = project(...turnback(mix(from, to, k / 80))); g.lineTo(p[0], p[1]); } g.strokeStyle = color; g.lineWidth = width; g.stroke(); };
    curve(0, 1, '#8d887e', 3);
    for (const h of [light(4, 5), say[0]]) if (h > 0 && h < 1) both((g) => curve(Math.max(0, h - 0.3), h, AMBER, g === c ? 7 : 9, g));
    const near = (k) => (done >= k ? 1 - ramp(t, when[k] + 0.1, when[k] + 0.5) : 0);
    COLS.forEach((x, k) => {
        const told = k === 1 ? say[1] : k === 2 ? say[2] : 0, hot = Math.max(near(k + 1), Math.sin(Math.PI * told));
        for (let j = 0; j < 9; j++) {
            const now = done >= k + 1 ? r : FIT.rounds[Math.max(0, i - 1)], v = i < 0 || (i === 0 && done < k + 1) ? null : [now.rows[j].m, now.rows[j].out, now.rows[j].dw][k], h = 2.6;
            quad(x - h, row(j) - h, x + h, row(j) + h, '#262524');
            if (v === null) continue;
            const m = h * 0.86 * Math.sqrt(clamp(Math.abs(v) / [8, 7, 4][k], 0.01, 1)), color = blend(BONE, AMBER, hot);
            quad(x - m, row(j) - m, x + m, row(j) + m, color);
            if (v < 0) quad(x - m * 0.62, row(j) - m * 0.62, x + m * 0.62, row(j) + m * 0.62, INK);
            if (hot > 0.5) quad(x - m, row(j) - m, x + m, row(j) + m, AMBER, 0, glow);
        }
        if (hot > 0) frame(x - 4, row(0) - 4, x + 4, row(8) + 4, rgba(AMBER, hot * open), 4);
        lay(names[k], x - 4, row(0) - 5.4, 2.7, hot > 0.4 ? AMBER : BONE);
    });
    one(...W, { name: 'w', value: w || 0.01, scale: 2.5, hot: Math.max(near(0), near(5)), number: w.toFixed(2), fresh: near(5) });
    one(...MEAN, { name: 'mean', value: i < 0 || (i === 0 && done < 4) ? null : done >= 4 ? r.mean : FIT.rounds[Math.max(0, i - 1)].mean, scale: 4, hot: near(4), fresh: near(4) });
    c.globalAlpha = 1;
    header('loop w = 0.0 for i in 0..30 do w - 0.08 * mean(slopes<w>(xs, ys))', t, 141.9, 44, 110);
    if (t < 141.9) { c.globalAlpha = 1 - ramp(t, 141.6, 141.9); header('let slopes = vmap(grad(loss))', t, 139.4, 54, 110); c.globalAlpha = 1; }
    if (t > 162.8) { c.fillStyle = rgba(INK, ramp(t, 162.8, 163.2)); c.fillRect(0, 0, 1920, 1080); }
}

// ---- 10: the whole model, and back to where it began ----

const WHOLE = (() => {
    let seed = 31;
    const u = () => (seed = (seed * 16807) % 2147483647) / 2147483647, list = [];
    for (let i = -11; i <= 11; i++) for (let j = -6; j <= 6; j++) if ((i || j) && u() < 0.7) list.push({ i, j, w: 143 * (0.35 + 0.65 * u()), h: 80 * (0.4 + 0.6 * u()), rows: 2 + Math.floor(4 * u()) });
    list.push({ i: 0, j: 0 });
    const ways = [];
    for (const n of list) for (const m of list.filter((m) => m.i === n.i - 1 && Math.abs(m.j - n.j) <= 1).slice(0, 2)) ways.push([m, n]);
    return { list, ways };
})();
let wave = 0;
function blocks() {
    const X = (n) => 54.5 + n.i * 250, Y = (n) => 1 + n.j * 150, half = (n) => (n.w || 143) / 2;
    c.globalAlpha = 1;
    for (const [a, b] of WHOLE.ways) {
        const path = link([X(a) + half(a), Y(a)], [X(b) - half(b), Y(b)]);
        stroke(path, 0, 1, '#6f6a61', 2);
        for (const w of [wave, wave - 9]) beam(path, ramp(w, a.i, a.i + 1), 0.7);
    }
    for (const n of WHOLE.list) if (n.w) {
        const age = Math.min(...[wave, wave - 9].map((w) => (w > n.i ? w - n.i : 99))), hot = 1 - ramp(age, 0.2, 2.2), x0 = X(n) - n.w / 2, y0 = Y(n) - n.h / 2, k = n.rows, s = n.w / (2 * k), v = n.h / k;
        for (let i = 0; i < 2 * k; i++) for (let j = 0; j < k; j++) { const m = 0.4 * Math.min(s, v) * (0.4 + 0.6 * Math.abs(Math.sin(7 * i + 13 * j + 5 * n.i + 3 * n.j))); quad(x0 + (i + 0.5) * s - m, y0 + (j + 0.5) * v - m, x0 + (i + 0.5) * s + m, y0 + (j + 0.5) * v + m, blend('#6f6a61', AMBER, hot)); }
        if (hot > 0.7) quad(x0, y0, x0 + n.w, y0 + n.h, rgba(AMBER, 0.5), 0, glow);
    }
}
function away(t) {
    far = Math.exp(mix(Math.log(17), 0, inout(ramp(t, 165.4, 168))));
    wave = -12 + (t - 163.2) * 7.5;
    graph(CUE.back - 0.01);
    far = 1;
    if (t < 163.6) { c.fillStyle = rgba(INK, 1 - ramp(t, 163.2, 163.6)); c.fillRect(0, 0, 1920, 1080); }
}
