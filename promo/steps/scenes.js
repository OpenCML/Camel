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

// Pieces of work one after another on one core: each shorter than the last, until they get no shorter.
const SHRINK = Array.from({ length: 14 }, (_, i) => 190 * 0.86 ** i), LEAST = 23, FLAT = SHRINK.reduce((a, b) => a + b, 0);
const YEARS = [['1975', 0], ['1985', 4], ['1995', 9], ['2005', 14]].map(([y, i]) => [y, SHRINK.slice(0, i).reduce((a, b) => a + b, 0)]);
// what the other cores do: pieces of many lengths, not the same on any two
const MANY = Array.from({ length: 41 }, (_, i) => 14 + ((i * 29) % 41) * 0.62), ROUND = MANY.reduce((a, b) => a + b, 0);
function* pieces(core, from, to) {
    let x = 0, i = 0;
    if (core) { x = Math.floor(from / ROUND) * ROUND - ((core * 0.618034) % 1) * ROUND; i = 0; }
    for (; x < to; i++) {
        const w = core ? MANY[(i + core * 7) % 41] : SHRINK[i] ?? LEAST;
        if (x + w > from) yield [x, w];
        x += w;
    }
}
const CORE = 0.84; // of the height of a row, the rest is the space to the next
// A row is a core, from left to right is time, and a block is a piece of work: that is the whole picture.
// The pieces got shorter until they could not, then there were more rows; and a program comes with work for one row.
function hardware(t) {
    const begin = 0.35, stop = heard('wall', 1, '2005') - 0.1, more = heard('wall', 2, 'more') - 0.5, all = heard('wall', 2, 'thousands'), dry = heard('wall', 3, 'but') - 0.1, comes = heard('wall', 3, 'something') - 0.2, close = heard('wall', 3, 'which') - 0.1;
    // the work done so far, where on the picture that is, and how wide a unit of it is
    const V = FLAT / (stop - begin), pan = E(t, more, 1.6), S = mix(1, 3, pan), h = V * (Math.max(begin, Math.min(t, more)) - begin) + (V / 3) * Math.max(0, t - more);
    const head = mix(t < stop ? L + h : L + FLAT + 190 * (1 - Math.exp((-(t - stop) * V) / 190)), 1640, pan), gone = 2300 * ramp(t, dry, dry + 1.3) ** 2, X = (w) => head + (w - h) * S - gone;
    const out = E(t, more, all - more + 0.4), back = E(t, dry + 0.9, 1.3), near = E(t, close, 1.5);
    // rows only a few dots high are kept a whole number of dots apart, or their gaps would make a pattern of their own
    const dot = c.getTransform().a, whole = (p) => (p * dot < 16 ? Math.max(2, Math.round(p * dot)) / dot : p);
    const pitch = whole(Math.exp(mix(mix(mix(Math.log(178), Math.log(6), out), Math.log(34), back), Math.log(78 / CORE), near))), top = mix(mix(470, 310, out), 700, near);
    const even = (v) => Math.round(v * dot) / dot, still = pitch * dot < 16, tracks = 1 - E(t, ended('wall', 3) - 0.35, 0.6), count = 2 ** (12 * out);
    const left = mix(L, 0, pan), right = mix(R, 1920, pan);
    for (let r = 0, y = top; y < 1000 && r < count; r++, y = top + r * pitch) {
        const a = r ? clamp(count - r) : 1, tall = still ? Math.max(1 / dot, Math.min(pitch - 1 / dot, even(pitch * CORE))) : pitch * CORE, at = still ? even(top) + r * pitch : y;
        box(left, at, right - left, tall, FAINT, a * 0.5 * tracks * E(t, 0, 0.4), Math.min(8, tall * 0.1));
        if (gone >= 2300) continue;
        c.globalAlpha = a * A;
        c.fillStyle = INK;
        c.beginPath();
        for (const [x, w] of pieces(r, h - (head - gone) / S, h)) {
            const x0 = X(x), wide = w * S, gap = Math.min(7, wide * 0.16);
            c.roundRect(x0, at, Math.max(0.5, Math.min(wide - gap, X(h) - x0)), tall, Math.min(8, tall * 0.1, wide * 0.2));
        }
        c.fill();
    }
    // the years go by with the work
    YEARS.forEach(([year, at]) => label(year, X(at), 676, ramp(h, at, at + 40) * (1 - ramp(t, more - 0.2, more + 0.3)) * ramp(X(at), L - 90, L), { fill: year === '2005' ? INK : DIM }));
    // the five lines of the next scene, still without their names while the row is thin
    WORK.forEach(([v, name], i) => {
        const [x, , w] = queue(i, 0), say = ramp(pitch, 60, 90);
        block(v, [x, top, w, pitch * CORE], say > 0.5 ? name : '', { a: E(t, comes + i * 0.06, 0.3), did: ramp(t, comes + 0.5 + i * 0.45, comes + 0.95 + i * 0.45), r: Math.min(14, pitch * 0.15) });
    });
    box(0, 930, 1920, 150, BG, 1, 0);
    const n = Math.min(4096, Math.ceil(count - 0.5)), title = `${thousands(n)}\u2005core${n > 1 ? 's' : ''}`, shown = E(t, 0.1, 0.4) * (1 - ramp(near, 0, 0.35));
    big(title, L - 6, 230, shown);
    big('1\u2005busy', L - 6 + measure(title, 124) + 48, 230, shown * E(t, comes + 0.5, 0.4), { fill: DIM });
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
    const page = 1 - E(t, split, 0.6), trio = E(t, three, 0.4) * (1 - E(t, threads[0][4] - 1, 0.4)), same = ramp(t, once, once + 1), wants = E(t, threads[0][4] - 0.9, 0.4);
    for (const [v, , s, use, at, , def] of threads) {
        const from = [def, 4, s.length], to = [use, use === 4 ? PLAIN[4].indexOf(s === 'q' ? 'q @' : 'k.T') : PLAIN[5].indexOf(s === 'v' ? '@ v' : 'score') + (s === 'v' ? 2 : 0), s.length];
        thread(written(LEAN, from, to), hue(v), { a: E(t, at - 0.1, 0.2) * page, did: E(t, at - 0.1, 0.6) });
    }
    PLAIN.forEach((s, l) => code(s, LEAN.x, LEAN.y + l * LEAN.pitch, LEAN.size, { a: page * E(t, 0.1, 0.5) * (reads ? (l === step + 1 ? 1 : 0.28) : 1 - 0.75 * trio * (l > 0 && l < 4 ? 0 : 1)), known: E(t, 1.2, 0.8) }));
    // the time it takes, under it; then the same five pieces twice, once in each of the two ways
    label('Time', L, 750, page * E(t, top - 0.2, 0.3));
    const m = E(t, split + 0.1, 0.9), order = heard('need', 4, 'order') - 0.2, what = heard('need', 4, 'what') - 0.2, second = heard('need', 5, 'hardware'), first = heard('need', 5, 'code');
    const sides = [[L, order, 'The order we wrote them in', E(t, second, 0.4) * (1 - E(t, first, 0.4))], [990, what, 'What each one depends on', E(t, first, 0.4)]];
    sides.forEach(([x, from, title, quiet], n) => {
        const a = E(t, from, 0.5), q = 1 - 0.75 * quiet, at = (i) => (n ? [[x + 60, 330], [x + 60, 450], [x + 60, 570], [x + 300, 390], [x + 540, 480]][i] : [x + 130, 318 + i * 88]), size = n ? [180, 78] : [330, 66];
        box(x, 190, 780, 610, WHITE, a * q, 26);
        label(title, x + 60, 262, a * q, { fill: INK, size: 36 });
        if (n) TAKES.forEach(([i, j]) => thread(across([at(i)[0] + size[0], at(i)[1] + 39], [at(j)[0], at(j)[1] + 39]), hue(WORK[i][0]), { a: a * q, did: E(t, from + 0.6, 0.8) }));
        WORK.forEach(([v, name], i) => {
            const g = ease(ramp(t, split + 0.1, split + 0.9)), rest = lanes(i, 640 + 60 * (1 - g)), to = [...at(i), ...size], put = E(t, from + 0.05 * i, 0.6);
            if (put > 0) block(v, tween(lanes(i, 700), to, put), name, { a: ramp(put, 0, 0.3) * q });
            if (!n && put <= 0.3) { const did = ramp(t, top + i * took, top + (i + 1) * took), before = 1 - E(t, 0.1, 0.6); if (before > 0) block(v, queue(i, 700), name, { a: before }); if (did < 1) block(v, queue(i, 700), name, { did: 0, a: 1 - before }); if (did > 0) block(v, tween(drop(queue(i, 700), lanes(i, 700), same), rest, 0), name, { did, pale: 0, a: (1 - 0.8 * wants * (1 - m)) * (1 - ramp(put, 0, 0.3)) }); }
            if (!n) text(String(i + 1), x + 82, 318 + i * 88 + 45, { font: '700 32px Code', fill: DIM, align: 'center', a: a * q });
        });
    });
}

