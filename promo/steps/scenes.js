// Copyright (c) the OpenCML Organization
// SPDX-License-Identifier: MIT

// The scenes. Above each is the one thing it has to make clear; what does not help with that is not in it.
// A picture never waits on a number of seconds: it moves on the word that says it, which `heard` looks up.

// ---- the wall of cores ----

const SHAPES = [1, 2, 4, 4, 8, 8, 16, 16, 32, 32, 64, 128, 128].map((w, i) => [w, 2 ** i / w]), BEAT = 0.5;
// 2^k cores, k growing smoothly; `work(col, row, n)` is how much of this beat's work core n has done, and its colour
function wall(k, [x, y, w, h], work, a = 1) {
    if (a * A <= 0.003) return;
    const lo = Math.floor(k), fit = (j) => { const [cols, rows] = SHAPES[Math.min(12, j)]; return Math.min(w / cols, h / rows); }, dot = c.getTransform().a;
    let cell = Math.exp(mix(Math.log(fit(lo)), Math.log(fit(lo + 1)), k - lo)), gap = cell * 0.16;
    if (k === lo && cell < 40) { cell = Math.floor(cell * dot + 0.01) / dot; gap = Math.max(1, Math.round(cell * dot * 0.16)) / dot; } // even to the pixel
    const [cols, rows] = SHAPES[Math.min(12, Math.round(k))], s = cell - gap;
    c.globalAlpha = a * A;
    c.fillStyle = FAINT;
    c.beginPath();
    for (let r = 0; r < rows; r++) for (let q = 0; q < cols; q++) c.rect(x + q * cell, y + r * cell, s, s);
    c.fill();
    for (let q = 0; q < cols; q++) for (let r = 0; r < rows; r++) {
        const [did, color = INK] = work(q, r, r * cols + q, cols, rows);
        if (did > 0) { if (c.fillStyle !== color) c.fillStyle = color; c.fillRect(x + q * cell, y + r * cell, s * Math.min(1, did), s); }
    }
}
const measure = (s, size) => { c.font = `700 ${size}px Head`; c.letterSpacing = `${-0.046 * size}px`; return c.measureText(s).width; };
const FIELD = [L, 330, R - L, 560], thousands = (n) => n.toLocaleString('en-US'), phase = (t) => (t / BEAT) % 1;

// ---- one core, and thousands ----

// Pieces of work one after another on one core. The years are evenly apart. Up to 2005 each piece is a good deal shorter
// than the last; from then on it still is, but only by a little.
const YEAR = 28, FLAT = 30 * YEAR, NOW = 51 * YEAR, LEAST = 5;
const SHRINK = (() => { const w = Array.from({ length: 16 }, (_, i) => 0.832 ** i), sum = w.reduce((a, b) => a + b); return w.map((v) => (v * FLAT) / sum); })();
const WORKED = (() => { const all = []; let x = 0; for (const w of SHRINK) { all.push([x, w]); x += w; } while (x < NOW) { const w = mix(SHRINK.at(-1), LEAST, (x - FLAT) / (NOW - FLAT)); all.push([x, w]); x += w; } return all; })();
function* pieces(from, to) {
    for (const [x, w] of WORKED) if (x < to && x + w > from) yield [x, w];
    const end = WORKED.at(-1)[0] + WORKED.at(-1)[1];
    for (let x = end + Math.max(0, Math.floor((from - end) / LEAST)) * LEAST; x < to; x += LEAST) yield [x, LEAST];
}
// the years go by faster and faster, up to the one in which that is over
const YEARS = (p) => 0.5 * p + 0.5 * p ** 2.6;
const CORE = 0.84; // of the height of a row, the rest is the space to the next
const CORES = 6; // the height of a row of the wall
// the cores with nothing to do, from the height `top` down
function idle(top, bottom, pitch, [left, right], a) {
    if (a * A <= 0.003) return;
    c.globalAlpha = 0.5 * a * A;
    c.fillStyle = FAINT;
    c.beginPath();
    for (let y = top; y < bottom; y += pitch) c.roundRect(left, y, right - left, Math.min(pitch * CORE, bottom - y), Math.min(8, pitch * 0.09));
    c.fill();
}
// what is below the wall goes on, out of the picture
const fade = (from, to) => { const g = c.createLinearGradient(0, from, 0, to); g.addColorStop(0, `${BG}00`); g.addColorStop(1, BG); c.globalAlpha = 1; c.fillStyle = g; c.fillRect(0, from, 1920, 1080 - from); };
// A row is a core, from left to right is time, and a block is a piece of work: that is the whole picture.
// The pieces got shorter until they hardly could, and from then on there are more and more rows, each from the year it is
// there; and a program comes a step at a time.
function hardware(t) {
    const begin = 0.35, stop = heard('wall', 1, '2005') - 0.1, more = heard('wall', 2, 'more') - 0.5, all = heard('wall', 2, 'thousands'), dry = heard('wall', 3, 'but') - 0.1, comes = heard('wall', 3, 'programs') - 0.6, close = heard('wall', 3, 'after');
    // the work done so far, where on the picture that is, and how wide a unit of it is
    const slow = (u) => 34 * (1 - Math.exp(-Math.max(0, u - stop) / 0.4)) + 9 * Math.max(0, u - stop), h0 = FLAT + slow(more), grown = glide(ramp(t, more, all + 0.2));
    const h = t < more ? FLAT * YEARS(ramp(t, begin, stop)) + slow(t) : mix(h0, NOW, grown) + LEAST * pace(Math.max(0, (t - all + 0.6) / (2 * BEAT)));
    const pan = glide(ramp(t, all - 0.5, all + 0.9)), S = mix(1, 7.5, pan), head = mix(L + h, 1640, pan), gone = 2300 * ramp(t, dry, dry + 1.2) ** 3, X = (w) => head + (w - h) * S - gone;
    // as many rows as the number says, until there is no room for more of them
    const LOG = 12, count = 2 ** (LOG * grown), from = (r) => (r ? mix(h0, NOW, Math.log2(r + 1) / LOG) : 0), near = E(t, close, 1.2), dot = c.getTransform().a, whole = (p) => (p * dot < 16 ? Math.max(2, Math.round(p * dot)) / dot : p);
    const pitch = whole(Math.max(CORES, Math.min(178, 620 / count))), top = Math.round(mix(mix(470, 310, ramp(Math.log2(count), 0, 1.8)), 700, near) * dot) / dot, left = mix(L, 0, pan), right = mix(R, 1920, pan);
    const tall = pitch * dot < 16 ? Math.max(1 / dot, Math.min(pitch - 1 / dot, Math.round(pitch * CORE * dot) / dot)) : pitch * CORE;
    for (let r = 0, y = top; y < 940 && r < count; r++, y = top + r * pitch) {
        const a = r ? clamp((count - r) * 2) : 1, x1 = Math.max(left, gone > 0 ? left : X(from(r)));
        idle(y, y + tall, pitch, [x1, right], a * E(t, 0, 0.4));
        if (gone >= 2300) continue;
        c.globalAlpha = a * A;
        c.fillStyle = INK;
        c.beginPath();
        for (const [x, w] of pieces(Math.max(from(r), h - (head - gone) / S), h)) {
            const x0 = X(x), wide = w * S;
            c.roundRect(x0, y, Math.max(0.5, Math.min(wide - Math.min(7, Math.max(1.4, wide * 0.16)), X(h) - x0)), tall, Math.min(8, tall * 0.1, wide * 0.2));
        }
        c.fill();
    }
    // the years go by with the work
    for (let year = 1975; year <= 2025; year += 10) { const at = (year - 1975) * YEAR; label(year, X(at), top - 24, ramp(h, at, at + 24) * (1 - ramp(pan, 0, 0.3)), { fill: year === 2005 ? INK : DIM }); }
    // the five lines of the next scene: each keeps some of the cores busy, and the next one waits for it
    WORK.forEach(([v, name], i) => block(v, queue(i, top), near > 0.5 ? name : '', { a: E(t, comes + i * 0.06, 0.3), did: work(ramp(t, comes + 0.5 + i * 0.5, comes + 1 + i * 0.5)) }));
    if (count > 3) fade(860, 940);
    const n = Math.min(4096, Math.ceil(count - 0.5));
    big(`${thousands(n)}\u2005core${n > 1 ? 's' : ''}`, L - 6, 230, E(t, 0.1, 0.4) * (1 - ramp(near, 0, 0.35)));
}

