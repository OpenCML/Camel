// Copyright (c) the OpenCML Organization
// SPDX-License-Identifier: MIT

// The acts around the program of film.js: the hardware, the line, the two programs, and what
// follows when there is only one.
// They share one grammar with it: a value is a cell, the area of its mark is its size, a hollow mark is negative, and
// light goes where the computation goes.

// ---- drawing ----

const look = (x, y, across, yaw = 0, pitch = 0, mid = 470) => (view = { x, y, d: across * 1.5, k: 1920 * 1.5, cy: Math.cos(yaw), sy: Math.sin(yaw), cp: Math.cos(pitch), sp: Math.sin(pitch), mid });
// the value among [time, value...] keys at t, each key reached d seconds after its time
const keyed = (t, d, keys) => keys.reduce((at, [k, ...to]) => (at ? at.map((v, i) => mix(v, to[i], inout(ramp(t, k, k + d)))) : to), null);
function ruled() {
    for (let i = -10; i <= 26; i++) stroke((u) => [i * 10, mix(-90, 130, u)], 0, 1, '#f0eae0', 1);
    for (let i = -9; i <= 13; i++) stroke((u) => [mix(-100, 260, u), i * 10], 0, 1, '#f0eae0', 1);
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
const beam = (path, head, tail = 0.35) => { if (head > 0 && head < 1) both((g) => stroke(path, Math.max(0, head - tail), head, LIT, g === c ? 7 : 9, g)); };
// one value: a cell, its mark, its name above and its number below
const CELL = 6;
function one(x, y, { z = 0, value = null, fresh = 0, name = '', number = null, shown = 1, hot = 0, scale = 7, quiet = false } = {}) {
    const h = (CELL / 2) * shown;
    if (h <= 0) return;
    if (!quiet) card(x - h, y - h, x + h, y + h, z);
    quad(x - h, y - h, x + h, y + h, quiet ? '#f5f0e7' : '#efe9dd', z);
    if (value !== null) {
        const m = h * 0.86 * Math.sqrt(clamp(Math.abs(value) / scale, 0.02, 1)), color = fresh > 0 ? blend(TEAL, LIT, fresh) : TEAL;
        quad(x - m, y - m, x + m, y + m, color, z);
        if (value < 0) quad(x - m * 0.62, y - m * 0.62, x + m * 0.62, y + m * 0.62, PAPER, z);
        if (fresh > 0.6) quad(x - m, y - m, x + m, y + m, LIT, z, glow);
    }
    if (hot > 0) frame(x - h - 0.7, y - h - 0.7, x + h + 0.7, y + h + 0.7, rgba(LIT, hot), 4, z);
    if (shown < 1) return;
    if (name) lay(name, x - 3, y - 4.4, 2.7, quiet ? '#a8a1ae' : hot > 0 ? LIT : TYPE, 'mono', z);
    if (number !== null) lay(number, x - 3, y + 5.8, 1.9, DIM, 'mono', z);
}
const figure = (v) => (Number.isInteger(+v.toFixed(3)) ? String(Math.round(v)) : String(+v.toFixed(3))).replace('-', '−');
// a line of code that is typed or fades, centred at the top
function header(s, t, at, px = 54, y = 130) {
    const e = out(ramp(t, at, at + 0.4)), w = s.length * ADV * px;
    c.globalAlpha = e;
    code(s, 960 - w / 2, y, px, () => TYPE);
    c.globalAlpha = 1;
}

// ---- the hardware ----

const noise = (i, j) => { const v = Math.sin(i * 127.1 + j * 311.7) * 43758.5453; return v - Math.floor(v); };
// a sheet of cores, cells of s pixels about the middle of the screen; paint(i, j) gives a colour, or nothing
function sheet(s, paint, off = 0) {
    const w = Math.ceil(960 / s) + 1, h = Math.ceil(540 / s) + 1, m = s * 0.8, by = new Map();
    for (let j = -h; j < h; j++) for (let i = -w; i < w; i++) {
        const color = paint(i, j);
        if (!color) continue;
        if (!by.has(color)) by.set(color, new Path2D());
        by.get(color).roundRect(960 + (i - off) * s + (s - m) / 2, 540 + (j - off) * s + (s - m) / 2, m, m, Math.min(22, m * 0.2));
    }
    for (const [color, path] of by) { c.fillStyle = color; c.fill(path); }
}
// the chips under the cores, drawn once: sixteen by twelve cells each, less the gap
let chipsets;
function chipset(alpha) {
    if (!chipsets) {
        const k = c.getTransform().a, own = c;
        chipsets = Object.assign(document.createElement('canvas'), { width: 1920 * k, height: 1080 * k });
        c = chipsets.getContext('2d');
        c.scale(k, k);
        for (let J = -4; J < 4; J++) for (let I = -5; I < 5; I++) cast(() => { c.beginPath(); c.roundRect(960 + (I * 16 - 0.5) * 16 - 5, 540 + (J * 12 - 0.5) * 16 - 5, 15 * 16 + 7, 11 * 16 + 7, 9); }, 7);
        c = own;
    }
    c.globalAlpha = alpha;
    c.drawImage(chipsets, 0, 0, 1920, 1080);
    c.globalAlpha = 1;
}
const GREYS = ['#efe9dd', '#bcd3d0', '#5da3a2', TEAL];
function hardware(t) {
    ground();
    const s = Math.exp(mix(Math.log(330), Math.log(16), inout(ramp(t, 1.35, 4.1)))), chips = ramp(t, 4.5, 5.0), work = ramp(t, 6.9, 8.3) * 75, dark = ramp(t, 9.9, 11.3) * 80, on = out(ramp(t, 0.35, 0.9));
    if (chips > 0) chipset(chips);
    sheet(s, (i, j) => {
        const first = i === 0 && j === 0, far = Math.hypot(i, j * 1.4), n = noise(i, j);
        if (t < 1.35) return first ? rgba(TEAL, on) : null;
        // at first every core does something of its own; then they are cut into chips, each with one pattern for its one job
        const I = Math.floor(i / 16), J = Math.floor(j / 12), a = i - I * 16, b = j - J * 12, kind = Math.floor(noise(I + 0.5, J) * 4);
        if (chips && (a === 15 || b === 11)) return chips < 1 ? rgba('#f5f0e7', 1 - chips) : null;
        const own = noise(i + Math.floor(t * (3 + 5 * n) + n * 9), j) > 0.6 ? 2 + (n > 0.5) : n > 0.7 ? 1 : 0;
        const beat = [(a + b - t * 14) % 7, (a - t * 16) % 8, (b - t * 12) % 6, (Math.max(Math.abs(a - 7), Math.abs(b - 5)) - t * 9) % 5][kind], job = (beat + 56) % 7 < 2 ? 3 : (beat + 56) % 7 < 3 ? 2 : 0;
        const level = chips > n ? job : own;
        // when we speak to them, all but one go quiet
        if (dark > 80 - far * (0.8 + 0.4 * n) - 2) return first ? LIT : '#efe9dd';
        return far < work ? ['#fbe0d0', '#f8bd9c', '#f28d5c', LIT][level] : GREYS[level];
    }, 0.5);
}

// ---- one line at a time ----

const LINES = [[0.4, '', 'x = load(batch)'], [1.35, '', 'h = x @ w'], [2.5, '', 'y = relu(h)'], [3.95, '', '1978'], [6.45, '', '“word-at-a-time”'], [8.5, '1957', 'S = S + A(I) * B(I)'], [10.7, '1972', 's += a[i] * b[i];'], [11.3, '1991', 's += a * b'], [11.9, 'today', 'loss += step(x)']];
function slit(t) {
    ground();
    // thousands of cores, and one of them at work
    const now = LINES.findLastIndex(([at]) => t >= at), at = now < 0 ? 0 : LINES[now][0], s = 16;
    sheet(s, (i, j) => (j === 0 && i === Math.max(0, now) ? null : '#efe9dd'));
    const close = out(ramp(t, 0, 0.35));
    cast(() => { c.beginPath(); c.rect(-40, 540 - 104 * close, 2000, 208 * close); }, 26);
    const core = [960 + Math.max(0, now) * s * 6 - 480, 540 + 104 + 3 * s];
    both((g) => { g.fillStyle = LIT; g.fillRect(core[0], core[1], s * 0.8, s * 0.8); });
    if (now < 0) return;
    const [, year, words] = LINES[now], e = out(ramp(t, at, at + 0.22)), px = /1978|word/.test(words) ? 130 : 92, plain = /1978|word/.test(words);
    c.save();
    c.beginPath();
    c.rect(0, 440, 1920, 200);
    c.clip();
    const before = LINES[now - 1];
    if (before && e < 1) { const p = /1978|word/.test(before[2]) ? 130 : 92; text(before[2], 960, 540 + p * 0.33 - 200 * e, p, TYPE, p > 100 ? 'label' : 'mono', 'center'); }
    text(words, 960, 540 + px * 0.33 + 200 * (1 - e), px, TYPE, plain ? 'label' : 'mono', 'center');
    if (year) text(year, 90, 540 + 14 + 200 * (1 - e), 40, LIT, 'mono');
    c.restore();
}

// ---- two programs ----

const WROTE = ['@jax.jit', 'def loss(w, x, y):', '    e = w * x - y', '    print("e =", e)', '    return 0.5 * e * e'];
const FORKED = [...WROTE.slice(0, 4), '    if abs(e) < 1:', '        return 0.5 * e * e', '    return abs(e) - 0.5'];
const TRACED = ['a = mul w x', 'b = sub a y', '', 'c = mul 0.5 b', 'd = mul c b', 'return d'];
function two(t) {
    ground();
    const px = 48, x0 = 120, y0 = 250, pitch = 84, fork = t >= 11.1 && t < 15.3, split = t >= 15.3, code0 = fork ? FORKED : WROTE;
    panel(60, 150, split ? 840 : 880, 720, split ? 1 - 0.4 * ramp(t, 19.1, 19.4) : out(ramp(t, 0, 0.5)));
    panel(1000, 150, 860, 720, out(ramp(t, 2.4, 2.9)));
    // the tracing eye: a frame that goes from line to line
    const eye = fork ? [[11.4, 2], [11.8, 3], [12.2, 4]] : [[3.6, 2], [4.7, 3], [5.4, 4]], now = eye.findLastIndex(([at]) => t >= at), watching = !split && now >= 0 && (fork || t < 9.55);
    const open = split ? out(ramp(t, 15.3, 15.7)) : out(ramp(t, fork ? 11.1 : 0, fork ? 11.4 : 0.5)), told = ramp(t, 6.65, 6.9) * (1 - ramp(t, 9.4, 9.7)), gone = ramp(t, 9.7, 10.2);
    const left = split ? 1 - 0.65 * ramp(t, 19.1, 19.4) : 1;
    code0.forEach((s, l) => {
        c.globalAlpha = open * left;
        const print = l === 3;
        code(s, x0, y0 + l * pitch, px, () => (print && !fork && !split ? (gone ? blend(TYPE, '#c5bdbf', gone) : blend(TYPE, LIT, told)) : print && split ? blend(TYPE, LIT, ramp(t, 17.9, 18.2)) : TYPE));
        c.globalAlpha = 1;
    });
    if (watching) {
        const [at, l] = eye[now], from = eye[Math.max(0, now - 1)][1], y = y0 + mix(from, l, out(ramp(t, at, at + 0.3))) * pitch, stuck = fork && t > 13.3, shake = stuck ? 10 * Math.sin(t * 60) * (1 - ramp(t, 13.3, 13.8)) : 0;
        const line3 = told > 0 ? y0 + 3 * pitch : y;
        both((g) => { g.globalAlpha = 1 - ramp(t, fork ? 14.9 : 9.3, fork ? 15.2 : 9.55); g.strokeStyle = LIT; g.lineWidth = 6; g.strokeRect(x0 - 26 + shake, mix(y, line3, told) - 60, 760, 86); g.globalAlpha = 1; });
    }
    if (split) {
        // one page has become two
        const e = inout(ramp(t, 15.5, 16.2)), right = 1 - 0.65 * ramp(t, 17.75, 18) * (1 - ramp(t, 19.05, 19.35));
        both((g) => line(950, 510 - 360 * e, 950, 510 + 360 * e, LIT, 5, g));
        TRACED.forEach((s, i) => {
            const at = 16.0 + i * 0.07, k = out(ramp(t, at, at + 0.35)), y = y0 + i * pitch + 40;
            c.globalAlpha = k * right;
            if (s) text(s, 1080 + 60 * (1 - k), y, px, TYPE, 'mono');
            else { c.strokeStyle = t > 19.6 ? LIT : '#c5bdbf'; c.lineWidth = 3; c.setLineDash([14, 12]); c.strokeRect(1066, y - 54, 560, 74); c.setLineDash([]); }
            c.globalAlpha = 1;
        });
    } else {
        // what the eye has written down
        const from = fork ? 11.4 : 3.6, ops = fork ? [['*', 0.2], ['−', 0.45]] : [['*', 0.2], ['−', 0.6], ['*', 2.1], ['*', 2.5]], X = (i) => 1070 + i * 200, y = 330;
        ops.forEach(([op, wait], i) => {
            const at = from + wait, e = out(ramp(t, at, at + 0.35));
            if (e <= 0) return;
            const rerun = !fork && t > 9.7 ? Math.max(...[0, 1, 2, 3, 4].map((k) => { const p = t - 9.72 - k * 0.24 - i * 0.05; return p > 0 && p < 0.2 ? 1 - p / 0.2 : 0; })) : 0, hot = Math.max(1 - ramp(t, at + 0.1, at + 0.7), rerun);
            if (i) line(X(i) - 200 + 74, y + 37, X(i) - 200 + 74 + 126 * e, y + 37, '#a59db0', 3);
            c.fillStyle = blend('#efe9dd', LIT, hot);
            c.fillRect(X(i), y, 74 * e, 74);
            if (hot > 0.5) { glow.fillStyle = LIT; glow.fillRect(X(i), y, 74, 74); }
            text(op, X(i) + 37, y + 52, 46, hot > 0.6 ? PAPER : TYPE, 'mono', 'center');
        });
        if (fork && t > 12.7) {
            // the next step is not one step
            const e = out(ramp(t, 12.7, 13.1)), bad = ramp(t, 13.3, 13.5);
            both((g) => { g.globalAlpha = g === c ? 1 : 0.5 * bad; g.strokeStyle = blend('#a59db0', LIT, bad); g.lineWidth = 4; g.setLineDash([12, 12]); for (const way of [-1, 1]) { g.beginPath(); g.moveTo(X(1) + 74, y + 37); g.lineTo(X(1) + 74 + 130 * e, y + 37 + way * 90 * e); g.stroke(); } g.setLineDash([]); g.globalAlpha = 1; });
        }
        // what comes out
        const shown = out(ramp(t, fork ? 11.1 : 2.6, fork ? 11.4 : 3));
        c.globalAlpha = shown;
        line(1070, 590, 1800, 590, '#d3cac6', 3);
        text(fork ? 'output' : 'output', 1070, 640, 28, DIM, 'mono');
        c.globalAlpha = 1;
        if (!fork && t > 4.9) text('e = Traced<…>', 1070, 706, 42, blend(TYPE, LIT, Math.max(1 - ramp(t, 5, 5.6), told)));
        if (!fork && t > 9.7) for (let k = 0; k < 5; k++) if (t > 9.72 + k * 0.24) text('run ' + (k + 2), 1070 + k * 150, 780, 32, DIM);
        if (fork && t > 13.5) { text('TracerBoolConversionError', 1070, 706, 42, LIT); glow.globalAlpha = 1 - ramp(t, 13.6, 14.4); text('TracerBoolConversionError', 1070, 706, 42, LIT, 'mono', 'left', glow); glow.globalAlpha = 1; }
    }
    if (t > 20.95) { c.fillStyle = rgba(PAPER, ramp(t, 20.95, 21.4)); c.fillRect(0, 0, 1920, 1080); }
}

// ---- the same program, in Camel ----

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
    ground();
    if (t < 54.45) {
        // two of them, and then one
        const e = inout(ramp(t, 52, 52.8)) * (1 - ramp(t, 54.2, 54.45));
        const apart = 260 * (1 - inout(ramp(t, 52.7, 53.6)));
        for (const side of [-1, 1]) both((g) => { g.fillStyle = rgba(LIT, e); g.beginPath(); g.arc(960 + side * apart, 470, 11 * (1 + 2 * ramp(t, 53.9, 54.45)), 0, 7); g.fill(); });
        return;
    }
    if (t < 57.75) {
        const e = out(ramp(t, 54.45, 55.3)), w = 900 * mix(1.08, 1, e), h = (w * logo.height) / logo.width;
        c.globalAlpha = e * (1 - ramp(t, 57.5, 57.75));
        c.drawImage(logo, 960 - w / 2, 470 - h / 2, w, h);
        c.globalAlpha = 1;
        return;
    }
    const seen = out(ramp(t, 57.75, 58.05));
    leaf(seen);
    SHARED.forEach(({ pairs, gone, born }, l) => {
        const e = inout(ramp(t, 58.35 + l * 0.05, 58.95 + l * 0.05)), font = (w) => (KEYWORD.test(w) ? 'mono-bold' : 'mono');
        text(String(l + 1), 146, cell(l, 0)[1], 26, rgba('#a8a1ae', seen * (PYTHON[l] ? 1 : e)), 'mono', 'right');
        for (const w of gone) text(w[0], ...cell(l, w.index), PAGE.px, rgba(hue(w[0]), seen * (1 - ramp(e, 0, 0.45))), font(w[0]));
        for (const w of born) text(w[0], ...cell(l, w.index), PAGE.px, blend(LIT, hue(w[0]), ramp(t, 59.0, 59.6)).replace('rgb', 'rgba').replace(')', `,${ramp(e, 0.55, 1)})`), font(w[0]));
        for (const [a, b] of pairs) text(a[0], ...cell(l, mix(a.index, b.index, e)), PAGE.px, rgba(hue(a[0]), seen), font(a[0]));
    });
}

