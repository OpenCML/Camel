// Copyright (c) the OpenCML Organization
// SPDX-License-Identifier: MIT

// The film's sound, made from the picture's own cues and kept under the voice: a tick for each line read, a note for
// each matrix made. score(from, to) gives that stretch as an AudioBuffer.
async function score(from, to, rate = 48000) {
    const ac = new OfflineAudioContext(2, rate * LENGTH, rate);
    let seed = 7;
    const random = () => ((seed = (seed * 16807) % 2147483647) / 2147483647) * 2 - 1;
    const noise = (sec, shape = () => 1) => {
        const b = ac.createBuffer(2, rate * sec, rate);
        for (const ch of [0, 1]) { const d = b.getChannelData(ch); for (let i = 0; i < d.length; i++) d[i] = random() * shape(i / rate); }
        return b;
    };
    const hiss = noise(1), hz = (n) => 440 * 2 ** ((n - 69) / 12);
    const bus = ac.createGain(), master = ac.createDynamicsCompressor(), hall = ac.createConvolver(), wet = ac.createGain();
    master.threshold.value = -12;
    master.ratio.value = 4;
    hall.buffer = noise(2.4, (t) => Math.exp(-t * 2.6));
    wet.gain.value = 0.3;
    wet.connect(hall).connect(bus);
    bus.connect(master).connect(ac.destination);
    const env = (at, ...points) => {
        const g = ac.createGain();
        g.gain.setValueAtTime(0.0001, Math.max(0, at));
        for (const [dt, v] of points) g.gain.exponentialRampToValueAtTime(Math.max(v, 0.0001), at + dt);
        return g;
    };
    const place = (node, into, pan = 0, room = 0) => {
        const p = ac.createStereoPanner(), w = ac.createGain();
        p.pan.value = pan;
        w.gain.value = room;
        node.connect(p).connect(into);
        p.connect(w).connect(wet);
    };
    const osc = (type, f, at, len, into, detune = 0) => {
        const o = ac.createOscillator();
        o.type = type;
        o.detune.value = detune;
        o.frequency.setValueAtTime(f, at);
        o.connect(into);
        o.start(at);
        o.stop(Math.min(LENGTH, at + len));
        return o;
    };
    const burst = (type, f, q, at, vol, len, pan = 0, room = 0.1) => {
        const s = ac.createBufferSource(), b = ac.createBiquadFilter(), g = env(at, [0.002, vol], [len, 0]);
        s.buffer = hiss;
        s.loop = true;
        b.type = type;
        b.frequency.value = f;
        b.Q.value = q;
        s.connect(b).connect(g);
        s.start(at, (at * 7.3) % 0.9);
        s.stop(at + len + 0.02);
        place(g, bus, pan, room);
        return b;
    };
    const hat = (at, vol = 0.12, len = 0.035, pan = 0.2) => burst('highpass', 8200, 0.7, at, vol, len, pan, 0.05);
    const pluck = (n, at, vol = 0.13, pan = 0, len = 0.5) => {
        const g = env(at, [0.003, vol], [0.09, vol * 0.35], [len, 0]);
        osc('triangle', hz(n), at, len, g);
        osc('sine', hz(n + 12), at, len, g, 3);
        place(g, bus, pan, 0.6);
    };

    // a chord that swells and leaves, never sharper than the voice
    const pad = (notes, at, len, vol, open = 900) => notes.forEach((n, i) => {
        const f = ac.createBiquadFilter(), g = env(at, [Math.min(2.2, len * 0.35), 1.7 * vol], [len * 0.7, 1.4 * vol], [len, 0]);
        f.type = 'lowpass';
        f.frequency.setValueAtTime(open * 0.5, at);
        f.frequency.linearRampToValueAtTime(open, at + len * 0.5);
        f.frequency.linearRampToValueAtTime(open * 0.5, at + len);
        for (const d of [-7, 6]) osc('sawtooth', hz(n), at, len, f, d);
        f.connect(g);
        place(g, bus, ((i % 3) - 1) * 0.5, 0.8);
    });
    const thud = (at, vol) => { const g = env(at, [0.005, vol], [0.28, 0]); osc('sine', 105, at, 0.3, g).frequency.exponentialRampToValueAtTime(44, at + 0.12); place(g, bus, 0, 0.15); };
    const tick = (at, vol = 0.3, pan = -0.2) => burst('bandpass', 2100, 5, at, vol, 0.03, pan, 0.25);

    // the page
    pad([38, 50, 57, 62, 64], 0, 9.5, 0.02);
    for (let l = 0; l < 7; l++) tick(CUE.read + l * 0.13, 0.05, -0.4 + l * 0.1);
    pad([34, 46, 53, 58, 62], 8.8, 10.6, 0.017, 650);
    CUE.steps.forEach((at, i) => { tick(at, 0.5); thud(at, 0.3); if (i > 1) pluck(i < 5 ? 62 : 58, at + 0.1, 0.09, 0.3, 0.5); });
    // three at once
    pad([43, 50, 57, 62, 65], 19, 7.6, 0.018, 750);
    pluck(74, CUE.apart, 0.08, 0, 1);
    [62, 65, 69].forEach((n, i) => { pluck(n, CUE.same, 0.18, i * 0.7 - 0.7, 1.8); pluck(n + 12, CUE.same, 0.08, 0.7 - i * 0.7, 1.4); });
    thud(CUE.same, 0.38);
    // the mathematics
    pad([46, 53, 60, 62, 69], CUE.math, 6.4, 0.022, 1700);
    [69, 72, 76].forEach((n, i) => pluck(n, CUE.knew + i * 0.08, 0.1, i / 2 - 0.5, 1.2));
    [0, 1, 2].forEach((i) => tick(32.7 + i * 0.1, 0.22, i / 2 - 0.5));
    // each word leaves the page with a note, and comes home by the same one
    const WORD = { x: 62, q: 65, k: 69, v: 72, kt: 74, dot: 77, scaled: 79, soft: 81, out: 84 };
    for (const [n, p] of Object.entries(WORD)) {
        const g = 6 + NODES[n][4] * 0.09;
        pluck(p, film(g), 0.1, NODES[n][1] / 60 - 0.9, 0.9);
        pluck(p, CUE.back + (8 - g) * 1.45, 0.08, NODES[n][1] / 60 - 0.9, 0.9);
        pluck(p, CUE.home + NODES[n][4] * PULSE, 0.12, NODES[n][1] / 60 - 0.9, 1.4);
    }
    pad([38, 50, 57, 65, 69], 34.4, 8.2, 0.019, 1000);
    // the run: a slow pulse under it, and every matrix sounds as its cells are made
    const TONES = { x: [62], q: [62, 69, 74, 77], k: [65, 72, 77, 81], v: [69, 76, 81, 84], kt: [77, 74, 69, 65], dot: [58, 62, 65, 70, 74, 77, 70, 74, 77, 82], scaled: [77, 74, 70, 65], soft: [62, 65, 70, 74, 77, 82], out: [65, 69, 72, 77, 81, 84] };
    for (const [n, tones] of Object.entries(TONES)) tones.forEach((p, i) => pluck(p, film(start(n) + i * (n === 'dot' ? 0.085 : 0.0625)), 0.085, clamp(NODES[n][1] / 57 - 1, -0.8, 0.8), 0.7));
    for (let g = 8; g < 13; g += 0.25) { thud(film(g), g % 0.5 ? 0.16 : 0.42); if (g % 0.5) hat(film(g), 0.035, 0.04); }
    [[8, [38, 50, 57, 62, 65]], [9.5, [34, 46, 58, 62, 65]], [11, [41, 53, 60, 65, 69]], [12.25, [36, 48, 60, 64, 67]]].forEach(([g, notes]) => pad(notes, film(g), 3.2, 0.024, 1900));
    pad([38, 50, 57, 62, 69, 74], CUE.whole, 6.6, 0.02, 1500);
    [65, 69, 72, 76, 77, 81, 84, 88, 89, 93].forEach((n, i) => pluck(n, film(13.05 + i * 0.075), 0.09, i / 5 - 0.9, 1));
    // silence before the statement; then the name
    pluck(62, CUE.title + 0.1, 0.1, 0, 2);
    [38, 50, 57, 62, 66, 69, 74].forEach((n, i) => { const g = env(CUE.name, [0.03 + i * 0.03, i < 2 ? 0.16 : 0.06], [2.5, 0]); osc(i < 2 ? 'sine' : 'triangle', hz(n), CUE.name, 2.55, g); place(g, bus, ((i % 3) - 1) * 0.5, 0.8); });

    const all = await ac.startRendering(), a = Math.round(from * rate), n = Math.round((to - from) * rate);
    const cut = new AudioBuffer({ length: n, numberOfChannels: 2, sampleRate: rate });
    let peak = 0;
    for (const ch of [0, 1]) all.getChannelData(ch).forEach((v) => (peak = Math.max(peak, Math.abs(v))));
    for (const ch of [0, 1]) {
        const d = cut.getChannelData(ch);
        all.getChannelData(ch).subarray(a, a + n).forEach((v, i) => (d[i] = (v / peak) * 0.8 * Math.min(1, i / 48, (n - i) / 4800)));
    }
    return cut;
}