// ---- what the lines say, and what they need ----

const WORK = [['q', 'q'], ['k', 'k'], ['v', 'v'], ['score', 'score'], ['out', 'return']], UNIT = 236;
const queue = (i, y) => [330 + i * UNIT + 3, y, UNIT - 6, 78], LANES = [[0, 0], [0, 1], [0, 2], [1, 0], [2, 0]];
// from the queue to its lane: down first, then along
const drop = (a, b, m) => a.map((v, i) => mix(v, b[i], ease(i === 1 ? ramp(m, 0, 0.55) : ramp(m, 0.35, 1))));
const lanes = (i, y) => [330 + LANES[i][0] * UNIT + 3, y + LANES[i][1] * 86, UNIT - 6, 78];
// five pieces of work and what each takes: the graph in small, with the middle of each piece
const TAKES = [[0, 3], [1, 3], [3, 4], [2, 4]];
const LEAN = { x: L, y: 200, pitch: 70, size: 44 };
// The order of the lines is one thing and what each line needs is another, and only the first is written down.
function need(t) {
    const top = heard('need', 1, 'run'), took = 0.5, step = Math.floor((t - top) / took), reads = t > top && step < 5, three = heard('need', 2, 'first') - 0.1, once = heard('need', 2, 'could'), split = heard('need', 4, 'order') - 0.8;
    const threads = [['q', 2, 'q', 4, heard('need', 3, 'q'), 0, 1], ['k', 2, 'k', 4, heard('need', 3, 'k'), 0, 2], ['score', 4, 'score', 5, heard('need', 3, 'scores', 1), 0, 4], ['v', 3, 'v', 5, heard('need', 3, 'v'), 0, 3]];
    // each line is one of the blocks, and says so when they are counted
    const five = heard('need', 1, 'five') - 0.1, hop = (i) => wave(t, five + i * 0.15, 0.42), lift = (i, y) => { const b = queue(i, y); b[1] -= 16 * hop(i); return b; };
    const page = 1 - E(t, split, 0.6), trio = E(t, three, 0.4) * (1 - E(t, threads[0][4] - 1, 0.4)), same = (i) => ramp(t, once + 0.09 * i, once + 0.09 * i + 0.95), wants = E(t, threads[0][4] - 0.9, 0.4);
    for (const [v, , s, use, at, , def] of threads) {
        const from = [def, 4, s.length], to = [use, use === 4 ? PLAIN[4].indexOf(s === 'q' ? 'q @' : 'k.T') : PLAIN[5].indexOf(s === 'v' ? '@ v' : 'score') + (s === 'v' ? 2 : 0), s.length];
        thread(written(LEAN, from, to), hue(v), { a: E(t, at - 0.1, 0.2) * page, did: E(t, at - 0.1, 0.6) });
    }
    PLAIN.forEach((s, l) => code(s, LEAN.x + (l ? 14 * hop(l - 1) : 0), LEAN.y + l * LEAN.pitch + 26 * (1 - E(t, 0.1 + l * 0.08, 0.6)), LEAN.size, { a: page * E(t, 0.1 + l * 0.08, 0.5) * (reads ? (l === step + 1 ? 1 : 0.28) : 1 - 0.75 * trio * (l > 0 && l < 4 ? 0 : 1)), known: E(t, 1.2, 0.8) }));
    for (let l = 1; l < 6; l++) box(L - 26, LEAN.y + l * LEAN.pitch - 34, 7, 44, INK, page * hop(l - 1), 3);
    // the cores under it, as many as there are
    idle(700, 960, CORES, [0, 1920], page);
    if (page > 0) fade(860, 940);
    // the time it takes, under it; then the same five pieces twice, once in each of the two ways
    label('Time', L, 750, page * E(t, top - 0.2, 0.3));
    const m = E(t, split + 0.1, 0.9), order = heard('need', 4, 'order') - 0.2, what = heard('need', 4, 'what') - 0.2, second = heard('need', 5, 'hardware'), first = heard('need', 5, 'code');
    const sides = [[L, order, 'The order we wrote them in', E(t, second, 0.4) * (1 - E(t, first, 0.4))], [990, what, 'What each one depends on', E(t, first, 0.4)]];
    sides.forEach(([x, from, title, quiet], n) => {
        const a = E(t, from, 0.5), q = 1 - 0.75 * quiet, at = (i) => (n ? [[x + 60, 330], [x + 60, 450], [x + 60, 570], [x + 300, 390], [x + 540, 480]][i] : [x + 130, 318 + i * 88]), size = n ? [180, 78] : [330, 66];
        paper(x, 190, 780, 610, a * q, 26);
        label(title, x + 60, 262, a * q, { fill: INK, size: 36 });
        if (n) TAKES.forEach(([i, j]) => thread(across([at(i)[0] + size[0], at(i)[1] + 39], [at(j)[0], at(j)[1] + 39]), hue(WORK[i][0]), { a: a * q, did: E(t, from + 0.6, 0.8) }));
        WORK.forEach(([v, name], i) => {
            const g = ease(ramp(t, split + 0.1, split + 0.9)), rest = lanes(i, 640 + 60 * (1 - g)), to = [...at(i), ...size], put = E(t, from + 0.05 * i, 0.6);
            if (put > 0) block(v, tween(lanes(i, 700), to, put), name, { a: ramp(put, 0, 0.3) * q });
            if (!n && put <= 0.3) { const did = work(ramp(t, top + i * took, top + (i + 1) * took)), before = 1 - E(t, 0.1, 0.6); if (before > 0) block(v, queue(i, 700), name, { a: before }); if (did < 1) block(v, lift(i, 700), name, { did: 0, a: 1 - before }); if (did > 0) block(v, drop(queue(i, 700), lanes(i, 700), same(i)), name, { did, pale: 0, a: (1 - 0.8 * wants * (1 - m)) * (1 - ramp(put, 0, 0.3)) }); }
            if (!n) text(String(i + 1), x + 82, 318 + i * 88 + 45, { font: '700 32px Code', fill: DIM, align: 'center', a: a * q });
        });
    });
}

// ---- the compiler that cannot be sure ----

