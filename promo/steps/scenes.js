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

// The wall from close by: rows of cores that go on past the picture, `cell` wide, of which only core `now` works.
function near(y, h, cell, now, did, a = 1) {
    if (a * A <= 0.003) return;
    for (let r = 0; r * cell < h; r++) for (let q = 0; L + q * cell < 1920; q++) {
        const i = r * 128 + q, s = Math.min(cell * 0.86, h - r * cell);
        box(L + q * cell, y + r * cell, cell * 0.86, s, FAINT, a, 0);
        if (i <= now) box(L + q * cell, y + r * cell, cell * 0.86 * (i < now ? 1 : clamp(did)), s, i < now ? '#a1a1a6' : INK, a, 0);
    }
}
// What a chip can do is a matter of how many things happen in the same moment: 1, then 4,096.
function hardware(t) {
    const grow = heard('wall', 1), k = 12 * ramp(t, grow - 0.5, heard('wall', 1, 'working') + 0.2), n = 2 ** Math.round(k), moment = heard('wall', 1, 'moment'), ai = heard('wall', 2, 'found'), look = heard('wall', 3) - 0.5;
    const close = E(t, look, 1.1), start = look + 1.1, single = Math.floor((t - start) / BEAT);
    if (close < 1) wall(k, [L, 330, FIELD[2], FIELD[3]].map((v, i) => (i > 1 ? v * Math.exp(close * Math.log(5.5)) : v)), (q, r) => {
        if (t >= ai) return [ramp(t, ai + 0.7 * (q / 128), ai + 0.7 * (q / 128) + 0.2) * (0.35 + 0.65 * phase(t - ai + BEAT * 0.5)) * (1 - ramp(t, look - 0.1, look + 0.2))];
        if (t >= moment - 0.1) return [ramp(t, moment - 0.1, moment + 0.35) * (1 - ramp(t, moment + 0.6, moment + 0.9))];
        return [k < 12 ? phase(t) : 0];
    }, E(t, 0.1, 0.4));
    else near(330, 560, 66, single, phase(t - start));
    // nothing below the wall but the narration
    box(0, 890, 1920, 190, BG, close > 0 ? 1 : 0, 0);
    big(`${thousands(t >= start - 0.4 ? 1 : n)} at a time`, L - 6, 230, E(t, 0.1, 0.4) * (1 - ramp(t, look, look + 0.2) + ramp(t, start - 0.4, start - 0.2)));
}

// The way we write says one thing at a time, whatever the chip can do; the habit is as old as Fortran.
function line(t) {
    const m = ease(ramp(t, 0, 0.7)), quote = heard('line', 1), away = 1 - E(t, quote - 0.1, 0.5), starts = [heard('line', 0), heard('line', 0, 'then'), heard('line', 0, 'then', 1)], l = starts.filter((s) => t >= s - 0.05).length;
    const was = Math.max(0, Math.floor((VOICE[0].length - heard('wall', 3) - 0.6) / BEAT));
    PYTHON.forEach((s, i) => code(s, L, PAGE.y + i * PAGE.pitch, PAGE.size, { a: away * ramp(m, 0.5, 1) * (i === l + 1 && l ? 1 : 0.25), known: 0 }));
    near(mix(330, 740, m), mix(560, 132, m), 66, was + l, l ? ramp(t, starts[l - 1], starts[l - 1] + 0.7) : 0, away);
    box(0, mix(890, 872, m), 1920, 200, BG, away, 0);
    big('1 at a time', mix(L - 6, 1190, m), 230, away, { size: mix(124, 100, m) });
    // from left to right is time: here, years
    const years = (y) => mix(L, R, (y - 1957) / (2026 - 1957)), f = heard('line', 2, 'fortran'), s = heard('line', 3), here = E(t, heard('line', 1, 'nineteen') - 0.1, 0.4);
    const from = years(mix(1978, 1957, E(t, f - 0.5, 0.9))), end = years(mix(1978, 2026, E(t, s + 0.2, 1.2)));
    box(from - 6, 730, end - from + 12, 12, INK, here, 6);
    label('1978', years(1978), 796, here, { fill: INK });
    label('John Backus', years(1978), 838, E(t, heard('line', 1, 'john') - 0.1, 0.3));
    label('1957', L, 796, E(t, f - 0.1, 0.3), { fill: INK });
    label('Fortran', L, 838, E(t, f - 0.1, 0.3));
    label('Today', R, 796, E(t, s + 1.1, 0.3), { fill: INK, align: 'right' });
    // the phrase comes the way it says: a word, then a word
    const at = ['word', 'at', 'a', 'time', 'programming'].map((w) => heard('line', 1, w)), size = 168, put = (s, x, y, i) => big(s, x, y, ramp(t, at[i] - 0.03, at[i] + 0.05), { size });
    let x = L - 8;
    ['word', '-at', '-a', '-time'].forEach((s, i) => { put(s, x, 340, i); x += measure(s, size); });
    put('programming', L - 8, 510, 4);
}

// ---- the graph that is already in the code ----