// ---- the same graph ----

// the shape of attention alone: place and step
const SHAPE = { x: [0, 0, 0], q: [22, -16, 1], k: [22, 0, 1], v: [22, 16, 1], t: [42, 0, 2], d: [60, -10, 3], s: [78, -10, 4], m: [96, -10, 5], o: [114, 4, 6] };
const JOINS = ['xq', 'xk', 'xv', 'kt', 'qd', 'td', 'ds', 'sm', 'mo', 'vo'];
function same(t) {
    ground();
    look(-20, 4, 290);
    panel(50, 165, 960, 640, out(ramp(t, 0, 0.4)), 22);
    const px = 33, long = inout(ramp(t, 1.05, 1.5)), swap = inout(ramp(t, 4.35, 4.95)), em = ADV * px, seen = out(ramp(t, 0, 0.4));
    SOURCE.forEach((s, l) => {
        const y = 235 + 76 * (l === 3 ? 3 + swap : l === 4 ? 4 - swap : l), moved = l === 3 || l === 4 ? Math.sin(Math.PI * swap) : 0;
        let x = 90 + (l === 3 ? 26 : l === 4 ? -26 : 0) * moved;
        for (const m of s.matchAll(TOKEN)) {
            const name = m[0] === 'q', at = x + m.index * em;
            c.globalAlpha = seen;
            if (name) { text('q', at, y, px, blend(HUE.q, LIT, Math.sin(Math.PI * long))); if (long > 0.3) { c.globalAlpha = ramp(long, 0.3, 1); c.fillStyle = CARD; c.fillRect(at - 1, y - px, em * 5 * long, px * 1.3); text('query', at, y, px, blend(LIT, HUE.q, ramp(t, 1.8, 2.5))); } x += 4 * em * long; }
            else text(m[0], at, y, px, moved ? blend(hue(m[0]), LIT, moved) : hue(m[0]), KEYWORD.test(m[0]) ? 'mono-bold' : 'mono');
            c.globalAlpha = 1;
        }
    });
    // the graph has nothing to say about either; light goes through it as before
    c.globalAlpha = seen;
    for (const [a, b] of JOINS) {
        const [ax, ay, sa] = SHAPE[a], [bx, by, sb] = SHAPE[b], path = link([ax + 3.7, ay], [bx - 3.7, by]);
        stroke(path, 0, 1, '#a59db0', 3);
        for (const at of [2.15, 5.5]) beam(path, ramp(t, at + sa * 0.13, at + sb * 0.13));
    }
    for (const [x, y, s] of Object.values(SHAPE)) { const hot = Math.max(...[2.15, 5.5].map((at) => Math.max(0, 1 - Math.abs(t - at - s * 0.13 - 0.1) / 0.25))); one(x, y, { value: 3, hot, fresh: hot }); }
    c.globalAlpha = 1;
}