const CARD = [930, 210, R - 930, 480], SMALL = [[990, 330], [990, 450], [990, 570], [1240, 390], [1490, 480]];
// The graph can be worked out from the text, until there is a line that may do anything: then the lines keep their order.
function guess(t) {
    const S = 36, w = S * CHAR, graph = heard('guess', 0, 'graph') - 0.7, call = heard('guess', 1, 'call') - 0.3, might = heard('guess', 1, 'change') - 0.2, keeps = heard('guess', 2, 'keeps') - 0.3;
    const add = E(t, call, 0.6), m = glide(ramp(t, keeps, keeps + 1.3)), y = (l) => 290 + (l + (l > 1 ? add : 0)) * 74;
    label('Your code', L, 180, E(t, 0.1), { fill: INK, size: 34 });
    label('Inside the compiler', 930, 180, E(t, graph - 0.4), { fill: INK, size: 34 });
    paper(...CARD, E(t, graph - 0.4, 0.5), 26);
    PLAIN.forEach((l, i) => code(l, L, y(i), S, { a: E(t, 0.1 + i * 0.07, 0.5) }));
    code('    save(q)', L + 60 * (1 - add), 290 + 2 * 74, S, { a: add });
    // where a piece is in the graph, and where it is once they stand in a row; the call is the second of them
    const row = (n) => [962 + n * 130, 262 + n * 60, 118, 66], size = [180, 78], at = (i) => tween([...SMALL[i], ...size], row(i ? i + 1 : 0), m), saved = tween([1240, 250, 180, 78], row(1), m);
    const end = ([x, b, u, h], right) => [x + (right ? u : 0), b + h / 2], a = E(t, graph + 0.9, 0.6);
    TAKES.forEach(([i, j]) => thread(across(end(at(i), true), end(at(j), false)), hue(WORK[i][0]), { a: a * (1 - ramp(m, 0, 0.4)) }));
    thread(across(end(at(0), true), end(saved, false)), hue('q'), { a: E(t, call + 1, 0.4) * (1 - ramp(m, 0, 0.4)) });
    for (const i of [1, 2]) { const p = across(end(saved, false), end(at(i), true)), on = E(t, might + i * 0.12, 0.4) * (1 - ramp(m, 0, 0.3)), [x, b] = point(p, i === 1 ? 0.62 : 0.8); thread(p, WRONG, { a: on, did: 0, pale: 0.7 }); box(x - 17, b - 19, 34, 38, WHITE, on, 8); text('?', x, b + 12, { font: '700 34px Code', fill: WRONG, align: 'center', a: on }); }
    const all = [at(0), saved, at(1), at(2), at(3), at(4)];
    for (let i = 0; i < 5; i++) thread(down([all[i][0] + all[i][2] / 2, all[i][1] + all[i][3]], [all[i + 1][0], all[i + 1][1] + all[i + 1][3] / 2]), INK, { a: E(t, keeps + 1 + i * 0.09, 0.3) });
    WORK.forEach(([v, name], i) => { const g = E(t, graph + i * 0.08, 0.7); if (g > 0) block(v, tween([L + 4 * w, y(i + 1) - 34, 300, 46], at(i), g), name, { a: ramp(g, 0, 0.3), size: 26 }); });
    const put = E(t, call + 0.45, 0.7);
    if (put > 0) block('ink', tween([L + 4 * w, 290 + 2 * 74 - 34, 200, 46], saved, put), 'save', { a: ramp(put, 0, 0.3), size: 26 });
}

// ---- the tool that records ----

const KEPT = [0, 1, 2, 3, 4, 8]; // where the lines of the short program are in the long one
// the operations a recording of the short program has, and the one more that a large score adds: the colour, the
// operation, where its block is, the line it comes from, and when it can run
const PIECES = {
    q: ['q', '@ wq', 955, 330, 96, 1, 0], k: ['k', '@ wk', 955, 430, 96, 2, 0], v: ['v', '@ wv', 955, 530, 96, 3, 0], kt: ['k', '.T', 1085, 430, 64, 4, 1], prod: ['score', '@', 1183, 380, 64, 4, 2],
    score: ['score', '/ 4', 1281, 380, 72, 4, 3], less: ['score', '/ 2', 1387, 380, 72, 6, 4], soft: ['score', 'softmax', 1493, 380, 118, 8, 5], out: ['out', '@ v', 1645, 480, 84, 8, 6],
}, OP = 0.26;
// A recording has what was done while it was made: one side of an if, and nothing at all of a print.
function record(t) {
    const S = 36, w = S * CHAR, tool = heard('record', 0, 'tool') - 0.3, run = heard('record', 1, 'runs'), runs = heard('record', 2, 'runs'), more = heard('record', 3, 'until'), large = heard('record', 4, 'large') - 0.4, data = heard('record', 4, 'depends'), one = heard('record', 4, 'one') - 0.1;
    const print = heard('record', 5, 'print') - 0.4, prints = heard('record', 5, 'runs'), again = heard('record', 5, 'graph', 1) - 0.1, nothing = heard('record', 5, 'nothing'), both = heard('record', 6), mine = heard('record', 6, 'wrote') - 0.4, theirs = heard('record', 6, 'runs') - 0.6, odd = E(t, heard('record', 7, 'not') - 0.1, 0.5);
    const m = E(t, more, 0.9), y = (l) => mix(290 + (KEPT.includes(l) ? KEPT.indexOf(l) : l) * 74, 270 + l * 60, m);
    const visits = [1, 2, 3, 4, 8].map((l, i) => [run + 0.2 + i * 0.62, l]), redo = [[one, 5], [one + 1.1, 6]];
    const at = t < run ? -1 : t < runs - 0.9 ? visits.findLast(([s]) => t >= s)?.[1] ?? -1 : t >= one && t < print ? redo.findLast(([s]) => t >= s)[1] : t >= prints - 0.1 && t < again - 0.4 ? 7 : -1;
    const focus = t < runs - 0.9 && at > 0 ? [at] : t >= large && t < print ? [5, 6] : t >= print && t < again - 0.3 ? [7] : null;
    const left = 1 - 0.7 * E(t, theirs, 0.3) * (1 - E(t, heard('record', 7) - 0.1, 0.3)), right = 1 - 0.7 * E(t, mine, 0.3) * (1 - E(t, theirs, 0.3));
    const panel = E(t, tool, 0.5);
    paper(930, 210, R - 930, 480, panel * right, 26);
    label('Your code', L, 180, E(t, 0.1) * (1 - E(t, both, 0.3)), { fill: INK, size: 34 });
    label('The program you wrote', L, 180, E(t, both + 0.2, 0.3) * left, { fill: INK, size: 34 });
    label('The recorded graph', 930, 180, panel * (1 - E(t, both, 0.3)), { fill: INK, size: 34 });
    label('The program that runs', 930, 180, E(t, both + 0.2, 0.3) * right, { fill: INK, size: 34 });
    PYTHON.forEach((s, l) => {
        const a = (KEPT.includes(l) ? E(t, 0.1) : ramp(m, 0.5, 1)) * left * (focus && !focus.includes(l) ? 0.28 : 1);
        if (l >= 5 && l <= 7) box(L + 4 * w - 8, y(l) - 34, (PYTHON[l].length - 4) * w + 16, 46, WRONG, 0.13 * odd, 8);
        code(s, L, y(l), S, { a });
    });
    if (at > 0) box(L - 26, y(at) - 28, 7, 36, INK, 1, 3);
    // the two answers the test can have, beside it
    const answers = E(t, data, 0.3) * (1 - E(t, print - 0.2, 0.3)), x = L + 25 * w + 40;
    [[RUNS[0].top.toFixed(2), 'yes', 5, data, HUE.k], [RUNS[1].top.toFixed(2), 'no', 6, data + 0.45, DIM]].forEach(([v, says, l, from, fill], i) => label(`${v}: ${says}`, x, y(l) - 4, answers * E(t, from, 0.3) * (i && t >= one ? 0.3 : 1), { fill, size: 30 }));
    // the pieces come as their lines are run, and are worked through when the graph runs
    const less = E(t, one + 1.2, 0.6), come = Object.fromEntries(Object.entries(PIECES).map(([id, [, , , , , l]]) => [id, id === 'less' ? one + 1.2 : visits.find(([, m]) => m === l)[0] + ({ prod: 0.14, score: 0.28, out: 0.2 }[id] || 0)]));
    const well = heard('record', 3, 'works') - 0.1; // and once more, quickly, as it can be run as often as one likes
    const did = (id) => { const [from, op] = t >= again ? [again, OP] : t >= well ? [well, 0.09] : [runs, OP], n = PIECES[id][6]; return t < runs || (t < again && t > more - 0.05) ? 0 : work(ramp(t, from + n * op, from + (n + 1) * op)); };
    const rect = (id) => [PIECES[id][2], PIECES[id][3], PIECES[id][4], 72], mid = (id, end) => { const [a, b, u, h] = rect(id); return [a + (end ? u : 0), b + h / 2]; };
    for (const [a, b, on] of [['q', 'prod', 1], ['k', 'kt', 1], ['kt', 'prod', 1], ['prod', 'score', 1], ['score', 'soft', 1 - less], ['score', 'less', less], ['less', 'soft', less], ['soft', 'out', 1], ['v', 'out', 1]]) thread(across(mid(a, true), mid(b, false)), hue(PIECES[a][0]), { a: E(t, Math.max(come[a], come[b]) + 0.2, 0.4) * right * on, did: did(a) });
    for (const [id, [v, name, , , , l]] of Object.entries(PIECES)) {
        const g = E(t, come[id] + 0.1, 0.5), r = rect(id);
        if (g > 0) block(v, tween([L + 4 * w, y(l) - 34, 300, 46], r, g), name, { a: ramp(g, 0, 0.3) * right, did: did(id), size: 24, pale: 0.2 });
    }
    outline(PIECES.less[2] - 7, PIECES.less[3] - 7, 86, 86, WRONG, 5, odd, 18);
    // what has been printed, each time
    const out = E(t, prints, 0.3);
    label('Printed while recording', L, 850, out * left);
    text(RUNS[0].prints, 560, 850, { font: '700 32px Code', a: E(t, prints + 0.3, 0.2) * left });
    label('Printed when the graph runs', 930, 850, E(t, again, 0.3) * right);
    label('nothing', 1370, 850, E(t, nothing, 0.3) * right, { fill: WRONG });
}