const WORK = [['q', 'q'], ['k', 'k'], ['v', 'v'], ['score', 'score'], ['out', 'return']], UNIT = 236;
const queue = (i, y) => [330 + i * UNIT + 3, y, UNIT - 6, 78], LANES = [[0, 0], [0, 1], [0, 2], [1, 0], [2, 0]];
// from the queue to its lane: down first, then along
const drop = (a, b, m) => a.map((v, i) => mix(v, b[i], ease(i === 1 ? ramp(m, 0, 0.55) : ramp(m, 0.35, 1))));
const lanes = (i, y) => [330 + LANES[i][0] * UNIT + 3, y + LANES[i][1] * 86, UNIT - 6, 78];
const THREADS = [['q', [2, 8], [5, 16]], ['k', [3, 8], [5, 20]], ['score', [5, 8, 5], [6, 23, 5]], ['v', [4, 8], [6, 32]]];
// The order of the lines is not in what they need. Take the words away and what is left is a graph.
function hidden(t) {
    const top = heard('hidden', 1, 'takes'), took = 0.62, step = Math.floor((t - top) / took), reads = t > top && step < 5, need = heard('hidden', 3), these = heard('hidden', 4, 'three'), once = heard('hidden', 5, 'once') - 0.45;
    const graph = heard('hidden', 6), no = heard('hidden', 6, 'code'), when = [heard('hidden', 3, 'q'), heard('hidden', 3, 'k'), heard('hidden', 3, 'scores', 1), heard('hidden', 3, 'v')];
    const bare = E(t, graph, 0.8) * (1 - E(t, no, 0.7)), trio = E(t, these - 0.1, 0.4) * (1 - E(t, graph - 0.1, 0.4)), gone = E(t, no + 0.5, 0.8), same = ramp(t, once, once + 1) * (1 - ramp(t, no + 0.5, no + 1.4));
    THREADS.forEach(([v, def, use], i) => thread(written(PAGE, def, use), hue(v), { a: E(t, when[i] - 0.1, 0.2) * (1 - 0.75 * trio) * (1 - gone), did: E(t, when[i] - 0.1, 0.6), width: mix(4, 6, bare) }));
    PYTHON.forEach((s, l) => tokens(s).forEach((k) => {
        const plain = reads ? (l === step + 2 ? 1 : 0.28) : 1 - 0.75 * trio * (l > 1 && l < 5 ? 0 : 1), kept = k.name || (k.s === 'score') ? 1 : 1 - bare;
        const x = PAGE.x + k.at * PAGE.size * CHAR, y = PAGE.y + l * PAGE.pitch, a = E(t, 0.1, 0.5) * plain * kept;
        if (k.s === 'score' && bare > 0) { text(k.s, x, y, { font: '400 44px Code', a: a * (1 - bare) }); text(k.s, x, y, { font: '700 44px Code', fill: hue('score'), a: a * bare }); }
        else token(k, x, y, PAGE.size, a, E(t, 1.2, 0.8));
    }));
    // the time it takes, under it
    const seen = E(t, top - 0.2, 0.3) * (1 - 0.8 * E(t, ended('hidden', 1) + 2, 0.4) * (1 - E(t, once - 0.3, 0.3))) * (1 - 0.85 * bare);
    label('Time', L, 750, seen);
    WORK.forEach(([v, name], i) => { const did = ramp(t, top + i * took, top + (i + 1) * took); if (did > 0) block(v, drop(queue(i, 700), lanes(i, 700), same), name, { did, pale: 0, a: seen }); });
    big('5', 330 + 5 * UNIT + 34, 780, seen * (E(t, top + 5 * took, 0.2) - ramp(t, once, once + 0.2) + ramp(t, no + 1.2, no + 1.4)), { size: 112, fill: DIM });
    big('3', 330 + 3 * UNIT + 34, 780, seen * (ramp(t, once + 0.6, once + 0.8) - ramp(t, no + 0.5, no + 0.7)), { size: 112 });
}

// ---- two programs ----

const WROTE = ['def loss(e):', "    print('step')", '    a = abs(e)', '    if a < 1:', '        return 0.5 * e * e', '    return a - 0.5'];
// A tool that watches a program run gets another program: what ran while it watched, and nothing of what might have.
function two(t) {
    const X = 1100, S = 44, y = (l) => 296 + l * 72, w = S * CHAR, run = heard('two', 1, 'run'), print = heard('two', 2, 'print'), then = heard('two', 2, 'then'), branch = heard('two', 3, 'branch'), cant = heard('two', 3, 'follow') - 0.7;
    const both = heard('two', 4), mine = heard('two', 4, 'wrote') - 0.3, runs = heard('two', 4, 'runs') - 0.3, visits = [[run + 0.2, 0], [run + 0.75, 1], [run + 1.5, 2], [run + 2.3, 3]];
    const at = t < run ? -1 : visits.findLast(([s]) => t >= s)?.[1] ?? 0, watching = t >= run && t < print - 0.2, focus = watching ? at : t >= print - 0.2 && t < branch - 0.2 ? 1 : t >= branch - 0.2 && t < both - 0.2 ? 3 : -1;
    const left = 1 - 0.75 * E(t, runs, 0.3), right = 1 - 0.75 * E(t, mine, 0.3) * (1 - E(t, runs, 0.3)), odd = E(t, both + 0.6, 0.4);
    box(X - 50, 226, R - X + 50, 460, WHITE, E(t, heard('two', 0, 'tools') - 0.1, 0.5), 26);
    label('You wrote', L, 200, E(t, 0.1) * left, { fill: INK });
    label('The tool wrote down', X - 40, 200, E(t, heard('two', 0, 'tools') - 0.1, 0.5) * (1 - E(t, both, 0.3)), { fill: INK });
    label('What runs', X - 40, 200, E(t, both + 0.2, 0.3) * right, { fill: INK });
    WROTE.forEach((s, l) => {
        const a = E(t, 0.1) * left * (focus < 0 || focus === l ? 1 : 0.28);
        code(s, L, y(l), S, { a });
        // what one program has and the other has not
        if (l === 1 || l === 3) box(L + 4 * w - 8, y(l) - 38, (s.length - 4) * w + 16, 52, WRONG, 0.13 * odd * left, 8);
    });
    if (watching) box(L - 28, y(at) - 33, 8, 42, INK, 1, 4);
    // a line it sees is copied down
    [['a = abs(e)', 2, 4, visits[2][0]], ['t = a < 1', 3, 0, visits[3][0]], ['b = 0.5 * e * e', 4, 0, both + 0.1], ['c = a - 0.5', 5, 0, both + 0.25], ['r = where(t, b, c)', 5, 0, both + 0.4]].forEach(([s, l, col, from], i) => {
        const m = i > 1 ? 1 : E(t, from + 0.15, 0.6), a = ramp(t, from + 0.15, from + 0.35) * right;
        code(s, mix(L + col * w, X, m), mix(y(l), y(i), m), S, { a });
        if (i === 4) box(X - 8, y(4) - 38, s.length * w + 16, 52, WRONG, 0.13 * odd * right, 8);
    });
    // one square is one time: the program runs again and again, and the line has printed once
    const count = E(t, print - 0.1, 0.3) * (1 - E(t, branch - 0.4, 0.3)), n = 1 + Math.floor(9 * ramp(t, then, then + 1.3));
    label('Runs', L, 806, count);
    label('Prints', L, 876, count);
    for (let i = 0; i < n; i++) box(300 + i * 54, 776, 40, 40, INK, count, 4);
    box(300, 846, 40, 40, INK, count, 4);
    // the test has no number to go by
    const stuck = E(t, cant, 0.2) * (1 - E(t, both, 0.2)), shown = E(t, branch, 0.3) * (1 - E(t, both, 0.2));
    code('if t', X, y(2), S, { a: shown });
    text('?', X + 5 * w, y(2), { font: `700 ${S}px Code`, fill: WRONG, a: stuck });
    label('It saw no number, only that there will be one.', X, y(3) - 6, stuck, { fill: WRONG, size: 27 });
}