// ---- the tool that records ----

const KEPT = [0, 1, 2, 3, 4, 8]; // where the lines of the short program are in the long one
const PIECES = { q: ['q', 'q', 970, 330], k: ['k', 'k', 970, 430], v: ['v', 'v', 970, 530], score: ['score', 'score', 1180, 380], less: ['score', '/ 2', 1385, 380], out: ['out', 'return', 1590, 480] };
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
    box(930, 210, R - 930, 480, WHITE, panel * right, 26);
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
    const come = { q: visits[0][0], k: visits[1][0], v: visits[2][0], score: visits[3][0], out: visits[4][0], less: one + 1.2 }, less = E(t, come.less, 0.6), when = { q: 0, k: 0, v: 0, score: 1, less: 2, out: less > 0 ? 3 : 2 };
    const did = (id) => { const from = t >= again ? again : runs; return t < runs ? 0 : t < again && t > more - 0.3 ? 0 : ramp(t, from + when[id] * 0.5, from + (when[id] + 1) * 0.5); };
    const rect = (id) => [PIECES[id][2], PIECES[id][3], id === 'less' ? 110 : 150, 72], mid = (id, end) => { const [a, b, u, h] = rect(id); return [a + (end ? u : 0), b + h / 2]; };
    for (const [a, b, on] of [['q', 'score', 1], ['k', 'score', 1], ['v', 'out', 1], ['score', 'out', 1 - less], ['score', 'less', less], ['less', 'out', less]]) thread(across(mid(a, true), mid(b, false)), hue(PIECES[a][0]), { a: E(t, Math.max(come[a], come[b]) + 0.2, 0.4) * right * on, did: did(a) });
    for (const [id, [v, name]] of Object.entries(PIECES)) {
        const g = E(t, come[id] + 0.1, 0.5), r = rect(id), l = { q: 1, k: 2, v: 3, score: 4, less: 6, out: 8 }[id];
        if (g > 0) block(v, tween([L + 4 * w, y(l) - 34, 300, 46], r, g), name, { a: ramp(g, 0, 0.3) * right, did: did(id), size: 28, pale: 0.2 });
    }
    outline(PIECES.less[2] - 7, PIECES.less[3] - 7, 124, 86, WRONG, 5, odd, 18);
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
    const name = heard('camel', 0, 'camel'), gap = heard('camel', 0, 'removes'), still = heard('camel', 1), list = heard('camel', 2, 'description'), away = heard('camel', 2, 'graph') + 0.1, m = ramp(t, away, away + 3), sides = heard('camel', 4, 'both'), prints = heard('camel', 4, 'print');
    const seen = E(t, name - 0.3, 0.5) * (1 - E(t, still - 0.5, 0.4));
    logo((1920 - 700) / 2, 300, 700, seen);
    big('What you write is what runs.', 960, 730, E(t, gap, 0.5) * seen, { size: 72, align: 'center' });
    if (m >= 1) return view(STAY, () => graph(() => 0, { lit: (id) => (id === 'half' || id === 'keep' ? E(t, sides, 0.3) * (1 - 0.7 * E(t, prints - 0.4, 0.3)) : id === 'print' ? E(t, prints - 0.1, 0.3) : 0) }), SEAT);
    if (m > 0) return view([960, 470, 1], () => lifted(m), [960, mix(470, SEAT[1], ease(m))]);
    if (t < still - 0.4) return;
    const threads = E(t, list - 0.3, 1);
    SOURCE.forEach((s, l) => code(s, PAGE.x, PAGE.y + l * PAGE.pitch, PAGE.size, { a: E(t, still - 0.1 + l * 0.06, 0.4) }));
    for (const [from, , def, use] of EDGES) if (def && from !== 'x') thread(written(PAGE, def, use), hue(NODES[from].value), { a: ramp(threads, 0, 0.3), did: threads });
}