// ---- one program ----

const STAY = [960, 470, 1], SEAT = [960, 500];
let mark = null; // the wordmark, once it is loaded
function logo(x, y, w, a) {
    if (!mark || a * A <= 0.003) return;
    c.globalAlpha = a * A;
    c.drawImage(mark, x, y, w, (w * 1024) / 2423);
}

// The code is ordinary code, and what it says is the graph: the page lets go of it, and nothing of it is missing.
function camel(t) {
    const name = heard('camel', 0, 'camel'), says = heard('camel', 1) - 0.1, still = heard('camel', 2), list = heard('camel', 3) - 0.2, away = heard('camel', 3, 'becomes') + 0.1, m = ramp(t, away, away + 3), itself = heard('camel', 4) + 0.4;
    const seen = E(t, name - 0.3, 0.5) * (1 - E(t, still - 0.5, 0.4));
    logo((1920 - 700) / 2, 300, 700, seen);
    big('The graph is the program.', 960, 730 + 40 * (1 - E(t, says, 0.7)), E(t, says, 0.5) * seen, { size: 72, align: 'center' });
    if (m >= 1) return view(STAY, () => graph(() => 0, { lit: (id) => wave(t, itself + (NODES[id].at[0] / 1880) * 1.3, 0.5) }), SEAT);
    if (m > 0) return view([960, 470, 1], () => lifted(m), [960, mix(470, SEAT[1], ease(m))]);
    if (t < still - 0.4) return;
    const threads = E(t, list, 0.9);
    SOURCE.forEach((s, l) => code(s, PAGE.x, PAGE.y + l * PAGE.pitch + 26 * (1 - E(t, still - 0.1 + l * 0.07, 0.6)), PAGE.size, { a: E(t, still - 0.1 + l * 0.07, 0.45) }));
    for (const [from, , def, use] of EDGES) if (def && from !== 'x') thread(written(PAGE, def, use), hue(NODES[from].value), { a: ramp(threads, 0, 0.3), did: threads });
}

// ---- what a graph has to answer for ----