// One program instead of two: what is written is what runs. And it is written as before; then the page lets go of it.
function turn(t) {
    const one = heard('turn', 0, 'one'), camel = heard('turn', 1, 'camel'), same = heard('turn', 2), words = heard('turn', 3), out = 1 - E(t, camel - 0.45, 0.3), m = E(t, one - 0.35, 0.6), size = 108;
    const first = 'What you write', w = measure(first, size), whole = w + measure(' is what runs.', size), x0 = (1920 - whole) / 2;
    const y0 = 560;
    big(first, x0, mix(430, y0, m), E(t, 0.05, 0.3) * out, { size });
    big(' is', x0 + w, y0, ramp(m, 0.92, 1) * out, { size });
    big('what runs.', mix(x0, x0 + w + measure(' is ', size), m), mix(650, y0, m), E(t, 0.05, 0.3) * out, { size });
    const mark = E(t, camel - 0.1, 0.4) * (1 - E(t, same - 0.6, 0.35));
    logo((1920 - 700) / 2, 330, 700, mark);
    big('A graph-native language.', 960, 740, E(t, heard('turn', 1, 'graph') - 0.1, 0.4) * mark, { size: 72, align: 'center' });
    if (t > same - 0.4) lift(t, same, words);
}
const LEFT = () => VOICE.find((s) => s.name === 'turn').length;
function lift(t, same, words) {
    const known = E(t, same - 0.4, 0.4), to = E(t, same + 0.7, 1.1), away = heard('turn', 4), m = ramp(t, away + 0.2, away + 3.6), threads = E(t, words + 1.0, 0.9);
    if (m > 0) return lifted(m);
    SOURCE.forEach((s, l) => turning(PYTHON[l], s, PAGE.x, PAGE.y + l * PAGE.pitch, PAGE.size, ramp(t, same + 0.6, same + 1.7), { a: known }));
    if (to === 1) for (const [from, , def, use] of EDGES) if (def && from !== 'x') thread(written(PAGE, def, use), hue(NODES[from].value), { a: ramp(threads, 0, 0.3), did: threads });
}
let mark = null; // the wordmark, once it is loaded
function logo(x, y, w, a) {
    if (!mark || a * A <= 0.003) return;
    c.globalAlpha = a * A;
    c.drawImage(mark, x, y, w, (w * 1024) / 2423);
}

// ---- running it ----

const STAY = [960, 520, 1];
// A thing starts when what it needs is there, and for no other reason. The numbers are the real ones.
function running(t) {
    const go = heard('run', 1, 'go') - 0.2, need = heard('run', 2, 'need'), wait = heard('run', 2, 'wait'), soft = heard('run', 3), weights = heard('run', 3, 'weights'), v = heard('run', 4), used = heard('run', 4, 'finally'), last = heard('run', 5);
    if (t < heard('run', 0) - 0.1) return lifted(ramp(t + LEFT(), heard('turn', 4) + 0.2, heard('turn', 4) + 3.6));
    const at = {
        x: [0, 0.01], 'x q': [go - 0.5, go], 'x k': [go - 0.5, go], 'x v': [go - 0.5, go], q: [go, go + 1.7], k: [go, go + 1.7], v: [go, go + 1.7],
        'q dot': [need, need + 0.7], 'k turned': [need + 0.2, need + 0.7], turned: [need + 0.7, need + 1.1], 'turned dot': [need + 1.1, need + 1.5], dot: [Math.max(wait, need + 1.5), wait + 2.6],
        'dot scaled': [soft - 0.5, soft - 0.2], scaled: [soft - 0.2, soft + 0.1], 'scaled soft': [soft + 0.1, soft + 0.4], soft: [soft + 0.4, weights + 1.5], 'v out': [go + 1.7, go + 3.4], 'soft out': [used - 0.6, used], out: [used, used + 1.2],
    }, key = (a, b) => (b ? `${a} ${b}` : a), did = (a, b) => ramp(t, ...at[key(a, b)]), waits = t > go + 3.4 && t < used;
    const cam = camera(t, [[0, STAY], [go - 1.1, [650, 495, 1.36], 1.1], [need - 0.5, [790, 372, 1.78], 1.2], [soft - 0.5, [1330, 330, 2.05], 1.2], [v - 0.5, [1130, 490, 1.13], 1.3], [last - 0.3, STAY, 1.4]]);
    view(cam, () => {
        graph(did, { lit: (id) => (id !== 'x' && did(id) > 0 && did(id) < 1 ? 1 : 0) });
        // v has arrived, and stands at the door
        if (waits) { const [x, y] = side('out', false); box(x - 13, y - 7, 14, 14, HUE.v, 0.55 + 0.45 * Math.cos((t - go) * 5), 3); }
        const close = ramp(cam[2], 1.2, 1.7);
        // a score is a row of one against a column of the other
        const n = clamp(Math.floor(did('dot') * 39 - 1.5), 0, 35), on = did('dot') > 0 && did('dot') < 1 ? 1 : 0, [i, j] = [Math.floor(n / 6), n % 6];
        const around = (id, r0, r1, c0, c1) => { const { at: [cx, cy], w, h, cell } = NODES[id]; outline(cx - w / 2 + c0 * cell - 1, cy - h / 2 + r0 * cell - 1, (c1 - c0) * cell + 2, (r1 - r0) * cell + 2, INK, 2.2, on, 3); };
        around('q', i, i + 1, 0, 16);
        around('turned', 0, 16, j, j + 1);
        around('dot', i, i + 1, j, j + 1);
        // whose row it is, and whom it listens to
        const words = close * E(t, soft + 0.2, 0.4), { at: [cx, cy], w, h, cell } = NODES.soft, heavy = NODES.soft.m.map((r) => r.indexOf(Math.max(...r)));
        SENTENCE.forEach((s, i) => {
            label(s, cx - w / 2 - PAD - 8, cy - h / 2 + (i + 0.66) * cell, words, { size: 17, align: 'right', fill: INK });
            c.save();
            c.translate(cx - w / 2 + (i + 0.62) * cell, cy - h / 2 - PAD - 7);
            c.rotate(-Math.PI / 4);
            label(s, 0, 0, words, { size: 17, fill: INK });
            c.restore();
            const e = NODES.soft.m[i][heavy[i]];
            outline(cx - w / 2 + heavy[i] * cell + 1, cy - h / 2 + i * cell + 1, cell - 2, cell - 2, INK, 2, words * ramp(did('soft'), (i + 1) / 6, (i + 1) / 6 + 0.02) * (e > 0.3 ? 1 : 0.35), 4);
        });
    });
}