// ---- running it ----

const key = (a, b) => (b ? `${a} ${b}` : a);
// how much of the graph is there once it has run on the input it is given: one side of the if has no work done
const finished = (a, b) => { const idle = RUNS[input].half ? 'keep' : 'half'; return a === idle || b === idle ? 0 : 1; };
const FAST = { x: [0, 0.01], q: [0.3, 0.8], k: [0.3, 0.8], v: [0.3, 0.8], raw: [1, 1.4], test: [1.5, 1.65], keep: [1.75, 1.9], score: [2, 2.25], soft: [2.35, 2.65], print: [2.35, 2.65], out: [2.75, 3.1] };
// A thing starts when what it needs is there, and for no other reason. The numbers are the real ones.
function running(t) {
    const ready = heard('run', 0, 'ready'), go = heard('run', 1, 'start') - 0.1, wait = heard('run', 2, 'wait'), pick = heard('run', 3, 'picks'), side1 = heard('run', 3, 'side'), prints = heard('run', 4, 'print'), value = heard('run', 4, 'value'), nothing = heard('run', 4, 'nothing'), second = ended('run', 4) + 0.5;
    const at = {
        x: [heard('run', 0, 'runs'), heard('run', 0, 'runs') + 0.9], 'x q': [ready - 0.6, ready], 'x k': [ready - 0.6, ready], 'x v': [ready - 0.6, ready], q: [go, go + 1.3], k: [go, go + 1.3], v: [go, go + 1.3], 'v out': [go + 1.3, go + 2.8],
        'q raw': [wait - 0.7, wait], 'k raw': [wait - 0.5, wait + 0.2], raw: [wait + 0.4, wait + 2], 'raw test': [pick - 0.6, pick - 0.3], test: [pick - 0.3, side1], 'test half': [side1, side1 + 0.4], half: [side1 + 0.4, side1 + 1.1], 'half score': [side1 + 1.1, side1 + 1.4], score: [side1 + 1.4, side1 + 2],
        'score print': [prints, value], 'score soft': [prints, value], print: [value + 0.2, value + 1], soft: [value + 0.2, value + 1.4], 'soft out': [nothing, nothing + 0.4], out: [nothing + 0.4, nothing + 1.4],
    };
    const later = t > second, u = t - second - 0.1;
    input = later ? 1 : 0;
    const did = (a, b) => {
        if (!finished(a, b)) return 0;
        if (!later) return ramp(t, ...at[key(a, b)]);
        return b ? ramp(u, FAST[a][1], FAST[b][0]) : ramp(u, ...FAST[a]);
    };
    const cam = camera(t, [[0, STAY], [go - 1.1, [470, 470, 1.35], 1.1], [wait - 0.9, [560, 370, 1.6], 1], [pick - 0.9, [985, 345, 1.75], 1.1], [prints - 0.6, [1420, 330, 1.45], 1.1], [nothing + 0.7, STAY, 1.1]]);
    view(cam, () => {
        graph(did, { lit: (id) => (id !== 'x' && did(id) > 0 && did(id) < 1 ? (NODES[id].says ? 0 : 1) : 0) });
        // a score is a row of the one against a row of the other
        const n = clamp(Math.floor(did('raw') * 39 - 1.5), 0, 35), on = did('raw') > 0 && did('raw') < 1 ? 1 : 0, [i, j] = [Math.floor(n / 6), n % 6];
        const around = (id, r0, r1, c0, c1) => { const { at: [cx, cy], w, h, cell } = NODES[id]; outline(cx - w / 2 + c0 * cell - 1, cy - h / 2 + r0 * cell - 1, (c1 - c0) * cell + 2, (r1 - r0) * cell + 2, INK, 2.2, on, 3); };
        around('q', i, i + 1, 0, 16);
        around('k', j, j + 1, 0, 16);
        around('raw', i, i + 1, j, j + 1);
        // the number the test is about, and the number that is printed
        text(`${RUNS[input].top.toFixed(2)} > 4.0: ${RUNS[input].half ? 'yes' : 'no'}`, NODES.test.at[0], NODES.test.at[1] + 74, { font: '700 20px Code', align: 'center', a: did('test') });
        text(RUNS[input].prints, NODES.print.at[0] + 144, NODES.print.at[1] + 9, { font: '700 26px Code', a: ramp(did('print'), 0.8, 1) });
        label('A second input', NODES.x.at[0], NODES.x.at[1] + 88, later ? E(t, second, 0.3) : 0, { size: 24, align: 'center', fill: INK });
    }, SEAT);
}