// the four questions, and the one being answered
function asked(n, a) {
    let x = L;
    ['Order', 'Choice', 'Writing', 'Change'].forEach((s, i) => { label(s, x, 100, a, { fill: i === n ? INK : '#b9b9c0', size: 32 }); c.font = '600 32px Head'; c.letterSpacing = '0px'; const w = c.measureText(s).width; if (i === n) box(x, 116, w * E(1, 0, 1), 5, INK, a, 3); x += w + 44; });
}
const SHORT = ["println('start')", 'let q = x @ wq', 'let k = x @ wk', 'let s = q @ transpose(k)', 'println(s)'];
// The number of a line says nothing any more: one thing waits for another for its value, or for what both of them use.
function ordered(t) {
    const S = 40, y = (l) => 340 + l * 88, lines = heard('order', 0, 'order', 1) - 0.2, none = heard('order', 0, 'no') - 0.2, lift = heard('order', 0, 'graph') - 0.3, value = heard('order', 1, 'value') - 0.2, uses = heard('order', 1, 'something') - 0.2, prints = heard('order', 2, 'prints') - 0.2, free = heard('order', 2, 'everything');
    asked(0, E(t, 0.1, 0.4));
    paper(930, 230, R - 930, 560, E(t, lift - 0.2, 0.5), 26);
    SHORT.forEach((s, l) => {
        code(s, L, y(l) + 26 * (1 - E(t, 0.3 + l * 0.07, 0.6)), S, { a: E(t, 0.3 + l * 0.07, 0.45) });
        const g = E(t, lines + l * 0.09, 0.4), off = E(t, none + l * 0.03, 0.35);
        text(String(l + 1), L - 34 - 16 * (1 - g) - 30 * off, y(l), { font: '400 30px Code', fill: DIM, align: 'right', a: g * (1 - off) });
    });
    const at = [[985, 320, 200, 84], [985, 490, 170, 84], [985, 640, 170, 84], [1255, 565, 150, 84], [1520, 430, 200, 84]], names = ['println', '@ wq', '@ wk', '@', 'println'], of = ['ink', 'q', 'k', 'score', 'ink'];
    const end = (i, right) => [at[i][0] + (right ? at[i][2] : 0), at[i][1] + 42], run = [[0, 0.5], [0, 0.6], [0, 0.6], [0.7, 1.3], [1.4, 1.9]], did = (i) => work(ramp(t, free + run[i][0], free + run[i][1])), came = (i) => ease(ramp(t, free + run[i][1] - 0.05, free + run[i][1] + 0.15));
    for (const [i, j] of [[1, 3], [2, 3], [3, 4]]) thread(across(end(i, true), end(j, false)), hue(of[i]), { a: E(t, value, 0.6), did: t < free ? 0 : came(i), pale: 0.45, dot: true });
    // what both prints use is a line of its own
    const both = across(end(0, true), [at[4][0], at[4][1] + 26]);
    thread(both, INK, { a: E(t, uses, 0.6), did: t < free ? E(t, uses, 0.8) : 1 });
    label('the screen', 1370, 340, E(t, uses + 0.3, 0.4), { fill: INK, align: 'center' });
    names.forEach((s, i) => { const g = E(t, lift + i * 0.09, 0.7), r = tween([L, y(i) - 36, 420, 50], at[i], g); if (g > 0) block(of[i], r, s, { a: ramp(g, 0, 0.3), did: did(i), size: 29 }); });
    for (const i of [0, 4]) halo(at[i], INK, wave(t, prints + (i ? 0.45 : 0), 1));
}
// What happens to be chosen is not in the graph, the choice is; and rounds stand in a row or side by side.
function choosing(t) {
    const S = 40, there = heard('choice', 0, 'choice') - 0.2, sides = heard('choice', 0, 'both') - 0.2, round = heard('choice', 1) - 0.3, goes = heard('choice', 1, 'round') - 0.1, write = heard('choice', 2, 'each', 1) - 0.3, once = heard('choice', 2, 'all') - 0.1;
    asked(1, E(t, 0.1, 0.4));
    const first = 1 - E(t, round - 0.2, 0.4), taken = E(t, sides, 0.6);
    code('let score = if max(raw) > 4.0 then raw / 2.0 else raw', L, 230, S, { a: E(t, 0.3, 0.5) * first });
    // once, one side was taken; the graph has the two of them
    const one = E(t, heard('choice', 0, 'happened') - 0.2, 0.7), a = E(t, there + 0.3, 0.6) * first, seen = E(t, heard('choice', 0, 'if') - 0.2, 0.6);
    if (a > 0) view([1144, 305, 1.68], () => {
        const ran = one * (1 - seen), a1 = a * seen;
        halo(rect('if'), hue('score'), a1 * wave(t, sides, 1.6), 18);
        holder(a1);
        thread(way('raw', 'top'), hue('score'), { a, did: 0, dot: true });
        thread(way('top', 'test'), INK, { a, did: 0, dot: true });
        thread(across(side('raw', true), side('score', false)), hue('score'), { a: a - a1, did: ran, dot: true });
        for (const [p, q] of [['test', 'if'], ['raw', 'half'], ['raw', 'same'], ['half', 'if'], ['same', 'if'], ['if', 'score']]) thread(way(p, q), hue(NODES[p].value), { a: a1, did: 0, dot: q !== 'if' || p === 'test' });
        for (const id of ['raw', 'top', 'test', 'half', 'same', 'score']) {
            const { at: [cx, cy], h, value, name, word } = NODES[id];
            card(id, 1, id === 'raw' ? E(t, there + 0.5, 0.9) : id === 'score' ? ran : 0, { a: word ? a1 : a });
            if (name) text(name[0], cx, cy - h / 2 - PAD - 14, { font: '700 32px Code', fill: hue(value, 0.72), align: 'center', a });
        }
        text('if', ...over('if'), { font: '400 20px Code', fill: DIM, align: 'center', a: a1 });
    }, [960, 600]);
    // rounds: each after the last, and then all of them together
    const b = E(t, round, 0.5), m = (i) => ease(ramp(t, write + 0.3 + i * 0.05, write + 1.2 + i * 0.05)), N = 6;
    turning('let out = loop s = start for x in xs do step(s, x)', 'let out = each for x in xs do attention(x)', L, 230, S, ramp(t, write, write + 0.8), { a: b });
    paper(L, 310, R - L, 580, b, 26);
    const place = (i) => tween([L + 50 + i * 258, 560, 220, 80], [740, 354 + i * 86, 440, 62], m(i)), wide = E(t, write + 0.9, 0.6), done = work(ramp(t, once, once + 0.8));
    for (let i = 0; i < N - 1; i++) { const p = place(i), q = place(i + 1); thread(across([p[0] + p[2], p[1] + p[3] / 2], [q[0], q[1] + q[3] / 2]), hue('file'), { a: b * (1 - E(t, write, 0.3)), did: E(t, goes + (i + 1) * 0.36 - 0.06, 0.15), dot: true }); }
    // what the rounds are given, and what they make together
    const ends = [[250, 520, 170, 160], [1500, 520, 170, 160]];
    for (let i = 0; i < N; i++) { const p = place(i), y = p[1] + p[3] / 2; thread(across([420, 600], [p[0], y]), hue('file'), { a: b * wide, did: E(t, once - 0.45, 0.4), dot: true }); thread(across([p[0] + p[2], y], [1500, 600]), hue('file'), { a: b * wide, did: E(t, once + 0.7, 0.4), dot: true }); }
    ends.forEach((r, i) => block('file', r, i ? 'out' : 'xs', { a: b * wide, did: i ? work(ramp(t, once + 1, once + 1.5)) : 1, size: 34 }));
    for (let i = 0; i < N; i++) { const g = m(i), row = work(ramp(t, goes + i * 0.36, goes + (i + 1) * 0.36)) * (1 - E(t, write, 0.3)); block('file', place(i), g > 0.5 ? `attention(x${i + 1})` : 'step', { a: b, did: t < write + 0.3 ? row : done, size: 28 }); }
}
// Two ways to write a thing, and one graph.
function written_twice(t) {
    const S = 42, y = (l) => 390 + l * 84, names = heard('same', 1, 'names') - 0.3, swap = heard('same', 1, 'swap') - 0.1, equal = heard('same', 2, 'same') - 0.2, left = heard('same', 2, 'computation') - 0.3;
    asked(2, E(t, 0.1, 0.4));
    const [as, to] = [['q', 'k', 'v', 's'], ['a', 'b', 'c', 'd']].map(([q, k, v, r]) => [`let ${q} = x @ wq`, `let ${k} = x @ wk`, `let ${v} = x @ wv`, `let ${r} = ${q} @ transpose(${k}) / 4.0`, `return softmax(${r}) @ ${v}`]), g = E(t, swap, 0.9), quiet = 1 - 0.65 * E(t, left, 0.6);
    as.forEach((s, l) => {
        const over = l === 0 ? 1 : l === 2 ? -1 : 0; // the first and the third change places, one round each side
        turning(s, to[l], L + over * 46 * Math.sin(Math.PI * g), y(l) + over * 168 * g, S, ramp(t, names + l * 0.06, names + 0.8 + l * 0.06), { a: E(t, 0.3 + l * 0.07, 0.45) * quiet });
    });
    paper(990, 230, 780, 610, E(t, 0.4, 0.5), 26);
    const at = [[1040, 340], [1040, 480], [1040, 620], [1290, 410], [1540, 520]], does = ['@ wq', '@ wk', '@ wv', '@ T / 4.0', 'softmax @'];
    TAKES.forEach(([i, j]) => thread(across([at[i][0] + 180, at[i][1] + 42], [at[j][0], at[j][1] + 42]), hue(WORK[i][0]), { a: E(t, 1, 0.6) }));
    WORK.forEach(([v], i) => { block(v, [...at[i], 180, 84], does[i], { a: E(t, 0.5 + i * 0.07, 0.5), size: 27 }); halo([...at[i], 180, 84], hue(v), wave(t, equal + (at[i][0] - 1040) / 1400, 1.1)); });
}

// ---- running it ----