// Work has not become less, waiting has: the same five, run both ways against the same clock.
function counting(t) {
    const five = heard('count', 0), one = heard('count', 0, 'one'), here = heard('count', 1), work = heard('count', 2), step = 0.5, m = E(t, five - 0.5, 1), S = UNIT, y0 = 210, y1 = 480;
    const ids = ['q', 'k', 'v', 'dot', 'out'], other = 1 - ramp(m, 0, 0.35), first = E(t, one - 0.7, 0.6);
    if (other > 0) view(STAY, () => graph(() => 1, { a: other }));
    // what the clock says in each of the three runs: the queue alone, the graph alone, and then the two together
    const race = work - 0.1, slow = t < race ? (t - one) / step : (t - race) / step, quick = t < race ? (t - here - 0.1) / step : (t - race) / step;
    WORK.forEach(([v, name], i) => {
        const n = NODES[ids[i]], [cx, cy] = n.at, from = [cx - n.w / 2 - PAD, cy - n.h / 2 - PAD + 20, n.w + 2 * PAD, n.h + 2 * PAD], low = lanes(i, y1);
        block(v, tween(from, low, m), name, { a: ramp(m, 0.1, 0.4), did: t < here ? 1 - first : clamp(quick - LANES[i][0]) });
        if (first > 0) block(v, tween(low, queue(i, y0), first), name, { a: ramp(first, 0, 0.3), did: clamp(slow - i) });
    });
    label('One by one', L, y0 + 48, ramp(first, 0.5, 1));
    label('As a graph', L, y1 + 48, E(t, here - 0.3, 0.4));
    const steps = (n, x, y, a, fill) => { big(String(n), x, y, a, { size: 112, fill }); };
    steps(Math.round(clamp(Math.ceil(slow), 0, 5)), 330 + 5 * S + 34, y0 + 80, slow > 0 ? 1 : 0, DIM);
    steps(Math.round(clamp(Math.ceil(quick), 0, 3)), 330 + 3 * S + 34, y1 + 80, quick > 0 && t > here ? 1 : 0, INK);
    // the clock
    for (const [now, y, h, end] of [[slow, y0, 78, 5], [quick, y1, 250, 3]]) if (now > 0 && now < end) box(330 + now * S - 2, y - 14, 4, h + 28, INK, 1, 2);
    // between the end of the one and the end of the other
    const less = E(t, race + 5 * step - 0.1, 0.5);
    if (t > race) { box(330 + 3 * S + 3, y0 + 112, (2 * S - 6) * less, 6, INK, less, 3); label('less waiting', 330 + 4 * S, y0 + 162, less, { fill: INK, align: 'center' }); }
    label('Drawn with every matrix product the same size.', 330, 830, E(t, here, 0.4), { size: 26 });
}

// The writing can change while the program does not. The graph is where to look to see which it was.
function same(t) {
    const rename = heard('same', 0, 'variable') - 0.1, swap = heard('same', 1, 'two') - 0.1, S = 28, y = (l) => 300 + l * 50, w = S * CHAR, a = ramp(t, rename, rename + 0.8), b = E(t, swap, 0.8);
    const named = (s) => s.replace(/(?<![.\w])q\b/, 'query');
    SOURCE.forEach((s, l) => turning(s, named(s), 110 + (l === 3 ? 340 * Math.sin(Math.PI * b) : 0), y(l === 3 ? mix(3, 4, b) : l === 4 ? mix(4, 3, b) : l), S, a, { a: E(t, 0.1) }));
    // each writing is read again, and lands on the graph that is there
    const land = [heard('same', 0, 'same'), heard('same', 1, 'same')], hit = Math.max(...land.map((s) => ramp(t, s, s + 0.15) * (1 - ramp(t, s + 0.5, s + 1.1)))), zoom = 0.55, mid = [1372, 480];
    view([960, 470, zoom], () => graph(() => 1, { a: E(t, 0.1), names: 0, works: 0, lit: () => hit }), mid);
    land.forEach((s, n) => {
        const go = ramp(t, s - 0.75, s), rows = n ? [['k', 4], ['v', 3], ['q', 2], ['dot', 5], ['out', 6]] : [['q', 2], ['k', 3], ['v', 4], ['dot', 5], ['out', 6]];
        if (go <= 0 || go >= 1) return;
        rows.forEach(([id, l]) => {
            const { at: [cx, cy], w: W, h: H, value } = NODES[id], to = [mid[0] + (cx - 960 - W / 2 - PAD) * zoom, mid[1] + (cy - 470 - H / 2 - PAD) * zoom, (W + 2 * PAD) * zoom, (H + 2 * PAD) * zoom], text = named(SOURCE[l]);
            block(value, tween([110 + 4 * w, y(l) - 28, (text.length - 4) * w, 38], to, ease(go)), '', { a: 0.55 * Math.sin(Math.PI * go) ** 0.5, r: 8 });
        });
    });
    label('The same graph', mid[0], 770, Math.max(hit, 0), { fill: INK, align: 'center' });
}