// ---- a branch ----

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
        if (e > 0) frame(...box, blend('#d3cac6', LIT, on * faint), on ? 5 : 3, z, e);
        if (names && e >= 1) lay(road, box[0] + 0.6, box[1] - 1, 2.2, on ? LIT : '#a29cae', 'mono', z);
        // the choice itself waits for the comparison
        if (group === ROADS && e >= 1) { const path = link([NET.c[0] + 3.7, NET.c[1]], [box[0], (box[1] + box[3]) / 2], z); stroke(path, 0, 1, on ? '#e59468' : '#c5bdbf', 3); if (on) beam(path, ramp(t, when - 0.1, when + 0.25)); }
    }
    for (const [a, b, road] of ways) {
        const p = nodes[a], q = nodes[b], left = q[0] < p[0], bottom = a === 'out', side = left && !bottom ? -3.7 : 3.7, path = link([p[0] + side, p[1]], [q[0] + (left ? 3.7 : -3.7), q[1]], z), e = Math.min(born(a), born(b));
        const dead = off(road);
        stroke(path, 0, e, dead ? '#ddd5cb' : run && t > at(b) ? '#e59468' : '#a59db0', 3);
        if (run && !dead) beam(path, inout(ramp(t, Math.max(at(a) + 0.4 * run[1], at(b) - 1.4 * run[1]), at(b))));
    }
    for (const [n, [x, y, , name]] of Object.entries(nodes)) {
        if (!only(n)) continue;
        const road = { h: 'then', s: 'then', p: 'then', l: 'else', n: 'else' }[n], dead = off(road), done = run && !dead && t >= at(n), age = done ? t - at(n) : 9;
        one(x, y, { z, shown: born(n), name: names ? name : '', value: done ? run[2][n] : null, fresh: faint * (1 - ramp(age, 0.15, 0.9)), hot: done ? 1 - ramp(age, 0.25, 0.5) : 0, number: names && done && n !== 'c' ? figure(run[2][n]) : null, quiet: dead });
    }
}
function branch(t) {
    ground();
    const lift = 86.75, px = 54, at = (l, col) => [150 + col * ADV * px, 230 + l * 96], [x, y, across] = keyed(t, 0.7, [[0, 60, 2, 150], [88.95, 62, 2, 142]]);
    look(x, y, across, 0, 0);
    const e = ramp(t, lift, lift + 0.9);
    if (e > 0) { c.globalAlpha = e; ruled(); c.globalAlpha = 1; }
    if (e > 0) net(t, [[89.0, 0.21, FAR], [91.9, 0.21, NEAR]], { grown: out(ramp(t, lift + 0.25, lift + 1)), names: t > lift + 1 });
    if (t < lift + 0.5) {
        const names = Object.values(NET).map((n) => n[4]), seen = out(ramp(t, 84.5, 84.9)) * (1 - ramp(t, lift, lift + 0.35)), hot = inout(ramp(t, 85.5, 85.8));
        LOSS.forEach((s, l) => code(s, ...at(l, 0), px, (w, col) => (t >= lift && names.some((p) => p[0] === l && p[1] === col) ? null : rgba(/^(if|then|else)$/.test(w) && hot ? LIT : TYPE, seen))));
        if (hot > 0) for (const col of [11, 22, 41]) { glow.globalAlpha = hot * seen * 0.6; text(LOSS[4].slice(col).match(/^\w+/)[0], ...at(4, col), px, LIT, 'mono-bold', 'left', glow); glow.globalAlpha = 1; }
    }
    if (t >= lift && t <= lift + 1) for (const [nx, ny, step, name, from] of Object.values(NET)) {
        const k = inout(ramp(t, lift + step * 0.03, lift + 0.75 + step * 0.03)), [x0, y0] = at(from[0], from[1]), [x1, y1, s] = project(nx - 3, ny - 4.4);
        text(name, mix(x0, x1, k), mix(y0, y1, k) - 60 * Math.sin(Math.PI * k), mix(px, 2.7 * s, k), blend(TYPE, LIT, Math.sin(Math.PI * k)));
    }
}

