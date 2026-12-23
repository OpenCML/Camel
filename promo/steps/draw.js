// Copyright (c) the OpenCML Organization
// SPDX-License-Identifier: MIT

// How the film draws. One reading holds from the first picture to the last:
//   from left to right is time, side by side is at the same time, a colour is a value and a blend is made of values,
//   pale has not happened yet, and a thing moves only when what it means changes.

const L = 150, R = 1770, BG = '#f5f5f7', INK = '#1d1d1f', DIM = '#86868b', FAINT = '#dcdce1', WHITE = '#ffffff', WRONG = '#e0342b';
const HUE = { q: '#0a7cff', k: '#8a3ffc', v: '#f26a0a', file: '#0b9a83', ink: INK };
const BLEND = { score: [[0, HUE.q], [1, HUE.k]], out: [[0, HUE.q], [0.45, HUE.k], [0.74, '#d8468c'], [1, HUE.v]] };
let c, A = 1; // the canvas, and how much of the scene is there

const clamp = (x, a = 0, b = 1) => Math.min(b, Math.max(a, x));
const mix = (a, b, m) => a + (b - a) * m;
const ramp = (t, a, b) => clamp((t - a) / (b - a));
// Nothing here goes at an even pace. What moves to a place leaves at once and takes its time to arrive; the camera starts
// and stops more softly; and a piece of work is slow to start, then done all of a sudden, which is when its note is heard.
const both = (x) => (x < 0.5 ? 4 * x * x * x : 1 - (-2 * x + 2) ** 3 / 2);
const ease = (x) => both(x ** 0.6), glide = (x) => both(x ** 0.85), work = (x) => both(x ** 1.5);
// a clock that does the same: `x` counts pieces of work
const pace = (x) => Math.floor(x) + work(x - Math.floor(x));
// the time at which something that only grows, from 0 at `a` to 1 at `b`, has grown to `v`
function reaches(grown, v, a, b) { let lo = 0, hi = 1; for (let i = 0; i < 24; i++) { const m = (lo + hi) / 2; if (grown(m) < v) lo = m; else hi = m; } return mix(a, b, hi); }
const wave = (t, at, d) => Math.sin(Math.PI * ramp(t, at, at + d)); // there and back
const settle = (x) => 1 - (1 - x) ** 4;
const E = (t, at, d = 0.6) => ease(ramp(t, at, at + d));
const tween = (a, b, m) => a.map((v, i) => mix(v, b[i], m));
const channel = (hex, i) => parseInt(hex.substr(i, 2), 16);
const between = (a, b, m) => `#${[1, 3, 5].map((i) => Math.round(mix(channel(a, i), channel(b, i), m)).toString(16).padStart(2, '0')).join('')}`;
// the colour of a value, and for a blend the colour at a share of its width
function hue(value, at = 0.5) {
    const stops = BLEND[value];
    if (!stops) return HUE[value];
    const i = Math.max(1, stops.findIndex(([s]) => s >= at)), [a, from] = stops[i - 1], [b, to] = stops[i];
    return between(from, to, ramp(at, a, b));
}
function paint(value, x, w) {
    if (!BLEND[value]) return HUE[value];
    const g = c.createLinearGradient(x, 0, x + w, 0);
    for (const [at, color] of BLEND[value]) g.addColorStop(at, color);
    return g;
}