// Where one thing must come after another there is a reason, and the reason is a value too: here, a file.
function order(t) {
    const S = 44, w = S * CHAR, lines = ["write_text<'notes.txt'>('hello')", "println('saved')", "read_text('notes.txt')"], y = (l) => 330 + l * 92, off = heard('order', 1) - 0.5, m = ease(ramp(t, off, off + 1)), go = heard('order', 1, 'write', 0), read = heard('order', 1, 'waits'), print = heard('order', 2);
    const U = 620, X = 330, to = [[X, 290, U, 150], [X, 530, U, 150], [X + U + 130, 290, U, 150]], from = lines.map((s, l) => [L - 14, y(l) - 48, s.length * w + 28, 66]);
    const again = t > print, base = again ? print : go, did = [ramp(t, base, base + (again ? 0.9 : 1.6)), ramp(t, base, base + (again ? 0.9 : 0.7)), again ? ramp(t, print + 1.1, print + 2) : ramp(t, read + 0.3, read + 1.5)];
    const tie = E(t, heard('order', 0, 'matter'), 0.8), a = down([L + 20.5 * w, y(0) + 12], [L + 19.5 * w, y(2) - 38]), b = across([X + U, 365], [X + U + 130, 365]);
    thread(tween(a, b, m), HUE.file, { a: ramp(tie, 0, 0.2), did: m < 1 ? tie : did[0] >= 1 ? (again ? ramp(t, print + 0.9, print + 1.1) : ramp(t, read - 0.2, read + 0.3)) : 0, width: 5 });

    lines.forEach((s, l) => {
        const r = tween(from[l], to[l], m), quiet = again && l !== 1 ? 0.35 : 1;
        block(l === 1 ? 'ink' : 'file', r, '', { a: ramp(m, 0, 0.3) * quiet, did: did[l] });
        // the words stay the words, and go white where the work has come past them
        const x = mix(L, to[l][0] + (U - s.length * w * 0.72) / 2, m), size = mix(S, S * 0.72, m), base = r[1] + r[3] / 2 + size * 0.34;
        code(s, x, m > 0 ? base : y(l), size, { a: E(t, 0.1 + l * 0.12, 0.4) * quiet });
        if (did[l] > 0) { c.save(); c.beginPath(); c.rect(r[0], r[1], r[2] * did[l], r[3]); c.clip(); box(...r, l === 1 ? INK : HUE.file, quiet); text(s, x, base, { font: `400 ${size}px Code`, fill: WHITE }); c.restore(); }
    });
    label('notes.txt', X + U + 65, 335, ramp(m, 0.8, 1), { fill: HUE.file, align: 'center', size: 22 });
}

// ---- a branch, and what functions make of it ----