// ---- a graph is a value ----

const BATCH = (() => { let seed = 5; const u = () => (seed = (seed * 16807) % 2147483647) / 2147483647; return Array.from({ length: 6 }, (_, i) => { const x = i ? 0.6 + 3.2 * u() : 3; return solve(2.1, x, i ? 2.1 * x + 2 * (u() - 0.5) * (i % 2 ? 1.6 : 6) : 6); }); })();
function handed(t) {
    ground();
    const [x, y, across, yaw, pitch] = keyed(t, 0.9, [[0, 62, 2, 142, 0, 0], [95.9, 60, 2, 190, 0, 0], [101.0, 58, 20, 222, 0, 0], [106.7, 32, 12, 290, 0.62, 0.2], [111.3, 36, 13, 300, 0.42, 0.28]]);
    look(x, y, across, yaw + 0.015 * Math.sin(t) * ramp(t, 107.6, 109), pitch, 530);
    ruled();
    const more = ramp(t, 101.2, 102.3), depth = inout(ramp(t, 107.1, 108.6)), runs = [[90, 0.01, NEAR], [102.1, 0.1, NEAR], [103.45, 0.09, FAR], [104.55, 0.09, NEAR]];
    if (depth > 0) for (let i = BATCH.length - 1; i >= 0; i--) {
        const z = -24 * i * depth;
        corners(-10, -28, 130, 68, z, c, 14);
        c.fillStyle = `rgba(255,253,248,${0.62 * depth})`;
        c.fill();
        c.strokeStyle = `rgba(36,44,73,${0.16 * depth})`;
        c.lineWidth = 1.5;
        c.stroke();
        if (i) net(t, [[100, 0.01, BATCH[i]], [109.4 + i * 0.08, 0.14, BATCH[i]], [112 + i * 0.08, 0.14, BATCH[i]]], { z, more: 1, names: false, faint: 0.75, only: (n) => n !== 'w' });
    }
    net(t, depth > 0 ? [[100, 0.01, NEAR], [109.4, 0.14, NEAR], [112, 0.14, NEAR]] : runs, { more });
    // held as one thing
    const held = out(ramp(t, 96.1, 96.6)) * (1 - ramp(t, 100.6, 101));
    if (held > 0) both((g) => { g.globalAlpha = held * (g === c ? 1 : 0.35); g.lineWidth = 6; g.strokeStyle = LIT; const [x0, y0] = project(-8, -30), [x1, y1] = project(128, 31); g.strokeRect(x0, y0, x1 - x0, y1 - y0); g.globalAlpha = 1; });
    // the expression says the same: each function closes around the last
    const px = 62, words = [['loss', 96.2], ['grad', 99.4], ['vmap', 105.75]], mid = 960, a = inout(ramp(t, 99.3, 99.7)), b = inout(ramp(t, 105.65, 106.05)), em = ADV * px;
    const x0 = mid - (em * (4 + 6 * a + 6 * b)) / 2, put = (s, col, at) => { const e = out(ramp(t, at, at + 0.35)); if (e > 0) text(s, x0 + col * em, 120, px, blend(TYPE, LIT, 1 - ramp(t, at + 0.6, at + 1.4)).replace('rgb', 'rgba').replace(')', `,${e})`)); };
    put('loss', 5 * a + 5 * b, 96.2);
    put('grad(', 5 * b, 99.5);
    put(')', 5 * b + 9, 99.5);
    put('vmap(', 0, 105.85);
    put(')', 15, 105.85);
}