const key = (a, b) => (b ? `${a} ${b}` : a);
// how much of the graph is there once it has run on the input it is given: one side of the if has no work done
const finished = (a, b) => [a, b].includes(RUNS[input].half ? 'same' : 'half') ? 0 : 1;
const FAST = { x: [0, 0.01], q: [0.3, 0.8], k: [0.3, 0.8], v: [0.3, 0.8], kt: [0.9, 1.05], prod: [1.15, 1.45], raw: [1.5, 1.6], top: [1.68, 1.74], test: [1.8, 1.86], same: [1.92, 1.96], if: [1.98, 1.99], score: [2, 2.25], most: [2.35, 2.42], soft: [2.35, 2.65], print: [2.48, 2.65], out: [2.75, 3.1] };
// A thing starts when what it needs is there, and for no other reason. The numbers are the real ones.
function running(t) {
    const ready = heard('run', 0, 'ready'), go = heard('run', 1, 'start') - 0.1, wait = heard('run', 2, 'wait'), pick = heard('run', 3, 'picks'), side1 = heard('run', 3, 'side'), prints = heard('run', 4, 'print'), value = heard('run', 4, 'value'), nothing = heard('run', 4, 'no'), second = ended('run', 4) + 0.5;
    const at = {
        x: [heard('run', 0, 'runs'), heard('run', 0, 'runs') + 0.9], 'x q': [ready - 0.6, ready], 'x k': [ready - 0.6, ready], 'x v': [ready - 0.6, ready], q: [go, go + 1.3], k: [go, go + 1.3], v: [go, go + 1.3], 'v out': [go + 1.3, go + 2.8],
        'k kt': [go + 1.3, go + 1.5], kt: [go + 1.5, go + 2], 'q prod': [wait - 0.5, wait], 'kt prod': [wait - 0.5, wait], prod: [wait + 0.2, wait + 1.5], 'prod raw': [wait + 1.5, wait + 1.65], raw: [wait + 1.65, wait + 2],
        'raw top': [pick - 0.9, pick - 0.7], top: [pick - 0.7, pick - 0.5], 'top test': [pick - 0.5, pick - 0.35], test: [pick - 0.35, side1 - 0.1], 'test if': [side1 - 0.1, side1 + 0.2], 'raw half': [side1 + 0.2, side1 + 0.5], half: [side1 + 0.5, side1 + 1], 'half if': [side1 + 1, side1 + 1.15], if: [side1 + 1.1, side1 + 1.15], 'if score': [side1 + 1.15, side1 + 1.3], score: [side1 + 1.3, side1 + 1.9],
        'score most': [prints, prints + 0.3], 'score soft': [prints, prints + 0.3], most: [prints + 0.3, value], 'most print': [value, value + 0.2], print: [value + 0.2, value + 1], soft: [value + 0.2, value + 1.4], 'soft out': [nothing, nothing + 0.4], out: [nothing + 0.4, nothing + 1.4],
    };
    const later = t > second, u = t - second - 0.1;
    input = later ? 1 : 0;
    const did = (a, b) => {
        if (!finished(a, b)) return 0;
        if (!later) return (b ? ease : work)(ramp(t, ...at[key(a, b)]));
        return b ? ease(ramp(u, FAST[b === 'same' ? 'test' : a][1], FAST[b][0])) : work(ramp(u, ...FAST[a]));
    };
    const cam = camera(t, [[0, STAY], [go - 1.1, [400, 480, 1.35], 1.1], [wait - 0.9, [560, 385, 1.5], 1], [pick - 0.9, [1180, 310, 1.55], 1.1], [prints - 0.6, [1590, 270, 1.4], 1.1], [nothing + 0.7, STAY, 1.1]]);
    view(cam, () => {
        graph(did, { lit: (id) => (id !== 'x' && id !== 'if' ? Math.sin(Math.PI * did(id)) : 0) });
        // a score is a row of the one against a column of the other
        const n = clamp(Math.floor(did('prod') * 39 - 1.5), 0, 35), on = did('prod') > 0 && did('prod') < 1 ? 1 : 0, [i, j] = [Math.floor(n / 6), n % 6];
        const around = (id, r0, r1, c0, c1) => { const { at: [cx, cy], w, h, cell } = NODES[id]; outline(cx - w / 2 + c0 * cell - 1, cy - h / 2 + r0 * cell - 1, (c1 - c0) * cell + 2, (r1 - r0) * cell + 2, INK, 2.2, on, 3); };
        around('q', i, i + 1, 0, 16);
        around('kt', 0, 16, j, j + 1);
        around('prod', i, i + 1, j, j + 1);
        // the number the test is about, and the number that is printed
        text(`${RUNS[input].top.toFixed(2)} > 4.0: ${RUNS[input].half ? 'yes' : 'no'}`, NODES.test.at[0] + 68, NODES.test.at[1] + 7, { font: '700 20px Code', a: did('test') });
        text(RUNS[input].prints, NODES.print.at[0] + 66, NODES.print.at[1] + 9, { font: '700 26px Code', a: ramp(did('print'), 0.8, 1) });
        label('A second input', NODES.x.at[0], NODES.x.at[1] + 88, later ? E(t, second, 0.3) : 0, { size: 24, align: 'center', fill: INK });
    }, SEAT);
}

// ---- a graph as a value ----