const loss = (e) => (Math.abs(e) < 1 ? 0.5 * e * e : Math.abs(e) - 0.5), slope = (e) => (Math.abs(e) < 1 ? e : Math.sign(e)), small = (e) => Math.abs(e) < 1, road = (e) => (small(e) ? 'q' : 'v');
const ROADS = [['0.5 * e * e', 'abs(e) - 0.5'], ['e', 'sign(e)']], TEST = 'abs(e) < 1';
// a test and its two roads, in a box 760 by 400 at (x, y), `z` times as large; `did` is how much each road has run
function fork([x, y, z], roads, did, { a = 1, passes = 1, size = 38 * z, says = true } = {}) {
    const r = (u, v, w, h) => [x + u * z, y + v * z, w * z, h * z], test = r(0, 140, 250, 120), arms = [r(345, 0, 400, 150), r(345, 250, 400, 150)];
    arms.forEach((arm, i) => thread(across([test[0] + test[2], test[1] + test[3] / 2], [arm[0], arm[1] + arm[3] / 2]), HUE[i ? 'v' : 'q'], { a, did: did[i] > 0 ? 1 : 0, width: 5 * z }));
    block('ink', test, says && TEST, { a, did: passes, size: size * 0.86, r: 14 * z });
    arms.forEach((arm, i) => block(i ? 'v' : 'q', arm, says && roads[i], { a, did: did[i], size, r: 14 * z }));
    return { enter: [test[0], test[1] + test[3] / 2], leave: arms.map((q) => [q[0] + q[2], q[1] + q[3] / 2]), arms, test };
}
// what a function answers, over all it can be asked: a box w by h with e from -4 to 4 and answers from lo to hi
function chart([x, y, w, h], [lo, hi], a = 1) {
    const X = (e) => x + ((e + 4) / 8) * w, Y = (v) => y + h - ((v - lo) / (hi - lo)) * h;
    if (a > 0) { box(x, Y(0) - 1.5, w, 3, FAINT, a, 0); }
    return [X, Y];
}
function curve(f, [X, Y], a, width = 5) {
    for (const [from, to, v] of [[-4, -1, 'v'], [-1, 1, 'q'], [1, 4, 'v']]) {
        c.globalAlpha = a * A;
        c.strokeStyle = HUE[v];
        c.lineWidth = width;
        c.lineCap = 'round';
        c.beginPath();
        for (let i = 0; i <= 40; i++) { const e = mix(from + 1e-6, to - 1e-6, i / 40); c.lineTo(X(e), Y(f(e))); }
        c.stroke();
    }
}
const dot = (x, y, r, fill, a = 1) => { c.globalAlpha = a * A; c.fillStyle = fill; c.beginPath(); c.arc(x, y, r, 0, 7); c.fill(); };
const FORK = [L, 330, 1.12], PLOT = [1160, 330, 610, 448], MORE = [-2.6, 0.75, 1.7, -0.6, -3.4, 0.1, 2.9, -1.4];
// The choice is part of the program, not something in its way: both roads are there, and each number takes one.
function branch(t) {
    const both = heard('branch', 1), only = heard('branch', 2, 'one') - 0.2, next = heard('branch', 3, 'number') - 0.3, after = ended('branch', 3) + 0.1, asked = [[3.6, only, 1.3], [0.7, next, 1.2], ...MORE.map((e, i) => [e, after + i * 0.13, 0.55])];
    const now = asked.filter(([, s, d]) => t >= s && t < s + d).at(-1), seen = E(t, both - 0.1, 0.8), sofar = (i) => Math.max(0, ...asked.filter(([e, s]) => t >= s && small(e) === !i).map(([, s, d]) => { const p = (t - s) / d; return t > s + d + 0.6 && t < after ? 0 : ramp(p, 0.4, 0.8); }));
    const LINE = 'if abs(e) < 1 then 0.5 * e * e else abs(e) - 0.5', S = 48, fly = ramp(t, both - 0.6, both + 0.9);
    code(LINE, L, 200, S, { a: E(t, 0.1) * (1 - 0.75 * ramp(fly, 0, 0.12) * (1 - ramp(fly, 0.8, 1))) });
    const went = [0, 1].map((i) => (t >= next && t < after && i === 1 ? 0 : sofar(i))), { enter, leave, arms, test } = fork(FORK, ROADS[0], went, { a: seen, says: fly >= 1, passes: now ? ramp((t - now[1]) / now[2], 0.05, 0.3) : t > only ? 1 : 0 });
    // each part of the line goes to be what it is
    if (fly > 0 && fly < 1) [[TEST, 3, test, 0.86], [ROADS[0][0], 19, arms[0], 1], [ROADS[0][1], 36, arms[1], 1]].forEach(([s, col, r, k], i) => {
        const g = ease(ramp(fly, 0.08 * i, 0.8 + 0.08 * i)), size = mix(S, 38 * FORK[2] * k, g);
        text(s, mix(L + (col + s.length / 2) * S * CHAR, r[0] + r[2] / 2, g), mix(200, r[1] + r[3] / 2 + size * 0.34, g), { font: `400 ${size}px Code`, align: 'center' });
    });
    const plot = chart(PLOT, [-0.3, 3.7], E(t, only - 0.5, 0.5));
    curve(loss, plot, E(t, after + 0.8, 0.6), 6);
    for (const [e, s, d] of asked) {
        const p = (t - s) / d, i = small(e) ? 0 : 1, X = plot[0](e), Y = plot[1](loss(e));
        if (p <= 0) continue;
        if (p >= 1) { dot(X, Y, 11, HUE[road(e)]); continue; }
        // in by the test, along its road, and out to where it belongs on the curve
        const arm = arms[i], path = [[enter[0] - 60, enter[1]], enter, [test[0] + test[2], enter[1]], [arm[0], leave[i][1]], leave[i], [X, Y]], at = [0, 0.1, 0.3, 0.45, 0.75, 1], k = at.findLastIndex((v) => p >= v), u = ease(ramp(p, at[k], at[k + 1])), [x, y] = tween(path[k], path[k + 1], u);
        dot(x, y, 15, k > 1 ? HUE[road(e)] : INK);
        if (k !== 1 && k !== 3) dot(x, y, 6, WHITE);
        else dot(x, y, 15, WHITE);
        if (d > 1) label(`e = ${e}`, x, y - 32, k < 1 || k > 4 ? 1 : 0, { fill: INK, align: 'center' });
    }
    label('e', R, plot[1](0) + 40, E(t, only - 0.5, 0.5), { align: 'right' });
    label('loss', PLOT[0], PLOT[1] - 24, E(t, only - 0.5, 0.5), { fill: INK });
}