// ---- faster ----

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
    ground();
    const pull = inout(ramp(t, 119.75, 120.6)), lanes = inout(ramp(t, 122.9, 124.3)), wide = 240 * (1 - 0.17 * pull), k = 1 - 0.17 * pull;
    look(112 * k, 0, mix(268, 236, Math.max(pull, lanes)), 0, 0, 500);
    if (lanes < 1) ruled();
    const place = (n) => [n.x * k, n.y], opened = (i) => out(ramp(t, 114.8 + i * 0.05, 115.3 + i * 0.05)), lit = inout(ramp(t, 118.3, 118.7)), run = ramp(t, 124.75, 127.9) * FIELD.span * 1.02;
    const L = (n) => { const x = -2, w = (wide * 0.93) / FIELD.span; return [x + n.from * w, x + n.end * w, (n.lane - 3.5) * 10.4]; };
    if (lanes > 0) { c.globalAlpha = lanes; card(-7, -45, wide * 0.95 + 4, 46); c.globalAlpha = 1; }
    if (lanes < 1) {
        c.globalAlpha = 1 - lanes;
        for (const { a, b, pair } of FIELD.ways) {
            const p = place(a), q = place(b), path = link([p[0] + 2.4, p[1]], [q[0] - 2.4, q[1]]), sweep = ramp(t, 115.6 + a.i * 0.1, 115.6 + b.i * 0.1);
            stroke(path, 0, opened(b.i), '#b9b0a6', 2);
            beam(path, sweep, 0.6);
            // the two that undo each other meet and are gone
            if (pair && pull < 1) for (const at of [mix(0.36, 0.5, pull), mix(0.64, 0.5, pull)]) {
                const [x, y] = path(at), h = 1.25 * opened(b.i) * (1 - ramp(pull, 0.7, 1));
                quad(x - h, y - h, x + h, y + h, blend('#a59db0', LIT, lit));
                if (lit > 0) quad(x - h, y - h, x + h, y + h, rgba(LIT, lit), 0, glow);
            }
        }
        c.globalAlpha = 1;
    } else for (let l = 0; l < 8; l++) stroke((u) => [mix(-3, wide * 0.95, u), (l - 3.5) * 10.4 + 5.2], 0, 1, '#e6dccb', 2);
    for (const n of FIELD.at) {
        const [x, y] = place(n), [x0, x1, ly] = L(n), h = 2.1 * opened(n.i), e = inout(clamp(lanes * 1.6 - (n.i / FIELD.W) * 0.6));
        const box = [mix(x - h, x0 + 0.25, e), mix(y - h, ly - 3.6, e), mix(x + h, x1 - 0.25, e), mix(y + h, ly + 3.6, e)];
        quad(...box, '#dcd2c0');
        if (lanes < 1) { const m = h * 0.86 * Math.sqrt(n.v / 7) * (1 - e); quad(x - m, y - m, x + m, y + m, TEAL); }
        const did = clamp((run - n.from) / n.cost);
        if (did > 0) { const color = blend(LIT, TEAL, ramp(run, n.end, n.end + 1.2)), to = mix(box[0], box[2], did); quad(box[0], box[1], to, box[3], color); if (did < 1) quad(box[0], box[1], to, box[3], LIT, 0, glow); }
    }
    if (t < 117.6) header('model->rewrite<[untwist]>', t, 115.1, 54, 110);
    else if (t < 122.2) { c.globalAlpha = 1 - ramp(t, 121.8, 122.2); header(RULE, t, 117.7, 48, 110); c.globalAlpha = 1; }
    else header('model->rewrite<[untwist]>->std::prl', t, 122.2, 54, 92);
}

