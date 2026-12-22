// Copyright (c) the OpenCML Organization
// SPDX-License-Identifier: MIT

// The film's sound, made from its own beat grid (120 a minute) and its own events: a click for each line read,
// a note for each matrix made. score(from, to) gives that stretch as an AudioBuffer.
async function score(from, to) {
    const rate = 48000, ac = new OfflineAudioContext(2, rate * LENGTH, rate);
    let seed = 7;
    const random = () => ((seed = (seed * 16807) % 2147483647) / 2147483647) * 2 - 1;
    const noise = (sec, shape = () => 1) => {
        const b = ac.createBuffer(2, rate * sec, rate);
        for (const ch of [0, 1]) { const d = b.getChannelData(ch); for (let i = 0; i < d.length; i++) d[i] = random() * shape(i / rate); }
        return b;
    };
    const hiss = noise(1), hz = (n) => 440 * 2 ** ((n - 69) / 12);
    const bus = ac.createGain(), master = ac.createDynamicsCompressor(), duck = ac.createGain(), hall = ac.createConvolver(), wet = ac.createGain();
    master.threshold.value = -12;
    master.ratio.value = 4;
    hall.buffer = noise(2.4, (t) => Math.exp(-t * 2.6));
    wet.gain.value = 0.3;
    duck.connect(bus);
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
    const kick = (at, vol = 0.95) => {
        const g = env(at, [0.002, vol], [0.09, vol * 0.7], [0.3, 0]), o = osc('sine', 165, at, 0.32, g);
        o.frequency.exponentialRampToValueAtTime(48, at + 0.075);
        place(g, bus);
        burst('highpass', 3000, 0.5, at, vol * 0.16, 0.012);
        duck.gain.setValueAtTime(0.25, at);
        duck.gain.linearRampToValueAtTime(1, at + 0.26);
    };
    const clap = (at, vol = 0.4) => [0, 0.011, 0.023].forEach((d, i) => burst('bandpass', 1500, 0.9, at + d, vol * (i === 2 ? 1 : 0.6), i === 2 ? 0.17 : 0.014, 0, 0.5));
    const hat = (at, vol = 0.12, len = 0.035, pan = 0.2) => burst('highpass', 8200, 0.7, at, vol, len, pan, 0.05);
    const bass = (n, at, len, vol = 0.32) => {
        const f = ac.createBiquadFilter(), g = env(at, [0.006, vol], [len * 0.7, vol * 0.7], [len, 0]);
        f.type = 'lowpass';
        f.Q.value = 5;
        f.frequency.setValueAtTime(900, at);
        f.frequency.exponentialRampToValueAtTime(170, at + 0.16);
        osc('sawtooth', hz(n), at, len, f);
        osc('square', hz(n - 12), at, len, f, 4);
        f.connect(g);
        place(g, duck);
    };
    const stab = (notes, at, len, vol, open = 2600) => notes.forEach((n, i) => {
        const f = ac.createBiquadFilter(), g = env(at, [0.005, vol], [len, 0]);
        f.type = 'lowpass';
        f.frequency.setValueAtTime(open, at);
        f.frequency.exponentialRampToValueAtTime(300, at + len);
        for (const d of [-9, 8]) osc('sawtooth', hz(n), at, len, f, d);
        f.connect(g);
        place(g, duck, (i % 2 ? 1 : -1) * 0.4, 0.6);
    });
    const pluck = (n, at, vol = 0.13, pan = 0, len = 0.5) => {
        const g = env(at, [0.003, vol], [0.09, vol * 0.35], [len, 0]);
        osc('triangle', hz(n), at, len, g);
        osc('sine', hz(n + 12), at, len, g, 3);
        place(g, bus, pan, 0.6);
    };
    const boom = (at, vol = 0.7) => { const g = env(at, [0.004, vol], [1.5, 0]); osc('sine', 82, at, 1.5, g).frequency.exponentialRampToValueAtTime(34, at + 0.5); place(g, bus, 0, 0.2); burst('lowpass', 1400, 0.5, at, vol * 0.5, 0.5, 0, 0.7); };
    const rise = (a, b, vol) => { const f = burst('bandpass', 400, 1.4, a, 0.0002, b - a, 0, 0.3); f.frequency.setValueAtTime(400, a); f.frequency.exponentialRampToValueAtTime(6500, b); const s = env(a, [b - a - 0.01, vol], [b - a, 0]); f.connect(s); place(s, bus, 0, 0.3); };

    // one line, then the next: a machine, one dry click to a line and nothing else but the pulse
    for (let i = 0; i < 8; i++) { burst('bandpass', 2300 - 60 * i, 6, i * 0.25, 0.75, 0.028, -0.2, 0.15); pluck(50, i * 0.25, 0.1, 0, 0.12); }
    kick(0); kick(1);
    // the mathematics: the machine stops
    boom(2); stab([50, 57, 62, 65, 69], 2, 1.4, 0.075); boom(2.5, 0.5); stab([46, 58, 62, 65, 70], 2.5, 1.5, 0.08); clap(2.5);
    rise(3.1, 4, 0.16);
    // the beat, with everything on the page in step
    const ROOT = { 4: 38, 6: 34, 8: 38, 10: 34, 12: 41 };
    for (let b = 8; b < 26; b++) {
        const at = b * BEAT;
        if (at === 7.5) continue; // a held breath before the run
        kick(at);
        if (b % 2) clap(at);
        hat(at + 0.25, 0.16, 0.06);
        if (at >= 8) { hat(at + 0.125, 0.07, 0.02, -0.4); hat(at + 0.375, 0.08, 0.02, 0.5); }
        const root = ROOT[Math.floor(at / 2) * 2];
        [0, 0.1875, 0.375].forEach((d, i) => bass(root + (i === 1 ? 12 : 0), at + d, 0.12));
    }
    [57, 62, 65].forEach((n, i) => pluck(n + 12, 4.5, 0.16, i * 0.7 - 0.7, 0.8));
    stab([50, 57, 62, 65], 5, 0.5, 0.06);
    // each word leaves the page with its own note
    [62, 65, 69, 72, 74, 77, 81].forEach((n, i) => pluck(n, 6 + i * 0.09, 0.12, i / 3 - 1, 0.4));
    stab([46, 58, 62, 65], 7, 0.45, 0.06);
    rise(7.05, 7.98, 0.2);
    boom(8, 0.55);
    // the run: every matrix sounds as its cells are made
    const TONES = { x: [62], q: [62, 69, 74, 77], k: [65, 72, 77, 81], v: [69, 76, 81, 84], kt: [77, 74, 69, 65], dot: [58, 62, 65, 70, 74, 77, 70, 74, 77, 82], scaled: [77, 74, 70, 65], soft: [62, 65, 70, 74, 77, 82], out: [65, 69, 72, 77, 81, 84] };
    for (const [n, tones] of Object.entries(TONES)) tones.forEach((p, i) => pluck(p, start(n) + i * (n === 'dot' ? 0.085 : 0.0625), n === 'x' ? 0.2 : 0.1, clamp(NODES[n][1] / 57 - 1, -0.8, 0.8), 0.45));
    [[8.5, [57, 62, 65]], [10, [58, 62, 65, 70]], [11.5, [58, 65, 70, 74]], [12.5, [57, 60, 65, 69]]].forEach(([at, notes]) => stab(notes, at, 0.45, 0.05));
    // the whole graph at once: the drums leave, the light runs through in one sweep
    stab([41, 53, 60, 65, 69, 76], 13, 1, 0.055, 4000);
    kick(13);
    [65, 69, 72, 76, 77, 81, 84, 88, 89, 93].forEach((n, i) => pluck(n, 13.05 + i * 0.075, 0.11, i / 5 - 0.9, 0.7));
    rise(13.3, 13.98, 0.2);
    // the verdict
    for (const [at, notes] of [[14, [38, 50, 57, 62, 65, 69]], [14.5, [34, 46, 58, 62, 65, 70]]]) { kick(at); boom(at, 0.8); clap(at, 0.45); stab(notes, at, at === 14 ? 0.48 : 1.45, 0.075, 5000); }
    // the name
    boom(16, 0.45);
    [38, 50, 57, 62, 66, 69, 74].forEach((n, i) => { const g = env(16, [0.02 + i * 0.015, i < 2 ? 0.16 : 0.07], [1.9, 0]); osc(i < 2 ? 'sine' : 'triangle', hz(n), 16, 2, g); place(g, bus, (i % 3 - 1) * 0.5, 0.7); });
    pluck(81, 16.5, 0.1, 0.3, 1.2);
    pluck(86, 16.75, 0.07, -0.3, 1.2);

    const all = await ac.startRendering(), a = Math.round(from * rate), n = Math.round((to - from) * rate);
    const cut = new AudioBuffer({ length: n, numberOfChannels: 2, sampleRate: rate });
    let peak = 0;
    for (const ch of [0, 1]) all.getChannelData(ch).forEach((v) => (peak = Math.max(peak, Math.abs(v))));
    for (const ch of [0, 1]) {
        const d = cut.getChannelData(ch);
        all.getChannelData(ch).subarray(a, a + n).forEach((v, i) => (d[i] = (v / peak) * 0.84 * Math.min(1, i / 48, (n - i) / 4800)));
    }
    return cut;
}