// A function of functions: a graph goes in, a graph comes out, and what comes out is a graph like any other.
function handed(t) {
    const m = E(t, 0, 1.1), wrap = E(t, heard('value', 0, 'value') - 0.2, 0.5), grad = heard('value', 1, 'grad'), other = heard('value', 1, 'another'), sl = heard('value', 1, 'slope'), both = heard('value', 2, 'both') - 0.1, vm = heard('value', 3), room = heard('value', 3, 'batch') - 0.6;
    const W = 480, G = 90, z = 0.56, top = 330, low = [600, 250], came = [1, E(t, grad + 0.5, 1), E(t, vm + 0.5, 1)];
    // however many there are, they stand in the middle
    const col = (i) => L + (i + (2 - E(t, grad - 0.2, 1) - E(t, vm - 0.2, 1)) / 2) * (W + G);
    const sweep = 2.6 * Math.sin((t - 0.4) * 1.15 + 1.2), lead = E(t, both, 0.3) * (1 - E(t, ended('value', 2) + 0.4, 0.4));
    [0, 1, 2].forEach((i) => {
        const g = came[i], from = i ? col(i - 1) : 0, x = i ? mix(from, col(i), g) : col(0), a = i ? ramp(g, 0.1, 0.6) : 1, quiet = 1 - 0.65 * lead * (i === 1 ? 0 : 1);
        if (a <= 0) return;
        // the thing that is handed on is all of it: the graph is inside the card, and the card is what moves
        const at = i ? [x + 30, top + 40, z] : tween(FORK, [x + 30, top + 40, z], ease(ramp(t, 0, 0.8))), plotted = i ? [x + 30, low[0], W - 60, low[1]] : tween(PLOT, [x + 30, low[0], W - 60, low[1]], ease(ramp(t, 0.25, 1.15))), f = i ? slope : loss;
        box(x, top, W, 560, WHITE, a * (i ? 1 : wrap) * quiet, 26);
        const batch = i === 2 ? ramp(t, room, room + 0.6) : 0, e = i === 2 && batch <= 0 ? null : sweep, taken = e === null ? [0, 0] : i === 2 ? [1, 1] : small(sweep) ? [1, 0] : [0, 1];
        const live = i === 0 || (i === 1 && t > other) || i === 2;
        fork(at, ROADS[i ? 1 : 0], i === 1 && lead > 0 ? [Math.max(lead, taken[0]), Math.max(lead, taken[1])] : live ? taken : [0, 0], { a: a * quiet, passes: live && e !== null ? 1 : 0, size: i ? 26 : mix(38 * FORK[2], 26, ease(ramp(t, 0, 0.8))) });
        const plot = chart(plotted, i ? [-1.6, 1.6] : [-0.3, 3.7], a * quiet);
        curve(f, plot, a * quiet * (i ? (i === 2 ? 0.25 : ramp(t, other, other + 0.5)) : 1), mix(6, 4.5, i ? 1 : m));
        if (i === 2) for (let n = 0; n < 32; n++) { const b = -3.8 + (7.6 * ((n + 0.5) / 32 + 0.03 * Math.sin(t * 2 + n * 1.7))); dot(plot[0](b), plot[1](slope(b)), 8, HUE[road(b)], batch * quiet); }
        else if (i === 0 || t > other) {
            // the line that touches the loss, and how steep it is: the same number, seen twice
            if (i === 0 && t > other) { const k = slope(sweep), d = 1.1 / Math.sqrt(1 + (0.55 * k) ** 2) ; c.globalAlpha = A * quiet * E(t, sl - 0.4, 0.4); c.strokeStyle = INK; c.lineWidth = 4; c.beginPath(); c.moveTo(plot[0](sweep - d), plot[1](loss(sweep) - d * k)); c.lineTo(plot[0](sweep + d), plot[1](loss(sweep) + d * k)); c.stroke(); }
            dot(plot[0](sweep), plot[1](f(sweep)), 11, HUE[road(sweep)], a * quiet);
        }
        const name = ['loss', 'grad(loss)', 'vmap(grad(loss))'][i];
        text(name, col(i), 285, { font: '700 40px Code', a: (i ? E(t, i === 1 ? grad + 0.9 : vm + 0.9, 0.4) : wrap) * quiet });
        // the function that made it, between what it was given and what it gave
        if (i) { const p = E(t, i === 1 ? grad - 0.1 : vm - 0.1, 0.3); thread(across([col(i) - G + 12, 610], [col(i) - 14, 610]), INK, { a: p * quiet, did: g, width: 5 }); text(i === 1 ? 'grad' : 'vmap', col(i) - G / 2, 590, { font: '700 26px Code', align: 'center', a: p * quiet }); }
    });
    label('32 at once', col(2) + W / 2, 872, E(t, room + 0.3, 0.4), { align: 'center', size: 24, fill: INK });
}

// ---- less to do, and no waiting ----