// Work has not become less, waiting has: the same five, run both ways against the same clock.
function counting(t) {
    input = 1;
    const one = heard('count', 0, 'line'), here = heard('count', 1), race = heard('count', 1, 'mark') - 0.3, step = 0.5, m = E(t, 0.1, 1), S = UNIT, y0 = 210, y1 = 480, ids = ['q', 'k', 'v', 'raw', 'out'], other = 1 - ramp(m, 0, 0.35), first = E(t, one - 0.1, 0.6);
    if (other > 0) view(STAY, () => graph(finished, { a: other }), SEAT);
    // what the clock says in each of the three runs: the queue alone, the graph alone, and then the two together
    const slow = t < race ? (t - one - 0.6) / step : (t - race) / step, quick = t < race ? (t - here - 0.1) / step : (t - race) / step;
    WORK.forEach(([v, name], i) => {
        const n = NODES[ids[i]], [cx, cy] = n.at, from = [cx - n.w / 2 - PAD, cy - n.h / 2 - PAD + 30, n.w + 2 * PAD, n.h + 2 * PAD], low = lanes(i, y1);
        block(v, tween(from, low, m), name, { a: ramp(m, 0.1, 0.4), did: t < here ? 1 - first : clamp(quick - LANES[i][0]) });
        if (first > 0) block(v, tween(low, queue(i, y0), first), name, { a: ramp(first, 0, 0.3), did: clamp(slow - i) });
    });
    label('Line by line', L, y0 + 48, ramp(first, 0.5, 1));
    label('As a graph', L, y1 + 48, E(t, here - 0.3, 0.4));
    const steps = (n, x, y, a, fill) => { big(String(n), x, y, a, { size: 112, fill }); };
    steps(Math.round(clamp(Math.ceil(slow), 0, 5)), 330 + 5 * S + 34, y0 + 80, slow > 0 ? 1 : 0, DIM);
    steps(Math.round(clamp(Math.ceil(quick), 0, 3)), 330 + 3 * S + 34, y1 + 80, quick > 0 && t > here ? 1 : 0, INK);
    // the clock
    for (const [now, y, h, end] of [[slow, y0, 78, 5], [quick, y1, 250, 3]]) if (now > 0 && now < end) box(330 + now * S - 2, y - 14, 4, h + 28, INK, 1, 2);
    // between the end of the one and the end of the other
    const less = E(t, race + 5 * step - 0.6, 0.5);
    if (t > race) { box(330 + 3 * S + 3, y0 + 112, (2 * S - 6) * less, 6, INK, less, 3); label('less waiting', 330 + 4 * S, y0 + 162, less, { fill: INK, align: 'center' }); }
    label('Drawn with every matrix product the same size.', 330, 830, E(t, here, 0.4), { size: 26 });
}