function text(s, x, y, { font = '400 44px Code', fill = INK, align = 'left', a = 1, space = 0 } = {}) {
    if (a * A <= 0.003 || !s) return;
    c.globalAlpha = a * A;
    c.font = font;
    c.letterSpacing = `${space}px`;
    c.textAlign = align;
    c.fillStyle = fill;
    c.fillText(s, x, y);
}
const big = (s, x, y, a = 1, { fill = INK, size = 124, align = 'left' } = {}) => text(s, x, y, { font: `700 ${size}px Head`, space: -0.046 * size, a, fill, align });
const label = (s, x, y, a = 1, { fill = DIM, align = 'left', size = 30 } = {}) => text(s, x, y, { font: `600 ${size}px Head`, a, fill, align });
function box(x, y, w, h, fill, a = 1, r = 14) {
    if (a * A <= 0.003 || w <= 0) return;
    c.globalAlpha = a * A;
    c.fillStyle = fill;
    c.beginPath();
    c.roundRect(x, y, w, h, Math.min(r, w / 2, h / 2));
    c.fill();
}
// a sheet things stand on, a little above the ground
function paper(x, y, w, h, a = 1, r = 14) {
    if (a * A <= 0.003 || w <= 0) return;
    const z = c.getTransform().a;
    c.save();
    c.shadowColor = 'rgba(38, 38, 76, 0.11)';
    c.shadowBlur = 26 * z;
    c.shadowOffsetY = 7 * z;
    box(x, y, w, h, WHITE, a, r);
    c.restore();
}
// what is being spoken of: light of its own colour around it
function halo([x, y, w, h], color, a = 1, r = 14) {
    for (const [d, alpha] of [[5, 0.3], [13, 0.12]]) outline(x - d, y - d, w + 2 * d, h + 2 * d, color, d === 5 ? 10 : 8, a * alpha, r + d);
}
function outline(x, y, w, h, color, width, a = 1, r = 14) {
    if (a * A <= 0.003) return;
    c.globalAlpha = a * A;
    c.strokeStyle = color;
    c.lineWidth = width;
    c.beginPath();
    c.roundRect(x, y, w, h, Math.min(r, w / 2, h / 2));
    c.stroke();
}
// a curve through four points: all of it faintly, and the part a value has already come along
const point = (p, u) => [0, 1].map((i) => (1 - u) ** 3 * p[i] + 3 * (1 - u) ** 2 * u * p[2 + i] + 3 * (1 - u) * u * u * p[4 + i] + u ** 3 * p[6 + i]);
function thread(p, color, { a = 1, did = 1, width = 4, pale = 0.22, dot = false } = {}) {
    if (dot && a * A > 0.003) { c.globalAlpha = a * A; c.fillStyle = between(BG, color, did >= 1 ? 1 : 0.4); c.beginPath(); c.arc(p[6], p[7], width * 1.6, 0, 7); c.fill(); }
    for (const [alpha, end] of [[pale, 1], [1, did]]) {
        if (alpha * a * A <= 0.003 || end <= 0 || (alpha < 1 && did >= 1)) continue;
        c.globalAlpha = alpha * a * A;
        c.strokeStyle = color;
        c.lineWidth = width;
        c.lineCap = 'round';
        c.beginPath();
        c.moveTo(p[0], p[1]);
        for (let i = 1; i <= 28; i++) c.lineTo(...point(p, (end * i) / 28));
        c.stroke();
    }
}
const across = ([x0, y0], [x1, y1]) => [x0, y0, mix(x0, x1, 0.5), y0, mix(x0, x1, 0.5), y1, x1, y1];
// past what stands between them and under it, to come in from below
const bow = ([x0, y0], [x1, y1]) => [x0, y0, mix(x0, x1, 0.3), y0 + 110, x1, y1 + 95, x1, y1];
const down = ([x0, y0], [x1, y1]) => [x0, y0, x0, mix(y0, y1, 0.55), x1, mix(y0, y1, 0.45), x1, y1];
// draws what `inside` draws with the point (cx, cy) of it in the middle of the picture, `zoom` times as large
function view([cx, cy, zoom], inside, [mx, my] = [960, 540]) {
    c.save();
    c.translate(mx, my);
    c.scale(zoom, zoom);
    c.translate(-cx, -cy);
    inside(zoom);
    c.restore();
}
// a camera that is at each place from its time on, and takes `d` seconds to get there
function camera(t, stops) {
    let at = stops[0][1];
    for (const [from, to, d = 1.2] of stops.slice(1)) {
        const m = glide(ramp(t, from, from + d));
        // zooming is even when each moment multiplies the size by the same
        at = [mix(at[0], to[0], m), mix(at[1], to[1], m), Math.exp(mix(Math.log(at[2]), Math.log(to[2]), m))];
    }
    return at;
}