// ---- where order matters ----

function order(t) {
    ground();
    look(56, 0, 150, 0, 0);
    ruled();
    const A = [20, -14], B = [92, -14], P = [20, 16], w = 21, h = 5, seen = (at) => out(ramp(t, at, at + 0.5)), AT = { write: 133.0, read: 135.0, print: 137.0 };
    const box = ([x, y], s, at, from, to) => {
        const e = seen(at), did = ramp(t, from, to), hot = did > 0 && did < 1;
        if (e <= 0) return;
        card(x - w * e - 1, y - h - 1, x + w * e + 1, y + h + 1);
        quad(x - w * e, y - h, x + w * e, y + h, '#efe9dd');
        if (did > 0) quad(x - w, y - h, x - w + 2 * w * did, y + h, blend(LIT, TEAL, ramp(t, to, to + 0.8)));
        if (hot) quad(x - w, y - h, x - w + 2 * w * did, y + h, LIT, 0, glow);
        c.globalAlpha = e;
        lay(s, x - w, y - h - 1.8, 3, hot ? LIT : TYPE);
        c.globalAlpha = 1;
    };
    const path = link([A[0] + w + 0.8, A[1]], [B[0] - w - 0.8, B[1]]), linked = inout(ramp(t, 130.0, 130.7));
    stroke(path, 0, linked, t > AT.read ? '#e59468' : LIT, 6);
    if (linked > 0 && linked < 1) beam(path, linked);
    // the read stands at the door until the write is done
    beam(path, inout(ramp(t, AT.read - 0.45, AT.read)), 0.4);
    if (t > AT.write && t < AT.read - 0.1) { const p = project(B[0] - w - 1.6, B[1]); both((g) => { g.fillStyle = LIT; g.beginPath(); g.arc(p[0], p[1], 9 + 3 * Math.cos(t * 12), 0, 7); g.fill(); }); }
    box(A, "write_text<'notes.txt'>", 128.7, AT.write, AT.read - 0.45);
    box(B, "'notes.txt'->read_text", 129.0, AT.read, 136.0);
    box(P, "println('saved')", 129.3, AT.write, AT.write + 0.5);
    if (t > AT.print - 0.4 && t < 138.8) { const e = Math.sin(Math.PI * ramp(t, AT.print - 0.4, 138.2)); both((g) => { g.globalAlpha = e; frame2(g, P, w, h); g.globalAlpha = 1; }); }
}
function frame2(g, [x, y], w, h) {
    const [x0, y0] = project(x - w - 2, y - h - 6.5), [x1, y1] = project(x + w + 2, y + h + 2);
    g.strokeStyle = LIT;
    g.lineWidth = 4;
    g.strokeRect(x0, y0, x1 - x0, y1 - y0);
}