// Ten layers of a model as time: five products each, and two places where a transpose is taken back at once.
const LAYERS = 10, PIECES = Array.from({ length: LAYERS }, (_, r) => [['q', 0, 0], ['T'], ['T'], ['k', 0, 1], ['v', 0, 2], ['score', 1, 0], ['T'], ['T'], ['out', 2, 0]].map(([v, step, lane]) => ({ v, r, step, lane, w: v === 'T' ? 0.5 : 1 }))).flat();
// To make a program faster, say once what may be written shorter, and it holds wherever it is true. And what does
// not wait for anything can go at once, which is one function more.
function faster(t) {
    const rule = heard('faster', 1), all = heard('faster', 1, 'everywhere') - 0.2, gone = E(t, all + 0.5, 1.1), par = heard('faster', 2), goes = heard('faster', 3, 'goes') - 0.7, up = E(t, goes, 1.2), U = (R - L) / (LAYERS * 7), y = 500, H = 112;
    let x = 0;
    for (const p of PIECES) {
        const w = p.v === 'T' ? p.w * (1 - gone) : 1, left = L + x * U, seen = E(t, 0.1 + 0.05 * p.r, 0.4);
        x += w;
        if (p.v === 'T') { box(left + 0.75, y, w * U - 1.5, H, between('#b9b9c0', INK, ramp(t, all, all + 0.25)), seen, 3); continue; }
        const free = L + (p.r * 3 + p.step) * U;
        block(p.v, [mix(left, free, up) + 0.75, y + p.lane * (H + 8) * up, U - 1.5, H], '', { a: seen, r: 4 });
    }
    const end = L + mix(x, LAYERS * 3, up) * U, units = Math.round(mix(x, LAYERS * 3, up));
    label('Time', L, y - 34, E(t, 0.2));
    big(String(units), Math.min(end + 26, R - 128), y - 26, E(t, 0.4), { size: 84, fill: up > 0.99 ? INK : DIM });
    const S = 46, w = S * CHAR, a = heard('faster', 0, 'function');
    code('model', L, 190, S, { a: E(t, 0.2) });
    code('->rewrite<[untwist]>', L + 5 * w, 190, S, { a: E(t, a - 0.2, 0.4) });
    code('->std::prl', L + 25 * w, 190, S, { a: E(t, heard('faster', 2, 'more') - 0.2, 0.4) });
    // the rule, with the two that undo each other marked as they are marked below
    const s = 'rule untwist(m: Tensor) { transpose(transpose(m)) => m }', z = 36, on = E(t, rule - 0.1, 0.4) * (1 - 0.7 * E(t, par, 0.4));
    code(s, L, 300, z, { a: on });
    for (const [col, n] of [[26, 9], [36, 9]]) box(L + col * z * CHAR, 312, n * z * CHAR - 4, 6, INK, on * ramp(t, rule + 0.3, rule + 0.6), 2);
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
// The program is not made over for the machine, and it is not used up by running: it stays, and values go through it.
function devices(t) {
    const cpu = heard('devices', 0, 'cpu') - 0.2, gpu = heard('devices', 0, 'gpu') - 0.2, stays = heard('devices', 1) - 0.3, hard = heard('devices', 2) - 0.4, near = E(t, stays, 1.2), full = E(t, hard, 0.7);
    const zoom = mix(0.5, 0.94, near), mid = [960, mix(300, 500, near)], low = (1 - ramp(near, 0, 0.5)) * (1 - full), period = 2.4;
    // one input after another, each a step behind the last, all of them in the graph at once
    const deep = { x: 0, q: 1, k: 1, v: 1, turned: 1.7, dot: 2.3, scaled: 3, soft: 3.7, out: 4.7 }, beat = (id) => (t - 0.2) / 0.62 - deep[id], wave = (id) => Math.max(0, Math.floor(beat(id)));
    view([960, 470, zoom], () => {
        const a = (1 - full) * E(t, 0.05, 0.4);
        graph((from, to) => (to ? 1 : beat(from) > 0 ? 1 : 0), { a, names: near, works: near, move: wave });
        for (const [from, to] of EDGES) { const p = across(side(from, true), side(to, false)), b = beat(from) + 0.45, u = (b - Math.floor(b)); if (beat(from) > 0 && u < 0.85) { const [x, y] = point(p, u / 0.85); box(x - 8, y - 8, 16, 16, hue(NODES[from].value), a, 3); } }
    }, mid);
    const bottom = 640;
    label('CPU', L, bottom - 24, low * E(t, cpu, 0.4), { fill: INK });
    label('16 cores', L + 76, bottom - 24, low * E(t, cpu, 0.4));
    wall(4, [L, bottom, 760, 190], chip(Math.max(0, t - cpu), period), low * E(t, cpu, 0.4));
    label('GPU', 1002, bottom - 24, low * E(t, gpu, 0.4), { fill: INK });
    label('4,096 cores', 1002 + 78, bottom - 24, low * E(t, gpu, 0.4));
    wall(12, [1002, bottom, 768, 192], chip(Math.max(0, t - gpu), period / 5), low * E(t, gpu, 0.4));
    wall(12, FIELD, chip(t, 1.5), full);
    big('4,096 at a time', L - 6, 230, full);
}
// The whole of it in one move: what the hardware does and what the program is are the same picture.
function home(t) {
    const changed = heard('home', 0, 'changed'), go = E(t, changed - 0.5, 1.2), camel = heard('home', 1), away = E(t, camel - 0.9, 0.9), grow = E(t, changed + 0.5, 0.7), said = heard('home', 1, 'program') - 0.15;
    wall(12, FIELD, chip(VOICE.find((s) => s.name === 'devices').length + t, 1.5), 1 - ramp(go, 0, 0.25));
    big('4,096 at a time', L - 6, 230, 1 - ramp(go, 0, 0.25));
    const mid = [mix(960, 700, away), mix(500, 430, away)];
    view([960, 470, mix(0.94, 0.12, away)], () => {
        const a = 1 - ramp(away, 0.6, 1);
        if (grow * a > 0) graph(() => 1, { a: a * grow });
        // the colours of the wall go to the values they are
        [['q', 0, 0.24], ['k', 0.24, 0.24], ['v', 0.48, 0.18], ['dot', 0.66, 0.16], ['out', 0.82, 0.18]].forEach(([id, x, w]) => {
            const n = NODES[id], [cx, cy] = n.at, full = R - L - 84;
            block(n.value, tween([L + x * full + 2 - 10, 300, w * full - 4, 384], [cx - n.w / 2 - PAD, cy - n.h / 2 - PAD, n.w + 2 * PAD, n.h + 2 * PAD], ramp(go, 0.2, 1)), '', { a: ramp(go, 0, 0.25) * (1 - grow), r: 10 });
        });
    }, mid);
    logo((1920 - 860) / 2, 250, 860, E(t, camel - 0.5, 0.6));
    big('The program is the graph.', 960, 790, E(t, said, 0.5), { size: 92, align: 'center' });
}

// ---- the film ----

// `joined` scenes go on from the last picture of the one before; the others come in over a moment.
const PLAN = { wall: [hardware], line: [line, true], hidden: [hidden], two: [two], turn: [turn], run: [running, true], count: [counting, true], same: [same], order: [order], branch: [branch], value: [handed, true], faster: [faster], devices: [devices], home: [home, true] };
const SCENES = VOICE.map((s) => ({ ...s, draw: PLAN[s.name][0], joined: PLAN[s.name][1] })), LENGTH = SCENES.at(-1).at + SCENES.at(-1).length;
SCENES.forEach((s, i) => { s.held = SCENES[i + 1]?.joined; });
const SAID = SCENES.flatMap((s) => s.lines.map((l) => ({ from: s.at + l.at, to: s.at + l.end, zh: l.zh })));

function draw(t) {
    const s = SCENES.findLast((k) => t >= k.at) || SCENES[0], u = t - s.at;
    c.globalAlpha = 1;
    c.fillStyle = BG;
    c.fillRect(0, 0, 1920, 1080);
    A = (s.joined ? 1 : ramp(u, 0, 0.3)) * (s.held || s === SCENES.at(-1) ? 1 : 1 - ramp(u, s.length - 0.3, s.length));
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