// ---- code ----

const CHAR = 1200 / 2048; // of the code font: every letter is this wide, for a size of one
const WORDS = /^(with|func|let|return|rule|class|def|if|then|else)$/, NAMES = { q: 'q', query: 'q', k: 'k', v: 'v', a: 'q', b: 'k', c: 'v' };
const tokens = (s) => [...s.matchAll(/'[^']*'|\w+|\s+|[^\w\s]/g)].filter((m) => m[0].trim()).map((m, i, all) => ({ s: m[0], at: m.index, name: NAMES[m[0]] && all[i - 1]?.[0] !== '.' ? NAMES[m[0]] : null }));
// words of the language are quiet, and a name has the colour of its value, as far as `known` says
function token({ s, name }, x, y, size, a, known = 1) {
    const font = (w) => `${w} ${size}px Code`;
    if (!name) return text(s, x, y, { font: font(400), fill: WORDS.test(s) ? '#a1a1a6' : INK, a });
    text(s, x, y, { font: font(400), a: a * (1 - known) });
    text(s, x, y, { font: font(700), fill: HUE[name], a: a * known });
}
const code = (s, x, y, size, { a = 1, known = 1 } = {}) => tokens(s).forEach((k) => token(k, x + k.at * size * CHAR, y, size, a, known));
// one line turning into another: what both have moves to its new place, and only the rest comes and goes
function turning(from, to, x, y, size, m, { a = 1 } = {}) {
    const p = tokens(from), q = tokens(to), most = Array.from({ length: p.length + 1 }, () => new Array(q.length + 1).fill(0));
    for (let i = p.length - 1; i >= 0; i--) for (let j = q.length - 1; j >= 0; j--) most[i][j] = p[i].s === q[j].s ? 1 + most[i + 1][j + 1] : Math.max(most[i + 1][j], most[i][j + 1]);
    const w = size * CHAR;
    for (let i = 0, j = 0; i < p.length || j < q.length; ) {
        if (i < p.length && j < q.length && p[i].s === q[j].s) { token(p[i], x + mix(p[i].at, q[j].at, ease(m)) * w, y, size, a); i++; j++; }
        else if (j >= q.length || (i < p.length && most[i + 1][j] >= most[i][j + 1])) token(p[i], x + p[i++].at * w, y, size, a * (1 - ramp(m, 0, 0.4)));
        else token(q[j], x + q[j++].at * w, y, size, a * ramp(m, 0.6, 1));
    }
}

// ---- blocks: a piece of work, as wide as it is long ----

function block(value, [x, y, w, h], name, { a = 1, did = 1, size = 32, r = 14, pale = value === 'ink' ? 0.1 : 0.16 } = {}) {
    if (a * A <= 0.003 || w <= 0) return;
    const says = (fill, weight) => name && text(name, x + w / 2, y + h / 2 + size * 0.34, { font: `${weight} ${size}px Code`, fill, align: 'center', a });
    if (did < 1) { box(x, y, w, h, paint(value, x, w), a * pale, r); says(INK, 400); }
    if (did <= 0) return;
    c.save();
    c.beginPath();
    c.rect(x, y, w * did, h);
    c.clip();
    box(x, y, w, h, paint(value, x, w), a, r);
    says(WHITE, 700);
    c.restore();
}

// ---- the narration ----

// The second in scene `name` at which sentence `i` begins; or, given a word, that word; `n` picks among equal ones.
const heard = (name, i, word, n = 0) => {
    const line = VOICE.find((s) => s.name === name).lines[i];
    if (!word) return line.at;
    const found = line.words.filter(([w]) => w.replace(/[^\w-]/g, '').split('-')[0] === word)[n];
    if (!found) throw new Error(`no "${word}" in ${name} ${i}: ${line.words.map(([w]) => w).join(' ')}`);
    return found[1];
};
const ended = (name, i) => VOICE.find((s) => s.name === name).lines[i].end;
