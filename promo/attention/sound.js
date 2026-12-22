// Copyright (c) the OpenCML Organization
// SPDX-License-Identifier: MIT

// The sound says what the picture says. q, k and v are three notes: while the program is read line by line they are
// played one after another, a halting tune; when the three lines happen at the same time they are the same three
// notes at once, a chord. In the run the numbers on screen are the player: a larger one is struck harder, a negative
// one is damped. When the words fly home, the sound of their leaving is played backwards.
//
// One instrument, a dry plucked string with paired courses, and a knuckle on its wood. Every sample is computed here
// from a model of the string. Nothing sustains, so that silence is silence.
const clockOf = (name) => { const k = SCENES.find((v) => v.name === name); return k.at - k.from; };
async function score(from, to, rate = 48000) {
    const size = Math.ceil(LENGTH * rate) + rate, dry = [new Float32Array(size), new Float32Array(size)];
    let seed = 11;
    const random = () => ((seed = (seed * 16807) % 2147483647) / 2147483647) * 2 - 1;
    const hz = (n) => 440 * 2 ** ((n - 69) / 12);

    // a string: a burst of noise going round a loop as long as the pitch, losing its top a little each time round
    function string(f, force, damp, seconds) {
        const n = Math.round(seconds * rate), wave = new Float32Array(n), period = rate / f - 0.5, whole = Math.floor(period), part = period - whole;
        const loop = new Float32Array(whole + 2), soft = 0.75 - 0.6 * force, pick = Math.max(1, Math.round(whole * 0.17));
        let low = 0, mean = 0;
        for (let i = 0; i < loop.length; i++) { low += (1 - soft) * (random() - low); loop[i] = low; mean += low / loop.length; }
        const raw = loop.map((v) => v - mean);
        for (let i = 0; i < loop.length; i++) loop[i] = raw[i] - 0.8 * raw[(i + loop.length - pick) % loop.length];
        const keep = damp ? Math.pow(0.001, 1 / (f * 0.16)) : Math.pow(0.001, 1 / (f * Math.min(4.5, 700 / f + 1.2)));
        let at = 0, last = 0;
        for (let i = 0; i < n; i++) {
            const a = loop[at], b = loop[(at + 1) % loop.length], v = a + (b - a) * (1 - part), bright = damp ? 0.55 : 0.86;
            wave[i] = v;
            const next = keep * (bright * v + (1 - bright) * last);
            last = v;
            loop[at] = next;
            at = (at + 1) % loop.length;
        }
        return wave;
    }
    let shift = 0; // where the scene being scored begins
    const mix2 = (wave, at, gain, pan) => {
        at += shift;
        const i0 = Math.round(at * rate), l = gain * Math.cos(((pan + 1) * Math.PI) / 4), r = gain * Math.sin(((pan + 1) * Math.PI) / 4), n = Math.min(wave.length, size - i0);
        for (let i = Math.max(0, -i0); i < n; i++) { const e = Math.min(1, (wave.length - i) / 400); dry[0][i0 + i] += l * e * wave[i]; dry[1][i0 + i] += r * e * wave[i]; }
    };
    // a course of two strings a hair apart, struck a hair apart
    const pluck = (note, at, force = 0.6, { pan = 0, damp = false, long = 3 } = {}) => {
        const f = hz(note), len = damp ? 0.3 : long, gain = 0.2 + 0.8 * force;
        mix2(string(f, force, damp, len), at, 0.62 * gain, pan - 0.12);
        mix2(string(f * 1.0021, force, damp, len), at + 0.004 + 0.003 * Math.abs(random()), 0.5 * gain, pan + 0.12);
    };
    const together = (notes, at, force, more) => notes.forEach((n) => pluck(n, at, force, more));
    // the wood: three short modes and the skin of the knuckle
    const knock = (at, force = 0.6, pitch = 1, pan = 0) => {
        const wave = new Float32Array(Math.round(0.22 * rate));
        for (let i = 0; i < wave.length; i++) {
            const t = i / rate;
            wave[i] = Math.sin(2 * Math.PI * 104 * pitch * t) * Math.exp(-t * 26) + 0.5 * Math.sin(2 * Math.PI * 231 * pitch * t) * Math.exp(-t * 42) + 0.26 * Math.sin(2 * Math.PI * 517 * pitch * t) * Math.exp(-t * 75) + 0.35 * random() * Math.exp(-t * 420);
        }
        mix2(wave, at, 0.55 * force, pan);
    };
    // a nail along a wound string
    const scrape = (at, len, force, pan = 0) => {
        const wave = new Float32Array(Math.round(len * rate));
        let a = 0, b = 0;
        for (let i = 0; i < wave.length; i++) { const u = i / wave.length, x = random() * (Math.sin(2 * Math.PI * (90 + 260 * u) * (i / rate)) > 0.55 ? 1 : 0.12); a += 0.5 * (x - a); b += 0.12 * (a - b); wave[i] = (a - b) * Math.sin(Math.PI * u) ** 0.6; }
        mix2(wave, at, force, pan);
    };

    // ---- the page ----
    shift = clockOf('read');
    const LINE = [38, 45, 50, 57, 64, 65, 62], Q = 50, K = 57, V = 64, side = { q: -0.5, k: 0, v: 0.5 };
    pluck(38, 0.62, 0.75, { long: 5 });
    pluck(69, 3.0, 0.25, { pan: 0.4 });
    pluck(64, 4.12, 0.35, { pan: -0.3 });
    // the eye touches every line without sounding it; the machine sounds them, each only when the last is done
    LINE.forEach((n, l) => pluck(n, CUE.read + l * 0.11, 0.3, { damp: true, pan: -0.4 + l * 0.13 }));
    CUE.steps.forEach((at, l) => { knock(at, 0.7, 1 - 0.02 * l); pluck(LINE[l], at + 0.035, 0.62, { pan: 0.1, long: 1.4 }); });

    // ---- three at once ----
    [Q, K, V].forEach((n, i) => pluck(n, CUE.three - 0.25 + i * 0.13, 0.28, { damp: true, pan: i / 2 - 0.5 }));
    pluck(74, CUE.apart, 0.3);
    [0.42, 0.56, 0.7].forEach((d, i) => pluck(74, CUE.apart + d, 0.22, { damp: true, pan: i / 2 - 0.5 }));
    knock(CUE.same, 1, 0.8);
    together([Q, K, V], CUE.same, 0.95, { long: 1.5 });
    pluck(38, CUE.same, 0.8, { long: 1.5 });

    // ---- the mathematics: nothing, then the same chord, quietly, high up ----
    together([Q + 24, K + 12, V + 12], CUE.knew, 0.2, { long: 2.5 });
    [0, 1, 2].forEach((i) => scrape(CUE.struck + i * 0.12, 0.17, 1.1, i / 2 - 0.5));

    // ---- the words leave the page; coming home, the same take backwards ----
    const WORD = { x: 45, q: Q, k: K, v: V, kt: 62, dot: 65, scaled: 69, soft: 72, out: 74 };
    const leave = (into) => {
        for (const [n, p] of Object.entries(WORD)) { pluck(p, into + NODES[n][4] * 0.09 * LIFT, 0.55, { pan: NODES[n][1] / 60 - 0.9, long: 0.9 }); knock(into + (NODES[n][4] * 0.09 + 0.6) * LIFT, 0.22, 1.7, NODES[n][1] / 60 - 0.9); }
    };
    shift = clockOf('run');
    leave(CUE.lift);
    {
        const a = Math.round((CUE.lift - 0.02 + clockOf('run')) * rate), n = Math.round(2.35 * rate), b = Math.round((CUE.home - 2.35 + clockOf('home')) * rate);
        for (const d of dry) for (let i = 0; i < n; i++) d[b + i] += 0.8 * d[a + n - 1 - i] * Math.min(1, i / (0.7 * rate));
    }
    pluck(38, CUE.lift + 2 * LIFT + 0.15, 0.5, { long: 2.2 });

    // ---- the run, played by its numbers ----
    const pan = (n) => clamp(NODES[n][1] / 57 - 1, -0.8, 0.8), strong = (v, n) => Math.abs(v) / PEAK[n];
    WORDS.forEach((_, i) => pluck(45 + [0, 5, 0, 7, 5, 12][i], film(8 + i * 0.07), 0.4, { damp: i < 5, pan: -0.6 }));
    for (const [n, p] of [['q', Q], ['k', K], ['v', V]]) for (let j = 0; j < D; j += 2) {
        const f = Math.max(...RUN[n].map((row) => strong(row[j], n)));
        pluck(j % 8 ? p : p + 12, film(start(n) + (j / D) * 0.36), 0.15 + 0.6 * f, { damp: j < 14, pan: side[n], long: 1.2 });
    }
    for (let j = 0; j < 6; j++) pluck([69, 67, 65, 64, 62, 57][j], film(start('kt') + j * 0.06), 0.3 + 0.4 * strong(RUN.k[j][0], 'k'), { pan: pan('kt'), long: 0.7 });
    const ROW = [50, 57, 62, 64, 65, 69], COLUMN = [0, 12, 7, 0, 12, 5];
    RUN.dot.forEach((row, i) => row.forEach((v, j) => pluck(ROW[i] + COLUMN[j], film(start('dot') + ((i * 6 + j) / 36) * 0.75), 0.08 + 0.85 * strong(v, 'dot'), { damp: v < 0, pan: pan('dot') + j * 0.05, long: 0.6 })));
    ROW.forEach((p, i) => pluck(p, film(start('scaled') + i * 0.035), 0.22, { damp: true, pan: pan('scaled') }));
    // softmax: in each row the word attended to most is the one that rings
    RUN.soft.forEach((row, i) => { const most = row.indexOf(Math.max(...row)); pluck(ROW[most] + 12, film(start('soft') + (i / 6) * 0.42), 0.3 + 0.6 * row[most], { pan: pan('soft'), long: 1.1 }); });
    [74, 69, 65, 64, 57, 50].forEach((p, j) => pluck(p, film(start('out') + j * 0.05), 0.5, { pan: 0.7 - j * 0.12, long: 1.6 }));
    // the hand keeps time on the wood, three and three and two, lightly, for the voice is over it
    for (let i = 0, at = CUE.run; at < CUE.whole - 0.2; i++, at = CUE.run + i * 0.3) {
        const hit = [0, 3, 6].includes(i % 8);
        knock(at, hit ? 0.5 : 0.13, hit ? 0.85 : 1.9, hit ? 0 : 0.3);
        if (hit) pluck([38, 38, 34, 34, 41, 38][Math.floor(i / 8) % 6], at, 0.38, { long: 0.5 });
    }
    // the whole graph again, in one stroke of the hand
    knock(CUE.whole, 0.9, 0.8);
    [38, 45, 50, 57, 62, 64, 65, 69, 74, 76].forEach((p, i) => pluck(p, film(13.05 + i * 0.075), 0.5, { pan: i / 5 - 0.9, long: 1.6 }));

    // ---- the acts ----
    const SCALE = [50, 52, 53, 57, 60, 62, 64, 65, 69, 72, 74, 76], hand = (from, to, force = 0.4, root = 38) => {
        for (let i = 0, at = from; at < to; i++, at = from + i * 0.3) {
            const hit = [0, 3, 6].includes(i % 8);
            knock(at, (hit ? 1 : 0.28) * force, hit ? 0.85 : 1.9, hit ? 0 : 0.3);
            if (hit) pluck([0, 0, -4, -4, 3, 0][Math.floor(i / 8) % 6] + root, at, 0.8 * force, { long: 0.5 });
        }
    };
    // one core, then more than can be counted; then one again
    shift = clockOf('hardware');
    pluck(38, 0.55, 0.7, { long: 2 }); knock(0.55, 0.5);
    for (let i = 0, at = 1.5; at < 9.9; i++) { const crowd = ramp(at, 1.5, 4.2); knock(at, 0.12 + 0.18 * crowd * Math.abs(random()), 1.2 + 1.6 * Math.abs(random()), random() * 0.8); if (i % 3 === 0) pluck(SCALE[(i * 5) % 12], at, 0.16 + 0.12 * crowd, { damp: true, pan: random() * 0.8 }); at += mix(0.32, 0.055, crowd); }
    together([38, 50, 57], 4.5, 0.6, { long: 1 }); knock(4.5, 0.8, 0.8); together([38, 50, 57, 64, 74], 6.95, 0.8, { long: 1.8 }); knock(6.95, 1, 0.75);
    pluck(38, 11.3, 0.5, { long: 0.6 });
    // the line: the same dry stroke every time
    shift = clockOf('slit');
    LINES.forEach(([at], i) => { knock(at, 0.85, 0.9); pluck(i === 3 ? 45 : 38, at + 0.02, 0.6, { damp: i !== 3, long: 1.2 }); });
    // the print is heard once; the five runs after it go by without its note; at the branch the hand slips
    shift = clockOf('two');
    [[3.8, 57], [4.2, 60], [5.7, 64], [6.1, 65]].forEach(([at, p]) => { knock(at, 0.5, 1.4); pluck(p, at + 0.02, 0.5, { damp: true, pan: 0.4 }); });
    pluck(76, 4.9, 0.7, { long: 1.6 }); pluck(76, 7.45, 0.35, { long: 1.4 });
    for (let k = 0; k < 5; k++) [57, 60, 64, 65].forEach((p, i) => pluck(p, 9.72 + k * 0.24 + i * 0.05, 0.4, { damp: true, pan: 0.4 }));
    [[11.6, 57], [11.85, 60]].forEach(([at, p]) => { knock(at, 0.5, 1.4); pluck(p, at + 0.02, 0.5, { damp: true, pan: 0.4 }); });
    knock(13.35, 1, 0.7); together([61, 62], 13.35, 0.8, { long: 0.7 }); scrape(13.4, 0.4, 0.9, 0.3);
    knock(15.5, 1, 0.7); pluck(38, 17.85, 0.6, { pan: -0.7, long: 1 }); pluck(39, 19.4, 0.6, { pan: 0.7, long: 1 });
    // Camel
    shift = clockOf('turn');
    pluck(62, 53.55, 0.35, { long: 0.8 });
    knock(54.45, 0.8, 0.75); together([38, 50, 57, 64, 74], 54.45, 0.7, { long: 2.4 });
    [0, 1, 2, 3, 4].forEach((i) => pluck(SCALE[i * 2], 58.4 + i * 0.1, 0.3, { damp: true, pan: i / 4 - 0.5 }));
    // whatever is done to the page, the graph answers with the same figure
    shift = clockOf('same');
    pluck(69, 1.1, 0.3, { damp: true, pan: -0.5 }); [4.35, 4.6].forEach((at) => knock(at, 0.5, 1.4, -0.5));
    for (const at of [2.15, 5.5]) for (const [, y, s] of Object.values(SHAPE)) pluck([38, 57, 62, 64, 65, 69, 74][s] + (s === 1 ? y / 16 * -4 : 0), at + s * 0.13, 0.5, { pan: 0.3, long: 0.8 });
    shift = clockOf('branch');
    // the loss: its steps climb, and each road has its own note
    const graphed = (at, d, v, more, force = 0.45) => {
        for (const [n, [x, , s]] of Object.entries(more ? { ...NET, ...BACK } : NET)) {
            const road = { h: 'then', s: 'then', p: 'then', l: 'else', n: 'else' }[n];
            if ((road && road !== v.road) || s === 0 && n !== 'w') continue;
            pluck(n in BACK ? [69, 65, 62, 57][Math.round(s - 8.4)] : { w: 50, m: 52, e: 57, a: 60, c: 62, h: 69, s: 72, l: 58, out: v.road === 'then' ? 74 : 62 }[n], at + s * d, force, { pan: x / 70 - 0.8, long: 0.9 });
        }
    };
    knock(86.75, 0.5); [0, 1, 2, 3, 4, 5, 6].forEach((i) => pluck(SCALE[i], 86.8 + i * 0.07, 0.3, { damp: true }));
    graphed(89.0, 0.21, FAR); graphed(91.9, 0.21, NEAR);
    shift = clockOf('value');
    knock(96.2, 0.8, 0.8); pluck(38, 96.2, 0.6); knock(99.5, 0.6);
    hand(98.6, 114.4, 0.3);
    graphed(102.1, 0.1, NEAR, true); graphed(103.45, 0.09, FAR, true, 0.35); graphed(104.55, 0.09, NEAR, true, 0.35);
    for (let i = 0; i < 9; i++) pluck([38, 45, 50, 57, 62, 64, 69, 74, 76][i], 107.2 + i * 0.14, 0.55, { pan: i / 5 - 0.8, long: 1.4 });
    for (const at of [109.4, 112]) for (let i = 0; i < 9; i += 2) graphed(at + i * 0.05, 0.14, BATCH[i], true, 0.13);
    shift = clockOf('faster');
    // the rewriting: every pair closes on one stroke
    hand(114.8, 119.7, 0.35);
    pluck(69, 118.3, 0.3); scrape(119.8, 0.7, 0.8);
    knock(120.6, 1, 0.8); together([38, 50, 57, 65, 74], 120.6, 0.75, { long: 1.2 });
    // eight strings, one to a worker, each sounding when its worker takes something up
    for (const n of FIELD.at) pluck([38, 45, 50, 53, 57, 62, 65, 69][7 - n.lane], 124.75 + (n.from / FIELD.span / 1.02) * 3.15, 0.18 + 0.1 * n.cost, { damp: n.cost < 1, pan: n.lane / 5 - 0.7, long: 0.4 });
    hand(124.75, 127.7, 0.4);
    shift = clockOf('order');
    // the read is heard only when the write has ended; the printed line is heard at once
    pluck(45, 130.0, 0.4); pluck(50, 133, 0.7, { long: 1.8, pan: -0.4 }); pluck(74, 133.02, 0.35, { pan: 0.4, long: 1 }); pluck(57, 135, 0.7, { long: 1.6 }); pluck(74, 137, 0.3, { pan: 0.4 });
    // the program on the hardware: thick at first, and thinner as answers replace the work, down to one
    shift = clockOf('cores');
    for (let i = 0, at = 0.2; at < 8.8; i++) { const left = 1 - ramp(at, 4, 8.9), many = ramp(at, 1.4, 2.5); knock(at, 0.1 + 0.2 * left, 1 + 1.6 * Math.abs(random()), random() * 0.8); if (i % 2 === 0) pluck(SCALE[(i * 5) % 12], at, 0.2 + 0.2 * left, { damp: i % 4 === 0, long: 0.5, pan: random() * 0.8 }); at += mix(0.3, mix(0.3, 0.075, left), many); }
    pluck(74, 8.9, 0.4, { long: 1.2 });
    knock(10.2, 1, 0.75); together([38, 50, 57, 64, 74], 10.2, 0.8, { long: 1.7 });
    shift = clockOf('home');

    // ---- the program: the tune again, q, k and v at once this time ----
    knock(CUE.home, 0.6, 0.9);
    pluck(45, CUE.home, 0.6);
    for (const [n, p] of [['q', Q], ['k', K], ['v', V], ['kt', 62], ['dot', 65], ['scaled', 64], ['soft', 57], ['out', 62]]) pluck(p, CUE.home + NODES[n][4] * PULSE, n in side ? 0.8 : 0.5, { pan: side[n] || 0, long: 1.5 });
    // silence under the statement; then the chord, open, left to ring
    knock(CUE.name, 0.8, 0.75);
    together([38, Q, K, V, 74], CUE.name, 0.7, { long: 2.5 });

    // ---- the body of the instrument, and a small room ----
    const peak = (d, f, q, gain) => {
        const w = (2 * Math.PI * f) / rate, al = Math.sin(w) / (2 * q), A = 10 ** (gain / 40), a0 = 1 + al / A;
        const b0 = (1 + al * A) / a0, b1 = (-2 * Math.cos(w)) / a0, b2 = (1 - al * A) / a0, a2 = (1 - al / A) / a0;
        let x1 = 0, x2 = 0, y1 = 0, y2 = 0;
        for (let i = 0; i < d.length; i++) { const x = d[i], y = b0 * x + b1 * x1 + b2 * x2 - b1 * y1 - a2 * y2; x2 = x1; x1 = x; y2 = y1; y1 = y; d[i] = y; }
    };
    for (const d of dry) { peak(d, 118, 2.2, 5); peak(d, 235, 2.5, 4); peak(d, 430, 1.6, -3); peak(d, 2600, 1, 3); }
    const wet = [0, 1].map((ch) => {
        const send = dry[ch], sum = new Float32Array(size);
        for (const [ms, back] of ch ? [[23.3, 0.7], [31.1, 0.66], [38.9, 0.62], [45.7, 0.58]] : [[21.7, 0.7], [29.3, 0.66], [37.1, 0.62], [43.3, 0.58]]) {
            const n = Math.round((ms / 1000) * rate), line = new Float32Array(n);
            let low = 0;
            for (let i = 0, k = 0; i < size; i++, k = (k + 1) % n) { const v = line[k]; low += 0.35 * (v - low); line[k] = send[i] + back * low; sum[i] += v; }
        }
        return sum;
    });
    const cut = new AudioBuffer({ length: Math.round((to - from) * rate), numberOfChannels: 2, sampleRate: rate }), a = Math.round(from * rate);
    let top = 0;
    for (const ch of [0, 1]) for (let i = 0; i < size; i++) { const v = dry[ch][i] + 0.1 * wet[ch][i] + 0.05 * wet[1 - ch][i]; dry[ch][i] = v; top = Math.max(top, Math.abs(v)); }
    for (const ch of [0, 1]) {
        const d = cut.getChannelData(ch);
        // the loudest strokes are leaned on a little, as tape would, so the quiet ones can be heard
        for (let i = 0; i < d.length; i++) d[i] = 0.85 * Math.tanh((2.6 * dry[ch][a + i]) / top) * Math.min(1, i / 48, (d.length - i) / (0.25 * rate));
    }
    return cut;
}