// ---- on the hardware ----

// the program laid over the cores it began with: a few, then thousands. Work that is done leaves only its answer.
function cores(t) {
    ground();
    const s = Math.exp(mix(Math.log(235), Math.log(16), inout(ramp(t, 1.45, 2.5)))), few = t < 1.45, front = mix(-75, 78, ramp(t, 3.6, 8.9)), back = ramp(t, 10.2, 10.75) * 85;
    if (t < 10.2) sheet(s, (i, j) => {
        const n = noise(i, j);
        if (few || t < 2.0) { const core = i >= -2 && i < 2 && j >= -1 && j < 1; if (few && !core) return null; if (core && few) return noise(i + Math.floor(t * 5), j) > 0.45 ? LIT : TEAL; }
        const place = i + 7 * Math.sin(j * 0.13 + 1) + 4 * Math.sin(j * 0.37) + 6 * n, d = place - front;
        if (d < -1.5) return null;
        return d < 1.5 + 5 * n ? LIT : t < 3.6 && noise(i + Math.floor(t * 6), j) > 0.8 ? LIT : GREYS[1 + Math.floor(n * 3)];
    });
    else sheet(16, (i, j) => (Math.hypot(i, j * 1.4) < back ? GREYS[noise(i + Math.floor(t * (4 + 4 * noise(j, i))), j) > 0.5 ? 3 : 1] : null));
    // the last answer
    if (t > 8.6 && t < 10.2) both((g) => { g.fillStyle = rgba(LIT, ramp(t, 8.6, 8.9) * (1 - ramp(t, 9.3, 9.8))); g.fillRect(944, 524, 32, 32); });
    const e = out(ramp(t, 0.1, 0.5)) * (1 - ramp(t, 8.2, 8.7));
    if (e > 0) { c.globalAlpha = e; panel(620, 62, 680, 116, e); c.globalAlpha = e; text('let y = model(x)', 960, 138, 56, TYPE, 'mono', 'center'); c.globalAlpha = 1; }
}