// The graph from further off, with each node a block. `back` is how much of the way back is there, which is what a
// gradient adds: the same steps in the other order. `many` is a batch, and `twice` the transposes that undo each
// other. `went` says how much of a node has run, on the way there and on the way back.
const EDGE = 20, MIRROR = 3778, SPAN = 1879, WHOLE = 3572;
// The way back, for the loss 0.5 * sum((out - y) ** 2) and the weight wq: out - y; @ transpose(v); what softmax does to
// a change, which needs its own result; the side of the `if` that was taken; / 4.0; @ transpose(transpose(k)); and
// transpose(x) @, the gradient. k and v have no way back, as nothing is asked about their weights.
const BACK = ['out', 'soft', 'if', 'half', 'same', 'score', 'raw', 'prod', 'q'];
// what each of these reads that the way there has computed: from a side of the one to a side of the other, and how far down
const READS = [['soft', 'score', 660], ['v', 'soft', 790], ['test', 'if', -60], ['k', 'prod', 930], ['x', 'q', 1120]];
function shape([cx, cy, zoom], { a = 1, back = 0, room = back, reads = back, many = 0, inputs = many, twice = 0, mark = 0, went = () => 1 } = {}) {
    if (a <= 0) return;
    const wide = mix(SPAN / 2, WHOLE / 2, room), far = (id) => (id === 'q' ? 3458 : MIRROR - NODES[id].at[0]), start = EDGE;
    // the way back opens from where the way there ends, one step after another, and a batch goes through from the left
    const open = (id) => { const u = 0.55 * ((far(id) - MIRROR / 2) / (MIRROR / 2)); return ease(ramp(back, u, u + 0.4)); };
    const lots = (id, there) => { if (id === 'x' && !there) return inputs; const u = 0.6 * ((there ? far(id) : NODES[id].at[0]) / (MIRROR + 200)); return ease(ramp(many, u, u + 0.4)); };
    c.save();
    c.translate(cx, cy);
    c.scale(zoom, zoom);
    c.translate(-(start + wide - 10), -450);
    const rect = (id, there) => { const { at: [x, y], w, h } = NODES[id], W = w + 2 * PAD, H = h + 2 * PAD; return [(there ? far(id) - 150 * (1 - open(id)) : x) - W / 2, (there && id === 'q' ? 345 : y) - H / 2, W, H]; };
    const end = (id, there, right) => { const [x, y, w, h] = rect(id, there); return [x + (right ? w : 0), y + h / 2]; };
    const way = (from, to) => {
        if (from === 'test') { const [x, y, w, h] = rect(from); return down([x + w / 2, y + h], [x + w / 2, rect(to)[1]]); }
        return across(end(from, false, true), end(to, false, to === 'if'));
    };
    // under the graph, or for the test over it
    const read = ([from, to, y]) => {
        const [x, b, w, h] = rect(from), [x1, b1, w1, h1] = rect(to, true), up = from === 'test', aside = from === 'v' || from === 'k', x0 = aside ? x + w : x + w / 2;
        return [x0, aside ? b + h * 0.8 : up ? b : b + h, aside ? x0 + 160 : x0, y, x1 + w1 / 2, y, x1 + w1 / 2, up ? b1 : b1 + h1];
    };
    const holds = (there, on) => { box(...rect('if', there), WHITE, on, 18); outline(...rect('if', there), '#d6d6df', 5, on, 18); };
    if (back > 0) holds(true, a * ramp(open('if'), 0, 0.3));
    holds(false, a);
    for (let layer = Math.max(many, inputs) > 0 ? 3 : 0; layer >= 0; layer--) {
        const b = (id, there) => (layer ? 0.34 * lots(id, there) : 1), moved = (id, there) => { const [x, y, w, h] = rect(id, there), by = layer * 13 * lots(id, there); return [x + by, y - by, w, h]; };
        if (back > 0) {
            if (!layer) for (const r of READS) thread(read(r), hue(NODES[r[0]].value), { a: a * 0.6 * ramp(reads, 0, 0.2) * ramp(open(r[1]), 0.75, 1), did: went(r[1], true) > 0 ? ease(reads) : 0, width: 4, pale: 0.25, dot: reads >= 1 });
            for (const [from, to] of EDGES) if (BACK.includes(from) && BACK.includes(to) && !layer) thread(across(end(to, true, to !== 'if'), end(from, true, false)), hue(NODES[to].value), { a: a * ramp(Math.min(open(from), open(to)), 0.75, 1), did: went(from, true) > 0 ? 1 : 0, width: 5, pale: 0.3 });
            for (const id of BACK) if (id !== 'if') {
                const r = moved(id, true), { value } = NODES[id];
                if (!layer) box(...r, WHITE, a * ramp(open(id), 0, 0.2), 14);
                box(...r, paint(value, r[0], r[2]), a * b(id, true) * ramp(open(id), 0, 0.3) * mix(0.16, 0.5, went(id, true)), 14);
                if (!layer) outline(...r, hue(value), 5, a * ramp(open(id), 0, 0.3), 14);
            }
            // the right answer, which the result is measured against
            const [x, y, w] = rect('out', true), on = a * ramp(open('out'), 0.5, 1), mid = x + w / 2;
            if (!layer) { thread(down([mid, y - 70], [mid, y]), INK, { a: on, width: 5 }); block('ink', [mid - 34, y - 126, 68, 60], 'y', { a: on, size: 38 }); }
            if (!layer) thread(across(end('out', false, true), end('out', true, false)), hue('out', 0.9), { a: a * ramp(open('out'), 0.6, 1), width: 5 });
        }
        if (!layer) for (const [from, to] of EDGES) thread(way(from, to), hue(NODES[from].value), { a, did: went(to) > 0 ? 1 : 0, width: 5 });
        for (const id of Object.keys(NODES)) if (id !== 'if') {
            const r = moved(id, false), { value } = NODES[id];
            if (!layer) box(...r, WHITE, a, 14);
            box(...r, paint(value, r[0], r[2]), a * b(id) * mix(0.2, 1, went(id)), 14);
        }
    }
    // k is transposed for the scores, and once more on the way back
    if (twice > 0 && reads > 0.7) {
        const p = point(read(READS[3]), 0.7), s = 62;
        for (const i of [-1, 1]) box(p[0] + i * (s / 2 + 3) * twice - s / 2, p[1] - s / 2, s, s, between('#9a9aa1', INK, mark), a * ramp(twice, 0, 0.4), 8);
        for (const i of [-1, 1]) text('T', p[0] + i * (s / 2 + 3) * twice, p[1] + 13, { font: '700 36px Code', fill: WHITE, align: 'center', a: a * ramp(twice, 0.4, 0.8) });
    }
    c.restore();
}
// A graph goes in and a graph comes out, whatever is asked of it, and so one thing can be asked after another.
function handed(t) {
    input = 1;
    const val = heard('value', 1, 'graph'), pass = heard('value', 1, 'pass'), grad = heard('value', 3, 'grad'), given = heard('value', 3, 'returns'), vm = heard('value', 5, 'v'), batch = heard('value', 5, 'returns'), waste = heard('value', 6, 'transposing') - 0.2, rule = heard('value', 7, 'write'), fn = heard('value', 7, 'function'), every = heard('value', 7, 'everywhere'), each = heard('value', 8) - 0.4;
    const m = E(t, heard('value', 0, 'compiler') - 0.7, 1.2), room = glide(ramp(t, heard('value', 3) - 0.3, heard('value', 3) + 0.9)), back = ramp(t, given - 0.1, given + 2.4), reads = ramp(t, heard('value', 4, 'use') - 0.2, heard('value', 4, 'use') + 1.3), many = ramp(t, batch - 0.1, batch + 1.5), inputs = E(t, heard('value', 5, 'many') - 0.1, 0.8), stage = 1 - E(t, each, 0.5), away = ramp(m, 0, 0.5);
    asked(3, ramp(m, 0.45, 0.9));
    if (m < 1) view([960, 470, mix(1, 0.72, m)], () => graph(finished, { a: 1 - away, names: 1 - away, works: 1 - away }), [960, mix(SEAT[1], 580, m)]);
    const zoom = Math.exp(mix(Math.log(mix(1, 0.72, m)), Math.log(0.44), room)), twice = E(t, heard('value', 4, 'use') + 1, 0.4) * (1 - E(t, every, 0.7));
    // held as one thing, which is what it takes to be handed over
    const held = E(t, heard('value', 1, 'value') - 0.2, 0.5) * (1 - ramp(room, 0, 0.5)), near = glide(ramp(t, heard('value', 6, 'wasted') - 0.6, heard('value', 6, 'wasted') + 0.7)) * (1 - glide(ramp(t, every - 0.9, every + 0.3)));
    paper(960 - 770, 226, 1540, 640, held, 30);
    view([mix(960, 1300, near), mix(540, 575, near), mix(1, 1.35, near)], () => shape([960, mix(mix(SEAT[1], 580, m) - 14.4, 540, room), zoom], { a: away * stage, back, reads, room, many, inputs, twice, mark: E(t, waste, 0.3) }));
    label('gradient of wq', 1762, 850, ramp(back, 0.8, 1) * stage * (1 - ramp(near, 0, 0.2)) * (1 - E(t, rule - 0.3, 0.3)), { fill: INK, align: 'right' });
    label('input', 158, 850, ramp(back, 0.8, 1) * stage * (1 - ramp(inputs, 0, 0.3)), { fill: INK });
    label('32 inputs at once', 158, 850, ramp(inputs, 0.4, 1) * stage * (1 - ramp(near, 0, 0.2)) * (1 - E(t, rule - 0.3, 0.3)), { fill: INK });
    // what has been asked, as it is written
    const S = 46, says = ['attention', 'loss', 'grad(loss)', 'vmap(grad(loss))', 'vmap(grad(loss))->rewrite<[untwist]>'], when = [heard('value', 2, 'loss') - 0.1, grad - 0.1, vm - 0.1, fn - 0.1], i = when.findLastIndex((w) => t >= w);
    const shown = E(t, pass - 0.3, 0.4) * stage;
    if (i < 0) code(says[0], L, 194, S, { a: shown });
    else turning(says[i], says[i + 1], L, 194, S, ramp(t, when[i], when[i] + 0.8), { a: shown });
    // what the loss is
    const LOSS = ['let d = attention<wq, wk, wv>(x) - y', 'return sum(d * d) / 2.0'], told = heard('value', 2, 'measure') - 0.2, over = 1 - E(t, heard('value', 3) - 0.2, 0.4);
    LOSS.forEach((l, i) => code(l, L + 40, 912 + i * 48, 32, { a: E(t, told + i * 1.6, 0.5) * over }));
    // what is looked for, and what takes its place
    const RULE = ['rule untwist(m: f32[...]) { transpose(transpose(m))', ' => m }'], cancel = E(t, heard('value', 7, 'cancel') - 0.1, 0.5);
    code(RULE[0], L, 850, 36, { a: E(t, rule, 0.4) * stage });
    code(RULE[1], L + RULE[0].length * 36 * CHAR + 40 * (1 - cancel), 850, 36, { a: cancel * stage });
    // all of it in one row
    const W = 340, G = (R - L - 4 * W) / 3, names = ['loss', 'its gradient', 'on a batch', 'less work'];
    const chain = 'vmap(grad(loss))->rewrite<[untwist]>';
    turning(chain, `${chain}->yours`, L, 260, S, ramp(t, heard('value', 9, 'write') - 0.1, heard('value', 9, 'write') + 0.7), { a: E(t, heard('value', 8, 'combined') - 0.3, 0.5) });
    names.forEach((s, n) => {
        const a = E(t, each + 0.4 + n * 0.62, 0.5), x = L + n * (W + G);
        paper(x, 370 + 40 * (1 - a), W, 280, a, 22);
        shape([x + W / 2, 510 + 40 * (1 - a), n ? 0.088 : 0.165], { a, back: n ? 1 : 0, many: n > 1 ? 1 : 0, twice: n && n < 3 ? 1 : 0, mark: 1 });
        label(s, x + W / 2, 710, a, { fill: INK, align: 'center' });
        // each of the three is a function like any other; and the last thing made is as much a program as the first
        if (n) halo([x - G / 2 - 40, 464, 80, 30], hue('score'), E(t, heard('value', 9, 'functions') - 0.2 + n * 0.12, 0.3) * (1 - E(t, heard('value', 10) - 0.2, 0.4)), 8);
        if (n === 0 || n === 3) halo([x, 370, W, 280], hue('score'), E(t, heard('value', 10, n ? 'program' : 'wrote') - 0.2, 0.4), 22);
        if (n) { thread(across([x - G + 12, 510], [x - 12, 510]), INK, { a, width: 5, did: E(t, heard('value', 8, 'combined') - 0.6 + (n - 1) * 0.3, 0.4) }); text(['', 'grad', 'vmap', 'rewrite'][n], x - G / 2, 485, { font: '700 19px Code', align: 'center', a }); }
    });
}