// ---- a graph as a value ----

// The graph from further off, with each node a block. `back` is how much of the way back is there, which is what a
// gradient adds: the same steps in the other order. `many` is a batch, and `twice` the transposes that undo each
// other. `went` says how much of a node has run, on the way there and on the way back.
const SPAN = 1750, TWISTED = [['raw', 'q'], ['raw', 'k'], ['out', 'v']];
function shape([cx, cy, zoom], { a = 1, back = 0, many = 0, twice = 0, mark = 0, went = () => 1 } = {}) {
    if (a <= 0) return;
    const more = 190 * twice, wide = mix(SPAN / 2, SPAN + more / 2, back), far = (x) => 2 * (90 + SPAN) - 60 - x + (x < 600 ? more : 0), start = 90;
    c.save();
    c.translate(cx, cy);
    c.scale(zoom, zoom);
    c.translate(-(start + wide - 10), -450);
    const rect = (id, there) => { const { at: [x, y], w, h } = NODES[id], W = w + 2 * PAD, H = h + 2 * PAD; return [(there ? mix(x, far(x), back) : x) - W / 2, y - H / 2, W, H]; };
    const end = (id, there, right) => { const [x, y, w, h] = rect(id, there); return [x + (right ? w : 0), y + h / 2]; };
    for (let layer = many > 0 ? 3 : 0; layer >= 0; layer--) {
        const b = layer ? 0.34 * many : 1, by = layer * 13 * many;
        c.save();
        c.translate(by, -by);
        if (back > 0) {
            for (const [from, to] of EDGES) if (to !== 'print' && !layer) thread(across(end(to, true, true), end(from, true, false)), hue(NODES[to].value), { a: a * ramp(back, 0.6, 1), did: went(from, true) > 0 ? 1 : 0, width: 5, pale: 0.3 });
            for (const id of Object.keys(NODES)) if (id !== 'print') {
                const r = rect(id, true), { value } = NODES[id];
                if (!layer) box(...r, WHITE, a * ramp(back, 0, 0.2), 14);
                box(...r, paint(value, r[0], r[2]), a * b * ramp(back, 0, 0.3) * mix(0.16, 0.5, went(id, true)), 14);
                if (!layer) outline(...r, hue(value), 5, a * ramp(back, 0, 0.3), 14);
            }
            if (!layer) thread(across(end('out', false, true), end('out', true, false)), hue('out', 0.9), { a: a * ramp(back, 0.6, 1), width: 5 });
        }
        if (!layer) for (const [from, to] of EDGES) thread(across(end(from, false, true), end(to, false, false)), hue(NODES[from].value), { a, did: went(to) > 0 ? 1 : 0, width: 5 });
        for (const id of Object.keys(NODES)) {
            const r = rect(id, false), { value } = NODES[id];
            if (!layer) box(...r, WHITE, a, 14);
            box(...r, paint(value, r[0], r[2]), a * b * mix(0.2, 1, went(id)), 14);
        }
        c.restore();
    }
    // the pairs stand on the way they are met on
    if (twice > 0 && back > 0.95) for (const [from, to] of TWISTED) {
        const p = point(across(end(from, true, true), end(to, true, false)), 0.5), s = 62;
        for (const i of [-1, 1]) box(p[0] + i * (s / 2 + 3) * twice - s / 2, p[1] - s / 2, s, s, between('#9a9aa1', INK, mark), a * ramp(twice, 0, 0.4), 8);
        for (const i of [-1, 1]) text('T', p[0] + i * (s / 2 + 3) * twice, p[1] + 13, { font: '700 36px Code', fill: WHITE, align: 'center', a: a * ramp(twice, 0.4, 0.8) });
    }
    c.restore();
}
// A graph goes in and a graph comes out, whatever is asked of it, and so one thing can be asked after another.
function handed(t) {
    input = 1;
    const val = heard('value', 1, 'graph'), pass = heard('value', 1, 'pass'), grad = heard('value', 2, 'grad'), given = heard('value', 2, 'returns'), vm = heard('value', 3, 'v'), batch = heard('value', 3, 'returns'), waste = heard('value', 4, 'transposing') - 0.2, rule = heard('value', 5, 'write'), fn = heard('value', 5, 'function'), every = heard('value', 5, 'everywhere'), each = heard('value', 6) - 0.4;
    const m = E(t, val - 0.6, 1.2), back = E(t, given - 0.1, 1.3), many = E(t, batch, 1.1), stage = 1 - E(t, each, 0.5), away = ramp(m, 0, 0.5);
    if (m < 1) view([960, 470, mix(1, 0.76, m)], () => graph(finished, { a: 1 - away, names: 1 - away, works: 1 - away }), [960, mix(SEAT[1], 560, m)]);
    const zoom = Math.exp(mix(Math.log(mix(1, 0.76, m)), Math.log(0.44), back)), twice = E(t, given + 1.1, 0.4) * (1 - E(t, every, 0.7));
    shape([960, mix(mix(SEAT[1], 560, m) - 20, 540, back), zoom], { a: away * stage, back, many, twice, mark: E(t, waste, 0.3) });
    label('gradient', 1762, 850, ramp(back, 0.8, 1) * stage * (1 - E(t, rule - 0.3, 0.3)), { fill: INK, align: 'right' });
    label('input', 158, 850, ramp(back, 0.8, 1) * stage * (1 - E(t, rule - 0.3, 0.3)) * (1 - E(t, batch, 0.3)), { fill: INK });
    label('32 inputs at once', 158, 850, E(t, batch + 0.4, 0.4) * stage * (1 - E(t, rule - 0.3, 0.3)), { fill: INK });
    // what has been asked, as it is written
    const S = 46, says = ['attention', 'grad(attention)', 'vmap(grad(attention))', 'vmap(grad(attention))->rewrite<[untwist]>'], when = [grad - 0.1, vm - 0.1, fn - 0.1], i = when.findLastIndex((w) => t >= w);
    const shown = E(t, pass - 0.3, 0.4) * stage;
    if (i < 0) code(says[0], L, 220, S, { a: shown });
    else turning(says[i], says[i + 1], L, 220, S, ramp(t, when[i], when[i] + 0.8), { a: shown });
    code('rule untwist(m: Tensor) { transpose(transpose(m)) => m }', L, 850, 36, { a: E(t, rule, 0.4) * stage });
    // all of it in one row
    const W = 340, G = (R - L - 4 * W) / 3, names = ['attention', 'its gradient', 'on a batch', 'less work'];
    names.forEach((s, n) => {
        const a = E(t, each + 0.4 + n * 0.62, 0.5), x = L + n * (W + G);
        box(x, 370, W, 280, WHITE, a, 22);
        shape([x + W / 2, 510, n ? 0.082 : 0.165], { a, back: n ? 1 : 0, many: n > 1 ? 1 : 0, twice: n && n < 3 ? 1 : 0, mark: 1 });
        label(s, x + W / 2, 710, a, { fill: INK, align: 'center' });
        if (n) { thread(across([x - G + 12, 510], [x - 12, 510]), INK, { a, width: 5 }); text(['', 'grad', 'vmap', 'rewrite'][n], x - G / 2, 485, { font: '700 19px Code', align: 'center', a }); }
    });
}