// ---- on the hardware ----

// The wall doing the program: q, k and v side by side, then the scores, then the result, over all the cores there are.
function chip(t, period) {
    const p = ((t / period) % 1) * 3, step = Math.floor(p), did = p - step;
    return (q, r, i, cols, rows) => {
        const u = (q + 0.5) / cols, wait = rows > 4 ? 0.25 * Math.abs(Math.sin(i * 12.9898)) : 0, d = work(ramp(did, wait * 0.5, 0.5 + wait));
        return [d, step === 0 ? HUE[u < 1 / 3 ? 'q' : u < 2 / 3 ? 'k' : 'v'] : hue(step === 1 ? 'score' : 'out', u)];
    };
}
// The graph says what may go together, and so all there is can work; and then the whole film in two sentences.
function home(t) {
    input = 1;
    const cpu = heard('home', 1, 'cpu') - 0.2, gpu = heard('home', 1, 'gpu') - 0.2, hard = heard('home', 2) - 0.5, changed = heard('home', 3, 'changed'), camelAt = heard('home', 4), full = E(t, hard, 0.7) * (1 - ramp(t, changed - 0.5, changed - 0.2)), low = 1 - E(t, hard, 0.5), period = 2.4;
    // the values going through it, over and over, there and back
    const beat = 5200 * glide((t / 3.06) % 1), went = (id, there) => { const x = there ? MIRROR - NODES[id].at[0] : NODES[id].at[0], d = beat - x; return finished(id) * clamp(d / 160) * (1 - ramp(d, 1300, 2000)); };
    shape([960, mix(500, 330, E(t, cpu - 0.5, 0.8)), 0.45], { a: low * E(t, 0.1, 0.4), back: 1, many: 1, went });
    const bottom = 640;
    label('CPU', L, bottom - 24, low * E(t, cpu, 0.4), { fill: INK });
    label('16 cores', L + 76, bottom - 24, low * E(t, cpu, 0.4));
    wall(4, [L, bottom, 760, 190], chip(Math.max(0, t - cpu), period), low * E(t, cpu, 0.4));
    label('GPU', 1002, bottom - 24, low * E(t, gpu, 0.4), { fill: INK });
    label('4,096 cores', 1002 + 78, bottom - 24, low * E(t, gpu, 0.4));
    wall(12, [1002, bottom, 768, 192], chip(Math.max(0, t - gpu), period / 5), low * E(t, gpu, 0.4));
    wall(12, FIELD, chip(t, 1.5), full);
    big('4,096 at a time', L - 6, 230, full);
    // the colours of the wall go to the values they are
    const go = E(t, changed - 0.5, 1.2), away = E(t, camelAt - 0.9, 0.9), grow = E(t, changed + 0.5, 0.7);
    if (go > 0) view([960, 470, mix(1, 0.12, away)], () => {
        const a = 1 - ramp(away, 0.6, 1);
        if (grow * a > 0) graph(finished, { a: a * grow });
        [['q', 0, 0.24], ['k', 0.24, 0.24], ['v', 0.48, 0.18], ['prod', 0.66, 0.16], ['out', 0.82, 0.18]].forEach(([id, x, w]) => {
            const n = NODES[id], [cx, cy] = n.at;
            block(n.value, tween([L + x * (R - L) + 2, 300, w * (R - L) - 4, 560], [cx - n.w / 2 - PAD, cy - n.h / 2 - PAD, n.w + 2 * PAD, n.h + 2 * PAD], ramp(go, 0.2, 1)), '', { a: ramp(go, 0, 0.25) * (1 - grow), r: 10 });
        });
    }, [mix(960, 700, away), mix(SEAT[1], 430, away)]);
    logo((1920 - 860) / 2, 250, 860, E(t, camelAt - 0.5, 0.6));
    big('The program is the graph.', 960, 790, E(t, heard('home', 4, 'program') - 0.15, 0.5), { size: 92, align: 'center' });
}

// ---- the film ----

// `joined` scenes go on from the last picture of the one before; the others come in over a moment.
const PLAN = { wall: [hardware], need: [need, true], guess: [guess], record: [record], camel: [camel], order: [ordered], choice: [choosing], run: [running], same: [written_twice], value: [handed], home: [home] };
const SCENES = VOICE.map((s) => ({ ...s, draw: PLAN[s.name][0], joined: PLAN[s.name][1] })), LENGTH = SCENES.at(-1).at + SCENES.at(-1).length;
SCENES.forEach((s, i) => { s.held = SCENES[i + 1]?.joined; });
const SAID = SCENES.flatMap((s) => s.lines.map((l) => ({ from: s.at + l.at, to: s.at + l.end, zh: l.zh })));

function draw(t) {
    const s = SCENES.findLast((k) => t >= k.at) || SCENES[0], u = t - s.at;
    c.globalAlpha = 1;
    c.fillStyle = BG;
    c.fillRect(0, 0, 1920, 1080);
    A = (s.joined ? 1 : ramp(u, 0, 0.3)) * (s.held || s === SCENES.at(-1) ? 1 : 1 - ramp(u, s.length - 0.3, s.length));
    input = 0;
    s.draw(u);
    A = 1;
    // the camera comes close in this one, and the narration keeps its place under the picture
    if (s.name === 'run') { const g = c.createLinearGradient(0, 930, 0, 985); g.addColorStop(0, `${BG}00`); g.addColorStop(1, BG); c.fillStyle = g; c.globalAlpha = 1; c.fillRect(0, 930, 1920, 150); }
    const i = SAID.findLastIndex((l) => t >= l.from - 0.08), l = SAID[i];
    if (l && t < Math.min(l.to + 0.7, SAID[i + 1]?.from - 0.08 || Infinity)) text(l.zh, 960, 1032, { font: '500 34px "PingFang SC", "Microsoft YaHei UI", "Noto Sans SC", sans-serif', fill: DIM, align: 'center' });
}
async function load(root = '..') {
    const face = async (name, file, weight) => document.fonts.add(await new FontFace(name, `url(${root}/${file})`, { weight }).load()), image = new Image();
    image.src = `${root}/../assets/brand/camel-wordmark.svg`;
    await Promise.all([face('Head', 'stills/fonts/inter.ttf', '100 900'), face('Code', 'attention/fonts/mono.ttf', '400'), face('Code', 'attention/fonts/mono-bold.ttf', '700'), image.decode().then(() => { mark = image; })]);
}