// ---- on the hardware ----

// The wall doing the program: q, k and v side by side, then the scores, then the result, over all the cores there are.
function chip(t, period) {
    const p = ((t / period) % 1) * 3, step = Math.floor(p), did = p - step;
    return (q, r, i, cols, rows) => {
        const u = (q + 0.5) / cols, wait = rows > 4 ? 0.25 * Math.abs(Math.sin(i * 12.9898)) : 0, d = ramp(did, wait * 0.5, 0.75 + wait);
        return [d, step === 0 ? HUE[u < 1 / 3 ? 'q' : u < 2 / 3 ? 'k' : 'v'] : hue(step === 1 ? 'score' : 'out', u)];
    };
}
// The graph says what may go together, and so all there is can work; and then the whole film in two sentences.
function home(t) {
    input = 1;
    const cpu = heard('home', 1, 'cpu') - 0.2, gpu = heard('home', 1, 'gpu') - 0.2, hard = heard('home', 2) - 0.5, changed = heard('home', 3, 'changed'), camelAt = heard('home', 4), full = E(t, hard, 0.7) * (1 - ramp(t, changed - 0.5, changed - 0.2)), low = 1 - E(t, hard, 0.5), period = 2.4;
    // the values going through it, over and over, there and back
    const beat = (t * 1700) % 5200, went = (id, there) => { const x = there ? 2 * SPAN + 120 - NODES[id].at[0] : NODES[id].at[0], d = beat - x; return finished(id) * clamp(d / 160) * (1 - ramp(d, 1300, 2000)); };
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
        [['q', 0, 0.24], ['k', 0.24, 0.24], ['v', 0.48, 0.18], ['raw', 0.66, 0.16], ['out', 0.82, 0.18]].forEach(([id, x, w]) => {
            const n = NODES[id], [cx, cy] = n.at;
            block(n.value, tween([L + x * (R - L) + 2, 300, w * (R - L) - 4, 560], [cx - n.w / 2 - PAD, cy - n.h / 2 - PAD, n.w + 2 * PAD, n.h + 2 * PAD], ramp(go, 0.2, 1)), '', { a: ramp(go, 0, 0.25) * (1 - grow), r: 10 });
        });
    }, [mix(960, 700, away), mix(SEAT[1], 430, away)]);
    logo((1920 - 860) / 2, 250, 860, E(t, camelAt - 0.5, 0.6));
    big('The program is the graph.', 960, 790, E(t, heard('home', 4, 'program') - 0.15, 0.5), { size: 92, align: 'center' });
}

// ---- the film ----

// `joined` scenes go on from the last picture of the one before; the others come in over a moment.
const PLAN = { wall: [hardware], need: [need, true], record: [record], camel: [camel], run: [running, true], count: [counting, true], value: [handed], home: [home] };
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
